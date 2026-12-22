# Custom-Map Script and Object-Data Contracts

Custom maps lean on retail behaviour that stock melee data rarely exercises:
abilities added and removed by script, buffs tested by rawcode, `Channel`-based
spells whose effect lives entirely in triggers, and map-wide `Misc` constants.
This page lists those contracts, where OpenRealm implements them, and the
regression test that pins each one.

The evidence map was Hero Line Wars RoC 5.3b (`Maps\Download\HLWRoCv5.3b.w3m`,
protected, 1.27 `common.j`, ~6,000 registered events). Every behaviour below is
generic; no engine code tests a map rawcode.

## Object data

| Contract | Owner | Test |
| --- | --- | --- |
| Hero max HP, mana and armor derive from `HP`/`manaN`/`def` plus `StrHitPointBonus`, `IntManaBonus`, `AgiDefenseBonus` and `AgiDefenseBase` (stock 25 / 15 / 0.3 / -2). `realHP`/`realM`/`realdef` are World Editor previews made with stock constants and are only a fallback for rows without `HP`. | `G_RecomputeHeroStats` (`m_unit.c`), constants in `InitConstants` (`g_main.c`) | `wc3_spell.hero_vitals_follow_map_misc_attribute_constants` |
| `war3map.w3h` custom buffs (simple object-modification layout, like `w3u`). Unset fields (`fart`, `ftip`, ...) inherit from the base buff, as the World Editor does. | `CM_ReadBuffs` (`common/world.c`), `MapBuffText` in `FindConfigValue` (`g_metadata.c`) | `wc3_api.map_buff_text_inherits_unset_fields_from_base_buff` |
| A map may encode an integral-valued real field such as `uhpm` as a W3U integer modification. Convert it to the metadata field's real type before binding the runtime row. | `ApplyMapObjectTypedField` (`g_metadata.c`) | `wc3_slk.map_unit_balance_overrides_stock_fields_and_custom_inheritance` |
| A missing `Researchbuttonpos` means `0,0` in the learn menu. | `ui_selectskill` (`s_selectskill.c`) | - |
| Hero command `Tip`/`Ubertip` are per-level lists. Live buttons show the learned rank, or level 1 before it is learned. | `G_BuildCommandButtonState` (`hud_unit.c`) | `wc3_spell.hero_command_tooltip_shows_only_the_learned_level` |

## Abilities

| Contract | Owner | Test |
| --- | --- | --- |
| `Channel` (`ANcl`) is a real spell. `DataB` is the target type (0 none, 1 unit, 2 point, 3 unit or point), `DataA` the follow-through time, and `DataC` bit 1 makes the button visible. The effect comes from map `SPELL_*` triggers. | `CAbilityChannel` (`s_area_spell.c`), `S_SpellTargetTypeForCode` (`s_spell.c`) | `wc3_spell.channel_target_type_follows_alias_datab` |
| Unit-or-point spells open a target mode where a unit click targets the unit and a ground click targets the point. Previously they were cast with no target, so `GetSpellTargetLoc` returned `(0,0)`. | `spell_cmd` (`s_spell.c`) | in-game: Channel with `DataB 3` |
| A live unit may have UnitData.targType=structure without isbldg. A structure spell mask accepts that effective target category or the existing live building flag. Use G_UnitTargetType to respect an uprooted Ancient. This does not confer building, vulnerability or corpse properties. | S_SpellAllowsAreaTarget | wc3_spell.channel_structure_target_*, wc3_ancient_root.spell_structure_filter_tracks_runtime_mode |
| Live spell target masks use the union of the authored organic and mechanical categories, independently of the movement plane, invulnerability and relation filters. Selecting a unit for a unit-or-point spell must keep the entity target; a ground click is not a substitute. Corpse masks are separate. | `S_SpellAllowsAreaTarget` | `wc3_spell.material_mask_*` |
| Item bonus abilities (`AIat`, `AIde`, `AIml`, attribute bonuses, `Arel`) also apply when a script adds them to a unit: `UnitAddAbility` sends `A_ENABLE` and `UnitRemoveAbility` sends `A_DISABLE`. Maps build damage bonuses from bit-flag sets of such abilities. | `BZ_ITEM_BONUS_PROC` (`s_item_stats.c`) | `wc3_spell.item_attack_bonus_added_to_unit_applies_and_reverts`, `wc3_spell.item_life_regeneration_bonus_applies_and_reverts` |
| A granted legacy max-life bonus (AIml) applies its rank-one amount on enable. Rank writes do not resize the unit. Final removal subtracts the amount at the last rank and retains the difference in the existing permanent ledger. This includes shared book children at their last release. Ordinary inventory bonuses still reverse at rank one. | `S_DisableGrantedAbility`, `CAbilityMaxLifeBonus` | `wc3_jungle.granted_life_*` |
| A directly granted or book-supplied flat movement bonus (`AIms`) is looked up at the current rank, then combined with percentage modifiers and the existing speed limits. Removing it must not persistently change the base speed or grant movement to a stationary unit. | `granted_move_speed_bonus` in `s_move.c` | `wc3_jungle.granted_move_speed_*` |
| Poison and orb attacks use the owned alias, so a custom alias applies its own `BuffID` and duration. | `S_PoisonOnHit`, `S_OrbOnHit` | covered by poison/orb suites |
| Aura target token `player` limits recipients to the source's owner. Auras on runtime-added aliases (a dummy unit given `AOae` by script) reach recipients. | `aura_allows_target` (`s_hero_passives.c`) | `wc3_spell.runtime_added_aura_alias_buffs_owned_hero_only` |
| Frost Armor adds `DataB` armor through a status modifier and slows melee attackers with `Bfro` for the ability's `Dur`. | `CAbilityFrostArmor` and status-event dispatch (`s_ability_stubs.c`, `s_attack.c`) | `wc3_spell.frost_armor_alias_adds_armor_and_slows_melee_attackers` |
| Only the stock Demon Hunter forms (`Edmm`, `Eevm`) gain `AEmb`/`AEim`/`AEev` on Metamorphosis. A custom `AEme` alias morphs into its own form with that form's hero list. | `AbilityMetamorphosis_Execute` | `wc3_spell.custom_metamorphosis_form_does_not_gain_demon_hunter_skills` |
| Permanent Immolation (ANpi or Apig, including spell-book aliases) shares BEim storage, not toggle upkeep. Death suspends its timer, return to active ownership arms a fresh second, and removal releases the matching slot. | CAbilityImmolation | wc3_spell.immolation_passive_book_suspends_on_death_without_catchup, wc3_spell.immolation_removed_passive_never_runs_toggle_drain |

## JASS

| Contract | Owner | Test |
| --- | --- | --- |
| `GetUnitAbilityLevel(u, buff)` returns the buff level when the unit has that status; `UnitRemoveAbility(u, buff)` removes it. | `api_unit.h` | `wc3_api.ability_natives_read_and_remove_buff_rawcodes` |
| A group filter run inside a trigger action keeps `GetTriggerUnit()`; `GetFilterUnit()` is separate (`jassContext_t.filter_unit`). | `jass_evaluateboolexpr` (`jdo.c`) | `wc3_api.group_filter_keeps_trigger_unit_separate_from_filter_unit` |
| `And`/`Or`/`Not` composites, null triggers as no-ops, locals shadowing globals, `\"` escapes. | `jdo.c`, `jlex.c` | `wc3_api.boolexpr_composites_and_event_id`, `wc3_api.custom_map_jass_semantics` |
| Comment removal tracks escaped quotes inside JASS strings and preserves line breaks in line/block comments; otherwise a `//` comment after `\"` text can be parsed as code. | `jass_remove_comments` (`jdo.c`) | `wc3_jass_map.escaped_quotes_do_not_expose_trailing_line_comment` |
| `GetTriggerEventId` exposes the current event type, including player chat. | `api_trigger.h`, `g_commands.c` | `wc3_api.player_chat_fires_matching_triggers` |
| Legacy player-unit event numbering is selected from the parsed `EVENT_PLAYER_UNIT_SELL` initializer; unrecognized forms warn and use the modern layout. | `g_spawn.c`, `jdo.c` | `wc3_api.legacy_event_detection_reads_parsed_constant` |

## Runtime contracts for long-running custom scenarios

- A successful client smart-ground click publishes the original point and
  smart order for each accepting unit. A formation offset changes the
  destination, not the point seen by the trigger. Explicit move, attack and
  hold keep their own order IDs. A movement result alone is insufficient to
  test the event bridge. See `wc3_jungle.client_ground_orders_reach_point_triggers_and_keep_formation`.
- The human viewer is mapped by player number, not the index in the client array.
  Camera pan affects only that viewer; it does not create a follow controller.
  A map may freeze the day/night cycle by setting its time scale to zero.
- Timers are restartable unless explicitly destroyed. Collection is between
  frames with the VM idle, not inside a callback. Preserve aliases in JASS
  state including suspended locals, hash tables, timer dialogs and pending
  expiration events. Reused slots get distinct handle identities; saving and
  loading must not reset the lifetime. See `g_timer.c` and the pressure,
  collection and recycled-timer cases in `game/tests/t_hashtable.c`.
- Script-added ability ranks live on the added abilities, not in the limited
  learnable Hero slots. Spellbook grants follow the authored child list;
  inspect aliases independently when answering a buff-level query. Omitted
  or zero-valued modifiers need not imply a missing buff. Do not synthesize a
  rawcode when the script passes zero. See `t_ability_dispatch.c` and
  `wc3_jungle.virtual_aura_buffs_report_all_eligible_aliases_to_jass`.
- A unit's default active ability can point at a base spell while its
  static ability list grants a concrete variant. On spawn, honor an exact
  grant first. If the requested autocast is absent, accept only one distinct
  equipped autocast variant whose declared base equals that request. Never
  infer defaults from missing fields, a sibling or an ambiguous list. Keep
  the variant as the scheduler's rawcode so it supplies cost, duration and
  status modifiers. Do not synthesize ownership for scripts or manual
  toggles. See wc3_ability_dispatch.spawn_default* in t_ability_dispatch.c.
- Frost Armor variants registered with AB_AUTOCAST handle the modal switch
  and acquisition, not just manual execution and the melee response. Use
  the existing friendly-armor selection convention with the concrete
  grant's range, target mask (including self/notself), status capacity and
  cost. Skip existing shields on automatic acquisition; allow a valid
  manual refresh. This is not a map trigger or a claim about AI priority
  in a different client. See wc3_ability_dispatch.frost_armor_*.
- Pickup is an interaction, not a point order. Plan a path for the physical
  carrier so a wall corner accepted by the route can be walked by the unit.
  The pickup behavior still checks the actual item, capacity, permissions
  and original range. See wc3_items.pickup_routes_carrier_around_static_corner
  and wc3_items.pickup_order_moves_and_revalidates_item.
- A temporary target spell is a unit order, not a special case for the map.
  Resolve a live alias, not a removed entry from the type's ability list.
  The numeric orders for [Cripple and Slow](https://raw.githubusercontent.com/Retera/WarsmashModEngine/main/core/src/com/etheller/warsmash/viewer5/handlers/w3x/simulation/orders/OrderIds.java)
  are 852189 and 852075. Respect explicit friendly masks without making an
  ordinary enemy/neutral spell friendly. Reject a full status array unless
  there is a matching slot to refresh. Resolve learned ranks by exact code
  first, then a direct/inherited grant of that exact code. Keep the timed
  target state and its rank after removing the casting ability; a custom
  Slow marker uses its own movement and attack fields, not stock Bslo's
  movement path twice. See the target_alias cases in t_ability_dispatch.c.
- A timer can read a timed status before the entity sweep. Report only
  unexpired levels to JASS even if a status slot has not yet been retired.
  Physical slot lookup and the cleanup order are deliberately unchanged.
  See wc3_jungle.timer_reads_only_unexpired_statuses_before_entity_sweep.
- Keep fractional damage through events, sleeping contexts, secondary Bash
  hits and Pulverize rings. A callback may compare even a very small value.
  See [damage entry paths](unit-stat-modifiers.md#damage-paths-are-intentionally-distinct).
- Preserve subsequent call arguments after a boolean expression and parse
  signed decimal values in S2R. Verify the actual native inputs, not only the
  success of the parser.
- Attribute Bonus grants (Aamk) contribute DataA/B/C at the current rank
  to agility, intelligence and strength. DataD (Ihid) hides the command,
  not the effect. Base-only Hero writes keep the live bonuses. Verify a
  shared book grant, repeated rank changes, removal and a load in addition
  to the initial add. See the attribute cases in `game/tests/t_api.c`.
- A type can declare a Hero primary stat and start with all three base
  stats absent. Use the same Hero predicate at spawn, stat recomputation,
  XP, level transitions and shop accounting. A level gain and a strip
  apply opposite growth deltas to the current attributes; only initial
  setup should replace them with type defaults. See `wc3_jungle.sparse_hero_*`.
- Both JASS life setters use the active positive maximum for units. Apply
  it before publishing limit transitions, so repeated fractional healing
  cannot accumulate a hidden reserve or fire a greater-than-max event.
  Do not clamp all widget types or alter the damage commit path. See
  `wc3_jungle.script_life_sum_*`.
- A simulator sandbox path is a host filesystem path, not a map name. Create
  an independent short temporary filename in the destination directory
  before the atomic save rename. See `wc3_save.long_sandbox_path_preserves_atomic_overwrite`
  and `wc3_save.failed_overwrite_preserves_previous_committed_save`.

Save layouts for this revision: native 161, browser 21, JASS snapshot 12.
Use a fresh game; these changes do not migrate older saves. There is no
custom map name, win condition, hero pool, drop probability or AI policy in
the compatibility path.

## Presentation

- Script text tags use a 128-byte buffer, including the terminator, independent of the 96-byte multiboard value. For overlong input, end at a UTF-8 character boundary and omit incomplete color, reset and newline escapes. This does not translate missing WTS values or move overlapping tags. Tests: `wc3_api.texttag_rich_utf8_keeps_full_labels_and_complete_tokens` and `client_tent.texttag_updates_keep_identity_and_ignore_stale_removal`.

- World hover names a Hero by its proper name with a `LEVEL` line and shows the health bar only. `hover_value` carries the level with `ENT_HOVER_LABELED_VALUE`; the label is the nametag frame's tooltip.
- Options > Gameplay > Health Bars (or `cl_healthbars 1`) shows own and allied bars. Holding `[` shows friendly bars, `]` shows enemy bars, and either Alt key shows all visible unit bars including mana without names. Destructibles are excluded. The client reuses the game-authored hover layout.
- Enter opens a centered message prompt using the multiboard backdrop. Chat input and the prompt are client-local; the game supplies its layout and key binding.
- In-game menu labels come from `GlobalStrings.fdf` (`KEY_RESTART_MISSION`, `KEY_RETURN_TO_GAME`, `KEY_RESUME_GAME`).

## Diagnosis notes

- When a map effect "does nothing", check the trigger condition first. Several bugs above were a false condition, not a missing effect: a buff rawcode read as an ability level, `GetTriggerUnit()` replaced by the filter unit, or a spell event without a point.
- Map scripts often move a paused hero with `SetUnitX/Y` and `SetUnitFlyHeight` after adding and removing `Arav`. A hero flying toward the map centre means the spell event had no target point.

See also [DotA Custom-Map Playability](dota-map-playability.md) and [ability implementation](ability-implementation.md).
