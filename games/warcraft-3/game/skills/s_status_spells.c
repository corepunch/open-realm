#include "s_skills.h"

static cstring_t status_buff_fallback(uint32_t code) {
    if (code == MAKEFOURCC('A', 'c', 'r', 'i') || code == MAKEFOURCC('A', 'C', 'c', 'r')) return "Bcri";
    if (code == MAKEFOURCC('A', 'N', 's', 'o')) return "BNso";
    return NULL;
}

static cstring_t status_buff(abilityitem_t const *spell, uint32_t level) {
    cstring_t buff = S_SpellBuffId(spell->code, level);
    return buff ? buff : status_buff_fallback(spell->code);
}

static bool status_can_allocate(edict_t *caster, edict_t *target, abilityitem_t const *spell) {
    uint32_t level;
    cstring_t buff;
    wc3_status_apply_check_t result;
    if (!caster || !target || !spell) return false;
    level = S_SpellLevel(caster, spell->code);
    buff = status_buff(spell, level);
    result = unit_status_checkapplication(target, &(status_application_t){ .buff = buff, .level = level });
    return result == WC3_STATUS_APPLY_FREE_SLOT || result == WC3_STATUS_APPLY_REUSE;
}

static void status_execute(edict_t *caster, spellTarget_t st, abilityitem_t const *spell) {
    uint32_t level = S_SpellLevel(caster, spell->code);
    cstring_t buff = status_buff(spell, level);
    if (!st.entity || !buff) return;
    heroabilitystatus_t *status = S_SpellApplyTimedTargetStatus(st.entity, spell->code, level, buff,
                                  S_SpellResistantDuration(spell->code, level, st.entity));
    if (status && status->code == MAKEFOURCC('B','c','r','i')) {
        status->buff_flags |= WC3_STATUS_BUFF_NEGATIVE | WC3_STATUS_BUFF_MAGICAL |
                              WC3_STATUS_BUFF_TARGET_ART;
        unit_status_enabletargetart(st.entity, status, "origin");
    }
    else if (status && status->code == MAKEFOURCC('B','N','s','o'))
        status->buff_flags |= WC3_STATUS_BUFF_NEGATIVE | WC3_STATUS_BUFF_MAGICAL;
}

/* ---- Cripple (Acri) -------------------------------------------------------
 * Name=Cripple
 * Ubertip="Reduces movement speed by <Acri,DataA1,%>%, attack rate by <Acri,DataB1,%>%, and damage by <Acri,DataC1,%>% of a target enemy unit. |nLasts <Acri,Dur1> seconds."
 */
static bool cripple_validate(edict_t *caster, spellTarget_t st, abilityitem_t const *spell) {
    return spell && S_SpellIsAliveTarget(st.entity) && S_SpellAllowsDebuffTarget(spell->code, caster, st.entity) &&
        status_can_allocate(caster, st.entity, spell);
}

BZ_VALIDATED_SPELL_PROC(AbilityCripple, cripple_validate, status_execute)

/* DataA = movement speed reduction fraction; DataB = attack rate reduction; DataC = damage reduction. */
float S_CrippleMoveReduction(edict_t const *unit) {
    uint32_t level = G_UnitStatusLevel(unit, MAKEFOURCC('B', 'c', 'r', 'i'));
    return level ? S_SpellData(MAKEFOURCC('A', 'c', 'r', 'i'), level, 1) : 0.0f;
}

float S_CrippleAttackReduction(edict_t const *unit) {
    uint32_t level = G_UnitStatusLevel(unit, MAKEFOURCC('B', 'c', 'r', 'i'));
    return level ? S_SpellData(MAKEFOURCC('A', 'c', 'r', 'i'), level, 2) : 0.0f;
}

float S_CrippleDamageReduction(edict_t const *unit) {
    uint32_t level = G_UnitStatusLevel(unit, MAKEFOURCC('B', 'c', 'r', 'i'));
    return level ? S_SpellData(MAKEFOURCC('A', 'c', 'r', 'i'), level, 3) : 0.0f;
}

/* ---- Soul Burn (ANso) -----------------------------------------------------
 * Name=Soul Burn
 * Ubertip="Wreaths an enemy unit in magical flames which cause <ANso,DataA1> damage per second, prevent the casting of spells, and reduce attack damage by <ANso,DataC1,%>%.|nLasts <ANso,Dur1> seconds."
 */
#define BZ_SILENCE_BUFF MAKEFOURCC('B', 'N', 's', 'i') // rawcode; Silence (ANsi) cast lock
#define BZ_SOUL_BURN_BUFF MAKEFOURCC('B', 'N', 's', 'o') // rawcode; Soul Burn cast lock + drain

/* BNsi (Silence) and BNso (Soul Burn) both reject spell casts with "Silenced." */
bool S_UnitIsSilenced(edict_t const *unit) {
    return unit_hasstatusstate(unit, WC3_STATUS_STATE_SILENCED);
}

static bool soul_burn_validate(edict_t *caster, spellTarget_t st, abilityitem_t const *spell) {
    return st.entity && S_SpellIsAliveTarget(st.entity) && S_SpellIsEnemy(caster, st.entity) &&
        status_can_allocate(caster, st.entity, spell);
}

BZ_VALIDATED_SPELL_PROC(AbilitySoulBurn, soul_burn_validate, status_execute)

/* DataA = damage per second; DataC = attack damage reduction fraction. */
float S_SoulBurnDamageRate(edict_t const *unit) {
    uint32_t level = G_UnitStatusLevel(unit, BZ_SOUL_BURN_BUFF);
    return level ? S_SpellData(MAKEFOURCC('A', 'N', 's', 'o'), level, 1) : 0.0f;
}

float S_SoulBurnDamageReduction(edict_t const *unit) {
    uint32_t level = G_UnitStatusLevel(unit, BZ_SOUL_BURN_BUFF);
    return level ? S_SpellData(MAKEFOURCC('A', 'N', 's', 'o'), level, 3) : 0.0f;
}

/* ---- Taunt (Atau/ANta) ------------------------------------------------------
 * This is a one-shot order redirection, not a lasting forced-target status.
 * Retail caps the number affected at ten regardless of custom DataA values.
 */
#define TAUNT_MAX_TARGETS 10u
typedef struct {
    edict_t *unit;
    float distance;
} tauntTarget_t;

static bool taunt_target_is_repairing(edict_t const *target) {
    buildwork_t const *work = G_GetBuildwork((edict_t *)target);
    abilityitem_t item;
    abilityProc_t proc;

    if (!work || !work->ability) return false;
    item = S_AbilityItem(work->ability);
    proc = item.ability ? item.ability->proc : NULL;
    return proc == CAbilityRepair || proc == CAbilityRepairGeneric;
}

BZ_SIMPLE_SPELL_PROC(AbilityTaunt) {
    uint32_t level = S_SpellLevel(caster, spell->code);
    float area = S_SpellNumber(spell->code, ABILITY_NUMBER_AREA, level);
    uint32_t limit;
    tauntTarget_t *targets;
    uint32_t count = 0;

    G_SpawnAbilityEffectTarget(spell->code, WC3_EFFECT_CASTER, 0, caster, NULL, true);
    if (!globals.num_edicts) return;
    limit = MIN(TAUNT_MAX_TARGETS, globals.num_edicts);
    targets = gi.MemAlloc((size_t)limit * sizeof(*targets));
    if (!targets) return;

    FILTER_EDICTS(target, target != caster && S_SpellAllowsAreaTarget(spell->code, caster, target) &&
                  S_AttackCanTarget(target, caster)) {
        float distance = Vector2_distance(&target->s.origin2, &caster->s.origin2);
        uint32_t insert = 0;
        channel_t const *channel = G_GetChannel(target);
        /* Issuing Attack cancels active channels and repair abilities. Taunt
         * must not interrupt those orders; defer to the unit's current action. */
        if ((channel && channel->code) || taunt_target_is_repairing(target)) continue;
        if (distance > area) continue;
        while (insert < count &&
               (targets[insert].distance < distance ||
                (targets[insert].distance == distance &&
                 targets[insert].unit->s.number < target->s.number))) insert++;
        if (insert >= limit) continue;
        if (count < limit) count++;
        for (uint32_t i = count - 1; i > insert; i--) targets[i] = targets[i - 1];
        targets[insert] = (tauntTarget_t){ .unit = target, .distance = distance };
    }
    FOR_LOOP(i, count) order_attack(targets[i].unit, caster);
    gi.MemFree(targets);
}

/* ---- Poison attacks (Aven/Apoi/Apo2) ---------------------------------------
 * Name=Envenomed Spears / Poison Sting / Orb of Venom (Poison Attack)
 * Ubertip="Deals <Aven,DataA1> poison damage per second. |nLasts <Aven,Dur1> seconds."
 * Passive on-hit poison like Slow Poison. ROC omits BuffID; TFT authors the
 * "Bpoi,Bpsd" pair (Aven/Apoi) or "BIpb,BIpd" (Apo2 item orb).
 * DataA is authored poison DPS. The first buff token owns a deterministic
 * one-second status pulse; the second token remains presentation/state only.
 */
#define ID_VENOM_SPEARS MAKEFOURCC('A', 'v', 'e', 'n')
#define ID_POISON_ATTACK MAKEFOURCC('A', 'p', 'o', 'i')
#define ID_POISON_ORB MAKEFOURCC('A', 'p', 'o', '2')

#define POISON_TICK_MS 1000 // milliseconds; DataA is poison damage per second

static void poison_tick(edict_t *target, heroabilitystatus_t *slot) {
    edict_t *source;
    float damage;

    if (!target || !slot || !slot->level || !slot->data || !slot->rank) return;
    source = slot->source;
    if (!source || !source->inuse || source->spawn_time != slot->source_spawn_time) return;
    damage = MAX(0.0f, S_SpellData(slot->data, slot->rank, 1));
    while (unit_status_take_due_tick(slot, POISON_TICK_MS, G_Time())) {
        /* Damage updates victim statuses too; advance before applying it so the
         * recursive update cannot repeat this pulse. */
        /* Deadline already advanced by the shared scheduler helper. */
        if (damage > 0.0f) S_SpellDamage(target, source, (int)damage);
        if (M_IsDead(target)) break;
    }
}

BZ_ABILITY_PROC(CAbilityPoisonAttack) {
    if (msg == A_STATUS_TICK && call && call->status.slot) { poison_tick(ent, call->status.slot); return true; }
    if (msg == A_STATUS_DEATH && call && call->status.slot) { unit_expirestatus(ent, call->status.slot); return true; }
    return CAbilityPassive(ent, msg, call);
}

static uint32_t const poison_codes[] = { ID_VENOM_SPEARS, ID_POISON_ATTACK, ID_POISON_ORB };

static cstring_t poison_buffs(uint32_t code) {
    static struct { uint32_t code; cstring_t buffs; } const fallback[] = {
        { ID_VENOM_SPEARS, "Bpoi,Bpsd" },
        { ID_POISON_ATTACK, "Bpoi,Bpsd" },
        { ID_POISON_ORB, "BIpb,BIpd" },
    };
    cstring_t buffs = G_AbilityLevel(code, 1)->buffID;
    if (buffs && strlen(buffs) >= 4) return buffs;
    FOR_LOOP(i, sizeof(fallback) / sizeof(fallback[0]))
        if (fallback[i].code == G_AbilityCode(code)) return fallback[i].buffs;
    return NULL;
}

static void poison_apply(edict_t *attacker, edict_t *target, uint32_t code, uint32_t *seen, uint32_t *count) {
    cstring_t buffs;
    uint32_t level;
    FOR_LOOP(i, *count)
        if (seen[i] == code) return;
    buffs = poison_buffs(code);
    if (!buffs) return;
    level = MAX(1, G_UnitAbilityLevel(attacker, code));
    seen[(*count)++] = code;
    for (uint32_t buff_index = 0;; buff_index++) {
        cstring_t buff = S_SpellBuffToken(buffs, buff_index);
        heroabilitystatus_t *slot;
        uint32_t next_tick = 0;

        if (!buff) break;
        if (buff_index == 0) {
            slot = unit_findstatus(target, FS_SLKKey(buff));
            if (slot && slot->data == code && slot->source == attacker &&
                slot->source_spawn_time == attacker->spawn_time) next_tick = slot->next_tick;
        }
        slot = S_SpellApplyTimedStatus(target, buff, level, S_SpellResistantDuration(code, level, target));
        /* Both authored buff tokens remain visible state, but only the first
         * owns the poison pulse so a Bpoi/Bpsd pair does not double DataA DPS.
         * Same-source refresh keeps its existing pulse deadline; a new source
         * starts a fresh one-second phase. */
        /* Poison attack tokens are physical; never grant spell-transfer
         * eligibility. Custom BuffIDs are left unclassified. */
        if (slot && (slot->code == MAKEFOURCC('B','p','o','i') ||
                     slot->code == MAKEFOURCC('B','p','s','d') ||
                     slot->code == MAKEFOURCC('B','I','p','b') ||
                     slot->code == MAKEFOURCC('B','I','p','d')))
            slot->buff_flags = (slot->buff_flags & ~(WC3_STATUS_BUFF_MAGICAL | WC3_STATUS_BUFF_TRANSFERABLE)) |
                               WC3_STATUS_BUFF_NEGATIVE | WC3_STATUS_BUFF_PHYSICAL;
        if (slot && buff_index == 0) {
            slot->data = code;
            slot->source_ability = code;
            slot->rank = level;
            slot->source = attacker;
            slot->source_spawn_time = attacker->spawn_time;
            slot->next_tick = next_tick ? next_tick : G_Time() + POISON_TICK_MS;
        }
    }
}

/* Called from S_ResolveAttackHit after a hit lands on an enemy. Checks native
 * poison ownership and held poison-orb items; the same poison from both applies once. */
void S_PoisonOnHit(edict_t *attacker, edict_t *target) {
    uint32_t seen[sizeof(poison_codes) / sizeof(poison_codes[0])];
    uint32_t count = 0;
    if (!attacker || !target || !S_SpellIsEnemy(attacker, target)) return;
    /* Resolve the owned alias: a custom alias authors its own BuffID and
     * duration, which map triggers may test on the target. */
    FOR_LOOP(o, sizeof(poison_codes) / sizeof(poison_codes[0])) {
        abilityAliasRef_t const ref = S_ResolveAbilityAlias(attacker, poison_codes[o]);
        uint32_t const code = ref.alias ? ref.alias : poison_codes[o];
        if (G_UnitAbilityLevel(attacker, code)) poison_apply(attacker, target, code, seen, &count);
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
            FOR_LOOP(o, sizeof(poison_codes) / sizeof(poison_codes[0]))
                if (code && code == poison_codes[o]) poison_apply(attacker, target, code, seen, &count);
        }
    }
}
