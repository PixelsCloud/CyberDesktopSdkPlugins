#include "plugins/hourglass-suite/ModernView.h"

#include <d2d1.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

#include "plugins/hourglass-suite/Hourglass.h"
#include "plugins/hourglass-suite/PhysicalSand.h"

namespace hourglassplugin {
namespace {
class PixelScope {
public:
    explicit PixelScope(ID2D1RenderTarget& target);
    ~PixelScope();

private:
    ID2D1RenderTarget& target_;
    D2D1_ANTIALIAS_MODE previous_;
};

PixelScope::PixelScope(ID2D1RenderTarget& target) : target_(target), previous_(target.GetAntialiasMode()) {
    target_.SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
}

PixelScope::~PixelScope() {
    target_.SetAntialiasMode(previous_);
}

void pixelTime(cdsdk::Canvas& canvas, int seconds, double width, double height, uint32_t ink) {
    constexpr unsigned glyphs[10][7]{{7, 5, 5, 5, 5, 5, 7}, {2, 6, 2, 2, 2, 2, 7}, {7, 1, 1, 7, 4, 4, 7},
                                     {7, 1, 1, 7, 1, 1, 7}, {5, 5, 5, 7, 1, 1, 1}, {7, 4, 4, 7, 1, 1, 7},
                                     {7, 4, 4, 7, 5, 5, 7}, {7, 1, 1, 2, 2, 2, 2}, {7, 5, 5, 7, 5, 5, 7},
                                     {7, 5, 5, 7, 1, 1, 7}};
    const int minutes = seconds / 60, remainder = seconds % 60;
    const auto text = (minutes < 10 ? L"0" : L"") + std::to_wstring(minutes) + L":" + (remainder < 10 ? L"0" : L"") +
                      std::to_wstring(remainder);
    const double left = width * 55 / 148, right = width - 8 * width / 148;
    const int columns = int(text.size() - 1) * 4 + 1;
    const double requested = std::min((right - left) / columns, height * 35 / 88 / 7);
    const double dpi = canvas.devicePixelRatio();
    const double physical = std::floor(requested * dpi);
    const double pixel = physical >= 1 ? physical / dpi : requested;
    double x = left + (right - left - columns * pixel) / 2;
    const double y = (height - 7 * pixel) / 2;
    for (const auto character : text) {
        if (character == L':') {
            for (int row : {2, 4}) {
                canvas.rectangle({x, y + row * pixel, pixel, pixel}, ink);
            }
            x += 2 * pixel;
            continue;
        }
        for (int row = 0; row < 7; ++row) {
            // Merge adjacent solid cells, preserving the existing 3x7 pixel font.
            const auto bits = glyphs[character - L'0'][row];
            for (int col = 0; col < 3;) {
                if (!(bits & (1u << (2 - col)))) {
                    ++col;
                    continue;
                }
                const int begin = col;
                while (col < 3 && (bits & (1u << (2 - col)))) {
                    ++col;
                }
                canvas.rectangle({x + begin * pixel, y + row * pixel, (col - begin) * pixel, pixel}, ink);
            }
        }
        x += 4 * pixel;
    }
}
}  // namespace

void drawModernHourglass(cdsdk::Canvas& canvas, const Model& model, const Options& options, double width,
                         double height) {
    const auto& style = options.style;
    const double areaWidth = options.showTimer ? width * .37 : width;
    const double pixel = std::max(.1, std::min(areaWidth * .72 / 19, height * .62 / 29));
    const double gx = (areaWidth - 19 * pixel) / 2, gy = (height - 29 * pixel) / 2;
    const cybercanvas::Point center{gx + 9.5 * pixel, gy + 14.5 * pixel};
    const double angle = model.angle(), radians = angle * std::numbers::pi / 180;
    const double rotatedWidth = (19 * std::abs(std::cos(radians)) + 29 * std::abs(std::sin(radians))) * pixel;
    const double rotatedHeight = (29 * std::abs(std::cos(radians)) + 19 * std::abs(std::sin(radians))) * pixel;
    const double fit = std::min({1., (areaWidth - 8) / rotatedWidth, (height - 12) / rotatedHeight});
    const auto frame = cdsdk::mixColor(style.secondary, style.accent, .12);
    const auto glass = cdsdk::mixColor(style.surface, style.secondary, .10);
    const auto sand = options.color == "mint"   ? 0x72AD8BFFu
                      : options.color == "cyan" ? 0x69A9BEFFu
                      : (style.surface >> 24) + ((style.surface >> 16) & 255) + ((style.surface >> 8) & 255) < 350
                          ? 0xE1B875FFu
                          : 0xBA8D47FFu;
    const PixelScope pixels(*canvas.target.Get());
    canvas.saved([&] {
        canvas.rotate(angle, center);
        canvas.scale(fit, fit, center);
        for (int row = 2; row <= 26; ++row) {
            const int half = chamberHalfWidth(row);
            canvas.rectangle({gx + (9 - half) * pixel, gy + row * pixel, (half * 2 + 1) * pixel, pixel}, glass);
            for (int sign : {-1, 1}) {
                canvas.rectangle({gx + (9 + sign * (half + 1)) * pixel, gy + row * pixel, pixel, pixel}, frame);
            }
        }
        for (int row : {0, 28}) {
            canvas.rectangle({gx, gy + row * pixel, 19 * pixel, 1.4 * pixel}, style.foreground);
        }
        if (options.physicalSand) {
            for (const auto point : options.physicalSand->sample()) {
                const double side = pixel * .78;
                canvas.rectangle({gx + point.x * pixel - side / 2, gy + point.y * pixel - side / 2, side, side}, sand);
            }
        } else {
            const auto grains = model.sample();
            for (const auto* cells : {&grains.upper, &grains.lower, &grains.falling}) {
                for (const auto cell : *cells) {
                    canvas.rectangle({gx + cell.x * pixel, gy + cell.y * pixel, pixel * .9, pixel * .9}, sand);
                }
            }
        }
    });
    if (options.showTimer) {
        pixelTime(canvas, model.remaining(), width, height, style.foreground);
    }
}
}  // namespace hourglassplugin
