#!/usr/bin/env python3
"""Checks that the bundled Fusion Pixel UI fonts have every character the catalogs use.

Each language is drawn with its own subset (zh-Hans, ja, ko) or the Latin one, so a translation using a
character its subset lacks shows up as a blank. After changing a catalog, run scripts/subset-ui-fonts.py
(see third_party/fusion-pixel/README.md); a character upstream Fusion Pixel doesn't have at all needs a
different one in the translation."""
import sys
from pathlib import Path

from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parents[1]
LOCALES = ROOT / "resources/locales"
FONTS = ROOT / "third_party/fusion-pixel"
CJK = ("zh-Hans", "ja", "ko")


def strings(path, keyword):
    """(line, text) of every msgid or msgstr (keyword), with its continuation lines."""
    current = False
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if line.startswith(keyword):
            current = True
            line = line.split(" ", 1)[1] if " " in line else ""
        elif not line.startswith('"'):
            current = False
            continue
        if current:
            yield number, line


def needed(text):
    return {c for c in text if ord(c) > 127 and c.isprintable()}


def main():
    # A Windows console defaults to a legacy code page (cp1252), where printing the missing CJK
    # characters raises UnicodeEncodeError before any of the message is shown. The catalogs are
    # UTF-8, so print as UTF-8; a console that still cannot draw a character gets its escape.
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
    cmaps = {face: set(TTFont(FONTS / f"OpenHousePixel-{face}.ttf").getBestCmap())
             for face in (*CJK, "latin")}
    missing = []

    def check(face, path, number, text):
        for c in sorted(needed(text)):
            if ord(c) not in cmaps[face]:
                missing.append(f"{path.relative_to(ROOT)}:{number}: '{c}' (U+{ord(c):04X}) not in OpenHousePixel-{face}.ttf")

    # The English source text is shown in every language until it's translated.
    for pot in sorted(LOCALES.glob("*.pot")):
        for number, text in strings(pot, "msgid"):
            for face in cmaps:
                check(face, pot, number, text)
    for directory in sorted(d for d in LOCALES.iterdir() if d.is_dir()):
        face = directory.name if directory.name in CJK else "latin"
        for po in sorted(directory.glob("*.po")):
            for number, text in strings(po, "msgstr"):
                # (the header too: its X-Language-Name is the picker's name, drawn in this subset)
                check(face, po, number, text)
    for line in missing:
        print(line)
    if missing:
        print(f"{len(missing)} missing: run scripts/subset-ui-fonts.py, or use another character", file=sys.stderr)
        return 1
    print("UI fonts cover every catalog")
    return 0


if __name__ == "__main__":
    sys.exit(main())
