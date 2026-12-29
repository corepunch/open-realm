# WoW Gameplay Features

The `openwow` game module owns gameplay and sends UI state to the generic client. It runs with the engine's own game server. WoWee connects to servers such as AzerothCore and TrinityCore using a different protocol.

## Current coverage

| Area | Current scope | Detail |
|------|---------------|--------|
| Creatures and combat | Bounded imported spawn data, melee timing, several class spells, damage/death states, loot and corpse decay. | `game/g_ai.c`, `game/g_wow.c`, `game/m_creature.c`, `game/g_gameobject.c` |
| Quests | Server-owned quest state, giver dialogs, paged journal, kill objectives, tracking and one-time XP/copper rewards. | [Quest UI and server data](quest-ui.md) |
| Character setup and saves | Race/class/appearance creation, character IDs, and versioned per-character saves for inventory/bank, copper/XP, quest state, learned Fireball rank, taxi discovery, explored areas and class-valid action bindings. | [Character display](m2-and-character-display.md), [character progress](character-progress.md) |
| Backpack and bank | Sixteen slots each with moves, splits, known-item stacking, consumables, bandages and validated whole-stack bank transfers. The item catalog is intentionally small. | [Backpack](backpack.md), [bank](bank.md) |
| Spellbook and action bar | A short server-authored class spell list, casts through shared validation, twelve bindable slots, cooldown state and one learnable Fireball rank. | [Spellbook](spellbook.md) |
| Merchants | Nearby imported service NPCs expose shared stock, buy/sell, twelve-entry session buyback, repairs and personal bank access. | [Merchants](merchants.md), [bank](bank.md) |
| Flight paths | DBC-backed directed routes through discovered nodes, fare validation and server-driven movement along route points. | [Flight paths](taxi.md) |
| First Aid | Linen and Heavy Linen Bandages, interruptible healing, skill gains, recipe learning and Journeyman training. | [Crafting](crafting.md) |
| XP and levels | Hostile kills and quest rewards advance the character through level 60. Base attributes and combat values reflect race, class, level and equipped items. | [Character progress](character-progress.md), [attributes](attributes.md) |
| Equipment | Seven slots, proficiency checks, cloth and shields, visible weapons, independent off-hand swings, ranged attacks, death wear and repairs. | [Equipment](equipment.md), [weapon rules](weapon-rules.md) |
| Consumables | Healing potions have a cooldown. Eating restores health over time and can be interrupted. | [Consumables](consumables.md) |
| Player death | Release at a friendly graveyard and return to the body to reclaim it. | [Spirit recovery](spirit.md) |
| Talents | Warriors and Mages can learn, rank up and reset two talents each. | [Talents](talents.md) |
| Social | Local friends and ignored names, notes, session status and dice rolls. | [Social commands](social.md) |
| World map and exploration | Current zone/continent views, zone list, landmarks, quest pins, player marker and character-owned subzone discovery. | [World map](world-map.md) |
| Terrain movement and water | Server-side ground/WMO queries plus Classic MCLQ and MH2O water surfaces. The game switches from wading to swimming as depth increases. | [Terrain and world rendering](terrain-and-world-rendering.md) |
| Gestures | Server commands select DBC-backed one-shot and looping gestures (`cmd emote wave`, `cmd emote dance`, `cmd emote stop`). | `game/g_emote.c`, `game/g_animation.c` |
| HUD and in-game UI | The player frame shows portrait, name, level, values and 119-pixel health and mana bars at x=87. The cast bar and action icons show cast and cooldown timing. Copper, minimap, damage flash and feature windows are present. The rest icon still awaits server state. | `game/g_ui.c`, [message inbox and client windows](message-inbox-ui.md) |
| Cinematics and menu | Character selection/creation and first-login camera playback use installed UI and model data. | `menu/`, `game/g_wow.c` |

## World Labels

`g_ui.c` sends a static `LAYER_WORLD_HOVER` name and health/mana tree during `ClientBegin`. `Wow_CustomizeEntity` grants
`EF_HOVER_HEALTH` and compressed vitals only to live selectable creatures. The generic client projects the hovered model's authored
overhead point and evaluates those bindings locally; mouse motion sends no network message. Vanilla-style recipient filtering keeps
the pooled name hidden until the creature is selected, so an unselected hover can show bars without disclosing its name.

## Loot System Details

**Architecture** (added 2026-08):
- `Wow_RollLoot(ent)` called from `Wow_AIDie`; populates `wowEntityLocal_t.loot_items[]` + `loot_copper`
- Hard-coded loot table in `g_wow.c` keyed by `display_id` (wolf/boar/kobold/murloc)
- On `interact` with a corpse → `Wow_OpenLootTarget`: snapshots items into `wowClient_t.loot_snap[]`, auto-takes copper, plays "Loot" animation (1.2 s)
- `loot` command finds nearest corpse within 10 units and calls `Wow_OpenLootTarget`; right-clicking a corpse entity via `select <n>` also triggers it
- `loot_take <slot>` moves the authoritative corpse item to the first empty inventory slot. Full inventories preserve the remaining items, and distance, corpse lifetime, and loot generation are validated before transfer.
- `loot_all` transfers as many visible items as fit. The corpse and loot window retain any remaining items, and stale window actions cannot consume loot from a different corpse.
- `loot_close` / auto-close when all items taken
- `UI_WriteLootWindow` in `g_ui.c` renders the panel from the client snapshot

**Loot table entries** (extend by adding rows to `wow_loot_table[]` in `g_wow.c`):

| display_id | Creature | Copper | Common drops |
|-----------|---------|--------|-------------|
| 161 | Wolf | 10-40 | Stringy Wolf Meat 80%, Wolf Pelt 40%, Light Leather 30% |
| 193 | Boar | 10-40 | Raw Boar Ribs 80%, Boar Tusk 35%, Light Leather 25% |
| 163 | Kobold | 5-25 | Linen Cloth 70%, Kobold Candle 25% |
| 188 | Murloc | 5-25 | Murloc Eye 55%, Linen Cloth 45% |

To add a new creature type: add a `wowLootEntry_t` row to `wow_loot_table[]` and ensure its display_id matches the `WOW_CREATURE_DISPLAY_*` constant in `g_wow_local.h`.

## Remaining gaps

| Area | Current limit |
|------|---------------|
| Items and stats | Expand armor types, slots and item effects. Weapon master training, skill ratings and ammunition remain open. See [equipment](equipment.md). |
| Spell progression | The spellbook and first-tier [talents](talents.md) cover a subset of classes and spells. Multi-tier prerequisites and dual specialization remain open. |
| Professions and trainers | [First Aid](crafting.md) supports two linen recipes. NPC trainers, crafting cast times, other trades and later materials remain open. |
| Service coverage | Merchant prices/catalog are shared prototype data, and imported service spawn positions currently cover map 0. Taxi travel excludes map-changing legs and has no mount presentation. See [merchants](merchants.md) and [flight paths](taxi.md). |
| Map and liquid scope | Map selection uses installed Classic area bounds. Party markers and interactive map objects remain open. Water/ocean surfaces support swimming, while magma/slime and their effects are outside the current liquid path. See [world map](world-map.md) and [terrain rendering](terrain-and-world-rendering.md). |
| Gestures and community | Contacts are local. Chat delivery, remote presence, whispers, guilds, parties, PvP queues and protocol login remain open. |
| Progression and death | Extend training beyond the current choices. Corpse recovery currently requires a graveyard on the same map and ends with the session. |

## WoWee history milestones

The local [WoWee snapshot](https://github.com/Kelsidavis/WoWee/commit/3d52d5a48884096faf5d9f37215d8229f3f7b7f8) at `data/WoWee` contains 5,546 commits. The early changes show the order in which the core features arrived in February 2026.

- February 2–3 tied [movement to model animation](https://github.com/Kelsidavis/WoWee/commit/76a16a214e592a0766b6b15d3b2e34ca7f2f5d42) and refined [swimming and water rendering](https://github.com/Kelsidavis/WoWee/commit/d0dac0df0782b541b8c423fd612be02d30d101b9).
- February 4–5 added [combat, groups, loot and vendors](https://github.com/Kelsidavis/WoWee/commit/c49bb58e478e6841b39f59e6c68636908c420d4a) and [experience from kills](https://github.com/Kelsidavis/WoWee/commit/78442f8aea8054d72e59e67ab363946edb8d0271).
- February 7–8 introduced [DBC gestures](https://github.com/Kelsidavis/WoWee/commit/0ebf4d1e5ea51be9fc38dd1a0002fa53938fbe82), [flight paths](https://github.com/Kelsidavis/WoWee/commit/3c2a728ec4e0b6c952f8c4c52d722be78a61e3a0) and [trainer services](https://github.com/Kelsidavis/WoWee/commit/9a01261401c6091eb442a0cdeaebb655e6a6aff7).
- February 16 added [banks and auctions](https://github.com/Kelsidavis/WoWee/commit/381d8963480df3560cf9e219734dbeb7b5bdd4e7).

Later fixes identify behaviors to check when extending those systems.

| Area | WoWee milestone | OpenWarcraft3 relevance |
|------|-----------------|------------------------|
| Quest state | [c06e27ba5](https://github.com/Kelsidavis/WoWee/commit/c06e27ba52f9679d0dc54d22c5f22288b1e9c811) routes objective facts through one source for log, tracker and map. | The game supplies the journal, tracker and map from the same quest state. |
| Quest rewards | [dd7b42f2b](https://github.com/Kelsidavis/WoWee/commit/dd7b42f2b2106a55464e39c227dfe5e0a9ea6fd3) obtains quest XP from `QuestXP.dbc`. | Generated quest rows supply XP. The game applies it to the same cumulative total as combat XP. |
| Combat | [90e5ac127](https://github.com/Kelsidavis/WoWee/commit/90e5ac1278f31f0dc399a1ddcf4a25bb9cda5897) separates target-facing policy behind a debug setting. | The game times melee hits and validates targets independently of the facing animation. |
| Spell use | [acf08f219](https://github.com/Kelsidavis/WoWee/commit/acf08f219d516ab233b3cdde3a9985c7886a00d4) measures action-bar range from the current player position. | The server checks range and state again when casting from an action slot. |
| Inventory and crafting | [8a3c75a2a](https://github.com/Kelsidavis/WoWee/commit/8a3c75a2a0be75c1f93db52921056268091a5aa3) fixes reagent checks that missed items in bags. | First Aid checks stacks and applies reagent and output changes together. |
| Merchant UI | [82054a84d](https://github.com/Kelsidavis/WoWee/commit/82054a84dbced28763e2654d5d6f2cfcce91c31a) corrects vendor sale handling to transfer the held stack. | A sale transfers a whole known stack after server validation. |
| Flight paths | [3db3348ff](https://github.com/Kelsidavis/WoWee/commit/3db3348ffa3cd9473562c1524cd70a9f9454d20e) keeps a taxi route under one trip clock. | The game charges once per trip and advances along authored route points. |
| World-map UI | [f8da1e32b](https://github.com/Kelsidavis/WoWee/commit/f8da1e32bd0b9de9e3851639cadc2a9c5fbc5c1d) brings the map and quest log into dedicated windows. | The game sends map windows and pins to the client. |
| Movement state | [90374faa7](https://github.com/Kelsidavis/WoWee/commit/90374faa7bf3743409c8acb312efe3c2fc3a5d76) carries the `SWIMMING` movement bit in outgoing packets. | Players change speed, height and M2 sequence using existing snapshots. |
| Swim collision | [21afac77e](https://github.com/Kelsidavis/WoWee/commit/21afac77e8ab935dafeec53660ed50317d685607) prevents terrain from being treated as an overhead water surface. | The game samples ground and liquid separately using the same liquid grid as the renderer. |
| Liquid rendering | [63a006ddb](https://github.com/Kelsidavis/WoWee/commit/63a006ddb7c9d9bea22fca672e3ed96c9da3584c) adjusts shallow canal color and transparency. | The current renderer distinguishes ocean and inland water. It does not shade by depth. |
| Emotes | [cfa233fa4](https://github.com/Kelsidavis/WoWee/commit/cfa233fa49187850092e90855b5d73f3ccd58708) fixes a DoEmote request that reached the server without starting the local gesture. | The server selects a model sequence and updates the active move for each gesture. |
| Directed emotes | [b82436fc9](https://github.com/Kelsidavis/WoWee/commit/b82436fc92030771d346692508cad518ef2d7f76) adds an emote target recipient. | Gestures currently have no recipient. |
| Private chat | [44d236145](https://github.com/Kelsidavis/WoWee/commit/44d236145e06ae42b9f4ad5f4cc6cdc49d6b3c78) addresses an outgoing whisper to its reader. | Private recipient selection and visibility rules remain open. |
| Guild events | [69fa7b20f](https://github.com/Kelsidavis/WoWee/commit/69fa7b20ff451ce38cf1e12d5102858f8673bb9a) presents guild events as system messages using the game's wording. | The game has no guild event feed. |
| Guild state | [27ea51332](https://github.com/Kelsidavis/WoWee/commit/27ea51332eb744f4973c60afe724b48854295b9e) notices guild membership changes during a session. | There is no persistent guild membership or live roster. |
| Online entry | [7483fdf6f](https://github.com/Kelsidavis/WoWee/commit/7483fdf6fb5316b3e26ae092a3e10b5d9fb84d2b) adds a server choice to the login card. | The launcher selects local data and uses the engine’s own server. |

## Adding a new feature

1. Check WoWee's `src/` for the closest analog (game logic in `game/`, UI in `ui/`, data in `pipeline/`).
2. Our game logic lives in `games/world-of-warcraft/game/`; server-authored UI in `g_ui.c`.
3. New server data tables: add CSV to `serverdata/`, extend `gen_serverdata_c.py`, add to `WOW_GENERATED_SRCS` in `game.mk`.
4. Follow Q2 command dispatch pattern for player commands (see `Wow_ClientCommand` in `g_wow.c`).
5. Add tests in `tests/test_wow_game.c` for any new command or state transition.
