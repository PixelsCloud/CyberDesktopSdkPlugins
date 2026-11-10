"""Export Pixel Desk layers from bounded production-host decode traces.

Requires Pillow. Originals are retained. Each output uses the shared 32-color
palette, binary alpha, nearest sampling and uniformly sized physical pixel blocks.
"""

import argparse
from collections import defaultdict
import json
import math
from pathlib import Path

from PIL import Image, PngImagePlugin


SDK = Path(__file__).resolve().parents[3]
SUITE = SDK / "plugins/pixel-desk"


def load(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def runtime_files(item):
    files = {"body.png": SUITE / "assets" / item["art"] / "body.png"}
    files.update({name: SUITE / "assets" / source for name, source in item.get("runtimeAssets", {}).items()
                  if name.endswith(".png")})
    if item["folder"] == "weather-4x2":
        files["city.png"] = SUITE / "assets/weather-scene/city.png"
    return files


def render(source, size, unit, palette):
    width, height = size
    columns, rows = max(1, width // unit), max(1, height // unit)
    # Fit without distorting the retained silhouette; transparent padding absorbs
    # the final partial block rather than stretching alternate columns/rows.
    scale = min(columns / source.width, rows / source.height)
    small = source.resize((max(1, round(source.width * scale)), max(1, round(source.height * scale))),
                          Image.Resampling.NEAREST)
    colors = small.convert("RGB").quantize(palette=palette, dither=Image.Dither.NONE).convert("RGBA")
    colors.putalpha(small.getchannel("A").point(lambda alpha: 255 if alpha >= 128 else 0))
    colors.paste((0, 0, 0, 0), (0, 0, colors.width, colors.height),
                 small.getchannel("A").point(lambda alpha: 255 if alpha < 128 else 0))
    blocks = colors.resize((colors.width * unit, colors.height * unit), Image.Resampling.NEAREST)
    result = Image.new("RGBA", size)
    result.paste(blocks, ((width - blocks.width) // 2, (height - blocks.height) // 2))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--traces", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--requests", type=Path, required=True)
    args = parser.parse_args()
    catalog = load(SUITE / "catalog.json")
    items = {item["id"]: item for item in catalog}
    requests = defaultdict(dict)
    for trace_file in sorted(args.traces.rglob("grid-images-trace.json")):
        seen = set()
        for profile in load(trace_file)["profiles"]:
            trace = profile["trace"]
            if trace["detailTruncated"] or trace["skippedAtCapacity"]:
                raise ValueError(f"Incomplete image trace: {trace_file}")
            sources = {source["id"]: source for source in trace["sources"]}
            for resource in trace["liveResources"]:
                if resource["domain"] != "cpuPixels" or resource["id"] in seen:
                    continue
                seen.add(resource["id"])
                source = Path(sources[resource["source"]]["label"].replace("\\", "/"))
                if not source.name.endswith(".png") or "assets" not in source.parts:
                    continue
                index = source.parts.index("assets")
                identity = source.parts[index - 1]
                name = source.relative_to(Path(*source.parts[:index + 1])).as_posix()
                if identity not in items or name not in runtime_files(items[identity]):
                    continue
                key = (resource["width"], resource["height"])
                current = requests[(identity, name)].setdefault(key, {"dpi": profile["dpi"], "profiles": set()})
                current["dpi"] = min(current["dpi"], profile["dpi"])
                current["profiles"].add(f"w{profile['preset']}-dpi{round(profile['dpi'] * 100)}")

    observed = {identity for identity, _ in requests}
    if observed != set(items):
        raise ValueError(f"Incomplete component image capture: {sorted(set(items) - observed)}")
    color_list = load(SUITE / "assets/palette.json")["colors"]
    if len(color_list) != 32 or len(set(color_list)) != 32:
        raise ValueError("Pixel Desk needs exactly 32 distinct opaque palette colors")
    rgb = [tuple(bytes.fromhex(color.lstrip("#"))) for color in color_list]
    palette = Image.new("P", (1, 1))
    palette.putpalette([channel for color in rgb + [rgb[0]] * 224 for channel in color])
    allowed = {(*color, 255) for color in rgb}
    exported, entries, total_bytes, used_originals = 0, [], 0, set()
    for item in catalog:
        bundle = SUITE / "assets/grid" / item["folder"]
        manifest = {"format": "cyberdesktop-grid-images", "version": 1, "files": {}}
        for name, original in runtime_files(item).items():
            if not original.is_file():
                if name == "city.png":
                    continue  # Normalized weather has its landscape in the body.
                raise ValueError(f"Missing registered pixel image: {original}")
            used_originals.add(original)
            with Image.open(original) as image:
                source = image.convert("RGBA")
            sizes = requests[(item["id"], name)]
            # A native-size palette master covers optional species, pause states
            # and future DPI profiles without falling back to unnormalized colors.
            sizes.setdefault(source.size, {"dpi": .5, "profiles": {"native-fallback"}})
            variants = []
            for size, profile in sorted(sizes.items()):
                unit = max(1, math.floor(2 * profile["dpi"]))
                output = render(source, size, unit, palette)
                colors = output.getcolors(output.width * output.height)
                if any(alpha not in (0, 255) or (alpha == 255 and color not in allowed)
                       for _, color in colors for alpha in [color[3]]):
                    raise ValueError(f"Invalid pixel palette/alpha: {name}")
                relative = Path("grid-images") / Path(name).stem / f"{size[0]}x{size[1]}.png"
                target = bundle / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                metadata = PngImagePlugin.PngInfo()
                metadata.add_text("CyberDesktopPixelUnit", str(unit))
                output.save(target, optimize=True, pnginfo=metadata)
                total_bytes += target.stat().st_size
                variants.append({"file": relative.as_posix(), "size": list(size), "pixelUnit": unit,
                                 "profiles": sorted(profile["profiles"])})
                entries.append({"source": f"{item['id']}/assets/{name}", "region": [0, 0, 0, 0],
                                "edge": max(size), "size": list(size), "sampling": "nearest"})
                exported += 1
            manifest["files"][name] = {"sourceSize": list(source.size), "sampling": "nearest", "variants": variants}
        bundle.mkdir(parents=True, exist_ok=True)
        (bundle / "grid-images.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    summary = {"components": len(catalog), "originalImages": len(used_originals), "exportedImages": exported,
               "exportedBytes": total_bytes, "paletteColors": 32, "alpha": [0, 255]}
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.requests.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    args.requests.write_text(json.dumps(entries, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(summary), flush=True)


if __name__ == "__main__":
    main()
