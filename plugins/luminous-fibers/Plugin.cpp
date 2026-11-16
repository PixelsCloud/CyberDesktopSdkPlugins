#include <sdk/cpp/Plugin.h>

#include "plugins/luminous-fibers/Instance.h"

extern "C" CD_PLUGIN_EXPORT CdResult CD_CALL cd_plugin_query(uint32_t abi, CdPluginApi* output, uint32_t size) {
    return cdsdk::PluginAdapter<luminousfibers::Instance>::query(abi, output, size,
                                                                 "com.cyberdesktop.music.luminous-fibers.4x2", "1.2.0");
}
