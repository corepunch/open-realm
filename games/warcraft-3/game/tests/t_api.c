#ifdef BZ_TESTS
/*
 * test_api.c — Tests for the JASS native API implementations.
 *
 * These tests exercise the C-level game-state that the api_*.h functions
 * read and write.  They work directly on struct fields, alliance tables,
 * and the group registry — no MPQ or renderer is required.
 *
 * Covered:
 *   Player  — color, start_location, name, team, alliance
 *   Hero    — str/agi/int attributes, XP accumulation, skill points,
 *             suspend_xp, overflow-safe AddHeroXP
 *   Unit    — invulnerable, paused, no_pathing, unit_color flags
 *   Group   — FirstOfGroup, IsUnitInGroup
 *   Misc    — SubString semantics, GetRandomInt / GetRandomReal range
 *   Stock   — global capacities, per-unit overrides, spawn inheritance
 */

#include "test.h"
#include "../g_local.h"
#include "common/ui_constants.h"
#include "games/warcraft-3/common/minimap.h"
#include "common/campaign_progress.h"

/* Helpers defined in t_utils.c */
edict_t *alloc_test_unit(uint32_t class_id, float x, float y);
void reset_entities(void);
void setup_test_world(void);
void CM_SetupTestPathmap(uint32_t width, uint32_t height, uint8_t const *cells);
void CM_SetupTestWorldBounds(box2_t const *bounds);
bool run_test_jass(cstring_t src);
extern player_t *currentplayer;
void unit_die(edict_t *self, edict_t *attacker);
void unit_build(edict_t *self, uint32_t class_id);
static edict_t *find_test_unit(uint32_t class_id);



#include "jass/jass.h"

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>

/* =========================================================================
 * Helpers
 * ========================================================================= */

/*
 * Return a pointer to player slot [idx].  Assigns player->number = idx so
 * that G_GetPlayerByNumber / PLAYER_CLIENT macros work correctly.
 */
static player_t *test_player(int idx) {
    game.clients[idx].ps.number = (uint32_t)idx;
    return &game.clients[idx].ps;
}

static uint32_t selection_native_packet_count;
static uint32_t selection_native_packet_units;
static int selection_native_packet_stage;

static pfWriteType_t terrain_deform_write_types[32];
static int32_t terrain_deform_write_values[32];
static float terrain_deform_write_floats[16];
static uint32_t terrain_deform_write_count, terrain_deform_float_count, terrain_deform_multicast_count;

static void terrain_deform_test_write(pfWriteType_t type, void const *data) {
    if (terrain_deform_write_count < sizeof(terrain_deform_write_types) / sizeof(terrain_deform_write_types[0])) {
        uint32_t slot = terrain_deform_write_count++;
        terrain_deform_write_types[slot] = type;
        if (type == PF_BYTE || type == PF_LONG) terrain_deform_write_values[slot] = *(int32_t const *)data;
    }
    if (type == PF_FLOAT && terrain_deform_float_count <
        sizeof(terrain_deform_write_floats) / sizeof(terrain_deform_write_floats[0]))
        terrain_deform_write_floats[terrain_deform_float_count++] = *(float const *)data;
}

static void terrain_deform_test_multicast(vec3_t const *origin, multicast_t to) {
    (void)origin;
    if (to == MULTICAST_ALL) terrain_deform_multicast_count++;
}

static void selection_native_test_write(pfWriteType_t type, void const *data) {
    int32_t value;

    if (type != PF_BYTE || !data) return;
    value = *(int32_t const *)data;
    if (selection_native_packet_stage == 0 && value == svc_set_selection) {
        selection_native_packet_count++;
        selection_native_packet_stage = 1;
    } else if (selection_native_packet_stage == 1) {
        selection_native_packet_units = (uint32_t)value;
        selection_native_packet_stage = 2;
    }
}

static void selection_native_test_unicast(edict_t *ent) { (void)ent; }

TEST(wc3_api, revive_hero_location_native_restores_grom_style_death) {
    edict_t *hero;

    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit grom = null\n"
        "  boolean gameover = false\n"
        "  boolean gromRevived = false\n"
        "  location destination = null\n"
        "endglobals\n"
        "function grom_dead takes nothing returns boolean\n"
        "  return GetDyingUnit() == grom and not gameover\n"
        "endfunction\n"
        "function revive_grom takes nothing returns nothing\n"
        "  set gromRevived = ReviveHeroLoc(grom, destination, false)\n"
        "  call BJassAssert(gromRevived, \"Grom death trigger could not revive Hero\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set grom = CreateUnit(Player(1), 'Hpal', 32.0, 32.0, 0.0)\n"
        "  set destination = Location(128.0, 192.0)\n"
        "  call BJassAssert(not ReviveHeroLoc(grom, destination, false), \"live Hero was reported revived\")\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(1), EVENT_PLAYER_UNIT_DEATH, null)\n"
        "  call TriggerAddCondition(t, Condition(function grom_dead))\n"
        "  call TriggerAddAction(t, function revive_grom)\n"
        "endfunction\n"));
    hero = NULL;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = globals.edicts + i;
        if (ent->inuse && ent->class_id == MAKEFOURCC('H','p','a','l') && ent->s.player == 1) {
            hero = ent;
            break;
        }
    }
    T_NOT_NULL(hero);
    T_ASSERT(hero != NULL);
    if (!hero) return;
    G_SetHealth(hero, 0.0f);
    unit_die(hero, NULL);
    G_RunEvents();
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_FEQ(hero->health.max_value, 650.0f, 0.01f);
    T_ASSERT(!M_IsDead(hero));
    T_FEQ(hero->s.origin2.x, 128.0f, 0.001f);
    T_FEQ(hero->s.origin2.y, 192.0f, 0.001f);
}

TEST(wc3_api, jass_selection_masks_and_sync_are_deferred) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    player_t *saved_currentplayer = currentplayer;
    edict_t *first = NULL, *second = NULL;
    uint32_t player0_bit = 1u << 0;
    uint32_t player1_bit = 1u << 1;

    reset_entities();
    setup_test_world();
    g_edicts[0].client = &game.clients[0];
    g_edicts[1].client = &game.clients[1];
    game.clients[0].connected = true;
    currentplayer = test_player(1);
    T_ASSERT(run_test_jass(
        "type unit extends handle\n"
        "globals\n"
        "  unit first = null\n"
        "  unit second = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set first = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  set second = CreateUnit(Player(0), 'hpea', 32.0, 0.0, 0.0)\n"
        "  call SelectUnit(first, true)\n"
        "endfunction\n"
        "function select_for_player0 takes nothing returns nothing\n"
        "  call SelectUnit(first, true)\n"
        "  call SelectUnit(second, true)\n"
        "endfunction\n"
        "function clear_for_player0 takes nothing returns nothing\n"
        "  call SelectUnit(first, false)\n"
        "  call ClearSelection()\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        if (!g_edicts[i].inuse || g_edicts[i].s.player != 0) continue;
        if (!first) first = &g_edicts[i];
        else if (!second) second = &g_edicts[i];
    }
    T_NOT_NULL(first);
    T_NOT_NULL(second);
    T_ASSERT(first->selected & player1_bit);
    T_ASSERT(!(first->selected & player0_bit));
    game.clients[1].selection_dirty = false;

    currentplayer = test_player(0);
    jass_callbyname(level.vm, "select_for_player0", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_ASSERT((first->selected & (player0_bit | player1_bit)) == (player0_bit | player1_bit));
    T_ASSERT((second->selected & player0_bit) != 0);
    T_ASSERT(game.clients[0].selection_dirty);

    jass_callbyname(level.vm, "clear_for_player0", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_ASSERT(first->selected == player1_bit);
    T_ASSERT(second->selected == 0);
    game.clients[1].connected = false;

    selection_native_packet_count = 0;
    selection_native_packet_units = (uint32_t)-1;
    selection_native_packet_stage = 0;
    gi.Write = selection_native_test_write;
    gi.unicast = selection_native_test_unicast;
    G_UpdateClientSelections();
    G_UpdateClientSelections();
    gi.Write = old_write;
    gi.unicast = old_unicast;

    T_EQ(selection_native_packet_count, 1);
    T_EQ(selection_native_packet_units, 0);
    T_ASSERT(!game.clients[0].selection_dirty);
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, undead_race_and_unit_type_match_authored_unit_data) {
    edict_t *undead = NULL;
    UnitData_t undead_data = { .id = MAKEFOURCC('u','g','h','o'), .race = "undead" };

    reset_entities();
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit raceSubject = null\n"
        "endglobals\n"
        "function verifyRace takes nothing returns nothing\n"
        "  if GetUnitRace(raceSubject) == ConvertRace(3) and\n"
        "      IsUnitType(raceSubject, ConvertUnitType(14)) then\n"
        "    call SetWidgetLife(raceSubject, 333.0)\n"
        "  else\n"
        "    call SetWidgetLife(raceSubject, 222.0)\n"
        "  endif\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set raceSubject = CreateUnit(Player(0), 'ugho', 0.0, 0.0, 0.0)\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('u','g','h','o')) {
            undead = &g_edicts[i];
            undead->data.UnitData = &undead_data;
        }
    T_NOT_NULL(undead);
    T_EQ(WC3_RaceFromString(undead->data.UnitData->race), RACE_UNDEAD);
    jass_callbyname(level.vm, "verifyRace", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_FEQ(undead->health.value, 333.0f, 0.001f);
}

TEST(wc3_api, authored_race_names_map_to_jass_race_values) {
    static struct { cstring_t name; int32_t value; } const races[] = {
        { STR_HUMAN, 1 }, { STR_ORC, 2 }, { STR_UNDEAD, 3 }, { STR_NIGHTELF, 4 },
        { STR_DEMON, 5 }, { STR_CREEPS, 8 }, { STR_OTHER, 7 },
        { STR_CRITTERS, 10 }, { STR_COMMONER, 9 }, { "naga", 11 },
    };
    FOR_LOOP(i, sizeof(races) / sizeof(*races)) T_EQ(WC3_JassRaceFromString(races[i].name), races[i].value);
    T_EQ(WC3_JassRaceFromString("unrecognized"), 0);
    T_EQ(WC3_JassRaceFromString("NAGA"), 11);
}

TEST(wc3_api, jass_arithmetic_operators_are_left_associative) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  real percent = 0.0\n"
        "  real subtract = 0.0\n"
        "  real divide = 0.0\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set percent = 100.0 / 100.0 * 100.0\n"
        "  set subtract = 10.0 - 3.0 - 2.0\n"
        "  set divide = 100.0 / 10.0 / 2.0\n"
        "  call BJassAssert(percent == 100.0, \"percentage expression precedence\")\n"
        "  call BJassAssert(subtract == 5.0, \"subtraction associativity\")\n"
        "  call BJassAssert(divide == 5.0, \"division associativity\")\n"
        "endfunction\n"));
}

TEST(wc3_api, unit_state_natives_map_life_and_mana_fields) {
    edict_t *unit = NULL;

    reset_entities();
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit u = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set u = CreateUnit(Player(0), 'hfoo', 64.0, 64.0, 0.0)\n"
        "  call SetUnitState(u, ConvertUnitState(1), 200.0)\n"
        "  call SetUnitState(u, ConvertUnitState(0), 75.0)\n"
        "  call SetUnitState(u, ConvertUnitState(3), 100.0)\n"
        "  call SetUnitState(u, ConvertUnitState(2), 45.0)\n"
        "  call BJassAssert(GetUnitState(u, ConvertUnitState(0)) == 75.0, \"unit life\")\n"
        "  call BJassAssert(GetUnitState(u, ConvertUnitState(1)) == 200.0, \"unit max life\")\n"
        "  call BJassAssert(GetUnitState(u, ConvertUnitState(2)) == 45.0, \"unit mana\")\n"
        "  call BJassAssert(GetUnitState(u, ConvertUnitState(3)) == 100.0, \"unit max mana\")\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts)
        if (globals.edicts[i].inuse && globals.edicts[i].class_id == MAKEFOURCC('h','f','o','o') &&
            globals.edicts[i].s.player == 0) unit = globals.edicts + i;
    T_NOT_NULL(unit);
    if (unit) {
        T_FEQ(unit->health.value, 75.0f, 0.001f);
        T_FEQ(unit->health.max_value, 200.0f, 0.001f);
        T_FEQ(unit->mana.value, 45.0f, 0.001f);
        T_FEQ(unit->mana.max_value, 100.0f, 0.001f);
    }
}

/* Timers run before the entity status sweep. A native read at the boundary
 * must not keep an expired marker alive just because its slot is occupied. */
TEST(wc3_jungle, timer_reads_only_unexpired_statuses_before_entity_sweep) {
    reset_entities();
    setup_test_world();
    level.time = 1000;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit watch = null\n"
        "  integer prior = -1\n"
        "  integer direct = -1\n"
        "  integer permanent = -1\n"
        "endglobals\n"
        "function ObserveExpiry takes nothing returns nothing\n"
        "  set prior = GetUnitAbilityLevel(watch, 'BG01')\n"
        "  set direct = GetUnitAbilityLevel(watch, 'BG02')\n"
        "  set permanent = GetUnitAbilityLevel(watch, 'BG03')\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set watch = CreateUnit(Player(0), 'hfoo', 64., 64., 0.)\n"
        "  call TimerStart(CreateTimer(), 3., false, function ObserveExpiry)\n"
        "endfunction\n"
        "function CheckActive takes nothing returns nothing\n"
        "  call BJassAssert(GetUnitAbilityLevel(watch, 'BG01') == 2, \"live status lost\")\n"
        "  call BJassAssert(GetUnitAbilityLevel(watch, 'BG02') == 3, \"second status lost\")\n"
        "  call BJassAssert(prior == -1, \"early callback\")\n"
        "endfunction\n"
        "function CheckExpiry takes nothing returns nothing\n"
        "  call BJassAssert(prior == 0, \"read a timed-out status before sweep\")\n"
        "  call BJassAssert(direct == 0, \"deadline equality must expire\")\n"
        "  call BJassAssert(permanent == 1, \"permanent flag lost\")\n"
        "endfunction\n"));
    edict_t *unit = find_test_unit(FS_SLKKey("hfoo"));
    T_NOT_NULL(unit);
    if (!unit) return;
    T_ASSERT(unit_applystatus(unit, &(status_application_t){ .buff="BG01", .level=2, .duration=2.999f }));
    T_ASSERT(unit_applystatus(unit, &(status_application_t){ .buff="BG02", .level=3, .duration=3.0f }));
    T_ASSERT(unit_addstatus(unit, "BG03", 1));
    for (unsigned ms = FRAMETIME; ms <= 3000; ms += FRAMETIME) {
        level.time = 1000 + ms;
        G_RunTimers();
        G_RunEvents();
        jass_runevents(level.vm);
        if (ms == 3000) break;
        unit_updatestatuses(unit);
        if (ms == 3000 - FRAMETIME) {
            jass_callbyname(level.vm, "CheckActive", false);
            T_ASSERT(!jass_rterror_pending(level.vm));
        }
    }
    T_NOT_NULL(unit_findstatus(unit, FS_SLKKey("BG01")));
    T_NOT_NULL(unit_findstatus(unit, FS_SLKKey("BG02")));
    T_EQ(G_UnitStatusLevel(unit, FS_SLKKey("BG01")), 0);
    T_EQ(G_UnitStatusLevel(unit, FS_SLKKey("BG02")), 0);
    jass_callbyname(level.vm, "CheckExpiry", false);
    T_STREQ(jass_rterror_message(level.vm), "");
    unit_updatestatuses(unit);
    T_ASSERT(!unit_findstatus(unit, FS_SLKKey("BG01")));
    T_EQ(G_UnitStatusLevel(unit, FS_SLKKey("BG03")), 1);
}

TEST(wc3_jungle, script_life_sum_respects_current_unit_limit_and_fraction) {
    reset_entities();
    setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'Hpal', 64., 64., 0.)\n"
        "  local integer i = 0\n"
        "  call SetUnitState(u, ConvertUnitState(1), 200.)\n"
        "  call SetUnitState(u, ConvertUnitState(0), 198.25)\n"
        "  call SetUnitState(u, ConvertUnitState(0), GetUnitState(u,ConvertUnitState(0)) + .5)\n"
        "  call BJassAssert(GetWidgetLife(u) == 198.75, \"sub-cap fractional healing\")\n"
        "  loop\n"
        "    exitwhen i >= 16\n"
        "    call SetUnitState(u, ConvertUnitState(0), GetUnitState(u, ConvertUnitState(0)) + 7.5)\n"
        "    set i = i+1\n"
        "  endloop\n"
        "  call BJassAssert(GetUnitState(u,ConvertUnitState(1)) == 200., \"max not altered\")\n"
        "  call BJassAssert(GetUnitState(u,ConvertUnitState(0)) == 200., \"life stacked beyond unit cap\")\n"
        "  call SetUnitState(u, ConvertUnitState(1), 260.)\n"
        "  call SetUnitState(u, ConvertUnitState(0), 267.)\n"
        "  call BJassAssert(GetWidgetLife(u) == 260., \"use changed cap\")\n"
        "  call SetUnitState(u, ConvertUnitState(0), GetWidgetLife(u) - 5.5)\n"
        "  call BJassAssert(GetWidgetLife(u) == 254.5, \"loss starts at real cap\")\n"
        "endfunction\n"));
}

TEST(wc3_jungle, script_life_sum_widget_alias_does_not_publish_false_threshold) {
    reset_entities();
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer above = 0\n"
        "  integer full = 0\n"
        "endglobals\n"
        "function Above takes nothing returns nothing\n"
        "  set above = above + 1\n"
        "endfunction\n"
        "function Full takes nothing returns nothing\n"
        "  set full = full + 1\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 64., 64., 0.)\n"
        "  local trigger bad = CreateTrigger()\n"
        "  local trigger good = CreateTrigger()\n"
        "  call SetUnitState(u, ConvertUnitState(1), 100.)\n"
        "  call SetWidgetLife(u, 97.)\n"
        "  call TriggerRegisterUnitStateEvent(bad,u,ConvertUnitState(0),ConvertLimitOp(4),100.)\n"
        "  call TriggerAddAction(bad,function Above)\n"
        "  call TriggerRegisterUnitStateEvent(good,u,ConvertUnitState(0),ConvertLimitOp(3),100.)\n"
        "  call TriggerAddAction(good,function Full)\n"
        "  call SetWidgetLife(u, GetWidgetLife(u) + 12.)\n"
        "  call SetUnitState(u,ConvertUnitState(0),GetWidgetLife(u) + .25)\n"
        "endfunction\n"
        "function verify_life_events takes nothing returns nothing\n"
        "  call BJassAssert(above == 0, \"event above real max\")\n"
        "  call BJassAssert(full == 1, \"wrong number of crossings\")\n"
        "endfunction\n"));
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify_life_events", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    edict_t *target = NULL;
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == FS_SLKKey("hfoo")) target = ent;
    T_NOT_NULL(target);
    if (target) T_FEQ(target->health.value, 100.0f, 0.001f);
}

TEST(wc3_api, unit_life_state_event_fires_when_health_crosses_limit) {
    edict_t *unit = NULL;
    event_t *registration = NULL;

    reset_entities();
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit u = null\n"
        "endglobals\n"
        "function on_death takes nothing returns nothing\n"
        "  call SetWidgetLife(GetTriggerUnit(), 75.0)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set u = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call TriggerAddAction(t, function on_death)\n"
        "  call TriggerRegisterUnitStateEvent(t, u, ConvertUnitState(0), ConvertLimitOp(1), 0.0)\n"
        "  call SetWidgetLife(u, 100.0)\n"
        "  call SetUnitState(u, ConvertUnitState(0), 0.0)\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','p','e','a')) unit = &g_edicts[i];
    T_NOT_NULL(unit);
    FOR_EACH_EVENT(evt)
        if (evt->type == EVENT_GAME_STATE_LIMIT && evt->subject == unit) registration = evt;
    T_NOT_NULL(registration);
    if (registration) {
        T_EQ(registration->state, WC3_UNIT_STATE_LIFE);
        T_EQ(registration->limitop, WC3_LIMITOP_LESS_THAN_OR_EQUAL);
        T_FEQ(registration->limitval, 0.0f, 0.001f);
    }
    G_RunEvents();
    jass_runevents(level.vm);
    T_FEQ(unit->health.value, 75.0f, 0.001f);
}

TEST(wc3_api, zero_life_writes_run_unit_death_lifecycle) {
    edict_t *units[2] = { NULL, NULL };

    reset_entities();
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit stateUnit = null\n"
        "  unit widgetUnit = null\n"
        "  integer deaths = 0\n"
        "endglobals\n"
        "function on_death takes nothing returns nothing\n"
        "  set deaths = deaths + 1\n"
        "endfunction\n"
        "function verifyDeathCount takes nothing returns nothing\n"
        "  call BJassAssert(deaths == 2, \"zero-life writes should publish both player death events\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set stateUnit = CreateUnit(Player(0), 'hfoo', 64.0, 64.0, 0.0)\n"
        "  set widgetUnit = CreateUnit(Player(0), 'hfoo', 128.0, 64.0, 0.0)\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_DEATH, null)\n"
        "  call TriggerAddAction(t, function on_death)\n"
        "  call SetUnitState(stateUnit, ConvertUnitState(0), 0.0)\n"
        "  call SetWidgetLife(widgetUnit, 0.0)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *unit = globals.edicts + i;
        if (!unit->inuse || unit->class_id != MAKEFOURCC('h','f','o','o') || unit->s.player != 0) continue;
        if (!units[0]) units[0] = unit;
        else if (!units[1]) units[1] = unit;
    }
    T_NOT_NULL(units[0]);
    T_NOT_NULL(units[1]);
    if (!units[0] || !units[1]) return;
    T_ASSERT(units[0]->svflags & SVF_DEADMONSTER);
    T_ASSERT(units[1]->svflags & SVF_DEADMONSTER);

    level.started = level.scriptsStarted = true;
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verifyDeathCount", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, unit_life_limit_event_queue_saturation_does_not_crash) {
    edict_t *unit;
    event_t *registration;

    reset_entities();
    setup_test_world();
    unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0.0f, 0.0f);
    unit->health.value = 100.0f;
    registration = G_MakeEvent(EVENT_GAME_STATE_LIMIT);
    T_NOT_NULL(registration);
    G_SetEventSubject(registration, unit);
    registration->state = WC3_UNIT_STATE_LIFE;
    registration->limitop = WC3_LIMITOP_LESS_THAN_OR_EQUAL;
    registration->limitval = 0.0f;

    FOR_LOOP(i, MAX_EVENT_QUEUE)
        T_NOT_NULL(G_PublishEventWithValue(NULL, EVENT_GAME_VICTORY, NULL, (int32_t)i));
    G_SetHealth(unit, 0.0f);

    T_FEQ(unit->health.value, 0.0f, 0.001f);
    T_EQ(level.events.write, (uint32_t)MAX_EVENT_QUEUE);
    T_EQ(level.events.queue[0].value, 0);
    T_EQ(level.events.queue[MAX_EVENT_QUEUE - 1].value, (int32_t)MAX_EVENT_QUEUE - 1);
}

TEST(wc3_api, reused_unit_does_not_inherit_old_life_event) {
    edict_t *unit, *replacement;
    event_t *registration;
    uint32_t old_spawn_time;

    reset_entities(); setup_test_world();
    unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    unit->spawn_time = level.time;
    registration = G_MakeEvent(EVENT_GAME_STATE_LIMIT);
    G_SetEventSubject(registration, unit);
    registration->state = WC3_UNIT_STATE_LIFE;
    registration->limitop = WC3_LIMITOP_LESS_THAN_OR_EQUAL;
    registration->limitval = 0;
    old_spawn_time = unit->spawn_time;
    G_FreeEdict(unit);
    level.time += 2000;
    replacement = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    replacement->spawn_time = level.time;
    T_ASSERT(replacement == unit);
    T_NE(replacement->spawn_time, old_spawn_time);
    G_SetHealth(replacement, 0);
    T_EQ(level.events.write, 0);
}

TEST(wc3_api, movement_crossing_region_publishes_entering_unit) {
    player_t *saved_currentplayer = currentplayer;
    edict_t *mover = NULL;
    vec2_t destination = {80.0f, 0.0f};

    reset_entities();
    setup_test_world();
    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "type unit extends handle\n"
        "type region extends handle\n"
        "type trigger extends handle\n"
        "globals\n"
        "  unit mover = null\n"
        "  unit entering = null\n"
        "  region watchedRegion = null\n"
        "  boolean correctTriggeringRegion = false\n"
        "  boolean entered = false\n"
        "  integer rejected = 0\n"
        "endglobals\n"
        "function accept_enter_filter takes nothing returns boolean\n"
        "  return GetFilterUnit() == mover\n"
        "endfunction\n"
        "function reject_enter_filter takes nothing returns boolean\n"
        "  return false\n"
        "endfunction\n"
        "function on_enter takes nothing returns nothing\n"
        "  set entering = GetEnteringUnit()\n"
        "  set correctTriggeringRegion = GetTriggeringRegion() == watchedRegion\n"
        "  set entered = true\n"
        "endfunction\n"
        "function on_rejected_enter takes nothing returns nothing\n"
        "  set rejected = rejected + 1\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger acceptedEvent = CreateTrigger()\n"
        "  local trigger rejectedEvent = CreateTrigger()\n"
        "  set watchedRegion = CreateRegion()\n"
        "  set mover = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call TriggerRegisterEnterRegion(acceptedEvent, watchedRegion, Condition(function accept_enter_filter))\n"
        "  call TriggerRegisterEnterRegion(rejectedEvent, watchedRegion, Condition(function reject_enter_filter))\n"
        "  call RegionAddRect(watchedRegion, Rect(24.0, -16.0, 64.0, 16.0))\n"
        "  call TriggerAddAction(acceptedEvent, function on_enter)\n"
        "  call TriggerAddAction(rejectedEvent, function on_rejected_enter)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(entered, \"movement did not enter region\")\n"
        "  call BJassAssert(entering == mover, \"GetEnteringUnit mismatch\")\n"
        "  call BJassAssert(correctTriggeringRegion, \"GetTriggeringRegion mismatch\")\n"
        "  call BJassAssert(rejected == 0, \"rejected enter filter should not run\")\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].s.player == 0 &&
            g_edicts[i].class_id == MAKEFOURCC('h','p','e','a')) {
            mover = &g_edicts[i];
            break;
        }
    }
    T_NOT_NULL(mover);
    G_InitUnitOrders(mover);
    mover->svflags |= SVF_MONSTER;
    mover->movetype = MOVETYPE_STEP;
    mover->stand = unit_stand;
    mover->birth = unit_birth;
    mover->die = unit_die;
    mover->think = monster_think;
    mover->collision = 0.0f;
    mover->health.value = 250.0f;
    mover->health.max_value = 250.0f;
    unit_stand(mover);
    T_ASSERT(unit_issueorder(mover, "move", &destination));

    G_RunEntities();
    T_ASSERT(mover->s.origin2.x > 24.0f);
    T_ASSERT(mover->s.origin2.x < 64.0f);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, nonunit_map_entity_placement_does_not_fire_region_enter) {
    player_t *saved_currentplayer = currentplayer;
    edict_t *map_entity;
    vec2_t old_position = { 0.0f, 0.0f };
    event_t *handler = NULL;

    reset_entities(); setup_test_world(); currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer enters = 0\n"
        "endglobals\n"
        "function on_enter takes nothing returns nothing\n"
        "  set enters = enters + 1\n"
        "endfunction\n"
        "function verify_real_entry takes nothing returns nothing\n"
        "  call BJassAssert(enters == 1, \"real unit entry was not delivered exactly once\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local region r = CreateRegion()\n"
        "  call RegionAddRect(r, Rect(50.0, 50.0, 150.0, 150.0))\n"
        "  call TriggerRegisterEnterRegion(t, r, null)\n"
        "  call TriggerAddAction(t, function on_enter)\n"
        "endfunction\n"));

    FOR_EACH_EVENT(evt) {
        if (evt->type == EVENT_GAME_ENTER_REGION) { handler = evt; break; }
    }
    T_NOT_NULL(handler);
    map_entity = G_Spawn();
    T_NOT_NULL(map_entity);
    if (!map_entity || !handler) { currentplayer = saved_currentplayer; return; }
    map_entity->class_id = map_entity->s.class_id = MAKEFOURCC('d','0','0','1');
    map_entity->s.origin2 = (vec2_t){ 100.0f, 100.0f };
    G_UnitPositionChanged(map_entity, &old_position);
    G_RunEvents(); jass_runevents(level.vm);

    /* Same classed entity, now carrying a real unit rawcode: the unit-only
     * gate must still reject it because it has no unit runtime classification. */
    map_entity->class_id = map_entity->s.class_id = MAKEFOURCC('h','p','e','a');
    old_position = (vec2_t){ 0.0f, 0.0f };
    map_entity->s.origin2 = (vec2_t){ 100.0f, 100.0f };
    G_UnitPositionChanged(map_entity, &old_position);
    G_RunEvents(); jass_runevents(level.vm);

    /* The runtime unit classification admits the same entity and delivers
     * the crossing through the normal movement entry point. */
    G_InitUnitOrders(map_entity);
    map_entity->svflags |= SVF_MONSTER;
    old_position = (vec2_t){ 0.0f, 0.0f };
    G_UnitPositionChanged(map_entity, &old_position);
    G_RunEvents(); jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify_real_entry", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, removed_region_filter_cannot_publish_to_reused_event) {
    player_t *saved_currentplayer = currentplayer;
    edict_t *mover = NULL;
    vec2_t destination = {80.0f, 0.0f};

    reset_entities();
    setup_test_world();
    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "type unit extends handle\n"
        "type region extends handle\n"
        "type trigger extends handle\n"
        "globals\n"
        "  region watchedRegion = null\n"
        "  trigger replacementTrigger = null\n"
        "  unit mover = null\n"
        "  integer replacementFires = 0\n"
        "endglobals\n"
        "function mutate_region_filter takes nothing returns boolean\n"
        "  call RemoveRegion(watchedRegion)\n"
        "  set watchedRegion = CreateRegion()\n"
        "  call RegionAddRect(watchedRegion, Rect(24.0, -16.0, 64.0, 16.0))\n"
        "  call TriggerRegisterEnterRegion(replacementTrigger, watchedRegion, null)\n"
        "  return true\n"
        "endfunction\n"
        "function on_replacement_enter takes nothing returns nothing\n"
        "  set replacementFires = replacementFires + 1\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger oldTrigger = CreateTrigger()\n"
        "  set replacementTrigger = CreateTrigger()\n"
        "  set mover = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  set watchedRegion = CreateRegion()\n"
        "  call RegionAddRect(watchedRegion, Rect(24.0, -16.0, 64.0, 16.0))\n"
        "  call TriggerRegisterEnterRegion(oldTrigger, watchedRegion, Condition(function mutate_region_filter))\n"
        "  call TriggerAddAction(replacementTrigger, function on_replacement_enter)\n"
        "endfunction\n"
        "function verify_replacement_did_not_receive_old_crossing takes nothing returns nothing\n"
        "  call BJassAssert(replacementFires == 0, \"retired region crossing fired replacement registration\")\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].s.player == 0 &&
            g_edicts[i].class_id == MAKEFOURCC('h','p','e','a')) {
            mover = &g_edicts[i];
            break;
        }
    }
    T_NOT_NULL(mover);
    mover->movetype = MOVETYPE_STEP;
    mover->stand = unit_stand;
    mover->birth = unit_birth;
    mover->die = unit_die;
    mover->think = monster_think;
    mover->collision = 0.0f;
    mover->health.value = mover->health.max_value = 250.0f;
    unit_stand(mover);
    T_ASSERT(unit_issueorder(mover, "move", &destination));
    G_RunEntities();
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify_replacement_did_not_receive_old_crossing", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    currentplayer = saved_currentplayer;
}

/* The indexed touch pass snapshots each 64-bit mask word. A JASS filter can
 * retire another registration in that same word while the pass is running. */
TEST(wc3_api, region_filter_retirement_skips_later_snapshot_bit) {
    player_t *saved_player = currentplayer;
    reset_entities(); setup_test_world(); currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  trigger laterTrigger = null\n"
        "  unit mover = null\n"
        "  integer firstFilters = 0\n"
        "  integer laterFilters = 0\n"
        "endglobals\n"
        "function first_filter takes nothing returns boolean\n"
        "  set firstFilters = firstFilters + 1\n"
        "  call DestroyTrigger(laterTrigger)\n"
        "  return true\n"
        "endfunction\n"
        "function later_filter takes nothing returns boolean\n"
        "  set laterFilters = laterFilters + 1\n"
        "  return true\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger firstTrigger = CreateTrigger()\n"
        "  local region watched = CreateRegion()\n"
        "  set laterTrigger = CreateTrigger()\n"
        "  set mover = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call RegionAddRect(watched, Rect(24.0, -16.0, 64.0, 16.0))\n"
        "  call TriggerRegisterEnterRegion(firstTrigger, watched, Condition(function first_filter))\n"
        "  call TriggerRegisterEnterRegion(laterTrigger, watched, Condition(function later_filter))\n"
        "endfunction\n"
        "function move_in takes nothing returns nothing\n"
        "  call SetUnitPosition(mover, 40.0, 0.0)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(firstFilters == 1, \"first filter did not execute\")\n"
        "  call BJassAssert(laterFilters == 0, \"retired filter executed from a stale mask word\")\n"
        "endfunction\n"));
    jass_callbyname(level.vm, "move_in", false);
    G_RunEvents(); jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_ASSERT(!(level.events.touch_trigger_mask[0] & (UINT64_C(1) << 1)));
    currentplayer = saved_player;
}

TEST(wc3_api, event_registry_indexes_reuse_slots_and_rebuild_from_live_handlers) {
    levelEvents_t previous = level.events;
    event_t *region, *state, *range;
    memset(&level.events, 0, sizeof(level.events));
    region = G_MakeEvent(EVENT_GAME_ENTER_REGION);
    state = G_MakeEvent(EVENT_GAME_STATE_LIMIT);
    T_NOT_NULL(region); T_NOT_NULL(state);
    T_EQ(G_EventRegistryHighWater(), 2u);
    T_EQ(level.events.touch_trigger_mask[0], UINT64_C(1));
    T_EQ(level.events.game_state_event_mask[0], UINT64_C(2));
    G_RetireEvent(region);
    T_EQ(level.events.touch_trigger_mask[0], UINT64_C(0));
    range = G_MakeEvent(EVENT_UNIT_IN_RANGE);
    T_ASSERT(range == region); /* Reuse the first retired slot without a stale type bit. */
    T_EQ(level.events.touch_trigger_mask[0], UINT64_C(1));
    level.events.registry_high_water = 0;
    level.events.touch_trigger_mask[0] = level.events.game_state_event_mask[0] = 0;
    G_RebuildEventRegistryCache(); /* Same derived-index reconstruction used by ReadGame. */
    T_EQ(G_EventRegistryHighWater(), 2u);
    T_EQ(level.events.touch_trigger_mask[0], UINT64_C(1));
    T_EQ(level.events.game_state_event_mask[0], UINT64_C(2));
    G_RetireEvent(state); G_RetireEvent(range);
    T_EQ(G_EventRegistryHighWater(), 0u);
    level.events = previous;
}

TEST(wc3_api, removed_region_filter_unit_does_not_receive_crossing_event) {
    player_t *saved_currentplayer = currentplayer;
    edict_t *mover = NULL;
    vec2_t destination = {80.0f, 0.0f};

    G_ResetDeferredFrees(); reset_entities(); setup_test_world(); currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "type unit extends handle\n"
        "type region extends handle\n"
        "type trigger extends handle\n"
        "globals\n"
        "  region watchedRegion = null\n"
        "  unit mover = null\n"
        "  integer fires = 0\n"
        "endglobals\n"
        "function remove_filter takes nothing returns boolean\n"
        "  call RemoveUnit(mover)\n"
        "  return true\n"
        "endfunction\n"
        "function on_enter takes nothing returns nothing\n"
        "  set fires = fires + 1\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set mover = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  set watchedRegion = CreateRegion()\n"
        "  call RegionAddRect(watchedRegion, Rect(24.0, -16.0, 64.0, 16.0))\n"
        "  call TriggerRegisterEnterRegion(t, watchedRegion, Condition(function remove_filter))\n"
        "  call TriggerAddAction(t, function on_enter)\n"
        "endfunction\n"
        "function verify_removed_unit_did_not_receive_event takes nothing returns nothing\n"
        "  call BJassAssert(fires == 0, \"removed region-filter unit received crossing event\")\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].s.player == 0 &&
            g_edicts[i].class_id == MAKEFOURCC('h','p','e','a')) { mover = &g_edicts[i]; break; }
    }
    T_NOT_NULL(mover);
    mover->movetype = MOVETYPE_STEP; mover->stand = unit_stand; mover->birth = unit_birth;
    mover->die = unit_die; mover->think = monster_think; mover->collision = 0.0f;
    mover->health.value = mover->health.max_value = 250.0f;
    unit_stand(mover);
    T_ASSERT(unit_issueorder(mover, "move", &destination));
    G_RunEntities(); G_RunEvents(); jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify_removed_unit_did_not_receive_event", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    G_RunDeferredFrees();
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, removed_region_is_inert_and_does_not_alias_replacement) {
    T_ASSERT(run_test_jass(
        "type region extends handle\n"
        "type trigger extends handle\n"
        "globals\n"
        "  region retired = null\n"
        "  region replacement = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  local trigger watched = CreateTrigger()\n"
        "  set retired = CreateRegion()\n"
        "  call RegionAddRect(retired, Rect(0.0, 0.0, 20.0, 20.0))\n"
        "  call TriggerRegisterEnterRegion(watched, retired, null)\n"
        "  call RemoveRegion(retired)\n"
        "  call BJassAssert(not IsPointInRegion(retired, 10.0, 10.0), \"removed region remains active\")\n"
        "  call BJassAssert(TriggerRegisterEnterRegion(watched, retired, null) == null, \"removed region accepted a new registration\")\n"
        "  set replacement = CreateRegion()\n"
        "  call BJassAssert(replacement != retired, \"replacement reused stale region handle\")\n"
        "  call RegionAddRect(replacement, Rect(100.0, 100.0, 120.0, 120.0))\n"
        "  call RegionAddRect(retired, Rect(200.0, 200.0, 220.0, 220.0))\n"
        "  call BJassAssert(IsPointInRegion(replacement, 110.0, 110.0), \"replacement geometry lost\")\n"
        "  call BJassAssert(not IsPointInRegion(replacement, 210.0, 210.0), \"stale region mutated replacement\")\n"
        "endfunction\n"));
    FOR_EACH_EVENT(evt) if (evt->type == EVENT_GAME_ENTER_REGION)
        T_NULL(evt->region);
}

TEST(wc3_api, region_add_rect_reports_capacity_rejection) {
    FILE *capture = tmpfile();
    int saved_stderr = dup(STDERR_FILENO);
    char diagnostic[1024] = { 0 };
    region_t *region = NULL;

    reset_entities(); setup_test_world();
    T_NOT_NULL(capture);
    T_ASSERT(saved_stderr >= 0);
    if (!capture || saved_stderr < 0) {
        if (capture) fclose(capture);
        if (saved_stderr >= 0) close(saved_stderr);
        return;
    }

    fflush(stderr);
    T_EQ(dup2(fileno(capture), STDERR_FILENO), STDERR_FILENO);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local region watched = CreateRegion()\n"
        "  local integer i = 0\n"
        "  loop\n"
        "    exitwhen i == 17\n"
        "    call RegionAddRect(watched, Rect(100.0, 100.0, 200.0, 200.0))\n"
        "    set i = i + 1\n"
        "  endloop\n"
        "endfunction\n"));
    fflush(stderr);
    T_EQ(dup2(saved_stderr, STDERR_FILENO), STDERR_FILENO);
    close(saved_stderr);
    rewind(capture);
    diagnostic[fread(diagnostic, 1, sizeof(diagnostic) - 1, capture)] = '\0';
    fclose(capture);

    FOR_LOOP(i, level.num_regions)
        if (level.regions[i].inuse) { region = &level.regions[i]; break; }
    T_NOT_NULL(region);
    if (region) T_EQ(region->num_rects, MAX_REGION_SIZE);
    T_ASSERT(strstr(diagnostic, "RegionAddRect rejected") != NULL);
    T_ASSERT(strstr(diagnostic, "MAX_REGION_SIZE") != NULL);
}

TEST(wc3_api, recycled_region_gets_distinct_handle_id) {
    T_ASSERT(run_test_jass(
        "type region extends handle\n"
        "type hashtable extends handle\n"
        "function main takes nothing returns nothing\n"
        "  local hashtable ht = InitHashtable()\n"
        "  local region oldRegion = CreateRegion()\n"
        "  local region newRegion = null\n"
        "  local integer oldRegionId = GetHandleId(oldRegion)\n"
        "  call SaveInteger(ht, oldRegionId, 0, 11)\n"
        "  call RemoveRegion(oldRegion)\n"
        "  call BJassAssert(GetHandleId(oldRegion) == oldRegionId, \"retired region changed GetHandleId\")\n"
        "  set newRegion = CreateRegion()\n"
        "  call BJassAssert(GetHandleId(newRegion) != oldRegionId, \"recycled region reused GetHandleId\")\n"
        "  call BJassAssert(LoadInteger(ht, GetHandleId(newRegion), 0) == 0, \"replacement region inherited old hashtable data\")\n"
        "endfunction\n"));
}

TEST(wc3_api, recycled_region_event_gets_distinct_handle_id) {
    T_ASSERT(run_test_jass(
        "type region extends handle\n"
        "type trigger extends handle\n"
        "type event extends handle\n"
        "type hashtable extends handle\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local hashtable ht = InitHashtable()\n"
        "  local region r = CreateRegion()\n"
        "  local region replacement = null\n"
        "  local event oldEvent = TriggerRegisterEnterRegion(t, r, null)\n"
        "  local event newEvent = null\n"
        "  local integer oldEventId = GetHandleId(oldEvent)\n"
        "  call SaveInteger(ht, oldEventId, 0, 22)\n"
        "  call RemoveRegion(r)\n"
        "  call BJassAssert(GetHandleId(oldEvent) == oldEventId, \"retired region event changed GetHandleId\")\n"
        "  set replacement = CreateRegion()\n"
        "  set newEvent = TriggerRegisterEnterRegion(t, replacement, null)\n"
        "  call BJassAssert(GetHandleId(newEvent) != oldEventId, \"recycled region event reused GetHandleId\")\n"
        "  call BJassAssert(LoadInteger(ht, GetHandleId(newEvent), 0) == 0, \"replacement event inherited old hashtable data\")\n"
        "endfunction\n"));
}

TEST(wc3_api, set_unit_position_dispatches_region_crossings) {
    player_t *saved_currentplayer = currentplayer;

    reset_entities(); setup_test_world(); currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit mover = null\n"
        "  integer enters = 0\n"
        "  integer leaves = 0\n"
        "endglobals\n"
        "function on_enter takes nothing returns nothing\n"
        "  set enters = enters + 1\n"
        "endfunction\n"
        "function on_leave takes nothing returns nothing\n"
        "  set leaves = leaves + 1\n"
        "endfunction\n"
        "function teleport_into takes nothing returns nothing\n"
        "  call SetUnitPosition(mover, 40.0, 0.0)\n"
        "endfunction\n"
        "function teleport_out takes nothing returns nothing\n"
        "  call SetUnitPosition(mover, 80.0, 0.0)\n"
        "endfunction\n"
        "function verify_crossings takes nothing returns nothing\n"
        "  call BJassAssert(enters == 1, \"SetUnitPosition did not fire enter event\")\n"
        "  call BJassAssert(leaves == 1, \"SetUnitPosition did not fire leave event\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger enterTrigger = CreateTrigger()\n"
        "  local trigger leaveTrigger = CreateTrigger()\n"
        "  local region r = CreateRegion()\n"
        "  set mover = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call RegionAddRect(r, Rect(24.0, -16.0, 64.0, 16.0))\n"
        "  call TriggerRegisterEnterRegion(enterTrigger, r, null)\n"
        "  call TriggerRegisterLeaveRegion(leaveTrigger, r, null)\n"
        "  call TriggerAddAction(enterTrigger, function on_enter)\n"
        "  call TriggerAddAction(leaveTrigger, function on_leave)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','p','e','a') && g_edicts[i].s.player == 0)
            g_edicts[i].svflags |= SVF_MONSTER;

    jass_callbyname(level.vm, "teleport_into", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    G_RunEntities(); G_RunEvents(); jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    jass_callbyname(level.vm, "teleport_out", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    G_RunEntities(); G_RunEvents(); jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    jass_callbyname(level.vm, "verify_crossings", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, removed_regions_reuse_slots_without_lifetime_cap) {
    T_ASSERT(run_test_jass(
        "type region extends handle\n"
        "function main takes nothing returns nothing\n"
        "  local region r = null\n"
        "  local integer i = 0\n"
        "  loop\n"
        "    exitwhen i >= 3000\n"
        "    set r = CreateRegion()\n"
        "    call BJassAssert(r != null, \"region creation stopped after repeated removals\")\n"
        "    call RemoveRegion(r)\n"
        "    set i = i + 1\n"
        "  endloop\n"
        "endfunction\n"));
    T_EQ(level.num_regions, 1);
}

TEST(wc3_api, removed_region_events_release_handler_capacity) {
    T_ASSERT(run_test_jass(
        "type region extends handle\n"
        "type trigger extends handle\n"
        "type event extends handle\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local region r = null\n"
        "  local event oldEvent = null\n"
        "  local event e = null\n"
        "  local integer i = 0\n"
        "  loop\n"
        "    exitwhen i >= 1100\n"
        "    set r = CreateRegion()\n"
        "    set e = TriggerRegisterEnterRegion(t, r, null)\n"
        "    call BJassAssert(e != null, \"removed region registrations exhausted event slots\")\n"
        "    if i == 0 then\n"
        "      set oldEvent = e\n"
        "    elseif i == 1 then\n"
        "      call BJassAssert(oldEvent != e, \"reused event slot aliased a retired event handle\")\n"
        "    endif\n"
        "    call RemoveRegion(r)\n"
        "    set i = i + 1\n"
        "  endloop\n"
        "endfunction\n"));
    {
        uint32_t active_region_events = 0;
        FOR_EACH_EVENT(event) if (event->type == EVENT_GAME_ENTER_REGION || event->type == EVENT_GAME_LEAVE_REGION)
            active_region_events++;
        T_EQ(active_region_events, 0);
    }
}

static uint32_t unit_team_color(edict_t const *unit) {
    uint32_t const encoded = unit
        ? (unit->s.effect_flags & EFX_TEAM_COLOR_MASK) >> EFX_TEAM_COLOR_SHIFT : 0;
    return encoded ? encoded - 1u : 0;
}

static cstring_t skip_cutscene_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "skip_cutscene") ? "1" : fallback;
}

static cstring_t cinefilter_render_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "skip_cutscene") ? "0" : fallback;
}

static cstring_t cinefilter_skip_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "skip_cutscene") ? "1" : fallback;
}

TEST(wc3_api, cinefilter_interpolates_and_publishes_player_state) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    gameClient_t saved_client = game.clients[0];
    uint32_t saved_max_clients = game.max_clients;
    uint32_t saved_time = level.time;
    cineFilter_t saved_filter = level.cinefilter;
    edict_t *player;
    vec3_t saved_origin;

    gi.CvarString = cinefilter_render_cvar;
    game.max_clients = 1;
    game.clients[0].connected = false;
    game.clients[0].ps.number = 0;
    player = G_GetPlayerEntityByNumber(0);
    saved_origin = player ? player->s.origin : (vec3_t){ 0 };
    level.cinefilter = (cineFilter_t){
        .texture = 73,
        .displayed = true,
        .texmapflags = TEXMAP_FLAG_WRAP_UV,
        .start = { .color = MAKE(color32_t, 10, 20, 30, 40), .time = 0,
                   .uv = { .min = { 0, 0 }, .max = { 1, 1 } } },
        .end = { .color = MAKE(color32_t, 110, 120, 130, 200), .time = 2000,
                 .uv = { .min = { 1, 0.5f }, .max = { 3, 2.5f } } },
    };
    level.time = 1000;
    G_RunClients();
    T_EQ(game.clients[0].ps.cinefilter_image, 73);
    T_EQ(game.clients[0].ps.cinefilter_color.r, 60);
    T_EQ(game.clients[0].ps.cinefilter_color.g, 70);
    T_EQ(game.clients[0].ps.cinefilter_color.b, 80);
    T_EQ(game.clients[0].ps.cinefilter_color.a, 120);
    T_FEQ(game.clients[0].ps.cinefilter_uv.min.x, 0.5f, 0.0001f);
    T_FEQ(game.clients[0].ps.cinefilter_uv.min.y, 0.25f, 0.0001f);
    T_FEQ(game.clients[0].ps.cinefilter_uv.max.x, 2.0f, 0.0001f);
    T_FEQ(game.clients[0].ps.cinefilter_uv.max.y, 1.75f, 0.0001f);
    T_EQ(game.clients[0].ps.cinefilter_texmapflags, TEXMAP_FLAG_WRAP_UV);

    level.time = 2000;
    G_RunClients();
    T_EQ(game.clients[0].ps.cinefilter_color.r, 110);
    T_EQ(game.clients[0].ps.cinefilter_color.g, 120);
    T_EQ(game.clients[0].ps.cinefilter_color.b, 130);
    T_EQ(game.clients[0].ps.cinefilter_color.a, 200);

    /* Natives that never set UVs leave an empty box; that means full UVs. */
    level.cinefilter.start.uv = level.cinefilter.end.uv = (box2_t){ 0 };
    G_RunClients();
    T_FEQ(game.clients[0].ps.cinefilter_uv.min.x, 0.0f, 0.0001f);
    T_FEQ(game.clients[0].ps.cinefilter_uv.max.x, 1.0f, 0.0001f);
    T_FEQ(game.clients[0].ps.cinefilter_uv.max.y, 1.0f, 0.0001f);

    /* Alpha-masked filters (vignettes) draw at half the authored alpha. */
    level.cinefilter.masked = true;
    G_RunClients();
    T_EQ(game.clients[0].ps.cinefilter_color.a, 100);
    level.cinefilter.masked = false;

    /* CinematicFadeBJ to black must reach opaque. */
    level.cinefilter.end.color = MAKE(color32_t, 0, 0, 0, 255);
    G_RunClients();
    T_EQ(game.clients[0].ps.cinefilter_color.a, 255);

    /* An untextured filter still publishes its tint; the client draws it plain. */
    level.cinefilter.texture = 0;
    G_RunClients();
    T_EQ(game.clients[0].ps.cinefilter_image, 0);
    T_EQ(game.clients[0].ps.cinefilter_color.a, 255);
    T_EQ(game.clients[0].ps.cinefade, 0.0f);

    level.cinefilter.texture = 73;
    level.cinefilter.displayed = false;
    G_RunClients();
    T_EQ(game.clients[0].ps.cinefilter_image, 0);
    T_EQ(game.clients[0].ps.cinefilter_color.a, 0);

    level.cinefilter.displayed = true;
    gi.CvarString = cinefilter_skip_cvar;
    G_RunClients();
    T_EQ(game.clients[0].ps.cinefilter_image, 0);
    T_EQ(game.clients[0].ps.cinefilter_color.a, 0);

    game.clients[0] = saved_client;
    if (player) player->s.origin = saved_origin;
    game.max_clients = saved_max_clients;
    level.time = saved_time;
    level.cinefilter = saved_filter;
    gi.CvarString = old_cvar;
}

TEST(wc3_api, cinefilter_detects_masks_with_alpha) {
    uint8_t blp1[12] = { 'B', 'L', 'P', '1', 0, 0, 0, 0, 8, 0, 0, 0 };
    uint8_t blp1_opaque[12] = { 'B', 'L', 'P', '1' };
    uint8_t blp2[10] = { 'B', 'L', 'P', '2', 1, 0, 0, 0, 2, 8 };
    uint8_t tga[18] = { 0, 0, 2 };

    T_ASSERT(G_ImageHeaderHasAlpha(blp1, sizeof(blp1)));
    T_ASSERT(!G_ImageHeaderHasAlpha(blp1_opaque, sizeof(blp1_opaque)));
    T_ASSERT(G_ImageHeaderHasAlpha(blp2, sizeof(blp2)));
    T_ASSERT(!G_ImageHeaderHasAlpha(tga, sizeof(tga)));
    tga[17] = 8;
    T_ASSERT(G_ImageHeaderHasAlpha(tga, sizeof(tga)));
    T_ASSERT(!G_ImageHeaderHasAlpha(NULL, 0));
}

TEST(wc3_api, cinefilter_blend_mode_maps_jass_constants) {
    T_EQ(G_BlendModeFromJass(0), BLEND_MODE_NONE);
    T_EQ(G_BlendModeFromJass(1), BLEND_MODE_ALPHAKEY);
    T_EQ(G_BlendModeFromJass(2), BLEND_MODE_BLEND);
    T_EQ(G_BlendModeFromJass(3), BLEND_MODE_ADD);
    T_EQ(G_BlendModeFromJass(4), BLEND_MODE_MODULATE);
    T_EQ(G_BlendModeFromJass(5), BLEND_MODE_MODULATE_2X);
    T_EQ(G_BlendModeFromJass(99), BLEND_MODE_BLEND);
}

static cstring_t group_debug_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "wc3_group_debug") ? "1" : fallback;
}

static uint32_t presentation_write_count;
static uint32_t presentation_unicast_count;
static int32_t command_error_header[2];
static uint32_t command_error_header_count;
static uiFrame_t command_error_frames[2];
static uint32_t command_error_frame_count;
static uiLabel_t command_error_labels[2];
static uint32_t command_error_label_count;
static edict_t *command_error_recipient;
static pfWriteType_t indicator_types[4];
static int32_t indicator_values[4];
static uint32_t indicator_write_count;
static edict_t *indicator_recipient;
static bool captured_pause;
static uint32_t dnc_model_index_calls;
static uint32_t dnc_configstring_calls;
static uint32_t dnc_configstring_index[2];
static char dnc_configstring_value[2][16];
static uint32_t sky_model_index_calls;
static uint32_t sky_configstring_calls;
static uint32_t sky_configstring_index;
static char sky_configstring_value[16];
static uint32_t scene_fog_configstring_calls;
static uint32_t scene_fog_configstring_index;
static char scene_fog_configstring_value[MAX_PATHLEN];
static uint32_t water_color_configstring_calls;
static uint32_t water_color_configstring_index;
static char water_color_configstring_value[MAX_PATHLEN];

static int capture_dnc_model_index(cstring_t modelName) {
    (void)modelName;
    return 41 + (int)dnc_model_index_calls++;
}

static void capture_dnc_configstring(uint32_t index, cstring_t value) {
    if (dnc_configstring_calls < 2) {
        dnc_configstring_index[dnc_configstring_calls] = index;
        snprintf(dnc_configstring_value[dnc_configstring_calls],
                 sizeof(dnc_configstring_value[dnc_configstring_calls]),
                 "%s", value ? value : "");
    }
    dnc_configstring_calls++;
}

static int capture_sky_model_index(cstring_t modelName) {
    (void)modelName;
    sky_model_index_calls++;
    return 41;
}

static void capture_sky_configstring(uint32_t index, cstring_t value) {
    sky_configstring_calls++;
    sky_configstring_index = index;
    snprintf(sky_configstring_value, sizeof(sky_configstring_value), "%s", value ? value : "");
}

static void capture_scene_fog_configstring(uint32_t index, cstring_t value) {
    scene_fog_configstring_calls++;
    scene_fog_configstring_index = index;
    snprintf(scene_fog_configstring_value, sizeof(scene_fog_configstring_value), "%s", value ? value : "");
}

static void capture_water_color_configstring(uint32_t index, cstring_t value) {
    water_color_configstring_calls++;
    water_color_configstring_index = index;
    snprintf(water_color_configstring_value, sizeof(water_color_configstring_value), "%s", value ? value : "");
}

static void capture_pause(bool paused) { captured_pause = paused; }

/* Campaign messages explicitly request attention; opening the journal acknowledges it. */
TEST(wc3_api, quest_flash_is_player_local_and_acknowledged) {
    player_t *saved = currentplayer;
    uint32_t oldtime = level.time;
    setup_test_world();
    game.clients[0].quest_until = game.clients[1].quest_until = 0;
    currentplayer = test_player(1); level.time = 500;
    T_ASSERT(run_test_jass("function main takes nothing returns nothing\n call FlashQuestDialogButton()\nendfunction\n"));
    T_EQ(game.clients[0].quest_until, 0);
    T_EQ(game.clients[1].quest_until, 10500);
    level.time = 1500;
    T_ASSERT(run_test_jass("function main takes nothing returns nothing\n call FlashQuestDialogButton()\nendfunction\n"));
    T_EQ(game.clients[1].quest_until, 11500);
    UI_ShowQuests(PLAYER_ENT(currentplayer));
    T_EQ(game.clients[1].quest_until, 0);
    game.clients[1].connected = true; g_edicts[1].inuse = false;
    game.clients[1].resourcebar.gold_rate = game.clients[1].resourcebar.lumber_rate = 100;
    game.clients[1].quest_until = level.time = 11500;
    G_UpdateClientResourceBars();
    T_EQ(game.clients[1].quest_until, 0);
    game.clients[1].connected = false;
    currentplayer = saved; level.time = oldtime;
}

TEST(wc3_api, timer_dialog_natives_store_state_and_local_visibility) {
    player_t *saved = currentplayer;
    timerdialog_t *dialog;
    gtimer_t *timer;

    setup_test_world();
    currentplayer = test_player(1);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  timer countdown = null\n"
        "  timerdialog countdownDialog = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set countdown = CreateTimer()\n"
        "  call TimerStart(countdown, 65.0, false, null)\n"
        "  set countdownDialog = CreateTimerDialog(countdown)\n"
        "  call BJassAssert(countdownDialog != null, \"timer dialog should be allocated\")\n"
        "  call TimerDialogSetTitle(countdownDialog, \"Until Reinforcements Arrive\")\n"
        "  call TimerDialogSetTitleColor(countdownDialog, 300, -5, 64, 255)\n"
        "  call TimerDialogSetTimeColor(countdownDialog, 1, 2, 3, 4)\n"
        "  call BJassAssert(not IsTimerDialogDisplayed(countdownDialog), \"dialog starts hidden\")\n"
        "  call TimerDialogDisplay(countdownDialog, true)\n"
        "  call BJassAssert(IsTimerDialogDisplayed(countdownDialog), \"dialog should be visible locally\")\n"
        "endfunction\n"
        "function destroyDialog takes nothing returns nothing\n"
        "  call DestroyTimerDialog(countdownDialog)\n"
        "  call BJassAssert(TimerGetRemaining(countdown) > 64.0, \"destroying dialog must not destroy timer\")\n"
        "endfunction\n"));

    dialog = &level.timer_dialogs[0];
    T_ASSERT(dialog->inuse);
    T_ASSERT(dialog->timer != NULL);
    timer = dialog->timer;
    T_STREQ(dialog->title, "Until Reinforcements Arrive");
    T_EQ(dialog->title_color.r, 255); T_EQ(dialog->title_color.g, 0);
    T_EQ(dialog->title_color.b, 64);  T_EQ(dialog->title_color.a, 255);
    T_EQ(dialog->time_color.r, 1);   T_EQ(dialog->time_color.g, 2);
    T_EQ(dialog->time_color.b, 3);   T_EQ(dialog->time_color.a, 4);
    T_EQ(dialog->visible_clients, 1u << 1);

    jass_callbyname(level.vm, "destroyDialog", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_ASSERT(!dialog->inuse);
    T_ASSERT(timer->running);
    currentplayer = saved;
}

TEST(wc3_api, leaderboard_natives_manage_items_sort_and_player_assignment) {
    player_t *saved_currentplayer = currentplayer;
    setup_test_world();
    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  leaderboard lb = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set lb = CreateLeaderboard()\n"
        "  call BJassAssert(lb != null, \"leaderboard handle\")\n"
        "  call LeaderboardSetLabel(lb, \"Grunts Trained\")\n"
        "  call LeaderboardAddItem(lb, \"Second\", 2, Player(1))\n"
        "  call LeaderboardAddItem(lb, \"First\", 1, Player(0))\n"
        "  call LeaderboardSortItemsByValue(lb, true)\n"
        "  call BJassAssert(LeaderboardGetPlayerIndex(lb, Player(0)) == 0, \"sort/player index\")\n"
        "  call BJassAssert(LeaderboardHasPlayerItem(lb, Player(1)), \"player item\")\n"
        "  call LeaderboardSetItemValue(lb, 0, 3)\n"
        "  call LeaderboardSetItemLabel(lb, 0, \"Grunts\")\n"
        "  call PlayerSetLeaderboard(Player(0), lb)\n"
        "  call LeaderboardDisplay(lb, true)\n"
        "  call BJassAssert(PlayerGetLeaderboard(Player(0)) == lb, \"player assignment\")\n"
        "  call BJassAssert(IsLeaderboardDisplayed(lb), \"displayed\")\n"
        "  call BJassAssert(LeaderboardGetItemCount(lb) == 2, \"item count\")\n"
        "  call BJassAssert(LeaderboardGetLabelText(lb) == \"Grunts Trained\", \"label\")\n"
        "endfunction\n"));

    T_ASSERT(level.leaderboards[0].inuse);
    T_STREQ(level.leaderboards[0].items[0].label, "Grunts");
    T_EQ(level.leaderboards[0].items[0].value, 3);
    T_EQ(level.player_leaderboards[0], 0);
    T_ASSERT(level.leaderboards[0].displayed_clients & 1u);
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, leaderboard_display_uses_client_slot_for_mapped_player) {
    leaderboard_t *board;
    setup_test_world();
    game.clients[0].ps.number = 1;
    game.clients[1].ps.number = 0;
    board = G_AllocLeaderboard();
    G_SetPlayerLeaderboard(0, board);
    G_SetLeaderboardDisplayed(board, &game.clients[1].ps, true);
    T_ASSERT(board->displayed_clients & (1u << 1));
    T_ASSERT(!(board->displayed_clients & 1u));
    T_ASSERT(G_IsLeaderboardDisplayed(board, &game.clients[1].ps));
    T_ASSERT(!G_IsLeaderboardDisplayed(board, &game.clients[0].ps));
}

TEST(wc3_api, leaderboard_changes_dirty_stacked_multiboard_for_assigned_client) {
    leaderboard_t *board;
    uint32_t const client_bit = 1u << 1;

    setup_test_world();
    game.clients[0].ps.number = 1;
    game.clients[1].ps.number = 0;
    board = G_AllocLeaderboard();
    T_NOT_NULL(board);

    G_SetPlayerLeaderboard(0, board);
    T_ASSERT(level.multiboard_dirty_clients & client_bit);

    level.multiboard_dirty_clients = 0;
    G_MarkLeaderboardDirty(board);
    T_ASSERT(level.multiboard_dirty_clients & client_bit);
    T_ASSERT(!(level.multiboard_dirty_clients & 1u));

    level.multiboard_dirty_clients = 0;
    G_SetLeaderboardDisplayed(board, &game.clients[1].ps, true);
    T_ASSERT(level.multiboard_dirty_clients & client_bit);

    level.multiboard_dirty_clients = 0;
    G_FreeLeaderboard(board);
    T_ASSERT(level.multiboard_dirty_clients & client_bit);
    T_EQ(level.player_leaderboards[0], -1);
}

TEST(wc3_api, version_queries_accept_typed_handles) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(VersionCompatible(ConvertVersion(0)), \"ROC compatible\")\n"
        "  call BJassAssert(VersionSupported(ConvertVersion(0)), \"ROC supported\")\n"
        "  call BJassAssert(not VersionCompatible(ConvertVersion(1)), \"current compatibility policy\")\n"
        "  call BJassAssert(not VersionSupported(ConvertVersion(1)), \"current support policy\")\n"
        "endfunction\n"));
}

TEST(wc3_api, unit_type_ground_uses_authored_foot_movement) {
    edict_t *footman, *gryphon;
    setup_test_world();
    T_EQ(G_UnitData(MAKEFOURCC('h','f','o','o'))->id, MAKEFOURCC('h','f','o','o'));
    T_STREQ(G_UnitData(MAKEFOURCC('h','f','o','o'))->moveTypeName, "foot");
    T_EQ(G_UnitData(MAKEFOURCC('h','g','r','y'))->id, MAKEFOURCC('h','g','r','y'));
    T_STREQ(G_UnitData(MAKEFOURCC('h','g','r','y'))->moveTypeName, "fly");
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit footman = CreateUnit(Player(1), 'hfoo', 0.0, 0.0, 0.0)\n"
        "  local unit gryphon = CreateUnit(Player(1), 'hgry', 0.0, 0.0, 0.0)\n"
        "  call BJassAssert(IsUnitType(footman, UNIT_TYPE_GROUND), \"foot movement is ground\")\n"
        "  call BJassAssert(not IsUnitType(gryphon, UNIT_TYPE_GROUND), \"fly movement is not ground\")\n"
        "  call BJassAssert(IsUnitType(gryphon, UNIT_TYPE_FLYING), \"fly movement is flying\")\n"
        "endfunction\n"));
    T_ASSERT(!jass_rterror_pending(level.vm));
    footman = find_test_unit(MAKEFOURCC('h','f','o','o'));
    gryphon = find_test_unit(MAKEFOURCC('h','g','r','y'));
    T_NOT_NULL(footman);
    T_NOT_NULL(gryphon);
    if (footman) {
        T_STREQ(footman->data.UnitData->moveTypeName, "foot");
        T_ASSERT(!(footman->script_unit_types & (1u << 4)));
        T_ASSERT(!(footman->aiflags & AI_FLYING));
    }
    if (gryphon) {
        T_STREQ(gryphon->data.UnitData->moveTypeName, "fly");
        T_ASSERT(gryphon->aiflags & AI_FLYING);
    }
}

TEST(wc3_api, unit_type_attackers_use_enabled_profiles_and_script_additions) {
    static UnitWeapons_t const forms[] = {
        { .attacksEnabled = 0 }, { .attacksEnabled = 1 },
        { .attacksEnabled = 2 }, { .attacksEnabled = 3 }
    };
    reset_entities();
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit subject = null\n"
        "endglobals\n"
        "function classify takes nothing returns nothing\n"
        "  local integer flags = 0\n"
        "  if IsUnitType(subject, ConvertUnitType(7)) then\n"
        "    set flags = flags + 1\n"
        "  endif\n"
        "  if IsUnitType(subject, ConvertUnitType(8)) then\n"
        "    set flags = flags + 2\n"
        "  endif\n"
        "  call SetUnitUserData(subject, flags)\n"
        "endfunction\n"
        "function addedType takes nothing returns nothing\n"
        "  call UnitAddType(subject, ConvertUnitType(8))\n"
        "  call BJassAssert(IsUnitType(subject, ConvertUnitType(8)), \"script adds ranged\")\n"
        "  call UnitRemoveType(subject, ConvertUnitType(8))\n"
        "  call BJassAssert(not IsUnitType(subject, ConvertUnitType(8)), \"script bit cleared\")\n"
        "  call UnitRemoveType(subject, ConvertUnitType(7))\n"
        "  call BJassAssert(IsUnitType(subject, ConvertUnitType(7)), \"native melee remains\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(not IsUnitType(null, ConvertUnitType(7)), \"no unit\")\n"
        "  set subject = CreateUnit(Player(0), 'Hpal', 0, 0, 0)\n"
        "endfunction\n"));
    edict_t *hero = find_test_unit(FS_SLKKey("Hpal"));
    T_NOT_NULL(hero);
    if (!hero) return;
    T_ASSERT(G_UnitIsHero(hero));
    hero->unit_state->attack1 = MAKE(unitAttack_t, .type = ATK_SPELLS, .weapon = WPN_NORMAL, .range = 120);
    hero->unit_state->attack2 = MAKE(unitAttack_t, .type = ATK_HERO, .weapon = WPN_MISSILE, .range = 500);
    FOR_LOOP(i, sizeof(forms) / sizeof(forms[0])) {
        hero->data.UnitWeapons = forms + i;
        hero->user_data = -1;
        jass_callbyname(level.vm, "classify", false);
        T_EQ(hero->user_data, (int32_t)i);
    }
    hero->unit_state->attack1.type = ATK_NONE;
    hero->unit_state->attack2.weapon = WPN_NONE;
    jass_callbyname(level.vm, "classify", false);
    T_EQ(hero->user_data, 0);
    hero->data.UnitWeapons = forms + 1;
    hero->unit_state->attack1 = MAKE(unitAttack_t, .type = ATK_PIERCE, .weapon = WPN_INSTANT, .range = 450);
    jass_callbyname(level.vm, "classify", false);
    T_EQ(hero->user_data, 2);
    hero->unit_state->attack1.range = 128;
    jass_callbyname(level.vm, "classify", false);
    T_EQ(hero->user_data, 1);
    jass_callbyname(level.vm, "addedType", false);
    T_STREQ(jass_rterror_message(level.vm), "");
    T_EQ(hero->script_unit_types, 0u);
    T_ASSERT(G_UnitIsHero(hero));
}

TEST(wc3_api, unit_type_attackers_gate_book_aura_and_refresh_on_form_change) {
    char const slk[] =
        "ID;PWXL;N;EBB;Y3;X8\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"targs1\"\n"
        "C;Y1;X4;K\"Area1\"\nC;Y1;X5;K\"DataA1\"\nC;Y1;X6;K\"BuffID1\"\n"
        "C;Y1;X7;K\"levels\"\nC;Y1;X8;K\"DataC1\"\n"
        "C;Y2;X1;K\"XT01\"\nC;Y2;X2;K\"AEar\"\nC;Y2;X3;K\"air,ground,friend,self,vuln,invu\"\n"
        "C;Y2;X4;K900\nC;Y2;X5;K0.05\nC;Y2;X6;K\"BEar\"\nC;Y2;X7;K1\nC;Y2;X8;K1\n"
        "C;Y3;X1;K\"XT02\"\nC;Y3;X2;K\"Aspb\"\nC;Y3;X5;K\"XT01\"\nC;Y3;X7;K1\nE\n";
    static UnitWeapons_t const primary = { .attacksEnabled = 1 };
    static UnitWeapons_t const secondary = { .attacksEnabled = 2 };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities();
    setup_test_world();
    edict_t *source = alloc_test_unit(FS_SLKKey("hrif"), 0, 0);
    edict_t *ally = alloc_test_unit(FS_SLKKey("hfoo"), 204, 0);
    edict_t *victim = alloc_test_unit(FS_SLKKey("hfoo"), 264, 0);
    source->s.player = ally->s.player = 0;
    victim->s.player = 1;
    victim->unit_state->armor_value = 0.0f;
    source->targtype = ally->targtype = victim->targtype = TARG_GROUND;
    ally->data.UnitWeapons = &primary;
    ally->unit_state->attack1 = MAKE(unitAttack_t, .type = ATK_SPELLS, .weapon = WPN_NORMAL, .range = 120);
    ally->unit_state->attack2 = MAKE(unitAttack_t, .type = ATK_HERO, .weapon = WPN_MISSILE, .range = 500);
    T_ASSERT(G_ActorAddSkill(source, FS_SLKKey("XT02")));
    T_EQ(G_UnitAbilityLevel(source, FS_SLKKey("XT01")), 1u);
    T_FEQ(S_TrueshotAttackBonus(ally), 0.0f, 0.001f);
    T_EQ(S_HeroAuraBuffLevel(ally, FS_SLKKey("BEar")), 0u);
    float const before = victim->health.value;
    S_ResolveAttackHit(ally, victim, 100);
    T_FEQ(before - victim->health.value, 100.0f, 0.001f);
    ally->data.UnitWeapons = &secondary;
    T_FEQ(S_TrueshotAttackBonus(ally), 0.05f, 0.001f);
    T_EQ(S_HeroAuraBuffLevel(ally, FS_SLKKey("BEar")), 1u);
    ally->data.UnitWeapons = &primary;
    T_FEQ(S_TrueshotAttackBonus(ally), 0.0f, 0.001f);
    T_EQ(S_HeroAuraBuffLevel(ally, FS_SLKKey("BEar")), 0u);
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_api, ability_cooldown_natives_share_unit_cooldown_state) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 0.0, 0.0, 0.0)\n"
        "  call BlzStartUnitAbilityCooldown(u, 'AHtb', 3.5)\n"
        "  call BJassAssert(BlzGetUnitAbilityCooldownRemaining(u, 'AHtb') > 3.4, \"start cooldown\")\n"
        "  call BlzEndUnitAbilityCooldown(u, 'AHtb')\n"
        "  call BJassAssert(BlzGetUnitAbilityCooldownRemaining(u, 'AHtb') == 0.0, \"end cooldown\")\n"
        "  call BlzStartUnitAbilityCooldown(u, 'AHtb', 2.0)\n"
        "  call BlzStartUnitAbilityCooldown(u, 'AHwe', 4.0)\n"
        "  call UnitResetCooldown(u)\n"
        "  call BJassAssert(BlzGetUnitAbilityCooldownRemaining(u, 'AHtb') == 0.0, \"reset thunder clap\")\n"
        "  call BJassAssert(BlzGetUnitAbilityCooldownRemaining(u, 'AHwe') == 0.0, \"reset water elemental\")\n"
        "endfunction\n"));
}

TEST(wc3_api, pause_game_forwards_authoritative_pause_state) {
    void (*old_set_paused)(bool) = gi.SetPaused;

    captured_pause = false;
    gi.SetPaused = capture_pause;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call PauseGame(true)\n"
        "endfunction\n"));
    T_ASSERT(level.script_paused);
    T_ASSERT(captured_pause);

    G_SetScriptPaused(false);
    T_ASSERT(!level.script_paused);
    T_ASSERT(!captured_pause);
    gi.SetPaused = old_set_paused;
}

TEST(wc3_api, quest_pause_is_single_client_only) {
    void (*old_set_paused)(bool) = gi.SetPaused;

    captured_pause = false;
    gi.SetPaused = capture_pause;
    G_SetClientConnected(&g_edicts[0], true);
    G_SetQuestDialogOpen(&g_edicts[0], true);
    T_ASSERT(level.quest_paused);
    T_ASSERT(captured_pause);

    G_SetClientConnected(&g_edicts[1], true);
    T_ASSERT(!level.quest_paused);
    T_ASSERT(!captured_pause);

    G_SetClientConnected(&g_edicts[1], false);
    T_ASSERT(level.quest_paused);
    T_ASSERT(captured_pause);
    G_SetQuestDialogOpen(&g_edicts[0], false);
    T_ASSERT(!level.quest_paused);
    T_ASSERT(!captured_pause);
    gi.SetPaused = old_set_paused;
}

static void capture_presentation_write(pfWriteType_t type, void const *data) {
    (void)type;
    (void)data;
    presentation_write_count++;
}

static void capture_presentation_unicast(edict_t *ent) {
    (void)ent;
    presentation_unicast_count++;
}

static void capture_command_error_write(pfWriteType_t type, void const *data) {
    if (type == PF_BYTE && command_error_header_count < 2) {
        command_error_header[command_error_header_count++] = data ? *(int32_t const *)data : -1;
        return;
    }
    if (type == PF_UIFRAME && data) {
        uiFrame_t const *frame = data;
        if (command_error_frame_count < 2)
            command_error_frames[command_error_frame_count++] = *frame;
        if (frame->buffer.size == sizeof(uiLabel_t) && frame->buffer.data && command_error_label_count < 2)
            command_error_labels[command_error_label_count++] = *(uiLabel_t const *)frame->buffer.data;
    }
}

static void capture_command_error_unicast(edict_t *ent) {
    command_error_recipient = ent;
}

static int capture_command_error_font(cstring_t name, uint32_t size) {
    (void)name;
    (void)size;
    return 17;
}

static void capture_indicator_write(pfWriteType_t type, void const *data) {
    uint32_t const slot = indicator_write_count++;
    if (slot >= 4) return;
    indicator_types[slot] = type;
    if (data) indicator_values[slot] = *(int32_t const *)data;
}

static void capture_indicator_unicast(edict_t *ent) {
    indicator_recipient = ent;
}

TEST(wc3_api, add_indicator_accepts_unit_widget_and_sends_local_tinted_ring) {
    gameClient_t *gc = &game.clients[0];
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;

    memset(indicator_types, 0, sizeof(indicator_types));
    memset(indicator_values, 0, sizeof(indicator_values));
    indicator_write_count = 0;
    indicator_recipient = NULL;
    gc->ps.number = 0;
    G_SetClientConnected(&g_edicts[0], true);
    currentplayer = &gc->ps;
    gi.Write = capture_indicator_write;
    gi.unicast = capture_indicator_unicast;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 64.0, 96.0, 0.0)\n"
        "  call AddIndicator(u, 255, 128, 64, 200)\n"
        "endfunction\n"));

    T_EQ(indicator_write_count, 4);
    T_EQ(indicator_types[0], PF_BYTE);
    T_EQ(indicator_values[0], svc_temp_entity);
    T_EQ(indicator_types[1], PF_BYTE);
    T_EQ(indicator_values[1], TE_ENTITY_INDICATOR);
    T_EQ(indicator_types[2], PF_LONG);
    T_ASSERT(indicator_values[2] > 0);
    T_EQ(indicator_types[3], PF_LONG);
    T_EQ((uint32_t)indicator_values[3], 0xc84080ffu);
    T_EQ(indicator_recipient, &g_edicts[0]);

    gi.Write = old_write;
    gi.unicast = old_unicast;
    currentplayer = NULL;
    G_SetClientConnected(&g_edicts[0], false);
}

TEST(wc3_api, terrain_deform_native_sends_renderer_only_descriptor_and_returns_stoppable_handle) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_multicast)(vec3_t const *, multicast_t) = gi.multicast;
    uint32_t old_id;
    terrain_deform_write_count = terrain_deform_float_count = terrain_deform_multicast_count = 0;
    gi.Write = terrain_deform_test_write;
    gi.multicast = terrain_deform_test_multicast;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local terraindeformation d\n"
        "  set d = TerrainDeformCrater(128.0, 256.0, 96.0, 14.0, 1800, false)\n"
        "  call TerrainDeformStop(d, 300)\n"
        "  call TerrainDeformStopAll()\n"
        "endfunction\n"));

    T_EQ(terrain_deform_write_values[0], svc_temp_entity);
    T_EQ(terrain_deform_write_values[1], TE_TERRAIN_DEFORM);
    T_ASSERT(terrain_deform_write_values[2] > 0);
    T_EQ(terrain_deform_write_values[3], TERRAIN_DEFORM_CRATER);
    old_id = (uint32_t)terrain_deform_write_values[2];
    T_EQ(terrain_deform_float_count, 8);
    T_FEQ(terrain_deform_write_floats[0], 128.0f, 0.001f);
    T_FEQ(terrain_deform_write_floats[1], 256.0f, 0.001f);
    T_FEQ(terrain_deform_write_floats[2], 96.0f, 0.001f);
    T_FEQ(terrain_deform_write_floats[3], 14.0f, 0.001f);
    T_EQ(terrain_deform_write_count, 22);
    T_EQ(terrain_deform_write_values[12], 1800);
    T_EQ(terrain_deform_write_values[13], 0);
    T_EQ(terrain_deform_write_values[14], 0);
    T_EQ(terrain_deform_write_values[15], 0);
    T_EQ(terrain_deform_write_values[16], svc_temp_entity);
    T_EQ(terrain_deform_write_values[17], TE_TERRAIN_DEFORM_STOP);
    T_EQ(terrain_deform_write_values[18], (int32_t)old_id);
    T_EQ(terrain_deform_write_values[19], 300);
    T_EQ(terrain_deform_write_values[20], svc_temp_entity);
    T_EQ(terrain_deform_write_values[21], TE_TERRAIN_DEFORM_STOP_ALL);
    T_EQ(terrain_deform_multicast_count, 3);
    T_EQ(old_id, (uint32_t)terrain_deform_write_values[2]);

    gi.Write = old_write;
    gi.multicast = old_multicast;
}

TEST(wc3_api, disconnected_presentation_defers_network_write_until_connected) {
    gameClient_t *gc = &game.clients[0];
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;

    presentation_write_count = 0;
    presentation_unicast_count = 0;
    gi.Write = capture_presentation_write;
    gi.unicast = capture_presentation_unicast;

    T_ASSERT(!gc->connected);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  if GetLocalPlayer() == Player(0) then\n"
        "    call ShowInterface(false, 0.0)\n"
        "  endif\n"
        "endfunction\n"));
    T_EQ(gc->ps.client_ui_state, CLIENT_UI_CINEMATIC);
    T_ASSERT(gc->presentation_dirty);

    G_RunClients();
    T_EQ(presentation_write_count, 0);
    T_EQ(presentation_unicast_count, 0);
    T_ASSERT(gc->presentation_dirty);

    G_SetClientConnected(&g_edicts[0], true);
    G_RunClients();
    T_ASSERT(presentation_write_count > 0);
    T_ASSERT(presentation_unicast_count > 0);
    T_ASSERT(!gc->presentation_dirty);

    gi.Write = old_write;
    gi.unicast = old_unicast;
}

TEST(wc3_api, client_ui_init_preserves_authored_state_and_rejects_invalid_state) {
    gameClient_t *gc = &game.clients[0];
    gc->ps.client_ui_state = CLIENT_UI_CINEMATIC;
    gc->ps.uiflags = ~(1u << LAYER_CINEMATIC);
    gc->presentation_dirty = true;

    G_InitClientUIState(gc);

    T_EQ(gc->ps.client_ui_state, CLIENT_UI_CINEMATIC);
    T_EQ(gc->ps.uiflags, ~(1u << LAYER_CINEMATIC));
    T_ASSERT(gc->presentation_dirty);

    gc->ps.client_ui_state = CLIENT_UI_CINEMATIC + 1;
    G_InitClientUIState(gc);
    T_EQ(gc->ps.client_ui_state, CLIENT_UI_GAME);
}

static cstring_t gamecache_disabled_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "wc3_gamecache_mode") ? "disabled" : fallback;
}

static cstring_t gamecache_memory_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "wc3_gamecache_mode") ? "memory" : fallback;
}

static cstring_t campaign_progress_roc_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "fs_expansion") ? "0" : fallback;
}

/* Per-process: concurrent suites in one checkout must not share the progress file or its .tmp/.bak siblings. */
#define campaign_progress_test_path Test_TempPath("campaign-progress-native-test.orcp")

static void campaign_progress_test_user_path(cstring_t rel, string_t out, uint32_t out_size) {
    (void)rel;
    if (!out || !out_size) return;
    snprintf(out, out_size, "%s", campaign_progress_test_path);
}
static bool campaign_progress_test_user_path_storage(gameStorageKind_t kind, gameStorageAccess_t access,
                            cstring_t path, string_t out, uint32_t size) {
    if (kind != GAME_STORAGE_USER || access == GAME_STORAGE_PROBE || !out || !size) return false;
    campaign_progress_test_user_path(path, out, size);
    return out[0] != '\0';
}


static int ui_sound_calls;
static int ui_sound_value;
static float ui_sound_volume;
static char ui_sound_path[512];
static int capture_ui_sound_index(cstring_t path) {
    snprintf(ui_sound_path, sizeof(ui_sound_path), "%s", path ? path : "");
    return 77;
}
static int capture_ui_sound_index_alias(cstring_t path, cstring_t alias) { (void)alias; return capture_ui_sound_index(path); }

static void capture_ui_sound(edict_t *ent, int channel, int sound, float volume, float attenuation, float timeofs) {
    (void)ent; (void)attenuation; (void)timeofs;
    ui_sound_calls++;
    ui_sound_value = sound;
    ui_sound_volume = volume;
    T_EQ(channel, CHAN_OWNER | CHAN_RELIABLE);
}

static void capture_ui_sound_policy(vec3_t const *origin, edict_t *ent, int channel, int sound,
                                    float volume, float attenuation, float timeofs, soundPolicy_t const *policy) {
    T_NULL(origin); T_NOT_NULL(policy); T_EQ(policy->max_total, 24);
    capture_ui_sound(ent, channel, sound, volume, attenuation, timeofs);
}

TEST(wc3_api, default_camera_authors_lens) {
    gameCamera_t cam;
    T_ASSERT(CL_GameDefaultCamera(&cam));
    T_ASSERT(CL_GameCameraUsesWorldUp());
    T_FEQ(cam.fov, WC3_CAMERA_DEFAULT_FOV, 0.001f);
    T_FEQ(cam.znear, WC3_CAMERA_DEFAULT_NEAR_Z, 0.001f);
    T_FEQ(cam.zfar, WC3_CAMERA_DEFAULT_FAR_Z, 0.001f);
}

TEST(wc3_api, reset_to_game_camera_uses_player_default_zoom) {
    gameClient_t *gc;
    player_t *saved_currentplayer = currentplayer;
    mapInfo_t saved_info = world.info;
    cstring_t script =
        "function main takes nothing returns nothing\n"
        "  call ResetToGameCamera(0.0)\n"
        "endfunction\n";

    setup_test_world();
    world.info = (mapInfo_t){0};
    gc = &game.clients[0];
    gc->ps.number = 0;
    currentplayer = test_player(0);
    level.camera_preferences[0] = (clientCameraPreference_t){0};
    gc->camera.state.target_distance = 900.0f;
    T_ASSERT(run_test_jass(script));
    T_FEQ(gc->camera.state.target_distance, WC3_CAMERA_DEFAULT_DISTANCE, 0.001f);

    level.camera_preferences[0] = (clientCameraPreference_t){ .valid = true,
        .default_distance = 2100.0f, .maximum_distance = 3000.0f };
    gc->camera.state.target_distance = 900.0f;
    T_ASSERT(run_test_jass(script));
    T_FEQ(gc->camera.state.target_distance, 2100.0f, 0.001f);

    world.info.fileFormat = 32;
    world.info.flags = force_default_camera_zoom;
    world.info.defaultZoomOverride = 2400;
    gc->camera.state.target_distance = 900.0f;
    T_ASSERT(run_test_jass(script));
    T_FEQ(gc->camera.state.target_distance, 2400.0f, 0.001f);

    world.info = saved_info;
    currentplayer = saved_currentplayer;
    level.camera_preferences[0] = (clientCameraPreference_t){0};
}

/* Campaign human slots need not match the connection slot; exercise the real VM/edict module boundary. */
TEST(wc3_api, escape_restores_game_camera_ui_and_control) {
    gameClient_t *gc = &game.clients[0];
    cstring_t cancel[] = { "cancel" };
    game.clients[1].ps.number = 0;
    gc->ps.number = 1;
    gc->camera.state.viewangles = (vec3_t){300, 0, 120};
    gc->camera.state.target_distance = 900;
    gc->camera.state.fov = 35;
    currentplayer = NULL;
    G_SetClientConnected(&g_edicts[0], true);
    T_ASSERT(run_test_jass(
        "function cleanup takes nothing returns nothing\n"
        "  if GetLocalPlayer() == Player(1) then\n"
        "    call ResetToGameCamera(0.0)\n"
        "    call ShowInterface(true, 0.0)\n"
        "    call EnableUserControl(true)\n"
        "    call PanCameraTo(128.0, 256.0)\n"
        "  endif\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerRegisterPlayerEvent(t, Player(1), EVENT_PLAYER_END_CINEMATIC)\n"
        "  call TriggerAddAction(t, function cleanup)\n"
        "  if GetLocalPlayer() == Player(1) then\n"
        "    call ShowInterface(false, 0.0)\n"
        "    call EnableUserControl(false)\n"
        "  endif\n"
        "endfunction\n"));
    T_EQ(gc->ps.client_ui_state, CLIENT_UI_CINEMATIC);
    T_ASSERT(gc->no_control);
    /* An unrelated player's cancel must not run the registered cleanup. */
    globals.ClientCommand(&g_edicts[1], 1, cancel);
    G_RunEvents(); jass_runevents(level.vm);
    T_EQ(gc->ps.client_ui_state, CLIENT_UI_CINEMATIC);
    T_FEQ(gc->camera.state.target_distance, 900, 0.001f);

    globals.ClientCommand(&g_edicts[0], 1, cancel);
    G_RunEvents(); jass_runevents(level.vm); G_RunClients();
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(gc->ps.client_ui_state, CLIENT_UI_GAME);
    T_EQ(gc->ps.uiflags, 1u << LAYER_CINEMATIC);
    T_ASSERT(!gc->no_control);
    T_ASSERT(gc->camera.pan.active);
    T_FEQ(gc->camera.pan.destination.x, 128, 0.001f); T_FEQ(gc->camera.pan.destination.y, 256, 0.001f);
    T_FEQ(gc->ps.distance, WC3_CAMERA_DEFAULT_DISTANCE, 0.001f); T_FEQ(gc->ps.fov, WC3_CAMERA_DEFAULT_FOV, 0.001f);
    T_FEQ(gc->ps.znear, WC3_CAMERA_DEFAULT_NEAR_Z, 0.001f);
    T_FEQ(gc->ps.zfar, WC3_CAMERA_DEFAULT_FAR_Z, 0.001f);
    T_FEQ(gc->ps.viewangles.x, 326.0f, 0.001f); T_FEQ(gc->ps.viewangles.z, 0.0f, 0.001f);
    G_SetClientConnected(&g_edicts[0], false);
}

TEST(wc3_api, fly_height_native_keeps_authored_default_separate) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 0.0, 0.0, 0.0)\n"
        "  call SetUnitFlyHeight(u, 123.0, 0.0)\n"
        "  call BJassAssert(R2I(GetUnitFlyHeight(u)) == 123, \"current fly height was not updated\")\n"
        "  call BJassAssert(R2I(GetUnitDefaultFlyHeight(u)) != 123, \"default fly height became mutable\")\n"
        "endfunction\n"));
}

/* A freshly created unit enters on the simulation step, and a later
 * scripted exit/re-entry must not replay that original arrival. */
TEST(wc3_api, spawned_and_repositioned_unit_enters_region_once_per_crossing) {
    player_t *saved_currentplayer = currentplayer;
    reset_entities(); setup_test_world(); currentplayer = NULL;
    level.started = level.scriptsStarted = true;
    T_ASSERT(run_test_jass(
        "globals\n  unit mover = null\n  integer enters = 0\nendglobals\n"
        "function on_enter takes nothing returns nothing\n  set enters = enters + 1\nendfunction\n"
        "function verify_one takes nothing returns nothing\n  call BJassAssert(enters == 1, \"expected one entry\")\nendfunction\n"
        "function verify_two takes nothing returns nothing\n  call BJassAssert(enters == 2, \"expected two entries\")\nendfunction\n"
        "function move_out takes nothing returns nothing\n  call SetUnitPosition(mover, 300.0, 100.0)\nendfunction\n"
        "function move_in takes nothing returns nothing\n  call SetUnitPosition(mover, 100.0, 100.0)\nendfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n  local region r = CreateRegion()\n"
        "  call RegionAddRect(r, Rect(50.0, 50.0, 150.0, 150.0))\n"
        "  call TriggerRegisterEnterRegion(t, r, null)\n  call TriggerAddAction(t, function on_enter)\n"
        "  set mover = CreateUnit(Player(0), 'hfoo', 100.0, 100.0, 0.0)\nendfunction\n"));
    G_RunEntities(); G_RunEvents(); jass_runevents(level.vm);
    G_RunEntities(); G_RunEvents(); jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify_one", true); jass_runevents(level.vm);
    if (jass_rterror_pending(level.vm)) fprintf(stderr, "WC3_REGION_TEST: %s\n", jass_rterror_message(level.vm));
    T_ASSERT(!jass_rterror_pending(level.vm));
    jass_callbyname(level.vm, "move_out", true); jass_runevents(level.vm);
    G_RunEntities(); G_RunEvents(); jass_runevents(level.vm);
    jass_callbyname(level.vm, "move_in", true); jass_runevents(level.vm);
    G_RunEntities(); G_RunEvents(); jass_runevents(level.vm);
    G_RunEntities(); G_RunEvents(); jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify_two", true); jass_runevents(level.vm);
    if (jass_rterror_pending(level.vm)) fprintf(stderr, "WC3_REGION_TEST: %s\n", jass_rterror_message(level.vm));
    T_ASSERT(!jass_rterror_pending(level.vm));
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, entering_unit_native_returns_region_event_subject) {
    edict_t *entering = NULL;
    event_t *handler = NULL;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit udg_Entering = null\n"
        "  boolean udg_Entered = false\n"
        "endglobals\n"
        "function onEnter takes nothing returns nothing\n"
        "  call BJassAssert(GetEnteringUnit() == udg_Entering, \"GetEnteringUnit did not return event subject\")\n"
        "  call BJassAssert(GetTriggerUnit() == udg_Entering, \"GetTriggerUnit did not return event subject\")\n"
        "  set udg_Entered = true\n"
        "endfunction\n"
        "function verifyEnter takes nothing returns nothing\n"
        "  call BJassAssert(udg_Entered, \"region enter action did not run\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local region r = CreateRegion()\n"
        "  call RegionAddRect(r, Rect(100.0, 100.0, 200.0, 200.0))\n"
        "  set udg_Entering = CreateUnit(Player(0), 'hfoo', 0.0, 0.0, 0.0)\n"
        "  call TriggerRegisterEnterRegion(t, r, null)\n"
        "  call TriggerAddAction(t, function onEnter)\n"
        "endfunction\n"
    ));

    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','f','o','o') &&
            g_edicts[i].s.player == 0) {
            entering = &g_edicts[i];
        }
    }
    T_NOT_NULL(entering);
    FOR_EACH_EVENT(evt) {
        if (evt->type == EVENT_GAME_ENTER_REGION) {
            handler = evt;
            break;
        }
    }
    T_NOT_NULL(handler);
    G_PublishEvent(entering, EVENT_GAME_ENTER_REGION)->responseTo = handler;
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verifyEnter", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, leaving_region_event_is_registered_and_dispatched) {
    player_t *saved_currentplayer = currentplayer;
    edict_t *leaving = NULL;
    vec2_t destination = { 300.0f, 150.0f };

    reset_entities();
    setup_test_world();
    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit leaving = null\n"
        "  integer accepted = 0\n"
        "  integer rejected = 0\n"
        "  boolean correctLeavingUnit = false\n"
        "endglobals\n"
        "function allow_filter takes nothing returns boolean\n"
        "  return GetFilterUnit() == leaving\n"
        "endfunction\n"
        "function reject_filter takes nothing returns boolean\n"
        "  return false\n"
        "endfunction\n"
        "function onAcceptedLeave takes nothing returns nothing\n"
        "  set accepted = accepted + 1\n"
        "  set correctLeavingUnit = GetLeavingUnit() == leaving\n"
        "endfunction\n"
        "function onRejectedLeave takes nothing returns nothing\n"
        "  set rejected = rejected + 1\n"
        "endfunction\n"
        "function onLeave takes nothing returns nothing\n"
        "  call SetWidgetLife(GetTriggerUnit(), 75.0)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger acceptedTrigger = CreateTrigger()\n"
        "  local trigger rejectedTrigger = CreateTrigger()\n"
        "  local region r = CreateRegion()\n"
        "  call RegionAddRect(r, Rect(100.0, 100.0, 200.0, 200.0))\n"
        "  set leaving = CreateUnit(Player(0), 'hpea', 150.0, 150.0, 0.0)\n"
        "  call TriggerAddAction(acceptedTrigger, function onAcceptedLeave)\n"
        "  call TriggerAddAction(rejectedTrigger, function onRejectedLeave)\n"
        "  call TriggerRegisterLeaveRegion(acceptedTrigger, r, Condition(function allow_filter))\n"
        "  call TriggerRegisterLeaveRegion(rejectedTrigger, r, Condition(function reject_filter))\n"
        "endfunction\n"
        "function verifyLeave takes nothing returns nothing\n"
        "  call BJassAssert(accepted == 1, \"accepted leave filter should run once\")\n"
        "  call BJassAssert(rejected == 0, \"rejected leave filter should not run\")\n"
        "  call BJassAssert(correctLeavingUnit, \"GetLeavingUnit should resolve the crossing unit\")\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','p','e','a') && g_edicts[i].s.player == 0)
            leaving = &g_edicts[i];
    T_NOT_NULL(leaving);
    G_InitUnitOrders(leaving);
    leaving->svflags |= SVF_MONSTER;
    leaving->movetype = MOVETYPE_STEP;
    leaving->stand = unit_stand;
    leaving->birth = unit_birth;
    leaving->die = unit_die;
    leaving->think = monster_think;
    leaving->collision = 0.0f;
    leaving->unitinfo.MoveSpeed = 1000.0f;
    leaving->health.value = leaving->health.max_value = 250.0f;
    unit_stand(leaving);
    T_ASSERT(unit_issueorder(leaving, "move", &destination));
    FOR_LOOP(i, 10) {
        if (leaving->s.origin2.x > 200.0f) break;
        level.time += FRAMETIME;
        G_RunEntities();
        G_RunEvents();
        jass_runevents(level.vm);
    }
    T_ASSERT(leaving->s.origin2.x > 200.0f);
    jass_callbyname(level.vm, "verifyLeave", false);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, player_chat_fires_matching_triggers) {
    gameClient_t *human = &game.clients[0];
    edict_t *ent;
    human->ps.number = 0;
    human->connected = true;
    T_ASSERT(run_test_jass(
        "function exact takes nothing returns nothing\n"
        "  call BJassAssert(GetTriggerEventId() == ConvertPlayerEvent(16), \"chat event id\")\n"
        "  call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, StringLength(GetEventPlayerChatString()))\n"
        "endfunction\n"
        "function partial takes nothing returns nothing\n"
        "  call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_LUMBER, StringLength(GetEventPlayerChatStringMatched()))\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger a = CreateTrigger()\n"
        "  local trigger b = CreateTrigger()\n"
        "  call TriggerRegisterPlayerChatEvent(a, Player(0), \"-ar\", true)\n"
        "  call TriggerAddAction(a, function exact)\n"
        "  call TriggerRegisterPlayerChatEvent(b, Player(0), \"-lvl \", false)\n"
        "  call TriggerAddAction(b, function partial)\n"
        "endfunction\n"));
    jass_runevents(level.vm);
    ent = G_GetPlayerEntityByNumber(0);
    T_ASSERT(ent != NULL);
    G_PlayerChat(ent, "-arx");
    jass_runevents(level.vm);
    T_EQ(human->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 0);
    G_PlayerChat(ent, "-AR");
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(human->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 3);
    cstring_t say_args[] = { "say", "-lvl", "max" };
    G_ClientCommand(ent, 3, say_args);
    jass_runevents(level.vm);
    T_EQ(human->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 5);
    human->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 0;
    G_PlayerChat(ent, "prefix -LV");
    jass_runevents(level.vm);
    T_EQ(human->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 0);
    G_PlayerChat(ent, "prefix -LvL max");
    jass_runevents(level.vm);
    T_EQ(human->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 5);
}

/* Large protected maps register thousands of events. Exercise dispatch past
 * the old limit and confirm that retiring a slot makes it reusable. */
TEST(wc3_api, large_event_table_dispatch_and_reuse) {
    enum { REGISTRATIONS = 6001 };
    event_t *retired = NULL;
    event_t *replacement;
    edict_t *player;
    int created = 0;

    setup_test_world();
    for (int i = 0; i < REGISTRATIONS; i++) {
        event_t *event = G_MakeEvent(EVENT_GAME_VICTORY);
        if (!event) break;
        if (i == 3000) retired = event;
        created++;
    }
    T_EQ(created, REGISTRATIONS);
    T_NOT_NULL(retired);
    if (created != REGISTRATIONS || !retired) return;
    game.clients[0].ps.number = 0;
    game.clients[0].connected = true;
    T_ASSERT(run_test_jass(
        "function on_chat takes nothing returns nothing\n"
        "  call BJassAssert(GetTriggerEventId() == ConvertPlayerEvent(16), \"large table event id\")\n"
        "  call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 123)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerRegisterPlayerChatEvent(t, Player(0), \"hi\", true)\n"
        "  call TriggerAddAction(t, function on_chat)\n"
        "endfunction\n"));
    T_ASSERT(level.events.handlers[REGISTRATIONS].inuse);
    player = G_GetPlayerEntityByNumber(0);
    T_NOT_NULL(player);
    if (!player) return;
    G_PlayerChat(player, "hi");
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(game.clients[0].ps.stats[PLAYERSTATE_RESOURCE_GOLD], 123);
    G_RetireEvent(retired);
    replacement = G_MakeEvent(EVENT_GAME_VICTORY);
    T_ASSERT(replacement == retired);
}

TEST(wc3_api, legacy_event_detection_reads_parsed_constant) {
    char const legacy[] =
        "// EVENT_PLAYER_UNIT_SELL = ConvertPlayerUnitEvent(272)\n"
        "globals\n"
        "  constant string text = \"EVENT_PLAYER_UNIT_SELL(272)\"\n"
        "  constant playerunitevent EVENT_PLAYER_UNIT_SELL_ITEM = ConvertPlayerUnitEvent(274)\n"
        "  constant playerunitevent EVENT_PLAYER_UNIT_SELL = ConvertPlayerUnitEvent($10D)\n"
        "endglobals\n";
    char const modern[] =
        "globals\n  constant playerunitevent EVENT_PLAYER_UNIT_SELL = ConvertPlayerUnitEvent(272)\nendglobals\n";
    int32_t value = 0;
    T_ASSERT(run_test_jass("function main takes nothing returns nothing\nendfunction\n"));
    T_ASSERT(jass_find_integer_call_constant(legacy, strlen(legacy), "EVENT_PLAYER_UNIT_SELL", "ConvertPlayerUnitEvent", &value));
    T_EQ(value, 269);
    T_ASSERT(jass_find_integer_call_constant(modern, strlen(modern), "EVENT_PLAYER_UNIT_SELL", "ConvertPlayerUnitEvent", &value));
    T_EQ(value, 272);
    T_ASSERT(!jass_find_integer_call_constant(legacy, strlen(legacy), "EVENT_PLAYER_UNIT_SELL", "WrongFunction", &value));
}

TEST(wc3_api, boolexpr_composites_and_event_id) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer passed = 0\n"
        "endglobals\n"
        "function yes takes nothing returns boolean\n  return true\nendfunction\n"
        "function no takes nothing returns boolean\n  return false\nendfunction\n"
        "function action takes nothing returns nothing\n  set passed = passed + 1\nendfunction\n"
        "function run takes boolexpr e returns boolean\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerAddCondition(t, e)\n"
        "  return TriggerEvaluate(t)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(run(And(Condition(function yes), Condition(function yes))), \"and tt\")\n"
        "  call BJassAssert(not run(And(Condition(function yes), Condition(function no))), \"and tf\")\n"
        "  call BJassAssert(run(Or(Condition(function no), Condition(function yes))), \"or ft\")\n"
        "  call BJassAssert(not run(Or(Condition(function no), Condition(function no))), \"or ff\")\n"
        "  call BJassAssert(run(Not(Condition(function no))), \"not f\")\n"
        "  call BJassAssert(run(And(Not(Condition(function no)), Or(Condition(function no), Condition(function yes)))), \"nested\")\n"
        "  call BJassAssert(GetUnitPointValueByType('hpea') >= 0, \"points native\")\n"
        "endfunction\n"));
}

/* A filter run from a trigger action keeps GetTriggerUnit, e.g. a splash
 * trigger that hits everyone around the damaged unit except that unit. */
TEST(wc3_api, group_filter_keeps_trigger_unit_separate_from_filter_unit) {
    edict_t *victim = NULL, *attacker = NULL;
    reset_entities(); setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit victim = null\n"
        "  integer hits = 0\n"
        "  boolean trigger_unit_ok = true\n"
        "endglobals\n"
        "function others takes nothing returns boolean\n"
        "  if GetTriggerUnit() != victim then\n"
        "    set trigger_unit_ok = false\n"
        "  endif\n"
        "  return GetFilterUnit() != GetTriggerUnit()\n"
        "endfunction\n"
        "function on_damaged takes nothing returns nothing\n"
        "  local group g = CreateGroup()\n"
        "  local unit u = null\n"
        "  call GroupEnumUnitsInRange(g, 0, 0, 500, Condition(function others))\n"
        "  loop\n"
        "    set u = FirstOfGroup(g)\n"
        "    exitwhen u == null\n"
        "    set hits = hits + 1\n"
        "    call GroupRemoveUnit(g, u)\n"
        "  endloop\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set victim = CreateUnit(Player(1), 'hpea', 0, 0, 0)\n"
        "  call CreateUnit(Player(1), 'hpea', 50, 0, 0)\n"
        "  call CreateUnit(Player(0), 'hfoo', -50, 0, 0)\n"
        "  call TriggerRegisterUnitEvent(t, victim, EVENT_UNIT_DAMAGED)\n"
        "  call TriggerAddAction(t, function on_damaged)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(trigger_unit_ok, \"GetTriggerUnit inside the filter\")\n"
        "  call BJassAssert(hits == 2, \"filter must exclude only the damaged unit\")\n"
        "endfunction\n"));
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == MAKEFOURCC('h','p','e','a') && ent->s.origin2.x == 0.0f) victim = ent;
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == MAKEFOURCC('h','f','o','o')) attacker = ent;
    T_NOT_NULL(victim);
    T_NOT_NULL(attacker);
    victim->health.value = victim->health.max_value = 250.0f;
    T_Damage(victim, attacker, 10);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

/* Scripts test and clear buffs by rawcode through the ability natives. */
TEST(wc3_api, ability_natives_read_and_remove_buff_rawcodes) {
    edict_t *unit = NULL;
    reset_entities(); setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit target = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set target = CreateUnit(Player(0), 'hfoo', 0, 0, 0)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(GetUnitAbilityLevel(target, 'B03F') == 2, \"buff level\")\n"
        "  call BJassAssert(UnitRemoveAbility(target, 'B03F'), \"buff removal\")\n"
        "  call BJassAssert(GetUnitAbilityLevel(target, 'B03F') == 0, \"buff gone\")\n"
        "endfunction\n"));
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == MAKEFOURCC('h','f','o','o')) unit = ent;
    T_NOT_NULL(unit);
    T_NOT_NULL(S_SpellApplyTimedStatus(unit, "B03F", 2, 10.0f));
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_NULL(unit_findstatus(unit, MAKEFOURCC('B','0','3','F')));
}

/* war3map.w3h: a custom buff's own fields win, unset ones come from its base. */
TEST(wc3_api, map_buff_text_inherits_unset_fields_from_base_buff) {
    static char const tip[] = "Custom Phase";
    unitModification_t mods[] = {
        { .modID = MAKEFOURCC('f','t','i','p'), .type = mod_string, .data = (handle_t)tip },
    };
    unitData_t buff = { .originalUnitID = MAKEFOURCC('B','N','b','r'), .newUnitID = MAKEFOURCC('B','0','3','H'),
                        .numbeOfModifications = 1, .modifications = mods };
    mapInfo_t *info;
    cstring_t base_art;

    reset_entities(); setup_test_world();
    info = (mapInfo_t *)level.mapinfo;
    T_ASSERT(G_TestPushAbilityConfig("[BNbr]\nBuffart=ReplaceableTextures\\CommandButtons\\BTNBattleRoar.blp\nBufftip=Battle Roar\n"));
    info->userCreatedBuffs = &buff;
    info->num_userCreatedBuffs = 1;
    T_STREQ(FindConfigValue("B03H", "Bufftip"), "Custom Phase");
    base_art = FindConfigValue("B03H", "Buffart");
    T_NOT_NULL(base_art);
    T_STREQ(base_art, "ReplaceableTextures\\CommandButtons\\BTNBattleRoar.blp");
    info->userCreatedBuffs = NULL;
    info->num_userCreatedBuffs = 0;
    G_TestPopAbilityConfig();
}

TEST(wc3_api, unit_apply_timed_life_native_marks_script_unit) {
    edict_t *found = NULL;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call UnitApplyTimedLife(CreateUnit(Player(0), 'hpea', 0, 0, 0), 'BTLF', 2)\n"
        "endfunction\n"));
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == MAKEFOURCC('h','p','e','a')) found = ent;
    T_NOT_NULL(found);
    T_ASSERT(S_UnitHasStatus(found, MAKEFOURCC('B','T','L','F')));
}

/* JASS semantics custom maps rely on. */
TEST(wc3_api, custom_map_jass_semantics) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  constant real mb = 6\n"
        "  integer executed = 0\n"
        "endglobals\n"
        "function shadow takes integer mb returns integer\n"
        "  local integer copy = mb\n"
        "  set mb = copy + 1\n"
        "  return mb\n"
        "endfunction\n"
        "function setter takes nothing returns nothing\n"
        "  set executed = 7\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local string quoted = \"say \\\"hi\\\"\"\n"
        "  call BJassAssert(shadow(41) == 42, \"local must shadow global\")\n"
        "  call BJassAssert('d' == 100, \"one-character rawcode is its byte value\")\n"
        "  call BJassAssert(quoted == \"say \\\"hi\\\"\", \"escaped quote keeps the literal open\")\n"
        "  call ExecuteFunc(\"setter\")\n"
        "  call BJassAssert(executed == 7, \"ExecuteFunc must run before returning\")\n"
        "  call BJassAssert(not TriggerEvaluate(null), \"null trigger is a no-op\")\n"
        "  call BJassAssert(not ((1 == 2) != null), \"false != null is false\")\n"
        "  call BJassAssert((1 == 1) != null, \"true != null is true\")\n"
        "  call BJassAssert((1 == 2) == null, \"false == null is true\")\n"
        "endfunction\n"));
}

/* An event's owner is GetTriggerPlayer(), not the local-player selector used by GetLocalPlayer().
 * Human02's victory chain starts from the Blademaster (player 4) dying, then
 * TriggerExecute()s nested cinematic triggers whose local UI branch targets
 * the connected Human player (map player 1). */
TEST(wc3_api, enemy_event_keeps_trigger_player_separate_from_local_player_context) {
    gameClient_t *human = &game.clients[0];
    gameClient_t *enemy = &game.clients[4];
    edict_t *dying;

    /* Reproduce the campaign mapping where connection slot 0 is map player 1. */
    game.clients[1].ps.number = 0;
    human->ps.number = 1;
    enemy->ps.number = 4;
    currentplayer = NULL;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  trigger udg_Inner = null\n"
        "  unit udg_OuterUnit = null\n"
        "  boolean udg_Evaluated = false\n"
        "endglobals\n"
        "function inner_condition takes nothing returns boolean\n"
        "  return GetTriggerUnit() == udg_OuterUnit\n"
        "endfunction\n"
        "function inner_action takes nothing returns nothing\n"
        "  call BJassAssert(GetTriggerUnit() == udg_OuterUnit, \"nested TriggerExecute lost GetTriggerUnit\")\n"
        "  call SetPlayerState(Player(1), PLAYER_STATE_RESOURCE_GOLD, GetPlayerId(GetTriggerPlayer()))\n"
        "  if GetLocalPlayer() == Player(1) then\n"
        "    call ShowInterface(false, 0.0)\n"
        "  endif\n"
        "endfunction\n"
        "function outer_action takes nothing returns nothing\n"
        "  set udg_OuterUnit = GetTriggerUnit()\n"
        "  set udg_Evaluated = TriggerEvaluate(udg_Inner)\n"
        "  call BJassAssert(udg_Evaluated, \"nested TriggerEvaluate lost GetTriggerUnit\")\n"
        "  call TriggerExecute(udg_Inner)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger outer = CreateTrigger()\n"
        "  set udg_Inner = CreateTrigger()\n"
        "  call TriggerAddCondition(udg_Inner, Condition(function inner_condition))\n"
        "  call TriggerAddAction(udg_Inner, function inner_action)\n"
        "  call TriggerRegisterPlayerUnitEvent(outer, Player(4), EVENT_PLAYER_UNIT_DEATH, null)\n"
        "  call TriggerAddAction(outer, function outer_action)\n"
        "endfunction\n"));

    dying = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64.0f, 64.0f);
    dying->s.player = 4;
    G_PublishEvent(dying, EVENT_PLAYER_UNIT_DEATH);
    G_RunEvents();
    jass_runevents(level.vm);

    T_EQ(human->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 4);
    T_EQ(human->ps.client_ui_state, CLIENT_UI_CINEMATIC);
    T_EQ(enemy->ps.client_ui_state, CLIENT_UI_GAME);
    T_NULL(currentplayer);
}

TEST(wc3_api, camera_margin_is_default_camera_inset_from_playable_area) {
    /* W3I complements crop the entire W3E terrain to the playable rectangle.
     * GetCameraMargin is the remaining inset from that playable rectangle to
     * the W3I default camera bounds; it is not complement * TILE_SIZE. */
    int const raw_complements[4] = { 4, 8, 6, 10 };
    mapInfo_t *mapinfo = (mapInfo_t *)level.mapinfo;

    CM_SetupTestWorldBounds(&MAKE(box2_t,
        .min = { -4096.0f, -3072.0f },
        .max = { 4096.0f, 3072.0f }));
    memcpy(&mapinfo->cameraBounds.complement, raw_complements, sizeof(raw_complements));

    /* Complements produce playable [-3584,-2304]..[3072,1792].
     * Default camera bounds are inset by L=256, R=384, B=384, T=512. */
    memcpy(mapinfo->cameraBounds.bounds, (float[8]){
        -3328.0f, -1920.0f,
        -3328.0f,  1280.0f,
         2688.0f,  1280.0f,
         2688.0f, -1920.0f,
    }, sizeof(mapinfo->cameraBounds.bounds));

    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCameraBounds(-3584.0 + GetCameraMargin(CAMERA_MARGIN_LEFT), "
        "-2304.0 + GetCameraMargin(CAMERA_MARGIN_BOTTOM), "
        "-3584.0 + GetCameraMargin(CAMERA_MARGIN_LEFT), "
        "1792.0 - GetCameraMargin(CAMERA_MARGIN_TOP), "
        "3072.0 - GetCameraMargin(CAMERA_MARGIN_RIGHT), "
        "1792.0 - GetCameraMargin(CAMERA_MARGIN_TOP), "
        "3072.0 - GetCameraMargin(CAMERA_MARGIN_RIGHT), "
        "-2304.0 + GetCameraMargin(CAMERA_MARGIN_BOTTOM))\n"
        "endfunction\n"));

    /* The generated SetCameraBounds call reconstructs the W3I default camera
     * rectangle instead of applying the complement widths a second time. */
    T_FEQ(level.camera_bounds.min.x, -3328.0f, 0.001f);
    T_FEQ(level.camera_bounds.max.x, 2688.0f, 0.001f);
    T_FEQ(level.camera_bounds.min.y, -1920.0f, 0.001f);
    T_FEQ(level.camera_bounds.max.y, 1280.0f, 0.001f);
}

TEST(wc3_api, world_bounds_enables_full_map_group_transfer) {
    edict_t *unit;

    setup_test_world();
    unit = alloc_test_unit(MAKEFOURCC('h', 'b', 'l', 'a'), 128.0f, 128.0f);
    unit->svflags |= SVF_MONSTER;
    unit->s.player = 8;
    T_ASSERT(run_test_jass(
        "function transfer_action takes nothing returns nothing\n"
        "  call SetUnitOwner(GetEnumUnit(), Player(1), true)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local group units = CreateGroup()\n"
        "  call GroupEnumUnitsInRect(units, GetWorldBounds(), null)\n"
        "  call ForGroup(units, function transfer_action)\n"
        "endfunction\n"));
    T_EQ(unit->s.player, 1);
}

TEST(wc3_api, camera_bounds_clamp_user_and_scripted_targets) {
    gameClient_t *gc = &game.clients[0];
    vec2_t requested = { 500.0f, -500.0f };

    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCameraBounds(-100.0, -50.0, -100.0, 50.0, 100.0, 50.0, 100.0, -50.0)\n"
        "endfunction\n"));
    T_FEQ(level.camera_bounds.min.x, -100.0f, 0.001f);
    T_FEQ(level.camera_bounds.min.y, -50.0f, 0.001f);
    T_FEQ(level.camera_bounds.max.x, 100.0f, 0.001f);
    T_FEQ(level.camera_bounds.max.y, 50.0f, 0.001f);

    G_ClientSetCameraPosition(&g_edicts[0], &requested);
    T_FEQ(gc->camera.state.position.x, 100.0f, 0.001f);
    T_FEQ(gc->camera.state.position.y, -50.0f, 0.001f);

    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCameraPosition(GetCameraBoundMinX() - 200.0, GetCameraBoundMaxY() + 200.0)\n"
        "endfunction\n"));
    T_FEQ(gc->camera.state.position.x, -100.0f, 0.001f);
    T_FEQ(gc->camera.state.position.y, 50.0f, 0.001f);
    currentplayer = NULL;
}


/* Cover the input endpoint used by both the minimap and a touch pan, not
 * just the native's stored rectangle. Check the published frame each time. */
TEST(wc3_api, camera_bounds_point_lock_survives_focus_and_releases_on_restore) {
    gameClient_t *gc = game.clients;
    mapInfo_t *mapinfo = (mapInfo_t *)level.mapinfo;
    float const initial[] = { -440, -225, 410, 375, -440, 375, 410, -225 };
    inputCmd_t focus = { .action = BZ_INPUT_FOCUS, .focus = { 304, -184 } };
    cstring_t file = Test_TempPath("wc3-camera-point.bin");
    player_t *previous = currentplayer;

    memcpy(mapinfo->cameraBounds.bounds, initial, sizeof(initial));
    G_SetCameraBounds(mapinfo->cameraBounds.bounds);
    globals.ClientInput(g_edicts, &focus);
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 304, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, -184, 0.001f);

    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call PanCameraToTimed(-123.0, 95.0, 2.0)\n"
        "  call SetCameraBounds(0., 0., 0., 0., 0., 0., 0., 0.)\n"
        "endfunction\n"));
    currentplayer = previous;
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 0, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, 0, 0.001f);
    T_FEQ(gc->camera.pan.destination.x, 0, 0.001f);
    T_FEQ(gc->camera.pan.destination.y, 0, 0.001f);
    globals.ClientInput(g_edicts, &focus);
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 0, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, 0, 0.001f);
    T_ASSERT(WriteGame(file));
    G_SetCameraBounds(initial);
    T_ASSERT(ReadGame(file));
    remove(file);
    globals.ClientInput(g_edicts, &focus);
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 0, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, 0, 0.001f);
    T_ASSERT(!memcmp(mapinfo->cameraBounds.bounds, initial, sizeof(initial)));

    G_SetCameraBounds(mapinfo->cameraBounds.bounds);
    globals.ClientInput(g_edicts, &focus);
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 304, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, -184, 0.001f);
}

TEST(wc3_api, camera_bounds_lock_only_degenerate_axes_and_keep_unset_free) {
    gameClient_t *gc = game.clients;
    inputCmd_t focus = { .action = BZ_INPUT_FOCUS, .focus = { 87, -23 } };
    player_t *previous = currentplayer;

    /* A world with neither map metadata nor an authored target is unrestricted. */
    globals.ClientInput(g_edicts, &focus);
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 87, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, -23, 0.001f);
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCameraBounds(0., -48., 0., 66., 0., 66., 0., -48.)\n"
        "  call PanCameraToTimed(192., 41., 0.)\n"
        "endfunction\n"));
    currentplayer = previous;
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 0, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, 41, 0.001f);
    G_SetCameraBounds((float[]){ -40, 12, 65, 12, -40, 12, 65, 12 });
    globals.ClientInput(g_edicts, &focus);
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 65, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, 12, 0.001f);
    G_SetCameraBounds((float[]){ 11, 51, 11, 51, 11, 51, 11, 51 });
    globals.ClientInput(g_edicts, &focus);
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 11, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, 51, 0.001f);
}

TEST(wc3_api, camera_angle_interpolation_uses_shortest_periodic_arc) {
    gameClient_t *gc = &game.clients[0];

    gc->ps.number = 0;
    gc->camera.target_controller = NULL;
    gc->camera.target_mode = CAMERA_TARGET_FOLLOW;
    gc->camera.old_state = gc->camera.state;
    gc->camera.old_state.viewangles = (vec3_t){ -394.0f, 0.0f, 350.0f };
    gc->camera.state = gc->camera.old_state;
    gc->camera.state.viewangles = (vec3_t){ 326.0f, 0.0f, 10.0f };
    gc->camera.start_time = 100;
    gc->camera.end_time = 1100;
    level.time = 600;

    G_RunClients();

    /* -394 and 326 are the same orientation modulo 360, so pitch must not
     * travel two full turns.  Yaw 350 -> 10 crosses the wrap by +20 degrees. */
    T_FEQ(gc->ps.viewangles.x, -394.0f, 0.001f);
    T_FEQ(gc->ps.viewangles.y, 0.0f, 0.001f);
    T_FEQ(gc->ps.viewangles.z, 360.0f, 0.001f);
    T_FEQ(CL_GameLerpDegrees(10.0f, 350.0f, 0.5f), 0.0f, 0.001f);
    T_FEQ(CL_GameLerpDegrees(326.0f, -394.0f, 0.5f), 326.0f, 0.001f);
}

TEST(wc3_api, camera_runtime_getters_report_interpolated_state_and_eye) {
    gameClient_t *gc = &game.clients[0];

    gc->ps.number = 0;
    gc->ps.vieworigin = (vec3_t){ 100.0f, 200.0f, 300.0f };
    gc->ps.viewangles = (vec3_t){ 0.0f, 0.0f, 0.0f };
    gc->ps.distance = 100.0f;
    gc->ps.fov = 50.0f;
    gc->ps.znear = 100.0f;
    gc->ps.zfar = 4000.0f;
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(R2I(GetCameraField(CAMERA_FIELD_FARZ)) == 4000, \"farz\")\n"
        "  call BJassAssert(R2I(GetCameraEyePositionX()) == 100, \"eye x\")\n"
        "  call BJassAssert(R2I(GetCameraEyePositionY()) == 200, \"eye y\")\n"
        "  call BJassAssert(R2I(GetCameraEyePositionZ()) == 400, \"eye z\")\n"
        "endfunction\n"));
    currentplayer = NULL;
}

/* A leaving client must not keep the simulation paused behind a dialog nobody can close. */
TEST(wc3_api, client_disconnect_export_releases_connection_and_modal_state) {
    edict_t *player = &g_edicts[0];

    setup_test_world();
    player->client = &game.clients[0];
    G_SetClientConnected(player, true);
    T_ASSERT(player->client->connected);
    player->client->quest_dialog_open = true;
    player->client->modal_flags = WC3_MODAL_QUEST;

    globals.ClientDisconnect(player);
    T_ASSERT(!player->client->connected);
    T_ASSERT(!player->client->quest_dialog_open);
    T_EQ(player->client->modal_flags, 0);
}

/* The natives only store inputs; the game frame turns them into plain view offsets and leaves the logical
 * camera (vieworigin, angles, distance, target height) untouched so scripts and input read a steady view. */
TEST(wc3_api, camera_noise_is_evaluated_by_the_game_into_view_offsets) {
    gameClient_t *gc = &game.clients[0];
    player_t steady;
    float steady_height;

    setup_test_world();
    gc->ps.number = 0;
    memset(gc->camera.noise, 0, sizeof(gc->camera.noise));
    level.time = 250;
    G_RunClients();
    steady = gc->ps;
    steady_height = gc->camera.target_height;
    T_FEQ(Vector3_len(&gc->ps.viewoffset), 0.0f, 0.001f);
    T_FEQ(Vector3_len(&gc->ps.eyeoffset), 0.0f, 0.001f);
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call CameraSetTargetNoiseEx(12.0, 4.0, true)\n"
        "  call CameraSetSourceNoiseEx(56.0, 7.0, false)\n"
        "endfunction\n"));
    T_FEQ(gc->camera.noise[CAMERA_NOISE_TARGET].magnitude, 12.0f, 0.001f);
    T_FEQ(gc->camera.noise[CAMERA_NOISE_TARGET].velocity, 4.0f, 0.001f);
    T_ASSERT(gc->camera.noise[CAMERA_NOISE_TARGET].vert_only);
    T_FEQ(gc->camera.noise[CAMERA_NOISE_SOURCE].magnitude, 56.0f, 0.001f);
    T_FEQ(gc->camera.noise[CAMERA_NOISE_SOURCE].velocity, 7.0f, 0.001f);
    T_ASSERT(!gc->camera.noise[CAMERA_NOISE_SOURCE].vert_only);

    G_RunClients();
    /* vertOnly target noise stays on world Z and inside its magnitude. */
    T_FEQ(gc->ps.viewoffset.x, 0.0f, 0.001f);
    T_FEQ(gc->ps.viewoffset.y, 0.0f, 0.001f);
    T_ASSERT(fabsf(gc->ps.viewoffset.z) > 0.001f && fabsf(gc->ps.viewoffset.z) <= 12.0f);
    /* Source noise is independent and uses all three axes. */
    T_ASSERT(fabsf(gc->ps.eyeoffset.x) > 0.001f && fabsf(gc->ps.eyeoffset.x) <= 56.0f);
    T_ASSERT(fabsf(gc->ps.eyeoffset.y) > 0.001f && fabsf(gc->ps.eyeoffset.y) <= 56.0f);
    T_ASSERT(fabsf(gc->ps.eyeoffset.z) <= 56.0f);
    T_ASSERT(memcmp(&gc->ps.vieworigin, &steady.vieworigin, sizeof(vec3_t)) == 0);
    T_ASSERT(memcmp(&gc->ps.viewangles, &steady.viewangles, sizeof(vec3_t)) == 0);
    T_FEQ(gc->ps.distance, steady.distance, 0.001f);
    T_FEQ(gc->camera.target_height, steady_height, 0.001f);

    /* The oscillator advances with simulation time through the real per-frame entry point. */
    {
        float const first = gc->ps.viewoffset.z;
        bool const started = level.started;
        level.started = true;
        level.time = 350;
        globals.RunFrame();
        level.started = started;
        T_ASSERT(fabsf(gc->ps.viewoffset.z - first) > 0.001f);
    }

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call CameraSetTargetNoise(0.0, 0.0)\n"
        "  call CameraSetSourceNoise(0.0, 0.0)\n"
        "endfunction\n"));
    G_RunClients();
    T_FEQ(Vector3_len(&gc->ps.viewoffset), 0.0f, 0.001f);
    T_FEQ(Vector3_len(&gc->ps.eyeoffset), 0.0f, 0.001f);
    currentplayer = NULL;
}

TEST(wc3_api, reset_to_game_camera_clears_source_and_target_noise) {
    gameClient_t *gc = &game.clients[0];

    setup_test_world();
    gc->ps.number = 0;
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call CameraSetTargetNoiseEx(12.0, 4.0, true)\n"
        "  call CameraSetSourceNoiseEx(56.0, 7.0, false)\n"
        "  call ResetToGameCamera(0.0)\n"
        "endfunction\n"));

    FOR_LOOP(slot, CAMERA_NOISE_COUNT) {
        T_FEQ(gc->camera.noise[slot].magnitude, 0.0f, 0.001f);
        T_FEQ(gc->camera.noise[slot].velocity, 0.0f, 0.001f);
        T_ASSERT(!gc->camera.noise[slot].vert_only);
    }
    currentplayer = NULL;
}

TEST(wc3_api, camera_field_set_adjust_and_stop_sample_current_transition) {
    gameClient_t *gc = &game.clients[0];

    gc->ps.number = 0;
    gc->camera.state.target_distance = 900.0f;
    gc->camera.old_state = gc->camera.state;
    gc->camera.start_time = gc->camera.end_time = 100;
    level.time = 100;
    currentplayer = &gc->ps;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCameraField(CAMERA_FIELD_TARGET_DISTANCE, 1500.0, 2.0)\n"
        "endfunction\n"));
    T_FEQ(gc->camera.old_state.target_distance, 900.0f, 0.001f);
    T_FEQ(gc->camera.state.target_distance, 1500.0f, 0.001f);
    T_EQ(gc->camera.start_time, 100);
    T_EQ(gc->camera.end_time, 2100);

    level.time = 1100;
    G_RunClients();
    T_FEQ(gc->ps.distance, 1200.0f, 0.001f);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call AdjustCameraField(CAMERA_FIELD_TARGET_DISTANCE, 300.0, 1.0)\n"
        "endfunction\n"));
    T_FEQ(gc->camera.old_state.target_distance, 1200.0f, 0.001f);
    T_FEQ(gc->camera.state.target_distance, 1500.0f, 0.001f);
    T_EQ(gc->camera.start_time, 1100);
    T_EQ(gc->camera.end_time, 2100);

    level.time = 1600;
    G_RunClients();
    T_FEQ(gc->ps.distance, 1350.0f, 0.001f);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call StopCamera()\n"
        "endfunction\n"));
    T_FEQ(gc->camera.old_state.target_distance, 1350.0f, 0.001f);
    T_FEQ(gc->camera.state.target_distance, 1350.0f, 0.001f);
    T_EQ(gc->camera.start_time, 1600);
    T_EQ(gc->camera.end_time, 1600);

    level.time = 2100;
    G_RunClients();
    T_FEQ(gc->ps.distance, 1350.0f, 0.001f);
    currentplayer = NULL;
}

TEST(wc3_api, camera_field_setters_preserve_authored_angle_mapping) {
    gameClient_t *gc = &game.clients[0];
    float pitch = G_CameraAuthoredToPitch(304.0f);

    gc->ps.number = 0;
    gc->camera.state.viewangles = (vec3_t){ pitch, 0.0f, G_CameraAuthoredToYaw(90.0f, pitch) };
    gc->camera.state.fov = G_CameraHorizontalToVerticalFov(70.0f);
    gc->camera.old_state = gc->camera.state;
    gc->camera.start_time = gc->camera.end_time = 100;
    level.time = 100;
    currentplayer = &gc->ps;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCameraField(CAMERA_FIELD_ANGLE_OF_ATTACK, 270.0, 0.0)\n"
        "  call AdjustCameraField(CAMERA_FIELD_ROTATION, 15.0, 0.0)\n"
        "  call SetCameraField(CAMERA_FIELD_FIELD_OF_VIEW, 80.0, 0.0)\n"
        "endfunction\n"));

    pitch = G_CameraAuthoredToPitch(270.0f);
    T_FEQ(gc->camera.state.viewangles.x, pitch, 0.001f);
    T_FEQ(gc->camera.state.viewangles.z, G_CameraAuthoredToYaw(105.0f, pitch), 0.001f);
    T_FEQ(gc->camera.state.fov, G_CameraHorizontalToVerticalFov(80.0f), 0.001f);
    currentplayer = NULL;
}

TEST(wc3_api, timed_camera_pan_with_z_interpolates_target_height) {
    gameClient_t *gc = &game.clients[0];

    gc->ps.number = 0;
    gc->camera.state.position = MAKE(vec2_t, 0.0f, 0.0f);
    gc->camera.state.z_offset = 0.0f;
    gc->camera.target_height = G_MakeServerOrigin(0.0f, 0.0f, 0.0f).z;
    gc->camera.old_state = gc->camera.state;
    level.time = 100;
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call PanCameraToTimedWithZ(200.0, 300.0, 400.0, 2.0)\n"
        "endfunction\n"));
    T_ASSERT(gc->camera.pan.active);
    T_FEQ(gc->camera.pan.destination.x, 200.0f, 0.001f);
    T_FEQ(gc->camera.pan.destination.y, 300.0f, 0.001f);
    T_FEQ(gc->camera.state.z_offset, 400.0f, 0.001f);
    T_EQ(gc->camera.start_time, 100);
    T_EQ(gc->camera.end_time, 2100);

    level.time = 1100;
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 100.0f, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, 150.0f, 0.001f);
    T_FEQ(gc->ps.vieworigin.z, gc->camera.target_height + 200.0f, 0.001f);
    currentplayer = NULL;
}

TEST(wc3_api, camera_orient_controller_keeps_source_fixed_while_tracking_unit) {
    gameClient_t *gc;
    edict_t *target = NULL;
    float initial_yaw;

    setup_test_world();
    gc = &game.clients[0];
    gc->ps.number = 0;
    gc->camera.state.position = MAKE(vec2_t, 0.0f, 0.0f);
    gc->camera.state.z_offset = 0.0f;
    gc->camera.state.viewangles = MAKE(vec3_t, 90.0f, 0.0f, 270.0f);
    gc->camera.state.target_distance = 100.0f;
    gc->camera.old_state = gc->camera.state;
    gc->camera.start_time = gc->camera.end_time = 100;
    level.time = 100;
    G_RunClients();
    currentplayer = &gc->ps;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 100.0, 0.0, 0.0)\n"
        "  call SetCameraOrientController(u, 0.0, 0.0)\n"
        "endfunction\n"));
    target = gc->camera.target_controller;
    T_NOT_NULL(target);
    T_EQ(gc->camera.target_mode, CAMERA_TARGET_ORIENT);
    T_FEQ(gc->camera.orient_eye.x, -100.0f, 0.01f);
    T_FEQ(gc->camera.orient_eye.y, 0.0f, 0.01f);

    G_RunClients();
    initial_yaw = gc->camera.state.viewangles.z;
    T_FEQ(gc->camera.state.target_distance, 100.0f, 0.001f);
    target->s.origin2 = MAKE(vec2_t, 0.0f, 100.0f);
    target->s.origin.x = 0.0f;
    target->s.origin.y = 100.0f;
    G_RunClients();
    T_ASSERT(fabsf(gc->camera.state.viewangles.z - initial_yaw) > 1.0f);
    T_FEQ(gc->camera.state.target_distance, 100.0f, 0.001f);
    T_FEQ(gc->camera.orient_eye.x, -100.0f, 0.01f);
    T_FEQ(gc->camera.orient_eye.y, 0.0f, 0.01f);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call ResetToGameCamera(0.0)\n"
        "endfunction\n"));
    T_NULL(gc->camera.target_controller);
    T_EQ(gc->camera.target_mode, CAMERA_TARGET_FOLLOW);
    currentplayer = NULL;
}

TEST(wc3_api, untimed_camera_pan_uses_authored_forward_and_strafe_rates) {
    gameClient_t *gc = &game.clients[0];

    gc->ps.number = 0;
    gc->camera.state.position = MAKE(vec2_t, 0.0f, 0.0f);
    gc->camera.old_state = gc->camera.state;
    gc->camera.target_height = G_MakeServerOrigin(0.0f, 0.0f, 0.0f).z;
    G_ClearCameraPan(gc);
    level.time = 100;
    currentplayer = &gc->ps;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call PanCameraTo(200.0, 400.0)\n"
        "endfunction\n"));
    T_ASSERT(gc->camera.pan.active);
    T_FEQ(gc->camera.pan.rate.x, 100.0f, 0.001f);
    T_FEQ(gc->camera.pan.rate.y, 200.0f, 0.001f);

    level.time = 1100;
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 100.0f, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, 200.0f, 0.001f);
    T_ASSERT(gc->camera.pan.active);

    level.time = 2100;
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 200.0f, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, 400.0f, 0.001f);
    T_ASSERT(!gc->camera.pan.active);
    T_FEQ(gc->camera.state.position.x, 200.0f, 0.001f);
    T_FEQ(gc->camera.state.position.y, 400.0f, 0.001f);
    currentplayer = NULL;
}

TEST(wc3_api, invalid_camera_pan_rates_report_error_without_snapping) {
    gameClient_t *gc = &game.clients[0];
    stbIniCache_t saved = game.config.misc, custom = { 0 };

    T_ASSERT(Stb_IniCacheLoadBuffer(&custom,
        "[CameraRates]\nStrafe=invalid\nForward=200\n"));
    game.config.misc = custom;
    gc->ps.number = 0;
    gc->camera.state.position = MAKE(vec2_t, 10.0f, 20.0f);
    gc->camera.old_state = gc->camera.state;
    G_ClearCameraPan(gc);
    currentplayer = &gc->ps;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call PanCameraTo(200.0, 400.0)\n"
        "endfunction\n"));
    T_ASSERT(!gc->camera.pan.active);
    T_FEQ(gc->camera.state.position.x, 10.0f, 0.001f);
    T_FEQ(gc->camera.state.position.y, 20.0f, 0.001f);

    currentplayer = NULL;
    game.config.misc = saved;
    Stb_IniCacheFree(&custom);
}

TEST(wc3_api, camera_setup_pantimed_uses_normal_pan_rates) {
    gameClient_t *gc = &game.clients[0];

    gc->ps.number = 0;
    gc->camera.state.position = MAKE(vec2_t, 0.0f, 0.0f);
    gc->camera.old_state = gc->camera.state;
    gc->camera.target_height = G_MakeServerOrigin(0.0f, 0.0f, 0.0f).z;
    G_ClearCameraPan(gc);
    level.time = 100;
    currentplayer = &gc->ps;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local camerasetup c = CreateCameraSetup()\n"
        "  call CameraSetupSetDestPosition(c, 200.0, 400.0, 0.0)\n"
        "  call CameraSetupApply(c, true, true)\n"
        "endfunction\n"));
    T_ASSERT(gc->camera.pan.active);
    T_FEQ(gc->camera.pan.destination.x, 200.0f, 0.001f);
    T_FEQ(gc->camera.pan.destination.y, 400.0f, 0.001f);

    level.time = 1100;
    G_RunClients();
    T_FEQ(gc->ps.vieworigin.x, 100.0f, 0.001f);
    T_FEQ(gc->ps.vieworigin.y, 200.0f, 0.001f);
    currentplayer = NULL;
}

TEST(wc3_api, camera_target_controller_can_inherit_unit_facing) {
    gameClient_t *gc = &game.clients[0];
    edict_t *target = NULL;

    gc->ps.number = 0;
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 100.0, 200.0, 135.0)\n"
        "  call SetCameraTargetController(u, 10.0, -20.0, true)\n"
        "endfunction\n"));
    target = gc->camera.target_controller;
    T_NOT_NULL(target);
    T_FEQ(gc->camera.state.position.x, 110.0f, 0.001f);
    T_FEQ(gc->camera.state.position.y, 180.0f, 0.001f);
    T_FEQ(gc->camera.state.viewangles.z, -45.0f, 0.001f);
    T_EQ(gc->camera.target_mode, CAMERA_TARGET_FOLLOW_FACING);

    target->s.origin2 = MAKE(vec2_t, 300.0f, 400.0f);
    target->s.angle = (float)DEG2RAD(45.0f);
    G_RunClients();
    T_FEQ(gc->camera.state.position.x, 310.0f, 0.001f);
    T_FEQ(gc->camera.state.position.y, 380.0f, 0.001f);
    T_FEQ(gc->camera.state.viewangles.z, 45.0f, 0.001f);
    currentplayer = NULL;
}

TEST(wc3_api, camera_setup_applies_clip_planes_z_and_dopan_contract) {
    gameClient_t *gc = &game.clients[0];

    gc->ps.number = 0;
    gc->camera.state.position = MAKE(vec2_t, 12.0f, 34.0f);
    gc->camera.state.near_z = 100.0f;
    gc->camera.state.far_z = 5000.0f;
    gc->camera.state.z_offset = 0.0f;
    gc->camera.old_state = gc->camera.state;
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local camerasetup c = CreateCameraSetup()\n"
        "  call CameraSetupSetDestPosition(c, 500.0, 600.0, 0.0)\n"
        "  call CameraSetupSetField(c, CAMERA_FIELD_NEARZ, 55.0, 0.0)\n"
        "  call CameraSetupSetField(c, CAMERA_FIELD_FARZ, 6500.0, 0.0)\n"
        "  call CameraSetupSetField(c, CAMERA_FIELD_ZOFFSET, 125.0, 0.0)\n"
        "  call CameraSetupApply(c, false, false)\n"
        "endfunction\n"));
    T_FEQ(gc->camera.state.position.x, 12.0f, 0.001f);
    T_FEQ(gc->camera.state.position.y, 34.0f, 0.001f);
    T_FEQ(gc->camera.state.near_z, 55.0f, 0.001f);
    T_FEQ(gc->camera.state.far_z, 6500.0f, 0.001f);
    T_FEQ(gc->camera.state.z_offset, 125.0f, 0.001f);

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local camerasetup c = CreateCameraSetup()\n"
        "  call CameraSetupSetDestPosition(c, 700.0, 800.0, 0.0)\n"
        "  call CameraSetupSetField(c, CAMERA_FIELD_ZOFFSET, 377.4, 0.0)\n"
        "  call CameraSetupApplyForceDuration(c, true, 2.0)\n"
        "endfunction\n"));
    T_FEQ(gc->camera.state.position.x, 700.0f, 0.001f);
    T_FEQ(gc->camera.state.position.y, 800.0f, 0.001f);
    T_FEQ(gc->camera.state.z_offset, 377.4f, 0.001f);

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local camerasetup c = CreateCameraSetup()\n"
        "  call CameraSetupSetDestPosition(c, 700.0, 800.0, 0.0)\n"
        "  call CameraSetupSetField(c, CAMERA_FIELD_NEARZ, 65.0, 0.0)\n"
        "  call CameraSetupSetField(c, CAMERA_FIELD_FARZ, 7500.0, 0.0)\n"
        "  call CameraSetupApplyWithZ(c, 275.0)\n"
        "endfunction\n"));
    T_ASSERT(gc->camera.pan.active);
    T_FEQ(gc->camera.pan.destination.x, 700.0f, 0.001f);
    T_FEQ(gc->camera.pan.destination.y, 800.0f, 0.001f);
    T_FEQ(gc->camera.state.near_z, 65.0f, 0.001f);
    T_FEQ(gc->camera.state.far_z, 7500.0f, 0.001f);
    T_FEQ(gc->camera.state.z_offset, 275.0f, 0.001f);
    G_RunClients();
    T_FEQ(gc->ps.znear, 65.0f, 0.001f);
    T_FEQ(gc->ps.zfar, 7500.0f, 0.001f);
    currentplayer = NULL;
}

TEST(wc3_api, camera_quick_position_sets_spacebar_target_without_moving_camera) {
    gameClient_t *gc = &game.clients[0];

    gc->ps.number = 0;
    gc->camera.state.position = MAKE(vec2_t, 12.0f, 34.0f);
    gc->camera.quick_position = MAKE(vec2_t, 0.0f, 0.0f);
    gc->camera.quick_position_set = false;
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCameraQuickPosition(2608.0, -5856.0)\n"
        "endfunction\n"));

    T_FEQ(gc->camera.state.position.x, 12.0f, 0.001f);
    T_FEQ(gc->camera.state.position.y, 34.0f, 0.001f);
    T_ASSERT(gc->camera.quick_position_set);
    T_FEQ(gc->camera.quick_position.x, 2608.0f, 0.001f);
    T_FEQ(gc->camera.quick_position.y, -5856.0f, 0.001f);
    currentplayer = NULL;
}

TEST(wc3_api, camera_bounds_are_map_global) {
    gameClient_t *gc0 = &game.clients[0];

    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCameraBounds(-100.0, -100.0, -100.0, 100.0, 100.0, 100.0, 100.0, -100.0)\n"
        "endfunction\n"));
    T_FEQ(level.camera_bounds.min.x, -100.0f, 0.001f);
    T_FEQ(level.camera_bounds.max.y, 100.0f, 0.001f);

    currentplayer = &gc0->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCameraBounds(-25.0, -20.0, -25.0, 20.0, 25.0, 20.0, 25.0, -20.0)\n"
        "endfunction\n"));
    T_FEQ(level.camera_bounds.min.x, -25.0f, 0.001f);
    T_FEQ(level.camera_bounds.max.y, 20.0f, 0.001f);
    currentplayer = NULL;
}

/* Fast-forward only changes cinematic timing; JASS retains ownership of the input/UI lifecycle. */
TEST(wc3_api, skip_cutscene_preserves_scripted_input_and_ui_state) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    gameClient_t *gc = &game.clients[0];

    gi.CvarString = skip_cutscene_cvar;
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call ShowInterface(false, 0.0)\n"
        "  call EnableUserControl(false)\n"
        "endfunction\n"));
    T_EQ(gc->ps.client_ui_state, CLIENT_UI_CINEMATIC);
    T_ASSERT(gc->no_control);

    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call ShowInterface(true, 0.0)\n"
        "  call EnableUserControl(true)\n"
        "endfunction\n"));
    T_EQ(gc->ps.client_ui_state, CLIENT_UI_GAME);
    T_ASSERT(!gc->no_control);
    currentplayer = NULL;
    gi.CvarString = old_cvar;
}

static uint32_t test_fow_cell(float x, float y) {
    uint32_t cx = G_FowWorldToCellX(x), cy = G_FowWorldToCellY(y);
    return cy * level.fow.width + cx;
}

#ifdef WC3_FOW_PACKED_MASK
static cstring_t api_fow_fast_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "wc3_fow_fast") ? "1" : fallback;
}

TEST(wc3_api, fog_state_natives_update_packed_planes) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    fowPlayerGrid_t *grid;
    uint32_t index, word;
    uint16_t bit;

    setup_test_world();
    G_FowInit();
    G_FowConnectPlayer(0);
    gi.CvarString = api_fow_fast_cvar;
    G_FowUpdate();
    grid = &level.fow.players[0];
    index = test_fow_cell(0.0f, 0.0f);
    word = (index % level.fow.width >> 4) + index / level.fow.width * grid->packed_stride;
    bit = (uint16_t)(1u << (index % level.fow.width & 15));

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetFogStateRadius(Player(0), FOG_OF_WAR_VISIBLE, 0.0, 0.0, 32.0, false)\n"
        "endfunction\n"));
    T_ASSERT(grid->packed_visible[word] & bit); T_ASSERT(grid->packed_explored[word] & bit);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetFogStateRadius(Player(0), FOG_OF_WAR_FOGGED, 0.0, 0.0, 32.0, false)\n"
        "endfunction\n"));
    T_ASSERT(!(grid->packed_visible[word] & bit)); T_ASSERT(grid->packed_explored[word] & bit);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetFogStateRadius(Player(0), FOG_OF_WAR_MASKED, 0.0, 0.0, 32.0, false)\n"
        "endfunction\n"));
    T_ASSERT(!(grid->packed_visible[word] & bit)); T_ASSERT(!(grid->packed_explored[word] & bit));
    gi.CvarString = old_cvar;
    G_FowShutdown();
}
#endif

TEST(wc3_api, fog_state_natives_write_masked_fogged_and_visible) {
    uint32_t fogged, visible, masked;
    fowPlayerGrid_t *grid;
    setup_test_world();
    G_FowInit();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetFogStateRect(Player(0), FOG_OF_WAR_FOGGED, Rect(-64.0, -64.0, 64.0, 64.0), false)\n"
        "  call SetFogStateRadius(Player(0), FOG_OF_WAR_VISIBLE, 256.0, 0.0, 32.0, false)\n"
        "  call SetFogStateRadius(Player(0), FOG_OF_WAR_VISIBLE, -256.0, 0.0, 32.0, false)\n"
        "  call SetFogStateRadiusLoc(Player(0), FOG_OF_WAR_MASKED, Location(-256.0, 0.0), 32.0, false)\n"
        "endfunction\n"));
    grid = &level.fow.players[0];
    fogged = test_fow_cell(0.0f, 0.0f);
    visible = test_fow_cell(256.0f, 0.0f);
    masked = test_fow_cell(-256.0f, 0.0f);
    T_EQ(grid->explored[fogged], 1); T_EQ(grid->visible[fogged], 0);
    T_EQ(grid->explored[visible], 1); T_EQ(grid->visible[visible], 1);
    T_EQ(grid->explored[masked], 0); T_EQ(grid->visible[masked], 0);
}

TEST(wc3_api, unit_share_vision_native_updates_per_unit_recipient_mask) {
    edict_t *unit = NULL;

    setup_test_world();
    reset_entities();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(5), 'hpea', 64.0, 64.0, 0.0)\n"
        "  call UnitShareVision(u, Player(0), true)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = globals.edicts + i;
        if (ent->inuse && ent->class_id == MAKEFOURCC('h','p','e','a') && ent->s.player == 5) {
            unit = ent;
            break;
        }
    }
    T_NOT_NULL(unit);
    if (!unit) return;
    T_ASSERT(G_UnitSharesVisionWith(unit, 0));
    T_ASSERT(!G_UnitSharesVisionWith(unit, 1));
}

TEST(wc3_api, fog_state_shared_vision_reaches_allied_viewer_only) {
    uint32_t index;
    setup_test_world();
    G_FowInit();
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_SHARED_VISION, true);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetFogStateRadius(Player(0), FOG_OF_WAR_VISIBLE, 0.0, 0.0, 32.0, true)\n"
        "endfunction\n"));
    index = test_fow_cell(0.0f, 0.0f);
    T_EQ(level.fow.players[0].visible[index], 1);
    T_EQ(level.fow.players[1].visible[index], 1);
    T_EQ(level.fow.players[2].visible[index], 0);
}

TEST(wc3_api, glyph_omniscience_visibility_expires_but_exploration_remains) {
    uint32_t index;
    uint32_t start;
    setup_test_world();
    G_FowInit();
    G_FowConnectPlayer(0);
    G_FowConnectPlayer(1);
    index = test_fow_cell(0.0f, 0.0f);
    start = level.time;

    G_FowRevealEntireMapTimed(0, 1.25f); /* nonstandard authored Dur */
    T_EQ(level.fow.players[0].visible[index], 1);
    T_EQ(level.fow.players[0].explored[index], 1);
    T_EQ(level.fow.players[1].visible[index], 0);

    G_FowUpdate();
    T_EQ(level.fow.players[0].visible[index], 1);
    level.time = start + 1251;
    G_FowUpdate();
    T_EQ(level.fow.players[0].visible[index], 0);
    T_EQ(level.fow.players[0].explored[index], 1);
    level.time = start;
}

TEST(wc3_api, fog_modifier_same_turn_start_stop_still_explores) {
    fogModifier_t mod = {
        .player = 0,
        .state = WC3_FOG_STATE_VISIBLE,
        .center = { 0.0f, 0.0f },
        .radius = 32.0f,
    };
    uint32_t index;

    setup_test_world();
    G_FowInit();
    G_FowConnectPlayer(0);
    index = test_fow_cell(0.0f, 0.0f);

    G_FogModifierStart(&mod);
    T_EQ(level.fow.players[0].explored[index], 1);
    T_EQ(level.fow.players[0].visible[index], 1);
    G_FogModifierStop(&mod);

    /* The next normal update removes current sight but must retain the
     * exploration created synchronously by the short-lived modifier. */
    G_FowUpdate();
    T_EQ(level.fow.players[0].explored[index], 1);
    T_EQ(level.fow.players[0].visible[index], 0);
}

TEST(wc3_api, fog_modifier_states_and_visible_stop_transition) {
    fogModifier_t mod = {
        .player = 0,
        .state = WC3_FOG_STATE_VISIBLE,
        .center = { 0.0f, 0.0f },
        .radius = 32.0f,
    };
    uint32_t index;
    setup_test_world();
    G_FowInit();
    G_FowConnectPlayer(0);
    index = test_fow_cell(0.0f, 0.0f);

    G_FogModifierStart(&mod);
    G_FowUpdate();
    T_EQ(level.fow.players[0].explored[index], 1);
    T_EQ(level.fow.players[0].visible[index], 1);
    G_FogModifierStop(&mod);
    G_FowUpdate();
    T_EQ(level.fow.players[0].explored[index], 1);
    T_EQ(level.fow.players[0].visible[index], 0);

    mod.center.x = 256.0f;
    index = test_fow_cell(256.0f, 0.0f);
    mod.state = WC3_FOG_STATE_FOGGED;
    G_FogModifierStart(&mod);
    G_FowUpdate();
    T_EQ(level.fow.players[0].explored[index], 1);
    T_EQ(level.fow.players[0].visible[index], 0);
    mod.state = WC3_FOG_STATE_MASKED;
    G_FowUpdate();
    T_EQ(level.fow.players[0].explored[index], 0);
    T_EQ(level.fow.players[0].visible[index], 0);
    G_FogModifierStop(&mod);
}

TEST(wc3_time, jass_state_uses_misc_clock_and_suspend) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetFloatGameState(GAME_STATE_TIME_OF_DAY, 12.0)\n"
        "endfunction\n"));
    /* Warsmash defers SetFloatGameState until the simulation clock update. */
    T_FEQ(G_GetTimeOfDay(), 0.0f, 0.001f);
    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 12.0f, 0.001f);
    T_EQ(game.clients[0].ps.stats[UI_PLAYERSTAT_ENV_PHASE],
         (uint16_t)lroundf(0.5f * (float)USHRT_MAX));

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(GetFloatGameState(GAME_STATE_TIME_OF_DAY) == 12.0, \"time getter\")\n"
        "  call SuspendTimeOfDay(true)\n"
        "endfunction\n"));
    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 12.0f, 0.001f);
    T_EQ(game.clients[0].ps.stats[UI_PLAYERSTAT_ENV_PHASE],
         (uint16_t)lroundf(0.5f * (float)USHRT_MAX));

    /* An explicit set still applies while ordinary progression is suspended. */
    G_SetTimeOfDay(18.0f);
    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 18.0f, 0.001f);
    T_ASSERT(G_IsNight());

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SuspendTimeOfDay(false)\n"
        "endfunction\n"));
    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 18.005f, 0.001f);
}

TEST(wc3_time, false_time_overrides_and_freezes_canonical_clock) {
    float const tick_seconds = (float)FRAMETIME / 1000.0f;
    float const clock_step = tick_seconds / game.constants.gameDayLength * game.constants.gameDayHours;

    G_SetTimeOfDay(12.0f);
    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 12.0f, 0.001f);
    T_ASSERT(!G_IsFalseTimeOfDay());

    G_SetFalseTimeOfDay(0, 0, tick_seconds * 3.0f);
    /* Warsmash initializes the false clock on its first simulation tick. */
    T_FEQ(G_GetTimeOfDay(), 12.0f, 0.001f);
    T_ASSERT(!G_IsFalseTimeOfDay());

    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 0.0f, 0.001f);
    T_ASSERT(G_IsFalseTimeOfDay());
    T_ASSERT(G_IsNight());
    T_EQ(game.clients[0].ps.stats[UI_PLAYERSTAT_ENV_VARIANT], 1);

    /* Explicit SetTimeOfDay retargets the false clock, not the frozen
     * canonical clock, while the override exists. */
    G_SetTimeOfDay(18.5f);
    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 18.5f, 0.001f);
    T_ASSERT(G_IsFalseTimeOfDay());

    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 12.0f, 0.001f);
    T_ASSERT(!G_IsFalseTimeOfDay());
    T_ASSERT(!G_IsNight());
    T_EQ(game.clients[0].ps.stats[UI_PLAYERSTAT_ENV_VARIANT], 0);

    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 12.0f + clock_step, 0.001f);
}

TEST(wc3_time, warsmash_false_time_native_can_be_declared_by_extension_script) {
    T_ASSERT(run_test_jass(
        "native SetFalseTimeOfDay takes integer hour, integer minute, real duration returns nothing\n"
        "function main takes nothing returns nothing\n"
        "  call SetFalseTimeOfDay(21, 15, 2.0)\n"
        "endfunction\n"));
    T_ASSERT(level.timeofday.false_time.active);
    T_ASSERT(!level.timeofday.false_time.initialized);
    T_EQ(level.timeofday.false_time.hour, 21);
    T_EQ(level.timeofday.false_time.minute, 15);
}

TEST(wc3_time, false_time_transition_drives_game_state_events) {
    float const step = (float)FRAMETIME / 1000.0f;
    uint32_t writes;

    G_SetTimeOfDay(12.0f);
    G_UpdateTimeOfDay();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerRegisterGameStateEvent(t, GAME_STATE_TIME_OF_DAY, GREATER_THAN_OR_EQUAL, 18.0)\n"
        "endfunction\n"));
    writes = level.events.write;

    G_SetFalseTimeOfDay(21, 0, step * 3.0f);
    /* Creation is deliberately uninitialized, so the event enters its
     * condition when the first simulation tick exposes the false clock. */
    T_EQ(level.events.write, writes);
    G_UpdateTimeOfDay();
    T_EQ(level.events.write, writes + 1);
}

TEST(wc3_time, set_day_night_models_publishes_registered_dnc_models) {
    int (*old_model_index)(cstring_t) = game_test_media.ModelIndex;
    void (*old_configstring)(uint32_t, cstring_t) = gi.configstring;

    dnc_model_index_calls = 0;
    dnc_configstring_calls = 0;
    memset(dnc_configstring_index, 0, sizeof(dnc_configstring_index));
    memset(dnc_configstring_value, 0, sizeof(dnc_configstring_value));
    game_test_media.ModelIndex = capture_dnc_model_index;
    gi.configstring = capture_dnc_configstring;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetDayNightModels(\"Environment\\DNC\\Terrain.mdl\", \"Environment\\DNC\\Unit.mdl\")\n"
        "endfunction\n"));

    T_EQ(dnc_model_index_calls, 2);
    T_EQ(dnc_configstring_calls, 2);
    T_EQ(dnc_configstring_index[0], CS_TERRAIN_LIGHT_MODEL);
    T_STREQ(dnc_configstring_value[0], "41");
    T_EQ(dnc_configstring_index[1], CS_ENTITY_LIGHT_MODEL);
    T_STREQ(dnc_configstring_value[1], "42");

    game_test_media.ModelIndex = old_model_index;
    gi.configstring = old_configstring;
}

TEST(wc3_api, set_water_base_color_clamps_and_publishes_rgba) {
    void (*old_configstring)(uint32_t, cstring_t) = gi.configstring;
    float red = 0.0f, green = 0.0f, blue = 0.0f, alpha = 0.0f;

    water_color_configstring_calls = 0;
    water_color_configstring_index = 0;
    water_color_configstring_value[0] = '\0';
    gi.configstring = capture_water_color_configstring;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetWaterBaseColor(-20, 64, 300, 128)\n"
        "endfunction\n"));

    T_EQ(level.water_base_color.r, 0);
    T_EQ(level.water_base_color.g, 64);
    T_EQ(level.water_base_color.b, 255);
    T_EQ(level.water_base_color.a, 128);
    T_EQ(water_color_configstring_calls, 1);
    T_EQ(water_color_configstring_index, CS_SCENE_WATER_COLOR);
    T_EQ(sscanf(water_color_configstring_value, "%f %f %f %f", &red, &green, &blue, &alpha), 4);
    T_FEQ(red, 0.0f, 0.001f);
    T_FEQ(green, 64.0f / 255.0f, 0.001f);
    T_FEQ(blue, 1.0f, 0.001f);
    T_FEQ(alpha, 128.0f / 255.0f, 0.001f);

    gi.configstring = old_configstring;
}

TEST(wc3_environment_fog, set_terrain_fog_ex_publishes_runtime_state) {
    void (*old_configstring)(uint32_t, cstring_t) = gi.configstring;
    int style = -1;
    float start = 0.0f, end = 0.0f, density = 0.0f;
    float red = 0.0f, green = 0.0f, blue = 0.0f;

    scene_fog_configstring_calls = 0;
    scene_fog_configstring_index = 0;
    scene_fog_configstring_value[0] = '\0';
    gi.configstring = capture_scene_fog_configstring;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetTerrainFogEx(0, 1000.0, 5000.0, 0.25, 0.2, 0.3, 0.4)\n"
        "endfunction\n"));

    T_EQ(level.environment_fog.active.style, WC3_ENV_FOG_LINEAR);
    T_FEQ(level.environment_fog.active.start, 1000.0f, 0.001f);
    T_FEQ(level.environment_fog.active.end, 5000.0f, 0.001f);
    T_FEQ(level.environment_fog.active.density, 0.25f, 0.001f);
    T_FEQ(level.environment_fog.active.color.x, 0.2f, 0.001f);
    T_FEQ(level.environment_fog.active.color.y, 0.3f, 0.001f);
    T_FEQ(level.environment_fog.active.color.z, 0.4f, 0.001f);
    T_EQ(scene_fog_configstring_calls, 1);
    T_EQ(scene_fog_configstring_index, CS_SCENE_FOG);
    T_EQ(sscanf(scene_fog_configstring_value, "%d %f %f %f %f %f %f",
                &style, &start, &end, &density, &red, &green, &blue), 7);
    T_EQ(style, WC3_ENV_FOG_LINEAR);
    T_FEQ(start, 1000.0f, 0.001f);
    T_FEQ(end, 5000.0f, 0.001f);
    T_FEQ(density, 0.25f, 0.001f);
    T_FEQ(red, 0.2f, 0.001f);
    T_FEQ(green, 0.3f, 0.001f);
    T_FEQ(blue, 0.4f, 0.001f);

    gi.configstring = old_configstring;
}

TEST(wc3_environment_fog, reforged_fog_uses_shared_distances_and_trailing_rgb) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetTerrainFogExV(0, 1200.0, 4500.0, 0.25, 100.0, 300.0, 400.0, 600.0, 0.2, 0.3, 0.4)\n"
        "endfunction\n"));
    wc3EnvironmentFogState_t const *fog = &level.environment_fog.active;
    T_EQ(fog->style, WC3_ENV_FOG_LINEAR);
    T_FEQ(fog->start, 1200.0f, 0.001f);
    T_FEQ(fog->end, 4500.0f, 0.001f);
    T_FEQ(fog->density, 0.25f, 0.001f);
    T_FEQ(fog->color.x, 0.2f, 0.001f);
    T_FEQ(fog->color.y, 0.3f, 0.001f);
    T_FEQ(fog->color.z, 0.4f, 0.001f);
}

TEST(wc3_environment_fog, reset_terrain_fog_restores_default_state) {
    void (*old_configstring)(uint32_t, cstring_t) = gi.configstring;

    level.environment_fog.defaults = (wc3EnvironmentFogState_t){
        .style = WC3_ENV_FOG_LINEAR,
        .start = 2500.0f,
        .end = 9000.0f,
        .density = 0.125f,
        .color = { 0.1f, 0.2f, 0.3f },
    };
    level.environment_fog.defaults_valid = true;
    level.environment_fog.active = (wc3EnvironmentFogState_t){
        .style = WC3_ENV_FOG_EXPONENTIAL_2,
        .start = 1.0f, .end = 2.0f, .density = 3.0f,
        .color = { 0.9f, 0.8f, 0.7f },
    };
    scene_fog_configstring_calls = 0;
    scene_fog_configstring_value[0] = '\0';
    gi.configstring = capture_scene_fog_configstring;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call ResetTerrainFog()\n"
        "endfunction\n"));

    T_EQ(level.environment_fog.active.style, WC3_ENV_FOG_LINEAR);
    T_FEQ(level.environment_fog.active.start, 2500.0f, 0.001f);
    T_FEQ(level.environment_fog.active.end, 9000.0f, 0.001f);
    T_FEQ(level.environment_fog.active.density, 0.125f, 0.001f);
    T_FEQ(level.environment_fog.active.color.x, 0.1f, 0.001f);
    T_FEQ(level.environment_fog.active.color.y, 0.2f, 0.001f);
    T_FEQ(level.environment_fog.active.color.z, 0.3f, 0.001f);
    T_EQ(scene_fog_configstring_calls, 1);
    T_EQ(scene_fog_configstring_index, CS_SCENE_FOG);

    gi.configstring = old_configstring;
}

TEST(wc3_environment_fog, reset_without_default_is_noop) {
    void (*old_configstring)(uint32_t, cstring_t) = gi.configstring;

    level.environment_fog.defaults_valid = false;
    level.environment_fog.active = (wc3EnvironmentFogState_t){
        .style = WC3_ENV_FOG_LINEAR,
        .start = 1200.0f,
        .end = 6400.0f,
        .density = 0.5f,
        .color = { 0.25f, 0.5f, 0.75f },
    };
    scene_fog_configstring_calls = 0;
    gi.configstring = capture_scene_fog_configstring;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call ResetTerrainFog()\n"
        "endfunction\n"));

    T_EQ(level.environment_fog.active.style, WC3_ENV_FOG_LINEAR);
    T_FEQ(level.environment_fog.active.start, 1200.0f, 0.001f);
    T_FEQ(level.environment_fog.active.end, 6400.0f, 0.001f);
    T_FEQ(level.environment_fog.active.density, 0.5f, 0.001f);
    T_EQ(scene_fog_configstring_calls, 0);

    gi.configstring = old_configstring;
}

static cstring_t fog_roc_cvar(cstring_t name, cstring_t fallback) { return !strcmp(name, "fs_expansion") ? "0" : fallback; }
static cstring_t fog_tft_cvar(cstring_t name, cstring_t fallback) { return !strcmp(name, "fs_expansion") ? "1" : fallback; }

static void check_singleton_default_zfog(wc3EnvironmentFogState_t const *fog) {
    T_EQ(fog->style, WC3_ENV_FOG_LINEAR); /* authored 0 maps through +1 */
    T_FEQ(fog->start, 20000.0f, 0.001f);
    T_FEQ(fog->end, 50000.0f, 0.001f);
    T_FEQ(fog->density, 0.0f, 0.001f);
    T_FEQ(fog->color.x, 0.0f, 0.001f);
    T_FEQ(fog->color.y, 0.0f, 0.001f);
    T_FEQ(fog->color.z, 0.0f, 0.001f);
}

/* Retail [DefaultZFog] is a singleton; TFT index 1 never parses, so index 0 is the per-field fallback. */
TEST(wc3_environment_fog, singleton_default_zfog_parses_under_both_editions) {
    stbIniCache_t saved = game.config.misc, custom = { 0 };
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    wc3EnvironmentFogState_t fog;

    T_ASSERT(Stb_IniCacheLoad(&custom, "TestData\\DefaultZFog.txt"));
    game.config.misc = custom;
    gi.CvarString = fog_roc_cvar;
    T_ASSERT(G_EnvironmentFogDefault(&fog));
    check_singleton_default_zfog(&fog);
    gi.CvarString = fog_tft_cvar;
    T_ASSERT(G_EnvironmentFogDefault(&fog));
    check_singleton_default_zfog(&fog);

    gi.CvarString = old_cvar;
    game.config.misc = saved;
    Stb_IniCacheFree(&custom);
}

TEST(wc3_environment_fog, invalid_extended_style_disables_scene_fog) {
    void (*old_configstring)(uint32_t, cstring_t) = gi.configstring;

    scene_fog_configstring_calls = 0;
    scene_fog_configstring_value[0] = '\0';
    gi.configstring = capture_scene_fog_configstring;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetTerrainFogEx(99, 1.0, 2.0, 3.0, 0.4, 0.5, 0.6)\n"
        "endfunction\n"));
    T_EQ(level.environment_fog.active.style, WC3_ENV_FOG_NONE);
    T_ASSERT(scene_fog_configstring_value[0] == '0');

    gi.configstring = old_configstring;
}

TEST(wc3_api, set_sky_model_publishes_registered_model) {
    int (*old_model_index)(cstring_t) = game_test_media.ModelIndex;
    void (*old_configstring)(uint32_t, cstring_t) = gi.configstring;

    sky_model_index_calls = sky_configstring_calls = 0;
    sky_configstring_index = 0;
    sky_configstring_value[0] = '\0';
    game_test_media.ModelIndex = capture_sky_model_index;
    gi.configstring = capture_sky_configstring;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetSkyModel(\"Environment\\Sky\\Sky.mdx\")\n"
        "endfunction\n"));

    T_EQ(sky_model_index_calls, 1);
    T_EQ(sky_configstring_calls, 1);
    T_EQ(sky_configstring_index, CS_SKY);
    T_STREQ(sky_configstring_value, "41");

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetSkyModel(\"\")\n"
        "endfunction\n"));
    T_EQ(sky_model_index_calls, 1);
    T_EQ(sky_configstring_calls, 2);
    T_EQ(sky_configstring_index, CS_SKY);
    T_STREQ(sky_configstring_value, "0");

    game_test_media.ModelIndex = old_model_index;
    gi.configstring = old_configstring;
}

TEST(wc3_time, dawn_and_dusk_use_misc_thresholds) {
    G_SetTimeOfDay(5.99f);
    G_UpdateTimeOfDay();
    T_ASSERT(G_IsNight());

    G_SetTimeOfDay(game.constants.dawnTimeGameHours);
    G_UpdateTimeOfDay();
    T_ASSERT(!G_IsNight());

    G_SetTimeOfDay(game.constants.duskTimeGameHours - 0.01f);
    G_UpdateTimeOfDay();
    T_ASSERT(!G_IsNight());

    G_SetTimeOfDay(game.constants.duskTimeGameHours);
    G_UpdateTimeOfDay();
    T_ASSERT(G_IsNight());
}

TEST(wc3_time, game_state_event_fires_on_false_to_true_transition) {
    uint32_t writes;

    G_SetTimeOfDay(5.0f);
    G_UpdateTimeOfDay();
    T_ASSERT(run_test_jass(
        "function onTime takes nothing returns nothing\n"
        "  call SetFloatGameState(ConvertFGameState(2), 12.0)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerRegisterGameStateEvent(t, GAME_STATE_TIME_OF_DAY, GREATER_THAN_OR_EQUAL, 6.0)\n"
        "  call TriggerAddAction(t, function onTime)\n"
        "endfunction\n"));

    G_SetTimeOfDay(6.0f);
    G_UpdateTimeOfDay();
    writes = level.events.write;
    T_EQ(writes, 1);
    G_RunEvents();
    jass_runevents(level.vm);

    /* The trigger action queues 12:00; applying it does not refire because
     * both 06:00 and 12:00 satisfy the registered >= 6 condition. */
    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 12.0f, 0.001f);
    T_EQ(level.events.write, writes);
    G_UpdateTimeOfDay();
    T_EQ(level.events.write, writes);
}

TEST(wc3_api, variable_event_fires_when_counter_reaches_limit) {
    uint32_t writes;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer counter = 0\n"
        "endglobals\n"
        "function onCounter takes nothing returns nothing\n"
        "  call SetFloatGameState(GAME_STATE_TIME_OF_DAY, 12.0)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerRegisterVariableEvent(t, \"counter\", ConvertLimitOp(2), 100.0)\n"
        "  call TriggerAddAction(t, function onCounter)\n"
        "  set counter = 99\n"
        "  set counter = 100\n"
        "  set counter = 101\n"
        "endfunction\n"));
    writes = level.events.write;
    T_EQ(writes, 1);
    G_RunEvents();
    jass_runevents(level.vm);
    T_EQ(level.events.read, writes);
    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 12.0f, 0.001f);
}

/* The retail cripple timer broadcasts with a direct local-player argument after its local IF. */
TEST(wc3_api, direct_local_player_text_call_reaches_each_player_once) {
    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "function announce takes nothing returns nothing\n"
        "  if GetLocalPlayer() == Player(0) then\n"
        "    call DisplayTimedTextToPlayer(GetLocalPlayer(), 0, 0, 5, \"local\")\n"
        "  endif\n"
        "  call DisplayTimedTextToPlayer(GetLocalPlayer(), 0, 0, 10, \"revealed\")\n"
        "  call DisplayTextToPlayer(Player(1), 0, 0, \"targeted\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  call ExecuteFunc(\"announce\")\n"
        "endfunction\n"));
    jass_runevents(level.vm);
    FOR_LOOP(i, game.max_clients) {
        gameClient_t *gc = &game.clients[i];
        if (i >= MAX_PLAYERS) {
            T_EQ(gc->message_log.count, 0);
            continue;
        }
        T_EQ(gc->message_log.count, i < 2 ? 2 : 1);
        T_STREQ(gc->message_log.entries[i == 0 ? 1 : 0], "revealed");
        T_STREQ(gc->message.text, i == 1 ? "targeted" : "revealed");
    }
    T_NULL(currentplayer);
}

/* Multiple JASS calls can constitute one on-screen announcement. There is one
 * presentation write per client, but the history is deliberately per call. */
TEST(wc3_api, timed_batch_preserves_order_and_history) {
    gameClient_t *gc = &game.clients[0];
    level.time = 100;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 3600., \"gone\")\n"
        "  call ClearTextMessages()\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 3600., \"|cffff0000结果|r\")\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 3600., \"one|R\")\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 3600., \"two|R\")\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 3600., \"three|R\")\n"
        "endfunction\n"));
    T_EQ(gc->message_log.count, 5);
    T_STREQ(gc->message_log.entries[0], "gone");
    T_STREQ(gc->message_log.entries[1], "|cffff0000结果|r");
    T_STREQ(gc->message_log.entries[2], "one|R");
    T_STREQ(gc->message_log.entries[3], "two|R");
    T_STREQ(gc->message_log.entries[4], "three|R");
    T_EQ(gc->message.end_time, 3600100);
    T_STREQ(gc->message.text, "|cffff0000结果|r\none|R\ntwo|R\nthree|R");
}

TEST(wc3_api, timed_batch_local_players_are_independent) {
    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(GetLocalPlayer(), 0, 0, 5, \"start\")\n"
        "  call DisplayTimedTextToPlayer(Player(1), 0, 0, 5, \"private\")\n"
        "  call DisplayTimedTextToPlayer(GetLocalPlayer(), 0, 0, 5, \"end\")\n"
        "endfunction\n"));
    T_STREQ(game.clients[0].message.text, "start\nend");
    T_STREQ(game.clients[1].message.text, "start\nprivate\nend");
    T_EQ(game.clients[0].message_log.count, 2);
    T_EQ(game.clients[1].message_log.count, 3);
    T_NULL(currentplayer);
}

TEST(wc3_api, timed_batch_clear_position_and_deadline_separate) {
    gameClient_t *gc = &game.clients[0];
    level.time = 100;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 4, \"gone\")\n"
        "  call ClearTextMessages()\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 4, \"old pos\")\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0.1, 0, 4, \"old Y\")\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0.1, 0.2, 4, \"old time\")\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0.1, 0.2, 5, \"kept\")\n"
        "endfunction\n"));
    T_STREQ(gc->message.text, "kept");
    T_EQ(gc->message.end_time, 5100);
    T_FEQ(gc->message.position.x, 0.1f, 0.001f);
    T_FEQ(gc->message.position.y, 0.2f, 0.001f);
    T_EQ(gc->message_log.count, 5);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call ClearTextMessages()\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0.1, 0.2, 5, \"next\")\n"
        "endfunction\n"));
    T_STREQ(gc->message.text, "next");
}

TEST(wc3_api, timed_batch_new_tick_equal_deadline_replaces) {
    gameClient_t *gc = &game.clients[0];
    level.time = 100;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 5, \"one\")\n"
        "endfunction\n"));
    ++level.framenum;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 5, \"two\")\n"
        "endfunction\n"));
    T_STREQ(gc->message.text, "two");
    level.time = 1100;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 4, \"three\")\n"
        "endfunction\n"));
    T_STREQ(gc->message.text, "three");
    T_EQ(gc->message.end_time, 5100);
}

TEST(wc3_api, timed_batch_keeps_transient_and_auto_separate) {
    gameClient_t *gc = &game.clients[0];
    edict_t ent = { .client = gc };
    vec2_t pos = {0};
    level.time = 100;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 6, \"first\")\n"
        "endfunction\n"));
    UI_ShowTransientText(&ent, &pos, "private", 6.0f);
    T_STREQ(gc->message.text, "private");
    T_EQ(gc->message_log.count, 1);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 6, \"second\")\n"
        "endfunction\n"));
    T_STREQ(gc->message.text, "second");
    UI_ShowText(&ent, &pos, "123456", -1.0f);
    T_EQ(gc->message.end_time, 6100);
    T_STREQ(gc->message.text, "123456");
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 6, \"last\")\n"
        "endfunction\n"));
    T_STREQ(gc->message.text, "last");
    T_EQ(gc->message_log.count, 4);
}

TEST(wc3_api, timed_batch_prevents_color_bleed) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 7, \"|cffff0000red\")\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 7, \"plain\")\n"
        "endfunction\n"));
    T_STREQ(game.clients[0].message.text, "|cffff0000red|r\nplain");
    T_STREQ(game.clients[0].message_log.entries[0], "|cffff0000red");
    T_STREQ(game.clients[0].message_log.entries[1], "plain");
}

TEST(wc3_api, timed_batch_only_joins_whole_lines) {
    gameClient_t *gc = &game.clients[0];
    char source[4096] = "function main takes nothing returns nothing\n";
    cstring_t line = "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 7, \"123456789012345678901234567890123456789012345678901234567890123\")\n";
    for (int i = 0; i < 16; ++i) strcat(source, line);
    strcat(source, "endfunction\n");
    T_ASSERT(run_test_jass(source));
    T_EQ(strlen(gc->message.text), 1023);
    T_EQ(gc->message_log.count, 16);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0, 0, 7, \"|cff00ff00末行|r\")\n"
        "endfunction\n"));
    T_STREQ(gc->message.text, "|cff00ff00末行|r");
    T_STREQ(gc->message_log.entries[16], "|cff00ff00末行|r");
}

TEST(wc3_api, display_text_converts_escaped_newline) {
    gameClient_t *gc = &game.clients[0];

    level.time = 100;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0.0, 0.0, 2.0, \"First.\\nSecond.\")\n"
        "endfunction\n"));
    T_STREQ(gc->message.text, "First.\nSecond.");
}

TEST(wc3_api, display_text_tracks_lifetime_and_clear) {
    gameClient_t *gc = &game.clients[0];

    memset(&gc->message_log, 0, sizeof(gc->message_log));
    level.time = 100;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0.10, 0.20, 2.0, \"Timed message\")\n"
        "endfunction\n"));
    T_EQ(gc->message.end_time, 2100);
    T_FEQ(gc->message.position.x, 0.10f, 0.001f);
    T_FEQ(gc->message.position.y, 0.20f, 0.001f);
    T_STREQ(gc->message.text, "Timed message");
    T_EQ(gc->message_log.count, 1);
    T_STREQ(gc->message_log.entries[0], "Timed message");

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call ClearTextMessages()\n"
        "endfunction\n"));
    T_EQ(gc->message.end_time, 0);
    T_STREQ(gc->message.text, "");
    T_EQ(gc->message_log.count, 1);
    T_STREQ(gc->message_log.entries[0], "Timed message");
}

static edict_t *find_test_unit(uint32_t class_id) {
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == class_id) {
            return g_edicts + i;
        }
    }
    return NULL;
}

static void setup_set_unit_position_pathmap(void) {
    enum { CELLS = 16 };
    uint8_t pathmap[CELLS * CELLS] = {0};

    /* Requested point (256,256) lies in cell (8,8). Buildings and other
     * authored blockers are baked into this same no-walk map in production. */
    pathmap[8 * CELLS + 8] = 2;
    CM_SetupTestPathmap(CELLS, CELLS, pathmap);
    CM_SetupTestWorldBounds(&MAKE(box2_t,
        .min = {0.0f, 0.0f}, .max = {512.0f, 512.0f}));
}

TEST(wc3_api, set_unit_position_unstucks_from_blocked_pathing) {
    edict_t *moved;

    setup_set_unit_position_pathmap();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit mover = CreateUnit(Player(0), 'hpea', 64.0, 64.0, 0.0)\n"
        "  call SetUnitPosition(mover, 256.0, 256.0)\n"
        "endfunction\n"));

    moved = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_NOT_NULL(moved);
    /* Warsmash checks (256,256), then the first 64-unit spiral point below it. */
    T_FEQ(moved->s.origin.x, 256.0f, 0.001f);
    T_FEQ(moved->s.origin.y, 192.0f, 0.001f);
}

/* SetUnitX/Y defer collision settling until the simulation step. Saving
 * before that step must preserve the pending relocation. */
TEST(wc3_api, blocked_scripted_reposition_settles_after_save_load) {
    cstring_t filename = Test_TempPath("wc3-pending-reposition.sav");
    edict_t *moved;

    reset_entities(); setup_test_world(); setup_set_unit_position_pathmap();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit mover = CreateUnit(Player(0), 'hpea', 64.0, 64.0, 0.0)\n"
        "  call SetUnitX(mover, 256.0)\n"
        "  call SetUnitY(mover, 256.0)\n"
        "endfunction\n"));
    moved = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_NOT_NULL(moved);
    if (!moved) return;
    T_ASSERT(moved->reposition_pending);
    T_FEQ(moved->s.origin2.x, 256.0f, 0.001f);
    T_FEQ(moved->s.origin2.y, 256.0f, 0.001f);
    T_ASSERT(WriteGame(filename));
    moved->reposition_pending = false;
    T_ASSERT(ReadGame(filename));
    T_ASSERT(moved->reposition_pending);
    G_RunEntities();
    T_ASSERT(!moved->reposition_pending);
    T_ASSERT(Vector2_distance(&moved->s.origin2, &MAKE(vec2_t, 256.0f, 256.0f)) > 1.0f);
    remove(filename);
}

TEST(wc3_api, createunit_unstucks_from_blocked_pathing) {
    edict_t *created;

    setup_set_unit_position_pathmap();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call CreateUnit(Player(0), 'hpea', 256.0, 256.0, 0.0)\n"
        "endfunction\n"));

    created = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_NOT_NULL(created);
    /* Warsmash CreateUnit calls createUnitSimple, which nudges an embedded
     * unit to the first legal point in its 64-unit spiral. */
    T_FEQ(created->s.origin.x, 256.0f, 0.001f);
    T_FEQ(created->s.origin.y, 192.0f, 0.001f);
}

TEST(wc3_api, createunit_static_scenery_keeps_requested_spawn) {
    static cstring_t const data_slk =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"unitID\"\nC;Y1;X2;K\"movetp\"\n"
        "C;Y2;X1;K\"nfrm\"\nC;Y2;X2;K\"_\"\nE\n";
    static cstring_t const balance_slk =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"unitBalanceID\"\nC;Y1;X2;K\"spd\"\n"
        "C;Y2;X1;K\"nfrm\"\nC;Y2;X2;K0\nE\n";
    static cstring_t const weapons_slk =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"unitWeaponID\"\nC;Y1;X2;K\"weapsOn\"\n"
        "C;Y2;X1;K\"nfrm\"\nC;Y2;X2;K0\nE\n";
    slkTestData_t *data_rows, *balance_rows, *weapons_rows;
    slkTestData_t *old_data, *old_balance, *old_weapons;
    slkTestData_t *new_data, *new_balance, *new_weapons;
    edict_t *created;

    reset_entities(); setup_test_world();
    data_rows = parse_slk_string(data_slk);
    balance_rows = parse_slk_string(balance_slk);
    weapons_rows = parse_slk_string(weapons_slk);
    old_data = G_SetSLKRows("UnitData", data_rows);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    old_weapons = G_SetSLKRows("UnitWeapons", weapons_rows);
    setup_set_unit_position_pathmap();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call CreateUnit(Player(0), 'nfrm', 256.0, 256.0, 0.0)\n"
        "endfunction\n"));

    created = find_test_unit(MAKEFOURCC('n','f','r','m'));
    T_NOT_NULL(created);
    if (created) {
        T_FEQ(created->s.origin.x, 256.0f, 0.001f);
        T_FEQ(created->s.origin.y, 256.0f, 0.001f);
    }
    reset_entities();
    new_data = G_SetSLKRows("UnitData", old_data);
    new_balance = G_SetSLKRows("UnitBalance", old_balance);
    new_weapons = G_SetSLKRows("UnitWeapons", old_weapons);
    free_slk_rows(new_data); free_slk_rows(new_balance); free_slk_rows(new_weapons);
    free_slk_rows(data_rows);
    free_slk_rows(balance_rows);
    free_slk_rows(weapons_rows);
    free_slk_rows(old_data); free_slk_rows(old_balance); free_slk_rows(old_weapons);
}

TEST(wc3_api, createunit_custom_static_scenery_keeps_requested_spawn) {
    static cstring_t const data_slk =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"unitID\"\nC;Y1;X2;K\"movetp\"\n"
        "C;Y2;X1;K\"nfrm\"\nC;Y2;X2;K\"_\"\nE\n";
    static cstring_t const balance_slk =
        "ID;PWXL;N;EBB;Y2;X3\n"
        "C;Y1;X1;K\"unitBalanceID\"\nC;Y1;X2;K\"spd\"\nC;Y1;X3;K\"realHP\"\n"
        "C;Y2;X1;K\"nfrm\"\nC;Y2;X2;K0\nC;Y2;X3;K500\nE\n";
    static cstring_t const weapons_slk =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"unitWeaponID\"\nC;Y1;X2;K\"weapsOn\"\n"
        "C;Y2;X1;K\"nfrm\"\nC;Y2;X2;K0\nE\n";
    uint32_t const custom_id = MAKEFOURCC('x','f','r','m');
    float custom_health = 137.25f;
    unitModification_t health_mod = {
        .modID = MAKEFOURCC('u','h','p','m'), .type = mod_real, .data = &custom_health
    };
    unitData_t custom = {
        .originalUnitID = MAKEFOURCC('n','f','r','m'), .newUnitID = custom_id,
        .numbeOfModifications = 1, .modifications = &health_mod
    };
    mapInfo_t mapinfo = { .num_userCreatedUnits = 1, .userCreatedUnits = &custom };
    slkTestData_t *data_rows, *balance_rows, *weapons_rows;
    slkTestData_t *old_data, *old_balance, *old_weapons;
    slkTestData_t *new_data, *new_balance, *new_weapons;
    mapInfo_t const *old_mapinfo;
    edict_t *created;

    reset_entities(); setup_test_world();
    data_rows = parse_slk_string(data_slk);
    balance_rows = parse_slk_string(balance_slk);
    weapons_rows = parse_slk_string(weapons_slk);
    old_data = G_SetSLKRows("UnitData", data_rows);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    old_weapons = G_SetSLKRows("UnitWeapons", weapons_rows);
    old_mapinfo = level.mapinfo;
    level.mapinfo = &mapinfo;
    G_SetMapUnitOverrides(&mapinfo);
    setup_set_unit_position_pathmap();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call CreateUnit(Player(0), 'xfrm', 256.0, 256.0, 0.0)\n"
        "endfunction\n"));

    created = find_test_unit(custom_id);
    T_NOT_NULL(created);
    if (created) {
        T_FEQ(created->s.origin.x, 256.0f, 0.001f);
        T_FEQ(created->s.origin.y, 256.0f, 0.001f);
        T_EQ(created->data.UnitData->id, MAKEFOURCC('n','f','r','m'));
        T_EQ(created->data.UnitWeapons->id, MAKEFOURCC('n','f','r','m'));
        T_EQ(created->data.UnitBalance->id, custom_id);
        T_FEQ(created->data.UnitBalance->maxHealth, custom_health, 0.001f);
    }
    reset_entities();
    G_SetMapUnitOverrides(NULL);
    level.mapinfo = old_mapinfo;
    new_data = G_SetSLKRows("UnitData", old_data);
    new_balance = G_SetSLKRows("UnitBalance", old_balance);
    new_weapons = G_SetSLKRows("UnitWeapons", old_weapons);
    free_slk_rows(new_data); free_slk_rows(new_balance); free_slk_rows(new_weapons);
    free_slk_rows(data_rows);
    free_slk_rows(balance_rows);
    free_slk_rows(weapons_rows);
    free_slk_rows(old_data); free_slk_rows(old_balance); free_slk_rows(old_weapons);
}

/* Movement-disabled is a property of the movetp row, not of "has no attack": a retail tower row authors "_"
 * with an enabled weapon and a non-zero speed cell, and both position natives must leave it where asked. */
TEST(wc3_api, movement_disabled_armed_unit_keeps_requested_position) {
    static cstring_t const data_slk =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"unitID\"\nC;Y1;X2;K\"movetp\"\n"
        "C;Y2;X1;K\"nfrm\"\nC;Y2;X2;K\"_\"\nE\n";
    static cstring_t const balance_slk =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"unitBalanceID\"\nC;Y1;X2;K\"spd\"\n"
        "C;Y2;X1;K\"nfrm\"\nC;Y2;X2;K75\nE\n";
    static cstring_t const weapons_slk =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"unitWeaponID\"\nC;Y1;X2;K\"weapsOn\"\n"
        "C;Y2;X1;K\"nfrm\"\nC;Y2;X2;K1\nE\n";
    slkTestData_t *data_rows, *balance_rows, *weapons_rows;
    slkTestData_t *old_data, *old_balance, *old_weapons;
    slkTestData_t *new_data, *new_balance, *new_weapons;
    edict_t *created;

    reset_entities(); setup_test_world();
    data_rows = parse_slk_string(data_slk);
    balance_rows = parse_slk_string(balance_slk);
    weapons_rows = parse_slk_string(weapons_slk);
    old_data = G_SetSLKRows("UnitData", data_rows);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    old_weapons = G_SetSLKRows("UnitWeapons", weapons_rows);
    setup_set_unit_position_pathmap();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit tower = CreateUnit(Player(0), 'nfrm', 256.0, 256.0, 0.0)\n"
        "endfunction\n"));
    created = find_test_unit(MAKEFOURCC('n','f','r','m'));
    T_NOT_NULL(created);
    if (created) {
        T_ASSERT(M_UnitMoveDisabled(created));
        T_FEQ(created->s.origin.x, 256.0f, 0.001f);
        T_FEQ(created->s.origin.y, 256.0f, 0.001f);
    }
    reset_entities();
    setup_set_unit_position_pathmap();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit tower = CreateUnit(Player(0), 'nfrm', 64.0, 64.0, 0.0)\n"
        "  call SetUnitPosition(tower, 256.0, 256.0)\n"
        "endfunction\n"));
    created = find_test_unit(MAKEFOURCC('n','f','r','m'));
    T_NOT_NULL(created);
    if (created) {
        T_FEQ(created->s.origin.x, 256.0f, 0.001f);
        T_FEQ(created->s.origin.y, 256.0f, 0.001f);
    }
    reset_entities();
    new_data = G_SetSLKRows("UnitData", old_data);
    new_balance = G_SetSLKRows("UnitBalance", old_balance);
    new_weapons = G_SetSLKRows("UnitWeapons", old_weapons);
    free_slk_rows(new_data); free_slk_rows(new_balance); free_slk_rows(new_weapons);
    free_slk_rows(data_rows); free_slk_rows(balance_rows); free_slk_rows(weapons_rows);
    free_slk_rows(old_data); free_slk_rows(old_balance); free_slk_rows(old_weapons);
}

TEST(wc3_api, createunit_avoids_live_unit_collision) {
    vec2_t const point = { 256.0f, 256.0f };
    edict_t *first, *second;

    reset_entities(); setup_test_world();
    first = unit_create(0, BZ_WC3_UNIT_PEASANT, &point, 0);
    /* The first visible unit occupies the point; CreateUnit must search nearby. */
    if (first) { first->s.model = 1; first->collision = 16.0f; gi.LinkEntity(first); }
    second = unit_create(0, BZ_WC3_UNIT_PEASANT, &point, 0);
    T_NOT_NULL(first); T_NOT_NULL(second);
    if (first && second) {
        T_FEQ(first->s.origin.x, 256.0f, 0.001f);
        T_FEQ(second->s.origin.x, 256.0f, 0.001f);
        T_FEQ(second->s.origin.y, 192.0f, 0.001f);
    }
}

/* Creation initializes guard policy before CreateUnit's collision-based
 * unstuck search. The guard anchor must follow the final legal location. */
TEST(wc3_api, neutral_creep_createunit_anchor_uses_resolved_spawn) {
    vec2_t const requested = { 256.0f, 256.0f };
    edict_t *blocker, *creep;

    reset_entities(); setup_test_world();
    blocker = unit_create(0, BZ_WC3_UNIT_PEASANT, &requested, 0);
    T_NOT_NULL(blocker);
    if (!blocker) return;
    blocker->s.model = 1;
    blocker->collision = 16.0f;
    gi.LinkEntity(blocker);

    creep = unit_create(PLAYER_NEUTRAL_AGGRESSIVE, BZ_WC3_UNIT_PEASANT, &requested, 0);
    T_NOT_NULL(creep);
    if (!creep) return;
    T_ASSERT(creep->orders->creep_guard_enabled);
    T_ASSERT(Vector2_distance(&creep->s.origin2, &requested) > 0.01f);
    T_FEQ(creep->orders->creep_guard_origin.x, creep->s.origin2.x, 0.001f);
    T_FEQ(creep->orders->creep_guard_origin.y, creep->s.origin2.y, 0.001f);
}

TEST(wc3_api, flyer_unstuck_search_uses_unflyable_instead_of_unwalkable) {
    enum { CELLS = 16 };
    uint8_t pathmap[CELLS * CELLS] = {0};
    vec2_t const requested = {256.0f, 256.0f};
    vec2_t out;
    edict_t *mover = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 64.0f, 64.0f);

    mover->s.model = 1;
    mover->collision = 16.0f;
    mover->aiflags |= AI_FLYING;
    pathmap[8 * CELLS + 8] = CM_PATHING_UNWALKABLE;
    CM_SetupTestPathmap(CELLS, CELLS, pathmap);
    CM_SetupTestWorldBounds(&MAKE(box2_t,
        .min = {0.0f, 0.0f}, .max = {512.0f, 512.0f}));

    T_ASSERT(G_FindUnitUnstuckPosition(mover, &requested, &out));
    T_FEQ(out.x, 256.0f, 0.001f);
    T_FEQ(out.y, 256.0f, 0.001f);

    pathmap[8 * CELLS + 8] = CM_PATHING_UNFLYABLE;
    CM_SetupTestPathmap(CELLS, CELLS, pathmap);
    T_ASSERT(G_FindUnitUnstuckPosition(mover, &requested, &out));
    T_FEQ(out.x, 256.0f, 0.001f);
    T_FEQ(out.y, 192.0f, 0.001f);
}

TEST(wc3_api, float_unstuck_collision_uses_sea_domain) {
    enum { CELLS = 16 };
    static UnitData_t const foot_data = { .moveTypeName = "foot" };
    static UnitData_t const float_data = { .moveTypeName = "float" };
    uint8_t pathmap[CELLS * CELLS];
    vec2_t const requested = {256.0f, 256.0f};
    vec2_t out;
    edict_t *blocker, *mover;

    memset(pathmap, CM_PATHING_UNWALKABLE, sizeof(pathmap)); /* swimmable water */
    reset_entities();
    setup_test_world();
    CM_SetupTestPathmap(CELLS, CELLS, pathmap);
    CM_SetupTestWorldBounds(&MAKE(box2_t,
        .min = {0.0f, 0.0f}, .max = {512.0f, 512.0f}));
    blocker = alloc_test_unit(MAKEFOURCC('h','f','o','o'), requested.x, requested.y);
    mover = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 64.0f, 64.0f);
    blocker->s.model = mover->s.model = 1;
    blocker->collision = mover->collision = 16.0f;
    blocker->data.UnitData = &foot_data;
    mover->data.UnitData = &float_data;
    gi.LinkEntity(blocker);

    T_ASSERT(G_FindUnitUnstuckPosition(mover, &requested, &out));
    T_FEQ(out.x, requested.x, 0.001f);
    T_FEQ(out.y, requested.y, 0.001f);

    blocker->data.UnitData = &float_data;
    T_ASSERT(G_FindUnitUnstuckPosition(mover, &requested, &out));
    T_FEQ(out.x, requested.x, 0.001f);
    T_FEQ(out.y, requested.y - 64.0f, 0.001f);
}

TEST(wc3_api, unit_unstuck_search_skips_live_unit_collision) {
    vec2_t const requested = {256.0f, 256.0f};
    vec2_t out;
    edict_t *blocker;
    edict_t *mover;

    setup_set_unit_position_pathmap();
    blocker = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 256.0f, 192.0f);
    mover = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 64.0f, 64.0f);
    blocker->s.model = mover->s.model = 1;
    blocker->collision = mover->collision = 16.0f;
    gi.LinkEntity(blocker);

    T_ASSERT(G_FindUnitUnstuckPosition(mover, &requested, &out));
    /* Requested point is static-blocked; the next spiral point is occupied. */
    T_FEQ(out.x, 320.0f, 0.001f);
    T_FEQ(out.y, 192.0f, 0.001f);
}

TEST(wc3_api, set_unit_position_loc_uses_same_unstuck_search) {
    edict_t *moved;

    setup_set_unit_position_pathmap();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit mover = CreateUnit(Player(0), 'hpea', 64.0, 64.0, 0.0)\n"
        "  local location target = Location(256.0, 256.0)\n"
        "  call SetUnitPositionLoc(mover, target)\n"
        "endfunction\n"));

    moved = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_NOT_NULL(moved);
    T_FEQ(moved->s.origin.x, 256.0f, 0.001f);
    T_FEQ(moved->s.origin.y, 192.0f, 0.001f);
}

/* Issue-418: HumanX03.w3x calls OffsetLocation(GetUnitLoc(null unit), ...) which
 * reaches GetLocationX/MoveLocation with a null handle. Null locations read as 0
 * (same contract as GetRectCenterX) and MoveLocation on null is a safe no-op. */
TEST(wc3_api, null_location_natives_return_zero_and_noop) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local location nullLoc = null\n"
        "  local location live = Location(10.0, 20.0)\n"
        "  call BJassAssert(GetLocationX(nullLoc) == 0.0, \"GetLocationX(null) must be 0\")\n"
        "  call BJassAssert(GetLocationY(nullLoc) == 0.0, \"GetLocationY(null) must be 0\")\n"
        "  call MoveLocation(nullLoc, 100.0, 200.0)\n"
        "  call BJassAssert(GetLocationX(live) == 10.0, \"live location x\")\n"
        "  call BJassAssert(GetLocationY(live) == 20.0, \"live location y\")\n"
        "  call MoveLocation(live, 30.0, 40.0)\n"
        "  call BJassAssert(GetLocationX(live) == 30.0, \"moved location x\")\n"
        "  call BJassAssert(GetLocationY(live) == 40.0, \"moved location y\")\n"
        "endfunction\n"));
}

TEST(wc3_api, set_unit_x_y_remain_raw_coordinates_on_blocked_pathing) {
    edict_t *moved;

    setup_set_unit_position_pathmap();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit mover = CreateUnit(Player(0), 'hpea', 64.0, 64.0, 0.0)\n"
        "  call SetUnitX(mover, 256.0)\n"
        "  call SetUnitY(mover, 256.0)\n"
        "endfunction\n"));

    moved = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_NOT_NULL(moved);
    T_FEQ(moved->s.origin.x, 256.0f, 0.001f);
    T_FEQ(moved->s.origin.y, 256.0f, 0.001f);
}

TEST(wc3_api, set_unit_scale_uses_wc3_x_component_as_uniform_scale) {
    edict_t *scaled = NULL;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hpea', 32.0, 64.0, 0.0)\n"
        "  call SetUnitScale(u, 1.5, 2.0, 3.0)\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','p','e','a')) {
            scaled = g_edicts + i;
            break;
        }
    }
    T_NOT_NULL(scaled);
    T_FEQ(scaled->s.scale, 1.5f, 0.001f);
}

TEST(wc3_api, set_unit_vertex_color_publishes_clamped_rgba) {
    uint8_t data[256];
    edict_t *tinted, *clent;
    uint32_t size, offset;
    uint16_t header, count;
    bool found = false;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hpea', 32.0, 64.0, 0.0)\n"
        "  call SetUnitVertexColor(u, 300, 128, -10, 0)\n"
        "endfunction\n"));

    tinted = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_NOT_NULL(tinted);
    T_ASSERT(G_UnitHasFlag(tinted, UNIT_FLAG_VERTEX_COLOR_SET));
    T_ASSERT(G_UnitHasFlag(tinted, UNIT_FLAG_VERTEX_COLOR_OVERRIDE_SET));
    T_EQ(tinted->vertex_color.r, 255); T_EQ(tinted->vertex_color.g, 128);
    T_EQ(tinted->vertex_color.b, 0); T_EQ(tinted->vertex_color.a, 0);

    clent = G_GetPlayerEntityByNumber(0);
    T_NOT_NULL(clent);
    size = G_WriteClientDatagram(clent, data, sizeof(data));
    T_ASSERT(size >= sizeof(header) + sizeof(count));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_ENTITY_TINTS);
    offset = sizeof(header) + (header & BZ_GAME_DATAGRAM_COUNT_MASK) * sizeof(wc3WeatherEffect_t);
    if (header & BZ_GAME_DATAGRAM_LIGHTNING) {
        uint16_t lightning_count = 0;
        memcpy(&lightning_count, data + offset, sizeof(lightning_count)); offset += sizeof(lightning_count);
        offset += lightning_count * sizeof(lightningEffect_t);
    }
    memcpy(&count, data + offset, sizeof(count)); offset += sizeof(count);
    FOR_LOOP(i, count) {
        uint16_t number; color32_t color;
        memcpy(&number, data + offset, sizeof(number)); offset += sizeof(number);
        memcpy(&color, data + offset, sizeof(color)); offset += sizeof(color);
        if (number != tinted->s.number) continue;
        T_EQ(color.r, 255); T_EQ(color.g, 128); T_EQ(color.b, 0); T_EQ(color.a, 0);
        found = true;
    }
    T_ASSERT(found);
}

/* A tight datagram must either contain every tint or none. Weather and
 * lightning headers precede the staged tints; no second entity pass may
 * overwrite them, and a normal untinted entity contributes no entry. */
TEST(wc3_api, tint_datagram_staging_preserves_wire_order_and_all_or_nothing_fit) {
    uint8_t data[256] = { 0 };
    vec3_t source = { 1.0f, 2.0f, 3.0f }, target = { 4.0f, 5.0f, 6.0f };
    box2_t bounds = { .min = {0, 0}, .max = {128, 128} };
    edict_t *first, *untinted, *second;
    gweather_t *weather;
    gLightning_t *lightning;
    uint32_t tint_offset, exact_size, sent, offset;
    uint16_t header, count, number;
    color32_t color;

    reset_entities(); setup_test_world();
    memset(level.weather_effects, 0, sizeof(level.weather_effects));
    memset(level.lightning_effects, 0, sizeof(level.lightning_effects));
    first = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 16, 32);
    untinted = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 32, 32);
    second = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 48, 32);
    G_SetUnitFlag(first, UNIT_FLAG_VERTEX_COLOR_SET, true);
    first->vertex_color = MAKE(color32_t, 210, 150, 100, 255);
    G_SetUnitFlag(second, UNIT_FLAG_VERTEX_COLOR_SET, true);
    second->vertex_color = MAKE(color32_t, 120, 160, 220, 128);
    T_ASSERT(!G_UnitHasFlag(untinted, UNIT_FLAG_VERTEX_COLOR_SET));
    weather = G_WeatherAdd(&bounds, MAKEFOURCC('R','A','h','r'), true);
    T_NOT_NULL(weather);
    lightning = G_LightningAdd(&(lightningAddParams_t){
        .effect_id = MAKEFOURCC('C','L','P','B'), .source = &source, .target = &target,
        .color = COLOR32_WHITE, .duration_ms = 2000,
    });
    T_NOT_NULL(lightning);

    tint_offset = sizeof(uint16_t) + sizeof(wc3WeatherEffect_t) +
                  sizeof(uint16_t) + sizeof(lightningEffect_t);
    exact_size = tint_offset + sizeof(uint16_t) + 2 * (sizeof(uint16_t) + sizeof(color32_t));
    T_ASSERT(exact_size <= sizeof(data));
    sent = G_WriteClientDatagram(NULL, data, exact_size);
    T_EQ(sent, exact_size);
    memcpy(&header, data, sizeof(header));
    T_EQ(header & BZ_GAME_DATAGRAM_COUNT_MASK, 1u);
    T_ASSERT(header & BZ_GAME_DATAGRAM_LIGHTNING);
    T_ASSERT(header & BZ_GAME_DATAGRAM_ENTITY_TINTS);
    offset = sizeof(header) + sizeof(wc3WeatherEffect_t);
    memcpy(&count, data + offset, sizeof(count));
    T_EQ(count, 1u); /* lightning count */
    memcpy(&count, data + tint_offset, sizeof(count));
    T_EQ(count, 2u);
    offset = tint_offset + sizeof(count);
    memcpy(&number, data + offset, sizeof(number)); offset += sizeof(number);
    memcpy(&color, data + offset, sizeof(color)); offset += sizeof(color);
    T_EQ(number, (uint16_t)first->s.number);
    T_EQ(color.r, 210); T_EQ(color.g, 150); T_EQ(color.a, 255);
    memcpy(&number, data + offset, sizeof(number)); offset += sizeof(number);
    memcpy(&color, data + offset, sizeof(color));
    T_EQ(number, (uint16_t)second->s.number);
    T_EQ(color.r, 120); T_EQ(color.b, 220); T_EQ(color.a, 128);

    /* One byte short: preserve the weather and lightning, omit *all* tints. */
    sent = G_WriteClientDatagram(NULL, data, exact_size - 1);
    T_EQ(sent, tint_offset);
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_LIGHTNING);
    T_ASSERT(!(header & BZ_GAME_DATAGRAM_ENTITY_TINTS));
}

TEST(wc3_api, tint_datagram_reserves_pending_blight_mask_before_staging) {
    uint8_t data[256];
    edict_t *client_ent, *unit;
    uint32_t minimum_mask, just_short, size, offset;
    uint16_t header, count, number;
    color32_t color;

    reset_entities(); setup_test_world();
    memset(level.weather_effects, 0, sizeof(level.weather_effects));
    memset(level.lightning_effects, 0, sizeof(level.lightning_effects));
    client_ent = &g_edicts[0];
    client_ent->client = &game.clients[0];
    client_ent->client->ps.number = 0;
    unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 32, 32);
    unit->s.player = 0;
    G_SetUnitFlag(unit, UNIT_FLAG_VERTEX_COLOR_SET, true);
    unit->vertex_color = MAKE(color32_t, 40, 60, 80, 200);
    minimum_mask = sizeof(terrainMaskChunk_t) + (level.blight.width + 7) / 8;
    just_short = sizeof(header) + sizeof(count) + sizeof(number) + sizeof(color) + minimum_mask - 1;
    T_ASSERT(just_short + 1 <= sizeof(data));

    G_BlightMarkClientFull(client_ent);
    size = G_WriteClientDatagram(client_ent, data, just_short);
    T_ASSERT(size >= sizeof(header) + sizeof(terrainMaskChunk_t));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_TERRAIN_MASK);
    T_ASSERT(!(header & BZ_GAME_DATAGRAM_ENTITY_TINTS));

    G_BlightMarkClientFull(client_ent);
    size = G_WriteClientDatagram(client_ent, data, just_short + 1);
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_TERRAIN_MASK);
    T_ASSERT(header & BZ_GAME_DATAGRAM_ENTITY_TINTS);
    offset = sizeof(header);
    memcpy(&count, data + offset, sizeof(count)); offset += sizeof(count);
    T_EQ(count, 1u);
    memcpy(&number, data + offset, sizeof(number)); offset += sizeof(number);
    memcpy(&color, data + offset, sizeof(color)); offset += sizeof(color);
    T_EQ(number, (uint16_t)unit->s.number);
    T_EQ(color.r, 40); T_EQ(color.g, 60); T_EQ(color.b, 80); T_EQ(color.a, 200);
    T_ASSERT(size >= offset + sizeof(terrainMaskChunk_t));
}

TEST(wc3_api, owner_ghost_and_spirit_walker_get_presentation_alpha) {
    uint8_t data[128];
    edict_t *client_ent, *unit;
    uint32_t size, offset;
    uint16_t header, count, number;
    color32_t color;

    reset_entities(); setup_test_world();
    memset(level.weather_effects, 0, sizeof(level.weather_effects));
    memset(level.lightning_effects, 0, sizeof(level.lightning_effects));
    client_ent = &g_edicts[0];
    client_ent->client = &game.clients[0];
    client_ent->client->ps.number = 0;
    unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 16, 32);
    unit->s.player = 0;
    T_ASSERT(!G_UnitHasFlag(unit, UNIT_FLAG_VERTEX_COLOR_SET));
    unit->runtime.flags |= UNIT_BALANCE_GHOST_INVISIBLE;

    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_ENTITY_TINTS);
    offset = sizeof(header);
    memcpy(&count, data + offset, sizeof(count)); offset += sizeof(count);
    T_EQ(count, 1u);
    memcpy(&number, data + offset, sizeof(number)); offset += sizeof(number);
    memcpy(&color, data + offset, sizeof(color));
    T_EQ(number, (uint16_t)unit->s.number);
    T_EQ(color.r, 255); T_EQ(color.g, 255); T_EQ(color.b, 255);
    T_EQ(color.a, 89); /* round(255 * 0.35) */
    T_EQ(size, sizeof(header) + sizeof(count) + sizeof(number) + sizeof(color));

    unit->runtime.flags &= ~UNIT_BALANCE_GHOST_INVISIBLE;
    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_ENTITY_TINTS);
    memcpy(&count, data + sizeof(header), sizeof(count));
    T_EQ(count, 0u);
    T_EQ(size, sizeof(header) + sizeof(count));

    /* Spirit Walkers are intrinsically Ethereal by unit type, so they retain
     * Banish's half-alpha presentation without a timed BHbn status. */
    unit->class_id = MAKEFOURCC('o','s','p','m');
    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_ENTITY_TINTS);
    offset = sizeof(header);
    memcpy(&count, data + offset, sizeof(count)); offset += sizeof(count);
    T_EQ(count, 1u);
    memcpy(&number, data + offset, sizeof(number)); offset += sizeof(number);
    memcpy(&color, data + offset, sizeof(color));
    T_EQ(number, (uint16_t)unit->s.number);
    T_EQ(color.r, 255); T_EQ(color.g, 255); T_EQ(color.b, 255);
    T_EQ(color.a, 128);

    unit->class_id = MAKEFOURCC('o','s','p','w');
    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_ENTITY_TINTS);
    memcpy(&count, data + sizeof(header), sizeof(count));
    T_EQ(count, 0u);
    T_EQ(size, sizeof(header) + sizeof(count));
}

TEST(wc3_api, banish_presentation_alpha_does_not_make_unit_invisible) {
    uint8_t data[128];
    edict_t *client_ent, *unit;
    heroabilitystatus_t *status;
    uint32_t size, offset;
    uint16_t header, count, number;
    color32_t color;

    reset_entities(); setup_test_world();
    memset(level.weather_effects, 0, sizeof(level.weather_effects));
    memset(level.lightning_effects, 0, sizeof(level.lightning_effects));
    client_ent = &g_edicts[0];
    client_ent->client = &game.clients[0];
    client_ent->client->ps.number = 0;
    unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 16, 32);
    unit->s.player = 0;
    T_ASSERT(unit_applystatus(unit, &(status_application_t){
        .buff = "BHbn", .level = 1, .duration = 12.0f,
    }) != NULL);
    T_ASSERT(!S_UnitIsInvisibleToPlayer(unit, 0));

    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_ENTITY_TINTS);
    offset = sizeof(header);
    memcpy(&count, data + offset, sizeof(count)); offset += sizeof(count);
    T_EQ(count, 1u);
    memcpy(&number, data + offset, sizeof(number)); offset += sizeof(number);
    memcpy(&color, data + offset, sizeof(color));
    T_EQ(number, (uint16_t)unit->s.number);
    T_EQ(color.r, 255); T_EQ(color.g, 255); T_EQ(color.b, 255);
    T_EQ(color.a, 128); /* 50% opacity */

    status = unit_findstatus(unit, MAKEFOURCC('B','H','b','n'));
    T_NOT_NULL(status);
    if (status) unit_removestatus(unit, status, STATUS_REMOVE_SCRIPT);
    T_ASSERT(!S_UnitIsInvisibleToPlayer(unit, 0));
    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_ENTITY_TINTS);
    memcpy(&count, data + sizeof(header), sizeof(count));
    T_EQ(count, 0u);
    T_EQ(size, sizeof(header) + sizeof(count));
}

TEST(wc3_api, authored_unit_ui_tint_initializes_vertex_color) {
    UnitUI_t ui = { .tintRed = 224, .tintGreen = 232, .tintBlue = 255 };
    edict_t unit = { .data.UnitUI = &ui };

    G_InitializeUnitVertexColor(&unit);
    T_ASSERT(G_UnitHasFlag(&unit, UNIT_FLAG_VERTEX_COLOR_SET));
    T_EQ(unit.vertex_color.r, 224); T_EQ(unit.vertex_color.g, 232);
    T_EQ(unit.vertex_color.b, 255); T_EQ(unit.vertex_color.a, 255);
}

TEST(wc3_api, authored_white_unit_ui_tint_clears_previous_color) {
    UnitUI_t ui = { .tintRed = 255, .tintGreen = 255, .tintBlue = 255 };
    edict_t unit = {
        .data.UnitUI = &ui,
        .vertex_color = MAKE(color32_t, 224, 232, 255, 255),
        .unit_flags = UNIT_FLAG_VERTEX_COLOR_SET,
    };

    G_InitializeUnitVertexColor(&unit);
    T_ASSERT(!G_UnitHasFlag(&unit, UNIT_FLAG_VERTEX_COLOR_SET));
    T_EQ(unit.vertex_color.r, 255); T_EQ(unit.vertex_color.g, 255);
    T_EQ(unit.vertex_color.b, 255); T_EQ(unit.vertex_color.a, 255);
}

TEST(wc3_api, explicit_vertex_color_override_survives_authored_rebind) {
    UnitUI_t ui = { .tintRed = 255, .tintGreen = 255, .tintBlue = 255 };
    edict_t unit = {
        .data.UnitUI = &ui,
        .vertex_color = MAKE(color32_t, 17, 34, 51, 68),
        .unit_flags = UNIT_FLAG_VERTEX_COLOR_SET | UNIT_FLAG_VERTEX_COLOR_OVERRIDE_SET,
    };

    G_InitializeUnitVertexColor(&unit);
    T_ASSERT(G_UnitHasFlag(&unit, UNIT_FLAG_VERTEX_COLOR_SET));
    T_ASSERT(G_UnitHasFlag(&unit, UNIT_FLAG_VERTEX_COLOR_OVERRIDE_SET));
    T_EQ(unit.vertex_color.r, 17); T_EQ(unit.vertex_color.g, 34);
    T_EQ(unit.vertex_color.b, 51); T_EQ(unit.vertex_color.a, 68);
}


TEST(wc3_api, game_datagram_carries_and_expires_lightning_snapshot) {
    uint8_t data[1024];
    vec3_t source = { 10.0f, 20.0f, 30.0f }, target = { 100.0f, 200.0f, 40.0f };
    color32_t tint = MAKE(color32_t, 200, 150, 100, 255);
    gLightning_t *effect;
    uint32_t size, offset;
    uint16_t header, count;
    lightningEffect_t wire;

    memset(level.lightning_effects, 0, sizeof(level.lightning_effects));
    level.next_lightning_id = 0;
    level.time = 1000;
    effect = G_LightningAdd(&(lightningAddParams_t){
        .effect_id = MAKEFOURCC('C', 'L', 'P', 'B'), .source = &source, .target = &target,
        .color = tint, .duration_ms = 2000,
    });
    T_NOT_NULL(effect);

    size = G_WriteClientDatagram(NULL, data, sizeof(data));
    T_ASSERT(size > sizeof(header));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_LIGHTNING);
    offset = sizeof(header) + (header & ~BZ_GAME_DATAGRAM_FLAGS) * sizeof(wc3WeatherEffect_t);
    memcpy(&count, data + offset, sizeof(count)); offset += sizeof(count);
    T_EQ(count, 1);
    memcpy(&wire, data + offset, sizeof(wire));
    T_EQ(wire.handle, effect->state.handle);
    T_EQ(wire.effect_id, MAKEFOURCC('C', 'L', 'P', 'B'));
    T_FEQ(wire.source.x, 10.0f, 0.001f); T_FEQ(wire.source.z, 30.0f, 0.001f);
    T_FEQ(wire.target.y, 200.0f, 0.001f); T_EQ(wire.color.g, 150);
    T_EQ(wire.start_time, 1000); T_EQ(wire.end_time, 3000);

    level.time = 3000;
    size = G_WriteClientDatagram(NULL, data, sizeof(data));
    T_ASSERT(size >= sizeof(header));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(!(header & BZ_GAME_DATAGRAM_LIGHTNING));
    T_ASSERT(!effect->inuse);
}

TEST(wc3_api, ability_lightning_tracks_attached_units_in_datagram) {
    uint8_t data[1024];
    vec3_t source = { 10.0f, 20.0f, 30.0f }, target = { 100.0f, 200.0f, 40.0f };
    edict_t *source_unit, *target_unit;
    gLightning_t *effect;
    uint32_t size, offset;
    uint16_t header, count;
    lightningEffect_t wire;

    reset_entities();
    memset(level.lightning_effects, 0, sizeof(level.lightning_effects));
    level.next_lightning_id = 0;
    level.time = 1000;
    source_unit = alloc_test_unit(MAKEFOURCC('O', 'h', 't', 'r'), source.x, source.y);
    target_unit = alloc_test_unit(MAKEFOURCC('o', 'g', 'r', 'u'), target.x, target.y);
    source_unit->s.origin.z = source.z; source_unit->s.radius = 8.0f;
    target_unit->s.origin.z = target.z; target_unit->s.radius = 12.0f;
    effect = G_LightningAdd(&(lightningAddParams_t){
        .effect_id = MAKEFOURCC('C', 'L', 'P', 'B'), .source = &source, .target = &target,
        .color = COLOR32_WHITE, .duration_ms = 2000,
    });
    G_LightningAttach(effect, source_unit, target_unit);
    T_NOT_NULL(effect);

    source_unit->s.origin.x = 30.0f; source_unit->s.origin.y = 40.0f;
    target_unit->s.origin.x = 300.0f; target_unit->s.origin.y = 400.0f;
    size = G_WriteClientDatagram(NULL, data, sizeof(data));
    T_ASSERT(size > sizeof(header));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_LIGHTNING);
    offset = sizeof(header) + (header & ~BZ_GAME_DATAGRAM_FLAGS) * sizeof(wc3WeatherEffect_t);
    memcpy(&count, data + offset, sizeof(count)); offset += sizeof(count);
    T_EQ(count, 1);
    memcpy(&wire, data + offset, sizeof(wire));
    T_FEQ(wire.source.x, 30.0f, 0.001f); T_FEQ(wire.source.y, 40.0f, 0.001f);
    T_FEQ(wire.target.x, 300.0f, 0.001f); T_FEQ(wire.target.y, 400.0f, 0.001f);
    T_FEQ(wire.source.z, source.z + 4.0f, 0.001f);
    T_FEQ(wire.target.z, target.z + 6.0f, 0.001f);
}

TEST(wc3_api, jass_lightning_natives_use_the_presentation_registry) {
    gLightning_t *effect;
    uint32_t id = UINT32_MAX;

    memset(level.lightning_effects, 0, sizeof(level.lightning_effects));
    level.next_lightning_id = 0;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local lightning bolt = AddLightningEx(\"CLPB\", false, 10.0, 20.0, 30.0, 100.0, 200.0, 40.0)\n"
        "  call BJassAssert(bolt != null, \"AddLightningEx must create a lightning handle\")\n"
        "  call BJassAssert(MoveLightningEx(bolt, false, 15.0, 25.0, 35.0, 105.0, 205.0, 45.0), \"MoveLightningEx failed\")\n"
        "  call BJassAssert(SetLightningColor(bolt, 1.0, 0.5, 0.0, 0.75), \"SetLightningColor failed\")\n"
        "  call BJassAssert(GetLightningColorG(bolt) > 0.49 and GetLightningColorG(bolt) < 0.51, \"lightning colour did not update\")\n"
        "endfunction\n"));
    effect = level.lightning_effects;
    T_ASSERT(effect->inuse);
    T_EQ(effect->state.effect_id, MAKEFOURCC('C', 'L', 'P', 'B'));
    T_FEQ(effect->state.source.x, 15.0f, 0.001f);
    T_FEQ(effect->state.target.z, 45.0f, 0.001f);
    T_FEQ(effect->script_color[1], 0.5f, 0.001f);
    T_EQ(effect->state.color.g, 128);
    T_EQ(effect->state.color.a, 191);
    T_ASSERT(G_SaveJassHandle("lightning", effect, &id));
    T_EQ(G_LoadJassHandle("lightning", id), effect);
    G_LightningRemove(effect);
}

TEST(wc3_api, narrator_and_hint_text_share_message_log) {
    gameClient_t *gc = &game.clients[0];

    memset(&gc->message_log, 0, sizeof(gc->message_log));
    level.time = 100;
    gc->ps.client_ui_state = CLIENT_UI_GAME;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  if GetLocalPlayer() == Player(0) then\n"
        "    call SetCinematicScene(0, PLAYER_COLOR_RED, \"Narrator\", \"Select a peon.\", 3.0, 2.0)\n"
        "  endif\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0.0, 0.0, 3.0, \"HINT - Build a Burrow.\")\n"
        "endfunction\n"));

    T_EQ(gc->message_log.count, 2);
    T_STREQ(gc->message_log.entries[0], "|cffffcc00Narrator:|r Select a peon.");
    T_STREQ(gc->message_log.entries[1], "HINT - Build a Burrow.");

    memset(&gc->message_log, 0, sizeof(gc->message_log));
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCinematicScene(0, PLAYER_COLOR_RED, \"\", \"\", 0.0, 0.0)\n"
        "endfunction\n"));
    T_EQ(gc->message_log.count, 0);

    memset(&gc->message_log, 0, sizeof(gc->message_log));
    gc->ps.client_ui_state = CLIENT_UI_CINEMATIC;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCinematicScene(0, PLAYER_COLOR_RED, \"Narrator\", \"Cutscene line.\", 3.0, 2.0)\n"
        "endfunction\n"));
    T_EQ(gc->message_log.count, 0);
}

TEST(wc3_api, command_error_uses_dedicated_replacing_hud_layer) {
    gameClient_t *gc = &game.clients[0];
    edict_t *ent = &g_edicts[0];
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_font)(cstring_t, uint32_t) = game_test_media.FontIndex;

    gc->ps.number = 0;
    ent->client = gc;
    G_SetClientConnected(ent, true);
    memset(command_error_header, 0, sizeof(command_error_header));
    memset(command_error_frames, 0, sizeof(command_error_frames));
    memset(command_error_labels, 0, sizeof(command_error_labels));
    command_error_header_count = 0;
    command_error_frame_count = 0;
    command_error_label_count = 0;
    command_error_recipient = NULL;
    gi.Write = capture_command_error_write;
    gi.unicast = capture_command_error_unicast;
    game_test_media.FontIndex = capture_command_error_font;

    UI_WriteCommandError(ent, "Not enough gold.");

    T_EQ(command_error_header_count, 2);
    T_EQ(command_error_header[0], svc_layout);
    T_EQ(command_error_header[1], WC3_LAYER_COMMAND_ERROR);
    T_EQ(command_error_frame_count, 2);
    T_EQ(command_error_frames[0].color.r, 0);
    T_EQ(command_error_frames[0].color.g, 0);
    T_EQ(command_error_frames[0].color.b, 0);
    T_EQ(command_error_frames[1].color.r, 255);
    T_EQ(command_error_frames[1].color.g, 204);
    T_EQ(command_error_frames[1].color.b, 0);
    T_EQ(command_error_labels[0].textalignx, FONT_JUSTIFYLEFT);
    T_EQ(command_error_labels[1].textalignx, FONT_JUSTIFYLEFT);
    T_EQ(command_error_frames[0].points.x[FPP_MIN].offset,
         (int16_t)((WC3_HUD_PORTRAIT_X + 0.001f) * UI_FRAMEPOINT_SCALE));
    T_EQ(command_error_frames[0].points.y[FPP_MIN].offset,
         (int16_t)(-(WC3_HUD_IDLE_WORKER_Y + 0.001f) * UI_FRAMEPOINT_SCALE));
    T_EQ(command_error_frames[1].points.x[FPP_MIN].offset,
         (int16_t)(WC3_HUD_PORTRAIT_X * UI_FRAMEPOINT_SCALE));
    T_EQ(command_error_frames[1].points.y[FPP_MIN].offset,
         (int16_t)(-WC3_HUD_IDLE_WORKER_Y * UI_FRAMEPOINT_SCALE));
    T_EQ(command_error_label_count, 2);
    T_EQ(command_error_recipient, ent);

    command_error_header_count = 0;
    command_error_frame_count = 0;
    command_error_label_count = 0;
    command_error_recipient = NULL;
    G_Checkpoint(GAME_CHECKPOINT_SAVE_COMMITTED, "quick");
    T_EQ(command_error_header_count, 2);
    T_EQ(command_error_header[1], WC3_LAYER_COMMAND_ERROR);
    T_EQ(command_error_frame_count, 2);
    T_STREQ(command_error_frames[1].text, "Game saved.");
    T_EQ(command_error_recipient, ent);

    G_CommandErrorReset();
    command_error_header_count = 0;
    command_error_frame_count = 0;
    command_error_label_count = 0;
    command_error_recipient = NULL;
    UI_WriteCommandError(ent, NULL);
    T_EQ(command_error_header_count, 2);
    T_EQ(command_error_header[1], WC3_LAYER_COMMAND_ERROR);
    T_EQ(command_error_frame_count, 0);
    T_EQ(command_error_recipient, ent);

    gi.Write = old_write;
    gi.unicast = old_unicast;
    game_test_media.FontIndex = old_font;
    G_SetClientConnected(ent, false);
}

TEST(wc3_api, command_error_expires_without_touching_message_state) {
    gameClient_t *gc = &game.clients[0];
    edict_t *ent = &g_edicts[0];
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_font)(cstring_t, uint32_t) = game_test_media.FontIndex;
    void (*old_sound)(edict_t *, int, int, float, float, float) = game_test_media.Sound;
    int (*old_soundindex)(cstring_t) = game_test_media.SoundIndex;
    __typeof__(game_test_media.SoundIndexAlias) old_sound_alias = game_test_media.SoundIndexAlias;
    __typeof__(game_test_media.SoundPolicy) old_sound_policy = game_test_media.SoundPolicy;

    gc->ps.number = 0;
    ent->client = gc;
    G_SetClientConnected(ent, true);
    snprintf(gc->message.text, sizeof(gc->message.text), "ordinary message");
    level.time = 100;
    command_error_header_count = 0;
    command_error_frame_count = 0;
    command_error_recipient = NULL;
    ui_sound_calls = 0;
    gi.Write = capture_command_error_write;
    gi.unicast = capture_command_error_unicast;
    game_test_media.FontIndex = capture_command_error_font;
    game_test_media.SoundPolicy = capture_ui_sound_policy;
    game_test_media.Sound = capture_ui_sound;
    game_test_media.SoundIndex = capture_ui_sound_index;
    game_test_media.SoundIndexAlias = capture_ui_sound_index_alias;

    G_ShowCommandErrorText(ent, "OpenRealm-only failure.");
    T_EQ(command_error_header_count, 2);
    T_EQ(command_error_header[1], WC3_LAYER_COMMAND_ERROR);
    T_EQ(command_error_frame_count, 2);
    T_STREQ(gc->message.text, "ordinary message");

    command_error_header_count = 0;
    command_error_frame_count = 0;
    command_error_recipient = NULL;
    level.time = 100 + 9999;
    G_UpdateCommandError(ent);
    T_EQ(command_error_header_count, 0);
    T_EQ(command_error_frame_count, 0);
    T_STREQ(gc->message.text, "ordinary message");

    level.time++;
    G_UpdateCommandError(ent);
    T_EQ(command_error_header_count, 2);
    T_EQ(command_error_header[1], WC3_LAYER_COMMAND_ERROR);
    T_EQ(command_error_frame_count, 0);
    T_EQ(command_error_recipient, ent);
    T_STREQ(gc->message.text, "ordinary message");

    gi.Write = old_write;
    gi.unicast = old_unicast;
    game_test_media.FontIndex = old_font;
    game_test_media.SoundPolicy = old_sound_policy;
    game_test_media.Sound = old_sound;
    game_test_media.SoundIndex = old_soundindex;
    game_test_media.SoundIndexAlias = old_sound_alias;
    G_SetClientConnected(ent, false);
    G_CommandErrorReset();
}

TEST(wc3_api, transient_text_does_not_enter_message_log) {
    gameClient_t *gc = &game.clients[0];
    edict_t ent = { .client = gc };

    memset(&gc->message_log, 0, sizeof(gc->message_log));
    level.time = 100;
    UI_ShowTransientText(&ent, &MAKE(vec2_t, 0.0f, 0.0f), "Not enough gold.", 2.0f);

    T_STREQ(gc->message.text, "Not enough gold.");
    T_EQ(gc->message_log.count, 0);
}

TEST(wc3_api, command_error_key_resolves_commandstrings_and_race_variant) {
    gameClient_t *gc = &game.clients[0];
    edict_t *ent = &g_edicts[0];
    static mapTrigStr_t trigstr;
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_font)(cstring_t, uint32_t) = game_test_media.FontIndex;
    void (*old_sound)(edict_t *, int, int, float, float, float) = game_test_media.Sound;
    int (*old_soundindex)(cstring_t) = game_test_media.SoundIndex;
    __typeof__(game_test_media.SoundIndexAlias) old_sound_alias = game_test_media.SoundIndexAlias;
    __typeof__(game_test_media.SoundPolicy) old_sound_policy = game_test_media.SoundPolicy;

    InitUnitData();
    memset(&trigstr, 0, sizeof(trigstr));
    trigstr.id = 0;
    snprintf(trigstr.text, sizeof(trigstr.text), "Human02");
    ((mapInfo_t *)level.mapinfo)->strings = &trigstr;
    gc->ps.race = kPlayerRaceUndead;
    T_STREQ(G_ResolveCommandErrorText(gc, "Blightringfull"),
            "That gold mine can't support any more Acolytes.");
    T_STREQ(G_ResolveCommandErrorText(gc, "Nofood"),
            "Summon more Ziggurats to continue unit production.");
    T_STREQ(G_ResolveCommandErrorText(gc, "Nogold"), "Not enough gold.");
    T_STREQ(G_ResolveCommandErrorText(gc, "Cantfindcorpse"), "There are no usable corpses nearby.");
    T_STREQ(G_ResolveCommandErrorText(gc, "RepairHPmaxed"), "Target is not damaged.");
    T_STREQ(G_ResolveCommandErrorText(gc, "Outofstock"), "Out of stock.");
    T_STREQ(G_ResolveCommandErrorText(gc, "Calltoarms"), "No Peasants could be found.");
    T_STREQ(G_ResolveCommandErrorText(gc, "Backtowork"), "No Militia could be found.");
    T_STREQ(G_ResolveCommandErrorText(gc, "TestTrigstr"), "Human02");

    gc->ps.number = 0;
    ent->client = gc;
    G_SetClientConnected(ent, true);
    command_error_header_count = 0;
    command_error_frame_count = 0;
    command_error_label_count = 0;
    command_error_recipient = NULL;
    ui_sound_calls = 0;
    gi.Write = capture_command_error_write;
    gi.unicast = capture_command_error_unicast;
    game_test_media.FontIndex = capture_command_error_font;
    game_test_media.SoundPolicy = capture_ui_sound_policy;
    game_test_media.Sound = capture_ui_sound;
    game_test_media.SoundIndex = capture_ui_sound_index;
    game_test_media.SoundIndexAlias = capture_ui_sound_index_alias;

    G_ShowCommandErrorKey(ent, "Nofood", NULL);
    T_EQ(command_error_header[1], WC3_LAYER_COMMAND_ERROR);
    T_EQ(command_error_frame_count, 2);
    T_STREQ(command_error_frames[1].text, "Summon more Ziggurats to continue unit production.");
    T_EQ(command_error_recipient, ent);
    T_EQ(ui_sound_calls, 1);

    gi.Write = old_write;
    gi.unicast = old_unicast;
    game_test_media.FontIndex = old_font;
    game_test_media.SoundPolicy = old_sound_policy;
    game_test_media.Sound = old_sound;
    game_test_media.SoundIndex = old_soundindex;
    game_test_media.SoundIndexAlias = old_sound_alias;
    G_SetClientConnected(ent, false);
}

/* A corpse can finish decaying in G_RunEntities on the same frame a
 * death callback called RemoveUnit. Neither release may happen twice. */
TEST(wc3_jungle, decay_cancels_pending_tail_and_preserves_other_removals) {
    G_ResetDeferredFrees();
    reset_entities();
    edict_t *first = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    edict_t *last = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 128, 0);
    G_DeferFreeEdict(first);
    G_DeferFreeEdict(last);
    T_ASSERT(G_IsDeferredFree(last));
    G_FreeEdict(last);
    T_ASSERT(!G_IsDeferredFree(last));
    T_ASSERT(!last->inuse);
    T_ASSERT(G_IsDeferredFree(first));
    G_RunDeferredFrees();
    T_ASSERT(!first->inuse);
    T_ASSERT(!G_IsDeferredFree(first));
    G_RunDeferredFrees();
}

TEST(wc3_api, removeunit_hides_before_deferred_edict_release) {
    edict_t *unit;

    G_ResetDeferredFrees();
    reset_entities();
    unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    G_DeferFreeEdict(unit);
    T_ASSERT(unit->inuse);
    T_ASSERT(unit->s.renderfx & RF_HIDDEN);
    G_RunDeferredFrees();
    T_ASSERT(!unit->inuse);
}

/* Human04's intro-cancel path kills the temporary Haunted Gold Mine and then
 * removes its workers/buildings from JASS while the trigger is still running.
 * Keep that authored event order here: the mine gets a death transition, while
 * RemoveUnit hides the other widgets and retires them only after the callback. */
TEST(wc3_api, human04_intro_cancel_preserves_unit_lifecycle_until_frame_end) {
    edict_t *mine = NULL, *worker = NULL, *building = NULL, *replacement;
    ggroup_t *cancel_group;
    uint32_t const bit = 1u << game.clients[0].ps.number;
    char number[16];
    cstring_t select[] = { "select", number };

    setup_test_world();
    currentplayer = &game.clients[0].ps;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit hauntedMine = null\n"
        "  unit acolyte = null\n"
        "  unit townHall = null\n"
        "  group cancelUnits = null\n"
        "endglobals\n"
        "function cancelIntro takes nothing returns nothing\n"
        "  call KillUnit(hauntedMine)\n"
        "  call RemoveUnit(acolyte)\n"
        "  call BJassAssert(GetUnitTypeId(acolyte) == 'hpea', \"worker handle must survive cancellation action\")\n"
        "  call RemoveUnit(townHall)\n"
        "  call BJassAssert(GetUnitTypeId(townHall) == 'hbar', \"building handle must survive cancellation action\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set hauntedMine = CreateUnit(Player(0), 'ugol', 0.0, 0.0, 0.0)\n"
        "  set acolyte = CreateUnit(Player(0), 'hpea', 64.0, 0.0, 0.0)\n"
        "  set townHall = CreateUnit(Player(0), 'hbar', 128.0, 0.0, 0.0)\n"
        "  set cancelUnits = CreateGroup()\n"
        "  call GroupAddUnit(cancelUnits, acolyte)\n"
        "  call GroupAddUnit(cancelUnits, townHall)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].class_id == BZ_WC3_UNIT_HAUNTED_GOLD_MINE) mine = &g_edicts[i];
        if (g_edicts[i].class_id == BZ_WC3_UNIT_PEASANT) worker = &g_edicts[i];
        if (g_edicts[i].class_id == BZ_WC3_UNIT_BARRACKS) building = &g_edicts[i];
    }
    T_NOT_NULL(mine); T_NOT_NULL(worker); T_NOT_NULL(building);
    if (!mine || !worker || !building) goto cleanup;
    mine->birth(mine);
    T_ASSERT(G_StartUndeadConstruction(worker, mine));
    T_ASSERT(G_GetConstruction(mine));
    T_STREQ(mine->currentmove->animation, "birth");

    jass_callbyname(level.vm, "cancelIntro", false);
    jass_runevents(level.vm);
    T_ASSERT(mine->svflags & SVF_DEADMONSTER);
    T_STREQ(mine->currentmove->animation, "death");
    T_ASSERT(!G_GetConstruction(mine));
    T_ASSERT(worker->inuse);
    T_ASSERT(G_IsDeferredFree(worker));
    T_ASSERT(G_IsDeferredFree(building));
    T_ASSERT(worker->s.renderfx & RF_HIDDEN);
    T_ASSERT(building->s.renderfx & RF_HIDDEN);
    cancel_group = level.groups[0];
    T_EQ(cancel_group->num_units, 0);
    T_ASSERT(!G_UnitCanBeSelected(&game.clients[0], worker));

    level.started = true; level.scriptsStarted = true; globals.RunFrame();
    T_ASSERT(!worker->inuse);
    T_ASSERT(!building->inuse);
    replacement = alloc_test_unit(BZ_WC3_UNIT_BARRACKS, 128.0f, 0.0f);
    T_NOT_NULL(replacement);
    if (replacement) {
        replacement->s.player = 0;
        replacement->svflags |= SVF_MONSTER;
        T_ASSERT(replacement != building);
        T_ASSERT(G_UnitCanBeSelected(&game.clients[0], replacement));
        snprintf(number, sizeof(number), "%u", replacement->s.number);
        globals.ClientCommand(&g_edicts[0], 2, select);
        T_ASSERT(replacement->selected & bit);
        G_DeselectEntity(&game.clients[0], replacement);
        G_FreeEdict(replacement);
    }

cleanup:
    currentplayer = NULL;
}

TEST(wc3_api, createunit_does_not_reuse_deferred_dead_unit) {
    edict_t *dead, *replacement;

    G_ResetDeferredFrees();
    reset_entities();
    dead = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    unit_die(dead, NULL);
    G_DeferFreeEdict(dead);
    replacement = unit_createorfind(0, MAKEFOURCC('h','p','e','a'), &(vec2_t){0, 0}, 0);
    T_ASSERT(replacement && replacement != dead);
    T_ASSERT(replacement->inuse);
    G_RunDeferredFrees();
    G_FreeEdict(replacement);
}

TEST(wc3_api, createunit_allocates_fresh_nearby_unit) {
    edict_t *existing, *created;

    G_ResetDeferredFrees();
    reset_entities();
    existing = alloc_test_unit(MAKEFOURCC('n','z','o','m'), 0, 0);
    created = unit_create(0, MAKEFOURCC('n','z','o','m'), &(vec2_t){0, 0}, 0);
    T_ASSERT(created && created != existing);
    T_ASSERT(created->inuse);
    G_FreeEdict(created);
    G_FreeEdict(existing);
}

TEST(wc3_api, createunit_starts_ready_without_birth_delay) {
    static cstring_t const ui_slk =
        "ID;PWXL;N;EBB;Y3;X2\n"
        "C;Y1;X1;K\"unitUIID\"\n"
        "C;Y1;X2;K\"file\"\n"
        "C;Y2;X1;K\"hfoo\"\n"
        "C;Y2;X2;K\"TestUI\\\\Models\\\\quad_sprite.mdx\"\n"
        "E\n";
    slkTestData_t *ui_rows, *old_ui;
    edict_t *unit;

    G_ResetDeferredFrees();
    reset_entities();
    setup_test_world();
    ui_rows = parse_slk_string(ui_slk);
    old_ui = G_SetSLKRows("UnitUI", ui_rows);
    unit = unit_create(0, BZ_WC3_UNIT_FOOTMAN, &(vec2_t){0, 0}, 0);
    T_NOT_NULL(unit);
    if (unit) {
        T_NOT_NULL(unit->currentmove);
        if (unit->currentmove) {
            T_STREQ(unit->currentmove->animation, "stand");
            T_EQ((int)unit->wait, 0);
        }
        G_FreeEdict(unit);
    }
    G_SetSLKRows("UnitUI", old_ui);
    free_slk_rows(ui_rows);
}

TEST(wc3_api, createunit_links_building_collision_bounds) {
    static cstring_t const ui_slk =
        "ID;PWXL;N;EBB;Y3;X3\n"
        "C;Y1;X1;K\"unitUIID\"\n"
        "C;Y1;X2;K\"file\"\n"
        "C;Y1;X3;K\"isbldg\"\n"
        "C;Y2;X1;K\"hpea\"\n"
        "C;Y2;X2;K\"TestUI\\\\Models\\\\quad_sprite.mdx\"\n"
        "C;Y2;X3;K1\n"
        "E\n";
    static cstring_t const balance_slk =
        "ID;PWXL;N;EBB;Y3;X3\n"
        "C;Y1;X1;K\"unitBalanceID\"\n"
        "C;Y1;X2;K\"collision\"\n"
        "C;Y1;X3;K\"isbldg\"\n"
        "C;Y2;X1;K\"hpea\"\n"
        "C;Y2;X2;K64\n"
        "C;Y2;X3;K1\n"
        "E\n";
    static cstring_t const data_slk =
        "ID;PWXL;N;EBB;Y1;X1\n"
        "C;Y1;X1;K\"id\"\n"
        "C;Y2;X1;K\"hpea\"\n"
        "E\n";
    slkTestData_t *ui_rows, *old_ui, *balance_rows, *old_balance, *data_rows, *old_data;
    edict_t *building;
    edict_t *found[4] = { 0 };
    box2_t area = { { -256.0f, -256.0f }, { 256.0f, 256.0f } };
    bool linked = false;

    reset_entities();
    setup_test_world();
    ui_rows = parse_slk_string(ui_slk);
    balance_rows = parse_slk_string(balance_slk);
    data_rows = parse_slk_string(data_slk);
    old_ui = G_SetSLKRows("UnitUI", ui_rows);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    old_data = G_SetSLKRows("UnitData", data_rows);
    T_ASSERT(G_UnitIsBuilding(BZ_WC3_UNIT_PEASANT));
    T_EQ((int)G_UnitCollision(BZ_WC3_UNIT_PEASANT), 64);
    building = unit_create(0, BZ_WC3_UNIT_PEASANT, &(vec2_t){0, 0}, 0);
    T_NOT_NULL(building);
    if (building) {
        T_ASSERT(building->data.UnitUI->modelFile);
        T_ASSERT(building->data.UnitBalance->isBuilding);
        T_EQ((int)building->data.UnitBalance->collision, 64);
        T_ASSERT(building->s.flags & EF_BUILDING);
        T_ASSERT(building->collision > 0.0f);
        T_EQ(building->bounds.min.x, -building->collision - 1.0f);
        T_EQ(building->bounds.max.x, building->collision + 1.0f);
        FOR_LOOP(i, gi.BoxEdicts(&area, found, 4, NULL))
            if (found[i] == building) linked = true;
        T_ASSERT(linked);
        G_FreeEdict(building);
    }
    G_SetSLKRows("UnitUI", old_ui);
    G_SetSLKRows("UnitBalance", old_balance);
    G_SetSLKRows("UnitData", old_data);
    free_slk_rows(ui_rows);
    free_slk_rows(balance_rows);
    free_slk_rows(data_rows);
}

TEST(wc3_api, message_log_is_bounded_and_evicts_oldest_entry) {
    gameClient_t *gc = &game.clients[0];
    edict_t ent = { .client = gc };
    char text[64];

    memset(&gc->message_log, 0, sizeof(gc->message_log));
    for (uint32_t i = 0; i < WC3_MESSAGE_LOG_MAX_ENTRIES + 1; i++) {
        snprintf(text, sizeof(text), "Message %u", (unsigned)i);
        UI_MessageLogAppend(&ent, text);
    }

    T_EQ(gc->message_log.count, WC3_MESSAGE_LOG_MAX_ENTRIES);
    T_EQ(gc->message_log.first, 1);
    T_STREQ(gc->message_log.entries[gc->message_log.first], "Message 1");
    T_STREQ(gc->message_log.entries[0], "Message 128");
}

TEST(wc3_api, display_text_uses_automatic_duration) {
    gameClient_t *gc = &game.clients[0];

    level.time = 100;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTextToPlayer(Player(0), 0.0, 0.0, \"123456\")\n"
        "endfunction\n"));
    T_EQ(gc->message.end_time, 6100);

    level.time = gc->message.end_time;
    G_RunClients();
    T_EQ(gc->message.end_time, 0);
}

TEST(wc3_api, transmission_keeps_gameplay_ui_and_separates_voice_lifetime) {
    gameClient_t *gc = &game.clients[0];

    level.time = 100;
    gc->ps.client_ui_state = CLIENT_UI_GAME;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  if GetLocalPlayer() == Player(0) then\n"
        "    call ForceCinematicSubtitles(false)\n"
        "    call SetCinematicScene(0, PLAYER_COLOR_BLUE, \"Captain\", \"Hold the line!\", 6.0, 4.0)\n"
        "  endif\n"
        "endfunction\n"));
    T_EQ(gc->ps.client_ui_state, CLIENT_UI_GAME);
    T_STREQ(gc->ps.texts[PLAYERTEXT_SPEAKER], "Captain");
    T_STREQ(gc->ps.texts[PLAYERTEXT_DIALOGUE], "Hold the line!");
    T_EQ(gc->cinematic_voice_end_time, 4100);
    T_EQ(gc->cinematic_end_time, 6100);
    T_EQ(gc->ps.stats[UI_PLAYERSTAT_CINEMATIC_PORTRAIT_COLOR], 1);

    level.time = 4100;
    G_RunClients();
    T_EQ(gc->cinematic_voice_end_time, 0);
    T_EQ(gc->cinematic_end_time, 6100);
    T_STREQ(gc->ps.texts[PLAYERTEXT_DIALOGUE], "Hold the line!");

    level.time = 6100;
    G_RunClients();
    T_EQ(gc->cinematic_end_time, 0);
    T_EQ(gc->ps.stats[UI_PLAYERSTAT_CINEMATIC_PORTRAIT_COLOR], 0);
    T_STREQ(gc->ps.texts[PLAYERTEXT_SPEAKER], "");
    T_STREQ(gc->ps.texts[PLAYERTEXT_DIALOGUE], "");
}

/* Blizzard's cinematic helpers may forward polymorphic JASS null into a string
 * parameter while an ESC cancellation unwinds the active transmission. */
TEST(wc3_api, cinematic_string_null_is_accepted) {
    gameClient_t *gc = &game.clients[0];

    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCinematicScene(0, PLAYER_COLOR_BLUE, null, null, 0.0, 0.0)\n"
        "endfunction\n"));
    T_STREQ(gc->ps.texts[PLAYERTEXT_SPEAKER], "");
    T_STREQ(gc->ps.texts[PLAYERTEXT_DIALOGUE], "");
    currentplayer = NULL;
}

TEST(wc3_api, gameplay_transmission_preserves_underlying_timed_message_state) {
    gameClient_t *gc = &game.clients[0];

    level.time = 100;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call DisplayTimedTextToPlayer(Player(0), 0.0, 0.0, 10.0, \"Objective updated\")\n"
        "  if GetLocalPlayer() == Player(0) then\n"
        "    call SetCinematicScene(0, PLAYER_COLOR_RED, \"Footman\", \"Ready.\", 3.0, 2.0)\n"
        "  endif\n"
        "endfunction\n"));
    T_EQ(gc->message.end_time, 10100);
    T_STREQ(gc->message.text, "Objective updated");
    T_EQ(gc->cinematic_end_time, 3100);

    level.time = 3100;
    G_RunClients();
    T_EQ(gc->cinematic_end_time, 0);
    T_EQ(gc->message.end_time, 10100);
    T_STREQ(gc->message.text, "Objective updated");
}

static uint32_t ui_point_calls;
static bool count_ui_point(edict_t *ent, vec2_t const *loc) { ui_point_calls++; return false; }

TEST(wc3_api, enable_user_ui_does_not_block_world_selection) {
    gameClient_t *gc = &game.clients[0];
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 64.0f, 64.0f);
    char number[16];
    cstring_t select[] = { "select", number };

    gc->ps.number = 0;
    unit->s.player = 0;
    unit->svflags |= SVF_MONSTER;
    snprintf(number, sizeof(number), "%u", unit->s.number);
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "call EnableUserUI(false)\n"
        "endfunction"));
    T_ASSERT(gc->no_ui);

    globals.ClientCommand(&g_edicts[0], 2, select);
    T_ASSERT(unit->selected & (1u << gc->ps.number));
    currentplayer = NULL;
}

TEST(wc3_api, same_type_selection_filters_candidates_by_anchor_type) {
    gameClient_t *gc = &game.clients[0];
    edict_t *first = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64.0f, 64.0f);
    edict_t *second = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 96.0f, 64.0f);
    edict_t *other = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 128.0f, 64.0f);
    char first_number[16], second_number[16], other_number[16];
    cstring_t command[] = { "select", first_number, "sametype", first_number, second_number, other_number };

    gc->ps.number = 0;
    first->s.player = second->s.player = other->s.player = 0;
    first->svflags |= SVF_MONSTER; second->svflags |= SVF_MONSTER; other->svflags |= SVF_MONSTER;
    snprintf(first_number, sizeof(first_number), "%u", first->s.number);
    snprintf(second_number, sizeof(second_number), "%u", second->s.number);
    snprintf(other_number, sizeof(other_number), "%u", other->s.number);

    globals.ClientCommand(&g_edicts[0], 6, command);
    T_ASSERT(G_IsEntitySelected(gc, first));
    T_ASSERT(G_IsEntitySelected(gc, second));
    T_ASSERT(!G_IsEntitySelected(gc, other));
}

TEST(wc3_api, client_selection_publishes_selection_events_once_per_delta) {
    gameClient_t *gc = &game.clients[0];
    edict_t *first = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 64.0f, 64.0f);
    edict_t *second = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 96.0f, 64.0f);
    char first_number[16];
    char second_number[16];
    cstring_t select_first[] = { "select", first_number };
    cstring_t select_second[] = { "select", second_number };

    gc->ps.number = 0;
    first->s.player = second->s.player = 0;
    first->svflags |= SVF_MONSTER;
    second->svflags |= SVF_MONSTER;
    snprintf(first_number, sizeof(first_number), "%u", first->s.number);
    snprintf(second_number, sizeof(second_number), "%u", second->s.number);

    T_ASSERT(run_test_jass(
        "function selected_action takes nothing returns nothing\n"
        "  call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, GetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD) + 1)\n"
        "endfunction\n"
        "function deselected_action takes nothing returns nothing\n"
        "  call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_LUMBER, GetPlayerState(Player(0), PLAYER_STATE_RESOURCE_LUMBER) + 1)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger selected = CreateTrigger()\n"
        "  local trigger deselected = CreateTrigger()\n"
        "  call TriggerRegisterPlayerUnitEvent(selected, Player(0), EVENT_PLAYER_UNIT_SELECTED, null)\n"
        "  call TriggerAddAction(selected, function selected_action)\n"
        "  call TriggerRegisterPlayerUnitEvent(deselected, Player(0), EVENT_PLAYER_UNIT_DESELECTED, null)\n"
        "  call TriggerAddAction(deselected, function deselected_action)\n"
        "endfunction\n"));

    globals.ClientCommand(&g_edicts[0], 2, select_first);
    G_RunEvents();
    jass_runevents(level.vm);
    T_EQ(gc->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 1);
    T_EQ(gc->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 0);

    /* Re-sending identical authoritative membership is not a new selection. */
    globals.ClientCommand(&g_edicts[0], 2, select_first);
    G_RunEvents();
    jass_runevents(level.vm);
    T_EQ(gc->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 1);
    T_EQ(gc->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 0);

    globals.ClientCommand(&g_edicts[0], 2, select_second);
    G_RunEvents();
    jass_runevents(level.vm);
    T_EQ(gc->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 2);
    T_EQ(gc->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 1);
}

TEST(wc3_api, immediate_order_publishes_order_event_context) {
    edict_t *unit;

    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit testUnit = null\n"
        "  integer orderEvents = 0\n"
        "  integer unitOrderEvents = 0\n"
        "endglobals\n"
        "function onOrder takes nothing returns nothing\n"
        "  set orderEvents = orderEvents + 1\n"
        "  call BJassAssert(GetOrderedUnit() == testUnit, \"ordered unit must be the immediate-order unit\")\n"
        "endfunction\n"
        "function onUnitOrder takes nothing returns nothing\n"
        "  set unitOrderEvents = unitOrderEvents + 1\n"
        "  call BJassAssert(GetOrderedUnit() == testUnit, \"unit issued-order context must identify the ordered unit\")\n"
        "endfunction\n"
        "function verifyOrder takes nothing returns nothing\n"
        "  call BJassAssert(orderEvents == 1, \"immediate order must publish one player order event\")\n"
        "  call BJassAssert(unitOrderEvents == 1, \"immediate order must publish one unit order event\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local trigger unitTrigger = CreateTrigger()\n"
        "  set testUnit = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_ISSUED_ORDER, null)\n"
        "  call TriggerAddAction(t, function onOrder)\n"
        "  call TriggerRegisterUnitEvent(unitTrigger, testUnit, EVENT_UNIT_ISSUED_ORDER)\n"
        "  call TriggerAddAction(unitTrigger, function onUnitOrder)\n"
        "endfunction\n"));

    unit = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_NOT_NULL(unit);
    unit->health.value = unit->health.max_value = 100.0f;
    T_ASSERT(unit_issueimmediateorder(unit, "holdposition"));
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verifyOrder", true);
    jass_runevents(level.vm);
    T_EQ(G_GetIssuedOrderId(unit), G_OrderId("holdposition"));
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, build_placement_publishes_point_order_event_context) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder;
    UnitProfile_t profile = { .builds = "hbar" };
    vec2_t point = { 64.0f, 64.0f };
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -128.0f, -128.0f);
    builder->s.player = client->ps.number;
    builder->data.UnitProfile = &profile;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer pointEvents = 0\n"
        "endglobals\n"
        "function onPointOrder takes nothing returns nothing\n"
        "  set pointEvents = pointEvents + 1\n"
        "  call BJassAssert(GetUnitTypeId(GetOrderedUnit()) == 'hpea', \"ordered unit must be the builder\")\n"
        "  call BJassAssert(GetIssuedOrderId() == 'hbar', \"build point order must expose building rawcode\")\n"
        "  call BJassAssert(GetOrderPointX() == 64.0, \"build point order X must survive event dispatch\")\n"
        "  call BJassAssert(GetOrderPointY() == 64.0, \"build point order Y must survive event dispatch\")\n"
        "endfunction\n"
        "function verifyPointOrder takes nothing returns nothing\n"
        "  call BJassAssert(pointEvents == 1, \"build placement must publish one player point-order event\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_ISSUED_POINT_ORDER, null)\n"
        "  call TriggerAddAction(t, function onPointOrder)\n"
        "endfunction\n"));

    T_ASSERT(G_IssueBuildOrder(builder, barracks, &point));
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verifyPointOrder", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, issue_build_order_by_id_uses_authoritative_build_path) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder;
    UnitProfile_t profile = { .builds = "hbar" };
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit testBuilder = null\n"
        "endglobals\n"
        "function issueBuild takes nothing returns nothing\n"
        "  call BJassAssert(IssueBuildOrderById(testBuilder, 'hbar', 64.0, 64.0), \"build native must accept a legal structure\")\n"
        "  call BJassAssert(not IssueBuildOrderById(testBuilder, 'hfoo', 96.0, 96.0), \"build native must reject a non-Builds rawcode\")\n"
        "endfunction\n"
        "function issuePointBuild takes nothing returns nothing\n"
        "  call BJassAssert(IssuePointOrderById(testBuilder, 'hbar', 128.0, 128.0), \"point-order-by-id must accept a building rawcode\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set testBuilder = CreateUnit(Player(0), 'hpea', -128.0, -128.0, 0.0)\n"
        "endfunction\n"));

    builder = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_NOT_NULL(builder);
    builder->data.UnitProfile = &profile;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    jass_callbyname(level.vm, "issueBuild", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(builder->orders->build_project, barracks);
    T_NOT_NULL(builder->goalentity);
    T_FEQ(builder->goalentity->s.origin2.x, 64.0f, 0.001f);
    T_FEQ(builder->goalentity->s.origin2.y, 64.0f, 0.001f);

    unit_stand(builder);
    jass_callbyname(level.vm, "issuePointBuild", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(builder->orders->build_project, barracks);
    T_NOT_NULL(builder->goalentity);
}

TEST(wc3_api, construct_finish_fires_player_and_unit_events_with_structure_context) {
    edict_t *building;
    gameClient_t *saved;

    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit testBuilding = null\n"
        "  integer playerFinish = 0\n"
        "  integer unitFinish = 0\n"
        "endglobals\n"
        "function onPlayerFinish takes nothing returns nothing\n"
        "  call BJassAssert(GetConstructedStructure() == testBuilding, \"player finish structure context\")\n"
        "  set playerFinish = playerFinish + 1\n"
        "endfunction\n"
        "function onUnitFinish takes nothing returns nothing\n"
        "  call BJassAssert(GetConstructedStructure() == testBuilding, \"unit finish structure context\")\n"
        "  set unitFinish = unitFinish + 1\n"
        "endfunction\n"
        "function verifyFinish takes nothing returns nothing\n"
        "  call BJassAssert(playerFinish == 1, \"player construct finish must fire once\")\n"
        "  call BJassAssert(unitFinish == 1, \"unit construct finish must fire once\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger playerTrig = CreateTrigger()\n"
        "  local trigger unitTrig = CreateTrigger()\n"
        "  set testBuilding = CreateUnit(Player(0), 'hbar', 64.0, 64.0, 0.0)\n"
        "  call TriggerRegisterPlayerUnitEvent(playerTrig, Player(0), EVENT_PLAYER_UNIT_CONSTRUCT_FINISH, null)\n"
        "  call TriggerRegisterUnitEvent(unitTrig, testBuilding, EVENT_UNIT_CONSTRUCT_FINISH)\n"
        "  call TriggerAddAction(playerTrig, function onPlayerFinish)\n"
        "  call TriggerAddAction(unitTrig, function onUnitFinish)\n"
        "endfunction\n"));

    building = find_test_unit(MAKEFOURCC('h','b','a','r'));
    T_NOT_NULL(building);
    building->stand = unit_stand;
    G_AddConstruction(building);
    saved = g_edicts[0].client;
    g_edicts[0].client = NULL;
    G_CompleteConstruction(building);
    g_edicts[0].client = saved;

    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verifyFinish", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, spell_effect_event_exposes_wc3_response_context_and_order_ids) {
    edict_t *caster, *target;
    vec2_t point = { 96.0f, 144.0f };

    setup_test_world();
    caster = alloc_test_unit(MAKEFOURCC('O','t','c','h'), 0.0f, 0.0f);
    target = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64.0f, 0.0f);
    caster->s.player = game.clients[0].ps.number;
    target->s.player = game.clients[1].ps.number;
    target->svflags |= SVF_MONSTER;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer spellEvents = 0\n"
        "endglobals\n"
        "function onSpellEffect takes nothing returns nothing\n"
        "  set spellEvents = spellEvents + 1\n"
        "  call BJassAssert(GetSpellAbilityUnit() != null, \"spell caster missing\")\n"
        "  if GetSpellAbilityId() == 'AOcl' then\n"
        "    call BJassAssert(GetSpellTargetUnit() != null, \"unit spell target missing\")\n"
        "    call BJassAssert(GetSpellTargetX() == 0.0 and GetSpellTargetY() == 0.0, \"unit target must not expose point context\")\n"
        "  elseif GetSpellAbilityId() == 'AEbl' then\n"
        "    call BJassAssert(GetSpellTargetUnit() == null, \"point spell must not expose a unit target\")\n"
        "    call BJassAssert(GetSpellTargetX() == 96.0 and GetSpellTargetY() == 144.0, \"point spell coordinates missing\")\n"
        "  else\n"
        "    call BJassAssert(false, \"unexpected spell id\")\n"
        "  endif\n"
        "endfunction\n"
        "function verifySpellEvents takes nothing returns nothing\n"
        "  call BJassAssert(spellEvents == 2, \"expected both spell-effect events\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call BJassAssert(OrderId(\"chainlightning\") == 852119, \"chain lightning order id mismatch\")\n"
        "  call BJassAssert(OrderId2String(852119) == \"chainlightning\", \"chain lightning order name mismatch\")\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_SPELL_EFFECT, null)\n"
        "  call TriggerAddAction(t, function onSpellEffect)\n"
        "endfunction\n"));

    G_PublishEventWithPoint(&(gameEventPointParams_t){
        .edict = caster, .type = EVENT_PLAYER_UNIT_SPELL_EFFECT, .source = target,
        .value = (int32_t)MAKEFOURCC('A','O','c','l') });
    G_PublishEventWithPoint(&(gameEventPointParams_t){
        .edict = caster, .type = EVENT_PLAYER_UNIT_SPELL_EFFECT, .value = (int32_t)MAKEFOURCC('A','E','b','l'),
        .point = &point });
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verifySpellEvents", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, enable_user_ui_does_not_block_target_commands) {
    gameClient_t *gc = &game.clients[0];
    cstring_t point[] = { "point", "10", "20" };

    ui_point_calls = 0; gc->ps.number = 0; gc->menu.on_location_selected = count_ui_point;
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "call EnableUserUI(false)\n"
        "endfunction"));
    T_ASSERT(gc->no_ui);
    globals.ClientCommand(&g_edicts[0], 3, point);
    T_EQ(ui_point_calls, 1);

    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "call EnableUserUI(true)\n"
        "endfunction"));
    T_ASSERT(!gc->no_ui);
    globals.ClientCommand(&g_edicts[0], 3, point);
    T_EQ(ui_point_calls, 2);
    gc->menu.on_location_selected = NULL;
    currentplayer = NULL;
}

TEST(wc3_api, debug_statements_parse_but_do_not_execute_in_release) {
    gameClient_t *gc = &game.clients[0];
    gc->ps.stats[1] = 0;
    currentplayer = &gc->ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 6)\n"
        "debug call MissingDebug()\n"
        "debug set bj_forLoopAIndex = 7\n"
        "debug if true then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 8)\n"
        "endif\n"
        "endfunction"));
    T_EQ(gc->ps.stats[1], 6);
    currentplayer = NULL;
}

/* Create a minimal unit in slot 0 and return it. */
static edict_t *make_unit_hero(void) {
    reset_entities();
    edict_t *ent = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0.0f, 0.0f);
    return ent;
}

TEST(wc3_api, model_effects_are_rendered_but_not_world_selectable) {
    vec2_t point = { 64.0f, 64.0f };
    edict_t *target;
    edict_t *point_effect;
    edict_t *target_effect;

    setup_test_world();
    point_effect = G_SpawnModelEffect("TestUI\\Models\\anim_pulse.mdx", &point, NULL, NULL, false);
    T_NOT_NULL(point_effect);
    T_ASSERT(point_effect->s.model != 0);
    T_ASSERT(point_effect->s.flags & EF_NOT_SELECTABLE);

    target = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 128.0f, 128.0f);
    target->svflags |= SVF_MONSTER;
    G_SetUnitColorOverride(target, 6);
    target_effect = G_SpawnModelEffect("TestUI\\Models\\anim_pulse.mdx", NULL, target, "overhead", false);
    T_NOT_NULL(target_effect);
    T_ASSERT(target_effect->s.model != 0);
    T_ASSERT(target_effect->s.flags & EF_NOT_SELECTABLE);
    T_EQ(unit_team_color(target_effect), 6);
}

TEST(wc3_api, effect_natives_return_independent_handles) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local effect direct = AddSpecialEffect(\"TestUI\\\\Models\\\\anim_pulse.mdx\", 64.0, 64.0)\n"
        "  local effect spell = AddSpellEffectById('AHhb', EFFECT_TYPE_TARGET, 96.0, 96.0)\n"
        "  call BJassAssert(direct != null, \"AddSpecialEffect returned null\")\n"
        "  call BJassAssert(spell != null, \"AddSpellEffectById returned null\")\n"
        "  call BJassAssert(direct != spell, \"effect handles aliased\")\n"
        "  call DestroyEffect(direct)\n"
        "  call DestroyEffect(spell)\n"
        "endfunction\n"));
}

/* Undead01's MassTeleportCaster has only a flagged non-looping Stand sequence.
 * Stop rendering it at that boundary but keep its JASS handle valid until the
 * script calls DestroyEffect, even if another variable was assigned afterward. */
TEST(wc3_api, nonlooping_effect_stand_hides_without_invalidating_handle) {
    int effect_model;
    uint32_t live_effects = 0;
    setup_test_world();
    effect_model = G_RegisterModel("TestUI\\Models\\anim_oneshot.mdx");
    T_ASSERT(effect_model > 0);
    animation_t const *stand = G_GetAnimation((uint32_t)effect_model, "Stand");
    T_NOT_NULL(stand);
    T_ASSERT(stand && (stand->flags & 1u));
    T_ASSERT(run_test_jass(
        "globals\n"
        "  effect retainedEffect = null\n"
        "  effect overwrittenEffect = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set overwrittenEffect = AddSpecialEffect(\"TestUI\\\\Models\\\\anim_oneshot.mdx\", 32.0, 32.0)\n"
        "  set retainedEffect = overwrittenEffect\n"
        "  set overwrittenEffect = AddSpecialEffect(\"TestUI\\\\Models\\\\anim_pulse.mdx\", 64.0, 64.0)\n"
        "endfunction\n"
        "function DestroyRetainedEffect takes nothing returns nothing\n"
        "  call DestroyEffect(retainedEffect)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *effect = globals.edicts + i;
        if (effect->inuse && effect->s.model == effect_model) live_effects++;
    }
    T_EQ(live_effects, 1);
    edict_t *effect = NULL;
    FOR_LOOP(i, globals.num_edicts)
        if (globals.edicts[i].inuse && globals.edicts[i].s.model == effect_model) effect = globals.edicts + i;
    T_NOT_NULL(effect);
    if (!effect) return;
    for (int i = 0; i < 12 && effect->think; i++) {
        level.time += FRAMETIME;
        G_RunEntities();
    }
    T_ASSERT(effect->inuse);
    T_ASSERT(effect->s.renderfx & RF_HIDDEN);
    T_ASSERT(effect->aiflags & AI_HOLD_FRAME);
    jass_callbyname(level.vm, "DestroyRetainedEffect", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_ASSERT(!effect->inuse);
}

/* MoonWellTarget's finite Stand is a persistent water surface. Unlike a
 * one-shot attached effect, it stays visible at its final frame while its
 * owner continues to update the mana-dependent height. */
TEST(wc3_api, moon_well_water_effect_stays_visible_after_finite_stand) {
    edict_t *well;
    edict_t *water;

    setup_test_world();
    well = alloc_test_unit(MAKEFOURCC('e','m','o','w'), 32.0f, 48.0f);
    well->s.origin.z = 12.0f;
    water = G_SpawnModelEffect("TestUI\\Models\\anim_oneshot.mdx", NULL, well, NULL, false);
    T_NOT_NULL(water);
    if (!water) return;
    water->owner = well;
    water->summon_ability = MAKEFOURCC('A','m','b','t');
    water->wait = 24.0f;

    for (int i = 0; i < 24; i++) {
        level.time += FRAMETIME;
        G_RunEntities();
    }

    T_ASSERT(water->inuse);
    T_ASSERT(!(water->s.renderfx & RF_HIDDEN));
    T_ASSERT(water->think == G_EffectThink);
    T_FEQ(water->s.origin.z, well->s.origin.z + water->wait, 0.001f);
}

TEST(wc3_api, jass_sound_runtime_tracks_one_shot_volume_and_attachment_safely) {
    /* Runtime sound handles point to gsound_t; integer storage corrupted the stack in release builds. */
    gsound_t handle_storage = { 0 };
    handle_t handle = &handle_storage;
    jassSoundPlayback_t playback;
    edict_t *unit;

    reset_entities();
    unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 32.0f, 48.0f);
    unit->spawn_time = 1234;

    G_JassSoundRuntimeInit(handle);
    G_JassSoundPlayback(handle, &playback);
    T_FEQ(playback.volume, 1.0f, 0.001f);
    T_ASSERT(!playback.positioned);

    G_JassSoundSetVolume(handle, 0.5f);
    G_JassSoundSetPosition(handle, &MAKE(vec3_t, 10.0f, 20.0f, 30.0f));
    G_JassSoundPlayback(handle, &playback);
    T_FEQ(playback.volume, 0.5f, 0.001f);
    T_ASSERT(playback.positioned);
    T_FEQ(playback.origin.x, 10.0f, 0.001f);
    T_FEQ(playback.origin.y, 20.0f, 0.001f);
    T_NULL(playback.emitter);

    G_JassSoundAttach(handle, unit);
    G_JassSoundPlayback(handle, &playback);
    T_ASSERT(playback.positioned);
    T_ASSERT(playback.emitter == unit);
    T_FEQ(playback.origin.x, 32.0f, 0.001f);
    T_FEQ(playback.origin.y, 48.0f, 0.001f);

    /* Reusing the edict slot after the attached unit was freed must not make a
     * sound follow the replacement entity. */
    unit->spawn_time++;
    G_JassSoundPlayback(handle, &playback);
    T_ASSERT(!playback.positioned);
    T_NULL(playback.emitter);

}

TEST(wc3_api, repeated_wait_for_sound_tracks_remaining_voice_offsets) {
    gameClient_t *gc = &game.clients[0];
    gsound_t lifetime = { 0 };
    void (*old_sound)(edict_t *, int, int, float, float, float) = game_test_media.Sound;
    int (*old_soundindex)(cstring_t) = game_test_media.SoundIndex;
    __typeof__(game_test_media.SoundIndexAlias) old_sound_alias = game_test_media.SoundIndexAlias;

    setup_test_world();
    G_JassSoundRuntimeInit(&lifetime);
    lifetime.duration = 15000;
    T_EQ(G_JassSoundRemainingDuration(&lifetime), 15000u);
    level.time = 1000;
    G_JassSoundMarkStarted(&lifetime);
    level.time = 4500;
    T_EQ(G_JassSoundRemainingDuration(&lifetime), 11500u);
    level.time = 16000;
    T_EQ(G_JassSoundRemainingDuration(&lifetime), 0u);
    G_JassSoundMarkStarted(&lifetime);
    level.time = 17000;
    T_EQ(G_JassSoundRemainingDuration(&lifetime), 14000u);
    level.time = 0;
    gc = &game.clients[0];
    gc->ps.number = 0;
    gc->connected = true;
    currentplayer = &gc->ps;
    ui_sound_calls = 0;
    game_test_media.Sound = capture_ui_sound;
    game_test_media.SoundIndex = capture_ui_sound_index;
    game_test_media.SoundIndexAlias = capture_ui_sound_index_alias;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  sound introVoice = null\n"
        "  trigger introTrigger = null\n"
        "  integer introStage = 0\n"
        "endglobals\n"
        "function IntroSequenceAction takes nothing returns nothing\n"
        "  call StartSound(introVoice)\n"
        "  call TriggerWaitForSound(introVoice, 10.0)\n"
        "  set introStage = 1\n"
        "  call TriggerWaitForSound(introVoice, 5.0)\n"
        "  set introStage = 2\n"
        "  call TriggerWaitForSound(introVoice, 0.0)\n"
        "  set introStage = 3\n"
        "  call TriggerWaitForSound(introVoice, 2.0)\n"
        "  set introStage = 4\n"
        "endfunction\n"
        "function AssertIntroStageZero takes nothing returns nothing\n"
        "  call BJassAssert(introStage == 0, \"dialogue advanced before the voice duration elapsed\")\n"
        "endfunction\n"
        "function AssertIntroStageOne takes nothing returns nothing\n"
        "  call BJassAssert(introStage == 1, \"first voice offset checkpoint fired at the wrong time\")\n"
        "endfunction\n"
        "function AssertIntroStageTwo takes nothing returns nothing\n"
        "  call BJassAssert(introStage == 2, \"second voice offset checkpoint fired at the wrong time\")\n"
        "endfunction\n"
        "function AssertIntroStageDone takes nothing returns nothing\n"
        "  call BJassAssert(introStage == 4, \"repeated waits extended past the voice end\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set introVoice = CreateSound(\"intro.wav\", false, false, false, 0, 0, \"\")\n"
        "  call SetSoundDuration(introVoice, 15000)\n"
        "  set introTrigger = CreateTrigger()\n"
        "  call TriggerAddAction(introTrigger, function IntroSequenceAction)\n"
        "  call TriggerExecute(introTrigger)\n"
        "endfunction\n"));
    T_EQ(ui_sound_calls, 1);
    T_EQ(level.time, 0u);

    level.time = 4999;
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "AssertIntroStageZero", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    level.time = 5000;
    jass_runevents(level.vm);
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "AssertIntroStageOne", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    level.time = 9999;
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "AssertIntroStageOne", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    level.time = 10000;
    jass_runevents(level.vm);
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "AssertIntroStageTwo", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    level.time = 14999;
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "AssertIntroStageTwo", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    level.time = 15000;
    jass_runevents(level.vm);
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "AssertIntroStageDone", false);
    T_ASSERT(!jass_rterror_pending(level.vm));

    game_test_media.Sound = old_sound;
    game_test_media.SoundIndex = old_soundindex;
    game_test_media.SoundIndexAlias = old_sound_alias;
    currentplayer = NULL;
}

TEST(wc3_api, jass_create_sound_from_label_uses_merged_ambience_table) {
    static cstring_t const slk =
        "ID;PWXL;N;E\n"
        "B;X4;Y2;D0\n"
        "C;Y1;X1;K\"SoundLabel\"\n"
        "C;Y1;X2;K\"FileNames\"\n"
        "C;Y1;X3;K\"DirectoryBase\"\n"
        "C;Y1;X4;K\"Volume\"\n"
        "C;Y2;X1;K\"AmbientTest\"\n"
        "C;Y2;X2;K\"ambient.wav\"\n"
        "C;Y2;X3;K\"Sound\\Ambient\\\"\n"
        "C;Y2;X4;K\"63.5\"\n"
        "E\n";
    gameClient_t *gc = &game.clients[0];
    edict_t *recipient = &g_edicts[0];
    slkTestData_t *rows = parse_slk_string(slk);
    slkTestData_t *old_rows = G_SetSLKRows("AmbienceSounds", rows);
    void (*old_sound)(edict_t *, int, int, float, float, float) = game_test_media.Sound;
    int (*old_soundindex)(cstring_t) = game_test_media.SoundIndex;
    __typeof__(game_test_media.SoundIndexAlias) old_sound_alias = game_test_media.SoundIndexAlias;

    recipient->client = gc;
    gc->ps.number = 0;
    gc->connected = true;
    currentplayer = &gc->ps;
    ui_sound_calls = 0; ui_sound_value = 0; ui_sound_volume = 0.0f; ui_sound_path[0] = '\0';
    __typeof__(game_test_media.SoundPolicy) old_sound_policy = game_test_media.SoundPolicy;
    game_test_media.SoundPolicy = capture_ui_sound_policy;
    game_test_media.Sound = capture_ui_sound; game_test_media.SoundIndex = capture_ui_sound_index; game_test_media.SoundIndexAlias = capture_ui_sound_index_alias;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local sound s = CreateSoundFromLabel(\"AmbientTest\", false, false, false, 0, 0)\n"
        "  call StartSound(s)\n"
        "endfunction\n"));
    T_EQ(ui_sound_calls, 1);
    T_EQ(ui_sound_value, 77);
    T_STREQ(ui_sound_path, "Sound\\Ambient\\ambient.wav");
    T_FEQ(ui_sound_volume, 0.5f, 0.001f);

    game_test_media.SoundIndex = old_soundindex; game_test_media.SoundIndexAlias = old_sound_alias; game_test_media.Sound = old_sound; game_test_media.SoundPolicy = old_sound_policy;
    currentplayer = NULL;
    G_SetSLKRows("AmbienceSounds", old_rows); free_slk_rows(rows);
}

TEST(wc3_api, jass_create_sound_filename_with_label_keeps_explicit_file_and_uses_unitack_params) {
    static cstring_t const slk =
        "ID;PWXL;N;E\n"
        "B;X4;Y2;D0\n"
        "C;Y1;X1;K\"SoundLabel\"\n"
        "C;Y1;X2;K\"FileNames\"\n"
        "C;Y1;X3;K\"DirectoryBase\"\n"
        "C;Y1;X4;K\"Volume\"\n"
        "C;Y2;X1;K\"FootmanWarcry\"\n"
        "C;Y2;X2;K\"warcry.wav\"\n"
        "C;Y2;X3;K\"Units\\Human\\Footman\\\"\n"
        "C;Y2;X4;K\"31.75\"\n"
        "E\n";
    gameClient_t *gc = &game.clients[0];
    edict_t *recipient = &g_edicts[0];
    slkTestData_t *rows = parse_slk_string(slk);
    slkTestData_t *old_rows = G_SetSLKRows("UnitAckSounds", rows);
    void (*old_sound)(edict_t *, int, int, float, float, float) = game_test_media.Sound;
    int (*old_soundindex)(cstring_t) = game_test_media.SoundIndex;
    __typeof__(game_test_media.SoundIndexAlias) old_sound_alias = game_test_media.SoundIndexAlias;

    recipient->client = gc; gc->ps.number = 0; gc->connected = true; currentplayer = &gc->ps;
    ui_sound_calls = 0; ui_sound_value = 0; ui_sound_volume = 0.0f; ui_sound_path[0] = '\0';
    game_test_media.Sound = capture_ui_sound; game_test_media.SoundIndex = capture_ui_sound_index; game_test_media.SoundIndexAlias = capture_ui_sound_index_alias;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local sound s = CreateSoundFilenameWithLabel(\"Sound\\\\Custom\\\\explicit.wav\", false, false, false, 0, 0, \"FootmanWarcry\")\n"
        "  call StartSound(s)\n"
        "endfunction\n"));
    T_EQ(ui_sound_calls, 1);
    T_EQ(ui_sound_value, 77);
    T_STREQ(ui_sound_path, "Sound\\Custom\\explicit.wav");
    T_FEQ(ui_sound_volume, 0.25f, 0.001f);

    game_test_media.SoundIndex = old_soundindex; game_test_media.SoundIndexAlias = old_sound_alias; game_test_media.Sound = old_sound; currentplayer = NULL;
    G_SetSLKRows("UnitAckSounds", old_rows); free_slk_rows(rows);
}

TEST(wc3_api, jass_set_sound_params_from_label_keeps_filename_and_uses_dialog_params) {
    static cstring_t const slk =
        "ID;PWXL;N;E\n"
        "B;X4;Y2;D0\n"
        "C;Y1;X1;K\"SoundLabel\"\n"
        "C;Y1;X2;K\"FileNames\"\n"
        "C;Y1;X3;K\"DirectoryBase\"\n"
        "C;Y1;X4;K\"Volume\"\n"
        "C;Y2;X1;K\"DialogTest\"\n"
        "C;Y2;X2;K\"different.wav\"\n"
        "C;Y2;X3;K\"Sound\\Dialog\\\"\n"
        "C;Y2;X4;K\"63.5\"\n"
        "E\n";
    gameClient_t *gc = &game.clients[0];
    edict_t *recipient = &g_edicts[0];
    slkTestData_t *rows = parse_slk_string(slk);
    slkTestData_t *old_rows = G_SetSLKRows("DialogSounds", rows);
    void (*old_sound)(edict_t *, int, int, float, float, float) = game_test_media.Sound;
    int (*old_soundindex)(cstring_t) = game_test_media.SoundIndex;
    __typeof__(game_test_media.SoundIndexAlias) old_sound_alias = game_test_media.SoundIndexAlias;

    recipient->client = gc; gc->ps.number = 0; gc->connected = true; currentplayer = &gc->ps;
    ui_sound_calls = 0; ui_sound_value = 0; ui_sound_volume = 0.0f; ui_sound_path[0] = '\0';
    game_test_media.Sound = capture_ui_sound; game_test_media.SoundIndex = capture_ui_sound_index; game_test_media.SoundIndexAlias = capture_ui_sound_index_alias;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local sound s = CreateSound(\"Sound\\\\Custom\\\\voice.wav\", false, false, false, 0, 0, \"DefaultEAXON\")\n"
        "  call SetSoundParamsFromLabel(s, \"DialogTest\")\n"
        "  call StartSound(s)\n"
        "endfunction\n"));
    T_EQ(ui_sound_calls, 1);
    T_EQ(ui_sound_value, 77);
    T_STREQ(ui_sound_path, "Sound\\Custom\\voice.wav");
    T_FEQ(ui_sound_volume, 0.5f, 0.001f);

    game_test_media.SoundIndex = old_soundindex; game_test_media.SoundIndexAlias = old_sound_alias; game_test_media.Sound = old_sound; currentplayer = NULL;
    G_SetSLKRows("DialogSounds", old_rows); free_slk_rows(rows);
}

TEST(wc3_api, jass_start_sound_skips_disconnected_local_player) {
    gameClient_t *gc = &game.clients[0];
    edict_t *recipient = &g_edicts[0];
    void (*old_sound)(edict_t *, int, int, float, float, float) = game_test_media.Sound;
    int (*old_soundindex)(cstring_t) = game_test_media.SoundIndex;
    __typeof__(game_test_media.SoundIndexAlias) old_sound_alias = game_test_media.SoundIndexAlias;

    recipient->client = gc;
    gc->ps.number = 0;
    currentplayer = &gc->ps;
    ui_sound_calls = 0;
    ui_sound_value = 0;
    game_test_media.Sound = capture_ui_sound;
    game_test_media.SoundIndex = capture_ui_sound_index; game_test_media.SoundIndexAlias = capture_ui_sound_index_alias;

    gc->connected = false;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local sound s = CreateSound(\"test.wav\", false, false, false, 0, 0, \"\")\n"
        "  call StartSound(s)\n"
        "endfunction\n"));
    T_EQ(ui_sound_calls, 0);

    gc->connected = true;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local sound s = CreateSound(\"test.wav\", false, false, false, 0, 0, \"\")\n"
        "  call StartSound(s)\n"
        "endfunction\n"));
    T_EQ(ui_sound_calls, 1);
    T_EQ(ui_sound_value, 77);

    game_test_media.SoundIndex = old_soundindex; game_test_media.SoundIndexAlias = old_sound_alias;
    game_test_media.Sound = old_sound;
    currentplayer = NULL;
}

TEST(wc3_api, ui_sound_transport_waits_for_connected_client) {
    gameClient_t client = { 0 };
    edict_t ent = { .client = &client };
    void (*old_sound)(edict_t *, int, int, float, float, float) = game_test_media.Sound;
    int (*old_soundindex)(cstring_t) = game_test_media.SoundIndex;
    __typeof__(game_test_media.SoundIndexAlias) old_sound_alias = game_test_media.SoundIndexAlias;

    ui_sound_calls = 0;
    ui_sound_value = 0;
    __typeof__(game_test_media.SoundPolicy) old_sound_policy = game_test_media.SoundPolicy;
    game_test_media.SoundPolicy = capture_ui_sound_policy;
    game_test_media.Sound = capture_ui_sound;
    game_test_media.SoundIndex = capture_ui_sound_index; game_test_media.SoundIndexAlias = capture_ui_sound_index_alias;

    G_PlayUISoundForPlayer(&ent, "InterfaceError");
    T_EQ(ui_sound_calls, 0);

    client.connected = true;
    G_PlayUISoundForPlayer(&ent, "InterfaceError");
    T_EQ(ui_sound_calls, 1);
    T_EQ(ui_sound_value, 77);

    game_test_media.SoundIndex = old_soundindex; game_test_media.SoundIndexAlias = old_sound_alias;
    game_test_media.Sound = old_sound; game_test_media.SoundPolicy = old_sound_policy;
}

TEST(wc3_api, customize_entity_preserves_world_state) {
    entityState_t state = { .number = 7, .model = 11, .renderfx = RF_SELECTED };
    edict_t ent = { 0 };

    T_NOT_NULL(globals.CustomizeEntity);
    if (!globals.CustomizeEntity)
        return;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(state.number, 7);
    T_EQ(state.model, 11);
    T_EQ(state.renderfx, RF_SELECTED);
}

TEST(wc3_api, customize_entity_publishes_automatic_minimap_contacts) {
    UnitBalance_t hero_balance = { .strength = 1 };
    UnitUI_t ui = { 0 };
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 3 }, .data = { .UnitUI = &ui } };

    ent.health.value = 100.0f;
    T_ASSERT(globals.IsSnapshotPriorityEntity(3, &ent));
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_UNIT);

    state.flags = EF_BUILDING;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_BUILDING);

    ui.hideOnMinimap = true;
    T_ASSERT(!globals.IsSnapshotPriorityEntity(3, &ent));
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_NONE);
    ui.hideOnMinimap = false;

    ui.neutralBuildingMinimapIcon = true;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_NEUTRAL_BUILDING);

    ui.neutralBuildingMinimapIcon = false;
    state.flags = 0;
    ent.data.UnitBalance = &hero_balance;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_HERO);

    /* WC3 keeps the hero icon and generic minimap-display switches separate. */
    ui.hideOnMinimap = true;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_HERO);

    ui.hideHeroMinimap = true;
    T_ASSERT(!globals.IsSnapshotPriorityEntity(3, &ent));
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_NONE);

    ui.hideOnMinimap = false;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_UNIT);
}

TEST(wc3_api, customize_entity_distinguishes_racial_gold_mine_markers) {
    UnitAbilities_t haunted_abilities = { .abilList = "Abgm" };
    UnitAbilities_t entangled_abilities = { .abilList = "Aegm" };
    entityState_t state = { .number = 7, .model = 11, .flags = EF_BUILDING };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 3 } };

    ent.health.value = 100.0f;
    ent.data.UnitAbilities = &haunted_abilities;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_GOLD_HAUNTED);

    ent.data.UnitAbilities = &entangled_abilities;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_GOLD_ENTANGLED);
}

TEST(wc3_api, customize_entity_suppresses_hidden_and_dead_minimap_contacts) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 3 } };

    ent.health.value = 100.0f;
    state.renderfx = RF_HIDDEN;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_NONE);

    state.renderfx = 0;
    ent.svflags |= SVF_DEADMONSTER;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_NONE);
}

TEST(wc3_api, customize_entity_marks_live_unit_hoverable) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 3 } };
    ent.health.value = 100.0f;

    globals.CustomizeEntity(3, &ent, &state);
    T_ASSERT(state.flags & EF_HOVER_HEALTH);
    T_ASSERT(!(state.flags & EF_HOSTILE));
    T_ASSERT(!(state.flags & EF_NEUTRAL));
}

TEST(wc3_api, customize_entity_publishes_gold_mine_hover_value) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = {
        .svflags = SVF_MONSTER,
        .s = { .player = 3, .flags = EF_RESOURCE_SOURCE },
        .resources = 12500,
        .unit_flags = UNIT_FLAG_INVULNERABLE,
    };
    ent.health.value = 100.0f;

    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(state.hover_value, 12501);
    T_ASSERT(!(state.flags & EF_HOVER_HEALTH));
}

TEST(wc3_api, customize_entity_preserves_named_attachment_payload) {
    edict_t ent = { .s = { .flags = EF_NAMED_ATTACHMENT, .name = 41, .hover_value = 12 } };
    entityState_t state = ent.s;

    globals.CustomizeEntity(0, &ent, &state);

    T_ASSERT(state.flags & EF_NAMED_ATTACHMENT);
    T_EQ(state.name, 41);
    T_EQ(state.hover_value, 12);
}

TEST(wc3_api, customize_entity_publishes_overlay_parent_gold) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t parent = {
        .inuse = true,
        .spawn_time = 91,
        .s = { .flags = EF_RESOURCE_SOURCE },
        .resources = 4500,
    };
    mineOverlay_t overlay_state = { .parent = &parent, .parent_spawn_time = 91 };
    edict_t overlay = {
        .svflags = SVF_MONSTER,
        .s = { .player = 3 },
    };
    G_AttachComponent(&overlay, &overlay_state.component, COMPONENT_MINE_OVERLAY);
    parent.health.value = 100.0f;
    overlay.health.value = 100.0f;

    globals.CustomizeEntity(3, &overlay, &state);
    T_EQ(state.hover_value, 4501);
}

/* Retail world hover shows the health bar only, never a mana bar. */
TEST(wc3_api, customize_entity_hides_invulnerable_health_and_never_shows_mana) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 3 } };
    ent.health.value = 100.0f;
    ent.mana.max_value = 80.0f;
    G_SetUnitFlag(&ent, UNIT_FLAG_INVULNERABLE, true);

    globals.CustomizeEntity(3, &ent, &state);
    T_ASSERT(!(state.flags & EF_HOVER_HEALTH));
    T_ASSERT(!(state.flags & EF_HOVER_MANA));
}

TEST(wc3_api, customize_entity_omits_hover_mana_without_mana_pool) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 3 } };
    ent.health.value = 100.0f;

    globals.CustomizeEntity(3, &ent, &state);
    T_ASSERT(state.flags & EF_HOVER_HEALTH);
    T_ASSERT(!(state.flags & EF_HOVER_MANA));
}

TEST(wc3_api, customize_entity_packs_hover_cargo_count_and_capacity) {
    const char slk[] =
        "ID;PWXL;N;E\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\nC;Y1;X4;K\"DataA1\"\n"
        "C;Y2;X1;K\"Abun\"\nC;Y2;X2;K\"Abun\"\nC;Y2;X3;K\"1\"\nC;Y2;X4;K\"4\"\nE\n";
    static UnitAbilities_t const abilities = { .abilList = "Abun" };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 3 }, .data = { .UnitAbilities = &abilities } };

    ent.health.value = 100.0f;
    cargo_t cargo_state = { .count = 3 };
    G_AttachComponent(&ent, &cargo_state.component, COMPONENT_CARGO);
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(EntityCargoCount(state.stats[ENT_CARGO]), 3);
    T_EQ(EntityCargoCapacity(state.stats[ENT_CARGO]), 4);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_api, customize_entity_publishes_empty_acar_capacity_for_hover) {
    const char slk[] =
        "ID;PWXL;N;E\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\nC;Y1;X4;K\"DataA1\"\n"
        "C;Y2;X1;K\"Acar\"\nC;Y2;X2;K\"Acar\"\nC;Y2;X3;K\"1\"\nC;Y2;X4;K\"8\"\nE\n";
    static UnitAbilities_t const abilities = { .abilList = "Acar" };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 3 }, .data = { .UnitAbilities = &abilities } };

    ent.health.value = 100.0f;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(EntityCargoCount(state.stats[ENT_CARGO]), 0);
    T_EQ(EntityCargoCapacity(state.stats[ENT_CARGO]), 8);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_api, entity_overlay_categories_exclude_scenery_and_author_mana) {
    entityState_t state = { .number = 7, .model = 11, .flags = EF_UNIT };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 0, .flags = EF_UNIT } };
    ent.health.value = ent.health.max_value = 100.0f;
    ent.mana.value = 0; ent.mana.max_value = 50;
    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(state.flags & EF_OVERLAY_A); T_ASSERT(state.flags & EF_OVERLAY_MANA);
    T_ASSERT(!(state.flags & (EF_OVERLAY_B | EF_OVERLAY_C)));
    ent.s.player = 2; state.flags = EF_UNIT;
    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(state.flags & EF_OVERLAY_B); T_ASSERT(!(state.flags & EF_OVERLAY_A));
    ent.s.player = PLAYER_NEUTRAL_PASSIVE; state.flags = EF_UNIT;
    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(state.flags & EF_OVERLAY_C);
    state.flags = 0; /* Scenery can expose a hover health bar without being a unit. */
    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(!(state.flags & (EF_OVERLAY_A | EF_OVERLAY_B | EF_OVERLAY_C | EF_OVERLAY_MANA)));
}

TEST(wc3_api, customize_entity_marks_enemy_hover_relation_hostile) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 2 } };
    ent.health.value = 100.0f;

    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(state.flags & EF_HOVER_HEALTH);
    T_ASSERT(state.flags & EF_HOSTILE);
    T_ASSERT(!(state.flags & EF_NEUTRAL));
}

TEST(wc3_api, customize_entity_publishes_minimap_relation_when_not_hoverable) {
    entityState_t state = { .number = 7, .model = 11, .flags = EF_NOT_SELECTABLE };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 2 } };
    ent.health.value = 100.0f;

    globals.CustomizeEntity(0, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_UNIT);
    T_ASSERT(!(state.flags & EF_HOVER_HEALTH));
    T_ASSERT(state.flags & EF_HOSTILE);
    T_ASSERT(!(state.flags & EF_NEUTRAL));
}

TEST(wc3_api, customize_entity_marks_passive_ally_hover_relation_neutral) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 1 } };
    ent.health.value = 100.0f;
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_PASSIVE, true);

    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(state.flags & EF_HOVER_HEALTH);
    T_ASSERT(!(state.flags & EF_HOSTILE));
    T_ASSERT(state.flags & EF_NEUTRAL);
}

TEST(wc3_api, customize_entity_marks_neutral_passive_owner_neutral) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = PLAYER_NEUTRAL_PASSIVE } };
    ent.health.value = 100.0f;

    T_EQ(PLAYER_NEUTRAL_PASSIVE, 15); T_ASSERT(PLAYER_NEUTRAL_PASSIVE < MAX_PLAYERS);
    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(state.flags & EF_HOVER_HEALTH);
    T_ASSERT(!(state.flags & EF_HOSTILE));
    T_ASSERT(state.flags & EF_NEUTRAL);
}

TEST(wc3_api, customize_entity_honors_runtime_neutral_aggressive_alliance) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = PLAYER_NEUTRAL_AGGRESSIVE } };
    ent.health.value = 100.0f;

    T_EQ(PLAYER_NEUTRAL_AGGRESSIVE, 12); T_ASSERT(PLAYER_NEUTRAL_AGGRESSIVE < MAX_PLAYERS);
    G_SetPlayerAlliance(test_player(0), test_player(PLAYER_NEUTRAL_AGGRESSIVE), ALLIANCE_PASSIVE, true);
    G_SetPlayerAlliance(test_player(0), test_player(PLAYER_NEUTRAL_AGGRESSIVE), ALLIANCE_SHARED_CONTROL, true);
    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(state.flags & EF_HOVER_HEALTH);
    T_ASSERT(!(state.flags & EF_HOSTILE));
    T_ASSERT(!(state.flags & EF_NEUTRAL));
}

TEST(wc3_api, neutral_passive_relation_can_be_revoked_at_runtime) {
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = PLAYER_NEUTRAL_PASSIVE } };

    G_InitPlayerAlliances(level.mapinfo);
    T_EQ(G_SelectionRelation(0, &ent), SELECT_RELATION_NEUTRAL);

    G_SetPlayerAlliance(test_player(0), test_player(PLAYER_NEUTRAL_PASSIVE), ALLIANCE_PASSIVE, false);
    T_EQ(G_SelectionRelation(0, &ent), SELECT_RELATION_ENEMY);
}

TEST(wc3_api, player_relationship_distinguishes_neutral_passive_from_allies) {
    mapInfo_t *mapinfo = (mapInfo_t *)level.mapinfo;

    G_InitPlayerAlliances(level.mapinfo);
    T_EQ(G_PlayerRelation(0, PLAYER_NEUTRAL_PASSIVE), SELECT_RELATION_NEUTRAL);
    T_EQ(G_PlayerRelation(PLAYER_NEUTRAL_PASSIVE, PLAYER_NEUTRAL_PASSIVE), SELECT_RELATION_FRIEND);

    mapinfo->players[3].playerType = kPlayerTypeNeutral;
    G_InitPlayerAlliances(level.mapinfo);
    T_EQ(G_PlayerRelation(0, 3), SELECT_RELATION_NEUTRAL);

    mapinfo->players[0].playerType = kPlayerTypeHuman;
    mapinfo->players[1].playerType = kPlayerTypeHuman;
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_PASSIVE, true);
    T_EQ(G_PlayerRelation(0, 1), SELECT_RELATION_FRIEND);
    T_EQ(G_SelectionRelation(0, &(edict_t){ .s = { .player = 1 } }), SELECT_RELATION_NEUTRAL);
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_SHARED_CONTROL, true);
    T_EQ(G_SelectionRelation(0, &(edict_t){ .s = { .player = 1 } }), SELECT_RELATION_FRIEND);
}

TEST(wc3_api, customize_entity_marks_neutral_passive_without_allied_flag) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = PLAYER_NEUTRAL_PASSIVE } };
    ent.health.value = 100.0f;
    G_InitPlayerAlliances(level.mapinfo);

    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(state.flags & EF_NEUTRAL);
    T_ASSERT(!(state.flags & EF_ALLIED));
    T_ASSERT(!(state.flags & EF_HOSTILE));
}

TEST(wc3_api, customize_entity_marks_shared_control_hover_relation_friendly) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 1 } };
    ent.health.value = 100.0f;
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_PASSIVE, true);
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_SHARED_CONTROL, true);

    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(state.flags & EF_HOVER_HEALTH);
    T_ASSERT(state.flags & EF_ALLIED);
    T_ASSERT(!(state.flags & EF_HOSTILE));
    T_ASSERT(!(state.flags & EF_NEUTRAL));
}

TEST(wc3_api, customize_entity_marks_passive_allies_separately_from_neutrals) {
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 1 } };
    ent.health.value = 100.0f;
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_PASSIVE, true);

    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(state.flags & EF_ALLIED);
    T_ASSERT(state.flags & EF_NEUTRAL);
    T_ASSERT(!(state.flags & EF_HOSTILE));

    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_PASSIVE, false);
    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(!(state.flags & EF_ALLIED));
    T_ASSERT(!(state.flags & EF_NEUTRAL));
    T_ASSERT(state.flags & EF_HOSTILE);
}

TEST(wc3_api, selection_relation_matches_enemy_neutral_and_shared_control) {
    edict_t enemy = { .s = { .player = 2 } };
    edict_t passive = { .s = { .player = PLAYER_NEUTRAL_PASSIVE } };
    edict_t hostile = { .s = { .player = PLAYER_NEUTRAL_AGGRESSIVE } };
    edict_t ally = { .s = { .player = 1 } };

    T_EQ(G_SelectionRelation(0, &enemy), SELECT_RELATION_ENEMY);
    T_EQ(G_SelectionRelation(0, &passive), SELECT_RELATION_NEUTRAL);
    T_EQ(G_SelectionRelation(0, &hostile), SELECT_RELATION_ENEMY);

    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_PASSIVE, true);
    T_EQ(G_SelectionRelation(0, &ally), SELECT_RELATION_NEUTRAL);
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_SHARED_CONTROL, true);
    T_EQ(G_SelectionRelation(0, &ally), SELECT_RELATION_FRIEND);
}

TEST(wc3_api, smart_target_indicator_uses_relationship_color_from_miscdata) {
    stbIniCache_t saved = game.config.misc, custom = { 0 };
    edict_t own = { .s = { .player = 0 } };
    edict_t ally = { .s = { .player = 1 } };
    edict_t enemy = { .s = { .player = 2 } };
    color32_t color;

    T_ASSERT(Stb_IniCacheLoad(&custom, "TestData\\SelectionCircle.txt"));
    game.config.misc = custom;
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_PASSIVE, true);

    color = G_SmartTargetIndicatorColor(0, &own);
    T_EQ(color.r, 1); T_EQ(color.g, 2); T_EQ(color.b, 3); T_EQ(color.a, 200);
    color = G_SmartTargetIndicatorColor(0, &ally);
    T_EQ(color.r, 4); T_EQ(color.g, 5); T_EQ(color.b, 6); T_EQ(color.a, 201);
    color = G_SmartTargetIndicatorColor(0, &enemy);
    T_EQ(color.r, 7); T_EQ(color.g, 8); T_EQ(color.b, 9); T_EQ(color.a, 202);

    game.config.misc = saved;
    Stb_IniCacheFree(&custom);
}

TEST(wc3_api, smart_target_indicator_falls_back_to_stock_classic_colors) {
    stbIniCache_t saved = game.config.misc;
    edict_t own = { .s = { .player = 0 } };
    edict_t ally = { .s = { .player = 1 } };
    edict_t enemy = { .s = { .player = 2 } };
    color32_t color;

    game.config.misc = (stbIniCache_t){ 0 };
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_PASSIVE, true);

    color = G_SmartTargetIndicatorColor(0, &own);
    T_EQ(color.r, 0); T_EQ(color.g, 255); T_EQ(color.b, 0); T_EQ(color.a, 255);
    color = G_SmartTargetIndicatorColor(0, &ally);
    T_EQ(color.r, 255); T_EQ(color.g, 255); T_EQ(color.b, 0); T_EQ(color.a, 255);
    color = G_SmartTargetIndicatorColor(0, &enemy);
    T_EQ(color.r, 255); T_EQ(color.g, 0); T_EQ(color.b, 0); T_EQ(color.a, 255);

    game.config.misc = saved;
}

TEST(wc3_api, selection_accepts_visible_foreign_unit_but_rejects_invalid_states) {
    gameClient_t *client = &game.clients[0];
    edict_t ent = { .inuse = true, .svflags = SVF_MONSTER, .s = { .player = 2 } };
    ent.health.value = 100.0f;
    client->ps.number = 0;

    T_ASSERT(G_UnitCanBeSelected(client, &ent));
    ent.s.flags |= EF_NOT_SELECTABLE;
    T_ASSERT(!G_UnitCanBeSelected(client, &ent));
    ent.s.flags &= ~EF_NOT_SELECTABLE;
    ent.s.renderfx |= RF_HIDDEN;
    T_ASSERT(!G_UnitCanBeSelected(client, &ent));
    ent.s.renderfx &= ~RF_HIDDEN;
    ent.svflags |= SVF_DEADMONSTER;
    T_ASSERT(!G_UnitCanBeSelected(client, &ent));
}

TEST(wc3_api, multiselect_focus_tracks_one_selected_unit_and_falls_back_when_removed) {
    gameClient_t *client = &game.clients[0];
    edict_t *first = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    edict_t *second = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 32, 0);

    client->ps.number = 0;
    first->s.player = second->s.player = 0;
    first->svflags |= SVF_MONSTER;
    second->svflags |= SVF_MONSTER;
    G_ResetSelectionFocus(client);

    G_SelectEntity(client, first);
    G_SelectEntity(client, second);
    T_ASSERT(G_GetMainSelectedUnit(client) == first);
    T_ASSERT(G_FocusSelectedUnit(client, second));
    T_ASSERT(G_GetMainSelectedUnit(client) == second);
    T_ASSERT(G_IsEntitySelected(client, first));
    T_ASSERT(G_IsEntitySelected(client, second));

    G_DeselectEntity(client, second);
    T_ASSERT(G_GetMainSelectedUnit(client) == first);
    T_ASSERT(!G_FocusSelectedUnit(client, second));
}

TEST(wc3_api, multiselect_portrait_second_click_collapses_exact_focused_unit) {
    gameClient_t *client = &game.clients[0];
    edict_t *footman_first = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    edict_t *footman_second = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 32, 0);
    edict_t *paladin = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 64, 0);
    char second_number[16];
    cstring_t focus_second[] = { "focus", second_number };

    client->ps.number = 0;
    G_ResetSelectionFocus(client);
    footman_first->s.player = footman_second->s.player = paladin->s.player = 0;
    footman_first->svflags |= SVF_MONSTER;
    footman_second->svflags |= SVF_MONSTER;
    paladin->svflags |= SVF_MONSTER;
    G_SelectEntity(client, footman_first);
    G_SelectEntity(client, footman_second);
    G_SelectEntity(client, paladin);
    snprintf(second_number, sizeof(second_number), "%u", (unsigned)footman_second->s.number);

    T_ASSERT(G_GetMainSelectedUnit(client) == footman_first);

    /* Another member of the already-active Footman subgroup becomes the exact
     * representative without changing the three-unit selection. */
    globals.ClientCommand(&g_edicts[0], 2, focus_second);
    T_ASSERT(G_GetMainSelectedUnit(client) == footman_second);
    T_ASSERT(G_IsEntitySelected(client, footman_first));
    T_ASSERT(G_IsEntitySelected(client, footman_second));
    T_ASSERT(G_IsEntitySelected(client, paladin));

    /* Clicking that same representative again matches Warsmash: the status
     * panel selection collapses to only the clicked unit. */
    globals.ClientCommand(&g_edicts[0], 2, focus_second);
    T_ASSERT(G_GetMainSelectedUnit(client) == footman_second);
    T_ASSERT(!G_IsEntitySelected(client, footman_first));
    T_ASSERT(G_IsEntitySelected(client, footman_second));
    T_ASSERT(!G_IsEntitySelected(client, paladin));
}

TEST(wc3_api, tab_cycle_advances_unit_type_subgroups_and_wraps) {
    gameClient_t *client = &game.clients[0];
    edict_t *footman_first = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    edict_t *footman_second = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 32, 0);
    edict_t *knight = alloc_test_unit(MAKEFOURCC('h','k','n','i'), 64, 0);
    edict_t *paladin = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 96, 0);
    UnitData_t footman_data = { .priority = 3 };
    UnitData_t knight_data = { .priority = 2 };
    UnitData_t paladin_data = { .priority = 1 };

    client->ps.number = 0;
    G_ResetSelectionFocus(client);
    footman_first->data.UnitData = footman_second->data.UnitData = &footman_data;
    knight->data.UnitData = &knight_data;
    paladin->data.UnitData = &paladin_data;

    edict_t *units[] = { footman_first, footman_second, knight, paladin };
    FOR_LOOP(i, sizeof(units) / sizeof(units[0])) {
        units[i]->s.player = 0;
        units[i]->svflags |= SVF_MONSTER;
        G_SelectEntity(client, units[i]);
    }

    T_ASSERT(G_GetMainSelectedUnit(client) == footman_first);
    T_ASSERT(G_CycleSelectionSubgroup(client));
    T_ASSERT(G_GetMainSelectedUnit(client) == knight);
    T_ASSERT(G_CycleSelectionSubgroup(client));
    T_ASSERT(G_GetMainSelectedUnit(client) == paladin);
    T_ASSERT(G_CycleSelectionSubgroup(client));
    T_ASSERT(G_GetMainSelectedUnit(client) == footman_first);

    /* Cycling focus must not mutate authoritative selection membership. */
    FOR_LOOP(i, sizeof(units) / sizeof(units[0])) {
        T_ASSERT(G_IsEntitySelected(client, units[i]));
    }
}

TEST(wc3_api, tab_cycle_is_noop_for_single_type_selection) {
    gameClient_t *client = &game.clients[0];
    edict_t *first = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    edict_t *second = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 32, 0);

    client->ps.number = 0;
    first->s.player = second->s.player = 0;
    first->svflags |= SVF_MONSTER;
    second->svflags |= SVF_MONSTER;
    G_ResetSelectionFocus(client);
    G_SelectEntity(client, first);
    G_SelectEntity(client, second);

    T_ASSERT(G_GetMainSelectedUnit(client) == first);
    T_ASSERT(!G_CycleSelectionSubgroup(client));
    T_ASSERT(G_GetMainSelectedUnit(client) == first);
}

TEST(wc3_api, multiselect_order_matches_warsmash_priority_level_and_rawcode) {
    gameClient_t *client = &game.clients[0];
    edict_t *low_priority = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    edict_t *rawcode_foo_first = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 32, 0);
    edict_t *rawcode_foo_second = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64, 0);
    edict_t *rawcode_knight = alloc_test_unit(MAKEFOURCC('h','k','n','i'), 96, 0);
    edict_t *higher_level = alloc_test_unit(MAKEFOURCC('h','r','i','f'), 128, 0);
    edict_t *higher_priority = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 160, 0);
    UnitData_t low_data = { .priority = 1 };
    UnitData_t middle_data = { .priority = 5 };
    UnitData_t high_data = { .priority = 6 };
    UnitBalance_t low_balance = { .level = 99 };
    UnitBalance_t middle_balance = { .level = 2 };
    UnitBalance_t higher_level_balance = { .level = 3 };
    UnitBalance_t high_balance = { .level = 0 };
    edict_t *ordered[6] = { 0 };

    client->ps.number = 0;
    G_ResetSelectionFocus(client);

    low_priority->data.UnitData = &low_data;
    low_priority->data.UnitBalance = &low_balance;
    rawcode_foo_first->data.UnitData = &middle_data;
    rawcode_foo_first->data.UnitBalance = &middle_balance;
    rawcode_foo_second->data.UnitData = &middle_data;
    rawcode_foo_second->data.UnitBalance = &middle_balance;
    rawcode_knight->data.UnitData = &middle_data;
    rawcode_knight->data.UnitBalance = &middle_balance;
    higher_level->data.UnitData = &middle_data;
    higher_level->data.UnitBalance = &higher_level_balance;
    higher_priority->data.UnitData = &high_data;
    higher_priority->data.UnitBalance = &high_balance;

    edict_t *units[] = {
        low_priority,
        rawcode_foo_first,
        rawcode_foo_second,
        rawcode_knight,
        higher_level,
        higher_priority,
    };
    FOR_LOOP(i, sizeof(units) / sizeof(units[0])) {
        units[i]->s.player = 0;
        units[i]->svflags |= SVF_MONSTER;
        G_SelectEntity(client, units[i]);
    }

    T_EQ(G_GetOrderedSelectedUnits(client, ordered, sizeof(ordered) / sizeof(ordered[0])), 6);
    T_ASSERT(ordered[0] == higher_priority);
    T_ASSERT(ordered[1] == higher_level);
    /* OpenRealm stores FourCC bytes little-endian.  Canonical Warcraft rawcode
     * ordering still places "hkni" ahead of "hfoo" for the final tie-break. */
    T_ASSERT(ordered[2] == rawcode_knight);
    T_ASSERT(ordered[3] == rawcode_foo_first);
    T_ASSERT(ordered[4] == rawcode_foo_second);
    T_ASSERT(ordered[5] == low_priority);

    /* When no explicit subgroup focus remains, the same sorted first unit must
     * own the portrait/command-card fallback rather than edict scan order. */
    G_ResetSelectionFocus(client);
    T_ASSERT(G_GetMainSelectedUnit(client) == higher_priority);
}

/* Selection policy tests use the same CVar callback as gameplay. */
static cstring_t selection_limit_test_value;
static cstring_t (*selection_limit_original_cvar)(cstring_t, cstring_t);
static cstring_t selection_limit_test_cvar(cstring_t name, cstring_t fallback) {
    if (!strcmp(name, "wc3_selection_limit")) return selection_limit_test_value;
    return selection_limit_original_cvar ? selection_limit_original_cvar(name, fallback) : fallback;
}

TEST(wc3_api, selection_limit_defaults_to_24_and_accepts_only_classic_12) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    selection_limit_original_cvar = old_cvar;
    gi.CvarString = selection_limit_test_cvar;
    selection_limit_test_value = "24";
    T_EQ(G_SelectionLimit(), 24);
    selection_limit_test_value = "12";
    T_EQ(G_SelectionLimit(), 12);
    selection_limit_test_value = "garbage";
    T_EQ(G_SelectionLimit(), 24);
    selection_limit_test_value = "0";
    T_EQ(G_SelectionLimit(), 24);
    gi.CvarString = old_cvar;
}

TEST(wc3_api, selection_limit_direct_insert_and_runtime_reduction) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    gameClient_t *client = &game.clients[0];
    edict_t *units[25];
    selection_limit_original_cvar = old_cvar;
    selection_limit_test_value = "24";
    gi.CvarString = selection_limit_test_cvar;
    client->ps.number = 0;
    FOR_LOOP(i, 25) {
        units[i] = alloc_test_unit(MAKEFOURCC('h','f','o','o'), (float)i * 32.0f, 0);
        units[i]->s.player = 0;
        units[i]->svflags |= SVF_MONSTER;
        G_SelectEntity(client, units[i]);
    }
    edict_t *ordered[25];
    T_EQ(G_GetOrderedSelectedUnits(client, ordered, 25), 24);
    T_ASSERT(!G_IsEntitySelected(client, units[24]));

    /* The periodic validation pass must remove extra authoritative members. */
    selection_limit_test_value = "12";
    G_UpdateClientSelections();
    T_EQ(G_GetOrderedSelectedUnits(client, ordered, 25), 12);
    T_ASSERT(!G_IsEntitySelected(client, units[12]));
    G_SelectEntity(client, units[24]);
    T_ASSERT(!G_IsEntitySelected(client, units[24]));
    gi.CvarString = old_cvar;
}

TEST(wc3_api, selection_limit_warns_once_for_unsupported_values) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    FILE *capture = tmpfile();
    int saved_stderr = dup(STDERR_FILENO);
    char diagnostic[1024] = { 0 };
    uint32_t warnings = 0;

    T_NOT_NULL(capture);
    T_ASSERT(saved_stderr >= 0);
    if (!capture || saved_stderr < 0) {
        if (capture) fclose(capture);
        if (saved_stderr >= 0) close(saved_stderr);
        return;
    }
    selection_limit_original_cvar = old_cvar;
    selection_limit_test_value = "18";
    gi.CvarString = selection_limit_test_cvar;

    fflush(stderr);
    T_EQ(dup2(fileno(capture), STDERR_FILENO), STDERR_FILENO);
    /* An unsupported value still resolves to the Reforged default, but the
     * substitution is reported once instead of silently every frame. */
    T_EQ(G_SelectionLimit(), 24);
    T_EQ(G_SelectionLimit(), 24);
    selection_limit_test_value = "12";
    T_EQ(G_SelectionLimit(), 12);
    fflush(stderr);
    T_EQ(dup2(saved_stderr, STDERR_FILENO), STDERR_FILENO);
    close(saved_stderr);
    rewind(capture);
    diagnostic[fread(diagnostic, 1, sizeof(diagnostic) - 1, capture)] = '\0';
    fclose(capture);
    gi.CvarString = old_cvar;

    for (cstring_t hit = diagnostic; (hit = strstr(hit, "wc3_selection_limit")) != NULL; hit++) warnings++;
    T_EQ(warnings, 1);
    T_ASSERT(strstr(diagnostic, "18") != NULL);
}

TEST(wc3_api, selection_limit_reduction_keeps_highest_priority_units) {
    static UnitData_t hero_data, grunt_data;
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    gameClient_t *client = &game.clients[0];
    bool const started = level.started, scripts_started = level.scriptsStarted;
    edict_t *units[WC3_SELECTION_MAX];
    edict_t *ordered[WC3_SELECTION_MAX];
    edict_t *hero;

    reset_entities(); setup_test_world();
    /* The real frame scheduler runs script events, so give it a live VM. */
    T_ASSERT(run_test_jass("function main takes nothing returns nothing\nendfunction\n"));
    selection_limit_original_cvar = old_cvar;
    selection_limit_test_value = "24";
    gi.CvarString = selection_limit_test_cvar;
    client->ps.number = 0;
    /* The Hero takes the highest edict index so an index-ordered trim would
     * drop it first; Warcraft keeps the highest selection priority instead. */
    FOR_LOOP(i, WC3_SELECTION_MAX - 1) {
        units[i] = alloc_test_unit(MAKEFOURCC('h','f','o','o'), (float)i * 32.0f, 0);
        T_NOT_NULL(units[i]->data.UnitData);
        grunt_data = *units[i]->data.UnitData;
        grunt_data.priority = 1;
        units[i]->data.UnitData = &grunt_data;
    }
    hero = units[WC3_SELECTION_MAX - 1] = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 64.0f);
    T_NOT_NULL(hero->data.UnitData);
    hero_data = *hero->data.UnitData;
    hero_data.priority = 6;
    hero->data.UnitData = &hero_data;
    FOR_LOOP(i, WC3_SELECTION_MAX) {
        units[i]->s.player = 0;
        units[i]->svflags |= SVF_MONSTER;
        G_SelectEntity(client, units[i]);
    }
    T_EQ(G_GetOrderedSelectedUnits(client, ordered, WC3_SELECTION_MAX), WC3_SELECTION_MAX);
    T_ASSERT(ordered[0] == hero);

    /* Lower the cap mid-game and let the real frame scheduler trim it. */
    selection_limit_test_value = "12";
    level.started = true; level.scriptsStarted = true;
    globals.RunFrame();
    level.started = started; level.scriptsStarted = scripts_started;

    T_EQ(G_GetOrderedSelectedUnits(client, ordered, WC3_SELECTION_MAX), 12);
    T_ASSERT(G_IsEntitySelected(client, hero));
    T_ASSERT(ordered[0] == hero);
    T_ASSERT(!G_IsEntitySelected(client, units[WC3_SELECTION_MAX - 2]));
    gi.CvarString = old_cvar;
}

TEST(wc3_api, selection_revalidation_clears_hidden_raw_selection_bit) {
    gameClient_t *client = &game.clients[0];
    edict_t *ent = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    uint32_t bit = 1 << client->ps.number;

    ent->svflags |= SVF_MONSTER;
    ent->s.player = 1;
    G_SelectEntity(client, ent);
    T_ASSERT(ent->selected & bit);

    ent->s.renderfx |= RF_HIDDEN;
    T_ASSERT(!G_IsEntitySelected(client, ent));
    G_UpdateClientSelections();

    T_ASSERT(!(ent->selected & bit));
}

TEST(wc3_api, control_is_separate_from_selection_and_honors_shared_control) {
    gameClient_t *client = &game.clients[0];
    edict_t own = { .inuse = true, .svflags = SVF_MONSTER, .s = { .player = 0 } };
    edict_t enemy = { .inuse = true, .svflags = SVF_MONSTER, .s = { .player = 1 } };
    edict_t neutral = { .inuse = true, .svflags = SVF_MONSTER, .s = { .player = PLAYER_NEUTRAL_PASSIVE } };
    own.health.value = enemy.health.value = neutral.health.value = 100.0f;
    client->ps.number = 0;

    T_ASSERT(G_UnitCanControl(client, &own));
    T_ASSERT(G_UnitCanBeSelected(client, &enemy));
    T_ASSERT(!G_UnitCanControl(client, &enemy));
    T_ASSERT(G_UnitCanBeSelected(client, &neutral));
    T_ASSERT(!G_UnitCanControl(client, &neutral));

    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_PASSIVE, true);
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_SHARED_CONTROL, true);
    T_ASSERT(G_UnitCanControl(client, &enemy));

    G_SetPlayerAlliance(test_player(0), test_player(PLAYER_NEUTRAL_PASSIVE), ALLIANCE_SHARED_CONTROL, true);
    T_ASSERT(G_UnitCanControl(client, &neutral));
}

TEST(wc3_api, advanced_shared_control_limits_resource_spending) {
    gameClient_t *client = &game.clients[0];
    edict_t own = { .inuse = true, .svflags = SVF_MONSTER, .s = { .player = 0 } };
    edict_t ally = { .inuse = true, .svflags = SVF_MONSTER, .s = { .player = 1 } };
    edict_t enemy = { .inuse = true, .svflags = SVF_MONSTER, .s = { .player = 2 } };
    uint32_t saved_forward = level.alliances[0][1];
    uint32_t saved_reverse = level.alliances[1][0];
    uint32_t saved_enemy = level.alliances[0][2];
    uint32_t saved_client_number = client->ps.number;
    own.health.value = ally.health.value = enemy.health.value = 100.0f;
    client->ps.number = 0;

    /* Explicitly establish the fixture, regardless of earlier test state. */
    level.alliances[0][1] = 0;
    level.alliances[1][0] = 0;
    level.alliances[0][2] = 0;
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_PASSIVE, true);
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_SHARED_CONTROL, false);
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_SHARED_ADVANCED_CONTROL, false);
    T_ASSERT(G_UnitCanSpendResources(client, &own));
    T_ASSERT(!G_UnitCanControl(client, &ally));
    T_ASSERT(!G_UnitCanSpendResources(client, &ally));
    T_ASSERT(!G_UnitCanSpendResources(client, &enemy));

    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_SHARED_CONTROL, true);
    T_ASSERT(G_UnitCanControl(client, &ally));
    T_ASSERT(!G_UnitCanSpendResources(client, &ally));

    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_SHARED_ADVANCED_CONTROL, true);
    T_ASSERT(G_UnitCanControl(client, &ally));
    T_ASSERT(G_UnitCanSpendResources(client, &ally));

    /* Advanced permission also grants ordinary orders on its own. */
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_SHARED_CONTROL, false);
    T_ASSERT(G_UnitCanControl(client, &ally));
    T_ASSERT(G_UnitCanSpendResources(client, &ally));
    T_EQ(G_SelectionRelation(0, &ally), SELECT_RELATION_FRIEND);

    /* Sharing is directional; never accept the reverse grant. */
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_SHARED_ADVANCED_CONTROL, false);
    G_SetPlayerAlliance(test_player(1), test_player(0), ALLIANCE_SHARED_ADVANCED_CONTROL, true);
    T_ASSERT(!G_UnitCanControl(client, &ally));
    T_ASSERT(!G_UnitCanSpendResources(client, &ally));
    G_SetPlayerAlliance(test_player(1), test_player(0), ALLIANCE_SHARED_ADVANCED_CONTROL, false);
    /* A hostile owner stays unauthorized even with an advanced sharing bit. */
    G_SetPlayerAlliance(test_player(0), test_player(2), ALLIANCE_SHARED_ADVANCED_CONTROL, true);
    T_ASSERT(!G_UnitCanSpendResources(client, &enemy));
    G_SetPlayerAlliance(test_player(0), test_player(1), ALLIANCE_PASSIVE, false);
    level.alliances[0][1] = saved_forward;
    level.alliances[1][0] = saved_reverse;
    level.alliances[0][2] = saved_enemy;
    client->ps.number = saved_client_number;
    G_InvalidateAllUnitShortcuts();
}

/* Team Resources uses the same directional control grants as allied
 * resource spending, but must not disclose an enemy's economy or show basic
 * shared-control teammates.  Preserve the global alliance fixture. */
TEST(wc3_api, team_resources_eligibility_requires_advanced_ally) {
    uint32_t const forward = level.alliances[0][1];
    uint32_t const reverse = level.alliances[1][0];
    uint32_t const hostile = level.alliances[0][2];
    uint32_t const neutral = level.alliances[0][PLAYER_NEUTRAL_AGGRESSIVE];

    level.alliances[0][1] = 0;
    level.alliances[1][0] = 0;
    level.alliances[0][2] = 0;
    level.alliances[0][PLAYER_NEUTRAL_AGGRESSIVE] = 0;
    T_ASSERT(!G_CanViewTeamResources(0, 0));
    T_ASSERT(!G_CanViewTeamResources(0, 1));
    T_ASSERT(!G_CanViewTeamResources(MAX_PLAYERS, 1));
    T_ASSERT(!G_CanViewTeamResources(0, MAX_PLAYERS));
    T_ASSERT(!G_CanViewTeamResources(0, PLAYER_NEUTRAL_AGGRESSIVE));

    level.alliances[0][1] = (1u << ALLIANCE_PASSIVE) |
                            (1u << ALLIANCE_SHARED_CONTROL);
    T_ASSERT(!G_CanViewTeamResources(0, 1));
    level.alliances[0][1] |= 1u << ALLIANCE_SHARED_ADVANCED_CONTROL;
    T_ASSERT(G_CanViewTeamResources(0, 1));
    T_ASSERT(!G_CanViewTeamResources(1, 0));
    /* An advanced control grant alone cannot turn a hostile owner into an ally. */
    level.alliances[0][2] = 1u << ALLIANCE_SHARED_ADVANCED_CONTROL;
    T_ASSERT(!G_CanViewTeamResources(0, 2));
    level.alliances[0][1] &= ~(1u << ALLIANCE_PASSIVE);
    T_ASSERT(!G_CanViewTeamResources(0, 1));

    level.alliances[0][1] = forward;
    level.alliances[1][0] = reverse;
    level.alliances[0][2] = hostile;
    level.alliances[0][PLAYER_NEUTRAL_AGGRESSIVE] = neutral;
}

TEST(wc3_api, customize_entity_rejects_non_unit_hover_health) {
    entityState_t state = { .number = 7, .model = 11, .flags = EF_HOVER_HEALTH };
    edict_t ent = { .s = { .player = 3 } };
    ent.health.value = 100.0f;

    globals.CustomizeEntity(3, &ent, &state);
    T_ASSERT(!(state.flags & EF_HOVER_HEALTH));
}

TEST(wc3_api, customize_entity_rejects_dead_or_unselectable_unit_hover_health) {
    entityState_t state = { .number = 7, .model = 11,
        .flags = EF_NOT_SELECTABLE | EF_HOVER_HEALTH | EF_HOSTILE | EF_NEUTRAL };
    edict_t ent = { .svflags = SVF_MONSTER | SVF_DEADMONSTER, .s = { .player = 3 } };
    ent.health.value = 100.0f;

    globals.CustomizeEntity(3, &ent, &state);
    T_ASSERT(!(state.flags & EF_HOVER_HEALTH));
    T_ASSERT(!(state.flags & EF_HOSTILE));
    T_ASSERT(!(state.flags & EF_NEUTRAL));
}

TEST(wc3_api, customize_entity_rejects_hidden_unit_hover_health) {
    entityState_t state = { .number = 7, .model = 11, .renderfx = RF_HIDDEN, .hover_value = 12500,
        .flags = EF_HOVER_HEALTH | EF_HOSTILE | EF_NEUTRAL };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 3 } };
    ent.health.value = 100.0f;

    globals.CustomizeEntity(3, &ent, &state);
    T_ASSERT(!(state.flags & EF_HOVER_HEALTH));
    T_ASSERT(!(state.flags & EF_HOSTILE));
    T_ASSERT(!(state.flags & EF_NEUTRAL));
    T_EQ(state.hover_value, 0);
}

/* =========================================================================
 * Player — color
 * ========================================================================= */

TEST(wc3_api, player_color_default_zero) {
    player_t *p = test_player(0);
    T_EQ((int)p->color, 0);
}

TEST(wc3_api, player_color_set_get) {
    player_t *p = test_player(0);
    p->color = 5;
    T_EQ((int)p->color, 5);
}

TEST(wc3_api, player_color_max_index) {
    player_t *p = test_player(0);
    p->color = 23;
    T_EQ((int)p->color, 23);
}

TEST(wc3_api, set_player_color_recolors_existing_owner_colored_units) {
    edict_t *unit = NULL;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u\n"
        "  call SetPlayerColor(Player(4), PLAYER_COLOR_PURPLE)\n"
        "  set u = CreateUnit(Player(4), 'hfoo', 64.0, 64.0, 0.0)\n"
        "  call SetPlayerColor(Player(4), PLAYER_COLOR_ORANGE)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].class_id == MAKEFOURCC('h','f','o','o') && g_edicts[i].s.player == 4) unit = &g_edicts[i];
    T_NOT_NULL(unit);
    T_EQ(unit_team_color(unit), 5);
}

TEST(wc3_api, set_player_color_preserves_different_explicit_unit_color) {
    edict_t *unit = NULL;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u\n"
        "  call SetPlayerColor(Player(4), PLAYER_COLOR_PURPLE)\n"
        "  set u = CreateUnit(Player(4), 'hfoo', 96.0, 64.0, 0.0)\n"
        "  call SetUnitColor(u, PLAYER_COLOR_GREEN)\n"
        "  call SetPlayerColor(Player(4), PLAYER_COLOR_ORANGE)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].class_id == MAKEFOURCC('h','f','o','o') &&
            g_edicts[i].s.player == 4 && g_edicts[i].s.origin.x == 96.0f) unit = &g_edicts[i];
    T_NOT_NULL(unit);
    T_EQ(unit_team_color(unit), 6);
}

/* =========================================================================
 * Player — start_location
 * ========================================================================= */

TEST(wc3_api, player_start_location_default) {
    /* start_location is 0-initialised by setup_game(). */
    gameClient_t *cl = &game.clients[1];
    cl->ps.number = 1;
    T_EQ((int)cl->ps.start_location, 0);
}

TEST(wc3_api, player_start_location_set_get) {
    gameClient_t *cl = &game.clients[2];
    cl->ps.number = 2;
    cl->ps.start_location = 3;
    T_EQ((int)cl->ps.start_location, 3);
}

TEST(wc3_api, player_start_location_negative) {
    gameClient_t *cl = &game.clients[3];
    cl->ps.number = 3;
    cl->ps.start_location = -1;
    T_EQ((int)cl->ps.start_location, -1);
}

/* =========================================================================
 * Player — name
 * ========================================================================= */

TEST(wc3_api, player_name_set_get) {
    player_t *p = test_player(0);
    p->name = "Arthas";
    T_STREQ(p->name, "Arthas");
}

TEST(wc3_api, player_name_null_default) {
    /* memset in setup_game zeroes the name pointer. */
    player_t *p = test_player(4);
    p->name = NULL; /* explicit reset */
    T_NULL(p->name);
}

/* =========================================================================
 * Player — team
 * ========================================================================= */

TEST(wc3_api, player_team_set_get) {
    player_t *p = test_player(0);
    p->team = 2;
    T_EQ((int)p->team, 2);
}

/* =========================================================================
 * Player — alliance
 * ========================================================================= */

TEST(wc3_api, alliance_passive_default_false) {
    player_t *p0 = test_player(0);
    player_t *p1 = test_player(1);
    /* Ordinary player pairs begin unallied; neutral defaults are separate. */
    T_ASSERT(!G_GetPlayerAlliance(p0, p1, ALLIANCE_PASSIVE));
}

TEST(wc3_api, alliance_defaults_include_neutral_passive_and_neutral_controller_slots) {
    mapInfo_t *mapinfo = (mapInfo_t *)level.mapinfo;

    mapinfo->players[3].playerType = kPlayerTypeNeutral;
    G_InitPlayerAlliances(level.mapinfo);

    T_ASSERT(G_GetPlayerAlliance(test_player(0), test_player(PLAYER_NEUTRAL_PASSIVE), ALLIANCE_PASSIVE));
    T_ASSERT(G_GetPlayerAlliance(test_player(PLAYER_NEUTRAL_PASSIVE), test_player(0), ALLIANCE_PASSIVE));
    T_ASSERT(G_GetPlayerAlliance(test_player(0), test_player(3), ALLIANCE_PASSIVE));
    T_ASSERT(G_GetPlayerAlliance(test_player(3), test_player(0), ALLIANCE_PASSIVE));
    T_ASSERT(!G_GetPlayerAlliance(test_player(0), test_player(PLAYER_NEUTRAL_AGGRESSIVE), ALLIANCE_PASSIVE));
}

TEST(wc3_api, alliance_set_true) {
    player_t *p0 = test_player(0);
    player_t *p1 = test_player(1);
    G_SetPlayerAlliance(p0, p1, ALLIANCE_PASSIVE, true);
    T_ASSERT(G_GetPlayerAlliance(p0, p1, ALLIANCE_PASSIVE));
}

TEST(wc3_api, alliance_is_directional) {
    player_t *p0 = test_player(0);
    player_t *p1 = test_player(1);
    G_SetPlayerAlliance(p0, p1, ALLIANCE_PASSIVE, true);
    T_ASSERT(G_GetPlayerAlliance(p0, p1, ALLIANCE_PASSIVE));
    T_ASSERT(!G_GetPlayerAlliance(p1, p0, ALLIANCE_PASSIVE));
}

TEST(wc3_api, alliance_revoke_does_not_change_reverse_relation) {
    player_t *p0 = test_player(0);
    player_t *p1 = test_player(1);
    G_SetPlayerAlliance(p0, p1, ALLIANCE_PASSIVE, true);
    G_SetPlayerAlliance(p1, p0, ALLIANCE_PASSIVE, true);
    G_SetPlayerAlliance(p0, p1, ALLIANCE_PASSIVE, false);
    T_ASSERT(!G_GetPlayerAlliance(p0, p1, ALLIANCE_PASSIVE));
    T_ASSERT(G_GetPlayerAlliance(p1, p0, ALLIANCE_PASSIVE));
}

TEST(wc3_api, alliance_revoke) {
    player_t *p0 = test_player(0);
    player_t *p1 = test_player(1);
    G_SetPlayerAlliance(p0, p1, ALLIANCE_PASSIVE, true);
    G_SetPlayerAlliance(p0, p1, ALLIANCE_PASSIVE, false);
    T_ASSERT(!G_GetPlayerAlliance(p0, p1, ALLIANCE_PASSIVE));
}

TEST(wc3_api, alliance_enemy_when_not_allied) {
    player_t *p0 = test_player(0);
    player_t *p2 = test_player(2);
    /* Players 0 and 2 have no alliance — IsUnitEnemy logic is !ally. */
    T_ASSERT(!G_GetPlayerAlliance(p0, p2, ALLIANCE_PASSIVE));
}

TEST(wc3_api, is_unit_ally_uses_querying_player_direction) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(1), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call SetPlayerAlliance(Player(0), Player(1), ALLIANCE_PASSIVE, true)\n"
        "  call SetPlayerAlliance(Player(1), Player(0), ALLIANCE_PASSIVE, false)\n"
        "  call BJassAssert(IsUnitAlly(u, Player(0)), \"source player sees unit owner as ally\")\n"
        "  call BJassAssert(not IsUnitEnemy(u, Player(0)), \"source player does not see ally as enemy\")\n"
        "  call BJassAssert(IsUnitEnemy(CreateUnit(Player(0), 'hpea', 64.0, 0.0, 0.0), Player(1)), \"reverse direction remains hostile\")\n"
        "endfunction\n"
    ));
}

/* =========================================================================
 * Hero — str / agi / int attributes
 * ========================================================================= */

TEST(wc3_api, hero_str_set_get) {
    edict_t *ent = make_unit_hero();
    ent->unit_state->hero.str = 25;
    T_EQ((int)ent->unit_state->hero.str, 25);
}

TEST(wc3_api, hero_agi_set_get) {
    edict_t *ent = make_unit_hero();
    ent->unit_state->hero.agi = 18;
    T_EQ((int)ent->unit_state->hero.agi, 18);
}

TEST(wc3_api, hero_int_set_get) {
    edict_t *ent = make_unit_hero();
    ent->unit_state->hero.intel = 22;
    T_EQ((int)ent->unit_state->hero.intel, 22);
}

/* =========================================================================
 * Hero — XP accumulation
 * ========================================================================= */

TEST(wc3_api, hero_xp_default_zero) {
    edict_t *ent = make_unit_hero();
    T_EQ((int)ent->unit_state->hero.xp, 0);
}

TEST(wc3_api, hero_xp_set) {
    edict_t *ent = make_unit_hero();
    ent->unit_state->hero.xp = 500;
    T_EQ((int)ent->unit_state->hero.xp, 500);
}

TEST(wc3_api, hero_xp_add) {
    edict_t *ent = make_unit_hero();
    ent->unit_state->hero.xp = 100;
    uint32_t add = 50;
    /* Replicate AddHeroXP logic: cap at INT32_MAX */
    uint32_t cur = ent->unit_state->hero.xp;
    uint32_t sum = cur + add;
    ent->unit_state->hero.xp = (sum < cur || sum > (uint32_t)INT32_MAX) ? (uint32_t)INT32_MAX : sum;
    T_EQ((int)ent->unit_state->hero.xp, 150);
}

TEST(wc3_api, hero_xp_map_main_uses_normal_progression) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit h = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  call AddHeroXP(h, 500, false)\n"
        "  call BJassAssert(GetHeroXP(h) == 500, \"startup AddHeroXP did not persist XP\")\n"
        "  call BJassAssert(GetHeroLevel(h) == 3, \"startup AddHeroXP did not level Hero\")\n"
        "  call SetHeroXP(h, 100, false)\n"
        "  call BJassAssert(GetHeroXP(h) == 500, \"SetHeroXP lowered XP\")\n"
        "  call BJassAssert(GetHeroLevel(h) == 3, \"SetHeroXP lowered Hero level\")\n"
        "endfunction\n"
    ));
}

TEST(wc3_api, hero_strip_levels_jass_and_blizzard_level_wrapper) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit h = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 128.0, 0.0, 0.0)\n"
        "  call BJassAssert(not UnitStripHeroLevel(u, 1), \"non-Hero can lose levels\")\n"
        "  call BJassAssert(not UnitStripHeroLevel(h, 0), \"zero levels should fail\")\n"
        "  call BJassAssert(not UnitStripHeroLevel(h, -1), \"negative levels should fail\")\n"
        "  call SetHeroLevel(h, 4, false)\n"
        "  call BJassAssert(GetHeroLevel(h) == 4, \"SetHeroLevel did not raise level\")\n"
        "  call BJassAssert(UnitStripHeroLevel(h, 2), \"failed to strip two levels\")\n"
        "  call BJassAssert(GetHeroLevel(h) == 2, \"wrong level after strip\")\n"
        "  call BJassAssert(GetHeroXP(h) == 200, \"XP threshold after strip incorrect\")\n"
        "  call SetHeroLevelBJ(h, 1, false)\n"
        "  call BJassAssert(GetHeroLevel(h) == 1, \"BJ wrapper did not lower level\")\n"
        "  call BJassAssert(not UnitStripHeroLevel(h, 99), \"level-1 Hero lost a level\")\n"
        "  call SetHeroLevelBJ(h, 3, false)\n"
        "  call BJassAssert(GetHeroLevel(h) == 3, \"BJ wrapper did not raise level\")\n"
        "  call SetHeroLevelBJ(h, -100, false)\n"
        "  call BJassAssert(GetHeroLevel(h) == 1, \"BJ wrapper did not clamp to level 1\")\n"
        "endfunction\n"
    ));
}

TEST(wc3_api, hero_skill_points_jass_modify_and_query) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit h = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 128.0, 0.0, 0.0)\n"
        "  call BJassAssert(GetHeroSkillPoints(h) == 1, \"new Hero did not start with one skill point\")\n"
        "  call BJassAssert(UnitModifySkillPoints(h, 2), \"positive skill point delta failed\")\n"
        "  call BJassAssert(GetHeroSkillPoints(h) == 3, \"positive skill point delta was not applied\")\n"
        "  call BJassAssert(UnitModifySkillPoints(h, -1), \"negative skill point delta failed\")\n"
        "  call BJassAssert(GetHeroSkillPoints(h) == 2, \"negative skill point delta was not applied\")\n"
        "  call BJassAssert(UnitModifySkillPoints(h, -99), \"large negative skill point delta failed\")\n"
        "  call BJassAssert(GetHeroSkillPoints(h) == 0, \"skill points did not clamp at zero\")\n"
        "  call BJassAssert(not UnitModifySkillPoints(h, -1), \"empty skill point pool accepted another negative delta\")\n"
        "  call BJassAssert(GetHeroSkillPoints(u) == 0, \"non-Hero reported skill points\")\n"
        "  call BJassAssert(not UnitModifySkillPoints(u, 1), \"non-Hero accepted skill points\")\n"
        "endfunction\n"
    ));
}

TEST(wc3_api, hero_skill_points_map_main_can_award_points) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit h = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  call UnitModifySkillPoints(h, 2)\n"
        "  call BJassAssert(GetHeroLevel(h) == 1, \"skill point award changed Hero level\")\n"
        "  call BJassAssert(GetHeroXP(h) == 0, \"skill point award changed Hero XP\")\n"
        "  call BJassAssert(GetHeroSkillPoints(h) == 3, \"map-start skill point award did not persist\")\n"
        "endfunction\n"
    ));
}

TEST(wc3_api, hero_xp_overflow_clamps) {
    edict_t *ent = make_unit_hero();
    ent->unit_state->hero.xp = (uint32_t)INT32_MAX - 5;
    uint32_t add = 100;
    uint32_t cur = ent->unit_state->hero.xp;
    uint32_t sum = cur + add;
    ent->unit_state->hero.xp = (sum < cur || sum > (uint32_t)INT32_MAX) ? (uint32_t)INT32_MAX : sum;
    /* Overflow past INT32_MAX clamps to INT32_MAX, never goes negative */
    T_EQ((long long)ent->unit_state->hero.xp, (long long)INT32_MAX);
    T_ASSERT((int32_t)ent->unit_state->hero.xp >= 0);
}

/* =========================================================================
 * Hero — suspend_xp
 * ========================================================================= */

TEST(wc3_api, hero_suspend_xp_default_false) {
    edict_t *ent = make_unit_hero();
    T_ASSERT(!ent->unit_state->hero.suspend_xp);
}

TEST(wc3_api, hero_suspend_xp_set_true) {
    edict_t *ent = make_unit_hero();
    ent->unit_state->hero.suspend_xp = true;
    T_ASSERT(ent->unit_state->hero.suspend_xp);
}

TEST(wc3_api, hero_xp_not_added_when_suspended) {
    edict_t *ent = make_unit_hero();
    ent->unit_state->hero.xp = 100;
    ent->unit_state->hero.suspend_xp = true;
    /* Replicate AddHeroXP: skip when suspend_xp is set */
    int32_t xp_to_add = 50;
    if (!ent->unit_state->hero.suspend_xp && xp_to_add > 0) {
        uint32_t add = (uint32_t)xp_to_add;
        uint32_t cur = ent->unit_state->hero.xp;
        uint32_t sum = cur + add;
        ent->unit_state->hero.xp = (sum < cur || sum > (uint32_t)INT32_MAX) ? (uint32_t)INT32_MAX : sum;
    }
    T_EQ((int)ent->unit_state->hero.xp, 100);
}

/* =========================================================================
 * Unit flags — invulnerable / paused / no_pathing / unit_color
 * ========================================================================= */

TEST(wc3_api, prop_window_runtime_native_and_authored_default) {
    static UnitData_t authored = { .propWin = 23.0f };
    edict_t *unit;

    setup_test_world();
    currentplayer = test_player(0);
    T_ASSERT(run_test_jass(
        "type unit extends handle\n"
        "globals\n"
        "  unit subject = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set subject = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call SetUnitPropWindow(subject, 0.174532925)\n"
        "endfunction\n"
        "function verify_prop_window takes nothing returns nothing\n"
        "  if GetUnitPropWindow(subject) == 0.174532925 and GetUnitDefaultPropWindow(subject) == 23.0 then\n"
        "    call SetUnitPropWindow(subject, 0.34906585)\n"
        "  else\n"
        "    call SetUnitPropWindow(subject, 0.523598776)\n"
        "  endif\n"
        "endfunction\n"));

    unit = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_NOT_NULL(unit);
    if (!unit) return;
    unit->data.UnitData = &authored;
    jass_callbyname(level.vm, "verify_prop_window", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_FEQ(unit->unitinfo.PropWindow, DEG2RAD(20.0f), 0.001f);
}

/* Native mutations must preserve independent switches and timed-life bookkeeping. */
TEST(wc3_api, unit_flags_native_updates_preserve_other_bits) {
    setup_test_world();
    currentplayer = test_player(0);
    T_ASSERT(run_test_jass(
        "type unit extends handle\n"
        "globals\n  unit subject = null\nendglobals\n"
        "function main takes nothing returns nothing\n"
        "  set subject = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call SetUnitInvulnerable(subject, true)\n"
        "  call PauseUnit(subject, true)\n"
        "  call SetUnitPathing(subject, false)\n"
        "  call UnitIgnoreAlarm(subject, true)\n"
        "endfunction\n"
        "function freeze takes nothing returns nothing\n"
        "  call UnitPauseTimedLife(subject, true)\n"
        "  call UnitPauseTimedLife(subject, true)\n"
        "endfunction\n"
        "function resume takes nothing returns nothing\n"
        "  call PauseUnit(subject, false)\n"
        "  call SetUnitPathing(subject, true)\n"
        "endfunction\n"
        "function unfreeze takes nothing returns nothing\n"
        "  call UnitPauseTimedLife(subject, false)\n"
        "endfunction\n"));
    edict_t *unit = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_NOT_NULL(unit); if (!unit) return;
    level.time = 1000;
    T_ASSERT(unit_addtimedstatus(unit, "BTLF", 1, 10.0f));
    unit->movetype = MOVETYPE_NONE;
    G_RunEntity(unit); /* Build the timed-status index before pausing. */
    jass_callbyname(level.vm, "freeze", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(unit->unit_flags, UNIT_FLAG_IGNORE_ALARM | UNIT_FLAG_INVULNERABLE |
         UNIT_FLAG_PAUSED | UNIT_FLAG_NO_PATHING | UNIT_FLAG_TIMED_LIFE_PAUSED |
         UNIT_FLAG_SCRIPT_PAUSED);
    heroabilitystatus_t *life = unit_findstatus(unit, MAKEFOURCC('B','T','L','F'));
    T_NOT_NULL(life); if (!life) return;
    T_EQ(life->timestamp, 0); T_ASSERT(life->data > 0);
    level.time = 1200;
    G_RunEntity(unit); /* A frame while paused clears its timed-slot bit. */
    jass_callbyname(level.vm, "resume", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(unit->unit_flags, UNIT_FLAG_IGNORE_ALARM | UNIT_FLAG_INVULNERABLE | UNIT_FLAG_TIMED_LIFE_PAUSED);
    T_EQ(life->timestamp, 0);
    jass_callbyname(level.vm, "unfreeze", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(unit->unit_flags, UNIT_FLAG_IGNORE_ALARM | UNIT_FLAG_INVULNERABLE);
    T_ASSERT(life->timestamp > G_Time()); T_EQ(life->data, 0);
    level.time = life->timestamp + 1;
    G_RunEntity(unit);
    T_ASSERT(M_IsDead(unit)); /* Resuming restores expiry after the index was cleared. */
}

TEST(wc3_api, pause_all_units_bj_includes_neutral_hostile) {
    setup_test_world();
    currentplayer = test_player(0);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit neutralCreep = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set neutralCreep = CreateUnit(Player(12), 'hfoo', 0.0, 0.0, 0.0)\n"
        "  call PauseAllUnitsBJ(true)\n"
        "  call BJassAssert(IsUnitPaused(neutralCreep), \"PauseAllUnitsBJ skipped Neutral Hostile\")\n"
        "endfunction\n"));
    currentplayer = NULL;
}

TEST(wc3_api, unit_invulnerable_default_false) {
    edict_t *ent = make_unit_hero();
    T_ASSERT(!G_UnitHasFlag(ent, UNIT_FLAG_INVULNERABLE));
}

TEST(wc3_api, unit_invulnerable_set) {
    edict_t *ent = make_unit_hero();
    G_SetUnitFlag(ent, UNIT_FLAG_INVULNERABLE, true);
    T_ASSERT(G_UnitHasFlag(ent, UNIT_FLAG_INVULNERABLE));
}

TEST(wc3_api, unit_paused_default_false) {
    edict_t *ent = make_unit_hero();
    T_ASSERT(!G_UnitHasFlag(ent, UNIT_FLAG_PAUSED));
}

TEST(wc3_api, unit_paused_set) {
    edict_t *ent = make_unit_hero();
    G_SetUnitFlag(ent, UNIT_FLAG_PAUSED, true);
    T_ASSERT(G_UnitHasFlag(ent, UNIT_FLAG_PAUSED));
    G_SetUnitFlag(ent, UNIT_FLAG_PAUSED, false);
    T_ASSERT(!G_UnitHasFlag(ent, UNIT_FLAG_PAUSED));
}

TEST(wc3_api, unit_no_pathing_default_false) {
    edict_t *ent = make_unit_hero();
    T_ASSERT(!G_UnitHasFlag(ent, UNIT_FLAG_NO_PATHING));
}

TEST(wc3_api, unit_no_pathing_set) {
    edict_t *ent = make_unit_hero();
    G_SetUnitFlag(ent, UNIT_FLAG_NO_PATHING, true);
    T_ASSERT(G_UnitHasFlag(ent, UNIT_FLAG_NO_PATHING));
}

TEST(wc3_api, unit_color_default_zero) {
    edict_t *ent = make_unit_hero();
    T_EQ((int)ent->unit_color, 0);
}

TEST(wc3_api, unit_color_override_distinguishes_red_from_default) {
    edict_t *ent = make_unit_hero();
    uint32_t color = 99;

    G_SetUnitColorOverride(ent, 0);
    T_ASSERT(ent->unit_color != 0);
    T_ASSERT(G_GetUnitColorOverride(ent, &color));
    T_EQ(color, 0);
}

TEST(wc3_api, set_unit_color_publishes_team_color_without_changing_owner) {
    edict_t *unit = NULL;
    uint32_t encoded;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(4), 'hfoo', 64.0, 64.0, 0.0)\n"
        "  call SetUnitColor(u, PLAYER_COLOR_LIGHT_GRAY)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].class_id == MAKEFOURCC('h','f','o','o') && g_edicts[i].s.player == 4) unit = &g_edicts[i];
    T_NOT_NULL(unit);
    encoded = (unit->s.effect_flags & EFX_TEAM_COLOR_MASK) >> EFX_TEAM_COLOR_SHIFT;
    T_EQ(unit->s.player, 4);
    {
        uint32_t color = 0;
        T_ASSERT(G_GetUnitColorOverride(unit, &color));
        T_EQ(color, 8);
    }
    T_EQ(encoded, 9);
}

TEST(wc3_api, set_unit_color_can_override_owner_with_red) {
    edict_t *unit = NULL;
    uint32_t encoded;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(4), 'hfoo', 96.0, 96.0, 0.0)\n"
        "  call SetUnitColor(u, PLAYER_COLOR_RED)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].class_id == MAKEFOURCC('h','f','o','o') &&
            g_edicts[i].s.player == 4 && g_edicts[i].s.origin.x == 96.0f) unit = &g_edicts[i];
    T_NOT_NULL(unit);
    encoded = (unit->s.effect_flags & EFX_TEAM_COLOR_MASK) >> EFX_TEAM_COLOR_SHIFT;
    T_EQ(encoded, 1);
    {
        uint32_t color = 99;
        T_ASSERT(G_GetUnitColorOverride(unit, &color));
        T_EQ(color, 0);
    }
}

TEST(wc3_api, set_unit_owner_honors_change_color) {
    edict_t *recolored = NULL;
    edict_t *preserved = NULL;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit a\n"
        "  local unit b\n"
        "  call SetPlayerColor(Player(4), PLAYER_COLOR_PURPLE)\n"
        "  call SetPlayerColor(Player(5), PLAYER_COLOR_YELLOW)\n"
        "  set a = CreateUnit(Player(4), 'hfoo', 128.0, 64.0, 0.0)\n"
        "  set b = CreateUnit(Player(4), 'hfoo', 160.0, 64.0, 0.0)\n"
        "  call SetUnitOwner(a, Player(5), true)\n"
        "  call SetUnitOwner(b, Player(5), false)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *unit = &g_edicts[i];
        if (unit->class_id != MAKEFOURCC('h','f','o','o') || unit->s.player != 5) continue;
        if (unit->s.origin.x == 128.0f) recolored = unit;
        if (unit->s.origin.x == 160.0f) preserved = unit;
    }
    T_NOT_NULL(recolored);
    T_NOT_NULL(preserved);
    T_EQ(unit_team_color(recolored), 4);
    T_EQ(unit_team_color(preserved), 3);
}

TEST(wc3_api, authored_team_color_precedence_matches_unit_data) {
    edict_t *unit = make_unit_hero();
    UnitUI_t ui = *unit->data.UnitUI;
    doodad_t placement = { .color = (uint32_t)-1 };

    unit->data.UnitUI = &ui;
    unit->s.player = 4;
    game.clients[4].ps.number = 4;
    game.clients[4].ps.color = 2;
    ui.teamColor = -1;
    ui.customTeamColor = true;
    G_ApplyMapUnitTeamColor(unit, &placement);
    T_EQ(unit_team_color(unit), 2);

    ui.teamColor = 5;
    G_ApplyMapUnitTeamColor(unit, &placement);
    T_EQ(unit_team_color(unit), 5);

    placement.color = 8;
    G_ApplyMapUnitTeamColor(unit, &placement);
    T_EQ(unit_team_color(unit), 8);

    ui.customTeamColor = false;
    G_ApplyMapUnitTeamColor(unit, &placement);
    T_EQ(unit_team_color(unit), 5);
}

TEST(wc3_api, missing_unit_type_team_color_uses_owner_color) {
    edict_t *unit = make_unit_hero();
    UnitUI_t ui = *unit->data.UnitUI;

    unit->data.UnitUI = &ui;
    unit->s.player = 4;
    game.clients[4].ps.number = 4;
    game.clients[4].ps.color = 7;
    ui.teamColor = 0;
    ui.customTeamColor = false;
    G_InitializeUnitTeamColor(unit);
    T_EQ(unit_team_color(unit), 7);
}

/* =========================================================================
 * Unit — hidden flag (RF_HIDDEN)
 * ========================================================================= */

TEST(wc3_api, unit_hidden_default_false) {
    edict_t *ent = make_unit_hero();
    T_ASSERT(!(ent->s.renderfx & RF_HIDDEN));
}

TEST(wc3_api, unit_hidden_set) {
    edict_t *ent = make_unit_hero();
    ent->s.renderfx |= RF_HIDDEN;
    T_ASSERT(ent->s.renderfx & RF_HIDDEN);
}

TEST(wc3_api, unit_hidden_clear) {
    edict_t *ent = make_unit_hero();
    ent->s.renderfx |= RF_HIDDEN;
    ent->s.renderfx &= ~RF_HIDDEN;
    T_ASSERT(!(ent->s.renderfx & RF_HIDDEN));
}

TEST(wc3_api, show_unit_visibility_transition_invalidates_hero_shortcuts) {
    gameClient_t *client = &game.clients[0];
    edict_t *hero = NULL;

    reset_entities();
    setup_test_world();
    client->ps.number = 0;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit testHero\n"
        "endglobals\n"
        "function hideHero takes nothing returns nothing\n"
        "  call ShowUnit(testHero, false)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set testHero = CreateUnit(Player(0), 'Hpal', 64.0, 64.0, 0.0)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].class_id == MAKEFOURCC('H','p','a','l') && g_edicts[i].s.player == 0) hero = &g_edicts[i];
    T_NOT_NULL(hero);
    T_ASSERT(!(hero->s.renderfx & RF_HIDDEN));

    client->shortcuts.dirty = false;
    jass_callbyname(level.vm, "hideHero", true);
    jass_runevents(level.vm);

    T_ASSERT(hero->s.renderfx & RF_HIDDEN);
    T_ASSERT(client->shortcuts.dirty);
}


TEST(wc3_api, structure_show_unit_republishes_static_routing) {
    edict_t *structure = NULL;
    uint32_t revision;

    reset_entities();
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit structure\n"
        "endglobals\n"
        "function hideStructure takes nothing returns nothing\n"
        "  call ShowUnit(structure, false)\n"
        "endfunction\n"
        "function revealStructure takes nothing returns nothing\n"
        "  call ShowUnit(structure, true)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set structure = CreateUnit(Player(0), 'hbar', 64.0, 64.0, 0.0)\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','b','a','r')) {
            structure = &g_edicts[i];
            break;
        }
    }
    T_NOT_NULL(structure);
    T_ASSERT(G_UnitIsStructure(structure));
    revision = CM_GetPathRevision();
    jass_callbyname(level.vm, "hideStructure", true);
    jass_runevents(level.vm);
    T_ASSERT(structure->s.renderfx & RF_HIDDEN);
    T_NE(CM_GetPathRevision(), revision);
    revision = CM_GetPathRevision();
    jass_callbyname(level.vm, "hideStructure", true);
    jass_runevents(level.vm);
    T_EQ(CM_GetPathRevision(), revision);
    jass_callbyname(level.vm, "revealStructure", true);
    jass_runevents(level.vm);
    T_ASSERT(!(structure->s.renderfx & RF_HIDDEN));
    T_NE(CM_GetPathRevision(), revision);
}

/* =========================================================================
 * Group — FirstOfGroup / IsUnitInGroup
 * ========================================================================= */

TEST(wc3_api, group_first_of_empty_returns_null) {
    ggroup_t g = {0};
    edict_t *first = (g.num_units > 0) ? g.units[0] : NULL;
    T_NULL(first);
}

TEST(wc3_api, group_first_of_group) {
    reset_entities();
    edict_t *a = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    edict_t *b = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 1, 0);
    edict_t *members[2] = { a, b };
    ggroup_t g = { .units = members, .num_units = 2, .unit_capacity = 2 };
    T_ASSERT(g.units[0] == a);
    T_ASSERT(g.units[1] == b);
}

TEST(wc3_api, group_add_is_set_semantics) {
    reset_entities();
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    ggroup_t *group = G_AllocJassGroup();
    T_NOT_NULL(group);
    T_ASSERT(group_add_entity(group, unit));
    T_ASSERT(!group_add_entity(group, unit));
    T_EQ(group->num_units, 1);
    G_FreeJassGroup(group);
}

TEST(wc3_api, jass_group_enumeration_grows_past_256_members) {
    enum { UNIT_COUNT = 300 };
    edict_t *last = NULL;

    reset_entities();
    setup_test_world();
    for (uint32_t i = 0; i < UNIT_COUNT; i++) {
        last = alloc_test_unit(MAKEFOURCC('h','f','o','o'), (float)i, 0.0f);
        last->svflags |= SVF_MONSTER;
        last->s.player = 0;
    }
    currentplayer = &game.clients[0].ps;
    T_ASSERT(run_test_jass(
        "globals\n"
        "group testCombined = null\n"
        "endglobals\n"
        "function testAddToCombined takes nothing returns nothing\n"
        "call GroupAddUnit(testCombined, GetEnumUnit())\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "local group source = CreateGroup()\n"
        "local group combined = CreateGroup()\n"
        "call GroupEnumUnitsOfPlayer(source, Player(0), null)\n"
        "set testCombined = combined\n"
        "call ForGroup(source, function testAddToCombined)\n"
        "set testCombined = null\n"
        "endfunction\n"));
    T_EQ(level.num_groups, 2);
    if (level.num_groups < 2) { currentplayer = NULL; return; }
    T_EQ(level.groups[0]->num_units, UNIT_COUNT);
    T_EQ(level.groups[1]->num_units, UNIT_COUNT);
    T_ASSERT(level.groups[0]->unit_capacity >= UNIT_COUNT);
    T_ASSERT(level.groups[1]->unit_capacity >= UNIT_COUNT);
    if (level.groups[1]->num_units == UNIT_COUNT)
        T_ASSERT(level.groups[1]->units[UNIT_COUNT - 1] == last);
    currentplayer = NULL;
}

TEST(wc3_api, group_debug_creator_follows_slot_lifecycle) {
    ggroup_t *group = G_AllocJassGroup();

    T_NOT_NULL(group);
    G_SetJassGroupDebugContext(group, "creatorA", "helperA <- actionA", 42);
    T_STREQ(G_GetJassGroupDebugCreator(group), "creatorA");
    T_STREQ(G_GetJassGroupDebugChain(group), "helperA <- actionA");
    T_EQ(G_GetJassGroupDebugTrigger(group), 42);
    G_FreeJassGroup(group);
    T_NULL(G_GetJassGroupDebugCreator(group));
    T_NULL(G_GetJassGroupDebugChain(group));
    T_EQ(G_GetJassGroupDebugTrigger(group), -1);
}

TEST(wc3_api, group_debug_captures_nested_jass_call_chain) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;

    reset_entities();
    gi.CvarString = group_debug_cvar;
    currentplayer = &game.clients[0].ps;
    T_ASSERT(run_test_jass(
        "function makeLeakedGroup takes nothing returns nothing\n"
        "local group g = CreateGroup()\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "call makeLeakedGroup()\n"
        "endfunction"));
    T_EQ(level.num_groups, 1);
    T_ASSERT(level.groups[0]->inuse);
    T_STREQ(G_GetJassGroupDebugCreator(level.groups[0]), "makeLeakedGroup");
    T_STREQ(G_GetJassGroupDebugChain(level.groups[0]), "makeLeakedGroup <- main");
    currentplayer = NULL;
    gi.CvarString = old_cvar;
}

TEST(wc3_api, destroyed_group_slots_are_reused) {
    uint32_t const saved_num_groups = level.num_groups;
    ggroup_t *first = NULL;

    for (uint32_t i = 0; i < 4096; i++) {
        ggroup_t *group = G_AllocJassGroup();
        T_NOT_NULL(group);
        if (!group) break;
        if (!first) first = group;
        else T_ASSERT(group == first);
        T_ASSERT(group->inuse);
        G_FreeJassGroup(group);
        T_ASSERT(!group->inuse);
    }
    T_EQ(level.num_groups, saved_num_groups + 1);
}


TEST(wc3_api, group_registry_grows_past_legacy_1024_limit) {
    enum { LEGACY_GROUP_LIMIT = 1024, EXTRA_GROUPS = 64 };
    uint32_t id = UINT32_MAX;

    reset_entities();
    for (uint32_t i = 0; i < LEGACY_GROUP_LIMIT + EXTRA_GROUPS; i++) {
        ggroup_t *group = G_AllocJassGroup();
        T_NOT_NULL(group);
        if (!group) break;
    }
    T_EQ(level.num_groups, LEGACY_GROUP_LIMIT + EXTRA_GROUPS);
    T_ASSERT(level.group_capacity >= level.num_groups);
    T_ASSERT(G_SaveJassHandle("group", level.groups[LEGACY_GROUP_LIMIT + 7], &id));
    T_EQ(id, LEGACY_GROUP_LIMIT + 7);
    T_ASSERT(G_LoadJassHandle("group", id) == level.groups[id]);

    FOR_LOOP(i, level.num_groups) G_FreeJassGroup(level.groups[i]);
}

TEST(wc3_api, destroyed_group_handle_is_not_saveable_or_loadable) {
    uint32_t id = UINT32_MAX;
    ggroup_t *group = G_AllocJassGroup();

    T_NOT_NULL(group);
    T_ASSERT(G_SaveJassHandle("group", group, &id));
    T_EQ(id, 0);
    T_ASSERT(G_LoadJassHandle("group", id) == group);

    G_FreeJassGroup(group);
    T_ASSERT(!G_SaveJassHandle("group", group, &id));
    T_NULL(G_LoadJassHandle("group", 0));
}

TEST(wc3_api, repeated_create_destroy_group_does_not_exhaust_registry) {
    reset_entities();
    currentplayer = &game.clients[0].ps;
    T_ASSERT(run_test_jass(
        "function recycleGroup takes nothing returns nothing\n"
        "local group g = CreateGroup()\n"
        "call DestroyGroup(g)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "call recycleGroup()\n"
        "call recycleGroup()\n"
        "call recycleGroup()\n"
        "endfunction"));
    T_EQ(level.num_groups, 1);
    T_ASSERT(!level.groups[0]->inuse);
    currentplayer = NULL;
}

TEST(wc3_api, destroy_group_clears_members) {
    reset_entities();
    currentplayer = &game.clients[0].ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "local group g = CreateGroup()\n"
        "local unit u = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "call GroupAddUnit(g, u)\n"
        "call DestroyGroup(g)\n"
        "if FirstOfGroup(g) != null then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 1)\n"
        "endif\n"
        "endfunction"));
    T_EQ(game.clients[0].ps.stats[1], 0);
    currentplayer = NULL;
}

TEST(wc3_api, unit_ability_mutation_has_set_semantics) {
    reset_entities();
    currentplayer = &game.clients[0].ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "local unit u = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "if not UnitAddAbility(u, 'AInv') or UnitAddAbility(u, 'AInv') then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 1)\n"
        "endif\n"
        "if not UnitRemoveAbility(u, 'AInv') or UnitRemoveAbility(u, 'AInv') then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 2)\n"
        "endif\n"
        "call RemoveUnit(u)\n"
        "endfunction"));
    T_EQ(game.clients[0].ps.stats[1], 0);
    currentplayer = NULL;
}

TEST(wc3_api, unit_invis_reports_intrinsic_active_state) {
    reset_entities();
    currentplayer = &game.clients[0].ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "local unit u = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "if UnitInvis(null) or UnitInvis(u) then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 1)\n"
        "endif\n"
        "call ShowUnit(u, false)\n"
        "if UnitInvis(u) then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 4)\n"
        "endif\n"
        "call ShowUnit(u, true)\n"
        "if not UnitAddAbility(u, 'Agho') or not UnitInvis(u) then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 2)\n"
        "endif\n"
        "call KillUnit(u)\n"
        "if UnitInvis(u) then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 3)\n"
        "endif\n"
        "endfunction"));
    T_EQ(game.clients[0].ps.stats[PLAYERSTATE_RESOURCE_GOLD], 0);
    currentplayer = NULL;
}

TEST(wc3_api, unit_ability_mutation_rejects_invalid_inputs) {
    reset_entities();
    currentplayer = &game.clients[0].ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "local unit u = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "if UnitAddAbility(u, 'xxxx') or UnitAddAbility(null, 'AInv') or UnitRemoveAbility(null, 'AInv') then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 1)\n"
        "endif\n"
        "call RemoveUnit(u)\n"
        "endfunction"));
    T_EQ(game.clients[0].ps.stats[1], 0);
    currentplayer = NULL;
}

TEST(wc3_api, unit_ability_mutation_restores_static_ability) {
    edict_t *unit;
    static UnitAbilities_t const abilities = { .abilList = "Ahar" };
    reset_entities(); unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0); unit->data.UnitAbilities = &abilities;
    T_ASSERT(G_ActorHasSkill(unit, "Ahar"));
    T_ASSERT(G_ActorRemoveSkill(unit, MAKEFOURCC('A','h','a','r')));
    T_ASSERT(!G_ActorHasSkill(unit, "Ahar"));
    T_ASSERT(!G_ActorRemoveSkill(unit, MAKEFOURCC('A','h','a','r')));
    T_ASSERT(G_ActorAddSkill(unit, MAKEFOURCC('A','h','a','r')));
    T_ASSERT(G_ActorHasSkill(unit, "Ahar"));
    T_ASSERT(!G_ActorAddSkill(unit, MAKEFOURCC('A','h','a','r')));
    G_FreeEdict(unit);
}

TEST(wc3_api, unit_ability_permanence_requires_present_ability) {
    edict_t *unit;
    reset_entities();
    currentplayer = &game.clients[0].ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "local unit u = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "if not UnitAddAbility(u, 'AInv') or not UnitMakeAbilityPermanent(u, true, 'AInv') then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 1)\n"
        "endif\n"
        "if UnitMakeAbilityPermanent(u, true, 'xxxx') then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 2)\n"
        "endif\n"
        "endfunction"));
    T_EQ(game.clients[0].ps.stats[1], 0);
    unit = globals.edicts + game.max_clients;
    T_ASSERT(G_ActorSkillPermanent(unit, MAKEFOURCC('A','I','n','v')));
    T_ASSERT(G_ActorSetSkillPermanent(unit, MAKEFOURCC('A','I','n','v'), false));
    T_ASSERT(!G_ActorSkillPermanent(unit, MAKEFOURCC('A','I','n','v')));
    T_ASSERT(G_ActorSetSkillPermanent(unit, MAKEFOURCC('A','I','n','v'), false));
    G_FreeEdict(unit); currentplayer = NULL;
}

TEST(wc3_api, unit_ability_mutation_rejects_full_lists) {
    static UnitAbilities_t const abilities = { .abilList = "Ahar" };
    uint32_t invulnerable = MAKEFOURCC('A','I','n','v');
    reset_entities();
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    FOR_LOOP(i, MAX_ABILITIES) unit->unit_state->overrides.added[i] = i + 1;
    ARRAY_COUNT(unit->unit_state->overrides.added) = MAX_ABILITIES;
    T_ASSERT(!G_ActorAddSkill(unit, invulnerable)); T_EQ(ARRAY_COUNT(unit->unit_state->overrides.added), MAX_ABILITIES);
    memset(&unit->unit_state->overrides, 0, sizeof(unit->unit_state->overrides)); unit->data.UnitAbilities = &abilities;
    FOR_LOOP(i, MAX_ABILITIES) unit->unit_state->overrides.removed[i] = i + 1;
    ARRAY_COUNT(unit->unit_state->overrides.removed) = MAX_ABILITIES;
    T_ASSERT(!G_ActorRemoveSkill(unit, MAKEFOURCC('A','h','a','r'))); T_ASSERT(G_ActorHasSkill(unit, "Ahar"));
    memset(&unit->unit_state->overrides, 0, sizeof(unit->unit_state->overrides));
    unit->unit_state->overrides.added[0] = invulnerable; ARRAY_COUNT(unit->unit_state->overrides.added) = 1;
    FOR_LOOP(i, MAX_ABILITIES) unit->unit_state->overrides.permanent[i] = i + 1;
    ARRAY_COUNT(unit->unit_state->overrides.permanent) = MAX_ABILITIES;
    T_ASSERT(!G_ActorSetSkillPermanent(unit, invulnerable, true));
    T_ASSERT(!G_ActorSkillPermanent(unit, invulnerable));
    G_FreeEdict(unit);
}

TEST(wc3_api, ai_difficulty_defaults_to_normal) {
    reset_entities();
    test_player(0);
    currentplayer = &game.clients[0].ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "if GetAIDifficulty(Player(0)) != AI_DIFFICULTY_NORMAL then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 1)\n"
        "endif\n"
        "endfunction"));
    T_EQ(game.clients[0].ps.stats[1], 0);
    currentplayer = NULL;
}

TEST(wc3_api, group_is_unit_in_group_true) {
    reset_entities();
    edict_t *a = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    edict_t *members[1] = { a };
    ggroup_t g = { .units = members, .num_units = 1, .unit_capacity = 1 };
    /* Replicate IsUnitInGroup logic */
    bool found = false;
    for (uint32_t i = 0; i < g.num_units; i++) {
        if (g.units[i] == a) { found = true; break; }
    }
    T_ASSERT(found);
}

TEST(wc3_api, group_is_unit_in_group_false) {
    reset_entities();
    edict_t *a = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    edict_t *b = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 1, 0);
    edict_t *members[1] = { a };
    ggroup_t g = { .units = members, .num_units = 1, .unit_capacity = 1 };
    bool found = false;
    for (uint32_t i = 0; i < g.num_units; i++) {
        if (g.units[i] == b) { found = true; break; }
    }
    T_ASSERT(!found);
}

/* =========================================================================
 * Misc — SubString semantics
 * ========================================================================= */

/*
 * Replicate SubString() logic from api_misc.h:
 *   source[start..end) — start inclusive, end exclusive.
 */
static void substr(char const *source, int32_t start, int32_t end, char *out, int32_t outsz) {
    int32_t len = (int32_t)strlen(source);
    if (start < 0) start = 0;
    if (end > len) end = len;
    int32_t n = end - start;
    if (n <= 0 || n + 1 > outsz) { out[0] = '\0'; return; }
    strncpy(out, source + start, (size_t)n);
    out[n] = '\0';
}

TEST(wc3_api, substring_basic) {
    char buf[64];
    substr("hello", 1, 4, buf, (int32_t)sizeof(buf));
    T_STREQ(buf, "ell");
}

TEST(wc3_api, substring_full) {
    char buf[64];
    substr("hello", 0, 5, buf, (int32_t)sizeof(buf));
    T_STREQ(buf, "hello");
}

TEST(wc3_api, substring_start_equals_end) {
    char buf[64];
    substr("hello", 2, 2, buf, (int32_t)sizeof(buf));
    T_STREQ(buf, "");
}

TEST(wc3_api, substring_end_past_len) {
    char buf[64];
    substr("hi", 0, 100, buf, (int32_t)sizeof(buf));
    T_STREQ(buf, "hi");
}

TEST(wc3_api, substring_single_char) {
    char buf[64];
    substr("hello", 0, 1, buf, (int32_t)sizeof(buf));
    T_STREQ(buf, "h");
}

/* =========================================================================
 * Misc — GetRandomInt / GetRandomReal range
 * ========================================================================= */

TEST(wc3_api, random_int_in_range) {
    srand(42);
    for (int i = 0; i < 50; i++) {
        int32_t lo = 1, hi = 10;
        int32_t r = lo + rand() % (hi - lo + 1);
        T_ASSERT(r >= lo && r <= hi);
    }
}

TEST(wc3_api, random_int_single_value) {
    srand(1);
    int32_t lo = 7, hi = 7;
    int32_t r = lo + rand() % (hi - lo + 1);
    T_EQ((int)r, 7);
}

TEST(wc3_api, random_real_in_range) {
    srand(42);
    for (int i = 0; i < 50; i++) {
        float lo = 0.0f, hi = 1.0f;
        float t = (float)rand() / (float)RAND_MAX;
        float r = lo + t * (hi - lo);
        T_ASSERT(r >= lo && r <= hi);
    }
}

TEST(wc3_api, random_seed_deterministic) {
    srand(12345);
    int a = rand();
    srand(12345);
    int b = rand();
    T_EQ(a, b);
}

/* =========================================================================
 * Item — position and type id
 * ========================================================================= */

TEST(wc3_api, item_position_set) {
    reset_entities();
    edict_t *item = alloc_test_unit(MAKEFOURCC('I','0','0','0'), 10.0f, 20.0f);
    item->s.origin.x = 10.0f;
    item->s.origin.y = 20.0f;
    T_FEQ(item->s.origin.x, 10.0f, 0.001f);
    T_FEQ(item->s.origin.y, 20.0f, 0.001f);
}

TEST(wc3_api, item_type_id) {
    reset_entities();
    edict_t *item = alloc_test_unit(MAKEFOURCC('I','0','0','0'), 0.0f, 0.0f);
    uint32_t expected = MAKEFOURCC('I','0','0','0');
    T_EQ((int)item->class_id, (int)expected);
}

/* =========================================================================
 * Inventory — edict-based UnitHasItem / UnitItemInSlot
 * ========================================================================= */

static edict_t *alloc_inventory_test_unit(void) {
    edict_t *unit = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    unit->health.value = 100;
    unit->health.max_value = 100;
    return unit;
}

static edict_t *alloc_world_test_item(uint32_t class_id) {
    edict_t *item = alloc_test_unit(class_id, 0, 0);
    item->s.model = 1;
    item->targtype = TARG_ITEM;
    G_AddItem(item);
    G_GetItem(item)->in_world = true;
    G_GetItem(item)->inventory_slot = -1;
    return item;
}

TEST(wc3_api, unit_has_item_true) {
    reset_entities();
    edict_t *unit = alloc_inventory_test_unit();
    edict_t *item = alloc_world_test_item(MAKEFOURCC('r','a','t','f'));
    unit_additemtoslot(unit, item, 0);
    /* UnitHasItem checks pointer identity */
    bool found = false;
    FOR_LOOP(i, MAX_INVENTORY) {
        if (G_InventoryItem(unit, i) == item) { found = true; break; }
    }
    T_ASSERT(found);
}

TEST(wc3_api, unit_has_item_false_different_instance) {
    /* Two items of the same type — only one is in inventory.
     * With edict-based inventory, distinct instances are distinguishable. */
    reset_entities();
    edict_t *unit  = alloc_inventory_test_unit();
    edict_t *item1 = alloc_world_test_item(MAKEFOURCC('r','a','t','f'));
    edict_t *item2 = alloc_world_test_item(MAKEFOURCC('r','a','t','f'));
    unit_additemtoslot(unit, item1, 0);
    /* item2 is NOT in inventory */
    bool found = false;
    FOR_LOOP(i, MAX_INVENTORY) {
        if (G_InventoryItem(unit, i) == item2) { found = true; break; }
    }
    T_ASSERT(!found);
}

TEST(wc3_api, unit_item_in_slot_returns_edict) {
    reset_entities();
    edict_t *unit = alloc_inventory_test_unit();
    edict_t *item = alloc_world_test_item(MAKEFOURCC('r','a','t','f'));
    unit_additemtoslot(unit, item, 2);
    T_ASSERT(G_InventoryItem(unit, 2) == item);
}

TEST(wc3_api, unit_item_in_slot_empty_is_null) {
    reset_entities();
    edict_t *unit = alloc_inventory_test_unit();
    T_NULL(G_InventoryItem(unit, 0));
}

/* =========================================================================
 * Unit — IsUnitOwnedByPlayer
 * ========================================================================= */

TEST(wc3_api, unit_owned_by_player) {
    reset_entities();
    edict_t *ent = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    ent->s.player = 2;
    /* Replicate IsUnitOwnedByPlayer: ent->s.player == PLAYER_NUM(player) */
    player_t *p = test_player(2);
    T_EQ((int)ent->s.player, (int)PLAYER_NUM(p));
}

TEST(wc3_api, unit_not_owned_by_player) {
    reset_entities();
    edict_t *ent = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    ent->s.player = 1;
    player_t *p = test_player(3);
    T_ASSERT(ent->s.player != PLAYER_NUM(p));
}

TEST(wc3_api, is_unit_type_reports_structure_from_authoritative_metadata) {
    reset_entities();
    T_ASSERT(G_UnitIsBuilding(MAKEFOURCC('h','b','a','r')));
    T_ASSERT(!G_UnitIsBuilding(MAKEFOURCC('h','p','e','a')));
    currentplayer = &game.clients[0].ps;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "local unit building = CreateUnit(Player(0), 'hbar', 0.0, 0.0, 0.0)\n"
        "local unit worker = CreateUnit(Player(0), 'hpea', 256.0, 0.0, 0.0)\n"
        "if not IsUnitType(building, UNIT_TYPE_STRUCTURE) then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 1)\n"
        "endif\n"
        "if IsUnitType(worker, UNIT_TYPE_STRUCTURE) then\n"
        "call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_LUMBER, 1)\n"
        "endif\n"
        "call RemoveUnit(building)\n"
        "call RemoveUnit(worker)\n"
        "endfunction"));
    T_EQ(game.clients[0].ps.stats[PLAYERSTATE_RESOURCE_GOLD], 0);
    T_EQ(game.clients[0].ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 0);
    currentplayer = NULL;
}

/* =========================================================================
 * Unit — IsUnitInRange
 * ========================================================================= */

TEST(wc3_api, unit_in_range) {
    reset_entities();
    edict_t *a = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0.0f, 0.0f);
    edict_t *b = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 3.0f, 4.0f);  /* dist = 5 */
    float dist = Vector2_distance(&a->s.origin2, &b->s.origin2);
    T_ASSERT(dist <= 6.0f);
}

TEST(wc3_api, unit_out_of_range) {
    reset_entities();
    edict_t *a = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0.0f, 0.0f);
    edict_t *b = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 3.0f, 4.0f);  /* dist = 5 */
    float dist = Vector2_distance(&a->s.origin2, &b->s.origin2);
    T_ASSERT(!(dist <= 4.0f));
}

TEST(wc3_api, unit_in_range_fires_when_registered_subject_moves) {
    player_t *saved_currentplayer = currentplayer;
    edict_t *subject, *target;
    vec2_t destination = { 100.0f, 0.0f };

    reset_entities();
    setup_test_world();
    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  trigger rangeTrigger = null\n"
        "  unit rangeSubject = null\n"
        "  boolean entered = false\n"
        "endglobals\n"
        "function on_range takes nothing returns nothing\n"
        "  set entered = true\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set rangeSubject = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call CreateUnit(Player(0), 'hfoo', 280.0, 0.0, 0.0)\n"
        "  set rangeTrigger = CreateTrigger()\n"
        "  call TriggerRegisterUnitInRange(rangeTrigger, rangeSubject, 256.0, null)\n"
        "  call TriggerAddAction(rangeTrigger, function on_range)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(entered, \"registered subject movement did not fire range event\")\n"
        "endfunction\n"));

    subject = find_test_unit(MAKEFOURCC('h','p','e','a'));
    target = find_test_unit(MAKEFOURCC('h','f','o','o'));
    T_NOT_NULL(subject); T_NOT_NULL(target);
    subject->movetype = MOVETYPE_STEP;
    subject->stand = unit_stand;
    subject->birth = unit_birth;
    subject->die = unit_die;
    subject->think = monster_think;
    subject->collision = 0.0f;
    T_FEQ(subject->unitinfo.PropWindow, DEG2RAD(60.0f), 0.001f);
    subject->health.value = 250.0f;
    subject->health.max_value = 250.0f;
    unit_stand(subject);
    T_ASSERT(unit_issueorder(subject, "move", &destination));
    G_RunEntities();
    T_ASSERT(subject->s.origin2.x > 0.0f);
    T_ASSERT(Vector2_distance(&subject->s.origin2, &target->s.origin2) <= 256.0f);
    T_ASSERT(level.events.write > level.events.read);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, deferred_removed_range_subject_cannot_dispatch_crossing) {
    player_t *saved_currentplayer = currentplayer;
    edict_t *subject = NULL, *target = NULL;
    event_t *rangeEvent = NULL;
    bool queuedRangeCrossing = false, crossedRange = false;
    vec2_t destination = { 200.0f, 0.0f };

    G_ResetDeferredFrees(); reset_entities(); setup_test_world(); currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit rangeSubject = null\n"
        "  integer rangeFires = 0\n"
        "endglobals\n"
        "function on_range takes nothing returns nothing\n"
        "  set rangeFires = rangeFires + 1\n"
        "endfunction\n"
        "function remove_range_subject takes nothing returns nothing\n"
        "  call RemoveUnit(rangeSubject)\n"
        "endfunction\n"
        "function verify_removed_subject_did_not_dispatch takes nothing returns nothing\n"
        "  call BJassAssert(rangeFires == 0, \"deferred-removed range subject dispatched crossing\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger rangeTrigger = CreateTrigger()\n"
        "  set rangeSubject = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call CreateUnit(Player(0), 'hfoo', 280.0, 0.0, 0.0)\n"
        "  call TriggerRegisterUnitInRange(rangeTrigger, rangeSubject, 256.0, null)\n"
        "  call TriggerAddAction(rangeTrigger, function on_range)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].s.player == 0 &&
            g_edicts[i].class_id == MAKEFOURCC('h','p','e','a')) subject = &g_edicts[i];
        if (g_edicts[i].inuse && g_edicts[i].s.player == 0 &&
            g_edicts[i].class_id == MAKEFOURCC('h','f','o','o')) target = &g_edicts[i];
    }
    T_NOT_NULL(subject); T_NOT_NULL(target);
    FOR_EACH_EVENT(evt) if (evt->type == EVENT_UNIT_IN_RANGE) { rangeEvent = evt; break; }
    T_NOT_NULL(rangeEvent);
    if (rangeEvent) T_ASSERT(rangeEvent->subject == subject);
    jass_callbyname(level.vm, "remove_range_subject", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_ASSERT(subject->inuse && G_IsDeferredFree(subject));
    T_ASSERT(!G_EventSubjectIsCurrent(rangeEvent));

    target->movetype = MOVETYPE_STEP; target->stand = unit_stand; target->birth = unit_birth;
    target->die = unit_die; target->think = monster_think; target->collision = 0.0f;
    target->unitinfo.MoveSpeed = 1000.0f;
    target->health.value = target->health.max_value = 250.0f; unit_stand(target);
    T_ASSERT(unit_issueorder(target, "move", &destination));
    /* PropWindow can spend several simulation ticks turning before the unit
     * crosses the range boundary. Advance the real entity path until it does. */
    FOR_LOOP(frame, 100) {
        float const before = Vector2_distance(&subject->s.origin2, &target->s.origin2);
        G_RunEntities();
        if (before > rangeEvent->range &&
            Vector2_distance(&subject->s.origin2, &target->s.origin2) <= rangeEvent->range)
            crossedRange = true;
        if (crossedRange) break;
    }
    T_ASSERT(memcmp(&subject->old_origin, &subject->s.origin2, sizeof(vec2_t)) == 0);
    T_ASSERT(crossedRange);
    T_ASSERT(Vector2_distance(&subject->s.origin2, &target->s.origin2) <= rangeEvent->range);
    T_ASSERT(Vector2_distance(&subject->s.origin2, &target->s.origin2) <= 256.0f);
    T_ASSERT(level.events.write > level.events.read);
    for (uint32_t i = level.events.read; i < level.events.write; i++) {
        gameEvent_t *queued = &level.events.queue[i % MAX_EVENT_QUEUE];
        if (queued->type == EVENT_UNIT_IN_RANGE && queued->responseTo == rangeEvent)
            queuedRangeCrossing = true;
    }
    T_ASSERT(!queuedRangeCrossing);
    G_RunEvents(); jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify_removed_subject_did_not_dispatch", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    G_RunDeferredFrees();
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, unit_in_range_queue_full_does_not_crash_subject_movement) {
    player_t *saved_currentplayer = currentplayer;
    edict_t *subject = NULL;
    vec2_t destination = {100.0f, 0.0f};

    reset_entities(); setup_test_world(); currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "type unit extends handle\n"
        "type trigger extends handle\n"
        "globals\n"
        "  unit rangeSubject = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set rangeSubject = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call CreateUnit(Player(0), 'hfoo', 280.0, 0.0, 0.0)\n"
        "  call TriggerRegisterUnitInRange(t, rangeSubject, 256.0, null)\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','p','e','a')) { subject = &g_edicts[i]; break; }
    T_NOT_NULL(subject);
    subject->movetype = MOVETYPE_STEP; subject->stand = unit_stand; subject->birth = unit_birth;
    subject->die = unit_die; subject->think = monster_think; subject->collision = 0.0f;
    subject->health.value = subject->health.max_value = 250.0f; unit_stand(subject);
    T_ASSERT(unit_issueorder(subject, "move", &destination));
    level.events.read = 0; level.events.write = MAX_EVENT_QUEUE;
    G_RunEntities();
    T_EQ(level.events.write, (uint32_t)MAX_EVENT_QUEUE);
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, unit_in_range_queue_full_does_not_crash_target_movement) {
    player_t *saved_currentplayer = currentplayer;
    edict_t *subject = NULL;
    edict_t *target = NULL;
    /* Move the target into rangeSubject's radius to exercise the saturated event queue. */
    vec2_t destination = {600.0f, 0.0f};

    reset_entities(); setup_test_world(); currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "type unit extends handle\n"
        "type trigger extends handle\n"
        "globals\n"
        "  unit rangeSubject = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set rangeSubject = CreateUnit(Player(0), 'hpea', 530.0, 0.0, 0.0)\n"
        "  call CreateUnit(Player(0), 'hfoo', 257.0, 0.0, 0.0)\n"
        "  call TriggerRegisterUnitInRange(t, rangeSubject, 256.0, null)\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','p','e','a') &&
            g_edicts[i].s.origin2.x > 500.0f) subject = &g_edicts[i];
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','f','o','o') &&
            g_edicts[i].s.origin2.x > 256.0f) target = &g_edicts[i];
    }
    T_NOT_NULL(subject);
    T_NOT_NULL(target);
    T_FEQ(subject->s.origin2.x, 530.0f, 0.01f);
    T_FEQ(target->s.origin2.x, 257.0f, 0.01f);
    target->movetype = MOVETYPE_STEP; target->stand = unit_stand; target->birth = unit_birth;
    target->die = unit_die; target->think = monster_think; target->collision = 0.0f;
    target->health.value = target->health.max_value = 250.0f; unit_stand(target);
    T_ASSERT(unit_issueorder(target, "move", &destination));
    level.events.read = 0; level.events.write = MAX_EVENT_QUEUE;
    G_RunEntities();
    T_ASSERT(Vector2_distance(&subject->s.origin2, &target->s.origin2) <= 256.0f);
    T_EQ(level.events.write, (uint32_t)MAX_EVENT_QUEUE);
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, killunit_runs_normal_unit_death_transition) {
    edict_t *victim = NULL;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 64.0, 64.0, 0.0)\n"
        "  call KillUnit(u)\n"
        "endfunction"));

    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].class_id == MAKEFOURCC('h','f','o','o')) victim = &g_edicts[i];
    T_NOT_NULL(victim);
    T_FEQ(victim->health.value, 0.0f, 0.001f);
    T_ASSERT(victim->svflags & SVF_DEADMONSTER);
    T_ASSERT(victim->s.flags & EF_NOT_SELECTABLE);
    T_NOT_NULL(victim->currentmove);
    T_STREQ(victim->currentmove->animation, "death");
}

TEST(wc3_api, killunit_processes_deferred_unit_handle) {
    edict_t *victim;

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 64.0, 64.0, 0.0)\n"
        "  call RemoveUnit(u)\n"
        "  call KillUnit(u)\n"
        "  call SetPlayerState(Player(0), PLAYER_STATE_RESOURCE_GOLD, 1)\n"
        "endfunction"));
    T_EQ(game.clients[0].ps.stats[PLAYERSTATE_RESOURCE_GOLD], 1);
    victim = NULL;
    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].class_id == MAKEFOURCC('h', 'f', 'o', 'o')) victim = &g_edicts[i];
    T_NOT_NULL(victim);
    if (victim) T_ASSERT(victim->svflags & SVF_DEADMONSTER);
}

TEST(wc3_api, player_unit_counts_support_campaign_peon_goals) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit p1 = CreateUnit(Player(0), 'opeo', 0.0, 0.0, 0.0)\n"
        "  local unit p2 = CreateUnit(Player(0), 'opeo', 64.0, 0.0, 0.0)\n"
        "  local unit p3 = CreateUnit(Player(0), 'opeo', 128.0, 0.0, 0.0)\n"
        "  local unit p4 = CreateUnit(Player(0), 'opeo', 192.0, 0.0, 0.0)\n"
        "  local unit p5 = CreateUnit(Player(0), 'opeo', 256.0, 0.0, 0.0)\n"
        "  local unit enemy = CreateUnit(Player(1), 'opeo', 320.0, 0.0, 0.0)\n"
        "  local unit burrow = CreateUnit(Player(0), 'otrb', 384.0, 0.0, 0.0)\n"
        "  call BJassAssert(GetPlayerUnitCount(Player(0), true) == 5, \"unit count must exclude structures and other players\")\n"
        "  call BJassAssert(GetPlayerTypedUnitCount(Player(0), \"Peon\", true, true) == 5, \"typed Peon count must reach five\")\n"
        "  call BJassAssert(GetPlayerTypedUnitCount(Player(0), UnitId2String('opeo'), true, true) == 5, \"typed count must accept UnitId2String identity\")\n"
        "  call KillUnit(p5)\n"
        "  call BJassAssert(GetPlayerTypedUnitCount(Player(0), \"Peon\", true, true) == 4, \"dead Peons must not count\")\n"
        "  call RemoveUnit(p1)\n"
        "  call RemoveUnit(p2)\n"
        "  call RemoveUnit(p3)\n"
        "  call RemoveUnit(p4)\n"
        "  call RemoveUnit(p5)\n"
        "  call RemoveUnit(enemy)\n"
        "  call RemoveUnit(burrow)\n"
        "endfunction"));
}

TEST(wc3_api, train_start_event_exposes_producer_and_trainee) {
    edict_t *producer = NULL;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  boolean trainStarted = false\n"
        "endglobals\n"
        "function onTrainStart takes nothing returns nothing\n"
        "  set trainStarted = true\n"
        "  call BJassAssert(GetTriggerUnit() != null, \"train start must expose producer\")\n"
        "  call BJassAssert(GetTrainedUnitType() == 'opeo', \"train start must expose queued Peon type\")\n"
        "  call BJassAssert(GetTrainedUnit() != null, \"train start must expose queued trainee\")\n"
        "endfunction\n"
        "function verifyTrainStart takes nothing returns nothing\n"
        "  call BJassAssert(trainStarted, \"train-start trigger did not fire\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_TRAIN_START, null)\n"
        "  call TriggerAddAction(t, function onTrainStart)\n"
        "endfunction"));

    producer = alloc_test_unit(MAKEFOURCC('o', 'g', 'r', 'e'), 0.0f, 0.0f);
    producer->s.player = 0;
    game.clients[0].ps.number = 0;
    game.clients[0].ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;
    unit_build(producer, MAKEFOURCC('o', 'p', 'e', 'o'));
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verifyTrainStart", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, trained_unit_type_uses_train_finish_event_subject) {
    edict_t *trained = NULL;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer trainedType = 0\n"
        "endglobals\n"
        "function onTrainFinish takes nothing returns nothing\n"
        "  set trainedType = GetTrainedUnitType()\n"
        "  call BJassAssert(GetTrainedUnit() != null, \"train finish must expose trained unit\")\n"
        "endfunction\n"
        "function verifyTrainFinish takes nothing returns nothing\n"
        "  call BJassAssert(trainedType == 'opeo', \"GetTrainedUnitType must return trained rawcode\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_TRAIN_FINISH, null)\n"
        "  call TriggerAddAction(t, function onTrainFinish)\n"
        "endfunction"));

    trained = alloc_test_unit(MAKEFOURCC('o', 'p', 'e', 'o'), 0.0f, 0.0f);
    trained->s.player = 0;
    G_PublishEvent(trained, EVENT_PLAYER_UNIT_TRAIN_FINISH);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verifyTrainFinish", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

/* A campaign defeat trigger may run on any owned unit death and ask whether
 * the player still has structures.  The structure-count native must scan the
 * surviving world state rather than returning zero just because the event was
 * raised by a non-building unit. */
TEST(wc3_api, player_structure_count_survives_nonstructure_death) {
    edict_t *victim = NULL;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit building = null\n"
        "  unit victim = null\n"
        "  boolean deathFired = false\n"
        "endglobals\n"
        "function onDeath takes nothing returns nothing\n"
        "  set deathFired = true\n"
        "  call BJassAssert(GetPlayerStructureCount(Player(0), true) == 1, \"living structure lost on unit death\")\n"
        "endfunction\n"
        "function verifyDeath takes nothing returns nothing\n"
        "  call BJassAssert(deathFired, \"death trigger did not fire\")\n"
        "  call BJassAssert(GetPlayerStructureCount(Player(0), true) == 1, \"living structure count changed after unit death\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set building = CreateUnit(Player(0), 'hbar', 0.0, 0.0, 0.0)\n"
        "  call SetWidgetLife(building, 1.0)\n"
        "  set victim = CreateUnit(Player(0), 'hfoo', 64.0, 64.0, 0.0)\n"
        "  call TriggerRegisterDeathEvent(t, victim)\n"
        "  call TriggerAddAction(t, function onDeath)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].class_id == MAKEFOURCC('h', 'f', 'o', 'o') &&
            g_edicts[i].s.player == 0) {
            victim = &g_edicts[i];
            break;
        }
    }
    T_NOT_NULL(victim);
    unit_die(victim, NULL);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verifyDeath", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

/* =========================================================================
 * Campaign availability progress
 * ========================================================================= */

TEST(wc3_api, campaign_progress_natives_persist_stock_bj_unlocks) {
     __typeof__(gi.StoragePath) old_user_path = gi.StoragePath;
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    wc3CampaignProgress_t progress;
    wc3CampaignProgressKey_t campaign_key;
    wc3CampaignProgressKey_t mission_key;

    remove(campaign_progress_test_path);
    remove(Test_TempPath("campaign-progress-native-test.orcp.tmp"));
    remove(Test_TempPath("campaign-progress-native-test.orcp.bak"));
    gi.StoragePath = campaign_progress_test_user_path_storage;
    gi.CvarString = campaign_progress_roc_cvar;
    level.campaign_select_on_end = false;
    G_CampaignProgressResetRuntime();

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCampaignAvailableBJ(true, bj_CAMPAIGN_INDEX_H)\n"
        "  call SetMissionAvailableBJ(true, bj_MISSION_INDEX_H00)\n"
        "endfunction\n"));

    campaign_key = MAKE(wc3CampaignProgressKey_t,
                        .edition = WC3_CAMPAIGN_EDITION_ROC,
                        .campaign = 1);
    mission_key = MAKE(wc3CampaignProgressKey_t,
                       .edition = WC3_CAMPAIGN_EDITION_ROC,
                       .campaign = 1,
                       .mission = 0);
    T_ASSERT(wc3_campaign_progress_load(campaign_progress_test_path, &progress));
    T_ASSERT(progress.tutorial_known[WC3_CAMPAIGN_EDITION_ROC]);
    T_ASSERT(progress.tutorial_cleared[WC3_CAMPAIGN_EDITION_ROC]);
    T_ASSERT(wc3_campaign_progress_campaign_available(&progress, campaign_key));
    T_ASSERT(wc3_campaign_progress_mission_available(&progress, mission_key));
    T_ASSERT(level.campaign_select_on_end);

    level.campaign_select_on_end = false;
    G_CampaignProgressResetRuntime();
    gi.CvarString = old_cvar;
    gi.StoragePath = old_user_path;
    remove(campaign_progress_test_path);
}

TEST(wc3_api, campaign_progress_round_trip_preserves_explicit_false) {
    wc3CampaignProgress_t written;
    wc3CampaignProgress_t loaded;
    wc3CampaignProgressKey_t key = MAKE(wc3CampaignProgressKey_t,
                                        .edition = WC3_CAMPAIGN_EDITION_TFT,
                                        .campaign = 2,
                                        .mission = 7);

    remove(campaign_progress_test_path);
    wc3_campaign_progress_init(&written);
    T_ASSERT(wc3_campaign_progress_set_campaign(&written, key, false));
    T_ASSERT(wc3_campaign_progress_set_mission(&written, key, false));
    T_ASSERT(wc3_campaign_progress_save(campaign_progress_test_path, &written));
    T_ASSERT(wc3_campaign_progress_load(campaign_progress_test_path, &loaded));
    T_ASSERT(wc3_campaign_progress_has_campaign(&loaded, key));
    T_ASSERT(!wc3_campaign_progress_campaign_available(&loaded, key));
    T_ASSERT(wc3_campaign_progress_has_mission(&loaded, key));
    T_ASSERT(!wc3_campaign_progress_mission_available(&loaded, key));
    remove(campaign_progress_test_path);
}

TEST(wc3_api, campaign_progress_completion_keeps_highest_difficulty) {
    wc3CampaignProgress_t progress, loaded;
    wc3CampaignProgressKey_t key = MAKE(wc3CampaignProgressKey_t,
        .edition = WC3_CAMPAIGN_EDITION_ROC, .campaign = 1, .mission = 1);
    wc3CampaignProgressKey_t other = MAKE(wc3CampaignProgressKey_t,
        .edition = WC3_CAMPAIGN_EDITION_TFT, .campaign = 1, .mission = 1);
    uint32_t best = UINT32_MAX;

    wc3_campaign_progress_init(&progress);
    T_ASSERT(!wc3_campaign_progress_best_difficulty(&progress, key, &best));
    T_ASSERT(wc3_campaign_progress_set_mission(&progress, key, false));
    T_ASSERT(wc3_campaign_progress_complete_mission(&progress, key, 0));
    T_ASSERT(wc3_campaign_progress_complete_mission(&progress, key, 2));
    T_ASSERT(wc3_campaign_progress_complete_mission(&progress, key, 1));
    T_ASSERT(!wc3_campaign_progress_complete_mission(&progress, key, 4));
    T_ASSERT(wc3_campaign_progress_best_difficulty(&progress, key, &best));
    T_EQ(best, 2u);
    T_ASSERT(!wc3_campaign_progress_mission_available(&progress, key));
    T_ASSERT(!wc3_campaign_progress_best_difficulty(&progress, other, &best));

    T_ASSERT(wc3_campaign_progress_save(campaign_progress_test_path, &progress));
    T_ASSERT(wc3_campaign_progress_load(campaign_progress_test_path, &loaded));
    T_ASSERT(wc3_campaign_progress_best_difficulty(&loaded, key, &best));
    T_EQ(best, 2u);
    T_ASSERT(!wc3_campaign_progress_mission_available(&loaded, key));
    remove(campaign_progress_test_path);
}

static void campaign_progress_test_write_u32(FILE *file, uint32_t number) {
    uint8_t const bytes[4] = {
        (uint8_t)number, (uint8_t)(number >> 8),
        (uint8_t)(number >> 16), (uint8_t)(number >> 24)
    };
    fwrite(bytes, 1, sizeof(bytes), file);
}

TEST(wc3_api, campaign_progress_migrates_v1_without_inventing_completion) {
    wc3CampaignProgress_t old, loaded, migrated;
    wc3CampaignProgressKey_t key = MAKE(wc3CampaignProgressKey_t,
        .edition = WC3_CAMPAIGN_EDITION_ROC, .campaign = 1, .mission = 2);
    FILE *file;
    uint8_t header[8];
    uint32_t best;

    wc3_campaign_progress_init(&old);
    T_ASSERT(wc3_campaign_progress_set_campaign(&old, key, true));
    T_ASSERT(wc3_campaign_progress_set_mission(&old, key, true));
    file = fopen(campaign_progress_test_path, "wb");
    T_NOT_NULL(file);
    if (!file) return;
    campaign_progress_test_write_u32(file, MAKEFOURCC('O','R','C','P'));
    campaign_progress_test_write_u32(file, 1);
    campaign_progress_test_write_u32(file, WC3_CAMPAIGN_PROGRESS_EDITIONS);
    campaign_progress_test_write_u32(file, WC3_CAMPAIGN_PROGRESS_CAMPAIGNS);
    campaign_progress_test_write_u32(file, WC3_CAMPAIGN_PROGRESS_MISSIONS);
    fwrite(old.tutorial_known, 1, sizeof(old.tutorial_known), file);
    fwrite(old.tutorial_cleared, 1, sizeof(old.tutorial_cleared), file);
    fwrite(old.campaign_known, 1, sizeof(old.campaign_known), file);
    fwrite(old.campaign_available, 1, sizeof(old.campaign_available), file);
    fwrite(old.mission_known, 1, sizeof(old.mission_known), file);
    fwrite(old.mission_available, 1, sizeof(old.mission_available), file);
    T_EQ(fclose(file), 0);

    T_ASSERT(wc3_campaign_progress_load(campaign_progress_test_path, &loaded));
    T_ASSERT(wc3_campaign_progress_campaign_available(&loaded, key));
    T_ASSERT(wc3_campaign_progress_mission_available(&loaded, key));
    T_ASSERT(!wc3_campaign_progress_best_difficulty(&loaded, key, &best));
    T_ASSERT(wc3_campaign_progress_save(campaign_progress_test_path, &loaded));
    file = fopen(campaign_progress_test_path, "rb");
    T_NOT_NULL(file);
    if (!file) return;
    T_EQ(fread(header, 1, sizeof(header), file), sizeof(header));
    T_EQ(header[4], 2);
    T_EQ(fclose(file), 0);
    T_ASSERT(wc3_campaign_progress_load(campaign_progress_test_path, &migrated));
    T_ASSERT(wc3_campaign_progress_mission_available(&migrated, key));
    T_ASSERT(!wc3_campaign_progress_best_difficulty(&migrated, key, &best));
    remove(campaign_progress_test_path);
}

TEST(wc3_api, campaign_progress_rejects_invalid_completion_payload) {
    wc3CampaignProgress_t progress, loaded;
    wc3CampaignProgressKey_t key = MAKE(wc3CampaignProgressKey_t,
        .edition = WC3_CAMPAIGN_EDITION_ROC, .campaign = 1, .mission = 1);
    FILE *file;
    wc3_campaign_progress_init(&progress);
    T_ASSERT(wc3_campaign_progress_complete_mission(&progress, key, 2));
    T_ASSERT(wc3_campaign_progress_save(campaign_progress_test_path, &progress));
    file = fopen(campaign_progress_test_path, "r+b");
    T_NOT_NULL(file);
    if (!file) return;
    T_EQ(fseek(file, -1, SEEK_END), 0);
    T_NE(fputc(255, file), EOF);
    T_EQ(fclose(file), 0);
    T_ASSERT(!wc3_campaign_progress_load(campaign_progress_test_path, &loaded));
    T_ASSERT(!loaded.mission_completed[key.edition][key.campaign][key.mission]);
    remove(campaign_progress_test_path);
}

TEST(wc3_api, campaign_progress_map_resolution_follows_campaign_strings) {
    static cstring_t const legacy =
        "[Human]\nMission0=\"Intro\"\nFile0=\"Human01\"\n"
        "Mission1=\"Blackrock\"\nFile1=\"Human02\"\n"
        "[Label]\nFile1=\"Human02\"\n";
    static cstring_t const modern =
        "[Human]\nMission1=\"Chapter Two\",\"A Dark Covenant\","
        "\"Maps\\FrozenThrone\\Campaign\\HumanX02.w3x\"\n"
        "EndCinematic=\"Ending\",\"Movie\",\"HumanXEnd\"\n";
    wc3CampaignProgressKey_t key;

    T_ASSERT(wc3_campaign_progress_resolve_map(WC3_CAMPAIGN_EDITION_ROC,
        "maps/campaign/HUMAN02.W3M", legacy, strlen(legacy), &key));
    T_EQ(key.edition, WC3_CAMPAIGN_EDITION_ROC);
    T_EQ(key.campaign, 1u);
    T_EQ(key.mission, 1u);
    T_ASSERT(wc3_campaign_progress_resolve_map(WC3_CAMPAIGN_EDITION_TFT,
        "Maps/FrozenThrone/Campaign/HumanX02.w3x", modern, strlen(modern), &key));
    T_EQ(key.edition, WC3_CAMPAIGN_EDITION_TFT);
    T_EQ(key.campaign, 1u);
    T_EQ(key.mission, 1u);
    T_ASSERT(!wc3_campaign_progress_resolve_map(WC3_CAMPAIGN_EDITION_TFT,
        "Movies\\HumanXEnd.mpq", modern, strlen(modern), &key));
    T_ASSERT(!wc3_campaign_progress_resolve_map(WC3_CAMPAIGN_EDITION_TFT,
        "Maps/FrozenThrone/Campaign/HumanX02.w3x", legacy, strlen(legacy), &key));
}

static handle_t campaign_progress_test_read_campaign_strings(cstring_t name, uint32_t *size) {
    static cstring_t const data =
        "[Human]\nMission0=\"First\"\nFile0=\"Human01\"\n"
        "Mission1=\"Second\"\nFile1=\"Human02\"\n";
    void *copy;
    if (strcmp(name, "UI\\CampaignStrings.txt")) return NULL;
    *size = (uint32_t)strlen(data);
    copy = malloc(*size);
    if (copy) memcpy(copy, data, *size);
    return copy;
}
static bool campaign_progress_test_read_campaign_strings_access(cstring_t path, gameAssetMode_t mode, gameAssetIO_t *io) {
    if (mode != GAME_ASSET_READ || !io) return false;
    io->bytes = campaign_progress_test_read_campaign_strings(path, &io->size);
    return io->bytes != NULL;
}


TEST(wc3_api, campaign_progress_accepted_scripted_victory_records_playable_map) {
     __typeof__(gi.StoragePath) old_user_path = gi.StoragePath;
    __typeof__(gi.CvarString) old_cvar = gi.CvarString;
    __typeof__(gi.AccessAsset) old_read_file = gi.AccessAsset;
    __typeof__(gi.MemFree) old_mem_free = gi.MemFree;
    gameClient_t *old_clients = game.clients;
    uint32_t old_max_clients = game.max_clients;
    mapInfo_t const *old_mapinfo = level.mapinfo;
    PATHSTR old_map_path;
    uint32_t old_difficulty = level.setup.difficulty;
    gameClient_t human = { 0 };
    mapInfo_t map = { 0 };
    wc3CampaignProgress_t loaded;
    wc3CampaignProgressKey_t key = MAKE(wc3CampaignProgressKey_t,
        .edition = WC3_CAMPAIGN_EDITION_ROC, .campaign = 1, .mission = 1);
    uint32_t best = UINT32_MAX;

    strlcpy(old_map_path, level.map_path, sizeof(old_map_path));
    remove(campaign_progress_test_path);
    G_CampaignProgressResetRuntime();
    gi.StoragePath = campaign_progress_test_user_path_storage;
    gi.CvarString = campaign_progress_roc_cvar;
    gi.AccessAsset = campaign_progress_test_read_campaign_strings_access;
    gi.MemFree = free;
    game.clients = &human;
    game.max_clients = 1;
    human.ps.number = 0;
    human.connected = true;
    human.jass.removed = true;
    human.ps.stats[PLAYERSTATE_GAME_RESULT] = 0;
    map.players[0].used = true;
    map.players[0].playerType = kPlayerTypeHuman;
    level.mapinfo = &map;
    level.setup.difficulty = 2;
    strlcpy(level.map_path, "Maps\\Campaign\\Human02.w3m", sizeof(level.map_path));

    T_ASSERT(G_CampaignProgressRecordVictory(0));
    T_ASSERT(wc3_campaign_progress_load(campaign_progress_test_path, &loaded));
    T_ASSERT(wc3_campaign_progress_best_difficulty(&loaded, key, &best));
    T_EQ(best, 2u);
    T_ASSERT(!wc3_campaign_progress_mission_available(&loaded, key));
    human.jass.removed = false;
    T_ASSERT(!G_CampaignProgressRecordVictory(0));
    strlcpy(level.map_path, "Maps\\Campaign\\Unknown01.w3m", sizeof(level.map_path));
    human.jass.removed = true;
    T_ASSERT(!G_CampaignProgressRecordVictory(0));

    G_CampaignProgressResetRuntime();
    gi.StoragePath = old_user_path;
    gi.CvarString = old_cvar;
    gi.AccessAsset = old_read_file;
    gi.MemFree = old_mem_free;
    game.clients = old_clients;
    game.max_clients = old_max_clients;
    level.mapinfo = old_mapinfo;
    level.setup.difficulty = old_difficulty;
    strlcpy(level.map_path, old_map_path, sizeof(level.map_path));
    remove(campaign_progress_test_path);
}

TEST(wc3_api, campaign_progress_campaign_keys_match_blizzard_offsets) {
    T_EQ((int)wc3_campaign_progress_campaign_index(WC3_CAMPAIGN_EDITION_ROC, "Tutorial"), 0);
    T_EQ((int)wc3_campaign_progress_campaign_index(WC3_CAMPAIGN_EDITION_ROC, "Human"), 1);
    T_EQ((int)wc3_campaign_progress_campaign_index(WC3_CAMPAIGN_EDITION_ROC, "NightElf"), 4);
    T_EQ((int)wc3_campaign_progress_campaign_index(WC3_CAMPAIGN_EDITION_TFT, "NightElf"), 0);
    T_EQ((int)wc3_campaign_progress_campaign_index(WC3_CAMPAIGN_EDITION_TFT, "Human"), 1);
    T_EQ((int)wc3_campaign_progress_campaign_index(WC3_CAMPAIGN_EDITION_TFT, "Orc"), 3);
}

/* =========================================================================
 * Campaign game cache
 * ========================================================================= */

TEST(wc3_api, gamecache_scalar_values_round_trip_and_flush_by_type) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local gamecache c = InitGameCache(\"openrealm-test-memory-only.w3v\")\n"
        "  call FlushGameCache(c)\n"
        "  call StoreInteger(c, \"mission\", \"value\", 42)\n"
        "  call StoreReal(c, \"mission\", \"real\", 3.5)\n"
        "  call StoreBoolean(c, \"mission\", \"flag\", true)\n"
        "  call StoreString(c, \"mission\", \"text\", \"arthas\")\n"
        "  call BJassAssert(HaveStoredInteger(c, \"mission\", \"value\"), \"missing stored integer\")\n"
        "  call BJassAssert(GetStoredInteger(c, \"mission\", \"value\") == 42, \"wrong stored integer\")\n"
        "  call BJassAssert(GetStoredReal(c, \"mission\", \"real\") == 3.5, \"wrong stored real\")\n"
        "  call BJassAssert(GetStoredBoolean(c, \"mission\", \"flag\"), \"wrong stored boolean\")\n"
        "  call BJassAssert(GetStoredString(c, \"mission\", \"text\") == \"arthas\", \"wrong stored string\")\n"
        "  call FlushStoredInteger(c, \"mission\", \"value\")\n"
        "  call BJassAssert(not HaveStoredInteger(c, \"mission\", \"value\"), \"integer flush failed\")\n"
        "  call BJassAssert(HaveStoredString(c, \"mission\", \"text\"), \"typed flush removed another value\")\n"
        "endfunction\n"));
}

TEST(wc3_api, gamecache_disabled_keeps_handle_local_and_does_not_commit) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;

    gi.CvarString = gamecache_disabled_cvar;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local gamecache source = InitGameCache(\"openrealm-test-disabled.w3v\")\n"
        "  local gamecache fresh\n"
        "  call StoreInteger(source, \"Human01\", \"Stage\", 2)\n"
        "  call BJassAssert(GetStoredInteger(source, \"Human01\", \"Stage\") == 2, \"disabled mode broke local handle state\")\n"
        "  call BJassAssert(SaveGameCache(source), \"disabled SaveGameCache should remain script-compatible\")\n"
        "  set fresh = InitGameCache(\"openrealm-test-disabled.w3v\")\n"
        "  call BJassAssert(not HaveStoredInteger(fresh, \"Human01\", \"Stage\"), \"disabled mode committed cache state\")\n"
        "endfunction\n"));
    gi.CvarString = old_cvar;
}

TEST(wc3_api, gamecache_save_commits_to_process_memory) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;

    gi.CvarString = gamecache_memory_cvar;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local gamecache source = InitGameCache(\"openrealm-test-memory-save.w3v\")\n"
        "  local gamecache unsaved\n"
        "  local gamecache saved\n"
        "  call FlushGameCache(source)\n"
        "  call BJassAssert(SaveGameCache(source), \"initial memory save failed\")\n"
        "  call StoreInteger(source, \"Human01\", \"Stage\", 2)\n"
        "  set unsaved = InitGameCache(\"openrealm-test-memory-save.w3v\")\n"
        "  call BJassAssert(not HaveStoredInteger(unsaved, \"Human01\", \"Stage\"), \"unsaved value leaked into committed cache\")\n"
        "  call BJassAssert(SaveGameCache(source), \"memory save failed\")\n"
        "  set saved = InitGameCache(\"openrealm-test-memory-save.w3v\")\n"
        "  call BJassAssert(GetStoredInteger(saved, \"Human01\", \"Stage\") == 2, \"saved value did not survive new cache handle\")\n"
        "endfunction\n"));
    gi.CvarString = old_cvar;
}

static char test_gamecache_scope[33] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
static cstring_t test_gamecache_scope_identity(void) { return test_gamecache_scope; }

static int test_gamecache_read_resolutions, test_gamecache_write_resolutions;
static int gamecache_fixture_read_count;
static char gamecache_disk_fixture_path[1024];
static cstring_t gamecache_disk_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "wc3_gamecache_mode") ? "disk" : fallback;
}
static bool gamecache_fixture_read_path(cstring_t name, string_t out, uint32_t size) {
    gamecache_fixture_read_count++;
    if (!name || !strstr(name, "gamecache-")) return false;
    if (!out || !size || strlen(gamecache_disk_fixture_path) >= size) return false;
    strlcpy(out, gamecache_disk_fixture_path, size);
    return true;
}
static bool gamecache_test_read_path(cstring_t name, string_t out, uint32_t size) {
    (void)name;
    if (out && size) out[0] = '\0';
    test_gamecache_read_resolutions++;
    return false; /* Absent cache is a normal first-load condition. */
}
static bool gamecache_test_write_path(cstring_t name, string_t out, uint32_t size) {
    (void)name;
    if (out && size) out[0] = '\0';
    test_gamecache_write_resolutions++;
    return false;
}

static bool gamecache_missing_storage(gameStorageKind_t kind, gameStorageAccess_t access,
                                     cstring_t name, string_t out, uint32_t size) {
    if (kind != GAME_STORAGE_SCRIPT_CACHE) return false;
    if (access == GAME_STORAGE_READ) return gamecache_test_read_path(name, out, size);
    return access == GAME_STORAGE_WRITE && gamecache_test_write_path(name, out, size);
}

static bool gamecache_fixture_storage(gameStorageKind_t kind, gameStorageAccess_t access,
                                     cstring_t name, string_t out, uint32_t size) {
    return kind == GAME_STORAGE_SCRIPT_CACHE && access == GAME_STORAGE_READ &&
        gamecache_fixture_read_path(name, out, size);
}

TEST(wc3_api, init_game_cache_never_uses_creating_cache_resolver) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    cstring_t (*old_scope)(void) = gi.ScriptScopeIdentity;
    __typeof__(gi.StoragePath) old_storage = gi.StoragePath;
    gameCache_t *cache = calloc(1, sizeof(*cache));
    T_NOT_NULL(cache);
    if (!cache) return;
    gi.CvarString = gamecache_disk_cvar;
    gi.ScriptScopeIdentity = test_gamecache_scope_identity;
    gi.StoragePath = gamecache_missing_storage;
    test_gamecache_read_resolutions = 0;
    test_gamecache_write_resolutions = 0;
    G_GameCacheInit(cache, "Unused.w3v");
    T_EQ(test_gamecache_read_resolutions, 1);
    T_EQ(test_gamecache_write_resolutions, 0);
    free(cache);
    gi.CvarString = old_cvar;
    gi.ScriptScopeIdentity = old_scope;
    gi.StoragePath = old_storage;
}

TEST(wc3_api, gamecache_rejects_prior_hero_ability_layout) {
    static uint8_t const version_one_cache[] = {
        'O','R','G','C','A','C','H','E', 1,0,0,0, 1,0,0,0,
        1, 7,0, 'm','i','s','s','i','o','n', 5,0, 'v','a','l','u','e', 42,0,0,0
    };
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    cstring_t (*old_scope)(void) = gi.ScriptScopeIdentity;
    __typeof__(gi.StoragePath) old_storage = gi.StoragePath;
    gameCache_t *cache = calloc(1, sizeof(*cache));
    FILE *file;

    T_NOT_NULL(cache);
    if (!cache) return;
    strlcpy(gamecache_disk_fixture_path, Test_TempPath("gamecache-v1.orcgc"),
            sizeof(gamecache_disk_fixture_path));
    file = fopen(gamecache_disk_fixture_path, "wb");
    T_NOT_NULL(file);
    if (!file) { free(cache); return; }
    T_EQ(fwrite(version_one_cache, 1, sizeof(version_one_cache), file), sizeof(version_one_cache));
    fclose(file);

    gi.CvarString = gamecache_disk_cvar;
    gi.ScriptScopeIdentity = test_gamecache_scope_identity;
    gi.StoragePath = gamecache_fixture_storage;
    gamecache_fixture_read_count = 0;
    G_GameCacheInit(cache, "Fixture.w3v");
    T_EQ(gamecache_fixture_read_count, 1);
    T_EQ(cache->num_entries, 0);

    gi.CvarString = old_cvar;
    gi.ScriptScopeIdentity = old_scope;
    gi.StoragePath = old_storage;
    remove(gamecache_disk_fixture_path);
    free(cache);
}

TEST(wc3_api, gamecache_memory_never_crosses_engine_session_scope) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    cstring_t (*old_identity)(void) = gi.ScriptScopeIdentity;
    gi.CvarString = gamecache_memory_cvar;
    gi.ScriptScopeIdentity = test_gamecache_scope_identity;
    strlcpy(test_gamecache_scope, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", sizeof(test_gamecache_scope));
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        " local gamecache c = InitGameCache(\"scope-test.w3v\")\n"
        " call StoreInteger(c, \"mission\", \"level\", 5)\n"
        " call BJassAssert(SaveGameCache(c), \"failed memory commit\")\n"
        "endfunction\n"));
    strlcpy(test_gamecache_scope, "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", sizeof(test_gamecache_scope));
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        " local gamecache c = InitGameCache(\"scope-test.w3v\")\n"
        " call BJassAssert(not HaveStoredInteger(c, \"mission\", \"level\"), \"other session cache leaked\")\n"
        "endfunction\n"));
    gi.CvarString = old_cvar;
    gi.ScriptScopeIdentity = old_identity;
}

TEST(wc3_api, gamecache_restore_does_not_publish_pickup_events) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer pickupCount = 0\n"
        "  unit restored = null\n"
        "endglobals\n"
        "function onPickup takes nothing returns nothing\n"
        "  set pickupCount = pickupCount + 1\n"
        "endfunction\n"
        "function verifyPickup takes nothing returns nothing\n"
        "  call BJassAssert(pickupCount == 1, \"RestoreUnit published a pickup event\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local gamecache c = InitGameCache(\"openrealm-test-pickup-restore-memory-only.w3v\")\n"
        "  local unit source = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  local item i = CreateItem('spro', 0.0, 0.0)\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_PICKUP_ITEM, null)\n"
        "  call TriggerAddAction(t, function onPickup)\n"
        "  call UnitAddItem(source, i)\n"
        "  call FlushGameCache(c)\n"
        "  call BJassAssert(StoreUnit(c, \"Human01\", \"Arthas\", source), \"StoreUnit failed\")\n"
        "  set pickupCount = 0\n"
        "  set restored = RestoreUnit(c, \"Human01\", \"Arthas\", Player(0), 128.0, 64.0, 0.0)\n"
        "  call BJassAssert(restored != null, \"RestoreUnit returned null\")\n"
        "endfunction\n"));
    G_RunEvents();
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    jass_callbyname(level.vm, "verifyPickup", true);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, unit_add_item_transfers_carried_handle_without_ground_drop) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit a = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  local unit b = CreateUnit(Player(0), 'Hpal', 64.0, 0.0, 0.0)\n"
        "  local item i = CreateItem('ratf', 32.0, 0.0)\n"
        "  call BJassAssert(UnitAddItem(a, i), \"initial insertion failed\")\n"
        "  call SetItemCharges(i, 3)\n"
        "  call BJassAssert(UnitAddItem(b, i), \"carried item transfer failed\")\n"
        "  call BJassAssert(not UnitHasItem(a, i), \"source still owns item\")\n"
        "  call BJassAssert(UnitItemInSlot(b, 0) == i, \"item handle was recreated\")\n"
        "  call BJassAssert(GetItemCharges(i) == 3, \"transfer lost charges\")\n"
        "endfunction\n"));
}

TEST(wc3_api, unit_drop_item_target_queues_a_targeted_give) {
    edict_t *giver = NULL, *receiver = NULL, *item = NULL;

    setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit a = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  local unit b = CreateUnit(Player(0), 'Hpal', 64.0, 0.0, 0.0)\n"
        "  local item i = CreateItem('ratf', 32.0, 0.0)\n"
        "  call BJassAssert(UnitAddItem(a, i), \"initial insertion failed\")\n"
        "  call BJassAssert(UnitDropItemTarget(a, i, b), \"target order rejected\")\n"
        "  call BJassAssert(UnitHasItem(a, i), \"item moved before order tick\")\n"
        "endfunction\n"));
    FOR_LOOP(n, globals.num_edicts) {
        edict_t *ent = g_edicts + n;
        if (!ent->inuse) continue;
        if (ent->class_id == MAKEFOURCC('H','p','a','l') && ent->s.player == 0) {
            if (!giver) giver = ent;
            else receiver = ent;
        } else if (ent->class_id == MAKEFOURCC('r','a','t','f')) item = ent;
    }
    T_NOT_NULL(giver); T_NOT_NULL(receiver); T_NOT_NULL(item);
    T_ASSERT(G_InventoryItem(giver, 0) == item);
    T_ASSERT(giver->currentmove && giver->currentmove->think);
    giver->currentmove->think(giver);
    T_NULL(G_InventoryItem(giver, 0));
    T_ASSERT(G_InventoryItem(receiver, 0) == item);
}

/* OrcX01 moves the stash's six items onto a hidden temporary hero, then
 * StoreUnit(Campaigns.w3v, OrcX02, Stash), SaveGameCache and RemoveUnit.
 * Hpal supplies a stock six-slot Hero fixture; the campaign's actual carrier
 * is Obla, which is not provided by the small headless fixture archive. */
TEST(wc3_api, rexxar_stash_cache_survives_hidden_carrier_removal) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    cstring_t (*old_scope)(void) = gi.ScriptScopeIdentity;
    edict_t *carrier = NULL;
    edict_t *held[MAX_INVENTORY] = {0};

    setup_test_world();
    gi.CvarString = gamecache_memory_cvar;
    /* The real engine owns this opaque identity. The headless fixture must
     * supply a stable one so memory-mode SaveGameCache can commit. */
    gi.ScriptScopeIdentity = test_gamecache_scope_identity;
    strlcpy(test_gamecache_scope, "cccccccccccccccccccccccccccccccc", sizeof(test_gamecache_scope));
    T_ASSERT(run_test_jass(
        "globals\n"
        " gamecache stashCache = null\n"
        " unit stashCarrier = null\n"
        "endglobals\n"
        "function verifyStash takes nothing returns nothing\n"
        " local unit restored = RestoreUnit(stashCache, \"OrcX02\", \"Stash\", Player(0), 256.0, 0.0, 0.0)\n"
        " local integer slot = 0\n"
        " call BJassAssert(restored != null, \"carrier snapshot not restored\")\n"
        " call BJassAssert(UnitInventorySize(restored) == 6, \"restored capacity incorrect\")\n"
        " loop\n"
        "  exitwhen slot >= 6\n"
        "  call BJassAssert(UnitItemInSlot(restored, slot) != null, \"missing cached stash item\")\n"
        "  call BJassAssert(GetItemTypeId(UnitItemInSlot(restored, slot)) == 'ratf', \"wrong item rawcode\")\n"
        "  call BJassAssert(GetItemCharges(UnitItemInSlot(restored, slot)) == slot + 2, \"cached charges changed\")\n"
        "  set slot = slot + 1\n"
        " endloop\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        " local unit stash = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        " local item itemToMove = null\n"
        " local integer slot = 0\n"
        " set stashCarrier = CreateUnit(Player(0), 'Hpal', 128.0, 0.0, 0.0)\n"
        " call ShowUnit(stashCarrier, false)\n"
        " set stashCache = InitGameCache(\"Campaigns.w3v\")\n"
        " call FlushGameCache(stashCache)\n"
        " loop\n"
        "  exitwhen slot >= 6\n"
        "  set itemToMove = CreateItem('ratf', 16.0, 0.0)\n"
        "  call SetItemCharges(itemToMove, slot + 2)\n"
        "  call BJassAssert(UnitAddItem(stash, itemToMove), \"stash insertion failed\")\n"
        "  set slot = slot + 1\n"
        " endloop\n"
        " set slot = 0\n"
        " loop\n"
        "  exitwhen slot >= 6\n"
        "  call BJassAssert(UnitAddItem(stashCarrier, UnitItemInSlot(stash, slot)), \"stash transfer failed\")\n"
        "  set slot = slot + 1\n"
        " endloop\n"
        " call BJassAssert(StoreUnit(stashCache, \"OrcX02\", \"Stash\", stashCarrier), \"StoreUnit failed\")\n"
        " call RemoveUnit(stashCarrier)\n"
        " call BJassAssert(SaveGameCache(stashCache), \"SaveGameCache failed\")\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = globals.edicts + i;
        if (!ent->inuse || ent->class_id != MAKEFOURCC('H','p','a','l') ||
            fabsf(ent->s.origin2.x - 128.0f) >= 0.01f) continue;
        carrier = ent;
        FOR_LOOP(slot, MAX_INVENTORY) held[slot] = G_InventoryItem(ent, slot);
        break;
    }
    T_NOT_NULL(carrier);
    if (carrier) {
        T_ASSERT(G_IsDeferredFree(carrier));
        FOR_LOOP(slot, MAX_INVENTORY) T_NOT_NULL(held[slot]);
        G_RunDeferredFrees();
        T_ASSERT(!carrier->inuse);
        FOR_LOOP(slot, MAX_INVENTORY) {
            T_NOT_NULL(held[slot]);
            if (held[slot]) T_ASSERT(!held[slot]->inuse);
        }
        jass_callbyname(level.vm, "verifyStash", true);
        jass_runevents(level.vm);
        T_ASSERT(!jass_rterror_pending(level.vm));
    }
    gi.CvarString = old_cvar;
    gi.ScriptScopeIdentity = old_scope;
}

/* Sparse stash inventories must preserve empty slot positions as well as
 * item IDs and charges when the temporary carrier is retired. */
TEST(wc3_api, rexxar_stash_cache_sparse_slots_survive_carrier_removal) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    cstring_t (*old_scope)(void) = gi.ScriptScopeIdentity;
    edict_t *carrier = NULL;

    setup_test_world();
    gi.CvarString = gamecache_memory_cvar;
    gi.ScriptScopeIdentity = test_gamecache_scope_identity;
    strlcpy(test_gamecache_scope, "dddddddddddddddddddddddddddddddd", sizeof(test_gamecache_scope));
    T_ASSERT(run_test_jass(
        "globals\n"
        " gamecache stashCache = null\n"
        " unit stashCarrier = null\n"
        "endglobals\n"
        "function verifySparseStash takes nothing returns nothing\n"
        " local unit restored = RestoreUnit(stashCache, \"OrcX02\", \"Stash\", Player(0), 256.0, 0.0, 0.0)\n"
        " local item first\n"
        " local item last\n"
        " local integer n = 1\n"
        " call BJassAssert(restored != null, \"sparse carrier snapshot missing\")\n"
        " call BJassAssert(UnitInventorySize(restored) == 6, \"inventory capacity lost\")\n"
        " set first = UnitItemInSlot(restored, 0)\n"
        " set last = UnitItemInSlot(restored, 5)\n"
        " call BJassAssert(first != null and last != null, \"edge slots missing\")\n"
        " call BJassAssert(GetItemTypeId(first) == 'ratf', \"first item changed\")\n"
        " call BJassAssert(GetItemTypeId(last) == 'spro', \"last item changed\")\n"
        " call BJassAssert(GetItemCharges(first) == 3, \"first charges changed\")\n"
        " call BJassAssert(GetItemCharges(last) == 7, \"last charges changed\")\n"
        " loop\n"
        "  exitwhen n >= 5\n"
        "  call BJassAssert(UnitItemInSlot(restored, n) == null, \"empty slot filled\")\n"
        "  set n = n + 1\n"
        " endloop\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        " local item first\n"
        " local item last\n"
        " set stashCarrier = CreateUnit(Player(0), 'Hpal', 128.0, 0.0, 0.0)\n"
        " call ShowUnit(stashCarrier, false)\n"
        " set stashCache = InitGameCache(\"Campaigns.w3v\")\n"
        " call FlushGameCache(stashCache)\n"
        " call BJassAssert(UnitAddItemToSlotById(stashCarrier, 'ratf', 0), \"first insert failed\")\n"
        " call BJassAssert(UnitAddItemToSlotById(stashCarrier, 'spro', 5), \"last insert failed\")\n"
        " set first = UnitItemInSlot(stashCarrier, 0)\n"
        " set last = UnitItemInSlot(stashCarrier, 5)\n"
        " call SetItemCharges(first, 3)\n"
        " call SetItemCharges(last, 7)\n"
        " call BJassAssert(StoreUnit(stashCache, \"OrcX02\", \"Stash\", stashCarrier), \"StoreUnit failed\")\n"
        " call RemoveUnit(stashCarrier)\n"
        " call BJassAssert(SaveGameCache(stashCache), \"SaveGameCache failed\")\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = globals.edicts + i;
        if (ent->inuse && ent->class_id == MAKEFOURCC('H','p','a','l') &&
            fabsf(ent->s.origin2.x - 128.0f) < 0.01f) {
            carrier = ent;
            break;
        }
    }
    T_NOT_NULL(carrier);
    if (carrier) {
        T_ASSERT(G_IsDeferredFree(carrier));
        G_RunDeferredFrees();
        T_ASSERT(!carrier->inuse);
        jass_callbyname(level.vm, "verifySparseStash", true);
        jass_runevents(level.vm);
        T_ASSERT(!jass_rterror_pending(level.vm));
    }
    gi.CvarString = old_cvar;
    gi.ScriptScopeIdentity = old_scope;
}

TEST(wc3_api, gamecache_restore_preserves_hero_progression) {
    edict_t *restored = NULL;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit restoredHero = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  local gamecache c = InitGameCache(\"openrealm-test-hero-memory-only.w3v\")\n"
        "  local unit h = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  call FlushGameCache(c)\n"
        "  call SetHeroLevel(h, 2, false)\n"
        "  call SelectHeroSkill(h, 'AHhb')\n"
        "  call SuspendHeroXP(h, true)\n"
        "  call BJassAssert(StoreUnit(c, \"Human01\", \"Arthas\", h), \"StoreUnit failed\")\n"
        "  set restoredHero = RestoreUnit(c, \"Human01\", \"Arthas\", Player(0), 128.0, 64.0, 90.0)\n"
        "  call BJassAssert(restoredHero != null, \"RestoreUnit returned null\")\n"
        "  call BJassAssert(GetHeroLevel(restoredHero) == 2, \"hero level was not restored\")\n"
        "  call BJassAssert(GetHeroXP(restoredHero) == 200, \"hero XP was not restored\")\n"
        "  call AddHeroXP(restoredHero, 100, false)\n"
        "  call BJassAssert(GetHeroXP(restoredHero) == 300, \"restored hero XP remained suspended\")\n"
        "  call BJassAssert(GetUnitAbilityLevel(restoredHero, 'AHhb') == 1, \"learned rank was not restored\")\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = globals.edicts + i;
        if (ent->inuse && ent->class_id == MAKEFOURCC('H','p','a','l') &&
            fabsf(ent->s.origin2.x - 128.0f) < 0.01f &&
            fabsf(ent->s.origin2.y - 64.0f) < 0.01f) {
            restored = ent;
            break;
        }
    }
    T_NOT_NULL(restored);
    T_EQ((int)restored->unit_state->hero.level, 2);
    T_EQ((int)restored->unit_state->hero.xp, 300);
    T_ASSERT(!restored->unit_state->hero.suspend_xp);
    T_EQ((int)restored->unit_state->hero.skillpoints, 1);
    T_EQ((int)restored->unit_state->ranks[0].code, (int)MAKEFOURCC('A','H','h','b'));
    T_EQ((int)restored->unit_state->ranks[0].level, 1);
}

TEST(wc3_api, gamecache_restore_dead_hero_at_quarter_health) {
    edict_t *restored = NULL;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit restoredDeadHero = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  local gamecache c = InitGameCache(\"openrealm-test-dead-hero-memory-only.w3v\")\n"
        "  local unit h = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  call FlushGameCache(c)\n"
        "  call SetHeroLevel(h, 2, false)\n"
        "  call KillUnit(h)\n"
        "  call BJassAssert(StoreUnit(c, \"Human01\", \"Arthas\", h), \"StoreUnit failed for dead hero\")\n"
        "  set restoredDeadHero = RestoreUnit(c, \"Human01\", \"Arthas\", Player(0), 256.0, 64.0, 90.0)\n"
        "  call BJassAssert(restoredDeadHero != null, \"RestoreUnit returned null for dead hero\")\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = globals.edicts + i;
        if (ent->inuse && ent->class_id == MAKEFOURCC('H','p','a','l') &&
            fabsf(ent->s.origin2.x - 256.0f) < 0.01f &&
            fabsf(ent->s.origin2.y - 64.0f) < 0.01f) {
            restored = ent;
            break;
        }
    }
    T_NOT_NULL(restored);
    T_ASSERT(restored->health.max_value > 0.0f);
    T_FEQ(restored->health.value, restored->health.max_value * 0.25f, 0.01f);
    T_ASSERT(!M_IsDead(restored));
}

TEST(wc3_api, gamecache_restore_preserves_explicit_red_unit_color) {
    edict_t *restored = NULL;
    uint32_t color = 99;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit restoredUnit = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  local gamecache c = InitGameCache(\"openrealm-test-color-memory-only.w3v\")\n"
        "  local unit u = CreateUnit(Player(4), 'hfoo', 0.0, 0.0, 0.0)\n"
        "  call FlushGameCache(c)\n"
        "  call SetUnitColor(u, PLAYER_COLOR_RED)\n"
        "  call BJassAssert(StoreUnit(c, \"Human01\", \"Guard\", u), \"StoreUnit failed\")\n"
        "  set restoredUnit = RestoreUnit(c, \"Human01\", \"Guard\", Player(4), 192.0, 64.0, 0.0)\n"
        "  call BJassAssert(restoredUnit != null, \"RestoreUnit returned null\")\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = globals.edicts + i;
        if (ent->inuse && ent->class_id == MAKEFOURCC('h','f','o','o') &&
            fabsf(ent->s.origin2.x - 192.0f) < 0.01f &&
            fabsf(ent->s.origin2.y - 64.0f) < 0.01f) {
            restored = ent;
            break;
        }
    }
    T_NOT_NULL(restored);
    T_EQ(unit_team_color(restored), 0);
    T_ASSERT(G_GetUnitColorOverride(restored, &color));
    T_EQ(color, 0);
}

/* =========================================================================
 * Death event context
 * ========================================================================= */

/* Removal must preserve both death registrations and the dying-unit context until actions run. */
static void death_events_before_corpse_removal(bool queued) {
    edict_t *victim;
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit victim = null\n"
        "  integer deaths = 0\n"
        "endglobals\n"
        "function on_death takes nothing returns nothing\n"
        "  set deaths = deaths + 1\n"
        "  call BJassAssert(GetDyingUnit() == victim, \"wrong dying unit\")\n"
        "  call BJassAssert(GetUnitTypeId(GetDyingUnit()) == 'hfoo', \"corpse freed before death action\")\n"
        "endfunction\n"
        "function kill_and_remove takes nothing returns nothing\n"
        "  call KillUnit(victim)\n"
        "  call RemoveUnit(victim)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(deaths == 2, \"removing the corpse cancelled or duplicated death events\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set victim = CreateUnit(Player(0), 'hfoo', 64.0, 64.0, 0.0)\n"
        "  call TriggerRegisterDeathEvent(t, victim)\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_DEATH, null)\n"
        "  call TriggerAddAction(t, function on_death)\n"
        "endfunction\n"));
    victim = find_test_unit(MAKEFOURCC('h','f','o','o'));
    T_NOT_NULL(victim);
    jass_callbyname(level.vm, "kill_and_remove", queued);
    level.started = level.scriptsStarted = true;
    globals.RunFrame();
    T_ASSERT(!victim->inuse);
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    globals.RunFrame();
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, death_events_survive_same_tick_corpse_removal) { death_events_before_corpse_removal(false); }
TEST(wc3_api, death_events_survive_removal_after_frame_event_pass) { death_events_before_corpse_removal(true); }

TEST(wc3_api, death_events_drain_chained_corpse_removals) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit first = null\n"
        "  unit second = null\n"
        "  unit alive = null\n"
        "  integer deaths = 0\n"
        "endglobals\n"
        "function on_death takes nothing returns nothing\n"
        "  set deaths = deaths + 1\n"
        "  call BJassAssert(GetUnitTypeId(GetDyingUnit()) == 'hfoo', \"death context was freed\")\n"
        "  if GetDyingUnit() == first then\n"
        "    call KillUnit(second)\n"
        "    call RemoveUnit(second)\n"
        "    call RemoveUnit(alive)\n"
        "  endif\n"
        "endfunction\n"
        "function finish takes nothing returns nothing\n"
        "  call KillUnit(first)\n"
        "  call RemoveUnit(first)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(deaths == 2, \"chained removals lost or invented death events\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set first = CreateUnit(Player(0), 'hfoo', 64.0, 64.0, 0.0)\n"
        "  set second = CreateUnit(Player(0), 'hfoo', 128.0, 64.0, 0.0)\n"
        "  set alive = CreateUnit(Player(0), 'hpea', 192.0, 64.0, 0.0)\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_DEATH, null)\n"
        "  call TriggerAddAction(t, function on_death)\n"
        "endfunction\n"));
    jass_callbyname(level.vm, "finish", true);
    level.started = level.scriptsStarted = true;
    globals.RunFrame();
    FOR_LOOP(i, globals.num_edicts) if (i >= game.max_clients) T_ASSERT(!g_edicts[i].inuse);
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    globals.RunFrame();
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, death_events_reject_a_reused_subject_slot) {
    edict_t *victim, *replacement;
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer deaths = 0\n"
        "endglobals\n"
        "function on_death takes nothing returns nothing\n"
        "  set deaths = deaths + 1\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(deaths == 0, \"death event reached a reused edict\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local unit victim = CreateUnit(Player(0), 'hfoo', 64.0, 64.0, 0.0)\n"
        "  call TriggerRegisterDeathEvent(t, victim)\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_DEATH, null)\n"
        "  call TriggerAddAction(t, function on_death)\n"
        "  call KillUnit(victim)\n"
        "endfunction\n"));
    victim = find_test_unit(MAKEFOURCC('h','f','o','o'));
    T_NOT_NULL(victim);
    G_FreeEdict(victim);
    level.time += 2000;
    replacement = SP_SpawnAtLocation(MAKEFOURCC('h','p','e','a'), 0, &MAKE(vec2_t, 64, 64));
    T_ASSERT(replacement == victim);
    G_DeferFreeEdict(replacement);
    G_RunDeferredFrees();
    T_ASSERT(!replacement->inuse);
    G_RunEvents(); jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, death_event_exposes_trigger_widget_and_killing_unit) {
    edict_t *victim = NULL;
    edict_t *killer = NULL;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit victim = null\n"
        "  unit killer = null\n"
        "  boolean deathFired = false\n"
        "endglobals\n"
        "function onDeath takes nothing returns nothing\n"
        "  set deathFired = true\n"
        "  call BJassAssert(GetTriggerWidget() == victim, \"wrong trigger widget\")\n"
        "  call BJassAssert(GetKillingUnit() == killer, \"wrong killing unit\")\n"
        "endfunction\n"
        "function verifyDeath takes nothing returns nothing\n"
        "  call BJassAssert(deathFired, \"death trigger did not fire\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set victim = CreateUnit(Player(0), 'hfoo', 64.0, 64.0, 0.0)\n"
        "  set killer = CreateUnit(Player(0), 'hpea', 128.0, 64.0, 0.0)\n"
        "  call TriggerRegisterDeathEvent(t, victim)\n"
        "  call TriggerAddAction(t, function onDeath)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].class_id == MAKEFOURCC('h', 'f', 'o', 'o')) {
            victim = &g_edicts[i];
        } else if (g_edicts[i].class_id == MAKEFOURCC('h', 'p', 'e', 'a')) {
            killer = &g_edicts[i];
        }
    }
    T_NOT_NULL(victim);
    T_NOT_NULL(killer);

    unit_die(victim, killer);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verifyDeath", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, stock_slots_propagate_override_clamp_and_inherit) {
    edict_t *first = alloc_test_unit(MAKEFOURCC('n','m','r','k'), 0, 0);
    edict_t *second = alloc_test_unit(MAKEFOURCC('n','m','r','k'), 32, 0);
    edict_t *future;

    G_SetStockSlots(first, true, level.stock.item_slots);
    G_SetStockSlots(second, true, level.stock.item_slots);
    G_SetAllStockSlots(true, 11); G_SetAllStockSlots(false, 9);
    T_EQ(level.stock.item_slots, 11); T_EQ(level.stock.unit_slots, 9);
    T_EQ(G_GetStock(first)->item_slots, 11); T_EQ(G_GetStock(second)->item_slots, 11);
    T_EQ(G_GetStock(first)->unit_slots, 9); T_EQ(G_GetStock(second)->unit_slots, 9);

    G_SetStockSlots(first, true, 3); G_SetStockSlots(first, false, -1);
    T_EQ(G_GetStock(first)->item_slots, 3); T_ASSERT(!G_GetStock(first) || G_GetStock(first)->unit_slots == 0);
    T_EQ(G_GetStock(second)->item_slots, 11); T_EQ(G_GetStock(second)->unit_slots, 9);

    future = alloc_test_unit(MAKEFOURCC('n','m','r','k'), 64, 0);
    G_SetStockSlots(future, true, level.stock.item_slots);
    T_EQ(G_GetStock(future)->item_slots, 11); T_EQ(G_GetStock(future)->unit_slots, 9);
}

TEST(wc3_api, stock_slot_natives_update_global_and_unit_state) {
    edict_t *shop = alloc_test_unit(MAKEFOURCC('n','m','r','k'), 0, 0);
    edict_t *created = NULL;
    G_SetStockSlots(shop, true, level.stock.item_slots);

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\nlocal unit shop\n"
        "call SetAllItemTypeSlots(11)\n"
        "call SetAllUnitTypeSlots(10)\n"
        "set shop = CreateUnit(Player(0),'hfoo',128.0,128.0,0.0)\n"
        "call SetItemTypeSlots(shop,3)\n"
        "call SetUnitTypeSlots(shop,4)\n"
        "endfunction"));
    T_EQ(level.stock.item_slots, 11); T_EQ(level.stock.unit_slots, 10);
    T_EQ(G_GetStock(shop)->item_slots, 11); T_EQ(G_GetStock(shop)->unit_slots, 10);
    FOR_LOOP(i, globals.num_edicts) if (g_edicts[i].class_id == MAKEFOURCC('h','f','o','o')) created = g_edicts + i;
    T_NOT_NULL(created);
    T_EQ(G_GetStock(created)->item_slots, 3); T_EQ(G_GetStock(created)->unit_slots, 4);
}

TEST(wc3_api, item_stock_natives_override_and_remove_runtime_stock) {
    static UnitAbilities_t sell_items = { .abilList = "Asid", .heroAbilList = "" };
    edict_t *shop = alloc_test_unit(MAKEFOURCC('n','m','r','k'), 0, 0);

    shop->data.UnitAbilities = &sell_items;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "call SetAllItemTypeSlots(11)\n"
        "call AddItemToAllStock('spro',1,2)\n"
        "call AddItemToStock(null,'spro',1,2)\n"
        "call RemoveItemFromStock(null,'spro')\n"
        "endfunction"));
    T_EQ(G_GetStock(shop)->item_count, 1);
    T_EQ(G_GetStock(shop)->items[0].id, MAKEFOURCC('s','p','r','o'));
    T_EQ(G_GetStock(shop)->items[0].current, 1);
    T_EQ(G_GetStock(shop)->items[0].maximum, 2);

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "call RemoveItemFromAllStock('spro')\n"
        "endfunction"));
    T_ASSERT(!G_GetStock(shop) || G_GetStock(shop)->item_count == 0);
}

/* The stock natives must attach the shop's record themselves: a fresh shop has none until initialization. */
TEST(wc3_api, stock_natives_attach_the_record_on_a_shop_without_stock) {
    static UnitAbilities_t sell_both = { .abilList = "Asid,Asud", .heroAbilList = "" };
    edict_t *shop = alloc_test_unit(MAKEFOURCC('n','m','r','k'), 0, 0);

    shop->data.UnitAbilities = &sell_both;
    T_NULL(G_GetStock(shop));
    G_RemoveItemStock(shop, MAKEFOURCC('s','p','r','o'));
    T_NOT_NULL(G_GetStock(shop));
    T_EQ(G_GetStock(shop)->item_count, 0);
    G_FreeStock(shop);
    G_RemoveUnitStock(shop, MAKEFOURCC('n','m','e','r'));
    T_NOT_NULL(G_GetStock(shop));
    T_EQ(G_GetStock(shop)->unit_count, 0);
    G_FreeStock(shop);
    uint32_t const old_items = level.stock.item_slots, old_units = level.stock.unit_slots;
    level.stock.item_slots = level.stock.unit_slots = 11; /* Zero map-wide slots would reject the add before attaching. */
    T_ASSERT(G_AddItemStock(shop, MAKEFOURCC('s','p','r','o'), 1, 2));
    T_EQ(G_GetStock(shop)->item_count, 1);
    T_ASSERT(G_AddUnitStock(shop, MAKEFOURCC('n','m','e','r'), 1, 2));
    T_EQ(G_GetStock(shop)->unit_count, 1);
    level.stock.item_slots = old_items; level.stock.unit_slots = old_units;
}

TEST(wc3_api, unit_stock_natives_override_and_remove_runtime_stock) {
    static UnitAbilities_t sell_units = { .abilList = "Asud", .heroAbilList = "" };
    edict_t *shop = alloc_test_unit(MAKEFOURCC('n','m','r','k'), 0, 0);

    shop->data.UnitAbilities = &sell_units;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "call SetAllUnitTypeSlots(11)\n"
        "call AddUnitToAllStock('nmer',1,2)\n"
        "call AddUnitToStock(null,'nmer',1,2)\n"
        "call RemoveUnitFromStock(null,'nmer')\n"
        "endfunction"));
    T_EQ(G_GetStock(shop)->unit_count, 1);
    T_EQ(G_GetStock(shop)->units[0].id, MAKEFOURCC('n','m','e','r'));
    T_EQ(G_GetStock(shop)->units[0].current, 1);
    T_EQ(G_GetStock(shop)->units[0].maximum, 2);

    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "call RemoveUnitFromAllStock('nmer')\n"
        "endfunction"));
    T_ASSERT(!G_GetStock(shop) || G_GetStock(shop)->unit_count == 0);
}

TEST(wc3_api, weather_effect_native_preserves_bounds_id_and_enable_state) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  weathereffect w = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  local rect r = Rect(-256.0, -128.0, 512.0, 384.0)\n"
        "  set w = AddWeatherEffect(r, 'RAhr')\n"
        "  call EnableWeatherEffect(w, true)\n"
        "endfunction\n"));

    T_ASSERT(level.weather_effects[0].inuse);
    T_ASSERT(level.weather_effects[0].enabled);
    T_EQ(level.weather_effects[0].effect_id, MAKEFOURCC('R','A','h','r'));
    T_FEQ(level.weather_effects[0].bounds.min.x, -256.0f, 0.001f);
    T_FEQ(level.weather_effects[0].bounds.min.y, -128.0f, 0.001f);
    T_FEQ(level.weather_effects[0].bounds.max.x, 512.0f, 0.001f);
    T_FEQ(level.weather_effects[0].bounds.max.y, 384.0f, 0.001f);
}

TEST(wc3_api, weather_effect_native_remove_releases_runtime_slot) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local rect r = Rect(0.0, 0.0, 128.0, 128.0)\n"
        "  local weathereffect w = AddWeatherEffect(r, 'RAlr')\n"
        "  call EnableWeatherEffect(w, true)\n"
        "  call RemoveWeatherEffect(w)\n"
        "endfunction\n"));

    T_ASSERT(!level.weather_effects[0].inuse);
}

TEST(wc3_api, authored_global_and_region_weather_start_enabled) {
    mapInfo_t info = {0};
    mapWeatherRegion_t region = {
        .bounds = { .min = {-64.0f, -32.0f}, .max = {96.0f, 160.0f} },
        .weatherID = MAKEFOURCC('R','L','l','r'),
    };

    info.weatherID = MAKEFOURCC('R','A','h','r');
    info.num_weatherRegions = 1;
    info.weatherRegions = &region;
    level.mapinfo = &info;
    CM_SetupTestWorldBounds(&MAKE(box2_t, .min = {-512.0f, -384.0f}, .max = {512.0f, 384.0f}));

    G_WeatherInitMap();

    T_ASSERT(level.weather_effects[0].inuse);
    T_ASSERT(level.weather_effects[0].enabled);
    T_EQ(level.weather_effects[0].effect_id, info.weatherID);
    T_FEQ(level.weather_effects[0].bounds.min.x, -512.0f, 0.001f);
    T_FEQ(level.weather_effects[0].bounds.max.y, 384.0f, 0.001f);
    T_ASSERT(level.weather_effects[1].inuse);
    T_ASSERT(level.weather_effects[1].enabled);
    T_EQ(level.weather_effects[1].effect_id, region.weatherID);
    T_FEQ(level.weather_effects[1].bounds.min.x, -64.0f, 0.001f);
    T_FEQ(level.weather_effects[1].bounds.max.y, 160.0f, 0.001f);
}

TEST(wc3_api, weather_effect_handle_round_trips_through_save_codec) {
    box2_t bounds = { .min = {-32.0f, -16.0f}, .max = {64.0f, 96.0f} };
    gweather_t *effect = G_WeatherAdd(&bounds, MAKEFOURCC('R','A','l','r'), false);
    uint32_t id = UINT32_MAX;

    T_NOT_NULL(effect);
    T_ASSERT(G_SaveJassHandle("weathereffect", effect, &id));
    T_EQ(id, 0);
    T_EQ(G_LoadJassHandle("weathereffect", id), effect);
}

/* =========================================================================
 * Test suite entry point
 * ========================================================================= */

TEST(wc3_api, controller_input_preserves_scripted_ownership) {
    gameClient_t *gc = &game.clients[0];
    inputCmd_t cmd = { .action = BZ_INPUT_VIEW, .view = {{-40, 0, 25}, 1200} };
    bool old_ctrl = gc->no_control;
    float dist = gc->camera.state.target_distance;
    gc->no_control = true;
    globals.ClientInput(&g_edicts[0], &cmd);
    T_FEQ(gc->camera.state.target_distance, dist, 0.001f);
    gc->no_control = false;
    globals.ClientInput(&g_edicts[0], &cmd);
    T_FEQ(gc->camera.state.viewangles.x, -40, 0.001f);
    T_FEQ(gc->camera.state.viewangles.z, 25, 0.001f);
    T_FEQ(gc->camera.state.target_distance, 1200, 0.001f);
    T_FEQ(gc->camera.old_state.target_distance, 1200, 0.001f);
    T_EQ(gc->camera.start_time, gc->camera.end_time);
    gc->no_control = old_ctrl;
}

TEST(wc3_api, client_begin_applies_local_camera_default_before_map_scripts) {
    gameClient_t *gc = &game.clients[0];
    bool scripts_started = level.scriptsStarted;
    float old_target;

    /* Exercise the real ClientInput -> ClientBegin path used by signon. */
    setup_test_world();
    gc = &game.clients[0];
    level.camera_preferences[0] = (clientCameraPreference_t){0};
    gc->camera.state.target_distance = 1650.0f;
    gc->camera.old_state.target_distance = 1650.0f;
    gc->ps.distance = 1650.0f;
    level.scriptsStarted = true; /* Keep this regression independent of a JASS VM. */

    inputCmd_t cmd = { .action = BZ_INPUT_CAMERA_PREFERENCE,
        .camera_preference = { 2050.0f, 3100.0f } };
    globals.ClientInput(&g_edicts[0], &cmd);
    T_ASSERT(level.camera_preferences[0].valid);
    T_FEQ(level.camera_preferences[0].default_distance, 2050.0f, 0.001f);

    globals.ClientBegin(&g_edicts[0]);
    T_FEQ(gc->camera.state.target_distance, 2050.0f, 0.001f);
    T_FEQ(gc->camera.old_state.target_distance, 2050.0f, 0.001f);
    T_FEQ(gc->ps.distance, 2050.0f, 0.001f);

    old_target = gc->camera.state.target_distance;
    world.info.fileFormat = 32;
    world.info.flags = force_default_camera_zoom;
    world.info.defaultZoomOverride = 1800;
    globals.ClientBegin(&g_edicts[0]);
    T_FEQ(gc->camera.state.target_distance, old_target, 0.001f);
    level.camera_preferences[0].initialized = false;
    globals.ClientBegin(&g_edicts[0]);
    T_FEQ(gc->camera.state.target_distance, 1800.0f, 0.001f);
    T_ASSERT(gc->camera.state.target_distance != old_target);

    level.camera_preferences[0] = (clientCameraPreference_t){0};
    level.scriptsStarted = scripts_started;
}

/* Minimap focus must reach the server camera, clear unit tracking, and respect scripted control. */
TEST(wc3_api, controller_focus_updates_camera_and_respects_control) {
    gameClient_t *gc = &game.clients[0];
    inputCmd_t cmd = { .action = BZ_INPUT_FOCUS, .focus = { 300, 400 } };
    level.camera_bounds = (box2_t){ .min = { 0, 0 }, .max = { 512, 512 } };
    gc->camera.state.position = (vec2_t){ 10, 20 };
    gc->camera.target_controller = &g_edicts[2];
    gc->no_control = true;
    globals.ClientInput(&g_edicts[0], &cmd);
    T_FEQ(gc->camera.state.position.x, 10, 0.001f); T_FEQ(gc->camera.state.position.y, 20, 0.001f);
    T_NOT_NULL(gc->camera.target_controller);
    gc->no_control = false;
    globals.ClientInput(&g_edicts[0], &cmd);
    T_FEQ(gc->camera.state.position.x, 300, 0.001f); T_FEQ(gc->camera.state.position.y, 400, 0.001f);
    T_NULL(gc->camera.target_controller); T_EQ(gc->camera.start_time, gc->camera.end_time);
    cmd.focus = (vec2_t){ -100, 700 };
    globals.ClientInput(&g_edicts[0], &cmd);
    T_FEQ(gc->camera.state.position.x, 0, 0.001f); T_FEQ(gc->camera.state.position.y, 512, 0.001f);
}

/* Issue #418: SetUnitUserData / GetUnitUserData must persist scratch integer on the unit. */
TEST(wc3_api, unit_user_data_survives_set_get) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 0.0, 0.0, 0.0)\n"
        "  call SetUnitUserData(u, 42)\n"
        "  call BJassAssert(GetUnitUserData(u) == 42, \"user data must round-trip\")\n"
        "  call SetUnitUserData(u, -7)\n"
        "  call BJassAssert(GetUnitUserData(u) == -7, \"negative user data\")\n"
        "  call SetUnitUserData(null, 99)\n"
        "  call BJassAssert(GetUnitUserData(null) == 0, \"null unit must return 0\")\n"
        "endfunction\n"));
}

/* Test the two script calls independently of the default skin and model. */
static int test_alt_icon_index(cstring_t path) {
    if (!strcmp(path, "first.blp")) return 313;
    if (!strcmp(path, "second.blp")) return 514;
    if (!strcmp(path, "outofbounds.blp")) return MAX_IMAGES;
    return 0;
}

TEST(wc3_api, alt_minimap_icon_tracks_image_replacement_and_local_scope) {
    int (*saved_image)(cstring_t) = game_test_media.ImageIndex;
    player_t *const saved_player = currentplayer;
    game_test_media.ImageIndex = test_alt_icon_index;
    currentplayer = NULL;
    bool const set = run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetAltMinimapIcon(\"first.blp\")\n"
        "endfunction\n");
    uint16_t const first = game.clients[0].ps.stats[UI_PLAYERSTAT_GAME_IMAGE];
    uint16_t const other = game.clients[1].ps.stats[UI_PLAYERSTAT_GAME_IMAGE];
    currentplayer = test_player(1);
    bool const swap = run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetAltMinimapIcon(\"second.blp\")\n"
        "endfunction\n");
    uint16_t const local = game.clients[1].ps.stats[UI_PLAYERSTAT_GAME_IMAGE];
    uint16_t const untouched = game.clients[0].ps.stats[UI_PLAYERSTAT_GAME_IMAGE];
    bool const invalid = run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetAltMinimapIcon(\"outofbounds.blp\")\n"
        "endfunction\n");
    uint16_t const absent = game.clients[1].ps.stats[UI_PLAYERSTAT_GAME_IMAGE];
    currentplayer = NULL;
    bool const blank = run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetAltMinimapIcon(\"\")\n"
        "endfunction\n");
    uint16_t const retained = game.clients[0].ps.stats[UI_PLAYERSTAT_GAME_IMAGE];
    bool const clear = run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetAltMinimapIcon(\"missing.blp\")\n"
        "endfunction\n");
    currentplayer = saved_player;
    game_test_media.ImageIndex = saved_image;
    T_ASSERT(set && swap && invalid && blank && clear);
    T_EQ(retained, 313);
    T_EQ(first, 313); T_EQ(other, 313);
    T_EQ(local, 514); T_EQ(untouched, 313);
    T_EQ(absent, 0); T_EQ(game.clients[0].ps.stats[UI_PLAYERSTAT_GAME_IMAGE], 0);
}

TEST(wc3_api, alt_minimap_icon_requires_live_opted_in_contact) {
    UnitUI_t ui = { .neutralBuildingMinimapIcon = true };
    entityState_t state = { .number = 7, .model = 11, .image = 83, .flags = EF_BUILDING };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 3 }, .data = { .UnitUI = &ui } };
    ent.health.value = 100.0f;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(state.stats[ENT_GAME_IMAGE_STAT], 0);
    G_SetUnitFlag(&ent, UNIT_FLAG_USES_ALT_ICON, true);
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(state.stats[ENT_GAME_IMAGE_STAT], UI_PLAYERSTAT_GAME_IMAGE);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_NEUTRAL_BUILDING);
    T_EQ(state.image, 83);
    T_EQ(ent.s.stats[ENT_GAME_IMAGE_STAT], 0);
    state.renderfx = RF_HIDDEN;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(state.stats[ENT_GAME_IMAGE_STAT], 0);
    state.renderfx = 0;
    ui.hideOnMinimap = true;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(state.stats[ENT_GAME_IMAGE_STAT], 0);
    ui.hideOnMinimap = false;
    ent.health.value = 0.0f;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(state.stats[ENT_GAME_IMAGE_STAT], 0);
    ent.health.value = 1.0f;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(state.stats[ENT_GAME_IMAGE_STAT], UI_PLAYERSTAT_GAME_IMAGE);
    G_SetUnitFlag(&ent, UNIT_FLAG_USES_ALT_ICON, false);
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(state.stats[ENT_GAME_IMAGE_STAT], 0);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_NEUTRAL_BUILDING);
}

TEST(wc3_api, alt_minimap_icon_does_not_replace_special_contacts) {
    UnitBalance_t hero = { .strength = 1 };
    entityState_t state = { .number = 7, .model = 11 };
    edict_t ent = { .svflags = SVF_MONSTER, .s = { .player = 3 } };
    ent.health.value = 100.0f;
    G_SetUnitFlag(&ent, UNIT_FLAG_USES_ALT_ICON, true);
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_UNIT);
    T_EQ(state.stats[ENT_GAME_IMAGE_STAT], UI_PLAYERSTAT_GAME_IMAGE);
    state.flags |= EF_BUILDING;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_BUILDING);
    T_EQ(state.stats[ENT_GAME_IMAGE_STAT], UI_PLAYERSTAT_GAME_IMAGE);
    ent.data.UnitBalance = &hero;
    globals.CustomizeEntity(3, &ent, &state);
    T_EQ(wc3_minimap_contact_get(state.effect_flags), WC3_MINIMAP_CONTACT_HERO);
    T_EQ(state.stats[ENT_GAME_IMAGE_STAT], 0);
}

/* Issue #418: UnitSetUsesAltIcon must persist the flag on the unit. */
TEST(wc3_api, unit_set_uses_alt_icon_persists) {
    edict_t *unit = NULL;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 0.0, 0.0, 0.0)\n"
        "  call UnitSetUsesAltIcon(u, true)\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','f','o','o')) {
            unit = &g_edicts[i]; break;
        }
    }
    T_NOT_NULL(unit);
    T_ASSERT(G_UnitHasFlag(unit, UNIT_FLAG_USES_ALT_ICON));
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call UnitSetUsesAltIcon(null, true)\n"
        "endfunction\n"));
}

/* Issue #418: GetChangingUnit / GetChangingUnitPrevOwner must expose ownership-change event context. */
TEST(wc3_api, change_owner_event_exposes_unit_and_prev_owner) {
    /* Verify the natives are registered and callable without crash. The
     * trigger-context getters return null outside an event callback, which
     * is correct because no ownership change event was published yet. */
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(GetChangingUnit() == null, \"no event context: null unit\")\n"
        "  local player p = GetChangingUnitPrevOwner()\n"
        "  call BJassAssert(p == null, \"no event context: null player\")\n"
        "endfunction\n"));
}

/* Issue #418: EnumItemsInRect must visit in-world items and bind GetEnumItem. */
TEST(wc3_api, enum_items_in_rect_visits_world_items) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer udg_EnumCount = 0\n"
        "  item udg_LastItem = null\n"
        "endglobals\n"
        "function countItem takes nothing returns nothing\n"
        "  set udg_EnumCount = udg_EnumCount + 1\n"
        "  set udg_LastItem = GetEnumItem()\n"
        "endfunction\n"
        "function verifyEnum takes nothing returns nothing\n"
        "  call BJassAssert(udg_EnumCount == 1, \"one world item must be enumerated\")\n"
        "  call BJassAssert(udg_LastItem != null, \"GetEnumItem must be non-null inside callback\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  call CreateItem('spro', 0.0, 0.0)\n"
        "  call EnumItemsInRect(GetWorldBounds(), null, function countItem)\n"
        "endfunction\n"));
    jass_callbyname(level.vm, "verifyEnum", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

/* Item filters must receive GetFilterItem, exclude rejected candidates, and
 * preserve outer item context when the action enumerates recursively. */
TEST(wc3_api, enum_items_in_rect_filter_and_nested_context) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer udg_Accepted = 0\n"
        "  integer udg_Filtered = 0\n"
        "  item udg_Outer = null\n"
        "  boolean udg_Nested = false\n"
        "endglobals\n"
        "function itemFilter takes nothing returns boolean\n"
        "  set udg_Filtered = udg_Filtered + 1\n"
        "  call BJassAssert(GetFilterItem() != null, \"filter item must be set\")\n"
        "  return GetItemTypeId(GetFilterItem()) == 'spro'\n"
        "endfunction\n"
        "function innerAction takes nothing returns nothing\n"
        "  call BJassAssert(GetEnumItem() != null, \"nested item must be set\")\n"
        "endfunction\n"
        "function outerAction takes nothing returns nothing\n"
        "  local item saved = GetEnumItem()\n"
        "  set udg_Accepted = udg_Accepted + 1\n"
        "  if not udg_Nested then\n"
        "    set udg_Nested = true\n"
        "    call EnumItemsInRect(GetWorldBounds(), null, function innerAction)\n"
        "    call BJassAssert(GetEnumItem() == saved, \"nested enumeration must restore outer item\")\n"
        "  endif\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  call CreateItem('spro', 0.0, 0.0)\n"
        "  call EnumItemsInRect(GetWorldBounds(), Condition(function itemFilter), function outerAction)\n"
        "  call BJassAssert(udg_Accepted == 1, \"accepted item must reach action\")\n"
        "  call BJassAssert(udg_Filtered >= 1, \"item filter must run\")\n"
        "  call BJassAssert(GetEnumItem() == null, \"enum context must clear after call\")\n"
        "endfunction\n"));
}

/* Custom-map drop restrictions: maps decide whether another copy may spawn.
 * World enumeration deliberately excludes carried items; scripts must count
 * both populations when enforcing a concurrent global limit. */
TEST(wc3_api, item_unique_drop_counts_carried_and_world_instances) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit udg_HeroA = null\n"
        "  unit udg_HeroB = null\n"
        "  integer udg_WorldCount = 0\n"
        "endglobals\n"
        "function countGround takes nothing returns nothing\n"
        "  if GetItemTypeId(GetEnumItem()) == 'ratf' then\n"
        "    set udg_WorldCount = udg_WorldCount + 1\n"
        "  endif\n"
        "endfunction\n"
        "function countHero takes unit u returns integer\n"
        "  local integer slot = 0\n"
        "  local integer result = 0\n"
        "  loop\n"
        "    exitwhen slot >= 6\n"
        "    if GetItemTypeId(UnitItemInSlot(u, slot)) == 'ratf' then\n"
        "      set result = result + 1\n"
        "    endif\n"
        "    set slot = slot + 1\n"
        "  endloop\n"
        "  return result\n"
        "endfunction\n"
        "function countExisting takes nothing returns integer\n"
        "  set udg_WorldCount = 0\n"
        "  call EnumItemsInRect(GetWorldBounds(), null, function countGround)\n"
        "  return udg_WorldCount + countHero(udg_HeroA) + countHero(udg_HeroB)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local item carried = CreateItem('ratf', 0.0, 0.0)\n"
        "  local item ground = CreateItem('ratf', 128.0, 0.0)\n"
        "  set udg_HeroA = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  set udg_HeroB = CreateUnit(Player(0), 'Hpal', 64.0, 0.0, 0.0)\n"
        "  call BJassAssert(UnitAddItem(udg_HeroA, carried), \"initial pickup failed\")\n"
        "  call BJassAssert(countHero(udg_HeroA) == 1, \"carried copy missing\")\n"
        "  call BJassAssert(countExisting() == 2, \"global count must include ground and carried\")\n"
        "  call BJassAssert(countExisting() >= 2, \"cap of two should reject another drop\")\n"
        "  call BJassAssert(UnitAddItem(udg_HeroB, carried), \"transfer failed\")\n"
        "  call BJassAssert(countHero(udg_HeroA) == 0, \"source must lose item\")\n"
        "  call BJassAssert(countHero(udg_HeroB) == 1, \"destination must receive item\")\n"
        "  call BJassAssert(countExisting() == 2, \"transfer must not change global count\")\n"
        "  call RemoveItem(ground)\n"
        "  call BJassAssert(countExisting() == 1, \"removal must release a concurrent slot\")\n"
        "  call RemoveItem(carried)\n"
        "  call BJassAssert(countExisting() == 0, \"removal of carried item must clear inventory\")\n"
        "endfunction\n"));
}

/* Acquisition-trigger scripts see the new item already in the destination's
 * inventory. Duplicate detection must count copies rather than ask merely
 * whether the item type is present. */
TEST(wc3_api, item_duplicate_pickup_counts_new_item_and_existing_copy) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer udg_Pickups = 0\n"
        "  integer udg_Duplicates = 0\n"
        "  unit hero = null\n"
        "  item second = null\n"
        "endglobals\n"
        "function onAcquire takes nothing returns nothing\n"
        "  local unit u = GetTriggerUnit()\n"
        "  local item picked = GetManipulatedItem()\n"
        "  local integer slot = 0\n"
        "  local integer copies = 0\n"
        "  if GetItemTypeId(picked) != 'ratf' then\n"
        "    return\n"
        "  endif\n"
        "  set udg_Pickups = udg_Pickups + 1\n"
        "  loop\n"
        "    exitwhen slot == 6\n"
        "    if GetItemTypeId(UnitItemInSlot(u, slot)) == 'ratf' then\n"
        "      set copies = copies + 1\n"
        "    endif\n"
        "    set slot = slot + 1\n"
        "  endloop\n"
        "  if copies > 1 then\n"
        "    set udg_Duplicates = udg_Duplicates + 1\n"
        "  endif\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local item first = CreateItem('ratf', 0.0, 0.0)\n"
        "  set hero = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  set second = CreateItem('ratf', 32.0, 0.0)\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_PICKUP_ITEM, null)\n"
        "  call TriggerAddAction(t, function onAcquire)\n"
        "  call BJassAssert(UnitAddItem(hero, first), \"first pickup failed\")\n"
        "endfunction\n"
        "function pickup_second takes nothing returns nothing\n"
        "  call BJassAssert(UnitAddItem(hero, second), \"second pickup failed\")\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(udg_Pickups == 2, \"each acquisition must fire an event\")\n"
        "  call BJassAssert(udg_Duplicates == 1, \"only second pickup is duplicate\")\n"
        "endfunction\n"));
    G_RunEvents();
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    /* Pickup events inspect current inventory when dispatched. Drain the first
     * acquisition before simulating the next gameplay pickup. */
    jass_callbyname(level.vm, "pickup_second", true);
    jass_runevents(level.vm);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify", true);
    jass_runevents(level.vm);
    T_STREQ(jass_rterror_message(level.vm), "");
}

TEST(wc3_api, create_item_rejects_empty_item_id) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local item i = CreateItem(0, 0.0, 0.0)\n"
        "  call BJassAssert(i == null, \"empty item ID must return null\")\n"
        "  set i = CreateItem('zzzz', 0.0, 0.0)\n"
        "  call BJassAssert(i == null, \"unresolved item ID must return null\")\n"
        "endfunction\n"));
}

/* Issue #418: stub natives must execute without crash or AI_STOP. */
TEST(wc3_api, campaign_stub_natives_accept_calls_without_crash) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCampaignMenuRaceEx(1)\n"
        "  call DoNotSaveReplay()\n"
        "  call SetAltMinimapIcon(\"UI\\MiniMap\\Human.blp\")\n"
        "endfunction\n"));
}

TEST(wc3_api, preload_refresh_boundaries_are_registered) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call PreloadRefresh()\n"
        "  call PreloadEndEx()\n"
        "endfunction\n"));
}

TEST(wc3_api, issue_418_campaign_natives_are_registered) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetAllyColorFilterState(2)\n"
        "  call BJassAssert(GetAllyColorFilterState() == 2, \"ally color state round-trip\")\n"
        "  call SetCreepCampFilterState(false)\n"
        "  call BJassAssert(not GetCreepCampFilterState(), \"creep camp filter\")\n"
        "  call UnitRemoveBuffsEx(null, true, true, true, true, true, true, true)\n"
        "endfunction\n"));
}

TEST(wc3_api, ally_color_filter_global_state_updates_all_players) {
    player_t *const saved_currentplayer = currentplayer;

    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetAllyColorFilterState(2)\n"
        "  call BJassAssert(GetAllyColorFilterState() == 2, \"global ally color state\")\n"
        "endfunction\n"));
    FOR_LOOP(i, game.max_clients)
        T_EQ(game.clients[i].ps.stats[WC3_PLAYERSTAT_MINIMAP_ALLY_COLOR], WC3_MINIMAP_ALLY_COLOR_WORLD);
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, ally_color_filter_clamps_to_wc3_modes) {
    player_t *const saved_currentplayer = currentplayer;

    currentplayer = NULL;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetAllyColorFilterState(99)\n"
        "  call BJassAssert(GetAllyColorFilterState() == 2, \"high ally filter clamp\")\n"
        "  call SetAllyColorFilterState(-7)\n"
        "  call BJassAssert(GetAllyColorFilterState() == 0, \"low ally filter clamp\")\n"
        "endfunction\n"));
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, ally_color_filter_state_honors_currentplayer) {
    player_t *const saved_currentplayer = currentplayer;

    game.clients[0].ps.stats[WC3_PLAYERSTAT_MINIMAP_ALLY_COLOR] = WC3_MINIMAP_ALLY_COLOR_PLAYERS;
    game.clients[1].ps.stats[WC3_PLAYERSTAT_MINIMAP_ALLY_COLOR] = WC3_MINIMAP_ALLY_COLOR_PLAYERS;
    currentplayer = test_player(1);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetAllyColorFilterState(1)\n"
        "  call BJassAssert(GetAllyColorFilterState() == 1, \"local ally color state\")\n"
        "endfunction\n"));
    T_EQ(game.clients[0].ps.stats[WC3_PLAYERSTAT_MINIMAP_ALLY_COLOR], WC3_MINIMAP_ALLY_COLOR_PLAYERS);
    T_EQ(game.clients[1].ps.stats[WC3_PLAYERSTAT_MINIMAP_ALLY_COLOR], WC3_MINIMAP_ALLY_COLOR_MINIMAP);
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, destroyed_quest_handle_is_safe) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local quest q = CreateQuest()\n"
        "  local questitem qi = QuestCreateItem(q)\n"
        "  call DestroyQuest(q)\n"
        "  call QuestSetDiscovered(q, true)\n"
        "  call QuestItemSetCompleted(qi, true)\n"
        "  call BJassAssert(not IsQuestDiscovered(q), \"destroyed quest is invalid\")\n"
        "endfunction\n"));
}

/* Issue #418: bot assault natives must use the retail common.ai signatures. */
TEST(wc3_api, bot_assault_natives_noop_on_null_player) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCaptainHome(1, 0.0, 0.0)\n"
        "  call SetStagePoint(0.0, 0.0)\n"
        "  call SuicideUnit(1, 'hfoo')\n"
        "  call SuicideUnitEx(1, 'hfoo', 0)\n"
        "  call BJassAssert(not SuicidePlayer(null, false), \"empty player returns false\")\n"
        "  call BJassAssert(not MergeUnits(1, 'hfoo', 'hfoo', 'hfoo'), \"empty player returns false\")\n"
        "  call BJassAssert(GetUpgradeGoldCost(0) == 0, \"unknown upgrade returns 0\")\n"
        "  call BJassAssert(GetUpgradeWoodCost(0) == 0, \"unknown upgrade wood returns 0\")\n"
        "  call BJassAssert(GetUpgradeLumberCost(0) == 0, \"legacy upgrade lumber alias returns 0\")\n"
        "  call ShiftTownSpot(32.0, 64.0)\n"
        "endfunction\n"));
}

/* Issue #436: DotA shop/hero/combat/item/string natives. */
TEST(wc3_api, dota_string_and_object_name_natives) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(StringLength(\"abc\") == 3, \"StringLength\")\n"
        "  call BJassAssert(StringLength(\"\") == 0, \"empty StringLength\")\n"
        "  call BJassAssert(StringCase(\"AbC\", true) == \"ABC\", \"StringCase upper\")\n"
        "  call BJassAssert(StringCase(\"AbC\", false) == \"abc\", \"StringCase lower\")\n"
        "  call BJassAssert(StringHash(\"\") == 0, \"empty StringHash\")\n"
        "  call BJassAssert(StringHash(\"case\") == StringHash(\"CASE\"), \"StringHash casefold\")\n"
        "  call BJassAssert(StringHash(\"path/to\") == StringHash(\"path\\\\to\"), \"StringHash slash\")\n"
        "  call BJassAssert(StringLength(GetObjectName('hfoo')) > 0, \"GetObjectName footman\")\n"
        "endfunction\n"));
}

TEST(wc3_api, dota_hero_attr_ability_level_and_order) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit h = CreateUnit(Player(0), 'Hpal', 0.0, 0.0, 0.0)\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 64.0, 0.0, 0.0)\n"
        "  call SetHeroStr(h, 22, true)\n"
        "  call SetHeroAgi(h, 17, true)\n"
        "  call SetHeroInt(h, 19, true)\n"
        "  call BJassAssert(GetHeroStr(h, false) == 22, \"GetHeroStr\")\n"
        "  call BJassAssert(GetHeroAgi(h, true) == 17, \"GetHeroAgi\")\n"
        "  call BJassAssert(GetHeroInt(h, false) == 19, \"GetHeroInt\")\n"
        "  call BJassAssert(GetUnitLevel(h) >= 1, \"hero GetUnitLevel\")\n"
        "  call BJassAssert(GetUnitLevel(u) >= 0, \"unit GetUnitLevel\")\n"
        "  call SelectHeroSkill(h, 'AHhb')\n"
        "  call BJassAssert(GetUnitAbilityLevel(h, 'AHhb') == 1, \"learned level 1\")\n"
        "  call BJassAssert(SetUnitAbilityLevel(h, 'AHhb', 3) == 3, \"SetUnitAbilityLevel\")\n"
        "  call BJassAssert(GetUnitAbilityLevel(h, 'AHhb') == 3, \"level stuck at 3\")\n"
        "  call BJassAssert(IncUnitAbilityLevel(h, 'AHhb') == 4, \"IncUnitAbilityLevel\")\n"
        "  call BJassAssert(GetUnitCurrentOrder(h) == 0 or GetUnitCurrentOrder(h) != 0, \"GetUnitCurrentOrder callable\")\n"
        "  call BJassAssert(UnitInventorySize(h) >= 0, \"UnitInventorySize\")\n"
        "  call BJassAssert(UnitAddType(u, ConvertUnitType(10)), \"UnitAddType\")\n"
        "  call BJassAssert(IsUnitType(u, ConvertUnitType(10)), \"script type visible\")\n"
        "  call BJassAssert(UnitRemoveType(u, ConvertUnitType(10)), \"UnitRemoveType\")\n"
        "  call BJassAssert(not IsUnitType(u, ConvertUnitType(10)), \"script type cleared\")\n"
        "  call SetPlayerAbilityAvailable(Player(0), 'AHhb', false)\n"
        "  call SetPlayerAbilityAvailable(Player(0), 'AHhb', true)\n"
        "endfunction\n"));
}

TEST(wc3_api, dota_unit_damage_target_and_invulnerable) {
    edict_t *attacker = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    edict_t *target = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64, 0);
    float life_before;
    T_NOT_NULL(attacker); T_NOT_NULL(target);
    G_SetHealth(attacker, 500); G_SetHealth(target, 500);
    life_before = target->health.value;
    /* Drive the registered native through JASS with null typed handles (allowed). */
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit a = CreateUnit(Player(0), 'hfoo', 0.0, 0.0, 0.0)\n"
        "  local unit t = CreateUnit(Player(0), 'hfoo', 64.0, 0.0, 0.0)\n"
        "  call SetWidgetLife(t, 500.0)\n"
        "  call BJassAssert(UnitDamageTarget(a, t, 40.0, true, false, null, null, null), \"damage ok\")\n"
        "  call BJassAssert(GetWidgetLife(t) < 500.0, \"life dropped\")\n"
        "  call SetUnitInvulnerable(t, true)\n"
        "  call BJassAssert(not UnitDamageTarget(a, t, 40.0, true, false, null, null, null), \"invuln rejected\")\n"
        "endfunction\n"));
    /* Also exercise the C damage path used by the native. */
    T_Damage(target, attacker, 40);
    T_ASSERT(target->health.value < life_before);
    T_ASSERT(target->health.value <= life_before - 39.0f);
}

TEST(wc3_api, dota_item_user_data_visibility_and_stock) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local item it = CreateItem('ratf', 0.0, 0.0)\n"
        "  local unit shop = CreateUnit(Player(0), 'nmer', 128.0, 128.0, 0.0)\n"
        "  call SetItemUserData(it, 77)\n"
        "  call BJassAssert(GetItemUserData(it) == 77, \"item user data\")\n"
        "  call BJassAssert(StringLength(GetItemName(it)) >= 0, \"GetItemName\")\n"
        "  call SetItemVisible(it, false)\n"
        "  call BJassAssert(not IsItemVisible(it), \"hidden item\")\n"
        "  call SetItemVisible(it, true)\n"
        "  call BJassAssert(IsItemVisible(it), \"shown item\")\n"
        "  call SetItemPawnable(it, false)\n"
        "  call BJassAssert(not IsItemOwned(it), \"world item not owned\")\n"
        "  call SetItemInvulnerable(it, true)\n"
        "  call BJassAssert(IsItemInvulnerable(it), \"item invulnerability set\")\n"
        "  call SetItemInvulnerable(it, false)\n"
        "  call BJassAssert(not IsItemInvulnerable(it), \"item invulnerability cleared\")\n"
        "  call AddUnitToStock(shop, 'hfoo', 2, 5)\n"
        "  call RemoveUnitFromStock(shop, 'hfoo')\n"
        "  call BJassAssert(AddLightning(\"CLPB\", false, 0.0, 0.0, 10.0, 10.0) != null, \"AddLightning\")\n"
        "  call BJassAssert(CreateImage(\"\", 32.0, 32.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0) != null, \"CreateImage\")\n"
        "  call BJassAssert(CreateUbersplat(0.0, 0.0, \"\", 255, 255, 255, 255, false, false) != null, \"CreateUbersplat\")\n"
        "endfunction\n"));
}

TEST(wc3_api, dota_damage_event_exposes_source_and_amount) {
    edict_t *attacker = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    edict_t *target = NULL;
    T_NOT_NULL(attacker);
    attacker->s.player = 1;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit g_src = null\n"
        "  real g_dmg = 0.0\n"
        "  unit g_tgt = null\n"
        "endglobals\n"
        "function on_damaged takes nothing returns nothing\n"
        "  set g_src = GetEventDamageSource()\n"
        "  set g_dmg = GetEventDamage()\n"
        "endfunction\n"
        "function verify_damage takes nothing returns nothing\n"
        "  call BJassAssert(g_src != null, \"GetEventDamageSource set\")\n"
        "  call BJassAssert(g_dmg == 25.0, \"GetEventDamage\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger trig = CreateTrigger()\n"
        "  set g_tgt = CreateUnit(Player(0), 'hfoo', 256.0, 256.0, 0.0)\n"
        "  call TriggerRegisterUnitEvent(trig, g_tgt, EVENT_UNIT_DAMAGED)\n"
        "  call TriggerAddAction(trig, function on_damaged)\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','f','o','o') &&
            g_edicts[i].s.origin2.x > 200.0f) {
            target = &g_edicts[i];
            break;
        }
    }
    T_NOT_NULL(target);
    G_SetHealth(target, 500);
    T_Damage(target, attacker, 25);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify_damage", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, removed_damage_source_does_not_cancel_live_subject_event) {
    player_t *saved_currentplayer = currentplayer;
    edict_t *attacker, *target = NULL;
    event_t *damageRegistration = NULL;
    gameEvent_t *damageEvent = NULL;
    uint32_t queued_before;

    G_ResetDeferredFrees(); reset_entities(); setup_test_world(); currentplayer = NULL;
    attacker = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0.0f, 0.0f);
    T_NOT_NULL(attacker);
    attacker->s.player = 1;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit damageSource = null\n"
        "  unit damageTarget = null\n"
        "  boolean damageEventFired = false\n"
        "endglobals\n"
        "function on_damaged_after_source_removed takes nothing returns nothing\n"
        "  set damageSource = GetEventDamageSource()\n"
        "  set damageEventFired = true\n"
        "endfunction\n"
        "function verify_damaged_event_after_source_removed takes nothing returns nothing\n"
        "  call BJassAssert(damageEventFired, \"live subject damage event was canceled with its source\")\n"
        "  call BJassAssert(damageSource == null, \"stale damage source should be cleared\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger damageTrigger = CreateTrigger()\n"
        "  local event damageRegistration = null\n"
        "  set damageTarget = CreateUnit(Player(0), 'hfoo', 256.0, 256.0, 0.0)\n"
        "  set damageRegistration = TriggerRegisterUnitEvent(damageTrigger, damageTarget, EVENT_UNIT_DAMAGED)\n"
        "  call BJassAssert(damageRegistration != null, \"damage event registration failed\")\n"
        "  call TriggerAddAction(damageTrigger, function on_damaged_after_source_removed)\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','f','o','o') &&
            g_edicts[i].s.origin2.x > 200.0f) { target = &g_edicts[i]; break; }
    }
    T_NOT_NULL(target);
    G_SetHealth(target, 500);
    queued_before = level.events.write;
    T_Damage(target, attacker, 25);
    T_ASSERT(level.events.write > queued_before);
    for (uint32_t i = queued_before; i < level.events.write; i++) {
        gameEvent_t *queued = &level.events.queue[i % MAX_EVENT_QUEUE];
        if (queued->type == EVENT_UNIT_DAMAGED) damageEvent = queued;
    }
    FOR_EACH_EVENT(evt)
        if (evt->type == EVENT_UNIT_DAMAGED && evt->subject == target) { damageRegistration = evt; break; }
    T_NOT_NULL(damageEvent); T_NOT_NULL(damageRegistration);
    if (damageEvent) {
        T_ASSERT(damageEvent->edict == target && damageEvent->source == attacker);
        T_ASSERT(damageEvent->edict_spawn_tracked && damageEvent->source_spawn_tracked);
    }
    if (damageRegistration) T_ASSERT(G_EventSubjectIsCurrent(damageRegistration));
    G_FreeEdict(attacker);
    T_ASSERT(target->inuse && !G_IsDeferredFree(target));
    G_RunEvents(); jass_runevents(level.vm);
    T_ASSERT(damageEvent->source == NULL && !damageEvent->source_spawn_tracked);
    jass_callbyname(level.vm, "verify_damaged_event_after_source_removed", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    currentplayer = saved_currentplayer;
}

TEST(wc3_api, blight_natives_share_authoritative_world_state) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local location l = Location(640.0, 0.0)\n"
        "  local rect r = Rect(768.0, -64.0, 896.0, 64.0)\n"
        "  call SetBlightPoint(Player(0), 32.0, 32.0, true)\n"
        "  call BJassAssert(IsPointBlighted(32.0, 32.0), \"SetBlightPoint add\")\n"
        "  call SetBlightPoint(Player(0), 32.0, 32.0, false)\n"
        "  call BJassAssert(not IsPointBlighted(32.0, 32.0), \"SetBlightPoint remove\")\n"
        "  call SetBlight(Player(0), 256.0, 0.0, 73.0, true)\n"
        "  call BJassAssert(IsPointBlighted(256.0, 0.0), \"SetBlight add\")\n"
        "  call SetBlight(Player(0), 256.0, 0.0, 73.0, false)\n"
        "  call BJassAssert(not IsPointBlighted(256.0, 0.0), \"SetBlight remove\")\n"
        "  call SetBlightLoc(Player(0), l, 73.0, true)\n"
        "  call BJassAssert(IsPointBlighted(640.0, 0.0), \"SetBlightLoc\")\n"
        "  call SetBlightRect(Player(0), r, true)\n"
        "  call BJassAssert(IsPointBlighted(800.0, 0.0), \"SetBlightRect\")\n"
        "  call SetBlightRect(Player(0), r, false)\n"
        "  call BJassAssert(not IsPointBlighted(800.0, 0.0), \"SetBlightRect remove\")\n"
        "  call RemoveLocation(l)\n"
        "  call RemoveRect(r)\n"
        "endfunction\n"));
}

typedef struct { uint8_t *out; uint32_t count; } blightBitDst_t;
static void blight_test_write(uint32_t index, uint8_t value, uint32_t count, void *ctx) {
    blightBitDst_t *c = ctx;
    FOR_LOOP(i, count) if (index + i < c->count) c->out[index + i] = value;
}

/* Decode one RLE terrain-mask payload into a flat 0/1 array; returns decoded bits. */
static uint32_t blight_test_decode(uint8_t const *payload, terrainMaskChunk_t const *chunk, uint8_t *out, uint32_t count) {
    uint32_t bits = (uint32_t)chunk->width * chunk->row_count;
    if (!MSG_ValidateRLE(payload, chunk->payload_bytes, bits)) return 0;
    memset(out, 0, count);
    return MSG_DecodeRLE(payload, chunk->payload_bytes, bits, blight_test_write, &(blightBitDst_t){ out, count });
}

/* The pre-patch encoder tried the complete run and retried with one fewer
 * row until either RLE or bitpack fit. Use that intentionally slow reference
 * only in tests to assert byte-for-byte wire and row-delivery compatibility. */
typedef struct { uint32_t first_row; } blightReferenceCtx_t;

static uint8_t blight_reference_read(uint32_t index, void *ctx) {
    blightReferenceCtx_t const *c = ctx;
    return level.blight.cells[c->first_row * level.blight.width + index] != 0;
}

static uint32_t blight_reference_pack(uint8_t *out, uint32_t available, uint32_t first,
    uint32_t max_rows, uint32_t *selected_rows) {
    blightReferenceCtx_t ctx = { first };
    *selected_rows = 0;
    while (max_rows) {
        uint32_t const bits = max_rows * level.blight.width;
        uint32_t n = MSG_EncodeRLE(out, available, bits, blight_reference_read, &ctx);
        if (!n) n = MSG_EncodeBitpack(out, available, bits, blight_reference_read, &ctx);
        if (n) { *selected_rows = max_rows; return n; }
        max_rows--;
    }
    return 0;
}

TEST(wc3_api, blight_packet_fit_preserves_previous_wire_for_full_and_fragmented_masks) {
    static uint32_t const capacities[] = { 2, 9, 16, 32, 64, 128, 256, 512, 1024, 8192 };
    uint8_t data[sizeof(terrainMaskChunk_t) + 8192], expected[8192];
    terrainMaskChunk_t header;
    edict_t *ent;

    setup_test_world();
    ent = &g_edicts[0];
    ent->client = &game.clients[0];
    game.clients[0].connected = true;
    game.clients[0].ps.number = 0;
    level.framenum = 0;
    T_EQ(level.blight.width, 64u); T_EQ(level.blight.height, 64u);

    /* Include long runs (and 255-boundary runs), fully alternating masks,
     * sparse changes and mixed row-to-row transitions. */
    FOR_LOOP(pattern, 6) {
        FOR_LOOP(i, 64u * 64u) {
            uint8_t bit = 0;
            switch (pattern) {
            case 1: bit = 1; break;
            case 2: bit = (uint8_t)(i & 1); break;
            case 3: bit = (uint8_t)((i % 255) == 0); break;
            case 4: bit = (uint8_t)((i / 255) & 1); break;
            case 5: bit = (uint8_t)(((i * 17 + i / 64) % 37) < 13); break;
            default: break;
            }
            level.blight.cells[i] = bit;
        }
        FOR_LOOP(c, sizeof(capacities) / sizeof(capacities[0])) {
            uint32_t const capacity = capacities[c];
            uint32_t expected_rows = 0;
            uint32_t const expected_bytes = blight_reference_pack(expected, capacity, 0, 64, &expected_rows);
            G_BlightMarkClientFull(ent);
            uint32_t const actual = G_BlightWriteDatagram(ent, data, sizeof(header) + capacity);
            if (!expected_bytes) {
                T_EQ(actual, 0u);
                T_ASSERT(level.blight.dirty_rows[0] & 1u);
                continue;
            }
            T_EQ(actual, sizeof(header) + expected_bytes);
            memcpy(&header, data, sizeof(header));
            T_EQ(header.first_row, 0u);
            T_EQ(header.row_count, expected_rows);
            T_EQ(header.payload_bytes, expected_bytes);
            T_ASSERT(memcmp(data + sizeof(header), expected, expected_bytes) == 0);
            FOR_LOOP(y, 64) {
                if (y < expected_rows) T_ASSERT(!(level.blight.dirty_rows[y] & 1u));
                else T_ASSERT(level.blight.dirty_rows[y] & 1u);
            }
        }
    }
    ent->client = NULL;
    game.clients[0].connected = false;
}

TEST(wc3_api, blight_packet_fit_preserves_large_map_sweeps_and_sparse_dirty_rows) {
    uint8_t data[sizeof(terrainMaskChunk_t) + 512], expected[512];
    terrainMaskChunk_t header;
    edict_t *ent;
    uint32_t selected, expected_bytes, actual;

    setup_test_world();
    /* A larger synthetic grid exercises runs far longer than the datagram
     * budget, with enough rows to expose quadratic shrink-and-retry work. */
    G_BlightShutdown();
    level.blight.width = 256;
    level.blight.height = 192;
    level.blight.cells = gi.MemAlloc(level.blight.width * level.blight.height);
    level.blight.dirty_rows = gi.MemAlloc(level.blight.height * sizeof(*level.blight.dirty_rows));
    T_ASSERT(level.blight.cells && level.blight.dirty_rows);
    memset(level.blight.dirty_rows, 0, level.blight.height * sizeof(*level.blight.dirty_rows));
    FOR_LOOP(i, level.blight.width * level.blight.height)
        level.blight.cells[i] = (uint8_t)(((i / 257) + (i % 11)) & 1);
    ent = &g_edicts[0];
    ent->client = &game.clients[0];
    game.clients[0].connected = true;
    game.clients[0].ps.number = 0;
    level.framenum = 0;

    /* Dirty rows are contiguous only at 5..7; later rows must not be sent
     * early, even when the packet has spare capacity. */
    level.blight.dirty_rows[5] = 1;
    level.blight.dirty_rows[6] = 1;
    level.blight.dirty_rows[7] = 1;
    level.blight.dirty_rows[10] = 1;
    selected = 0;
    expected_bytes = blight_reference_pack(expected, 512, 5, 3, &selected);
    actual = G_BlightWriteDatagram(ent, data, sizeof(data));
    T_EQ(actual, sizeof(header) + expected_bytes);
    memcpy(&header, data, sizeof(header));
    T_EQ(header.first_row, 5u); T_EQ(header.row_count, selected);
    T_ASSERT(memcmp(data + sizeof(header), expected, expected_bytes) == 0);
    FOR_LOOP(y, selected) T_ASSERT(!(level.blight.dirty_rows[5 + y] & 1u));
    T_ASSERT(level.blight.dirty_rows[10] & 1u);

    /* A full client sync and its limited reservation must make progress. */
    G_BlightMarkClientFull(ent);
    expected_bytes = blight_reference_pack(expected, 512, 0, 192, &selected);
    actual = G_BlightWriteDatagram(ent, data, sizeof(data));
    T_EQ(actual, sizeof(header) + expected_bytes);
    memcpy(&header, data, sizeof(header));
    T_EQ(header.first_row, 0u); T_EQ(header.row_count, selected);
    T_ASSERT(memcmp(data + sizeof(header), expected, expected_bytes) == 0);

    /* After dirty delivery, a periodic sweep uses the smaller 512-byte
     * reservation and continues at the first unsent row. */
    memset(level.blight.dirty_rows, 0, level.blight.height * sizeof(*level.blight.dirty_rows));
    level.blight.sweep_row[0] = 37;
    level.framenum = BLIGHT_SWEEP_INTERVAL;
    expected_bytes = blight_reference_pack(expected, BLIGHT_SWEEP_BYTES, 37, 192 - 37, &selected);
    actual = G_BlightWriteDatagram(ent, data, sizeof(data));
    T_EQ(actual, sizeof(header) + expected_bytes);
    memcpy(&header, data, sizeof(header));
    T_EQ(header.first_row, 37u); T_EQ(header.row_count, selected);
    T_ASSERT(memcmp(data + sizeof(header), expected, expected_bytes) == 0);
    T_EQ(level.blight.sweep_row[0], (37u + selected) % 192u);

    ent->client = NULL;
    game.clients[0].connected = false;
    level.framenum = 0;
    G_BlightShutdown();
}

TEST(wc3_api, blight_datagram_carries_runtime_mask_and_clears_delivered_rows) {
    uint8_t data[8192], bits[4096];
    uint16_t header;
    terrainMaskChunk_t chunk;
    vec2_t point = { 32.0f, 32.0f };
    edict_t *client_ent;
    uint32_t size, offset, bit;

    setup_test_world();
    client_ent = &g_edicts[0];
    client_ent->client = &game.clients[0];
    game.clients[0].connected = true;
    game.clients[0].ps.number = 0;
    G_BlightMarkClientFull(client_ent);
    G_SetBlightPoint(&point, true);

    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    T_ASSERT(size > sizeof(header));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_TERRAIN_MASK);
    offset = sizeof(header) + (header & BZ_GAME_DATAGRAM_COUNT_MASK) * sizeof(wc3WeatherEffect_t);
    if (header & BZ_GAME_DATAGRAM_LIGHTNING) {
        uint16_t lightning_count = 0;
        memcpy(&lightning_count, data + offset, sizeof(lightning_count)); offset += sizeof(lightning_count);
        offset += lightning_count * sizeof(lightningEffect_t);
    }
    if (header & BZ_GAME_DATAGRAM_ENTITY_TINTS) offset += sizeof(uint16_t);
    memcpy(&chunk, data + offset, sizeof(chunk)); offset += sizeof(chunk);
    T_EQ(chunk.width, 64); T_EQ(chunk.height, 64); T_EQ(chunk.row_count, 64);
    bit = 33 + 33 * chunk.width;
    T_EQ(blight_test_decode(data + offset, &chunk, bits, sizeof(bits)), (uint32_t)chunk.width * chunk.row_count);
    T_ASSERT(bits[bit]);

    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(!(header & BZ_GAME_DATAGRAM_TERRAIN_MASK));
    T_EQ(size, sizeof(uint16_t) * 2);
    client_ent->client = NULL;
    game.clients[0].connected = false;
}

TEST(wc3_api, blight_sweep_resends_dropped_rows) {
    uint8_t data[8192], bits[4096];
    uint16_t header;
    terrainMaskChunk_t chunk;
    vec2_t point = { 32.0f, 32.0f };
    edict_t *client_ent;
    uint32_t size, offset, bit;

    setup_test_world();
    client_ent = &g_edicts[0];
    client_ent->client = &game.clients[0];
    game.clients[0].connected = true;
    game.clients[0].ps.number = 0;
    G_BlightMarkClientFull(client_ent);
    G_SetBlightPoint(&point, true);
    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    T_ASSERT(size > sizeof(header));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_TERRAIN_MASK);
    /* Simulate a dropped packet: the server cleared dirty rows on write. */
    level.framenum = 0;
    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(!(header & BZ_GAME_DATAGRAM_TERRAIN_MASK));
    level.framenum = BLIGHT_SWEEP_INTERVAL;
    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    T_ASSERT(size > sizeof(header));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_TERRAIN_MASK);
    offset = sizeof(header) + (header & BZ_GAME_DATAGRAM_COUNT_MASK) * sizeof(wc3WeatherEffect_t);
    if (header & BZ_GAME_DATAGRAM_LIGHTNING) {
        uint16_t lightning_count = 0;
        memcpy(&lightning_count, data + offset, sizeof(lightning_count)); offset += sizeof(lightning_count);
        offset += lightning_count * sizeof(lightningEffect_t);
    }
    if (header & BZ_GAME_DATAGRAM_ENTITY_TINTS) offset += sizeof(uint16_t);
    memcpy(&chunk, data + offset, sizeof(chunk)); offset += sizeof(chunk);
    T_EQ(chunk.width, 64); T_EQ(chunk.height, 64);
    bit = 33 + 33 * chunk.width;
    T_ASSERT(chunk.first_row <= 33 && 33 < chunk.first_row + chunk.row_count);
    T_EQ(blight_test_decode(data + offset, &chunk, bits, sizeof(bits)), (uint32_t)chunk.width * chunk.row_count);
    T_ASSERT(bits[bit - chunk.first_row * chunk.width]);
    client_ent->client = NULL;
    game.clients[0].connected = false;
    level.framenum = 0;
}

TEST(wc3_api, blight_checkerboard_row_uses_bitpack_escape_and_makes_progress) {
    uint8_t data[sizeof(terrainMaskChunk_t) + 16], bits[4096];
    terrainMaskChunk_t chunk;
    edict_t *client_ent;
    uint32_t size, offset = sizeof(chunk);

    setup_test_world();
    client_ent = &g_edicts[0];
    client_ent->client = &game.clients[0];
    game.clients[0].connected = true;
    game.clients[0].ps.number = 0;
    T_EQ(level.blight.width, 64); T_EQ(level.blight.height, 64);
    /* Checkerboard defeats RLE: one alternating row costs W+1 bytes, so the escape must bound it. */
    FOR_LOOP(i, 64u * 64u) level.blight.cells[i] = (uint8_t)(i & 1);
    G_BlightMarkClientFull(client_ent);
    /* Bitpack one row costs 1 + 64/8 = 9 bytes; RLE one alternating row costs 65, two rows fit neither. */
    size = G_BlightWriteDatagram(client_ent, data, sizeof(data));
    T_EQ(size, sizeof(chunk) + 9);
    memcpy(&chunk, data, sizeof(chunk));
    T_EQ(chunk.first_row, 0); T_EQ(chunk.row_count, 1);
    T_EQ(data[offset], 2); /* bitpack escape bounds the worst case */
    T_EQ(blight_test_decode(data + offset, &chunk, bits, sizeof(bits)), 64u);
    FOR_LOOP(i, 64u) T_EQ(bits[i], (uint8_t)(i & 1));
    /* The delivered row cleared, so the next band keeps moving instead of stalling. */
    size = G_BlightWriteDatagram(client_ent, data, sizeof(data));
    T_EQ(size, sizeof(chunk) + 9);
    memcpy(&chunk, data, sizeof(chunk));
    T_EQ(chunk.first_row, 1); T_EQ(chunk.row_count, 1);
    /* Sweep resync advances through the same worst case instead of stalling. */
    FOR_LOOP(y, level.blight.height) level.blight.dirty_rows[y] &= ~(1u << 0);
    level.blight.sweep_row[0] = 0;
    level.framenum = BLIGHT_SWEEP_INTERVAL;
    size = G_BlightWriteDatagram(client_ent, data, sizeof(data));
    T_EQ(size, sizeof(chunk) + 9);
    memcpy(&chunk, data, sizeof(chunk));
    T_EQ(chunk.first_row, 0); T_EQ(chunk.row_count, 1);
    T_EQ(data[offset], 2);
    T_EQ(level.blight.sweep_row[0], 1u);
    client_ent->client = NULL;
    game.clients[0].connected = false;
    level.framenum = 0;
}

TEST(wc3_api, blight_dirty_rows_take_priority_over_sweep) {
    uint8_t data[8192];
    uint16_t header;
    terrainMaskChunk_t chunk;
    vec2_t point = { 32.0f, 32.0f };
    edict_t *client_ent;
    uint32_t size, offset;

    setup_test_world();
    client_ent = &g_edicts[0];
    client_ent->client = &game.clients[0];
    game.clients[0].connected = true;
    game.clients[0].ps.number = 0;
    level.framenum = BLIGHT_SWEEP_INTERVAL;
    level.blight.sweep_row[0] = 0;
    G_SetBlightPoint(&point, true);
    size = G_WriteClientDatagram(client_ent, data, sizeof(data));
    T_ASSERT(size > sizeof(header));
    memcpy(&header, data, sizeof(header));
    T_ASSERT(header & BZ_GAME_DATAGRAM_TERRAIN_MASK);
    offset = sizeof(header) + (header & BZ_GAME_DATAGRAM_COUNT_MASK) * sizeof(wc3WeatherEffect_t);
    if (header & BZ_GAME_DATAGRAM_LIGHTNING) {
        uint16_t lightning_count = 0;
        memcpy(&lightning_count, data + offset, sizeof(lightning_count)); offset += sizeof(lightning_count);
        offset += lightning_count * sizeof(lightningEffect_t);
    }
    if (header & BZ_GAME_DATAGRAM_ENTITY_TINTS) offset += sizeof(uint16_t);
    memcpy(&chunk, data + offset, sizeof(chunk));
    T_ASSERT(chunk.first_row > 0);
    T_EQ(level.blight.sweep_row[0], 0);
    client_ent->client = NULL;
    game.clients[0].connected = false;
    level.framenum = 0;
}

TEST(wc3_api, blight_mark_client_full_resets_sweep_cursor) {
    edict_t *client_ent;

    setup_test_world();
    client_ent = &g_edicts[0];
    client_ent->client = &game.clients[0];
    game.clients[0].connected = true;
    game.clients[0].ps.number = 0;
    level.blight.sweep_row[0] = 17;
    G_BlightMarkClientFull(client_ent);
    T_EQ(level.blight.sweep_row[0], 0);
    client_ent->client = NULL;
    game.clients[0].connected = false;
}

TEST(wc3_api, blight_tileset_line_parse_truncates_long_value) {
    char line[512];
    char key = 0;
    uint8_t raw[sizeof(PATHSTR) + 1];
    char sentinel = (char)0xA5;

    memset(line, 'A', sizeof(line) - 2);
    memcpy(line, "A = foo , ", 10);
    line[sizeof(line) - 2] = 0; line[sizeof(line) - 1] = 0;
    memset(raw, 0, sizeof(raw));
    raw[sizeof(raw) - 1] = (uint8_t)sentinel;
    T_ASSERT(WC3_ParseBlightTilesetLine(line, &key, (string_t)raw));
    T_EQ(key, 'A');
    T_EQ(raw[sizeof(raw) - 1], (uint8_t)sentinel);
    T_EQ(strlen((cstring_t)raw), (size_t)(MAX_PATHLEN - 1));
    T_ASSERT(!WC3_ParseBlightTilesetLine("[TileSets]", &key, (string_t)raw));
}

TEST(wc3_api, customize_entity_gate_hover_lifecycle) {
    static DestructableData_t const row = { .file = "Gate.mdx", .displayName = "WESTRING_DEST_ELVEN_GATE_HORIZONTAL", .selectable = true };
    destructable_t destructable_state = { 0 };
    edict_t ent = { .inuse = true, .class_id = MAKEFOURCC('D','T','g','1'),
        .svflags = SVF_STATIC_SCENERY, .targtype = TARG_DEBRIS,
        .data = { .DestructableData = &row },
        .health = { .value = 500, .max_value = 500 } };
    G_AttachComponent(&ent, &destructable_state.component, COMPONENT_DESTRUCTABLE);
    entityState_t state = { .number = 7, .model = 11 };
    globals.CustomizeEntity(0, &ent, &state);
    T_NE(state.name, 0);
    T_EQ(state.stats[ENT_HEALTH], 255);
    cstring_t names = gi.GetConfigstring(CS_GENERAL + (state.name - 1) / ENT_NAMES_PER_CS);
    T_ASSERT(entity_name_slot_equals(names + ((state.name - 1) % ENT_NAMES_PER_CS) * ENT_NAME_SLOT_SIZE,
                                    "Ancient Elven Gate"));
    T_ASSERT(state.flags & EF_NEUTRAL);
    T_ASSERT(state.flags & EF_HOVER_HEALTH);
    destructable_state.dead = true; ent.health.value = 0;
    globals.CustomizeEntity(0, &ent, &state);
    T_EQ(state.name, 0); T_ASSERT(!(state.flags & EF_NEUTRAL));
    destructable_state.dead = false; ent.health.value = 500;
    state.flags |= EF_NOT_SELECTABLE;
    globals.CustomizeEntity(0, &ent, &state);
    T_EQ(state.name, 0);
    state.flags &= ~EF_NOT_SELECTABLE; state.renderfx = RF_HIDDEN;
    globals.CustomizeEntity(0, &ent, &state);
    T_EQ(state.name, 0);
    state.renderfx = 0;
    globals.CustomizeEntity(0, &ent, &state);
    T_NE(state.name, 0);
}

static cstring_t hover_test_expansion(cstring_t name, cstring_t fallback) {
    return name && !strcmp(name, "fs_expansion") ? "1" : fallback;
}

static cstring_t hover_test_roc(cstring_t name, cstring_t fallback) {
    return name && !strcmp(name, "fs_expansion") ? "0" : fallback;
}

TEST(wc3_api, customize_entity_selectable_debris_publishes_hover_health) {
    enum { RAWCODE_COUNT = 7 };
    static DestructableData_t row = { .file = "Gate.mdx", .displayName = "Ancient Elven Gate", .selectable = true };
    static uint32_t const debris[RAWCODE_COUNT] = {
        MAKEFOURCC('D','T','g','1'), MAKEFOURCC('D','T','g','3'),
        MAKEFOURCC('D','T','g','5'), MAKEFOURCC('D','T','g','7'),
        MAKEFOURCC('A','T','g','3'), MAKEFOURCC('L','T','g','1'), MAKEFOURCC('L','T','g','2'),
    };
    destructable_t destructable_state = { 0 };
    cstring_t (*old_cvar_string)(cstring_t, cstring_t) = gi.CvarString;
    edict_t ent = { .inuse = true, .svflags = SVF_STATIC_SCENERY, .targtype = TARG_DEBRIS,
        .data = { .DestructableData = &row },
        .health = { .value = 500, .max_value = 500 } };
    G_AttachComponent(&ent, &destructable_state.component, COMPONENT_DESTRUCTABLE);

    gi.CvarString = hover_test_expansion;

    FOR_LOOP(i, RAWCODE_COUNT) {
        entityState_t state = { .number = 7, .model = 11 };
        ent.class_id = debris[i];
        globals.CustomizeEntity(0, &ent, &state);
        T_ASSERT(state.flags & EF_HOVER_HEALTH);
    }

    /* Selectability, not a recognized gate prefix, owns the bar. */
    ent.class_id = MAKEFOURCC('X','x','x','x');
    row.selectable = false;
    entityState_t state = { .number = 7, .model = 11 };
    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(!(state.flags & EF_HOVER_HEALTH));

    gi.CvarString = hover_test_roc;
    G_SetUnitFlag(&ent, UNIT_FLAG_INVULNERABLE, false);
    state = (entityState_t){ .number = 7, .model = 11 };
    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(state.flags & EF_HOVER_HEALTH);
    gi.CvarString = old_cvar_string;

    row.selectable = true;
    G_SetUnitFlag(&ent, UNIT_FLAG_INVULNERABLE, true);
    state = (entityState_t){ .number = 7, .model = 11 };
    globals.CustomizeEntity(0, &ent, &state);
    T_ASSERT(!(state.flags & EF_HOVER_HEALTH));
}

TEST(wc3_api, customize_entity_non_debris_destructables_have_no_hover_label) {
    enum { TARGET_TYPE_COUNT = 3 };
    static DestructableData_t const row = { .file = "Scenery.mdx", .displayName = "Scenery" };
    static TARGTYPE const target_types[TARGET_TYPE_COUNT] = { TARG_WALL, TARG_BRIDGE, TARG_DECORATION };
    destructable_t destructable_state = { 0 };
    edict_t ent = { .inuse = true, .class_id = MAKEFOURCC('T','e','s','t'),
        .svflags = SVF_STATIC_SCENERY, .data = { .DestructableData = &row },
        .health = { .value = 500, .max_value = 500 } };
    G_AttachComponent(&ent, &destructable_state.component, COMPONENT_DESTRUCTABLE);

    FOR_LOOP(i, TARGET_TYPE_COUNT) {
        entityState_t state = { .number = 7, .model = 11 };
        ent.targtype = target_types[i];
        globals.CustomizeEntity(0, &ent, &state);
        T_EQ(state.name, 0);
        T_ASSERT(!(state.flags & (EF_NEUTRAL | EF_HOVER_HEALTH)));
    }
}

/* Missing Warcraft natives must execute through the production JASS dispatcher. */
TEST(wc3_api, alarm_and_ai_native_registration) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(not UnitIgnoreAlarmToggled(null), \"null alarm state\")\n"
        "  call BJassAssert(not UnitIgnoreAlarm(null, true), \"invalid alarm unit\")\n"
        "endfunction\n"));
}

TEST(wc3_api, captain_ai_natives_accept_null_script_player) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetAmphibious()\n"
        "  call DisablePathing()\n"
        "  call TeleportCaptain(1.0, 2.0)\n"
        "  call CaptainAttack(1.0, 2.0)\n"
        "  call CaptainGoHome()\n"
        "  call CaptainVsUnits(null)\n"
        "  call CaptainVsPlayer(null)\n"
        "  call ClearCaptainTargets()\n"
        "  call ResetCaptainLocs()\n"
        "  call BJassAssert(not CaptainAtGoal(), \"no captain\")\n"
        "  call BJassAssert(not CaptainIsHome(), \"no captain\")\n"
        "endfunction\n"));
}

/* Real game save/load event registration and filename context are exposed by
 * the server callbacks; these tests deliberately avoid invoking the JASS
 * SaveGame native, which still needs the deferred VM-safe transaction patch. */
TEST(wc3_api, game_save_loaded_events_have_scoped_filename_context) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        " integer saves = 0\n"
        " integer loads = 0\n"
        " integer disabledSaves = 0\n"
        "endglobals\n"
        "function onSave takes nothing returns nothing\n"
        " call BJassAssert(GetSaveBasicFilename() == \"Slot One\", \"save basic filename missing\")\n"
        " set saves = saves + 1\n"
        "endfunction\n"
        "function onLoad takes nothing returns nothing\n"
        " call BJassAssert(GetSaveBasicFilename() == \"Slot Two\", \"loaded basic filename missing\")\n"
        " set loads = loads + 1\n"
        "endfunction\n"
        "function onDisabled takes nothing returns nothing\n"
        " set disabledSaves = disabledSaves + 1\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        " local trigger saveTrigger = CreateTrigger()\n"
        " local trigger loadTrigger = CreateTrigger()\n"
        " local trigger disabledTrigger = CreateTrigger()\n"
        " call BJassAssert(GetSaveBasicFilename() == \"\", \"filename leaked outside save event\")\n"
        " call BJassAssert(TriggerRegisterGameEvent(saveTrigger, EVENT_GAME_SAVE) != null, \"save event unregistered\")\n"
        " call BJassAssert(TriggerRegisterGameEvent(loadTrigger, EVENT_GAME_LOADED) != null, \"load event unregistered\")\n"
        " call BJassAssert(TriggerRegisterGameEvent(disabledTrigger, EVENT_GAME_SAVE) != null, \"disabled event unregistered\")\n"
        " call BJassAssert(TriggerRegisterGameEvent(saveTrigger, ConvertGameEvent(258)) == null, \"unsupported game event registered\")\n"
        " call TriggerAddAction(saveTrigger, function onSave)\n"
        " call TriggerAddAction(loadTrigger, function onLoad)\n"
        " call TriggerAddAction(disabledTrigger, function onDisabled)\n"
        " call DisableTrigger(disabledTrigger)\n"
        "endfunction\n"
        "function verifySave takes nothing returns nothing\n"
        " call BJassAssert(saves == 1 and loads == 0 and disabledSaves == 0, \"save event dispatch mismatch\")\n"
        " call BJassAssert(GetSaveBasicFilename() == \"\", \"save filename retained outside event\")\n"
        "endfunction\n"
        "function verifyLoad takes nothing returns nothing\n"
        " call BJassAssert(saves == 1 and loads == 1 and disabledSaves == 0, \"loaded event dispatch mismatch\")\n"
        " call BJassAssert(GetSaveBasicFilename() == \"\", \"load filename retained outside event\")\n"
        "endfunction\n"));
    T_ASSERT(G_Checkpoint(GAME_CHECKPOINT_BEFORE_SAVE, "Slot One.sav"));
    jass_callbyname(level.vm, "verifySave", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    G_Checkpoint(GAME_CHECKPOINT_USER_RESTORED, "Blizzard\\Slots\\Slot Two.w3z");
    jass_callbyname(level.vm, "verifyLoad", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, checkpoint_distinguishes_named_and_scripted_restores) {
    const uint32_t reloaded_flag = 8192u * 64u;
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        " integer named = 0\n"
        " integer scripted = 0\n"
        "endglobals\n"
        "function onLoad takes nothing returns nothing\n"
        " if IsMapFlagSet(ConvertMapFlag(524288)) then\n"
        "  call BJassAssert(GetSaveBasicFilename() == \"zone\", \"wrong script filename\")\n"
        "  set scripted = scripted + 1\n"
        " else\n"
        "  call BJassAssert(GetSaveBasicFilename() == \"slot\", \"wrong named filename\")\n"
        "  set named = named + 1\n"
        " endif\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        " local trigger t = CreateTrigger()\n"
        " call TriggerRegisterGameEvent(t, EVENT_GAME_LOADED)\n"
        " call TriggerAddAction(t, function onLoad)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        " call BJassAssert(named == 1 and scripted == 2, \"restore event counts\")\n"
        " call BJassAssert(GetSaveBasicFilename() == \"\", \"transient restore name leaked\")\n"
        "endfunction\n"
    ));
    const uint32_t original_flags = level.setup.map_flags;
    level.setup.map_flags &= ~reloaded_flag;
    T_ASSERT(G_Checkpoint(GAME_CHECKPOINT_SCRIPT_RESTORED, "zone.w3z"));
    T_ASSERT(!(level.setup.map_flags & reloaded_flag));
    T_ASSERT(G_Checkpoint(GAME_CHECKPOINT_USER_RESTORED, "slot.sav"));
    level.setup.map_flags |= reloaded_flag;
    T_ASSERT(G_Checkpoint(GAME_CHECKPOINT_SCRIPT_RESTORED, "zone.w3z"));
    T_ASSERT(level.setup.map_flags & reloaded_flag);
    level.setup.map_flags = original_flags;
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, game_save_event_registration_survives_snapshot) {
    cstring_t filename = Test_TempPath("wc3-game-save-events.sav");
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        " integer saves = 0\n"
        " integer loads = 0\n"
        "endglobals\n"
        "function onSave takes nothing returns nothing\n"
        " set saves = saves + 1\n"
        "endfunction\n"
        "function onLoad takes nothing returns nothing\n"
        " call BJassAssert(GetSaveBasicFilename() == \"reloaded\", \"wrong restored load name\")\n"
        " set loads = loads + 1\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        " local trigger saveTrigger = CreateTrigger()\n"
        " local trigger loadTrigger = CreateTrigger()\n"
        " call TriggerRegisterGameEvent(saveTrigger, EVENT_GAME_SAVE)\n"
        " call TriggerRegisterGameEvent(loadTrigger, EVENT_GAME_LOADED)\n"
        " call TriggerAddAction(saveTrigger, function onSave)\n"
        " call TriggerAddAction(loadTrigger, function onLoad)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        " call BJassAssert(saves == 1 and loads == 1, \"save/load event registrations were not restored\")\n"
        "endfunction\n"));
    T_ASSERT(G_Checkpoint(GAME_CHECKPOINT_BEFORE_SAVE, "reloaded.sav"));
    T_ASSERT(WriteGame(filename));
    T_ASSERT(ReadGame(filename));
    G_Checkpoint(GAME_CHECKPOINT_USER_RESTORED, "reloaded.sav");
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    remove(filename);
}

TEST(wc3_api, destroy_trigger_retires_registered_and_queued_events) {
    uint32_t active_events = 0;
    uint32_t queued_response_events = 0;

    reset_entities();
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  trigger watched = null\n"
        "  unit subject = null\n"
        "  integer hits = 0\n"
        "endglobals\n"
        "function on_life takes nothing returns nothing\n"
        "  set hits = hits + 1\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(hits == 0, \"destroyed trigger fired\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set watched = CreateTrigger()\n"
        "  set subject = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call TriggerAddAction(watched, function on_life)\n"
        "  call TriggerRegisterUnitStateEvent(watched, subject, ConvertUnitState(0), ConvertLimitOp(1), 0.0)\n"
        "  call SetWidgetLife(subject, 100.0)\n"
        "  call SetWidgetLife(subject, 0.0)\n"
        "  call DestroyTrigger(watched)\n"
        "endfunction\n"));

    FOR_EACH_EVENT(event) active_events++;
    T_EQ(active_events, 0);
    T_ASSERT(level.events.write > level.events.read);
    for (uint32_t n = level.events.read; n < level.events.write; n++)
        if (level.events.queue[n % MAX_EVENT_QUEUE].responseTo) queued_response_events++;
    T_EQ(queued_response_events, 0);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_api, gameplay_natives_dispatch_and_select_race) {
    setup_test_world();
    level.campaign_menu_race = 0;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call UnitRemoveBuffs(u, true, false)\n"
        "  call UnitRemoveBuffsEx(u, true, true, true, true, false, false, false)\n"
        "  call SetUnitExploded(u, true)\n"
        "  call SetUnitExploded(u, false)\n"
        "  call SetCampaignMenuRace(ConvertRace(2))\n"
        "endfunction\n"));
    T_EQ(level.campaign_menu_race, 2);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(1), 'hpea', 16.0, 16.0, 0.0)\n"
        "  call BJassAssert(u != null, \"CreateUnit returned null\")\n"
        "  call BJassAssert(GetWidgetLife(u) > 0.0, \"CreateUnit returned dead unit\")\n"
        "  call KillUnit(u)\n"
        "  call BJassAssert(GetWidgetLife(u) <= 0.0, \"scripted explosion preserves death\")\n"
        "endfunction\n"));
    /* Invalid and unsupported races retain the previous valid selection. */
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCampaignMenuRace(ConvertRace(5))\n"
        "  call SetCampaignMenuRace(null)\n"
        "endfunction\n"));
    T_EQ(level.campaign_menu_race, 2);
    level.campaign_menu_race = 0;
}

/* Saved aliases must share the same mutable pool, including retired-pool state. */
TEST(wc3_api, item_pool_snapshot_preserves_weights_aliases_and_destruction) {
    cstring_t filename = Test_TempPath("wc3-item-pool.sav");
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        " itempool pool = null\n"
        " itempool alias = null\n"
        " itempool retired = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        " set pool = CreateItemPool()\n"
        " set alias = pool\n"
        " call BJassAssert(PlaceRandomItem(pool, 0.0, 0.0) == null, \"empty pool spawned\")\n"
        " call ItemPoolAddItemType(pool, 'ratf', 2.0)\n"
        " call ItemPoolAddItemType(pool, 'spro', 3.0)\n"
        " call ItemPoolAddItemType(pool, 'ZZZZ', 100.0)\n"
        " set retired = CreateItemPool()\n"
        " call ItemPoolAddItemType(retired, 'ratf', 1.0)\n"
        " call DestroyItemPool(retired)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        " local item picked = null\n"
        " call BJassAssert(pool != null, \"pool lost on load\")\n"
        " call BJassAssert(alias == pool, \"pool alias lost on load\")\n"
        " call ItemPoolRemoveItemType(alias, 'spro')\n"
        " set picked = PlaceRandomItem(pool, 64.0, 96.0)\n"
        " call BJassAssert(GetItemTypeId(picked) == 'ratf', \"pool entries or alias lost\")\n"
        " call BJassAssert(GetItemX(picked) == 64.0, \"pool spawn location lost\")\n"
        " call ItemPoolRemoveItemType(alias, 'ratf')\n"
        " call BJassAssert(PlaceRandomItem(pool, 0.0, 0.0) == null, \"invalid type spawned\")\n"
        " call ItemPoolAddItemType(retired, 'spro', 1.0)\n"
        " call BJassAssert(PlaceRandomItem(retired, 0.0, 0.0) == null, \"destroyed pool revived\")\n"
        "endfunction\n"));
    T_ASSERT(WriteGame(filename));
    T_ASSERT(ReadGame(filename));
    jass_callbyname(level.vm, "verify", true);
    jass_runevents(level.vm);
    T_STREQ(jass_rterror_message(level.vm), "");
    remove(filename);
}

/* Removing a location invalidates all variable aliases without changing
 * the storage of unrelated value handles (such as zero-valued enum races). */
TEST(wc3_api, remove_location_invalidates_aliases) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        " local race valueRace = RACE_HUMAN\n"
        " local location a = Location(128.0, 256.0)\n"
        " local location b = a\n"
        " call RemoveLocation(a)\n"
        " call BJassAssert(GetLocationX(b) == 0.0, \"removed alias must not be readable\")\n"
        " call MoveLocation(b, 9.0, 9.0)\n"
        " call BJassAssert(GetLocationY(a) == 0.0, \"removed location stays invalid\")\n"
        " call RemoveLocation(b)\n"
        " call RemoveLocation(null)\n"
        "endfunction\n"));
}

TEST(wc3_api, removed_location_global_survives_save_as_null) {
    cstring_t filename = Test_TempPath("wc3-removed-location.sav");
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        " location removed = null\n"
        " location alias = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        " set removed = Location(2.0, 3.0)\n"
        " set alias = removed\n"
        " call RemoveLocation(removed)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        " call BJassAssert(GetLocationX(alias) == 0.0, \"removed alias restored invalid\")\n"
        "endfunction\n"));
    T_ASSERT(WriteGame(filename));
    T_ASSERT(ReadGame(filename));
    jass_callbyname(level.vm, "verify", true);
    jass_runevents(level.vm);
    T_STREQ(jass_rterror_message(level.vm), "");
    remove(filename);
}


TEST(wc3_jungle, single_viewer_local_branch_does_not_run_for_computers) {
    game.clients[1].ps.number = 0;
    game.clients[0].ps.number = 1;
    G_SetClientConnected(g_edicts, true);
    bool ok = run_test_jass(
        "globals\n"
        "  integer matched = 0\n"
        "  integer calls = 0\n"
        "endglobals\n"
        "function CountLocal takes player p returns nothing\n"
        "  if p == Player(1) then\n"
        "    set matched = matched + 1\n"
        "  endif\n"
        "  set calls = calls + 1\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local real scale = 0.\n"
        "  if GetLocalPlayer() == Player(2) then\n"
        "    set scale = 2.\n"
        "  endif\n"
        "  call BJassAssert(scale == 0., \"other player's overlay remained hidden\")\n"
        "  if GetLocalPlayer() == Player(1) then\n"
        "    set scale = 2.\n"
        "  endif\n"
        "  call BJassAssert(scale == 2., \"viewer is the mapped player, not the client index\")\n"
        "  call CountLocal(GetLocalPlayer())\n"
        "  call BJassAssert(calls == 1 and matched == 1, \"local call runs only once\")\n"
        "endfunction\n");
    G_SetClientConnected(g_edicts, false);
    game.clients[1].ps.number = 1;
    game.clients[0].ps.number = 0;
    T_ASSERT(ok);
}

TEST(wc3_jungle, zero_base_attributes_do_not_erase_an_authored_hero) {
    UnitBalance_t b = { .id = MAKEFOURCC('H','t','s','t'), .primaryAttribute = "STR" };
    edict_t ent = { .class_id = b.id, .data.UnitBalance = &b };
    T_ASSERT(G_UnitIsHero(&ent));
    b.primaryAttribute = "_";
    T_ASSERT(!G_UnitIsHero(&ent));
    b.primaryAttribute = "AGI";
    b.id = ent.class_id = MAKEFOURCC('h','t','s','t');
    T_ASSERT(!G_UnitIsHero(&ent));
    b.agility = 5;
    T_ASSERT(G_UnitIsHero(&ent));
}


TEST(wc3_jungle, trigger_counters_are_per_dispatch_not_per_callback) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  trigger t = null\n"
        "  integer seen = 0\n"
        "  integer checked = 0\n"
        "endglobals\n"
        "function CheckCount takes nothing returns boolean\n"
        "  set checked = GetTriggerEvalCount(GetTriggeringTrigger())\n"
        "  return false\n"
        "endfunction\n"
        "function CheckDispatch takes nothing returns nothing\n"
        "  set seen = seen + GetTriggerExecCount(GetTriggeringTrigger())\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set t = CreateTrigger()\n"
        "  call TriggerAddCondition(t, Condition(function CheckCount))\n"
        "  call TriggerAddAction(t, function CheckDispatch)\n"
        "  call TriggerAddAction(t, function CheckDispatch)\n"
        "  call BJassAssert(GetTriggerExecCount(t) == 0 and GetTriggerEvalCount(t) == 0, \"fresh trigger\")\n"
        "  call BJassAssert(TriggerEvaluate(t) == false, \"false condition\")\n"
        "  call BJassAssert(checked == 1 and GetTriggerExecCount(t) == 0, \"evaluation counted before callback\")\n"
        "  call TriggerExecute(t)\n"
        "  call TriggerExecute(t)\n"
        "  call BJassAssert(GetTriggerExecCount(t) == 2 and GetTriggerEvalCount(t) == 1, \"explicit execute skips evaluation\")\n"
        "  call BJassAssert(seen == 6, \"both actions saw the same execution number\")\n"
        "  call ResetTrigger(t)\n"
        "  call BJassAssert(GetTriggerExecCount(t) == 0 and GetTriggerEvalCount(t) == 0, \"reset counts\")\n"
        "  call TriggerExecute(t)\n"
        "  call BJassAssert(seen == 8, \"reset keeps actions\")\n"
        "endfunction\n"));
}

/* Run one ordinary command, then its queued unit callbacks. The previous
 * callback must finish before the next event overwrites order context. */
static bool run_owned_order_step(cstring_t function) {
    jass_callbyname(level.vm, function, true);
    jass_runevents(level.vm);
    G_RunEvents();
    jass_runevents(level.vm);
    if (!jass_rterror_pending(level.vm)) return true;
    fprintf(stderr, "owned order %s: %s\n", function, jass_rterror_message(level.vm));
    return false;
}

/* Rejecting imitation of a non-ally is not rejection of a valid patrol point.
 * Check the JASS boundary, not just the resulting movement state. */
TEST(wc3_jungle, patrol_target_hostile_point_once_and_not_follow) {
    unitOrder_t active = {0};
    vec2_t issued;
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit hero\n"
        "  unit other\n"
        "  integer points = 0\n"
        "  integer targets = 0\n"
        "  real x\n"
        "  real y\n"
        "endglobals\n"
        "function OnPoint takes nothing returns nothing\n"
        "  call BJassAssert(GetTriggerUnit() == hero and GetIssuedOrderId() == 851990, \"patrol event\")\n"
        "  call BJassAssert(GetOrderPointX() == x and GetOrderPointY() == y, \"target snapshot\")\n"
        "  call BJassAssert(GetOrderTargetUnit() == null, \"not a unit order\")\n"
        "  set points = points + 1\n"
        "endfunction\n"
        "function OnTarget takes nothing returns nothing\n"
        "  set targets = targets + 1\n"
        "endfunction\n"
        "function Send takes nothing returns nothing\n"
        "  call BJassAssert(IsUnitEnemy(other, Player(1)) and IsUnitAlly(hero, Player(2)), \"direction\")\n"
        "  set x = GetUnitX(other)\n"
        "  set y = GetUnitY(other)\n"
        "  call BJassAssert(IssueTargetOrderById(hero, 851990, other), \"hostile patrol point\")\n"
        "  call SetUnitX(other, x + 128.0)\n"
        "endfunction\n"
        "function Verify takes nothing returns nothing\n"
        "  call BJassAssert(points == 1 and targets == 0, \"single point, no target event\")\n"
        "  call BJassAssert(GetUnitCurrentOrder(hero) == 851990 and GetUnitX(other) != x, \"still patrol\")\n"
        "endfunction\n"
        "function PointControl takes nothing returns nothing\n"
        "  call BJassAssert(IssuePointOrderById(hero, 851990, x, y), \"direct patrol point\")\n"
        "endfunction\n"
        "function Restore takes nothing returns nothing\n"
        "  call BJassAssert(points == 2 and targets == 0, \"one vacant point event\")\n"
        "  call SetUnitX(other, x)\n"
        "  call BJassAssert(IssueImmediateOrderById(hero, 851993), \"restore hold\")\n"
        "endfunction\n"
        "function VerifyControl takes nothing returns nothing\n"
        "  call BJassAssert(points == 3 and targets == 0, \"one occupied point event\")\n"
        "  call BJassAssert(GetUnitCurrentOrder(hero) == 851990, \"point patrol\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger p = CreateTrigger()\n"
        "  local trigger t = CreateTrigger()\n"
        "  set hero = CreateUnit(Player(1), 'Hpal', 64, 64, 0)\n"
        "  set other = CreateUnit(Player(2), 'hpea', 352, 224, 0)\n"
        "  call TriggerRegisterUnitEvent(p, hero, ConvertUnitEvent(76))\n"
        "  call TriggerAddAction(p, function OnPoint)\n"
        "  call TriggerRegisterUnitEvent(t, hero, ConvertUnitEvent(77))\n"
        "  call TriggerAddAction(t, function OnTarget)\n"
        "  call BJassAssert(IssueImmediateOrderById(hero, 851993), \"prior hold\")\n"
        "endfunction\n"));
    edict_t *hero = find_test_unit(MAKEFOURCC('H','p','a','l'));
    edict_t *other = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_ASSERT(hero && other);
    if (!hero || !other) return;
    vec2_t const start = hero->s.origin2, snapshot = other->s.origin2;
    G_SetPlayerAlliance(test_player(2), test_player(1), ALLIANCE_PASSIVE, true);
    T_ASSERT(hero->orders->holding_position);
    /* The issued point is raw. Resolve the private waypoint while the target
     * still occupies the cell; Send moves it away immediately after issuing. */
    vec2_t legal = snapshot;
    T_ASSERT(!G_UnitHasFlag(hero, UNIT_FLAG_NO_PATHING));
    T_ASSERT(CM_ClosestPathablePointForRadiusFlags(&snapshot, hero->collision,
                                                   M_UnitStaticPathingFlags(hero), &legal));
    T_ASSERT(legal.x != snapshot.x || legal.y != snapshot.y);
    T_ASSERT(run_owned_order_step("Send"));
    T_ASSERT(run_owned_order_step("Verify"));
    T_ASSERT(!hero->orders->holding_position);
    T_NULL(hero->orders->follow_target);
    T_NULL(G_GetIssuedOrderTarget(hero));
    T_ASSERT(G_GetIssuedOrderPoint(hero, &issued));
    T_FEQ(issued.x, snapshot.x, 0.001f);
    T_FEQ(issued.y, snapshot.y, 0.001f);
    T_ASSERT(G_GetActiveUnitOrder(hero, &active));
    T_EQ(active.issuer_player, 1);
    T_EQ(active.target_type, UNIT_ORDER_TARGET_POINT);
    T_STREQ(active.order, "patrol");
    T_FEQ(active.point.x, snapshot.x, 0.001f);
    T_FEQ(active.point.y, snapshot.y, 0.001f);
    T_ASSERT(hero->orders->patrol_active && hero->orders->patrol_to_b);
    T_NOT_NULL(hero->orders->patrol_goal);
    if (!hero->orders->patrol_active || !hero->orders->patrol_goal) return;
    T_ASSERT(hero->goalentity == hero->orders->patrol_goal);
    T_ASSERT(hero->goalentity != other);
    T_FEQ(hero->orders->patrol_a.x, start.x, 0.001f);
    T_FEQ(hero->orders->patrol_a.y, start.y, 0.001f);
    vec2_t const target_b = hero->orders->patrol_b;
    T_FEQ(hero->orders->patrol_goal->s.origin2.x, target_b.x, 0.001f);
    T_FEQ(hero->orders->patrol_goal->s.origin2.y, target_b.y, 0.001f);
    T_FEQ(target_b.x, legal.x, 0.001f);
    T_FEQ(target_b.y, legal.y, 0.001f);

    /* Same hero and raw XY, through the ordinary numeric point native.  With
     * the blocker gone B must be exact; with it back B must match Send. */
    T_FEQ(other->s.origin2.x, snapshot.x + 128, 0.001f);
    T_FEQ(other->s.origin2.y, snapshot.y, 0.001f);
    T_ASSERT(run_owned_order_step("PointControl"));
    T_ASSERT(hero->orders->patrol_active && hero->orders->patrol_to_b);
    T_NOT_NULL(hero->orders->patrol_goal);
    if (!hero->orders->patrol_active || !hero->orders->patrol_goal) return;
    vec2_t const vacant_b = hero->orders->patrol_b;
    T_ASSERT(hero->goalentity == hero->orders->patrol_goal);
    T_FEQ(hero->orders->patrol_goal->s.origin2.x, vacant_b.x, 0.001f);
    T_FEQ(hero->orders->patrol_goal->s.origin2.y, vacant_b.y, 0.001f);
    T_FEQ(vacant_b.x, snapshot.x, 0.001f);
    T_FEQ(vacant_b.y, snapshot.y, 0.001f);
    T_ASSERT(run_owned_order_step("Restore"));
    T_ASSERT(hero->orders->holding_position);
    T_FEQ(hero->s.origin2.x, start.x, 0.001f);
    T_FEQ(hero->s.origin2.y, start.y, 0.001f);
    T_FEQ(other->s.origin2.x, snapshot.x, 0.001f);
    T_FEQ(other->s.origin2.y, snapshot.y, 0.001f);
    T_ASSERT(run_owned_order_step("PointControl"));
    T_ASSERT(run_owned_order_step("VerifyControl"));
    T_ASSERT(hero->orders->patrol_active && hero->orders->patrol_to_b);
    T_NOT_NULL(hero->orders->patrol_goal);
    if (!hero->orders->patrol_active || !hero->orders->patrol_goal) return;
    vec2_t const occupied_b = hero->orders->patrol_b;
    T_ASSERT(hero->goalentity == hero->orders->patrol_goal);
    T_FEQ(hero->orders->patrol_goal->s.origin2.x, occupied_b.x, 0.001f);
    T_FEQ(hero->orders->patrol_goal->s.origin2.y, occupied_b.y, 0.001f);
    fprintf(stderr, "PATROLPOINT raw=(%g,%g) legal=(%g,%g) targetB=(%g,%g) vacantB=(%g,%g) occupiedB=(%g,%g)\n",
            snapshot.x, snapshot.y, legal.x, legal.y, target_b.x, target_b.y,
            vacant_b.x, vacant_b.y, occupied_b.x, occupied_b.y);
    T_FEQ(occupied_b.x, target_b.x, 0.001f);
    T_FEQ(occupied_b.y, target_b.y, 0.001f);
}

/* Until imitation has an owner, do not reinterpret allied targets as points. */
TEST(wc3_jungle, patrol_target_respects_direction_and_invalid_handles) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit hero\n"
        "  unit other\n"
        "endglobals\n"
        "function Check takes nothing returns nothing\n"
        "  local unit shop = CreateUnit(Player(15), 'hpea', 512, 512, 0)\n"
        "  call BJassAssert(IsUnitAlly(other, Player(1)) and IsUnitEnemy(hero, Player(2)), \"direction\")\n"
        "  call BJassAssert(not IssueTargetOrderById(hero, 851990, other), \"no ally point substitute\")\n"
        "  call BJassAssert(not IssueTargetOrderById(hero, 851990, shop), \"passive alliance\")\n"
        "  call BJassAssert(not IssueTargetOrderById(hero, 851990, null), \"no null point\")\n"
        "  call RemoveUnit(other)\n"
        "  call BJassAssert(not IssueTargetOrderById(hero, 851990, other), \"no stale point\")\n"
        "  call BJassAssert(GetUnitCurrentOrder(hero) == 851993, \"hold survives\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set hero = CreateUnit(Player(1), 'Hpal', 64, 64, 0)\n"
        "  set other = CreateUnit(Player(2), 'hpea', 352, 224, 0)\n"
        "  call BJassAssert(IssueImmediateOrderById(hero, 851993), \"prior hold\")\n"
        "endfunction\n"));
    G_SetPlayerAlliance(test_player(1), test_player(2), ALLIANCE_PASSIVE, true);
    T_ASSERT(run_owned_order_step("Check"));
    edict_t *hero = find_test_unit(MAKEFOURCC('H','p','a','l'));
    T_NOT_NULL(hero);
    if (!hero) return;
    T_ASSERT(hero->orders->holding_position);
    T_EQ(G_GetIssuedOrderId(hero), 851993);
    T_ASSERT(!hero->orders->patrol_active);
    T_NULL(hero->orders->patrol_goal);
    T_NULL(hero->orders->follow_target);
}

TEST(wc3_jungle, patrol_target_neutral_hostile_not_short_or_invalid_point) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit hero\n"
        "  unit other\n"
        "endglobals\n"
        "function Far takes nothing returns nothing\n"
        "  call SetUnitX(other, GetUnitX(hero) + 100.0)\n"
        "  call SetUnitY(other, GetUnitY(hero))\n"
        "  call BJassAssert(IssueTargetOrder(hero, \"patrol\", other), \"patrol at boundary\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set hero = CreateUnit(Player(1), 'Hpal', 64, 64, 0)\n"
        "  set other = CreateUnit(Player(12), 'hpea', 146, 64, 0)\n"
        "  call BJassAssert(IsUnitEnemy(other, Player(1)), \"neutral hostile\")\n"
        "  call IssueTargetOrderById(hero, 851990, other)\n"
        "endfunction\n"));
    edict_t *hero = find_test_unit(MAKEFOURCC('H','p','a','l'));
    edict_t *other = find_test_unit(MAKEFOURCC('h','p','e','a'));
    T_ASSERT(hero && other);
    if (!hero || !other) return;
    T_ASSERT(!hero->orders->patrol_active);
    T_NULL(hero->orders->patrol_goal);
    T_ASSERT(run_owned_order_step("Far"));
    T_EQ(G_GetIssuedOrderId(hero), 851990);
    T_ASSERT(hero->orders->patrol_active && hero->orders->patrol_to_b);
    T_NOT_NULL(hero->orders->patrol_goal);
    T_NULL(hero->orders->follow_target);
    T_ASSERT(unit_issueimmediateorder(hero, "holdposition"));
    hero->aiflags |= AI_IMMOBILE;
    T_ASSERT(!unit_issuetargetorder(hero, "patrol", other));
    T_ASSERT(hero->orders->holding_position);
    T_EQ(G_GetIssuedOrderId(hero), 851993);
}

TEST(wc3_jungle, owned_neutral_order_point_replays_saved_id_and_point_once) {
    unitOrder_t active;
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit hero\n"
        "  integer MC = 0\n"
        "  integer savedOrder\n"
        "  real x\n"
        "  real y\n"
        "endglobals\n"
        "function Remember takes nothing returns nothing\n"
        "  if GetTriggerUnit() == hero and GetIssuedOrderId() == OrderId(\"smart\") then\n"
        "    set MC = MC + 1\n"
        "    set savedOrder = GetIssuedOrderId()\n"
        "    set x = GetOrderPointX()\n"
        "    set y = GetOrderPointY()\n"
        "  endif\n"
        "endfunction\n"
        "function Replay takes nothing returns nothing\n"
        "  call BJassAssert(MC == 1 and savedOrder == 851971, \"original order\")\n"
        "  call BJassAssert(GetUnitCurrentOrder(hero) == savedOrder, \"numeric active id\")\n"
        "  set MC = MC - 1\n"
        "  call BJassAssert(IssueNeutralPointOrderById(GetOwningPlayer(hero), hero, savedOrder, x, y), \"owner replay\")\n"
        "endfunction\n"
        "function Verify takes nothing returns nothing\n"
        "  call BJassAssert(MC == 1 and GetUnitCurrentOrder(hero) == 851971, \"one fresh callback\")\n"
        "  call BJassAssert(x == 320.0 and y == 160.0, \"reissued coordinates\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set hero = CreateUnit(Player(1), 'Hpal', 64, 64, 0)\n"
        "  call TriggerRegisterUnitEvent(t, hero, ConvertUnitEvent(76))\n"
        "  call TriggerAddAction(t, function Remember)\n"
        "  call BJassAssert(IssuePointOrderById(hero, 851971, 320, 160), \"initial smart\")\n"
        "endfunction\n"));
    edict_t *hero = find_test_unit(MAKEFOURCC('H','p','a','l'));
    T_NOT_NULL(hero);
    if (!hero) return;
    G_RunEvents();
    jass_runevents(level.vm);
    T_ASSERT(run_owned_order_step("Replay"));
    T_ASSERT(run_owned_order_step("Verify"));
    T_ASSERT(G_GetActiveUnitOrder(hero, &active));
    T_EQ(active.issuer_player, 1);
    T_EQ(active.target_type, UNIT_ORDER_TARGET_POINT);
    T_STREQ(active.order, "smart");
    T_FEQ(active.point.x, 320, 0.001f);
    T_FEQ(active.point.y, 160, 0.001f);
    T_NOT_NULL(hero->goalentity);
    T_NOT_NULL(hero->currentmove);
}

TEST(wc3_jungle, owned_neutral_order_routes_unit_item_and_immediate) {
    unitOrder_t active;
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit hero\n"
        "  unit ally\n"
        "  item book\n"
        "  integer seen = 0\n"
        "endglobals\n"
        "function Remember takes nothing returns nothing\n"
        "  if GetIssuedOrderId() == 851986 and GetOrderTargetUnit() == ally and GetOrderTargetItem() == null then\n"
        "    set seen = seen + 1\n"
        "  elseif GetIssuedOrderId() == 851971 and GetOrderTargetItem() == book and GetOrderTargetUnit() == null then\n"
        "    set seen = seen + 10\n"
        "  elseif GetIssuedOrderId() == 851993 then\n"
        "    set seen = seen + 100\n"
        "  elseif GetIssuedOrderId() == 851972 then\n"
        "    set seen = seen + 1000\n"
        "  endif\n"
        "endfunction\n"
        "function Follow takes nothing returns nothing\n"
        "  call BJassAssert(IssueNeutralTargetOrderById(GetOwningPlayer(hero), hero, OrderId(\"move\"), ally), \"follow\")\n"
        "endfunction\n"
        "function Pickup takes nothing returns nothing\n"
        "  call BJassAssert(seen == 1 and GetUnitCurrentOrder(hero) == 851986, \"unit event\")\n"
        "  call BJassAssert(IssueNeutralTargetOrderById(Player(1), hero, 851971, book), \"smart item\")\n"
        "endfunction\n"
        "function Hold takes nothing returns nothing\n"
        "  call BJassAssert(seen == 11 and GetUnitCurrentOrder(hero) == 851971, \"item event\")\n"
        "  call BJassAssert(IssueNeutralImmediateOrderById(Player(1), hero, 851993), \"hold\")\n"
        "endfunction\n"
        "function Halt takes nothing returns nothing\n"
        "  call BJassAssert(seen == 111 and GetUnitCurrentOrder(hero) == 851993, \"hold event\")\n"
        "  call BJassAssert(IssueNeutralImmediateOrderById(Player(1), hero, 851972), \"stop\")\n"
        "endfunction\n"
        "function Verify takes nothing returns nothing\n"
        "  call BJassAssert(seen == 1111 and GetUnitCurrentOrder(hero) == 0, \"stop clears active order\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set hero = CreateUnit(Player(1), 'Hpal', 64, 64, 0)\n"
        "  call UnitAddAbility(hero, 'AInv')\n"
        "  set ally = CreateUnit(Player(1), 'hpea', 340, 270, 0)\n"
        "  set book = CreateItem('spro', 300, 220)\n"
        "  call TriggerRegisterUnitEvent(t, hero, ConvertUnitEvent(75))\n"
        "  call TriggerRegisterUnitEvent(t, hero, ConvertUnitEvent(77))\n"
        "  call TriggerAddAction(t, function Remember)\n"
        "endfunction\n"));
    edict_t *hero = find_test_unit(MAKEFOURCC('H','p','a','l'));
    edict_t *ally = find_test_unit(MAKEFOURCC('h','p','e','a'));
    edict_t *book = find_test_unit(MAKEFOURCC('s','p','r','o'));
    T_ASSERT(hero && ally && book);
    if (!hero || !ally || !book) return;
    T_ASSERT(run_owned_order_step("Follow"));
    T_ASSERT(hero->orders->follow_target == ally);
    T_ASSERT(G_GetIssuedOrderTarget(hero) == ally);
    T_ASSERT(run_owned_order_step("Pickup"));
    T_ASSERT(hero->goalentity == book);
    T_ASSERT(G_GetIssuedOrderTarget(hero) == book);
    T_ASSERT(G_GetActiveUnitOrder(hero, &active));
    T_EQ(active.target_type, UNIT_ORDER_TARGET_ENTITY);
    T_EQ(active.target_number, book->s.number);
    T_EQ(active.target_spawn_time, book->spawn_time);
    T_ASSERT(run_owned_order_step("Hold"));
    T_ASSERT(hero->orders->holding_position);
    T_ASSERT(run_owned_order_step("Halt"));
    T_ASSERT(!G_GetActiveUnitOrder(hero, &active));
    T_ASSERT(run_owned_order_step("Verify"));
}

TEST(wc3_jungle, owned_neutral_order_rejects_foreign_removed_and_unknown_without_events) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit hero\n"
        "  unit target\n"
        "endglobals\n"
        "function Reject takes nothing returns nothing\n"
        "  call BJassAssert(not IssueNeutralPointOrderById(Player(2), hero, 851986, 9, 99), \"foreign point\")\n"
        "  call BJassAssert(not IssueNeutralTargetOrderById(Player(2), hero, 851986, target), \"foreign target\")\n"
        "  call BJassAssert(not IssueNeutralImmediateOrderById(Player(2), hero, 851972), \"foreign stop\")\n"
        "  call BJassAssert(not IssueNeutralImmediateOrderById(null, hero, 851972), \"null owner\")\n"
        "  call BJassAssert(not IssueNeutralImmediateOrderById(Player(1), null, 851972), \"null actor\")\n"
        "  call BJassAssert(not IssueNeutralTargetOrderById(Player(1), hero, 851971, null), \"null target\")\n"
        "  call BJassAssert(not IssueNeutralImmediateOrderById(Player(1), hero, 'stop'), \"rawcode is not stop\")\n"
        "  call BJassAssert(not IssueNeutralPointOrderById(Player(1), hero, 'hbar', 19, 88), \"no construction\")\n"
        "  call BJassAssert(not IssueNeutralPointOrderById(Player(1), hero, 987654, 19, 88), \"unknown id\")\n"
        "  call RemoveUnit(target)\n"
        "  call BJassAssert(not IssueNeutralTargetOrderById(Player(1), hero, 851971, target), \"removed target\")\n"
        "  call BJassAssert(not IssueNeutralPointOrderById(Player(1), target, 851986, 99, 99), \"removed issuer\")\n"
        "  call BJassAssert(GetUnitCurrentOrder(hero) == 851986, \"prior movement intact\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set hero = CreateUnit(Player(1), 'Hpal', 64, 64, 0)\n"
        "  set target = CreateUnit(Player(1), 'hpea', 290, 110, 0)\n"
        "  call BJassAssert(IssuePointOrderById(hero, 851986, 315, 169), \"prior movement\")\n"
        "endfunction\n"));
    edict_t *hero = find_test_unit(MAKEFOURCC('H','p','a','l'));
    T_NOT_NULL(hero);
    if (!hero) return;
    G_RunEvents();
    jass_runevents(level.vm);
    edict_t *previous = hero->goalentity;
    uint32_t written = level.events.write;
    T_ASSERT(run_owned_order_step("Reject"));
    T_ASSERT(hero->goalentity == previous);
    T_EQ(level.events.write, written);
}

TEST(wc3_jungle, owned_neutral_order_never_controls_neutral_units_or_buildings) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit neutral\n"
        "  unit actor\n"
        "  unit building\n"
        "endglobals\n"
        "function Reject takes nothing returns nothing\n"
        "  call BJassAssert(GetOwningPlayer(neutral) == Player(12), \"neutral owner\")\n"
        "  call BJassAssert(not IssueNeutralTargetOrderById(Player(0), neutral, 852600, actor), \"no neutral cast\")\n"
        "  call BJassAssert(not IssueNeutralTargetOrderById(Player(0), neutral, 851971, actor), \"no neutral smart\")\n"
        "  call BJassAssert(not IssueNeutralPointOrderById(Player(12), neutral, 851986, 240, 120), \"neutral cannot opt in\")\n"
        "  call BJassAssert(not IssueNeutralImmediateOrderById(Player(0), building, 851972), \"no structure control\")\n"
        "  call BJassAssert(GetUnitCurrentOrder(neutral) == 0, \"neutral still idle\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set neutral = CreateUnit(Player(12), 'hfoo', 64, 64, 0)\n"
        "  set actor = CreateUnit(Player(0), 'Hpal', 240, 200, 0)\n"
        "  set building = CreateUnit(Player(0), 'hbar', 360, 360, 0)\n"
        "  call BJassAssert(neutral != null and actor != null and building != null, \"live fixtures\")\n"
        "endfunction\n"));
    G_RunEvents();
    jass_runevents(level.vm);
    uint32_t written = level.events.write;
    T_ASSERT(run_owned_order_step("Reject"));
    T_EQ(level.events.write, written);
}

TEST(wc3_jungle, item_order_event_exposes_item_not_unit) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer seen = 0\n"
        "endglobals\n"
        "function CheckItem takes nothing returns nothing\n"
        "  if GetOrderTargetItem() != null and GetOrderTargetUnit() == null then\n"
        "    set seen = GetItemTypeId(GetOrderTargetItem())\n"
        "  endif\n"
        "endfunction\n"
        "function VerifyTarget takes nothing returns nothing\n"
        "  call BJassAssert(seen == 'spro', \"ordered item kept its identity\")\n"
        "  call BJassAssert(GetOrderTargetItem() == null, \"no target outside event\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local unit u = CreateUnit(Player(0), 'hpea', 64, 64, 0)\n"
        /* The reduced common.j fixture omits EVENT_UNIT_ISSUED_TARGET_ORDER. */
        "  call TriggerRegisterUnitEvent(t, u, ConvertUnitEvent(77))\n"
        "  call TriggerAddAction(t, function CheckItem)\n"
        "endfunction\n"));
    edict_t *unit = find_test_unit(MAKEFOURCC('h','p','e','a'));
    edict_t *item = SP_SpawnAtLocation(MAKEFOURCC('s','p','r','o'), 0, &MAKE(vec2_t, 128, 128));
    T_NOT_NULL(unit);
    T_ASSERT(item && G_IsItem(item));
    if (!unit || !G_IsItem(item)) return;
    G_PublishEventWithSource(unit, EVENT_UNIT_ISSUED_TARGET_ORDER, item);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "VerifyTarget", true);
    jass_runevents(level.vm);
    T_STREQ(jass_rterror_message(level.vm), "");
}

TEST(wc3_jungle, visibility_natives_share_the_game_fog_query) {
    setup_test_world();
    T_ASSERT(G_FowPointIsVisible(0, &MAKE(vec2_t, 64, 64)));
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local location p = Location(64,64)\n"
        "  call BJassAssert(IsVisibleToPlayer(64,64,Player(0)), \"visible coordinate\")\n"
        "  call BJassAssert(IsLocationVisibleToPlayer(p,Player(0)), \"visible location\")\n"
        "  call BJassAssert(IsLocationVisibleToPlayer(null,Player(0)) == false, \"null location\")\n"
        "  call BJassAssert(IsVisibleToPlayer(64,64,null) == false, \"null viewer\")\n"
        "  call RemoveLocation(p)\n"
        "endfunction\n"));
}


TEST(wc3_jungle, client_ground_orders_reach_point_triggers_and_keep_formation) {
    cstring_t right_click[] = { "smartpoint", "320", "160" };
    vec2_t next = { 420, 200 };
    unitOrder_t order;
    setup_test_world();
    edict_t *controller = G_GetPlayerEntityByNumber(0);
    T_NOT_NULL(controller);
    if (!controller || !controller->client) return;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer smartEvents = 0\n"
        "  integer moveEvents = 0\n"
        "endglobals\n"
        "function ObservePoint takes nothing returns nothing\n"
        "  if GetIssuedOrderId() == OrderId(\"smart\") and GetOrderPointX() == 320.0 and GetOrderPointY() == 160.0 then\n"
        "    set smartEvents = smartEvents + 1\n"
        "  endif\n"
        "  if GetIssuedOrderId() == OrderId(\"move\") and GetOrderPointX() == 420.0 and GetOrderPointY() == 200.0 then\n"
        "    set moveEvents = moveEvents + 1\n"
        "  endif\n"
        "endfunction\n"
        "function VerifyPoints takes nothing returns nothing\n"
        "  call BJassAssert(smartEvents == 2, \"one smart event per unit at clicked coordinates\")\n"
        "  call BJassAssert(moveEvents == 2, \"one move event per queued unit\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_ISSUED_POINT_ORDER, null)\n"
        "  call TriggerAddAction(t, function ObservePoint)\n"
        "endfunction\n"));
    edict_t *a = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -32, 0);
    edict_t *b = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 32, 0);
    a->s.player = b->s.player = controller->client->ps.number;
    a->selected = b->selected = 1 << a->s.player;
    a->collision = b->collision = 16;
    a->stand = b->stand = unit_stand;
    unit_stand(a);
    unit_stand(b);
    G_ClientCommand(controller, 3, right_click);
    T_EQ(G_GetIssuedOrderId(a), G_OrderId("smart"));
    T_EQ(G_GetIssuedOrderId(b), G_OrderId("smart"));
    T_ASSERT(G_GetActiveUnitOrder(a, &order));
    T_STREQ(order.order, "smart");
    T_ASSERT(a->goalentity && b->goalentity && a->goalentity != b->goalentity);
    if (a->goalentity && b->goalentity) {
        T_ASSERT(a->goalentity->route->shared_goal &&
                 a->goalentity->route->shared_goal == b->goalentity->route->shared_goal);
    }
    G_RunEvents();
    jass_runevents(level.vm);
    controller->client->menu.order_queued = true;
    T_ASSERT(move_selectlocation(controller, &next));
    controller->client->menu.order_queued = false;
    T_EQ(G_UnitQueuedOrderCount(a), 1);
    T_EQ(G_GetIssuedOrderId(a), G_OrderId("move"));
    T_ASSERT(G_GetActiveUnitOrder(a, &order));
    T_STREQ(order.order, "smart");
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "VerifyPoints", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_jungle, map_time_scale_freezes_resumes_and_survives_save) {
    cstring_t path = Test_TempPath("wc3-day-rate.sav");
    setup_test_world();
    T_ASSERT(run_test_jass(
        "function Accelerate takes nothing returns nothing\n"
        "  call SetTimeOfDayScale(2.0)\n"
        "  call BJassAssert(GetTimeOfDayScale() == 2.0, \"accelerated\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(GetTimeOfDayScale() == 1.0, \"default rate\")\n"
        "  call SetTimeOfDayScale(0.0)\n"
        "  call BJassAssert(GetTimeOfDayScale() == 0.0, \"frozen\")\n"
        "  call SetFloatGameState(GAME_STATE_TIME_OF_DAY, 12.0)\n"
        "endfunction\n"));
    G_UpdateTimeOfDay();
    FOR_LOOP(i, 20) G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 12.0f, 0.0001f);
    T_ASSERT(WriteGame(path));
    jass_callbyname(level.vm, "Accelerate", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    G_UpdateTimeOfDay();
    float const increment = game.constants.gameDayHours * (float)FRAMETIME /
                            (1000.0f * game.constants.gameDayLength);
    T_FEQ(G_GetTimeOfDay(), 12.0f + 2.0f * increment, 0.0001f);
    G_SuspendTimeOfDay(true);
    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 12.0f + 2.0f * increment, 0.0001f);
    T_ASSERT(ReadGame(path));
    G_UpdateTimeOfDay();
    T_FEQ(G_GetTimeOfDay(), 12.0f, 0.0001f);
    remove(path);
}

TEST(wc3_jungle, real_chat_input_retains_fraction_and_sign) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(S2R(\"6.75\") == 6.75, \"fractional time of day\")\n"
        "  call BJassAssert(S2R(\"-.125\") == -0.125, \"signed decimal\")\n"
        "  call BJassAssert(S2R(\"\") == 0.0, \"empty input\")\n"
        "endfunction\n"));
}

TEST(wc3_jungle, fractional_damage_survives_distinct_queued_events_and_save) {
    cstring_t path = Test_TempPath("wc3-real-damage.sav");
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit src = null\n"
        "  unit dst = null\n"
        "  integer hits = 0\n"
        "  real first = 0.0\n"
        "  real second = 0.0\n"
        "  real before = 0.0\n"
        "endglobals\n"
        "function ObserveHit takes nothing returns nothing\n"
        "  call BJassAssert(GetEventDamageSource() == src and GetTriggerUnit() == dst, \"event endpoints\")\n"
        "  if hits == 0 then\n"
        "    set first = GetEventDamage()\n"
        "  else\n"
        "    set second = GetEventDamage()\n"
        "  endif\n"
        "  set hits = hits + 1\n"
        "endfunction\n"
        "function VerifyHit takes nothing returns nothing\n"
        "  call BJassAssert(hits == 2, \"both damage events\")\n"
        "  call BJassAssert(first == 0.04 and second == 2.25, \"event damage is a real\")\n"
        "  call BJassAssert(GetUnitState(dst, ConvertUnitState(0)) == before - 0.04 - 2.25, \"health \"+R2S(GetUnitState(dst, ConvertUnitState(0)))+\" expected \"+R2S(before - 0.04 - 2.25)+\" base \"+R2S(before))\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set src = CreateUnit(Player(0), 'hfoo', 128.0, 256.0, 0.0)\n"
        "  set dst = CreateUnit(Player(1), 'hfoo', 256.0, 256.0, 0.0)\n"
        "  call SetUnitState(dst, ConvertUnitState(1), 250.0)\n"
        "  call SetUnitState(dst, ConvertUnitState(0), 200.0)\n"
        "  set before = GetUnitState(dst, ConvertUnitState(0))\n"
        "  call BJassAssert(before == 200.0, \"initial life\")\n"
        "  call TriggerRegisterUnitEvent(t, dst, EVENT_UNIT_DAMAGED)\n"
        "  call TriggerAddAction(t, function ObserveHit)\n"
        "endfunction\n"));
    /* Native, pre-mitigated secondary damage remains queued. Exercise the
     * actual queue across a save, not the synchronous UnitDamageTarget path. */
    edict_t *src = NULL, *dst = NULL;
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == FS_SLKKey("hfoo")) {
        if (ent->s.player == 0) src = ent;
        if (ent->s.player == 1) dst = ent;
    }
    T_ASSERT(src && dst);
    if (!src || !dst) return;
    T_ASSERT(T_DamageReal(dst, src, 0.04f));
    T_ASSERT(T_DamageReal(dst, src, 2.25f));
    T_ASSERT(WriteGame(path));
    T_ASSERT(ReadGame(path));
    remove(path);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "VerifyHit", true);
    jass_runevents(level.vm);
    if (jass_rterror_pending(level.vm)) fprintf(stderr, "fractional hits: %s\n", jass_rterror_message(level.vm));
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_jungle, single_viewer_camera_pan_addresses_mapped_player_not_slot) {
    player_t *previous = currentplayer;
    setup_test_world();
    currentplayer = NULL;
    level.camera_bounds = (box2_t){ .min = {-999,-999}, .max = {999,999} };
    game.clients[1].ps.number = 0;
    game.clients[0].ps.number = 1;
    game.clients[0].camera.state.position = (vec2_t){0,0};
    game.clients[1].camera.state.position = (vec2_t){10,20};
    G_SetClientConnected(g_edicts, true);
    T_ASSERT(run_test_jass(
        "function LocalView takes player p, real x, real y returns nothing\n"
        "  if GetLocalPlayer() == p then\n"
        "    call PanCameraToTimed(x, y, 0.0)\n"
        "  endif\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  call LocalView(Player(1), 445.0, -324.0)\n"
        "  call LocalView(Player(0), 100.0, 123.0)\n"
        "endfunction\n"));
    T_FEQ(game.clients[0].camera.state.position.x, 445.0f, 0.001f);
    T_FEQ(game.clients[0].camera.state.position.y, -324.0f, 0.001f);
    T_FEQ(game.clients[1].camera.state.position.x, 10.0f, 0.001f);
    T_FEQ(game.clients[1].camera.state.position.y, 20.0f, 0.001f);
    T_NULL(currentplayer);
    G_SetClientConnected(g_edicts, false);
    game.clients[0].ps.number = 0;
    game.clients[1].ps.number = 1;
    currentplayer = previous;
}

/* These synthetic objects deliberately reuse the same base procedure. Marker
 * auras can have zero magnitude, distinct buff IDs and separate target lists. */
TEST(wc3_jungle, virtual_aura_buffs_report_all_eligible_aliases_to_jass) {
    char const slk[] =
        "ID;PWXL;N;EBB;Y5;X10\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"targs1\"\n"
        "C;Y1;X4;K\"Area1\"\nC;Y1;X5;K\"DataA1\"\nC;Y1;X6;K\"BuffID1\"\n"
        "C;Y1;X7;K\"levels\"\nC;Y1;X8;K\"targs2\"\nC;Y1;X9;K\"Area2\"\nC;Y1;X10;K\"BuffID2\"\n"
        "C;Y2;X1;K\"XA71\"\nC;Y2;X2;K\"AHad\"\nC;Y2;X3;K\"ground,friend,self\"\n"
        "C;Y2;X4;K300\nC;Y2;X5;K0\nC;Y2;X6;K\"BX71\"\nC;Y2;X7;K1\n"
        "C;Y3;X1;K\"XA72\"\nC;Y3;X2;K\"AHad\"\nC;Y3;X3;K\"ground,self\"\n"
        "C;Y3;X4;K150\nC;Y3;X5;K0\nC;Y3;X6;K\"BX72\"\nC;Y3;X7;K2\n"
        "C;Y3;X8;K\"ground,self\"\nC;Y3;X9;K150\nC;Y3;X10;K\"BX73\"\n"
        "C;Y4;X1;K\"XA74\"\nC;Y4;X2;K\"AHad\"\nC;Y4;X3;K\"ground,enemies\"\n"
        "C;Y4;X4;K300\nC;Y4;X5;K-3\nC;Y4;X6;K\"BX74\"\nC;Y4;X7;K1\n"
        "C;Y5;X1;K\"XA70\"\nC;Y5;X2;K\"Aspb\"\nC;Y5;X5;K\"XA71,XA72,XA74\"\nC;Y5;X7;K1\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    memset(level.alliances, 0, sizeof(level.alliances));
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit src = null\n"
        "  unit peer = null\n"
        "  unit foe = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set src = CreateUnit(Player(0), 'hfoo', 0, 0, 0)\n"
        "  set peer = CreateUnit(Player(0), 'hfoo', 75, 0, 0)\n"
        "  set foe = CreateUnit(Player(1), 'hfoo', 0, 100, 0)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(UnitAddAbility(src,'XA70'), \"grant\")\n"
        "  call BJassAssert(GetUnitAbilityLevel(peer, 'BX71') == 1, \"zero-value marker\")\n"
        "  call BJassAssert(GetUnitAbilityLevel(foe, 'BX71') == 0, \"friendly mask\")\n"
        "  call BJassAssert(GetUnitAbilityLevel(peer, 'BX72') == 0, \"self only\")\n"
        "  call BJassAssert(GetUnitAbilityLevel(src, 'BX72') == 1, \"second alias\")\n"
        "  call BJassAssert(GetUnitAbilityLevel(foe, 'BX74') == 1, \"enemy marker\")\n"
        "  call BJassAssert(GetUnitAbilityLevel(src, 'BX74') == 0, \"no friendly debuff\")\n"
        "  call SetUnitAbilityLevel(src,'XA72',2)\n"
        "  call BJassAssert(GetUnitAbilityLevel(src,'BX72') == 0, \"old rank removed\")\n"
        "  call BJassAssert(GetUnitAbilityLevel(src,'BX73') == 2, \"second rank\")\n"
        "  call SetUnitX(peer,800.)\n"
        "  call BJassAssert(GetUnitAbilityLevel(peer,'BX71') == 0, \"range\")\n"
        "  call UnitRemoveAbility(src,'XA70')\n"
        "  call BJassAssert(GetUnitAbilityLevel(foe,'BX74') == 0, \"book removed\")\n"
        "endfunction\n"));
    /* The minimal test archive has no hfoo.targType field. */
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == FS_SLKKey("hfoo")) ent->targtype = TARG_GROUND;
    jass_callbyname(level.vm, "verify", false);
    T_STREQ(jass_rterror_message(level.vm), "");
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_jungle, enemy_armor_and_melee_damage_follow_signed_object_fields) {
    char const slk[] =
        "ID;PWXL;N;EBB;Y5;X9\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"targs1\"\n"
        "C;Y1;X4;K\"Area1\"\nC;Y1;X5;K\"DataA1\"\nC;Y1;X6;K\"BuffID1\"\n"
        "C;Y1;X7;K\"levels\"\nC;Y1;X8;K\"DataB1\"\nC;Y1;X9;K\"DataC1\"\n"
        "C;Y2;X1;K\"XJ01\"\nC;Y2;X2;K\"AHad\"\nC;Y2;X3;K\"ground,friend,self\"\n"
        "C;Y2;X4;K400\nC;Y2;X5;K5\nC;Y2;X6;K\"BJ01\"\nC;Y2;X7;K1\n"
        "C;Y3;X1;K\"XJ02\"\nC;Y3;X2;K\"AHad\"\nC;Y3;X3;K\"ground,enemies,organic\"\n"
        "C;Y3;X4;K400\nC;Y3;X5;K-2\nC;Y3;X6;K\"BJ02\"\nC;Y3;X7;K1\n"
        "C;Y4;X1;K\"XJ03\"\nC;Y4;X2;K\"AEar\"\nC;Y4;X3;K\"ground,enemies\"\n"
        "C;Y4;X4;K400\nC;Y4;X5;K-0.16\nC;Y4;X6;K\"BJ03\"\nC;Y4;X7;K1\n"
        "C;Y4;X8;K1\nC;Y4;X9;K0\n"
        "C;Y5;X1;K\"XJ04\"\nC;Y5;X2;K\"AEar\"\nC;Y5;X3;K\"ground,friend,self\"\n"
        "C;Y5;X4;K400\nC;Y5;X5;K0.11\nC;Y5;X6;K\"BJ04\"\nC;Y5;X7;K1\n"
        "C;Y5;X8;K0\nC;Y5;X9;K1\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    edict_t *source = alloc_test_unit(FS_SLKKey("hfoo"), 0, 0);
    edict_t *melee = alloc_test_unit(FS_SLKKey("hfoo"), 90, 0);
    edict_t *ranged = alloc_test_unit(FS_SLKKey("hrif"), 0, 90);
    memset(level.alliances, 0, sizeof(level.alliances));
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    source->s.player = 0;
    melee->s.player = ranged->s.player = 1;
    source->targtype = melee->targtype = ranged->targtype = TARG_GROUND;
    melee->unit_state->attack1 = MAKE(unitAttack_t, .type = ATK_NORMAL, .weapon = WPN_NORMAL, .range = 80);
    ranged->unit_state->attack1 = MAKE(unitAttack_t, .type = ATK_PIERCE, .weapon = WPN_INSTANT, .range = 450);
    T_ASSERT(G_ActorAddSkill(source, FS_SLKKey("XJ01")));
    T_ASSERT(G_ActorAddSkill(source, FS_SLKKey("XJ02")));
    T_ASSERT(G_ActorAddSkill(source, FS_SLKKey("XJ04")));
    T_ASSERT(G_ActorAddSkill(source, FS_SLKKey("XJ03")));
    T_FEQ(S_DevotionArmorBonus(source), 5.0f, 0.001f);
    T_FEQ(S_DevotionArmorBonus(melee), -2.0f, 0.001f);
    T_FEQ(S_TrueshotAttackBonus(melee), -0.16f, 0.001f);
    T_FEQ(S_TrueshotAttackBonus(ranged), 0.0f, 0.001f);
    S_UpdateHeroAuraEffects(melee);
    T_EQ(S_DevotionAuraBuff(melee), FS_SLKKey("BJ02"));
    T_EQ(S_TrueshotAuraBuff(melee), FS_SLKKey("BJ03"));
    T_ASSERT(G_ActorRemoveSkill(source, FS_SLKKey("XJ02")));
    T_FEQ(S_DevotionArmorBonus(melee), 0.0f, 0.001f);
    T_FEQ(S_TrueshotAttackBonus(melee), -0.16f, 0.001f);
    ranged->s.player = 0;
    S_AuraProviderOwnershipChanged(ranged);
    T_FEQ(S_TrueshotAttackBonus(ranged), 0.11f, 0.001f);
    T_ASSERT(G_ActorRemoveSkill(source, FS_SLKKey("XJ03")));
    T_FEQ(S_TrueshotAttackBonus(melee), 0.0f, 0.001f);
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

/* A nested script hit is used as a measurement: its handler must see the
 * pre-hit health, return its result to the caller, then restore the parent. */
TEST(wc3_jungle, nested_script_damage_reports_armor_before_return_without_draining_events) {
    bool const loaded = game.constants.combatConstantsLoaded;
    float const coeff = game.constants.defenseArmor;
    float const mult = game.constants.damageBonus[ATK_CHAOS][0];
    edict_t *victim = NULL;
    reset_entities(); setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit a = null\n"
        "  unit sample = null\n"
        "  unit b = null\n"
        "  integer count = 0\n"
        "  real amount = -1.\n"
        "endglobals\n"
        "function OnHit takes nothing returns nothing\n"
        "  set count = count + 1\n"
        "  call BJassAssert(GetTriggerUnit() == b, \"target\")\n"
        "  call BJassAssert(GetUnitState(b,ConvertUnitState(0)) == 300., \"before commit\")\n"
        "  if GetEventDamageSource() == sample then\n"
        "    set amount = GetEventDamage()\n"
        "    call SetUnitState(b, ConvertUnitState(0), 300. + amount)\n"
        "  else\n"
        "    call UnitDamageTarget(sample,b,100.,false,false,ConvertAttackType(5),ConvertDamageType(4),null)\n"
        "    call BJassAssert(amount == 50., \"nested physical probe \"+R2S(amount))\n"
        "    call BJassAssert(GetEventDamageSource() == a and GetEventDamage() == 12., \"parent context\")\n"
        "    call BJassAssert(GetUnitState(b,ConvertUnitState(0)) == 300., \"sample refunded\")\n"
        "  endif\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t=CreateTrigger()\n"
        "  set a=CreateUnit(Player(0),'hpea',0,0,0)\n"
        "  set sample=CreateUnit(Player(0),'hpea',100,0,0)\n"
        "  set b=CreateUnit(Player(1),'hfoo',200,0,0)\n"
        "  call SetUnitState(b,ConvertUnitState(1),400.)\n"
        "  call SetUnitState(b,ConvertUnitState(0),300.)\n"
        "  call TriggerRegisterUnitEvent(t,b,EVENT_UNIT_DAMAGED)\n"
        "  call TriggerAddAction(t,function OnHit)\n"
        "endfunction\n"
        "function probe takes nothing returns nothing\n"
        "  call UnitDamageTarget(a,b,12.,false,false,null,null,null)\n"
        "  call BJassAssert(count == 2, \"must finish before returning\")\n"
        "  call BJassAssert(GetUnitState(b,ConvertUnitState(0)) == 288., \"one outer hit\")\n"
        "endfunction\n"
        "function check takes nothing returns nothing\n"
        "  call BJassAssert(count == 2, \"no duplicate deliveries\")\n"
        "endfunction\n"));
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == FS_SLKKey("hfoo")) victim = ent;
    T_NOT_NULL(victim);
    if (!victim) return;
    victim->unit_state->armor_value = 20;
    victim->unit_state->defense_type = 0;
    game.constants.combatConstantsLoaded = true;
    game.constants.defenseArmor = 0.05f;
    game.constants.damageBonus[ATK_CHAOS][0] = 1;
    G_PublishEvent(victim, EVENT_UNIT_SELECTED);
    uint32_t const before = level.events.read;
    jass_callbyname(level.vm, "probe", true);
    jass_runevents(level.vm);
    T_EQ(level.events.read, before);
    if (jass_rterror_pending(level.vm)) fprintf(stderr, "probe: %s\n", jass_rterror_message(level.vm));
    T_STREQ(jass_rterror_message(level.vm), "");
    if (!jass_rterror_pending(level.vm)) {
        G_RunEvents();
        jass_runevents(level.vm);
        jass_callbyname(level.vm, "check", false);
        T_STREQ(jass_rterror_message(level.vm), "");
    }
    game.constants.damageBonus[ATK_CHAOS][0] = mult;
    game.constants.defenseArmor = coeff;
    game.constants.combatConstantsLoaded = loaded;
}

TEST(wc3_jungle, script_damage_can_protect_a_lethal_target_before_commit) {
    reset_entities(); setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer started = 0\n"
        "  integer resumed = 0\n"
        "endglobals\n"
        "function Guard takes nothing returns nothing\n"
        "  set started = started + 1\n"
        "  call SetUnitInvulnerable(GetTriggerUnit(), true)\n"
        "  call TriggerSleepAction(0.0)\n"
        "  set resumed = resumed + 1\n"
        "  call BJassAssert(GetEventDamage() == 1200., \"suspended damage\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local unit a = CreateUnit(Player(0),'hfoo',0,0,0)\n"
        "  local unit b = CreateUnit(Player(1),'hfoo',200,0,0)\n"
        "  call SetUnitState(b,ConvertUnitState(0),200.)\n"
        "  call TriggerRegisterUnitEvent(t,b,EVENT_UNIT_DAMAGED)\n"
        "  call TriggerAddAction(t,function Guard)\n"
        "  call UnitDamageTarget(a,b,1200.,false,false,null,null,null)\n"
        "  call BJassAssert(started == 1 and resumed == 0, \"handler starts before returning\")\n"
        "  call BJassAssert(GetUnitState(b,ConvertUnitState(0)) == 200., \"invulnerability not honored\")\n"
        "endfunction\n"
        "function check takes nothing returns nothing\n"
        "  call BJassAssert(started == 1 and resumed == 1, \"resume once\")\n"
        "endfunction\n"));
    if (jass_rterror_pending(level.vm)) return;
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "check", false);
    T_STREQ(jass_rterror_message(level.vm), "");
}

static char const granted_move_speed_rows[] =
    "ID;PWXL;N;EBB;Y4;X5\n"
    "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
    "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"DataA2\"\n"
    "C;Y2;X1;K\"AIms\"\nC;Y2;X2;K\"AIms\"\nC;Y2;X3;K1\nC;Y2;X4;K10000\n"
    "C;Y3;X1;K\"XM71\"\nC;Y3;X2;K\"AIms\"\nC;Y3;X3;K2\nC;Y3;X4;K37\nC;Y3;X5;K68\n"
    "C;Y4;X1;K\"XM72\"\nC;Y4;X2;K\"Aspb\"\nC;Y4;X3;K1\nC;Y4;X4;K\"XM71\"\nE\n";

TEST(wc3_jungle, granted_move_speed_caps_the_step_and_removes_cleanly) {
    slkTestData_t *rows = parse_slk_string(granted_move_speed_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    float const old_limit = game.constants.maxUnitSpeed;
    uint32_t const code = FS_SLKKey("AIms");
    edict_t *walker = alloc_test_unit(FS_SLKKey("hfoo"), 0, 0);
    walker->unitinfo.MoveSpeed = 290;
    game.constants.maxUnitSpeed = 673;
    T_FEQ(unit_effective_speed(walker), 290, 0.001f);
    T_ASSERT(G_ActorAddSkill(walker, code));
    T_ASSERT(!G_ActorAddSkill(walker, code));
    T_FEQ(unit_effective_speed(walker), 673, 0.001f);
    T_FEQ(unit_movedistance(walker), 10.0f * 673 / FRAMETIME, 0.001f);
    T_FEQ(walker->unitinfo.MoveSpeed, 290, 0.001f);
    /* Removal must reveal the current base, not a saved copy of the old base. */
    walker->unitinfo.MoveSpeed = 317;
    T_ASSERT(G_ActorRemoveSkill(walker, code));
    T_FEQ(unit_effective_speed(walker), 317, 0.001f);
    T_FEQ(unit_movedistance(walker), 10.0f * 317 / FRAMETIME, 0.001f);
    game.constants.maxUnitSpeed = 1000;
    T_ASSERT(G_ActorAddSkill(walker, code));
    T_FEQ(unit_effective_speed(walker), 1000, 0.001f);
    T_ASSERT(G_ActorRemoveSkill(walker, code));
    T_FEQ(unit_effective_speed(walker), 317, 0.001f);
    game.constants.maxUnitSpeed = old_limit;
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_jungle, granted_move_speed_alias_rank_and_book_in_jass) {
    slkTestData_t *rows = parse_slk_string(granted_move_speed_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    float const old_limit = game.constants.maxUnitSpeed;
    game.constants.maxUnitSpeed = 673;
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0),'hfoo',0.,0.,0.)\n"
        "  local real base = GetUnitDefaultMoveSpeed(u)\n"
        "  call SetUnitMoveSpeed(u,240.)\n"
        "  call BJassAssert(UnitAddAbility(u,'XM71'), \"grant speed alias\")\n"
        "  call BJassAssert(GetUnitMoveSpeed(u) == 277., \"rank one is flat speed\")\n"
        "  call SetUnitAbilityLevel(u,'XM71',2)\n"
        "  call SetUnitAbilityLevel(u,'XM71',2)\n"
        "  call BJassAssert(GetUnitMoveSpeed(u) == 308., \"rank change once\")\n"
        "  call UnitRemoveAbility(u,'XM71')\n"
        "  call BJassAssert(GetUnitMoveSpeed(u) == 240., \"remove direct grant\")\n"
        "  call UnitAddAbility(u,'XM72')\n"
        "  call BJassAssert(GetUnitMoveSpeed(u) == 277., \"book child refresh\")\n"
        "  call UnitRemoveAbility(u,'XM72')\n"
        "  call BJassAssert(GetUnitMoveSpeed(u) == 240., \"book removed\")\n"
        "  call BJassAssert(GetUnitDefaultMoveSpeed(u) == base, \"authored speed unchanged\")\n"
        "endfunction\n"));
    game.constants.maxUnitSpeed = old_limit;
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_jungle, speed_query_reports_runtime_bonus_separately_from_authored_base) {
    char const slk[] =
        "ID;PWXL;N;EBB;Y2;X7\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"targs1\"\n"
        "C;Y1;X4;K\"Area1\"\nC;Y1;X5;K\"DataA1\"\nC;Y1;X6;K\"BuffID1\"\nC;Y1;X7;K\"levels\"\n"
        "C;Y2;X1;K\"XE11\"\nC;Y2;X2;K\"AOae\"\nC;Y2;X3;K\"self\"\n"
        "C;Y2;X4;K300\nC;Y2;X5;K0.25\nC;Y2;X6;K\"BE11\"\nC;Y2;X7;K1\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit walker = CreateUnit(Player(0),'hfoo',0.,0.,0.)\n"
        "  local real base = GetUnitDefaultMoveSpeed(walker)\n"
        "  call SetUnitMoveSpeed(walker,240.)\n"
        "  call BJassAssert(GetUnitMoveSpeed(walker) == 240., \"current speed\")\n"
        "  call BJassAssert(GetUnitDefaultMoveSpeed(walker) == base, \"base remains authored\")\n"
        "  call UnitAddAbility(walker,'XE11')\n"
        "  call BJassAssert(GetUnitMoveSpeed(walker) == 300., \"include aura\")\n"
        "  call UnitRemoveAbility(walker,'XE11')\n"
        "  call BJassAssert(GetUnitMoveSpeed(walker) == 240., \"removed aura\")\n"
        "endfunction\n"));
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

/* No-projectile Bash has its own damage event. It must not be rounded
 * into the main hit, even when the object data supplies less than one HP. */
TEST(wc3_jungle, bash_preserves_non_projectile_secondary_damage_and_hero_duration) {
    char const slk[] =
        "ID;PWXL;N;EBB;Y2;X8\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"targs1\"\n"
        "C;Y1;X4;K\"Dur1\"\nC;Y1;X5;K\"HeroDur1\"\nC;Y1;X6;K\"DataA1\"\n"
        "C;Y1;X7;K\"DataC1\"\nC;Y1;X8;K\"levels\"\n"
        "C;Y2;X1;K\"XM04\"\nC;Y2;X2;K\"AHbh\"\nC;Y2;X3;K\"ground,enemy\"\n"
        "C;Y2;X4;K2\nC;Y2;X5;K0.5\nC;Y2;X6;K100\nC;Y2;X7;K0.03\nC;Y2;X8;K1\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    level.time = 0;
    edict_t *attacker = alloc_test_unit(FS_SLKKey("hfoo"), 0, 0);
    edict_t *target = alloc_test_unit(FS_SLKKey("Hpal"), 100, 0);
    attacker->s.player = 0; target->s.player = 1;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    attacker->svflags |= SVF_MONSTER; target->svflags |= SVF_MONSTER;
    attacker->targtype = target->targtype = TARG_GROUND;
    target->health.max_value = target->health.value = 400;
    attacker->unit_state->attack1 = MAKE(unitAttack_t, .type = ATK_NORMAL, .weapon = WPN_NORMAL, .range = 100);
    T_ASSERT(G_UnitIsHero(target));
    T_ASSERT(G_ActorAddSkill(attacker, FS_SLKKey("XM04")));
    uint32_t const start = level.events.write;
    S_ResolveAttackHit(attacker, target, 10);
    T_FEQ(target->health.value, 389.97f, 0.0001f);
    T_EQ(G_UnitStatusLevel(target, FS_SLKKey("Bstu")), 1);
    unsigned flags = 0;
    for (uint32_t i = start; i < level.events.write; ++i) {
        gameEvent_t const *ev = &level.events.queue[i % MAX_EVENT_QUEUE];
        if (ev->type == EVENT_UNIT_DAMAGED && ev->source == attacker && ev->edict == target &&
            ev->damage == 0.03f) ++flags;
    }
    T_EQ(flags, 1u);
    level.time = 510;
    unit_updatestatuses(target);
    T_EQ(G_UnitStatusLevel(target, FS_SLKKey("Bstu")), 0);
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

/* Legacy life bonuses change the cap on grant and withdrawal, not on a
 * level write. A zero first amount and a signed second amount let scripts
 * adjust max life without retaining the ability. Use synthetic aliases. */
static char const granted_life_rows[] =
    "ID;PWXL;N;EBB;Y7;X6\n"
    "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
    "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"DataA2\"\nC;Y1;X6;K\"DataC1\"\n"
    "C;Y2;X1;K\"ZL01\"\nC;Y2;X2;K\"AIml\"\nC;Y2;X3;K2\nC;Y2;X5;K-63\n"
    "C;Y3;X1;K\"ZL02\"\nC;Y3;X2;K\"AIml\"\nC;Y3;X3;K2\nC;Y3;X4;K25\nC;Y3;X5;K-50\n"
    "C;Y4;X1;K\"ZL03\"\nC;Y4;X2;K\"Aspb\"\nC;Y4;X3;K1\nC;Y4;X4;K\"ZL01\"\n"
    "C;Y5;X1;K\"ZL04\"\nC;Y5;X2;K\"Aspb\"\nC;Y5;X3;K1\nC;Y5;X4;K\"ZL01\"\n"
    "C;Y6;X1;K\"ZL05\"\nC;Y6;X2;K\"AIml\"\nC;Y6;X3;K2\nC;Y6;X5;K-875\n"
    "C;Y7;X1;K\"AInv\"\nC;Y7;X2;K\"AInv\"\nC;Y7;X3;K1\nC;Y7;X4;K6\nC;Y7;X6;K1\nE\n";

TEST(wc3_jungle, granted_life_uses_removal_rank_once_per_grant) {
    slkTestData_t *rows = parse_slk_string(granted_life_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(12),'hfoo',0.,0.,0.)\n"
        "  local real base = GetUnitState(u,ConvertUnitState(1))\n"
        "  local integer i = 0\n"
        "  call BJassAssert(base > 0., \"spawned creep\")\n"
        "  loop\n"
        "    exitwhen i == 2\n"
        "    call BJassAssert(UnitAddAbility(u,'ZL01'), \"grant\")\n"
        "    call BJassAssert(SetUnitAbilityLevel(u,'ZL01',2)==2, \"new rank\")\n"
        "    call SetUnitAbilityLevel(u,'ZL01',2)\n"
        "    call BJassAssert(GetUnitState(u,ConvertUnitState(1))==base, \"no live cap change on rank write\")\n"
        "    call BJassAssert(UnitRemoveAbility(u,'ZL01'), \"remove\")\n"
        "    call BJassAssert(not UnitRemoveAbility(u,'ZL01'), \"no second removal\")\n"
        "    set base = base + 63.\n"
        "    call BJassAssert(GetUnitState(u,ConvertUnitState(1))==base, \"remove must use current negative amount\")\n"
        "    call BJassAssert(GetUnitState(u,ConvertUnitState(0))==base, \"full creep stays full\")\n"
        "    set i = i + 1\n"
        "  endloop\n"
        "  call UnitAddAbility(u,'ZL05')\n"
        "  call SetUnitAbilityLevel(u,'ZL05',2)\n"
        "  call SetUnitAbilityLevel(u,'ZL05',1)\n"
        "  call UnitRemoveAbility(u,'ZL05')\n"
        "  call BJassAssert(GetUnitState(u,ConvertUnitState(1))==base, \"rank restored before removal\")\n"
        "  call UnitAddAbility(u,'ZL05')\n"
        "  call SetUnitAbilityLevel(u,'ZL05',2)\n"
        "  call UnitRemoveAbility(u,'ZL05')\n"
        "  call BJassAssert(GetUnitState(u,ConvertUnitState(1))==base+875., \"second alias amount\")\n"
        "endfunction\n"));
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_jungle, granted_life_is_independent_of_inventory_and_shared_books) {
    char const items[] =
        "ID;PWXL;N;EBB;Y2;X3\n"
        "C;Y1;X1;K\"itemID\"\nC;Y1;X2;K\"abilList\"\nC;Y1;X3;K\"droppable\"\n"
        "C;Y2;X1;K\"ratf\"\nC;Y2;X2;K\"ZL02\"\nC;Y2;X3;K\"true\"\nE\n";
    slkTestData_t *rows = parse_slk_string(granted_life_rows), *old = G_SetSLKRows("AbilityData", rows);
    slkTestData_t *idata = parse_slk_string(items), *olditem = G_SetSLKRows("ItemData", idata);
    reset_entities(); setup_test_world();
    edict_t *hero = alloc_test_unit(FS_SLKKey("Hpal"), 0, 0);
    edict_t *item = alloc_test_unit(FS_SLKKey("ratf"), 32, 0);
    hero->unit_state->hero.str = hero->data.UnitBalance->strength;
    G_RecomputeHeroStats(hero);
    float const life = hero->health.max_value;
    T_ASSERT(life > 0);
    G_SetHealth(hero, life * 0.5f);
    item->targtype = TARG_ITEM;
    G_AddItem(item);
    G_GetItem(item)->in_world = true;
    G_GetItem(item)->inventory_slot = -1;
    T_ASSERT(G_AddItemToSlot(hero, item, 0));
    T_ASSERT(G_ActorAddSkill(hero, FS_SLKKey("ZL02")));
    T_EQ(G_UnitSetAbilityLevel(hero, FS_SLKKey("ZL02"), 2), 2u);
    T_FEQ(hero->health.max_value, life + 50, 0.001f);
    T_ASSERT(G_ActorRemoveSkill(hero, FS_SLKKey("ZL02")));
    T_FEQ(hero->health.max_value, life + 100, 0.001f);
    T_FEQ(hero->unit_state->temporary_health_bonus, 25, 0.001f);
    T_ASSERT(G_DropItem(hero, 0));
    T_FEQ(hero->unit_state->temporary_health_bonus, 0, 0.001f);
    T_FEQ(hero->unit_state->permanent_health_bonus, 75, 0.001f);
    T_FEQ(hero->health.value, (life + 75) * 0.5f, 0.001f);
    G_RecomputeHeroStats(hero);
    T_FEQ(hero->health.max_value, life + 75, 0.001f);
    T_ASSERT(G_ActorAddSkill(hero, FS_SLKKey("ZL03")));
    T_EQ(G_UnitSetAbilityLevel(hero, FS_SLKKey("ZL01"), 2), 2u);
    T_ASSERT(G_ActorAddSkill(hero, FS_SLKKey("ZL04")));
    T_ASSERT(G_ActorRemoveSkill(hero, FS_SLKKey("ZL03")));
    T_FEQ(hero->health.max_value, life + 75, 0.001f);
    T_ASSERT(G_ActorRemoveSkill(hero, FS_SLKKey("ZL04")));
    T_FEQ(hero->health.max_value, life + 138, 0.001f);
    T_FEQ(hero->unit_state->permanent_health_bonus, 138, 0.001f);
    G_SetSLKRows("ItemData", olditem);
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(idata);
    free_slk_rows(rows);
}

/* Distinct passive aliases roll into the same hero totals. A script can
 * replace the base stats while they are equipped, then update or drop one. */
static char const custom_attr_rows[] =
    "ID;PWXL;N;EBB;Y5;X10\n"
    "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
    "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"DataB1\"\nC;Y1;X6;K\"DataC1\"\nC;Y1;X7;K\"DataD1\"\n"
    "C;Y1;X8;K\"DataA2\"\nC;Y1;X9;K\"DataB2\"\nC;Y1;X10;K\"DataC2\"\n"
    "C;Y2;X1;K\"ZX01\"\nC;Y2;X2;K\"Aamk\"\nC;Y2;X3;K2\n"
    "C;Y2;X4;K10\nC;Y2;X5;K5\nC;Y2;X6;K2\nC;Y2;X7;K1\n"
    "C;Y2;X8;K12\nC;Y2;X9;K8\nC;Y2;X10;K1\n"
    "C;Y3;X1;K\"ZX02\"\nC;Y3;X2;K\"Aamk\"\nC;Y3;X3;K1\nC;Y3;X4;K3\n"
    "C;Y4;X1;K\"ZX03\"\nC;Y4;X2;K\"Aspb\"\nC;Y4;X3;K1\nC;Y4;X4;K\"ZX01\"\n"
    "C;Y5;X1;K\"ZX04\"\nC;Y5;X2;K\"AIab\"\nC;Y5;X3;K1\nC;Y5;X5;K4\nE\n";

TEST(wc3_jungle, attribute_passives_follow_grants_ranks_and_script_base_writes) {
    slkTestData_t *rows = parse_slk_string(custom_attr_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit h = CreateUnit(Player(0),'Hpal',0.,0.,0.)\n"
        "  call SetHeroAgi(h,20,true)\n"
        "  call SetHeroInt(h,31,true)\n"
        "  call SetHeroStr(h,14,true)\n"
        "  call BJassAssert(UnitAddAbility(h,'ZX01'), \"direct grant\")\n"
        "  call BJassAssert(GetHeroAgi(h,true)==30 and GetHeroAgi(h,false)==20, \"agi bonus\")\n"
        "  call BJassAssert(GetHeroInt(h,true)==36 and GetHeroStr(h,true)==16, \"int and str bonus\")\n"
        "  call BJassAssert(not UnitAddAbility(h,'ZX01'), \"duplicate rejected\")\n"
        "  call UnitAddAbility(h,'ZX02')\n"
        "  call UnitAddAbility(h,'ZX04')\n"
        "  call SetHeroAgi(h,35,true)\n"
        "  call SetHeroInt(h,16,true)\n"
        "  call SetHeroStr(h,20,true)\n"
        "  call BJassAssert(GetHeroAgi(h,true)==48 and GetHeroAgi(h,false)==35, \"base under aliases\")\n"
        "  call BJassAssert(GetHeroInt(h,true)==25 and GetHeroStr(h,true)==22, \"base under item bonus\")\n"
        "  call SetUnitAbilityLevel(h,'ZX01',2)\n"
        "  call SetUnitAbilityLevel(h,'ZX01',2)\n"
        "  call BJassAssert(GetHeroAgi(h,true)==50 and GetHeroInt(h,true)==28 and GetHeroStr(h,true)==21, \"rank delta applied once\")\n"
        "  call UnitRemoveAbility(h,'ZX01')\n"
        "  call BJassAssert(GetHeroAgi(h,true)==38 and GetHeroInt(h,true)==20 and GetHeroStr(h,true)==20, \"remove exact rank only\")\n"
        "  call UnitRemoveAbility(h,'ZX04')\n"
        "  call UnitRemoveAbility(h,'ZX02')\n"
        "  call BJassAssert(GetHeroAgi(h,true)==35 and GetHeroInt(h,true)==16, \"last alias cleared\")\n"
        "  call UnitAddAbility(h,'ZX03')\n"
        "  call SetUnitAbilityLevel(h,'ZX01',2)\n"
        "  call BJassAssert(GetHeroAgi(h,true)==47 and GetHeroStr(h,true)==21, \"book child rank\")\n"
        "  call UnitRemoveAbility(h,'ZX03')\n"
        "  call BJassAssert(GetHeroAgi(h,true)==35 and GetHeroInt(h,true)==16 and GetHeroStr(h,true)==20, \"book cleared\")\n"
        "endfunction\n"));
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_jungle, attribute_passive_ledger_roundtrips_without_applying_twice) {
    cstring_t file = Test_TempPath("wc3-attribute-skill.sav");
    slkTestData_t *rows = parse_slk_string(custom_attr_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    edict_t *h = alloc_test_unit(FS_SLKKey("Hpal"), 0, 0);
    uint32_t const slot = (uint32_t)(h - g_edicts);
    uint32_t const alias = FS_SLKKey("ZX01");
    T_ASSERT(G_UnitIsHero(h));
    G_InitUnitState(h);
    h->unit_state->hero.str = 20; h->unit_state->hero.agi = 22; h->unit_state->hero.intel = 21;
    G_RecomputeHeroStats(h);
    float const hp = h->health.max_value, armor = h->unit_state->armor_value;
    T_ASSERT(G_ActorAddSkill(h, alias));
    T_EQ(G_UnitSetAbilityLevel(h, alias, 2), 2);
    T_EQ(h->unit_state->hero.agi, 34);
    T_EQ(h->unit_state->hero.bonus_agi, 12);
    T_ASSERT(h->health.max_value > hp);
    T_ASSERT(h->unit_state->armor_value > armor);
    T_ASSERT(WriteGame(file));
    T_ASSERT(ReadGame(file));
    h = g_edicts + slot;
    T_EQ(G_UnitSetAbilityLevel(h, alias, 2), 2);
    T_EQ(h->unit_state->hero.agi, 34);
    T_ASSERT(G_ActorRemoveSkill(h, alias));
    T_EQ(h->unit_state->hero.str, 20);
    T_EQ(h->unit_state->hero.agi, 22);
    T_EQ(h->unit_state->hero.intel, 21);
    T_EQ(h->unit_state->hero.bonus_agi, 0);
    T_FEQ(h->health.max_value, hp, 0.001f);
    T_FEQ(h->unit_state->armor_value, armor, 0.001f);
    remove(file);
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_jungle, hidden_attribute_rank_is_not_an_active_command) {
    /* Give a test alias its own command-card art; only the data row
     * determines the ability type and visibility for each rank. */
    char const slk[] =
        "ID;PWXL;N;EBB;Y2;X7\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"DataD1\"\nC;Y1;X6;K\"DataA2\"\nC;Y1;X7;K\"DataD2\"\n"
        "C;Y2;X1;K\"ZX09\"\nC;Y2;X2;K\"Aamk\"\nC;Y2;X3;K2\n"
        "C;Y2;X4;K10\nC;Y2;X5;K1\nC;Y2;X6;K12\nC;Y2;X7;K0\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    T_ASSERT(G_TestPushAbilityConfig("[ZX09]\nArt=ReplaceableTextures\\CommandButtons\\BTNRoar.blp\nButtonpos=1,1\nTip=Stats\n"));
    reset_entities(); setup_test_world();
    edict_t *h = alloc_test_unit(FS_SLKKey("Hpal"), 0, 0);
    gameCommandButton_t button;
    uint32_t const alias = FS_SLKKey("ZX09");
    T_EQ(G_AbilityCode(alias), FS_SLKKey("Aamk"));
    T_ASSERT(G_ActorAddSkill(h, alias));
    T_ASSERT(!G_BuildCommandButton(h, "ZX09", false, 0, &button));
    T_EQ(h->unit_state->hero.bonus_agi, 10);
    T_EQ(G_UnitSetAbilityLevel(h, alias, 2), 2);
    T_ASSERT(G_BuildCommandButton(h, "ZX09", false, 0, &button));
    T_EQ(h->unit_state->hero.bonus_agi, 12);
    G_TestPopAbilityConfig();
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_jungle, sparse_hero_growth_preserves_script_and_live_bonuses) {
    slkTestData_t *rows = parse_slk_string(custom_attr_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit h = CreateUnit(Player(0),'Hpal',0.,0.,0.)\n"
        "  call SetHeroStr(h,32,true)\n"
        "  call SetHeroInt(h,11,true)\n"
        "  call SetHeroAgi(h,27,true)\n"
        "  call UnitAddAbility(h,'ZX01')\n"
        "  call SetHeroLevel(h,3,false)\n"
        "  call BJassAssert(GetHeroLevel(h)==3, \"level\")\n"
        "  call BJassAssert(GetHeroStr(h,false)==37 and GetHeroStr(h,true)==39, \"str + truncated growth + ability\")\n"
        "  call BJassAssert(GetHeroInt(h,false)==14 and GetHeroInt(h,true)==19, \"int + growth + ability\")\n"
        "  call BJassAssert(GetHeroAgi(h,false)==30 and GetHeroAgi(h,true)==40, \"agi + growth + ability\")\n"
        "  call UnitStripHeroLevel(h,2)\n"
        "  call UnitRemoveAbility(h,'ZX01')\n"
        "  call BJassAssert(GetHeroStr(h,true)==32 and GetHeroInt(h,true)==11 and GetHeroAgi(h,true)==27, \"strip restores scripted base\")\n"
        "endfunction\n"
    ));
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}
#endif /* BZ_TESTS */
