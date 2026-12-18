#ifdef BZ_TESTS
/*
 * t_rawcode.c: JASS rawcodes are big-endian integers, as in the original game.
 *
 * 'hfoo' is 0x68666F6F == 1751543663 for scripts, while the engine keeps its
 * little-endian four-character ids. The VM converts literals and the natives
 * listed in api_rawcode.h, so these tests write the decimal values on purpose.
 */

#include "test.h"
#include "../g_local.h"

bool run_test_jass(cstring_t src);
void setup_test_world(void);

static edict_t *rawcode_find_unit(uint32_t class_id) {
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == class_id) return g_edicts + i;
    }
    return NULL;
}

TEST(wc3_rawcode, literals_are_big_endian) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(I2S('hfoo') == \"1751543663\", \"I2S of a rawcode literal\")\n"
        "  call BJassAssert('hfoo' == 1751543663, \"decimal literal equals the rawcode\")\n"
        "  call BJassAssert('hfoo' == $68666F6F, \"hex literal equals the rawcode\")\n"
        "  call BJassAssert('A000' == 1093677104, \"A000\")\n"
        "endfunction\n"
    ));
}

TEST(wc3_rawcode, ordering_and_arithmetic_follow_the_text) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert('A000' < 'A001', \"A000 < A001\")\n"
        "  call BJassAssert('A00Z' < 'A010', \"A00Z < A010\")\n"
        "  call BJassAssert('A001' - 'A000' == 1, \"consecutive rawcodes differ by one\")\n"
        "  call BJassAssert('A000' + 42 == 'A00Z', \"A000 + 42 is A00Z\")\n"
        "endfunction\n"
    ));
}

TEST(wc3_rawcode, short_literals_are_unchanged) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert('d' == 100, \"one character\")\n"
        "  call BJassAssert('ab' == 24930, \"two characters\")\n"
        "  call BJassAssert('abc' == 6382179, \"three characters\")\n"
        "endfunction\n"
    ));
}

TEST(wc3_rawcode, unit_natives_take_and_return_big_endian_ids) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit literal = CreateUnit(Player(0), 'hbar', 0.0, 0.0, 0.0)\n"
        "  local unit decimal = CreateUnit(Player(0), 1751277938, 128.0, 0.0, 0.0)\n"
        "  call BJassAssert(literal != null, \"literal id creates a unit\")\n"
        "  call BJassAssert(decimal != null, \"decimal id creates a unit\")\n"
        "  call BJassAssert(GetUnitTypeId(literal) == 1751277938, \"GetUnitTypeId returns the big-endian id\")\n"
        "  call BJassAssert(GetUnitTypeId(decimal) == 'hbar', \"decimal creation yields the same type\")\n"
        "  call BJassAssert(I2S(GetUnitTypeId(literal)) == \"1751277938\", \"printed id\")\n"
        "endfunction\n"
    ));
}

TEST(wc3_rawcode, reforged_creation_natives_accept_big_endian_ids) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit u = BlzCreateUnitWithSkin(Player(0), 'hbar', 0.0, 0.0, 0.0, 'hbar')\n"
        "  local item i = BlzCreateItemWithSkin('spro', 64.0, 64.0, 'spro')\n"
        "  local destructable d = BlzCreateDestructableWithSkinPitchRollColor('DTsb', 128.0, 128.0, 0.0, 0.0, 0.0, 1.0, 0, 'DTsb', PLAYER_COLOR_RED)\n"
        "  call BJassAssert(GetUnitTypeId(u) == 'hbar', \"unit rawcode\")\n"
        "  call BJassAssert(GetItemTypeId(i) == 'spro', \"item rawcode\")\n"
        "  call BJassAssert(StringLength(GetDestructableName(d)) > 0, \"destructable name\")\n"
        "  call BJassAssert(GetDestructableTypeId(d) == 'DTsb', \"destructable rawcode\")\n"
        "endfunction\n"
    ));
}

TEST(wc3_rawcode, string_conversions_use_big_endian_ids) {
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(UnitId(\"h\") == 0, \"incomplete unit rawcode\")\n"
        "  call BJassAssert(AbilityId(\"\") == 0, \"empty ability rawcode\")\n"
        "  call BJassAssert(UnitId2String(1751543663) == \"hfoo\", \"UnitId2String\")\n"
        "  call BJassAssert(UnitId(\"hfoo\") == 1751543663, \"UnitId\")\n"
        "  call BJassAssert(AbilityId(\"A000\") == 1093677104, \"AbilityId\")\n"
        "  call BJassAssert(AbilityId2String(1093677104) == \"A000\", \"AbilityId2String\")\n"
        "endfunction\n"
    ));
}

/* Order ids and rawcodes share one integer (build and train orders carry the
 * unit's rawcode). Only values that no numeric order id can reach are
 * converted (order_mask): the largest id of the order table is 852597
 * (0xD0275), the smallest four-character rawcode with a printable first
 * letter is 0x30303030. Tested end to end through the order natives; the
 * string conversions of OrderId2String are deliberately not pinned, they
 * differ from retail outside the order table. */
TEST(wc3_rawcode, order_ids_convert_only_rawcode_values) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder;
    edict_t *footman;
    static UnitProfile_t const profile = { .builds = "hbar" };
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit testBuilder = null\n"
        "  unit testFootman = null\n"
        "endglobals\n"
        "function buildByDecimal takes nothing returns nothing\n"
        "  call BJassAssert(IssuePointOrderById(testBuilder, 1751277938, 64.0, 64.0), \"build order with the decimal rawcode\")\n"
        "  call BJassAssert(GetUnitCurrentOrder(testBuilder) == 1751277938, \"current order is the decimal rawcode\")\n"
        "  call BJassAssert(GetUnitCurrentOrder(testBuilder) == 'hbar', \"current order is the literal rawcode\")\n"
        "endfunction\n"
        "function numericOrder takes nothing returns nothing\n"
        "  call BJassAssert(IssuePointOrderById(testFootman, 851986, 200.0, 200.0), \"move order by number\")\n"
        "  call BJassAssert(GetUnitCurrentOrder(testFootman) == 851986, \"numeric order id is not converted\")\n"
        "  call BJassAssert(GetUnitCurrentOrder(testFootman) == OrderId(\"move\"), \"same as the order string\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set testBuilder = CreateUnit(Player(0), 'hpea', -128.0, -128.0, 0.0)\n"
        "  set testFootman = CreateUnit(Player(0), 'hfoo', 0.0, 0.0, 0.0)\n"
        "endfunction\n"));

    builder = rawcode_find_unit(MAKEFOURCC('h','p','e','a'));
    footman = rawcode_find_unit(MAKEFOURCC('h','f','o','o'));
    T_NOT_NULL(builder);
    T_NOT_NULL(footman);
    if (!builder || !footman) return;
    builder->data.UnitProfile = &profile;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    jass_callbyname(level.vm, "buildByDecimal", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_NOT_NULL(builder->orders);
    if (builder->orders) T_EQ(builder->orders->build_project, barracks);
    T_EQ(G_GetIssuedOrderId(builder), barracks);

    jass_callbyname(level.vm, "numericOrder", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_rawcode, table_is_sorted_and_terminated) {
    extern jassRawcode_t jass_rawcodes[];
    uint32_t count = 0;

    for (; jass_rawcodes[count].name; count++) {
        T_ASSERT(jass_rawcodes[count].mask || jass_rawcodes[count].order_mask);
        if (count) T_ASSERT(strcmp(jass_rawcodes[count - 1].name, jass_rawcodes[count].name) < 0);
    }
    T_ASSERT(count > 100);
}


TEST(wc3_jungle, random_creep_uses_current_rows_and_requested_level) {
    /* Use an isolated level, and check the id on the script side of the
     * rawcode boundary rather than comparing a JASS integer to MAKEFOURCC. */
    uint32_t const id = MAKEFOURCC('h','f','o','o');
    UnitData_t *data = (UnitData_t *)G_UnitData(id);
    UnitBalance_t *balance = (UnitBalance_t *)G_UnitBalance(id);
    UnitUI_t *ui = (UnitUI_t *)G_UnitUI(id);
    T_ASSERT(data->id == id && balance->id == id && ui->id == id);
    if (data->id != id || balance->id != id || ui->id != id) return;
    UnitData_t const old_data = *data;
    UnitBalance_t const old_balance = *balance;
    UnitUI_t const old_ui = *ui;
    data->race = "creeps";
    balance->level = 77;
    balance->tilesets = "*";
    ui->hostilePal = false;
    bool ok = run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call BJassAssert(ChooseRandomCreep(77) == 'hfoo', \"creep id\")\n"
        "  call BJassAssert(ChooseRandomCreep(78) == 0, \"unavailable level\")\n"
        "  call BJassAssert(ChooseRandomCreep(0) == 0, \"invalid level\")\n"
        "endfunction\n");
    *data = old_data;
    *balance = old_balance;
    *ui = old_ui;
    T_ASSERT(ok);
}

TEST(wc3_jungle, sparse_array_reads_are_typed_values_not_null_handles) {
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer array values\n"
        "  real array weights\n"
        "  boolean array flags\n"
        "  unit array targets\n"
        "endglobals\n"
        "function ReadCount takes integer i returns integer\n"
        "  return values[i]\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local integer i = 7\n"
        "  call BJassAssert(values[i] == 0, \"sparse integer default\")\n"
        "  call BJassAssert(0 == ReadCount(i), \"read through function\")\n"
        "  call BJassAssert(weights[i] == 0., \"sparse real default\")\n"
        "  call BJassAssert(flags[i] == false, \"sparse boolean default\")\n"
        "  call BJassAssert(targets[i] == null, \"missing handle remains null\")\n"
        "  if values[i] == 0 then\n"
        "    set values[i] = values[i] + 1\n"
        "  endif\n"
        "  call BJassAssert(values[i] == 1 and values[i+1] == 0, \"no alias with adjacent entry\")\n"
        "  set values[i] = 0\n"
        "  call BJassAssert(values[i] == values[0], \"explicit and default zero agree\")\n"
        "endfunction\n"));
}

TEST(wc3_jungle, current_order_tracks_execution_not_the_last_event) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit f = null\n"
        "endglobals\n"
        "function CheckAttack takes nothing returns nothing\n"
        "  call BJassAssert(GetUnitCurrentOrder(f) == OrderId(\"attack\"), \"queued move has not started\")\n"
        "endfunction\n"
        "function CheckMove takes nothing returns nothing\n"
        "  call BJassAssert(GetUnitCurrentOrder(f) == OrderId(\"move\"), \"move started\")\n"
        "endfunction\n"
        "function CheckIdle takes nothing returns nothing\n"
        "  call BJassAssert(GetUnitCurrentOrder(f) == 0, \"no stale command while idle\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set f = CreateUnit(Player(0), 'hfoo', 0.0, 0.0, 0.0)\n"
        "  call BJassAssert(IssuePointOrderById(f, 851983, 400.0, 0.0), \"attack move accepted\")\n"
        "  call CheckAttack()\n"
        "endfunction\n"));
    edict_t *f = rawcode_find_unit(MAKEFOURCC('h','f','o','o'));
    T_NOT_NULL(f);
    if (!f) return;
    T_ASSERT(G_IssueUnitPointOrder(f, "move", &MAKE(vec2_t, 720, 100), true, 0, 0));
    T_EQ(G_UnitQueuedOrderCount(f), 1);
    T_EQ(G_GetIssuedOrderId(f), G_OrderId("move"));
    jass_callbyname(level.vm, "CheckAttack", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    jass_rterror_clear(level.vm);
    unit_stand(f);
    jass_callbyname(level.vm, "CheckMove", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    unit_stand(f);
    jass_callbyname(level.vm, "CheckIdle", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(G_GetIssuedOrderId(f), G_OrderId("move"));
}
#endif /* BZ_TESTS */
