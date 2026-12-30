# SC2 economy, production, and harvesting

## Runtime ownership

Player minerals, vespene, used supply, and supply cap are server state. Unit
accounting follows the edict through initialization, ownership changes, death,
revival, transformation, and removal. Production reserves authored costs and
supply when the order is accepted into its queue. This happens before active
progress begins. Created units reconcile the supply reservation once. Provider
supply becomes active only when its structure completes.

Harvest state is stored on the worker edict. Only active workers are ticked.
Gather resolves the worker's authored `CAbilHarvest`, resource type/state,
linked resource behavior, and a same-owner completed depot with the matching
`ResourceDropOff` index. The worker walks to the resource, removes the authored
haul amount from property 22, carries it, and credits the matching player
resource on return. Move and Stop preserve carried cargo. The authored Return
command sends it to a valid depot. Death, removal, and transformation clear the
worker's job and cargo. Initial resource stock comes from linked
`CBehaviorResource.Contents` when present. Optional resource fields remain
optional. The runtime does not infer a rate or drop-off from a unit name.

Build placement uses the output unit's authored `BuiltOn` list when present.
The refinery, assimilator, and extractor can therefore require their catalog
geyser target. Unit Structure classification and production queue capacity are
also read from their authored catalog fields.

For gas, the raw geyser supplies starting `Contents` and the completed
refinery, assimilator, or extractor supplies its race-specific harvest
behavior. All three completed structures author a 1.981 second harvest time
and a four-unit haul. The raw geyser is the build placement target. Workers
gather from the completed structure.

## Verification

The focused local tests cover economy accounting and unit lifecycle, active
harvest scheduling, cargo preservation on Move, explicit Return, depletion,
and the real three-race action paths. The optional retail target also writes an
action matrix and unlock-sequence reports. It records order acceptance
separately from completed effects. An accepted button or queued action alone
is not reported as a completed build, train, research, morph, or harvest.

```sh
make test-sc2-engine
make test-sc2-retail-production-actions \
  SC2_ROSTER_DATA=/path/to/StarCraft2 \
  SC2_PRODUCTION_REPORT_DIR=build/reports/sc2-retail-98310/production
```

The retail test uses headless `ClientCommand` button, point, and target input.
It advances production, movement, and harvest through `SC2_RunFrame`. The report
files are `actions.tsv`, `unlock-sequences.csv`, and `techtree-native.csv` under
`SC2_PRODUCTION_REPORT_DIR`. A nonzero target exit preserves the report. It
distinguishes a missing action, rejected order, failed completion, and absent
resource effect from a verified success.

The focused sequence tests include SupplyDepot→Barracks→Marine and
FactoryTechLabResearch→SiegeTech→SiegeMode. Gas construction checks the exact
`BuiltOn` geyser relationship. It refuses an unrelated target before accepting
a valid placement. Research tests distinguish queued, active, completed, and
canceled upgrade state, including the authored `Not QueuedOrBetter` suppression.

The focused regression code is in `games/starcraft-2/game/tests/t_economy.h`,
`t_harvest.h`, and `t_retail_economy_actions.h`. The all-unit action sweep in
`t_unit_actions.h` records ability registration, dispatcher support, UI gate,
target-pending/queue acceptance, and observed completion as separate fields.
This is selected integration coverage. It does not claim that every retail
producer, unit, upgrade, ability, or catalog action works.

## TechTree natives

TechTree permission state is keyed by player and authored unit, upgrade,
behavior, requirement, or ability command. Unit and upgrade permissions are
checked by the production action gate. Behavior permission is checked before
an ability toggle applies its authored behaviors. Global requirements and
specific requirement switches control evaluation of the catalog's Use and
Show requirement trees. Disabling restrictions bypasses default restricted
button states; explicit player overrides remain in force.

Unit and upgrade counts use the retail seven-value `countType` enum. Queued,
active, complete, incomplete, and revivable counts are derived from live
production and unit state. The `OrBetter` values include their documented
lower states. Player-granted upgrade levels contribute to complete counts.
Behavior counts use the same completion modes on owned live unit stacks.
Uninstantiated production queue items have no behavior instances, so queued
only is zero and queued-or-better includes observed in-progress and complete
stacks. The per-unit behavior count uses the same mode predicate.
Unit production relationships read compiled catalog action outputs. The
forward natives list a producer's distinct unit and upgrade outputs. The
reverse ability-command query returns the authored command that produces a
requested unit or upgrade.

`TechTreeUnitHelp` and `TechTreeUnitHelpDefault` keep player-specific display
settings. `UnitTypeFromString` resolves only IDs present in the merged unit
catalog, so empty or missing campaign bank entries become null before the
help-list script uses them. These settings do not grant production permission
and are not yet connected to a renderer-level tech-tree panel.

The campaign regression loads a real bank cold and on reload, validates known,
empty, and unknown unit type strings, and checks all indexed Command Center
outputs plus the reverse SCV producer command against its authored action.
Retail Galaxy loops need an initialized index followed by the emitted
`for (; condition; index += 1)` form. The declaration-and-postfix form in the
probe skipped the loop body with four catalog outputs and no runtime error.

Latest retail verification against the local data root passed the economy
matrix at **552/552 assertions across 5 tests** and the unlock sequence at
**60/60**. The generated action report records 15 sampled rows. They cover
Build, Train, Research, Morph, and Harvest for one selected producer in each
race. All 15 were accepted and had confirmed effects. Three additional gas
cases built the race-specific refinery and deposited vespene. The report also
includes the two real command sequences above. These results cover the tested
records and states. They do not cover every retail TechTree row.

## Boundaries

The runtime implements a subset of retail economy and production behavior.
Research records and upgrade levels progress through the queue, but arbitrary
`CUpgrade` effects are not applied to unit stats or abilities. Placement checks
use authored `BuiltOn` data and structure flags. Full Protoss power-field and
Zerg creep placement rules are not implemented. Warpgate warp-in and its
placement behavior are not implemented. Add-ons, named/attached units,
multi-actor attachments, and every producer-specific queue variant are outside
the tested matrix. Queue capacity is used when the catalog links a producer to
`CAbilQueue`. No capacity is inferred for missing links. Harvest does not claim
full SC2 worker AI, MULE behavior, multi-worker optimization, or every resource
type and behavior.
