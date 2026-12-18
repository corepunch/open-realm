#include "s_skills.h"

/* Passive item stat bonuses — apply on pickup, reverse on drop.
 * Follows WarSmash pattern: CAbilityItemAttackBonus.onAdd/onRemove,
 * CAbilityItemDefenseBonus.onAdd/onRemove, etc. */

static void apply_attack(edict_t *unit, float amount) {
    G_ApplyTemporaryAttackDamageBonus(unit, amount);
}

static void apply_defense(edict_t *unit, float amount) {
    G_ApplyTemporaryArmorBonus(unit, amount);
}

static void apply_mana(edict_t *unit, float amount) {
    G_ApplyTemporaryMaxManaBonus(unit, amount);
}

/* Arel: DataA hit points per second (Ring of Regeneration). */
static void apply_life_regen(edict_t *unit, float amount) {
    G_InitUnitState(unit);
    unit->unit_state->health_regen_bonus += amount;
}

/* Both inventory and learned attribute grants use the same A/B/C order:
 * agility, intelligence, strength. The aggregate ledger is also read by the
 * JASS base-only queries and by progression, so change it with the live value. */
static void apply_attribute_delta(edict_t *unit, int32_t agi, int32_t intel, int32_t str) {
    if ((!agi && !intel && !str) || !unit || !unit->unit_state || !G_UnitIsHero(unit)) return;
    unitState_t *state = unit->unit_state;
    state->hero.bonus_str += str;
    state->hero.bonus_agi += agi;
    state->hero.bonus_intel += intel;
    state->hero.str = (uint32_t)MAX(0, (int32_t)state->hero.str + str);
    state->hero.agi = (uint32_t)MAX(0, (int32_t)state->hero.agi + agi);
    state->hero.intel = (uint32_t)MAX(0, (int32_t)state->hero.intel + intel);
    G_RecomputeHeroStats(unit);
}

static void apply_stat(edict_t *unit, uint32_t code, float sign) {
    apply_attribute_delta(unit, (int32_t)(sign * S_SpellData(code, 1, 1)),
                          (int32_t)(sign * S_SpellData(code, 1, 2)),
                          (int32_t)(sign * S_SpellData(code, 1, 3)));
}

typedef struct {
    uint32_t ids[MAX_ABILITIES * 2 + MAX_HERO_ABILITIES], count;
    int32_t agi, intel, str;
} attributeGrantSum_t;

static void count_attribute_grant(attributeGrantSum_t *sum, uint32_t alias, uint32_t rank) {
    if (!alias || !rank || G_AbilityCode(alias) != MAKEFOURCC('A','a','m','k')) return;
    FOR_LOOP(i, sum->count) if (sum->ids[i] == alias) return;
    if (sum->count >= sizeof(sum->ids) / sizeof(sum->ids[0])) return;
    sum->ids[sum->count++] = alias;
    sum->agi += (int32_t)S_SpellData(alias, rank, 1);
    sum->intel += (int32_t)S_SpellData(alias, rank, 2);
    sum->str += (int32_t)S_SpellData(alias, rank, 3);
}

/* A_DISABLE runs after the grant is removed. Reconcile the distinct, still
 * reachable aliases rather than guessing the old rank from the base code.
 * This is a lifecycle operation, never a per-frame aura or attack query. */
void S_SyncHeroAttributeSkills(edict_t *ent) {
    if (!ent || !ent->unit_state || !G_UnitIsHero(ent)) return;
    unitState_t *state = ent->unit_state;
    edictAbilities_s const *skills = &state->overrides;
    attributeGrantSum_t sum = {0};
    FOR_LOOP(i, skills->added_count)
        count_attribute_grant(&sum, skills->added[i], MAX(1u, skills->added_level[i]));
    FOR_LOOP(i, MAX_HERO_ABILITIES) {
        heroability_t const *rank = state->ranks + i;
        if (!rank->level) continue;
        bool removed = false;
        FOR_LOOP(k, skills->removed_count) if (skills->removed[k] == rank->code) removed = true;
        if (!removed) count_attribute_grant(&sum, rank->code, rank->level);
    }
    if (ent->data.UnitAbilities && ent->data.UnitAbilities->abilList) {
        PARSE_LIST(ent->data.UnitAbilities->abilList, token, parse_segment) {
            if (strlen(token) != 4) continue;
            /* A nested list query can reuse parse_segment's scratch text. */
            uint32_t const alias = FS_SLKKey(token);
            if (G_ActorHasSkill(ent, token)) count_attribute_grant(&sum, alias, 1);
        }
    }
    int32_t const agi = sum.agi - state->skill_bonus_agi;
    int32_t const intel = sum.intel - state->skill_bonus_intel;
    int32_t const str = sum.str - state->skill_bonus_str;
    state->skill_bonus_agi = sum.agi;
    state->skill_bonus_intel = sum.intel;
    state->skill_bonus_str = sum.str;
    apply_attribute_delta(ent, agi, intel, str);
}

BZ_ABILITY_PROC(CAbilityAttributeModSkill) {
    if (msg == A_ENABLE || msg == A_DISABLE || msg == A_UNIT_INIT || msg == A_LEVEL_CHANGED) {
        S_SyncHeroAttributeSkills(ent);
        return true;
    }
    return CAbilityPassive(ent, msg, call);
}

/* Item bonus abilities also work on a unit directly: UnitAddAbility sends
 * A_ENABLE and UnitRemoveAbility A_DISABLE. */
static bool S_ItemBonusMessage(abilityMsg_t msg) {
    return msg == A_ITEM_ADD || msg == A_ITEM_REMOVE || msg == A_ENABLE || msg == A_DISABLE;
}

/* Iatt and Idef are signed integer level fields. Only unit grants scale;
 * an inventory pickup of the same alias is an independent rank-one source. */
static bool granted_combat_stat(abilityitem_t const *item) {
    uint32_t const base = G_AbilityCode(item->code);
    return item->ability &&
           ((base == MAKEFOURCC('A','I','a','t') && item->ability->proc == CAbilityAttackBonus) ||
            (base == MAKEFOURCC('A','I','d','e') && item->ability->proc == CAbilityDefenseBonus));
}

static float granted_combat_amount(uint32_t alias, uint32_t rank) {
    int32_t const levels = G_AbilityData(alias)->levels;
    if (levels > 0) rank = MIN(rank, (uint32_t)levels);
    return truncf(S_SpellData(alias, rank, 1));
}

/* A_ENABLE/A_DISABLE own the rank-one component. Only the difference between
 * the two authored amounts belongs to a change in an active grant's rank. */
void S_AdjustGrantedCombatBonus(edict_t *unit, uint32_t alias, uint32_t old_rank, uint32_t new_rank) {
    if (!unit || !unit->unit_state || old_rank == new_rank) return;
    abilityitem_t const item = S_AbilityItem(alias);
    if (!granted_combat_stat(&item)) return;
    float const delta = granted_combat_amount(alias, new_rank) - granted_combat_amount(alias, old_rank);
    if (item.ability->proc == CAbilityAttackBonus) apply_attack(unit, delta);
    else apply_defense(unit, delta);
}

/* Inventory messages retain the authored alias, including distinct values on stacked items. */
#define BZ_ITEM_BONUS_PROC(NAME, APPLY) \
    BZ_ABILITY_PROC(C##NAME) { \
        if (!S_ItemBonusMessage(msg)) return CAbilityPassive(ent, msg, call); \
        if (!ent || !call || !call->item) return false; \
        float sign = msg == A_ITEM_ADD || msg == A_ENABLE ? 1.0f : -1.0f; \
        bool const ranked = (msg == A_ENABLE || msg == A_DISABLE) && granted_combat_stat(call->item); \
        APPLY(ent, sign * (ranked ? granted_combat_amount(call->item->code, 1) : S_SpellData(call->item->code, 1, 1))); \
        return true; \
    }

BZ_ITEM_BONUS_PROC(AbilityAttackBonus, apply_attack)
BZ_ITEM_BONUS_PROC(AbilityDefenseBonus, apply_defense)
BZ_ITEM_BONUS_PROC(AbilityMaxManaBonus, apply_mana)
BZ_ITEM_BONUS_PROC(AbilityLifeRegenBonus, apply_life_regen)

/* Legacy AIml grants apply rank one immediately. A level write changes
 * what removal subtracts, not the live cap. The surviving difference is
 * permanent. Inventory messages always own an independent rank-one amount. */
BZ_ABILITY_PROC(CAbilityMaxLifeBonus) {
    if (!S_ItemBonusMessage(msg)) return CAbilityPassive(ent, msg, call);
    if (!ent || !ent->unit_state || !call || !call->item) return false;
    uint32_t const alias = call->item->code;
    float const first = S_SpellData(alias, 1, 1);
    if (msg == A_DISABLE && call->level > 1) {
        int32_t const levels = G_AbilityData(alias)->levels;
        if (levels > 1) {
            float const last = S_SpellData(alias, MIN(call->level, (uint32_t)levels), 1);
            /* Transfer the existing grant without moving HP. One live
             * change avoids spurious life-limit events and double clamping. */
            ent->unit_state->temporary_health_bonus -= first;
            ent->unit_state->permanent_health_bonus += first;
            G_ApplyPermanentMaxHealthBonus(ent, -last);
            return true;
        }
    }
    G_ApplyTemporaryMaxHealthBonus(ent, msg == A_ITEM_ADD || msg == A_ENABLE ? first : -first);
    return true;
}

/* Read every attribute from the same alias on acquisition and removal. */
BZ_ABILITY_PROC(CAbilityAttributeBonus) {
    if (!S_ItemBonusMessage(msg)) return CAbilityPassive(ent, msg, call);
    if (!ent || !call || !call->item) return false;
    float sign = msg == A_ITEM_ADD || msg == A_ENABLE ? 1.0f : -1.0f;
    apply_stat(ent, call->item->code, sign);
    return true;
}

/* Item orb family (AIfb/AIlb/AIob/AIpb/AIcb/AIzb, retail parent AIDB).
 * Bonus damage rides CAbilityAttackBonus pickup handling via DataA; this owns
 * the on-hit BuffID state next to S_SlowPoisonOnHit. ROC omits BuffID, so the
 * three buffed orbs fall back to their TFT tokens. AIfb/AIlb/AIpb author no
 * buff in either version. Buffs are state-only like Frost Nova's Bfro: no
 * movement/armor consumer reads Bfro/BIcb/Bfre yet. */
#define ID_ORB_FIRE MAKEFOURCC('A', 'I', 'f', 'b')
#define ID_ORB_LIGHTNING_OLD MAKEFOURCC('A', 'I', 'l', 'b')
#define ID_ORB_FROST MAKEFOURCC('A', 'I', 'o', 'b')
#define ID_ORB_POISON MAKEFOURCC('A', 'I', 'p', 'b')
#define ID_ORB_CORRUPTION MAKEFOURCC('A', 'I', 'c', 'b')
#define ID_ORB_FREEZE MAKEFOURCC('A', 'I', 'z', 'b')
#define ID_ORB_LIGHTNING_TFT MAKEFOURCC('A', 'I', 'l', 'l')
#define ID_ORB_LIGHTNING_PROC MAKEFOURCC('A', 'I', 'p', 'g')
#define ID_ORB_SLOW MAKEFOURCC('A', 'I', 's', 'b')
#define ID_ORB_SLOW_PROC MAKEFOURCC('A', 'I', 'o', 's')

static uint32_t const orb_codes[] = {
    ID_ORB_FIRE, ID_ORB_LIGHTNING_OLD, ID_ORB_LIGHTNING_TFT, ID_ORB_FROST, ID_ORB_POISON, ID_ORB_CORRUPTION, ID_ORB_FREEZE,
};

/* Held AIsr bracers reduce spell damage by their authored percentage. Use the
 * strongest carried reduction once; duplicate item copies do not compound. */
float S_ItemSpellDamageReduction(edict_t const *unit) {
    float reduction = 0.0f;
    if (!unit || !G_InventoryCanUseItems(unit)) return 0.0f;
    FOR_LOOP(slot, G_InventoryCapacity(unit)) {
        edict_t *item = G_InventoryItem((edict_t *)unit, slot);
        cstring_t abilities = item ? G_ItemAbilityList(item) : NULL;
        if (!abilities) continue;
        PARSE_LIST(abilities, name, parse_segment) {
            uint32_t const code = strlen(name) == 4 ? FS_SLKKey(name) : 0;
            float amount;
            if (code != MAKEFOURCC('A','I','s','r')) continue;
            amount = S_SpellData(code, 1, 2); /* Runed Bracers author reduction as DataB. */
            if (amount > 1.0f) amount *= 0.01f;
            reduction = MAX(reduction, MIN(1.0f, MAX(0.0f, amount)));
        }
    }
    return reduction;
}

static cstring_t orb_buff(uint32_t code) {
    static struct { uint32_t code; cstring_t buff; } const fallback[] = {
        { ID_ORB_FROST, "Bfro" },
        { ID_ORB_CORRUPTION, "BIcb" },
        { ID_ORB_FREEZE, "Bfre" },
    };
    cstring_t buff = S_SpellBuffId(code, 1);
    if (buff && strlen(buff) >= 4) return buff;
    FOR_LOOP(i, sizeof(fallback) / sizeof(fallback[0]))
        if (fallback[i].code == G_AbilityCode(code)) return fallback[i].buff;
    return NULL;
}

static void orb_apply(edict_t *attacker, edict_t *target, uint32_t orb, uint32_t *seen, uint32_t *count) {
    cstring_t buff;
    uint32_t level;
    FOR_LOOP(i, *count)
        if (seen[i] == orb) return;
    buff = orb_buff(orb);
    if (!buff) return;
    level = MAX(1, G_UnitAbilityLevel(attacker, orb));
    seen[(*count)++] = orb;
    S_SpellApplyTimedStatus(target, buff, level, S_SpellHeroDuration(orb, level, target));
}

static bool item_has_ability(edict_t const *unit, uint32_t ability) {
    if (!unit || !G_InventoryCanUseItems((edict_t *)unit)) return false;
    FOR_LOOP(slot, G_InventoryCapacity(unit)) {
        edict_t *item = G_InventoryItem((edict_t *)unit, slot);
        cstring_t abilities = item ? G_ItemAbilityList(item) : NULL;
        if (!abilities) continue;
        PARSE_LIST(abilities, name, parse_segment) {
            uint32_t code = strlen(name) == 4 ? FS_SLKKey(name) : 0;
            if (code == ability || (code && G_AbilityCode(code) == ability)) return true;
        }
    }
    return false;
}

/* The TFT Orb of Lightning stores its on-hit spell in UnitID1 (AIpg). DataB
 * is the proc chance on AIll; the nested item Purge row owns its slow and
 * summoned-unit damage values. Invoke that passive spell effect directly so
 * the item proc does not require a command-card ability or mana check. */
static void orb_lightning_on_hit(edict_t *attacker, edict_t *target) {
    abilityitem_t purge;
    spellTarget_t spell_target;
    if (!attacker || !target ||
        !(G_UnitAbilityLevel(attacker, ID_ORB_LIGHTNING_TFT) || item_has_ability(attacker, ID_ORB_LIGHTNING_TFT)) ||
        (float)(rand() % 100) >= S_SpellData(ID_ORB_LIGHTNING_TFT, 1, 2)) return;
    purge = S_AbilityItem(ID_ORB_LIGHTNING_PROC);
    if (!purge.ability || purge.ability->proc != CAbilityPurge) return;
    spell_target = MAKE(spellTarget_t, .type = SPELL_TARGET_UNIT, .entity = target);
    (void)purge.ability->proc(attacker, A_EXECUTE,
        &(abilityCall_t){ .item = &purge, .target = &spell_target });
}

/* Retail Oslo carries AIsb (DataA attack bonus, DataB proc chance,
 * UnitID=AIos). Use AIos's registered Slow ability for target validation,
 * resistance-scaled duration and the shared Bslo modifiers. */
static void orb_slow_on_hit(edict_t *attacker, edict_t *target) {
    abilityitem_t slow;
    spellTarget_t spell_target;
    abilityCall_t call;
    if (!attacker || !target ||
        !(G_UnitAbilityLevel(attacker, ID_ORB_SLOW) || item_has_ability(attacker, ID_ORB_SLOW)) ||
        (float)(rand() % 100) >= S_SpellData(ID_ORB_SLOW, 1, 2)) return;
    slow = S_AbilityItem(ID_ORB_SLOW_PROC);
    if (!slow.ability || slow.ability->proc != CAbilitySlow) return;
    spell_target = MAKE(spellTarget_t, .type = SPELL_TARGET_UNIT, .entity = target);
    call = MAKE(abilityCall_t, .item = &slow, .target = &spell_target);
    if (!slow.ability->proc(attacker, A_VALIDATE, &call)) return;
    (void)slow.ability->proc(attacker, A_EXECUTE, &call);
}

/* Called from S_ResolveAttackHit after a hit lands on an enemy. Checks native
 * orb ownership and held orb items; the same orb from both sources applies once. */
void S_OrbOnHit(edict_t *attacker, edict_t *target) {
    uint32_t seen[sizeof(orb_codes) / sizeof(orb_codes[0])];
    uint32_t count = 0;
    if (!attacker || !target || !S_SpellIsEnemy(attacker, target)) return;
    orb_slow_on_hit(attacker, target);
    orb_lightning_on_hit(attacker, target);
    FOR_LOOP(o, sizeof(orb_codes) / sizeof(orb_codes[0])) {
        /* Owned map aliases carry their own BuffID and duration. */
        abilityAliasRef_t const ref = S_ResolveAbilityAlias(attacker, orb_codes[o]);
        uint32_t const code = ref.alias ? ref.alias : orb_codes[o];
        if (G_UnitAbilityLevel(attacker, code)) orb_apply(attacker, target, code, seen, &count);
    }
    if (!G_InventoryCanUseItems(attacker)) return;
    FOR_LOOP(i, MAX_INVENTORY) {
        edict_t *item = G_InventoryItem(attacker, i);
        cstring_t abilities;
        if (!item) continue;
        abilities = G_ItemAbilityList(item);
        if (!abilities) continue;
        PARSE_LIST(abilities, name, parse_segment) {
            uint32_t code = strlen(name) == 4 ? FS_SLKKey(name) : 0;
            FOR_LOOP(o, sizeof(orb_codes) / sizeof(orb_codes[0]))
                if (code && code == orb_codes[o]) orb_apply(attacker, target, code, seen, &count);
        }
    }
}
