"""Tests for the SC2 unit catalog audit; no retail data required."""
from __future__ import annotations

import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
SPEC = importlib.util.spec_from_file_location("sc2_unit_catalog_audit", ROOT / "tools/sc2_unit_catalog_audit.py")
AUDIT = importlib.util.module_from_spec(SPEC)
assert SPEC.loader
SPEC.loader.exec_module(AUDIT)


class CatalogAuditTest(unittest.TestCase):
    def test_ordered_overlay_inheritance_categories_and_objectunit_maps(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            roots = [base / item for item in AUDIT.PREFERRED_ROOTS[:2]]
            for root in roots:
                root.parent.mkdir(parents=True, exist_ok=True)
                root.write_bytes(b"fixture archive")
            tool = base / "mpqtool"
            tool.write_text("""#!/usr/bin/env python3
import pathlib, sys
root = pathlib.Path(sys.argv[2]).relative_to(pathlib.Path(%r)).as_posix()
if root.endswith('Core.SC2Mod/Base.SC2Data'):
 print('<Catalog><CUnit id="Base" parent=""><Race value="Terr"/><EditorCategories value="ObjectType:Unit"/><Life value="10"/></CUnit><CUnit id="Hero" parent="Base"><EditorCategories value="ObjectType:Hero"/></CUnit><CUnit id="Other"><Race value="Prot"/><EditorCategories value="ObjectFamily:Other"/></CUnit></Catalog>')
else:
 print('<Catalog><CUnit id="Base"><Life value="20"/></CUnit><CUnit id="Zed"><Race value="Zerg"/><EditorCategories value="ObjectType:Unit,ObjectType:Hero"/></CUnit></Catalog>')
""" % str(base))
            tool.chmod(0o755)
            loose = base / "mods/swarm.sc2mod/base.sc2data/gamedata"
            loose.mkdir(parents=True)
            (loose / "unitdata.xml").write_text(
                '<Catalog><CUnit id="SwarmOnly"><Race value="Zerg"/>'
                '<EditorCategories value="ObjectType:Unit"/></CUnit></Catalog>')
            map_dir = base / "Maps" / "Map.SC2Components"
            map_dir.mkdir(parents=True)
            (map_dir / "Objects").write_text('<Objects><ObjectUnit Id="4" UnitType="Hero" Player="2"/><ObjectUnit Id="5" UnitType="Absent"/></Objects>')
            report = AUDIT.build_report(base, tool, [map_dir])
            self.assertEqual(report["catalog_roots"], [p.relative_to(base).as_posix() for p in roots])
            self.assertEqual(report["counts"]["Terran"], {"all_race_tagged": 2, "object_type_unit": 1,
                             "object_type_hero": 1, "object_type_unit_or_hero": 2})
            self.assertEqual(report["counts"]["Protoss"]["all_race_tagged"], 1)
            self.assertEqual(report["counts"]["Zerg"]["object_type_unit_or_hero"], 1)
            self.assertEqual(report["additional_profiles"]["Swarm"]["counts"]["Zerg"]["all_race_tagged"], 2)
            self.assertNotIn("SwarmOnly", [row["id"] for row in report["rosters"]["Zerg"]])
            marine = next(row for row in report["rosters"]["Terran"] if row["id"] == "Base")
            self.assertEqual(marine["fields"]["Life"], "20")
            hero = next(row for row in report["rosters"]["Terran"] if row["id"] == "Hero")
            self.assertEqual(hero["fields"]["Race"], "Terr")
            self.assertEqual(report["project_maps"][str(map_dir)]["missing_catalog_types"], ["Absent"])

    def test_bad_catalog_tool_result_is_not_silently_ignored(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            archive = base / AUDIT.PREFERRED_ROOTS[0]
            archive.parent.mkdir(parents=True)
            archive.write_bytes(b"fixture archive")
            tool = base / "mpqtool"
            tool.write_text("#!/bin/sh\necho 'fixture failure' >&2\nexit 9\n")
            tool.chmod(0o755)
            with self.assertRaisesRegex(AUDIT.AuditInputError, "fixture failure"):
                AUDIT.cat(tool, archive, "GameData/UnitData.xml")

    def test_missing_map_objects_file_fails(self):
        with tempfile.TemporaryDirectory() as temp:
            with self.assertRaisesRegex(AUDIT.AuditInputError, "missing Objects"):
                AUDIT.parse_project_map(Path(temp))

    def test_loose_catalog_malformed_or_empty_fails(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp)
            root = base / AUDIT.PREFERRED_ROOTS[0]
            unit_data = root / "gamedata" / "unitdata.xml"
            unit_data.parent.mkdir(parents=True)
            unit_data.write_text("<Catalog>")
            with self.assertRaisesRegex(AUDIT.AuditInputError, "malformed catalog XML"):
                AUDIT.load_profile(base, [root], Path("unused"))
            unit_data.write_text("<Catalog />")
            with self.assertRaisesRegex(AUDIT.AuditInputError, "no CUnit records"):
                AUDIT.load_profile(base, [root], Path("unused"))


if __name__ == "__main__":
    unittest.main()
