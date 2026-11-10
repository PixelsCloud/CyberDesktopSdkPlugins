#include <CyberCanvas/Canvas.h>
#include <CyberCanvas/ImageTracing.h>
#include <CyberCanvas/Images.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {
std::atomic_uint64_t preparedDecodes = 0;
cybercanvas::ImageSnapshot wait(const cybercanvas::ImageHandle& handle);

void* observe(const cybercanvas::ImageTraceDescription& description) noexcept {
    if (description.source && std::string_view(description.source).find("grid-images") != std::string_view::npos) {
        ++preparedDecodes;
    }
    return nullptr;
}

void verifyExports(const std::filesystem::path& root, const std::filesystem::path& requests) {
    std::ifstream input(requests);
    const auto entries = nlohmann::json::parse(input);
    if (!entries.is_array() || entries.size() > 10000) {
        throw std::runtime_error("Invalid exported asset request list");
    }
    cybercanvas::configureImageTracing(observe);
    {
        cybercanvas::ImageStore store;
        for (const auto& entry : entries) {
            const auto name = entry.at("source").get<std::string>();
            const std::filesystem::path relative{
                std::u8string_view(reinterpret_cast<const char8_t*>(name.data()), name.size())};
            const auto& region = entry.at("region");
            const auto sampling = entry.value("sampling", "smooth") == "nearest" ? cybercanvas::ImageSampling::Nearest
                                                                                 : cybercanvas::ImageSampling::Smooth;
            const auto result = wait(store.request(root / relative, 0, entry.at("edge"),
                                                   {region[0], region[1], region[2], region[3]}, {}, sampling));
            const auto& size = entry.at("size");
            if (result.state != cybercanvas::ImageState::Ready || !result.image || result.image->width() != size[0] ||
                result.image->height() != size[1]) {
                throw std::runtime_error("Export decode failed: " + name + ": " + result.error);
            }
        }
        const auto stats = store.stats();
        if (preparedDecodes.load() != stats.decodes || stats.failures) {
            throw std::runtime_error("Some exported assets did not use their prepared resolution");
        }
        std::cout << "PASS exported assets: " << entries.size() << "; prepared decodes=" << preparedDecodes.load()
                  << "; peak pixel bytes=" << stats.peakDecodedBytes
                  << "; worker decode ms=" << stats.decodeNanoseconds / 1e6 << '\n';
    }
    cybercanvas::configureImageTracing(nullptr);
}

void check(bool passed, const char* description) {
    if (!passed) {
        throw std::runtime_error(description);
    }
    std::cout << "PASS " << description << '\n';
}

cybercanvas::ImageSnapshot wait(const cybercanvas::ImageHandle& handle) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (;;) {
        auto snapshot = handle.snapshot();
        if (snapshot.state != cybercanvas::ImageState::Loading) {
            return snapshot;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            throw std::runtime_error("Image worker timeout");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void writeImage(const std::filesystem::path& path, uint32_t width, uint32_t height, unsigned channel) {
    std::filesystem::create_directories(path.parent_path());
    std::vector<uint8_t> pixels(size_t(width) * height * 4);
    for (size_t index = 0; index < pixels.size(); index += 4) {
        pixels[index + channel] = pixels[index + 3] = 255;
    }
    cybercanvas::Canvas canvas;
    check(canvas.save(path.wstring(), {width, height, width * 4, pixels.size(), pixels.data(), 1}),
          "fixture PNG saved");
}

bool color(const cybercanvas::ImageSnapshot& snapshot, unsigned bgraChannel, uint32_t width, uint32_t height) {
    return snapshot.state == cybercanvas::ImageState::Ready && snapshot.image && snapshot.image->width() == width &&
           snapshot.image->height() == height && snapshot.image->pixels()[bgraChannel] == 255;
}

void verifyAlignment() {
    std::vector<uint8_t> pixels(16 * 8 * 4);
    for (unsigned y = 0; y < 8; ++y) {
        for (unsigned x = 0; x < 16; ++x) {
            auto* pixel = pixels.data() + (y * 16 + x) * 4;
            pixel[1] = x % 2 ? 0 : 255;
            pixel[2] = x % 2 ? 255 : 0;
            pixel[3] = 255;
        }
    }
    const auto image = cybercanvas::ImageData::fromPremultipliedBgra(16, 8, std::move(pixels));
    for (const double dpi : {1., 1.25, 1.5, 1.75, 2.}) {
        const auto side = uint32_t(64 * dpi);
        std::vector<uint8_t> output(size_t(side) * side * 4);
        const cybercanvas::FrameBuffer frame{side, side, side * 4, output.size(), output.data(), dpi};
        cybercanvas::Canvas canvas;
        canvas.render(frame, {}, [&](auto& draw, auto) {
            draw.translate(.37, .43);
            draw.scale(.8, .8);
            draw.imageAligned(*image, {2.3, 3.7, 16 / (.8 * dpi), 8 / (.8 * dpi)}, {.clip = false});
        });
        unsigned left = side, top = side, right = 0, bottom = 0;
        for (unsigned y = 0; y < side; ++y) {
            for (unsigned x = 0; x < side; ++x) {
                if (output[(y * side + x) * 4 + 3]) {
                    left = std::min(left, x);
                    top = std::min(top, y);
                    right = std::max(right, x + 1);
                    bottom = std::max(bottom, y + 1);
                }
            }
        }
        check(right - left == 16 && bottom - top == 8, "static artwork keeps its exact physical pixel size");
        bool exact = true;
        for (unsigned y = 0; y < 8; ++y) {
            for (unsigned x = 0; x < 16; ++x) {
                const auto* pixel = output.data() + ((top + y) * side + left + x) * 4;
                exact &=
                    pixel[0] == (x % 2 ? 255 : 0) && pixel[1] == (x % 2 ? 0 : 255) && pixel[2] == 0 && pixel[3] == 255;
            }
        }
        check(exact, "fractional scene transforms do not blur static one-pixel details");
        const auto rotated = [&](bool aligned) {
            std::vector<uint8_t> result(size_t(side) * side * 4);
            const cybercanvas::FrameBuffer target{side, side, side * 4, result.size(), result.data(), dpi};
            canvas.render(target, {}, [&](auto& draw, auto) {
                draw.translate(15, 15);
                draw.rotate(17);
                if (aligned) {
                    draw.imageAligned(*image, {0, 0, 16, 8}, {.clip = false});
                } else {
                    draw.image(*image, {0, 0, 16, 8}, {.clip = false});
                }
            });
            return result;
        };
        check(rotated(true) == rotated(false), "rotating artwork retains the original smooth sampling");
    }
}
}  // namespace

int main(int argc, char** argv) try {
    using namespace cybercanvas;
    check(argc == 2 || argc == 4, "fixed fixture output directory supplied");
    const auto directory = std::filesystem::absolute(argv[1]);
    writeImage(directory / "source.png", 64, 32, 0);
    writeImage(directory / "pixel.png", 64, 32, 0);
    writeImage(directory / "missing.png", 64, 32, 0);
    writeImage(directory / "stale.png", 64, 32, 0);
    writeImage(directory / "grid-images/green.png", 32, 16, 1);
    writeImage(directory / "grid-images/crop.png", 16, 16, 1);
    writeImage(directory / "grid-images/blue.png", 16, 8, 2);
    {
        std::ofstream manifest(directory / "grid-images.json");
        manifest << R"({"format":"cyberdesktop-grid-images","version":1,"files":{
          "pixel.png":{"sourceSize":[64,32],"sampling":"nearest","variants":[
            {"file":"grid-images/green.png","size":[32,16]}]},
          "source.png":{"sourceSize":[64,32],"variants":[
            {"file":"grid-images/green.png","size":[32,16]},
            {"file":"grid-images/blue.png","size":[16,8]},
            {"file":"grid-images/crop.png","size":[16,16],"sourceRegion":[32,0,32,32]}]},
          "missing.png":{"sourceSize":[64,32],"variants":[
            {"file":"grid-images/not-installed.png","size":[16,8]}]},
          "stale.png":{"sourceSize":[128,64],"variants":[
            {"file":"grid-images/blue.png","size":[16,8]}]}}})";
    }
    auto budget = std::make_shared<MemoryBudget>(1024 * 1024);
    {
        ImageStore store({}, budget);
        const auto source = directory / "source.png";
        const auto large = wait(store.request(source, 0, 32));
        check(color(large, 1, 32, 16), "matching 1080p/4K export is decoded directly");
        check(color(wait(store.request(source, 0, 16)), 0, 16, 8), "smallest sufficient export selected");
        check(color(wait(store.request(source, 0, 48)), 2, 48, 24), "higher density retains the original detail");
        check(color(wait(store.request(source, 0, 16, {32, 0, 32, 32})), 1, 16, 16),
              "atlas coordinates and final integer crop dimensions survive variant selection");
        check(color(wait(store.request(source, 0, 16, {}, {}, ImageSampling::Nearest)), 2, 16, 8),
              "pixel art retains its original nearest-neighbor sampling");
        const auto pixelSource = directory / "pixel.png";
        check(color(wait(store.request(pixelSource, 0, 32, {}, {}, ImageSampling::Nearest)), 1, 32, 16) &&
                  color(wait(store.request(pixelSource, 0, 32)), 2, 32, 16),
              "nearest-only pixel exports never replace a smooth image request");
        check(color(wait(store.request(directory / "missing.png", 0, 16)), 2, 16, 8),
              "missing derivative recovers to the intact original");
        check(color(wait(store.request(directory / "stale.png", 0, 16)), 2, 16, 8),
              "replaced original remains usable before exports are rebuilt");
        const auto before = store.stats().decodes;
        for (int request = 0; request < 100; ++request) {
            check(wait(store.request(source, 0, 32)).image == large.image, "repeated slot shares decoded pixels");
        }
        check(store.stats().decodes == before && store.stats().decodedBytes < 32 * 1024,
              "static content does not decode again or retain all resolution exports");
    }
    check(budget->used() == 0, "worker shutdown and final snapshots release their complete memory budget");
    verifyAlignment();
    if (argc == 4) {
        verifyExports(std::filesystem::absolute(argv[2]), std::filesystem::absolute(argv[3]));
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL " << error.what() << '\n';
    return 1;
}
