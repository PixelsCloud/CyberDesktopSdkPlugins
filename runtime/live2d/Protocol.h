#pragma once
#include "runtime/render-bridge/Packet.h"

namespace cd::live2d {
constexpr int kProtocolVersion = 1;
using cd::renderbridge::consume;
using cd::renderbridge::encode;
using cd::renderbridge::kMaxPacket;
using cd::renderbridge::kMaxSurfaceEdge;
using cd::renderbridge::kMaxSurfacePixels;
using cd::renderbridge::validSurfaceSize;
}  // namespace cd::live2d