#include "g_wow_local.h"
#include <stdlib.h>

static wowMove_t wow_shot_move = { "Shoot", NULL, NULL };

/* Armor mitigates physical hits. Shield block is a separate roll, never an
 * unconditional subtraction from every hit or from spell damage. */
static uint32_t Wow_PhysicalHit(edict_t *target, uint32_t damage, uint32_t level) {
    if (!damage || !target->client) return damage;
    wowClient_t *wc = (wowClient_t *)target->client;
    uint32_t scale = 400 + 85 * level;
    uint32_t armor = MIN(wc->armor, 3 * scale);
    damage = MAX(1u, (damage * scale + (scale + armor) / 2) / (scale + armor));
    if (wc->block && rand() % 100 < 5) damage -= MIN(damage, wc->block);
    return damage;
}

uint32_t Wow_MeleeDamage(edict_t *attacker, edict_t *target, bool offhand) {
    wowEntityLocal_t *local = Wow_EntityLocal(attacker);
    wowClient_t *wc = (wowClient_t *)attacker->client;
    if (offhand && !wc) return 0;
    uint32_t entry = offhand ? wc->equipment.off : local->weapon_entry;
    uint32_t damage = Wow_RollWeaponDamage(entry);
    uint32_t level = 1;
    if (wc) {
        wowWeapon_t const *weapon = entry ? Wow_WeaponByEntry(entry) : NULL;
        level = wc->client.ps.stats[WOW_STAT_LEVEL];
        damage += wc->attack_power * (weapon ? weapon->delay : 2000u) / 14000u;
        if (offhand) damage = MAX(1u, damage / 2);
    } else if (target->client && local->creature_entry) {
        wowCreature_t const *type = Wow_CreatureByEntry(local->creature_entry);
        if (type) level = type->min_level;
    }
    if (wc || target->client)
        damage = Wow_TalentMeleeDamage(attacker, target, damage, (uint32_t)(rand() % 100));
    return Wow_PhysicalHit(target, damage, level);
}

void Wow_StopShooting(edict_t *player) {
    wowClient_t *wc = (wowClient_t *)player->client;
    if (!wc || !wc->ranged_target) return;
    wc->ranged_target = NULL;
    player->s.model2 = wc->melee_model;
    player->s.image = wc->hand_image[WOW_EQUIP_MAIN];
    if (wc->left_hand) wc->left_hand->s.model = wc->offhand_model;
}

/* Revalidate target, weapon and range every shot, including while cooling
 * down. Stop/restart and target changes never reset a weapon's clock. */
bool Wow_Shoot(edict_t *player, edict_t *target) {
    wowClient_t *wc = (wowClient_t *)player->client;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    if (!wc || !wc->ranged_model || wc->taxi_flying || local->dead || local->attack_time ||
        local->cast_spell != SPELL_NONE || local->cast_release_time || !Wow_IsAttackTarget(player, target) ||
        Wow_GearBroken(&wc->equipment, WOW_EQUIP_RANGED)) return false;
    wowWeapon_t const *weapon = Wow_WeaponByEntry(wc->equipment.ranged);
    if (!weapon) return false;
    float range = Vector3_distance(&target->s.origin, &player->s.origin);
    bool wand = weapon->subclass == 19, thrown = weapon->inventory_type == 25;
    if ((!wand && range < 8) || range > (wand || thrown ? 30 : 35)) return false;

    local->enemy = NULL;
    wc->ranged_target = target;
    wc->shot_serial = Wow_EntityLocal(target)->spawn_serial;
    player->s.model2 = wc->ranged_model;
    player->s.image = wc->hand_image[WOW_EQUIP_RANGED];
    if (wc->left_hand) wc->left_hand->s.model = 0;
    Wow_FaceTarget(player, target);
    if (wc->shot_ms || local->pain_time) return true;
    Wow_ConsumableInterrupt(player);
    cstring_t const anim[] = {wand ? "Attack1H" : thrown ? "AttackThrown" :
        weapon->subclass == 2 ? "AttackBow" : "AttackRifle", "ReadyBow", "Attack1H", NULL};
    Wow_SetEntityMoveFirstAnimation(player, &wow_shot_move, anim);
    wc->shot_ms = weapon->delay;
    uint32_t damage = Wow_TalentWeaponDamage(player, Wow_RollWeaponDamage(weapon->entry), true);
    Wow_ApplyDamage(target, player, damage);
    if (!Wow_IsAttackTarget(player, target)) Wow_StopShooting(player);
    return true;
}

void Wow_WeaponFrame(edict_t *player, bool moving) {
    wowClient_t *wc = (wowClient_t *)player->client;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    wc->shot_ms -= MIN(FRAMETIME, wc->shot_ms);
    wc->offhand_ms -= MIN(FRAMETIME, wc->offhand_ms);
    if (wc->ranged_target) {
        if (moving || Wow_EntityLocal(wc->ranged_target)->spawn_serial != wc->shot_serial ||
            !Wow_Shoot(player, wc->ranged_target)) Wow_StopShooting(player);
        return;
    }
    if (!wc->equipment.off || Wow_ArmorByEntry(wc->equipment.off) || wc->offhand_ms ||
        local->dead || local->pain_time ||
        local->cast_spell != SPELL_NONE || local->cast_release_time || !Wow_EntityAffectingCombat(player) ||
        Wow_GearBroken(&wc->equipment, WOW_EQUIP_OFF)) return;
    wowWeapon_t const *weapon = Wow_WeaponByEntry(wc->equipment.off);
    if (!weapon) return;
    edict_t *target = local->enemy;
    if (Vector3_distance(&target->s.origin, &player->s.origin) > WOW_MELEE_RANGE) return;
    wc->offhand_ms = weapon->delay;
    Wow_ApplyDamage(target, player, Wow_MeleeDamage(player, target, true));
}
