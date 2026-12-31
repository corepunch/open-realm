#include "g_local.h"
#include "skills/s_skills.h"

typedef struct {
    edict_t *ent;
    uint32_t spawn_time;
} deferred_free_t;

static deferred_free_t deferred_frees[MAX_ENTITIES];
static uint32_t deferred_free_count;

/* A trapped unit keeps its identity but is absent from normal world interaction. */
bool G_UnitIsWorldActive(edict_t const *ent) {
    return ent && ent->inuse && !(ent->aiflags & (AI_SOUL_TRAPPED | AI_DEVOURED));
}

/* Drop a queued removal when another lifecycle path frees the same edict first. */
static void G_CancelDeferredFree(edict_t *ent) {
    /* FOR_LOOP snapshots its bound. Re-examining a removed tail using
     * that stale bound would decrement the live count a second time. */
    for (uint32_t i = deferred_free_count; i > 0; ) {
        --i;
        if (deferred_frees[i].ent != ent) continue;
        --deferred_free_count;
        if (i != deferred_free_count) deferred_frees[i] = deferred_frees[deferred_free_count];
    }
}

/* Identify hidden-but-live edicts whose JASS handles must already behave as null. */
bool G_IsDeferredFree(edict_t const *ent) {
    if (!ent) return false;
    FOR_LOOP(i, deferred_free_count)
        if (deferred_frees[i].ent == ent && deferred_frees[i].spawn_time == ent->spawn_time) return true;
    return false;
}

/* Remove an entity from every live JASS group before its handle becomes stale. */
static void G_RemoveEntityFromJassGroups(edict_t *ent) {
    FOR_LOOP(i, level.num_groups) {
        ggroup_t *group = level.groups[i];
        if (!group->inuse) continue;
        for (uint32_t k = 0; k < group->num_units;) {
            if (group->units[k] != ent) { k++; continue; }
            for (uint32_t n = k + 1; n < group->num_units; n++) group->units[n - 1] = group->units[n];
            group->num_units--;
        }
    }
}

void G_SetPlayerText(gameClient_t *client, PLAYERTEXT index, cstring_t text) {
    uint32_t cursor;

    if (!client || index >= PLAYERTEXT_COUNT) {
        return;
    }
    cursor = ++client->playerTextCursor[index] & PLAYER_TEXT_MASK;
    snprintf(client->playerTextStorage[index][cursor],
             sizeof(client->playerTextStorage[index][cursor]),
             "%s",
             text ? text : "");
    client->ps.texts[index] = client->playerTextStorage[index][cursor];
}

void G_FreeEdict(edict_t *ent) {
    cargo_t *hold = G_GetCargo(ent);
    mineOverlay_t *ovl = G_GetMineOverlay(ent);
    bool static_footprint;
    if (!ent) return;
    static_footprint = ent->inuse && !(ent->s.renderfx & RF_HIDDEN) &&
        ((ent->s.flags & EF_BUILDING) ||
         (!(ent->svflags & SVF_MONSTER) && (ent->pathtex || ent->collision > 0.0f)));
    S_BrewmasterOnUnitRemoved(ent);
    S_LavaSpawnRelease(ent);
    S_DevourUnitExit(ent);
    G_ClearUnitResponses(ent);
    G_CancelDeferredFree(ent);
    /* An accepted-build indicator may be removed independently of its worker. */
    if (ent->owner && ent->owner->inuse && ent->owner->orders &&
        ent->owner->orders->build_preview == ent)
        ent->owner->orders->build_preview = NULL;
    S_UnitAbilityEvent(ent, A_UNIT_REMOVE);
    /* The carrier is still a valid entity here. Retire its items before the
     * edict and its pooled state can be reused; a prior StoreUnit snapshot is
     * a value copy and remains independent of these live item handles. */
    G_ReleaseInventoryOnUnitRemoval(ent);
    /* Direct JASS RemoveUnit must release transient construction/upgrade state
     * before the edict is cleared. Forced removal does not grant a player
     * cancellation refund. */
    if (G_BuildingUpgradeActive(ent)) G_StopBuildingUpgrade(ent, false);
    if (G_GetConstruction(ent)) G_StopConstruction(ent);
    if ((ovl && ovl->parent) || ent->think == blight_mine_think) S_MineOverlayRelease(ent);
    if (S_AcolyteHarvestIsActive(ent)) S_AcolyteHarvestRelease(ent);
    S_CargoReleaseUnit(ent);
    if (hold && hold->count > 0) cargo_drop_all(ent);
    S_CancelRepair(ent); /* No-op without an active Repair rawcode. */
    /* Remove both the active accepted-build indicator and any owner-only
     * indicators attached to delayed Shift-build queue entries. Direct
     * RemoveUnit must not leave construction placeholders behind. */
    G_ClearBuildPreview(ent);
    G_ClearUnitOrderQueue(ent);
    /* Removed units cannot remain in JASS groups: save files require every group member to resolve to a live edict. */
    FOR_LOOP(i, level.num_groups) {
        ggroup_t *group = level.groups[i];
        if (!group->inuse) continue;
        for (uint32_t k = 0; k < group->num_units;) {
            if (group->units[k] != ent) { k++; continue; }
            for (uint32_t n = k + 1; n < group->num_units; n++) group->units[n - 1] = group->units[n];
            group->num_units--;
        }
    }
    G_UnregisterGroundSurface(ent);
    G_InvalidateUnitShortcutsForUnit(ent);
    G_InvalidateRallyTarget(ent);
    if (G_HeroIsReviving(ent)) G_CancelHeroRevive(G_GetRevival(ent)->producer, ent);
    if (G_UnitHasFlag(ent, UNIT_FLAG_TRAINING)) G_ClearTrainingQueueFood(ent);
    else { G_CancelHeroRevives(ent); G_CancelTrainingQueue(ent, true); }
    G_ClearUnitFood(ent);
    if (ent->s.flags & EF_FOW_BLOCKER) G_FowMarkBlockersDirty();
    S_GoldMineReleaseWorker(ent);
    gi.UnlinkEntity(ent);
    G_PoolsReleaseEdict(ent);
    memset(ent, 0, sizeof(*ent));
    ent->freetime = level.time;
    /* Direct removal must not leave a footprint on pathmap.original. The
     * deferred path already published on hide, so it does not rebake here. */
    if (static_footprint) CM_BakeStaticObstacles();
}

/* Match Warsmash RemoveUnit: hide now, then retire the handle after this simulation tick. */
void G_DeferFreeEdict(edict_t *ent) {
    bool static_footprint;
    if (!ent || !ent->inuse) return;
    FOR_LOOP(i, deferred_free_count)
        if (deferred_frees[i].ent == ent && deferred_frees[i].spawn_time == ent->spawn_time) return;
    if (deferred_free_count >= MAX_ENTITIES) {
        fprintf(stderr, "WC3: deferred unit removal queue exhausted\n");
        return;
    }
    static_footprint = !(ent->s.renderfx & RF_HIDDEN) &&
        ((ent->s.flags & EF_BUILDING) ||
         (!(ent->svflags & SVF_MONSTER) && (ent->pathtex || ent->collision > 0.0f)));
    ent->s.renderfx |= RF_HIDDEN;
    /* RemoveUnit hides at call time, not at deferred end-of-tick free. Other
     * movers must see the opened passage on their next static path query. */
    if (static_footprint) CM_BakeStaticObstacles();
    if (ent->s.flags & EF_FOW_BLOCKER) G_FowMarkBlockersDirty();
    G_InvalidateCommands(G_GetPlayerClientByNumber(ent->s.player));
    G_RemoveEntityFromJassGroups(ent);
    deferred_frees[deferred_free_count++] = (deferred_free_t){ .ent = ent, .spawn_time = ent->spawn_time };
}

/* Complete queued JASS removals after entity iteration and before the next snapshot. */
void G_RunDeferredFrees(void) {
    while (deferred_free_count) {
        deferred_free_t pending = deferred_frees[deferred_free_count - 1];
        /* Actions run after the normal event pass and can kill/remove more units.
         * Drain their death callbacks before freeing, then re-read the removal queue. */
        if (level.vm && pending.ent->inuse && pending.ent->spawn_time == pending.spawn_time &&
            G_HasPendingDeathEvent(pending.ent)) {
            G_RunEvents();
            jass_runevents(level.vm);
            continue;
        }
        /* Retire the queue entry even if the edict was already replaced;
         * only a matching live identity may be freed. */
        deferred_free_count--;
        if (pending.ent->inuse && pending.ent->spawn_time == pending.spawn_time) G_FreeEdict(pending.ent);
    }
}

void G_ResetDeferredFrees(void) { deferred_free_count = 0; }

event_t *G_MakeEvent(EVENTTYPE type) {
    FOR_LOOP(i, MAX_EVENTS) if (!level.events.handlers[i].inuse && !level.events.handlers[i].generation_exhausted) {
        event_t *evt = &level.events.handlers[i];
        uintptr_t generation = evt->handle_generation;
        memset(evt, 0, sizeof(*evt)); evt->handle_generation = generation;
        evt->inuse = true; evt->type = type;
        if (i >= level.events.registry_high_water) level.events.registry_high_water = i + 1;
        if (type == EVENT_GAME_ENTER_REGION || type == EVENT_GAME_LEAVE_REGION || type == EVENT_UNIT_IN_RANGE)
            level.events.touch_trigger_mask[i / 64] |= UINT64_C(1) << (i % 64);
        if (type == EVENT_GAME_STATE_LIMIT)
            level.events.game_state_event_mask[i / 64] |= UINT64_C(1) << (i % 64);
        return evt;
    }
    fprintf(stderr, "WC3: event slot limit %u reached\n", MAX_EVENTS);
    return NULL;
}

void G_RetireEvent(event_t *event) {
    if (!event || !event->inuse) return;

    for (uint32_t n = level.events.read; n < level.events.write; n++) {
        gameEvent_t *queued = &level.events.queue[n % MAX_EVENT_QUEUE];
        if (queued->responseTo == event) queued->responseTo = NULL;
    }
    if (event->variable) {
        gi.MemFree((void *)event->variable);
        event->variable = NULL;
    }
    event->inuse = false;
    if (event->handle_generation == EVENT_HANDLE_GENERATION_MAX) event->generation_exhausted = true;
    else event->handle_generation++;
    uintptr_t const event_address = (uintptr_t)event;
    uintptr_t const first_event_address = (uintptr_t)&level.events.handlers[0];
    uintptr_t const handlers_end_address = (uintptr_t)&level.events.handlers[MAX_EVENTS];
    if (event_address >= first_event_address && event_address < handlers_end_address &&
        (event_address - first_event_address) % sizeof(level.events.handlers[0]) == 0) {
        uint32_t const slot = (uint32_t)((event_address - first_event_address) / sizeof(level.events.handlers[0]));
        if (event->type == EVENT_GAME_ENTER_REGION || event->type == EVENT_GAME_LEAVE_REGION ||
            event->type == EVENT_UNIT_IN_RANGE)
            level.events.touch_trigger_mask[slot / 64] &= ~(UINT64_C(1) << (slot % 64));
        if (event->type == EVENT_GAME_STATE_LIMIT)
            level.events.game_state_event_mask[slot / 64] &= ~(UINT64_C(1) << (slot % 64));
        if (slot + 1 == level.events.registry_high_water) {
            while (level.events.registry_high_water &&
                   !level.events.handlers[level.events.registry_high_water - 1].inuse)
                level.events.registry_high_water--;
        }
    }
}

uint32_t G_EventRegistryHighWater(void) {
    return level.events.registry_high_water;
}

void G_RebuildEventRegistryCache(void) {
    uint32_t high_water = MAX_EVENTS;
    memset(level.events.touch_trigger_mask, 0, sizeof(level.events.touch_trigger_mask));
    memset(level.events.game_state_event_mask, 0, sizeof(level.events.game_state_event_mask));
    while (high_water && !level.events.handlers[high_water - 1].inuse) high_water--;
    level.events.registry_high_water = high_water;
    FOR_LOOP(i, high_water) {
        event_t const *event = &level.events.handlers[i];
        if (event->inuse && (event->type == EVENT_GAME_ENTER_REGION || event->type == EVENT_GAME_LEAVE_REGION ||
                             event->type == EVENT_UNIT_IN_RANGE))
            level.events.touch_trigger_mask[i / 64] |= UINT64_C(1) << (i % 64);
        if (event->inuse && event->type == EVENT_GAME_STATE_LIMIT)
            level.events.game_state_event_mask[i / 64] |= UINT64_C(1) << (i % 64);
    }
}

void G_SetEventSubject(event_t *evt, edict_t *subject) {
    evt->subject = subject;
    evt->subject_spawn_time = subject ? subject->spawn_time : 0;
    evt->subject_spawn_tracked = subject != NULL;
}

void G_SetPlayerEventSubject(event_t *evt, edict_t *subject) {
    evt->subject = subject;
    evt->subject_spawn_time = 0;
    evt->subject_spawn_tracked = false;
}

bool G_EventSubjectIsCurrent(event_t *evt) {
    return !evt->subject || !evt->subject_spawn_tracked ||
        (evt->subject->inuse && evt->subject->spawn_time == evt->subject_spawn_time &&
         (G_IsDeathEvent(evt->type) || !G_IsDeferredFree(evt->subject)));
}

#define JASS_GROUP_DEBUG_CHAIN_SIZE 256 // characters; bounds one captured JASS call chain for group diagnostics
#define JASS_GROUP_DEBUG_MAX_STATS 128 // entries; bounds distinct group-debug chains retained per map

typedef struct {
    char chain[JASS_GROUP_DEBUG_CHAIN_SIZE];
    int32_t trigger_ordinal;
    uint32_t allocations;
    uint32_t frees;
} jass_group_debug_stat_t;

typedef struct {
    cstring_t creator;
    char chain[JASS_GROUP_DEBUG_CHAIN_SIZE];
    int32_t trigger_ordinal;
} jass_group_debug_slot_t;

static jass_group_debug_slot_t *jass_group_debug_slots;
static uint32_t jass_group_debug_slot_capacity;
static jass_group_debug_stat_t jass_group_debug_stats[JASS_GROUP_DEBUG_MAX_STATS];
static uint32_t jass_group_debug_num_stats;
static bool jass_group_debug_full_reported;

bool G_JassGroupDebugEnabled(void) {
    return gi.CvarString && atoi(gi.CvarString("wc3_group_debug", "0")) != 0;
}

static bool G_EnsureJassGroupDebugSlots(uint32_t count) {
    jass_group_debug_slot_t *slots;
    uint32_t capacity;

    if (count <= jass_group_debug_slot_capacity) return true;
    capacity = level.group_capacity > count ? level.group_capacity : count;
    if (!capacity) capacity = JASS_GROUP_INITIAL_CAPACITY;
    if ((size_t)capacity > (size_t)-1 / sizeof(*slots)) return false;
    slots = gi.MemAlloc((size_t)capacity * sizeof(*slots));
    if (!slots) return false;
    memset(slots, 0, (size_t)capacity * sizeof(*slots));
    FOR_LOOP(i, capacity) slots[i].trigger_ordinal = -1;
    if (jass_group_debug_slots) {
        memcpy(slots, jass_group_debug_slots,
               (size_t)jass_group_debug_slot_capacity * sizeof(*slots));
        gi.MemFree(jass_group_debug_slots);
    }
    jass_group_debug_slots = slots;
    jass_group_debug_slot_capacity = capacity;
    return true;
}

void G_ResetJassGroupDebug(void) {
    if (jass_group_debug_slots) gi.MemFree(jass_group_debug_slots);
    jass_group_debug_slots = NULL;
    jass_group_debug_slot_capacity = 0;
    memset(jass_group_debug_stats, 0, sizeof(jass_group_debug_stats));
    jass_group_debug_num_stats = 0;
    jass_group_debug_full_reported = false;
}

static jass_group_debug_stat_t *G_FindJassGroupDebugStat(cstring_t chain, int32_t trigger_ordinal, bool create) {
    cstring_t key = chain && *chain ? chain : "<unknown>";
    FOR_LOOP(i, jass_group_debug_num_stats) {
        jass_group_debug_stat_t *stat = &jass_group_debug_stats[i];
        if (stat->trigger_ordinal == trigger_ordinal && !strcmp(stat->chain, key)) return stat;
    }
    if (!create || jass_group_debug_num_stats >= JASS_GROUP_DEBUG_MAX_STATS) return NULL;
    jass_group_debug_stat_t *stat = &jass_group_debug_stats[jass_group_debug_num_stats++];
    snprintf(stat->chain, sizeof(stat->chain), "%s", key);
    stat->trigger_ordinal = trigger_ordinal;
    return stat;
}

bool G_JassGroupIndex(ggroup_t const *group, uint32_t *index) {
    uint32_t id;
    if (!group || !level.groups) return false;
    id = group->handle_id;
    if (id >= level.num_groups || level.groups[id] != group) return false;
    if (index) *index = id;
    return true;
}

ggroup_t *G_JassGroupByIndex(uint32_t index) {
    return index < level.num_groups && level.groups ? level.groups[index] : NULL;
}

bool G_JassGroupValid(ggroup_t const *group) {
    return G_JassGroupIndex(group, NULL) && group->inuse;
}

bool G_QuestValid(quest_t const *quest) {
    return quest && quest >= level.quests && quest < level.quests + MAX_QUESTS && quest->inuse;
}

bool G_QuestItemValid(questItem_t const *item) {
    FOR_LOOP(i, MAX_QUESTS) if (level.quests[i].inuse && item >= level.quests[i].items &&
                                item < level.quests[i].items + MAX_QUESTITEMS)
        return item->inuse;
    return false;
}

void G_SetJassGroupDebugContext(ggroup_t *group, cstring_t creator, cstring_t chain, int32_t trigger_ordinal) {
    uint32_t index;
    jass_group_debug_slot_t *slot;
    jass_group_debug_stat_t *stat;
    if (!G_JassGroupValid(group) || !G_JassGroupIndex(group, &index) ||
        !G_EnsureJassGroupDebugSlots(index + 1)) return;
    slot = &jass_group_debug_slots[index];
    slot->creator = creator;
    snprintf(slot->chain, sizeof(slot->chain), "%s",
             chain && *chain ? chain : (creator && *creator ? creator : "<unknown>"));
    slot->trigger_ordinal = trigger_ordinal;
    stat = G_FindJassGroupDebugStat(slot->chain, trigger_ordinal, true);
    if (stat) stat->allocations++;
}

void G_SetJassGroupDebugCreator(ggroup_t *group, cstring_t creator) {
    G_SetJassGroupDebugContext(group, creator, creator, -1);
}

cstring_t G_GetJassGroupDebugCreator(ggroup_t const *group) {
    uint32_t index;
    if (!G_JassGroupValid(group) || !G_JassGroupIndex(group, &index) ||
        index >= jass_group_debug_slot_capacity) return NULL;
    return jass_group_debug_slots[index].creator;
}

cstring_t G_GetJassGroupDebugChain(ggroup_t const *group) {
    uint32_t index;
    cstring_t chain;
    if (!G_JassGroupValid(group) || !G_JassGroupIndex(group, &index) ||
        index >= jass_group_debug_slot_capacity) return NULL;
    chain = jass_group_debug_slots[index].chain;
    return *chain ? chain : NULL;
}

int32_t G_GetJassGroupDebugTrigger(ggroup_t const *group) {
    uint32_t index;
    if (!G_JassGroupValid(group) || !G_JassGroupIndex(group, &index) ||
        index >= jass_group_debug_slot_capacity) return -1;
    return jass_group_debug_slots[index].trigger_ordinal;
}

void G_DumpJassGroupDebug(cstring_t failing_creator, cstring_t failing_chain, int32_t failing_trigger) {
    typedef struct {
        char chain[JASS_GROUP_DEBUG_CHAIN_SIZE];
        int32_t trigger_ordinal;
        uint32_t live;
    } group_chain_count_t;
    group_chain_count_t counts[JASS_GROUP_DEBUG_MAX_STATS] = {0};
    uint32_t num_counts = 0;
#ifdef WC3_DEBUG_GROUPS
    uint32_t live = 0;
#endif

    if (!G_JassGroupDebugEnabled() || jass_group_debug_full_reported) return;
    jass_group_debug_full_reported = true;

    FOR_LOOP(i, level.num_groups) {
        ggroup_t const *group = level.groups[i];
        cstring_t chain = "<unknown>";
        int32_t trigger_ordinal = -1;
        uint32_t k;
        if (!group || !group->inuse) continue;
    #ifdef WC3_DEBUG_GROUPS
        live++;
    #endif
        if (i < jass_group_debug_slot_capacity) {
            if (jass_group_debug_slots[i].chain[0]) chain = jass_group_debug_slots[i].chain;
            trigger_ordinal = jass_group_debug_slots[i].trigger_ordinal;
        }
        for (k = 0; k < num_counts; k++) {
            if (counts[k].trigger_ordinal == trigger_ordinal && !strcmp(counts[k].chain, chain)) {
                counts[k].live++;
                break;
            }
        }
        if (k == num_counts && num_counts < JASS_GROUP_DEBUG_MAX_STATS) {
            snprintf(counts[num_counts].chain, sizeof(counts[num_counts].chain), "%s", chain);
            counts[num_counts].trigger_ordinal = trigger_ordinal;
            counts[num_counts].live = 1;
            num_counts++;
        }
    }

#ifdef WC3_DEBUG_GROUPS
    fprintf(stderr,
            "WC3_GROUP_DEBUG allocation-failed failing_creator=\"%s\" failing_trigger=%ld failing_chain=\"%s\" live=%u highwater=%u capacity=%u chains=%u\n",
            failing_creator ? failing_creator : "<unknown>", (long)failing_trigger,
            failing_chain && *failing_chain ? failing_chain : "<unknown>",
            (unsigned)live, (unsigned)level.num_groups,
            (unsigned)level.group_capacity, (unsigned)num_counts);
    FOR_LOOP(i, num_counts) {
        jass_group_debug_stat_t *stat = G_FindJassGroupDebugStat(counts[i].chain, counts[i].trigger_ordinal, false);
        uint32_t allocations = stat ? stat->allocations : counts[i].live;
        uint32_t frees = stat ? stat->frees : 0;
        fprintf(stderr,
                "WC3_GROUP_DEBUG chain trigger=%ld live=%u allocated=%u freed=%u outstanding=%u path=\"%s\"\n",
                (long)counts[i].trigger_ordinal, (unsigned)counts[i].live,
                (unsigned)allocations, (unsigned)frees,
                (unsigned)(allocations >= frees ? allocations - frees : 0),
                counts[i].chain);
    }
#endif
}

static bool G_GrowJassGroupRegistry(uint32_t count) {
    ggroup_t **groups;
    uint32_t capacity;
#ifdef WC3_DEBUG_GROUPS
    uint32_t const old_capacity = level.group_capacity;
#endif

    if (count <= level.group_capacity) return true;
    capacity = level.group_capacity ? level.group_capacity : JASS_GROUP_INITIAL_CAPACITY;
    while (capacity < count) {
        if (capacity > UINT32_MAX / 2) { capacity = count; break; }
        capacity *= 2;
    }
    if ((size_t)capacity > (size_t)-1 / sizeof(*groups)) return false;
    groups = gi.MemAlloc((size_t)capacity * sizeof(*groups));
    if (!groups) return false;
    memset(groups, 0, (size_t)capacity * sizeof(*groups));
    if (level.groups) {
        memcpy(groups, level.groups, (size_t)level.num_groups * sizeof(*groups));
        gi.MemFree(level.groups);
    }
    level.groups = groups;
    level.group_capacity = capacity;
    if (jass_group_debug_slots) (void)G_EnsureJassGroupDebugSlots(capacity);
#ifdef WC3_DEBUG_GROUPS
    if (G_JassGroupDebugEnabled()) {
        fprintf(stderr, "WC3_GROUP_DEBUG grow old_capacity=%u new_capacity=%u highwater=%u\n",
                (unsigned)old_capacity, (unsigned)capacity, (unsigned)level.num_groups);
    }
#endif
    return true;
}

bool G_EnsureJassGroupMembers(ggroup_t *group, uint32_t count) {
    edict_t **units;
    uint32_t capacity;
    if (!group) return false;
    if (count <= group->unit_capacity) return true;
    capacity = group->unit_capacity ? group->unit_capacity : 16;
    while (capacity < count) {
        if (capacity > UINT32_MAX / 2) { capacity = count; break; }
        capacity *= 2;
    }
    if ((size_t)capacity > (size_t)-1 / sizeof(*units)) return false;
    units = gi.MemAlloc((size_t)capacity * sizeof(*units));
    if (!units) return false;
    if (group->units && group->num_units)
        memcpy(units, group->units, (size_t)group->num_units * sizeof(*units));
    if (group->units) gi.MemFree(group->units);
    group->units = units;
    group->unit_capacity = capacity;
    return true;
}

bool G_EnsureJassGroupSlots(uint32_t count) {
    if (!G_GrowJassGroupRegistry(count)) return false;
    while (level.num_groups < count) {
        ggroup_t *group = gi.MemAlloc(sizeof(*group));
        if (!group) return false;
        memset(group, 0, sizeof(*group));
        group->handle_id = level.num_groups;
        level.groups[level.num_groups++] = group;
    }
    return true;
}

ggroup_t *G_AllocJassGroup(void) {
    ggroup_t *group;

    for (uint32_t i = level.first_free_group; i < level.num_groups; i++) {
        group = level.groups[i];
        if (group && !group->inuse) {
            uint32_t const handle_id = group->handle_id;
            memset(group, 0, sizeof(*group));
            group->handle_id = handle_id;
            group->inuse = true;
            level.first_free_group = i + 1;
            while (level.first_free_group < level.num_groups &&
                   level.groups[level.first_free_group]->inuse) level.first_free_group++;
            if (i < jass_group_debug_slot_capacity) {
                memset(&jass_group_debug_slots[i], 0, sizeof(jass_group_debug_slots[i]));
                jass_group_debug_slots[i].trigger_ordinal = -1;
            }
            jass_group_debug_full_reported = false;
            return group;
        }
    }
    level.first_free_group = level.num_groups;
    if (!G_EnsureJassGroupSlots(level.num_groups + 1)) return NULL;
    group = level.groups[level.num_groups - 1];
    group->inuse = true;
    level.first_free_group = level.num_groups;
    jass_group_debug_full_reported = false;
    return group;
}

void G_FreeJassGroup(ggroup_t *group) {
    uint32_t index;
    jass_group_debug_stat_t *stat = NULL;
    if (!G_JassGroupValid(group) || !G_JassGroupIndex(group, &index)) return;
    if (index < jass_group_debug_slot_capacity) {
        jass_group_debug_slot_t *slot = &jass_group_debug_slots[index];
        stat = G_FindJassGroupDebugStat(slot->chain, slot->trigger_ordinal, false);
        if (stat) stat->frees++;
        memset(slot, 0, sizeof(*slot));
        slot->trigger_ordinal = -1;
    }
    if (group->units) gi.MemFree(group->units);
    memset(group, 0, sizeof(*group));
    group->handle_id = index;
    if (index < level.first_free_group) level.first_free_group = index;
    jass_group_debug_full_reported = false;
}

void G_ClearJassGroupRegistry(void) {
    if (level.groups) {
        FOR_LOOP(i, level.num_groups) if (level.groups[i]) {
            if (level.groups[i]->units) gi.MemFree(level.groups[i]->units);
            gi.MemFree(level.groups[i]);
        }
        gi.MemFree(level.groups);
    }
    level.groups = NULL;
    level.num_groups = 0;
    level.group_capacity = 0;
    level.first_free_group = 0;
    G_ResetJassGroupDebug();
}

void G_ClearRegionRegistry(void) {
    memset(level.regions, 0, sizeof(level.regions));
    level.num_regions = 0;
}

region_t *G_RegionFromHandle(handle_t handle) {
    uint32_t slot, generation;
    region_t *region;
    if (!G_RegionHandleParts(handle, &slot, &generation) || slot >= level.num_regions) return NULL;
    region = &level.regions[slot];
    return region->inuse && region->generation == generation ? region : NULL;
}

bool G_RegionHandleParts(handle_t handle, uint32_t *slot, uint32_t *generation) {
    uintptr_t token = (uintptr_t)handle;
    uint32_t const index = (uint32_t)((token & (((uintptr_t)1 << REGION_TOKEN_SLOT_BITS) - 1)) >> 2);
    uintptr_t const gen = token >> REGION_TOKEN_SLOT_BITS;
    if ((token & 3) != 1 || index >= MAX_REGIONS || gen > REGION_HANDLE_GENERATION_MAX) return false;
    if (slot) *slot = index;
    if (generation) *generation = (uint32_t)gen;
    return true;
}

handle_t G_RegionHandle(uint32_t slot) {
    region_t *region;
    if (slot >= level.num_regions || slot >= MAX_REGIONS) return NULL;
    region = &level.regions[slot];
    if (!region->inuse) return NULL;
    return (handle_t)((region->generation << REGION_TOKEN_SLOT_BITS) | ((uintptr_t)slot << 2) | 1);
}

event_t *G_EventFromHandle(handle_t handle) {
    uintptr_t token = (uintptr_t)handle, base = (uintptr_t)level.events.handlers;
    if ((token & 3) == 3) {
        uint32_t slot, generation;
        event_t *event;
        if (!G_EventHandleParts(handle, &slot, &generation)) return NULL;
        event = &level.events.handlers[slot];
        return event->inuse && (event->type == EVENT_GAME_ENTER_REGION || event->type == EVENT_GAME_LEAVE_REGION) &&
            event->handle_generation == generation ? event : NULL;
    }
    if (token < base || token >= base + sizeof(level.events.handlers) ||
        (token - base) % sizeof(*level.events.handlers)) return NULL;
    {
        event_t *event = handle;
        return event->inuse ? event : NULL;
    }
}

bool G_EventHandleParts(handle_t handle, uint32_t *slot, uint32_t *generation) {
    uintptr_t token = (uintptr_t)handle;
    uint32_t const index = (uint32_t)((token & (((uintptr_t)1 << EVENT_TOKEN_SLOT_BITS) - 1)) >> 2);
    uintptr_t const gen = token >> EVENT_TOKEN_SLOT_BITS;
    if ((token & 3) != 3 || index >= MAX_EVENTS || gen > EVENT_HANDLE_GENERATION_MAX) return false;
    if (slot) *slot = index;
    if (generation) *generation = (uint32_t)gen;
    return true;
}

handle_t G_EventHandle(event_t *event) {
    uint32_t slot;
    if (!event) return NULL;
    if (event->type != EVENT_GAME_ENTER_REGION && event->type != EVENT_GAME_LEAVE_REGION) return event;
    slot = (uint32_t)(event - level.events.handlers);
    return (handle_t)((event->handle_generation << EVENT_TOKEN_SLOT_BITS) | ((uintptr_t)slot << 2) | 3);
}

trigger_t *G_AllocJassTrigger(void) {
    if (level.num_triggers >= MAX_TRIGGERS) return NULL;
    trigger_t *trigger = &level.triggers[level.num_triggers++];
    memset(trigger, 0, sizeof(*trigger)); return trigger;
}

bool G_RegionContains(region_t const *region, vec2_t const *point) {
    FOR_LOOP(i, region->num_rects) {
        if (Box2_containsPoint(region->rects+i, point)) {
            return true;
        }
    }
    return false;
}

quest_t *G_MakeQuest(void) {
    FOR_LOOP(i, MAX_QUESTS) if (!level.quests[i].inuse) {
    quest_t *quest = &level.quests[i];
    memset(quest, 0, sizeof(*quest));
    /* CreateQuestBJ does not call QuestSetEnabled; Warcraft quests are usable
     * immediately unless a map explicitly disables them. */
    quest->inuse = true; quest->enabled = true;
    return quest;
    }
    fprintf(stderr, "WC3: quest slot limit %u reached\n", MAX_QUESTS);
    return NULL;
}

static void DeleteQuestItem(questItem_t *questitem) {
    free(questitem->description);
    memset(questitem, 0, sizeof(*questitem));
}

static void DeleteQuest(quest_t *quest) {
    FOR_LOOP(i, MAX_QUESTITEMS) if (quest->items[i].inuse) DeleteQuestItem(&quest->items[i]);
    free(quest->description);
    free(quest->title);
    free(quest->iconPath);
    memset(quest, 0, sizeof(*quest));
}

void G_RemoveQuest(quest_t *quest) {
    if (quest && quest->inuse) DeleteQuest(quest);
}

void G_InitPlayerAlliances(mapInfo_t const *mapinfo) {
    uint32_t const passive = 1u << ALLIANCE_PASSIVE;

    memset(level.alliances, 0, sizeof(level.alliances));

    /* Warcraft's reserved Neutral Passive owner is mutually passive-allied
     * with every player.  Keep this in the normal directional alliance table
     * so triggers can subsequently revoke/change the relation instead of
     * relying on owner-ID special cases in every consumer. */
    FOR_LOOP(player, MAX_PLAYERS) {
        level.alliances[player][PLAYER_NEUTRAL_PASSIVE] |= passive;
        level.alliances[PLAYER_NEUTRAL_PASSIVE][player] |= passive;
    }

    /* Ordinary W3I player slots controlled by MAP_CONTROL_NEUTRAL receive the
     * same bilateral passive alliance defaults.  The four reserved neutral
     * slots have distinct Warcraft semantics; only Neutral Passive is covered
     * above, so do not turn Neutral Aggressive/Victim/Extra into allies here. */
    if (!mapinfo) return;
    FOR_LOOP(neutral, PLAYER_NEUTRAL_AGGRESSIVE) {
        if (mapinfo->players[neutral].playerType != kPlayerTypeNeutral) continue;
        FOR_LOOP(player, MAX_PLAYERS) {
            level.alliances[neutral][player] |= passive;
            level.alliances[player][neutral] |= passive;
        }
    }
}

void G_SetPlayerAlliance(player_t const *p1, player_t const *p2, PLAYERALLIANCE type, bool value) {
    uint32_t const flag = 1u << type;
    uint32_t const before = level.alliances[p1->number][p2->number];

    if (value) level.alliances[p1->number][p2->number] |= flag;
    else level.alliances[p1->number][p2->number] &= ~flag;

    /* Warcraft alliance state is directional: SetPlayerAlliance(source, other, ...)
     * changes only source -> other. Consumers such as fog and shared command
     * authority already read the matrix in that direction. */
    if ((type == ALLIANCE_PASSIVE || type == ALLIANCE_SHARED_CONTROL ||
         type == ALLIANCE_SHARED_ADVANCED_CONTROL) &&
        before != level.alliances[p1->number][p2->number]) {
        gameClient_t *viewer = G_GetPlayerClientByNumber(p1->number);
        /* Advanced sharing controls automatic Team Resources eligibility. */
        FOR_LOOP(i, MIN((uint32_t)game.max_clients, (uint32_t)MAX_CLIENTS))
            if (game.clients[i].ps.number == p1->number)
                level.multiboard_dirty_clients |= 1u << i;
        G_InvalidateAllUnitShortcuts();
        /* The source player may already be selecting the target's producer.
         * Rebuild that command card on both grants and revocations, including
         * advanced-only changes that do not alter basic selection authority. */
        if (viewer && viewer->ps.number == p1->number)
            G_InvalidateCommands(viewer);
    }
}

bool G_GetPlayerAlliance(player_t const *p1, player_t const *p2, PLAYERALLIANCE type) {
    return level.alliances[p1->number][p2->number] & (1 << type);
}

bool G_PlayerTreatsPlayerAsAlly(uint32_t source, uint32_t other) {
    if (source >= MAX_PLAYERS || other >= MAX_PLAYERS) return false;
    if (source == other) return true;
    return (level.alliances[source][other] & (1u << ALLIANCE_PASSIVE)) != 0;
}

selectionRelation_t G_PlayerRelation(uint32_t source, uint32_t other) {
    if (source >= MAX_PLAYERS || other >= MAX_PLAYERS) return SELECT_RELATION_ENEMY;
    if (source == other) return SELECT_RELATION_FRIEND;
    if (!G_PlayerTreatsPlayerAsAlly(source, other)) return SELECT_RELATION_ENEMY;
    if (other == PLAYER_NEUTRAL_PASSIVE || other == PLAYER_NEUTRAL_AGGRESSIVE ||
        other == PLAYER_NEUTRAL_VICTIM || other == PLAYER_NEUTRAL_EXTRA ||
        (level.mapinfo && (level.mapinfo->players[other].playerType == kPlayerTypeNeutral ||
                           level.mapinfo->players[other].playerType == kPlayerTypeNone)))
        return SELECT_RELATION_NEUTRAL;
    return SELECT_RELATION_FRIEND;
}
