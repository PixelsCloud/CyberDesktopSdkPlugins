#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

#include "plugins/mechanical-desk/Brick.h"

namespace mechanicaldesk {
namespace {
cybercanvas::Path glyphPath(Canvas& canvas, int digit) {
    auto path = canvas.path(cybercanvas::FillRule::Alternate);
    for (const auto& contour : brickclock::glyph(digit)) {
        path.moveTo(contour[0]);
        for (size_t i = 1; i < contour.size(); ++i) {
            path.lineTo(contour[i]);
        }
        path.close();
    }
    return path;
}

void glyph(Canvas& canvas, cybercanvas::Path& path, double reveal) {
    canvas.clipped({-3, -3, 70, 110 * reveal}, [&] {
        canvas.stroke(path, 0xc9ccbdff, {.width = 2.1});
        canvas.fill(path, 0x04080bff);
        canvas.masked(path, [&] {
            canvas.saved([&] {
                canvas.translate(1.8, 2.0);
                canvas.fill(path, 0x909c9bff);
            });
        });
    });
}

void breakGlyph(Canvas& canvas, int digit, double progress) {
    auto path = glyphPath(canvas, digit);
    if (progress <= 0) {
        glyph(canvas, path, 1);
        return;
    }

    struct Fragment {
        std::array<Point, 6> edge;
        Point movement;
        double rotation;
    };

    constexpr std::array fragments{
        Fragment{{{{-3, -3}, {67, -3}, {67, 25}, {37, 42}, {-3, 35}, {-3, -3}}}, {-16, 12}, -15},
        Fragment{{{{-3, 35}, {37, 42}, {67, 25}, {67, 62}, {30, 72}, {-3, 84}}}, {18, 23}, 16},
        Fragment{{{{-3, 84}, {30, 72}, {67, 62}, {67, 106}, {-3, 106}, {-3, 84}}}, {-8, 43}, -8},
    };
    canvas.withOpacity(1 - progress * progress, [&] {
        for (const auto& fragment : fragments) {
            canvas.saved([&] {
                canvas.translate(fragment.movement.x * progress, fragment.movement.y * progress);
                canvas.rotate(fragment.rotation * progress, {30, 50});
                auto edge = canvas.path();
                edge.moveTo(fragment.edge.front());
                for (size_t i = 1; i < fragment.edge.size(); ++i) {
                    edge.lineTo(fragment.edge[i]);
                }
                edge.close();
                canvas.masked(edge, [&] {
                    glyph(canvas, path, 1);
                });
            });
        }
    });
}

void chip(Canvas& canvas, const brickclock::Chip& fragment, Point point, double angle, double scale, double fade) {
    canvas.saved([&] {
        canvas.translate(point.x, point.y);
        canvas.rotate(angle * 180 / std::numbers::pi);
        canvas.scale(scale, scale);
        auto shape = canvas.path();
        shape.moveTo(fragment.vertices.front());
        for (size_t i = 1; i < fragment.vertices.size(); ++i) {
            shape.lineTo(fragment.vertices[i]);
        }
        shape.close();
        canvas.fill(shape, 0xc4c9c200 | uint32_t(fade * 255));
        canvas.stroke(shape, 0x48505200 | uint32_t(fade * 230), {.width = 1.5});
    });
}
}  // namespace

bool drawMechanicalBrick(Skin& skin, const brickclock::Model& model, const BrickDate& date, const CdFrame& frame,
                         CdRect safe) {
    return skin.render(frame, safe, [&](Canvas& canvas) {
        if (!skin.ready()) {
            return;
        }
        const auto content = safe.width > 0 && safe.height > 0 ? safe
                                                               : CdRect{0, 0, frame.width / frame.device_pixel_ratio,
                                                                        frame.height / frame.device_pixel_ratio};
        const double extra = skin.view(content).extension;
        const auto r = skin.absolute({175, 101, std::min(930., 812 + extra * .38), 183});
        const double divider = r.x + r.width + 14;
        const double dateX = divider + 18;
        const double dateWidth = skin.absolute({1222, 0, 0, 0}).x + extra - dateX;
        canvas.line(divider, r.y + 25, divider, r.y + 158, 0xac895bff, 3.2);
        skin.label(canvas, date.year, {dateX, r.y + 18, dateWidth, 52}, 49, kBrass, true);
        skin.label(canvas, date.monthDay, {dateX, r.y + 71, dateWidth, 92}, 91, kIvory, true);

        const double s = std::min(r.width / 730, r.height / 146);
        const double x = r.x + (r.width - 730 * s) / 2 - 154 * s;
        const double y = r.y + (r.height - 146 * s) / 2 - 46 * s;
        const auto screen = skin.absolute({154, 92, 0, 213});
        const Rect timeWindow{screen.x, screen.y, divider - screen.x - 7, screen.height};
        canvas.clipped(timeWindow, [&] {
            canvas.saved([&] {
                canvas.translate(x, y);
                canvas.scale(s, s);
                for (size_t i = 0; i < model.digits().size(); ++i) {
                    const auto origin = brickclock::digitOrigin(i);
                    const auto& carving = model.carvings()[i];
                    const double reveal = std::clamp((carving.elapsed - .16) / .24, 0., 1.);
                    canvas.saved([&] {
                        canvas.translate(origin.x, origin.y);
                        canvas.scale(brickclock::kGlyphScale, brickclock::kGlyphScale);
                        if (carving.elapsed < .24) {
                            breakGlyph(canvas, carving.previous, carving.elapsed / .24);
                        }
                        if (reveal > 0) {
                            auto path = glyphPath(canvas, model.digits()[i]);
                            glyph(canvas, path, reveal);
                        }
                    });
                }
                for (double a : {154 + 152 * brickclock::kGlyphScale, 154 + 332 * brickclock::kGlyphScale}) {
                    canvas.oval(a, 90, 4, 4, 0xb9c0b5ff);
                    canvas.oval(a, 137, 4, 4, 0xb9c0b5ff);
                }
            });
        });
        const auto tray = skin.absolute({158, 327, 1087 + extra, 47});
        constexpr double glyphBottom = 46 + 100 * brickclock::kGlyphScale;
        const double glyphBottomY = y + glyphBottom * s;
        for (const auto& fragment : model.chips()) {
            const auto state = model.state(fragment);
            const double chipY = state.position.y * 100;
            const double displayY = chipY <= glyphBottom
                                        ? y + chipY * s
                                        : std::lerp(glyphBottomY, tray.y + tray.height - 4,
                                                    (chipY - glyphBottom) / (brickclock::kFloor - glyphBottom));
            const double fade = std::clamp((brickclock::kChipLifetime - model.chipAge(fragment)) / .6, 0., 1.);
            const Point point{x + state.position.x * 100 * s, displayY};
            if (displayY < tray.y) {
                canvas.clipped(timeWindow, [&] {
                    chip(canvas, fragment, point, state.angle, s, fade);
                });
            } else {
                canvas.clipped(tray, [&] {
                    chip(canvas, fragment, point, state.angle, s, fade);
                });
            }
        }
    });
}
}  // namespace mechanicaldesk
