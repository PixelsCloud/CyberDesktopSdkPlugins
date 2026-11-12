#include "plugins/widget-suite/ModernPlayer.h"

#include <CyberCanvas/Image.h>
#include <CyberCanvas/Widgets.h>
#include <Windows.h>
#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/Language.h>
#include <sdk/Settings.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

#include "plugins/widget-suite/Widget.h"

namespace widgetplugin {
namespace {
std::wstring_view trimmed(std::wstring_view value) {
    const auto first = value.find_first_not_of(L" \t\r\n");
    if (first == value.npos) {
        return {};
    }
    return value.substr(first, value.find_last_not_of(L" \t\r\n") - first + 1);
}

cybercanvas::Rect rect(CdRect r) {
    return {r.x, r.y, r.width, r.height};
}

void label(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& value, CdRect area, double size,
           uint32_t ink, bool center = false, bool medium = false) {
    auto font = cdsdk::textStyle(fonts, size, center);
    if (medium) {
        font.weight = cybercanvas::FontWeight::Medium;
    }
    cybercanvas::Label item{rect(area), cdsdk::displayText(value), font, ink};
    item.fit = true;
    item.minimumSize = std::min(size, size * .9);
    item.draw(canvas);
}

std::wstring timestamp(double value) {
    const auto total = int(std::clamp(value, 0., 359999.));
    return std::to_wstring(total / 60) + L":" + (total % 60 < 10 ? L"0" : L"") + std::to_wstring(total % 60);
}
}  // namespace

PlayerCaption modernPlayerCaption(const Media& media) {
    PlayerCaption result;
    auto title = trimmed(media.title);
    if (!title.empty() && (title.back() == L')' || title.back() == L'）')) {
        int depth = 0;
        for (size_t offset = title.size(); offset > 0; --offset) {
            const auto ch = title[offset - 1];
            if (ch == L')' || ch == L'）') {
                ++depth;
            } else if (ch == L'(' || ch == L'（') {
                if (--depth == 0) {
                    const auto prefix = trimmed(title.substr(0, offset - 1));
                    const auto suffix = trimmed(title.substr(offset));
                    if (!prefix.empty() && suffix.size() > 1) {
                        result.suffix = title.substr(offset - 1);
                        title = prefix;
                    }
                    break;
                }
            }
        }
    }
    result.title = title;
    if (!result.suffix.empty()) {
        result.detail = trimmed(std::wstring_view(result.suffix).substr(1, result.suffix.size() - 2));
    }
    const auto artist = trimmed(media.artist);
    if (!artist.empty()) {
        if (!result.detail.empty()) {
            result.detail += L" · ";
        }
        result.detail += artist;
    }
    return result;
}

PlayerLayout arrangeModernPlayer(Spec spec, double width, double height) {
    PlayerLayout result;
    const bool tall = spec.columns == 2;
    const double rw = tall ? 148 : 308, rh = spec.rows == 1 ? 88 : 188;
    const double s = std::max(.01, std::min(width / rw, height / rh));
    const double ox = (width - rw * s) / 2, oy = (height - rh * s) / 2 + (tall ? -.5 : spec.rows > 1 ? -1.75 : 0) * s;
    const auto box = [&](double x, double y, double w, double h) {
        return CdRect{ox + x * s, oy + y * s, w * s, h * s};
    };
    double cx = 0, cy = 0, diameter = 0, gap = 0;
    if (spec.rows == 1) {
        result.cover = box(12, 12, 64, 64);
        result.title = box(88, 11, 208, 20);
        result.artist = box(88, 33, 110, 14);
        result.timeline = box(88, 73.5, 208, 2.5);
        result.titleSize = float(13 * s);
        result.detailSize = float(10 * s);
        cx = 255;
        cy = 52;
        diameter = 28;
        gap = 31;
    } else if (tall) {
        result.cover = box(32, 12, 84, 84);
        result.title = box(14, 102, 120, 18);
        result.artist = box(14, 120, 120, 14);
        result.timeline = box(14, 174.5, 120, 2.5);
        result.titleSize = float(12.5 * s);
        result.detailSize = float(9.5 * s);
        cx = 74;
        cy = 152;
        diameter = 30;
        gap = 41;
    } else {
        result.cover = box(18, 16, 120, 120);
        result.title = box(158, 18, 138, 18);
        result.artist = box(158, 63, 138, 15);
        result.album = box(158, 84, 138, 13);
        result.source = box(158, 103, 138, 13);
        result.elapsed = box(16, 155, 70, 14);
        result.duration = box(222, 155, 70, 14);
        result.timeline = box(16, 173, 276, 2.5);
        result.titleSize = float(13 * s);
        result.detailSize = float(11 * s);
        cx = 226;
        cy = 135;
        diameter = 30;
        gap = 44;
    }
    for (int index = 0; index < 3; ++index) {
        const double side = index == 1 ? diameter : 24;
        result.buttons[size_t(index)] = box(cx + (index - 1) * gap - side / 2, cy - side / 2, side, side);
    }
    return result;
}

struct ModernPlayer::Impl {
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    Microsoft::WRL::ComPtr<ID2D1EllipseGeometry> mask;
    std::wstring title, artist, album, source, albumCaption, sourceCaption;
    PlayerCaption caption;
    bool english = false;
    std::array<cybercanvas::IconButton, 3> buttons{
        cybercanvas::IconButton{1, {0, 0, 1, 1}, "skip-back"},
        cybercanvas::IconButton{2, {0, 0, 1, 1}, "pause", {}, cybercanvas::ButtonStyle::Filled},
        cybercanvas::IconButton{3, {0, 0, 1, 1}, "skip-forward"}};
    void sync(const Media&, bool);
    void disc(cdsdk::Canvas&, cdsdk::Controls&, CdRect, const Media&, const cdsdk::WidgetAppearance&);
};

void ModernPlayer::Impl::sync(const Media& media, bool en) {
    if (title != media.title || artist != media.artist) {
        title = media.title;
        artist = media.artist;
        caption = modernPlayerCaption(media);
    }
    if (album != media.album || english != en) {
        album = media.album;
        albumCaption = album.empty() ? L"" : (en ? L"Album · " : L"专辑 · ") + album;
    }
    if (source != media.source || english != en) {
        source = media.source;
        sourceCaption = playerName(source, en);
    }
    english = en;
}

void ModernPlayer::Impl::disc(cdsdk::Canvas& canvas, cdsdk::Controls& controls, CdRect area, const Media& media,
                              const cdsdk::WidgetAppearance& style) {
    if (factory.Get() != canvas.factory.Get()) {
        factory = canvas.factory;
        cdsdk::require(factory->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F(0, 0), .69f, .69f),
                                                      mask.ReleaseAndGetAddressOf()));
    }
    const double radius = area.width / 2, cx = area.x + radius, cy = area.y + radius;
    canvas.saved([&] {
        canvas.translate(cx, cy);
        canvas.scale(radius, radius);
        canvas.oval(0, 0, 1, 1, 0x1B222BFF);
        for (int n = 0; n < 7; ++n) {
            const float r = float(.75 + .032 * n);
            canvas.ink(n % 3 == 0 ? 0x3A4654FF : 0x2A3440FF);
            canvas.target->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(0, 0), r, r), canvas.brush.Get(),
                                       float(.35 / radius));
        }
        if (media.cover.bitmap) {
            canvas.masked(mask.Get(), [&] {
                canvas.saved([&] {
                    canvas.rotate(media.recordDegrees);
                    canvas.image(*media.cover.bitmap, CdRect{-.69, -.69, 1.38, 1.38},
                                 {.fit = cybercanvas::ImageFit::Cover, .clip = false});
                });
            });
        } else {
            canvas.oval(0, 0, .69, .69, cdsdk::mixColor(style.surface, style.accent, .18));
        }
        canvas.oval(0, 0, std::max(.7 / radius, .022), std::max(.7 / radius, .022), 0xD6DEE8FF);
    });
    if (!media.cover.bitmap) {
        controls.icons.paint(canvas, {cx - radius * .26, cy - radius * .26, radius * .52, radius * .52}, "music-2",
                             style.secondary);
    }
}

ModernPlayer::ModernPlayer() : impl_(std::make_unique<Impl>()) {}

ModernPlayer::~ModernPlayer() = default;

void ModernPlayer::draw(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, cdsdk::Controls& controls, Spec spec,
                        const cdsdk::Settings& settings, const cdsdk::WidgetAppearance& style, const Media& media,
                        double width, double height, int pressed) {
    const bool english = settings.at("language").text == "en", tall = spec.columns == 2,
               large = spec.rows == 2 && !tall;
    auto& p = *impl_;
    p.sync(media, english);
    const auto layout = arrangeModernPlayer(spec, width, height);
    const double s = layout.titleSize / (tall ? 12.5 : 13);
    cdsdk::widgetBackground(canvas, style, {0, 0, width, height});
    p.disc(canvas, controls, layout.cover, media, style);
    label(canvas, fonts, p.caption.title.empty() ? (english ? L"No music playing" : L"暂无播放歌曲") : p.caption.title,
          layout.title, layout.titleSize, style.foreground, tall, true);
    if (large && !p.caption.suffix.empty()) {
        auto suffix = layout.title;
        suffix.y += 18 * s;
        label(canvas, fonts, p.caption.suffix, suffix, 10.5 * s, style.foreground);
    }
    label(canvas, fonts, large ? media.artist : p.caption.detail, layout.artist, layout.detailSize, style.secondary,
          tall);
    if (large) {
        label(canvas, fonts, p.albumCaption, layout.album, 9 * s, style.secondary);
        label(canvas, fonts,
              media.commandResult < 0 && media.commandResult != CD_ERROR_BUSY
                  ? (english ? L"Command unavailable" : L"操作未成功")
                  : p.sourceCaption,
              layout.source, 9.5 * s, style.secondary);
    }
    auto theme = cybercanvas::WidgetTheme::light();
    theme.foreground = style.secondary;
    theme.surface = 0;
    theme.accent = style.accent;
    const auto accent = style.accent;
    theme.onAccent = (.2126 * (accent >> 24) + .7152 * ((accent >> 16) & 255) + .0722 * ((accent >> 8) & 255)) > 165
                         ? 0x233750FF
                         : 0xFFFFFFFF;
    constexpr uint32_t flags[]{CD_MEDIA_CAN_PREVIOUS, CD_MEDIA_CAN_TOGGLE, CD_MEDIA_CAN_NEXT};
    for (size_t index = 0; index < 3; ++index) {
        auto& button = p.buttons[index];
        button.bounds = rect(layout.buttons[index]);
        button.enabled =
            !media.source.empty() && (media.controls & flags[index]) && media.commandResult != CD_ERROR_BUSY;
        button.round = true;
        button.iconSize = (index == 1 ? 13.8 : 15) * s;
        if (index == 1) {
            button.icon = media.status == CD_MEDIA_PLAYING ? "pause" : "play";
        }
        auto visual = controls.visual(button.id);
        if (pressed == int(index + 1)) {
            visual.pressed = true;
            visual.feedback = 1;
        }
        button.draw(canvas, theme, controls.icons.painter(), visual);
    }
    if (settings.at("show_progress").integer) {
        const double position = mediaPosition(media, GetTickCount64());
        theme.track = style.track;
        theme.radius = 1.25 * s;
        cybercanvas::ProgressBar{rect(layout.timeline)}.draw(canvas, theme,
                                                             media.duration > 0 ? position / media.duration : 0);
        if (large) {
            label(canvas, fonts, media.source.empty() ? L"—" : timestamp(position), layout.elapsed, 9 * s,
                  style.secondary);
            auto font = cdsdk::textStyle(fonts, 9 * s, false);
            font.align = cybercanvas::TextAlign::End;
            cybercanvas::Label{rect(layout.duration), media.duration > 0 ? timestamp(media.duration) : L"—", font,
                               style.secondary}
                .draw(canvas);
        }
    }
}
}  // namespace widgetplugin
