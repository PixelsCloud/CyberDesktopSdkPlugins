#include "plugins/air-quality-suite/ModernView.h"

#include <CyberCanvas/Canvas.h>
#include <sdk/Appearance.h>
#include <sdk/Images.h>
#include <sdk/Settings.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>

#include "plugins/air-quality-suite/AirQuality.h"

namespace airplugin {
namespace {
using cybercanvas::Rect;

// Short-lived view borrows the renderer-owned canvas, fonts and bounded icon cache.
class View {
public:
    View(cybercanvas::Canvas& canvas, const cdsdk::WindowsFonts& fonts, cdsdk::Images& images,
         const std::filesystem::path& assets, double scale, const cdsdk::Settings& settings, const Snapshot& data,
         bool loading)
        : canvas_(canvas),
          fonts_(fonts),
          images_(images),
          assets_(assets),
          scale_(scale),
          style_(cdsdk::widgetAppearance(settings)),
          data_(data),
          english_(settings.at("language").text == "en"),
          loading_(loading),
          valid_(data.valid && std::isfinite(data.aqi) && data.aqi >= 0) {
        const auto c = style_.surface;
        dark_ = .2126 * (c >> 24) + .7152 * ((c >> 16) & 255) + .0722 * ((c >> 8) & 255) < 140;
        constexpr std::array<uint32_t, 6> light{0x287E4AFF, 0x996500FF, 0xAD551FFF, 0xBA354EFF, 0x7950A5FF, 0x8F3456FF};
        tone_ = valid_ ? (dark_ ? levelColor(level(data.aqi)) : light[size_t(level(data.aqi))]) : style_.secondary;
        const bool translucentLight = !dark_ && !style_.background && (c & 255) < 255;
        toneText_ = translucentLight ? cdsdk::mixColor(style_.foreground, tone_, .08) : tone_;
        tint_ = cdsdk::mixColor(style_.surface, tone_, dark_ ? .18 : .14);
    }

    void draw(Spec spec, double width, double height) {
        cdsdk::widgetBackground(canvas_, style_, {0, 0, width, height});
        if (style_.background) {
            canvas_.ink(cdsdk::mixColor(style_.surface, style_.foreground, .10));
            const float radius = float(std::clamp(style_.radius, 0., std::min(width, height) * .25));
            canvas_.target->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(.5f, .5f, float(width - .5), float(height - .5)), radius, radius),
                canvas_.brush.Get(), .65f);
        }
        if (spec.rows > 1) {
            dashboard(width, height);
        } else if (spec.columns >= 4) {
            strip(width, height);
        } else {
            compact(width, height);
        }
    }

private:
    std::wstring reading(double value, bool valid = true) const {
        return valid && std::isfinite(value) && value >= 0 ? std::to_wstring(std::llround(value)) : L"—";
    }

    void text(const std::wstring& value, double size, Rect bounds, uint32_t color, bool center = false,
              bool bold = false, bool wrap = false) {
        auto label = cdsdk::label(fonts_, value, size,
                                  D2D1::RectF(float(bounds.x), float(bounds.y), float(bounds.x + bounds.width),
                                              float(bounds.y + bounds.height)),
                                  color, center, !wrap);
        label.font.weight = bold ? cybercanvas::FontWeight::SemiBold : cybercanvas::FontWeight::Normal;
        label.font.tabularFigures = true;
        label.font.wrap = wrap;
        label.minimumSize = 8;
        if (wrap) {
            label.font.ellipsis = false;
            label.font.lineHeight = size * 1.1;
            label.font.baseline = size * .85;
            canvas_.clipped(bounds, [&] {
                canvas_.text(value, label.font, bounds, color);
            });
            return;
        }
        label.draw(canvas_);
    }

    void number(Rect area, double size) {
        const auto value = reading(data_.aqi, valid_);
        auto font = cdsdk::textStyle(fonts_, size, false);
        font.weight = cybercanvas::FontWeight::Bold;
        font.tabularFigures = true;
        const auto fit = canvas_.fitTextInk(value, font, area);
        canvas_.ink(style_.foreground);
        canvas_.target->DrawTextLayout(D2D1::Point2F(float(fit.origin.x), float(fit.origin.y)), fit.layout.Get(),
                                       canvas_.brush.Get());
    }

    void artwork(const std::string& name, Rect area) {
        const auto edge = uint32_t(std::clamp(std::ceil(area.width * scale_ * canvas_.devicePixelRatio()), 8., 256.));
        images_.set(name, assets_ / L"icons" / (name + ".png"), 0, edge);
        if (const auto image = images_.get(name).image) {
            canvas_.image(*image, area, {cybercanvas::ImageFit::Stretch});
        }
    }

    std::wstring status() const {
        if (valid_) {
            if (level(data_.aqi) == 2) {
                return english_ ? L"Sensitive\ngroups" : L"敏感人群\n不健康";
            }
            return levelName(level(data_.aqi), english_);
        }
        if (loading_) {
            return english_ ? L"Loading" : L"获取中";
        }
        switch (data_.error) {
            case Error::CredentialsMissing:
                return english_ ? L"Set token" : L"设置凭据";
            case Error::Unauthorized:
                return english_ ? L"Token error" : L"凭据无效";
            case Error::LocationUnavailable:
                return english_ ? L"Set location" : L"设置位置";
            case Error::NoData:
                return english_ ? L"No station data" : L"暂无数据";
            default:
                return english_ ? L"Unavailable" : L"未连接";
        }
    }

    void badge(Rect bounds, double size = 10) {
        canvas_.box(bounds.x, bounds.y, bounds.width, bounds.height, bounds.height / 2, tint_);
        const double dot = 2.4;
        canvas_.oval(bounds.x + 8, bounds.y + bounds.height / 2, dot, dot, tone_);
        text(status(), english_ && bounds.width < 65 ? 8 : size,
             {bounds.x + 14, bounds.y + 1, bounds.width - 20, bounds.height - 2}, toneText_, true, true, true);
    }

    void header(double x, double y, double width, double edge = 22) {
        artwork("air-wind", {x, y, edge, edge});
        text(english_ ? L"Air quality" : L"空气质量", 12, {x + edge + 6, y, width - edge - 6, edge}, style_.foreground,
             false, true);
    }

    std::wstring cacheLabel() const {
        return english_ ? L"Cached" : L"缓存";
    }

    void rail(double x, double y, double width) {
        constexpr std::array<double, 7> limits{0, 50, 100, 150, 200, 300, 500};
        const double gap = 1.5, height = 4, segment = (width - gap * 5) / 6;
        for (int i = 0; i < 6; ++i) {
            const auto color = valid_ ? cdsdk::mixColor(style_.surface, levelColor(i), dark_ ? .7 : .85) : style_.track;
            canvas_.box(x + i * (segment + gap), y, segment, height, height / 2, color);
        }
        if (valid_ && std::isfinite(data_.aqi)) {
            const int severity = level(data_.aqi);
            const double fraction = std::clamp(
                (data_.aqi - limits[size_t(severity)]) / (limits[size_t(severity + 1)] - limits[size_t(severity)]), 0.,
                1.);
            const double center = x + severity * (segment + gap) + 3 + (segment - 6) * fraction;
            canvas_.oval(center, y + height / 2, 3.4, 3.4, tone_);
            canvas_.oval(center, y + height / 2, 3.4, 3.4, style_.surface, 1.3);
        }
    }

    void pollutants(Rect area, bool horizontal) {
        constexpr std::array<const char*, 6> keys{"pm25", "pm10", "o3", "no2", "so2", "co"};
        constexpr std::array<const wchar_t*, 6> names{L"PM2.5", L"PM10", L"O₃", L"NO₂", L"SO₂", L"CO"};
        const double gap = horizontal ? 5 : 6, cw = area.width / 3, rh = area.height / 2;
        for (size_t i = 0; i < names.size(); ++i) {
            const double x = area.x + (i % 3) * cw, y = area.y + (i / 3) * rh;
            const auto value = reading(data_.pollutants[i], valid_);
            const auto color = valid_ && data_.dominant == keys[i] ? toneText_ : style_.foreground;
            const double edge = std::clamp(cw * .17, 12., 17.);
            const bool showIcon = cw - gap >= (horizontal ? 80. : 50.) && rh >= 23.;
            const double offset = showIcon ? edge + 3 : 0;
            if (horizontal) {
                canvas_.box(x, y, cw - gap, rh - 4, 5, cdsdk::mixColor(style_.surface, style_.foreground, .045));
                if (showIcon) {
                    artwork(std::string("air-") + keys[i], {x + 4, y + (rh - 4 - edge) / 2, edge, edge});
                }
                text(names[i], 10, {x + 4 + offset, y, (cw - gap) * .58 - 4 - offset, rh - 4}, style_.secondary);
                text(value, 19, {x + (cw - gap) * .58, y, (cw - gap) * .42 - 2, rh - 4}, color, true, true);
            } else {
                if (showIcon) {
                    artwork(std::string("air-") + keys[i], {x, y + (rh * .4 - edge) / 2, edge, edge});
                }
                text(names[i], 9.5, {x + offset, y, cw - gap - offset, rh * .40}, style_.secondary);
                text(value, 21, {x, y + rh * .40, cw - gap, rh * .58}, color, false, true);
            }
        }
    }

    void compact(double w, double h) {
        const double p = 10, hero = std::max(25., h - 56);
        header(p, 6, w - p * 2, 20);
        number({p, 30, w * .49 - p, hero}, 52);
        badge({w * .54, 30 + (hero - 24) / 2, w * .46 - p, 24}, 9);
        if (data_.cached) {
            text(cacheLabel(), 8.5, {p, h - 24, w - p * 2, 10}, style_.secondary);
        }
        rail(p, h - 8, w - p * 2);
    }

    void strip(double w, double h) {
        const double p = 10, split = w * .38;
        header(p, 6, split - p - 5, 20);
        number({p, 30, split * .47 - p, std::max(24., h - 56)}, 48);
        badge({split * .50, 30 + (std::max(24., h - 56) - 24) / 2, split * .50 - 8, 24}, 8.5);
        if (data_.cached) {
            text(cacheLabel(), 8.5, {p, h - 24, split - p - 6, 10}, style_.secondary);
        }
        rail(p, h - 8, split - p - 8);
        canvas_.line(split + 2, 12, split + 2, h - 12, style_.track, .7);
        pollutants({split + 14, 10, w - split - 22, h - 18}, false);
    }

    void dashboard(double w, double h) {
        const double p = 12, railY = h * .47, heroTop = 37, heroHeight = std::max(28., railY - heroTop - 10);
        header(p, 10, w * .60, 24);
        if (data_.cached) {
            text(cacheLabel(), 9, {w * .68, 10, w * .32 - p, 24}, style_.secondary, true);
        }
        number({p, heroTop, w * .32, heroHeight}, 76);
        badge({w * .37, heroTop + (heroHeight - 26) / 2, w * .29, 26}, 11);
        const double edge = std::min(54., heroHeight + 3);
        artwork("air-leaf", {w - p - edge, heroTop + (heroHeight - edge) / 2, edge, edge});
        rail(p, railY, w - p * 2);
        canvas_.line(p, railY + 13, w - p, railY + 13, style_.track, .7);
        text(english_ ? L"Pollutant sub-indices" : L"污染物分项指数", 10, {p, railY + 18, w - p * 2, 15},
             style_.secondary, false, true);
        pollutants({p, railY + 38, w - p * 2 + 5, h - railY - 46}, true);
    }

    cybercanvas::Canvas& canvas_;
    const cdsdk::WindowsFonts& fonts_;
    cdsdk::Images& images_;
    const std::filesystem::path& assets_;
    double scale_;
    cdsdk::WidgetAppearance style_;
    const Snapshot& data_;
    bool english_, loading_, valid_, dark_ = false;
    uint32_t tone_ = 0, toneText_ = 0, tint_ = 0;
};
}  // namespace

void drawModernAir(cybercanvas::Canvas& canvas, const cdsdk::WindowsFonts& fonts, cdsdk::Images& images,
                   const std::filesystem::path& assets, Spec spec, const cdsdk::Settings& settings,
                   const Snapshot& data, bool loading, double width, double height) {
    // The host has already removed the descriptor's 6px padding on every side.
    // Fill that supplied content rectangle, exactly like the weather widgets.
    if (width <= 24 || height <= 24) {
        return;
    }
    canvas.saved([&] {
        const double scale = std::min(1., height / (spec.rows > 1 ? 188. : 88.));
        canvas.scale(scale, scale);
        View view(canvas, fonts, images, assets, scale, settings, data, loading);
        view.draw(spec, width / scale, height / scale);
    });
}
}  // namespace airplugin
