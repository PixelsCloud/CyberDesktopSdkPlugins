#include "plugins/mechanical-desk/BasicClock.h"

#include <d2d1.h>
#include <sdk/Language.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

#include "plugins/mechanical-desk/BasicClockLayouts.h"
#include "plugins/mechanical-desk/Skin.h"

namespace mechanicaldesk {
const BasicSpec& basicSpec(std::string_view id) {
    for (const auto& spec : kBasicClocks) {
        if (id == spec.id) {
            return spec;
        }
    }
    throw std::invalid_argument("Unknown mechanical clock identity");
}

cdsdk::Settings basicDefaults(const BasicSpec& spec) {
    auto result = clockplugin::defaults(spec.clock());
    const bool light = spec.kind == BasicKind::Analog || spec.kind == BasicKind::Lcd;
    const CdSettingValue values[]{
        {sizeof(CdSettingValue), CD_SETTING_TOGGLE, "theme_colors", 0},
        {sizeof(CdSettingValue), CD_SETTING_TOGGLE, "date", 0},
        {sizeof(CdSettingValue), CD_SETTING_TOGGLE, "weekday", 0},
        {sizeof(CdSettingValue), CD_SETTING_TOGGLE, "seconds", spec.kind == BasicKind::Analog || spec.columns == 4},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "text_color", light ? kInk : kIvory},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary_color", light ? kInk : kSteel},
        {sizeof(CdSettingValue), CD_SETTING_COLOR, "seconds_color", 0xb18145ff},
        {sizeof(CdSettingValue), CD_SETTING_FONT, "font_family", 0, 0, "Bahnschrift"},
        {sizeof(CdSettingValue), CD_SETTING_CHOICE, "format", 0, 0, "24"},
    };
    if (result.apply(values, uint32_t(std::size(values))) != CD_OK) {
        throw std::logic_error("Mechanical clock defaults rejected");
    }
    return result;
}

namespace {
struct ClockGear {
    Point center;
    double radius;
    unsigned teeth;
    int degreesPerSecond;
    bool behindBridge;
};

std::span<const ClockGear> clockGears(const BasicSpec& spec) {
    constexpr static ClockGear wide[]{{{1109, 269}, 56, 32, 8, true},
                                      {{1190, 268}, 33, 20, -13, true},
                                      {{1275, 268}, 43, 25, 10, true},
                                      {{1418, 268}, 44, 27, -9, true}};
    constexpr static ClockGear tall[]{{{248, 820}, 71, 32, 8, true}};
    constexpr static ClockGear compact[]{{{733, 230}, 87, 36, 8, true}};
    constexpr static ClockGear digital[]{{{717, 185}, 43, 27, 9, false}, {{755, 226}, 17, 15, -16, false}};
    if (spec.kind == BasicKind::Analog) {
        if (spec.columns == 4) {
            return wide;
        }
        return spec.rows == 2 ? std::span<const ClockGear>{tall} : std::span<const ClockGear>{compact};
    }
    return spec.kind == BasicKind::Digital && spec.columns == 2 && spec.rows == 2 ? std::span<const ClockGear>{digital}
                                                                                  : std::span<const ClockGear>{};
}

struct GearPaths {
    cybercanvas::Path teeth;
    cybercanvas::Path spokes;
};

GearPaths makeGearPaths(Canvas& canvas, unsigned teeth) {
    GearPaths paths{canvas.path(), canvas.path()};
    for (unsigned i = 0; i < teeth; ++i) {
        const double a = i * 2 * std::numbers::pi / teeth;
        const double x = std::cos(a), y = std::sin(a);
        paths.teeth.moveTo({x * .87, y * .87}, false).lineTo({x * .98, y * .98});
    }
    for (unsigned i = 0; i < 5; ++i) {
        const double a = i * 2 * std::numbers::pi / 5;
        paths.spokes.moveTo({0, 0}, false).lineTo({std::cos(a) * .81, std::sin(a) * .81});
    }
    return paths;
}

void rotatingGear(Canvas& canvas, const ClockGear& gear, GearPaths& paths, double angle) {
    const auto [center, radius, teeth, speed, bridge] = gear;
    const auto paint = [&] {
        canvas.saved([&] {
            canvas.translate(center.x, center.y);
            canvas.scale(radius, radius);
            canvas.oval(0, 0, 1, 1, 0x242625ff);
            canvas.rotate(angle * speed);
            canvas.oval(0, 0, .84, .84, 0xac874aff, .14);
            canvas.oval(0, 0, .87, .87, 0xe4c78fff, .035);
            canvas.stroke(paths.teeth, 0xd5b779ff, {.width = .071});
            canvas.stroke(paths.spokes, 0xb9955bff, {.width = .13});
            canvas.stroke(paths.spokes, 0xe7c88aff, {.width = .045});
            canvas.oval(0, 0, .27, .27, 0x72562fff);
            canvas.oval(0, 0, .20, .20, 0xe6c284ff);
            canvas.oval(0, 0, .115, .115, 0x593744ff);
        });
    };
    if (!bridge) {
        paint();
        return;
    }
    // Preserve the metal bridge and bearings that are part of the clock casing.
    for (double side : {-1., 1.}) {
        canvas.clipped({center.x - radius, center.y + (side < 0 ? -radius : radius * .33), radius * 2, radius * .67},
                       paint);
    }
}

void clockTicks(Canvas& canvas, const BasicSpec& spec, double pixelScale) {
    const auto center = spec.center;
    const double r = spec.radius;
    auto surface = canvas.path();
    surface.moveTo({center.x + r, center.y})
        .arcTo({center.x - r, center.y}, {r, r})
        .arcTo({center.x + r, center.y}, {r, r})
        .close();
    canvas.masked(surface, [&] {
        canvas.gradientBox({center.x - r, center.y - r, r * 2, r * 2}, 0, 0xf6eedbff, 0xe8dcbbff);
    });
    for (unsigned i = 0; i < 60; ++i) {
        const double a = i * std::numbers::pi / 30;
        const bool hour = i % 5 == 0;
        const double outer = r * .85, inner = r * (hour ? .70 : .81);
        const double x = std::sin(a), y = -std::cos(a);
        canvas.line(spec.center.x + x * inner, spec.center.y + y * inner, spec.center.x + x * outer,
                    spec.center.y + y * outer, hour ? kInk : 0x665943ff,
                    std::max((hour ? 1.65 : .85) / pixelScale, r * (hour ? .030 : .015)));
    }
}

void hand(Canvas& canvas, Point center, double angle, double radius, double width, uint32_t color) {
    const double a = (angle - 90) * std::numbers::pi / 180;
    canvas.line(center.x - std::cos(a) * radius * .12, center.y - std::sin(a) * radius * .12,
                center.x + std::cos(a) * radius, center.y + std::sin(a) * radius, color, width);
}

void lcd(Canvas& canvas, std::string_view value, Rect area, uint32_t color) {
    constexpr unsigned codes[]{0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
    double units = -.2;
    for (const auto c : value) {
        units += c == ':' ? .45 : 1.25;
    }
    const double u = std::min(area.width / units, area.height / 2), t = u * .12;
    double x = area.x + (area.width - units * u) / 2;
    const double y = area.y + (area.height - 2 * u) / 2;
    for (const auto c : value) {
        if (c == ':') {
            canvas.oval(x + .15 * u, y + .65 * u, t / 2, t / 2, color);
            canvas.oval(x + .15 * u, y + 1.35 * u, t / 2, t / 2, color);
            x += .45 * u;
            continue;
        }
        const std::array<Rect, 7> segments{{{x + t, y, u - 2 * t, t},
                                            {x + u - t, y + t, t, u - t},
                                            {x + u - t, y + u, t, u - t},
                                            {x + t, y + 2 * u - t, u - 2 * t, t},
                                            {x, y + u, t, u - t},
                                            {x, y + t, t, u - t},
                                            {x + t, y + u - t / 2, u - 2 * t, t}}};
        for (unsigned i = 0; i < segments.size(); ++i) {
            if (c >= '0' && c <= '9' && codes[c - '0'] & (1u << i)) {
                canvas.box(segments[i].x, segments[i].y, segments[i].width, segments[i].height, t * .35, color);
            }
        }
        x += 1.25 * u;
    }
}

Rect inset(Rect area, double amount) {
    return {area.x + area.width * (1 - amount) / 2, area.y + area.height * (1 - amount) / 2, area.width * amount,
            area.height * amount};
}

bool tallFlip(const BasicSpec& spec) {
    return spec.kind == BasicKind::Flip && spec.columns == 4 && spec.rows == 2;
}

bool wideReadout(const BasicSpec& spec) {
    return (spec.kind == BasicKind::Digital || spec.kind == BasicKind::Lcd) && spec.columns == 4 && spec.rows == 1;
}

void flipCard(Canvas& canvas, Skin& skin, Rect card, clockplugin::FlipValue pair, bool units, double size,
              uint32_t color, const std::wstring& family) {
    const auto digit = [units](int value) {
        return units ? value % 10 : value / 10;
    };
    const auto paint = [&](int number) {
        const auto area = inset(card, .8 * size);
        skin.label(canvas, std::wstring(1, wchar_t(L'0' + number)), area, area.height, color, true, family);
    };
    const int before = digit(pair.before), after = digit(pair.after);
    if (before == after || pair.progress >= 1) {
        paint(after);
        return;
    }

    double progress = pair.progress;
    if (pair.before % 10 != pair.after % 10 && pair.before / 10 != pair.after / 10) {
        progress = std::clamp(2 * progress - (units ? 0 : 1), 0., 1.);
    }
    if (progress <= 0 || progress >= 1) {
        paint(progress <= 0 ? before : after);
        return;
    }

    const double half = card.height / 2;
    const double middle = card.y + half;
    canvas.clipped({card.x, card.y, card.width, half}, [&] {
        paint(after);
    });
    canvas.clipped({card.x, middle, card.width, half}, [&] {
        paint(before);
    });

    const auto motion = clockplugin::flipMotion(progress);
    const double heightScale = std::cos(motion.angle);
    if (heightScale > .001) {
        canvas.clipped({card.x, motion.lower ? middle : card.y, card.width, half}, [&] {
            canvas.saved([&] {
                canvas.translate(0, middle);
                canvas.scale(1, heightScale);
                canvas.translate(0, -middle);
                canvas.gradientBox(card, 0, 0x323432ff, 0x1b1e1eff);
                paint(motion.lower ? after : before);
            });
        });
    }
}

void wideClockFace(Canvas& canvas, Skin& skin, bool liquidCrystal, const clockplugin::Options& options,
                   clockplugin::Time time, std::string_view value, uint32_t primary, uint32_t secondary,
                   const std::wstring& family) {
    const auto main = skin.region("time");
    const auto date = skin.region("date");
    const auto timeArea = inset(main, options.sizePercent / 100);
    if (liquidCrystal) {
        lcd(canvas, value, inset(timeArea, .89), primary);
    } else {
        skin.label(canvas, std::wstring(value.begin(), value.end()), timeArea, timeArea.height * 1.12, primary, true,
                   family);
    }

    const double divider = (main.x + main.width + date.x) / 2;
    canvas.line(divider, main.y + main.height * .16, divider, main.y + main.height * .84,
                liquidCrystal ? 0x4b5e5488 : 0x9b805999, main.height * .014);
    const auto day = std::format(L"{:04}-{:02}-{:02}", time.year, time.month, time.day);
    const auto dateInk = liquidCrystal ? primary : secondary;
    if (options.weekday) {
        auto captionOptions = options;
        captionOptions.date = false;
        skin.label(canvas, day, {date.x, date.y, date.width, date.height * .59}, date.height * .64, dateInk, true,
                   family);
        skin.label(canvas, clockplugin::dateCaption(time, captionOptions, false),
                   {date.x, date.y + date.height * .59, date.width, date.height * .34}, date.height * .36, dateInk,
                   false, family);
    } else {
        skin.label(canvas, day, date, date.height * .81, dateInk, true, family);
    }
}

}  // namespace

struct BasicFace::Impl {
    const BasicSpec& spec;
    Skin skin;
    Microsoft::WRL::ComPtr<ID2D1Factory> gearFactory;
    std::array<std::optional<GearPaths>, 4> gearPaths;
    CdColor themeText{244, 237, 218, 255};

    Impl(const CdCreateContext& context, const BasicSpec& value) : spec(value) {
        skin.bind(context);
    }
};

BasicFace::BasicFace(const CdCreateContext& context, const BasicSpec& spec)
    : impl_(std::make_unique<Impl>(context, spec)) {}

BasicFace::~BasicFace() = default;

void BasicFace::onChange(std::function<void()> callback) {
    impl_->skin.onChange(std::move(callback));
}

void BasicFace::pause(bool paused) {
    impl_->skin.pause(paused);
}

void BasicFace::themeText(CdColor color) {
    impl_->themeText = color;
}

bool BasicFace::ready() const {
    return impl_->skin.ready();
}

uint64_t BasicFace::cacheBuilds() const {
    return impl_->skin.revision();
}

double BasicFace::panelExtension() const {
    return 0;
}

bool BasicFace::save(const std::filesystem::path& path, const CdFrame& frame) {
    return impl_->skin.save(path, frame);
}

bool BasicFace::renderContent(const CdFrame& frame, CdRect safe, const std::function<void(Canvas&)>& draw,
                              const std::function<void(Canvas&)>& overlay) {
    return impl_->skin.render(frame, safe, [&](Canvas& canvas) {
        canvas.saved([&] {
            canvas.translate(-impl_->spec.visible.x, -impl_->spec.visible.y);
            draw(canvas);
        });
        if (overlay) {
            overlay(canvas);
        }
    });
}

bool BasicFace::render(const cdsdk::Settings& settings, clockplugin::Time time, const clockplugin::FlipPose& pose,
                       const CdFrame& frame, CdRect safe, uint64_t mechanismMs) {
    const cdsdk::LanguageScope language(settings.at("language").text);
    const auto options = clockplugin::options(settings, impl_->themeText);
    const auto& spec = impl_->spec;
    const auto packed = [](CdColor color) {
        return uint32_t(color.r) << 24 | uint32_t(color.g) << 16 | uint32_t(color.b) << 8 | color.a;
    };
    const auto primary = packed(options.primary);
    const auto secondary = packed(options.secondary);
    const int hour = options.twelveHour ? (time.hour % 12 ? time.hour % 12 : 12) : time.hour;
    const auto family = impl_->skin.font(settings.at("font_family").text);
    if (wideReadout(spec)) {
        const auto value = options.seconds ? std::format("{:02}:{:02}:{:02}", hour, time.minute, time.second)
                                           : std::format("{:02}:{:02}", hour, time.minute);
        return impl_->skin.render(frame, safe, [&](Canvas& canvas) {
            if (impl_->skin.ready()) {
                wideClockFace(canvas, impl_->skin, spec.kind == BasicKind::Lcd, options, time, value, primary,
                              secondary, family);
            }
        });
    }
    if (spec.kind == BasicKind::Flip) {
        return impl_->skin.render(frame, safe, [&](Canvas& canvas) {
            if (!impl_->skin.ready()) {
                return;
            }
            constexpr std::array<std::string_view, 6> regions{"card0", "card1", "card2", "card3", "card4", "card5"};
            const bool tall = tallFlip(spec);
            const unsigned count = tall ? unsigned(regions.size()) : spec.readoutCount;
            for (unsigned i = 0; i < count; ++i) {
                const auto channel = i / 2;
                if (channel == 2 && !options.seconds) {
                    continue;
                }
                const auto card = tall ? impl_->skin.region(regions[i]) : impl_->skin.absolute(spec.readouts[i]);
                flipCard(canvas, impl_->skin, card, pose.values[channel], i % 2 != 0, options.sizePercent / 100,
                         primary, family);
            }
        });
    }
    return renderContent(frame, safe, [&](Canvas& canvas) {
        const auto gears = clockGears(spec);
        if (!gears.empty() && impl_->skin.ready()) {
            // A GPU device replacement or CPU fallback can change the Canvas factory.
            if (impl_->gearFactory.Get() != canvas.factory.Get()) {
                impl_->gearPaths = {};
                impl_->gearFactory = canvas.factory;
            }
            const double seconds = double(mechanismMs % 360000) / 1000;
            for (size_t i = 0; i < gears.size(); ++i) {
                auto& paths = impl_->gearPaths[i];
                if (!paths) {
                    paths.emplace(makeGearPaths(canvas, gears[i].teeth));
                }
                rotatingGear(canvas, gears[i], *paths, seconds);
            }
        }
        const auto label = [&](const std::wstring& value, Rect bounds, double size, uint32_t color = 0) {
            impl_->skin.label(canvas, value, bounds, size, color ? color : primary, true, family);
        };
        if (spec.kind == BasicKind::Analog) {
            const auto content =
                safe.width > 0 && safe.height > 0
                    ? safe
                    : CdRect{0, 0, frame.width / frame.device_pixel_ratio, frame.height / frame.device_pixel_ratio};
            clockTicks(canvas, spec, impl_->skin.view(content).scale * frame.device_pixel_ratio);
            const double second = time.second + (options.smooth ? time.millisecond / 1000. : 0);
            const double f = options.sizePercent / 100;
            hand(canvas, spec.center, (hour % 12 + time.minute / 60.) * 30, spec.radius * .59 * f, spec.radius * .029,
                 primary);
            hand(canvas, spec.center, (time.minute + second / 60.) * 6, spec.radius * .82 * f, spec.radius * .021,
                 primary);
            if (options.seconds) {
                hand(canvas, spec.center, second * 6, spec.radius * .88 * f, spec.radius * .007,
                     uint32_t(settings.at("seconds_color").integer));
            }
            canvas.oval(spec.center.x, spec.center.y, spec.radius * .035, spec.radius * .035, kBrass);
            canvas.oval(spec.center.x, spec.center.y, spec.radius * .013, spec.radius * .013, kInk);
            if (options.date || options.weekday) {
                label(clockplugin::dateCaption(time, options, true),
                      {spec.center.x - spec.radius * .5, spec.center.y + spec.radius * .35, spec.radius,
                       spec.radius * .2},
                      spec.radius * .15, secondary);
            }
            return;
        }
        auto area = inset(spec.readouts[0], options.sizePercent / 100);
        const auto caption = clockplugin::dateCaption(time, options, spec.columns < 4);
        if (!caption.empty()) {
            const double h = area.height * .22;
            label(caption, {area.x, area.y + area.height - h, area.width, h}, h * .85, secondary);
            area.height -= h * 1.2;
        }
        const bool stacked = spec.columns == 1 || options.layout == "stacked";
        if (stacked) {
            const unsigned rows = options.seconds ? 3 : 2;
            const int values[]{hour, time.minute, time.second};
            for (unsigned i = 0; i < rows; ++i) {
                label(std::format(L"{:02}", values[i]),
                      {area.x, area.y + i * area.height / rows, area.width, area.height / rows * .9},
                      area.height / rows * .88);
            }
        } else {
            const auto value = options.seconds ? std::format("{:02}:{:02}:{:02}", hour, time.minute, time.second)
                                               : std::format("{:02}:{:02}", hour, time.minute);
            if (spec.kind == BasicKind::Lcd) {
                lcd(canvas, value, area, primary);
            } else {
                label(std::wstring(value.begin(), value.end()), area, area.height * .9);
            }
        }
    });
}
}  // namespace mechanicaldesk

namespace mechanicaldesk {
auto BasicSpec::clock() const -> clockplugin::Spec {
    return {id,
            kind == BasicKind::Analog,
            int(rows),
            int(columns),
            kind == BasicKind::Flip,
            kind == BasicKind::Lcd ? clockplugin::Display::Lcd : clockplugin::Display::Classic};
}

bool BasicSpec::hasGears() const {
    return !clockGears(*this).empty();
}
}  // namespace mechanicaldesk
