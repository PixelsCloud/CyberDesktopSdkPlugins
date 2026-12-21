#include "plugins/luminous-fibers/Renderer.h"

#include <CyberCanvas/Native.h>
#include <CyberCanvas/Path.h>
#include <CyberCanvas/Sprites.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "plugins/luminous-fibers/Model.h"

namespace luminousfibers {
namespace {
uint32_t opacity(uint32_t color, double alpha) {
    return (color & 0xFFFFFF00u) | uint32_t(std::lround((color & 255u) * std::clamp(alpha, 0., 1.)));
}

}  // namespace

cdsdk::WidgetAppearance palette(std::string_view theme) {
    auto result = cdsdk::widgetThemePalette(theme != "light");
    result.shadow = false;
    result.gradient = true;
    if (theme == "light") {
        result.surface = 0xF3F8FCFF;
        result.gradientEnd = 0xE8F1FAFF;
        result.accent = 0x2176B8FF;
        result.secondary = 0xB36B1BFF;
        result.foreground = 0x355E89FF;
    } else if (theme == "color") {
        result.surface = 0x0B172EFF;
        result.gradientEnd = 0x1A102DFF;
        result.accent = 0x35CEDBFF;
        result.secondary = 0xFFC268FF;
        result.foreground = 0xE5F8FFFF;
    } else {
        result.surface = 0x030B20FF;
        result.gradientEnd = 0x010617FF;
        result.accent = 0x32B8F2FF;
        result.secondary = 0xFFC45EFF;
        result.foreground = 0xEAF8FFFF;
    }
    return result;
}

struct Renderer::Impl {
    cdsdk::Canvas canvas;
    cybercanvas::SpriteAtlas atlas;
    cybercanvas::SpriteList sprites;
    cdsdk::WidgetAppearance style = palette("dark");
    std::array<uint32_t, 6> colors{};
    // At most three routes per strand, shared across DPI and color changes.
    using Path = cybercanvas::ComPtr<ID2D1PathGeometry>;
    std::array<std::array<Path, 3>, kFibers> curves;
    ID2D1PathGeometry* visibleRoute(const Fiber& fiber, size_t index, double density);
    std::array<cybercanvas::ComPtr<ID2D1LinearGradientBrush>, 6> reveals;
    cybercanvas::ComPtr<ID2D1RenderTarget> revealTarget;
    uint64_t revealRevision = 0;
    cybercanvas::ComPtr<ID2D1Factory> curveFactory;
    cybercanvas::ComPtr<ID2D1StrokeStyle1> stroke;
    uint64_t revision = 0;
    double glow = 1;
    void prepare(unsigned cell);
    void geometry();
    void revealBrushes();
};

void Renderer::Impl::revealBrushes() {
    if (revealTarget.Get() == canvas.target.Get() && revealRevision == revision) {
        return;
    }
    for (size_t i = 0; i < colors.size(); ++i) {
        const D2D1_GRADIENT_STOP stops[]{{0, cdsdk::color(opacity(colors[i], 0))}, {1, cdsdk::color(colors[i])}};
        cybercanvas::ComPtr<ID2D1GradientStopCollection> collection;
        cdsdk::require(canvas.target->CreateGradientStopCollection(stops, 2, &collection));
        reveals[i].Reset();
        cdsdk::require(canvas.target->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 1)), collection.Get(),
            &reveals[i]));
    }
    revealTarget = canvas.target;
    revealRevision = revision;
}

void Renderer::Impl::prepare(unsigned cell) {
    atlas.prepare(canvas, {cell * 6, cell, 1}, revision, [&](cybercanvas::Canvas& layer) {
        for (size_t i = 0; i < colors.size(); ++i) {
            const double x = double(i * cell), c = double(cell);
            const auto center = cybercanvas::Point{x + c * .5, c * .5};
            const auto white = cdsdk::mixColor(colors[i], style.foreground, .85);
            const D2D1_GRADIENT_STOP stops[]{{0, cdsdk::color(white)},
                                             {.15f, cdsdk::color(white)},
                                             {.25f, cdsdk::color(colors[i])},
                                             {.42f, cdsdk::color(opacity(colors[i], .40))},
                                             {.70f, cdsdk::color(opacity(colors[i], .10))},
                                             {1, cdsdk::color(opacity(colors[i], 0))}};
            const auto brush = layer.radialGradient(center, {c * .4, c * .4}, stops);
            layer.target->FillEllipse(
                D2D1::Ellipse(D2D1::Point2F(float(center.x), float(center.y)), float(c * .4), float(c * .4)),
                brush.Get());
        }
    });
}

void Renderer::Impl::geometry() {
    if (curveFactory.Get() == canvas.factory.Get()) {
        return;
    }
    cybercanvas::ComPtr<ID2D1Factory1> factory;
    cdsdk::require(canvas.factory.As(&factory));
    D2D1_STROKE_STYLE_PROPERTIES1 properties{};
    properties.startCap = properties.endCap = D2D1_CAP_STYLE_ROUND;
    properties.lineJoin = D2D1_LINE_JOIN_ROUND;
    properties.miterLimit = 10;
    properties.transformType = D2D1_STROKE_TRANSFORM_TYPE_FIXED;
    cdsdk::require(factory->CreateStrokeStyle(properties, nullptr, 0, &stroke));
    curves = {};
    curveFactory = canvas.factory;
}

ID2D1PathGeometry* Renderer::Impl::visibleRoute(const Fiber& fiber, size_t index, double density) {
    // Every cubic control point advances monotonically upward. Above the
    // gradient tip the brush is transparent. Keep the complete last visible
    // cubic, its round cap and a two-device-pixel antialiasing margin.
    constexpr std::array<size_t, 3> ends{3, 6, kCurveSections};
    static_assert(kCurveSections == 8);
    const auto& p = fiber.curve;
    const double limit = fiber.tip.y - (fiber.width + 1.6) * .5 - 2. / density;
    size_t slot = 0;
    while (slot + 1 < ends.size() && p[3 * ends[slot]].y > limit) {
        ++slot;
    }
    auto& cached = curves[index][slot];
    if (!cached) {
        cybercanvas::Path path(canvas.factory.Get());
        path.moveTo(p[0], false);
        for (size_t j = 1; j < ends[slot] * 3; j += 3) {
            path.cubicTo(p[j], p[j + 1], p[j + 2]);
        }
        path.finish();
        cached = path.geometry(canvas.factory.Get());
    }
    return cached.Get();
}

Renderer::Renderer() : impl_(std::make_unique<Impl>()) {
    configure(palette("dark"));
}

Renderer::~Renderer() = default;

void Renderer::bind(const CdCreateContext& context) {
    impl_->canvas.bindGpu(context, true);
}

void Renderer::configure(const cdsdk::WidgetAppearance& appearance, double glow, bool colored) {
    auto& p = *impl_;
    const auto base = appearance.accent;
    const std::array<uint32_t, 6> colors{base,
                                         cdsdk::mixColor(base, appearance.foreground, .08),
                                         cdsdk::mixColor(base, 0x4CB6CEFF, .35),
                                         colored ? appearance.secondary : base,
                                         colored ? cdsdk::mixColor(appearance.secondary, 0xEA9FB0FF, .52) : base,
                                         appearance.foreground};
    if (colors != p.colors) {
        p.colors = colors;
        ++p.revision;
    }
    p.style = appearance;
    p.glow = std::clamp(glow, .25, 1.5);
}

bool Renderer::render(const Frame& fibers, const CdFrame& frame, CdRect safe) {
    auto& p = *impl_;
    if (!p.canvas.valid(frame)) {
        return false;
    }
    const double width = frame.width / frame.device_pixel_ratio, height = frame.height / frame.device_pixel_ratio;
    const double left = std::max(6., std::isfinite(safe.x) ? safe.x : 6.);
    const double top = std::max(6., std::isfinite(safe.y) ? safe.y : 6.);
    const double right =
        safe.width > 0 && std::isfinite(safe.width) ? std::min(width - 6, safe.x + safe.width) : width - 6;
    const double bottom =
        safe.height > 0 && std::isfinite(safe.height) ? std::min(height - 6, safe.y + safe.height) : height - 6;
    safe = {left, top, std::max(0., right - left), std::max(0., bottom - top)};
    try {
        auto scope = p.canvas.frame(frame, safe);
        if (safe.width >= 24 && safe.height >= 24) {
            const double unit = std::min(safe.width / 628, safe.height / 388);
            const double ox = (safe.width - 628 * unit) * .5 - 6 * unit;
            const double oy = (safe.height - 388 * unit) * .5 - 6 * unit;
            cdsdk::widgetBackground(p.canvas, p.style, {0, 0, safe.width, safe.height});
            const unsigned cell = std::clamp(unsigned(std::ceil(32 * unit * frame.device_pixel_ratio)), 16u, 256u);
            p.prepare(cell);
            p.geometry();
            p.revealBrushes();
            p.sprites.begin(p.canvas);
            D2D1::Matrix3x2F original;
            p.canvas.target->GetTransform(&original);
            p.canvas.saved([&] {
                const D2D1::Matrix3x2F pose(float(unit), 0, 0, float(unit), float(ox), float(oy));
                p.canvas.target->SetTransform(pose * original);
                for (size_t i = 0; i < kFibers; ++i) {
                    const auto& fiber = fibers.fibers[i];
                    const unsigned tint = fiber.tint % p.colors.size();
                    const auto tip = fiber.tip;
                    const auto route = p.visibleRoute(fiber, i, unit * frame.device_pixel_ratio);
                    // A clamped brush reveals the retained route upward. Reuse
                    // six brushes instead of pushing 252 separate clip layers.
                    auto& brush = p.reveals[tint];
                    brush->SetStartPoint(D2D1::Point2F(0, float(tip.y)));
                    brush->SetEndPoint(D2D1::Point2F(0, float(tip.y + .5)));
                    const double alpha = std::clamp(
                        (.78 + .16 * fiber.energy + .10 * fiber.light) * (.76 + .24 * fiber.depth) * fiber.visibility,
                        0., 1.);
                    brush->SetOpacity(float(alpha * .18 * p.glow));
                    p.canvas.target->DrawGeometry(route, brush.Get(), float((fiber.width + 1.6) * unit),
                                                  p.stroke.Get());
                    brush->SetOpacity(float(alpha));
                    p.canvas.target->DrawGeometry(route, brush.Get(), float(fiber.width * unit), p.stroke.Get());
                    const double size = 16 * fiber.tipScale * unit;
                    const double light =
                        (.60 + .30 * fiber.energy + .50 * fiber.light) * (.65 + .35 * fiber.depth) * fiber.visibility;
                    p.sprites.add({ox + tip.x * unit - size / 2, oy + tip.y * unit - size / 2, size, size},
                                  {tint * cell, 0, (tint + 1) * cell, cell}, D2D1::Matrix3x2F::Identity(),
                                  float(std::clamp(light * p.glow, 0., 1.)));
                }
            });
            p.sprites.flush(p.canvas, p.atlas.bitmap());
        }
        scope.finish();
        return true;
    } catch (...) {
        return false;
    }
}

bool Renderer::save(const std::wstring& filename, const CdFrame& frame) {
    return impl_->canvas.save(filename, frame);
}
}  // namespace luminousfibers
