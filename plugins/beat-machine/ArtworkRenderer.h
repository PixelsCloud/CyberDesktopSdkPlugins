#pragma once

#include <sdk/Images.h>

#include <filesystem>
#include <memory>

namespace cybercanvas {
class Canvas;
struct SceneViewport;
struct Size;
}  // namespace cybercanvas

namespace beatmachine {
class Model;
struct Appearance;

class ArtworkRenderer {
public:
    explicit ArtworkRenderer(const std::filesystem::path& assets);
    ~ArtworkRenderer();
    void bind(const CdCreateContext& context);
    bool poll();
    bool pending() const;
    cdsdk::ImageSlotStats stats() const;
    void pause(bool value);
    cybercanvas::SceneViewport viewport(CdRect safe, cybercanvas::Size world);
    void draw(cybercanvas::Canvas& canvas, const Model& model, const Appearance& appearance);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}  // namespace beatmachine
