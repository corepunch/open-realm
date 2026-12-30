# Galaxy Scripting

## Contract

The SC2 game module owns Galaxy lifecycle through `games/starcraft-2/game/galaxy/galaxy_host.c`:

1. `SC2_LoadMap` passes its authoritative map directory to `galaxy_set_script_dir`; `galaxy_open` loads its `MapScript.galaxy` through VFS.
2. Galaxy `include` directives load NativeLib, LibertyLib, and CampaignLib once per VM.
3. `galaxy_start` calls authored `InitMap` when present. Its compatibility fallback initializes NativeLib variables, then calls `InitGlobals` and `InitTriggers` for scripts without authored `InitMap`. Full `InitLibs` remains unsupported and emits a startup warning.
4. `SC2_ClientBegin` calls `galaxy_fire_mapinit` after the local client enters the map.
5. `SC2_RunFrame` calls `galaxy_tick` to resume yielded trigger coroutines.
6. `SC2_Shutdown` calls `galaxy_close`.

Trigger functions use the Galaxy signature `bool function(bool testConds, bool runActions)`. The host compiles a no-argument wrapper before starting a coroutine. Dynamically compiled wrappers belong to the root VM. `TriggerExecute(..., waitDone=true)` pushes that wrapper onto the active coroutine; a child `Wait` therefore preserves the child frame and resumes the parent only after the child returns. Calling the wrapper through the synchronous expression evaluator loses the yielded child frame and advances the parent to the next trigger prematurely.

Trigger wrappers are cached per trigger handle, so same-named callbacks attached to different triggers retain independent evaluation counts. `TriggerEvaluate` runs conditions without actions; `TriggerGetFunction`, `TriggerFind`, and `TriggerGetEvalCount` query the matching trigger record. Active counts include live asynchronous executions, including executions suspended at a wait. `TriggerStop` stops executions for its trigger. `TriggerWaitForTrigger` can wait for an active execution to finish. Queue ownership is scoped to the calling coroutine: nested `TriggerQueueEnter` calls are allowed, competing callers wait in FIFO order, pause blocks acquisition, and clear can discard waiters while retaining, detaching, or stopping only the active owner. Coroutine tags and cleanup keep these controls tied to the host trigger execution as it yields and resumes.

## Event Callbacks

`TriggerAddEventGeneric` registers a synchronous named callback. Before `TriggerSendEvent(name)`, store payload values in the local DataTable under keys returned by `TriggerEventParamName(name, parameter)`; the receiver reads those same keys from its local table and `EventGenericName()` returns the dispatched name. The callback sees an isolated snapshot for its duration, so nested sends restore the outer event payload and edits made by a receiver do not overwrite the sender's local table.

Galaxy event callbacks follow the Warcraft III split. `gevent_s` is the registration; `gameEvent_t` fields copied into `jass_context` are what `GetTriggerUnit`, `GetEventDamage`, and `GetTriggeringRegion` read. Galaxy keeps the same two records in `galaxy_trigger.h`:

| WC3 | Galaxy | Read by |
|---|---|---|
| `gevent_s` subject, trigger, region, range, limit | `sc2evreg_t` | `TriggerAddEvent*` |
| `gameEvent_t.edict` / context unit | `sc2evresp_t.unit` | `EventUnit` |
| context source | `source`, `target`, `cargo` | `EventUnitDamageSourceUnit`, `EventUnitTarget`, `EventUnitCargo` |
| `eventValue` | `amount` when `dmg` is set, else `ival` | `EventUnitDamageAmount`, `EventPlayerProperty`, stage and id readers |
| context point | `x,y,z` with `has_point` | `EventUnitTargetPoint`, `EventUnitDamageSourcePoint` |
| context region / timer | `region`, `timer` | `EventUnitRegion`, `EventTimer` |
| context player | `player` | `EventPlayer` |

A null `unitref` matches every unit. Retail declares `c_playerAny` as 16 when `c_maxPlayers` is 16; event filters normalize that sentinel to internal wildcard `-1`. Nested publishes push the response and restore the outer `Event*` values and `TriggerGetCurrent` when the inner callback returns. Disabled triggers do not run. `TriggerGetExecCount` counts fires. Trigger handles use stable IDs in a bounded 1,024-entry table; the resolved TStory01 graph registers 897 triggers (925 call sites), and `TriggerCreate` reports table exhaustion explicitly.

`UnitRefFromVariable` retains a reference to a declared global unit variable, or to an indexed global unit-array element. It resolves the variable's current value when converted by `UnitRefToUnit` and when an event filter is matched, so later assignment changes the referenced unit without recreating the reference. Galaxy global and local array bounds accept full constant expressions such as `unit[c_unitCount + 1]`; the runtime uses sparse arrays and does not allocate from the bound. A null variable reference matches any unit by default. `UnitEventSetNullVariableInvalid(true)` makes null-valued variable references match no unit; an explicit null `unitref` from `UnitRefFromUnit(null)` remains the any-unit wildcard.

Galaxy record declarations are typed runtime records. Member selectors and indexed record fields resolve through the same instance and sparse-array cells for reads, writes, and unit references; out-of-range indices and undeclared members are errors. Record-bearing JASS VM snapshots are rejected until the snapshot format can preserve their typed fields.

Registration and production are separate contracts. Typed dispatch is implemented for the event registrations used by retail startup, including unit owner, behavior, damage/heal, attack, camera, mouse, player-effect, target-mode, command-error, alert, battle-report selection, conversation-state, cutscene, movie, and planet-panel events. Host producers can publish these through `galaxy_emit_event`; only concrete producers listed below are connected. In this scope, `UnitSetOwner` publishes owner changes and `ConversationDataStateSetValue` publishes changed state IDs. Camera/input, combat detail, movie, cutscene, planet-panel, and battle-report events still need their owning engine/UI producers. A registered callback does not imply that such an event will fire.

`galaxy_tick` is the scheduler. Each call advances the game and real clocks by one server frame (`FRAMETIME`, 100 ms). `AITimePause` freezes only the AI clock. Elapsed, periodic, and timer callbacks fire from that tick. Game speed does not scale the clocks yet; both game and real time step with the server frame.

Timer natives read their retained timer state: elapsed and remaining values advance from the same server ticks that dispatch timer callbacks. Paused timers hold elapsed time; AI timers also hold while AI time is paused. Periodic timers report elapsed time within the current interval. One-shot expiration clamps elapsed to its duration. Infinite timers keep accumulating elapsed time and report duration/remaining as `-1`. `TimerRestart` requires a prior `TimerStart`, resets elapsed, clears pause, and resumes the original timer configuration. `galaxy_reset` clears timer handles and registrations together. `MinI`, `MaxI`, `ModI`, `StringLength`, and `StringToFixed` are bound with their declared scalar/string ABI; malformed or out-of-range `StringToFixed` inputs raise a script error. String length currently counts encoded bytes, so non-ASCII character-count parity remains unverified.

`UnitGetProperty*` and `UnitSetProperty*` form candidate getter/setter pairs by property name. The retail declaration inventory also has unit state and height-map selector families; those lexical families do not prove that all selectors are implemented or that similarly named calls share storage.

These producers fill a response and run matching callbacks:

- `UnitCreate` / `UnitCargoCreate` create; cargo load and dropship unload are cargo events
- `UnitKill` / `UnitRevive` change life, then publish death or revival
- `UnitRemove`, `UnitSetProperty*`, `UnitIssueOrder`, idle when the order queue drains
- `UnitSetPosition` and the per-tick position sample publish region and range crossings
- `PlayerModifyProperty*` and `PlayerSetAlliance` publish on an actual change

`UnitCreate(count, type, style, player, point, facing)` follows the retail native ABI and returns a unit group. `UnitLastCreated()` returns the last created unit, while `UnitLastCreatedGroup()` returns that call's group. Nested creation restores the outer call's group/last-unit context after each created event; a zero-count call returns an empty group and clears the last-unit handle. Nonzero creation-style flags currently report a script error because construction and placement-ignore semantics are not implemented.

Damage and attacked events publish from the combat path; death and revival publish from unit lifecycle calls. Selection events publish synchronously when Galaxy or player input changes a unit's selection bit, and only on a real transition. Experience, inventory, ability, progress, chat, dialog, purchase, and key/mouse callbacks still only store filters; those event producers remain missing. `InitLibs` stays off for those missing producers. A `Wait` inside an event callback does not keep `Event*` data after the yield: the response stack is not copied into the shared coroutine.

`RegionFromId` resolves map-authored region shapes; `TriggerAddEventUnitRegion` and `TriggerAddEventUnitRangePoint` continue to ignore null region/point filters without a script error. Earlier failures in these calls, `ConversationDataStateGetValue`, and writable `UnitSetState` indexes aborted MapInit before trigger registration completed; those startup blockers are resolved, and the current regression reaches `gt_Initialization_Func`. A null `abilcmd` is the any-order filter (`gt_UnitMovementCheck` passes `null` as its third registration). The VM stores that literal as a null handle, so order construction and event registration read it as command 0 instead of requiring an integer. `RegionGetCenter` on a null region returns a null point. Unstored conversation state reads as 0. `UnitSetState` stores every writable `c_unitState*` index (including targetable 18 and tooltipable 20); read-only indexes still raise a script error. `TimerPause` on a null timer returns without a script error. `InitLibs` never creates `libNtve_gv__GameTimer`, and cinematic mode pauses that slot. Event dispatch calls the trigger with `testConds=true`, so `gt_IntroCargoUnload` can reject cargo that is not in `gv_introUnitCargoStart`.

Console chrome is not a Galaxy animation. `SC2_HUD_BuildFrameForWrite` names the `Birth` sequence and `R_SetEntityAnimFrame` samples its last frame. Resource icons and the minimap are separate layout frames. `UISetFrameVisible` is still a no-op, so the map script does not hide those models.

## Unit State

The SC2 game module defines its own `struct edict_s` in `g_sc2_local.h`, like WC3's `g_local.h`: the server's leading fields, then `sc2UnitState_t unit` and `sc2MoveState_t move`. There are no arrays indexed by edict number. Galaxy natives never see the edict layout. They reach a unit through the `void *` handle table and the `sc2_galaxy_unit_*` callbacks in `galaxy_host.h`, which is why `test_galaxy` can back units with a small mock.

Galaxy keeps two per-handle tables that hold other handles: the order queue (`sc2_uorders`) and cargo (`sc2_gcargo`, `sc2_gtransport`). They stay in the VM. Loaded cargo reports its transport's position to the region and range sampler; the first crossing after unload starts there. `UnitGroupFromId` currently reports an unsupported-data error: the loaded map data does not expose authored unit group IDs to the Galaxy module. Runtime group handles are VM allocations and cannot stand in for map IDs.

`UnitGet/SetProperty*` accepts retail selectors 0–46. Selectors 24–30 (XP, level, four bounty channels, kill XP) and 41–42 (base and current movement speed) have per-unit storage; `UnitXPTotal` and `UnitLevel` read the XP and level values. Selectors 38–40 are writable expected vital projections stored separately from live life, energy, and shields; 43–45 derive their percentages against the live maximum. Initial property reads remain the spawn snapshot. Selectors 31–32 read current carried minerals and vespene from the harvest state when requested with `current=true`, and `UnitIsHarvesting` reports an active matching resource kind. Their immutable normal values come from the spawn snapshot, and writes are rejected. Selectors 33–34 correspond to Terrazine and Custom resource kinds, which the current harvest callback does not support; reads and writes raise explicit errors. Selector 37 (energy armor) and 46 (AI evaluation) also raise explicit unavailable-data errors instead of fabricating values.

At spawn, `SC2_UnitInit` copies the unit type's resolved `AbilArray`, `WeaponArray`, and `BehaviorArray` onto the unit. `SC2_MapUnitLinks` resolves them the way `UnitData.xml` layers them:

- The parent's array comes first, then this unit's elements in load order, including later layers that redefine the same id.
- An element without `index` appends, unless that link is already present. Critters rely on this: `Sheep` keeps the parent's `stop` and `move` and adds `attack`.
- `index="n"` replaces slot n, and `removed="1"` empties it.
- A `WeaponArray` element with only `Turret` changes presentation, not membership.

The retail selector inventory includes 97 `c_unitFlag*` values and 13 ordinary `c_unitAttribute*` values, plus `c_unitAttributeNone` (-1) and `c_unitAttributeShielded` (-2). The values remain signed and declaration comments are retained by the audit. `UnitTypeTestFlag` and `UnitTypeTestAttribute` are typed query natives; these declarations do not imply that map data or every flag semantic is implemented. `UnitGroupWaitUntilIdle` yields the current coroutine until enough members match the requested idle or busy state.

The `UnitAbility*`, `UnitWeapon*`, `UnitBehavior*`, cooldown, and charge natives in `galaxy_unit_catalog.h` read and change those lists. They do not run CAbil, CWeapon, or CBehavior data:

- `UnitBehaviorAdd(u, "Run", …)` records the behavior. `UnitHasBehavior` sees it, but the unit's speed does not change.
- Behavior durations start at 0, which never expires, until `UnitBehaviorSetDuration` sets one. `SC2_UnitAdvanceTimers` then counts it down with cooldowns and charge regeneration. Paused and dead units freeze, like vitals.
- Cooldown and charge links are global catalog ids, so the `Unit*`, `UnitAbility*`, and `UnitBehavior*` variants share one table per unit. A charge regen reaching zero returns one charge; without CAbil charge data it does not restart.
- `Get(index)` natives are 1-based like `UnitGroupUnit`. `UnitOrder(u, 0)` is the current order and returns the handle the script issued.

Script selection (`UnitSelect`, `UnitGroupSelect`, `UnitClearSelection`) sets `edict_t.selected` directly and skips the ownership test that player input needs. It never selects a dead or hidden unit. Galaxy distinguishes local and synchronous selection; the server has one set, so a query right after a change already sees it. `SC2_RunFrame` sends each affected client one `svc_set_selection` after the Galaxy tick.

Not implemented: cargo space values (`UnitCargoValue` 1–5 need CAbilTransport data and raise a script error rather than guess), control groups (write-only natives with no client consumer), rally points, production queues and progress, inventory, markers, magazines, experience, and effect creation or validation.

## World queries

`WorldHeight(c_heightMapAir, point)` uses the map's air height data, and `WorldHeight(c_heightMapGround, point)` uses its ground height data. `CliffLevel(point)` and `PointPathingCliffLevel(point)` read the active map's synchronized cliff-level grid and error when that point has no grid data. The retail map API does not expose glide height or pathing connectivity/passability/cost, so those queries are not synthesized from ground height or cliff levels.

## VM Lookup

Root globals and functions retain their canonical linked lists for ownership and declaration order, plus root-owned 4096-bucket indexes for lookup. Bucket entries use dedicated `hash_next` links. Local variables remain short linked lists.

Declarations are prepended. Hash insertion must also prepend so duplicate-name behavior remains "latest parsed declaration wins." Coroutine VM states copy the root indexes when created and share the declaration objects.

This index removed the confirmed TRaynor01 startup bottleneck: an instrumented 200-frame run exceeded 2.455 billion function comparisons and 2.210 billion variable comparisons before being killed with linear lookup.

## Runtime Semantics

### UI command gates

`UISetCommandAllowed`, `UISetHotkeyAllowed`, and `UISetDragSelectEnabled` retain per-player state and reset with the Galaxy VM. Command-button permission affects both rendered card buttons and card-button commands; the hotkeys option suppresses displayed command-button hotkeys. Specific retail hotkey IDs (0–323) and drag-select permission are retained independently, but the current game input path has no consumer for those two states. Command option IDs follow Core `natives.galaxy` (0–8); hotkey IDs use the retail `gameui.galaxy` enum.

- A zero-result expression used as a coroutine call argument becomes null, matching synchronous `VM_EvalCall`. Reading `jass_topvalue` without this normalization underflowed the stack in `jass_coroutine_buildlocals`.
- Null equality is value-first: any two null values compare equal even when one has a declared type such as `string` and the other is the untyped `null` literal.
- `StringWord(value, index)` is one-based, splits on C whitespace, and returns null when the requested word does not exist. CampaignLib uses that null sentinel to terminate story-room initialization loops.
- Wrapper compilation clears a previously logged runtime error before parsing so unsupported earlier expressions are not misreported as wrapper parse failures.
- `SoundLink` handles retain the catalog ID and asset index. `SoundLengthSync` and `TransmissionSend` resolve the layered `CSound`
	parent chain, expand the mounted asset path, and derive duration from the OGG sample rate and final PCM granule. Transmission
	duration modes apply default/add/subtract/set semantics to that asset duration; a blocking transmission yields its coroutine and
	submits the resolved OGG to the client.
- Galaxy-created units resolve the full layered `CUnit` record, not only its model. Radius, footprint, flags, and mover class use the
	same path as map-placed units. `Fly` movers steer directly and skip ground collision/pathing; ground movers retain flow-field routing.
- `UnitIssueOrder` preserves `c_orderQueueReplace` and `c_orderQueueAddToEnd`. Appended transport and departure orders remain queued
	until the active move reports idle. `SpecOpsDropshipTransport` then empties cargo into a compact two-row formation before departure.
- Flying-unit Z comes from the mover's broad `Air` height surface plus the resolved `CUnit.Height`; ground units use exact terrain.
	`SpecialOpsDropship` authors `Mover="Fly"`, `PlaneArray[Air]=1`, and `Height=3.75`. A bounded TRaynor01 trace found the old path at
	zero terrain clearance (`Z=0.0-0.4`) inside the ravine. Exact terrain plus `Height` still descended below its roughly `8.0` rim.
	The broad Air surface plus `Height` kept the same XY route at `Z=9.2-10.1` across the gap. `t3SyncHeightMap` is not the Air surface:
	sampled values followed the depression down to `-0.08`, so do not substitute it for the broad-height query.

## Diagnostic Workflow

Run the check against a staged retail map with `+test 'sc2_retail_mapinit.*'`; it fires MapInit only if startup has not already done so:

```sh
build/bin/opensc2-tests -data "$SC2_STARTUP_DATA" \
  +set sc2_catalog_profile "$SC2_STARTUP_PROFILE" +dedicated 1 \
  +map "$SC2_STARTUP_MAP" +com_frame_limit 1 +test 'sc2_retail_mapinit.*'
```

Run the isolated VM/native suite:

```sh
make test-galaxy
```

Run the TRaynor01 lifecycle with a bounded frame count:

```sh
make run-sc2 ARGS="-com_fast_forward +vid_hidden 1 +com_frame_limit 1500"
```

The retail TRaynor01 regression passed 138 of 138 runtime assertions on both a cold launch and a reload using the same bank folder. Both launches recorded 218 triggers. TTutorial01, TStory01, and ZLab01 reached the end of authored `InitMap` with 233, 897, and 378 registered triggers. TStory01 fits within the 1,024-trigger table, while ZLab01 coverage ends at authored `InitMap` and does not establish subsequent trigger gameplay. All four startup checks were clean under AddressSanitizer and UndefinedBehaviorSanitizer. The corresponding SwarmStory UserData check passed 33 of 33 assertions. These checks cover the reported paths only and do not establish full campaign behavior. An earlier bounded run recorded the following callback sequence:

- `gt_Initialization_Func`
- `gt_Init01Technology_Func` through `gt_Init07Help_Func`
- `gt_IntroQ_Func`
- intro setup, cinematic, cinematic end, and cleanup
- `gt_StartGame_Func`

The generic opt-in headless gate checks the actual VM after its selected map loads. It requires an authored `InitMap` and rejects pending VM errors or unresolved runtime functions. It also checks that the gate rejects synthetic pending-error and missing-function states. Run it against any staged map and matching catalog profile with:

```sh
make test-sc2-retail-startup \
  SC2_STARTUP_DATA=/path/to/staged-data \
  SC2_STARTUP_MAP=Maps/Campaign/TTutorial01.SC2Map \
  SC2_STARTUP_PROFILE=liberty
```

`SC2_STARTUP_MAP` is relative to the data root. No retail data is copied into the repository.

It must exit from `com_frame_limit` without an infinite-loop assertion or memory fault. A plain 200-frame run is only a startup
probe: frame counts without fast-forward do not guarantee enough simulation time for dialogue waits.

The intro does not end at camera `976`. Its eight-second interpolation overlaps `TRaynor01Raynor00028` (4.82 seconds), while the
dropship flies from point `379` to point `1037`. It unloads Raynor and five Marines there, then departs toward point `1038`; cleanup
starts gameplay. After the camera reaches its endpoint, `gt_OpeningLineQ_Func` plays `TRaynor01Raynor00030` (3.84 seconds) before
the new-unit, hero-game, and story-mode tip triggers run. For a real-time trace (callback names require the debug build below):

```sh
make run-sc2 ARGS="+map Maps/Campaign/TRaynor01.SC2Map +set r_vsync 1 +vid_hidden 1 +com_frame_limit 1200" 2>&1 \
	| grep -E "SC2 camera move:|TransmissionSend:|SC2_GalaxyPlaySound:|gt_(OpeningLineQ|TipUnitNewUnitMarinesQ|TipThisisnotaherogameQ|TipStoryModeQ)_Func"
```

## Loop, Clock, and Conversion Runtime

Integer, player group, and unit group loops store their state on the executing JASS thread. Bounds for integer loops are inclusive. Nesting a loop inside another loop of the same family raises a runtime error, while different loop families can be active together. Group loops iterate a snapshot. Loop state is cleared on map reset and released with its thread. DataTable thread state shares the same owner so it does not replace loop state.

`IntToDateTime` and `DateTimeToInt` use Unix epoch seconds within the signed 32 bit native range. Calendar getters currently interpret those seconds as UTC, and weekday values use Sunday as zero. Current and initial date times use the host wall clock, with the initial value captured at map startup. This does not yet reproduce StarCraft II server timezone adjustment. Negative epoch conversion and values beyond the native integer range have not been verified against retail.

Galaxy fixed values use a 19 bit integer field and 12 fractional bits with a range from -524288 through values below 524288. `FixedToString` and `FixedToText` accept precision -1 for available fractional detail or 0 through 12 decimal places. They omit trailing zeroes. `FormatDuration` renders minutes and seconds, adding hours when needed.

Game and AI script clocks advance with the configured game speed and global time scale. AI time can pause independently. Real timers continue at the server tick rate. These controls do not change the outer engine frame cadence. `GameSetSeed` seeds Galaxy random callbacks and respects the seed lock.

## Isolated Regressions

`tests/test_galaxy.c` covers each confirmed failure independently:

- `vm_indexed_root_lookups`: 5000 functions/globals, exceeding the bucket count and exercising collision chains.
- `vm_null_equality`: typed-null versus untyped-null comparison and the non-null inverse.
- `vm_string_word`: indexed word extraction and the missing-word sentinel.
- `vm_string_word_loop_terminates`: the CampaignLib `while (true)`/`StringWord` sentinel pattern in coroutine mode.
- `vm_sound_link_length`: sound IDs and asset indexes reach the catalog-duration callback, including the unresolved inverse.
- `vm_coroutine_void_argument`: zero-result nested arguments cannot underflow the coroutine stack.
- `vm_coroutine_executes_dynamic_trigger`: a wrapper compiled after coroutine creation yields in a wait-done child and finishes before its parent resumes, even after an earlier logged VM error.

## Protected Calls and Missing-Native Inventory

Unknown functions and declared but unbound natives use the same protected runtime-error boundary. They terminate the current
synchronous call or coroutine (including waiting parents), leave other coroutines runnable, and report a warning through the host.
They do **not** fabricate a return value and continue the broken callback. Global-initializer evaluation has a protected boundary too.
String/integer/boolean/code native argument mismatches raise script errors instead of asserting the process. C memory errors and
unrelated engine assertions are not exceptions caught by this mechanism.

`jass_missingcount` / `jass_missingname` expose unique unresolved names for the VM lifetime. `jass_rterror_clear` clears only the
latest error; it does not erase this inventory. `galaxy_close` prints each name as `galaxy: missing function: NAME`. A later run can
reach additional gaps after the first failure in a callback is implemented. Do not enable the removed `BZ_LENIENT_NATIVES` path or
replace missing bindings with success-returning stubs: either would allow invalid dependent script actions to run.

The full [native coverage guide](galaxy-native-coverage.md) contains archive extraction commands, audit limitations, the complete
Markdown inventory, and a proposed implementation order. Objective/actor contracts and conversation schemas live in
[Galaxy presentation state](galaxy-presentation.md).

## TRaynor01 Post-Intro Failure (September 2026)

The original bounded trace showed two independent bugs:

- `ObjectiveCreate` was unknown; `VM_EvalCall` only recorded an error and returned no value, allowing its caller to continue.
- `libNtve_gf_AttachActorToUnit` then called `ActorCreate` with a live `actorscope` as argument one. The host incorrectly read
  that argument as a string. The native signature in the mounted `TriggerLibs/natives.galaxy` is
  `ActorCreate(actorscope, string actorName, string content1, string content2, string content3)`.

The follow-on blockers were `ActorScopeKill` after the opening dialogue and `ConversationDataStateImagePath` while creating tips.
[Galaxy presentation state](galaxy-presentation.md) records their native ABI, ownership, schema, lifetime, and remaining limitations.
Tests also exposed two independent issues: `IntToText` returned an integer placeholder instead of text, and comparing two distinct
opaque handles dereferenced a missing JASS type declaration in `var_eq`.

Skipping `InitGlobals` left `gv_p1_USER` at zero instead of its authored value 1 and left objective counters unset. The current startup
restores map globals before trigger registration. Attempting the complete authored `InitMap` stopped at `TriggerAddEventDialogControl` in `libNtve_InitLib`. Dialog, purchase, chat, and key callbacks now store their filters. `InitLibs` stays unwired until a UI path publishes those events and the library's other missing natives are real. A no-op binding is not that contract. See [Event callbacks](#event-callbacks).

The authored startup is `InitMap` → `InitLibs` → `InitGlobals` → `InitTriggers`. `galaxy_start` calls the authored `InitMap` when present. Its compatibility fallback for scripts without that entry point initializes NativeLib variables, then calls `InitGlobals` and `InitTriggers`. NativeLib owns the cinematic player group; leaving it null caused the intro cleanup to keep the client in cinematic mode, blocking ground input. The retail startup checks summarized above exercise this authored path. Static registration counts in the [coverage report](galaxy-native-coverage.md) also do not prove that a callback is produced or executed.

Event registrations and event producers remain separate contracts. Host bindings retain typed filters or payload arguments for dialog-control, panel, load, ping, key, and mouse registrations. `galaxy_host.h` exposes typed host event records for panels, load completion, and ping through `galaxy_emit_event`, but the current game path has no call site for that producer API. Current game-side producers cover unit lifecycle, combat, selection, orders, player property/alliance changes, and timer/region/range sampling as listed above. `UnitSetOwner` and `ConversationDataStateSetValue` now have typed event producer coverage. Many other registered event families still have no producer hookup. Dialog-control input still has no UI producer. Dynamic dialog/control state is serialized to the HUD independently of those input events.

Bank persistence uses local application storage, with `SC2_BANK_DIR` as an override. Files are isolated by bank name and player and carry a magic value plus format version 1. `BankLoad` parses the file into retained records; `BankSave` writes a temporary file and replaces the target. It is not Blizzard cloud/account storage. The host bounds the number of live banks to 128 and records per bank to 4,096, and rejects malformed or type-mismatched values. This supports local persistence calls, not every retail bank security or platform contract.

Conversation values and node state use shared map-lifetime storage with load/save accessors, and are cleared at map reset. Unset state values read as zero. Conversation catalog fields are a separate read-only lookup; an explicitly present empty InfoText is returned as an empty string, while a missing row or field is an error. Some retail conversation records use optional DDX links that are empty. Preserve those empty authored values rather than treating them as unresolved references. Typed UserData field access is available through the catalog-backed getter/setter API, including SwarmStory data; unsupported field types, missing catalog entries, and immutable fields report script errors. These APIs do not imply that every UserData schema or catalog link is available in every profile.

Retail layout data loaded for the dialog-control check contains 21,508 templates and flattens to 8,117 frame instances. `DialogControlHookupStandard` supports panel type 12 and resolves full frame paths such as `UIContainer/FullscreenUpperContainer/ObjectivePanel`. Dynamic dialogs and controls serialize through the normal `uiFrame_t` HUD path, with per-player visibility, position, size, color, text, tooltip, and image state. The server bounds live state to 64 dialogs, 256 controls, 32 player slots, and the engine frame limit; sparse per-player overrides avoid allocating state for untouched players. Supported dynamic control types are label (1), image (2), button (3), and panel (12). Property support includes text (1), image (4), color (6), tooltip (11), visible (12), width (14), and height (15); other property IDs and control types fail explicitly. Modal behavior and relative positioning are not implemented. Galaxy handle zero is accepted as the invalid-control sentinel for writes; stale nonzero handles still fail. The campaign HUD test serializes dynamic text and size for two players, then checks the destroyed control’s hidden wire frame. Position offsets use the UI frame-point scale, with positive Galaxy Y offsets encoded upward through a negative screen-space Y value.

`UnitFilter` uses retail `ETargetFilter` bit numbers. The producer maps catalog names through bit 40, and the query path supports named bits 0–16 and 18–28 plus live state bits 34, 36, and 38–40. Unassigned bit 17 and unsupported bits such as `UnderConstruction` (33) produce an explicit runtime error. `UnitGroupUnitFromEnd` is one-based from the end and returns a typed null for empty groups and out-of-range indices; reverse-order and bounds coverage is in `sc2_control.unit_create_group_native_abi`. Opaque handle locals now clear correctly when assigned null; the coroutine regression covers a reverse group loop terminating at that null result.
`InitGlobals` restoring the script's player number does not fix the separate client/lobby/native-owner mapping described in the
[HUD pipeline](hud-layout-pipeline.md#selected-unit-presentation-september-2026).

### History That Explained the Failure

| History reference | Finding |
|---|---|
| `d843c82ed`, `jdo.c` unknown-function branch | Added pending error text to the preexisting return-without-unwind path; logging was not exception handling |
| `93b476f3c`, `galaxy_game.h` | `IntToText` entered this domain split as an integer-zero placeholder |
| `15f5c9b99`, `jdo.c` handle equality | Value-handle comparison accessed `a->type->name`; Galaxy's unregistered opaque types can have a null type |

Use `git show <commit>` and `git log -p -S <symbol> -- <file>` to recover context; line numbers change as the fixes evolve.
Do not infer that the most recent log message caused the next assertion: the captured stack identified `sc2_ActorCreate` directly.

Verification:

```sh
make test-galaxy test-sc2 test-jass-build
make run-sc2 ARGS="-com_fast_forward +set fs_homepath /tmp/ow3-sc2-diagnostic +vid_hidden 1 +com_frame_limit 1500"
```

The 1,500-frame fixed-tick run exits normally after both primary objectives and the opening-line/Marine/unique-unit/story-mode tip
callbacks. `SC2_DEBUG_CUTSCENE` traces confirm two active primary objective IDs and the callbacks through `gt_TipStoryModeQ_Func`.
The suites cover protected nested/synchronous/coroutine calls, recovery and missing-name deduplication, initializer errors, type
errors, objective state/text/lifetime, actor ABI/identity/scope cleanup, and catalog layering from fixture archives.

SC2 unity builds now depend on the game headers: otherwise edits to `galaxy_*.h` did not rebuild `libgame-sc2`, leaving stale native
bindings in a diagnostic run. Temporary investigative logs must be removed; optional traces remain behind `SC2_DEBUG_CUTSCENE`.

## Campaign Local Constants and Native ABI

The September 2026 startup trace found four independent errors:

- CampaignLib's `libCamp_gf_TS_DebugProgressInitMissionPathAverage` and `...Late` declare `const int lv_type`. The local parser
  consumed `const` as a type and `int` as a name, leaving `lv_type = ...` as an assignment to a missing variable. Local declarations
  now consume `const` and retain `TF_CONSTANT` before reading the real type/name, matching global declarations.
- `libCamp_gf_FormatCredits` calls the archive-declared `FormatNumber(int number)`. A newly added native incorrectly read a second
  boolean, aborting `libCamp_gf_TS_DebugBuyTechUpdateCredits`. The binding now reads only the authored integer.
- NativeLib's `libNtve_gf_PlayAnimation` calls `StringReplaceWord(string, string, string, int maxCount, bool caseSens)`. The binding
  read the fourth argument as a boolean and aborted `gt_Init03Units_Func`. It now reads slots four/five correctly and honors positive
  replacement limits. NativeLib's animation/filter conversion calls use zero to replace all separators; `natives.galaxy` also defines
  `c_stringReplaceAll = -1`. Replacement output is sized from the input and expansion bound, avoiding the former silent 1KB truncation.
- `gt_IntroSetup_Func` passes fractional percentage components to `ColorWithAlpha`; integer-byte argument checks aborted the
  cinematic fade. Both color constructors now accept numeric percentages (0..100), convert channels together to the existing packed
  ARGB representation, and preserve explicit alpha zero. `Color` supplies opaque alpha.

The incorrect native signatures entered in `2b33814f8`; the local qualifier omission dates to `d0352ebf8`. Read the mounted
`TriggerLibs/natives.galaxy`, `NativeLib.galaxy`, and `CampaignLib.galaxy` using the extraction commands in
[the native coverage guide](galaxy-native-coverage.md), rather than inferring ABI from a script call or an existing binding.
`make test-galaxy` covers local constants in synchronous/coroutine execution, nested credit formatting, replacement count/case
modes and long output, and percentage-based color construction. A retail headless startup test loads the authored libraries and fires `gt_Initialization_Func`. The bounded intro observation below is historical and does not establish current full campaign coverage:

```sh
XDG_DATA_HOME=/tmp/ow3-sc2-state build/bin/opensc2 -data data/StarCraft2 -com_fast_forward \
  +map Maps/Campaign/TRaynor01.SC2Map +vid_hidden 1 +com_frame_limit 1500
```

For real-time camera verification, omit fast-forward and add `+set com_maxfps 60`. An uncapped hidden window can exhaust the frame
limit while waiting for the first server snapshot, without rendering the camera. Hidden windows also lack gameplay input focus;
scripted cinematic movement exercises the rendered camera without requiring keyboard focus.

## DataTable, String, Bitmask, and Clock Bounds

The host registers 92 typed DataTable bindings. `global=true` selects one VM-wide table; otherwise storage belongs to the current coroutine thread. Event callbacks read through a temporary event overlay, and VM/thread teardown clears the corresponding entries. Values retain their declared Galaxy type, including owned handle references.

`StringLength` counts encoded bytes using `strlen`, so non-ASCII character-count parity is unverified. Bitmasks store 128 bits in four 32-bit words and bound indexes to 0–127. The day/night clock defaults to a 24-hour day; its day length and updates are measured in seconds, and `GameTimeOfDayPause` pauses that clock. Server game/real clocks advance by 100 ms ticks; AI pause affects only the AI clock. `UnitGroupWaitUntilIdle` yields until enough group members match the requested idle/busy state.

## Remaining Gaps

The bounded intro lifecycle loads all 2,657 TRaynor01 objects with `SC2_MAX_MAP_OBJECTS` set to 4,096. Camera IDs 1660 and
976 and the intro route points resolve from the authoritative map `Objects` data; both camera applications reach the game
state callback. Camera 1660 applies instantly, then camera 976 interpolates over its authored eight-second duration. A bounded
TRaynor01 run confirmed start/mid/end eye clearances of 17.27, 22.87, and 28.19 world units above terrain respectively.

Remaining native coverage gaps:

- The retail startup checks above cover authored `InitMap` only and do not establish subsequent full campaign behavior.
- `CampaignMode` is a no-op stub.
- `CinematicMode` only updates game-local state; it does not hide the gameplay layout or select `CLIENT_UI_CINEMATIC`;
- `CinematicFade` applies its final alpha immediately and ignores both interpolation and `waitUntilDone`, so the script reaches its
	one-second wait two seconds earlier than native SC2;
- multidimensional Galaxy arrays use nested sparse VM arrays; every authored index is preserved for reads and writes;
- objectives retain IDs, name/description, state, primary and visibility, but their HUD presentation is not yet implemented;
- Galaxy `continue` remains parse-safe fallthrough rather than true loop continuation; inside a `for` it falls through to the step.

Current (5.0) NativeLib and campaign scripts use C-style `for (init; cond; step)` loops and compound assignments
(`+=`, `-=`, `*=`, `/=`, `|=`, `&=`, `<<=`, `>>=`). The parser lowers `for` to the init statement followed by a `TT_LOOP`
of `[exitwhen !cond, body, step]`, and keeps the compound operator on the assignment token so the VM resolves each array index
once. Coverage lives in `galaxy.vm_for_*`, `galaxy.vm_compound_assignment_operators`, and
`galaxy.vm_compound_assignment_evaluates_indices_once`. The retail startup checks above establish their reported MapInit
coverage only; subsequent full campaign behavior remains unverified. The bounded integration target is
`make test-sc2-campaign SC2_CAMPAIGN_DATA=/path/to/retail-data`. See
[Galaxy native coverage](galaxy-native-coverage.md#current-retail-501798310-static-inventory).

Text expressions keep `~CODE~` token values per expression ID until `galaxy_reset`. `(main)` supplies the template. Without it,
the ID itself is the template, because `StringExternal` does not read GameStrings yet. Unknown tokens retain both delimiters;
the expansion and allocation passes consume the same token boundaries. Otherwise an unknown token's closing delimiter could
start an uncounted replacement and overflow the output buffer. The adjacent and shared-delimiter cases are covered by
`galaxy.vm_text_expression_unknown_tokens_keep_their_delimiters`. `PlayerGroupNextPlayer` returns the next
member by player ID, so membership changes during a loop are honored.

Do not replace missing map IDs or models with guessed defaults. Resolve them from the loaded SC2 map and catalog data.

For opening-shot comparison, enable vsync so screenshot frame delays also advance real time:

```sh
build/bin/opensc2 -data data/StarCraft2 +set r_vsync 1 +vid_hidden 1 \
	+map TRaynor01 +screenshot 90 +com_frame_limit 105
```

Map/Galaxy camera pitch is degrees down from horizontal. `SC2_ViewAngles` converts it to orbit Euler (`pitch - 90`) before the snapshot; camera `1660`'s 34.9 becomes `-55.1`, not a near-nadir 34.9. The intro script applies camera `1660` (`StartGame01`, target `30.183,28.759`, pitch `34.9`, yaw `193.9`, distance `30.2`) before
spawning the dropship at point `379`, then moves toward camera `976` after the fade and a one-second wait. The route points `379`,
`1037`, and `1038` all cluster around camera `1660`, confirming that the map lookup selects the intended opening area. Tests with
the horizontal camera direction rotated by `90`, `180`, and `270` degrees all produced other incorrect map quadrants; do not mask
the incomplete cinematic lifecycle with a yaw offset.

## Reproducing Detailed Traces

Enable the existing compile-time trace without leaving a source-level define behind. `-W` forces the owning source dependency to
rebuild, because changing Make variables alone does not invalidate existing artifacts:

```sh
make -W games/starcraft-2/game/galaxy/galaxy_host.c SC2_DEBUG_CFLAGS=-DSC2_DEBUG_CUTSCENE opensc2
build/bin/opensc2 -data data/StarCraft2 -com_fast_forward +set fs_homepath /tmp/ow3-sc2-diagnostic +map Maps/Campaign/TRaynor01.SC2Map +vid_hidden 1 +com_frame_limit 1500 > /tmp/sc2-galaxy.log 2>&1
rg 'SC2 objective:|gt_(StartGame|OpeningLineQ|TipUnitNewUnitMarinesQ|TipThisisnotaherogameQ|TipStoryModeQ)_Func|runtime error:|missing function:' /tmp/sc2-galaxy.log
make -W games/starcraft-2/game/galaxy/galaxy_host.c opensc2
```

The last command restores the ordinary build. `SC2_GAME_HEADERS` in `games/starcraft-2/game.mk` now ensures header edits also rebuild
the game library. Compile-time flag changes still require an explicit rebuild.

The September 11 verification passed 107 assertions in 78 Galaxy/JASS tests, 705 assertions in 58 SC2 tests, and the JASS header
rebuild check. The bounded process exited with status 0, created two active primary objectives, and reached all five callback names
in the filter above without a Galaxy runtime error. These are recorded observations, not a requirement that future suite counts
stay fixed. Existing asset warnings, unresolved conversation ordinal patches, and other incomplete behavior were not eliminated.

On macOS, the first sandboxed GUI run could not reach a usable GL context: SDL had no display and the drawable was 0×0. That did not
reproduce the Galaxy crash. A run with display-service access reached the actual mission. Do not interpret a headless GL failure as
script evidence. Fast-forward is for script/simulation validation; use wall-clock pacing for rendering, sound timing, input, or
screenshots. Retain the engine's bounded-run flags in either case.

AbilityCommand and OrderGetAbilityCommand now return opaque `abilcmd` handles,
matching their native declarations. Getters and event responses use the same
representation. Repeated `(ability, command index)` requests share immutable
identities, preventing library command tables from exhausting the handle pool.
Regression coverage includes storing a command in a script variable before using
it, nullable any-order filters, and 2,000 repeated identity requests.
### Map-authored regions and doodads

Galaxy `RegionFromId` and `RegionFromName` resolve map-owned rectangle, circle, and diamond shapes, including negative shapes. `RegionEntireMap` and `RegionPlayableMap` use map bounds unless `RegionPlayableMapSet` selects another region. `RegionRandomPoint` returns a sampled point inside the region or `(0,0)` when a bounded search cannot find one. Repeated authored region lookups return the same handle for the current map lifetime.

`DoodadFromId` returns a stable map-owned handle for an authored doodad placement ID; absent IDs return null. An opt-in retail fixture checks `TZeratul02` with `SC2_RETAIL_TZERATUL02_MAP` and the `sc2_map.optional_tzeratul02_region_and_doodad_id_fixture` test filter.

### Catalog queries and UserData

Catalog query data is owned by the active map and loaded lazily by catalog kind. Galaxy entry, scope, field, reference, and value callbacks resolve against the active catalog profile and map layer; inherited entries keep parent values, and player overrides stay scoped to the requested player. `CatalogLinkReplace` stores a per-player, per-catalog ID mapping for lookup paths that apply it. `CatalogReference*` parses `Catalog,Entry,FieldPath` references and uses the same value access and modify behavior as `CatalogFieldValue*`.

Profiles are selected with `sc2_catalog_profile`: `liberty` is the default, with `swarm`, `void`, `swarmstory`, `voidstory`, and `novastory` available for their matching campaign/mod layers. `novastory` includes the Swarm and Void campaign parents, VoidStory and NovaStoryAssets, and the MissionPacks CampaignCommon and NovaCampaign roots. Named profiles reject unavailable roots. Catalog kinds are loaded on demand, so a query does not retain every XML document or eagerly build unrelated catalog records.

An unknown entry, field path, selector, or out-of-range value index yields the native's empty/zero result; it is not treated as an authored numeric zero. A valid declared UserData field with an omitted sparse value returns the declared type's zero value, including an empty User reference. Empty optional references return an empty component; malformed nonempty `Type;Instance` references and invalid UserData fields/types/indices retain runtime errors. Inherited string values substitute every `##id##` with the requested entry ID. The test target covers nested sparse ability costs, inheritance and overrides, typed UserData defaults/references, ID substitution, link replacement isolation, and class ID globals. Run it with `make -j2 BIN_DIR=build/w744-cat/bin LIB_DIR=build/w744-cat/lib TESTS_DIR=build/w744-cat/tests SHARE_INSTALL=build/w744-cat/share test-galaxy`.
