#include "plugins/widget-suite/PlayerArtwork.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace widgetplugin {
namespace {
constexpr double kMargin = 6.25;
constexpr double kWideRecordDiameter = 324;
constexpr cybercanvas::Point kArmPivot{131.5, 91};

struct PlayerSkin {
    cybercanvas::Size size;
    cybercanvas::Rect record, title, timeline;
    std::array<cybercanvas::Rect, 3> buttons;
    double titleSize;
    cybercanvas::Point bearing;
};

const PlayerSkin& skinFor(Spec spec) {
    // All positions register to the native pixels of the corresponding transparent casing.
    static constexpr PlayerSkin horizontal{{770, 231},
                                           {524, 16, 198, 198},
                                           {59, 43, 387, 56},
                                           {105, 182, 293, 11},
                                           {{{116, 115, 74, 43}, {214, 115, 74, 43}, {313, 115, 74, 43}}},
                                           42,
                                           {}};
    static constexpr PlayerSkin vertical{{346, 470},
                                         {63, 15, 220, 220},
                                         {56, 261, 236, 51},
                                         {74, 407, 202, 10},
                                         {{{58, 332, 67, 44}, {141, 332, 67, 44}, {224, 332, 67, 44}}},
                                         39,
                                         {}};
    static constexpr PlayerSkin wide{{782, 390},
                                     {49, 39, kWideRecordDiameter, kWideRecordDiameter},
                                     {469, 110, 251, 68},
                                     {478, 305, 223, 12},
                                     {{{462, 218, 73, 50}, {552, 218, 74, 50}, {644, 218, 74, 50}}},
                                     40,
                                     {376.5, 92}};
    if (spec.rows == 1) {
        return horizontal;
    }
    return spec.columns == 2 ? vertical : wide;
}

mechanicalart::Stage artworkStage(const PlayerSkin& skin, double width, double height) {
    const auto viewport = cybercanvas::sceneViewport(
        {kMargin, kMargin, std::max(1., width - 2 * kMargin), std::max(1., height - 2 * kMargin)}, skin.size);
    return {viewport.scale, viewport.origin};
}
}  // namespace

PlayerLayout arrangeMechanicalPlayer(Spec spec, double width, double height) {
    const auto& skin = skinFor(spec);
    const auto stage = artworkStage(skin, width, height);
    const auto map = [&](cybercanvas::Rect rect) {
        const auto box = stage.map(rect);
        return CdRect{box.x, box.y, box.width, box.height};
    };

    PlayerLayout layout;
    layout.cover = map(skin.record);
    layout.title = map(skin.title);
    layout.timeline = map(skin.timeline);
    layout.titleSize = float(std::clamp(skin.titleSize * stage.scale, 9.5, 26.));
    for (std::size_t i = 0; i < skin.buttons.size(); ++i) {
        layout.buttons[i] = map(skin.buttons[i]);
    }
    layout.hasTonearm = skin.bearing.x > 0;
    if (layout.hasTonearm) {
        const auto box = stage.map({skin.bearing.x, skin.bearing.y, 0, 0});
        layout.tonearmPivot = {box.x, box.y};
    }
    return layout;
}

bool drawPlayerArtwork(cybercanvas::Canvas& canvas, mechanicalart::Artwork& artwork, Spec spec, double width,
                       double height) {
    const auto& skin = skinFor(spec);
    const auto stage = artworkStage(skin, width, height);
    const auto bounds = stage.map({0, 0, skin.size.width, skin.size.height});
    const auto image = artwork.material(canvas, "body", std::max(bounds.width, bounds.height));
    if (!image) {
        return false;
    }
    canvas.image(*image, bounds, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
    return true;
}

mechanicalart::Stage playerTonearmStage(const PlayerLayout& layout) {
    const double scale = layout.cover.width / kWideRecordDiameter;
    return {scale, {layout.tonearmPivot.x - kArmPivot.x * scale, layout.tonearmPivot.y - kArmPivot.y * scale}};
}

TonearmPose tonearmPose(double progress) {
    constexpr cybercanvas::Point contact{60.5, 311.5};
    const double fraction = std::isfinite(progress) ? std::clamp(progress, 0., 1.) : 0;
    const double rotation = std::lerp(-1.5, 1.5, fraction);
    const double radians = rotation * std::numbers::pi / 180;
    const double dx = contact.x - kArmPivot.x, dy = contact.y - kArmPivot.y;
    return {kArmPivot,
            {kArmPivot.x + dx * std::cos(radians) - dy * std::sin(radians),
             kArmPivot.y + dx * std::sin(radians) + dy * std::cos(radians)},
            std::hypot(dx, dy),
            rotation};
}

cybercanvas::Canvas::InkText playerTitleInk(cybercanvas::Canvas& canvas, const std::wstring& title,
                                            const PlayerLayout& layout) {
    cybercanvas::TextStyle style;
    style.family = L"Microsoft YaHei UI";
    style.size = layout.titleSize;
    style.weight = cybercanvas::FontWeight::SemiBold;
    style.align = cybercanvas::TextAlign::Center;
    style.vertical = cybercanvas::VerticalAlign::Top;
    style.wrap = false;
    style.ellipsis = true;
    const cybercanvas::Size available{layout.title.width, std::max(layout.title.height, double(style.size) * 3)};
    auto ink = canvas.measureTextInk(title, style, available);
    if (ink.height > layout.title.height) {
        style.size = float(style.size * layout.title.height / ink.height * .98);
        ink = canvas.measureTextInk(title, style, available);
    }
    const cybercanvas::Point origin{layout.title.x, layout.title.y + (layout.title.height - ink.height) * .5 - ink.y};
    return {canvas.nativeTextLayout(title, style, available),
            origin,
            {origin.x + ink.x, origin.y + ink.y, ink.width, ink.height}};
}
}  // namespace widgetplugin
