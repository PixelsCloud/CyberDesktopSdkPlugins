#include "libraries/cyberlyrics/src/KugouLocalSeek.h"

#include <Windows.h>
#include <Winsock2.h>
#include <cpr/cpr.h>
#include <iphlpapi.h>

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "libraries/cyberlyrics/src/KugouAudioSource.h"

namespace cyberlyrics::windowsmedia {
namespace {
using namespace std::chrono_literals;
constexpr int kMaxResponseBytes = 8192;

bool ownsListener(DWORD pid, int port) {
    DWORD size = 0;
    if (GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) !=
            ERROR_INSUFFICIENT_BUFFER ||
        size > 1024 * 1024) {
        return false;
    }
    std::vector<std::max_align_t> storage((size + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto* table = reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(storage.data());
    if (GetExtendedTcpTable(table, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR) {
        return false;
    }
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const auto& row = table->table[i];
        if (row.dwOwningPid == pid && row.dwLocalAddr == htonl(INADDR_LOOPBACK) &&
            ntohs(static_cast<u_short>(row.dwLocalPort)) == port) {
            return true;
        }
    }
    return false;
}

struct Endpoint {
    DWORD pid = 0;
    int port = 0;
    std::string token;
};

std::optional<Endpoint> readEndpoint(const QString& path, DWORD pid) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxResponseBytes) {
        return std::nullopt;
    }
    const auto json = QJsonDocument::fromJson(file.read(kMaxResponseBytes)).object();
    const auto port = json.value(QStringLiteral("port")).toInt();
    const auto token = json.value(QStringLiteral("token")).toString();
    if (json.value(QStringLiteral("pid")).toString().toULong() != pid || port < 1 || port > 65535 ||
        json.value(QStringLiteral("addr")).toString() != QStringLiteral("127.0.0.1:%1").arg(port) || token.isEmpty() ||
        token.size() > 256 || token.contains(u'\r') || token.contains(u'\n') || !ownsListener(pid, port)) {
        return std::nullopt;
    }
    return Endpoint{pid, port, token.toStdString()};
}

QJsonObject requestSeek(const Endpoint& endpoint, double target) {
    if (!ownsListener(endpoint.pid, endpoint.port)) {
        return {};
    }
    cpr::Session request;
    request.SetUrl(cpr::Url{"http://127.0.0.1:" + std::to_string(endpoint.port) + "/v1/player/seek"});
    request.SetProxies(cpr::Proxies{{"http", ""}});
    request.SetRedirect(cpr::Redirect{false});
    request.SetTimeout(cpr::Timeout{700});
    request.SetHeader({{"Content-Type", "application/json"}, {"X-Kugou-Token", endpoint.token}});
    std::string bytes;
    request.SetWriteCallback(cpr::WriteCallback{[&](std::string_view chunk, intptr_t) {
        if (bytes.size() + chunk.size() > kMaxResponseBytes) {
            return false;
        }
        bytes.append(chunk);
        return true;
    }});
    const QJsonObject body{{QStringLiteral("action"), QStringLiteral("seek")},
                           {QStringLiteral("position_ms"), qRound64(target * 1000)}};
    request.SetBody(cpr::Body{QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString()});
    const auto response = request.Post();
    if (response.status_code != 200 || response.error) {
        return {};
    }
    const auto json = QJsonDocument::fromJson(QByteArray::fromStdString(bytes)).object();
    const auto data = json.value(QStringLiteral("data")).toObject();
    return json.value(QStringLiteral("code")).toInt(-1) == 0 && data.value(QStringLiteral("accepted")).toBool()
               ? data
               : QJsonObject{};
}

std::optional<KugouPosition> readPosition(const QJsonObject& response, double target) {
    const double actual = response.value(QStringLiteral("position_ms")).toDouble(-1) / 1000;
    const double duration = response.value(QStringLiteral("duration_ms")).toDouble(-1) / 1000;
    const double applied = response.value(QStringLiteral("target_position_ms")).toDouble(-1) / 1000;
    if (!(duration > 0) || duration > 86400 || actual < 0 || actual > duration || applied < 0 || applied > duration ||
        std::abs(std::min(target, duration) - applied) > 1 || std::abs(applied - actual) > 1.25) {
        return std::nullopt;
    }
    return KugouPosition{actual, duration, GetTickCount64()};
}
}  // namespace

struct KugouLocalSeek::Impl {
    std::unique_ptr<QTemporaryDir> directory;
    std::optional<Endpoint> endpoint;
    DWORD handshakePid = 0;
};

KugouLocalSeek::KugouLocalSeek() : impl_(std::make_unique<Impl>()) {}

KugouLocalSeek::~KugouLocalSeek() = default;

std::optional<KugouPosition> KugouLocalSeek::seek(double seconds, std::stop_token stop) {
    if (!std::isfinite(seconds) || seconds < 0 || seconds > 86400 || stop.stop_requested()) {
        return std::nullopt;
    }
    const DWORD pid = kugouWindowProcess(FindWindowW(L"kugou_ui", nullptr));
    if (!pid) {
        return std::nullopt;
    }
    if (!impl_->endpoint || impl_->endpoint->pid != pid || !ownsListener(pid, impl_->endpoint->port)) {
        impl_->endpoint.reset();
        bool launch = false;
        if (!impl_->directory || impl_->handshakePid != pid) {
            impl_->directory = std::make_unique<QTemporaryDir>();
            impl_->handshakePid = pid;
            launch = true;
        }
        if (!impl_->directory->isValid()) {
            impl_->directory.reset();
            return std::nullopt;
        }
        const QString path = impl_->directory->filePath(QStringLiteral("player.json"));
        if (launch) {
            const auto payload =
                QJsonDocument(QJsonObject{{QStringLiteral("out"), path}}).toJson(QJsonDocument::Compact);
            QProcess handoff;
            handoff.setProgram(kugouProcessImage(pid));
            handoff.setWorkingDirectory(QFileInfo(handoff.program()).absolutePath());
            handoff.setArguments({QStringLiteral("kugou://workbuddy?p=") + QString::fromLatin1(payload.toBase64())});
            handoff.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
                args->flags |= CREATE_NO_WINDOW;
                args->startupInfo->dwFlags |= STARTF_USESHOWWINDOW;
                args->startupInfo->wShowWindow = SW_HIDE;
            });
            if (handoff.program().isEmpty() || !handoff.startDetached()) {
                impl_->directory.reset();
                return std::nullopt;
            }
        }
        const auto deadline = std::chrono::steady_clock::now() + 10s;
        while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) {
            impl_->endpoint = readEndpoint(path, pid);
            if (impl_->endpoint) {
                break;
            }
            std::this_thread::sleep_for(100ms);
        }
    }
    if (!impl_->endpoint || stop.stop_requested()) {
        return std::nullopt;
    }
    const auto first = requestSeek(*impl_->endpoint, seconds);
    if (first.isEmpty()) {
        impl_->directory.reset();
        impl_->endpoint.reset();
        return std::nullopt;
    }
    if (auto actual = readPosition(first, seconds)) {
        return actual;
    }
    // The local API reports the position before each command. The second sample
    // confirms the first jump while keeping both requests at the same target.
    for (int i = 0; i < 4 && !stop.stop_requested(); ++i) {
        std::this_thread::sleep_for(100ms);
    }
    return stop.stop_requested() ? std::nullopt : readPosition(requestSeek(*impl_->endpoint, seconds), seconds);
}
}  // namespace cyberlyrics::windowsmedia
