#!/usr/bin/env python3
"""Guard the flat, typed game-to-engine ABI against silent growth."""
from pathlib import Path
import re
import sys

header = Path(__file__).resolve().parents[1] / "server/game.h"
source = re.sub(r"/\*.*?\*/|//[^\n]*", "", header.read_text(), flags=re.S)
body = re.search(r"\bstruct game_import\s*\{(.*?)\n\};", source, re.S)
if not body:
    sys.exit("game-import-audit: game_import declaration not found")

entries = []
for decl in body[1].split(";"):
    decl = decl.strip()
    if not decl:
        continue
    field = re.search(r"\(\*([A-Za-z_]\w*)\)\s*\(", decl)
    if not field or "#" in decl or "{" in decl:
        sys.exit(f"game-import-audit: expected a flat typed callback: {decl}")
    entries.append(field[1])

forbidden = {"MenuAction", "QueueMovie", "QueueModelCinematic", "LoadingFrame",
             "SaveLocalClientState"}
wrong = forbidden.intersection(entries)
if wrong or len(entries) > 30:
    sys.exit(f"game-import-audit: {len(entries)}/30 callbacks; "
             f"forbidden presentation imports: {', '.join(sorted(wrong)) or 'none'}")
print(f"game-import-audit: {len(entries)}/30 callbacks")
