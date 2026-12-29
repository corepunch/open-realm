# SC2 unit transforms, burial and Tank combat

## Ownership and lifecycle

The game module owns these rules. `g_unit.h` owns burial and unit state, `g_sc2.c`
resolves morph destinations, and `skills/s_attack.c` executes damage. The universal
client passes the existing `hover_value` sample to the SC2 renderer; no network
struct was widened.

`morph <CatalogID>` (with `sv_cheats 1`) and the host's `UnitTransformUnit` binding
replace the catalog type in place. Vital percentages, kills, owner, selection,
map ID, custom values, state flags, AI options and cooldown records survive.
Abilities, weapons, default behaviors and normal property values come from the
new type. Orders/path state are cleared, and model, collision, flight and turret
metadata are refreshed. `UnitFromId` continues to resolve the same entity.

`burrow` is currently a cheat transition, not a racial ability executor. It sets
native read-only `c_unitStateBuried` (bit **0**). Bit **11** is
`c_unitStateHighlightable`, not burial. Burial derives rendering, selection,
movement and targeting restrictions without changing the script-owned Hidden
or MoveSuppressed bits. Unburrow therefore cannot remove a script's independent
locks. Buried units do not participate in collision pushing. Detection and
burrowed combat/movement variants are still outside this prototype.

## Shield and hull damage

`SC2_WeaponDamage` consumes resolved shield vitals and `ShieldArmor` before hull
health. Incoming damage is reduced by shield armor while shields remain; excess
then spills to life and is reduced by life armor. With no shields, life armor
applies directly. Each stage retains the engine’s 0.5 minimum damage floor,
and actual applied damage is what the Galaxy damaged event reports. Shield and
life changes publish their respective property events; death and kill credit
remain tied to hull life reaching zero. Invulnerable targets receive no change.

The Liberty catalog authors shield vitals as `ShieldsStart` and `ShieldsMax`;
the resolver accepts those names and the existing singular aliases. `ShieldArmor`
is a per-unit numeric catalog field with zero as the default. Shield armor
upgrades are not applied because upgrade effect resolution is not implemented.
The `shield_damage_absorbs_overflows_and_publishes` headless test covers full
shield absorption, overflow, shield-only hits, depleted shields, invulnerability,
death/kill credit and both property events.

## Catalog and rendering contracts

The retail reference is the locally supplied Liberty/Core SC2 catalog, not a
project-specific weapon name:

- `CUnit.WeaponArray` contains both `Link` and `Turret`. Indexed turret-only
  overrides preserve the weapon link; an empty `Turret` clears it. Unindexed
  turret-only entries do not create weapons. `CWeapon.TurretName` is not this
  assignment.
- SiegeTankSieged uses `CrucioShockCannon`, whose effect is
  `CrucioShockCannonSet`. That set contains `CrucioShockCannonBlastSet` and
  `CrucioShockCannonDirected`; the nested set contains `CrucioShockCannonBlast`.
- `TargetRadiusSmall` and `TargetRadiusLarge` are
  `CValidatorUnitCompareField` rows: Radius LT 1.25 and GE 1.25 respectively.
  These predicates choose splash for small targets and direct damage for large
  targets, rather than applying both leaves to every shot.
- The Liberty blast has radius/fraction pairs `(0.4687, 1)`, `(0.7812, 0.5)`,
  `(1.25, 0.25)`. SearchFilters admits ground units and excludes self, missiles,
  stasis, dead, hidden and invulnerable units; it does **not** exclude allies.
  Amount and bands are read from data, not constants in the combat loop.
- The stock Tank M3 exposes its yaw joint as `Ref_TurretZ`. The renderer rotates
  that joint's orientation while retaining its translation, so the turret does
  not orbit the model origin. Moving units reset the sampled turret heading to
  their body heading. Morphing to a unit without a turret clears the sample.

`sc2_combat_catalog.h` resolves bounded CEffectSet/CEffectDamage trees, parent
inheritance, indexed array overrides/removals, radius validators, search masks
and per-band fractions. The smallest containing band determines secondary
impact damage. The primary target receives one direct impact per applicable
leaf. Armor and death/event publication use the same game-owned path for primary
and secondary victims. Unsupported graphs/validators produce diagnostics and
fail resolution instead of silently selecting an arbitrary damage leaf.

Weapon presentation resolution keeps `CWeapon`, `CWeaponLegacy`, and
`CWeaponStrafe` classes separate. Base and legacy rows inherit their authored
default fields; explicit zero values override defaults. The legacy `##id##`
Effect token expands to the concrete weapon id after inheritance, allowing a
child Effect to replace it. Unknown weapon ids, missing parents, cycles, and
malformed tokens fail without retaining partial fallback data.

An accepted Attack order does not prove a weapon effect ran. Current combat
execution has no timed `CEffectCreatePersistent` or projectile
`CEffectLaunchMissile` handler, so those graphs remain explicit unresolved
effects and leave target vitals unchanged; the catalog audit records command
acceptance and observed damage separately.

This is not a general SC2 effect interpreter: missiles, persistent effects,
other validator families, attribute bonuses, shield absorption, cliff/fog
visibility rules and full actor/turret behavior remain unimplemented. Turret yaw
is instantaneous; pitch, multiple independent turrets and authored yaw-rate/idle
policies are not simulated. Other morph and burrow command-card abilities still
need ability-specific execution.

## Verification

The default regressions use generated fixture archives and synthetic model
matrices; they do not require installed retail assets or an interactive game
launch. The optional unit action matrix requires local retail catalog data but
does not load or verify M3 files.

```sh
make test-sc2
make opensc2
make test
```

For retail unit and ability coverage, set `SC2_ROSTER_DATA` to a local SC2 data
root. The target can write the unit, effect, and Markdown reports under an
overridden `build/reports` directory:

```sh
make test-sc2-retail-unit-actions \
  SC2_ROSTER_DATA=/path/to/StarCraft2 \
  SC2_UNIT_ACTION_MATRIX_PATH=build/reports/sc2-retail-98310/unit-actions.tsv \
  SC2_UNIT_ACTION_EFFECT_PATH=build/reports/sc2-retail-98310/unit-effects.tsv \
  SC2_UNIT_ACTION_REPORT_PATH=build/reports/sc2-retail-98310/unit-actions.md
```

The action matrix covers all 281 resolved retail unit/hero rows, recording
ability registration, dispatcher support, UI gate, command issue, and effect
status separately. The current retail run advances Marine, Zealot, and Zergling
through `SC2_RunFrame`; Marine GuassRifle and Zergling Claws reduce target
vitality. Zealot Attack is accepted, but `PsiBladesBurst` is an unsupported
`CEffectCreatePersistent`, so it causes no damage and the optional target stays
red. The SCV, Probe, and Drone Gather/Return paths now complete in the economy
integration tests. SCV repair and Warp Prism load/unload remain unimplemented.
SiegeTank SiegeMode, WarpPrism PhasingMode, and Zergling-to-Baneling are tested
through their authored actions. Other catalog-resolved direct transform tests
do not claim that every authored form command or model asset works.
The latest all-unit action sweep passed 2802/2805 assertions. Its three
remaining failures are the unsupported Zealot `PsiBladesBurst` effect and its
two damage/effect observations.
The frame fixture disables collision queries, so it does not verify a mobile
unit reaching melee range without overlapping another unit.

- `sc2_control.transform_preserves_state_across_type_change`: identity, script
  values/locks and vitals through transformation.
- `sc2_control.burrow_command_toggles_burrowed_state`: command and inverse,
  native bit collision, effective movement lock and independent script locks.
- `sc2_control.retail_tank_effects_turret_and_cooldown`: retail-shaped catalog,
  actual attack command and `SC2_RunFrame`, bands, filters/friendly fire, cooldown,
  complementary validators, death/kill credit, a non-stock inherited variant,
  and native Galaxy transformation.
- `sc2_control.shield_damage_absorbs_overflows_and_publishes`: catalog shield inheritance, shield armor, overflow, and combat events.
- `sc2_map.weapon_presentation_resolves_damage_and_splash`: nested sets,
  inheritance/partial bands, weapon defaults and `##id##` expansion, explicit
  zero overrides, rejected unknown/missing/cyclic rows and invalid tokens,
  plus turret overrides.
- `sc2_unit_actions.retail_roster_buttons_and_dispatch_status`: retail
  per-unit ability registration, dispatcher support, gate, and issue status.
- `sc2_unit_actions.retail_worker_transport_command_gates_match_dispatch`:
  selected SCV, Probe, Drone, and Warp Prism command gate/issue consistency.
- `sc2_unit_actions.retail_three_race_moves_advance_in_frame_scheduler` and
  `sc2_unit_actions.retail_three_race_weapons_damage_through_frame_scheduler`:
  observed movement/damage effects after production command issue.
- `sc2_unit_actions.retail_race_forms_and_zerg_burrow_update_production_state`:
  catalog form transitions and Zerg burrow/unburrow state changes.
- `sc2_map.turret_pivot_and_snapshot_transport`: joint lookup, pivot-preserving
  matrix rotation and packed heading network round trips.

See also [selection and control](selection-and-control.md),
[unit audit](sc2-unit-types-audit.md) and [cheat commands](../../cheat-commands.md).
