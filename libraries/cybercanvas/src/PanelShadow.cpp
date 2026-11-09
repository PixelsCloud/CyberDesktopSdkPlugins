#include "CyberCanvas/PanelShadow.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>

#include "CyberCanvas/Layout.h"
#include "CyberCanvas/Native.h"

namespace cybercanvas {
namespace {
constexpr double kFeather = 5;
constexpr double kSigma = 1.5;

D2D1_RECT_F rectangle(double left, double top, double right, double bottom) {
    return D2D1::RectF(float(left), float(top), float(right), float(bottom));
}
}  // namespace

struct PanelShadow::Impl {
    ComPtr<ID2D1RenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> solid;
    std::array<ComPtr<ID2D1LinearGradientBrush>, 4> edges;
    std::array<ComPtr<ID2D1RadialGradientBrush>, 4> corners;
    double width = 0, height = 0, radius = 0;
    uint32_t rgba = 0;

    void build(ID2D1RenderTarget& output, double w, double h, double r, uint32_t ink) {
        // Build transactionally so a failed target/resource switch can recover.
        Impl next;
        next.target = &output;
        next.width = w;
        next.height = h;
        next.radius = r;
        next.rgba = ink;
        const auto tint = color(ink);
        require(output.CreateSolidColorBrush(tint, next.solid.GetAddressOf()));
        std::array<D2D1_GRADIENT_STOP, 17> stops{};
        const double extent = r + kFeather;
        for (size_t i = 0; i < stops.size(); ++i) {
            const double distance = i == 0 ? -r : std::max(-r, -kFeather + (i - 1) * 2 * kFeather / 15.);
            const double position = (distance + r) / extent;
            auto shade = tint;
            shade.a *= float(.5 * std::erfc(distance / (kSigma * std::sqrt(2.))));
            if (i + 1 == stops.size()) {
                shade.a = 0;
            }
            stops[i] = {float(position), shade};
        }
        ComPtr<ID2D1GradientStopCollection> collection;
        require(output.CreateGradientStopCollection(stops.data(), UINT32(stops.size()), D2D1_GAMMA_1_0,
                                                    D2D1_EXTEND_MODE_CLAMP, collection.GetAddressOf()));
        const std::array<Point, 4> centers{{{r, r}, {w - r, r}, {w - r, h - r}, {r, h - r}}};
        const std::array<Point, 4> starts{{{0, r}, {w - r, 0}, {0, h - r}, {r, 0}}};
        const std::array<Point, 4> ends{{{0, -kFeather}, {w + kFeather, 0}, {0, h + kFeather}, {-kFeather, 0}}};
        for (size_t i = 0; i < centers.size(); ++i) {
            require(output.CreateRadialGradientBrush(
                D2D1::RadialGradientBrushProperties(D2D1::Point2F(float(centers[i].x), float(centers[i].y)),
                                                    D2D1::Point2F(0, 0), float(extent), float(extent)),
                collection.Get(), next.corners[i].GetAddressOf()));
            require(output.CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(float(starts[i].x), float(starts[i].y)),
                                                    D2D1::Point2F(float(ends[i].x), float(ends[i].y))),
                collection.Get(), next.edges[i].GetAddressOf()));
        }
        *this = std::move(next);
    }
};

PanelShadow::PanelShadow() : impl_(std::make_unique<Impl>()) {}

PanelShadow::~PanelShadow() = default;

bool PanelShadow::draw(ID2D1RenderTarget& target, Rect area, double radius, uint32_t rgba) {
    detail::layoutRect(area);
    if (!std::isfinite(radius) || radius < 0) {
        throw std::invalid_argument("Invalid panel shadow radius");
    }
    if (area.width <= 0 || area.height <= 0 || !(rgba & 255)) {
        return false;
    }
    const double w = area.width, h = area.height, r = std::min(radius, std::min(w, h) * .5);
    auto& cache = *impl_;
    const bool rebuild = cache.target.Get() != &target || cache.width != w || cache.height != h || cache.radius != r ||
                         cache.rgba != rgba;
    if (rebuild) {
        cache.build(target, w, h, r, rgba);
    }
    D2D1::Matrix3x2F transform;
    target.GetTransform(&transform);
    const auto antialias = target.GetAntialiasMode();
    target.SetTransform(D2D1::Matrix3x2F::Translation(float(area.x), float(area.y + 1)) * transform);
    // Disjoint slices share exact pixel coverage, including fractional DPI.
    target.SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    target.FillRectangle(rectangle(r, r, w - r, h - r), cache.solid.Get());
    const std::array<D2D1_RECT_F, 4> edges{{rectangle(r, -kFeather, w - r, r), rectangle(w - r, r, w + kFeather, h - r),
                                            rectangle(r, h - r, w - r, h + kFeather),
                                            rectangle(-kFeather, r, r, h - r)}};
    const std::array<D2D1_RECT_F, 4> corners{
        {rectangle(-kFeather, -kFeather, r, r), rectangle(w - r, -kFeather, w + kFeather, r),
         rectangle(w - r, h - r, w + kFeather, h + kFeather), rectangle(-kFeather, h - r, r, h + kFeather)}};
    for (size_t i = 0; i < edges.size(); ++i) {
        target.FillRectangle(edges[i], cache.edges[i].Get());
        target.FillRectangle(corners[i], cache.corners[i].Get());
    }
    target.SetAntialiasMode(antialias);
    target.SetTransform(transform);
    return rebuild;
}

void PanelShadow::reset() noexcept {
    impl_->target.Reset();
    impl_->solid.Reset();
    for (auto& brush : impl_->edges) {
        brush.Reset();
    }
    for (auto& brush : impl_->corners) {
        brush.Reset();
    }
}
}  // namespace cybercanvas
