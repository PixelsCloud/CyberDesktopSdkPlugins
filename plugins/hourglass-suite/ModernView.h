#pragma once

namespace cdsdk {
class Canvas;
}

namespace hourglassplugin {
class Model;
struct Options;

void drawModernHourglass(cdsdk::Canvas&, const Model&, const Options&, double width, double height);
}  // namespace hourglassplugin
