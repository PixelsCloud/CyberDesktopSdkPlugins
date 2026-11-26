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
            for (unsigned i = 0; i < count; ++i) {
                const double p = i * bandStep;
                const double level = std::clamp(double(spectrum.sample(p)), 0., 1.);
                const double x = area.x + (i + .5) * pitch;
                if (rod) {
                    const double h = std::max(2., travel * level);
                    rodBounds.x = x - rodBounds.width / 2;
                    canvas.clipped({x - pitch / 2, bottom - h, pitch, h}, [&] {
                        canvas.image(*rod, rodBounds, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
                    });
                }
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
