#!/usr/bin/env python3
"""Synthetic checks for SC2 producer/action and requirement extraction."""
import tempfile
import unittest
from pathlib import Path
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import sc2_tech_tree_audit as audit


ROOTS = {
    "Mods/Core.SC2Mod/Base.SC2Data": "core",
    "Mods/Liberty.SC2Mod/Base.SC2Data": "liberty",
    "Mods/LibertyMulti.SC2Mod/Base.SC2Data": "multi",
    "Campaigns/LibertyStory.SC2Campaign/Base.SC2Data": "story",
    "Campaigns/Liberty.SC2Campaign/Base.SC2Data": "campaign",
    "Mods/Swarm.SC2Mod/Base.SC2Data": "swarm",
    "Mods/SwarmMulti.SC2Mod/Base.SC2Data": "swarmmulti",
    "Mods/Void.SC2Mod/Base.SC2Data": "void",
    "Mods/VoidMulti.SC2Mod/Base.SC2Data": "voidmulti",
    "Mods/BalanceMulti.SC2Mod/Base.SC2Data": "balance",
}


def write_catalog(root: Path, filename: str, xml: str) -> None:
    path = root / "GameData" / filename
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("<Catalog>" + xml + "</Catalog>")


class TechTreeAuditTests(unittest.TestCase):
    def test_liberty_only_profile_selection(self):
        profiles = audit.selected_profiles(True)
        self.assertEqual(list(profiles), ["Liberty MP", "Liberty 5-layer"])
        self.assertEqual(profiles["Liberty 5-layer"], audit.unit_audit.PREFERRED_ROOTS)

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.data = Path(self.tmp.name)
        for rel, mark in ROOTS.items():
            root = self.data / rel
            root.mkdir(parents=True)
            write_catalog(root, "UnitData.xml", '''
                <CUnit id="SCV"><Race value="Terr"/><EditorCategories value="ObjectType:Unit"/><AbilArray Link="TerranBuild"/><AbilArray Link="BarracksTrain"/></CUnit>
                <CUnit id="Barracks"><Race value="Terr"/><TechAliasArray value="Alias_Barracks"/><EditorCategories value="ObjectType:Unit,ObjectFamily:Structure"/><AbilArray Link="BarracksTrain"/></CUnit>
                <CUnit id="Marine"><Race value="Terr"/><EditorCategories value="ObjectType:Unit"/></CUnit>
                <CUnit id="SupplyDepot"><Race value="Terr"/><EditorCategories value="ObjectType:Unit,ObjectFamily:Structure"/></CUnit>
                <CUnit id="Hatchery"><Race value="Zerg"/><EditorCategories value="ObjectType:Unit,ObjectFamily:Structure"/><AbilArray Link="UpgradeToLair"/></CUnit>
                <CUnit id="Lair"><Race value="Zerg"/><EditorCategories value="ObjectType:Unit,ObjectFamily:Structure"/></CUnit>
                <CUnit id="WarpGate"><Race value="Prot"/><EditorCategories value="ObjectType:Unit,ObjectFamily:Structure"/><AbilArray Link="WarpGateTrain"/></CUnit>
                <CUnit id="WarpZealot"><Race value="Prot"/><EditorCategories value="ObjectType:Unit"/></CUnit>
                <CUnit id="RoboticsFacility"><Race value="Prot"/><EditorCategories value="ObjectType:Unit,ObjectFamily:Structure"/><AbilArray Link="GatewayTrain"/></CUnit>
                <CUnit id="Stalker"><Race value="Prot"/><EditorCategories value="ObjectType:Unit"/></CUnit>
                <CUnit id="Observer"><Race value="Prot"/><EditorCategories value="ObjectType:Unit"/></CUnit>
                <CUnit id="BarracksFlying"><Race value="Terr"/><EditorCategories value="ObjectType:Unit,ObjectFamily:Structure"/><AbilArray Link="BarracksLand"/></CUnit>
            ''')
            write_catalog(root, "AbilData.xml", '''
                <CAbilBuild id="TerranBuild"><InfoArray index="Build1" Unit="SupplyDepot"><Button DefaultButtonFace="SupplyDepot" State="Suppressed" Requirements="HaveBarracksAlias"/></InfoArray></CAbilBuild>
                <CAbilTrain id="BarracksTrain"><InfoArray index="Train1"><Unit value="Marine"/><Button DefaultButtonFace="Marine" Requirements="MarineReq"/></InfoArray></CAbilTrain>
                <CAbilMorph id="UpgradeToLair"><InfoArray index="Morph1" Unit="Lair"/><CmdButtonArray index="Execute" DefaultButtonFace="Lair" Requirements="HaveBarracks"/></CAbilMorph>
                <CAbilWarpTrain id="WarpGateTrain"><InfoArray index="Train1"><Unit value="WarpZealot"/><Button DefaultButtonFace="WarpZealot"/></InfoArray></CAbilWarpTrain>
                <CAbilTrain id="GatewayTrain"><InfoArray index="Train1"><Unit value="Stalker"/><Button DefaultButtonFace="Marine"/></InfoArray></CAbilTrain>
                <CAbilTrain id="RoboticsFacilityTrain"><InfoArray index="Train1"><Unit value="Observer"/><Button DefaultButtonFace="Marine"/></InfoArray></CAbilTrain>
                <CAbilMorphPlacement id="GenericLand"><InfoArray Unit="##unit##"><Button DefaultButtonFace="SupplyDepot"/></InfoArray></CAbilMorphPlacement>
                <CAbilMorphPlacement id="BarracksLand" parent="GenericLand" unit="Barracks"><InfoArray index="0" Unit="Barracks"/></CAbilMorphPlacement>
            ''')
            write_catalog(root, "ButtonData.xml", '<CButton id="Marine"/><CButton id="SupplyDepot"/><CButton id="Lair"/><CButton id="WarpZealot"/>')
            write_catalog(root, "RequirementData.xml", '''
                <CRequirement id="HaveBarracks"><NodeArray index="Use" Link="NeedBarracks"/></CRequirement>
                <CRequirement id="HaveBarracksAlias"><NodeArray index="Use" Link="NeedBarracksAlias"/></CRequirement>
                <CRequirement id="MarineReq"><NodeArray index="Use" Link="NeedBarracksOrArmory"/><NodeArray index="Show" Link="ShowMarine"/></CRequirement>
            ''')
            write_catalog(root, "RequirementNodeData.xml", '''
                <CRequirementAnd id="NeedBarracksOrArmory"><OperandArray value="NeedBarracks"/><OperandArray value="NeedArmory"/></CRequirementAnd>
                <CRequirementOr id="ShowMarine"><OperandArray value="NeedBarracks"/><OperandArray value="NeedArmory"/></CRequirementOr>
                <CRequirementCountUnit id="NeedBarracks"><Count Link="Barracks" State="CompleteOnly"/></CRequirementCountUnit>
                <CRequirementCountUnit id="NeedBarracksAlias"><Count Link="Alias_Barracks" State="CompleteOnly"/></CRequirementCountUnit>
                <CRequirementCountUnit id="NeedArmory"><Count Link="Armory" State="QueuedOrBetterAtUnit"/></CRequirementCountUnit>
            ''')
            write_catalog(root, "UpgradeData.xml", '<CUpgrade id="ArmoryUpgrade"><Race value="Terr"/></CUpgrade>')
            if mark == "campaign":
                write_catalog(root, "AbilData.xml", '''
                    <CAbilTrain id="BarracksTrain"><InfoArray index="Train1"><Unit value="MarineCampaign"/><Button DefaultButtonFace="Marine" Requirements="HaveBarracks"/></InfoArray></CAbilTrain>
                ''')
                write_catalog(root, "UnitData.xml", '<CUnit id="MarineCampaign"><Race value="Terr"/><EditorCategories value="ObjectType:Unit"/></CUnit>')

    def tearDown(self):
        self.tmp.cleanup()

    def test_action_edges_and_boolean_requirements_are_preserved(self):
        catalogs = audit.Catalogs(self.data, Path("build/bin/mpqtool"))
        profile = audit.build_profile(catalogs, "Liberty MP")
        train = next(row for row in profile["actions"] if row["ability_id"] == "BarracksTrain" and row["output_id"] == "Marine")
        build = next(row for row in profile["actions"] if row["ability_id"] == "TerranBuild")
        self.assertEqual((train["producer_id"], train["command_slot"], train["button_id"]), ("Barracks", "Train1", "Marine"))
        self.assertIn("AND (", train["requirements_use"])
        self.assertIn("OR (", train["requirements_show"])
        self.assertIn("CompleteOnly", train["requirements_use"])
        self.assertEqual((build["producer_id"], build["output_id"], build["action"]), ("SCV", "SupplyDepot", "Build"))
        self.assertIn("button-suppressed", build["status"])
        self.assertIn("=> Barracks", build["requirements_use"])
        self.assertIn({"object_id": "Barracks", "source_id": "Alias_Barracks", "object_kind": "unit",
                       "state": "CompleteOnly", "requirement_id": "HaveBarracksAlias",
                       "branch_context": [], "polarity": "condition"}, build["use_references"])
        self.assertTrue(any(ref["object_id"] == "Armory" and ref["branch_context"]
                            for ref in train["use_references"]))
        warp = next(row for row in profile["actions"] if row["ability_id"] == "WarpGateTrain")
        self.assertEqual((warp["action"], warp["producer_id"], warp["output_id"]), ("Train", "WarpGate", "WarpZealot"))
        morph = next(row for row in profile["actions"] if row["ability_id"] == "UpgradeToLair")
        self.assertEqual(morph["requirements_use"], "unit Barracks [CompleteOnly]")

    def test_campaign_override_stays_separate_from_liberty_mp(self):
        catalogs = audit.Catalogs(self.data, Path("build/bin/mpqtool"))
        mp = audit.build_profile(catalogs, "Liberty MP")
        campaign = audit.build_profile(catalogs, "Liberty 5-layer")
        self.assertIn("Marine", {row["output_id"] for row in mp["actions"] if row["ability_id"] == "BarracksTrain"})
        self.assertIn("MarineCampaign", {row["output_id"] for row in campaign["actions"] if row["ability_id"] == "BarracksTrain"})
        self.assertNotIn("MarineCampaign", {row["output_id"] for row in mp["actions"]})
        self.assertEqual(len([b for b in campaign["buildings"] if b["building_id"] == "Barracks"]), 1)

    def test_missing_outputs_and_requirement_nodes_are_explicit(self):
        root = self.data / "Mods/Liberty.SC2Mod/Base.SC2Data"
        write_catalog(root, "RequirementData.xml", '<CRequirement id="Broken"><NodeArray index="Use" Link="NoSuchNode"/></CRequirement>')
        catalogs = audit.Catalogs(self.data, Path("build/bin/mpqtool"))
        expr = audit.requirement_expression("NoSuchNode", catalogs.resolved("Liberty MP", "RequirementNodeData.xml"))
        self.assertEqual(expr["op"], "unresolved")
        use, show, unknown = audit.requirement_details(["Broken"], catalogs.resolved("Liberty MP", "RequirementData.xml"),
                                                       catalogs.resolved("Liberty MP", "RequirementNodeData.xml"))
        self.assertIn("UNRESOLVED", use)
        self.assertTrue(unknown)

    def test_removed_ability_and_info_entries_do_not_become_active_edges(self):
        root = self.data / "Mods/LibertyMulti.SC2Mod/Base.SC2Data"
        write_catalog(root, "UnitData.xml", '<CUnit id="SCV"><AbilArray Link="TerranBuild" remove="1"/></CUnit>')
        write_catalog(root, "AbilData.xml", '<CAbilTrain id="BarracksTrain"><InfoArray index="Train1" remove="1"/></CAbilTrain>')
        catalogs = audit.Catalogs(self.data, Path("build/bin/mpqtool"))
        profile = audit.build_profile(catalogs, "Liberty MP")
        self.assertFalse(any(row["producer_id"] == "SCV" and row["action"] == "Build" for row in profile["actions"]))
        self.assertFalse(any(row["ability_id"] == "BarracksTrain" and row["output_id"] == "Marine" for row in profile["actions"]))

    def test_numeric_ability_slots_override_implicit_parent_slot_and_remove_tail(self):
        core = self.data / "Mods/Core.SC2Mod/Base.SC2Data"
        write_catalog(core, "UnitData.xml", '''
            <CUnit id="RoboticsFacility"><Race value="Prot"/><AbilArray Link="GatewayTrain"/></CUnit>
            <CUnit id="Stalker"><Race value="Prot"/><EditorCategories value="ObjectType:Unit"/></CUnit>
            <CUnit id="Observer"><Race value="Prot"/><EditorCategories value="ObjectType:Unit"/></CUnit>
        ''')
        multi = self.data / "Mods/LibertyMulti.SC2Mod/Base.SC2Data"
        write_catalog(multi, "UnitData.xml", '''
            <CUnit id="RoboticsFacility">
              <AbilArray index="0" Link="BuildInProgress"/>
              <AbilArray index="1" Link="queue"/>
              <AbilArray index="2" Link="RoboticsFacilityTrain"/>
              <AbilArray index="3" Link="Rally"/>
              <AbilArray index="4" removed="1"/>
            </CUnit>
        ''')
        catalogs = audit.Catalogs(self.data, Path("build/bin/mpqtool"))
        profile = audit.build_profile(catalogs, "Liberty MP")
        actions = [row for row in profile["actions"] if row["producer_id"] == "RoboticsFacility"]
        self.assertIn(("RoboticsFacilityTrain", "Observer"), {(row["ability_id"], row["output_id"]) for row in actions})
        self.assertNotIn(("GatewayTrain", "Stalker"), {(row["ability_id"], row["output_id"]) for row in actions})

    def test_parent_info_array_template_is_replaced_by_concrete_landing(self):
        catalogs = audit.Catalogs(self.data, Path("build/bin/mpqtool"))
        profile = audit.build_profile(catalogs, "Liberty MP")
        actions = [row for row in profile["actions"] if row["ability_id"] == "BarracksLand"]
        self.assertEqual([(row["producer_id"], row["output_id"]) for row in actions], [("BarracksFlying", "Barracks")])

    def test_html_serializes_only_escaped_report_data_without_external_code(self):
        report = {"source_version": None, "profiles": {"Liberty MP": []},
                  "profile_basis": {"Liberty MP": "synthetic"},
                  "actions": [{"producer_id": "</script><script>alert(1)</script>",
                               "output_id": "Marine"}]}
        rendered = audit.html_report(report)
        self.assertIn("\\u003c/script\\u003e", rendered)
        self.assertNotIn("<script>alert(1)", rendered)
        self.assertNotIn("__REPORT_JSON__", rendered)
        self.assertNotIn("innerHTML", rendered)
        self.assertNotIn("https://", rendered)

    @unittest.skipUnless(shutil.which("node"), "Node.js is needed for the headless HTML smoke check")
    def test_headless_html_filters_and_reverse_requirement_links(self):
        rows = [
            {"profile": "Liberty 5-layer", "race": "Terran", "producer_id": "SCV",
             "output_id": "Barracks", "ability_id": "TerranBuild", "button_id": "Barracks",
             "producer_layer": "Core", "output_layer": "Liberty", "action": "Build",
             "command_slot": "Build1", "button_state": "", "button_defined": "yes",
             "requirements_use": "unit SupplyDepot [CompleteOnly]", "requirements_show": "",
             "use_references": [], "show_references": [], "status": "resolved", "unresolved": ""},
            {"profile": "Liberty 5-layer", "race": "Terran", "producer_id": "Barracks",
             "output_id": "Marine", "ability_id": "BarracksTrain", "button_id": "Marine",
             "producer_layer": "Liberty", "output_layer": "Liberty", "action": "Train",
             "command_slot": "Train1", "button_state": "Restricted", "button_defined": "yes",
             "requirements_use": "AND (unit SupplyDepot [CompleteOnly]; unit Armory [CompleteOnly])",
             "requirements_show": "",
             "use_references": [{"object_id": "SupplyDepot", "source_id": "Alias_SupplyDepot",
                                 "branch_context": ["AND operand 1 of 2", "OR alternative 1 of 2"],
                                 "polarity": "condition", "state": "CompleteOnly"}],
             "show_references": [], "status": "button-restricted", "unresolved": ""},
            {"profile": "Liberty 5-layer", "race": "Protoss", "producer_id": "Gateway",
             "output_id": "Stalker", "ability_id": "GatewayTrain", "button_id": "Stalker",
             "producer_layer": "LibertyMulti", "output_layer": "LibertyMulti", "action": "Train",
             "command_slot": "Train2", "button_state": "Restricted", "button_defined": "yes",
             "requirements_use": "unit CyberneticsCore [CompleteOnly]", "requirements_show": "",
             "use_references": [{"object_id": "CyberneticsCore", "source_id": "CyberneticsCore",
                                 "branch_context": [], "polarity": "condition", "state": "CompleteOnly"}],
             "show_references": [], "status": "button-restricted", "unresolved": ""},
        ]
        report = {"source_version": None, "profiles": {"Liberty MP": [], "Liberty 5-layer": []},
                  "profile_basis": {"Liberty MP": "synthetic", "Liberty 5-layer": "synthetic"},
                  "actions": rows}
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "report.html"
            path.write_text(audit.html_report(report))
            proc = subprocess.run([shutil.which("node"), "tests/sc2_tech_tree_html_smoke.js", str(path)],
                                  text=True, capture_output=True, check=False)
        self.assertEqual(proc.returncode, 0, proc.stderr or proc.stdout)


if __name__ == "__main__":
    unittest.main()
