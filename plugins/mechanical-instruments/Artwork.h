#pragma once

#include <CyberCanvas/PanelLayout.h>
#include <sdk/Images.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

#include "plugins/mechanical-instruments/Icons.h"

namespace mechanicalart {
using cybercanvas::Canvas;
using cybercanvas::Point;
using cybercanvas::Rect;
using cybercanvas::Size;
inline constexpr uint32_t kIvory = 0xf1e8d0ff;
inline constexpr uint32_t kBrass = 0xd9b46cff;

enum class Kind { Timer, Disk, Player, Weather };

struct Stage {
    double scale = 1;
    Point origin;
    Point horizontalBand{}, verticalBand{};
    Size expansion{};
    double rigidColumn = 0;
    Point verticalBand2{};
    Rect available{};
    Rect visible{};

    Rect map(Rect r) const;
    Rect place(Rect r) const;
    Rect local(Rect r) const;
    void frame(Canvas& canvas, const cybercanvas::ImageData& image, Rect source) const;

    template <class Paint>
    void draw(Canvas& canvas, Paint&& paint) const {
        auto invoke = [&] {
            paint();
        };
        drawImpl(canvas, &invoke, [](void* context) {
            (*static_cast<decltype(invoke)*>(context))();
        });
    }

private:
    void drawImpl(Canvas& canvas, void* context, void (*paint)(void*)) const;
};

Stage fitFrame(Rect available, Rect visible, Point horizontalBand = {}, Point verticalBand = {},
               double rigidColumn = 0);

enum class Mount { Instrument, Fan, Weather, Counter };
void mounting(Canvas& canvas, const Stage& stage, Rect device, Rect available, Mount kind = Mount::Instrument);

Stage arrange(Kind kind, double width, double height);

Rect timerButton(unsigned index);

Rect playerButton(unsigned index);

void text(Canvas& c, const std::wstring& value, Rect bounds, double size, uint32_t color = kIvory, bool bold = true);

Point polar(Point center, double radius, double degrees);

void scale(Canvas& c, Point center, double radius, double maximum, bool ivory = false, bool full = false);

void needle(Canvas& c, Point center, double length, double degrees, bool valid = true);

class Artwork {
public:
    void bind(const CdCreateContext& context);

    void pause(bool paused);

    void onChange(std::function<void()> callback);

    bool pending() const;

    bool poll();

    std::shared_ptr<const cybercanvas::ImageData> material(Canvas& c, const std::string& name, double logicalEdge);

    bool body(Canvas& c, Kind kind, const Stage& stage);

    void icon(Canvas& c, const Stage& stage, Rect box, Icon symbol, uint32_t color = kIvory);

    void paintIcon(Canvas& c, Rect bounds, Icon symbol, uint32_t color = kIvory);

private:
    cdsdk::Images images_;
    std::filesystem::path root_;
    std::shared_ptr<const cybercanvas::ImageData> image_;
    std::map<std::string, std::shared_ptr<const cybercanvas::ImageData>> materials_;
};
}  // namespace mechanicalart
