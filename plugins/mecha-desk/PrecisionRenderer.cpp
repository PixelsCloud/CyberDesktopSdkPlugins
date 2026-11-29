#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

#include "plugins/mecha-desk/controllers/precision/Clock.h"

namespace aeris_precision {
using aerisskin::Canvas;

namespace {

void paintCrescent(Canvas& art, aerisskin::Point center, double radius) {
    // Join the two circular arcs at their tips, with the open side tilted upward.
    const aerisskin::Point upperTip{center.x - .134 * radius, center.y - .991 * radius};
    const aerisskin::Point lowerTip{center.x + .885 * radius, center.y + .465 * radius};
    const double cutoutRadius = .9 * radius;
    auto moon = art.path();
    moon.moveTo(lowerTip)
        .arcTo(upperTip, {radius, radius}, 0, cybercanvas::ArcSweep::Clockwise, cybercanvas::ArcSize::Large)
        .arcTo(lowerTip, {cutoutRadius, cutoutRadius}, 0, cybercanvas::ArcSweep::CounterClockwise)
        .close();
    art.fill(moon, 0xbc8227ff);
}

void paintMoonPhase(Canvas& art, aerisskin::Point center, double radius, double phase, uint32_t shadow, uint32_t lit) {
    art.oval(center.x, center.y, radius, radius, shadow);
    const double terminator = std::cos(phase * 2 * std::numbers::pi);
    const double side = phase < .5 ? 1 : -1;
    const auto edge = [&](int step, double projection) {
        const double y = -radius + step * radius / 16;
        return aerisskin::Point{center.x + side * projection * std::sqrt(std::max(0., radius * radius - y * y)),
                                center.y + y};
    };
    auto moon = art.path();
    moon.moveTo(edge(0, 1));
    for (int step = 1; step <= 32; ++step) {
        moon.lineTo(edge(step, 1));
    }
    for (int step = 31; step >= 0; --step) {
        moon.lineTo(edge(step, terminator));
    }
    moon.close();
    art.fill(moon, lit);
}

}  // namespace

Renderer::Renderer(Kind kind, const std::filesystem::path& assets)
    : skin_(std::make_unique<aerisskin::Skin>(assets)), kind_(kind) {}

void Renderer::bind(const CdCreateContext& context) {
    skin_->bind(context);
}

void Renderer::appearance(const cdsdk::Settings& settings) {
    skin_->appearance(settings);
    CdSettingValue value{sizeof(CdSettingValue)};
    if (settings.get("hand_color", &value, sizeof(value)) == CD_OK) {
        const auto selected = uint32_t(value.integer);
        handColor_ = selected == 0xc3d6dcff ? skin_->palette("dialInk", selected) : selected;
    }
    if (settings.get("seconds_color", &value, sizeof(value)) == CD_OK) {
        secondsColor_ = uint32_t(value.integer);
    }
}

bool Renderer::poll() {
    return skin_->poll();
}

bool Renderer::pending() const {
    return skin_->pending();
}

void Renderer::pause(bool paused) {
    skin_->pause(paused);
}

cdsdk::ImageSlotStats Renderer::assets() const {
    return skin_->imageStats();
}

aerisskin::View Renderer::view(CdRect safe, cybercanvas::Size world) {
    return skin_->view(safe, world);
}

void Renderer::draw(Canvas& c, const State& state, const Options& options, double scale) {
    const auto dialSurface = skin_->region("dialSurface");
    const bool separateMoon = dialSurface.width > 0;
    if (options.background) {
        skin_->worldBackdrop(c, false);
        if (separateMoon) {
            // Cover the moon baked into the original dial artwork without covering the bezel.
            skin_->artLayer(c, [&](auto& art) {
                const double x = dialSurface.x + dialSurface.width / 2;
                const double y = dialSurface.y + dialSurface.height / 2;
                const cybercanvas::Size radii{dialSurface.width / 2, dialSurface.height / 2};
                auto face = art.path();
                face.moveTo({x + radii.width, y})
                    .arcTo({x - radii.width, y}, radii)
                    .arcTo({x + radii.width, y}, radii)
                    .close();
                art.masked(face, [&] {
                    art.gradientBox(dialSurface, 0, 0xf8f8f5ff, 0xf3f3eeff);
                });
            });
        }
    }
    const bool light = kind_ == Kind::Dress;
    const uint32_t ink = skin_->palette("dialInk", skin_->foreground(light ? 0x273e4dff : 0xd9f0e8ff));
    if (skin_->terminal() && skin_->region("readout0").width > 0) {
        skin_->artLayer(c, [&](auto& art) {
            const auto r = skin_->region("readout0");
            const int hour = int(state.hour / 30) % 12, minute = int(state.minute / 6) % 60;
            skin_->label(art, std::format(L"{:02}:{:02}", hour ? hour : 12, minute), r, r.height * .85, ink);
        });
        return;
    }
    const double radius = 500;
    if (kind_ == Kind::Skeleton && options.detail) {
        // Preserve the authored metal teeth, spokes and engraving. Each wheel is a
        // cropped native-DPI image with an independent pivot, mask and gear ratio.
        skin_->artLayer(c, [&](auto& art) {
            constexpr std::array<unsigned, 7> teeth{44, 36, 32, 30, 28, 22, 48};
            for (size_t i = 0; i < teeth.size(); ++i) {
                const auto name = "gear" + std::to_string(i);
                const auto r = skin_->region(name);
                if (r.width <= 0) {
                    continue;
                }
                const double radius = r.width / 2;
                art.saved([&] {
                    art.translate(r.x + radius, r.y + radius);
                    auto mask = art.path();
                    mask.moveTo({radius, 0})
                        .arcTo({-radius, 0}, {radius, radius})
                        .arcTo({radius, 0}, {radius, radius})
                        .close();
                    art.masked(mask, [&] {
                        art.rotate(gearAngle(state.mechanismSeconds, teeth[i], i != teeth.size() - 1));
                        skin_->part(art, name, {-radius, -radius, r.width, r.height}, true);
                    });
                });
            }
        });
    }
    if (!skin_->feature("nativeDial")) {
        for (unsigned i = 0; i < 60; ++i) {
            if (light && !separateMoon && i >= 26 && i <= 34) {
                continue;
            }
            const double a = i * std::numbers::pi / 30, inner = i % 5 ? .91 : .84;
            const double tick = radius * (i % 5 ? .009 : .022);
            c.line(500 + std::sin(a) * radius * inner, 500 - std::cos(a) * radius * inner,
                   500 + std::sin(a) * radius * .96, 500 - std::cos(a) * radius * .96, ink,
                   skin_->terminal() ? std::max((i % 5 ? .65 : 1.) / scale, tick) : tick);
        }
        for (unsigned hour = 1; hour <= 12; ++hour) {
            if ((hour % 3 != 0) || (light && hour == 6) || kind_ == Kind::Skeleton ||
                (hour == 3 && skin_->region("date").width > 0)) {
                continue;
            }
            const double a = hour * std::numbers::pi / 6;
            const double x = 500 + std::sin(a) * radius * .70, y = 500 - std::cos(a) * radius * .70;
            skin_->label(c, std::to_wstring(hour), {x - radius * .20, y - radius * .14, radius * .40, radius * .28},
                         std::max(radius * .18, 13. / scale), ink);
        }
    }
    if (light && options.detail && (separateMoon || skin_->feature("nativeDial") || skin_->feature("falconMoon"))) {
        skin_->artLayer(c, [&](auto& art) {
            const auto r = skin_->region("moon");
            if (r.width <= 0 || r.height <= 0) {
                return;
            }
            const double x = r.x + r.width / 2, y = r.y + r.height / 2;
            const double radius = std::min(r.width, r.height) * .46;
            if (separateMoon) {
                paintCrescent(art, {x, y}, radius);
                return;
            }
            art.clipped(r, [&] {
                art.oval(x, y, radius, radius, 0xD9BD7AFF);
                const double shift = std::cos(state.lunarPhase * 2 * std::numbers::pi) * radius * 1.6;
                art.oval(x + shift, y, radius * .96, radius * .96, 0x152634FF);
            });
        });
    }
    if (skin_->terminal() && light && options.detail) {
        constexpr double moonX = 500, moonY = 755, moonRadius = 82;
        paintMoonPhase(c, {moonX, moonY}, moonRadius, state.lunarPhase, 0x172c34ff, 0xe2f8ffff);
        c.oval(moonX, moonY, moonRadius, moonRadius, 0x00c8d2ff, 4);
    }
    const auto hand = [&](double angle, double length, double weight, uint32_t color) {
        const double a = angle * std::numbers::pi / 180;
        const double width = std::max(weight < .02 ? .9 / scale : 1.4 / scale, radius * weight);
        if (kind_ == Kind::Skeleton) {
            c.line(500, 500, 500 + std::sin(a) * radius * length, 500 - std::cos(a) * radius * length, 0x142737ff,
                   width + 1.5 / scale);
        }
        c.line(500, 500, 500 + std::sin(a) * radius * length, 500 - std::cos(a) * radius * length, color, width);
    };
    hand(state.hour, .53, .038, handColor_ ? handColor_ : skin_->palette("hand", ink));
    hand(state.minute, .78, .026, handColor_ ? handColor_ : skin_->palette("hand", ink));
    if (options.seconds) {
        hand(state.second, .88, .009, secondsColor_ ? secondsColor_ : skin_->palette("seconds", 0x529bacff));
    }
    c.oval(500, 500, radius * .035, radius * .035, 0x529bacff);
    skin_->artLayer(c, [&](auto& art) {
        const auto seconds = skin_->region("secondsValue");
        if (seconds.width > 0) {
            const int value = int(state.second / 6.) % 60;
            skin_->label(art, std::format(L"{:02}", value), seconds, seconds.height * .94, 0xe6f9fcff);
            skin_->label(art, L"s", skin_->region("secondsUnit"), 6., 0x00e7efff);
        }
        const auto r = skin_->region("date");
        if (r.width > 0) {
            if (skin_->folder() == "dive-clock-2x2") {
                art.box(r.x, r.y, r.width, r.height, 1.5, 0x19364bff);
                art.strokeBox(r, 1.5, 0x91d7e2ff, {.width = .6});
            }
            skin_->label(art, std::to_wstring(state.day), r, r.height * .8, ink);
        }
    });
}
}  // namespace aeris_precision
