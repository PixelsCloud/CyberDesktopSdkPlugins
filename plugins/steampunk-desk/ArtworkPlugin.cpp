#include <sdk/cpp/Plugin.h>

#include "plugins/common/RuntimeLibrary.h"
#include "plugins/mecha-desk/Runtime.h"

#if defined(CD_STEAM_BEAT)
#include "plugins/beat-machine/Machine.h"
#endif

namespace {
CdResult CD_CALL create(const CdCreateContext* context, CdInstanceApi* output, uint32_t size) try {
    if (!context || !context->plugin_directory) {
        return CD_ERROR_ARGUMENT;
    }
#if defined(CD_STEAM_BEAT)
    CdPluginApi api{};
    const auto result = cdsdk::PluginAdapter<beatmachine::Instance>::query(CD_PLUGIN_ABI_VERSION, &api, sizeof(api),
                                                                           CD_STEAM_DESK_ID, "1.0.0");
    return result == CD_OK ? api.create(context, output, size) : result;
#else
    static cdplugin::RuntimeLibrary runtime(context->plugin_directory, L"cyberdesktop_mecha_runtime.dll");
    const auto factory = reinterpret_cast<decltype(&cd_artwork_create)>(runtime.symbol("cd_artwork_create"));
    return factory ? factory(CD_STEAM_FAMILY, CD_STEAM_SOURCE, CD_STEAM_KIND, CD_STEAM_ROWS, CD_STEAM_COLUMNS, context,
                             output, size)
                   : CD_ERROR_UNSUPPORTED;
#endif
} catch (...) {
    return CD_ERROR_INTERNAL;
}
}  // namespace

extern "C" CD_PLUGIN_EXPORT CdResult CD_CALL cd_plugin_query(uint32_t abi, CdPluginApi* output, uint32_t size) {
    if (abi != CD_PLUGIN_ABI_VERSION) {
        return CD_ERROR_VERSION;
    }
    if (!output || size < sizeof(*output)) {
        return CD_ERROR_BUFFER;
    }
    *output = {sizeof(*output), CD_PLUGIN_ABI_VERSION, CD_STEAM_DESK_ID, "1.0.0", create};
    return CD_OK;
}
