#include "s_skills.h"

#define ID_BRILLIANCE MAKEFOURCC('A', 'H', 'a', 'b')
#define ID_DEVOTION_AURA MAKEFOURCC('A', 'H', 'a', 'd')
#define ID_CRITICAL_STRIKE MAKEFOURCC('A', 'O', 'c', 'r')
#define ID_CREEP_CRITICAL_STRIKE MAKEFOURCC('A', 'C', 'c', 't')
#define ID_SPIKED_CARAPACE MAKEFOURCC('A', 'U', 't', 's')
#define ID_SPIKED_BARRICADES MAKEFOURCC('A', 's', 'p', 'i')
#define ID_PULVERIZE MAKEFOURCC('A', 'w', 'a', 'r')
#define ID_UNHOLY_AURA MAKEFOURCC('A', 'U', 'a', 'u')
#define ID_ENDURANCE_AURA MAKEFOURCC('A', 'O', 'a', 'e')
#define ID_EVASION MAKEFOURCC('A', 'E', 'e', 'v')
#define ID_VAMPIRIC_AURA MAKEFOURCC('A', 'U', 'a', 'v')
#define ID_THORNS_AURA MAKEFOURCC('A', 'E', 'a', 'h')
#define ID_MANA_SHIELD MAKEFOURCC('A', 'N', 'm', 's')
#define ID_DRUNKEN_BRAWLER MAKEFOURCC('A', 'N', 'd', 'b')
#define ID_DRUNKEN_BRAWLER_CAMPAIGN MAKEFOURCC('A','c','d','b')
#define ID_SEARING_ARROWS MAKEFOURCC('A', 'H', 'f', 'a')
#define ID_DESTROYER_ORB MAKEFOURCC('A', 'f', 'a', 'k')
#define ID_COLD_ARROWS MAKEFOURCC('A', 'H', 'c', 'a')
#define ID_FROST_ATTACK MAKEFOURCC('A', 'f', 'r', 'a')
#define ID_POISON_ARROWS MAKEFOURCC('A', 'E', 'p', 'a')
#define ID_TRUESHOT_AURA MAKEFOURCC('A', 'E', 'a', 'r')
#define ID_SLOW_AURA MAKEFOURCC('A', 'a', 's', 'l')
#define ID_COMMAND_AURA MAKEFOURCC('A', 'C', 'a', 'c')
#define ID_COMMAND_AURA_NEUTRAL MAKEFOURCC('A', 'O', 'a', 'c')
#define ID_WAR_DRUMS MAKEFOURCC('A', 'a', 'k', 'b')

/* TFT Frost Attack (Afra) is implemented by the passive-ability class and
 * inherits APas as its base code. Preserve its alias identity for attack
 * damage and status application. */
static bool cold_attack_ability(uint32_t code) {
    uint32_t const base = G_AbilityCode(code);
    return code == ID_FROST_ATTACK || base == ID_FROST_ATTACK || base == ID_COLD_ARROWS;
}

#define ID_REGEN_LIFE_ORC MAKEFOURCC('A', 'o', 'a', 'r')
#define ID_REGEN_LIFE_BLIGHT MAKEFOURCC('A', 'a', 'b', 'r')
#define ID_REGEN_MANA MAKEFOURCC('A', 'a', 'r', 'm')

typedef struct {
    uint32_t alias;
    uint32_t level;
} auraAbilityRef_t;

typedef struct {
    uint32_t code, data;
    bool enemy;
} aura_cache_key_t;

enum { HERO_AURA_CACHE_KEYS = 14 };

static aura_cache_key_t const aura_cache_keys[HERO_AURA_CACHE_KEYS] = {
    { ID_BRILLIANCE, 1 },
    { ID_DEVOTION_AURA, 1 },
    { ID_UNHOLY_AURA, 1 },
    { ID_UNHOLY_AURA, 2 },
    { ID_ENDURANCE_AURA, 1 },
    { ID_ENDURANCE_AURA, 2 },
    { ID_VAMPIRIC_AURA, 1 },
    { ID_TRUESHOT_AURA, 1 },
    { ID_THORNS_AURA, 1 },
    { ID_COMMAND_AURA, 1 },
    { ID_COMMAND_AURA_NEUTRAL, 1 },
    { ID_WAR_DRUMS, 1 },
    { ID_SLOW_AURA, 1, true },
    { ID_SLOW_AURA, 2, true }
};

/* Distinct provider families, in lookup order.  `combat` below can reference
 * the same owned ability more than once for its separate data columns. */
typedef enum {
    AURA_OWNED_LIFE_ORC,
    AURA_OWNED_LIFE_BLIGHT,
    AURA_OWNED_MANA,
    AURA_OWNED_DEVOTION,
    AURA_OWNED_UNHOLY,
    AURA_OWNED_BRILLIANCE,
    AURA_OWNED_ENDURANCE,
    AURA_OWNED_VAMPIRIC,
    AURA_OWNED_TRUESHOT,
    AURA_OWNED_THORNS,
    AURA_OWNED_COMMAND,
    AURA_OWNED_COMMAND_NEUTRAL,
    AURA_OWNED_WAR_DRUMS,
    AURA_OWNED_SLOW,
    AURA_OWNED_COUNT
} auraOwnedSlot_t;

static uint32_t const aura_owned_codes[AURA_OWNED_COUNT] = {
    ID_REGEN_LIFE_ORC, ID_REGEN_LIFE_BLIGHT, ID_REGEN_MANA,
    ID_DEVOTION_AURA, ID_UNHOLY_AURA, ID_BRILLIANCE,
    ID_ENDURANCE_AURA, ID_VAMPIRIC_AURA, ID_TRUESHOT_AURA,
    ID_THORNS_AURA, ID_COMMAND_AURA, ID_COMMAND_AURA_NEUTRAL,
    ID_WAR_DRUMS, ID_SLOW_AURA
};

/* Parallel to aura_cache_keys: an authored combat DataA/DataB entry always
 * refers to exactly one resolved owned aura family. Avoid searching the
 * 14-family table again for every combat key on every provider refresh. */
static uint8_t const aura_combat_owned_slots[HERO_AURA_CACHE_KEYS] = {
    AURA_OWNED_BRILLIANCE, AURA_OWNED_DEVOTION,
    AURA_OWNED_UNHOLY, AURA_OWNED_UNHOLY,
    AURA_OWNED_ENDURANCE, AURA_OWNED_ENDURANCE,
    AURA_OWNED_VAMPIRIC, AURA_OWNED_TRUESHOT,
    AURA_OWNED_THORNS, AURA_OWNED_COMMAND,
    AURA_OWNED_COMMAND_NEUTRAL, AURA_OWNED_WAR_DRUMS,
    AURA_OWNED_SLOW, AURA_OWNED_SLOW
};

typedef struct {
    edict_t *source;
    bool active;
    auraAbilityRef_t life_orc;
    auraAbilityRef_t life_blight;
    auraAbilityRef_t mana;
    auraAbilityRef_t devotion;
    auraAbilityRef_t unholy;
    auraAbilityRef_t endurance;
    auraAbilityRef_t combat[HERO_AURA_CACHE_KEYS];
    /* Bit 0 is the primary resolver, bit i+1 an additional script grant.
     * Aliases of one procedure may have different relations or marker IDs. */
    uint64_t candidates[HERO_AURA_CACHE_KEYS];
} regenAuraSource_t;
_Static_assert(MAX_ABILITIES < 64, "combat aura grant index must fit its mask");

/* Ability ownership is stable across most simulation frames. Keep the resolved
 * aura families per edict and invalidate at the narrow ownership mutation
 * points; the live provider/effect snapshot below is still rebuilt per frame. */
typedef struct {
    edict_t *unit;
    unitState_t *unit_state;
    UnitAbilities_t const *unit_abilities;
    cstring_t ability_list;
    uint32_t spawn_time;
    uint32_t class_id;
    uint32_t ability_generation;
    uint32_t ownership_generation;
    uint32_t global_generation;
    auraAbilityRef_t owned[AURA_OWNED_COUNT];
    bool valid;
} auraOwnedAbilityCacheEntry_t;

static auraOwnedAbilityCacheEntry_t aura_owned_ability_cache[MAX_ENTITIES];
static uint32_t aura_owned_ability_generation[MAX_ENTITIES];
static uint32_t aura_owned_ability_global_generation = 1;

typedef enum {
    REGEN_FAMILY_LIFE_ORC,
    REGEN_FAMILY_LIFE_BLIGHT,
    REGEN_FAMILY_MANA,
    REGEN_FAMILY_COUNT
} regenFamily_t;

typedef enum {
    REGEN_VALUE_NORMAL,
    REGEN_VALUE_MAXIMUM,
    REGEN_VALUE_COUNT
} regenValue_t;

static regenAuraSource_t regen_sources[MAX_ENTITIES];
static uint32_t regen_source_count;
static uint32_t regen_cache_frame = UINT_MAX;
static uint32_t regen_cache_generation = UINT_MAX;
static edict_t *regen_overlays[MAX_ENTITIES][REGEN_FAMILY_COUNT];
static edict_t *brilliance_overlays[MAX_ENTITIES];
static edict_t *devotion_overlays[MAX_ENTITIES];
static edict_t *unholy_overlays[MAX_ENTITIES];
static edict_t *endurance_overlays[MAX_ENTITIES];
static edict_t *vampiric_overlays[MAX_ENTITIES];
static edict_t *thorns_overlays[MAX_ENTITIES];
static edict_t *trueshot_overlays[MAX_ENTITIES];
/* Ability TargetArt on the caster. Recipient slots above keep BuffID TargetArt. */
static edict_t *brilliance_source_fx[MAX_ENTITIES];
static edict_t *devotion_source_fx[MAX_ENTITIES];
static edict_t *unholy_source_fx[MAX_ENTITIES];
static edict_t *endurance_source_fx[MAX_ENTITIES];
static edict_t *vampiric_source_fx[MAX_ENTITIES];
static edict_t *thorns_source_fx[MAX_ENTITIES];
static edict_t *trueshot_source_fx[MAX_ENTITIES];
/* Visual-only, rebuilt on level/map reset and save restore. The per-entity
 * generation checks avoid retaining an effect across recycled edict slots. */
static edict_t *spiked_barricades_fx[MAX_ENTITIES];
static uint32_t devotion_recipient_buff[MAX_ENTITIES];
static uint32_t unholy_recipient_buff[MAX_ENTITIES];
static uint32_t brilliance_recipient_buff[MAX_ENTITIES];
static uint32_t endurance_recipient_buff[MAX_ENTITIES];
static uint32_t vampiric_recipient_buff[MAX_ENTITIES];
static uint32_t thorns_recipient_buff[MAX_ENTITIES];
static uint32_t trueshot_recipient_buff[MAX_ENTITIES];
static uint32_t regen_value_next_update[MAX_ENTITIES];
static uint32_t regen_visual_next_update[MAX_ENTITIES];
static void const *regen_value_ability_data[MAX_ENTITIES];

static uint8_t aura_cache_attack_profile[MAX_ENTITIES];
static float aura_cache[MAX_ENTITIES][sizeof(aura_cache_keys) / sizeof(*aura_cache_keys)];
static uint32_t aura_cache_next_update[MAX_ENTITIES];
static uint32_t aura_cache_generation[MAX_ENTITIES];
static uint32_t aura_cache_last_time = UINT_MAX;
#ifdef BZ_TESTS
static uint32_t test_hero_aura_alias_resolves;
void S_TestResetHeroAuraAliasResolves(void) { test_hero_aura_alias_resolves = 0; }
uint32_t S_TestHeroAuraAliasResolves(void) { return test_hero_aura_alias_resolves; }
#endif

static regenFamily_t regen_family(uint32_t base_code);

/* Invalidate deadlines when a new map or test resets the simulation clock. */
static void aura_cache_update_time(void) {
    if (level.time < aura_cache_last_time) {
        memset(regen_value_next_update, 0, sizeof(regen_value_next_update));
        memset(regen_visual_next_update, 0, sizeof(regen_visual_next_update));
        memset(regen_value_ability_data, 0, sizeof(regen_value_ability_data));
        memset(aura_cache_next_update, 0, sizeof(aura_cache_next_update));
        memset(aura_cache_generation, 0, sizeof(aura_cache_generation));
        memset(devotion_recipient_buff, 0, sizeof(devotion_recipient_buff));
        memset(unholy_recipient_buff, 0, sizeof(unholy_recipient_buff));
        memset(brilliance_recipient_buff, 0, sizeof(brilliance_recipient_buff));
        memset(endurance_recipient_buff, 0, sizeof(endurance_recipient_buff));
        memset(vampiric_recipient_buff, 0, sizeof(vampiric_recipient_buff));
        memset(thorns_recipient_buff, 0, sizeof(thorns_recipient_buff));
        memset(trueshot_recipient_buff, 0, sizeof(trueshot_recipient_buff));
        memset(spiked_barricades_fx, 0, sizeof(spiked_barricades_fx));
    }
    aura_cache_last_time = level.time;
}

/* Cairne's TFT Endurance Aura row is a concrete hero alias. Keep its family
 * identity even when a data source omits or fails to resolve the `code=AOae`
 * ancestry at runtime. */
static bool aura_alias_matches_base(uint32_t alias, uint32_t base_code) {
    return alias == base_code || G_AbilityCode(alias) == base_code ||
        (base_code == ID_ENDURANCE_AURA && alias == MAKEFOURCC('A','O','r','2'));
}

/* Shared owned-alias resolver: actual rawcode plus actual rank for base_code,
 * across native abilList, runtime-added abilities (honoring removals) and
 * ranked hero slots, via the authored code mapping. */
abilityAliasRef_t S_ResolveAbilityAlias(edict_t *ent, uint32_t base_code) {
    abilityAliasRef_t result = {0};
    char alias_name[5] = {0};
    if (!ent || !base_code) return result;
    if (ent->data.UnitAbilities && ent->data.UnitAbilities->abilList) {
        PARSE_LIST(ent->data.UnitAbilities->abilList, token, parse_segment) {
            uint32_t alias = 0;
            if (strlen(token) != 4 || !G_ActorHasSkill(ent, token)) continue;
            memcpy(&alias, token, sizeof(alias));
            if (aura_alias_matches_base(alias, base_code)) {
                result.alias = alias;
                result.level = 1;
                return result;
            }
        }
    }
    FOR_LOOP(i, (ent->unit_state ? ARRAY_COUNT(ent->unit_state->overrides.added) : 0)) {
        uint32_t const alias = ent->unit_state->overrides.added[i];
        if (!alias) continue;
        memcpy(alias_name, &alias, 4);
        if (G_ActorHasSkill(ent, alias_name) && aura_alias_matches_base(alias, base_code)) {
            result.alias = alias;
            result.level = MAX(1u, ent->unit_state->overrides.added_level[i]);
            return result;
        }
    }
    FOR_LOOP(i, ent->unit_state ? MAX_HERO_ABILITIES : 0) {
        heroability_t const *hero = ent->unit_state->ranks + i;
        if (hero->level && aura_alias_matches_base(hero->code, base_code)) {
            result.alias = hero->code;
            result.level = hero->level;
            return result;
        }
    }
    /* The Lion Horn is a source of Devotion Aura even though AIad's raw
     * parent is `aura`, not AHad. Only inspect inventory for this concrete
     * aura family; unrelated item abilities are not innate unit skills. */
    if (base_code == ID_DEVOTION_AURA && G_InventoryCanUseItems(ent)) {
        FOR_LOOP(i, G_InventoryCapacity(ent)) {
            edict_t *item = G_InventoryItem(ent, i);
            cstring_t list = G_ItemAbilityList(item);
            if (!list) continue;
            PARSE_LIST(list, token, parse_segment) {
                if (strlen(token) != 4) continue;
                uint32_t const alias = FS_SLKKey(token);
                abilityitem_t const entry = S_AbilityItem(alias);
                if (entry.ability && entry.ability->proc == CAbilityAuraDevotion) {
                    result.alias = alias;
                    result.level = 1;
                    return result;
                }
            }
        }
    }
    return result;
}

static auraAbilityRef_t actor_aura_ability(edict_t *ent, uint32_t base_code) {
#ifdef BZ_TESTS
    test_hero_aura_alias_resolves++;
#endif
    abilityAliasRef_t resolved = S_ResolveAbilityAlias(ent, base_code);
    auraAbilityRef_t result = { resolved.alias, resolved.level };
    return result;
}

/* AbilityData ancestry depends on the rawcode and data generation, not on
 * the owning unit. Cache both positive and negative aura-family classifications
 * across provider updates while keeping ownership/ranks live every frame.
 * A code may match its rawcode family AND a different inherited base family;
 * using a bitmask preserves S_ResolveAbilityAlias's per-family precedence. */
#define AURA_FAMILY_CLASS_CACHE_SIZE 256u
typedef struct {
    uint32_t alias, generation, family_mask;
    bool valid;
} auraFamilyClassEntry_t;
static auraFamilyClassEntry_t aura_family_class_cache[AURA_FAMILY_CLASS_CACHE_SIZE];

#ifdef BZ_TESTS
static uint32_t test_aura_class_resolves, test_aura_ownership_checks;
static bool test_aura_owned_cache_enabled;
void S_TestResetAuraClassificationCache(void) {
    memset(aura_family_class_cache, 0, sizeof(aura_family_class_cache));
    test_aura_class_resolves = test_aura_ownership_checks = 0;
}
uint32_t S_TestAuraClassResolves(void) { return test_aura_class_resolves; }
uint32_t S_TestAuraOwnershipChecks(void) { return test_aura_ownership_checks; }
void S_TestUseAuraOwnershipCache(bool enabled) { test_aura_owned_cache_enabled = enabled; }
#endif

static uint32_t aura_owned_family_mask(uint32_t alias) {
    uint32_t hash, base, mask = 0;
    uint32_t const generation = G_AbilityDataGeneration();
    auraFamilyClassEntry_t *entry;
    if (!alias) return 0;
    hash = alias * 0x9e3779b1u;
    hash ^= hash >> 16;
    entry = &aura_family_class_cache[hash & (AURA_FAMILY_CLASS_CACHE_SIZE - 1u)];
    if (entry->valid && entry->alias == alias && entry->generation == generation)
        return entry->family_mask;
#ifdef BZ_TESTS
    test_aura_class_resolves++;
#endif
    base = G_AbilityCode(alias);
    /* AIad and custom item Devotion auras have code=aura, not AHad. */
    { abilityitem_t const item = S_AbilityItem(alias);
      if (item.ability && item.ability->proc == CAbilityAuraDevotion)
          mask |= 1u << AURA_OWNED_DEVOTION; }
    FOR_LOOP(i, AURA_OWNED_COUNT) {
        if (aura_alias_matches_base(alias, aura_owned_codes[i]) || aura_owned_codes[i] == base)
            mask |= 1u << i;
    }
    *entry = (auraFamilyClassEntry_t){ alias, generation, mask, true };
    return mask;
}

/* Record only the matched families, preserving the first matching alias in
 * native -> runtime-added -> ranked hero order. */
static void aura_record_owned_alias(auraAbilityRef_t resolved[AURA_OWNED_COUNT],
                                    uint32_t alias, uint32_t level, uint32_t mask) {
    while (mask) {
        uint32_t const i = (uint32_t)__builtin_ctz(mask);
        mask &= mask - 1;
        if (!resolved[i].alias) {
            resolved[i].alias = alias;
            resolved[i].level = level;
        }
    }
}

/* Filter unrelated abilities before costly live ownership tests. This resolver
 * is the cache-miss path; its result is invalidated when ownership changes. */
static void aura_resolve_owned_abilities_uncached(edict_t *ent, auraAbilityRef_t resolved[AURA_OWNED_COUNT]) {
    char alias_name[5] = {0};
    memset(resolved, 0, sizeof(*resolved) * AURA_OWNED_COUNT);
    if (!ent) return;
#ifdef BZ_TESTS
    test_hero_aura_alias_resolves++;
#endif
    /* Entities without unit ability metadata or unit state cannot contribute
     * authored, inventory, runtime-added, or ranked aura abilities. They are
     * common in large maps (for example destructables), so avoid inventory
     * and override probes for them during the per-frame provider scan. */
    if (!ent->data.UnitAbilities && !ent->unit_state) return;
    if (ent->data.UnitAbilities && ent->data.UnitAbilities->abilList) {
        PARSE_LIST(ent->data.UnitAbilities->abilList, token, parse_segment) {
            uint32_t alias = 0, mask;
            if (strlen(token) != 4) continue;
            memcpy(&alias, token, sizeof(alias));
            mask = aura_owned_family_mask(alias);
            if (!mask) continue;
#ifdef BZ_TESTS
            test_aura_ownership_checks++;
#endif
            if (G_ActorHasSkill(ent, token))
                aura_record_owned_alias(resolved, alias, 1, mask);
        }
    }
    FOR_LOOP(i, (ent->unit_state ? ARRAY_COUNT(ent->unit_state->overrides.added) : 0)) {
        uint32_t const alias = ent->unit_state->overrides.added[i];
        uint32_t mask;
        if (!alias) continue;
        mask = aura_owned_family_mask(alias);
        if (!mask) continue;
        memcpy(alias_name, &alias, 4);
#ifdef BZ_TESTS
        test_aura_ownership_checks++;
#endif
        if (G_ActorHasSkill(ent, alias_name))
            aura_record_owned_alias(resolved, alias, MAX(1u, ent->unit_state->overrides.added_level[i]), mask);
    }
    /* Item-owned aura abilities require physical inventory state. Most map
     * units have no inventory component; skip the inventory ability/data
     * lookup entirely for them during the per-frame aura provider scan. */
    if (ent->inventory && G_InventoryCanUseItems(ent)) {
        FOR_LOOP(slot, G_InventoryCapacity(ent)) {
            edict_t *item = G_InventoryItem(ent, slot);
            cstring_t abilities = item ? G_ItemAbilityList(item) : NULL;
            if (!abilities) continue;
            PARSE_LIST(abilities, token, parse_segment) {
                uint32_t alias = 0, mask;
                if (strlen(token) != 4) continue;
                memcpy(&alias, token, sizeof(alias));
                mask = aura_owned_family_mask(alias);
                if (mask) aura_record_owned_alias(resolved, alias, 1, mask);
            }
        }
    }
    FOR_LOOP(i, (ent->unit_state ? MAX_HERO_ABILITIES : 0)) {
        heroability_t const *hero = ent->unit_state->ranks + i;
        if (hero->level) {
            uint32_t const mask = aura_owned_family_mask(hero->code);
            if (mask) aura_record_owned_alias(resolved, hero->code, hero->level, mask);
        }
    }
}

static void aura_resolve_owned_abilities(edict_t *ent, auraAbilityRef_t resolved[AURA_OWNED_COUNT]) {
#ifdef BZ_TESTS
    if (!test_aura_owned_cache_enabled) {
        aura_resolve_owned_abilities_uncached(ent, resolved);
        return;
    }
#endif
    auraOwnedAbilityCacheEntry_t *entry;
    uint32_t index, ability_generation, ownership_generation;
    cstring_t ability_list;

    if (!ent || ent->s.number >= MAX_ENTITIES || !g_edicts || g_edicts + ent->s.number != ent) {
        aura_resolve_owned_abilities_uncached(ent, resolved);
        return;
    }
    index = ent->s.number;
    ability_generation = G_AbilityDataGeneration();
    ownership_generation = aura_owned_ability_generation[index];
    ability_list = ent->data.UnitAbilities ? ent->data.UnitAbilities->abilList : NULL;
    entry = aura_owned_ability_cache + index;
    if (entry->valid && entry->unit == ent && entry->spawn_time == ent->spawn_time &&
        entry->class_id == ent->class_id && entry->unit_state == ent->unit_state &&
        entry->unit_abilities == ent->data.UnitAbilities && entry->ability_list == ability_list &&
        entry->ability_generation == ability_generation &&
        entry->global_generation == aura_owned_ability_global_generation &&
        entry->ownership_generation == ownership_generation) {
        memcpy(resolved, entry->owned, sizeof(entry->owned));
        return;
    }

    aura_resolve_owned_abilities_uncached(ent, resolved);
    entry->unit = ent;
    entry->spawn_time = ent->spawn_time;
    entry->class_id = ent->class_id;
    entry->unit_state = ent->unit_state;
    entry->unit_abilities = ent->data.UnitAbilities;
    entry->ability_list = ability_list;
    entry->ability_generation = ability_generation;
    entry->ownership_generation = ownership_generation;
    entry->global_generation = aura_owned_ability_global_generation;
    memcpy(entry->owned, resolved, sizeof(entry->owned));
    entry->valid = true;
}

#ifdef BZ_TESTS
/* Regression oracle: the indexed discovery must agree with the original
 * standalone resolver for every aura family, including alias/rawcode rank. */
bool S_TestAuraDiscoveryMatchesResolver(edict_t *ent) {
    auraAbilityRef_t resolved[AURA_OWNED_COUNT];
    aura_resolve_owned_abilities(ent, resolved);
    FOR_LOOP(i, HERO_AURA_CACHE_KEYS) {
        if (aura_cache_keys[i].code != aura_owned_codes[aura_combat_owned_slots[i]]) return false;
    }
    FOR_LOOP(i, AURA_OWNED_COUNT) {
        abilityAliasRef_t const expected = S_ResolveAbilityAlias(ent, aura_owned_codes[i]);
        if (resolved[i].alias != expected.alias || resolved[i].level != expected.level)
            return false;
    }
    return true;
}
#endif

static auraAbilityRef_t unit_ability_with_proc(edict_t *ent, abilityProc_t proc) {
    auraAbilityRef_t result = {0};
    char alias_name[5] = {0};
    if (!ent || !proc) return result;
    if (ent->data.UnitAbilities && ent->data.UnitAbilities->abilList) {
        PARSE_LIST(ent->data.UnitAbilities->abilList, token, parse_segment) {
            uint32_t alias = 0;
            abilityitem_t item;
            if (strlen(token) != 4 || !G_ActorHasSkill(ent, token)) continue;
            memcpy(&alias, token, sizeof(alias));
            item = S_AbilityItem(alias);
            if (item.ability && item.ability->proc == proc) {
                result.alias = alias; result.level = 1; return result;
            }
        }
    }
    FOR_LOOP(i, (ent->unit_state ? ARRAY_COUNT(ent->unit_state->overrides.added) : 0)) {
        uint32_t const alias = ent->unit_state->overrides.added[i];
        abilityitem_t item;
        if (!alias) continue;
        memcpy(alias_name, &alias, 4);
        item = S_AbilityItem(alias);
        if (G_ActorHasSkill(ent, alias_name) && item.ability && item.ability->proc == proc) {
            result.alias = alias; result.level = MAX(1u, ent->unit_state->overrides.added_level[i]); return result;
        }
    }
    FOR_LOOP(i, ent->unit_state ? MAX_HERO_ABILITIES : 0) {
        heroability_t const *hero = ent->unit_state->ranks + i;
        abilityitem_t item;
        if (!hero->level) continue;
        item = S_AbilityItem(hero->code);
        if (item.ability && item.ability->proc == proc) {
            result.alias = hero->code; result.level = hero->level; return result;
        }
    }
    return result;
}

static auraAbilityRef_t mana_shield_ability(edict_t *ent) {
    auraAbilityRef_t ref = actor_aura_ability(ent, ID_MANA_SHIELD);
    return ref.alias ? ref : unit_ability_with_proc(ent, CAbilityManaShield);
}

/* Static scenery, hidden, and gameplay-invisible actors do not participate in auras.
 * RF_HIDDEN covers ShowUnit-style hidden state and temporary invisibility such as
 * Invisibility/Wind Walk; Permanent Invisibility and Shadow Meld are tracked
 * independently. Fog visibility and detector state are deliberately irrelevant:
 * detection reveals an invisible actor to a viewer, but does not reactivate auras. */
bool S_AuraUnitActive(edict_t const *unit) {
    return unit && unit->inuse && !M_IsDead(unit) &&
           !(unit->svflags & SVF_STATIC_SCENERY) &&
           !(unit->s.renderfx & RF_HIDDEN) &&
           !S_PermanentInvisibilityActive(unit) && !S_GhostActive(unit) && !S_ShadowMeldActive(unit);
}

static bool aura_target_has_token(cstring_t targets, cstring_t full, cstring_t short_name) {
    char token[32];
    cstring_t cursor = targets;

    while (cursor && *cursor) {
        size_t len = 0;
        while (*cursor == ',' || isspace((unsigned char)*cursor)) cursor++;
        while (*cursor && *cursor != ',' && len + 1 < sizeof(token)) token[len++] = *cursor++;
        while (len && isspace((unsigned char)token[len - 1])) len--;
        token[len] = '\0';
        if (!strcasecmp(token, full) || (short_name && !strcasecmp(token, short_name))) return true;
        while (*cursor && *cursor != ',') cursor++;
    }
    return false;
}

static bool aura_allows_target(edict_t *source, edict_t *target, cstring_t targets) {
    bool is_self, is_friend, is_enemy, is_neutral;
    bool const wants_vulnerability = aura_target_has_token(targets, "vulnerable", "vuln") ||
        aura_target_has_token(targets, "invulnerable", "invu");

    if (!S_AuraUnitActive(source) || !S_AuraUnitActive(target)) return false;
    /* `neutral` is a relation to the source, not a property of the target's
     * slot: another owner's Neutral-typed slot can appear friendly under the
     * default passive alliances, yet its authored relation remains neutral and
     * requires an explicit mask token. A unit on the source's own slot is
     * always a friend, whatever that slot's type (a creep aura buffs creeps). */
    is_neutral = target->s.player != source->s.player &&
        target->s.player < MAX_PLAYERS && level.mapinfo &&
        level.mapinfo->players[target->s.player].playerType == kPlayerTypeNeutral;
    is_self = source == target;
    is_friend = !is_neutral && S_SpellIsFriend(source, target);
    is_enemy = !is_neutral && S_SpellIsEnemy(source, target);
    bool const wants_relation = aura_target_has_token(targets, "friend", "frie") ||
        aura_target_has_token(targets, "allies", "alli") ||
        aura_target_has_token(targets, "enemy", "enem") ||
        aura_target_has_token(targets, "enemies", NULL) ||
        aura_target_has_token(targets, "neutral", "neut") ||
        aura_target_has_token(targets, "self", NULL);

    if (!targets || !*targets) return true;
    if (aura_target_has_token(targets, "dead", NULL)) return false;
    if (aura_target_has_token(targets, "notself", "nots") && is_self) return false;
    if (aura_target_has_token(targets, "hero", NULL) && !G_UnitIsHero(target)) return false;
    /* "player": only units owned by the aura source's player. */
    if (aura_target_has_token(targets, "player", "play") && target->s.player != source->s.player) return false;
    if (aura_target_has_token(targets, "nonhero", "nonh") && G_UnitIsHero(target)) return false;
    if (aura_target_has_token(targets, "mechanical", "mech") && target->targtype != TARG_MECHANICAL) return false;
    if (aura_target_has_token(targets, "organic", "orga") && target->targtype == TARG_MECHANICAL) return false;
    if (aura_target_has_token(targets, "structure", "stru") && !G_UnitIsStructure(target)) return false;
    /* WC3 target lists may name both vulnerability classes; that means either
     * class is accepted, not that both conditions must hold. */
    if (wants_vulnerability &&
        !((aura_target_has_token(targets, "vulnerable", "vuln") && !S_UnitInvulnerable(target)) ||
          (aura_target_has_token(targets, "invulnerable", "invu") && S_UnitInvulnerable(target)))) return false;
    if ((aura_target_has_token(targets, "air", NULL) || aura_target_has_token(targets, "ground", "grou")) &&
        !(aura_target_has_token(targets, "air", NULL) && G_UnitTargetType(target) == TARG_AIR) &&
        !(aura_target_has_token(targets, "ground", "grou") &&
          (G_UnitTargetType(target) == TARG_GROUND ||
           G_UnitTargetType(target) == TARG_MECHANICAL ||
           G_UnitTargetType(target) == TARG_ORGANIC))) return false;
    if (wants_relation &&
        !(aura_target_has_token(targets, "self", NULL) && is_self) &&
        !((aura_target_has_token(targets, "friend", "frie") || aura_target_has_token(targets, "allies", "alli")) && is_friend) &&
        !((aura_target_has_token(targets, "enemy", "enem") || aura_target_has_token(targets, "enemies", NULL)) && is_enemy) &&
        !(aura_target_has_token(targets, "neutral", "neut") && is_neutral)) return false;
    return true;
}

typedef struct {
    float amount;
    uint32_t alias;
    uint32_t buff;
} regenerationAuraInfo_t;

static regenerationAuraInfo_t regen_value_cache[MAX_ENTITIES][REGEN_FAMILY_COUNT][REGEN_VALUE_COUNT];

/* Ability and inventory ownership can change within a frame. Invalidate the
 * affected unit's resolved list and refresh recipients without waiting for the
 * periodic aura-value deadline. */
void S_AuraProviderOwnershipChanged(edict_t *unit) {
    if (unit && unit->s.number < MAX_ENTITIES && g_edicts &&
        g_edicts + unit->s.number == unit) {
        if (++aura_owned_ability_generation[unit->s.number] == 0) {
            memset(aura_owned_ability_generation, 0, sizeof(aura_owned_ability_generation));
            memset(aura_owned_ability_cache, 0, sizeof(aura_owned_ability_cache));
            aura_owned_ability_generation[unit->s.number] = 1;
        }
    } else if (++aura_owned_ability_global_generation == 0) {
        memset(aura_owned_ability_cache, 0, sizeof(aura_owned_ability_cache));
        aura_owned_ability_global_generation = 1;
    }
    regen_cache_frame = UINT_MAX;
    memset(aura_cache_next_update, 0, sizeof(aura_cache_next_update));
    memset(regen_value_next_update, 0, sizeof(regen_value_next_update));
    memset(regen_visual_next_update, 0, sizeof(regen_visual_next_update));
}

void G_ResetHeroPassiveCaches(void) {
    memset(regen_sources, 0, sizeof(regen_sources));
    memset(aura_owned_ability_cache, 0, sizeof(aura_owned_ability_cache));
    memset(aura_owned_ability_generation, 0, sizeof(aura_owned_ability_generation));
    aura_owned_ability_global_generation = 1;
    regen_source_count = 0;
    regen_cache_frame = UINT_MAX;
    regen_cache_generation = UINT_MAX;
    memset(regen_overlays, 0, sizeof(regen_overlays));
    memset(brilliance_overlays, 0, sizeof(brilliance_overlays));
    memset(devotion_overlays, 0, sizeof(devotion_overlays));
    memset(unholy_overlays, 0, sizeof(unholy_overlays));
    memset(endurance_overlays, 0, sizeof(endurance_overlays));
    memset(vampiric_overlays, 0, sizeof(vampiric_overlays));
    memset(thorns_overlays, 0, sizeof(thorns_overlays));
    memset(trueshot_overlays, 0, sizeof(trueshot_overlays));
    memset(brilliance_source_fx, 0, sizeof(brilliance_source_fx));
    memset(devotion_source_fx, 0, sizeof(devotion_source_fx));
    memset(unholy_source_fx, 0, sizeof(unholy_source_fx));
    memset(endurance_source_fx, 0, sizeof(endurance_source_fx));
    memset(vampiric_source_fx, 0, sizeof(vampiric_source_fx));
    memset(thorns_source_fx, 0, sizeof(thorns_source_fx));
    memset(trueshot_source_fx, 0, sizeof(trueshot_source_fx));
    memset(devotion_recipient_buff, 0, sizeof(devotion_recipient_buff));
    memset(unholy_recipient_buff, 0, sizeof(unholy_recipient_buff));
    memset(brilliance_recipient_buff, 0, sizeof(brilliance_recipient_buff));
    memset(endurance_recipient_buff, 0, sizeof(endurance_recipient_buff));
    memset(vampiric_recipient_buff, 0, sizeof(vampiric_recipient_buff));
    memset(thorns_recipient_buff, 0, sizeof(thorns_recipient_buff));
    memset(trueshot_recipient_buff, 0, sizeof(trueshot_recipient_buff));
    memset(regen_value_cache, 0, sizeof(regen_value_cache));
    memset(regen_value_next_update, 0, sizeof(regen_value_next_update));
    memset(regen_visual_next_update, 0, sizeof(regen_visual_next_update));
    memset(regen_value_ability_data, 0, sizeof(regen_value_ability_data));
    memset(aura_cache, 0, sizeof(aura_cache));
    memset(aura_cache_next_update, 0, sizeof(aura_cache_next_update));
    memset(aura_cache_generation, 0, sizeof(aura_cache_generation));
    aura_cache_last_time = UINT_MAX;
#ifdef BZ_TESTS
    S_TestResetHeroAuraAliasResolves();
#endif
}

static uint32_t aura_buff_code(cstring_t buff_id) {
    uint32_t code = 0;
    if (buff_id && strlen(buff_id) >= 4) memcpy(&code, buff_id, 4);
    return code;
}

/* Original RoC omits AbilityData.BuffID. Keep stock aura mappings here;
 * an explicit buff on a custom alias still takes precedence. */
typedef struct {
    uint32_t ability, buff;
} heroAuraCompatBuff_t;

#if BZ_COMPAT_WORKAROUNDS
static heroAuraCompatBuff_t const hero_aura_compat_buffs[] = {
    { ID_BRILLIANCE, MAKEFOURCC('B', 'H', 'a', 'b') },
    { ID_DEVOTION_AURA, MAKEFOURCC('B', 'H', 'a', 'd') },
    { ID_UNHOLY_AURA, MAKEFOURCC('B', 'U', 'a', 'u') },
    { ID_ENDURANCE_AURA, MAKEFOURCC('B', 'O', 'a', 'e') },
    { ID_VAMPIRIC_AURA, MAKEFOURCC('B', 'U', 'a', 'v') },
    { ID_THORNS_AURA, MAKEFOURCC('B', 'E', 'a', 'h') },
    { ID_TRUESHOT_AURA, MAKEFOURCC('B', 'E', 'a', 'r') }
};
#endif

static uint32_t hero_aura_compat_buff(uint32_t base_code) {
#if BZ_COMPAT_WORKAROUNDS
    FOR_LOOP(i, sizeof(hero_aura_compat_buffs) / sizeof(*hero_aura_compat_buffs))
        if (hero_aura_compat_buffs[i].ability == base_code)
            return hero_aura_compat_buffs[i].buff;
#else
    (void)base_code;
#endif
    return 0;
}

/* TargetArt model for an ability or buff rawcode. Empty art stays unregistered. */
static uint32_t aura_target_model(uint32_t code) {
    cstring_t art = code ? G_AbilityEffectArt(code, WC3_EFFECT_TARGET, 0) : NULL;
    return art && *art ? (uint32_t)G_RegisterModel(art) : 0;
}

static void combat_aura_candidates(regenAuraSource_t *entry) {
    edict_t const *source = entry->source;
    FOR_LOOP(j, HERO_AURA_CACHE_KEYS) entry->candidates[j] = entry->combat[j].alias ? 1 : 0;
    if (!source->unit_state) return;

    edictAbilities_s const *skills = &source->unit_state->overrides;
    FOR_LOOP(i, skills->added_count) {
        uint32_t const alias = skills->added[i];
        uint32_t const families = aura_owned_family_mask(alias);
        if (!families) continue;
        FOR_LOOP(j, HERO_AURA_CACHE_KEYS)
            if ((families & (1u << aura_combat_owned_slots[j])) && alias != entry->combat[j].alias)
                entry->candidates[j] |= (uint64_t)1 << (i + 1);
    }
}

static auraAbilityRef_t next_combat_aura(regenAuraSource_t const *entry, uint32_t slot, uint64_t *mask) {
    uint32_t const bit = (uint32_t)__builtin_ctzll(*mask);
    *mask &= *mask - 1;
    if (!bit) return entry->combat[slot];
    edictAbilities_s const *skills = &entry->source->unit_state->overrides;
    return (auraAbilityRef_t){ skills->added[bit - 1], MAX(1u, skills->added_level[bit - 1]) };
}

/* Discover aura providers once per simulation frame; target checks still run
 * per unit because range, alliances, and invulnerability are live. */
static void regen_aura_cache_update(void) {
    uint32_t const ability_generation = G_AbilityDataGeneration();
    if (regen_cache_frame == level.framenum && regen_cache_generation == ability_generation)
        return;
    regen_source_count = 0;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *source = g_edicts + i;
        regenAuraSource_t *entry = regen_sources + regen_source_count;
        auraAbilityRef_t owned[AURA_OWNED_COUNT];
        bool has_combat_aura = false;

        /* Vacant slots cannot own or provide an aura. */
        if (!source->inuse) continue;
        aura_resolve_owned_abilities(source, owned);
        entry->source = source;
        entry->life_orc = owned[AURA_OWNED_LIFE_ORC];
        entry->life_blight = owned[AURA_OWNED_LIFE_BLIGHT];
        entry->mana = owned[AURA_OWNED_MANA];
        entry->devotion = owned[AURA_OWNED_DEVOTION];
        entry->unholy = owned[AURA_OWNED_UNHOLY];
        entry->endurance = owned[AURA_OWNED_ENDURANCE];
        FOR_LOOP(j, HERO_AURA_CACHE_KEYS) {
            auraAbilityRef_t const ability = owned[aura_combat_owned_slots[j]];
            entry->combat[j] = ability;
            if (ability.alias) has_combat_aura = true;
        }
        if (entry->life_orc.alias || entry->life_blight.alias || entry->mana.alias ||
            entry->devotion.alias || entry->unholy.alias || entry->endurance.alias || has_combat_aura) {
            combat_aura_candidates(entry);
            entry->active = S_AuraUnitActive(source);
            regen_source_count++;
        }
    }
    regen_cache_frame = level.framenum;
    regen_cache_generation = ability_generation;
    memset(regen_overlays, 0, sizeof(regen_overlays));
    memset(brilliance_overlays, 0, sizeof(brilliance_overlays));
    memset(devotion_overlays, 0, sizeof(devotion_overlays));
    memset(unholy_overlays, 0, sizeof(unholy_overlays));
    memset(endurance_overlays, 0, sizeof(endurance_overlays));
    memset(brilliance_source_fx, 0, sizeof(brilliance_source_fx));
    memset(devotion_source_fx, 0, sizeof(devotion_source_fx));
    memset(unholy_source_fx, 0, sizeof(unholy_source_fx));
    memset(endurance_source_fx, 0, sizeof(endurance_source_fx));
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *effect = g_edicts + i;
        regenFamily_t family;
        if (!effect->inuse || !effect->owner || effect->owner->s.number >= MAX_ENTITIES ||
            effect->goalentity != effect->owner) continue;
        if (effect->summon_ability == ID_BRILLIANCE || effect->summon_ability == ID_DEVOTION_AURA ||
            effect->summon_ability == ID_UNHOLY_AURA || effect->summon_ability == ID_ENDURANCE_AURA ||
            effect->summon_ability == ID_VAMPIRIC_AURA || effect->summon_ability == ID_THORNS_AURA ||
            effect->summon_ability == ID_TRUESHOT_AURA) {
            edict_t * *slots;
            /* The current alias/art can change or disappear. Bind by the saved
             * role so a custom caster rune cannot become an orphaned recipient. */
            if (effect->aura_effect_role == AURA_EFFECT_SOURCE) {
                if (effect->summon_ability == ID_BRILLIANCE) slots = brilliance_source_fx;
                else if (effect->summon_ability == ID_DEVOTION_AURA) slots = devotion_source_fx;
                else if (effect->summon_ability == ID_UNHOLY_AURA) slots = unholy_source_fx;
                else if (effect->summon_ability == ID_VAMPIRIC_AURA) slots = vampiric_source_fx;
                else if (effect->summon_ability == ID_THORNS_AURA) slots = thorns_source_fx;
                else if (effect->summon_ability == ID_TRUESHOT_AURA) slots = trueshot_source_fx;
                else slots = endurance_source_fx;
            } else if (effect->aura_effect_role == AURA_EFFECT_RECIPIENT) {
                if (effect->summon_ability == ID_BRILLIANCE) slots = brilliance_overlays;
                else if (effect->summon_ability == ID_DEVOTION_AURA) slots = devotion_overlays;
                else if (effect->summon_ability == ID_UNHOLY_AURA) slots = unholy_overlays;
                else if (effect->summon_ability == ID_VAMPIRIC_AURA) slots = vampiric_overlays;
                else if (effect->summon_ability == ID_THORNS_AURA) slots = thorns_overlays;
                else if (effect->summon_ability == ID_TRUESHOT_AURA) slots = trueshot_overlays;
                else slots = endurance_overlays;
            }
            else continue;
            if (!slots[effect->owner->s.number]) slots[effect->owner->s.number] = effect;
            continue;
        }
        if (effect->summon_ability != ID_REGEN_LIFE_ORC &&
            effect->summon_ability != ID_REGEN_LIFE_BLIGHT && effect->summon_ability != ID_REGEN_MANA) continue;
        family = regen_family(effect->summon_ability);
        if (!regen_overlays[effect->owner->s.number][family])
            regen_overlays[effect->owner->s.number][family] = effect;
    }
}

static auraAbilityRef_t regen_aura_ref(regenAuraSource_t const *entry, uint32_t base_code) {
    if (base_code == ID_REGEN_LIFE_ORC) return entry->life_orc;
    if (base_code == ID_REGEN_LIFE_BLIGHT) return entry->life_blight;
    if (base_code == ID_REGEN_MANA) return entry->mana;
    if (base_code == ID_DEVOTION_AURA) return entry->devotion;
    if (base_code == ID_UNHOLY_AURA) return entry->unholy;
    if (base_code == ID_ENDURANCE_AURA) return entry->endurance;
    if (base_code == ID_VAMPIRIC_AURA) return entry->combat[6];
    if (base_code == ID_THORNS_AURA) return entry->combat[8];
    if (base_code == ID_TRUESHOT_AURA) return entry->combat[7];
    if (base_code == ID_BRILLIANCE) return entry->combat[0];
    return (auraAbilityRef_t){0};
}

static regenFamily_t regen_family(uint32_t base_code) {
    if (base_code == ID_REGEN_LIFE_ORC) return REGEN_FAMILY_LIFE_ORC;
    if (base_code == ID_REGEN_LIFE_BLIGHT) return REGEN_FAMILY_LIFE_BLIGHT;
    return REGEN_FAMILY_MANA;
}

/* Resolve one regeneration aura directly from live providers for a cache refresh. */
static regenerationAuraInfo_t regen_aura_info_uncached(edict_t *unit, uint32_t base_code, bool use_maximum) {
    regenerationAuraInfo_t result = {0};

    regen_aura_cache_update();
    FOR_LOOP(i, regen_source_count) {
        edict_t *source = regen_sources[i].source;
        auraAbilityRef_t const ability = regen_aura_ref(regen_sources + i, base_code);
        abilityLevel_t const *row;
        float amount;

        if (!ability.alias || !S_AuraUnitActive(source) || !S_SpellIsAliveTarget(source)) continue;
        row = G_AbilityLevel(ability.alias, ability.level);
        float const distance = Vector2_distance(&source->s.origin2, &unit->s.origin2);
        if (distance > row->area) continue;
        if (!aura_allows_target(source, unit, row->targs)) {
            continue;
        }
        amount = row->data[0].number;
        if (row->data[1].number != 0.0f && use_maximum)
            amount *= base_code == ID_REGEN_MANA ? unit->mana.max_value : unit->health.max_value;
        if (amount > result.amount) {
            cstring_t buff_id = row->buffID;
            if ((!buff_id || !*buff_id || !strcmp(buff_id, "-") || !strcmp(buff_id, "_")) &&
                ability.alias != base_code)
                buff_id = G_AbilityLevel(base_code, ability.level)->buffID;
            result.amount = amount;
            result.alias = ability.alias;
            result.buff = aura_buff_code(buff_id);
        }
    }
    return result;
}

/* Return a recipient's cached regeneration aura value until the retail refresh deadline. */
static float regen_aura_bonus(edict_t *unit, uint32_t base_code, bool use_maximum) {
    regenFamily_t family;
    regenValue_t value;
    void const *ability_data;

    if (!unit || unit->s.number >= MAX_ENTITIES) return 0.0f;
    aura_cache_update_time();
    family = regen_family(base_code);
    value = use_maximum ? REGEN_VALUE_MAXIMUM : REGEN_VALUE_NORMAL;
    ability_data = G_AbilityData(ID_REGEN_LIFE_ORC);
    if (level.time >= regen_value_next_update[unit->s.number] ||
        regen_value_ability_data[unit->s.number] != ability_data) {
        memset(regen_value_cache[unit->s.number], 0, sizeof(regen_value_cache[unit->s.number]));
        regen_value_cache[unit->s.number][REGEN_FAMILY_LIFE_ORC][REGEN_VALUE_NORMAL] =
            regen_aura_info_uncached(unit, ID_REGEN_LIFE_ORC, false);
        regen_value_cache[unit->s.number][REGEN_FAMILY_LIFE_ORC][REGEN_VALUE_MAXIMUM] =
            regen_aura_info_uncached(unit, ID_REGEN_LIFE_ORC, true);
        regen_value_cache[unit->s.number][REGEN_FAMILY_LIFE_BLIGHT][REGEN_VALUE_NORMAL] =
            regen_aura_info_uncached(unit, ID_REGEN_LIFE_BLIGHT, false);
        regen_value_cache[unit->s.number][REGEN_FAMILY_LIFE_BLIGHT][REGEN_VALUE_MAXIMUM] =
            regen_aura_info_uncached(unit, ID_REGEN_LIFE_BLIGHT, true);
        regen_value_cache[unit->s.number][REGEN_FAMILY_MANA][REGEN_VALUE_NORMAL] =
            regen_aura_info_uncached(unit, ID_REGEN_MANA, false);
        regen_value_cache[unit->s.number][REGEN_FAMILY_MANA][REGEN_VALUE_MAXIMUM] =
            regen_aura_info_uncached(unit, ID_REGEN_MANA, true);
        regen_value_next_update[unit->s.number] = level.time + AURA_UPDATE_MS;
        regen_value_ability_data[unit->s.number] = ability_data;
    }
    return regen_value_cache[unit->s.number][family][value].amount;
}

static bool is_regen_aura_overlay(edict_t const *effect, edict_t const *unit, uint32_t base_code) {
    return effect && effect->inuse && effect->owner == unit && effect->goalentity == unit &&
           effect->summon_ability == base_code;
}

static void sync_regen_aura_overlay(edict_t *unit, uint32_t base_code, regenerationAuraInfo_t const *info) {
    bool const needs_resource = base_code == ID_REGEN_MANA
        ? unit->mana.max_value > 0.0f && unit->mana.value < unit->mana.max_value
        : unit->health.max_value > 0.0f && unit->health.value > 0.0f && unit->health.value < unit->health.max_value;
    uint32_t effect_code = needs_resource && info ? info->buff : 0;
    cstring_t art = effect_code ? G_AbilityEffectArt(effect_code, WC3_EFFECT_TARGET, 0) : NULL;

    /* Buff rows may carry only the icon while the alias owns TargetArt. Keep
     * the authored buff presentation when present, then fall back to the
     * ability alias so a valid aura cannot become visually silent. */
    if ((!art || !*art) && needs_resource && info) {
        effect_code = info->alias;
        art = effect_code ? G_AbilityEffectArt(effect_code, WC3_EFFECT_TARGET, 0) : NULL;
    }
    uint32_t desired_model = art && *art ? G_RegisterModel(art) : 0;
    regenFamily_t const family = regen_family(base_code);
    edict_t *keep = unit->s.number < MAX_ENTITIES ? regen_overlays[unit->s.number][family] : NULL;

    if (keep && !is_regen_aura_overlay(keep, unit, base_code)) keep = NULL;
    if (keep && (!desired_model || keep->s.model != desired_model)) {
        G_DestroyEffect(keep);
        regen_overlays[unit->s.number][family] = NULL;
        keep = NULL;
    }

    if (!keep && desired_model) {
        edict_t *effect = G_SpawnAbilityEffectTarget(effect_code, WC3_EFFECT_TARGET, 0,
                                                    unit, NULL, false);
        if (effect) {
            /* Effect edicts are not summoned units; this otherwise-unused rawcode
             * field is a stable lifecycle tag that survives save/load and lets
             * each regeneration family own exactly one recipient overlay. */
            effect->owner = unit;
            effect->summon_ability = base_code;
            regen_overlays[unit->s.number][family] = effect;
        }
    }
}

float S_RegenerationHealthAura(edict_t *unit) {
    return regen_aura_bonus(unit, ID_REGEN_LIFE_ORC, true) +
           regen_aura_bonus(unit, ID_REGEN_LIFE_BLIGHT, true);
}

float S_RegenerationManaAura(edict_t *unit) {
    return regen_aura_bonus(unit, ID_REGEN_MANA, true);
}

void S_UpdateRegenerationAuraEffects(edict_t *unit) {
    /* Populate the shared two-second aura snapshot before reading its art metadata. */
    regen_aura_bonus(unit, ID_REGEN_LIFE_ORC, true);
    regenerationAuraInfo_t const health = regen_value_cache[unit->s.number][REGEN_FAMILY_LIFE_ORC][REGEN_VALUE_MAXIMUM];
    regenerationAuraInfo_t const blight = regen_value_cache[unit->s.number][REGEN_FAMILY_LIFE_BLIGHT]
        [REGEN_VALUE_MAXIMUM];
    regenerationAuraInfo_t const mana = regen_value_cache[unit->s.number][REGEN_FAMILY_MANA][REGEN_VALUE_MAXIMUM];

    sync_regen_aura_overlay(unit, ID_REGEN_LIFE_ORC, &health);
    sync_regen_aura_overlay(unit, ID_REGEN_LIFE_BLIGHT, &blight);
    sync_regen_aura_overlay(unit, ID_REGEN_MANA, &mana);
}

/* Gate presentation reconciliation independently from value refreshes. */
bool S_RegenerationAuraUpdateDue(edict_t *unit) {
    aura_cache_update_time();
    if (!unit || unit->s.number >= MAX_ENTITIES ||
        level.time < regen_visual_next_update[unit->s.number]) return false;
    regen_visual_next_update[unit->s.number] = level.time + AURA_UPDATE_MS;
    return true;
}

/* Spikes are a research-owned model, not a permanent entity attribute.
 * Reconcile at the existing passive presentation cadence: research completion,
 * ownership transfer, save/load and new buildings require no serialized FX
 * state. Custom Aspi without Rosp does not receive the stock War Mill model. */
static void spiked_barricades_set_size(edict_t *effect, int32_t research_level) {
    cstring_t size_tag = research_level >= 3 ? "large" : research_level == 2 ? "medium" : NULL;
    cstring_t current = effect->animation_props ? effect->animation_props : "";
    if ((size_tag && !strcmp(current, size_tag)) || (!size_tag && !*current)) return;
    G_AddUnitAnimationProperties(effect, "medium large", false);
    if (size_tag) G_AddUnitAnimationProperties(effect, size_tag, true);
}

static void spiked_barricades_sync_effect(edict_t *unit) {
    edict_t *effect;
    bool enabled;
    int32_t research_level;
    cstring_t art;

    if (unit->s.number >= MAX_ENTITIES) return;
    effect = spiked_barricades_fx[unit->s.number];
    if (effect && (!effect->inuse || effect->owner != unit || effect->goalentity != unit ||
                   effect->damage != unit->spawn_time ||
                   effect->summon_ability != ID_SPIKED_BARRICADES))
        effect = NULL;
    research_level = G_SpikedBarricadesResearchLevel(unit);
    enabled = research_level > 0 &&
              !(unit->svflags & SVF_OWNER_ONLY) &&
              !G_GetConstruction(unit) && !G_BuildingIsUnsummoning(unit) &&
              !M_IsDead(unit);
    if (!enabled && effect) {
        spiked_barricades_fx[unit->s.number] = NULL;
        G_DestroyEffect(effect);
        return;
    }
    if (!enabled) return;
    /* SpikeBarrier.mdx authors progressively more protruding Stand variants.
     * Keep its Birth/Stand animation family and select the size with Required
     * Animation Names: base at level 1, Medium at level 2, Large at level 3. */
    if (effect) {
        spiked_barricades_set_size(effect, research_level);
        return;
    }
    /* A save can restore the presentation edict without restoring this
     * transient pointer cache. Reuse the linked model instead of doubling
     * the spikes on the building after the first passive update. */
    FILTER_EDICTS(existing, existing->owner == unit && existing->goalentity == unit &&
                  existing->damage == unit->spawn_time &&
                  existing->summon_ability == ID_SPIKED_BARRICADES &&
                  (existing->s.flags & EF_NOT_SELECTABLE)) {
        spiked_barricades_set_size(existing, research_level);
        spiked_barricades_fx[unit->s.number] = existing;
        return;
    }
    art = G_AbilityEffectArt(ID_SPIKED_BARRICADES, WC3_EFFECT_TARGET, 0);
    if (!art || !*art || !strcmp(art, "-") || !strcmp(art, "_"))
        art = "Abilities\\Spells\\Orc\\SpikeBarrier\\SpikeBarrier.mdx";
    effect = G_SpawnModelEffect(art, NULL, unit, NULL, false);
    if (effect) {
        effect->owner = unit;
        effect->summon_ability = ID_SPIKED_BARRICADES;
        spiked_barricades_set_size(effect, research_level);
        spiked_barricades_fx[unit->s.number] = effect;
    }
}

/* Aura presentation is an ability-owned periodic update, reached through the
 * shared ability dispatcher rather than the physics implementation. */
void S_UpdateUnitPassiveEffects(edict_t *unit) {
    if (!unit || !unit->inuse || (unit->svflags & SVF_STATIC_SCENERY) ||
        !unit->data.UnitBalance || !S_RegenerationAuraUpdateDue(unit)) return;
    S_UpdateRegenerationAuraEffects(unit);
    S_UpdateHeroAuraEffects(unit);
    spiked_barricades_sync_effect(unit);
}

/* Refresh all combat aura families together so one recipient scan serves every consumer. */
/* Default friendship for the stock positive families must not override an
 * explicit enemy/neutral mask. Ear2/Ear3 select the eligible attack profiles;
 * old rows with no profile flags retain the original ranged-only default. */
static bool combat_aura_applies(edict_t *source, edict_t *unit, uint32_t base,
                                abilityLevel_t const *row) {
    if (Vector2_distance(&source->s.origin2, &unit->s.origin2) > row->area) return false;
    if (base == ID_SLOW_AURA) {
        if (!S_SpellIsEnemy(source, unit) || !S_SpellIsAliveTarget(source)) return false;
    } else if (!S_SpellIsFriend(source, unit) &&
               !aura_target_has_token(row->targs, "enemy", "enem") &&
               !aura_target_has_token(row->targs, "enemies", NULL) &&
               !aura_target_has_token(row->targs, "neutral", "neut")) return false;
    if (base == ID_BRILLIANCE && unit->mana.max_value <= 0.0f) return false;
    if (base == ID_VAMPIRIC_AURA && !(S_UnitAttackClasses(unit) & WC3_ATTACK_CLASS_MELEE)) return false;
    if (base == ID_TRUESHOT_AURA) {
        bool const melee = row->data[1].number != 0.0f;
        bool const ranged = row->data[2].number != 0.0f || !melee;
        uint8_t const classes = S_UnitAttackClasses(unit);
        if (!(melee && (classes & WC3_ATTACK_CLASS_MELEE)) &&
            !(ranged && (classes & WC3_ATTACK_CLASS_RANGED))) return false;
    }
    return aura_allows_target(source, unit, row->targs);
}

static uint32_t combat_aura_buff(uint32_t base, auraAbilityRef_t ability, abilityLevel_t const *row) {
    uint32_t buff = aura_buff_code(row->buffID);
    if (!buff && ability.alias != base)
        buff = aura_buff_code(G_AbilityLevel(base, ability.level)->buffID);
    return buff ? buff : hero_aura_compat_buff(base);
}

/* The HUD renders one representative icon per family. JASS asks about a
 * particular buff instead, so check every matching candidate, not that icon. */
uint32_t S_HeroAuraBuffLevel(edict_t *unit, uint32_t buff) {
    uint32_t result = 0;
    if (!buff || !S_AuraUnitActive(unit)) return 0;
    regen_aura_cache_update();
    FOR_LOOP(i, regen_source_count) {
        regenAuraSource_t const *source = regen_sources + i;
        FOR_LOOP(j, HERO_AURA_CACHE_KEYS) {
            uint32_t const base = aura_cache_keys[j].code;
            if (aura_cache_keys[j].data != 1) continue;
            uint64_t mask = source->candidates[j];
            while (mask) {
                auraAbilityRef_t const ability = next_combat_aura(source, j, &mask);
                abilityLevel_t const *row = G_AbilityLevel(ability.alias, ability.level);
                if (combat_aura_buff(base, ability, row) == buff &&
                    combat_aura_applies(source->source, unit, base, row))
                    result = MAX(result, ability.level);
            }
        }
    }
    return result;
}

static float hero_aura_bonus(edict_t *unit, uint32_t code, uint32_t data) {
    uint32_t slot = sizeof(aura_cache_keys) / sizeof(*aura_cache_keys);
    uint32_t ability_generation;

    FOR_LOOP(i, sizeof(aura_cache_keys) / sizeof(*aura_cache_keys))
        if (aura_cache_keys[i].code == code && aura_cache_keys[i].data == data) { slot = i; break; }
    if (slot == sizeof(aura_cache_keys) / sizeof(*aura_cache_keys) || !unit || unit->s.number >= MAX_ENTITIES)
        return 0.0f;
    if (code == ID_BRILLIANCE && unit->mana.max_value <= 0.0f) return 0.0f;
    /* Slow auras are position-dependent and their range applies immediately,
     * so share the provider snapshot but evaluate current range and target
     * eligibility instead of caching the recipient result. */
    if (aura_cache_keys[slot].enemy) {
        float result = 0.0f;
        regen_aura_cache_update();
        FOR_LOOP(i, regen_source_count) {
            regenAuraSource_t const *source = regen_sources + i;
            uint64_t mask = source->candidates[slot];
            while (mask) {
                auraAbilityRef_t const ability = next_combat_aura(source, slot, &mask);
                abilityLevel_t const *row = G_AbilityLevel(ability.alias, ability.level);
                if (combat_aura_applies(source->source, unit, code, row))
                    result = MAX(result, row->data[data - 1].number);
            }
        }
        return result;
    }
    /* Hidden/dead/invisible transitions suppress auras immediately. The numeric
     * values keep their retail refresh cadence, but an active-state transition
     * invalidates the recipient snapshot before it can be observed again. */
    if (!S_AuraUnitActive(unit)) {
        aura_cache_next_update[unit->s.number] = 0;
        return 0.0f;
    }
    ability_generation = G_AbilityDataGeneration();
    aura_cache_update_time();
    regen_aura_cache_update();
    FOR_LOOP(i, regen_source_count) {
        regenAuraSource_t *source = regen_sources + i;
        bool const active = S_AuraUnitActive(source->source);
        if (active != source->active) {
            source->active = active;
            aura_cache_next_update[unit->s.number] = 0;
        }
    }
    /* Ranged/melee eligibility can change immediately on form changes. */
    if ((code == ID_TRUESHOT_AURA || code == ID_VAMPIRIC_AURA) &&
        aura_cache_attack_profile[unit->s.number] != S_UnitAttackClasses(unit))
        aura_cache_next_update[unit->s.number] = 0;
    if (level.time >= aura_cache_next_update[unit->s.number] ||
        aura_cache_generation[unit->s.number] != ability_generation) {
        aura_cache_attack_profile[unit->s.number] = S_UnitAttackClasses(unit);
        float penalties[HERO_AURA_CACHE_KEYS] = {0};
        memset(aura_cache[unit->s.number], 0, sizeof(aura_cache[unit->s.number]));
        regen_aura_cache_update();
        FOR_LOOP(i, regen_source_count) {
            regenAuraSource_t const *source = regen_sources + i;
            edict_t *aura = source->source;
            if (!S_AuraUnitActive(aura)) continue;
            FOR_LOOP(j, sizeof(aura_cache_keys) / sizeof(*aura_cache_keys)) {
                uint64_t mask = source->candidates[j];
                while (mask) {
                    auraAbilityRef_t const ability = next_combat_aura(source, j, &mask);
                    abilityLevel_t const *row = G_AbilityLevel(ability.alias, ability.level);
                    if (!combat_aura_applies(aura, unit, aura_cache_keys[j].code, row)) continue;
                    float amount = row->data[aura_cache_keys[j].data - 1].number;
                    /* ABILITY_BLF_PERCENT_BONUS_UAU3: when enabled, Unholy
                     * Aura's DataB is max-life regeneration per second. DataA
                     * remains the ordinary movement-speed fraction. */
                    if (aura_cache_keys[j].code == ID_UNHOLY_AURA &&
                        aura_cache_keys[j].data == 2 && row->data[2].number != 0.0f)
                        amount *= unit->health.max_value;
                    if (aura_cache_keys[j].code == ID_DEVOTION_AURA &&
                        aura_cache_keys[j].data == 1 && row->data[1].number != 0.0f) {
                        UnitBalance_t const *balance = unit->data.UnitBalance;
                        if (!balance) balance = G_UnitBalance(unit->class_id);
                        /* Had2 percent mode uses the authored `def` Defense Base,
                         * not realdef, agility, upgrades, or current runtime armor. */
                        amount *= balance ? (float)balance->baseArmor : 0.0f;
                    }
                    /* Keep the strongest boost and strongest penalty separately.
                     * Initializing the sole maximum to zero discarded all debuffs. */
                    penalties[j] = MIN(penalties[j], amount);
                    aura_cache[unit->s.number][j] = MAX(aura_cache[unit->s.number][j], amount);
                }
            }
        }
        FOR_LOOP(j, HERO_AURA_CACHE_KEYS) aura_cache[unit->s.number][j] += penalties[j];
        aura_cache_next_update[unit->s.number] = level.time + AURA_UPDATE_MS;
        aura_cache_generation[unit->s.number] = ability_generation;
    }
    return aura_cache[unit->s.number][slot];
}

typedef struct {
    float amount;
    uint32_t alias;
    uint32_t level;
    uint32_t buff;
} heroAuraPresentation_t;

static heroAuraPresentation_t hero_aura_presentation(edict_t *unit, uint32_t base_code) {
    heroAuraPresentation_t result = {0};

    if (!unit) return result;
    uint32_t slot = 0;
    while (slot < HERO_AURA_CACHE_KEYS && aura_cache_keys[slot].code != base_code) slot++;
    if (slot == HERO_AURA_CACHE_KEYS) return result;
    regen_aura_cache_update();
    FOR_LOOP(i, regen_source_count) {
        regenAuraSource_t const *source = regen_sources + i;
        uint64_t mask = source->candidates[slot];
        while (mask) {
            auraAbilityRef_t const ability = next_combat_aura(source, slot, &mask);
            abilityLevel_t const *row = G_AbilityLevel(ability.alias, ability.level);
            if (!combat_aura_applies(source->source, unit, base_code, row)) continue;
            float const amount = row->data[0].number;
            if (result.alias && amount <= result.amount) continue;
            result.amount = amount;
            result.alias = ability.alias;
            result.level = ability.level;
            result.buff = combat_aura_buff(base_code, ability, row);
        }
    }
    return result;
}

static void hero_aura_sync_overlay(edict_t *unit, uint32_t base_code, edict_t * *overlays,
                                   heroAuraPresentation_t const *info) {
    uint32_t effect_code = info ? info->buff : 0;
    cstring_t art = effect_code ? G_AbilityEffectArt(effect_code, WC3_EFFECT_TARGET, 0) : NULL;
    uint32_t desired_model;
    edict_t *keep = unit->s.number < MAX_ENTITIES ? overlays[unit->s.number] : NULL;

    /* Endurance's ability TargetArt is Cairne's caster pattern. Recipients
     * should only use the authored BuffID art, never copy that pattern. */
    if ((!art || !*art) && info && info->alias && base_code != ID_ENDURANCE_AURA) {
        effect_code = info->alias;
        art = G_AbilityEffectArt(effect_code, WC3_EFFECT_TARGET, 0);
    }
    desired_model = art && *art ? G_RegisterModel(art) : 0;
    if (keep && (!keep->inuse || keep->owner != unit || keep->goalentity != unit ||
                 keep->summon_ability != base_code)) keep = NULL;
    if (keep && (!desired_model || keep->s.model != desired_model)) {
        G_DestroyEffect(keep);
        overlays[unit->s.number] = NULL;
        keep = NULL;
    }
    if (!keep && desired_model) {
        edict_t *effect = G_SpawnOwnedAbilityEffectTarget(unit, effect_code, WC3_EFFECT_TARGET, 0, unit, NULL);
        if (effect) {
            effect->summon_ability = base_code;
            effect->aura_effect_role = AURA_EFFECT_RECIPIENT;
            overlays[unit->s.number] = effect;
        }
    }
}

/* Ability TargetArt stays on the unit that owns the aura. Recipients keep BuffID
 * TargetArt. RoC has no BuffID, so the recipient overlay already uses the ability
 * art and a second copy on the caster would stack the same model. */
static void hero_aura_sync_source(edict_t *unit, uint32_t base_code, edict_t * *sources,
                                  edict_t *const *recipients) {
    auraAbilityRef_t own = S_AuraUnitActive(unit) ? actor_aura_ability(unit, base_code) : (auraAbilityRef_t){0};
    uint32_t desired = aura_target_model(own.alias);
    edict_t *keep = sources[unit->s.number];
    edict_t *recipient = recipients[unit->s.number];

    if (recipient && recipient->inuse && recipient->owner == unit && recipient->goalentity == unit &&
        recipient->summon_ability == base_code && desired && (uint32_t)recipient->s.model == desired)
        desired = 0;
    if (keep && (!keep->inuse || keep->owner != unit || keep->goalentity != unit ||
                 keep->summon_ability != base_code)) keep = NULL;
    if (keep && (!desired || (uint32_t)keep->s.model != desired)) {
        G_DestroyEffect(keep);
        sources[unit->s.number] = NULL;
        keep = NULL;
    }
    if (!keep && desired) {
        edict_t *effect = G_SpawnOwnedAbilityEffectTarget(unit, own.alias, WC3_EFFECT_TARGET, 0, unit, NULL);
        if (effect) {
            effect->summon_ability = base_code;
            effect->aura_effect_role = AURA_EFFECT_SOURCE;
            sources[unit->s.number] = effect;
        }
    }
}

void S_UpdateHeroAuraEffects(edict_t *unit) {
    heroAuraPresentation_t brilliance, devotion, unholy, endurance, vampiric, thorns, trueshot;
    uint32_t old_brilliance, old_devotion, old_unholy, old_endurance, old_vampiric, old_thorns, old_trueshot;

    if (!unit || !unit->inuse || unit->s.number >= MAX_ENTITIES) return;
    old_brilliance = brilliance_recipient_buff[unit->s.number];
    old_devotion = devotion_recipient_buff[unit->s.number];
    old_unholy = unholy_recipient_buff[unit->s.number];
    old_endurance = endurance_recipient_buff[unit->s.number];
    old_vampiric = vampiric_recipient_buff[unit->s.number];
    old_thorns = thorns_recipient_buff[unit->s.number];
    old_trueshot = trueshot_recipient_buff[unit->s.number];
    brilliance = hero_aura_presentation(unit, ID_BRILLIANCE);
    brilliance_recipient_buff[unit->s.number] = brilliance.alias ? brilliance.buff : 0;
    hero_aura_sync_overlay(unit, ID_BRILLIANCE, brilliance_overlays, brilliance.alias ? &brilliance : NULL);
    hero_aura_sync_source(unit, ID_BRILLIANCE, brilliance_source_fx, brilliance_overlays);
    devotion = hero_aura_presentation(unit, ID_DEVOTION_AURA);
    devotion_recipient_buff[unit->s.number] = devotion.alias ? devotion.buff : 0;
    hero_aura_sync_overlay(unit, ID_DEVOTION_AURA, devotion_overlays, devotion.alias ? &devotion : NULL);
    hero_aura_sync_source(unit, ID_DEVOTION_AURA, devotion_source_fx, devotion_overlays);

    unholy = hero_aura_presentation(unit, ID_UNHOLY_AURA);
    unholy_recipient_buff[unit->s.number] = unholy.alias ? unholy.buff : 0;
    hero_aura_sync_overlay(unit, ID_UNHOLY_AURA, unholy_overlays, unholy.alias ? &unholy : NULL);
    hero_aura_sync_source(unit, ID_UNHOLY_AURA, unholy_source_fx, unholy_overlays);

    endurance = hero_aura_presentation(unit, ID_ENDURANCE_AURA);
    endurance_recipient_buff[unit->s.number] = endurance.alias ? endurance.buff : 0;
    hero_aura_sync_overlay(unit, ID_ENDURANCE_AURA, endurance_overlays,
                           endurance.alias ? &endurance : NULL);
    hero_aura_sync_source(unit, ID_ENDURANCE_AURA, endurance_source_fx, endurance_overlays);
    vampiric = hero_aura_presentation(unit, ID_VAMPIRIC_AURA);
    vampiric_recipient_buff[unit->s.number] = vampiric.alias ? vampiric.buff : 0;
    hero_aura_sync_overlay(unit, ID_VAMPIRIC_AURA, vampiric_overlays,
                           vampiric.alias ? &vampiric : NULL);
    hero_aura_sync_source(unit, ID_VAMPIRIC_AURA, vampiric_source_fx, vampiric_overlays);
    thorns = hero_aura_presentation(unit, ID_THORNS_AURA);
    thorns_recipient_buff[unit->s.number] = thorns.alias ? thorns.buff : 0;
    hero_aura_sync_overlay(unit, ID_THORNS_AURA, thorns_overlays, thorns.alias ? &thorns : NULL);
    hero_aura_sync_source(unit, ID_THORNS_AURA, thorns_source_fx, thorns_overlays);
    trueshot = hero_aura_presentation(unit, ID_TRUESHOT_AURA);
    trueshot_recipient_buff[unit->s.number] = trueshot.alias ? trueshot.buff : 0;
    hero_aura_sync_overlay(unit, ID_TRUESHOT_AURA, trueshot_overlays,
                           trueshot.alias ? &trueshot : NULL);
    hero_aura_sync_source(unit, ID_TRUESHOT_AURA, trueshot_source_fx, trueshot_overlays);
    if (old_brilliance != brilliance_recipient_buff[unit->s.number] ||
        old_devotion != devotion_recipient_buff[unit->s.number] ||
        old_unholy != unholy_recipient_buff[unit->s.number] ||
        old_endurance != endurance_recipient_buff[unit->s.number] ||
        old_vampiric != vampiric_recipient_buff[unit->s.number] ||
        old_thorns != thorns_recipient_buff[unit->s.number] ||
        old_trueshot != trueshot_recipient_buff[unit->s.number])
        G_InvalidateUnitInfoPanel(unit);
}

uint32_t S_BrillianceAuraBuff(edict_t *unit) {
    if (!unit || unit->s.number >= MAX_ENTITIES) return 0;
    return brilliance_recipient_buff[unit->s.number];
}

uint32_t S_DevotionAuraBuff(edict_t *unit) {
    if (!unit || unit->s.number >= MAX_ENTITIES) return 0;
    return devotion_recipient_buff[unit->s.number];
}

uint32_t S_UnholyAuraBuff(edict_t *unit) {
    if (!unit || unit->s.number >= MAX_ENTITIES) return 0;
    return unholy_recipient_buff[unit->s.number];
}

uint32_t S_EnduranceAuraBuff(edict_t *unit) {
    if (!unit || unit->s.number >= MAX_ENTITIES) return 0;
    return endurance_recipient_buff[unit->s.number];
}

uint32_t S_VampiricAuraBuff(edict_t *unit) {
    if (!unit || unit->s.number >= MAX_ENTITIES) return 0;
    return vampiric_recipient_buff[unit->s.number];
}

uint32_t S_ThornsAuraBuff(edict_t *unit) {
    if (!unit || unit->s.number >= MAX_ENTITIES) return 0;
    return thorns_recipient_buff[unit->s.number];
}

uint32_t S_TrueshotAuraBuff(edict_t *unit) {
    if (!unit || unit->s.number >= MAX_ENTITIES) return 0;
    return trueshot_recipient_buff[unit->s.number];
}

float S_BrillianceManaRegen(edict_t *unit) { return hero_aura_bonus(unit, ID_BRILLIANCE, 1); }
float S_DevotionArmorBonus(edict_t *unit) { return hero_aura_bonus(unit, ID_DEVOTION_AURA, 1); }
float S_UnholyHealthRegen(edict_t *unit) { return hero_aura_bonus(unit, ID_UNHOLY_AURA, 2); }
float S_UnholyMoveBonus(edict_t *unit) { return hero_aura_bonus(unit, ID_UNHOLY_AURA, 1); }
float S_EnduranceMoveBonus(edict_t *unit) { return hero_aura_bonus(unit, ID_ENDURANCE_AURA, 1); }
float S_EnduranceAttackBonus(edict_t *unit) { return hero_aura_bonus(unit, ID_ENDURANCE_AURA, 2); }
float S_VampiricLifeSteal(edict_t *unit) {
    return (S_UnitAttackClasses(unit) & WC3_ATTACK_CLASS_MELEE) ? hero_aura_bonus(unit, ID_VAMPIRIC_AURA, 1) : 0.0f;
}

float S_SlowAuraMoveReduction(edict_t const *unit) {
    return MAX(0.0f, MIN(0.9f, hero_aura_bonus((edict_t *)unit, ID_SLOW_AURA, 1)));
}
float S_SlowAuraAttackReduction(edict_t const *unit) {
    return MAX(0.0f, MIN(0.9f, hero_aura_bonus((edict_t *)unit, ID_SLOW_AURA, 2)));
}
float S_CommandAuraAttackBonus(edict_t *unit) {
    return MAX(hero_aura_bonus(unit, ID_COMMAND_AURA, 1), hero_aura_bonus(unit, ID_COMMAND_AURA_NEUTRAL, 1));
}
float S_WarDrumsAttackBonus(edict_t *unit) { return hero_aura_bonus(unit, ID_WAR_DRUMS, 1); }

float S_TrueshotAttackBonus(edict_t *unit) {
    return hero_aura_bonus(unit, ID_TRUESHOT_AURA, 1);
}

static bool attack_modifier_is_active(uint32_t code) {
    uint32_t const base = G_AbilityCode(code);
    return base == ID_SEARING_ARROWS || base == ID_DESTROYER_ORB;
}

static uint32_t attack_modifier_code(edict_t *attacker, uint32_t *rank,
                                     heroabilitystatus_t **manual) {
    uint32_t code;
    if (!attacker || !attacker->unit_state) return 0;
    FOR_LOOP(i, MAX_UNIT_STATUSES) {
        heroabilitystatus_t *status = attacker->unit_state->statuses + i;
        if (!status->level || !(status->buff_flags & WC3_STATUS_BUFF_ONE_SHOT_ATTACK) ||
            (status->timestamp && status->timestamp <= G_Time())) continue;
        code = status->source_ability ? status->source_ability : status->code;
        if (!attack_modifier_is_active(code)) continue;
        *rank = status->rank ? status->rank : status->level;
        if (manual) *manual = status;
        return code;
    }
    code = attacker->unit_state->autocast;
    if (code && attack_modifier_is_active(code) && G_UnitAutocastIsOn(attacker, code)) {
        *rank = G_UnitAbilityLevel(attacker, code);
        return *rank ? code : 0;
    }
    return 0;
}

int S_SearingArrowDamage(edict_t *attacker, int damage) {
    uint32_t code, level = 0;
    heroabilitystatus_t *manual = NULL;
    if (!attacker || !attacker->unit_state ||
        (attacker->unit_state->attack1.weapon != WPN_MISSILE &&
         attacker->unit_state->attack1.weapon != WPN_MSPLASH)) return damage;
    code = attack_modifier_code(attacker, &level, &manual);
    /* Afak is committed at projectile launch, not again when a missile hits.
     * Launch snapshots its bonus and splash profile for every victim. */
    if (level && G_AbilityCode(code) == ID_DESTROYER_ORB) return damage;
    if (!level) { level = G_UnitStatusLevel(attacker, ID_POISON_ARROWS); code = ID_POISON_ARROWS; }
    if (!level) return damage;
    /* Autocast and a manually targeted one-shot use the same authored damage
     * and mana cost. With insufficient mana the weapon still fires normally. */
    if (attack_modifier_is_active(code)) {
        bool const paid = S_SpellSpendMana(attacker, code, level);
        if (manual) unit_removestatus(attacker, manual, STATUS_REMOVE_SCRIPT);
        if (!paid) return damage;
    }
    return damage + (int)S_SpellData(code, level, 1);
}

/* Return the resolved Orb rank and its authored bonus only after the attack
 * projectile has been allocated. The caller snapshots all damage rings on the
 * missile; the next attack (or a later mana change) cannot change this shot. */
bool S_DestroyerOrbCommitAttack(edict_t *attacker, edict_t *target,
                                uint32_t *ability, uint32_t *rank, int *bonus) {
    heroabilitystatus_t *manual = NULL;
    uint32_t level = 0, code;
    bool paid;
    if (!attacker || !target || !ability || !rank || !bonus || !attacker->unit_state ||
        (attacker->unit_state->attack1.weapon != WPN_MISSILE &&
         attacker->unit_state->attack1.weapon != WPN_MSPLASH)) return false;
    code = attack_modifier_code(attacker, &level, &manual);
    if (!level || G_AbilityCode(code) != ID_DESTROYER_ORB) return false;
    /* Orb's magical enhancement cannot fire on an immune victim. The normal
     * weapon attack still proceeds without consuming mana. */
    paid = S_SpellIsEnemy(attacker, target) && S_SpellAllowsTarget(code, attacker, target) &&
           !S_UnitSpellImmune(target) && S_SpellSpendMana(attacker, code, level);
    if (manual) unit_removestatus(attacker, manual, STATUS_REMOVE_SCRIPT);
    if (!paid) return false;
    *ability = code;
    *rank = level;
    *bonus = (int)S_SpellData(code, level, 1);
    return true;
}

bool S_ColdArrowsIssueOrder(edict_t *attacker, edict_t *target, uint32_t ability) {
    status_application_t app;
    heroabilitystatus_t *status;
    uint32_t level;

    if (!attacker || !target || !cold_attack_ability(ability) ||
        !G_UnitAbilityLevel(attacker, ability) || !S_AttackCanTarget(attacker, target) ||
        !attacker->unit_state || attacker->unit_state->attack1.weapon != WPN_MISSILE) return false;
    level = G_UnitAbilityLevel(attacker, ability);
    app = (status_application_t){
        .buff = GetClassName(ability), .level = level, .source_ability = ability,
        .rank = level, .buff_flags = WC3_STATUS_BUFF_ONE_SHOT_ATTACK
    };
    status = unit_applystatus(attacker, &app);
    if (!status) return false;
    status->buff_flags |= WC3_STATUS_BUFF_ONE_SHOT_ATTACK;
    if (S_OrderAttack(attacker, target)) return true;
    unit_removestatus(attacker, status, STATUS_REMOVE_SCRIPT);
    return false;
}

int S_ColdArrowsDamage(edict_t *attacker, edict_t *target, int damage) {
    uint32_t code = 0, level = 0;
    heroabilitystatus_t *manual = NULL;
    cstring_t buff_list, buff;

    if (!attacker || !target || !attacker->unit_state ||
        attacker->unit_state->attack1.weapon != WPN_MISSILE) return damage;
    FOR_LOOP(i, MAX_UNIT_STATUSES) {
        heroabilitystatus_t *status = attacker->unit_state->statuses + i;
        uint32_t const source = status->source_ability ? status->source_ability : status->code;
        if (!status->level || (status->timestamp && status->timestamp <= G_Time()) ||
            !(status->buff_flags & WC3_STATUS_BUFF_ONE_SHOT_ATTACK) ||
            !cold_attack_ability(source)) continue;
        manual = status;
        code = source;
        level = status->rank ? status->rank : status->level;
        break;
    }
    /* TFT Frost Tower owns Afra as a passive attack ability. Unlike the Sea
     * Witch's Frost Arrows, it has no selected autocast state. */
    if (!level) {
        uint32_t const frost_level = G_UnitAbilityLevel(attacker, ID_FROST_ATTACK);
        if (frost_level) {
            code = ID_FROST_ATTACK;
            level = frost_level;
        }
    }
    if (!level && attacker->unit_state->autocast &&
        cold_attack_ability(attacker->unit_state->autocast) &&
        G_UnitAutocastIsOn(attacker, attacker->unit_state->autocast)) {
        code = attacker->unit_state->autocast;
        level = G_UnitAbilityLevel(attacker, code);
    }
    if (!code || !level) return damage;
    if (!S_SpellSpendMana(attacker, code, level)) {
        if (manual) unit_removestatus(attacker, manual, STATUS_REMOVE_SCRIPT);
        return damage;
    }
    if (manual) unit_removestatus(attacker, manual, STATUS_REMOVE_SCRIPT);
    buff_list = S_SpellBuffId(code, level);
    /* Afra authors only Bfro. Cold Arrows aliases such as ANfa author a
     * two-entry list whose second entry is the visible slow status. */
    buff = S_SpellBuffToken(buff_list, G_AbilityCode(code) == ID_FROST_ATTACK ? 0 : 1);
    if (!buff) buff = "Bcsd";
    S_SpellApplyTimedTargetStatus(target, code, level, buff,
        S_SpellResistantDuration(code, level, target));
    return damage + (int)S_SpellData(code, level, 1);
}

/* Authored AbilityFunc MissileArt normally supplies this value. Keep the
 * stock Searing Arrow missile available for data sets that omit that field. */
cstring_t S_SearingArrowsMissileArt(edict_t *attacker) {
    uint32_t level = 0, code;
    cstring_t art;
    if (!attacker || !attacker->unit_state ||
        (attacker->unit_state->attack1.weapon != WPN_MISSILE &&
         attacker->unit_state->attack1.weapon != WPN_MSPLASH)) return NULL;
    code = attack_modifier_code(attacker, &level, NULL);
    /* Orb art is selected only after its mana is actually spent at launch. */
    if (level && G_AbilityCode(code) == ID_DESTROYER_ORB) return NULL;
    if (!code && attacker->unit_state->autocast && cold_attack_ability(attacker->unit_state->autocast) &&
        G_UnitAutocastIsOn(attacker, attacker->unit_state->autocast)) {
        code = attacker->unit_state->autocast;
        level = G_UnitAbilityLevel(attacker, code);
    }
    if (!code || !level || attacker->mana.value < S_SpellNumber(code, ABILITY_NUMBER_COST, level))
        return NULL;
    art = G_AbilityEffectArt(code, WC3_EFFECT_MISSILE, 0);
    if (art) return art;
    return G_AbilityCode(code) == ID_DESTROYER_ORB ?
        "Abilities\\Spells\\Undead\\OrbOfDeath\\AnnihilationMissile.mdl" :
        "Abilities\\Weapons\\SearingArrow\\Missile.mdl";
}

static uint32_t mana_shield_buff(uint32_t code, uint32_t level) {
    cstring_t buff = S_SpellBuffId(code, level);
#if BZ_COMPAT_WORKAROUNDS
    /* RoC/TFT 1.07 omits ANms.BuffID; Mana Shield's stock active marker is BNms. */
    if ((!buff || strlen(buff) < 4) && G_AbilityCode(code) == ID_MANA_SHIELD) buff = "BNms";
#endif
    return buff && strlen(buff) >= 4 ? FS_SLKKey(buff) : 0;
}

static void mana_shield_remove(edict_t *unit, uint32_t buff) {
    FOR_LOOP(i, unit->unit_state ? MAX_UNIT_STATUSES : 0)
        if (unit->unit_state->statuses[i].level && unit->unit_state->statuses[i].code == buff)
            unit_removestatus(unit, unit->unit_state->statuses + i, STATUS_REMOVE_SCRIPT);
    G_InvalidateUnitInfoPanel(unit);
}

static void mana_shield_apply(edict_t *unit, uint32_t code, uint32_t level, uint32_t buff) {
    heroabilitystatus_t *status;
    if (!unit || !buff || unit->mana.value <= 0.0f) return;
    unit_addstatus(unit, GetClassName(buff), level);
    status = unit_findstatus(unit, buff);
    if (!status) return;
    status->source_ability = code;
    status->rank = level;
    unit_status_enabletargetart(unit, status, "origin");
}

/* Mana Shield owns its authored buff so learned-but-inactive abilities never intercept damage. */
BZ_ABILITY_PROC(CAbilityManaShield) {
    uint32_t code = call && call->item && call->item->code ? call->item->code : 0;
    auraAbilityRef_t ref;
    uint32_t level, buff;
    bool active;
    if (!code) {
        ref = mana_shield_ability(ent);
        code = ref.alias ? ref.alias : ID_MANA_SHIELD;
    }
    level = S_SpellLevel(ent, code); buff = mana_shield_buff(code, level);
    active = buff && G_UnitStatusLevel(ent, buff);
    switch (msg) {
    case A_TOGGLE_ON: return active;
    case A_EXECUTE:
        if (active) mana_shield_remove(ent, buff);
        else mana_shield_apply(ent, code, level, buff);
        return true;
    case A_ORDER:
        if (!call || !call->order) return false;
        ref = mana_shield_ability(ent);
        if (!ref.alias) return false;
        code = ref.alias; level = ref.level; buff = mana_shield_buff(code, level);
        active = buff && G_UnitStatusLevel(ent, buff);
        if (!strcmp(call->order, "manashieldon")) {
            if (!active) mana_shield_apply(ent, code, level, buff);
            return true;
        }
        if (!strcmp(call->order, "manashieldoff")) {
            if (active) mana_shield_remove(ent, buff);
            return true;
        }
        return false;
    case A_DISABLE:
    case A_UNIT_REMOVE:
        if (active) mana_shield_remove(ent, buff);
        return true;
    default: return CAbilitySimpleSpell(ent, msg, call);
    }
}

/* Retail DataA is damage absorbed per mana and DataB is the fraction of each hit absorbed. */
float S_ManaShieldDamage(edict_t *target, float damage) {
    auraAbilityRef_t ref = mana_shield_ability(target);
    uint32_t code = ref.alias ? ref.alias : ID_MANA_SHIELD;
    uint32_t level = ref.level ? ref.level : G_UnitAbilityLevel(target, ID_MANA_SHIELD);
    uint32_t buff = level ? mana_shield_buff(code, level) : 0;
    float ratio, fraction, absorbed;
    if (!buff || !G_UnitStatusLevel(target, buff) || damage <= 0 || target->mana.value <= 0.0f) return damage;
    ratio = S_SpellData(code, level, 1);
    fraction = MIN(1.0f, MAX(0.0f, S_SpellData(code, level, 2)));
    if (ratio <= 0.0f || fraction <= 0.0f) return damage;
    absorbed = MIN((float)damage * fraction, target->mana.value * ratio);
    target->mana.value = MAX(0.0f, target->mana.value - absorbed / ratio);
    if (target->mana.value <= 0.0f) mana_shield_remove(target, buff);
    return damage - (damage == truncf(damage) ? truncf(absorbed) : absorbed);
}

/* Called after the attack resolver has selected the active weapon profile.
 * Do not infer melee from Attack 1 when the hit used Attack 2. */
float S_ThornsMeleeDamageReturn(edict_t const *target, float damage) {
    return target && damage > 0.0f ? damage * hero_aura_bonus((edict_t *)target, ID_THORNS_AURA, 1) : 0.0f;
}

float S_ThornsDamageReturn(edict_t const *target, edict_t const *attacker, float damage) {
    if (!target || !attacker || !attacker->unit_state ||
        (attacker->unit_state->attack1.weapon != WPN_NORMAL && attacker->unit_state->attack1.weapon != WPN_INSTANT))
        return 0.0f;
    return S_ThornsMeleeDamageReturn(target, damage);
}

bool S_EvasionRoll(edict_t *target) {
    abilityAliasRef_t ev = S_ResolveAbilityAlias(target, ID_EVASION);
    uint32_t level;
    float chance = ev.alias && ev.level ? S_SpellData(ev.alias, ev.level, 1) : 0.0f;
    if (target && G_InventoryCanUseItems(target)) {
        FOR_LOOP(slot, G_InventoryCapacity(target)) {
            edict_t *item = G_InventoryItem(target, slot);
            cstring_t abilities = item ? G_ItemAbilityList(item) : NULL;
            if (!abilities) continue;
            PARSE_LIST(abilities, name, parse_segment) {
                uint32_t const code = strlen(name) == 4 ? FS_SLKKey(name) : 0;
                float item_chance;
                if (!code || G_AbilityCode(code) != ID_EVASION) continue;
                item_chance = S_SpellData(code, 1, 1);
                chance = MAX(chance, item_chance);
            }
        }
    }
    if (chance > 0.0f && (float)(rand() % 10000) / 10000.0f < chance) return true;
    level = G_UnitAbilityLevel(target, ID_DRUNKEN_BRAWLER);
    uint32_t code = ID_DRUNKEN_BRAWLER;
    if (!level) { code = ID_DRUNKEN_BRAWLER_CAMPAIGN; level = G_UnitAbilityLevel(target, code); }
    return level && (float)(rand() % 10000) / 10000.0f < S_SpellData(code, level, 4);
}

int S_CriticalStrikeDamage(edict_t *attacker, int damage) {
    /* Resolve the owned alias/rank, not only the inherited parent: creep and
     * campaign variants can author distinct chance and damage multipliers. */
    static uint32_t const bases[] = {
        ID_CRITICAL_STRIKE, ID_CREEP_CRITICAL_STRIKE,
        ID_DRUNKEN_BRAWLER, ID_DRUNKEN_BRAWLER_CAMPAIGN
    };
    FOR_LOOP(i, sizeof(bases) / sizeof(bases[0])) {
        abilityAliasRef_t const own = S_ResolveAbilityAlias(attacker, bases[i]);
        if (!own.level) continue;
        if ((float)(rand() % 100) >= S_SpellData(own.alias, own.level, 1)) return damage;
        return (int)((float)damage * MAX(1.0f, S_SpellData(own.alias, own.level, 2)));
    }
    return damage;
}

float S_SpikedArmorBonus(edict_t const *unit) {
    uint32_t level = G_UnitAbilityLevel(unit, ID_SPIKED_CARAPACE);
    return level ? S_SpellData(ID_SPIKED_CARAPACE, level, 3) : 0.0f;
}

float S_SpikedCarapaceDamageReturn(edict_t const *unit, float damage) {
    abilityAliasRef_t const own = S_ResolveAbilityAlias((edict_t *)unit, ID_SPIKED_CARAPACE);
    if (!own.level || damage <= 0.0f) return 0.0f;
    return MAX(S_SpellData(own.alias, own.level, 2), damage * S_SpellData(own.alias, own.level, 1));
}

float S_SpikedBarricadesDamageReturn(edict_t const *unit, float damage) {
    int32_t const tech_level = G_SpikedBarricadesResearchLevel(unit);

    if (damage <= 0.0f) return 0.0f;
    if (tech_level >= 0) {
        UpgradeData_t const *upgrade;
        float base = 4.0f, increment = 6.0f;
        if (!tech_level) return 0.0f;
        if (G_SpikedBarricadesModernEnabled())
            return 5.0f + damage * (tech_level >= 2 ? 0.50f : 0.20f);
        /* In classic data the upgrade's base/mod fields are the flat damage
         * and improvement. Respect custom UpgradeData whenever supplied. */
        upgrade = G_UpgradeData(MAKEFOURCC('R', 'o', 's', 'p'));
        if (upgrade && upgrade->id == MAKEFOURCC('R', 'o', 's', 'p')) {
            FOR_LOOP(i, 4) {
                /* Percentage-based modern UpgradeData values must not leak
                 * into the disabled-by-default classic calculation. Classic
                 * damage values use positive flat base and flat increment. */
                if (upgrade->effect[i] && upgrade->effectBase[i] >= 1.0f &&
                    upgrade->effectMod[i] >= 1.0f) {
                    base = upgrade->effectBase[i];
                    increment = upgrade->effectMod[i];
                    break;
                }
            }
        }
        return MAX(0.0f, base + increment * (float)(tech_level - 1));
    }
    /* Custom standalone Aspi, without Rosp in Upgrades Used. */
    {
        abilityAliasRef_t const own = S_ResolveAbilityAlias((edict_t *)unit, ID_SPIKED_BARRICADES);
        if (!own.level) return 0.0f;
        return MAX(S_SpellData(own.alias, own.level, 2), damage * S_SpellData(own.alias, own.level, 1));
    }
}

/* Keep the old combined query for existing callers, while combat emits two
 * independent retaliation events with their own damage semantics. */
float S_SpikedDamageReturn(edict_t const *unit, float damage) {
    return S_SpikedCarapaceDamageReturn(unit, damage) +
           S_SpikedBarricadesDamageReturn(unit, damage);
}

/* Pulverize is a passive attack proc. DataA is percent chance, DataB damage,
 * DataC/D full/half damage radii; the authored Area cell is unused.
 * Its damage is an authored physical-spell event, so secondary victims do not
 * recursively trigger attack listeners. */
void S_PulverizeAttack(edict_t *attacker, edict_t const *primary) {
    abilityAliasRef_t ability = S_ResolveAbilityAlias(attacker, ID_PULVERIZE);
    uint32_t code = ability.alias, level = ability.level;
    float full_radius, partial_radius, chance, full_damage, partial_damage;
    if (!level || !primary) return;
    chance = S_SpellData(code, level, 1) * 0.01f;
    if ((float)(rand() % 10000) / 10000.0f >= chance) return;
    full_damage = S_SpellData(code, level, 2);
    partial_damage = full_damage * 0.5f;
    full_radius = S_SpellData(code, level, 3);
    partial_radius = S_SpellData(code, level, 4);
    FILTER_EDICTS(target, target != attacker && target != primary &&
                  S_SpellIsAliveTarget(target) && S_SpellIsEnemy(attacker, target) &&
                  G_UnitTargetType(target) == TARG_GROUND) {
        float distance = Vector2_distance(&target->s.origin2, &primary->s.origin2);
        float amount = distance <= full_radius ? full_damage :
                       distance <= partial_radius ? partial_damage : 0.0f;
        /* Damage listeners may distinguish the two rings even below 1 HP. */
        if (amount > 0.0f) S_SpellDamageReal(target, attacker, amount);
    }
}
