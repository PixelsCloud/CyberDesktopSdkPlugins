#include "plugins/music-particles/Renderer.h"

#include <CyberCanvas/Path.h>
#include <CyberCanvas/Sprites.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>

#include "plugins/music-particles/Model.h"
#include "plugins/music-particles/RotorGeometry.h"

namespace musicparticles {
namespace {
uint32_t opacity(uint32_t color, double value) {
    return (color & 0xFFFFFF00u) | uint32_t(std::lround((color & 255u) * std::clamp(value, 0., 1.)));
}
}  // namespace

cdsdk::WidgetAppearance particlePalette(Kind kind, const cdsdk::WidgetAppearance& source) {
    const auto matches = [&](const cdsdk::WidgetAppearance& preset) {
        return source.surface == preset.surface && source.foreground == preset.foreground &&
               source.secondary == preset.secondary && source.accent == preset.accent &&
               source.gradient == preset.gradient && source.gradientEnd == preset.gradientEnd &&
               source.gradientAngle == preset.gradientAngle;
    };
    auto result = source;
    if (matches(cdsdk::widgetThemePalette(false))) {
        result.foreground = 0x6FA7E9FF;
        result.secondary = 0x99BDE7FF;
        result.accent = 0x5D96EBFF;
    } else if (matches(cdsdk::widgetThemePalette(true))) {
        result.surface = result.gradientEnd = 0x29394DFF;
        result.foreground = 0xA3C6FFFF;
        result.secondary = 0x8DAED7FF;
        result.accent = 0x83B7F6FF;
    } else if (matches(cdsdk::widgetFullColorPalette(kind == Kind::Bounce
                                                         ? "com.cyberdesktop.music.particle-bounce.4x2"
                                                         : "com.cyberdesktop.music.particle-vortex.2x2"))) {
        if (kind == Kind::Bounce) {
            result.surface = 0xFFF4E8FF;
            result.gradientEnd = 0xF9E5D6FF;
            result.foreground = 0xDBAA84FF;
            result.secondary = 0xE0BD9AFF;
            result.accent = 0xDE9A6DFF;
        } else {
            result.surface = 0xE8F6F0FF;
            result.gradientEnd = 0xDBEAF9FF;
            result.foreground = 0x63B4B8FF;
            result.secondary = 0x8CC6CEFF;
            result.accent = 0x50A6BFFF;
        }
    }
    result.track = cdsdk::mixColor(result.surface, result.foreground, .08);
    return result;
}

struct Renderer::Impl {
    cdsdk::Canvas canvas;
    cybercanvas::PrimitiveSprites dots;
    cdsdk::WidgetAppearance appearance = particlePalette(Kind::Vortex, cdsdk::widgetThemePalette(false));
    std::array<uint32_t, 4> colors{};
    uint64_t revision = 0;
    cybercanvas::ComPtr<ID2D1Factory> rotorFactory;
    cybercanvas::ComPtr<ID2D1PathGeometry> rotorBlade;
    cybercanvas::ComPtr<ID2D1PathGeometry> rotorFold;
    cybercanvas::ComPtr<ID2D1PathGeometry> rotorCrease;
    void drawRotors(const Frame& frame, double unit, double ox, double oy);
};

void Renderer::Impl::drawRotors(const Frame& frame, double unit, double ox, double oy) {
    if (!rotorBlade || rotorFactory.Get() != canvas.factory.Get()) {
        cybercanvas::Path path(canvas.factory.Get());
        const auto at = [](cybercanvas::Point point) {
            return cybercanvas::Point{point.x * 100, point.y * 100};
        };
        path.moveTo(at(kRotorLeading[0]));
        path.cubicTo(at(kRotorLeading[1]), at(kRotorLeading[2]), at(kRotorLeading[3]));
        path.cubicTo(at(kRotorTrailing[2]), at(kRotorTrailing[1]), at(kRotorTrailing[0]));
        path.close().finish();
        rotorBlade = path.geometry(canvas.factory.Get());
        cybercanvas::Path fold(canvas.factory.Get());
        fold.moveTo(at(kRotorLeading[0]));
        fold.cubicTo(at(kRotorLeading[1]), at(kRotorLeading[2]), at(kRotorLeading[3]));
        fold.cubicTo({14, -10}, {12, -1}, {0, 0});
        fold.close().finish();
        rotorFold = fold.geometry(canvas.factory.Get());
        cybercanvas::Path crease(canvas.factory.Get());
        crease.moveTo({0, 0}, false).cubicTo({12, -1}, {14, -10}, at(kRotorLeading[3])).finish();
        rotorCrease = crease.geometry(canvas.factory.Get());
        rotorFactory = canvas.factory;
    }
    for (const auto& rotor : frame.rotors) {
        const double x = ox + rotor.x * unit, y = oy + rotor.y * unit;
        canvas.saved([&] {
            D2D1::Matrix3x2F original;
            canvas.target->GetTransform(&original);
            for (int blade = 0; blade < 4; ++blade) {
                const double angle = rotor.angle * 180 / std::numbers::pi + blade * 90;
                canvas.target->SetTransform(D2D1::Matrix3x2F::Scale(float(unit), float(unit)) *
                                            D2D1::Matrix3x2F::Rotation(float(angle)) *
                                            D2D1::Matrix3x2F::Translation(float(x), float(y)) * original);
                const auto color =
                    cdsdk::mixColor(appearance.secondary, appearance.foreground, .15 + .25 * (blade % 2));
                const D2D1_GRADIENT_STOP faceStops[]{{0, cdsdk::color(cdsdk::mixColor(color, 0xFFFFFFFF, .55))},
                                                     {.5f, cdsdk::color(color)},
                                                     {1, cdsdk::color(cdsdk::mixColor(color, appearance.accent, .6))}};
                const auto face = canvas.linearGradient({18, -10}, {1, 0}, faceStops);
                canvas.target->FillGeometry(rotorBlade.Get(), face.Get());
                const D2D1_GRADIENT_STOP foldStops[]{{0, cdsdk::color(cdsdk::mixColor(color, appearance.accent, .45))},
                                                     {.5f, cdsdk::color(cdsdk::mixColor(color, 0xFFFFFFFF, .38))},
                                                     {1, cdsdk::color(cdsdk::mixColor(color, 0xFFFFFFFF, .7))}};
                const auto fold = canvas.linearGradient({2, -8}, {10, -13}, foldStops);
                canvas.target->FillGeometry(rotorFold.Get(), fold.Get());
                canvas.ink(opacity(cdsdk::mixColor(color, 0xFFFFFFFF, .6), .65));
                canvas.target->DrawGeometry(rotorCrease.Get(), canvas.brush.Get(), .55f);
            }
        });
        canvas.oval(x, y, kRotorHubRadius * 100 * unit, kRotorHubRadius * 100 * unit,
                    cdsdk::mixColor(appearance.surface, appearance.secondary, .35));
        canvas.oval(x, y, (2.5 + .6 * rotor.pulse) * unit, (2.5 + .6 * rotor.pulse) * unit, appearance.foreground);
    }
}

Renderer::Renderer() : impl_(std::make_unique<Impl>()) {
    configure(impl_->appearance);
}

Renderer::~Renderer() = default;

void Renderer::bind(const CdCreateContext& context) {
    impl_->canvas.bindGpu(context, true);
}

void Renderer::configure(const cdsdk::WidgetAppearance& appearance, bool shaded) {
    auto& p = *impl_;
    p.appearance = appearance;
    p.colors.fill(appearance.accent);
    if (shaded) {
        p.colors[1] = cdsdk::mixColor(appearance.accent, 0xFFFFFFFF, .18);
        p.colors[2] = cdsdk::mixColor(appearance.accent, 0xFFFFFFFF, .35);
        p.colors[3] = cdsdk::mixColor(appearance.accent, 0xFFFFFFFF, .08);
    }
    for (auto& color : p.colors) {
        color = (color & 0xFFFFFF00u) | (appearance.accent & 255u);
    }
    ++p.revision;
}

bool Renderer::render(Kind kind, const Frame& particles, const CdFrame& frame, CdRect safe) {
    auto& p = *impl_;
    if (!p.canvas.valid(frame) || particles.count > particles.particles.size()) {
        return false;
    }
    if (safe.width <= 0 || safe.height <= 0) {
        safe = {6, 6, std::max(0., frame.width / frame.device_pixel_ratio - 12),
                std::max(0., frame.height / frame.device_pixel_ratio - 12)};
    }
    try {
        auto scope = p.canvas.frame(frame, safe);
        const double w = safe.width, h = safe.height;
        if (w >= 40 && h >= 40) {
            const double canonicalWidth = kind == Kind::Bounce ? 320 : 160;
            const double unit = std::min(w / (canonicalWidth - 12), h / 188);
            const double ox = (w - (canonicalWidth - 12) * unit) / 2 - 6 * unit;
            const double oy = (h - 188 * unit) / 2 - 6 * unit;
            auto style = p.appearance;
            style.radius *= unit;
            cdsdk::widgetBackground(p.canvas, style, {0, 0, w, h});
            const auto x = [ox, unit](double value) {
                return ox + value * unit;
            };
            const auto y = [oy, unit](double value) {
                return oy + value * unit;
            };
            p.canvas.clipped(CdRect{0, 0, w, h}, [&] {
                if (kind == Kind::Bounce && particles.count) {
                    p.canvas.line(x(22), y(178), x(298), y(178), opacity(style.secondary, .3), unit);
                    for (const auto& paddle : particles.paddles) {
                        p.canvas.box(x(paddle.x - 20.5), y(paddle.y - 2.2), 41 * unit, 4.4 * unit, 2.2 * unit,
                                     opacity(style.secondary, .65));
                        p.canvas.box(x(paddle.x - 18), y(paddle.y - 2), 36 * unit, 1.3 * unit, unit,
                                     opacity(style.foreground, .5));
                    }
                    p.drawRotors(particles, unit, ox, oy);
                } else if (kind == Kind::Vortex) {
                    const double pulse = std::clamp(double(particles.beatPulse), 0., 1.);
                    p.canvas.oval(x(80), y(100), 61.2 * unit, 61.2 * unit, opacity(style.secondary, .55), 1.6 * unit);
                    if (pulse > 0) {
                        const double radius = (14 + 24 * (1 - pulse)) * unit;
                        p.canvas.oval(x(80), y(100), radius, radius, opacity(style.foreground, .45 * pulse),
                                      1.2 * unit);
                    }
                    p.canvas.oval(x(80), y(100), (10 + 8 * pulse) * unit, (10 + 8 * pulse) * unit,
                                  opacity(style.accent, .16 + .15 * pulse));
                    p.canvas.oval(x(80), y(100), (6 + 2.5 * pulse) * unit, (6 + 2.5 * pulse) * unit, style.foreground);
                    for (const auto& impact : particles.impacts) {
                        if (impact.life > 0) {
                            const double radius = (1.5 + (1 - impact.life) * 3) * unit;
                            p.canvas.oval(x(impact.x), y(impact.y), radius, radius,
                                          opacity(style.foreground, .55 * impact.life), unit);
                        }
                    }
                }
                for (size_t i = 0; i < particles.count; ++i) {
                    const auto& particle = particles.particles[i];
                    if (std::hypot(particle.x - particle.previousX, particle.y - particle.previousY) > 1) {
                        const double travel =
                            std::hypot(particle.x - particle.previousX, particle.y - particle.previousY);
                        const double strength = kind == Kind::Vortex ? .15 + .15 * std::min(1., travel / 7) : .14;
                        p.canvas.line(x(particle.previousX), y(particle.previousY), x(particle.x), y(particle.y),
                                      opacity(style.accent, strength), particle.radius * .7 * unit);
                    }
                }
                p.dots.begin(p.canvas, (kind == Kind::Vortex ? 16 : 12) * unit, double(p.revision));
                for (size_t i = 0; i < particles.count; ++i) {
                    const auto& particle = particles.particles[i];
                    const auto color = p.colors[i % p.colors.size()];
                    const uint64_t hit = particle.impact > .65f ? 2 : (particle.impact > .12f ? 1 : 0);
                    const uint64_t key =
                        uint64_t(color) << 16 | uint64_t(std::lround(particle.radius * 100)) | hit << 56;
                    p.dots.add(p.canvas, key, {x(particle.x), y(particle.y)}, [&](cybercanvas::Canvas& layer) {
                        const double radius = particle.radius * unit;
                        if (hit) {
                            layer.oval(0, 0, radius + 1.2 * unit, radius + 1.2 * unit,
                                       opacity(style.foreground, hit == 2 ? .4 : .2));
                        }
                        const double alpha = double(color & 255u) / 255;
                        layer.oval(.5 * unit, unit, radius, radius, opacity(0x00000024, alpha));
                        layer.oval(0, 0, radius, radius, color);
                        if (hit) {
                            layer.oval(0, 0, radius - .3 * unit, radius - .3 * unit, opacity(style.foreground, .85),
                                       .8 * unit);
                        }
                        layer.oval(-radius * .26, -radius * .30, radius * .22, radius * .22,
                                   opacity(cdsdk::mixColor(color, 0xFFFFFFFF, .58), alpha));
                    });
                }
                p.dots.flush(p.canvas);
            });
        }
        scope.finish();
        return true;
    } catch (...) {
        return false;
    }
}

bool Renderer::save(const std::wstring& path, const CdFrame& frame) {
    return impl_->canvas.save(path, frame);
}
}  // namespace musicparticles
