#include "src/ImageVariants.h"

#include <algorithm>
#include <fstream>
#include <limits>
#include <map>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace cybercanvas {
struct ImageVariants::Impl {
    struct Entry {
        nlohmann::json manifest;
        uint64_t lastUse = 0;
        uint64_t bytes = 0;
    };

    std::map<std::filesystem::path, Entry> cache;
    uint64_t clock = 0;
    uint64_t retainedBytes = 0;

    void evictOldest() {
        const auto oldest = std::min_element(cache.begin(), cache.end(), [](const auto& a, const auto& b) {
            return a.second.lastUse < b.second.lastUse;
        });
        retainedBytes -= oldest->second.bytes;
        cache.erase(oldest);
    }

    const nlohmann::json& manifest(const std::filesystem::path& directory) {
        if (auto found = cache.find(directory); found != cache.end()) {
            found->second.lastUse = ++clock;
            return found->second.manifest;
        }
        if (cache.size() >= 128) {
            evictOldest();
        }
        nlohmann::json result;
        const auto path = directory / "grid-images.json";
        std::error_code error;
        uint64_t bytes = 0;
        if (std::filesystem::is_regular_file(path, error)) {
            bytes = std::filesystem::file_size(path);
            if (bytes > 512 * 1024) {
                throw std::invalid_argument("Grid image manifest exceeds its size limit");
            }
            while (!cache.empty() && retainedBytes + bytes > 512 * 1024) {
                evictOldest();
            }
            std::ifstream input(path);
            result = nlohmann::json::parse(input);
            if (result.value("format", "") != "cyberdesktop-grid-images" || result.value("version", 0) != 1 ||
                !result.contains("files") || !result["files"].is_object() || result["files"].size() > 256) {
                throw std::invalid_argument("Invalid grid image manifest");
            }
        }
        const auto inserted = cache.emplace(directory, Entry{std::move(result), ++clock, bytes});
        retainedBytes += bytes;
        return inserted.first->second.manifest;
    }
};

ImageVariants::ImageVariants() : impl_(std::make_unique<Impl>()) {}

ImageVariants::~ImageVariants() = default;

std::optional<PreparedImage> ImageVariants::resolve(const std::filesystem::path& source, uint32_t width,
                                                    uint32_t height, ImageRegion region, uint32_t edge,
                                                    ImageSampling sampling) {
    const auto& manifest = impl_->manifest(source.parent_path());
    const auto name = source.filename().u8string();
    const std::string key(reinterpret_cast<const char*>(name.data()), name.size());
    if (manifest.is_null() || !manifest["files"].contains(key)) {
        return {};
    }
    const auto& file = manifest["files"][key];
    const auto expectedSampling = sampling == ImageSampling::Nearest ? "nearest" : "smooth";
    if (file.value("sampling", "smooth") != expectedSampling) {
        return {};
    }
    if (file.at("sourceSize") != nlohmann::json::array({width, height})) {
        return {};  // A replaced original remains usable before derivatives are rebuilt.
    }
    const auto& variants = file.at("variants");
    if (!variants.is_array() || variants.size() > 512) {
        throw std::invalid_argument("Invalid grid image variant count");
    }
    const bool cropped = region.width != 0;
    if (!cropped) {
        region = {0, 0, width, height};
    }
    if (uint64_t(region.x) + region.width > width || uint64_t(region.y) + region.height > height) {
        throw std::invalid_argument("Grid image source region exceeds the original");
    }
    const auto wanted = std::min(edge, std::max(region.width, region.height));
    uint64_t smallest = std::numeric_limits<uint64_t>::max();
    std::optional<PreparedImage> result;
    for (const auto& variant : variants) {
        const auto crop = variant.value("sourceRegion", nlohmann::json::array({0, 0, width, height}));
        if (crop != nlohmann::json::array({region.x, region.y, region.width, region.height})) {
            continue;
        }
        const auto& size = variant.at("size");
        const auto w = size.at(0).get<uint32_t>(), h = size.at(1).get<uint32_t>();
        if (!w || !h || w > region.width || h > region.height) {
            throw std::invalid_argument("Invalid grid image variant dimensions");
        }
        const uint64_t area = uint64_t(w) * h;
        if (std::max(w, h) < wanted || area >= smallest) {
            continue;
        }
        const auto filename = variant.at("file").get<std::string>();
        const std::filesystem::path relative{
            std::u8string_view(reinterpret_cast<const char8_t*>(filename.data()), filename.size())};
        if (relative.empty() || relative.is_absolute() || relative.has_root_path() ||
            *relative.begin() != "grid-images") {
            throw std::invalid_argument("Grid image variant must be inside grid-images");
        }
        for (const auto& component : relative) {
            if (component == "..") {
                throw std::invalid_argument("Grid image variant escapes the asset directory");
            }
        }
        const auto path = source.parent_path() / relative;
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error)) {
            continue;  // Partial deployment still has the original image available.
        }
        smallest = area;
        result = PreparedImage{path, w, h, {}};
    }
    return result;
}
}  // namespace cybercanvas
