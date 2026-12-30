# Galaxy Native Coverage and Implementation Priorities

Current static coverage is from retail build 5.0.17.98310. The frozen report is `build/reports/sc2-retail-98310/galaxy-followup/wave4-coverage.json`. Across 115 maps it finds 1,331 unique reachable native declarations. 755 have host registrations, including 84 heuristic placeholder candidates. 576 have no host binding. Across all retail Galaxy files, 2,639 distinct native names are declared. 1,124 are registered and 1,515 are unregistered. No includes remain unresolved. Registration does not prove correct ABI or behavior. See [Galaxy scripting](galaxy-scripting.md) for runtime evidence and [presentation state](galaxy-presentation.md) for UI behavior.

The unit selection, cargo and order queries, AI option, team color, plane, ability, weapon, behavior, cooldown, and charge natives are registered and retain their current documented behavior; see [Unit state](galaxy-scripting.md#unit-state). `GameCheatsEnabled`, `TextExpressionSetToken`/`TextExpressionAssemble`, `PlayerGroupNextPlayer`, and `UnitEventSetNullVariableInvalid` are also registered.

## Current Retail 5.0.17.98310 Static Inventory

A read-only audit resolves profile libraries recursively from CASC and analyzes each map independently. TriggerLib include resolution uses full case-insensitive paths and the profile package order; Nova maps use the Void campaign dependencies plus Nova assets. The table reports the unique union of reachable native names per profile. “Registered” includes heuristic placeholder candidates. “Unregistered” means there is no host binding. Candidate counts are a subset of registered names.

| Profile | Maps | Reachable native names | Registered | Candidate | Unregistered |
|---|---:|---:|---:|---:|---:|---:|
| Liberty | 41 | 953 | 572 | 81 | 381 |
| Swarm | 38 | 899 | 582 | 67 | 317 |
| Void | 26 | 974 | 625 | 69 | 349 |
| Nova | 10 | 858 | 562 | 59 | 296 |

Profile rows overlap, so their totals do not add to the all-map union. The host table contains 1,135 entries, including game-specific names that are not retail declarations. The retail-source union has 1124 registered names, 111 of which match the candidate heuristic; 1515 declarations have no host registration. The `game_data_all_natives_direct` count is zero because that file does not directly declare natives.

Galaxy record declarations use typed, sparse instances; member and array selectors resolve to the same cells for assignment and live unit references. Invalid members, missing indices, and indices outside declared bounds are rejected. The existing JASS snapshot format does not encode typed record fields, so snapshots containing records fail explicitly. Scripted region visibility is consumed by `VisIsVisibleForPlayer`: mask and fog toggles, player-scoped revealers, expiring or permanent area reveals, explored areas, and region updates are implemented. Cliff-checked visibility requires active authored map cliff-level data. This does not provide unit sight simulation, renderer-wide fog replication, or a client visibility texture.

The audit also inventories 47 unit properties, 40 unit states, 3 height selectors, 97 unit flags, and 13 ordinary unit attributes plus the defined `c_unitAttributeNone = -1` and `c_unitAttributeShielded = -2` exceptions. Signed values and declaration comments are retained. The API method lists are lexical candidates. The opt-in ABI report retains return type, parameter order and names, declaration count and source, registration state, resolved host symbol, registration file, and implementation file when uniquely resolved. These are static findings, not proof of runtime semantics.

The family table and grouped name lists in the following coverage section are generated from the frozen report, without re-reading the live host registry. The family groups describe native API prefixes, with AI/UI kept together and math functions grouped under Math. Regenerate the family section with:

```sh
python3 -B tools/sc2_galaxy_map_audit.py \
  --summary-from-json build/reports/sc2-retail-98310/galaxy-followup/wave4-coverage.json \
  --summary-output build/reports/sc2-retail-98310/galaxy-followup/wave4-family-summary.md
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

- **Unregistered**: a reachable retail native declaration has no matching host binding. The report's per-map `missing_declared_natives` field records these names.
- **Placeholder candidate**: the registered C function matches the tool's simple constant-return/no-op pattern. Read its contract to
  distinguish an incomplete stub from a legitimate constant. Other stub shapes and partial functions are not necessarily detected.
- Audit roots are `InitMap` and every literal `TriggerCreate("callback")` in the supplied sources, including library callbacks.
  Both sides of every conditional are followed; this is not a runtime trace, a map-only call list, or proof that all roots register today.
- The regex-based tool does not preprocess includes, discover arbitrary computed callback names, validate signatures, or prove native
  semantics. Supply all three libraries. It does not count uncalled global initializer expressions as independent roots.
- A successful intro covers only one route through these scripts. A native present in the table can still have the wrong ABI or
  insufficient state behavior; `ActorCreate` demonstrated this directly.

The audit treats each reachable native name once across map reports. An unregistered name has no matching host binding for that reachable native declaration. The counts and family grouping do not prove complete campaign conformance.

The generated audit JSON contains the opt-in `signature_inventory` and `engine_field_model`. Registration states distinguish `missing`, `registered`, and `placeholder_candidate`; placeholder detection is syntactic evidence only. Host locations identify the implementation file and symbol, without claiming semantic completeness. The selector model preserves numeric values and possible ambiguity instead of fabricating engine fields. No retail source exports belong in the repository.

To create a fresh audit from source roots, use the same staged input and write to a new report path:

```sh
python3 -B tools/sc2_galaxy_map_audit.py \
  --maps-root build/reports/sc2-retail-98310/galaxy-followup/retail-source/galaxy \
  --galaxy-root build/reports/sc2-retail-98310/galaxy-followup/retail-source/galaxy \
  --output build/reports/sc2-retail-98310/galaxy-followup/current-coverage.json \
  --summary-output build/reports/sc2-retail-98310/galaxy-followup/current-family-summary.md
```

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

## Current Reachable Native Coverage

The static union covers 115 maps and 1331 unique reachable declarations. 755 have host registrations, including 84 heuristic candidates. 576 have no host binding. Across all retail Galaxy sources there are 2639 unique declarations; 1124 names are registered and 1515 are unregistered. Registration does not establish signature or behavioral support.

| Family | Reachable | Registered | Candidate | Unregistered |
|---|---:|---:|---:|---:|
| AI | 103 | 3 | 1 | 100 |
| Ability | 2 | 2 | 0 | 0 |
| Achievement | 5 | 4 | 4 | 1 |
| Achievements | 2 | 1 | 1 | 1 |
| Actor | 23 | 10 | 3 | 13 |
| Anim | 5 | 0 | 0 | 5 |
| Bank | 23 | 23 | 0 | 0 |
| Battle | 19 | 0 | 0 | 19 |
| Board | 18 | 0 | 0 | 18 |
| Bool | 1 | 1 | 0 | 0 |
| Camera | 27 | 9 | 4 | 18 |
| Campaign | 9 | 8 | 0 | 1 |
| Catalog | 13 | 13 | 0 | 0 |
| Character | 2 | 0 | 0 | 2 |
| Cinematic | 3 | 3 | 1 | 0 |
| Cliff | 1 | 1 | 0 | 0 |
| Color | 5 | 4 | 0 | 1 |
| Console | 1 | 0 | 0 | 1 |
| Conversation | 33 | 20 | 0 | 13 |
| Creep | 3 | 0 | 0 | 3 |
| Current | 1 | 1 | 0 | 0 |
| Cutscene | 10 | 0 | 0 | 10 |
| Data | 24 | 24 | 0 | 0 |
| Date | 2 | 2 | 0 | 0 |
| Dialog | 65 | 45 | 0 | 20 |
| Difficulty | 3 | 2 | 2 | 1 |
| Doodad | 1 | 1 | 0 | 0 |
| Environment | 1 | 0 | 0 | 1 |
| Event | 60 | 50 | 0 | 10 |
| Fixed | 3 | 3 | 0 | 0 |
| Fog | 10 | 0 | 0 | 10 |
| Format | 2 | 2 | 0 | 0 |
| Game | 38 | 29 | 4 | 9 |
| Help | 10 | 5 | 5 | 5 |
| Int | 8 | 8 | 0 | 0 |
| Make | 3 | 0 | 0 | 3 |
| Math | 19 | 18 | 0 | 1 |
| Mercenary | 13 | 0 | 0 | 13 |
| Minimap | 1 | 1 | 1 | 0 |
| Mod | 2 | 2 | 0 | 0 |
| Movie | 3 | 0 | 0 | 3 |
| Objective | 16 | 8 | 0 | 8 |
| Order | 13 | 9 | 0 | 4 |
| Path | 8 | 0 | 0 | 8 |
| Pathing | 1 | 0 | 0 | 1 |
| Perf | 3 | 0 | 0 | 3 |
| Ping | 19 | 5 | 5 | 14 |
| Planet | 41 | 0 | 0 | 41 |
| Player | 47 | 40 | 8 | 7 |
| Point | 18 | 14 | 0 | 4 |
| Portrait | 22 | 0 | 0 | 22 |
| Power | 2 | 0 | 0 | 2 |
| Preload | 8 | 7 | 7 | 1 |
| Purchase | 24 | 0 | 0 | 24 |
| Random | 2 | 2 | 0 | 0 |
| Region | 17 | 17 | 0 | 0 |
| Research | 20 | 0 | 0 | 20 |
| Restart | 1 | 0 | 0 | 1 |
| Round | 1 | 1 | 0 | 0 |
| Set | 1 | 0 | 0 | 1 |
| Sound | 24 | 7 | 4 | 17 |
| Soundtrack | 7 | 3 | 3 | 4 |
| Story | 3 | 1 | 0 | 2 |
| String | 13 | 12 | 0 | 1 |
| Tech | 14 | 14 | 0 | 0 |
| Terrain | 1 | 0 | 0 | 1 |
| Text | 28 | 26 | 0 | 2 |
| Texture | 2 | 0 | 0 | 2 |
| Timer | 22 | 9 | 0 | 13 |
| Tip | 1 | 0 | 0 | 1 |
| Transmission | 14 | 8 | 7 | 6 |
| Trigger | 104 | 104 | 0 | 0 |
| UI | 46 | 19 | 8 | 27 |
| Unit | 151 | 112 | 13 | 39 |
| User | 28 | 28 | 0 | 0 |
| Victory | 14 | 3 | 3 | 11 |
| Vis | 12 | 9 | 0 | 3 |
| Wait | 2 | 1 | 0 | 1 |
| Water | 2 | 0 | 0 | 2 |
| Wave | 1 | 0 | 0 | 1 |
| World | 1 | 1 | 0 | 0 |

### Reachable names with no host binding

<details markdown="1">
<summary>576 names, grouped by API family</summary>

- **AI:** `AIAddBully`, `AIAddHealer`, `AIAttackWaveAddEscortType`, `AIAttackWaveAddEscortUnit`, `AIAttackWaveAddUnits`, `AIAttackWaveAddWaypoint`, `AIAttackWaveCancel`, `AIAttackWaveClearWaypoints`, `AIAttackWaveSend`, `AIAttackWaveSetGatherEarlyNoReplace`, `AIAttackWaveSetGatherPoint`, `AIAttackWaveSetTargetEscort`, `AIAttackWaveSetTargetEscortNL`, `AIAttackWaveSetTargetPatrol`, `AIAttackWaveSetTargetPlayer`, `AIAttackWaveSetTargetPoint`, `AIAttackWaveSetTargetRegion`, `AIAttackWaveSetTargetUnit`, `AIAttackWaveSetTargetUnitGroup`, `AIAttackWaveSetTargetUnitPoint`, `AIAttackWaveUseGroup`, `AIAttackWaveUseUnit`, `AIBestTargetPoint`, `AICast`, `AIClearAllBullies`, `AICombatDiffFlagCatSortBuildingsPrio`, `AICombatDiffFlagCatSpecialHighPrio`, `AICombatDiffFlagCatSplashHighPrio`, `AICombatDiffFlagCatTimedLowPrio`, `AICombatDiffFlagCatWorkersNormalPrio`, `AICombatDiffFlagTieBreakBonusDamage`, `AICombatDiffFlagTieBreakDetector`, `AICombatDiffFlagTieBreakHealers`, `AICombatDiffFlagTieBreakInjured`, `AICombatDiffFlagTieBreakLowHP`, `AICombatDiffFlagTieBreakRange`, `AIControlWantsToMove`, `AIDeclareTown`, `AIDefenseThreat`, `AIGetAllEscortsGroup`, `AIGetCurPeonCount`, `AIGetFlag`, `AIGetGatherLocation`, `AIGetMaxPeonCount`, `AIGetNextUnusedTownSlot`, `AIGetUnitsInWavesWithTarget`, `AIGivingUp`, `AIGoodGame`, `AIHarvestRate`, `AIInitCampaignHarvest`, `AIInitCampaignTowns`, `AIIsCampaign`, `AIIsNotUsableInWaves`, `AIIsScriptControlled`, `AILastAttack`, `AILastAttacker`, `AINearestTownBullyRebuild`, `AINearestTownLimitWaveGather`, `AIRandomSpawnPoint`, `AIRemoveGroupFromAnyWaves`, `AIRemoveGroupFromAnyWavesAndSetHome`, `AIRemoveUnitFromAnyWaves`, `AIRemoveUnitFromAnyWavesAndSetHome`, `AIReqAddSpecialMaker`, `AIReqCountAsBuiltObject`, `AIResetBullyRebuildCountsInRegion`, `AISetAPM`, `AISetBullyAttackWavePercent`, `AISetBullyRebuildDelay`, `AISetDefenseRadii`, `AISetDifficulty`, `AISetGroupNotUsableInWaves`, `AISetGroupScriptControlled`, `AISetGroupSuicide`, `AISetMainTown`, `AISetMaxBestAttackersLimit`, `AISetNumScouts`, `AISetSpawnerTargettingDelay`, `AISetUnitForceMover`, `AISetUnitScriptControlled`, `AISetUnitSuicide`, `AIStart`, `AITechCountFixupEither`, `AITechCountFixupInOrder`, `AITechCountFixupSingle`, `AIToggleBulliesInRegion`, `AITransportDisableAutoPickup`, `AITransportIgnore`, `AITransportSetPanic`, `AITransportSetReturn`, `AIUnitGetWave`, `AIWaveDelete`, `AIWaveEvalRatio`, `AIWaveGet`, `AIWaveGetTimeInCombat`, `AIWaveGetTimeSinceCombat`, `AIWaveGetUnits`, `AIWaveState`, `AIWaveTargetPoint`, `AIWaveUnitCount`
- **Achievement:** `AchievementTermQuantityAdd`
- **Achievements:** `AchievementsDisabled`
- **Actor:** `ActorFromActor`, `ActorFromDialogControl`, `ActorFromDoodad`, `ActorFromPortrait`, `ActorLookAtStart`, `ActorLookAtStop`, `ActorLookAtTypeStart`, `ActorLookAtTypeStop`, `ActorScopeCreate`, `ActorScopeSend`, `ActorSendTo`, `ActorTextureGroupApplyGlobal`, `ActorWorldParticleFXDestroy`
- **Anim:** `AnimLengthQueryByName`, `AnimLengthQueryLastCreated`, `AnimLengthQueryWait`, `AnimLengthRemainingSync`, `AnimWait`
- **Battle:** `BattleReportAddAchievement`, `BattleReportCreate`, `BattleReportGetDialogControl`, `BattleReportLastCreated`, `BattleReportPanelGetSelectedBattleReport`, `BattleReportPanelSetSelectedBattleReport`, `BattleReportSetBonusText`, `BattleReportSetBonusTitle`, `BattleReportSetButtonImage`, `BattleReportSetDifficultyLevelBestTimeText`, `BattleReportSetDifficultyLevelCompleted`, `BattleReportSetMissionImage`, `BattleReportSetMissionText`, `BattleReportSetPriority`, `BattleReportSetResearchText`, `BattleReportSetResearchTitle`, `BattleReportSetSceneImage`, `BattleReportSetSceneText`, `BattleReportSetShownInMissionTotal`
- **Board:** `BoardCreate`, `BoardDestroy`, `BoardItemSetAlignment`, `BoardItemSetFontSize`, `BoardItemSetIcon`, `BoardItemSetProgressColor`, `BoardItemSetProgressRange`, `BoardItemSetProgressShow`, `BoardItemSetProgressValue`, `BoardItemSetText`, `BoardItemSetTextColor`, `BoardLastCreated`, `BoardMinimizeShow`, `BoardRowSetGroup`, `BoardSetColumnWidth`, `BoardSetGroupCount`, `BoardSetState`, `BoardShowAll`
- **Camera:** `CameraFollowUnitGroup`, `CameraForceFollowUnitGroup`, `CameraGetDistance`, `CameraGetPitch`, `CameraInfoGetTarget`, `CameraInfoGetValue`, `CameraInfoSetTarget`, `CameraInfoSetValue`, `CameraLookAt`, `CameraSetBounds`, `CameraSetChannel`, `CameraSetData`, `CameraSetValue`, `CameraSetVerticalFieldOfView`, `CameraShake`, `CameraShakeStop`, `CameraUseHeightSmoothing`, `CameraUseModel`
- **Campaign:** `CampaignInitAI`
- **Character:** `CharacterSheetPanelSetNameText`, `CharacterSheetPanelSetPortraitModelLink`
- **Color:** `ColorFromIndex`
- **Console:** `ConsoleCommand`
- **Conversation:** `ConversationDataActiveCamera`, `ConversationDataActiveSound`, `ConversationDataCanRun`, `ConversationDataGetSound`, `ConversationDataGetSpeaker`, `ConversationDataPreloadLines`, `ConversationDataRegisterCamera`, `ConversationDataRegisterPortrait`, `ConversationDataRegisterUnit`, `ConversationDataRun`, `ConversationDataSimulateRun`, `ConversationDataStop`, `ConversationDataWasSkipped`
- **Creep:** `CreepIsPresent`, `CreepModify`, `CreepSetSpeed`
- **Cutscene:** `CutsceneCreateNew`, `CutsceneGetTriggerControl`, `CutsceneGoToBookmark`, `CutsceneLastCreated`, `CutscenePause`, `CutscenePlay`, `CutscenePlayCutsceneRangeOverTime`, `CutsceneSetGlobalFilter`, `CutsceneSetTime`, `CutsceneStop`
- **Dialog:** `DialogClearSubtitlePositionOverride`, `DialogClearSubtitlePositionOverrideControl`, `DialogControlCreateFromTemplate`, `DialogControlCreateInPanelFromTemplate`, `DialogControlHookup`, `DialogControlHookupUnitStatus`, `DialogControlInvokeAsString`, `DialogControlInvokeAsText`, `DialogControlSendAnimationEvent`, `DialogControlSetAnimationState`, `DialogControlSetAnimationTime`, `DialogControlSetFullDialog`, `DialogControlSetPropertyAsUnit`, `DialogControlSetPropertyAsUnitGroup`, `DialogSetFullscreen`, `DialogSetPositionRelativeToUnit`, `DialogSetPositionRelativeToUnitWithAnchor`, `DialogSetRenderPriority`, `DialogSetSubtitlePositionOverride`, `DialogSetSubtitlePositionOverrideControl`
- **Difficulty:** `DifficultyAPM`
- **Environment:** `EnvironmentShow`
- **Event:** `EventGameUser`, `EventPlayerEffectUsedPoint`, `EventPlayerEffectUsedUnit`, `EventPlayerEffectUsedUnitOwner`, `EventPlayerWave`, `EventUnitHealLaunchPlayer`, `EventUnitHealLaunchUnit`, `EventUnitProperty`, `EventUnitPropertyChangeFixed`, `EventUnitRangeUnit`
- **Fog:** `FogSetColor`, `FogSetColorOverTime`, `FogSetDensity`, `FogSetDensityOverTime`, `FogSetDisableAtUltra`, `FogSetEnabled`, `FogSetFallOff`, `FogSetFallOffOverTime`, `FogSetStartHeight`, `FogSetStartHeightOverTime`
- **Game:** `GameDestroyEffects`, `GameOver`, `GamePauseAllCooldowns`, `GameSaveCreate`, `GameSetNextCampaignIndex`, `GameSetNextMap`, `GameSetToDLighting`, `GameSetTransitionMap`, `GameUserName`
- **Help:** `HelpPanelAddHint`, `HelpPanelDestroyAllTips`, `HelpPanelEnableTechGlossaryButton`, `HelpPanelLastCreatedHelpItem`, `HelpPanelSetHelpItemDarkenedWhenViewed`
- **Make:** `MakeMsgTextureSelectBySlot`, `MakeMsgTextureVideoPlay`, `MakeMsgTextureVideoStop`
- **Math:** `MidPoint`
- **Mercenary:** `MercenaryCreate`, `MercenaryGetSelected`, `MercenaryLastCreated`, `MercenaryPurchase`, `MercenarySetCost`, `MercenarySetDescriptionText`, `MercenarySetImageFilePath`, `MercenarySetModelLink`, `MercenarySetScenePath`, `MercenarySetSpecialText`, `MercenarySetState`, `MercenarySetTitleText`, `MercenarySetUnitText`
- **Movie:** `MovieAddSubTitleText`, `MovieStartRecording`, `MovieStopRecording`
- **Objective:** `ObjectiveDestroyAll`, `ObjectiveSetAfter`, `ObjectiveSetBefore`, `ObjectiveSetDescription`, `ObjectiveSetLast`, `ObjectiveSetPriority`, `ObjectiveShow`, `ObjectiveVisible`
- **Order:** `OrderSetAutoCast`, `OrderSetTargetItem`, `OrderTargetingRelativePoint`, `OrderTargetingUnitGroup`
- **Path:** `PathAddWayPoint`, `PathClearWayPoints`, `PathCreateForUnit`, `PathDestroy`, `PathLastCreated`, `PathSetColor`, `PathSetDestinationPoint`, `PathSetVisible`
- **Pathing:** `PathingType`
- **Perf:** `PerfTestGetFPS`, `PerfTestStart`, `PerfTestStop`
- **Ping:** `PingCreateWithPlayerId`, `PingDestroyAll`, `PingGetColor`, `PingGetDuration`, `PingGetPosition`, `PingIsVisible`, `PingSetColor`, `PingSetModel`, `PingSetPosition`, `PingSetRotation`, `PingSetUnit`, `PingSetUseUnitTeamColor`, `PingSetUseUnitVisibility`, `PingSetVisible`
- **Planet:** `PlanetClearSelected`, `PlanetCreate`, `PlanetDestroyAll`, `PlanetGetSelected`, `PlanetLastCreated`, `PlanetPanelGetContactButtonState`, `PlanetPanelSetBackButtonEnabled`, `PlanetPanelSetBackButtonShortcut`, `PlanetPanelSetBackButtonText`, `PlanetPanelSetBackButtonTooltip`, `PlanetPanelSetBackgroundImage`, `PlanetPanelSetContactButtonState`, `PlanetPanelSetDismissButtonEnabled`, `PlanetSetBackgroundModelLink`, `PlanetSetBonusText`, `PlanetSetBonusTitle`, `PlanetSetContactActorLink`, `PlanetSetContactModelLink`, `PlanetSetContactName`, `PlanetSetContactTitle`, `PlanetSetContactTooltipText`, `PlanetSetMissionName`, `PlanetSetMissionTitle`, `PlanetSetPlanetModelLink`, `PlanetSetPlanetName`, `PlanetSetPlanetText`, `PlanetSetPrimaryObjectiveText`, `PlanetSetPrimaryObjectiveTitle`, `PlanetSetResearchText`, `PlanetSetResearchTitle`, `PlanetSetRewardText`, `PlanetSetRewardTitle`, `PlanetSetSecondaryObjectiveTitle`, `PlanetSetSelected`, `PlanetSetState`, `PlanetSetTechnologyName`, `PlanetSetTechnologyText`, `PlanetSetTechnologyTitle`, `PlanetSetTechnologyTooltipText`, `PlanetSetTechnologyUnitLink`, `PlanetSetTooltipText`
- **Player:** `PlayerApplySkin`, `PlayerColorName`, `PlayerHasLicense`, `PlayerName`, `PlayerRace`, `PlayerSetRace`, `PlayerStartLocation`
- **Point:** `PointFromName`, `PointPathingCost`, `PointPathingIsConnected`, `PointPathingPassable`
- **Portrait:** `PortraitCreate`, `PortraitDestroy`, `PortraitForceTransition`, `PortraitGetPlanetPanel`, `PortraitGetTriggerControl`, `PortraitLastCreated`, `PortraitSetActor`, `PortraitSetBackgroundVisible`, `PortraitSetBorderVisible`, `PortraitSetCamera`, `PortraitSetChannel`, `PortraitSetFullscreen`, `PortraitSetLight`, `PortraitSetModel`, `PortraitSetOffscreen`, `PortraitSetPaused`, `PortraitSetPosition`, `PortraitSetTintColor`, `PortraitSetVisible`, `PortraitUseTransition`, `PortraitVisible`, `PortraitWaitForLoad`
- **Power:** `PowerIsProvidedBy`, `PowerLevel`
- **Preload:** `PreloadLayout`
- **Purchase:** `PurchaseCategoryCreate`, `PurchaseCategoryLastCreated`, `PurchaseCategorySetNameText`, `PurchaseCategorySetState`, `PurchaseGetSelectedPurchaseCategory`, `PurchaseGetSelectedPurchaseItem`, `PurchaseGroupCreate`, `PurchaseGroupLastCreated`, `PurchaseGroupSetIconFilePath`, `PurchaseGroupSetNameText`, `PurchaseGroupSetSlot`, `PurchaseGroupSetState`, `PurchaseGroupSetUnitLink`, `PurchaseItemCreate`, `PurchaseItemLastCreated`, `PurchaseItemPurchase`, `PurchaseItemSetCost`, `PurchaseItemSetDescriptionText`, `PurchaseItemSetIconFilePath`, `PurchaseItemSetMovieFilePath`, `PurchaseItemSetNameText`, `PurchaseItemSetState`, `PurchaseItemSetTooltipText`, `PurchaseSetSelectedPurchaseCategory`
- **Research:** `ResearchCategoryCreate`, `ResearchCategoryLastCreated`, `ResearchCategorySetCurrentLevel`, `ResearchCategorySetLastLevel`, `ResearchCategorySetNameText`, `ResearchItemCreate`, `ResearchItemGetSelected`, `ResearchItemLastCreated`, `ResearchItemPurchase`, `ResearchItemSetConfirmationText`, `ResearchItemSetDescriptionText`, `ResearchItemSetIconFilePath`, `ResearchItemSetMovieFilePath`, `ResearchItemSetNameText`, `ResearchItemSetState`, `ResearchItemSetTooltipText`, `ResearchTierCreate`, `ResearchTierLastCreated`, `ResearchTierSetMaxPurchasesAllowed`, `ResearchTierSetRequiredLevel`
- **Restart:** `RestartGame`
- **Set:** `SetNextMissionDifficulty`
- **Sound:** `SoundChannelDSPInsert`, `SoundChannelDSPRemove`, `SoundChannelMute`, `SoundChannelPause`, `SoundChannelStop`, `SoundLastPlayed`, `SoundLengthQuery`, `SoundLengthQueryWait`, `SoundPlayAtPointForPlayer`, `SoundPlayForPlayer`, `SoundPlayOnUnitForPlayer`, `SoundPortraitModel`, `SoundSetReverb`, `SoundSetReverbForPlayers`, `SoundSetVolume`, `SoundStopAllModelSounds`, `SoundStopAllTriggerSounds`
- **Soundtrack:** `SoundtrackSetContinuous`, `SoundtrackStop`, `SoundtrackStopCurrent`, `SoundtrackWait`
- **Story:** `StoryCreatePlanetPanel`, `StorySetChange`
- **String:** `StringToAbilCmd`
- **Terrain:** `TerrainShowRegion`
- **Text:** `TextTagAttachToUnitPoint`, `TextTagSetFogVisibility`
- **Texture:** `TextureGetSlotComponent`, `TextureGetSlotName`
- **Timer:** `TimerWindowCreate`, `TimerWindowDestroy`, `TimerWindowLastCreated`, `TimerWindowSetAnchor`, `TimerWindowSetColor`, `TimerWindowSetFixedHeight`, `TimerWindowSetFormat`, `TimerWindowSetImageType`, `TimerWindowSetProgressColor`, `TimerWindowSetStyle`, `TimerWindowSetTitle`, `TimerWindowShow`, `TimerWindowShowBorder`
- **Tip:** `TipAlertPanelClear`
- **Transmission:** `TransmissionClearGroup`, `TransmissionPlayerHasActiveTransmission`, `TransmissionSendForPlayer`, `TransmissionSourceFromMovie`, `TransmissionSourceSetPauseAllowed`, `TransmissionSourceSetStreamingAllowed`
- **UI:** `UIAlertClear`, `UIClearBattleNetButtonOffset`, `UIClearCustomMenuItemList`, `UIHideTextCrawl`, `UILaunchNydusLink`, `UISetAchievementToastStyle`, `UISetAlertTypeVisible`, `UISetButtonFaceHighlighted`, `UISetButtonHighlighted`, `UISetChallengeCompleted`, `UISetCommandDisallowedMessage`, `UISetCursorAutoHide`, `UISetCustomMenuItemText`, `UISetCustomMenuItemVisible`, `UISetGameMenuItemText`, `UISetMinimumLetterboxHeight`, `UISetNextLoadingScreen`, `UISetNextLoadingScreenImageScale`, `UISetNextLoadingScreenTextPosition`, `UISetResourceVisible`, `UISetSelectionTypeEnabled`, `UISetTargetingOrder`, `UISetWorldVisible`, `UIShowCustomDialog`, `UIShowCustomMenu`, `UIShowTextCrawl`, `UIUnitColorStyleOverride`
- **Unit:** `UnitAbilityChargeInfo`, `UnitAbilityReset`, `UnitAbilitySpend`, `UnitAbilitySpendExplicit`, `UnitBehaviorEffectUnit`, `UnitBehaviorSetDurationRemaining`, `UnitBehaviorSpawn`, `UnitCanAttackTarget`, `UnitCheckAbilCmdState`, `UnitClearCooldowns`, `UnitControlGroupAddUnit`, `UnitControlGroupClear`, `UnitCreateEffectPoint`, `UnitCreateEffectUnit`, `UnitDamage`, `UnitFlashSelection`, `UnitGetDamageTakenTime`, `UnitGetName`, `UnitGetProgressComplete`, `UnitGroupFromId`, `UnitHasBehavior2`, `UnitMagazineArm`, `UnitMoverExists`, `UnitPathableToUnit`, `UnitQueueGetProperty`, `UnitQueueItemCount`, `UnitQueueItemGet`, `UnitQueueItemTime`, `UnitQueueItemTypeCheck`, `UnitRallyPointTargetCount`, `UnitRallyPointTargetPoint`, `UnitSetInfoSubTip`, `UnitSetInfoTip`, `UnitSetProgressComplete`, `UnitStatusBarClearOverride`, `UnitStatusBarOverride`, `UnitTypeMoveBlockersFromPoint`, `UnitTypePlacementFromPoint`, `UnitValidateEffectPoint`
- **Victory:** `VictoryPanelSetAchievementsTitle`, `VictoryPanelSetBackgroundFilePath`, `VictoryPanelSetMissionText`, `VictoryPanelSetMissionTimeText`, `VictoryPanelSetMissionTimeTitle`, `VictoryPanelSetMissionTitle`, `VictoryPanelSetRewardCredits`, `VictoryPanelSetRewardTitle`, `VictoryPanelSetStatisticsTitle`, `VictoryPanelSetSummaryBackgroundFilePath`, `VictoryPanelSetVictoryText`
- **Vis:** `VisGetFoWAlpha`, `VisResetFoWAlpha`, `VisSetFoWAlpha`
- **Wait:** `WaitForCutsceneToEnd`
- **Water:** `WaterPause`, `WaterSetState`
- **Wave:** `WaveLastCreated`

</details>

### Reachable registered heuristic candidates

<details markdown="1">
<summary>84 names, grouped by API family</summary>

- **AI:** `AIDisableAllScouting`
- **Achievement:** `AchievementAward`, `AchievementPanelSetCategory`, `AchievementPanelSetVisible`, `AchievementTermQuantitySet`
- **Achievements:** `AchievementsDisable`
- **Actor:** `ActorFromScope`, `ActorRegionCreate`, `ActorRegionSend`
- **Camera:** `CameraGetTarget`, `CameraInfoDefault`, `CameraLockInput`, `CameraShakeStart`
- **Cinematic:** `CinematicOverlay`
- **Difficulty:** `DifficultyEnabled`, `DifficultyNameCampaign`
- **Game:** `GameIsDebugOptionSet`, `GamePauseAllCharges`, `GameSetBackground`, `GameSetLighting`
- **Help:** `HelpPanelAddTip`, `HelpPanelAddTutorial`, `HelpPanelDisplayPage`, `HelpPanelEnableTechTreeButton`, `HelpPanelShowTechTreeRace`
- **Minimap:** `MinimapPing`
- **Ping:** `PingCreate`, `PingDestroy`, `PingLastCreated`, `PingSetScale`, `PingSetTooltip`
- **Player:** `PlayerAddCooldown`, `PlayerCreateEffectPoint`, `PlayerCreateEffectUnit`, `PlayerPauseAllCharges`, `PlayerPauseAllCooldowns`, `PlayerScoreValueEnable`, `PlayerScoreValueEnableAll`, `PlayerScoreValueGetAsInt`
- **Preload:** `PreloadAsset`, `PreloadImage`, `PreloadModel`, `PreloadMovie`, `PreloadObject`, `PreloadScene`, `PreloadSound`
- **Sound:** `SoundChannelSetVolume`, `SoundLinkId`, `SoundPlaySceneFile`, `SoundStop`
- **Soundtrack:** `SoundtrackDefault`, `SoundtrackPause`, `SoundtrackPlay`
- **Transmission:** `TransmissionClear`, `TransmissionClearAll`, `TransmissionLastSent`, `TransmissionSetOption`, `TransmissionSource`, `TransmissionSourceFromModel`, `TransmissionSourceFromUnit`
- **UI:** `UIAlertPoint`, `UIAlertUnit`, `UIFlyerHelperClearOverride`, `UIFlyerHelperOverride`, `UISetCursorVisible`, `UISetGameMenuItemVisible`, `UISetMode`, `UISetRestartLoadingScreen`
- **Unit:** `UnitCargoLastCreatedGroup`, `UnitClearInfoText`, `UnitForceStatusBar`, `UnitGetAttachmentPoint`, `UnitLoadModel`, `UnitSetCursor`, `UnitSetInfoText`, `UnitTypeAnimationLoad`, `UnitTypeAnimationUnload`, `UnitTypeGetCost`, `UnitTypeGetName`, `UnitTypeGetProperty`, `UnitUnloadModel`
- **Victory:** `VictoryPanelAddAchievement`, `VictoryPanelAddCustomStatisticLine`, `VictoryPanelAddTrackedStatistic`

</details>
