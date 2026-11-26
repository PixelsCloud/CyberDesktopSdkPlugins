#include <CyberCanvas/GpuInterop.h>
#include <Windows.h>
#include <d3d11.h>
#include <sdk/Canvas.h>
#include <sdk/services/Diagnostics.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "tools/Runtime.h"

namespace {
using Json = nlohmann::json;

struct ModuleDeleter {
    void operator()(std::remove_pointer_t<HMODULE>* module) const {
        if (module) {
            FreeLibrary(module);
        }
    }
};

using Module = std::unique_ptr<std::remove_pointer_t<HMODULE>, ModuleDeleter>;

void require(bool value, const std::string& message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

class Accelerated {
public:
    Accelerated() {
        rebuild();
    }

    void rebuild() {
        cybercanvas::ComPtr<ID3D11Device> device;
        cybercanvas::ComPtr<ID3D11DeviceContext> context;
        cybercanvas::require(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                               D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                                               device.GetAddressOf(), nullptr, context.GetAddressOf()));
        surface_.reset();
        staging_.Reset();
        device_ = std::move(device);
        context_ = std::move(context);
    }

    bool render(cdsdk::NativeInstance& instance, unsigned width, unsigned height, double dpi,
                std::vector<uint8_t>& pixels) {
        pixels.assign(size_t(width) * height * 4, 0);
        const CdFrame frame{sizeof(CdFrame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
        auto* view = draw(instance, frame);
        if (!view) {
            return false;
        }
        cybercanvas::ComPtr<ID3D11Resource> resource;
        view->GetResource(resource.GetAddressOf());
        cybercanvas::ComPtr<ID3D11Texture2D> texture;
        cybercanvas::require(resource.As(&texture));
        if (!staging_ || width != stagingWidth_ || height != stagingHeight_) {
            D3D11_TEXTURE2D_DESC description{};
            texture->GetDesc(&description);
            description.Usage = D3D11_USAGE_STAGING;
            description.BindFlags = description.MiscFlags = 0;
            description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            staging_.Reset();
            cybercanvas::require(device_->CreateTexture2D(&description, nullptr, staging_.GetAddressOf()));
            stagingWidth_ = width;
            stagingHeight_ = height;
        }
        context_->CopyResource(staging_.Get(), texture.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        cybercanvas::require(context_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped));
        for (unsigned y = 0; y < height; ++y) {
            const auto* source = static_cast<const uint8_t*>(mapped.pData) + size_t(y) * mapped.RowPitch;
            auto* target = pixels.data() + size_t(y) * width * 4;
            for (unsigned x = 0; x < width; ++x) {
                target[x * 4] = source[x * 4 + 2];
                target[x * 4 + 1] = source[x * 4 + 1];
                target[x * 4 + 2] = source[x * 4];
                target[x * 4 + 3] = source[x * 4 + 3];
            }
        }
        context_->Unmap(staging_.Get(), 0);
        return true;
    }

    Json benchmark(cdsdk::NativeInstance& instance, unsigned width, unsigned height, double dpi, unsigned count) {
        std::vector<uint8_t> pixels(size_t(width) * height * 4);
        const CdFrame frame{sizeof(CdFrame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
        cybercanvas::ComPtr<ID3D11Query> disjoint, first, last;
        D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        cybercanvas::require(device_->CreateQuery(&query, disjoint.GetAddressOf()));
        query.Query = D3D11_QUERY_TIMESTAMP;
        cybercanvas::require(device_->CreateQuery(&query, first.GetAddressOf()));
        cybercanvas::require(device_->CreateQuery(&query, last.GetAddressOf()));
        context_->Begin(disjoint.Get());
        context_->End(first.Get());
        const auto begin = std::chrono::steady_clock::now();
        for (unsigned i = 0; i < count; ++i) {
            require(draw(instance, frame) != nullptr, "Hardware GPU render failed during timing");
        }
        const double submission =
            std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin).count() / count;
        context_->End(last.Get());
        context_->End(disjoint.Get());
        context_->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT timing{};
        uint64_t start = 0, finish = 0;
        HRESULT ready = S_FALSE;
        for (unsigned attempt = 0; attempt < 2000 && ready == S_FALSE; ++attempt) {
            ready = context_->GetData(disjoint.Get(), &timing, sizeof(timing), 0);
            if (ready == S_FALSE) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        require(ready == S_OK && !timing.Disjoint && timing.Frequency, "Hardware GPU timing unavailable");
        cybercanvas::require(context_->GetData(first.Get(), &start, sizeof(start), 0));
        cybercanvas::require(context_->GetData(last.Get(), &finish, sizeof(finish), 0));
        return {{"gpuTimestampUsPerFrame", double(finish - start) * 1e6 / timing.Frequency / count},
                {"cpuSubmissionUsPerFrame", submission},
                {"frames", count}};
    }

private:
    ID3D11ShaderResourceView* draw(cdsdk::NativeInstance& instance, const CdFrame& frame) {
        if (!surface_.matches(device_.Get(), frame.width, frame.height)) {
            ++epoch_;
        }
        return surface_.render(
            device_.Get(), context_.Get(), frame.width, frame.height, frame.device_pixel_ratio,
            [&](ID2D1RenderTarget* target, bool batched) {
                struct Reset {
                    cdsdk::MockHost& host;
                    ~Reset() {
                        host.gpuSession.reset();
                        host.gpuFrame.reset();
                    }
                } reset{instance.host};
                instance.host.gpuFrame = frame;
                instance.host.gpuSession = CdRenderSession{
                    sizeof(CdRenderSession), 1, CD_OUTPUT_GPU, uint32_t(batched), epoch_, ++version_, epoch_, target};
                return instance.api.render(instance.api.instance, &frame) == CD_OK;
            });
    }

    cybercanvas::ComPtr<ID3D11Device> device_;
    cybercanvas::ComPtr<ID3D11DeviceContext> context_;
    cybercanvas::GpuSurface surface_;
    cybercanvas::ComPtr<ID3D11Texture2D> staging_;
    unsigned stagingWidth_ = 0, stagingHeight_ = 0;
    uint64_t epoch_ = 0, version_ = 0;
};

struct Fixture {
    cdsdk::NativeModule module;
    std::unique_ptr<Accelerated> accelerated;
    cdsdk::NativeInstance instance;
};

Json margins(const std::vector<uint8_t>& pixels, unsigned width, unsigned height, unsigned threshold) {
    unsigned left = width, top = height, right = 0, bottom = 0;
    uint64_t count = 0;
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            if (pixels[(size_t(y) * width + x) * 4 + 3] >= threshold) {
                left = std::min(left, x);
                top = std::min(top, y);
                right = std::max(right, x + 1);
                bottom = std::max(bottom, y + 1);
                ++count;
            }
        }
    }
    if (!count) {
        return nullptr;
    }
    return {{"left", left}, {"top", top}, {"right", width - right}, {"bottom", height - bottom}, {"pixels", count}};
}

std::array<uint64_t, CD_DIAGNOSTIC_METRIC_COUNT> statistics(cdsdk::NativeInstance& instance,
                                                            size_t* sources = nullptr) {
    std::vector<cdsdk::DiagnosticSample> samples;
    require(instance.host.diagnostics.read(&samples), "Cannot read frame diagnostics");
    if (sources) {
        *sources = samples.size();
    }
    std::array<uint64_t, CD_DIAGNOSTIC_METRIC_COUNT> total{};
    for (const auto& sample : samples) {
        for (size_t i = 0; i < total.size(); ++i) {
            total[i] += sample.stats.values[i];
        }
    }
    return total;
}

Json audit(const Json& entry, const std::filesystem::path& dist, const std::filesystem::path& output,
           std::vector<std::unique_ptr<Fixture>>& held) {
    const auto id = entry.at("id").get<std::string>();
    const auto directory = dist / "plugins" / id;
    cdsdk::pb::PluginDescriptor descriptor;
    cdsdk::Error error;
    require(cdsdk::loadDirectoryDescriptor(directory, &descriptor, &error), error.message);
    auto fixture = std::make_unique<Fixture>();
    auto& module = fixture->module;
    require(module.open(directory, descriptor, &error), error.message);
    auto& accelerated = fixture->accelerated;
    accelerated = entry.value("gpu", false) ? std::make_unique<Accelerated>() : nullptr;
    auto& instance = fixture->instance;
    instance.host.gpuOutputEnabled = bool(accelerated);
    instance.host.baseUnixMs = 1794225600000ull;
    if (!entry.value("animate", false)) {
        instance.host.fixedUnixMs = instance.host.baseUnixMs;
    }
    instance.host.locale = "zh-CN";
    instance.host.onLog = [](uint32_t level, std::string_view message) {
        if (level >= 2) {
            std::cerr << message << '\n';
        }
    };
    require(instance.create(module, directory, "margin-audit", &error), error.message);
    for (const auto& field : descriptor.settings_page().fields()) {
        if (!entry.value("animate", false) &&
            (field.id() == "reduced_motion" || field.id() == "animation" || field.id() == "animations") &&
            field.type() == cdsdk::pb::TOGGLE) {
            const CdSettingValue value{sizeof(value), CD_SETTING_TOGGLE, field.id().c_str(),
                                       field.id() == "reduced_motion" ? 1 : 0};
            require(instance.api.apply_settings(instance.api.instance, &value, 1) == CD_OK,
                    "Cannot freeze visual motion: " + field.id());
        }
    }
    Json captures = Json::array();
    double clock = .25;
    for (const unsigned cell : entry.value("cellWidths", std::vector<unsigned>{72, 80, 88})) {
        for (const double dpi : entry.value("dpis", std::vector<double>{1})) {
            const unsigned width = entry.at("columns").get<unsigned>() * cell;
            const unsigned height = entry.at("rows").get<unsigned>() * cell * 5 / 4;
            const auto pixelWidth = unsigned(std::ceil(width * dpi));
            const auto pixelHeight = unsigned(std::ceil(height * dpi));
            const double padding = descriptor.has_content_padding() ? descriptor.content_padding() : 12;
            const double hostInset = entry.value("hostInset", 0.);
            const double contentInset = hostInset + padding;
            CdLayout layout{};
            layout.struct_size = sizeof(layout);
            layout.logical_width = width;
            layout.logical_height = height;
            layout.device_pixel_ratio = dpi;
            std::vector<CdCell> cells;
            for (unsigned y = 0; y < entry.at("rows").get<unsigned>(); ++y) {
                for (unsigned x = 0; x < entry.at("columns").get<unsigned>(); ++x) {
                    cells.push_back({int32_t(x), int32_t(y)});
                }
            }
            layout.cell_count = uint32_t(cells.size());
            layout.cells = cells.data();
            layout.safe_content = {contentInset, contentInset, width - contentInset * 2, height - contentInset * 2};
            layout.text_color = {245, 239, 225, 255};
            layout.accent_color = {221, 175, 83, 255};
            instance.api.layout_changed(instance.api.instance, &layout);
            std::vector<uint8_t> pixels;
            bool settled = false;
            uint64_t failures = 0;
            Json motionMargins;
            const auto motionFrames = entry.value("motionFrames", 0u);
            const auto start = std::chrono::steady_clock::now();
            for (unsigned frame = 0; frame < 180; ++frame) {
                instance.host.tick(clock);
                clock += .016;
                require(accelerated ? accelerated->render(instance, pixelWidth, pixelHeight, dpi, pixels)
                                    : instance.render(pixelWidth, pixelHeight, dpi, &pixels, &error),
                        error.message);
                std::vector<cdsdk::DiagnosticSample> diagnostics;
                require(instance.host.diagnostics.read(&diagnostics), "Cannot read image readiness");
                uint64_t pending = 0;
                failures = 0;
                for (const auto& sample : diagnostics) {
                    pending += sample.stats.values[CD_DIAG_IMAGE_PENDING];
                    failures += sample.stats.values[CD_DIAG_IMAGE_FAILED];
                }
                if (frame >= 12 && !pending && !failures && margins(pixels, pixelWidth, pixelHeight, 128).is_object()) {
                    const auto current = margins(pixels, pixelWidth, pixelHeight, 32);
                    if (motionMargins.is_null()) {
                        motionMargins = current;
                    } else {
                        for (const auto* side : {"left", "top", "right", "bottom"}) {
                            motionMargins[side] =
                                std::min(motionMargins.at(side).get<unsigned>(), current.at(side).get<unsigned>());
                        }
                    }
                    if (frame >= 12 + motionFrames) {
                        settled = true;
                        break;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            require(settled, "Image layers did not settle; failed=" + std::to_string(failures));
            if (accelerated && entry.value("rebuildGpu", false)) {
                // Keep the plugin instance and its caches while recreating the host device.
                accelerated->rebuild();
                require(accelerated->render(instance, pixelWidth, pixelHeight, dpi, pixels) &&
                            margins(pixels, pixelWidth, pixelHeight, 128).is_object(),
                        "Plugin did not render after the GPU device was rebuilt");
            }
            Json capture{{"cellWidth", cell}, {"cellHeight", cell * 5 / 4}, {"width", width}, {"height", height}};
            capture["dpi"] = dpi;
            capture["backend"] = accelerated ? "hardware-gpu" : "cpu";
            capture["pixelWidth"] = pixelWidth;
            capture["pixelHeight"] = pixelHeight;
            capture["hostInset"] = hostInset;
            if (motionFrames) {
                capture["motionPixelMargins"] = motionMargins;
                capture["motionFrames"] = motionFrames;
            }
            for (unsigned threshold : {1u, 32u, 128u}) {
                auto extent = margins(pixels, pixelWidth, pixelHeight, threshold);
                for (const auto* side : {"left", "top", "right", "bottom"}) {
                    double value = extent.at(side).get<double>();
                    if (std::string_view(side) == "right") {
                        value -= pixelWidth - width * dpi;
                    } else if (std::string_view(side) == "bottom") {
                        value -= pixelHeight - height * dpi;
                    }
                    extent[side] = value / dpi;
                }
                capture["alpha" + std::to_string(threshold)] = extent;
            }
            capture["waitMs"] =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            const auto warmFrames = entry.value("warmFrames", 0u);
            if (warmFrames) {
                size_t sources = 0;
                const auto before = statistics(instance, &sources);
                capture["diagnosticSources"] = sources;
                std::vector<double> times;
                for (unsigned i = 0; i < warmFrames; ++i) {
                    const auto begun = std::chrono::steady_clock::now();
                    require(instance.render(pixelWidth, pixelHeight, dpi, &pixels, &error), error.message);
                    times.push_back(
                        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begun).count());
                }
                const auto after = statistics(instance);
                std::sort(times.begin(), times.end());
                capture["warmCpuRenderUs"] = {{"median", times[times.size() / 2]},
                                              {"p95", times[(times.size() - 1) * 95 / 100]},
                                              {"frames", warmFrames}};
                capture["warmUploads"] = after[CD_DIAG_UPLOADS] - before[CD_DIAG_UPLOADS];
                capture["warmSurfaceRebuilds"] = after[CD_DIAG_SURFACE_REBUILDS] - before[CD_DIAG_SURFACE_REBUILDS];
                capture["referencedImageBytes"] = after[CD_DIAG_SLOT_BYTES];
                capture["renderResourceBytes"] = after[CD_DIAG_RESOURCE_BYTES];
            }
            if (accelerated && entry.value("gpuFrames", 0u)) {
                size_t sources = 0;
                const auto before = statistics(instance, &sources);
                capture["diagnosticSources"] = sources;
                capture["hardwareTiming"] = accelerated->benchmark(instance, pixelWidth, pixelHeight, dpi,
                                                                   entry.at("gpuFrames").get<unsigned>());
                const auto after = statistics(instance);
                capture["warmUploads"] = after[CD_DIAG_UPLOADS] - before[CD_DIAG_UPLOADS];
                capture["warmSurfaceRebuilds"] = after[CD_DIAG_SURFACE_REBUILDS] - before[CD_DIAG_SURFACE_REBUILDS];
                capture["referencedImageBytes"] = after[CD_DIAG_SLOT_BYTES];
                capture["renderResourceBytes"] = after[CD_DIAG_RESOURCE_BYTES];
            }
            captures.push_back(capture);
            if ((cell == 80 && dpi == 1) || entry.value("saveAll", false)) {
                cdsdk::Canvas writer;
                const CdFrame frame{sizeof(frame), pixelWidth,    pixelHeight, pixelWidth * 4,
                                    pixels.size(), pixels.data(), dpi};
                const auto suffix = entry.value("saveAll", false) ? ".c" + std::to_string(cell) + ".d" +
                                                                        std::to_string(int(std::round(dpi * 100)))
                                                                  : std::string{};
                require(writer.save((output / "rendered" / (id + suffix + ".png")).wstring(), frame),
                        "Cannot save native capture");
            }
        }
    }
    if (entry.value("hold", false)) {
        held.push_back(std::move(fixture));
    }
    return {{"id", id}, {"status", "ok"}, {"captures", captures}, {"heldInstances", held.size()}};
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    require(argc == 4, "Usage: cd_plugin_margin_audit dist selection.json output-directory");
    std::cout << std::unitbuf;
    const std::filesystem::path dist(argv[1]), output(argv[3]);
    std::filesystem::create_directories(output / "rendered");
    std::vector<Module> runtimes;
    std::vector<std::unique_ptr<Fixture>> held;
    for (const auto* name :
         {L"cyber_mechanical_desk_runtime.dll", L"cyber_deep_whale_runtime.dll", L"cyber_mecha_runtime.dll",
          L"cyber_redline_runtime.dll", L"cyber_streetlink_runtime.dll"}) {
        if (std::filesystem::exists(dist / name)) {
            Module loaded(LoadLibraryExW((dist / name).c_str(), nullptr,
                                         LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS));
            require(bool(loaded), "Cannot preload published theme runtime");
            runtimes.push_back(std::move(loaded));
        }
    }
    std::ifstream selectionFile(argv[2]);
    const auto selection = Json::parse(selectionFile);
    std::ofstream records(output / "native-margins.jsonl");
    unsigned count = 0;
    for (const auto& entry : selection) {
        const auto id = entry.at("id").get<std::string>();
        std::cout << "START " << ++count << '/' << selection.size() << ' ' << id << '\n';
        Json result;
        try {
            result = audit(entry, dist, output, held);
        } catch (const std::exception& error) {
            result = {{"id", id}, {"status", "error"}, {"error", error.what()}};
            std::cout << "ERROR " << id << ' ' << error.what() << '\n';
        }
        records << result.dump() << '\n' << std::flush;
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
