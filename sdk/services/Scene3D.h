#ifndef CYBERDESKTOP_SCENE3D_SERVICE_H
#define CYBERDESKTOP_SCENE3D_SERVICE_H
#include "sdk/PluginApi.h"

#define CD_SERVICE_SCENE3D "render.scene3d"
#define CD_SCENE3D_ANIMATE 1u
#define CD_SCENE3D_INTERACTIVE 2u
#define CD_SCENE3D_SHADOWS 4u
#define CD_SCENE3D_IBL 8u
#define CD_SCENE3D_PAUSED 16u
#define CD_SCENE3D_BACKGROUND 1u
#define CD_SCENE3D_FOREGROUND 2u
#define CD_SCENE3D_ALL 0u
#define CD_SCENE3D_EMPTY 0u
#define CD_SCENE3D_LOADING 1u
#define CD_SCENE3D_READY 2u
#define CD_SCENE3D_FAILED 3u

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif

/* Optional v1, owner UI-thread calls. Right-handed, Y-up, meters. Model parsing,
   image decode, shader creation and rendering happen in an isolated worker.
   Borrowed UTF-8 strings are copied before configure returns. asset_path is a
   GLB/glTF file, or "builtin:orbit" for the official generated demonstration.
   Bounds are local logical content coordinates and must preserve tile padding.
   Null configuration unloads the scene. Native rendering never repurposes the
   existing CdFrame buffer or the render.output D2D target as a 3D context. */
typedef struct CdScene3DOptions {
    uint32_t struct_size, flags;
    const char* asset_path;
    const char* animation;
    CdRect bounds;
    uint32_t fps, reserved;
    double yaw, pitch, distance, animation_speed;
    CdColor color;
    float metallic, roughness;
    uint32_t reserved2;
} CdScene3DOptions;

typedef struct CdScene3DCapabilities {
    uint32_t struct_size, version;
    uint32_t flags, max_output_edge, max_triangles, max_nodes, max_joints, max_morph_targets;
    uint64_t max_asset_bytes, max_decoded_texture_bytes, max_worker_gpu_bytes;
} CdScene3DCapabilities;

typedef struct CdScene3DStatus {
    uint32_t struct_size, state;
    uint64_t frames, epoch, gpu_bytes, private_bytes, input_sequence;
    double cpu_submit_ms, gpu_timestamp_ms;
    int32_t selected_node;
    uint32_t animation_count;
    double hit_position[3];
    char message[512];
    char animations[2048];
    double yaw, pitch, distance;
} CdScene3DStatus;

typedef struct CdScene3DApi {
    uint32_t struct_size, version;
    CdResult(CD_CALL* capabilities)(void* context, CdScene3DCapabilities* output);
    CdResult(CD_CALL* configure)(void* context, const CdScene3DOptions* options);
    CdResult(CD_CALL* snapshot)(void* context, CdScene3DStatus* output);
    /* Input coordinates are local logical content coordinates. Claim capture
       synchronously via ui.interaction before forwarding a left press. Async
       picking never retroactively captures a desktop drag. CANCEL releases the
       worker gesture; wheel scales the camera distance within validated limits. */
    CdResult(CD_CALL* input)(void* context, const CdInput* input);
    uint32_t(CD_CALL* current_pass)(void* context);
    void(CD_CALL* invalidate)(void* context, uint32_t layers);
} CdScene3DApi;

#define CD_SCENE3D_BASE_SIZE offsetof(CdScene3DApi, current_pass)

#ifdef __cplusplus
}
#endif
#pragma pack(pop)

#if defined(__cplusplus) && defined(_WIN64)
static_assert(sizeof(CdScene3DOptions) == 112);
static_assert(sizeof(CdScene3DCapabilities) == 56);
static_assert(sizeof(CdScene3DStatus) == 2680);
static_assert(sizeof(CdScene3DApi) == 56);
#endif
#endif
