#include <CyberCanvas/GpuInterop.h>
#include <CyberCanvas/Native.h>
#include <d3d11.h>
#include <sdk/Appearance.h>
#include <sdk/services/GpuPass.h>
#include <sdk/services/RenderOutput.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "plugins/particle-fountains/AudioResponse.h"
#include "plugins/particle-fountains/Choreography.h"
#include "plugins/particle-fountains/GpuParticles.h"
#include "plugins/particle-fountains/Model.h"
#include "plugins/particle-fountains/Renderer.h"

namespace {
using namespace fountains;
constexpr auto kKind = Kind::Spectrum;

struct Variant {
    const char* suffix;
    uint32_t columns, rows;
};

constexpr std::array<Variant, 10> kVariants{{{"4x1", 4, 1},
                                             {"6x1", 6, 1},
                                             {"8x1", 8, 1},
                                             {"10x1", 10, 1},
                                             {"12x1", 12, 1},
                                             {"4x2", 4, 2},
                                             {"6x2", 6, 2},
                                             {"8x2", 8, 2},
                                             {"10x2", 10, 2},
                                             {"12x2", 12, 2}}};

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

Drive profile() {
    Drive result;
    for (size_t i = 0; i < result.bands.size(); ++i) {
        const double low = (double(i) - 12) / 10, middle = (double(i) - 34) / 2;
        const float raw = float(.18 * (.04 + .90 * std::exp(-low * low) + .65 * std::exp(-middle * middle)));
        result.bands[i] = particleSpectrumResponse(raw, 1.8);
    }
    return result;
}

void bounds(const Frame& frame) {
    check(frame.columnCount >= 63 && frame.columnCount <= 191 &&
              frame.width == uint32_t(std::lround(40 + 600. * (frame.columnCount - 1) / 62)),
          "the shared physics scene expands with the actual column count");
    for (size_t i = 0; i < frame.particles.size(); ++i) {
        const auto& p = frame.particles[i];
        if (p.opacity == 0) {
            continue;
        }
        check(std::isfinite(p.x) && std::isfinite(p.y) && p.y >= 6 && p.y <= 191,
              "real Box2D droplets remain inside the particle envelope");
        check(p.y >= 25.9f, "even full-scale input retains headroom above the particle scene");
        check(std::abs(p.x - nozzleSource(kKind, i % frame.columnCount)) <= 1.11,
              "each particle column preserves its own horizontal lane");
        if (p.y < 174) {
            check(frame.columnLevels[i % frame.columnCount] > .001,
                  "a frequency cannot spray high in another frequency's column");
        }
    }
}

void signalTests() {
    check(particleSpectrumResponse(0, 1.8) == 0 && particleSpectrumResponse(.1f, 0) == 0 &&
              particleSpectrumResponse(std::numeric_limits<float>::quiet_NaN(), 1.8) == 0,
          "silence, disabled gain and invalid input do not emit particles");
    float previous = 0;
    for (float raw : {.02f, .08f, .14f, .25f, .5f, 1.f}) {
        const float response = particleSpectrumResponse(raw, 1.8);
        check(response > previous && response < .98f,
              "normal and loud FFT bands retain distinct heights with headroom instead of clipping");
        previous = response;
    }
    check(particleSpectrumResponse(.14f, 1.8) > .8f && particleSpectrumResponse(.25f, 1.8) > .9f,
          "ordinary music peaks use the upper range instead of remaining below half height");
    check(nozzleCount(kKind) == 63 && baseParticleCount(kKind) == 3200 && defaultParticleCount(kKind) == 4800 &&
              defaultParticleRadius(kKind) == 2,
          "63 dense columns reuse the existing bounded fountain pool");
    for (const size_t band : {size_t(0), size_t(31), size_t(62)}) {
        Model model(kKind, {.count = 1260});
        Drive input;
        input.sampleRate = 0;
        input.bands[band] = 1;
        for (int tick = 0; tick < 70; ++tick) {
            model.drive(input);
            model.advance(.02);
        }
        const auto& frame = model.frame();
        bounds(frame);
        check(frame.columnLevels[band] > .99 && frame.columnPeaks[band] > .99,
              "FFT-only first, middle and last bands drive independent heights and peaks");
        size_t airborne = 0;
        for (size_t i = band; i < frame.count; i += 63) {
            const auto& p = frame.particles[i];
            airborne += p.opacity > 0 && p.y < 120;
        }
        check(airborne > 0, "selected columns contain actual airborne particles");
        for (size_t other = 0; other < 63; ++other) {
            if (other != band) {
                check(frame.columnLevels[other] == 0 && frame.columnPeaks[other] == 0,
                      "isolated tones do not excite neighboring frequency columns");
            }
        }
        input.bands.fill(0);
        model.drive(input);
        model.advance(.1);
        check(model.frame().columnPeaks[band] > model.frame().columnLevels[band],
              "blue peak markers hold while their particle column falls");
        for (int tick = 0; tick < 150; ++tick) {
            model.advance(.02);
        }
        check(model.frame().columnLevels[band] < .001 && model.frame().columnPeaks[band] < .001,
              "source loss releases both columns and peak markers");
    }
}

cdsdk::WidgetAppearance appearance(const std::string& theme, const std::string& identity = pluginId(kKind)) {
    auto result =
        theme == "color" ? cdsdk::widgetFullColorPalette(identity) : cdsdk::widgetThemePalette(theme == "dark");
    result.background = false;
    result.shadow = false;
    return fountainPalette(kKind, result);
}

void renderTests(const std::filesystem::path& output) {
    Model model(kKind);
    uint64_t ns = 0;
    for (int tick = 0; tick < 150; ++tick) {
        model.drive(profile());
        const auto start = std::chrono::steady_clock::now();
        model.advance(.02);
        ns += uint64_t(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
        bounds(model.frame());
    }
    Renderer renderer;
    const auto directory = output / folder(kKind);
    std::filesystem::create_directories(directory);
    double referencePitch = 0;
    for (const auto& variant : kVariants) {
        const std::string identity = std::string("com.cyberdesktop.particles.fountain-spectrum.") + variant.suffix;
        check(kindForId(identity) == kKind, "all layout identities reuse one audio and physics model");
        const auto columns = spectrumColumnsForId(identity);
        check(columns == 63 + (variant.columns - 4) * 16, "wider layouts increase their column count");
        Model variantModel(kKind, {.count = 4800, .radius = 2, .spectrumColumns = columns});
        for (int tick = 0; tick < 90; ++tick) {
            variantModel.drive(profile());
            variantModel.advance(.02);
        }
        bounds(variantModel.frame());
        check(variantModel.frame().count == 4800, "layout changes preserve the requested particle budget");
        const auto source = profile();
        for (size_t column = 0; column < columns; ++column) {
            const double position = double(column) * 62 / (columns - 1);
            const auto first = size_t(position), last = std::min(first + 1, source.bands.size() - 1);
            const double expected =
                std::lerp(double(source.bands[first]), double(source.bands[last]), position - first);
            check(std::abs(variantModel.frame().columnLevels[column] - expected) < .0001,
                  "all added columns interpolate the existing 63 stable audio bands");
        }
        const auto variantOutput = output / (std::string("spectrum-") + variant.suffix);
        std::filesystem::create_directories(variantOutput);
        for (const std::string theme : {"light", "dark", "color"}) {
            auto style = appearance(theme, identity);
            style.background = false;
            renderer.configure(style, true, false);
            for (const double dpi : {1., 1.5, 2.}) {
                const uint32_t w = uint32_t(80 * variant.columns * dpi), h = uint32_t(100 * variant.rows * dpi);
                std::vector<uint8_t> pixels(size_t(w) * h * 4);
                const CdFrame frame{sizeof(frame), w, h, w * 4, pixels.size(), pixels.data(), dpi};
                check(renderer.render(kKind, variantModel.frame(), frame, {}), "actual layout and theme rendering");
                uint32_t first = w, last = 0;
                for (uint32_t y = 0; y < h; ++y) {
                    for (uint32_t x = 0; x < w; ++x) {
                        const bool painted = pixels[(size_t(y) * w + x) * 4 + 3] != 0;
                        if (x < uint32_t(6 * dpi) || y < uint32_t(6 * dpi) || x >= w - uint32_t(6 * dpi) ||
                            y >= h - uint32_t(6 * dpi)) {
                            check(!painted, "all outer edges retain six logical pixels");
                        }
                        if (painted) {
                            first = std::min(first, x);
                            last = std::max(last, x);
                        }
                    }
                }
                check(first < uint32_t(14 * dpi) && last > w - uint32_t(14 * dpi),
                      "frequency columns fill the width instead of leaving centered side gutters");
                if (dpi == 1.5) {
                    if (theme == "light") {
                        std::vector<double> centers;
                        std::vector<bool> markers(w);
                        for (uint32_t y = 0; y < h; ++y) {
                            for (uint32_t x = 0; x < w; ++x) {
                                const auto* pixel = pixels.data() + (size_t(y) * w + x) * 4;
                                markers[x] =
                                    markers[x] || (pixel[3] > 20 && pixel[2] > 2 * pixel[1] && pixel[2] > 2 * pixel[0]);
                            }
                        }
                        for (uint32_t x = 0; x < w;) {
                            if (!markers[x]) {
                                ++x;
                                continue;
                            }
                            const auto start = x;
                            while (x < w && markers[x]) {
                                ++x;
                            }
                            centers.push_back((double(start) + x - 1) / 2);
                        }
                        if (centers.size() != columns) {
                            renderer.save((output / "spectrum-spacing.png").wstring(), frame);
                            throw std::runtime_error(std::string("peak marker count for ") + variant.suffix + ": " +
                                                     std::to_string(centers.size()) + "/" + std::to_string(columns));
                        }
                        const double pitch = (centers.back() - centers.front()) / (columns - 1) / dpi;
                        if (referencePitch == 0) {
                            referencePitch = pitch;
                        }
                        check(std::abs(pitch / referencePitch - 1) < .05,
                              "measured column spacing stays within five percent of 4x1");
                    }
                    check(renderer.save((variantOutput / ("preview-" + theme + ".png")).wstring(), frame),
                          "save each layout's own native theme preview");
                    style.background = false;
                    renderer.configure(style, true, false);
                }
            }
        }
    }
    std::ofstream report(directory / "model.csv");
    report << "columns,particles,physics_hz,cpu_model_mean_ms\n63," << model.frame().count << ',' << kPhysicsHz << ','
           << double(ns) / 150 / 1e6 << '\n';
}

struct GpuHost {
    CdServiceHostApi api{};
    cybercanvas::ComPtr<ID2D1RenderTarget> target;
    uint32_t scope = 0;
    uint64_t copies = 0, batches = 0;
    std::optional<std::reference_wrapper<cybercanvas::GpuSurface>> activeSurface;
    std::optional<CdFrame> activeFrame;
    GpuHost();
};

GpuHost::GpuHost() {
    api.input.media.base.struct_size = sizeof(api);
    api.input.media.base.abi_version = 1;
    api.query_service = [](void*, const char* id, uint32_t version, void* result, uint32_t size) -> CdResult {
        if (version == 1 && !std::strcmp(id, CD_SERVICE_GPU_PASS) && size >= sizeof(CdGpuPassApi)) {
            *static_cast<CdGpuPassApi*>(result) = {
                sizeof(CdGpuPassApi), 1,
                [](void* context, CdGpuPassCallback callback, void* user, uint64_t) -> CdResult {
                    auto& host = *static_cast<GpuHost*>(context);
                    if (!host.activeSurface || !host.activeFrame) {
                        return CD_ERROR_UNSUPPORTED;
                    }
                    struct Request {
                        CdGpuPassCallback callback;
                        void* user;
                        CdFrame frame;
                    } request{callback, user, *host.activeFrame};
                    const bool result = host.activeSurface->get().nativePass(
                        &request, [](void* context, ID3D11Device* device, ID3D11DeviceContext* immediate,
                                     ID3D11RenderTargetView* target) {
                            auto& request = *static_cast<Request*>(context);
                            const CdGpuPassContext pass{sizeof(pass),
                                                        1,
                                                        request.frame.width,
                                                        request.frame.height,
                                                        request.frame.device_pixel_ratio,
                                                        device,
                                                        immediate,
                                                        target};
                            return request.callback(request.user, &pass) == CD_OK;
                        });
                    if (result) {
                        ++host.batches;
                    }
                    return result ? CD_OK : CD_ERROR_INTERNAL;
                }};
            return CD_OK;
        }
        if (version != 1 || std::strcmp(id, CD_SERVICE_RENDER_OUTPUT) || size < sizeof(CdRenderOutputApi)) {
            return CD_ERROR_UNSUPPORTED;
        }
        *static_cast<CdRenderOutputApi*>(result) = {
            sizeof(CdRenderOutputApi),
            1,
            [](void*) -> CdResult {
                return CD_OK;
            },
            [](void* context, const CdFrame*, CdRenderSession* output) -> CdResult {
                auto& host = *static_cast<GpuHost*>(context);
                *output = {sizeof(*output), 1, CD_OUTPUT_GPU, host.scope, 1, 1, 1, host.target.Get()};
                return CD_OK;
            },
            [](void* context, const CdRenderReport* report) -> CdResult {
                auto& host = *static_cast<GpuHost*>(context);
                host.copies += report->pixel_copy_bytes;
                host.batches += report->sprite_batches;
                return report->result == CD_OUTPUT_PAINTED ? CD_OK : CD_ERROR_INTERNAL;
            },
            [](void*) -> CdResult {
                return CD_OK;
            }};
        return CD_OK;
    };
}

std::vector<uint8_t> readGpuPixels(ID3D11Device& device, ID3D11DeviceContext& context, ID3D11ShaderResourceView& view) {
    cybercanvas::ComPtr<ID3D11Resource> resource;
    view.GetResource(&resource);
    cybercanvas::ComPtr<ID3D11Texture2D> texture;
    cybercanvas::require(resource.As(&texture));
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    cybercanvas::ComPtr<ID3D11Texture2D> staging;
    cybercanvas::require(device.CreateTexture2D(&description, nullptr, &staging));
    context.CopyResource(staging.Get(), texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    cybercanvas::require(context.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
    std::vector<uint8_t> pixels(size_t(description.Width) * description.Height * 4);
    for (uint32_t y = 0; y < description.Height; ++y) {
        const auto* source = static_cast<const uint8_t*>(mapped.pData) + size_t(y) * mapped.RowPitch;
        auto* target = pixels.data() + size_t(y) * description.Width * 4;
        for (uint32_t x = 0; x < description.Width; ++x) {
            target[x * 4] = source[x * 4 + 2];
            target[x * 4 + 1] = source[x * 4 + 1];
            target[x * 4 + 2] = source[x * 4];
            target[x * 4 + 3] = source[x * 4 + 3];
        }
    }
    context.Unmap(staging.Get(), 0);
    return pixels;
}

void gpuTests(const std::filesystem::path& output) {
    cybercanvas::ComPtr<ID3D11Device> device;
    cybercanvas::ComPtr<ID3D11DeviceContext> context;
    cybercanvas::require(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                           nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
    GpuHost host;
    const CdCreateContext create{sizeof(create), 1, pluginId(kKind), "gpu-test", "", &host.api.input.media.base, &host};
    Renderer renderer;
    renderer.bind(create);
    auto style = appearance("light");
    style.background = false;
    renderer.configure(style, true, false);
    Renderer legacy;
    legacy.bind(create);
    legacy.configure(style, true, false);
    legacy.gpuParticlesEnabled(false);
    cybercanvas::GpuSurface legacySurface;
    cybercanvas::GpuSurface surface;
    std::ofstream report(output / folder(kKind) / "gpu.csv");
    report << "layout,dpi,cpu_submit_mean_ms,main_frame_upload_bytes,particle_batches\n";
    for (const auto& variant : kVariants) {
        const std::string identity = std::string("com.cyberdesktop.particles.fountain-spectrum.") + variant.suffix;
        Model model(kKind, {.count = 4800, .radius = 2, .spectrumColumns = spectrumColumnsForId(identity)});
        for (int tick = 0; tick < 100; ++tick) {
            model.drive(profile());
            model.advance(.02);
        }
        renderer.configure(style, true, variant.rows == 2);
        legacy.configure(style, true, variant.rows == 2);

        for (const double dpi : {1., 1.5, 2.}) {
            const uint32_t w = uint32_t(80 * variant.columns * dpi), h = uint32_t(100 * variant.rows * dpi);
            const CdFrame frame{sizeof(frame), w, h, w * 4, 0, nullptr, dpi};
            const auto draw = [&](ID2D1RenderTarget* target, bool scope) {
                host.target = target;
                host.scope = scope;
                host.activeSurface = std::ref(surface);
                host.activeFrame = frame;
                const bool ok = renderer.render(kKind, model.frame(), frame, {});
                host.activeFrame.reset();
                host.activeSurface.reset();
                host.target.Reset();
                return ok;
            };
            check(surface.render(device.Get(), context.Get(), w, h, dpi, draw) != nullptr, "GPU-only initialization");
            host.copies = host.batches = 0;
            const auto start = std::chrono::steady_clock::now();
            for (int tick = 0; tick < 30; ++tick) {
                model.drive(profile());
                model.advance(.02);
                check(surface.render(device.Get(), context.Get(), w, h, dpi, draw) != nullptr,
                      "actual 4x1 GPU-only particle rendering");
            }
            const double mean =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 30;
            check(host.copies == 0 && host.batches == 30,
                  "all particle columns share one GPU batch without main-frame CPU uploads");
            check(renderer.gpuParticleStats().draws > 0 && renderer.gpuParticleStats().failures == 0,
                  "native particle shaders render the stretched positions without silent fallback");
            const auto measuredCopies = host.copies, measuredBatches = host.batches;
            const auto nativePixels = readGpuPixels(*device.Get(), *context.Get(), *surface.view());
            auto* oldView = legacySurface.render(device.Get(), context.Get(), w, h, dpi,
                                                 [&](ID2D1RenderTarget* target, bool scope) {
                                                     host.target = target;
                                                     host.scope = scope;
                                                     const bool ok = legacy.render(kKind, model.frame(), frame, {});
                                                     host.target.Reset();
                                                     return ok;
                                                 });
            check(oldView != nullptr, "reference GPU particle rendering");
            const auto oldPixels = readGpuPixels(*device.Get(), *context.Get(), *oldView);
            uint64_t error = 0, ink = 0, oldAlpha = 0, newAlpha = 0;
            for (size_t i = 0; i < nativePixels.size(); i += 4) {
                ink += nativePixels[i + 3] != 0 || oldPixels[i + 3] != 0;
                newAlpha += nativePixels[i + 3];
                oldAlpha += oldPixels[i + 3];
                for (size_t channel = 0; channel < 4; ++channel) {
                    error += uint64_t(std::abs(int(nativePixels[i + channel]) - int(oldPixels[i + channel])));
                }
            }
            check(double(error) / std::max(uint64_t(1), ink * 4) < 2 &&
                      std::abs(double(newAlpha) - double(oldAlpha)) / std::max(1., double(oldAlpha)) < .02,
                  "native and reference GPU paths preserve particle positions, circular shape and coverage");
            report << variant.suffix << ',' << dpi << ',' << mean << ',' << measuredCopies << ',' << measuredBatches
                   << '\n';
        }
    }
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        check(argc == 2, "pass the fixed Testing/particle-fountains output path");
        const std::filesystem::path output(argv[1]);
        std::filesystem::create_directories(output);
        signalTests();
        renderTests(output);
        gpuTests(output);
        std::cout << "PASS: ten transparent spectrum layouts, matching column spacing, interpolated FFT bands, "
                     "native GPU parity, real fountain physics, peak release, themes and six-pixel margins.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
