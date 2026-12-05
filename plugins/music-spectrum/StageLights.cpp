#include "plugins/music-spectrum/StageLights.h"

#include <CyberCanvas/Image.h>
#include <CyberCanvas/Native.h>
#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

#include "plugins/common/GradientPalette.h"
#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
constexpr double kFloor = 157;
constexpr size_t kSmallPairs = 13, kPairsPerExtraRow = 4;
constexpr size_t kLargePairs = kSmallPairs + 2 * kPairsPerExtraRow;
constexpr double kPi = std::numbers::pi;

enum class Formation {
    Halo,
    Ribbon,
    TwinSpirals,
    Wings,
    Rosette,
    CrossedBanks,
    FigureEight,
    Scallops,
    TwinIris,
    Arch,
    FallingWave,
    Heart,
    Butterfly,
    Star,
    Diamond,
    Crown,
    Shield,
    Hourglass,
    Arrow,
    Mountains,
    Tulip,
    Lotus,
    Clover,
    Flame,
    Teardrop,
    Eye,
    Cat,
    Rabbit,
    Owl,
    Bat,
    Snowflake,
    BowTie
};

constexpr std::array kShow{
    Formation::Heart,       Formation::Butterfly,   Formation::Arch,      Formation::Star,      Formation::Diamond,
    Formation::Ribbon,      Formation::Crown,       Formation::Shield,    Formation::TwinIris,  Formation::Hourglass,
    Formation::Arrow,       Formation::Wings,       Formation::Mountains, Formation::Tulip,     Formation::Rosette,
    Formation::Lotus,       Formation::Clover,      Formation::Scallops,  Formation::Flame,     Formation::Teardrop,
    Formation::TwinSpirals, Formation::Eye,         Formation::Cat,       Formation::Halo,      Formation::Rabbit,
    Formation::Owl,         Formation::FallingWave, Formation::Bat,       Formation::Snowflake, Formation::FigureEight,
    Formation::BowTie,      Formation::CrossedBanks};

struct Point {
    double x, y;
};

struct Contour {
    std::array<Point, 17> points{};
    size_t count;

    constexpr Contour(std::initializer_list<Point> knots) : count(knots.size()) {
        std::copy(knots.begin(), knots.end(), points.begin());
    }
};

// Each open chain traces the left half of a silhouette in order. The existing
// right bank mirrors it, closing shapes whose endpoints lie on the axis.
constexpr Contour kContours[] = {
    {{0, -.48},
     {-.18, -.77},
     {-.38, -.91},
     {-.60, -.91},
     {-.80, -.77},
     {-.90, -.53},
     {-.87, -.27},
     {-.67, .08},
     {-.40, .46},
     {-.16, .75},
     {0, .92}},  // Heart
    {{0, -.34},
     {-.26, -.70},
     {-.56, -.93},
     {-.92, -.88},
     {-1, -.50},
     {-.64, -.12},
     {-.36, -.04},
     {-.68, .10},
     {-.88, .34},
     {-.77, .72},
     {-.49, .83},
     {-.21, .53},
     {0, .30}},                                                                                // Butterfly
    {{0, -.99}, {-.24, -.31}, {-.95, -.30}, {-.42, .15}, {-.64, .84}, {0, .43}},               // Star
    {{0, -.95}, {-.46, -.48}, {-.94, 0}, {-.46, .48}, {0, .95}},                               // Diamond
    {{0, -.95}, {-.32, -.27}, {-.94, -.72}, {-.76, .62}, {-.69, .77}, {0, .77}},               // Crown
    {{0, -.76}, {-.70, -.91}, {-.88, -.56}, {-.82, .03}, {-.64, .48}, {-.38, .76}, {0, .95}},  // Shield
    {{0, -.89},
     {-.75, -.89},
     {-.62, -.56},
     {-.38, -.30},
     {-.14, 0},
     {-.38, .30},
     {-.62, .56},
     {-.75, .89},
     {0, .89}},                                                      // Hourglass
    {{0, -.99}, {-.84, -.19}, {-.38, -.19}, {-.38, .85}, {0, .85}},  // Arrow
    {{0, -.98}, {-.41, -.21}, {-.59, -.54}, {-1, .61}, {0, .61}},    // Mountains
    {{0, -.86}, {-.29, -.55}, {-.68, -.77}, {-.63, -.17}, {-.46, .29}, {-.14, .47}, {-.12, .95}, {0, .95}},  // Tulip
    {{0, -.80},
     {-.32, -.38},
     {-.32, -.07},
     {-.59, -.41},
     {-.94, -.31},
     {-.81, .01},
     {-.64, .15},
     {-1, .29},
     {-.81, .56},
     {-.51, .66},
     {0, .65}},  // Lotus
    {{0, -.55},
     {-.14, -.84},
     {-.38, -.92},
     {-.56, -.74},
     {-.53, -.38},
     {-.31, -.11},
     {-.64, -.36},
     {-.91, -.21},
     {-.96, .11},
     {-.81, .39},
     {-.55, .50},
     {-.21, .29},
     {0, .81}},  // Clover
    {{0, -.99},
     {-.19, -.48},
     {-.48, -.24},
     {-.48, -.55},
     {-.73, -.10},
     {-.75, .28},
     {-.61, .60},
     {-.37, .78},
     {0, .83}},                                                                                              // Flame
    {{0, -.96}, {-.27, -.51}, {-.52, -.08}, {-.67, .30}, {-.60, .63}, {-.33, .85}, {0, .92}},                // Teardrop
    {{0, -.51}, {-.38, -.44}, {-.71, -.26}, {-1, 0}, {-.71, .26}, {-.38, .44}, {0, .51}},                    // Eye
    {{0, -.42}, {-.42, -.44}, {-.80, -.88}, {-.85, -.25}, {-.93, .02}, {-.77, .44}, {-.43, .66}, {0, .71}},  // Cat
    {{0, -.22},
     {-.14, -.26},
     {-.19, -.77},
     {-.33, -.99},
     {-.52, -.91},
     {-.55, -.66},
     {-.44, -.20},
     {-.63, .10},
     {-.62, .48},
     {-.40, .72},
     {0, .77}},                                                                                               // Rabbit
    {{0, -.57}, {-.34, -.66}, {-.68, -.84}, {-.62, -.41}, {-.81, -.05}, {-.70, .47}, {-.45, .78}, {0, .89}},  // Owl
    {{0, -.38},
     {-.17, -.39},
     {-.26, -.77},
     {-.38, -.39},
     {-.66, -.68},
     {-1, -.65},
     {-.85, .28},
     {-.65, .10},
     {-.46, .40},
     {-.31, .25},
     {0, .66}},  // Bat
    {{0, -.98},
     {-.14, -.64},
     {-.32, -.73},
     {-.29, -.47},
     {-.18, -.22},
     {-.60, -.49},
     {-.90, -.39},
     {-.69, -.17},
     {-1, 0},
     {-.69, .17},
     {-.90, .39},
     {-.60, .49},
     {-.18, .22},
     {-.29, .47},
     {-.32, .73},
     {-.14, .64},
     {0, .98}},                                             // Snowflake
    {{0, 0}, {-.93, -.65}, {-.77, 0}, {-.93, .65}, {0, 0}}  // Bow tie
};
static_assert(std::size(kContours) ==
              static_cast<size_t>(Formation::BowTie) - static_cast<size_t>(Formation::Heart) + 1);
static_assert(kShow.size() == static_cast<size_t>(Formation::BowTie) + 1);

std::span<const Point> contour(Formation cue) {
    if (cue < Formation::Heart) {
        return {};
    }
    const auto& points = kContours[static_cast<size_t>(cue) - static_cast<size_t>(Formation::Heart)];
    return std::span(points.points).first(points.count);
}

Point interpolate(Point a, Point b, double t) {
    return {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
}

Point roundedPoint(std::span<const Point> points, double u) {
    const double position = std::clamp(u, 0., 1.) * (points.size() - 1);
    const size_t edge = std::min(size_t(position), points.size() - 2);
    const double t = position - edge;
    constexpr double trim = .34;
    if (t >= trim && t <= 1 - trim) {
        return interpolate(points[edge], points[edge + 1], t);
    }

    // Replace each tip with a quadratic tangent to its two incident edges.
    // The reflected neighbors round the joins between the lighting banks too.
    const size_t knot = t < trim ? edge : edge + 1;
    const Point point = points[knot];
    const Point previous = knot > 0 ? points[knot - 1] : Point{-points[1].x, points[1].y};
    const Point next = knot + 1 < points.size() ? points[knot + 1] : Point{-points[knot - 1].x, points[knot - 1].y};
    const Point in = interpolate(point, previous, trim);
    const Point out = interpolate(point, next, trim);
    const double curve = (position - knot + trim) / (2 * trim);
    return interpolate(interpolate(in, point, curve), interpolate(point, out, curve), curve);
}

struct Aim {
    double x, y, angle, reach;
};

Aim formation(Formation cue, std::span<const Point> points, double u, double time, size_t pairs) {
    if (!points.empty()) {
        // A wave travels along each chain while the longer beams sweep through
        // the middle, making a held cue move without losing its silhouette.
        const double flow = 2 * kPi * u - 1.55 * time;
        const double wave = std::sin(flow);
        const auto point = roundedPoint(points, u + .07 * wave * std::sin(kPi * u));
        const double sway = std::sin(time * (cue == Formation::Butterfly ? 1.8 : .73));
        const double x = point.x * (1 + .055 * sway + .065 * wave);
        const double y = point.y + (.04 - .09 * point.x) * std::sin(flow + .9);
        const double sweep = .5 - .5 * std::cos(.91 * time - (u - .5));
        const double bend = .47 * wave + .19 * std::sin(2 * flow + .3);
        return {160 + 108 * x, 84 + 56 * y, std::atan2(y, x - .12) + 2.65 * sweep + bend,
                .24 + .40 * sweep + .055 * wave};
    }
    // Offset the samples by half a fixture on closed loops so seams never double up.
    const double sample = (u * (pairs - 1) + .5) / pairs;
    const double theta = kPi * (.5 + sample);
    const double wave = std::sin(time * .95 + u * 1.35);
    switch (cue) {
        case Formation::Halo: {
            const double breathe = std::sin(.71 * time);
            return {160 + (86 + 6 * breathe) * std::cos(theta), 89 + (42 + 4 * breathe) * std::sin(theta),
                    theta + .35 + .42 * breathe, .76};
        }
        case Formation::Ribbon: {
            const double phase = 2 * kPi * u - .95 * time;
            return {28 + 125 * u, 91 + 32 * std::sin(phase), -1.5 + .76 * std::cos(phase), .71};
        }
        case Formation::TwinSpirals: {
            const double a = .48 * time + (1. + 7.8 * u);
            const double radius = 7 + 48 * u;
            return {91 + radius * std::cos(a), 88 + .92 * radius * std::sin(a), a + 1.22, .28 + .27 * u};
        }
        case Formation::Wings:
            return {47 + 82 * u * u, 135 - 105 * u, -3.52 + 2.10 * u + .49 * wave, .91};
        case Formation::Rosette: {
            const double petal = .74 + .26 * std::cos(6 * theta);
            const double sway = std::sin(time * .77);
            return {160 + (105 + 5 * sway) * petal * std::cos(theta), 89 + 57 * petal * std::sin(theta),
                    theta + .55 * std::sin(6 * theta) + .19 * sway, .44 + .25 * petal};
        }
        case Formation::CrossedBanks:
            return {48 + 91 * u, 112 - 48 * u, -1.35 + .79 * u + .29 * wave, 1.};
        case Formation::FigureEight: {
            const double a = kPi * sample;
            const double height = 38 + 5 * std::sin(time * .68);
            const double dx = -111 * std::cos(a), dy = 2 * height * std::cos(2 * a);
            return {160 - 111 * std::sin(a), 91 + height * std::sin(2 * a), std::atan2(dy, dx) + .16 * wave, .44};
        }
        case Formation::Scallops: {
            const double a = kPi * u;
            return {26 + 123 * u, 99 - 41 * std::sin(a) + 17 * std::cos(3 * a + .8 * time),
                    -1.6 + 1.26 * std::cos(3 * a + .8 * time), .72};
        }
        case Formation::TwinIris: {
            const double a = 2 * kPi * sample + .38 * time;
            const double opening = .60 + .63 * std::sin(time * .67);
            return {88 + 49 * std::cos(a), 87 + 43 * std::sin(a), a + kPi - opening, .35};
        }
        case Formation::Arch: {
            const double a = kPi * (1. + .49 * u);
            return {160 + 127 * std::cos(a), 135 + 97 * std::sin(a), .50 + 1.02 * u + .36 * wave, .84};
        }
        case Formation::FallingWave: {
            const double a = 2 * kPi * u + .73 * time;
            return {77 + 39 * std::sin(a), 27 + 114 * u, .40 + .89 * std::cos(a), .85};
        }
        default:
            return {};
    }
}

std::shared_ptr<const cybercanvas::ImageData> lightTexture(bool ground) {
    const unsigned width = ground ? 128 : 192, height = ground ? 40 : 64;
    std::vector<uint8_t> pixels(width * height * 4);
    uint32_t noise = 92357;
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const double u = (x + .5) / width, v = 2 * (y + .5) / height - 1;
            double intensity;
            if (ground) {
                noise = noise * 1664525u + 1013904223u;
                const double grain = double(noise >> 16) / 65535;
                const double dx = 2 * u - 1;
                intensity = std::exp(-5 * dx * dx - 5 * v * v) * (.12 + .88 * grain * grain);
            } else {
                const double core = v / (.112 + .72 * u), halo = v / (.17 + 1.28 * u);
                intensity = (.87 * std::exp(-7.0 * core * core * core * core) + .13 * std::exp(-2.2 * halo * halo)) *
                            std::pow(1 - u, 1.08);
            }
            const auto alpha = static_cast<uint8_t>(std::lround(255 * intensity));
            std::fill_n(&pixels[(size_t(y) * width + x) * 4], 4, alpha);
        }
    }
    return cybercanvas::ImageData::fromPremultipliedBgra(width, height, std::move(pixels));
}

struct Beam {
    double x, y, dx, dy, length, width, brightness;
    size_t side;
};
}  // namespace

void StageLights::draw(cdsdk::Canvas& canvas, const View& view, const RhythmFrame* rhythm,
                       const cdsdk::WidgetAppearance& style, int layoutRows) {
    std::array colors{style.accent, style.secondary, style.foreground};
    if (view.cycleStageColors) {
        const auto rgb = musicpalette::wheelColor(view.motionSeconds / 60.) & 0xFFFFFF00u;
        for (auto& color : colors) {
            color = rgb | (color & 255u);
        }
    }

    // The two opacity masks stay resident as the brush changes hue. A transparent
    // row between them prevents filtering the other mask at a sprite edge.
    const auto beamMask = D2D1::RectF(0, 0, 192, 64);
    const auto floorMask = D2D1::RectF(0, 65, 128, 105);
    masks_.prepare(canvas, {192, 105, 1}, 0, [](cybercanvas::Canvas& layer) {
        layer.image(*lightTexture(false), {0, 0, 192, 64}, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
        layer.image(*lightTexture(true), {0, 65, 128, 40}, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
    });
    const auto drawMask = [&](const D2D1_RECT_F& source, CdRect bounds, uint32_t tint, double opacity) {
        auto brushColor = cybercanvas::color(tint);
        brushColor.a *= float(opacity);
        canvas.brush->SetColor(brushColor);
        const auto destination = D2D1::RectF(float(bounds.x), float(bounds.y), float(bounds.x + bounds.width),
                                             float(bounds.y + bounds.height));
        canvas.target->FillOpacityMask(masks_.bitmap(), canvas.brush.Get(), D2D1_OPACITY_MASK_CONTENT_GRAPHICS,
                                       destination, source);
    };

    const double phase = rhythm ? rhythm->stagePhase : 0;
    const size_t cue = size_t(std::fmod(phase, double(kShow.size())));
    const double tween = std::clamp((phase - std::floor(phase) - .64) / .36, 0., 1.);
    const double blend = tween * tween * (3 - 2 * tween);
    const auto current = kShow[cue], next = kShow[(cue + 1) % kShow.size()];
    const auto outline = contour(current), nextOutline = contour(next);
    const double bass = rhythm ? rhythm->pulse[0] : 0;
    const double snare = rhythm ? rhythm->pulse[1] : 0;
    const double treble = rhythm ? rhythm->pulse[2] : 0;
    const int extraRows = std::clamp(layoutRows, 2, 4) - 2;
    const size_t pairs = kSmallPairs + size_t(extraRows) * kPairsPerExtraRow;
    const double beamWidth = 1. - .12 * extraRows;
    std::array<Beam, kLargePairs * 2> storage;
    auto beams = std::span(storage).first(pairs * 2);
    for (size_t i = 0; i < pairs; ++i) {
        const double u = double(i) / (pairs - 1);
        const auto a = formation(current, outline, u, view.motionSeconds, pairs);
        const auto b = blend > 0 ? formation(next, nextOutline, u, view.motionSeconds, pairs) : a;
        double level = 0;
        for (size_t band = i * view.count / pairs; band < (i + 1) * view.count / pairs; ++band) {
            level = std::max(level, double(view.levels[band]));
        }
        // Opposing beams dip through darkness as their heads reverse, avoiding
        // a visible half-turn jump when two moving directions become antipodal.
        const double kick = .095 * snare * (u - .5);
        double dx = std::cos(a.angle + kick), dy = std::sin(a.angle + kick);
        double alignment = 1.;
        if (blend > 0) {
            dx = std::lerp(dx, std::cos(b.angle + kick), blend);
            dy = std::lerp(dy, std::sin(b.angle + kick), blend);
            alignment = std::hypot(dx, dy);
            const double scale = 1. / std::max(.0001, alignment);
            dx *= scale;
            dy *= scale;
        }
        const double x = std::lerp(a.x, b.x, blend), y = std::lerp(a.y, b.y, blend);
        const double chase = .5 + .5 * std::cos(4.1 * view.motionSeconds - 5.4 * u);
        const double brightness =
            std::clamp(.12 + .73 * std::sqrt(level) + bass * .34 + chase * (.12 + treble * .5), 0., 1.);
        const double length = (175 + 70 * brightness + 23 * bass) * std::lerp(a.reach, b.reach, blend);
        for (size_t side = 0; side < 2; ++side) {
            beams[2 * i + side] = {side ? 320 - x : x,
                                   y,
                                   (side ? -1 : 1) * dx,
                                   dy,
                                   length,
                                   (9 + 11 * level + 6 * bass + 4 * chase) * beamWidth,
                                   brightness * alignment,
                                   side};
        }
    }
    D2D1::Matrix3x2F base;
    canvas.target->GetTransform(&base);
    const auto antialias = canvas.target->GetAntialiasMode();
    canvas.clipped(CdRect{12, 12, 296, kFloor - 12}, [&] {
        // Direct2D requires aliased bounds for FillOpacityMask. The texture supplies the smooth beam edges.
        canvas.target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        for (const auto& beam : beams) {
            const D2D1::Matrix3x2F aim(float(beam.dx), float(beam.dy), float(-beam.dy), float(beam.dx), float(beam.x),
                                       float(beam.y));
            canvas.target->SetTransform(aim * base);
            drawMask(beamMask, {0, -beam.width, beam.length, 2 * beam.width}, colors[beam.side], beam.brightness);
        }
        canvas.target->SetTransform(base);
        canvas.target->SetAntialiasMode(antialias);
        for (const auto& beam : beams) {
            const auto tint = colors[beam.side];
            const uint32_t lamp = (tint & 0xFFFFFF00u) | uint32_t((tint & 255) * (.42 + .58 * beam.brightness));
            canvas.oval(beam.x, beam.y, .55 + .91 * beam.brightness, .55 + .91 * beam.brightness, lamp);
        }
    });
    canvas.clipped(CdRect{12, kFloor - 3, 296, 33}, [&] {
        canvas.target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        for (const auto& beam : beams) {
            const double footprint = beam.dy > .08 ? (kFloor - beam.y) / beam.dy : beam.length;
            if (footprint < beam.length) {
                const double x = beam.x + beam.dx * footprint;
                const double w = 6 + footprint * .09 / std::max(.3, beam.dy);
                // Project the illuminated segment back into the rough floor. Each
                // footprint widens and loses contrast toward the viewer.
                for (unsigned j = 1; j <= 6; ++j) {
                    const double f = j / 7.;
                    const double back = f * std::min(footprint, 76.);
                    const double rx = x - beam.dx * back, ry = kFloor + .32 * beam.dy * back;
                    const double spread = w * (1 + .55 * f);
                    drawMask(floorMask, {rx - spread, ry - 2, 2 * spread, 5 + 8 * f}, colors[2],
                             .59 * beam.brightness * (1 - f) * (1 - footprint / beam.length));
                }
                drawMask(floorMask, {x - w, kFloor - 2, 2 * w, 9 + 7 * beam.dy}, colors[2],
                         beam.brightness * (1 - footprint / beam.length));
            }
            // A rough stage finish scatters a weak reflection below each head.
            const double distance = kFloor - beam.y;
            const double w = 5 + .09 * distance;
            drawMask(floorMask, {beam.x - w, kFloor + .13 * distance, 2 * w, 6 + .045 * distance}, colors[2],
                     .18 * beam.brightness);
        }
        canvas.target->SetAntialiasMode(antialias);
    });
}
}  // namespace musicspectrum
