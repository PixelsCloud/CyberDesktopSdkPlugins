#include "sdk/cpp/Scene3D.h"

namespace cdsdk {
Scene3D::Scene3D(const CdCreateContext& context) : context_(context.host_context) {
    if (context.host && context.host->struct_size >= sizeof(CdServiceHostApi)) {
        const auto* host = reinterpret_cast<const CdServiceHostApi*>(context.host);
        if (host->query_service && host->query_service(context_, CD_SERVICE_SCENE3D, 1, &api_, sizeof(api_)) != CD_OK) {
            api_ = {};
        }
    }
}

Scene3D::~Scene3D() {
    if (api_.configure) {
        api_.configure(context_, nullptr);
    }
}

bool Scene3D::available() const {
    return api_.configure != nullptr;
}

CdResult Scene3D::configure(const CdScene3DOptions* options) {
    return api_.configure ? api_.configure(context_, options) : CD_ERROR_UNSUPPORTED;
}

CdScene3DStatus Scene3D::snapshot() const {
    CdScene3DStatus result{};
    result.struct_size = sizeof(result);
    if (api_.snapshot) {
        api_.snapshot(context_, &result);
    }
    return result;
}

CdResult Scene3D::input(const CdInput& event) {
    return api_.input ? api_.input(context_, &event) : CD_ERROR_UNSUPPORTED;
}

uint32_t Scene3D::pass() const {
    return api_.current_pass ? api_.current_pass(context_) : CD_SCENE3D_ALL;
}

void Scene3D::invalidate(uint32_t layers) {
    if (api_.invalidate) {
        api_.invalidate(context_, layers);
    }
}
}  // namespace cdsdk
