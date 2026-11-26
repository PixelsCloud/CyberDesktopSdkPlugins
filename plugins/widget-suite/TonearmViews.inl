// Keep the live cover inside the label, with the center spindle visible through it.
void materialCircle(cybercanvas::Path& path, double x, double y, double radius) {
    path.moveTo({x + radius, y})
        .arcTo({x - radius, y}, {radius, radius})
        .arcTo({x + radius, y}, {radius, radius})
        .close();
}

void recordMaterial(const Media& media, const CdRect& area) {
    const double radius = std::max(1., std::min(area.width, area.height) * .5);
    // One physical pixel of overlap closes the antialiased seam around the chrome rim.
    const double materialRadius = radius + 1 / canvas.devicePixelRatio();
    const auto vinyl = artwork.material(canvas, "vinyl", materialRadius * 2);
    canvas.saved([&] {
        canvas.translate(area.x + area.width * .5, area.y + area.height * .5);
        canvas.rotate(media.recordDegrees);
        if (vinyl) {
            canvas.image(*vinyl, {-materialRadius, -materialRadius, materialRadius * 2, materialRadius * 2});
        } else {
            canvas.oval(0, 0, materialRadius, materialRadius, 0x171819ff);
        }
        if (media.cover.bitmap) {
            auto cover = canvas.path();
            materialCircle(cover, 0, 0, radius * .5);
            materialCircle(cover, 0, 0, radius * .07);
            canvas.masked(cover, [&] {
                const auto edge = float(radius * .5);
                photoImage(media.cover, D2D1::RectF(-edge, -edge, edge, edge), true, 1);
            });
        }
    });
}

void tonearm(const Media& media, const mechanicalart::Stage& stage) {
    constexpr CdRect sprite{0, 0, 186, 315};
    const auto image = artwork.material(canvas, "arm", sprite.height * stage.scale);
    if (!image) {
        return;
    }
    const auto pose = tonearmPose(media.tonearmProgress);
    canvas.saved([&] {
        canvas.rotate(pose.rotation, pose.pivot);
        canvas.image(*image, sprite, {.fit = cybercanvas::ImageFit::Stretch, .clip = false});
    });
}
