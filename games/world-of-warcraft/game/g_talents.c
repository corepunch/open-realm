#include "g_wow_local.h"
#include "g_talents.h"
#include <limits.h>
#include <string.h>

enum { WOW_TALENT_FIRST_LEVEL = 10, WOW_TALENT_LEVEL_CAP = 60 };

typedef struct {
    char const *name;
    char const *effect_label;
    uint8_t tier, max_rank;
    wowTalentEffect_t effect;
    uint16_t amount;
} wowTalentNode_t;

#define N(name, tier, cap, effect, amount, label) {name, label, tier, cap, effect, amount}
static wowTalentNode_t const wow_talent_trees[12][WOW_TALENT_NODES] = {
    [1] = {
        N("Cruelty", 0, 5, WOW_TALENT_EFFECT_MELEE_CRIT, 1, "+1% melee critical chance"),
        N("Deflection", 0, 5, WOW_TALENT_EFFECT_PARRY, 1, "+1% parry chance"),
        N("Heavy Blows", 1, 10, WOW_TALENT_EFFECT_MELEE_DAMAGE, 1, "+1% melee damage"),
        N("Iron Resolve", 1, 10, WOW_TALENT_EFFECT_MAX_HEALTH, 2, "+2% maximum health"),
        N("Veteran's Guard", 2, 12, WOW_TALENT_EFFECT_ARMOR, 2, "+2% armor"),
        N("Battle Rhythm", 2, 12, WOW_TALENT_EFFECT_ATTACK_POWER, 2, "+2% attack power")
    },
    [2] = {
        N("Vigilance", 0, 5, WOW_TALENT_EFFECT_ARMOR, 2, "+2% armor"),
        N("Righteous Strikes", 0, 5, WOW_TALENT_EFFECT_MELEE_DAMAGE, 1, "+1% melee damage"),
        N("Lay on Hands", 1, 10, WOW_TALENT_EFFECT_HEALING, 1, "+1 healing"),
        N("Sanctuary", 1, 10, WOW_TALENT_EFFECT_MAX_HEALTH, 2, "+2% maximum health"),
        N("Holy Purpose", 2, 12, WOW_TALENT_EFFECT_MAX_MANA, 2, "+2% maximum mana"),
        N("Blessed Might", 2, 12, WOW_TALENT_EFFECT_ATTACK_POWER, 2, "+2% attack power")
    },
    [3] = {
        N("Sure Aim", 0, 5, WOW_TALENT_EFFECT_RANGED_DAMAGE, 2, "+2% ranged damage"),
        N("Beast Tactics", 0, 5, WOW_TALENT_EFFECT_MELEE_DAMAGE, 1, "+1% melee damage"),
        N("Field Dressing", 1, 10, WOW_TALENT_EFFECT_MAX_HEALTH, 2, "+2% maximum health"),
        N("Quick Draw", 1, 10, WOW_TALENT_EFFECT_RANGED_DAMAGE, 2, "+2% ranged damage"),
        N("Keen Senses", 2, 12, WOW_TALENT_EFFECT_ATTACK_POWER, 2, "+2% attack power"),
        N("Eagle's Focus", 2, 12, WOW_TALENT_EFFECT_SPELL_POWER, 1, "+1 spell damage")
    },
    [4] = {
        N("Precision", 0, 5, WOW_TALENT_EFFECT_MELEE_DAMAGE, 1, "+1% melee damage"),
        N("Fleet Footwork", 0, 5, WOW_TALENT_EFFECT_ARMOR, 2, "+2% armor"),
        N("Open Wounds", 1, 10, WOW_TALENT_EFFECT_MELEE_CRIT, 1, "+1% melee critical chance"),
        N("Shadow Guard", 1, 10, WOW_TALENT_EFFECT_MAX_HEALTH, 2, "+2% maximum health"),
        N("Lethal Tempo", 2, 12, WOW_TALENT_EFFECT_ATTACK_POWER, 2, "+2% attack power"),
        N("Deadly Aim", 2, 12, WOW_TALENT_EFFECT_RANGED_DAMAGE, 2, "+2% ranged damage")
    },
    [5] = {
        N("Renewed Faith", 0, 5, WOW_TALENT_EFFECT_MAX_HEALTH, 2, "+2% maximum health"),
        N("Inner Reserve", 0, 5, WOW_TALENT_EFFECT_MAX_MANA, 2, "+2% maximum mana"),
        N("Focused Prayer", 1, 10, WOW_TALENT_EFFECT_CAST_TIME, 50, "−50 ms cast time"),
        N("Divine Bulwark", 1, 10, WOW_TALENT_EFFECT_ARMOR, 2, "+2% armor"),
        N("Serenity", 2, 12, WOW_TALENT_EFFECT_SPELL_POWER, 1, "+1 spell damage"),
        N("Graceful Recovery", 2, 12, WOW_TALENT_EFFECT_MAX_HEALTH, 2, "+2% maximum health")
    },
    [7] = {
        N("Totemic Force", 0, 5, WOW_TALENT_EFFECT_ATTACK_POWER, 2, "+2% attack power"),
        N("Ancestral Vigor", 0, 5, WOW_TALENT_EFFECT_MAX_HEALTH, 2, "+2% maximum health"),
        N("Stormstrike", 1, 10, WOW_TALENT_EFFECT_MELEE_DAMAGE, 1, "+1% melee damage"),
        N("Clear Current", 1, 10, WOW_TALENT_EFFECT_MAX_MANA, 2, "+2% maximum mana"),
        N("Elemental Reach", 2, 12, WOW_TALENT_EFFECT_CAST_TIME, 50, "−50 ms cast time"),
        N("Spirit's Grace", 2, 12, WOW_TALENT_EFFECT_HEALING, 1, "+1 healing")
    },
    [8] = {
        N("Improved Fireball", 0, 5, WOW_TALENT_EFFECT_CAST_TIME, 100, "−100 ms Fireball cast time"),
        N("Improved Frostbolt", 0, 5, WOW_TALENT_EFFECT_CAST_TIME, 100, "−100 ms Frostbolt cast time"),
        N("Arcane Reserve", 1, 10, WOW_TALENT_EFFECT_MAX_MANA, 2, "+2% maximum mana"),
        N("Elemental Power", 1, 10, WOW_TALENT_EFFECT_SPELL_POWER, 1, "+1 spell damage"),
        N("Focused Casting", 2, 12, WOW_TALENT_EFFECT_CAST_TIME, 50, "−50 ms cast time"),
        N("Mystic Recovery", 2, 12, WOW_TALENT_EFFECT_MAX_HEALTH, 2, "+2% maximum health")
    },
    [9] = {
        N("Demonic Resilience", 0, 5, WOW_TALENT_EFFECT_MAX_HEALTH, 2, "+2% maximum health"),
        N("Dark Knowledge", 0, 5, WOW_TALENT_EFFECT_SPELL_POWER, 1, "+1 spell damage"),
        N("Soul Reserve", 1, 10, WOW_TALENT_EFFECT_MAX_MANA, 2, "+2% maximum mana"),
        N("Withering Touch", 1, 10, WOW_TALENT_EFFECT_MELEE_DAMAGE, 1, "+1% melee damage"),
        N("Fel Mastery", 2, 12, WOW_TALENT_EFFECT_CAST_TIME, 50, "−50 ms cast time"),
        N("Shadow Renewal", 2, 12, WOW_TALENT_EFFECT_HEALING, 1, "+1 healing")
    },
    [11] = {
        N("Natural Toughness", 0, 5, WOW_TALENT_EFFECT_MAX_HEALTH, 2, "+2% maximum health"),
        N("Predator's Instinct", 0, 5, WOW_TALENT_EFFECT_MELEE_CRIT, 1, "+1% melee critical chance"),
        N("Wild Strikes", 1, 10, WOW_TALENT_EFFECT_MELEE_DAMAGE, 1, "+1% melee damage"),
        N("Living Bark", 1, 10, WOW_TALENT_EFFECT_ARMOR, 2, "+2% armor"),
        N("Moonlit Focus", 2, 12, WOW_TALENT_EFFECT_SPELL_POWER, 1, "+1 spell damage"),
        N("Renewing Spirit", 2, 12, WOW_TALENT_EFFECT_HEALING, 1, "+1 healing")
    }
};
#undef N

static wowTalentNode_t const *Wow_TalentNode(uint32_t class_id, uint32_t index) {
    if (class_id >= sizeof(wow_talent_trees) / sizeof(wow_talent_trees[0]) || index >= WOW_TALENT_NODES ||
        !wow_talent_trees[class_id][index].name) return NULL;
    return &wow_talent_trees[class_id][index];
}

static uint32_t Wow_TalentPointsEarned(uint32_t level) {
    if (level < WOW_TALENT_FIRST_LEVEL) return 0;
    if (level > WOW_TALENT_LEVEL_CAP) level = WOW_TALENT_LEVEL_CAP;
    return level - WOW_TALENT_FIRST_LEVEL + 1;
}

uint32_t Wow_TalentPointsForSpec(wowTalents_t const *talents, uint32_t level, uint32_t spec) {
    uint32_t spent = 0;
    if (!talents || spec >= WOW_TALENT_SPECS) return 0;
    for (uint32_t i = 0; i < WOW_TALENT_NODES; ++i) spent += talents->ranks[spec][i];
    uint32_t earned = Wow_TalentPointsEarned(level);
    return spent <= earned ? earned - spent : 0;
}

uint32_t Wow_TalentPoints(wowTalents_t const *talents, uint32_t level) {
    return talents ? Wow_TalentPointsForSpec(talents, level, talents->active_spec) : 0;
}

bool Wow_TalentsValid(wowTalents_t const *talents, uint32_t class_id, uint32_t level) {
    if (!talents || !class_id || class_id >= 12 || !wow_talent_trees[class_id][0].name ||
        !level || level > WOW_TALENT_LEVEL_CAP || talents->active_spec >= WOW_TALENT_SPECS) return false;
    for (uint32_t spec = 0; spec < WOW_TALENT_SPECS; ++spec) {
        uint32_t spent[3] = {0, 0, 0};
        uint32_t total = 0;
        for (uint32_t i = 0; i < WOW_TALENT_NODES; ++i) {
            wowTalentNode_t const *node = Wow_TalentNode(class_id, i);
            uint32_t rank = talents->ranks[spec][i];
            if (rank > node->max_rank) return false;
            spent[node->tier] += rank;
            total += rank;
        }
        if (total > Wow_TalentPointsEarned(level) ||
            (spent[1] && spent[0] < 5) || (spent[2] && spent[0] + spent[1] < 15)) return false;
    }
    return true;
}

char const *Wow_TalentName(uint32_t class_id, uint32_t index) {
    wowTalentNode_t const *n = Wow_TalentNode(class_id, index);
    return n ? n->name : NULL;
}
uint32_t Wow_TalentNodeTier(uint32_t class_id, uint32_t index) {
    wowTalentNode_t const *n = Wow_TalentNode(class_id, index);
    return n ? n->tier : UINT_MAX;
}
uint32_t Wow_TalentNodeMaxRank(uint32_t class_id, uint32_t index) {
    wowTalentNode_t const *n = Wow_TalentNode(class_id, index);
    return n ? n->max_rank : 0;
}
wowTalentEffect_t Wow_TalentEffectForNode(uint32_t class_id, uint32_t index) {
    wowTalentNode_t const *n = Wow_TalentNode(class_id, index);
    return n ? n->effect : WOW_TALENT_EFFECT_NONE;
}
char const *Wow_TalentEffectLabel(uint32_t class_id, uint32_t index) {
    wowTalentNode_t const *n = Wow_TalentNode(class_id, index);
    return n ? n->effect_label : NULL;
}

uint32_t Wow_TalentEffectForSpec(wowTalents_t const *talents, uint32_t class_id, uint32_t spec, wowTalentEffect_t effect) {
    uint32_t value = 0;
    if (!talents || spec >= WOW_TALENT_SPECS || effect <= WOW_TALENT_EFFECT_NONE || effect >= WOW_TALENT_EFFECT_COUNT) return 0;
    for (uint32_t i = 0; i < WOW_TALENT_NODES; ++i) {
        wowTalentNode_t const *node = Wow_TalentNode(class_id, i);
        if (node && node->effect == effect) value += (uint32_t)talents->ranks[spec][i] * node->amount;
    }
    return value;
}

static bool Wow_TalentPlayer(edict_t *player, wowClient_t **client_out, uint32_t *level_out, bool require_valid) {
    if (!player || !player->client) return false;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    if (!local || local->dead || !local->health) return false;
    wowClient_t *client = (wowClient_t *)player->client;
    if (client->taxi_flying || client->ranged_target || client->craft_ms ||
        Wow_EntityAffectingCombat(player) || local->attack_time ||
        local->cast_spell != SPELL_NONE || local->cast_release_time) return false;
    uint32_t level = client->client.ps.stats[WOW_STAT_LEVEL];
    if (require_valid && !Wow_TalentsValid(&client->talents, client->character_class, level)) return false;
    if (client_out) *client_out = client;
    if (level_out) *level_out = level;
    return true;
}

bool Wow_TalentLearn(edict_t *player, uint32_t index) {
    wowClient_t *client;
    uint32_t level;
    if (!Wow_TalentPlayer(player, &client, &level, true)) return false;
    uint32_t class_id = client->character_class;
    wowTalentNode_t const *node = Wow_TalentNode(class_id, index);
    if (!node ||
        client->talents.ranks[client->talents.active_spec][index] >= node->max_rank ||
        !Wow_TalentPoints(&client->talents, level)) return false;
    uint32_t prior = 0;
    for (uint32_t i = 0; i < WOW_TALENT_NODES; ++i) {
        wowTalentNode_t const *other = Wow_TalentNode(class_id, i);
        if (other->tier < node->tier) prior += client->talents.ranks[client->talents.active_spec][i];
    }
    if ((node->tier == 1 && prior < 5) || (node->tier == 2 && prior < 15)) return false;
    ++client->talents.ranks[client->talents.active_spec][index];
    return true;
}

bool Wow_TalentsReset(edict_t *player) {
    wowClient_t *client;
    if (!Wow_TalentPlayer(player, &client, NULL, false)) return false;
    uint32_t active = client->talents.active_spec;
    if (active >= WOW_TALENT_SPECS) return false;
    memset(client->talents.ranks[active], 0, sizeof(client->talents.ranks[active]));
    return true;
}

bool Wow_TalentSwitch(edict_t *player, uint32_t spec) {
    wowClient_t *client;
    uint32_t level;
    if (spec >= WOW_TALENT_SPECS || !Wow_TalentPlayer(player, &client, &level, true) ||
        !Wow_TalentsValid(&client->talents, client->character_class, level)) return false;
    client->talents.active_spec = (uint8_t)spec;
    return true;
}

uint32_t Wow_TalentEffect(edict_t *player, wowTalentEffect_t effect) {
    if (!player || !player->client || effect <= WOW_TALENT_EFFECT_NONE || effect >= WOW_TALENT_EFFECT_COUNT) return 0;
    wowClient_t const *client = (wowClient_t const *)player->client;
    uint32_t class_id = client->character_class, level = client->client.ps.stats[WOW_STAT_LEVEL];
    if (!Wow_TalentsValid(&client->talents, class_id, level)) return 0;
    return Wow_TalentEffectForSpec(&client->talents, class_id, client->talents.active_spec, effect);
}

uint32_t Wow_TalentCastTime(edict_t *player, uint32_t spell, uint32_t base_ms) {
    if (!player || !player->client) return base_ms;
    wowClient_t const *client = (wowClient_t const *)player->client;
    uint32_t class_id = client->character_class;
    if (!Wow_TalentsValid(&client->talents, class_id, client->client.ps.stats[WOW_STAT_LEVEL]) ||
        !Wow_SpellKnown(class_id, spell)) return base_ms;
    uint32_t reduction = 0;
    for (uint32_t i = 0; i < WOW_TALENT_NODES; ++i) {
        wowTalentNode_t const *node = Wow_TalentNode(class_id, i);
        if (node->effect != WOW_TALENT_EFFECT_CAST_TIME) continue;
        if (class_id == WOW_CLASS_MAGE && i < 2) {
            if ((i == 0 && (spell == WOW_SPELL_FIREBOLT || spell == WOW_SPELL_FIREBALL_RANK2)) ||
                (i == 1 && (spell == WOW_SPELL_FROSTBOLT || spell == WOW_SPELL_MAGE_FROSTBOLT_R2)))
                reduction += (uint32_t)client->talents.ranks[client->talents.active_spec][i] * node->amount;
        } else {
            reduction += (uint32_t)client->talents.ranks[client->talents.active_spec][i] * node->amount;
        }
    }
    return reduction < base_ms ? base_ms - reduction : 0;
}

/* The character sheet and combat both start with the pre-crit damage. */
uint32_t Wow_TalentWeaponDamage(edict_t *attacker, uint32_t damage, bool ranged) {
    wowTalentEffect_t kind = ranged ? WOW_TALENT_EFFECT_RANGED_DAMAGE : WOW_TALENT_EFFECT_MELEE_DAMAGE;
    uint64_t scaled = (uint64_t)damage * (100u + Wow_TalentEffect(attacker, kind)) / 100u;
    return scaled > UINT_MAX ? UINT_MAX : (uint32_t)scaled;
}

uint32_t Wow_TalentMeleeDamage(edict_t *attacker, edict_t *target, uint32_t damage, uint32_t roll) {
    if (roll >= 100) return damage;
    if (roll < Wow_TalentEffect(target, WOW_TALENT_EFFECT_PARRY)) return 0;
    damage = Wow_TalentWeaponDamage(attacker, damage, false);
    if (roll < Wow_TalentEffect(attacker, WOW_TALENT_EFFECT_MELEE_CRIT))
        return damage > UINT_MAX / 2 ? UINT_MAX : damage * 2;
    return damage;
}
