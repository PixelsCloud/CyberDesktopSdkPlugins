#pragma once

#include <string>
#include <string_view>

#include "sdk/services/Scene3DWorld.h"

namespace cdsdk {
// Self-authored shared-scene documents, borrowed for the process lifetime.
// Values are glTF linear material factors; no IO or backend dependency.
std::string_view scene3DWorldPreset(std::string_view name);

class Scene3DWorld final {
public:
    explicit Scene3DWorld(const CdCreateContext& context);
    ~Scene3DWorld();
    Scene3DWorld(const Scene3DWorld&) = delete;
    Scene3DWorld& operator=(const Scene3DWorld&) = delete;
    bool available() const;
    CdScene3DWorldCapabilities capabilities() const;
    CdResult configure(const CdScene3DOptions* options, std::string_view json);
    CdResult snapshot(std::string& json) const;
    CdResult command(std::string_view json);

private:
    void* context_ = nullptr;
    CdScene3DWorldApi api_{};
};
}  // namespace cdsdk
