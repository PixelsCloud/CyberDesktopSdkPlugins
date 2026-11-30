#include "plugins/deep-whale/controllers/air/AirQuality.h"

namespace deep_air {
CdResult create(Spec spec, const CdCreateContext* context, CdInstanceApi* out, uint32_t size) {
    return airplugin::createWithRenderer(
        spec, context, out, size,
        [](const std::filesystem::path& assets) -> std::unique_ptr<airplugin::AirRenderer> {
            return std::make_unique<Renderer>(assets);
        },
        {.acceptsGpuFrame = true});
}
}  // namespace deep_air
