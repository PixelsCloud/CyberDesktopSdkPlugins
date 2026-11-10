#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace cdsdk {
class Images;
}

namespace pixeldesk {
// Official bundles provide palette-normalized pixel variants. Decode on the
// image worker at the requested physical size and preserve nearest sampling.
bool requestPixelImage(cdsdk::Images& images, const std::string& slot, const std::filesystem::path& path,
                       uint64_t revision, uint32_t actualEdge, double dpi = 1);
}  // namespace pixeldesk
