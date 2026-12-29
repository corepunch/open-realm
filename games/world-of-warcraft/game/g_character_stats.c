#include "g_wow_local.h"
#include "g_attributes.h"

static uint16_t Wow_TalentScale(uint16_t value, uint32_t percent) {
    uint64_t scaled = (uint64_t)value * (100u + percent) / 100u;
    return scaled > UINT16_MAX ? UINT16_MAX : (uint16_t)scaled;
}

uint32_t Wow_MaxHealth(edict_t const *player) {
    return ((wowClient_t const *)player->client)->max_health;
}

uint32_t Wow_MaxMana(edict_t const *player) {
    return ((wowClient_t const *)player->client)->max_mana;
}

/* Level, items and the active talent build are the persisted inputs. Rebuild the derived values
 * when any input changes. Never refill a wounded character during an exchange. */
void Wow_RebuildStats(edict_t *player, bool refill) {
    wowClient_t *wc = (wowClient_t *)player->client;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    uint32_t level = wc->client.ps.stats[WOW_STAT_LEVEL];
    wowAttributes_t attrs;
    if (!Wow_AttributesFor(wc->race_id, wc->character_class, level, &attrs)) {
        fprintf(stderr, "WoW: no attributes for race %u class %u level %u\n", wc->race_id, wc->character_class, level);
        return;
    }
    wc->base_stats = attrs.base;
    wc->armor = wc->block = 0;
    memset(wc->gear_bonus, 0, sizeof(wc->gear_bonus));
    FOR_LOOP(i, WOW_EQUIP_COUNT) {
        uint32_t entry = Wow_GearEntry(&wc->equipment, i);
        if (!entry || Wow_GearBroken(&wc->equipment, i)) continue;
        wowArmor_t const *armor = Wow_ArmorByEntry(entry);
        if (armor) {
            wc->armor += armor->armor;
            if (i == WOW_EQUIP_CHEST && wc->equipment.reinforced_chest) wc->armor += 8;
            wc->block += armor->block;
        } else {
            wowWeapon_t const *weapon = Wow_WeaponByEntry(entry);
            if (weapon) FOR_LOOP(j, 5) wc->gear_bonus[j] += weapon->bonuses[j];
        }
    }
    uint16_t *values[] = {&attrs.base.strength, &attrs.base.agility, &attrs.base.stamina,
                          &attrs.base.intellect, &attrs.base.spirit};
    FOR_LOOP(i, 5) *values[i] = MAX(0, (int)*values[i] + wc->gear_bonus[i]);
    Wow_DeriveAttributes(&attrs, wc->character_class, level);
    wc->armor += 2 * attrs.base.agility;
    wc->max_health = attrs.derived.max_health;
    wc->max_mana = attrs.derived.max_mana ? attrs.derived.max_mana : 100; /* rage / energy pool */
    wc->attack_power = attrs.derived.melee_attack_power;
    wc->max_health = Wow_TalentScale(wc->max_health, Wow_TalentEffect(player, WOW_TALENT_EFFECT_MAX_HEALTH));
    wc->max_mana = Wow_TalentScale(wc->max_mana, Wow_TalentEffect(player, WOW_TALENT_EFFECT_MAX_MANA));
    wc->attack_power = Wow_TalentScale(wc->attack_power, Wow_TalentEffect(player, WOW_TALENT_EFFECT_ATTACK_POWER));
    wc->armor = Wow_TalentScale(wc->armor, Wow_TalentEffect(player, WOW_TALENT_EFFECT_ARMOR));
    local->health = refill && !local->dead ? wc->max_health : MIN(local->health, wc->max_health);
    local->mana = refill && !local->dead ? wc->max_mana : MIN(local->mana, wc->max_mana);
    player_t *ps = &wc->client.ps;
    ps->stats[WOW_STAT_HEALTH] = local->health;
    ps->stats[WOW_STAT_HEALTH_MAX] = wc->max_health;
    ps->stats[WOW_STAT_POWER] = local->mana;
    ps->stats[WOW_STAT_POWER_MAX] = wc->max_mana;
}
