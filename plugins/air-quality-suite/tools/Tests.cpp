#include <Windows.h>
#include <sdk/Appearance.h>
#include <sdk/Settings.h>
#include <sdk/services/DataServices.h>
#include <sdk/services/Icons.h>
#include <sdk/tools/PreviewIcons.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "plugins/air-quality-suite/AirQuality.h"

using namespace airplugin;
using Json = nlohmann::json;

namespace {
void require(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

struct RenderHost {
    cdsdk::PreviewIcons icons;
    uint64_t next = 1;
    int redraws = 0, rasters = 0;
    int airSubscriptions = 0, airRefreshes = 0;
    uint64_t airToken = 0;

    struct Timer {
        CdTimerCallback callback;
        void* user;
        uint32_t interval;
    };

    std::map<uint64_t, Timer> timers;

    bool noImagePolling() const {
        return timers.size() <= 1 && std::all_of(timers.begin(), timers.end(), [](const auto& item) {
                   return item.second.interval == 3000;
               });
    }

    static void CD_CALL redraw(void* pointer) {
        ++static_cast<RenderHost*>(pointer)->redraws;
    }

    static void CD_CALL unsubscribe(void* pointer, uint64_t token) {
        auto& host = *static_cast<RenderHost*>(pointer);
        if (token == host.airToken) {
            host.airToken = 0;
        }
        host.timers.erase(token);
    }

    static CdResult CD_CALL subscribe(void* pointer, uint32_t interval, CdTimerCallback callback, void* user,
                                      uint64_t* token) {
        auto& host = *static_cast<RenderHost*>(pointer);
        *token = host.next++;
        host.timers.emplace(*token, Timer{callback, user, interval});
        return CD_OK;
    }

    CdServiceHostApi api{};

    RenderHost() {
        api.input.media.base = {sizeof(api), CD_PLUGIN_ABI_VERSION, redraw,   nullptr, nullptr,
                                nullptr,     unsubscribe,           subscribe};
        api.query_service = [](void*, const char* name, uint32_t, void* output, uint32_t size) -> CdResult {
            if (std::string_view(name) == CD_SERVICE_AIR && size >= sizeof(CdAirServiceApi)) {
                *static_cast<CdAirServiceApi*>(output) = {
                    sizeof(CdAirServiceApi), CD_SERVICE_VERSION,
                    [](void* pointer, const CdLocationQuery*, CdAirCallback, void*, uint64_t* token) -> CdResult {
                        auto& host = *static_cast<RenderHost*>(pointer);
                        ++host.airSubscriptions;
                        if (host.airToken) {
                            return CD_ERROR_BUSY;
                        }
                        *token = host.airToken = host.next++;
                        return CD_OK;
                    },
                    [](void* pointer, uint64_t token) -> CdResult {
                        auto& host = *static_cast<RenderHost*>(pointer);
                        if (!token || host.airToken != token) {
                            return CD_ERROR_ARGUMENT;
                        }
                        ++host.airRefreshes;
                        return CD_OK;
                    }};
                return CD_OK;
            }
            if (std::string_view(name) != CD_SERVICE_ICONS || size < sizeof(CdIconsApi)) {
                return CD_ERROR_UNSUPPORTED;
            }
            *static_cast<CdIconsApi*>(output) = {
                sizeof(CdIconsApi), 1,
                [](void* pointer, const char* name, uint32_t color, const CdFrame* frame) -> CdResult {
                    auto& host = *static_cast<RenderHost*>(pointer);
                    ++host.rasters;
                    return host.icons.raster(name, color, frame);
                }};
            return CD_OK;
        };
    }
};

void checkSubscriptionLifecycle(const std::filesystem::path& root, const CdPluginApi* plugin = nullptr) {
    RenderHost host;
    const auto directory = root.u8string();
    CdCreateContext context{sizeof(CdCreateContext),
                            CD_PLUGIN_ABI_VERSION,
                            plugin ? plugin->id : "air.test",
                            "instance",
                            reinterpret_cast<const char*>(directory.c_str()),
                            &host.api.input.media.base,
                            &host};
    CdInstanceApi api{};
    const auto result =
        plugin ? plugin->create(&context, &api, sizeof(api)) : create({"air.test", 1, 2}, &context, &api, sizeof(api));
    require(result == CD_OK && api.destroy, "create with one air subscription");
    std::unique_ptr<void, decltype(api.destroy)> instance(api.instance, api.destroy);
    api.set_paused(instance.get(), 1);
    require(host.airToken == 0, "hiding unsubscribes from air updates");
    api.set_paused(instance.get(), 0);
    api.set_paused(instance.get(), 0);
    require(host.airSubscriptions == 2 && host.airToken, "one subscription on resume, including repeated show");
    CdInput event{};
    event.struct_size = sizeof(event);
    event.kind = CD_INPUT_DOUBLE_CLICK;
    api.input(instance.get(), &event);
    require(host.airRefreshes == 1 && host.airSubscriptions == 2, "refresh uses the resumed subscription");
    instance.reset();
    require(!host.airToken && host.timers.empty(), "destroy releases subscriptions and timers");
}

void checkPackagedLifecycle(const std::filesystem::path& root) {
    const auto path = std::filesystem::absolute(root / L"plugin.dll");
    const std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)> module(
        LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS),
        FreeLibrary);
    require(bool(module), "load packaged air plugin");
    const auto query = reinterpret_cast<CdPluginQuery>(GetProcAddress(module.get(), "cd_plugin_query"));
    CdPluginApi api{};
    require(query && query(CD_PLUGIN_ABI_VERSION, &api, sizeof(api)) == CD_OK && api.create,
            "query packaged air plugin");
    checkSubscriptionLifecycle(path.parent_path(), &api);
}

void checkIconScheduling(const std::filesystem::path& assets, Snapshot sample) {
    RenderHost host;
    {
        Renderer renderer(assets);
        CdCreateContext context{};
        context.struct_size = sizeof(context);
        context.abi_version = CD_PLUGIN_ABI_VERSION;
        context.host = &host.api.input.media.base;
        context.host_context = &host;
        renderer.bind(context);
        std::vector<uint8_t> pixels(154 * 99 * 4);
        CdFrame frame{sizeof(CdFrame), 154, 99, 154 * 4, pixels.size(), pixels.data(), 1};
        const Spec spec{"async-images", 1, 2};
        auto settings = defaults();
        require(renderer.renderReference(spec, settings, sample, false, frame, {}), "shared image resources settle");
        require(host.rasters == 0 && host.noImagePolling(), "air artwork settles without Lucide calls or idle polling");
        const auto retained = host.redraws, rastered = host.rasters;
        for (int index = 0; index < 5; ++index) {
            require(renderer.render(spec, settings, sample, false, frame, {}), "retained image frame");
        }
        require(host.redraws == retained && host.rasters == rastered && host.noImagePolling(),
                "unchanged icon reuses the cached DPI raster without polling or redraw");
        renderer.pause(true);
        sample.aqi = 350;
        require(renderer.render(spec, settings, sample, false, frame, {}), "paused image request retains content");
        require(host.redraws == retained && host.noImagePolling(), "hidden image updates cannot request a frame");
        renderer.pause(false);
        require(host.redraws == retained, "resume adds no needless image notification");
        require(renderer.renderReference(spec, settings, sample, false, frame, {}), "resumed resources settle");
        auto invalid = frame;
        invalid.capacity = 1;
        require(!renderer.render(spec, settings, sample, false, invalid, {}), "shared canvas rejects invalid output");
        const auto idle = host.timers;
        for (const auto& [id, timer] : idle) {
            timer.callback(timer.user, GetTickCount64() + 4000);
        }
        require(host.timers.empty(), "existing idle retirement stops after trimming its canvas cache");
    }
    require(host.timers.empty(), "renderer destruction releases image timer ownership");
}

void checkModernLayouts(const std::filesystem::path& assets, Snapshot sample) {
    RenderHost host;
    const CdCreateContext context{sizeof(CdCreateContext),    1,    "air-layout", "test", "",
                                  &host.api.input.media.base, &host};
    Renderer renderer(assets);
    renderer.bind(context);
    for (const Spec spec : std::array<Spec, 3>{{{"1x2", 1, 2}, {"1x4", 1, 4}, {"2x4", 2, 4}}}) {
        for (int scheme = 0; scheme < 3; ++scheme) {
            auto settings = defaults();
            const auto colors = scheme == 2 ? cdsdk::widgetFullColorPalette("com.cyberdesktop.airquality")
                                            : cdsdk::widgetThemePalette(scheme == 1);
            settings.define({{"background", CD_SETTING_COLOR, colors.surface},
                             {"foreground", CD_SETTING_COLOR, colors.foreground},
                             {"secondary", CD_SETTING_COLOR, colors.secondary},
                             {"accent", CD_SETTING_COLOR, colors.accent}});
            for (const double dpi : {1., 1.25, 1.5, 2.}) {
                const auto width = uint32_t(spec.columns * 80 * dpi), height = uint32_t(spec.rows * 100 * dpi);
                const auto bytes = size_t(width) * height * 4;
                std::vector<uint8_t> guarded(bytes + 64, 0xa5);
                CdFrame frame{sizeof(CdFrame), width, height, width * 4, bytes, guarded.data() + 32, dpi};
                const CdRect content{6, 6, width / dpi - 12, height / dpi - 12};
                for (const double aqi : {-1., 0., 65., 125., 175., 250., 350., 501.}) {
                    sample.aqi = aqi;
                    sample.valid = aqi >= 0;
                    sample.cached = aqi == 501;
                    sample.error = Error::CredentialsMissing;
                    sample.pollutants = {65, 25, 34, 7, 3, 0};
                    const CdSettingValue language{sizeof(CdSettingValue),     CD_SETTING_CHOICE, "language", 0, 0,
                                                  aqi == 125 ? "en" : "zh-CN"};
                    require(settings.apply(&language, 1) == CD_OK, "language applies");
                    require(renderer.render(spec, settings, sample, aqi < 0, frame, content), "modern state renders");
                    require(std::all_of(guarded.begin(), guarded.begin() + 32,
                                        [](uint8_t v) {
                                            return v == 0xa5;
                                        }) &&
                                std::all_of(guarded.end() - 32, guarded.end(),
                                            [](uint8_t v) {
                                                return v == 0xa5;
                                            }),
                            "frame guards retained");
                    const auto edge = uint32_t(std::ceil(6 * dpi));
                    const auto alpha = [&](uint32_t x, uint32_t y) {
                        return frame.rgba[size_t(y) * frame.stride + x * 4 + 3];
                    };
                    require(alpha(edge, height / 2) > 240 && alpha(width - edge - 1, height / 2) > 240 &&
                                alpha(width / 2, edge) > 240 && alpha(width / 2, height - edge - 1) > 240,
                            "card reaches the host's four 6px content edges without a second inset");
                    const auto margin = uint32_t(std::floor(6 * dpi));
                    for (uint32_t y = 0; y < height; ++y) {
                        for (uint32_t x = 0; x < width; ++x) {
                            const auto* pixel = frame.rgba + size_t(y) * frame.stride + x * 4;
                            require(pixel[0] <= pixel[3] && pixel[1] <= pixel[3] && pixel[2] <= pixel[3],
                                    "valid premultiplied frame");
                            if (x < margin || y < margin || x >= width - margin || y >= height - margin) {
                                require(pixel[3] < 96, "all four 6px outer margins contain only soft shadow");
                            }
                        }
                    }
                }
                if (spec.columns == 4) {
                    sample.valid = true;
                    sample.aqi = 65;
                    require(renderer.render(spec, settings, sample, false, frame, content), "zero pollutant renders");
                    const auto zero = guarded;
                    sample.pollutants[5] = -1;
                    require(renderer.render(spec, settings, sample, false, frame, content) && zero != guarded,
                            "valid zero and missing pollutant use different readings");
                }
            }
        }
    }
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc < 3) {
            return 2;
        }
        const std::filesystem::path root(argv[1]), output(argv[2]);
        std::filesystem::create_directories(output);

        Snapshot parsed;
        parsed.valid = true;
        parsed.city = "济南";
        parsed.station = "示例监测站";
        parsed.time = "2026-10-13 11:00:00";
        parsed.aqi = 42;
        parsed.dominant = "pm25";
        parsed.pollutants = {37, 23, 16, 9, 4, 3};
        parsed.sources = {{"Environmental Protection Department (山东省环境保护厅)", "https://example.org/epa"},
                          {"World Air Quality Index Project", "https://waqi.info/"}};
        parsed.forecast = {{"2026-10-13", 37, 30, 44}, {"2026-10-14", 52, 44, 60}, {"2026-10-15", 61, 52, 75}};

        require(queryFrom(defaults()).mode == "auto", "default location is automatic");
        require(validStation("123") && validStation("1234567890123456"), "station identifiers accepted");
        for (const std::string invalid : {"", "@123", "123/", "1 2", "12345678901234567"}) {
            require(!validStation(invalid), "malformed station identifiers rejected before subscription");
        }

        for (int i = 0; i < 6; ++i) {
            const double value = std::array<double, 6>{50, 100, 150, 200, 300, 500}[size_t(i)];
            require(
                level(value) == i && std::filesystem::exists(root / L"assets/icons" / (wide(levelIcon(i)) + L".png")),
                "US AQI boundary and icon");
        }

        Json report;
        Json renders = Json::array();
        checkSubscriptionLifecycle(root);
        for (int index = 3; index < argc; ++index) {
            checkPackagedLifecycle(argv[index]);
            report["packagedLifecycle"].push_back(std::filesystem::path(argv[index]).filename().string());
        }
        for (const auto* name : {"leaf", "wind", "pm25", "pm10", "o3", "no2", "so2", "co"}) {
            require(std::filesystem::exists(root / "assets/icons" / (std::string("air-") + name + ".png")),
                    "missing air artwork");
        }
        checkIconScheduling(root / L"assets", parsed);
        checkModernLayouts(root / L"assets", parsed);
        Renderer renderer(root / L"assets");
        for (const Spec spec : std::array<Spec, 3>{{{"1x2", 1, 2}, {"1x4", 1, 4}, {"2x4", 2, 4}}})
            for (int cellHeight : {72, 99, 144}) {
                const uint32_t w = uint32_t(spec.columns * 77), h = uint32_t(spec.rows * cellHeight);
                std::vector<uint8_t> pixels(size_t(w) * h * 4);
                CdFrame frame{sizeof(CdFrame), w, h, w * 4, pixels.size(), pixels.data(), 1};
                auto settings = defaults();
                require(renderer.renderReference(spec, settings, parsed, false, frame, {}), "frame rendered");
                bool visible = false;
                for (size_t i = 3; i < pixels.size(); i += 4) {
                    visible |= pixels[i] > 0;
                    require(pixels[i - 3] <= pixels[i] && pixels[i - 2] <= pixels[i] && pixels[i - 1] <= pixels[i],
                            "premultiplied RGBA");
                }
                require(visible && renderer.savePng(
                                       output / (wide(spec.id) + L"-" + std::to_wstring(cellHeight) + L".png"), frame),
                        "nonempty frame exported");
                renders.push_back({{"size", spec.id}, {"width", w}, {"height", h}});
            }
        report["renders"] = renders;
        report["passed"] = true;
        std::ofstream(output / "air-tests.json") << report.dump(2);
        std::cout << "Display model, air artwork cache and layout tests: PASS\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    } catch (Error error) {
        std::cerr << "Display error " << int(error) << '\n';
        return 1;
    }
}
