#ifdef BZ_TESTS
#include "shared/test.h"
#include "../skills/s_skills.h"

edict_t *alloc_test_unit(uint32_t class_id, float x, float y);
void setup_test_world(void);
void reset_entities(void);
bool run_test_jass(cstring_t src);
void order_attack(edict_t *self, edict_t *target);
void T_Damage(edict_t *target, edict_t *attacker, int damage);
void G_RunEntities(void);
void monster_think(edict_t *self);
void SV_Physics_Toss(edict_t *ent);
void unit_build(edict_t *self, uint32_t class_id);
void attack_melee_cooldown(edict_t *self);
void ai_train_build(edict_t *self);
static slkTestData_t *building_install_repair_data(slkTestData_t **rows_out);
static void building_restore_repair_data(slkTestData_t *old, slkTestData_t *rows);

static bool lifecycle_stop_frame_seen, lifecycle_hold_frame_seen;
static bool lifecycle_move_frame_seen;
static uint32_t lifecycle_stop_frame_flags, lifecycle_hold_frame_flags, lifecycle_move_frame_flags;
static uint32_t lifecycle_stop_frame_texture, lifecycle_hold_frame_texture;

static void lifecycle_capture_command_frame(pfWriteType_t type, void const *value) {
    uiFrame_t const *frame;
    if (type != PF_UIFRAME || !value) return;
    frame = value;
    if (frame->flags.type != FT_COMMANDBUTTON) return;
    if (frame->onclick && !strcmp(frame->onclick, "button CmdStop")) {
        lifecycle_stop_frame_seen = true;
        lifecycle_stop_frame_flags = frame->flagsvalue;
        lifecycle_stop_frame_texture = frame->tex.index;
    } else if (frame->onclick && !strcmp(frame->onclick, "button CmdHoldPos")) {
        lifecycle_hold_frame_seen = true;
        lifecycle_hold_frame_flags = frame->flagsvalue;
        lifecycle_hold_frame_texture = frame->tex.index;
    } else if (frame->onclick && !strcmp(frame->onclick, "button CmdMove")) {
        lifecycle_move_frame_seen = true;
        lifecycle_move_frame_flags = frame->flagsvalue;
    }
}

/* Keep production order, acquisition, and death entry points active in this review fixture. */
static edict_t *review_order_unit_at(float x, float y, uint32_t owner) {
    edict_t *ent = alloc_test_unit(MAKEFOURCC('h','f','o','o'), x, y);
    ((mapInfo_t *)level.mapinfo)->players[owner].playerType = kPlayerTypeHuman;
    ent->s.player = owner;
    ent->svflags |= SVF_MONSTER;
    ent->movetype = MOVETYPE_STEP;
    ent->stand = unit_stand;
    ent->die = unit_die;
    ent->unitinfo.MoveSpeed = 300;
    ent->unit_state->attack1.type = ATK_NORMAL;
    ent->unit_state->attack1.range = 30;
    ent->unit_state->attack1.cooldown = 1;
    ent->unit_state->attack1.damageBase = 10;
    ent->unit_state->attack1.targetsAllowed = WC3_TARGET_FLAG_GROUND | WC3_TARGET_FLAG_STRUCTURE;
    ent->targtype = TARG_GROUND;
    ent->runtime.acquisition_range = 600;
    unit_stand(ent);
    gi.LinkEntity(ent);
    return ent;
}

static edict_t *review_order_unit(float x, uint32_t owner) { return review_order_unit_at(x, 0, owner); }

/* Travel owns scratch only while the order can advance; persistent guard/targets live separately. */
TEST(wc3_order_lifecycle, optional_movement_stop_pause_arrival_and_reuse) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    unit->think = monster_think;
    T_NULL(unit->movement);
    T_NOT_NULL(unit->orders);
    T_ASSERT(!G_UnitIsMoving(unit));
    vec2_t const point = { 300, 0 };
    T_ASSERT(unit_issueorder(unit, "move", &point));
    T_NOT_NULL(unit->movement);
    T_ASSERT(G_UnitIsMoving(unit));
    movement_t *first = unit->movement;
    vec2_t const origin = unit->s.origin2;
    G_SetUnitFlag(unit, UNIT_FLAG_PAUSED, true);
    level.time += FRAMETIME;
    G_RunEntities();
    T_ASSERT(unit->movement == first);
    T_FEQ(unit->s.origin2.x, origin.x, 0.001f);
    G_SetUnitFlag(unit, UNIT_FLAG_PAUSED, false);
    T_ASSERT(unit_issueimmediateorder(unit, "stop"));
    T_NULL(unit->movement);
    T_EQ(unit->orders->guard_state, GUARD_IDLE);
    T_ASSERT(unit_issueorder(unit, "move", &point));
    T_NOT_NULL(unit->movement);
    T_EQ(unit->movement->flow_generation, 0);
    /* Arrive through the real scheduler with a point inside the arrival tolerance. */
    unit->s.origin2 = point;
    unit->s.origin.x = point.x;
    level.time += FRAMETIME;
    G_RunEntities();
    T_NULL(unit->movement);
    T_ASSERT(unit->orders != NULL);
    T_ASSERT(unit_issueorder(unit, "move", &origin));
    T_NOT_NULL(unit->movement);
    unit_die(unit, NULL);
    T_NULL(unit->movement);
    G_FreeEdict(unit);
    T_NULL(unit->orders);
    T_NULL(unit->route);
    T_NULL(unit->wander);
}

/* PF-ORDER-08: a Patrol leg boundary admits the user FIFO, then resumes
 * with the same authored endpoints after the queued Move completes. */
TEST(wc3_order_lifecycle, patrol_shift_move_has_finite_handoff_and_continuation) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    vec2_t const b = {600.0f, 0.0f}, c = {850.0f, 20.0f};
    T_ASSERT(G_IssueUnitPointOrder(unit, "patrol", &b, false, 0, 0));
    vec2_t const original_a = unit->orders->patrol_a;
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &c, true, 0, 0));
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
    vec2_t const original_b = unit->orders->patrol_b;
    unit->s.origin2 = original_b;
    unit->s.origin.x = b.x;
    unit->s.origin.y = b.y;
    unit->currentmove->think(unit);
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
    T_ASSERT(unit->orders->patrol_resume_pending);
    T_NOT_NULL(unit->goalentity);
    T_FEQ(unit->goalentity->s.origin2.x, c.x, 0.01f);
    T_FEQ(unit->orders->patrol_resume_a.x, original_a.x, 0.01f);
    T_FEQ(unit->orders->patrol_resume_b.x, original_b.x, 0.01f);

    unit_stand(unit); /* Move C has finished; FIFO is empty */
    T_ASSERT(!unit->orders->patrol_resume_pending);
    T_ASSERT(unit->currentmove->proc == CAbilityPatrol);
    T_NOT_NULL(unit->goalentity);
    T_FEQ(unit->goalentity->s.origin2.x, original_a.x, 0.01f);
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
}

/* The ID maps to Patrol, but an entity target is not a pair of patrol
 * points or an implicit Move. Until there is an entity owner, rejection
 * must not silently release Hold or overwrite the accepted order. */
TEST(wc3_order_lifecycle, rejected_target_patrol_keeps_hold) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(450, 0);
    cstring_t const patrol = G_OrderId2String(851990);
    unitOrder_t active;
    T_STREQ(patrol, "patrol");
    T_ASSERT(unit_issueimmediateorder(unit, "holdposition"));
    T_ASSERT(unit->orders->holding_position);
    T_ASSERT(!unit_issuetargetorder(unit, patrol, ally));
    T_ASSERT(unit->orders->holding_position);
    T_ASSERT(G_GetActiveUnitOrder(unit, &active));
    T_STREQ(active.order, "holdposition");
    T_EQ(G_GetIssuedOrderId(unit), G_OrderId("holdposition"));
    T_NULL(unit->orders->follow_target);
    T_ASSERT(!unit->orders->patrol_active);
    T_NULL(unit->orders->patrol_goal);
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    T_ASSERT(!unit->orders->holding_position);
    T_ASSERT(unit->orders->follow_target == ally);
}

/* Exercise real A/B arrival, FIFO handoff, rejection and continuation.
 * A refused unqueued command must not cancel either owner. */
TEST(wc3_order_lifecycle, rejected_target_patrol_keeps_fifo_and_continuation) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(450, 0);
    vec2_t const b = {600, 0}, c = {850, 20}, d = {950, 40};
    T_ASSERT(G_IssueUnitPointOrder(unit, "patrol", &b, false, 0, 0));
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &c, true, 0, 0));
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &d, true, 0, 0));
    unit->s.origin2 = unit->orders->patrol_b;
    unit->s.origin.x = b.x;
    unit->s.origin.y = b.y;
    unit->currentmove->think(unit);
    T_ASSERT(unit->orders->patrol_resume_pending);
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
    T_NOT_NULL(unit->goalentity);
    T_FEQ(unit->goalentity->s.origin2.x, c.x, 0.01f);
    T_ASSERT(!unit_issuetargetorder(unit, "patrol", ally));
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
    T_ASSERT(unit->orders->patrol_resume_pending);
    T_FEQ(unit->goalentity->s.origin2.x, c.x, 0.01f);
    unit_stand(unit);
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
    T_NOT_NULL(unit->goalentity);
    T_FEQ(unit->goalentity->s.origin2.x, d.x, 0.01f);
    unit_stand(unit);
    T_ASSERT(unit->currentmove->proc == CAbilityPatrol);
    T_NOT_NULL(unit->goalentity);
    T_FEQ(unit->goalentity->s.origin2.x, 0.0f, 0.01f);
}

/* The same admission rule applies to other orders without a target
 * handler. A valid non-Shift replacement still supersedes queued work. */
TEST(wc3_order_lifecycle, rejected_target_wrong_shape_keeps_shift_until_replacement) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(450, 0);
    vec2_t const first = {300, 0}, next = {620, 0};
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &first, false, 0, 0));
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &next, true, 0, 0));
    T_ASSERT(!G_IssueUnitTargetOrder(unit, "holdposition", ally, true, 0));
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
    T_ASSERT(!G_IssueUnitTargetOrder(unit, "holdposition", ally, false, 0));
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
    T_NOT_NULL(unit->goalentity);
    T_FEQ(unit->goalentity->s.origin2.x, first.x, 0.01f);
    T_ASSERT(G_IssueUnitTargetOrder(unit, "move", ally, false, 0));
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
    T_ASSERT(unit->orders->follow_target == ally);
}

/* The script target-order API bypasses the CmdMove menu callback. A
 * rejected Move cannot silently tear down the last accepted intent. */
TEST(wc3_order_lifecycle, refused_move_target_retains_hold) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(100, 1);
    level.alliances[0][1] = 0;
    T_ASSERT(unit_issueimmediateorder(unit, "holdposition"));
    T_ASSERT(!unit_issuetargetorder(unit, G_OrderId2String(851986), enemy));
    T_ASSERT(unit->orders->holding_position);
    T_EQ(G_GetIssuedOrderId(unit), G_OrderId("holdposition"));
    T_NULL(unit->orders->follow_target);
}

TEST(wc3_order_lifecycle, refused_move_target_keeps_point_and_queued_successor) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(100, 1);
    vec2_t const first = { 400, 0 }, next = { 800, 0 };
    level.alliances[0][1] = 0;
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &first, false, 0, 0));
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &next, true, 0, 0));
    T_ASSERT(!unit_issuetargetorder(unit, "move", enemy));
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
    T_NOT_NULL(unit->goalentity);
    T_FEQ(unit->goalentity->s.origin2.x, first.x, 0.01f);
    unit_stand(unit);
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
    T_NOT_NULL(unit->goalentity);
    T_FEQ(unit->goalentity->s.origin2.x, next.x, 0.01f);
}

TEST(wc3_order_lifecycle, refused_move_target_dead_leader_not_accepted_by_old_pointer) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(500, 0);
    edict_t *enemy = review_order_unit(100, 1);
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    T_ASSERT(G_IssueUnitTargetOrder(unit, "attack", enemy, true, 0));
    G_SetHealth(ally, 0);
    T_ASSERT(unit->orders->follow_target == ally && M_IsDead(ally));
    T_ASSERT(!unit_issuetargetorder(unit, "move", ally));
    T_EQ(G_GetIssuedOrderId(unit), G_OrderId("attack"));
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
    unit->currentmove->think(unit);
    T_NULL(unit->orders->follow_target);
    T_ASSERT(unit->goalentity == enemy && unit->currentmove->proc == CAbilityAttack);
}

TEST(wc3_order_lifecycle, refused_move_target_accepts_valid_neutral_structure_category) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *shop = review_order_unit(500, 0);
    shop->s.player = PLAYER_NEUTRAL_PASSIVE;
    level.alliances[0][PLAYER_NEUTRAL_PASSIVE] |= 1u << ALLIANCE_PASSIVE;
    shop->targtype = TARG_STRUCTURE;
    G_SetUnitFlag(shop, UNIT_FLAG_INVULNERABLE, true);
    T_ASSERT(!G_UnitIsStructure(shop) && S_UnitInvulnerable(shop));
    T_ASSERT(unit_issueimmediateorder(unit, "holdposition"));
    T_ASSERT(unit_issuetargetorder(unit, G_OrderId2String(851986), shop));
    T_ASSERT(!unit->orders->holding_position);
    T_ASSERT(unit->orders->follow_target == shop && unit->goalentity == shop);
    T_EQ(unit->orders->follow_target_spawn_time, shop->spawn_time);
}

/* The original Patrol remains the executing command when the user FIFO
 * returns control, even after a save made during the intervening Move. */
static void review_arrive_at(edict_t *unit, vec2_t point) {
    unit->s.origin2 = point;
    unit->s.origin.x = point.x;
    unit->s.origin.y = point.y;
    gi.LinkEntity(unit);
    unit->currentmove->think(unit);
}

static void review_expect_same_patrol_order(edict_t const *unit, unitOrder_t const *original) {
    unitOrder_t active;
    T_ASSERT(G_GetActiveUnitOrder(unit, &active));
    T_STREQ(active.order, original->order);
    T_EQ(active.target_type, original->target_type);
    T_FEQ(active.point.x, original->point.x, 0.001f);
    T_FEQ(active.point.y, original->point.y, 0.001f);
    T_EQ(active.issuer_player, original->issuer_player);
    T_EQ(active.target_number, original->target_number);
    T_EQ(active.target_spawn_time, original->target_spawn_time);
    T_EQ(active.order_id, original->order_id);
    T_FEQ(active.group_speed, original->group_speed, 0.001f);
    T_EQ(active.group_move_id, original->group_move_id);
    T_FEQ(active.group_goal.x, original->group_goal.x, 0.001f);
    T_FEQ(active.group_goal.y, original->group_goal.y, 0.001f);
}

TEST(wc3_order_lifecycle, patrol_shift_save_reload_restores_executing_order) {
    cstring_t filename = Test_TempPath("wc3-patrol-shift-save.bin");
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    uint32_t const slot = unit->s.number;
    vec2_t const b = {600.0f, 0.0f}, c = {850.0f, 20.0f};
    unitOrder_t original, move;
    /* Preserve the original issuer, not the unit owner's or queued issuer's. */
    T_ASSERT(G_IssueUnitPointOrder(unit, "patrol", &b, false, 2, 0.0f));
    T_ASSERT(G_GetActiveUnitOrder(unit, &original));
    T_EQ(original.issuer_player, 2u);
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &c, true, 0, 0.0f));
    T_EQ(G_GetIssuedOrderId(unit), G_OrderId("move"));
    review_arrive_at(unit, b);
    T_ASSERT(unit->orders->patrol_resume_pending);
    T_ASSERT(G_GetActiveUnitOrder(unit, &move));
    T_STREQ(move.order, "move");
    T_ASSERT(WriteGame(filename));
    /* A cold or abandoned-session load cannot supply the prior patrol record. */
    G_ClearActiveUnitOrder(unit);
    G_ClearPatrolContinuation(unit);
    T_ASSERT(ReadGame(filename));
    remove(filename);
    unit = g_edicts + slot;
    T_ASSERT(unit->orders->patrol_resume_pending);
    T_ASSERT(G_GetActiveUnitOrder(unit, &move));
    T_STREQ(move.order, "move");
    uint32_t const last_issued_id = G_GetIssuedOrderId(unit);
    review_arrive_at(unit, c);
    T_EQ(G_GetIssuedOrderId(unit), last_issued_id);
    T_ASSERT(unit->currentmove->proc == CAbilityPatrol);
    T_ASSERT(unit->orders->patrol_active && !unit->orders->patrol_to_b);
    T_ASSERT(!unit->orders->patrol_resume_pending);
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
    T_FEQ(unit->goalentity->s.origin2.x, 0.0f, 0.01f);
    review_expect_same_patrol_order(unit, &original);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local group g = CreateGroup()\n"
        "  call GroupEnumUnitsInRange(g, 850, 20, 100, null)\n"
        "  call BJassAssert(GetUnitCurrentOrder(FirstOfGroup(g)) == 851990, \"restored patrol\")\n"
        "  call DestroyGroup(g)\n"
        "endfunction\n"));
    T_ASSERT(WriteGame(filename));
    G_ClearActiveUnitOrder(unit);
    T_ASSERT(ReadGame(filename));
    remove(filename);
    unit = g_edicts + slot;
    review_expect_same_patrol_order(unit, &original);
    T_ASSERT(unit->orders->patrol_active && !unit->orders->patrol_to_b);
}

TEST(wc3_order_lifecycle, patrol_invalid_queued_target_preserves_executing_order) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    edict_t *ally = review_order_unit(900, 0);
    vec2_t const b = {600.0f, 0.0f};
    unitOrder_t original;
    T_ASSERT(G_IssueUnitPointOrder(unit, "patrol", &b, false, 2, 0.0f));
    T_ASSERT(G_GetActiveUnitOrder(unit, &original));
    T_ASSERT(G_IssueUnitTargetOrder(unit, "move", ally, true, 0));
    T_EQ(G_GetIssuedOrderId(unit), G_OrderId("move"));
    ally->spawn_time++;
    review_arrive_at(unit, b);
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
    T_ASSERT(!unit->orders->patrol_resume_pending);
    T_EQ(G_GetIssuedOrderId(unit), G_OrderId("move"));
    T_ASSERT(unit->orders->patrol_active && !unit->orders->patrol_to_b);
    T_ASSERT(unit->currentmove->proc == CAbilityPatrol);
    T_FEQ(unit->goalentity->s.origin2.x, 0.0f, 0.01f);
    review_expect_same_patrol_order(unit, &original);
}

TEST(wc3_order_lifecycle, patrol_replacement_discards_prior_continuation) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    vec2_t const b = {600, 0}, c = {850, 20};
    unitOrder_t active;
    T_ASSERT(G_IssueUnitPointOrder(unit, "patrol", &b, false, 2, 0.0f));
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &c, true, 0, 0.0f));
    review_arrive_at(unit, b);
    T_ASSERT(unit->orders->patrol_resume_pending);
    T_STREQ(unit->orders->patrol_resume_order.order, "patrol");
    T_ASSERT(G_GetActiveUnitOrder(unit, &active));
    T_STREQ(active.order, "move");
    T_ASSERT(unit_issueimmediateorder(unit, "stop"));
    T_ASSERT(!unit->orders->patrol_resume_pending);
    T_ASSERT(!unit->orders->patrol_resume_order.order[0]);
    T_ASSERT(!unit->orders->patrol_active);
    T_NULL(unit->orders->patrol_goal);
    T_ASSERT(!G_ResumePatrolContinuation(unit));
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
}

/* No queued successor: ordinary Patrol continues alternating A/B. A blocked
 * intermediate route is never a successful endpoint crossing. */
TEST(wc3_order_lifecycle, patrol_no_queue_reverses_only_on_real_arrival) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    vec2_t const b = {600.0f, 0.0f};
    T_ASSERT(G_IssueUnitPointOrder(unit, "patrol", &b, false, 0, 0));
    vec2_t const original_b = unit->orders->patrol_b;
    /* Failed local progress without endpoint arrival must not flip the leg. */
    T_NOT_NULL(unit->movement);
    unit->movement->last_distance = M_DistanceToGoal(unit);
    unit->movement->last_origin = unit->s.origin2;
    unit->movement->blocked_frames = 50;
    unit->currentmove->think(unit);
    T_ASSERT(unit->orders->patrol_to_b);
    T_ASSERT(unit->s.origin2.x > 0.0f); /* resolved heading must allow recovery */
    unit->s.origin2 = original_b;
    unit->s.origin.x = b.x;
    unit->s.origin.y = b.y;
    unit->currentmove->think(unit);
    T_ASSERT(!unit->orders->patrol_to_b);
    T_FEQ(unit->goalentity->s.origin2.x, unit->orders->patrol_a.x, 0.01f);
    T_ASSERT(!unit->orders->patrol_resume_pending);
}

TEST(wc3_order_lifecycle, attackmove_stuck_keeps_shift_successor_pending) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    vec2_t const first = {600, 0}, successor = {900, 0};
    T_ASSERT(G_IssueUnitPointOrder(unit, "attack", &first, false, 0, 0));
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &successor, true, 0, 0));
    edict_t *const goal = unit->goalentity;
    unit->movement->last_distance = M_DistanceToGoal(unit);
    unit->movement->last_origin = unit->s.origin2;
    unit->movement->blocked_frames = 50;
    unit->currentmove->think(unit);
    T_ASSERT(unit->goalentity == goal);
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
}

/* A failed automatic chase remains a child of Attack Move. Target death must
 * return to X, while a later explicit replacement Move Y cancels that owner. */
TEST(wc3_order_lifecycle, attackmove_parent_survives_auto_target_and_replacement) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(320, 1);
    vec2_t const x = {900.0f, 0.0f}, y = {1000.0f, 30.0f};
    T_ASSERT(unit_issueorder(unit, "attack", &x));
    edict_t *parent = unit->orders->attackmove_waypoint;
    T_NOT_NULL(parent);
    order_attack(unit, enemy);
    T_Damage(enemy, unit, (int)enemy->health.value);
    T_ASSERT(unit->goalentity == parent);
    T_ASSERT(unit->currentmove->proc == CAbilityAttack);
    T_ASSERT(unit_issueorder(unit, "move", &y));
    T_NULL(unit->orders->attackmove_waypoint);
    T_ASSERT(Vector2_distance(&unit->goalentity->s.origin2, &y) <= 32.0f);
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
    /* Failed automatic chase suppression cannot alter explicit Attack/Move.
     * Acquisition retries the same live entity only after its deadline. */
    edict_t *failed = review_order_unit(320, 1);
    unit->orders->failed_chase_target = failed;
    unit->orders->failed_chase_target_spawn = failed->spawn_time;
    unit->orders->failed_chase_retry_at = level.time + 1500u;
    T_ASSERT(G_FindNearestEnemy(unit, 600.0f) != failed);
    level.time += 1501u;
    T_ASSERT(G_FindNearestEnemy(unit, 600.0f) == failed);
}

/* Follow's target is an incarnation, not an edict address. After auto combat
 * it tracks the latest position, then hands off the queued successor once. */
TEST(wc3_order_lifecycle, follow_combat_resumes_live_target_then_rejects_reused_slot) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    edict_t *ally = review_order_unit(420, 0), *enemy = review_order_unit(70, 1);
    vec2_t const c = {720.0f, 30.0f};
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    T_EQ(unit->orders->follow_target_spawn_time, ally->spawn_time);
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &c, true, 0, 0));
    order_attack(unit, enemy);
    ally->s.origin2.x = 600.0f;
    T_Damage(enemy, unit, (int)enemy->health.value);
    T_ASSERT(unit->goalentity == ally);
    T_FEQ(unit->goalentity->s.origin2.x, 600.0f, 0.01f);
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
    ally->spawn_time++;
    unit->currentmove->think(unit);
    T_NULL(unit->orders->follow_target);
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
    T_FEQ(unit->goalentity->s.origin2.x, c.x, 0.01f);
}

/* Use an actual enabled acquisition tick and a weapon-eligible enemy.
 * A queued replacement changes the last issued order, not the active one. */
static bool move_follow_scan_ready(edict_t *unit, edict_t *enemy) {
    for (unsigned tick = 0; tick < 10 && !G_ShouldAcquireThisFrame(unit); ++tick)
        level.time += FRAMETIME;
    return G_ShouldAcquireThisFrame(unit) &&
           G_FindNearestEnemy(unit, G_AcquisitionRange(unit)) == enemy;
}

TEST(wc3_order_lifecycle, move_follow_active_order_ignores_enemy_until_queued_attack) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(900, 0);
    edict_t *enemy = review_order_unit(160, 1);
    unitOrder_t active;
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    T_ASSERT(G_IssueUnitTargetOrder(unit, "attack", enemy, true, 0));
    T_EQ(G_GetIssuedOrderId(unit), G_OrderId("attack"));
    T_ASSERT(G_GetActiveUnitOrder(unit, &active));
    T_STREQ(active.order, "move");
    T_EQ(active.target_type, UNIT_ORDER_TARGET_ENTITY);
    T_ASSERT(move_follow_scan_ready(unit, enemy));
    unit->currentmove->think(unit);
    T_ASSERT(unit->currentmove->proc == CAbilityMove && unit->goalentity == ally);
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
    ally->spawn_time++;
    unit->currentmove->think(unit);
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
    T_ASSERT(unit->currentmove->proc == CAbilityAttack && unit->goalentity == enemy);
    T_NULL(unit->orders->follow_target);
}

/* A fresh process starts without any record of what a unit was executing, and
 * an in-process reload starts with whatever the abandoned session left there.
 * Drop or replace that record between save and load so only saved state counts. */
static edict_t *move_follow_reload(cstring_t filename, uint32_t slot) {
    static UnitWeapons_t const weapons = { .attacksEnabled = 3 };
    T_ASSERT(ReadGame(filename));
    remove(filename);
    /* Loading rebinds authored rows and the archive has no UnitWeapons.slk.
     * Rearm like alloc_test_unit, or the unit could never pick a fight. */
    g_edicts[slot].data.UnitWeapons = &weapons;
    return g_edicts + slot;
}

TEST(wc3_order_lifecycle, move_follow_save_reload_ignores_enemy_until_queued_attack) {
    cstring_t filename = Test_TempPath("wc3-move-follow-save.bin");
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(900, 0);
    edict_t *enemy = review_order_unit(160, 1);
    uint32_t const slot = unit->s.number;
    unitOrder_t active;
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    T_ASSERT(G_IssueUnitTargetOrder(unit, "attack", enemy, true, 0));
    T_ASSERT(WriteGame(filename));
    G_ClearActiveUnitOrder(unit);
    unit = move_follow_reload(filename, slot);
    T_ASSERT(G_GetActiveUnitOrder(unit, &active));
    T_STREQ(active.order, "move");
    T_EQ(active.target_type, UNIT_ORDER_TARGET_ENTITY);
    T_EQ(active.target_number, ally->s.number);
    T_EQ(active.target_spawn_time, ally->spawn_time);
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
    /* The enemy is eligible on this very tick, yet the follower keeps following. */
    T_ASSERT(move_follow_scan_ready(unit, enemy));
    unit->currentmove->think(unit);
    T_ASSERT(unit->currentmove->proc == CAbilityMove && unit->goalentity == ally);
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
    T_Damage(unit, enemy, 1);
    T_ASSERT(unit->currentmove->proc == CAbilityMove && unit->goalentity == ally);
    /* Scripts see the executing Move, not zero and not the queued Attack. */
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local group g = CreateGroup()\n"
        "  call GroupEnumUnitsInRange(g, 0, 0, 100, null)\n"
        "  call BJassAssert(GetUnitCurrentOrder(FirstOfGroup(g)) == 851986, \"restored move\")\n"
        "  call DestroyGroup(g)\n"
        "endfunction\n"));
    ally->spawn_time++;
    unit->currentmove->think(unit);
    T_EQ(G_UnitQueuedOrderCount(unit), 0u);
    T_ASSERT(unit->currentmove->proc == CAbilityAttack && unit->goalentity == enemy);
    T_ASSERT(G_GetActiveUnitOrder(unit, &active));
    T_STREQ(active.order, "attack");
}

TEST(wc3_order_lifecycle, move_follow_save_reload_stationary_does_not_retaliate) {
    cstring_t filename = Test_TempPath("wc3-move-follow-stationary-save.bin");
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(40, 0);
    edict_t *enemy = review_order_unit(160, 1);
    uint32_t const slot = unit->s.number;
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    unit->currentmove->think(unit);
    T_NULL(unit->movement);
    T_ASSERT(WriteGame(filename));
    G_ClearActiveUnitOrder(unit);
    unit = move_follow_reload(filename, slot);
    float const before = unit->health.value;
    T_ASSERT(move_follow_scan_ready(unit, enemy));
    T_Damage(unit, enemy, 1);
    T_ASSERT(unit->health.value < before && !M_IsDead(unit));
    unit->currentmove->think(unit);
    T_NULL(unit->movement);
    T_ASSERT(unit->currentmove->proc == CAbilityMove && unit->goalentity == ally);
}

/* Smart follow shares the walk behavior; only the saved order tells them apart. */
TEST(wc3_order_lifecycle, move_follow_save_reload_smart_still_acquires) {
    cstring_t filename = Test_TempPath("wc3-smart-follow-save.bin");
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(900, 0);
    edict_t *enemy = review_order_unit(160, 1);
    uint32_t const slot = unit->s.number;
    unitOrder_t active;
    T_ASSERT(unit_issuetargetorder(unit, "smart", ally));
    T_ASSERT(WriteGame(filename));
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    unit = move_follow_reload(filename, slot);
    T_ASSERT(G_GetActiveUnitOrder(unit, &active));
    T_STREQ(active.order, "smart");
    T_ASSERT(move_follow_scan_ready(unit, enemy));
    unit->currentmove->think(unit);
    T_ASSERT(unit->currentmove->proc == CAbilityAttack && unit->goalentity == enemy);
}

TEST(wc3_order_lifecycle, save_reload_idle_unit_drops_order_from_abandoned_session) {
    cstring_t filename = Test_TempPath("wc3-idle-order-save.bin");
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(900, 0);
    uint32_t const slot = unit->s.number;
    unitOrder_t active;
    T_ASSERT(WriteGame(filename));
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    T_ASSERT(G_GetActiveUnitOrder(unit, &active));
    unit = move_follow_reload(filename, slot);
    T_ASSERT(!G_GetActiveUnitOrder(unit, &active));
    T_NULL(unit->orders->follow_target);
}

/* A record attached to a freed edict would leak when the slot is reused. */
TEST(wc3_order_lifecycle, active_order_never_attaches_to_removed_unit) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    unitOrder_t const order = { .order = "move" };
    unitOrder_t active;
    G_FreeEdict(unit);
    G_SetActiveUnitOrder(unit, &order);
    T_NULL(unit->orders);
    T_ASSERT(!G_GetActiveUnitOrder(unit, &active));
}

TEST(wc3_order_lifecycle, move_follow_stationary_does_not_acquire_and_can_resume) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(40, 0);
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    unit->currentmove->think(unit);
    T_NULL(unit->movement);
    edict_t *enemy = review_order_unit(160, 1);
    T_ASSERT(move_follow_scan_ready(unit, enemy));
    unit->currentmove->think(unit);
    T_NULL(unit->movement);
    T_ASSERT(unit->currentmove->proc == CAbilityMove && unit->goalentity == ally);
    ally->s.origin2.x = 900;
    unit->currentmove->think(unit);
    T_NOT_NULL(unit->movement);
    T_ASSERT(unit->orders->follow_target == ally && unit->goalentity == ally);
    T_ASSERT(unit_issuetargetorder(unit, "attack", enemy));
    T_ASSERT(unit->currentmove->proc == CAbilityAttack && unit->goalentity == enemy);
    T_NULL(unit->orders->follow_target);
}

TEST(wc3_order_lifecycle, move_follow_stationary_takes_damage_without_auto_retaliation) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(40, 0);
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    unit->currentmove->think(unit);
    T_NULL(unit->movement);
    edict_t *enemy = review_order_unit(160, 1);
    float const before = unit->health.value;
    T_Damage(unit, enemy, 1);
    T_ASSERT(unit->health.value < before && !M_IsDead(unit));
    T_ASSERT(unit->orders->follow_target == ally);
    T_ASSERT(unit->currentmove->proc == CAbilityMove && unit->goalentity == ally);
    T_NULL(unit->movement);
}

TEST(wc3_order_lifecycle, move_follow_smart_still_acquires_even_with_move_queued) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(900, 0);
    edict_t *enemy = review_order_unit(160, 1);
    unitOrder_t active;
    T_ASSERT(unit_issuetargetorder(unit, "smart", ally));
    T_ASSERT(G_IssueUnitTargetOrder(unit, "move", ally, true, 0));
    T_ASSERT(G_GetActiveUnitOrder(unit, &active));
    T_STREQ(active.order, "smart");
    T_ASSERT(move_follow_scan_ready(unit, enemy));
    unit->currentmove->think(unit);
    T_ASSERT(unit->orders->follow_target == ally);
    T_ASSERT(unit->currentmove->proc == CAbilityAttack && unit->goalentity == enemy);
    T_EQ(G_UnitQueuedOrderCount(unit), 1u);
}

TEST(wc3_order_lifecycle, move_follow_stationary_smart_still_retaliates) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(40, 0);
    T_ASSERT(unit_issuetargetorder(unit, "smart", ally));
    unit->currentmove->think(unit);
    T_NULL(unit->movement);
    edict_t *enemy = review_order_unit(160, 1);
    float const before = unit->health.value;
    T_Damage(unit, enemy, 1);
    T_ASSERT(unit->health.value < before && !M_IsDead(unit));
    T_ASSERT(unit->currentmove->proc == CAbilityAttack && unit->goalentity == enemy);
}

TEST(wc3_order_lifecycle, move_follow_point_patrol_still_acquires) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(160, 1);
    vec2_t const point = { 900, 0 };
    T_ASSERT(G_IssueUnitPointOrder(unit, "patrol", &point, false, 0, 0));
    T_ASSERT(move_follow_scan_ready(unit, enemy));
    unit->currentmove->think(unit);
    T_ASSERT(unit->orders->patrol_active);
    T_NOT_NULL(unit->orders->patrol_goal);
    T_ASSERT(unit->currentmove->proc == CAbilityAttack && unit->goalentity == enemy);
}

TEST(wc3_order_lifecycle, stationary_follow_retains_intent_without_travel_scratch) {
    reset_entities();
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(40, 0);
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    T_NOT_NULL(unit->movement);
    unit->currentmove->think(unit);
    T_NULL(unit->movement);
    T_ASSERT(unit->orders->follow_target == ally);
    ally->s.origin2.x = 600;
    unit->currentmove->think(unit);
    T_NOT_NULL(unit->movement);
    T_ASSERT(unit->orders->follow_target == ally);
    order_stop(unit);
    T_NULL(unit->movement);
}

/* The same edict address may be reassigned to another unit between
 * follow frames. Target identity includes spawn_time, not only pointer. */
TEST(wc3_order_lifecycle, follow_reused_target_advances_queued_move) {
    reset_entities();
    setup_test_world();
    edict_t *follower = review_order_unit(0, 0);
    edict_t *ally = review_order_unit(400, 0);
    vec2_t const next = {150.0f, 0.0f};
    T_ASSERT(unit_issuetargetorder(follower, "move", ally));
    T_EQ(follower->orders->follow_target_spawn_time, ally->spawn_time);
    T_ASSERT(G_IssueUnitPointOrder(follower, "move", &next, true, 0, 0.0f));
    T_EQ(follower->orders->queue.count, 1);

    ally->spawn_time++; /* slot now belongs to another incarnation */
    follower->currentmove->think(follower);
    T_NULL(follower->orders->follow_target);
    T_EQ(follower->orders->follow_target_spawn_time, 0);
    T_EQ(follower->orders->queue.count, 0);
    T_ASSERT(follower->goalentity != ally);
    T_FEQ(follower->goalentity->s.origin2.x, next.x, 0.01f);
}

TEST(wc3_order_lifecycle, hold_position_does_not_chase_acquired_enemy) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(300, 1);
    T_ASSERT(S_HoldPosition(unit));
    level.time = 300 - (uint32_t)(unit - g_edicts) % 300;
    unit->currentmove->think(unit);
    T_ASSERT(unit->goalentity == enemy);
    T_ASSERT(unit->orders->holding_position);
    unit->currentmove->think(unit);
    T_FEQ(unit->s.origin.x, 0, 0.001f);
}

TEST(wc3_order_lifecycle, hold_attacks_in_range_then_stays_when_enemy_leaves) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(20, 1);
    T_ASSERT(S_HoldPosition(unit));
    level.time = 300 - (uint32_t)(unit - g_edicts) % 300;
    unit->currentmove->think(unit);
    unit->currentmove->think(unit);
    T_STREQ(unit->currentmove->animation, "attack");
    enemy->s.origin.x = 300;
    attack_melee_cooldown(unit);
    unit->currentmove->think(unit);
    unit->currentmove->think(unit);
    T_FEQ(unit->s.origin.x, 0, 0.001f);
    T_ASSERT(unit->orders->holding_position);
    T_STREQ(unit->currentmove->animation, "stand");
}

TEST(wc3_order_lifecycle, delayed_kill_preserves_new_move_order) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(300, 1);
    vec2_t point = {600, 0};
    T_ASSERT(unit_issuetargetorder(unit, "attack", enemy));
    edict_t *missile = G_Spawn();
    G_InitMissile(missile);
    missile->owner = unit;
    missile->goalentity = enemy;
    missile->velocity = 10000;
    missile->damage = 10000;
    missile->missile->attack_type = ATK_NORMAL;
    missile->missile->owner_spawn_time = unit->spawn_time;
    T_ASSERT(unit_issueorder(unit, "move", &point));
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &MAKE(vec2_t, .x = 800), true, 0, 0));
    umove_t const *move = unit->currentmove;
    /* A projectile resolves damage after its owner has already accepted Move. */
    SV_Physics_Toss(missile);
    T_ASSERT(M_IsDead(enemy));
    T_ASSERT(unit->currentmove == move);
    T_EQ(G_UnitQueuedOrderCount(unit), 1);
}

TEST(wc3_order_lifecycle, projectile_from_removed_attacker_is_discarded) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(300, 1);
    edict_t *missile = G_Spawn();
    float const health = enemy->health.value;

    G_InitMissile(missile);
    missile->owner = unit;
    missile->goalentity = enemy;
    missile->velocity = 10000;
    missile->damage = 10000;
    missile->missile->attack_type = ATK_NORMAL;
    missile->missile->owner_spawn_time = unit->spawn_time;
    missile->movetype = MOVETYPE_FLYMISSILE;
    G_FreeEdict(unit);

    SV_Physics_Toss(missile);

    T_ASSERT(!missile->inuse);
    T_FEQ(enemy->health.value, health, 0.001f);
}

TEST(wc3_order_lifecycle, explicit_attack_replaces_persistent_follow) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(500, 0);
    edict_t *enemy = review_order_unit(300, 1);
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    T_ASSERT(unit->orders->follow_target == ally);
    G_SetHealth(enemy, 0);
    T_ASSERT(!unit_issuetargetorder(unit, "attack", enemy));
    T_ASSERT(unit->orders->follow_target == ally);
    T_ASSERT(unit->goalentity == ally);
    G_SetHealth(enemy, enemy->health.max_value);
    T_ASSERT(unit_issuetargetorder(unit, "attack", enemy));
    T_Damage(enemy, unit, (int)enemy->health.value);
    T_NULL(unit->orders->follow_target);
}

TEST(wc3_order_lifecycle, queued_attack_preserves_follow_until_follow_completes) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(500, 0);
    edict_t *enemy = review_order_unit(300, 1);
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    T_ASSERT(G_IssueUnitTargetOrder(unit, "attack", enemy, true, 0));
    T_ASSERT(unit->orders->follow_target == ally);
    T_ASSERT(unit->goalentity == ally);
    T_EQ(G_UnitQueuedOrderCount(unit), 1);
    G_SetHealth(ally, 0);
    unit->currentmove->think(unit);
    T_ASSERT(unit->goalentity == enemy);
    T_NULL(unit->orders->follow_target);
    T_EQ(G_UnitQueuedOrderCount(unit), 0);
    T_Damage(enemy, unit, (int)enemy->health.value);
    T_STREQ(unit->currentmove->animation, "stand");
}

TEST(wc3_order_lifecycle, auto_attack_resumes_patrol_but_smart_attack_replaces_it) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *first = review_order_unit(300, 1);
    edict_t *second = review_order_unit(400, 1);
    order_patrol(unit, Waypoint_add(&MAKE(vec2_t, .x = 600)));
    order_attack(unit, first);
    T_Damage(first, unit, (int)first->health.value);
    T_ASSERT(unit->goalentity != NULL);
    T_FEQ(unit->goalentity->s.origin2.x, unit->orders->patrol_b.x, 0.01f);
    T_ASSERT(unit->currentmove->proc == CAbilityPatrol);
    T_ASSERT(unit_issuetargetorder(unit, "smart", second));
    T_ASSERT(unit->goalentity == second);
    T_ASSERT(unit->currentmove->proc == CAbilityAttack);
    T_Damage(second, unit, (int)second->health.value);
    T_ASSERT(!unit->orders->patrol_active);
    T_STREQ(unit->currentmove->animation, "stand");
}

TEST(wc3_order_lifecycle, animationless_melee_kill_preserves_resumed_follow) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *ally = review_order_unit(500, 0);
    edict_t *enemy = review_order_unit(20, 1);
    T_ASSERT(unit_issuetargetorder(unit, "move", ally));
    unit->unit_state->attack1.damagePoint = (float)FRAMETIME / 1000.0f;
    G_SetHealth(enemy, 1);
    order_attack(unit, enemy);
    unit->currentmove->think(unit);
    unit->currentmove->think(unit);
    T_ASSERT(M_IsDead(enemy));
    T_ASSERT(unit->goalentity == ally);
    T_ASSERT(unit->currentmove->proc == CAbilityMove);
}

TEST(wc3_order_lifecycle, finishing_repair_preserves_production_queue) {
    setup_test_world();
    slkTestData_t *rows, *old = building_install_repair_data(&rows);
    edict_t *worker = review_order_unit(0, 0);
    edict_t *building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0, 0);
    UnitAbilities_t abilities = { .abilList = "Arep" };
    worker->data.UnitAbilities = &abilities;
    building->stand = unit_stand;
    building->svflags |= SVF_MONSTER;
    UnitBalance_t balance = *building->data.UnitBalance;
    balance.reptm = 10;
    building->data.UnitBalance = &balance;
    game.clients[0].ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    game.clients[0].ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;
    game.clients[0].ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;
    unit_build(building, MAKEFOURCC('h','f','o','o'));
    edict_t *queued = building->build;
    T_NOT_NULL(queued);
    UnitBalance_t trainee = *queued->data.UnitBalance;
    trainee.buildTime = 20;
    queued->data.UnitBalance = &trainee;
    queued->health.max_value = 420;
    queued->health.value = 0;
    queued->stand = unit_stand;
    building->health.value = building->health.max_value - 0.001f;
    T_ASSERT(S_OrderRepair(worker, building, 0));
    worker->currentmove->think(worker);
    building_restore_repair_data(old, rows);
    T_FEQ(building->health.value, building->health.max_value, 0.0001f);
    T_ASSERT(building->build == queued);
    T_ASSERT(building->currentmove->proc == CAbilityTrain);
    float progress = queued->health.value;
    ai_train_build(building);
    T_ASSERT(queued->health.value > progress);
}

TEST(wc3_order_lifecycle, stop_auto_acquires_and_chases_after_returning_to_idle) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(300, 1);
    order_stop(unit);
    level.time = 300 - (uint32_t)(unit - g_edicts) % 300;
    unit->currentmove->think(unit);
    T_ASSERT(unit->goalentity == enemy);
    T_ASSERT(!unit->orders->holding_position);
    T_ASSERT(unit->currentmove->proc == CAbilityAttack);
}

TEST(wc3_order_lifecycle, queued_stop_preserves_later_fifo_work) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    vec2_t first = {300, 0}, second = {600, 0};

    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &first, false, 0, 0.0f));
    T_ASSERT(G_QueueUnitOrder(unit, "stop", UNIT_ORDER_TARGET_NONE, NULL, NULL, 0, 0.0f, 0));
    T_ASSERT(G_QueueUnitOrder(unit, "move", UNIT_ORDER_TARGET_POINT, &second, NULL, 0, 0.0f, 0));
    T_EQ(G_UnitQueuedOrderCount(unit), 2);

    unit_stand(unit);
    T_EQ(G_UnitQueuedOrderCount(unit), 1);
    T_ASSERT(!unit->orders->holding_position);
    T_ASSERT(unit->currentmove->think == ai_stand);

    unit->currentmove->think(unit);
    T_EQ(G_UnitQueuedOrderCount(unit), 0);
    T_ASSERT(unit->currentmove->proc == CAbilityMove);
}

TEST(wc3_order_lifecycle, queued_hold_preserves_later_fifo_work) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    vec2_t first = {300, 0}, second = {600, 0};

    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &first, false, 0, 0.0f));
    T_ASSERT(G_QueueUnitOrder(unit, "holdposition", UNIT_ORDER_TARGET_NONE, NULL, NULL, 0, 0.0f, 0));
    T_ASSERT(G_QueueUnitOrder(unit, "move", UNIT_ORDER_TARGET_POINT, &second, NULL, 0, 0.0f, 0));
    T_EQ(G_UnitQueuedOrderCount(unit), 2);

    unit_stand(unit);
    T_EQ(G_UnitQueuedOrderCount(unit), 1);
    T_ASSERT(unit->orders->holding_position);

    unit->currentmove->think(unit);
    T_EQ(G_UnitQueuedOrderCount(unit), 0);
    T_ASSERT(!unit->orders->holding_position);
    T_ASSERT(unit->currentmove->proc == CAbilityMove);
}

TEST(wc3_order_lifecycle, hold_position_interrupts_active_channel) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    G_AddChannel(unit);
    G_GetChannel(unit)->code = MAKEFOURCC('A','x','x','x');

    T_ASSERT(S_HoldPosition(unit));
    T_ASSERT(!G_GetChannel(unit) || G_GetChannel(unit)->code == 0);
    T_ASSERT(unit->orders->holding_position);
}

TEST(wc3_order_lifecycle, hold_position_owns_common_stand_transition) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);

    T_ASSERT(S_HoldPosition(unit));
    T_ASSERT(unit->currentmove == &holdpos_move_stand);
    unit_stand(unit);
    T_ASSERT(unit->currentmove == &holdpos_move_stand);
}

TEST(wc3_order_lifecycle, stop_and_hold_buttons_expose_engaged_state) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0);
    gameCommandButton_t stop, hold;

    T_ASSERT(G_BuildCommandButton(unit, STR_CmdStop, false, 0, &stop));
    T_ASSERT(G_BuildCommandButton(unit, STR_CmdHoldPos, false, 0, &hold));
    T_ASSERT(stop.queueable);
    T_ASSERT(hold.queueable);
    T_EQ(stop.engaged, 1);
    T_EQ(hold.engaged, 0);

    T_ASSERT(S_HoldPosition(unit));
    T_ASSERT(G_BuildCommandButton(unit, STR_CmdStop, false, 0, &stop));
    T_ASSERT(G_BuildCommandButton(unit, STR_CmdHoldPos, false, 0, &hold));
    T_EQ(stop.engaged, 0);
    T_EQ(hold.engaged, 1);

    {
        edict_t *enemy = review_order_unit(20, 1);
        level.time = 300 - (uint32_t)(unit - g_edicts) % 300;
        unit->currentmove->think(unit);
        T_ASSERT(unit->goalentity == enemy);
        T_ASSERT(G_BuildCommandButton(unit, STR_CmdHoldPos, false, 0, &hold));
        T_EQ(hold.engaged, 1);
        unit->goalentity = NULL;
        unit_stand(unit);
        T_ASSERT(G_BuildCommandButton(unit, STR_CmdStop, false, 0, &stop));
        T_ASSERT(G_BuildCommandButton(unit, STR_CmdHoldPos, false, 0, &hold));
        T_EQ(stop.engaged, 0);
        T_EQ(hold.engaged, 1);
    }

    order_stop(unit);
    T_ASSERT(G_BuildCommandButton(unit, STR_CmdStop, false, 0, &stop));
    T_ASSERT(G_BuildCommandButton(unit, STR_CmdHoldPos, false, 0, &hold));
    T_EQ(stop.engaged, 1);
    T_EQ(hold.engaged, 0);
}

TEST(wc3_order_lifecycle, hold_button_command_refresh_publishes_new_engaged_state) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent, *unit;
    gameCommandButton_t hold;
    cstring_t command[] = { "button", "CmdHoldPos" };

    setup_test_world();
    clent = &g_edicts[0];
    clent->inuse = true;
    clent->client->connected = true;
    clent->client->ps.number = 0;
    unit = review_order_unit(0, 0);
    G_SelectEntity(clent->client, unit);

    lifecycle_stop_frame_seen = lifecycle_hold_frame_seen = lifecycle_move_frame_seen = false;
    lifecycle_stop_frame_flags = lifecycle_hold_frame_flags = 0;
    lifecycle_move_frame_flags = 0;
    lifecycle_stop_frame_texture = lifecycle_hold_frame_texture = 0;
    gi.Write = lifecycle_capture_command_frame;
    G_ClientCommand(clent, 2, command);
    gi.Write = old_write;

    T_ASSERT(unit->orders->holding_position);
    T_ASSERT(G_BuildCommandButton(unit, STR_CmdHoldPos, false, 0, &hold));
    T_EQ(hold.engaged, 1);
    T_ASSERT(lifecycle_stop_frame_seen);
    T_ASSERT(lifecycle_hold_frame_seen);
    T_ASSERT(lifecycle_move_frame_seen);
    T_ASSERT(lifecycle_stop_frame_texture != 0);
    T_ASSERT(lifecycle_hold_frame_texture != 0);
    T_ASSERT(!(lifecycle_stop_frame_flags & UIFLAG_ABILITY_ENGAGED));
    T_ASSERT(lifecycle_hold_frame_flags & UIFLAG_ABILITY_ENGAGED);
    T_ASSERT(lifecycle_stop_frame_flags & UIFLAG_ORDER_QUEUEABLE);
    T_ASSERT(lifecycle_hold_frame_flags & UIFLAG_ORDER_QUEUEABLE);
    T_ASSERT(!(lifecycle_move_frame_flags & UIFLAG_ORDER_QUEUEABLE));
}
/* A right-click move and the later return to idle change Stop's glow without a command-card click. */
TEST(wc3_order_lifecycle, move_and_idle_transitions_refresh_stop_glow) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent, *unit;
    vec2_t point = {500, 0};

    setup_test_world();
    clent = &g_edicts[0];
    clent->inuse = true;
    clent->client->connected = true;
    clent->client->ps.number = 0;
    unit = review_order_unit(0, 0);
    G_SelectEntity(clent->client, unit);
    order_stop(unit);
    clent->client->commands_dirty = false;

    T_ASSERT(G_IssueUnitPointOrder(unit, "smart", &point, false, 0, 0.0f));
    T_ASSERT(clent->client->commands_dirty);
    lifecycle_stop_frame_seen = false;
    lifecycle_stop_frame_flags = 0;
    gi.Write = lifecycle_capture_command_frame;
    Get_Commands_f(clent);
    gi.Write = old_write;
    T_ASSERT(lifecycle_stop_frame_seen);
    T_ASSERT(!(lifecycle_stop_frame_flags & UIFLAG_ABILITY_ENGAGED));

    clent->client->commands_dirty = false;
    unit_stand(unit);
    T_ASSERT(clent->client->commands_dirty);
    lifecycle_stop_frame_seen = false;
    gi.Write = lifecycle_capture_command_frame;
    Get_Commands_f(clent);
    gi.Write = old_write;
    T_ASSERT(lifecycle_stop_frame_seen);
    T_ASSERT(lifecycle_stop_frame_flags & UIFLAG_ABILITY_ENGAGED);
}

TEST(wc3_order_lifecycle, stop_records_guard_position_and_returns_after_auto_combat) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(300, 1);

    order_stop(unit);
    T_ASSERT(unit->orders->guard_state == GUARD_IDLE);
    T_FEQ(unit->orders->guard_position.x, 0, 0.001f);
    T_FEQ(unit->orders->guard_position.y, 0, 0.001f);

    level.time = 300 - (uint32_t)(unit - g_edicts) % 300;
    unit->currentmove->think(unit);
    T_ASSERT(unit->goalentity == enemy);
    T_ASSERT(unit->orders->guard_state == GUARD_COMBAT);

    unit->s.origin2.x = unit->s.origin.x = 180;
    gi.LinkEntity(unit);
    T_Damage(enemy, unit, (int)enemy->health.value);

    T_ASSERT(unit->orders->guard_state == GUARD_RETURNING);
    T_ASSERT(unit->currentmove->proc == CAbilityMove);
    T_NOT_NULL(unit->goalentity);
    T_FEQ(unit->goalentity->s.origin2.x, 0, 0.001f);
    T_FEQ(unit->goalentity->s.origin2.y, 0, 0.001f);
}

TEST(wc3_order_lifecycle, internal_stop_cleanup_does_not_create_guard_position) {
    setup_test_world();
    edict_t *unit = review_order_unit(96, 0);

    order_stop_cleanup(unit);

    T_ASSERT(unit->orders->guard_state == GUARD_NONE);
}

TEST(wc3_order_lifecycle, guard_return_completion_restores_stopped_idle) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(300, 1);

    order_stop(unit);
    level.time = 300 - (uint32_t)(unit - g_edicts) % 300;
    unit->currentmove->think(unit);
    unit->s.origin2.x = unit->s.origin.x = 120;
    gi.LinkEntity(unit);
    T_Damage(enemy, unit, (int)enemy->health.value);
    T_ASSERT(unit->orders->guard_state == GUARD_RETURNING);

    unit->s.origin2 = unit->orders->guard_position;
    unit->s.origin.x = unit->s.origin2.x;
    unit->s.origin.y = unit->s.origin2.y;
    gi.LinkEntity(unit);
    unit->currentmove->think(unit);

    T_ASSERT(unit->orders->guard_state == GUARD_IDLE);
    T_ASSERT(unit->currentmove->think == ai_stand);
}

TEST(wc3_order_lifecycle, explicit_move_clears_old_stop_guard) {
    setup_test_world();
    edict_t *unit = review_order_unit(40, 0);
    vec2_t point = {500, 0};

    order_stop(unit);
    T_ASSERT(unit->orders->guard_state == GUARD_IDLE);
    T_FEQ(unit->orders->guard_position.x, 40, 0.001f);

    T_ASSERT(unit_issueorder(unit, "move", &point));
    T_ASSERT(unit->orders->guard_state == GUARD_NONE);
}

TEST(wc3_order_lifecycle, second_stop_refreshes_guard_position) {
    setup_test_world();
    edict_t *unit = review_order_unit(20, 0);

    order_stop(unit);
    T_FEQ(unit->orders->guard_position.x, 20, 0.001f);

    unit->s.origin2.x = unit->s.origin.x = 240;
    gi.LinkEntity(unit);
    order_stop(unit);

    T_ASSERT(unit->orders->guard_state == GUARD_IDLE);
    T_FEQ(unit->orders->guard_position.x, 240, 0.001f);
}

TEST(wc3_order_lifecycle, queued_player_order_outranks_guard_return) {
    setup_test_world();
    edict_t *unit = review_order_unit(0, 0), *enemy = review_order_unit(300, 1);
    vec2_t point = {700, 0};

    order_stop(unit);
    level.time = 300 - (uint32_t)(unit - g_edicts) % 300;
    unit->currentmove->think(unit);
    T_ASSERT(unit->orders->guard_state == GUARD_COMBAT);
    T_ASSERT(G_IssueUnitPointOrder(unit, "move", &point, true, 0, 0.0f));
    T_EQ(G_UnitQueuedOrderCount(unit), 1);

    unit->s.origin2.x = unit->s.origin.x = 160;
    gi.LinkEntity(unit);
    T_Damage(enemy, unit, (int)enemy->health.value);

    T_ASSERT(unit->orders->guard_state == GUARD_NONE);
    T_EQ(G_UnitQueuedOrderCount(unit), 0);
    T_ASSERT(unit->currentmove->proc == CAbilityMove);
}

TEST(wc3_order_lifecycle, neutral_creep_guard_keeps_spawn_anchor_independent_of_stop) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    T_ASSERT(creep->orders->creep_guard_enabled);
    T_FEQ(creep->orders->creep_guard_origin.x, 128, 0.01f);
    creep->s.origin2.x = 256;
    G_SetUnitGuardPosition(creep);
    T_FEQ(creep->orders->creep_guard_origin.x, 128, 0.01f);
    T_FEQ(creep->orders->guard_position.x, 256, 0.01f);
}

TEST(wc3_order_lifecycle, explicit_order_drops_only_creep_auto_combat) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    G_CreepGuardAutoCombat(creep);
    T_ASSERT(creep->orders->creep_guard_phase == CREEP_GUARD_COMBAT);
    G_CreepGuardExplicitOrder(creep);
    T_ASSERT(creep->orders->creep_guard_phase != CREEP_GUARD_COMBAT);
    T_ASSERT(creep->orders->creep_guard_enabled);
    T_FEQ(creep->orders->creep_guard_origin.x, 128, 0.01f);
}

TEST(wc3_order_lifecycle, internal_order_notification_does_not_cancel_creep_guard) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    G_CreepGuardAutoCombat(creep);
    S_UnitAbilityOrderAccepted(creep, "attack");
    T_ASSERT(creep->orders->creep_guard_phase == CREEP_GUARD_COMBAT);
}

TEST(wc3_order_lifecycle, creep_guard_native_disable_keeps_anchor_and_explicit_order) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    G_CreepGuardAutoCombat(creep);
    G_CreepGuardSetEnabled(creep, false);
    T_ASSERT(!creep->orders->creep_guard_enabled);
    T_ASSERT(creep->orders->creep_guard_phase != CREEP_GUARD_COMBAT);
    T_ASSERT(creep->orders->creep_guard_phase != CREEP_GUARD_RETURNING);
    T_FEQ(creep->orders->creep_guard_origin.x, 128, 0.01f);
    creep->s.origin2.x = 350;
    G_CreepGuardSetEnabled(creep, true);
    T_ASSERT(creep->orders->creep_guard_enabled);
    T_ASSERT(creep->orders->creep_guard_phase != CREEP_GUARD_COMBAT);
    T_FEQ(creep->orders->creep_guard_origin.x, 128, 0.01f);
}

/* Disabling an active autonomous return must stop the Move, but it must not
 * assign a new player Stop guard position or move the original creep anchor. */
TEST(wc3_order_lifecycle, disable_creep_guard_cancels_active_return_move) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    G_SetUnitGuardPosition(creep);
    creep->s.origin2.x = creep->s.origin.x = 900;
    gi.LinkEntity(creep);
    G_CreepGuardAutoCombat(creep);
    T_ASSERT(G_CreepGuardCombatEnd(creep));
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_RETURNING);
    T_ASSERT(creep->currentmove && creep->currentmove->proc == CAbilityMove);

    G_CreepGuardSetEnabled(creep, false);
    T_ASSERT(!creep->orders->creep_guard_enabled);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    T_ASSERT(creep->currentmove && creep->currentmove->proc != CAbilityMove);
    T_FEQ(creep->orders->creep_guard_origin.x, 128, 0.001f);
    T_FEQ(creep->orders->guard_position.x, 128, 0.001f);
    level.time += 5000;
    G_CreepGuardTick(creep);
    T_ASSERT(creep->currentmove && creep->currentmove->proc != CAbilityMove);
}

/* Disabling future automatic guarding must not interrupt a script-owned Move. */
TEST(wc3_order_lifecycle, disable_creep_guard_preserves_explicit_move) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    vec2_t const destination = { 400, 0 };
    G_CreepGuardInit(creep);
    T_ASSERT(G_IssueUnitPointOrder(creep, "move", &destination, false, creep->s.player, 0.0f));
    T_ASSERT(creep->currentmove && creep->currentmove->proc == CAbilityMove);
    edict_t *goal = creep->goalentity;
    G_CreepGuardSetEnabled(creep, false);
    T_ASSERT(!creep->orders->creep_guard_enabled);
    T_ASSERT(creep->currentmove && creep->currentmove->proc == CAbilityMove);
    T_ASSERT(creep->goalentity == goal);
}

TEST(wc3_order_lifecycle, creep_guard_damage_refreshes_only_eligible_unit) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    level.time = 2000;
    G_CreepGuardDamaged(creep);
    T_EQ(creep->orders->creep_guard_last_hit_ms, 2000u);
    G_CreepGuardSetEnabled(creep, false);
    level.time = 3000;
    G_CreepGuardDamaged(creep);
    T_EQ(creep->orders->creep_guard_last_hit_ms, 2000u);
}

TEST(wc3_order_lifecycle, monster_lure_draws_nearby_guard_creeps_and_respects_queued_orders) {
    ability_t const *ability = FindAbilityForCommand("AImo");
    setup_test_world();
    edict_t *creep = review_order_unit(-200, PLAYER_NEUTRAL_AGGRESSIVE);
    edict_t *queued_creep = review_order_unit(-100, PLAYER_NEUTRAL_AGGRESSIVE);
    edict_t *distant_creep = review_order_unit(1200, PLAYER_NEUTRAL_AGGRESSIVE);
    edict_t *queued_target = review_order_unit(80, 1);
    edict_t *lure = review_order_unit(100, 0);
    vec2_t queued_point = { -80, 300 };

    T_NOT_NULL(ability);
    if (ability) {
        T_EQ(ability->proc, CAbilityMonsterLure);
        T_EQ(ability->target_type, SPELL_TARGET_POINT);
    }
    G_CreepGuardInit(creep);
    G_CreepGuardInit(queued_creep);
    G_CreepGuardInit(distant_creep);
    T_ASSERT(unit_issuetargetorder(queued_creep, "attack", queued_target));
    T_ASSERT(G_IssueUnitPointOrder(queued_creep, "move", &queued_point, true,
                                   queued_creep->s.player, 0.0f));
    G_CreepGuardLurePlaced(lure);

    T_ASSERT(creep->goalentity == lure);
    T_ASSERT(creep->currentmove && creep->currentmove->proc == CAbilityAttack);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_COMBAT);
    T_ASSERT(queued_creep->goalentity != lure);
    T_EQ(G_UnitQueuedOrderCount(queued_creep), 1u);
    T_ASSERT(distant_creep->goalentity != lure);
    T_EQ(distant_creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
}

TEST(wc3_order_lifecycle, creep_guard_return_retries_stop_after_bounded_failures) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    creep->s.origin2.x = 900;
    creep->orders->creep_guard_phase = CREEP_GUARD_RETURNING;
    /* Simulate interrupted return at stand; do not enter a busy retry loop. */
    level.time = 1000;
    G_CreepGuardTick(creep);
    T_ASSERT(creep->orders->creep_guard_phase == CREEP_GUARD_RETURNING);
    T_EQ(creep->orders->creep_guard_return_retries, 0u);
    T_EQ(creep->orders->creep_guard_retry_at_ms, 2000u);
    G_CreepGuardExplicitOrder(creep);
    T_ASSERT(creep->orders->creep_guard_phase != CREEP_GUARD_RETURNING);
    T_EQ(creep->orders->creep_guard_return_retries, 0u);
    T_EQ(creep->orders->creep_guard_retry_at_ms, 0u);
}

TEST(wc3_order_lifecycle, creep_guard_arrival_clears_retry_state) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    creep->orders->creep_guard_phase = CREEP_GUARD_RETURNING;
    creep->orders->creep_guard_return_retries = 2;
    creep->orders->creep_guard_retry_at_ms = 1000;
    G_CreepGuardTick(creep);
    T_ASSERT(creep->orders->creep_guard_phase != CREEP_GUARD_RETURNING);
    T_EQ(creep->orders->creep_guard_return_retries, 0u);
    T_EQ(creep->orders->creep_guard_retry_at_ms, 0u);
}

/* Exercise the production post-mitigation damage path: a lethal blow must
 * alert a surviving idle camp member before the victim is torn down. */
TEST(wc3_order_lifecycle, lethal_creep_hit_alerts_surviving_camp_member) {
    setup_test_world();
    edict_t *victim = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    edict_t *ally = review_order_unit(192, PLAYER_NEUTRAL_AGGRESSIVE);
    edict_t *attacker = review_order_unit(240, 0);
    G_CreepGuardInit(victim);
    G_CreepGuardInit(ally);
    T_ASSERT(ally->orders->creep_guard_phase != CREEP_GUARD_COMBAT);
    T_Damage(victim, attacker, (int)victim->health.value + 100);
    T_ASSERT(M_IsDead(victim));
    T_ASSERT(ally->orders->creep_guard_phase == CREEP_GUARD_COMBAT);
    T_ASSERT(ally->goalentity == attacker);
    T_ASSERT(ally->currentmove && ally->currentmove->proc == CAbilityAttack);
}

/* Drive the actual tick through each deadline with an immobilized creep so
 * Move never becomes active. This catches unbounded, every-frame retries. */
TEST(wc3_order_lifecycle, creep_guard_retry_exhaustion_uses_simulation_time) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    creep->s.origin2.x = 900;
    creep->aiflags |= AI_IMMOBILE;
    creep->orders->creep_guard_phase = CREEP_GUARD_RETURNING;
    level.time = 1000;
    G_CreepGuardTick(creep);
    T_EQ(creep->orders->creep_guard_retry_at_ms, 2000u);
    for (uint32_t attempt = 1; attempt <= 3; attempt++) {
        level.time = 2000 + (attempt - 1) * 1000;
        G_CreepGuardTick(creep);
        T_EQ(creep->orders->creep_guard_return_retries, 0u);
        T_ASSERT(creep->orders->creep_guard_phase == CREEP_GUARD_RETURNING);
    }
    /* Once movement is permitted, actual retries are counted. Test the
     * scheduler callback instead of calling the helper for this transition. */
    creep->aiflags &= ~AI_IMMOBILE;
    for (uint32_t attempt = 1; attempt <= 3; attempt++) {
        level.time = 5000 + (attempt - 1) * 1000;
        creep->orders->creep_guard_retry_at_ms = level.time;
        unit_stand(creep); /* emulate a movement failure after each attempt */
        creep->think = monster_think;
        G_RunEntities();
        T_EQ(creep->orders->creep_guard_return_retries, attempt);
        T_ASSERT(creep->orders->creep_guard_phase == CREEP_GUARD_RETURNING);
    }
    level.time = 8000;
    unit_stand(creep);
    creep->think = monster_think;
    G_RunEntities();
    T_ASSERT(creep->orders->creep_guard_phase != CREEP_GUARD_RETURNING);
    T_EQ(creep->orders->creep_guard_return_retries, 3u);
    T_FEQ(creep->orders->creep_guard_origin.x, 128, 0.001f);
}

/* Explicit immediate orders must cancel return ownership without changing its
 * independently stored original anchor. */
TEST(wc3_order_lifecycle, creep_guard_stop_and_hold_cancel_return) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    creep->s.origin2.x = 900;
    creep->orders->creep_guard_phase = CREEP_GUARD_RETURNING;
    creep->orders->creep_guard_retry_at_ms = 2000;
    T_ASSERT(unit_issueimmediateorder(creep, "stop"));
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    T_EQ(creep->orders->creep_guard_retry_at_ms, 0u);
    T_FEQ(creep->orders->creep_guard_origin.x, 128, 0.01f);
    creep->orders->creep_guard_phase = CREEP_GUARD_RETURNING;
    T_ASSERT(unit_issueimmediateorder(creep, "holdposition"));
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
}

TEST(wc3_order_lifecycle, creep_guard_explicit_point_move_cancels_return) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    vec2_t destination = { 220, 0 };
    G_CreepGuardInit(creep);
    creep->orders->creep_guard_phase = CREEP_GUARD_RETURNING;
    T_ASSERT(G_IssueUnitPointOrder(creep, "move", &destination, false, creep->s.player, 0.0f));
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    T_ASSERT(creep->currentmove && creep->currentmove->proc == CAbilityMove);
}

/* Ownership transfer aborts an AI return without recording a new Stop
 * guard anchor at the creep's displaced position. */
TEST(wc3_order_lifecycle, creep_guard_owner_transfer_preserves_stop_anchor) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    G_SetUnitGuardPosition(creep);
    creep->s.origin2.x = creep->s.origin.x = 900;
    gi.LinkEntity(creep);
    G_CreepGuardAutoCombat(creep);
    T_ASSERT(G_CreepGuardCombatEnd(creep));
    T_ASSERT(creep->currentmove && creep->currentmove->proc == CAbilityMove);

    G_SetUnitPlayer(creep, 0);
    T_ASSERT(!creep->orders->creep_guard_enabled);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    T_ASSERT(creep->currentmove && creep->currentmove->proc != CAbilityMove);
    T_FEQ(creep->orders->guard_position.x, 128, 0.001f);
}

TEST(wc3_order_lifecycle, creep_guard_owner_transfer_reconciles_policy) {
    setup_test_world();
    edict_t *creep = review_order_unit(128, PLAYER_NEUTRAL_AGGRESSIVE);
    G_CreepGuardInit(creep);
    creep->orders->creep_guard_phase = CREEP_GUARD_RETURNING;
    G_SetUnitPlayer(creep, 0);
    T_ASSERT(!creep->orders->creep_guard_enabled);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    creep->s.origin2.x = 320;
    G_SetUnitPlayer(creep, PLAYER_NEUTRAL_AGGRESSIVE);
    T_ASSERT(creep->orders->creep_guard_enabled);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    T_FEQ(creep->orders->creep_guard_origin.x, 320, 0.01f);
}

/* Creep guard scheduler fixtures: a map script so globals.RunFrame pumps the
 * real server frame, and creeps the scheduler drives itself. */
static void creep_guard_setup_frame_world(void) {
    reset_entities();
    setup_test_world();
    level.time = 1000;
    T_ASSERT(run_test_jass("function main takes nothing returns nothing\nendfunction\n"));
}

static void creep_guard_run_frames(uint32_t frames) {
    bool const started = level.started, scripts = level.scriptsStarted;
    level.started = level.scriptsStarted = true;
    FOR_LOOP(i, frames) { level.time += FRAMETIME; globals.RunFrame(); }
    level.started = started; level.scriptsStarted = scripts;
}

/* Anchor the creep at (anchor_x, 0), then teleport it to (x, y) so the leash sees distance. */
static edict_t *scheduled_creep(float anchor_x, float x, float y) {
    edict_t *creep = review_order_unit(anchor_x, PLAYER_NEUTRAL_AGGRESSIVE);
    creep->think = monster_think;
    creep->collision = 16.0f;
    creep->s.model = 1; /* IS_HOLLOW() ignores model-less edicts for collision */
    G_CreepGuardInit(creep);
    creep->s.origin2 = (vec2_t){ x, y };
    creep->s.origin.x = x;
    creep->s.origin.y = y;
    gi.LinkEntity(creep);
    return creep;
}

static bool creep_guard_attacking(edict_t const *creep) {
    return creep->currentmove && creep->currentmove->proc == CAbilityAttack;
}

static float creep_guard_home_distance(edict_t const *creep) {
    return Vector2_distance(&creep->s.origin2, &creep->orders->creep_guard_origin);
}

/* Two creeps walk home to the same anchor. B snaps onto it first; A arrives
 * within the Move's own tolerance but cannot snap onto the occupied cell. An
 * enemy stands in acquisition range of that spot: a returning creep must not
 * acquire it, and the near-anchor stop must count as home. */
TEST(wc3_order_lifecycle, returning_creep_ignores_enemy_and_settles_beside_occupied_anchor) {
    creep_guard_setup_frame_world();
    edict_t *b = scheduled_creep(128, 400, 0);
    edict_t *a = scheduled_creep(128, 900, 0);
    edict_t *enemy = review_order_unit_at(160, 400, 0);
    int frame;
    b->unit_state->attack1.cooldown = 0; /* B has no weapon, so it stays parked on the anchor */
    G_CreepGuardAutoCombat(b);
    T_ASSERT(G_CreepGuardCombatEnd(b));
    G_CreepGuardAutoCombat(a);
    T_ASSERT(G_CreepGuardCombatEnd(a));
    T_EQ(a->orders->creep_guard_phase, CREEP_GUARD_RETURNING);
    T_ASSERT(a->currentmove && a->currentmove->proc == CAbilityMove);
    for (frame = 0; frame < 400 && a->orders->creep_guard_phase == CREEP_GUARD_RETURNING; frame++) {
        creep_guard_run_frames(1);
        if (a->orders->creep_guard_phase == CREEP_GUARD_RETURNING) T_ASSERT(!creep_guard_attacking(a));
    }
    T_EQ(a->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    T_EQ(b->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    T_FEQ(b->s.origin2.x, 128, 0.001f);
    T_ASSERT(creep_guard_home_distance(a) > 4.0f);
    T_ASSERT(creep_guard_home_distance(a) <= move_settle_distance(a));
    T_ASSERT(!creep_guard_attacking(a));
    T_EQ(a->orders->creep_guard_return_retries, 0u);
    T_ASSERT(enemy->inuse);
}

/* An Ensnared returning creep stands in acquisition range of an enemy. Retail
 * returning creeps ignore enemies; the root only delays the return, and once it
 * expires the creep walks home and goes idle with no attack order. */
TEST(wc3_order_lifecycle, rooted_returning_creep_ignores_enemy_then_walks_home) {
    creep_guard_setup_frame_world();
    edict_t *creep = scheduled_creep(-800, 100, 0);
    edict_t *enemy = review_order_unit_at(100, 300, 0);
    int frame;
    G_CreepGuardAutoCombat(creep);
    T_ASSERT(G_CreepGuardCombatEnd(creep));
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_RETURNING);
    T_ASSERT(unit_addtimedstatus(creep, "BEer", 1, 2.0f));
    for (frame = 0; frame < 10; frame++) {
        creep_guard_run_frames(1);
        T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_RETURNING);
        T_ASSERT(!creep_guard_attacking(creep));
    }
    T_ASSERT(creep->currentmove && creep->currentmove->think == ai_stand);
    T_FEQ(creep->s.origin2.x, 100, 0.001f);
    for (frame = 0; frame < 400 && creep->orders->creep_guard_phase == CREEP_GUARD_RETURNING; frame++) {
        creep_guard_run_frames(1);
        if (creep->orders->creep_guard_phase == CREEP_GUARD_RETURNING) T_ASSERT(!creep_guard_attacking(creep));
    }
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    T_ASSERT(creep_guard_home_distance(creep) <= move_settle_distance(creep));
    T_ASSERT(!creep_guard_attacking(creep));
    T_ASSERT(enemy->inuse);
}

/* A live Attack reaching a returning creep (Taunt, bot AI) is leashed combat,
 * never a failed return Move whose exhausted budget strands an unleashed fight. */
TEST(wc3_order_lifecycle, creep_guard_live_attack_while_returning_is_leashed) {
    setup_test_world();
    edict_t *creep = review_order_unit(-800, PLAYER_NEUTRAL_AGGRESSIVE);
    edict_t *enemy = review_order_unit(330, 0);
    G_CreepGuardInit(creep);
    creep->s.origin2.x = creep->s.origin.x = 300;
    gi.LinkEntity(creep);
    creep->orders->creep_guard_phase = CREEP_GUARD_RETURNING;
    creep->orders->creep_guard_return_retries = 3;
    order_attack(creep, enemy);
    T_ASSERT(creep_guard_attacking(creep));
    level.time = 1000;
    G_CreepGuardTick(creep);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_RETURNING);
    T_ASSERT(creep->currentmove && creep->currentmove->proc == CAbilityMove);
    T_EQ(creep->orders->creep_guard_return_retries, 0u);
}

/* Hard leash through the real scheduler: idle acquisition, then the tick turns
 * the live Attack beyond MaxGuardDistance into a return Move that walks home. */
TEST(wc3_order_lifecycle, creep_guard_hard_leash_returns_home_through_scheduler) {
    creep_guard_setup_frame_world();
    edict_t *creep = scheduled_creep(-800, 300, 0);
    edict_t *enemy = review_order_unit(330, 0);
    int frame;
    for (frame = 0; frame < 4 && creep->orders->creep_guard_phase != CREEP_GUARD_COMBAT; frame++)
        creep_guard_run_frames(1);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_COMBAT);
    T_ASSERT(creep_guard_attacking(creep) && creep->goalentity == enemy);
    creep_guard_run_frames(1);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_RETURNING);
    T_ASSERT(creep->currentmove && creep->currentmove->proc == CAbilityMove);
    for (frame = 0; frame < 400 && creep->orders->creep_guard_phase == CREEP_GUARD_RETURNING; frame++)
        creep_guard_run_frames(1);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    T_ASSERT(creep_guard_home_distance(creep) <= move_settle_distance(creep));
    T_ASSERT(!creep_guard_attacking(creep));
}

/* Soft leash through the real scheduler: between GuardDistance and
 * MaxGuardDistance the creep keeps fighting until GuardReturnTime passes
 * without a hit, then walks home. */
TEST(wc3_order_lifecycle, creep_guard_soft_leash_times_out_through_scheduler) {
    creep_guard_setup_frame_world();
    edict_t *creep = scheduled_creep(-800, -100, 0);
    edict_t *enemy = review_order_unit(-70, 0);
    uint32_t combat_ms;
    int frame;
    for (frame = 0; frame < 4 && creep->orders->creep_guard_phase != CREEP_GUARD_COMBAT; frame++)
        creep_guard_run_frames(1);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_COMBAT);
    T_ASSERT(creep_guard_attacking(creep) && creep->goalentity == enemy);
    combat_ms = level.time;
    for (frame = 0; frame < 80 && creep->orders->creep_guard_phase == CREEP_GUARD_COMBAT; frame++)
        creep_guard_run_frames(1);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_RETURNING);
    T_ASSERT(level.time - combat_ms >= 5000u);
    T_ASSERT(creep->currentmove && creep->currentmove->proc == CAbilityMove);
    for (frame = 0; frame < 400 && creep->orders->creep_guard_phase == CREEP_GUARD_RETURNING; frame++)
        creep_guard_run_frames(1);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    T_ASSERT(creep_guard_home_distance(creep) <= move_settle_distance(creep));
}

/* A Shift-queued order only takes ownership once it starts. Until then the
 * auto-acquired Attack stays leashed, and the leash hands control to the
 * queued order instead of walking home. */
TEST(wc3_order_lifecycle, creep_guard_queued_order_defers_reset_and_takes_over_on_leash) {
    setup_test_world();
    edict_t *creep = review_order_unit(-800, PLAYER_NEUTRAL_AGGRESSIVE);
    edict_t *enemy = review_order_unit(330, 0);
    vec2_t const point = { 500, 0 };
    G_CreepGuardInit(creep);
    creep->s.origin2.x = creep->s.origin.x = 300;
    gi.LinkEntity(creep);
    order_attack(creep, enemy);
    G_CreepGuardAutoCombat(creep);
    T_ASSERT(G_IssueUnitPointOrder(creep, "move", &point, true, creep->s.player, 0.0f));
    T_EQ(G_UnitQueuedOrderCount(creep), 1u);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_COMBAT);
    T_ASSERT(creep_guard_attacking(creep));
    level.time = 1000;
    G_CreepGuardTick(creep);
    T_EQ(creep->orders->creep_guard_phase, CREEP_GUARD_IDLE);
    T_EQ(G_UnitQueuedOrderCount(creep), 0u);
    T_ASSERT(creep->currentmove && creep->currentmove->proc == CAbilityMove);
    T_ASSERT(creep->goalentity && creep->goalentity->s.origin2.x == point.x);
}

#endif
