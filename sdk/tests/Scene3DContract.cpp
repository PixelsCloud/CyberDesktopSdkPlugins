#include <cassert>
#include <cstring>

#include "sdk/cpp/Scene3D.h"

extern "C" int scene3d_c_contract(void);

namespace {
unsigned unloads = 0;

CdResult CD_CALL configure(void*, const CdScene3DOptions* options) {
    if (!options) {
        ++unloads;
    }
    return CD_OK;
}

CdResult CD_CALL snapshot(void*, CdScene3DStatus* output) {
    output->state = CD_SCENE3D_READY;
    return CD_OK;
}

CdResult CD_CALL query(void*, const char* id, uint32_t version, void* output, uint32_t size) {
    if (std::strcmp(id, CD_SERVICE_SCENE3D) || version != 1) {
        return CD_ERROR_UNSUPPORTED;
    }
    if (size < CD_SCENE3D_BASE_SIZE) {
        return CD_ERROR_BUFFER;
    }
    CdScene3DApi api{CD_SCENE3D_BASE_SIZE, 1, nullptr, configure, snapshot, nullptr, nullptr, nullptr};
    std::memcpy(output, &api, CD_SCENE3D_BASE_SIZE);
    return CD_OK;
}
}  // namespace

int main() {
    if (!scene3d_c_contract()) {
        return 1;
    }
    CdHostApi old{};
    old.struct_size = sizeof(old);
    CdCreateContext context{};
    context.host = &old;
    {
        cdsdk::Scene3D missing(context);
        if (missing.available() || missing.configure(nullptr) != CD_ERROR_UNSUPPORTED) {
            return 2;
        }
    }
    CdServiceHostApi host{};
    host.input.media.base.struct_size = sizeof(host);
    host.query_service = query;
    context.host = &host.input.media.base;
    {
        cdsdk::Scene3D scene(context);
        if (!scene.available() || scene.snapshot().state != CD_SCENE3D_READY || scene.pass() != CD_SCENE3D_ALL ||
            scene.configure(nullptr) != CD_OK) {
            return 3;
        }
        scene.invalidate(3);
    }
    return unloads == 2 ? 0 : 4;
}
