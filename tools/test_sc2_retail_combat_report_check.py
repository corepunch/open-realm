import csv
import contextlib
import io
import tempfile
import unittest
from pathlib import Path

import sc2_retail_combat_report_check as report_check


def rows():
    baseline = {}
    current = {}
    for index in range(170):
        key = ("Terran", f"Unit{index:03d}", "0", f"Weapon{index:03d}")
        result = "damage_observed" if index < 116 else "catalog_unresolved"
        baseline[key] = {"race": key[0], "unit": key[1], "slot": key[2], "weapon": key[3], "result": result}
        current[key] = {"race": key[0], "unit": key[1], "slot": key[2], "weapon": key[3], "execution_status": "damage_observed"}
    return baseline, current


class CombatReportCheckTests(unittest.TestCase):
    def assert_rejected(self, baseline, current):
        with contextlib.redirect_stdout(io.StringIO()), self.assertRaisesRegex(ValueError, "inventory"):
            report_check.validate(baseline, current)

    def test_exact_inventory_and_outstanding_coverage(self):
        baseline, current = rows()
        self.assertEqual(len(report_check.validate(baseline, current)), 54)

    def test_missing_key_fails(self):
        baseline, current = rows()
        current.pop(next(iter(current)))
        self.assert_rejected(baseline, current)

    def test_moved_key_fails(self):
        baseline, current = rows()
        row = current.pop(next(iter(current)))
        row["unit"] = "MovedUnit"
        current[(row["race"], row["unit"], row["slot"], row["weapon"])] = row
        self.assert_rejected(baseline, current)

    def test_new_failure_of_previously_passing_key_fails(self):
        baseline, current = rows()
        next(iter(current.values()))["execution_status"] = "dispatch_rejected"
        self.assert_rejected(baseline, current)

    def test_duplicate_slot_key_fails(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "duplicate.tsv"
            with path.open("w", newline="", encoding="utf-8") as output:
                writer = csv.DictWriter(output, fieldnames=["race", "unit", "slot", "weapon"], delimiter="\t")
                writer.writeheader()
                row = {"race": "Terran", "unit": "Marine", "slot": "0", "weapon": "GaussRifle"}
                writer.writerow(row)
                writer.writerow(row)
            with self.assertRaisesRegex(ValueError, "duplicate"):
                report_check.load(path)


if __name__ == "__main__":
    unittest.main()
