#include <CyberCanvas/GpuInterop.h>
#include <CyberCanvas/Native.h>
#include <CyberCanvas/Physics2D.h>
#include <Windows.h>
#include <d3d11.h>
#include <psapi.h>
#include <sdk/Appearance.h>
#include <sdk/cpp/BackgroundReference.h>
#include <sdk/services/DataServices.h>
#include <sdk/services/Environment.h>
#include <sdk/services/GpuPass.h>
#include <sdk/services/RenderOutput.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "plugins/beat-machine/AudioMotion.h"
#include "plugins/particle-fountains/AudioResponse.h"
#include "plugins/particle-fountains/Choreography.h"
#include "plugins/particle-fountains/GpuParticles.h"
#include "plugins/particle-fountains/Instance.h"
#include "plugins/particle-fountains/Model.h"
#include "plugins/particle-fountains/Renderer.h"

namespace {
using namespace fountains;
constexpr Kind kKinds[]{Kind::Cluster,   Kind::Weave,       Kind::Chase,     Kind::Radiant,
                        Kind::ChaseWide, Kind::ClusterWide, Kind::WeaveWide, Kind::ChaseUltraWide};

cdsdk::WidgetAppearance appearance(Kind kind, const std::string& theme);

void check(bool value, const char* message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}

void choreography(const std::filesystem::path& output) {
    std::ofstream report(output / "choreography.csv");
    report << "kind,nozzle,target_span_px,angle_span_degrees,launch_speed_span_px_s\n";
    for (const auto kind : kKinds) {
        for (size_t nozzle = 0; nozzle < nozzleCount(kind); ++nozzle) {
            double minX = sceneWidth(kind), maxX = 0, minAngle = 90, maxAngle = -90, minSpeed = 1000, maxSpeed = 0;
            auto previous = nozzlePose(kind, nozzle, 0, true);
            const auto fixed = nozzlePose(kind, nozzle, 0, false);
            for (int tick = 0; tick <= 960; ++tick) {
                const auto pose = nozzlePose(kind, nozzle, tick / 60., true);
                const double angle =
                    std::atan((pose.target - pose.source) / (4 * pose.height)) * 180 / 3.141592653589793;
                const double speed = std::sqrt(360 * pose.height) / std::cos(angle * 3.141592653589793 / 180);
                check(pose.height >= 30 && pose.height <= 168 && pose.target >= 24 &&
                          pose.target <= sceneWidth(kind) - 24 && pose.flow >= .65 &&
                          std::abs(pose.target - previous.target) < 4 && std::abs(pose.height - previous.height) < 4,
                      "bounded smooth nozzle choreography never closes a jet or teleports its direction");
                check(nozzlePose(kind, nozzle, tick / 60., false).target == fixed.target,
                      "choreography can be disabled independently of music reaction");
                minX = std::min(minX, pose.target);
                maxX = std::max(maxX, pose.target);
                minAngle = std::min(minAngle, angle);
                maxAngle = std::max(maxAngle, angle);
                minSpeed = std::min(minSpeed, speed);
                maxSpeed = std::max(maxSpeed, speed);
                previous = pose;
            }
            if (nozzle >= nozzleCount(kind) - mainNozzleCount(kind)) {
                // Wide compositions have a central vertical crown. Its pressure
                // breathes while its axis must stay locked to the midpoint.
                check(minX == sceneWidth(kind) / 2 && maxX == minX && minAngle == 0 && maxAngle == 0 &&
                          maxSpeed - minSpeed > 2,
                      "main fountain stays vertical and changes its launch pressure");
            } else {
                check(maxX - minX > 25 && maxAngle - minAngle > 1 && maxSpeed - minSpeed > 10,
                      "sweeping nozzle changes range, actual launch angle and force across its phrase");
            }
            report << int(kind) << ',' << nozzle << ',' << maxX - minX << ',' << maxAngle - minAngle << ','
                   << maxSpeed - minSpeed << '\n';
        }
    }
    PhraseClock clock;
    double previous = 0;
    for (int tick = 0; tick < 1440; ++tick) {
        if (tick % 36 == 0) {
            clock.beat(tick / 60.);
            clock.beat(tick / 60. + .05);
        }
        clock.advance(1. / 60, 1, true);
        check(clock.phase() > previous && clock.phase() - previous < .06,
              "tempo synchronization preserves continuous forward nozzle movement");
        previous = clock.phase();
    }
    check(std::abs(clock.tempo() - 100) < .1, "tempo follows regular musical beats and rejects duplicate onsets");
    clock.resetInput();
    for (int tick = 0; tick < 360; ++tick) {
        clock.advance(1. / 60, 1, false);
    }
    check(std::abs(clock.tempo() - 120) < .1, "music loss returns smoothly to a running automatic phrase");
}

void randomizedChoreography(const std::filesystem::path& output) {
    std::ofstream report(output / "random-choreography.csv");
    report << "kind,changes,distinct_patterns,max_target_step_px,different_seed_mean_delta_px,cpu_step_mean_ms\n";
    for (const auto kind : kKinds) {
        Choreographer first(kind, 7129), replay(kind, 7129), other(kind, 9713), disabled(kind, 7129);
        std::array<NozzlePose, kMaximumNozzles> previous{};
        std::array<uint32_t, 3> recent{8, 8, 8};
        std::set<uint32_t> patterns;
        double maximumStep = 0, different = 0;
        uint64_t changes = 0;
        const auto start = std::chrono::steady_clock::now();
        constexpr int ticks = 30720;
        for (int tick = 0; tick <= ticks; ++tick) {
            const double beats = tick / 60.;
            first.advance(beats, true);
            replay.advance(beats, true);
            other.advance(beats, true);
            disabled.advance(beats, false);
            if (!tick || first.changes() != changes) {
                const auto pattern = first.pattern();
                check(std::find(recent.begin(), recent.end(), pattern) == recent.end(),
                      "the three most recent movement patterns cannot immediately repeat");
                recent[2] = recent[1];
                recent[1] = recent[0];
                recent[0] = pattern;
                patterns.insert(pattern);
                changes = first.changes();
            }
            for (size_t i = 0; i < nozzleCount(kind); ++i) {
                const auto& pose = first.pose(i);
                const auto& same = replay.pose(i);
                check(pose.source == nozzleSource(kind, i) && pose.target >= 24 &&
                          pose.target <= sceneWidth(kind) - 24 && pose.height >= 32 && pose.height <= 168 &&
                          pose.flow >= .65 && pose.flow <= 1,
                      "random choreography preserves the complete nozzle and motion envelope");
                check(pose.target == same.target && pose.height == same.height,
                      "a supplied seed reproduces randomized choreography for verification");
                const auto regular = nozzlePose(kind, i, beats, true);
                check(disabled.pose(i).target == regular.target && disabled.pose(i).height == regular.height,
                      "disabling random choreography retains the regular program");
                if (tick) {
                    maximumStep = std::max(maximumStep, std::abs(pose.target - previous[i].target));
                    check(std::abs(pose.target - previous[i].target) < sceneWidth(kind) * .03 &&
                              std::abs(pose.height - previous[i].height) < 5,
                          "phrase transitions are continuous without jumps or nozzle flicker");
                }
                previous[i] = pose;
                different += std::abs(pose.target - other.pose(i).target);
            }
        }
        different /= double(ticks + 1) * nozzleCount(kind);
        check(patterns.size() == 8 && changes >= 30 && different > 5,
              "all eight movement families occur and different instances visibly diverge");
        report << int(kind) << ',' << changes << ',' << patterns.size() << ',' << maximumStep << ',' << different << ','
               << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() /
                      (ticks + 1) / 4
               << '\n';
    }

    std::array<std::unique_ptr<Model>, 4> models;
    for (size_t i = 0; i < models.size(); ++i) {
        models[i] = std::make_unique<Model>(
            kKinds[i], Configuration{.count = defaultParticleCount(kKinds[i]), .musicReactive = 0}, true);
    }
    const auto start = std::chrono::steady_clock::now();
    for (int tick = 0; tick < 90; ++tick) {
        for (const auto& model : models) {
            model->advance(1. / 30);
        }
    }
    std::ofstream concurrent(output / "random-four-scenes.txt");
    concurrent << "Four simultaneous randomized worlds: 18900 particles; combined CPU model update mean ms="
               << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 90
               << '\n';
}

void motionPreviews(const std::filesystem::path& output, int frames = 192, bool wideOnly = false) {
    for (const auto kind : kKinds) {
        if (wideOnly && kind != Kind::ChaseWide) {
            continue;
        }
        const auto directory = output / "motion" / folder(kind);
        std::filesystem::create_directories(directory);
        Model model(kind, {.count = defaultParticleCount(kind), .musicReactive = 0});
        Renderer renderer;
        renderer.configure(appearance(kind, "dark"), true);
        const auto width = uint32_t(sceneWidth(kind) * 1.5);
        std::vector<uint8_t> pixels(size_t(width) * 300 * 4);
        CdFrame frame{sizeof(frame), width, 300, width * 4, uint64_t(pixels.size()), pixels.data(), 1.5};
        std::ofstream phrases(directory / "phrases.csv");
        phrases << "frame,pattern,changes\n";
        for (int tick = 0; tick < frames; ++tick) {
            for (int step = 0; step < 5; ++step) {
                model.advance(1. / 60);
            }
            check(renderer.render(kind, model.frame(), frame, {}), "render actual choreographed physics frame");
            check(renderer.save((directory / (std::to_string(1000 + tick) + ".png")).wstring(), frame),
                  "save choreographed physics frame");
            phrases << tick << ',' << model.frame().choreographyPattern << ',' << model.frame().choreographyChanges
                    << '\n';
        }
    }
}

void containment(const Frame& frame) {
    check(frame.count >= 400 && frame.count <= kMaximumParticles, "bounded particle count");
    for (size_t i = 0; i < frame.count; ++i) {
        const auto& particle = frame.particles[i];
        check(std::isfinite(particle.x) && std::isfinite(particle.y) && particle.opacity >= 0,
              "finite visible particles");
        const bool contained = particle.x - particle.radius >= 6 && particle.x + particle.radius <= frame.width - 6 &&
                               particle.y - particle.radius >= 6 && particle.y + particle.radius <= 194;
        if (!contained) {
            std::cerr << "particle bounds width=" << frame.width << " index=" << i << " x=" << particle.x
                      << " y=" << particle.y << " radius=" << particle.radius << " opacity=" << particle.opacity
                      << '\n';
        }
        check(contained, "complete particle envelope retains four independent 6px margins");
    }
}

void fixedRate(const std::filesystem::path& output) {
    std::ofstream report(output / "fixed-rate.csv");
    report << "kind,speed,display_fps,steps,trajectory_error_px\n";
    for (const auto kind : kKinds) {
        for (const float speed : {.5f, 1.f, 3.f}) {
            Frame reference;
            for (const int fps : {30, 60, 144}) {
                Model model(kind, {.count = 400, .speed = speed, .musicReactive = 0});
                for (int tick = 0; tick < fps * 2; ++tick) {
                    model.advance(1. / fps);
                    containment(model.frame());
                }
                const auto& frame = model.frame();
                check(frame.steps == uint64_t(100 * speed),
                      "Fountains solve 50 fixed steps per simulation second independently of display FPS");
                double error = 0;
                if (reference.particles.empty()) {
                    reference = frame;
                } else {
                    for (size_t i = 0; i < frame.count; ++i) {
                        error = std::max(error, std::hypot(double(reference.particles[i].x) - frame.particles[i].x,
                                                           double(reference.particles[i].y) - frame.particles[i].y));
                    }
                    check(error == 0 && reference.visible == frame.visible && reference.recycled == frame.recycled,
                          "Display FPS changes preserve fixed-step positions, visibility and recycling");
                }
                report << int(kind) << ',' << speed << ',' << fps << ',' << frame.steps << ',' << error << '\n';
            }
        }
    }
    Model model(Kind::Cluster, {.count = 400});
    model.advance(.1);
    check(model.frame().steps == 5, "A 100ms update solves five steps at 50Hz");
    model.suspend();
    model.advance(0);
    check(model.frame().steps == 5, "Resuming does not catch up paused wall time");
    model.advance(10);
    check(model.frame().steps == 10, "Long stalls retain the existing bounded catch-up policy");
}

void timingBreakdown(const std::filesystem::path& output, uint32_t partitionBodies = Configuration{}.partitionBodies) {
    std::ofstream report(output / "timing-breakdown.csv");
    report << "kind,particles,model_mean_ms,physics_mean_ms,other_model_mean_ms,publication_mean_ms,model_max_ms,"
              "private_bytes,"
              "box2d_reported_bytes\n";
    for (const auto kind : kKinds) {
        Model model(kind, {.count = defaultParticleCount(kind), .partitionBodies = partitionBodies}, true);
        for (int tick = 0; tick < 120; ++tick) {
            model.advance(1. / 60);
        }
        const auto publicationStart = model.publicationNanoseconds();
        const auto physicsStart = model.frame().physicsNs;
        double total = 0, maximum = 0;
        for (int tick = 0; tick < 300; ++tick) {
            if (tick % 2 == 0) {
                Drive drive;
                drive.bands.fill(.6f);
                drive.energy = drive.strength = .6f;
                drive.beat = uint64_t(tick / 30 + 1);
                model.drive(drive);
            }
            const auto started = std::chrono::steady_clock::now();
            model.advance(1. / 60);
            const double elapsed =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            total += elapsed;
            maximum = std::max(maximum, elapsed);
        }
        const double native = double(model.frame().physicsNs - physicsStart) / 300e6;
        PROCESS_MEMORY_COUNTERS_EX memory{};
        if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),
                                  sizeof(memory))) {
            throw std::runtime_error("Cannot sample partition private memory");
        }
        report << int(kind) << ',' << defaultParticleCount(kind) << ',' << total / 300 << ',' << native << ','
               << total / 300 - native << ',' << double(model.publicationNanoseconds() - publicationStart) / 300e6
               << ',' << maximum << ',' << memory.PrivateUsage << ',' << cybercanvas::physics::allocatedBytes() << '\n';
    }
}

auto frameValues(const Frame& f) {
    return std::tie(f.count, f.visible, f.width, f.steps, f.physicsNs, f.maximumPhysicsNs, f.recycled, f.beats,
                    f.energy, f.pulse, f.accentMean, f.accented, f.onsets, f.choreographyChanges, f.choreographyPattern,
                    f.lightPhase, f.interpolation, f.motionSpeed, f.sampleMonotonicNs, f.active);
}

auto particleValues(const Particle& p) {
    return std::tie(p.x, p.y, p.radius, p.opacity, p.landingAge, p.frequencyHz, p.spectrum, p.accent, p.deltaX256,
                    p.deltaY256);
}

void repeatedAudio(const std::filesystem::path& output) {
    Model repeated(Kind::Cluster), reference(Kind::Cluster);
    Drive packet;
    packet.rawValid = 1;
    packet.energy = packet.strength = .65f;
    packet.rawBands.fill(.55f);
    packet.rawBands.back() = 0;
    double heldUs = 0, referenceUs = 0;
    const auto send = [](Model& model, const Drive& input) {
        const auto start = std::chrono::steady_clock::now();
        model.drive(input);
        return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
    };
    for (unsigned tick = 0; tick < 180; ++tick) {
        // Identical raw bins can accompany changing smoothed levels and new beats.
        packet.bands.fill(float(tick % 15) / 16);
        packet.beat = tick / 20 + 1;
        packet.sampleRate = tick < 60 ? 48000 : 22050;
        if (tick == 90) {
            repeated.suspend();
            reference.suspend();
        }
        auto normalized = packet;
        // A negative final bin clamps to zero but forces fresh onset evaluation.
        normalized.rawBands.back() = -.01f;
        heldUs += send(repeated, packet);
        referenceUs += send(reference, normalized);
        repeated.advance(1. / 50);
        reference.advance(1. / 50);
        const auto& a = repeated.frame();
        const auto& b = reference.frame();
        check(a.beats == b.beats && a.onsets == b.onsets && a.count == b.count, "repeated FFT retains beat events");
        for (size_t i = 0; i < a.count; ++i) {
            check(particleValues(a.particles[i]) == particleValues(b.particles[i]),
                  "repeated FFT retains all particle values");
        }
    }
    std::ofstream results(output / "repeated-audio.csv");
    results << "frames,full_drive_us,held_drive_us\n180," << referenceUs / 180 << ',' << heldUs / 180 << '\n';
}

// Compare runs from the same toolchain. Particle contains no padding. Timing
// fields are excluded because they intentionally vary between measurements.
void replaySignatures(const std::filesystem::path& output) {
    static_assert(sizeof(Particle) == 8 * sizeof(float) + 2 * sizeof(int16_t));
    std::ofstream report(output / "replay.csv");
    report << "kind,tick,count,visible,recycled,beats,onsets,particles\n";
    for (unsigned id = 0; id <= unsigned(Kind::Spectrum); ++id) {
        const auto kind = Kind(id);
        Configuration config{.count = defaultParticleCount(kind)};
        Model model(kind, config);
        for (unsigned tick = 0; tick < 150; ++tick) {
            if (tick == 70) {
                model.suspend();
            }
            Drive drive;
            drive.sampleRate = tick < 80 ? 48000 : 22050;
            drive.energy = drive.strength = tick % 50 < 35 ? .65f : 0.f;
            drive.beat = 1 + tick / 15;
            for (size_t band = 0; band < drive.bands.size(); ++band) {
                drive.bands[band] = drive.energy * float((band + tick) % 11) / 10;
            }
            model.drive(drive);
            model.advance(tick % 2 ? 1. / 60 : 1. / 30);
            const auto& frame = model.frame();
            const std::string_view bytes(reinterpret_cast<const char*>(frame.particles.data()),
                                         frame.count * sizeof(Particle));
            report << id << ',' << tick << ',' << frame.count << ',' << frame.visible << ',' << frame.recycled << ','
                   << frame.beats << ',' << frame.onsets << ',' << std::hash<std::string_view>{}(bytes) << '\n';
        }
    }
    report.flush();
    check(report.good(), "Cannot write replay signatures");
}

void batchedAdvanceBenchmark(const std::filesystem::path& output) {
    std::ofstream report(output / "batched-advance.csv");
    report << "kind,particles,two_callbacks_ms,batched_callback_ms,trajectory_error_px,state_mismatches\n";
    for (const auto kind : kKinds) {
        Configuration options{.count = defaultParticleCount(kind)};
        Model separate(kind, options), batched(kind, options);
        double oldMs = 0, newMs = 0, error = 0;
        size_t mismatches = 0;
        for (int tick = 0; tick < 300; ++tick) {
            if (tick == 60 || tick == 120 || tick == 210) {
                options.speed = tick == 60 ? .5f : tick == 120 ? 3.f : 1.f;
                separate.configure(options);
                batched.configure(options);
            }
            if (tick == 180) {
                separate.suspend();
                batched.suspend();
            }
            Drive drive;
            drive.bands.fill(tick % 60 < 30 ? .6f : .08f);
            drive.energy = drive.strength = drive.bands[0];
            drive.beat = uint64_t(tick / 30 + 1);
            separate.drive(drive);
            batched.drive(drive);
            const auto start = std::chrono::steady_clock::now();
            separate.advance(1. / 60);
            separate.advance(1. / 60);
            const auto middle = std::chrono::steady_clock::now();
            batched.advance(1. / 30);
            const auto finish = std::chrono::steady_clock::now();
            if (tick >= 30) {
                oldMs += std::chrono::duration<double, std::milli>(middle - start).count();
                newMs += std::chrono::duration<double, std::milli>(finish - middle).count();
            }
            const auto& a = separate.frame();
            const auto& b = batched.frame();
            check(a.steps == b.steps && a.beats == b.beats && a.visible == b.visible && a.recycled == b.recycled,
                  "Batched advancement changed fixed steps, beats, visibility or recycling");
            containment(b);
            for (size_t i = 0; i < a.count; ++i) {
                error = std::max(error, std::hypot(double(a.particles[i].x) - b.particles[i].x,
                                                   double(a.particles[i].y) - b.particles[i].y));
                mismatches += particleValues(a.particles[i]) != particleValues(b.particles[i]);
            }
        }
        report << int(kind) << ',' << options.count << ',' << oldMs / 270 << ',' << newMs / 270 << ',' << error << ','
               << mismatches << '\n';
        report.flush();
        check(error == 0 && mismatches == 0, "Batched advancement changed particle state or music accents");
    }
}

void snapshotViewBenchmark(const std::filesystem::path& output) {
    std::ofstream report(output / "snapshot-view.csv");
    report << "particles,copy_mean_ms,view_mean_ms,avoided_ui_copy_bytes\n";
    for (const uint32_t count : {400u, 7200u, kMaximumParticles}) {
        Model model(Kind::Cluster, {.count = count});
        model.advance(1. / 30);
        const auto size = frameSnapshotBytes(count);
        std::vector<std::max_align_t> storage((size + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
        const std::span bytes{reinterpret_cast<std::byte*>(storage.data()), size};
        const FrameHeader header = model.frame();
        std::memcpy(bytes.data(), &header, sizeof(header));
        std::memcpy(bytes.data() + sizeof(header), model.frame().particles.data(), count * sizeof(Particle));
        Frame copy;
        FrameView view;
        check(readFrameSnapshot(bytes, count, copy) && readFrameView(bytes, count, view), "Valid snapshot decoded");
        check(reinterpret_cast<const std::byte*>(view.particles.data()) == bytes.data() + sizeof(header),
              "Snapshot view borrows the lease without copying particles");
        for (size_t i = 0; i < count; ++i) {
            check(particleValues(copy.particles[i]) == particleValues(view.particles[i]),
                  "Snapshot view changed particle data");
        }
        check(!readFrameView(bytes.first(size - 1), count, view), "Truncated snapshot view rejected");
        std::vector<std::byte> unaligned(size + 1);
        std::memcpy(unaligned.data() + 1, bytes.data(), size);
        check(!readFrameView(std::span(unaligned).subspan(1), count, view), "Unaligned snapshot view rejected");
        check(readFrameSnapshot(std::span(unaligned).subspan(1), count, copy), "Copy decoder accepts unaligned bytes");
        check(readFrameView(bytes, count, view), "View restored after invalid input");
        Renderer renderer;
        renderer.configure(appearance(Kind::Cluster, "light"), true);
        std::vector<uint8_t> pixels(320 * 200 * 4);
        const CdFrame frame{sizeof(frame), 320, 200, 1280, uint64_t(pixels.size()), pixels.data(), 1};
        check(renderer.render(Kind::Cluster, copy, frame, {}), "Copied snapshot renders");
        const auto expected = pixels;
        check(renderer.render(Kind::Cluster, view, frame, {}) && pixels == expected,
              "Borrowed snapshot produces identical pixels");
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 1000; ++i) {
            check(readFrameSnapshot(bytes, count, copy), "Copy snapshot benchmark");
        }
        const auto middle = std::chrono::steady_clock::now();
        for (int i = 0; i < 1000; ++i) {
            check(readFrameView(bytes, count, view), "View snapshot benchmark");
        }
        const auto end = std::chrono::steady_clock::now();
        report << count << ',' << std::chrono::duration<double, std::milli>(middle - start).count() / 1000 << ','
               << std::chrono::duration<double, std::milli>(end - middle).count() / 1000 << ','
               << count * sizeof(Particle) << '\n';
    }
}

void memoryProfile(const std::filesystem::path& output) {
    std::ofstream report(output / "native-memory.csv");
    report << "particles,cycle,baseline_native_bytes,active_native_bytes,after_native_bytes\n";
    const auto baseline = cybercanvas::physics::allocatedBytes();
    for (const uint32_t count : {7200u, kMaximumParticles}) {
        for (int cycle = 0; cycle < 3; ++cycle) {
            uint64_t active = 0;
            {
                Model model(Kind::Cluster, {.count = count});
                for (int tick = 0; tick < 60; ++tick) {
                    model.advance(1. / 30);
                }
                active = cybercanvas::physics::allocatedBytes();
                check(active > baseline, "Native memory accounting reports live worlds");
            }
            const auto after = cybercanvas::physics::allocatedBytes();
            report << count << ',' << cycle << ',' << baseline << ',' << active << ',' << after << '\n';
            report.flush();
            check(after == baseline, "Destroyed fountain retained native Box2D allocations");
        }
    }
}

void sleepingPoolBenchmark(const std::filesystem::path& output) {
    std::ofstream report(output / "sleeping-pool.csv");
    report << "kind,particles,disabled_mean_ms,sleeping_mean_ms,trajectory_error_px,state_mismatches\n";
    for (const auto kind : kKinds) {
        Configuration options{.count = defaultParticleCount(kind), .disableParked = 1};
        Model disabled(kind, options);
        options.disableParked = 0;
        Model sleeping(kind, options);
        double disabledMs = 0, sleepingMs = 0, error = 0;
        size_t mismatches = 0;
        for (int tick = 0; tick < 420; ++tick) {
            Drive drive;
            drive.bands.fill(tick % 60 < 30 ? .6f : .08f);
            drive.energy = drive.strength = drive.bands[0];
            drive.beat = uint64_t(tick / 30 + 1);
            disabled.drive(drive);
            sleeping.drive(drive);
            const auto advance = [&](Model& model, double& total) {
                const auto start = std::chrono::steady_clock::now();
                model.advance(1. / 60);
                if (tick >= 120) {
                    total +=
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                }
            };
            if (tick % 2) {
                advance(disabled, disabledMs);
                advance(sleeping, sleepingMs);
            } else {
                advance(sleeping, sleepingMs);
                advance(disabled, disabledMs);
            }
            const auto& a = disabled.frame();
            const auto& b = sleeping.frame();
            containment(b);
            check(a.count == b.count && a.visible == b.visible, "Sleeping pool changed visible particle count");
            for (size_t i = 0; i < a.count; ++i) {
                if (a.particles[i].opacity > 0 || b.particles[i].opacity > 0) {
                    error = std::max(error, std::hypot(double(a.particles[i].x) - b.particles[i].x,
                                                       double(a.particles[i].y) - b.particles[i].y));
                }
                mismatches += a.particles[i].opacity != b.particles[i].opacity ||
                              a.particles[i].landingAge != b.particles[i].landingAge;
            }
        }
        report << int(kind) << ',' << options.count << ',' << disabledMs / 300 << ',' << sleepingMs / 300 << ','
               << error << ',' << mismatches << '\n';
        report.flush();
        check(error < .05 && mismatches == 0, "Sleeping pool changed visible trajectories, landing or opacity");
    }
}

void publicationBenchmark(const std::filesystem::path& output) {
    std::ofstream report(output / "publication.csv");
    report << "kind,particles,reference_mean_ms,cached_mean_ms,reference_no_step_ms,cached_no_step_ms\n";
    for (const auto count : {7200u, kMaximumParticles}) {
        for (const auto kind : {Kind::Cluster, Kind::Weave, Kind::Radiant, Kind::ChaseUltraWide}) {
            if (count == kMaximumParticles && kind != Kind::Cluster) {
                continue;
            }
            Configuration options{.count = count, .cachedPublication = 0};
            Model before(kind, options);
            options.cachedPublication = 1;
            Model after(kind, options);
            double oldTime = 0, newTime = 0;
            const std::array<double, 8> intervals{0, 1. / 120, 1. / 60, .01, 0, .015, 1. / 240, .005};
            for (int tick = 0; tick < 540; ++tick) {
                if (tick % 3 == 0) {
                    Drive input;
                    input.bands.fill(float(tick % 30) / 30);
                    input.rawBands.fill(float(tick % 17) / 17);
                    input.rawValid = 1;
                    input.energy = input.strength = input.bands[0];
                    input.beat = uint64_t(tick / 15 + 1);
                    input.sampleRate = tick % 99 < 50 ? 48000 : 24000;
                    before.drive(input);
                    after.drive(input);
                }
                if (tick % 100 == 99) {
                    before.suspend();
                    after.suspend();
                }
                if (tick == 150 || tick == 240 || tick == 360) {
                    options.musicReactive = tick == 150 ? 0 : 1;
                    options.speed = tick == 360 ? 3 : .5f;
                    options.cachedPublication = 0;
                    before.configure(options);
                    options.cachedPublication = 1;
                    after.configure(options);
                }
                const auto start = std::chrono::steady_clock::now();
                before.advance(intervals[size_t(tick) % intervals.size()]);
                const auto middle = std::chrono::steady_clock::now();
                after.advance(intervals[size_t(tick) % intervals.size()]);
                const auto end = std::chrono::steady_clock::now();
                if (tick >= 60) {
                    oldTime += std::chrono::duration<double, std::milli>(middle - start).count();
                    newTime += std::chrono::duration<double, std::milli>(end - middle).count();
                }
                const auto& a = before.frame();
                const auto& b = after.frame();
                check(frameValues(a) == frameValues(b),
                      "Cached publication changed frame metadata or immediate audio accents");
                for (size_t i = 0; i < count; ++i) {
                    check(particleValues(a.particles[i]) == particleValues(b.particles[i]),
                          "Cached publication changed particle state or interpolation deltas");
                }
            }
            const auto noStep = [](Model& model) {
                const auto start = std::chrono::steady_clock::now();
                for (int tick = 0; tick < 1000; ++tick) {
                    model.advance(0);
                }
                return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() /
                       1000;
            };
            const auto oldIdle = noStep(before), newIdle = noStep(after);
            report << int(kind) << ',' << count << ',' << oldTime / 480 << ',' << newTime / 480 << ',' << oldIdle << ','
                   << newIdle << '\n';
            report.flush();
        }
    }
}

void impulseLookupBenchmark(const std::filesystem::path& output) {
    using namespace cybercanvas::physics;
    std::ofstream report(output / "impulse-lookup.csv");
    report << "particles,direct_ns_per_call,cached_ns_per_call\n";
    for (const uint32_t count : {450u, 7200u}) {
        World world({.gravity = {},
                     .maximumBodies = count,
                     .maximumDynamicBodies = count,
                     .maximumShapes = count,
                     .collectEvents = false,
                     .captureInterpolation = false});
        std::vector<Body> bodies;
        bodies.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            const auto body = world.createBody();
            world.circle(body, {}, .02);
            bodies.push_back(body);
        }
        auto batch = world.bodyBatch(bodies);
        double direct = 0, cached = 0;
        for (int pass = 0; pass < 110; ++pass) {
            const auto measure = [&](bool useCache, double& total) {
                const auto start = std::chrono::steady_clock::now();
                for (uint32_t i = 0; i < count; ++i) {
                    if (useCache) {
                        batch.impulse(i, {1e-8, -1e-8});
                    } else {
                        world.impulse(bodies[i], {1e-8, -1e-8});
                    }
                }
                if (pass >= 10) {
                    total += std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count();
                }
            };
            if (pass % 2) {
                measure(false, direct);
                measure(true, cached);
            } else {
                measure(true, cached);
                measure(false, direct);
            }
        }
        report << count << ',' << direct / (100 * count) << ',' << cached / (100 * count) << '\n';
    }
}

void bodyBatchBenchmark(const std::filesystem::path& output) {
    std::ofstream report(output / "body-batch.csv");
    report << "kind,particles,reference_mean_ms,cached_mean_ms,trajectory_error_px,state_mismatches\n";
    for (const auto count : {7200u, kMaximumParticles}) {
        for (const auto kind : {Kind::Cluster, Kind::Weave, Kind::Radiant, Kind::ChaseUltraWide}) {
            if (count == kMaximumParticles && kind != Kind::Cluster) {
                continue;
            }
            Configuration configuration{.count = count, .cachedBodies = 0};
            Model reference(kind, configuration);
            configuration.cachedBodies = 1;
            Model candidate(kind, configuration);
            double beforeTime = 0, afterTime = 0, error = 0;
            size_t mismatches = 0;
            for (int tick = 0; tick < 240; ++tick) {
                Drive drive;
                drive.bands.fill(tick % 60 < 30 ? .6f : .08f);
                drive.energy = drive.strength = drive.bands[0];
                drive.beat = uint64_t(tick / 30 + 1);
                reference.drive(drive);
                candidate.drive(drive);
                const auto start = std::chrono::steady_clock::now();
                reference.advance(1. / 60);
                const auto middle = std::chrono::steady_clock::now();
                candidate.advance(1. / 60);
                const auto end = std::chrono::steady_clock::now();
                if (tick >= 60) {
                    beforeTime += std::chrono::duration<double, std::milli>(middle - start).count();
                    afterTime += std::chrono::duration<double, std::milli>(end - middle).count();
                }
                const auto& before = reference.frame();
                const auto& after = candidate.frame();
                check(before.count == after.count && before.visible == after.visible, "Body cache changed count");
                containment(after);
                for (size_t i = 0; i < before.count; ++i) {
                    error = std::max(error, std::hypot(double(before.particles[i].x) - after.particles[i].x,
                                                       double(before.particles[i].y) - after.particles[i].y));
                    mismatches += before.particles[i].opacity != after.particles[i].opacity ||
                                  before.particles[i].landingAge != after.particles[i].landingAge;
                }
            }
            report << int(kind) << ',' << configuration.count << ',' << beforeTime / 180 << ',' << afterTime / 180
                   << ',' << error << ',' << mismatches << '\n';
            report.flush();
            check(error == 0 && mismatches == 0, "Body cache changed trajectories, landing or opacity");
        }
    }
}

void partitionSweep(const std::filesystem::path& output) {
    std::ofstream report(output / "partition-sweep.csv");
    report << "kind,particles,partition_bodies,model_mean_ms,trajectory_error_px,opacity_mismatches\n";
    for (const auto kind : {Kind::Cluster, Kind::Weave, Kind::Radiant, Kind::ChaseUltraWide}) {
        for (const auto capacity : {128u, 256u, 450u, 900u, 1800u}) {
            Configuration configuration{.count = defaultParticleCount(kind), .partitionBodies = 900};
            Model reference(kind, configuration);
            configuration.partitionBodies = capacity;
            Model candidate(kind, configuration);
            double milliseconds = 0, error = 0;
            size_t mismatches = 0;
            for (int tick = 0; tick < 240; ++tick) {
                Drive drive;
                drive.bands.fill(tick % 60 < 30 ? .6f : .08f);
                drive.energy = drive.strength = drive.bands[0];
                drive.beat = uint64_t(tick / 30 + 1);
                reference.drive(drive);
                candidate.drive(drive);
                reference.advance(1. / 60);
                const auto start = std::chrono::steady_clock::now();
                candidate.advance(1. / 60);
                const auto elapsed =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
                if (tick >= 60) {
                    milliseconds += elapsed;
                }
                const auto& before = reference.frame();
                const auto& after = candidate.frame();
                check(before.count == after.count, "Partitioning changed particle count");
                containment(after);
                for (size_t i = 0; i < before.count; ++i) {
                    error = std::max(error, std::hypot(double(before.particles[i].x) - after.particles[i].x,
                                                       double(before.particles[i].y) - after.particles[i].y));
                    mismatches += before.particles[i].opacity != after.particles[i].opacity ||
                                  before.particles[i].landingAge != after.particles[i].landingAge;
                }
            }
            report << int(kind) << ',' << configuration.count << ',' << capacity << ',' << milliseconds / 180 << ','
                   << error << ',' << mismatches << '\n';
            report.flush();
            check(mismatches == 0, "Partitioning changed landing or opacity");
            check(error < .05, "Partitioning changed particle trajectories");
        }
    }
}

void sharedWorldBudget() {
    for (const auto count : {7200u, 16380u, kMaximumParticles}) {
        Frame expected;
        {
            Model reference(Kind::Cluster, {.count = count, .partitionBodies = 900});
            for (int tick = 0; tick < 120; ++tick) {
                reference.advance(1. / 60);
            }
            expected = reference.frame();
        }
        std::vector<std::unique_ptr<cybercanvas::physics::World>> occupied;
        const int reserved = count == 16380 ? 125 : 124;
        for (int i = 0; i < reserved; ++i) {
            occupied.push_back(std::make_unique<cybercanvas::physics::World>(cybercanvas::physics::WorldOptions{
                .maximumBodies = 1, .maximumDynamicBodies = 1, .maximumShapes = 1, .maximumJoints = 1}));
        }
        check(cybercanvas::physics::World::availableSlots() == size_t(128 - reserved),
              "Incorrect available world count");
        Model candidate(Kind::Cluster, {.count = count});
        for (int tick = 0; tick < 120; ++tick) {
            candidate.advance(1. / 60);
        }
        const auto& actual = candidate.frame();
        check(actual.count == expected.count && actual.visible == expected.visible,
              "Shared world pressure changed particle count");
        for (size_t i = 0; i < expected.count; ++i) {
            check(actual.particles[i].opacity == expected.particles[i].opacity &&
                      actual.particles[i].landingAge == expected.particles[i].landingAge &&
                      std::hypot(double(actual.particles[i].x) - expected.particles[i].x,
                                 double(actual.particles[i].y) - expected.particles[i].y) < .05,
                  "Shared world fallback changed particle motion");
        }
    }
}

void optimizedPhysics(const std::filesystem::path& output) {
    std::ofstream report(output / "physics-optimization.csv");
    report << "kind,particles,single_world_cpu_ms,partitioned_cpu_ms,trajectory_max_error_px\n";
    for (const auto kind : kKinds) {
        Configuration configuration{
            .count = defaultParticleCount(kind), .captureInterpolation = 0, .disableParked = 1, .partitionPhysics = 0};
        Model before(kind, configuration);
        configuration.captureInterpolation = 0;
        configuration.disableParked = 1;
        configuration.partitionPhysics = 1;
        Model after(kind, configuration);
        double oldTime = 0, newTime = 0, error = 0;
        for (int tick = 0; tick < 120; ++tick) {
            Drive drive;
            drive.bands.fill(tick % 30 < 15 ? .8f : .05f);
            drive.energy = drive.strength = drive.bands[0];
            drive.beat = uint64_t(tick / 30 + 1);
            before.drive(drive);
            after.drive(drive);
            auto start = std::chrono::steady_clock::now();
            before.advance(1. / 30);
            oldTime += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            start = std::chrono::steady_clock::now();
            after.advance(1. / 30);
            newTime += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            containment(after.frame());
            for (size_t i = 0; i < after.frame().count; ++i) {
                const auto& a = before.frame().particles[i];
                const auto& b = after.frame().particles[i];
                error = std::max(error, std::hypot(double(a.x) - b.x, double(a.y) - b.y));
                const bool legacyPath = kind != Kind::Radiant;
                if (a.opacity != b.opacity || a.landingAge != b.landingAge || (legacyPath && error >= .002)) {
                    std::cerr << "parity kind=" << int(kind) << " tick=" << tick << " particle=" << i
                              << " error=" << error << " opacity=" << a.opacity << '/' << b.opacity
                              << " landing=" << a.landingAge << '/' << b.landingAge << " positions=" << a.x << ','
                              << a.y << '/' << b.x << ',' << b.y << '\n';
                }
                // Existing published compositions retain their original paths. The
                // new radial family also reaches floor/wall corners: native contact
                // ordering can differ between worlds, so its positions are reported
                // rather than required to match an unpublished single-world path.
                // Both paths must still keep exact opacity and landing lifetime.
                check(a.opacity == b.opacity && a.landingAge == b.landingAge && (!legacyPath || error < .002),
                      "partitioned physics preserves published paths and exact landing opacity/lifetime");
            }
        }
        report << int(kind) << ',' << configuration.count << ',' << oldTime / 120 << ',' << newTime / 120 << ','
               << error << '\n';
        std::set<double> sources;
        for (size_t i = 0; i < nozzleCount(kind); ++i) {
            sources.insert(nozzleSource(kind, i));
        }
        check(kind == Kind::Radiant ? sources.size() == 1 : sources.size() >= 4,
              "the radial fountain shares one outlet; other families retain their own distributed nozzle geometry");
    }
}

void simulation(const std::filesystem::path& output) {
    std::ofstream report(output / "simulation.csv");
    report << "kind,count,cpu_model_mean_ms,cpu_physics_max_ms,recycled\n";
    for (const auto kind : kKinds) {
        std::unique_ptr<Frame> reference;
        for (const int fps : {30, 60, 120}) {
            Model model(kind, {.count = defaultParticleCount(kind), .musicReactive = 0});
            for (int i = 0; i < fps * 3; ++i) {
                model.advance(1. / fps);
            }
            containment(model.frame());
            if (!reference) {
                reference = std::make_unique<Frame>(model.frame());
            } else {
                for (size_t i = 0; i < reference->count; ++i) {
                    check(std::hypot(reference->particles[i].x - model.frame().particles[i].x,
                                     reference->particles[i].y - model.frame().particles[i].y) < .002,
                          "fixed step trajectories independent of display frequency");
                }
            }
        }
        for (const uint32_t count :
             {400u, baseParticleCount(kind), defaultParticleCount(kind), maximumParticles(kind)}) {
            Model model(kind, {.count = count, .musicReactive = 0}, true);
            containment(model.frame());
            const auto start = std::chrono::steady_clock::now();
            for (int tick = 0; tick < 120; ++tick) {
                model.advance(1. / 30);
                containment(model.frame());
            }
            const double mean =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 120;
            const auto& frame = model.frame();
            check(frame.steps == 200 && frame.recycled > count * .75, "particles land and recycle continuously");
            report << int(kind) << ',' << count << ',' << mean << ',' << frame.maximumPhysicsNs / 1e6 << ','
                   << frame.recycled << '\n';
            model.suspend();
            const auto steps = model.frame().steps;
            model.advance(0);
            check(model.frame().steps == steps, "resume without elapsed time does not catch up paused time");
            model.configure({400, .35f, .5f, 0});
            model.advance(.1);
            containment(model.frame());
            model.configure({maximumParticles(kind), 1.2f, 1.5f, 0});
            for (int tick = 0; tick < 90; ++tick) {
                model.advance(1. / 30);
                containment(model.frame());
            }
        }
    }
    check(!validConfiguration({kMaximumParticles + 1, .65f, 1}), "reject excessive particle budgets");
    check(!validConfiguration({1800, 0, 1}), "reject invisible radius");

    std::array<std::unique_ptr<Model>, 4> simultaneous;
    for (size_t i = 0; i < simultaneous.size(); ++i) {
        simultaneous[i] = std::make_unique<Model>(
            kKinds[i], Configuration{.count = defaultParticleCount(kKinds[i]), .musicReactive = 0});
    }
    const auto start = std::chrono::steady_clock::now();
    for (int tick = 0; tick < 90; ++tick) {
        for (const auto& model : simultaneous) {
            model->advance(1. / 30);
            containment(model->frame());
        }
    }
    std::ofstream concurrent(output / "four-scenes.txt");
    concurrent << "Four simultaneous worlds: 18900 particles; combined CPU model update mean ms="
               << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 90
               << '\n';
}

cdsdk::WidgetAppearance appearance(Kind kind, const std::string& theme) {
    auto result = fountainPalette(kind, theme == "color" ? cdsdk::widgetFullColorPalette(pluginId(kind))
                                                         : cdsdk::widgetThemePalette(theme == "dark"));
    result.background = result.shadow = false;
    return result;
}

void singleSourceRays() {
    Choreographer director(Kind::Radiant, 7129);
    check(nozzleCount(Kind::Radiant) == 9 && defaultParticleCount(Kind::Radiant) == 7200,
          "the single-source fountain keeps nine dense independent streams");
    double minAim = 320, maxAim = 0, minWidth = 320, maxWidth = 0, minCore = 200, maxCore = 0;
    for (int tick = 0; tick < 7680; ++tick) {
        director.advance(tick / 60., true);
        double previous = 0;
        for (size_t nozzle = 0; nozzle < 9; ++nozzle) {
            const auto& pose = director.pose(nozzle);
            check(pose.source == 160 && pose.target > previous + 10,
                  "all rays originate at one mouth and remain separately ordered during randomized transitions");
            check(pose.height <= director.pose(4).height && pose.flow >= .65,
                  "the fan retains a tall core, lower side arcs and uninterrupted base flow");
            previous = pose.target;
        }
        const double width = director.pose(8).target - director.pose(0).target;
        minAim = std::min(minAim, director.pose(4).target);
        maxAim = std::max(maxAim, director.pose(4).target);
        minWidth = std::min(minWidth, width);
        maxWidth = std::max(maxWidth, width);
        minCore = std::min(minCore, director.pose(4).height);
        maxCore = std::max(maxCore, director.pose(4).height);
        check(width > 85, "the radial fan stays open while making visible wide sweeps");
    }
    check(maxAim - minAim > 150 && maxWidth - minWidth > 100 && maxCore - minCore > 40,
          "radial choreography visibly sweeps, opens, closes and changes pressure instead of barely moving");
}

void wideCompositions() {
    check(sceneWidth(Kind::ChaseUltraWide) == 960 && nozzleCount(Kind::ChaseUltraWide) == 25 &&
              defaultParticleCount(Kind::ChaseUltraWide) == 7200 && nozzleSource(Kind::ChaseUltraWide, 0) == 28 &&
              nozzleSource(Kind::ChaseUltraWide, 24) == 932,
          "12x2 chase uses twenty-five actual sources across its full width without stretching particle geometry");
    check(nozzleCount(Kind::Weave) == 8 && nozzleCount(Kind::WeaveWide) == 20,
          "wide crossing streams retain sixteen side jets plus four lanes filling the central water curtain");
    for (const auto kind : {Kind::ClusterWide, Kind::WeaveWide}) {
        const auto family = compositionKind(kind);
        const auto localCount = nozzleCount(family);
        check(sceneWidth(kind) == 640 && nozzleCount(kind) == localCount * 2 + 4 && defaultParticleCount(kind) == 7200,
              "wide families use their full sixteen-cell scene and denser independent composition");
        check(mainNozzleCount(kind) == 4, "four emission lanes share one continuous central curtain");
        Choreographer director(kind, 7931);
        for (int tick = 0; tick < 960; ++tick) {
            director.advance(tick / 60., true);
            for (size_t lane = 0; lane < mainNozzleCount(kind); ++lane) {
                const auto pose = nozzlePose(kind, localCount * 2 + lane, tick / 60., true);
                const auto& randomized = director.pose(localCount * 2 + lane);
                for (const auto& jet : {pose, randomized}) {
                    check(jet.source == 320 && jet.target == 320 && jet.height >= 164 && jet.height <= 168 &&
                              jet.fanHalfAngle == 0 && jet.spread >= 216 && jet.spread <= 280,
                          "the central curtain retains its tall crown and fills between the two outer boundaries");
                }
            }
        }
        double phaseDifference = 0;
        for (size_t nozzle = 0; nozzle < localCount; ++nozzle) {
            check(nozzleSource(kind, nozzle + localCount) - nozzleSource(kind, nozzle) == 320,
                  "wide nozzle groups occupy both halves without scaling their physical geometry");
            for (int beat = 0; beat < 16; ++beat) {
                const auto first = nozzlePose(kind, nozzle, beat, true);
                const auto second = nozzlePose(kind, nozzle + localCount, beat, true);
                phaseDifference += std::abs(first.height - second.height);
            }
        }
        check(phaseDifference > 100, "wide groups perform offset phrases rather than duplicate one image");
    }
    for (const auto kind : {Kind::Cluster, Kind::ClusterWide}) {
        Choreographer director(kind, 9713);
        const auto groups = nozzleCount(kind) / 7;
        for (int tick = 0; tick < 3840; ++tick) {
            director.advance(tick / 60., true);
            for (size_t group = 0; group < groups; ++group) {
                const double center = 160 + 320 * double(group);
                double left = center, right = center, low = 200, high = 0;
                for (size_t petal = 0; petal < 7; ++petal) {
                    const auto& pose = director.pose(group * 7 + petal);
                    check(std::abs(pose.source - center) <= 28,
                          "flower jets retain a compact shared crown instead of becoming an array");
                    if (petal == 3) {
                        check(pose.height >= 126 && std::abs(pose.target - center) <= 14.01,
                              "the flower keeps its tall central core through randomized phrases");
                    } else {
                        left = std::min(left, pose.target);
                        right = std::max(right, pose.target);
                        low = std::min(low, pose.height);
                        high = std::max(high, pose.height);
                    }
                }
                check(right - left > 150 && high - low > 60,
                      "six petals surround the core with broad opening and multiple height layers");
            }
        }
    }
}

void filledTallCurtain() {
    for (const auto kind : {Kind::ClusterWide, Kind::WeaveWide}) {
        Model model(kind, {.count = 2400, .musicReactive = 0, .choreography = 0});
        const auto channels = nozzleCount(kind), main = channels - mainNozzleCount(kind);
        std::array<bool, kMaximumParticles> visible{};
        std::array<size_t, 8> angles{};
        std::array<size_t, 7> crownBins{};
        double minimumLaunchHeight = 200, maximumLaunchHeight = 0;
        double coreTop = 200, sideTop = 200;
        for (size_t i = 0; i < model.frame().count; ++i) {
            visible[i] = model.frame().particles[i].opacity > 0;
        }
        for (int tick = 0; tick < 360; ++tick) {
            model.advance(1. / 60);
            for (size_t i = 0; i < model.frame().count; ++i) {
                const auto& p = model.frame().particles[i];
                if (p.opacity > 0) {
                    auto& top = i % channels >= main ? coreTop : sideTop;
                    top = std::min(top, double(p.y));
                    if (i % channels >= main && p.y < 70) {
                        const int bin = int(std::floor((p.x - 250) / 20));
                        if (bin >= 0 && bin < int(crownBins.size())) {
                            ++crownBins[size_t(bin)];
                        }
                    }
                }
                if (i % channels >= main && p.opacity > 0 && !visible[i]) {
                    const double x = p.deltaX256 / 256., y = p.deltaY256 / 256.;
                    const double angle = std::atan2(x, -y);
                    const int bin = std::clamp(int(std::floor((angle + .2) / .05)), 0, 7);
                    ++angles[size_t(bin)];
                    const double height = std::pow(y * kPhysicsHz, 2) / 360;
                    minimumLaunchHeight = std::min(minimumLaunchHeight, height);
                    maximumLaunchHeight = std::max(maximumLaunchHeight, height);
                }
                visible[i] = p.opacity > 0;
            }
        }
        check(std::all_of(angles.begin(), angles.end(),
                          [](size_t count) {
                              return count > 5;
                          }),
              "central launches cover every direction between the outer jets, including the middle");
        check(std::all_of(crownBins.begin(), crownBins.end(),
                          [](size_t count) {
                              return count > 40;
                          }),
              "solved particles fill the entire upper curtain instead of tracing only its two edges");
        check(minimumLaunchHeight > 150 && maximumLaunchHeight - minimumLaunchHeight < 10,
              "the filled curtain keeps the concentrated vertical pressure of the tall outer jets");
        check(coreTop + 10 < sideTop, "the solved central crown rises clearly above the side fountains");
    }
}

void interpolatedPresentation() {
    check(frameSnapshotBytes(kMaximumParticles) <= CD_BACKGROUND_SNAPSHOT_BYTES,
          "interpolated snapshots fit the bounded host pool");
    for (const auto kind : kKinds) {
        Model model(kind, {.count = 400, .musicReactive = 0});
        model.advance(.02);
        Frame particles = model.frame();
        particles.sampleMonotonicNs = 1000000000;
        particles.interpolation = 0;
        const auto width = uint32_t(sceneWidth(kind));
        std::vector<uint8_t> pixels(size_t(width) * 200 * 4);
        const CdFrame frame{sizeof(frame), width, 200, width * 4, uint64_t(pixels.size()), pixels.data(), 1};
        Renderer renderer;
        renderer.configure(appearance(kind, "dark"), true);
        check(renderer.render(kind, particles, frame, {}, 1004000000),
              "interpolate early within actual physical states");
        const auto early = pixels;
        check(renderer.render(kind, particles, frame, {}, 1012000000) && pixels != early,
              "presentation produces distinct particle positions between background publications");
        check(renderer.render(kind, particles, frame, {}, 1018000000),
              "interpolation remains inside the 20ms physical segment");
        const auto nearEnd = pixels;
        check(renderer.render(kind, particles, frame, {}, 1020000000) && pixels != nearEnd,
              "the interpolation segment ends at 20ms rather than the former 60Hz boundary");
        check(renderer.render(kind, particles, frame, {}, 1100000000),
              "stalled publication clamps to its actual latest state");
        const auto held = pixels;
        check(renderer.render(kind, particles, frame, {}) && pixels == held,
              "presentation never extrapolates beyond the solved state or invents a collision");
        model.suspend();
        model.advance(0);
        for (const auto& particle : model.frame().particles) {
            check(!particle.opacity || (!particle.deltaX256 && !particle.deltaY256),
                  "resume discards the pre-pause interpolation segment instead of briefly reversing motion");
        }
    }
}

void coloredLights() {
    for (const auto kind : kKinds) {
        Model model(kind, {.count = 400, .musicReactive = 0});
        Frame particles = model.frame();
        particles.lightPhase = 0;
        const auto width = uint32_t(sceneWidth(kind));
        std::vector<uint8_t> pixels(size_t(width) * 200 * 4);
        const CdFrame frame{sizeof(frame), width, 200, width * 4, uint64_t(pixels.size()), pixels.data(), 1};
        auto palette = appearance(kind, "dark");
        Renderer renderer;
        renderer.configure(palette, true, true);
        check(renderer.render(kind, particles, frame, {}), "colored fountain renders");
        const auto first = pixels;
        std::set<int> hues;
        for (size_t i = 0; i < pixels.size(); i += 4) {
            const int b = pixels[i], g = pixels[i + 1], r = pixels[i + 2];
            const int maximum = std::max({r, g, b}), minimum = std::min({r, g, b});
            if (pixels[i + 3] < 40 || maximum - minimum < 20) {
                continue;
            }
            double hue = r == maximum ? double(g - b) / (maximum - minimum)
                                      : (g == maximum ? 2. + double(b - r) / (maximum - minimum)
                                                      : 4. + double(r - g) / (maximum - minimum));
            if (hue < 0) {
                hue += 6;
            }
            hues.insert(int(hue));
        }
        check(hues.size() >= 4, "different nozzles display multiple distinct lighting hues in one frame");
        particles.lightPhase = .25f;
        check(renderer.render(kind, particles, frame, {}) && pixels != first,
              "lighting changes over musical phase even when every particle position is held fixed");
        particles.lightPhase = 0;
        renderer.configure(palette, true, true, true);
        check(renderer.render(kind, particles, frame, {}), "synchronized whole-fountain lights render");
        const auto whole = pixels;
        std::set<int> sharedHues;
        for (uint32_t y = 0; y < 185; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                const size_t pixel = (size_t(y) * width + x) * 4;
                const int b = pixels[pixel], g = pixels[pixel + 1], r = pixels[pixel + 2];
                const int maximum = std::max({r, g, b}), minimum = std::min({r, g, b});
                if (pixels[pixel + 3] < 60 || maximum - minimum < 20) {
                    continue;
                }
                double hue = r == maximum   ? double(g - b) / (maximum - minimum)
                             : g == maximum ? 2. + double(b - r) / (maximum - minimum)
                                            : 4. + double(r - g) / (maximum - minimum);
                if (hue < 0) {
                    hue += 6;
                }
                sharedHues.insert(int(hue));
            }
        }
        check(sharedHues.size() == 1, "all streams share one hue in synchronized mode");
        particles.lightPhase = .25f;
        check(renderer.render(kind, particles, frame, {}) && pixels != whole,
              "the entire fountain changes color together while particle geometry stays fixed");
        palette.accent = 0xE58DCAFF;
        renderer.configure(palette, false, false);
        check(renderer.render(kind, particles, frame, {}), "custom fixed-color mode renders");
        const auto fixed = pixels;
        particles.lightPhase = .75f;
        check(renderer.render(kind, particles, frame, {}) && pixels == fixed,
              "disabling dynamic lights retains the selected fixed color independently of phase");
    }
}

void rendering(const std::filesystem::path& output) {
    for (const auto kind : kKinds) {
        Model model(kind, {.count = defaultParticleCount(kind), .musicReactive = 0});
        for (int tick = 0; tick < 150; ++tick) {
            model.advance(1. / 60);
        }
        Renderer renderer;
        for (const std::string theme : {"light", "dark", "color"}) {
            renderer.configure(appearance(kind, theme), true);
            for (const double dpi : {1., 1.25, 1.5, 2.}) {
                const auto width = uint32_t(sceneWidth(kind) * dpi), height = uint32_t(200 * dpi);
                std::vector<uint8_t> pixels(size_t(width) * height * 4);
                CdFrame frame{sizeof(frame), width, height, width * 4, uint64_t(pixels.size()), pixels.data(), dpi};
                check(renderer.render(kind, model.frame(), frame, {}), "native renderer size and DPI switching");
                const double inset = 6 * dpi;
                size_t painted = 0;
                for (uint32_t y = 0; y < height; ++y) {
                    for (uint32_t x = 0; x < width; ++x) {
                        if (!pixels[(size_t(y) * width + x) * 4 + 3]) {
                            continue;
                        }
                        ++painted;
                        check(x >= inset && y >= inset && x < width - inset && y < height - inset,
                              "painted pixels retain 6px on all four sides at actual DPI");
                    }
                }
                check(painted > size_t(500 * dpi * dpi), "fine particles and rails are visible at actual size");
                if (dpi == 2) {
                    const auto directory = output / folder(kind);
                    std::filesystem::create_directories(directory);
                    check(renderer.save((directory / ("preview-" + theme + ".png")).wstring(), frame),
                          "save native package preview");
                }
            }
        }
        auto custom = appearance(kind, "dark");
        custom.accent = 0xE58DCAFF;
        renderer.configure(custom, false, false);
        std::vector<uint8_t> pixels(320 * 200 * 4);
        CdFrame frame{sizeof(frame), 320, 200, 1280, uint64_t(pixels.size()), pixels.data(), 1};
        check(renderer.render(kind, model.frame(), frame, {12, 9, 290, 178}), "custom host safe content");
    }
}

struct GpuHost {
    CdServiceHostApi api{};
    cybercanvas::ComPtr<ID2D1RenderTarget> target;
    uint32_t scope = 0;
    uint64_t copies = 0, batches = 0, instances = 0;
    bool native = false, failPass = false;
    std::optional<std::reference_wrapper<cybercanvas::GpuSurface>> activeSurface;
    std::optional<CdFrame> activeFrame;
    GpuHost();
};

GpuHost::GpuHost() {
    api.input.media.base.struct_size = sizeof(api);
    api.input.media.base.abi_version = 1;
    api.query_service = [](void* context, const char* id, uint32_t version, void* result, uint32_t size) -> CdResult {
        auto& host = *static_cast<GpuHost*>(context);
        if (version == 1 && !std::strcmp(id, CD_SERVICE_GPU_PASS) && host.native && size >= sizeof(CdGpuPassApi)) {
            *static_cast<CdGpuPassApi*>(result) = {
                sizeof(CdGpuPassApi), 1,
                [](void* context, CdGpuPassCallback callback, void* user, uint64_t instances) -> CdResult {
                    auto& host = *static_cast<GpuHost*>(context);
                    if (!host.activeSurface || !host.activeFrame || host.failPass) {
                        return CD_ERROR_UNSUPPORTED;
                    }
                    struct Request {
                        CdGpuPassCallback callback;
                        void* user;
                        CdFrame frame;
                    } request{callback, user, *host.activeFrame};
                    const bool result = host.activeSurface->get().nativePass(
                        &request, [](void* context, ID3D11Device* device, ID3D11DeviceContext* immediate,
                                     ID3D11RenderTargetView* target) {
                            auto& request = *static_cast<Request*>(context);
                            const CdGpuPassContext pass{sizeof(pass),
                                                        1,
                                                        request.frame.width,
                                                        request.frame.height,
                                                        request.frame.device_pixel_ratio,
                                                        device,
                                                        immediate,
                                                        target};
                            return request.callback(request.user, &pass) == CD_OK;
                        });
                    if (result) {
                        ++host.batches;
                        host.instances += instances;
                    }
                    return result ? CD_OK : CD_ERROR_INTERNAL;
                }};
            return CD_OK;
        }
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
    std::ofstream report(output / "gpu-submission.csv");
    report << "kind,dpi,count,cpu_render_submission_mean_ms,batches,pixel_copy_bytes\n";
    for (const auto kind : kKinds) {
        Model model(kind, {.count = defaultParticleCount(kind), .musicReactive = 0});
        GpuHost host;
        const CdCreateContext create{sizeof(create), 1, pluginId(kind), "gpu-test", "", &host.api.input.media.base,
                                     &host};
        Renderer renderer;
        renderer.bind(create);
        renderer.configure(appearance(kind, "dark"), true);
        cybercanvas::GpuSurface surface;
        for (const double dpi : {1., 2.}) {
            const auto width = uint32_t(sceneWidth(kind) * dpi), height = uint32_t(200 * dpi);
            const CdFrame frame{sizeof(frame), width, height, width * 4, 0, nullptr, dpi};
            const auto draw = [&](ID2D1RenderTarget* target, bool scope) {
                host.target = target;
                host.scope = scope;
                const bool result = renderer.render(kind, model.frame(), frame, {});
                host.target.Reset();
                return result;
            };
            check(surface.render(device.Get(), context.Get(), width, height, dpi, draw) != nullptr,
                  "GPU-only output supports null CPU pixels");
            host.copies = host.batches = host.instances = 0;
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < 60; ++i) {
                check(surface.render(device.Get(), context.Get(), width, height, dpi, draw) != nullptr,
                      "retained particle batch renders consecutive frames");
            }
            const double mean =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 60;
            check(host.copies == 0 && host.batches == 60 && host.instances == 60 * model.frame().visible,
                  "exactly one native GPU batch per frame and zero CPU frame copies");
            report << int(kind) << ',' << dpi << ',' << model.frame().count << ',' << mean << ',' << host.batches << ','
                   << host.copies << '\n';
        }
    }
}

std::vector<uint8_t> readGpuPixels(ID3D11Device& device, ID3D11DeviceContext& context, ID3D11ShaderResourceView& view) {
    cybercanvas::ComPtr<ID3D11Resource> resource;
    view.GetResource(&resource);
    cybercanvas::ComPtr<ID3D11Texture2D> texture;
    cybercanvas::require(resource.As(&texture));
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    cybercanvas::ComPtr<ID3D11Texture2D> staging;
    cybercanvas::require(device.CreateTexture2D(&description, nullptr, &staging));
    context.CopyResource(staging.Get(), texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    cybercanvas::require(context.Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
    std::vector<uint8_t> pixels(size_t(description.Width) * description.Height * 4);
    for (uint32_t y = 0; y < description.Height; ++y) {
        const auto* source = static_cast<const uint8_t*>(mapped.pData) + size_t(y) * mapped.RowPitch;
        auto* target = pixels.data() + size_t(y) * description.Width * 4;
        for (uint32_t x = 0; x < description.Width; ++x) {
            target[x * 4] = source[x * 4 + 2];
            target[x * 4 + 1] = source[x * 4 + 1];
            target[x * 4 + 2] = source[x * 4];
            target[x * 4 + 3] = source[x * 4 + 3];
        }
    }
    context.Unmap(staging.Get(), 0);
    return pixels;
}

void gpuParticlePipeline(const std::filesystem::path& output) {
    std::vector<Kind> gpuKinds(std::begin(kKinds), std::end(kKinds));
    gpuKinds.push_back(Kind::Spectrum);
    cybercanvas::ComPtr<ID3D11Device> device;
    cybercanvas::ComPtr<ID3D11DeviceContext> context;
    cybercanvas::require(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                           nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
    GpuHost host;
    host.native = true;
    const CdCreateContext create{
        sizeof(create), 1, pluginId(Kind::Cluster), "gpu-particle-test", "", &host.api.input.media.base, &host};
    Renderer legacy, optimized;
    legacy.bind(create);
    optimized.bind(create);
    legacy.gpuParticlesEnabled(false);
    legacy.measureGpuParticles(true);
    optimized.measureGpuParticles(true);
    cybercanvas::GpuSurface legacySurface, optimizedSurface;
    const auto draw = [&](Renderer& renderer, cybercanvas::GpuSurface& surface, Kind kind, const Frame& particles,
                          double dpi, uint64_t monotonicNs) {
        const uint32_t width = uint32_t(sceneWidth(kind) * dpi), height = uint32_t(200 * dpi);
        const CdFrame frame{sizeof(frame), width, height, width * 4, 0, nullptr, dpi};
        auto* result =
            surface.render(device.Get(), context.Get(), width, height, dpi, [&](ID2D1RenderTarget* target, bool scope) {
                host.target = target;
                host.scope = scope;
                host.activeSurface = std::ref(surface);
                host.activeFrame = frame;
                const bool rendered = renderer.render(kind, particles, frame, {}, monotonicNs);
                host.activeFrame.reset();
                host.activeSurface.reset();
                host.target.Reset();
                return rendered;
            });
        check(result != nullptr, "GPU particle output failed");
        return result;
    };
    std::ofstream visual(output / "gpu-particle-visual.csv");
    visual << "kind,theme,dpi,time_ns,mean_ink_error,relative_alpha_error\n";
    for (const auto kind : gpuKinds) {
        Model model(kind, {.count = 400});
        model.advance(.02);
        Frame particles = model.frame();
        particles.sampleMonotonicNs = 1000000000 + uint64_t(kind) * 100000000;
        particles.interpolation = 0;
        for (const std::string theme : {"light", "dark", "color"}) {
            for (const double dpi : {1., 1.25, 1.5, 2.}) {
                const uint32_t mode = uint32_t(dpi * 4) % 3;
                auto palette = appearance(kind, theme);
                palette.background = false;
                palette.shadow = false;
                legacy.configure(palette, mode == 2, mode != 2, mode == 1);
                optimized.configure(palette, mode == 2, mode != 2, mode == 1);
                for (const uint64_t delta : {0ull, 10000000ull, 20000000ull}) {
                    const auto old = readGpuPixels(
                        *device.Get(), *context.Get(),
                        *draw(legacy, legacySurface, kind, particles, dpi, particles.sampleMonotonicNs + delta));
                    const auto next = readGpuPixels(
                        *device.Get(), *context.Get(),
                        *draw(optimized, optimizedSurface, kind, particles, dpi, particles.sampleMonotonicNs + delta));
                    uint64_t error = 0, ink = 0, oldAlpha = 0, newAlpha = 0;
                    for (size_t i = 0; i < old.size(); i += 4) {
                        if (old[i + 3] || next[i + 3]) {
                            ++ink;
                        }
                        oldAlpha += old[i + 3];
                        newAlpha += next[i + 3];
                        for (size_t c = 0; c < 4; ++c) {
                            error += uint64_t(std::abs(int(old[i + c]) - int(next[i + c])));
                        }
                    }
                    const double mean = double(error) / std::max(uint64_t(1), ink * 4);
                    const double alpha = std::abs(double(newAlpha) - double(oldAlpha)) / std::max(1., double(oldAlpha));
                    visual << int(kind) << ',' << theme << ',' << dpi << ',' << delta << ',' << mean << ',' << alpha
                           << '\n';
                    visual.flush();
                    check(optimized.gpuParticleStats().failures == 0 && optimized.gpuParticleStats().draws > 0,
                          "GPU path silently fell back");
                    check(mean < 2 && alpha < .02, "GPU interpolation changed visible particle colors or coverage");
                    const uint32_t width = uint32_t(sceneWidth(kind) * dpi), height = uint32_t(200 * dpi);
                    for (uint32_t y = 0; y < height; ++y) {
                        for (uint32_t x = 0; x < width; ++x) {
                            if (next[(size_t(y) * width + x) * 4 + 3]) {
                                check(x >= 6 * dpi && y >= 6 * dpi && x < width - 6 * dpi && y < height - 6 * dpi,
                                      "GPU particles violate four-side DPI margins");
                            }
                        }
                    }
                    if (kind == Kind::Cluster && theme == "color" && dpi == 1.5 && delta == 10000000) {
                        const CdFrame before{sizeof(before),
                                             width,
                                             height,
                                             width * 4,
                                             uint64_t(old.size()),
                                             const_cast<uint8_t*>(old.data()),
                                             dpi};
                        const CdFrame after{sizeof(after),
                                            width,
                                            height,
                                            width * 4,
                                            uint64_t(next.size()),
                                            const_cast<uint8_t*>(next.data()),
                                            dpi};
                        check(legacy.save((output / "gpu-reference.png").wstring(), before), "save GPU reference");
                        check(optimized.save((output / "gpu-optimized.png").wstring(), after),
                              "save GPU optimized comparison");
                    }
                }
            }
        }
    }
    for (const auto kind : {Kind::Cluster, Kind::WeaveWide, Kind::Spectrum}) {
        Model musicModel(kind, {.count = 7200});
        for (int tick = 0; tick < 60; ++tick) {
            Drive drive;
            drive.energy = drive.strength = .8f;
            drive.beat = uint64_t(tick / 5 + 1);
            drive.rawValid = 1;
            for (size_t i = 0; i < drive.bands.size(); ++i) {
                drive.bands[i] = drive.rawBands[i] = float(.05 + .9 * double((i + size_t(tick)) % 31) / 30);
            }
            musicModel.drive(drive);
            musicModel.advance(.02);
        }
        auto live = musicModel.frame();
        live.sampleMonotonicNs = 20000000000 + uint64_t(kind);
        live.interpolation = .25f;
        for (const bool whole : {false, true}) {
            legacy.configure(appearance(kind, "color"), true, true, whole);
            optimized.configure(appearance(kind, "color"), true, true, whole);
            const auto before =
                readGpuPixels(*device.Get(), *context.Get(),
                              *draw(legacy, legacySurface, kind, live, 1.5, live.sampleMonotonicNs + 10000000));
            const auto after =
                readGpuPixels(*device.Get(), *context.Get(),
                              *draw(optimized, optimizedSurface, kind, live, 1.5, live.sampleMonotonicNs + 10000000));
            uint64_t error = 0, ink = 0, alphaBefore = 0, alphaAfter = 0;
            for (size_t i = 0; i < before.size(); i += 4) {
                if (before[i + 3] || after[i + 3]) {
                    ++ink;
                }
                alphaBefore += before[i + 3];
                alphaAfter += after[i + 3];
                for (size_t c = 0; c < 4; ++c) {
                    error += uint64_t(std::abs(int(before[i + c]) - int(after[i + c])));
                }
            }
            const double mean = double(error) / std::max(uint64_t(1), ink * 4);
            const double alpha = std::abs(double(alphaAfter) - double(alphaBefore)) / std::max(1., double(alphaBefore));
            visual << int(kind) << ",music-" << whole << ",1.5,10000000," << mean << ',' << alpha << '\n';
            visual.flush();
            check(mean < 2 && alpha < .02, "GPU changed dense musical tint, accents or overlap coverage");
        }
    }
    std::ofstream report(output / "gpu-particle-timings.csv");
    report << "kind,count,dpi,new_snapshot,legacy_cpu_ms,optimized_cpu_ms,legacy_gpu_ms,optimized_gpu_ms,legacy_pack_"
              "ms,legacy_draw_ms,upload_ms,submit_ms,legacy_cpu_bytes,gpu_resource_bytes,uploads,upload_bytes\n";
    for (const auto kind : gpuKinds) {
        Model model(kind, {.count = 7200});
        model.advance(.02);
        Frame particles = model.frame();
        particles.sampleMonotonicNs = 4000000000 + uint64_t(kind) * 100000000;
        particles.interpolation = 1;
        legacy.configure(appearance(kind, "dark"), true);
        optimized.configure(appearance(kind, "dark"), true);
        for (const double dpi : {1., 2.}) {
            for (const bool newSnapshot : {false, true}) {
                for (int warm = 0; warm < 8; ++warm) {
                    draw(legacy, legacySurface, kind, particles, dpi, particles.sampleMonotonicNs);
                    draw(optimized, optimizedSurface, kind, particles, dpi, particles.sampleMonotonicNs);
                }
                double cpu[2]{}, gpu[2]{};
                GpuParticleStats first[2], last[2];
                for (int path = 0; path < 2; ++path) {
                    auto& renderer = path ? optimized : legacy;
                    auto& surface = path ? optimizedSurface : legacySurface;
                    first[path] = renderer.gpuParticleStats();
                    cybercanvas::ComPtr<ID3D11Query> disjoint, begin, end;
                    D3D11_QUERY_DESC desc{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
                    cybercanvas::require(device->CreateQuery(&desc, &disjoint));
                    desc.Query = D3D11_QUERY_TIMESTAMP;
                    cybercanvas::require(device->CreateQuery(&desc, &begin));
                    cybercanvas::require(device->CreateQuery(&desc, &end));
                    context->Begin(disjoint.Get());
                    context->End(begin.Get());
                    const auto started = std::chrono::steady_clock::now();
                    for (int tick = 0; tick < 60; ++tick) {
                        if (newSnapshot) {
                            ++particles.sampleMonotonicNs;
                        }
                        draw(renderer, surface, kind, particles, dpi, particles.sampleMonotonicNs);
                    }
                    cpu[path] =
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() /
                        60;
                    context->End(end.Get());
                    context->End(disjoint.Get());
                    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT timing{};
                    UINT64 t0 = 0, t1 = 0;
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                    while (context->GetData(disjoint.Get(), &timing, sizeof(timing), 0) == S_FALSE) {
                        check(std::chrono::steady_clock::now() < deadline, "GPU timestamp timeout");
                        Sleep(1);
                    }
                    check(!timing.Disjoint && timing.Frequency &&
                              context->GetData(begin.Get(), &t0, sizeof(t0), 0) == S_OK &&
                              context->GetData(end.Get(), &t1, sizeof(t1), 0) == S_OK,
                          "GPU timestamps unavailable");
                    gpu[path] = double(t1 - t0) * 1000 / double(timing.Frequency) / 60;
                    last[path] = renderer.gpuParticleStats();
                }
                const auto uploads = last[1].uploads - first[1].uploads;
                check(
                    uploads == (newSnapshot ? 60 : 0) && last[1].draws - first[1].draws == 60 && last[1].failures == 0,
                    "GPU snapshot upload/cache policy incorrect");
                check(last[1].cpuParticleBytes == 0 && last[0].cpuParticleBytes > 0,
                      "GPU path retained CPU particle arrays");
                report << int(kind) << ',' << particles.count << ',' << dpi << ',' << newSnapshot << ',' << cpu[0]
                       << ',' << cpu[1] << ',' << gpu[0] << ',' << gpu[1] << ','
                       << double(last[0].legacyPackingNs - first[0].legacyPackingNs) / 60e6 << ','
                       << double(last[0].legacyDrawingNs - first[0].legacyDrawingNs) / 60e6 << ','
                       << double(last[1].uploadNs - first[1].uploadNs) / 60e6 << ','
                       << double(last[1].submitNs - first[1].submitNs) / 60e6 << ',' << last[0].cpuParticleBytes << ','
                       << last[1].residentBytes << ',' << uploads << ',' << last[1].uploadBytes - first[1].uploadBytes
                       << '\n';
                report.flush();
            }
        }
    }
    Model maximum(Kind::Cluster, {.count = kMaximumParticles});
    Frame particles = maximum.frame();
    particles.sampleMonotonicNs = 3000000000;
    draw(optimized, optimizedSurface, Kind::Cluster, particles, 1, particles.sampleMonotonicNs);
    const auto large = optimized.gpuParticleStats().residentBytes;
    for (const auto kind : gpuKinds) {
        auto stress = maximum.frame();
        if (kind == Kind::Spectrum) {
            stress.columnCount = kMaximumNozzles;
        }
        for (auto& particle : stress.particles) {
            particle.opacity = 0;
        }
        stress.visible = 24;
        stress.sampleMonotonicNs = 8000000000 + uint64_t(kind);
        for (uint32_t i = 0; i < 24; ++i) {
            auto& particle = stress.particles[kMaximumParticles - 1 - i];
            particle.x = float(20 + i % 12 * 20);
            particle.y = float(60 + i / 12 * 20);
            particle.opacity = 1;
            particle.accent = .3f;
            particle.spectrum = .4f;
        }
        legacy.configure(appearance(kind, "color"), true);
        optimized.configure(appearance(kind, "color"), true);
        const auto expected = readGpuPixels(*device.Get(), *context.Get(),
                                            *draw(legacy, legacySurface, kind, stress, 1, stress.sampleMonotonicNs));
        const auto actual =
            readGpuPixels(*device.Get(), *context.Get(),
                          *draw(optimized, optimizedSurface, kind, stress, 1, stress.sampleMonotonicNs));
        uint64_t error = 0, ink = 0;
        for (size_t i = 0; i < expected.size(); i += 4) {
            if (expected[i + 3] || actual[i + 3]) {
                ++ink;
            }
            for (size_t c = 0; c < 4; ++c) {
                error += uint64_t(std::abs(int(expected[i + c]) - int(actual[i + c])));
            }
        }
        check(double(error) / std::max(uint64_t(1), ink * 4) < 2,
              "GPU palette indexing changed near the maximum particle ID");
    }
    Model minimum(Kind::Cluster, {.count = 400});
    particles = minimum.frame();
    particles.sampleMonotonicNs = 3000000001;
    draw(optimized, optimizedSurface, Kind::Cluster, particles, 1, particles.sampleMonotonicNs);
    check(optimized.gpuParticleStats().residentBytes + 900000 < large,
          "GPU buffers did not shrink to actual particle count");
    const auto initial = optimized.gpuParticleStats();
    const auto started = std::chrono::steady_clock::now();
    for (int i = 0; i < 32; ++i) {
        draw(optimized, optimizedSurface, Kind::Cluster, particles, i % 2 ? 1. : 2., particles.sampleMonotonicNs);
    }
    const auto finalStats = optimized.gpuParticleStats();
    std::cout << "32 DPI transitions: " << finalStats.uploads - initial.uploads << " uploads, "
              << finalStats.uploadBytes - initial.uploadBytes << " bytes, "
              << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count()
              << " ms\n";
    check(finalStats.uploads == initial.uploads && finalStats.draws == initial.draws + 32 &&
              finalStats.residentBytes == initial.residentBytes && finalStats.failures == 0,
          "DPI cycling reuploaded an unchanged snapshot or retained the larger atlas");
    host.failPass = true;
    optimized.releaseGpuParticles();
    draw(optimized, optimizedSurface, Kind::Cluster, particles, 1, particles.sampleMonotonicNs);
    check(optimized.gpuParticleStats().failures == 1 && optimized.gpuParticleStats().cpuParticleBytes > 0,
          "GPU failure did not recover through the existing renderer");
    host.failPass = false;
    optimized.releaseGpuParticles();
    draw(optimized, optimizedSurface, Kind::Cluster, particles, 1, particles.sampleMonotonicNs);
    check(optimized.gpuParticleStats().cpuParticleBytes == 0, "GPU retry did not retire CPU packing buffers");
    optimized.releaseGpuParticles();
    check(optimized.gpuParticleStats().residentBytes == 0, "idle GPU buffers retained");
    std::cout << "PASS: compact GPU snapshots, shader interpolation/color/AA, DPI, upload reuse, failure/retry, "
                 "28800-to-400 shrink, idle release and actual GPU timestamps.\n";
}

struct Host {
    struct Audio {
        CdAudioCallback callback;
        void* user;
    };

    struct Timer {
        CdTimerCallback callback;
        void* user;
        uint32_t interval;
    };

    CdServiceHostApi api{};
    cdsdk::BackgroundReferenceHost background{cdsdk::BackgroundReferenceHost::Mode::Deterministic};
    std::vector<uint32_t> snapshotCapacities;
    std::vector<uint32_t> snapshotTaskFlags;
    std::vector<uint64_t> snapshotPeriods;
    std::map<uint64_t, Audio> audio;
    std::map<uint64_t, Timer> timers;
    std::set<uint64_t> statuses;
    uint64_t now = 1000, token = 0;
    Host();
    void step(float volume, bool deliver = true);
};

Host::Host() {
    api.input.media.base.struct_size = sizeof(api);
    api.input.media.base.abi_version = 1;
    api.input.media.base.request_redraw = [](void*) {
    };
    api.input.media.base.unsubscribe = [](void* pointer, uint64_t token) {
        auto& host = *static_cast<Host*>(pointer);
        host.audio.erase(token);
        host.timers.erase(token);
        host.statuses.erase(token);
    };
    api.input.media.base.subscribe_timer = [](void* pointer, uint32_t interval, CdTimerCallback callback, void* user,
                                              uint64_t* token) -> CdResult {
        if (interval != 33 && interval != 16) {
            return CD_ERROR_ARGUMENT;
        }
        auto& host = *static_cast<Host*>(pointer);
        *token = ++host.token;
        host.timers.emplace(*token, Timer{callback, user, interval});
        return CD_OK;
    };
    api.query_service = [](void* context, const char* id, uint32_t version, void* output, uint32_t bytes) -> CdResult {
        if (version == 1 && !std::strcmp(id, CD_SERVICE_BACKGROUND) && bytes >= sizeof(CdBackgroundApi)) {
            *static_cast<CdBackgroundApi*>(output) = {
                sizeof(CdBackgroundApi),
                1,
                context,
                [](void* pointer, const CdBackgroundTaskDesc* desc, uint64_t* token) -> CdResult {
                    auto& host = *static_cast<Host*>(pointer);
                    host.snapshotCapacities.push_back(desc->snapshot_bytes);
                    host.snapshotTaskFlags.push_back(desc->flags);
                    host.snapshotPeriods.push_back(desc->period_ns);
                    const auto api = host.background.api();
                    return api.create(api.context, desc, token);
                },
                [](void* pointer, uint64_t token, const CdBackgroundCommand* command) -> CdResult {
                    const auto api = static_cast<Host*>(pointer)->background.api();
                    return api.submit(api.context, token, command);
                },
                [](void* pointer, uint64_t token, const CdBackgroundControl* control,
                   uint64_t* generation) -> CdResult {
                    const auto api = static_cast<Host*>(pointer)->background.api();
                    return api.control(api.context, token, control, generation);
                },
                [](void* pointer, uint64_t token, CdBackgroundSnapshot* snapshot) -> CdResult {
                    const auto api = static_cast<Host*>(pointer)->background.api();
                    return api.acquire(api.context, token, snapshot);
                },
                [](void* pointer, uint64_t token, CdBackgroundStats* stats) -> CdResult {
                    const auto api = static_cast<Host*>(pointer)->background.api();
                    return api.stats(api.context, token, stats);
                }};
            return CD_OK;
        }
        if (version == 1 && !std::strcmp(id, CD_SERVICE_ENVIRONMENT) && bytes >= sizeof(CdEnvironmentApi)) {
            *static_cast<CdEnvironmentApi*>(output) = {sizeof(CdEnvironmentApi), 1,
                                                       [](void* pointer, CdEnvironmentSnapshot* snapshot) -> CdResult {
                                                           snapshot->version = 1;
                                                           snapshot->monotonic_ms = static_cast<Host*>(pointer)->now;
                                                           snapshot->unix_ms = 1794672000000;
                                                           snapshot->theme = CD_ENV_THEME_DARK;
                                                           return CD_OK;
                                                       }};
            return CD_OK;
        }
        if (version == 1 && !std::strcmp(id, CD_SERVICE_FFT) && bytes >= sizeof(CdAudioServiceApi)) {
            *static_cast<CdAudioServiceApi*>(output) = {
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
                    host.statuses.insert(*token);
                    return CD_OK;
                }};
            return CD_OK;
        }
        return CD_ERROR_UNSUPPORTED;
    };
}

void Host::step(float volume, bool deliver) {
    now += 33;
    std::array<float, 63> values;
    values.fill(volume);
    if (deliver) {
        const auto subscriptions = audio;
        for (const auto& [id, watch] : subscriptions) {
            if (audio.contains(id)) {
                // Match Desktop's real FFT path: sample rate may be zero.
                watch.callback(watch.user, values.data(), uint32_t(values.size()), 0, 0);
            }
        }
    }
    const auto clock = timers;
    for (const auto& [id, timer] : clock) {
        if (timers.contains(id)) {
            timer.callback(timer.user, now);
        }
    }
    background.tick(double(now) / 1000);
}

Drive music(float energy, uint64_t beat = 1) {
    Drive result;
    result.energy = energy;
    result.strength = energy;
    result.beat = beat;
    result.bands.fill(energy);
    return result;
}

void musicReaction(const std::filesystem::path& output) {
    std::ofstream report(output / "music.csv");
    report << "kind,quiet_visible,loud_visible,quiet_side_peak_height,loud_side_peak_height,quiet_main_peak_height,"
              "loud_main_peak_height,beats\n";
    for (const auto kind : kKinds) {
        Model quiet(kind), loud(kind);
        check(quiet.frame().active && quiet.frame().visible >= defaultParticleCount(kind) / 2,
              "silent startup has a populated base spray");
        double quietHeight = 0, loudHeight = 0, quietMainHeight = 0, loudMainHeight = 0;
        const auto channels = nozzleCount(kind), mainStart = channels - mainNozzleCount(kind);
        for (int tick = 0; tick < 150; ++tick) {
            quiet.drive(music(.12f));
            loud.drive(music(1));
            quiet.advance(1. / 30);
            loud.advance(1. / 30);
            containment(quiet.frame());
            containment(loud.frame());
            if (tick > 90) {
                for (size_t i = 0; i < quiet.frame().count; ++i) {
                    const auto& particle = quiet.frame().particles[i];
                    if (particle.opacity > 0) {
                        auto& height = i % channels >= mainStart ? quietMainHeight : quietHeight;
                        height = std::max(height, 184. - particle.y);
                    }
                }
                for (size_t i = 0; i < loud.frame().count; ++i) {
                    const auto& particle = loud.frame().particles[i];
                    if (particle.opacity > 0) {
                        auto& height = i % channels >= mainStart ? loudMainHeight : loudHeight;
                        height = std::max(height, 184. - particle.y);
                    }
                }
            }
        }
        check(loud.frame().visible > quiet.frame().visible * 1.1, "music adds density above a continuous base");
        check(loudHeight > quietHeight + 20, "music adds physical spray height above the base");
        if (mainNozzleCount(kind)) {
            check(quietMainHeight > quietHeight + 10 && loudMainHeight > loudHeight + 10 &&
                      loudMainHeight > quietMainHeight + 5,
                  "the tall central crown retains a musical pressure lift and stays above the side jets");
        }
        check(loud.frame().beats == 1, "held sound never invents additional beats");
        const auto before = loud.frame().beats;
        loud.drive(music(.9f, 2));
        loud.advance(1. / 30);
        check(loud.frame().beats == before + 1 && loud.frame().pulse > .5f, "new bass onset gives a short burst");
        report << int(kind) << ',' << quiet.frame().visible << ',' << loud.frame().visible << ',' << quietHeight << ','
               << loudHeight << ',' << quietMainHeight << ',' << loudMainHeight << ',' << loud.frame().beats << '\n';
        // Abrupt callback loss removes only the music enhancement.
        for (int tick = 0; tick < 180; ++tick) {
            loud.advance(1. / 30);
        }
        check(
            loud.frame().active && loud.frame().visible > defaultParticleCount(kind) / 2 && loud.frame().energy < .001,
            "stale audio smoothly returns to a dense continuous base");
        loud.drive(music(1, 3));
        loud.advance(1. / 30);
        check(loud.frame().active && loud.frame().visible > defaultParticleCount(kind) / 2,
              "fresh music enhances the existing base");

        Host host;
        {
            const CdCreateContext create{
                sizeof(create), 1, pluginId(kind), "fft-delivery", "", &host.api.input.media.base, &host};
            Instance instance(create);
            check(host.snapshotCapacities.back() == frameSnapshotBytes(defaultParticleCount(kind)),
                  "snapshot pool allocation follows the real initial particle count");
            check(host.audio.size() == 1 && host.statuses.size() == 1, "one FFT and status subscription");
            std::vector<uint8_t> pixels(320 * 200 * 4);
            const CdFrame frame{sizeof(frame), 320, 200, 1280, uint64_t(pixels.size()), pixels.data(), 1};
            for (int tick = 0; tick < 80; ++tick) {
                host.step(tick % 12 < 4 ? .8f : .04f);
                check(instance.render(frame) == CD_OK, "real FFT ABI callback reaches background physics and renderer");
            }
            check(instance.physicsCounters()[0] > 30, "FFT callbacks drive physical simulation");
            const auto painted = std::count_if(pixels.begin(), pixels.end(), [](uint8_t byte) {
                return byte != 0;
            });
            check(painted > 1000, "music driven particles are visibly rendered");
            instance.setPaused(true);
            check(host.audio.empty() && host.statuses.empty() && host.timers.empty(), "hiding unsubscribes all input");
            const auto stopped = instance.physicsCounters()[0];
            for (int i = 0; i < 10; ++i) {
                host.step(1);
            }
            instance.render(frame);
            check(instance.physicsCounters()[0] == stopped, "hidden music causes no simulation");
            instance.setPaused(false);
            check(host.audio.size() == 1 && host.statuses.size() == 1, "showing resubscribes exactly once");
            for (int tick = 0; tick < 180; ++tick) {
                host.step(0, false);
                instance.render(frame);
            }
            const auto idle = instance.physicsCounters()[0];
            for (int tick = 0; tick < 10; ++tick) {
                host.step(0, false);
            }
            instance.render(frame);
            check(host.timers.size() == 1 && host.timers.begin()->second.interval == 16 &&
                      instance.physicsCounters()[0] > idle,
                  "silence stops audio processing while the independent base-spray presentation remains active");
            for (int tick = 0; tick < 12; ++tick) {
                host.step(.8f);
                instance.render(frame);
            }
            check(instance.physicsCounters()[0] > idle, "new FFT input wakes the host background lane");
        }
        host.step(0, false);
        check(host.audio.empty() && host.statuses.empty() && host.timers.empty() && host.background.retire(),
              "destroy retires all audio callbacks, timers and background model");
    }
}

void continuityAndLanding(const std::filesystem::path& output) {
    std::ofstream report(output / "continuity-and-landing.csv");
    report << "kind,minimum_visible,minimum_births_per_nozzle_per_half_second,ground_lifetime_s,bounce_height_px\n";
    for (const auto kind : kKinds) {
        Model model(kind);
        auto previous = std::make_unique<Frame>(model.frame());
        size_t minimumVisible = model.frame().visible;
        std::array<uint32_t, kMaximumNozzles> births{};
        const size_t nozzles = nozzleCount(kind);
        uint32_t minimumBirths = UINT32_MAX;
        bool landed = false, finished = false;
        double landingTime = 0, groundLife = 0, contactY = 0, minimumY = 200;
        for (int tick = 0; tick < 600; ++tick) {
            model.drive(music(tick % 30 < 15 ? 1.f : 0.f, uint64_t(tick / 30 + 1)));
            model.advance(1. / 60);
            const auto& frame = model.frame();
            containment(frame);
            minimumVisible = std::min(minimumVisible, size_t(frame.visible));
            for (size_t i = 0; i < frame.count; ++i) {
                const auto& old = previous->particles[i];
                const auto& current = frame.particles[i];
                if (current.opacity > 0 && current.landingAge < 0 && (old.opacity == 0 || old.landingAge >= 0)) {
                    ++births[i % nozzles];
                }
            }
            if (tick % 30 == 29) {
                for (size_t i = 0; i < nozzles; ++i) {
                    minimumBirths = std::min(minimumBirths, births[i]);
                    check(births[i] > 0, "every nozzle keeps emitting through sudden musical changes");
                }
                births.fill(0);
            }
            const auto& first = frame.particles[0];
            if (!landed && first.opacity > 0 && first.landingAge >= 0) {
                landed = true;
                landingTime = tick / 60.;
                contactY = first.y;
            } else if (landed && !finished) {
                if (first.opacity == 0 || first.landingAge < 0) {
                    groundLife = tick / 60. - landingTime;
                    check(groundLife >= .98 && groundLife <= 1.04, "disappear one second after actual first landing");
                    finished = true;
                } else {
                    minimumY = std::min(minimumY, double(first.y));
                    if (first.landingAge < .74) {
                        check(first.opacity > .99f, "retain full visibility before the final quarter-second fade");
                    }
                }
            }
            *previous = frame;
        }
        check(minimumVisible >= defaultParticleCount(kind) / 2, "music never gates off the dense base fountain");
        check(landed && finished && contactY - minimumY > 1,
              "actual Box2D floor contact produces an observable elastic bounce");
        report << int(kind) << ',' << minimumVisible << ',' << minimumBirths << ',' << groundLife << ','
               << contactY - minimumY << '\n';
    }
}

void individualFrequencies(const std::filesystem::path& output) {
    Model baseline(Kind::Wave, {.count = 400}), tone(Kind::Wave, {.count = 400});
    std::set<float> frequencies;
    std::vector<float> identities;
    for (size_t i = 0; i < tone.frame().count; ++i) {
        identities.push_back(tone.frame().particles[i].frequencyHz);
        frequencies.insert(identities.back());
    }
    check(frequencies.size() == 400, "every particle has its own stable frequency identity");
    Drive drive;
    drive.bands[10] = 1;
    // Zero global energy deliberately proves that individual motion isn't a group envelope.
    for (int i = 0; i < 30; ++i) {
        tone.drive(drive);
        baseline.advance(1. / 60);
        tone.advance(1. / 60);
    }
    size_t excited = 0, silent = 0, moved = 0;
    std::ofstream report(output / "individual-frequencies.csv");
    report << "particle,nozzle,hz,spectrum,delta_y\n";
    for (size_t i = 0; i < tone.frame().count; ++i) {
        const auto& particle = tone.frame().particles[i];
        check(particle.frequencyHz == identities[i], "motion and recycling retain frequency identity");
        const double difference = particle.y - baseline.frame().particles[i].y;
        excited += particle.spectrum > .1f ? 1 : 0;
        silent += particle.spectrum < .001f ? 1 : 0;
        moved += particle.spectrum > .1f && std::abs(difference) > .01 ? 1 : 0;
        report << i << ',' << i % 7 << ',' << particle.frequencyHz << ',' << particle.spectrum << ',' << difference
               << '\n';
    }
    check(excited > 2 && excited < 40 && silent > 350 && moved > 0,
          "an isolated FFT band affects individual particles inside shared nozzles, not the whole fountain");
    drive.sampleRate = 16000;
    drive.bands.fill(1);
    for (int i = 0; i < 60; ++i) {
        tone.drive(drive);
        tone.advance(1. / 60);
    }
    for (size_t i = 0; i < tone.frame().count; ++i) {
        const auto& particle = tone.frame().particles[i];
        check(particle.frequencyHz == identities[i], "source sample rate never reassigns particle identity");
        if (particle.frequencyHz > 7680) {
            check(particle.spectrum == 0, "frequencies beyond the source ceiling remain unexcited");
        }
    }
}

void landingWallTime() {
    for (const float speed : {.5f, 1.f, 1.5f}) {
        Model model(Kind::Column, {.count = 400, .speed = speed});
        double contact = -1;
        bool finished = false;
        for (int tick = 0; tick < 720; ++tick) {
            model.advance(1. / 60);
            const auto& particle = model.frame().particles[0];
            if (contact < 0 && particle.landingAge >= 0) {
                contact = tick / 60.;
            } else if (contact >= 0 && (particle.opacity == 0 || particle.landingAge < 0)) {
                const double elapsed = tick / 60. - contact;
                check(elapsed >= .96 && elapsed <= 1.04,
                      "one real second after landing regardless of motion-speed setting");
                finished = true;
                break;
            }
        }
        check(finished, "landing lifetime completes at each configured speed");
    }
}

void rhythmicAccents(const std::filesystem::path& output) {
    std::ofstream report(output / "rhythm-contrast.csv");
    report << "kind,steady_luminance,beat_luminance,peak_accent,released_accent\n";
    for (const auto kind : kKinds) {
        Model model(kind, {.count = 400});
        Drive drive = music(.7f);
        drive.rawValid = 1;
        drive.rawBands.fill(.05f);
        for (int i = 0; i < 90; ++i) {
            model.drive(drive);
            model.advance(1. / 60);
        }
        check(model.frame().accentMean < .003f, "held spectrum does not sustain a false beat flash");
        Renderer renderer;
        renderer.configure(appearance(kind, "dark"), true);
        std::vector<uint8_t> pixels(320 * 200 * 4);
        const CdFrame frame{sizeof(frame), 320, 200, 1280, uint64_t(pixels.size()), pixels.data(), 1};
        const auto luminance = [&]() {
            check(renderer.render(kind, model.frame(), frame, {}), "render individual onset accents");
            uint64_t sum = 0;
            for (size_t i = 0; i < pixels.size(); i += 4) {
                sum += pixels[i] + pixels[i + 1] + pixels[i + 2];
            }
            return sum;
        };
        const auto steady = luminance();
        drive.beat = 2;
        drive.strength = 1;
        drive.rawBands.fill(.2f);
        model.drive(drive);
        model.advance(1. / 60);
        const auto peak = model.frame().accentMean;
        const auto beat = luminance();
        check(peak > .45f && beat > steady * 1.35,
              "a new onset produces an immediate visible pulse, not just a changed long-term height");
        for (int i = 0; i < 20; ++i) {
            model.drive(drive);
            model.advance(1. / 60);
        }
        check(model.frame().accentMean < .03f, "transient releases between beats despite a held loud spectrum");
        report << int(kind) << ',' << steady << ',' << beat << ',' << peak << ',' << model.frame().accentMean << '\n';
        drive.rawBands.fill(.05f);
        model.drive(drive);
        model.advance(1. / 60);
        drive.rawBands.fill(.2f);
        model.drive(drive);
        model.advance(1. / 60);
        ++drive.beat;
        model.drive(drive);
        model.advance(1. / 60);
        size_t bassAccents = 0;
        for (const auto& particle : model.frame().particles) {
            bassAccents += particle.opacity > 0 && particle.frequencyHz < 280 && particle.accent > .7f ? 1 : 0;
        }
        check(bassAccents > 10,
              "a delayed strong bass beat upgrades the earlier spectral onset instead of being suppressed");
    }
}

void recordedMusic(const std::filesystem::path& output, const std::filesystem::path& input) {
    std::ifstream source(input);
    check(bool(source), "recorded desktop FFT file is readable");
    std::vector<std::array<float, 63>> samples;
    std::string line;
    while (samples.size() < 40 && std::getline(source, line)) {
        if (line.size() > 4096) {
            continue;
        }
        const auto start = line.find(" fft=");
        if (start == std::string::npos) {
            continue;
        }
        auto csv = line.substr(start + 5);
        std::replace(csv.begin(), csv.end(), ',', ' ');
        std::istringstream values(csv);
        std::array<float, 63> sample{};
        bool valid = true;
        for (auto& value : sample) {
            valid &= bool(values >> value) && std::isfinite(value) && value >= 0 && value <= 1;
        }
        if (valid) {
            samples.push_back(sample);
        }
    }
    check(samples.size() >= 6, "capture at least six real desktop FFT snapshots");
    std::ofstream report(output / "live-music-comparison.csv");
    report << "kind,source_frames,silent_height_px,music_height_px,silent_count,music_count\n";
    for (const auto kind : kKinds) {
        Model silent(kind), live(kind);
        beatmachine::AudioMotion detector;
        double quietHeight = 0, liveHeight = 0, quietCount = 0, liveCount = 0;
        size_t measured = 0;
        for (size_t sample = 0; sample < samples.size(); ++sample) {
            detector.feed(samples[sample], 0);
            for (int step = 0; step < 15; ++step) {
                detector.advance(1. / 30, false, 1.8);
                const auto& signal = detector.signal();
                Drive drive;
                drive.energy = float(std::max({signal.bass, signal.middle, signal.high}));
                drive.strength = float(signal.strength);
                drive.beat = signal.beat;
                for (size_t i = 0; i < drive.bands.size(); ++i) {
                    drive.bands[i] = spectrumResponse(samples[sample][i], 1.8);
                }
                live.drive(drive);
                silent.advance(1. / 30);
                live.advance(1. / 30);
                containment(silent.frame());
                containment(live.frame());
                if (sample >= samples.size() / 2) {
                    const auto height = [](const Frame& frame) {
                        double top = 0;
                        for (size_t i = 0; i < frame.count; ++i) {
                            if (frame.particles[i].opacity > 0) {
                                top = std::max(top, 184. - frame.particles[i].y);
                            }
                        }
                        return top;
                    };
                    quietHeight += height(silent.frame());
                    liveHeight += height(live.frame());
                    quietCount += silent.frame().visible;
                    liveCount += live.frame().visible;
                    ++measured;
                }
            }
        }
        check(measured > 0, "live comparison has settled samples");
        quietHeight /= measured;
        liveHeight /= measured;
        report << int(kind) << ',' << samples.size() << ',' << quietHeight << ',' << liveHeight << ','
               << quietCount / measured << ',' << liveCount / measured << '\n';
        check(liveHeight >= quietHeight + 15 && liveHeight >= quietHeight * 1.2,
              "recorded user music produces a clearly larger spray than silence");
    }
}

void lifecycle() {
    for (const auto kind : kKinds) {
        Host host;
        {
            const CdCreateContext create{sizeof(create), 1, pluginId(kind), "lifecycle", "", &host.api.input.media.base,
                                         &host};
            Instance instance(create);
            const CdSettingValue steady{sizeof(steady), CD_SETTING_TOGGLE, "music_reactive", 0};
            check(instance.applySettings(&steady, 1) == CD_OK, "optional continuous spray mode");
            check(instance.settings.at("show_background").integer == 0, "transparent background default");
            std::vector<uint8_t> pixels(320 * 200 * 4);
            const CdFrame frame{sizeof(frame), 320, 200, 1280, uint64_t(pixels.size()), pixels.data(), 1};
            host.background.tick(1);
            host.background.tick(1.04);
            check(instance.render(frame) == CD_OK, "first background frame");
            const auto first = instance.physicsCounters()[0];
            const CdSettingValue whole{sizeof(whole), CD_SETTING_CHOICE, "lighting_mode", 0, 0, "whole"};
            check(instance.applySettings(&whole, 1) == CD_OK && instance.settings.at("lighting_mode").text == "whole",
                  "the host settings API selects synchronized whole-fountain lighting");
            host.background.tick(1.04);
            instance.render(frame);
            check(instance.physicsCounters()[0] == first, "lighting pattern changes do not reset or step physics");
            const CdSettingValue unsupported{sizeof(unsupported), CD_SETTING_CHOICE, "lighting_mode", 0, 0, "invalid"};
            check(instance.applySettings(&unsupported, 1) != CD_OK &&
                      instance.settings.at("lighting_mode").text == "whole",
                  "unsupported lighting patterns leave the current valid selection intact");
            instance.setPaused(true);
            host.background.tick(2);
            instance.render(frame);
            check(instance.physicsCounters()[0] == first, "hidden instances do not simulate");
            instance.setPaused(false);
            host.background.tick(2.04);
            host.background.tick(2.08);
            instance.render(frame);
            check(instance.physicsCounters()[0] > first, "visible instance resumes");
            const CdSettingValue reduced{sizeof(reduced), CD_SETTING_TOGGLE, "reduced_motion", 1};
            check(instance.applySettings(&reduced, 1) == CD_OK, "reduced motion setting");
            const auto before = instance.physicsCounters()[0];
            host.background.tick(3);
            instance.render(frame);
            check(instance.physicsCounters()[0] == before, "reduced motion suspends periodic work");
            const CdSettingValue invalid{sizeof(invalid), CD_SETTING_INTEGER, "particle_count", kMaximumParticles + 1};
            check(instance.applySettings(&invalid, 1) != CD_OK, "bad settings leave current instance intact");
            const CdSettingValue resume{sizeof(resume), CD_SETTING_TOGGLE, "reduced_motion", 0};
            instance.applySettings(&resume, 1);
            const CdSettingValue color{sizeof(color), CD_SETTING_COLOR, "accent", 0xD785BFFF};
            check(instance.applySettings(&color, 1) == CD_OK, "custom particle color");
            host.background.tick(3.04);
            instance.render(frame);
            check(instance.physicsCounters()[0] >= before, "appearance does not restart simulation");
        }
        host.background.tick(4);
        check(host.background.retire(), "destruction disposes model and retires callbacks safely");

        Host coldHost;
        {
            const CdCreateContext create{
                sizeof(create), 1, pluginId(kind), "initially-paused", "", &coldHost.api.input.media.base, &coldHost};
            Instance instance(create);
            instance.setPaused(true);
            coldHost.background.tick(1);
            std::vector<uint8_t> pixels(320 * 200 * 4);
            const CdFrame frame{sizeof(frame), 320, 200, 1280, uint64_t(pixels.size()), pixels.data(), 1};
            check(instance.render(frame) == CD_OK && instance.physicsCounters()[2] == defaultParticleCount(kind),
                  "an initially paused instance publishes a bounded static snapshot");
        }
        coldHost.background.tick(2);
        check(coldHost.background.retire(), "initially paused model safely retires");
    }
}

void densitySettings() {
    for (const auto kind : {Kind::Column, Kind::ChaseWide, Kind::ClusterWide, Kind::WeaveWide, Kind::ChaseUltraWide}) {
        Host host;
        {
            const CdCreateContext create{sizeof(create), 1, pluginId(kind), "density", "", &host.api.input.media.base,
                                         &host};
            Instance instance(create);
            const auto width = uint32_t(sceneWidth(kind));
            std::vector<uint8_t> pixels(size_t(width) * 200 * 4);
            const CdFrame frame{sizeof(frame), width, 200, width * 4, uint64_t(pixels.size()), pixels.data(), 1};
            const CdSettingValue saved{sizeof(saved), CD_SETTING_INTEGER, "particle_count", baseParticleCount(kind)};
            check(instance.applySettings(&saved, 1) == CD_OK, "existing saved base counts are accepted");
            host.background.tick(1);
            host.background.tick(1.04);
            check(instance.render(frame) == CD_OK && instance.physicsCounters()[2] == defaultParticleCount(kind),
                  "existing counts automatically gain the default 1.5x physical particles");
            const CdSettingValue original{sizeof(original), CD_SETTING_NUMBER, "particle_density", 0, 1};
            check(instance.applySettings(&original, 1) == CD_OK, "density can return to original count");
            host.background.tick(1.08);
            instance.render(frame);
            host.background.tick(1.09);
            instance.render(frame);
            check(instance.physicsCounters()[2] == baseParticleCount(kind), "density controls real body count");
            check(host.snapshotCapacities.back() == frameSnapshotBytes(baseParticleCount(kind)),
                  "lower density releases the former larger snapshot pool");
            const std::array<CdSettingValue, 4> maximum{
                {{sizeof(CdSettingValue), CD_SETTING_INTEGER, "particle_count", maximumBaseParticles(kind)},
                 {sizeof(CdSettingValue), CD_SETTING_NUMBER, "particle_density", 0, 3},
                 {sizeof(CdSettingValue), CD_SETTING_NUMBER, "particle_radius", 0, 2.4},
                 {sizeof(CdSettingValue), CD_SETTING_NUMBER, "motion_speed", 0, 3}}};
            check(instance.applySettings(maximum.data(), uint32_t(maximum.size())) == CD_OK,
                  "all four doubled setting limits are accepted together");
            host.background.tick(1.12);
            instance.render(frame);
            host.background.tick(1.13);
            check(instance.render(frame) == CD_OK && instance.physicsCounters()[2] == maximumParticles(kind),
                  "expanded settings create every requested physical particle without truncation");
            check(host.snapshotCapacities.back() == frameSnapshotBytes(maximumParticles(kind)),
                  "expanded settings allocate the complete required snapshot capacity");
            const std::array<CdSettingValue, 2> minimum{
                {{sizeof(CdSettingValue), CD_SETTING_INTEGER, "particle_count", 400},
                 {sizeof(CdSettingValue), CD_SETTING_NUMBER, "particle_density", 0, 1}}};
            instance.setPaused(true);
            check(instance.applySettings(minimum.data(), uint32_t(minimum.size())) == CD_OK,
                  "a hidden instance can replace its maximum pool with the minimum configuration");
            host.background.tick(1.16);
            instance.setPaused(false);
            host.background.tick(1.20);
            instance.render(frame);
            host.background.tick(1.24);
            check(instance.render(frame) == CD_OK && instance.physicsCounters()[2] == 400 &&
                      host.snapshotCapacities.back() == frameSnapshotBytes(400),
                  "resumed minimum pool starts with the matching count, without oversized first frames");
            const CdSettingValue invalid{sizeof(invalid), CD_SETTING_NUMBER, "particle_density", 0, 3.01};
            check(instance.applySettings(&invalid, 1) != CD_OK, "density cannot exceed its bounded pool budget");
        }
        host.background.tick(2);
        check(host.background.retire(), "density changes safely retire replaced physics pools");
        check(std::all_of(host.snapshotTaskFlags.begin(), host.snapshotTaskFlags.end(),
                          [](uint32_t flags) {
                              return flags == CD_BACKGROUND_DISPLAY_PACED;
                          }),
              "Initial and replacement fountain tasks retain display pacing");
        check(std::all_of(host.snapshotPeriods.begin(), host.snapshotPeriods.end(),
                          [](uint64_t period) {
                              return period == 20000000;
                          }),
              "Initial and replacement fountain tasks use a 20ms period");
    }
}

void expandedLimits(const std::filesystem::path& output) {
    densitySettings();
    check(frameSnapshotBytes(kMaximumParticles) <= CD_BACKGROUND_SNAPSHOT_BYTES,
          "maximum particle transport remains within the host snapshot budget");
    std::vector<std::byte> truncated(sizeof(FrameHeader));
    FrameHeader header;
    header.count = kMaximumParticles;
    std::memcpy(truncated.data(), &header, sizeof(header));
    Frame decoded;
    check(!readFrameSnapshot(truncated, kMaximumParticles, decoded), "truncated particle snapshots are rejected");
    std::ofstream report(output / "expanded-limits.csv");
    report << "particles,radius,speed,model_mean_ms,physics_mean_ms,frame_particle_bytes,snapshot_capacity_bytes\n";
    for (const auto count : {7200u, kMaximumParticles}) {
        const float radius = count == 7200 ? 1.2f : 2.4f;
        const float speed = count == 7200 ? 1.5f : 3.f;
        Model model(Kind::ChaseUltraWide, {.count = count, .radius = radius, .speed = speed}, true);
        const auto startPhysics = model.frame().physicsNs;
        const auto started = std::chrono::steady_clock::now();
        for (int tick = 0; tick < 60; ++tick) {
            model.advance(1. / 60);
            containment(model.frame());
        }
        const double mean =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() / 60;
        const double physics = double(model.frame().physicsNs - startPhysics) / 60e6;
        check(model.frame().count == count && model.frame().particles.size() == count,
              "frame storage follows actual particle count");
        report << count << ',' << radius << ',' << speed << ',' << mean << ',' << physics << ','
               << model.frame().particles.size() * sizeof(Particle) << ',' << frameSnapshotBytes(count) << '\n';
        std::cout << "particles=" << count << " model_cpu_wall_mean_ms=" << mean
                  << " physics_cpu_wall_mean_ms=" << physics << '\n';
    }
}
}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        check(argc >= 2 && argc <= 4, "pass the fixed Testing/particle-fountains directory");
        const std::filesystem::path output(argv[1]);
        std::filesystem::create_directories(output);
        if (argc == 3 && std::wstring(argv[2]) == L"--choreography") {
            choreography(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--expanded-limits") {
            expandedLimits(output);
            std::cout << "PASS: doubled settings, real particle counts, bounded transport and CPU timing.\n";
            return 0;
        }
        if (argc == 4 && std::wstring(argv[2]) == L"--live-replay") {
            recordedMusic(output, argv[3]);
            std::cout << "PASS: actual desktop FFT replay compared against silence for all eight fountains.\n";
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--parity") {
            optimizedPhysics(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--rendering") {
            interpolatedPresentation();
            singleSourceRays();
            wideCompositions();
            filledTallCurtain();
            coloredLights();
            rendering(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--replay") {
            replaySignatures(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--timings") {
            timingBreakdown(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--gpu-particles") {
            gpuParticlePipeline(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--fixed-rate") {
            fixedRate(output);
            interpolatedPresentation();
            landingWallTime();
            densitySettings();
            std::cout << "PASS: 50Hz fixed steps, display independence, bounded catch-up, interpolation and landing.\n";
            return 0;
        }
        if (argc == 4 && std::wstring(argv[2]) == L"--partition-timings") {
            const auto capacity = std::stoul(argv[3]);
            check(capacity >= 128 && capacity <= 8192, "invalid partition benchmark capacity");
            timingBreakdown(output, uint32_t(capacity));
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--publication") {
            publicationBenchmark(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--sleeping-pool") {
            sleepingPoolBenchmark(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--batched-advance") {
            batchedAdvanceBenchmark(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--snapshot-view") {
            snapshotViewBenchmark(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--memory-profile") {
            memoryProfile(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--body-batch") {
            bodyBatchBenchmark(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--impulse-lookup") {
            impulseLookupBenchmark(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--partition-sweep") {
            partitionSweep(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--world-budget") {
            sharedWorldBudget();
            std::cout << "PASS: full particles and trajectories up to 28800 with only 3-4 Box2D worlds available.\n";
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--motion") {
            motionPreviews(output);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--random-motion") {
            motionPreviews(output, 480, true);
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--lifecycle") {
            lifecycle();
            densitySettings();
            gpuRendering(output);
            std::cout << "PASS: plugin lifecycle, density settings and native GPU batches.\n";
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--random") {
            randomizedChoreography(output);
            rendering(output);
            musicReaction(output);
            continuityAndLanding(output);
            rhythmicAccents(output);
            lifecycle();
            densitySettings();
            gpuRendering(output);
            std::cout
                << "PASS: randomized phrases, continuity, music, landing, lifecycle, DPI bounds and GPU batches.\n";
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--audio-pacing") {
            repeatedAudio(output);
            musicReaction(output);
            rhythmicAccents(output);
            lifecycle();
            gpuRendering(output);
            std::cout << "PASS: paced FFT delivery, beat accents, source loss, pause/resume and GPU rendering.\n";
            return 0;
        }
        if (argc == 3 && std::wstring(argv[2]) == L"--merged") {
            interpolatedPresentation();
            singleSourceRays();
            wideCompositions();
            filledTallCurtain();
            coloredLights();
            optimizedPhysics(output);
            randomizedChoreography(output);
            rendering(output);
            musicReaction(output);
            continuityAndLanding(output);
            rhythmicAccents(output);
            lifecycle();
            densitySettings();
            gpuRendering(output);
            std::cout << "PASS: merged multi-nozzle fountains, equivalent optimized physics, music, bounds and GPU "
                         "batches.\n";
            return 0;
        }
        interpolatedPresentation();
        singleSourceRays();
        wideCompositions();
        filledTallCurtain();
        coloredLights();
        randomizedChoreography(output);
        choreography(output);
        rendering(output);
        if (argc == 3 && std::wstring(argv[2]) == L"--previews") {
            return 0;
        }
        musicReaction(output);
        continuityAndLanding(output);
        individualFrequencies(output);
        landingWallTime();
        rhythmicAccents(output);
        simulation(output);
        lifecycle();
        densitySettings();
        gpuRendering(output);
        std::cout << "PASS: eight fountains, bounded Box2D worlds, fixed steps, recycling, native previews, four-side "
                     "DPI margins, pause/resume, safe retirement, one GPU batch and zero CPU frame copies.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
