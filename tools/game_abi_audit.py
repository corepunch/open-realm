#!/usr/bin/env python3
"""Guard both sides of the flat, typed game module ABI against silent growth."""
from pathlib import Path
import re
import sys

HEADER = Path(__file__).resolve().parents[1] / "server/game.h"
# The export table also exposes the engine's existing view of the entity array.
# Allow only these exact data fields, not arbitrary pointers or nested APIs.
EXPORT_DATA = {
    "edict_t *edicts",
    "int num_edicts",
    "int max_edicts",
    "int max_clients",
    "int edict_size",
}
FORBIDDEN_IMPORTS = {
    "MenuAction", "QueueMovie", "QueueModelCinematic", "LoadingFrame",
    "SaveLocalClientState",
}


def single_parameter_list(params):
    # The closing parenthesis of the outer list must end the declaration.
    # In particular, reject "(*A)(void), (*B)(void)" as one counted slot.
    depth = 0
    for index, char in enumerate(params):
        if char == "(":
            depth += 1
        elif char == ")":
            depth -= 1
            if depth == 0:
                return index == len(params) - 1
    return False


def audit(source, table, budget, data=(), forbidden=()):
    body = re.search(rf"\bstruct {table}\s*\{{(.*?)\n\}};", source, re.S)
    if not body:
        raise ValueError(f"{table}: declaration not found")

    entries = []
    for decl in body[1].split(";"):
        decl = " ".join(decl.split())
        if not decl or decl in data:
            continue
        field = re.fullmatch(r"[^#{}()]+\(\*([A-Za-z_]\w*)\)\s*(\([^#{}]*\))", decl)
        if not field or not single_parameter_list(field[2]):
            raise ValueError(f"{table}: expected a flat typed callback: {decl}")
        entries.append(field[1])

    wrong = set(forbidden).intersection(entries)
    if wrong or len(entries) > budget:
        raise ValueError(f"{table}: {len(entries)}/{budget} callbacks; "
                         f"forbidden callbacks: {', '.join(sorted(wrong)) or 'none'}")
    return len(entries)


def main():
    source = re.sub(r"/\*.*?\*/|//[^\n]*", "", HEADER.read_text(), flags=re.S)
    for table, budget, data, forbidden in (
        ("game_import", 30, (), FORBIDDEN_IMPORTS),
        ("game_export", 28, EXPORT_DATA, ()),
    ):
        try:
            print(f"game-abi-audit: {table} {audit(source, table, budget, data, forbidden)}/{budget} callbacks")
        except ValueError as error:
            sys.exit(f"game-abi-audit: {error}")


if __name__ == "__main__":
    main()
