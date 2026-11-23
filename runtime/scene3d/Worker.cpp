#include <Windows.h>
#include <d3d11_4.h>
#include <psapi.h>
#include <werapi.h>
#include <wrl/client.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QString>
#include <QTimer>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>

#include "runtime/render-bridge/Packet.h"
#include "runtime/render-bridge/ProducerPool.h"
#include "runtime/scene3d/Engine.h"

namespace {
using cd::scene3d::Engine;
using Microsoft::WRL::ComPtr;

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::uint64_t privateBytes() {
    PROCESS_MEMORY_COUNTERS_EX information{};
    information.cb = sizeof(information);
    return GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&information),
                                sizeof(information))
               ? information.PrivateUsage
               : 0;
}

class Worker final : public QObject {
public:
    explicit Worker(const QString& endpoint);

private:
    QLocalSocket socket_;
    QTimer timer_;
    QByteArray input_;
    QString epoch_, inputSequence_;
    std::unique_ptr<Engine> engine_;
    cd::renderbridge::ProducerPool producer_;
    QJsonObject options_, lastWorld_;
    QElapsedTimer cadence_, elapsed_, busy_;
    qint64 next_ = 0;
    double time_ = 0, simulationTime_ = 0;
    std::uint64_t sequence_ = 0;
    bool dirty_ = true, cached_ = false;
    unsigned busyRetries_ = 0, samples_ = 0, cpuSamples_ = 0, diagnosticFrames_ = 0;
    std::uint64_t measuredPrivate_ = 0;
    ComPtr<ID3D11Query> begin_, end_, disjoint_;
    bool queryPending_ = false;
    double gpuMs_ = -1;
#ifdef CD_SCENE3D_TEST_WORKER
    QString fault_;
#endif

    void send(QJsonObject message);
    void receive(const QJsonObject& message);
    void configure(const QJsonObject& options);
    void schedule(bool immediate);
    void render();
    void fail(const std::exception& error);
    bool animating() const;
    void startMeasurement();
    void finishMeasurement();
};

Worker::Worker(const QString& endpoint) {
    socket_.setReadBufferSize(cd::renderbridge::kMaxPacket * 4);
    timer_.setSingleShot(true);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&socket_, &QLocalSocket::connected, this, [this, endpoint] {
        ULONG peer = 0;
        if (!GetNamedPipeServerProcessId(reinterpret_cast<HANDLE>(socket_.socketDescriptor()), &peer) ||
            endpoint.section('-', 2, 2).toULongLong() != peer) {
            QCoreApplication::exit(2);
            return;
        }
        send({{"type", "hello"}, {"version", 1}});
    });
    connect(&socket_, &QLocalSocket::readyRead, this, [this] {
        input_ += socket_.read(cd::renderbridge::kMaxPacket * 4 + 1);
        if (!cd::renderbridge::consume(input_, [this](const QJsonObject& message) {
                try {
                    receive(message);
                } catch (const std::exception& error) {
                    fail(error);
                }
            })) {
            QCoreApplication::exit(2);
        }
    });
    connect(&socket_, &QLocalSocket::disconnected, QCoreApplication::instance(), &QCoreApplication::quit);
    connect(&socket_, &QLocalSocket::errorOccurred, this, [](QLocalSocket::LocalSocketError) {
        QCoreApplication::exit(3);
    });
    connect(&timer_, &QTimer::timeout, this, [this] {
        try {
            render();
        } catch (const std::exception& error) {
            fail(error);
        }
    });
    socket_.connectToServer(endpoint);
}

void Worker::send(QJsonObject message) {
    if (!epoch_.isEmpty()) {
        message["epoch"] = epoch_;
    }
    const auto packet = cd::renderbridge::encode(message);
    if (packet.isEmpty() || socket_.bytesToWrite() > cd::renderbridge::kMaxPacket * 2) {
        QCoreApplication::exit(4);
        return;
    }
    socket_.write(packet);
    socket_.flush();
}

void Worker::fail(const std::exception& error) {
    timer_.stop();
    send({{"type", "error"}, {"message", QString::fromUtf8(error.what()).left(512)}});
}

bool Worker::animating() const {
    return engine_ && engine_->needsFrame();
}

void Worker::receive(const QJsonObject& message) {
    const auto type = message.value("type").toString();
    if (type == "load") {
        require(!engine_ && epoch_.isEmpty() && message.value("version").toInt() == 1,
                "Duplicate or invalid Scene3D load");
        epoch_ = message.value("epoch").toString();
        require(!epoch_.isEmpty() && epoch_.size() <= 20, "Invalid Scene3D epoch");
#ifdef CD_SCENE3D_TEST_WORKER
        fault_ = message.value("fault").toString();
        if (fault_ == "crash") {
            RaiseFailFastException(nullptr, nullptr, 0);
        }
        if (fault_ == "hang") {
            Sleep(INFINITE);
        }
#endif
        const auto width = message.value("width").toInt(), height = message.value("height").toInt();
        require(width > 0 && height > 0 && width <= 2048 && height <= 2048, "Invalid Scene3D output size");
        bool validBudget = false;
        const auto budget = message.value("gpuBudget").toString().toULongLong(&validBudget);
        require(validBudget && budget > 0 && budget <= 256ull * 1024 * 1024, "Invalid Scene3D GPU budget");
        send({{"type", "progress"}, {"stage", "asset validation"}});
        auto options = message.value("options").toObject();
        const auto identity = options.value("instanceId").toString();
        require(identity.size() <= 256, "Scene3D instance identity exceeds its limit");
        const auto digest = QCryptographicHash::hash(identity.toUtf8(), QCryptographicHash::Sha256).toHex();
        const auto cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/scene3d-v1/" +
                           QString::fromLatin1(digest) + ".bin";
        engine_ = std::make_unique<Engine>(
            width, height, message.value("adapterLow").toVariant().toUInt(), message.value("adapterHigh").toInt(),
            budget, message.value("asset").toString(), identity.isEmpty() ? QString{} : cache, options);
        const auto handles = message.value("handles").toArray();
        require(handles.size() == 3, "Invalid Scene3D output handles");
        std::array<std::uint64_t, 3> values{};
        for (unsigned index = 0; index < values.size(); ++index) {
            bool valid = false;
            values[index] = handles[index].toString().toULongLong(&valid);
            require(valid && values[index], "Invalid Scene3D output handle");
        }
        require(producer_.open(engine_->device(), values, width, height, DXGI_FORMAT_B8G8R8A8_UNORM),
                producer_.error().c_str());
        auto information = engine_->information();
        information["type"] = "ready";
        measuredPrivate_ = privateBytes();
        information["privateBytes"] = QString::number(measuredPrivate_);
        send(information);
        configure(options);
#ifdef CD_SCENE3D_TEST_WORKER
        if (fault_ == "delayed-crash" || fault_ == "delayed-hang") {
            QTimer::singleShot(1500, this, [this] {
                if (fault_ == "delayed-crash") {
                    RaiseFailFastException(nullptr, nullptr, 0);
                } else {
                    Sleep(INFINITE);
                }
            });
        }
#endif
        return;
    }
    require(engine_ && message.value("epoch").toString() == epoch_, "Scene3D command has a stale epoch");
    if (type == "options") {
        configure(message.value("options").toObject());
    } else if (type == "input") {
        require(options_.value("interactive").toBool(), "Scene3D interaction is disabled");
        inputSequence_ = message.value("inputSequence").toString();
        require(inputSequence_.size() <= 20, "Invalid Scene3D input sequence");
        engine_->input(message);
        dirty_ = true;
        schedule(true);
    } else if (type == "world") {
        const auto sequence = message.value("inputSequence").toString();
        require(!sequence.isEmpty() && sequence.size() <= 20, "Invalid shared-scene command sequence");
        try {
            const bool wasActive = animating();
            engine_->worldCommand(message.value("command").toObject());
            inputSequence_ = sequence;
            if (!wasActive) {
                elapsed_.restart();
            }
            dirty_ = true;
            // Spectrum updates reuse the scheduled frame, preserving the chosen
            // presentation cadence instead of rendering once more per FFT.
            const auto effect = message.value("command").toObject().value("type");
            if ((effect != "fountain" && effect != "audio-waves" && effect != "space-creature") || !wasActive ||
                !timer_.isActive()) {
                schedule(true);
            }
        } catch (const std::exception& error) {
            send({{"type", "command-rejected"},
                  {"inputSequence", sequence},
                  {"message", QString::fromUtf8(error.what()).left(256)}});
        }
    } else if (type == "ack") {
        bool valid = false;
        const auto sequence = message.value("sequence").toString().toULongLong(&valid);
        require(valid && sequence && producer_.acknowledge(message.value("slot").toInt(-1), sequence),
                "Invalid Scene3D output acknowledgement");
        if (!timer_.isActive() && (dirty_ || animating())) {
            schedule(true);
        }
    } else {
        throw std::runtime_error("Unexpected Scene3D command");
    }
}

void Worker::configure(const QJsonObject& options) {
    const int fps = options.value("fps").toInt(30);
    const double speed = options.value("speed").toDouble(1);
    require((fps == 30 || fps == 60) && std::isfinite(speed) && speed >= 0 && speed <= 4,
            "Invalid Scene3D cadence or animation speed");
    if (options_.value("animation") != options.value("animation")) {
        time_ = 0;
    }
    cached_ = cached_ && options_.value("shadows") == options.value("shadows") &&
              options_.value("ibl") == options.value("ibl");
    options_ = options;
    engine_->configure(options);
    elapsed_.restart();
    cadence_.restart();
    next_ = 0;
    dirty_ = true;
    schedule(true);
}

void Worker::schedule(bool immediate) {
    if (!engine_ || (!dirty_ && !animating())) {
        timer_.stop();
        return;
    }
    if (immediate) {
        if (!timer_.isActive() || timer_.remainingTime() > 1) {
            timer_.start(0);
        }
    } else {
        const auto interval = 1000000000ll / options_.value("fps").toInt(30);
        const auto now = cadence_.nsecsElapsed();
        next_ = std::max(next_ + interval, now + 1000000);
        timer_.start(int(std::max(1ll, (next_ - now + 999999) / 1000000)));
    }
}

void Worker::startMeasurement() {
    if (!options_.value("diagnostics").toBool() || samples_ >= 64 || diagnosticFrames_ >= 128) {
        return;
    }
    if (queryPending_) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
        UINT64 first = 0, last = 0;
        if (engine_->context()->GetData(disjoint_.Get(), &disjoint, sizeof(disjoint), D3D11_ASYNC_GETDATA_DONOTFLUSH) ==
                S_OK &&
            !disjoint.Disjoint && disjoint.Frequency &&
            engine_->context()->GetData(begin_.Get(), &first, sizeof(first), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
            engine_->context()->GetData(end_.Get(), &last, sizeof(last), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK) {
            gpuMs_ = double(last - first) * 1000 / double(disjoint.Frequency);
            ++samples_;
            queryPending_ = false;
        }
    }
    if (!begin_) {
        D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP, 0};
        require(SUCCEEDED(engine_->device()->CreateQuery(&query, &begin_)) &&
                    SUCCEEDED(engine_->device()->CreateQuery(&query, &end_)),
                "Cannot allocate Scene3D timestamp queries");
        query.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        require(SUCCEEDED(engine_->device()->CreateQuery(&query, &disjoint_)),
                "Cannot allocate the Scene3D disjoint query");
    }
    if (!queryPending_) {
        engine_->context()->Begin(disjoint_.Get());
        engine_->context()->End(begin_.Get());
    }
}

void Worker::finishMeasurement() {
    if (begin_ && !queryPending_ && samples_ < 64 && diagnosticFrames_ < 128 &&
        options_.value("diagnostics").toBool()) {
        engine_->context()->End(end_.Get());
        engine_->context()->End(disjoint_.Get());
        queryPending_ = true;
    }
}

void Worker::render() {
    if (!engine_ || (!dirty_ && !animating())) {
        return;
    }
    int slot = -1;
    for (int index = 0; index < 3; ++index) {
        const auto acquired = producer_.acquire(index);
        require(acquired >= 0, producer_.error().c_str());
        if (acquired == 1) {
            slot = index;
            break;
        }
    }
    if (slot < 0) {
        // Full pools wait for an acknowledgement. A free slot whose GPU key is
        // not ready uses one bounded, coalesced backoff rather than busy polling.
        if (!producer_.full()) {
            if (!busy_.isValid()) {
                busy_.start();
            }
            require(busy_.elapsed() < 1500, "Scene3D producer surface did not become available");
            timer_.start(std::min(32U, 4U << std::min(3U, busyRetries_++)));
        }
        return;
    }
    busy_.invalidate();
    busyRetries_ = 0;
#ifdef CD_SCENE3D_TEST_WORKER
    if (fault_ == "owned-crash") {
        RaiseFailFastException(nullptr, nullptr, 0);
    }
    if (fault_ == "owned-hang") {
        Sleep(INFINITE);
    }
    if (fault_ == "device-loss") {
        // Recovery boundary injection only: never provoke a driver reset.
        throw std::runtime_error("Injected isolated Scene3D device-loss boundary");
    }
#endif
    const double actualDelta = elapsed_.isValid() ? std::max(0., elapsed_.nsecsElapsed() / 1e9) : 0;
    const double delta = std::min(.05, actualDelta);
    elapsed_.restart();
    if (animating()) {
        if (options_.value("animate").toBool()) {
            time_ += delta * options_.value("speed").toDouble(1);
        }
        simulationTime_ += actualDelta;
    }
    QElapsedTimer submitted;
    const bool diagnostics = options_.value("diagnostics").toBool();
    const bool measureCpu = diagnostics && cpuSamples_ < 64;
    startMeasurement();
    if (measureCpu) {
        submitted.start();
    }
    engine_->render(time_, simulationTime_);
    engine_->context()->CopyResource(producer_.texture(slot), engine_->output());
    finishMeasurement();
    require(producer_.publish(engine_->context(), slot, ++sequence_), producer_.error().c_str());
    const double cpu = measureCpu ? submitted.nsecsElapsed() / 1e6 : -1;
    if (measureCpu) {
        ++cpuSamples_;
    }
    if (sequence_ == 1 || (diagnostics && sequence_ % 16 == 0 && cpuSamples_ < 64)) {
        measuredPrivate_ = privateBytes();
    }
    auto frame = engine_->frameInformation();
    const auto world = frame.take("world").toObject();
    if (world != lastWorld_) {
        frame["world"] = world;
        lastWorld_ = world;
    }
    frame["type"] = "frame";
    frame["slot"] = slot;
    frame["sequence"] = QString::number(sequence_);
    frame["inputSequence"] = inputSequence_;
    frame["cpuMs"] = cpu;
    frame["gpuMs"] = gpuMs_;
    frame["gpuSamples"] = int(samples_);
    if (diagnostics && diagnosticFrames_ < 128) {
        ++diagnosticFrames_;
    }
    frame["privateBytes"] = QString::number(measuredPrivate_);
    send(frame);
    dirty_ = false;
    if (!cached_) {
        engine_->saveCache();
        cached_ = true;
    }
    schedule(false);
}
}  // namespace

int main(int argc, char** argv) {
    constexpr UINT mode = SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX;
    SetErrorMode(mode);
    if (!SetThreadErrorMode(mode, nullptr) || FAILED(WerSetFlags(WER_FAULT_REPORTING_NO_UI))) {
        return 2;
    }
    QCoreApplication application(argc, argv);
    QCoreApplication::setOrganizationName("PixelsCloud");
    QCoreApplication::setApplicationName("CyberScene3D");
    if (application.arguments().size() != 2) {
        return 2;
    }
    try {
        Worker worker(application.arguments()[1]);
        return application.exec();
    } catch (const std::exception&) {
        return 3;
    }
}
