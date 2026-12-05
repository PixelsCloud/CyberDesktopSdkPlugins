#include "plugins/music-spectrum/Renderer.h"

#include <CyberCanvas/Native.h>
#include <CyberCanvas/Path.h>
#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>

#include "plugins/common/FixedDarkBackdrop.h"
#include "plugins/common/GradientPalette.h"
#include "plugins/music-spectrum/AzureRing.h"
#include "plugins/music-spectrum/CarnivalOrb.h"
#include "plugins/music-spectrum/DotWave.h"
#include "plugins/music-spectrum/EchoPortal.h"
#include "plugins/music-spectrum/LightTunnel.h"
#include "plugins/music-spectrum/MirrorSpectrum.h"
#include "plugins/music-spectrum/NeonEars.h"
#include "plugins/music-spectrum/OrbitScore.h"
#include "plugins/music-spectrum/Pattern.h"
#include "plugins/music-spectrum/PhotonString.h"
#include "plugins/music-spectrum/Prism.h"
#include "plugins/music-spectrum/Rhythm.h"
#include "plugins/music-spectrum/RhythmPainter.h"
#include "plugins/music-spectrum/RoseCubes.h"
#include "plugins/music-spectrum/SpectrumMotion.h"
#include "plugins/music-spectrum/StageLights.h"
#include "plugins/music-spectrum/Topography.h"
#include "plugins/music-spectrum/View.h"

namespace musicspectrum {
namespace {
uint32_t opacity(uint32_t color, double amount) {
    return (color & 0xFFFFFF00u) | uint32_t(std::lround((color & 255u) * std::clamp(amount, 0., 1.)));
}
}  // namespace

cdsdk::WidgetAppearance spectrumPalette(Kind kind, const cdsdk::WidgetAppearance& source) {
    const auto matches = [&](const cdsdk::WidgetAppearance& preset) {
        return source.surface == preset.surface && (!usesThirdColor(kind) || source.foreground == preset.foreground) &&
               source.secondary == preset.secondary && source.accent == preset.accent &&
               source.gradient == preset.gradient && source.gradientEnd == preset.gradientEnd &&
               source.gradientAngle == preset.gradientAngle;
    };
    auto result = source;
    if (kind == Kind::OrbitScore) {
        result.surface = result.gradientEnd = 0x000000FF;
        result.accent = result.foreground = 0xFFFFFFFF;
        result.secondary = 0x808080FF;
        result.background = true;
        result.gradient = result.shadow = false;
        return result;
    }
    if ((kind == Kind::DotWave || kind == Kind::PhotonString) &&
        (matches(cdsdk::widgetThemePalette(false)) || matches(cdsdk::widgetThemePalette(true)) ||
         matches(cdsdk::widgetFullColorPalette(pluginId(kind))))) {
        const bool dark = matches(cdsdk::widgetThemePalette(true)),
                   color = matches(cdsdk::widgetFullColorPalette(pluginId(kind)));
        result.surface = result.gradientEnd = color ? 0x070611FF : dark ? 0x020407FF : 0x020202FF;
        result.accent = color ? 0xADC8FFFF : dark ? 0xD8E5EEFF : 0xE5E5E5FF;
        result.secondary = color ? 0xA795CFFF : dark ? 0x8395AAFF : 0x999999FF;
        result.foreground = color ? 0xF3D6FFFF : dark ? 0xF6FAFFFF : 0xFFFFFFFF;
    } else if (kind == Kind::EchoPortal &&
               (matches(cdsdk::widgetThemePalette(false)) || matches(cdsdk::widgetThemePalette(true)) ||
                matches(cdsdk::widgetFullColorPalette(pluginId(kind))))) {
        const bool dark = matches(cdsdk::widgetThemePalette(true));
        const bool color = matches(cdsdk::widgetFullColorPalette(pluginId(kind)));
        result.surface = result.gradientEnd = color ? 0x070919FF : dark ? 0x02050BFF : 0x050913FF;
        result.accent = color ? 0xE1ABFFFF : dark ? 0xF5BACFFF : 0xFFCFDEFF;
        result.secondary = color ? 0x45F0FFFF : dark ? 0x159CFFFF : 0x25BFFFFF;
    } else if (kind == Kind::CarnivalOrb &&
               (matches(cdsdk::widgetThemePalette(false)) || matches(cdsdk::widgetThemePalette(true)) ||
                matches(cdsdk::widgetFullColorPalette(pluginId(kind))))) {
        const bool dark = matches(cdsdk::widgetThemePalette(true));
        const bool color = matches(cdsdk::widgetFullColorPalette(pluginId(kind)));
        result.surface = result.gradientEnd = color ? 0x090510FF : dark ? 0x020204FF : 0x090805FF;
        result.accent = color ? 0xF447BAFF : dark ? 0xFF7140FF : 0xFFB62EFF;
        result.secondary = color ? 0x51E6FFFF : dark ? 0x8EFF47FF : 0xCBFF37FF;
    } else if (kind == Kind::RoseCubes &&
               (matches(cdsdk::widgetThemePalette(false)) || matches(cdsdk::widgetThemePalette(true)) ||
                matches(cdsdk::widgetFullColorPalette(pluginId(kind))))) {
        const bool dark = matches(cdsdk::widgetThemePalette(true));
        const bool color = matches(cdsdk::widgetFullColorPalette(pluginId(kind)));
        result.surface = result.gradientEnd = color ? 0x100319FF : dark ? 0x060107FF : 0x0B0209FF;
        result.accent = color ? 0x5D125BFF : dark ? 0x390A26FF : 0x500F37FF;
        result.secondary = color ? 0xF11DC8FF : dark ? 0xD90B76FF : 0xF5138EFF;
        result.foreground = color ? 0xFFCCFFFF : dark ? 0xFF97D4FF : 0xFFB6E4FF;
    } else if (kind == Kind::NeonEars &&
               (matches(cdsdk::widgetThemePalette(false)) || matches(cdsdk::widgetThemePalette(true)) ||
                matches(cdsdk::widgetFullColorPalette(pluginId(kind))))) {
        const bool dark = matches(cdsdk::widgetThemePalette(true)),
                   color = matches(cdsdk::widgetFullColorPalette(pluginId(kind)));
        result.surface = result.gradientEnd = color ? 0x140817FF : dark ? 0x050509FF : 0x0B080DFF;
        result.accent = color ? 0x2AFBD7FF : dark ? 0x16FF92FF : 0x20FFA6FF;
        result.secondary = color ? 0x9D62FFFF : dark ? 0x4761FFFF : 0x5774FFFF;
        result.foreground = color ? 0xFF448CFF : dark ? 0xE210FFFF : 0xF522EEFF;
    } else if ((kind == Kind::StageLights || kind == Kind::LightTunnel) &&
               (matches(cdsdk::widgetThemePalette(false)) || matches(cdsdk::widgetThemePalette(true)) ||
                matches(cdsdk::widgetFullColorPalette(pluginId(kind))))) {
        const bool dark = matches(cdsdk::widgetThemePalette(true));
        const bool color = matches(cdsdk::widgetFullColorPalette(pluginId(kind)));
        result.surface = result.gradientEnd = color ? 0x080510FF : dark ? 0x020304FF : 0x050505FF;
        result.accent = color ? 0x9CC8FFFF : dark ? 0xEDF4FFFF : 0xFFFFFFFF;
        result.secondary = color ? 0xDEB4FFFF : dark ? 0xF3F7FFFF : 0xFFFFFFFF;
        result.foreground = color ? 0xD9C8FFFF : dark ? 0xC5D2DFFF : 0xDDDDDDFF;
    } else if (kind == Kind::Mirror &&
               (matches(cdsdk::widgetThemePalette(false)) || matches(cdsdk::widgetThemePalette(true)) ||
                matches(cdsdk::widgetFullColorPalette(pluginId(kind))))) {
        const bool dark = matches(cdsdk::widgetThemePalette(true));
        const bool color = matches(cdsdk::widgetFullColorPalette(pluginId(kind)));
        result.surface = result.gradientEnd = color ? 0x100A17FF : dark ? 0x020405FF : 0x080B0DFF;
        result.accent = color ? 0xBE90FBFF : dark ? 0x25E0DBFF : 0x59EADFFF;
        result.secondary = color ? 0xF4A6DEFF : 0x72EC58FF;
        result.foreground = color ? 0xFFE6B0FF : 0xFFDE49FF;
    } else if (kind == Kind::Prism &&
               (matches(cdsdk::widgetThemePalette(false)) || matches(cdsdk::widgetThemePalette(true)) ||
                matches(cdsdk::widgetFullColorPalette(pluginId(kind))))) {
        const bool light = matches(cdsdk::widgetThemePalette(false)), dark = matches(cdsdk::widgetThemePalette(true));
        result.surface = result.gradientEnd = light ? 0x10142BFF : dark ? 0x070B19FF : 0x130D27FF;
        result.accent = light ? 0x4BDCFFFF : dark ? 0x38DBFFFF : 0x33EAE4FF;
        result.secondary = light ? 0xCB6FFFFF : dark ? 0xC45CFFFF : 0xF170DAFF;
        result.foreground = light ? 0x88FF88FF : dark ? 0x72FF86FF : 0xB6FA72FF;
    } else if (kind == Kind::Topography &&
               (matches(cdsdk::widgetThemePalette(false)) || matches(cdsdk::widgetThemePalette(true)) ||
                matches(cdsdk::widgetFullColorPalette(pluginId(kind))))) {
        const bool light = matches(cdsdk::widgetThemePalette(false)), dark = matches(cdsdk::widgetThemePalette(true));
        result.surface = result.gradientEnd = light ? 0x161B30FF : dark ? 0x070B1BFF : 0x100D23FF;
        result.accent = light ? 0xB1A0EBFF : 0x9D86DDFF;
        result.secondary = dark ? 0x43EFE4FF : 0x63FBE9FF;
    } else if (kind == Kind::AzureRing &&
               (matches(cdsdk::widgetThemePalette(false)) || matches(cdsdk::widgetThemePalette(true)) ||
                matches(cdsdk::widgetFullColorPalette(pluginId(kind))))) {
        const bool light = matches(cdsdk::widgetThemePalette(false));
        const bool dark = matches(cdsdk::widgetThemePalette(true));
        result.surface = result.gradientEnd = light ? 0x071122FF : dark ? 0x020610FF : 0x030817FF;
        result.accent = light ? 0x228FFFFF : 0x0081FFFF;
        result.secondary = dark ? 0x25CEFFFF : 0x43E6FFFF;
    } else if (matches(cdsdk::widgetThemePalette(false))) {
        result.surface = result.gradientEnd = 0xF7FAFDFF;
        result.accent = 0x79ACEDFF;
        result.secondary = 0x82C7C6FF;
        result.foreground = 0xE7B393FF;
    } else if (matches(cdsdk::widgetThemePalette(true))) {
        result.surface = result.gradientEnd = 0x29394DFF;
        result.accent = 0x8EBBFAFF;
        result.secondary = 0x8FD4CEFF;
        result.foreground = 0xEDC29FFF;
    } else if (matches(cdsdk::widgetFullColorPalette(pluginId(kind)))) {
        result.surface = 0xECF5F7FF;
        result.gradientEnd = 0xE4EEF9FF;
        result.accent = 0x719DE5FF;
        result.secondary = 0x70BCB6FF;
        result.foreground = 0xDFA57CFF;
    }
    if (std::ranges::find(cdsdk::kFixedDarkBackdropPlugins, std::string_view(pluginId(kind))) !=
        cdsdk::kFixedDarkBackdropPlugins.end()) {
        const auto opaqueDark = [](uint32_t color) {
            const auto brightness =
                .2126 * (color >> 24) + .7152 * ((color >> 16) & 255) + .0722 * ((color >> 8) & 255);
            return brightness <= 48 ? color | 255u : 0x080a0fffu;
        };
        result.background = true;
        result.surface = opaqueDark(result.surface);
        result.gradientEnd = opaqueDark(result.gradientEnd);
    }
    result.track = cdsdk::mixColor(result.surface, result.accent, .11);
    return result;
}

uint32_t spectrumGradient(const cdsdk::WidgetAppearance& style, uint32_t end, double position) {
    return position < .5 ? cdsdk::mixColor(style.accent, style.secondary, 2 * position)
                         : cdsdk::mixColor(style.secondary, end, 2 * position - 1);
}

struct Renderer::Impl {
    std::optional<uint32_t> gradientEnd = 0xFF74B6FFu;
    bool randomPalette = true;
    musicpalette::HueDrift hueDrift;
    cdsdk::Canvas canvas;
    cdsdk::WidgetAppearance appearance = spectrumPalette(Kind::Bilateral, cdsdk::widgetThemePalette(false));
    RhythmPainter rhythmPainter;
    Topography topography;
    std::unique_ptr<MirrorSpectrum> mirror;
    std::unique_ptr<StageLights> stage;
    cybercanvas::ComPtr<ID2D1Factory> wallFactory;
    cybercanvas::ComPtr<ID2D1RoundedRectangleGeometry> wallMask;
    D2D1_ROUNDED_RECT wallBounds{};
    std::unique_ptr<DotWave> wave;
    std::unique_ptr<OrbitScore> score;
    OrbitScore& orbitScore();
    DotWave& dotWave();
    std::unique_ptr<NeonEars> ears;
    std::unique_ptr<SpectrumMotion> motion;
    NeonEars& neonEars();
    cybercanvas::ComPtr<ID2D1Factory> crystalFactory;
    cybercanvas::ComPtr<ID2D1RectangleGeometry> crystalFace;
    cybercanvas::ComPtr<ID2D1PathGeometry> crystalCap;
    std::array<size_t, 32> crystalOrder{};
    cybercanvas::ComPtr<ID2D1Factory> patternFactory;
    cybercanvas::ComPtr<ID2D1StrokeStyle> patternStroke;
    std::array<cybercanvas::ComPtr<ID2D1PathGeometry>, 4> patternGuides;
    void drawCrystals(const View& view, double unit, double ox, double oy);
    void drawPattern(Kind kind, const View& view, double unit, double ox, double oy, bool compact);
};

void Renderer::Impl::drawPattern(Kind kind, const View& view, double unit, double ox, double oy, bool compact) {
    const auto& layout = pattern(kind, compact);
    if (patternFactory.Get() != canvas.factory.Get()) {
        cybercanvas::ComPtr<ID2D1StrokeStyle> stroke;
        auto properties = D2D1::StrokeStyleProperties();
        properties.startCap = properties.endCap = properties.dashCap = D2D1_CAP_STYLE_ROUND;
        properties.lineJoin = D2D1_LINE_JOIN_ROUND;
        cdsdk::require(canvas.factory->CreateStrokeStyle(properties, nullptr, 0, &stroke));
        patternStroke = std::move(stroke);
        for (auto& guide : patternGuides) {
            guide.Reset();
        }
        patternFactory = canvas.factory;
    }
    const size_t guideIndex = kind == Kind::Heart ? 3 : (kind == Kind::Spiral ? 0 : (compact ? 2 : 1));
    if (layout.guideCount && !patternGuides[guideIndex]) {
        cybercanvas::Path path(canvas.factory.Get());
        path.moveTo(layout.guide[0], false);
        for (size_t i = 1; i < layout.guideCount; ++i) {
            path.lineTo(layout.guide[i]);
        }
        path.finish();
        patternGuides[guideIndex] = path.geometry(canvas.factory.Get());
    }
    canvas.saved([&] {
        D2D1::Matrix3x2F original;
        canvas.target->GetTransform(&original);
        canvas.target->SetTransform(D2D1::Matrix3x2F(float(unit), 0, 0, float(unit), float(ox), float(oy)) * original);
        const auto guideColor = cdsdk::mixColor(appearance.surface, appearance.secondary, .24);
        canvas.ink(guideColor);
        if (kind == Kind::Square) {
            canvas.target->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(53, 73, 107, 127), 7, 7),
                                                canvas.brush.Get(), .65f);
        } else if (layout.guideCount) {
            canvas.target->DrawGeometry(patternGuides[guideIndex].Get(), canvas.brush.Get(), .65f, patternStroke.Get());
        }
        for (size_t i = 0; i < layout.count; ++i) {
            const auto& bar = layout.bars[i];
            const auto response = [kind](float value) {
                const double limited = std::clamp(double(value), 0., 1.);
                return kind == Kind::Heart ? std::pow(limited, .78) : limited;
            };
            const double level = response(view.levels[i]);
            const double peak = std::clamp(response(view.peaks[i]), level, 1.);
            const double extent = bar.rest + bar.amplitude * level;
            const double start = bar.centered ? -extent : 0;
            const auto at = [&](double offset) {
                return D2D1::Point2F(float(bar.origin.x + bar.normal.x * offset),
                                     float(bar.origin.y + bar.normal.y * offset));
            };
            const auto color = cdsdk::mixColor(appearance.accent, appearance.secondary, double(i) / (layout.count - 1));
            canvas.ink(color);
            canvas.target->DrawLine(at(start), at(extent), canvas.brush.Get(), float(bar.width), patternStroke.Get());
            // The spiral shows its subtle cap only while a peak lingers, keeping
            // the tight inner turn clear during a sustained signal.
            const bool denseCurve = kind == Kind::Spiral || kind == Kind::Heart;
            if (bar.peaks && peak > .005 && (!denseCurve || peak > level + .04)) {
                // The extended spiral bars retain their full length; a slightly
                // tighter peak gap keeps the outermost cap inside the 6px inset.
                const double peakGap = kind == Kind::Spiral ? 2.5 : (denseCurve ? 3 : 4);
                const double distance = bar.rest + bar.amplitude * peak + peakGap;
                const auto point = at(distance);
                const double half = denseCurve ? .65 : .8;
                canvas.ink(opacity(color, kind == Kind::Heart ? .7 : (kind == Kind::Spiral ? .55 : .85)));
                canvas.target->DrawLine(
                    D2D1::Point2F(float(point.x - bar.normal.y * half), float(point.y + bar.normal.x * half)),
                    D2D1::Point2F(float(point.x + bar.normal.y * half), float(point.y - bar.normal.x * half)),
                    canvas.brush.Get(), .8f, patternStroke.Get());
            }
        }
    });
}

void Renderer::Impl::drawCrystals(const View& view, double unit, double ox, double oy) {
    if (crystalFactory.Get() != canvas.factory.Get()) {
        // Retained unit geometry is independent of column heights, target and
        // DPI. Each frame changes only affine transforms and solid brush colors.
        cybercanvas::ComPtr<ID2D1RectangleGeometry> face;
        cdsdk::require(canvas.factory->CreateRectangleGeometry(D2D1::RectF(0, 0, 1, 1), &face));
        cybercanvas::Path cap(canvas.factory.Get());
        cap.moveTo({-1, 0}).lineTo({0, -1}).lineTo({1, 0}).lineTo({0, 1}).close().finish();
        crystalCap = cap.geometry(canvas.factory.Get());
        crystalFace = std::move(face);
        crystalFactory = canvas.factory;
        for (size_t i = 0; i < crystalOrder.size(); ++i) {
            crystalOrder[i] = i;
        }
        // Rear columns first, regardless of their current audio-driven heights.
        std::sort(crystalOrder.begin(), crystalOrder.end(), [](size_t a, size_t b) {
            const double ay = 136 + double(a / 8) * 10 - double(a % 8) * 5.5;
            const double by = 136 + double(b / 8) * 10 - double(b % 8) * 5.5;
            return ay == by ? a < b : ay < by;
        });
    }
    canvas.saved([&] {
        D2D1::Matrix3x2F original;
        canvas.target->GetTransform(&original);
        const double w = 6.7 * unit, v = 3.5 * unit;
        for (const size_t i : crystalOrder) {
            const double cx = ox + (36 + double(i % 8) * 27 + double(i / 8) * 18) * unit;
            const double cy = oy + (136 + double(i / 8) * 10 - double(i % 8) * 5.5) * unit;
            const double level = std::clamp(double(view.levels[i]), 0., 1.);
            const double peak = std::clamp(double(view.peaks[i]), level, 1.);
            const double h = (9 + 38 * level) * unit;
            const auto base =
                cdsdk::mixColor(appearance.accent, appearance.secondary, double(i) / (crystalOrder.size() - 1));
            const auto tint = [&](double amount) {
                return (cdsdk::mixColor(base, 0xFFFFFFFF, amount) & 0xFFFFFF00u) | (base & 255u);
            };
            canvas.ink(base);
            canvas.target->SetTransform(D2D1::Matrix3x2F(float(w), float(v), 0, float(-h), float(cx - w), float(cy)) *
                                        original);
            canvas.target->FillGeometry(crystalFace.Get(), canvas.brush.Get());
            canvas.ink(tint(.22));
            canvas.target->SetTransform(D2D1::Matrix3x2F(float(w), float(-v), 0, float(-h), float(cx), float(cy + v)) *
                                        original);
            canvas.target->FillGeometry(crystalFace.Get(), canvas.brush.Get());
            canvas.ink(tint(.43));
            canvas.target->SetTransform(D2D1::Matrix3x2F(float(w), 0, 0, float(v), float(cx), float(cy - h)) *
                                        original);
            canvas.target->FillGeometry(crystalCap.Get(), canvas.brush.Get());
            canvas.target->SetTransform(original);
            if (peak > .005) {
                const double py = cy - (9 + 38 * peak + 7) * unit;
                canvas.box(cx - 2 * unit, py - .4 * unit, 4 * unit, .8 * unit, .4 * unit, tint(.1));
            }
        }
    });
}

Renderer::Renderer() : impl_(std::make_unique<Impl>()) {}

Renderer::~Renderer() = default;

void Renderer::bind(const CdCreateContext& context) {
    impl_->canvas.bindGpu(context, true);
}

DotWave& Renderer::Impl::dotWave() {
    if (!wave) {
        wave = std::make_unique<DotWave>();
    }
    return *wave;
}

NeonEars& Renderer::Impl::neonEars() {
    if (!ears) {
        ears = std::make_unique<NeonEars>();
    }
    return *ears;
}

bool Renderer::receiveCover(const CdMediaInfo& media) {
    return impl_->neonEars().receiveCover(media);
}

OrbitScore& Renderer::Impl::orbitScore() {
    if (!score) {
        score = std::make_unique<OrbitScore>();
    }
    return *score;
}

bool Renderer::advanceOrbitScore(std::span<const float> bands, double seconds, double gain) {
    return impl_->orbitScore().advance(bands, seconds, gain);
}

bool Renderer::advanceDotWave(const View& view, double seconds) {
    return impl_->dotWave().advance(view, seconds);
}

void Renderer::configure(const cdsdk::WidgetAppearance& appearance, std::optional<uint32_t> gradientEnd,
                         bool randomPalette) {
    impl_->randomPalette = randomPalette;
    impl_->gradientEnd = gradientEnd;
    impl_->appearance = appearance;
}

bool Renderer::render(Kind kind, const View& view, const CdFrame& frame, CdRect safe, const RhythmFrame* rhythm,
                      uint32_t layoutRows, const PrismCaption* caption, uint32_t layoutCells) {
    auto& p = *impl_;
    const size_t count = bandCount(kind);
    if (!p.canvas.valid(frame) || (view.count && view.count != count)) {
        return false;
    }
    // Layout safe_content is supplied in logical pixels by the host. Retain
    // the outer six-pixel inset even for a fallback/oversized safe rectangle.
    const double width = frame.width / frame.device_pixel_ratio;
    const double height = frame.height / frame.device_pixel_ratio;
    const double left = std::max(6., safe.width > 0 ? safe.x : 6.);
    const double top = std::max(6., safe.height > 0 ? safe.y : 6.);
    const double right = std::min(width - 6, safe.width > 0 ? safe.x + safe.width : width - 6);
    const double bottom = std::min(height - 6, safe.height > 0 ? safe.y + safe.height : height - 6);
    safe = {left, top, std::max(0., right - left), std::max(0., bottom - top)};
    if (safe.width < 1 || safe.height < 1) {
        return false;
    }
    try {
        auto scope = p.canvas.frame(frame, safe);
        const bool compact =
            (kind == Kind::Flaps || kind == Kind::Trail || kind == Kind::Zigzag || kind == Kind::Bilateral) &&
            (layoutRows == 1 || (!layoutRows && width / height > 2.4));
        unsigned columns = 4;
        if (kind == Kind::Mirror || kind == Kind::DotWave) {
            columns = layoutCells == 12 ? 6 : layoutCells == 16 ? 8 : 4;
            if (!layoutCells) {
                columns = unsigned(std::clamp(std::round(width / height * 1.25), 2., 4.)) * 2;
            }
        }
        const double canonicalWidth = logicalWidth(kind) * columns / 4;
        // Proportional effects use the same proportions with more detail at larger grid sizes.
        // Use DPI-independent frame dimensions as a fallback for previews.
        const int detailRows = layoutCells ? (layoutCells == 32   ? 4
                                              : layoutCells == 18 ? 3
                                                                  : 2)
                                           : std::clamp(int(std::lround(std::min(width / 160., height / 100.))), 2, 4);
        unsigned rows = compact ? 1 : 2;
        if (kind == Kind::Topography) {
            rows = layoutRows >= 2 && layoutRows <= 4
                       ? layoutRows
                       : unsigned(std::clamp(std::round(height * canonicalWidth / (width * 100)), 2., 4.));
        }
        const double canonicalHeight = 100. * rows;
        const double unit = std::min(safe.width / (canonicalWidth - 12), safe.height / (canonicalHeight - 12));
        const double ox = (safe.width - (canonicalWidth - 12) * unit) / 2 - 6 * unit;
        const double oy = (safe.height - (canonicalHeight - 12) * unit) / 2 - 6 * unit;
        const auto x = [ox, unit](double value) {
            return ox + value * unit;
        };
        const auto y = [oy, unit](double value) {
            return oy + value * unit;
        };
        std::optional<float> hueOffset;
        if (p.gradientEnd && p.randomPalette && (kind == Kind::Topography || kind == Kind::AzureRing)) {
            hueOffset = p.hueDrift.offset(view.motionSeconds);
        }
        auto style = p.appearance;
        style.radius *= unit;
        cdsdk::widgetBackground(p.canvas, style, {0, 0, safe.width, safe.height});
        p.canvas.clipped(CdRect{0, 0, safe.width, safe.height}, [&] {
            if (kind == Kind::RoseCubes || kind == Kind::OrbitScore || kind == Kind::CarnivalOrb ||
                kind == Kind::EchoPortal) {
                const auto bounds = D2D1::RoundedRect(D2D1::RectF(0, 0, float(safe.width), float(safe.height)),
                                                      float(style.radius), float(style.radius));
                if (!p.wallMask || p.wallFactory.Get() != p.canvas.factory.Get() ||
                    p.wallBounds.rect.right != bounds.rect.right || p.wallBounds.rect.bottom != bounds.rect.bottom ||
                    p.wallBounds.radiusX != bounds.radiusX) {
                    cdsdk::require(
                        p.canvas.factory->CreateRoundedRectangleGeometry(bounds, p.wallMask.ReleaseAndGetAddressOf()));
                    p.wallFactory = p.canvas.factory;
                    p.wallBounds = bounds;
                }
                p.canvas.masked(
                    p.wallMask.Get(),
                    [&] {
                        if (kind == Kind::CarnivalOrb || kind == Kind::EchoPortal) {
                            p.canvas.saved([&] {
                                p.canvas.translate(ox, oy);
                                p.canvas.scale(unit, unit);
                                if (kind == Kind::EchoPortal) {
                                    drawEchoPortal(p.canvas, view, rhythm, style);
                                } else {
                                    drawCarnivalOrb(p.canvas, view, rhythm, style);
                                }
                            });
                        } else if (kind == Kind::OrbitScore) {
                            p.orbitScore().draw(p.canvas, safe.width, safe.height);
                        } else {
                            drawRoseCubes(p.canvas, view, style, safe.width, safe.height, detailRows);
                        }
                    },
                    bounds.rect);
            } else if (kind == Kind::Topography) {
                p.canvas.saved([&] {
                    p.canvas.translate(ox, oy);
                    p.canvas.scale(unit, unit);
                    p.topography.draw(p.canvas, view, rhythm, style, rows, p.gradientEnd, hueOffset);
                });
            } else if (kind == Kind::AzureRing || kind == Kind::Prism || kind == Kind::Mirror ||
                       kind == Kind::NeonEars || kind == Kind::StageLights || kind == Kind::DotWave ||
                       kind == Kind::PhotonString || kind == Kind::LightTunnel) {
                p.canvas.saved([&] {
                    p.canvas.translate(ox, oy);
                    p.canvas.scale(unit, unit);
                    if (kind == Kind::PhotonString || kind == Kind::NeonEars) {
                        if (!p.motion) {
                            p.motion = std::make_unique<SpectrumMotion>();
                        }
                        const auto& pose = p.motion->advance(view);
                        if (kind == Kind::PhotonString) {
                            drawPhotonString(p.canvas, pose, style, *p.motion, detailRows);
                        } else {
                            p.neonEars().draw(p.canvas, pose, rhythm, p.appearance, *p.motion);
                        }
                    } else if (kind == Kind::DotWave) {
                        p.dotWave().draw(p.canvas, view, style, columns);
                    } else if (kind == Kind::LightTunnel) {
                        drawLightTunnel(p.canvas, view, rhythm, style, detailRows);
                    } else if (kind == Kind::StageLights) {
                        if (!p.stage) {
                            p.stage = std::make_unique<StageLights>();
                        }
                        p.stage->draw(p.canvas, view, rhythm, style, detailRows);
                    } else if (kind == Kind::Mirror) {
                        if (!p.mirror) {
                            p.mirror = std::make_unique<MirrorSpectrum>();
                        }
                        p.mirror->draw(p.canvas, view, style, p.randomPalette, columns);
                    } else if (kind == Kind::Prism) {
                        drawPrism(p.canvas, view, style, caption, rhythm);
                    } else {
                        drawAzureRing(p.canvas, view, style, p.gradientEnd, hueOffset);
                    }
                });
            } else if (isRhythm(kind)) {
                const RhythmFrame resting;
                p.rhythmPainter.draw(p.canvas, kind, rhythm ? *rhythm : resting, style, unit, ox, oy, compact,
                                     std::max(1., safe.width - 12) / unit);
            } else if (kind == Kind::Bilateral) {
                const double center = canonicalHeight / 2;
                const double halfGap = compact ? 1.5 : 2;
                const double rest = compact ? 3 : 5, amplitude = compact ? 28 : 57;
                p.canvas.line(x(22), y(center), x(298), y(center), opacity(style.secondary, .18), .6 * unit);
                for (size_t i = 0; i < count; ++i) {
                    const double position = 26 + double(i) * 8.65;
                    const double level = std::clamp(double(view.levels[i]), 0., 1.);
                    const double peak = std::clamp(double(view.peaks[i]), level, 1.);
                    const double h = rest + amplitude * level;
                    const auto color = cdsdk::mixColor(style.accent, style.secondary, double(i) / (count - 1));
                    const auto soft = cdsdk::mixColor(color, style.surface, .34);
                    // Cache a unit-space brush per band, then move its ends.
                    // Changing bar heights must not create new GPU resources.
                    const D2D1_GRADIENT_STOP stops[]{{0, cdsdk::color(soft)}, {1, cdsdk::color(color)}};
                    const auto brush = p.canvas.linearGradient({0, 0}, {0, 1}, stops);
                    for (const bool upper : {true, false}) {
                        const double start = upper ? center - halfGap : center + halfGap;
                        const double end = upper ? start - h : start + h;
                        brush->SetStartPoint(D2D1::Point2F(float(x(position)), float(y(start))));
                        brush->SetEndPoint(D2D1::Point2F(float(x(position)), float(y(end))));
                        const auto rect = D2D1::RectF(float(x(position - 2.6)), float(y(std::min(start, end))),
                                                      float(x(position + 2.6)), float(y(std::max(start, end))));
                        p.canvas.target->FillRoundedRectangle(
                            D2D1::RoundedRect(rect, float(2.6 * unit), float(2.6 * unit)), brush.Get());
                    }
                    brush->SetStartPoint(D2D1::Point2F(0, 0));
                    brush->SetEndPoint(D2D1::Point2F(0, 1));
                    if (peak > .005) {
                        const double offset = rest + amplitude * peak + 5;
                        for (const double sign : {-1., 1.}) {
                            p.canvas.box(x(position - 2.2), y(center + sign * offset - .7), 4.4 * unit, 1.4 * unit,
                                         .7 * unit, opacity(color, .9));
                        }
                    }
                }
            } else if (kind == Kind::Crystal) {
                p.drawCrystals(view, unit, ox, oy);
            } else if (kind == Kind::Square || kind == Kind::Spiral || kind == Kind::Zigzag || kind == Kind::Heart) {
                p.drawPattern(kind, view, unit, ox, oy, compact);
            } else {
                for (size_t row = 0; row < count; ++row) {
                    const double t = double(row) / (count - 1);
                    const auto color = t < .65 ? cdsdk::mixColor(style.accent, style.secondary, t / .65)
                                               : cdsdk::mixColor(style.secondary, style.foreground, (t - .65) / .35);
                    const double level = std::clamp(double(view.levels[row]), 0., 1.);
                    const double peak = std::clamp(double(view.peaks[row]), level, 1.);
                    const int lit = int(std::ceil(level * 16));
                    const int held = peak > .005 ? std::clamp(int(std::ceil(peak * 16)) - 1, 0, 15) : -1;
                    for (int column = 0; column < 16; ++column) {
                        const double px = 17 + column * 8, py = 22.5 + double(row) * 13.5;
                        const auto fill = column < lit ? color : (column == held ? opacity(color, .55) : style.track);
                        p.canvas.box(x(px), y(py), 6 * unit, 6.5 * unit, 1.5 * unit, fill);
                        if (column < lit || column == held) {
                            p.canvas.box(x(px + 1), y(py + .55), 4 * unit, .6 * unit, .3 * unit,
                                         opacity(cdsdk::mixColor(color, 0xFFFFFFFF, .5), .7));
                        }
                    }
                }
            }
        });
        scope.finish();
        return true;
    } catch (...) {
        return false;
    }
}

bool Renderer::save(const std::wstring& path, const CdFrame& frame) {
    return impl_->canvas.save(path, frame);
}
}  // namespace musicspectrum
