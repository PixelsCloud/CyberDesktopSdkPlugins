#pragma once

#include "plugins/mechanical-instruments/Artwork.h"
#include "plugins/widget-suite/Widget.h"

namespace widgetplugin {

PlayerLayout arrangeMechanicalPlayer(Spec spec, double width, double height);

bool drawPlayerArtwork(cybercanvas::Canvas& canvas, mechanicalart::Artwork& artwork, Spec spec, double width,
                       double height);

mechanicalart::Stage playerTonearmStage(const PlayerLayout& layout);

cybercanvas::Canvas::InkText playerTitleInk(cybercanvas::Canvas& canvas, const std::wstring& title,
                                            const PlayerLayout& layout);

}  // namespace widgetplugin
