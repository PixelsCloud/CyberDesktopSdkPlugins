#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>

namespace cyberlyrics::windowsmedia {
struct KugouPosition {
    double seconds = 0;
    double duration = 0;
    uint64_t sampledAt = 0;
};

class KugouLocalSeek final {
public:
    KugouLocalSeek();
    ~KugouLocalSeek();

    std::optional<KugouPosition> seek(double seconds, std::stop_token stop);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cyberlyrics::windowsmedia
