#!/usr/bin/env python3
"""Flag hard-coded visible Chinese in the Modern Mode bilingual menu sources."""
import re
from pathlib import Path

SRC = Path(__file__).resolve().parents[2] / "src"
FILES = (
    "fp3d_abilities.cpp", "fp3d_bestiary.h", "fp3d_compositor.cpp", "fp3d_construction.cpp",
    "fp3d_crafting.cpp", "fp3d_dialogue.cpp", "fp3d_hud.cpp", "fp3d_input.cpp",
    "fp3d_inventory.cpp", "fp3d_journal.cpp", "fp3d_map.cpp", "fp3d_map.h",
    "fp3d_modern_ui.cpp", "fp3d_quick_menu.cpp", "fp3d_save_preview.cpp",
    "fp3d_shaderpacks.cpp", "fp3d_trade.cpp",
)
STRING = r'"(?:[^"\\\r\n]|\\.)*"'
TOKEN = re.compile(r"//[^\r\n]*|/\*[\s\S]*?\*/|" + STRING + r"|'(?:[^'\\\r\n]|\\.)*'")
PAIR = re.compile(r"fp3d_ui::text\(\s*(" + STRING + r")\s*,\s*(" + STRING + r")\s*\)")
HAN = re.compile(r"[\u3400-\u9fff]")
FORMAT = re.compile(r"%(?:%|[-+#.\d]*[lzhjLt]*[dfsui](?![A-Za-z]))")


def main():
    issues = []
    count = 0
    for name in FILES:
        text = (SRC / name).read_text(encoding="utf-8")
        translated = {}
        for m in PAIR.finditer(text):
            english, chinese = m.groups()
            translated[m.start(2)] = (english, chinese)
        for m in TOKEN.finditer(text):
            literal = m.group()
            if not literal.startswith('"') or literal.startswith('"##') or not HAN.search(literal):
                continue
            if name == "fp3d_compositor.cpp" and literal == '"大肥鱼/大肥鱼.pmx"':
                continue  # Named model fixture path, not UI text.
            pair = translated.get(m.start())
            if not pair:
                issues.append((name, text.count("\n", 0, m.start()) + 1, "untranslated", literal))
                continue
            english, chinese = pair
            count += 1
            if HAN.search(english) or english.count(r"\0") != chinese.count(r"\0") or (
                    FORMAT.findall(english) != FORMAT.findall(chinese)):
                issues.append((name, text.count("\n", 0, m.start()) + 1, "invalid pair", english))
    for name, line, kind, literal in issues:
        print(f"{name}:{line}: {kind}: {literal}")
    print(f"{count} bilingual literals checked across {len(FILES)} files.")
    return bool(issues)


if __name__ == "__main__":
    raise SystemExit(main())

