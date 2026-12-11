#include "libraries/cyberlyrics/src/KugouAudioSource.h"

#include <Windows.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <winrt/base.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>

namespace cyberlyrics::windowsmedia {
namespace {
using Microsoft::WRL::ComPtr;

QString processPath(DWORD pid) {
    winrt::handle process{OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    std::array<wchar_t, 32768> path;
    DWORD length = static_cast<DWORD>(path.size());
    if (!process || !QueryFullProcessImageNameW(process.get(), 0, path.data(), &length)) {
        return {};
    }
    return QString::fromWCharArray(path.data(), int(length));
}

QString windowTrack(HWND window, DWORD pid) {
    DWORD owner = 0;
    if (!window || !GetWindowThreadProcessId(window, &owner) || owner != pid) {
        return {};
    }
    std::array<wchar_t, 1024> caption{};
    const int length = GetWindowTextW(window, caption.data(), int(caption.size()));
    QString text = QString::fromWCharArray(caption.data(), length).trimmed();
    const QString suffix = QStringLiteral(" - 酷狗音乐");
    if (!text.endsWith(suffix)) {
        return {};
    }
    text.chop(suffix.size());
    return text.contains(QStringLiteral(" - ")) ? text : QString{};
}

QString findTrack(HWND& cached, DWORD pid) {
    QString text = windowTrack(cached, pid);
    if (!text.isEmpty()) {
        return text;
    }
    HWND window = nullptr;
    for (int i = 0; i < 64; ++i) {
        window = FindWindowExW(nullptr, window, L"kugou_ui", nullptr);
        if (!window) {
            break;
        }
        text = windowTrack(window, pid);
        if (!text.isEmpty()) {
            cached = window;
            return text;
        }
    }
    cached = nullptr;
    return {};
}

bool hasOutput(IAudioSessionManager2& manager, DWORD windowPid, const QString& directory) {
    ComPtr<IAudioSessionEnumerator> sessions;
    int count = 0;
    if (FAILED(manager.GetSessionEnumerator(&sessions)) || FAILED(sessions->GetCount(&count))) {
        return false;
    }
    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> control;
        ComPtr<IAudioSessionControl2> identity;
        AudioSessionState state;
        DWORD pid = 0;
        if (FAILED(sessions->GetSession(i, &control)) || FAILED(control->GetState(&state)) ||
            state != AudioSessionStateActive || FAILED(control.As(&identity)) || FAILED(identity->GetProcessId(&pid)) ||
            !pid) {
            continue;
        }
        if (pid != windowPid) {
            const QString path = processPath(pid);
            if (!path.endsWith(QStringLiteral("\\KuGou.exe"), Qt::CaseInsensitive) ||
                !path.startsWith(directory, Qt::CaseInsensitive)) {
                continue;
            }
        }
        ComPtr<IAudioMeterInformation> meter;
        float peak = 0;
        if (SUCCEEDED(control.As(&meter)) && SUCCEEDED(meter->GetPeakValue(&peak)) && peak > 0) {
            return true;
        }
    }
    return false;
}

bool playing(DWORD windowPid, const QString& directory) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> devices;
    UINT count = 0;
    if (FAILED(
            CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&enumerator))) ||
        FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices)) ||
        FAILED(devices->GetCount(&count))) {
        return false;
    }
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        ComPtr<IAudioSessionManager2> manager;
        if (SUCCEEDED(devices->Item(i, &device)) &&
            SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_INPROC_SERVER, nullptr, &manager)) &&
            hasOutput(*manager.Get(), windowPid, directory)) {
            return true;
        }
    }
    return false;
}
}  // namespace

bool isKugouSource(const QString& source) {
    return source.compare(QStringLiteral("KuGou.exe"), Qt::CaseInsensitive) == 0 ||
           source.compare(QStringLiteral("KuGou"), Qt::CaseInsensitive) == 0 || source == QStringLiteral("酷狗音乐");
}

DWORD kugouWindowProcess(HWND window) {
    DWORD pid = 0;
    if (!window || !GetWindowThreadProcessId(window, &pid) ||
        !processPath(pid).endsWith(QStringLiteral("\\KuGou.exe"), Qt::CaseInsensitive)) {
        return 0;
    }
    return pid;
}

QString kugouProcessImage(DWORD pid) {
    const auto path = processPath(pid);
    return path.endsWith(QStringLiteral("\\KuGou.exe"), Qt::CaseInsensitive) ? path : QString{};
}

bool KugouAudioSource::matches(uint64_t generation) const {
    return sample_ && sample_->sessionGeneration == generation;
}

void KugouAudioSource::appendIfMissing(std::vector<MediaSnapshot>& snapshots, uint64_t& generation) {
    if (std::ranges::any_of(snapshots, [](const auto& s) {
            return s.source.contains(QStringLiteral("kugou"), Qt::CaseInsensitive) ||
                   s.source.contains(QStringLiteral("酷狗"));
        })) {
        sample_.reset();
        lastSignal_ = nextSample_ = 0;
        return;
    }
    const auto now = GetTickCount64();
    if (now >= nextSample_) {
        nextSample_ = now + 1000;
        const HWND window = FindWindowW(L"kugou_ui", nullptr);
        DWORD pid = 0;
        if (window) {
            GetWindowThreadProcessId(window, &pid);
        }
        const QString path = pid ? processPath(pid) : QString{};
        if (!path.endsWith(QStringLiteral("\\KuGou.exe"), Qt::CaseInsensitive)) {
            sample_.reset();
            lastSignal_ = 0;
            return;
        }
        if (pid != processId_ || !sample_) {
            sample_.emplace();
            sample_->source = QStringLiteral("KuGou.exe");
            sample_->sessionGeneration = ++generation;
            processId_ = pid;
            lastSignal_ = 0;
        }
        if (playing(pid, path.left(path.lastIndexOf(u'\\') + 1))) {
            lastSignal_ = now;
        }
        const auto status = !lastSignal_ ? MediaStopped : now - lastSignal_ < 3000 ? MediaPlaying : MediaPaused;
        // The silence grace period delays detection, not the last observed playback.
        sample_->updatePlaybackStatus(status, lastSignal_);
        const QString track = findTrack(trackWindow_, pid);
        const auto separator = track.indexOf(QStringLiteral(" - "));
        sample_->artist = separator > 0 ? track.left(separator).trimmed() : QString{};
        sample_->title = separator > 0 ? track.mid(separator + 3).trimmed() : QStringLiteral("酷狗音乐");
        sample_->sampledAt = now;
    }
    if (sample_ && (lastSignal_ || !sample_->artist.isEmpty())) {
        snapshots.push_back(*sample_);
    }
}
}  // namespace cyberlyrics::windowsmedia
