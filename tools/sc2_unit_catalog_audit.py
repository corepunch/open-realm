#!/usr/bin/env python3
"""Audit ordered SC2 CUnit catalog layers and project map placements."""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Any

RACES = {"Terr": "Terran", "Prot": "Protoss", "Zerg": "Zerg"}
PREFERRED_ROOTS = [
    "Mods/Core.SC2Mod/Base.SC2Data", "Mods/Liberty.SC2Mod/Base.SC2Data",
    "Mods/LibertyMulti.SC2Mod/Base.SC2Data",
    "Campaigns/LibertyStory.SC2Campaign/Base.SC2Data",
    "Campaigns/Liberty.SC2Campaign/Base.SC2Data",
]
ADDITIONAL_LAYER_ORDER = {
    "Swarm": ["mods/swarm.sc2mod/base.sc2data", "mods/swarmmulti.sc2mod/base.sc2data",
              "campaigns/swarmstory.sc2campaign/base.sc2data"],
    "Void": ["mods/void.sc2mod/base.sc2data", "mods/voidmulti.sc2mod/base.sc2data",
             "mods/balancemulti.sc2mod/base.sc2data", "campaigns/voidstory.sc2campaign/base.sc2data"],
}


class AuditInputError(Exception):
    """An archive, catalog, or map input could not be read reliably."""


def ordered_catalog_roots(data: Path) -> list[Path]:
    """Return only the engine's five Liberty profile layers, in engine order."""
    found = discover_catalog_roots(data)
    by_folded = {key.casefold(): value for key, value in found.items()}
    return [by_folded[root.casefold()] for root in PREFERRED_ROOTS if root.casefold() in by_folded]


def discover_catalog_roots(data: Path) -> dict[str, Path]:
    """Find packed or extracted Base.SC2Data roots without assuming path casing."""
    result = {}
    for path in data.rglob("*"):
        if path.name.casefold() == "base.sc2data" and (path.is_file() or path.is_dir()):
            result[path.relative_to(data).as_posix()] = path
    return result


def extra_profile_groups(data: Path) -> dict[str, list[Path]]:
    """Keep each installed expansion profile separate from the Liberty baseline."""
    primary = {root.casefold() for root in PREFERRED_ROOTS}
    groups: dict[str, list[Path]] = {}
    preferred = {
        "mods/swarm.sc2mod/base.sc2data": "Swarm",
        "mods/swarmmulti.sc2mod/base.sc2data": "Swarm",
        "campaigns/swarmstory.sc2campaign/base.sc2data": "Swarm",
        "mods/void.sc2mod/base.sc2data": "Void",
        "mods/voidmulti.sc2mod/base.sc2data": "Void",
        "mods/balancemulti.sc2mod/base.sc2data": "Void",
        "campaigns/voidstory.sc2campaign/base.sc2data": "Void",
    }
    for key, path in discover_catalog_roots(data).items():
        folded = key.casefold()
        if folded in primary:
            continue
        if folded in preferred:
            name = preferred[folded]
        else:
            parts = key.split("/")
            if len(parts) >= 3 and parts[0].casefold() in {"mods", "campaigns"}:
                name = parts[1].removesuffix(".SC2Mod").removesuffix(".SC2Campaign")
            else:
                name = key
            name = f"additional:{name}"
        groups.setdefault(name, []).append(path)
    for name, values in groups.items():
        order = ADDITIONAL_LAYER_ORDER.get(name, [])
        values.sort(key=lambda p: (order.index(p.relative_to(data).as_posix().casefold())
                                   if p.relative_to(data).as_posix().casefold() in order else len(order),
                                   p.relative_to(data).as_posix().casefold()))
    return groups


def case_path(base: Path, parts: tuple[str, ...]) -> Path | None:
    path = base
    for part in parts:
        if not path.is_dir():
            return None
        match = next((child for child in path.iterdir() if child.name.casefold() == part.casefold()), None)
        if match is None:
            return None
        path = match
    return path


def read_catalog(mpqtool: Path, root: Path) -> ET.Element:
    if root.is_dir():
        path = case_path(root, ("GameData", "UnitData.xml"))
        if path is None or not path.is_file():
            raise AuditInputError(f"{root}: missing loose GameData/UnitData.xml")
        try:
            return ET.parse(path).getroot()
        except (OSError, ET.ParseError) as error:
            raise AuditInputError(f"{path}: malformed catalog XML: {error}") from error
    return cat(mpqtool, root, "GameData/UnitData.xml")


def cat(mpqtool: Path, archive: Path, path: str) -> ET.Element:
    proc = subprocess.run([str(mpqtool), "-mpq", str(archive), "cat", path],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False)
    if proc.returncode:
        detail = proc.stderr.decode(errors="replace").strip()
        raise AuditInputError(f"{archive}: cannot read {path} (exit {proc.returncode})" + (f": {detail}" if detail else ""))
    try:
        return ET.fromstring(proc.stdout)
    except ET.ParseError as error:
        raise AuditInputError(f"{archive}: malformed {path}: {error}") from error


def scalar_fields(node: ET.Element) -> dict[str, str]:
    return {child.tag: child.get("value", "") for child in node
            if child.get("value") is not None and child.get("index") is None}


def overlay_catalog(layers: list[tuple[str, ET.Element]]) -> tuple[dict[str, dict[str, Any]], list[str]]:
    units: dict[str, dict[str, Any]] = {}
    problems: list[str] = []
    for layer_name, root in layers:
        seen: set[str] = set()
        for node in root.findall("CUnit"):
            uid = node.get("id")
            if not uid and node.get("default") == "1":
                continue
            if not uid:
                problems.append(f"{layer_name}: CUnit without id")
                continue
            if uid in seen:
                problems.append(f"{layer_name}: duplicate CUnit id {uid}")
            seen.add(uid)
            row = units.setdefault(uid, {"id": uid, "parent": "", "fields": {}, "layers": []})
            row["layers"].append(layer_name)
            if "parent" in node.attrib:
                row["parent"] = node.get("parent", "")
            row["fields"].update(scalar_fields(node))
    return units, problems


def resolve_catalog(units: dict[str, dict[str, Any]]) -> tuple[dict[str, dict[str, str]], list[str]]:
    resolved: dict[str, dict[str, str]] = {}
    problems: list[str] = []

    def visit(uid: str, stack: tuple[str, ...]) -> dict[str, str]:
        if uid in resolved:
            return resolved[uid]
        row = units[uid]
        if uid in stack:
            problems.append("parent cycle: " + " -> ".join(stack + (uid,)))
            return dict(row["fields"])
        parent = row["parent"]
        base: dict[str, str] = {}
        if parent:
            if parent not in units:
                problems.append(f"{uid}: unresolved parent {parent}")
            else:
                base = visit(parent, stack + (uid,))
        result = {**base, **row["fields"]}
        resolved[uid] = result
        return result

    for uid in units:
        visit(uid, ())
    return resolved, problems


def object_types(fields: dict[str, str]) -> set[str]:
    result = set()
    for category in fields.get("EditorCategories", "").split(","):
        if category.startswith("ObjectType:"):
            result.add(category.partition(":")[2])
    return result


def parse_project_map(map_dir: Path) -> list[dict[str, Any]]:
    path = map_dir / "Objects"
    if not path.is_file():
        raise AuditInputError(f"{map_dir}: missing Objects file")
    try:
        root = ET.parse(path).getroot()
    except (OSError, ET.ParseError) as error:
        raise AuditInputError(f"{path}: cannot parse XML: {error}") from error
    placements = []
    for node in root.iter():
        if node.tag not in {"ObjectUnit", "Unit"}:
            continue
        unit_type = node.get("UnitType") or node.get("Type") or ""
        if not unit_type:
            raise AuditInputError(f"{path}: {node.tag} Id={node.get('Id', '?')} has no UnitType")
        placements.append({"id": node.get("Id", ""), "type": unit_type,
                           "player": node.get("Player", "")})
    return placements


def load_profile(data: Path, roots: list[Path], mpqtool: Path) -> dict[str, Any]:
    layers = [(root.relative_to(data).as_posix(), read_catalog(mpqtool, root)) for root in roots]
    units, problems = overlay_catalog(layers)
    if not units:
        raise AuditInputError("catalog profile contains no CUnit records")
    resolved, resolve_problems = resolve_catalog(units)
    rosters: dict[str, list[dict[str, Any]]] = {name: [] for name in RACES.values()}
    for uid, row in units.items():
        fields = resolved[uid]
        race = RACES.get(fields.get("Race", ""))
        if race:
            rosters[race].append({"id": uid, "parent": row["parent"], "layers": row["layers"],
                                  "object_types": sorted(object_types(fields)), "fields": fields})
    for records in rosters.values():
        records.sort(key=lambda item: item["id"].casefold())
    counts = {}
    for race, records in rosters.items():
        unit_n = sum("Unit" in row["object_types"] for row in records)
        hero_n = sum("Hero" in row["object_types"] for row in records)
        counts[race] = {"all_race_tagged": len(records), "object_type_unit": unit_n,
                        "object_type_hero": hero_n,
                        "object_type_unit_or_hero": sum(bool(set(row["object_types"]) & {"Unit", "Hero"}) for row in records)}
    return {"roots": [name for name, _ in layers], "counts": counts, "rosters": rosters,
            "catalog_ids": sorted(units), "catalog_problems": problems + resolve_problems}


def build_report(data: Path, mpqtool: Path, maps: list[Path]) -> dict[str, Any]:
    if not data.is_dir():
        raise AuditInputError(f"data directory not found: {data}")
    if not mpqtool.is_file():
        raise AuditInputError(f"mpqtool not found: {mpqtool}")
    roots = ordered_catalog_roots(data)
    if not roots:
        raise AuditInputError(f"no Liberty Base.SC2Data roots under {data}")
    primary = load_profile(data, roots, mpqtool)
    primary_set = {root.relative_to(data).as_posix().casefold() for root in roots}
    missing = [root for root in PREFERRED_ROOTS if root.casefold() not in primary_set]
    additional = {}
    shared = [root for root in roots if root.relative_to(data).as_posix().casefold() in {
        "mods/core.sc2mod/base.sc2data", "mods/liberty.sc2mod/base.sc2data",
        "mods/libertymulti.sc2mod/base.sc2data"}]
    for name, extra_roots in extra_profile_groups(data).items():
        profile = load_profile(data, shared + extra_roots, mpqtool)
        additional[name] = {"roots": profile["roots"], "counts": profile["counts"],
                            "catalog_problems": profile["catalog_problems"]}
    catalog_ids = set(primary["catalog_ids"])
    maps_report: dict[str, Any] = {}
    for map_dir in maps:
        placements = parse_project_map(map_dir)
        placed_types = sorted({item["type"] for item in placements})
        maps_report[str(map_dir)] = {"placements": placements, "unique_types": placed_types,
                                     "missing_catalog_types": [unit_type for unit_type in placed_types if unit_type not in catalog_ids]}
    return {"data": str(data), "profile": "Liberty", "catalog_roots": primary["roots"],
            "missing_primary_roots": missing, "counts": primary["counts"],
            "rosters": primary["rosters"], "additional_profiles": additional,
            "project_maps": maps_report, "catalog_problems": primary["catalog_problems"]}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-data", required=True, type=Path, help="SC2 archive data tree")
    parser.add_argument("--map", action="append", default=[], type=Path, metavar="DIR",
                        help="project map directory containing Objects; repeat to compare placements")
    parser.add_argument("--mpqtool", type=Path, default=Path("build/bin/mpqtool"))
    args = parser.parse_args(argv)
    try:
        report = build_report(args.data, args.mpqtool, args.map)
    except AuditInputError as error:
        print(f"sc2_unit_catalog_audit: error: {error}", file=sys.stderr)
        return 2
    json.dump(report, sys.stdout, indent=2)
    print()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
