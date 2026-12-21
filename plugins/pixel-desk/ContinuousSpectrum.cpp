#include "plugins/pixel-desk/ContinuousSpectrum.h"

#include <CyberCanvas/PanelLayout.h>
#include <CyberCanvas/Path.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <tuple>

#include "plugins/pixel-desk/PixelImages.h"
#include "plugins/pixel-desk/PixelLayout.h"
#include "plugins/pixel-desk/PixelPanels.h"
#include "plugins/pixel-desk/PixelParts.h"
#include "plugins/widget-suite/MechanicalSpectrum.h"

namespace pixeldesk {
using cybercanvas::Canvas;
using Microsoft::WRL::ComPtr;

namespace {
constexpr double kRadialBase = 48;
constexpr double kRadialTravel = 84;
constexpr double kRadialPitch = kRadialTravel / kSpectrumGridRows;

constexpr double kRadialCellWidth = 7.5, kRadialBorder = 2;
constexpr double kRadialHalfSprite = kRadialCellWidth / 2 + kRadialBorder;

void drawRadialCells(Canvas& layer, double center, double top, uint32_t color, double glow = 0) {
    for (unsigned row = 0; row < kSpectrumGridRows; ++row) {
        // The inner circumference has less room between spokes.
        const double width =
            std::min(kRadialCellWidth, (kRadialBase + kRadialTravel - (row + .5) * kRadialPitch) * .082);
        const double x = center - width / 2;
        const double y = top + kRadialPitch * (row + .08);
        const double height = kRadialPitch * .84;
        if (glow > 0) {
            layer.box(x - 1, y - .5, width + 2, height + 1, 0,
                      (color & 0xffffff00) | uint32_t((color & 255) * glow * .16));
        }
        layer.box(x, y, width, height, 0, color);
    }
}
}  // namespace

struct ContinuousSpectrum::Impl {
    using Key =
        std::tuple<double, double, double, double, double, std::array<uint32_t, 4>, const cybercanvas::ImageData*>;
    const MatrixSpec& spec;
    cdsdk::Canvas canvas;
    cdsdk::Images images;
    std::filesystem::path path;
    std::shared_ptr<const cybercanvas::ImageData> body;
    std::optional<Key> key;
    ComPtr<ID2D1RenderTarget> owner;
    cybercanvas::SurfaceImage plate, rod, peak;
    std::array<cybercanvas::SurfaceImage, 3> radialRods;
    cybercanvas::SceneViewport view;
    cybercanvas::Size world;
    uint64_t builds = 0;

    unsigned columns = 0;
    double firstCenter = 0, pitch = 0, barWidth = 0, halo = 0;
    static constexpr double baseline = 143, travel = 110;

    void layoutColumns(double dpi) {
        const double scale = view.scale * dpi, origin = view.origin.x * dpi;
        const double left = std::ceil(origin + 91 * scale);
        const double right = std::floor(origin + (world.width - (spec.columns == 6 ? 52 : 91)) * scale);
        const int step = std::max(2, int(std::round(14 * scale)));
        const int width = std::clamp(int(std::round(step * .62)), 1, step - 1);
        const int gap = step - width;
        columns = unsigned(std::max(0, int(right - left) + gap) / step);
        const double padding = std::floor((right - left - columns * double(step) + gap) / 2);
        firstCenter = (left + padding + width * .5 - origin) / scale;
        pitch = step / scale;
        barWidth = width / scale;
        halo = 1 / scale;
    }

    void rail(Canvas& layer) const {
        constexpr cybercanvas::Rect source{0, 0, 997, 111};
        layer.saved([&] {
            layer.translate(0, 74);
            const auto drawRail = [&] {
                panelStrip(layer, *body, source, world.width, 96, 922, false, 240);
            };
            if (spec.columns == 6) {
                drawRail();
            } else {
                layer.clipped({0, 0, world.width - 96, source.height}, drawRail);
                layer.translate(world.width, 0);
                layer.scale(-1, 1);
                layer.clipped({0, 0, 96, source.height}, [&] {
                    layer.imageAligned(*body, source,
                                       {.fit = cybercanvas::ImageFit::Stretch,
                                        .clip = false,
                                        .sampling = cybercanvas::ImageSampling::Nearest});
                });
            }
        });
    }

    Impl(const CdCreateContext& context, const MatrixSpec& value) : spec(value) {
        images.bind(context);
        canvas.bindGpu(context);
        path = std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(context.plugin_directory))) /
               (spec.form == MatrixForm::Rods && spec.columns != 6 ? "assets/rail.png" : "assets/body.png");
    }

    bool radial() const {
        return spec.form == MatrixForm::Radial;
    }

    void prepare(const cdsdk::Settings& settings, double width, double height, double dpi) {
        constexpr double inset = 2 * (kOuterInset + 1);
        world = radial() ? cybercanvas::Size{353, 355}
                         : cybercanvas::Size{std::max(260., (width - inset) * 185 / std::max(1., height - inset)), 185};
        view = cybercanvas::sceneViewport(fitBody(width, height, world.width, world.height), world);
        const auto edge = uint32_t(std::clamp(std::ceil((radial() ? 359. : 997.) * view.scale * dpi), 1., 4096.));
        pixeldesk::requestPixelImage(images, "body", path, 1, edge, dpi);
        images.poll();
        body = images.get("body").image;
        const Key next{width,
                       height,
                       dpi,
                       settings.at("brightness").number,
                       settings.at("glow").number,
                       mechanicalpixels::palette(MatrixKind::MusicSquare, settings),
                       body.get()};
        if (key == next && owner == canvas.target) {
            return;
        }
        if (!radial()) {
            layoutColumns(dpi);
        }
        cybercanvas::OffscreenSurface surface;
        canvas.renderLayer(surface, {uint32_t(std::ceil(width * dpi)), uint32_t(std::ceil(height * dpi)), dpi},
                           [&](Canvas& layer) {
                               layer.translate(view.origin.x, view.origin.y);
                               layer.scale(view.scale, view.scale);
                               if (body && !radial()) {
                                   rail(layer);
                               } else if (body) {
                                   layer.imageAligned(*body, {-2, -2, world.width + 4, world.height + 4},
                                                      {.fit = cybercanvas::ImageFit::Stretch,
                                                       .clip = false,
                                                       .sampling = cybercanvas::ImageSampling::Nearest});
                               }
                               for (unsigned i = 0; i < (radial() ? 60u : columns); ++i) {
                                   if (radial()) {
                                       layer.saved([&] {
                                           layer.translate(176.5, 179);
                                           layer.rotate(i * 6.);
                                           drawRadialCells(layer, 0, -kRadialBase - kRadialTravel, 0x466c6848);
                                       });
                                   } else {
                                       const double x = firstCenter + i * pitch;
                                       layer.box(x - barWidth / 2, baseline - 2, barWidth, 2, 0, 0x466c68ff);
                                   }
                               }
                           });
        plate = surface.snapshot();
        const auto ink = [&](const char* id) {
            const uint32_t raw = uint32_t(settings.at(id).integer);
            uint32_t color = raw & 255;
            for (unsigned shift : {8u, 16u, 24u}) {
                color |= uint32_t(std::round(((raw >> shift) & 255) * settings.at("brightness").number / 100)) << shift;
            }
            return color;
        };
        const double rodWidth = radial() ? kRadialCellWidth : barWidth, length = radial() ? kRadialTravel : travel;
        const double border = radial() ? 2 : halo;
        for (unsigned zone = 0; zone < (radial() ? 3u : 1u); ++zone) {
            cybercanvas::OffscreenSurface sprite;
            canvas.renderLayer(sprite,
                               {uint32_t(radial() ? std::ceil((rodWidth + 4) * view.scale * dpi)
                                                  : std::round((rodWidth + 2 * halo) * view.scale * dpi)),
                                uint32_t(std::ceil((length + 2 * border) * view.scale * dpi)), dpi},
                               [&](Canvas& layer) {
                                   layer.scale(view.scale, view.scale);
                                   const uint32_t raw =
                                       ink(radial() ? std::array{"color", "color_middle", "color_top"}[zone] : "color");
                                   const double glow = settings.at("glow").number / 40;
                                   if (radial()) {
                                       drawRadialCells(layer, kRadialHalfSprite, kRadialBorder, raw, glow);
                                   } else {
                                       if (glow > 0) {
                                           layer.box(0, 0, rodWidth + 2 * border, length + 2 * border, 0,
                                                     (raw & 0xffffff00) | uint32_t((raw & 255) * glow * .16));
                                       }
                                       layer.box(border, border, rodWidth, length, 0, raw);
                                       layer.box(border, border, rodWidth, length * .55, 0, ink("color_middle"));
                                       layer.box(border, border, rodWidth, length * .25, 0, ink("color_top"));
                                       layer.box(border, border, std::min(halo, barWidth), length, 0, 0xf5e7cd35);
                                   }
                               });
            if (radial()) {
                radialRods[zone] = sprite.snapshot();
            } else {
                rod = sprite.snapshot();
            }
        }
        cybercanvas::OffscreenSurface cap;
        canvas.renderLayer(cap,
                           {uint32_t(std::ceil(8 * view.scale * dpi)), uint32_t(std::ceil(8 * view.scale * dpi)), dpi},
                           [&](Canvas& layer) {
                               layer.scale(view.scale, view.scale);
                               pixelDisc(layer, 4, 4, 3.8, kInk);
                               pixelDisc(layer, 4, 4, 3, ink("color_middle"));
                               layer.box(2.5, 2, 1.5, 1.5, 0, kCream);
                           });
        peak = cap.snapshot();
        owner = canvas.target;
        key = next;
        ++builds;
    }

    void draw(Canvas& layer, const cdsdk::Settings& settings, const widgetplugin::Spectrum& spectrum) {
        const auto size = plate->GetSize();
        layer.target->DrawBitmap(plate.Get(), D2D1::RectF(0, 0, size.width, size.height), 1,
                                 D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        layer.saved([&] {
            layer.translate(view.origin.x, view.origin.y);
            layer.scale(view.scale, view.scale);
            constexpr unsigned spokes = 60;
            const unsigned count = radial() ? spokes : columns;
            const bool circular = radial();
            const auto sample = circular ? widgetplugin::mechanicalCircularBand : widgetplugin::mechanicalBand;
            const bool showPeaks = settings.at("peaks").integer;
            // Only batch disjoint sprites. At narrow pitches a neighbour's glow could leak through the mask.
            const double half = barWidth / 2 + halo;
            const bool batch = !circular && count && pitch > 2 * half && pitch > half + 4;
            const auto drawRod = [&](double x) {
                layer.target->DrawBitmap(rod.Get(),
                                         D2D1::RectF(float(x - half), float(baseline - travel - halo), float(x + half),
                                                     float(baseline + halo)),
                                         1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
            };
            if (batch) {
                auto mask = layer.path();
                bool any = false;
                for (unsigned i = 0; i < count; ++i) {
                    const double level = sample(spectrum, i, count, false);
                    if (level <= 0) {
                        continue;
                    }
                    const double x = float(firstCenter + i * pitch);
                    const double top = baseline - travel * level;
                    mask.moveTo({x - half, top})
                        .lineTo({x + half, top})
                        .lineTo({x + half, baseline})
                        .lineTo({x - half, baseline})
                        .close();
                    any = true;
                }
                if (any) {
                    layer.masked(mask, [&] {
                        for (unsigned i = 0; i < count; ++i) {
                            drawRod(float(firstCenter + i * pitch));
                        }
                    });
                }
            }
            if (circular) {
                layer.saved([&] {
                    layer.translate(176.5, 179);
                    // Four interleaved groups leave room for the inner glow at radius 48.
                    constexpr unsigned stride = 4;
                    std::array<bool, spokes> active{};
                    for (unsigned group = 0; group < stride; ++group) {
                        auto mask = layer.path();
                        bool any = false;
                        for (unsigned i = group; i < spokes; i += stride) {
                            const double level = sample(spectrum, i, count, false);
                            if (level <= 0) {
                                continue;
                            }
                            active[i] = true;
                            any = true;
                            const double height =
                                std::ceil(std::clamp(level, 0., 1.) * kSpectrumGridRows) * kRadialPitch;
                            widgetplugin::appendSpokeClip(mask, 360. * i / count, kRadialBase, kRadialBase + height,
                                                          kRadialHalfSprite, kRadialHalfSprite + 1.);
                        }
                        if (!any) {
                            continue;
                        }
                        layer.masked(mask, [&] {
                            for (unsigned i = group; i < spokes; i += stride) {
                                if (!active[i]) {
                                    continue;
                                }
                                layer.saved([&] {
                                    layer.rotate(i * 360. / count);
                                    const double side = std::sin(i * 2 * std::numbers::pi / count);
                                    const unsigned zone = side > .33 ? 2 : side < -.33 ? 0 : 1;
                                    layer.target->DrawBitmap(
                                        radialRods[zone].Get(),
                                        D2D1::RectF(-kRadialHalfSprite, -kRadialBase - kRadialTravel - kRadialBorder,
                                                    kRadialHalfSprite, -kRadialBase + kRadialBorder),
                                        1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                                });
                            }
                        });
                    }
                });
            }
            if (!showPeaks && (batch || circular)) {
                return;
            }
            for (unsigned i = 0; i < count; ++i) {
                const double level = (batch || circular) ? 0. : sample(spectrum, i, count, false);
                const double held = sample(spectrum, i, count, true);
                layer.saved([&] {
                    if (circular) {
                        layer.translate(176.5, 179);
                        layer.rotate(i * 360. / count);
                        if (showPeaks && held > .01) {
                            const double height =
                                std::ceil(std::clamp(held, 0., 1.) * kSpectrumGridRows) * kRadialPitch;
                            const float y = float(-kRadialBase - height - 5);
                            layer.target->DrawBitmap(peak.Get(), D2D1::RectF(-4, y - 4, 4, y + 4), 1,
                                                     D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                        }
                    } else {
                        const float x = float(firstCenter + i * pitch);
                        if (level > 0) {
                            const double top = baseline - travel * level;
                            layer.clipped({x - (barWidth + 2 * halo) / 2, top, barWidth + 2 * halo, baseline - top},
                                          [&] {
                                              drawRod(x);
                                          });
                        }
                        if (showPeaks && held > .01) {
                            const float y = float(baseline - travel * held - 9);
                            layer.target->DrawBitmap(peak.Get(), D2D1::RectF(x - 4.f, y - 4.f, x + 4.f, y + 4.f), 1,
                                                     D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
                        }
                    }
                });
            }
        });
    }
};

ContinuousSpectrum::ContinuousSpectrum(const CdCreateContext& context, const MatrixSpec& spec)
    : impl_(std::make_unique<Impl>(context, spec)) {}

ContinuousSpectrum::~ContinuousSpectrum() = default;

void ContinuousSpectrum::onChange(std::function<void()> callback) {
    impl_->images.onChange(std::move(callback));
}

void ContinuousSpectrum::pause(bool paused) {
    impl_->images.pause(paused);
}

bool ContinuousSpectrum::ready() const {
    return impl_->body && !impl_->images.pending() && impl_->images.get("body").image == impl_->body;
}

uint64_t ContinuousSpectrum::cacheBuilds() const {
    return impl_->builds;
}

bool ContinuousSpectrum::render(const cdsdk::Settings& settings, const widgetplugin::Spectrum& spectrum,
                                const CdFrame& frame, CdRect safe) {
    if (!impl_->canvas.valid(frame)) {
        return false;
    }
    impl_->canvas.render(frame, safe, [&](auto& layer, CdRect area) {
        impl_->prepare(settings, area.width, area.height, frame.device_pixel_ratio);
        if (!impl_->radial()) {
            const double dpi = frame.device_pixel_ratio;
            layer.translate(std::round(area.x * dpi) / dpi - area.x, std::round(area.y * dpi) / dpi - area.y);
        }
        impl_->draw(layer, settings, spectrum);
    });
    return true;
}

bool ContinuousSpectrum::save(const std::filesystem::path& path, const CdFrame& frame) {
    return impl_->canvas.save(path.wstring(), frame);
}
}  // namespace pixeldesk
