#!/usr/bin/env python3
"""Audit per-map reachable Galaxy calls against retail declarations and host bindings.

Inputs are a tree of extracted MapScript.galaxy files and a tree that preserves
CASC virtual paths. Include resolution is case-insensitive and uses explicit
profile package order. Unresolved or ambiguous inputs are reported and return
nonzero status.
"""
from __future__ import annotations

import argparse
import json
import pathlib
import re
import sys
from collections import defaultdict
from typing import Any

import galaxy_audit as ga

PRIORITY = {
    "Liberty": ["campaigns/libertystory.sc2campaign", "mods/liberty.sc2mod",
                "mods/libertymulti.sc2mod", "mods/core.sc2mod"],
    "Swarm": ["campaigns/swarmstory.sc2campaign", "mods/swarm.sc2mod",
              "mods/swarmmulti.sc2mod", "campaigns/libertystory.sc2campaign",
              "campaigns/liberty.sc2campaign", "mods/liberty.sc2mod",
              "mods/libertymulti.sc2mod", "mods/core.sc2mod"],
    "Void": ["campaigns/voidstory.sc2campaign", "mods/void.sc2mod",
             "mods/voidmulti.sc2mod", "campaigns/swarmstory.sc2campaign",
             "campaigns/libertystory.sc2campaign", "campaigns/swarm.sc2campaign",
             "campaigns/liberty.sc2campaign", "mods/swarm.sc2mod",
             "mods/swarmmulti.sc2mod", "mods/liberty.sc2mod",
             "mods/libertymulti.sc2mod", "mods/core.sc2mod"],
    "Nova": ["mods/void.sc2mod", "mods/voidmulti.sc2mod",
             "campaigns/voidstory.sc2campaign", "mods/novastoryassets.sc2mod",
             "campaigns/swarmstory.sc2campaign", "campaigns/libertystory.sc2campaign",
             "campaigns/swarm.sc2campaign", "campaigns/liberty.sc2campaign",
             "mods/swarm.sc2mod", "mods/swarmmulti.sc2mod", "mods/liberty.sc2mod",
             "mods/libertymulti.sc2mod", "mods/missionpacks/novacampaign.sc2mod",
             "mods/missionpacks/campaigncommon.sc2mod", "mods/challenges.sc2mod",
             "mods/core.sc2mod"],
}
INCLUDE = re.compile(r'(?m)^\s*include\s+"([^"\n]+)"')
# Keep the declaration text: ABI review needs return type and parameter order,
# not only the native name.
NATIVE = re.compile(r'(?m)^\s*native\s+(\w+)\s+(\w+)\s*\(([^)]*)\)\s*;')
CONSTANT = re.compile(r'(?m)^\s*const\s+int\s+(c_(?:unitProp|unitState|heightMap|unitFlag|unitAttribute)\w*)\s*=\s*(-?\d+)\s*;')
TRIGGER = re.compile(r'TriggerCreate\s*\(\s*"(\w+)"')


class AuditInputError(Exception):
    """An input path is missing, empty, ambiguous, or unreadable."""


def collect_native_signatures(files: list[pathlib.Path], galaxy_root: pathlib.Path,
                              text_cache: dict[pathlib.Path, str]) -> dict[str, dict[str, Any]]:
    signatures: dict[str, dict[str, Any]] = {}
    for path in files:
        relative = path.relative_to(galaxy_root).as_posix()
        source = load_text(path, text_cache)
        masked = ga.TOKEN.sub(lambda match: " " * len(match[0]), source)
        for match in NATIVE.finditer(masked):
            return_type, name, params = match.groups()
            signature = {"return_type": return_type, "parameters": params.strip()}
            normalized_params = re.sub(r"\s+", " ", params.strip())
            normalized_params = re.sub(r"\b(\w+)\s+(\w+)(?=\s*(?:,|$))", r"\1", normalized_params)
            normalized_params = re.sub(r"\s*,\s*", ",", normalized_params)
            existing = signatures.get(name)
            if existing is not None and existing["_normalized"] != (return_type, normalized_params):
                raise AuditInputError(f"conflicting native declarations for {name}: {existing['declared_in']} and {relative}")
            if existing is None:
                signatures[name] = {**signature, "_normalized": (return_type, normalized_params), "declared_in": relative, "declaration_count": 1}
            else:
                existing["declaration_count"] += 1
    return signatures


def host_bindings(host_root: pathlib.Path) -> dict[str, dict[str, str]]:
    found: dict[str, dict[str, str]] = {}
    for path in sorted(host_root.glob('*.[ch]')):
        text = ga.TOKEN.sub(lambda match: match[0] if match[0].startswith('"') else " " * len(match[0]), path.read_text(encoding='utf-8'))
        for native, symbol in re.findall(r'\{\s*"(\w+)"\s*,\s*(\w+)\s*}', text):
            relative = str(path.relative_to(host_root))
            old = found.get(native)
            if old:
                raise AuditInputError(f"duplicate host declaration for {native}: {old['source_file']}:{old['symbol']} and {relative}:{symbol}")
            found[native] = {"symbol": symbol, "source_file": relative}
    return found


def implementation_files(host_root: pathlib.Path, bindings: dict[str, dict[str, str]]) -> None:
    sources = {p.name: code_only(p.read_text(encoding="utf-8")) for p in sorted(host_root.glob("*.[ch]"))}
    definitions: dict[str, list[str]] = defaultdict(list)
    for filename, source in sources.items():
        for symbol in re.findall(r"\b(sc2_\w+)\s*\([^;{}]*\)\s*\{", source):
            definitions[symbol].append(filename)
    table_file = "galaxy_datatable.h"
    if table_file in sources:
        for name in re.findall(r"\bSC2_DT_(?:INT|BOOL|HANDLE|STRING)\s*\(\s*(\w+)", sources[table_file]):
            definitions[f"sc2_DataTableGet{name}"].append(table_file)
            definitions[f"sc2_DataTableSet{name}"].append(table_file)
        for name in ("Fixed",):
            definitions[f"sc2_DataTableGet{name}"].append(table_file)
            definitions[f"sc2_DataTableSet{name}"].append(table_file)
    for record in bindings.values():
        symbol = record["symbol"]
        candidates = sorted(set(definitions.get(symbol, [])))
        record["implementation_file"] = candidates[0] if len(candidates) == 1 else None


def engine_field_model(files: list[pathlib.Path], galaxy_root: pathlib.Path,
                       text_cache: dict[pathlib.Path, str],
                       signatures: dict[str, dict[str, Any]] | None = None) -> dict[str, Any]:
    signatures = signatures if signatures is not None else collect_native_signatures(files, galaxy_root, text_cache)
    values: dict[str, dict[str, dict[str, Any]]] = {"unit_property": {}, "unit_state": {}, "height_map_selector": {}, "unit_flag": {}, "unit_attribute": {}}
    for path in files:
        source = load_text(path, text_cache)
        masked = ga.TOKEN.sub(lambda token: " " * len(token[0]), source)
        for match in CONSTANT.finditer(masked):
            name, value = match.groups()
            domain = ("unit_property" if name.startswith("c_unitProp") else
                      "unit_state" if name.startswith("c_unitState") else
                      "height_map_selector" if name.startswith("c_heightMap") else
                      "unit_flag" if name.startswith("c_unitFlag") else "unit_attribute")
            line_end = source.find("\n", match.end())
            tail = source[match.end():line_end if line_end >= 0 else len(source)]
            read_only = bool(re.search(r"//\s*Read-only\b", tail, re.IGNORECASE))
            record = {"value": int(value), "read_only": read_only, "comment": tail.strip().removeprefix("//").strip() if tail.strip().startswith("//") else ""}
            old = values[domain].get(name)
            if old is not None and old != record:
                raise AuditInputError(f"conflicting selector declarations for {name}")
            values[domain][name] = record
    methods = {
        "unit_property": sorted(name for name in signatures if name.startswith("Unit") and
                                 re.search(r"(?:Property|Life|Energy|Shield|Vitality|Supply|Kill|Height|Movement|Turn|Resource|XP|Level|Bounty|Armor)", name)),
        "unit_state": sorted(name for name in signatures if name.startswith("Unit") and
                             re.search(r"(?:State|Alive|Valid|Dead|Selectable|Targetable|Idle|Paused|Hidden|Cloak|Stasis|Transport|Suppressed)", name)),
        "height_map_selector": sorted(name for name in signatures if re.search(r"(?:Height|Terrain|Cliff|Ramp)", name)),
        "unit_flag": sorted(name for name in signatures if re.search(r"(?:UnitTypeTestFlag|UnitTypeSetFlag|UnitTypeClearFlag)", name)),
        "unit_attribute": sorted(name for name in signatures if re.search(r"(?:UnitTypeTestAttribute|UnitWeaponDamage)", name)),
        "game_clock": sorted(name for name in signatures if re.search(r"(?:Time|Clock|DayNight|Elapsed|GameLoop|Frame)", name)),
        "weather_environment": sorted(name for name in signatures if re.search(r"(?:Weather|Environment|Fog|Wind|Lighting|Sky|Atmosphere)", name)),
        "data_table": sorted(name for name in signatures if name.startswith("DataTable")),
        "bitmask_and_flags": sorted(name for name in signatures if re.search(r"(?:Flag|Mask|State|Property|Option|Filter)", name)),
    }
    by_domain: dict[str, dict[str, Any]] = {}
    for domain, constants in values.items():
        prefix = {"unit_property": "c_unitProp", "unit_state": "c_unitState", "height_map_selector": "c_heightMap", "unit_flag": "c_unitFlag", "unit_attribute": "c_unitAttribute"}[domain]
        selectors = [{"selector": selector, "value": item["value"], "field": selector[len(prefix):],
                      "read_only": item["read_only"], "comment": item["comment"]}
                     for selector, item in sorted(constants.items(), key=lambda item: (item[1]["value"], item[0]))]
        by_domain[domain] = {"selectors": selectors, "api_methods": methods[domain]}
    for domain in ("game_clock", "weather_environment", "data_table", "bitmask_and_flags"):
        by_domain[domain] = {"selectors": [], "api_methods": methods[domain]}
    property_getters = sorted(name for name in methods["unit_property"] if re.search(r"(?:Get|Is)", name))
    property_setters = sorted(name for name in methods["unit_property"] if re.search(r"Set", name))
    by_domain["unit_property"]["getter_candidates"] = property_getters
    by_domain["unit_property"]["setter_candidates"] = property_setters
    getters = {re.sub(r"(?:Get|Is)", "", name, count=1) for name in property_getters}
    setters = {re.sub(r"Set", "", name, count=1) for name in property_setters}
    by_domain["unit_property"]["paired_suffixes"] = sorted(getters & setters)
    return {"source": "retail declarations and selector names; API families are inferred lexically and do not establish runtime semantics",
            "domains": by_domain,
            "ambiguities": ["Selectors describe native API domains; they do not prove corresponding host storage fields.",
                            "height-map selector names are retained as selectors and are not represented as unit fields."]}


def profile_for(relative: pathlib.Path) -> str:
    parts = [part.casefold() for part in relative.parts]
    if any("nova" in part for part in parts):
        return "Nova"
    if any(part.startswith("swarm") for part in parts):
        return "Swarm"
    if any(part.startswith("void") for part in parts):
        return "Void"
    if any(part.startswith("liberty") for part in parts):
        return "Liberty"
    raise AuditInputError(f"cannot infer a profile from map path {relative}")


def package_for(path: pathlib.Path, root: pathlib.Path) -> str | None:
    relative = path.relative_to(root).as_posix().casefold()
    for package in PRIORITY["Nova"] + PRIORITY["Void"] + PRIORITY["Swarm"] + PRIORITY["Liberty"]:
        if relative.startswith(package + "/"):
            return package
    return None


def index_files(root: pathlib.Path) -> tuple[list[pathlib.Path], dict[str, pathlib.Path],
                                               dict[str, list[pathlib.Path]],
                                               dict[str, list[pathlib.Path]]]:
    files = sorted(path for path in root.rglob("*") if path.is_file() and path.suffix.casefold() == ".galaxy")
    by_relative: dict[str, pathlib.Path] = {}
    by_name: dict[str, list[pathlib.Path]] = defaultdict(list)
    by_trigger: dict[str, list[pathlib.Path]] = defaultdict(list)
    for path in files:
        relative = path.relative_to(root).as_posix().casefold()
        if relative in by_relative:
            raise AuditInputError(f"case-insensitive virtual path collision: {relative}")
        by_relative[relative] = path
        by_name[path.name.casefold()].append(path)
        marker = "/base.sc2data/triggerlibs/"
        if marker in relative:
            by_trigger[relative.split(marker, 1)[1]].append(path)
    if not files:
        raise AuditInputError(f"no .galaxy files under {root}")
    return files, by_relative, by_name, by_trigger


def resolve_map_script(script: pathlib.Path, maps_root: pathlib.Path,
                       galaxy_root: pathlib.Path, all_by_relative: dict[str, pathlib.Path],
                       all_files: list[pathlib.Path]) -> pathlib.Path:
    relative = script.relative_to(maps_root)
    direct = all_by_relative.get(relative.as_posix().casefold())
    if direct is not None:
        return direct
    profile = profile_for(relative)
    parts = [part.casefold() for part in relative.parts]
    package_part = next((part for part in parts if part.startswith(("liberty", "swarm", "void", "novastoryassets"))), None)
    if package_part is None:
        raise AuditInputError(f"cannot map extracted script to a retail virtual path: {relative}")
    package = {"Liberty": "campaigns/liberty.sc2campaign", "Swarm": "campaigns/swarm.sc2campaign",
               "Void": "campaigns/void.sc2campaign", "Nova": "mods/novastoryassets.sc2mod"}[profile]
    package_index = parts.index(package_part)
    map_name = next((part for part in parts[package_index + 1:] if part != "mapscript.galaxy"), None)
    if map_name is None:
        raise AuditInputError(f"cannot determine map directory for {relative}")
    suffix = f"/{map_name}.sc2map/mapscript.galaxy"
    matches = [path for path in all_files
               if path.relative_to(galaxy_root).as_posix().casefold().startswith(package + "/")
               and path.relative_to(galaxy_root).as_posix().casefold().endswith(suffix)]
    if len(matches) != 1:
        raise AuditInputError(f"expected one retail MapScript for {relative}; found {len(matches)}")
    return matches[0]


def resolve_include(include: str, owner: pathlib.Path, map_dir: pathlib.Path, profile: str,
                    root: pathlib.Path, by_relative: dict[str, pathlib.Path],
                    by_name: dict[str, list[pathlib.Path]],
                    by_trigger: dict[str, list[pathlib.Path]]) -> tuple[pathlib.Path | None, list[pathlib.Path]]:
    normalized = include.replace("\\", "/").strip("/").casefold()
    filename = normalized.rsplit("/", 1)[-1]
    if not filename.endswith(".galaxy"):
        filename += ".galaxy"
    if normalized.startswith("triggerlibs/"):
        relative = normalized[len("triggerlibs/"):]
        if not relative.endswith(".galaxy"):
            relative += ".galaxy"
        candidates = by_trigger.get(relative, [])
    else:
        local_dir = owner.parent.relative_to(root).as_posix().casefold()
        local = by_relative.get(f"{local_dir}/{filename}")
        if local is None:
            local = by_relative.get(f"{map_dir.relative_to(root).as_posix().casefold()}/{filename}")
        if local is not None:
            return local, []
        candidates = by_name.get(filename, [])
    for package in PRIORITY[profile]:
        selected = [path for path in candidates if package_for(path, root) == package]
        if len(selected) == 1:
            alternatives = [path for path in candidates if path != selected[0]]
            return selected[0], alternatives
        if len(selected) > 1:
            raise AuditInputError(f"ambiguous {include} within profile package {package}: " +
                                  ", ".join(str(path.relative_to(root)) for path in selected))
    if len(candidates) == 1:
        return candidates[0], []
    if not candidates:
        return None, []
    raise AuditInputError(f"no profile layer resolves include {include} for {profile}")


def load_text(path: pathlib.Path, cache: dict[pathlib.Path, str]) -> str:
    if path not in cache:
        try:
            text = path.read_text(encoding="utf-8-sig")
        except OSError as error:
            raise AuditInputError(f"cannot read {path}: {error}") from error
        if not text.strip():
            raise AuditInputError(f"empty Galaxy input: {path}")
        cache[path] = text
    return cache[path]


def code_only(text: str) -> str:
    """Mask strings and comments before extracting ordinary function calls."""
    return ga.TOKEN.sub(lambda match: " " * len(match[0]), text)


def audit_map(script: pathlib.Path, maps_root: pathlib.Path, galaxy_root: pathlib.Path,
              all_files: list[pathlib.Path], by_relative: dict[str, pathlib.Path],
              by_name: dict[str, list[pathlib.Path]], by_trigger: dict[str, list[pathlib.Path]],
              registry: dict[str, str], placeholder_symbols: set[str], native_declarations: set[str],
              text_cache: dict[pathlib.Path, str]) -> dict[str, Any]:
    relative = script.relative_to(maps_root)
    profile = profile_for(relative)
    virtual = resolve_map_script(script, maps_root, galaxy_root, by_relative, all_files)
    map_dir = virtual.parent
    ordered_libraries: list[pathlib.Path] = []
    unresolved: list[str] = []
    alternatives: dict[str, list[str]] = {}
    pending = [(name, virtual) for name in INCLUDE.findall(load_text(script, text_cache))]
    seen: set[pathlib.Path] = {virtual}
    while pending:
        include, owner = pending.pop(0)
        found, other_candidates = resolve_include(include, owner, map_dir, profile, galaxy_root,
                                                  by_relative, by_name, by_trigger)
        if found is None:
            unresolved.append(include)
            continue
        if other_candidates:
            alternatives[include] = [path.relative_to(galaxy_root).as_posix() for path in other_candidates]
        if found in seen:
            continue
        seen.add(found)
        ordered_libraries.append(found)
        pending.extend((child, found) for child in INCLUDE.findall(load_text(found, text_cache)))
    if unresolved:
        return {"map_script": relative.as_posix(), "profile": profile,
                "virtual_map_script": virtual.relative_to(galaxy_root).as_posix(),
                "unresolved_includes": sorted(set(unresolved)),
                "resolved_library_files": [path.relative_to(galaxy_root).as_posix() for path in ordered_libraries],
                "include_alternatives": alternatives}
    all_sources = [*ordered_libraries, virtual]
    functions: dict[str, str] = {}
    duplicate_functions: set[str] = set()
    source_texts = [load_text(path, text_cache) for path in all_sources]
    combined = "\n".join(source_texts)
    for text in source_texts:
        for name, body in ga.bodies(text):
            if name in functions:
                duplicate_functions.add(name)
            functions[name] = body
    roots = {"InitMap"} | set(TRIGGER.findall(ga.clean(combined)))
    reachable: set[str] = set()
    calls: set[str] = set()
    pending_functions = list(roots)
    while pending_functions:
        name = pending_functions.pop()
        if name in reachable or name not in functions:
            continue
        reachable.add(name)
        children = set(ga.CALL.findall(code_only(functions[name]))) - ga.KEYWORDS
        calls.update(children)
        pending_functions.extend(children)
    external = calls - functions.keys()
    declared_reachable = external & native_declarations
    missing_declared = declared_reachable - registry.keys()
    placeholders = {name for name in declared_reachable & registry.keys()
                    if registry[name] in placeholder_symbols}
    return {
        "map_script": relative.as_posix(), "profile": profile,
        "virtual_map_script": virtual.relative_to(galaxy_root).as_posix(),
        "resolved_library_files": [path.relative_to(galaxy_root).as_posix() for path in ordered_libraries],
        "unresolved_includes": [], "include_alternatives": alternatives,
        "reachable_functions": len(reachable),
        "reachable_declared_natives": sorted(declared_reachable),
        "missing_declared_natives": sorted(missing_declared),
        "reachable_placeholder_natives": sorted(placeholders),
        "missing_bindings": sorted(external - registry.keys()),
        "duplicate_function_definitions": sorted(duplicate_functions),
    }


def build_report(maps_root: pathlib.Path, galaxy_root: pathlib.Path) -> dict[str, Any]:
    all_files, by_relative, by_name, by_trigger = index_files(galaxy_root)
    scripts = sorted(path for path in maps_root.rglob("*")
                     if path.is_file() and path.name.casefold() == "mapscript.galaxy")
    if not scripts:
        raise AuditInputError(f"no MapScript.galaxy inputs under {maps_root}")
    native_files = [path for path in all_files if path.name.casefold() == "natives.galaxy"]
    if not native_files:
        raise AuditInputError("retail Galaxy input does not contain natives.galaxy")
    native_declarations: set[str] = set()
    declarations_by_path: dict[str, set[str]] = {}
    text_cache: dict[pathlib.Path, str] = {}
    for path in all_files:
        source = load_text(path, text_cache)
        masked = ga.TOKEN.sub(lambda match: " " * len(match[0]), source)
        names = {match[2] for match in NATIVE.finditer(masked)}
        declarations_by_path[path.relative_to(galaxy_root).as_posix().casefold()] = names
        native_declarations.update(names)
    core_path = "mods/core.sc2mod/base.sc2data/triggerlibs/natives.galaxy"
    gamedata_path = "mods/core.sc2mod/base.sc2data/triggerlibs/gamedata/gamedataallnatives.galaxy"
    if core_path not in declarations_by_path or gamedata_path not in declarations_by_path:
        raise AuditInputError("retail Core profile is missing natives.galaxy or GameDataAllNatives.galaxy")
    core_declarations = declarations_by_path[core_path]
    other_declarations = set().union(*(names for path, names in declarations_by_path.items()
                                        if path != core_path))
    placeholder_symbols = ga.placeholders()
    host_root = ga.HOST
    signatures = collect_native_signatures(all_files, galaxy_root, text_cache)
    bindings = host_bindings(host_root)
    implementation_files(host_root, bindings)
    registry = {name: binding["symbol"] for name, binding in bindings.items()}
    reports = [audit_map(script, maps_root, galaxy_root, all_files, by_relative,
                         by_name, by_trigger, registry, placeholder_symbols,
                         native_declarations, text_cache) for script in scripts]
    overlap = sorted(core_declarations & other_declarations)
    host_core = core_declarations & registry.keys()
    host_all = native_declarations & registry.keys()
    field_model = engine_field_model(all_files, galaxy_root, text_cache, signatures)
    reachable_union = set().union(*(set(item.get("reachable_declared_natives", [])) for item in reports))
    for domain in field_model["domains"].values():
        domain["reachable_method_count"] = len(set(domain["api_methods"]) & reachable_union)
    return {
        "map_count": len(reports),
        "retail_galaxy_file_count": len(all_files),
        "native_declarations": {
            "natives_galaxy": len(core_declarations),
            "game_data_all_natives_direct": len(declarations_by_path[gamedata_path]),
            "all_retail_galaxy_files_union": len(native_declarations),
            "outside_natives_galaxy_unique": len(native_declarations - core_declarations),
            "overlap_name_count": len(overlap),
            "overlap_names": overlap,
        },
        "host_registry": {
            "registered_names": len(registry),
            "registered_from_natives_galaxy": len(host_core),
            "unregistered_from_natives_galaxy": len(core_declarations - registry.keys()),
            "placeholder_candidates_from_natives_galaxy": sum(registry[name] in placeholder_symbols for name in host_core),
            "registered_from_all_retail_galaxy_files": len(host_all),
            "unregistered_from_all_retail_galaxy_files": len(native_declarations - registry.keys()),
            "placeholder_candidates_from_all_retail_galaxy_files": sum(registry[name] in placeholder_symbols for name in host_all),
        },
        "signature_inventory": {
            name: {key: value for key, value in {**signature, "registration_status": ("placeholder_candidate" if name in bindings and registry[name] in placeholder_symbols
                                                         else "registered" if name in bindings else "missing"),
                   "registered_symbol": bindings.get(name, {}).get("symbol"),
                   "host_registration_file": bindings.get(name, {}).get("source_file"),
                   "host_source_file": bindings.get(name, {}).get("implementation_file"),
                   "placeholder_candidate": bool(registry.get(name) in placeholder_symbols)}.items() if key != "_normalized"}
            for name, signature in sorted(signatures.items())
        },
        "engine_field_model": field_model,
        "reports": reports,
    }


def native_family(name: str) -> str:
    """Return the leading API family token used by native names."""
    if name in {"ACos", "ATan", "AbsF", "AbsI", "AngleBetweenPoints", "Ceiling", "Cos",
                "DistanceBetweenPoints", "Floor", "FloorI", "MaxF", "MaxI", "MidPoint",
                "MinF", "MinI", "Pow", "Sin", "SquareRoot", "Tan"}:
        return "Math"
    acronym = re.match(r"^[A-Z]+(?=[A-Z][a-z])", name)
    if acronym:
        return acronym.group(0)
    word = re.match(r"^[A-Z][a-z]*", name)
    return word.group(0) if word else "Other"


def coverage_summary(report: dict[str, Any]) -> dict[str, Any]:
    """Summarize a unique map union; duplicate map reachability counts once."""
    if not isinstance(report, dict) or not isinstance(report.get("reports"), list) or not isinstance(report.get("signature_inventory"), dict):
        raise ValueError("audit report is missing reports or signature_inventory")
    if not isinstance(report.get("map_count"), int) or report["map_count"] != len(report["reports"]):
        raise ValueError("audit report map_count does not match reports")
    reachable: set[str] = set()
    for row in report["reports"]:
        names=row.get("reachable_declared_natives") if isinstance(row,dict) else None
        if not isinstance(names,list) or any(not isinstance(name,str) for name in names):
            raise ValueError("audit report has an invalid reachable native list")
        reachable.update(names)
    inventory = report["signature_inventory"]
    for name in reachable:
        record=inventory.get(name)
        if not isinstance(record,dict) or record.get("registration_status") not in {"registered","placeholder_candidate","missing"}:
            raise ValueError(f"audit report has invalid registration status for {name}")
    summary: dict[str, Any] = {
        "map_count": report.get("map_count", 0), "reachable": len(reachable),
        "registered": 0, "candidates": [], "missing": [], "families": {},
    }
    by_family: dict[str, set[str]] = defaultdict(set)
    for name in reachable:
        by_family[native_family(name)].add(name)
        status = inventory[name]["registration_status"]
        if status != "missing":
            summary["registered"] += 1
        if status == "placeholder_candidate":
            summary["candidates"].append(name)
        elif status == "missing":
            summary["missing"].append(name)
    for family, names in sorted(by_family.items()):
        candidates = sorted(n for n in names if inventory[n]["registration_status"] == "placeholder_candidate")
        missing = sorted(n for n in names if inventory[n]["registration_status"] == "missing")
        summary["families"][family] = {
            "reachable": len(names), "registered": len(names)-len(missing),
            "candidates": len(candidates), "missing": len(missing),
        }
    summary["candidates"].sort(); summary["missing"].sort()
    return summary


def format_coverage_summary(report: dict[str, Any]) -> str:
    summary = coverage_summary(report)
    registry = report.get("host_registry", {})
    declarations = report.get("native_declarations", {})
    lines = [
        "## Current Reachable Native Coverage",
        "",
        f"The static union covers {summary['map_count']} maps and {summary['reachable']} unique reachable declarations. "
        f"{summary['registered']} have host registrations, including {len(summary['candidates'])} heuristic candidates. "
        f"{len(summary['missing'])} have no host binding. Across all retail Galaxy sources there are "
        f"{declarations.get('all_retail_galaxy_files_union', 0)} unique declarations; "
        f"{registry.get('registered_from_all_retail_galaxy_files', 0)} names are registered and "
        f"{registry.get('unregistered_from_all_retail_galaxy_files', 0)} are unregistered. "
        "Registration does not establish signature or behavioral support.",
        "",
        "| Family | Reachable | Registered | Candidate | Unregistered |",
        "|---|---:|---:|---:|---:|",
    ]
    for family, row in summary["families"].items():
        lines.append(f"| {family} | {row['reachable']} | {row['registered']} | {row['candidates']} | {row['missing']} |")
    for key, title in (("missing", "Reachable names with no host binding"),
                       ("candidates", "Reachable registered heuristic candidates")):
        grouped: dict[str, list[str]] = defaultdict(list)
        for name in summary[key]: grouped[native_family(name)].append(name)
        lines.extend(["", f"### {title}", "", "<details markdown=\"1\">",
                      f"<summary>{len(summary[key])} names, grouped by API family</summary>", ""])
        for family in sorted(grouped):
            lines.append(f"- **{family}:** " + ", ".join(f"`{name}`" for name in sorted(grouped[family])))
        lines.extend(["", "</details>"])
    return "\n".join(lines) + "\n"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--maps-root", type=pathlib.Path)
    parser.add_argument("--galaxy-root", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    parser.add_argument("--summary-from-json", type=pathlib.Path,
                        help="format an existing frozen audit report without re-auditing source files")
    parser.add_argument("--summary-output", type=pathlib.Path,
                        help="write deterministic Markdown family counts and reachable name lists")
    args = parser.parse_args(argv)
    if args.summary_from_json:
        if not args.summary_output:
            parser.error("--summary-from-json requires --summary-output")
        try:
            report=json.loads(args.summary_from_json.read_text())
        except (OSError,json.JSONDecodeError) as error:
            parser.error(f"cannot read audit JSON: {error}")
        try:
            summary=format_coverage_summary(report)
        except ValueError as error:
            parser.error(str(error))
        args.summary_output.parent.mkdir(parents=True,exist_ok=True)
        args.summary_output.write_text(summary)
        return 0
    if not args.maps_root or not args.galaxy_root or not args.output:
        parser.error("--maps-root, --galaxy-root and --output are required for an audit")
    maps_root, galaxy_root, output = (path.resolve() for path in (args.maps_root, args.galaxy_root, args.output))
    if not maps_root.is_dir() or not galaxy_root.is_dir():
        parser.error("--maps-root and --galaxy-root must be existing directories")
    try:
        report = build_report(maps_root, galaxy_root)
    except AuditInputError as error:
        print(f"sc2_galaxy_map_audit: error: {error}", file=sys.stderr)
        return 2
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(report, indent=2) + "\n")
    if args.summary_output:
        args.summary_output.parent.mkdir(parents=True, exist_ok=True)
        args.summary_output.write_text(format_coverage_summary(report))
    unresolved = sum(len(item.get("unresolved_includes", [])) for item in report["reports"])
    for profile in sorted({item["profile"] for item in report["reports"]}):
        group = [item for item in report["reports"] if item["profile"] == profile]
        reaches = [item["reachable_functions"] for item in group if "reachable_functions" in item]
        natives = {name for item in group for name in item.get("reachable_declared_natives", [])}
        missing = {name for item in group for name in item.get("missing_declared_natives", [])}
        placeholders = {name for item in group for name in item.get("reachable_placeholder_natives", [])}
        print(f"{profile}: maps={len(group)} reach={min(reaches) if reaches else 0}..{max(reaches) if reaches else 0} "
              f"declared-native={len(natives)} registered={len(natives - missing)} "
              f"unregistered={len(missing)} placeholders={len(placeholders)} "
              f"unresolved-includes={sum(len(item.get('unresolved_includes', [])) for item in group)}")
    return 1 if unresolved else 0


if __name__ == "__main__":
    raise SystemExit(main())
