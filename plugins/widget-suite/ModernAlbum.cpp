#include "plugins/widget-suite/ModernAlbum.h"

#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/Settings.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "plugins/widget-suite/Widget.h"

namespace widgetplugin {
namespace {
bool contains(cybercanvas::Rect r, double x, double y) {
    return x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height;
}

D2D1_RECT_F native(cybercanvas::Rect r) {
    return D2D1::RectF(float(r.x), float(r.y), float(r.x + r.width), float(r.y + r.height));
}

void label(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& value, cybercanvas::Rect r,
           double size, uint32_t color, bool center = false) {
    cdsdk::label(fonts, value, size, native(r), color, center).draw(canvas);
}
}  // namespace

ModernAlbumLayout arrangeModernAlbum(double width, double height, double radius) {
    ModernAlbumLayout result;
    result.frame = {0, 0, std::max(0., width), std::max(0., height)};
    result.radius = std::clamp(radius, 0., std::max(0., std::min(width, height) / 2));
    const double rim = std::min(2., std::max(0., std::min(width, height) / 12));
    result.photo = {rim, rim, std::max(0., width - rim * 2), std::max(0., height - rim * 2)};
    const double inset = std::min(8., std::max(0., width / 12));
    const double barHeight = std::clamp(height * .14, 22., 30.);
    result.toolbar = {rim + inset, height - rim - inset - barHeight, std::max(0., width - 2 * (rim + inset)),
                      barHeight};
    const double counterWidth = std::clamp(width * .2, 50., 72.);
    result.counter = {result.toolbar.x + result.toolbar.width - counterWidth, result.toolbar.y, counterWidth,
                      barHeight};
    result.caption = {result.toolbar.x + 4, result.toolbar.y, std::max(0., result.toolbar.width - counterWidth - 14),
                      barHeight};
    const double side = std::min(28., barHeight);
    const double gap = std::clamp(width * .025, 4., 10.);
    const double controlsRight = result.counter.x - 8;
    const double center = result.toolbar.x + (controlsRight - result.toolbar.x) / 2;
    for (int index = 0; index < 3; ++index) {
        result.buttons[size_t(index)] = {center + (index - 1) * (side + gap) - side / 2,
                                         result.toolbar.y + (barHeight - side) / 2, side, side};
    }
    return result;
}

bool modernAlbumPhotoHit(const ModernAlbumLayout& layout, double x, double y, bool counter) {
    return contains(layout.photo, x, y) && !contains(layout.toolbar, x, y) &&
           (!counter || !contains(layout.counter, x, y));
}

struct ModernAlbumView::Impl {
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> mask;
    cybercanvas::Rect photo;
    double radius = -1;

    void prepare(cdsdk::Canvas& canvas, const ModernAlbumLayout& layout);
};

void ModernAlbumView::Impl::prepare(cdsdk::Canvas& canvas, const ModernAlbumLayout& layout) {
    const double nextRadius = std::max(0., layout.radius - 2);
    const auto r = layout.photo;
    if (mask && factory.Get() == canvas.factory.Get() && photo.x == r.x && photo.y == r.y && photo.width == r.width &&
        photo.height == r.height && radius == nextRadius) {
        return;
    }
    factory = canvas.factory;
    photo = r;
    radius = nextRadius;
    mask.Reset();
    cdsdk::require(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(native(r), float(radius), float(radius)),
                                                           mask.GetAddressOf()));
}

ModernAlbumView::ModernAlbumView() : impl_(std::make_unique<Impl>()) {}

ModernAlbumView::~ModernAlbumView() = default;

void ModernAlbumView::draw(cdsdk::Canvas& canvas, cdsdk::WindowsFonts& fonts, cdsdk::Controls& controls,
                           const cdsdk::WidgetAppearance& appearance, const cdsdk::Settings& settings,
                           const ModernAlbumLayout& layout, const Photo& photo, const Photo& previous, float fade,
                           AlbumPlayback playback, bool hovered) {
    auto frame = appearance;
    frame.radius = layout.radius;
    cdsdk::widgetBackground(canvas, frame, layout.frame);
    impl_->prepare(canvas, layout);
    canvas.masked(impl_->mask.Get(), [&] {
        canvas.box(layout.photo.x, layout.photo.y, layout.photo.width, layout.photo.height,
                   std::max(0., layout.radius - 2), cdsdk::mixColor(appearance.surface, appearance.foreground, .035));
        const bool cover = settings.at("fit").text == "cover";
        const auto drawPhoto = [&](const Photo& value, float opacity) {
            if (value.bitmap) {
                canvas.image(
                    *value.bitmap, {layout.photo.x, layout.photo.y, layout.photo.width, layout.photo.height},
                    {cover ? cybercanvas::ImageFit::Cover : cybercanvas::ImageFit::Contain, 0, 1, opacity, false});
            }
        };
        if (previous.bitmap && fade < 1) {
            drawPhoto(previous, 1);
        }
        drawPhoto(photo, previous.bitmap ? std::clamp(fade, 0.f, 1.f) : 1);
        if (!photo.bitmap) {
            const bool english = settings.at("language").text == "en";
            const double edge = std::clamp(layout.photo.height * .21, 22., 42.);
            const double centerX = layout.photo.x + layout.photo.width / 2;
            controls.icons.paint(
                canvas, {centerX - edge / 2, layout.photo.y + layout.photo.height * .34 - edge / 2, edge, edge},
                "image", appearance.secondary);
            label(canvas, fonts, english ? L"Choose a photo folder in settings" : L"请在设置中选择照片文件夹",
                  {layout.photo.x + 12, layout.photo.y + layout.photo.height * .53, layout.photo.width - 24, 28}, 12,
                  appearance.secondary, true);
            return;
        }
        const bool counter = settings.at("counter").integer != 0;
        const bool active = hovered || controls.hasFocus();
        const bool caption = settings.at("show_filename").integer != 0 && !photo.filename.empty();
        const auto count = std::to_wstring(photo.index + 1) + L" / " + std::to_wstring(photo.count);
        const double fontSize = std::clamp(layout.toolbar.height * .46, 10., 13.);
        if (active) {
            const auto bar = layout.toolbar;
            const uint32_t fill = (cdsdk::mixColor(appearance.surface, 0x102630FF, .68) & 0xFFFFFF00) | 0xC4;
            canvas.box(bar.x, bar.y, bar.width, bar.height, bar.height / 2, fill);
            for (unsigned index = 0; index < 3; ++index) {
                const auto button = layout.buttons[index];
                const auto visual = controls.visual(index + 1);
                const bool enabled = index == 1 || (photo.count > 1 && !playback.pending);
                if (enabled && (visual.hovered || visual.pressed)) {
                    const uint32_t highlight = (appearance.accent & 0xFFFFFF00) | (visual.pressed ? 0xB0 : 0x64);
                    canvas.box(button.x, button.y, button.width, button.height, button.width / 2, highlight);
                }
                const double edge = std::min(16., button.width * .6);
                controls.icons.paint(
                    canvas, {button.x + (button.width - edge) / 2, button.y + (button.height - edge) / 2, edge, edge},
                    index == 0        ? "chevron-left"
                    : index == 2      ? "chevron-right"
                    : playback.paused ? "play"
                                      : "pause",
                    enabled ? 0xFFFFFFFF : 0xFFFFFF65);
            }
        } else if (caption || counter) {
            const auto bar = layout.toolbar;
            const D2D1_GRADIENT_STOP stops[]{{0, cybercanvas::color(0x0B172000)}, {1, cybercanvas::color(0x0B172055)}};
            const auto gradient =
                canvas.linearGradient({0, bar.y - 8}, {0, layout.photo.y + layout.photo.height}, stops);
            canvas.target->FillRectangle(
                D2D1::RectF(float(layout.photo.x), float(bar.y - 8), float(layout.photo.x + layout.photo.width),
                            float(layout.photo.y + layout.photo.height)),
                gradient.Get());
            if (counter) {
                const auto r = layout.counter;
                canvas.box(r.x, r.y, r.width, r.height, r.height / 2, 0x112530A0);
            }
            if (caption) {
                label(canvas, fonts, photo.filename, layout.caption, fontSize, 0xFFFFFFFF);
            }
        }
        if (counter) {
            label(canvas, fonts, count, layout.counter, fontSize, 0xFFFFFFFF, true);
        }
    });
}
}  // namespace widgetplugin
