"""Reduce oversized plugin PNGs without changing authored renderer/physics coordinates.

Consumes the explicit per-file/per-use inventory from a resolution audit. By
default prints a plan; --apply writes images and an exact before/after report.
The decoder understands CyberDesktopSourceCanvas in PNG tEXt metadata.
"""
import argparse
from collections import defaultdict
import hashlib
import json
import math
from pathlib import Path
import shutil

from PIL import Image, PngImagePlugin


def read(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def write(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')


def resize(path, size, nearest, backup, workspace, crop=None):
    relative = path.relative_to(workspace)
    saved = backup / relative
    if not saved.exists():
        saved.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, saved)
    with Image.open(path) as im:
        original = im.info.get('CyberDesktopSourceCanvas', f'{im.width} {im.height}')
        origin = im.info.get('CyberDesktopSourceOrigin')
        if crop:
            original = f'{crop[2]-crop[0]} {crop[3]-crop[1]}'
            origin = f'{crop[0]} {crop[1]}'
        metadata = PngImagePlugin.PngInfo()
        metadata.add_text('CyberDesktopSourceCanvas', original + (' ' + origin if origin else ''))
        for key, value in im.text.items():
            if key not in ('CyberDesktopSourceCanvas', 'CyberDesktopSourceOrigin'):
                metadata.add_text(key, value)
        pixels = im.convert('RGBA')
        if crop:
            pixels = pixels.crop(crop)
        if nearest:
            pixels = pixels.resize(size, Image.Resampling.NEAREST)
        else:
            pixels = pixels.convert('RGBa').resize(size, Image.Resampling.LANCZOS).convert('RGBA')
        pixels.save(path, pnginfo=metadata)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--inventory', type=Path, required=True)
    parser.add_argument('--workspace', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--apply', action='store_true')
    args = parser.parse_args()
    workspace = args.workspace.resolve()
    public = Path(__file__).resolve().parents[1]
    plugins = public / 'plugins'
    backup = workspace / '.backup/plugin-resolution'
    inventory = read(args.inventory)['images']
    owners = {}
    groups = defaultdict(list)
    for row in inventory:
        if row['scope'] == '插件源码':
            for owner in row.get('owners', []):
                owners[owner['id']] = owner
                groups[row['group']].extend(owner['layouts'])
    explicit = defaultdict(list)
    for catalog in plugins.glob('*/catalog.json'):
        entries = read(catalog)
        if not isinstance(entries, list):
            continue
        for entry in entries:
            owner = owners.get(entry.get('id'))
            if owner:
                for asset in entry.get('runtimeAssets', {}).values():
                    explicit[(catalog.parent/'assets'/asset).resolve()].append(owner)
    plan = []
    scales = {}
    for row in inventory:
        if row['scope'] != '插件源码' or row['category'] != '插件素材' or not row['width']:
            continue
        path = workspace / row['path']
        if not path.exists() or path.suffix.lower() != '.png' or row['frames'] != 1:
            continue
        with Image.open(path) as image:
            if 'CyberDesktopSourceCanvas' in image.info:
                continue
            actual = image.size
        if actual != (row['width'], row['height']):
            raise ValueError(f'Image changed since audit: {path}')
        required = []
        for ref in row.get('references', []):
            region, owner = ref.get('source'), ref.get('owner')
            if not region or not owner:
                continue
            for cols, rows in owner['layouts']:
                # Entire component at 200% is a conservative cap. Metadata for
                # individual scene layers allows a tighter, still aspect-safe cap.
                target_w, target_h = cols * 176, rows * 220
                destination, scene = ref.get('destination'), ref.get('scene')
                if destination and scene:
                    metadata = read(workspace/ref['metadata'])
                    if not metadata.get('horizontal'):
                        density = min((cols*88-14)/(scene[0]-14), (rows*110-14)/(scene[1]-14))*2
                        target_w, target_h = math.ceil(destination[2]*density), math.ceil(destination[3]*density)
                required.append(min(target_w/region[2], target_h/region[3]))
        mapped = explicit.get(path.resolve(), [])
        if not required:
            layouts = [layout for owner in mapped for layout in owner['layouts']] or row['layouts'] or groups[row['group']]
            for cols, rows in layouts:
                required.append(min(cols*176/actual[0], rows*220/actual[1]))
        if not required:
            continue
        scale = min(1, max(required))
        pixel = row['group'] in ('pixel-desk', 'mechanical-pixels') and not any(
            token in path.stem.lower() for token in ('photo', 'cover'))
        if pixel:
            # Keep authored pixel blocks uniform by reducing in powers of two.
            scale = 1 / 2 ** max(0, math.floor(math.log2(1/scale)))
        regions = row.get('source_regions', [])
        crop = None
        if regions and not pixel and (path.name in ('body.png', 'plate.png') or path.name.startswith('art-')
                                     or path.parent.name == 'shared'):
            crop = (min(r[0] for r in regions), min(r[1] for r in regions),
                    max(r[0]+r[2] for r in regions), max(r[1]+r[3] for r in regions))
            crop = tuple(map(int, crop))
        extent = (crop[2]-crop[0], crop[3]-crop[1]) if crop else actual
        if scale >= .95 and extent == actual:
            continue
        size = (max(1, math.ceil(extent[0]*scale)), max(1, math.ceil(extent[1]*scale)))
        plan.append({'path': row['path'], 'before': list(actual), 'after': list(size),
                     'sampling': 'nearest' if pixel else 'premultiplied-lanczos',
                     'authored_source_box': crop,
                     'uses_authored_coordinates': bool(row.get('source_regions'))})
        scales[path.resolve()] = (size, pixel, crop)
    if args.apply:
        for path, (size, pixel, crop) in scales.items():
            resize(path, size, pixel, backup, workspace, crop)
        # Alternate pixel skins must preserve the physical source canvas contract.
        # These hashes are functional skin validation data, not publication diff scans.
        public_to_source = {}
        for catalog in (plugins/'pixel-desk').glob('catalog.json'):
            for entry in read(catalog):
                if entry.get('art'):
                    public_to_source[(entry['id'], 'body.png')] = plugins/'pixel-desk/assets'/entry['art']/'body.png'
                for name, asset in entry.get('runtimeAssets', {}).items():
                    public_to_source[(entry['id'], name)] = plugins/'pixel-desk/assets'/asset
        contracts = workspace/'assets/skins/pixels/contract.json'
        contract = read(contracts)
        updated = {}
        for entry in contract['images']:
            source = public_to_source.get((entry['plugin'], entry['asset']))
            if source and source.resolve() in scales:
                with Image.open(source) as image:
                    entry['width'], entry['height'] = image.size
                entry['sourceSha256'] = hashlib.sha256(source.read_bytes()).hexdigest()
                updated[(entry['plugin'], entry['asset'])] = entry
        if updated:
            save = backup/contracts.relative_to(workspace)
            if not save.exists():
                save.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(contracts, save)
            write(contracts, contract)
            contract_hash = hashlib.sha256(contracts.read_bytes()).hexdigest()
            resized_skins = set()
            for manifest in contracts.parent.glob('*/skin.json'):
                skin = read(manifest)
                manifest_saved = backup/manifest.relative_to(workspace)
                if not manifest_saved.exists():
                    manifest_saved.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(manifest, manifest_saved)
                for entry in skin['images']:
                    change = updated.get((entry['plugin'], entry['asset']))
                    if change:
                        image = (manifest.parent/entry['file']).resolve()
                        size = (change['width'], change['height'])
                        if image not in resized_skins:
                            resize(image, size, True, backup, workspace)
                            resized_skins.add(image)
                        entry.update(width=size[0], height=size[1], sourceSha256=change['sourceSha256'],
                                     sha256=hashlib.sha256(image.read_bytes()).hexdigest())
                skin['contractSha256'] = contract_hash
                write(manifest, skin)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    write(args.output, {'applied': args.apply, 'images': plan})
    print(json.dumps({'applied': args.apply, 'changed_images': len(plan),
                      'by_theme': dict(__import__('collections').Counter(Path(r['path']).parts[3] for r in plan))}, ensure_ascii=False))


if __name__ == '__main__':
    main()
