#include "sdk/services/Background.h"
#include "sdk/services/GpuPass.h"

_Static_assert(sizeof(CdGpuPassContext) == 48, "GPU pass context ABI");
_Static_assert(sizeof(CdGpuPassApi) == 16, "GPU pass service ABI");
_Static_assert(offsetof(CdGpuPassContext, device) == 24, "GPU pass device ABI");

_Static_assert(sizeof(CdBackgroundApi) == 56, "background service table ABI");
_Static_assert(sizeof(CdBackgroundCommand) == 48, "background command ABI");
_Static_assert(sizeof(CdBackgroundWork) == 72, "background work ABI");
_Static_assert(sizeof(CdBackgroundOutput) == 32, "background output ABI");
_Static_assert(sizeof(CdBackgroundTaskDesc) == 48, "background task ABI");
_Static_assert(offsetof(CdBackgroundTaskDesc, flags) == 12, "background task flags ABI");
_Static_assert(offsetof(CdBackgroundTaskDesc, reserved) == 12, "legacy reserved source alias ABI");
_Static_assert(sizeof(CdBackgroundControl) == 32, "background control ABI");
_Static_assert(sizeof(CdBackgroundSnapshot) == 64, "background read lease ABI");
_Static_assert(sizeof(CdBackgroundStats) == 192, "independent background statistics ABI");
_Static_assert(offsetof(CdBackgroundOutput, slot) == 28, "output geometry slot ABI");
_Static_assert(offsetof(CdBackgroundSnapshot, slot) == 12, "read geometry slot ABI");

int background_c_abi(void) {
    return CD_BACKGROUND_COMMANDS * CD_BACKGROUND_COMMAND_BYTES == 65536u;
}
