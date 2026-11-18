#include <sdk/cpp/Plugin.h>

#include "plugins/audio-waves/Instance.h"

extern "C" CD_PLUGIN_EXPORT CdResult CD_CALL cd_plugin_query(uint32_t abi, CdPluginApi* output, uint32_t size) {
    return cdsdk::PluginAdapter<cd::audiowaves::Instance>::query(abi, output, size, "com.cyberdesktop.audio.waves",
                                                                 "0.4.0");
}
