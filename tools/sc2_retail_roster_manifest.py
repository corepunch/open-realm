#!/usr/bin/env python3
"""Write a compact runtime-audit manifest from sc2_unit_catalog_audit.py JSON."""

import argparse
import json
from pathlib import Path

REQUIRED_ROOTS = {
    "mods/core.sc2mod/base.sc2data",
    "mods/liberty.sc2mod/base.sc2data",
    "mods/libertymulti.sc2mod/base.sc2data",
    "campaigns/libertystory.sc2campaign/base.sc2data",
    "campaigns/liberty.sc2campaign/base.sc2data",
}
RACES = ("Terran", "Protoss", "Zerg")


def numeric(fields, key, aliases=()):
    raw = next((fields[name] for name in (key, *aliases) if name in fields), None)
    if raw is None or raw == "":
        return "nan"
    try:
        return f"{float(raw):.9g}"
    except (TypeError, ValueError) as error:
        raise ValueError(f"non-numeric {key} value {raw!r}") from error


def build_manifest(report):
    roots = {root.casefold() for root in report.get("catalog_roots", [])}
    missing = REQUIRED_ROOTS - roots
    if report.get("missing_primary_roots") or missing:
        raise ValueError("retail inventory is incomplete; missing catalog roots: " + ", ".join(sorted(missing)))
    counts = report["counts"]
    races = RACES
    selected = {}
    for race in races:
        selected[race] = [
            item for item in report["rosters"][race]
            if {"Unit", "Hero"}.intersection(item.get("object_types", []))
        ]
    actual = {race: len(selected[race]) for race in races}
    expected = {race: counts[race]["object_type_unit_or_hero"] for race in races}
    if actual != expected:
        raise ValueError(f"roster counts disagree: selected={actual}, report={expected}")
    lines = ["#counts|" + "|".join(str(expected[race]) for race in races)]
    for race in races:
        for item in selected[race]:
            fields = item.get("fields", {})
            columns = [
                race,
                item["id"],
                numeric(fields, "LifeStart"),
                numeric(fields, "LifeMax"),
                numeric(fields, "EnergyStart"),
                numeric(fields, "EnergyMax"),
                numeric(fields, "ShieldsStart", ("ShieldStart",)),
                numeric(fields, "ShieldsMax", ("ShieldMax",)),
                numeric(fields, "Speed"),
                fields.get("Mover", "~") if fields.get("Mover", "~") else "!empty",
            ]
            if any("|" in value or "\n" in value for value in columns):
                raise ValueError(f"unsafe manifest field in {item['id']}")
            lines.append("|".join(columns))
    return "\n".join(lines) + "\n", actual


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("report", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    report = json.loads(args.report.read_text())
    content, actual = build_manifest(report)
    args.output.write_text(content)
    print(f"wrote {sum(actual.values())} runtime candidates: " + ", ".join(f"{race}={actual[race]}" for race in RACES))


if __name__ == "__main__":
    main()
