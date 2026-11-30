#pragma once

#include "plugins/air-quality-suite/AirQuality.h"
#include "plugins/mecha-desk/Skin.h"

namespace aeris_air {
using namespace airplugin;

class Renderer final : public airplugin::AirRenderer {
public:
    explicit Renderer(std::filesystem::path assets);
    ~Renderer() override;
    void bind(const CdCreateContext&) override;
    void pause(bool paused) override;
    bool render(Spec, const cdsdk::Settings&, const Snapshot&, bool loading, const CdFrame&, CdRect) override;
    // Blocking readiness is reserved for offline design exports and tests.
    // Production instances use render() and receive local image-completion redraws.
    bool renderReference(Spec, const cdsdk::Settings&, const Snapshot&, bool loading, const CdFrame&, CdRect);
    bool savePng(const std::filesystem::path&, const CdFrame&);

private:
    std::unique_ptr<aerisskin::Skin> skin_;
};

CdResult create(Spec, const CdCreateContext*, CdInstanceApi*, uint32_t);

}  // namespace aeris_air
