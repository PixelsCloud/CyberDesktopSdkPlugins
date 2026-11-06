#include <CyberCanvas/Images.h>
#include <CyberCanvas/Scene.h>

#include <chrono>
#include <condition_variable>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <set>
#include <string_view>
#include <thread>

namespace {
void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
    std::cout << "PASS " << message << '\n';
}

cybercanvas::ImageSnapshot wait(const cybercanvas::ImageHandle& handle) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (;;) {
        auto result = handle.snapshot();
        if (result.state != cybercanvas::ImageState::Loading) {
            return result;
        }
        if (std::chrono::steady_clock::now() > deadline) {
            throw std::runtime_error("Image worker timed out");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void resourceLifetime(const std::filesystem::path& path) {
    using namespace cybercanvas;
    ImageStore store({64 * 1024 * 1024, 64 * 1024 * 1024, 128, 80});
    auto active = store.request(path);
    auto image = wait(active);
    std::weak_ptr<const ImageData> pixels = image.image;
    const auto bytes = image.image->pixels().size();
    check(store.stats().activeBytes == bytes && !store.stats().coldBytes,
          "active image memory is counted once for its cache identity");
    const auto identity = image.image->id();
    image = {};
    active.cancel();
    auto reused = store.request(path);
    check(wait(reused).image->id() == identity && store.stats().decodes == 1,
          "frequent requests reuse the short-lived cold cache");
    reused.cancel();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!pixels.expired() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    check(pixels.expired() && !store.stats().decodedBytes && !store.stats().entries,
          "idle images release actual pixel ownership without another request or trim");
    auto held = store.request(path);
    image = wait(held);
    held.cancel();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    check(!store.stats().entries && store.stats().decodedBytes == bytes && image.image->pixels().size() == bytes,
          "external snapshots survive cache expiry and remain accounted until released");
    image = {};
    check(!store.stats().decodedBytes, "last external snapshot releases its memory lease");

    struct Gate {
        std::mutex mutex;
        std::condition_variable changed;
        bool entered = false, proceed = false;
    } gate;

    ImageStore interrupted;
    interrupted.resourceAccount({&gate, [](void* context, uint64_t) -> void* {
                                     auto& gate = *static_cast<Gate*>(context);
                                     std::unique_lock lock(gate.mutex);
                                     gate.entered = true;
                                     gate.changed.notify_one();
                                     gate.changed.wait(lock, [&] {
                                         return gate.proceed;
                                     });
                                     return makeMemoryLease(std::make_shared<int>(0)).Detach();
                                 }});
    auto abandoned = interrupted.request(path);
    {
        std::unique_lock lock(gate.mutex);
        const bool entered = gate.changed.wait_for(lock, std::chrono::seconds(2), [&] {
            return gate.entered;
        });
        // Always unblock the decoder, including the failing assertion path.
        abandoned.cancel();
        gate.proceed = true;
        gate.changed.notify_one();
        check(entered, "cancel a request while its decoder owns the in-flight allocation");
    }
    const auto finished = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while ((!interrupted.stats().decodes || interrupted.stats().decodedBytes) &&
           std::chrono::steady_clock::now() < finished) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(interrupted.stats().decodes == 1 && !interrupted.stats().decodedBytes,
          "a cancelled in-flight decode discards its completed pixels immediately");
    auto renewed = interrupted.request(path);
    check(wait(renewed).state == ImageState::Ready, "cancelled in-flight requests can be renewed safely");
}

void importedImages(cybercanvas::Canvas& canvas, uint64_t decodedId) {
    using namespace cybercanvas;
    std::vector<uint8_t> pixels(16 * 8 * 4);
    for (size_t i = 0; i < pixels.size(); i += 4) {
        pixels[i + 2] = pixels[i + 3] = 128;
    }
    const auto* original = pixels.data();
    const auto image = ImageData::fromPremultipliedBgra(16, 8, std::move(pixels));
    const auto replacement = ImageData::fromPremultipliedBgra(16, 8, image->pixels());
    check(image->pixels().data() == original, "adopting decoded pixels avoids a second CPU buffer copy");
    check(image->id() != replacement->id() && image->id() != decodedId && replacement->id() != decodedId,
          "imported revisions and worker decodes share collision-free identities");
    const auto rejects = [](auto&& action) {
        try {
            action();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    check(rejects([] {
              ImageData::fromPremultipliedBgra(0, 8, {});
          }) &&
              rejects([] {
                  ImageData::fromPremultipliedBgra(4097, 1, {});
              }) &&
              rejects([] {
                  ImageData::fromPremultipliedBgra(16, 8, {1, 2, 3, 4});
              }),
          "import rejects empty, oversized and truncated buffers");
    for (double dpi : {1., 1.5, 2.}) {
        const uint32_t edge = uint32_t(40 * dpi);
        std::vector<uint8_t> output(size_t(edge) * edge * 4);
        const FrameBuffer frame{edge, edge, edge * 4, output.size(), output.data(), dpi};
        const auto uploads = canvas.stats().uploads.count;
        canvas.render(frame, {}, [&](auto& draw, auto) {
            draw.image(*image, {0, 0, 40, 40}, {ImageFit::Contain, 0, 1, .5});
        });
        const auto center = (size_t(edge / 2) * edge + edge / 2) * 4;
        check(output[center] == 64 && output[center + 3] == 64 && output[3] == 0,
              "imported premultiplied alpha and per-image opacity survive DPI scaling");
        canvas.render(frame, {}, [&](auto& draw, auto) {
            draw.image(*image, {0, 0, 40, 40}, {ImageFit::Contain});
            draw.image(*image, {0, 0, 40, 40}, {ImageFit::Contain, 0, 1, .25});
        });
        check(canvas.stats().uploads.count == uploads + 1 && canvas.imageUploadBytes() == 16 * 8 * 4,
              "crossfade and repeated frames share one upload, DPI rebuilds exactly once");
        canvas.render(frame, {}, [&](auto& draw, auto) {
            check(rejects([&] {
                      draw.image(*image, {0, 0, 40, 40}, {ImageFit::Cover, 0, 1, -1});
                  }) &&
                      rejects([&] {
                          draw.image(*image, {0, 0, 40, 40}, {ImageFit::Cover, 0, 1, NAN});
                      }),
                  "invalid image opacity is rejected without poisoning the frame");
            auto circle = draw.path();
            circle.moveTo({10, 20}).arcTo({30, 20}, {10, 10}).arcTo({10, 20}, {10, 10}).close();
            draw.masked(circle, [&] {
                draw.image(*replacement, {10, 10, 20, 20}, {ImageFit::Cover, 0, 1, 1, false});
            });
        });
        check(output[center] == 128 && output[center + 3] == 128 && output[3] == 0,
              "external geometry mask clips imported cover without double alpha");
    }
    canvas.clearImageUploads();
}

void indexedImages(cybercanvas::Canvas& canvas, const std::filesystem::path& directory) {
    using namespace cybercanvas;
    const auto path = directory / "indexed.png";
    std::vector<uint8_t> source(8 * 8 * 4);
    for (unsigned y = 0; y < 8; ++y) {
        for (unsigned x = 0; x < 8; ++x) {
            auto* pixel = source.data() + (y * 8 + x) * 4;
            const unsigned alpha = (x % 4) * 85;
            pixel[0] = uint8_t((x * 23 + y * 11) * alpha / 255);
            pixel[1] = uint8_t((255 - x * 23) * alpha / 255);
            pixel[2] = uint8_t(y * 31 * alpha / 255);
            pixel[3] = uint8_t(alpha);
        }
    }
    check(canvas.save(path.wstring(), {8, 8, 32, source.size(), source.data(), 1}), "create indexed style fixture");
    ImageStore store;
    const std::vector<uint32_t> palette{0, 0xff102029, 0xfff5e7cd, 0xff9bcdb4, 0xffc77d60};
    const auto image = wait(store.request(path, 0, 8, {}, palette));
    const auto reused = wait(store.request(path, 0, 8, {}, palette));
    const auto original = wait(store.request(path, 0, 8));
    check(image.state == ImageState::Ready && image.image == reused.image && original.state == ImageState::Ready &&
              image.image != original.image && image.image->pixels() != original.image->pixels(),
          "indexed and smooth resources retain independent cache identities without mutating source pixels");
    std::set<uint32_t> allowed(palette.begin(), palette.end());
    const auto checkPixels = [&](const std::vector<uint8_t>& bytes, bool rgba = false) {
        bool transparent = false, opaque = false, matching = true;
        for (size_t offset = 0; offset < bytes.size(); offset += 4) {
            const uint32_t color = uint32_t(bytes[offset + (rgba ? 2 : 0)]) | uint32_t(bytes[offset + 1]) << 8 |
                                   uint32_t(bytes[offset + (rgba ? 0 : 2)]) << 16 | uint32_t(bytes[offset + 3]) << 24;
            matching &= allowed.contains(color);
            transparent |= bytes[offset + 3] == 0;
            opaque |= bytes[offset + 3] == 255;
        }
        check(matching, "indexed pixels contain only explicit palette entries without interpolation colors");
        check(transparent && opaque, "indexed alpha threshold retains transparent and opaque silhouettes");
    };
    checkPixels(image.image->pixels());
    std::vector<uint8_t> output(32 * 32 * 4);
    canvas.render({32, 32, 128, output.size(), output.data(), 2}, {}, [&](auto& draw, auto) {
        draw.image(*image.image, {0, 0, 16, 16},
                   {.fit = ImageFit::Stretch, .clip = false, .sampling = ImageSampling::Nearest});
    });
    checkPixels(output, true);
    check(store.stats().decodedBytes == 8 * 8 * 4 * 2 && store.stats().failures == 0,
          "indexed decoding remains bounded and never materializes a full-resolution extra image");
    std::filesystem::remove(path);
}
}  // namespace

int main(int argc, char* argv[]) {
    using namespace cybercanvas;
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--audit-regions") {
            std::ifstream input(argv[2]);
            check(bool(input), "open fixed plugin image workload");
            ImageStore store;
            uint64_t cases = 0, pixels = 0;
            std::string path;
            ImageRegion region;
            uint32_t edge = 0;
            const auto start = std::chrono::steady_clock::now();
            while (input >> std::quoted(path) >> region.x >> region.y >> region.width >> region.height >> edge) {
                auto request = store.request(std::filesystem::path(path), 0, edge, region);
                const auto image = wait(request);
                if (image.state != ImageState::Ready) {
                    throw std::runtime_error(path + ": " + image.error);
                }
                check(std::max(image.image->width(), image.image->height()) <= edge,
                      "plugin image remains within its requested DPI limit");
                pixels += uint64_t(image.image->width()) * image.image->height();
                ++cases;
            }
            check(input.eof() && cases > 0, "every plugin image workload entry was decoded");
            const auto stats = store.stats();
            const auto elapsed = std::chrono::steady_clock::now() - start;
            std::cout << "{\"cases\":" << cases << ",\"pixels\":" << pixels << ",\"failures\":" << stats.failures
                      << ",\"decode_ms\":" << stats.decodeNanoseconds / 1000000.
                      << ",\"wall_ms\":" << std::chrono::duration<double, std::milli>(elapsed).count() << "}\n";
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--reduced-fixture") {
            const auto directory = std::filesystem::path(argv[2]);
            ImageStore reduced;
            const auto path = directory / "reduced.png";
            auto whole = reduced.request(path, 0, 4096);
            const auto full = wait(whole);
            check(full.state == ImageState::Ready && full.image->width() == 32 && full.image->height() == 16,
                  "reduced artwork keeps its physical pixel allocation");
            auto right = reduced.request(path, 0, 4096, {64, 0, 64, 64});
            const auto cropped = wait(right);
            check(cropped.state == ImageState::Ready && cropped.image->width() == 16 && cropped.image->height() == 16 &&
                      cropped.image->pixels()[2] == 255 && cropped.image->pixels()[3] == 255,
                  "authored atlas coordinates resolve to reduced pixels with correct color and alpha");
            auto fractional = reduced.request(path, 0, 4096, {65, 1, 61, 61});
            const auto partial = wait(fractional);
            check(partial.state == ImageState::Ready && partial.image->width() == 16 && partial.image->height() == 16,
                  "fractional reduced bounds round outward without losing edge pixels");
            auto invalid = reduced.request(path, 0, 4096, {100, 0, 64, 64});
            check(wait(invalid).state == ImageState::Failed, "out-of-authored-bounds requests fail safely");
            auto malformed = reduced.request(directory / "malformed.png", 0, 4096, {0, 0, 16, 16});
            check(wait(malformed).state == ImageState::Failed, "invalid source canvas metadata fails safely");
            auto shifted = reduced.request(directory / "shifted.png", 0, 4096, {132, 200, 32, 32});
            const auto shiftedImage = wait(shifted);
            check(shiftedImage.state == ImageState::Ready && shiftedImage.image->width() == 16 &&
                      shiftedImage.image->height() == 16 && shiftedImage.image->pixels()[2] == 255,
                  "trimmed artwork preserves the original atlas origin");
            auto reused = reduced.request(path, 0, 4096, {64, 0, 64, 64});
            check(wait(reused).image == cropped.image, "reduced regions retain shared cache identity");
            return 0;
        }
        Canvas canvas;
        const auto directory =
            std::filesystem::temp_directory_path() / (L"cybercanvas-images-" + std::to_wstring(GetCurrentProcessId()));
        std::filesystem::create_directories(directory);
        indexedImages(canvas, directory);
        const auto path = directory / L"透明插画.png";
        std::vector<uint8_t> source(64 * 32 * 4);
        for (size_t y = 0; y < 32; ++y) {
            for (size_t x = 0; x < 64; ++x) {
                auto* pixel = source.data() + (y * 64 + x) * 4;
                pixel[x < 32 ? 0 : 2] = x < 32 ? 128 : 255;
                pixel[3] = x < 32 ? 128 : 255;
            }
        }
        const FrameBuffer fixture{64, 32, 256, source.size(), source.data(), 1};
        check(canvas.save(path.wstring(), fixture), "create transparent Unicode fixture");
        resourceLifetime(path);
        ImageStore store;
        auto first = store.request(path);
        auto second = store.request(directory / L"." / path.filename());
        auto decoded = wait(first);
        const auto duplicate = wait(second);
        check(decoded.state == ImageState::Ready && decoded.image == duplicate.image && store.stats().decodes == 1,
              "normalized requests share one decode and immutable pixels");
        check(decoded.image->width() == 64 && decoded.image->height() == 32 && decoded.image->pixels()[2] == 128 &&
                  decoded.image->pixels()[3] == 128,
              "WIC preserves premultiplied transparency and BGRA order");
        importedImages(canvas, decoded.image->id());
        first.cancel();
        check(first.snapshot().state == ImageState::Cancelled && second.snapshot().state == ImageState::Ready,
              "cancelling one consumer preserves other consumers");
        auto smaller = store.request(path, 0, 16);
        const auto thumbnail = wait(smaller);
        check(thumbnail.state == ImageState::Ready && thumbnail.image->width() == 16 && thumbnail.image->height() == 8,
              "maximum edge bounds decoded pixels while preserving aspect ratio");
        auto left = store.request(path, 0, 32, {0, 0, 32, 32});
        auto right = store.request(path, 0, 32, {32, 0, 32, 32});
        const auto leftImage = wait(left), rightImage = wait(right);
        check(leftImage.state == ImageState::Ready && rightImage.state == ImageState::Ready &&
                  leftImage.image != rightImage.image && leftImage.image->width() == 32 &&
                  leftImage.image->height() == 32 && leftImage.image->pixels()[3] == 128 &&
                  rightImage.image->pixels()[3] == 255 && rightImage.image->pixels()[0] == 255,
              "atlas regions preserve source coordinates and alpha without aliasing cached pixels");
        auto invalidRegion = store.request(path, 0, 32, {50, 0, 32, 32});
        check(wait(invalidRegion).state == ImageState::Failed, "out-of-source atlas regions fail asynchronously");
        ImageStore atlasBudget({4096, 64 * 1024 * 1024, 8});
        auto cropped = atlasBudget.request(path, 0, 16, {32, 0, 32, 32});
        const auto croppedImage = wait(cropped);
        check(croppedImage.state == ImageState::Ready && croppedImage.image->width() == 16 &&
                  croppedImage.image->height() == 16 && atlasBudget.stats().decodedBytes == 1024,
              "only the visible atlas region consumes decoded-memory budget");
        auto replacement = store.request(path, 1);
        check(wait(replacement).image->id() != decoded.image->id(),
              "resource revisions keep old and new identities separate");
        auto missing = store.request(directory / L"missing.png");
        check(wait(missing).state == ImageState::Failed,
              "missing files become failed resources rather than render exceptions");
        const auto corrupt = directory / L"broken.png";
        std::ofstream(corrupt, std::ios::binary) << "invalid image";
        auto broken = store.request(corrupt);
        check(wait(broken).state == ImageState::Failed, "corrupt codecs report a failed resource");
        ImageStore limited({8192, 64 * 1024 * 1024, 4});
        auto pinned = limited.request(path);
        auto external = wait(pinned);
        check(external.state == ImageState::Ready && limited.stats().decodedBytes == 8192,
              "decoded memory includes pixels held by consumers");
        pinned.cancel();
        auto refused = limited.request(path, 2);
        check(wait(refused).state == ImageState::Failed && limited.stats().peakDecodedBytes <= 8192,
              "external snapshots pin the hard decoded-memory budget");
        external = {};
        refused.cancel();
        auto retried = limited.request(path, 2);
        check(wait(retried).state == ImageState::Ready,
              "failed requests can recover with the same revision once consumers release memory");
        retried.cancel();
        limited.trim();
        auto recovered = limited.request(path, 3);
        check(wait(recovered).state == ImageState::Ready && limited.stats().decodedBytes == 8192,
              "released resources reclaim capacity and later requests recover");
        ImageStore entries({64 * 1024 * 1024, 64 * 1024 * 1024, 1});
        auto occupying = entries.request(path);
        wait(occupying);
        auto full = entries.request(path, 1);
        check(full.snapshot().state == ImageState::Failed && entries.stats().entries == 1,
              "active requests cannot exceed the entry budget");
        occupying.cancel();
        entries.trim();
        auto next = entries.request(path, 2);
        check(wait(next).state == ImageState::Ready, "eviction permits new requests after cancellation");
        const auto retained = wait(next);
        next.cancel();
        auto newKey = entries.request(path, 3);
        check(wait(newKey).state == ImageState::Ready && retained.image->pixels()[3] == 128 &&
                  entries.stats().entries == 1,
              "retained transition pixels do not pin obsolete cache keys or block new DPI requests");
        bool replacementsReady = true;
        for (uint64_t revision = 10; revision < 80; ++revision) {
            auto abandoned = store.request(path, revision);
            abandoned.cancel();
            auto renewed = store.request(path, revision);
            replacementsReady &= wait(renewed).state == ImageState::Ready;
        }
        check(replacementsReady, "immediate cancellation and re-request never inherit a cancelled job");

        // Deleting the source proves drawing only consumes already decoded pixels.
        std::filesystem::remove(path);
        std::vector<uint8_t> output(100 * 100 * 4);
        FrameBuffer frame{100, 100, 400, output.size(), output.data(), 1};
        const auto draw = [&](ImagePlacement placement) {
            canvas.render(frame, {}, [&](auto&, auto) {
                canvas.image(*decoded.image, {0, 0, 100, 100}, placement);
            });
        };
        draw({ImageFit::Contain});
        check(output[3] == 0 && output[(50 * 100 + 10) * 4 + 3] == 128,
              "contain letterboxes without reading the source file");
        draw({ImageFit::Cover});
        check(output[(10 * 100 + 10) * 4 + 3] > 0, "cover fills the destination and clips overflow");
        draw({ImageFit::Stretch, 1, 2});
        check(output[(50 * 100 + 50) * 4 + 2] == 255 && output[(50 * 100 + 50) * 4] == 0,
              "sprite frames and stretch use the selected source cell");
        check(canvas.imageUploadBytes() == 8192, "repeated placement reuses one uploaded bitmap");
        for (double dpr : {1., 1.25, 1.5, 2., 3.}) {
            output.resize(size_t(100 * dpr) * size_t(100 * dpr) * 4);
            frame = {uint32_t(100 * dpr), uint32_t(100 * dpr), uint32_t(400 * dpr), output.size(), output.data(), dpr};
            canvas.render(frame, {}, [&](auto&, auto) {
                canvas.image(*decoded.image, {0, 0, 100, 100});
            });
            check(canvas.imageUploadBytes() == 8192 && output[3] == 0,
                  "DPI rebuilds upload from decoded memory without redecoding");
        }
        bool cachedAfterDeletion = true;
        canvas.render(frame, {}, [&](auto&, auto) {
            for (uint64_t revision = 10; revision < 80; ++revision) {
                auto cached = store.request(path, revision);
                auto resource = wait(cached);
                cachedAfterDeletion &= resource.state == ImageState::Ready;
                if (resource.image) {
                    canvas.image(*resource.image, {0, 0, 100, 100});
                }
            }
        });
        check(cachedAfterDeletion, "cached revisions survive deletion of the source file");
        check(canvas.imageUploadBytes() == 64 * 8192, "uploaded bitmap LRU stays bounded across seventy resources");
        Scene scene;
        View image;
        image.kind = ViewKind::Image;
        image.imageCells = 2;
        const auto node = scene.add(0, image);
        scene.imageResource(node, decoded);
        scene.arrange(canvas, {0, 0, 100, 100}, 3);
        const auto paint = [&] {
            canvas.render(frame, {}, [&](auto&, auto) {
                scene.draw(canvas);
            });
        };
        paint();
        scene.imageResource(node, decoded);
        check(!scene.needsPaint(), "identical scene resource snapshots remain idle");
        const auto layouts = scene.stats().layouts;
        scene.imageResource(node, {ImageState::Loading});
        paint();
        scene.imageResource(node, {ImageState::Failed, {}, "missing"});
        paint();
        check(!scene.needsLayout() && scene.stats().layouts == layouts,
              "loading and failed placeholders only request painting");
        scene.remove(node);
        canvas.clearImageUploads();
        check(canvas.imageUploadBytes() == 0, "uploaded resources can be explicitly released");
        ImageHandle survivor;
        {
            ImageStore temporary;
            survivor = temporary.request(corrupt);
        }
        check(survivor.snapshot().state != ImageState::Loading,
              "store shutdown joins the worker and settles surviving handles");
        std::filesystem::remove(corrupt);
        std::filesystem::remove(directory);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
