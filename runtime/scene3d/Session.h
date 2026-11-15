#pragma once

#include <QObject>
#include <QString>
#include <cstdint>
#include <functional>
#include <memory>

class QJsonObject;
class QSize;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

namespace cd::scene3d {

class Session final : public QObject {
public:
    explicit Session(QObject* parent = nullptr);
    ~Session() override;
    void configure(const QString& asset, const QJsonObject& options);
    void input(const QJsonObject& event);
    void worldCommand(const QJsonObject& command, std::uint64_t inputSequence);
    void setPaused(bool paused);
    void stop();
    ID3D11ShaderResourceView* texture(ID3D11Device* device, ID3D11DeviceContext* context, const QSize& size,
                                      bool* changed = nullptr);
    QJsonObject snapshot() const;
    unsigned state() const;
    int selectedNode() const;
    std::uint64_t inputSequence() const;
    void resourceAccount(void* context, void* (*reserve)(void*, std::uint64_t));
    std::function<void()> onChanged;

    // Focused tests only. Production uses the packaged worker, never these.
    QString workerOverride;
    QString injectedFault;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cd::scene3d
