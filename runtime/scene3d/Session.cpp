#include "runtime/scene3d/Session.h"

#include <Windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QThread>
#include <QTimer>
#include <QUuid>
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <map>
#include <mutex>
#include <type_traits>
#include <utility>

#include "runtime/render-bridge/Packet.h"
#include "runtime/render-bridge/SurfacePool.h"
#include "runtime/render-bridge/WorkerProcess.h"

namespace cd::scene3d {
namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
using Desktop = std::unique_ptr<std::remove_pointer_t<HDESK>, decltype(&CloseDesktop)>;
using Microsoft::WRL::ComPtr;
std::mutex reservationMutex;
std::map<std::uint64_t, std::uint64_t> reservedByAdapter;
constexpr std::array<int, 3> kRestartDelays{1000, 3000, 10000};
constexpr int kStableMilliseconds = 60000;

struct Admission {
    Desktop desktop{nullptr, &CloseDesktop};
    std::uint64_t adapterId = 0;
    std::uint64_t gpu = 0;
    bool reserve(LUID adapter, std::uint64_t available, std::uint64_t required);
    ~Admission();
};

bool Admission::reserve(LUID adapter, std::uint64_t available, std::uint64_t required) {
    adapterId = std::bit_cast<std::uint64_t>(adapter);
    std::lock_guard lock(reservationMutex);
    const auto found = reservedByAdapter.find(adapterId);
    const auto pending = found == reservedByAdapter.end() ? 0 : found->second;
    if (pending > available || required > available - pending) {
        return false;
    }
    reservedByAdapter[adapterId] = pending + required;
    gpu = required;
    return true;
}

Admission::~Admission() {
    if (gpu) {
        std::lock_guard lock(reservationMutex);
        const auto found = reservedByAdapter.find(adapterId);
        found->second -= gpu;
        if (!found->second) {
            reservedByAdapter.erase(found);
        }
    }
}
}  // namespace

struct Session::Impl : public QObject {
    explicit Impl(Session& owner);
    ~Impl() override;
    Session& owner;
    renderbridge::SurfacePool pool;
    QLocalServer server;
    QPointer<QLocalSocket> socket;
    QPointer<renderbridge::WorkerProcess> process;
    QPointer<renderbridge::WorkerProcess> retiring;
    Handle job{nullptr, &CloseHandle};
    std::shared_ptr<Admission> admission;
    QTimer health, retry, idle, inputTimer, resizeTimer, restartTimer;
    QSize pendingSize;
    bool resizeReady = false;
    QJsonObject pendingInput;
    QElapsedTimer progress, loading, pendingClock, healthy;
    QByteArray inputBuffer;
    QString asset, error;
    QJsonObject options, information;
    QSize size;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11Device> failedDevice;
    std::uint64_t epoch = 0, sequence = 0, frames = 0, inputSequence = 0;
    unsigned state = 0, retries = 0;
    unsigned restartAttempts = 0;
    int restartDelay = 0;
    bool restartPending = false;
    bool paused = false, ready = false, notification = false, frameExpected = false, hello = false;

    void publish();
    void closeWorker();
    void fail(const QString& reason, bool recoverable = false);
    void restart();
    void cancelRecovery();
    void start();
    void send(QJsonObject message);
    void flushInput();
    void receive(const QJsonObject& message);
    QJsonObject effectiveOptions() const;
    ID3D11ShaderResourceView* texture(ID3D11Device* graphics, ID3D11DeviceContext* context, const QSize& output,
                                      bool* changed);
};

Session::Impl::Impl(Session& session) : owner(session) {
    resizeTimer.setSingleShot(true);
    resizeTimer.setInterval(120);
    connect(&resizeTimer, &QTimer::timeout, this, [this] {
        resizeReady = true;
        publish();
    });
    inputTimer.setSingleShot(true);
    inputTimer.setInterval(16);
    connect(&inputTimer, &QTimer::timeout, this, [this] {
        flushInput();
    });
    server.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&server, &QLocalServer::newConnection, this, [this] {
        while (server.hasPendingConnections()) {
            auto* connection = server.nextPendingConnection();
            ULONG peer = 0;
            if (socket || !process ||
                !GetNamedPipeClientProcessId(reinterpret_cast<HANDLE>(connection->socketDescriptor()), &peer) ||
                peer != process->processId()) {
                connection->abort();
                connection->deleteLater();
                continue;
            }
            socket = connection;
            connection->setReadBufferSize(renderbridge::kMaxPacket * 4);
            connect(connection, &QLocalSocket::readyRead, this, [this, connection] {
                if (socket != connection) {
                    return;
                }
                inputBuffer += connection->read(renderbridge::kMaxPacket * 4 + 1);
                if (!renderbridge::consume(inputBuffer, [this](const QJsonObject& message) {
                        receive(message);
                    })) {
                    fail("Invalid Scene3D IPC frame");
                }
            });
            connect(connection, &QLocalSocket::disconnected, this, [this, connection] {
                if (socket == connection && state != 0 && state != 3) {
                    fail("Scene3D worker disconnected", true);
                }
            });
        }
    });
    health.setInterval(250);
    connect(&health, &QTimer::timeout, this, [this] {
        if (state == 1 && (loading.elapsed() > 20000 || progress.elapsed() > 5000)) {
            fail("Scene3D loading timed out", true);
        } else if (state == 2 && frameExpected && !paused && progress.elapsed() > 5000 && !pool.full()) {
            fail("Scene3D rendering timed out", true);
        }
    });
    retry.setSingleShot(true);
    connect(&retry, &QTimer::timeout, this, [this] {
        if (pool.pending() && !paused && state != 3 && state != 0) {
            publish();
        }
    });
    restartTimer.setSingleShot(true);
    connect(&restartTimer, &QTimer::timeout, this, [this] {
        restart();
    });
    idle.setSingleShot(true);
    idle.setInterval(4000);
    connect(&idle, &QTimer::timeout, this, [this] {
        if (paused) {
            closeWorker();
            pool.clear();
            device.Reset();
            size = {};
            if (state != 3) {
                state = 0;
            }
        }
    });
}

Session::Impl::~Impl() {
    cancelRecovery();
    closeWorker();
}

void Session::Impl::publish() {
    if (notification) {
        return;
    }
    notification = true;
    QTimer::singleShot(0, this, [this] {
        notification = false;
        const auto callback = owner.onChanged;
        if (callback) {
            callback();
        }
    });
}

QJsonObject Session::Impl::effectiveOptions() const {
    auto result = options;
    for (const auto* property : {"yaw", "pitch", "distance"}) {
        if (information.contains(property)) {
            result[property] = information.value(property);
        }
    }
    result["paused"] = paused || options.value("paused").toBool();
    if (!information.value("world").toObject().isEmpty()) {
        result["worldState"] = information.value("world");
    }
    return result;
}

void Session::Impl::closeWorker() {
    resizeTimer.stop();
    resizeReady = false;
    inputTimer.stop();
    pendingInput = {};
    health.stop();
    retry.stop();
    ready = false;
    server.close();
    if (socket) {
        auto* old = socket.data();
        socket = nullptr;
        disconnect(old, nullptr, this, nullptr);
        old->abort();
        old->deleteLater();
    }
    job.reset();
    if (process) {
        auto* old = process.data();
        retiring = old;
        process = nullptr;
        disconnect(old, nullptr, this, nullptr);
        old->setParent(QCoreApplication::instance());
        // The admission and private desktop survive until the actual process
        // supervisor has exited, including cancellation during CreateProcess.
        const auto lifetime = admission;
        connect(old, &QThread::finished, old, [old, lifetime] {
            old->deleteLater();
        });
        old->stop();
        if (old->isFinished()) {
            old->deleteLater();
        }
    }
    admission.reset();
    inputBuffer.clear();
}

void Session::Impl::cancelRecovery() {
    restartTimer.stop();
    restartPending = false;
    restartAttempts = 0;
    restartDelay = 0;
    healthy.invalidate();
}

void Session::Impl::restart() {
    if (!restartPending || state != 3 || paused || asset.isEmpty()) {
        return;
    }
    restartPending = false;
    // Do not overlap a replacement with a supervisor still retiring. In
    // particular, a driver stall must not grow the process/resource budget.
    if (retiring && !retiring->isFinished()) {
        error = "Scene3D previous worker has not exited; retry after it finishes";
        publish();
        return;
    }
    failedDevice.Reset();
    state = 1;
    error.clear();
    publish();
}

void Session::Impl::fail(const QString& reason, bool recoverable) {
    if (state == 3) {
        return;
    }
    if (healthy.isValid() && healthy.elapsed() >= kStableMilliseconds) {
        restartAttempts = 0;
    }
    healthy.invalidate();
    closeWorker();
    pool.clear();
    failedDevice = device;
    device.Reset();
    size = {};
    state = 3;
    error = reason.left(512);
    if (recoverable && !asset.isEmpty() && restartAttempts < kRestartDelays.size()) {
        restartDelay = kRestartDelays[restartAttempts++];
        restartPending = true;
        if (!paused) {
            restartTimer.start(restartDelay);
        }
        error = QString("%1\nAutomatic retry %2/%3 after %4 s")
                    .arg(error.left(350))
                    .arg(restartAttempts)
                    .arg(kRestartDelays.size())
                    .arg(restartDelay / 1000);
    } else if (recoverable) {
        error = QString("%1\nAutomatic retries stopped; use Retry to try again").arg(error.left(400));
    }
    publish();
}

void Session::Impl::send(QJsonObject message) {
    if (!socket) {
        return;
    }
    message["epoch"] = QString::number(epoch);
    const auto packet = renderbridge::encode(message);
    if (packet.isEmpty() || socket->bytesToWrite() > renderbridge::kMaxPacket * 2) {
        fail("Scene3D control queue exceeded its limit");
        return;
    }
    socket->write(packet);
}

void Session::Impl::start() {
    admission = std::make_shared<Admission>();
    const auto required = (pool.bytes() > 16ull * 1024 * 1024 ? 256ull : 192ull) * 1024 * 1024;
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIAdapter3> memoryAdapter;
    DXGI_QUERY_VIDEO_MEMORY_INFO memory{};
    DXGI_ADAPTER_DESC description{};
    constexpr std::uint64_t headroom = 64ull << 20;
    if (FAILED(device.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(&adapter)) ||
        FAILED(adapter->GetDesc(&description)) || FAILED(adapter.As(&memoryAdapter)) ||
        FAILED(memoryAdapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memory)) ||
        memory.CurrentUsage > memory.Budget || memory.Budget - memory.CurrentUsage < headroom ||
        !admission->reserve(description.AdapterLuid, memory.Budget - memory.CurrentUsage - headroom, required)) {
        fail("Scene3D adapter memory budget is unavailable or has insufficient headroom");
        return;
    }
    if (!pool.holdLifetime(admission)) {
        fail(QString::fromStdString(pool.error()));
        return;
    }
    hello = false;
    const auto desktopName = "CyberDesktop.Scene3D." + QUuid::createUuid().toString(QUuid::WithoutBraces);
    admission->desktop.reset(
        CreateDesktopW(reinterpret_cast<LPCWSTR>(desktopName.utf16()), nullptr, nullptr, 0, GENERIC_ALL, nullptr));
    job.reset(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    limits.ProcessMemoryLimit = 1024ull * 1024 * 1024;
    if (!job || !admission->desktop ||
        !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        fail("Cannot establish Scene3D process limits");
        return;
    }
    const auto endpoint = QString("cyber-scene3d-%1-%2")
                              .arg(QCoreApplication::applicationPid())
                              .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!server.listen(endpoint)) {
        fail("Cannot create the Scene3D control channel");
        return;
    }
    process = new renderbridge::WorkerProcess(owner.workerOverride.isEmpty()
                                                  ? QCoreApplication::applicationDirPath() + "/cyber_scene3d_host.exe"
                                                  : owner.workerOverride,
                                              endpoint, desktopName, job.get(), this);
    const QPointer<renderbridge::WorkerProcess> worker = process;
    connect(process, &QThread::finished, this, [this, worker] {
        if (worker && process == worker) {
            fail(worker->error().isEmpty() ? "Scene3D process exited unexpectedly" : worker->error(), true);
        }
    });
    state = 1;
    loading.start();
    progress.start();
    health.start();
    process->start();
}

void Session::Impl::receive(const QJsonObject& message) {
    if (!process || state == 3) {
        return;
    }
    const auto type = message.value("type").toString();
    if (type == "hello" && !hello && state == 1 && message.value("version").toInt() == 1) {
        hello = true;
        Handle child(OpenProcess(PROCESS_DUP_HANDLE, FALSE, DWORD(process->processId())), &CloseHandle);
        std::array<std::uint64_t, 3> duplicated{};
        if (!child || !pool.duplicateHandles(child.get(), duplicated)) {
            fail("Cannot transfer Scene3D surfaces");
            return;
        }
        QJsonArray handles;
        for (const auto handle : duplicated) {
            handles.append(QString::number(handle));
        }
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC description{};
        if (FAILED(device.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&description))) {
            fail("Cannot identify the Scene3D adapter");
            return;
        }
        send({{"type", "load"},
              {"version", 1},
              {"asset", asset},
              {"options", effectiveOptions()},
              {"width", size.width()},
              {"height", size.height()},
              {"handles", handles},
              {"adapterLow", static_cast<qint64>(description.AdapterLuid.LowPart)},
              {"adapterHigh", static_cast<int>(description.AdapterLuid.HighPart)},
              {"gpuBudget", QString::number(admission->gpu - pool.bytes())},
              {"fault", owner.injectedFault}});
        return;
    }
    if (message.value("epoch").toString() != QString::number(epoch)) {
        fail("Scene3D response belongs to a stale output epoch");
        return;
    }
    if (type == "progress" && state == 1) {
        progress.restart();
    } else if (type == "ready" && state == 1) {
        // Keep the most recently synchronized camera/world until a replacement
        // actually reports new state; loading failures must not erase recovery.
        for (auto it = message.begin(); it != message.end(); ++it) {
            information[it.key()] = it.value();
        }
        ready = true;
        frameExpected = true;
        progress.restart();
    } else if (type == "frame" && ready) {
        bool valid = false;
        const auto next = message.value("sequence").toString().toULongLong(&valid);
        if (!valid || !pool.enqueue(message.value("slot").toInt(-1), next,
                                    message.value("inputSequence").toString().toULongLong())) {
            fail("Invalid Scene3D frame sequence");
            return;
        }
        sequence = next;
        information["cpuMs"] = message.value("cpuMs");
        information["gpuMs"] = message.value("gpuMs");
        information["gpuSamples"] = message.value("gpuSamples");
        information["gpuBytes"] = message.value("gpuBytes");
        information["privateBytes"] = message.value("privateBytes");
        information["selectedNode"] = message.value("selectedNode");
        information["hit"] = message.value("hit");
        information["yaw"] = message.value("yaw");
        information["pitch"] = message.value("pitch");
        information["distance"] = message.value("distance");
        information["continuous"] = message.value("continuous");
        information["physicsActive"] = message.value("physicsActive");
        information["selectedEntity"] = message.value("selectedEntity");
        if (message.contains("spaceCreature")) {
            information["spaceCreature"] = message.value("spaceCreature");
        }
        if (message.contains("audioWaves")) {
            information["audioWaves"] = message.value("audioWaves");
        }
        if (message.contains("fountain")) {
            information["fountain"] = message.value("fountain");
        }
        if (message.contains("world")) {
            information["world"] = message.value("world");
        }
        progress.restart();
        if (!pendingClock.isValid()) {
            pendingClock.start();
        }
        publish();
    } else if (type == "command-rejected" && ready) {
        information["worldCommandError"] = message.value("message").toString().left(256);
        information["worldCommandRejectedSequence"] = message.value("inputSequence");
        frameExpected = information.value("continuous").toBool() && !effectiveOptions().value("paused").toBool();
        if (!frameExpected) {
            health.stop();
        }
        publish();
    } else if (type == "error") {
        fail(message.value("message").toString("Scene3D loading failed"));
    } else {
        fail("Unexpected Scene3D protocol state");
    }
}

ID3D11ShaderResourceView* Session::Impl::texture(ID3D11Device* graphics, ID3D11DeviceContext* context,
                                                 const QSize& output, bool* changed) {
    if (changed) {
        *changed = false;
    }
    if (state == 3 && !restartPending && graphics && failedDevice && graphics != failedDevice.Get() &&
        (!retiring || retiring->isFinished())) {
        failedDevice.Reset();
        state = 1;
        error.clear();
    }
    if (paused || asset.isEmpty() || state == 3 || !graphics || !context) {
        return nullptr;
    }
    if (output.width() <= 0 || output.height() <= 0 || output.width() > 2048 || output.height() > 2048) {
        fail("Scene3D output exceeds the 2048 pixel edge budget");
        return nullptr;
    }
    if (device.Get() == graphics && size != output && size.isValid()) {
        if (pendingSize != output || (!resizeTimer.isActive() && !resizeReady)) {
            pendingSize = output;
            resizeReady = false;
            resizeTimer.start();
        }
        if (!resizeReady) {
            return pool.view();
        }
    }
    if (!pool.matches(graphics, output.width(), output.height())) {
        closeWorker();
        pool.clear();
        ++epoch;
        sequence = 0;
        retries = 0;
        pendingClock.invalidate();
        device = graphics;
        size = output;
        if (!pool.reset(graphics, output.width(), output.height(), DXGI_FORMAT_B8G8R8A8_UNORM)) {
            fail(QString::fromStdString(pool.error()));
            return nullptr;
        }
        start();
    }
    const auto adopted = pool.adopt(context);
    if (adopted.failed) {
        fail(QString::fromStdString(pool.error()), true);
        return nullptr;
    }
    for (unsigned index = 0; index < adopted.count; ++index) {
        const auto& frame = adopted.retired[index];
        if (frame.adopted) {
            ++frames;
            inputSequence = frame.input;
            if (state != 2) {
                publish();
            }
            state = 2;
            if (!healthy.isValid()) {
                healthy.start();
            }
            frameExpected = information.value("continuous").toBool() && !effectiveOptions().value("paused").toBool();
            if (!frameExpected) {
                health.stop();
            }
        }
        send({{"type", "ack"}, {"slot", frame.slot}, {"sequence", QString::number(frame.sequence)}});
    }
    if (adopted.pending && !retry.isActive()) {
        if (pendingClock.isValid() && pendingClock.elapsed() > 1500) {
            fail("Scene3D GPU output did not become available before its deadline", true);
            return nullptr;
        }
        retry.start(std::min(32U, 4U << std::min(3U, retries++)));
    } else if (!adopted.pending) {
        retries = 0;
        pendingClock.invalidate();
    }
    if (changed) {
        *changed = adopted.changed;
    }
    return pool.view();
}

Session::Session(QObject* parent) : QObject(parent), impl_(std::make_unique<Impl>(*this)) {}

Session::~Session() = default;

void Session::configure(const QString& asset, const QJsonObject& options, bool retryFailed) {
    auto nextDefinition = options;
    auto previousDefinition = impl_->options;
    nextDefinition.remove("paused");
    previousDefinition.remove("paused");
    const bool preserve = impl_->state == 3 && asset == impl_->asset &&
                          options.value("world") == impl_->options.value("world") &&
                          (options.value("worldState").toObject().isEmpty() ||
                           options.value("worldState") == impl_->information.value("world"));
    const bool reload = asset != impl_->asset ||
                        (impl_->state == 3 && (retryFailed || nextDefinition != previousDefinition)) ||
                        options.value("world") != impl_->options.value("world") ||
                        (!options.value("worldState").toObject().isEmpty() &&
                         options.value("worldState").toObject().value("entities") !=
                             impl_->information.value("world").toObject().value("entities"));
    for (const auto* property : {"yaw", "pitch", "distance"}) {
        if (options.value(property) != impl_->options.value(property)) {
            impl_->information[property] = options.value(property);
        }
    }
    impl_->asset = asset;
    impl_->options = options;
    if (reload || asset.isEmpty()) {
        // A same-asset explicit retry retains the synchronized state. A new
        // asset/world configuration starts with its own authoritative options.
        const auto previous = impl_->information;
        impl_->cancelRecovery();
        impl_->closeWorker();
        impl_->pool.clear();
        impl_->device.Reset();
        impl_->failedDevice.Reset();
        impl_->size = {};
        impl_->state = asset.isEmpty() ? 0 : 1;
        impl_->error.clear();
        impl_->information = preserve ? previous : QJsonObject{};
        impl_->publish();
    } else if (impl_->ready) {
        impl_->frameExpected = true;
        impl_->progress.restart();
        impl_->health.start();
        impl_->send({{"type", "options"}, {"options", impl_->effectiveOptions()}});
    }
}

void Session::Impl::flushInput() {
    inputTimer.stop();
    if (pendingInput.isEmpty() || !ready || paused) {
        pendingInput = {};
        return;
    }
    frameExpected = true;
    progress.restart();
    health.start();
    auto command = std::exchange(pendingInput, {});
    command["type"] = "input";
    send(command);
}

void Session::input(const QJsonObject& event) {
    if (!impl_->ready || impl_->paused) {
        return;
    }
    if (event.value("kind").toInt(-1) == 0) {
        impl_->pendingInput = event;
        if (!impl_->inputTimer.isActive()) {
            impl_->inputTimer.start();
        }
    } else {
        impl_->flushInput();
        impl_->pendingInput = event;
        impl_->flushInput();
    }
}

void Session::worldCommand(const QJsonObject& command, std::uint64_t inputSequence) {
    if (!impl_->ready || impl_->paused) {
        return;
    }
    impl_->flushInput();
    impl_->information.remove("worldCommandError");
    impl_->information.remove("worldCommandRejectedSequence");
    impl_->frameExpected = true;
    impl_->progress.restart();
    impl_->health.start();
    impl_->send({{"type", "world"}, {"command", command}, {"inputSequence", QString::number(inputSequence)}});
}

void Session::setPaused(bool paused) {
    if (paused == impl_->paused) {
        return;
    }
    impl_->paused = paused;
    if (paused) {
        impl_->restartTimer.stop();
        impl_->healthy.invalidate();
        impl_->resizeTimer.stop();
        impl_->resizeReady = false;
        impl_->inputTimer.stop();
        impl_->pendingInput = {};
        impl_->retry.stop();
        impl_->health.stop();
        impl_->idle.start();
    } else {
        impl_->idle.stop();
        if (impl_->restartPending) {
            impl_->restartTimer.start(impl_->restartDelay);
        }
    }
    if (impl_->ready) {
        impl_->send({{"type", "options"}, {"options", impl_->effectiveOptions()}});
        impl_->progress.restart();
        if (!paused) {
            impl_->frameExpected = true;
            impl_->health.start();
        }
    }
    impl_->publish();
}

void Session::stop() {
    impl_->cancelRecovery();
    impl_->idle.stop();
    impl_->closeWorker();
    impl_->pool.clear();
    impl_->device.Reset();
    impl_->failedDevice.Reset();
    impl_->size = {};
    impl_->state = 0;
}

bool Session::canRetry() const {
    return impl_->state == 3 && !impl_->restartPending && !impl_->asset.isEmpty() &&
           (!impl_->retiring || impl_->retiring->isFinished());
}

bool Session::retry() {
    if (!canRetry()) {
        return false;
    }
    impl_->cancelRecovery();
    impl_->restartPending = true;
    if (!impl_->paused) {
        impl_->restartTimer.start(0);
    }
    impl_->publish();
    return true;
}

ID3D11ShaderResourceView* Session::texture(ID3D11Device* device, ID3D11DeviceContext* context, const QSize& size,
                                           bool* changed) {
    if ((impl_->asset == "builtin:audio-waves" || impl_->asset == "builtin:space-creature") && size.width() > 0 &&
        size.height() > 0 && (size.width() > 2048 || size.height() > 2048)) {
        return impl_->texture(device, context, size.scaled(2048, 2048, Qt::KeepAspectRatio), changed);
    }
    return impl_->texture(device, context, size, changed);
}

QJsonObject Session::snapshot() const {
    auto result = impl_->information;
    result["state"] = static_cast<int>(impl_->state);
    result["message"] = impl_->error;
    result["frames"] = QString::number(impl_->frames);
    result["epoch"] = QString::number(impl_->epoch);
    result["inputSequence"] = QString::number(impl_->inputSequence);
    result["hostGpuBytes"] = QString::number(impl_->pool.bytes());
    result["pid"] = impl_->process ? impl_->process->processId() : 0;
    result["hostPaused"] = impl_->paused;
    result["restartAttempts"] = int(impl_->restartAttempts);
    result["restartPending"] = impl_->restartPending;
    result["restartDelayMs"] = impl_->restartDelay;
    result["retryAvailable"] = canRetry();
    result["activeTimers"] = int(impl_->health.isActive()) + int(impl_->retry.isActive()) +
                             int(impl_->idle.isActive()) + int(impl_->inputTimer.isActive()) +
                             int(impl_->resizeTimer.isActive()) + int(impl_->restartTimer.isActive());
    return result;
}

void Session::resourceAccount(void* context, void* (*reserve)(void*, std::uint64_t)) {
    impl_->pool.resourceAccount(context, reserve);
}

unsigned Session::state() const {
    return impl_->state;
}

int Session::selectedNode() const {
    return impl_->information.value("selectedNode").toInt(-1);
}

std::uint64_t Session::inputSequence() const {
    return impl_->inputSequence;
}

std::uint64_t Session::epoch() const {
    return impl_->epoch;
}

}  // namespace cd::scene3d
