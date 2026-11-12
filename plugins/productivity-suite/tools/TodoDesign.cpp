#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/services/Dialogs.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tools/Runtime.h"

namespace {
using nlohmann::json;

void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

struct Dialogs {
    CdDialogCallback callback = nullptr;
    void* user = nullptr;
    uint64_t active = 0, next = 0;
    uint32_t kind = 0;
    std::string text;
    decltype(CdServiceHostApi::query_service) fallback = nullptr;

    void finish(bool accepted, const std::string& value = {}) {
        const auto deliver = callback;
        auto* target = user;
        const auto id = active;
        callback = nullptr;
        user = nullptr;
        active = 0;
        if (deliver) {
            deliver(target, id, accepted, value.c_str(), uint32_t(value.size()));
        }
    }
};

std::map<void*, std::weak_ptr<Dialogs>> dialogs;

CdResult CD_CALL open(void* context, const CdDialogRequest* request, CdDialogCallback callback, void* user,
                      uint64_t* id) {
    auto state = dialogs.at(context).lock();
    if (!state || state->active) {
        return CD_ERROR_BUSY;
    }
    state->kind = request->kind;
    state->text = request->text ? request->text : "";
    state->callback = callback;
    state->user = user;
    *id = state->active = ++state->next;
    return CD_OK;
}

CdResult CD_CALL cancel(void* context, uint64_t id) {
    auto state = dialogs.at(context).lock();
    if (!state || id != state->active) {
        return CD_ERROR_ARGUMENT;
    }
    state->callback = nullptr;
    state->user = nullptr;
    state->active = 0;
    return CD_OK;
}

CdResult CD_CALL query(void* context, const char* name, uint32_t version, void* output, uint32_t size) {
    auto state = dialogs.at(context).lock();
    if (!state) {
        return CD_ERROR_UNSUPPORTED;
    }
    if (std::strcmp(name, CD_SERVICE_DIALOGS)) {
        return state->fallback(context, name, version, output, size);
    }
    if (version != 1 || size < sizeof(CdDialogsApi)) {
        return CD_ERROR_ARGUMENT;
    }
    *static_cast<CdDialogsApi*>(output) = {sizeof(CdDialogsApi), 1, open, cancel};
    return CD_OK;
}

class Fixture {
public:
    cdsdk::NativeInstance instance;
    std::shared_ptr<Dialogs> modal = std::make_shared<Dialogs>();
    std::vector<uint8_t> pixels;
    cdsdk::Error error;
    uint32_t width = 640, height = 400;
    double dpi = 2;

    Fixture(const cdsdk::NativeModule& module, const std::filesystem::path& root) {
        instance.host.backgroundServicesEnabled = false;
        modal->fallback = instance.host.extended.query_service;
        dialogs[&instance.host] = modal;
        instance.host.extended.query_service = query;
        check(instance.create(module, root, "todo-validation", &error), "Todo instance creation");
    }

    ~Fixture() {
        if (instance.api.instance) {
            instance.api.destroy(instance.api.instance);
            instance.api.instance = nullptr;
        }
        dialogs.erase(&instance.host);
    }

    void setting(const CdSettingValue& value) {
        check(instance.api.apply_settings(instance.api.instance, &value, 1) == CD_OK, "Todo setting accepted");
    }

    void tasks(const std::string& source) {
        setting({sizeof(CdSettingValue), CD_SETTING_TEXT, "tasks", 0, 0, source.c_str()});
    }

    void palette(int theme) {
        const auto colors = theme == 2 ? cdsdk::widgetFullColorPalette("com.cyberdesktop.todo.2x4")
                                       : cdsdk::widgetThemePalette(theme == 1);
        for (const auto& [key, color] : std::vector<std::pair<const char*, uint32_t>>{{"background", colors.surface},
                                                                                      {"foreground", colors.foreground},
                                                                                      {"secondary", colors.secondary},
                                                                                      {"accent", colors.accent}}) {
            setting({sizeof(CdSettingValue), CD_SETTING_COLOR, key, color});
        }
    }

    void layout(int cell = 80, bool square = false, double scale = 2) {
        dpi = scale;
        const double w = cell * 4, h = (square ? cell : cell * 1.25) * 2;
        width = uint32_t(std::ceil(w * dpi));
        height = uint32_t(std::ceil(h * dpi));
        CdLayout layout{};
        layout.struct_size = sizeof(layout);
        layout.logical_width = w;
        layout.logical_height = h;
        layout.device_pixel_ratio = dpi;
        layout.safe_content = {6, 6, w - 12, h - 12};
        instance.api.layout_changed(instance.api.instance, &layout);
    }

    void render() {
        check(instance.render(width, height, dpi, &pixels, &error), "Todo native frame");
    }

    void input(uint32_t kind, double x, double y, double wheel = 0) {
        instance.input({sizeof(CdInput), kind, kind == CD_INPUT_RELEASE ? 0u : CD_BUTTON_LEFT, 0, x, y, wheel});
    }

    void click(double x, double y) {
        input(CD_INPUT_PRESS, x, y);
        input(CD_INPUT_RELEASE, x, y);
    }

    json state() {
        return json::parse(instance.state(&error));
    }

    void save(const std::filesystem::path& path) {
        cdsdk::Canvas exporter;
        CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
        check(exporter.save(path.wstring(), frame), "Todo preview saved");
    }
};

void interaction(const cdsdk::NativeModule& module, const std::filesystem::path& root) {
    Fixture f(module, root);
    f.layout();
    f.tasks("A\nA\nB\nC\nD\nE\nF\nG");
    f.render();
    f.click(28, 74);
    check(f.state()["tasks"][0]["done"] == true, "Checkbox toggles completion");
    f.click(28, 74);
    check(f.state()["tasks"][0]["done"] == false, "Completed task can be restored to incomplete");
    f.click(28, 74);
    f.render();
    f.click(278, 114);
    check(f.modal->kind == CD_DIALOG_CONFIRM && f.modal->text == "A" && f.state()["tasks"].size() == 8,
          "Per-item deletion waits for confirmation");
    f.modal->finish(false);
    check(f.state()["tasks"].size() == 8, "Cancel preserves tasks");
    f.render();
    f.click(278, 114);
    f.modal->finish(true);
    check(f.state()["tasks"].size() == 7 && f.state()["tasks"][0]["done"] == true,
          "Deleting a duplicate preserves the other instance and its completion");
    f.render();
    f.click(273, 30);
    check(f.modal->kind == CD_DIALOG_TEXT, "Header opens native text-entry dialog");
    f.modal->finish(true, "Added task");
    check(f.state()["tasks"].back()["text"] == "Added task" && !f.state()["tasks"].back()["done"].get<bool>(),
          "Adding appends an incomplete task");
    f.render();
    f.click(273, 30);
    f.modal->finish(true, "   ");
    check(f.state()["tasks"].size() == 8, "Empty task rejected");
    const auto saved = f.instance.state(&f.error);
    Fixture restored(module, root);
    check(restored.instance.api.restore_state(restored.instance.api.instance,
                                              reinterpret_cast<const uint8_t*>(saved.data()), saved.size()) == CD_OK &&
              restored.state()["tasks"] == f.state()["tasks"],
          "Restart retains additions, deletions and duplicate completion without restoring stale settings");
    f.layout();
    f.render();
    for (int i = 0; i < 30; ++i) {
        f.input(CD_INPUT_WHEEL, 150, 90, -120);
    }
    check(std::abs(f.state()["offset"].get<double>() - 5) < .01, "Wheel clamps at the final page rather than wrapping");
    f.render();
    f.input(CD_INPUT_PRESS, 307, 80);
    check(f.instance.host.captured, "Scrollbar reserves the pointer gesture instead of moving its desktop tile");
    f.input(CD_INPUT_MOVE, 307, 65);
    check(f.instance.host.captured, "Rendering and input synchronization retain the scrollbar capture");
    f.input(CD_INPUT_RELEASE, 307, 65);
    check(!f.instance.host.captured, "Scrollbar releases pointer capture on mouse release");
    check(f.state()["offset"].get<double>() < 5, "Dragging scrollbar changes list position");
    const auto visible = size_t(std::floor(f.state()["offset"].get<double>() + .25));
    const bool prior = f.state()["tasks"][visible]["done"].get<bool>();
    f.click(80, 62);
    check(f.state()["tasks"][visible]["done"].get<bool>() != prior,
          "Clipped visible row retains its own checkbox action after dragging");
    const auto offset = f.state()["offset"];
    f.input(CD_INPUT_WHEEL, 100, 25, -120);
    check(f.state()["offset"] == offset, "Header remains fixed and does not consume list scrolling");
    f.render();
    f.click(273, 30);
    f.instance.pause(true);
    check(!f.modal->active, "Pause cancels pending dialog callback");
    f.instance.pause(false);
    f.render();
    f.click(273, 30);
    check(f.modal->active != 0, "Resume allows a new dialog");
    f.instance.api.destroy(f.instance.api.instance);
    f.instance.api.instance = nullptr;
    check(!f.modal->active && !f.modal->callback, "Destruction synchronously revokes dialog callbacks");
    Fixture limits(module, root);
    limits.layout();
    std::string full;
    for (int i = 0; i < 20; ++i) {
        full += (i ? "\n" : "") + std::to_string(i);
    }
    limits.tasks(full);
    limits.render();
    limits.click(273, 30);
    check(!limits.modal->active && limits.state()["tasks"].size() == 20, "Add is disabled at the existing task limit");
    limits.tasks("Only task");
    limits.render();
    limits.click(278, 74);
    limits.modal->finish(true);
    limits.render();
    check(limits.state()["tasks"].empty(), "Deleting the final task renders a usable empty list");
    limits.click(273, 30);
    check(limits.modal->active != 0, "An empty list can still add tasks");
    limits.tasks("Replacement");
    check(!limits.modal->active && limits.state()["tasks"][0]["text"] == "Replacement",
          "External task edits revoke pending dialogs before changing item identity");
    check(std::none_of(limits.instance.host.subscriptions.begin(), limits.instance.host.subscriptions.end(),
                       [](const auto& entry) {
                           return entry.second.timer && entry.second.interval == .5;
                       }),
          "Static todo list has no idle polling timer");
    limits.tasks(full);
    limits.render();
    limits.input(CD_INPUT_PRESS, 307, 80);
    check(limits.instance.host.captured, "Capture teardown fixture starts a drag");
    limits.instance.api.destroy(limits.instance.api.instance);
    limits.instance.api.instance = nullptr;
    check(!limits.instance.host.captured, "Destroying a dragging list releases its host pointer capture");
}

double benchmark(const cdsdk::NativeModule& module, const std::filesystem::path& root, int count, double dpi) {
    Fixture f(module, root);
    std::string tasks;
    for (int i = 0; i < count; ++i) {
        tasks += (i ? "\n" : "") + std::string("Task ") + std::to_string(i);
    }
    f.tasks(tasks);
    f.layout(80, false, dpi);
    for (int i = 0; i < 8; ++i) {
        f.render();
    }
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 120; ++i) {
        f.render();
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 120;
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    check(argc == 3 || argc == 4, "Plugin root, output directory and optional baseline mode required");
    const std::filesystem::path root(argv[1]), output(argv[2]);
    std::filesystem::create_directories(output);
    const bool baseline = argc == 4 && std::wstring_view(argv[3]) == L"baseline";
    cdsdk::Error error;
    cdsdk::pb::PluginDescriptor descriptor;
    check(cdsdk::loadDirectoryDescriptor(root, &descriptor, &error), "Todo descriptor load");
    cdsdk::NativeModule module;
    check(module.open(root, descriptor, &error), "Todo DLL load");
    int cases = 0;
    if (!baseline) {
        interaction(module, root);
        Fixture f(module, root);
        for (int theme : {0, 1, 2}) {
            f.palette(theme);
            f.tasks("整理桌面\n完成今天的计划\n阅读十分钟\n购买本周的生活用品\n回复邮件\n浇花\n安排周末出行\n备份照片");
            for (int cell : {72, 80, 88}) {
                for (bool square : {false, true}) {
                    for (double dpi : {1., 1.25, 1.5, 2.}) {
                        f.layout(cell, square, dpi);
                        f.render();
                        for (uint32_t y = 0; y < f.height; ++y) {
                            for (uint32_t x = 0; x < f.width; ++x) {
                                if (x + .5 < 6 * dpi || y + .5 < 6 * dpi || x + .5 > f.width - 6 * dpi ||
                                    y + .5 > f.height - 6 * dpi) {
                                    check(f.pixels[(size_t(y) * f.width + x) * 4 + 3] < 160, "Six-pixel safe margins");
                                }
                            }
                        }
                        if (cell == 80 && !square && dpi == 2) {
                            if (!f.state()["tasks"][2]["done"].get<bool>()) {
                                f.click(28, 154);
                            }
                            f.instance.host.uiFocus(false);
                            f.render();
                            f.save(output / (theme == 0   ? L"preview-light.png"
                                             : theme == 1 ? L"preview-dark.png"
                                                          : L"preview-color.png"));
                            if (!theme) {
                                f.save(output / L"preview.png");
                            }
                        }
                        ++cases;
                    }
                }
            }
        }
    }
    json timings = json::array();
    for (int count : {3, 20}) {
        for (double dpi : {1., 2.}) {
            timings.push_back(
                {{"tasks", count}, {"dpi", dpi}, {"renderReadbackWallMs", benchmark(module, root, count, dpi)}});
        }
    }
    std::ofstream(output / (baseline ? "baseline.json" : "report.json"))
        << json{{"passed", true}, {"cases", cases}, {"gpuMeasured", false}, {"samples", 120}, {"timings", timings}}
               .dump(2);
    std::cout << "PASS " << cases << " todo layouts and interactions; " << timings.dump() << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
