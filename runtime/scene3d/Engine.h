#pragma once

#include <cstdint>
#include <memory>

class QString;
class QJsonObject;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Texture2D;

namespace cd::scene3d {
class Engine final {
public:
    Engine(unsigned width, unsigned height, std::uint32_t adapterLow, std::int32_t adapterHigh, std::uint64_t gpuBudget,
           const QString& asset, const QString& cachePath, const QJsonObject& options);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    void configure(const QJsonObject& options);
    void input(const QJsonObject& event);
    void render(double animationSeconds, double simulationSeconds = -1);
    void worldCommand(const QJsonObject& command);
    bool needsFrame() const;
    void saveCache();
    QJsonObject information() const;
    QJsonObject frameInformation() const;
    ID3D11Device* device() const;
    ID3D11DeviceContext* context() const;
    ID3D11Texture2D* output() const;
    std::uint64_t gpuBytes() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cd::scene3d
