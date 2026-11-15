#pragma once

class QDir;
class QJsonObject;

QJsonObject runScene3DEndurance(const QDir& output, unsigned seconds, bool sharedWorlds = false);
