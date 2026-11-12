#include "plugins/productivity-suite/ModernNetwork.h"

#include <CyberCanvas/DataWidgets.h>
#include <CyberCanvas/Path.h>
#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "plugins/productivity-suite/CapacityText.h"
#include "plugins/productivity-suite/Productivity.h"

namespace productivity {
namespace {
using cybercanvas::Rect;

uint32_t alpha(uint32_t color, double opacity) {
    return (color & 0xffffff00u) | uint32_t(std::clamp(opacity, 0., 1.) * (color & 255u) + .5);
}

void reading(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, uint64_t rate, bool valid, Rect area, double size,
             double unitSize, double gap, bool right, const cdsdk::WidgetAppearance& style) {
    const auto text = valid ? capacityText(rate, true) : L"—";
    const auto split = text.find_last_of(L' ');
    const auto value = split == std::wstring::npos ? text : text.substr(0, split);
    auto unit = split == std::wstring::npos ? L"" : text.substr(split + 1);
    if (unit == L"TB") {
        unit = L"TB/s";
    }
    auto font = cdsdk::textStyle(fonts, size, false);
    font.weight = cybercanvas::FontWeight::SemiBold;
    font.tabularFigures = true;
    const auto unitFont = cdsdk::textStyle(fonts, unitSize, false);
    const auto unitInk = canvas.measureTextInk(unit, unitFont);
    const double unitWidth = unit.empty() ? 0 : unitInk.width + gap;
    auto number = canvas.fitTextInk(value, font, {area.x, area.y, std::max(1., area.width - unitWidth), area.height});
    const double shift = area.x + (right ? area.width - unitWidth - number.bounds.width : 0) - number.bounds.x;
    number.origin.x += shift;
    number.bounds.x += shift;
    canvas.ink(style.foreground);
    canvas.target->DrawTextLayout(D2D1::Point2F(float(number.origin.x), float(number.origin.y)), number.layout.Get(),
                                  canvas.brush.Get());
    if (!unit.empty()) {
        const auto suffix = canvas.nativeTextLayout(unit, unitFont, {1000, 1000});
        canvas.ink(style.secondary);
        canvas.target->DrawTextLayout(
            D2D1::Point2F(float(number.bounds.x + number.bounds.width + gap - unitInk.x),
                          float(number.bounds.y + number.bounds.height - unitInk.height - unitInk.y)),
            suffix.Get(), canvas.brush.Get());
    }
}
}  // namespace

ModernNetworkLayout modernNetworkLayout(bool wide, double width, double height) {
    ModernNetworkLayout result;
    if (!std::isfinite(width) || !std::isfinite(height) || width < 40 || height < 40) {
        return result;
    }
    const double s = std::min(width / (wide ? 308 : 148), height / 88);
    const double top = (height - 88 * s) / 2;
    result.bounds = {0, 0, width, height};
    result.wide = wide;
    result.scale = s;
    if (wide) {
        result.divider = {width / 2, top + 14 * s, .7 * s, 60 * s};
    } else {
        result.divider = {11 * s, top + 44 * s, width - 22 * s, .7 * s};
    }
    for (size_t i = 0; i < 2; ++i) {
        if (wide) {
            const double x = i ? width / 2 + 14 * s : 12 * s;
            const double available = width / 2 - 26 * s;
            result.icons[i] = {x, top + 11 * s, 13 * s, 13 * s};
            result.titles[i] = {x + 18 * s, top + 9 * s, available - 18 * s, 16 * s};
            result.readings[i] = {x, top + 27 * s, available, 32 * s};
            result.charts[i] = {x, top + 67 * s, available, 10 * s};
        } else {
            const double y = top + (10 + 40 * double(i)) * s;
            result.icons[i] = {10 * s, y + 2 * s, 12 * s, 12 * s};
            result.titles[i] = {25 * s, y + 1 * s, 27 * s, 17 * s};
            result.readings[i] = {54 * s, y - 3 * s, width - 64 * s, 25 * s};
            result.charts[i] = {11 * s, y + 24 * s, width - 22 * s, 5 * s};
        }
    }
    return result;
}

struct ModernNetwork::Impl {
    std::deque<std::pair<uint64_t, uint64_t>> history;
    std::array<cybercanvas::LineChart, 2> charts;
    std::array<std::optional<cybercanvas::Path>, 2> fills;
    std::array<Rect, 2> areas{};
    cybercanvas::ComPtr<ID2D1Factory> factory;
    bool ready = false;

    void update(cdsdk::Canvas& canvas, const Data& data, const ModernNetworkLayout& layout) {
        const auto begin = data.history.end() - std::min<size_t>(60, data.history.size());
        const bool changed = !ready || !std::equal(begin, data.history.end(), history.begin(), history.end());
        const bool target = factory.Get() != canvas.factory.Get();
        if (changed) {
            history.assign(begin, data.history.end());
        }
        factory = canvas.factory;
        for (size_t channel = 0; channel < 2; ++channel) {
            const auto area = layout.charts[channel];
            const auto old = areas[channel];
            if (!changed && !target && area.x == old.x && area.y == old.y && area.width == old.width &&
                area.height == old.height) {
                continue;
            }
            if (changed) {
                double maximum = 1024;
                std::vector<double> values(60 - history.size(), NAN);
                values.reserve(60);
                for (const auto& sample : history) {
                    const double value = double(channel ? sample.second : sample.first);
                    values.push_back(value);
                    maximum = std::max(maximum, value);
                }
                charts[channel].samples(std::move(values));
                charts[channel].range(std::pair{0., maximum * 1.12});
            }
            fills[channel].emplace(canvas.factory.Get());
            for (const auto& segment : charts[channel].points(area)) {
                if (segment.size() < 2) {
                    continue;
                }
                auto& fill = *fills[channel];
                fill.moveTo({segment.front().x, area.y + area.height});
                for (const auto point : segment) {
                    fill.lineTo(point);
                }
                fill.lineTo({segment.back().x, area.y + area.height}).close();
            }
            fills[channel]->finish();
            areas[channel] = area;
        }
        ready = true;
    }
};

ModernNetwork::ModernNetwork() : impl_(std::make_unique<Impl>()) {}

ModernNetwork::~ModernNetwork() = default;

void ModernNetwork::paint(cdsdk::Canvas& canvas, cdsdk::Controls& controls, const cdsdk::WindowsFonts& fonts,
                          const cdsdk::Settings& settings, const Data& data, const ModernNetworkLayout& layout) {
    if (layout.bounds.width <= 0 || layout.bounds.height <= 0) {
        return;
    }
    const auto style = cdsdk::widgetAppearance(settings);
    const bool dark =
        .2126 * (style.surface >> 24) + .7152 * ((style.surface >> 16) & 255) + .0722 * ((style.surface >> 8) & 255) <
        140;
    const bool english = settings.at("language").text == "en";
    const double s = layout.scale;
    cdsdk::widgetBackground(canvas, style, layout.bounds);
    const auto divider = layout.divider;
    canvas.box(divider.x, divider.y, divider.width, divider.height, 0, alpha(style.foreground, .08));
    const bool history = settings.at("history").integer && data.valid;
    if (history) {
        impl_->update(canvas, data, layout);
    }
    for (size_t channel = 0; channel < 2; ++channel) {
        const uint32_t color = channel ? (dark ? 0x69CFBAFF : 0x218C80FF) : style.accent;
        controls.icons.paint(canvas, layout.icons[channel], channel ? "arrow-up" : "arrow-down", color);
        const auto r = layout.titles[channel];
        auto title = cdsdk::label(fonts, channel ? (english ? L"Up" : L"上传") : (english ? L"Down" : L"下载"),
                                  (layout.wide ? 10 : 9) * s,
                                  D2D1::RectF(float(r.x), float(r.y), float(r.x + r.width), float(r.y + r.height)),
                                  style.secondary, false, true);
        title.minimumSize = 7 * s;
        title.draw(canvas);
        reading(canvas, fonts, channel ? data.up : data.down, data.valid, layout.readings[channel],
                (layout.wide ? 29 : 21) * s, (layout.wide ? 10 : 9) * s, 5 * s, !layout.wide, style);
        if (history) {
            auto theme = cybercanvas::WidgetTheme::light();
            theme.accent = color;
            theme.track = 0;
            const auto area = layout.charts[channel];
            canvas.clipped({area.x, area.y, area.width, area.height}, [&] {
                canvas.fill(*impl_->fills[channel], alpha(color, .09));
                impl_->charts[channel].draw(canvas, layout.charts[channel], theme, 1.15 * s);
            });
        }
    }
}
}  // namespace productivity
