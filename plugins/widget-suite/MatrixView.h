#pragma once

#include <memory>

namespace cdsdk {
class Canvas;
class Settings;
struct WidgetAppearance;
}  // namespace cdsdk

namespace widgetplugin {
struct Spec;
struct Spectrum;

class MatrixView {
public:
    explicit MatrixView(cdsdk::Canvas& canvas);
    ~MatrixView();

    void draw(Spec spec, const cdsdk::Settings& settings, const Spectrum& spectrum, float width, float height,
              double dpi, bool modern, const cdsdk::WidgetAppearance& appearance);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace widgetplugin
