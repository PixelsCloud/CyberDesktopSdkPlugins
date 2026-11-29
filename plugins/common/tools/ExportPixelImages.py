"""Export Pixel Desk layers from bounded production-host decode traces.

Requires Pillow. Resize the authored PNG directly to each physical display size.
"""

import argparse
from collections import defaultdict
import json
from pathlib import Path

from PIL import Image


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
                profiles = requests[(identity, name)].setdefault(key, set())
                profiles.add(f"w{profile['preset']}-dpi{round(profile['dpi'] * 100)}")

    observed = {identity for identity, _ in requests}
    if observed != set(items):
        raise ValueError(f"Incomplete component image capture: {sorted(set(items) - observed)}")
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
            # Keep a native-size entry for optional species and pause states.
            sizes.setdefault(source.size, {"native-fallback"})
            variants = []
            for size, profiles in sorted(sizes.items()):
                output = source.resize(size, Image.Resampling.NEAREST)
                relative = Path("grid-images") / Path(name).stem / f"{size[0]}x{size[1]}.png"
                target = bundle / relative
                target.parent.mkdir(parents=True, exist_ok=True)
                output.save(target, optimize=True)
                total_bytes += target.stat().st_size
                variants.append({"file": relative.as_posix(), "size": list(size),
                                 "profiles": sorted(profiles)})
                entries.append({"source": f"{item['id']}/assets/{name}", "region": [0, 0, 0, 0],
                                "edge": max(size), "size": list(size), "sampling": "nearest"})
                exported += 1
            manifest["files"][name] = {"sourceSize": list(source.size), "sampling": "nearest", "variants": variants}
        bundle.mkdir(parents=True, exist_ok=True)
        (bundle / "grid-images.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    summary = {"components": len(catalog), "originalImages": len(used_originals), "exportedImages": exported,
               "exportedBytes": total_bytes}
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.requests.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    args.requests.write_text(json.dumps(entries, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(summary), flush=True)


if __name__ == "__main__":
    main()
