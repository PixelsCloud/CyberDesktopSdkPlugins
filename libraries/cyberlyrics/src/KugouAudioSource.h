#pragma once

#include <Windows.h>

#include <optional>

#include "CyberLyrics/WindowsMedia.h"

namespace cyberlyrics::windowsmedia {
bool isKugouSource(const QString& source);
DWORD kugouWindowProcess(HWND window);
QString kugouProcessImage(DWORD pid);

class KugouAudioSource {
public:
    void appendIfMissing(std::vector<MediaSnapshot>& snapshots, uint64_t& generation);
    bool matches(uint64_t generation) const;

private:
    uint64_t nextSample_ = 0;
    uint64_t lastSignal_ = 0;
    HWND trackWindow_ = nullptr;  // Borrowed. Validate the owning process before reading.
    DWORD processId_ = 0;
    std::optional<MediaSnapshot> sample_;
};
}  // namespace cyberlyrics::windowsmedia
