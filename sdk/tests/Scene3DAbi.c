#include "sdk/services/Scene3D.h"
#include "sdk/services/Scene3DWorld.h"

_Static_assert(sizeof(CdScene3DWorldApi) == 40, "Shared scene table ABI");
_Static_assert(sizeof(CdScene3DWorldCapabilities) == 28, "Shared scene capabilities ABI");

_Static_assert(sizeof(CdScene3DOptions) == 112, "Scene3D options ABI");
_Static_assert(sizeof(CdScene3DStatus) == 2680, "Scene3D status ABI");
_Static_assert(sizeof(CdScene3DApi) == 56, "Scene3D table ABI");
_Static_assert(CD_SCENE3D_BASE_SIZE == 40, "Scene3D short table ABI");

int scene3d_c_contract(void) {
    CdScene3DOptions value = {0};
    value.struct_size = sizeof(value);
    value.flags = CD_SCENE3D_IBL | CD_SCENE3D_SHADOWS;
    return value.struct_size == 112 && value.flags == 12;
}
