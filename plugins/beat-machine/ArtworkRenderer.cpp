#include "plugins/beat-machine/ArtworkRenderer.h"

#include <CyberCanvas/PanelLayout.h>

#include <cmath>
#include <numbers>

#include "plugins/beat-machine/Machine.h"
#include "plugins/beat-machine/Model.h"
#include "plugins/mecha-desk/Skin.h"

namespace beatmachine {
struct ArtworkRenderer::Impl {
    aerisskin::Skin skin;

    explicit Impl(const std::filesystem::path& assets) : skin(assets) {}
};

ArtworkRenderer::ArtworkRenderer(const std::filesystem::path& assets) : impl_(std::make_unique<Impl>(assets)) {}

ArtworkRenderer::~ArtworkRenderer() = default;

void ArtworkRenderer::bind(const CdCreateContext& context) {
    impl_->skin.bind(context);
}

bool ArtworkRenderer::poll() {
    return impl_->skin.poll();
}

bool ArtworkRenderer::pending() const {
    return impl_->skin.pending();
}

cdsdk::ImageSlotStats ArtworkRenderer::stats() const {
    return impl_->skin.imageStats();
}

void ArtworkRenderer::pause(bool value) {
    impl_->skin.pause(value);
}

cybercanvas::SceneViewport ArtworkRenderer::viewport(CdRect safe, cybercanvas::Size world) {
    const auto view = impl_->skin.view(safe, world);
    return {
        {view.origin.x, view.origin.y, world.width * view.scale, world.height * view.scale}, view.origin, view.scale};
}

void ArtworkRenderer::draw(cybercanvas::Canvas& c, const Model& model, const Appearance& appearance) {
    auto& skin = impl_->skin;
    if (appearance.background) {
        skin.worldBackdrop(c, false);
    }
    const auto rail = [&](const Segment& segment) {
        c.line(segment.first.x, segment.first.y + 1.5, segment.second.x, segment.second.y + 1.5, 0x2F2116FF,
               segment.radius * 2 + 3);
        c.line(segment.first.x, segment.first.y, segment.second.x, segment.second.y, 0xB98A4EFF, segment.radius * 2);
        c.line(segment.first.x, segment.first.y - 1, segment.second.x, segment.second.y - 1, 0xF0D29CFF, 1.2);
    };
    // The first three segments are collision guards. The authored brass frame
    // supplies their visible enclosure; draw only the working route itself.
    for (size_t i = 3; i < model.rails().size(); ++i) {
        rail(model.rails()[i]);
    }
    for (size_t i = 0; i < model.pistons().size(); ++i) {
        const auto& piston = model.pistons()[i];
        const auto state = model.state(piston.body);
        const double x = state.position.x * kUnits, y = state.position.y * kUnits;
        const double half = i == 4 ? 25 : model.compact() ? 34 : 47;
        if (i == 4) {
            c.saved([&] {
                c.translate(x, y);
                c.rotate(-.55 * 180 / std::numbers::pi);
                skin.part(c, "base", {-15, 14, 30, 55});
                skin.part(c, "cap", {-half, -8, half * 2, 14});
            });
            continue;
        }
        skin.part(c, "base", {piston.rest.x - half, 278, half * 2, 50});
        auto coil = c.path();
        coil.moveTo({x, y + 6});
        for (unsigned i = 1; i <= 32; ++i) {
            const double t = i / 32.;
            coil.lineTo({x + std::sin(t * 12 * std::numbers::pi) * half * .24, y + 6 + (285 - y) * t});
        }
        c.stroke(coil, 0xC39A60FF, {.width = 2.2});
        skin.part(c, "cap", {x - half, y - 8, half * 2, 22});
    }
    for (const auto& paddle : model.paddles()) {
        const auto state = model.state(paddle.body);
        const double length = model.compact() ? 70 : 105;
        const double materialScale = length / std::hypot(220., 59.);
        c.saved([&] {
            c.translate(paddle.rest.x, paddle.rest.y);
            c.rotate(state.angle * 180 / std::numbers::pi - 15);
            skin.part(c, "paddle",
                      {-46 * materialScale, -48 * materialScale, 289 * materialScale, 151 * materialScale});
        });
    }
    for (size_t i = 0; i < model.bumpers().size(); ++i) {
        const auto p = model.bumpers()[i];
        const double radius = model.compact() ? 25 : 30;
        skin.part(c, "bumper", {p.x - radius, p.y - radius, radius * 2, radius * 2});
        if (model.flashes()[i] > 0) {
            c.oval(p.x, p.y, radius + 2, radius + 2, 0xE6B56200 | uint32_t(model.flashes()[i] * 150), 2);
        }
    }
    for (const auto& ball : model.balls()) {
        const auto state = model.state(ball.body);
        const double x = state.position.x * kUnits, y = state.position.y * kUnits;
        skin.part(c, "ball", {x - kRadius, y - kRadius, kRadius * 2, kRadius * 2});
    }
    if (appearance.status != CD_DATA_READY) {
        const bool unavailable = appearance.status == CD_DATA_UNAVAILABLE || appearance.status == CD_DATA_ERROR;
        skin.label(c,
                   unavailable ? (appearance.english ? L"Audio unavailable" : L"音频设备不可用")
                               : (appearance.english ? L"Connecting audio" : L"连接音频"),
                   {model.width() * .48, 26, model.width() * .40, 24}, 20, 0xF4E5BDFF);
    }
}
}  // namespace beatmachine
