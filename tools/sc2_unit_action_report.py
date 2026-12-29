#!/usr/bin/env python3
"""Render the in-engine SC2 retail unit action matrix as Markdown."""

import argparse
import csv
from collections import Counter, defaultdict
from pathlib import Path


def load_matrix(path: Path):
    lines = path.read_text().splitlines()
    notes = [line[2:] for line in lines if line.startswith("# ")]
    rows = list(csv.DictReader((line for line in lines if line and not line.startswith("#")), delimiter="\t"))
    if not rows:
        raise ValueError(f"action matrix is empty: {path}")
    required = {"race", "unit", "model_path", "mover", "mobile", "speed", "weapons", "abilities", "buttons"}
    if not required.issubset(rows[0]):
        raise ValueError("action matrix is missing required columns: " + ", ".join(sorted(required - set(rows[0]))) )
    return notes, rows


def load_effects(path):
    if path is None:
        return []
    rows = []
    for line_number, line in enumerate(path.read_text().splitlines(), 1):
        if not line:
            continue
        fields = line.split("\t")
        if fields[0] == "move" and len(fields) == 8:
            action, race, unit, command, outcome, start, end, speed = fields
            if command not in {"accepted", "rejected"} or outcome not in {"frame_advanced", "no_motion"}:
                raise ValueError(f"invalid movement effect row at {path}:{line_number}")
            rows.append({"action": action, "race": race, "unit": unit, "command": command,
                         "outcome": outcome, "detail": f"{start} → {end} (speed {speed})"})
        elif fields[0] == "attack" and len(fields) == 9:
            action, race, unit, weapon, command, outcome, effect, before, after = fields
            if command not in {"accepted", "rejected"} or outcome not in {"damage_effect_resolved", "effect_unsupported"}:
                raise ValueError(f"invalid attack effect row at {path}:{line_number}")
            if outcome == "damage_effect_resolved" and float(after) >= float(before):
                outcome = "damage_not_observed"
            elif outcome == "effect_unsupported" and float(after) != float(before):
                outcome = "unexpected_damage"
            rows.append({"action": action, "race": race, "unit": unit, "command": command,
                         "outcome": outcome, "detail": f"{weapon} → {effect}: {before} → {after}"})
        elif fields[0] in {"work", "repair", "transport"} and len(fields) == 6:
            action, race, unit, command, outcome, effect = fields
            if outcome not in {"rejected_unimplemented", "rejected_gate", "accepted"} or effect != "not_run":
                raise ValueError(f"invalid rejected-command row at {path}:{line_number}")
            rows.append({"action": action, "race": race, "unit": unit, "command": command,
                         "outcome": outcome, "detail": effect})
        elif fields[0] in {"form", "burrow"} and len(fields) == 6:
            action, race, unit, command, outcome, detail = fields
            accepted = {"form": {"direct_transform_applied", "transform_rejected"},
                        "burrow": {"state_applied", "state_mismatch"}}[action]
            if outcome not in accepted:
                raise ValueError(f"invalid form effect row at {path}:{line_number}")
            rows.append({"action": action, "race": race, "unit": unit, "command": command,
                         "outcome": outcome, "detail": detail})
        else:
            raise ValueError(f"malformed effect row at {path}:{line_number}")
    if path is not None and not rows:
        raise ValueError(f"effect matrix is empty: {path}")
    if path is not None:
        observed = {(row["action"], row["race"]) for row in rows}
        races = ("Terran", "Protoss", "Zerg")
        expected = {(action, race) for action in ("move", "attack", "work", "form") for race in races}
        expected.update({("burrow", "Zerg"), ("repair", "Terran"), ("transport", "Protoss")})
        if observed != expected:
            missing = sorted(expected - observed)
            extra = sorted(observed - expected)
            raise ValueError(f"incomplete race/action effect coverage at {path}: missing={missing}, extra={extra}")
    return rows


def parse_buttons(value):
    parsed = []
    for item in filter(None, value.split(";")):
        if "{" not in item or not item.endswith("}"):
            raise ValueError(f"malformed button status: {item!r}")
        label, status = item[:-1].split("{", 1)
        face, _, abilcmd = label.rpartition("[")
        if not face or not label.endswith("]"):
            raise ValueError(f"malformed button label: {label!r}")
        fields = status.split("|")
        if len(fields) != 5:
            raise ValueError(f"malformed button status fields: {status!r}")
        parsed.append({"face": face, "abilcmd": abilcmd[:-1], "registered": fields[0],
                       "dispatcher": fields[1], "gate": fields[2], "issue": fields[3], "effect": fields[4]})
    return parsed


def render(notes, rows, effects=()):
    race_counts = Counter(row["race"] for row in rows)
    totals = Counter()
    by_race = defaultdict(Counter)
    for row in rows:
        for button in parse_buttons(row["buttons"]):
            for key in ("registered", "dispatcher", "gate", "issue", "effect"):
                value = button[key]
                totals[f"{key}:{value}"] += 1
                by_race[row["race"]][f"{key}:{value}"] += 1
    lines = [
        "# SC2 retail unit action matrix",
        "",
        "Source: in-engine audit using the selected retail catalog and the roster generated by `sc2_retail_roster_manifest.py`.",
        "",
        "The report separates authored ability/card registration, dispatcher support, UI gating, command issue, and observed effects. `not_checked_after_issue` means the handler accepted a queued target command but movement or combat was not advanced in this per-unit pass. `not_run` means the command was rejected before effect. Model paths are catalog results; this pass does not load or verify M3 assets.",
        "",
        "Nested card submenu contents are outside the current runtime presentation API and are not listed here. TechTree/upgrade findings are owned by the separate TechTree audit.",
        "",
        "## Counts",
        "",
        "| Race | Unit/hero rows | Buttons | Registered ability links | Dispatcher supported | Gate enabled | Accepted | Rejected | Confirmed stop effect |",
        "|---|---:|---:|---:|---:|---:|---:|---:|---:|",
    ]
    for race in ("Terran", "Protoss", "Zerg"):
        c = by_race[race]
        button_n = sum(1 for row in rows if row["race"] == race for _ in parse_buttons(row["buttons"]))
        accepted = c["issue:accepted"]
        rejected = sum(v for k, v in c.items() if k.startswith("issue:rejected_"))
        lines.append(f"| {race} | {race_counts[race]} | {button_n} | {c['registered:registered']} | {c['dispatcher:supported']} | {c['gate:enabled']} | {accepted} | {rejected} | {c['effect:confirmed_stop']} |")
    lines.extend(["", "## Per-unit matrix", "", "| Race | Unit | Move / weapon data | Registered abilities | Base-card commands: dispatcher, issue, effect |", "|---|---|---|---|---|"])
    for row in rows:
        movement = f"mobile={row['mobile']}, speed={row['speed']}, weapons={row['weapons'] or 'none'}"
        buttons = parse_buttons(row["buttons"])
        command_text = "<br>".join(
            f"{b['face']} (`{b['abilcmd'] or 'no AbilCmd'}`): {b['dispatcher']}, {b['issue']}, {b['effect']}"
            for b in buttons
        ) or "no base-card buttons"
        lines.append(f"| {row['race']} | `{row['unit']}` | {movement} | `{row['abilities'] or 'none'}` | {command_text} |")
    if effects:
        lines.extend(["", "## Frame behavior checks", "",
                      "Move, Attack, harvest/repair, and transport rows exercise production command gating. Attack acceptance is separate from observed vitality change. Form and burrow rows call the production state transitions directly; they do not prove the authored ability command works. The melee sample uses synthetic point-blank positions with collision queries disabled; collision-free approach to melee range is not claimed.",
                      "", "| Action | Race | Unit | Command | Frame result | Evidence |", "|---|---|---|---|---|---|"])
        for effect in effects:
            if effect["action"] == "move":
                result = "position advanced" if effect["command"] == "accepted" and effect["outcome"] == "frame_advanced" else "FAILED: no accepted frame motion"
            elif effect["action"] == "attack":
                if effect["command"] != "accepted":
                    result = "FAILED: attack command rejected"
                elif effect["outcome"] == "damage_effect_resolved":
                    result = "damage confirmed"
                elif effect["outcome"] == "effect_unsupported":
                    result = "FAILED: effect unsupported; no damage"
                elif effect["outcome"] == "damage_not_observed":
                    result = "FAILED: resolved effect caused no damage"
                else:
                    result = "FAILED: unsupported effect changed vitality"
            elif effect["action"] == "form":
                result = "direct transform applied" if effect["outcome"] == "direct_transform_applied" else "FAILED: transform rejected"
            elif effect["action"] == "burrow":
                result = "state applied" if effect["outcome"] == "state_applied" else "FAILED: state mismatch"
            else:
                result = {"rejected_unimplemented": "rejected as unsupported; effect not run",
                          "rejected_gate": "rejected by unit state; effect not run",
                          "accepted": "command accepted; effect not checked"}[effect["outcome"]]
            lines.append(f"| {effect['action']} | {effect['race']} | `{effect['unit']}` | {effect['command']} | {result} | {effect['detail']} |")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("matrix", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--effects", type=Path)
    args = parser.parse_args()
    notes, rows = load_matrix(args.matrix)
    effects = load_effects(args.effects)
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(render(notes, rows, effects))
    print(f"wrote {args.report}: {len(rows)} unit/hero rows")


if __name__ == "__main__":
    main()
