#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace fountains {
enum class Kind;

struct NozzlePose {
    double source = 160;
    double target = 160;
    double height = 120;
    double spread = 2;
    double flow = 1;
    double fanHalfAngle = 0;
};

Kind compositionKind(Kind kind);
double sceneWidth(Kind kind);
size_t nozzleCount(Kind kind);
size_t mainNozzleCount(Kind kind);
double nozzleSource(Kind kind, size_t nozzle);
NozzlePose nozzlePose(Kind kind, size_t nozzle, double beats, bool animated);

class Choreographer final {
public:
    Choreographer(Kind kind, uint32_t seed);
    ~Choreographer();
    void reseed(uint32_t seed);
    void advance(double beats, bool randomized);
    const NozzlePose& pose(size_t nozzle) const;
    uint32_t pattern() const;
    uint64_t changes() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class PhraseClock final {
public:
    void advance(double seconds, double speed, bool synchronize);
    void beat(double seconds);
    void resetInput();
    double phase() const;
    double tempo() const;

private:
    std::array<double, 7> intervals_{};
    size_t cursor_ = 0, count_ = 0;
    double phase_ = 0, tempo_ = 120, target_ = 120;
    double lastBeat_ = -1, elapsed_ = 0, correction_ = 0;
};
}  // namespace fountains
