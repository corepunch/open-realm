import sys
import unittest
import json
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import sc2_retail_combat_739_check as check

EXPECTED_PATH = Path(__file__).parent.parent / "games/starcraft-2/game/tests/fixtures/sc2-retail-739-acceptance.tsv"
PROVENANCE = {
    "source_version": "5.0.17.98310",
    "profile_roots_scanned": 17,
    "catalog_xml_files_scanned": 3786,
    "pinned_catalog_xml_files": 3780,
    "supplemental_catalog_xml_files": 6,
    "weapondata_files_scanned": 49,
    "weapondata_paths": [f"WeaponData-{index}.xml" for index in range(49)],
    "parse_errors": [],
    "infested_terran": {
        "exact_weapon_definition_count": 0,
        "unit_weapon_link_count": 1,
        "unit_weapon_links": [{"unit_id": "InfestedTerran", "link": "InfestedTerran"}],
        "exact_id_classes": ["CActorUnit", "CCharacter", "CModel", "CUnit"],
        "script_files_scanned": 1049,
        "script_match_count": 363,
        "script_entity_constants": [
            {"constant": "c_ZU_InfestedTerran", "value": "InfestorTerran"},
        ],
        "script_weapon_constants": [
            {"constant": "c_WE_InfestedTerran", "value": "InfestedGuassRifle"},
        ],
        "script_weapon_targets": {
            "InfestedGuassRifle": {
                "unit_weapon_links": [{"path": "mods/liberty.sc2mod/base.sc2data/gamedata/unitdata.xml",
                                       "unit_id": "InfestorTerran", "link": "InfestedGuassRifle"}],
            },
        },
        "validator_audits": {
            "ThermalLancesCliffLevel": {"id_definitions": [], "references": [
                {"path": f"mods/liberty.sc2mod/base.sc2data/gamedata/effectdata-{index}.xml",
                 "value": "ThermalLancesCliffLevel"}
                for index in range(5)
            ]},
            "ColossusCliffLevel": {"id_definitions": [{"path": "ValidatorData.xml"}],
                                   "definition_links": [{"element": "OtherLocation", "Effect": "ColossusLine"}]},
        },
        "chain": {
            "InfestedTerrans": [{"path": "mods/liberty.sc2mod/base.sc2data/gamedata/abildata.xml", "fields": [
                {"element": "Effect", "value": "InfestedTerransCreateEgg"},
                {"element": "ProducedUnitArray", "value": "InfestedTerran"}]}],
            "InfestedTerransCreateEgg": [{"path": "mods/liberty.sc2mod/base.sc2data/gamedata/effectdata.xml", "fields": [
                {"element": "SpawnUnit", "value": "InfestedTerransEgg"},
                {"element": "SpawnEffect", "value": "InfestedTerransInitialSet"}]}],
            "InfestedTerransInitialSet": [{"path": "mods/liberty.sc2mod/base.sc2data/gamedata/effectdata.xml", "fields": [{"element": "EffectArray", "value": "InfestedTerransLaunchMissile"}]}],
            "InfestedTerransLaunchMissile": [{"path": "mods/liberty.sc2mod/base.sc2data/gamedata/effectdata.xml", "fields": [{"element": "FinishEffect", "value": "InfestedTerransImpact"}]}],
            "InfestedTerransImpact": [{"path": "mods/liberty.sc2mod/base.sc2data/gamedata/effectdata.xml", "fields": [{"element": "EffectArray", "value": "InfestedTerransMorphToInfestedTerran"}]}],
            "InfestedTerransMorphToInfestedTerran": [{"path": "mods/liberty.sc2mod/base.sc2data/gamedata/effectdata.xml", "fields": [{"element": "Abil", "value": "MorphToInfestedTerran"}]}],
            "MorphToInfestedTerran": [{"path": "mods/liberty.sc2mod/base.sc2data/gamedata/abildata.xml", "fields": [{"element": "InfoArray", "Unit": "InfestorTerran"}]}],
            "InfestedGuassRifle": [
                {"path": "mods/liberty.sc2mod/base.sc2data/gamedata/effectdata.xml",
                 "class": "CEffectDamage", "fields": [{"element": "Amount", "value": "5"}]},
                {"path": "mods/libertymulti.sc2mod/base.sc2data/gamedata/effectdata.xml",
                 "class": "CEffectDamage", "fields": [{"element": "Amount", "value": "8"}]},
            ],
        },
        "script_api_line_counts": {
            "unit_creation": 33,
            "orders": 19,
            "behavior_changes": 0,
            "weapon_token_lines": 3,
            "weapon_definition_queries": 2,
            "weapon_mutations": 0,
            "catalog_lookups": 0,
        },
    },
}


def fixture_rows():
    return check.load_tsv(EXPECTED_PATH, check.OUTCOME_FIELDS)


def evidence_for(row):
    values = {
        "direct_damage": "accepted=1;damage=8;target=Marine",
        "profile_damage": "accepted=1;damage=16;target=Marine",
        "area_damage": "accepted=1;damage=12;target=Marine;area_hits=1;secondary_damage=12;ally_damage=0",
        "magazine_child_damage": "accepted=1;owner_order=1;child_identity=3;loaded_before=2;damage=12;target=Marine",
        "child_attack_damage": "accepted=1;child_order=1;child_identity=3;damage=7;target=Marine",
        "periodic_damage": "periodic_hits=2;damage=40;period_ms=2210;identity_match=1;removed_damage=0",
        "interception": "missile_launched=1;intercepted=1;target_impacts=0;energy_before=50;energy_after=20;insufficient_energy_rejected=1",
        "tracking_only": "command_accepted=1;cooldown_armed=1;yaw_delta=0.5;target_damage=0",
        "periodic_projectile": "impacts=20;damage=0;cancelled=1;post_cancel_impacts=0;period_ms=200",
        "projectile_lifecycle": "projectile_launched=1;projectile_expired=1;launch_ms=2900;expires_ms=7900;target_damage=0",
        "diagnosed_data_gap": "definition_present=0;unit_link_count=1",
        "profile_data_gap": "graph=incomplete_effect_graph;failed_effect=ThermalLancesMU;failed_validator=ThermalLancesCliffLevel",
    }[row["outcome"]]
    if row["outcome"] == "area_damage" and row["unit"].startswith("Lurker"):
        first_attack_ms = {"liberty": 2083, "swarm": 2000, "void": 2500}[row["profile"]]
        values += f";midpoint_damage=12;low_damage=0;identities_match=1;first_attack_ms={first_attack_ms}"
        values = values.replace("area_hits=1", "area_hits=2")
    return {**{name: row[name] for name in check.KEY_FIELDS}, "outcome": row["outcome"], "evidence": values}


def reports():
    expected = fixture_rows()
    distinct = []
    seen = set()
    for row in expected:
        key = (row["race"], row["unit"], row["slot"], row["weapon"])
        if key not in seen:
            distinct.append(key)
            seen.add(key)
    while len(distinct) < 170:
        index = len(distinct)
        distinct.append(("Terran", f"Filler{index}", "0", f"FillerWeapon{index}"))
    baseline, current = [], []
    for index, key in enumerate(distinct):
        baseline.append({"race": key[0], "unit": key[1], "slot": key[2], "weapon": key[3],
                         "result": "damage_observed" if index < 116 else "catalog_unresolved"})
        current.append({"race": key[0], "unit": key[1], "slot": key[2], "weapon": key[3],
                        "execution_status": "damage_observed"})
    return baseline, current, expected, [evidence_for(row) for row in expected]


class Combat739CheckTests(unittest.TestCase):
    def test_complete_typed_evidence(self):
        baseline, current, expected, evidence = reports()
        result = check.validate(baseline, current, expected, evidence, PROVENANCE)
        self.assertEqual(result["acceptance_cases"], 16)
        self.assertEqual(result["positive_behavior_rows"], 16)
        self.assertEqual(result["positive_behavior_slots"], 15)
        self.assertEqual(result["diagnosed_data_gap_rows"], 2)
        self.assertEqual(result["diagnosed_data_gap_slots"], 2)
        self.assertEqual(result["slots_without_positive_evidence"], 1)

    def test_metadata_only_provenance_shape_is_accepted(self):
        baseline, current, expected, evidence = reports()
        emitted_shape = json.loads(json.dumps({
            "source_version": PROVENANCE["source_version"],
            "profile_roots_scanned": PROVENANCE["profile_roots_scanned"],
            "catalog_xml_files_scanned": PROVENANCE["catalog_xml_files_scanned"],
            "pinned_catalog_xml_files": PROVENANCE["pinned_catalog_xml_files"],
            "supplemental_catalog_xml_files": PROVENANCE["supplemental_catalog_xml_files"],
            "weapondata_files_scanned": PROVENANCE["weapondata_files_scanned"],
            "weapondata_paths": PROVENANCE["weapondata_paths"],
            "parse_errors": PROVENANCE["parse_errors"],
            "infested_terran": PROVENANCE["infested_terran"],
        }))
        result = check.validate(baseline, current, expected, evidence, emitted_shape)
        self.assertEqual(result["positive_behavior_slots"], 15)
        self.assertEqual(result["diagnosed_data_gap_rows"], 2)

    def test_provenance_rejects_missing_nested_orphan_evidence(self):
        baseline, current, expected, evidence = reports()
        incomplete = {key: value for key, value in PROVENANCE.items() if key != "infested_terran"}
        with self.assertRaisesRegex(ValueError, "CASC"):
            check.validate(baseline, current, expected, evidence, incomplete)

    def test_provenance_rejects_exact_weapon_definition(self):
        baseline, current, expected, evidence = reports()
        invalid = {**PROVENANCE, "infested_terran": {
            **PROVENANCE["infested_terran"], "exact_weapon_definition_count": 1,
        }}
        with self.assertRaisesRegex(ValueError, "does not prove"):
            check.validate(baseline, current, expected, evidence, invalid)

    def test_infestor_chain_requires_each_liberty_edge_and_target(self):
        baseline, current, expected, evidence = reports()
        edges = [
            ("InfestedTerrans", "Effect", "InfestedTerransCreateEgg"),
            ("InfestedTerrans", "ProducedUnitArray", "InfestedTerran"),
            ("InfestedTerransCreateEgg", "SpawnUnit", "InfestedTerransEgg"),
            ("InfestedTerransCreateEgg", "SpawnEffect", "InfestedTerransInitialSet"),
            ("InfestedTerransInitialSet", "EffectArray", "InfestedTerransLaunchMissile"),
            ("InfestedTerransLaunchMissile", "FinishEffect", "InfestedTerransImpact"),
            ("InfestedTerransImpact", "EffectArray", "InfestedTerransMorphToInfestedTerran"),
            ("InfestedTerransMorphToInfestedTerran", "Abil", "MorphToInfestedTerran"),
            ("MorphToInfestedTerran", "InfoArray", "InfestorTerran"),
        ]
        for node, field, target in edges:
            with self.subTest(node=node, field=field):
                invalid = json.loads(json.dumps(PROVENANCE))
                row = next(row for row in invalid["infested_terran"]["chain"][node][0]["fields"]
                           if row["element"] == field)
                row["value" if field != "InfoArray" else "Unit"] = "wrong_target"
                with self.assertRaisesRegex(ValueError, "effect/morph chain"):
                    check.validate(baseline, current, expected, evidence, invalid)
        invalid = json.loads(json.dumps(PROVENANCE))
        invalid["infested_terran"]["chain"]["InfestedTerrans"][0]["path"] = "campaigns/other/abildata.xml"
        with self.assertRaisesRegex(ValueError, "effect/morph chain"):
            check.validate(baseline, current, expected, evidence, invalid)

    def test_infestor_weapon_link_requires_liberty_unit_target(self):
        baseline, current, expected, evidence = reports()
        invalid = json.loads(json.dumps(PROVENANCE))
        invalid["infested_terran"]["script_weapon_targets"]["InfestedGuassRifle"]["unit_weapon_links"][0]["path"] = \
            "campaigns/other/unitdata.xml"
        with self.assertRaisesRegex(ValueError, "real InfestorTerran weapon link"):
            check.validate(baseline, current, expected, evidence, invalid)

    def test_colossus_gap_requires_effect_and_validator_reference_in_liberty_node(self):
        baseline, current, expected, evidence = reports()
        row = next(item for item in evidence if item["outcome"] == "profile_data_gap")
        row["evidence"] = row["evidence"].replace("ThermalLancesMU", "OtherEffect")
        with self.assertRaisesRegex(ValueError, "exact unresolved effect"):
            check.validate(baseline, current, expected, evidence, PROVENANCE)

        baseline, current, expected, evidence = reports()
        invalid = json.loads(json.dumps(PROVENANCE))
        for reference in invalid["infested_terran"]["validator_audits"]["ThermalLancesCliffLevel"]["references"]:
            reference["path"] = "mods/swarm.sc2mod/base.sc2data/gamedata/effectdata.xml"
        with self.assertRaisesRegex(ValueError, "production resolver diagnostic"):
            check.validate(baseline, current, expected, evidence, invalid)

    def test_supplied_stableid_distinguishes_the_two_unit_ids(self):
        invalid = json.loads(json.dumps(PROVENANCE))
        invalid["stableid_unit_ids"] = [
            {"name": "InfestorTerran", "id": 898}, {"name": "InfestedTerran", "id": 7},
        ]
        with self.assertRaisesRegex(ValueError, "StableID"):
            check.validate_provenance_inventory(invalid)

    def test_infestor_damage_audit_requires_liberty_and_libertymulti_amounts(self):
        baseline, current, expected, evidence = reports()
        invalid = json.loads(json.dumps(PROVENANCE))
        invalid["infested_terran"]["chain"]["InfestedGuassRifle"] = [
            row for row in invalid["infested_terran"]["chain"]["InfestedGuassRifle"]
            if not row["path"].startswith("mods/libertymulti.sc2mod/")]
        with self.assertRaisesRegex(ValueError, "LibertyMulti XML"):
            check.validate(baseline, current, expected, evidence, invalid)

    def test_xml_census_paths_are_counted_by_tree_location(self):
        invalid = json.loads(json.dumps(PROVENANCE))
        invalid["pinned_catalog_xml_paths"] = ["gamedata/unitdata.xml"] * 3780
        invalid["supplemental_catalog_xml_paths"] = ["gamedata/effectdata.xml"] * 6
        with self.assertRaisesRegex(ValueError, "path inventory"):
            check.validate_provenance_inventory(invalid)

    def test_missing_case_fails(self):
        baseline, current, expected, evidence = reports()
        with self.assertRaisesRegex(ValueError, "key mismatch"):
            check.validate(baseline, current, expected, evidence[:-1], PROVENANCE)

    def test_duplicate_case_fails(self):
        baseline, current, expected, evidence = reports()
        with self.assertRaisesRegex(ValueError, "duplicate evidence key"):
            check.validate(baseline, current, expected, evidence + [evidence[0]], PROVENANCE)

    def test_moved_profile_fails(self):
        baseline, current, expected, evidence = reports()
        evidence[0]["profile"] = "void"
        with self.assertRaisesRegex(ValueError, "key mismatch"):
            check.validate(baseline, current, expected, evidence, PROVENANCE)

    def test_wrong_outcome_fails(self):
        baseline, current, expected, evidence = reports()
        evidence[0]["outcome"] = "diagnosed_data_gap"
        with self.assertRaisesRegex(ValueError, "outcome mismatch"):
            check.validate(baseline, current, expected, evidence, PROVENANCE)

    def test_area_damage_requires_secondary_hit_and_ally_control(self):
        baseline, current, expected, evidence = reports()
        row = next(row for row in evidence if row["outcome"] == "area_damage")
        row["evidence"] = "accepted=1;damage=12;target=Marine;area_hits=1;secondary_damage=0;ally_damage=0"
        with self.assertRaisesRegex(ValueError, "damaged secondary"):
            check.validate(baseline, current, expected, evidence, PROVENANCE)

    def test_lurker_requires_measured_midpoint_identity_and_cooldown(self):
        baseline, current, expected, evidence = reports()
        row = next(row for row in evidence if row["unit"] == "LurkerMPBurrowed" and row["profile"] == "void")
        row["evidence"] = row["evidence"].replace("identities_match=1", "identities_match=0")
        with self.assertRaisesRegex(ValueError, "identities_match"):
            check.validate(baseline, current, expected, evidence, PROVENANCE)

        baseline, current, expected, evidence = reports()
        row = next(row for row in evidence if row["unit"] == "LurkerMPBurrowed" and row["profile"] == "void")
        row["evidence"] = row["evidence"].replace("first_attack_ms=2500", "first_attack_ms=2000")
        with self.assertRaisesRegex(ValueError, "first attack cooldown"):
            check.validate(baseline, current, expected, evidence, PROVENANCE)

    def test_vilestream_requires_twenty_zero_damage_impacts_and_cancel(self):
        baseline, current, expected, evidence = reports()
        row = next(row for row in evidence if row["outcome"] == "periodic_projectile")
        row["evidence"] = "impacts=19;damage=0;cancelled=1;post_cancel_impacts=0;period_ms=200"
        with self.assertRaisesRegex(ValueError, "20 zero-damage"):
            check.validate(baseline, current, expected, evidence, PROVENANCE)

    def test_leviathan_requires_two_identified_periodic_hits_and_removal_control(self):
        baseline, current, expected, evidence = reports()
        row = next(row for row in evidence if row["outcome"] == "periodic_damage")
        row["evidence"] = "periodic_hits=2;damage=40;period_ms=2000;identity_match=1;removed_damage=0"
        with self.assertRaisesRegex(ValueError, "2210ms"):
            check.validate(baseline, current, expected, evidence, PROVENANCE)

    def test_raw_previously_passing_key_regression_fails(self):
        baseline, current, expected, evidence = reports()
        current[0]["execution_status"] = "dispatch_rejected"
        with self.assertRaisesRegex(ValueError, "inventory"):
            check.validate(baseline, current, expected, evidence, PROVENANCE)

    def test_orphan_needs_casc_provenance(self):
        baseline, current, expected, evidence = reports()
        with self.assertRaisesRegex(ValueError, "CASC provenance"):
            check.validate(baseline, current, expected, evidence, None)

    def test_incomplete_weapon_inventory_fails(self):
        baseline, current, expected, evidence = reports()
        with self.assertRaisesRegex(ValueError, "incomplete"):
            check.validate(baseline, current, expected, evidence, {**PROVENANCE, "weapondata_files_scanned": 48})

    def test_profile_gap_diagnostic_must_be_a_real_missing_validator_reference(self):
        baseline, current, expected, evidence = reports()
        row = next(item for item in evidence if item["outcome"] == "profile_data_gap")
        row["evidence"] = row["evidence"].replace("ThermalLancesCliffLevel", "UnknownValidator")
        with self.assertRaisesRegex(ValueError, "exact unresolved effect and validator"):
            check.validate(baseline, current, expected, evidence, PROVENANCE)

    def test_provenance_rejects_parse_errors_truncation_and_weapon_mutations(self):
        invalid_reports = [
            ({**PROVENANCE, "parse_errors": ["WeaponData.xml: malformed"]}, "XML parse errors"),
            ({**PROVENANCE, "catalog_xml_files_scanned": 3779}, "catalog_xml_files_scanned"),
            ({**PROVENANCE, "profile_roots_scanned": 16}, "profile_roots_scanned"),
            ({**PROVENANCE, "weapondata_files_scanned": 48}, "weapondata_files_scanned"),
            ({**PROVENANCE, "weapondata_paths": PROVENANCE["weapondata_paths"][:-1]}, "WeaponData paths"),
            ({**PROVENANCE, "infested_terran": {**PROVENANCE["infested_terran"], "script_files_scanned": 1048}},
             "complete Galaxy script scan"),
            ({**PROVENANCE, "infested_terran": {**PROVENANCE["infested_terran"],
                "script_api_line_counts": {**PROVENANCE["infested_terran"]["script_api_line_counts"],
                    "weapon_mutations": 1}}}, "weapon reassignment or mutation"),
        ]
        for invalid, message in invalid_reports:
            with self.subTest(message=message), self.assertRaisesRegex(ValueError, message):
                check.validate_provenance_inventory(invalid)

    def test_739_raw_baseline_retains_all_141_observed_hits(self):
        baseline = check.load_tsv(Path(__file__).parent.parent /
            "games/starcraft-2/game/tests/fixtures/sc2-retail-739-raw-baseline.tsv",
            ("race", "unit", "slot", "weapon", "prior_result", "current_result"))
        current = [{**{name: row[name] for name in ("race", "unit", "slot", "weapon")},
                    "execution_status": row["current_result"]} for row in baseline]
        self.assertEqual(check.validate_retained_hits(baseline, current), 141)

    def test_739_raw_baseline_preserves_137_and_adds_exactly_four(self):
        fixtures = Path(__file__).parent.parent / "games/starcraft-2/game/tests/fixtures"
        rows = check.load_tsv(fixtures / "sc2-retail-739-raw-baseline.tsv",
            ("race", "unit", "slot", "weapon", "prior_result", "current_result"))
        self.assertEqual(check.validate_prior_739_hits(rows), (137, 4))

    def test_739_prechange_raw_baseline_rejects_lost_or_wrong_delta(self):
        fixtures = Path(__file__).parent.parent / "games/starcraft-2/game/tests/fixtures"
        rows = check.load_tsv(fixtures / "sc2-retail-739-raw-baseline.tsv",
            ("race", "unit", "slot", "weapon", "prior_result", "current_result"))
        changed = list(rows)
        changed[0] = {**changed[0], "current_result": "accepted_no_damage"}
        with self.assertRaisesRegex(ValueError, "current damage keys"):
            check.validate_prior_739_hits(changed)

    def test_739_raw_baseline_rejects_missing_moved_and_regressed_keys(self):
        baseline = check.load_tsv(Path(__file__).parent.parent /
            "games/starcraft-2/game/tests/fixtures/sc2-retail-739-raw-baseline.tsv",
            ("race", "unit", "slot", "weapon", "prior_result", "current_result"))
        current = [{**{name: row[name] for name in ("race", "unit", "slot", "weapon")},
                    "execution_status": row["current_result"]} for row in baseline]
        with self.assertRaisesRegex(ValueError, "coverage changed"):
            check.validate_retained_hits(baseline, current[:-1])
        moved = list(current)
        moved[0] = {**moved[0], "unit": "MovedUnit"}
        with self.assertRaisesRegex(ValueError, "coverage changed"):
            check.validate_retained_hits(baseline, moved)
        regressed = list(current)
        regressed[0] = {**regressed[0], "execution_status": "dispatch_rejected"}
        with self.assertRaisesRegex(ValueError, "coverage changed"):
            check.validate_retained_hits(baseline, regressed)
        negative = next(i for i,row in enumerate(baseline) if row["current_result"] != "damage_observed")
        changed_negative = list(current)
        changed_negative[negative] = {**changed_negative[negative], "execution_status": "damage_observed"}
        with self.assertRaisesRegex(ValueError, "status_changed"):
            check.validate_retained_hits(baseline, changed_negative)


if __name__ == "__main__":
    unittest.main()
