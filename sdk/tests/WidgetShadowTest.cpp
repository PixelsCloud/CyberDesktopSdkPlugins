#include <CyberCanvas/Canvas.h>
#include <CyberCanvas/GpuInterop.h>
#include <d3d11.h>
#include <sdk/Appearance.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

struct Picture {
    uint32_t width, height;
    double dpi;
    std::vector<uint8_t> pixels;

    explicit Picture(double scale)
        : width(uint32_t(264 * scale)), height(uint32_t(160 * scale)), dpi(scale), pixels(size_t(width) * height * 4) {}

    cybercanvas::FrameBuffer frame() {
        return {width, height, width * 4, pixels.size(), pixels.data(), dpi};
    }

    int alpha(double x, double y) const {
        return pixels[(size_t(y * dpi) * width + size_t(x * dpi)) * 4 + 3];
    }
};

constexpr cybercanvas::Rect kPanel{6, 6, 252, 148};

void paint(cybercanvas::Canvas& canvas, Picture& picture, const cdsdk::WidgetAppearance& style) {
    canvas.render(picture.frame(), kPanel, [&](auto& draw, auto) {
        cdsdk::widgetBackground(draw, style, {0, 0, kPanel.width, kPanel.height});
    });
}

void margins(const Picture& picture) {
    check(picture.alpha(5, 80) > 0 && picture.alpha(258, 80) > 0 && picture.alpha(132, 5) > 0 &&
              picture.alpha(132, 154) > 0,
          "Shadow was clipped at one of the four safe-content edges");
    check(picture.alpha(0, 80) <= 1 && picture.alpha(263, 80) <= 1 && picture.alpha(132, 0) <= 1 &&
              picture.alpha(132, 159) <= 1,
          "Shadow did not fade before the tile boundary");
    check(picture.alpha(5, 5) < picture.alpha(5, 80), "Rounded shadow corners became rectangular");
}

void gpu(cybercanvas::Canvas& canvas, cybercanvas::GpuSurface& surface, ID3D11Device* device,
         ID3D11DeviceContext* context, Picture& output, const cdsdk::WidgetAppearance& style) {
    const auto frame = output.frame();
    auto* view = surface.render(device, context, output.width, output.height, output.dpi,
                                [&](ID2D1RenderTarget* target, bool batched) {
                                    canvas.targetForFrame(target, frame, batched);
                                    paint(canvas, output, style);
                                    return true;
                                });
    check(view != nullptr, "GPU panel rendering failed");
    cybercanvas::ComPtr<ID3D11Resource> resource;
    view->GetResource(resource.GetAddressOf());
    cybercanvas::ComPtr<ID3D11Texture2D> texture;
    cybercanvas::require(resource.As(&texture));
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = description.MiscFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    cybercanvas::ComPtr<ID3D11Texture2D> staging;
    cybercanvas::require(device->CreateTexture2D(&description, nullptr, staging.GetAddressOf()));
    context->CopyResource(staging.Get(), texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    cybercanvas::require(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
    for (uint32_t y = 0; y < output.height; ++y) {
        const auto* row = static_cast<const uint8_t*>(mapped.pData) + size_t(y) * mapped.RowPitch;
        for (uint32_t x = 0; x < output.width; ++x) {
            auto* pixel = output.pixels.data() + (size_t(y) * output.width + x) * 4;
            pixel[0] = row[x * 4 + 2];
            pixel[1] = row[x * 4 + 1];
            pixel[2] = row[x * 4];
            pixel[3] = row[x * 4 + 3];
        }
    }
    context->Unmap(staging.Get(), 0);
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    check(argc == 2, "Usage: cd_widget_shadow_tests output-directory");
    const std::filesystem::path output(argv[1]);
    std::filesystem::create_directories(output);
    cybercanvas::ComPtr<ID3D11Device> device;
    cybercanvas::ComPtr<ID3D11DeviceContext> context;
    cybercanvas::require(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                           nullptr, 0, D3D11_SDK_VERSION, device.GetAddressOf(), nullptr,
                                           context.GetAddressOf()));
    cybercanvas::Canvas cpu, hardware;
    cybercanvas::GpuSurface surface;
    const std::array styles{cdsdk::widgetThemePalette(false), cdsdk::widgetThemePalette(true),
                            cdsdk::widgetFullColorPalette("com.cyberdesktop.weather.1x2")};
    int pairs = 0;
    for (double dpi : {1., 1.25, 1.5, 2., 3.}) {
        for (size_t theme = 0; theme < styles.size(); ++theme) {
            Picture software(dpi), accelerated(dpi);
            paint(cpu, software, styles[theme]);
            margins(software);
            gpu(hardware, surface, device.Get(), context.Get(), accelerated, styles[theme]);
            margins(accelerated);
            int maximumDifference = 0;
            for (size_t i = 3; i < software.pixels.size(); i += 4) {
                const auto pixel = i / 4;
                const auto x = pixel % software.width, y = pixel / software.width;
                if (x + 1 > 6 * dpi && x < 258 * dpi && y + 1 > 6 * dpi && y < 154 * dpi) {
                    continue;
                }
                maximumDifference =
                    std::max(maximumDifference, std::abs(int(software.pixels[i]) - int(accelerated.pixels[i])));
            }
            if (maximumDifference > 4) {
                std::cerr << "Shadow alpha difference " << maximumDifference << " at DPI " << dpi << " theme " << theme
                          << '\n';
            }
            check(maximumDifference <= 4, "CPU and GPU shadow alpha differ materially");
            if (dpi == 2) {
                const auto name = "panel-theme-" + std::to_string(theme);
                check(cpu.save((output / (name + "-cpu.png")).wstring(), software.frame()), "Save CPU preview");
                check(cpu.save((output / (name + "-gpu.png")).wstring(), accelerated.frame()), "Save GPU preview");
                Picture preview(dpi);
                cybercanvas::Canvas backdrop;
                backdrop.render(preview.frame(), {}, [&](auto& draw, auto area) {
                    draw.rectangle(area, 0xAEB8C2FF);
                    draw.blit(accelerated.frame(), {0, 0, 264, 160});
                });
                check(backdrop.save((output / (name + "-on-desktop.png")).wstring(), preview.frame()),
                      "Save composited shadow preview");
            }
            ++pairs;
        }
    }
    Picture picture(1.5);
    auto style = styles.front();
    paint(cpu, picture, style);
    const auto stable = picture.pixels;
    const auto builds = cpu.stats().panelShadowBuilds;
    const auto bytes = cpu.stats().surfaceBytes;
    for (int i = 0; i < 100; ++i) {
        paint(cpu, picture, style);
    }
    check(cpu.stats().panelShadowBuilds == builds && picture.pixels == stable,
          "Unchanged shadow recreated resources or changed pixels");
    style.shadow = false;
    paint(cpu, picture, style);
    check(picture.alpha(5, 80) == 0 && cpu.stats().surfaceBytes == bytes,
          "Shadow adds a panel-sized backing surface or cannot be disabled");
    style.background = false;
    style.shadow = true;
    paint(cpu, picture, style);
    check(std::all_of(picture.pixels.begin(), picture.pixels.end(),
                      [](uint8_t byte) {
                          return byte == 0;
                      }),
          "Hidden background retained its shadow");
    style = styles.front();
    cpu.render(picture.frame(), kPanel, [&](auto& draw, auto) {
        cdsdk::widgetBackground(draw, style, {0, 0, kPanel.width, kPanel.height});
        draw.box(-6, -6, 264, 160, 0, 0xFF0000FF);
    });
    check(picture.alpha(5, 80) < 255, "Shadow failed to restore the content clip");
    cpu.render(picture.frame(), kPanel, [&](auto& draw, auto) {
        draw.clipped({20, 20, 40, 40}, [&] {
            cdsdk::widgetBackground(draw, style, {0, 0, kPanel.width, kPanel.height});
        });
    });
    check(picture.alpha(5, 80) == 0 && picture.alpha(30, 30) == 255, "Shadow escaped an explicit nested content clip");
    std::ofstream report(output / "performance.tsv");
    report << "shadow\tcpuWallMicrosecondsPerFrameIncludingWicRasterization\tbrushRebuilds\n";
    for (bool enabled : {false, true, true, false}) {
        style.shadow = enabled;
        paint(cpu, picture, style);
        const auto before = cpu.stats().panelShadowBuilds;
        const auto begin = std::chrono::steady_clock::now();
        for (int i = 0; i < 120; ++i) {
            paint(cpu, picture, style);
        }
        const auto elapsed = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin);
        report << enabled << '\t' << elapsed.count() / 120 << '\t' << cpu.stats().panelShadowBuilds - before << '\n';
        check(cpu.stats().panelShadowBuilds == before, "Warm shadow allocated new target resources");
    }
    check(cpu.trimCaches(), "Idle shadow cache did not retire");
    paint(cpu, picture, styles.front());
    margins(picture);
    std::ofstream gpuReport(output / "gpu-performance.tsv");
    gpuReport << "shadow\tgpuTimestampMicrosecondsPerFrame\tcpuSubmissionMicrosecondsPerFrame\tbrushRebuilds\n";
    for (bool enabled : {false, true, true, false}) {
        style = styles.front();
        style.shadow = enabled;
        const auto submit = [&] {
            return surface.render(device.Get(), context.Get(), picture.width, picture.height, picture.dpi,
                                  [&](ID2D1RenderTarget* target, bool batched) {
                                      hardware.targetForFrame(target, picture.frame(), batched);
                                      paint(hardware, picture, style);
                                      return true;
                                  }) != nullptr;
        };
        check(submit(), "Warm GPU submission");
        cybercanvas::ComPtr<ID3D11Query> disjoint, start, end;
        D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        cybercanvas::require(device->CreateQuery(&query, disjoint.GetAddressOf()));
        query.Query = D3D11_QUERY_TIMESTAMP;
        cybercanvas::require(device->CreateQuery(&query, start.GetAddressOf()));
        cybercanvas::require(device->CreateQuery(&query, end.GetAddressOf()));
        context->Begin(disjoint.Get());
        context->End(start.Get());
        const auto before = hardware.stats().panelShadowBuilds;
        const auto begin = std::chrono::steady_clock::now();
        for (int i = 0; i < 120; ++i) {
            check(submit(), "Steady GPU submission");
        }
        const auto elapsed = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin);
        context->End(end.Get());
        context->End(disjoint.Get());
        context->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT timing{};
        uint64_t first = 0, last = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        const auto wait = [&](ID3D11Query* pending, void* data, UINT size) {
            HRESULT status;
            do {
                status = context->GetData(pending, data, size, 0);
                check(std::chrono::steady_clock::now() < deadline, "GPU timestamp query timed out");
                if (status == S_FALSE) {
                    Sleep(1);
                }
            } while (status == S_FALSE);
            cybercanvas::require(status);
        };
        wait(disjoint.Get(), &timing, sizeof(timing));
        wait(start.Get(), &first, sizeof(first));
        wait(end.Get(), &last, sizeof(last));
        check(!timing.Disjoint && timing.Frequency && last >= first, "Invalid GPU timestamp interval");
        check(before == hardware.stats().panelShadowBuilds, "Steady GPU frames recreated shadow resources");
        gpuReport << enabled << '\t' << double(last - first) * 1e6 / double(timing.Frequency) / 120 << '\t'
                  << elapsed.count() / 120 << '\t' << hardware.stats().panelShadowBuilds - before << '\n';
    }
    std::cout << "PASS " << pairs << " CPU/hardware GPU theme/DPI pairs; four margins, fade, transparency, "
              << "clip restoration, deterministic warm resources and idle recovery\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
