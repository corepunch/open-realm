#!/usr/bin/env python3
"""Extract retail SC2 producer/action and Use/Show requirement relationships.

The report describes catalog data, not executable or runtime-supported commands.
It preserves each profile's explicit archive order and reports unresolved links.
"""
from __future__ import annotations

import argparse
import csv
import json
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Any

try:
    import sc2_unit_catalog_audit as unit_audit
except ModuleNotFoundError:
    from tools import sc2_unit_catalog_audit as unit_audit

SHARED = [
    "Mods/Core.SC2Mod/Base.SC2Data",
    "Mods/Liberty.SC2Mod/Base.SC2Data",
    "Mods/LibertyMulti.SC2Mod/Base.SC2Data",
]
PROFILES = {
    "Liberty MP": SHARED,
    "Liberty 5-layer": SHARED + [
        "Campaigns/LibertyStory.SC2Campaign/Base.SC2Data",
        "Campaigns/Liberty.SC2Campaign/Base.SC2Data",
    ],
    "Swarm MP": SHARED + [
        "Mods/Swarm.SC2Mod/Base.SC2Data",
        "Mods/SwarmMulti.SC2Mod/Base.SC2Data",
    ],
    "Void MP": SHARED + [
        "Mods/Void.SC2Mod/Base.SC2Data",
        "Mods/VoidMulti.SC2Mod/Base.SC2Data",
        "Mods/BalanceMulti.SC2Mod/Base.SC2Data",
    ],
}
PROFILE_BASIS = {
    "Liberty MP": "Core + Liberty + LibertyMulti (analysis layer order; no separate DocumentInfo verification performed)",
    "Liberty 5-layer": "tools/sc2_unit_catalog_audit.py PREFERRED_ROOTS; adds LibertyStory and Liberty campaign layers in that order",
    "Swarm MP": "separate analysis layer set: shared Liberty baseline plus Swarm and SwarmMulti; campaign package excluded; DocumentInfo ordering not verified, so this is not asserted as a runtime stack",
    "Void MP": "separate analysis layer set: shared Liberty baseline plus Void, VoidMulti, BalanceMulti; order follows ADDITIONAL_LAYER_ORDER['Void'] in tools/sc2_unit_catalog_audit.py; VoidStory campaign excluded; DocumentInfo ordering not verified, so this is not asserted as a runtime stack",
}
CATALOG_FILES = (
    "UnitData.xml", "AbilData.xml", "ButtonData.xml", "RequirementData.xml",
    "RequirementNodeData.xml", "UpgradeData.xml",
)
RACES = {"Terr": "Terran", "Prot": "Protoss", "Zerg": "Zerg"}
ACTION_CLASSES = {
    "CAbilBuild": "Build", "CAbilTrain": "Train",
    "CAbilWarpTrain": "Train",
    "CAbilMorph": "Morph", "CAbilMorphPlacement": "Morph",
    "CAbilResearch": "Research",
}
ARRAY_TAGS = {
    "AbilArray", "ButtonArray", "CmdButtonArray", "EffectArray", "InfoArray",
    "NodeArray", "OperandArray", "RequirementArray", "TechAliasArray",
    "UnitArray", "UpgradeArray", "WeaponArray", "BehaviorArray", "CostResource",
}
POSITIONAL_ARRAY_TAGS = {"AbilArray", "BehaviorArray", "ButtonArray", "CmdButtonArray",
                         "CostResource", "EffectArray", "InfoArray", "WeaponArray"}


class AuditInputError(Exception):
    """Catalog inputs are incomplete or malformed."""


def element_key(node: ET.Element, implicit_index: int = 0) -> tuple[str, str, str]:
    if node.tag in POSITIONAL_ARRAY_TAGS:
        return node.tag, "index", node.get("index", str(implicit_index))
    if node.tag in ARRAY_TAGS:
        for attr in ("index", "Link", "value", "id", "DefaultButtonFace"):
            if node.get(attr) is not None:
                return node.tag, attr, node.get(attr, "")
    if node.get("index") is not None:
        return node.tag, "index", node.get("index", "")
    return node.tag, "", ""


def element_keys(nodes: list[ET.Element]) -> list[tuple[str, str, str]]:
    positions: dict[str, int] = {}
    keys = []
    for node in nodes:
        position = positions.get(node.tag, 0)
        if node.tag in POSITIONAL_ARRAY_TAGS:
            positions[node.tag] = position + 1
        keys.append(element_key(node, position))
    return keys


def merge_node(base: ET.Element | None, overlay: ET.Element) -> ET.Element:
    """Merge catalog fields by tag/index/link while retaining parent arrays."""
    if base is None:
        return ET.fromstring(ET.tostring(overlay, encoding="unicode"))
    merged = ET.fromstring(ET.tostring(base, encoding="unicode"))
    merged.attrib.update(overlay.attrib)
    indexes = {key: i for i, key in enumerate(element_keys(list(merged)))}
    for child, key in zip(list(overlay), element_keys(list(overlay))):
        if child.get("remove", "").casefold() in {"1", "true", "yes"} or \
                child.get("removed", "").casefold() in {"1", "true", "yes"}:
            if key in indexes:
                merged.remove(merged[indexes[key]])
                indexes = {element_key(item): i for i, item in enumerate(merged)}
            continue
        if key in indexes:
            pos = indexes[key]
            merged[pos] = merge_node(merged[pos], child)
        else:
            indexes[key] = len(merged)
            merged.append(ET.fromstring(ET.tostring(child, encoding="unicode")))
    return merged


def read_catalog(mpqtool: Path, archive: Path, filename: str) -> ET.Element:
    if archive.is_dir():
        path = unit_audit.case_path(archive, ("GameData", filename))
        if path is None or not path.is_file():
            raise AuditInputError(f"{archive}: missing GameData/{filename}")
        try:
            return ET.parse(path).getroot()
        except (OSError, ET.ParseError) as error:
            raise AuditInputError(f"{path}: malformed XML: {error}") from error
    try:
        return unit_audit.cat(mpqtool, archive, f"GameData/{filename}")
    except unit_audit.AuditInputError as error:
        raise AuditInputError(str(error)) from error


class Catalogs:
    def __init__(self, data: Path, mpqtool: Path):
        self.data = data
        self.mpqtool = mpqtool
        self.root_lookup = {key.casefold(): value for key, value in unit_audit.discover_catalog_roots(data).items()}
        self.xml_cache: dict[tuple[str, str], ET.Element | None] = {}
        self.entity_cache: dict[tuple[str, tuple[str, ...]], dict[str, dict[str, Any]]] = {}
        self.diagnostics: list[dict[str, str]] = []

    def roots(self, profile: str) -> list[Path]:
        paths = []
        for name in PROFILES[profile]:
            root = self.root_lookup.get(name.casefold())
            if root is None:
                raise AuditInputError(f"{profile}: required catalog root not found: {name}")
            paths.append(root)
        return paths

    def entities(self, profile: str, filename: str) -> dict[str, dict[str, Any]]:
        key = (filename, tuple(root.relative_to(self.data).as_posix() for root in self.roots(profile)))
        if key in self.entity_cache:
            return self.entity_cache[key]
        records: dict[str, dict[str, Any]] = {}
        for root in self.roots(profile):
            rel = root.relative_to(self.data).as_posix()
            try:
                xml = read_catalog(self.mpqtool, root, filename)
            except AuditInputError as error:
                self.diagnostics.append({"profile": profile, "root": rel, "file": filename,
                                         "status": "missing-catalog", "detail": str(error)})
                continue
            seen: set[str] = set()
            for node in xml:
                ident = node.get("id")
                if not ident:
                    continue
                if ident in seen:
                    self.diagnostics.append({"profile": profile, "root": rel, "file": filename,
                                             "status": "duplicate-id", "detail": ident})
                seen.add(ident)
                current = records.get(ident)
                records[ident] = {
                    "id": ident,
                    "parent": node.get("parent", current["parent"] if current else ""),
                    "class": node.tag,
                    "node": merge_node(current["node"] if current else None, node),
                    "layers": (current["layers"] if current else []) + [rel],
                    "origin": rel,
                }
        if not records and filename in {"UnitData.xml", "AbilData.xml"}:
            raise AuditInputError(f"{profile}: no records in {filename}")
        self.entity_cache[key] = records
        return records

    def resolved(self, profile: str, filename: str) -> dict[str, dict[str, Any]]:
        records = self.entities(profile, filename)
        result: dict[str, dict[str, Any]] = {}
        active: list[str] = []

        def visit(ident: str) -> ET.Element:
            if ident in result:
                return result[ident]["node"]
            if ident in active:
                self.diagnostics.append({"profile": profile, "root": "", "file": filename,
                                         "status": "parent-cycle", "detail": " -> ".join(active + [ident])})
                return records[ident]["node"]
            row = records[ident]
            active.append(ident)
            parent = row["parent"]
            base = visit(parent) if parent and parent in records else None
            if parent and parent not in records:
                self.diagnostics.append({"profile": profile, "root": row["origin"], "file": filename,
                                         "status": "unresolved-parent", "detail": f"{ident} -> {parent}"})
            merged = merge_node(base, row["node"])
            active.pop()
            result[ident] = {**row, "node": merged}
            return merged

        for ident in records:
            visit(ident)
        return result


def children(node: ET.Element, tag: str) -> list[ET.Element]:
    return [child for child in node if child.tag == tag]


def values(node: ET.Element, tag: str) -> list[str]:
    return [child.get("value", "") for child in children(node, tag)]


def scalar(node: ET.Element, tag: str, default: str = "") -> str:
    item = next(iter(children(node, tag)), None)
    return item.get("value", default) if item is not None else default


def category_map(node: ET.Element) -> dict[str, str]:
    out = {}
    for item in children(node, "EditorCategories"):
        for part in item.get("value", "").split(","):
            key, sep, val = part.partition(":")
            if sep:
                out[key] = val
    return out


def requirement_expression(node_id: str, nodes: dict[str, dict[str, Any]],
                           active: tuple[str, ...] = (),
                           aliases: dict[str, list[str]] | None = None) -> dict[str, Any]:
    if node_id.lstrip("+-").isdigit():
        return {"op": "literal", "value": node_id}
    if node_id in active:
        return {"op": "unresolved", "id": node_id, "reason": "requirement cycle"}
    row = nodes.get(node_id)
    if row is None:
        return {"op": "unresolved", "id": node_id, "reason": "missing requirement node"}
    node = row["node"]
    cls = row["class"]
    if cls in {"CRequirementAnd", "CRequirementOr"}:
        operands = values(node, "OperandArray")
        return {"op": "AND" if cls == "CRequirementAnd" else "OR", "id": node_id,
                "children": [requirement_expression(x, nodes, active + (node_id,), aliases) for x in operands]}
    if cls == "CRequirementNot":
        operands = values(node, "OperandArray")
        return {"op": "NOT", "id": node_id,
                "children": [requirement_expression(x, nodes, active + (node_id,), aliases) for x in operands]}
    operands = values(node, "OperandArray")
    if operands:
        return {"op": cls.removeprefix("CRequirement"), "id": node_id,
                "children": [requirement_expression(x, nodes, active + (node_id,), aliases) for x in operands]}
    known_leaf = {"CRequirementCountUnit", "CRequirementCountUpgrade", "CRequirementAllowUnit"}
    details: dict[str, Any] = {
        "op": cls.removeprefix("CRequirement") if cls in known_leaf else "UNINTERPRETED " + cls,
        "id": node_id,
    }
    if cls == "CRequirementCountUnit":
        count = next(iter(children(node, "Count")), None)
        details["unit"] = count.get("Link", "") if count is not None else ""
        details["state"] = count.get("State", "") if count is not None else ""
        details["count"] = count.get("Count", "1") if count is not None else "1"
        details["alias_targets"] = (aliases or {}).get(details["unit"], [])
    elif cls == "CRequirementCountUpgrade":
        count = next(iter(children(node, "Count")), None)
        details["upgrade"] = count.get("Link", "") if count is not None else ""
        details["state"] = count.get("State", "") if count is not None else ""
    elif cls == "CRequirementAllowUnit":
        details["unit"] = scalar(node, "Link", "")
    else:
        details["fields"] = [{"tag": c.tag, **c.attrib} for c in node]
    return details


def expression_text(expr: dict[str, Any]) -> str:
    op = expr.get("op", "?")
    if op in {"AND", "OR", "NOT"}:
        return f"{op} (" + "; ".join(expression_text(child) for child in expr.get("children", [])) + ")"
    if op == "CountUnit":
        suffix = f" x{expr.get('count')}" if expr.get("count") != "1" else ""
        targets = expr.get("alias_targets", [])
        alias_text = " => " + ", ".join(targets) if targets else ""
        return f"unit {expr.get('unit') or '?'} [{expr.get('state') or 'state unspecified'}]{suffix}{alias_text}"
    if op == "CountUpgrade":
        return f"upgrade {expr.get('upgrade') or '?'} [{expr.get('state') or 'state unspecified'}]"
    if op == "AllowUnit":
        return f"allow unit {expr.get('unit') or '?'}"
    if op == "literal":
        return expr.get("value", "")
    if op == "unresolved":
        return f"UNRESOLVED {expr.get('id')} ({expr.get('reason')})"
    if op.startswith("UNINTERPRETED"):
        fields = expr.get("fields", [])
        return f"{op}({expr.get('id')})" + (" " + json.dumps(fields, ensure_ascii=False) if fields else "")
    if "children" in expr:
        return f"{op}(" + "; ".join(expression_text(child) for child in expr["children"]) + ")"
    fields = expr.get("fields", [])
    return f"UNINTERPRETED {op}({expr.get('id')})" + (" " + json.dumps(fields, ensure_ascii=False) if fields else "")


def requirement_details(names: list[str], reqs: dict[str, dict[str, Any]],
                        nodes: dict[str, dict[str, Any]],
                        aliases: dict[str, list[str]] | None = None) -> tuple[str, str, str]:
    roots, unknown = requirement_roots(names, reqs, nodes, aliases)
    use = [expression_text(row["expression"]) for row in roots if row["kind"] == "Use"]
    show = [expression_text(row["expression"]) for row in roots if row["kind"] == "Show"]
    return " AND ".join(use), " AND ".join(show), "; ".join(unknown)


def requirement_roots(names: list[str], reqs: dict[str, dict[str, Any]],
                      nodes: dict[str, dict[str, Any]],
                      aliases: dict[str, list[str]] | None = None) -> tuple[list[dict[str, Any]], list[str]]:
    roots: list[dict[str, Any]] = []
    unknown: list[str] = []
    for name in names:
        requirement = reqs.get(name)
        if requirement is None:
            unknown.append(f"missing requirement {name}")
            continue
        for link in children(requirement["node"], "NodeArray"):
            kind = link.get("index", "")
            expression = requirement_expression(link.get("Link", ""), nodes, aliases=aliases)
            unknown.extend(f"{word}: {expression_text(expression)}"
                           for word in requirement_warnings(expression))
            roots.append({"requirement_id": name, "kind": kind, "expression": expression})
            if kind not in {"Use", "Show"}:
                unknown.append(f"unknown requirement index {kind}: {expression_text(expression)}")
    return roots, unknown


def requirement_warnings(expr: dict[str, Any]) -> list[str]:
    warnings = []
    if expr.get("op") == "unresolved":
        warnings.append("UNRESOLVED")
    elif expr.get("op", "").startswith("UNINTERPRETED"):
        warnings.append("UNINTERPRETED")
    for child in expr.get("children", []):
        warnings.extend(requirement_warnings(child))
    return warnings


def requirement_names(ability: ET.Element, info: ET.Element,
                      button: ET.Element | None) -> list[str]:
    names = []
    for node in (ability, info, button):
        if node is None:
            continue
        for attr in ("Requirements", "Requirement"):
            raw = node.get(attr, "")
            names.extend(item for item in raw.replace(",", ";").split(";") if item)
        for child in children(node, "Requirements") + children(node, "Requirement"):
            raw = child.get("value", "")
            names.extend(item for item in raw.replace(",", ";").split(";") if item)
    for command in children(ability, "CmdButtonArray"):
        if command.get("index", "") == "Execute":
            for attr in ("Requirements", "Requirement"):
                raw = command.get(attr, "")
                names.extend(item for item in raw.replace(",", ";").split(";") if item)
    return list(dict.fromkeys(names))


def requirement_references(expressions: list[dict[str, Any]]) -> list[dict[str, Any]]:
    references: list[dict[str, Any]] = []

    def visit(expr: dict[str, Any], path: tuple[str, ...], negated: bool,
              comparison: bool, root_id: str) -> None:
        op = expr.get("op", "")
        if op == "CountUnit" or op == "AllowUnit":
            source_id = expr.get("unit", "")
            ids = [source_id] + list(expr.get("alias_targets", []))
            for ident in dict.fromkeys(item for item in ids if item):
                references.append({"object_id": ident, "source_id": source_id,
                                   "object_kind": "unit", "state": expr.get("state", ""),
                                   "requirement_id": root_id, "branch_context": list(path),
                                   "polarity": "negated" if negated else
                                              "comparison" if comparison else "condition"})
        elif op == "CountUpgrade":
            ident = expr.get("upgrade", "")
            if ident:
                references.append({"object_id": ident, "source_id": ident,
                                   "object_kind": "upgrade", "state": expr.get("state", ""),
                                   "requirement_id": root_id, "branch_context": list(path),
                                   "polarity": "negated" if negated else
                                              "comparison" if comparison else "condition"})
        children_expr = expr.get("children", [])
        for index, child in enumerate(children_expr):
            if op in {"AND", "OR"}:
                label = f"{op} operand {index + 1} of {len(children_expr)}"
            else:
                label = f"{op} operand {index + 1}"
            visit(child, path + (label,), negated or op == "NOT",
                  comparison or op not in {"AND", "OR", "NOT"}, root_id)

    for root in expressions:
        visit(root["expression"], (), False, False, root["requirement_id"])
    return references


def action_outputs(ability: dict[str, Any]) -> list[tuple[ET.Element | None, str, str, str]]:
    node = ability["node"]
    cls = ability["class"]
    infos = children(node, "InfoArray")
    execute_button = next((item for item in children(node, "CmdButtonArray")
                           if item.get("index", "") == "Execute"), None)
    out: list[tuple[ET.Element | None, str, str, str]] = []
    for info in infos:
        units = [info.get("Unit", "")] + values(info, "Unit")
        upgrades = [info.get("Upgrade", "")] + values(info, "Upgrade")
        if cls in {"CAbilMorph", "CAbilMorphPlacement"}:
            explicit = [scalar(node, "MorphUnit"), node.get("unit", "")]
            explicit = [value for value in explicit if value and "##" not in value]
            if explicit:
                units = [value for value in units if "##" not in value] + explicit
        units = list(dict.fromkeys(value for value in units if value))
        upgrades = list(dict.fromkeys(value for value in upgrades if value))
        outputs = [("template" if "##" in value else "unit", value) for value in units] + [("upgrade", value) for value in upgrades]
        buttons = children(info, "Button")
        if not buttons:
            buttons = [execute_button]
        for kind, target in outputs:
            for button in buttons:
                out.append((button, kind, target, info.get("index", "")))
    if not infos:
        target = node.get("unit", "") or scalar(node, "MorphUnit")
        if target:
            for button in children(node, "Button") or [execute_button]:
                out.append((button, "unit", target, ""))
    return out


def build_profile(catalogs: Catalogs, profile: str) -> dict[str, Any]:
    unit_records = catalogs.resolved(profile, "UnitData.xml")
    abil_records = catalogs.resolved(profile, "AbilData.xml")
    button_records = catalogs.resolved(profile, "ButtonData.xml")
    req_records = catalogs.resolved(profile, "RequirementData.xml")
    node_records = catalogs.resolved(profile, "RequirementNodeData.xml")
    upgrade_records = catalogs.resolved(profile, "UpgradeData.xml")
    unit_info: dict[str, dict[str, Any]] = {}
    producers: dict[str, list[str]] = {}
    unit_aliases: dict[str, list[str]] = {}
    for ident, record in unit_records.items():
        node = record["node"]
        race = RACES.get(scalar(node, "Race", ""))
        if not race:
            continue
        cats = category_map(node)
        unit_info[ident] = {"race": race, "categories": cats, "layers": record["layers"],
                            "origin": record["origin"], "node": node}
        for ability_id in (item.get("Link", "") for item in children(node, "AbilArray")):
            if not ability_id:
                continue
            producers.setdefault(ability_id, []).append(ident)
        for alias in values(node, "TechAliasArray"):
            unit_aliases.setdefault(alias, []).append(ident)
    actions: list[dict[str, Any]] = []
    for ability_id, ability in abil_records.items():
        kind = ACTION_CLASSES.get(ability["class"])
        if not kind:
            continue
        source_ids = sorted(producers.get(ability_id, []), key=str.casefold)
        if not source_ids:
            continue
        for button, output_kind, target, command_slot in action_outputs(ability):
            button_id = button.get("DefaultButtonFace", "") if button is not None else ""
            info = next((item for item in children(ability["node"], "InfoArray")
                         if item.get("index", "") == command_slot), ability["node"])
            req_names = requirement_names(ability["node"], info, button)
            req_roots, condition_warnings = requirement_roots(req_names, req_records,
                                                               node_records, unit_aliases)
            use_roots = [root for root in req_roots if root["kind"] == "Use"]
            show_roots = [root for root in req_roots if root["kind"] == "Show"]
            use = " AND ".join(expression_text(root["expression"]) for root in use_roots)
            show = " AND ".join(expression_text(root["expression"]) for root in show_roots)
            condition_gaps = "; ".join(condition_warnings)
            use_refs = requirement_references(use_roots)
            show_refs = requirement_references(show_roots)
            for producer_id in source_ids:
                producer = unit_info.get(producer_id)
                if producer is None:
                    continue
                out = unit_info.get(target) if output_kind == "unit" else upgrade_records.get(target)
                race = producer["race"]
                if output_kind == "unit" and out and out["race"] != race:
                    race = producer["race"]
                target_layer = (out["origin"] if out else "")
                status = "resolved"
                button_defined = "yes"
                gaps = []
                states = []
                if output_kind == "unit" and out is None:
                    status = "unresolved-output-unit"
                    states.append(status)
                    gaps.append(f"missing CUnit {target}")
                if output_kind == "upgrade" and out is None:
                    status = "unresolved-output-upgrade"
                    states.append(status)
                    gaps.append(f"missing CUpgrade {target}")
                if output_kind == "template":
                    states.append("templated-output")
                    gaps.append("catalog substitution token; target is not statically resolved")
                if button_id and "##" in button_id:
                    button_defined = "template"
                elif button_id and button_id not in button_records:
                    button_defined = "no"
                    states.append("unresolved-button")
                    gaps.append(f"missing CButton {button_id}")
                if not button_id:
                    button_defined = "no-id"
                    states.append("no-card-button")
                button_state = button.get("State", "") if button is not None else ""
                if button_state.casefold() == "suppressed":
                    states.append("button-suppressed")
                elif button_state.casefold() == "restricted":
                    states.append("button-restricted")
                if states:
                    status = ";".join(states)
                if not req_names:
                    use = ""
                    show = ""
                if condition_gaps:
                    gaps.append(condition_gaps)
                    states.append("unresolved-requirement")
                    status = ";".join(states)
                actions.append({
                    "profile": profile, "race": race, "action": kind,
                    "producer_id": producer_id, "producer_layer": producer["origin"],
                    "ability_id": ability_id, "ability_class": ability["class"],
                    "ability_layer": ability["origin"], "command_slot": command_slot,
                    "button_id": button_id, "button_state": button_state,
                    "button_defined": button_defined,
                    "output_kind": output_kind, "output_id": target, "output_layer": target_layer,
                    "requirements_use": use, "requirements_show": show,
                    "requirements_use_tree": use_roots, "requirements_show_tree": show_roots,
                    "use_references": use_refs, "show_references": show_refs,
                    "status": status, "unresolved": "; ".join(gaps),
                })
    actions.sort(key=lambda row: (row["race"], row["producer_id"].casefold(), row["action"],
                                  row["output_id"].casefold(), row["ability_id"].casefold()))
    buildings = []
    for ident, info in unit_info.items():
        if info["categories"].get("ObjectFamily", "").casefold() in {"structure", "building"} or \
                info["categories"].get("ObjectType", "").casefold() in {"structure", "building"}:
            buildings.append({"profile": profile, "race": info["race"], "building_id": ident,
                              "layer": info["origin"], "object_family": info["categories"].get("ObjectFamily", ""),
                              "object_type": info["categories"].get("ObjectType", "")})
    buildings.sort(key=lambda row: (row["race"], row["building_id"].casefold()))
    return {"profile": profile, "roots": [p.relative_to(catalogs.data).as_posix() for p in catalogs.roots(profile)],
            "actions": actions, "buildings": buildings}


CSV_FIELDS = ["profile", "race", "action", "producer_id", "producer_layer", "ability_id",
              "ability_class", "ability_layer", "command_slot", "button_id", "button_state", "button_defined",
              "output_kind", "output_id", "output_layer", "requirements_use", "requirements_show",
              "requirements_use_tree", "requirements_show_tree", "use_references", "show_references",
              "status", "unresolved"]


def write_csv(path: Path, rows: list[dict[str, Any]], fields: list[str]) -> None:
    with path.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        for row in rows:
            writer.writerow({key: json.dumps(value, ensure_ascii=False, separators=(",", ":"))
                             if isinstance(value, (dict, list)) else value
                             for key, value in row.items()})


def html_report(report: dict[str, Any]) -> str:
    template = Path(__file__).parent / "templates" / "sc2_tech_tree_report.html"
    source = template.read_text(encoding="utf-8")
    payload = json.dumps({"source_version": report["source_version"],
                          "profiles": report["profiles"], "profile_basis": report["profile_basis"],
                          "actions": report["actions"]},
                         ensure_ascii=False)
    payload = payload.replace("&", "\\u0026").replace("<", "\\u003c").replace(">", "\\u003e")
    if source.count("__REPORT_JSON__") != 1:
        raise AuditInputError(f"{template}: expected exactly one report data marker")
    return source.replace("__REPORT_JSON__", payload)


def selected_profiles(liberty_only: bool) -> dict[str, list[str]]:
    names = ("Liberty MP", "Liberty 5-layer") if liberty_only else tuple(PROFILES)
    return {name: PROFILES[name] for name in names}


def build_report(data: Path, mpqtool: Path, source_version: str | None = None,
                 liberty_only: bool = False) -> dict[str, Any]:
    if not data.is_dir():
        raise AuditInputError(f"data directory not found: {data}")
    if not mpqtool.is_file():
        raise AuditInputError(f"mpqtool not found: {mpqtool}")
    catalogs = Catalogs(data, mpqtool)
    profile_roots = selected_profiles(liberty_only)
    profiles = [build_profile(catalogs, name) for name in profile_roots]
    return {"source_version": source_version,
            "method": "catalog references; profile roots are applied in listed order; no runtime behavior inferred",
            "profiles": {profile["profile"]: profile["roots"] for profile in profiles},
            "profile_basis": {name: PROFILE_BASIS[name] for name in profile_roots},
            "actions": [action for profile in profiles for action in profile["actions"]],
            "buildings": [building for profile in profiles for building in profile["buildings"]],
            "diagnostics": catalogs.diagnostics}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-data", required=True, type=Path, help="retail SC2 archive tree")
    parser.add_argument("--mpqtool", type=Path, default=Path("build/bin/mpqtool"))
    parser.add_argument("--source-version", help="explicit source build/version label; omitted means unknown")
    parser.add_argument("--liberty-only", action="store_true",
                        help="analyze Liberty MP and the configured Liberty five-layer profile only")
    parser.add_argument("--out-dir", required=True, type=Path, help="new output directory")
    args = parser.parse_args(argv)
    out = args.out_dir.resolve()
    if out.exists():
        parser.error(f"output directory already exists: {out}")
    try:
        report = build_report(args.data.resolve(), args.mpqtool.resolve(), args.source_version,
                              args.liberty_only)
    except (AuditInputError, OSError, subprocess.SubprocessError) as error:
        print(f"sc2_tech_tree_audit: error: {error}", file=sys.stderr)
        return 2
    out.mkdir(parents=True)
    actions = report["actions"]
    write_csv(out / "producer-actions.csv", actions, CSV_FIELDS)
    write_csv(out / "buildings.csv", report["buildings"],
              ["profile", "race", "building_id", "layer", "object_family", "object_type"])
    (out / "profiles.json").write_text(json.dumps({"source_version": report["source_version"],
        "profile_basis": report["profile_basis"], "profiles": report["profiles"],
        "diagnostics": report["diagnostics"]}, indent=2, ensure_ascii=False) + "\n")
    liberty_buildings = sorted({row["building_id"] for row in report["buildings"]
                                if row["profile"] == "Liberty 5-layer"})
    (out / "liberty-engine-building-ids.txt").write_text("\n".join(liberty_buildings) + "\n")
    engine_rows = [row for row in report["buildings"] if row["profile"] == "Liberty 5-layer"]
    race_order = ["Terran", "Protoss", "Zerg"]
    race_counts = {race: sum(row["race"] == race for row in engine_rows) for race in race_order}
    manifest_lines = ["#counts|" + "|".join(str(race_counts[race]) for race in race_order)]
    manifest_lines.extend(f"{race}|{row['building_id']}" for race in race_order
                          for row in sorted(engine_rows, key=lambda item: item["building_id"].casefold())
                          if row["race"] == race)
    (out / "liberty-engine-building-roster.txt").write_text("\n".join(manifest_lines) + "\n")
    (out / "index.html").write_text(html_report(report), encoding="utf-8")
    counts = {}
    for profile in report["profiles"]:
        rows = [row for row in actions if row["profile"] == profile]
        counts[profile] = {race: sum(row["race"] == race for row in rows) for race in RACES.values()}
    print(json.dumps({"output": str(out), "action_rows": len(actions), "building_rows": len(report["buildings"]),
                      "building_ids_liberty_5layer": len(liberty_buildings), "action_rows_by_profile_race": counts,
                      "diagnostics": len(report["diagnostics"])}, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
