#include "s_skills.h"

extern float HARVEST_GOLD_CAPACITY;

#define WC3_MINE_OVERLAY_MATCH_RADIUS 8.0f // world units; map placement tolerance for pairing an overlay with its parent mine

void harvestgold_walkback(edict_t *ent);
void harvestgold_walk(edict_t *ent);
void harvestgold_wait(edict_t *ent);
void harvestgold_minegold(edict_t *ent);
static umove_t harvestgold_move_wait;

static int goldmine_path_debug_level(void) {
    cstring_t value;
    value = gi.CvarString("wc3_harvest_path_debug", "0");
    return value ? atoi(value) : 0;
}

static void goldmine_debug_dump_geometry(edict_t const *mine) {
    pathTex_t const *pathtex;
    UnitUI_t const *ui;
    UnitData_t const *data;
    uint32_t blocked = 0;
    int min_x = INT_MAX, min_y = INT_MAX, max_x = -1, max_y = -1;
    int const debug = goldmine_path_debug_level();

    if (debug < 2 || !mine)
        return;

    pathtex = mine->pathtex;
    ui = mine->data.UnitUI;
    data = mine->data.UnitData;
    if (pathtex) {
        FOR_LOOP(y, pathtex->height) {
            FOR_LOOP(x, pathtex->width) {
                if (!pathtex->map[x + y * pathtex->width].b)
                    continue;
                blocked++;
                min_x = MIN(min_x, (int)x);
                min_y = MIN(min_y, (int)y);
                max_x = MAX(max_x, (int)x);
                max_y = MAX(max_y, (int)y);
            }
        }
    }

    {
        float const cell = CM_PathCellWorldSize();
        float const local_min_x = blocked ? ((float)min_x - pathtex->width * 0.5f) * cell : 0.0f;
        float const local_min_y = blocked ? ((float)min_y - pathtex->height * 0.5f) * cell : 0.0f;
        float const local_max_x = blocked ? ((float)(max_x + 1) - pathtex->width * 0.5f) * cell : 0.0f;
        float const local_max_y = blocked ? ((float)(max_y + 1) - pathtex->height * 0.5f) * cell : 0.0f;

        fprintf(stderr,
                "WC3_GOLD_GEOMETRY mine=%d rawcode=%.4s origin=(%.1f,%.1f,%.1f) angle=%.1f "
                "model=\"%s\" scale=%.3f selection_radius=%.1f collision=%.1f "
                "pathing=\"%s\" path=%ux%u blocked=%u blocked_bbox=[%d,%d]-[%d,%d] "
                "blocked_local=[%.1f,%.1f]-[%.1f,%.1f] capacity=%u resources=%u\n",
                mine->s.number, (cstring_t)&mine->s.class_id,
                mine->s.origin.x, mine->s.origin.y, mine->s.origin.z, mine->s.angle,
                ui && ui->modelFile ? ui->modelFile : "", mine->s.scale, mine->s.radius,
                mine->collision, data && data->pathingTexture ? data->pathingTexture : "",
                pathtex ? pathtex->width : 0, pathtex ? pathtex->height : 0, blocked,
                blocked ? min_x : -1, blocked ? min_y : -1,
                blocked ? max_x : -1, blocked ? max_y : -1,
                local_min_x, local_min_y, local_max_x, local_max_y,
                S_GoldMineCapacity(mine), mine->resources);
    }

    if (debug < 3 || !pathtex)
        return;
    if (pathtex->width > 120) {
        fprintf(stderr,
                "WC3_GOLD_FOOTPRINT mine=%d rawcode=%.4s omitted reason=width width=%u\n",
                mine->s.number, (cstring_t)&mine->s.class_id, pathtex->width);
        return;
    }
    FOR_LOOP(y, pathtex->height) {
        char row[121];
        FOR_LOOP(x, pathtex->width)
            row[x] = pathtex->map[x + y * pathtex->width].b ? '#' : '.';
        row[pathtex->width] = '\0';
        fprintf(stderr,
                "WC3_GOLD_FOOTPRINT mine=%d row=%02u %s\n",
                mine->s.number, (unsigned)y, row);
    }
}

static void goldmine_debug_log_approach(edict_t *ent, edict_t *mine,
                                        float dist, float footprint_dist,
                                        float contact, float step) {
    static uint32_t last_log[MAX_ENTITIES];
    uint32_t number;
    uint32_t now;

    if (goldmine_path_debug_level() < 2 || !ent || !mine)
        return;
    number = ent->s.number;
    if (number >= MAX_ENTITIES)
        return;
    now = G_Time();
    if (last_log[number] && (uint32_t)(now - last_log[number]) < 250)
        return;
    last_log[number] = now;

    fprintf(stderr,
            "WC3_GOLD_PATH approach worker=%d rawcode=%.4s pos=(%.1f,%.1f) collision=%.1f "
            "mine=%d mine_rawcode=%.4s mine_pos=(%.1f,%.1f) mine_angle=%.1f mine_collision=%.1f "
            "distance=%.1f contact=%.1f step=%.1f footprint=%.1f "
            "heading=%.1f direct=%d path_valid=%d waypoint=(%.1f,%.1f) "
            "flow=%u flow_goal=%d unreachable=%d\n",
            ent->s.number, (cstring_t)&ent->s.class_id, ent->s.origin.x, ent->s.origin.y, ent->collision,
            mine->s.number, (cstring_t)&mine->s.class_id, mine->s.origin.x, mine->s.origin.y,
            mine->s.angle, mine->collision, dist, contact, step, footprint_dist,
            ent->movement->heading, ent->movement->flow_direct, ent->movement->path.valid,
            ent->movement->path.waypoint.x, ent->movement->path.waypoint.y,
            ent->movement->flow_generation, ent->movement->flow_goal_reached,
            ent->movement->flow_unreachable);
}

/* A resumable route miss leaves direct, accelerator, and flow states clear.
 * Gold movement must hold then: using the previous facing would send workers
 * in an unrelated direction while the shared route is still being built. */
static bool gold_route_pending(edict_t const *worker) {
    return worker && worker->movement && !worker->movement->flow_direct &&
           !worker->movement->path.valid &&
           worker->movement->flow_generation == 0;
}

/* Warsmash-style return movement still needs a concrete static endpoint for a
 * blocked drop-off building.  Pick the innermost collision-safe pathing-cell
 * ring around the authored footprint, then choose the point on that ring
 * closest to this worker.  Unlike centre-rooted flow routing, this preserves
 * the worker's approach side (mine on the left -> left edge of the Town Hall). */
static bool gold_find_nearest_footprint_approach(edict_t *worker, edict_t *target,
                                                  vec2_t *out) {
    float const route_band = worker ?
        worker->collision + CM_PathCellWorldSize() * 1.41421356237f : 0.0f;

    if (!worker || !target || !target->pathtex || !out)
        return false;
    return CM_FindInnerApproachPointToFootprintForRadius(
        target, &worker->s.origin2, route_band, worker->collision, out);
}

/* Resolve an authored or runtime ability alias while preserving race-specific aliases. */
static uint32_t goldmine_actor_ability_alias(edict_t const *ent, uint32_t base_code) {
    char token_code[5] = {0};

    if (!ent) return 0;
    if (ent->data.UnitAbilities && ent->data.UnitAbilities->abilList) {
        PARSE_LIST(ent->data.UnitAbilities->abilList, token, parse_segment) {
            uint32_t alias = 0;
            if (strlen(token) != 4 || !G_ActorHasSkill(ent, token)) continue;
            memcpy(&alias, token, 4);
            if (G_AbilityCode(alias) == base_code || alias == base_code) return alias;
        }
    }
    FOR_LOOP(i, (ent->unit_state ? ARRAY_COUNT(ent->unit_state->overrides.added) : 0)) {
        uint32_t const alias = ent->unit_state->overrides.added[i];
        if (!alias) continue;
        memcpy(token_code, &alias, 4);
        token_code[4] = '\0';
        if (G_ActorHasSkill(ent, token_code) &&
            (G_AbilityCode(alias) == base_code || alias == base_code)) return alias;
    }
    return 0;
}

/* Classify overlay mines separately so they cannot be harvested as neutral mines. */
static bool goldmine_is_overlay_type(edict_t const *mine) {
    mineOverlay_t *ovl = G_GetMineOverlay(mine);
    return mine && ((ovl && ovl->parent) || G_ActorHasSkill(mine, "Agl2") ||
                    G_ActorHasSkill(mine, "Abgm") || G_ActorHasSkill(mine, "Aegm"));
}

static AbilityData_t const *goldmine_ability_data(edict_t const *mine) {
    cstring_t abilities;

    if (!mine || !mine->data.UnitAbilities || !(abilities = mine->data.UnitAbilities->abilList))
        return NULL;

    PARSE_LIST(abilities, abil, parse_segment) {
        if (G_AbilityCodeName(abil) == MAKEFOURCC('A', 'g', 'l', 'd'))
            return G_AbilityDataName(abil);
    }
    return NULL;
}

bool S_UnitTypeIsGoldMine(uint32_t unit_id) {
    UnitAbilities_t const *unit_abilities = G_UnitAbil(unit_id);

    if (!unit_abilities || !unit_abilities->abilList) return false;
    PARSE_LIST(unit_abilities->abilList, abil, parse_segment) {
        if (G_AbilityCodeName(abil) == MAKEFOURCC('A', 'g', 'l', 'd'))
            return true;
    }
    return false;
}

bool S_GoldMineIsMine(edict_t const *mine) {
    return goldmine_ability_data(mine) != NULL;
}

bool S_GoldMineIsOverlay(edict_t const *mine) { return goldmine_is_overlay_type(mine); }

uint32_t S_GoldMineMaximumGold(edict_t const *mine) {
    AbilityData_t const *data = goldmine_ability_data(mine);
    if (!data || data->level[0].data[0].number <= 0)
        return 0;
    return (uint32_t)data->level[0].data[0].number;
}

float S_GoldMineMiningDuration(edict_t const *mine) {
    AbilityData_t const *data = goldmine_ability_data(mine);
    return data ? MAX(0.0f, data->level[0].data[1].number) : 0.0f;
}

uint32_t S_GoldMineCapacity(edict_t const *mine) {
    AbilityData_t const *data = goldmine_ability_data(mine);
    if (!data || data->level[0].data[2].number <= 0)
        return 0;
    return (uint32_t)data->level[0].data[2].number;
}

bool S_GoldMineCanHarvest(edict_t const *mine) {
    return mine && mine->inuse && mine->health.value > 0 && S_GoldMineIsMine(mine) &&
           !goldmine_is_overlay_type(mine) && mine->resources > 0;
}

bool S_GoldMineWorkerIsInside(edict_t const *worker) {
    goldMine_t *gmine = G_GetGoldMine(worker);
    return worker && gmine && gmine->mine != NULL;
}

void S_GoldMineInitUnit(edict_t *mine) {
    uint32_t maximum;

    if (!S_GoldMineIsMine(mine) || goldmine_is_overlay_type(mine))
        return;
    maximum = S_GoldMineMaximumGold(mine);
    if (mine->resources == 0 && maximum > 0)
        mine->resources = maximum;
    goldmine_debug_dump_geometry(mine);
}

static bool goldmine_membership_valid(edict_t const *worker, edict_t const *mine) {
    goldMine_t *gmine = G_GetGoldMine(worker);
    return worker && gmine && mine && gmine->mine == mine && mine->inuse &&
        gmine->mine_spawn_time == mine->spawn_time;
}

static void goldmine_register_miner(edict_t *worker, edict_t *mine) {
    goldMine_t *mine_gmine;
    goldMine_t *gmine = G_AddGoldMine(worker);
    gmine->mine = mine;
    gmine->mine_spawn_time = mine->spawn_time;
    gmine->restore_invulnerable = G_UnitHasFlag(worker, UNIT_FLAG_INVULNERABLE);
    G_SetUnitFlag(worker, UNIT_FLAG_INVULNERABLE, true);
    worker->s.renderfx |= RF_HIDDEN;
    mine_gmine = G_AddGoldMine(mine); /* Admission attaches the mine's record. */
    mine_gmine->occupants++;
    if (mine_gmine->occupants == 1) G_AddUnitAnimationProperties(mine, "work", true);
}

static edict_t *goldmine_unregister_miner(edict_t *worker) {
    goldMine_t *gmine = G_GetGoldMine(worker), *mine_gmine;
    edict_t *mine;

    if (!worker || !gmine || !(mine = gmine->mine))
        return NULL;
    mine_gmine = G_GetGoldMine(mine);
    if (goldmine_membership_valid(worker, mine) && mine_gmine && mine_gmine->occupants > 0) {
        mine_gmine->occupants--;
        if (mine_gmine->occupants == 0) G_AddUnitAnimationProperties(mine, "work", false);
    }
    gmine->mine = NULL;
    gmine->mine_spawn_time = 0;
    G_SetUnitFlag(worker, UNIT_FLAG_INVULNERABLE, gmine->restore_invulnerable);
    gmine->restore_invulnerable = false;
    worker->s.renderfx &= ~RF_HIDDEN;
    return mine;
}

static void goldmine_deplete(edict_t *mine) {
    if (!mine || !mine->inuse || mine->resources > 0 || M_IsDead(mine))
        return;
    G_SetHealth(mine, 0);
    if (mine->die)
        mine->die(mine, NULL);
    else
        mine->svflags |= SVF_DEADMONSTER;
}

static void goldmine_wake_waiters(edict_t *mine) {
    /* Called immediately after goldmine_deplete; checks mine->inuse so a
     * synchronous G_FreeEdict in die() does not iterate freed memory. */
    if (!mine || !mine->inuse)
        return;
    FILTER_EDICTS(other, other->goalentity == mine &&
                  other->currentmove == &harvestgold_move_wait)
    {
        harvestgold_minegold(other);
    }
}

void S_GoldMineReleaseWorker(edict_t *worker) {
    edict_t *mine;

    if (!S_GoldMineWorkerIsInside(worker))
        return;
    mine = goldmine_unregister_miner(worker);
    goldmine_wake_waiters(mine);
}


static void ai_walkmine(edict_t *ent) {
    edict_t *mine = ent ? ent->goalentity : NULL;
    goldMine_t *gmine = G_GetGoldMine(mine);
    float dist, contact, step, footprint_dist;
    bool footprint_entry, circle_entry;
    int const debug = goldmine_path_debug_level();

    if (!S_GoldMineCanHarvest(mine)) {
        if (debug >= 1 && ent) {
            fprintf(stderr,
                    "WC3_GOLD_PATH stop worker=%d mine=%d reason=not_harvestable resources=%u\n",
                    ent->s.number, mine ? mine->s.number : -1,
                    mine ? mine->resources : 0);
        }
        ent->stand(ent);
        return;
    }

    dist = M_DistanceToGoal(ent);
    contact = ent->collision + mine->collision;
    step = unit_movedistance(ent);
    footprint_dist = CM_DistanceToPathingFootprint(mine, &ent->s.origin2);
    footprint_entry = footprint_dist < FLT_MAX && footprint_dist <= ent->collision + step;
    circle_entry = dist <= contact + step;

    /* Mine entry is an interaction with the authored building footprint, not
     * necessarily its centre collision circle.  A worker approaching a square
     * mine at a corner can be stopped by pathing while its centre-to-centre
     * distance is still larger than collision+step.  Complete the interaction
     * when the next step would touch the mine's own no-walk footprint.  Keep
     * the historical collision-circle rule as a fallback for mines with no
     * path texture. */
    if (footprint_entry || circle_entry) {
        if (debug >= 1) {
            fprintf(stderr,
                    "WC3_GOLD_PATH enter_range worker=%d mine=%d distance=%.1f contact=%.1f step=%.1f footprint=%.1f via=%s peons=%u capacity=%u resources=%u\n",
                    ent->s.number, mine->s.number, dist, contact, step,
                    footprint_dist, footprint_entry ? "footprint" : "circle",
                    (gmine ? gmine->occupants : 0), S_GoldMineCapacity(mine), mine->resources);
        }
        harvestgold_minegold(ent);
    } else {
        /* Warsmash's CBehaviorHarvest disables live-unit collision when its
         * target is a unit. Gold Mines are units, so retain authored/static
         * pathing while allowing miners to share the same approach space. */
        unit_changeangle_interaction_ignore_units(ent);
        goldmine_debug_log_approach(ent, mine, dist, footprint_dist, contact, step);
        if (gold_route_pending(ent))
            return;
        /* The collision-sized route ends outside the mine footprint. The
         * behavior-owned range check above remains authoritative for entry. */
        unit_moveindirection_ignore_units(ent);
    }
}

static void goldmine_finish_deposit(edict_t *ent, edict_t *dropoff, int debug) {
    player_t *player;
    uint32_t const owner_spawn = ent->spawn_time;
    umove_t const *const return_move = ent->currentmove;

    G_PublishMessage(ent, GAME_MSG_HARVEST_DEPOSIT_GOLD, dropoff);
    if (!ent->inuse || ent->spawn_time != owner_spawn) return;
    /* Keep resource goal unchanged until the one-shot/queue decision below. */
    player = G_GetPlayerByNumber(ent->s.player);
    if (player) {
        G_CreditResourceIncome(player, ent, PLAYERSTATE_RESOURCE_GOLD,
                               (int32_t)(ent->harvest ? ent->harvest->gold : 0));
    }
    if (debug >= 1)
        fprintf(stderr,
                "WC3_GOLD_RETURN deposit worker=%d dropoff=%d resume_mine=%d gold=%u\n",
                ent->s.number, dropoff->s.number,
                ent->orders->resource_goal ? ent->orders->resource_goal->s.number : -1,
                (ent->harvest ? ent->harvest->gold : 0));
    if (!ent->inuse || ent->spawn_time != owner_spawn) return;
    S_SetCarriedResource(ent, RETURN_RESOURCE_GOLD, 0);
    /* Accepted orders issued by a synchronous event/callback outrank the
     * resource owner's obsolete post-deposit continuation. */
    if (ent->currentmove != return_move) return;
    bool const one_shot = ent->orders->resource_return_explicit;
    ent->orders->resource_return_explicit = false;
    if (S_HarvestYieldQueuedOrder(ent)) return;
    if (one_shot) {
        ent->stand(ent);
        return;
    }
    edict_t *mine = ent->orders->resource_goal;
    ent->goalentity = S_HarvestRememberedGoalValid(ent, mine) ? mine : NULL;
    if (S_GoldMineCanHarvest(ent->goalentity)) {
        G_PublishMessage(ent, GAME_MSG_HARVEST_RESUME_GOLD, ent->goalentity);
        if (ent->inuse && ent->spawn_time == owner_spawn && ent->currentmove == return_move)
            harvestgold_walk(ent);
    } else {
        ent->stand(ent);
    }
}

static void ai_goldmine_walkback(edict_t *ent) {
    edict_t *dropoff;
    float dist, contact, step, footprint_dist;
    bool footprint_deposit, circle_deposit;
    int const debug = goldmine_path_debug_level();

    if (!S_CanReturnResourceAt(ent, ent->goalentity, RETURN_RESOURCE_GOLD)) {
        dropoff = S_FindNearestResourceDropoff(ent, RETURN_RESOURCE_GOLD);
        if (!dropoff) {
            if (debug >= 1)
                fprintf(stderr,
                        "WC3_GOLD_RETURN stop worker=%d reason=no_dropoff gold=%u\n",
                        ent->s.number, (ent->harvest ? ent->harvest->gold : 0));
            ent->stand(ent);
            return;
        }
        G_PublishMessage(ent, GAME_MSG_HARVEST_RETURN_GOLD, dropoff);
        ent->goalentity = dropoff;
        move_reset_progress(ent);
        if (debug >= 1)
            fprintf(stderr,
                    "WC3_GOLD_RETURN retarget worker=%d dropoff=%d gold=%u\n",
                    ent->s.number, dropoff->s.number, (ent->harvest ? ent->harvest->gold : 0));
    }

    dropoff = ent->goalentity;
    dist = M_DistanceToGoal(ent);
    contact = ent->collision + dropoff->collision;
    step = unit_movedistance(ent);
    footprint_dist = CM_DistanceToPathingFootprint(dropoff, &ent->s.origin2);
    footprint_deposit = footprint_dist < FLT_MAX &&
                        footprint_dist <= ent->collision + step;
    circle_deposit = dist <= contact + step;

    /* Return-resource range is footprint-aware for the same reason mine entry
     * is: a Town Hall's authored no-walk cells can stop the worker before a
     * centre-circle approximation reaches contact.  Deposit when the worker's
     * radius plus one simulation step reaches the actual building footprint.
     * Keep collision+step as the fallback for buildings with no path texture. */
    if (footprint_deposit || circle_deposit) {
        if (debug >= 1)
            fprintf(stderr,
                    "WC3_GOLD_RETURN deposit_range worker=%d dropoff=%d distance=%.1f contact=%.1f step=%.1f footprint=%.1f via=%s gold=%u\n",
                    ent->s.number, dropoff->s.number, dist, contact, step,
                    footprint_dist, footprint_deposit ? "footprint" : "circle",
                    (ent->harvest ? ent->harvest->gold : 0));
        goldmine_finish_deposit(ent, dropoff, debug);
    } else {
        vec2_t approach;

        /* Return Resources targets the building interaction boundary, not an
         * arbitrary legal cell around its blocked centre. Pick the innermost
         * collision-safe ring and then the worker's current side. */
        if (gold_find_nearest_footprint_approach(ent, dropoff, &approach)) {
            if (unit_snap_to_point_ignore_units(ent, &approach)) {
                goldmine_finish_deposit(ent, dropoff, debug);
                return;
            }
            if (unit_changeangle_towards_point_ignore_units(ent, &approach)) {
                unit_moveindirection_ignore_units(ent);
                return;
            }
        }

        /* Longer detours retain the shared collision-sized fallback while
         * live units remain non-blocking on resource-return legs. */
        unit_changeangle_interaction_ignore_units(ent);
        if (gold_route_pending(ent))
            return;
        unit_moveindirection_ignore_units(ent);
    }
}

static void ai_minegold(edict_t *ent) {
    unit_runwait(ent, harvestgold_walkback);
}

static void ai_waittoenter(edict_t *ent) {
}

static umove_t harvestgold_move_walk = { "walk", ai_walkmine, NULL, CAbilityGoldMine, .travel = true };
static umove_t harvestgold_move_walkback = { "walk", ai_goldmine_walkback, NULL, CAbilityGoldMine, .travel = true };
static umove_t harvestgold_move_minegold = { "attack", ai_minegold, NULL, CAbilityGoldMine };
static umove_t harvestgold_move_wait = { "stand", ai_waittoenter, NULL, CAbilityGoldMine };

bool harvest_gold_return_to(edict_t *ent, edict_t *dropoff) {
    if (!ent || !dropoff || !(ent->harvest ? ent->harvest->gold : 0) ||
        !S_CanReturnResourceAt(ent, dropoff, RETURN_RESOURCE_GOLD)) {
        return false;
    }

    G_PublishMessage(ent, GAME_MSG_HARVEST_RETURN_GOLD, dropoff);
    ent->goalentity = dropoff;
    move_reset_progress(ent);
    unit_setmove(ent, &harvestgold_move_walkback);
    return true;
}

void harvestgold_walk(edict_t *ent) {
    move_reset_progress(ent);
    unit_setmove(ent, &harvestgold_move_walk);
}

void harvestgold_minegold(edict_t *ent) {
    edict_t *mine = ent ? ent->goalentity : NULL;
    goldMine_t *gmine = G_GetGoldMine(mine);
    edict_t *dropoff;
    uint32_t capacity;

    if (!ent || !S_GoldMineCanHarvest(mine)) {
        if (ent) ent->stand(ent);
        return;
    }
    if (S_GoldMineWorkerIsInside(ent))
        return;

    /* Retail honors the clicked mine first even when the worker is already
     * carrying gold.  Once the worker reaches the mine interaction boundary,
     * do not mine another load: return the existing gold to the nearest valid
     * drop-off, then resume this clicked mine after the deposit completes. */
    if ((ent->harvest ? ent->harvest->gold : 0) > 0) {
        if (S_HarvestYieldQueuedOrder(ent)) return;
        dropoff = S_FindNearestResourceDropoff(ent, RETURN_RESOURCE_GOLD);
        if (!dropoff || !harvest_gold_return_to(ent, dropoff)) {
            ent->stand(ent);
        }
        return;
    }

    capacity = S_GoldMineCapacity(mine);
    if (capacity == 0) {
        if (goldmine_path_debug_level() >= 1)
            fprintf(stderr, "WC3_GOLD_PATH stop worker=%d mine=%d reason=zero_capacity\n",
                    ent->s.number, mine->s.number);
        ent->stand(ent);
        return;
    }
    if ((gmine ? gmine->occupants : 0) < capacity) {
        if (goldmine_path_debug_level() >= 1)
            fprintf(stderr,
                    "WC3_GOLD_PATH enter worker=%d mine=%d peons=%u capacity=%u duration=%.3f resources=%u\n",
                    ent->s.number, mine->s.number, (gmine ? gmine->occupants : 0), capacity,
                    S_GoldMineMiningDuration(mine), mine->resources);
        G_PublishMessage(ent, GAME_MSG_HARVEST_ENTER_MINE, mine);
        unit_setmove(ent, &harvestgold_move_minegold);
        ent->wait = S_GoldMineMiningDuration(mine);
        goldmine_register_miner(ent, mine);
    } else {
        if (goldmine_path_debug_level() >= 1)
            fprintf(stderr,
                    "WC3_GOLD_PATH wait worker=%d mine=%d peons=%u capacity=%u resources=%u\n",
                    ent->s.number, mine->s.number, (gmine ? gmine->occupants : 0), capacity, mine->resources);
        harvestgold_wait(ent);
    }
}

void harvestgold_walkback(edict_t *ent) {
    goldMine_t *gmine = G_GetGoldMine(ent);
    edict_t *mine;
    uint32_t amount = 0;
    uint32_t carry_capacity;

    if (!ent || !gmine || !(mine = gmine->mine)) {
        if (ent) ent->stand(ent);
        return;
    }

    if (goldmine_membership_valid(ent, mine) && !M_IsDead(mine) && S_GoldMineIsMine(mine)) {
        carry_capacity = HARVEST_GOLD_CAPACITY > 0 ? (uint32_t)HARVEST_GOLD_CAPACITY : 0;
        amount = MIN(mine->resources, carry_capacity);
        mine->resources -= amount;
    }

    goldmine_unregister_miner(ent);
    if (mine->inuse && mine->resources == 0)
        goldmine_deplete(mine);
    goldmine_wake_waiters(mine);

    if (amount == 0) {
        ent->stand(ent);
        return;
    }

    S_SetCarriedResource(ent, RETURN_RESOURCE_GOLD, (ent->harvest ? ent->harvest->gold : 0) + amount);
    /* A player's deferred mine-time command wins over this automatic return.
     * Activate only after membership, hidden state and extraction settle. */
    if (S_HarvestYieldQueuedOrder(ent)) return;
    edict_t *dropoff = S_FindNearestResourceDropoff(ent, RETURN_RESOURCE_GOLD);
    if (dropoff) {
        if (goldmine_path_debug_level() >= 1)
            fprintf(stderr,
                    "WC3_GOLD_RETURN start worker=%d mine=%d dropoff=%d gold=%u\n",
                    ent->s.number, mine->s.number, dropoff->s.number,
                    (ent->harvest ? ent->harvest->gold : 0));
        G_PublishMessage(ent, GAME_MSG_HARVEST_RETURN_GOLD, dropoff);
        ent->goalentity = dropoff;
        move_reset_progress(ent);
        unit_setmove(ent, &harvestgold_move_walkback);
    } else {
        ent->stand(ent);
    }
}

void harvestgold_wait(edict_t *ent) {
    unit_setmove(ent, &harvestgold_move_wait);
}

void harvest_gold_start(edict_t *self, edict_t *target) {
    if (!self || S_MilitiaIsActive(self)) return;
    if (goldmine_path_debug_level() >= 1) {
        fprintf(stderr,
                "WC3_GOLD_PATH start worker=%d rawcode=%.4s pos=(%.1f,%.1f) "
                "mine=%d mine_rawcode=%.4s mine_pos=(%.1f,%.1f) mine_angle=%.1f\n",
                self->s.number, (cstring_t)&self->s.class_id, self->s.origin.x, self->s.origin.y,
                target ? target->s.number : -1, target ? (cstring_t)&target->s.class_id : "----",
                target ? target->s.origin.x : 0.0f, target ? target->s.origin.y : 0.0f,
                target ? target->s.angle : 0.0f);
    }
    self->goalentity = target;
    S_HarvestRememberGoal(self, target);
    self->orders->resource_return_explicit = false;
    G_PublishMessage(self, GAME_MSG_HARVEST_MOVE_GOLD, target);
    harvestgold_walk(self);
}

bool harvest_gold_order(edict_t *self, edict_t *target) {
    if (!self || !target || !S_GoldMineCanHarvest(target))
        return false;

    /* Keep the clicked mine as the immediate goal regardless of carried
     * resources.  Gold already in hand is handled only after the worker
     * reaches this mine, matching retail's visible order transition. */
    harvest_gold_start(self, target);
    return true;
}

BZ_ABILITY_PROC(CAbilityGoldMine) {
    return CAbilityNoop(ent, msg, call);
}

/* ---- Racial Gold Mine overlays ------------------------------------------ */

static void haunted_mine_remove_effects(edict_t *mine);
static void entangle_remove_caster_effects(edict_t *overlay);

/* Validate and return a mine's live parent, clearing stale saved relationships. */
static edict_t *mineoverlay_parent(edict_t *overlay) {
    mineOverlay_t *ovl = G_GetMineOverlay(overlay);
    edict_t *parent;

    if (!overlay || !ovl || !(parent = ovl->parent)) return NULL;
    if (!parent->inuse || parent->spawn_time != ovl->parent_spawn_time ||
        M_IsDead(parent) || !S_GoldMineIsMine(parent)) {
#ifdef WC3_DEBUG_MINING
        fprintf(stderr, "WC3_MINING parent-invalid overlay=%ld parent=%ld parent_inuse=%d "
                "spawn=%u/%u dead=%d goldmine=%d hidden=%d noclient=%d model=%d gold=%u\n",
                (long)(overlay - globals.edicts), (long)(parent - globals.edicts), parent->inuse,
                (unsigned)parent->spawn_time, (unsigned)ovl->parent_spawn_time,
                M_IsDead(parent), S_GoldMineIsMine(parent), !!(parent->s.renderfx & RF_HIDDEN),
                !!(parent->svflags & SVF_NOCLIENT), !!parent->s.model, (unsigned)parent->resources);
#endif
        ovl->parent = NULL;
        ovl->parent_spawn_time = 0;
        return NULL;
    }
    return parent;
}

/* Resolve a parent for teardown without requiring it to remain a valid gold mine. */
static edict_t *mineoverlay_release_parent(edict_t *overlay) {
    mineOverlay_t *ovl = G_GetMineOverlay(overlay);
    edict_t *parent;

    if (!overlay || !ovl || !(parent = ovl->parent) || !parent->inuse ||
        parent->spawn_time != ovl->parent_spawn_time) return NULL;
    return parent;
}

/* Check whether another overlay already owns the candidate parent mine. */
static bool mineoverlay_parent_in_use(edict_t *parent, edict_t *except) {
    if (!parent) return false;
    FILTER_EDICTS(ent, ent != except && ent->inuse) {
        mineOverlay_t const *ovl = G_GetMineOverlay(ent);
        if (ovl && ovl->parent == parent && ovl->parent_spawn_time == parent->spawn_time) return true;
    }
    return false;
}

/* A rooted Tree owns the lifetime of its Entangled Mine. Root/Uproot and unit
 * removal share this path so the overlay's normal death cleanup restores the
 * original mine and releases its cargo consistently. */
void S_ReleaseEntangledMineForTree(edict_t *tree) {
    if (!tree) return;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *overlay = globals.edicts + i;
        mineOverlay_t *ovl = G_GetMineOverlay(overlay);
        if (!overlay->inuse || !ovl || overlay == tree || ovl->entangle_tree != tree ||
            ovl->entangle_tree_spawn_time != tree->spawn_time) continue;
        unit_die(overlay, NULL);
    }
}

bool S_MineOverlayBind(edict_t *overlay, edict_t *parent) {
    mineOverlay_t *ovl = G_GetMineOverlay(overlay);
    if (!overlay || !parent || overlay == parent || !overlay->inuse || !parent->inuse ||
        M_IsDead(overlay) || M_IsDead(parent) || !S_GoldMineIsMine(parent) ||
        goldmine_is_overlay_type(parent) || mineoverlay_parent_in_use(parent, overlay)) {
#ifdef WC3_DEBUG_MINING
        fprintf(stderr, "WC3_MINING bind-rejected overlay=%ld parent=%ld overlay_ok=%d parent_ok=%d "
                "overlay_dead=%d parent_dead=%d parent_goldmine=%d parent_overlay=%d parent_bound=%d\n",
                overlay ? (long)(overlay - globals.edicts) : -1L,
                parent ? (long)(parent - globals.edicts) : -1L,
                overlay && overlay->inuse, parent && parent->inuse,
                overlay && M_IsDead(overlay), parent && M_IsDead(parent),
                parent && S_GoldMineIsMine(parent), parent && goldmine_is_overlay_type(parent),
                parent && mineoverlay_parent_in_use(parent, overlay));
#endif
        return false;
    }

    ovl = G_AddMineOverlay(overlay);
    if (ovl->parent) S_MineOverlayRelease(overlay);
    ovl->parent = parent;
    ovl->parent_spawn_time = parent->spawn_time;
    ovl->income_time = 0;
    ovl->active_interval_index = 0;
    parent->s.renderfx |= RF_HIDDEN;
    G_SetUnitFlag(parent, UNIT_FLAG_PAUSED, true);
    G_InvalidateUnitShortcutsForUnit(parent);
    if (parent->s.flags & EF_FOW_BLOCKER) G_FowMarkBlockersDirty();
    gi.LinkEntity(parent);
#ifdef WC3_DEBUG_MINING
    fprintf(stderr, "WC3_MINING bound overlay=%ld id=%.4s parent=%ld id=%.4s spawn=%u "
            "parent_spawn=%u hidden=%d paused=%d noclient=%d model=%d gold=%u\n",
            (long)(overlay - globals.edicts), (cstring_t)&overlay->class_id,
            (long)(parent - globals.edicts), (cstring_t)&parent->class_id,
            (unsigned)overlay->spawn_time, (unsigned)parent->spawn_time,
            !!(parent->s.renderfx & RF_HIDDEN), G_UnitHasFlag(parent, UNIT_FLAG_PAUSED),
            !!(parent->svflags & SVF_NOCLIENT), !!parent->s.model, (unsigned)parent->resources);
#endif
    return true;
}

/* Pair map-placed overlay units with the neutral mine loaded at the same
 * location; construction performs this binding itself, but map units have no
 * builder callback to establish the relationship. */
void S_MineOverlayBindPreplaced(void) {
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *overlay = &globals.edicts[i];
        mineOverlay_t *ovl = G_GetMineOverlay(overlay);
        edict_t *best = NULL;
        float best_distance = FLT_MAX;

        if (!overlay->inuse || !goldmine_is_overlay_type(overlay) || (ovl && ovl->parent)) continue;
        FOR_LOOP(j, globals.num_edicts) {
            edict_t *parent = &globals.edicts[j];
            float distance;
            /* RemoveUnit defers the old mine's free until tick end, so it can
             * still be inuse beside the newly spawned replacement here. */
            if (parent == overlay || !parent->inuse || G_IsDeferredFree(parent) ||
                !S_GoldMineIsMine(parent) ||
                goldmine_is_overlay_type(parent) || parent->s.player != PLAYER_NEUTRAL_PASSIVE) continue;
            distance = Vector2_distance(&overlay->s.origin2, &parent->s.origin2);
            if (distance > WC3_MINE_OVERLAY_MATCH_RADIUS || distance >= best_distance) continue;
            best = parent;
            best_distance = distance;
        }
        if (best) {
            S_MineOverlayBind(overlay, best);
            continue;
        }
        /* Retail's pre-placed parent is already in its stand state; creating the
         * missing map parent must not replay its birth animation. */
        best = SP_SpawnAtLocationNoBirth(MAKEFOURCC('n','g','o','l'), PLAYER_NEUTRAL_PASSIVE, &overlay->s.origin2);
        if (best) {
            best->resources = overlay->resources ? overlay->resources : S_GoldMineMaximumGold(best);
            S_MineOverlayBind(overlay, best);
#ifdef WC3_DEBUG_MINING
            fprintf(stderr, "WC3_MINING preplaced-created-parent overlay=%ld parent=%ld gold=%u\n",
                    (long)(overlay - globals.edicts), (long)(best - globals.edicts),
                    (unsigned)best->resources);
#endif
            continue;
        }
#ifdef WC3_DEBUG_MINING
        fprintf(stderr, "WC3_MINING preplaced-unbound overlay=%ld id=%.4s origin=(%.1f,%.1f)\n",
                (long)(overlay - globals.edicts), (cstring_t)&overlay->class_id,
                overlay->s.origin2.x, overlay->s.origin2.y);
#endif
    }
}

/* CreateBlightedGoldmine is a script-visible overlay constructor; bind it
 * immediately so subsequent scripted harvest orders receive a live target. */
edict_t *S_CreateBlightedGoldmine(uint32_t player, vec2_t const *origin, float facing) {
    edict_t *overlay;

    if (!origin) return NULL;
    FILTER_EDICTS(existing, existing->inuse && existing->s.player == player &&
                  S_GoldMineIsOverlay(existing) && Vector2_distance(&existing->s.origin2, origin) <= 1.0f) {
        existing->s.angle = facing;
        return existing;
    }
    overlay = SP_SpawnAtLocationNoBirth(MAKEFOURCC('u','g','o','l'), player, origin);
    if (!overlay) return NULL;
    overlay->s.angle = facing;
    S_MineOverlayBindPreplaced();
    mineOverlay_t *ovl = G_GetMineOverlay(overlay); /* Binding attached the overlay record. */
    if (!ovl || !ovl->parent) {
        G_FreeEdict(overlay);
        return NULL;
    }
    return overlay;
}

void S_GoldMineSetResourceAmount(edict_t *mine, uint32_t amount) {
    edict_t *parent = mineoverlay_parent(mine);
    if (parent) parent->resources = amount;
    else if (mine) mine->resources = amount;
}

bool S_AcolyteHarvestIsActive(edict_t const *worker) {
    acolyteMine_t *amine = G_GetAcolyteMine(worker);
    edict_t const *mine;
    if (!worker || !amine || !(mine = amine->mine)) return false;
    return mine->inuse && mine->spawn_time == amine->mine_spawn_time &&
           amine->slot >= 0;
}

void S_AcolyteHarvestRelease(edict_t *worker) {
    acolyteMine_t *amine = G_GetAcolyteMine(worker);
    edict_t *mine;
    if (!worker) return;
    if (!amine) return;
    mine = amine->mine;
    amine->mine = NULL;
    amine->mine_spawn_time = 0;
    amine->slot = -1;
    if (worker->goalentity == mine) worker->goalentity = NULL;
    if (worker->orders->resource_goal == mine) worker->orders->resource_goal = NULL;
}

void S_MineOverlayRelease(edict_t *overlay) {
    mineOverlay_t *ovl = G_GetMineOverlay(overlay);
    edict_t *parent;

    if (!overlay || !ovl) return;
    /* Warsmash removes the persistent Abgm EffectArt ring on both ability
     * removal and mine death. Do this before clearing the overlay identity so
     * the effect-owner markers remain available to the cleanup scan. */
    haunted_mine_remove_effects(overlay);
    entangle_remove_caster_effects(overlay);
    /* A Haunted Mine owns fixed Acolyte relationships. Retiring the mine must
     * free those slots before its edict can be reused. */
    FILTER_EDICTS(worker, worker->inuse) {
        acolyteMine_t const *amine = G_GetAcolyteMine(worker);
        if (!amine || amine->mine != overlay || amine->mine_spawn_time != overlay->spawn_time) continue;
        S_AcolyteHarvestRelease(worker);
        if (worker->currentmove && worker->currentmove->proc == CAbilityAcolyteHarvest)
            unit_stand(worker);
    }

    /* Teardown restores the bound edict by identity. Runtime mining validation
     * above must not discard the parent before its hidden/paused state is undone. */
    parent = mineoverlay_release_parent(overlay);
#ifdef WC3_DEBUG_MINING
    fprintf(stderr, "WC3_MINING release overlay=%ld id=%.4s parent=%ld result=%ld "
            "parent_spawn=%u/%u\n", (long)(overlay - globals.edicts), (cstring_t)&overlay->class_id,
            ovl->parent ? (long)(ovl->parent - globals.edicts) : -1L,
            parent ? (long)(parent - globals.edicts) : -1L,
            parent ? (unsigned)parent->spawn_time : 0u,
            (unsigned)ovl->parent_spawn_time);
#endif
    ovl->parent = NULL;
    ovl->parent_spawn_time = 0;
    ovl->income_time = 0;
    ovl->active_interval_index = 0;
    if (!parent) return;
    parent->s.renderfx &= ~RF_HIDDEN;
    G_SetUnitFlag(parent, UNIT_FLAG_PAUSED, false);
    G_InvalidateUnitShortcutsForUnit(parent);
    if (parent->s.flags & EF_FOW_BLOCKER) G_FowMarkBlockersDirty();
    gi.LinkEntity(parent);
#ifdef WC3_DEBUG_MINING
    fprintf(stderr, "WC3_MINING restored parent=%ld id=%.4s hidden=%d paused=%d noclient=%d "
            "model=%d dead=%d gold=%u\n", (long)(parent - globals.edicts), (cstring_t)&parent->class_id,
            !!(parent->s.renderfx & RF_HIDDEN), G_UnitHasFlag(parent, UNIT_FLAG_PAUSED),
            !!(parent->svflags & SVF_NOCLIENT), !!parent->s.model, M_IsDead(parent),
            (unsigned)parent->resources);
#endif
}

/* Agl2 owns only the shared overlay relationship. The racial mine abilities
 * below own their worker and income state. */
/* ---- Haunted Gold Mine / Acolyte Harvest -------------------------------- */

/* Return the authored Haunted Mine ability alias active on this unit. */
static uint32_t haunted_mine_alias(edict_t *mine) {
    return goldmine_actor_ability_alias(mine, MAKEFOURCC('A','b','g','m'));
}

/* Read the authored maximum number of Acolytes supported by the Haunted Mine. */
static uint32_t haunted_mine_max_miners(edict_t *mine) {
    uint32_t alias = haunted_mine_alias(mine);
    float value = alias ? G_AbilityLevel(alias, 1)->data[2].number : 0.0f;
    if (value <= 0.0f) return 0;
    return (uint32_t)value;
}

/* Read the authored radius used to position the Acolyte mining ring. */
static float haunted_mine_ring_radius(edict_t *mine) {
    uint32_t alias = haunted_mine_alias(mine);
    return alias ? MAX(0.0f, G_AbilityLevel(alias, 1)->data[3].number) : 0.0f;
}

/* Convert a fixed mining-ring slot into the world position used by the worker. */
static void haunted_mine_slot_position(edict_t *mine, uint32_t slot, uint32_t capacity, vec2_t *out) {
    double angle;
    float radius;
    if (!out || !mine || !capacity) return;
    angle = ((M_PI * 2.0) / (double)capacity) * (double)slot + (M_PI / 2.0);
    radius = haunted_mine_ring_radius(mine);
    out->x = mine->s.origin2.x + (float)cos(angle) * radius;
    out->y = mine->s.origin2.y + (float)sin(angle) * radius;
}

/* CAbilityBlightedGoldMine.onAdd() creates one persistent EFFECT render
 * component at every authored Acolyte ring slot and faces it radially. Point
 * effects are ordinary edicts in OpenRealm, so tag them with their owning mine,
 * ability alias, and one-based slot number. That gives teardown/save-load a
 * stable identity without adding another serialized pointer array. */
static bool haunted_ring_effect_matches(edict_t const *effect, edict_t const *mine, uint32_t alias, uint32_t slot) {
    return effect && effect->inuse && effect->owner == mine &&
           effect->summon_ability == alias && effect->resources == slot + 1 &&
           (effect->s.flags & EF_NOT_SELECTABLE);
}

static edict_t *haunted_ring_effect(edict_t *mine, uint32_t alias, uint32_t slot) {
    FILTER_EDICTS(effect, haunted_ring_effect_matches(effect, mine, alias, slot)) {
        return effect;
    }
    return NULL;
}

static void haunted_mine_ensure_effects(edict_t *mine) {
    uint32_t alias, capacity;

    if (!mine || !mine->inuse || M_IsDead(mine) ||
        !(alias = haunted_mine_alias(mine)) ||
        !(capacity = haunted_mine_max_miners(mine))) return;

    FOR_LOOP(i, capacity) {
        vec2_t point;
        edict_t *effect;
        double angle;

        if (haunted_ring_effect(mine, alias, i)) continue;
        haunted_mine_slot_position(mine, i, capacity, &point);
        effect = G_SpawnOwnedAbilityEffectAtPoint(mine, alias, WC3_EFFECT_EFFECT, 0, &point);
        if (!effect) continue;

        angle = ((M_PI * 2.0) / (double)capacity) * (double)i + (M_PI / 2.0);
        effect->summon_ability = alias;
        effect->resources = i + 1;
        /* Entity angles are radians; the old degree conversion rotated each
         * authored ring effect away from the Acolyte's radial slot. */
        effect->s.angle = (float)angle;
        gi.LinkEntity(effect);
    }
}

static void haunted_mine_remove_effects(edict_t *mine) {
    uint32_t const base = MAKEFOURCC('A','b','g','m');

    if (!mine) return;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *effect = g_edicts + i;
        if (effect->inuse && effect->owner == mine && effect->summon_ability &&
            (effect->summon_ability == base || G_AbilityCode(effect->summon_ability) == base) &&
            effect->resources > 0 && (effect->s.flags & EF_NOT_SELECTABLE)) {
            /* A render component may keep playing its Death sequence after the
             * mine edict is released; do not leave a serialized owner pointer
             * aimed at an edict slot that can be reused meanwhile. */
            effect->owner = NULL;
            effect->summon_ability = 0;
            effect->resources = 0;
            G_DestroyEffect(effect);
        }
    }
}

/* Test whether an Acolyte already owns a particular mining-ring slot. */
static bool haunted_slot_occupied(edict_t *mine, int32_t slot) {
    FILTER_EDICTS(worker, worker->inuse) {
        acolyteMine_t const *amine = G_GetAcolyteMine(worker);
        if (amine && amine->mine == mine && amine->mine_spawn_time == mine->spawn_time && amine->slot == slot)
            return true;
    }
    return false;
}

/* Count live Acolytes currently assigned to this Haunted Mine. */
static uint32_t haunted_active_miners(edict_t *mine) {
    uint32_t count = 0;
    if (!mine) return 0;
    FILTER_EDICTS(worker, worker->inuse) {
        acolyteMine_t const *amine = G_GetAcolyteMine(worker);
        if (amine && amine->mine == mine && amine->mine_spawn_time == mine->spawn_time && amine->slot >= 0)
            count++;
    }
    return count;
}

/* Validate ownership, construction state, parent lifetime, and remaining gold for a worker order. */
static bool haunted_mine_valid_for(edict_t *worker, edict_t *mine) {
    edict_t *parent;
    if (!worker || !mine || !mine->inuse || M_IsDead(mine) || G_GetConstruction(mine) ||
        worker->s.player != mine->s.player || !haunted_mine_alias(mine)) return false;
    parent = mineoverlay_parent(mine);
    return parent && parent->resources > 0;
}

/* Determine whether the worker has reached the mine's authored interaction range. */
static bool acolyte_in_harvest_range(edict_t *worker, edict_t *mine) {
    uint32_t alias = goldmine_actor_ability_alias(worker, MAKEFOURCC('A','a','h','a'));
    float const range = alias ? MAX(0.0f, G_AbilityLevel(alias, 1)->range) : 0.0f;
    float footprint;
    if (!worker || !mine) return false;
    footprint = CM_DistanceToPathingFootprint(mine, &worker->s.origin2);
    if (footprint < FLT_MAX) return footprint <= worker->collision + range;
    return Vector2_distance(&worker->s.origin2, &mine->s.origin2) <=
           worker->collision + mine->collision + range;
}

/* Claim the nearest unoccupied authored ring slot for an Acolyte. */
static bool acolyte_claim_slot(edict_t *worker, edict_t *mine) {
    uint32_t const capacity = haunted_mine_max_miners(mine);
    int32_t best = -1;
    float best_distance = FLT_MAX;

    if (!capacity) return false;
    FOR_LOOP(i, capacity) {
        vec2_t point;
        float dx, dy, distance;
        if (haunted_slot_occupied(mine, (int32_t)i)) continue;
        haunted_mine_slot_position(mine, i, capacity, &point);
        dx = point.x - worker->s.origin2.x;
        dy = point.y - worker->s.origin2.y;
        distance = dx * dx + dy * dy;
        if (distance < best_distance) {
            best_distance = distance;
            best = (int32_t)i;
        }
    }
    if (best < 0) return false;

    acolyteMine_t *amine = G_AddAcolyteMine(worker);
    amine->mine = mine;
    amine->mine_spawn_time = mine->spawn_time;
    amine->slot = best;
    return true;
}

/* Snap an active Acolyte to its persistent ring slot and terrain height. */
static void acolyte_snap_to_slot(edict_t *worker) {
    acolyteMine_t *amine = G_GetAcolyteMine(worker);
    edict_t *mine;
    uint32_t capacity;
    vec2_t point;
    if (!S_AcolyteHarvestIsActive(worker) || !(mine = amine->mine)) return;
    capacity = haunted_mine_max_miners(mine);
    if (!capacity || amine->slot < 0 || (uint32_t)amine->slot >= capacity) return;
    haunted_mine_slot_position(mine, (uint32_t)amine->slot, capacity, &point);
    worker->s.origin2 = point;
    worker->s.origin.x = point.x;
    worker->s.origin.y = point.y;
    worker->s.origin.z = CM_GetHeightAtPoint(point.x, point.y);
    gi.LinkEntity(worker);
}

static void ai_acolyte_harvest_walk(edict_t *worker);
static void ai_acolyte_harvest_work(edict_t *worker);
static umove_t acolyte_harvest_move_walk = { "walk", ai_acolyte_harvest_walk, NULL, CAbilityAcolyteHarvest, .travel = true };
static umove_t acolyte_harvest_move_work = { "stand work", ai_acolyte_harvest_work, NULL, CAbilityAcolyteHarvest };

/* Advance an Acolyte toward its assigned Haunted Mine and claim its slot on arrival. */
static void ai_acolyte_harvest_walk(edict_t *worker) {
    edict_t *mine = worker ? worker->goalentity : NULL;
    if (!haunted_mine_valid_for(worker, mine)) {
        if (worker) unit_stand(worker);
        return;
    }
    if (acolyte_in_harvest_range(worker, mine)) {
        if (!acolyte_claim_slot(worker, mine)) {
            edict_t *clent = G_GetPlayerEntityByNumber(worker->s.player);
            if (clent && clent->client)
                G_ShowCommandErrorKey(clent, "Blightringfull",
                                      "That gold mine can't support any more Acolytes.");
            unit_stand(worker);
            return;
        }
        acolyte_snap_to_slot(worker);
        unit_setmove(worker, &acolyte_harvest_move_work);
        return;
    }
    unit_changeangle_interaction_ignore_units(worker);
    if (worker->movement->flow_unreachable) {
        unit_stand(worker);
        return;
    }
    unit_moveindirection_ignore_units(worker);
}

/* Maintain the Acolyte's position while it is working in the Haunted Mine ring. */
static void ai_acolyte_harvest_work(edict_t *worker) {
    acolyteMine_t *amine = G_GetAcolyteMine(worker);
    edict_t *mine = worker && amine ? amine->mine : NULL;
    if (!haunted_mine_valid_for(worker, mine) || !S_AcolyteHarvestIsActive(worker)) {
        if (worker) unit_stand(worker);
        return;
    }
    acolyte_snap_to_slot(worker);
}

bool S_AcolyteHarvestOrder(edict_t *worker, edict_t *mine) {
    if (!worker || !mine || !goldmine_actor_ability_alias(worker, MAKEFOURCC('A','a','h','a')) ||
        !haunted_mine_valid_for(worker, mine)) {
        return false;
    }
    if (S_GoldMineWorkerIsInside(worker) || S_CargoTransportForUnit(worker)) {
        return false;
    }

    G_ClearUnitOrderQueue(worker);
    S_AcolyteHarvestRelease(worker);
    worker->orders->follow_target = NULL;
    worker->orders->attackmove_waypoint = NULL;
    worker->orders->patrol_active = false;
    worker->orders->patrol_goal = NULL;
    worker->orders->patrol_goal_serial = 0;
    worker->orders->holding_position = false;
    worker->goalentity = mine;
    worker->orders->resource_goal = mine;
    move_reset_progress(worker);
    unit_setmove(worker, &acolyte_harvest_move_walk);
    return true;
}

/* The stock autoharvestgold order used by Undead campaign setup has no target.
 * Resolve it to the nearest live Haunted Mine owned by this Acolyte. */
bool S_AcolyteHarvestAutoStart(edict_t *worker) {
    edict_t *best = NULL;
    float best_dist = FLT_MAX;

    if (!worker || (worker->aiflags & AI_IMMOBILE) ||
        !goldmine_actor_ability_alias(worker, MAKEFOURCC('A','a','h','a'))) return false;
    FILTER_EDICTS(mine, haunted_mine_valid_for(worker, mine)) {
        float const distance = Vector2_distance(&worker->s.origin2, &mine->s.origin2);
        if (distance < best_dist) {
            best = mine;
            best_dist = distance;
        }
    }
    return best && S_AcolyteHarvestOrder(worker, best);
}

void blight_mine_think(edict_t *mine) {
    mineOverlay_t *ovl = G_GetMineOverlay(mine);
    uint32_t alias, maximum, active, multiplier, interval_ms, now;
    int32_t gold_per_interval, gold;
    edict_t *parent;
    player_t *player;

    monster_think(mine);
    if (!mine || !mine->inuse || M_IsDead(mine)) return;
    /* Warsmash creates the Abgm ring render components in onAdd(), so they are
     * visible during construction as well as after completion. Lazy ensure on
     * the authoritative mine thinker gives preplaced, constructed, and loaded
     * mines the same presentation without a second unit-lifecycle hook. */
    haunted_mine_ensure_effects(mine);
    if (G_GetConstruction(mine) || !(alias = haunted_mine_alias(mine))) return;
    parent = mineoverlay_parent(mine);
    player = G_GetPlayerByNumber(mine->s.player);
    maximum = haunted_mine_max_miners(mine);
    active = haunted_active_miners(mine);
    if (!parent || !player || !maximum || !active || parent->resources == 0) return;

    /* Match Warsmash's Java integer division here: 5/4 and 5/3 both produce
     * multiplier 1, 5/2 produces 2, and one Acolyte produces 5. */
    active = MIN(active, maximum);
    multiplier = MAX(1u, maximum / active);
    interval_ms = (uint32_t)(MAX(0.0f, G_AbilityLevel(alias, 1)->data[1].number) * 1000.0f);
    interval_ms = MAX(1u, interval_ms * multiplier);
    now = G_Time();
    if (now < ovl->income_time + interval_ms) return;

    gold_per_interval = (int32_t)MAX(0.0f, G_AbilityLevel(alias, 1)->data[0].number);
    gold = MIN((int32_t)parent->resources, gold_per_interval);
    ovl->income_time = now;
    if (gold <= 0) return;
    parent->resources -= (uint32_t)gold;
    G_CreditResourceIncome(player, mine, PLAYERSTATE_RESOURCE_GOLD, gold);
}

BZ_ABILITY_PROC(CAbilityBlightedGoldMine) {
    return CAbilityPassive(ent, msg, call);
}

/* ---- Entangle Gold Mine / Entangled Mine -------------------------------- */

/* Warsmash keeps Aent CasterArt on the Tree of Life, hides the command icon,
 * and marks the ability permanent while its entangled overlay exists. Keep
 * that relationship on the overlay itself so custom Aent abilities without
 * CasterArt still get the same gameplay/UI lifecycle and save/load behavior. */
static edict_t *entangle_overlay_caster(edict_t *overlay) {
    mineOverlay_t *ovl = G_GetMineOverlay(overlay);
    edict_t *caster;
    if (!overlay || !ovl || !(caster = ovl->caster)) return NULL;
    if (!caster->inuse || caster->spawn_time != ovl->caster_spawn_time) {
        ovl->caster = NULL;
        ovl->caster_spawn_time = 0;
        ovl->entangle_ability = 0;
        return NULL;
    }
    return caster;
}

static bool entangle_overlay_has_caster(edict_t const *overlay, edict_t const *caster,
                                        uint32_t alias, edict_t const *except) {
    mineOverlay_t const *ovl = G_GetMineOverlay(overlay);
    return overlay && overlay != except && overlay->inuse && ovl && !M_IsDead(overlay) &&
           ovl->caster == caster &&
           ovl->caster_spawn_time == caster->spawn_time &&
           ovl->entangle_ability == alias &&
           ovl->parent && ovl->parent->inuse &&
           ovl->parent->spawn_time == ovl->parent_spawn_time;
}

/* A Tree can maintain one mine link. Overlay ownership is generation-guarded
 * and already persisted, so it is the authoritative relationship until Root
 * gains its full rooted/uprroot lifecycle state. */
static edict_t *entangle_tree_overlay(edict_t const *caster) {
    if (!caster || !caster->inuse) return NULL;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *overlay = globals.edicts + i;
        mineOverlay_t *ovl = G_GetMineOverlay(overlay);
        if (ovl && entangle_overlay_has_caster(overlay, caster,
                                        ovl->entangle_ability, NULL))
            return overlay;
    }
    return NULL;
}

static bool entangle_existing_permanent_state(edict_t const *caster, uint32_t alias,
                                              bool *permanent_before) {
    if (!caster || !alias || !permanent_before) return false;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t const *overlay = globals.edicts + i;
        if (!entangle_overlay_has_caster(overlay, caster, alias, NULL)) continue;
        *permanent_before = G_GetMineOverlay(overlay)->entangle_permanent_before;
        return true;
    }
    return false;
}

static void entangle_remove_caster_effects(edict_t *overlay) {
    mineOverlay_t *ovl = G_GetMineOverlay(overlay);
    uint32_t const base = MAKEFOURCC('A','e','n','t');
    uint32_t const alias = overlay && ovl ? ovl->entangle_ability : 0;
    edict_t *caster = entangle_overlay_caster(overlay);

    if (!overlay || !ovl) return;
    if (caster && alias) {
        bool other_overlay_active = false;
        FOR_LOOP(i, globals.num_edicts) {
            if (entangle_overlay_has_caster(globals.edicts + i, caster, alias, overlay)) {
                other_overlay_active = true;
                break;
            }
        }
        if (!other_overlay_active)
            G_ActorSetSkillPermanent(caster, alias, ovl->entangle_permanent_before);
        gameClient_t *client = G_GetPlayerClientByNumber(caster->s.player);
        if (client) G_InvalidateCommands(client);
    }
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *effect = globals.edicts + i;
        if (!effect->inuse || effect->owner != overlay || !effect->summon_ability ||
            (effect->summon_ability != base && G_AbilityCode(effect->summon_ability) != base) ||
            !(effect->s.flags & EF_NOT_SELECTABLE)) continue;
        effect->owner = NULL;
        effect->summon_ability = 0;
        G_DestroyEffect(effect);
    }
    ovl->caster = NULL;
    ovl->caster_spawn_time = 0;
    ovl->entangle_tree = NULL;
    ovl->entangle_tree_spawn_time = 0;
    ovl->entangle_ability = 0;
    ovl->entangle_permanent_before = false;
}

bool S_EntangleCommandHidden(edict_t const *caster, uint32_t ability_code) {
    uint32_t const base = MAKEFOURCC('A','e','n','t');

    if (!caster || !caster->inuse) return false;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t const *overlay = globals.edicts + i;
        mineOverlay_t *ovl = G_GetMineOverlay(overlay);
        uint32_t alias;
        if (!overlay->inuse || !ovl || M_IsDead(overlay) || ovl->caster != caster ||
            ovl->caster_spawn_time != caster->spawn_time ||
            !(alias = ovl->entangle_ability)) continue;
        if (alias != ability_code && G_AbilityCode(alias) != base) continue;
        if (ovl->parent && ovl->parent->inuse &&
            ovl->parent->spawn_time == ovl->parent_spawn_time)
            return true;
    }
    return false;
}

static bool entangle_target_valid(edict_t *target) {
    return target && target->inuse && !M_IsDead(target) && S_GoldMineIsMine(target) &&
        !goldmine_is_overlay_type(target) && !(target->s.renderfx & RF_HIDDEN) &&
        !mineoverlay_parent_in_use(target, NULL);
}

static bool entangle_target_in_range(edict_t *caster, edict_t *target, float range) {
    float footprint;

    if (!caster || !target) return false;
    range = MAX(0.0f, range);
    if (G_UnitIsStructure(target) && target->pathtex) {
        footprint = CM_DistanceToPathingFootprint(target, &caster->s.origin2);
        if (footprint < FLT_MAX) return footprint <= MAX(0.0f, caster->collision) + range;
    }
    return Vector2_distance(&caster->s.origin2, &target->s.origin2) <=
        range + MAX(0.0f, caster->collision) + MAX(0.0f, target->collision);
}

static void entangle_error(edict_t *clent, cstring_t key, cstring_t fallback) {
    if (clent) G_ShowCommandErrorKey(clent, key, fallback);
}

static uint32_t entangle_overlay_type(AbilityData_t const *data, bool expansion) {
    if (!data) return 0;
    if (data->level[0].unitID) return data->level[0].unitID;
#if BZ_COMPAT_WORKAROUNDS
    return expansion ? 0 : MAKEFOURCC('e','g','o','l');
#else
    (void)expansion;
    return 0;
#endif
}

#ifdef BZ_TESTS
uint32_t G_TestEntangleOverlayType(AbilityData_t const *data, bool expansion) {
    return entangle_overlay_type(data, expansion);
}
#endif

static bool entangle_goldmine_start(edict_t *caster, edict_t *target, bool instant, edict_t *clent) {
    edict_t *entangled;
    uint32_t alias, resulting_type;
    bool bound, started;

    if (!entangle_target_valid(target)) {
        entangle_error(clent, "Targetgoldmine", "Must target a Gold Mine.");
        return false;
    }
    if (!caster || !caster->inuse || M_IsDead(caster)) return false;
    if (!S_AncientIsRooted(caster)) {
        entangle_error(clent, "Mustroottoentangle", "Must be rooted to entangle a Gold Mine.");
        return false;
    }
    if (!(alias = goldmine_actor_ability_alias(caster, MAKEFOURCC('A','e','n','t')))) return false;
    {
        AbilityData_t const *data = G_AbilityData(alias);
        if (data->id != alias) {
            fprintf(stderr, "WC3 Entangle: AbilityData %08x missing UnitID\n", alias);
            entangle_error(clent, "EntangleUnavailable", "Entangle is unavailable because its unit data is missing.");
            return false;
        }
        resulting_type = entangle_overlay_type(data, atoi(gi.CvarString("fs_expansion", "0")) != 0);
        if (!resulting_type) {
            fprintf(stderr, "WC3 Entangle: AbilityData %08x missing UnitID\n", alias);
            entangle_error(clent, "EntangleUnavailable", "Entangle is unavailable because its unit data is missing.");
            return false;
        }
    }
    if (entangle_tree_overlay(caster)) {
        entangle_error(clent, "AlreadyEntangled", "This Tree already entangles a Gold Mine.");
        return false;
    }
    if (!entangle_target_in_range(caster, target, G_AbilityLevel(alias, 1)->range)) {
        entangle_error(clent, "Mustbeclosertomine", "Must be closer to the Gold Mine.");
        return false;
    }
    entangled = SP_SpawnAtLocation(resulting_type, caster->s.player, &target->s.origin2);
    if (!entangled) return false;
    bound = S_MineOverlayBind(entangled, target);
    started = bound && (instant || G_StartNightElfOverlayConstruction(caster, entangled));
    if (!started) {
        S_MineOverlayRelease(entangled);
        G_FreeEdict(entangled);
        return false;
    }
    mineOverlay_t *ovl = G_GetMineOverlay(entangled); /* Binding attached the overlay record. */
    G_SetUnitFoodUsed(entangled, entangled->data.UnitBalance ? entangled->data.UnitBalance->foodUsed : 0);
    if (!instant) entangled->build = entangled;
    {
        bool permanent_before;
        if (!entangle_existing_permanent_state(caster, alias, &permanent_before))
            permanent_before = G_ActorSkillPermanent(caster, alias);
        ovl->entangle_permanent_before = permanent_before;
    }
    ovl->caster = caster;
    ovl->caster_spawn_time = caster->spawn_time;
    ovl->entangle_tree = caster;
    ovl->entangle_tree_spawn_time = caster->spawn_time;
    ovl->entangle_ability = alias;
    G_ActorSetSkillPermanent(caster, alias, true);
    {
        gameClient_t *client = G_GetPlayerClientByNumber(caster->s.player);
        if (client) G_InvalidateCommands(client);
    }
    CM_BakeStaticObstacles();
    if (!instant) G_PublishEvent(entangled, EVENT_PLAYER_UNIT_CONSTRUCT_START);
    {
        edict_t *effect = G_SpawnOwnedAbilityEffectTarget(entangled, alias, WC3_EFFECT_CASTER, 0, caster, NULL);
        if (effect) {
            effect->summon_ability = alias;
        }
    }
    return true;
}

static bool entangle_goldmine_selecttarget(edict_t *clent, edict_t *target) {
    edict_t *caster;

    if (!clent || !clent->client || !(caster = G_GetMainSelectedUnit(clent->client))) return false;
    return entangle_goldmine_start(caster, target, false, clent);
}

static void entangle_goldmine_command(edict_t *clent) {
    UI_AddCancelButton(clent);
    clent->client->menu.on_entity_selected = entangle_goldmine_selecttarget;
}

bool S_AutoEntangleNearby(edict_t *caster, bool instant) {
    edict_t *best = NULL;
    uint32_t alias;
    float best_distance = FLT_MAX;

    if (!caster || !caster->inuse || M_IsDead(caster) || !S_AncientIsRooted(caster) ||
        entangle_tree_overlay(caster) ||
        !(alias = goldmine_actor_ability_alias(caster, MAKEFOURCC('A','e','n','t')))) return false;

    FILTER_EDICTS(target, entangle_target_valid(target)) {
        float distance;
        if (!entangle_target_in_range(caster, target, G_AbilityLevel(alias, 1)->range)) continue;
        distance = Vector2_distance(&caster->s.origin2, &target->s.origin2);
        if (!best || distance < best_distance) {
            best = target;
            best_distance = distance;
        }
    }
    return best && entangle_goldmine_start(caster, best, instant, NULL);
}

BZ_ABILITY_PROC(CAbilityEntangle) {
    if (msg == A_ISSUED_TARGET_ORDER && call && call->order) {
        cstring_t order = call->order;
        bool instant;
        if (strcmp(order, "entangle") && strcmp(order, "entangleinstant") &&
            strcmp(order, "autoentangle") && strcmp(order, "autoentangleinstant"))
            return ABILITY_ORDER_UNHANDLED;
        instant = !strcmp(order, "entangleinstant") || !strcmp(order, "autoentangleinstant");
        return entangle_goldmine_start(ent, call->entity, instant, NULL) ?
            ABILITY_ORDER_ACCEPTED : ABILITY_ORDER_REJECTED;
    }
    switch (msg) {
    case A_COMMAND: entangle_goldmine_command(call && call->entity ? call->entity : ent); return true;
    /* The mine must retire at Tree death, before the corpse's later removal. */
    case A_DEATH:
    case A_UNIT_REMOVE: S_ReleaseEntangledMineForTree(ent); return true;
    default: return CAbilityPower(ent, msg, call);
    }
}

static void entangled_mine_update(edict_t *mine) {
    cargo_t *hold = G_GetCargo(mine);
    mineOverlay_t *ovl = G_GetMineOverlay(mine);
    uint32_t alias, capacity, interval_ms, now, index;
    int32_t gold_per_interval, gold;
    edict_t *parent;
    player_t *player;

    if (!mine || !mine->inuse || M_IsDead(mine) || G_GetConstruction(mine) ||
        !(alias = goldmine_actor_ability_alias(mine, MAKEFOURCC('A','e','g','m')))) return;
    parent = mineoverlay_parent(mine);
    player = G_GetPlayerByNumber(mine->s.player);
    capacity = S_CargoCapacity(mine);
    if (!parent || !player || !capacity) return;

    now = G_Time();
    if (now < ovl->income_time) return;
    interval_ms = (uint32_t)(MAX(0.0f, G_AbilityLevel(alias, 1)->data[1].number) * 1000.0f);
    ovl->income_time = now + MAX(1u, interval_ms);

    if (parent->resources == 0) {
        unit_die(mine, NULL);
        return;
    }
    index = (ovl->active_interval_index + 1) % capacity;
    ovl->active_interval_index = index;
    if (!hold || index >= hold->count) return;

    gold_per_interval = (int32_t)MAX(0.0f, G_AbilityLevel(alias, 1)->data[0].number);
    gold = MIN((int32_t)parent->resources, gold_per_interval);
    if (gold > 0) {
        parent->resources -= (uint32_t)gold;
        G_CreditResourceIncome(player, mine, PLAYERSTATE_RESOURCE_GOLD, gold);
    }
    if (parent->resources == 0 && mine->inuse && !M_IsDead(mine))
        unit_die(mine, NULL);
}

/* The ordinary unit ability scheduler owns mining, independent of its current order. */
BZ_ABILITY_PROC(CAbilityEntangledGoldMine) {
    if (msg != A_UPDATE) return false;
    entangled_mine_update(ent);
    return true;
}
