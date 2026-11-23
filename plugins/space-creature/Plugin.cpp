#include <sdk/cpp/Plugin.h>

#include "plugins/common/music-scene/Instance.h"

extern "C" CD_PLUGIN_EXPORT CdResult CD_CALL cd_plugin_query(uint32_t abi, CdPluginApi* output, uint32_t size) {
    return cdsdk::PluginAdapter<cd::musicscene::Instance>::query(abi, output, size,
                                                                 "com.cyberdesktop.music.space-creature", "1.0.0");
}
