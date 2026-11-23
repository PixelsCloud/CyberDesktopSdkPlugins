#ifndef CYBERDESKTOP_SCENE3D_WORLD_SERVICE_H
#define CYBERDESKTOP_SCENE3D_WORLD_SERVICE_H
#include "sdk/services/Scene3D.h"

#define CD_SERVICE_SCENE3D_WORLD "render.scene3d.world"
#define CD_SCENE3D_WORLD_DEPTH 1u
#define CD_SCENE3D_WORLD_SHADOWS 2u
#define CD_SCENE3D_WORLD_TRANSPARENCY 4u
#define CD_SCENE3D_WORLD_PHYSICS 8u
#define CD_SCENE3D_WORLD_FOUNTAIN 16u
#define CD_SCENE3D_WORLD_AUDIO_WAVES 32u
#define CD_SCENE3D_WORLD_SPACE_CREATURE 64u

#pragma pack(push, 8)
#ifdef __cplusplus
extern "C" {
#endif
typedef struct CdScene3DWorldCapabilities {
    uint32_t struct_size, version, flags;
    uint32_t max_entities, max_constraints, max_configuration_bytes, max_command_bytes;
} CdScene3DWorldCapabilities;

/* Optional v1 shared container. Owner UI-thread calls; it shares this instance's
   Scene3D camera, output, composition passes and lifecycle, not another desktop
   tile's depth. UTF-8 documents follow docs/SCENE3D_WORLD.md and are copied.
   Model IO, scene assembly, simulation and rendering remain in the worker.
   A null options pointer unloads. Configuration is atomic at the host boundary.
   Commands are queued; rejection details appear in the next snapshot without
   terminating a healthy container. Entity snapshots are cached at up to 10 Hz.
   snapshot(NULL,0,&needed) queries the required bytes including the final NUL.
   No Jolt or renderer object, pointer or resource crosses this interface. */
typedef struct CdScene3DWorldApi {
    uint32_t struct_size, version;
    CdResult(CD_CALL* capabilities)(void* context, CdScene3DWorldCapabilities* output);
    CdResult(CD_CALL* configure)(void* context, const CdScene3DOptions* options, const char* json, uint32_t bytes);
    CdResult(CD_CALL* snapshot)(void* context, char* json, uint32_t capacity, uint32_t* needed);
    CdResult(CD_CALL* command)(void* context, const char* json, uint32_t bytes);
} CdScene3DWorldApi;
#ifdef __cplusplus
}
#endif
#pragma pack(pop)
#if defined(__cplusplus) && defined(_WIN64)
static_assert(sizeof(CdScene3DWorldCapabilities) == 28);
static_assert(sizeof(CdScene3DWorldApi) == 40);
#endif
#endif
