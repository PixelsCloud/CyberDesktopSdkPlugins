#include <CyberCanvas/GpuInterop.h>
#include <CyberCanvas/Native.h>
#include <d3d11.h>
#include <sdk/Appearance.h>
#include <sdk/services/DataServices.h>
#include <sdk/services/Environment.h>
#include <sdk/services/RenderOutput.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "plugins/luminous-fibers/Instance.h"
#include "plugins/luminous-fibers/Model.h"
#include "plugins/luminous-fibers/Renderer.h"

namespace {
using namespace luminousfibers;
constexpr const char* kId = "com.cyberdesktop.music.luminous-fibers.4x2";

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void bounded(const Frame& frame) {
    std::array<unsigned, kBands> identities{};
    float previousDepth = 0;
    for (const auto& fiber : frame.fibers) {
        check(fiber.band < kBands, "stable band is valid");
        ++identities[fiber.band];
        check(fiber.depth >= previousDepth, "far-to-near submission preserves depth layering");
        previousDepth = fiber.depth;
        check(std::isfinite(fiber.tip.x) && std::isfinite(fiber.tip.y) && fiber.tip.x >= 14 && fiber.tip.x <= 626 &&
                  fiber.tip.y >= 16 && fiber.tip.y <= 386 && fiber.visibility >= 0 && fiber.visibility <= 1,
              "the growing tip and its visibility remain bounded");
        for (const auto& p : fiber.curve) {
            check(std::isfinite(p.x) && std::isfinite(p.y) && p.x >= 14 && p.x <= 626 && p.y >= 16 && p.y <= 386,
                  "the cubic convex hull reserves the complete line and tip halo envelope");
        }
    }
    check(std::all_of(identities.begin(), identities.end(),
                      [](unsigned count) {
                          return count == 4;
                      }),
          "exactly four permanent strands belong to every one of 63 bands");
}

void signals(const std::filesystem::path& output) {
    for (size_t band = 0; band < kBands; ++band) {
        Model model;
        const auto quiet = model.frame();
        std::array<float, kBands> input{};
        input[band] = .85f;
        model.feed(input);
        check(model.active(), "fresh single-band FFT wakes an idle model");
        model.advance(1. / 30, false);
        const auto& frame = model.frame();
        bounded(frame);
        unsigned moving = 0;
        for (size_t i = 0; i < kFibers; ++i) {
            const auto& a = quiet.fibers[i];
            const auto& b = frame.fibers[i];
            const bool changed = b.tip.y < a.tip.y;
            if (b.band == band) {
                check(b.energy > .5 && b.light > .4 && changed,
                      "the selected band grows upward and lights its four strands");
                ++moving;
            } else {
                check(!changed && b.energy == 0 && b.light == 0,
                      "an isolated band cannot directly excite unrelated strands");
            }
        }
        check(moving == 4, "first through last frequency each has an independent visible response");
    }
    Model latched;
    std::array<float, kBands> input{};
    input[24] = 1;
    latched.feed(input);
    input.fill(0);
    latched.feed(input);
    latched.advance(1. / 30, false);
    check(std::any_of(latched.frame().fibers.begin(), latched.frame().fibers.end(),
                      [](const Fiber& fiber) {
                          return fiber.band == 24 && fiber.light > .5;
                      }),
          "a short FFT transient cannot be erased by a zero callback before the visual tick");
    Frame reference;
    for (const int fps : {30, 60, 144}) {
        Model model;
        input.fill(.65f);
        model.feed(input);
        for (int tick = 0; tick < fps; ++tick) {
            model.advance(1. / fps, false);
        }
        if (!reference.revision) {
            reference = model.frame();
        }
        for (size_t i = 0; i < kFibers; ++i) {
            const auto a = reference.fibers[i].tip, b = model.frame().fibers[i].tip;
            check(std::hypot(a.x - b.x, a.y - b.y) < .0001, "growth distance is independent of presentation FPS");
        }
    }
    // Follow repeated full lifetimes, including a falling envelope. Growth
    // must never reverse; top-to-root recycling must happen while invisible.
    Model growing;
    auto before = growing.frame();
    unsigned recycled = 0;
    std::array<double, kFibers> distances{};
    for (int tick = 0; tick < 1800; ++tick) {
        input.fill(tick % 90 < 45 ? .85f : .12f);
        growing.feed(input);
        growing.advance(1. / 30, false);
        const auto& after = growing.frame();
        bounded(after);
        for (size_t i = 0; i < kFibers; ++i) {
            const auto& a = before.fibers[i];
            const auto& b = after.fibers[i];
            check(b.generation >= a.generation, "growth generations never reverse");
            if (a.generation == b.generation) {
                check(b.growth >= a.growth && b.tip.y <= a.tip.y + 1e-8,
                      "tips only grow upward, including during falling volume");
            } else {
                check(a.visibility == 0 && b.visibility < .15f, "a strand disappears before recycling at its root");
                ++recycled;
            }
            const double distance = double(b.generation - a.generation) * 1.12 + b.growth - a.growth;
            distances[i] += distance;
        }
        before = after;
    }
    check(recycled > kFibers, "sustained music continues growing over repeated lifetimes");
    for (size_t band = 0; band < kBands; ++band) {
        double slowest = 1e9, fastest = 0;
        for (size_t i = 0; i < kFibers; ++i) {
            if (growing.frame().fibers[i].band == band) {
                slowest = std::min(slowest, distances[i]);
                fastest = std::max(fastest, distances[i]);
            }
        }
        check(fastest > slowest * 1.1, "even strands sharing a frequency retain different growth speeds");
    }
    Model rhythmic;
    input.fill(.18f);
    rhythmic.feed(input);
    for (int tick = 0; tick < 60; ++tick) {
        rhythmic.advance(1. / 30, false);
    }
    const auto distance = [](const Frame& a, const Frame& b) {
        double total = 0;
        for (size_t i = 0; i < kFibers; ++i) {
            total += double(b.fibers[i].generation - a.fibers[i].generation) * 1.12 + b.fibers[i].growth -
                     a.fibers[i].growth;
        }
        return total;
    };
    const auto held = rhythmic.frame();
    rhythmic.advance(.1, false);
    const auto onset = rhythmic.frame();
    const double steadyDistance = distance(held, onset);
    input.fill(.85f);
    rhythmic.feed(input);
    rhythmic.advance(.1, false);
    check(distance(onset, rhythmic.frame()) > steadyDistance * 6,
          "spectral onsets create visibly faster growth than a sustained tone");
    Model repeated;
    for (size_t i = 0; i < kFibers; ++i) {
        check(repeated.frame().fibers[i].band == growing.frame().fibers[i].band,
              "random frequency assignments remain stable across frames and reloads");
    }
    Model model;
    uint64_t ns = 0;
    for (int tick = 0; tick < 240; ++tick) {
        for (size_t i = 0; i < kBands; ++i) {
            input[i] = float(.2 + .7 * std::pow(.5 + .5 * std::sin(tick * .17 + i * .91), 2));
        }
        model.feed(input);
        const auto start = std::chrono::steady_clock::now();
        model.advance(1. / 30, false);
        ns += uint64_t(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
        bounded(model.frame());
    }
    int quiet = 0;
    while (model.active() && quiet < 600) {
        model.advance(1. / 30, true);
        ++quiet;
    }
    check(!model.active(), "stale/silent input naturally settles instead of leaving an endless timer");
    const auto stopped = model.frame();
    const auto revision = stopped.revision;
    check(!model.advance(1. / 30, true) && model.frame().revision == revision,
          "a resting model neither advances nor invalidates");
    for (size_t i = 0; i < kFibers; ++i) {
        check(model.frame().fibers[i].tip.y == stopped.fibers[i].tip.y,
              "silent fibers retain their grown length rather than shrinking");
    }
    input.fill(0);
    input.back() = 1;
    model.feed(input);
    model.advance(1. / 30, false);
    check(model.active(), "the final frequency can wake motion after silence");
    input[0] = std::numeric_limits<float>::quiet_NaN();
    input[1] = std::numeric_limits<float>::infinity();
    model.feed(input);
    model.advance(.1, false, 5, 60);
    bounded(model.frame());
    std::ofstream out(output / "model.csv");
    out << "fibers,bands,fixed_hz,cpu_model_mean_ms,silence_seconds\n"
        << kFibers << ',' << kBands << ",120," << double(ns) / 240 / 1e6 << ',' << quiet / 30. << '\n';
}

void animate(Model& model, int tick) {
    std::array<float, kBands> input{};
    for (size_t i = 0; i < kBands; ++i) {
        input[i] = float(.10 + .70 * std::pow(.5 + .5 * std::sin(tick * .18 + i * .71), 2));
    }
    model.feed(input);
    model.advance(1. / 30, false);
}

void rendering(const std::filesystem::path& output) {
    Model model;
    for (int tick = 0; tick < 90; ++tick) {
        animate(model, tick);
    }
    Renderer renderer;
    for (const char* theme : {"dark", "light", "color"}) {
        renderer.configure(palette(theme));
        std::vector<uint8_t> pixels(320 * 200 * 4);
        const CdFrame frame{sizeof(frame), 320, 200, 320 * 4, pixels.size(), pixels.data(), 1};
        check(renderer.render(model.frame(), frame), "native theme rendering");
        check(renderer.save((output / (std::string("preview-") + theme + ".png")).wstring(), frame),
              "save actual native theme preview");
    }
    auto style = palette("dark");
    style.background = false;
    renderer.configure(style, 1.5);
    std::array<float, kBands> maximum{};
    maximum.fill(1);
    model.feed(maximum);
    model.advance(.1, false, 5, 60);
    bounded(model.frame());
    for (const auto dpi : {1., 1.5, 2.}) {
        const uint32_t w = uint32_t(320 * dpi), h = uint32_t(200 * dpi);
        std::vector<uint8_t> pixels(size_t(w) * h * 4);
        const CdFrame frame{sizeof(frame), w, h, w * 4, pixels.size(), pixels.data(), dpi};
        check(renderer.render(model.frame(), frame), "native resize and actual DPI");
        for (uint32_t y = 0; y < h; ++y) {
            for (uint32_t x = 0; x < w; ++x) {
                if (x < uint32_t(6 * dpi) || x >= w - uint32_t(6 * dpi) || y < uint32_t(6 * dpi) ||
                    y >= h - uint32_t(6 * dpi)) {
                    check(pixels[(size_t(y) * w + x) * 4 + 3] == 0,
                          "all actual pixels, including glow, preserve six logical pixels on every edge");
                }
            }
        }
    }
}

struct Host {
    struct Audio {
        CdAudioCallback callback;
        void* user;
    };

    struct Timer {
        CdTimerCallback callback;
        void* user;
    };

    CdServiceHostApi api{};
    std::map<uint64_t, Audio> audio;
    std::map<uint64_t, Timer> timers;
    std::set<uint64_t> status;
    uint64_t token = 0, now = 1000, redraws = 0;
    Host();
    static CdResult CD_CALL query(void*, const char*, uint32_t, void*, uint32_t);
    void step(float volume, int band = -1, bool deliver = true);
};

Host::Host() {
    api.input.media.base = {
        sizeof(api),
        1,
        [](void* context) {
            ++static_cast<Host*>(context)->redraws;
        },
        nullptr,
        nullptr,
        nullptr,
        [](void* context, uint64_t token) {
            auto& host = *static_cast<Host*>(context);
            host.audio.erase(token);
            host.timers.erase(token);
            host.status.erase(token);
        },
        [](void* context, uint32_t interval, CdTimerCallback callback, void* user, uint64_t* token) -> CdResult {
            if (interval != 33) {
                return CD_ERROR_ARGUMENT;
            }
            auto& host = *static_cast<Host*>(context);
            *token = ++host.token;
            host.timers.emplace(*token, Timer{callback, user});
            return CD_OK;
        }};
    api.query_service = query;
}

CdResult CD_CALL Host::query(void*, const char* id, uint32_t version, void* value, uint32_t size) {
    if (version != 1) {
        return CD_ERROR_VERSION;
    }
    if (!std::strcmp(id, CD_SERVICE_ENVIRONMENT) && size >= sizeof(CdEnvironmentApi)) {
        *static_cast<CdEnvironmentApi*>(value) = {sizeof(CdEnvironmentApi), 1,
                                                  [](void* pointer, CdEnvironmentSnapshot* snapshot) -> CdResult {
                                                      snapshot->version = 1;
                                                      snapshot->monotonic_ms = static_cast<Host*>(pointer)->now;
                                                      snapshot->unix_ms = 1794542400000;
                                                      snapshot->theme = CD_ENV_THEME_LIGHT;
                                                      return CD_OK;
                                                  }};
        return CD_OK;
    }
    if (!std::strcmp(id, CD_SERVICE_FFT) && size >= sizeof(CdAudioServiceApi)) {
        *static_cast<CdAudioServiceApi*>(value) = {
            sizeof(CdAudioServiceApi), 1,
            [](void* pointer, const CdAudioOptions* options, CdAudioCallback callback, void* user,
               uint64_t* token) -> CdResult {
                if (options->fft_bands != 63 || options->max_fps != 30) {
                    return CD_ERROR_ARGUMENT;
                }
                auto& host = *static_cast<Host*>(pointer);
                *token = ++host.token;
                host.audio.emplace(*token, Audio{callback, user});
                return CD_OK;
            },
            [](void* pointer, const CdAudioOptions*, CdAudioStatusCallback, void*, uint64_t* token) -> CdResult {
                auto& host = *static_cast<Host*>(pointer);
                *token = ++host.token;
                host.status.insert(*token);
                return CD_OK;
            }};
        return CD_OK;
    }
    return CD_ERROR_UNSUPPORTED;
}

void Host::step(float volume, int band, bool deliver) {
    now += 33;
    std::array<float, 63> bands;
    bands.fill(volume);
    if (band >= 0) {
        bands.fill(0);
        bands[size_t(band)] = volume;
    }
    const auto watches = audio;
    for (const auto& [id, subscription] : watches) {
        if (!deliver) {
            continue;
        }
        if (audio.contains(id)) {
            // NativeInstance::AudioSink::onFft supplies no PCM sample rate.
            subscription.callback(subscription.user, bands.data(), uint32_t(bands.size()), 0, 0);
        }
    }
    const auto clock = timers;
    for (const auto& [id, subscription] : clock) {
        if (timers.contains(id)) {
            subscription.callback(subscription.user, now);
        }
    }
}

void lifecycle() {
    Host host;
    {
        const CdCreateContext context{sizeof(context), 1, kId, "test", "", &host.api.input.media.base, &host};
        Instance instance(context);
        std::vector<uint8_t> pixels(320 * 200 * 4), quiet;
        const CdFrame frame{sizeof(frame), 320, 200, 320 * 4, pixels.size(), pixels.data(), 1};
        check(host.audio.size() == 1 && host.status.size() == 1 && host.timers.empty(),
              "idle instance has no animation timer");
        check(instance.render(frame) == CD_OK, "render idle frame");
        quiet = pixels;
        for (int tick = 0; tick < 10; ++tick) {
            host.step(.8f, 0);
            check(instance.render(frame) == CD_OK, "native FFT sampleRate=0 renders");
        }
        check(pixels != quiet, "actual host FFT callbacks visibly change fibers");
        for (int tick = 0; tick < 180; ++tick) {
            host.step(0, -1, false);
            instance.render(frame);
        }
        check(host.timers.empty(), "stale callbacks settle and stop the update loop");
        const auto redraws = host.redraws;
        for (int tick = 0; tick < 20; ++tick) {
            host.step(0);
        }
        check(host.redraws == redraws && host.timers.empty(), "silent FFT does not create timers or redraws");
        host.step(.8f, 62);
        check(!host.timers.empty(), "last frequency wakes the real update loop");
        instance.setPaused(true);
        check(host.audio.empty() && host.status.empty() && host.timers.empty(),
              "hidden instance cancels subscriptions and timer");
        host.now += 10000;
        instance.setPaused(false);
        host.step(.7f, 31);
        instance.render(frame);
        check(host.audio.size() == 1 && !host.timers.empty(), "resume reattaches without integrating hidden time");
        const CdSettingValue reduced{sizeof(reduced), CD_SETTING_TOGGLE, "reduced_motion", 1};
        check(instance.applySettings(&reduced, 1) == CD_OK && host.audio.empty() && host.timers.empty(),
              "reduced motion suspends audio and update work");
        const CdSettingValue theme{sizeof(theme), CD_SETTING_CHOICE, "theme", 0, 0, "light"};
        check(instance.applySettings(&theme, 1) == CD_OK &&
                  uint32_t(instance.settings.at("background").integer) == palette("light").surface,
              "theme changes choose actual matching colors");
        const CdSettingValue custom{sizeof(custom), CD_SETTING_COLOR, "accent", 0xFF7799FF};
        check(instance.applySettings(&custom, 1) == CD_OK &&
                  uint32_t(instance.settings.at("accent").integer) == 0xFF7799FF,
              "custom fiber color is retained");
    }
    check(host.audio.empty() && host.status.empty() && host.timers.empty(), "destruction removes all owner callbacks");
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

void captureFrame(const std::filesystem::path& path, ID3D11Device& device, ID3D11DeviceContext& context,
                  ID3D11ShaderResourceView& view) {
    cybercanvas::ComPtr<ID3D11Resource> resource;
    view.GetResource(&resource);
    cybercanvas::ComPtr<ID3D11Texture2D> source, staging;
    check(SUCCEEDED(resource.As(&source)), "read fiber texture");
    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.BindFlags = desc.MiscFlags = 0;
    desc.Usage = D3D11_USAGE_STAGING;
    check(SUCCEEDED(device.CreateTexture2D(&desc, nullptr, &staging)), "allocate staging");
    context.CopyResource(staging.Get(), source.Get());
    std::ofstream stream(path, std::ios::binary);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check(SUCCEEDED(context.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)), "map staged pixels");
    for (unsigned y = 0; y < desc.Height; ++y) {
        stream.write(static_cast<const char*>(mapped.pData) + y * mapped.RowPitch, 4 * desc.Width);
    }
    context.Unmap(staging.Get(), 0);
    check(stream.good(), "write staged pixels");
}

void gpuRendering(const std::filesystem::path& output) {
    cybercanvas::ComPtr<ID3D11Device> device;
    cybercanvas::ComPtr<ID3D11DeviceContext> context;
    cybercanvas::require(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                           nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
    GpuHost host;
    Renderer renderer;
    Model model;
    const CdCreateContext create{sizeof(create), 1, kId, "gpu-test", "", &host.api.input.media.base, &host};
    renderer.bind(create);
    cybercanvas::GpuSurface surface;
    std::ofstream report(output / "gpu.csv");
    report << "dpr,cpu_submission_mean_ms,cpu_pixel_copy_bytes,sprite_batches,sprite_instances\n";
    for (const double dpi : {1., 1.5, 2.}) {
        const uint32_t w = uint32_t(320 * dpi), h = uint32_t(200 * dpi);
        const CdFrame frame{sizeof(frame), w, h, w * 4, 0, nullptr, dpi};
        const auto draw = [&](ID2D1RenderTarget* target, bool scope) {
            host.target = target;
            host.scope = scope;
            const bool ok = renderer.render(model.frame(), frame);
            host.target.Reset();
            return ok;
        };
        check(surface.render(device.Get(), context.Get(), w, h, dpi, draw) != nullptr,
              "GPU-only initialization and DPI sizing");
        host.copies = host.batches = host.instances = 0;
        const auto start = std::chrono::steady_clock::now();
        for (int tick = 0; tick < 60; ++tick) {
            animate(model, tick);
            check(surface.render(device.Get(), context.Get(), w, h, dpi, draw) != nullptr,
                  "animated GPU-only fiber frame");
        }
        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 60;
        check(host.copies == 0, "no CPU main-frame texture upload");
        check(host.batches == 60, "all luminous tips form exactly one sprite batch per frame");
        check(host.instances == 60 * kFibers, "bounded cached curves and tip sprite budget");
        captureFrame(output / (std::to_string(int(dpi * 100)) + ".bgra"), *device.Get(), *context.Get(),
                     *surface.view());
        report << dpi << ',' << ms << ',' << host.copies << ',' << host.batches << ',' << host.instances << '\n';
    }
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc != 2) {
            return 1;
        }
        const std::filesystem::path output(argv[1]);
        std::filesystem::create_directories(output);
        signals(output);
        rendering(output);
        lifecycle();
        gpuRendering(output);
        std::cout << "PASS: 252 fixed-band fibers, transient latch, upward growth/recycling, frequency speeds, "
                     "silence/wake, lifecycle, themes, "
                     "native margins and one-batch GPU path.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
