#include <CyberCanvas/ReadableSurface.h>
#include <Windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <sdk/Canvas.h>
#include <sdk/Language.h>
#include <sdk/WindowsFonts.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <compare>
#include <map>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <tuple>
#include <vector>

#include "plugins/clock-suite/FlipClock.h"

namespace clockplugin {
using Microsoft::WRL::ComPtr;

namespace {
constexpr size_t kFaceBudget = 12 * 1024 * 1024;
constexpr size_t kFaceLimit = 24;

void check(HRESULT value) {
    if (FAILED(value)) {
        throw std::runtime_error("Flip clock drawing failed: " + std::to_string(uint32_t(value)));
    }
}

D2D1_COLOR_F color(CdColor c, double alpha = 1) {
    return D2D1::ColorF(c.r / 255.f, c.g / 255.f, c.b / 255.f, float(c.a / 255.0 * alpha));
}

std::wstring number(int value) {
    return (value < 10 ? L"0" : L"") + std::to_wstring(value);
}

D2D1_RECT_F rectangle(Rect r) {
    return D2D1::RectF(float(r.x), float(r.y), float(r.x + r.width), float(r.y + r.height));
}

CdColor ink(const Options& options) {
    if (!options.themeColors) {
        return options.primary;
    }
    const auto c = options.cardColor;
    return .2126 * c.r + .7152 * c.g + .0722 * c.b > 150 ? CdColor{32, 33, 35, 255} : CdColor{238, 238, 236, 255};
}

uint32_t packed(CdColor c) {
    return uint32_t(c.r) << 24 | uint32_t(c.g) << 16 | uint32_t(c.b) << 8 | c.a;
}

CdColor mix(CdColor first, CdColor second, double fraction) {
    return {uint8_t(std::lround(first.r + (second.r - first.r) * fraction)),
            uint8_t(std::lround(first.g + (second.g - first.g) * fraction)),
            uint8_t(std::lround(first.b + (second.b - first.b) * fraction)), first.a};
}

bool darkSurface(CdColor c) {
    return .2126 * c.r + .7152 * c.g + .0722 * c.b < 128;
}

const std::array<std::wstring, 10>& digitReferences() {
    static const std::array<std::wstring, 10> references{L"00", L"11", L"22", L"33", L"44",
                                                         L"55", L"66", L"77", L"88", L"99"};
    return references;
}

const std::array<std::wstring, 10>& singleDigitReferences() {
    static const std::array<std::wstring, 10> references{L"0", L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8", L"9"};
    return references;
}

bool turning(FlipValue value) {
    return value.before != value.after && value.progress > 0 && value.progress < 1;
}
}  // namespace

struct FlipRenderer::Impl {
    cdsdk::Canvas canvas;
    double dpr = 0;
    uint32_t width = 0, height = 0;
    ComPtr<IWICImagingFactory> wic{canvas.nativeImageFactory()};
    ComPtr<ID2D1Factory>& factory = canvas.factory;
    ComPtr<IDWriteFactory> write{canvas.nativeTextFactory()};
    ComPtr<ID2D1RenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> brush;
    std::unique_ptr<cdsdk::WindowsFonts> fonts = std::make_unique<cdsdk::WindowsFonts>(write.Get());

    struct Face {
        cybercanvas::SurfaceImage bitmap;
        std::shared_ptr<const cybercanvas::ImageData> image;
        size_t bytes = 0;
        uint64_t used = 0;
    };

    struct FaceKey {
        int value = 0, period = 0, footer = -1;
        int role = 0;
        bool compactGlyph = false, singleDigit = false, fullDigits = false;
        double width = 0, height = 0;
        auto operator<=>(const FaceKey&) const = default;
    };

    struct Projection {
        ComPtr<ID2D1Bitmap> bitmap;
        std::vector<uint8_t> pixels;
        UINT width = 0, height = 0;
    };

    using StyleKey = std::tuple<std::string, std::string, uint32_t, uint32_t, uint32_t, uint32_t, double, double,
                                double, bool, bool, bool, uint32_t, double, bool, std::string>;
    std::optional<StyleKey> style;
    std::map<FaceKey, std::shared_ptr<Face>> faces;
    std::array<Projection, 5> projections;
    size_t faceBytes = 0;
    uint64_t use = 0, allocations = 0;
    cybercanvas::ReadableSurface faceSurface;
    cybercanvas::GradientCache gradients;
    ComPtr<ID2D1RenderTarget> faceOwner;
    ComPtr<ID2D1LinearGradientBrush> castShadow;
    FlipGeometry geometry;

    void clearFaces() {
        faces.clear();
        faceBytes = 0;
        gradients.clear();
        faceSurface.reset();
        castShadow.Reset();
    }

    void surface(const CdFrame& frame) {
        if (target && width == frame.width && height == frame.height && dpr == frame.device_pixel_ratio) {
            return;
        }
        clearFaces();
        projections = {};
        faceOwner.Reset();
        width = frame.width;
        height = frame.height;
        dpr = frame.device_pixel_ratio;
    }

    void prepareTarget(cybercanvas::Canvas& output, double density) {
        target = output.target;
        brush = output.brush;
        if (faceOwner != target || dpr != density) {
            clearFaces();
            projections = {};
            faceOwner = target;
            dpr = density;
        }
    }

    void selectStyle(const Options& options) {
        const StyleKey next{options.fontFamily,
                            options.language,
                            packed(options.cardColor),
                            packed(ink(options)),
                            packed(options.secondary),
                            packed(options.accent),
                            options.sizePercent,
                            options.reliefPercent,
                            options.cornerRadius,
                            options.modern,
                            options.appearance.background,
                            options.modern && options.appearance.gradient,
                            options.appearance.gradientEnd,
                            options.appearance.gradientAngle,
                            options.flipFineDetails,
                            options.flipStyle};
        if (!style || *style != next) {
            clearFaces();
            style = next;
        }
    }

    void label(ID2D1RenderTarget* destination, ID2D1SolidColorBrush* paint, const std::wstring& source, Rect box,
               double size, CdColor c, const Options& options, bool main = false, bool centered = true) {
        cybercanvas::TextStyle text;
        text.family = fonts->family();
        text.weight = cybercanvas::FontWeight(main ? std::max(700, int(fonts->weight())) : int(fonts->weight()));
        text.size = size;
        text.locale = options.language == "en" ? L"en-US" : cdsdk::drawingLocale();
        text.align = centered ? cybercanvas::TextAlign::Center : cybercanvas::TextAlign::Start;
        text.tabularFigures = true;
        if (main && source.size() == 2) {
            text.characterSpacing = -size * .018;
        }
        const bool numeric =
            source.size() == 2 && source[0] >= L'0' && source[0] <= L'9' && source[1] >= L'0' && source[1] <= L'9';
        const auto references = numeric ? std::span<const std::wstring>(digitReferences())
                                : source.size() == 1 && source[0] >= L'0' && source[0] <= L'9'
                                    ? std::span<const std::wstring>(singleDigitReferences())
                                    : std::span<const std::wstring>{};
        const auto fitted =
            canvas.fitTextInk(cdsdk::displayText(source), text, {box.x, box.y, box.width, box.height}, references);
        const auto origin = D2D1::Point2F(float(fitted.origin.x), float(fitted.origin.y));
        if (options.reliefPercent > 0) {
            paint->SetColor(color({20, 20, 20, c.a}, options.reliefPercent * .0014));
            destination->DrawTextLayout(D2D1::Point2F(origin.x + .25f, origin.y + .65f), fitted.layout.Get(), paint);
        }
        paint->SetColor(color(c));
        destination->DrawTextLayout(origin, fitted.layout.Get(), paint);
    }

    void background(ID2D1RenderTarget* destination, ID2D1SolidColorBrush* paint, Rect area, const Options& options) {
        if (options.modern && !options.appearance.background) {
            return;
        }
        const float radius = float(std::clamp(options.cornerRadius, 0., std::min(area.width, area.height) * .5));
        const auto shape = D2D1::RoundedRect(rectangle(area), radius, radius);
        if (options.modern && options.appearance.gradient) {
            const double angle = options.appearance.gradientAngle * std::numbers::pi / 180;
            const double dx = std::cos(angle), dy = std::sin(angle);
            const double extent = (std::abs(dx) * area.width + std::abs(dy) * area.height) * .5;
            const D2D1_GRADIENT_STOP stops[]{{0, color(options.cardColor)},
                                             {1, cybercanvas::color(options.appearance.gradientEnd)}};
            const auto gradient =
                gradients.linear(destination, {area.width * .5 - dx * extent, area.height * .5 - dy * extent},
                                 {area.width * .5 + dx * extent, area.height * .5 + dy * extent}, stops);
            destination->FillRoundedRectangle(shape, gradient.Get());
        } else {
            auto base = options.cardColor;
            const bool dark = darkSurface(base);
            if (std::abs(int(base.r) - base.b) < 15) {
                base = mix(base, dark ? CdColor{59, 64, 64, 255} : CdColor{250, 247, 237, 255}, dark ? .22 : .32);
            }
            const CdColor white{255, 255, 255, 255}, black{0, 0, 0, 255};
            const D2D1_GRADIENT_STOP stops[]{{0, color(mix(base, white, dark ? .035 : .025))},
                                             {.49f, color(mix(base, black, dark ? .07 : .04))},
                                             {.5f, color(mix(base, white, dark ? .012 : .045))},
                                             {1, color(mix(base, black, dark ? .055 : .02))}};
            const auto gradient = gradients.linear(destination, {0, 0}, {0, area.height}, stops);
            destination->FillRoundedRectangle(shape, gradient.Get());
        }
        paint->SetColor(color(mix(options.cardColor, {255, 255, 255, 255}, .55), .55));
        destination->DrawRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(.5f, .5f, float(area.width - .5), float(area.height - .5)),
                              std::max(0.f, radius - .5f), std::max(0.f, radius - .5f)),
            paint, .65f);
    }

    std::shared_ptr<Face> face(int value, Rect area, const Options& options, bool compactGlyph = false, int period = 0,
                               int footer = -1, int role = 0, bool singleDigit = false, bool fullDigits = false) {
        const FaceKey key{value, period, footer, role, compactGlyph, singleDigit, fullDigits, area.width, area.height};
        if (auto found = faces.find(key); found != faces.end()) {
            found->second->used = ++use;
            return found->second;
        }
        auto result = std::make_shared<Face>();
        faceSurface.render(
            factory.Get(), wic.Get(),
            {uint32_t(std::ceil(area.width * dpr)), uint32_t(std::ceil(area.height * dpr)), dpr},
            [&](auto* destination) {
                ComPtr<ID2D1SolidColorBrush> paint;
                check(destination->CreateSolidColorBrush(color(options.cardColor), paint.GetAddressOf()));
                if (!compactGlyph) {
                    background(destination, paint.Get(), {0, 0, area.width, area.height}, options);
                }
                const auto layout = arrangeFlipFace(area.width, area.height, singleDigit);
                const Rect digits = compactGlyph ? Rect{0, 0, area.width, area.height}
                                    : fullDigits
                                        ? Rect{area.width * .06, area.height * .10, area.width * .88, area.height * .80}
                                        : layout.digits;
                label(destination, paint.Get(), singleDigit ? std::to_wstring(value) : number(value), digits,
                      (compactGlyph ? area.height * 1.4 : area.height * .98) * options.sizePercent / 100,
                      compactGlyph ? options.secondary : ink(options), options, !compactGlyph);
                if (period) {
                    const auto text =
                        options.language == "en" ? (period == 1 ? L"AM" : L"PM") : (period == 1 ? L"上午" : L"下午");
                    label(destination, paint.Get(), text, layout.period, layout.period.height, options.secondary,
                          options, false, false);
                }
                if (footer >= 0) {
                    const auto box = layout.seconds;
                    label(destination, paint.Get(), number(footer), box, box.height * 1.4 * options.sizePercent / 100,
                          options.secondary, options);
                }
                if (!fullDigits && !compactGlyph && !singleDigit && area.height >= 120) {
                    const auto text =
                        options.language == "en" ? (role == 0 ? L"HOUR" : L"MINUTE") : (role == 0 ? L"小时" : L"分钟");
                    label(destination, paint.Get(), text, layout.unit, 9,
                          mix(options.secondary, options.cardColor, .28), options);
                }
            },
            canvas.resourceAccount());
        result->image = faceSurface.image();
        result->bitmap = faceSurface.bitmap(target.Get());
        result->bytes = size_t(result->image->width()) * result->image->height() * 8;
        result->used = ++use;
        // Bound both retained CPU readback and the matching D2D face bitmap.
        while (!faces.empty() && (faces.size() >= kFaceLimit || faceBytes + result->bytes > kFaceBudget)) {
            const auto oldest = std::min_element(faces.begin(), faces.end(), [](const auto& a, const auto& b) {
                return a.second->used < b.second->used;
            });
            faceBytes -= oldest->second->bytes;
            faces.erase(oldest);
        }
        if (result->bytes <= kFaceBudget) {
            faceBytes += result->bytes;
            faces.emplace(key, result);
        }
        return result;
    }

    void half(ID2D1Bitmap* texture, Rect area, bool lower) {
        const float split = float(area.height * .5);
        const auto size = texture->GetSize();
        const auto source =
            D2D1::RectF(0, lower ? size.height * .5f : 0, size.width, lower ? size.height : size.height * .5f);
        target->DrawBitmap(texture,
                           D2D1::RectF(float(area.x), float(area.y) + (lower ? split : 0), float(area.x + area.width),
                                       float(area.y) + (lower ? float(area.height) : split)),
                           1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, source);
    }

    void backplate(Rect area, const Options& options, bool fullDigits) {
        if (options.modern && !options.appearance.background) {
            return;
        }
        const auto base = options.cardColor;
        const bool dark = darkSurface(base);
        const double radius = std::clamp(options.cornerRadius, 0., std::min(area.width, area.height) * .5);
        if (fullDigits) {
            const auto contour = rectangle(area);
            const auto shell = D2D1::RoundedRect(contour, float(radius), float(radius));
            brush->SetColor(color({42, 64, 80, 255}));
            target->FillRoundedRectangle(shell, brush.Get());
            const auto bevel = D2D1::RoundedRect(
                D2D1::RectF(contour.left + .5f, contour.top + .55f, contour.right - .5f, contour.bottom - .65f),
                float(std::max(0., radius - .5)), float(std::max(0., radius - .5)));
            brush->SetColor(color({149, 166, 179, 255}));
            target->DrawRoundedRectangle(bevel, brush.Get(), .8f);
            return;
        }
        for (int sheet = 0; sheet < 2; ++sheet) {
            const double inset = 3 - sheet;
            const auto plate = D2D1::RoundedRect(
                D2D1::RectF(float(area.x + inset), float(area.y + inset), float(area.x + area.width - inset),
                            float(area.y + area.height - sheet * 2 - .5)),
                float(radius), float(radius));
            brush->SetColor(
                color(mix(base, dark ? CdColor{255, 255, 255, 255} : CdColor{0, 0, 0, 255}, dark ? .10 : .15)));
            target->FillRoundedRectangle(plate, brush.Get());
            brush->SetColor(color(mix(base, {0, 0, 0, 255}, dark ? .45 : .28), options.flipFineDetails ? .8 : .5));
            target->DrawRoundedRectangle(plate, brush.Get(), .65f);
        }
        brush->SetColor(color(mix(base, {255, 255, 255, 255}, .35), .6));
        target->DrawLine(D2D1::Point2F(float(area.x + 7), float(area.y + area.height - 2.4)),
                         D2D1::Point2F(float(area.x + area.width - 7), float(area.y + area.height - 2.4)), brush.Get(),
                         .6f);
    }

    void hardware(Rect area, const Options& options, bool singleDigit, bool fullDigits) {
        if (options.modern && !options.appearance.background) {
            return;
        }
        const auto base = options.cardColor;
        const bool dark = darkSurface(base);
        const auto seam = mix(base, {0, 0, 0, 255}, dark ? .60 : .46);
        const double middle = area.y + area.height * .5;
        if (fullDigits) {
            brush->SetColor(color({109, 127, 141, 255}, .43));
            target->DrawLine(D2D1::Point2F(float(area.x + 1), float(middle)),
                             D2D1::Point2F(float(area.x + area.width - 1), float(middle)), brush.Get(), .6f);
        } else {
            brush->SetColor(color(seam));
            target->FillRectangle(D2D1::RectF(float(area.x + .4), float(middle - .65), float(area.x + area.width - .4),
                                              float(middle + .65)),
                                  brush.Get());
            brush->SetColor(color(mix(base, {255, 255, 255, 255}, .40), .45));
            target->DrawLine(D2D1::Point2F(float(area.x + 1), float(middle + 1)),
                             D2D1::Point2F(float(area.x + area.width - 1), float(middle + 1)), brush.Get(), .5f);
        }
        const double pinWidth = singleDigit ? 3 : 4, pinHeight = singleDigit ? 8 : 10;
        for (const double x : {area.x + .5, area.x + area.width - pinWidth - .5}) {
            const auto pin = D2D1::RoundedRect(D2D1::RectF(float(x), float(middle - pinHeight * .5),
                                                           float(x + pinWidth), float(middle + pinHeight * .5)),
                                               1.5f, 1.5f);
            const CdColor metal = fullDigits ? CdColor{110, 144, 163, base.a}
                                  : dark     ? CdColor{91, 100, 102, base.a}
                                             : CdColor{183, 187, 182, base.a};
            const D2D1_GRADIENT_STOP stops[]{{0, color(mix(metal, {0, 0, 0, 255}, .35))},
                                             {.37f, color(mix(metal, {255, 255, 255, 255}, .45))},
                                             {.65f, color(metal)},
                                             {1, color(mix(metal, {0, 0, 0, 255}, .35))}};
            const auto gradient = gradients.linear(target.Get(), {x, middle}, {x + pinWidth, middle}, stops);
            target->FillRoundedRectangle(pin, gradient.Get());
            brush->SetColor(color(seam, options.flipFineDetails ? 1 : .6));
            target->DrawRoundedRectangle(pin, brush.Get(), .6f);
            target->FillEllipse(D2D1::Ellipse(D2D1::Point2F(float(x + pinWidth * .5), float(middle)), .65f, .65f),
                                brush.Get());
        }
    }

    void moving(const Face& texture, Rect area, bool lower, double angle, size_t slot, bool edgeLighting = true) {
        // One inverse-perspective surface avoids strip seams at fractional DPI.
        // The flap recedes, so its entire movement respects the host safe area.
        const double mid = area.height * .5, hinge = area.y + mid;
        const double cosine = std::cos(angle), sine = std::sin(angle);
        const double distance = std::max(area.width * 2.4, area.height * 3.2) * (edgeLighting ? 1 : 8);
        const double edgeScale = distance / (distance + mid * sine);
        const double extent = mid * cosine * edgeScale;
        if (extent * dpr < .1) {
            return;
        }
        const double center = area.x + area.width * .5;
        const double left = std::floor(area.x * dpr) / dpr;
        const double top = std::floor((lower ? hinge : hinge - extent) * dpr) / dpr;
        const UINT pw = UINT(std::ceil((area.x + area.width - left) * dpr));
        const UINT ph = UINT(std::ceil(((lower ? hinge + extent : hinge) - top) * dpr));
        auto& projected = projections.at(slot);
        const UINT capacityWidth = UINT(std::ceil(area.width * dpr)) + 2;
        const UINT capacityHeight = UINT(std::ceil(mid * dpr)) + 2;
        if (!projected.bitmap || projected.width < capacityWidth || projected.height < capacityHeight) {
            projected.width = capacityWidth;
            projected.height = capacityHeight;
            projected.pixels.resize(size_t(capacityWidth) * capacityHeight * 4);
            projected.bitmap.Reset();
            check(target->CreateBitmap(
                D2D1::SizeU(capacityWidth, capacityHeight), nullptr, 0,
                D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                                       float(96 * dpr), float(96 * dpr)),
                projected.bitmap.GetAddressOf()));
            ++allocations;
        }
        const size_t stride = size_t(projected.width) * 4;
        std::fill_n(projected.pixels.data(), stride * ph, uint8_t{0});
        const int sourceWidth = int(texture.image->width()), sourceHeight = int(texture.image->height());
        const auto* source = texture.image->pixels().data();
        const double shade = 1 - sine * .16;
        for (UINT y = 0; y < ph; ++y) {
            const double dy = (top + (y + .5) / dpr - hinge) * (lower ? 1 : -1);
            if (dy < 0) {
                continue;
            }
            const double denominator = cosine - dy * sine / distance;
            if (denominator <= 0) {
                continue;
            }
            const double offset = dy / denominator;
            if (offset >= mid) {
                continue;
            }
            const double scale = distance / (distance + offset * sine);
            const double sy = (mid + (lower ? offset : -offset)) * sourceHeight / area.height - .5;
            const int iy = int(std::floor(sy));
            const float fy = float(sy - iy);
            const auto* row0 = iy >= 0 && iy < sourceHeight ? source + size_t(iy) * sourceWidth * 4 : nullptr;
            const auto* row1 =
                iy + 1 >= 0 && iy + 1 < sourceHeight ? source + size_t(iy + 1) * sourceWidth * 4 : nullptr;
            const double startX =
                (area.width * .5 + (left + .5 / dpr - center) / scale) * sourceWidth / area.width - .5;
            const double step = sourceWidth / (area.width * dpr * scale);
            auto* output = projected.pixels.data() + size_t(y) * stride;
            for (UINT x = 0; x < pw; ++x) {
                const double sx = startX + x * step;
                if (sx < -.5 || sx > sourceWidth - .5) {
                    continue;
                }
                const int ix = int(std::floor(sx));
                const float fx = float(sx - ix);
                for (int c = 0; c < 4; ++c) {
                    const float a = row0 && ix >= 0 && ix < sourceWidth ? row0[ix * 4 + c] : 0;
                    const float b = row0 && ix + 1 >= 0 && ix + 1 < sourceWidth ? row0[(ix + 1) * 4 + c] : 0;
                    const float d = row1 && ix >= 0 && ix < sourceWidth ? row1[ix * 4 + c] : 0;
                    const float e = row1 && ix + 1 >= 0 && ix + 1 < sourceWidth ? row1[(ix + 1) * 4 + c] : 0;
                    const float value = (a + (b - a) * fx) * (1 - fy) + (d + (e - d) * fx) * fy;
                    output[size_t(x) * 4 + c] =
                        uint8_t(std::clamp(std::lround(value * (c == 3 ? 1 : shade)), 0l, 255l));
                }
            }
        }
        const D2D1_RECT_U upload{0, 0, pw, ph};
        check(projected.bitmap->CopyFromMemory(&upload, projected.pixels.data(), UINT(stride)));
        target->DrawBitmap(projected.bitmap.Get(),
                           D2D1::RectF(float(left), float(top), float(left + pw / dpr), float(top + ph / dpr)), 1,
                           D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, D2D1::RectF(0, 0, float(pw / dpr), float(ph / dpr)));
        if (edgeLighting && sine > .02) {
            const double edge = lower ? hinge + extent : hinge - extent;
            const auto edgeColor = mix({0, 0, 0, 255}, {255, 255, 255, 255}, lower ? .50 : .82);
            brush->SetColor(color(edgeColor, sine * .45));
            target->DrawLine(D2D1::Point2F(float(center - area.width * edgeScale * .5), float(edge)),
                             D2D1::Point2F(float(center + area.width * edgeScale * .5), float(edge)), brush.Get(),
                             .65f);
        }
    }

    void card(Rect area, FlipValue state, const Options& options, size_t slot, int period = 0, int beforePeriod = 0,
              bool compactGlyph = false, int footer = -1, int beforeFooter = -1, int role = 0, bool singleDigit = false,
              bool fullDigits = false) {
        if (area.width < 1 || area.height < 1) {
            return;
        }
        if (!compactGlyph) {
            backplate(area, options, fullDigits);
            area = {area.x + 1, area.y + 1, std::max(1., area.width - 2),
                    std::max(1., area.height - (fullDigits ? 2 : 5))};
        }
        if (!compactGlyph && options.reliefPercent > 0) {
            const double radius = std::clamp(options.cornerRadius, 0., std::min(area.width, area.height) * .5);
            for (int i = 4; i > 0; --i) {
                const double spread = i * .5;
                brush->SetColor(color({35, 35, 35, 255}, options.reliefPercent / 100 * (i == 1 ? .10 : .022)));
                target->FillRoundedRectangle(
                    D2D1::RoundedRect(
                        D2D1::RectF(float(area.x - spread), float(area.y - spread + 1.3),
                                    float(area.x + area.width + spread), float(area.y + area.height + spread + 1.3)),
                        float(radius + spread), float(radius + spread)),
                    brush.Get());
            }
        }
        auto next = face(state.after, area, options, compactGlyph, period, footer, role, singleDigit, fullDigits);
        const bool animating = state.progress > 0 && state.progress < 1 &&
                               (state.before != state.after || period != beforePeriod || footer != beforeFooter);
        if (!animating) {
            auto visible = state.progress <= 0 ? face(state.before, area, options, compactGlyph, beforePeriod,
                                                      beforeFooter, role, singleDigit, fullDigits)
                                               : next;
            target->DrawBitmap(visible->bitmap.Get(), rectangle(area));
        } else {
            auto previous = face(state.before, area, options, compactGlyph, beforePeriod, beforeFooter, role,
                                 singleDigit, fullDigits);
            half(next->bitmap.Get(), area, false);
            half(previous->bitmap.Get(), area, true);
            const auto motion = compactGlyph ? flipSecondsMotion(state.progress) : flipMotion(state.progress);
            if (!compactGlyph && (!options.modern || options.appearance.background)) {
                const double shade = std::sin(motion.angle) * .24;
                const double depth = std::max(4., area.height * (.045 + std::sin(motion.angle) * .28));
                const double middle = area.y + area.height * .5;
                if (!castShadow) {
                    const D2D1_GRADIENT_STOP stops[]{{0, D2D1::ColorF(0, 0, 0, 1)}, {1, D2D1::ColorF(0, 0, 0, 0)}};
                    ComPtr<ID2D1GradientStopCollection> collection;
                    check(target->CreateGradientStopCollection(stops, 2, collection.GetAddressOf()));
                    check(target->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, 1)), collection.Get(),
                        castShadow.GetAddressOf()));
                }
                castShadow->SetStartPoint(D2D1::Point2F(0, float(middle)));
                castShadow->SetEndPoint(D2D1::Point2F(0, float(middle + depth)));
                castShadow->SetOpacity(float(shade * options.cardColor.a / 255));
                target->FillRectangle(D2D1::RectF(float(area.x + 1), float(middle), float(area.x + area.width - 1),
                                                  float(middle + depth)),
                                      castShadow.Get());
            }
            moving(motion.lower ? *next : *previous, area, motion.lower, motion.angle, slot, !compactGlyph);
        }
        if (!compactGlyph) {
            hardware(area, options, singleDigit, fullDigits);
        }
    }
};

FlipRenderer::FlipRenderer() : impl(std::make_unique<Impl>()) {}

FlipRenderer::~FlipRenderer() = default;

void FlipRenderer::bindOutput(const CdCreateContext& context) {
    impl->canvas.bindGpu(context);
}

FlipCacheUsage FlipRenderer::cacheUsage() const {
    FlipCacheUsage usage{impl->faces.size(), impl->faceBytes, 0, impl->allocations};
    for (const auto& projection : impl->projections) {
        usage.projectionBytes += projection.pixels.capacity() + size_t(projection.width) * projection.height * 4;
    }
    return usage;
}

void FlipRenderer::trimCaches() {
    impl->clearFaces();
    impl->projections = {};
    impl->faceOwner.Reset();
    impl->canvas.trimCaches();
}

bool FlipRenderer::render(Spec spec, const Options& options, Time time, const FlipPose& pose, const CdFrame& frame,
                          Rect safe, std::string* error) {
    const cdsdk::LanguageScope languageScope(options.language);
    try {
        auto& p = *impl;
        if (!p.canvas.valid(frame)) {
            throw std::invalid_argument("Invalid flip clock frame");
        }
        p.surface(frame);
        if (p.fonts->select(p.write.Get(), options.fontFamily)) {
            p.clearFaces();
        }
        p.selectStyle(options);
        p.canvas.fontCollection(p.fonts->collection());
        const double width = frame.width / frame.device_pixel_ratio, height = frame.height / frame.device_pixel_ratio;
        if (safe.width <= 0 || safe.height <= 0) {
            safe = {0, 0, width, height};
        }
        safe.x = std::clamp(safe.x, 0., width);
        safe.y = std::clamp(safe.y, 0., height);
        safe.width = std::clamp(safe.width, 0., width - safe.x);
        safe.height = std::clamp(safe.height, 0., height - safe.y);
        const auto geometry = arrangeFlip(spec, safe.width, safe.height, options.seconds);
        // Layout changes can keep the same face dimensions but move the footer.
        if (p.geometry.seconds.width != geometry.seconds.width) {
            p.clearFaces();
        }
        p.geometry = geometry;
        auto painting = p.canvas.frame(frame, {safe.x, safe.y, safe.width, safe.height});
        p.prepareTarget(p.canvas, frame.device_pixel_ratio);
        const int period = options.twelveHour ? (time.hour < 12 ? 1 : 2) : 0;
        const bool crossedPeriod =
            pose.values[0].before == 11 && pose.values[0].after == 12 && pose.values[0].before != pose.values[0].after;
        const int beforePeriod = period && crossedPeriod ? 3 - period : period;
        const bool minuteTurning = turning(pose.values[1]);
        const int oldMinuteSecond = pose.minuteBeforeSecond >= 0 ? pose.minuteBeforeSecond : pose.values[2].before;
        // At rollover, the footer belongs to the minute flap itself. Between
        // minutes only the tiny transparent seconds glyphs need updating.
        const bool single = options.flipStyle == "digits";
        auto seconds = geometry.seconds;
        const auto group = [&](Rect area, FlipValue state, int role) {
            const int count = single ? 2 : 1;
            const double gap = single ? 4 : 0;
            const double cardWidth = (area.width - gap) / count;
            for (int digit = 0; digit < count; ++digit) {
                auto value = state;
                if (single) {
                    value.before = digit == 0 ? state.before / 10 : state.before % 10;
                    value.after = digit == 0 ? state.after / 10 : state.after % 10;
                    if (digit == 0 && value.before != value.after) {
                        const double delay = std::min(30., options.flipDurationMs * .05);
                        value.progress = std::clamp(
                            (state.progress * options.flipDurationMs - delay) / (options.flipDurationMs - delay), 0.,
                            1.);
                    }
                }
                const bool hourPeriod = role == 0 && digit == 0;
                const bool minuteFooter = role == 1 && digit == count - 1;
                const Rect card{area.x + digit * (cardWidth + gap), area.y, cardWidth, area.height};
                p.card(card, value, options, size_t(role * 2 + digit), hourPeriod ? period : 0,
                       hourPeriod ? beforePeriod : 0, false,
                       options.seconds && minuteTurning && minuteFooter ? pose.values[2].after : -1,
                       options.seconds && minuteTurning && minuteFooter ? oldMinuteSecond : -1, role, single);
                if (minuteFooter) {
                    const auto footer = arrangeFlipFace(card.width - 2, card.height - 5, single).seconds;
                    seconds = {card.x + 1 + footer.x, card.y + 1 + footer.y, footer.width, footer.height};
                }
            }
        };
        group(geometry.hours, pose.values[0], 0);
        group(geometry.minutes, pose.values[1], 1);
        if (options.seconds && !minuteTurning) {
            p.card(seconds, pose.values[2], options, 4, 0, 0, true);
        }
        painting.finish();
        return true;
    } catch (const std::exception& failure) {
        if (error) {
            *error = failure.what();
        }
        return false;
    }
}

void FlipRenderer::paintCards(cybercanvas::Canvas& output, const std::array<Rect, 3>& areas, const Options& options,
                              const FlipPose& pose) {
    auto& p = *impl;
    D2D1_MATRIX_3X2_F transform{};
    output.target->GetTransform(&transform);
    const double density = std::hypot(transform._11, transform._12) * output.devicePixelRatio();
    p.prepareTarget(output, std::clamp(density, .5, 4.));
    p.canvas.resourceAccount(output.resourceAccount());
    if (p.fonts->select(p.write.Get(), options.fontFamily)) {
        p.clearFaces();
    }
    p.selectStyle(options);
    p.canvas.fontCollection(p.fonts->collection());
    for (size_t i = 0; i < (options.seconds ? areas.size() : areas.size() - 1); ++i) {
        p.card(areas[i], pose.values[i], options, i, 0, 0, false, -1, -1, 0, false, true);
    }
}
}  // namespace clockplugin
