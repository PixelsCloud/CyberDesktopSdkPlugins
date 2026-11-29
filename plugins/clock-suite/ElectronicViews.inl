// Included inside Renderer::Impl. Digits are code-native shapes, with cached
// seven-segment paths and layered, bounded emission on the software surface.

void panel(Rect r, CdColor color, double radius = 2) {
    brush->SetColor(paint(color));
    target->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(float(r.x), float(r.y), float(r.x + r.width), float(r.y + r.height)),
                          float(radius), float(radius)),
        brush.Get());
}

void led(Rect r, CdColor color, const Options& options, double radius = 0) {
    const double glow = std::clamp(options.glowPercent / 100., 0., 1.);
    for (int layer = 6; layer >= 1 && glow > 0; --layer) {
        const double spread = layer * std::min(1.0, std::min(r.width, r.height) * .16) * glow;
        auto halo = options.accent;
        halo.a = uint8_t(255 * glow * .045 * (7 - layer));
        panel({r.x - spread, r.y - spread, r.width + 2 * spread, r.height + 2 * spread}, halo, radius + spread);
    }
    panel(r, color, radius);
}

double lcdText(const std::wstring& value, Rect box, const Options& options, bool alignStart = false) {
    if (!lcd) {
        lcd = std::make_unique<LcdClock>();
    }
    return lcd->text(canvas, value, box, options, alignStart);
}

void pixelText(const std::wstring& value, Rect box, const Options& options, bool round = false) {
    constexpr unsigned digits[10][7]{{7, 5, 5, 5, 5, 5, 7}, {2, 6, 2, 2, 2, 2, 7}, {7, 1, 1, 7, 4, 4, 7},
                                     {7, 1, 1, 7, 1, 1, 7}, {5, 5, 5, 7, 1, 1, 1}, {7, 4, 4, 7, 1, 1, 7},
                                     {7, 4, 4, 7, 5, 5, 7}, {7, 1, 1, 2, 2, 2, 2}, {7, 5, 5, 7, 5, 5, 7},
                                     {7, 5, 5, 7, 1, 1, 7}};
    int columns = -1;
    for (auto c : value)
        columns += c == L':' ? 2 : 4;
    const auto grid = arrangePixelGrid(columns, box, options.sizePercent);
    const double side = grid.side, pitchX = grid.pitchX, pitchY = grid.pitchY;
    const double radius = round ? side * .5 : .15;
    const auto track = options.appearance.track;
    const auto inactive = options.modern ? CdColor{uint8_t(track >> 24), uint8_t(track >> 16), uint8_t(track >> 8),
                                                   options.appearance.background ? uint8_t(255) : uint8_t(24)}
                                         : CdColor{48, 39, 50, 255};
    for (int row = 0; row < grid.rows; ++row)
        for (int col = 0; col < grid.columns; ++col)
            panel({box.x + col * pitchX, box.y + row * pitchY, side, side}, inactive, radius);
    double x = box.x + grid.glyphColumn * pitchX;
    const double y = box.y + grid.glyphRow * pitchY;
    for (auto c : value) {
        const bool colon = c == L':';
        const int width = colon ? 1 : 3;
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < width; ++col) {
                const bool lit = colon ? (row == 2 || row == 4)
                                       : (digits[std::clamp(int(c - L'0'), 0, 9)][row] & (1u << (2 - col))) != 0;
                if (lit)
                    led({x + col * pitchX, y + row * pitchY, side, side}, options.primary, options, radius);
            }
        x += (colon ? 2 : 4) * pitchX;
    }
}

void electronic(Spec spec, const Options& options, Time time, double w, double h, bool embedded = false,
                Rect timeArea = {}) {
    const bool pixel = isPixel(spec.display), round = spec.display == Display::PixelRound,
               footer = options.date || options.weekday || (options.seconds && spec.columns == 2 && !embedded);
    const double radius = options.modern ? std::clamp(options.appearance.radius, 0., std::min(w, h) * .25)
                                         : std::clamp(options.cornerRadius, 0., std::min(w - 4, h - 5) * .5);
    const double pad = options.modern ? std::max(6., std::ceil(radius * .2928932188134524))
                                      : std::clamp(std::min(w, h) * .055, 3., 7.),
                 bottom = footer ? std::clamp(h * .18, 12., 22.) : 0;
    // Match the spectrum plate: face edges (1,1,w-3,h-4), with room
    // below/right for the relief instead of an extra outer margin.
    if (!options.modern) {
        panel({3, 5, w - 4, h - 6}, CdColor{0, 0, 0, 21}, radius);
        panel({1, 3, w - 2, h - 4}, CdColor{0, 0, 0, 12}, radius);
    }
    ComPtr<ID2D1RoundedRectangleGeometry> mask;
    const auto face =
        options.modern ? D2D1::RectF(0, 0, float(w), float(h)) : D2D1::RectF(1, 1, float(w - 3), float(h - 4));
    require(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(face, float(radius), float(radius)),
                                                    mask.GetAddressOf()));
    canvas.masked(mask.Get(), [&] {
        if (!options.modern)
            panel({1, 1, w - 4, h - 5}, pixel ? options.cardColor : CdColor{240, 240, 224, 255}, radius);
        const double innerRadius = std::max(0., radius - pad + 1);
        if (!pixel && !options.modern) {
            panel({pad, pad, w - pad * 2, h - pad * 2}, options.cardColor, innerRadius);
        }
        if (!pixel && options.glowPercent > 0) {
            const double g = options.glowPercent / 100.;
            for (int i = 5; i >= 1; --i) {
                brush->SetColor(paint(options.accent, g * .035 * (6 - i)));
                target->DrawRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(float(pad + i * .45), float(pad + i * .45), float(w - pad - i * .45),
                                                  float(h - pad - i * .45)),
                                      float(innerRadius), float(innerRadius)),
                    brush.Get(), float(i * .7));
            }
        }
        auto value = timeText(time, options);
        if (options.seconds && (spec.columns == 4 || embedded)) {
            value += L":" + two(time.second);
        }
        const double contentPad = pixel ? 4 : pad + 2;
        const Rect main =
            pixel && options.modern
                ? Rect{pad, pad, w - pad * 2, std::max(1., h - pad * 2 - bottom - (footer ? pad : 0))}
            : pixel ? Rect{1 + contentPad, 1 + contentPad, w - 4 - contentPad * 2,
                           std::max(1., h - 5 - contentPad * 2 - bottom)}
                    : Rect{contentPad, contentPad, w - contentPad * 2, std::max(1., h - contentPad * 2 - bottom)};
        double captionLeft = pad + 2;
        if (pixel) {
            if (options.modern) {
                if (!dots) {
                    dots = std::make_unique<DotClock>();
                }
                dots->draw(canvas, value, {main.x, main.y, main.width, main.height}, options, round, spec.columns == 4);
            } else {
                pixelText(value, main, options, round);
            }
        } else {
            const bool alignStart = timeArea.width > 0;
            captionLeft = lcdText(value, alignStart ? timeArea : main, options, alignStart);
        }
        if (footer) {
            const double y = h - pad - bottom;
            const auto color = pixel ? options.primary : options.secondary;
            const auto family = std::wstring(fonts->family());
            std::wstring caption;
            if (options.date) {
                caption = std::to_wstring(time.month) + L"/" + std::to_wstring(time.day);
            }
            if (options.weekday) {
                if (!caption.empty()) {
                    caption += L"  ";
                }
                caption += weekdayText(time.weekday, options.language == "en");
            }
            const double right = options.seconds && spec.columns == 2 ? std::min(37., w * .23) : 0;
            label(caption, {captionLeft, y, std::max(0., w - pad - right - 2 - captionLeft), bottom}, color,
                  bottom * .77, family, DWRITE_FONT_WEIGHT_NORMAL, false);
            if (right) {
                if (pixel) {
                    if (options.modern && dots) {
                        dots->draw(canvas, two(time.second), {w - pad - right, y, right, bottom}, options, round, false,
                                   true);
                    } else {
                        pixelText(
                            two(time.second),
                            {w - pad - right, options.modern ? y : y - 1, right, options.modern ? bottom : bottom + 2},
                            options, round);
                    }
                } else {
                    lcdText(two(time.second), {w - pad - right, y, right, bottom}, options);
                }
            }
        }
    });
}
