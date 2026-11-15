#pragma once

#include <array>
#include <memory>
#include <vector>

class QJsonObject;

namespace cd::scene3d {
struct RigidPose {
    int node = -1;
    std::array<float, 3> position{}, linearVelocity{}, angularVelocity{};
    std::array<float, 4> rotation{0, 0, 0, 1};
    bool active = false;
};

// Isolated worker-thread adapter. No Jolt types or ownership cross the SDK ABI.
class PhysicsWorld final {
public:
    explicit PhysicsWorld(const QJsonObject& description);
    ~PhysicsWorld();
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;
    void advance(double seconds);
    void command(const QJsonObject& command);
    void restore(const QJsonObject& checkpoint);
    bool active() const;
    const std::vector<RigidPose>& poses() const;
    const std::vector<RigidPose>& renderPoses() const;
    QJsonObject snapshot() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace cd::scene3d
