#ifndef CYBERDESKTOP_GPU_PASS_SERVICE_H
#define CYBERDESKTOP_GPU_PASS_SERVICE_H
#include "sdk/PluginApi.h"

#define CD_SERVICE_GPU_PASS "render.gpu.pass"

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif
/* Optional synchronous Windows main-output extension. Call after balanced
   Canvas drawing, as the final drawing operation. The callback receives a
   deferred D3D11 command recorder, never the immediate context. The host executes
   recorded commands after its D2D batch and restores the caller's full state.
   No callback is retained. No output pixels are cleared/copied by this service.
   Device/recorder/RTV are borrowed for the callback; private device resources may
   be cached. CPU/export frames return UNSUPPORTED. A success means the commands
   were recorded; the host finishes them before consuming retained output. */
typedef struct CdGpuPassContext {
    uint32_t struct_size, version, width, height;
    double device_pixel_ratio;
    void* device;
    void* commands;
    void* target;
} CdGpuPassContext;

typedef CdResult(CD_CALL* CdGpuPassCallback)(void* context, const CdGpuPassContext* pass);

typedef struct CdGpuPassApi {
    uint32_t struct_size, version;
    CdResult(CD_CALL* execute)(void* host_context, CdGpuPassCallback callback, void* callback_context,
                               uint64_t instances);
} CdGpuPassApi;
#ifdef __cplusplus
}
#endif
#pragma pack(pop)
#endif
