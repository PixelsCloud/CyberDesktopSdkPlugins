#pragma once

#include <memory>

class QString;

namespace Diligent {
struct IRenderDevice;
struct IRenderStateCache;
}  // namespace Diligent

namespace cd::scene3d {
class PipelineCache final {
public:
    PipelineCache(Diligent::IRenderDevice* device, const QString& path);
    ~PipelineCache();
    Diligent::IRenderStateCache* get() const;
    void save();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cd::scene3d
