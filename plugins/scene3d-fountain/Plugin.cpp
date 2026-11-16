#include <sdk/cpp/Plugin.h>

#include "plugins/scene3d-fountain/Instance.h"

extern "C" CD_PLUGIN_EXPORT CdResult CD_CALL cd_plugin_query(uint32_t abi, CdPluginApi* output, uint32_t size) {
    return cdsdk::PluginAdapter<cd::fountain3d::Instance>::query(abi, output, size, "com.cyberdesktop.scene3d.fountain",
                                                                 "0.4.0");
}
