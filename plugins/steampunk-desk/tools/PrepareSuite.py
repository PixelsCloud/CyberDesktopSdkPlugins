"""Register approved Steamworks artwork against the actual 88x110 standard grid.

Source sheets remain local design inputs; packages contain individual layers
with up to 2x display detail, decoded on demand at the current DPI. Logical
registration never changes with asset resolution. Re-run with --design-root.
"""

import argparse
import json
import math
import re
from pathlib import Path

from PIL import Image, ImageChops


SUITE = Path(__file__).resolve().parents[1]
PLUGINS = SUITE.parent
CREAM, INK, GOLD = 0xF4E5BDFF, 0x282016FF, 0xD6AB62FF
PIXEL_RATIO = 2


def display_asset(image, logical_size):
    # Keep existing source detail; enlarging a small master invents no detail.
    ratio = min(PIXEL_RATIO, image.width / logical_size[0], image.height / logical_size[1])
    pixels = tuple(max(1, round(side * ratio)) for side in logical_size)
    return image.resize(pixels, Image.Resampling.LANCZOS)

# Coordinates are fractions of each approved object's visible bounding box.
# These are independent compositions, never a stretched neighbouring layout.
REGIONS = {
    7: dict(world=(.18,.13,.65,.73), date=(.69,.47,.075,.06), moon=(.395,.55,.22,.20)),
    8: dict(world=(.18,.18,.65,.74), date=(.66,.47,.08,.07)),
    9: dict(world=(.20,.20,.65,.69)),
    10: dict(previous=(.10,.11,.075,.10), next=(.79,.11,.075,.10), title=(.23,.10,.49,.12),
             grid=(.11,.32,.66,.53), selected=(.80,.56,.10,.15)),
    11: dict(day=(.17,.27,.20,.49), lunar=(.46,.28,.39,.22), festival=(.49,.55,.30,.14)),
    12: dict(title=(.28,.20,.41,.07), weekday=(.29,.38,.40,.07), day=(.26,.45,.46,.22),
             lunar=(.27,.72,.46,.065), festival=(.36,.80,.27,.06)),
    13: dict(previous=(.10,.37,.10,.055), next=(.74,.37,.10,.055), title=(.25,.37,.45,.055),
             weekdays=(.12,.45,.74,.035), grid=(.12,.49,.74,.38), festival=(.24,.92,.52,.035)),
    14: dict(icon=(.10,.27,.34,.54), city=(.54,.33,.32,.13), temperature=(.52,.48,.36,.22),
             status=(.52,.71,.36,.08)),
    15: dict(icon=(.09,.24,.12,.57), city=(.24,.27,.14,.14), temperature=(.24,.44,.14,.25),
             forecast0=(.44,.27,.13,.53), forecast1=(.61,.27,.13,.53), forecast2=(.78,.27,.13,.53)),
    16: dict(icon=(.11,.20,.44,.30), city=(.65,.17,.17,.06), temperature=(.62,.26,.23,.12),
             humidity=(.535,.555,.11,.065), humidityLabel=(.535,.50,.11,.04), wind=(.725,.555,.11,.065),
             windLabel=(.725,.50,.11,.04), forecast0=(.18,.69,.19,.18), forecast1=(.41,.69,.19,.18),
             forecast2=(.64,.69,.19,.18)),
    17: dict(city=(.13,.38,.23,.16), gauge0=(.42,.24,.38,.62), quality=(.54,.75,.17,.08)),
    18: dict(city=(.24,.31,.055,.39), gauge0=(.34,.24,.16,.58), gauge1=(.55,.25,.16,.57),
             gauge2=(.75,.25,.16,.57)),
    19: dict(city=(.14,.31,.13,.13), updated=(.14,.49,.13,.10), gauge0=(.32,.18,.24,.62),
             gauge1=(.59,.30,.13,.43), gauge2=(.77,.30,.13,.43), quality=(.40,.65,.09,.09)),
    20: dict(gauge0=(.20,.18,.53,.62)),
    21: dict(gauge0=(.095,.20,.30,.57), gauge1=(.57,.20,.30,.57)),
    22: dict(gauge0=(.15,.18,.115,.64), gauge1=(.39,.18,.115,.64),
             gauge2=(.62,.18,.115,.64), gauge3=(.85,.18,.115,.64)),
    23: dict(gauge0=(.15,.20,.30,.31), gauge1=(.56,.20,.30,.31),
             gauge2=(.15,.60,.30,.31), gauge3=(.56,.60,.30,.31)),
    24: dict(down=(.22,.24,.23,.24), up=(.66,.24,.23,.24), downHistory=(.22,.57,.23,.13),
             upHistory=(.66,.57,.23,.13)),
    25: dict(title=(.33,.34,.32,.13), gauge=(.22,.26,.55,.55), usage=(.30,.44,.40,.15),
             capacity=(.30,.60,.40,.07), free=(.30,.73,.40,.10)),
    26: dict(keyboard=(.23,.27,.23,.40), mouse=(.64,.27,.24,.40),
             keyboardIcon=(.11,.27,.085,.40), mouseIcon=(.53,.27,.085,.40)),
    27: dict(photo=(.11,.22,.77,.57), previous=(.18,.85,.055,.075), toggle=(.33,.85,.055,.075),
             next=(.48,.85,.055,.075), counter=(.64,.86,.16,.06)),
    28: dict(cover=(.10,.24,.12,.64), title=(.39,.25,.24,.27), progress=(.34,.70,.43,.04),
             previous=(.69,.29,.04,.22), toggle=(.77,.29,.04,.22), next=(.85,.29,.04,.22)),
    29: dict(cover=(.36,.21,.27,.20), title=(.21,.64,.57,.07), progress=(.20,.91,.57,.02),
             previous=(.21,.79,.085,.065), toggle=(.44,.79,.085,.065), next=(.67,.79,.085,.065)),
    30: dict(cover=(.21,.31,.16,.31), title=(.61,.24,.24,.10), artist=(.61,.38,.24,.08),
             progress=(.23,.87,.36,.02), elapsed=(.66,.85,.10,.06), duration=(.79,.85,.10,.06),
             previous=(.57,.66,.055,.10), toggle=(.69,.66,.055,.10), next=(.81,.66,.055,.10)),
    31: dict(plot=(.105,.18,.79,.61)), 32: dict(plot=(.105,.18,.79,.61)),
    33: dict(plot=(.07,.18,.86,.61)), 34: dict(plot=(.07,.18,.86,.61)),
    35: dict(plot=(.055,.18,.89,.61)), 36: dict(plot=(.055,.18,.89,.61)),
    37: dict(plot=(.11,.04,.78,.75)), 38: dict(plot=(.18,.18,.64,.64)),
    39: dict(world=(0,0,1,1)), 40: dict(world=(0,0,1,1)),
    41: dict(world=(0,0,1,1)), 42: dict(world=(.10,.17,.80,.58)),
    43: dict(glass=(.31,.16,.37,.62), resetHit=(.31,.16,.37,.62)),
    44: dict(glass=(.10,.17,.18,.61), title=(.42,.42,.38,.19), progress=(.43,.68,.38,.05),
             pauseHit=(.40,.30,.47,.40), resetHit=(.10,.17,.18,.61)),
    45: dict(gauge=(.13,.23,.70,.64), phase=(.34,.30,.32,.07), title=(.26,.45,.47,.16),
             round=(.35,.64,.29,.065), nextPhase=(.24,.74,.50,.05),
             toggle=(.18,.83,.10,.10), reset=(.70,.83,.10,.10)),
}


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def write(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--design-root", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    args = parser.parse_args()
    design = args.design_root
    task = read(design / "implementation-task.json")["entries"]
    grid = {e["source"]: (b, e) for b in read(design / "grid-manifest.json")["boards"]
            for e in b["entries"] if e.get("kind") == "specification"}
    old = {e["order"]: e for e in read(SUITE / "catalog.json")}
    models = {e["sourceId"]: e for e in read(PLUGINS / "mecha-desk/catalog.json")}
    catalog, report = [], []
    for t in task:
        order = t["order"]
        entry = dict(old.get(order, {"id": t["id"], "folder": t["folder"], "order": order,
                                    "family": t["family"], "name": "蒸汽朋克" + t["name"]}))
        b, approved = grid[t["source"]]
        entry.update(sourceId=approved["id"], source=t["source"], columns=t["columns"], rows=t["rows"])
        if order <= 6:
            catalog.append(entry)
            continue
        source = models.get(approved["id"], {})
        family = source.get("family", "monitor" if order == 20 else "hourglass")
        if order in (31,32,33,34,35,36):
            family = "matrix"
        if order in (37,38):
            family = "widget"
        if order in (39,40):
            family = "beat"
        entry.update(runtimeFamily=family, runtimeKind=source.get("kind", 0), art=t["folder"], renderer="artwork")
        catalog.append(entry)
        art = approved.get("normalizedArt", {})
        name = art.get("artwork", b["artwork"])
        bounds = art.get("visibleBounds", approved["visibleBounds"])
        original = Image.open(design / name).convert("RGBA")
        clean_path = design / "runtime-clean" / name
        if not clean_path.exists():
            raise FileNotFoundError(f"Clean functional artwork required: {clean_path}")
        cleaned = Image.open(clean_path).convert("RGBA")
        if cleaned.size != original.size:
            raise ValueError(f"Artwork registration changed: {name}: {cleaned.size} != {original.size}")
        body = cleaned.crop(bounds)
        alpha = original.crop(bounds).getchannel("A").point(lambda a: 0 if a < 40 else a)
        body.putalpha(ImageChops.darker(body.getchannel("A"), alpha))
        columns, rows = t["columns"], t["rows"]
        scene = [columns * 88, rows * 110]
        scale = min((scene[0] - 14) / body.width, (scene[1] - 14) / body.height)
        size = [max(1, math.floor(body.width * scale)), max(1, math.floor(body.height * scale))]
        destination = [(scene[0] - size[0]) / 2, (scene[1] - size[1]) / 2, *size]
        output = SUITE / "assets" / t["folder"]
        output.mkdir(parents=True, exist_ok=True)
        exported_body = display_asset(body, size)
        exported_body.save(output / "body.png", optimize=True)
        def mapped(r):
            return [destination[0]+r[0]*size[0], destination[1]+r[1]*size[1], r[2]*size[0], r[3]*size[1]]
        regions = {k: mapped(r) for k,r in REGIONS[order].items()}
        cfg = dict(id=t["id"], folder=t["folder"], sourceId=approved["id"], family=family, kind=entry["runtimeKind"],
                   columns=columns, rows=rows, scene=scene, regions=regions, palette="steam",
                   nativePixelBudget=True, nativeDial=order in (7,8,9), buttonStyle="brass",
                   layers=[dict(name="body", file="body.png", source=[0,0,*exported_body.size], destination=destination)],
                   defaults={}, parts={})
        if source:
            template = read(PLUGINS / "mecha-desk/assets" / source["folder"] / "skin.json")
            cfg["defaults"] = dict(template.get("defaults", {}))
        if "font_family" in cfg["defaults"]:
            cfg["defaults"]["font_family"] = "Georgia"
        paper = order in (7,10,11,12,13,14,16,17,20,21,23)
        ink = INK if paper else CREAM
        cfg["colors"] = dict(ink=ink, accent=GOLD, paper=0xEAD9B7FF, screen=0x171512FF)
        cfg["colors"]["progress"] = GOLD
        if order in (10,13):
            cfg["paperGrid"] = True
            cfg["lunarAnnotations"] = order == 13
            cfg["colors"].update(selection=0x8E3023FF,selectionInk=CREAM)
            rect=(125,716,149,740) if order==10 else (90,1144,114,1168)
            cleaned.crop(rect).save(output/"paper.png",optimize=True)
            cfg["parts"]["paper"] = dict(file="paper.png",source=[0,0,24,24],tile=True)
        if order in (11,12,13):
            cfg["defaults"]["text_color"] = INK
        if order == 19:
            cfg["gaugeInk"] = dict(gauge0=INK,gauge1=CREAM,gauge2=CREAM)
        if order == 17:
            cfg["gaugeValueTop"] = .42
        if order in (39,40):
            cfg["regions"]["world"] = destination
            cfg["fixedPartResolution"] = True
        if order == 41:
            cfg["regions"]["world"] = [0,0,*scene]
        if order == 26:
            cfg["colors"]["inputIcon"] = INK
        cfg["styles"] = {k:dict(size=max(7,min(28,r[3]*.75)), color=ink) for k,r in regions.items()
                         if k not in ("world","glass","gauge","plot","cover","photo") and not k.startswith("gauge")}
        for key in ({10:["title","selected"],11:["day"],12:["title"],13:["title","festival"],
                     15:["forecast0","forecast1","forecast2"],16:["forecast0","forecast1","forecast2"]}.get(order,[])):
            cfg["styles"][key]["color"]=CREAM
        if order in (14,15,16):
            cfg["compactForecast"] = True
            icon_edge=math.ceil(max(regions["icon"][2:]) * PIXEL_RATIO)
            icon_output=output/"icons"
            icon_output.mkdir(parents=True,exist_ok=True)
            for path in (PLUGINS/"weather-suite/assets/icons").glob("*.png"):
                icon=Image.open(path).convert("RGBA")
                icon.thumbnail((icon_edge,icon_edge),Image.Resampling.LANCZOS)
                icon.save(icon_output/path.name,optimize=True)
            for key in ("city","temperature","humidity","humidityLabel","wind","windLabel"):
                if key in cfg["styles"]:
                    cfg["styles"][key]["color"]=INK
        if order in (7,8,9):
            cfg["colors"]["hand"] = 0x234454FF if order == 7 else CREAM
            cfg["colors"]["seconds"] = 0x9E3929FF
            if order == 9:
                # Independent native gear circles: the static brass bridge stays still.
                for i,r in enumerate(((.39,.20,.22,.23),(.24,.39,.23,.24),(.62,.36,.20,.21),
                                      (.40,.64,.19,.20),(.60,.62,.16,.17),(.67,.49,.14,.15),(.39,.39,.27,.28))):
                    cfg["regions"][f"gear{i}"] = mapped(r)
                    x,y,w,h = r
                    crop = [bounds[0]+x*body.width,bounds[1]+y*body.height,
                            bounds[0]+(x+w)*body.width,bounds[1]+(y+h)*body.height]
                    gear = cleaned.crop(crop)
                    edge = max(1,round(cfg["regions"][f"gear{i}"][2]))
                    gear = display_asset(gear, (edge, edge))
                    gear.save(output/f"gear{i}.png",optimize=True)
                    cfg["parts"][f"gear{i}"] = dict(file=f"gear{i}.png",source=[0,0,*gear.size])
        if order in range(31,37):
            cfg["defaults"].update(color=CREAM,color_middle=CREAM,color_top=0xF2AB42FF,peak_color=GOLD)
            # A live cell matrix owns the entire pane, including its unlit cells.
            cfg["screens"] = [regions["plot"]]
        if order in (17,18,19,20,21,22,23,25,45):
            cfg["gaugeStyle"] = "needle" if order in (20,21,23) else "readout"
        if order == 37:
            cfg["rodStyle"] = "brass"
            cfg["brassRods"] = True
        if order == 38:
            cfg["brassRadial"] = True
        if order == 42:
            cfg["trimFlaps"] = True
            cfg["preserveCase"] = True
            cfg["defaults"]["text"] = "CyberDesktop"
        if order in (39,40):
            material=Image.open(design/"normalized-beat.art.png").convert("RGBA")
            crops={"ball":(289,361,345,418),"cap":(200,510,341,566),
                   "base":(205,637,340,724),"paddle":(489,159,778,310),"bumper":(1190,198,1349,350)}
            for key,rect in crops.items():
                part=material.crop(rect)
                edge={"ball":10,"cap":42,"base":42,"paddle":62,"bumper":32}[key]
                ratio=edge/max(part.size)
                target=[max(1,round(part.width*ratio)),max(1,round(part.height*ratio))]
                part=display_asset(part,target)
                part.save(output/f"{key}.png",optimize=True)
                cfg["parts"][key]=dict(file=f"{key}.png",source=[0,0,*part.size],fixedLogicalEdge=edge)
        if order == 41:
            cfg["boundedMotion"] = True
            cfg["colors"]["chain"] = GOLD
            # Native dynamic charms are individual crops, never a resident sheet.
            charm_rects=[(782,679,66,101),(846,658,74,84),(918,675,69,94),
                         (803,818,30,94),(868,784,29,102),(931,815,32,104)]
            bodies=[]
            for i,(x,y,w,h) in enumerate(charm_rects):
                native=original.crop((x,y,x+w,y+h))
                target=[max(1,round(w*scale)),max(1,round(h*scale))]
                native=display_asset(native,target)
                native.save(output/f"charm{i}.png",optimize=True)
                cfg["parts"][f"charm{i}"] = dict(file=f"charm{i}.png",source=[0,0,*native.size])
                bodies.append([destination[0]+(x+w/2-bounds[0])*scale,
                               destination[1]+(y+h/2-bounds[1])*scale,w*scale,h*scale])
            cfg["toyGeometry"]=dict(size=scene,anchors=[[bodies[i][0],destination[1]+.26*size[1]] for i in range(3)],
                                    bodies=bodies[:3],tails=bodies[3:])
        if order in (43,44):
            cfg["defaults"].update(sand_color=0xE9B45CFF)
            if order == 44:
                cfg["defaults"]["text_color"] = CREAM
                cfg["matrixReadout"] = True
                cfg["progressSegments"] = 16
            x,y,w,h=REGIONS[order]["glass"]
            glass=body.crop((x*body.width,y*body.height,(x+w)*body.width,(y+h)*body.height))
            target=[max(1,round(regions["glass"][2])),max(1,round(regions["glass"][3]))]
            glass=display_asset(glass,target)
            glass.save(output/"glass.png",optimize=True)
            cfg["parts"]["glass"]=dict(file="glass.png",source=[0,0,*glass.size])
            cfg["exclusions"]=[regions["glass"]]
        write(output/"skin.json",cfg)
        write(output/"provenance.json",dict(sourceArtwork=name,visibleBounds=bounds,runtimePixels=exported_body.size,
                                           logicalSize=size,maximumPixelRatio=PIXEL_RATIO,
                                           grid=scene,outerInset=7,source="Approved Steamworks design; cleaned live fields"))
        package=SUITE/"packages"/t["folder"]
        package.mkdir(parents=True,exist_ok=True)
        descriptor=package/"plugin.textproto"
        if not descriptor.exists() or order in (20,43):
            neighbour=SUITE/"packages"/("monitor-2x1" if order==20 else "hourglass-2x1")/"plugin.textproto"
            text=neighbour.read_text(encoding="utf-8-sig")
            text=text.replace(".2x1", ".1x1").replace("2×1", "1×1")
            text=re.sub(r"\s*cells\s*\{\s*a:\s*1(?:\s+b:\s*0)?\s*\}","",text)
            text=re.sub(r'(layouts\s*\{\s*id:\s*)"[^"]+"',r'\1"1x1"',text,count=1)
            text=text.replace("min_cells: 2", "min_cells: 1").replace("max_cells: 2", "max_cells: 1")
            text=text.replace("max_columns: 2", "max_columns: 1")
            descriptor.write_text(text,encoding="utf-8")
        # This is only a build bootstrap. The native verifier replaces previews.
        preview=Image.new("RGBA",tuple(side*PIXEL_RATIO for side in scene))
        preview.alpha_composite(body.resize(tuple(side*PIXEL_RATIO for side in size),Image.Resampling.LANCZOS),
                                (round(destination[0]*PIXEL_RATIO),round(destination[1]*PIXEL_RATIO)))
        preview.save(package/"preview.png",optimize=True)
        report.append(dict(order=order,id=t["id"],nativePixels=exported_body.size,logicalSize=size,canvas=scene,
                           rgbaBytes=exported_body.width*exported_body.height*4))
    if len(catalog)!=45:
        raise ValueError("The approved 45-specification contract is incomplete")
    write(SUITE/"catalog.json",catalog)
    write(SUITE/"active.json",[e["id"] for e in catalog])
    write(args.report,dict(specifications=45,newArtwork=report))


if __name__ == "__main__":
    main()
