# SC2 Unit Types Audit

Audit of StarCraft II unit type support in the OpenWarcraft3 engine, covering catalog resolution,
spawning, simulation, and gameplay mechanics. Date: 2026-11-10.

Follow-up: [unit transforms, burial and Tank combat](unit-transforms-and-combat.md)
documents the corrected native state bits, instance-preserving morphs, retail
weapon/turret assignments and the supported damage-effect subset. The roster
below describes catalog availability; it is not proof of complete combat parity.
See also [economy, production, and harvesting](economy-production-and-harvest.md)
for the implemented server economy, sampled retail action sequences, test
results, and limits.

## How Unit Types Work

SC2 units are not hardcoded — they are resolved dynamically from XML catalog data at map load time:

1. **Catalog layers** are loaded in order: `Core.SC2Mod` → `Liberty.SC2Mod` → `LibertyMulti.SC2Mod` → campaign mods → map-local overrides.
2. Each `CUnit` entry in `GameData/UnitData.xml` defines parent inheritance, vitals (Life/Energy/Shields), speed, mover type, footprint, abilities, weapons, behaviors, and target flags.
3. `SC2_MapResolveUnit()` walks the catalog parent chain to resolve all inherited properties into a concrete `sc2MapObject_t`.
4. At spawn time, `SC2_UnitInit()` initializes an edict with resolved vitals, speed, height, radius, supplies, ability/weapon/behavior link arrays, and target attribute flags.

The engine does not hardcode a fixed list of unit IDs: `spawn <CatalogID>` and Galaxy `UnitCreate()` resolve IDs against the loaded catalog. A retail CUnit is spawnable only when its inheritance chain and required fields resolve. In the Liberty-profile retail audit, all 281 Unit/Hero candidates resolve with zero configuration, vital, or speed mismatches. `UnitCreate()` created 256: Terran 132/136, Protoss 52/52, and Zerg 72/93. The remaining 25 resolve without a model path (four Terran and 21 Zerg). Rendering also depends on the actor/model chain and a readable model file. The completeness of unit support therefore depends on:
- Whether the user's SC2 data installation contains the catalog XML with the unit definition
- Whether the engine's simulation supports the gameplay mechanics that unit requires

## Focused Smoke-Test Examples (Not a Full Roster)

The unit testing cookbook ([unit-testing-cookbook.md](../../unit-testing-cookbook.md)) documents these sample IDs. The checkmarks describe prior focused spawn/movement/combat smoke coverage, not full behavior or a guarantee for every type in the retail catalog.

### Terran

| Unit               | Catalog ID         | Spawnable | Movement | Combat | Notes |
|--------------------|--------------------|-----------|---------:|-------:|-------|
| SCV                | `SCV`              | ✅        | ✅       | ❌     | Gather/Return is tested; repair effect is not implemented |
| Marine             | `Marine`           | ✅        | ✅       | ✅     | Basic infantry, weapon fires |
| Marauder           | `Marauder`         | ✅        | ✅       | ✅     | |
| Reaper             | `Reaper`           | ✅        | ✅       | ✅     | No cliff jumping |
| Ghost              | `Ghost`            | ✅        | ✅       | ✅     | No Snipe/EMP/Cloak |
| Hellion            | `Hellion`          | ✅        | ✅       | ✅     | No Hellbat transform |
| Siege Tank         | `SiegeTank`        | ✅        | ✅       | ✅     | SiegeMode tested after SiegeTech; turret tracks target independently |
| Siege Tank (sieged)| `SiegeTankSieged`  | ✅        | ❌       | ✅     | Spawns stationary, no un-siege; turret tracks target |
| Thor               | `Thor`             | ✅        | ✅       | ✅     | Turret tracks target independently |
| Viking (air)       | `VikingFighter`    | ✅        | ✅       | ✅     | Flying; no transform to ground |
| Viking (ground)    | `VikingAssault`    | ✅        | ✅       | ✅     | No transform to air |
| Medivac            | `Medivac`          | ✅        | ✅       | ❌     | No heal/load/unload |
| Banshee            | `Banshee`          | ✅        | ✅       | ✅     | No cloak |
| Battlecruiser      | `Battlecruiser`    | ✅        | ✅       | ✅     | No Yamato Cannon/Tactical Jump; turret tracks target |
| Raven              | `Raven`            | ✅        | ✅       | ❌     | No abilities (turret/seeker/scan) |

### Protoss

| Unit               | Catalog ID         | Spawnable | Movement | Combat | Notes |
|--------------------|--------------------|-----------|---------:|-------:|-------|
| Probe              | `Probe`            | ✅        | ✅       | ❌     | Gather/Return is tested; warp-in is not implemented |
| Zealot             | `Zealot`           | ✅        | ✅       | ✅     | No Charge |
| Stalker            | `Stalker`          | ✅        | ✅       | ✅     | No Blink |
| Sentry             | `Sentry`           | ✅        | ✅       | ✅     | No Guardian Shield/Force Field/Hallucination |
| High Templar       | `HighTemplar`      | ✅        | ✅       | ❌     | No Feedback/Psionic Storm/Archon merge |
| Dark Templar       | `DarkTemplar`      | ✅        | ✅       | ✅     | No permanent cloak/Archon merge |
| Archon             | `Archon`           | ✅        | ✅       | ✅     | Spawns directly; no merge process |
| Immortal           | `Immortal`         | ✅        | ✅       | ✅     | No Barrier |
| Colossus           | `Colossus`         | ✅        | ✅       | ✅     | No cliff walking |
| Observer           | `Observer`         | ✅        | ✅       | ❌     | No detection aura |
| Warp Prism         | `WarpPrism`        | ✅        | ✅       | ❌     | PhasingMode is tested; transport load/unload is not implemented |
| Phoenix            | `Phoenix`          | ✅        | ✅       | ✅     | No Graviton Beam |
| Void Ray           | `VoidRay`          | ✅        | ✅       | ✅     | No Prismatic Alignment |
| Carrier            | `Carrier`          | ✅        | ✅       | ❌     | No Interceptor spawning |
| Mothership         | `Mothership`       | ✅        | ✅       | ❌     | No cloaking field/recall/time warp |

### Zerg

| Unit               | Catalog ID         | Spawnable | Movement | Combat | Notes |
|--------------------|--------------------|-----------|---------:|-------:|-------|
| Drone              | `Drone`            | ✅        | ✅       | ❌     | Gather/Return and sampled Zerg building construction are tested |
| Larva              | `Larva`            | ✅        | ❌       | ❌     | Zergling training is tested; autonomous larva spawning is not |
| Overlord           | `Overlord`         | ✅        | ✅       | ❌     | No supply aura/transport/morph |
| Zergling           | `Zergling`         | ✅        | ✅       | ✅     | MorphZerglingToBaneling is tested |
| Baneling           | `Baneling`         | ✅        | ✅       | ✅     | No self-destruct/burrow |
| Roach              | `Roach`            | ✅        | ✅       | ✅     | No burrow/tunneling claws |
| Hydralisk          | `Hydralisk`        | ✅        | ✅       | ✅     | |
| Mutalisk           | `Mutalisk`         | ✅        | ✅       | ✅     | No bounce attack |
| Corruptor          | `Corruptor`        | ✅        | ✅       | ✅     | No Corruption/morph to Brood Lord |
| Infestor           | `Infestor`         | ✅        | ✅       | ❌     | No Neural Parasite/Fungal/Infested Terran |
| Ultralisk          | `Ultralisk`        | ✅        | ✅       | ✅     | No cleave mechanics |
| Brood Lord         | `BroodLord`        | ✅        | ✅       | ✅     | No broodling spawning |
| Overseer           | `Overseer`         | ✅        | ✅       | ❌     | No detection/changeling |
| Queen              | `Queen`            | ✅        | ✅       | ✅     | No inject/creep tumor/transfuse |

## Units NOT in the Cookbook (But Likely in Full Catalog Data)

These units exist in retail SC2 `Liberty.SC2Mod` but are not listed in the testing cookbook. They should resolve via `spawn` if the user has full SC2 data installed:

### Terran (Missing from Cookbook)

| Unit               | Expected Catalog ID   | Special Mechanic Required |
|--------------------|-----------------------|---------------------------|
| MULE               | `MULE`                | Timed life, mineral gathering |
| Hellbat            | `HellionTank`         | Transform from/to Hellion |
| Widow Mine         | `WidowMine`           | Burrow, sentinel targeting |
| Cyclone            | `Cyclone`             | Lock-on targeting |
| Liberator          | `Liberator`           | Mode transform (air/ground) |
| Liberator (AG)     | `LiberatorAG`         | Defender mode zone |

### Protoss (Missing from Cookbook)

| Unit               | Expected Catalog ID   | Special Mechanic Required |
|--------------------|-----------------------|---------------------------|
| Adept              | `Adept`               | Shade teleport |
| Disruptor          | `Disruptor`           | Purification Nova |
| Tempest            | `Tempest`             | Extended range |
| Oracle             | `Oracle`              | Revelation/Stasis Ward |

### Zerg (Missing from Cookbook)

| Unit               | Expected Catalog ID   | Special Mechanic Required |
|--------------------|-----------------------|---------------------------|
| Ravager            | `Ravager`             | Corrosive Bile (skillshot) |
| Lurker             | `Lurker`              | Burrow requirement |
| Swarm Host         | `SwarmHostMP`         | Timed spawns |
| Viper              | `Viper`               | Abduct/Blinding Cloud/Parasitic Bomb |
| Nydus Worm         | `NydusWorm`           | Tunnel transport |

### Liberty Story Variants

`LibertyStory.SC2Campaign` adds campaign unit variants such as Firebat, Goliath, Diamondback, and Spectre. Their availability depends on loading the matching campaign profile catalog layers; this is not a complete variant list.

## Simulation Gaps

The engine's SC2 simulation provides a baseline of:

### What Works
- **Spawning**: Any catalog-defined unit resolves through `SC2_MapResolveUnit` with full parent inheritance
- **Movement**: Ground (`Mover=Ground`) and air (`Mover=Fly`) movement with shared WC3 pathfinding router
- **Vitals**: Life, energy, and shields with regeneration rates from catalog data
- **Basic combat**: weapon damage resolves hull armor and applies shields before hull; separate `ShieldArmor` is read from the resolved unit catalog, with shield overflow and combat events covered by the focused engine fixture. This is not full SC2 effect parity.
- **Attack orders**: Move, stop, hold position, patrol, attack-move, target attack
- **Turret rotation**: Units with a `CUnit.WeaponArray Turret` assignment can rotate the M3 `Ref_TurretZ` joint independently when attacking; body faces movement direction. Turret angle transported via `entityState_t.hover_value` using 1–65535 packed encoding; decoded in M3 renderer to rotate the named bone.
- **Selection/control**: Click selection, control groups, Smart orders
- **HUD**: Command card buttons resolved from `CUnit.CardLayouts` + `CButton` catalog
- **Galaxy scripting**: Unit creation/removal/property changes through Galaxy VM natives
- **Target flags**: Air/Ground/Light/Armored/Biological/Robotic/Mechanical/Psionic/Massive/Structure/etc.
- **Behaviors**: Script-managed behavior stacks with timed durations
- **Cooldowns/charges**: Per-unit cooldown and charge tracking

### Major Gaps — Not Implemented

| Feature | Affected Units | Impact |
|---------|----------------|--------|
| **Unit morphing/transformation** | Viking ↔ Assault, Hellion ↔ Hellbat, Liberator modes, Lurker burrow, other forms | SiegeTank SiegeMode, WarpPrism PhasingMode, and Zergling→Baneling were tested through authored command actions. Other forms remain unsupported; `UnitTransformUnit` also preserves instances for direct transforms. |
| **Burrow** | Roach, Infestor, Baneling, Zergling, Widow Mine, Lurker | The test/cheat burial transition exists; racial ability execution, detection and underground movement remain missing |
| **Cloak/stealth** | Ghost, Dark Templar, Banshee, Observer, Mothership | No visibility/detection system |
| **Transport/cargo** | Medivac, Warp Prism, Overlord, Nydus Worm | No load/unload/cargo mechanics |
| **Special abilities (CAbil)** | Most units and ability families | The dispatcher handles Move/Stop/Hold/Patrol/Attack and sampled Build/Train/Research/Morph/Harvest commands. Other CAbil families still need their own behavior handlers. |
| **Effect system (CEffect)** | Full damage, healing, spawning, and persistent-effect chains | A bounded weapon damage subset is supported; complete catalog-driven CEffect chain evaluation is not implemented |
| **Splash/bounce damage** | Siege Tank sieged, Colossus, Mutalisk, Baneling | Nested damage sets, radial areas, authored source death, and selected bounce/persistent paths are exercised by retail mechanism tests. Full effect and unit behavior parity remains incomplete. |
| **Resource gathering** | SCV, Probe, Drone, MULE, all resource behaviors | SCV/Probe/Drone Gather, Return, depletion, and deposit are tested. Full worker AI, MULE behavior, and every resource behavior are not implemented. |
| **Building construction** | All structures | Sampled Terran/Protoss/Zerg builds and gas BuiltOn placement are tested. Full footprint collision, Protoss power-field, Zerg creep, and every structure action are not implemented. |
| **Production/training** | All producers and output records | Sampled Marine, Zealot, Zergling, and other listed outputs use real queues. Queue capacity is catalog-driven when linked. Warpgate warp-in, every producer variant, named/attached units, and every retail output record are not covered. |
| **Upgrades/research** | All upgrade effects and tech trees | Research queue progression and upgrade-level counts are tested for selected records. Arbitrary `CUpgrade` effects on unit stats and abilities are not applied. |
| **Warp-in** | Gateway → Warpgate units | No warp-in mechanic |
| **Autocast** | Queen (Transfuse), Medivac (Heal), etc. | No autocast framework |
| **Timed life** | MULE, Broodlings, Interceptors, summons | No timed-life expiry |
| **Death model swap** | All units | No death model/ragdoll; death plays "Death" animation |
| **Projectile effects** | Ranged units | Authored launch, travel, impact and finish timing are exercised through the scheduler. Projectile visuals and physical collision are not simulated. |
| **Shield armor upgrades** | Units affected by upgrade levels | Per-unit `ShieldArmor` is resolved and applied; upgrade-driven armor changes are not modeled |
| **Weapon target type filter** | Siege Tank (ground-only), Voidray (air+ground separate), Colossus (ground-only) | Authored unit, air/ground, and weapon filters drive normal target selection. Terrain cliff predicates remain under validation. |
| **Height advantage** | Ground vs. high ground | Terrain height miss chance and line of sight are not modeled. |
| **Creep** | Zerg units on creep | No creep placement/movement-bonus system |
| **Multiple weapon dispatch** | Thor (anti-air vs. anti-ground), Corruptor, Carrier | Enabled weapon slots are checked against selected target filters. The retail slot sweep verifies every authored slot through `SC2_RunFrame` |

## Building Commands and Tech-Tree Coverage

The retail catalog audit extracts producer actions and requirement expressions, while the headless runtime sweep resolves every structure and sends its visible card commands through the server command gate. For retail 5.0.17.98310, the Liberty five-layer profile has 135 structure IDs: 83 Terran, 25 Protoss and 27 Zerg. Static outputs include `producer-actions.csv` (action, producer, ability, button, output and `RequirementsUse`/`RequirementsShow`), `buildings.csv`, `profiles.json` and the HTML summary under `build/reports/sc2-retail-98310/`.

The runtime report is `building-runtime.csv`. Per-building statuses distinguish a resolved CUnit and card presentation from a missing card, a card without an executable command, and a rejected or accepted command. An accepted order records dispatch only; it does not claim that a structure was built, a unit trained, an upgrade researched or a morph completed. The static requirement expression remains available beside this result so a rejected command is not confused with an unmet prerequisite.

The 98310 inventory resolved and presented all 135 structures. Its catalog report records 595 card slots, 563 commands, 550 registered ability links, 18 structures without cards, and one structure with cards but no `AbilCmd`. These catalog-presentation counts are separate from the selected production/action effects listed below. A visible card alone does not prove that its command is enabled or produces an effect.

Focused timing tests record Zealot hits at 0 ms and 280 ms, reducing vitality from 45 to 37 and then 29. They also verify 20 damage from a Photon Cannon impact. Remaining combat work is tracked in [issue 739](https://github.com/corepunch/open-realm/issues/739). The all-slot production sweep below records each weapon slot and failure category.

The retail unlock probe records three real command sequences in `build/reports/sc2-retail-98310/production/unlock-sequences.csv`: SCV `TerranBuild,Build4` (Barracks) with a Supply Depot prerequisite, Gateway `GatewayTrain,Train2` (Stalker) with a Cybernetics Core, and Larva `LarvaTrain,Train2` (Zergling) with a Spawning Pool. Each sequence checks the absent prerequisite, a prerequisite scenario-spawned for the other player, and a prerequisite for the producer's player. The first two states are rejected. The own-player prerequisite enables and dispatches the action. These unlock rows use scenario-spawned complete buildings as test inputs. A separate production test builds and completes a Supply Depot and Barracks before training a Marine.

The registered TechTree natives were called from a Galaxy VM with retail ability and upgrade IDs. `TechTreeAbilityAllow` changes per-player command permission, and `TechTreeAbilityIsAllowed` reports that state. `TechTreeUpgradeAddLevel` and `TechTreeUpgradeCount` track selected upgrade levels. Retail Research actions also progress through the production queue. These level changes do not apply arbitrary `CUpgrade` effects to unit properties or abilities. The full runtime inventory, unlock rows, and native probe are under `build/reports/sc2-retail-98310/tech-tree-runtime/`.

The dispatcher recognizes Move, Stop, HoldPos, Patrol, attack Execute, and sampled Build, Train, Research, Morph, Gather, and Return commands. The HUD and dispatcher use the same producer-aware command gate. The retail action matrix passed 552/552 assertions across five tests. It records 15 sampled race/family rows with accepted commands and confirmed effects, plus gas construction and harvesting for all three races, a SupplyDepot→Barracks→Marine chain, and a SiegeTech→SiegeMode chain. This is selected coverage, not every retail producer/action row. Player resource and supply accounting, worker cargo, and queue progress are implemented for the tested subset. Build placement does not yet model Protoss power fields or Zerg creep. Warpgate warp-in, named/attached units, broad CUpgrade gameplay effects, full worker AI, and untested CAbil families remain outside this subset. `UnitTransformUnit` also supports direct instance-preserving transforms.

Default coverage runs the synthetic catalog/card parser check and verifies that the existing Stop card reaches the real server order handler. The retail sweep is opt-in and needs a local SC2 data root:

```sh
make test-sc2-retail-tech-tree-audit SC2_TECH_TREE_DATA=/path/to/StarCraft2
```

It loads `Maps/TerranTest.SC2Components`, uses retail catalogs, and writes reports under `build/reports/sc2/` by default. Choose a new `SC2_TECH_TREE_REPORT_DIR` for each analyzer run. Python parser fixtures are included in `make test-sc2` through `test-sc2-tech-tree-parser`.

## Architecture Notes

### Why Most Units "Just Work" for Spawning

The catalog-driven design means the engine does not need per-unit-type code to spawn and render a unit. As long as:
1. The `CUnit` entry exists in the loaded catalog XML
2. The `CActorUnit` → `CModel` chain resolves to a valid `.m3` file
3. The `.m3` file is present in the SC2 data installation

These data provide model and command-card inputs, but they do not guarantee rendering or behavior. The retail audit has 9 resolved unit IDs with missing M3 files. `make test-sc2-retail-weapons SC2_ROSTER_DATA=/path/to/StarCraft2` unions and deduplicates the Liberty 5-layer 281 unit/hero and 135 structure inventories into 416 candidate types, then checks each configured inherited weapon slot through the production attack order and frame scheduler. The `combat/weapons.tsv` report records isolated slot, turret, effect root, actual target and air/ground domain, dispatch and observed damage. The `combat/summary.tsv` report records source and race counts.

For retail 5.0.17.98310, the latest Liberty sweep covers 170 configured slots across Terran 92, Protoss 29, and Zerg 49. It records damage for 141 slots. The other 29 rows include 10 authored-disabled slots, 7 dispatch rejections, 4 no-compatible-target results, 4 missing weapon definitions, 3 accepted attacks without damage, and 1 incomplete effect graph. `gate-activation.tsv` records 10 positive activations, with six upgrade or buff activations, three Civilian native activations, and one Baneling On/Off command. Six activated damage rows also appear in the main weapon report. The original 54 outstanding keys remain in `games/starcraft-2/game/tests/fixtures/sc2-retail-98310-weapon-baseline.tsv`. The #739 raw fixture keeps one row for every Liberty slot with pre-change and current statuses, retaining all 137 original damage keys and recording four new damage keys. It also pins the seven changed statuses and checks every current slot status against the fresh report. Rejections and other non-damage outcomes remain failures in the strict damage audit.

Issue [739](https://github.com/corepunch/open-realm/issues/739) has a separate opt-in acceptance target. It runs the Liberty raw sweep, magazine probes, retail effect probes, and Swarm and Void profile sweeps. It checks typed per-case evidence against the independent slot fixture and CASC provenance. The supplemental manifests use the runtime profile roots. Swarm uses five roots and covers 82 slots. Void uses eight roots and covers 102 slots. The real ZChar01 cliff tests observe 20 damage each on the primary, secondary, and between-sample midpoint for Swarm and Void LurkerMP. Allied and low-cliff controls take no damage. The Void Colossus case observes 30 damage on the primary and lateral secondary and zero on the allied control. Magazine probes observe Carrier and BroodLord ammunition launch through the normal owner order, delayed child damage, refill, independent producer counts, and stale-child isolation after owner slot reuse. Two data gaps remain distinct. The Liberty Colossus graph has an unresolved `ThermalLancesCliffLevel` validator. The `InfestedTerran` CUnit links a weapon ID with no CWeapon definition in the complete retail scan. Neither gap counts as an observed hit.

```sh
make test-sc2-retail-combat-739 \
  SC2_ROSTER_DATA=/path/to/StarCraft2 \
  SC2_COMBAT_739_PROFILE_DATA=/path/to/all-profile-StarCraft2 \
  SC2_COMBAT_739_CLIF=/path/to/zchar01.t3SyncCliffLevel \
  SC2_COMBAT_739_PROVENANCE=/path/to/infested-terran-provenance.json \
  SC2_COMBAT_739_PROVENANCE_XML=/path/to/all-retail-GameData-XML \
  SC2_COMBAT_739_PROVENANCE_SCRIPTS=/path/to/all-retail-Galaxy-scripts \
  SC2_COMBAT_739_PROVENANCE_PROFILE_ROOT=/path/to/all-profile-StarCraft2
```

The provenance JSON is metadata only. Regeneration requires the complete retail GameData XML export, Galaxy script export, and all-profile archive tree from the supplied 5.0.17.98310 CASC data. The profile tree defaults to `SC2_COMBAT_739_PROFILE_DATA`. Set `SC2_COMBAT_739_PROVENANCE_PROFILE_ROOT` when it is stored elsewhere. The generator and checker reject partial scans, malformed XML, and any detected weapon mutation. The XML census counts the pinned baseline by `*/gamedata/*.xml` paths and records the six supplemental `base.sc2data/gamedata.xml` manifests separately (3,786 total), plus 49 WeaponData files, 17 profile roots, and 1,049 Galaxy scripts. If `stableid.json` is beside the XML export directory, regeneration also records and verifies the distinct unit IDs; pass `--stableid /path/to/stableid.json` to the provenance generator when it is elsewhere. The command above regenerates the JSON from all supplied XML and Galaxy files. In Liberty, `InfestedTerrans` creates `InfestedTerransEgg`; its missile impacts through `InfestedTerransImpact`, which issues `MorphToInfestedTerran`; `InfoArray Unit=InfestorTerran` is the produced unit. Its real weapon is `InfestedGuassRifle`; Liberty authors `CEffectDamage` amount 5, while LibertyMulti explicitly overrides it to 8. The live Galaxy `UnitWeaponDamage` query with `c_unitAttributeNone` (-1) returns 8 for the retail InfestorTerran. The Galaxy callback also returns range 5 and period 0.8608, verified through a live VM unit handle. `c_unitAttributeShielded` (-2) remains unsupported because the runtime has no distinct shielded-unit model. The separate `InfestedTerran` CUnit weapon slot links to `InfestedTerran`, which has no weapon definition; the ability's `ProducedUnitArray InfestedTerran` does not resolve that link. `ColossusCliffLevel` exists and points its `OtherLocation` at `ColossusLine`; the missing `ThermalLancesCliffLevel` reference is a separate validator gap. The real terrain probe reads the `CLIF` layer from Swarm campaign map `ZChar01`. Its world-grid samples are low `(33,9)` and high `(33,8)`. Extract that file from the staged CASC root with the documented `sc2_casc_tool cat` command and virtual path `campaigns\swarm.sc2campaign\base.sc2maps\maps\campaign\swarm\zchar01.sc2map\t3syncclifflevel`, then pass the output path through `SC2_COMBAT_739_CLIF`. Reports go to `build/reports/sc2-retail-98310/combat-739/` unless `SC2_COMBAT_739_DIR` is changed. The all-slot acceptance census shares inventory, target, gate, and source-death assertions with the strict raw sweep. It leaves 29 outstanding damage rows visible for the typed evidence check. The checker requires all 141 retained damage keys and positive measured utility, magazine, terrain, and profile evidence.

Delayed graphs advance on scheduler ticks up to a 30 second bound. Each configured slot uses the production attack order and frame scheduler with sibling slots isolated. The default profile is Liberty five-layer. Campaign data can add validators unavailable to the multiplayer interpreter, including validators on `CrucioShockCannon`; these results remain explicit. Swarm and Void definitions are loaded as separate profiles and are not merged into the Liberty denominator. The strict weapon target remains red while any damage slot is unobserved. The all-in-one #739 acceptance target is also opt-in and keeps its additional evidence separate from that raw result.

### What Would Need Per-Unit Code

Mechanics that go beyond the catalog's static data require simulation code:

- **Transform**: `UnitTransformUnit` and the runtime transform path preserve the unit instance for supported changes. SiegeTank SiegeMode, WarpPrism PhasingMode, and Zergling-to-Baneling command actions are covered. Other racial transform actions and complete per-transform catalog behavior remain missing.
- **Burrow**: Need a hidden/underground state with distinct movement rules and detection interaction
- **Cargo**: Need a container with capacity, embarking/disembarking, and passenger entity management
- **CAbil execution**: Selected CAbilTrain, CAbilBuild, CAbilMorph, CAbilResearch, and CAbilHarvest paths are implemented. CAbilEffectTarget and other families need their own execution logic.
- **CEffect chains.** The engine runs bounded reachable Set, Damage, repeated Persistent period links, and LaunchMissile impact links. Channel cancellation follows source stop, move, retarget, or death. ExpireDelay, projectile presentation, homing, collision, other effect kinds, and full catalog-driven healing and spawning remain missing. Persistent catch-up is bounded to 64 overdue ticks per frame. Missiles require an impact link and positive authored or ammo-mover speed.

## Recommendations

### Short Term (Extends Current System)
1. **Close the retail model gaps** — investigate the 25 resolved types with no model path and the three unavailable model files listed below
2. **Expand command-card transform coverage** to Viking, Hellion/Hellbat, Liberator and Lurker using the existing instance-preserving transform path
3. **Complete racial burrow behavior** — detection, underground movement and ability execution beyond the current test/cheat transition

### Medium Term (Core Simulation Features)
4. **Complete remaining splash/bounce behavior** for Colossus, Baneling and Mutalisk, and route it through catalog effect data
5. **Add cloak/detection** using the existing `SC2_UNIT_HIDDEN` state flag with a detection-radius scan
6. **Implement transport/cargo** for Medivac — the simplest SC2 transport case (pickup radius, capacity, unload)

### Long Term (Full Gameplay)
7. **CAbil executor framework** dispatching ability commands to typed handlers
8. **CEffect chain evaluator** reading the effect tree from catalog data
9. **Expand building placement** with Protoss power-field, Zerg creep, and full footprint rules
10. **Expand resource gathering worker AI** beyond the tested Gather/Return subset

## Focused Test Map Coverage

| Map | Race | Units Placed |
|-----|------|-------------|
| `Maps/TerranTest.SC2Components` | Terran | CC, SCV×2, Marine×2, Marauder, Reaper, Ghost, Hellion, SiegeTank, SiegeTankSieged, Thor, VikingFighter, VikingAssault, Medivac, Banshee, Battlecruiser, Raven, VespeneGeyser |
| `Maps/ProtossTest.SC2Components` | Protoss | Nexus, Probe×2, Zealot×2, Stalker, Sentry, HighTemplar, DarkTemplar, Archon, Immortal, Colossus, Observer, WarpPrism, Phoenix, VoidRay, Carrier, Mothership, VespeneGeyser |
| `Maps/ZergTest.SC2Components` | Zerg | Hatchery, Drone×2, Zergling×2, Roach, Baneling, Hydralisk, Mutalisk, Corruptor, Infestor, Ultralisk, BroodLord, Queen, Overlord, Overseer, Larva, VespeneGeyser |

These are curated smoke maps, not complete racial rosters: they place 16 Terran, 16 Protoss, and 15 Zerg unit IDs plus one neutral VespeneGeyser each. In retail 5.0.17.98310, the engine Liberty profile has 136 distinct `ObjectType:Unit`/`ObjectType:Hero` catalog IDs for Terran, 52 for Protoss, and 93 for Zerg (281 total). The map-roster runtime matrix passes spawning and `UnitCreate` for its placed IDs; all 48 distinct resolved map-roster M3 paths match retail CASC sizes and pass the project model-header/reference-table probe (106/106 model assertions).

The reproducible broad check is `make test-sc2-retail-unit-audit SC2_ROSTER_DATA=/path/to/retail-data`, where the data root contains the exported retail catalog layers and a loose `Assets/` model overlay. The latest actor-corrected run resolves all 281 catalog candidates and creates 256 (Terran 132/136, Protoss 52/52, Zerg 72/93), with zero configuration, vital, or speed mismatches. Twenty-five resolve without a model path:

- Terran: `ColonistShipFlying`, `HerculesLanderFlying`, `SpiderMineBurrowed`, `ThorAP`.
- Zerg: `BanelingBurrowed`, `BroodlingDefault`, `BuildBurrowedCreepTumorDummyUnit`, `DroneBurrowed`, `HunterKillerBurrowed`, `HydraliskBurrowed`, `InfestedAbominationBurrowed`, `InfestedCivilianBurrowed`, `InfestedTerranCampaignBurrowed`, `InfestedTerransEggPlacement`, `InfestorBurrowed`, `InfestorTerranBurrowed`, `KerriganCharBurrowed`, `LurkerBurrowed`, `LurkerMPBurrowed`, `OmegaliskBurrowed`, `QueenBurrowed`, `RavagerBurrowed`, `RoachBurrowed`, `UltraliskBurrowed`, `ZerglingBurrowed`.

Of the 203 distinct resolved model paths, 200 files are available and three are missing: `Assets/Units/Protoss/Preserver/Preserver.m3` (`PreserverBase`), `Assets/Units/Protoss/Purifier/Purifier.m3` (`Purifier`), and `Assets/Units/Test/InvisibleUnit/InvisibleUnit.m3` (six Terran IDs: `AutoTestAttacker`, `AutoTestAttackTargetGround`, `SS_BattlecruiserMissileLauncher`, `SS_TerraTronBeamTarget`, `SS_TerraTronMissileLauncher`, `SS_TerraTronMissileSpinnerLauncher`; and Zerg `SS_LeviathanTentacleTarget`). Thus nine IDs have a resolved but unavailable model file. Of the 200 readable files, 193 have animations, seven are valid MD34 files with no SEQS block, and none failed production parsing. The 48 distinct map-roster model paths independently match retail CASC sizes and pass the project model-header/reference-table probe (106/106 model assertions).

The broader catalog counts are profile-specific and must not be mixed. Each cell below is `race-tagged CUnit entries / distinct ObjectType:Unit plus ObjectType:Hero IDs` after applying exactly the named root set. The `Swarm` and `Void` story profiles share Core, Liberty, and LibertyMulti, then add their listed expansion roots. The campaign-package rows are separate overlays of Core, Liberty, and LibertyMulti plus that single campaign package.

| Catalog profile | Terran | Protoss | Zerg |
|---|---:|---:|---:|
| Liberty engine (Core, Liberty, LibertyMulti, LibertyStory, Liberty) | 647 / 136 | 111 / 52 | 180 / 93 |
| Swarm story (Core, Liberty, LibertyMulti, Swarm, SwarmMulti, SwarmStory) | 190 / 33 | 51 / 22 | 182 / 53 |
| Void story (Core, Liberty, LibertyMulti, Void, VoidMulti, BalanceMulti, VoidStory) | 237 / 37 | 65 / 31 | 120 / 57 |
| Nova story assets (Core, Liberty, LibertyMulti, NovaStoryAssets) | 260 / 93 | 45 / 21 | 97 / 47 |
| Void prologue (Core, Liberty, LibertyMulti, VoidPrologue) | 81 / 28 | 52 / 25 | 98 / 47 |
| Swarm story utility (Core, Liberty, LibertyMulti, SwarmStoryUtil) | 78 / 28 | 40 / 19 | 98 / 49 |
| Swarm campaign package (Core, Liberty, LibertyMulti, Campaigns/Swarm) | 309 / 93 | 69 / 32 | 360 / 179 |
| Void campaign package (Core, Liberty, LibertyMulti, Campaigns/Void) | 137 / 43 | 326 / 120 | 162 / 74 |

These profiles cover the default Liberty set and the retail Swarm, Void, NovaStoryAssets, VoidPrologue, SwarmStoryUtil, and Swarm/Void campaign packages. Other standalone retail mod roots (including challenge, balance-variant, StarCoop, and WarCoop packages) remain separate inputs and are not merged into these counts. These catalog inventories do not assert that every listed unit can move, attack, render, or execute abilities. Run `tools/sc2_unit_catalog_audit.py -data /path/to/retail-data` to reproduce the engine and additional-profile counts; the retail CASC staging/export procedure is documented in [map storage and loading](map-storage-and-loading.md#retail-casc-storage-read-only-audit).

## Optional Retail Data Integration Check

For a catalog inventory that does not launch a game, run:

```sh
tools/sc2_unit_catalog_audit.py -data /path/to/StarCraft2 \
  --map games/starcraft-2/share/Maps/TerranTest.SC2Components \
  --map games/starcraft-2/share/Maps/ProtossTest.SC2Components \
  --map games/starcraft-2/share/Maps/ZergTest.SC2Components
```

The JSON report lists available `Base.SC2Data` layers in overlay order, resolves
parent fields, and separates all race-tagged `CUnit` rows from those with
`EditorCategories` entries `ObjectType:Unit` and `ObjectType:Hero`. The combined
count is a distinct row count. It also parses map `Objects` XML and reports
placed types absent from the loaded catalog. Missing archives, malformed XML,
and missing map object files are errors; they are not treated as empty results.
The tool does not check actor/model file availability or runtime behavior.

Run the headless three-map check against a local StarCraft II data root:

```sh
make test-sc2-roster SC2_ROSTER_DATA=/path/to/StarCraft2
```

The target starts a bounded headless server separately for each map and runs
`sc2_roster.*`. Its placement manifest is `game/tests/t_roster_coverage.h`; the
test checks every placed ID, type, and owner, including the neutral geyser.
It also calls Galaxy `UnitCreate` once per distinct type (17 Terran, 17
Protoss, and 16 Zerg), checks returned group and last-created unit handles,
owner changes, positions, facing, initialized vitals, model path registration,
movement properties, and catalog ability/behavior/weapon links.

The check verifies server catalog resolution and registration of model paths.
It does not prove that the client can load or render each model, or that a unit
can move, attack, or execute an ability in a running match. Record model file
presence separately; do not substitute a different model when one is absent.
`make test-sc2-roster-models SC2_ROSTER_DATA=/path/to/StarCraft2` separately
checks that every resolved roster model is readable through the game VFS and
has a valid MD34 M3 header and reference table.
