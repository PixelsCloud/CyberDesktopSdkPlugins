#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace cybercanvas {
struct ParticleView;
}

namespace cdsdk {
class Canvas;
struct WidgetAppearance;
}  // namespace cdsdk

namespace musicspectrum {
struct View;

class DotWave final {
public:
    DotWave();
    ~DotWave();
    bool advance(const View& view, double seconds);
    void draw(cdsdk::Canvas& canvas, const View& view, const cdsdk::WidgetAppearance& style, unsigned columns);

private:
    static constexpr size_t kRows = 36, kColumns = 216;
    using Profile = std::array<float, kColumns>;
    static Profile profile(const View& view);

    std::array<Profile, kRows> history_{};
    Profile front_{};
    std::array<uint32_t, 3> colors_{};
    std::array<std::array<uint32_t, 64>, kRows> palette_{};
    size_t head_ = 0;
    double fraction_ = 0, tail_ = 0;
    bool sampled_ = false;
    std::vector<cybercanvas::ParticleView> dots_;
};
}  // namespace musicspectrum
