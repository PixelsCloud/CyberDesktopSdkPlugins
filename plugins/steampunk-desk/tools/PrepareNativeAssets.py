"""Bake bounded 2x Steamworks layers for the standard 88x110 logical grid.

High resolution masters stay outside the distributable tree. This tool resamples
existing art; live digits, springs, marbles and interaction remain native code.
"""

import argparse
import hashlib
import json
from pathlib import Path

from PIL import Image, PngImagePlugin


SUITE = Path(__file__).resolve().parents[1]
PIXEL_RATIO = 2


def pixel_size(size):
    return tuple(side * PIXEL_RATIO for side in size)


def patch(target, source, original, rect, destination, world):
    x, y, width, height = rect
    dx, dy, dw, dh = destination
    left, top = round(dx * target.width / world[0]), round(dy * target.height / world[1])
    right = round((dx + dw) * target.width / world[0])
    bottom = round((dy + dh) * target.height / world[1])
    if right <= left or bottom <= top:
        return
    crop = (x * source.width / original[0], y * source.height / original[1],
            (x + width) * source.width / original[0], (y + height) * source.height / original[1])
    tile = source.convert("RGBa").transform(
        (right - left, bottom - top), Image.Transform.EXTENT, crop, Image.Resampling.BICUBIC
    ).convert("RGBA")
    target.alpha_composite(tile, (left, top))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--masters", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    records = []

    def master(folder, file="body.png"):
        saved = args.masters / folder / file
        if not saved.exists():
            raise FileNotFoundError(f"Original artwork master required: {saved}")
        return Image.open(saved).convert("RGBA")

    def save(folder, file, image, world, provenance=None):
        destination = SUITE / "assets" / folder / file
        destination.parent.mkdir(parents=True, exist_ok=True)
        metadata = PngImagePlugin.PngInfo()
        metadata.add_text("CyberDesktopSourceCanvas", f"{world[0]} {world[1]}")
        image.save(destination, pnginfo=metadata, optimize=True)
        records.append({"asset": f"{folder}/{file}", "pixels": list(image.size),
                        "rgbaBytes": image.width * image.height * 4, "fileBytes": destination.stat().st_size})
        if provenance is not None:
            provenance = dict(provenance)
            provenance["originalSourceSha256"] = provenance.get("originalSourceSha256", provenance.get("sha256"))
            provenance["sha256"] = hashlib.sha256(destination.read_bytes()).hexdigest()
            provenance["runtimePixelSize"] = list(image.size)
            provenance["runtimeSourceCanvas"] = list(world)
            provenance["pixelBudget"] = "2x artwork; decode at visible size times DPI; six logical pixels on every edge"
            provenance["maximumPixelRatio"] = PIXEL_RATIO
            (destination.parent / "provenance.json").write_text(
                json.dumps(provenance, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    for folder, visible in (("clock-round", (30, 118, 2111, 479)),
                            ("clock-square", (13, 136, 2146, 421))):
        image = master(folder)
        provenance = json.loads((args.masters / folder / "provenance.json").read_text(encoding="utf-8"))
        output = Image.new("RGBA", pixel_size((336, 72)))
        scale = 2150 / visible[2]
        natural = visible[3] * scale
        source_y = (0, natural * .45, natural * .55, natural)
        target_y = (0, source_y[1], source_y[2] + 460 - natural, 460)
        for i in range(3):
            rect = (visible[0], visible[1] + source_y[i] / scale,
                    visible[2], (source_y[i + 1] - source_y[i]) / scale)
            patch(output, image, (2172, 724), rect,
                  (0, target_y[i], 2150, target_y[i + 1] - target_y[i]), (2150, 460))
        save(folder, "body.png", output, (2150, 460), provenance)

    atlas = master("spring-parts")
    provenance = json.loads((args.masters / "spring-parts/provenance.json").read_text(encoding="utf-8"))
    for compact, size, height in ((True, (330, 98), 120), (False, (290, 190), 264)):
        folder = "spring-4x1" if compact else "spring-4x2"
        output = Image.new("RGBA", pixel_size(size))
        sx, sy = (48, 225, 1310, 1490), (25, 157, 457, 540)
        dx = (0, 19, 385, 404) if compact else (0, 34, 370, 404)
        dy = (0, 14 if compact else 34, height - (9 if compact else 18), height)
        for y in range(3):
            for x in range(3):
                rect = ((225, 25, 360, 132) if compact and y == 0 and x == 1 else
                        (sx[x], sy[y], sx[x + 1] - sx[x], sy[y + 1] - sy[y]))
                patch(output, atlas, (1536, 1024), rect,
                      (dx[x], dy[y], dx[x + 1] - dx[x], dy[y + 1] - dy[y]), (404, height))
        if compact:
            patch(output, atlas, (1536, 1024), (618, 50, 310, 70), (177.2, 1.4, 49.6, 11.2), (404, height))
        save(folder, "body.png", output, (404, height), provenance)
        rect = (190, 592, 193, 385) if compact else (1178, 554, 164, 428)
        plate = Image.new("RGBA", pixel_size((30, 59) if compact else (32, 84)))
        patch(plate, atlas, (1536, 1024), rect, (0, 0, rect[2], rect[3]), rect[2:])
        save(folder, "plate.png", plate, rect[2:])

    for folder, source, visible, width, size in (
        ("marble-clock-4x2", (1774, 887), (14, 195, 1747, 525), 752, (330, 183)),
        ("marble-clock-6x2", (2172, 724), (17, 90, 2138, 510), 1112, (506, 190)),
    ):
        image = master(folder)
        provenance = json.loads((args.masters / folder / "provenance.json").read_text(encoding="utf-8"))
        output = Image.new("RGBA", pixel_size(size))
        scale = width / visible[2]
        natural = visible[3] * scale
        source_y = (0, natural * .22, natural * .27, natural)
        target_y = (0, source_y[1], source_y[2] + 416 - natural, 416)
        for i in range(3):
            rect = (visible[0], visible[1] + source_y[i] / scale,
                    visible[2], (source_y[i + 1] - source_y[i]) / scale)
            patch(output, image, source, rect,
                  (0, target_y[i], width, target_y[i + 1] - target_y[i]), (width, 416))
        save(folder, "body.png", output, (width, 416), provenance)
        save(folder, "clock-window.png", master(folder, "clock-window.png").resize(pixel_size((162, 54)), Image.Resampling.LANCZOS),
             (2172, 724))
        save(folder, "precision-gear.png", master(folder, "precision-gear.png").resize(pixel_size((32, 32)), Image.Resampling.LANCZOS),
             (1254, 1254))
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(records, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
