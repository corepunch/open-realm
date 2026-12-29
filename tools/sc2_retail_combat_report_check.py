#!/usr/bin/env python3
"""Validate complete weapon-slot identity against the retained first retail audit."""
import argparse
import csv
import sys


def load(path):
    with open(path, newline="", encoding="utf-8") as source:
        rows = list(csv.DictReader(source, delimiter="\t"))
    required = {"race", "unit", "slot", "weapon"}
    if not rows or not required.issubset(rows[0]):
        raise ValueError(f"{path}: missing required TSV columns")
    slots = [row for row in rows if row["slot"] != "-"]
    keyed = {}
    for row in slots:
        key = (row["race"], row["unit"], row["slot"], row["weapon"])
        if key in keyed:
            raise ValueError(f"{path}: duplicate configured weapon slot {key}")
        keyed[key] = row
    return keyed


def validate(baseline, current):
    if len(baseline) != 170:
        raise ValueError(f"baseline has {len(baseline)} configured slots, expected 170")
    outstanding = {key for key, row in baseline.items() if row.get("result") != "damage_observed"}
    if len(outstanding) != 54:
        raise ValueError(f"baseline has {len(outstanding)} non-damage rows, expected 54")
    missing = sorted(set(baseline) - set(current))
    extra = sorted(set(current) - set(baseline))
    regressed = sorted(key for key, row in baseline.items()
                       if row.get("result") == "damage_observed" and
                       current.get(key, {}).get("execution_status", current.get(key, {}).get("result")) != "damage_observed" and
                       not (row.get("reclassified_as") == current.get(key, {}).get("execution_status") and
                            current.get(key, {}).get("disabled_blocked") == "yes"))
    if missing or extra or regressed:
        for key in missing:
            print("missing-current\t" + "\t".join(key))
        for key in extra:
            print("unexpected-current\t" + "\t".join(key))
        for key in regressed:
            print("newly-failing\t" + "\t".join(key))
        raise ValueError("slot inventory or previously passing damage changed")
    return outstanding


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", help="retained original 170-slot TSV")
    parser.add_argument("current", help="current retail sweep TSV")
    args = parser.parse_args()
    baseline = load(args.baseline)
    current = load(args.current)
    outstanding = validate(baseline, current)
    covered_outstanding = sum(key in current for key in outstanding)
    print("metric\tvalue")
    print(f"baseline_slots\t{len(baseline)}")
    print(f"baseline_damage_observed\t{len(baseline) - len(outstanding)}")
    print(f"baseline_outstanding_keys\t{len(outstanding)}")
    print(f"current_slots\t{len(current)}")
    print(f"outstanding_keys_present\t{covered_outstanding}/{len(outstanding)}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        print(f"combat report check: {error}", file=sys.stderr)
        sys.exit(2)
