#include "sdk/cpp/Scene3DWorld.h"

#include <limits>

namespace cdsdk {
Scene3DWorld::Scene3DWorld(const CdCreateContext& context) : context_(context.host_context) {
    if (context.host && context.host->struct_size >= sizeof(CdServiceHostApi)) {
        const auto* host = reinterpret_cast<const CdServiceHostApi*>(context.host);
        if (host->query_service &&
            host->query_service(context_, CD_SERVICE_SCENE3D_WORLD, 1, &api_, sizeof(api_)) != CD_OK) {
            api_ = {};
        }
    }
}

Scene3DWorld::~Scene3DWorld() {
    if (api_.configure) {
        api_.configure(context_, nullptr, nullptr, 0);
    }
}

bool Scene3DWorld::available() const {
    return api_.configure && api_.snapshot && api_.command;
}

CdScene3DWorldCapabilities Scene3DWorld::capabilities() const {
    CdScene3DWorldCapabilities output{};
    output.struct_size = sizeof(output);
    if (api_.capabilities) {
        api_.capabilities(context_, &output);
    }
    return output;
}

CdResult Scene3DWorld::configure(const CdScene3DOptions* options, std::string_view json) {
    if (!api_.configure) {
        return CD_ERROR_UNSUPPORTED;
    }
    if (json.size() > std::numeric_limits<uint32_t>::max()) {
        return CD_ERROR_ARGUMENT;
    }
    return api_.configure(context_, options, json.data(), uint32_t(json.size()));
}

CdResult Scene3DWorld::snapshot(std::string& json) const {
    if (!api_.snapshot) {
        return CD_ERROR_UNSUPPORTED;
    }
    uint32_t bytes = 0;
    auto status = api_.snapshot(context_, nullptr, 0, &bytes);
    if (status != CD_OK || bytes == 0 || bytes > 64 * 1024) {
        return status != CD_OK ? status : CD_ERROR_BUFFER;
    }
    std::string output(bytes, '\0');
    status = api_.snapshot(context_, output.data(), uint32_t(output.size()), &bytes);
    if (status == CD_OK && (bytes == 0 || bytes > output.size() || output[bytes - 1] != '\0')) {
        return CD_ERROR_BUFFER;
    }
    if (status == CD_OK && bytes > 0 && bytes <= output.size()) {
        output.resize(bytes - 1);
        json.swap(output);
    }
    return status;
}

CdResult Scene3DWorld::command(std::string_view json) {
    if (!api_.command) {
        return CD_ERROR_UNSUPPORTED;
    }
    if (json.size() > std::numeric_limits<uint32_t>::max()) {
        return CD_ERROR_ARGUMENT;
    }
    return api_.command(context_, json.data(), uint32_t(json.size()));
}
}  // namespace cdsdk
