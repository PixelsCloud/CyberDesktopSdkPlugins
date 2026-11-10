#pragma once

#include <CyberCanvas/Images.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>

namespace cybercanvas {
struct PreparedImage {
    std::filesystem::path path;
    uint32_t width = 0, height = 0;
    ImageRegion region;
};

// Worker-owned, bounded manifest cache. No file access occurs on the UI thread.
class ImageVariants {
public:
    ImageVariants();
    ~ImageVariants();
    std::optional<PreparedImage> resolve(const std::filesystem::path& source, uint32_t width, uint32_t height,
                                         ImageRegion region, uint32_t edge, ImageSampling sampling);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cybercanvas
