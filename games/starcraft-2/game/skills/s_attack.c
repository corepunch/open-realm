/* Attack owns effect execution; the catalog supplies data, never client-side rules. */
#include "../g_sc2_local.h"
#include "../hud/hud.h"

#define SC2_COMBAT_PENDING 256
#define SC2_COMBAT_DEPTH 16
typedef struct {
    sc2CombatEffect_t const *effects;
    uint32_t effect_count;
    uint32_t source, target, next, order_target;
    uint32_t source_identity, target_identity;
    uint32_t period_index, period_count;
    uint8_t kind;
    bool cancel_on_retarget;
    char effect_id[64], period_parent[64];
} sc2PendingCombat_t;
static sc2PendingCombat_t sc2_pending_combat[SC2_COMBAT_PENDING];
static uint32_t sc2_next_combat_identity=1;
static uint32_t sc2_pending_count;
static bool sc2_depth_warning;

static uint32_t sc2_identity(edict_t *ent) {
    if (!ent->combat_identity) {
        ent->combat_identity=sc2_next_combat_identity++;
        if (!sc2_next_combat_identity) sc2_next_combat_identity=1;
    }
    return ent->combat_identity;
}

void SC2_CombatReset(void) { memset(sc2_pending_combat,0,sizeof(sc2_pending_combat)); sc2_pending_count=0; sc2_depth_warning=false; }

static sc2CombatEffect_t const *sc2_effect(sc2WeaponCombatView_t const *view,cstring_t id) {
    if (!id || !*id) return NULL;
    for (uint32_t i=0;i<view->effect_count;i++) if (!strcmp(view->effects[i].id,id)) return &view->effects[i];
    return NULL;
}
static bool sc2_primary_filter_matches(edict_t const *source,edict_t const *victim,
                                       uint64_t required,uint64_t excluded);
static bool sc2_damage_radius_matches(sc2DamageEffect_t const *effect,float radius);
static bool sc2_effect_targetable(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                  edict_t const *source,edict_t const *target,uint32_t depth);
static void sc2_effect_run(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                          sc2CombatEffect_t const *effect,uint32_t depth);
static void sc2_effect_run_id(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                              cstring_t id,uint32_t depth) {
    if (depth>=SC2_COMBAT_DEPTH) {
        if (!sc2_depth_warning) { fprintf(stderr,"SC2 combat: effect graph exceeded depth %u\n",SC2_COMBAT_DEPTH); sc2_depth_warning=true; }
        return;
    }
    sc2CombatEffect_t const *effect=sc2_effect(view,id);
    if (!effect) { fprintf(stderr,"SC2 combat: unresolved runtime effect '%s'\n",id ? id : ""); return; }
    sc2_effect_run(source,target,view,effect,depth);
}
static bool sc2_pending_add(sc2WeaponCombatView_t const *view,edict_t *source,edict_t *target,
                            cstring_t effect_id,uint32_t next,uint8_t kind,bool cancel_on_retarget,
                            cstring_t period_parent,uint32_t period_index,uint32_t period_count) {
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) if (!sc2_pending_combat[i].kind) {
        sc2_pending_combat[i]=(sc2PendingCombat_t){.effects=view->effects,.effect_count=view->effect_count,.source=source->s.number,.target=target->s.number,
            .source_identity=sc2_identity(source),.target_identity=sc2_identity(target),.next=next,.kind=kind,
            .order_target=source->order.target,
            .cancel_on_retarget=cancel_on_retarget};
        snprintf(sc2_pending_combat[i].effect_id,sizeof(sc2_pending_combat[i].effect_id),"%s",effect_id);
        if (period_parent) snprintf(sc2_pending_combat[i].period_parent,sizeof(sc2_pending_combat[i].period_parent),"%s",period_parent);
        sc2_pending_combat[i].period_index=period_index;
        sc2_pending_combat[i].period_count=period_count;
        sc2_pending_count++;
        return true;
    }
    fprintf(stderr,"SC2 combat: pending effect capacity %u exhausted\n",SC2_COMBAT_PENDING);
    return false;
}
static sc2CombatEffectLink_t const *sc2_periodic_link(sc2CombatEffect_t const *effect,uint32_t ordinal,
                                                       uint32_t *link_count) {
    sc2CombatEffectLink_t const *only=NULL,*indexed=NULL;
    uint32_t count=0;
    for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_PERIODIC) {
        only=&effect->links[i]; count++;
        if (effect->links[i].index==ordinal) indexed=&effect->links[i];
    }
    if (link_count) *link_count=count;
    return indexed ? indexed : (count==1 ? only : NULL);
}
static float sc2_period_interval(sc2CombatEffect_t const *effect,uint32_t ordinal,sc2CombatEffectLink_t const *link) {
    if (effect->periods_count) return effect->periods[MIN(ordinal,(uint32_t)effect->periods_count-1u)];
    return link ? link->time : 0.0f;
}
static void sc2_effect_run(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                          sc2CombatEffect_t const *effect,uint32_t depth) {
    if (!effect || depth>=SC2_COMBAT_DEPTH || !source->inuse || !target->inuse ||
        !SC2_UnitAlive(&target->unit) || SC2_UnitHidden(&target->unit)) return;
    if (!sc2_primary_filter_matches(source,source,effect->source_required,effect->source_excluded)) return;
    if (!sc2_primary_filter_matches(source,target,effect->primary_required,effect->primary_excluded)) return;
    if (effect->kind!=SC2_COMBAT_DAMAGE && effect->radius_test_count) {
        sc2DamageEffect_t tests={.validator_count=effect->radius_test_count};
        memcpy(tests.validators,effect->radius_tests,effect->radius_test_count*sizeof(tests.validators[0]));
        if (!sc2_damage_radius_matches(&tests,target->unit.radius)) return;
    }
    if (effect->kind==SC2_COMBAT_DAMAGE) {
        sc2WeaponPresentation_t leaf={.effect_count=1};
        leaf.effects[0]=effect->damage;
        SC2_WeaponDamage(source,target,&leaf);
    } else if (effect->kind==SC2_COMBAT_SET) {
        for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_CHILD)
            sc2_effect_run_id(source,target,view,effect->links[i].id,depth+1);
    } else if (effect->kind==SC2_COMBAT_PERSISTENT) {
        uint32_t now=gi.GetTime();
        uint32_t count=effect->period_count ? effect->period_count : 1;
        if (count>4096) { fprintf(stderr,"SC2 combat: persistent %s PeriodCount %u exceeds 4096\n",effect->id,count); return; }
        sc2CombatEffectLink_t const *first_period=NULL;
        for (uint32_t i=0;i<effect->link_count;i++) {
            sc2CombatEffectLink_t const *link=&effect->links[i];
            if (link->role==SC2_COMBAT_LINK_INITIAL) sc2_effect_run_id(source,target,view,link->id,depth+1);
            else if (link->role==SC2_COMBAT_LINK_PERIODIC && (!first_period || link->index<first_period->index)) first_period=link;
        }
        if (!first_period) return;
        if (!effect->period_count) {
            for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_PERIODIC)
                (void)sc2_pending_add(view,source,target,effect->links[i].id,now+(uint32_t)(MAX(0.0f,effect->links[i].time)*1000.0f),
                    SC2_COMBAT_PERSISTENT,effect->channeled,NULL,0,0);
            return;
        }
        float first_interval=sc2_period_interval(effect,0,first_period);
        if (first_interval<=0.0f) sc2_effect_run_id(source,target,view,first_period->id,depth+1);
        if (count>1) {
            uint32_t ordinal=first_interval<=0.0f ? 1u : 0u;
            sc2CombatEffectLink_t const *next_link=sc2_periodic_link(effect,ordinal,NULL);
            if (!next_link) { fprintf(stderr,"SC2 combat: %s has no periodic effect at index %u\n",effect->id,ordinal); return; }
            float interval=first_interval<=0.0f ? sc2_period_interval(effect,ordinal,next_link) : first_interval;
            (void)sc2_pending_add(view,source,target,next_link->id,now+(uint32_t)(MAX(0.0f,interval)*1000.0f),
                SC2_COMBAT_PERSISTENT,effect->channeled,effect->id,ordinal,count);
        } else if (first_interval>0.0f) {
            (void)sc2_pending_add(view,source,target,first_period->id,now+(uint32_t)(first_interval*1000.0f),
                SC2_COMBAT_PERSISTENT,effect->channeled,NULL,0,0);
        }
    } else if (effect->kind==SC2_COMBAT_LAUNCH_MISSILE) {
        cstring_t impact=NULL;
        for (uint32_t i=0;i<effect->link_count;i++) {
            if (effect->links[i].role==SC2_COMBAT_LINK_LAUNCH)
                sc2_effect_run_id(source,target,view,effect->links[i].id,depth+1);
            else if (effect->links[i].role==SC2_COMBAT_LINK_IMPACT) impact=effect->links[i].id;
        }
        if (!impact) return;
        if (!(effect->speed>0)) { fprintf(stderr,"SC2 combat: missile %s has invalid speed %.3f\n",effect->id,effect->speed); return; }
        float distance=Vector2_distance(&source->s.origin2,&target->s.origin2);
        uint32_t travel=(uint32_t)(distance/effect->speed*1000.0f);
        (void)sc2_pending_add(view,source,target,impact,gi.GetTime()+travel,SC2_COMBAT_LAUNCH_MISSILE,false,NULL,0,0);
    }
}
void SC2_WeaponFire(edict_t *source,edict_t *target,cstring_t weapon_link) {
    sc2WeaponCombatView_t view;
    if (!source || !target || !SC2_MapWeaponCombat(weapon_link,&view)) return;
    sc2_effect_run_id(source,target,&view,view.weapon.effect,0);
}
bool SC2_WeaponCanTarget(edict_t const *source,edict_t const *target,sc2WeaponCombatView_t const *view) {
    if (!source || !target || !view || !view->effects) return false;
    if (!sc2_primary_filter_matches(source,target,view->weapon.target_required,view->weapon.target_excluded)) return false;
    return sc2_effect_targetable(view,sc2_effect(view,view->weapon.effect),source,target,0);
}
static bool sc2_effect_targetable(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                  edict_t const *source,edict_t const *target,uint32_t depth) {
    if (!effect || depth>=SC2_COMBAT_DEPTH || SC2_UnitHidden(&target->unit) || !SC2_UnitAlive(&target->unit) ||
        !sc2_primary_filter_matches(source,source,effect->source_required,effect->source_excluded) ||
        !sc2_primary_filter_matches(source,target,effect->primary_required,effect->primary_excluded)) return false;
    if (effect->kind==SC2_COMBAT_DAMAGE)
        return sc2_damage_radius_matches(&effect->damage,target->unit.radius);
    if (effect->radius_test_count) {
        sc2DamageEffect_t tests={.validator_count=effect->radius_test_count};
        memcpy(tests.validators,effect->radius_tests,effect->radius_test_count*sizeof(tests.validators[0]));
        if (!sc2_damage_radius_matches(&tests,target->unit.radius)) return false;
    }
    for (uint32_t i=0;i<effect->link_count;i++) {
        uint8_t role=effect->links[i].role;
        bool relevant=(effect->kind==SC2_COMBAT_SET && role==SC2_COMBAT_LINK_CHILD) ||
            (effect->kind==SC2_COMBAT_PERSISTENT && (role==SC2_COMBAT_LINK_INITIAL || role==SC2_COMBAT_LINK_PERIODIC)) ||
            (effect->kind==SC2_COMBAT_LAUNCH_MISSILE && role==SC2_COMBAT_LINK_IMPACT);
        if (relevant && sc2_effect_targetable(view,sc2_effect(view,effect->links[i].id),source,target,depth+1)) return true;
    }
    return false;
}
void SC2_CombatTick(void) {
    if (!sc2_pending_count) return;
    uint32_t now=gi.GetTime();
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) {
        sc2PendingCombat_t *p=&sc2_pending_combat[i];
        if (!p->kind || (int32_t)(now-p->next)<0) continue;
        if (p->source>=globals.num_edicts || p->target>=globals.num_edicts) { p->kind=0; sc2_pending_count--; continue; }
        edict_t *source=&globals.edicts[p->source],*target=&globals.edicts[p->target];
        sc2WeaponCombatView_t view={.effects=p->effects,.effect_count=p->effect_count};
        sc2CombatEffect_t const *effect=sc2_effect(&view,p->effect_id);
        if (!source->inuse || !target->inuse || source->combat_identity!=p->source_identity ||
            target->combat_identity!=p->target_identity || !SC2_UnitAlive(&target->unit) || SC2_UnitHidden(&target->unit)) { p->kind=0; sc2_pending_count--; continue; }
        if (p->cancel_on_retarget && (!SC2_UnitAlive(&source->unit) || source->order.kind==SC2_ORDER_NONE ||
            source->order.kind==SC2_ORDER_STOP || source->order.kind==SC2_ORDER_MOVE || source->order.target!=p->order_target)) {
            p->kind=0; sc2_pending_count--; continue;
        }
        uint32_t catchup=0;
        while (p->kind && (int32_t)(now-p->next)>=0 && catchup++<64) {
            if (effect) sc2_effect_run(source,target,&view,effect,0);
            if (p->kind==SC2_COMBAT_PERSISTENT && p->period_count && p->period_index+1<p->period_count) {
                sc2CombatEffect_t const *persistent=sc2_effect(&view,p->period_parent);
                if (!persistent || persistent->kind!=SC2_COMBAT_PERSISTENT) {
                    fprintf(stderr,"SC2 combat: persistent parent '%s' missing during repeat\n",p->period_parent);
                    p->kind=0; sc2_pending_count--; break;
                }
                uint32_t next_index=p->period_index+1;
                sc2CombatEffectLink_t const *next_link=sc2_periodic_link(persistent,next_index,NULL);
                if (!next_link) {
                    fprintf(stderr,"SC2 combat: %s has no periodic effect at index %u\n",persistent->id,next_index);
                    p->kind=0; sc2_pending_count--; break;
                }
                p->period_index=next_index;
                snprintf(p->effect_id,sizeof(p->effect_id),"%s",next_link->id);
                float interval=sc2_period_interval(persistent,next_index,next_link);
                p->next+=(uint32_t)(MAX(0.0f,interval)*1000.0f);
                continue;
            }
            p->kind=0; sc2_pending_count--;
        }
    }
}

static bool sc2_damage_radius_matches(sc2DamageEffect_t const *effect, float radius) {
    for (int i=0;i<effect->validator_count;i++) {
        sc2RadiusTest_t const *v=&effect->validators[i];
        bool match=false;
        switch (v->compare) {
        case SC2_COMPARE_LT: match=radius<v->value; break;
        case SC2_COMPARE_LE: match=radius<=v->value; break;
        case SC2_COMPARE_EQ: match=radius==v->value; break;
        case SC2_COMPARE_NE: match=radius!=v->value; break;
        case SC2_COMPARE_GE: match=radius>=v->value; break;
        case SC2_COMPARE_GT: match=radius>v->value; break;
        }
        if (!match) return false;
    }
    return true;
}
static bool sc2_damage_filter_matches(edict_t const *source, edict_t const *victim, sc2DamageEffect_t const *effect) {
    uint64_t flags=victim->unit.target_flags;
    if (source==victim) flags|=1ull;
    uint32_t player=source->s.player,other=victim->s.player;
    if (player==other) flags|=(1ull<<1)|(1ull<<2);
    else if (!other) flags|=1ull<<3;
    else if (player<32 && other<32 && (sc2_players[player].alliances[other]&1u)) flags|=1ull<<2;
    else flags|=1ull<<4;
    flags&=~((1ull<<5)|(1ull<<6)); flags|=1ull<<(victim->move.flying ? 5 : 6);
    flags&=~((1ull<<SC2_TARGET_VISIBLE)|(1ull<<SC2_TARGET_HIDDEN));
    if (victim->unit.states&(1u<<6)) flags|=1ull<<SC2_TARGET_STASIS;
    if (!SC2_UnitAlive(&victim->unit)) flags|=1ull<<SC2_TARGET_DEAD;
    if (SC2_UnitHidden(&victim->unit)) flags|=1ull<<SC2_TARGET_HIDDEN;
    else flags|=1ull<<SC2_TARGET_VISIBLE;
    if (victim->unit.states&(1u<<SC2_UNIT_INVULNERABLE)) flags|=1ull<<SC2_TARGET_INVULNERABLE;
    return (flags&effect->required)==effect->required && !(flags&effect->excluded);
}
static bool sc2_primary_filter_matches(edict_t const *source,edict_t const *victim,
                                       uint64_t required,uint64_t excluded) {
    sc2DamageEffect_t filter={.required=required,.excluded=excluded};
    return sc2_damage_filter_matches(source,victim,&filter);
}
static void sc2_damage_unit(edict_t *source, edict_t *victim, float amount) {
    if (!victim->inuse || !victim->unit.initialized || !SC2_UnitAlive(&victim->unit) || amount<=0 ||
        (victim->unit.states&(1u<<SC2_UNIT_INVULNERABLE))) return;
    sc2UnitPresentation_t presentation;
    bool has_catalog=SC2_MapUnitPresentation(victim->unit.type,&presentation);
    float armor=has_catalog ? presentation.armor : 0;
    float shield_armor=has_catalog ? presentation.shield_armor : 0;
    float shield_old=victim->unit.vitals[2].value,shield_damage=0,life_damage=0;
    if (shield_old>0) {
        float shield_hit=MAX(0.5f,amount-shield_armor);
        shield_damage=MIN(shield_old,shield_hit);
        SC2_UnitSetProperty(&victim->unit,8,shield_old-shield_damage);
        float overflow=MAX(0,shield_hit-shield_old);
        if (overflow>0) life_damage=MAX(0.5f,overflow-armor);
    } else {
        life_damage=MAX(0.5f,amount-armor);
    }
    float life_old=victim->unit.vitals[0].value;
    float life_applied=MIN(life_old,life_damage);
    if (life_applied>0) SC2_UnitSetProperty(&victim->unit,0,life_old-life_applied);
    bool died=!SC2_UnitAlive(&victim->unit);
    SC2_UpdateUnit(victim);
    if (died) source->unit.kills++;
    galaxy_combat_damage(sc2_level.vm,source,victim,shield_damage+life_applied,
                         shield_damage>0,life_applied>0,died);
}
void SC2_WeaponDamage(edict_t *unit, edict_t *target, sc2WeaponPresentation_t const *weapon) {
    /* Capture impact geometry before death/property events can change the target. */
    vec2_t center=target->s.origin2;
    float radius=target->unit.radius;
    for (int i=0;i<weapon->effect_count;i++) {
        sc2DamageEffect_t const *effect=&weapon->effects[i];
        if (!sc2_damage_radius_matches(effect,radius)) continue;
        /* SearchFilters apply to secondary area victims. Primary ValidatorArray
         * conditions are distinct catalog data and are checked by dispatch. */
        sc2_damage_unit(unit,target,effect->amount);
        if (!effect->area_count) continue;
        for (uint32_t j=globals.max_clients;j<globals.num_edicts;j++) {
            edict_t *victim=&globals.edicts[j];
            /* The explicit impact already damages the primary target once. */
            if (victim==target || !victim->inuse || !victim->unit.initialized || !SC2_UnitAlive(&victim->unit) ||
                !sc2_damage_filter_matches(unit,victim,effect)) continue;
            float distance=Vector2_distance(&center,&victim->s.origin2);
            if (effect->offset_by_radius) distance=MAX(0,distance-victim->unit.radius);
            float fraction=0,band_radius=INFINITY;
            for (int a=0;a<effect->area_count;a++) if (distance<=effect->areas[a].radius && effect->areas[a].radius<band_radius) {
                band_radius=effect->areas[a].radius; fraction=effect->areas[a].fraction;
            }
            sc2_damage_unit(unit,victim,effect->amount*fraction);
        }
    }
}
