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
NATIVE = re.compile(r'(?m)^\s*native\s+\w+\s+(\w+)\s*\(')
TRIGGER = re.compile(r'TriggerCreate\s*\(\s*"(\w+)"')


class AuditInputError(Exception):
    """An input path is missing, empty, ambiguous, or unreadable."""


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
        names = set(NATIVE.findall(load_text(path, text_cache)))
        declarations_by_path[path.relative_to(galaxy_root).as_posix().casefold()] = names
        native_declarations.update(names)
    core_path = "mods/core.sc2mod/base.sc2data/triggerlibs/natives.galaxy"
    gamedata_path = "mods/core.sc2mod/base.sc2data/triggerlibs/gamedata/gamedataallnatives.galaxy"
    if core_path not in declarations_by_path or gamedata_path not in declarations_by_path:
        raise AuditInputError("retail Core profile is missing natives.galaxy or GameDataAllNatives.galaxy")
    core_declarations = declarations_by_path[core_path]
    other_declarations = set().union(*(names for path, names in declarations_by_path.items()
                                        if path != core_path))
    registry = ga.registry()
    placeholder_symbols = ga.placeholders()
    reports = [audit_map(script, maps_root, galaxy_root, all_files, by_relative,
                         by_name, by_trigger, registry, placeholder_symbols,
                         native_declarations, text_cache) for script in scripts]
    overlap = sorted(core_declarations & other_declarations)
    host_core = core_declarations & registry.keys()
    host_all = native_declarations & registry.keys()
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
        "reports": reports,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--maps-root", required=True, type=pathlib.Path)
    parser.add_argument("--galaxy-root", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    args = parser.parse_args(argv)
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
