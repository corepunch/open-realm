/*
 * t_hashtable.c — Patch 1.24 hashtable native coverage (InitHashtable / Save* / Load*).
 */
#ifdef BZ_TESTS

#include "../g_local.h"
#include "jass/jass.h"

bool run_test_jass(cstring_t src);

TEST(wc3_api, hashtable_scalar_round_trip_and_missing_keys) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local hashtable ht = InitHashtable()\n"
        "  call SaveInteger(ht, 1, 2, 42)\n"
        "  call SaveReal(ht, 1, 3, 3.5)\n"
        "  call SaveBoolean(ht, 1, 4, true)\n"
        "  call BJassAssert(SaveStr(ht, 1, 5, \"arthas\"), \"SaveStr failed\")\n"
        "  call BJassAssert(HaveSavedInteger(ht, 1, 2), \"missing integer\")\n"
        "  call BJassAssert(LoadInteger(ht, 1, 2) == 42, \"wrong integer\")\n"
        "  call BJassAssert(LoadReal(ht, 1, 3) == 3.5, \"wrong real\")\n"
        "  call BJassAssert(LoadBoolean(ht, 1, 4), \"wrong boolean\")\n"
        "  call BJassAssert(LoadStr(ht, 1, 5) == \"arthas\", \"wrong string\")\n"
        "  call BJassAssert(LoadInteger(ht, 9, 9) == 0, \"missing integer not 0\")\n"
        "  call BJassAssert(LoadReal(ht, 9, 9) == 0.0, \"missing real not 0\")\n"
        "  call BJassAssert(not LoadBoolean(ht, 9, 9), \"missing boolean not false\")\n"
        "  call BJassAssert(LoadStr(ht, 9, 9) == \"\", \"missing string not empty\")\n"
        "  call BJassAssert(LoadUnitHandle(ht, 9, 9) == null, \"missing unit not null\")\n"
        "endfunction\n"));
}

TEST(wc3_api, hashtable_type_isolation) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local hashtable ht = InitHashtable()\n"
        "  call SaveInteger(ht, 7, 8, 99)\n"
        "  call BJassAssert(HaveSavedInteger(ht, 7, 8), \"integer slot missing\")\n"
        "  call BJassAssert(not HaveSavedReal(ht, 7, 8), \"integer aliased real\")\n"
        "  call BJassAssert(not HaveSavedBoolean(ht, 7, 8), \"integer aliased boolean\")\n"
        "  call BJassAssert(not HaveSavedString(ht, 7, 8), \"integer aliased string\")\n"
        "  call BJassAssert(not HaveSavedHandle(ht, 7, 8), \"integer aliased handle\")\n"
        "  call BJassAssert(LoadUnitHandle(ht, 7, 8) == null, \"integer loaded as unit\")\n"
        "  call SaveStr(ht, 7, 8, \"x\")\n"
        "  call BJassAssert(HaveSavedString(ht, 7, 8), \"string overwrite missing\")\n"
        "  call BJassAssert(HaveSavedInteger(ht, 7, 8), \"typed slots must not collide\")\n"
        "endfunction\n"));
}

TEST(wc3_api, hashtable_flush_child_vs_parent) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local hashtable ht = InitHashtable()\n"
        "  call SaveInteger(ht, 1, 1, 10)\n"
        "  call SaveInteger(ht, 1, 2, 20)\n"
        "  call SaveInteger(ht, 2, 1, 30)\n"
        "  call FlushChildHashtable(ht, 1)\n"
        "  call BJassAssert(not HaveSavedInteger(ht, 1, 1), \"child flush left 1,1\")\n"
        "  call BJassAssert(not HaveSavedInteger(ht, 1, 2), \"child flush left 1,2\")\n"
        "  call BJassAssert(LoadInteger(ht, 2, 1) == 30, \"child flush wiped other parent\")\n"
        "  call FlushParentHashtable(ht)\n"
        "  call BJassAssert(not HaveSavedInteger(ht, 2, 1), \"parent flush left 2,1\")\n"
        "endfunction\n"));
}

TEST(wc3_api, hashtable_remove_saved_by_type) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local hashtable ht = InitHashtable()\n"
        "  call SaveInteger(ht, 3, 4, 11)\n"
        "  call SaveReal(ht, 3, 4, 1.25)\n"
        "  call RemoveSavedInteger(ht, 3, 4)\n"
        "  call BJassAssert(not HaveSavedInteger(ht, 3, 4), \"RemoveSavedInteger failed\")\n"
        "  call BJassAssert(HaveSavedReal(ht, 3, 4), \"RemoveSavedInteger wiped real\")\n"
        "  call BJassAssert(LoadReal(ht, 3, 4) == 1.25, \"real value lost\")\n"
        "endfunction\n"));
}

TEST(wc3_api, hashtable_unit_and_group_handles) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local hashtable ht = InitHashtable()\n"
        "  local unit u = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  local group g = CreateGroup()\n"
        "  local integer uid\n"
        "  call BJassAssert(u != null, \"CreateUnit failed\")\n"
        "  call BJassAssert(SaveUnitHandle(ht, GetHandleId(u), 0, u), \"SaveUnitHandle failed\")\n"
        "  call BJassAssert(SaveGroupHandle(ht, 5, 6, g), \"SaveGroupHandle failed\")\n"
        "  set uid = GetHandleId(u)\n"
        "  call BJassAssert(uid != 0, \"GetHandleId(unit) was 0\")\n"
        "  call BJassAssert(GetHandleId(null) == 0, \"GetHandleId(null) not 0\")\n"
        "  call BJassAssert(LoadUnitHandle(ht, uid, 0) == u, \"LoadUnitHandle mismatch\")\n"
        "  call BJassAssert(LoadGroupHandle(ht, 5, 6) == g, \"LoadGroupHandle mismatch\")\n"
        "  call BJassAssert(HaveSavedHandle(ht, uid, 0), \"HaveSavedHandle unit missing\")\n"
        "endfunction\n"));
}

TEST(wc3_api, hashtable_destroyed_group_load) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local hashtable ht = InitHashtable()\n"
        "  local group g = CreateGroup()\n"
        "  call BJassAssert(SaveGroupHandle(ht, 1, 1, g), \"SaveGroupHandle failed\")\n"
        "  call DestroyGroup(g)\n"
        "  call BJassAssert(HaveSavedHandle(ht, 1, 1), \"destroy cleared hashtable slot\")\n"
        "  call BJassAssert(LoadGroupHandle(ht, 1, 1) == null, \"Load of destroyed group not null\")\n"
        "endfunction\n"));
}

TEST(wc3_api, hashtable_string_hash_known_vectors) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(StringHash(\"\") == 0, \"empty StringHash\")\n"
        "  call BJassAssert(StringHash(\"case\") == 1865766789, \"StringHash case\")\n"
        "  call BJassAssert(StringHash(\"CASE\") == 1865766789, \"StringHash CASE\")\n"
        "  call BJassAssert(StringHash(\"path/to\") == StringHash(\"path\\\\to\"), \"slash normalize\")\n"
        "  call BJassAssert(StringHash(\"path/to\") == -1197512958, \"StringHash path\")\n"
        "endfunction\n"));
}

TEST(wc3_api, hashtable_player_location_and_gethandleid_stable) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local hashtable ht = InitHashtable()\n"
        "  local player p = Player(0)\n"
        "  local location loc = Location(10.0, 20.0)\n"
        "  local integer a\n"
        "  local integer b\n"
        "  call BJassAssert(SavePlayerHandle(ht, 1, 1, p), \"SavePlayerHandle failed\")\n"
        "  call BJassAssert(SaveLocationHandle(ht, 1, 2, loc), \"SaveLocationHandle failed\")\n"
        "  call BJassAssert(LoadPlayerHandle(ht, 1, 1) == p, \"LoadPlayerHandle mismatch\")\n"
        "  call BJassAssert(LoadLocationHandle(ht, 1, 2) == loc, \"LoadLocationHandle mismatch\")\n"
        "  set a = GetHandleId(p)\n"
        "  set b = GetHandleId(p)\n"
        "  call BJassAssert(a == b and a != 0, \"GetHandleId not stable\")\n"
        "endfunction\n"));
}

/* Live hashtable globals must round-trip scalars and nested host handles through WriteGame/ReadGame. */
TEST(wc3_api, hashtable_save_load_scalars_and_unit) {
    cstring_t path = Test_TempPath("wc3-hashtable-save-test.bin");
    remove(path);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  hashtable ht = null\n"
        "  unit u = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set ht = InitHashtable()\n"
        "  set u = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call SaveInteger(ht, 1, 2, 42)\n"
        "  call SaveStr(ht, 1, 3, \"arthas\")\n"
        "  call SaveUnitHandle(ht, 1, 4, u)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(LoadInteger(ht, 1, 2) == 42, \"int\")\n"
        "  call BJassAssert(LoadStr(ht, 1, 3) == \"arthas\", \"str\")\n"
        "  call BJassAssert(LoadUnitHandle(ht, 1, 4) == u, \"unit\")\n"
        "endfunction\n"));
    T_ASSERT(WriteGame(path));
    T_ASSERT(ReadGame(path));
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    remove(path);
}

TEST(wc3_api, hashtable_save_load_nested_host_handles) {
    cstring_t path = Test_TempPath("wc3-hashtable-nested-save-test.bin");
    remove(path);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  hashtable ht = null\n"
        "  group g = null\n"
        "  timer t = null\n"
        "  trigger tr = null\n"
        "  texttag tt = null\n"
        "  multiboard mb = null\n"
        "  player p = null\n"
        "  item it = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set ht = InitHashtable()\n"
        "  set g = CreateGroup()\n"
        "  set t = CreateTimer()\n"
        "  set tr = CreateTrigger()\n"
        "  set tt = CreateTextTag()\n"
        "  set mb = CreateMultiboard()\n"
        "  set p = Player(0)\n"
        "  set it = CreateItem('ratf', 0.0, 0.0)\n"
        "  call SaveGroupHandle(ht, 2, 1, g)\n"
        "  call SaveTimerHandle(ht, 2, 2, t)\n"
        "  call SaveTriggerHandle(ht, 2, 3, tr)\n"
        "  call SaveTextTagHandle(ht, 2, 4, tt)\n"
        "  call SaveMultiboardHandle(ht, 2, 5, mb)\n"
        "  call SavePlayerHandle(ht, 2, 6, p)\n"
        "  call SaveItemHandle(ht, 2, 7, it)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(LoadGroupHandle(ht, 2, 1) == g, \"group\")\n"
        "  call BJassAssert(LoadTimerHandle(ht, 2, 2) == t, \"timer\")\n"
        "  call BJassAssert(LoadTriggerHandle(ht, 2, 3) == tr, \"trigger\")\n"
        "  call BJassAssert(LoadTextTagHandle(ht, 2, 4) == tt, \"texttag\")\n"
        "  call BJassAssert(LoadMultiboardHandle(ht, 2, 5) == mb, \"multiboard\")\n"
        "  call BJassAssert(LoadPlayerHandle(ht, 2, 6) == p, \"player\")\n"
        "  call BJassAssert(LoadItemHandle(ht, 2, 7) == it, \"item\")\n"
        "endfunction\n"));
    T_ASSERT(WriteGame(path));
    T_ASSERT(ReadGame(path));
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    remove(path);
}

/* SV_Map runs main() then ReadGame. Script-created units are unused on the
 * baseline until edict records land; nested handles must wait for that restore. */
TEST(wc3_api, hashtable_save_load_unit_survives_cleared_edicts) {
    cstring_t path = Test_TempPath("wc3-hashtable-cleared-edict-save-test.bin");
    remove(path);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  hashtable ht = null\n"
        "  unit u = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set ht = InitHashtable()\n"
        "  set u = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call SaveUnitHandle(ht, 1, 1, u)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(LoadUnitHandle(ht, 1, 1) == u, \"unit after baseline\")\n"
        "endfunction\n"));
    T_ASSERT(WriteGame(path));
    FOR_LOOP(i, globals.num_edicts) g_edicts[i].inuse = false;
    T_ASSERT(ReadGame(path));
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    remove(path);
}

TEST(wc3_api, hashtable_save_load_stale_unit_becomes_null) {
    cstring_t path = Test_TempPath("wc3-hashtable-stale-unit-save-test.bin");
    remove(path);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  hashtable ht = null\n"
        "  unit u = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set ht = InitHashtable()\n"
        "  set u = CreateUnit(Player(0), 'hpea', 0.0, 0.0, 0.0)\n"
        "  call SaveUnitHandle(ht, 1, 1, u)\n"
        "  call RemoveUnit(u)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(HaveSavedHandle(ht, 1, 1), \"slot kept\")\n"
        "  call BJassAssert(LoadUnitHandle(ht, 1, 1) == null, \"stale unit\")\n"
        "endfunction\n"));
    T_ASSERT(WriteGame(path));
    T_ASSERT(ReadGame(path));
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    remove(path);
}

/* A game timer can outlive a corpse. Loading the saved widget after its edict
 * slot is recycled must never redirect that timer to the replacement. */
TEST(wc3_api, hashtable_reused_unit_slot_cannot_remove_the_replacement) {
    edict_t *slot = NULL;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  hashtable ht = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 0., 0., 0.)\n"
        "  set ht = InitHashtable()\n"
        "  call SaveInteger(ht, 11, 22, 123)\n"
        "  call SaveUnitHandle(ht, 11, 22, u)\n"
        "  call SaveWidgetHandle(ht, 11, 23, u)\n"
        "  call KillUnit(u)\n"
        "  call BJassAssert(LoadUnitHandle(ht, 11, 22) == u, \"corpse still belongs to the same lifetime\")\n"
        "endfunction\n"
        "function expire takes nothing returns nothing\n"
        "  call RemoveUnit(LoadUnitHandle(ht, 11, 22))\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(HaveSavedHandle(ht, 11, 22), \"key retained\")\n"
        "  call BJassAssert(LoadInteger(ht, 11, 22) == 123, \"other type retained\")\n"
        "  call BJassAssert(LoadWidgetHandle(ht, 11, 23) == null, \"stale widget\")\n"
        "  call BJassAssert(LoadUnitHandle(ht, 11, 22) == null, \"stale unit\")\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','f','o','o')) slot = &g_edicts[i];
    T_NOT_NULL(slot);
    if (!slot) return;
    G_FreeEdict(slot);
    level.time += 2000;
    edict_t *next = SP_SpawnAtLocation(MAKEFOURCC('h','p','e','a'), 0, &MAKE(vec2_t, 64, 64));
    T_ASSERT(slot == next);
    if (slot != next) return;
    jass_callbyname(level.vm, "verify", false);
    T_STREQ(jass_rterror_message(level.vm), "");
    jass_callbyname(level.vm, "expire", false);
    T_ASSERT(!G_IsDeferredFree(next));
    G_RunDeferredFrees();
    T_ASSERT(next->inuse && next->class_id == MAKEFOURCC('h','p','e','a'));
}

TEST(wc3_api, hashtable_reused_unit_save_round_trip_keeps_only_the_new_handle) {
    cstring_t path = Test_TempPath("wc3-hashtable-reused-slot.bin");
    edict_t *slot = NULL;
    remove(path);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  hashtable ht = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  local unit u = CreateUnit(Player(0), 'hfoo', 0., 0., 0.)\n"
        "  set ht = InitHashtable()\n"
        "  call SaveUnitHandle(ht, 1, 1, u)\n"
        "  call SaveUnitHandle(ht, 1, 2, u)\n"
        "endfunction\n"
        "function replace takes nothing returns nothing\n"
        "  local unit v = CreateUnit(Player(0), 'hfoo', 64., 64., 0.)\n"
        "  call SaveUnitHandle(ht, 1, 2, v)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(HaveSavedHandle(ht, 1, 1), \"null handle slot must persist\")\n"
        "  call BJassAssert(LoadUnitHandle(ht, 1, 2) != null, \"overwritten handle missing\")\n"
        "  call BJassAssert(LoadUnitHandle(ht, 1, 1) == null, \"stale handle serialized as replacement\")\n"
        "endfunction\n"
        "function retired takes nothing returns nothing\n"
        "  call BJassAssert(LoadUnitHandle(ht, 1, 2) == null, \"restored handle now stale\")\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('h','f','o','o')) slot = &g_edicts[i];
    T_NOT_NULL(slot);
    if (!slot) return;
    uint32_t const index = (uint32_t)(slot - g_edicts);
    G_FreeEdict(slot);
    level.time += 2000;
    jass_callbyname(level.vm, "replace", false);
    T_ASSERT(slot->inuse && slot->class_id == MAKEFOURCC('h','f','o','o'));
    /* Do not read the stale handle before saving; the writer must reject it independently. */
    T_ASSERT(WriteGame(path));
    G_FreeEdict(slot);
    level.time += 2000;
    T_ASSERT(G_Spawn() == slot);
    T_ASSERT(ReadGame(path));
    slot = &g_edicts[index];
    T_ASSERT(slot->inuse && slot->class_id == MAKEFOURCC('h','f','o','o'));
    jass_callbyname(level.vm, "verify", false);
    T_STREQ(jass_rterror_message(level.vm), "");
    G_FreeEdict(slot);
    level.time += 2000;
    T_ASSERT(G_Spawn() == slot);
    jass_callbyname(level.vm, "retired", false);
    T_STREQ(jass_rterror_message(level.vm), "");
    remove(path);
}

TEST(wc3_api, hashtable_save_load_gethandleid_stable_slot) {
    cstring_t path = Test_TempPath("wc3-hashtable-handleid-save-test.bin");
    remove(path);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  hashtable ht = null\n"
        "  integer hid = 0\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set ht = InitHashtable()\n"
        "  set hid = GetHandleId(ht)\n"
        "  call SaveInteger(ht, hid, 0, 7)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(GetHandleId(ht) == hid, \"GetHandleId drifted\")\n"
        "  call BJassAssert(LoadInteger(ht, hid, 0) == 7, \"parent key lost\")\n"
        "endfunction\n"));
    T_ASSERT(WriteGame(path));
    T_ASSERT(ReadGame(path));
    jass_callbyname(level.vm, "verify", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    remove(path);
}


/* A retained location may outlive the temporary expression passed to Save.
 * Loads must remain aliases, not copies, including on removal. */
TEST(wc3_jungle, table_owns_temporary_locations_and_releases_aliases) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local hashtable h = InitHashtable()\n"
        "  local location alias = null\n"
        "  call SaveLocationHandle(h, 3, 1, Location(127.,341.))\n"
        "  call SaveLocationHandle(h, 3, 2, Location(-32.,-99.))\n"
        "  set alias = LoadLocationHandle(h, 3, 1)\n"
        "  call BJassAssert(GetLocationX(alias) == 127., \"temporary survives after Save\")\n"
        "  call MoveLocation(alias, 80., 15.)\n"
        "  call BJassAssert(GetLocationX(LoadLocationHandle(h,3,1)) == 80., \"alias updates stored location\")\n"
        "  call SaveLocationHandle(h, 4, 1, alias)\n"
        "  call RemoveSavedHandle(h,3,1)\n"
        "  call BJassAssert(GetLocationY(LoadLocationHandle(h,4,1)) == 15., \"another key owns its reference\")\n"
        "  call RemoveLocation(alias)\n"
        "  call BJassAssert(LoadLocationHandle(h,4,1) == null, \"removed alias is invalid\")\n"
        "  call SaveLocationHandle(h, 4, 1, Location(91., 2.))\n"
        "  set alias = LoadLocationHandle(h, 4, 1)\n"
        "  call FlushChildHashtable(h, 4)\n"
        "  call BJassAssert(GetLocationX(alias) == 91., \"loaded variable outlives flush\")\n"
        "  call FlushParentHashtable(h)\n"
        "  call RemoveLocation(alias)\n"
        "endfunction\n"));
}

TEST(wc3_jungle, periodic_timer_retains_subframe_remainder) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer firings = 0\n"
        "  timer clock = null\n"
        "endglobals\n"
        "function Pulse takes nothing returns nothing\n"
        "  set firings = firings + 1\n"
        "endfunction\n"
        "function Measure takes nothing returns nothing\n"
        "  call BJassAssert(firings == 10, \"1500ms of 150ms intervals\")\n"
        "  call DestroyTimer(clock)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set clock = CreateTimer()\n"
        "  call TimerStart(clock, 0.15, true, function Pulse)\n"
        "endfunction\n"));
    for (unsigned ms = 0; ms < 1500; ms += FRAMETIME) {
        G_RunTimers();
        jass_runevents(level.vm);
    }
    jass_callbyname(level.vm, "Measure", true);
    jass_runevents(level.vm);
    T_STREQ(jass_rterror_message(level.vm), "");
}

TEST(wc3_jungle, subframe_timer_respects_destroy_during_catchup) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer fastCount = 0\n"
        "endglobals\n"
        "function Fast takes nothing returns nothing\n"
        "  set fastCount = fastCount + 1\n"
        "  if fastCount == 3 then\n"
        "    call DestroyTimer(GetExpiredTimer())\n"
        "  endif\n"
        "endfunction\n"
        "function VerifyFast takes nothing returns nothing\n"
        "  call BJassAssert(fastCount == 3, \"destroy cancels remaining expirations\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  call TimerStart(CreateTimer(), 0.02, true, function Fast)\n"
        "endfunction\n"));
    G_RunTimers();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "VerifyFast", true);
    jass_runevents(level.vm);
    T_STREQ(jass_rterror_message(level.vm), "");
}

/* A destroyed timer can still have a visible handle. Completing multiple
 * registries' worth of transient work must not alias any surviving owner. */
TEST(wc3_jungle, destroyed_timer_pressure_keeps_script_aliases_and_live_timers) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  timer old = null\n"
        "  timer array alias\n"
        "  timer live = null\n"
        "  hashtable table = null\n"
        "  integer previous = 0\n"
        "  integer fired = 0\n"
        "endglobals\n"
        "function Tick takes nothing returns nothing\n"
        "  set fired = fired + 1\n"
        "endfunction\n"
        "function Burst takes nothing returns nothing\n"
        "  local integer i = 0\n"
        "  local timer t = null\n"
        "  loop\n"
        "    exitwhen i == 128\n"
        "    set t = CreateTimer()\n"
        "    call BJassAssert(t != null and t != old and t != live and t != alias[119], \"pinned timer\")\n"
        "    call BJassAssert(t != LoadTimerHandle(table, 1, 2), \"hashtable timer\")\n"
        "    call BJassAssert(not HaveSavedBoolean(table, 2, GetHandleId(t)), \"fresh identity\")\n"
        "    call SaveBoolean(table, 2, GetHandleId(t), true)\n"
        "    call TimerStart(t, 0.01, false, function Tick)\n"
        "    call DestroyTimer(t)\n"
        "    set i = i + 1\n"
        "  endloop\n"
        "endfunction\n"
        "function Check takes nothing returns nothing\n"
        "  call BJassAssert(previous == GetHandleId(old), \"stable identity\")\n"
        "  call BJassAssert(fired == 0, \"cancelled callbacks\")\n"
        "  call BJassAssert(TimerGetRemaining(live) > 1.0, \"paused timer intact\")\n"
        "  call ResumeTimer(live)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local timer t = CreateTimer()\n"
        "  set table = InitHashtable()\n"
        "  call SaveTimerHandle(table, 1, 2, t)\n"
        "  call DestroyTimer(t)\n"
        "  set old = CreateTimer()\n"
        "  set previous = GetHandleId(old)\n"
        "  call DestroyTimer(old)\n"
        "  set alias[119] = CreateTimer()\n"
        "  call DestroyTimer(alias[119])\n"
        "  set live = CreateTimer()\n"
        "  call TimerStart(live, 2.0, false, function Tick)\n"
        "  call PauseTimer(live)\n"
        "endfunction\n"));
    FOR_LOOP(i, (2 * MAX_TIMERS / 128) + 1) {
        jass_callbyname(level.vm, "Burst", true);
        jass_runevents(level.vm);
        if (jass_rterror_pending(level.vm)) {
            fprintf(stderr, "timer burst %u: %s\n", (unsigned)i, jass_rterror_message(level.vm));
            break;
        }
        G_RunTimers();
        jass_runevents(level.vm);
    }
    if (!jass_rterror_pending(level.vm)) {
        jass_callbyname(level.vm, "Check", true);
        jass_runevents(level.vm);
    }
    T_STREQ(jass_rterror_message(level.vm), "");
}
/* Sleep can leave the only reference in a parent frame. Neither that timer
 * nor a timer owned by a dialog/event can be handed out under pressure. */
TEST(wc3_jungle, collection_preserves_locals_dialogs_and_expiration_events) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  boolean resumed = false\n"
        "  timerdialog d = null\n"
        "  trigger tr = null\n"
        "endglobals\n"
        "function YieldOnce takes nothing returns nothing\n"
        "  call TriggerSleepAction(0.0)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local timer held = CreateTimer()\n"
        "  local integer key = GetHandleId(held)\n"
        "  local timer tmp = CreateTimer()\n"
        "  call DestroyTimer(held)\n"
        "  set d = CreateTimerDialog(tmp)\n"
        "  call DestroyTimer(tmp)\n"
        "  set tr = CreateTrigger()\n"
        "  set tmp = CreateTimer()\n"
        "  call TriggerRegisterTimerExpireEvent(tr,tmp)\n"
        "  call DestroyTimer(tmp)\n"
        "  set tmp = null\n"
        "  call YieldOnce()\n"
        "  call BJassAssert(key == GetHandleId(held), \"local aliased\")\n"
        "  set resumed = true\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(resumed, \"not resumed\")\n"
        "endfunction\n"));
    /* Full Blizzard.j preallocates its own timers during global init. */
    uint32_t const reserved = level.num_timers;
    T_ASSERT(reserved >= 3u && reserved < MAX_TIMERS);
    while (level.num_timers < MAX_TIMERS) G_TimerDestroy(G_AllocJassTimer());
    G_RunTimers();
    T_EQ(level.free_timer_count, MAX_TIMERS - reserved);
    gtimer_t *fresh = G_AllocJassTimer();
    T_ASSERT(fresh && fresh >= &level.timers[reserved]);
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify", false);
    T_STREQ(jass_rterror_message(level.vm), "");
}

TEST(wc3_jungle, recycled_timer_keeps_id_and_remaining_time_across_load) {
    cstring_t path = Test_TempPath("wc3-recycled-timer.bin");
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  timer t = null\n"
        "  integer key = 0\n"
        "  hashtable ht = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set ht = InitHashtable()\n"
        "endfunction\n"
        "function start takes nothing returns nothing\n"
        "  set t = CreateTimer()\n"
        "  set key = GetHandleId(t)\n"
        "  call SaveTimerHandle(ht, key, 1, t)\n"
        "  call TimerStart(t, 3., false, null)\n"
        "endfunction\n"
        "function verify takes nothing returns nothing\n"
        "  call BJassAssert(key == GetHandleId(t), \"lifetime lost\")\n"
        "  call BJassAssert(t == LoadTimerHandle(ht,key,1), \"handle drift\")\n"
        "  call BJassAssert(TimerGetRemaining(t) == 3., \"timer not restored\")\n"
        "endfunction\n"));
    uint32_t const slot = level.num_timers;
    while (level.num_timers < MAX_TIMERS / 2) G_TimerDestroy(G_AllocJassTimer());
    G_RunTimers();
    jass_callbyname(level.vm, "start", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(level.timers[slot].lifetime, 1u);
    T_ASSERT(WriteGame(path));
    G_TimerDestroy(&level.timers[slot]);
    level.timers[slot].lifetime++;
    T_ASSERT(ReadGame(path));
    T_EQ(level.free_timer_count, 0u);
    jass_callbyname(level.vm, "verify", false);
    T_STREQ(jass_rterror_message(level.vm), "");
    G_RunTimers();
    T_EQ(level.free_timer_count, MAX_TIMERS / 2 - slot - 1);
    T_ASSERT(level.timers[slot].running);
    remove(path);
}
#endif /* BZ_TESTS */
