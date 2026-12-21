#include "plugins/widget-suite/MechanicalSpectrum.h"

#include <CyberCanvas/Path.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include "plugins/common/CircularSpectrum.h"

namespace widgetplugin {
void appendSpokeClip(cybercanvas::Path& mask, double degrees, double inner, double outer, double halfWidth,
                     double strip) {
    // PushAxisAlignedClip bounds a rotated guide in screen axes. Intersect that box
    // with the spoke's strip to keep another sprite out of its mask.
    using cybercanvas::Point;
    const double angle = degrees * std::numbers::pi / 180.;
    const double s = std::sin(angle), c = std::cos(angle);
    const double middle = (inner + outer) * .5, radius = (outer - inner) * .5;
    const double x = middle * s, y = -middle * c;
    const double dx = std::abs(c) * halfWidth + std::abs(s) * radius;
    const double dy = std::abs(s) * halfWidth + std::abs(c) * radius;
    std::array<Point, 6> points{{{x - dx, y - dy}, {x + dx, y - dy}, {x + dx, y + dy}, {x - dx, y + dy}}};
    size_t count = 4;
    for (const double sign : {-1., 1.}) {
        const auto input = points;
        const auto size = count;
        count = 0;
        auto a = input[size - 1];
        double da = sign * (a.x * c + a.y * s) - strip;
        for (size_t i = 0; i < size; ++i) {
            const auto b = input[i];
            const double db = sign * (b.x * c + b.y * s) - strip;
            if ((da > 0) != (db > 0)) {
                const double t = da / (da - db);
                points[count++] = {std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)};
            }
            if (db <= 0) {
                points[count++] = b;
            }
            a = b;
            da = db;
        }
    }
    mask.moveTo(points[0]);
    for (size_t i = 1; i < count; ++i) {
        mask.lineTo(points[i]);
    }
    mask.close();
}

void spectrumRod(cybercanvas::Canvas& canvas, const cybercanvas::ImageData* image, double x, double top, double width,
                 double length) {
    if (image) {
        // Registration uses the original transparent PNG, regardless of decode DPI.
        // A rigid sprite slides through a guide; its texture never stretches with amplitude.
        const double sx = width / 172, sy = length / 1401;
        canvas.image(*image, {x - 444 * sx, top - 42 * sy, 1060 * sx, 1484 * sy},
                     {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
    } else {
        canvas.gradientBox({x, top, width, length}, width * .15, 0xf1d7a0ff, 0xa17b40ff);
    }
}

void spectrumPeak(cybercanvas::Canvas& canvas, double x, double y, double width) {
    canvas.gradientBox({x, y, width, 4.5}, 1.7, 0xfff6dfff, 0xb8aa8aff);
}

double mechanicalBand(const Spectrum& spectrum, unsigned index, unsigned bands, bool peaks) {
    const double first = double(index) * Spectrum::count / bands;
    const double last = double(index + 1) * Spectrum::count / bands - 1;
    // A range maximum keeps a narrow FFT transient visible when reducing bins.
    return std::clamp(double(spectrum.range(first, std::max(first, last), peaks)), 0., 1.);
}

double mechanicalCircularBand(const Spectrum& spectrum, unsigned index, unsigned bands, bool peaks) {
    return circularSpectrumBar(index, bands, [&](size_t column, size_t columns) {
        return mechanicalBand(spectrum, unsigned(column), unsigned(columns), peaks);
    });
}

void drawMechanicalSpectrum(cybercanvas::Canvas& canvas, mechanicalart::Artwork& artwork, Spec spec,
                            const Spectrum& spectrum, bool peaks, double width, double height) {
    const bool radial = spec.kind == Kind::Radial;
    const double extraWidth = radial ? 0 : 1959. * (std::max(4, spec.columns) - 4) / 4;
    const cybercanvas::Rect visible =
        radial ? cybercanvas::Rect{55, 73, 1141, 1126} : cybercanvas::Rect{31, 40, 1959 + extraWidth, 545};
    constexpr double inset = 6.5;
    const cybercanvas::Rect area{inset, inset, std::max(1., width - 2 * inset), std::max(1., height - 2 * inset)};
    const auto view = cybercanvas::sceneViewport(area, {visible.width, visible.height});
    const mechanicalart::Stage stage{view.scale,
                                     {view.origin.x - visible.x * view.scale, view.origin.y - visible.y * view.scale}};
    const auto body = artwork.material(canvas, "body", (radial ? 1254 : 2021) * stage.scale);
    const auto rod = artwork.material(canvas, "rod", 400 * stage.scale);
    const auto ball = !radial && peaks ? artwork.material(canvas, "ball", 40 * stage.scale) : nullptr;
    stage.draw(canvas, [&] {
        canvas.clipped(visible, [&] {
            if (radial) {
                if (body) {
                    canvas.image(*body, {0, 0, 1254, 1254}, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
                } else {
                    canvas.oval(625, 650, 570, 570, 0xa8aaa7ff);
                    canvas.oval(625, 650, 478, 478, 0x171c20ff);
                    canvas.oval(625, 650, 173, 173, 0x666b6bff);
                }
                constexpr unsigned bands = 40;
                constexpr double inner = 197, travel = 250, rodWidth = 20;
                canvas.saved([&] {
                    canvas.translate(625, 650);
                    const auto spokes = [&](unsigned start, unsigned step, auto paint) {
                        for (unsigned i = start; i < bands; i += step) {
                            canvas.saved([&] {
                                canvas.rotate(360. * i / bands);
                                paint(i);
                            });
                        }
                    };
                    spokes(0, 1, [&](unsigned) {
                        canvas.box(-rodWidth * .64, -462, rodWidth * 1.28, 272, 7, 0x101417ff);
                        canvas.line(-rodWidth * .64, -454, -rodWidth * .64, -201, 0x6c747454, 1.6);
                    });
                    for (unsigned group = 0; group < 2; ++group) {
                        auto mask = canvas.path();
                        for (unsigned i = group; i < bands; i += 2) {
                            appendSpokeClip(mask, 360. * i / bands, inner, 452, rodWidth * .7, 22);
                        }
                        canvas.masked(mask, [&] {
                            spokes(group, 2, [&](unsigned i) {
                                const double level = mechanicalCircularBand(spectrum, i, bands);
                                if (level > 0) {
                                    spectrumRod(canvas, rod.get(), -rodWidth * .5, -inner - travel * level, rodWidth,
                                                travel + 8);
                                }
                            });
                        });
                    }
                    if (peaks) {
                        spokes(0, 1, [&](unsigned i) {
                            const double peak = mechanicalCircularBand(spectrum, i, bands, true);
                            if (peak > .01) {
                                spectrumPeak(canvas, -rodWidth * .32, -inner - travel * peak - 9, rodWidth * .64);
                            }
                        });
                    }
                });
            } else {
                const unsigned bands = unsigned(std::max(4, spec.columns)) * 8;
                constexpr double left = 176, railEnd = 1844, bottom = 438, travel = 354, rodWidth = 24;
                const double right = railEnd + extraWidth;
                const double pitch = (right - left) / bands;
                const auto position = [&](unsigned i) {
                    return left + i * pitch + (pitch - rodWidth) * .5;
                };
                auto mask = canvas.path();
                for (unsigned i = 0; i < bands; ++i) {
                    const double x = position(i);
                    canvas.box(x - 2, bottom - 25, rodWidth + 4, 42, 6, 0x11171bff);
                    mask.moveTo({x - 2, bottom - travel})
                        .lineTo({x + rodWidth + 2, bottom - travel})
                        .lineTo({x + rodWidth + 2, bottom})
                        .lineTo({x - 2, bottom})
                        .close();
                }
                canvas.masked(mask, [&] {
                    for (unsigned i = 0; i < bands; ++i) {
                        const double level = mechanicalBand(spectrum, i, bands);
                        if (level > 0) {
                            spectrumRod(canvas, rod.get(), position(i), bottom - travel * level, rodWidth, travel + 8);
                        }
                    }
                });
                for (unsigned i = 0; peaks && i < bands; ++i) {
                    const double x = position(i);
                    const double peak = mechanicalBand(spectrum, i, bands, true);
                    if (peak > .01) {
                        constexpr double diameter = 32;
                        const cybercanvas::Rect bounds{x + (rodWidth - diameter) * .5,
                                                       bottom - travel * peak - diameter - 6, diameter, diameter};
                        if (ball) {
                            mechanicalart::physicsmaterials::registeredImage(
                                canvas, *ball, {{1254, 1254}, {91, 96, 1071, 1053}}, bounds);
                        } else {
                            const double cx = bounds.x + diameter * .5, cy = bounds.y + diameter * .5;
                            canvas.oval(cx, cy, diameter * .5, diameter * .5, 0x434c52ff);
                            canvas.oval(cx - diameter * .12, cy - diameter * .14, diameter * .32, diameter * .32,
                                        0xb6c2c7ff);
                            canvas.oval(cx - diameter * .2, cy - diameter * .23, diameter * .13, diameter * .13,
                                        0xf4f1e5ff);
                        }
                    }
                }
                // The rail covers the rod tails, so every slider enters the same real slot.
                if (body && extraWidth > 0) {
                    const auto drawRail = [&](double origin, double width) {
                        canvas.image(*body, {origin, 0, width, 778},
                                     {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
                    };
                    canvas.clipped({0, 0, left, 778}, [&] {
                        drawRail(0, 2021);
                    });
                    canvas.clipped({left, 0, right - left, 778}, [&] {
                        const auto scale = (right - left) / (railEnd - left);
                        drawRail(left * (1 - scale), 2021 * scale);
                    });
                    canvas.clipped({right, 0, 2021 - railEnd, 778}, [&] {
                        drawRail(extraWidth, 2021);
                    });
                } else if (body) {
                    canvas.image(*body, {0, 0, 2021, 778}, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
                } else {
                    canvas.gradientBox({31, bottom, visible.width, 120}, 24, 0xb6b7b1ff, 0x606665ff);
                }
            }
        });
    });
}
}  // namespace widgetplugin
