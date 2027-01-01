"""Generate a small equip-time mesh recipe table. Optional UDP audit uses IDs only.

Run from the source checkout with python tools/fp3d_melee_catalog.py.
Pass --udp PATH/TO/tile_config.json --audit PATH.csv to verify tile coverage.
No atlas, image data or downloaded meshes are embedded.
"""
import argparse
import csv
import json
import re
from collections import Counter
from functools import lru_cache
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / "src/fp3d_melee_catalog.inc"
# Items with dedicated models in fp3d_held_tools.h take precedence.
TOOLS = set("""hammer hammer_bronze makeshift_hammer primitive_hammer hammer_sledge
hammer_sledge_short hammer_sledge_engineer hammer_sledge_heavy wrench wrench_large
wrench_small wrench_48 lug_wrench socket_wrench_set heavy_crowbar makeshift_crowbar
crowbar halligan exodii_prybar nail_puller_bronze""".split())
# Improvised and powered weapons outside the melee JSON and martial art groups.
EXTRA = set("""knife_cleaver blade_scythe bio_scalpel battle_torch battletorch
battletorch_lit battletorch_done firekatana_on firekatana_off zweifire_on zweifire_off
afs_energy_saber_off afs_energy_saber_on afs_hydraulic_gauntlet
afs_murdersaw afs_murdersaw_on afs_power_cutter afs_power_cutter_on
exosuit_power_cutter exosuit_power_cutter_on eshaper_shovel shovel_snow_plastic
gloves_claws stonefist flaming_fist flaming_fist_plus_one flaming_fist_plus_two
inventor_electric_fist inventor_electric_fist_act reciprocating_saw
shovel shovel_snow primitive_shovel digging_stick e_tool pike_pole ny_hook EOD_hotstick
wood_beam 2x4 stick_long log claw_bar heavy_flashlight heavy_flashlight_on
torch torch_lit torch_done rake rake_plastic chain rebar brick fire_brick adobe_brick
pan steel_pan copper_pan aluminum_pan rolling_pin inter_bayonet inter_bayonet_folded
pistol_bayonet rock rock_large flint rock_flaking hand_axe makeshift_axe bronze_axe
primitive_axe primitive_adze jackhammer elec_jackhammer boltcutters carver_off carver_on
lawn_dart weighted_dart throwing_stick bolas trimmer_off trimmer_on circsaw_on
circsaw_off saw saw_bronze hacksaw bow_saw fishspear c_fishspear m_fishspear
chainsaw_off chainsaw_on polesaw_on polesaw_off elec_chainsaw_off elec_chainsaw_on
elec_chainsaw_cord_off elec_chainsaw_cord_on meat_cleaver dreamforged_halligan
dreamforged_e_tool knife_meat_cleaver_plus_one knife_meat_cleaver_plus_two
dreamforged_knuckle dreamforged_knuckle_berserk""".split())


def read_items():
    items, paths, removed = {}, {}, set()
    for source in ("json", "mods"):
        for path in sorted((ROOT / "data" / source).rglob("*.json")):
            if "obsolet" in str(path) or "TEST_DATA" in path.parts:
                continue
            content = path.read_bytes()
            if b'"ITEM"' not in content and b'"MIGRATION"' not in content:
                continue
            batch = json.loads(content)
            for record in batch if isinstance(batch, list) else [batch]:
                if not isinstance(record, dict):
                    continue
                if source == "json" and record.get("type") == "MIGRATION":
                    ids = record.get("id", [])
                    removed.update([ids] if isinstance(ids, str) else ids)
                key = record.get("id", record.get("abstract"))
                if record.get("type") != "ITEM" or not isinstance(key, str):
                    continue
                if source == "mods" and key in items:
                    continue
                items[key] = record
                paths[key] = path.relative_to(ROOT / "data").as_posix()
    return items, paths, removed


def number(value):
    units = {"cm": 10, "mm": 1, "m": 1000, "g": 1, "kg": 1000, "mg": .001}
    if isinstance(value, (int, float)):
        return value
    return sum(float(v) * units[u] for v, u in
               re.findall(r"(-?[\d.]+)\s*(cm|mm|mg|kg|g|m)\b", value))


def resolve(items):
    @lru_cache(None)
    def inherited(key):
        raw = items[key]
        parent = raw.get("copy-from")
        base = inherited(parent) if parent in items and parent != key else {}
        result = {**base, **raw}
        for field in ("subtypes", "flags", "weapon_category"):
            values = set(result.get(field, []))
            values.update(raw.get("extend", {}).get(field, []))
            values.difference_update(raw.get("delete", {}).get(field, []))
            result[field] = values
        for field in ("longest_side", "weight"):
            value = number(result.get(field, 0))
            value *= raw.get("proportional", {}).get(field, 1)
            value += number(raw.get("relative", {}).get(field, 0))
            result[field] = value
        return result
    return inherited


# Most specific silhouette first. Material, blade shape, length and grip
# remain independent so a forged variant does not lose its parent's profile.
FORMS = {
    "chainsaw": "chainsaw|polesaw|murdersaw|combatsaw",
    "saw": "circsaw|bow_saw|hacksaw|^saw|carver_|trimmer_|power_cutter|reciprocating_saw",
    "knuckle": "knuckle|cestus|gloves_studded|gauntlet|punch_dagger|stonefist|_fist",
    "claw": "claw[s_]|bagh_nakha|pincer|talons",
    "whip": "whip|bolas", "flail": "flail|rock_sock|^chain$",
    "fist": "tazer|blackjack|makeshift_sap|rock$|rock_large|rock_flaking|^flint|brick",
    "fork": "trident|pitchfork|carving_fork|(^|_)fork$|spork|fishspear|rake",
    "halberd": "halberd|poleaxe|^ji$",
    "polehammer": "polehammer|lucern|pike_pole|ny_hook",
    "poleblade": "naginata|glaive|scythe_war|nagamaki|lajatang|aztec_spear",
    "scythe": "scythe|sickle|karambit",
    "spear": "spear|^qiang|_qiang|javelin|^pike|_pike|pointy_stick|sharpened_pipe|pointed_rebar|sharp_rebar|dart",
    "axe": "battleaxe|handaxe|_ax$|_ax_plus|_axe|^ax|hatchet|brush_axe|primitive_adze",
    "pick": "pickaxe|iceaxe|hoe$|hoe_|grip_hook",
    "hammer": "hammer|pulverizer|mjolnir|homewrecker|sledge",
    "shovel": "shovel|digger|e_tool$",
    "broom": "broom|^mop", "pan": "(^|_)pan$",
    "sport": "hockey|golf|crutches",
    "lamp": "torch|flashlight|energy_saber_off",
    "staff": "staff|^bo$|^pool_cue|pole$|spear_shaft|long_pole|stick_long|cane$|hollow_cane|umbrella",
    "tonfa": "tonfa|pr24", "macuahuitl": "macuahuitl|aztec_sword",
    "board": "nailboard|^2x4|wood_beam|sword_nail",
    "bat": "baseball|^bat$|^bat_|_bat$|wirebat|boltbat|nailbat|kanabo|bowling_pin|rolling_pin",
    "mace": "mace|morningstar|shillelagh",
    "baton": "cudgel|club|baton|pipe$|^stick$|^rebar|_bar$|prybar|crowbar|halligan|_cue",
    "shears": "scissors|shears|boltcutters",
    "awl": "awl_|screwdriver|^spike$|chopsticks|letter_opener|scalpel|sting$|fang|toothbrush",
    "cleaver": "cleaver|knife_huge",
    "kukri": "kukri|khopesh|falx|kirpan",
    "machete": "machete|megachette",
    "katana": "katana|nodachi|bokken|wakizashi|tanto|tsurugi",
    "sabre": "scimitar|sabre|kilij|talwar|cutlass|kriegsmesser|^dao$",
    "rapier": "rapier|estoc|foil|epee|fencing",
    "greatsword": "zweihander|zweifire|zwei_|sword_wood_large",
    "sword": "sword|jian|gladius|energy_saber|^gram$|laevateinn",
    "kris": "kris", "dagger": "dagger|baselard|stiletto",
    "knife": "knife|shiv|switchblade|bayonet|shard|boxcutter|blade|multitool|scraper|xacto",
}
FORMS = [(shape, re.compile(pattern)) for shape, pattern in FORMS.items()]


def form(key, categories):
    name = key.lower()
    if "sword" in name and name.endswith("_large"):
        return "greatsword"
    if name in ("log", "throwing_stick"):
        return "baton"
    if name.endswith("spear_shaft") or name in ("eod_hotstick", "digging_stick") or "wizard_cane" in name:
        return "staff"
    if "sword_cane" in name:
        return "rapier"
    if "pickaxe" in name or "iceaxe" in name:
        return "pick"
    if name == "claw_bar":
        return "baton"
    if name == "knife_cleaver" or "meat_cleaver" in name:
        return "cleaver"
    for shape, pattern in FORMS:
        if pattern.search(name):
            return shape
    for cat, shape in (("CLAWS", "claw"), ("SHIVS", "awl"), ("KNIVES", "knife"),
                       ("SPEARS", "spear"), ("POLEARMS", "poleblade"), ("HOOKING_WEAPONRY", "pick"),
                       ("GREAT_AXES", "axe"), ("HAND_AXES", "axe"), ("GREAT_HAMMERS", "hammer"),
                       ("MACES", "mace"), ("QUARTERSTAVES", "staff"), ("BATONS", "baton"),
                       ("WHIPS", "whip"), ("BIONIC_WEAPONRY", "claw"), ("FENCING_WEAPONRY", "rapier")):
        if cat in categories:
            return shape
    if any("SWORD" in c for c in categories):
        return "sword"
    raise ValueError(key)


def recipe(k, item):
    shape = form(k, item["weapon_category"])
    materials = {v.get("type") if isinstance(v, dict) else v for v in item.get("material", [])}
    metal = 0xa5b1bf
    for token, color in [("lc_steel", 0x858f98), ("mc_steel", 0xaab7c3), ("hc_steel", 0x8799af),
                         ("ch_steel", 0x757e8f), ("qt_steel", 0x9bb4c7), ("budget_steel", 0x777d82),
                         ("iron", 0x706e6b), ("bronze", 0xc08b49), ("copper", 0xbc6840),
                         ("brass", 0xd7a947), ("glass", 0x8dbec1), ("stone", 0x746c65),
                         ("bone", 0xddcfaf), ("aluminum", 0xc6cdd0), ("silver", 0xdde6f0)]:
        if token in materials or token in k:
            metal = color
    if materials == {"wood"} or "bokken" in k or "sword_wood" in k:
        metal = 0xb87b41
    if "jade" in k:
        metal = 0x53a38b
    if "diamond" in k:
        metal = 0x439fba
    if "inferior" in k or "makeshift" in k:
        metal = 0x827871
    if "fake" in k:
        metal = 0x929fa7
    wood = 0x995930 if "wood" in materials else 0x475363
    if "plastic" in materials:
        wood = 0x303947
    if k == "bat_nerf":
        metal, wood = 0xf07f2a, 0x2968ac
    if k == "bat_metal" or k.startswith("bat_metal_"):
        wood = 0x9dafbf
    if "qt_" in k:
        wood = 0x503731
    trim = 0xc5934d
    if any(x in k for x in ("_fake", "pipe", "makeshift", "crude", "wood", "primitive")):
        trim = 0x6d717b
    if "fire" in k or "torch" in k or "flaming" in k:
        wood, trim = 0xa93623, 0xf5aa33
        if k.endswith(("_lit", "_on")) or "flaming" in k:
            metal = 0xff7326
    if "shock" in k or "energy" in k or "tazer" in k or "electric_fist" in k:
        trim, wood = 0x48d4e6, 0x252f43
    if "dreamforged" in k or "mithril" in k:
        metal, trim = 0x8ccbd5, 0xe1cd89
    if "plus_" in k or "judgement" in k:
        trim = 0x6dd3c7 if "one" in k else 0xba8bef
    defaults = {"knife": 255, "awl": 194, "fist": 160, "knuckle": 128, "claw": 195,
                "poleblade": 1900, "spear": 1700, "staff": 1650, "whip": 1100,
                "shears": 190, "dagger": 335, "baton": 520, "lamp": 350}
    size = round(item["longest_side"]) or defaults.get(shape, 850)
    two = "ALWAYS_TWOHAND" in item["flags"] or int(item["weight"] / 113) > 32
    return shape, max(90, min(size, 4000)), metal, wood, trim, two


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--udp", type=Path)
    cli.add_argument("--audit", type=Path)
    cli.add_argument("--check", action="store_true")
    args = cli.parse_args()
    items, paths, removed = read_items()
    resolve_item = resolve(items)
    tiles = set()
    if args.udp:
        for sheet in json.loads(args.udp.read_bytes())["tiles-new"]:
            for t in sheet.get("tiles", []):
                if "fg" in t:
                    tiles.update([t["id"]] if isinstance(t["id"], str) else t["id"])

    def match(key):
        seen, queue = set(), [key]
        while queue:
            k = queue.pop(0)
            if k in seen:
                continue
            seen.add(k)
            for name in (k, "overlay_wielded_" + k, "overlay_wielded_worn_" + k):
                if name in tiles:
                    return name
            for field in ("looks_like", "copy-from"):
                alias = items.get(k, {}).get(field)
                if alias:
                    queue.append(alias)
        return ""

    table = ["// Generated with tools/fp3d_melee_catalog.py. Dimensions in mm.",
             "// ID, form, length, material, shaft, detail, default two-hand pose at STR 8"]
    rows = []
    for key in sorted(items):
        if key in removed or "id" not in items[key]:
            continue
        it = resolve_item(key)
        if "GUN" in it["subtypes"] or "PSEUDO" in it["flags"]:
            continue
        path = paths[key]
        if "/melee/" in path:
            group = "melee"
        elif it["weapon_category"] and "TEST_CAT1" not in it["weapon_category"]:
            group = "category"
        elif key in EXTRA or key in TOOLS:
            group = "improvised"
        else:
            continue
        if key in TOOLS:
            style = "existing"
            size = round(it["longest_side"])
            two = "ALWAYS_TWOHAND" in it["flags"] or int(it["weight"] / 113) > 32
        else:
            style, size, head, shaft, trim, two = recipe(key, it)
            table.append(f'    {{ "{key}", form::{style}, {size}, 0x{head:06x}, 0x{shaft:06x}, '
                         f'0x{trim:06x}, {str(two).lower()} }},')
        sprite = match(key)
        kind = "direct" if key == sprite else "alias" if sprite else "none"
        rows.append([key, group, style, size, 2 if two else 1, kind, sprite, path])
    content = "\n".join(table) + "\n"
    if args.check:
        if OUTPUT.read_text(encoding="utf-8") != content:
            raise SystemExit("Outdated melee table")
    else:
        OUTPUT.write_text(content, encoding="utf-8", newline="\n")
    if args.audit:
        with args.audit.open("w", encoding="utf-8-sig", newline="") as f:
            writer = csv.writer(f)
            writer.writerow(["id", "group", "model", "mm", "hands_str8", "match", "udp_id", "source"])
            writer.writerows(rows)
    print(len(rows), "items,", len(table) - 2, "recipes")
    print(Counter((r[1], r[5]) for r in rows))
    print(Counter(r[2] for r in rows))


if __name__ == "__main__":
    main()
