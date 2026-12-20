# Further Reading

| Topic | File |
|-------|------|
| Game/client boundary: universal client, where logic goes, parameters vs results, camera-noise worked example | [docs/architecture/game-client-boundary.md](../docs/architecture/game-client-boundary.md) |
| Client camera samples, Euler snapshot, quat slerp | [docs/architecture/client.md](../docs/architecture/client.md) |
| SDL2 direct touch, mouse and keyboard coexistence, browser canvas gestures | [docs/architecture/touch-input.md](../docs/architecture/touch-input.md) |
| Browser Gamepad API normalization and shared SDL2 controller input bridge | [docs/platform/browser-gamepad.md](../docs/platform/browser-gamepad.md) |
| Server-selected presentation effects and generic effect contracts | [docs/architecture/server-selected-effects.md](../docs/architecture/server-selected-effects.md) |
| Environment lighting samples, day-phase stat, per-game fill hook | [docs/architecture/environment-lighting.md](../docs/architecture/environment-lighting.md) |
| Native game coordinate systems and axis migration | [AXIS.md](../AXIS.md) |
| Server-authored UI payload design, limits, diagnostics, scrollbar postmortem | [docs/architecture/ui-payloads.md](../docs/architecture/ui-payloads.md) |
| Client-managed gameplay windows, focus, z-order, dragging, modal input, text arenas | [docs/architecture/client-windows.md](../docs/architecture/client-windows.md) |
| UI canvas: window geometry, stretch/expand/centered policies, widescreen console chrome, resize settling, `ui_canvas` class command | [docs/architecture/ui-canvas.md](../docs/architecture/ui-canvas.md) |
| Web browser fullscreen and post-layout canvas resize synchronization | [docs/platform/browser-fullscreen.md](../docs/platform/browser-fullscreen.md) |
| Shared GL/ES shader generation, typed submission and lifetime | [docs/architecture/shared-shaders.md](../docs/architecture/shared-shaders.md) |
| Browser ISO 9660/Joliet sector reader, limits, test command, integration boundary | [docs/platform/browser-iso9660.md](../docs/platform/browser-iso9660.md) |
| Building, serving, importing game data, and running the experimental browser engine | [docs/platform/browser-run.md](../docs/platform/browser-run.md) |
| Browser static hosting on GitHub Pages, Service Worker isolation and example | [docs/platform/browser-github-pages.md](../docs/platform/browser-github-pages.md) |
| Diagnostic tools (mpqtool, dbctool, mdxtool, ability_audit, profiler) | [docs/diagnostic-tools.md](../docs/diagnostic-tools.md) |
| Vendored Lua 5.4 and the libxml2-free XML parser (`common/tinyxml.h`) | [docs/vendored-dependencies.md](../docs/vendored-dependencies.md) |
| UI screen authoring, FDF conventions, ConsoleUI, stb_fdf.h, `uidump`/`click` console diagnostics | [docs/ui-authoring.md](../docs/ui-authoring.md) |
| Test-suite performance measurement and parallel execution | [docs/test-performance.md](../docs/test-performance.md) |
| WC3 ground-shadow cutoffs, cliff receivers, transparent borders and framebuffer tests | [docs/games/warcraft-3/shadow-borders.md](../docs/games/warcraft-3/shadow-borders.md) |
| WoW character display, DBC/skin-section/component-texture rules | [docs/wow-character.md](../docs/wow-character.md) |
| WoW grass: active paths, wind-sway math, phase decorrelation, density formula, constants | [docs/games/world-of-warcraft/GRASS_TECH.md](../docs/games/world-of-warcraft/GRASS_TECH.md) |
| WoW magic schools, damage types, buffs/debuffs, CC, status effects | [docs/games/world-of-warcraft/magic-and-effects.md](../docs/games/world-of-warcraft/magic-and-effects.md) |
| WoW creature types, classifications, difficulty, aggro/threat; entity architecture (think-fn dispatch, spell table, spawn budget) | [docs/games/world-of-warcraft/enemies-and-creatures.md](../docs/games/world-of-warcraft/enemies-and-creatures.md) |
| WoW spawn system, WorldSafeLocs DBC, per-race selection, server→client game commands | [docs/games/world-of-warcraft/spawn-and-teleport.md](../docs/games/world-of-warcraft/spawn-and-teleport.md) |
| WoW area triggers, dungeon/instance map loading, warp command, pending teleport mechanism | [docs/games/world-of-warcraft/area-triggers.md](../docs/games/world-of-warcraft/area-triggers.md) |
| WoW first-login race cinematics, DBC chain, M2 camera playback lifecycle | [docs/games/world-of-warcraft/cinematics.md](../docs/games/world-of-warcraft/cinematics.md) |
| WoW FrameXML loading, inheritance, anchors, natural text sizing, unresolved geometry | [docs/games/world-of-warcraft/framexml-layout.md](../docs/games/world-of-warcraft/framexml-layout.md) |
| WoW quest system, server-authored dialog, AzerothCore SQL extraction, quest commands | [docs/games/world-of-warcraft/quest-ui.md](../docs/games/world-of-warcraft/quest-ui.md) |
| WoW weapons, classes, combat roles, specializations | [docs/games/world-of-warcraft/weapons-and-classes.md](../docs/games/world-of-warcraft/weapons-and-classes.md) |
| WoW gameplay features: implemented vs missing (WoWee gap analysis), loot system details | [docs/games/world-of-warcraft/gameplay-features.md](../docs/games/world-of-warcraft/gameplay-features.md) |
| Entity sound architecture | [architecture/sound.md](../architecture/sound.md) |
| WC3 retail audio admission, Ghidra/r2 setup, recovered structures and parity gaps | [docs/games/warcraft-3/audio-retail-analysis.md](../docs/games/warcraft-3/audio-retail-analysis.md) |
| WC3 background music, `Music.slk`/skin lookup, `svc_music`, optional FFmpeg streaming | [docs/games/warcraft-3/music.md](../docs/games/warcraft-3/music.md) |
| WC3 Phoenix summon, Phoenix Fire, self-damage, Egg rebirth and verification | [docs/games/warcraft-3/phoenix.md](../docs/games/warcraft-3/phoenix.md) |
| WC3 Naga Sea Witch Tornado summon, damage/slow/spin/wander and lifecycle | [docs/games/warcraft-3/tornado.md](../docs/games/warcraft-3/tornado.md) |
| WC3 MDX material filter ordering, layered composition and HumanX03Secret portal | [docs/games/warcraft-3/mdx-materials.md](../docs/games/warcraft-3/mdx-materials.md) |
| WC3 race-specific area targeting decal and transient green object preview | [docs/games/warcraft-3/area-targeting-preview.md](../docs/games/warcraft-3/area-targeting-preview.md) |
| WC3 MDX `EVTS` presentation events, `SND` sounds, `SPN` child models, `SPL`/`FPT` SplatData decals, `UBR` UberSplats, transient lifetimes | [docs/games/warcraft-3/mdx-event-objects.md](../docs/games/warcraft-3/mdx-event-objects.md) |
| WC3 custom doodad `.w3d` models, animation ownership and Rexxar Forcewall presentation | [docs/games/warcraft-3/doodad-animation.md](../docs/games/warcraft-3/doodad-animation.md) |
| WC3 data model (SLK, unit stats, combat) | [docs/wc3-data-model.md](../docs/wc3-data-model.md) |
| WC3 optional SC2API Raw agent transport, observations, actions and stepping | [docs/games/warcraft-3/sc2api-agent-interface.md](../docs/games/warcraft-3/sc2api-agent-interface.md) |
| WC3 Obsidian Statue (`Arpl`/`Arpm`) and Destroyer (`Aave`/`Afak`/`Advm`/`Aabs`): data, effects, morph and remaining parity gaps | [docs/games/warcraft-3/obsidian-statue-destroyer.md](../docs/games/warcraft-3/obsidian-statue-destroyer.md) |
| WC3 Devour (`Adev`/`ACdv`): off-world digestion, death ejection, data fields, save lifecycle and tests | [docs/games/warcraft-3/devour.md](../docs/games/warcraft-3/devour.md) |
| WC3 Mountain Giant War Club (`Agra`): tree targeting, Attack 2, 15 swings, animation, persistence and remaining retail gaps | [docs/games/warcraft-3/mountain-giant-war-club.md](../docs/games/warcraft-3/mountain-giant-war-club.md) |
| WC3 critter wandering (`Awan`): idle scheduling, Move ownership events, flee, building clearance, save fields, scheduler-path tests | [docs/games/warcraft-3/critter-ai.md](../docs/games/warcraft-3/critter-ai.md) |
| WC3 Dark Ranger Silence, Charm, Black Arrow and Life Drain: targeting, summon/attack lifecycle, authored effects and beam/audio cleanup | [docs/games/warcraft-3/dark-ranger.md](../docs/games/warcraft-3/dark-ranger.md) |
| WC3 Fan of Knives (`AEfk`) target cap, enhanced-physical damage, cast-model FX, and retail parity gaps | [docs/games/warcraft-3/fan-of-knives.md](../docs/games/warcraft-3/fan-of-knives.md) |
| WC3 Carrion Swarm / Crushing Wave finite sweep, optional missile art, damage-cap order, persistence and tests | [docs/games/warcraft-3/carrion-wave.md](../docs/games/warcraft-3/carrion-wave.md) |
| WC3 Pit Lord Howl/Cleave art, Rain of Fire waves/burns and Doom persistent damage/death summon | [docs/games/warcraft-3/pit-lord.md](../docs/games/warcraft-3/pit-lord.md) |
| WC3 Wisp Detonate point cast, area dispel/mana/summons, Blight protection and remaining parity gaps | [docs/games/warcraft-3/detonate.md](../docs/games/warcraft-3/detonate.md) |
| WC3 attack damage math, runtime modifiers, armor/type multipliers, projectile impact timing | [docs/games/warcraft-3/attack-damage.md](../docs/games/warcraft-3/attack-damage.md) |
| WC3 Spirit Walker forms, Rowt training, revival and remaining parity | [docs/games/warcraft-3/spirit-walker.md](../docs/games/warcraft-3/spirit-walker.md) |
| WC3 Beastmaster Stampede (`ANst`/`Arsp`), channelled lizard missiles, delayed blasts, save callbacks | [docs/games/warcraft-3/stampede.md](../docs/games/warcraft-3/stampede.md) |
| WC3 Pandaren Brewmaster cone ignition, Haze miss/slow, and Storm/Earth/Fire hero split lifecycle | [docs/games/warcraft-3/pandaren-brewmaster.md](../docs/games/warcraft-3/pandaren-brewmaster.md) |
| WC3 Firelord Lava Spawn replication, Incinerate autocast, Volcano rock presentation | [docs/games/warcraft-3/firelord.md](../docs/games/warcraft-3/firelord.md) |
| WC3 Goblin Alchemist Healing Spray bottles, Chemical Rage forms, Acid Bomb DOT and Transmute bounty/impact | [docs/games/warcraft-3/goblin-alchemist.md](../docs/games/warcraft-3/goblin-alchemist.md) |
| WC3 Goblin Tinker Engineering (`ANeg`), Cluster Rockets (`ANcs`), Robo-Goblin (`ANrg`), Demolish (`ANde`) | [docs/games/warcraft-3/goblin-tinker.md](../docs/games/warcraft-3/goblin-tinker.md) |
| WC3 Pillage research, primary-hit salvage, per-player fractional rewards and persistence | [docs/games/warcraft-3/pillage.md](../docs/games/warcraft-3/pillage.md) |
| WC3 Night Elf Moon Glaive (`Remg`), mbounce weapon dispatch, damage-loss chain, research ownership, remaining FX gaps | [docs/games/warcraft-3/moon-glaive.md](../docs/games/warcraft-3/moon-glaive.md) |
| WC3 Crypt Fiend Burrow (`Abur`/`Rubu`), `ucry`/`ucrm` transform and verification gaps | [docs/games/warcraft-3/crypt-fiend-burrow.md](../docs/games/warcraft-3/crypt-fiend-burrow.md) |
| WC3 group Attack, target chase, collision range, and remaining combat-movement gaps | [docs/games/warcraft-3/group-attack-chase-gaps.md](../docs/games/warcraft-3/group-attack-chase-gaps.md) |
| WC3 naval movement, FLOAT/AMPH water pathing, collision domains, bridge semantics | [docs/games/warcraft-3/naval-movement.md](../docs/games/warcraft-3/naval-movement.md) |
| WC3 alarm/captain AI natives and full-screen model cinematic compatibility | [docs/games/warcraft-3/campaign-ai-model-cinematic.md](../docs/games/warcraft-3/campaign-ai-model-cinematic.md) |
| WC3 JASS native coverage, callback contracts, state ownership | [games/warcraft-3/jass-native-coverage.md](../games/warcraft-3/jass-native-coverage.md) |
| WC3 AI next-upgrade cost queries and `ShiftTownSpot` construction placement state | [docs/games/warcraft-3/ai-upgrade-costs-and-town-spot.md](../docs/games/warcraft-3/ai-upgrade-costs-and-town-spot.md) |
| WC3 event-trigger queueing, synchronous `TriggerExecute`, coroutine context | [docs/games/warcraft-3/trigger-events.md](../docs/games/warcraft-3/trigger-events.md) |
| WC3 JASS choice dialogs, modal input, event context, remaining retail gaps | [docs/games/warcraft-3/jass-dialogs.md](../docs/games/warcraft-3/jass-dialogs.md) |
| WC3 timer-dialog mission countdowns, stock FDF HUD, local visibility, save/load identity | [docs/games/warcraft-3/timer-dialogs.md](../docs/games/warcraft-3/timer-dialogs.md) |
| WC3 leaderboards, counted-objective HUDs, per-player assignment, save/load identity | [docs/games/warcraft-3/leaderboards.md](../docs/games/warcraft-3/leaderboards.md) |
| WC3 Team Resources HUD, multiboard sharing and advanced shared-control permission boundary | [docs/games/warcraft-3/team-resources.md](../docs/games/warcraft-3/team-resources.md) |
| WC3 multiboard/texttag JASS registries, single visible board, suppression, HUD limitations | [docs/games/warcraft-3/multiboard-and-texttag.md](../docs/games/warcraft-3/multiboard-and-texttag.md) |
| WC3 campaign map bulk runtime and static difficulty-source audit, per-map reports, commands | [docs/games/warcraft-3/map-audit.md](../docs/games/warcraft-3/map-audit.md) |
| WC3 DotA custom-map playability, protected-MPQ load, hashtable demand | [docs/games/warcraft-3/dota-map-playability.md](../docs/games/warcraft-3/dota-map-playability.md) |
| WC3 JASS group handle lifecycle, DestroyGroup slot reuse, save/load identity | [docs/games/warcraft-3/jass-groups.md](../docs/games/warcraft-3/jass-groups.md) |
| WC3 campaign game cache, persisted Hero progression, `StoreUnit`/`RestoreUnit` | [docs/games/warcraft-3/campaign-game-cache.md](../docs/games/warcraft-3/campaign-game-cache.md) |
| WC3 Human09 cinematic lifecycle, selection/region diagnostics, and campaign failure evidence | [docs/games/warcraft-3/human09-cinematic-lifecycle.md](../docs/games/warcraft-3/human09-cinematic-lifecycle.md) |
| WC3 campaign unlocks, completed-difficulty tracking, ORCP migration, selector visibility | [docs/games/warcraft-3/campaign-progress.md](../docs/games/warcraft-3/campaign-progress.md) |
| WC3 difficulty preference, fresh-map initialization and JASS difficulty state | [docs/games/warcraft-3/game-difficulty.md](../docs/games/warcraft-3/game-difficulty.md) |
| WC3 optional travel/waypoints, retained orders, player records, interned animation strings and ability payload | [docs/games/warcraft-3/state-review.md](../docs/games/warcraft-3/state-review.md) |
| WC3 sparse edict state and components: lookup, allocation, release and persistence | [docs/games/warcraft-3/pooled-entity-state.md](../docs/games/warcraft-3/pooled-entity-state.md) |
| WC3 game save/load format, Hero walk diagnostic, `F_CFUNCTION` C callbacks, and `field_t` synchronization | [docs/games/warcraft-3/save-load.md](../docs/games/warcraft-3/save-load.md) |
| WC3 HUD texture/font indices vs names across `SV_Map` / save-load | [docs/games/warcraft-3/hud-media.md](../docs/games/warcraft-3/hud-media.md) |
| WC3 fog states, scripted reveals, fog modifiers, shared vision, cinematic separation | [docs/games/warcraft-3/fog-and-cinematics.md](../docs/games/warcraft-3/fog-and-cinematics.md) |
| WC3 ground tile atlas layout, nested `<tileset>.mpq` texture layer, Water.slk water height/tint/animation | [docs/games/warcraft-3/terrain-tiles-and-water.md](../docs/games/warcraft-3/terrain-tiles-and-water.md) |
| WC3 environmental terrain fog / distance mist, `SetTerrainFogEx`, `DefaultZFog`, renderer handoff | [docs/games/warcraft-3/environmental-fog.md](../docs/games/warcraft-3/environmental-fog.md) |
| WC3 runtime water tint, `SetWaterBaseColor`, scene configstring and W3M water-layer shader multiply | [docs/games/warcraft-3/water-base-color.md](../docs/games/warcraft-3/water-base-color.md) |
| WC3 simulation time of day, Dawn/Dusk data, JASS game state, sight/regen consumers | [docs/games/warcraft-3/time-of-day.md](../docs/games/warcraft-3/time-of-day.md) |
| WC3 Night Elf Hide/Shadow Meld, ambush order, fade/reveal rules, detection integration | [docs/games/warcraft-3/shadowmeld.md](../docs/games/warcraft-3/shadowmeld.md) |
| WC3 invisibility causes, detector integration, Wind Walk/Ghost/item invisibility, Ghost Visible/Burrow compatibility policy | [docs/games/warcraft-3/invisibility.md](../docs/games/warcraft-3/invisibility.md) |
| WC3 natural neutral-creep sleep, `canSleep`, sleep natives, wake rules, and known camp gaps | [docs/games/warcraft-3/creep-sleep.md](../docs/games/warcraft-3/creep-sleep.md) |
| WC3 Stop guard position, automatic-combat return, explicit-order priority, and broader creep/JASS guard follow-up | [docs/games/warcraft-3/guard-position.md](../docs/games/warcraft-3/guard-position.md) |
| WC3 Neutral Hostile camp assistance, creep guard leash, scripted guard controls and persistence | [docs/games/warcraft-3/neutral-creep-guard.md](../docs/games/warcraft-3/neutral-creep-guard.md) |
| WC3 regeneration auras and Fountain health/mana alias/data flow | [docs/games/warcraft-3/regeneration-auras.md](../docs/games/warcraft-3/regeneration-auras.md) |
| WC3 aura target masks, RoC rank columns, source pattern vs recipient glow | [docs/games/warcraft-3/aura-targets-and-overlays.md](../docs/games/warcraft-3/aura-targets-and-overlays.md) |
| RoC aura RTTI registrations and hardcoded `AHad`→`BHad` mapping evidence | [docs/games/warcraft-3/roc-aura-registrations.md](../docs/games/warcraft-3/roc-aura-registrations.md) |
| WC3 mutable Blight world state, Abli growth, placement/regen, JASS natives, save/load | [docs/games/warcraft-3/blight.md](../docs/games/warcraft-3/blight.md) |
| WC3 Barkskin modal autocast, authored armor status, expiry/death inverse | [docs/games/warcraft-3/barkskin.md](../docs/games/warcraft-3/barkskin.md) |
| WC3 camera viewport/bounds, cinematic camera state, world-overlay clipping | [docs/games/warcraft-3/cinematics.md](../docs/games/warcraft-3/cinematics.md) |
| WC3 Reforged player camera zoom, W3I force min/default/max policy, F5/reset controls | [docs/games/warcraft-3/camera-zoom.md](../docs/games/warcraft-3/camera-zoom.md) |
| WC3 triggered dialogue, gameplay/cinematic presentation split, message and transmission lifetimes | [docs/games/warcraft-3/triggered-dialogue.md](../docs/games/warcraft-3/triggered-dialogue.md) |
| WC3 pre-rendered movies, optional FFmpeg backend, `PlayCinematic` lifecycle, campaign camera rows | [docs/games/warcraft-3/pre-rendered-movies.md](../docs/games/warcraft-3/pre-rendered-movies.md) |
| WC3 W3I/W3R/JASS weather lifecycle, Weather.slk particle rendering, rain tails | [docs/games/warcraft-3/weather.md](../docs/games/warcraft-3/weather.md) |
| WC3 alerts, minimap pings, eight-entry Spacebar recent-alert history, quick-position fallback | [docs/games/warcraft-3/alerts-and-minimap-pings.md](../docs/games/warcraft-3/alerts-and-minimap-pings.md) |
| WC3 automatic minimap unit/building/Hero/mine contacts, snapshot metadata, team colors, known marker gaps | [docs/games/warcraft-3/minimap-markers.md](../docs/games/warcraft-3/minimap-markers.md) |
| WC3 Quest journal, single-player Message Log, upper-button wiring, retained message history | [docs/games/warcraft-3/quest-and-message-log-ui.md](../docs/games/warcraft-3/quest-and-message-log-ui.md) |
| Developer cheat commands, WC3 quest/trigger/objective/JASS/cinematic debugging and in-game console feedback | [docs/cheat-commands.md](../docs/cheat-commands.md) |
| WC3 in-game Menu/F10 overlay, EscMenu panel flow, modal pause/input, leave/exit actions | [docs/games/warcraft-3/in-game-menu.md](../docs/games/warcraft-3/in-game-menu.md) |
| WC3 Allies/F11 dialog, directional alliances, shared vision/control, draft/Accept semantics | [docs/games/warcraft-3/allies-menu.md](../docs/games/warcraft-3/allies-menu.md) |
| WC3 Hero skill tree, skill points, rank requirements, learning UI, JASS progression | [docs/games/warcraft-3/hero-abilities.md](../docs/games/warcraft-3/hero-abilities.md) |
| WC3 Arthas Paladin/Death Knight abilities, hero aura presentation, corpse revival/sacrifice contracts | [docs/games/warcraft-3/arthas-abilities.md](../docs/games/warcraft-3/arthas-abilities.md) |
| WC3 gathering, immobile units, construction HUD, overhead bars | [docs/games/warcraft-3/economy-and-unit-presentation.md](../docs/games/warcraft-3/economy-and-unit-presentation.md) |
| WC3 neutral shops, patrons, item/mercenary stock and purchase/pawn flow | [docs/games/warcraft-3/neutral-shops.md](../docs/games/warcraft-3/neutral-shops.md) |
| WC3 Orc Burrow cargo, Load/Stand Down, occupant state, Burrow attack gating/scaling | [docs/games/warcraft-3/orc-burrows.md](../docs/games/warcraft-3/orc-burrows.md) |
| WC3 gold/lumber gain transactions and world-space `+N` presentation | [docs/games/warcraft-3/resource-gain-text.md](../docs/games/warcraft-3/resource-gain-text.md) |
| WC3 Human Call to Arms, Peasant/Militia pairing, timed in-place transform, Back to Work | [docs/games/warcraft-3/call-to-arms-and-militia.md](../docs/games/warcraft-3/call-to-arms-and-militia.md) |
| WC3 Polymorph (`Aply`), Ply1-Ply5 data, reversible morph presentation, dispel/JASS/save behavior | [docs/games/warcraft-3/polymorph.md](../docs/games/warcraft-3/polymorph.md) |
| WC3 selected-unit timed-status countdown bar, Bmil/BTLF eligibility, HUD data flow | [docs/games/warcraft-3/timed-status-presentation.md](../docs/games/warcraft-3/timed-status-presentation.md) |
| WC3 `SetUnitVertexColor`, per-frame tint transport, explicit alpha-zero semantics | [docs/games/warcraft-3/unit-vertex-color.md](../docs/games/warcraft-3/unit-vertex-color.md) |
| WC3 enemy/neutral selection, relationship colours, command authority, fog/death deselection | [docs/games/warcraft-3/selection-and-control.md](../docs/games/warcraft-3/selection-and-control.md) |
| WC3 player/team/unit color ownership, MDX TeamColor/TeamGlow precedence, projectile/effect/UI inheritance, lobby and JASS overrides | [docs/games/warcraft-3/team-colors.md](../docs/games/warcraft-3/team-colors.md) |
| WC3 SDL2 gamepad input, Xbox/Nintendo face-button styles, 10-sector command radial and control-group bindings | [docs/games/warcraft-3/gamepad-controls.md](../docs/games/warcraft-3/gamepad-controls.md) |
| WC3 mouse-edge scroll cursors, eight authored MDX directions, retail keyboard distinction | [docs/games/warcraft-3/scroll-cursors.md](../docs/games/warcraft-3/scroll-cursors.md) |
| WC3 retail cursor frame/sprite ownership, animation clocks, virtual xrefs, D3D draw chain, reusable Ghidra/Frida probes | [docs/games/warcraft-3/cursor-rendering.md](../docs/games/warcraft-3/cursor-rendering.md) |
| Client numbered control groups (`cl.groups`), WC3/SC2 binds, double-tap camera focus | [docs/games/warcraft-3/control-groups.md](../docs/games/warcraft-3/control-groups.md) |
| WC3 12/24 selection policy, authoritative trimming, compact HUD and client-side cap | [docs/games/warcraft-3/selection-limit.md](../docs/games/warcraft-3/selection-limit.md) |
| WC3 Shift command queuing, per-unit FIFO orders, target revalidation, replacement/Stop semantics | [docs/games/warcraft-3/order-queue.md](../docs/games/warcraft-3/order-queue.md) |
| WC3 point-order confirmation markers, transient feedback, support-surface grounding | [docs/games/warcraft-3/command-feedback.md](../docs/games/warcraft-3/command-feedback.md) |
| WC3 issued target/point-order JASS events, order/target/point callback context, campaign tutorial compatibility | [docs/games/warcraft-3/issued-target-order-events.md](../docs/games/warcraft-3/issued-target-order-events.md) |
| WC3 persistent Hero and idle-worker HUD shortcuts, event-driven invalidation, F1-F8 cycling | [docs/games/warcraft-3/unit-shortcuts.md](../docs/games/warcraft-3/unit-shortcuts.md) |
| WC3 building menu, placement validation, Human construction and power building | [docs/games/warcraft-3/building-construction.md](../docs/games/warcraft-3/building-construction.md) |
| WC3 race-specific construction strategies and remaining Human/Orc/Undead/Night Elf mechanic gaps | [docs/games/warcraft-3/race-mechanics.md](../docs/games/warcraft-3/race-mechanics.md) |
| WC3 research queues, player tech state, attack/armor/movement effects, Night Elf Nature’s Blessing | [docs/games/warcraft-3/research-and-upgrades.md](../docs/games/warcraft-3/research-and-upgrades.md) |
| WC3 Siphon Mana overcharge, decay, Life Drain distinction, persistence and HUD saturation | [docs/games/warcraft-3/drain-channel-pulses.md](../docs/games/warcraft-3/drain-channel-pulses.md) |
| WC3 Human Barracks unit abilities: Defend toggle/animation, Long Rifles range, Animal War Training max life, remaining fidelity gaps | [docs/games/warcraft-3/human-barracks-unit-abilities.md](../docs/games/warcraft-3/human-barracks-unit-abilities.md) |
| WC3 building damage fire thresholds, MDX Sprite attachments, race-specific effect families | [docs/games/warcraft-3/building-damage-rendering.md](../docs/games/warcraft-3/building-damage-rendering.md) |
| WC3 area-based JASS doodad animation, show/hide, looping and non-looping sequence lifecycle | [docs/games/warcraft-3/doodad-animation.md](../docs/games/warcraft-3/doodad-animation.md) |
| WC3 Build/Repair blocked-footprint approach routing | [docs/games/warcraft-3/build-repair-routing.md](../docs/games/warcraft-3/build-repair-routing.md) |
| WC3 generic autocast hooks, command-button right click, Auto Repair nearest-valid acquisition | [docs/games/warcraft-3/autocast.md](../docs/games/warcraft-3/autocast.md) |
| WC3 player-wide ability availability, stock training gates, disable lifecycle, and persistence | [docs/games/warcraft-3/research-and-upgrades.md](../docs/games/warcraft-3/research-and-upgrades.md) |
| WC3 food/supply ownership, training reservations, provider lifecycle, upkeep income | [docs/games/warcraft-3/food-and-upkeep.md](../docs/games/warcraft-3/food-and-upkeep.md) |
| WC3 Hero death persistence and Altar revival lifecycle | [docs/games/warcraft-3/hero-revival.md](../docs/games/warcraft-3/hero-revival.md) |
| WC3 Rally producer state, Smart handoff, target lifetime, JASS getters | [docs/games/warcraft-3/rally-points.md](../docs/games/warcraft-3/rally-points.md) |
| WC3 pathfinding, flow fields, collision-sized routing, unreachable lumber targets | [docs/games/warcraft-3/pathfinding.md](../docs/games/warcraft-3/pathfinding.md) |
| WC3 Way Gates, JASS destination/activation state, explicit Smart traversal, portal-routing gap | [docs/games/warcraft-3/way-gates.md](../docs/games/warcraft-3/way-gates.md) |
| WC3 unit altitude, `moveHeight`, water/bridge support surfaces, fly-height natives, projectile impact Z | [docs/games/warcraft-3/unit-altitude.md](../docs/games/warcraft-3/unit-altitude.md) |
| WC3 runtime unit spawn, `CreateUnit` birth ownership, immediate stand state, and stale birth waits | [docs/games/warcraft-3/unit-spawn-lifecycle.md](../docs/games/warcraft-3/unit-spawn-lifecycle.md) |
| WC3 Human07 mission-end investigation, confirmed fixes, and regression evidence | [docs/games/warcraft-3/human07-troubleshooting.md](../docs/games/warcraft-3/human07-troubleshooting.md) |
| WC3 Required Animation Names (`animProps`/`uani`), scripted idle variants, alternate forms, `AddUnitAnimationProperties`, tagged MDX sequence selection | [docs/games/warcraft-3/unit-animation-properties.md](../docs/games/warcraft-3/unit-animation-properties.md) |
| WC3 resource-worker crowd routing and Human02 30-Peasant simulation | [docs/games/warcraft-3/worker-crowd-routing.md](../docs/games/warcraft-3/worker-crowd-routing.md) |
| WC3 inventory, world-item lifecycle, item UI presentation | [docs/games/warcraft-3/inventory-and-items.md](../docs/games/warcraft-3/inventory-and-items.md) |
| WC3 Rexxar stash `h003`, Orc Backpack inventory activation, six-slot evidence and campaign handoff | [docs/games/warcraft-3/rexxar-stash.md](../docs/games/warcraft-3/rexxar-stash.md) |
| WC3 HumanX06 elevators: authored height state, wall blockers, and transition sequences | [docs/games/warcraft-3/elevators.md](../docs/games/warcraft-3/elevators.md) |
| WC3 Goblin Land Mines `AIpm`/`Amin`/`Amnx`, delayed death AOE, targeted-item charge completion | [docs/games/warcraft-3/land-mines.md](../docs/games/warcraft-3/land-mines.md) |
| WC3 ability/item presentation art, effect edict lifetimes, JASS effect handles, consumable charge semantics | [docs/games/warcraft-3/ability-and-item-effects.md](../docs/games/warcraft-3/ability-and-item-effects.md) |
| WC3 ability implementation from data, behavior, and focused evidence | [docs/games/warcraft-3/ability-implementation.md](../docs/games/warcraft-3/ability-implementation.md) |
| WC3 Blood Mage Flame Strike authored warning, landing, fire-field and damage art | [docs/games/warcraft-3/flame-strike.md](../docs/games/warcraft-3/flame-strike.md) |
| WC3 Tiny Structures, item-owned construction, shared placement cursor, racial Tiny Great Hall | [docs/games/warcraft-3/tiny-structures.md](../docs/games/warcraft-3/tiny-structures.md) |
| WC3 creep ability aliases, `code=` mapping, parent-owned registry rows | [docs/games/warcraft-3/creep-ability-aliases.md](../docs/games/warcraft-3/creep-ability-aliases.md) |
| WC3 neutral-creep ability source matrix and synthetic headless contract coverage | [docs/games/warcraft-3/neutral-creep-ability-tests.md](../docs/games/warcraft-3/neutral-creep-ability-tests.md) |
| WC3 retail shop item listing/rawcode/stock fixture and behavior regressions | [docs/games/warcraft-3/retail-shop-item-tests.md](../docs/games/warcraft-3/retail-shop-item-tests.md) |
| WC3 charged/power-up/consumed/permanent/artifact item references and retail-first regression matrix | [docs/games/warcraft-3/hero-item-reference-tests.md](../docs/games/warcraft-3/hero-item-reference-tests.md) |
<| WC3 item orb damage via `CAbilityAttackBonus` and `S_OrbOnHit` BuffID state | [docs/games/warcraft-3/item-orbs.md](../docs/games/warcraft-3/item-orbs.md) |
| WC3 poison on-hit buff state (`Aven`/`Apoi`/`Apo2`), data-driven periodic DPS | [docs/games/warcraft-3/poison-attacks.md](../docs/games/warcraft-3/poison-attacks.md) |
| WC3 Anti-Magic Shell Bams immunity vs Bam2 DataC absorption, Aam2/ACam aliases | [docs/games/warcraft-3/anti-magic-shell.md](../docs/games/warcraft-3/anti-magic-shell.md) |
| WC3 Dispel Magic / Disenchant / Devour Magic DataB vs DataE and per-buff heals | [docs/games/warcraft-3/dispel-magic.md](../docs/games/warcraft-3/dispel-magic.md) |
| WC3 Cyclone organic-enemy lock, BuffID fallback, and attack/move/spell gates | [docs/games/warcraft-3/cyclone.md](../docs/games/warcraft-3/cyclone.md) |
| WC3 Soul Burn BNso drain/reduction and cast silence shared with BNsi | [docs/games/warcraft-3/soul-burn.md](../docs/games/warcraft-3/soul-burn.md) |
| WC3 Ensnare Bena/Beng/Bens lock, flyer land-and-restore, ANen alias | [docs/games/warcraft-3/ensnare.md](../docs/games/warcraft-3/ensnare.md) |
| WC3 Volcano channeled waves, DataB/C/D/E mapping, stun vs channel duration | [docs/games/warcraft-3/volcano.md](../docs/games/warcraft-3/volcano.md) |
| WC3 Pocket Factory timed producer, DataB Clockwerk unitCode, ANs1–ANs3 aliases | [docs/games/warcraft-3/pocket-factory.md](../docs/games/warcraft-3/pocket-factory.md) |
| WC3 Self Destruct Asdg/Asd2/Asd3 death blast, DataF Explodes on Death, Asds code= | [docs/games/warcraft-3/self-destruct.md](../docs/games/warcraft-3/self-destruct.md) |
| WC3 Rain of Chaos Inferno landings, DataA abilCode, not a Rain of Fire alias | [docs/games/warcraft-3/rain-of-chaos.md](../docs/games/warcraft-3/rain-of-chaos.md) |
| WC3 Inferno ANin landing damage/stun/DataC delay, DataB summon life, not Thunder Bolt | [docs/games/warcraft-3/inferno.md](../docs/games/warcraft-3/inferno.md) |
| WC3 Dark Portal ANdp DataA/B/C min-max exits, Dur interval, not Mass Teleport | [docs/games/warcraft-3/dark-portal.md](../docs/games/warcraft-3/dark-portal.md) |
| WC3 Purge Apg2 DataD/DataE immobilize, Aprg/AIlp aliases, Bprg slow | [docs/games/warcraft-3/purge.md](../docs/games/warcraft-3/purge.md) |
| WC3 Possession Apos/ACps instant and Aps2 channel, caster consume, DataB amp | [docs/games/warcraft-3/possession.md](../docs/games/warcraft-3/possession.md) |
| WC3 Unstable Concoction Auco air suicide blast, DataB/C/D splash, caster dies | [docs/games/warcraft-3/unstable-concoction.md](../docs/games/warcraft-3/unstable-concoction.md) |
| WC3 Meat Wagon corpse cargo Amel/Amed/Amtc, Exhume Corpses Aexh, stored-corpse consumers | [docs/games/warcraft-3/exhume-corpses.md](../docs/games/warcraft-3/exhume-corpses.md) |
| WC3 corpse decay/raisability/reservation, Graveyard Agyd, Cannibalize Acan, Raise Dead Arai/ACrd/AIrd | [docs/games/warcraft-3/corpse-mechanics.md](../docs/games/warcraft-3/corpse-mechanics.md) |
| WC3 Unsummon Building Auns timed DataB demolition, progressive DataA refund, Buns immunity | [docs/games/warcraft-3/unsummon.md](../docs/games/warcraft-3/unsummon.md) |
| WC3 Undead Sacrifice Asac/Alam Acolyte-to-Shade production lifecycle | [docs/games/warcraft-3/sacrifice.md](../docs/games/warcraft-3/sacrifice.md) |
| WC3 Crypt Lord Carrion Beetles AUcb corpse consumption, permanent DataC summons, DataE cap, and autocast | [docs/games/warcraft-3/carrion-beetles.md](../docs/games/warcraft-3/carrion-beetles.md) |
| WC3 Hippogryph couple Acoa/Acoh mount and Adec dismount, UnitID ehpr | [docs/games/warcraft-3/hippogryph-couple.md](../docs/games/warcraft-3/hippogryph-couple.md) |
| WC3 Spirit Link Aspl DataA share / DataB cap, Bspl redirect via T_Damage | [docs/games/warcraft-3/spirit-link.md](../docs/games/warcraft-3/spirit-link.md) |
| WC3 Crypt Lord Impale `AUim`/`ACmp` travelling wave, stun, lift, target filters and hit identity | [docs/games/warcraft-3/impale.md](../docs/games/warcraft-3/impale.md) |
| WC3 Crypt Lord Locust Swarm `AUls`/`AOls` roaming flight, attack/return healing and expiry cleanup | [docs/games/warcraft-3/locust-swarm.md](../docs/games/warcraft-3/locust-swarm.md) |
| WC3 Mana Flare Amfl channel, Bmfl armor/DataE, enemy-cast flare hook | [docs/games/warcraft-3/mana-flare.md](../docs/games/warcraft-3/mana-flare.md) |
| WC3 Stasis Trap Asta arm/detect/detonate, DataA–D and Bsta stun | [docs/games/warcraft-3/stasis-trap.md](../docs/games/warcraft-3/stasis-trap.md) |
| WC3 Sentry Ward Aeye/AIsw, Adt1 Rng detect via S_UnitIsDetected | [docs/games/warcraft-3/sentry-ward.md](../docs/games/warcraft-3/sentry-ward.md) |
| WC3 Night Elf Sentinel (`Resc`/`Aesn`) one-use tree-target owl, independent fog/detection and dispel | [docs/games/warcraft-3/sentinel.md](../docs/games/warcraft-3/sentinel.md) |
| WC3 Ancestral Spirit target rules, authored data, and same-edict corpse revival | [docs/games/warcraft-3/ancestral-spirit.md](../docs/games/warcraft-3/ancestral-spirit.md) |
| WC3 Mana Shield toggle, authored damage/mana ratio, buff and order lifecycle | [docs/games/warcraft-3/mana-shield.md](../docs/games/warcraft-3/mana-shield.md) |
| WC3 Gargoyle Stone Form AbilityData endpoints and reversible unit rebind | [docs/games/warcraft-3/stone-form.md](../docs/games/warcraft-3/stone-form.md) |
| WC3 demo/TFT FOURCC-to-class extraction, registration offsets, generated references | [docs/games/warcraft-3/demo-ability-classes.md](../docs/games/warcraft-3/demo-ability-classes.md) |
| WC3 player AI, Blizzard AI script contract, Human02 implementation plan | [docs/games/warcraft-3/player-ai.md](../docs/games/warcraft-3/player-ai.md) |
| WC3 player AI architecture and implementation postmortem | [docs/games/warcraft-3/player-ai-postmortem.md](../docs/games/warcraft-3/player-ai-postmortem.md) |
| WC3 client UI lifecycle, glue Birth/Stand/Death transitions, single-player campaign/mission/custom-game flow | [docs/games/warcraft-3/architecture/ui-flow.md](../docs/games/warcraft-3/architecture/ui-flow.md) |
| WC3 main-menu transparent layers, MenuZFog, #620/#621 regression history and visual checks | [docs/games/warcraft-3/main-menu-rendering.md](../docs/games/warcraft-3/main-menu-rendering.md) |
| WC3 campaign loading lifecycle, texture references, unused FDF art, cliff transitions | [docs/games/warcraft-3/loading-and-assets.md](../docs/games/warcraft-3/loading-and-assets.md) |
| WC3 perf hot spots: MDX bone/geoset setup, shadow batching, client/server entity scans | [docs/games/warcraft-3/performance.md](../docs/games/warcraft-3/performance.md) |
| ARM render-culling worker experiment and threading boundaries | [docs/games/warcraft-3/parallel-work-investigation.md](../docs/games/warcraft-3/parallel-work-investigation.md) |
| WC3 RAM profiling: MDX buffer overhead, FDF pools, texture residency, loopback budgets | [docs/games/warcraft-3/memory.md](../docs/games/warcraft-3/memory.md) |
| SC2 dropped-unit selection/control, shared WC3 routing, M3 picking and selection rings | [docs/games/starcraft-2/selection-and-control.md](../docs/games/starcraft-2/selection-and-control.md) |
| SC2 HUD layout pipeline (sc2BaseFrame_t → uiFrame_t, layer IDs, stat bindings) | [docs/games/starcraft-2/hud-layout-pipeline.md](../docs/games/starcraft-2/hud-layout-pipeline.md) |
| SC2 terrain/cliff rendering, normal welding, and material batches | [docs/games/starcraft-2/terrain-and-world-rendering.md](../docs/games/starcraft-2/terrain-and-world-rendering.md) |
| SC2 Galaxy VM lifecycle, trigger execution, lookup indexes, diagnostics, and gaps | [docs/games/starcraft-2/galaxy-scripting.md](../docs/games/starcraft-2/galaxy-scripting.md) |
| SC2 Galaxy objective/actor state, native ABI, scope cleanup, conversation catalog schema | [docs/games/starcraft-2/galaxy-presentation.md](../docs/games/starcraft-2/galaxy-presentation.md) |
| SC2 Galaxy native inventory, archive extraction, audit limitations, implementation priorities | [docs/games/starcraft-2/galaxy-native-coverage.md](../docs/games/starcraft-2/galaxy-native-coverage.md) |
| SC2 MPQ and loose-map catalog, shared terminal picker, launch and test commands | [docs/games/starcraft-2/map-picker.md](../docs/games/starcraft-2/map-picker.md) |
| FS / VFS / MPQ loading stack, config/share dir resolution, SC2 vs WoW patterns, mmap ADT optimization | [docs/fs-loading-architecture.md](../docs/fs-loading-architecture.md) |
| Config load order, cvar registry, `bind SHIFT+N` modifiers, `fs_basepath`/`fs_homepath`, `share/<game>/` + `~/.<game>/` layout | [docs/architecture/runtime.md](../docs/architecture/runtime.md) |
| Code patterns that work well (file-shaped structs, table-driven parsing, pointer-walk parsers) | [docs/code-patterns-that-work.md](../docs/code-patterns-that-work.md) |
| Launching UI/model scenes and maps from the command line; `make run-wow`, `make build-run-wow-*`, `make run-sc2` shortcuts | [docs/rendering-scene-workflow.md](../docs/rendering-scene-workflow.md) |
| Release/debug builds, MSAA, GL/GLES backends, GLSL version (`GLSL=120/140/150`), shader dialect tokens, bone palette, video modes | [docs/build-and-renderer-platforms.md](../docs/build-and-renderer-platforms.md) |
| Flatpak/Steam Deck packaging, portal-selected Warcraft data, XDG writable state, Steam shortcut integration | [docs/flatpak-steam-deck.md](../docs/flatpak-steam-deck.md) |
| iPad packaging without Xcode project, Makefile-driven SDL2/GLES3 build, bundle/sign/deploy, Documents data import | [packaging/ipad/README.md](../packaging/ipad/README.md) |
| Android SDK/emulator, GLES3 shader probe, full WC3 APK, MPQ importer and on-device startup tests | [docs/android.md](../docs/android.md) |
| Shared model shader lighting and packed grass uniform contracts | [docs/architecture/model-shader.md](../docs/architecture/model-shader.md) |
| Renderer backend: thin pipelines, root struct, GL state cache, MSAA/alpha-key, `r_stats` | [docs/renderer-backend.md](../docs/renderer-backend.md) |
| `CS_SKY`, WC3 `SetSkyModel`, camera-relative sky models, sequence-0 animation, cross-game producer gaps | [docs/architecture/skybox-and-cs-sky.md](../docs/architecture/skybox-and-cs-sky.md) |
