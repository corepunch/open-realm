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

`SC2_DamageApply` consumes resolved shield vitals and `ShieldArmor` before hull
health. Incoming damage is reduced by shield armor while shields remain; excess
then spills to life and is reduced by life armor. With no shields, life armor
applies directly. Each stage retains the engine’s 0.5 minimum damage floor,
and actual applied damage is what the Galaxy damaged event reports. Shield and
life changes publish their respective property events; death and kill credit
remain tied to hull life reaching zero. Invulnerable targets receive no change.
`CGame.DamageMinimum` is read from the selected catalog profile and map
overlays. A catalog with no such field retains the `.5` fixture default.

Damage leaves apply authored `AttributeBonus` values before area fractions, then
subtract `CUnit Armor × CEffectDamage ArmorReduction` from life damage. A missing
ArmorReduction resolves to zero at the catalog boundary. An authored zero is
retained, and a parent value is inherited. For example, `DU_WEAP` explicitly
authors one, while unparented leaves such as `BurndownDamage` do not gain that
reduction. Damage and shield application share this per-victim path. See the
[SC2 damage field reference](https://sc2mapster.wiki.gg/wiki/Data/Effects/Damage)
for the editor field definitions.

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

An accepted Attack order does not prove a weapon effect ran. The map-owned
combat catalog resolves reachable effect nodes into a cached immutable span.
Weapon-bound resolution carries the originating weapon context for authored
filter templates. Behavior-owned roots resolve without a weapon context. Links
retain their authored role, array index and timing. TransferBehavior launch
frames and IssueOrder target frames validate their scoped execution frame and
stay out of executable child traversal. An unknown node, unsupported predicate,
invalid reference, inheritance cycle or
capacity overflow leaves the graph unresolved with a diagnostic.

Persistent nodes retain initial, periodic, final and expiry links separately.
`PeriodCount` is independent of the number of authored interval values, and
periodic offsets retain their indexed positions. `PersistUntilDestroyed` is
inherited with presence-aware overrides, so explicit false clears an inherited
true. The deterministic frame scheduler runs initial and periodic links,
tracks the effect execution context for nested references, and handles authored
expiry and destroy links. Channeled repeats cancel when their source dies,
stops, moves or changes target. A frame catches up at most 64 overdue ticks.
Behavior rows preserve apply, ongoing and remove validator phases. Their
their catalog defaults and explicit values remain distinguishable. Buff stack
limits inherit from `CBehaviorBuff` (default one) and an explicit child value
overrides that limit.
`DisableValidatorArray` is retained as a separate phase: a false validator
temporarily disables the behavior’s effects without removing the behavior,
while a false `RemoveValidatorArray` validator removes it. See the
[Data Editor validator guide](https://s2editor-guides.readthedocs.io/New_Tutorials/04_Data_Editor/071_Validators/).

Missile launch links run on fire and impact links run after distance divided by
authored speed. A resolved ammo mover's maximum speed supplies speed when the
effect omits it. Ammo-unit lifetime can govern launch-only effects that have no
impact link. Missing required impact behavior or a missing positive speed and
mover leaves a graph unresolved. Projectiles use game-owned entities and
scheduled impacts. Full actor behavior, homing, collision and rendering are
outside this implementation.

This remains a bounded SC2 effect interpreter with incomplete game.dll parity.
Unsupported effect kinds and validator families fail closed. Upgrade-driven damage bonuses,
fog visibility and full actor/turret behavior remain outside the implementation.
Turret yaw is instantaneous. Pitch, multiple independent turrets and authored
yaw-rate/idle policies are not simulated. Other morph and burrow command-card
abilities still need ability-specific execution.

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
status separately. The optional weapon sweep unions and deduplicates all 281
Liberty 5-layer unit/hero IDs with the 135 structure IDs into 416 candidate
types. It enumerates every resolved inherited weapon slot, including turret
assignments and alternate slots, then isolates one slot by disabling its
siblings. Candidate targets come from the same three-race roster and pass the
production `SC2_WeaponCanTarget` filters. The test issues the normal attack
target command, advances `SC2_RunFrame` with a deterministic clock at a
non-overlapping edge gap, and records graph, target type, dispatch, observed
damage, and explicit failure reason in `combat/weapons.tsv`. `summary.tsv`
contains the compact census and result counts by race.

The building inventory uses the Liberty 5-layer campaign profile. That layer
can add validators to multiplayer effects such as `CrucioShockCannon`. When the
runtime does not support one of those validators, the affected slot remains an
explicit unresolved result instead of borrowing the multiplayer effect graph.

Profiles are explicit. Liberty loads Core, Liberty, LibertyMulti, LibertyStory
and Liberty campaign layers (5 roots). Swarm multiplayer loads Core, Liberty,
LibertyMulti, Swarm and SwarmMulti (5 roots). Void multiplayer adds Swarm,
SwarmMulti, Void, VoidMulti and BalanceMulti to the shared first three roots
(8 total). Story layers are not part of the expansion multiplayer profiles.
The unscoped mounted `GameData` layer is used only when no explicit Core profile
root is available. Map-local catalog overlays load after the selected profile.

The latest recorded Liberty 5.0.17.98310 acceptance snapshot enumerates 170
weapon slots across Terran 92, Protoss 29 and Zerg 49, from 416 candidate unit
and structure types. It observes damage on 141 slots. The remaining 29 are
reported by row in `combat/weapons.tsv`: 10 authored-disabled slots, 7 dispatch
rejections, 4 slots without a compatible target, 4 missing exact weapon
definitions, 1 incomplete graph and 3 accepted attacks without damage. The
incomplete graph is the Liberty `ThermalLances` path. Its referenced
`ThermalLancesCliffLevel` validator is absent from the supplied catalog, so the
graph remains unresolved. Four rows have no exact weapon definition in the
selected layers. The companion
`combat/gate-activation.tsv` records 10 activation probes for upgrade/buff,
Civilian native and Baneling toggle paths. Seven dispatch rejections have
independent evidence that the unit has no enabled attack command. The report
checker retains all 54 keys from the original baseline and does not count
unresolved, disabled or no-damage rows as successful attacks.

Separate multiplayer-profile probes over the supplied expansion archives report
82 configured Swarm slots with 66 damage observations and 102 configured Void
slots with 76 observations. These denominators use the 5-root Swarm and 8-root
Void production profiles above. They are separate from the Liberty 170-slot
roster. Their LurkerMP
tests use authored cliff/range validators and record 20 primary plus 20 lateral
secondary damage with zero ally damage. The Void Colossus probe records 30
primary plus 30 secondary damage with zero ally damage. These results cover
those focused paths. Other expansion weapon graphs may remain unresolved.

Delayed graphs advance in 100 ms scheduler ticks until damage or a 30 second
bound. Each slot is issued through the production attack order and frame
scheduler with sibling slots isolated. Ten slots are authored disabled at
baseline and tested separately through their applicable behavior, upgrade, or
script activation. Liberty is the default profile and its campaign layer can
add validators unavailable to the multiplayer interpreter, including
validators on `CrucioShockCannon`. Expansion weapon definitions are tested as
separate profiles and are not merged into this 170-slot denominator. The
target exits nonzero while any strict damage slot remains unobserved.

Focused timing tests record Zealot hits at 0 ms and 280 ms, reducing vitality
from 45 to 37 and then 29. They also verify 20 damage from a Photon Cannon
impact. Remaining combat follow-up is tracked in
[issue 739](https://github.com/corepunch/open-realm/issues/739).

```sh
make test-sc2-retail-weapons \
  SC2_ROSTER_DATA=/path/to/StarCraft2 \
  SC2_COMBAT_REPORT_DIR=build/reports/sc2-retail-98310/combat-acceptance
```

The SCV, Probe, and Drone Gather/Return paths now complete in the economy
integration tests. SCV repair and Warp Prism load/unload remain unimplemented.
SiegeTank SiegeMode, WarpPrism PhasingMode, and Zergling-to-Baneling are tested
through their authored actions. Other catalog-resolved direct transform tests
do not claim that every authored form command or model asset works.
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
