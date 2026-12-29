#!/usr/bin/env python3
"""Write metadata-only evidence for the SC2 InfestedTerran weapon catalog lookup."""

from __future__ import annotations

import argparse
import json
import pathlib
import re
import sys
from typing import Optional
import xml.etree.ElementTree as ET


TARGET = "infestedterran"
VALIDATOR_IDS = ("ThermalLancesCliffLevel", "ColossusCliffLevel")
SCRIPT_API_PATTERNS = {
    "unit_creation": re.compile(r"unitcreate|createunit", re.IGNORECASE),
    "orders": re.compile(r"unitissueorder|issueorder|unitorder", re.IGNORECASE),
    "behavior_changes": re.compile(r"unitbehavior|behavioradd|behaviorremove", re.IGNORECASE),
    "weapon_token_lines": re.compile(r"weapon|attacktarget", re.IGNORECASE),
    "weapon_definition_queries": re.compile(r"AIWeaponStr|WeaponStr", re.IGNORECASE),
    "weapon_mutations": re.compile(
        r"\b(?:UnitSetWeapon|SetUnitWeapon|UnitWeaponEnable|UnitWeaponDisable|"
        r"WeaponEnable|WeaponDisable|UnitClearWeapon|UnitAddWeapon)\b", re.IGNORECASE),
    "catalog_lookups": re.compile(r"catalogfield|catalogvalue", re.IGNORECASE),
}


def local_name(tag: str) -> str:
    return tag.rsplit("}", 1)[-1]


def scan(xml_root: pathlib.Path, scripts_root: Optional[pathlib.Path], profile_root: Optional[pathlib.Path],
         source_version: str) -> dict:
    xml_paths = sorted(path for path in xml_root.rglob("*") if path.is_file() and path.suffix.lower() == ".xml")
    weapon_paths = [path for path in xml_paths if path.name.casefold() == "weapondata.xml"]
    classes: set[str] = set()
    exact_definitions: list[dict[str, str]] = []
    exact_ids: list[dict[str, str]] = []
    unit_weapon_links: list[dict[str, str]] = []
    validator_audits = {
        validator_id: {"id_definitions": [], "references": [], "definition_links": [], "script_matches": []}
        for validator_id in VALIDATOR_IDS
    }
    parse_errors: list[str] = []
    infested_chain: dict[str, list[dict[str, object]]] = {}

    for path in xml_paths:
        try:
            root = ET.parse(path).getroot()
        except ET.ParseError as error:
            parse_errors.append(f"{path.relative_to(xml_root)}: {error}")
            continue
        for element in root.iter():
            element_id = element.attrib.get("id", "")
            if element_id.casefold() == TARGET:
                class_name = local_name(element.tag)
                classes.add(class_name)
                exact_ids.append({"path": path.relative_to(xml_root).as_posix(), "class": class_name})
                if class_name.startswith("CWeapon"):
                    exact_definitions.append({"path": path.relative_to(xml_root).as_posix(), "class": class_name})
            for validator_id in VALIDATOR_IDS:
                if element_id.casefold() == validator_id.casefold():
                    validator_audits[validator_id]["id_definitions"].append({
                        "path": path.relative_to(xml_root).as_posix(), "class": local_name(element.tag),
                    })
                    validator_audits[validator_id]["definition_links"].extend(
                        {"element": local_name(child.tag), **child.attrib}
                        for child in element.iter() if child is not element and child.attrib)
                for attribute, value in element.attrib.items():
                    if attribute.casefold() != "id" and value.casefold() == validator_id.casefold():
                        validator_audits[validator_id]["references"].append({
                            "path": path.relative_to(xml_root).as_posix(),
                        "element": local_name(element.tag), "attribute": attribute, "value": value,
                        })
            if local_name(element.tag) != "CUnit":
                if element.attrib.get("id") in {
                    "InfestedTerrans", "MorphToInfestedTerran", "InfestedTerransCreateEgg",
                    "InfestedTerransInitialSet", "InfestedTerransLaunchMissile", "InfestedTerransImpact",
                    "InfestedTerransMorphToInfestedTerran", "InfestedTerransTimedLife",
                    "InfestedGuassRifle",
                }:
                    fields = [{"element": local_name(child.tag), **child.attrib}
                              for child in element.iter() if child is not element and child.attrib]
                    infested_chain.setdefault(element.attrib["id"], []).append({
                        "path": path.relative_to(xml_root).as_posix(),
                        "class": local_name(element.tag), "fields": fields,
                    })
                continue
            unit_id = element.attrib.get("id", "")
            for child in element.iter():
                if local_name(child.tag) == "WeaponArray" and child.attrib.get("Link", "").casefold() == TARGET:
                    unit_weapon_links.append({
                        "path": path.relative_to(xml_root).as_posix(),
                        "unit_id": unit_id,
                        "link": child.attrib.get("Link", ""),
                    })

    scripts = []
    script_api_counts = {name: 0 for name in SCRIPT_API_PATTERNS}
    script_weapon_constants: list[dict[str, str]] = []
    script_weapon_constant_uses: list[dict[str, str]] = []
    script_unit_constants: list[dict[str, str]] = []
    script_entity_constants: list[dict[str, str]] = []
    if scripts_root:
        for path in sorted(candidate for candidate in scripts_root.rglob("*") if candidate.is_file()):
            content = path.read_bytes()
            lines = content.decode("utf-8", errors="ignore").splitlines()
            for validator_id in VALIDATOR_IDS:
                match_count = sum(len(re.findall(re.escape(validator_id), line, re.IGNORECASE)) for line in lines)
                if match_count:
                    validator_audits[validator_id]["script_matches"].append({
                        "path": path.relative_to(scripts_root).as_posix(), "matches": match_count,
                    })
            for line_number, line in enumerate(lines, 1):
                entity_constant = re.search(
                    r"const\s+string\s+([A-Za-z0-9_]+)\s*=\s*\"([^\"]+)\"", line, re.IGNORECASE)
                if entity_constant and ("infest" in entity_constant.group(1).casefold() or
                                        "infest" in entity_constant.group(2).casefold()):
                    script_entity_constants.append({
                        "path": path.relative_to(scripts_root).as_posix(),
                        "line": str(line_number), "constant": entity_constant.group(1),
                        "value": entity_constant.group(2),
                    })
                constant = re.search(
                    r"const\s+string\s+c_WE_InfestedTerran\s*=\s*\"([^\"]+)\"", line, re.IGNORECASE)
                if constant:
                    script_weapon_constants.append({
                        "path": path.relative_to(scripts_root).as_posix(),
                        "line": str(line_number), "constant": "c_WE_InfestedTerran",
                        "value": constant.group(1),
                    })
                unit_constant = re.search(
                    r"const\s+string\s+(c_UN_[A-Za-z0-9_]*(?:InfestedTerran|InfestorTerran))"
                    r"\s*=\s*\"([^\"]+)\"", line, re.IGNORECASE)
                if unit_constant:
                    script_unit_constants.append({
                        "path": path.relative_to(scripts_root).as_posix(),
                        "line": str(line_number), "constant": unit_constant.group(1),
                        "value": unit_constant.group(2),
                    })
                if re.search(r"AIWeaponStr\s*\([^,]+,\s*c_WE_InfestedTerran\s*,", line, re.IGNORECASE):
                    script_weapon_constant_uses.append({
                        "path": path.relative_to(scripts_root).as_posix(), "line": str(line_number),
                        "constant": "c_WE_InfestedTerran",
                    })
            target_lines = [line for line in lines if re.search(r"infestedterran", line, re.IGNORECASE)]
            if target_lines:
                api_counts = {
                    name: sum(bool(pattern.search(line)) for line in target_lines)
                    for name, pattern in SCRIPT_API_PATTERNS.items()
                }
                for name, count in api_counts.items():
                    script_api_counts[name] += count
                scripts.append({
                    "path": path.relative_to(scripts_root).as_posix(),
                    "matches": sum(len(re.findall(r"infestedterran", line, re.IGNORECASE)) for line in target_lines),
                    "matching_lines": len(target_lines),
                    "api_lines": {name: count for name, count in api_counts.items() if count},
                })

    script_weapon_targets: dict[str, dict[str, object]] = {}
    for constant in script_weapon_constants:
        target_id = constant["value"]
        definitions = []
        unit_links = []
        for path in xml_paths:
            try:
                root = ET.parse(path).getroot()
            except ET.ParseError:
                continue
            for element in root.iter():
                if element.attrib.get("id", "").casefold() == target_id.casefold() and \
                        local_name(element.tag).startswith("CWeapon"):
                    definitions.append({"path": path.relative_to(xml_root).as_posix(),
                                        "class": local_name(element.tag)})
                if local_name(element.tag) != "CUnit":
                    continue
                for child in element.iter():
                    if local_name(child.tag) == "WeaponArray" and \
                            child.attrib.get("Link", "").casefold() == target_id.casefold():
                        unit_links.append({"path": path.relative_to(xml_root).as_posix(),
                                           "unit_id": element.attrib.get("id", ""),
                                           "link": child.attrib.get("Link", "")})
        script_weapon_targets[target_id] = {"weapon_definitions": definitions, "unit_weapon_links": unit_links}

    infested_terran = {
        "exact_weapon_definition_count": len(exact_definitions),
        "exact_weapon_definitions": exact_definitions,
        "unit_weapon_link_count": len(unit_weapon_links),
        "unit_weapon_links": unit_weapon_links,
        "exact_id_classes": sorted(classes),
        "exact_id_occurrences": len(exact_ids),
        "exact_id_locations": exact_ids,
        "script_files_scanned": sum(1 for path in scripts_root.rglob("*") if path.is_file()) if scripts_root else 0,
        "script_matches": scripts,
        "script_match_count": sum(item["matches"] for item in scripts),
        "script_api_line_counts": script_api_counts,
        "script_weapon_constants": script_weapon_constants,
        "script_weapon_constant_uses": script_weapon_constant_uses,
        "script_unit_constants": script_unit_constants,
        "script_entity_constants": script_entity_constants,
        "script_weapon_targets": script_weapon_targets,
        "validator_audits": validator_audits,
        "chain": infested_chain,
    }
    pinned_xml_paths = [path for path in xml_paths
                        if "/gamedata/" in "/" + path.relative_to(xml_root).as_posix()]
    supplemental_xml_paths = [path for path in xml_paths if path not in pinned_xml_paths]
    return {
        "source_version": source_version,
        "profile_roots_scanned": sum(1 for path in profile_root.rglob("Base.SC2Data") if path.is_file())
        if profile_root else 0,
        "catalog_xml_files_scanned": len(xml_paths),
        "pinned_catalog_xml_files": len(pinned_xml_paths),
        "supplemental_catalog_xml_files": len(supplemental_xml_paths),
        "pinned_catalog_xml_paths": [path.relative_to(xml_root).as_posix() for path in pinned_xml_paths],
        "supplemental_catalog_xml_paths": [path.relative_to(xml_root).as_posix() for path in supplemental_xml_paths],
        "weapondata_files_scanned": len(weapon_paths),
        "weapondata_paths": [path.relative_to(xml_root).as_posix() for path in weapon_paths],
        "infested_terran": infested_terran,
        "parse_errors": parse_errors,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--xml-root", required=True, type=pathlib.Path,
                        help="directory of XML files exported from all GameData paths")
    parser.add_argument("--scripts-root", required=True, type=pathlib.Path,
                        help="directory of all exported Galaxy scripts from this retail build")
    parser.add_argument("--profile-root", required=True, type=pathlib.Path,
                        help="all-profile Base.SC2Data archive tree used to verify profile coverage")
    parser.add_argument("--source-version", required=True)
    parser.add_argument("--stableid", type=pathlib.Path,
                        help="optional retail stableid.json; auto-discovered beside the XML export when present")
    parser.add_argument("--out", required=True, type=pathlib.Path,
                        help="metadata-only JSON output path")
    args = parser.parse_args()
    for label, path in (("XML", args.xml_root), ("script", args.scripts_root),
                        ("profile", args.profile_root)):
        if path is not None and not path.is_dir():
            parser.error(f"{label} export directory does not exist: {path}")
    if args.out.exists():
        parser.error(f"refusing to overwrite provenance report: {args.out}")
    report = scan(args.xml_root, args.scripts_root, args.profile_root, args.source_version)
    stableid = args.stableid or args.xml_root.parent / "stableid.json"
    if stableid.is_file():
        with stableid.open(encoding="utf-8") as source:
            stable_rows = json.load(source).get("Units", [])
        report["stableid_unit_ids"] = [row for row in stable_rows
                                       if row.get("name") in {"InfestorTerran", "InfestedTerran"}]
    issues = []
    expected_counts = (("catalog_xml_files_scanned", 3786), ("profile_roots_scanned", 17),
                       ("weapondata_files_scanned", 49))
    for field, expected in expected_counts:
        if report[field] != expected:
            issues.append(f"{field}={report[field]}, expected {expected}")
    if report["infested_terran"]["script_files_scanned"] != 1049:
        issues.append(f"script_files_scanned={report['infested_terran']['script_files_scanned']}, expected 1049")
    if report["supplemental_catalog_xml_files"] != 6:
        issues.append(f"supplemental_catalog_xml_files={report['supplemental_catalog_xml_files']}, expected 6")
    if report["infested_terran"]["script_api_line_counts"]["weapon_mutations"] != 0:
        issues.append("Galaxy scan found weapon reassignment or mutation")
    if report["parse_errors"]:
        issues.append(f"{len(report['parse_errors'])} malformed XML file(s)")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(json.dumps({key: report[key] for key in (
        "source_version", "profile_roots_scanned", "catalog_xml_files_scanned", "pinned_catalog_xml_files",
        "supplemental_catalog_xml_files", "weapondata_files_scanned",
        "parse_errors",
    )}, sort_keys=True))
    if issues:
        for issue in issues:
            print(f"provenance scan failed: {issue}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
