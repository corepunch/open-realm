import json
import tempfile
import unittest
from pathlib import Path

import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import sc2_galaxy_map_audit as audit


class GalaxyIncludeResolutionTests(unittest.TestCase):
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
