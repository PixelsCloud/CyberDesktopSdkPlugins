#include "runtime/scene3d/WorldProtocol.h"

#include <QByteArray>
#include <QDir>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QString>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace cd::scene3d {
namespace {
void require(bool condition, const char* message) {
    if (!condition) {
        throw std::invalid_argument(message);
    }
}

QJsonObject document(const char* data, uint32_t bytes, uint32_t maximum) {
    require(data && bytes > 0 && bytes <= maximum, "Shared-scene JSON exceeds its byte limit");
    const auto json = QJsonDocument::fromJson(QByteArray::fromRawData(data, qsizetype(bytes)));
    require(json.isObject(), "Shared-scene request is not a UTF-8 JSON object");
    return json.object();
}

void vector(const QJsonObject& object, const char* key, qsizetype count, double low, double high,
            bool required = false) {
    if (!object.contains(key) && !required) {
        return;
    }
    const auto values = object.value(key).toArray();
    require(values.size() == count, "Shared-scene vector dimension is invalid");
    double norm = 0;
    for (const auto& item : values) {
        const double value = item.toDouble(std::numeric_limits<double>::quiet_NaN());
        require(std::isfinite(value) && value >= low && value <= high, "Shared-scene vector value is invalid");
        norm += value * value;
    }
    if (std::strcmp(key, "rotation") == 0) {
        require(std::abs(norm - 1) < .001, "Shared-scene quaternion is not normalized");
    }
}

void scalar(const QJsonObject& object, const char* key, double low, double high) {
    if (object.contains(key)) {
        const auto value = object.value(key).toDouble(std::numeric_limits<double>::quiet_NaN());
        require(std::isfinite(value) && value >= low && value <= high, "Shared-scene scalar value is invalid");
    }
}

void pose(const QJsonObject& object, bool required = false) {
    vector(object, "position", 3, -1000, 1000, required);
    vector(object, "rotation", 4, -1, 1, required);
    vector(object, "scale", 3, .001, 100);
    vector(object, "velocity", 3, -100, 100);
    vector(object, "angularVelocity", 3, -100, 100);
}
}  // namespace

CdResult worldCapabilities(CdScene3DWorldCapabilities* output) {
    if (!output || output->struct_size < 8) {
        return CD_ERROR_ARGUMENT;
    }
    const CdScene3DWorldCapabilities value{sizeof(value),
                                           1,
                                           CD_SCENE3D_WORLD_DEPTH | CD_SCENE3D_WORLD_SHADOWS |
                                               CD_SCENE3D_WORLD_TRANSPARENCY | CD_SCENE3D_WORLD_FOUNTAIN |
                                               CD_SCENE3D_WORLD_AUDIO_WAVES | CD_SCENE3D_WORLD_SPACE_CREATURE |
                                               (CD_SCENE3D_PHYSICS_AVAILABLE ? CD_SCENE3D_WORLD_PHYSICS : 0u),
                                           32,
                                           64,
                                           32 * 1024,
                                           2048};
    const auto capacity = std::min(output->struct_size, uint32_t(sizeof(value)));
    std::memcpy(output, &value, capacity);
    output->struct_size = capacity;
    return CD_OK;
}

QJsonObject parseWorldConfiguration(const char* json, uint32_t bytes, const QString& pluginDirectory) {
    auto result = document(json, bytes, 32 * 1024);
    require(result.value("version").toInt(-1) == 1, "Unsupported shared-scene schema version");
    const bool referenced = result.contains("source");
    if (referenced) {
        const auto path = result.value("source").toString();
        require(!path.isEmpty() && path.size() <= 4096 && !path.contains(QChar(0)) &&
                    path.endsWith(".cdscene", Qt::CaseInsensitive) && !result.contains("entities") &&
                    !result.contains("constraints") && !result.contains("gravity"),
                "A referenced world requires one .cdscene source and no inline entities");
        result["source"] = QDir::cleanPath(QDir(pluginDirectory).absoluteFilePath(path));
    }
    auto entities = result.value("entities").toArray();
    require(referenced || (!entities.isEmpty() && entities.size() <= 32), "Shared scenes require 1..32 entities");
    QSet<QString> ids, bodies;
    QSet<QString> dynamicBodies;
    for (qsizetype index = 0; index < entities.size(); ++index) {
        auto entity = entities[index].toObject();
        const auto id = entity.value("id").toString();
        require(!id.isEmpty() && id.size() <= 64 && !id.contains(QChar(0)) && !ids.contains(id),
                "Shared-scene entity IDs must be unique");
        ids.insert(id);
        auto asset = entity.value("asset").toString();
        require(!asset.isEmpty() && asset.size() <= 4096 && !asset.contains(QChar(0)) &&
                    !asset.endsWith(".cdscene", Qt::CaseInsensitive) && asset != "builtin:shared" &&
                    asset != "builtin:physics" && asset != "builtin:container" && !asset.startsWith("world:"),
                "Invalid or nested shared-scene entity asset");
        if (!asset.startsWith("builtin:")) {
            entity["asset"] = QDir::cleanPath(QDir(pluginDirectory).absoluteFilePath(asset));
        }
        pose(entity);
        for (const auto* property : {"visible", "castsShadow"}) {
            require(!entity.contains(property) || entity.value(property).isBool(),
                    "Invalid shared-scene visibility flag");
        }
        require(!entity.contains("parent") || entity.value("parent").isString(), "Invalid shared-scene parent ID");
        require(!entity.contains("material") || entity.value("material").isObject(),
                "Invalid shared-scene material object");
        require(!entity.contains("body") || entity.value("body").isObject(), "Invalid Physics3D body object");
        const auto material = entity.value("material").toObject();
        vector(material, "color", 4, 0, 1);
        scalar(material, "metallic", 0, 1);
        scalar(material, "roughness", .04, 1);
        const auto body = entity.value("body").toObject();
        if (!body.isEmpty()) {
            require(CD_SCENE3D_PHYSICS_AVAILABLE, "This host was built without optional Physics3D support");
            require(entity.value("parent").toString().isEmpty(), "Physics3D bodies must be world-root entities");
            const auto motion = body.value("motion").toString(), shape = body.value("shape").toString();
            require(motion == "static" || motion == "dynamic" || motion == "kinematic", "Unsupported Physics3D motion");
            require(shape == "box" || shape == "sphere", "Unsupported Physics3D collision proxy");
            vector(body, "size", 3, .02, 100, true);
            if (shape == "sphere") {
                const auto size = body.value("size").toArray();
                require(std::abs(size[0].toDouble() - size[1].toDouble()) < .001 &&
                            std::abs(size[0].toDouble() - size[2].toDouble()) < .001,
                        "Physics3D spheres require uniform diameter");
            }
            vector(body, "velocity", 3, -100, 100);
            vector(body, "angularVelocity", 3, -100, 100);
            scalar(body, "mass", .01, 1000);
            for (const auto* property : {"friction", "restitution", "linearDamping", "angularDamping"}) {
                scalar(body, property, 0, 1);
            }
            scalar(body, "gravityFactor", 0, 4);
            bodies.insert(id);
            if (motion == "dynamic") {
                dynamicBodies.insert(id);
            }
        }
        entities[index] = entity;
    }
    QHash<QString, QString> parents;
    for (const auto& value : entities) {
        const auto entity = value.toObject();
        const auto parent = entity.value("parent").toString();
        require(parent.isEmpty() || (parent != entity.value("id").toString() && ids.contains(parent)),
                "Shared-scene parent is missing or self-referential");
        parents.insert(entity.value("id").toString(), parent);
    }
    for (const auto& id : ids) {
        auto parent = parents.value(id);
        QSet<QString> visited{id};
        while (!parent.isEmpty()) {
            require(!visited.contains(parent), "Shared-scene entity hierarchy contains a cycle");
            visited.insert(parent);
            parent = parents.value(parent);
        }
    }
    require(!result.contains("constraints") || result.value("constraints").isArray(),
            "Invalid Physics3D constraints array");
    const auto links = result.value("constraints").toArray();
    require(links.size() <= 64, "Physics3D constraint budget exceeded");
    for (const auto& value : links) {
        const auto link = value.toObject();
        const auto type = link.value("type").toString();
        const auto first = link.value("bodyA").toString(), second = link.value("bodyB").toString();
        require((type == "hinge" || type == "distance") && bodies.contains(first) &&
                    (second.isEmpty() || bodies.contains(second)) && first != second,
                "Invalid Physics3D constraint bodies or type");
        require(dynamicBodies.contains(first) || dynamicBodies.contains(second),
                "Physics3D constraints require at least one dynamic body");
        vector(link, "anchor", 3, -1000, 1000);
        vector(link, "anchorB", 3, -1000, 1000);
        vector(link, "axis", 3, -1, 1);
        if (link.contains("axis")) {
            const auto axis = link.value("axis").toArray();
            double norm = 0;
            for (const auto& component : axis) {
                norm += component.toDouble() * component.toDouble();
            }
            require(norm > .01, "Physics3D hinge axis is degenerate");
        }
        scalar(link, "minAngle", -3.141593, 3.141593);
        scalar(link, "maxAngle", -3.141593, 3.141593);
        scalar(link, "minDistance", 0, 1000);
        scalar(link, "maxDistance", 0, 1000);
        require(
            link.value("minAngle").toDouble(-3.141592653589793) <= link.value("maxAngle").toDouble(3.141592653589793),
            "Physics3D hinge limits are reversed");
        require(link.value("minDistance").toDouble(0) <= link.value("maxDistance").toDouble(1),
                "Physics3D distance limits are reversed");
    }
    vector(result, "gravity", 3, -100, 100);
    require(!result.contains("state") || result.value("state").isObject(), "Invalid shared-scene checkpoint object");
    const auto state = result.value("state").toObject();
    require(!state.contains("entities") || state.value("entities").isArray(),
            "Invalid shared-scene checkpoint entities");
    const auto poses = state.value("entities").toArray();
    require(poses.size() <= 32, "Shared-scene checkpoint exceeds its entity budget");
    QSet<QString> restored;
    for (const auto& value : poses) {
        const auto entity = value.toObject();
        const auto id = entity.value("id").toString();
        require(!id.isEmpty() && id.size() <= 64 && !id.contains(QChar(0)) && (referenced || ids.contains(id)) &&
                    !restored.contains(id),
                "Shared-scene checkpoint references an invalid entity");
        restored.insert(id);
        pose(entity, true);
        require(!entity.contains("active") || entity.value("active").isBool(), "Invalid checkpoint activity flag");
    }
    if (!referenced) {
        result["entities"] = entities;
    }
    return result;
}

QJsonObject parseWorldCommand(const char* json, uint32_t bytes) {
    const auto result = document(json, bytes, 2048);
    const auto type = result.value("type").toString();
    if (type == "audio-waves" || type == "space-creature") {
        vector(result, "bands", 63, 0, 1, true);
        vector(result, "color", 3, 0, 1);
        vector(result, "accent", 3, 0, 1);
        vector(result, "gradient_color", 3, 0, 1);
        scalar(result, "sample_rate", 8000, 384000);
        scalar(result, "gain", .25, 5);
        scalar(result, "density", .5, 1.5);
        scalar(result, "point_size", .5, 2.5);
        scalar(result, "glow", 0, 2);
        scalar(result, "pixel_scale", .5, 4);
        scalar(result, "footprint_cells", 8, 48);
        scalar(result, "line_width", .3, 2);
        scalar(result, "exposure", .5, 3);
        scalar(result, "fill", .65, 1);
        scalar(result, "amplitude", .25, 2);
        scalar(result, "propagation", .5, 2);
        scalar(result, "retention_seconds", 2, 12);
        scalar(result, "camera_speed", .25, 2);
        for (const auto* key :
             {"light", "beat_sync", "camera_motion", "camera_flythrough", "flow_gradient", "random_palette"}) {
            require(!result.contains(key) || result.value(key).isBool(), "Invalid audio wave flag");
        }
        if (result.contains("camera_path")) {
            const auto path = result.value("camera_path").toString();
            require(path == "side" || path == "orbit", "Unknown audio wave camera path");
        }
        if (result.contains("style")) {
            const auto style = result.value("style").toString();
            require(type == "audio-waves" && (style == "tunnel" || style == "halo" || style == "vortex"),
                    "Unknown audio wave style");
        }
        return result;
    }
    if (type == "fountain") {
        vector(result, "bands", 63, 0, 1, true);
        vector(result, "color", 3, 0, 1);
        scalar(result, "gain", .25, 5);
        scalar(result, "sample_rate", 8000, 384000);
        scalar(result, "rhythm_strength", 0, 2);
        scalar(result, "density", .5, 1.5);
        scalar(result, "radius", .004, .025);
        scalar(result, "choreography_speed", .5, 2);
        scalar(result, "direction", -180, 180);
        scalar(result, "spread", .25, 1.5);
        scalar(result, "jet_height", .5, 1.3);
        scalar(result, "jet_size", .5, 2);
        scalar(result, "nozzle_size", .5, 1.5);
        scalar(result, "camera_speed", .25, 2);
        scalar(result, "camera_motion", 0, 1.5);
        for (const auto* key : {"center_color", "arch_color", "outer_color"}) {
            vector(result, key, 3, 0, 1);
        }
        if (result.contains("pattern")) {
            const auto pattern = result.value("pattern").toString();
            require(pattern == "auto" || pattern == "fan" || pattern == "arches" || pattern == "wave" ||
                        pattern == "sweep" || pattern == "duet" || pattern == "chase" || pattern == "blossom" ||
                        pattern == "weave" || pattern == "orbit",
                    "Unknown fountain pattern");
        }
        if (result.contains("camera_mode")) {
            const auto camera = result.value("camera_mode").toString();
            require(camera == "fixed" || camera == "orbit" || camera == "cinematic", "Unknown fountain camera mode");
        }
        for (const auto* key :
             {"light", "colored", "choreography", "random_choreography", "beat_sync", "group_colors"}) {
            require(!result.contains(key) || result.value(key).isBool(), "Invalid fountain appearance flag");
        }
        return result;
    }
    require(type == "pose" || type == "impulse" || type == "velocity" || type == "reset",
            "Unknown shared-scene command");
    if (type != "reset") {
        const auto id = result.value("id").toString();
        require(!id.isEmpty() && id.size() <= 64, "Shared-scene command needs a stable entity ID");
    }
    if (type == "pose") {
        pose(result, true);
    } else if (type == "impulse" || type == "velocity") {
        vector(result, "value", 3, -100, 100, true);
        vector(result, "angular", 3, -100, 100);
    }
    return result;
}

bool worldCommandTargetsScene(const QJsonObject& session, const QJsonObject& command) {
    if (command.value("type") == "space-creature") {
        return session.value("spaceCreature").isObject();
    }
    if (command.value("type") == "audio-waves") {
        return session.value("audioWaves").isObject();
    }
    if (command.value("type") == "fountain") {
        return session.value("fountain").isObject();
    }
    const auto entities = session.value("world").toObject().value("entities").toArray();
    return command.value("type") == "reset" ? !entities.isEmpty()
                                            : std::any_of(entities.begin(), entities.end(), [&](const auto& value) {
                                                  return value.toObject().value("id") == command.value("id");
                                              });
}

CdResult worldSnapshot(const QJsonObject& session, char* json, uint32_t capacity, uint32_t* needed) {
    if (!needed || (!json && capacity)) {
        return CD_ERROR_ARGUMENT;
    }
    auto result = session.value("world").toObject();
    result["version"] = 1;
    result["state"] = session.value("state");
    result["epoch"] = session.value("epoch");
    result["inputSequence"] = session.value("inputSequence");
    result["selectedEntity"] = session.value("selectedEntity");
    result["message"] = session.value("message");
    result["commandError"] = session.value("worldCommandError");
    result["rejectedSequence"] = session.value("worldCommandRejectedSequence");
    const auto data = QJsonDocument(result).toJson(QJsonDocument::Compact);
    *needed = uint32_t(data.size()) + 1;
    if (*needed > 64 * 1024) {
        return CD_ERROR_BUFFER;
    }
    if (!json && !capacity) {
        return CD_OK;
    }
    if (capacity < *needed) {
        return CD_ERROR_BUFFER;
    }
    std::memcpy(json, data.constData(), size_t(data.size()));
    json[data.size()] = '\0';
    return CD_OK;
}
}  // namespace cd::scene3d
