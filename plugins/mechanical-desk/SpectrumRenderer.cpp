#include <CyberCanvas/Path.h>

#include <algorithm>

#include "plugins/mechanical-desk/Skin.h"
#include "plugins/mechanical-desk/controllers/widget/Widget.h"

namespace mechanicaldesk_widget {
using mechanicaldesk::Skin;

Canvas::Canvas() : skin_(std::make_unique<Skin>()) {}

Canvas::~Canvas() = default;

void Canvas::bind(const CdCreateContext& context, std::function<void(uint32_t)> action) {
    skin_->bind(context, std::move(action));
}

void Canvas::pause(bool paused) {
    skin_->pause(paused);
}

void Canvas::input(const CdInput& event) {
    skin_->input(event);
}

void Canvas::cancelInput() {
    skin_->cancel();
}

void Canvas::syncInput(Spec, const Media&, CdRect safe, const Photo&, AlbumPlayback) {
    skin_->controls(safe, {});
}

bool Canvas::pendingImages() const {
    return skin_->pending();
}

bool Canvas::savePng(const std::wstring& path, const CdFrame& frame) {
    return skin_->save(path, frame);
}

bool Canvas::render(Spec, const cdsdk::Settings& settings, const Spectrum& spectrum, const Photo&, const Photo&, float,
                    Date, int, const CdFrame& frame, CdRect safe, const Media&, int, const CdInputStats&,
                    const widgetplugin::CounterDrums*, AlbumPlayback) {
    return skin_->render(
        frame, safe,
        [&](auto& canvas) {
            const auto area = skin_->region("plot");
            constexpr unsigned rodsPerColumn = 10;
            const unsigned count = skin_->columns() * rodsPerColumn - 1;
            D2D1_MATRIX_3X2_F transform{};
            canvas.target->GetTransform(&transform);
            const double pitch = area.width / count, diameter = std::min(pitch * .65, area.height * .16);
            const double pixelAspect = transform._22 / transform._11;
            const double ballWidth = diameter * pixelAspect;
            const double bottom = area.y + area.height;
            const double travel = area.height - diameter;
            const double bandStep = double(Spectrum::count - 1) / (count - 1);
            const bool showPeaks = settings.at("peaks").integer != 0;
            // Every column shares the same two sprites and decode sizes.
            cybercanvas::Rect rodBounds{0, area.y + diameter, pitch * .34, travel};
            cybercanvas::Rect ballBounds{0, 0, ballWidth, diameter};
            const auto rod = skin_->preparePart(canvas, "rod", rodBounds);
            const auto ball = showPeaks ? skin_->preparePart(canvas, "ball", ballBounds) : nullptr;
            if (rod) {
                // The original fractional clips are disjoint columns. A single antialiased
                // mask preserves the rod texture coordinates and the fractional top edge.
                auto mask = canvas.path();
                for (unsigned i = 0; i < count; ++i) {
                    const auto level = std::clamp(double(spectrum.sample(i * bandStep)), 0., 1.);
                    const auto top = bottom - std::max(2., travel * level);
                    const auto left = area.x + i * pitch;
                    mask.moveTo({left, top})
                        .lineTo({left + pitch, top})
                        .lineTo({left + pitch, bottom})
                        .lineTo({left, bottom})
                        .close();
                }
                canvas.masked(mask, [&] {
                    for (unsigned i = 0; i < count; ++i) {
                        rodBounds.x = area.x + (i + .5) * pitch - rodBounds.width / 2;
                        canvas.image(*rod, rodBounds, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
                    }
                });
            }
            for (unsigned i = 0; i < count; ++i) {
                const double p = i * bandStep;
                const double x = area.x + (i + .5) * pitch;
                canvas.box(x - pitch * .26, bottom - 3, pitch * .52, 6, 1, mechanicaldesk::kBrass);
                if (ball) {
                    const double peak = std::clamp(double(spectrum.sample(p, true)), 0., 1.);
                    ballBounds.x = x - ballWidth / 2;
                    ballBounds.y = bottom - diameter - travel * peak;
                    canvas.image(*ball, ballBounds, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
                }
            }
        },
        {}, true);
}
}  // namespace mechanicaldesk_widget
