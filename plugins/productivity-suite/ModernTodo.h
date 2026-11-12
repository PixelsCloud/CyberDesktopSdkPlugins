#pragma once

#include <CyberCanvas/Types.h>
#include <sdk/PluginApi.h>

#include <functional>
#include <memory>
#include <vector>

namespace cdsdk {
class Canvas;
class Settings;
class WindowsFonts;
}  // namespace cdsdk

namespace productivity {
struct Data;
struct Hit;
inline constexpr uint32_t kTodoAdd = 10, kTodoToggle = 100, kTodoDelete = 200, kTodoScroll = 10000;
inline constexpr double kTodoScrollPrecision = 1024;

struct ModernTodoLayout {
    cybercanvas::Rect bounds, title, count, add, viewport;
    double scale = 1, row = 40;
};

ModernTodoLayout modernTodoLayout(double width, double height);
bool canAddTodo(const Data& data);
std::vector<Hit> modernTodoHitRegions(const Data& data, const ModernTodoLayout& layout);

class ModernTodo {
public:
    ModernTodo();
    ~ModernTodo();
    void bind(const CdCreateContext& context, std::function<void(uint32_t)> action);
    void sync(const Data& data, const cdsdk::Settings& settings, CdRect safe);
    void input(const CdInput& input);
    void cancel();
    void paint(cdsdk::Canvas& canvas, const cdsdk::WindowsFonts& fonts, const cdsdk::Settings& settings,
               const Data& data, double width, double height);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace productivity
