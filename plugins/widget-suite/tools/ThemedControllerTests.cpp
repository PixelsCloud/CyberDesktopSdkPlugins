#include <Windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "plugins/widget-suite/AlbumArtwork.h"
#include "plugins/widget-suite/ModernPlayer.h"
#include "plugins/widget-suite/ThemedController.h"
#include "plugins/widget-suite/Widget.h"

namespace {
using namespace widgetplugin;
int factories = 0;
int liveViews = 0;
int paints = 0;
Media observedMedia;

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

class View final : public themed::View {
public:
    View();
    ~View() override;
    void bind(const CdCreateContext&, std::function<void(uint32_t)>) override;
    void input(const CdInput&) override;
    void cancelInput() override;
    void pause(bool) override;
    void syncInput(Spec, const Media&, CdRect, const Photo&, AlbumPlayback) override;
    bool render(Spec, const cdsdk::Settings&, const Spectrum&, const Photo&, const Photo&, float, Date, int,
                const CdFrame&, CdRect, const Media&, int, const CdInputStats&, const CounterDrums*,
                AlbumPlayback) override;
    cybercanvas::Rect photoRegion(CdRect) const override;
};

View::View() {
    ++liveViews;
}

View::~View() {
    --liveViews;
}

void View::bind(const CdCreateContext&, std::function<void(uint32_t)>) {}

void View::input(const CdInput&) {}

void View::cancelInput() {}

void View::pause(bool) {}

void View::syncInput(Spec, const Media&, CdRect, const Photo&, AlbumPlayback) {}

bool View::render(Spec, const cdsdk::Settings&, const Spectrum&, const Photo&, const Photo&, float, Date, int,
                  const CdFrame&, CdRect, const Media& media, int, const CdInputStats&, const CounterDrums*,
                  AlbumPlayback) {
    observedMedia = media;
    ++paints;
    return true;
}

cybercanvas::Rect View::photoRegion(CdRect) const {
    return {0, 0, 64, 64};
}

std::unique_ptr<themed::View> makeView(Spec) {
    ++factories;
    return std::make_unique<View>();
}

std::unique_ptr<themed::View> emptyView(Spec) {
    return {};
}

struct Host {
    std::set<uint64_t> subscriptions;
    uint64_t next = 1;
    int redraws = 0;
    bool fail = false;
    int remaining = -1;
    CdMediaCallback mediaCallback = nullptr;
    void* mediaUser = nullptr;
    CdTimerCallback timerCallback = nullptr;
    void* timerUser = nullptr;
    static void CD_CALL redraw(void*);
    static void CD_CALL stop(void*, uint64_t);
    static CdResult CD_CALL audio(void*, uint32_t, CdAudioCallback, void*, uint64_t*);
    static CdResult CD_CALL timer(void*, uint32_t, CdTimerCallback, void*, uint64_t*);
    static CdResult CD_CALL media(void*, const char*, CdMediaCallback, void*, uint64_t*);
    static CdResult CD_CALL stats(void*, CdInputStatsCallback, void*, uint64_t*);
    static CdResult CD_CALL command(void*, uint64_t, uint32_t, double);
    static CdResult subscribe(void*, uint64_t*);
    CdInputStatsHostApi api{
        {{sizeof(CdInputStatsHostApi), CD_PLUGIN_ABI_VERSION, redraw, nullptr, nullptr, audio, stop, timer},
         media,
         command},
        stats};
};

void CD_CALL Host::redraw(void* context) {
    ++static_cast<Host*>(context)->redraws;
}

void CD_CALL Host::stop(void* context, uint64_t token) {
    static_cast<Host*>(context)->subscriptions.erase(token);
}

CdResult Host::subscribe(void* context, uint64_t* token) {
    auto& host = *static_cast<Host*>(context);
    if (host.fail || host.remaining == 0) {
        return CD_ERROR_INTERNAL;
    }
    if (host.remaining > 0) {
        --host.remaining;
    }
    *token = host.next++;
    host.subscriptions.insert(*token);
    return CD_OK;
}

CdResult CD_CALL Host::audio(void* c, uint32_t, CdAudioCallback, void*, uint64_t* t) {
    return subscribe(c, t);
}

CdResult CD_CALL Host::timer(void* c, uint32_t, CdTimerCallback callback, void* user, uint64_t* t) {
    auto& host = *static_cast<Host*>(c);
    host.timerCallback = callback;
    host.timerUser = user;
    return subscribe(c, t);
}

CdResult CD_CALL Host::media(void* c, const char*, CdMediaCallback callback, void* user, uint64_t* t) {
    auto& host = *static_cast<Host*>(c);
    host.mediaCallback = callback;
    host.mediaUser = user;
    return subscribe(c, t);
}

CdResult CD_CALL Host::stats(void* c, CdInputStatsCallback, void*, uint64_t* t) {
    return subscribe(c, t);
}

CdResult CD_CALL Host::command(void*, uint64_t, uint32_t, double) {
    return CD_OK;
}

void radialMediaLifecycle() {
    Host host;
    CdCreateContext context{sizeof(context),
                            CD_PLUGIN_ABI_VERSION,
                            "com.cyberdesktop.music.radial.2x2",
                            "radial",
                            "",
                            &host.api.media.base,
                            &host};
    CdInstanceApi api{};
    const Spec spec{context.plugin_id, Kind::Radial, 2, 2};
    check(themed::create(spec, &context, &api, sizeof(api), makeView, {0x252B24FF, 0x8C9E76FF, true, true}) == CD_OK,
          "Modern radial creation");
    check(host.mediaCallback && host.subscriptions.size() == 2,
          "Idle radial retains service watches without an animation timer");
    const std::array<uint8_t, 16> cover{255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255};
    CdMediaInfo info{};
    info.struct_size = sizeof(info);
    info.status = CD_MEDIA_PLAYING;
    info.source_id = "preview";
    info.title = "track";
    info.duration_seconds = 258;
    info.position_seconds = 102;
    info.sampled_at_ms = GetTickCount64();
    info.cover_width = info.cover_height = 2;
    info.cover_stride = 8;
    info.cover_rgba = cover.data();
    info.cover_generation = 1;
    host.mediaCallback(host.mediaUser, &info);
    check(host.timerCallback && host.subscriptions.size() == 3, "Media playback wakes one animation timer");
    std::array<uint8_t, 64 * 64 * 4> pixels{};
    const CdFrame frame{sizeof(frame), 64, 64, 256, pixels.size(), pixels.data(), 1};
    const auto render = [&] {
        check(api.render(api.instance, &frame) == CD_OK, "Radial media frame dispatch");
    };
    render();
    check(observedMedia.cover.bitmap && observedMedia.duration == 258 && observedMedia.position == 102,
          "Existing media service supplies cover and timeline");
    Sleep(20);
    host.timerCallback(host.timerUser, GetTickCount64());
    render();
    check(observedMedia.recordDegrees > 0, "Playing cover rotates");
    const double angle = observedMedia.recordDegrees;
    const CdSettingValue reduce{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "reduced_motion", 1};
    check(api.apply_settings(api.instance, &reduce, 1) == CD_OK, "Reduced motion accepted");
    Sleep(20);
    host.timerCallback(host.timerUser, GetTickCount64());
    render();
    check(observedMedia.recordDegrees == angle, "Reduced motion freezes cover rotation");
    info.status = CD_MEDIA_PAUSED;
    host.mediaCallback(host.mediaUser, &info);
    const CdSettingValue restore{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "reduced_motion", 0};
    check(api.apply_settings(api.instance, &restore, 1) == CD_OK, "Full motion restored while paused");
    check(host.subscriptions.size() == 2, "Paused silent radial stops animation polling");
    render();
    check(observedMedia.recordDegrees == angle, "Paused media retains cover angle");
    api.set_paused(api.instance, 1);
    check(host.subscriptions.empty(), "Hidden radial releases media, audio and timer");
    api.set_paused(api.instance, 0);
    check(host.subscriptions.size() == 2, "Resumed silent radial has no duplicate subscriptions or polling");
    api.destroy(api.instance);
    check(host.subscriptions.empty() && liveViews == 0, "Radial destruction releases service watches and view");
    observedMedia = {};
}

void modernPlayerRegions() {
    View view;
    for (const auto dimensions : {std::pair{1, 4}, std::pair{2, 2}, std::pair{2, 4}}) {
        const Spec spec{"modern-player", Kind::Player, dimensions.first, dimensions.second};
        auto settings = widgetplugin::defaults(Kind::Player);
        const CdRect safe{17, 29, double(spec.columns * 80 - 12), double(spec.rows * 100 - 12)};
        const auto layout = arrangeModernPlayer(spec, safe.width, safe.height);
        Media media;
        media.source = L"preview";
        media.duration = 200;
        media.controls = CD_MEDIA_CAN_PREVIOUS | CD_MEDIA_CAN_TOGGLE | CD_MEDIA_CAN_NEXT | CD_MEDIA_CAN_SEEK;
        CdInput input{};
        for (int index = 0; index < 3; ++index) {
            const auto b = layout.buttons[size_t(index)];
            input.x = safe.x + b.x + b.width / 2;
            input.y = safe.y + b.y + b.height / 2;
            check(view.playerPointer(spec, safe, settings, media, input).control == index + 1,
                  "Modern playback target keeps its safe-area offset");
        }
        input.x = safe.x + layout.timeline.x + layout.timeline.width * .75;
        input.y = safe.y + layout.timeline.y + layout.timeline.height / 2;
        const auto seek = view.playerPointer(spec, safe, settings, media, input);
        check(seek.control == 4 && std::abs(seek.seekSeconds - 150) < .001,
              "Modern progress seeks to its painted position");
        const CdSettingValue hidden{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "show_progress", 0};
        check(
            settings.apply(&hidden, 1) == CD_OK && view.playerPointer(spec, safe, settings, media, input).control == 0,
            "Hidden progress has no seek target");
        const CdSettingValue shown{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "show_progress", 1};
        check(settings.apply(&shown, 1) == CD_OK, "Progress restored");
        media.duration = 0;
        check(view.playerPointer(spec, safe, settings, media, input).control == 0,
              "Unknown-duration media cannot seek");
        media.duration = 200;
        media.commandResult = CD_ERROR_BUSY;
        check(view.playerPointer(spec, safe, settings, media, input).control == 0,
              "Pending media command blocks seeking");
    }
}

void modernPlayerMotion() {
    for (const auto dimensions : {std::pair{1, 4}, std::pair{2, 2}, std::pair{2, 4}}) {
        Host host;
        CdCreateContext context{sizeof(context), 1, "modern-player", "motion", "", &host.api.media.base, &host};
        CdInstanceApi api{};
        const Spec spec{context.plugin_id, Kind::Player, dimensions.first, dimensions.second};
        check(
            themed::create(spec, &context, &api, sizeof(api), makeView, {0x252B24FF, 0x8C9E76FF, true, true}) == CD_OK,
            "Modern player uses existing media controller");
        CdMediaInfo info{};
        info.struct_size = sizeof(info);
        info.status = CD_MEDIA_PLAYING;
        info.source_id = "preview";
        info.title = "track";
        info.duration_seconds = 191;
        info.position_seconds = 55;
        info.sampled_at_ms = GetTickCount64();
        host.mediaCallback(host.mediaUser, &info);
        std::array<uint8_t, 64 * 64 * 4> rgba{};
        const CdFrame frame{sizeof(frame), 64, 64, 256, rgba.size(), rgba.data(), 1};
        const auto render = [&] {
            check(api.render(api.instance, &frame) == CD_OK, "Modern player dispatch");
        };
        Sleep(20);
        host.timerCallback(host.timerUser, GetTickCount64());
        render();
        BOOL animations = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
        check(animations ? observedMedia.recordDegrees > 0 : observedMedia.recordDegrees == 0,
              "Existing playback motion rotates the record and respects system motion preference");
        const double angle = observedMedia.recordDegrees;
        const CdSettingValue reduce{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "reduced_motion", 1};
        check(api.apply_settings(api.instance, &reduce, 1) == CD_OK, "Reduced motion accepted");
        host.timerCallback(host.timerUser, GetTickCount64());
        render();
        check(observedMedia.recordDegrees == angle, "Reduced motion keeps the current record angle");
        info.status = CD_MEDIA_PAUSED;
        host.mediaCallback(host.mediaUser, &info);
        const CdSettingValue restore{sizeof(CdSettingValue), CD_SETTING_TOGGLE, "reduced_motion", 0};
        check(api.apply_settings(api.instance, &restore, 1) == CD_OK, "Motion preference restored");
        host.timerCallback(host.timerUser, GetTickCount64());
        render();
        check(observedMedia.recordDegrees == angle, "Paused playback keeps the current record angle");
        api.set_paused(api.instance, 1);
        check(host.subscriptions.empty(), "Hidden player releases playback and timer subscriptions");
        api.set_paused(api.instance, 0);
        check(host.subscriptions.size() == 2, "Resuming player creates exactly one media watch and one timer");
        api.destroy(api.instance);
        check(host.subscriptions.empty() && liveViews == 0, "Player destruction releases resources");
        observedMedia = {};
    }
}

void hitRegions() {
    View view;
    const CdRect safe{100, 50, 480, 320};
    cdsdk::Settings settings{{}};
    CdInput input{};
    input.x = 105;
    input.y = 55;
    check(view.photoHit(safe, settings, input), "photo hit lost safe-area offset");
    input.x = 99;
    check(!view.photoHit(safe, settings, input), "photo hit accepted outside safe area");
    const auto album = arrangeAlbum(safe.width, safe.height);
    input.x = safe.x + album.dock.x + album.dock.width / 2;
    input.y = safe.y + album.dock.y + album.dock.height / 2;
    check(!themed::albumPhotoHit(safe, false, input), "album controls opened image viewer");
    input.x = safe.x + album.counter.x + album.counter.width / 2;
    input.y = safe.y + album.counter.y + album.counter.height / 2;
    check(!themed::albumPhotoHit(safe, true, input), "album counter opened image viewer");
    const Spec spec{"test", Kind::Player, 2, 2, false};
    const auto player = arrangePlayer(spec, float(safe.width), float(safe.height));
    Media media;
    media.controls = CD_MEDIA_CAN_SEEK;
    media.duration = 100;
    input.x = safe.x + player.timeline.x + player.timeline.width / 2;
    input.y = safe.y + player.timeline.y + player.timeline.height / 2;
    const auto hit = view.playerPointer(spec, safe, settings, media, input);
    check(hit.control == 4 && std::abs(hit.seekSeconds - 50) < .001, "player seek lost safe-area offset");
}

void lifecycle(Kind kind, bool mechanical, themed::Defaults presentation) {
    Host host;
    const Spec spec{"test", kind, 1, 4, mechanical};
    CdCreateContext context{
        sizeof(CdCreateContext), CD_PLUGIN_ABI_VERSION, "test", "instance", "", &host.api.media.base, &host};
    CdInstanceApi instance{};
    check(themed::create(spec, nullptr, &instance, sizeof(instance), makeView) == CD_ERROR_ARGUMENT && factories == 0,
          "invalid context constructed a view");
    check(themed::create(spec, &context, &instance, sizeof(instance), nullptr) == CD_ERROR_ARGUMENT,
          "missing view factory");
    check(themed::create(spec, &context, &instance, sizeof(instance), emptyView) == CD_ERROR_INTERNAL,
          "empty view factory result");
    check(themed::create(spec, &context, &instance, sizeof(instance), makeView, presentation) == CD_OK,
          "create themed controller");
    if (isMusic(kind) && !isMatrix(kind)) {
        CdSettingValue value{};
        check(instance.get_setting(instance.instance, "color", &value, sizeof(value)) == CD_OK &&
                  value.integer == presentation.spectrumColor,
              "theme spectrum color was lost");
        check(instance.get_setting(instance.instance, "show_background", &value, sizeof(value)) == CD_OK &&
                  bool(value.integer) == presentation.spectrumBackground,
              "theme background default was lost");
    }
    check(liveViews == 1, "controller must exclusively own one view");
    instance.set_paused(instance.instance, 1);
    check(host.subscriptions.empty(), "pause retained a subscription");
    instance.set_paused(instance.instance, 0);
    const auto active = host.subscriptions.size();
    instance.set_paused(instance.instance, 0);
    check(host.subscriptions.size() == active, "resume duplicated subscriptions");
    std::array<uint8_t, 64 * 64 * 4> pixels{};
    const CdFrame frame{sizeof(CdFrame), 64, 64, 256, pixels.size(), pixels.data(), 1};
    const auto before = factories;
    for (int i = 0; i < 10; ++i) {
        check(instance.render(instance.instance, &frame) == CD_OK, "controller failed to dispatch a frame");
    }
    check(factories == before, "render constructed another view");
    uint64_t size = 0;
    check(instance.save_state(instance.instance, nullptr, 0, &size) == CD_OK, "state size");
    std::vector<uint8_t> state(size);
    check(instance.save_state(instance.instance, state.data(), state.size(), &size) == CD_OK &&
              instance.restore_state(instance.instance, state.data(), state.size()) == CD_OK,
          "state roundtrip");
    instance.destroy(instance.instance);
    check(liveViews == 0 && host.subscriptions.empty(), "destroy retained view or subscriptions");
    factories = 0;
    host.fail = true;
    if (kind != Kind::Album) {
        check(themed::create(spec, &context, &instance, sizeof(instance), makeView) != CD_OK,
              "subscription failure must fail creation");
        check(liveViews == 0 && host.subscriptions.empty(), "failed creation leaked view or subscriptions");
    }
    factories = 0;
    if (isMusic(kind)) {
        host.fail = false;
        host.remaining = 1;
        check(themed::create(spec, &context, &instance, sizeof(instance), makeView) != CD_OK,
              "partial subscription failure must fail creation");
        check(liveViews == 0 && host.subscriptions.empty(), "partial startup did not cancel completed subscriptions");
        factories = 0;
    }
}
}  // namespace

int main() try {
    hitRegions();
    for (const auto presentation : {themed::Defaults{}, themed::Defaults{0x11CADFFF, 0x46E9B1FF, false}}) {
        for (bool mechanical : {false, true}) {
            for (auto kind : {Kind::Bars, Kind::Radial, Kind::Wide, Kind::Album, Kind::Calendar, Kind::RoundMatrix,
                              Kind::SquareMatrix, Kind::Player, Kind::InputStats}) {
                lifecycle(kind, mechanical, presentation);
            }
        }
    }
    check(paints == 360, "view frame dispatch count");
    modernPlayerRegions();
    modernPlayerMotion();
    radialMediaLifecycle();
    std::cout << "PASS: three modern player layouts, seek offsets, hidden progress, record motion, pause and reduced "
                 "motion\n";
    std::cout << "PASS: 36 themed controller lifecycle scenarios, 360 frame dispatches\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
