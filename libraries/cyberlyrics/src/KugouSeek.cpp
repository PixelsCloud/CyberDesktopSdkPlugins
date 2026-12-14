#include "libraries/cyberlyrics/src/KugouSeek.h"

#include <Windows.h>
#include <oleauto.h>
#include <uiautomation.h>
#include <wrl/client.h>

#include <QScopeGuard>
#include <QStringList>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <thread>
#include <utility>

#include "CyberLyrics/WindowsMedia.h"
#include "libraries/cyberlyrics/src/KugouAudioSource.h"

namespace cyberlyrics::windowsmedia {
int progressSliderCount(HRESULT searchResult, IUIAutomationElementArray* sliders) {
    // A successful UI Automation call can still return no element array.
    int count = 0;
    if (FAILED(searchResult) || !sliders || FAILED(sliders->get_Length(&count))) {
        return 0;
    }
    return std::clamp(count, 0, 32);
}

namespace {
using Microsoft::WRL::ComPtr;
using namespace std::chrono_literals;

bool isProgressName(const QString& name) {
    return name == QStringLiteral("播放进度") || name == QStringLiteral("歌曲进度") ||
           name == QStringLiteral("播放进度条") || name == QStringLiteral("歌曲进度条") ||
           name.compare(QStringLiteral("Playback progress"), Qt::CaseInsensitive) == 0 ||
           name.compare(QStringLiteral("Seek"), Qt::CaseInsensitive) == 0;
}

std::optional<double> clockSeconds(const QString& clock) {
    const auto parts = clock.trimmed().split(u':');
    if (parts.size() < 2 || parts.size() > 3) {
        return std::nullopt;
    }
    double seconds = 0;
    for (qsizetype i = 0; i < parts.size(); ++i) {
        bool ok = false;
        const auto value = parts[i].toUInt(&ok);
        if (!ok || (i > 0 && value >= 60)) {
            return std::nullopt;
        }
        seconds = seconds * 60 + value;
    }
    return seconds;
}

double sliderDuration(IUIAutomationElement& slider, double duration) {
    ComPtr<IUIAutomationValuePattern> clock;
    if (SUCCEEDED(slider.GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(&clock))) && clock) {
        BSTR raw = nullptr;
        const auto release = qScopeGuard([&] {
            SysFreeString(raw);
        });
        if (SUCCEEDED(clock->get_CurrentValue(&raw)) && raw) {
            const auto parts = QString::fromWCharArray(raw, SysStringLen(raw)).split(u'/');
            if (parts.size() == 2) {
                const auto position = clockSeconds(parts[0]);
                const auto total = clockSeconds(parts[1]);
                if (position && total && *total > 0 && *position <= *total) {
                    return *total;
                }
            }
        }
    }
    return duration;
}

struct ProgressSlider {
    HWND window = nullptr;
    DWORD pid = 0;
    ComPtr<IUIAutomationRangeValuePattern> range;
    double maximum = 0;
    double duration = 0;
};

std::optional<ProgressSlider> findProgressSlider(IUIAutomation2& automation, HWND window, double duration,
                                                 uint64_t deadline) {
    const DWORD pid = kugouWindowProcess(window);
    if (!pid || !IsWindowVisible(window) || IsIconic(window) || !IsWindowEnabled(window)) {
        return std::nullopt;
    }
    ComPtr<IUIAutomationElement> root;
    ComPtr<IUIAutomationCondition> match;
    ComPtr<IUIAutomationElementArray> sliders;
    VARIANT type{};
    type.vt = VT_I4;
    type.lVal = UIA_SliderControlTypeId;
    if (FAILED(automation.ElementFromHandle(window, &root)) || !root ||
        FAILED(automation.CreatePropertyCondition(UIA_ControlTypePropertyId, type, &match)) || !match) {
        return std::nullopt;
    }
    const auto searchResult = root->FindAll(TreeScope_Descendants, match.Get(), &sliders);
    const int count = progressSliderCount(searchResult, sliders.Get());
    for (int i = 0; i < count && GetTickCount64() < deadline; ++i) {
        ComPtr<IUIAutomationElement> slider;
        BSTR raw = nullptr;
        const auto release = qScopeGuard([&] {
            SysFreeString(raw);
        });
        if (FAILED(sliders->GetElement(i, &slider)) || !slider || FAILED(slider->get_CurrentName(&raw)) || !raw ||
            !isProgressName(QString::fromWCharArray(raw, SysStringLen(raw)).trimmed())) {
            continue;
        }
        BOOL enabled = FALSE, readOnly = TRUE;
        double minimum = 0, maximum = 0;
        ComPtr<IUIAutomationRangeValuePattern> range;
        if (FAILED(slider->get_CurrentIsEnabled(&enabled)) || !enabled ||
            FAILED(slider->GetCurrentPatternAs(UIA_RangeValuePatternId, IID_PPV_ARGS(&range))) || !range ||
            FAILED(range->get_CurrentIsReadOnly(&readOnly)) || readOnly ||
            FAILED(range->get_CurrentMinimum(&minimum)) || minimum != 0 ||
            FAILED(range->get_CurrentMaximum(&maximum)) || !std::isfinite(maximum) || maximum <= 0) {
            continue;
        }
        const double total = sliderDuration(*slider.Get(), duration);
        if (std::isfinite(total) && total > 0 && total <= 86400 &&
            (std::abs(maximum - total) <= 1 || std::abs(maximum / 1000 - total) <= 1 || maximum == 100)) {
            return ProgressSlider{window, pid, std::move(range), maximum, total};
        }
    }
    return std::nullopt;
}

std::optional<double> sliderPosition(const ProgressSlider& slider) {
    double value = 0;
    if (FAILED(slider.range->get_CurrentValue(&value)) || !std::isfinite(value) || value < 0 ||
        value > slider.maximum) {
        return std::nullopt;
    }
    return value * slider.duration / slider.maximum;
}
}  // namespace

struct KugouSeek::Impl {
    ComPtr<IUIAutomation2> automation;
    std::optional<ProgressSlider> slider;
    QString title, artist;
    uint64_t generation = 0;
    uint64_t nextProbe = 0;
};

KugouSeek::KugouSeek() : impl_(std::make_unique<Impl>()) {}

KugouSeek::~KugouSeek() = default;

void KugouSeek::clear() {
    impl_->slider.reset();
    impl_->title.clear();
    impl_->artist.clear();
    impl_->generation = 0;
    impl_->nextProbe = 0;
}

void KugouSeek::enrich(MediaSnapshot& snapshot) {
    if (impl_->generation != snapshot.sessionGeneration || impl_->title != snapshot.title ||
        impl_->artist != snapshot.artist) {
        clear();
        impl_->generation = snapshot.sessionGeneration;
        impl_->title = snapshot.title;
        impl_->artist = snapshot.artist;
    }
    const auto now = GetTickCount64();
    if (now >= impl_->nextProbe) {
        impl_->nextProbe = now + 5000;
        impl_->slider.reset();
        if (!impl_->automation) {
            ComPtr<IUIAutomation2> automation;
            if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS(&automation))) ||
                !automation || FAILED(automation->put_ConnectionTimeout(250)) ||
                FAILED(automation->put_TransactionTimeout(250))) {
                return;
            }
            impl_->automation = std::move(automation);
        }
        const auto deadline = GetTickCount64() + 250;
        HWND window = nullptr;
        while (GetTickCount64() < deadline && (window = FindWindowExW(nullptr, window, L"kugou_ui", nullptr))) {
            if (!GetWindow(window, GW_OWNER) && GetWindowTextLengthW(window) > 0) {
                impl_->slider = findProgressSlider(*impl_->automation.Get(), window, snapshot.duration, deadline);
                if (impl_->slider) {
                    break;
                }
            }
        }
    }
    if (!impl_->slider || !IsWindowVisible(impl_->slider->window) || IsIconic(impl_->slider->window)) {
        return;
    }
    if (!(snapshot.positionValid && snapshot.duration > 0) || !(snapshot.controls & CanSeek)) {
        if (const auto position = sliderPosition(*impl_->slider)) {
            snapshot.position = *position;
            snapshot.duration = impl_->slider->duration;
            snapshot.positionValid = true;
            snapshot.sampledAt = now;
        } else {
            impl_->slider.reset();
            return;
        }
    }
    snapshot.controls |= CanSeek;
}

int32_t KugouSeek::seek(uint64_t generation, double seconds, std::stop_token stop) {
    if (generation != impl_->generation || !impl_->slider || stop.stop_requested()) {
        return MediaUnsupported;
    }
    const auto& slider = *impl_->slider;
    double maximum = 0;
    if (kugouWindowProcess(slider.window) != slider.pid || !IsWindowVisible(slider.window) || IsIconic(slider.window) ||
        !IsWindowEnabled(slider.window) || FAILED(slider.range->get_CurrentMaximum(&maximum)) ||
        maximum != slider.maximum) {
        return MediaUnsupported;
    }
    const double target = std::clamp(seconds, 0.0, slider.duration);
    if (FAILED(slider.range->SetValue(target * slider.maximum / slider.duration))) {
        return MediaInternal;
    }
    const auto deadline = std::chrono::steady_clock::now() + 450ms;
    do {
        const auto actual = sliderPosition(slider);
        if (actual && std::abs(*actual - target) <= 1.25) {
            return MediaOk;
        }
        if (stop.stop_requested()) {
            break;
        }
        std::this_thread::sleep_for(50ms);
    } while (std::chrono::steady_clock::now() < deadline);
    return MediaInternal;
}
}  // namespace cyberlyrics::windowsmedia
