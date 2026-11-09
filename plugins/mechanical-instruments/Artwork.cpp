#include "plugins/mechanical-instruments/Artwork.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace mechanicalart {
namespace {
double coordinate(double value, Point band, double extra) {
    return value + (band.y > band.x ? extra * std::clamp((value - band.x) / (band.y - band.x), 0., 1.) : 0);
}
}  // namespace

void Stage::drawImpl(Canvas& canvas, void* context, void (*paint)(void*)) const {
    canvas.saved([&] {
        canvas.translate(origin.x, origin.y);
        canvas.scale(scale, scale);
        paint(context);
    });
}

Rect Stage::local(Rect r) const {
    if (rigidColumn > 0 && r.x + r.width <= rigidColumn) {
        return {r.x, r.y + expansion.height / 2, r.width, r.height};
    }
    const double x = coordinate(r.x, horizontalBand, expansion.width);
    const auto vertical = [&](double y) {
        if (verticalBand2.y > verticalBand2.x) {
            return coordinate(coordinate(y, verticalBand2, expansion.height / 2), verticalBand, expansion.height / 2);
        }
        return coordinate(y, verticalBand, expansion.height);
    };
    const double y = vertical(r.y);
    return {x, y, coordinate(r.x + r.width, horizontalBand, expansion.width) - x, vertical(r.y + r.height) - y};
}

auto Stage::map(Rect r) const -> Rect {
    return place(local(r));
}

Rect Stage::place(Rect r) const {
    return {origin.x + r.x * scale, origin.y + r.y * scale, r.width * scale, r.height * scale};
}

Stage fitFrame(Rect available, Rect visible, Point horizontalBand, Point verticalBand, double rigidColumn) {
    Stage result;
    result.scale = std::max(.001, std::min(available.width / visible.width, available.height / visible.height));
    result.available = available;
    result.visible = visible;
    result.horizontalBand = horizontalBand;
    result.verticalBand = verticalBand;
    result.rigidColumn = rigidColumn;
    result.expansion = {
        horizontalBand.y > horizontalBand.x ? std::max(0., available.width / result.scale - visible.width) : 0,
        verticalBand.y > verticalBand.x ? std::max(0., available.height / result.scale - visible.height) : 0};
    result.origin = {available.x + (available.width - (visible.width + result.expansion.width) * result.scale) / 2 -
                         visible.x * result.scale,
                     available.y + (available.height - (visible.height + result.expansion.height) * result.scale) / 2 -
                         visible.y * result.scale};
    return result;
}

void mounting(Canvas& c, const Stage& stage, Rect device, Rect available, Mount kind) {
    const double unit = 1 / stage.scale;
    const Rect limits{(available.x - stage.origin.x) * unit, (available.y - stage.origin.y) * unit,
                      available.width * unit, available.height * unit};
    const double cx = limits.x + limits.width / 2, cy = device.y + device.height / 2;
    const double bottom = limits.y + limits.height;
    const auto rail = [&](Point from, Point to, double width) {
        c.line(from.x, from.y, to.x, to.y, 0x404b4fff, width * unit);
        c.line(from.x - .35 * unit, from.y - .4 * unit, to.x - .35 * unit, to.y - .4 * unit, 0xc3cccbff,
               width * .48 * unit);
    };
    const double canopy = limits.width * (kind == Mount::Weather ? .82 : kind == Mount::Counter ? .35 : .43);
    const double thickness = (kind == Mount::Fan ? 3.5 : 3.) * unit;
    const double topEnd = device.y + std::min(device.height * .1, 5 * unit);
    for (double x : {cx - canopy * .4, cx + canopy * .4}) {
        rail({x, limits.y + thickness / 2}, {x, topEnd}, 2.2);
    }
    c.gradientBox({cx - canopy / 2, limits.y, canopy, thickness}, unit, 0xc7cecbff, 0x4e595bff);
    c.line(cx - canopy * .42, limits.y + thickness * .75, cx + canopy * .42, limits.y + thickness * .75, 0xe8c57a99,
           .65 * unit);
    const double foot = limits.width * (kind == Mount::Weather ? .82 : kind == Mount::Fan ? .62 : .55);
    for (double sign : {-1., 1.}) {
        rail({cx + sign * device.width * .15, device.y + device.height - 4 * unit},
             {cx + sign * foot * .35, bottom - 1.5 * unit}, kind == Mount::Fan ? 3.5 : 2.4);
    }
    c.gradientBox({cx - foot / 2, bottom - 3 * unit, foot, 3 * unit}, unit, 0xbfc7c3ff, 0x4a5558ff);
    for (bool right : {false, true}) {
        const double x = right ? device.x + device.width - unit : limits.x;
        const double end = right ? limits.x + limits.width : device.x + unit;
        if (end - x <= 2 * unit) {
            continue;
        }
        const double h = std::min(14 * unit, limits.height * .3);
        c.gradientBox({x, cy - h / 2, end - x, h}, 2 * unit, 0xc7cecbff, 0x434e52ff);
        const double bolt = right ? end - 3 * unit : x + 3 * unit;
        c.oval(bolt, cy, 1.7 * unit, 1.7 * unit, 0x51422cff);
        c.oval(bolt - .2 * unit, cy - .2 * unit, 1.2 * unit, 1.2 * unit, kBrass);
        c.line(bolt - .6 * unit, cy, bolt + .6 * unit, cy, 0x52472fff, .55 * unit);
    }
}

void Stage::frame(Canvas& canvas, const cybercanvas::ImageData& image, Rect source) const {
    if (expansion.width < .001 && expansion.height < .001) {
        canvas.image(image, source, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
        return;
    }
    const auto positions = [](double first, double last, Point band, Point second = {}) {
        return std::array{first,
                          band.y > band.x ? std::clamp(band.x, first, last) : last,
                          band.y > band.x ? std::clamp(band.y, first, last) : last,
                          second.y > second.x ? std::clamp(second.x, first, last) : last,
                          second.y > second.x ? std::clamp(second.y, first, last) : last,
                          last};
    };
    const auto xs = positions(rigidColumn > 0 ? rigidColumn : source.x, source.x + source.width, horizontalBand);
    const auto ys = positions(source.y, source.y + source.height, verticalBand, verticalBand2);
    if (rigidColumn > 0) {
        const Rect target{source.x, source.y + expansion.height / 2, rigidColumn - source.x, source.height};
        canvas.clipped(target, [&] {
            canvas.image(image, {source.x, target.y, source.width, source.height},
                         {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
        });
    }
    for (size_t row = 0; row + 1 < ys.size(); ++row) {
        for (size_t column = 0; column + 1 < xs.size(); ++column) {
            const Rect piece{xs[column], ys[row], xs[column + 1] - xs[column], ys[row + 1] - ys[row]};
            if (piece.width <= 0 || piece.height <= 0) {
                continue;
            }
            const auto target = local(piece);
            const double sx = target.width / piece.width, sy = target.height / piece.height;
            canvas.clipped(target, [&] {
                canvas.image(image,
                             {target.x + (source.x - piece.x) * sx, target.y + (source.y - piece.y) * sy,
                              source.width * sx, source.height * sy},
                             {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
            });
        }
    }
    if (rigidColumn > 0) {
        const auto edge = visible.width > 0 ? visible : source;
        canvas.gradientBox({rigidColumn - 3, edge.y + 4, 6, edge.height + expansion.height - 8}, 2, 0xc2cac9ff,
                           0x444f53ff);
    }
}

Stage arrange(Kind kind, double width, double height) {
    const Rect artwork = kind == Kind::Timer    ? Rect{106, 10, 783, 988}
                         : kind == Kind::Disk   ? Rect{39, 25, 900, 960}
                         : kind == Kind::Player ? Rect{30, 70, 952, 495}
                                                : Rect{23, 78, 953, 483};
    return fitFrame({3.5, 3.5, width - 7, height - 7}, artwork);
}

Rect timerButton(unsigned index) {
    return {index ? 605. : 230., 805, 158, 158};
}

Rect playerButton(unsigned index) {
    constexpr double centers[]{587, 720, 854};
    return {centers[std::min(index, 2u)] - 52, 317, 104, 104};
}

void text(Canvas& c, const std::wstring& value, Rect bounds, double size, uint32_t color, bool bold) {
    if (value.empty() || bounds.width <= 0 || bounds.height <= 0) {
        return;
    }
    cybercanvas::TextStyle style;
    style.family = L"Microsoft YaHei UI";
    style.size = size;
    style.weight = bold ? cybercanvas::FontWeight::SemiBold : cybercanvas::FontWeight::Normal;
    style.align = cybercanvas::TextAlign::Center;
    style.vertical = cybercanvas::VerticalAlign::Center;
    style.ellipsis = true;
    style.wrap = false;
    style.tabularFigures = true;
    const auto fitted = c.fitTextInk(value, style, bounds);
    c.brush->SetColor(cybercanvas::color(color));
    c.brush->SetOpacity(1);
    c.target->DrawTextLayout(D2D1::Point2F(float(fitted.origin.x), float(fitted.origin.y)), fitted.layout.Get(),
                             c.brush.Get());
}

Point polar(Point center, double radius, double degrees) {
    const double a = degrees * std::numbers::pi / 180;
    return {center.x + radius * std::cos(a), center.y + radius * std::sin(a)};
}

void scale(Canvas& c, Point center, double radius, double maximum, bool ivory, bool full) {
    const auto ink = ivory ? 0x423b2bff : kIvory;
    const unsigned divisions = full ? 60 : 50;
    for (unsigned i = 0; i <= divisions; ++i) {
        if (full && i == divisions) {
            continue;
        }
        const bool major = i % 10 == 0;
        const double angle = full ? -90 + 360. * i / divisions : 140 + 260. * i / divisions;
        const auto a = polar(center, radius, angle);
        const auto b = polar(center, radius * (major ? .88 : .94), angle);
        c.line(a.x, a.y, b.x, b.y, !ivory && i >= divisions * .9 ? 0xc75043ff : ink, major ? 3.2 : 1.6);
        if (major) {
            const auto p = polar(center, radius * .73, angle);
            text(c, std::to_wstring(int(std::lround(maximum * i / divisions))), {p.x - 50, p.y - 30, 100, 60},
                 radius * .15, ink);
        }
    }
}

void needle(Canvas& c, Point center, double length, double degrees, bool valid) {
    c.saved([&] {
        c.translate(center.x, center.y);
        c.rotate(degrees + 90);
        auto hand = c.path();
        // Widen toward the spindle; the outward reading end is always a fine tip.
        hand.moveTo({0, -length}).lineTo({6, 2}).lineTo({4, 19}).lineTo({-4, 19}).lineTo({-6, 2}).close();
        c.saved([&] {
            c.translate(2, 4);
            c.fill(hand, 0x00000090);
        });
        c.masked(hand, [&] {
            c.gradientBox({-9, -length, 18, length + 20}, 0, valid ? 0xffe3a1ff : 0xb4b6acff,
                          valid ? 0x92652dff : 0x616965ff);
        });
        c.line(0, -length * .80, -1, 9, 0xfff0c3c0, .9);
    });
    const double hub = std::min(19., length * .2);
    c.oval(center.x, center.y, hub, hub, 0x805c30ff);
    c.oval(center.x - hub / 19, center.y - hub / 19, hub * 16 / 19, hub * 16 / 19, 0xe2bf78ff);
    c.oval(center.x, center.y, hub * 9 / 19, hub * 9 / 19, 0x66665cff);
    c.oval(center.x - hub / 19, center.y - hub * 2 / 19, hub * 6 / 19, hub * 6 / 19, 0xf1eee1ff);
}

auto Artwork::bind(const CdCreateContext& context) -> void {
    images_.bind(context);
    if (context.plugin_directory && *context.plugin_directory && context.plugin_id &&
        std::string_view(context.plugin_id).find(".mechanical.") != std::string_view::npos) {
        root_ = std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(context.plugin_directory))) /
                "assets" / "mechanical";
    }
}

auto Artwork::pause(bool paused) -> void {
    images_.pause(paused);
}

auto Artwork::onChange(std::function<void()> callback) -> void {
    images_.onChange(std::move(callback));
}

auto Artwork::pending() const -> bool {
    return images_.pending();
}

auto Artwork::poll() -> bool {
    return images_.poll();
}

auto Artwork::material(Canvas& c, const std::string& name, double logicalEdge)
    -> std::shared_ptr<const cybercanvas::ImageData> {
    if (root_.empty()) {
        return {};
    }
    const auto edge = uint32_t(std::clamp(std::ceil(logicalEdge * c.devicePixelRatio()), 16., 2048.));
    images_.set(name, root_ / (name + ".png"), 1, edge);
    images_.poll();
    auto& retained = materials_[name];
    if (const auto next = images_.get(name).image) {
        retained = next;
    }
    return retained;
}

auto Artwork::body(Canvas& c, Kind kind, const Stage& stage) -> bool {
    if (kind == Kind::Disk || kind == Kind::Weather) {
        mounting(c, stage, kind == Kind::Disk ? Rect{39, 25, 900, 960} : Rect{23, 78, 953, 483}, stage.available,
                 kind == Kind::Weather ? Mount::Weather : Mount::Instrument);
    }
    if (!root_.empty()) {
        const auto edge = uint32_t(std::clamp(std::ceil(1000 * stage.scale * c.devicePixelRatio()), 64., 2048.));
        images_.set("body", root_ / "body.png", 0, edge);
        images_.poll();
        if (const auto next = images_.get("body").image) {
            image_ = next;
        }
    }
    if (image_) {
        stage.frame(c, *image_, {0, 0, 1000, 1000. * image_->height() / image_->width()});
        return true;
    }
    // Missing artwork still leaves a readable device rather than a blank tile.
    const bool timer = kind == Kind::Timer;
    if (timer || kind == Kind::Disk) {
        const Point center = timer ? Point{492, 497} : Point{462, 461};
        c.oval(center.x, center.y, timer ? 378 : 380, timer ? 378 : 380, 0x88938dff);
        c.oval(center.x, center.y, timer ? 310 : 315, timer ? 310 : 315, timer ? 0xe9dbafff : 0x151e22ff);
        if (timer) {
            for (unsigned i = 0; i < 2; ++i) {
                const auto b = timerButton(i);
                c.oval(b.x + b.width / 2, b.y + b.height / 2, b.width / 2, b.height / 2, 0xaeb6b1ff);
            }
        } else {
            c.gradientBox({213, 821, 515, 110}, 50, 0x192124ff, 0x070d10ff);
        }
    } else if (kind == Kind::Weather) {
        for (const auto circle : {Rect{100, 130, 330, 330}, Rect{472, 190, 210, 210}, Rect{732, 190, 210, 210}}) {
            c.oval(circle.x + circle.width / 2, circle.y + circle.height / 2, circle.width / 2 + 8,
                   circle.height / 2 + 8, 0x9ba6a0ff);
            c.oval(circle.x + circle.width / 2, circle.y + circle.height / 2, circle.width / 2, circle.height / 2,
                   0x151e22ff);
        }
    }
    return false;
}

auto Artwork::icon(Canvas& c, const Stage& stage, Rect box, Icon symbol, uint32_t color) -> void {
    paintIcon(c, stage.map(box), symbol, color);
}

auto Artwork::paintIcon(Canvas& c, Rect bounds, Icon symbol, uint32_t color) -> void {
    mechanicalart::paintIcon(c, bounds, symbol, color);
}
}  // namespace mechanicalart
