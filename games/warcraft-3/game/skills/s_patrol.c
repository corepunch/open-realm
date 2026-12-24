#include "s_skills.h"

void G_ClearPatrolContinuation(edict_t *self) {
    if (!self || !self->orders) return;
    self->orders->patrol_resume_pending = false;
    memset(&self->orders->patrol_resume_order, 0,
           sizeof(self->orders->patrol_resume_order));
}

/* The execution record and the issued-order event have different lifetimes.
 * Returning to Patrol is not a new order issued by the player. */
static void patrol_restore_executing_order(edict_t *ent) {
    unitOrder_t const original = ent->orders->patrol_resume_order;
    G_ClearPatrolContinuation(ent);
    if (!strncmp(original.order, "patrol", sizeof(original.order)))
        G_SetActiveUnitOrder(ent, &original);
    else
        G_ClearActiveUnitOrder(ent);
}

/* Do not borrow a FIFO slot for an infinite Patrol. Remember one owner-
 * local continuation while accepted user commands execute at the leg boundary. */
static void patrol_defer_after_queue(edict_t *ent) {
    unitOrders_t *orders = ent->orders;
    orders->patrol_resume_a = orders->patrol_a;
    orders->patrol_resume_b = orders->patrol_b;
    orders->patrol_resume_to_b = orders->patrol_to_b;
    orders->patrol_resume_owner_spawn = ent->spawn_time;
    /* Keep the originally accepted point and issuer, even when the pathable
     * endpoint was snapped or the intervening order was issued by an ally. */
    G_GetActiveUnitOrder(ent, &orders->patrol_resume_order);
    if (strncmp(orders->patrol_resume_order.order, "patrol",
                sizeof(orders->patrol_resume_order.order)))
        memset(&orders->patrol_resume_order, 0, sizeof(orders->patrol_resume_order));
    orders->patrol_resume_pending = true;
}

bool G_ResumePatrolContinuation(edict_t *self) {
    unitOrders_t *orders;
    bool to_b;
    if (!self || !self->inuse || M_IsDead(self) || !self->orders) return false;
    orders = self->orders;
    if (!orders->patrol_resume_pending || G_UnitQueuedOrderCount(self)) return false;
    if (orders->patrol_resume_owner_spawn != self->spawn_time) {
        G_ClearPatrolContinuation(self);
        return false;
    }
    to_b = orders->patrol_resume_to_b;
    orders->patrol_a = orders->patrol_resume_a;
    orders->patrol_b = orders->patrol_resume_b;
    orders->patrol_active = true;
    orders->patrol_to_b = to_b;
    orders->patrol_goal = NULL;
    orders->patrol_goal_serial = 0;
    orders->attackmove_waypoint = NULL;
    orders->follow_target = NULL;
    orders->follow_target_spawn_time = 0;
    patrol_restore_executing_order(self); /* consume before changing the move */
    order_patrol_resume(self);
    return true;
}

static void ai_patrol_walk(edict_t *ent) {
    if (!ent->orders->patrol_active) return;
    if (!ent->orders->patrol_goal || !ent->orders->patrol_goal->route ||
        ent->orders->patrol_goal->route->serial != ent->orders->patrol_goal_serial) {
        vec2_t const *point = ent->orders->patrol_to_b ?
            &ent->orders->patrol_b : &ent->orders->patrol_a;
        ent->orders->patrol_goal = Waypoint_add(point);
        if (!ent->orders->patrol_goal) return;
        ent->orders->patrol_goal_serial = ent->orders->patrol_goal->route->serial;
        ent->goalentity = ent->orders->patrol_goal;
        move_reset_progress(ent);
    }
    if (G_ShouldAcquireThisFrame(ent)) {
        edict_t *enemy = G_FindNearestEnemy(ent, G_AcquisitionRange(ent));
        if (enemy) {
            order_attack(ent, enemy);
            return;
        }
    }

    float distance = M_DistanceToGoal(ent);
    float move_distance = unit_movedistance(ent);

    if (move_should_arrive(ent, move_distance)) {
        /* A leg boundary is the only point that may hand over ownership.
         * Keep original A/B, and resume toward the opposite endpoint after
         * all previously accepted user commands have completed. */
        ent->orders->patrol_to_b = !ent->orders->patrol_to_b;
        if (G_UnitQueuedOrderCount(ent)) {
            patrol_defer_after_queue(ent);
            if (G_UnitStartNextQueuedOrder(ent)) return;
            patrol_restore_executing_order(ent); /* invalid queued entries */
        }
        ent->orders->patrol_goal = Waypoint_add(ent->orders->patrol_to_b ?
            &ent->orders->patrol_b : &ent->orders->patrol_a);
        if (!ent->orders->patrol_goal) return;
        ent->orders->patrol_goal_serial = ent->orders->patrol_goal->route->serial;
        ent->goalentity = ent->orders->patrol_goal;
        move_reset_progress(ent);
        return;
    }
    /* A blocked or partial route is not endpoint arrival. In particular,
     * never reverse because a legal partial approach was reached. */
    move_is_blocked(ent, distance, move_distance); /* feed dynamic recovery */
    unit_changeangle(ent);
    if (!ent->movement || ent->movement->flow_unreachable) return;
    unit_moveindirection(ent);
}

static umove_t patrol_move_walk = { "walk", ai_patrol_walk, NULL, CAbilityPatrol, .travel = true };

void order_patrol_resume(edict_t *self) {
    if (S_GoldMineWorkerIsInside(self))
        return;
    if (!self->orders->patrol_active) return;
    self->orders->patrol_goal = Waypoint_add(self->orders->patrol_to_b ?
        &self->orders->patrol_b : &self->orders->patrol_a);
    if (!self->orders->patrol_goal) return;
    self->orders->patrol_goal_serial = self->orders->patrol_goal->route->serial;
    self->goalentity = self->orders->patrol_goal;
    move_reset_progress(self);
    unit_setmove(self, &patrol_move_walk);
}

void order_patrol(edict_t *self, edict_t *b) {
    if (S_GoldMineWorkerIsInside(self))
        return;
    S_SpellCancelChannel(self);
    self->orders->attackmove_waypoint = NULL;
    G_ClearPatrolContinuation(self); /* a fresh Patrol replaces old continuation */
    self->orders->patrol_a = self->s.origin2;
    self->orders->patrol_b = b->s.origin2;
    self->orders->patrol_active = true;
    self->orders->patrol_to_b = true;
    self->orders->follow_target = NULL;
    self->orders->holding_position = false;
    order_patrol_resume(self);
}

static bool patrol_selectlocation(edict_t *clent, vec2_t const *location) {
    bool any = false;

    FOR_CONTROLLABLE_SELECTED_UNITS(clent->client, ent) {
        if ((ent->aiflags & AI_IMMOBILE) || ent->data.UnitBalance->speed <= 0) {
            continue;
        }
        vec2_t target = *location;
        CM_ClosestPathablePointForRadiusFlags(location, ent->collision, M_UnitStaticPathingFlags(ent), &target);
        if (G_IssueUnitPointOrder(ent, "patrol", &target,
                                  clent->client->menu.order_queued,
                                  clent->client->ps.number, 0.0f))
            any = true;
    }
    if (any) G_SendPointConfirmation(clent, location, false);
    return any;
}

BZ_COMMAND_PROC(AbilityPatrol) {
    UI_AddCancelButton(clent);
    clent->client->menu.on_location_selected = patrol_selectlocation;
}
