#include <sdk/cpp/Plugin.h>

#include "plugins/scene3d-suite/Instance.h"

extern "C" CD_PLUGIN_EXPORT CdResult CD_CALL cd_plugin_query(uint32_t abi, CdPluginApi* output, uint32_t size) {
    return cdsdk::PluginAdapter<cd::orbit::Instance>::query(abi, output, size, "com.cyberdesktop.scene3d.orbit",
                                                            "1.0.0");
}
