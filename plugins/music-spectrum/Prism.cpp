#include "plugins/music-spectrum/Prism.h"

#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include "plugins/common/CircularSpectrum.h"
#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
using cybercanvas::Point;
constexpr double tau = 2 * std::numbers::pi;
constexpr size_t bands = 63;
constexpr double kDiscRadius = 54;
using Matrix = D2D1::Matrix3x2F;

uint32_t alpha(uint32_t c, double value) {
    return (c & 0xffffff00u) | uint32_t((c & 255) * std::clamp(value, 0., 1.));
}

template <size_t Count = bands>
const auto& spokes() {
    static const auto points = [] {
        std::array<Point, Count> result{};
        for (size_t i = 0; i < Count; ++i) {
            const double angle = -2.35 + tau * i / Count;
            result[i] = {std::cos(angle), std::sin(angle)};
        }
        return result;
    }();
    return points;
}

void glow(cdsdk::Canvas& c, Point center, double rx, double ry, uint32_t tint, bool rim) {
    const D2D1_GRADIENT_STOP stops[] = {{0, cdsdk::color(alpha(tint, rim ? .045 : .40))},
                                        {.69f, cdsdk::color(alpha(tint, rim ? .14 : .086))},
                                        {.84f, cdsdk::color(alpha(tint, rim ? .48 : .022))},
                                        {1, cdsdk::color(alpha(tint, 0))}};
    const auto brush = c.radialGradient(center, {rx, ry}, stops);
    c.target->FillEllipse({D2D1::Point2F(float(center.x), float(center.y)), float(rx), float(ry)}, brush.Get());
}

void reticle(cdsdk::Canvas& c, double x, double y, uint32_t color, double r) {
    c.line(x - r, y, x + r, y, color, .62);
    c.line(x, y - r, x, y + r, color, .62);
}

// Geometry is expressed in camera space. The lens, the dial and the emitter
// occupy distinct depths. Paint text and soft gradients in the local tangent
// plane; project the silhouette, transparent walls and hoop vertices individually.
struct Vec3 {
    double x, y, z;
};

Point project(Vec3 p) {
    const double zoom = 335 / (335 - p.z);
    return {160 + zoom * p.x, 101 + zoom * p.y};
}

struct Disc {
    Vec3 origin, right, down, normal;

    Vec3 point(double x, double y, double depth) const {
        return {origin.x + x * right.x + y * down.x + depth * normal.x,
                origin.y + x * right.y + y * down.y + depth * normal.y,
                origin.z + x * right.z + y * down.z + depth * normal.z};
    }

    Matrix tangent(double depth) const {
        const Vec3 mid = point(0, 0, depth);
        const auto center = project(mid);
        const double scale = 335 / (335 - mid.z);
        const auto derivative = [&](Vec3 axis) {
            return Point{scale * (axis.x + mid.x * axis.z / (335 - mid.z)),
                         scale * (axis.y + mid.y * axis.z / (335 - mid.z))};
        };
        const auto u = derivative(right), v = derivative(down);
        return {float(u.x), float(u.y), float(v.x), float(v.y), float(center.x), float(center.y)};
    }
};

template <class Paint>
void onPlane(cdsdk::Canvas& c, const Disc& d, double depth, Paint paint) {
    c.saved([&] {
        Matrix parent;
        c.target->GetTransform(&parent);
        c.target->SetTransform(d.tangent(depth) * parent);
        paint();
    });
}

void glassWall(cdsdk::Canvas& c, const Disc& disc, double radius, double back, double front, uint32_t tint,
               uint32_t edge) {
    // Split the shell at its silhouette. Transmitted rear edges are painted first.
    constexpr size_t segments = 32;
    const auto& circle = spokes<segments>();
    std::array<Point, segments> rear, face;
    std::array<bool, segments> facingViewer;
    const auto mid = disc.point(0, 0, (back + front) * .5);
    const double eyeU = -mid.x * disc.right.x - mid.y * disc.right.y + (335 - mid.z) * disc.right.z;
    const double eyeV = -mid.x * disc.down.x - mid.y * disc.down.y + (335 - mid.z) * disc.down.z;
    for (size_t i = 0; i < segments; ++i) {
        const auto p = circle[i];
        rear[i] = project(disc.point(radius * p.x, radius * p.y, back));
        face[i] = project(disc.point(radius * p.x, radius * p.y, front));
        facingViewer[i] = p.x * eyeU + p.y * eyeV > radius;
    }
    Matrix parent;
    c.target->GetTransform(&parent);
    for (bool frontHalf : {false, true}) {
        for (size_t i = 0; i < segments; ++i) {
            if (facingViewer[i] != frontHalf)
                continue;
            const size_t next = (i + 1) % segments;
            const auto a = rear[i], b = rear[next], d = face[i];
            const double highlight = std::max(0., -.76 * circle[i].x - .65 * circle[i].y);
            // Narrow wall facets share the target's solid brush.
            Matrix facet(float(b.x - a.x), float(b.y - a.y), float(d.x - a.x), float(d.y - a.y), float(a.x),
                         float(a.y));
            c.target->SetTransform(facet * parent);
            c.ink(alpha(tint, frontHalf ? .20 + .40 * highlight : .058));
            c.target->FillRectangle(D2D1::RectF(0, 0, 1, 1), c.brush.Get());
            c.target->SetTransform(parent);
            if (i % 5 == 0) {
                c.line(a.x, a.y, d.x, d.y, alpha(edge, frontHalf ? .62 : .16), .65);
            }
            c.line(a.x, a.y, b.x, b.y, alpha(tint, frontHalf ? .79 : .33), 1.05);
            const auto e = face[next];
            c.line(d.x, d.y, e.x, e.y, alpha(edge, frontHalf ? .80 + .18 * highlight : .38), frontHalf ? 1.26 : .7);
        }
    }
}

void orbit(cdsdk::Canvas& c, const Disc& d, double angle, double tilt, uint32_t tint, bool front) {
    const double ca = std::cos(angle), sa = std::sin(angle), ct = std::cos(tilt), st = std::sin(tilt);
    const auto vertex = [&](Point p) {
        return project(d.point(31 * (p.x * ca - p.y * ct * sa), 31 * (p.x * sa + p.y * ct * ca), 8 + 31 * p.y * st));
    };
    const auto& circle = spokes();
    auto previous = vertex(circle.back());
    for (size_t i = 0; i < bands; ++i) {
        const auto point = vertex(circle[i]);
        if (((circle[(i + bands - 1) % bands].y + circle[i].y) * st >= 0) == front) {
            c.line(previous.x, previous.y, point.x, point.y, alpha(tint, front ? .95 : .39), front ? 1.65 : .85);
        }
        previous = point;
    }
}

void satellite(cdsdk::Canvas& c, int side, double time, uint32_t tint, uint32_t edge, double level, const Disc& disc) {
    constexpr double r = 34;
    const auto turn = side * (.48 + time * .42), tilt = time * .72 + side * .97;
    onPlane(c, disc, -13, [&] {
        glow(c, {}, r * 1.18, r * 1.18, tint, true);
        c.oval(0, 0, r, r, alpha(tint, .22));
        c.oval(0, 0, r - 2, r - 2, alpha(tint, .62), 2.3);
    });
    glassWall(c, disc, r, -13, 2, tint, edge);
    orbit(c, disc, turn, tilt, tint, false);
    onPlane(c, disc, 8, [&] {
        c.oval(0, 0, r * .88, r * .88, alpha(tint, .14 + .16 * level));
        glow(c, {-side * 9., 10}, r * .74, r * .63, edge, false);
        c.saved([&] {
            c.rotate(side * (time * 49 + 37));
            for (int i = 0; i < 25; ++i) {
                const double angle = -1.57 - i * .029;
                c.line(0, 0, std::cos(angle) * (r - 4), std::sin(angle) * (r - 4),
                       alpha(tint, .03 + .31 * (1 - i / 25.)), 1.1);
            }
            c.line(0, 0, 0, 3 - r, alpha(edge, .84), .72);
        });
        c.oval(0, 0, r * .58, r * .58, alpha(edge, .58), .68);
        reticle(c, 0, 0, alpha(0xF2F8FFFF, .92), 2.3);
    });
    orbit(c, disc, turn, tilt, cdsdk::mixColor(tint, edge, .6), true);
}

void centerSpectrum(cdsdk::Canvas& c, const View& view, uint32_t cyan, const Disc& disc,
                    const std::array<float, 3>& pulse) {
    const auto ice = cdsdk::mixColor(cyan, 0xFFFFFFFF, .68);
    onPlane(c, disc, -15, [&] {
        glow(c, {}, kDiscRadius * 1.26, kDiscRadius * 1.26, cyan, true);
        c.oval(0, 0, 53, 53, alpha(cyan, .13));
        c.oval(0, 0, 57, 57, alpha(ice, .83), .82);
        const auto& p = spokes<kPrismSpectrumBars>();
        struct Bar {
            Point foot, tip;
            double length, strength, peak;
            uint32_t tint;
        };
        std::array<Bar, kPrismSpectrumBars> bars;
        for (size_t index = 0; index < p.size(); ++index) {
            const auto direction = p[index];
            const double level = circularViewSample(view, index, p.size());
            const double strike = widgetplugin::circularSpectrumBar(index, p.size(), [&](size_t column, size_t count) {
                const double position = double(column) / (count - 1);
                const double bass = std::clamp((.39 - position) / .10, 0., 1.);
                const double treble = std::clamp((position - .69) / .10, 0., 1.);
                return bass * pulse[0] + (1 - bass - treble) * pulse[1] + treble * pulse[2];
            });
            const double response = level * (.72 + .28 * level);
            const double length = 1 + std::min(34., 31 * response + 10 * strike * level);
            const double peak = circularViewSample(view, index, p.size(), true);
            bars[index] = {{57 * direction.x, 57 * direction.y},
                           {(57 + length) * direction.x, (57 + length) * direction.y},
                           length,
                           level * (1 + .3 * strike),
                           58 + 31 * peak * (.72 + .28 * peak),
                           cdsdk::mixColor(cyan, ice, .22 * level + .36 * strike * level)};
        }
        // Paint the halos first so adjacent columns keep their bright, defined cores.
        for (const auto& bar : bars) {
            if (bar.length > 2) {
                c.line(bar.foot.x, bar.foot.y, bar.tip.x, bar.tip.y, alpha(cyan, .075 * bar.strength), 4.3);
                c.line(bar.foot.x, bar.foot.y, bar.tip.x, bar.tip.y, alpha(cyan, .21 * bar.strength), 2.35);
            }
        }
        for (size_t index = 0; index < bars.size(); ++index) {
            const auto& bar = bars[index];
            c.line(bar.foot.x, bar.foot.y, bar.tip.x, bar.tip.y, alpha(bar.tint, .50 + .48 * bar.strength),
                   1.12 + .19 * bar.strength);
            if (bar.peak > 59 + bar.length) {
                const auto direction = p[index];
                const double peak = bar.peak;
                c.line(peak * direction.x, peak * direction.y, (peak + 1) * direction.x, (peak + 1) * direction.y,
                       alpha(ice, .56), 1.12);
            }
        }
    });
}

void centerDisc(cdsdk::Canvas& c, const View& view, const cdsdk::WidgetAppearance& style, bool hasCaption,
                const Disc& disc, const std::array<float, 3>& pulse) {
    const auto cyan = style.accent, violet = style.secondary, lime = style.foreground;
    const auto ice = cdsdk::mixColor(cyan, 0xFFFFFFFF, .68);
    constexpr double radius = kDiscRadius;
    glassWall(c, disc, 53, -15, 4, cyan, ice);
    onPlane(c, disc, 4, [&] {
        c.oval(0, 0, radius - 1, radius - 1, alpha(lime, .23 + .24 * pulse[0]), 4.6);
        glow(c, {-11, 17}, 42, 29, cyan, false);
        c.oval(0, 0, radius - 2, radius - 2, 0x13163865);
        c.oval(0, 0, radius + 3, radius + 3, alpha(cyan, .86), .85);
        c.oval(0, 0, radius - 1, radius - 1, alpha(lime, .94), 1.35);
        c.oval(0, 0, radius - 6, radius - 6, alpha(ice, .80), .85);
        c.saved([&] {
            c.rotate(view.motionSeconds * 12);
            const auto& p = spokes();
            for (size_t i = 0; i < bands; ++i) {
                if (i % 9 < 6) {
                    const auto a = p[i], b = p[(i + 1) % bands];
                    c.line(51 * a.x, 51 * a.y, 51 * b.x, 51 * b.y, alpha(lime, .73), 1.45);
                }
            }
        });
    });
    onPlane(c, disc, 14, [&] {
        c.oval(0, 0, 43, 43, 0x17214148);
        c.oval(0, 0, 43, 43, alpha(violet, .62), .79);
        const auto& rim = spokes();
        const auto crest = [&](size_t band) {
            const double level = circularViewSample(view, band, bands);
            const double innerRadius = 43 - 11 * level * (.55 + .45 * level);
            return Point{innerRadius * rim[band].x, innerRadius * rim[band].y};
        };
        Point previous = crest(bands - 1);
        const auto highlight = cdsdk::mixColor(violet, 0xFFF2FFFF, .43);
        for (size_t i = 0; i < bands; ++i) {
            const auto point = crest(i);
            c.line(43 * rim[i].x, 43 * rim[i].y, point.x, point.y, alpha(violet, .48), 1.05);
            c.line(previous.x, previous.y, point.x, point.y, alpha(violet, .26), 2.5);
            c.line(previous.x, previous.y, point.x, point.y, highlight, .85);
            previous = point;
        }
        if (!hasCaption) {
            reticle(c, 0, 0, alpha(ice, .78), 3.7);
            c.oval(0, 0, 8, 8, alpha(ice, .34), .55);
        }
        reticle(c, -24, 22, alpha(ice, .69), 1.8);
        reticle(c, 27, -23, alpha(ice, .69), 1.8);
    });
}

void drawCaption(cdsdk::Canvas& c, const Disc& disc, const PrismCaption& caption) {
    onPlane(c, disc, 14, [&] {
        cybercanvas::TextStyle font;
        font.size = 6.6;
        font.align = cybercanvas::TextAlign::Center;
        font.ellipsis = true;
        c.text(caption.artist, font, {-33, -20, 66, 11}, 0xCCE4F4FF);
        font.size = 9.4;
        font.bold = true;
        c.text(caption.title, font, {-36, -10, 72, 17}, 0xF6FAFFFF);
        font.size = 8;
        font.bold = false;
        c.text(caption.elapsed, font, {-30, 11, 60, 12}, 0xDBF4FFFF);
    });
}
}  // namespace

void drawPrism(cdsdk::Canvas& c, const View& view, const cdsdk::WidgetAppearance& style, const PrismCaption* caption,
               const RhythmFrame* rhythm) {
    const double t = view.motionSeconds, yaw = .12 + .59 * std::sin(.63 + t * .43),
                 pitch = .26 + .12 * std::sin(t * .37 + .65);
    const double roll = -.10 + .12 * std::sin(t * .39);
    const double sy = std::sin(yaw), cy = std::cos(yaw), sp = std::sin(pitch), cp = std::cos(pitch),
                 sr = std::sin(roll), cr = std::cos(roll);
    const std::array<float, 3> pulse = rhythm ? rhythm->pulse : std::array<float, 3>{};
    const double low =
        (spectrumViewSample(view, .048) + spectrumViewSample(view, .129) + spectrumViewSample(view, .210)) / 3;
    if (style.background) {
        c.saved([&] {
            c.translate(81 + 8 * sy, 137);
            c.rotate(-23);
            glow(c, {}, 72, 34, style.accent, false);
        });
        for (unsigned i = 0; i < 12; ++i) {
            const double x = 27 + (i * 71 % 264), y = 41 + (i * 109 % 123);
            c.saved([&] {
                c.translate(x - (10 + i % 3 * 5) * sy, y + 9 * sp);
                c.rotate(9 * std::sin(t * .12 + i));
                const double edge = 6. + i % 7;
                c.box(-edge, -edge, edge * 2, edge * 2, 1.8,
                      alpha(i % 3 ? style.accent : style.secondary, .025 + .016 * (i % 3)));
            });
        }
        glow(c, {106, 128}, 95, 63, style.accent, false);
        glow(c, {237, 85}, 79, 51, style.secondary, false);
    }
    for (unsigned i = 0; i < 46; ++i) {
        const double x = 17 + (i * 193u % 286), y = 14 + ((i + 11u) * (i + 59u) * 7u % 172);
        c.oval(x - (4 + i % 5 * 2) * sy, y + 4 * sp, .42 + (i % 3) * .12, .42 + (i % 3) * .12,
               alpha(style.accent, .18 + .18 * (1 + std::sin(t * .65 + i))));
    }
    const auto rotate = [&](Vec3 v) {
        const double x = cy * v.x + sy * v.z, z = -sy * v.x + cy * v.z;
        const double y = cp * v.y - sp * z;
        return Vec3{cr * x - sr * y, sr * x + cr * y, sp * v.y + cp * z};
    };
    std::array<Disc, 3> discs;
    std::array<int, 3> order{-1, 0, 1};
    for (const int side : order) {
        const double facing = side ? -side * (.33 + .13 * std::sin(t * .48 + side)) : .19;
        const double cs = std::cos(facing), sn = std::sin(facing);
        const Vec3 origin{side * (side < 0 ? 86. : 94.), side ? -side * 7. : 0., side ? -24. + side * 16. : 4.};
        discs[side + 1] = {rotate(origin), rotate({cs, 0, -sn}), rotate({0, 1, 0}), rotate({sn, 0, cs})};
    }
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return discs[a + 1].origin.z < discs[b + 1].origin.z;
    });
    const bool hasCaption =
        caption && (!caption->title.empty() || !caption->artist.empty() || !caption->elapsed.empty());
    const double bass = std::max(double(pulse[0]), .64 * low);
    for (const int side : order) {
        const auto& disc = discs[side + 1];
        if (side) {
            const auto tint = side < 0 ? cdsdk::mixColor(style.accent, style.secondary, .53) : style.secondary;
            const double level = side < 0 ? std::max(low, double(pulse[0])) : std::max(pulse[1], pulse[2]);
            c.saved([&] {
                if (view.scalePrismToBeat) {
                    const double zoom = 1. + .20 * (side < 0 ? bass : level);
                    c.scale(zoom, zoom, project(disc.origin));
                }
                satellite(c, side, t, tint, side < 0 ? style.accent : cdsdk::mixColor(tint, 0xFFFFFFFF, .52), level,
                          disc);
            });
        } else {
            // Leave room for the tall outer FFT bars and keep the text steady inside the pulsing disc.
            centerSpectrum(c, view, style.accent, disc, pulse);
            c.saved([&] {
                if (view.scalePrismToBeat) {
                    const double zoom = 1. + .16 * bass;
                    c.scale(zoom, zoom, project(disc.origin));
                }
                centerDisc(c, view, style, hasCaption, disc, pulse);
            });
            if (hasCaption) {
                drawCaption(c, disc, *caption);
            }
        }
    }
}
}  // namespace musicspectrum
