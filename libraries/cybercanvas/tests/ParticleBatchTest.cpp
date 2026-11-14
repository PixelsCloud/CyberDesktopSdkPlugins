#include <CyberCanvas/Canvas.h>
#include <CyberCanvas/GpuInterop.h>
#include <CyberCanvas/Image.h>
#include <CyberCanvas/MemoryBudget.h>
#include <CyberCanvas/Native.h>
#include <CyberCanvas/Particles.h>
#include <d3d11.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
using namespace cybercanvas;

void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

struct Device {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;

    Device() {
        require(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
                                  0, D3D11_SDK_VERSION, &device, nullptr, &context));
    }
};

// The pre-change emitter's exact drawing path, kept only as a visual/timing reference.
void reference(Canvas& canvas, std::span<const ParticleView> particles, const ImageData* atlas = nullptr,
               uint32_t cells = 1) {
    for (const auto& p : particles) {
        if (p.size <= 0 || !(p.color & 255)) {
            continue;
        }
        if (atlas) {
            const auto cell = std::min(cells - 1, uint32_t(std::clamp(p.age / p.lifetime, 0., 1.) * cells));
            canvas.saved([&] {
                canvas.translate(p.position.x, p.position.y);
                canvas.rotate(p.rotation);
                canvas.image(*atlas, {-p.size / 2, -p.size / 2, p.size, p.size},
                             {.cell = cell, .cells = cells, .opacity = (p.color & 255) / 255., .clip = false});
            });
        } else {
            canvas.oval(p.position.x, p.position.y, p.size / 2, p.size / 2, p.color);
        }
    }
}

void render(Device& device, GpuSurface& surface, Canvas& canvas, std::span<const ParticleView> particles,
            uint32_t width, uint32_t height, double dpi, bool batch, const ImageData* atlas = nullptr,
            uint32_t cells = 1, bool transformed = false) {
    const FrameBuffer frame{width, height, width * 4, 0, nullptr, dpi};
    check(surface.render(device.device.Get(), device.context.Get(), width, height, dpi,
                         [&](ID2D1RenderTarget* target, bool batched) {
                             canvas.targetForFrame(target, frame, batched);
                             canvas.render(frame, {}, [&](Canvas& draw, Rect) {
                                 if (transformed) {
                                     draw.translate(14.25, 5.5);
                                     draw.rotate(7);
                                     draw.scale(.95, 1.1);
                                 }
                                 if (batch) {
                                     draw.particles(particles, atlas, cells);
                                 } else {
                                     reference(draw, particles, atlas, cells);
                                 }
                             });
                             return true;
                         }) != nullptr,
          "particle GPU frame failed");
}

std::vector<uint8_t> readback(Device& device, GpuSurface& surface) {
    ComPtr<ID3D11Resource> resource;
    surface.view()->GetResource(&resource);
    ComPtr<ID3D11Texture2D> texture;
    require(resource.As(&texture));
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = description.MiscFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    require(device.device->CreateTexture2D(&description, nullptr, &staging));
    device.context->CopyResource(staging.Get(), texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    require(device.context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
    std::vector<uint8_t> pixels(size_t(description.Width) * description.Height * 4);
    for (uint32_t y = 0; y < description.Height; ++y) {
        std::copy_n(static_cast<const uint8_t*>(mapped.pData) + y * mapped.RowPitch, description.Width * 4,
                    pixels.data() + size_t(y) * description.Width * 4);
    }
    device.context->Unmap(staging.Get(), 0);
    return pixels;
}

double error(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    check(a.size() == b.size(), "comparison sizes differ");
    double difference = 0;
    size_t visible = 0;
    for (size_t p = 0; p < a.size(); p += 4) {
        if (!a[p + 3] && !b[p + 3]) {
            continue;
        }
        ++visible;
        for (size_t c = 0; c < 4; ++c) {
            difference += std::abs(int(a[p + c]) - int(b[p + c]));
        }
    }
    return difference / std::max(size_t(1), visible * 4);
}

double interiorError(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, uint32_t width, uint32_t height) {
    double difference = 0;
    size_t samples = 0;
    for (uint32_t y = 1; y + 1 < height; ++y) {
        for (uint32_t x = 1; x + 1 < width; ++x) {
            const auto offset = (size_t(y) * width + x) * 4;
            if (!a[offset + 3]) {
                continue;
            }
            bool solid = true;
            for (const int dy : {-1, 0, 1}) {
                for (const int dx : {-1, 0, 1}) {
                    const auto adjacent = (size_t(int(y) + dy) * width + uint32_t(int(x) + dx)) * 4;
                    solid &= std::abs(int(a[offset + 3]) - int(a[adjacent + 3])) <= 1;
                }
            }
            if (solid) {
                for (size_t c = 0; c < 4; ++c) {
                    difference += std::abs(int(a[offset + c]) - int(b[offset + c]));
                    ++samples;
                }
            }
        }
    }
    return difference / std::max(size_t(1), samples);
}

std::vector<ParticleView> fixture(size_t count, double width = 1920, double height = 1080) {
    std::vector<ParticleView> result;
    result.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        ParticleView particle{};
        particle.position = {10.25 + std::fmod(i * 17.31, width - 20), 10.375 + std::fmod(i * 29.73, height - 20)};
        particle.size = 3 + i % 13;
        particle.age = (i % 8) / 7.;
        particle.lifetime = 1;
        particle.rotation = double(i % 9) * 13;
        particle.color =
            (uint32_t(64 + i % 192) << 24) | (uint32_t(180 - i % 100) << 16) | 0x0000c000 | uint32_t(80 + i % 176);
        result.push_back(particle);
    }
    return result;
}

void visuals(Device& device, std::ostream& report, const std::filesystem::path& output) {
    std::vector<uint8_t> image(24 * 8 * 4);
    for (size_t y = 0; y < 8; ++y) {
        for (size_t x = 0; x < 24; ++x) {
            const auto p = (y * 24 + x) * 4;
            image[p + (x < 12 ? 2 : 0)] = 180;
            image[p + 1] = uint8_t(12 * y);
            image[p + 3] = 192;
        }
    }
    const auto atlas = ImageData::fromPremultipliedBgra(24, 8, std::move(image));
    auto particles = fixture(100, 480, 240);
    for (const double dpi : {1., 1.25, 1.5, 2.}) {
        for (const bool pictures : {false, true}) {
            for (const bool transformed : {false, true}) {
                Canvas old, current;
                GpuSurface before, after;
                render(device, before, old, particles, uint32_t(512 * dpi), uint32_t(300 * dpi), dpi, false,
                       pictures ? atlas.get() : nullptr, pictures ? 2 : 1, transformed);
                render(device, after, current, particles, uint32_t(512 * dpi), uint32_t(300 * dpi), dpi, true,
                       pictures ? atlas.get() : nullptr, pictures ? 2 : 1, transformed);
                auto referencePixels = readback(device, before), batchedPixels = readback(device, after);
                const auto mean = error(referencePixels, batchedPixels);
                const auto interior =
                    interiorError(referencePixels, batchedPixels, uint32_t(512 * dpi), uint32_t(300 * dpi));
                if (pictures && dpi == 1 && !transformed) {
                    for (auto* pixels : {&referencePixels, &batchedPixels}) {
                        for (size_t p = 0; p < pixels->size(); p += 4) {
                            std::swap((*pixels)[p], (*pixels)[p + 2]);
                        }
                    }
                    check(old.save((output / "pictures-reference.png").wstring(),
                                   {512, 300, 2048, referencePixels.size(), referencePixels.data(), 1}),
                          "reference save");
                    check(current.save((output / "pictures-batched.png").wstring(),
                                       {512, 300, 2048, batchedPixels.size(), batchedPixels.data(), 1}),
                          "batch save");
                }
                report << "visual," << dpi << ',' << pictures << ',' << transformed << ',' << mean << ',' << interior
                       << '\n';
                std::cout << "Visual mean channel error " << dpi << ' ' << pictures << ' ' << transformed << ": "
                          << mean << ", interior " << interior << std::endl;
                // Sprite padding replaces native rectangle coverage at edges;
                // opaque interiors must retain their original RGB and alpha.
                check(mean < (pictures ? 3. : 7.) && interior < .75,
                      "batched particles changed appearance beyond tolerance");
                const auto warm = current.stats();
                for (int i = 0; i < 10; ++i) {
                    render(device, after, current, particles, uint32_t(512 * dpi), uint32_t(300 * dpi), dpi, true,
                           pictures ? atlas.get() : nullptr, pictures ? 2 : 1, transformed);
                }
                const auto steady = current.stats();
                check(steady.uploads.count == warm.uploads.count &&
                          steady.particleAtlasBuilds == warm.particleAtlasBuilds &&
                          steady.particleScratchBytes == warm.particleScratchBytes && steady.pixelCopies.count == 0,
                      "warm particles upload/rebuild/allocate or copy full-frame pixels");
                check(steady.spriteBatches - warm.spriteBatches == 10, "one atlas should issue one batch per frame");
                check(current.trimCaches() && current.stats().particleAtlasBytes == 0 &&
                          current.stats().particleScratchBytes == 0,
                      "idle trim retained particle resources");
                render(device, after, current, particles, 512, 300, 1, true, pictures ? atlas.get() : nullptr,
                       pictures ? 2 : 1);
            }
        }
    }
    Canvas canvas;
    GpuSurface surface;
    Device replacement;
    render(device, surface, canvas, particles, 512, 300, 1, true);
    render(replacement, surface, canvas, particles, 1024, 600, 2, true);
    check(canvas.stats().spriteBatches >= 2, "replacement device did not rebuild particle resources");
    render(replacement, surface, canvas, {}, 1024, 600, 2, true);
    check(canvas.stats().particleAtlasBytes == 0, "empty emitter retained its circle atlas");
}

template <typename Paint>
void frame(Device& device, GpuSurface& surface, Canvas& canvas, Paint&& paint) {
    const FrameBuffer output{512, 300, 2048, 0, nullptr, 1};
    check(surface.render(device.device.Get(), device.context.Get(), 512, 300, 1,
                         [&](ID2D1RenderTarget* target, bool batched) {
                             canvas.targetForFrame(target, output, batched);
                             canvas.render(output, {}, [&](Canvas& draw, Rect) {
                                 paint(draw);
                             });
                             return true;
                         }) != nullptr,
          "particle contract frame failed");
}

void contracts(Device& device) {
    Canvas canvas;
    GpuSurface surface;
    ParticleView red{}, blue{};
    red.position = blue.position = {64, 64};
    red.size = blue.size = 20;
    red.color = 0xff000080;
    blue.color = 0x0000ff80;
    frame(device, surface, canvas, [&](Canvas& draw) {
        draw.particles(std::span(&red, 1));
        draw.particles(std::span(&blue, 1));
        OffscreenSurface white;
        draw.renderLayer(white, {8, 8, 1}, [](Canvas& layer) {
            layer.box(0, 0, 8, 8, 0, 0xffffffff);
        });
        std::array<D2D1_RECT_F, 1> destination{D2D1::RectF(80, 10, 88, 18)};
        const std::array<D2D1_RECT_U, 1> source{D2D1::RectU(0, 0, 8, 8)};
        const std::array<float, 1> alpha{.5f};
        draw.sprites(white.bitmap(), destination, source, {}, ImageSampling::Smooth, alpha);
        destination[0] = D2D1::RectF(100, 10, 108, 18);
        draw.sprites(white.bitmap(), destination, source);
    });
    const auto pixels = readback(device, surface);
    const auto at = [&](size_t x, size_t y, size_t channel) {
        return pixels[(y * 512 + x) * 4 + channel];
    };
    check(std::abs(int(at(64, 64, 0)) - 128) <= 1 && std::abs(int(at(64, 64, 2)) - 64) <= 1 &&
              std::abs(int(at(64, 64, 3)) - 192) <= 1,
          "batch reuse changed translucent submission order or premultiplied alpha");
    check(at(104, 14, 0) == 255 && at(104, 14, 1) == 255 && at(104, 14, 2) == 255 && at(104, 14, 3) == 255 &&
              std::abs(int(at(84, 14, 3)) - 128) <= 1,
          "legacy sprite opacity/colors were inherited from a previous batch");

    auto hidden = fixture(3);
    hidden[0].position = {-10000, -10000};
    hidden[1].color = 0;
    hidden[2].size = 0;
    const auto old = canvas.stats();
    frame(device, surface, canvas, [&](Canvas& draw) {
        draw.particles(hidden);
    });
    check(canvas.stats().spriteBatches == old.spriteBatches && canvas.stats().particleCulled == old.particleCulled + 3,
          "invisible particles still submit graphics work");
    auto oversized = red;
    oversized.size = 600;
    const auto fallbacks = canvas.stats().particleFallbacks;
    frame(device, surface, canvas, [&](Canvas& draw) {
        draw.particles(std::span(&oversized, 1));
        auto invalid = red;
        invalid.position.x = std::numeric_limits<double>::quiet_NaN();
        bool rejected = false;
        try {
            draw.particles(std::span(&invalid, 1));
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "non-finite physics snapshots reached the GPU");
        rejected = false;
        try {
            draw.particles({}, nullptr, 0);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected, "invalid empty material was accepted");
        draw.particles(std::span(&blue, 1));
    });
    check(canvas.stats().particleFallbacks == fallbacks + 1,
          "oversized circles were blurred/clipped rather than retaining their vector path");

    ParticleSettings settings;
    settings.maximum = 10000;
    settings.rate = settings.minimumSpeed = settings.maximumSpeed = 0;
    settings.gravity = {};
    settings.shape = EmissionShape::Rectangle;
    settings.extent = {450, 250};
    ParticleEmitter emitter(settings);
    emitter.origin({256, 150});
    emitter.burst(10000);
    const auto beforeEmitter = canvas.stats();
    frame(device, surface, canvas, [&](Canvas& draw) {
        emitter.draw(draw);
    });
    check(canvas.stats().spriteBatches == beforeEmitter.spriteBatches + 1 &&
              canvas.stats().spriteInstances == beforeEmitter.spriteInstances + 10000,
          "the public emitter did not adopt the large batch path");
    emitter.visible(false);
    emitter.advance(.1);
    check(emitter.stats().steps == 0, "hidden emitter advanced its simulator");

    MemoryBudget budget(256 * 1024);
    Canvas limited;
    limited.resourceAccount({&budget, [](void* context, uint64_t bytes) -> void* {
                                 return makeMemoryLease(static_cast<MemoryBudget*>(context)->reserve(bytes)).Detach();
                             }});
    GpuSurface target;
    const auto compactParticles = fixture(100, 500, 290), heavyParticles = fixture(10000, 500, 290);
    frame(device, target, limited, [&](Canvas& draw) {
        draw.particles(compactParticles);
    });
    check(budget.used() > limited.stats().particleScratchBytes, "particle buffers/materials bypassed the budget");
    bool rejected = false;
    try {
        frame(device, target, limited, [&](Canvas& draw) {
            draw.particles(heavyParticles);
        });
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, "large particle buffers exceeded the host memory budget");
    frame(device, target, limited, [&](Canvas& draw) {
        draw.particles(compactParticles);
    });
    check(limited.trimCaches(), "particle budget cache trim failed");
    target.retireIdleResources(0);
    target.reset();
    device.context->ClearState();
    device.context->Flush();
    check(budget.used() == 0, "particle cache leases survived retirement");
}

template <typename T>
T query(Device& device, ID3D11Query* value) {
    T result{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    HRESULT status = S_FALSE;
    while ((status = device.context->GetData(value, &result, sizeof(result), 0)) == S_FALSE &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    require(status);
    check(status == S_OK, "GPU timestamp deadline exceeded");
    return result;
}

void performance(Device& device, std::ostream& report) {
    report << "path,count,physical_width,physical_height,dpi,cpu_submit_ms,gpu_timeline_interval_ms,batches_per_frame,"
              "atlas_"
              "bytes,scratch_bytes\n";
    constexpr int frames = 12;
    for (const auto count : {1000u, 10000u, 50000u}) {
        const auto particles = fixture(count);
        for (const auto dpi : {1., 2.}) {
            for (const bool batched : {false, true}) {
                GpuSurface surface;
                Canvas canvas;
                const auto draw = [&] {
                    render(device, surface, canvas, particles, uint32_t(1920 * dpi), uint32_t(1080 * dpi), dpi,
                           batched);
                };
                for (int warm = 0; warm < 4; ++warm) {
                    draw();
                }
                ComPtr<ID3D11Query> disjoint, start, end;
                const D3D11_QUERY_DESC disjointDesc{D3D11_QUERY_TIMESTAMP_DISJOINT, 0},
                    timestampDesc{D3D11_QUERY_TIMESTAMP, 0};
                require(device.device->CreateQuery(&disjointDesc, &disjoint));
                require(device.device->CreateQuery(&timestampDesc, &start));
                require(device.device->CreateQuery(&timestampDesc, &end));
                device.context->Begin(disjoint.Get());
                device.context->End(start.Get());
                const auto batches = canvas.stats().spriteBatches;
                const auto cpu = std::chrono::steady_clock::now();
                for (int i = 0; i < frames; ++i) {
                    draw();
                }
                const auto cpuMs =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cpu).count() / frames;
                device.context->End(end.Get());
                device.context->End(disjoint.Get());
                device.context->Flush();  // Benchmark synchronization only, never the product draw path.
                const auto frequency = query<D3D11_QUERY_DATA_TIMESTAMP_DISJOINT>(device, disjoint.Get());
                const auto first = query<UINT64>(device, start.Get()), last = query<UINT64>(device, end.Get());
                check(!frequency.Disjoint && frequency.Frequency, "GPU clock changed during benchmark");
                const double gpuMs = (last - first) * 1000. / frequency.Frequency / frames;
                const auto stats = canvas.stats();
                report << (batched ? "batch" : "reference") << ',' << count << ',' << uint32_t(1920 * dpi) << ','
                       << uint32_t(1080 * dpi) << ',' << dpi << ',' << cpuMs << ',' << gpuMs << ','
                       << double(stats.spriteBatches - batches) / frames << ',' << stats.particleAtlasBytes << ','
                       << stats.particleScratchBytes << '\n';
                report.flush();
                std::cout << (batched ? "Batch " : "Reference ") << count << " @" << dpi << ": CPU " << cpuMs
                          << " ms, GPU timestamp interval " << gpuMs << " ms\n";
                check(!batched || stats.spriteBatches - batches == frames, "large particle batches fragmented");
            }
        }
    }
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    check(argc == 2, "expected fixed test output directory");
    const std::filesystem::path output(argv[1]);
    std::filesystem::create_directories(output);
    std::ofstream visualReport(output / "visual.csv"), timingReport(output / "performance.csv");
    Device device;
    visuals(device, visualReport, output);
    contracts(device);
    performance(device, timingReport);
    std::cout
        << "PASS particle visual fidelity, GPU batching, warm caches, device/DPI/idle lifecycle and measured load.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
