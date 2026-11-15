#include "runtime/scene3d/PhysicsWorld.h"

// Jolt requires its platform declarations before any other Jolt header.
// clang-format off
#include <Jolt/Jolt.h>
// clang-format on
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace cd::scene3d {
static_assert(JPH_VERSION_MAJOR == 5 && JPH_VERSION_MINOR == 5 && JPH_VERSION_PATCH == 0,
              "Physics3D requires the pinned Jolt 5.5.0 overlay");

namespace {
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

double number(const QJsonObject& object, const char* key, double fallback, double low, double high) {
    const double value = object.value(key).toDouble(fallback);
    require(std::isfinite(value) && value >= low && value <= high, "Physics3D scalar is outside its supported range");
    return value;
}

JPH::Vec3 vector(const QJsonObject& object, const char* key, JPH::Vec3 fallback, double bound = 1000) {
    if (!object.contains(key)) {
        return fallback;
    }
    const auto values = object.value(key).toArray();
    require(values.size() == 3, "Physics3D vector requires three finite values");
    std::array<float, 3> result;
    for (int axis = 0; axis < 3; ++axis) {
        const auto value = values[axis].toDouble(std::numeric_limits<double>::quiet_NaN());
        require(std::isfinite(value) && std::abs(value) <= bound, "Physics3D vector is outside its supported range");
        result[axis] = float(value);
    }
    return {result[0], result[1], result[2]};
}

JPH::Quat rotation(const QJsonObject& object) {
    if (!object.contains("rotation")) {
        return JPH::Quat::sIdentity();
    }
    const auto values = object.value("rotation").toArray();
    require(values.size() == 4, "Physics3D rotation requires a normalized quaternion");
    std::array<float, 4> result;
    double norm = 0;
    for (int index = 0; index < 4; ++index) {
        const auto value = values[index].toDouble(std::numeric_limits<double>::quiet_NaN());
        require(std::isfinite(value), "Non-finite Physics3D quaternion");
        norm += value * value;
        result[index] = float(value);
    }
    require(std::abs(norm - 1) < .001, "Physics3D quaternion is not normalized");
    return {result[0], result[1], result[2], result[3]};
}

struct Runtime {
    std::unique_ptr<JPH::Factory> factory;

    Runtime() {
        require(JPH::Factory::sInstance == nullptr, "Physics3D cannot replace an existing Jolt factory");
        JPH::RegisterDefaultAllocator();
        factory = std::make_unique<JPH::Factory>();
        JPH::Factory::sInstance = factory.get();
        JPH::RegisterTypes();
    }

    ~Runtime() {
        JPH::UnregisterTypes();
        JPH::Factory::sInstance = nullptr;
    }
};

std::shared_ptr<Runtime> runtime() {
    // Jolt's type factory is process-global. Keep this bounded registration for
    // the worker process lifetime; individual worlds and their allocators retire.
    static const auto value = std::make_shared<Runtime>();
    return value;
}

class BroadPhase final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override {
        return 2;
    }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {
        return JPH::BroadPhaseLayer(JPH::uint8(layer));
    }
};

class ObjectBroadFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer object, JPH::BroadPhaseLayer broad) const override {
        return object == 1 || broad == JPH::BroadPhaseLayer(1);
    }
};

class ObjectPairFilter final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer first, JPH::ObjectLayer second) const override {
        return first == 1 || second == 1;
    }
};

class Contacts final : public JPH::ContactListener {
public:
    std::uint64_t added = 0;

    void OnContactAdded(const JPH::Body&, const JPH::Body&, const JPH::ContactManifold&,
                        JPH::ContactSettings&) override {
        ++added;
    }
};
}  // namespace

struct PhysicsWorld::Impl {
    struct Body {
        QString id;
        JPH::BodyID body;
        QJsonObject initial;
        bool dynamic = false;
        bool movable = false;
    };

    std::shared_ptr<Runtime> registration = runtime();
    BroadPhase broad;
    ObjectBroadFilter objectBroad;
    ObjectPairFilter objectPairs;
    Contacts contacts;
    JPH::TempAllocatorImpl temporary{2 * 1024 * 1024};
    JPH::JobSystemSingleThreaded jobs{256};
    JPH::PhysicsSystem system;
    std::vector<Body> bodies;
    std::vector<RigidPose> poses;
    std::vector<RigidPose> previousPoses, interpolatedPoses;
    std::vector<JPH::Ref<JPH::Constraint>> constraints;
    double previous = 0, accumulator = 0;
    std::uint64_t steps = 0, dropped = 0;
    bool clockStarted = false;

    Impl();
    ~Impl();
    void initialize(const QJsonObject& description);
    void capture();
    void constrain(const QJsonObject& description);
    void reset();
};

PhysicsWorld::Impl::Impl() {
    system.Init(32, 0, 1024, 2048, broad, objectBroad, objectPairs);
    system.SetContactListener(&contacts);
    bodies.reserve(32);
    poses.reserve(32);
    constraints.reserve(64);
}

void PhysicsWorld::Impl::initialize(const QJsonObject& description) {
    system.SetGravity(vector(description, "gravity", {0, -9.81f, 0}, 100));
    const auto entities = description.value("entities").toArray();
    require(entities.size() <= 32, "Physics3D body budget exceeded");
    auto& interface = system.GetBodyInterface();
    for (const auto& entry : entities) {
        const auto entity = entry.toObject();
        const auto body = entity.value("body").toObject();
        if (body.isEmpty()) {
            continue;
        }
        require(entity.value("parent").toString().isEmpty(), "Physics3D bodies must be world-root entities");
        const auto motion = body.value("motion").toString();
        require(motion == "static" || motion == "dynamic" || motion == "kinematic", "Unknown Physics3D motion type");
        const auto size = vector(body, "size", {1, 1, 1}, 100);
        require(size.GetX() >= .02f && size.GetY() >= .02f && size.GetZ() >= .02f,
                "Physics3D collision shape is too small");
        JPH::RefConst<JPH::Shape> shape;
        const auto type = body.value("shape").toString();
        if (type == "box") {
            shape = new JPH::BoxShape(size * .5f, std::min(.02f, size.ReduceMin() * .1f));
        } else if (type == "sphere") {
            require(std::abs(size.GetX() - size.GetY()) < .001f && std::abs(size.GetX() - size.GetZ()) < .001f,
                    "Physics3D sphere collision proxies require uniform diameter");
            shape = new JPH::SphereShape(size.GetX() * .5f);
        } else {
            throw std::runtime_error("Physics3D supports explicit box and sphere collision proxies");
        }
        const auto moving = motion == "static"    ? JPH::EMotionType::Static
                            : motion == "dynamic" ? JPH::EMotionType::Dynamic
                                                  : JPH::EMotionType::Kinematic;
        JPH::BodyCreationSettings settings(shape, JPH::RVec3(vector(entity, "position", JPH::Vec3::sZero())),
                                           rotation(entity), moving, motion == "static" ? 0 : 1);
        settings.mFriction = float(number(body, "friction", .45, 0, 1));
        settings.mRestitution = float(number(body, "restitution", .1, 0, 1));
        settings.mLinearDamping = float(number(body, "linearDamping", .05, 0, 1));
        settings.mAngularDamping = float(number(body, "angularDamping", .05, 0, 1));
        settings.mLinearVelocity = vector(body, "velocity", JPH::Vec3::sZero(), 100);
        settings.mAngularVelocity = vector(body, "angularVelocity", JPH::Vec3::sZero(), 100);
        settings.mGravityFactor = float(number(body, "gravityFactor", 1, 0, 4));
        settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        settings.mMassPropertiesOverride.mMass = float(number(body, "mass", 1, .01, 1000));
        settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
        const auto identity = interface.CreateAndAddBody(
            settings, motion == "static" ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
        require(!identity.IsInvalid(), "Physics3D body allocation failed");
        bodies.push_back({entity.value("id").toString(), identity, entity, motion == "dynamic", motion != "static"});
        RigidPose pose;
        pose.node = entity.value("node").toInt(-1);
        require(pose.node >= 0, "Physics3D entity has no scene node");
        poses.push_back(pose);
    }
    const auto links = description.value("constraints").toArray();
    require(links.size() <= 64, "Physics3D constraint budget exceeded");
    for (const auto& link : links) {
        constrain(link.toObject());
    }
    system.OptimizeBroadPhase();
    capture();
    previousPoses = poses;
    interpolatedPoses = poses;
}

PhysicsWorld::Impl::~Impl() {
    for (const auto& constraint : constraints) {
        system.RemoveConstraint(constraint);
    }
    constraints.clear();
    auto& interface = system.GetBodyInterface();
    for (const auto& value : bodies) {
        interface.RemoveBody(value.body);
        interface.DestroyBody(value.body);
    }
}

void PhysicsWorld::Impl::constrain(const QJsonObject& description) {
    const auto body = [&](const QString& id) {
        const auto found = std::find_if(bodies.begin(), bodies.end(), [&](const auto& value) {
            return value.id == id;
        });
        require(found != bodies.end(), "Physics3D constraint references a missing body");
        return found->body;
    };
    const auto second = description.value("bodyB").toString();
    const std::array<JPH::BodyID, 2> ids{body(description.value("bodyA").toString()),
                                         second.isEmpty() ? JPH::BodyID{} : body(second)};
    require(ids[0] != ids[1], "Physics3D constraint cannot link a body to itself");
    JPH::BodyLockMultiWrite lock(system.GetBodyLockInterface(), ids.data(), int(ids.size()));
    auto* first = lock.GetBody(0);
    auto* next = lock.GetBody(1);
    require(first && (second.isEmpty() || next), "Physics3D constraint body lock failed");
    auto& other = next ? *next : JPH::Body::sFixedToWorld;
    JPH::Ref<JPH::Constraint> constraint;
    const auto kind = description.value("type").toString();
    const auto point = vector(description, "anchor", JPH::Vec3(first->GetPosition()));
    if (kind == "hinge") {
        const auto axis = vector(description, "axis", {0, 0, 1}, 1);
        require(axis.LengthSq() > .01f, "Physics3D hinge axis is degenerate");
        const auto direction = axis.Normalized();
        const auto basis = std::abs(direction.GetX()) < .9f ? JPH::Vec3::sAxisX() : JPH::Vec3::sAxisY();
        const auto normal = direction.Cross(basis).Normalized();
        JPH::HingeConstraintSettings settings;
        settings.mPoint1 = settings.mPoint2 = JPH::RVec3(point);
        settings.mHingeAxis1 = settings.mHingeAxis2 = direction;
        settings.mNormalAxis1 = settings.mNormalAxis2 = normal;
        settings.mLimitsMin = float(number(description, "minAngle", -JPH::JPH_PI, -JPH::JPH_PI, JPH::JPH_PI));
        settings.mLimitsMax = float(number(description, "maxAngle", JPH::JPH_PI, settings.mLimitsMin, JPH::JPH_PI));
        constraint = settings.Create(*first, other);
    } else if (kind == "distance") {
        JPH::DistanceConstraintSettings settings;
        settings.mPoint1 = JPH::RVec3(point);
        settings.mPoint2 = JPH::RVec3(vector(description, "anchorB", point));
        settings.mMinDistance = float(number(description, "minDistance", 0, 0, 1000));
        settings.mMaxDistance = float(number(description, "maxDistance", 1, settings.mMinDistance, 1000));
        constraint = settings.Create(*first, other);
    } else {
        throw std::runtime_error("Physics3D supports hinge and distance constraints");
    }
    require(constraint != nullptr, "Physics3D constraint allocation failed");
    system.AddConstraint(constraint);
    constraints.push_back(std::move(constraint));
}

void PhysicsWorld::Impl::capture() {
    const auto& interface = system.GetBodyInterface();
    for (size_t index = 0; index < bodies.size(); ++index) {
        auto& pose = poses[index];
        JPH::RVec3 position;
        JPH::Quat rotation;
        interface.GetPositionAndRotation(bodies[index].body, position, rotation);
        const auto linear = interface.GetLinearVelocity(bodies[index].body);
        const auto angular = interface.GetAngularVelocity(bodies[index].body);
        pose.position = {float(position.GetX()), float(position.GetY()), float(position.GetZ())};
        pose.rotation = {rotation.GetX(), rotation.GetY(), rotation.GetZ(), rotation.GetW()};
        pose.linearVelocity = {linear.GetX(), linear.GetY(), linear.GetZ()};
        pose.angularVelocity = {angular.GetX(), angular.GetY(), angular.GetZ()};
        pose.active = interface.IsActive(bodies[index].body);
    }
}

void PhysicsWorld::Impl::reset() {
    auto& interface = system.GetBodyInterface();
    for (const auto& body : bodies) {
        interface.SetPositionAndRotation(body.body, JPH::RVec3(vector(body.initial, "position", JPH::Vec3::sZero())),
                                         rotation(body.initial), JPH::EActivation::Activate);
        const auto settings = body.initial.value("body").toObject();
        if (body.movable) {
            interface.SetLinearAndAngularVelocity(body.body, vector(settings, "velocity", JPH::Vec3::sZero(), 100),
                                                  vector(settings, "angularVelocity", JPH::Vec3::sZero(), 100));
        }
    }
    accumulator = 0;
    clockStarted = false;
    capture();
    previousPoses = poses;
}

PhysicsWorld::PhysicsWorld(const QJsonObject& description) : impl_(std::make_unique<Impl>()) {
    impl_->initialize(description);
}

PhysicsWorld::~PhysicsWorld() = default;

void PhysicsWorld::advance(double seconds) {
    require(std::isfinite(seconds) && seconds >= 0, "Invalid Physics3D clock");
    if (!active()) {
        impl_->clockStarted = false;
        impl_->accumulator = 0;
        impl_->previous = seconds;
        return;
    }
    if (!impl_->clockStarted) {
        impl_->previous = seconds;
        impl_->clockStarted = true;
        return;
    }
    const double elapsed = std::max(0., seconds - impl_->previous);
    impl_->previous = seconds;
    if (elapsed > .25) {
        impl_->dropped += std::uint64_t((elapsed - .25) * 60);
    }
    impl_->accumulator += std::min(elapsed, .25);
    constexpr double step = 1. / 60;
    unsigned count = 0;
    while (impl_->accumulator >= step && count < 4) {
        impl_->previousPoses = impl_->poses;
        require(impl_->system.Update(float(step), 1, &impl_->temporary, &impl_->jobs) == JPH::EPhysicsUpdateError::None,
                "Physics3D solver exhausted its fixed resource budget");
        impl_->accumulator -= step;
        ++impl_->steps;
        ++count;
        impl_->capture();
    }
    if (impl_->accumulator >= step) {
        impl_->dropped += std::uint64_t(impl_->accumulator / step);
        impl_->accumulator = std::fmod(impl_->accumulator, step);
    }
}

void PhysicsWorld::command(const QJsonObject& command) {
    const bool wasActive = active();
    const auto type = command.value("type").toString();
    if (type == "reset") {
        impl_->reset();
        return;
    }
    const auto id = command.value("id").toString();
    const auto found = std::find_if(impl_->bodies.begin(), impl_->bodies.end(), [&](const auto& body) {
        return body.id == id;
    });
    require(found != impl_->bodies.end(), "Physics3D command references a missing body");
    auto& interface = impl_->system.GetBodyInterface();
    if (type == "impulse") {
        require(found->dynamic, "Only a dynamic Physics3D body accepts impulses");
        interface.AddImpulse(found->body, vector(command, "value", JPH::Vec3::sZero(), 100));
    } else if (type == "velocity") {
        require(found->movable, "Only a moving Physics3D body accepts velocity commands");
        interface.SetLinearAndAngularVelocity(found->body, vector(command, "value", JPH::Vec3::sZero(), 100),
                                              vector(command, "angular", JPH::Vec3::sZero(), 100));
        interface.ActivateBody(found->body);
    } else if (type == "pose") {
        interface.SetPositionAndRotation(found->body, JPH::RVec3(vector(command, "position", JPH::Vec3::sZero())),
                                         rotation(command), JPH::EActivation::Activate);
        for (const auto& body : impl_->bodies) {
            if (body.movable) {
                interface.ActivateBody(body.body);
            }
        }
    } else {
        throw std::runtime_error("Unknown Physics3D command");
    }
    impl_->capture();
    impl_->previousPoses = impl_->poses;
    if (!wasActive) {
        impl_->clockStarted = false;
        impl_->accumulator = 0;
    }
}

void PhysicsWorld::restore(const QJsonObject& checkpoint) {
    auto& interface = impl_->system.GetBodyInterface();
    for (const auto& value : checkpoint.value("entities").toArray()) {
        const auto state = value.toObject();
        const auto found = std::find_if(impl_->bodies.begin(), impl_->bodies.end(), [&](const auto& body) {
            return body.id == state.value("id").toString();
        });
        if (found == impl_->bodies.end()) {
            continue;
        }
        interface.SetPositionAndRotation(found->body, JPH::RVec3(vector(state, "position", JPH::Vec3::sZero())),
                                         rotation(state), JPH::EActivation::DontActivate);
        if (found->movable) {
            interface.SetLinearAndAngularVelocity(found->body, vector(state, "velocity", JPH::Vec3::sZero(), 100),
                                                  vector(state, "angularVelocity", JPH::Vec3::sZero(), 100));
            if (state.value("active").toBool(true)) {
                interface.ActivateBody(found->body);
            } else {
                interface.DeactivateBody(found->body);
            }
        }
    }
    impl_->clockStarted = false;
    impl_->accumulator = 0;
    impl_->capture();
    impl_->previousPoses = impl_->poses;
}

bool PhysicsWorld::active() const {
    return impl_->system.GetNumActiveBodies(JPH::EBodyType::RigidBody) != 0;
}

const std::vector<RigidPose>& PhysicsWorld::poses() const {
    return impl_->poses;
}

const std::vector<RigidPose>& PhysicsWorld::renderPoses() const {
    const float alpha = active() ? float(std::clamp(impl_->accumulator * 60, 0., 1.)) : 1.f;
    for (size_t index = 0; index < impl_->poses.size(); ++index) {
        auto& result = impl_->interpolatedPoses[index];
        const auto& current = impl_->poses[index];
        const auto& previous = impl_->previousPoses[index];
        result = current;
        for (int axis = 0; axis < 3; ++axis) {
            result.position[axis] = std::lerp(previous.position[axis], current.position[axis], alpha);
        }
        float dot = 0, norm = 0;
        for (int axis = 0; axis < 4; ++axis) {
            dot += previous.rotation[axis] * current.rotation[axis];
        }
        for (int axis = 0; axis < 4; ++axis) {
            result.rotation[axis] =
                std::lerp(previous.rotation[axis], (dot < 0 ? -1 : 1) * current.rotation[axis], alpha);
            norm += result.rotation[axis] * result.rotation[axis];
        }
        norm = std::sqrt(norm);
        for (auto& value : result.rotation) {
            value /= norm;
        }
    }
    return impl_->interpolatedPoses;
}

QJsonObject PhysicsWorld::snapshot() const {
    QJsonArray bodies;
    for (size_t index = 0; index < impl_->poses.size(); ++index) {
        const auto& pose = impl_->poses[index];
        bodies.append(QJsonObject{
            {"id", impl_->bodies[index].id},
            {"node", pose.node},
            {"active", pose.active},
            {"position", QJsonArray{pose.position[0], pose.position[1], pose.position[2]}},
            {"rotation", QJsonArray{pose.rotation[0], pose.rotation[1], pose.rotation[2], pose.rotation[3]}},
            {"velocity", QJsonArray{pose.linearVelocity[0], pose.linearVelocity[1], pose.linearVelocity[2]}},
            {"angularVelocity",
             QJsonArray{pose.angularVelocity[0], pose.angularVelocity[1], pose.angularVelocity[2]}}});
    }
    return {{"backend", "Jolt Physics 5.5.0 SSE2 /MT"},
            {"fixed_step", 1. / 60},
            {"steps", double(impl_->steps)},
            {"dropped_steps", double(impl_->dropped)},
            {"contacts", double(impl_->contacts.added)},
            {"active", active()},
            {"bodies", bodies},
            {"constraints", int(impl_->constraints.size())}};
}
}  // namespace cd::scene3d
