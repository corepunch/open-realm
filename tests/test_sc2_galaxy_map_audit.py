import json
import contextlib
import io
import tempfile
import unittest
from pathlib import Path

import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import sc2_galaxy_map_audit as audit


class GalaxyIncludeResolutionTests(unittest.TestCase):
    def test_coverage_summary_deduplicates_names_and_groups_family_statuses(self):
        report = {
            "map_count": 2,
            "reports": [
                {"reachable_declared_natives": ["PlayerName", "UISetMode", "GameIsOnline"]},
                {"reachable_declared_natives": ["PlayerName", "UISetMode", "BankLoad"]},
            ],
            "signature_inventory": {
                "PlayerName": {"registration_status": "registered"},
                "UISetMode": {"registration_status": "placeholder_candidate"},
                "GameIsOnline": {"registration_status": "missing"},
                "BankLoad": {"registration_status": "registered"},
            },
        }
        summary = audit.coverage_summary(report)
        self.assertEqual((summary["reachable"], summary["registered"],
                          len(summary["candidates"]), len(summary["missing"])), (4, 3, 1, 1))
        self.assertEqual(summary["families"]["Player"],
                         {"reachable": 1, "registered": 1, "candidates": 0, "missing": 0})
        self.assertEqual(summary["families"]["UI"]["candidates"], 1)
        self.assertEqual(summary["families"]["Game"]["missing"], 1)
        self.assertEqual(audit.native_family("ACos"), "Math")
        self.assertEqual(audit.native_family("MinimapPing"), "Minimap")
        malformed = dict(report); malformed.pop("map_count")
        with self.assertRaisesRegex(ValueError, "map_count"):
            audit.coverage_summary(malformed)
        markdown = audit.format_coverage_summary(report)
        self.assertIn("`GameIsOnline`", markdown)
        self.assertIn("`UISetMode`", markdown)
        self.assertNotIn("Static W4a union", markdown)
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source, output = root / "report.json", root / "summary.md"
            source.write_text(json.dumps(report))
            self.assertEqual(audit.main(["--summary-from-json", str(source), "--summary-output", str(output)]), 0)
            self.assertEqual(output.read_text(), markdown)
            report["signature_inventory"]["GameIsOnline"]["registration_status"]="unrecognized"
            with self.assertRaisesRegex(ValueError,"invalid registration status"):
                audit.coverage_summary(report)
            source.write_text(json.dumps(report))
            with contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit):
                    audit.main(["--summary-from-json", str(source), "--summary-output", str(output)])
                with self.assertRaises(SystemExit):
                    audit.main(["--summary-from-json", str(root / "absent.json"), "--summary-output", str(output)])

    def test_native_collection_preserves_two_same_return_signatures_and_ignores_comments(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            file = root / "natives.galaxy"
            file.write_text('// native int Fake(int x);\n/* native bool Nope(); */\nnative int First(int value);\nnative int Second(bool flag);\n')
            signatures = audit.collect_native_signatures([file], root, {})
            self.assertEqual(set(signatures), {"First", "Second"})
            self.assertEqual(signatures["Second"]["return_type"], "int")
            self.assertEqual(signatures["Second"]["parameters"], "bool flag")

    def test_identical_native_repeat_is_counted_but_conflicting_repeat_errors(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            first, second = root / "a.galaxy", root / "b.galaxy"
            first.write_text("native fixed AIGetTime();\n")
            second.write_text("native fixed AIGetTime();\n")
            self.assertEqual(audit.collect_native_signatures([first, second], root, {})["AIGetTime"]["declaration_count"], 2)
            second.write_text("native int AIGetTime();\n")
            with self.assertRaisesRegex(audit.AuditInputError, "conflicting native declarations"):
                audit.collect_native_signatures([first, second], root, {})

    def test_native_parameter_names_and_spacing_do_not_create_abi_conflicts(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            first, second = root / "a.galaxy", root / "b.galaxy"
            first.write_text("native int GetValue(int player, fixed amount);\n")
            second.write_text("native int GetValue ( int which , fixed value );\n")
            result = audit.collect_native_signatures([first, second], root, {})
            self.assertEqual(result["GetValue"]["declaration_count"], 2)

    def test_host_registry_ignores_comments_and_string_examples(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "registry.c").write_text('/* {"Fake", Fake} */\nconst char *x = "{\\\"AlsoFake\\\", Nope}";\n{"Real", HostReal},\n')
            self.assertEqual(set(audit.host_bindings(root)), {"Real"})

    def test_duplicate_host_names_are_rejected(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "a.c").write_text('{"Foo", HostFoo},\n')
            (root / "b.h").write_text('{"Foo", OtherFoo},\n')
            with self.assertRaisesRegex(audit.AuditInputError, "duplicate host declaration"):
                audit.host_bindings(root)

    def test_identical_duplicate_host_declaration_is_rejected(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "a.c").write_text('{"Foo", HostFoo},\n{"Foo", HostFoo},\n')
            with self.assertRaisesRegex(audit.AuditInputError, "duplicate host declaration"):
                audit.host_bindings(root)

    def test_engine_selectors_preserve_domains_and_numbers(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            file = root / "natives.galaxy"
            file.write_text("const int c_unitPropLevel = 25; // Read-only\nconst int c_unitStatePaused = 9;\nconst int c_heightMapGround = 0;\nconst int c_unitFlagWorker = 3; // Worker flag\nconst int c_unitAttributeShielded = -2; // Shield exception\n/*\nconst int c_unitPropFake = 99;\n*/\nnative int UnitLevel(unit inUnit);\nnative bool UnitTypeTestFlag(int type, int flag);\nnative fixed UnitWeaponDamage(unit u, int attribute);\nnative fixed AIGetTime();\n")
            model = audit.engine_field_model([file], root, {})
            self.assertEqual(model["domains"]["unit_property"]["selectors"][0]["field"], "Level")
            self.assertTrue(model["domains"]["unit_property"]["selectors"][0]["read_only"])
            self.assertEqual(model["domains"]["unit_flag"]["selectors"][0]["value"], 3)
            self.assertIn("UnitTypeTestFlag", model["domains"]["unit_flag"]["api_methods"])
            self.assertEqual(model["domains"]["unit_attribute"]["selectors"][0]["value"], -2)
            self.assertEqual(model["domains"]["unit_attribute"]["selectors"][0]["comment"], "Shield exception")
            self.assertIn("UnitLevel", model["domains"]["unit_property"]["api_methods"])
            self.assertEqual(model["domains"]["unit_state"]["selectors"][0]["value"], 9)
            self.assertEqual(model["domains"]["height_map_selector"]["selectors"][0]["selector"], "c_heightMapGround")
            self.assertEqual(len(model["domains"]["unit_property"]["selectors"]), 1)

    def test_native_regex_preserves_abi_signature(self):
        match = audit.NATIVE.search("native fixed UnitGetLife(unit u, bool bonus);\n")
        self.assertEqual(match.groups(), ("fixed", "UnitGetLife", "unit u, bool bonus"))
        self.assertEqual(match.group(2), "UnitGetLife")

    def test_string_literals_and_comments_do_not_add_calls(self):
        source = 'Run(); "FakeStringCall()"; // FakeLineCall()\n/* FakeBlockCall() */'
        self.assertEqual(audit.ga.CALL.findall(audit.code_only(source)), ["Run"])

    def test_profile_order_selects_different_same_path_library(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            core = root / "Mods/Core.SC2Mod/Base.SC2Data/TriggerLibs/Shared.galaxy"
            liberty = root / "Mods/Liberty.SC2Mod/Base.SC2Data/TriggerLibs/Shared.galaxy"
            swarm = root / "Mods/Swarm.SC2Mod/Base.SC2Data/TriggerLibs/Shared.galaxy"
            for path, value in ((core, 1), (liberty, 2), (swarm, 3)):
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(f"int SharedValue() {{ return {value}; }}\n")
            files, by_relative, by_name, by_trigger = audit.index_files(root)
            owner = root / "Maps/Test/MapScript.galaxy"
            owner.parent.mkdir(parents=True)
            owner.write_text("void InitMap() {}\n")
            selected_liberty, _ = audit.resolve_include(
                "TriggerLibs/shared", owner, owner.parent, "Liberty",
                root, by_relative, by_name, by_trigger)
            selected_swarm, _ = audit.resolve_include(
                "TriggerLibs/SHARED.GALAXY", owner, owner.parent, "Swarm",
                root, by_relative, by_name, by_trigger)
            self.assertEqual(selected_liberty, liberty)
            self.assertEqual(selected_swarm, swarm)
            self.assertNotEqual(selected_liberty.read_text(), selected_swarm.read_text())
            self.assertEqual(len(files), 3)

    def test_unresolved_include_is_not_guessed_from_basename(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            core = root / "Mods/Core.SC2Mod/Base.SC2Data/TriggerLibs/Shared.galaxy"
            core.parent.mkdir(parents=True)
            core.write_text("int SharedValue() { return 1; }\n")
            _, by_relative, by_name, by_trigger = audit.index_files(root)
            owner = root / "Maps/Test/MapScript.galaxy"
            owner.parent.mkdir(parents=True)
            owner.write_text("void InitMap() {}\n")
            selected, alternatives = audit.resolve_include(
                "TriggerLibs/Other/Shared", owner, owner.parent, "Liberty",
                root, by_relative, by_name, by_trigger)
            self.assertIsNone(selected)
            self.assertEqual(alternatives, [])

    def test_unresolved_map_include_returns_nonzero(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            core = root / "mods/core.sc2mod/base.sc2data/triggerlibs"
            core.mkdir(parents=True)
            (core / "natives.galaxy").write_text("native void Present();\n")
            (core / "gamedata").mkdir()
            (core / "gamedata/gamedataallnatives.galaxy").write_text("// generated include list\n")
            script = root / "campaigns/liberty.sc2campaign/base.sc2maps/maps/test.sc2map/mapscript.galaxy"
            script.parent.mkdir(parents=True)
            script.write_text('include "TriggerLibs/Missing"\nvoid InitMap() {}\n')
            output = root / "report.json"
            result = audit.main([
                "--maps-root", str(root), "--galaxy-root", str(root), "--output", str(output)])
            self.assertEqual(result, 1)
            self.assertEqual(json.loads(output.read_text())["reports"][0]["unresolved_includes"],
                             ["TriggerLibs/Missing"])


if __name__ == "__main__":
    unittest.main()
