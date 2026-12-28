"""Extract interior face rectangles for 3D props. No atlas indices or image data are exported."""
from pathlib import Path
import json
import re
import sys
from PIL import Image

root = Path(__file__).resolve().parents[1]
src = root / "src"
names = ("UltimateCataclysm", "Altica", "ChibiUltica")
props = set(re.findall(r'"(t_\w+)"', (src / "fp3d_world_props.inc").read_text(encoding="utf8")))
props.update(re.findall(r'"(\w+)"', (src / "fp3d_stone.h").read_text(encoding="utf8")
                        .split("inline loose_stone item")[1].split("// A deterministic")[0]))
props.update(("t_fence", "t_privacy_fence", "t_splitrail_fence", "t_rock", "t_metal_floor",
              "t_dirt", "t_floor", "t_concrete", "t_wall", "t_shrub", "t_tree", "t_rock_floor",
              "t_nether_crystal_structure", "t_afs_starcrane_control", "t_afs_starcrane_control_deco"))


def pack(folder, background=()):
    config = json.loads((folder / "tile_config.json").read_bytes())
    base = config["tile_info"][0]
    sheets, definitions = [], {}
    for sheet in config["tiles-new"]:
        w = sheet.get("sprite_width", base["width"])
        h = sheet.get("sprite_height", base["height"])
        with Image.open(folder / sheet["file"]) as im:
            image = im.convert("RGBA")
        for y in range(0, image.height, h):
            for x in range(0, image.width, w):
                sheets.append((image, x, y, w, h))
        for row in sheet.get("tiles", []):
            for name in row["id"] if isinstance(row["id"], list) else [row["id"]]:
                if name.startswith("f_") or name.split("_season_")[0] in props:
                    definitions[name] = row
    for name, row in sorted(definitions.items()):
        index = row.get("bg") if name in background else row.get("fg")
        if index is None or index == []:
            index = row.get("bg")
        while isinstance(index, (list, dict)):
            index = index[0] if isinstance(index, list) else index["sprite"]
        if index is not None and index >= 0:
            im, x, y, w, h = sheets[index]
            yield name, im.crop((x, y, x+w, y+h))


def interior(im):
    # For unannotated sprites only carry over a local material sample. Opacity
    # alone does not separate a painted top, bevel, facade or cast shadow.
    w, h = im.size
    px = im.load()
    def same_material(x, y):
        if px[x, y][3] < 220:
            return False
        for dx, dy in ((-1, 0), (0, -1)):
            if x+dx < 0 or y+dy < 0 or px[x+dx, y+dy][3] < 220:
                continue
            if any(abs(a-b) > 32 for a, b in zip(px[x, y][:3], px[x+dx, y+dy][:3])):
                return False
        return True
    levels = [0] * (w+1)
    best, rect = 0, None
    for y in range(h):
        stack = []
        for x in range(w+1):
            levels[x] = levels[x]+1 if x < w and same_material(x, y) else 0
            start = x
            while stack and stack[-1][1] > levels[x]:
                start, height = stack.pop()
                # Prefer patches with some depth over long single-pixel outlines.
                width = x-start
                score = min(height, 8) * min(width, 12) * min(height, width, 4)
                if score > best:
                    best = score
                    rect = (start, y-height+1, x-1, y)
            if not stack or stack[-1][1] < levels[x]:
                stack.append((start, levels[x]))
    if rect is None:
        return
    l, t, r, b = rect
    inset_x, inset_y = max(0, (r-l+1-8)//2), max(0, (b-t+1-6)//2)
    return ((l+inset_x, t+inset_y, r-inset_x, b-inset_y),) * 3


# For detailed appliances, use the bare shell for all pieces except the
# designated panel faces. Indices follow native_geometry's leading parts.
vending = ((4, 11, 27, 17), (
    (1, "front", (3, 26, 23, 46)), (2, "front", (25, 26, 30, 46)),
    (3, "front", (2, 48, 29, 59)), (4, "front", (2, 19, 29, 24))))
terminal = ((14, 28, 23, 30), (
    (0, "all", (2, 54, 8, 60)), (1, "all", (3, 55, 8, 59)),
    (2, "top", (11, 27, 28, 30)), (3, "front", (12, 34, 27, 42))))
panels = {
    # The sprite's painted drain is two pixels across. Keep it off the bowl
    # swatch and sample it only on the small circular drain mesh.
    "f_sink": ((4, 24, 12, 27), (
        (0, "top", (9, 12, 13, 17)), (0, "front", (1, 22, 30, 29)),
        ((1, 4), "all", (1, 1, 8, 5)), ((5, 8), "all", (9, 11, 23, 11)),
        ((9, 16), "all", (14, 3, 16, 3)), (17, "all", (15, 14, 16, 15)))),
    "f_bullettrailer_sink": ((5, 28, 11, 35), (
        (0, "top", (11, 18, 13, 22)), (0, "front", (1, 26, 30, 37)),
        ((1, 4), "all", (1, 14, 4, 23)), ((5, 8), "all", (10, 17, 21, 17)),
        ((9, 16), "all", (14, 11, 16, 11)), (17, "all", (15, 20, 16, 21)))),
    "f_bathtub": ((7, 19, 23, 21), (
        (0, "top", (7, 9, 24, 13)), ((1, 4), "top", (7, 7, 24, 7)),
        ((5, 6), "all", (5, 5, 7, 6)))),
    "f_toilet": ((11, 7, 18, 10), (
        (1, "top", (13, 17, 18, 19)), ((2, 5), "all", (12, 15, 18, 15)),
        (6, "front", (9, 6, 21, 11)), (6, "top", (9, 2, 21, 3)))),
    # panel() alternates slabs and projecting pulls. Never paint the drawer
    # image on its pull, or a painted pull underneath a physical one.
    "f_counter": ((3, 24, 28, 28), (
        (0, "top", (1, 1, 30, 16)), (2, "front", (3, 22, 28, 28)),
        (4, "front", (3, 22, 28, 28)), (3, "all", (8, 20, 19, 20)),
        (5, "all", (8, 20, 19, 20)))),
    "f_cupboard": ((4, 24, 9, 27), (
        (6, "top", (1, 1, 30, 16)),)),
    "f_table": ((1, 21, 3, 28), (
        (0, "top", (1, 1, 30, 17)), (0, "front", (1, 18, 30, 19)))),
    "f_desk": ((2, 2, 28, 10), (
        (0, "top", (1, 1, 30, 11)), (0, "front", (12, 12, 27, 13)),
        ((10, 12), "front", (2, 14, 8, 18)))),
    "f_bullettrailer_desk": ((3, 19, 28, 24), (
        (0, "top", (1, 19, 30, 25)), (0, "front", (1, 26, 30, 27)))),
    "f_workbench": ((2, 38, 28, 48), (
        (0, "top", (1, 37, 30, 49)), (0, "front", (1, 50, 30, 51)))),
    "f_pool_table": ((5, 19, 26, 21), (
        (0, "top", (2, 2, 29, 16)), (0, "front", (1, 17, 30, 21)))),
    "f_bed": ((4, 2, 26, 4), (
        (1, "all", (6, 8, 24, 21)), (2, "all", (6, 20, 24, 23)),
        (3, "all", (8, 7, 22, 10)))),
    "f_floor_mattress": ((5, 25, 26, 27), (
        (0, "top", (5, 5, 26, 22)), (1, "all", (9, 6, 22, 10)),
        (2, "all", (6, 19, 25, 22)))),
    "f_chair": ((12, 14, 19, 15), (
        (0, "top", (12, 14, 20, 20)), (7, "front", (12, 9, 20, 12)),
        (8, "front", (12, 7, 20, 8)), (9, "front", (12, 5, 20, 6)))),
    "f_armchair": ((9, 24, 21, 27), (
        (5, "top", (9, 15, 21, 21)), (7, "front", (8, 6, 22, 12)))),
    "f_sofa": ((9, 22, 22, 24), (
        (1, "top", (8, 15, 22, 20)), (2, "front", (8, 6, 22, 13)))),
    "f_dresser": ((3, 27, 28, 35), (
        (12, "top", (1, 26, 30, 36)), ((4, 10), "front", (10, 44, 21, 49)),
        (5, "all", (8, 58, 9, 58)), (8, "all", (8, 52, 9, 52)),
        (11, "all", (8, 46, 9, 46)))),
    "f_wardrobe": ((4, 34, 8, 55), (
        (5, "top", (2, 17, 29, 26)), (6, "front", (2, 30, 8, 60)),
        (7, "all", (9, 43, 9, 48)))),
    "f_locker": ((3, 28, 27, 35), (
        (6, "front", (2, 49, 8, 56)), ((7, 10), "all", (3, 41, 6, 41)))),
    "f_bookcase": ((3, 21, 28, 24), (
        (2, "front", (4, 29, 26, 32)), ((3, 7), "top", (1, 21, 30, 25)))),
    "f_rack": ((6, 19, 25, 22), (
        ((4, 6), "top", (6, 6, 25, 16)), ((4, 6), "front", (5, 24, 26, 25)))),
    "f_filing_cabinet": ((10, 15, 17, 18), (
        (0, "top", (9, 4, 19, 9)),
        *((i, "all", (13, 13, 14, 14)) for i in range(3, 12, 2)))),
    "f_planter": ((5, 23, 22, 24), (
        ((2, 13), "front", (4, 26, 26, 28)), ((14, 17), "all", (2, 21, 2, 28)),
        ((18, 21), "top", (3, 2, 28, 3)))),
    "f_fridge": ((6, 34, 24, 47), (
        (6, "top", (3, 10, 28, 15)), ((3, 5), "top", (6, 20, 24, 20)))),
    "f_woodstove": ((7, 41, 23, 44), (
        (0, "top", (6, 38, 24, 44)), (2, "front", (8, 46, 23, 52)),
        (3, "all", (12, 51, 20, 51)))),
    "f_vending_c": vending, "f_vending_o": vending, "f_vending_reinforced": vending,
    "f_console": terminal, "f_console_broken": terminal,
    "t_atm": ((11, 53, 18, 58), (
        (1, "front", (6, 38, 25, 55)), (2, "top", (5, 6, 26, 15)),
        (3, "front", (6, 20, 25, 34)))),
    "f_pinball_machine": ((12, 0, 20, 1), (
        (0, "top", (12, 8, 20, 21)), (0, "front", (11, 22, 20, 24)),
        ((1, 4), "all", (11, 26, 11, 30)))),
    "f_arcade_machine": ((3, 6, 24, 18), (
        (1, "front", (6, 27, 21, 35)), (2, "front", (2, 21, 25, 26)),
        (3, "top", (3, 46, 16, 47)), (4, "front", (2, 50, 25, 61)),
        (8, "all", (4, 43, 4, 43)), ((9, 11), "all", (13, 44, 14, 44)))),
    "f_piano": ((4, 8, 27, 11), (
        (1, "top", (5, 21, 27, 22)), (0, "front", (3, 13, 28, 19)))),
    "f_oven": ((12, 35, 18, 47), (
        (1, "top", (1, 33, 30, 49)), (2, "front", (2, 55, 29, 61)),
        (3, "front", (1, 28, 30, 31)), ((5, 7), "all", (6, 53, 24, 53)),
        (12, "front", (4, 56, 27, 60)), (13, "all", (6, 53, 24, 53)))),
    "f_washer": ((4, 51, 26, 59), (
        (1, "top", (1, 32, 30, 49)), (2, "front", (1, 50, 30, 61)),
        (3, "front", (1, 28, 30, 31)))),
    "f_dryer": ((1, 51, 5, 59), (
        (1, "top", (1, 32, 30, 49)), (2, "front", (1, 50, 30, 61)),
        (3, "front", (1, 28, 30, 31)))),
    "f_dishwasher": ((5, 53, 25, 59), (
        (1, "top", (4, 32, 26, 44)), (2, "front", (4, 51, 26, 61)),
        (3, "front", (4, 46, 26, 48)), ((5, 7), "all", (10, 49, 20, 49)))),
    "f_shower": ((6, 51, 23, 56), (
        (0, "top", (5, 38, 26, 59)), (5, "front", (3, 8, 28, 35)))),
}


# A lid, inset drawer or illuminated face belongs only on its physical part.
# Coordinates include both endpoints. The last three lamps are bottom to top.
safe_door = ((16, 22, 22, 25), (
    (0, "top", (10, 10, 21, 11)), (2, "front", (15, 14, 23, 25)),
    (3, "all", (18, 18, 20, 19))))
display = ((2, 4, 11, 11), (
    (5, "top", (2, 2, 29, 12)), (6, "front", (2, 2, 29, 13))))
pump = ((10, 46, 17, 52), (
    (1, "front", (7, 44, 18, 56)), (2, "top", (9, 28, 16, 32)),
    (3, "front", (8, 36, 17, 42))))
panels.update({
    "f_safe_c": safe_door, "f_safe_l": safe_door,
    "f_displaycase": display, "f_displaycase_b": display,
    "f_chest": ((6, 23, 11, 28), (
        (3, "front", (2, 19, 25, 29)), (9, "top", (2, 7, 25, 17)),
        ((5, 8), "top", (6, 16, 19, 17)))),
    "f_foot_locker": ((5, 22, 11, 24), (
        (3, "front", (3, 18, 26, 25)), (9, "top", (3, 8, 26, 15)))),
    "f_crate_c": ((4, 50, 16, 58), (
        (3, "front", (1, 49, 30, 60)), (9, "top", (1, 19, 30, 41)))),
    "f_crate_o": ((4, 50, 16, 58), (
        (3, "front", (1, 49, 30, 60)), (0, "top", (4, 33, 27, 40)))),
    "f_metal_crate_c": ((5, 6, 8, 12), (
        (3, "front", (3, 18, 23, 30)), (9, "top", (3, 2, 23, 15)))),
    "f_metal_crate_o": ((5, 20, 8, 26), (
        (3, "front", (3, 18, 23, 30)), (0, "top", (4, 4, 22, 14)))),
    "f_glass_fridge": ((4, 20, 15, 24), (
        (3, "front", (1, 30, 30, 55)), ((5, 8), "top", (1, 17, 30, 24)),
        (9, "top", (4, 31, 13, 37)))),
    "f_fireman_cabinet": ((4, 8, 5, 28), (
        (5, "top", (5, 6, 22, 7)), (6, "front", (6, 9, 21, 29)))),
    "f_traffic_light": ((15, 24, 16, 40), (
        (1, "all", (14, 12, 14, 20)), (2, "all", (15, 19, 16, 20)),
        (3, "all", (15, 16, 16, 17)), (4, "all", (15, 13, 16, 14)))),
    "f_street_light": ((15, 23, 16, 39), (
        (0, "all", (14, 43, 17, 47)), (3, "all", (13, 10, 18, 13)),
        (4, "all", (14, 14, 17, 15)))),
    "f_utility_pole": ((8, 27, 10, 35), (
        ((2, 3), "all", (8, 16, 11, 17)),)),
    "f_mailbox": ((15, 13, 16, 23), (
        (1, "all", (14, 3, 17, 6)), (1, "front", (13, 7, 18, 10)))),
    "f_sign": ((6, 18, 7, 25), ((1, "front", (4, 7, 26, 12)),)),
    "f_autoclave": ((11, 7, 20, 11), (
        (1, "top", (10, 6, 21, 11)), (2, "front", (10, 16, 21, 27)),
        (3, "front", (10, 13, 21, 15)))),
    "f_air_conditioner": ((4, 2, 23, 7), (
        (0, "top", (1, 1, 30, 8)), (2, "front", (1, 10, 30, 30)))),
    "f_entertainment_center": ((5, 3, 23, 9), (
        (7, "top", (1, 1, 30, 12)), (9, "front", (2, 20, 14, 28)),
        (11, "front", (17, 20, 29, 28)), (10, "all", (12, 22, 12, 24)),
        (12, "all", (19, 22, 19, 24)))),
    "f_fireplace": ((1, 39, 5, 54), (
        (3, "front", (7, 42, 24, 57)), (4, "all", (3, 28, 28, 33)))),
    "f_speaker_cabinet": ((1, 8, 12, 11), (
        (0, "front", (1, 19, 14, 30)), (5, "front", (4, 12, 11, 18)))),
    "f_scan_bed": ((11, 14, 20, 17), (
        ((1, 2), "all", (11, 21, 20, 47)), (3, "all", (11, 56, 20, 60)))),
    "f_deckchair": ((5, 26, 6, 51), (
        (0, "top", (9, 37, 21, 52)), ((7, 9), "front", (9, 23, 21, 34)))),
    "t_gas_pump": pump,
})


def extract(name, im):
    if name in panels:
        tall = {"f_bullettrailer_sink", "f_oven", "f_dishwasher", "f_washer", "f_dryer",
                "f_arcade_machine", "f_shower", "f_dresser", "f_locker", "f_bookcase", "f_workbench",
                "f_bullettrailer_desk", "f_fridge", "f_wardrobe", "f_woodstove",
                "f_console", "f_console_broken", "t_atm", "f_crate_c", "f_crate_o", "f_glass_fridge",
                "f_traffic_light", "f_street_light", "f_utility_pole", "f_fireplace", "f_scan_bed",
                "f_deckchair", "t_gas_pump"}
        height = 64 if name in tall or name.startswith("f_vending_") else 32
        assert im.size == (32, 48 if name == "f_fireman_cabinet" else height), name
        return (panels[name][0],) * 3
    # UltiCa flat tabletop, terracotta and planter boards have distinct seams.
    if im.size == (32,32):
        if name.split("_season_")[0] in ("f_indoor_plant", "f_indoor_plant_y"):
            return ((14,22,18,23), (14,23,18,26), (14,24,18,26))
    if name.split("_season_")[0] in {"t_dirt", "t_floor", "t_wall", "t_concrete", "t_metal_floor",
                "t_rock_floor", "t_rock", "t_shrub"} and im.size == (32, 32):
        if im.getchannel("A").getextrema()[0] >= 220:
            return ((1, 1, 30, 30),) * 3
    return interior(im)


def atlas_safe(rect, im):
    # A 64px sprite is downsampled to the 60px interior of a 3D atlas slot.
    # A boundary pixel skipped by nearest sampling can expose its transparent
    # neighbour. Pull the boundary inward only where that actually happens.
    def source(pixel, size):
        span = max(1, size * 60 // max(im.size))
        sample = (2 * pixel + 1) * span // (2 * size)
        return (2 * sample + 1) * size // (2 * span)

    def opaque(bounds):
        left, top, right, bottom = bounds
        return all(im.getpixel((x, y))[3] >= 220
                   for y in range(top, bottom+1) for x in range(left, right+1))

    left, top, right, bottom = rect
    assert 0 <= left <= right < im.width and 0 <= top <= bottom < im.height
    assert opaque(rect), rect
    bounds = (source(left, im.width), source(top, im.height),
              source(right, im.width), source(bottom, im.height))
    if opaque(bounds):
        return rect
    assert left < right or top < bottom, (rect, bounds)
    result = (left + (bounds[0] < left), top + (bounds[1] < top),
              right - (bounds[2] > right), bottom - (bounds[3] > bottom))
    assert result != rect, (rect, bounds)
    return atlas_safe(result, im)


def generate():
    tables = []
    for folder in names:
        table = {}
        # The shared foreground for these two sprites is a floating key.
        for name, im in pack(root / "gfx" / folder, {"f_displaycase", "f_safe_l"}):
            patches = extract(name, im)
            if patches:
                detail = panels.get(name, (None, ()))[1]
                assert len(detail) <= 6
                patches = tuple(atlas_safe(rect, im) for rect in patches)
                detail = tuple((part, face, atlas_safe(rect, im)) for part, face, rect in detail)
                table[name] = (im.width, im.height, patches, detail)
        tables.append(table)
    write_tables(tables, "fp3d_native_surfaces.inc")


def write_tables(tables, filename, first_bit=0):
    # No duplicated geometry or atlas coordinates across the three packs.
    lines = ["// Generated by tools/generate_fp3d_surfaces.py. Coordinates in native sprite pixels."]
    for name in sorted(set().union(*tables)):
        unique = {}
        for bit, table in enumerate(tables):
            if name in table:
                key = table[name]
                unique[key] = unique.get(key, 0) | (1 << (first_bit + bit))
        for (width, height, faces, detail), mask in unique.items():
            rects = ", ".join("{ " + ", ".join(map(str, rect)) + " }" for rect in faces)
            if detail:
                if len(detail) > 16:
                    raise ValueError((name, "too many face overrides", len(detail)))
                entries = []
                for part, face, rect in detail:
                    first, last = part if isinstance(part, tuple) else (part, part)
                    assert 0 <= first <= last and face in ("all", "top", "front")
                    entries.append("{ %d, %d, face_target::%s, { %s } }" %
                                   (first, last, face, ", ".join(map(str, rect))))
                rects += ", { " + ", ".join(entries) + " }"
            lines.append(f'{{ "{name}", {mask}, {width}, {height}, {rects} }},')
    path = src / filename
    content = ("\n".join(lines)+"\n").encode()
    if not path.exists() or path.read_bytes().replace(b"\r\n", b"\n") != content:
        path.write_bytes(content)
    print("Face sets per pack", list(map(len,tables)), "stored", len(lines)-1)


if __name__ == "__main__":
    generate()
    if len(sys.argv) == 2:
        from fp3d_undead_faces import collect
        from fp3d_undead_models import write_layouts
        write_tables([collect(pack(Path(sys.argv[1])), interior, atlas_safe)],
                     "fp3d_undead_surfaces.inc", 3)
        write_layouts(src / "fp3d_undead_models.inc")
