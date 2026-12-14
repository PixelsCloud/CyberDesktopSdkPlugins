#pragma once

#include <cstdint>
#include <memory>
#include <stop_token>

struct IUIAutomationElementArray;

namespace cyberlyrics::windowsmedia {
struct MediaSnapshot;

int progressSliderCount(long searchResult, IUIAutomationElementArray* sliders);

class KugouSeek final {
public:
    KugouSeek();
    ~KugouSeek();

    void enrich(MediaSnapshot& snapshot);
    int32_t seek(uint64_t generation, double seconds, std::stop_token stop);
    void clear();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cyberlyrics::windowsmedia
