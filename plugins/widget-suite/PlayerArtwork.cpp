#include "plugins/widget-suite/PlayerArtwork.h"

namespace widgetplugin {
mechanicalart::Stage playerArtworkStage(Spec spec, double width, double height) {
    const cybercanvas::Rect available{3.5, 3.5, width - 7, height - 7};
    if (spec.rows == 2 && spec.columns == 4) {
        return mechanicalart::fitFrame(available, {35.5, 75.3, 941.8, 485.8}, {}, {300, 312}, 500);
    }
    return spec.rows == 1 ? mechanicalart::fitFrame(available, {19.7, 6.1, 965.1, 321.2}, {565, 580})
                          : mechanicalart::fitFrame(available, {54, 22.7, 892, 1193.2});
}

mechanicalart::Stage playerTonearmStage(const PlayerLayout& layout) {
    const double scale = layout.cover.width / 402;
    return {scale, {layout.tonearmPivot.x - 553 * scale, layout.tonearmPivot.y - 130 * scale}};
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
