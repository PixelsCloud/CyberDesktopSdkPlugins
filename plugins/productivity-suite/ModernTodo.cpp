#include "plugins/productivity-suite/ModernTodo.h"

#include <CyberCanvas/List.h>
#include <sdk/Appearance.h>
#include <sdk/Canvas.h>
#include <sdk/Controls.h>
#include <sdk/Interaction.h>
#include <sdk/Typography.h>
#include <sdk/WindowsFonts.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "plugins/productivity-suite/Productivity.h"

namespace productivity {
namespace {
using cybercanvas::Rect;
constexpr uint32_t kBar = 50;

void label(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const std::wstring& text, Rect r, double size,
           uint32_t color, bool bold = false, bool center = false) {
    auto style = cdsdk::textStyle(fonts, size, center);
    style.ellipsis = true;
    style.weight = bold ? cybercanvas::FontWeight::SemiBold : cybercanvas::FontWeight::Normal;
    canvas.text(text, style, {r.x, r.y, r.width, r.height}, color);
}

bool contains(Rect area, double x, double y) {
    return x >= area.x && y >= area.y && x < area.x + area.width && y < area.y + area.height;
}
}  // namespace

ModernTodoLayout modernTodoLayout(double width, double height) {
    ModernTodoLayout result;
    if (!std::isfinite(width) || !std::isfinite(height) || width < 40 || height < 40) {
        return result;
    }
    const double s = std::min(width / 308, height / 188);
    result.scale = s;
    result.row = 40 * s;
    result.bounds = {0, 0, width, height};
    result.title = {14 * s, 12 * s, 57 * s, 24 * s};
    result.count = {73 * s, 16 * s, 32 * s, 16 * s};
    result.add = {width - 68 * s, 12 * s, 54 * s, 24 * s};
    const double available = std::max(result.row, height - 58 * s);
    const double viewport = std::floor(available / result.row) * result.row;
    result.viewport = {12 * s, 46 * s, width - 14 * s, viewport};
    return result;
}

bool canAddTodo(const Data& data) {
    if (data.tasks.size() >= 20) {
        return false;
    }
    size_t bytes = data.tasks.size();
    for (const auto& task : data.tasks) {
        bytes += task.text.size();
    }
    return bytes < 2048;
}

std::vector<Hit> modernTodoHitRegions(const Data& data, const ModernTodoLayout& layout) {
    if (layout.bounds.width <= 0) {
        return {};
    }
    const double maximum = std::max(0., double(data.tasks.size()) - layout.viewport.height / layout.row);
    const double offset = std::clamp(data.todoOffset, 0., maximum);
    std::vector<Hit> hits{{{layout.add.x, layout.add.y, layout.add.width, layout.add.height}, int(kTodoAdd)}};
    const auto add = [&](double x, double y, double width, double height, int id) {
        const double top = std::max(y, layout.viewport.y);
        const double bottom = std::min(y + height, layout.viewport.y + layout.viewport.height);
        if (bottom > top) {
            hits.push_back({{x, top, width, bottom - top}, id});
        }
    };
    for (size_t i = 0; i < data.tasks.size(); ++i) {
        const double top = layout.viewport.y + (double(i) - offset) * layout.row;
        if (top + layout.row <= layout.viewport.y || top >= layout.viewport.y + layout.viewport.height) {
            continue;
        }
        const double remove = layout.bounds.width - 62 * layout.scale;
        add(layout.viewport.x, top, remove - layout.viewport.x, layout.row, int(kTodoToggle + i));
        add(remove, top + 8 * layout.scale, 50 * layout.scale, 28 * layout.scale, int(kTodoDelete + i));
    }
    return hits;
}

struct ModernTodo::Impl {
    cdsdk::Controls controls;
    cdsdk::Interaction pointer;
    cybercanvas::ScrollView scroll{{.width = 3, .margin = 3, .minimumThumb = 18}};
    ModernTodoLayout layout;
    cybercanvas::Point origin;
    std::function<void(uint32_t)> action;
    bool overBar = false;

    Rect row(size_t index) const {
        return {layout.viewport.x, layout.viewport.y + double(index) * layout.row - scroll.offset(),
                scroll.contentArea().width, layout.row};
    }

    Rect deletion(Rect row) const {
        return {layout.bounds.width - 62 * layout.scale, row.y + 8 * layout.scale, 50 * layout.scale,
                28 * layout.scale};
    }

    void changed() {
        if (action) {
            action(kTodoScroll + uint32_t(std::lround(scroll.offset() / layout.row * kTodoScrollPrecision)));
        }
    }
};

ModernTodo::ModernTodo() : impl_(std::make_unique<Impl>()) {}

ModernTodo::~ModernTodo() {
    cancel();
}

void ModernTodo::bind(const CdCreateContext& context, std::function<void(uint32_t)> action) {
    impl_->action = std::move(action);
    impl_->controls.bind(context, impl_->action);
    impl_->pointer.bind(context);
}

void ModernTodo::sync(const Data& data, const cdsdk::Settings& settings, CdRect safe) {
    auto& p = *impl_;
    p.layout = modernTodoLayout(safe.width, safe.height);
    if (p.layout.bounds.width <= 0) {
        return;
    }
    p.origin = {safe.x, safe.y};
    p.scroll.arrange(p.layout.viewport, data.tasks.size() * p.layout.row);
    p.scroll.scrollTo(data.todoOffset * p.layout.row, false);
    p.pointer.regions({p.scroll.region(kBar, p.origin)});
    if (p.pointer.router.captured()) {
        return;
    }
    const bool english = settings.at("language").text == "en";
    std::vector<cdsdk::Controls::Item> items;
    for (const auto& hit : modernTodoHitRegions(data, p.layout)) {
        const auto id = uint32_t(hit.action);
        const auto r = hit.rect;
        if (id == kTodoAdd) {
            items.push_back({id, {r.x, r.y, r.width, r.height}, english ? "Add task" : "添加待办", canAddTodo(data)});
        } else {
            const bool remove = id >= kTodoDelete;
            const auto& task = data.tasks[id - (remove ? kTodoDelete : kTodoToggle)];
            items.push_back({id,
                             {r.x, r.y, r.width, r.height},
                             remove ? (english ? "Delete " : "删除 ") + task.text : task.text,
                             true,
                             !remove,
                             !remove && task.done});
        }
    }
    p.controls.items(std::move(items), p.origin);
}

void ModernTodo::input(const CdInput& input) {
    auto& p = *impl_;
    if (p.layout.row <= 0) {
        return;
    }
    const double x = input.x - p.origin.x, y = input.y - p.origin.y;
    if (input.kind == CD_INPUT_WHEEL) {
        if (contains(p.layout.viewport, x, y) &&
            p.scroll.scrollBy(input.wheel_delta > 0 ? -p.layout.row : p.layout.row, false)) {
            p.changed();
        }
        return;
    }
    const bool bar = p.pointer.router.captured() || p.pointer.router.hit({input.x, input.y}) == kBar;
    if (bar && !p.overBar) {
        p.controls.cancel();
    }
    p.overBar = bar;
    const auto result = p.pointer.input(input);
    if (p.scroll.drag(result, kBar)) {
        p.changed();
    }
    if (!bar) {
        p.controls.input(input);
    }
}

void ModernTodo::cancel() {
    impl_->pointer.cancel();
    impl_->controls.cancel();
    impl_->scroll.cancel();
    impl_->overBar = false;
}

void ModernTodo::paint(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const cdsdk::Settings& settings,
                       const Data& data, double width, double height) {
    auto& p = *impl_;
    const auto layout = modernTodoLayout(width, height);
    if (layout.bounds.width <= 0) {
        return;
    }
    const auto style = cdsdk::widgetAppearance(settings);
    const double s = layout.scale;
    const bool english = settings.at("language").text == "en";
    const auto soft = cdsdk::mixColor(style.surface, style.accent, .10);
    const auto muted = cdsdk::mixColor(style.surface, style.foreground, .40);
    const bool dark =
        .2126 * (style.surface >> 24) + .7152 * ((style.surface >> 16) & 255) + .0722 * ((style.surface >> 8) & 255) <
        140;
    auto box = [&](Rect r, double radius, uint32_t color) {
        canvas.box(r.x, r.y, r.width, r.height, radius, color);
    };
    cdsdk::widgetBackground(canvas, style, layout.bounds);
    label(canvas, fonts, english ? L"Tasks" : L"待办清单", layout.title, 12 * s, style.foreground, true);
    const auto done = std::count_if(data.tasks.begin(), data.tasks.end(), [](const auto& task) {
        return task.done;
    });
    box(layout.count, 5 * s, soft);
    label(canvas, fonts, std::to_wstring(done) + L" / " + std::to_wstring(data.tasks.size()), layout.count, 8 * s,
          style.secondary, false, true);
    const bool enabled = canAddTodo(data);
    const auto addVisual = p.controls.visual(kTodoAdd);
    box(layout.add, 7 * s,
        cdsdk::mixColor(style.surface, enabled ? style.accent : muted, addVisual.hovered ? .18 : .10));
    const auto addInk = enabled ? style.accent : muted;
    p.controls.icons.paint(canvas, {layout.add.x + 7 * s, layout.add.y + 6 * s, 12 * s, 12 * s}, "plus", addInk);
    label(canvas, fonts, english ? L"Add" : L"添加", {layout.add.x + 24 * s, layout.add.y, 26 * s, layout.add.height},
          10 * s, addInk, true);
    if (data.tasks.empty()) {
        label(canvas, fonts, english ? L"No tasks yet" : L"暂无待办", layout.viewport, 12 * s, style.secondary, false,
              true);
    }
    canvas.clipped({layout.viewport.x, layout.viewport.y, layout.viewport.width, layout.viewport.height}, [&] {
        for (size_t i = 0; i < data.tasks.size(); ++i) {
            const auto r = p.row(i);
            if (r.y + r.height <= layout.viewport.y || r.y >= layout.viewport.y + layout.viewport.height) {
                continue;
            }
            const auto& task = data.tasks[i];
            const auto color = task.done ? muted : style.foreground;
            const auto checkbox = Rect{15 * s, r.y + 14 * s, 16 * s, 16 * s};
            if (task.done) {
                box(checkbox, 5 * s, cdsdk::mixColor(style.surface, style.foreground, .32));
                p.controls.icons.paint(canvas, {checkbox.x + 2 * s, checkbox.y + 2 * s, 12 * s, 12 * s}, "check",
                                       dark ? cdsdk::mixColor(style.surface, style.foreground, .8) : style.surface);
            } else {
                canvas.strokeBox(checkbox, 5 * s, cdsdk::mixColor(style.surface, style.foreground, .20), {.width = s});
            }
            const auto remove = p.deletion(r);
            const auto textArea = Rect{41 * s, r.y + 6 * s, remove.x - 53 * s, r.height - 6 * s};
            const auto text = wide(task.text);
            label(canvas, fonts, text, textArea, 12 * s, color);
            if (task.done) {
                auto font = cdsdk::textStyle(fonts, 12 * s, false);
                const double textWidth = std::min(textArea.width, canvas.measureText(text, font).width);
                canvas.line(textArea.x, textArea.y + textArea.height / 2, textArea.x + textWidth,
                            textArea.y + textArea.height / 2, color, .8 * s);
            }
            const auto visual = p.controls.visual(kTodoDelete + uint32_t(i));
            const auto deletion = visual.hovered ? 0xD95056FF : task.done ? muted : style.secondary;
            if (visual.hovered) {
                box(remove, 6 * s, cdsdk::mixColor(style.surface, 0xD95056FF, .10));
            }
            p.controls.icons.paint(canvas, {remove.x + 4 * s, remove.y + 6 * s, 12 * s, 12 * s}, "trash-2", deletion);
            label(canvas, fonts, english ? L"Delete" : L"删除", {remove.x + 21 * s, remove.y, 29 * s, remove.height},
                  9 * s, deletion);
            if (i + 1 < data.tasks.size()) {
                canvas.line(14 * s, r.y + r.height, width - 20 * s, r.y + r.height,
                            cdsdk::mixColor(style.surface, style.foreground, .08), .45 * s);
            }
        }
    });
    auto theme = cybercanvas::WidgetTheme::light();
    theme.track = style.secondary;
    theme.muted = style.secondary;
    theme.accent = style.accent;
    p.scroll.draw(canvas, theme);
    p.controls.drawFocus(canvas, theme);
}
}  // namespace productivity
