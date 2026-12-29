/* Attack owns effect execution; the catalog supplies data, never client-side rules. */
#include "../g_sc2_local.h"
#include "../hud/hud.h"
#include "s_magazine.h"

#define SC2_COMBAT_PENDING 256
#define SC2_COMBAT_DEPTH 16
#define SC2_COMBAT_CREATE_COUNT 64
enum { SC2_PENDING_PERIODIC=1, SC2_PENDING_IMPACT, SC2_PENDING_EXPIRE,
       SC2_PENDING_EFFECT, SC2_PENDING_MISSILE_LIFETIME };
typedef struct {
    sc2CombatEffect_t const *effects;
    uint32_t effect_count;
    uint32_t source, target, outer_target, next, order_target;
    uint32_t source_identity, target_identity, outer_identity;
    uint32_t projectile, projectile_identity, launch_time;
    vec2_t launch_origin;
    float launch_z, target_z, gravity;
    uint8_t mover_driver;
    uint32_t period_index, period_count;
    uint8_t kind;
    bool cancel_on_retarget;
    char effect_id[64], period_parent[64], finish_effect[64];
} sc2PendingCombat_t;
static sc2PendingCombat_t sc2_pending_combat[SC2_COMBAT_PENDING];
static uint32_t sc2_next_combat_identity=1;
static uint32_t sc2_pending_count;
#ifdef BZ_TESTS
static sc2CombatImpactObservation_t sc2_test_last_impact;
static uint32_t sc2_test_launch_count;
#endif
static bool sc2_depth_warning;
#define SC2_FILTER_OVERLAY_DEPTH 64
typedef struct { edict_t const *unit; uint8_t behavior_index; } sc2FilterOverlay_t;
typedef struct { sc2FilterOverlay_t active[SC2_FILTER_OVERLAY_DEPTH]; uint32_t depth; } sc2FilterContext_t;
#define SC2_BEHAVIOR_SCHEDULERS 512
typedef struct { uint32_t source, identity, next, started; bool active; char behavior[64]; } sc2BehaviorScheduler_t;
static sc2BehaviorScheduler_t sc2_behavior_schedulers[SC2_BEHAVIOR_SCHEDULERS];
#define SC2_COMBAT_MARKERS 512
typedef struct { uint32_t unit, identity, count, match_flags; bool active; char link[64]; } sc2CombatMarker_t;
static sc2CombatMarker_t sc2_combat_markers[SC2_COMBAT_MARKERS];

static uint32_t sc2_identity(edict_t *ent) {
    if (!ent->combat_identity) {
        ent->combat_identity=sc2_next_combat_identity++;
        if (!sc2_next_combat_identity) sc2_next_combat_identity=1;
    }
    return ent->combat_identity;
}

static void sc2_projectile_remove(edict_t *missile);
void SC2_CombatReset(void) {
    if (globals.edicts) for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) {
        sc2PendingCombat_t *pending=&sc2_pending_combat[i];
        if (pending->kind && pending->projectile<globals.num_edicts && pending->projectile)
            sc2_projectile_remove(&globals.edicts[pending->projectile]);
    }
    memset(sc2_pending_combat,0,sizeof(sc2_pending_combat));
    memset(sc2_behavior_schedulers,0,sizeof(sc2_behavior_schedulers));
    memset(sc2_combat_markers,0,sizeof(sc2_combat_markers));
    sc2_pending_count=0;
#ifdef BZ_TESTS
    sc2_test_last_impact=(sc2CombatImpactObservation_t){0};
    sc2_test_launch_count=0;
#endif
    sc2_depth_warning=false;
}
static uint32_t sc2_marker_count(edict_t const *unit,cstring_t link) {
    uint32_t count=0;
    for (uint32_t i=0;i<SC2_COMBAT_MARKERS;i++) {
        sc2CombatMarker_t *marker=&sc2_combat_markers[i];
        if (!marker->active) continue;
        if (marker->unit>=globals.num_edicts || !globals.edicts[marker->unit].inuse ||
            globals.edicts[marker->unit].combat_identity!=marker->identity) { marker->active=false; continue; }
        if (marker->unit==unit->s.number && marker->identity==unit->combat_identity &&
            (!link || !*link || !strcmp(marker->link,link))) count+=marker->count;
    }
    return count;
}
static void sc2_marker_add(edict_t *unit,cstring_t link,uint32_t match_flags) {
    if (!unit || !unit->inuse || !link || !*link) return;
    int32_t free_slot=-1;
    for (uint32_t i=0;i<SC2_COMBAT_MARKERS;i++) {
        sc2CombatMarker_t *marker=&sc2_combat_markers[i];
        if (marker->active && (marker->unit>=globals.num_edicts || !globals.edicts[marker->unit].inuse ||
            globals.edicts[marker->unit].combat_identity!=marker->identity)) marker->active=false;
        if (!marker->active) { if (free_slot<0) free_slot=(int32_t)i; continue; }
        if (marker->unit==unit->s.number && marker->identity==unit->combat_identity &&
            marker->match_flags==match_flags && !strcmp(marker->link,link)) {
            if (marker->count<UINT32_MAX) marker->count++;
            return;
        }
    }
    if (free_slot<0) { fprintf(stderr,"SC2 combat: marker capacity %u exhausted\n",SC2_COMBAT_MARKERS); return; }
    sc2CombatMarker_t *marker=&sc2_combat_markers[free_slot];
    *marker=(sc2CombatMarker_t){.unit=unit->s.number,.identity=sc2_identity(unit),.count=1,
        .match_flags=match_flags,.active=true};
    snprintf(marker->link,sizeof(marker->link),"%s",link);
}
uint32_t SC2_CombatProjectileCount(void) {
    uint32_t count=0;
    if (!globals.edicts) return 0;
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t const *ent=&globals.edicts[i];
        if (ent->inuse && ent->unit.initialized && (ent->unit.target_flags&(1ull<<SC2_TARGET_MISSILE))) count++;
    }
    return count;
}
#ifdef BZ_TESTS
uint32_t SC2_CombatTestImpactCount(void) { return sc2_test_last_impact.count; }
bool SC2_CombatTestLastImpact(sc2CombatImpactObservation_t *out) {
    if (!out || !sc2_test_last_impact.count) return false;
    *out=sc2_test_last_impact; return true;
}
uint32_t SC2_CombatTestLaunchCount(void) { return sc2_test_launch_count; }
uint32_t SC2_CombatTestProjectileCount(void) {
    uint32_t count=0;
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) if (sc2_pending_combat[i].kind && sc2_pending_combat[i].projectile) count++;
    return count;
}
bool SC2_CombatTestProjectileAt(uint32_t index,sc2CombatProjectileObservation_t *out) {
    if (!out) return false;
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) {
        sc2PendingCombat_t const *pending=&sc2_pending_combat[i];
        if (!pending->kind || !pending->projectile) continue;
        if (index--) continue;
        if (pending->projectile>=globals.num_edicts) return false;
        edict_t const *projectile=&globals.edicts[pending->projectile];
        *out=(sc2CombatProjectileObservation_t){.projectile=pending->projectile,.source=pending->source,
            .target=pending->target,.launch=pending->launch_time,.due=pending->next};
        snprintf(out->ammo_unit,sizeof(out->ammo_unit),"%s",projectile->unit.type);
        return true;
    }
    return false;
}
#endif

static sc2CombatEffect_t const *sc2_effect(sc2WeaponCombatView_t const *view,cstring_t id) {
    if (!id || !*id) return NULL;
    for (uint32_t i=0;i<view->effect_count;i++) if (!strcmp(view->effects[i].id,id)) return &view->effects[i];
    return NULL;
}
static bool sc2_primary_filter_matches(edict_t const *source,edict_t const *victim,
                                       uint64_t required,uint64_t excluded);
static bool sc2_primary_filter_matches_context(edict_t const *source,edict_t const *victim,
                                               uint64_t required,uint64_t excluded,sc2FilterContext_t *context);
static bool sc2_predicate_matches_context(sc2CombatPredicate_t const *predicate,edict_t const *source,
                                          edict_t const *target,sc2FilterContext_t *context);
static bool sc2_damage_filter_matches(edict_t const *source,edict_t const *victim,
                                      sc2DamageEffect_t const *effect);
static bool sc2_damage_radius_matches(sc2DamageEffect_t const *effect,float radius);
static bool sc2_requirement_list_allows(edict_t const *unit,char const requirements[][64],uint32_t count);
static bool sc2_behavior_valid(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime);
static bool sc2_predicate_matches_graph(sc2CombatPredicate_t const *predicates,uint8_t count,int32_t index,
                                        edict_t const *source,edict_t const *target,sc2FilterContext_t *context,uint32_t depth);
static bool sc2_effect_targetable(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                  edict_t const *source,edict_t const *target,uint32_t depth);
static float sc2_projectile_lifetime(cstring_t ammo) {
    char links[SC2_UNIT_BEHAVIORS][SC2_LINK_LEN]={{0}};
    uint32_t count=SC2_MapUnitLinks(ammo,SC2_LINK_BEHAVIOR,links,SC2_UNIT_BEHAVIORS);
    float lifetime=0.0f;
    for (uint32_t i=0;i<MIN(count,(uint32_t)SC2_UNIT_BEHAVIORS);i++) {
        sc2UnitBehaviorRuntime_t const *behavior=SC2_MapBehaviorRuntime(links[i]);
        if (behavior && behavior->duration>lifetime) lifetime=behavior->duration;
    }
    return lifetime;
}
static sc2CombatMoverChoice_t const *sc2_launch_mover(sc2CombatEffect_t const *effect,float distance) {
    sc2CombatMoverChoice_t const *fallback=NULL;
    for (uint32_t i=0;i<effect->mover_count;i++) {
        sc2CombatMoverChoice_t const *choice=&effect->movers[i];
        if (!choice->link[0]) continue;
        if (choice->if_range_lte_present) {
            if (distance<=choice->if_range_lte) return choice;
        } else if (!fallback) fallback=choice;
    }
    return fallback;
}
static int32_t sc2_launch_projectile_entity_mode(sc2CombatEffect_t const *effect) {
    sc2MapObject_t object;
    if (effect->ammo_unit[0] && SC2_MapResolveUnit(effect->ammo_unit,&object)) return 1;
    bool has_impact=false,has_finish=false;
    for (uint32_t i=0;i<effect->link_count;i++) {
        has_impact|=effect->links[i].role==SC2_COMBAT_LINK_IMPACT && effect->links[i].id[0];
        has_finish|=effect->links[i].role==SC2_COMBAT_LINK_FINAL && effect->links[i].id[0];
    }
    if (effect->ammo_unit_generated && effect->validate_weapon_present && !effect->validate_weapon &&
        effect->mover_count && (has_impact || has_finish)) return 0;
    fprintf(stderr,"SC2 combat: missile %s has unresolved authored AmmoUnit '%s' or no authored no-weapon mover path\n",
            effect->id,effect->ammo_unit);
    return -1;
}
static edict_t *sc2_projectile_spawn(edict_t const *source,cstring_t ammo) {
    sc2MapObject_t object;
    if (!ammo || !*ammo || !SC2_MapResolveUnit(ammo,&object)) {
        fprintf(stderr,"SC2 combat: missile AmmoUnit '%s' did not resolve\n",ammo ? ammo : ""); return NULL;
    }
    uint32_t number=MAX(1u,globals.max_clients);
    while (number<globals.max_edicts && (globals.edicts[number].inuse || globals.edicts[number].client)) number++;
    if (number>=globals.max_edicts) { fprintf(stderr,"SC2 combat: no edict for missile '%s'\n",ammo); return NULL; }
    edict_t *missile=&globals.edicts[number];
    *missile=(edict_t){.inuse=true,.s={.number=number,.player=source->s.player,.model=1,
              .origin={source->s.origin2.x,source->s.origin2.y,source->s.origin.z},.scale=1}};
    missile->s.origin2=source->s.origin2;
    SC2_UnitInit(missile,&object);
    missile->s.radius=SC2_ObjectRadius(&object);
    missile->collision=SC2_ObjectCollisionRadius(&object,missile->s.radius);
    missile->move.flying=true;
    missile->unit.target_flags|=1ull<<SC2_TARGET_MISSILE;
    if (globals.num_edicts<=number) globals.num_edicts=number+1;
    sc2_identity(missile);
    if (gi.LinkEntity) gi.LinkEntity(missile);
    return missile;
}
static void sc2_projectile_remove(edict_t *missile) {
    if (!missile || !missile->inuse) return;
    if (gi.UnlinkEntity) gi.UnlinkEntity(missile);
    missile->inuse=false; missile->unit.initialized=false;
}
static void sc2_projectile_track(edict_t *missile,sc2PendingCombat_t const *pending,
                                 edict_t const *target,uint32_t now) {
    uint32_t duration=pending->next-pending->launch_time;
    float fraction=duration ? (float)(now-pending->launch_time)/(float)duration : 1.0f;
    fraction=MAX(0.0f,MIN(1.0f,fraction));
    missile->s.origin2=(vec2_t){pending->launch_origin.x+(target->s.origin2.x-pending->launch_origin.x)*fraction,
                               pending->launch_origin.y+(target->s.origin2.y-pending->launch_origin.y)*fraction};
    missile->s.origin.x=missile->s.origin2.x; missile->s.origin.y=missile->s.origin2.y;
    if (pending->mover_driver==SC2_COMBAT_MOVER_BALLISTIC && pending->gravity>0.0f) {
        float seconds=(float)duration/1000.0f;
        missile->s.origin.z=pending->launch_z+(target->s.origin.z-pending->launch_z)*fraction+
            0.5f*pending->gravity*seconds*seconds*fraction*(1.0f-fraction);
    } else missile->s.origin.z=pending->launch_z+(target->s.origin.z-pending->launch_z)*fraction;
    if (gi.LinkEntity) gi.LinkEntity(missile);
}
static edict_t *sc2_behavior_subject(edict_t *source,edict_t *target,uint8_t scope) {
    return scope==SC2_COMBAT_SCOPE_SOURCE ? source : target;
}
static void sc2_effect_behavior_apply(edict_t *unit,cstring_t link) {
    if (!unit || !unit->unit.initialized || !link || !*link) return;
    sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(link);
    if (!runtime || !sc2_behavior_valid(unit,runtime)) return;
    int32_t found=-1;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++) if (!strcmp(unit->unit.behaviors[i].link,link)) { found=(int32_t)i; break; }
    if (found>=0) {
        if (unit->unit.behaviors[found].count<INT32_MAX) unit->unit.behaviors[found].count++;
    } else if (unit->unit.behavior_n<SC2_UNIT_BEHAVIORS) {
        sc2UnitBehavior_t *behavior=&unit->unit.behaviors[unit->unit.behavior_n++];
        memset(behavior,0,sizeof(*behavior)); snprintf(behavior->link,sizeof(behavior->link),"%s",link); behavior->count=1;
    } else fprintf(stderr,"SC2 combat: behavior capacity exhausted for unit %u\n",unit->s.number);
    if (runtime->duration>0.0f) {
        for (uint32_t i=0;i<unit->unit.behavior_n;i++) if (!strcmp(unit->unit.behaviors[i].link,link))
            unit->unit.behaviors[i].duration=MAX(unit->unit.behaviors[i].duration,runtime->duration);
    }
}
static void sc2_effect_behavior_remove(edict_t *unit,cstring_t link) {
    if (!unit || !unit->unit.initialized || !link || !*link) return;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++) if (!strcmp(unit->unit.behaviors[i].link,link)) {
        if (--unit->unit.behaviors[i].count<=0) {
            memmove(&unit->unit.behaviors[i],&unit->unit.behaviors[i+1],
                    (unit->unit.behavior_n-i-1)*sizeof(unit->unit.behaviors[0]));
            unit->unit.behavior_n--;
        }
        return;
    }
}
bool SC2_CombatBehaviorSet(edict_t *unit,cstring_t behavior_id,bool enabled) {
    if (!unit || !unit->inuse || !unit->unit.initialized || !behavior_id || !*behavior_id) return false;
    sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(behavior_id);
    if (!runtime) return false;
    int32_t before=0;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++) if (!strcmp(unit->unit.behaviors[i].link,behavior_id)) before=unit->unit.behaviors[i].count;
    if (enabled) sc2_effect_behavior_apply(unit,behavior_id);
    else if (before>0) sc2_effect_behavior_remove(unit,behavior_id);
    int32_t after=0;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++) if (!strcmp(unit->unit.behaviors[i].link,behavior_id)) after=unit->unit.behaviors[i].count;
    return enabled ? after>0 : after<before || after==0;
}
bool SC2_CombatBehaviorCanApply(edict_t const *unit,cstring_t behavior_id) {
    if (!unit || !unit->inuse || !unit->unit.initialized || !behavior_id || !*behavior_id) return false;
    sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(behavior_id);
    return runtime && sc2_behavior_valid(unit,runtime);
}
static int32_t sc2_vital_property(cstring_t name) {
    static struct { cstring_t name; int32_t property; } const props[]={{"Life",0},{"Energy",4},{"Shields",8}};
    FOR_LOOP(i,SC2_ARRAY_LEN(props)) if (!strcmp(name,props[i].name)) return props[i].property;
    return -1;
}
static void sc2_effect_modify_unit(edict_t *source,edict_t *target,sc2CombatEffect_t const *effect) {
    edict_t *unit=sc2_behavior_subject(source,target,effect->behavior_scope);
    if (!unit || !unit->inuse || !unit->unit.initialized) return;
    if (effect->marker_link[0]) sc2_marker_add(unit,effect->marker_link,effect->marker_match_flags);
    if (effect->modify_flags&SC2_COMBAT_MODIFY_HIDE) {
        unit->unit.states|=1u<<SC2_UNIT_HIDDEN;
        SC2_UnitChanged(unit);
    }
    if (effect->vital_change_present) {
        int32_t property=sc2_vital_property(effect->vital);
        if (property<0) fprintf(stderr,"SC2 combat: ModifyUnit %s has unknown vital '%s'\n",effect->id,effect->vital);
        else {
            SC2_UnitSetProperty(&unit->unit,property,SC2_UnitProperty(&unit->unit,property)+effect->vital_change);
            SC2_UnitChanged(unit);
        }
    }
    if ((effect->modify_flags&SC2_COMBAT_MODIFY_NULLIFY_MISSILE) &&
        (unit->unit.target_flags&(1ull<<SC2_TARGET_MISSILE)) && SC2_UnitAlive(&unit->unit)) {
        SC2_UnitSetProperty(&unit->unit,0,0);
        SC2_UnitChanged(unit);
    }
}
static void sc2_effect_run_id(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                              edict_t *outer_target,cstring_t id,uint32_t depth,uint32_t due_time);
static void sc2_effect_create_unit(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                                   edict_t *outer_target,sc2CombatEffect_t const *effect,
                                   uint32_t depth,uint32_t due_time) {
    if (!effect->spawn_unit[0]) { fprintf(stderr,"SC2 combat: CreateUnit %s has no SpawnUnit\n",effect->id); return; }
    uint32_t count=effect->spawn_count ? effect->spawn_count : 1;
    if (count>SC2_COMBAT_CREATE_COUNT) { fprintf(stderr,"SC2 combat: CreateUnit %s SpawnCount %u exceeds runtime bound\n",effect->id,count); return; }
    sc2MapObject_t spawned_object;
    if (!SC2_MapResolveUnit(effect->spawn_unit,&spawned_object)) {
        fprintf(stderr,"SC2 combat: CreateUnit %s cannot resolve SpawnUnit '%s'\n",effect->id,effect->spawn_unit); return;
    }
    bool source_location=effect->which_location==SC2_COMBAT_LOCATION_SOURCE_UNIT ||
        effect->which_location==SC2_COMBAT_LOCATION_CASTER_UNIT ||
        effect->which_location==SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT ||
        effect->which_location==SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT ||
        effect->which_location==SC2_COMBAT_LOCATION_SOURCE_POINT ||
        effect->which_location==SC2_COMBAT_LOCATION_CASTER_POINT;
    edict_t *anchor=source_location ? source : target;
    float dx=target->s.origin2.x-source->s.origin2.x,dy=target->s.origin2.y-source->s.origin2.y;
    float length=sqrtf(dx*dx+dy*dy);
    if (length>0.0001f) { dx/=length; dy/=length; } else { dx=cosf(source->s.angle); dy=sinf(source->s.angle); }
    float facing=(effect->create_flags&SC2_COMBAT_CREATE_SET_FACING) ? atan2f(dy,dx) : anchor->s.angle;
    float spawn_distance=effect->spawn_range;
    if (effect->create_flags&SC2_COMBAT_CREATE_OFFSET_BY_RADIUS)
        spawn_distance+=anchor->unit.radius+SC2_ObjectRadius(&spawned_object);
    bool provide_food=(effect->create_flags&SC2_COMBAT_CREATE_PROVIDE_FOOD)!=0;
    for (uint32_t i=0;i<count;i++) {
        float angle=atan2f(dy,dx)+(count>1 ? (float)(2.0*M_PI*i/count) : 0.0f);
        float x=anchor->s.origin2.x+cosf(angle)*spawn_distance;
        float y=anchor->s.origin2.y+sinf(angle)*spawn_distance;
        edict_t *created=SC2_ProductionCreateUnit(effect->spawn_unit,(int)source->s.player,x,y,facing,0.0f,provide_food);
        if (!created) { fprintf(stderr,"SC2 combat: CreateUnit %s failed to create '%s'\n",effect->id,effect->spawn_unit); return; }
        if (effect->create_flags&SC2_COMBAT_CREATE_TECH_COMPLETE) created->construction_complete=true;
        for (uint32_t j=0;j<effect->link_count;j++) if (effect->links[j].role==SC2_COMBAT_LINK_SPAWN_EFFECT)
            sc2_effect_run_id(created,target,view,outer_target,effect->links[j].id,depth+1,due_time);
    }
}
static void sc2_effect_run(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                          edict_t *outer_target,sc2CombatEffect_t const *effect,
                          uint32_t depth,uint32_t due_time);
static void sc2_effect_run_id(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                              edict_t *outer_target,cstring_t id,uint32_t depth,uint32_t due_time) {
    if (depth>=SC2_COMBAT_DEPTH) {
        if (!sc2_depth_warning) { fprintf(stderr,"SC2 combat: effect graph exceeded depth %u\n",SC2_COMBAT_DEPTH); sc2_depth_warning=true; }
        return;
    }
    sc2CombatEffect_t const *effect=sc2_effect(view,id);
    if (!effect) { fprintf(stderr,"SC2 combat: unresolved runtime effect '%s'\n",id ? id : ""); return; }
    sc2_effect_run(source,target,view,outer_target,effect,depth,due_time);
}
static int32_t sc2_pending_add(sc2WeaponCombatView_t const *view,edict_t *source,edict_t *target,edict_t *outer_target,
                               cstring_t effect_id,uint32_t next,uint8_t kind,bool cancel_on_retarget,
                               cstring_t period_parent,uint32_t period_index,uint32_t period_count) {
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) if (!sc2_pending_combat[i].kind) {
        sc2_pending_combat[i]=(sc2PendingCombat_t){.effects=view->effects,.effect_count=view->effect_count,.source=source->s.number,.target=target->s.number,
            .outer_target=outer_target->s.number,.source_identity=sc2_identity(source),.target_identity=sc2_identity(target),
            .outer_identity=sc2_identity(outer_target),.next=next,.kind=kind,
            .order_target=source->order.target,
            .cancel_on_retarget=cancel_on_retarget};
        snprintf(sc2_pending_combat[i].effect_id,sizeof(sc2_pending_combat[i].effect_id),"%s",effect_id);
        if (period_parent) snprintf(sc2_pending_combat[i].period_parent,sizeof(sc2_pending_combat[i].period_parent),"%s",period_parent);
        sc2_pending_combat[i].period_index=period_index;
        sc2_pending_combat[i].period_count=period_count;
        sc2_pending_count++;
        return (int32_t)i;
    }
    fprintf(stderr,"SC2 combat: pending effect capacity %u exhausted\n",SC2_COMBAT_PENDING);
    return -1;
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
static bool sc2_persistent_periodic_allowed(sc2CombatEffect_t const *effect,edict_t const *source,edict_t const *target) {
    if (!effect->periodic_validator[0]) return true;
    if (!effect->periodic_validator_supported) {
        fprintf(stderr,"SC2 combat: persistent %s has unsupported periodic validator '%s'\n",effect->id,effect->periodic_validator);
        return false;
    }
    if (effect->periodic_predicate_index<0) return false;
    sc2FilterContext_t context={0};
    return sc2_predicate_matches_graph(effect->predicates,effect->predicate_count,
        effect->periodic_predicate_index,source,target,&context,0);
}
static bool sc2_predicate_matches_context(sc2CombatPredicate_t const *predicate,
                                          edict_t const *source,edict_t const *target,
                                          sc2FilterContext_t *context) {
    if (!predicate) return false;
    edict_t const *subject=predicate->scope==SC2_COMBAT_SCOPE_SOURCE ? source : target;
    if (predicate->kind==SC2_COMBAT_PREDICATE_FILTERS)
        return sc2_primary_filter_matches_context(source,subject,predicate->required,predicate->excluded,context);
    if (predicate->kind==SC2_COMBAT_PREDICATE_RADIUS) {
        sc2RadiusTest_t test={predicate->value,predicate->compare};
        sc2DamageEffect_t radius={.validators={test},.validator_count=1};
        return sc2_damage_radius_matches(&radius,subject->unit.radius);
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_UNIT_TYPE)
        return predicate->unit_type[0] && !strcmp(subject->unit.type,predicate->unit_type);
    if (predicate->kind==SC2_COMBAT_PREDICATE_PLAYER_REQUIREMENT) {
        sc2TechRequirementKind_t kind=SC2_MapTechRequirementCount(predicate->reference,SC2_TECH_REQ_USE) ?
            SC2_TECH_REQ_USE : SC2_TECH_REQ_SHOW;
        return SC2_MapTechRequirementCount(predicate->reference,kind) &&
            SC2_TechTreeRequirementAllows(subject->s.player,predicate->reference,kind);
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_BEHAVIOR_COUNT) {
        float count=0;
        for (uint32_t i=0;i<subject->unit.behavior_n;i++)
            if (!strcmp(subject->unit.behaviors[i].link,predicate->reference)) count+=subject->unit.behaviors[i].count;
        sc2DamageEffect_t test={.validator_count=1,.validators={{predicate->value,predicate->compare}}};
        return sc2_damage_radius_matches(&test,count);
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_MARKER_COUNT) {
        sc2DamageEffect_t test={.validator_count=1,.validators={{predicate->value,predicate->compare}}};
        return sc2_damage_radius_matches(&test,(float)sc2_marker_count(subject,predicate->reference));
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_VITAL) {
        static struct { cstring_t name; uint8_t index; } const vitals[]={{"Life",0},{"Energy",1},{"Shields",2}};
        FOR_LOOP(i,SC2_ARRAY_LEN(vitals)) if (!strcmp(predicate->reference,vitals[i].name)) {
            sc2DamageEffect_t test={.validator_count=1,.validators={{predicate->value,predicate->compare}}};
            return sc2_damage_radius_matches(&test,subject->unit.vitals[vitals[i].index].value);
        }
        return false;
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_LOCATION_RANGE) {
        sc2DamageEffect_t test={.validator_count=1,.validators={{predicate->value,predicate->compare}}};
        return sc2_damage_radius_matches(&test,Vector2_distance(&source->s.origin2,&target->s.origin2));
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_MISSILE_ACTIVE)
        return target->inuse && target->unit.initialized && SC2_UnitAlive(&target->unit) &&
            (target->unit.target_flags&(1ull<<SC2_TARGET_MISSILE))!=0;
    return false;
}
static bool sc2_predicate_matches_graph(sc2CombatPredicate_t const *predicates,uint8_t count,int32_t index,
                                        edict_t const *source,edict_t const *target,sc2FilterContext_t *context,uint32_t depth) {
    if (index<0 || index>=count || depth>=SC2_DAMAGE_EFFECTS) return false;
    sc2FilterContext_t own={0};
    if (!context) context=&own;
    sc2CombatPredicate_t const *predicate=&predicates[index];
    if (predicate->kind!=SC2_COMBAT_PREDICATE_COMBINE)
        return sc2_predicate_matches_context(predicate,source,target,context);
    if (!predicate->child_mask) return false;
    bool result=predicate->combine_op==SC2_COMBAT_PREDICATE_AND;
    FOR_LOOP(i,count) if (predicate->child_mask&(1u<<i)) {
        bool child=sc2_predicate_matches_graph(predicates,count,(int32_t)i,source,target,context,depth+1);
        if (predicate->combine_op==SC2_COMBAT_PREDICATE_AND) result&=child;
        else if (predicate->combine_op==SC2_COMBAT_PREDICATE_OR) result|=child;
        else if (predicate->combine_op==SC2_COMBAT_PREDICATE_NOT) result=!child;
        else return false;
    }
    return result;
}
static bool sc2_effect_predicate_matches(sc2CombatEffect_t const *effect,sc2CombatEffectLink_t const *link,
                                         edict_t const *source,edict_t const *target) {
    if (link->predicate_index<0 || link->predicate_index>=effect->predicate_count) return false;
    sc2FilterContext_t context={0};
    return sc2_predicate_matches_graph(effect->predicates,effect->predicate_count,link->predicate_index,source,target,&context,0);
}
static int32_t sc2_effect_switch_index(sc2CombatEffect_t const *effect,edict_t const *source,edict_t const *target) {
    for (uint32_t i=0;i<effect->link_count;i++) {
        sc2CombatEffectLink_t const *link=&effect->links[i];
        if (link->role==SC2_COMBAT_LINK_SWITCH_CASE && sc2_effect_predicate_matches(effect,link,source,target)) return (int32_t)i;
    }
    for (uint32_t i=0;i<effect->link_count;i++)
        if (effect->links[i].role==SC2_COMBAT_LINK_SWITCH_DEFAULT) return (int32_t)i;
    return -1;
}
static bool sc2_enum_area_match(sc2CombatEffect_t const *effect,sc2CombatEffectLink_t const *area,
                                edict_t const *source,edict_t const *center_unit,vec2_t center,edict_t const *outer_target,
                                edict_t const *candidate) {
    if (!candidate->inuse || !candidate->unit.initialized || !SC2_UnitAlive(&candidate->unit)) return false;
    if ((effect->search_flags&SC2_COMBAT_SEARCH_EXCLUDE_CENTER) && candidate==center_unit) return false;
    if ((effect->search_flags&SC2_COMBAT_SEARCH_EXCLUDE_OUTER_TARGET) && candidate==outer_target) return false;
    sc2DamageEffect_t search={.required=effect->search_required,.excluded=effect->search_excluded};
    if (!sc2_damage_filter_matches(source,candidate,&search)) return false;
    float distance=Vector2_distance(&center,&candidate->s.origin2);
    if (effect->search_flags&SC2_COMBAT_SEARCH_OFFSET_BY_UNIT_RADIUS) distance=MAX(0.0f,distance-candidate->unit.radius);
    float radius=area->radius+((effect->search_flags&SC2_COMBAT_SEARCH_EXTEND_BY_UNIT_RADIUS) ? candidate->unit.radius : 0.0f);
    if (area->arc>0.0f && area->arc<360.0f) {
        float axis=atan2f(center_unit->s.origin2.y-source->s.origin2.y,center_unit->s.origin2.x-source->s.origin2.x);
        float heading=atan2f(candidate->s.origin2.y-center.y,candidate->s.origin2.x-center.x);
        float delta=fabsf(remainderf(heading-axis,(float)(2.0*M_PI)));
        if (delta>(area->arc*(float)M_PI/360.0f)) return false;
    }
    return distance<=radius;
}
static bool sc2_enum_area_targetable(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                     edict_t const *source,edict_t const *center,uint32_t depth) {
    (void)source; (void)center; (void)depth;
    for (uint32_t j=0;j<effect->link_count;j++) {
        sc2CombatEffectLink_t const *area=&effect->links[j];
        if (area->role==SC2_COMBAT_LINK_AREA && sc2_effect(view,area->id)) return true;
    }
    return false;
}
static void sc2_effect_run(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                          edict_t *outer_target,sc2CombatEffect_t const *effect,
                          uint32_t depth,uint32_t due_time) {
    if (!effect || depth>=SC2_COMBAT_DEPTH || !source->inuse || !target->inuse) return;
    bool target_alive=SC2_UnitAlive(&target->unit);
    bool source_only=(effect->kind==SC2_COMBAT_DAMAGE && effect->damage.kill &&
        (effect->impact_location==SC2_COMBAT_LOCATION_SOURCE_UNIT || effect->impact_location==SC2_COMBAT_LOCATION_CASTER_UNIT ||
         effect->impact_location==SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT || effect->impact_location==SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT)) ||
        ((effect->kind==SC2_COMBAT_APPLY_BEHAVIOR || effect->kind==SC2_COMBAT_REMOVE_BEHAVIOR) &&
         effect->behavior_scope==SC2_COMBAT_SCOPE_SOURCE);
    if (!target_alive && effect->kind!=SC2_COMBAT_SET && !source_only) return;
    if (!effect->effect_predicate_supported ||
        (effect->effect_predicate_weapon_filters && !sc2_primary_filter_matches(source,target,
            view->weapon.target_required,view->weapon.target_excluded)) ||
        (effect->effect_predicate_index>=0 &&
        !sc2_predicate_matches_graph(effect->predicates,effect->predicate_count,effect->effect_predicate_index,
                                    source,target,NULL,0))) return;
    if (!sc2_primary_filter_matches(source,source,effect->source_required,effect->source_excluded)) return;
    if (!sc2_primary_filter_matches(source,target,effect->primary_required,effect->primary_excluded)) return;
    if (SC2_UnitHidden(&target->unit) && !(effect->primary_required&(1ull<<SC2_TARGET_HIDDEN)) &&
        effect->kind!=SC2_COMBAT_DAMAGE && effect->kind!=SC2_COMBAT_ENUM_AREA) return;
    if (effect->kind!=SC2_COMBAT_DAMAGE && effect->radius_test_count) {
        sc2DamageEffect_t tests={.validator_count=effect->radius_test_count};
        memcpy(tests.validators,effect->radius_tests,effect->radius_test_count*sizeof(tests.validators[0]));
        if (!sc2_damage_radius_matches(&tests,target->unit.radius)) return;
    }
    if (effect->kind==SC2_COMBAT_DAMAGE) {
        if (effect->damage.kill) {
            edict_t *victim=(effect->impact_location==SC2_COMBAT_LOCATION_SOURCE_UNIT ||
                             effect->impact_location==SC2_COMBAT_LOCATION_CASTER_UNIT ||
                             effect->impact_location==SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT ||
                             effect->impact_location==SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT) ? source : target;
            if (victim->inuse && victim->unit.initialized && SC2_UnitAlive(&victim->unit)) {
                SC2_UnitSetProperty(&victim->unit,0,0);
                SC2_UnitChanged(victim);
                if (!effect->damage.no_kill_credit && source!=victim) source->unit.kills++;
            }
        } else {
            sc2WeaponPresentation_t leaf={.effect_count=1};
            leaf.effects[0]=effect->damage;
            SC2_WeaponDamage(source,target,&leaf);
        }
    } else if (effect->kind==SC2_COMBAT_SET) {
        for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_CHILD)
            sc2_effect_run_id(source,target,view,outer_target,effect->links[i].id,depth+1,due_time);
    } else if (effect->kind==SC2_COMBAT_SWITCH) {
        int32_t selected=sc2_effect_switch_index(effect,source,target);
        if (selected>=0) {
            sc2CombatEffectLink_t const *link=&effect->links[selected];
            sc2_effect_run_id(source,target,view,outer_target,link->id,depth+1,due_time);
            if (link->role==SC2_COMBAT_LINK_SWITCH_CASE && (link->flags&1u))
                for (uint32_t i=(uint32_t)selected+1;i<effect->link_count;i++) {
                    sc2CombatEffectLink_t const *next=&effect->links[i];
                    if (next->role!=SC2_COMBAT_LINK_SWITCH_CASE) break;
                    if (sc2_effect_predicate_matches(effect,next,source,target))
                        sc2_effect_run_id(source,target,view,outer_target,next->id,depth+1,due_time);
                    if (!(next->flags&1u)) break;
                }
        }
    } else if (effect->kind==SC2_COMBAT_ENUM_AREA) {
        uint32_t matched=0;
        bool source_location=effect->which_location==SC2_COMBAT_LOCATION_SOURCE_UNIT ||
            effect->which_location==SC2_COMBAT_LOCATION_CASTER_UNIT ||
            effect->which_location==SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT ||
            effect->which_location==SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT ||
            effect->which_location==SC2_COMBAT_LOCATION_SOURCE_POINT ||
            effect->which_location==SC2_COMBAT_LOCATION_CASTER_POINT;
        vec2_t center=source_location ? source->s.origin2 : target->s.origin2;
        if (effect->search_flags&SC2_COMBAT_SEARCH_OFFSET_AREA_BY_ANGLE) {
            float angle=atan2f(target->s.origin2.y-source->s.origin2.y,target->s.origin2.x-source->s.origin2.x);
            float x=effect->initial_offset[0],y=effect->initial_offset[1];
            center.x+=x*cosf(angle)-y*sinf(angle);
            center.y+=x*sinf(angle)+y*cosf(angle);
        }
        for (uint32_t j=0;j<effect->link_count;j++) {
            sc2CombatEffectLink_t const *area=&effect->links[j];
            if (area->role!=SC2_COMBAT_LINK_AREA) continue;
            uint32_t area_matched=0;
            for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
                edict_t *candidate=&globals.edicts[i];
                bool const eligible=sc2_enum_area_match(effect,area,source,target,center,outer_target,candidate);
                if (!eligible) continue;
                sc2_effect_run_id(source,candidate,view,outer_target,area->id,depth+1,due_time);
                if ((effect->search_flags&SC2_COMBAT_SEARCH_CALL_FOR_HELP) && candidate!=source && !candidate->order.kind &&
                    SC2_AttackCommandEnabled(candidate)) {
                    candidate->order.kind=SC2_ORDER_ATTACK;
                    candidate->order.target=source->s.number;
                    candidate->order.destination=source->s.origin2;
                }
                matched++;
                area_matched++;
                if ((area->max_count && area_matched>=area->max_count) ||
                    (effect->max_count && matched>=effect->max_count)) break;
            }
        }
        /* MinCountError selects the authored localized error message; it is not a
         * minimum target count. Only an authored MinCount would reject the cast. */
    } else if (effect->kind==SC2_COMBAT_PERSISTENT) {
        uint32_t now=gi.GetTime();
        uint32_t start=due_time+(uint32_t)(MAX(0.0f,effect->initial_delay)*1000.0f);
        uint32_t count=effect->period_count ? effect->period_count : 1;
        if (count>4096) { fprintf(stderr,"SC2 combat: persistent %s PeriodCount %u exceeds 4096\n",effect->id,count); return; }
        sc2CombatEffectLink_t const *first_period=NULL;
        for (uint32_t i=0;i<effect->link_count;i++) {
            sc2CombatEffectLink_t const *link=&effect->links[i];
            if (link->role==SC2_COMBAT_LINK_INITIAL) {
                if ((int32_t)(now-start)>=0) sc2_effect_run_id(source,target,view,outer_target,link->id,depth+1,start);
                else (void)sc2_pending_add(view,source,target,outer_target,link->id,start,SC2_PENDING_EFFECT,effect->channeled,NULL,0,0);
            }
            else if (link->role==SC2_COMBAT_LINK_PERIODIC && (!first_period || link->index<first_period->index)) first_period=link;
        }
        if (first_period && !effect->period_count) {
            for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_PERIODIC)
                    (void)sc2_pending_add(view,source,target,outer_target,effect->links[i].id,
                        start+(uint32_t)(MAX(0.0f,effect->links[i].time)*1000.0f),
                        SC2_PENDING_PERIODIC,effect->channeled,NULL,0,0);
        } else if (first_period) {
            float first_interval=sc2_period_interval(effect,0,first_period);
            uint32_t first_due=start+(uint32_t)(MAX(0.0f,first_interval)*1000.0f);
            if (first_interval<=0.0f && (int32_t)(now-start)>=0) {
                if (sc2_persistent_periodic_allowed(effect,source,target))
                    sc2_effect_run_id(source,target,view,outer_target,first_period->id,depth+1,start);
                if (count>1) {
                    sc2CombatEffectLink_t const *next_link=sc2_periodic_link(effect,1,NULL);
                    if (!next_link) fprintf(stderr,"SC2 combat: %s has no periodic effect at index 1\n",effect->id);
                    else (void)sc2_pending_add(view,source,target,outer_target,next_link->id,
                        start+(uint32_t)(MAX(0.0f,sc2_period_interval(effect,1,next_link))*1000.0f),
                        SC2_PENDING_PERIODIC,effect->channeled,effect->id,1,count);
                }
            } else {
                (void)sc2_pending_add(view,source,target,outer_target,first_period->id,first_due,
                    SC2_PENDING_PERIODIC,effect->channeled,effect->id,0,count>1 ? count : 0);
            }
        }
        cstring_t expire=NULL;
        for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_EXPIRE) expire=effect->links[i].id;
        if (expire) {
            float lifetime=MAX(0.0f,effect->duration);
            if (lifetime==0.0f && effect->period_count) {
                for (uint32_t ordinal=0;ordinal<effect->period_count;ordinal++) {
                    sc2CombatEffectLink_t const *period=sc2_periodic_link(effect,ordinal,NULL);
                    if (period) lifetime+=MAX(0.0f,sc2_period_interval(effect,ordinal,period));
                }
            } else if (lifetime==0.0f) {
                for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_PERIODIC)
                    lifetime=MAX(lifetime,MAX(0.0f,effect->links[i].time));
            }
            uint32_t expire_due=start+(uint32_t)((lifetime+MAX(0.0f,effect->expire_delay))*1000.0f);
            if ((int32_t)(now-expire_due)>=0) sc2_effect_run_id(source,target,view,outer_target,expire,depth+1,expire_due);
            else (void)sc2_pending_add(view,source,target,outer_target,expire,expire_due,
                SC2_PENDING_EXPIRE,effect->channeled,NULL,0,0);
        }
    } else if (effect->kind==SC2_COMBAT_APPLY_BEHAVIOR) {
        sc2_effect_behavior_apply(sc2_behavior_subject(source,target,effect->behavior_scope),effect->behavior_id);
    } else if (effect->kind==SC2_COMBAT_REMOVE_BEHAVIOR) {
        sc2_effect_behavior_remove(sc2_behavior_subject(source,target,effect->behavior_scope),effect->behavior_id);
    } else if (effect->kind==SC2_COMBAT_USE_MAGAZINE) {
        (void)SC2_MagazineUse(source,target,view,effect,due_time);
    } else if (effect->kind==SC2_COMBAT_RELEASE_MAGAZINE) {
        (void)SC2_MagazineRelease(source,target,view,effect,due_time);
    } else if (effect->kind==SC2_COMBAT_MODIFY_UNIT) {
        sc2_effect_modify_unit(source,target,effect);
    } else if (effect->kind==SC2_COMBAT_CREATE_UNIT) {
        sc2_effect_create_unit(source,target,view,outer_target,effect,depth,due_time);
    } else if (effect->kind==SC2_COMBAT_LAUNCH_MISSILE) {
#ifdef BZ_TESTS
        if (sc2_test_launch_count<UINT32_MAX) sc2_test_launch_count++;
#endif
        cstring_t impact=NULL;
        for (uint32_t i=0;i<effect->link_count;i++) {
            if (effect->links[i].role==SC2_COMBAT_LINK_LAUNCH)
                sc2_effect_run_id(source,target,view,outer_target,effect->links[i].id,depth+1,due_time);
            else if (effect->links[i].role==SC2_COMBAT_LINK_IMPACT) impact=effect->links[i].id;
        }
        if (impact) {
            float distance=Vector2_distance(&source->s.origin2,&target->s.origin2);
            sc2CombatMoverChoice_t const *mover=sc2_launch_mover(effect,distance);
            if (effect->mover_count && !mover) {
                fprintf(stderr,"SC2 combat: missile %s has no mover choice for range %.2f\n",effect->id,distance); return;
            }
            float speed=mover ? mover->speed : effect->speed;
            float flight_time=mover ? mover->flight_time : effect->flight_time;
            float gravity=mover ? mover->gravity : effect->gravity;
            uint8_t driver=mover ? mover->driver : effect->mover_driver;
            float travel=flight_time>0.0f ? flight_time :
                (speed>0.0f ? distance/speed : sc2_projectile_lifetime(effect->ammo_unit));
            if (!(travel>=0.0f) || !isfinite(travel) || (speed<=0.0f && flight_time<=0.0f)) {
                fprintf(stderr,"SC2 combat: missile %s has invalid selected mover speed %.3f\n",effect->id,speed); return;
            }
            int32_t projectile_mode=sc2_launch_projectile_entity_mode(effect);
            if (projectile_mode<0) return;
            edict_t *missile=projectile_mode ? sc2_projectile_spawn(source,effect->ammo_unit) : NULL;
            if (projectile_mode && !missile) return;
            int32_t pending=sc2_pending_add(view,source,target,outer_target,impact,due_time+(uint32_t)(travel*1000.0f),SC2_PENDING_IMPACT,false,NULL,0,0);
            if (pending<0) sc2_projectile_remove(missile);
            else {
                sc2PendingCombat_t *record=&sc2_pending_combat[pending];
                if (missile) { record->projectile=missile->s.number; record->projectile_identity=missile->combat_identity; }
                record->launch_time=due_time; record->launch_origin=source->s.origin2;
                record->launch_z=source->s.origin.z; record->target_z=target->s.origin.z;
                record->gravity=gravity; record->mover_driver=driver;
                for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_FINAL)
                    snprintf(record->finish_effect,sizeof(record->finish_effect),"%s",effect->links[i].id);
            }
        } else if (effect->impact_optional) {
            float distance=Vector2_distance(&source->s.origin2,&target->s.origin2);
            sc2CombatMoverChoice_t const *mover=sc2_launch_mover(effect,distance);
            if (effect->mover_count && !mover) {
                fprintf(stderr,"SC2 combat: missile %s has no mover choice for range %.2f\n",effect->id,distance); return;
            }
            float speed=mover ? mover->speed : effect->speed;
            float flight_time=mover ? mover->flight_time : effect->flight_time;
            float gravity=mover ? mover->gravity : effect->gravity;
            uint8_t driver=mover ? mover->driver : effect->mover_driver;
            float travel=flight_time>0.0f ? flight_time :
                (speed>0.0f ? distance/speed : sc2_projectile_lifetime(effect->ammo_unit));
            if (!(travel>=0.0f) || !isfinite(travel) || (speed<=0.0f && flight_time<=0.0f)) {
                fprintf(stderr,"SC2 combat: optional missile %s has invalid selected mover speed\n",effect->id); return;
            }
            int32_t projectile_mode=sc2_launch_projectile_entity_mode(effect);
            if (projectile_mode<0) return;
            edict_t *missile=projectile_mode ? sc2_projectile_spawn(source,effect->ammo_unit) : NULL;
            if (projectile_mode && !missile) return;
            int32_t pending=sc2_pending_add(view,source,target,outer_target,"",due_time+(uint32_t)(travel*1000.0f),SC2_PENDING_MISSILE_LIFETIME,false,NULL,0,0);
            if (pending<0) sc2_projectile_remove(missile);
            else {
                sc2PendingCombat_t *record=&sc2_pending_combat[pending];
                if (missile) { record->projectile=missile->s.number; record->projectile_identity=missile->combat_identity; }
                record->launch_time=due_time; record->launch_origin=source->s.origin2;
                record->launch_z=source->s.origin.z; record->target_z=target->s.origin.z;
                record->gravity=gravity; record->mover_driver=driver;
                for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_FINAL)
                    snprintf(record->finish_effect,sizeof(record->finish_effect),"%s",effect->links[i].id);
            }
        } else {
            fprintf(stderr,"SC2 combat: missile %s has no impact semantics\n",effect->id);
        }
    }
}
bool SC2_CombatRunEffect(edict_t *source,edict_t *target,edict_t *outer_target,
                         sc2WeaponCombatView_t const *view,cstring_t effect_id,uint32_t due_time) {
    if (!source || !target || !outer_target || !view || !view->effects || !effect_id || !*effect_id ||
        !sc2_effect(view,effect_id)) return false;
    sc2_effect_run_id(source,target,view,outer_target,effect_id,0,due_time);
    return true;
}
void SC2_WeaponFire(edict_t *source,edict_t *target,cstring_t weapon_link) {
    sc2WeaponCombatView_t view;
    if (!source || !target) return;
    if (!SC2_MapWeaponCombat(weapon_link,&view)) {
        sc2WeaponPresentation_t fields={0};
        if (SC2_MapWeaponFields(weapon_link,&fields) && !fields.effect[0])
            for (uint32_t slot=0;slot<source->unit.weapon_n;slot++)
                if (!strcmp(source->unit.weapons[slot].link,weapon_link)) {
                    (void)SC2_MagazineAttack(source,target,slot); return;
                }
        return;
    }
    if (!view.weapon.effect[0]) {
        for (uint32_t slot=0;slot<source->unit.weapon_n;slot++)
            if (!strcmp(source->unit.weapons[slot].link,weapon_link)) {
                (void)SC2_MagazineAttack(source,target,slot); return;
            }
        return;
    }
    sc2_effect_run_id(source,target,&view,target,view.weapon.effect,0,gi.GetTime());
}
bool SC2_WeaponCanTarget(edict_t const *source,edict_t const *target,sc2WeaponCombatView_t const *view) {
    if (!source || !target || !view || !view->effects) return false;
    if (SC2_UnitHidden(&target->unit) && !(view->weapon.target_required&(1ull<<SC2_TARGET_HIDDEN))) return false;
    if (!sc2_primary_filter_matches(source,target,view->weapon.target_required,view->weapon.target_excluded)) return false;
    return sc2_effect_targetable(view,sc2_effect(view,view->weapon.effect),source,target,0);
}
bool SC2_WeaponCanAcquire(edict_t const *source,edict_t const *target,sc2WeaponCombatView_t const *view) {
    if (!SC2_WeaponCanTarget(source,target,view)) return false;
    if (SC2_UnitHidden(&target->unit) && !(view->weapon.acquire_required&(1ull<<SC2_TARGET_HIDDEN))) return false;
    return sc2_primary_filter_matches(source,target,view->weapon.acquire_required,view->weapon.acquire_excluded);
}
bool SC2_WeaponSlotCanTarget(edict_t const *source,edict_t const *target,uint32_t slot,
                             sc2WeaponCombatView_t *view) {
    if (!source || !target || !view || !SC2_WeaponSlotEnabled(source,slot)) return false;
    cstring_t link=source->unit.weapons[slot].link;
    if (SC2_MapWeaponCombat(link,view)) return (!view->weapon.require_enabled_attack_ability || SC2_AttackCommandEnabled(source)) &&
        SC2_WeaponCanTarget(source,target,view);
    sc2WeaponPresentation_t fields={0};
    if (!SC2_MapWeaponFields(link,&fields) || !fields.effect_authored || fields.effect[0] ||
        !SC2_MagazineCanAttack(source,target,slot)) return false;
    memset(view,0,sizeof(*view)); view->weapon=fields;
    if (fields.require_enabled_attack_ability && !SC2_AttackCommandEnabled(source)) return false;
    if (SC2_UnitHidden(&target->unit) && !(fields.target_required&(1ull<<SC2_TARGET_HIDDEN))) return false;
    return sc2_primary_filter_matches(source,target,fields.target_required,fields.target_excluded);
}
bool SC2_WeaponSlotCanAcquire(edict_t const *source,edict_t const *target,uint32_t slot,
                              sc2WeaponCombatView_t *view) {
    if (!SC2_WeaponSlotCanTarget(source,target,slot,view)) return false;
    if (view->effects) return SC2_WeaponCanAcquire(source,target,view);
    if (SC2_UnitHidden(&target->unit) && !(view->weapon.acquire_required&(1ull<<SC2_TARGET_HIDDEN))) return false;
    return sc2_primary_filter_matches(source,target,view->weapon.acquire_required,view->weapon.acquire_excluded);
}
static bool sc2_requirement_list_allows(edict_t const *unit,char const requirements[][64],uint32_t count) {
    if (!unit || !unit->inuse) return false;
    for (uint32_t i=0;i<count;i++) if (requirements[i][0]) {
        sc2TechRequirementKind_t kind=SC2_MapTechRequirementCount(requirements[i],SC2_TECH_REQ_USE) ?
            SC2_TECH_REQ_USE : SC2_TECH_REQ_SHOW;
        if (!SC2_MapTechRequirementCount(requirements[i],kind) ||
            !SC2_TechTreeRequirementAllowsForProducer(unit,requirements[i],kind)) return false;
    }
    return true;
}
static bool sc2_behavior_valid(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime) {
    if (!unit || !unit->inuse || !runtime || !sc2_requirement_list_allows(unit,runtime->requirements,runtime->requirement_count) ||
        (runtime->validator_count && !runtime->validators_supported)) return false;
    for (uint32_t i=0;i<runtime->validator_count;i++)
        if (!sc2_predicate_matches_graph(runtime->predicates,runtime->predicate_count,
                runtime->validator_predicate_index[i],unit,unit,NULL,0)) return false;
    return true;
}
bool SC2_WeaponSlotEnabled(edict_t const *unit,uint32_t slot) {
    if (!unit || !unit->inuse || !unit->unit.initialized || slot>=unit->unit.weapon_n ||
        unit->unit.weapons[slot].disabled) return false;
    bool enabled=!unit->unit.weapons[slot].catalog_disabled;
    bool behavior_enable=false,behavior_disable=false;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++) {
        sc2UnitBehavior_t const *active=&unit->unit.behaviors[i];
        if (active->count<=0) continue;
        sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(active->link);
        if (!sc2_behavior_valid(unit,runtime)) continue;
        for (uint32_t j=0;j<runtime->weapon_disable_count;j++)
            if (!strcmp(runtime->weapon_disable[j],unit->unit.weapons[slot].link)) behavior_disable=true;
        for (uint32_t j=0;j<runtime->weapon_enable_count;j++)
            if (!strcmp(runtime->weapon_enable[j],unit->unit.weapons[slot].link)) behavior_enable=true;
    }
    if (behavior_enable) enabled=true;
    if (behavior_disable) enabled=false;
    return enabled;
}
static bool sc2_effect_targetable(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                  edict_t const *source,edict_t const *target,uint32_t depth) {
    if (!effect || depth>=SC2_COMBAT_DEPTH || !SC2_UnitAlive(&target->unit) ||
        (SC2_UnitHidden(&target->unit) && !(view->weapon.target_required&(1ull<<SC2_TARGET_HIDDEN)) &&
         !(effect->primary_required&(1ull<<SC2_TARGET_HIDDEN))) ||
        !sc2_primary_filter_matches(source,source,effect->source_required,effect->source_excluded) ||
        !sc2_primary_filter_matches(source,target,effect->primary_required,effect->primary_excluded)) return false;
    if (!effect->effect_predicate_supported ||
        (effect->effect_predicate_weapon_filters && !sc2_primary_filter_matches(source,target,
            view->weapon.target_required,view->weapon.target_excluded)) ||
        (effect->effect_predicate_index>=0 &&
        !sc2_predicate_matches_graph(effect->predicates,effect->predicate_count,effect->effect_predicate_index,
                                    source,target,NULL,0))) return false;
    if (effect->kind==SC2_COMBAT_DAMAGE)
        return sc2_damage_radius_matches(&effect->damage,target->unit.radius);
    if (effect->kind==SC2_COMBAT_APPLY_BEHAVIOR) {
        edict_t const *subject=effect->behavior_scope==SC2_COMBAT_SCOPE_SOURCE ? source : target;
        return effect->behavior_id[0] && sc2_behavior_valid(subject,SC2_MapBehaviorRuntime(effect->behavior_id));
    }
    if (effect->kind==SC2_COMBAT_REMOVE_BEHAVIOR) {
        edict_t const *subject=effect->behavior_scope==SC2_COMBAT_SCOPE_SOURCE ? source : target;
        if (!effect->behavior_id[0] || !SC2_MapBehaviorRuntime(effect->behavior_id)) return false;
        for (uint32_t i=0;i<subject->unit.behavior_n;i++)
            if (subject->unit.behaviors[i].count>0 && !strcmp(subject->unit.behaviors[i].link,effect->behavior_id)) return true;
        return false;
    }
    if (effect->kind==SC2_COMBAT_USE_MAGAZINE)
        return source->unit.initialized && SC2_MapUnitMagazines(source->unit.type,NULL,0)>0;
    if (effect->kind==SC2_COMBAT_RELEASE_MAGAZINE) return true;
    if (effect->kind==SC2_COMBAT_MODIFY_UNIT)
        return effect->modify_flags || effect->marker_link[0] || effect->vital_change_present;
    if (effect->kind==SC2_COMBAT_CREATE_UNIT) {
        sc2MapObject_t spawned;
        return effect->spawn_unit[0] && effect->spawn_count<=SC2_COMBAT_CREATE_COUNT &&
            SC2_MapResolveUnit(effect->spawn_unit,&spawned);
    }
    if (effect->radius_test_count) {
        sc2DamageEffect_t tests={.validator_count=effect->radius_test_count};
        memcpy(tests.validators,effect->radius_tests,effect->radius_test_count*sizeof(tests.validators[0]));
        if (!sc2_damage_radius_matches(&tests,target->unit.radius)) return false;
    }
    if (effect->kind==SC2_COMBAT_SWITCH) {
        int32_t selected=sc2_effect_switch_index(effect,source,target);
        if (selected<0) return false;
        sc2CombatEffectLink_t const *link=&effect->links[selected];
        if (sc2_effect_targetable(view,sc2_effect(view,link->id),source,target,depth+1)) return true;
        if (link->role==SC2_COMBAT_LINK_SWITCH_CASE && (link->flags&1u))
            for (uint32_t i=(uint32_t)selected+1;i<effect->link_count;i++) {
                sc2CombatEffectLink_t const *next=&effect->links[i];
                if (next->role!=SC2_COMBAT_LINK_SWITCH_CASE) break;
                if (sc2_effect_predicate_matches(effect,next,source,target) &&
                    sc2_effect_targetable(view,sc2_effect(view,next->id),source,target,depth+1)) return true;
                if (!(next->flags&1u)) break;
            }
        return false;
    }
    if (effect->kind==SC2_COMBAT_ENUM_AREA) {
        bool has_area=false;
        for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_AREA) has_area=true;
        return !has_area || sc2_enum_area_targetable(view,effect,source,target,depth);
    }
    for (uint32_t i=0;i<effect->link_count;i++) {
        uint8_t role=effect->links[i].role;
        bool relevant=(effect->kind==SC2_COMBAT_SET && role==SC2_COMBAT_LINK_CHILD) ||
            (effect->kind==SC2_COMBAT_PERSISTENT && (role==SC2_COMBAT_LINK_INITIAL || role==SC2_COMBAT_LINK_PERIODIC)) ||
            (effect->kind==SC2_COMBAT_PERSISTENT && role==SC2_COMBAT_LINK_EXPIRE) ||
            (effect->kind==SC2_COMBAT_LAUNCH_MISSILE && (role==SC2_COMBAT_LINK_IMPACT || role==SC2_COMBAT_LINK_LAUNCH));
        if (relevant && sc2_effect_targetable(view,sc2_effect(view,effect->links[i].id),source,target,depth+1)) return true;
    }
    return effect->kind==SC2_COMBAT_LAUNCH_MISSILE && effect->impact_optional;
}
static void sc2_behavior_effect(edict_t *unit,sc2UnitBehaviorRuntime_t const *runtime,
                                cstring_t effect_id,uint32_t due) {
    if (!effect_id || !*effect_id) return;
    sc2WeaponCombatView_t view={0};
    sc2CombatEffect_t const *effects=NULL; uint32_t count=0;
    if (SC2_MapCombatEffectGraph(effect_id,&effects,&count)) {
        view.effects=effects; view.effect_count=count;
    } else {
        int32_t context_slot=-1;
        for (uint32_t slot=0;slot<unit->unit.weapon_n;slot++) {
            if (!SC2_WeaponSlotEnabled(unit,slot)) continue;
            sc2WeaponPresentation_t fields={0};
            cstring_t weapon_id=unit->unit.weapons[slot].link;
            if (!SC2_MapWeaponFields(weapon_id,&fields) || !fields.effect_authored || fields.effect[0]) continue;
            sc2WeaponCombatView_t candidate={0};
            if (!SC2_MapCombatEffectGraphForWeapon(effect_id,weapon_id,&candidate)) continue;
            if (context_slot>=0) {
                fprintf(stderr,"SC2 combat: behavior %s effect '%s' has ambiguous empty-weapon filter context\n",
                    runtime->link,effect_id); return;
            }
            context_slot=(int32_t)slot; view=candidate;
        }
        if (context_slot<0) {
            fprintf(stderr,"SC2 combat: behavior %s effect '%s' did not resolve\n",runtime->link,effect_id); return;
        }
    }
    sc2_effect_run_id(unit,unit,&view,unit,effect_id,0,due);
}
static void sc2_behavior_tick(void) {
    uint32_t now=gi.GetTime();
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t *unit=&globals.edicts[i];
        if (!unit->inuse || !unit->unit.initialized || !SC2_UnitAlive(&unit->unit)) continue;
        for (uint32_t j=0;j<unit->unit.behavior_n;j++) {
            sc2UnitBehavior_t const *active=&unit->unit.behaviors[j];
            if (active->count<=0) continue;
            sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(active->link);
            if (!runtime || (!runtime->periodic_effect[0] && !runtime->initial_effect[0] &&
                !runtime->final_effect[0] && !runtime->expire_effect[0] && runtime->duration<=0.0f)) continue;
            bool behavior_valid=sc2_behavior_valid(unit,runtime);
            uint32_t index=SC2_BEHAVIOR_SCHEDULERS;
            for (uint32_t k=0;k<SC2_BEHAVIOR_SCHEDULERS;k++)
                if (sc2_behavior_schedulers[k].active && sc2_behavior_schedulers[k].source==i &&
                    sc2_behavior_schedulers[k].identity==unit->combat_identity && !strcmp(sc2_behavior_schedulers[k].behavior,active->link)) { index=k; break; }
            if (index==SC2_BEHAVIOR_SCHEDULERS) {
                if (!behavior_valid) continue;
                for (uint32_t k=0;k<SC2_BEHAVIOR_SCHEDULERS;k++) if (!sc2_behavior_schedulers[k].active) { index=k; break; }
                if (index==SC2_BEHAVIOR_SCHEDULERS) { fprintf(stderr,"SC2 combat: behavior scheduler capacity %u exhausted\n",SC2_BEHAVIOR_SCHEDULERS); return; }
                uint32_t elapsed=runtime->duration>0.0f && active->duration>=0.0f ?
                    (uint32_t)(MAX(0.0f,runtime->duration-active->duration)*1000.0f) : 0u;
                uint32_t started=now-elapsed;
                sc2_behavior_schedulers[index]=(sc2BehaviorScheduler_t){
                    .source=i,.identity=sc2_identity(unit),
                    .next=runtime->period>0.0f ? started+(uint32_t)(runtime->period*1000.0f) : UINT32_MAX,
                    .started=started,.active=true};
                snprintf(sc2_behavior_schedulers[index].behavior,sizeof(sc2_behavior_schedulers[index].behavior),"%s",active->link);
                sc2_behavior_effect(unit,runtime,runtime->initial_effect,started);
            }
            uint32_t catchup=0;
            while (runtime->periodic_effect[0] && runtime->period>0.0f &&
                   (int32_t)(now-sc2_behavior_schedulers[index].next)>=0 && catchup++<64) {
                uint32_t due=sc2_behavior_schedulers[index].next;
                if (behavior_valid) sc2_behavior_effect(unit,runtime,runtime->periodic_effect,due);
                sc2_behavior_schedulers[index].next+=(uint32_t)(runtime->period*1000.0f);
            }
            if (catchup>=64 && (int32_t)(now-sc2_behavior_schedulers[index].next)>=0)
                fprintf(stderr,"SC2 combat: behavior %s periodic catch-up capped at 64\n",runtime->link);
        }
    }
    for (uint32_t i=0;i<SC2_BEHAVIOR_SCHEDULERS;i++) {
        sc2BehaviorScheduler_t *state=&sc2_behavior_schedulers[i];
        if (!state->active) continue;
        bool present=state->source<globals.num_edicts;
        edict_t *unit=present ? &globals.edicts[state->source] : NULL;
        present=present && unit->inuse && unit->combat_identity==state->identity;
        sc2UnitBehaviorRuntime_t const *runtime=present ? SC2_MapBehaviorRuntime(state->behavior) : NULL;
        bool has_behavior=false;
        if (present) for (uint32_t j=0;j<unit->unit.behavior_n;j++)
            if (unit->unit.behaviors[j].count>0 && !strcmp(unit->unit.behaviors[j].link,state->behavior)) { has_behavior=true; break; }
        if (has_behavior) continue;
        if (runtime && SC2_UnitAlive(&unit->unit)) {
            cstring_t final=(runtime->duration>0.0f && (int32_t)(now-state->started)>=(int32_t)(runtime->duration*1000.0f)) ? runtime->expire_effect : runtime->final_effect;
            sc2_behavior_effect(unit,runtime,final,now);
        }
        state->active=false;
    }
}
void SC2_CombatTick(void) {
    sc2_behavior_tick();
    if (!sc2_pending_count) return;
    uint32_t now=gi.GetTime();
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) {
        sc2PendingCombat_t *p=&sc2_pending_combat[i];
        if (!p->kind) continue;
        edict_t *projectile=NULL;
        if (p->projectile) {
            if (p->projectile>=globals.num_edicts) { p->kind=0; sc2_pending_count--; continue; }
            projectile=&globals.edicts[p->projectile];
            if (!projectile->inuse || projectile->combat_identity!=p->projectile_identity || !SC2_UnitAlive(&projectile->unit)) {
                sc2_projectile_remove(projectile); p->kind=0; sc2_pending_count--; continue;
            }
        }
        if (p->kind==SC2_PENDING_MISSILE_LIFETIME) {
            if ((int32_t)(now-p->next)>=0) {
                if (p->finish_effect[0] && p->source<globals.num_edicts && p->target<globals.num_edicts &&
                    p->outer_target<globals.num_edicts) {
                    edict_t *source=&globals.edicts[p->source],*target=&globals.edicts[p->target];
                    edict_t *outer_target=&globals.edicts[p->outer_target];
                    if (source->inuse && source->combat_identity==p->source_identity && target->inuse &&
                        target->combat_identity==p->target_identity && outer_target->inuse &&
                        outer_target->combat_identity==p->outer_identity) {
                        sc2WeaponCombatView_t view={.effects=p->effects,.effect_count=p->effect_count};
                        sc2_effect_run_id(source,target,&view,outer_target,p->finish_effect,0,p->next);
                    }
                }
                sc2_projectile_remove(projectile); p->kind=0; sc2_pending_count--;
            }
            continue;
        }
        if (p->target>=globals.num_edicts || p->outer_target>=globals.num_edicts) {
            if (projectile) sc2_projectile_remove(projectile);
            p->kind=0; sc2_pending_count--; continue;
        }
        edict_t *target=&globals.edicts[p->target],*outer_target=&globals.edicts[p->outer_target];
        edict_t *source=p->source<globals.num_edicts ? &globals.edicts[p->source] : NULL;
        bool source_live=source && source->inuse && source->combat_identity==p->source_identity;
        if (!target->inuse || target->combat_identity!=p->target_identity || !outer_target->inuse ||
            outer_target->combat_identity!=p->outer_identity || !SC2_UnitAlive(&target->unit)) {
            if (projectile) sc2_projectile_remove(projectile);
            p->kind=0; sc2_pending_count--; continue;
        }
        if (!source_live && projectile && (p->kind==SC2_PENDING_IMPACT)) source=projectile;
        else if (!source_live) {
            if (projectile) sc2_projectile_remove(projectile);
            p->kind=0; sc2_pending_count--; continue;
        }
        if (projectile) sc2_projectile_track(projectile,p,target,now);
        sc2WeaponCombatView_t view={.effects=p->effects,.effect_count=p->effect_count};
        sc2CombatEffect_t const *effect=sc2_effect(&view,p->effect_id);
        if (p->cancel_on_retarget && (!SC2_UnitAlive(&source->unit) || source->order.kind==SC2_ORDER_NONE ||
            source->order.kind==SC2_ORDER_STOP || source->order.kind==SC2_ORDER_MOVE || source->order.target!=p->order_target)) {
            if (projectile) sc2_projectile_remove(projectile);
            p->kind=0; sc2_pending_count--; continue;
        }
        if ((int32_t)(now-p->next)<0) continue;
        uint32_t catchup=0;
        while (p->kind && (int32_t)(now-p->next)>=0 && catchup++<64) {
            sc2CombatEffect_t const *persistent=p->period_parent[0] ? sc2_effect(&view,p->period_parent) : NULL;
            bool periodic_allowed=!persistent || (persistent->kind==SC2_COMBAT_PERSISTENT &&
                sc2_persistent_periodic_allowed(persistent,source,target));
            if (!effect) fprintf(stderr,"SC2 combat: pending effect '%s' was not in cached graph\n",p->effect_id);
            else if (periodic_allowed) {
                sc2_effect_run(source,target,&view,outer_target,effect,0,p->next);
                if (p->kind==SC2_PENDING_IMPACT && p->finish_effect[0])
                    sc2_effect_run_id(source,target,&view,outer_target,p->finish_effect,0,p->next);
#ifdef BZ_TESTS
                if (p->kind==SC2_PENDING_IMPACT && sc2_test_last_impact.count<UINT32_MAX) {
                    if (!sc2_test_last_impact.count) sc2_test_last_impact.first_due=p->next;
                    sc2_test_last_impact.count++;
                    sc2_test_last_impact.source=source->s.number;
                    sc2_test_last_impact.target=target->s.number;
                    sc2_test_last_impact.due=p->next;
                    snprintf(sc2_test_last_impact.effect_id,sizeof(sc2_test_last_impact.effect_id),"%s",effect->id);
                }
#endif
            }
            if (p->kind==SC2_PENDING_PERIODIC && p->period_count && p->period_index+1<p->period_count) {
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
            if (projectile) sc2_projectile_remove(projectile);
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
static bool sc2_damage_filter_matches_context(edict_t const *source, edict_t const *victim,
                                              sc2DamageEffect_t const *effect,sc2FilterContext_t *context) {
    uint64_t flags=victim->unit.target_flags;
    if (SC2_UnitHidden(&victim->unit) && !(effect->required&(1ull<<SC2_TARGET_HIDDEN))) return false;
    flags&=~((1ull<<SC2_TARGET_SELF)|(1ull<<SC2_TARGET_PLAYER)|(1ull<<SC2_TARGET_ALLY)|
             (1ull<<SC2_TARGET_NEUTRAL)|(1ull<<SC2_TARGET_ENEMY));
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
    for (uint32_t i=0;i<victim->unit.behavior_n;i++) {
        sc2UnitBehavior_t const *active=&victim->unit.behaviors[i];
        if (active->count<=0) continue;
        bool in_path=false;
        for (uint32_t j=0;j<context->depth;j++)
            if (context->active[j].unit==victim && context->active[j].behavior_index==i) { in_path=true; break; }
        if (in_path) continue;
        if (context->depth>=SC2_FILTER_OVERLAY_DEPTH) {
            fprintf(stderr,"SC2 combat: behavior filter dependency depth exceeded for unit %u\n",victim->s.number);
            continue;
        }
        sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(active->link);
        if (!runtime || !sc2_requirement_list_allows(victim,runtime->requirements,runtime->requirement_count) ||
            (runtime->validator_count && !runtime->validators_supported)) continue;
        context->active[context->depth++]=(sc2FilterOverlay_t){victim,(uint8_t)i};
        bool pass=true;
        for (uint32_t j=0;j<runtime->validator_count;j++)
            if (!sc2_predicate_matches_graph(runtime->predicates,runtime->predicate_count,
                    runtime->validator_predicate_index[j],source,victim,context,0)) { pass=false; break; }
        context->depth--;
        if (!pass) continue;
        if (runtime->state_flags&SC2_BEHAVIOR_STATE_BENIGN) flags|=1ull<<SC2_TARGET_BENIGN;
        if (runtime->state_flags&SC2_BEHAVIOR_STATE_PASSIVE) flags|=1ull<<SC2_TARGET_PASSIVE;
    }
    bool matches=(flags&effect->required)==effect->required && !(flags&effect->excluded);
    return matches;
}
static bool sc2_primary_filter_matches_context(edict_t const *source,edict_t const *victim,
                                               uint64_t required,uint64_t excluded,sc2FilterContext_t *context) {
    sc2DamageEffect_t filter={.required=required,.excluded=excluded};
    return sc2_damage_filter_matches_context(source,victim,&filter,context);
}
static bool sc2_primary_filter_matches(edict_t const *source,edict_t const *victim,
                                       uint64_t required,uint64_t excluded) {
    sc2FilterContext_t context={0};
    return sc2_primary_filter_matches_context(source,victim,required,excluded,&context);
}
static bool sc2_damage_filter_matches(edict_t const *source,edict_t const *victim,sc2DamageEffect_t const *effect) {
    sc2FilterContext_t context={0};
    return sc2_damage_filter_matches_context(source,victim,effect,&context);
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
