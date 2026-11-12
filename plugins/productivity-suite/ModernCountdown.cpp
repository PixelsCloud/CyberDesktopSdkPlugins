#include "plugins/productivity-suite/ModernCountdown.h"

#include <CyberCanvas/DesktopWidgets.h>
#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/Language.h>
#include <sdk/Typography.h>

#include <algorithm>
#include <cstdint>
#include <string>

#include "plugins/productivity-suite/Productivity.h"

namespace productivity {
namespace {
void label(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& value, double size,
           cybercanvas::Rect area, uint32_t color, bool bold = false) {
    auto font = cdsdk::textStyle(fonts, size, false);
    if (bold) {
        font.weight = cybercanvas::FontWeight::SemiBold;
    }
    cybercanvas::Label item{area, cdsdk::displayText(value), font, color};
    item.fit = true;
    item.minimumSize = 9;
    item.draw(canvas);
}

void readout(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const Data& data, bool english, bool wide,
             const ModernCountdownLayout& layout, const cdsdk::WidgetAppearance& appearance) {
    const auto& area = layout.readout;
    const double s = layout.scale, gap = 8 * s;
    const auto unit =
        cdsdk::displayText(data.days < 0 ? (english ? L"days ago" : L"天前") : (english ? L"days left" : L"天后"));
    auto unitFont = cdsdk::textStyle(fonts, 13 * s, false);
    const auto unitInk = canvas.measureTextInk(unit, unitFont);
    auto value = std::to_wstring(data.days);
    if (data.days < 0) {
        value.erase(0, 1);
    }
    auto font = cdsdk::textStyle(fonts, (wide ? 44 : 36) * s, false);
    font.weight = cybercanvas::FontWeight::SemiBold;
    font.tabularFigures = true;
    const double numberWidth = std::max(1., area.width - unitInk.width - gap);
    const auto natural = canvas.measureTextInk(value, font);
    const bool stacked = font.size * std::min(1., numberWidth / std::max(1., natural.width)) < 18 * s;
    auto number = canvas.fitTextInk(value, font,
                                    {area.x, area.y, stacked ? area.width : numberWidth,
                                     stacked ? std::max(1., area.height - unitInk.height - 6 * s) : area.height});
    const double shift = (area.width - number.bounds.width - (stacked ? 0 : gap + unitInk.width)) / 2;
    const double shiftY =
        stacked ? area.y + (area.height - number.bounds.height - unitInk.height - 6 * s) / 2 - number.bounds.y : 0;
    number.origin.x += shift;
    number.bounds.x += shift;
    number.origin.y += shiftY;
    number.bounds.y += shiftY;
    canvas.ink(appearance.accent);
    canvas.target->DrawTextLayout(D2D1::Point2F(float(number.origin.x), float(number.origin.y)), number.layout.Get(),
                                  canvas.brush.Get());
    const auto unitLayout = canvas.nativeTextLayout(unit, unitFont, {1000, 1000});
    const double unitX =
        stacked ? area.x + (area.width - unitInk.width) / 2 : number.bounds.x + number.bounds.width + gap;
    const double unitY = stacked ? number.bounds.y + number.bounds.height + 6 * s
                                 : number.bounds.y + number.bounds.height - unitInk.height;
    canvas.ink(appearance.secondary);
    canvas.target->DrawTextLayout(D2D1::Point2F(float(unitX - unitInk.x), float(unitY - unitInk.y)), unitLayout.Get(),
                                  canvas.brush.Get());
}
}  // namespace

ModernCountdownLayout modernCountdownLayout(bool wide, double width, double height) {
    ModernCountdownLayout layout;
    const double s = std::clamp(std::min(width / (wide ? 308 : 148), height / 88), .5, 2.);
    layout.scale = s;
    if (wide) {
        layout.readout = {14 * s, 10 * s, 88 * s, height - 20 * s};
        layout.separator = 114 * s;
        layout.icon = {132 * s, 19 * s, 16 * s, 16 * s};
        layout.title = {154 * s, 14 * s, width - 170 * s, 24 * s};
        layout.date = {154 * s, height - 38 * s, width - 170 * s, 22 * s};
    } else {
        layout.icon = {12 * s, 10 * s, 14 * s, 18 * s};
        layout.title = {32 * s, 9 * s, width - 44 * s, 21 * s};
        layout.readout = {12 * s, 34 * s, width - 24 * s, height - 46 * s};
    }
    return layout;
}

void paintModernCountdown(cdsdk::Canvas& canvas, cdsdk::Controls& controls, const cdsdk::WindowsFonts& fonts,
                          const cdsdk::Settings& settings, const Data& data, bool wide, double width, double height) {
    const auto appearance = cdsdk::widgetAppearance(settings);
    const auto layout = modernCountdownLayout(wide, width, height);
    const auto s = layout.scale;
    const auto base = cdsdk::mixColor(appearance.surface, appearance.gradientEnd, appearance.gradient ? .5 : 0);
    const auto divider = cdsdk::mixColor(base, appearance.foreground, .12);
    cdsdk::widgetBackground(canvas, appearance, {0, 0, width, height});
    if (appearance.background) {
        canvas.strokeBox({.4, .4, width - .8, height - .8}, appearance.radius, divider, {.width = .65});
    }
    controls.icons.paint(canvas, layout.icon, "calendar-days", appearance.accent);
    label(canvas, fonts, productivity::wide(settings.at("title").text), (wide ? 16 : 13) * s, layout.title,
          appearance.foreground, true);
    if (wide) {
        canvas.line(layout.separator, 17 * s, layout.separator, height - 17 * s, divider, .8);
        label(canvas, fonts, productivity::wide(settings.at("date").text), 14 * s, layout.date, appearance.secondary);
    }
    readout(canvas, fonts, data, settings.at("language").text == "en", wide, layout, appearance);
}

}  // namespace productivity
