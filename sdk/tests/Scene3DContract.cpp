#include <cassert>
#include <cstring>
#include <string>

#include "sdk/cpp/Scene3D.h"
#include "sdk/cpp/Scene3DWorld.h"

extern "C" int scene3d_c_contract(void);

namespace {
unsigned unloads = 0;
unsigned worldUnloads = 0;
bool invalidSnapshot = false;

CdResult CD_CALL worldConfigure(void*, const CdScene3DOptions* options, const char*, uint32_t) {
    if (!options) {
        ++worldUnloads;
    }
    return CD_OK;
}

CdResult CD_CALL worldSnapshot(void*, char* json, uint32_t capacity, uint32_t* needed) {
    constexpr char snapshot[] = "{\"entities\":[]}";
    *needed = invalidSnapshot && json ? 0 : sizeof(snapshot);
    if (json && capacity >= sizeof(snapshot)) {
        std::memcpy(json, snapshot, sizeof(snapshot));
    }
    return CD_OK;
}

CdResult CD_CALL worldCommand(void*, const char*, uint32_t) {
    return CD_OK;
}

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
    if (!std::strcmp(id, CD_SERVICE_SCENE3D_WORLD) && version == 1) {
        if (size < sizeof(CdScene3DWorldApi)) {
            return CD_ERROR_BUFFER;
        }
        const CdScene3DWorldApi api{sizeof(api), 1, nullptr, worldConfigure, worldSnapshot, worldCommand};
        std::memcpy(output, &api, sizeof(api));
        return CD_OK;
    }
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
        cdsdk::Scene3DWorld missingWorld(context);
        if (missingWorld.available() || missingWorld.command("{}") != CD_ERROR_UNSUPPORTED) {
            return 5;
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
    {
        cdsdk::Scene3DWorld world(context);
        std::string json;
        if (!world.available() || world.snapshot(json) != CD_OK || json != "{\"entities\":[]}") {
            return 6;
        }
        invalidSnapshot = true;
        if (world.snapshot(json) != CD_ERROR_BUFFER || json != "{\"entities\":[]}") {
            return 7;
        }
        if (world.configure(nullptr, {}) != CD_OK) {
            return 8;
        }
    }
    if (worldUnloads != 2) {
        return 9;
    }
    return unloads == 2 ? 0 : 4;
}
