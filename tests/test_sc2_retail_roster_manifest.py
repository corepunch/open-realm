import unittest
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.sc2_retail_roster_manifest import build_manifest


class RetailRosterManifestTests(unittest.TestCase):
    def report(self):
        return {
            "catalog_roots": [
                "Mods/Core.SC2Mod/Base.SC2Data",
                "Mods/Liberty.SC2Mod/Base.SC2Data",
                "Mods/LibertyMulti.SC2Mod/Base.SC2Data",
                "Campaigns/LibertyStory.SC2Campaign/Base.SC2Data",
                "Campaigns/Liberty.SC2Campaign/Base.SC2Data",
            ],
            "missing_primary_roots": [],
            "counts": {
                race: {"object_type_unit_or_hero": (2 if race == "Terran" else 1)}
                for race in ("Terran", "Protoss", "Zerg")
            },
            "rosters": {
                "Terran": [
                    {"id": "Marine", "object_types": ["Unit"], "fields": {
                        "LifeStart": "45", "LifeMax": "45", "EnergyStart": "0",
                        "EnergyMax": "0", "ShieldStart": "2", "ShieldMax": "3",
                        "Speed": "2.25", "Mover": "Ground"}},
                    {"id": "EmptyMover", "object_types": ["Unit"], "fields": {"Mover": ""}},
                    {"id": "Bullet", "object_types": ["Projectile"], "fields": {}},
                ],
                "Protoss": [{"id": "ZealotHero", "object_types": ["Hero"], "fields": {"LifeMax": "100"}}],
                "Zerg": [{"id": "Zergling", "object_types": ["Unit", "Melee"], "fields": {"LifeMax": "35"}}],
            },
        }

    def test_selects_unit_and_hero_and_formats_inherited_properties(self):
        content, counts = build_manifest(self.report())
        self.assertEqual(counts, {"Terran": 2, "Protoss": 1, "Zerg": 1})
        self.assertEqual(content.splitlines()[0], "#counts|2|1|1")
        self.assertIn("Terran|Marine|45|45|0|0|2|3|2.25|Ground", content)
        self.assertIn("Terran|EmptyMover|nan|nan|nan|nan|nan|nan|nan|!empty", content)
        self.assertIn("Protoss|ZealotHero|nan|100|nan|nan|nan|nan|nan|~", content)
        self.assertNotIn("Bullet", content)

    def test_rejects_missing_retail_layers_and_count_mismatch(self):
        report = self.report()
        report["catalog_roots"].pop()
        with self.assertRaisesRegex(ValueError, "incomplete"):
            build_manifest(report)
        report = self.report()
        report["counts"]["Terran"]["object_type_unit_or_hero"] = 3
        with self.assertRaisesRegex(ValueError, "counts disagree"):
            build_manifest(report)


if __name__ == "__main__":
    unittest.main()
