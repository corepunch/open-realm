/* Damage math and property/event publication for SC2 effect leaves. */
#include "s_damage.h"

void SC2_DamageApply(edict_t *source,edict_t *victim,
                     sc2DamageEffect_t const *effect,float fraction) {
    if (!source || !victim || !effect || !victim->inuse || !victim->unit.initialized ||
        !SC2_UnitAlive(&victim->unit) || !isfinite(fraction) || fraction<=0 ||
        (victim->unit.states&(1u<<SC2_UNIT_INVULNERABLE))) return;

    float amount=effect->amount;
    FOR_LOOP(i,SC2_DAMAGE_ATTRIBUTE_COUNT) {
        if (!(effect->attribute_bonus_mask&(1u<<i))) continue;
        if (victim->unit.target_flags&(1ull<<(SC2_TARGET_LIGHT+i))) amount+=effect->attribute_bonus[i];
    }
    amount*=fraction;
    if (!isfinite(amount) || amount<=0) return;
    float damage_minimum=0.5f;
    if (!SC2_MapDamageMinimum(&damage_minimum)) return;

    float armor=victim->unit.armor;
    float shield_armor=victim->unit.shield_armor;
    float armor_reduction=effect->armor_reduction_present ? effect->armor_reduction :
        (effect->catalog_resolved ? 0.0f : 1.0f);
    float shield_old=victim->unit.vitals[2].value,shield_damage=0,life_damage=0;
    if (shield_old>0) {
        float shield_hit=MAX(damage_minimum,amount-shield_armor);
        shield_damage=MIN(shield_old,shield_hit);
        SC2_UnitSetProperty(&victim->unit,8,shield_old-shield_damage);
        float overflow=MAX(0,shield_hit-shield_old);
        if (overflow>0) life_damage=MAX(damage_minimum,overflow-armor*armor_reduction);
    } else {
        life_damage=MAX(damage_minimum,amount-armor*armor_reduction);
    }

    float life_old=victim->unit.vitals[0].value;
    float life_applied=MIN(life_old,life_damage);
    if (life_applied>0) SC2_UnitSetProperty(&victim->unit,0,life_old-life_applied);
    bool died=!SC2_UnitAlive(&victim->unit);
    SC2_UpdateUnit(victim);
    if (died && !effect->no_kill_credit && source!=victim && source->inuse && source->unit.initialized) source->unit.kills++;
    galaxy_combat_damage(sc2_level.vm,source,victim,shield_damage+life_applied,
                         shield_damage>0,life_applied>0,died);
}
