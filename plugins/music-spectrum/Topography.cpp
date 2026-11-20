#include "plugins/music-spectrum/Topography.h"

#include <CyberCanvas/Path.h>
#include <CyberCanvas/Surface.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

#include "plugins/common/GradientPalette.h"
#include "plugins/music-spectrum/Renderer.h"
#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
constexpr unsigned kShades = 48, kTile = 16, kLightLevels = 8;

float hash(uint32_t v) {
    v ^= v >> 16;
    v *= 0x7feb352du;
    v ^= v >> 15;
    v *= 0x846ca68bu;
    return float(v >> 8) / 16777216.f;
}

struct Cell {
    float x, z, screenX, screenY, scale, radius, core, edge, grain;
    float sinA, cosA, sinB, cosB;
    size_t band;
};

struct Terrain {
    std::vector<Cell> cells;
    size_t spriteCapacity = 0;
};

struct Framing {
    float depthExtent, centerY, pitch, density;
};

Terrain buildTerrain(Framing camera) {
    Terrain terrain;
    const int limit = int(std::ceil(1.09f * camera.depthExtent * camera.density));
    for (int j = -limit; j <= limit; ++j) {
        for (int i = -limit; i <= limit; ++i) {
            const float x = i / camera.density, z = j / camera.density;
            const float lateral = .8f * x - .6f * z, depth = .6f * x + .8f * z;
            const float r = std::hypot(lateral, depth / camera.depthExtent);
            const float grain = hash(uint32_t((j + limit) * (2 * limit + 1) + i + limit));
            const float edge = std::clamp((1.09f - r) * 3.8f, 0.f, 1.f);
            if (edge <= 0 || (r > .82f && grain > edge + .07f)) {
                continue;
            }
            const float scale = 1.f / (1.f - .135f * depth / camera.depthExtent);
            const float a = 8 * z + 2.8f * std::sin(3 * x - 2 * z), b = 7 * x - 4 * z + 2.2f * std::cos(3 * z + 5 * x);
            terrain.cells.push_back({x, z, 160 + 119 * lateral * scale, camera.centerY + camera.pitch * depth * scale,
                                     scale, r, std::exp(-3.8f * r * r), edge, grain, std::sin(a), std::cos(a),
                                     std::sin(b), std::cos(b),
                                     size_t(std::clamp((r * .76f + .09f * (1 + std::sin(b))) * 62, 0.f, 62.f))});
            terrain.spriteCapacity += 1 + (grain > .82f);
        }
    }
    std::sort(terrain.cells.begin(), terrain.cells.end(), [](const Cell& a, const Cell& b) {
        return a.screenY < b.screenY;
    });
    return terrain;
}

const Terrain& grid(unsigned rows) {
    if (rows == 4) {
        static const auto square = buildTerrain({1.70f, 187, 89, 32});
        return square;
    }
    if (rows == 3) {
        static const auto tall = buildTerrain({1.34f, 144, 81, 34});
        return tall;
    }
    static const auto wide = buildTerrain({1.f, 101, 66, 37});
    return wide;
}

float mound(float dx, float dz, float falloff) {
    const float t = std::max(0.f, 1 - falloff * (dx * dx + dz * dz));
    return t * t * (3 - 2 * t);
}

void quad(cybercanvas::Canvas& canvas, std::array<cybercanvas::Point, 4> corners, uint32_t color) {
    cybercanvas::Path path(canvas.factory.Get());
    path.moveTo(corners[0]).lineTo(corners[1]).lineTo(corners[2]).lineTo(corners[3]).close();
    canvas.fill(path, color);
}

struct Wave {
    float x, z, radius, strength;
};
}  // namespace

struct Topography::Impl {
    cybercanvas::OffscreenSurface tiles;
    uint32_t accent = 0, secondary = 0;
    std::optional<uint32_t> cachedEnd;
    bool cachedWheel = false;
    std::vector<D2D1_RECT_F> destinations;
    std::vector<D2D1_RECT_U> sources;
    std::vector<float> opacity;
    void prepare(cdsdk::Canvas& canvas, const cdsdk::WidgetAppearance& style, size_t capacity,
                 std::optional<uint32_t> gradientEnd, bool wheel);
};

void Topography::Impl::prepare(cdsdk::Canvas& canvas, const cdsdk::WidgetAppearance& style, size_t capacity,
                               std::optional<uint32_t> gradientEnd, bool wheel) {
    if (destinations.size() != capacity) {
        destinations.resize(capacity);
        sources.resize(capacity);
        opacity.resize(capacity);
    }
    const cybercanvas::SurfaceSize size{kTile * kShades, (3 + (gradientEnd ? kLightLevels : 0)) * kTile, 1};
    if (tiles.matches(canvas.target.Get(), size) && accent == style.accent && secondary == style.secondary &&
        cachedEnd == gradientEnd && cachedWheel == wheel) {
        return;
    }
    canvas.renderLayer(tiles, size, [&](cybercanvas::Canvas& layer) {
        for (unsigned row = 0; row < (gradientEnd ? 3 + kLightLevels : 2); ++row) {
            if (row == 2) {
                continue;  // Reserved for glow sprites.
            }
            for (unsigned i = 0; i < kShades; ++i) {
                const float t = float(i) / (kShades - 1);
                uint32_t color = row        ? cdsdk::mixColor(style.accent, style.secondary, t)
                                 : t < .62f ? cdsdk::mixColor(0x12132DFF, style.accent, t / .62f)
                                            : cdsdk::mixColor(style.accent, 0xFFE4CFFF, (t - .62f) / .38f);
                float lighting = t;
                if (row >= 3) {
                    lighting = float(row - 3) / (kLightLevels - 1);
                    const auto tint = wheel ? musicpalette::wheelColor(t) : spectrumGradient(style, *gradientEnd, t);
                    color = lighting < .65f ? cdsdk::mixColor(0x12132DFF, tint, .22f + 1.2f * lighting)
                                            : cdsdk::mixColor(tint, 0xFFF3E9FF, (lighting - .65f) * 1.5f);
                }
                layer.saved([&] {
                    layer.translate(i * kTile, row * kTile);
                    using P = cybercanvas::Point;
                    const P back{6.7, 1}, right{15, 4.8}, front{9.1, 10.3}, left{.8, 6.5};
                    quad(layer, {left, front, P{front.x, 13}, P{left.x, 9.2}}, cdsdk::mixColor(color, 0x0D112BFF, .37));
                    quad(layer, {front, right, P{right.x, 7.5}, P{front.x, 13}},
                         cdsdk::mixColor(color, 0x111733FF, .19));
                    quad(layer, {back, right, front, left}, color);
                    if (lighting > .40f) {
                        const auto rim = cdsdk::mixColor(color, 0xF5F1FFFF, .55f * lighting);
                        layer.line(left.x, left.y, front.x, front.y, rim, 1.15);
                        layer.line(front.x, front.y, right.x, right.y, rim, .82);
                    }
                });
            }
        }
        // Small emissive sprites share the terrain batch; the export fallback
        // reads the same feathered footprints as the GPU.
        for (unsigned i = 0; i < 2; ++i) {
            const uint32_t color = i ? style.secondary : cdsdk::mixColor(style.accent, 0xFFF4DCFF, .62);
            const auto rgb = color & 0xffffff00u;
            const D2D1_GRADIENT_STOP stops[]{{0, cdsdk::color(rgb | 230u)},
                                             {.32f, cdsdk::color(rgb | 130u)},
                                             {.7f, cdsdk::color(rgb | 25u)},
                                             {1, cdsdk::color(rgb)}};
            const auto center = D2D1::Point2F(float(i * kTile + 8), 40.f);
            const auto brush = layer.radialGradient({center.x, center.y}, {7.5, 7.5}, stops);
            layer.target->FillEllipse({center, 7.5f, 7.5f}, brush.Get());
        }
    });
    cachedEnd = gradientEnd;
    cachedWheel = wheel;
    accent = style.accent;
    secondary = style.secondary;
}

Topography::Topography() = default;
Topography::~Topography() = default;

void Topography::draw(cdsdk::Canvas& canvas, const View& view, const RhythmFrame* rhythm,
                      const cdsdk::WidgetAppearance& style, unsigned rows, std::optional<uint32_t> gradientEnd,
                      std::optional<float> hueOffset) {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    auto& p = *impl_;
    const auto& terrain = grid(rows);
    p.prepare(canvas, style, terrain.spriteCapacity, gradientEnd, hueOffset.has_value());
    std::array<Wave, 5> waves{};
    size_t count = 0;
    if (rhythm) {
        for (size_t i = rhythm->count; i > 0 && count < waves.size(); --i) {
            const auto& mark = rhythm->marks[i - 1];
            const float u = mark.age / kTopographyWaveSeconds;
            if (u >= 1) {
                continue;
            }
            const uint32_t seed = uint32_t(mark.sequence) * 7 + mark.channel * 137;
            waves[count++] = {
                (hash(seed + 3) - .5f) * .95f, (hash(seed + 9) - .5f) * .88f, .035f + 1.28f * u,
                (.32f + .68f * mark.strength) * std::min(1.f, u * 18) * (1 - .55f * u) * std::min(1.f, (1 - u) * 3.f)};
        }
    }
    const float time = float(std::fmod(view.motionSeconds, 6283.18530718));
    const float bass = (view.levels[3] + view.levels[6] + view.levels[10] + view.levels[14]) * .25f;
    const float mids = (view.levels[20] + view.levels[27] + view.levels[33] + view.levels[39]) * .25f;
    const float treble = (view.levels[46] + view.levels[52] + view.levels[58]) / 3;
    const float sway = std::sin(time * .83f), depthDrift = std::cos(time * .57f);
    const float phaseA = time * 1.47f + .72f * sway, phaseB = time * 1.13f + .65f * depthDrift;
    const float a = std::sin(phaseA), b = std::cos(phaseA), c = std::sin(phaseB), d = std::cos(phaseB);
    const float peakX = .43f * sway, peakZ = .38f * depthDrift;
    const float ridgeX = -.46f * std::cos(time * .71f), ridgeZ = .51f * std::sin(time * .62f);
    // A travelling strip samples the fixed colour atlas without rebuilding textures each frame.
    const float gradientPhase = hueOffset ? *hueOffset : float(std::fmod(view.motionSeconds * .07, 1.));
    const auto& cells = terrain.cells;
    size_t used = cells.size();
    for (size_t i = 0; i < cells.size(); ++i) {
        const Cell& cell = cells[i];
        const float level = view.levels[cell.band];
        const float fold = .5f + .29f * (cell.sinA * b - cell.cosA * a) + .21f * (cell.sinB * d + cell.cosB * c);
        const float peak = mound(cell.x - peakX, cell.z - peakZ, 2.9f);
        const float sideX = cell.x - ridgeX, sideZ = cell.z - ridgeZ;
        const float ridge = mound(.82f * sideX - .46f * sideZ, 1.5f * sideZ + .5f * sideX, 2.5f);
        float crest = 0, trough = 0;
        for (size_t j = 0; j < count; ++j) {
            const auto& w = waves[j];
            const float dx = cell.x - w.x, dz = cell.z - w.z;
            const float distance = std::sqrt(dx * dx + dz * dz);
            const float offset = distance - w.radius - .075f * (fold - .5f);
            const float lip = std::max(0.f, 1 - std::abs(offset) / .15f);
            const float wake = std::max(0.f, 1 - std::abs(offset + .17f) / .17f);
            trough = std::max(trough, wake * wake * w.strength);
            crest = std::max(crest, lip * lip * (3 - 2 * lip) * w.strength);
        }
        const float relief = peak * (6 + 38 * bass) + ridge * (4 + 31 * mids);
        const float height = cell.edge * (3 * cell.core + relief + (5 + 20 * level) * fold +
                                          (2 + 6 * treble) * cell.grain * level + 21 * crest - 10 * trough);
        const float light = std::clamp(.09f + .31f * fold + .15f * cell.core + .017f * relief + .12f * peak +
                                           .08f * ridge + .26f * level + (.14f + treble * .24f) * (cell.grain - .5f),
                                       0.f, 1.f);
        const bool ripple = crest > .12f;
        unsigned shade = unsigned(std::clamp(ripple ? crest * 1.13f : light, 0.f, 1.f) * (kShades - 1));
        const float shear = (cell.sinA * a + cell.cosA * b) * (1 + 3 * mids) + crest * 2 * cell.sinB;
        const float x = cell.screenX + shear * cell.edge * cell.scale, y = cell.screenY - height * cell.scale;
        const float width = (cell.radius > .82f && cell.grain < .09f ? 2.4f : 5.2f) * cell.scale;
        p.destinations[i] = D2D1::RectF(x - width / 2, y - width * .35f, x + width / 2, y + width * .65f);
        unsigned row = ripple ? 1 : 0;
        if (gradientEnd) {
            const float phase = .65f + .36f * cell.x + .21f * cell.z + gradientPhase;
            const float wrapped = phase - std::floor(phase);
            const float ramp = std::abs(2 * wrapped - 1);
            const float hue = hueOffset ? wrapped : ramp * ramp * (3 - 2 * ramp);
            shade = unsigned(hue * (kShades - 1) + .5f);
            row = 3 + unsigned(std::min(1.f, light + .50f * crest) * (kLightLevels - 1) + .5f);
        }
        p.sources[i] = D2D1::RectU(shade * kTile, row * kTile, (shade + 1) * kTile, (row + 1) * kTile);
        p.opacity[i] = std::clamp(cell.edge * (.18f + .69f * fold + .62f * cell.core + crest), 0.f, 1.f);
        if (cell.grain > .82f && (crest > .18f || light > .74f)) {
            const unsigned col = crest > .18f ? 1 : 0;
            const float intensity = col ? crest : (light - .70f) * 2.5f;
            const float radius = (4.5f + 6 * intensity) * cell.scale;
            p.destinations[used] = D2D1::RectF(x - radius, y - radius, x + radius, y + radius);
            p.sources[used] = D2D1::RectU(col * kTile, 2 * kTile, (col + 1) * kTile, 3 * kTile);
            p.opacity[used++] = std::clamp(intensity * cell.edge * .62f, 0.f, 1.f);
        } else if (cell.grain > .973f) {
            const float drift = .5f + .5f * (cell.sinB * b + cell.cosB * a);
            const float lift = (3 + 11 * drift + 8 * level) * cell.scale;
            const float size = (1.0f + 1.4f * drift) * cell.scale;
            p.destinations[used] = D2D1::RectF(x - size, y - lift - size * .6f, x + size, y - lift + size * .6f);
            p.sources[used] = D2D1::RectU((kShades - 4) * kTile, 0, (kShades - 3) * kTile, kTile);
            const float shimmer = rhythm ? rhythm->pulse[2] : 0.f;
            p.opacity[used++] = std::min(1.f, .20f + .60f * drift + .40f * shimmer) * cell.edge;
        }
    }
    canvas.sprites(p.tiles.bitmap(), std::span(p.destinations).first(used), std::span(p.sources).first(used), {},
                   cybercanvas::ImageSampling::Smooth, std::span(p.opacity).first(used));
}
}  // namespace musicspectrum
