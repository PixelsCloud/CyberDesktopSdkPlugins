#include <CyberCanvas/GpuInterop.h>
#include <d3d11.h>
#include <sdk/Canvas.h>
#include <sdk/services/RenderOutput.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <vector>

#include "plugins/beat-machine/tools/TestHost.h"
#include "plugins/neon-orbit/Instance.h"
#include "plugins/neon-orbit/Model.h"
#include "plugins/neon-orbit/Renderer.h"

namespace {
using namespace neonorbit;

void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

struct GpuHost {
    CdServiceHostApi api{};
    cybercanvas::ComPtr<ID2D1RenderTarget> target;
    uint32_t scope = 0;
    uint64_t copies = 0, batches = 0, instances = 0;
    GpuHost();
};

GpuHost::GpuHost() {
    api.input.media.base.struct_size = sizeof(api);
    api.input.media.base.abi_version = 1;
    api.query_service = [](void*, const char* id, uint32_t version, void* result, uint32_t size) -> CdResult {
        if (version != 1 || std::strcmp(id, CD_SERVICE_RENDER_OUTPUT) || size < sizeof(CdRenderOutputApi)) {
            return CD_ERROR_UNSUPPORTED;
        }
        *static_cast<CdRenderOutputApi*>(result) = {
            sizeof(CdRenderOutputApi),
            1,
            [](void*) -> CdResult {
                return CD_OK;
            },
            [](void* context, const CdFrame*, CdRenderSession* output) -> CdResult {
                auto& host = *static_cast<GpuHost*>(context);
                *output = {sizeof(*output), 1, CD_OUTPUT_GPU, host.scope, 1, 1, 1, host.target.Get()};
                return CD_OK;
            },
            [](void* context, const CdRenderReport* report) -> CdResult {
                auto& host = *static_cast<GpuHost*>(context);
                host.copies += report->pixel_copy_bytes;
                host.batches += report->sprite_batches;
                host.instances += report->sprite_instances;
                return report->result == CD_OUTPUT_PAINTED ? CD_OK : CD_ERROR_INTERNAL;
            },
            [](void*) -> CdResult {
                return CD_OK;
            }};
        return CD_OK;
    };
}

void modelChecks() {
    Model model;
    Model reportedRate;
    std::array<float, 63> fft{};
    fft[1] = .8f;
    for (int i = 0; i < 60; ++i) {
        model.feed(fft, 0);
        model.advance(1. / 60, false, 1.8, 1);
        reportedRate.feed(fft, 48000);
        reportedRate.advance(1. / 60, false, 1.8, 1);
    }
    const auto& bands = model.state().bands;
    check(bands == reportedRate.state().bands && model.state().barBands == reportedRate.state().barBands &&
              model.state().bass == reportedRate.state().bass && model.state().pulse == reportedRate.state().pulse,
          "real host FFT metadata (rate=0) must retain the same frequency response as explicit-rate preview data");
    check(*std::max_element(bands.begin(), bands.end()) > .7 && *std::min_element(bands.begin(), bands.end()) < .01,
          "individual frequency regions must respond differently");
    check(std::distance(bands.begin(), std::max_element(bands.begin(), bands.end())) == 1 && bands[2] < .001,
          "host logarithmic bands retain their original frequency identity without a second remapping");
    for (int i = 0; i < 180; ++i) {
        model.advance(1. / 60, true, 1.8, 1);
    }
    check(*std::max_element(bands.begin(), bands.end()) < .001 && model.state().barBands[1] == 0,
          "lost source returns bars to ambient movement");
    check(model.state().seconds > 3.9, "silent animation continues");
    fft.fill(NAN);
    model.feed(fft, 48000);
    model.advance(1. / 60, false, 1.8, 1);
    check(std::all_of(bands.begin(), bands.end(),
                      [](float f) {
                          return std::isfinite(f);
                      }),
          "reject invalid samples");

    fft.fill(.5f);
    fft[4] = .25f;
    fft[8] = .9f;
    model.feed(fft, 0);
    model.advance(1. / 60, false, 1.8, 1);
    const auto& barBands = model.state().barBands;
    check(barBands[0] < .6f && barBands[8] > barBands[0] + .15f && barBands[0] > barBands[4] + .15f,
          "dense moderate spectrum must leave visible headroom for distinct peaks");
    fft[8] = 1;
    model.feed(fft, 0);
    model.advance(1. / 60, false, 5, 1);
    check(barBands[0] < .85f && barBands[8] == 1, "highest gain leaves room for full-scale peaks");
}

void triangleFlights() {
    Model model;
    model.advance(.1, true, 1.8, 1);
    model.advance(.1, true, 1.8, 1);
    const auto initial = model.state().triangles;
    for (int i = 0; i < 60; ++i) {
        model.advance(1. / 60, true, 1.8, 1);
    }
    bool flying = false;
    for (size_t i = 0; i < initial.size(); ++i) {
        const auto& before = initial[i];
        const auto& after = model.state().triangles[i];
        if (before.opacity > 0 && after.opacity > 0) {
            check(std::hypot(after.x - 160, after.y - 80) > std::hypot(before.x - 160, before.y - 80) + 8 &&
                      after.size > before.size && after.angle != before.angle,
                  "triangles leave the center, rotate and grow with their own flight age");
            flying = true;
        }
    }
    check(flying, "continuous central emitter is populated");
    bool retired = false;
    for (int tick = 0; tick < 1200; ++tick) {
        const auto before = model.state().triangles;
        model.advance(1. / 60, true, 1.8, 1, 64);
        for (size_t i = 0; i < before.size(); ++i) {
            const auto& after = model.state().triangles[i];
            check(std::isfinite(after.x) && std::isfinite(after.y) && after.opacity >= 0 && after.opacity <= 1,
                  "bounded triangle pool keeps finite state");
            retired |= before[i].opacity > 0 && after.opacity == 0;
        }
    }
    check(retired, "triangles fade and retire instead of accumulating forever");
}

void lifecycle() {
    Host host;
    {
        const auto context = host.context("com.cyberdesktop.music.neon-orbit.4x2");
        Instance instance(context);
        check(host.audio.size() == 1 && host.status.size() == 1 && host.timers.size() == 1,
              "one audio subscription and one timer");
        host.send(.8f);
        host.advance(16);
        instance.setPaused(true);
        check(host.audio.empty() && host.status.empty() && host.timers.empty(), "hide releases watches and timer");
        instance.setPaused(false);
        check(host.audio.size() == 1 && host.timers.size() == 1, "resume subscribes once");
        CdSettingValue value{};
        value.struct_size = sizeof(value);
        value.type = CD_SETTING_TOGGLE;
        value.id = "reduced_motion";
        value.integer = 1;
        check(instance.applySettings(&value, 1) == CD_OK && host.timers.empty() && host.audio.empty(),
              "reduced motion suspends work");
    }
    check(host.timers.empty() && host.audio.empty() && host.status.empty(), "destruction retires callbacks");
}

void previews(const std::filesystem::path& output) {
    Renderer renderer;
    Model model;
    std::array<float, 63> fft{};
    for (size_t i = 0; i < fft.size(); ++i) {
        fft[i] = float(.05 + .13 * (.5 + .5 * std::sin(i * .7)));
    }
    for (int i = 0; i < 90; ++i) {
        model.feed(fft, 0);
        model.advance(1. / 60, false, 1.8, 1);
    }
    for (double dpi : {1., 1.25, 1.5, 2.}) {
        const uint32_t w = uint32_t(320 * dpi), h = uint32_t(200 * dpi);
        std::vector<uint8_t> pixels(size_t(w) * h * 4);
        const CdFrame frame{sizeof(frame), w, h, w * 4, uint64_t(pixels.size()), pixels.data(), dpi};
        check(renderer.render(model.state(), {}, frame, {}), "native renderer and DPI switch");
        size_t painted = 0;
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                if (!pixels[(size_t(y) * w + x) * 4 + 3]) {
                    continue;
                }
                ++painted;
                check(x >= 6 * dpi && y >= 6 * dpi && x < w - 6 * dpi && y < h - 6 * dpi, "four margins at actual DPI");
            }
        }
        check(painted > 10000, "scene visible");
        check(renderer.save((output / (dpi == 1 ? L"actual-size.png" : L"preview.png")).wstring(), frame),
              "save native output");
        const auto before = pixels;
        Appearance noWater;
        noWater.water = false;
        check(renderer.render(model.state(), noWater, frame, {}) && pixels != before,
              "reflection comes from current scene");
    }
}

void circularSeam(const std::filesystem::path& output) {
    Renderer renderer;
    Appearance appearance;
    appearance.background = appearance.stars = appearance.water = false;
    appearance.glow = 0;
    constexpr uint32_t width = 640, height = 400;
    std::vector<uint8_t> pixels(size_t(width) * height * 4);
    const CdFrame frame{sizeof(frame), width, height, width * 4, uint64_t(pixels.size()), pixels.data(), 2};
    for (bool reversed : {false, true}) {
        State state;
        for (size_t i = 0; i < state.barBands.size(); ++i) {
            const float ramp = float(i) / float(state.barBands.size() - 1);
            state.barBands[i] = reversed ? ramp : 1 - ramp;
        }
        check(renderer.render(state, appearance, frame, {}), "render contrasting spectrum endpoints");
        // This 2x DPI fixture centers the ring at (320, 162.4), scale 1.88.
        const auto extentForBar = [&](int bar) {
            const double angle = bar * 2 * std::numbers::pi / 96;
            double extent = 0;
            for (double radius = 38; radius <= 72; radius += .25) {
                const auto x = uint32_t(std::lround(320 + std::cos(angle) * radius * 1.88));
                const auto y = uint32_t(std::lround(162.4 + std::sin(angle) * radius * 1.88));
                if (pixels[(size_t(y) * width + x) * 4 + 3] > 128) {
                    extent = radius;
                }
            }
            check(extent > 38, "seam bars remain visible");
            return extent;
        };
        double previous = 0, maximumJump = 0;
        // Include the complete local transition as well as both join sides.
        for (int bar = 34; bar <= 50; ++bar) {
            const double extent = extentForBar(bar);
            if (previous > 0) {
                maximumJump = std::max(maximumJump, std::abs(extent - previous));
            }
            previous = extent;
        }
        check(maximumJump < 4.5, "contrasting high/low bands must not form a circular seam cliff");
        check(std::abs(extentForBar(24) - extentForBar(72)) > 5,
              "a directional spectrum must not be mirrored onto the other semicircle");
        check(renderer.save((output / (reversed ? "seam-quiet.png" : "seam-loud.png")).wstring(), frame),
              "save seam regression fixture");
    }
}

void gpuChecks(const std::filesystem::path& output) {
    cybercanvas::ComPtr<ID3D11Device> device;
    cybercanvas::ComPtr<ID3D11DeviceContext> context;
    cybercanvas::require(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                           nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
    GpuHost host;
    const CdCreateContext create{
        sizeof(create), 1, "com.cyberdesktop.music.neon-orbit.4x2", "gpu-test", "", &host.api.input.media.base, &host};
    Renderer renderer;
    renderer.bind(create);
    cybercanvas::GpuSurface surface;
    Model model;
    std::ofstream report(output / "gpu-submission.csv");
    report << "dpi,cpu_submit_ms,pixel_copy_bytes,frames,gpu_blur,gpu_elapsed_ms_per_frame\n";
    for (double dpi : {1., 2.}) {
        const uint32_t w = uint32_t(320 * dpi), h = uint32_t(200 * dpi);
        const CdFrame frame{sizeof(frame), w, h, w * 4, 0, nullptr, dpi};
        auto draw = [&](ID2D1RenderTarget* target, bool batched) {
            host.target = target;
            host.scope = batched;
            const bool ok = renderer.render(model.state(), {}, frame, {});
            host.target.Reset();
            return ok;
        };
        check(surface.render(device.Get(), context.Get(), w, h, dpi, draw) != nullptr,
              "GPU-only output with null CPU pixels");
        check(renderer.gpuGlow(), "native GPU blur enabled");
        host.copies = 0;
        cybercanvas::ComPtr<ID3D11Query> disjoint, begin, end;
        D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        cybercanvas::require(device->CreateQuery(&query, &disjoint));
        query.Query = D3D11_QUERY_TIMESTAMP;
        cybercanvas::require(device->CreateQuery(&query, &begin));
        cybercanvas::require(device->CreateQuery(&query, &end));
        context->Begin(disjoint.Get());
        context->End(begin.Get());
        const auto start = std::chrono::steady_clock::now();
        std::array<float, 63> fft{};
        for (int i = 0; i < 120; ++i) {
            for (size_t j = 0; j < fft.size(); ++j) {
                const double bass = std::exp(-std::pow((double(j) - 12) / 2, 2));
                const double middle = std::exp(-std::pow((double(j) - 35) / 5, 2));
                const double pulse = .1 + .9 * std::pow(.5 + .5 * std::sin(i * .18), 4);
                fft[j] = float(.002 + .4 * bass * pulse + .09 * middle);
            }
            model.feed(fft, 0);
            model.advance(1. / 60, false, 1.8, 1);
            check(surface.render(device.Get(), context.Get(), w, h, dpi, draw) != nullptr,
                  "retained surfaces draw consecutive frames");
        }
        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 120;
        context->End(end.Get());
        context->End(disjoint.Get());
        check(host.copies == 0, "no CPU frame readback");
        // Explicit test-only readback; the measured production render path above has none.
        cybercanvas::ComPtr<ID3D11Resource> resource;
        cybercanvas::ComPtr<ID3D11Texture2D> texture, staging;
        surface.view()->GetResource(&resource);
        cybercanvas::require(resource.As(&texture));
        D3D11_TEXTURE2D_DESC descriptor{};
        texture->GetDesc(&descriptor);
        check(descriptor.Format == DXGI_FORMAT_B8G8R8A8_UNORM, "known premultiplied capture format");
        descriptor.Usage = D3D11_USAGE_STAGING;
        descriptor.BindFlags = descriptor.MiscFlags = 0;
        descriptor.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        cybercanvas::require(device->CreateTexture2D(&descriptor, nullptr, &staging));
        context->CopyResource(staging.Get(), texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        cybercanvas::require(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
        std::vector<uint8_t> rgba(size_t(w) * h * 4);
        for (uint32_t y = 0; y < h; ++y) {
            const auto* row = static_cast<const uint8_t*>(mapped.pData) + size_t(y) * mapped.RowPitch;
            for (uint32_t x = 0; x < w; ++x) {
                auto* pixel = rgba.data() + (size_t(y) * w + x) * 4;
                pixel[0] = row[x * 4 + 2];
                pixel[1] = row[x * 4 + 1];
                pixel[2] = row[x * 4];
                pixel[3] = row[x * 4 + 3];
            }
        }
        context->Unmap(staging.Get(), 0);
        const CdFrame capture{sizeof(capture), w, h, w * 4, uint64_t(rgba.size()), rgba.data(), dpi};
        cdsdk::Canvas png;
        check(png.save((output / (dpi == 1 ? "gpu-actual-size.png" : "gpu-preview.png")).wstring(), capture),
              "save actual native GPU glow capture");
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT timing{};
        uint64_t first = 0, last = 0;
        const bool measured = context->GetData(disjoint.Get(), &timing, sizeof(timing), 0) == S_OK &&
                              !timing.Disjoint && context->GetData(begin.Get(), &first, sizeof(first), 0) == S_OK &&
                              context->GetData(end.Get(), &last, sizeof(last), 0) == S_OK && timing.Frequency > 0;
        report << dpi << ',' << ms << ',' << host.copies << ",120,1,"
               << (measured ? double(last - first) * 1000 / timing.Frequency / 120 : -1) << '\n';
    }
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        check(argc == 2, "pass fixed Testing/neon-orbit directory");
        const std::filesystem::path output(argv[1]);
        std::filesystem::create_directories(output);
        modelChecks();
        triangleFlights();
        lifecycle();
        previews(output);
        circularSeam(output);
        gpuChecks(output);
        std::cout << "PASS: spectrum differentiation, source loss, lifecycle, DPI margins, reflection, GPU glow and "
                     "zero CPU copies.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
