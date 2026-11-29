"""Production registration for the revised tall displays and overhead ponds."""


def apply_review(order, result, rect):
    regions = result["regions"]
    if order == 13:
        # Extend the flat glass between the weekday strip and the footer.
        result["fitHousing"] = True
        result["housingCuts"] = [rect([.49, 0, 0, 0])[0]]
        result["verticalCut"] = rect([0, .55, 0, 0])[1]
        result["lunarAnnotations"] = True
        result["colors"] = {"lunarInk": 0xA9C8CDFF}
        regions["weekdays"] = rect([.10, .207, .76, .05])
        regions["grid"] = rect([.10, .27, .76, .525])
    if order == 39:
        # Ellipses follow the metal playing surfaces inside the illuminated bezels.
        result["physics"]["chambers"] = [rect([.080, .313, .298, .455]), rect([.601, .402, .211, .358])]
    if order == 53:
        result.pop("horizontal", None)
        result["fitHousing"] = True
        result["screens"] = []
        result["roundScreens"] = []
        regions["plot"] = rect([.085, .226, .278, .552])
        regions["readout0"] = rect([.448, .365, .486, .312])
        result["styles"]["readout0"].update(size=23, minimumSize=10)
        for key, left in (("footer0", .70), ("footer1", .54), ("footerSingle", .62)):
            regions[key] = rect([left, .672, .143, .095])
            result["styles"][key] = dict(size=8, color=0xA4CDD0FF, overflow="fit")
    if order == 54:
        regions["plot"] = rect([.080, .148, .235, .720])
        regions["footer0"] = rect([.838, .525, .108, .247])
        regions["footer1"] = rect([.838, .365, .108, .155])
        regions["footerSingle"] = rect([.838, .390, .108, .340])
        date_style = dict(size=17, color=0xF3F8FAFF, minimumSize=10, overflow="fit")
        result["styles"].update(footer0=date_style, footerSingle=date_style,
                                footer1=dict(size=10.5, color=0xA4CDD0FF, minimumSize=8, overflow="fit"))
    if order == 3:
        # Keep the two digits and their housing together even on wide grids.
        result.pop("horizontal", None)
        result["fitHousing"] = True
    if order in (60, 61):
        result.pop("horizontal", None)
        result["screens"] = []
        result["roundScreens"] = []
        result["styles"].clear()
        regions.clear()
        if order == 60:
            windows = [(x, .225, .224, .596) for x in (.135, .390, .645)]
            left, _, width, _ = result["layers"][0]["destination"]
            result["horizontal"] = dict(left=left, right=left + width,
                                        cuts=[rect([x + w / 2, 0, 0, 0])[0] for x, _, w, _ in windows],
                                        inset=7, preserveEndcaps=True)
        else:
            result["fitHousing"] = True
            windows = [(.073, .168, .400, .326), (.508, .168, .419, .326), (.073, .541, .400, .337)]
            regions["footer0"] = rect([.564, .650, .337, .074])
            result["styles"]["footer0"] = dict(size=13, color=0xB3CFD2FF, overflow="fit")
        for i, window in enumerate(windows):
            regions[f"readout{i}"] = rect(window)
    if order == 59:
        # The lower glass is centred above the chamfered bottom edge.
        regions["footer0"] = rect([.238, .850, .49, .094])
        result["screens"][3] = rect([.272, .862, .412, .077])
    if order in (17, 18, 19, 21, 22, 23):
        result["textOnlyMetrics"] = True
    if order in (21, 23):
        # Use the intersection of the two glass panes as a shared label/value row.
        a, b = (regions[key] for key in (("gauge0", "gauge1") if order == 21 else ("gauge2", "gauge3")))
        top, bottom = max(a[1], b[1]), min(a[1] + a[3], b[1] + b[3])
        a[1], a[3] = top, bottom - top
        b[1], b[3] = top, bottom - top
    if order == 19:
        result["pollutantHeadingInset"] = 4
        for key in ("gauge1", "gauge2", "gauge3"):
            regions[key][1] += 5
        for screen in result["screens"][1:]:
            screen[3] += 3.0
        result["screens"][3][0] -= 1.5
        result["screens"][3][2] += 1.5
    if order == 21:
        result["screens"][1][3] += 2.0
        result.pop("horizontal", None)
        result["fitHousing"] = True
        result["housingCuts"] = [rect([.36, 0, 0, 0])[0], rect([.82, 0, 0, 0])[0]]
        result["verticalCut"] = rect([0, .52, 0, 0])[1]
        result["maxVerticalExtension"] = 20
        for i in range(2):
            x, y, w, _ = regions[f"gauge{i}"]
            regions[f"heading{i}"] = [x, y + 1, w, 10]
    if order == 23:
        result["screens"][1][3] += 4.5
        for i in (2, 3):
            x, y, width, _ = regions[f"gauge{i}"]
            regions[f"heading{i}"] = [x, y - 4, width, 9]
    if order == 57:
        # The whole glass is one clock face; no separate date window on this housing.
        regions["readout0"] = list(result["screens"][0])
        regions.pop("footer0", None)
        result["styles"].pop("footer0", None)
        result["defaults"]["seconds"] = 1
    if order == 8:
        # Replace both printed elements of the dive rating, including its metre unit.
        result["screens"] = [rect([.766, .403, .175, .126])]
        regions["secondsValue"] = rect([.77, .407, .166, .081])
        regions["secondsUnit"] = rect([.77, .489, .166, .036])
    if order == 27:
        result["fitHousing"] = True
        result["housingCuts"] = [rect([.36, 0, 0, 0])[0]]
        result["verticalCut"] = rect([0, .27, 0, 0])[1]
    if order == 62:
        result["fitHousing"] = True
        result["colors"] = dict(automaticCard=0x142128FF, automaticCardInk=0xC9F6F7FF)
        result["defaults"]["text_color"] = 0xC9F6F7FF
        result["screens"] = []
        regions.clear()
        regions["secondsDial"] = rect([.215, .755, .106, .169])
        regions["footer0"] = rect([.455, .779, .297, .092])
        result["styles"] = {"footer0": dict(size=15, color=0xD8E9EFFF, role="display")}
        for i, x in enumerate((.050, .359, .668)):
            regions[f"readout{i}"] = rect([x, .183, .282, .470])
    if order in (60, 61, 62):
        result["mechanicalCards"] = True
        result["defaults"]["card_color"] = 0x142128FF
        result["defaults"]["text_color"] = 0xC9F6F7FF
        result.setdefault("colors", {}).update(automaticCard=0x142128FF, automaticCardInk=0xC9F6F7FF)
    if order == 44:
        regions.update(glass=rect([.24, .013, .52, .876]), title=rect([.329, .845, .342, .104]),
                       reset=rect([.189, .86, .077, .067]), toggle=rect([.734, .86, .076, .067]))
        regions.pop("progress", None)
        result["screens"] = []
        result["styles"] = {"title": dict(size=13, color=0xF0FBFFFF, role="display")}
        result["buttonStyle"] = "keycap"
        result["defaults"]["sand_color"] = 0xFFBA4FFF
        sx, sy, sw, sh = result["layers"][0]["source"]
        x0, y0, x1, y1 = round(.278 * sw), round(.132 * sh), round(.722 * sw), round(.764 * sh)
        vessel = rect([x0 / sw, y0 / sh, (x1-x0) / sw, (y1-y0) / sh])
        regions["vessel"] = vessel
        result["exclusions"] = [vessel]
        result["parts"]["vessel"] = dict(file="body.png", source=[sx + x0, sy + y0, x1-x0, y1-y0])
    if order == 45:
        regions.pop("progress", None)
        result["buttonStyle"] = "keycap"
        sx, sy, sw, sh = result["layers"][0]["source"]
        # Sample bare metal from the left key to replace the two printed symbols.
        sample = [sx + round(78 * sw / 324), sy + round(336 * sh / 397),
                  round(17 * sw / 324), round(15 * sh / 397)]
        for key, cx in (("toggle", 108), ("reset", 235)):
            regions[key] = rect([(cx - 31) / 324, 325 / 397, 62 / 324, 40 / 397])
            result["layers"].append(dict(name=key + "Face", file="body.png", source=sample,
                                         destination=rect([(cx - 18) / 324, 329 / 397, 36 / 324, 32 / 397])))
    if order == 64:
        result["inlineDate"] = True
    if order == 65:
        # Split the existing glass at its centre so the date and clock each
        # receive the same share of the display's horizontal expansion.
        regions["monthDay"] = rect([0.19, 0.28, 0.24, 0.43])
        regions["world"] = rect([0.445, 0.28, 0.435, 0.43])
        result["horizontal"]["cuts"] = [rect([x, 0, 0, 0])[0] for x in (0.31, 0.65)]
    if order == 50:
        # Keep the centre rail, splice the rotor and capacitor into its ends.
        body = result["layers"][0]
        sx, sy, sw, sh = body["source"]
        body["source"] = [sx + round(.06 * sw), sy, round(.88 * sw), sh]
        body["destination"] = [72, 21.5, 533, 57]
        result["layers"] += [
            dict(name="rotor", file="rotor.png", source=[0, 0, 218, 195], destination=[7, 17.8, 72, 64.4]),
            dict(name="capacitor", file="capacitor.png", source=[0, 0, 78, 138], destination=[596.6, 17.8, 36.4, 64.4]),
        ]
        regions["plot"] = [79, 35, 517.5, 30]
        result["screens"] = [[78, 32, 519.5, 36]]
    if order in (15, 16):
        # Production glass is now blank; old sample-value masks would leave
        # conspicuous rectangular patches on the authored display surface.
        result["screens"] = []
    if order == 15:
        regions["city"] = rect([0.29, 0.14, 0.22, 0.18])
    if order == 10:
        result["colors"] = {"selection": 0x00E7EFFF, "selectionInk": 0x081215FF}
        regions.update(
            title=rect([0.23, 0.12, 0.38, 0.12]),
            previous=rect([0.14, 0.135, 0.045, 0.09]),
            next=rect([0.65, 0.135, 0.045, 0.09]),
            grid=rect([0.14, 0.26, 0.55, 0.62]),
        )
        result["screens"] = []
        result["styles"]["title"].update(size=17, minimumSize=14)
    if order == 18:
        for i, area in enumerate(
            [[0.13, 0.19, 0.22, 0.65], [0.415, 0.19, 0.15, 0.65], [0.615, 0.19, 0.15, 0.65], [0.815, 0.19, 0.15, 0.65]]
        ):
            regions[f"gauge{i}"] = rect(area)
        result["screens"] = []
        # Extend each empty glass pane equally. Metal endcaps keep their shape,
        # while both outer edges retain the Pixels inset on wider brick grids.
        left, _, width, _ = result["layers"][0]["destination"]
        result["horizontal"] = dict(
            left=left,
            right=left + width,
            cuts=[rect([x, 0, 0, 0])[0] for x in [0.24, 0.49, 0.69, 0.89]],
            inset=7,
            preserveEndcaps=True,
        )
    if order == 27:
        result["buttonStyle"] = "transport"
        for key, left, right in [("previous", 449, 512), ("toggle", 513, 575), ("next", 576, 642)]:
            regions[key] = rect([left / 676, 203 / 269, (right - left) / 676, 50 / 269])
    if order in (28, 30):
        if order == 28:
            cover = [.045, .181, .194, .592]
            title = [.293, .223, .633, .246]
            progress = [.295, .487, .630, .035]
            keys = [[.281, .584, .220, .294], [.510, .584, .212, .294], [.730, .584, .211, .294]]
            cover_bevel = .13
        else:
            cover = [.053, .177, .345, .670]
            title = [.464, .281, .455, .204]
            progress = [.469, .556, .448, .044]
            keys = [[.449, .636, .159, .231], [.616, .636, .158, .231], [.783, .636, .159, .231]]
            cover_bevel = .09
        if order == 28:
            # Grow the straight sections of all three keys and the display above them together.
            result["horizontal"]["cuts"] = [rect([x, 0, 0, 0])[0] for x in (.39, .61, .83)]
        else:
            result.pop("horizontal", None)
            result["fitHousing"] = True
        result["screens"] = []
        result["buttonStyle"] = "keycap"
        regions.clear()
        regions.update(cover=rect(cover), title=rect(title), progress=rect(progress))
        x, y, w, h = regions["cover"]
        bevel = min(w, h) * cover_bevel
        result["apertures"] = {"cover": [
            [x + bevel, y], [x + w - bevel, y], [x + w, y + bevel], [x + w, y + h - bevel],
            [x + w - bevel, y + h], [x + bevel, y + h], [x, y + h - bevel], [x, y + bevel],
        ]}
        for key, area in zip(("previous", "toggle", "next"), keys):
            regions[key] = rect(area)
        x, y, w, h = regions["title"]
        regions["titleWithArtist"] = [x, y, w, h * .56]
        regions["artist"] = [x, y + h * .60, w, h * .40]
        title_style = dict(size=15 if order == 28 else 17, color=0xEFF5F6FF, minimumSize=11, overflow="ellipsis")
        result["styles"] = dict(title=title_style, titleWithArtist=title_style,
                                artist=dict(size=10 if order == 28 else 12, color=0xA7CCCEFF,
                                            minimumSize=8, overflow="ellipsis"))
    if order == 67:
        regions["title"] = rect([0.46, 0.25, 0.36, 0.47])
        result["screens"].append(regions["title"])
        result["styles"]["title"].update(size=15, minimumSize=12)
    if order in (68, 70, 71):
        water, info = {
            68: ([0.115, 0.17, 0.64, 0.66], [0.82, 0.40, 0.15, 0.25]),
            70: ([0.12, 0.12, 0.76, 0.72], [0.35, 0.89, 0.30, 0.065]),
            71: ([0.11, 0.16, 0.81, 0.69], [0.82, 0.135, 0.15, 0.12]),
        }[order]
        regions.update(water=rect(water), info=rect(info), care=rect(info))
        x, y, w, h = regions["water"]
        cut = min(w, h) * 0.19
        result["waterMask"] = dict(
            outline=[
                [x + cut, y],
                [x + w - cut, y],
                [x + w, y + cut],
                [x + w, y + h - cut],
                [x + w - cut, y + h],
                [x + cut, y + h],
                [x, y + h - cut],
                [x, y + cut],
            ],
            holes=[],
        )
        result["screens"] = []
        if order == 68:
            result["detailedFish"] = True
            result["defaults"]["color"] = 0xFFB83EFF
            regions.pop("info", None)
            regions.pop("care", None)
            regions["water"] = rect([.099, .192, .810, .622])
            corners = [(.234, .192), (.837, .192), (.909, .307), (.909, .642),
                       (.871, .716), (.818, .716), (.756, .814), (.185, .814),
                       (.099, .669), (.099, .374), (.15, .289), (.17, .289)]
            result["waterMask"] = dict(outline=[rect([x, y, 0, 0])[:2] for x, y in corners], holes=[])
    if order in (5, 6, 39, 40):
        result["defaults"]["gain"] = 3.5
        if order == 6:
            # The small round display is a live spectrum, not a painted oscilloscope.
            regions["signal"] = rect([0.49, 0.35, 0.12, 0.30])
            result["screens"].append(regions["signal"])
        if order == 5:
            regions["signal"] = rect([0.53, 0.38, 0.36, 0.12])
            result["screens"].append(regions["signal"])
        if order in (39, 40):
            for key in ("previous", "toggle", "next"):
                regions.pop(key, None)
            if order == 39:
                # The revised artwork already replaces the keys with one structural rail.
                regions["meters"] = rect([0.875, 0.72, 0.09, 0.12])
                result["screens"].append(regions["meters"])
            else:
                result["screens"].append(rect([0.63, 0.42, 0.10, 0.23]))
