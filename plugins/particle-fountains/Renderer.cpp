#include "plugins/particle-fountains/Renderer.h"

#include <CyberCanvas/Particles.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "plugins/particle-fountains/Choreography.h"
#include "plugins/particle-fountains/GpuParticles.h"
#include "plugins/particle-fountains/Model.h"

namespace fountains {
namespace {
uint32_t opacity(uint32_t color, double value) {
    return (color & 0xFFFFFF00u) | uint32_t(std::lround((color & 255u) * std::clamp(value, 0., 1.)));
}
}  // namespace

cdsdk::WidgetAppearance fountainPalette(Kind kind, const cdsdk::WidgetAppearance& source) {
    auto result = source;
    const auto matches = [&](const cdsdk::WidgetAppearance& preset) {
        return source.surface == preset.surface && source.foreground == preset.foreground &&
               source.secondary == preset.secondary && source.accent == preset.accent &&
               source.gradientEnd == preset.gradientEnd && source.gradient == preset.gradient &&
               source.gradientAngle == preset.gradientAngle;
    };
    if (matches(cdsdk::widgetThemePalette(false))) {
        result.accent = kind == Kind::Spectrum ? 0x285C90FF : 0x6FA7E9FF;
        result.foreground = 0x8EB9EFFF;
        result.secondary = 0x7E9EBDFF;
        if (kind == Kind::Spectrum) {
            result.foreground = 0x417FBAFF;
            result.secondary = 0x2864F0FF;
        }
    } else if (matches(cdsdk::widgetThemePalette(true))) {
        result.accent = 0x9DC9FFFF;
        result.foreground = 0xBDDDFFFF;
        result.secondary = 0x7E9DBEFF;
    } else if (matches(cdsdk::widgetFullColorPalette(pluginId(kind)))) {
        result.accent = 0x70C2CBFF;
        result.foreground = 0xA6DADFFF;
        result.secondary = 0x77A8B8FF;
        if (kind == Kind::Spectrum) {
            result.accent = 0x218C9BFF;
            result.foreground = 0x54B4C1FF;
            result.secondary = 0x337DCEFF;
        }
    }
    return result;
}

struct Renderer::Impl {
    cdsdk::Canvas canvas;
    GpuParticles gpu;
    bool gpuEnabled = true, gpuPacking = false;
    uint64_t paletteRevision = 0;
    bool measure = false;
    uint64_t legacyPackingNs = 0, legacyDrawingNs = 0, legacyDraws = 0;
    cdsdk::WidgetAppearance appearance;
    std::array<uint32_t, 4> colors{};
    std::array<std::array<uint32_t, 256>, 32> lightColors{};
    std::vector<cybercanvas::ParticleView> dots;
    bool tonal = true;
    bool coloredLights = true;
    bool wholeLights = false;
    bool nozzleCacheReady = false;
    Kind nozzleKind = Kind::Column;
    std::array<double, kMaximumNozzles> nozzles{};
    size_t physicalNozzles = 0;
};

Renderer::Renderer() : impl_(std::make_unique<Impl>()) {
    std::array<char, 8> option{};
    size_t size = 0;
    if (getenv_s(&size, option.data(), option.size(), "CYBERDESKTOP_GPU_PARTICLES") == 0 && size == 2 &&
        option[0] == '0') {
        impl_->gpuEnabled = false;
    }
    configure(cdsdk::widgetThemePalette(false), true);
}

Renderer::~Renderer() = default;

void Renderer::bind(const CdCreateContext& context) {
    impl_->canvas.bindGpu(context, true);
    impl_->gpu.bind(context, impl_->canvas.resourceAccount());
}

void Renderer::configure(const cdsdk::WidgetAppearance& appearance, bool tonal, bool coloredLights, bool wholeLights) {
    auto& p = *impl_;
    ++p.paletteRevision;
    p.appearance = appearance;
    p.tonal = tonal;
    p.coloredLights = coloredLights;
    p.wholeLights = wholeLights;
    for (size_t i = 0; i < p.colors.size(); ++i) {
        p.colors[i] = cdsdk::mixColor(appearance.accent, appearance.foreground, tonal ? double(i) * .25 : 0);
        p.colors[i] = (p.colors[i] & 0xFFFFFF00u) | (appearance.accent & 255u);
    }
    constexpr std::array<uint32_t, 8> stops{0x4DA6FFFF, 0x7764FFFF, 0xCE5EFFFF, 0xFF6FA3FF,
                                            0xFFA74DFF, 0xFFE070FF, 0x62D8B0FF, 0x54CFE3FF};
    const bool light =
        ((appearance.surface >> 24) & 255) + ((appearance.surface >> 16) & 255) + ((appearance.surface >> 8) & 255) >
        550;
    for (size_t hue = 0; hue < 256; ++hue) {
        const double position = double(hue) * stops.size() / 256;
        const auto first = size_t(position);
        auto base = cdsdk::mixColor(stops[first], stops[(first + 1) % stops.size()], position - first);
        if (light) {
            base = cdsdk::mixColor(base, 0x30445AFF, .18);
        }
        for (size_t level = 0; level < p.lightColors.size(); ++level) {
            p.lightColors[level][hue] = cdsdk::mixColor(base, 0xFFFFFFFF, .35 * double(level) / 31);
        }
    }
}

bool Renderer::render(Kind kind, const Frame& particles, const CdFrame& frame, const CdRect& safe,
                      uint64_t monotonicNs) {
    const FrameView view{static_cast<const FrameHeader&>(particles), particles.particles};
    return render(kind, view, frame, safe, monotonicNs);
}

bool Renderer::render(Kind kind, const FrameView& particles, const CdFrame& frame, const CdRect& safe,
                      uint64_t monotonicNs) {
    return renderFrame(kind, particles, frame, safe, monotonicNs, impl_->gpuEnabled);
}

bool Renderer::renderFrame(Kind kind, const FrameView& particles, const CdFrame& frame, const CdRect& safe,
                           uint64_t monotonicNs, bool allowGpu) {
    auto& p = *impl_;
    if (!p.canvas.valid(frame) || particles.count > kMaximumParticles || particles.count > particles.particles.size()) {
        return false;
    }
    try {
        const double width = frame.width / frame.device_pixel_ratio, height = frame.height / frame.device_pixel_ratio;
        const double left = std::max(6., std::isfinite(safe.x) ? safe.x : 6.);
        const double top = std::max(6., std::isfinite(safe.y) ? safe.y : 6.);
        const double right =
            safe.width > 0 && std::isfinite(safe.width) ? std::min(width - 6, safe.x + safe.width) : width - 6;
        const double bottom =
            safe.height > 0 && std::isfinite(safe.height) ? std::min(height - 6, safe.y + safe.height) : height - 6;
        const CdRect area{left, top, std::max(0., right - left), std::max(0., bottom - top)};
        auto scope = p.canvas.frame(frame, area);
        cybercanvas::ComPtr<ID2D1DeviceContext> target;
        const bool gpu = allowGpu && particles.count && p.gpu.available() && SUCCEEDED(p.canvas.target.As(&target));
        GpuParticleParameters parameters;
        if (area.width >= 20 && area.height >= 20) {
            const bool spectrum = kind == Kind::Spectrum;
            const auto nozzleTotal =
                spectrum ? std::clamp(particles.columnCount, 63u, kMaximumNozzles) : uint32_t(nozzleCount(kind));
            const double contentWidth = (spectrum && particles.count ? particles.width : sceneWidth(kind)) - 12;
            const double unit = std::min(area.width / contentWidth, area.height / 188);
            const double inset = 1 + 5.5 * unit;
            const double columnSpan = 600. * double(nozzleTotal - 1) / 62 + 2.2;
            const double xUnit = spectrum ? std::max(1., area.width - 2 * inset) / columnSpan : unit;
            const double yUnit = spectrum ? area.height / 188 : unit;
            const double ox = spectrum ? inset - 18.9 * xUnit : (area.width - contentWidth * unit) / 2 - 6 * unit;
            const double oy = spectrum ? -6 * yUnit : (area.height - 188 * unit) / 2 - 6 * unit;
            cdsdk::widgetBackground(p.canvas, p.appearance, {0, 0, area.width, area.height});
            p.canvas.clipped(CdRect{0, 0, area.width, area.height}, [&] {
                // Keep the nozzle gaps and individual rail segments crisp at every DPI.
                if (!p.nozzleCacheReady || p.nozzleKind != kind || (spectrum && p.physicalNozzles != nozzleTotal)) {
                    size_t count = nozzleTotal;
                    for (size_t i = 0; i < count; ++i) {
                        p.nozzles[i] = nozzleSource(kind, i);
                    }
                    std::sort(p.nozzles.begin(), p.nozzles.begin() + count);
                    p.physicalNozzles =
                        size_t(std::unique(p.nozzles.begin(), p.nozzles.begin() + count) - p.nozzles.begin());
                    p.nozzleKind = kind;
                    p.nozzleCacheReady = true;
                }
                const auto count = p.physicalNozzles;
                const auto& nozzles = p.nozzles;
                double first = 9;
                for (size_t i = 0; kind != Kind::Spectrum && i <= count; ++i) {
                    const double last = i == count ? sceneWidth(kind) - 9 : nozzles[i] - 2;
                    p.canvas.box(ox + first * unit, oy + 188 * unit, (last - first) * unit, 2 * unit, unit,
                                 opacity(p.appearance.secondary, .8));
                    if (i < count) {
                        first = nozzles[i] + 2;
                    }
                }
                if (kind == Kind::Spectrum) {
                    for (size_t i = 0; i < count; ++i) {
                        const double peak = std::clamp(particles.columnPeaks[i], 0.f, 1.f);
                        p.canvas.box(ox + nozzles[i] * xUnit - 3 * unit,
                                     oy + (173 - kSpectrumMaximumRise * peak) * yUnit, 6 * unit,
                                     std::max(1., 1.5 * unit), .5 * unit, p.appearance.secondary);
                    }
                }
                if (gpu) {
                    const double elapsed = monotonicNs >= particles.sampleMonotonicNs
                                               ? double(monotonicNs - particles.sampleMonotonicNs) / 1e9
                                               : 0;
                    parameters.output[0] = float(frame.width);
                    parameters.output[1] = float(frame.height);
                    parameters.origin[0] = float(left + ox);
                    parameters.origin[1] = float(top + oy);
                    parameters.clipMinimum[0] = float(left * frame.device_pixel_ratio);
                    parameters.clipMinimum[1] = float(top * frame.device_pixel_ratio);
                    parameters.clipMaximum[0] = float(right * frame.device_pixel_ratio);
                    parameters.clipMaximum[1] = float(bottom * frame.device_pixel_ratio);
                    parameters.unit = float(unit);
                    parameters.positionStretch[0] = float(xUnit / unit);
                    parameters.positionStretch[1] = float(yUnit / unit);
                    parameters.dpi = float(frame.device_pixel_ratio);
                    parameters.interpolation =
                        monotonicNs && particles.sampleMonotonicNs
                            ? float(std::clamp(particles.interpolation + elapsed * particles.motionSpeed * kPhysicsHz,
                                               0., 1.))
                            : 1;
                    parameters.count = particles.count;
                    parameters.phase = uint32_t(std::clamp(particles.lightPhase, 0.f, 1.f) * 256);
                    parameters.nozzles = nozzleTotal;
                    parameters.inverseNozzles = 1.f / float(parameters.nozzles);
                    parameters.mainStart = parameters.nozzles - uint32_t(mainNozzleCount(kind));
                    parameters.flags = (p.coloredLights ? 1u : 0u) | (p.tonal ? 2u : 0u) | (p.wholeLights ? 4u : 0u);
                    parameters.colors = p.colors;
                    parameters.highlight = cdsdk::mixColor(p.appearance.foreground, 0xFFFFFFFF, .55);
                    return;
                }
                p.gpuPacking = false;
                const auto packStarted =
                    p.measure ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                if (p.dots.capacity() < particles.count) {
                    p.dots.reserve(particles.count);
                }
                p.dots.clear();
                const auto highlight = cdsdk::mixColor(p.appearance.foreground, 0xFFFFFFFF, .55);
                const uint32_t phase = uint32_t(std::clamp(particles.lightPhase, 0.f, 1.f) * 256);
                const auto mainStart = nozzleTotal - mainNozzleCount(kind);
                const double elapsed = monotonicNs >= particles.sampleMonotonicNs
                                           ? double(monotonicNs - particles.sampleMonotonicNs) / 1e9
                                           : 0;
                const double interpolation =
                    monotonicNs && particles.sampleMonotonicNs
                        ? std::clamp(particles.interpolation + elapsed * particles.motionSpeed * kPhysicsHz, 0., 1.)
                        : 1;
                for (size_t i = 0; i < particles.count; ++i) {
                    const auto& drop = particles.particles[i];
                    if (drop.opacity <= 0) {
                        continue;
                    }
                    const double intensity = std::clamp(.2 * drop.spectrum + .8 * drop.accent, 0., 1.);
                    const uint32_t streamHue =
                        p.wholeLights ? 0
                                      : uint32_t(std::min(i % nozzleTotal, mainStart)) * 256 / uint32_t(nozzleTotal) +
                                            uint32_t(i / nozzleTotal) % 8;
                    const auto hue = (phase + streamHue) & 255;
                    const auto tint = p.coloredLights ? p.lightColors[size_t(intensity * 31)][hue]
                                                      : cdsdk::mixColor(p.colors[i % p.colors.size()], highlight,
                                                                        p.tonal ? intensity : 0);
                    const double x = drop.x - (1 - interpolation) * drop.deltaX256 / 256;
                    const double y = drop.y - (1 - interpolation) * drop.deltaY256 / 256;
                    p.dots.push_back({.position = {ox + x * xUnit, oy + y * yUnit},
                                      .velocity = {},
                                      .age = 0,
                                      .lifetime = 1,
                                      .size = 2 * drop.radius * unit * (1 + .08 * drop.spectrum + .8 * drop.accent),
                                      .color = opacity(tint, drop.opacity * std::min(1., .68 + .05 * drop.spectrum +
                                                                                             .3 * drop.accent)),
                                      .id = uint64_t(i + 1)});
                }
                const auto packed =
                    p.measure ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                p.canvas.particles(p.dots);
                if (p.measure) {
                    p.legacyPackingNs +=
                        uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(packed - packStarted).count());
                    p.legacyDrawingNs += uint64_t(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - packed)
                            .count());
                    ++p.legacyDraws;
                }
            });
        }
        scope.finish();
        if (gpu && area.width >= 20 && area.height >= 20) {
            if (!p.gpu.draw(particles, parameters, p.lightColors, p.paletteRevision)) {
                return renderFrame(kind, particles, frame, safe, monotonicNs, false);
            }
            if (!p.gpuPacking) {
                std::vector<cybercanvas::ParticleView>().swap(p.dots);
                p.canvas.releaseParticleResources();
                p.gpuPacking = true;
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool Renderer::save(const std::wstring& path, const CdFrame& frame) {
    return impl_->canvas.save(path, frame);
}

void Renderer::gpuParticlesEnabled(bool enabled) {
    impl_->gpuEnabled = enabled;
    if (!enabled) {
        impl_->gpu.reset();
    }
}

void Renderer::releaseGpuParticles() {
    impl_->gpu.reset();
}

void Renderer::measureGpuParticles(bool enabled) {
    impl_->measure = enabled;
    impl_->gpu.measure(enabled);
}

GpuParticleStats Renderer::gpuParticleStats() const {
    auto result = impl_->gpu.stats();
    result.legacyPackingNs = impl_->legacyPackingNs;
    result.legacyDrawingNs = impl_->legacyDrawingNs;
    result.legacyDraws = impl_->legacyDraws;
    result.cpuParticleBytes =
        impl_->dots.capacity() * sizeof(cybercanvas::ParticleView) + impl_->canvas.stats().particleScratchBytes;
    return result;
}
}  // namespace fountains
