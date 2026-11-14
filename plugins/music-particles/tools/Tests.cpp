#include <CyberCanvas/GpuInterop.h>
#include <CyberCanvas/Native.h>
#include <d3d11.h>
#include <sdk/Appearance.h>
#include <sdk/cpp/BackgroundReference.h>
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
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "plugins/beat-machine/Model.h"
#include "plugins/music-particles/Instance.h"
#include "plugins/music-particles/Model.h"
#include "plugins/music-particles/Renderer.h"
#include "plugins/widget-suite/Widget.h"

namespace {
using namespace musicparticles;

void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

Drive signal(uint64_t beat = 1) {
    Drive result{{1, .8f, .7f, .9f, .6f, .85f}, 1, 1, beat};
    result.frequencies.fill(.8f);
    return result;
}

void containment(const Frame& frame, Kind kind) {
    check(frame.count == (kind == Kind::Bounce ? 88u : 64u), "fixed particle budget");
    for (size_t i = 0; i < frame.count; ++i) {
        const auto& particle = frame.particles[i];
        const float width = kind == Kind::Bounce ? 320.f : 160.f;
        check(std::isfinite(particle.x) && std::isfinite(particle.y), "finite particle coordinates");
        check(particle.x - particle.radius >= 6 && particle.x + particle.radius <= width - 6 &&
                  particle.y - particle.radius >= 6 && particle.y + particle.radius <= 194,
              "full particle remains inside six-pixel outer margin");
    }
}

void physics(const std::filesystem::path& directory) {
    std::ofstream timings(directory / "physics.csv");
    timings << "kind,particles,steps,cpu_physics_ns,max_advance_ns,silence_seconds,cpu_model_advance_ns,physics_bodies,"
               "particle_hits,wall_hits\n";
    for (const auto kind : {Kind::Bounce, Kind::Vortex}) {
        Frame reference;
        for (const int fps : {30, 60, 144}) {
            Model model(kind);
            model.drive(signal());
            for (int i = 0; i < fps; ++i) {
                model.drive(signal());
                model.advance(1. / fps);
            }
            const auto frame = model.frame();
            containment(frame, kind);
            check(frame.steps == 120, "one 120Hz motion progression at each presentation rate");
            check(frame.physicsBodies > 0, "both particle widgets retain their Box2D worlds");
            if (!reference.count) {
                reference = frame;
            }
            for (size_t i = 0; i < frame.count; ++i) {
                check(std::hypot(frame.particles[i].x - reference.particles[i].x,
                                 frame.particles[i].y - reference.particles[i].y) < .001,
                      "motion trajectories independent of display FPS");
            }
        }
        Model model(kind, true);
        uint64_t modelNanoseconds = 0;
        for (int i = 0; i < 180; ++i) {
            model.drive(signal(uint64_t(i / 16 + 1)));
            const auto start = std::chrono::steady_clock::now();
            model.advance(1. / 30);
            modelNanoseconds += uint64_t(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
            containment(model.frame(), kind);
        }
        model.drive({});
        int silent = 0;
        while (model.frame().active && silent < 900) {
            model.advance(1. / 30);
            ++silent;
        }
        const auto resting = model.frame();
        if (kind == Kind::Vortex) {
            check(resting.particleHits > 10 && resting.wallHits > 5,
                  "real Box2D hit events demonstrate inter-particle and enclosure impacts");
        }
        check(!resting.active, "silent particles finish their motion and stop updates");
        const auto a = resting.particles[0];
        model.drive(signal(1000));
        for (int i = 0; i < 10; ++i) {
            model.advance(1. / 30);
        }
        const auto b = model.frame().particles[0];
        check(std::hypot(a.x - b.x, a.y - b.y) > .05, "fresh sound wakes a sleeping world");
        timings << int(kind) << ',' << resting.count << ',' << resting.steps << ',' << resting.physicsNs << ','
                << resting.maximumPhysicsNs << ',' << silent / 30. << ',' << modelNanoseconds << ','
                << resting.physicsBodies << ',' << resting.particleHits << ',' << resting.wallHits << '\n';
    }
}

void windmills(const std::filesystem::path& directory) {
    Model model(Kind::Bounce);
    auto previous = model.frame();
    check(previous.physicsBodies == 98 && previous.paddles.size() == 6 && previous.rotors.size() == 3,
          "six lower paddles and three four-blade windmills share the bounded Box2D world");
    check(std::abs(previous.rotors[1].x - previous.rotors[0].x - (previous.rotors[2].x - previous.rotors[1].x)) < .001,
          "three windmills remain evenly spaced horizontally");
    std::array<float, 88> contactY{};
    double maximumRise = 0;
    unsigned observedContacts = 0;
    std::ofstream trace(directory / "windmills.csv");
    trace << "seconds,boosts,left_angle,center_angle,right_angle,maximum_rise_px\n";
    for (int tick = 0; tick < 1200; ++tick) {
        model.drive(signal(uint64_t(tick / 60 + 1)));
        model.advance(1. / 120);
        const auto frame = model.frame();
        containment(frame, Kind::Bounce);
        if (frame.boosts > previous.boosts) {
            for (size_t i = 0; i < frame.count; ++i) {
                const auto& ball = frame.particles[i];
                for (const auto& rotor : frame.rotors) {
                    if (rotor.pulse > .99 && std::hypot(ball.x - rotor.x, ball.y - rotor.y) < 28) {
                        contactY[i] = ball.y;
                        ++observedContacts;
                    }
                }
            }
        }
        for (size_t i = 0; i < frame.count; ++i) {
            if (contactY[i] > 0) {
                maximumRise = std::max(maximumRise, double(contactY[i] - frame.particles[i].y));
            }
        }
        if (tick % 12 == 0) {
            trace << tick / 120. << ',' << frame.boosts << ',' << frame.rotors[0].angle << ',' << frame.rotors[1].angle
                  << ',' << frame.rotors[2].angle << ',' << maximumRise << '\n';
        }
        previous = frame;
    }
    check(previous.boosts > 10 && observedContacts > 10, "real rotating blade contacts trigger bounded upward boosts");
    check(maximumRise > 28, "a rotating blade sends the contacted ball visibly higher");
    const auto boosts = previous.boosts;
    model.drive({});
    for (int i = 0; i < 3600 && model.frame().active; ++i) {
        model.advance(1. / 120);
    }
    const auto silent = model.frame();
    check(silent.boosts == boosts, "silent blade contacts never add another upward impulse");
    check(!silent.active, "windmills gradually brake and the physics world naturally sleeps");
    model.advance(.1);
    const auto stopped = model.frame();
    for (size_t i = 0; i < silent.rotors.size(); ++i) {
        check(std::abs(silent.rotors[i].angle - stopped.rotors[i].angle) < .001,
              "silent windmills stop rotating without background polling");
    }
    Model isolated(Kind::Bounce);
    const auto initial = isolated.frame();
    Drive drive;
    drive.energy = 1;
    drive.bands[0] = drive.bands[1] = 1;
    isolated.drive(drive);
    for (int tick = 0; tick < 30; ++tick) {
        isolated.drive(drive);
        isolated.advance(1. / 120);
    }
    const auto first = isolated.frame();
    check(first.rotors[0].angle < initial.rotors[0].angle - .8 && first.rotors[1].angle == initial.rotors[1].angle &&
              first.rotors[2].angle == initial.rotors[2].angle,
          "only the windmill assigned to the excited frequency pair starts rotating");
    isolated.drive(signal());
    isolated.advance(1. / 120);
    const auto opposite = isolated.frame();
    check(opposite.rotors[0].angle < first.rotors[0].angle && opposite.rotors[1].angle > first.rotors[1].angle &&
              opposite.rotors[2].angle < first.rotors[2].angle,
          "adjacent windmills rotate in opposite directions");
}

double meanRadius(const Frame& frame) {
    double sum = 0;
    for (size_t i = 0; i < frame.count; ++i) {
        sum += std::hypot(frame.particles[i].x - 80, frame.particles[i].y - 100);
    }
    return sum / frame.count;
}

void rhythm(const std::filesystem::path& directory) {
    std::ofstream trace(directory / "rhythm.csv");
    trace << "band,frequency_hz,excited_particles,selected_displacement_px,passive_displacement_px,coasting_"
             "displacement_px\n";
    double transferredMotion = 0;
    for (const size_t band : {size_t(3), size_t(22), size_t(48), size_t(63)}) {
        Model model(Kind::Vortex);
        for (int i = 0; i < 360; ++i) {
            model.advance(1. / 120);
        }
        const auto initial = model.frame();
        Drive drive;
        drive.energy = drive.strength = 1;
        drive.beat = 1;
        model.drive(drive);
        model.advance(1. / 120);
        const auto global = model.frame();
        for (size_t i = 0; i < global.count; ++i) {
            check(global.particles[i].pulse == 0 && std::hypot(global.particles[i].x - initial.particles[i].x,
                                                               global.particles[i].y - initial.particles[i].y) < .001,
                  "a shared beat never directly excites any frequency-bound particle");
        }
        drive.frequencies[band] = .8f;
        model.drive(drive);
        model.advance(1. / 120);
        const auto excited = model.frame();
        unsigned pulses = 0;
        for (size_t i = 0; i < excited.count; ++i) {
            check(excited.particles[i].band == i, "particle-to-frequency identity remains fixed");
            pulses += excited.particles[i].pulse > 0 ? 1u : 0u;
            check(i == band || (excited.particles[i].pulse == 0 && excited.particles[i].energy == 0),
                  "an isolated frequency cannot create unrelated band impulses");
        }
        check(pulses == 1 && excited.particles[band].pulse > .8f, "exactly the selected particle gets an onset");
        for (int i = 0; i < 20; ++i) {
            model.drive(drive);
            model.advance(1. / 120);
        }
        const auto moving = model.frame();
        containment(moving, Kind::Vortex);
        check(moving.physicsBodies == 65, "64 frequency-bound rigid bodies collide with the enclosure");
        double passiveMotion = 0;
        for (size_t i = 0; i < moving.count; ++i) {
            if (i != band) {
                check(moving.particles[i].pulse == 0 && moving.particles[i].energy == 0,
                      "passive particles receive no unrelated audio drive");
                passiveMotion =
                    std::max<double>(passiveMotion, std::hypot(moving.particles[i].x - initial.particles[i].x,
                                                               moving.particles[i].y - initial.particles[i].y));
            }
        }
        transferredMotion = std::max(transferredMotion, passiveMotion);
        const double displacement = std::hypot(moving.particles[band].x - initial.particles[band].x,
                                               moving.particles[band].y - initial.particles[band].y);
        check(displacement > 1, "the selected frequency produces visible animation");
        model.drive({});
        for (int i = 0; i < 12; ++i) {
            model.advance(1. / 120);
        }
        const auto coasted = model.frame();
        double coasting = 0;
        for (size_t i = 0; i < coasted.count; ++i) {
            coasting = std::max<double>(coasting, std::hypot(coasted.particles[i].x - moving.particles[i].x,
                                                             coasted.particles[i].y - moving.particles[i].y));
        }
        check(coasting > 1, "inertia continues physical motion after all audio drive is released");
        trace << band << ',' << particleFrequency(band) << ',' << pulses << ',' << displacement << ',' << passiveMotion
              << ',' << coasting << '\n';
        for (int i = 0; i < 120; ++i) {
            model.drive(drive);
            model.advance(1. / 120);
        }
        const auto held = model.frame();
        for (const auto& particle : held.particles) {
            check(particle.pulse == 0, "held tones never manufacture extra band onsets");
        }
    }
    check(transferredMotion > 2, "a single driven band visibly transfers momentum to passive particles");
    AudioBands mapping;
    std::array<float, 63> source{};
    source.fill(1);
    const auto full = mapping.sample(source, 48000);
    check(std::all_of(full.begin(), full.end(),
                      [](float value) {
                          return value == 1;
                      }),
          "all 64 fixed frequencies, including both endpoints, remain addressable");
    Model burst(Kind::Vortex);
    Drive shortInput;
    shortInput.frequencies[22] = .8f;
    burst.drive(shortInput);
    burst.drive({});
    burst.advance(1. / 120);
    check(burst.frame().particles[22].pulse > .8f,
          "a queued short onset survives a following release before the next physics step");
    for (const double frequency : {80., 1000., 3000.}) {
        size_t identity = 0;
        double nearest = 1e9;
        for (size_t i = 0; i < kParticleBands; ++i) {
            const double distance = std::abs(std::log(particleFrequency(i) / frequency));
            if (distance < nearest) {
                identity = i;
                nearest = distance;
            }
        }
        for (const uint32_t rate : {48000u, 16000u}) {
            const double ceiling = std::min(16000., rate * .48);
            for (size_t i = 0; i < source.size(); ++i) {
                const double center = 20 * std::pow(ceiling / 20, (i + .5) / source.size());
                source[i] = float(std::exp(-.5 * std::pow(std::log(center / frequency) / .08, 2)));
            }
            const auto levels = mapping.sample(source, rate);
            const size_t peak = size_t(std::max_element(levels.begin(), levels.end()) - levels.begin());
            check(std::abs(int(peak) - int(identity)) <= 1, "fixed Hz mapping survives a host sample-rate change");
            for (size_t i = 0; i < kParticleBands; ++i) {
                check(particleFrequency(i) <= ceiling || levels[i] == 0, "unavailable frequencies stay silent");
            }
        }
    }
}

void motionPreview(const std::filesystem::path& output) {
    const auto directory = output / "motion";
    std::filesystem::create_directories(directory);
    Model model(Kind::Vortex);
    Renderer renderer;
    beatmachine::AudioMotion audio;
    widgetplugin::Spectrum spectrum;
    AudioBands frequencyBands;
    std::array<float, 63> bands{};
    std::vector<uint8_t> pixels(320 * 400 * 4);
    const CdFrame target{sizeof(target), 320, 400, 1280, pixels.size(), pixels.data(), 2};
    std::ofstream report(directory / "audio.csv");
    report << "frame,beat,visual_pulse,mean_radius_px,particle_hits,wall_hits\n";
    for (int i = 0; i < 120; ++i) {
        // Three staggered frequency groups exercise independent motion through
        // the same envelope and fixed-Hz mapping used by the production instance.
        const double age = (i % 15) / 30.;
        bands.fill(0);
        for (size_t band = 4; band < 15; ++band) {
            bands[band] = float(.32 * std::exp(-age / .045));
        }
        for (size_t band = 28; band < 35; ++band) {
            bands[band] = float(.27 * std::exp(-((i + 10) % 15) / 30. / .06));
        }
        for (size_t band = 49; band < 58; ++band) {
            bands[band] = float(.22 * std::exp(-((i + 5) % 15) / 30. / .03));
        }
        audio.feed(bands, 48000);
        audio.advance(1. / 30, false, 1.8);
        spectrum.feed(bands.data(), uint32_t(bands.size()));
        spectrum.advance(1.f / 30, false, 1.8, 170);
        const auto& value = audio.signal();
        Drive drive;
        drive.energy = float(std::max({value.bass, value.middle, value.high}));
        drive.strength = float(value.strength);
        drive.beat = value.beat;
        drive.frequencies = frequencyBands.sample(spectrum.level, 48000);
        model.drive(drive);
        model.advance(1. / 30);
        const auto frame = model.frame();
        containment(frame, Kind::Vortex);
        check(renderer.render(Kind::Vortex, frame, target), "motion preview uses the production renderer");
        check(renderer.save((directory / (std::to_wstring(i) + L".png")).wstring(), target),
              "save controlled rhythm preview");
        report << i << ',' << value.beat << ',' << frame.beatPulse << ',' << meanRadius(frame) << ','
               << frame.particleHits << ',' << frame.wallHits << '\n';
    }
    check(audio.signal().beat == 8, "each controlled bass onset produces exactly one beat at 120 BPM");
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
    cdsdk::BackgroundReferenceHost background{cdsdk::BackgroundReferenceHost::Mode::Deterministic};
    std::map<uint64_t, Audio> audio;
    std::map<uint64_t, Timer> timers;
    std::set<uint64_t> status;
    uint64_t token = 0, now = 1000, redraws = 0;
    Host();
    static CdResult CD_CALL query(void*, const char*, uint32_t, void*, uint32_t);
    void step(float volume, int band = -1);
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

CdResult CD_CALL Host::query(void* context, const char* id, uint32_t version, void* value, uint32_t size) {
    if (version != 1) {
        return CD_ERROR_VERSION;
    }
    if (!std::strcmp(id, CD_SERVICE_BACKGROUND) && size >= sizeof(CdBackgroundApi)) {
        *static_cast<CdBackgroundApi*>(value) = static_cast<Host*>(context)->background.api();
        return CD_OK;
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

void Host::step(float volume, int band) {
    now += 33;
    std::array<float, 63> bands;
    bands.fill(volume);
    if (band >= 0) {
        bands.fill(0);
        bands[size_t(band)] = volume;
    }
    const auto watches = audio;
    for (const auto& [id, subscription] : watches) {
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
    background.tick(double(now) / 1000);
    if (background.takeChanged()) {
        ++redraws;
    }
}

void desktopFftDelivery(const std::filesystem::path& directory) {
    std::ofstream report(directory / "desktop-fft-delivery.csv");
    report << "source_band,fft_sample_rate,changed_particle_pixels\n";
    for (const int band : {-1, 0}) {
        Host host;
        {
            const CdCreateContext context{sizeof(context),
                                          1,
                                          "com.cyberdesktop.music.particle-vortex.2x2",
                                          "test",
                                          "",
                                          &host.api.input.media.base,
                                          &host};
            Instance instance(context);
            std::vector<uint8_t> pixels(160 * 200 * 4), earlier;
            const CdFrame frame{sizeof(frame), 160, 200, 640, pixels.size(), pixels.data(), 1};
            for (int i = 0; i < 180; ++i) {
                host.step(0);
                check(instance.render(frame) == CD_OK, "settle the production instance before audio");
            }
            check(!host.background.active(), "initial particles are fully at rest");
            host.step(.25f, band);
            check(!host.timers.empty(), "a fresh FFT frame starts updates, including isolated sub-30Hz audio");
            for (int i = 0; i < 150; ++i) {
                host.step(.25f, band);
                check(instance.render(frame) == CD_OK, "render the actual FFT callback/update/background path");
                if (i == 90) {
                    earlier = pixels;
                }
            }
            unsigned changed = 0;
            for (int y = 6; y < 194; ++y) {
                for (int x = 6; x < 154; ++x) {
                    // Exclude the center pulse: this must prove that particles,
                    // rather than the shared beat decoration, really move.
                    if (std::hypot(x - 80, y - 100) <= (band < 0 ? 42 : 12)) {
                        continue;
                    }
                    const size_t offset = (size_t(y) * 160 + size_t(x)) * 4;
                    for (size_t channel = 0; channel < 3; ++channel) {
                        if (std::abs(int(pixels[offset + channel]) - int(earlier[offset + channel])) > 15) {
                            ++changed;
                            break;
                        }
                    }
                }
            }
            report << band << ",0," << changed << std::endl;
            check(changed > 20, "particles visibly move after settling when desktop FFT reports sampleRate=0");
        }
        host.background.tick(double(host.now) / 1000 + .1);
        check(host.background.retire(), "desktop FFT fixture disposes its worker");
    }
}

void lifecycle() {
    for (const auto* id :
         {"com.cyberdesktop.music.particle-bounce.4x2", "com.cyberdesktop.music.particle-vortex.2x2"}) {
        Host host;
        {
            const CdCreateContext context{sizeof(context), 1, id, "test", "", &host.api.input.media.base, &host};
            Instance instance(context);
            std::vector<uint8_t> pixels(320 * 200 * 4);
            const CdFrame frame{sizeof(frame), 320, 200, 1280, pixels.size(), pixels.data(), 1};
            for (int i = 0; i < 120; ++i) {
                host.step(i % 16 < 3 ? .8f : .08f);
                check(instance.render(frame) == CD_OK, "background frame consumed by UI renderer");
            }
            const auto moving = instance.physicsCounters()[0];
            check(moving > 100, "physics progresses from the host background lane");
            instance.setPaused(true);
            check(host.audio.empty() && host.status.empty() && host.timers.empty(),
                  "hidden instance releases UI watches");
            host.now += 10000;
            host.background.tick(double(host.now) / 1000);
            check(instance.render(frame) == CD_OK, "paused view retains its last complete snapshot");
            check(instance.physicsCounters()[0] == moving, "hidden physics does not advance");
            instance.setPaused(false);
            for (int i = 0; i < 10; ++i) {
                host.step(.7f);
                instance.render(frame);
            }
            check(instance.physicsCounters()[0] <= moving + 50, "resume excludes hidden catchup time");
            const CdSettingValue reduced{sizeof(reduced), CD_SETTING_TOGGLE, "reduced_motion", 1};
            check(instance.applySettings(&reduced, 1) == CD_OK, "reduce motion accepted");
            check(host.audio.empty() && host.timers.empty(), "reduced motion suspends acquisition and updates");
            const CdSettingValue restore{sizeof(restore), CD_SETTING_TOGGLE, "reduced_motion", 0};
            check(instance.applySettings(&restore, 1) == CD_OK, "motion restored");
            for (int i = 0; i < 1000; ++i) {
                host.step(0);
                instance.render(frame);
            }
            check(host.timers.empty() && !host.background.active(), "silence drains both audio and physics work");
            const auto stopped = instance.physicsCounters()[0], redraws = host.redraws;
            for (int i = 0; i < 30; ++i) {
                host.step(0);
            }
            check(stopped == instance.physicsCounters()[0] && host.redraws == redraws,
                  "settled silence produces no polling or redraws");
        }
        check(host.audio.empty() && host.status.empty() && host.timers.empty(), "destruction clears subscriptions");
        host.background.tick(double(host.now) / 1000 + .1);
        check(host.background.retire(), "worker retires before module unload");
    }
}

void rendering(const std::filesystem::path& output) {
    std::ofstream report(output / "rendering.csv");
    report << "kind,width,height,dpr,cpu_offscreen_mean_ms\n";
    for (const auto kind : {Kind::Bounce, Kind::Vortex}) {
        Model model(kind);
        for (int i = 0; i < 120; ++i) {
            model.drive(signal(uint64_t(i / 16 + 1)));
            model.advance(1. / 30);
        }
        Renderer renderer;
        for (const auto [cell, dpi] : {std::pair{72, 1.}, std::pair{80, 1.}, std::pair{88, 1.5}}) {
            const uint32_t width = uint32_t(std::lround((kind == Kind::Bounce ? 4 : 2) * cell * dpi));
            const uint32_t height = uint32_t(std::lround(2 * cell * 1.25 * dpi));
            std::vector<uint8_t> pixels(size_t(width) * height * 4);
            const CdFrame target{sizeof(target), width, height, width * 4, pixels.size(), pixels.data(), dpi};
            check(renderer.render(kind, model.frame(), target), "native renderer size/DPI adaptation");
            const auto alpha = [&](uint32_t x, uint32_t y) {
                return pixels[(size_t(y) * width + x) * 4 + 3];
            };
            check(alpha(uint32_t(6 * dpi + 1), height / 2) > 230 &&
                      alpha(width - uint32_t(6 * dpi) - 2, height / 2) > 230 &&
                      alpha(width / 2, uint32_t(6 * dpi + 1)) > 230 &&
                      alpha(width / 2, height - uint32_t(6 * dpi) - 2) > 230,
                  "body insets equal six pixels on every side");
            check(alpha(0, height / 2) < 100 && alpha(width - 1, height / 2) < 100 && alpha(width / 2, 0) < 100 &&
                      alpha(width / 2, height - 1) < 100,
                  "only the shared soft shadow can enter the margin");
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 12; ++i) {
                check(renderer.render(kind, model.frame(), target), "warm render");
            }
            const double ms =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 12;
            report << int(kind) << ',' << width << ',' << height << ',' << dpi << ',' << ms << '\n';
            if (cell == 80) {
                check(renderer.save((output / (kind == Kind::Bounce ? "bounce-4x2.png" : "vortex-2x2.png")).wstring(),
                                    target),
                      "save native plugin preview");
            }
        }
    }
}

cdsdk::WidgetAppearance themeAppearance(Kind kind, const char* theme) {
    if (std::strcmp(theme, "color") == 0) {
        return cdsdk::widgetFullColorPalette(kind == Kind::Bounce ? "com.cyberdesktop.music.particle-bounce.4x2"
                                                                  : "com.cyberdesktop.music.particle-vortex.2x2");
    }
    return cdsdk::widgetThemePalette(std::strcmp(theme, "dark") == 0);
}

std::array<CdSettingValue, 8> paletteValues(const cdsdk::WidgetAppearance& style) {
    return {{{sizeof(CdSettingValue), CD_SETTING_COLOR, "background", style.surface},
             {sizeof(CdSettingValue), CD_SETTING_COLOR, "background_gradient_end", style.gradientEnd},
             {sizeof(CdSettingValue), CD_SETTING_CHOICE, "background_fill", 0, 0, style.gradient ? "linear" : "solid"},
             {sizeof(CdSettingValue), CD_SETTING_INTEGER, "background_gradient_angle", int64_t(style.gradientAngle)},
             {sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", style.foreground},
             {sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary", style.secondary},
             {sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", style.accent},
             {sizeof(CdSettingValue), CD_SETTING_TOGGLE, "show_background", 1}}};
}

void themes(const std::filesystem::path& output) {
    for (const auto kind : {Kind::Bounce, Kind::Vortex}) {
        const auto* name = kind == Kind::Bounce ? "bounce-4x2" : "vortex-2x2";
        const uint32_t width = kind == Kind::Bounce ? 320 : 160;
        Model model(kind);
        for (int i = 0; i < 120; ++i) {
            model.drive(signal(uint64_t(i / 16 + 1)));
            model.advance(1. / 30);
        }
        Renderer renderer;
        std::vector<uint8_t> pixels(size_t(width) * 200 * 4), previous;
        const CdFrame frame{sizeof(frame), width, 200, width * 4, pixels.size(), pixels.data(), 1};
        for (const auto* theme : {"light", "dark", "color"}) {
            renderer.configure(particlePalette(kind, themeAppearance(kind, theme)));
            check(renderer.render(kind, model.frame(), frame),
                  "native theme preview renders the same physics snapshot");
            check(previous.empty() || pixels != previous, "light, dark and color produce distinct appearances");
            check(renderer.save((output / (std::string(name) + "-" + theme + ".png")).wstring(), frame),
                  "save the actual light/dark/color preview");
            previous = pixels;
        }
        Host host;
        {
            const CdCreateContext context{sizeof(context),
                                          1,
                                          kind == Kind::Bounce ? "com.cyberdesktop.music.particle-bounce.4x2"
                                                               : "com.cyberdesktop.music.particle-vortex.2x2",
                                          "test",
                                          "",
                                          &host.api.input.media.base,
                                          &host};
            Instance instance(context);
            for (int i = 0; i < 30; ++i) {
                host.step(.25f);
                instance.render(frame);
            }
            const auto counters = instance.physicsCounters();
            const auto timers = host.timers.size(), audio = host.audio.size();
            for (const auto* theme : {"light", "dark", "color", "light"}) {
                const auto stock = themeAppearance(kind, theme);
                const auto softened = particlePalette(kind, stock);
                const auto values = paletteValues(stock);
                check(instance.applySettings(values.data(), uint32_t(values.size())) == CD_OK,
                      "host default-theme palette applies through real instance settings");
                check(uint32_t(instance.settings.at("foreground").integer) == softened.foreground &&
                          uint32_t(instance.settings.at("secondary").integer) == softened.secondary &&
                          uint32_t(instance.settings.at("accent").integer) == softened.accent &&
                          softened.foreground != stock.foreground && softened.secondary != stock.secondary,
                      "old and newly added stock palettes use the same soft colors in settings and rendering");
                check(instance.render(frame) == CD_OK, "theme changes refresh the current instance immediately");
            }
            check(counters == instance.physicsCounters() && timers == host.timers.size() && audio == host.audio.size(),
                  "theme changes retain physics state and audio/timer subscriptions");
            const auto changed = [&](const CdSettingValue& value) {
                previous = pixels;
                check(instance.applySettings(&value, 1) == CD_OK && instance.render(frame) == CD_OK,
                      "custom color setting applies to the live renderer");
                if (pixels == previous) {
                    throw std::runtime_error(std::string("appearance setting did not change visible pixels: ") +
                                             value.id);
                }
            };
            changed({sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", 0x18BE73FF});
            changed({sizeof(CdSettingValue), CD_SETTING_TOGGLE, "ball_shading", 0});
            const auto countColor = [&](uint32_t rgba) {
                unsigned result = 0;
                for (size_t i = 0; i < pixels.size(); i += 4) {
                    result += pixels[i] == uint8_t(rgba >> 24) && pixels[i + 1] == uint8_t(rgba >> 16) &&
                                      pixels[i + 2] == uint8_t(rgba >> 8) && pixels[i + 3] == uint8_t(rgba)
                                  ? 1u
                                  : 0u;
                }
                return result;
            };
            check(countColor(0x18BE73FF) > 50, "solid ball color uses the exact selected RGB");
            changed({sizeof(CdSettingValue), CD_SETTING_COLOR, "accent", 0xFF7733FF});
            check(countColor(0xFF7733FF) > 50 && countColor(0x18BE73FF) == 0,
                  "warm cached sprites discard old colors immediately");
            changed({sizeof(CdSettingValue), CD_SETTING_COLOR, "secondary", 0xB87523FF});
            changed({sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", 0x202226FF});
            check(instance.settings.at("foreground").integer == 0x202226FF,
                  "an explicit custom color is preserved rather than treated as a complete stock preset");
            changed({sizeof(CdSettingValue), CD_SETTING_COLOR, "foreground", 0xCB54B7FF});
            changed({sizeof(CdSettingValue), CD_SETTING_COLOR, "background", 0x151922FF});
            check(renderer.save((output / (std::string(name) + "-custom.png")).wstring(), frame),
                  "save the live instance custom-color result");
            changed({sizeof(CdSettingValue), CD_SETTING_TOGGLE, "show_shadow", 0});
            changed({sizeof(CdSettingValue), CD_SETTING_INTEGER, "background_corner_radius", 0});
            changed({sizeof(CdSettingValue), CD_SETTING_CHOICE, "background_fill", 0, 0, "linear"});
            changed({sizeof(CdSettingValue), CD_SETTING_COLOR, "background_gradient_end", 0x46508FFF});
            changed({sizeof(CdSettingValue), CD_SETTING_INTEGER, "background_gradient_angle", 0});
            changed({sizeof(CdSettingValue), CD_SETTING_TOGGLE, "show_background", 0});
            check(pixels[(size_t(100) * width + 10) * 4 + 3] == 0, "disabling the background also removes its shadow");
        }
        host.background.tick(double(host.now) / 1000 + .1);
        check(host.background.retire(), "theme fixture retires the original worker safely");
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

void gpuRendering(const std::filesystem::path& output) {
    cybercanvas::ComPtr<ID3D11Device> device;
    cybercanvas::ComPtr<ID3D11DeviceContext> context;
    cybercanvas::require(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                           nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
    std::ofstream report(output / "gpu.csv");
    report << "kind,theme,width,height,cpu_submission_mean_ms,pixel_copy_bytes,sprite_batches,sprite_instances\n";
    for (const auto kind : {Kind::Bounce, Kind::Vortex}) {
        GpuHost host;
        Renderer renderer;
        const CdCreateContext create{sizeof(create), 1, "gpu-test", "test", "", &host.api.input.media.base, &host};
        renderer.bind(create);
        cybercanvas::GpuSurface surface;
        Model model(kind);
        model.drive(signal());
        model.advance(.1);
        for (const double dpi : {1., 1.5}) {
            const uint32_t width = uint32_t((kind == Kind::Bounce ? 320 : 160) * dpi);
            const uint32_t height = uint32_t(200 * dpi);
            const CdFrame frame{sizeof(frame), width, height, width * 4, 0, nullptr, dpi};
            const auto draw = [&](ID2D1RenderTarget* target, bool scope) {
                host.target = target;
                host.scope = scope;
                const bool result = renderer.render(kind, model.frame(), frame);
                host.target.Reset();
                return result;
            };
            for (const auto* theme : {"light", "dark", "color"}) {
                renderer.configure(particlePalette(kind, themeAppearance(kind, theme)));
                check(surface.render(device.Get(), context.Get(), width, height, dpi, draw) != nullptr,
                      "GPU-only main frame initializes without CPU scratch");
                host.copies = host.batches = host.instances = 0;
                const auto start = std::chrono::steady_clock::now();
                for (int i = 0; i < 30; ++i) {
                    model.advance(1. / 30);
                    check(surface.render(device.Get(), context.Get(), width, height, dpi, draw) != nullptr,
                          "native GPU rendering after resize/DPI switch");
                }
                const double ms =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 30;
                check(host.copies == 0 && host.batches == 30 && host.instances == 30 * model.frame().count,
                      "one bounded particle sprite batch per frame and no CPU pixel uploads");
                report << int(kind) << ',' << theme << ',' << width << ',' << height << ',' << ms << ',' << host.copies
                       << ',' << host.batches << ',' << host.instances << '\n';
            }
        }
    }
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc != 2 && argc != 3) {
            return 1;
        }
        const std::filesystem::path output(argv[1]);
        std::filesystem::create_directories(output);
        if (argc == 3 && std::wstring(argv[2]) == L"--motion") {
            motionPreview(output);
            return 0;
        }
        physics(output);
        windmills(output);
        rhythm(output);
        desktopFftDelivery(output);
        lifecycle();
        rendering(output);
        themes(output);
        gpuRendering(output);
        std::cout << "PASS: fixed-frequency Box2D particles; real particle/wall hit events; desktop FFT delivery, "
                     "silence, background lifecycle, size/DPI and 6px margins.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
