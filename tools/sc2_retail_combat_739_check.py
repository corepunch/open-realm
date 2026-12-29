#!/usr/bin/env python3
"""Check typed retail evidence for SC2 combat issue 739."""
import argparse
import csv
import json
import math
import sys

import sc2_retail_combat_report_check as raw_check

KEY_FIELDS = ("profile", "race", "unit", "slot", "weapon")
OUTCOME_FIELDS = (*KEY_FIELDS, "outcome")
FACT_FIELDS = (*KEY_FIELDS, "outcome", "evidence")


def load_tsv(path, fields):
    with open(path, newline="", encoding="utf-8") as source:
        reader = csv.DictReader(source, delimiter="\t")
        if not reader.fieldnames or not set(fields).issubset(reader.fieldnames):
            raise ValueError(f"{path}: missing required TSV columns")
        rows = list(reader)
    return rows


def keyed(rows, path):
    result = {}
    for row in rows:
        key = tuple(row[name] for name in KEY_FIELDS)
        if key in result:
            raise ValueError(f"{path}: duplicate evidence key {key}")
        result[key] = row
    return result


def slot_keyed(rows, path):
    result = {}
    for row in rows:
        if row["slot"] == "-":
            continue
        key = (row["race"], row["unit"], row["slot"], row["weapon"])
        if key in result:
            raise ValueError(f"{path}: duplicate configured weapon slot {key}")
        result[key] = row
    return result


def facts(text):
    result = {}
    for item in text.split(";"):
        if not item:
            continue
        name, sep, value = item.partition("=")
        if not sep or not name or name in result:
            raise ValueError(f"invalid or duplicate evidence fact {item!r}")
        result[name] = value
    return result


def number(values, name):
    try:
        value = float(values[name])
    except (KeyError, ValueError) as error:
        raise ValueError(f"missing numeric evidence fact {name}") from error
    if not math.isfinite(value):
        raise ValueError(f"non-finite evidence fact {name}")
    return value


def truth(values, name):
    if values.get(name) not in ("1", "yes", "true"):
        raise ValueError(f"positive evidence fact {name} is absent")


def validate_provenance_inventory(provenance):
    if not provenance:
        raise ValueError("CASC provenance is required for catalog data gaps")
    if provenance.get("source_version") != "5.0.17.98310":
        raise ValueError("unexpected retail provenance version")
    if provenance.get("parse_errors"):
        raise ValueError("CASC provenance contains XML parse errors")
    expected_counts = {
        "catalog_xml_files_scanned": 3786,
        "profile_roots_scanned": 17,
        "weapondata_files_scanned": 49,
    }
    for field, expected in expected_counts.items():
        if provenance.get(field) != expected:
            raise ValueError(f"CASC provenance is incomplete: {field}={provenance.get(field)!r}, expected {expected}")
    if provenance.get("pinned_catalog_xml_files") != 3780 or \
            provenance.get("supplemental_catalog_xml_files") != 6 or \
            provenance["catalog_xml_files_scanned"] != provenance["pinned_catalog_xml_files"] + \
            provenance["supplemental_catalog_xml_files"]:
        raise ValueError("CASC XML inventory must retain the 3,780-file baseline and six scanned supplemental XML files")
    pinned_paths = provenance.get("pinned_catalog_xml_paths")
    supplemental_paths = provenance.get("supplemental_catalog_xml_paths")
    if pinned_paths is not None or supplemental_paths is not None:
        if not isinstance(pinned_paths, list) or not isinstance(supplemental_paths, list) or \
                len(pinned_paths) != 3780 or len(supplemental_paths) != 6 or \
                any("/gamedata/" not in "/" + path for path in pinned_paths) or \
                any("/gamedata/" in "/" + path for path in supplemental_paths):
            raise ValueError("CASC XML path inventory does not match the pinned directory census")
    if len(provenance.get("weapondata_paths", [])) != expected_counts["weapondata_files_scanned"]:
        raise ValueError("CASC provenance is missing WeaponData paths")
    weapon = provenance.get("infested_terran", {})
    stable_ids = provenance.get("stableid_unit_ids")
    if stable_ids is not None:
        ids = {row.get("name"): row for row in stable_ids}
        if ids.get("InfestorTerran", {}).get("id") != 7 or \
                ids.get("InfestorTerran", {}).get("friendlyname") != "Infested Terran" or \
                ids.get("InfestedTerran", {}).get("id") != 898:
            raise ValueError("retail StableID must distinguish InfestorTerran=7 from InfestedTerran=898")
    if weapon.get("script_files_scanned") != 1049:
        raise ValueError("CASC provenance is missing the complete Galaxy script scan")
    if weapon.get("script_api_line_counts", {}).get("weapon_mutations") != 0:
        raise ValueError("Galaxy scan found weapon reassignment or mutation")
    return weapon


def validate_case(expected, observed, provenance):
    outcome = expected["outcome"]
    values = facts(observed["evidence"])
    if observed["outcome"] != outcome:
        raise ValueError(f"outcome mismatch for {tuple(expected[name] for name in KEY_FIELDS)}")
    if outcome in {"direct_damage", "profile_damage", "area_damage"}:
        truth(values, "accepted")
        if number(values, "damage") <= 0:
            raise ValueError("damage evidence must be positive")
        if not values.get("target"):
            raise ValueError("damage evidence needs the observed target type")
        if outcome == "area_damage":
            if number(values, "area_hits") < 1 or number(values, "secondary_damage") <= 0 or \
                    number(values, "ally_damage") != 0:
                raise ValueError("area evidence needs a damaged secondary and untouched allied control")
            if expected["unit"].startswith("Lurker"):
                truth(values, "identities_match")
                expected_first_attack_ms = {"liberty": 2083, "swarm": 2000, "void": 2500}.get(observed["profile"])
                if expected_first_attack_ms is None or number(values, "first_attack_ms") != expected_first_attack_ms:
                    raise ValueError("Lurker evidence needs the authored first attack cooldown")
                if number(values, "area_hits") != 2 or \
                        number(values, "midpoint_damage") != number(values, "damage") or \
                        number(values, "secondary_damage") != number(values, "damage") or \
                        number(values, "low_damage") != 0:
                    raise ValueError("Lurker evidence needs exact primary, secondary, midpoint, and terrain-control results")
    elif outcome == "magazine_child_damage":
        truth(values, "accepted")
        truth(values, "owner_order")
        if not values.get("target") or number(values, "child_identity") <= 0 or \
                number(values, "loaded_before") <= 0 or number(values, "damage") <= 0:
            raise ValueError("magazine evidence needs a live child identity, loaded ammo and observed damage")
    elif outcome == "child_attack_damage":
        truth(values, "accepted")
        truth(values, "child_order")
        if not values.get("target") or number(values, "child_identity") <= 0 or number(values, "damage") <= 0:
            raise ValueError("child attack must cause damage")
    elif outcome == "periodic_damage":
        truth(values, "identity_match")
        if number(values, "periodic_hits") != 2 or number(values, "damage") <= 0 or \
                number(values, "period_ms") != 2210 or number(values, "removed_damage") != 0:
            raise ValueError("Leviathan evidence needs two identified impacts at 2210ms and a removed-behavior control")
    elif outcome == "interception":
        truth(values, "missile_launched")
        truth(values, "intercepted")
        truth(values, "insufficient_energy_rejected")
        if number(values, "energy_before") <= number(values, "energy_after"):
            raise ValueError("interception did not consume authored energy")
        if number(values, "target_impacts") != 0:
            raise ValueError("intercepted missile reached its original target")
    elif outcome == "tracking_only":
        truth(values, "command_accepted")
        truth(values, "cooldown_armed")
        if number(values, "yaw_delta") <= 0 or number(values, "target_damage") != 0:
            raise ValueError("tracking-only evidence must show rotation without damage")
    elif outcome == "periodic_projectile":
        truth(values, "cancelled")
        if number(values, "impacts") != 20 or number(values, "damage") != 0:
            raise ValueError("VileStream evidence needs 20 zero-damage impact events")
        if number(values, "post_cancel_impacts") != 0 or number(values, "period_ms") != 200:
            raise ValueError("VileStream cancellation or authored cadence was not verified")
    elif outcome == "projectile_lifecycle":
        truth(values, "projectile_launched")
        truth(values, "projectile_expired")
        if number(values, "launch_ms") != 2900 or number(values, "expires_ms") != 7900 or \
                number(values, "target_damage") != 0:
            raise ValueError("SporeCannon launch and authored expiry timing were not verified")
    elif outcome == "diagnosed_data_gap":
        if number(values, "definition_present") != 0 or number(values, "unit_link_count") != 1:
            raise ValueError("orphan evidence must show one unit link and no weapon definition")
        weapon = validate_provenance_inventory(provenance)
        if weapon.get("exact_weapon_definition_count") != 0 or weapon.get("unit_weapon_link_count") != 1:
            raise ValueError("CASC metadata does not prove the authored orphan link")
        unit_links = weapon.get("unit_weapon_links", [])
        if not any(row.get("unit_id") == "InfestedTerran" and row.get("link") == "InfestedTerran"
                   for row in unit_links):
            raise ValueError("CASC metadata does not identify the orphan CUnit link")
        entities = weapon.get("script_entity_constants", [])
        if not any(row.get("constant") == "c_ZU_InfestedTerran" and
                   row.get("value") == "InfestorTerran" for row in entities):
            raise ValueError("Galaxy metadata does not distinguish c_ZU_InfestedTerran from the orphan")
        if any(row.get("constant", "").startswith("c_UN_") and
               row.get("value") == "InfestedTerran" for row in entities):
            raise ValueError("Galaxy metadata unexpectedly aliases a c_UN constant to the orphan")
        weapon_constants = weapon.get("script_weapon_constants", [])
        if not any(row.get("constant") == "c_WE_InfestedTerran" and
                   row.get("value") == "InfestedGuassRifle" for row in weapon_constants):
            raise ValueError("Galaxy weapon constant target was not retained")
        targets = weapon.get("script_weapon_targets", {}).get("InfestedGuassRifle", {})
        if not any(row.get("unit_id") == "InfestorTerran" and
                   row.get("link") == "InfestedGuassRifle" and
                   row.get("path", "").startswith("mods/liberty.sc2mod/")
                   for row in targets.get("unit_weapon_links", [])):
            raise ValueError("the c_WE lookup does not resolve to a real InfestorTerran weapon link")
        chain = weapon.get("chain", {})
        def links(effect_id, field, target):
            attribute = "Unit" if field == "InfoArray" else "value"
            return any(row.get("element") == field and
                       row.get(attribute, row.get("Link", "")) == target
                       for item in chain.get(effect_id, [])
                       if item.get("path", "").startswith("mods/liberty.sc2mod/")
                       for row in item.get("fields", []))
        required_edges = (
            ("InfestedTerrans", "Effect", "InfestedTerransCreateEgg"),
            ("InfestedTerrans", "ProducedUnitArray", "InfestedTerran"),
            ("InfestedTerransCreateEgg", "SpawnUnit", "InfestedTerransEgg"),
            ("InfestedTerransCreateEgg", "SpawnEffect", "InfestedTerransInitialSet"),
            ("InfestedTerransInitialSet", "EffectArray", "InfestedTerransLaunchMissile"),
            ("InfestedTerransLaunchMissile", "FinishEffect", "InfestedTerransImpact"),
            ("InfestedTerransImpact", "EffectArray", "InfestedTerransMorphToInfestedTerran"),
            ("InfestedTerransMorphToInfestedTerran", "Abil", "MorphToInfestedTerran"),
            ("MorphToInfestedTerran", "InfoArray", "InfestorTerran"),
        )
        if not all(links(*edge) for edge in required_edges):
            raise ValueError("CASC metadata does not prove the InfestorTerrans authored effect/morph chain")
        damage_effects = [item for item in chain.get("InfestedGuassRifle", [])
                          if item.get("path", "").startswith("mods/liberty.sc2mod/") and
                          item.get("class") == "CEffectDamage"]
        amounts = [float(row["value"]) for item in damage_effects for row in item.get("fields", [])
                   if row.get("element") == "Amount" and row.get("value", "").replace(".", "", 1).isdigit()]
        if 5.0 not in amounts:
            raise ValueError("Liberty XML does not prove the base InfestedGuassRifle damage of 5")
        liberty_multi_effects = [item for item in chain.get("InfestedGuassRifle", [])
                                 if item.get("path", "").startswith("mods/libertymulti.sc2mod/") and
                                 item.get("class") == "CEffectDamage"]
        liberty_multi_amounts = [float(row["value"]) for item in liberty_multi_effects
                                 for row in item.get("fields", [])
                                 if row.get("element") == "Amount" and
                                 row.get("value", "").replace(".", "", 1).isdigit()]
        if 8.0 not in liberty_multi_amounts:
            raise ValueError("LibertyMulti XML does not prove the InfestedGuassRifle override to 8")
        cliff = weapon.get("validator_audits", {}).get("ThermalLancesCliffLevel", {})
        if cliff.get("id_definitions") or len(cliff.get("references", [])) < 1:
            raise ValueError("Liberty ThermalLances validator absence was not established")
    elif outcome == "profile_data_gap":
        if expected["profile"] != "liberty" or values.get("graph") != "incomplete_effect_graph" or \
                not values.get("failed_effect") or not values.get("failed_validator"):
            raise ValueError("Liberty Colossus gap must retain the unresolved authored graph")
        weapon = validate_provenance_inventory(provenance)
        if values["failed_effect"] != "ThermalLancesMU" or \
                values["failed_validator"] != "ThermalLancesCliffLevel":
            raise ValueError("Liberty Colossus gap must name its exact unresolved effect and validator")
        cliff = weapon.get("validator_audits", {}).get(
            "ThermalLancesCliffLevel", {})
        if cliff.get("id_definitions") or len(cliff.get("references", [])) < 5:
            raise ValueError("CASC inventory does not establish missing ThermalLancesCliffLevel")
        if not any(row.get("value") == values["failed_validator"] and
                   row.get("path", "").startswith("mods/liberty.sc2mod/")
                   for row in cliff.get("references", [])):
            raise ValueError("production resolver diagnostic is absent from the unresolved retail validator references")
        colossus = weapon.get("validator_audits", {}).get("ColossusCliffLevel", {})
        if len(colossus.get("id_definitions", [])) != 1:
            raise ValueError("CASC inventory does not establish distinct ColossusCliffLevel")
        other_location = any(row.get("element") == "OtherLocation" and
                             row.get("Effect") == "ColossusLine"
                             for row in colossus.get("definition_links", []))
        if not other_location:
            raise ValueError("ColossusCliffLevel does not retain its ColossusLine OtherLocation")
    else:
        raise ValueError(f"unknown expected outcome {outcome!r}")


def validate_retained_hits(baseline, current, expected_hits=141):
    baseline_keys = slot_keyed(baseline, "#739 raw baseline")
    current_keys = slot_keyed(current, "current")
    if len(baseline_keys) != 170:
        raise ValueError(f"#739 raw baseline has {len(baseline_keys)} slots, expected 170")
    status_field = "current_result" if baseline_keys and "current_result" in next(iter(baseline_keys.values())) else "result"
    hits = {key for key, row in baseline_keys.items() if row.get(status_field) == "damage_observed"}
    if len(hits) != expected_hits:
        raise ValueError(f"#739 raw baseline has {len(hits)} observed-hit keys, expected {expected_hits}")
    missing = sorted(set(baseline_keys) - set(current_keys))
    extra = sorted(set(current_keys) - set(baseline_keys))
    changed = sorted(key for key, row in baseline_keys.items()
                     if current_keys.get(key, {}).get("execution_status") != row.get(status_field))
    if missing or extra or changed:
        raise ValueError(f"#739 raw coverage changed, missing={missing}, extra={extra}, status_changed={changed}")
    return len(hits)


def validate_prior_739_hits(raw, prior_hits=137, current_hits=141, new_hits=4):
    raw_keys = slot_keyed(raw, "#739 before/after baseline")
    if len(raw_keys) != 170:
        raise ValueError("#739 before/after baseline must contain 170 configured slots")
    prior_damage = {key for key, row in raw_keys.items() if row.get("prior_result") == "damage_observed"}
    current_damage = {key for key, row in raw_keys.items() if row.get("current_result") == "damage_observed"}
    if len(prior_damage) != prior_hits or len(current_damage) != current_hits:
        raise ValueError(f"#739 baselines must retain {prior_hits} prior and {current_hits} current damage keys")
    lost = sorted(prior_damage-current_damage)
    added = sorted(current_damage-prior_damage)
    expected_added = {
        ("Terran", "DrakkenLaserDrill", "0", "LaserDrillTripodLaserBeam"),
        ("Terran", "Marauder", "0", "PunisherGrenades"),
        ("Protoss", "StoneZealot", "0", "StoneZealot"),
        ("Zerg", "BroodlingEscort", "0", "BroodlingEscort"),
    }
    expected_transitions = {
        ("Terran", "DrakkenLaserDrill", "0", "LaserDrillTripodLaserBeam"): ("no_compatible_target", "damage_observed"),
        ("Terran", "Marauder", "0", "PunisherGrenades"): ("no_compatible_target", "damage_observed"),
        ("Terran", "PointDefenseDrone", "0", "PointDefenseLaser"): ("incomplete_effect_graph", "no_compatible_target"),
        ("Protoss", "Colossus", "0", "ThermalLances"): ("no_compatible_target", "incomplete_effect_graph"),
        ("Protoss", "StoneZealot", "0", "StoneZealot"): ("incomplete_effect_graph", "damage_observed"),
        ("Zerg", "BroodlingEscort", "0", "BroodlingEscort"): ("incomplete_effect_graph", "damage_observed"),
        ("Zerg", "LurkerBurrowed", "0", "Lurker"): ("incomplete_effect_graph", "no_compatible_target"),
    }
    transitions = {key:(raw_keys[key]["prior_result"],raw_keys[key]["current_result"])
                   for key in raw_keys if raw_keys[key]["prior_result"] != raw_keys[key]["current_result"]}
    if lost or len(added) != new_hits or set(added) != expected_added or transitions != expected_transitions:
        raise ValueError(f"#739 baseline delta changed, lost={lost}, added={added}")
    return len(prior_damage),len(added)


def validate(baseline, current, expected_rows, evidence_rows, provenance=None, raw_739_baseline=None):
    baseline_keys = slot_keyed(baseline, "baseline")
    current_keys = slot_keyed(current, "current")
    raw_check.validate(baseline_keys, current_keys)
    if raw_739_baseline is not None:
        orphan_key = ("Zerg", "InfestedTerran", "0", "InfestedTerran")
        orphan = current_keys.get(orphan_key)
        if not orphan or orphan.get("execution_status") != "missing_weapon_definition":
            raise ValueError("raw sweep must retain the distinct InfestedTerran missing-definition diagnostic")
    raw_739_hits = validate_retained_hits(raw_739_baseline, current) if raw_739_baseline is not None else 0
    prior_739_hits, new_739_hits = validate_prior_739_hits(raw_739_baseline) if raw_739_baseline is not None else (0,0)
    expected = keyed(expected_rows, "expectations")
    evidence = keyed(evidence_rows, "evidence")
    if set(expected) != set(evidence):
        missing = sorted(set(expected) - set(evidence))
        extra = sorted(set(evidence) - set(expected))
        raise ValueError(f"acceptance evidence key mismatch, missing={missing}, extra={extra}")
    unique_baseline = set()
    positive_keys = set()
    gap_keys = set()
    positive_rows = 0
    gap_rows = 0
    for key, row in expected.items():
        base_key = key[1:]
        if base_key not in baseline_keys or base_key not in current_keys:
            raise ValueError(f"case is outside the 170-slot baseline {base_key}")
        validate_case(row, evidence[key], provenance)
        unique_baseline.add(base_key)
        if row["outcome"] in {"diagnosed_data_gap", "profile_data_gap"}:
            gap_rows += 1
            gap_keys.add(base_key)
        else:
            positive_rows += 1
            positive_keys.add(base_key)
    if len(unique_baseline) != 16:
        raise ValueError(f"expected 16 distinct baseline cases, found {len(unique_baseline)}")
    if positive_rows != 16 or len(positive_keys) != 15 or gap_rows != 2 or len(gap_keys) != 2 or \
            len(gap_keys-positive_keys) != 1:
        raise ValueError("typed outcome census must contain 16 positive rows across 15 slots, two diagnosed gaps, and one slot without positive evidence")
    return {
        "baseline_slots": len(baseline_keys),
        "739_raw_retained_damage_keys": raw_739_hits,
        "739_prechange_damage_keys": prior_739_hits,
        "739_new_damage_keys": new_739_hits,
        "current_slots": len(current_keys),
        "acceptance_cases": len(unique_baseline),
        "positive_behavior_rows": positive_rows,
        "positive_behavior_slots": len(positive_keys),
        "diagnosed_data_gap_rows": gap_rows,
        "diagnosed_data_gap_slots": len(gap_keys),
        "slots_without_positive_evidence": len(gap_keys - positive_keys),
        "evidence_rows": len(evidence),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True)
    parser.add_argument("--current", required=True)
    parser.add_argument("--expected", required=True)
    parser.add_argument("--evidence", action="append", required=True,
                        help="evidence TSV from one test process; repeat to merge independent reports")
    parser.add_argument("--provenance")
    parser.add_argument("--raw-baseline", required=True,
                        help="optional 739 entry audit used to retain every observed-damage key")
    args = parser.parse_args()
    baseline = load_tsv(args.baseline, ("race", "unit", "slot", "weapon", "result"))
    current = load_tsv(args.current, ("race", "unit", "slot", "weapon", "execution_status"))
    expected = load_tsv(args.expected, OUTCOME_FIELDS)
    evidence = []
    for path in args.evidence:
        evidence.extend(load_tsv(path, FACT_FIELDS))
    provenance = None
    if args.provenance:
        with open(args.provenance, encoding="utf-8") as source:
            provenance = json.load(source)
    raw_739_baseline = load_tsv(args.raw_baseline,
        ("race", "unit", "slot", "weapon", "prior_result", "current_result"))
    result = validate(baseline, current, expected, evidence, provenance, raw_739_baseline)
    print("metric\tvalue")
    for name, value in result.items():
        print(f"{name}\t{value}")


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError) as error:
        print(f"combat-739 check: {error}", file=sys.stderr)
        sys.exit(2)
