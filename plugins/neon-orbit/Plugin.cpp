#include <sdk/cpp/Plugin.h>

#include "plugins/neon-orbit/Instance.h"

extern "C" CD_PLUGIN_EXPORT CdResult CD_CALL cd_plugin_query(uint32_t abi, CdPluginApi* output, uint32_t size) {
    return cdsdk::PluginAdapter<neonorbit::Instance>::query(abi, output, size, "com.cyberdesktop.music.neon-orbit.4x2",
                                                            "0.3.0");
}
