#include <sdk/Appearance.h>
#include <sdk/Controls.h>
#include <sdk/Language.h>

#include <string>
#include <utility>
#include <vector>

#include "plugins/living-common/Drawing.h"
#include "plugins/lunar-suite/Lunar.h"
#include "plugins/lunar-suite/MechanicalLunar.h"
#include "plugins/lunar-suite/ModernLunar.h"

namespace lunarplugin {
struct Renderer::Impl {
    living::Drawing draw;
    cdsdk::Controls controls;
    mechanicalart::Artwork artwork;
    std::unique_ptr<ModernLunar> modern;

    ModernLunar& plain() {
        if (!modern) {
            modern = std::make_unique<ModernLunar>();
        }
        return *modern;
    }
};

Renderer::Renderer() : impl_(std::make_unique<Impl>()) {}

Renderer::~Renderer() = default;

void Renderer::bind(const CdCreateContext& context, std::function<void(uint32_t)> action) {
    impl_->controls.bind(context, std::move(action));
    impl_->draw.bindGpu(context);
    impl_->artwork.bind(context);
}

void Renderer::pause(bool paused) {
    impl_->artwork.pause(paused);
}

bool Renderer::pendingImages() const {
    return impl_->artwork.pending();
}

void Renderer::input(const CdInput& event) {
    impl_->controls.input(event);
}

void Renderer::cancelInput() {
    impl_->controls.cancel();
}

void Renderer::syncInput(Spec spec, const cdsdk::Settings& settings, View view, CdRect safe) {
    std::vector<cdsdk::Controls::Item> items;
    const double w = safe.width, h = safe.height;
    if (spec.mechanical && w > 20 && h > 20) {
        const auto layout = mechanicalLunarLayout(spec, w, h);
        if (spec.rows == 1) {
            items.push_back({3, layout.stage.map(layout.visible), "Today"});
        } else {
            items = {{1, layout.stage.map(layout.previous), "Previous month",
                      shiftMonth(view.selected, -1) != view.selected},
                     {2, layout.stage.map(layout.next), "Next month", shiftMonth(view.selected, 1) != view.selected},
                     {3, layout.stage.map(layout.header), "Today"}};
            if (spec.rows >= 4) {
                const auto month = monthGrid(view.selected, settings.at("week_start").text == "monday");
                const cybercanvas::CalendarGrid grid{layout.dates, size_t(month.rows)};
                for (size_t i = 0; i < size_t(month.rows * 7); ++i) {
                    const auto day = month.dates[i];
                    if (valid(day) && (day.month == view.selected.month || settings.at("adjacent_days").integer)) {
                        items.push_back({uint32_t(100 + i), layout.stage.map(grid.cell(i)),
                                         std::to_string(day.year) + "-" + std::to_string(day.month) + "-" +
                                             std::to_string(day.day)});
                    }
                }
            }
        }
        impl_->controls.items(std::move(items), {safe.x, safe.y});
        return;
    }
    if (w > 20 && h > 20) {
        impl_->plain().syncInput(impl_->controls, spec, settings, view, safe);
    } else {
        impl_->controls.items({}, {safe.x, safe.y});
    }
}

bool Renderer::render(Spec spec, const cdsdk::Settings& settings, View view, const CdFrame& frame, CdRect safe) {
    const cdsdk::LanguageScope languageScope(settings.at("language").text);
    try {
        auto painting = impl_->draw.frame(frame, safe);
        const auto area = painting.area();
        syncInput(spec, settings, view, {safe.x, safe.y, area.width, area.height});
        if (area.width > 20 && area.height > 20 && valid(view.selected)) {
            if (spec.mechanical) {
                drawMechanicalLunar(impl_->draw, impl_->artwork, impl_->controls, spec, settings, view, area.width,
                                    area.height);
            } else {
                impl_->plain().paint(impl_->draw, impl_->controls, spec, settings, view, area.width, area.height);
            }
        }
        auto focus = view.dark ? cybercanvas::WidgetTheme::dark() : cybercanvas::WidgetTheme::light();
        if (!spec.mechanical) {
            focus.accent = cdsdk::widgetAppearance(settings).accent;
        }
        impl_->controls.drawFocus(impl_->draw, focus);
        painting.finish();
        return true;
    } catch (...) {
        return false;
    }
}

bool Renderer::save(const std::wstring& filename, const CdFrame& frame) {
    return impl_->draw.save(filename, frame);
}

int hit(Spec spec, double w, double h, double x, double y) {
    if (x < 0 || y < 0 || x >= w || y >= h || spec.rows == 1) {
        return 0;
    }
    if (spec.mechanical) {
        const auto layout = mechanicalLunarLayout(spec, w, h);
        for (const auto& [box, result] :
             {std::pair{layout.previous, -1}, std::pair{layout.next, 1}, std::pair{layout.header, 2}}) {
            const auto mapped = layout.stage.map(box);
            if (x >= mapped.x && y >= mapped.y && x < mapped.x + mapped.width && y < mapped.y + mapped.height) {
                return result;
            }
        }
        return 0;
    }
    const auto layout = modernLunarLayout(spec, w, h);
    for (const auto& [box, result] : {std::pair{layout.previous, -1}, std::pair{layout.next, 1},
                                      std::pair{layout.header, 2}, std::pair{layout.today, 2}}) {
        if (x >= box.x && y >= box.y && x < box.x + box.width && y < box.y + box.height) {
            return result;
        }
    }
    return 0;
}
}  // namespace lunarplugin
