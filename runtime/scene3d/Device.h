#pragma once

#include <cstdint>
#include <memory>
#include <string>

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace Diligent {
struct IRenderDevice;
struct IDeviceContext;
}  // namespace Diligent

namespace cd::scene3d {
class Device final {
public:
    Device(std::uint32_t luidLow, std::int32_t luidHigh, bool diagnostics);
    ~Device();
    ID3D11Device* native() const;
    ID3D11DeviceContext* immediate() const;
    Diligent::IRenderDevice* graphics() const;
    Diligent::IDeviceContext* context() const;
    const std::string& name() const;
    void validate() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cd::scene3d
