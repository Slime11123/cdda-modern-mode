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
    "fp3d_shaderpacks.cpp", "fp3d_trade.cpp", "fp3d_interaction.cpp", "fp3d_entry.cpp",
    "fp3d_npc_dialogue.cpp", "game.cpp", "sdltiles.cpp", "main_menu.cpp", "options.cpp",
)
STRING = r'"(?:[^"\\\r\n]|\\.)*"'
TOKEN = re.compile(r"//[^\r\n]*|/\*[\s\S]*?\*/|" + STRING + r"|'(?:[^'\\\r\n]|\\.)*'")
STRINGS = STRING + r"(?:\s*" + STRING + r")*"
PAIR = re.compile(r"(?:fp3d_ui::text|modern_option_text)\(\s*(" + STRINGS + r")\s*,\s*(" + STRINGS + r")\s*\)")
HAN = re.compile(r"[\u3400-\u9fff]")
FORMAT = re.compile(r"%(?:%|[-+#.\d]*[lzhjLt]*[dfsui](?![A-Za-z]))")


def main():
    issues = []
    count = 0
    for name in FILES:
        text = (SRC / name).read_text(encoding="utf-8")
        if name == "game.cpp":
            # Legacy game strings use gettext; check only the modern death window.
            start = text.index("class modern_death_window")
            end = text.index("} // namespace", start)
            text = "\n" * text.count("\n", 0, start) + text[start:end]
            if re.search(r'\b_\(\s*"', text):
                issues.append((name, 0, "modern death label needs bilingual fallback", ""))
        translated = {}
        for m in PAIR.finditer(text):
            english, chinese = (
                "".join(part.group()[1:-1] for part in re.finditer(STRING, group))
                for group in m.groups()
            )
            count += bool(HAN.search(chinese))
            if HAN.search(english) or english.count(r"\0") != chinese.count(r"\0") or (
                    FORMAT.findall(english) != FORMAT.findall(chinese)):
                issues.append((name, text.count("\n", 0, m.start()) + 1, "invalid pair", english))
            for part in re.finditer(STRING, m.group(2)):
                translated[m.start(2) + part.start()] = True
        for m in TOKEN.finditer(text):
            literal = m.group()
            if not literal.startswith('"') or literal.startswith('"##') or not HAN.search(literal):
                continue
            if name == "fp3d_compositor.cpp" and literal == '"大肥鱼/大肥鱼.pmx"':
                continue  # Named model fixture path, not UI text.
            # Native language names are intentionally shown as endonyms.
            if name == "options.cpp" and re.search(r'R"\([^\r\n]*$', text[text.rfind("\n", 0, m.start()):m.start()] + '"('):
                continue
            # The two HUD option labels append the matching localized panel name.
            if name == "options.cpp" and literal in {'"现代 UI 大小："', '"显示现代 UI："'}:
                continue
            if m.start() not in translated:
                issues.append((name, text.count("\n", 0, m.start()) + 1, "untranslated", literal))
    for name, line, kind, literal in issues:
        print(f"{name}:{line}: {kind}: {literal}")
    print(f"{count} bilingual literals checked across {len(FILES)} files.")
    return bool(issues)


if __name__ == "__main__":
    raise SystemExit(main())

