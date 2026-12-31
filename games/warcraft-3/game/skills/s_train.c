#include "s_skills.h"

static void RefreshTrainingQueue(edict_t *producer) {
    gameClient_t *client;
    edict_t *clent;

    if (!producer) return;
    client = G_GetPlayerClientByNumber(producer->s.player);
    if (!client || client->ps.number != producer->s.player || !G_IsEntitySelected(client, producer)) return;
    clent = G_GetPlayerEntityByNumber(producer->s.player);
    if (clent) Get_Portrait_f(clent);
}

static bool ReserveTrainingFood(edict_t *producer, edict_t *unit) {
    gameClient_t *client;
    edict_t *clent;
    int32_t cost;
    bool was_waiting;

    if (!unit || !unit->data.UnitBalance) return false;
    /* Warsmash sacrifice queues do not reserve additional food while the
     * consumed worker still exists; the resulting Shade inherits the slot at
     * completion. The exception policy lives in s_sacrifice.c. */
    if (S_SacrificeSkipsFoodReservation(unit)) return true;
    was_waiting = G_UnitHasFlag(unit, UNIT_FLAG_TRAINING_FOOD_WAIT_NOTIFIED);
    if (G_ReserveTrainingFood(unit)) {
        if (was_waiting) {
            G_SetUnitFlag(unit, UNIT_FLAG_TRAINING_FOOD_WAIT_NOTIFIED, false);
            RefreshTrainingQueue(producer);
        }
        return true;
    }

    cost = MAX(0, unit->data.UnitBalance->foodUsed);
    client = G_GetPlayerClientByNumber(unit->s.player);
    if (cost <= 0 || !client || client->ps.number != unit->s.player ||
        G_PlayerHasFoodFor(client, cost) || G_UnitHasFlag(unit, UNIT_FLAG_TRAINING_FOOD_WAIT_NOTIFIED)) {
        return false;
    }

    G_SetUnitFlag(unit, UNIT_FLAG_TRAINING_FOOD_WAIT_NOTIFIED, true);
    clent = G_GetPlayerEntityByNumber(unit->s.player);
    if (clent && client->connected) {
        G_ShowCommandErrorKey(clent, G_FoodCommandErrorKey(client, cost), NULL);
    }
    return false;
}

static edict_t *ProductionNext(edict_t *item) {
    if (!item) return NULL;
    return G_HeroIsReviving(item) ? G_GetRevival(item)->queue_next : item->build;
}

static void ProductionSetNext(edict_t *item, edict_t *next) {
    if (!item) return;
    if (G_HeroIsReviving(item)) G_GetRevival(item)->queue_next = next;
    else item->build = next;
}

/* Queue lifecycle ownership dispatch. Special queue types validate, complete
 * and cancel through their owning ability procedure; Train keeps allocation,
 * progress, ordering, placement and resource mechanisms. */
static intptr_t SacrificeQueueMessage(edict_t *producer, edict_t *item, abilityMsg_t msg) {
    abilityitem_t ab = S_AbilityItem(S_SacrificeAbilityCode());
    abilityCall_t call = MAKE(abilityCall_t, .item = &ab);
    if (!ab.ability || !ab.ability->proc) return false;
    call.entity = producer; call.queue_item = item;
    return S_AbilityMessage(producer, msg, &call);
}

static void RefundTrainingCost(edict_t *item) {
    player_t *player;
    UnitBalance_t const *balance;
    int32_t gold, lumber;

    if (!item || !item->data.UnitBalance) return;
    player = G_GetPlayerByNumber(item->s.player);
    if (!player) return;
    balance = item->data.UnitBalance;
    gold = (int32_t)player->stats[PLAYERSTATE_RESOURCE_GOLD] + MAX(0, balance->goldCost);
    lumber = (int32_t)player->stats[PLAYERSTATE_RESOURCE_LUMBER] + MAX(0, balance->lumberCost);
    player->stats[PLAYERSTATE_RESOURCE_GOLD] = (uint16_t)MIN(gold, USHRT_MAX);
    player->stats[PLAYERSTATE_RESOURCE_LUMBER] = (uint16_t)MIN(lumber, USHRT_MAX);
}

/* A hero trained from an altar receives one runtime name from the authored
 * Propernames list. Store the choice on the hero so simultaneous heroes of
 * the same type can keep different names for the duration of the game. */
cstring_t G_SelectHeroProperName(edict_t const *hero) {
    cstring_t names;
    cstring_t cursor;
    uint32_t count = 0, selected, index = 0;
    char chosen[128];

    if (!hero || !hero->data.UnitProfile || !hero->data.UnitProfile->properNames) return NULL;
    names = G_LevelString(hero->data.UnitProfile->properNames);
    if (!names || !*names) return NULL;

    /* Count non-empty comma-delimited entries first, then select uniformly. */
    cursor = names;
    while (*cursor) {
        cstring_t start = cursor;
        while (*cursor && *cursor != ',') cursor++;
        cstring_t end = cursor;
        while (start < end && isspace((unsigned char)*start)) start++;
        while (end > start && isspace((unsigned char)end[-1])) end--;
        if (end > start) count++;
        if (*cursor == ',') cursor++;
    }
    if (!count) return NULL;
    selected = (uint32_t)rand() % count;

    cursor = names;
    while (*cursor) {
        cstring_t start = cursor;
        while (*cursor && *cursor != ',') cursor++;
        cstring_t end = cursor;
        while (start < end && isspace((unsigned char)*start)) start++;
        while (end > start && isspace((unsigned char)end[-1])) end--;
        if (end > start) {
            if (index++ == selected) {
                size_t length = MIN((size_t)(end - start), sizeof(chosen) - 1);
                memcpy(chosen, start, length);
                chosen[length] = '\0';
                cstring_t resolved = G_LevelString(chosen);
                return resolved && *resolved ? G_InternAnimationName(resolved) : NULL;
            }
        }
        if (*cursor == ',') cursor++;
    }
    return NULL;
}


static void RefundResearchCost(edict_t *item) {
    research_t *study = G_GetResearch(item);
    player_t *player;
    int32_t gold, lumber;

    if (!item || !(study && study->upgrade)) return;
    player = G_GetPlayerByNumber(item->s.player);
    if (!player) return;
    gold = (int32_t)player->stats[PLAYERSTATE_RESOURCE_GOLD] + MAX(0, study->gold);
    lumber = (int32_t)player->stats[PLAYERSTATE_RESOURCE_LUMBER] + MAX(0, study->lumber);
    player->stats[PLAYERSTATE_RESOURCE_GOLD] = (uint16_t)MIN(gold, USHRT_MAX);
    player->stats[PLAYERSTATE_RESOURCE_LUMBER] = (uint16_t)MIN(lumber, USHRT_MAX);
}

static void ShowResearchComplete(edict_t *producer, uint32_t upgrade_id, int32_t level_value) {
    gameClient_t *client;
    edict_t *clent;
    gameCommandButton_t button;
    char text[512];
    cstring_t completed;
    cstring_t sound;

    if (!producer) return;
    client = G_GetPlayerClientByNumber(producer->s.player);
    clent = G_GetPlayerEntityByNumber(producer->s.player);
    if (!client || !clent || !client->connected || client->ps.number != producer->s.player) return;

    if (G_BuildCommandButton(producer, GetClassName(upgrade_id), true, (uint32_t)level_value, &button)) {
        completed = UI_GetString("COLON_COMPLETED");
        snprintf(text, sizeof(text), "%s%s",
                 completed && strcmp(completed, "COLON_COMPLETED") ? completed : "Completed: ",
                 button.tooltip[0] ? button.tooltip : GetClassName(upgrade_id));
        UI_ShowText(clent, &MAKE(vec2_t, 0, 0), text, 2.0f);
    }
    sound = Theme_PlayerString(client, "ResearchComplete", NULL);
    if (sound && *sound) G_PlayUISoundForPlayer(clent, sound);
    G_SendOwnerMinimapAlert(producer);
}

static bool CancelTrainingQueueItem(edict_t *producer, uint32_t index, bool refund, bool activate_next) {
    edict_t *prev = NULL;
    edict_t *item;
    edict_t *next;
    gameClient_t *client;

    if (!producer) return false;
    item = producer->build;
    for (uint32_t i = 0; item && i < index; i++) {
        prev = item;
        item = ProductionNext(item);
    }
    if (!item) return false;
    if (G_HeroIsReviving(item)) return G_CancelHeroRevive(producer, item);
    if (!G_UnitHasFlag(item, UNIT_FLAG_TRAINING)) return false;

    next = ProductionNext(item);
    if (prev) ProductionSetNext(prev, next);
    else producer->build = next;
    ProductionSetNext(item, NULL);

    if (G_GetSacrifice(item)) {
        /* The input Acolyte was not charged and the owner restores it; Train
         * refunds only the resulting unit's authored cost, matching Warsmash. */
        SacrificeQueueMessage(producer, item, A_QUEUE_CANCEL);
        if (refund) RefundTrainingCost(item);
        G_ClearUnitFood(item);
    } else if (G_UnitIsResearching(item)) {
        uint32_t const upgrade_id = G_GetResearch(item)->upgrade;
        if (refund) RefundResearchCost(item);
        G_AddPlayerTechInProgress(G_GetPlayerClientByNumber(item->s.player),
                                  upgrade_id, -1);
        /* The queue entity is freed immediately below, so carry the researched
         * rawcode as scalar event context instead of retaining its edict. */
        G_PublishEventWithValue(producer, EVENT_PLAYER_UNIT_RESEARCH_CANCEL, NULL, (int32_t)upgrade_id);
        G_PublishEventWithValue(producer, EVENT_UNIT_RESEARCH_CANCEL, NULL, (int32_t)upgrade_id);
    } else {
        /* Publish while the cancelled queue entity still carries its unit and
         * owner metadata; clearing it first made train-cancel triggers impossible. */
        G_PublishEvent(item, EVENT_PLAYER_UNIT_TRAIN_CANCEL);
        G_PublishEvent(item, EVENT_UNIT_TRAIN_CANCEL);
        if (refund) RefundTrainingCost(item);
        G_ClearUnitFood(item);
    }
    G_FreeEdict(item);

    client = G_GetPlayerClientByNumber(producer->s.player);
    if (client && client->ps.number == producer->s.player) G_InvalidateCommands(client);

    if (!producer->build) {
        if (activate_next && producer->stand) producer->stand(producer);
    } else if (!prev && activate_next && G_UnitHasFlag(producer->build, UNIT_FLAG_TRAINING) &&
               !G_UnitIsResearching(producer->build) && !G_HeroIsReviving(producer->build)) {
        /* A new ordinary-training head becomes active immediately. Research
         * and revival do not reserve Food Used. */
        ReserveTrainingFood(producer, producer->build);
    }
    return true;
}

bool G_CancelTrainingQueueItem(edict_t *producer, uint32_t index, bool refund) {
    return CancelTrainingQueueItem(producer, index, refund, true);
}

void G_CancelTrainingQueue(edict_t *producer, bool refund) {
    if (!producer || !producer->build || !G_UnitHasFlag(producer->build, UNIT_FLAG_TRAINING)) return;
    while (producer->build && G_UnitHasFlag(producer->build, UNIT_FLAG_TRAINING)) {
        if (!CancelTrainingQueueItem(producer, 0, refund, false)) break;
    }
}

static bool HeroReviveMisc(cstring_t key, float *out) {
    cstring_t value;
    if (!key || !out) return false;
    value = Stb_IniCacheFind(&game.config.misc, "Misc", key);
    if (!value || !*value) {
        fprintf(stderr, "Hero revival: missing Misc.%s\n", key);
        return false;
    }
    *out = (float)atof(value);
    return true;
}

bool G_UnitCanReviveHeroes(edict_t const *altar) {
    cstring_t revive = altar && altar->data.UnitProfile ? altar->data.UnitProfile->revive : NULL;
    /* Reforged exposes this capability through UnitProfile.Revive. RoC 1.0
     * authors it as the Arev passive in UnitAbilities. Keep that legacy data
     * fallback opt-in with the compatibility workarounds. */
    if (revive && *revive && atoi(revive) != 0) return true;
#if BZ_COMPAT_WORKAROUNDS
    /* Use actor lookup so script-added/removed Arev follows runtime semantics. */
    return G_ActorHasSkill(altar, "Arev");
#else
    return false;
#endif
}

bool G_HeroCanBeRevivedAt(edict_t const *altar, edict_t const *hero) {
    return altar && hero && altar->inuse && hero->inuse &&
        !(altar->svflags & SVF_DEADMONSTER) && G_UnitCanReviveHeroes(altar) &&
        altar->s.player == hero->s.player && hero->data.UnitBalance &&
        G_UnitIsHero(hero) && (hero->svflags & SVF_DEADMONSTER) &&
        G_HeroAwaitsRevival(hero) && !G_HeroIsReviving(hero);
}

static bool HeroReviveValues(edict_t const *hero, uint32_t *gold, uint32_t *lumber, float *seconds) {
    float goldBase, goldLevel, lumberBase, lumberLevel, maxFactor;
    float timeFactor, maxTimeFactor, factor;
    uint32_t level;
    if (!hero || !hero->data.UnitBalance || !G_UnitIsHero(hero)) return false;
    if (!HeroReviveMisc("ReviveBaseFactor", &goldBase) ||
        !HeroReviveMisc("ReviveLevelFactor", &goldLevel) ||
        !HeroReviveMisc("ReviveBaseLumberFactor", &lumberBase) ||
        !HeroReviveMisc("ReviveLumberLevelFactor", &lumberLevel) ||
        !HeroReviveMisc("ReviveMaxFactor", &maxFactor) ||
        !HeroReviveMisc("ReviveTimeFactor", &timeFactor) ||
        !HeroReviveMisc("ReviveMaxTimeFactor", &maxTimeFactor)) return false;

    level = MAX(1, hero->unit_state->hero.level);
    factor = goldBase + goldLevel * (float)(level - 1);
    if (maxFactor > 0.0f) factor = MIN(factor, maxFactor);
    if (gold) *gold = (uint32_t)MAX(0.0f, (float)MAX(0, hero->data.UnitBalance->goldCost) * factor);

    factor = lumberBase + lumberLevel * (float)(level - 1);
    if (maxFactor > 0.0f) factor = MIN(factor, maxFactor);
    if (lumber) *lumber = (uint32_t)MAX(0.0f, (float)MAX(0, hero->data.UnitBalance->lumberCost) * factor);

    factor = (float)MAX(0, hero->data.UnitBalance->buildTime) * (float)level * timeFactor;
    if (maxTimeFactor > 0.0f) {
        float const maximum = (float)MAX(0, hero->data.UnitBalance->buildTime) * maxTimeFactor;
        factor = MIN(factor, maximum);
    }
    if (seconds) *seconds = MAX(0.0f, factor);
    return true;
}

uint32_t G_HeroReviveGoldCost(edict_t const *hero) {
    uint32_t value = 0;
    HeroReviveValues(hero, &value, NULL, NULL);
    return value;
}

uint32_t G_HeroReviveLumberCost(edict_t const *hero) {
    uint32_t value = 0;
    HeroReviveValues(hero, NULL, &value, NULL);
    return value;
}

float G_HeroReviveTime(edict_t const *hero) {
    float value = 0.0f;
    HeroReviveValues(hero, NULL, NULL, &value);
    return value;
}

uint32_t G_ProductionQueueCount(edict_t *producer) {
    uint32_t count = 0;
    for (edict_t *item = producer ? producer->build : NULL; item && count < MAX_BUILD_QUEUE; item = ProductionNext(item)) {
        count++;
        if (ProductionNext(item) == item) break;
    }
    return count;
}

/* Read the same FIFO traversed by Train and the production HUD. No queue
 * pointers or internal entity layout escape the game module. */
bool G_GetProductionQueueOrder(edict_t *producer, uint32_t index, uint32_t *ability_id, float *progress) {
    edict_t *item = producer ? producer->build : NULL;
    if (index >= MAX_BUILD_QUEUE || !ability_id || !progress) return false;
    for (uint32_t i = 0; item && i < index; i++) item = ProductionNext(item);
    if (!item || !G_UnitHasFlag(item, UNIT_FLAG_TRAINING) || G_HeroIsReviving(item)) return false;
    research_t const *study = G_GetResearch(item);
    *ability_id = study ? study->upgrade : item->class_id;
    *progress = 0.0f;
    if (!index) {
        if (study && study->duration > 0)
            *progress = study->progress / study->duration;
        else if (item->health.max_value > 0) *progress = item->health.value / item->health.max_value;
    }
    *progress = MAX(0.0f, MIN(1.0f, *progress));
    return *ability_id != 0;
}

static void RefreshReviveUI(edict_t *altar) {
    edict_t *clent;
    gameClient_t *client;
    if (!altar) return;
    client = G_GetPlayerClientByNumber(altar->s.player);
    clent = G_GetPlayerEntityByNumber(altar->s.player);
    if (client) G_InvalidateCommands(client);
    if (clent) {
        G_RefreshResourceBar(clent);
        Get_Commands_f(clent);
        Get_Portrait_f(clent);
    }
}

static void RefundHeroRevive(edict_t *altar, edict_t *hero) {
    gameClient_t *client;
    revival_t const *revival = G_GetRevival(hero);
    if (!altar || !revival) return;
    client = G_GetPlayerClientByNumber(revival->player);
    if (!client || client->ps.number != revival->player) return;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] += MAX(0, revival->gold);
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] += MAX(0, revival->lumber);
}

static bool ShowTrainedUnit(edict_t *townhall, edict_t *unit) {
    vec2_t origin;
    float angle;

    WC3_UNIT_SPAWN_LOG("training-release begin producer=%ld type=%.4s unit=%ld type=%.4s current=(%.1f,%.1f) hidden=%d\n",
                       (long)(townhall - g_edicts), (cstring_t)&townhall->class_id,
                       (long)(unit - g_edicts), (cstring_t)&unit->class_id,
                       unit->s.origin2.x, unit->s.origin2.y, !!(unit->s.renderfx & RF_HIDDEN));
    if (!SP_FindUnitExitPosition(townhall, unit, &origin, &angle)) {
        WC3_UNIT_SPAWN_LOG("training-release blocked producer=%ld unit=%ld remains-hidden=1 current=(%.1f,%.1f)\n",
                           (long)(townhall - g_edicts), (long)(unit - g_edicts),
                           unit->s.origin2.x, unit->s.origin2.y);
        return false;
    }
    unit->s.origin2 = origin;
    unit->s.angle = angle;
    G_SetUnitFlag(unit, UNIT_FLAG_TRAINING, false);
    G_SetUnitFlag(unit, UNIT_FLAG_TRAINING_FOOD_WAIT_NOTIFIED, false);
    unit->s.renderfx &= ~RF_HIDDEN;
    WC3_UNIT_SPAWN_LOG("training-release visible producer=%ld unit=%ld at=(%.1f,%.1f) angle=%.3f hidden=%d\n",
                       (long)(townhall - g_edicts), (long)(unit - g_edicts),
                       unit->s.origin2.x, unit->s.origin2.y, unit->s.angle,
                       !!(unit->s.renderfx & RF_HIDDEN));
    /* Food Used was already reserved on this queue entity. Completion only
     * activates Food Made; it must not charge Food Used a second time. */
    G_SetUnitFoodMade(unit, unit->data.UnitBalance->foodMade);
    unit->stand(unit);
    G_InvalidateUnitShortcutsForUnit(unit);
    return true;
}

static bool CompleteHeroRevive(edict_t *altar, edict_t *hero) {
    vec2_t origin;
    float angle;
    edict_t *next;
    revival_t *revival = G_GetRevival(hero);

    if (!altar || !hero || !hero->inuse || !revival || !revival->reviving || !revival->awaiting ||
        !(hero->svflags & SVF_DEADMONSTER)) return false;
    if (!SP_FindUnitExitPosition(altar, hero, &origin, &angle)) return false;

    next = revival->queue_next;
    altar->build = next;
    revival->reviving = false;
    revival->producer = NULL;
    revival->queue_next = NULL;
    revival->player = 0;
    hero->s.angle = angle;
    G_ReviveHero(hero, origin.x, origin.y);
    G_PublishEventWithSource(hero, EVENT_PLAYER_HERO_REVIVE_FINISH, altar);
    G_PublishEventWithSource(hero, EVENT_UNIT_HERO_REVIVE_FINISH, altar);
    G_ApplyRallyOrder(altar, hero);
    RefreshReviveUI(altar);
    if (!altar->build) altar->stand(altar);
    return true;
}

static bool CompleteResearch(edict_t *producer, edict_t *item) {
    research_t *study = G_GetResearch(item);
    gameClient_t *client;
    edict_t *next;
    uint32_t upgrade_id;
    int32_t level_value;

    if (!producer || !item || !(study && study->upgrade)) return false;
    client = G_GetPlayerClientByNumber(item->s.player);
    if (!client || client->ps.number != item->s.player) return false;

    upgrade_id = study->upgrade;
    level_value = study->level;
    next = item->build;
    producer->build = next;
    item->build = NULL;
    G_AddPlayerTechInProgress(client, upgrade_id, -1);
    G_SetPlayerTechResearched(client, upgrade_id, level_value);
    G_PublishEventWithValue(producer, EVENT_PLAYER_UNIT_RESEARCH_FINISH, NULL, (int32_t)upgrade_id);
    G_PublishEventWithValue(producer, EVENT_UNIT_RESEARCH_FINISH, NULL, (int32_t)upgrade_id);
    G_BOT_TRACE(producer->s.player, NULL, "upgrade_completed",
               "producer=%ld upgrade=%.4s level=%d", (long)(producer - g_edicts),
               (cstring_t)&upgrade_id, level_value);
    ShowResearchComplete(producer, upgrade_id, level_value);
    G_FreeEdict(item);

    if (producer->build && G_UnitHasFlag(producer->build, UNIT_FLAG_TRAINING) &&
        !G_UnitIsResearching(producer->build) && !G_HeroIsReviving(producer->build)) {
        ReserveTrainingFood(producer, producer->build);
    }
    if (!producer->build && producer->stand) producer->stand(producer);
    RefreshTrainingQueue(producer);
    return true;
}

void ai_train_build(edict_t *ent) {
    if (G_BuildingIsUnsummoning(ent)) return;
    if (!ent || !ent->build) {
        if (ent && ent->stand) ent->stand(ent);
        return;
    }
    if (S_UnitIsFreezingBreathFrozen(ent)) return;
    if (G_HeroIsReviving(ent->build)) {
        edict_t *hero = ent->build;
        revival_t *revival = G_GetRevival(hero);
        float required;

        if (!hero->inuse || !revival->awaiting || !(hero->svflags & SVF_DEADMONSTER)) {
            G_CancelHeroRevive(ent, hero);
            return;
        }
        if (G_PlayerInstantBuild(ent->s.player)) {
            CompleteHeroRevive(ent, hero);
            return;
        }
        required = G_HeroReviveTime(hero);
        if (required <= 0.0f) return;
        revival->progress += (float)FRAMETIME / 1000.0f;
        if (revival->progress >= required) CompleteHeroRevive(ent, hero);
        return;
    }

    if (G_UnitIsResearching(ent->build)) {
        edict_t *research = ent->build;

        research_t *study = G_GetResearch(research);
        if (study->duration <= 0.0f || G_PlayerInstantBuild(ent->s.player)) {
            CompleteResearch(ent, research);
            return;
        }
        study->progress += (float)FRAMETIME / 1000.0f;
        if (study->progress >= study->duration) {
            CompleteResearch(ent, research);
        }
        return;
    }

    /* If the sacrificed worker disappears, the owner invalidates the result;
     * cancel and refund its authored cost instead of completing from stale. */
    if (G_GetSacrifice(ent->build) && !SacrificeQueueMessage(ent, ent->build, A_QUEUE_VALIDATE)) {
        CancelTrainingQueueItem(ent, 0, true, true);
        return;
    }
    if (!ReserveTrainingFood(ent, ent->build)) return;
    {
        float const duration = MAX(1.0f, (float)ent->build->data.UnitBalance->buildTime * 1000.0f);
        float const k = (float)FRAMETIME / duration;
        edictStat_s *hp = &ent->build->health;
        if (G_PlayerInstantBuild(ent->s.player)) hp->value = hp->max_value;
        else hp->value += hp->max_value * k;
        if (hp->value >= hp->max_value) {
            edict_t *clent = G_GetPlayerEntityByNumber(ent->s.player);
            edict_t *completed = ent->build;
            edict_t *next = completed->build;

            hp->value = hp->max_value; /* clamp; placement retries every tick until space clears */
            if (!ShowTrainedUnit(ent, completed)) {
                return;
            }
            if (G_GetSacrifice(completed))
                SacrificeQueueMessage(ent, completed, A_QUEUE_COMPLETE);
            /* Queued units use build as the next-item link, while unit_stand()
             * clears build for the completed unit. Preserve the producer's queue
             * link before revealing/standing the completed unit. */
            ent->build = next;
            if (ent->build && G_UnitHasFlag(ent->build, UNIT_FLAG_TRAINING) && !G_UnitIsResearching(ent->build))
                ReserveTrainingFood(ent, ent->build);
            G_InvalidateCommands(G_GetPlayerClientByNumber(ent->s.player));
            G_QueueReadySound(completed);
            G_SendOwnerMinimapAlert(completed);
            G_PlayerScoreUnitTrained(completed);
            G_PublishEvent(completed, EVENT_PLAYER_UNIT_TRAIN_FINISH);
            G_BotUnitReady(completed);
            bool const rally_applied = G_ApplyRallyOrder(ent, completed);
            WC3_UNIT_SPAWN_LOG("training-rally producer=%ld unit=%ld applied=%d position=(%.1f,%.1f) goal=%ld\n",
                               (long)(ent - g_edicts), (long)(completed - g_edicts), rally_applied,
                               completed->s.origin2.x, completed->s.origin2.y,
                               completed->goalentity ? (long)(completed->goalentity - g_edicts) : -1L);
#ifdef WC3_DEBUG_AI
            fprintf(stderr, "WC3_DEBUG_AI training complete producer=%ld unit=%ld id=%.4s player=%u\n",
                (long)(ent - g_edicts), (long)(completed - g_edicts), (cstring_t)&completed->class_id, completed->s.player);
#endif
            G_BOT_TRACE(completed->s.player, NULL, "unit_completed",
                       "producer=%ld unit=%ld type=%.4s", (long)(ent - g_edicts),
                       (long)(completed - g_edicts), (cstring_t)&completed->class_id);
            if (!ent->build) {
                ent->stand(ent);
            }
            if (clent) Get_Portrait_f(clent);
        }
    }
}

static umove_t train_move_train = { "stand work", ai_train_build, NULL, CAbilityTrain };

/* Train-owned queue mechanisms shared with sacrifice queue creation. */
void TrainSetBuildMove(edict_t *producer) {
    if (producer) unit_setmove(producer, &train_move_train);
}

void G_RefreshTrainingQueue(edict_t *producer) { RefreshTrainingQueue(producer); }

void unit_add_build_queue(edict_t *self, edict_t *item) {
    edict_t *last;

    /* Queued units must not run stand/birth callbacks, which clear build and used to sever the queue behind them. */
    item->currentmove = NULL;
    item->animation = NULL;
    if (!self->build) {
        self->build = item;
    } else {
        last = self->build;
        while (ProductionNext(last)) last = ProductionNext(last);
        ProductionSetNext(last, item);
    }
}

bool G_QueueHeroRevive(edict_t *altar, edict_t *hero) {
    gameClient_t *client;
    uint32_t gold, lumber;
    float seconds;

    if (!G_HeroCanBeRevivedAt(altar, hero) || G_ProductionQueueCount(altar) >= MAX_BUILD_QUEUE) return false;
    client = G_GetPlayerClientByNumber(altar->s.player);
    if (!client || client->ps.number != altar->s.player ||
        !HeroReviveValues(hero, &gold, &lumber, &seconds) || seconds <= 0.0f) return false;
    if (gold > client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] ||
        lumber > client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER]) return false;

    revival_t *revival = G_AddRevival(hero);
    *revival = (revival_t){ .component = revival->component, .awaiting = revival->awaiting, .reviving = true,
                            .producer = altar, .player = altar->s.player, .gold = (int32_t)gold, .lumber = (int32_t)lumber };
    unit_add_build_queue(altar, hero);
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] -= gold;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] -= lumber;
    unit_setmove(altar, &train_move_train);
    G_PublishEventWithSource(hero, EVENT_PLAYER_HERO_REVIVE_START, altar);
    G_PublishEventWithSource(hero, EVENT_UNIT_HERO_REVIVE_START, altar);
    RefreshReviveUI(altar);
    return true;
}

bool G_CancelHeroRevive(edict_t *altar, edict_t *hero) {
    edict_t *prev = NULL;
    edict_t *item;
    edict_t *next;
    revival_t *revival = G_GetRevival(hero);

    if (!altar || !revival || !revival->reviving || revival->producer != altar) return false;
    for (item = altar->build; item; prev = item, item = ProductionNext(item)) {
        if (item == hero) break;
    }
    if (!item) return false;
    next = ProductionNext(item);
    if (prev) ProductionSetNext(prev, next);
    else altar->build = next;
    RefundHeroRevive(altar, hero);
    *revival = (revival_t){ .component = revival->component, .awaiting = revival->awaiting }; /* The corpse still awaits revival. */
    G_PublishEventWithSource(hero, EVENT_PLAYER_HERO_REVIVE_CANCEL, altar);
    G_PublishEventWithSource(hero, EVENT_UNIT_HERO_REVIVE_CANCEL, altar);
    RefreshReviveUI(altar);
    if (!altar->build && !M_IsDead(altar) && altar->stand) altar->stand(altar);
    return true;
}

void G_CancelHeroRevives(edict_t *altar) {
    edict_t *visited[MAX_BUILD_QUEUE];
    edict_t *item;
    edict_t *next;
    uint32_t visited_count = 0;

    /* This cleanup is also called for ordinary units on death/removal. Their
     * build pointer can name a construction target, whose self-link is not a
     * production queue. Construction itself cannot own an active revive queue. */
    if (!altar || !G_UnitCanReviveHeroes(altar) || G_GetConstruction(altar) || altar->build == altar) return;
    item = altar->build;
    while (item) {
        for (uint32_t i = 0; i < visited_count; i++) {
            if (visited[i] == item) {
                fprintf(stderr, "WC3: cyclic Hero-revive queue at producer %ld (item %ld)\n",
                        (long)(altar - g_edicts), (long)(item - g_edicts));
                return;
            }
        }
        if (visited_count >= MAX_BUILD_QUEUE) {
            fprintf(stderr, "WC3: Hero-revive queue exceeds %d entries at producer %ld\n",
                    MAX_BUILD_QUEUE, (long)(altar - g_edicts));
            return;
        }
        visited[visited_count++] = item;
        next = ProductionNext(item);
        if (G_HeroIsReviving(item)) G_CancelHeroRevive(altar, item);
        item = next;
    }
}

void unit_build(edict_t *self, uint32_t class_id) {
    bool was_empty;
    edict_t *ent;

    was_empty = self->build == NULL;
    ent = SP_SpawnAtLocation(class_id, self->s.player, &self->s.origin2);
    G_SetUnitFlag(ent, UNIT_FLAG_TRAINING, true);
    G_SetUnitFlag(ent, UNIT_FLAG_TRAINING_FOOD_WAIT_NOTIFIED, false);
    G_SetHealth(ent, 0);
    /* SP_SpawnAtLocation already ran birth; calling it twice reset the trained unit and crashed sparse fixtures. */
    ent->s.renderfx |= RF_HIDDEN;
    WC3_UNIT_SPAWN_LOG("training-queue producer=%ld type=%.4s trainee=%ld type=%.4s center=(%.1f,%.1f) hidden=1\n",
                       (long)(self - g_edicts), (cstring_t)&self->class_id,
                       (long)(ent - g_edicts), (cstring_t)&ent->class_id,
                       ent->s.origin2.x, ent->s.origin2.y);
    unit_add_build_queue(self, ent);
    /* Warcraft publishes TRAIN_START when an accepted trainee enters the
     * producer queue.  The producer is the triggering unit; the hidden queued
     * trainee is carried as event source so GetTrainedUnitType/GetTrainedUnit
     * can expose the trainee without changing GetTriggerUnit semantics. */
    G_PublishEventWithSource(self, EVENT_PLAYER_UNIT_TRAIN_START, ent);
    G_PublishEventWithSource(self, EVENT_UNIT_TRAIN_START, ent);
    G_BOT_TRACE(self->s.player, NULL, "unit_queued",
               "producer=%ld unit=%ld type=%.4s queue=%u",
               (long)(self - g_edicts), (long)(ent - g_edicts),
               (cstring_t)&class_id, G_ProductionQueueCount(self));
    if (was_empty) {
        /* Queue insertion makes this item active immediately. Food reservation
         * must therefore happen before a later Train command performs its
         * command-time food check. */
        ReserveTrainingFood(self, ent);
    }
    unit_setmove(self, &train_move_train);
}

bool G_QueueResearch(edict_t *producer, uint32_t upgrade_id) {
    gameClient_t *client;
    edict_t *clent;
    edict_t *item;
    buildCommandState_t state;
    int32_t level_value = 0;
    int32_t gold, lumber;
    float duration;
    char reason[128];

    if (!producer || !upgrade_id || G_ProductionQueueCount(producer) >= MAX_BUILD_QUEUE) return false;
    client = G_GetPlayerClientByNumber(producer->s.player);
    if (!client || client->ps.number != producer->s.player) return false;
    clent = G_GetPlayerEntityByNumber(producer->s.player);
    state = G_GetResearchCommandState(client, producer, upgrade_id, &level_value, reason, sizeof(reason));
    if (state != BUILD_COMMAND_AVAILABLE) {
        if (clent && client->connected && reason[0]) G_ShowBuildCommandError(clent, state, reason);
        return false;
    }

    gold = G_UpgradeGoldCost(upgrade_id, level_value);
    lumber = G_UpgradeLumberCost(upgrade_id, level_value);
    duration = G_UpgradeResearchTime(upgrade_id, level_value);
    if (gold > (int32_t)client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] ||
        lumber > (int32_t)client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER]) return false;

    item = G_Spawn();
    if (!item) return false;
    /* This is queue state, not a world unit/tech entity. Keep class_id zero so
     * generic entity-count queries never mistake in-progress research for a
     * completed technology or owned unit of the same rawcode. */
    item->class_id = 0;
    item->s.player = producer->s.player;
    G_SetUnitFlag(item, UNIT_FLAG_TRAINING, true);
    item->s.renderfx |= RF_HIDDEN;
    research_t *study = G_AddResearch(item);
    *study = (research_t){ .component = study->component, .upgrade = upgrade_id, .level = level_value,
                           .gold = gold, .lumber = lumber, .duration = duration };
    unit_add_build_queue(producer, item);

    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] -= gold;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] -= lumber;
    G_AddPlayerTechInProgress(client, upgrade_id, 1);
    /* Warcraft research callbacks identify the producer through
     * GetResearchingUnit() and the upgrade through GetResearched().  Publish
     * at command acceptance, matching the existing TRAIN_START queue contract. */
    G_PublishEventWithValue(producer, EVENT_PLAYER_UNIT_RESEARCH_START, NULL, (int32_t)upgrade_id);
    G_PublishEventWithValue(producer, EVENT_UNIT_RESEARCH_START, NULL, (int32_t)upgrade_id);
    G_BOT_TRACE(producer->s.player, NULL, "upgrade_queued",
               "producer=%ld upgrade=%.4s level=%d", (long)(producer - g_edicts),
               (cstring_t)&upgrade_id, level_value);
    unit_setmove(producer, &train_move_train);
    if (clent && client->connected) {
        G_RefreshResourceBar(clent);
        Get_Commands_f(clent);
        Get_Portrait_f(clent);
    }
    return true;
}

bool SP_TrainUnit(edict_t *townhall, uint32_t class_id) {
    gameClient_t *client;
    edict_t *clent;
    player_t *player;
    buildCommandState_t state;
    char reason[128];

    if (!townhall || !class_id) return false;
    client = G_GetPlayerClientByNumber(townhall->s.player);
    if (!client || client->ps.number != townhall->s.player) return false;
    clent = G_GetPlayerEntityByNumber(townhall->s.player);
    state = G_GetTrainCommandState(client, townhall, class_id, reason, sizeof(reason));
    if (state != BUILD_COMMAND_AVAILABLE) {
        if (clent && client->connected && reason[0]) G_ShowBuildCommandError(clent, state, reason);
        return false;
    }
    player = G_GetPlayerByNumber(townhall->s.player);
    if (player_pay(player, class_id)) {
        unit_build(townhall, class_id);
        if (clent) {
            Get_Portrait_f(clent);
            Get_Commands_f(clent);
        }
        return true;
    } else if (clent && client->connected) {
        G_ShowCommandErrorText(clent, "Not enough resources");
    }
    return false;
}

BZ_ABILITY_PROC(CAbilityTrain) {
    return CAbilityNoop(ent, msg, call);
}
