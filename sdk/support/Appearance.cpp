#include "sdk/Appearance.h"

#include <CyberCanvas/Canvas.h>
#include <CyberCanvas/Types.h>

#include <algorithm>
#include <cmath>
#include <numbers>

#include "sdk/Settings.h"

namespace cdsdk {
namespace {
WidgetAppearance fullColor(uint32_t surface, uint32_t foreground, uint32_t secondary, uint32_t accent,
                           uint32_t end = 0) {
    WidgetAppearance result;
    result.surface = surface;
    result.foreground = foreground;
    result.secondary = secondary;
    result.accent = accent;
    result.gradient = end != 0;
    result.gradientEnd = end ? end : surface;
    result.gradientAngle = 90;
    result.track = mixColor(surface, foreground, .10);
    return result;
}
}  // namespace

WidgetAppearance widgetFullColorPalette(std::string_view id) {
    constexpr std::string_view prefix = "com.cyberdesktop.";
    if (id.starts_with(prefix)) {
        id.remove_prefix(prefix.size());
    }
    if (id.starts_with("weather")) {
        return fullColor(0x17529CFF, 0xFFFFFFFF, 0xE0EDFFFF, 0xFFD60AFF, 0x2D6BA9FF);
    }
    if (id.starts_with("airquality")) {
        return fullColor(0x176753FF, 0xFFFFFFFF, 0xDAF4E8FF, 0xC8F89DFF, 0x287668FF);
    }
    if (id.starts_with("ambient.noise")) {
        return fullColor(0x086A70FF, 0xFFFFFFFF, 0xDAF5F1FF, 0xB6FFF0FF, 0x127B78FF);
    }
    if (id.starts_with("plant.cartoon") || id.starts_with("physics.windchime")) {
        return fullColor(0xF9F6EFFF, 0x252725FF, 0x676A62FF, 0x287D46FF);
    }
    if (id.starts_with("calendar.lunar.") && !id.starts_with("calendar.lunar.mechanical.")) {
        return fullColor(0xF9F7F2FF, 0x262622FF, 0x77746DFF, 0xB64032FF);
    }
    if (id == "countdown.1x2" || id == "countdown.1x4") {
        return fullColor(0xDEF2E9FF, 0x233D31FF, 0x557565FF, 0x226B50FF, 0xC8E4D5FF);
    }
    if (id == "calendar.2x4") {
        return fullColor(0xFFF8F2FF, 0x3C342EFF, 0x9A8574FF, 0xC66845FF);
    }
    if (id == "todo.2x4") {
        return fullColor(0xEAF2FDFF, 0x293F60FF, 0x6B83A3FF, 0x306BDCFF);
    }
    if (id.starts_with("calendar") || id.starts_with("todo") || id.starts_with("countdown")) {
        return fullColor(0xFFFFFFFF, 0x1D1D1FFF, 0x68686DFF, 0xFF3B30FF);
    }
    if (id.starts_with("notes")) {
        return fullColor(0xFFF3C4FF, 0x242018FF, 0x6D6040FF, 0x997000FF, 0xFFFBEAFF);
    }
    if (id == "music.player.1x4" || id == "music.player.2x2" || id == "music.player.2x4") {
        auto result = fullColor(0xF7EFE5FF, 0x4C392DFF, 0x998070FF, 0xAC654BFF, 0xE6D7CAFF);
        result.gradient = false;
        result.gradientEnd = result.surface;
        return result;
    }
    if (id == "music.radial.2x2") {
        return fullColor(0x193F48FF, 0xEDF9F4FF, 0xA3C5C7FF, 0x79D9CAFF, 0x365D65FF);
    }
    if (id.starts_with("music") || id.starts_with("spectrum")) {
        return fullColor(0xC72F50FF, 0xFFFFFFFF, 0xFFE4ECFF, 0xFFEBC5FF, 0x851E47FF);
    }
    if (id == "rss.2x4") {
        return fullColor(0xEAF1FCFF, 0x253E60FF, 0x7A8DA7FF, 0x416FABFF);
    }
    if (id.starts_with("news") || id.starts_with("rss")) {
        return fullColor(0xFFFFFFFF, 0x1D1D1FFF, 0x68686DFF, 0xD70036FF);
    }
    if (id.starts_with("koi")) {
        return fullColor(0x073F62FF, 0xFFFFFFFF, 0xD4EFF7FF, 0x7CE5DCFF, 0x0B6B7BFF);
    }
    if (id == "disk.1x2" || id == "disk.2x2") {
        return fullColor(0xEEF4FCFF, 0x243E61FF, 0x6E85A2FF, 0x4779BDFF);
    }
    if (id == "systeminfo.1x4" || id == "systeminfo.2x2") {
        auto result = fullColor(0xF6EEDCFF, 0x403C32FF, 0x8F8474FF, 0x547B93FF, 0xE1D7C3FF);
        result.gradient = false;
        result.gradientEnd = result.surface;
        return result;
    }
    if (id == "network.1x2" || id == "network.1x4") {
        return fullColor(0xE9F1FDFF, 0x233956FF, 0x657C99FF, 0x306BDCFF);
    }
    if (id.starts_with("systeminfo") || id.starts_with("network") || id.starts_with("disk")) {
        return fullColor(0x1C1C1EFF, 0xFFFFFFFF, 0xB6B6BCFF, 0x32D74BFF);
    }
    if (id == "clock.analog.1x2" || id == "clock.analog.1x4" || id == "clock.analog.2x2") {
        return fullColor(0xE2EBFBFF, 0x263D63FF, 0x60789BFF, 0x335C9EFF, 0xCBD9F2FF);
    }
    if (id.starts_with("clock.analog")) {
        return fullColor(0xFFFFFFFF, 0x1C1C1EFF, 0x68686DFF, 0xFF9500FF);
    }
    if (id == "timer.2x2") {
        return fullColor(0xFFE2C0FF, 0x442E24FF, 0x866146FF, 0xB74D27FF, 0xF5BE86FF);
    }
    if (id == "hourglass.pixel.1x2") {
        return fullColor(0xF8EBCFFF, 0x55432CFF, 0x9B805BFF, 0xB88436FF, 0xE6D4AFFF);
    }
    if (id.starts_with("clock") || id.starts_with("physics.springclock") || id.starts_with("brick") ||
        id.starts_with("timer") || id.starts_with("hourglass")) {
        return fullColor(0x1C1C1EFF, 0xFFFFFFFF, 0xB6B6BCFF, 0xFF9F0AFF);
    }
    if (id == "album.2x4") {
        return fullColor(0xDFF3FAFF, 0x244B5AFF, 0x62808EFF, 0xD99445FF, 0xC7E7F2FF);
    }
    if (id.starts_with("album") || id.starts_with("live2d") || id.starts_with("character-chat")) {
        return fullColor(0x1C1C1EFF, 0xFFFFFFFF, 0xB6B6BCFF, 0x64D2FFFF);
    }
    return fullColor(0xFFFFFFFF, 0x1D1D1FFF, 0x68686DFF, 0x007AFFFF);
}

WidgetAppearance widgetThemePalette(bool dark) {
    WidgetAppearance result;
    result.surface = dark ? 0x202226FF : 0xF7F8FAFF;
    result.foreground = dark ? 0xF2F3F5FF : 0x202226FF;
    result.secondary = dark ? 0xAEB4BEFF : 0x626A76FF;
    result.accent = dark ? 0x8DBBFFFF : 0x2563EBFF;
    result.gradientEnd = result.surface;
    result.track = mixColor(result.surface, result.foreground, .08);
    return result;
}

WidgetAppearance widgetPalette(WidgetColorway) {
    return widgetThemePalette(false);
}

void modernDefaults(Settings& settings, WidgetColorway colorway) {
    const auto colors = widgetPalette(colorway);
    settings.define({{"appearance_version", CD_SETTING_INTEGER, 1, 0, "", 1, 1},
                     {"appearance_colorway", CD_SETTING_INTEGER, int64_t(colorway), 0, "", 0, 7},
                     {"show_background", CD_SETTING_TOGGLE, 1},
                     {"background", CD_SETTING_COLOR, colors.surface},
                     {"background_fill", CD_SETTING_CHOICE, 0, 0, "solid", 0, 0, {"solid", "linear"}},
                     {"background_gradient_end", CD_SETTING_COLOR, colors.surface},
                     {"background_gradient_angle", CD_SETTING_INTEGER, 90, 0, "", 0, 360},
                     {"foreground", CD_SETTING_COLOR, colors.foreground},
                     {"secondary", CD_SETTING_COLOR, colors.secondary},
                     {"accent", CD_SETTING_COLOR, colors.accent},
                     {"background_corner_radius", CD_SETTING_INTEGER, 12, 0, "", 0, 32},
                     {"font_family", CD_SETTING_FONT, 0, 0, "Segoe UI"}});
}

Settings modernSettings(Settings settings, bool enabled, WidgetColorway colorway) {
    if (enabled) {
        modernDefaults(settings, colorway);
    }
    return settings;
}

void normalizeModernColors(Settings& settings) {
    CdSettingValue colorway{};
    if (!modernAppearance(settings) || settings.get("appearance_colorway", &colorway, sizeof(colorway)) != CD_OK) {
        return;
    }
    // Retired stock palettes are replaced as a whole; custom colors remain editable.
    static constexpr uint32_t retired[][4]{
        {0xEAF4FFFF, 0x205B88FF, 0x627F99FF, 0xE69A45FF}, {0xE7F6F1FF, 0x166E68FF, 0x5C8981FF, 0xE3915AFF},
        {0xF0EDFCFF, 0x66509EFF, 0x8A7CA7FF, 0xDF9978FF}, {0xFFF0E9FF, 0xB45545FF, 0xAA7B70FF, 0x329E96FF},
        {0xFFF3D9FF, 0x98611FFF, 0xA08457FF, 0x329D95FF}, {0xFCECF1FF, 0xA34F77FF, 0xA78093FF, 0xC99A3DFF},
        {0xEEF5E7FF, 0x477B4EFF, 0x7B9472FF, 0xDBA04AFF}, {0xF4EAF7FF, 0x824D95FF, 0x9D80A8FF, 0xD99A54FF},
        {0xF8F9F3FF, 0x252B24FF, 0x747B6CFF, 0x8C9E76FF}, {0x2E70FFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xE69A45FF}};
    for (const auto& palette : retired) {
        const auto colors = widgetThemePalette(false);
        const auto stock = [&](const char* key, uint32_t oldColor, uint32_t currentColor) {
            const auto value = settings.at(key).integer;
            return value == oldColor || value == currentColor;
        };
        // A descriptor may omit unused roles; those retain the current defaults on restore.
        if (settings.at("background").integer != palette[0] || !stock("foreground", palette[1], colors.foreground) ||
            !stock("secondary", palette[2], colors.secondary) || !stock("accent", palette[3], colors.accent)) {
            continue;
        }
        settings.define({{"background", CD_SETTING_COLOR, colors.surface},
                         {"foreground", CD_SETTING_COLOR, colors.foreground},
                         {"secondary", CD_SETTING_COLOR, colors.secondary},
                         {"accent", CD_SETTING_COLOR, colors.accent},
                         {"background_gradient_end", CD_SETTING_COLOR, colors.surface}});
        return;
    }
}

bool modernAppearance(const Settings& settings) {
    CdSettingValue value{};
    return settings.get("appearance_version", &value, sizeof(value)) == CD_OK;
}

WidgetAppearance widgetAppearance(const Settings& settings) {
    WidgetAppearance result;
    if (!modernAppearance(settings)) {
        return result;
    }
    result.background = settings.at("show_background").integer != 0;
    result.surface = uint32_t(settings.at("background").integer);
    result.gradient = settings.at("background_fill").text == "linear";
    result.gradientEnd = uint32_t(settings.at("background_gradient_end").integer);
    result.gradientAngle = double(settings.at("background_gradient_angle").integer);
    result.foreground = uint32_t(settings.at("foreground").integer);
    result.secondary = uint32_t(settings.at("secondary").integer);
    result.accent = uint32_t(settings.at("accent").integer);
    result.radius = double(settings.at("background_corner_radius").integer);
    result.track = mixColor(result.surface, result.foreground, .08);
    return result;
}

uint32_t mixColor(uint32_t first, uint32_t second, double fraction) {
    const double t = std::clamp(fraction, 0., 1.);
    uint32_t result = 0;
    for (int shift : {24, 16, 8, 0}) {
        const auto a = (first >> shift) & 255u, b = (second >> shift) & 255u;
        result |= uint32_t(std::lround(std::lerp(double(a), double(b), t))) << shift;
    }
    return result;
}

void widgetShadow(cybercanvas::Canvas& canvas, const WidgetAppearance& appearance, cybercanvas::Rect area) {
    if (!appearance.background || !appearance.shadow || area.width <= 0 || area.height <= 0) {
        return;
    }
    const auto alpha = appearance.gradient ? std::max(appearance.surface & 255, appearance.gradientEnd & 255)
                                           : appearance.surface & 255;
    const double brightness = .2126 * (appearance.surface >> 24) + .7152 * ((appearance.surface >> 16) & 255) +
                              .0722 * ((appearance.surface >> 8) & 255);
    const auto opacity = uint32_t(std::lround(alpha * (brightness < 128 ? .32 : .22)));
    const double radius = std::clamp(appearance.radius, 0., std::min(area.width, area.height) * .25);
    canvas.panelShadow(area, radius, opacity);
}

void widgetBackground(cybercanvas::Canvas& canvas, const WidgetAppearance& appearance, cybercanvas::Rect area,
                      ID2D1RenderTarget* destination) {
    if (!appearance.background || area.width <= 0 || area.height <= 0) {
        return;
    }
    if (!destination || destination == canvas.target.Get()) {
        widgetShadow(canvas, appearance, area);
    }
    const double radius = std::clamp(appearance.radius, 0., std::min(area.width, area.height) * .25);
    auto* target = destination ? destination : canvas.target.Get();
    const auto rectangle = D2D1::RoundedRect(
        D2D1::RectF(float(area.x), float(area.y), float(area.x + area.width), float(area.y + area.height)),
        float(radius), float(radius));
    if (!appearance.gradient || appearance.surface == appearance.gradientEnd) {
        canvas.ink(appearance.surface);
        target->FillRoundedRectangle(rectangle, canvas.brush.Get());
        return;
    }
    // Project the whole panel onto the direction so rectangular panels reach both endpoint colors.
    const double angle = appearance.gradientAngle * std::numbers::pi / 180;
    const double dx = std::cos(angle), dy = std::sin(angle);
    const double extent = (std::abs(dx) * area.width + std::abs(dy) * area.height) * .5;
    const double cx = area.x + area.width * .5, cy = area.y + area.height * .5;
    const D2D1_GRADIENT_STOP stops[]{{0, cybercanvas::color(appearance.surface)},
                                     {1, cybercanvas::color(appearance.gradientEnd)}};
    const auto gradient = canvas.linearGradient({cx - dx * extent, cy - dy * extent},
                                                {cx + dx * extent, cy + dy * extent}, stops, target);
    target->FillRoundedRectangle(rectangle, gradient.Get());
}
}  // namespace cdsdk
