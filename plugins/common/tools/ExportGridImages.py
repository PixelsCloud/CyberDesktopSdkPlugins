"""Export retained artwork for the three equal-grid densities at 100/150/200%.

Requires Pillow. Originals and authored coordinates remain intact. Generated
files are ordinary package assets; no local design directory is needed to build.
"""

import argparse
from collections import defaultdict
import json
import math
from pathlib import Path

from PIL import Image, PngImagePlugin


SDK = Path(__file__).resolve().parents[3]
FAMILIES = ("mechanical-desk", "mecha-desk", "deep-whale", "steampunk-desk", "redline-desk", "streetlink-desk")
PROFILES = [(width, dpi) for dpi in (1, 1.5, 2) for width in (72, 80, 88)]


def load(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def canvas(width, dpi, columns, rows):
    physical_width = 4 * math.floor(width * dpi / 4)
    margin = math.ceil(6 * dpi)
    return (columns * physical_width - 2 * margin,
            rows * physical_width * 5 // 4 - 2 * margin)


def profile_name(width, dpi):
    return f"w{width}-dpi{round(dpi * 100)}"


def steam_native(item, directory, safe_w, safe_h, dpi, profile, originals, reference):
    family = item["family"]
    if family not in ("clock", "spring", "marble"):
        return False

    def full(filename, edge, role):
        path = (directory / filename).resolve()
        aw, ah, ox, oy = originals[path]["canvas"]
        reference(path, (ox, oy, aw, ah), math.ceil(edge), profile, role)

    if family == "clock":
        margin = max(6.75 * dpi, min(safe_w, safe_h) * .025)
        density = min((safe_w - 2 * margin) / 2150, (safe_h - 2 * margin) / 460)
        full("body.png", max(1, min(672, math.ceil(2150 * density))), "body")
    elif family == "spring":
        compact = item["rows"] == 1
        height = 120 if compact else 264
        margin = max(6.75 * dpi, min(safe_w, safe_h) * (.025 if compact else .045))
        density = min((safe_w - 2 * margin) / 404, (safe_h - 2 * margin) / height)
        full("body.png", max(1, min(660 if compact else 580, math.ceil(404 * density))), "body")
        full("plate.png", max(1, min(118 if compact else 168, math.ceil((72 if compact else 124) * density))),
             "moving-card")
    else:
        compact = item["columns"] == 4
        width = 752 if compact else 1112
        margin = max(6.75 * dpi, min(safe_w, safe_h) * .025)
        density = min((safe_w - 2 * margin) / width, (safe_h - 2 * margin) / 416)
        full("body.png", max(1, min(660 if compact else 1012, math.ceil(width * density))), "body")
        full("precision-gear.png", max(1, min(64, math.ceil(66 * density))), "rotating-gear")
        full("clock-window.png", max(1, min(324, math.ceil(354 * density))), "clock")
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--families", nargs="+", choices=FAMILIES, default=list(FAMILIES))
    parser.add_argument("--folders", nargs="+", help="Only export the selected component folders")
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--apply", action="store_true")
    parser.add_argument("--requests", type=Path, help="Write reproducible ImageStore decoder verification requests")
    args = parser.parse_args()
    summaries = []
    decode_requests = []
    for family in args.families:
        suite = SDK / "plugins" / family
        assets = suite / "assets"
        catalog = load(suite / "catalog.json")
        if args.folders:
            catalog = [item for item in catalog if item["folder"] in args.folders]
        def folder_for(item):
            return item.get("art", item["folder"]) if family == "steampunk-desk" else item["folder"]

        selected = {folder_for(item) for item in catalog}
        artwork_roots = [assets / name for name in sorted(selected)] if args.folders else [assets]
        originals = {}
        for path in sorted(path for root in artwork_roots for path in root.rglob("*.png")):
            if "grid-images" in path.relative_to(assets).parts:
                continue
            with Image.open(path) as image:
                source_canvas = image.info.get("CyberDesktopSourceCanvas")
                fields = list(map(int, source_canvas.split())) if source_canvas else [*image.size, 0, 0]
                if len(fields) == 2:
                    fields.extend([0, 0])
                originals[path.resolve()] = {"size": image.size, "canvas": fields, "metadata": dict(image.info)}
        requests = defaultdict(lambda: defaultdict(set))
        roles = defaultdict(set)

        def reference(path, region, edge, profile, role):
            path = path.resolve()
            if path not in originals:
                return
            entry = originals[path]
            aw, ah, ox, oy = entry["canvas"]
            x, y, rw, rh = region
            if rw <= 0 or rh <= 0 or x < ox or y < oy or x + rw > ox + aw or y + rh > oy + ah:
                raise ValueError(f"Invalid authored region: {path}: {region}")
            iw, ih = entry["size"]
            left, top = math.floor((x - ox) * iw / aw), math.floor((y - oy) * ih / ah)
            crop_w = math.ceil((x + rw - ox) * iw / aw) - left
            crop_h = math.ceil((y + rh - oy) * ih / ah) - top
            ratio = min(1.0, edge / max(crop_w, crop_h))
            size = (max(1, math.floor(crop_w * ratio + .5)), max(1, math.floor(crop_h * ratio + .5)))
            requests[path][((left, top, crop_w, crop_h), size)].add(profile)
            roles[path].add(role)

        for item in catalog:
            asset_folder = folder_for(item)
            directory = assets / asset_folder
            config_file = directory / "skin.json"
            scene_file = directory / "scene.json"
            config = load(config_file) if config_file.exists() else None
            columns, rows = item["columns"], item["rows"]

            def resolve(filename):
                return assets / "shared" / filename[8:] if filename.startswith("@shared/") else directory / filename

            for width, dpi in PROFILES:
                profile = profile_name(width, dpi)
                safe_w, safe_h = canvas(width, dpi, columns, rows)
                if family == "steampunk-desk" and steam_native(item, directory, safe_w, safe_h, dpi, profile,
                                                              originals, reference):
                    continue
                if config is None:
                    if not scene_file.exists():
                        raise ValueError(f"Missing image layout: {directory}")
                    bounds = load(scene_file)["bounds"]
                    density = min(max(1, safe_w - 14 * dpi) / bounds[2],
                                  max(1, safe_h - 14 * dpi) / bounds[3])
                    # The native housing extends its middle rail without scaling
                    # either end; match its bounded source request, not that extension.
                    edge = math.ceil(max(safe_w - 14 * dpi, bounds[3] * density))
                    reference(directory / "body.png", bounds, edge, profile, "segmented-housing")
                elif family == "redline-desk":
                    crop = config["crop"]
                    inset = max(6, config.get("renderInset", 7))
                    density = max(.001 * dpi, min(max(0, safe_w - 2 * inset * dpi) / crop[2],
                                                  max(0, safe_h - 2 * inset * dpi) / crop[3]))
                    reference(directory / "body.png", crop, math.ceil(max(crop[2:]) * density), profile, "body")
                    if "plateSha256" in config:
                        reference(directory / "plate.png", crop, math.ceil(max(crop[2:]) * density), profile, "plate")
                    for part in config.get("hardware", {}).values():
                        reference(directory / "hardware.png", part, math.ceil(max(part[2:]) * density),
                                  profile, "moving-part")
                elif family == "mechanical-desk":
                    crop = config["crop"]
                    inset = max(3.5, min(9, config.get("inset", 3.5)))
                    density = min(max(1, safe_w - 2 * inset * dpi) / crop[2],
                                  max(1, safe_h - 2 * inset * dpi) / crop[3])
                    reference(directory / "body.png", crop, math.ceil(max(crop[2:]) * density), profile, "body")
                    for part in config.get("parts", {}).values():
                        destination = part.get("destination", part["source"])
                        reference(resolve(part.get("file", "body.png")), part["source"],
                                  math.ceil(max(destination[2:]) * density), profile, "moving-part")
                else:
                    sw, sh = config["scene"]
                    horizontal = config.get("horizontal")
                    if horizontal:
                        density = min(max(1, safe_h - 13 * dpi) / max(1, sh - 13),
                                      max(1, safe_w - 13 * dpi) / max(1, horizontal["right"] - horizontal["left"]))
                    else:
                        inset = 2 * min(7, max(0, config.get("frameInset", 7)))
                        density = min(max(1, safe_w - inset * dpi) / max(1, sw - inset),
                                      max(1, safe_h - inset * dpi) / max(1, sh - inset))
                    for layer in config.get("layers", []):
                        destination = layer["destination"]
                        edge = destination[3] if layer.get("repeatX") else max(destination[2:])
                        reference(resolve(layer["file"]), layer["source"], math.ceil(edge * density), profile, "layer")
                    for part in config.get("parts", {}).values():
                        # Procedural motion can change a part's displayed bounds.
                        # Retain enough pixels for the complete content rectangle.
                        reference(resolve(part["file"]), part["source"], max(safe_w, safe_h), profile, "motion-headroom")

        manifests = defaultdict(dict)
        source_bytes = output_bytes = generated = 0
        for path, entry in originals.items():
            source_bytes += path.stat().st_size
            versions = requests[path]
            represented = set().union(*versions.values()) if versions else set()
            missing = {profile_name(width, dpi) for width, dpi in PROFILES} - represented
            if missing:
                # Standalone animation sheets retain native sampling; their runtime
                # source crop remains bounded and never uploads an entire atlas.
                versions[((0, 0, *entry["size"]), entry["size"])].update(missing)
            records = []
            with Image.open(path) as source:
                rgba = source.convert("RGBA")
                for (region, size), profiles in sorted(versions.items()):
                    x, y, w, h = region
                    relative = Path("grid-images") / path.stem / f"r{x}-{y}-{w}-{h}" / f"{size[0]}x{size[1]}.png"
                    destination = path.parent / relative
                    if args.apply:
                        destination.parent.mkdir(parents=True, exist_ok=True)
                        crop = rgba.crop((x, y, x + w, y + h))
                        output = crop if size == crop.size else crop.convert("RGBa").resize(size, Image.Resampling.LANCZOS).convert("RGBA")
                        metadata = PngImagePlugin.PngInfo()
                        for key, value in entry["metadata"].items():
                            if isinstance(value, str):
                                metadata.add_text(key, value)
                        metadata.add_text("CyberDesktopGridProfiles", " ".join(sorted(profiles)))
                        metadata.add_text("CyberDesktopSourceRegion", " ".join(map(str, region)))
                        output.save(destination, pnginfo=metadata, optimize=True)
                        output_bytes += destination.stat().st_size
                    records.append({"file": relative.as_posix(), "size": list(size), "sourceRegion": list(region),
                                    "profiles": sorted(profiles)})
                    iw, ih = entry["size"]
                    aw, ah, ox, oy = entry["canvas"]
                    left, top = math.ceil(x * aw / iw), math.ceil(y * ah / ih)
                    right, bottom = math.floor((x + w) * aw / iw), math.floor((y + h) * ah / ih)
                    # Whole-image callers do not interpret authored ROI metadata;
                    # some retained Steamworks sources exceed their logical canvas.
                    decode_region = ([0, 0, 0, 0] if region == (0, 0, iw, ih) else
                                     [left + ox, top + oy, right - left, bottom - top])
                    decode_requests.append({"source": path.relative_to(SDK).as_posix(),
                                            "region": decode_region,
                                            "edge": max(size), "size": list(size)})
                    generated += 1
            manifests[path.parent][path.name] = {"sourceSize": list(entry["size"]), "variants": records,
                                               "roles": sorted(roles[path]) or ["native-animation"]}
        for directory, files in manifests.items():
            manifest = {"format": "cyberdesktop-grid-images", "version": 1, "files": files}
            if args.apply:
                (directory / "grid-images.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n",
                                                           encoding="utf-8")
        summary = {"family": family, "components": len(catalog), "originalImages": len(originals),
                   "exportedImages": generated, "sourceBytes": source_bytes, "exportedBytes": output_bytes,
                   "profiles": [profile_name(w, d) for w, d in PROFILES], "applied": args.apply}
        summaries.append(summary)
        print(json.dumps(summary, ensure_ascii=False), flush=True)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps({"families": summaries}, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    if args.requests:
        args.requests.parent.mkdir(parents=True, exist_ok=True)
        args.requests.write_text(json.dumps(decode_requests, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
