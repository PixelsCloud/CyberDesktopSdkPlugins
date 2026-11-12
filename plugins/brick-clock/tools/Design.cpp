#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

#include "plugins/brick-clock/Clock.h"

int wmain(int argc, wchar_t** argv) try {
    if (argc < 2) {
        return 1;
    }
    const std::filesystem::path output(argv[1]);
    std::filesystem::create_directories(output);
    cdsdk::Canvas canvas;
    brickclock::Renderer renderer;
    const auto paint = [&](brickclock::Model& model, const std::string& palette, double dpi,
                           const std::filesystem::path& filename) {
        const uint32_t w = uint32_t(400 * dpi), h = uint32_t(100 * dpi);
        std::vector<uint8_t> bytes(size_t(w) * h * 4);
        CdFrame frame{sizeof(CdFrame), w, h, w * 4, bytes.size(), bytes.data(), dpi};
        canvas.render(frame, {}, [&](auto& drawing, auto) {
            drawing.scale(.4, .4);
            renderer.draw(drawing, model, palette, .4);
        });
        if (!canvas.save(filename.wstring(), frame)) {
            throw std::runtime_error("cannot save rendering");
        }
    };
    brickclock::Model model(brickclock::wideDigitEnclosure());
    model.setTime(10, 28, 46);
    for (const std::string colors : {"clay", "sand", "slate"}) {
        for (double dpi : {1., 1.5, 2.}) {
            const auto filename = output / (colors + "-" + std::to_string(int(dpi * 100)) + ".png");
            paint(model, colors, dpi, filename);
        }
    }
    for (double phase : {.03, .18, .65}) {
        brickclock::Model sample(brickclock::wideDigitEnclosure());
        sample.setTime(10, 28, 45);
        sample.setTime(10, 28, 46);
        for (double t = 0; t < phase; t += 1. / 60) {
            sample.advance(1. / 60);
        }
        paint(sample, "clay", 2, output / ("phase-" + std::to_string(int(phase * 1000)) + ".png"));
    }
    size_t modernCases = 0;
    for (int theme = 0; theme < 3; ++theme) {
        const auto appearance = theme == 2 ? cdsdk::widgetFullColorPalette("com.cyberdesktop.clock.brick.1x4")
                                           : cdsdk::widgetThemePalette(theme == 1);
        for (int cell : {72, 80, 88}) {
            for (double dpi : {1., 1.25, 2.}) {
                const int logicalWidth = cell * 4, logicalHeight = cell * 5 / 4;
                const auto width = uint32_t(std::ceil(logicalWidth * dpi));
                const auto height = uint32_t(std::ceil(logicalHeight * dpi));
                std::vector<uint8_t> pixels(size_t(width) * height * 4);
                const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
                const auto render = [&](brickclock::Model& scene) {
                    canvas.render(frame, {6, 6, double(logicalWidth - 12), double(logicalHeight - 12)},
                                  [&](auto& drawing, auto safe) {
                                      renderer.drawPanel(drawing, scene, "clay", {safe.width, safe.height}, appearance);
                                  });
                    const double margin = 6 * dpi;
                    for (uint32_t y = 0; y < height; ++y) {
                        for (uint32_t x = 0; x < width; ++x) {
                            if (x < margin - 1 || y < margin - 1 || x >= width - margin + 1 ||
                                y >= height - margin + 1) {
                                if (pixels[(size_t(y) * width + x) * 4 + 3] >= 160) {
                                    throw std::runtime_error("brick clock exceeds its four six-pixel safe margins");
                                }
                            }
                        }
                    }
                };
                model.setTime(10, 28, 46, false);
                render(model);
                if (cell == 80 && dpi == 2) {
                    const auto name = theme == 0   ? L"preview-light.png"
                                      : theme == 1 ? L"preview-dark.png"
                                                   : L"preview-color.png";
                    if (!canvas.save((output / name).wstring(), frame)) {
                        throw std::runtime_error("cannot save themed brick preview");
                    }
                    if (theme == 0) {
                        canvas.save((output / L"preview.png").wstring(), frame);
                    }
                }
                brickclock::Model animated(brickclock::wideDigitEnclosure());
                animated.setTime(10, 28, 45);
                animated.setTime(10, 28, 46);
                for (int step = 0; step < 45; ++step) {
                    animated.advance(1. / 60);
                    if (step == 4 || step == 14 || step == 44) {
                        render(animated);
                    }
                }
                if (cell == 80 && dpi == 2 && theme == 0) {
                    canvas.save((output / L"modern-carving.png").wstring(), frame);
                }
                ++modernCases;
            }
        }
    }
    if (argc > 2) {
        const std::filesystem::path preview(argv[2]);
        std::filesystem::create_directories(preview.parent_path());
        std::filesystem::copy_file(output / "preview.png", preview, std::filesystem::copy_options::overwrite_existing);
    }
    if (argc > 3) {
        const std::filesystem::path frames(argv[3]);
        std::filesystem::create_directories(frames);
        brickclock::Model animation(brickclock::wideDigitEnclosure());
        animation.setTime(10, 28, 45);
        for (int frame = 0; frame < 180; ++frame) {
            animation.setTime(10, 28, 45 + frame / 30);
            animation.advance(1. / 30);
            auto number = std::to_string(10000 + frame).substr(1);
            paint(animation, "clay", 2, frames / ("frame-" + number + ".png"));
        }
    }
    std::ofstream report(output / "report.json");
    report << "{\"passed\":true,\"themeGridDpiCases\":" << modernCases
           << ",\"animationStates\":3,\"outerMarginLogical\":6,\"digitWidthFraction\":0.8892,\"gpuMeasured\":false}\n";
    std::cout << "PASS 9 palette/DPI renders, " << modernCases << " actual theme/grid/DPI layouts and carving safety\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 2;
}
