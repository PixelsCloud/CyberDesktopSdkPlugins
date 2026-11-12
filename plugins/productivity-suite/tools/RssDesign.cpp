#include <CyberGlass/Icons.h>
#include <sdk/Appearance.h>
#include <sdk/cpp/Snapshots.h>
#include <sdk/services/Icons.h>

#include <QApplication>
#include <QColor>
#include <QImage>
#include <QPainter>
#include <QString>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <vector>

#include "plugins/productivity-suite/Feed.h"
#include "plugins/productivity-suite/ModernRss.h"
#include "plugins/productivity-suite/Productivity.h"
#include "tools/Runtime.h"

namespace {
using namespace productivity;
constexpr auto kId = "com.cyberdesktop.rss.2x4";
constexpr Spec kSpec{kId, Kind::Rss, 2, 4};

void check(bool pass, const char* message) {
    if (!pass) {
        throw std::runtime_error(message);
    }
}

CdResult CD_CALL rasterIcon(void*, const char* name, uint32_t rgba, const CdFrame* frame) {
    QImage image(frame->rgba, int(frame->width), int(frame->height), int(frame->stride),
                 QImage::Format_RGBA8888_Premultiplied);
    image.setDevicePixelRatio(frame->device_pixel_ratio);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    cyberglass::icons::paint(
        painter, {0, 0, frame->width / frame->device_pixel_ratio, frame->height / frame->device_pixel_ratio},
        QString::fromLatin1(name), QColor((rgba >> 24) & 255, (rgba >> 16) & 255, (rgba >> 8) & 255, rgba & 255));
    return CD_OK;
}

CdResult CD_CALL service(void* context, const char* name, uint32_t version, void* output, uint32_t capacity) {
    if (std::strcmp(name, CD_SERVICE_ICONS)) {
        return cdsdk::MockHost::queryService(context, name, version, output, capacity);
    }
    if (version != 1 || capacity < sizeof(CdIconsApi)) {
        return CD_ERROR_UNSUPPORTED;
    }
    *static_cast<CdIconsApi*>(output) = {sizeof(CdIconsApi), 1, rasterIcon};
    return CD_OK;
}

cdsdk::Settings palette(int theme) {
    auto settings = defaults(Kind::Rss);
    const auto colors = theme == 2 ? cdsdk::widgetFullColorPalette(kId) : cdsdk::widgetThemePalette(theme == 1);
    settings.define({{"background", CD_SETTING_COLOR, colors.surface},
                     {"background_gradient_end", CD_SETTING_COLOR, colors.surface},
                     {"foreground", CD_SETTING_COLOR, colors.foreground},
                     {"secondary", CD_SETTING_COLOR, colors.secondary},
                     {"accent", CD_SETTING_COLOR, colors.accent}});
    return settings;
}

Data sample() {
    Data data;
    data.valid = true;
    data.source = "Qt Blog";
    for (int i = 0; i < 12; ++i) {
        data.articles.push_back({"Security Advisory CVE-2026-114369: Recommended update for Qt users",
                                 "https://www.qt.io/blog/example", "Thu, 12 Nov 2026 08:41:01 GMT", 1794472861});
    }
    return data;
}

void dateCases() {
    Article article{"Title", "https://example.org", "unparsed publication date"};
    check(rssPublication(article) == L"unparsed publication date", "Unparsed source date is retained");
    article.published = 1794472861;
    check(rssPublication(article).size() == 18 && rssPublication(article).find(L" · ") == 10,
          "Host timestamp uses a compact local date with no raw timezone suffix");
    article.published = 0;
    article.date.clear();
    check(rssPublication(article).empty(), "Missing publication date is not replaced with current time");
    CdContentItem item{};
    item.title = "Example";
    item.url = "https://example.org/article";
    item.published = 1794472861;
    CdContentInfo value{};
    value.info.struct_size = sizeof(value);
    value.info.status = CD_DATA_READY;
    value.info.valid_fields = CD_DATA_VALID;
    value.items = &item;
    value.item_count = 1;
    Data data;
    check(applyFeed(data, cdsdk::ContentSnapshot(value)) && data.articles.at(0).published == item.published,
          "Host-parsed publication timestamp reaches the view without re-parsing a date");
    value.info.status = CD_DATA_ERROR;
    value.info.valid_fields = 0;
    value.item_count = 0;
    check(applyFeed(data, cdsdk::ContentSnapshot(value)) && data.stale && data.articles.size() == 1,
          "Failed refresh retains the previously readable article");
}

int verify(const std::filesystem::path& output) {
    cdsdk::MockHost host;
    host.backgroundServicesEnabled = false;
    host.extended.query_service = service;
    std::vector<uint32_t> actions;
    Renderer renderer;
    const CdCreateContext context{sizeof(context), 1, kId, "rss-design", "", &host.api, &host};
    renderer.bind(context, [&](uint32_t action) {
        actions.push_back(action);
    });
    int cases = 0;
    for (int theme : {0, 1, 2}) {
        for (int cell : {72, 80, 88}) {
            for (bool square : {false, true}) {
                for (double dpi : {1., 1.25, 1.5, 2.}) {
                    const int logicalWidth = cell * 4, logicalHeight = (square ? cell : cell * 5 / 4) * 2;
                    const uint32_t width = uint32_t(std::ceil(logicalWidth * dpi));
                    const uint32_t height = uint32_t(std::ceil(logicalHeight * dpi));
                    std::vector<uint8_t> pixels(size_t(width) * height * 4);
                    const CdFrame frame{sizeof(frame), width, height, width * 4, pixels.size(), pixels.data(), dpi};
                    const CdRect safe{6, 6, double(logicalWidth - 12), double(logicalHeight - 12)};
                    const auto layout = modernRssLayout(safe.width, safe.height);
                    auto settings = palette(theme);
                    auto data = sample();
                    const auto render = [&] {
                        check(renderer.render(kSpec, settings, data, frame, safe), "RSS native DPI render");
                    };
                    render();
                    check(layout.title.y + layout.title.height + 22 * layout.scale < layout.divider.y,
                          "Three-line title and publication date fit above the footer");
                    const auto hits = hitRegions(kSpec, data, settings, safe);
                    check(hits.size() == 4, "One article, original link and two navigation targets");
                    for (const auto& hit : hits) {
                        check(hit.rect.x >= safe.x && hit.rect.y >= safe.y &&
                                  hit.rect.x + hit.rect.width <= safe.x + safe.width &&
                                  hit.rect.y + hit.rect.height <= safe.y + safe.height,
                              "All interactive regions stay inside the safe content");
                        const double x = hit.rect.x + hit.rect.width / 2, y = hit.rect.y + hit.rect.height / 2;
                        const size_t before = actions.size();
                        CdInput input{};
                        input.struct_size = sizeof(input);
                        input.x = x;
                        input.y = y;
                        input.buttons = CD_BUTTON_LEFT;
                        input.kind = CD_INPUT_PRESS;
                        renderer.input(input);
                        input.kind = CD_INPUT_RELEASE;
                        input.buttons = 0;
                        renderer.input(input);
                        check(actions.size() == before + 1 && actions.back() == uint32_t(hit.action),
                              "Drawn controls and pointer input use the same rectangles");
                    }
                    for (uint32_t y = 0; y < height; ++y) {
                        for (uint32_t x = 0; x < width; ++x) {
                            if (x + .5 < 6 * dpi || y + .5 < 6 * dpi || x + .5 > (logicalWidth - 6) * dpi ||
                                y + .5 > (logicalHeight - 6) * dpi) {
                                check(pixels[(size_t(y) * width + x) * 4 + 3] < 160,
                                      "Each of the four outer margins keeps six logical pixels");
                            }
                        }
                    }
                    const bool screenshot = cell == 80 && dpi == 2 && !square;
                    if (screenshot) {
                        const auto filename = theme == 0   ? L"preview-light.png"
                                              : theme == 1 ? L"preview-dark.png"
                                                           : L"preview-color.png";
                        check(renderer.savePng(output / filename, frame), "Native preview exported");
                        if (theme == 0) {
                            check(renderer.savePng(output / L"preview.png", frame), "Default preview exported");
                        }
                    }
                    data.articles[0].title =
                        "这是很长的订阅文章标题，用于确认连续中文与 English words 在三行内正确折行，"
                        "不会覆盖下面的发布时间和翻篇控件。";
                    data.source = "Very long feed source name that must not overlap the refresh indicator";
                    render();
                    if (screenshot && theme == 0) {
                        check(renderer.savePng(output / L"long-title.png", frame), "Long title example saved");
                    }
                    data.scroll = 11;
                    render();
                    data.articles.resize(1);
                    data.scroll = 0;
                    check(hitRegions(kSpec, data, settings, safe).size() == 2, "Single article has no flip targets");
                    data.stale = true;
                    render();
                    if (screenshot && theme == 0) {
                        check(renderer.savePng(output / L"offline.png", frame), "Offline cache example saved");
                    }
                    data.articles.clear();
                    check(hitRegions(kSpec, data, settings, safe).empty(), "Empty feed cannot open or flip an article");
                    render();
                    data.valid = false;
                    data.stale = false;
                    render();
                    data.loading = true;
                    render();
                    if (screenshot && theme == 0) {
                        check(renderer.savePng(output / L"loading.png", frame), "Loading state saved");
                    }
                    const CdSettingValue english{sizeof(english), CD_SETTING_CHOICE, "language", 0, 0, "en"};
                    check(settings.apply(&english, 1) == CD_OK, "Existing language setting remains usable");
                    render();
                    data = sample();
                    render();
                    const auto original = pixels;
                    const CdSettingValue accent{sizeof(accent), CD_SETTING_COLOR, "accent", 0x477F55FF};
                    check(settings.apply(&accent, 1) == CD_OK, "Custom accent remains editable");
                    render();
                    check(pixels != original, "Custom accent changes the RSS link and badge");
                    ++cases;
                }
            }
        }
    }
    check(std::none_of(host.subscriptions.begin(), host.subscriptions.end(),
                       [](const auto& entry) {
                           return entry.second.timer && entry.second.interval != 3.;
                       }),
          "View adds no polling or animation timer");
    return cases;
}

double benchmark(const std::filesystem::path& package, bool baseline) {
    cdsdk::pb::PluginDescriptor descriptor;
    cdsdk::Error error;
    check(cdsdk::loadDirectoryDescriptor(package, &descriptor, &error), "Read benchmark package");
    cdsdk::NativeModule module;
    check(module.open(package, descriptor, &error), "Load RSS module for before/after measurement");
    cdsdk::NativeInstance instance;
    instance.host.backgroundServicesEnabled = false;
    instance.host.extended.query_service = service;
    check(instance.create(module, package, "rss-benchmark", &error), "Create benchmark instance");
    CdContentItem item{};
    item.title = "Security Advisory CVE-2026-114369: Recommended update for Qt users";
    item.url = "https://www.qt.io/blog/example";
    item.date = "Thu, 12 Nov 2026 08:41:01 GMT";
    item.published = 1794472861;
    CdContentInfo content{};
    content.info.struct_size = sizeof(content);
    content.info.status = CD_DATA_READY;
    content.info.valid_fields = CD_DATA_VALID;
    content.title = "Qt Blog";
    content.items = &item;
    content.item_count = 1;
    for (const auto& [token, subscription] : instance.host.subscriptions) {
        if (subscription.content) {
            subscription.content(subscription.user, &content);
        }
    }
    std::vector<uint8_t> pixels;
    for (int i = 0; i < 5; ++i) {
        check(instance.render(640, 400, 2, &pixels, &error), "Warm-up benchmark");
    }
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 120; ++i) {
        check(instance.render(640, 400, 2, &pixels, &error), "Module render benchmark");
    }
    const double duration =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 120;
    if (!baseline) {
        CdLayout layout{};
        layout.struct_size = sizeof(layout);
        layout.logical_width = 320;
        layout.logical_height = 200;
        layout.device_pixel_ratio = 2;
        layout.safe_content = {6, 6, 308, 188};
        instance.api.layout_changed(instance.api.instance, &layout);
        const CdFrame frame{sizeof(frame), 640, 400, 640 * 4, pixels.size(), pixels.data(), 2};
        check(instance.api.render(instance.api.instance, &frame) == CD_OK,
              "Render the packaged RSS with its actual safe region");
        const auto read = modernRssLayout(308, 188).read;
        CdInput input{sizeof(input),
                      CD_INPUT_PRESS,
                      CD_BUTTON_LEFT,
                      0,
                      6 + read.x + read.width / 2,
                      6 + read.y + read.height / 2};
        instance.input(input);
        input.kind = CD_INPUT_RELEASE;
        input.buttons = 0;
        instance.input(input);
        check(instance.host.openedUrls == std::vector<std::string>{item.url},
              "Packaged original-article link opens the current article through the content service");
    }
    return duration;
}
}  // namespace

int wmain(int argc, wchar_t** argv) try {
    check(argc == 3 || argc == 4, "Output directory, existing package and optional baseline mode required");
    qputenv("QT_QPA_PLATFORM", "offscreen");
    int qtArgc = 1;
    char name[] = "rss-design";
    char* qtArgv[]{name, nullptr};
    QApplication app(qtArgc, qtArgv);
    const std::filesystem::path output(argv[1]);
    std::filesystem::create_directories(output);
    const bool baseline = argc == 4;
    dateCases();
    const int cases = baseline ? 0 : verify(output);
    const double milliseconds = benchmark(argv[2], baseline);
    const nlohmann::json report{{"passed", true},
                                {"cases", cases},
                                {"samples", 120},
                                {"gpuMeasured", false},
                                {"moduleRenderReadbackWallMs", milliseconds}};
    std::ofstream(output / (baseline ? "baseline.json" : "report.json")) << report.dump(2);
    std::cout << "PASS: " << cases << " RSS layouts; render + readback wall " << milliseconds << " ms/frame\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
