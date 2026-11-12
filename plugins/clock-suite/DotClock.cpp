#include "plugins/clock-suite/DotClock.h"

#include <CyberCanvas/Canvas.h>
#include <CyberCanvas/Physics2D.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <string>

#include "plugins/clock-suite/Clock.h"

namespace clockplugin {
namespace {
constexpr unsigned narrow[10][7]{
    {7, 5, 5, 5, 5, 5, 7}, {2, 6, 2, 2, 2, 2, 7}, {7, 1, 1, 7, 4, 4, 7}, {7, 1, 1, 7, 1, 1, 7}, {5, 5, 5, 7, 1, 1, 1},
    {7, 4, 4, 7, 1, 1, 7}, {7, 4, 4, 7, 5, 5, 7}, {7, 1, 1, 2, 2, 2, 2}, {7, 5, 5, 7, 5, 5, 7}, {7, 5, 5, 7, 1, 1, 7}};
constexpr unsigned broad[10][7]{{14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},  {14, 17, 1, 2, 4, 8, 31},
                                {30, 1, 1, 14, 1, 1, 30},     {2, 6, 10, 18, 31, 2, 2}, {31, 16, 16, 30, 1, 1, 30},
                                {14, 16, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},   {14, 17, 17, 14, 17, 17, 14},
                                {14, 17, 17, 15, 1, 1, 14}};

uint32_t rgba(CdColor color) {
    return uint32_t(color.r) << 24 | uint32_t(color.g) << 16 | uint32_t(color.b) << 8 | color.a;
}

uint32_t complementaryInk(CdColor source, uint32_t surface) {
    const int low = std::min({source.r, source.g, source.b});
    const int high = std::max({source.r, source.g, source.b});
    if (high - low < 20) {
        return 0xE7902FFF;
    }
    // Rotate the hue by 180 degrees while retaining saturation. Limit its
    // brightness on light panels so the complementary particles stay visible.
    const int background =
        (int(surface >> 24) * 299 + int((surface >> 16) & 255) * 587 + int((surface >> 8) & 255) * 114) / 1000;
    const double scale = double(background > 160 ? 210 : 240) / high;
    const auto channel = [&](int value) {
        return uint8_t(std::lround((low + high - value) * scale));
    };
    return rgba({channel(source.r), channel(source.g), channel(source.b), 255});
}
}  // namespace

struct DotClock::Impl {
    std::unique_ptr<cybercanvas::physics::World> world;
    std::array<cybercanvas::physics::Body, 2> digits{};
    std::array<cybercanvas::physics::Joint, 2> anchors{};
    cybercanvas::physics::Body ground{};
    std::array<double, 2> offsets{};
    std::array<cybercanvas::physics::Body, 45> bodies{};
    std::array<uint64_t, 45> born{};
    std::array<DotParticle, 45> samples{};
    std::mt19937 random{std::random_device{}()};
    size_t count = 0;
    int previousSecond = -1;
    double dropHeight = 0, floorY = 0;
    bool round = false, enabled = false, configured = false;
    uint64_t last = 0, bounceUntil = 0;

    void clearParticles() {
        if (world) {
            for (auto& body : bodies) {
                if (world->valid(body)) {
                    world->destroy(body);
                }
                body = {};
            }
        }
        born.fill(0);
        count = 0;
    }

    void retire(uint64_t now) {
        if (!world) {
            return;
        }
        for (size_t slot = 0; slot < bodies.size(); ++slot) {
            if (world->valid(bodies[slot]) && now - born[slot] >= 2000) {
                world->destroy(bodies[slot]);
                bodies[slot] = {};
            }
        }
    }

    void capture(uint64_t now) {
        count = 0;
        if (!world) {
            return;
        }
        for (size_t slot = 0; slot < bodies.size(); ++slot) {
            if (!world->valid(bodies[slot])) {
                continue;
            }
            const auto position = world->state(bodies[slot]).position;
            const auto age = now - born[slot];
            const double opacity = age < 1850 ? 1 : double(2000 - age) / 150;
            samples[count++] = {position.x * 10, position.y * 10, opacity};
        }
    }

    void burst(int second, uint64_t now) {
        using namespace cybercanvas::physics;
        if (!world) {
            WorldOptions options;
            options.gravity = {0, 40};
            options.fixedStep = 1. / 120;
            options.substeps = 2;
            options.maximumSteps = 6;
            options.maximumBodies = 48;
            options.maximumDynamicBodies = 47;
            options.maximumJoints = 2;
            options.maximumShapes = 96;
            options.collectEvents = false;
            world = std::make_unique<World>(options);
            ground = world->createBody({.type = BodyType::Static});
            if (dropHeight > 0) {
                // Collision-only floor and side limits keep the complete particle
                // motion inside the seconds area; none of these shapes is drawn.
                const double bottom = floorY * .1;
                const double center = (floorY - dropHeight) * .05;
                const double halfHeight = (floorY + dropHeight) * .05 + .08;
                world->box(ground, {.379, .04}, {.339, bottom + .04}, 0, {.friction = .8, .restitution = .1});
                world->box(ground, {.04, halfHeight}, {-.04, center}, 0, {.friction = .4});
                world->box(ground, {.04, halfHeight}, {.718, center}, 0, {.friction = .4});
            }
        }
        for (size_t index = 0; index < digits.size(); ++index) {
            if (world->valid(anchors[index])) {
                world->destroy(anchors[index]);
            }
            if (world->valid(digits[index])) {
                world->destroy(digits[index]);
            }
            // Each second digit is an anchored compound rigid body. Its lit
            // dots are colliders, so particles can pass through its holes.
            digits[index] = world->createBody({.position = {index * .4, 0}, .gravityScale = 0, .fixedRotation = true});
            const int digit = index == 0 ? second / 10 : second % 10;
            for (int row = 0; row < 7; ++row) {
                for (int column = 0; column < 3; ++column) {
                    if (!(narrow[digit][row] & (1u << (2 - column)))) {
                        continue;
                    }
                    const cybercanvas::Point center{column * .1 + .039, row * .1 + .039};
                    if (round) {
                        world->circle(digits[index], center, .039, {.density = 80, .restitution = .55});
                    } else {
                        world->box(digits[index], {.039, .039}, center, 0, {.density = 80, .restitution = .55});
                    }
                }
            }
            anchors[index] = world->mouse(ground, digits[index], {index * .4, 0}, 10000, 12, .65);
            const int previous = index == 0 ? previousSecond / 10 : previousSecond % 10;
            if (digit != previous) {
                world->velocity(digits[index], {0, -3.2});
            }
        }
        const size_t emitted = dropHeight > 0 ? size_t(std::uniform_int_distribution<int>(8, 15)(random)) : 0;
        std::uniform_real_distribution<double> jitter(-.012, .012);
        std::uniform_real_distribution<double> drift(-.08, .08);
        size_t slot = 0;
        for (size_t index = 0; index < emitted; ++index) {
            while (slot < bodies.size() && world->valid(bodies[slot])) {
                ++slot;
            }
            if (slot == bodies.size()) {
                break;
            }
            const double x = .055 + (index % 5) * .14 + jitter(random);
            const double y = -(dropHeight - .35 - (index / 5) * .72) * .1 + jitter(random) * .2;
            bodies[slot] = world->createBody(
                {.position = {x, y}, .velocity = {drift(random), .1}, .linearDamping = .1, .bullet = true});
            world->circle(bodies[slot], {}, .032, {.density = .4, .friction = .4, .restitution = .4});
            born[slot] = now;
            ++slot;
        }
    }

    void configure(double height, double bottom, bool circles) {
        if (!configured || std::abs(height - dropHeight) > .0001 || std::abs(bottom - floorY) > .0001 ||
            circles != round) {
            clearParticles();
            world.reset();
            digits = {};
            anchors = {};
            offsets.fill(0);
            dropHeight = height;
            floorY = bottom;
            round = circles;
            bounceUntil = 0;
            configured = true;
        }
    }
};

DotClock::DotClock() : impl_(std::make_unique<Impl>()) {}

DotClock::~DotClock() = default;

void DotClock::reset() {
    impl_ = std::make_unique<Impl>();
}

std::span<const DotParticle> DotClock::particles() const {
    return {impl_->samples.data(), impl_->count};
}

double DotClock::secondsOffset(size_t digit) const {
    return digit < impl_->offsets.size() ? impl_->offsets[digit] : 0;
}

bool DotClock::update(Time time, const Options& options, uint64_t now, bool enabled) {
    auto& p = *impl_;
    p.enabled = enabled && options.seconds;
    if (!p.enabled || p.previousSecond < 0 || now < p.last) {
        p.clearParticles();
        p.world.reset();
        p.digits = {};
        p.anchors = {};
        p.offsets.fill(0);
        p.previousSecond = time.second;
        p.last = now;
        p.bounceUntil = 0;
        return false;
    }
    if (p.world && (p.count || p.last < p.bounceUntil)) {
        p.world->advance(std::min(.05, double(now - p.last) / 1000));
    }
    p.retire(now);
    if (time.second != p.previousSecond && p.configured) {
        p.burst(time.second, now);
        p.bounceUntil = now + 180;
    }
    if (p.world) {
        for (size_t index = 0; index < p.digits.size(); ++index) {
            if (now >= p.bounceUntil) {
                p.world->teleport(p.digits[index], {index * .4, 0});
                p.world->velocity(p.digits[index], {});
                p.offsets[index] = 0;
            } else {
                p.offsets[index] = std::clamp(p.world->state(p.digits[index]).position.y * 10, -.35, .35);
            }
        }
    }
    p.previousSecond = time.second;
    p.last = now;
    p.capture(now);
    if (now >= p.bounceUntil) {
        p.offsets.fill(0);
    }
    return p.count > 0 || now < p.bounceUntil;
}

void DotClock::draw(cybercanvas::Canvas& canvas, std::wstring_view text, cybercanvas::Rect box, const Options& options,
                    bool round, bool wide, bool secondsOnly) {
    const bool split = wide && text.size() == 8;
    const auto primary = split ? text.substr(0, 5) : text;
    const int digitWidth = wide ? 5 : 3;
    int columns = -1;
    for (const auto character : primary) {
        columns += character == L':' ? 2 : digitWidth + 1;
    }
    const double secondsScale = .66;
    const double units = split ? columns + 2 + 6.78 * secondsScale : columns - .22;
    const double pitch = std::min(box.width / units, box.height / 8.) * options.sizePercent / 100.;
    if (pitch <= 0) {
        return;
    }
    double x = box.x + (box.width - units * pitch) / 2;
    const double y = box.y + (box.height - pitch * 6.78) / 2;
    if (secondsOnly) {
        impl_->configure(0, 0, round);
    }
    const auto run = [&](std::wstring_view value, double left, double top, double cell, int width, CdColor ink,
                         bool seconds) {
        size_t digit = 0;
        for (const auto character : value) {
            const bool colon = character == L':';
            const double offset = seconds && !colon ? secondsOffset(digit++) * cell : 0;
            for (int row = 0; row < 7; ++row) {
                for (int column = 0; column < (colon ? 1 : width); ++column) {
                    const bool lit =
                        colon ? row == 2 || row == 4
                              : ((width == 5 ? broad : narrow)[std::clamp(int(character - L'0'), 0, 9)][row] &
                                 (1u << (width - 1 - column))) != 0;
                    if (colon && !lit) {
                        continue;
                    }
                    auto color = lit ? rgba(ink) : options.appearance.track;
                    if (!lit) {
                        color = (color & 0xFFFFFF00) | (options.appearance.background ? 120 : 20);
                    }
                    const double side = cell * .78;
                    canvas.box(left + column * cell, top + row * cell + (lit ? offset : 0), side, side,
                               round ? side / 2 : .2, color);
                }
            }
            left += (colon ? 2 : width + 1) * cell;
        }
    };
    run(primary, x, y, pitch, digitWidth, options.primary, secondsOnly);
    if (split) {
        x += (columns + 2) * pitch;
        const double cell = pitch * secondsScale, secondsY = y + 6.78 * pitch * (1 - secondsScale);
        impl_->configure((secondsY - box.y) / cell, (box.y + box.height - secondsY) / cell, round);
        run(text.substr(6), x, secondsY, cell, 3, options.accent, true);
        if (impl_->count) {
            const auto ink = complementaryInk(options.accent, options.appearance.surface);
            canvas.clipped({x, box.y, 6.78 * cell, box.height}, [&] {
                for (const auto& particle : particles()) {
                    const auto particleColor = (ink & 0xFFFFFF00) | uint32_t(230 * particle.opacity);
                    const double radius = cell * .32;
                    canvas.box(x + particle.x * cell - radius, secondsY + particle.y * cell - radius, radius * 2,
                               radius * 2, radius, particleColor);
                }
            });
        }
    }
}
}  // namespace clockplugin
