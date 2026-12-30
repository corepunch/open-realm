#include "s_skills.h"

float HARVEST_LUMBER_CAPACITY;
float HARVEST_GOLD_CAPACITY;
float HARVEST_TREE_DAMAGE;
float HARVEST_RANGE;
float HARVEST_COOLDOWN;
float HARVEST_SEARCH_RANGE;

typedef struct harvestLumberTuning_s {
    float tree_damage;
    float lumber_capacity;
    float range;
    float cooldown;
    float search_range;
} harvestLumberTuning_t;

/* Resolve the worker's authored harvest alias, including runtime-added aliases. */
static uint32_t harvest_actor_ability_alias(edict_t const *ent, uint32_t base_code) {
    char alias_name[5] = {0};

    if (!ent) return 0;
    if (ent->data.UnitAbilities && ent->data.UnitAbilities->abilList) {
        PARSE_LIST(ent->data.UnitAbilities->abilList, token, parse_segment) {
            uint32_t alias = 0;
            if (strlen(token) != 4 || !G_ActorHasSkill(ent, token)) continue;
            memcpy(&alias, token, 4);
            if (alias == base_code || G_AbilityCode(alias) == base_code) return alias;
        }
    }
    FOR_LOOP(i, (ent->unit_state ? ARRAY_COUNT(ent->unit_state->overrides.added) : 0)) {
        uint32_t const alias = ent->unit_state->overrides.added[i];
        if (!alias) continue;
        memcpy(alias_name, &alias, 4);
        alias_name[4] = '\0';
        if (G_ActorHasSkill(ent, alias_name) &&
            (alias == base_code || G_AbilityCode(alias) == base_code)) return alias;
    }
    return 0;
}

/* Prefer the lumber-only ability and otherwise use the shared Harvest ability. */
static uint32_t harvest_lumber_alias(edict_t const *ent) {
    uint32_t alias = harvest_actor_ability_alias(ent, MAKEFOURCC('A','h','r','l'));
    return alias ? alias : harvest_actor_ability_alias(ent, MAKEFOURCC('A','h','a','r'));
}

/* Confirm that the worker has authoritative lumber-harvest data with capacity. */
bool S_HarvestCanLumber(edict_t const *ent) {
    uint32_t const alias = harvest_lumber_alias(ent);
    AbilityData_t const *data;

    if (!alias || S_MilitiaIsActive(ent)) return false;
    data = G_AbilityData(alias);
    if (data->id == alias) return data->level[0].data[1].number > 0.0f;
    /* Ahar predates per-worker tuning; legacy order callers may only need its
     * authored presence because their harvesting profile is initialized later. */
    return G_AbilityCode(alias) == MAKEFOURCC('A','h','a','r');
}

/* Confirm that the worker has authoritative gold-harvest data with capacity. */
bool S_HarvestCanGold(edict_t const *ent) {
    uint32_t const alias = harvest_actor_ability_alias(ent, MAKEFOURCC('A','h','a','r'));
    AbilityData_t const *data;

    if (!alias || S_MilitiaIsActive(ent)) return false;
    data = G_AbilityData(alias);
    if (data->id == alias) return data->level[0].data[2].number > 0.0f;
    /* Ahar predates per-worker tuning; legacy order callers may only need its
     * authored presence because their harvesting profile is initialized later. */
    return G_AbilityCode(alias) == MAKEFOURCC('A','h','a','r');
}

/* Collect per-worker lumber tuning from the resolved ability instead of globals. */
static harvestLumberTuning_t harvest_lumber_tuning(edict_t const *ent) {
    harvestLumberTuning_t tuning = {
        .tree_damage = HARVEST_TREE_DAMAGE,
        .lumber_capacity = HARVEST_LUMBER_CAPACITY,
        .range = HARVEST_RANGE,
        .cooldown = HARVEST_COOLDOWN,
        .search_range = HARVEST_SEARCH_RANGE,
    };
    uint32_t const alias = harvest_lumber_alias(ent);
    AbilityData_t const *data;
    uint32_t base;

    if (!alias || !(data = G_AbilityData(alias)) || data->id != alias) return tuning;
    base = G_AbilityCode(alias);
    tuning.tree_damage = data->level[0].data[0].number;
    tuning.lumber_capacity = data->level[0].data[1].number;
    tuning.range = data->level[0].range;
    tuning.cooldown = data->level[0].dur;
    if (base == MAKEFOURCC('A','h','a','r'))
        tuning.search_range = data->level[0].area;
    else if (base == MAKEFOURCC('A','h','r','l'))
        tuning.search_range = FLT_MAX;
    return tuning;
}

void harvest_cooldown(edict_t *ent);
void harvest_swing(edict_t *ent);
void harvest_walkback(edict_t *ent);
void harvest_walk(edict_t *ent);

void harvest_start(edict_t *self, edict_t *target);
static void harvest_start_selected(edict_t *self, edict_t *target);
void harvest_gold_start(edict_t *self, edict_t *target);

static int harvest_path_debug_level(void) {
    cstring_t value;
    value = gi.CvarString("wc3_harvest_path_debug", "0");
    return value ? atoi(value) : 0;
}

#define HARVEST_PATH_LOG(LEVEL, ...) do { \
    if (harvest_path_debug_level() >= (LEVEL)) { \
        fprintf(stderr, "WC3_HARVEST_PATH " __VA_ARGS__); \
    } \
} while (0)

static uint32_t return_resources_mask(cstring_t ability) {
    static struct { cstring_t name; uint32_t mask; } const artn_aliases[] = {
        { "Argd", RETURN_RESOURCE_GOLD },
        { "Arlm", RETURN_RESOURCE_LUMBER },
        { "Argl", RETURN_RESOURCE_GOLD | RETURN_RESOURCE_LUMBER },
    };
    AbilityData_t const *data;
    uint32_t mask = 0;
    int i;

    /* Stock aliases map directly without a full AbilityData table. */
    for (i = 0; i < (int)(sizeof(artn_aliases) / sizeof(artn_aliases[0])); i++) {
        if (!strcmp(ability, artn_aliases[i].name))
            return artn_aliases[i].mask;
    }

    if (G_AbilityCodeName(ability) != MAKEFOURCC('A', 'r', 't', 'n'))
        return 0;

    data = G_AbilityDataName(ability);
    if (!data)
        return 0;
    if (data->level[0].data[0].number) mask |= RETURN_RESOURCE_GOLD;
    if (data->level[0].data[1].number) mask |= RETURN_RESOURCE_LUMBER;
    return mask;
}

bool S_UnitTypeReturnsGold(uint32_t unit_id) {
    UnitAbilities_t const *abilities = G_UnitAbil(unit_id);

    if (!abilities || !abilities->abilList) return false;
    PARSE_LIST(abilities->abilList, abil, parse_segment) {
        if (return_resources_mask(abil) & RETURN_RESOURCE_GOLD)
            return true;
    }
    return false;
}

bool S_CanReturnResourceAt(edict_t *unit, edict_t *building, returnResource_t resource) {
    cstring_t abilities;

    /* Unit data exposes Return Resources before construction completes, but
     * Warcraft keeps that capability unavailable until the structure is finished. */
    if (!unit || !building || !building->inuse || building->s.player != unit->s.player ||
        M_IsDead(building) || G_GetConstruction(building))
        return false;
    if (!building->data.UnitAbilities || !(abilities = building->data.UnitAbilities->abilList))
        return false;

    PARSE_LIST(abilities, abil, parse_segment) {
        if (return_resources_mask(abil) & resource)
            return true;
    }
    return false;
}

void S_SetCarriedResource(edict_t *unit, returnResource_t resource, uint32_t amount) {
    bool const was_carrying = unit && ((unit->harvest ? unit->harvest->gold : 0) > 0 || (unit->harvest ? unit->harvest->lumber : 0) > 0);
    bool is_carrying;

    if (!unit)
        return;

    /* A worker carries exactly one visible resource type.  Keep the gameplay
     * counters and renderer flags in one transition so stale lumber/gold tags
     * cannot survive a resource switch or completed deposit. */
    if (unit->harvest) { unit->harvest->gold = 0; unit->harvest->lumber = 0; }
    unit->s.renderfx &= ~(RF_HAS_GOLD | RF_HAS_LUMBER);

    if (amount && resource == RETURN_RESOURCE_GOLD) {
        G_InitHarvest(unit);
        unit->harvest->gold = amount;
        unit->s.renderfx |= RF_HAS_GOLD;
    } else if (amount && resource == RETURN_RESOURCE_LUMBER) {
        G_InitHarvest(unit);
        unit->harvest->lumber = amount;
        unit->s.renderfx |= RF_HAS_LUMBER;
    }

    if (!amount) G_FreeHarvest(unit);

    /* Warsmash exposes Harvest as one toggled ability: empty workers use the
     * normal Gather UI, while any positive carried amount uses the Un* Return
     * Resources UI.  Refresh only when that boolean presentation state flips. */
    is_carrying = (unit->harvest ? unit->harvest->gold : 0) > 0 || (unit->harvest ? unit->harvest->lumber : 0) > 0;
    if (was_carrying != is_carrying) {
        FOR_LOOP(i, game.max_clients) {
            gameClient_t *client = game.clients + i;
            if (G_IsEntitySelected(client, unit))
                G_InvalidateCommands(client);
        }
    }
}

edict_t *S_FindNearestResourceDropoff(edict_t *unit, returnResource_t resource) {
    edict_t *best = NULL;
    float best_dist = 0;

    /* TODO: use pathfinding distance; geometric distance misjudges across impassable terrain */
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *building = &globals.edicts[i];
        float dist;
        if (!S_CanReturnResourceAt(unit, building, resource))
            continue;
        dist = Vector2_distance(&unit->s.origin2, &building->s.origin2);
        if (!best || dist < best_dist) {
            best = building;
            best_dist = dist;
        }
    }
    return best;
}

static edict_t *find_another_tree_near(edict_t const *worker, vec2_t const *origin) {
    float min_dist = harvest_lumber_tuning(worker).search_range;
    edict_t *other = NULL;

    if (!origin)
        return NULL;

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *tree = globals.edicts + i;
        float dist;

        if (tree->targtype != TARG_TREE || M_IsDead(tree))
            continue;
        dist = Vector2_distance(origin, &tree->s.origin2);
        if (dist < min_dist) {
            other = tree;
            min_dist = dist;
        }
    }
    return other;
}

static edict_t *find_another_tree(edict_t *ent) {
    return ent ? find_another_tree_near(ent, &ent->s.origin2) : NULL;
}

/* Automatic harvest orders have no explicit target.  Retail resolves them
 * from the worker's current position, then continues through the ordinary
 * targeted Harvest state machine.  Keep target discovery here so JASS/order
 * dispatch does not need to know what counts as a live resource. */
static edict_t *harvest_find_nearest_resource(edict_t *worker, returnResource_t resource) {
    edict_t *best = NULL;
    float best_dist = 0.0f;

    if (!worker)
        return NULL;

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *target = globals.edicts + i;
        float dist;

        if (resource == RETURN_RESOURCE_GOLD) {
            if (!S_GoldMineCanHarvest(target))
                continue;
        } else if (resource == RETURN_RESOURCE_LUMBER) {
            if (!target->inuse || target->targtype != TARG_TREE || M_IsDead(target))
                continue;
        } else {
            return NULL;
        }

        dist = Vector2_distance(&worker->s.origin2, &target->s.origin2);
        if (!best || dist < best_dist) {
            best = target;
            best_dist = dist;
        }
    }
    return best;
}

/* Return routing needs a stable interaction-side endpoint rather than
 * the drop-off centre.  Restrict the search to the innermost collision-safe
 * pathing-cell ring so the closest candidate is the nearest edge of the Town
 * Hall/Lumber Mill from the worker's current side. */
static bool harvest_find_nearest_dropoff_approach(edict_t *ent, edict_t *dropoff,
                                                   vec2_t *out) {
    float const route_band = ent ?
        ent->collision + CM_PathCellWorldSize() * 1.41421356237f : 0.0f;

    if (!ent || !dropoff || !dropoff->pathtex || !out)
        return false;
    return CM_FindInnerApproachPointToFootprintForRadius(
        dropoff, &ent->s.origin2, route_band, ent->collision, out);
}

/* Retail WC3 continues lumber work when the explicitly clicked tree is alive
 * but cannot be reached.  Keep target selection in Harvest: routing reports
 * failure/exhaustion, then Harvest chooses a replacement tree.  Prefer a tree
 * already in chop range; otherwise require a static, collision-sized straight
 * route to a legal approach point that is itself within HARVEST_RANGE.  This
 * avoids full flow-field builds for every candidate while still rejecting the
 * buried interior trees that caused the original orbit. */
static bool tree_has_reachable_harvest_approach(edict_t *ent, edict_t *tree) {
    vec2_t approach;
    float const distance = Vector2_distance(&ent->s.origin2, &tree->s.origin2);
    float const range = harvest_lumber_tuning(ent).range;

    if (distance <= range)
        return true;
    return CM_FindDirectApproachPointForRadius(&ent->s.origin2, &tree->s.origin2,
                                               range, ent->collision, &approach);
}

static edict_t *find_reachable_replacement_tree(edict_t *ent, edict_t *exclude) {
    float min_dist = harvest_lumber_tuning(ent).search_range;
    edict_t *other = NULL;

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *tree = globals.edicts + i;
        float dist;
        bool reachable;

        if (tree == exclude || tree->targtype != TARG_TREE || M_IsDead(tree))
            continue;
        dist = Vector2_distance(&ent->s.origin2, &tree->s.origin2);
        if (dist >= min_dist)
            continue;
        reachable = tree_has_reachable_harvest_approach(ent, tree);
        HARVEST_PATH_LOG(2,
            "candidate worker=%d failed_target=%d candidate=%d distance=%.1f reachable=%d\n",
            ent->s.number, exclude ? exclude->s.number : -1, tree->s.number,
            dist, reachable);
        if (!reachable)
            continue;
        other = tree;
        min_dist = dist;
    }
    return other;
}

/* A worker that cannot get a chop position at its current tree (the group is
 * already crowded around it) is reassigned to a nearby tree instead of pushing
 * forever.  The nearest few trees are scored by distance plus a penalty per
 * worker already targeting them, so a whole blocked group spreads over adjacent
 * trees instead of all moving to the same neighbour.
 *
 * This is a *plan*, not a reachability proof: the candidate is validated with
 * the strict direct-approach check only later, in find_reachable_replacement_tree
 * (the fallback that runs when routing reports the target unreachable).  Requiring
 * a direct line here would reject valid neighbours from the wrong side of a
 * footprint — the direct-approach probe is angle-sensitive and cell-quantised. */
#define HARVEST_ADJACENT_TREE_CANDIDATES 16
#define HARVEST_CROWD_RETARGET_TICKS 20
#define HARVEST_TREE_WORKER_CAP 2   /* eager spread: at most this many workers per tree */

static edict_t *find_adjacent_harvest_tree(edict_t *ent, edict_t *exclude) {
    edict_t *candidates[HARVEST_ADJACENT_TREE_CANDIDATES];
    float distances[HARVEST_ADJACENT_TREE_CANDIDATES];
    int loads[HARVEST_ADJACENT_TREE_CANDIDATES] = { 0 };
    uint32_t count = 0;
    float const search_range = harvest_lumber_tuning(ent).search_range;
    float best_score = FLT_MAX;
    edict_t *best = NULL;

    /* Keep the nearest handful of live trees by distance. */
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *tree = globals.edicts + i;
        float const distance = Vector2_distance(&ent->s.origin2, &tree->s.origin2);
        uint32_t insert = 0;

        if (tree == exclude || tree->targtype != TARG_TREE || M_IsDead(tree))
            continue;
        if (distance >= search_range)
            continue;
        if (count == HARVEST_ADJACENT_TREE_CANDIDATES && distance >= distances[count - 1])
            continue;
        while (insert < count && distances[insert] <= distance) insert++;
        if (count < HARVEST_ADJACENT_TREE_CANDIDATES) count++;
        for (uint32_t k = count - 1; k > insert; k--) {
            candidates[k] = candidates[k - 1];
            distances[k] = distances[k - 1];
        }
        candidates[insert] = tree;
        distances[insert] = distance;
    }
    if (!count) return NULL;

    /* Count how many workers already target each candidate. */
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *worker = globals.edicts + i;
        if (!worker->inuse || M_IsDead(worker) || !worker->orders || !worker->orders->resource_goal)
            continue;
        FOR_LOOP(c, count)
            if (worker->orders->resource_goal == candidates[c]) { loads[c]++; break; }
    }

    for (uint32_t i = 0; i < count; i++) {
        float const score = distances[i] +
            (float)loads[i] * (MAX(ent->collision, 8.0f) * 8.0f + 64.0f);
        if (score < best_score) {
            best_score = score;
            best = candidates[i];
        }
    }
    return best;
}

/* Count live lumber workers already targeting 'target'.  A group ordered onto
 * one tree is spread up front instead of waiting for the crowd to build and
 * the reactive retarget to notice it. */
static int harvest_tree_worker_load(edict_t *target) {
    int load = 0;

    if (!target) return 0;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *worker = globals.edicts + i;
        if (!worker->inuse || M_IsDead(worker) || !worker->orders ||
            worker->orders->resource_goal != target)
            continue;
        load++;
    }
    return load;
}

static void harvest_route_failed(edict_t *ent, cstring_t reason) {
    edict_t *failed = ent->goalentity;
    edict_t *other = find_reachable_replacement_tree(ent, failed);

    if (other) {
        HARVEST_PATH_LOG(1,
            "fallback worker=%d old_target=%d new_target=%d reason=%s worker_pos=(%.1f,%.1f)\n",
            ent->s.number, failed ? failed->s.number : -1, other->s.number, reason,
            ent->s.origin2.x, ent->s.origin2.y);
        harvest_start(ent, other);
        return;
    }

    HARVEST_PATH_LOG(1,
        "stop worker=%d target=%d reason=%s no_reachable_tree=1 worker_pos=(%.1f,%.1f)\n",
        ent->s.number, failed ? failed->s.number : -1, reason,
        ent->s.origin2.x, ent->s.origin2.y);
    ent->stand(ent);
}

static void look_for_another_tree(edict_t *ent) {
    edict_t *other = find_another_tree(ent);
    if (other) {
        harvest_start(ent, other);
    } else {
        ent->stand(ent);
    }
}

static int32_t skill_index(uint32_t const *skills, uint32_t count, uint32_t code) {
    FOR_LOOP(i, count) if (skills[i] == code) return i;
    return -1;
}

static bool skill_add(uint32_t *skills, uint32_t *count, uint32_t code) {
    if (*count >= MAX_ABILITIES) {
        fprintf(stderr, "WC3: unit ability list full while adding %08x\n", code); return false;
    }
    skills[(*count)++] = code; return true;
}

static void skill_remove(uint32_t *skills, uint32_t *count, uint32_t index) {
    memmove(skills + index, skills + index + 1, (--*count - index) * sizeof(*skills));
}

static bool actor_has_skill(edict_t const *ent, uint32_t code) {
    cstring_t abilities;
    if (!ent || !code) return false;
    if (ent->unit_state && skill_index(ent->unit_state->overrides.removed, ARRAY_COUNT(ent->unit_state->overrides.removed), code) >= 0) return false;
    if (ent->unit_state && skill_index(ent->unit_state->overrides.added, ARRAY_COUNT(ent->unit_state->overrides.added), code) >= 0) return true;
    if (!ent->data.UnitAbilities) return false;
    abilities = ent->data.UnitAbilities->abilList;
    if (abilities) {
        PARSE_LIST(abilities, abil, parse_segment) {
            uint32_t static_code = 0;
            if (strlen(abil) == 4) memcpy(&static_code, abil, sizeof(static_code));
            if (static_code == code) return true;
        }
    }
    return false;
}

bool G_ActorHasSkill(edict_t const *ent, cstring_t id) {
    uint32_t code = 0;
    if (!id || strlen(id) != 4) return false;
    memcpy(&code, id, sizeof(code));
    return actor_has_skill(ent, code);
}

static edict_t *wisp_find_nearest_tree(edict_t *worker, edict_t const *origin);

static bool harvest_auto_start(edict_t *self, returnResource_t resource) {
    edict_t *target;

    /* Undead campaign setup uses the same targetless order for Acolytes;
     * their Aaha behavior mines a Haunted Mine rather than an Agld mine. */
    if (self && resource == RETURN_RESOURCE_GOLD && G_ActorHasSkill(self, "Aaha"))
        return S_AcolyteHarvestAutoStart(self);

    /* NightElf campaign scripts use the shared autoharvestgold order for
     * Wisps too. Their gold work is cargo boarding, not Ahar mining. */
    if (self && resource == RETURN_RESOURCE_GOLD && G_ActorHasSkill(self, "Awha"))
        return S_CargoOrderNearestEntangledMine(self);

    /* Wisp lumber uses Awha's direct periodic harvesting state, not the
     * worker chop-and-return loop backed by Ahrl/Ahar. */
    if (self && resource == RETURN_RESOURCE_LUMBER && G_ActorHasSkill(self, "Awha")) {
        if (!S_WispHarvestCanLumber(self)) return false;
        target = wisp_find_nearest_tree(self, self);
        if (!target) return false;
        wisp_harvest_start(self, target);
        return true;
    }

    /* These are worker-internal immediate orders, not substitutes for giving
     * Harvest to arbitrary units. Ahrl is lumber-only while Ahar can harvest
     * both resources, matching Warsmash's shared CAbilityHarvest behavior. */
    if (!self || (self->aiflags & AI_IMMOBILE)) return false;
    if (resource == RETURN_RESOURCE_GOLD && !S_HarvestCanGold(self)) return false;
    if (resource == RETURN_RESOURCE_LUMBER && !S_HarvestCanLumber(self)) return false;

    target = harvest_find_nearest_resource(self, resource);
    if (!target)
        return false;

    if (resource == RETURN_RESOURCE_GOLD)
        return harvest_gold_order(self, target);
    if (resource == RETURN_RESOURCE_LUMBER) {
        harvest_start(self, target);
        return true;
    }
    return false;
}

bool harvest_auto_start_gold(edict_t *self) {
    return harvest_auto_start(self, RETURN_RESOURCE_GOLD);
}

bool harvest_auto_start_lumber(edict_t *self) {
    return harvest_auto_start(self, RETURN_RESOURCE_LUMBER);
}

static bool is_spell_book(uint32_t code) {
    return G_AbilityCode(code) == MAKEFOURCC('A','s','p','b');
}

/* Read a spell book's raw child IDs from the active object data. The
 * ability dispatchers already walk overrides.added, so an inherited passive
 * follows the same path as its directly-added counterpart. */
static void append_book_children(edict_t *ent, uint32_t parent, edictAbilities_s const *old) {
    edictAbilities_s *skills = &ent->unit_state->overrides;
    abilityLevel_t const *row;
    if (!is_spell_book(parent)) return;
    row = G_AbilityLevel(parent, G_UnitAbilityLevel(ent, parent));
    if (!row->dataAList) return;
    PARSE_LIST(row->dataAList, token, parse_segment) {
        uint32_t child;
        int32_t prev;
        if (strlen(token) != 4) continue;
        memcpy(&child, token, 4);
        if (actor_has_skill(ent, child) || skill_index(skills->removed, skills->removed_count, child) >= 0 ||
            G_AbilityData(child)->id != child) continue;
        if (!skill_add(skills->added, &skills->added_count, child)) return;
        prev = skill_index(old->added, old->added_count, child);
        skills->from_book[skills->added_count - 1] = 1;
        skills->added_level[skills->added_count - 1] = prev >= 0 ? MAX(1u, old->added_level[prev]) : 1;
    }
}

/* Recompute reachability from direct sources, not from old children. This
 * preserves shared grants and their ranks and also terminates on cyclic
 * data: a given rawcode is appended at most once. */
void G_RefreshSpellBooks(edict_t *ent) {
    edictAbilities_s *skills, old;
    cstring_t list;
    if (!ent || !ent->unit_state) return;
    skills = &ent->unit_state->overrides;
    list = ent->data.UnitAbilities ? ent->data.UnitAbilities->abilList : NULL;
    if (!list && !skills->added_count) return;
    old = *skills;
    skills->added_count = 0;
    memset(skills->added_level, 0, sizeof(skills->added_level));
    memset(skills->from_book, 0, sizeof(skills->from_book));
    FOR_LOOP(i, old.added_count) {
        if (old.from_book[i]) continue;
        skills->added_level[skills->added_count] = old.added_level[i];
        skills->added[skills->added_count++] = old.added[i];
    }
    if (list) {
        PARSE_LIST(list, token, parse_segment) {
            uint32_t code;
            if (strlen(token) != 4) continue;
            memcpy(&code, token, 4);
            if (actor_has_skill(ent, code)) append_book_children(ent, code, &old);
        }
    }
    /* The work list grows as nested books are discovered. */
    for (uint32_t i = 0; i < skills->added_count; i++)
        append_book_children(ent, skills->added[i], &old);
    FOR_LOOP(i, old.added_count) {
        if (!old.from_book[i] || actor_has_skill(ent, old.added[i])) continue;
        uint32_t const rank = MAX(1u, old.added_level[i]);
        S_AdjustGrantedCombatBonus(ent, old.added[i], rank, 1);
        S_DisableGrantedAbility(ent, old.added[i], rank);
    }
    FOR_LOOP(i, skills->added_count)
        if (skills->from_book[i] && skill_index(old.added, old.added_count, skills->added[i]) < 0)
            S_EnableAbility(ent, skills->added[i]);
    S_AuraProviderOwnershipChanged(ent);
}

bool G_ActorAddSkill(edict_t *ent, uint32_t code) {
    int32_t index;
    if (!ent || !code || actor_has_skill(ent, code)) return false;
    G_InitUnitState(ent);
    index = skill_index(ent->unit_state->overrides.removed, ARRAY_COUNT(ent->unit_state->overrides.removed), code);
    if (index >= 0) skill_remove(ent->unit_state->overrides.removed, &ARRAY_COUNT(ent->unit_state->overrides.removed), index);
    else {
        if (G_AbilityData(code)->id != code) return false;
        if (!skill_add(ent->unit_state->overrides.added, &ARRAY_COUNT(ent->unit_state->overrides.added), code)) return false;
        edictAbilities_s *skills = &ent->unit_state->overrides;
        skills->from_book[skills->added_count - 1] = 0;
        skills->added_level[skills->added_count - 1] = 1;
    }
    if (is_spell_book(code)) G_RefreshSpellBooks(ent);
    if (code == MAKEFOURCC('A', 'h', 'a', 'r')) G_InvalidateUnitShortcutsForUnit(ent);
    S_EnableAbility(ent, code);
    S_AuraProviderOwnershipChanged(ent);
    { gameClient_t *client = G_GetPlayerClientByNumber(ent->s.player); if (client) G_InvalidateCommands(client); }
    return true;
}

bool G_ActorRemoveSkill(edict_t *ent, uint32_t code) {
    int32_t index;
    uint32_t rank = 1;
    if (!ent || !code || !actor_has_skill(ent, code)) return false;
    G_InitUnitState(ent);
    index = skill_index(ent->unit_state->overrides.added, ARRAY_COUNT(ent->unit_state->overrides.added), code);
    if (index < 0 && ARRAY_COUNT(ent->unit_state->overrides.removed) >= MAX_ABILITIES) return false;
    /* Invalidate while Ahar is still present; the shortcut invalidation hook
     * deliberately ignores ordinary non-worker units for low CPU overhead. */
    if (code == MAKEFOURCC('A', 'h', 'a', 'r')) G_InvalidateUnitShortcutsForUnit(ent);
    if (index >= 0) {
        edictAbilities_s *skills = &ent->unit_state->overrides;
        /* The generic disable notification runs after the slot is erased. */
        rank = MAX(1u, skills->added_level[index]);
        S_AdjustGrantedCombatBonus(ent, code, rank, 1);
        skill_remove(skills->added, &skills->added_count, index);
        memmove(skills->added_level + index, skills->added_level + index + 1,
                (skills->added_count - index) * sizeof(*skills->added_level));
        memmove(skills->from_book + index, skills->from_book + index + 1,
                (skills->added_count - index) * sizeof(*skills->from_book));
        skills->added_level[skills->added_count] = 0;
        skills->from_book[skills->added_count] = 0;
    } else if (!skill_add(ent->unit_state->overrides.removed, &ARRAY_COUNT(ent->unit_state->overrides.removed), code)) return false;
    index = skill_index(ent->unit_state->overrides.permanent, ARRAY_COUNT(ent->unit_state->overrides.permanent), code);
    if (index >= 0) skill_remove(ent->unit_state->overrides.permanent, &ARRAY_COUNT(ent->unit_state->overrides.permanent), index);
    S_DisableGrantedAbility(ent, code, rank);
    if (is_spell_book(code)) G_RefreshSpellBooks(ent);
    S_AuraProviderOwnershipChanged(ent);
    { gameClient_t *client = G_GetPlayerClientByNumber(ent->s.player); if (client) G_InvalidateCommands(client); }
    return true;
}

bool G_ActorSetSkillPermanent(edict_t *ent, uint32_t code, bool permanent) {
    int32_t index;
    if (!actor_has_skill(ent, code)) return false;
    G_InitUnitState(ent);
    index = skill_index(ent->unit_state->overrides.permanent, ARRAY_COUNT(ent->unit_state->overrides.permanent), code);
    if (permanent && index < 0 && !skill_add(ent->unit_state->overrides.permanent, &ARRAY_COUNT(ent->unit_state->overrides.permanent), code)) return false;
    else if (!permanent && index >= 0) skill_remove(ent->unit_state->overrides.permanent, &ARRAY_COUNT(ent->unit_state->overrides.permanent), index);
    return true;
}

bool G_ActorSkillPermanent(edict_t *ent, uint32_t code) {
    return ent && ent->unit_state && skill_index(ent->unit_state->overrides.permanent, ARRAY_COUNT(ent->unit_state->overrides.permanent), code) >= 0;
}

void G_FreeActorSkills(edict_t *ent) {
    if (ent && ent->unit_state) {
        memset(&ent->unit_state->overrides, 0, sizeof(ent->unit_state->overrides));
        S_AuraProviderOwnershipChanged(ent);
    }
}

/* Nearest legal point inside chop range on the worker's own side of the tree.
 * A field is rooted at the tree centre, which is inside the authored footprint,
 * so its adjusted goal is one grid corner shared by every worker in a group.
 * Continuous near-side targets instead spread the group around the accessible
 * edge: each worker's own bearing already separates the targets, proactive
 * per-tree caps (HARVEST_TREE_WORKER_CAP) spread a group over neighbours, and
 * the crowd queue/pass policy handles same-side workers. */
static bool harvest_near_side_approach(edict_t *ent, edict_t *tree, float range, vec2_t *out) {
    uint8_t const flags = M_UnitStaticPathingFlags(ent);
    vec2_t const offset = Vector2_sub(&ent->s.origin2, &tree->s.origin2);
    float const len = Vector2_len(&offset);
    float const radius = MAX(1.0f, range - MAX(2.0f, ent->collision * 0.5f));
    float const base = len > 0.001f ? atan2f(offset.y, offset.x) : 0.0f;
    vec2_t const point = Vector2_mad(&tree->s.origin2, radius,
                                     &MAKE(vec2_t, cosf(base), sinf(base)));

    if (!out) return false;
    if (!CM_PointIsPathableForRadiusFlags(&point, ent->collision, flags)) return false;
    if (!CM_LineIsPathableForRadiusFlags(&ent->s.origin2, &point, ent->collision, flags)) return false;
    *out = point;
    return true;
}

static void ai_walktree(edict_t *ent) {
    float const distance = M_DistanceToGoal(ent);
    float const range = harvest_lumber_tuning(ent).range;

    if (!ent->goalentity || M_IsDead(ent->goalentity)) {
        HARVEST_PATH_LOG(1, "invalid worker=%d target=%d reason=dead_or_missing\n",
                         ent->s.number, ent->goalentity ? ent->goalentity->s.number : -1);
        look_for_another_tree(ent);
    } else if (distance > range) {
        /* Warsmash keeps live-unit collision enabled for destructable harvest
         * movement.  Keep that collision contract, but use the worker crowd
         * policy so several Peasants converging on one tree do not repeatedly
         * choose competing generic slide sides.  Same-stream workers queue
         * briefly, then take the deterministic bounded pass if the worker in
         * front has stopped inside chop range. */
        vec2_t approach;
        vec2_t const before = ent->s.origin2;
        if (harvest_near_side_approach(ent, ent->goalentity, range, &approach) ||
            (CM_FindDirectApproachPointForRadius(&ent->s.origin2, &ent->goalentity->s.origin2,
                                                 range, ent->collision, &approach))) {
            unit_changeangle_towards_point_worker(ent, &approach);
        } else {
            unit_changeangle_for_radius_worker(ent, ent->collision);
        }
        if (ent->movement->flow_goal_reached) {
            harvest_route_failed(ent, "route_goal_out_of_range");
            return;
        }
        if (ent->movement->flow_unreachable) {
            harvest_route_failed(ent, "route_unreachable");
            return;
        }
        unit_moveindirection(ent);
        /* A worker that cannot take a step is waiting behind the crowd (or for
         * a route).  Hold the stand pose instead of marching in place; the next
         * tick retries the queue/pass policy and switches back to Walk as soon
         * as a step is accepted.  If the crowd does not clear, or the worker
         * only mills sideways without getting closer to the tree, reassign it
         * to an adjacent tree instead of leaving it queued forever. */
        {
            float const moved = Vector2_distance(&ent->s.origin2, &before);
            float const progress = MAX(1.0f, unit_movedistance(ent) * 0.1f);
            if (moved <= 0.01f && !G_AnimationHasPrimary(ent->animation, "stand"))
                unit_setanimation(ent, "stand");
            if (ent->movement->last_distance < 0.0f ||
                distance < ent->movement->last_distance - progress) {
                ent->movement->last_distance = distance;
                ent->movement->blocked_frames = 0;
            } else if (++ent->movement->blocked_frames >= HARVEST_CROWD_RETARGET_TICKS &&
                       ent->movement->blocked_frames % HARVEST_CROWD_RETARGET_TICKS == 0 &&
                       distance <= range * 1.5f) {
                /* Keep the stalled watermark if no alternative exists, so the
                 * worker waits instead of restarting its oscillation. */
                edict_t *other = find_adjacent_harvest_tree(ent, ent->goalentity);
                if (other) {
                    HARVEST_PATH_LOG(1,
                        "crowd-retarget worker=%d old=%d new=%d pos=(%.1f,%.1f)\n",
                        ent->s.number, ent->goalentity ? ent->goalentity->s.number : -1,
                        other->s.number, ent->s.origin2.x, ent->s.origin2.y);
                    harvest_start_selected(ent, other);
                    return;
                }
            }
        }
    } else {
        HARVEST_PATH_LOG(1,
            "reached worker=%d target=%d distance=%.1f range=%.1f\n",
            ent->s.number, ent->goalentity->s.number, distance, range);
        G_PublishMessage(ent, GAME_MSG_HARVEST_START_CHOP, ent->goalentity);
        harvest_swing(ent);
    }
}

/* Internal resource phases never overtake an accepted user successor.
 * Invalid/recycled queued targets are discarded by the existing FIFO owner. */
/* A resource target belongs to its original edict incarnation, not merely
 * its recyclable slot. A zero serial covers older direct map/fixture code
 * which set resource_goal without going through the normal Harvest order. */
void S_HarvestRememberGoal(edict_t *worker, edict_t *target) {
    if (!worker || !worker->orders) return;
    worker->orders->resource_goal = target;
    worker->orders->resource_goal_spawn_time = target ? target->spawn_time : 0;
}

bool S_HarvestRememberedGoalValid(edict_t const *worker, edict_t const *target) {
    return worker && worker->orders && target && target->inuse &&
        (!worker->orders->resource_goal_spawn_time ||
         worker->orders->resource_goal_spawn_time == target->spawn_time);
}

bool S_HarvestYieldQueuedOrder(edict_t *worker) {
    return worker && G_UnitQueuedOrderCount(worker) &&
        G_UnitStartNextQueuedOrder(worker);
}

static void harvest_finish_lumber_deposit(edict_t *ent) {
    edict_t *dropoff = ent->goalentity;
    edict_t *tree;
    player_t *player;
    uint32_t const owner_spawn = ent->spawn_time;
    umove_t const *const return_move = ent->currentmove;

    G_PublishMessage(ent, GAME_MSG_HARVEST_DEPOSIT_LUMBER, dropoff);
    if (!ent->inuse || ent->spawn_time != owner_spawn) return;
    player = G_GetPlayerByNumber(ent->s.player);
    if (player) {
        G_CreditResourceIncome(player, ent, PLAYERSTATE_RESOURCE_LUMBER,
                               (int32_t)(ent->harvest ? ent->harvest->lumber : 0));
    }
    if (!ent->inuse || ent->spawn_time != owner_spawn) return;
    S_SetCarriedResource(ent, RETURN_RESOURCE_LUMBER, 0);
    if (ent->currentmove != return_move) return;
    /* Clear the one-shot intent before a queued successor begins; otherwise a
     * later automatic deposit from that successor could inherit it. */
    bool const one_shot = ent->orders->resource_return_explicit;
    ent->orders->resource_return_explicit = false;
    if (S_HarvestYieldQueuedOrder(ent)) return;
    if (one_shot) {
        ent->stand(ent);
        return;
    }

    /* Resolve the next live tree at the deposit boundary.  Resuming with the
     * felled tree left it as the worker's active goal for another tick. */
    tree = ent->orders->resource_goal;
    if (tree && !S_HarvestRememberedGoalValid(ent, tree))
        tree = NULL; /* recycled slot: never use its current coordinates */
    else if (tree && M_IsDead(tree))
        tree = find_another_tree_near(ent, &tree->s.origin2);
    else if (!tree)
        tree = find_another_tree(ent);
    S_HarvestRememberGoal(ent, tree);
    ent->goalentity = tree;
    if (tree) {
        G_PublishMessage(ent, GAME_MSG_HARVEST_RESUME_LUMBER, tree);
        if (!ent->inuse || ent->spawn_time != owner_spawn || ent->currentmove != return_move)
            return;
        move_reset_progress(ent);
        harvest_walk(ent);
    } else {
        ent->stand(ent);
    }
}

static void ai_harvest_walkback(edict_t *ent) {
    if (!S_CanReturnResourceAt(ent, ent->goalentity, RETURN_RESOURCE_LUMBER)) {
        edict_t *dropoff = S_FindNearestResourceDropoff(ent, RETURN_RESOURCE_LUMBER);
        if (!dropoff) {
            ent->stand(ent);
            return;
        }
        G_PublishMessage(ent, GAME_MSG_HARVEST_RETURN_LUMBER, dropoff);
        ent->goalentity = dropoff;
        move_reset_progress(ent);
    }

    float const dist = M_DistanceToGoal(ent);
    float const contact = ent->collision + ent->goalentity->collision;
    float const step = unit_movedistance(ent);
    float const footprint_dist = CM_DistanceToPathingFootprint(
        ent->goalentity, &ent->s.origin2);
    bool const footprint_deposit = footprint_dist < FLT_MAX &&
                                   footprint_dist <= ent->collision + step;
    bool const circle_deposit = dist <= contact + step;

    /* Match gold return: authored building pathing is the authoritative
     * physical boundary when it exists.  A Lumber Mill/Town Hall can block the
     * worker before its scalar collision circle reaches contact, so complete
     * the deposit when one legal step reaches either the footprint or the
     * collision fallback. */
    if (footprint_deposit || circle_deposit) {
        harvest_finish_lumber_deposit(ent);
    } else {
        vec2_t approach;

        /* Return Resources owns a building interaction, not movement to its
         * centre. Pick the innermost collision-safe ring and the worker's
         * current side so lumber uses the nearest Town Hall/Lumber Mill edge. */
        if (harvest_find_nearest_dropoff_approach(
                ent, ent->goalentity, &approach)) {
            if (unit_snap_to_point_ignore_units(ent, &approach)) {
                harvest_finish_lumber_deposit(ent);
                return;
            }
            if (unit_changeangle_towards_point_ignore_units(ent, &approach)) {
                unit_moveindirection_ignore_units(ent);
                return;
            }
        }

        unit_changeangle_interaction_ignore_units(ent);
        unit_moveindirection_ignore_units(ent);
    }
}

static void ai_chop(edict_t *ent) {
    edict_t *tree = ent->orders->resource_goal;
    harvestLumberTuning_t const tuning = harvest_lumber_tuning(ent);
    bool const valid_hit = tree && G_IsDestructable(tree) && !M_IsDead(tree) &&
                           !G_UnitHasFlag(tree, UNIT_FLAG_INVULNERABLE) && tuning.tree_damage > 0.0f;
    bool felled = false;

    G_PublishMessage(ent, GAME_MSG_HARVEST_CHOP, tree);
    if (valid_hit) {
        if (ent->data.UnitData && WC3_RaceFromString(ent->data.UnitData->race) == RACE_UNDEAD)
            G_BlightMarkDestructable(tree);
        float const carried = MIN((float)(ent->harvest ? ent->harvest->lumber : 0) + tuning.tree_damage,
                                  tuning.lumber_capacity);

        felled = G_DestructableApplyDamage(tree, ent, tuning.tree_damage);
        if (carried > (ent->harvest ? ent->harvest->lumber : 0))
            S_SetCarriedResource(ent, RETURN_RESOURCE_LUMBER, (uint32_t)carried);
    }
    /* Tree-fall supersedes chop: play one-shot world sound for all clients. */
    if (felled && g_numTreeFallSounds) {
        G_PublishMessage(ent, GAME_MSG_HARVEST_TREE_FELLED, tree);
        G_PlaySound(NULL, ent, CHAN_BODY, g_treeFallSounds[rand() % g_numTreeFallSounds], 1.0f, 1.0f, 0.0f);
    } else if (ent->sound && ent->sound->num_chop) {
        int sound = ent->sound->chop[rand() % ent->sound->num_chop];
        G_PlaySound(NULL, ent, CHAN_WEAPON, sound, G_SoundIndexVolume(sound), 1.0f, 0.0f);
    }
}

static void ai_swing(edict_t *ent) {
    unit_runwait(ent, ai_chop);
}

static void ai_cooldown(edict_t *ent) {
    unit_runwait(ent, harvest_swing);
}

static umove_t harvest_move_walk = { "walk", ai_walktree, NULL, CAbilityHarvest, .travel = true };
static umove_t harvest_move_walkback = { "walk", ai_harvest_walkback, NULL, CAbilityHarvest, .travel = true };
static umove_t harvest_move_swing = { "attack", ai_swing, harvest_cooldown, CAbilityHarvest };
static umove_t harvest_move_cooldown = { "stand ready", ai_cooldown, NULL, CAbilityHarvest };

void harvest_cooldown(edict_t *ent) {
    harvestLumberTuning_t const tuning = harvest_lumber_tuning(ent);

    if ((ent->harvest ? ent->harvest->lumber : 0) >= tuning.lumber_capacity) {
        if (S_HarvestYieldQueuedOrder(ent)) return;
        harvest_walkback(ent);
    } else if (M_IsDead(ent->goalentity)) {
        look_for_another_tree(ent);
    } else {
        unit_setmove(ent, &harvest_move_cooldown);
        ent->wait = tuning.cooldown;
    }
}

void harvest_walk(edict_t *ent) {
    unit_setmove(ent, &harvest_move_walk);
}

void harvest_swing(edict_t *ent) {
    unit_setmove(ent, &harvest_move_swing);
    ent->wait = ent->data.UnitWeapons->attack1.damagePoint;
}

bool harvest_lumber_return_to(edict_t *ent, edict_t *dropoff) {
    if (!ent || !dropoff || !(ent->harvest ? ent->harvest->lumber : 0) ||
        !S_CanReturnResourceAt(ent, dropoff, RETURN_RESOURCE_LUMBER)) {
        return false;
    }

    G_PublishMessage(ent, GAME_MSG_HARVEST_RETURN_LUMBER, dropoff);
    ent->goalentity = dropoff;
    move_reset_progress(ent);
    unit_setmove(ent, &harvest_move_walkback);
    return true;
}

void harvest_walkback(edict_t *ent) {
    edict_t *dropoff = S_FindNearestResourceDropoff(ent, RETURN_RESOURCE_LUMBER);
    if (!harvest_lumber_return_to(ent, dropoff))
        ent->stand(ent);
}

void CMD_Harvest(edict_t *ent);

void harvest_start(edict_t *self, edict_t *target) {
    if (!self || S_MilitiaIsActive(self)) return;
    /* Plan ahead instead of waiting for the crowd: if the clicked tree already
     * has enough workers, this worker goes straight to a nearby tree. */
    if (target && target->targtype == TARG_TREE && !M_IsDead(target) &&
        harvest_tree_worker_load(target) >= HARVEST_TREE_WORKER_CAP) {
        edict_t *other = find_adjacent_harvest_tree(self, target);
        if (other) target = other;
    }
    harvest_start_selected(self, target);
}

/* A crowd replacement is already selected; do not apply eager spreading a
 * second time or it can immediately choose the failed tree again. */
static void harvest_start_selected(edict_t *self, edict_t *target) {
    harvestLumberTuning_t const tuning = harvest_lumber_tuning(self);
    S_HarvestRememberGoal(self, target);
    self->orders->resource_return_explicit = false;
    if ((self->harvest ? self->harvest->lumber : 0) >= tuning.lumber_capacity && (self->harvest ? self->harvest->lumber : 0) > 0) {
        harvest_walkback(self);
        return;
    }
    self->goalentity = target;
    move_reset_progress(self);
    HARVEST_PATH_LOG(1,
        "start worker=%d target=%d worker_pos=(%.1f,%.1f) target_pos=(%.1f,%.1f)\n",
        self->s.number, target ? target->s.number : -1,
        self->s.origin2.x, self->s.origin2.y,
        target ? target->s.origin2.x : 0.0f,
        target ? target->s.origin2.y : 0.0f);
    G_PublishMessage(self, GAME_MSG_HARVEST_MOVE_LUMBER, target);
    harvest_walk(self);
}

/* ---- Wisp harvest: reserve one tree and credit periodic lumber directly --- */
typedef struct wispHarvestTuning_s {
    float lumber_per_interval;
    float art_attachment_height;
    float search_range;
    float interval;
} wispHarvestTuning_t;

static umove_t wisp_harvest_mine;
static umove_t wisp_harvest_walk;

static uint32_t wisp_harvest_alias(edict_t const * ent) {
    return harvest_actor_ability_alias(ent, MAKEFOURCC('A','w','h','a'));
}

static void wisp_harvest_warn_invalid_data(uint32_t alias) {
    static uint32_t warned[256];
    static uint32_t warned_count;
    char name[5] = {0};
    if (!alias) return;
    FOR_LOOP(i, warned_count) if (warned[i] == alias) return;
    if (warned_count < sizeof(warned) / sizeof(warned[0])) warned[warned_count++] = alias;
    memcpy(name, &alias, 4);
    fprintf(stderr, "WC3 AbilityData: missing or invalid %s DataA/Rng/Dur for Wisp harvest\n", name);
}

bool S_WispHarvestCanLumber(edict_t const * ent) {
    uint32_t const alias = wisp_harvest_alias(ent);
    AbilityData_t const *data;
    if (!alias) return false;
    data = G_AbilityData(alias);
    if (data && data->id == alias && data->level[0].data[0].number > 0.0f &&
        data->level[0].range > 0.0f && data->level[0].dur > 0.0f) return true;
    wisp_harvest_warn_invalid_data(alias);
    return false;
}

static wispHarvestTuning_t wisp_harvest_tuning(edict_t const * ent) {
    wispHarvestTuning_t tuning = {
        .lumber_per_interval = 0.0f,
        .art_attachment_height = 0.0f,
        .search_range = 0.0f,
        .interval = 0.0f,
    };
    uint32_t const alias = wisp_harvest_alias(ent);
    AbilityData_t const *data;

    if (!alias || !(data = G_AbilityData(alias)) || data->id != alias)
        return tuning;
    tuning.lumber_per_interval = data->level[0].data[0].number; /* DataA */
    tuning.art_attachment_height = data->level[0].data[2].number;         /* DataC */
    tuning.search_range = data->level[0].range;                           /* Rng */
    tuning.interval = data->level[0].dur;                                 /* Duration */
    return tuning;
}

/* Wisp TargetArt is a persistent render component attached to the harvested
 * tree.  Tag it with the worker+ability so order replacement can retire it
 * without adding a serialized pointer to edict_t. */
static bool wisp_harvest_effect_matches(edict_t const * effect, edict_t const * worker) {
    uint32_t const base = MAKEFOURCC('A','w','h','a');
    return effect && effect->inuse && effect->owner == worker && effect->summon_ability &&
           (effect->summon_ability == base || G_AbilityCode(effect->summon_ability) == base) &&
           (effect->s.flags & EF_NOT_SELECTABLE);
}

void S_WispHarvestRelease(edict_t * worker) {
    if (!worker) return;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t * effect = globals.edicts + i;
        if (!wisp_harvest_effect_matches(effect, worker)) continue;
        /* Death art can outlive its owner, so sever serialized references before
         * the Wisp/tree edict slots can be reused. */
        effect->owner = NULL;
        effect->summon_ability = 0;
        G_DestroyEffect(effect);
    }
}

static edict_t *wisp_harvest_attached_tree(edict_t const *worker) {
    if (!worker) return NULL;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *effect = globals.edicts + i;
        if (wisp_harvest_effect_matches(effect, worker) && effect->goalentity &&
            effect->goalentity->inuse && effect->goalentity->targtype == TARG_TREE &&
            effect->damage == effect->goalentity->spawn_time)
            return effect->goalentity;
    }
    return NULL;
}

static void wisp_harvest_ensure_effect(edict_t * worker, edict_t * tree) {
    uint32_t const alias = wisp_harvest_alias(worker);
    wispHarvestTuning_t const tuning = wisp_harvest_tuning(worker);

    if (!worker || !tree || !alias) return;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t * effect = globals.edicts + i;
        if (!wisp_harvest_effect_matches(effect, worker)) continue;
        if (effect->goalentity == tree && effect->damage == tree->spawn_time) {
            effect->wait = tuning.art_attachment_height;
            return;
        }
        effect->owner = NULL;
        effect->summon_ability = 0;
        G_DestroyEffect(effect);
    }

    edict_t * effect = G_SpawnOwnedAbilityEffectTarget(worker, alias, WC3_EFFECT_TARGET, 0, tree, NULL);
    if (!effect) return;
    effect->summon_ability = alias;
    effect->damage = tree->spawn_time;
    effect->wait = tuning.art_attachment_height;
    effect->s.origin.z += tuning.art_attachment_height;
    /* Warsmash starts Awha EffectSoundLooped with the tree attachment and
     * stops it when harvesting ends.  The persistent effect entity already
     * owns exactly that lifetime, so its ordinary looping-sound field gives
     * us the same cleanup semantics without a Wisp-specific audio handle. */
    effect->s.sound = (uint16_t)G_AbilityEffectSoundIndex(alias, true);
    gi.LinkEntity(effect);
}

/* Warsmash tags a tree only while a Wisp is attached to it.  Derive that
 * ownership from the active harvest state instead of adding another persistent
 * edict pointer: a saved/restored Wisp already preserves currentmove+goalentity. */
static bool wisp_tree_owned(edict_t const * tree, edict_t const * except) {
    if (!tree) return false;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t const * other = globals.edicts + i;
        if (other == except || !other->inuse || M_IsDead(other)) continue;
        if (other->currentmove == &wisp_harvest_mine && other->goalentity == tree)
            return true;
    }
    return false;
}

static edict_t * wisp_find_nearest_tree(edict_t * worker, edict_t const * origin) {
    wispHarvestTuning_t const tuning = wisp_harvest_tuning(worker);
    uint64_t owned_trees[(MAX_ENTITIES + 63u) / 64u] = {0};
    edict_t * best = NULL;
    float best_distance = tuning.search_range;

    if (!worker || !origin || !S_WispHarvestCanLumber(worker)) return NULL;
    /* Build the active-tree ownership set once. Calling wisp_tree_owned from
     * the candidate loop rescanned every edict for every tree, making this
     * target acquisition O(trees * edicts) on large campaign maps. */
    FOR_LOOP(i, globals.num_edicts) {
        edict_t const *other = globals.edicts + i;
        edict_t const *tree;
        int32_t tree_number;
        if (other == worker || !other->inuse ||
            other->currentmove != &wisp_harvest_mine || M_IsDead(other)) continue;
        tree = other->goalentity;
        if (!tree) continue;
        tree_number = tree->s.number;
        if (tree_number < 0 || (uint32_t)tree_number >= globals.num_edicts ||
            tree != globals.edicts + tree_number || !tree->inuse || tree->targtype != TARG_TREE) continue;
        owned_trees[(uint32_t)tree_number >> 6] |= UINT64_C(1) << ((uint32_t)tree_number & 63u);
    }
    FOR_LOOP(i, globals.num_edicts) {
        edict_t * tree = globals.edicts + i;
        float distance;
        if (!tree->inuse || tree->targtype != TARG_TREE || M_IsDead(tree) ||
            (owned_trees[i >> 6] & (UINT64_C(1) << (i & 63u)))) continue;
        distance = Vector2_distance(&origin->s.origin2, &tree->s.origin2);
        if (distance < best_distance) {
            best = tree;
            best_distance = distance;
        }
    }
    return best;
}

static void wisp_harvest_retarget_or_stop(edict_t * ent) {
    edict_t * next = wisp_find_nearest_tree(ent, ent);
    if (next) {
        wisp_harvest_start(ent, next);
    } else {
        S_WispHarvestRelease(ent);
        if (ent->stand) ent->stand(ent);
    }
}

static void wisp_harvest_income(edict_t * ent) {
    wispHarvestTuning_t const tuning = wisp_harvest_tuning(ent);
    edict_t * tree = ent ? ent->goalentity : NULL;
    player_t * player;

    if (!ent || !S_WispHarvestCanLumber(ent)) {
        if (ent) {
            S_WispHarvestRelease(ent);
            if (ent->stand) ent->stand(ent);
        }
        return;
    }
    if (!tree || !tree->inuse || tree->targtype != TARG_TREE || M_IsDead(tree)) {
        if (ent) wisp_harvest_retarget_or_stop(ent);
        return;
    }
    player = G_GetPlayerByNumber(ent->s.player);
    if (player && tuning.lumber_per_interval > 0.0f) {
        G_CreditResourceIncome(player, ent, PLAYERSTATE_RESOURCE_LUMBER,
                               (int32_t)tuning.lumber_per_interval);
    }
    ent->wait = tuning.interval;
}

static void ai_wisp_mine(edict_t * ent) {
    edict_t * tree = ent ? ent->goalentity : NULL;

    if (!S_WispHarvestCanLumber(ent)) {
        if (ent) {
            S_WispHarvestRelease(ent);
            if (ent->stand) ent->stand(ent);
        }
        return;
    }
    if (!tree || !tree->inuse || tree->targtype != TARG_TREE || M_IsDead(tree)) {
        wisp_harvest_retarget_or_stop(ent);
        return;
    }
    unit_runwait(ent, wisp_harvest_income);
}

static umove_t wisp_harvest_mine = { "stand lumber", ai_wisp_mine, NULL, CAbilityWispHarvest };

static void ai_wisp_walktree(edict_t * ent) {
    edict_t * tree = ent ? ent->goalentity : NULL;
    wispHarvestTuning_t const tuning = wisp_harvest_tuning(ent);

    if (!S_WispHarvestCanLumber(ent)) {
        if (ent) {
            S_WispHarvestRelease(ent);
            if (ent->stand) ent->stand(ent);
        }
        return;
    }
    if (!tree || !tree->inuse || tree->targtype != TARG_TREE || M_IsDead(tree)) {
        wisp_harvest_retarget_or_stop(ent);
        return;
    }
    /* Another Wisp may have reached a shared clicked tree first.  Warsmash
     * retargets the later arrival rather than allowing multiple Wisps to own it. */
    if (wisp_tree_owned(tree, ent)) {
        wisp_harvest_retarget_or_stop(ent);
        return;
    }
    {
        float const distance = M_DistanceToGoal(ent);
        if (distance > HARVEST_RANGE) {
            unit_changeangle_for_radius_worker(ent, ent->collision);
            unit_moveindirection(ent);
            return;
        }
    }

    /* The attached Wisp lives at the tree while harvesting and never damages
     * it or carries lumber back to a drop-off. */
    ent->s.origin2 = tree->s.origin2;
    ent->s.origin.x = tree->s.origin.x;
    ent->s.origin.y = tree->s.origin.y;
    ent->s.origin.z = CM_GetHeightAtPoint(tree->s.origin2.x, tree->s.origin2.y);
    gi.LinkEntity(ent);
    unit_setmove(ent, &wisp_harvest_mine);
    wisp_harvest_ensure_effect(ent, tree);
    ent->wait = tuning.interval;
}

static umove_t wisp_harvest_walk = { "walk", ai_wisp_walktree, NULL, CAbilityWispHarvest, .travel = true };

void wisp_harvest_start(edict_t * self, edict_t * target) {
    if (!self || !target || target->targtype != TARG_TREE || M_IsDead(target) ||
        !S_WispHarvestCanLumber(self)) return;
    S_WispHarvestRelease(self);
    self->goalentity = target;
    self->orders->resource_goal = NULL;
    self->wait = 0.0f;
    move_reset_progress(self);
    unit_setmove(self, &wisp_harvest_walk);
}

static bool wisp_harvest_selecttarget(edict_t * clent, edict_t * target) {
    bool issued = false;
    if (!clent || !clent->client || !target || target->targtype != TARG_TREE || M_IsDead(target))
        return false;
    FOR_CONTROLLABLE_SELECTED_UNITS(clent->client, ent) {
        if (!S_WispHarvestCanLumber(ent)) continue;
        wisp_harvest_start(ent, target);
        issued = true;
    }
    return issued;
}

static void wisp_harvest_command(edict_t * clent) {
    if (!clent || !clent->client) return;
    UI_AddCancelButton(clent);
    clent->client->menu.on_entity_selected = wisp_harvest_selecttarget;
}

/* Ahrb (CAbilityHarvestBase) inherits CPower in TFT. Neither abstract class
 * has an additional engine-side message here, but keep both parent procedures
 * explicit so concrete harvest abilities preserve the retail delegation path. */
BZ_ABILITY_PROC(CAbilityPower) {
    return CAbilityNoop(ent, msg, call);
}

BZ_ABILITY_PROC(CAbilityHarvestBase) {
    return CAbilityPower(ent, msg, call);
}

BZ_ABILITY_PROC(CAbilityWispHarvest) {
    switch (msg) {
    case A_INIT: return true;
    case A_COMMAND: wisp_harvest_command(call && call->entity ? call->entity : ent); return true;
    case A_ISSUED_TARGET_ORDER: {
        edict_t *target = call ? call->entity : NULL;
        cstring_t order = call ? call->order : NULL;
        if (!order || strcmp(order, "smart") || !target || target->targtype != TARG_TREE)
            return ABILITY_ORDER_UNHANDLED;
        if (!S_WispHarvestCanLumber(ent)) return ABILITY_ORDER_REJECTED;
        wisp_harvest_start(ent, target);
        return ABILITY_ORDER_ACCEPTED;
    }
    case A_MOVE_LEAVE:
        if (call && call->next_move_proc == CAbilityWispHarvest) return true;
        if (call && call->next_move_proc == CAbilityMove) {
            edict_t *tree = wisp_harvest_attached_tree(ent);
            M_StartWispTreeEgress(ent, tree);
        }
        S_WispHarvestRelease(ent);
        return true;
    case A_DISABLE:
        S_WispHarvestRelease(ent);
        if (ent && ent->currentmove && ent->currentmove->proc == CAbilityWispHarvest) {
            ent->goalentity = NULL;
            ent->orders->resource_goal = NULL;
            if (ent->stand) ent->stand(ent);
        }
        return true;
    case A_DEATH:
    case A_UNIT_REMOVE:
        S_WispHarvestRelease(ent);
        return true;
    default: return CAbilityHarvestBase(ent, msg, call);
    }
}

/* ---- Acolyte harvest: target blighted gold mine ------------------------- */
static bool acolyte_harvest_selecttarget(edict_t *clent, edict_t *target) {
    bool issued = false;

    if (!clent || !clent->client) return false;
    if (!target || !G_ActorHasSkill(target, "Abgm")) {
        G_ShowCommandErrorKey(clent, "Targetblightedmine", "Must target a Haunted Gold Mine.");
        return false;
    }
    if (target->s.player != clent->client->ps.number) {
        G_ShowCommandErrorKey(clent, "Nototherplayersmine",
                              "Unable to use a mine controlled by another player.");
        return false;
    }
    FOR_CONTROLLABLE_SELECTED_UNITS(clent->client, ent) {
        if (S_AcolyteHarvestOrder(ent, target)) issued = true;
    }
    return issued;
}

BZ_COMMAND_PROC(AbilityAcolyteHarvest) {
    UI_AddCancelButton(clent);
    clent->client->menu.on_entity_selected = acolyte_harvest_selecttarget;
}

/* ---- Return Resources: standalone command to deposit carried resources --- */
bool S_HarvestIssueReturnResources(edict_t *worker) {
    edict_t *dropoff;
    if (!worker || !worker->orders || S_GoldMineWorkerIsInside(worker)) return false;
    if ((worker->harvest ? worker->harvest->lumber : 0) > 0) {
        dropoff = S_FindNearestResourceDropoff(worker, RETURN_RESOURCE_LUMBER);
        if (!harvest_lumber_return_to(worker, dropoff)) return false;
    } else if ((worker->harvest ? worker->harvest->gold : 0) > 0) {
        dropoff = S_FindNearestResourceDropoff(worker, RETURN_RESOURCE_GOLD);
        if (!harvest_gold_return_to(worker, dropoff)) return false;
    } else return false;
    worker->orders->resource_return_explicit = true;
    return true;
}

BZ_COMMAND_PROC(AbilityReturn) {
    FOR_CONTROLLABLE_SELECTED_UNITS(clent->client, ent) {
        if (clent->client->menu.order_queued && G_UnitHasActiveOrder(ent)) {
            returnResource_t resource;
            if (S_GoldMineWorkerIsInside(ent)) continue;
            if ((ent->harvest ? ent->harvest->lumber : 0) > 0)
                resource = RETURN_RESOURCE_LUMBER;
            else if ((ent->harvest ? ent->harvest->gold : 0) > 0)
                resource = RETURN_RESOURCE_GOLD;
            else continue; /* never validate against cargo not yet extracted */
            if (!S_FindNearestResourceDropoff(ent, resource) ||
                !G_QueueUnitOrder(ent, "returnresources", UNIT_ORDER_TARGET_NONE,
                                  NULL, NULL, clent->client->ps.number, 0.0f, 0)) continue;
        } else {
            if (!S_HarvestIssueReturnResources(ent)) continue;
            G_ClearUnitOrderQueue(ent);
            S_UnitAbilityOrderAccepted(ent, "returnresources");
        }
        G_PublishIssuedImmediateOrder(ent, G_OrderId("returnresources"), ent->s.player, "returnresources");
    }
}

/* ---- Harvest menu dispatch (extended for wisp/acolyte) ------------------ */
bool harvest_menu_selecttarget(edict_t *clent, edict_t *target) {
    if (target && G_ActorHasSkill(target, "Abgm")) {
        bool has_acolyte = false;
        if (target->s.player != clent->client->ps.number) {
            G_ShowCommandErrorKey(clent, "Nototherplayersmine",
                                  "Unable to use a mine controlled by another player.");
            return false;
        }
        FOR_CONTROLLABLE_SELECTED_UNITS(clent->client, ent) {
            if (G_ActorHasSkill(ent, "Aaha")) {
                has_acolyte = true;
                S_AcolyteHarvestOrder(ent, target);
            }
        }
        if (!has_acolyte) return false;
    } else if (S_GoldMineCanHarvest(target)) {
        FOR_CONTROLLABLE_SELECTED_UNITS(clent->client, ent) {
            if (S_HarvestCanGold(ent)) harvest_gold_order(ent, target);
        }
    } else if (target && target->targtype == TARG_TREE) {
        FOR_CONTROLLABLE_SELECTED_UNITS(clent->client, ent) {
            if (S_HarvestCanLumber(ent)) harvest_start(ent, target);
        }
    }
    return true;
}

static bool harvest_is_toggle_on(edict_t *ent) {
    return ent && ((ent->harvest ? ent->harvest->lumber : 0) > 0 || (ent->harvest ? ent->harvest->gold : 0) > 0);
}

void harvest_command(edict_t *ent) {
    edict_t *selected = G_GetMainSelectedUnit(ent->client);

    /* Ahar is the worker's visible command in stock unit data. While the main
     * selected worker carries resources, activating it performs the same
     * no-target Return Resources behavior instead of entering target mode. */
    if (selected && ((selected->harvest ? selected->harvest->lumber : 0) > 0 || (selected->harvest ? selected->harvest->gold : 0) > 0)) {
        AbilityReturn_Command(ent);
        return;
    }

    UI_AddCancelButton(ent);
    ent->client->menu.on_entity_selected = harvest_menu_selecttarget;
}

/* Issue a lumber target to the selected workers while preserving ability ownership. */
static bool harvest_lumber_selecttarget(edict_t *clent, edict_t *target) {
    bool issued = false;

    if (!clent || !clent->client || !target || target->targtype != TARG_TREE || M_IsDead(target))
        return false;
    FOR_CONTROLLABLE_SELECTED_UNITS(clent->client, ent) {
        if (!S_HarvestCanLumber(ent)) continue;
        harvest_start(ent, target);
        S_UnitAbilityOrderAccepted(ent, "harvest");
        issued = true;
    }
    return issued;
}

/* Enter lumber target mode or return carried lumber through the owning ability. */
static void harvest_lumber_command(edict_t *clent) {
    edict_t *selected;

    if (!clent || !clent->client) return;
    selected = G_GetMainSelectedUnit(clent->client);
    if (selected && (selected->harvest ? selected->harvest->lumber : 0) > 0) {
        AbilityReturn_Command(clent);
        return;
    }
    UI_AddCancelButton(clent);
    clent->client->menu.on_entity_selected = harvest_lumber_selecttarget;
}

BZ_ABILITY_PROC(CAbilityHarvestLumber) {
    switch (msg) {
    case A_INIT: return true;
    case A_COMMAND: harvest_lumber_command(call && call->entity ? call->entity : ent); return true;
    case A_TOGGLE_ON: return harvest_is_toggle_on(ent);
    default: return false;
    }
}

BZ_ABILITY_PROC(CAbilityHarvest) {
    switch (msg) {
    case A_INIT:
        if (!call || !S_AbilityClass(call)) return false;
        HARVEST_TREE_DAMAGE = AB_Data(S_AbilityClass(call), 1, 1);     /* lumber/tree-HP per swing */
        HARVEST_LUMBER_CAPACITY = AB_Data(S_AbilityClass(call), 1, 2); /* max lumber to carry */
        HARVEST_GOLD_CAPACITY = AB_Data(S_AbilityClass(call), 1, 3);
        HARVEST_RANGE = G_AbilityDataName(S_AbilityClass(call))->level[0].range;
        HARVEST_COOLDOWN = G_AbilityDataName(S_AbilityClass(call))->level[0].dur;
        HARVEST_SEARCH_RANGE = G_AbilityDataName(S_AbilityClass(call))->level[0].area;
        return true;
    case A_COMMAND: harvest_command(call && call->entity ? call->entity : ent); return true;
    case A_TOGGLE_ON: return harvest_is_toggle_on(ent);
    default: return false;
    }
}
