#pragma once

#include <cstdint>

#include "sdk/services/Scene3DWorld.h"

class QJsonObject;
class QString;

namespace cd::scene3d {
CdResult worldCapabilities(CdScene3DWorldCapabilities* output);
QJsonObject parseWorldConfiguration(const char* json, std::uint32_t bytes, const QString& pluginDirectory);
QJsonObject parseWorldCommand(const char* json, std::uint32_t bytes);
bool worldCommandTargetsScene(const QJsonObject& session, const QJsonObject& command);
CdResult worldSnapshot(const QJsonObject& session, char* json, std::uint32_t capacity, std::uint32_t* needed);
}  // namespace cd::scene3d
