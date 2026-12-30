# Galaxy Native Coverage and Implementation Priorities

Current static coverage is from retail build 5.0.17.98310. The current report is the ignored local artifact `build/reports/sc2-retail-98310/galaxy-followup/wave3-visibility-coverage.json`. Across 115 map reports it analyzes 2,639 distinct retail native declarations and finds 1,331 reachable declared native names. Of those reachable names, 700 have host registrations, 91 are heuristic placeholder candidates, and 631 have no binding; no includes remain unresolved. Registration does not prove correct ABI or behavior. The report is a static inventory, not runtime evidence. See [Galaxy scripting](galaxy-scripting.md) for startup and event evidence and [presentation state](galaxy-presentation.md) for objective, actor, catalog, and dynamic dialog behavior.

The unit selection, cargo and order queries, AI option, team color, plane, ability, weapon, behavior, cooldown, and charge natives are registered and retain their current documented behavior; see [Unit state](galaxy-scripting.md#unit-state). `GameCheatsEnabled`, `TextExpressionSetToken`/`TextExpressionAssemble`, `PlayerGroupNextPlayer`, and `UnitEventSetNullVariableInvalid` are also registered.

## Current Retail 5.0.17.98310 Static Inventory

A read-only audit of all 115 retail map scripts resolves profile libraries recursively from CASC and analyzes each map independently. TriggerLib include resolution uses full case-insensitive paths and the profile package order; Nova maps use the Void campaign dependencies plus Nova assets. No includes remain unresolved. The table shows each profile’s per-map reachable-function range and the union of native prototypes reachable across that profile’s maps. “Registered” includes heuristic placeholder candidates. “Unregistered” counts reachable native prototypes with no host binding; placeholder candidates are restricted to reachable declared natives.

| Profile | Maps | Reachable functions per map | Reachable native prototypes | Registered | Placeholder candidates | Missing |
|---|---:|---:|---:|---:|---:|---:|
| Liberty | 41 | 188–2,716 | 953 | 529 | 88 | 424 |
| Swarm | 38 | 441–1,760 | 899 | 544 | 74 | 355 |
| Void | 26 | 1,368–2,454 | 974 | 587 | 75 | 387 |
| Nova | 10 | 1,346–1,909 | 858 | 523 | 66 | 335 |

Across all 115 maps, the unique reachable union is 1,331 native names: 700 have registrations, 91 match the audit's placeholder heuristic, and 631 have no host binding. A registered native is not thereby proven semantically complete or ABI-correct. Profile rows overlap. The host registry contains 1,066 entries; 1,054 names match the declarations in `natives.galaxy`. Across all 2,639 retail declarations, 1,055 names have registrations, 118 of which are heuristic placeholder candidates, and 1,584 have no host binding. The report's `game_data_all_natives_direct` count is zero because that file does not directly declare natives.

Galaxy record declarations use typed, sparse instances; member and array selectors resolve to the same cells for assignment and live unit references. Invalid members, missing indices, and indices outside declared bounds are rejected. The existing JASS snapshot format does not encode typed record fields, so snapshots containing records fail explicitly. Scripted region visibility is consumed by `VisIsVisibleForPlayer`: mask and fog toggles, player-scoped revealers, expiring or permanent area reveals, explored areas, and region updates are implemented. Cliff-checked visibility requires active authored map cliff-level data. This does not provide unit sight simulation, renderer-wide fog replication, or a client visibility texture.

The audit also inventories 47 unit properties, 40 unit states, 3 height selectors, 97 unit flags, and 13 ordinary unit attributes plus the defined `c_unitAttributeNone = -1` and `c_unitAttributeShielded = -2` exceptions. Signed values and declaration comments are retained. The API method lists are lexical candidates. The opt-in ABI report retains return type, parameter order and names, declaration count and source, registration state, resolved host symbol, registration file, and implementation file when uniquely resolved. These are static findings, not proof of runtime semantics.

Reproduce the exact report with the current CLI flags:

```sh
python3 -B tools/sc2_galaxy_map_audit.py \
  --maps-root build/reports/sc2-retail-98310/galaxy-followup/retail-source/galaxy \
  --galaxy-root build/reports/sc2-retail-98310/galaxy-followup/retail-source/galaxy \
  --output build/reports/sc2-retail-98310/galaxy-followup/wave3-visibility-coverage.json
```

The JSON also groups retail declarations into inferred API families, including unit properties and states, height selectors, game clock, weather/environment, DataTable and flag/mask operations. Selector declarations cannot establish the original engine's memory layout, and weather declarations do not establish weather implementations. These lexical groupings do not prove runtime semantics. Conflicting retail prototypes and duplicate host declarations are errors; repeated prototypes differing only in parameter names or whitespace are accepted.

There are 50 distinct `TriggerLibs/...` include spellings whose basename exists in multiple profile packages. Three candidate groups have identical bodies and 47 have differing bodies. The audit resolves them by full include path and verified profile package order. It includes literal `TriggerCreate` callback roots from recursively included files and masks strings and comments before extracting ordinary calls.

## Historical 5.0 TRaynor01 Snapshot (Unrerun)

An earlier, unrerun audit of the 5.0 TRaynor01 `MapScript.galaxy`, NativeLib, LibertyLib, and CampaignLib recorded 876 reachable
functions, 234 missing bindings, and 121 placeholder candidates. Its largest missing families were Dialog (25), Purchase (24),
Research (20), Text (16), Trigger (14), Game (13), Mercenary (13), Victory (11), and Bank (10).

That historical runtime observation stopped at `DialogControlHookupStandard`, which hooked the standard `ObjectivePanel` frame;
its next calls were `DialogControlLastCreated` and `DialogControlSetPosition`. Current dialog-control behavior is documented in
[Galaxy scripting](galaxy-scripting.md#traynor01-post-intro-failure-september-2026). The historical stop point does not describe
the current MapInit regression or establish later full-campaign behavior.

The reproducible read-only CASC staging and export process is documented in [map storage and loading](map-storage-and-loading.md#retail-casc-storage-read-only-audit). To run a fresh audit, export Galaxy sources while preserving their virtual paths into a fresh output directory, then pass that directory to both `--maps-root` and `--galaxy-root` and choose an output path. The exact current command is shown above.

For a fresh staging directory, the export step is:

```sh
"$SC2_AUDIT_DIR/sc2_casc_tool" "$SC2_STAGE" export-mask '*.galaxy' "$SC2_AUDIT_DIR/galaxy"
```

Then use the single audit command shown above with the staged directory as both inputs.

The repository GameData export helper creates catalog-only profile archives; Galaxy script extraction is a separate diagnostic input.

## What the Counts Mean

- **Missing**: a call reachable from the audit roots has neither a loaded script-function body nor a name in the SC2 host binding table.
- **Placeholder candidate**: the registered C function matches the tool's simple constant-return/no-op pattern. Read its contract to
  distinguish an incomplete stub from a legitimate constant. Other stub shapes and partial functions are not necessarily detected.
- Audit roots are `InitMap` and every literal `TriggerCreate("callback")` in the supplied sources, including library callbacks.
  Both sides of every conditional are followed; this is not a runtime trace, a map-only call list, or proof that all roots register today.
- The regex-based tool does not preprocess includes, discover arbitrary computed callback names, validate signatures, or prove native
  semantics. Supply all three libraries. It does not count uncalled global initializer expressions as independent roots.
- A successful intro covers only one route through these scripts. A native present in the table can still have the wrong ABI or
  insufficient state behavior; `ActorCreate` demonstrated this directly.

The checked-in JSON and family table below are historical snapshots. Use the wave 3 report path and totals above for current static coverage. Neither historical snapshots nor the current report prove complete campaign conformance.

The generated audit JSON contains the opt-in `signature_inventory` and `engine_field_model`. Registration states distinguish `missing`, `registered`, and `placeholder_candidate`; placeholder detection is syntactic evidence only. Host locations identify the implementation file and symbol, without claiming semantic completeness. The selector model preserves numeric values and possible ambiguity instead of fabricating engine fields. No retail source exports belong in the repository.

## Reproduce From Authoritative Archives

From the repository root (local Blizzard assets are required only for this diagnostic, not for unit tests):

Stage retail Galaxy sources with their virtual paths preserved as described in [map storage and loading](map-storage-and-loading.md#retail-casc-storage-read-only-audit), then run the multi-map command above. Use the extracted `natives.galaxy` to inspect ABI declarations; do not copy retail source exports into the repository.

## Proposed Implementation Order

This is an architectural recommendation based on the observed dependencies, not additional completed work:

| Order | Subsystem | Contract/evidence to establish |
|---|---|---|
| 1 | Trigger identity and execution state | Implement current/enabled/stop/count semantics across nested and yielded callbacks; objective-create triggers disable themselves through `TriggerGetCurrent` |
| 2 | Event registration and dispatch | Unit, time, player, and order callbacks retain filters and publish from the server; dialog and purchase filters are stored, and their UI producers are still missing, so `InitLibs` stays off |
| 3 | Map-unit identity and unit groups | Resolve `UnitFromId` from placed-object IDs and live edicts; preserve group membership and iteration for mission conditions |
| 4 | Player ownership and world state | Reconcile script/lobby/client numbering; implement ownership, state queries, and orders against server data rather than constant returns |
| 5 | Combat and mission progress | Generate damage/death/range/region/order events and let authored callbacks update objectives and victory/defeat |
| 6 | Presentation | Bind objective/help/dialog state to authored layouts; resolve actor models/attachments and localization through their native catalogs |
| 7 | Campaign persistence and remaining library UI | Implement bank/conversation/progression contracts and restore full library initialization once dependencies are real |

Use WC3 native wrappers, quest state, trigger execution, and server-authored UI as ownership references. Match the SC2 ABI and source
data rather than importing WC3-specific assumptions. Do not register empty event callbacks solely to get `InitMap` to return.

For each subsystem: inspect the mounted declaration and reachable script uses; capture a bounded failing trace; implement retained
state plus its producer/consumer; add focused fixture regressions; rerun the affected mission route; update this inventory.

## Historical Complete Snapshot by Native Family (Unrerun)

Family headings group names for navigation only; they do not introduce new module ownership. Each name appears exactly once.

### AI

| Native | Status |
|---|---|
| `AIDisableAllScouting` | Placeholder candidate |
| `AIGivingUp` | Missing |
| `AIGoodGame` | Missing |
| `AIIsCampaign` | Missing |

### Achievement

| Native | Status |
|---|---|
| `AchievementAward` | Placeholder candidate |
| `AchievementTermQuantitySet` | Placeholder candidate |

### Achievements

| Native | Status |
|---|---|
| `AchievementsDisable` | Placeholder candidate |

### Actor

| Native | Status |
|---|---|
| `ActorFromScope` | Placeholder candidate |
| `ActorRegionCreate` | Placeholder candidate |
| `ActorRegionSend` | Placeholder candidate |

### Bank

| Native | Status |
|---|---|
| `BankDeleteCampaignBanks` | Missing |
| `BankExists` | Placeholder candidate |
| `BankKeyExists` | Missing |
| `BankKeyRemove` | Placeholder candidate |
| `BankLastCreated` | Placeholder candidate |
| `BankLoad` | Placeholder candidate |
| `BankRemove` | Missing |
| `BankSave` | Placeholder candidate |
| `BankSectionExists` | Missing |
| `BankValueGetAsFlag` | Missing |
| `BankValueGetAsInt` | Missing |
| `BankValueGetAsString` | Missing |
| `BankValueGetAsText` | Missing |
| `BankValueSetFromFlag` | Placeholder candidate |
| `BankValueSetFromInt` | Placeholder candidate |
| `BankValueSetFromString` | Placeholder candidate |
| `BankValueSetFromText` | Placeholder candidate |

### Battle

| Native | Status |
|---|---|
| `BattleReportPanelGetSelectedBattleReport` | Missing |

### Camera

| Native | Status |
|---|---|
| `CameraGetTarget` | Placeholder candidate |
| `CameraInfoDefault` | Placeholder candidate |
| `CameraInfoGetTarget` | Missing |
| `CameraInfoGetValue` | Missing |
| `CameraLockInput` | Placeholder candidate |
| `CameraSetValue` | Missing |
| `CameraShakeStart` | Placeholder candidate |

### Campaign

| Native | Status |
|---|---|
| `CampaignMode` | Placeholder candidate |
| `CampaignProgressSetCampaignFinished` | Missing |
| `CampaignProgressSetImageFilePath` | Missing |
| `CampaignProgressSetText` | Missing |

### Catalog

| Native | Status |
|---|---|
| `CatalogFieldValueGet` | Placeholder candidate |

### Character

| Native | Status |
|---|---|
| `CharacterSheetPanelSetNameText` | Missing |
| `CharacterSheetPanelSetPortraitModelLink` | Missing |

### Color

| Native | Status |
|---|---|
| `ColorFromIndex` | Missing |

### Console

| Native | Status |
|---|---|
| `ConsoleCommand` | Missing |

### Conversation

| Native | Status |
|---|---|
| `ConversationDataLoadNodeState` | Missing |
| `ConversationDataLoadStateValues` | Missing |
| `ConversationDataResetNodeState` | Placeholder candidate |
| `ConversationDataResetStateValues` | Placeholder candidate |
| `ConversationDataSaveNodeState` | Placeholder candidate |
| `ConversationDataSaveStateValue` | Missing |
| `ConversationDataSaveStateValues` | Placeholder candidate |
| `ConversationDataStateAbilCmd` | Missing |
| `ConversationDataStateFixedValue` | Placeholder candidate |
| `ConversationDataStateGetValue` | Placeholder candidate |
| `ConversationDataStateIndex` | Placeholder candidate |
| `ConversationDataStateMoviePath` | Missing |
| `ConversationDataStateSetValue` | Placeholder candidate |
| `ConversationDataStateUpgrade` | Missing |
| `ConversationDataStop` | Missing |

### Data

| Native | Status |
|---|---|
| `DataTableSetString` | Placeholder candidate |
| `DataTableValueExists` | Placeholder candidate |

### Dialog

| Native | Status |
|---|---|
| `DialogControlCreate` | Missing |
| `DialogControlDestroy` | Missing |
| `DialogControlFadeTransparency` | Missing |
| `DialogControlGetHeight` | Missing |
| `DialogControlGetWidth` | Missing |
| `DialogControlLastCreated` | Missing |
| `DialogControlSetEnabled` | Missing |
| `DialogControlSetPosition` | Missing |
| `DialogControlSetPositionRelative` | Missing |
| `DialogControlSetPropertyAsBool` | Missing |
| `DialogControlSetPropertyAsColor` | Missing |
| `DialogControlSetPropertyAsInt` | Missing |
| `DialogControlSetPropertyAsString` | Missing |
| `DialogControlSetPropertyAsText` | Placeholder candidate |
| `DialogControlSetSize` | Missing |
| `DialogControlSetVisible` | Placeholder candidate |
| `DialogCreate` | Missing |
| `DialogDestroy` | Missing |
| `DialogIsVisible` | Missing |
| `DialogLastCreated` | Missing |
| `DialogSetImageVisible` | Missing |
| `DialogSetPosition` | Missing |
| `DialogSetSubtitlePositionOverride` | Missing |
| `DialogSetTransparency` | Missing |
| `DialogSetVisible` | Missing |

### Difficulty

| Native | Status |
|---|---|
| `DifficultyNameCampaign` | Placeholder candidate |

### Event

| Native | Status |
|---|---|
| `EventBattleReportPanelDifficultySelected` | Missing |
| `EventVictoryPanelDifficultySelected` | Missing |

### Game

| Native | Status |
|---|---|
| `GameCheatAllow` | Placeholder candidate |
| `GameCheatsEnabled` | Missing |
| `GameIsDebugOptionSet` | Placeholder candidate |
| `GameIsTestMap` | Placeholder candidate |
| `GameIsTransitionMap` | Placeholder candidate |
| `GameMapIsBlizzard` | Placeholder candidate |
| `GameOver` | Missing |
| `GamePauseAllCharges` | Placeholder candidate |
| `GameSaveCreate` | Missing |
| `GameSetBackground` | Placeholder candidate |
| `GameSetNextMap` | Missing |
| `GameSetSeedLocked` | Placeholder candidate |
| `GameSetSpeedLocked` | Placeholder candidate |
| `GameSetSpeedValue` | Placeholder candidate |
| `GameSetSpeedValueMinimum` | Missing |
| `GameSetTransitionMap` | Missing |
| `GameTimeOfDayPause` | Placeholder candidate |
| `GameTimeOfDaySet` | Placeholder candidate |

### Help

| Native | Status |
|---|---|
| `HelpPanelAddTip` | Placeholder candidate |
| `HelpPanelAddTutorial` | Placeholder candidate |
| `HelpPanelDisplayPage` | Placeholder candidate |
| `HelpPanelEnableTechTreeButton` | Placeholder candidate |
| `HelpPanelShowTechTreeRace` | Placeholder candidate |

### Make

| Native | Status |
|---|---|
| `MakeMsgTextureSelectBySlot` | Missing |

### Max

| Native | Status |
|---|---|
| `MaxI` | Missing |

### Mercenary

| Native | Status |
|---|---|
| `MercenaryCreate` | Missing |
| `MercenaryGetSelected` | Missing |
| `MercenaryLastCreated` | Missing |
| `MercenaryPurchase` | Missing |
| `MercenarySetCost` | Missing |
| `MercenarySetDescriptionText` | Missing |
| `MercenarySetImageFilePath` | Missing |
| `MercenarySetModelLink` | Missing |
| `MercenarySetScenePath` | Missing |
| `MercenarySetSpecialText` | Missing |
| `MercenarySetState` | Missing |
| `MercenarySetTitleText` | Missing |
| `MercenarySetUnitText` | Missing |

### Min

| Native | Status |
|---|---|
| `MinI` | Missing |

### Minimap

| Native | Status |
|---|---|
| `MinimapPing` | Placeholder candidate |

### Mod

| Native | Status |
|---|---|
| `ModI` | Missing |

### Movie

| Native | Status |
|---|---|
| `MovieStartRecording` | Missing |
| `MovieStopRecording` | Missing |

### Perf

| Native | Status |
|---|---|
| `PerfTestGetFPS` | Missing |
| `PerfTestStart` | Missing |
| `PerfTestStop` | Missing |

### Ping

| Native | Status |
|---|---|
| `PingCreate` | Placeholder candidate |
| `PingDestroy` | Placeholder candidate |
| `PingLastCreated` | Placeholder candidate |
| `PingSetScale` | Placeholder candidate |
| `PingSetTooltip` | Placeholder candidate |

### Player

| Native | Status |
|---|---|
| `PlayerGetColorIndex` | Missing |
| `PlayerName` | Missing |
| `PlayerPauseAllCharges` | Placeholder candidate |
| `PlayerPauseAllCooldowns` | Placeholder candidate |
| `PlayerScoreValueEnableAll` | Placeholder candidate |
| `PlayerStatus` | Missing |

### Portrait

| Native | Status |
|---|---|
| `PortraitCreate` | Missing |
| `PortraitLastCreated` | Missing |
| `PortraitSetBorderVisible` | Missing |
| `PortraitSetFullscreen` | Missing |
| `PortraitSetVisible` | Missing |
| `PortraitUseTransition` | Missing |

### Preload

| Native | Status |
|---|---|
| `PreloadObject` | Placeholder candidate |

### Purchase

| Native | Status |
|---|---|
| `PurchaseCategoryCreate` | Missing |
| `PurchaseCategoryLastCreated` | Missing |
| `PurchaseCategorySetNameText` | Missing |
| `PurchaseCategorySetState` | Missing |
| `PurchaseGetSelectedPurchaseCategory` | Missing |
| `PurchaseGetSelectedPurchaseItem` | Missing |
| `PurchaseGroupCreate` | Missing |
| `PurchaseGroupLastCreated` | Missing |
| `PurchaseGroupSetIconFilePath` | Missing |
| `PurchaseGroupSetNameText` | Missing |
| `PurchaseGroupSetSlot` | Missing |
| `PurchaseGroupSetState` | Missing |
| `PurchaseGroupSetUnitLink` | Missing |
| `PurchaseItemCreate` | Missing |
| `PurchaseItemLastCreated` | Missing |
| `PurchaseItemPurchase` | Missing |
| `PurchaseItemSetCost` | Missing |
| `PurchaseItemSetDescriptionText` | Missing |
| `PurchaseItemSetIconFilePath` | Missing |
| `PurchaseItemSetMovieFilePath` | Missing |
| `PurchaseItemSetNameText` | Missing |
| `PurchaseItemSetState` | Missing |
| `PurchaseItemSetTooltipText` | Missing |
| `PurchaseSetSelectedPurchaseCategory` | Missing |

### Region

| Native | Status |
|---|---|
| `RegionEntireMap` | Placeholder candidate |
| `RegionFromId` | Placeholder candidate |
| `RegionPlayableMap` | Placeholder candidate |
| `RegionRandomPoint` | Placeholder candidate |

### Research

| Native | Status |
|---|---|
| `ResearchCategoryCreate` | Missing |
| `ResearchCategoryLastCreated` | Missing |
| `ResearchCategorySetCurrentLevel` | Missing |
| `ResearchCategorySetLastLevel` | Missing |
| `ResearchCategorySetNameText` | Missing |
| `ResearchItemCreate` | Missing |
| `ResearchItemGetSelected` | Missing |
| `ResearchItemLastCreated` | Missing |
| `ResearchItemPurchase` | Missing |
| `ResearchItemSetConfirmationText` | Missing |
| `ResearchItemSetDescriptionText` | Missing |
| `ResearchItemSetIconFilePath` | Missing |
| `ResearchItemSetMovieFilePath` | Missing |
| `ResearchItemSetNameText` | Missing |
| `ResearchItemSetState` | Missing |
| `ResearchItemSetTooltipText` | Missing |
| `ResearchTierCreate` | Missing |
| `ResearchTierLastCreated` | Missing |
| `ResearchTierSetMaxPurchasesAllowed` | Missing |
| `ResearchTierSetRequiredLevel` | Missing |

### Set

| Native | Status |
|---|---|
| `SetNextMissionDifficulty` | Missing |

### Sound

| Native | Status |
|---|---|
| `SoundChannelSetVolume` | Placeholder candidate |
| `SoundLastPlayed` | Missing |
| `SoundStop` | Placeholder candidate |
| `SoundStopAllTriggerSounds` | Missing |

### Soundtrack

| Native | Status |
|---|---|
| `SoundtrackDefault` | Placeholder candidate |
| `SoundtrackPause` | Placeholder candidate |
| `SoundtrackPlay` | Placeholder candidate |
| `SoundtrackStop` | Missing |

### String

| Native | Status |
|---|---|
| `StringLength` | Missing |
| `StringToFixed` | Missing |

### Tech

| Native | Status |
|---|---|
| `TechTreeAbilityAllow` | Placeholder candidate |
| `TechTreeAbilityIsAllowed` | Placeholder candidate |
| `TechTreeRestrictionsEnable` | Placeholder candidate |
| `TechTreeUnitAllow` | Missing |
| `TechTreeUnitHelp` | Placeholder candidate |
| `TechTreeUnitHelpDefault` | Placeholder candidate |
| `TechTreeUpgradeAddLevel` | Placeholder candidate |
| `TechTreeUpgradeAllow` | Missing |
| `TechTreeUpgradeCount` | Placeholder candidate |

### Text

| Native | Status |
|---|---|
| `TextTagAttachToUnit` | Missing |
| `TextTagCreate` | Missing |
| `TextTagDestroy` | Missing |
| `TextTagLastCreated` | Missing |
| `TextTagSetAlignment` | Missing |
| `TextTagSetBackgroundBorderSize` | Missing |
| `TextTagSetBackgroundImage` | Missing |
| `TextTagSetColor` | Missing |
| `TextTagSetMaxSize` | Missing |
| `TextTagSetTextShadow` | Missing |
| `TextTagSetTime` | Missing |
| `TextTagShow` | Missing |
| `TextTagShowBackground` | Missing |
| `TextWithColor` | Missing |

### Timer

| Native | Status |
|---|---|
| `TimerGetElapsed` | Missing |

### Transmission

| Native | Status |
|---|---|
| `TransmissionClear` | Placeholder candidate |
| `TransmissionClearAll` | Placeholder candidate |
| `TransmissionLastSent` | Placeholder candidate |
| `TransmissionSetOption` | Placeholder candidate |
| `TransmissionSource` | Placeholder candidate |
| `TransmissionSourceFromModel` | Placeholder candidate |
| `TransmissionSourceFromMovie` | Missing |
| `TransmissionSourceFromUnit` | Placeholder candidate |

### Trigger

| Native | Status |
|---|---|
| `TriggerAddEventBattleReportPanelExit` | Missing |
| `TriggerAddEventBattleReportPanelPlayMission` | Missing |
| `TriggerAddEventBattleReportPanelPlayScene` | Missing |
| `TriggerAddEventMercenaryPanelExit` | Missing |
| `TriggerAddEventMercenaryPanelPurchase` | Missing |
| `TriggerAddEventMercenaryPanelSelectionChanged` | Missing |
| `TriggerAddEventResearchPanelExit` | Missing |
| `TriggerAddEventResearchPanelPurchase` | Missing |
| `TriggerAddEventVictoryPanelExit` | Missing |
| `TriggerAddEventVictoryPanelPlayMissionAgain` | Missing |
| `TriggerDebugOutput` | Placeholder candidate |
| `TriggerQueueClear` | Placeholder candidate |
| `TriggerQueueEnter` | Placeholder candidate |
| `TriggerQueueExit` | Placeholder candidate |
| `TriggerQueueIsEmpty` | Placeholder candidate |
| `TriggerQueuePause` | Placeholder candidate |
| `TriggerSkippableBegin` | Placeholder candidate |
| `TriggerStop` | Placeholder candidate |

### UI

| Native | Status |
|---|---|
| `UIAlertPoint` | Placeholder candidate |
| `UIAlertUnit` | Placeholder candidate |
| `UIClearMessages` | Placeholder candidate |
| `UIDisplayMessage` | Missing |
| `UIFlyerHelperClearOverride` | Placeholder candidate |
| `UIFlyerHelperOverride` | Placeholder candidate |
| `UIFrameVisible` | Placeholder candidate |
| `UISetCursorVisible` | Placeholder candidate |
| `UISetFrameVisible` | Placeholder candidate |
| `UISetGameMenuItemVisible` | Placeholder candidate |
| `UISetMode` | Placeholder candidate |
| `UISetNextLoadingScreen` | Missing |
| `UISetNextLoadingScreenImageScale` | Missing |
| `UISetNextLoadingScreenTextPosition` | Missing |
| `UISetRestartLoadingScreen` | Placeholder candidate |
| `UISetWorldVisible` | Missing |

### Unit

| Native | Status |
|---|---|
| `UnitBehaviorAdd` | Placeholder candidate |
| `UnitBehaviorAddPlayer` | Missing |
| `UnitBehaviorRemove` | Placeholder candidate |
| `UnitBehaviorRemovePlayer` | Missing |
| `UnitCargoLastCreatedGroup` | Placeholder candidate |
| `UnitCargoValue` | Missing |
| `UnitClearSelection` | Placeholder candidate |
| `UnitFilter` | Placeholder candidate |
| `UnitFilterMatch` | Placeholder candidate |
| `UnitGroup` | Placeholder candidate |
| `UnitGroupFilter` | Placeholder candidate |
| `UnitGroupSelect` | Missing |
| `UnitGroupSelected` | Missing |
| `UnitSetInfoText` | Placeholder candidate |
| `UnitSetScale` | Placeholder candidate |
| `UnitSetTeamColorIndex` | Placeholder candidate |
| `UnitTypeFromString` | Placeholder candidate |
| `UnitTypeGetName` | Placeholder candidate |

### Victory

| Native | Status |
|---|---|
| `VictoryPanelAddAchievement` | Placeholder candidate |
| `VictoryPanelAddCustomStatisticLine` | Placeholder candidate |
| `VictoryPanelAddTrackedStatistic` | Placeholder candidate |
| `VictoryPanelSetAchievementsTitle` | Missing |
| `VictoryPanelSetBackgroundFilePath` | Missing |
| `VictoryPanelSetMissionText` | Missing |
| `VictoryPanelSetMissionTimeText` | Missing |
| `VictoryPanelSetMissionTimeTitle` | Missing |
| `VictoryPanelSetMissionTitle` | Missing |
| `VictoryPanelSetRewardCredits` | Missing |
| `VictoryPanelSetRewardTitle` | Missing |
| `VictoryPanelSetStatisticsTitle` | Missing |
| `VictoryPanelSetSummaryBackgroundFilePath` | Missing |
| `VictoryPanelSetVictoryText` | Missing |

### Vis

| Native | Status |
|---|---|
| `VisEnable` | Placeholder candidate |
| `VisExploreArea` | Placeholder candidate |
| `VisRevealArea` | Placeholder candidate |
| `VisRevealerCreate` | Placeholder candidate |
| `VisRevealerDestroy` | Placeholder candidate |
| `VisRevealerEnable` | Missing |
| `VisRevealerLastCreated` | Placeholder candidate |
