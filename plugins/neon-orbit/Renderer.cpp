#include "plugins/neon-orbit/Renderer.h"

#include <CyberCanvas/Particles.h>
#include <d2d1effects.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

#include "plugins/neon-orbit/Model.h"

namespace neonorbit {
namespace {
constexpr double kTau = 2 * std::numbers::pi;
constexpr size_t kBarCount = 96;

double randomValue(uint32_t seed) {
    seed = (seed ^ 61) ^ (seed >> 16);
    seed *= 9;
    seed ^= seed >> 4;
    seed *= 0x27d4eb2d;
    seed ^= seed >> 15;
    return double(seed) / 4294967296.;
}

uint32_t alpha(uint32_t color, double value) {
    return (color & 0xFFFFFF00u) | uint32_t(std::clamp(value, 0., 1.) * 255);
}

float spectrum(const std::array<float, 63>& bands, double angle) {
    // Traverse each frequency once; use a short, eased return arc at the join
    // instead of mirroring the spectrum or abruptly wrapping high to low.
    const double phase = std::fmod((angle + 3.2) / kTau + 1, 1.);
    const double lastBand = double(bands.size() - 1);
    constexpr double joinBands = 8;
    const double position = phase * (lastBand + joinBands);
    if (position > lastBand) {
        const double fraction = (position - lastBand) / joinBands;
        const double blend = fraction * fraction * (3 - 2 * fraction);
        return float(bands.back() + (bands.front() - bands.back()) * blend);
    }
    const auto first = size_t(position), last = std::min(first + 1, bands.size() - 1);
    return float(bands[first] + (bands[last] - bands[first]) * (position - std::floor(position)));
}

double barLength(double level) {
    return 1.8 + 25 * level;
}

struct Segment {
    cybercanvas::Point a, b;
    float opacity = 1, width = .7f;
};
}  // namespace

struct Renderer::Impl {
    cdsdk::Canvas canvas;
    cybercanvas::Canvas scenePainter;
    cybercanvas::OffscreenSurface scene, illuminated, background;
    cybercanvas::ComPtr<ID2D1DeviceContext> device;
    cybercanvas::ComPtr<ID2D1Effect> blur, wideBlur, compensation;
    std::array<Segment, 640> lines{};
    size_t count = 0;
    std::vector<cybercanvas::ParticleView> stars;
    bool hardwareGlow = false;

    void geometry(const State& state, unsigned triangles);
    void paint(cybercanvas::Canvas& target, const State& state, const Appearance& appearance, double scale);
};

void Renderer::Impl::geometry(const State& state, unsigned triangles) {
    count = 0;
    const auto add = [&](cybercanvas::Point a, cybercanvas::Point b, double opacity, double width = .65) {
        if (count < lines.size()) {
            lines[count++] = {a, b, float(opacity), float(width)};
        }
    };
    const auto point = [](double angle, double radius) -> cybercanvas::Point {
        return {160 + std::cos(angle) * radius, 80 + std::sin(angle) * radius};
    };
    constexpr size_t samples = 160;
    const double base = 39 + .4 * state.bass + .3 * state.pulse;
    for (size_t i = 0; i < samples; ++i) {
        const double angle = double(i) * kTau / samples;
        add(point(angle, base), point(double(i + 1) * kTau / samples, base), .9, .7);
    }
    for (size_t i = 0; i < kBarCount; ++i) {
        const double angle = double(i) * kTau / kBarCount;
        const double level = spectrum(state.barBands, angle);
        const double start = base + 1.8;
        add(point(angle, start), point(angle, start + barLength(level)), .72 + .28 * level, 1.35 + .35 * level);
    }
    for (size_t i = 0; i < std::min(size_t(triangles), state.triangles.size()); ++i) {
        const auto& particle = state.triangles[i];
        if (particle.opacity <= 0) {
            continue;
        }
        std::array<cybercanvas::Point, 3> vertices{};
        for (size_t j = 0; j < 3; ++j) {
            const double angle = particle.angle + j * kTau / 3;
            vertices[j] = {particle.x + std::cos(angle) * particle.size,
                           particle.y + std::sin(angle) * particle.size * particle.tilt};
        }
        for (size_t j = 0; j < 3; ++j) {
            add(vertices[j], vertices[(j + 1) % 3], particle.opacity, .65);
        }
    }
}

void Renderer::Impl::paint(cybercanvas::Canvas& target, const State& state, const Appearance& appearance,
                           double scale) {
    target.scale(scale, scale);
    // CPU export uses the same crisp geometry with layered soft strokes.
    const int passes = hardwareGlow ? 1 : 3;
    for (int pass = passes - 1; pass >= 0; --pass) {
        for (size_t i = 0; i < count; ++i) {
            const auto& line = lines[i];
            const double width = line.width + pass * 1.5 * appearance.glow;
            const auto color = pass ? alpha(appearance.color, line.opacity * .09 * appearance.glow)
                                    : alpha(appearance.color, line.opacity);
            target.line(line.a.x, line.a.y, line.b.x, line.b.y, color, width);
            if (!pass && line.opacity > .65) {
                target.line(line.a.x, line.a.y, line.b.x, line.b.y, alpha(0xFFF0FFFF, line.opacity), .3);
            }
        }
    }
    stars.clear();
    if (appearance.stars) {
        for (uint32_t i = 0; i < 360; ++i) {
            const double phase = randomValue(i * 3 + 31) * kTau;
            const double x = 4 + randomValue(i * 7 + 21) * 312;
            const double y = 3 + randomValue(i * 11 + 17) * 136;
            const double sparkle =
                .2 + .3 * (.5 + .5 * std::sin(state.seconds * (.4 + i % 3) + phase)) + .35 * state.bands[i % 63];
            if (i % 90 == 0) {
                const double ray = 1.3 + .8 * sparkle;
                const auto light = alpha(0xE7E9FFFF, sparkle);
                target.line(x - ray, y, x + ray, y, light, .4);
                target.line(x, y - ray, x, y + ray, light, .4);
            }
            stars.push_back({.position = {x, y},
                             .lifetime = 1,
                             .size = .3 + randomValue(i + 71) * .6,
                             .color = alpha(i % 4 ? 0xC5CEFFFF : appearance.color, sparkle),
                             .id = i + 1});
        }
    }
    for (uint32_t i = 0; i < 192; ++i) {
        const bool tip = i < kBarCount;
        const double angle = (i % kBarCount) * kTau / kBarCount + (tip ? 0 : state.seconds * .025);
        const double level = spectrum(tip ? state.barBands : state.bands, angle);
        const double base = 39 + .4 * state.bass + .3 * state.pulse;
        const double radius = tip ? base + 1.8 + barLength(level) : base - 1.6;
        stars.push_back({.position = {160 + std::cos(angle) * radius, 80 + std::sin(angle) * radius},
                         .lifetime = 1,
                         .size = .35 + .2 * level,
                         .color = alpha(appearance.color, tip ? .55 + .35 * level : .3),
                         .id = i + 1000});
    }
    target.particles(stars);
}

Renderer::Renderer() : impl_(std::make_unique<Impl>()) {
    impl_->stars.reserve(3072);
}

Renderer::~Renderer() = default;

void Renderer::bind(const CdCreateContext& context) {
    impl_->canvas.bindGpu(context, true);
}

bool Renderer::render(const State& state, const Appearance& appearance, const CdFrame& frame, const CdRect& safe) {
    auto& p = *impl_;
    if (!p.canvas.valid(frame)) {
        return false;
    }
    try {
        const double width = frame.width / frame.device_pixel_ratio, height = frame.height / frame.device_pixel_ratio;
        const double ratio = frame.device_pixel_ratio;
        const double left = std::ceil(std::max(6., safe.x) * ratio) / ratio;
        const double top = std::ceil(std::max(6., safe.y) * ratio) / ratio;
        const double right =
            std::floor((safe.width > 0 ? std::min(width - 6, safe.x + safe.width) : width - 6) * ratio) / ratio;
        const double bottom =
            std::floor((safe.height > 0 ? std::min(height - 6, safe.y + safe.height) : height - 6) * ratio) / ratio;
        if (right <= left || bottom <= top) {
            return false;
        }
        const double panelWidth = right - left, panelHeight = bottom - top;
        auto scope = p.canvas.frame(frame, {left, top, panelWidth, panelHeight});
        const double unit = std::min(panelWidth / 320, panelHeight / 200);
        if (appearance.background) {
            p.canvas.gradientBox({0, 0, panelWidth, panelHeight}, 9 * unit,
                                 appearance.lightPanel ? 0xEFF4FCFF : 0x03040CFF,
                                 appearance.lightPanel ? 0xCBD9EDFF : 0x070D21FF);
        }
        p.canvas.translate((panelWidth - 320 * unit) / 2, (panelHeight - 200 * unit) / 2);
        p.canvas.scale(unit, unit);
        p.canvas.clipped({0, 0, 320, 200}, [&] {
            p.geometry(state, std::clamp(appearance.triangles, 8u, 64u));
            cybercanvas::ComPtr<ID2D1DeviceContext> current;
            p.canvas.target.As(&current);
            if (current.Get() != p.device.Get()) {
                p.blur.Reset();
                p.wideBlur.Reset();
                p.compensation.Reset();
                p.device = current;
                if (current) {
                    cybercanvas::require(current->CreateEffect(CLSID_D2D1GaussianBlur, &p.blur));
                    cybercanvas::require(current->CreateEffect(CLSID_D2D1GaussianBlur, &p.wideBlur));
                    cybercanvas::require(current->CreateEffect(CLSID_D2D1DpiCompensation, &p.compensation));
                }
            }
            p.hardwareGlow = p.blur != nullptr;
            const double dpi = std::clamp(frame.device_pixel_ratio * unit, .5, 4.);
            const cybercanvas::SurfaceSize size{uint32_t(std::ceil(320 * dpi)), uint32_t(std::ceil(200 * dpi)), dpi};
            if (appearance.stars) {
                if (!p.background.matches(p.canvas.target.Get(), size)) {
                    p.canvas.renderLayer(p.background, size, [&](cybercanvas::Canvas& child) {
                        p.stars.clear();
                        for (uint32_t i = 0; i < 2400; ++i) {
                            const double x = 3 + randomValue(i * 5 + 301) * 314;
                            const double center = 55 + 38 * std::sin(x * .018);
                            const double scatter = randomValue(i * 7 + 107) - .5;
                            const double y = center + scatter * 48;
                            const double strength = .14 * (1 - std::abs(scatter) * 2);
                            p.stars.push_back({.position = {x, y},
                                               .lifetime = 1,
                                               .size = .3 + .6 * randomValue(i + 9),
                                               .color = alpha(i % 3 ? 0x6B8CFFFF : 0xC189F7FF, strength),
                                               .id = i + 1});
                        }
                        child.particles(p.stars);
                    });
                }
                p.canvas.target->DrawBitmap(p.background.bitmap(), D2D1::RectF(0, 0, 320, 200));
            }
            p.scene.render(
                p.canvas.target.Get(), size,
                [&](ID2D1BitmapRenderTarget* target) {
                    const cybercanvas::FrameBuffer buffer{size.width, size.height, size.width * 4, 0, nullptr, dpi};
                    p.scenePainter.resourceAccount(p.canvas.resourceAccount());
                    p.scenePainter.targetForFrame(target, buffer, true);
                    auto drawing = p.scenePainter.frame(buffer, {0, 0, 320, 200});
                    p.paint(p.scenePainter, state, appearance, 1);
                    drawing.finish();
                },
                p.canvas.resourceAccount());
            ID2D1Bitmap* luminous = p.scene.bitmap();
            if (p.blur && appearance.glow > 0) {
                float xDpi = 96, yDpi = 96;
                p.scene.bitmap()->GetDpi(&xDpi, &yDpi);
                p.compensation->SetInput(0, p.scene.bitmap());
                cybercanvas::require(
                    p.compensation->SetValue(D2D1_DPICOMPENSATION_PROP_INPUT_DPI, D2D1::Vector2F(xDpi, yDpi)));
                p.blur->SetInputEffect(0, p.compensation.Get());
                p.wideBlur->SetInputEffect(0, p.compensation.Get());
                cybercanvas::require(
                    p.blur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, float(1.2 * appearance.glow)));
                cybercanvas::require(
                    p.wideBlur->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, float(3.8 * appearance.glow)));
                p.illuminated.render(
                    p.canvas.target.Get(), size,
                    [&](ID2D1BitmapRenderTarget* target) {
                        cybercanvas::ComPtr<ID2D1DeviceContext> composition;
                        cybercanvas::require(target->QueryInterface(IID_PPV_ARGS(&composition)));
                        composition->DrawImage(p.wideBlur.Get(), D2D1::Point2F(0, 0));
                        composition->DrawImage(p.blur.Get(), D2D1::Point2F(0, 0));
                        target->DrawBitmap(p.scene.bitmap(), D2D1::RectF(0, 0, 320, 200), 1,
                                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, D2D1::RectF(0, 0, 320, 200));
                    },
                    p.canvas.resourceAccount());
                luminous = p.illuminated.bitmap();
            } else {
                p.illuminated.reset();
            }
            p.canvas.target->DrawBitmap(luminous, D2D1::RectF(0, 0, 320, 200), 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                        D2D1::RectF(0, 0, 320, 200));
            if (appearance.water) {
                for (int row = 0; row < 62; ++row) {
                    const double fade = std::pow(1 - row / 64., .45);
                    const double ripple =
                        (std::sin(row * .7 - state.seconds * 3.2) + .4 * std::sin(row * 2.1 + state.seconds * 4.7)) *
                        (2 + row * .15 + state.bass * 3);
                    const float source = float(128 - row * 1.7);
                    const double stretch = 1 + row * .013;
                    const auto destination = D2D1::RectF(float(160 - 160 * stretch + ripple), float(132 + row),
                                                         float(160 + 160 * stretch + ripple), float(133 + row));
                    const auto sourceRect = D2D1::RectF(0, source - 1.7f, 320, source);
                    const float strength =
                        float(std::clamp(fade * (.8 + .5 * std::sin(row * 1.8 - state.seconds * 5)), 0., 1.));
                    p.canvas.target->DrawBitmap(luminous, destination, strength, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                                                sourceRect);
                }
            }
        });
        scope.finish();
        return true;
    } catch (...) {
        release();
        return false;
    }
}

bool Renderer::save(const std::wstring& path, const CdFrame& frame) {
    return impl_->canvas.save(path, frame);
}

void Renderer::release() {
    impl_->blur.Reset();
    impl_->wideBlur.Reset();
    impl_->compensation.Reset();
    impl_->device.Reset();
    impl_->scenePainter.trimCaches();
    impl_->scene.reset();
    impl_->illuminated.reset();
    impl_->background.reset();
    impl_->hardwareGlow = false;
}

bool Renderer::gpuGlow() const {
    return impl_->hardwareGlow;
}
}  // namespace neonorbit
