#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>
#include <numbers>
#include <stdexcept>
#include <string_view>

#include "plugins/koi-suite/FishArtwork.h"
#include "plugins/mecha-desk/Pond.h"

namespace aeris_pond {
namespace {
// Four simulation units per artwork pixel retain the mechanical fish's natural
// scale for fins, shadows and markings, with no image stretching.
constexpr std::array<PondSpec, 3> kPonds{{{{"com.cyberdesktop.koi.2x4", 4, 2}, {0, 0, 1080, 448}, 3},
                                          {{"com.cyberdesktop.koi.4x4", 4, 4}, {0, 0, 720, 912}, 5},
                                          {{"com.cyberdesktop.koi.3x6", 6, 3}, {0, 0, 1120, 448}, 5}}};

struct FloatingPlant {
    std::string_view part;
    aerisskin::Point center;
    double diameter;
    double projection;
};

constexpr FloatingPlant kFloatingPlants[]{
    {"lotusLeaf", {100, 129.5}, 20, .50}, {"lotusLeaf", {113, 139}, 23, .49}, {"lotusLeaf", {249, 94}, 21, .49},
    {"lotusLeaf", {236, 107}, 31, .53},   {"lotusLeaf", {272, 111}, 25, .50}, {"lotusLeaf", {250, 125}, 37, .55},
    {"lotusFlower", {258, 106}, 23, .74},
};

void paintFloatingPlants(aerisskin::Canvas& canvas, aerisskin::Skin& skin, double time) {
    double phase = 0;
    for (const auto& plant : kFloatingPlants) {
        const double x = time * .37 + phase, y = time * .29 + phase * 1.25;
        const aerisskin::Point center{plant.center.x + 2.5 * std::sin(x), plant.center.y + 1.4 * std::cos(y)};
        canvas.oval(center.x + .8, center.y + 1.3, plant.diameter * .47, plant.diameter * plant.projection * .46,
                    0x05344055);
        canvas.saved([&] {
            canvas.translate(center.x, center.y);
            canvas.scale(1, plant.projection);
            canvas.rotate(phase * 32 + 9 * std::sin(x + y));
            const double side = plant.diameter;
            skin.part(canvas, plant.part, {-side / 2, -side / 2, side, side}, true);
        });
        phase += 1.13;
    }
}

void paintOutlet(aerisskin::Canvas& canvas, aerisskin::Rect outlet, double time) {
    const double cx = outlet.x + outlet.width / 2, cy = outlet.y + outlet.height;
    for (unsigned ring = 0; ring < 4; ++ring) {
        const double phase = std::fmod(time * .71 + ring * .25, 1.);
        const double radius = 2.4 + phase * 37;
        const double strength = std::sin(std::numbers::pi * phase) * (1 - phase);
        canvas.oval(cx, cy, radius, radius * .48, 0xc1f8ff00 | uint32_t(strength * 178), .65);
    }
    auto flow = canvas.path();
    flow.moveTo({outlet.x + .6, outlet.y})
        .lineTo({outlet.x + outlet.width - .6, outlet.y})
        .lineTo({cx + 2.2, cy})
        .lineTo({cx - 2.2, cy})
        .close();
    canvas.fill(flow, 0x90ddec65);
    for (int strand = -1; strand <= 1; ++strand) {
        const double phase = std::fmod(time * 2.6 + (strand + 1) * .32, 1.);
        const double top = outlet.y + phase * outlet.height * .73;
        const double offset = strand * 2.;
        canvas.line(cx + offset, top, cx + offset * .57, std::min(cy, top + 4.2), 0xe6fdffe0, .62);
    }
    canvas.oval(cx, cy, 2.6, 1.1, 0xdcfeffa8, .64);
}
}  // namespace

const PondSpec& pondSpec(std::string_view id) {
    for (const auto& spec : kPonds) {
        if (id == spec.plate.id) {
            return spec;
        }
    }
    throw std::invalid_argument("Unknown AERIS POLAR pond");
}

cdsdk::Settings pondDefaults(const PondSpec& spec) {
    auto result =
        koiplugin::defaults({spec.plate.id, int(spec.plate.rows), int(spec.plate.columns), int(spec.fishCount)});
    result.define({{"blessings", CD_SETTING_TOGGLE, 0},
                   {"lighting", CD_SETTING_CHOICE, 0, 0, "day", 0, 0, {"theme", "day", "night"}},
                   {"color", CD_SETTING_COLOR, 0xec794cff}});
    return result;
}

struct PondFace::Impl {
    aerisskin::Skin skin;
    const PondSpec& spec;
    nlohmann::json mask;
    bool detailedFish = false;
    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> water;

    explicit Impl(const CdCreateContext& context, const PondSpec& value) : spec(value) {
        skin.bind(context);
        detailedFish = skin.feature("detailedFish");
        std::ifstream file(std::filesystem::u8path(context.plugin_directory) / "assets/skin.json");
        mask = nlohmann::json::parse(file).at("waterMask");
        if (mask.at("outline").size() < 3) {
            throw std::invalid_argument("Pond water outline has fewer than three vertices");
        }
        Microsoft::WRL::ComPtr<ID2D1Factory> nativeFactory;
        cybercanvas::require(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, nativeFactory.GetAddressOf()));
        prepare(nativeFactory.Get());
    }

    void prepare(ID2D1Factory* nativeFactory) {
        if (water && factory.Get() == nativeFactory) {
            return;
        }
        cybercanvas::Path path(nativeFactory);
        bool first = true;
        for (const auto& point : mask.at("outline")) {
            const cybercanvas::Point p{point[0].get<double>(), point[1].get<double>()};
            if (first) {
                path.moveTo(p);
                first = false;
            } else {
                path.lineTo(p);
            }
        }
        path.close();
        cybercanvas::Path holes(nativeFactory);
        for (const auto& hole : mask.at("holes")) {
            for (unsigned i = 0; i < 48; ++i) {
                const double angle = i * 2 * std::numbers::pi / 48;
                const cybercanvas::Point p{hole[0].get<double>() + std::cos(angle) * hole[2].get<double>(),
                                           hole[1].get<double>() + std::sin(angle) * hole[3].get<double>()};
                if (i == 0) {
                    holes.moveTo(p);
                } else {
                    holes.lineTo(p);
                }
            }
            holes.close();
        }
        Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
        cybercanvas::require(nativeFactory->CreatePathGeometry(water.ReleaseAndGetAddressOf()));
        cybercanvas::require(water->Open(sink.GetAddressOf()));
        cybercanvas::require(path.geometry(nativeFactory)
                                 ->CombineWithGeometry(holes.geometry(nativeFactory), D2D1_COMBINE_MODE_EXCLUDE,
                                                       nullptr, .25f, sink.Get()));
        cybercanvas::require(sink->Close());
        factory = nativeFactory;
    }

    bool contains(cybercanvas::Point point, double clearance = 0) const {
        if (!water) {
            return false;
        }
        BOOL inside = FALSE;
        cybercanvas::require(water->FillContainsPoint(D2D1::Point2F(float(point.x), float(point.y)), nullptr, &inside));
        BOOL touches = FALSE;
        if (inside && clearance > 0) {
            cybercanvas::require(water->StrokeContainsPoint(D2D1::Point2F(float(point.x), float(point.y)),
                                                            float(clearance * 2), nullptr, nullptr, .05f, &touches));
        }
        return inside != FALSE && !touches;
    }
};

PondFace::PondFace(const CdCreateContext& context, const PondSpec& spec)
    : impl_(std::make_unique<Impl>(context, spec)) {}

PondFace::~PondFace() = default;

void PondFace::onChange(std::function<void()> callback) {
    impl_->skin.onChange(std::move(callback));
}

void PondFace::pause(bool paused) {
    impl_->skin.pause(paused);
}

cybercanvas::Size PondFace::waterSize() const {
    const auto r = impl_->skin.region("water");
    return {r.width, r.height};
}

bool PondFace::contains(koiplugin::Vec point, double clearance) const {
    const auto r = impl_->skin.region("water");
    return impl_->contains({r.x + point.x, r.y + point.y}, clearance);
}

bool PondFace::ready() const {
    return impl_->skin.ready() && impl_->water.Get();
}

uint64_t PondFace::cacheBuilds() const {
    return impl_->skin.cacheBuilds();
}

bool PondFace::save(const std::filesystem::path& path, const CdFrame& frame) {
    return impl_->skin.save(path, frame);
}

std::optional<koiplugin::Vec> PondFace::hit(CdRect safe, double x, double y) const {
    auto& skin = impl_->skin;
    const auto care = skin.displayRegion("care", safe);
    if (x - safe.x >= care.x && y - safe.y >= care.y && x - safe.x < care.x + care.width &&
        y - safe.y < care.y + care.height) {
        const auto area = waterSize();
        return koiplugin::Vec{area.width / 2, area.height / 2};
    }
    const auto shown = skin.displayRegion("water", safe), native = skin.region("water");
    if (shown.width <= 0 || shown.height <= 0) {
        return {};
    }
    const double u = (x - safe.x - shown.x) / shown.width, v = (y - safe.y - shown.y) / shown.height;
    if (!impl_->contains({native.x + u * native.width, native.y + v * native.height})) {
        return {};
    }
    const auto area = waterSize();
    return koiplugin::Vec{u * area.width, v * area.height};
}

bool PondFace::render(const koiplugin::Scene& scene, const koiplugin::Appearance& appearance, const CdFrame& frame,
                      CdRect safe) {
    auto& skin = impl_->skin;
    return skin.render(frame, safe, [&](auto& canvas) {
        impl_->prepare(canvas.factory.Get());
        const auto r = skin.region("water");
        const auto outlet = skin.region("outlet");
        canvas.masked(impl_->water.Get(), [&] {
            if (outlet.width > 0) {
                canvas.gradientBox(r, 0, 0x154558ff, 0x10a4b7ff);
                skin.part(canvas, "waterSurface", r, true);
                canvas.gradientBox(r, 0, 0x06305f9f, 0x00649067);
            }
            if (appearance.night > 0) {
                canvas.box(r.x, r.y, r.width, r.height, 0, 0x09244400 | uint32_t(appearance.night * 125));
            }
            canvas.saved([&] {
                canvas.translate(r.x, r.y);
                canvas.scale(r.width / scene.width(), r.height / scene.height());
                if (appearance.shimmer > 0) {
                    for (unsigned i = 0; i < 24; ++i) {
                        const double phase = appearance.motionTime * .7 + i * .91;
                        const double opacity = std::pow(std::max(0., std::sin(phase)), 3) * appearance.shimmer * .28;
                        const double x = std::fmod(i * 173. + 79, scene.width()),
                                     y = std::fmod(i * 97. + 83, scene.height());
                        canvas.line(x, y, x + 16, y, 0xe0faff00 | uint32_t(opacity * 255), 3);
                    }
                }
                for (const auto& fish : scene.fish()) {
                    if (impl_->detailedFish) {
                        koiplugin::drawFish(canvas, fish, appearance.night, appearance.koiColor);
                    } else {
                        koiplugin::drawPlanFish(canvas, fish, appearance.koiColor);
                    }
                }
                for (const auto& ripple : scene.ripples()) {
                    const double radius = 12 + ripple.age * 58;
                    canvas.oval(ripple.center.x, ripple.center.y, radius, radius,
                                0xe0faff00 | uint32_t(std::clamp(1 - ripple.age / 2.4, 0., 1.) * 130), 1.2);
                }
                const auto& blessing = scene.blessing();
                if (appearance.blessings && blessing.word >= 0 && blessing.opacity() > 0) {
                    const auto word = koiplugin::kBlessingWords[size_t(blessing.word)];
                    const double size = koiplugin::blessingFontSize(float(r.width), float(r.height), word.size()) *
                                        scene.width() / r.width;
                    const double width = size * word.size() * 1.3, height = size * 1.5;
                    skin.label(canvas, std::wstring(word),
                               {blessing.center.x - width / 2, blessing.center.y - height / 2 - blessing.age * 4, width,
                                height},
                               size, 0xffdf9d00 | uint32_t(blessing.opacity() * 255), false);
                }
            });
            if (outlet.width > 0) {
                paintOutlet(canvas, outlet, appearance.motionTime);
                paintFloatingPlants(canvas, skin, appearance.motionTime);
                skin.part(canvas, "pipe", skin.region("pipe"), true);
            }
        });
        if (skin.terminal()) {
            const auto info = skin.region("info");
            skin.label(canvas, std::to_wstring(scene.fish().size()), info, std::clamp(info.height * .8, 18., 28.),
                       0xf3f8faff);
        }
    });
}
}  // namespace aeris_pond
