#include <sdk/cpp/Background.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <type_traits>

#include "plugins/music-particles/Model.h"

namespace musicparticles {
namespace {
static_assert(std::is_trivially_copyable_v<Frame> && sizeof(Frame) <= 4096);
static_assert(std::is_trivially_copyable_v<Drive> && sizeof(Drive) <= CD_BACKGROUND_COMMAND_BYTES);

class Worker final : public cdsdk::BackgroundModel {
public:
    explicit Worker(Kind kind);
    CdResult execute(const CdBackgroundWork& work, CdBackgroundOutput& output) override;
    void dispose() noexcept override;

private:
    Kind kind_;
    std::unique_ptr<Model> model_;
};

Worker::Worker(Kind kind) : kind_(kind) {}

CdResult Worker::execute(const CdBackgroundWork& work, CdBackgroundOutput& output) {
    if (!model_ || (work.flags & CD_BACKGROUND_RESET)) {
        model_ = std::make_unique<Model>(kind_);
    }
    if (work.flags & CD_BACKGROUND_SUSPEND) {
        model_->suspend();
        return CD_OK;
    }
    for (uint32_t i = 0; i < work.command_count; ++i) {
        const auto& command = work.commands[i];
        if (command.kind != 1 || command.size != sizeof(Drive) || !command.data) {
            return CD_ERROR_ARGUMENT;
        }
        Drive drive;
        std::memcpy(&drive, command.data, sizeof(drive));
        model_->drive(drive);
    }
    model_->advance(std::min(.1, double(work.elapsed_ns) / 1e9));
    const auto frame = model_->frame();
    if (output.capacity < sizeof(frame) || !output.data) {
        return CD_ERROR_BUFFER;
    }
    std::memcpy(output.data, &frame, sizeof(frame));
    output.size = sizeof(frame);
    output.flags = frame.active ? CD_BACKGROUND_ACTIVE : 0;
    return CD_OK;
}

void Worker::dispose() noexcept {
    model_.reset();
}
}  // namespace

std::shared_ptr<cdsdk::BackgroundModel> makeWorker(Kind kind) {
    return std::make_shared<Worker>(kind);
}
}  // namespace musicparticles
