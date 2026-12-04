#include "plugins/music-spectrum/OrbitScore.h"

#include <sdk/Canvas.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace musicspectrum {
namespace {
constexpr double kLifetime = 4.4;
constexpr std::array<int, 7> kGroups{0, 12, 21, 29, 37, 48, 63};

}  // namespace

bool OrbitScore::advance(std::span<const float> bands, double seconds, double gain) {
    const double dt = std::clamp(seconds, 0., .25);
    clock_ += dt;
    while (count_ && clock_ - notes_[head_].birth >= kLifetime) {
        head_ = (head_ + 1) % notes_.size();
        --count_;
    }
    if (bands.size() < envelope_.size()) {
        envelope_.fill(0);
        return count_ != 0;
    }
    // A slowly adapting floor separates attacks from held tones. Keep simultaneous
    // bass, melody and upper partials, without duplicating a peak across adjacent groups.
    const float follow = float(1. - std::exp(-dt / .24));
    for (size_t group = 0; group < lastAttack_.size(); ++group) {
        int best = -1;
        float weight = 0, strength = 0;
        for (int i = kGroups[group]; i < kGroups[group + 1]; ++i) {
            const float v = bands[i];
            const float delta = v - envelope_[i];
            envelope_[i] += follow * delta;
            if ((i > 0 && bands[i - 1] > v) || (i < 62 && bands[i + 1] > v)) {
                continue;
            }
            const float rank = std::max(0.f, delta) + .13f * v;
            if (rank > weight && v * gain > .085) {
                best = i;
                weight = rank;
                strength = float(1. - std::exp(-2. * gain * v));
            }
        }
        const double age = clock_ - lastAttack_[group];
        if (best < 0 || (lastAttack_[group] > 0 && age < .115) || (weight * gain < .105 && age < .58)) {
            continue;
        }
        if (count_ == notes_.size()) {
            head_ = (head_ + 1) % notes_.size();
            --count_;
        }
        const float lane = float(std::round((best / 62. * 18. - 9.) * 2.) / 2.);
        notes_[(head_ + count_) % notes_.size()] = {clock_, lane, strength};
        ++count_;
        lastAttack_[group] = clock_;
    }
    return count_ != 0;
}

void OrbitScore::draw(cdsdk::Canvas& c, double w, double h, uint32_t foreground) const {
    const auto ink = [foreground](double opacity) {
        return (foreground & 0xFFFFFF00u) | uint32_t(255 * std::clamp(opacity, 0., 1.));
    };
    const double cx = w * .5, rise = h * .66;
    const double outer = (cx * cx + rise * rise) / (2. * rise);
    const double cy = h - rise + outer;
    const double unit = std::min(h / 188., w / 308.), spacing = 5.35 * unit;
    const double middle = outer - 5 * spacing;
    for (int line = -5; line <= 5; ++line) {
        if (line == 0) {
            continue;
        }
        const double r = middle + line * spacing;
        c.oval(cx, cy, r, r, ink(.42), .65 * unit);
    }

    cybercanvas::TextStyle symbol;
    symbol.family = L"Segoe UI Symbol";
    symbol.align = cybercanvas::TextAlign::Center;
    symbol.size = 26 * unit;
    const double treble = cy - (middle + 3 * spacing), bass = cy - (middle - 3 * spacing);
    c.text(L"\U0001D11E", symbol, {cx - 22 * unit, treble - 22 * unit, 44 * unit, 44 * unit}, ink(.84));
    symbol.size = 18 * unit;
    c.text(L"\U0001D122", symbol, {cx - 18 * unit, bass - 16 * unit, 36 * unit, 32 * unit}, ink(.79));

    const auto red = float((foreground >> 24) & 255) / 255;
    const auto green = float((foreground >> 16) & 255) / 255;
    const auto blue = float((foreground >> 8) & 255) / 255;
    const D2D1_GRADIENT_STOP stops[]{{0, {red, green, blue, .65f}},
                                     {.23f, {red, green, blue, .26f}},
                                     {.56f, {red, green, blue, .075f}},
                                     {1, {red, green, blue, 0}}};
    const auto halo = c.radialGradient({0, 0}, {1, 1}, stops);
    // Draw oldest first. Each event lights the crest exactly once; the faint
    // returning arc is its history, so the live hit never waits for future audio.
    for (size_t i = 0; i < count_; ++i) {
        const auto& note = notes_[(head_ + i) % notes_.size()];
        const double phase = (clock_ - note.birth) / kLifetime;
        const double angle = (phase < .5 ? phase : phase - 1.) * 3.8;
        const double r = middle + spacing * note.lane;
        const double x = cx + r * std::sin(angle), y = cy - r * std::cos(angle);
        const double age = phase * kLifetime;
        const double heat = std::exp(-age * (5.8 - 2.4 * note.strength));
        const double size = unit * (1.45 + .60 * note.strength + 2.05 * heat);
        const double fade = std::clamp((1. - phase) * 12., 0., 1.);
        if (x < -size * 4 || x > w + size * 4 || y > h + size * 4) {
            continue;
        }
        if (heat > .025 && halo) {
            const auto center = D2D1::Point2F(float(x), float(y));
            const float radius = float(size * 4.8);
            halo->SetCenter(center);
            halo->SetRadiusX(radius);
            halo->SetRadiusY(radius);
            halo->SetOpacity(float(heat));
            c.target->FillEllipse(D2D1::Ellipse(center, radius, radius), halo.Get());
        }
        c.oval(x, y, size, size, ink((.29 + .22 * note.strength + .69 * heat) * fade));
    }
    if (halo) {
        halo->SetOpacity(1);
    }
}
}  // namespace musicspectrum
