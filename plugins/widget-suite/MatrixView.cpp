#include "plugins/widget-suite/MatrixView.h"

#include <CyberCanvas/Sprites.h>
#include <CyberCanvas/Surface.h>
#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Settings.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

#include "plugins/widget-suite/Widget.h"

namespace widgetplugin {
using Microsoft::WRL::ComPtr;

namespace {
void require(HRESULT result) {
    if (FAILED(result)) {
        throw std::runtime_error("Matrix drawing failed");
    }
}

D2D1_COLOR_F paint(uint32_t color) {
    return D2D1::ColorF((color >> 24) / 255.f, ((color >> 16) & 255) / 255.f, ((color >> 8) & 255) / 255.f,
                        (color & 255) / 255.f);
}
}  // namespace

struct MatrixView::Impl {
    explicit Impl(cdsdk::Canvas& sharedCanvas) : canvas(sharedCanvas) {}

    cdsdk::Canvas& canvas;
    ComPtr<ID2D1Factory>& factory = canvas.factory;
    ComPtr<ID2D1RenderTarget>& target = canvas.target;
    double dpr = 1;
    bool modernStyle = false;
    cdsdk::WidgetAppearance appearance;

    // Cache small light textures; live frames only submit the current lamp states.
    using MatrixKey = std::tuple<Kind, float, float, double, int, bool, uint32_t, uint32_t, uint32_t, float, double,
                                 bool, uint32_t, double, uint32_t, bool>;

    struct MatrixCache {
        std::optional<MatrixKey> key;
        ComPtr<ID2D1RenderTarget> owner;
        MatrixGeometry grid;
        float halo = 0, spriteSize = 0;
        ComPtr<ID2D1RoundedRectangleGeometry> mask;
        cybercanvas::SurfaceImage background;
        std::vector<cybercanvas::SurfaceImage> lights;
    };

    MatrixCache matrixCache;
    cybercanvas::SpritePalette matrixPalette;

    template <typename Draw>
    cybercanvas::SurfaceImage matrixBitmap(float w, float h, Draw draw) {
        cybercanvas::OffscreenSurface surface;
        surface.render(
            target.Get(), {uint32_t(std::ceil(w * dpr)), uint32_t(std::ceil(h * dpr)), dpr},
            [&](auto* destination) {
                ComPtr<ID2D1SolidColorBrush> pen;
                require(destination->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 0), pen.GetAddressOf()));
                draw(surface, destination, pen.Get());
            },
            canvas.resourceAccount());
        // Retain the finished bitmap, not a separate render target for each lamp row.
        return surface.snapshot();
    }

    static void matrixDot(ID2D1RenderTarget* surface, ID2D1SolidColorBrush* pen, bool round, float x, float y,
                          float diameter) {
        if (round) {
            surface->FillEllipse(
                D2D1::Ellipse(D2D1::Point2F(x + diameter * .5f, y + diameter * .5f), diameter * .5f, diameter * .5f),
                pen);
        } else {
            surface->FillRectangle(D2D1::RectF(x, y, x + diameter, y + diameter), pen);
        }
    }

    void prepareMatrix(Spec spec, const cdsdk::Settings& settings, float w, float h) {
        const int rows = int(settings.at("matrix_rows").integer);
        const bool background = settings.at("show_background").integer != 0, round = spec.kind == Kind::RoundMatrix;
        const auto plate = uint32_t(settings.at("background").integer),
                   base = modernStyle ? appearance.foreground : uint32_t(settings.at("color").integer),
                   top = modernStyle ? appearance.accent : uint32_t(settings.at("color_top").integer);
        const float radius = std::clamp(float(settings.at("background_corner_radius").integer), 0.f,
                                        modernStyle ? std::min(w, h) * .25f : std::min(w - 4, h - 5) * .5f);
        const double glow = modernStyle ? 0 : settings.at("glow_strength").number / 100;
        const MatrixKey key{spec.kind,
                            w,
                            h,
                            dpr,
                            rows,
                            background,
                            plate,
                            base,
                            top,
                            radius,
                            glow,
                            modernStyle && appearance.gradient,
                            appearance.gradientEnd,
                            appearance.gradientAngle,
                            modernStyle ? appearance.track : 0x302732FF,
                            modernStyle};
        if (matrixCache.owner == target && matrixCache.key && *matrixCache.key == key) {
            return;
        }

        MatrixCache cache;
        cache.owner = target;
        cache.grid = arrangeMatrix(w, h, rows);
        if (modernStyle) {
            cache.grid.left = (w - (cache.grid.columns - 1) * cache.grid.pitchX - cache.grid.diameter) * .5f;
            cache.grid.top = (h - (cache.grid.rows - 1) * cache.grid.pitchY - cache.grid.diameter) * .5f;
        }
        const auto& grid = cache.grid;
        cache.halo = std::max(1.f, grid.diameter * .38f * float(glow));
        cache.spriteSize = float(std::ceil((grid.diameter + 2 * cache.halo) * dpr) / dpr);
        const auto face = modernStyle ? D2D1::RectF(0, 0, w, h) : D2D1::RectF(1, 1, w - 3, h - 4);
        require(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(face, radius, radius),
                                                        cache.mask.GetAddressOf()));

        cache.background =
            matrixBitmap(w, h, [&](auto& offscreen, ID2D1RenderTarget* surface, ID2D1SolidColorBrush* pen) {
                if (background && !modernStyle) {
                    pen->SetColor(paint(0x00000015));
                    surface->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(3, 5, w - 1, h - 1), radius, radius),
                                                  pen);
                    pen->SetColor(paint(0x0000000C));
                    surface->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(1, 3, w - 1, h - 1), radius, radius),
                                                  pen);
                }
                offscreen.masked(cache.mask.Get(), [&] {
                    if (background) {
                        if (modernStyle) {
                            cdsdk::widgetBackground(canvas, appearance, {0, 0, w, h}, surface);
                            // The bitmap is retained; the one-off compatible target is not.
                            canvas.releaseGradientTarget(surface);
                        } else {
                            pen->SetColor(paint(plate));
                            surface->FillRectangle(face, pen);
                        }
                    }

                    if (!round) {
                        pen->SetColor(paint(modernStyle ? appearance.track : 0x302732FF));
                        for (int row = 0; row < grid.rows; ++row) {
                            for (int column = 0; column < grid.columns; ++column) {
                                matrixDot(surface, pen, false, grid.left + column * grid.pitchX,
                                          grid.top + row * grid.pitchY, grid.diameter);
                            }
                        }
                    }
                });
            });

        const auto lowerColor = paint(base), upperColor = paint(top);
        for (int row = 0; row < grid.rows; ++row) {
            const float blend = float(grid.rows - 1 - row) / (grid.rows - 1);
            const auto color = D2D1::ColorF(
                std::lerp(lowerColor.r, upperColor.r, blend), std::lerp(lowerColor.g, upperColor.g, blend),
                std::lerp(lowerColor.b, upperColor.b, blend), std::lerp(lowerColor.a, upperColor.a, blend));
            cache.lights.push_back(matrixBitmap(
                cache.spriteSize, cache.spriteSize, [&](auto&, ID2D1RenderTarget* surface, ID2D1SolidColorBrush* pen) {
                    for (int layer = 3; layer >= 1 && glow > 0; --layer) {
                        auto halo = color;
                        halo.a *= float(glow) * .065f * (4 - layer);
                        pen->SetColor(halo);
                        const float spread = cache.halo * layer / 3;
                        matrixDot(surface, pen, round, cache.halo - spread, cache.halo - spread,
                                  grid.diameter + spread * 2);
                    }

                    pen->SetColor(color);
                    matrixDot(surface, pen, round, cache.halo, cache.halo, grid.diameter);
                    const float shine = float(glow) * .28f, inset = grid.diameter * .22f;
                    pen->SetColor(D2D1::ColorF(std::lerp(color.r, 1.f, shine), std::lerp(color.g, 1.f, shine),
                                               std::lerp(color.b, 1.f, shine), color.a));
                    matrixDot(surface, pen, round, cache.halo + inset, cache.halo + inset, grid.diameter - inset * 2);
                }));
        }
        if (round) {
            cache.lights.push_back(matrixBitmap(
                cache.spriteSize, cache.spriteSize, [&](auto&, ID2D1RenderTarget* surface, ID2D1SolidColorBrush* pen) {
                    pen->SetColor(paint(modernStyle ? appearance.track : 0x302732FF));
                    matrixDot(surface, pen, true, cache.halo, cache.halo, grid.diameter);
                }));
        }
        cache.key = key;
        matrixPalette.build(canvas, cache.lights);
        matrixCache = std::move(cache);
    }

    void matrix(Spec spec, const cdsdk::Settings& settings, const Spectrum& spectrum, float w, float h) {
        if (w <= 16 || h <= 16) {
            return;
        }
        prepareMatrix(spec, settings, w, h);
        const auto& grid = matrixCache.grid;
        const bool round = spec.kind == Kind::RoundMatrix;
        const bool inactive = round && settings.at("show_inactive_dots").integer != 0;
        target->DrawBitmap(matrixCache.background.Get(), D2D1::RectF(0, 0, w, h));
        matrixPalette.begin(canvas);
        canvas.masked(matrixCache.mask.Get(), [&] {
            const auto light = [&](int column, int row, float opacity, unsigned material) {
                const float x = grid.left + column * grid.pitchX - matrixCache.halo,
                            y = grid.top + row * grid.pitchY - matrixCache.halo;
                matrixPalette.add(material, {x, y, matrixCache.spriteSize, matrixCache.spriteSize}, opacity);
            };
            const double step = grid.columns > 1 ? double(Spectrum::count - 1) / (grid.columns - 1) : 0;
            const double half = grid.columns == 1 ? double(Spectrum::count - 1) * .5
                                                  : (grid.columns < int(Spectrum::count) ? step * .5 : 0);
            // Inactive dots are submitted only in empty cells. Keeping them out of
            // active cells prevents their pale antialiased edge showing through a
            // colored lamp. Draw the inactive pass first so optional glow stays on top.
            for (int pass = inactive ? 0 : 1; pass < 2; ++pass) {
                for (int column = 0; column < grid.columns; ++column) {
                    const double position = grid.columns == 1 ? half : column * step;
                    const float level = std::clamp(spectrum.range(position - half, position + half), 0.f, 1.f),
                                peak = std::clamp(spectrum.range(position - half, position + half, true), 0.f, 1.f);
                    const int peakRow = settings.at("peaks").integer && peak > level + .5f / grid.rows
                                            ? grid.rows - std::clamp(int(std::ceil(peak * grid.rows)), 1, grid.rows)
                                            : -1;
                    for (int row = 0; row < grid.rows; ++row) {
                        float opacity = std::clamp(level * grid.rows - (grid.rows - 1 - row), 0.f, 1.f);
                        if (round && row == peakRow) {
                            opacity = std::max(opacity, .8f);
                        }
                        if (pass == 0) {
                            if (opacity == 0) {
                                light(column, row, 1, unsigned(grid.rows));
                            }
                        } else if (opacity > 0) {
                            light(column, row, opacity, unsigned(row));
                        }
                    }
                    if (!round && peakRow >= 0) {
                        light(column, peakRow, .8f, unsigned(peakRow));
                    }
                }
            }
            matrixPalette.flush(canvas);
        });
    }
};

MatrixView::MatrixView(cdsdk::Canvas& canvas) : impl_(std::make_unique<Impl>(canvas)) {}

MatrixView::~MatrixView() = default;

void MatrixView::draw(Spec spec, const cdsdk::Settings& settings, const Spectrum& spectrum, float width, float height,
                      double dpi, bool modern, const cdsdk::WidgetAppearance& appearance) {
    impl_->dpr = dpi;
    impl_->modernStyle = modern;
    impl_->appearance = appearance;
    impl_->matrix(spec, settings, spectrum, width, height);
}
}  // namespace widgetplugin
