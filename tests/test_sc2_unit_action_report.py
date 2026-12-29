import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import sc2_unit_action_report as report


class UnitActionReportTests(unittest.TestCase):
    def test_renders_all_races_and_keeps_issue_separate_from_effect(self):
        rows = [
            {"race": race, "unit": unit, "model_path": "model.m3", "mover": "Ground",
             "mobile": "1", "speed": "2", "weapons": "Gun", "abilities": "move;attack",
             "buttons": "Move[move,Move]{registered|supported|enabled|accepted|not_checked_after_issue};"
                        "Harvest[harvest,Gather]{registered|rejected|rejected|rejected_unimplemented|not_run}"}
            for race, unit in (("Terran", "SCV"), ("Protoss", "Probe"), ("Zerg", "Drone"))
        ]
        text = report.render([], rows)
        self.assertIn("| Terran | 1 |", text)
        self.assertIn("| Protoss | 1 |", text)
        self.assertIn("| Zerg | 1 |", text)
        self.assertIn("accepted, not_checked_after_issue", text)
        self.assertIn("rejected_unimplemented, not_run", text)

    def test_rejects_empty_matrix(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "empty.tsv"
            path.write_text("# no units\n")
            with self.assertRaisesRegex(ValueError, "empty"):
                report.load_matrix(path)

    def test_rejects_malformed_button_status(self):
        with self.assertRaisesRegex(ValueError, "malformed button status"):
            report.parse_buttons("Move[move,Move]{registered|supported}")

    def test_renders_production_frame_effects_separately(self):
        rows = [
            {"race": "Terran", "unit": "Marine", "model_path": "model.m3", "mover": "Ground",
             "mobile": "1", "speed": "2", "weapons": "Gun", "abilities": "move;attack",
             "buttons": "Attack[attack,Execute]{registered|supported|enabled|accepted|not_checked_after_issue}"}
        ]
        effects = [
            {"action": "move", "race": "Terran", "unit": "Marine", "command": "accepted",
             "outcome": "frame_advanced", "detail": "10 → 10.2"},
            {"action": "attack", "race": "Protoss", "unit": "Zealot", "command": "accepted",
             "outcome": "effect_unsupported", "detail": "PsiBlades → PsiBladesBurst: 45 → 45"},
        ]
        text = report.render([], rows, effects)
        self.assertIn("## Frame behavior checks", text)
        self.assertIn("position advanced", text)
        self.assertIn("effect unsupported; no damage", text)

    def test_reports_a_resolved_weapon_that_did_not_change_vitality(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "effects.tsv"
            lines = ["attack\tTerran\tMarine\tGun\taccepted\tdamage_effect_resolved\tDamage\t45\t45"]
            for race in ("Terran", "Protoss", "Zerg"):
                lines.extend((f"move\t{race}\tMover\taccepted\tframe_advanced\t10\t10.2\t2",
                              f"work\t{race}\tWorker\tHarvest,Gather\trejected_unimplemented\tnot_run",
                              f"form\t{race}\tUnit\tForm\tdirect_transform_applied\tcatalog_state_updated"))
                if race != "Terran":
                    lines.append(f"attack\t{race}\tUnit\tGun\taccepted\teffect_unsupported\tEffect\t45\t45")
            lines.extend(("repair\tTerran\tSCV\tRepair,Execute\trejected_unimplemented\tnot_run",
                          "transport\tProtoss\tWarpPrism\tCargo,Load\trejected_unimplemented\tnot_run",
                          "burrow\tZerg\tDrone\tUnitBurrow\tstate_applied\tstate_observed"))
            path.write_text("\n".join(lines) + "\n")
            effects = report.load_effects(path)
            attack = next(row for row in effects if row["action"] == "attack" and row["race"] == "Terran")
            self.assertEqual(attack["outcome"], "damage_not_observed")
            self.assertIn("FAILED: resolved effect caused no damage", report.render([], [], effects))

    def test_requires_move_and_attack_effect_rows_for_each_race(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "effects.tsv"
            path.write_text("move\tTerran\tMarine\taccepted\tframe_advanced\t10\t10.2\t2\n")
            with self.assertRaisesRegex(ValueError, "incomplete race/action effect coverage"):
                report.load_effects(path)


if __name__ == "__main__":
    unittest.main()
