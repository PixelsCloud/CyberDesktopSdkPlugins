#include "plugins/productivity-suite/ModernRss.h"

#include <CyberCanvas/DesktopWidgets.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/Settings.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <cwchar>
#include <iterator>

#include "plugins/productivity-suite/Productivity.h"

namespace productivity {
namespace {
using cybercanvas::Rect;

void text(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& value, Rect area, double size,
          uint32_t color, bool bold = false, bool center = false) {
    auto style = cdsdk::textStyle(fonts, size, center);
    style.ellipsis = true;
    style.tabularFigures = true;
    style.weight = bold ? cybercanvas::FontWeight::SemiBold : cybercanvas::FontWeight::Normal;
    canvas.text(value, style, {area.x, area.y, area.width, area.height}, color);
}

std::wstring padded(size_t number) {
    return (number < 10 ? L"0" : L"") + std::to_wstring(number);
}
}  // namespace

ModernRssLayout modernRssLayout(double width, double height) {
    ModernRssLayout result;
    if (!std::isfinite(width) || !std::isfinite(height) || width < 100 || height < 70) {
        return result;
    }
    const double s = std::min(width / 308, height / 188), pad = 12 * s;
    result.bounds = {0, 0, width, height};
    result.scale = s;
    result.badge = {pad, pad, 26 * s, 26 * s};
    result.status = {width - pad - 66 * s, pad, 66 * s, 26 * s};
    result.source = {pad + 34 * s, pad, result.status.x - pad - 42 * s, 26 * s};
    result.divider = {pad, height - pad - 29 * s, width - 2 * pad, .65 * s};
    result.title = {pad, pad + 39 * s, width - 2 * pad, std::min(64.8 * s, result.divider.y - (pad + 39 * s) - 26 * s)};
    const double bottom = result.divider.y + 7 * s;
    result.next = {width - pad - 22 * s, bottom, 22 * s, 22 * s};
    result.page = {result.next.x - 50 * s, bottom, 46 * s, 22 * s};
    result.previous = {result.page.x - 26 * s, bottom, 22 * s, 22 * s};
    result.read = {pad, bottom, result.previous.x - pad - 12 * s, 22 * s};
    return result;
}

std::wstring rssPublication(const Article& article) {
    if (article.published > 0) {
        const auto timestamp = static_cast<std::time_t>(article.published);
        std::tm local{};
        wchar_t formatted[32]{};
        if (localtime_s(&local, &timestamp) == 0 &&
            std::wcsftime(formatted, std::size(formatted), L"%Y-%m-%d · %H:%M", &local)) {
            return formatted;
        }
    }
    // Keep an unparsed source date instead of inventing a publication time.
    return wide(article.date);
}

void paintModernRss(cdsdk::Canvas& canvas, cdsdk::Controls& controls, const cdsdk::WindowsFonts& fonts,
                    const cdsdk::Settings& settings, const Data& data, const ModernRssLayout& layout) {
    if (layout.bounds.width <= 0) {
        return;
    }
    const auto style = cdsdk::widgetAppearance(settings);
    const double s = layout.scale;
    const bool english = settings.at("language").text == "en";
    const bool available = data.valid && !data.articles.empty();
    const bool dark =
        .2126 * (style.surface >> 24) + .7152 * ((style.surface >> 16) & 255) + .0722 * ((style.surface >> 8) & 255) <
        140;
    const bool bluePaper = !dark && int((style.surface >> 8) & 255) - int(style.surface >> 24) > 12;
    const uint32_t rssColor =
        bluePaper ? style.accent : cdsdk::mixColor(dark ? 0xDCB486FF : 0xBE7B3DFF, style.accent, .12);
    cdsdk::widgetBackground(canvas, style, layout.bounds);
    const auto badge = layout.badge;
    canvas.box(badge.x, badge.y, badge.width, badge.height, 8 * s,
               cdsdk::mixColor(style.surface, rssColor, dark ? .13 : .09));
    controls.icons.paint(canvas, {badge.x + 5 * s, badge.y + 5 * s, 16 * s, 16 * s}, "rss", rssColor);
    text(canvas, fonts, data.source.empty() ? (english ? L"RSS feed" : L"RSS 资讯") : wide(data.source), layout.source,
         12 * s, style.foreground, true);
    const auto state = data.loading  ? (english ? L"Updating" : L"更新中")
                       : data.stale  ? (english ? L"Offline cache" : L"离线缓存")
                       : !data.valid ? (english ? L"Unavailable" : L"暂不可用")
                                     : (english ? L"Auto refresh" : L"自动更新");
    const auto status = layout.status;
    canvas.box(status.x + 2 * s, status.y + 11 * s, 4 * s, 4 * s, 2 * s,
               data.loading || data.stale || !data.valid ? rssColor : 0x91B09DFF);
    text(canvas, fonts, state, {status.x + 11 * s, status.y, status.width - 11 * s, status.height}, 9 * s,
         style.secondary);
    if (available) {
        const size_t index = size_t(std::clamp(data.scroll, 0, int(data.articles.size()) - 1));
        const auto& article = data.articles[index];
        auto titleFont = cdsdk::textStyle(fonts, 16 * s, false);
        titleFont.weight = cybercanvas::FontWeight::SemiBold;
        titleFont.wrap = titleFont.ellipsis = true;
        titleFont.vertical = cybercanvas::VerticalAlign::Top;
        titleFont.lineHeight = 21.6 * s;
        const auto title = layout.title;
        const auto metrics = canvas.measureText(wide(article.title), titleFont, {title.width, 10000});
        canvas.text(wide(article.title), titleFont, {title.x, title.y, title.width, title.height},
                    controls.visual(uint32_t(100 + index)).hovered ? style.accent : style.foreground);
        const double y = title.y + std::min(title.height, metrics.height) + 8 * s;
        controls.icons.paint(canvas, {title.x, y + 1.5 * s, 11 * s, 11 * s}, "clock", style.secondary);
        const auto date = rssPublication(article);
        text(canvas, fonts, date.empty() ? (english ? L"No publication date" : L"未提供发布时间") : date,
             {title.x + 16 * s, y, title.width - 16 * s, 14 * s}, 10 * s, style.secondary);
    } else {
        const auto title = layout.title;
        const auto notice = data.loading ? (english ? L"Loading headlines…" : L"正在读取订阅…")
                            : !data.valid
                                ? (english ? L"Check the feed URL in settings" : L"订阅暂不可用，请检查订阅地址")
                                : (english ? L"No articles in this feed" : L"订阅源暂无文章");
        controls.icons.paint(canvas, {layout.bounds.width / 2 - 11 * s, title.y + 4 * s, 22 * s, 22 * s},
                             data.loading || data.valid ? "rss" : "circle-alert", style.secondary);
        text(canvas, fonts, notice, {title.x, title.y + 34 * s, title.width, 23 * s}, 11 * s, style.secondary, false,
             true);
    }
    const auto divider = layout.divider;
    canvas.box(divider.x, divider.y, divider.width, divider.height, 0,
               cdsdk::mixColor(style.surface, style.foreground, dark ? .12 : .08));
    const auto read = layout.read;
    const bool readHover = controls.visual(kRssRead).hovered;
    text(canvas, fonts, english ? L"Read article" : L"阅读原文", {read.x, read.y, (english ? 56 : 40) * s, read.height},
         10 * s, available ? style.accent : style.secondary, readHover);
    controls.icons.paint(canvas, {read.x + (english ? 59 : 45) * s, read.y + 5.5 * s, 11 * s, 11 * s}, "arrow-up-right",
                         available ? style.accent : style.secondary);
    text(canvas, fonts,
         available ? padded(size_t(std::clamp(data.scroll, 0, int(data.articles.size()) - 1)) + 1) + L" / " +
                         padded(data.articles.size())
                   : L"— / —",
         layout.page, 10 * s, style.secondary, false, true);
    auto theme = cybercanvas::WidgetTheme::light();
    theme.foreground = style.secondary;
    theme.muted = cdsdk::mixColor(style.surface, style.secondary, .4);
    theme.accent = style.accent;
    theme.surface = 0;
    theme.radius = 6 * s;
    for (const bool next : {false, true}) {
        cybercanvas::IconButton button(next ? 4 : 3, next ? layout.next : layout.previous,
                                       next ? "chevron-right" : "chevron-left");
        button.iconSize = 14 * s;
        button.enabled = available && data.articles.size() > 1;
        button.draw(canvas, theme, controls.icons.painter(), controls.visual(button.id));
    }
}
}  // namespace productivity
