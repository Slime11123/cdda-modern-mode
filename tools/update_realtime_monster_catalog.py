"""Generate the realtime ability allowset from the frozen, matching base-game CSV and HTML report."""
import argparse
import csv
import hashlib
import json
import re
from pathlib import Path

COLUMNS = (14, 15, 16, 18, 20, 21, 24, 22, 33, 25, 27, 29, 30, 34, 32, 28, 19)
CSV = "4ac77725751e5ae185f1d7d1d2d0d9ea7009ce7905c8e6f912d0efe7b93af0ec"
HTML = "b835ea22ad55893a15d34aac6292457ccf0282e8fb8154e646fc4ca561d4d1c3"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path)
    parser.add_argument("html", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    for file, expected in [(args.csv, CSV), (args.html, HTML)]:
        if hashlib.sha256(file.read_bytes()).hexdigest() != expected:
            parser.error(f"not the audited report: {file.name}")
    with args.csv.open(encoding="utf-8-sig", newline="") as source:
        header, *rows = csv.reader(source)
    match = re.search(r"<script id=data type=application/json>(.*?)</script>",
                      args.html.read_text(encoding="utf-8-sig"), re.S)
    if not match:
        parser.error("missing catalog records")
    catalog = json.loads(match.group(1))
    by_id = {entry["id"]: entry for entry in catalog["rows"]}
    columns = {value[0]: key for key, value in catalog["T"].items()}
    if len(rows) != 1123 or len(by_id) != 1123 or {row[2] for row in rows} != by_id.keys():
        parser.error("mismatched authored monster IDs")
    lines = ["// Generated from the frozen base-game report; see tools/update_realtime_monster_catalog.py.",
             f"// CSV SHA-256: {CSV}",
             "// Bits: pull, drag, leap, lunge, vehicle, heavy bash, crowd push, death blast, splash, group bash, lash, impale, sap, shock, thrown, slam, fling.",
             "// This is an allowset, never an attack list; runtime still validates the original action."]
    counts = [0] * len(COLUMNS)
    excluded = 0
    for row in sorted(rows, key=lambda row: row[2]):
        name = row[2]
        entry = by_id[name]
        if entry["ex"]:
            excluded += 1
            continue
        if not re.fullmatch(r"[a-zA-Z0-9_]+", name):
            parser.error(f"invalid native id: {name!r}")
        bits = 0
        for bit, col in enumerate(COLUMNS):
            if row[col] != entry["tags"].get(columns[header[col]], ""):
                parser.error(f"capability mismatch between reports: {name}, {header[col]}")
            if row[col]:
                bits |= 1 << bit
                counts[bit] += 1
        if bits:
            lines.append(f'{{ "{name}", 0x{bits:03x} }},')
    if excluded != 14:
        parser.error(f"expected 14 excluded test/placeholder entities, got {excluded}")
    out = "\n".join(lines) + "\n"
    if args.check:
        if args.output.read_text(encoding="utf-8") != out:
            parser.error("generated scope differs")
    else:
        args.output.write_text(out, encoding="utf-8", newline="\n")
    print(f"{len(lines) - 4} allowset rows; excluded {excluded}; ability counts: {counts}")


if __name__ == "__main__":
    main()
