#!/usr/bin/env python3
"""Build unit/building roster inputs for separate SC2 expansion-profile sweeps."""

from __future__ import annotations

import argparse
import pathlib
import sys

TOOLS = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))

import sc2_unit_catalog_audit as unit_audit


PROFILE_NAMES = {"liberty": "Liberty 5-layer", "swarm": "Swarm MP", "void": "Void MP"}
RACES = ("Terran", "Protoss", "Zerg")
RUNTIME_PROFILE_ROOT_NAMES = {
    "liberty": [
        "Mods/Core.SC2Mod/Base.SC2Data", "Mods/Liberty.SC2Mod/Base.SC2Data",
        "Mods/LibertyMulti.SC2Mod/Base.SC2Data", "Campaigns/LibertyStory.SC2Campaign/Base.SC2Data",
        "Campaigns/Liberty.SC2Campaign/Base.SC2Data",
    ],
    "swarm": [
        "Mods/Core.SC2Mod/Base.SC2Data", "Mods/Liberty.SC2Mod/Base.SC2Data",
        "Mods/LibertyMulti.SC2Mod/Base.SC2Data", "Mods/Swarm.SC2Mod/Base.SC2Data",
        "Mods/SwarmMulti.SC2Mod/Base.SC2Data",
    ],
    "void": [
        "Mods/Core.SC2Mod/Base.SC2Data", "Mods/Liberty.SC2Mod/Base.SC2Data",
        "Mods/LibertyMulti.SC2Mod/Base.SC2Data", "Mods/Swarm.SC2Mod/Base.SC2Data",
        "Mods/SwarmMulti.SC2Mod/Base.SC2Data", "Mods/Void.SC2Mod/Base.SC2Data",
        "Mods/VoidMulti.SC2Mod/Base.SC2Data", "Mods/BalanceMulti.SC2Mod/Base.SC2Data",
    ],
}


def field_number(fields: dict, key: str, aliases: tuple[str, ...] = ()) -> str:
    raw = next((fields[name] for name in (key, *aliases) if name in fields), None)
    if raw is None or raw == "":
        return "nan"
    try:
        return f"{float(raw):.9g}"
    except (TypeError, ValueError) as error:
        raise ValueError(f"non-numeric {key} value {raw!r}") from error


def profile_roots(data: pathlib.Path, profile: str) -> list[pathlib.Path]:
    found = {path.relative_to(data).as_posix().casefold(): path
             for path in unit_audit.discover_catalog_roots(data).values()}
    root_names = RUNTIME_PROFILE_ROOT_NAMES[profile]
    missing = [name for name in root_names if name.casefold() not in found]
    if missing:
        raise ValueError("profile roots missing: " + ", ".join(missing))
    return [found[name.casefold()] for name in root_names]


def write_manifests(data: pathlib.Path, mpqtool: pathlib.Path, profile: str,
                    roster_path: pathlib.Path, building_path: pathlib.Path) -> dict:
    report = unit_audit.load_profile(data, profile_roots(data, profile), mpqtool)
    for race in RACES:
        ids = [row["id"] for row in report["rosters"][race]]
        if len(ids) != len(set(ids)):
            raise ValueError(f"duplicate unit/structure IDs in runtime {profile} profile for {race}")
    selected = {
        race: [row for row in report["rosters"][race]
               if set(row.get("object_types", [])) & {"Unit", "Hero"}]
        for race in RACES
    }
    structures = {
        race: [row for row in report["rosters"][race] if "Structure" in row.get("object_types", [])]
        for race in RACES
    }
    unit_counts = [len(selected[race]) for race in RACES]
    building_counts = [len(structures[race]) for race in RACES]
    roster_lines = ["#counts|" + "|".join(str(count) for count in unit_counts)]
    for race in RACES:
        for item in selected[race]:
            fields = item.get("fields", {})
            values = [
                race, item["id"], field_number(fields, "LifeStart"), field_number(fields, "LifeMax"),
                field_number(fields, "EnergyStart"), field_number(fields, "EnergyMax"),
                field_number(fields, "ShieldsStart", ("ShieldStart",)),
                field_number(fields, "ShieldsMax", ("ShieldMax",)), field_number(fields, "Speed"),
                fields.get("Mover", "~") or "!empty",
            ]
            if any("|" in value or "\n" in value for value in values):
                raise ValueError(f"unsafe roster field in {item['id']}")
            roster_lines.append("|".join(values))
    building_lines = ["#counts|" + "|".join(str(count) for count in building_counts)]
    for race in RACES:
        building_lines.extend(f"{race}|{item['id']}" for item in structures[race])
    roster_path.parent.mkdir(parents=True, exist_ok=True)
    building_path.parent.mkdir(parents=True, exist_ok=True)
    roster_path.write_text("\n".join(roster_lines) + "\n", encoding="utf-8")
    building_path.write_text("\n".join(building_lines) + "\n", encoding="utf-8")
    return {"profile": PROFILE_NAMES[profile], "roots": report["roots"],
            "unit_counts": dict(zip(RACES, unit_counts)),
            "building_counts": dict(zip(RACES, building_counts))}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-data", required=True, type=pathlib.Path)
    parser.add_argument("--mpqtool", required=True, type=pathlib.Path)
    parser.add_argument("--profile", choices=tuple(PROFILE_NAMES), required=True)
    parser.add_argument("--roster-out", required=True, type=pathlib.Path)
    parser.add_argument("--buildings-out", required=True, type=pathlib.Path)
    args = parser.parse_args()
    if not args.data.is_dir():
        parser.error(f"not a retail data directory: {args.data}")
    try:
        report = write_manifests(args.data, args.mpqtool, args.profile,
                                 args.roster_out, args.buildings_out)
    except (OSError, ValueError, unit_audit.AuditInputError) as error:
        parser.error(str(error))
    print(f"profile={report['profile']}")
    for root in report["roots"]:
        print(f"root={root}")
    for race in RACES:
        print(f"{race.lower()}_units={report['unit_counts'][race]}")
        print(f"{race.lower()}_buildings={report['building_counts'][race]}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
