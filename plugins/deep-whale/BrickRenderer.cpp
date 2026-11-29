#include <algorithm>
#include <numbers>

#include "plugins/deep-whale/BrickClock.h"

namespace deep_brick {
Renderer::Renderer(const CdCreateContext& context) {
    skin_.bind(context);
}

void Renderer::pause(bool paused) {
    skin_.pause(paused);
}

whaleskin::View Renderer::view(CdRect safe) {
    return skin_.view(safe, {1000, 156});
}

namespace {
void glyph(cybercanvas::Canvas& c, int digit, uint32_t color) {
    auto p = c.path(cybercanvas::FillRule::Alternate);
    for (const auto& contour : brickclock::glyph(digit)) {
        p.moveTo(contour.front());
        for (size_t i = 1; i < contour.size(); ++i) {
            p.lineTo(contour[i]);
        }
        p.close();
    }
    c.stroke(p, 0xe8d7b7ff, {.width = 2.6});
    c.fill(p, 0x284567ff);
    c.masked(p, [&] {
        c.saved([&] {
            c.translate(2, 2);
            c.fill(p, color);
        });
    });
}

void drawCarvings(cybercanvas::Canvas& c, const Model& model, uint32_t tint) {
    const auto& layout = model.digitLayout();
    for (size_t i = 0; i < model.digits().size(); ++i) {
        const auto origin = brickclock::digitOrigin(i, layout);
        const auto& carving = model.carvings()[i];
        c.saved([&] {
            c.translate(origin.x, origin.y);
            c.scale(layout.scale, layout.scale);
            const double reveal = std::clamp((carving.elapsed - .08) / .24, 0., 1.);
            if (reveal < 1) {
                glyph(c, carving.previous, tint);
            }
            c.clipped({-2, -2, 65, 104 * reveal}, [&] {
                glyph(c, model.digits()[i], tint);
            });
        });
    }
    for (double x : {152., 332.}) {
        for (double y : {28., 62.}) {
            c.oval(layout.origin.x + x * layout.scale + 6, layout.origin.y + y * layout.scale + 6, 6, 6, tint);
        }
    }
    for (const auto& chip : model.chips()) {
        const auto state = model.state(chip);
        c.saved([&] {
            c.translate(state.position.x * 100, state.position.y * 100);
            c.rotate(state.angle * 180 / std::numbers::pi);
            auto p = c.path();
            p.moveTo(chip.vertices.front());
            for (size_t i = 1; i < chip.vertices.size(); ++i) {
                p.lineTo(chip.vertices[i]);
            }
            p.close();
            const double opacity = std::clamp((kChipLifetime - model.chipAge(chip)) / .8, 0., 1.);
            c.fill(p, (tint & 0xffffff00) | uint32_t(opacity * 255));
        });
    }
}
}  // namespace

void Renderer::draw(cybercanvas::Canvas& c, const Model& model, const std::string& colors, const std::wstring& date,
                    const std::wstring& weekday) {
    const uint32_t tint = colors == "slate" ? 0xb5d9edff : colors == "sand" ? 0xe5cd9dff : 0x9dbedcff;
    skin_.artLayer(c, [&](auto& art) {
        skin_.backdrop(art);
        auto readout = skin_.region("readout");
        if (readout.width == 0) {
            readout = skin_.region("world");
        }
        const double inset = whaleskin::kClockReadoutInset;
        const double timeLeft = readout.x + inset, dateRight = readout.x + readout.width - inset;
        const double dateWidth = readout.width * .32, dateLeft = dateRight - dateWidth;
        const auto& layout = model.digitLayout();
        const double timeWidth = digitOrigin(model.digits().size() - 1, layout).x - layout.origin.x + 60 * layout.scale;
        const double timeHeight = 100 * layout.scale;
        const double scale = std::min((dateLeft - timeLeft - 10) / timeWidth, readout.height * .80 / timeHeight);
        art.clipped({readout.x, readout.y - 2, dateLeft - readout.x - 2, readout.height + 8}, [&] {
            art.saved([&] {
                art.translate(timeLeft - layout.origin.x * scale,
                              readout.y + (readout.height - timeHeight * scale) * .5 - layout.origin.y * scale);
                art.scale(scale, scale);
                drawCarvings(art, model, tint);
            });
        });
        const double row = readout.height * .42, top = readout.y + readout.height * .07;
        skin_.label(art, date, {dateLeft, top, dateWidth, row}, readout.height * .65, 0x284567ff);
        skin_.label(art, weekday, {dateLeft, top + row + 1, dateWidth, row}, readout.height * .46, 0x284567ff);
    });
}
}  // namespace deep_brick
