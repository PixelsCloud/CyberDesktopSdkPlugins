#include <sdk/cpp/Background.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>

#include "plugins/particle-fountains/Model.h"

namespace fountains {
uint32_t frameSnapshotBytes(uint32_t count) {
    return count <= kMaximumParticles ? uint32_t(sizeof(FrameHeader) + count * sizeof(Particle)) : 0;
}

namespace {
bool readHeader(std::span<const std::byte> bytes, uint32_t maximumCount, FrameHeader& header) {
    if (!bytes.data() || bytes.size() < sizeof(FrameHeader)) {
        return false;
    }
    std::memcpy(&header, bytes.data(), sizeof(header));
    if (header.count < 400 || header.count > maximumCount || header.count > kMaximumParticles ||
        header.visible > header.count || bytes.size() < frameSnapshotBytes(header.count)) {
        return false;
    }
    return true;
}
}  // namespace

bool readFrameView(std::span<const std::byte> bytes, uint32_t maximumCount, FrameView& frame) {
    FrameHeader header;
    if (!readHeader(bytes, maximumCount, header)) {
        return false;
    }
    const auto* particles = bytes.data() + sizeof(header);
    if (reinterpret_cast<uintptr_t>(particles) % alignof(Particle)) {
        return false;
    }
    static_cast<FrameHeader&>(frame) = header;
    frame.particles = {reinterpret_cast<const Particle*>(particles), header.count};
    return true;
}

bool readFrameSnapshot(std::span<const std::byte> bytes, uint32_t maximumCount, Frame& frame) {
    FrameHeader header;
    if (!readHeader(bytes, maximumCount, header)) {
        return false;
    }
    if (frame.particles.size() != header.count) {
        // Replace the UI copy on count changes rather than retaining a former
        // maximum-size allocation after returning to the default density.
        std::vector<Particle>(header.count).swap(frame.particles);
    }
    std::memcpy(frame.particles.data(), bytes.data() + sizeof(header), header.count * sizeof(Particle));
    static_cast<FrameHeader&>(frame) = header;
    return true;
}

namespace {
static_assert(std::is_trivially_copyable_v<FrameHeader> && std::is_trivially_copyable_v<Particle>);
static_assert(sizeof(FrameHeader) + kMaximumParticles * sizeof(Particle) <= CD_BACKGROUND_SNAPSHOT_BYTES);
static_assert(std::is_trivially_copyable_v<Configuration> && sizeof(Configuration) <= CD_BACKGROUND_COMMAND_BYTES);
static_assert(std::is_trivially_copyable_v<Drive> && sizeof(Drive) <= CD_BACKGROUND_COMMAND_BYTES);

class Worker final : public cdsdk::BackgroundModel {
public:
    Worker(Kind kind, Configuration configuration);
    CdResult execute(const CdBackgroundWork& work, CdBackgroundOutput& output) override;
    void dispose() noexcept override;

private:
    Kind kind_;
    Configuration configuration_;
    std::unique_ptr<Model> model_;
};

Worker::Worker(Kind kind, Configuration configuration) : kind_(kind), configuration_(configuration) {}

CdResult Worker::execute(const CdBackgroundWork& work, CdBackgroundOutput& output) {
    if (!model_ || (work.flags & CD_BACKGROUND_RESET)) {
        model_ = std::make_unique<Model>(kind_, configuration_);
    }
    if (work.flags & CD_BACKGROUND_SUSPEND) {
        model_->suspend();
        return CD_OK;
    }
    for (uint32_t i = 0; i < work.command_count; ++i) {
        const auto& command = work.commands[i];
        if (!command.data) {
            return CD_ERROR_ARGUMENT;
        }
        if (command.kind == 1 && command.size == sizeof(Configuration)) {
            Configuration next;
            std::memcpy(&next, command.data, sizeof(next));
            if (!validConfiguration(next)) {
                return CD_ERROR_ARGUMENT;
            }
            model_->configure(next);
            configuration_ = next;
        } else if (command.kind == 2 && command.size == sizeof(Drive)) {
            Drive drive;
            std::memcpy(&drive, command.data, sizeof(drive));
            model_->drive(drive);
        } else {
            return CD_ERROR_ARGUMENT;
        }
    }
    model_->advance(std::min(.1, double(work.elapsed_ns) / 1e9));
    const auto& frame = model_->frame();
    if (!output.data || output.capacity < frameSnapshotBytes(frame.count)) {
        return CD_ERROR_BUFFER;
    }
    FrameHeader header = frame;
    header.sampleMonotonicNs = work.monotonic_ns;
    std::memcpy(output.data, &header, sizeof(header));
    std::memcpy(static_cast<std::byte*>(output.data) + sizeof(header), frame.particles.data(),
                frame.count * sizeof(Particle));
    output.size = output.capacity;
    output.flags = frame.active ? CD_BACKGROUND_ACTIVE : 0;
    return CD_OK;
}

void Worker::dispose() noexcept {
    model_.reset();
}
}  // namespace

std::shared_ptr<cdsdk::BackgroundModel> makeWorker(Kind kind) {
    return makeWorker(kind, Configuration{.count = defaultParticleCount(kind), .radius = defaultParticleRadius(kind)});
}

std::shared_ptr<cdsdk::BackgroundModel> makeWorker(Kind kind, Configuration configuration) {
    return std::make_shared<Worker>(kind, configuration);
}
}  // namespace fountains
