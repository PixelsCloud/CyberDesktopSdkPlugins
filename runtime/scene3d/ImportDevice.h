#pragma once

namespace Diligent {
struct IRenderDevice;
}

namespace cd::scene3d {
// Returns one owned IObject reference, consumed through Diligent RefCntAutoPtr.
// Only morph vertex buffers are made mutable; all other creation is delegated.
void createMorphImportDevice(Diligent::IRenderDevice* device, Diligent::IRenderDevice** output);
}  // namespace cd::scene3d
