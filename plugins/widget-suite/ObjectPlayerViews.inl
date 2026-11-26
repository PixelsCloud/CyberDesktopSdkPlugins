void objectPlayer(Spec spec, const cdsdk::Settings& settings, const Media& media, int pressed, double w, double h) {
    using namespace mechanicalart;
    const auto layout = arrangePlayer(spec, float(w), float(h));
    const bool background =
        settings.at("show_background").integer != 0 && drawPlayerArtwork(canvas, artwork, spec, w, h);
    recordMaterial(media, layout.cover);
    if (layout.hasTonearm) {
        const auto armStage = playerTonearmStage(layout);
        armStage.draw(canvas, [&] {
            tonearm(media, armStage);
        });
    }
    const auto box = [](CdRect r) {
        return cybercanvas::Rect{r.x, r.y, r.width, r.height};
    };
    const auto title = playerTitleInk(
        canvas, media.title.empty() ? (settings.at("language").text == "en" ? L"No music" : L"暂无播放") : media.title,
        layout);
    ink(kIvory);
    canvas.clipped(layout.title, [&] {
        target->DrawTextLayout(D2D1::Point2F(float(title.origin.x), float(title.origin.y)), title.layout.Get(),
                               brush.Get());
    });
    constexpr uint32_t flags[]{CD_MEDIA_CAN_PREVIOUS, CD_MEDIA_CAN_TOGGLE, CD_MEDIA_CAN_NEXT};
    for (unsigned i = 0; i < 3; ++i) {
        const auto r = box(layout.buttons[i]);
        // BUSY is a transient transport lock, not a capability change. Rendering it
        // as disabled made every button flash whenever any command was submitted.
        const bool enabled = !media.source.empty() && (media.controls & flags[i]);
        const auto visual = controls.visual(i + 1);
        const double radius = r.height * .16;
        if (!background) {
            canvas.gradientBox(r, radius, 0xdfded7ff, 0x8d8a83ff);
        }
        if (visual.pressed || pressed == int(i + 1) || !enabled) {
            canvas.box(r.x, r.y, r.width, r.height, radius, enabled ? 0x13202b65 : 0x13202b40);
        } else if (visual.hovered) {
            canvas.box(r.x, r.y, r.width, r.height, radius, 0xffd88938);
        }
        const double iconSize = r.height * .57;
        controls.icons.paint(canvas,
                             {r.x + (r.width - iconSize) * .5, r.y + (r.height - iconSize) * .5, iconSize, iconSize},
                             i == 0                             ? "skip-back"
                             : i == 2                           ? "skip-forward"
                             : media.status == CD_MEDIA_PLAYING ? "pause"
                                                                : "play",
                             enabled ? 0x172024ff : 0x737c78ff);
    }
    if (settings.at("show_progress").integer) {
        const auto r = layout.timeline;
        const double fraction = media.duration > 0 ? mediaPosition(media, GetTickCount64()) / media.duration : 0;
        const double x = r.x + r.width * fraction;
        const double y = r.y + r.height * .5;
        if (!background) {
            canvas.box(r.x, r.y, r.width, r.height, r.height * .5, 0x141617e0);
        }
        const double diameter = r.height * 3;
        if (const auto knob = artwork.material(canvas, "seek", diameter)) {
            canvas.image(*knob, {x - diameter * .5, y - diameter * .5, diameter, diameter});
        } else {
            canvas.oval(x, y, diameter * .44, diameter * .44, kBrass);
        }
    }
}
