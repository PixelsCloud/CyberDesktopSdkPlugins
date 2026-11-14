#pragma once
#include "sdk/services/Scene3D.h"

namespace cdsdk {
// Owner-thread optional service facade. Destruction unloads this plugin's scene.
class Scene3D final {
public:
    explicit Scene3D(const CdCreateContext& context);
    ~Scene3D();
    Scene3D(const Scene3D&) = delete;
    Scene3D& operator=(const Scene3D&) = delete;
    bool available() const;
    CdResult configure(const CdScene3DOptions* options);
    CdScene3DStatus snapshot() const;
    CdResult input(const CdInput& event);
    uint32_t pass() const;
    void invalidate(uint32_t layers);

private:
    void* context_ = nullptr;
    CdScene3DApi api_{};
};
}  // namespace cdsdk
