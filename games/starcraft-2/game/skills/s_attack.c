/* Attack owns effect execution; the catalog supplies data, never client-side rules. */
#include "../g_sc2_local.h"
#include "../hud/hud.h"
#include "s_magazine.h"
#include "s_damage.h"
#include "s_combat_placement.h"
#include "s_combat_behavior.h"

#define SC2_COMBAT_PENDING 256
#define SC2_COMBAT_DEPTH 16
#define SC2_COMBAT_CREATE_COUNT 64
enum { SC2_PENDING_PERIODIC=1, SC2_PENDING_IMPACT, SC2_PENDING_EXPIRE,
       SC2_PENDING_EFFECT, SC2_PENDING_MISSILE_LIFETIME, SC2_PENDING_FINAL, SC2_PENDING_CHANNEL };
typedef struct {
    sc2CombatEffect_t const *effect;
    uint32_t source,target,outer_target,source_identity,target_identity,outer_identity;
    vec2_t source_point,target_point;
} sc2CombatEffectFrame_t;
typedef struct {
    uint8_t count;
    sc2CombatEffectFrame_t frames[SC2_COMBAT_DEPTH];
    uint32_t validated_target,validated_identity;
    uint64_t validated_required,validated_excluded;
    uint32_t persistent_instance;
    uint32_t marker_scope;
    uint8_t offset_location;
    vec2_t location_point;
    bool has_location_offset;
    bool weapon_target_validated;
} sc2CombatExecution_t;
typedef struct {
    sc2CombatEffect_t const *effects;
    uint32_t effect_count;
    uint32_t generation, persistent_instance, marker_scope;
    uint32_t source, target, outer_target, next, order_target, order_revision;
    uint32_t source_identity, target_identity, outer_identity;
    uint32_t projectile, projectile_identity, launch_time, travel_due;
    uint32_t marker_unit, marker_identity, marker_flags;
    uint32_t weapon_marker_flags;
    bool weapon_marker_present;
    char weapon_marker_key[64];
    vec2_t source_point, launch_origin, target_point;
    float launch_z, target_z, gravity;
    uint8_t mover_driver;
    uint32_t period_index, period_count;
    uint8_t kind;
    bool cancel_on_retarget, target_is_point;
    char effect_id[64], period_parent[64], finish_effect[64], marker_key[64];
    uint8_t execution_count;
    sc2CombatEffectFrame_t *execution_frames;
} sc2PendingCombat_t;
static sc2PendingCombat_t sc2_pending_combat[SC2_COMBAT_PENDING];
static uint32_t sc2_next_combat_identity=1;
static uint32_t sc2_next_pending_generation=1;
static uint32_t sc2_next_persistent_instance=1;
static uint32_t sc2_next_marker_scope=1;
static uint32_t sc2_pending_count;
#ifdef BZ_TESTS
static sc2CombatImpactObservation_t sc2_test_last_impact;
static uint32_t sc2_test_launch_count;
#endif
static bool sc2_depth_warning;
#define SC2_FILTER_OVERLAY_DEPTH 64
typedef struct { edict_t const *unit; uint8_t behavior_index; } sc2FilterOverlay_t;
typedef struct {
    sc2FilterOverlay_t active[SC2_FILTER_OVERLAY_DEPTH];
    uint32_t depth;
    sc2CombatExecution_t const *execution;
} sc2FilterContext_t;
#define SC2_COMBAT_MARKERS 512
typedef struct { uint32_t unit, identity, count, match_flags, expires, scope; bool active; char link[64]; } sc2CombatMarker_t;
static sc2CombatMarker_t sc2_combat_markers[SC2_COMBAT_MARKERS];

static uint32_t sc2_identity(edict_t *ent) {
    if (!ent->combat_identity) {
        ent->combat_identity=sc2_next_combat_identity++;
        if (!sc2_next_combat_identity) sc2_next_combat_identity=1;
    }
    return ent->combat_identity;
}
uint32_t SC2_CombatAssignIdentity(edict_t *unit) {
    if (!unit || !unit->inuse || !unit->unit.initialized) return 0;
    return sc2_identity(unit);
}
void SC2_CombatOrderChanged(edict_t *unit) {
    if (!unit) return;
    unit->order.revision++;
    if (!unit->order.revision) unit->order.revision=1;
}

static void sc2_projectile_remove(edict_t *missile);
static void sc2_pending_projectile_remove(sc2PendingCombat_t const *pending) {
    if (!pending || !pending->projectile || pending->projectile>=globals.num_edicts) return;
    edict_t *missile=&globals.edicts[pending->projectile];
    if (missile->inuse && missile->combat_identity==pending->projectile_identity) sc2_projectile_remove(missile);
}
static bool sc2_pending_order_cancelled(sc2PendingCombat_t const *pending) {
    if (!pending || !pending->cancel_on_retarget) return false;
    if (pending->source>=globals.num_edicts) return true;
    edict_t const *owner=&globals.edicts[pending->source];
    return !owner->inuse || owner->combat_identity!=pending->source_identity || !owner->unit.initialized ||
        !SC2_UnitAlive(&owner->unit) ||
        owner->order.kind==SC2_ORDER_NONE || owner->order.kind==SC2_ORDER_STOP || owner->order.kind==SC2_ORDER_MOVE ||
        owner->order.target!=pending->order_target || owner->order.revision!=pending->order_revision;
}
static void sc2_effect_run_id(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                              edict_t *outer_target,cstring_t id,uint32_t depth,uint32_t due_time,
                              sc2CombatExecution_t *execution);
static uint32_t sc2_marker_scope_next(void) {
    uint32_t scope=sc2_next_marker_scope++;
    if (!sc2_next_marker_scope) sc2_next_marker_scope=1;
    if (!scope) scope=sc2_next_marker_scope++;
    return scope;
}
static uint32_t sc2_weapon_marker_scope(sc2WeaponCombatView_t const *view) {
    return view && view->weapon.marker_present && !view->weapon.marker_invalid &&
        view->weapon.marker_match_flags ? sc2_marker_scope_next() : 0;
}
void SC2_CombatReset(void) {
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) {
        sc2PendingCombat_t *pending=&sc2_pending_combat[i];
        if (globals.edicts && pending->kind) sc2_pending_projectile_remove(pending);
        if (pending->execution_frames) gi.MemFree(pending->execution_frames);
    }
    memset(sc2_pending_combat,0,sizeof(sc2_pending_combat));
    SC2_CombatBehaviorReset();
    memset(sc2_combat_markers,0,sizeof(sc2_combat_markers));
    sc2_pending_count=0;
    sc2_next_pending_generation=1;
    sc2_next_persistent_instance=1;
    sc2_next_marker_scope=1;
#ifdef BZ_TESTS
    sc2_test_last_impact=(sc2CombatImpactObservation_t){0};
    sc2_test_launch_count=0;
#endif
    sc2_depth_warning=false;
}
static uint32_t sc2_marker_count(edict_t const *unit,cstring_t link,uint32_t scope) {
    uint32_t count=0;
    for (uint32_t i=0;i<SC2_COMBAT_MARKERS;i++) {
        sc2CombatMarker_t *marker=&sc2_combat_markers[i];
        if (!marker->active) continue;
        if (marker->expires && (int32_t)(gi.GetTime()-marker->expires)>=0) { marker->active=false; continue; }
        if (marker->unit>=globals.num_edicts || !globals.edicts[marker->unit].inuse ||
            globals.edicts[marker->unit].combat_identity!=marker->identity) { marker->active=false; continue; }
        if (marker->unit==unit->s.number && marker->identity==unit->combat_identity &&
            (scope ? (!marker->scope || marker->scope==scope) : marker->scope==0) &&
            (!link || !*link || !strcmp(marker->link,link))) count+=marker->count;
    }
    return count;
}
static void sc2_marker_add(edict_t *unit,cstring_t link,uint32_t match_flags,uint32_t expires,uint32_t scope) {
    if (!unit || !unit->inuse || !link || !*link) return;
    int32_t free_slot=-1;
    for (uint32_t i=0;i<SC2_COMBAT_MARKERS;i++) {
        sc2CombatMarker_t *marker=&sc2_combat_markers[i];
        if (marker->active && (marker->unit>=globals.num_edicts || !globals.edicts[marker->unit].inuse ||
            globals.edicts[marker->unit].combat_identity!=marker->identity)) marker->active=false;
        if (marker->active && marker->expires && (int32_t)(gi.GetTime()-marker->expires)>=0) marker->active=false;
        if (!marker->active) { if (free_slot<0) free_slot=(int32_t)i; continue; }
        if (marker->unit==unit->s.number && marker->identity==unit->combat_identity && marker->scope==scope &&
            marker->match_flags==match_flags && !strcmp(marker->link,link)) {
            if (marker->count<UINT32_MAX) marker->count++;
            if (expires && (!marker->expires || (int32_t)(expires-marker->expires)>0)) marker->expires=expires;
            return;
        }
    }
    if (free_slot<0) { fprintf(stderr,"SC2 combat: marker capacity %u exhausted\n",SC2_COMBAT_MARKERS); return; }
    sc2CombatMarker_t *marker=&sc2_combat_markers[free_slot];
    *marker=(sc2CombatMarker_t){.unit=unit->s.number,.identity=sc2_identity(unit),.count=1,
        .match_flags=match_flags,.expires=expires,.scope=scope,.active=true};
    snprintf(marker->link,sizeof(marker->link),"%s",link);
}
static void sc2_marker_remove(edict_t *unit,cstring_t link,uint32_t match_flags,uint32_t scope) {
    if (!unit || !link || !*link) return;
    for (uint32_t i=0;i<SC2_COMBAT_MARKERS;i++) {
        sc2CombatMarker_t *marker=&sc2_combat_markers[i];
        if (marker->active && marker->unit==unit->s.number && marker->identity==unit->combat_identity &&
            marker->scope==scope &&
            marker->match_flags==match_flags && !strcmp(marker->link,link)) {
            if (marker->count>1) marker->count--;
            else marker->active=false;
        }
    }
}
static void sc2_marker_release_scope(uint32_t scope) {
    if (!scope) return;
    for (uint32_t i=0;i<SC2_COMBAT_MARKERS;i++)
        if (sc2_combat_markers[i].active && sc2_combat_markers[i].scope==scope)
            sc2_combat_markers[i].active=false;
}
static bool sc2_pending_scope_active(uint32_t scope) {
    if (!scope) return false;
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++)
        if (sc2_pending_combat[i].kind && sc2_pending_combat[i].marker_scope==scope) return true;
    return false;
}
static sc2WeaponCombatView_t sc2_pending_view(sc2PendingCombat_t const *pending) {
    sc2WeaponCombatView_t view={.effects=pending->effects,.effect_count=pending->effect_count};
    if (pending->weapon_marker_present) {
        view.weapon.marker_present=true;
        view.weapon.marker_match_flags=pending->weapon_marker_flags;
        snprintf(view.weapon.marker_link,sizeof(view.weapon.marker_link),"%s",pending->weapon_marker_key);
    }
    return view;
}
static cstring_t sc2_effect_marker_key(sc2CombatEffect_t const *effect) {
    if (!effect) return NULL;
    if (effect->marker_match_flags&SC2_COMBAT_MARKER_MATCH_ID) return effect->id;
    return effect->marker_link[0] ? effect->marker_link : NULL;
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
uint32_t SC2_CombatTestPendingCount(void) {
    uint32_t count=0;
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++)
        if (sc2_pending_combat[i].kind==SC2_PENDING_IMPACT ||
            sc2_pending_combat[i].kind==SC2_PENDING_MISSILE_LIFETIME) count++;
    return count;
}
bool SC2_CombatTestPendingAt(uint32_t index,sc2CombatPendingObservation_t *out) {
    if (!out) return false;
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) {
        sc2PendingCombat_t const *pending=&sc2_pending_combat[i];
        if (pending->kind!=SC2_PENDING_IMPACT && pending->kind!=SC2_PENDING_MISSILE_LIFETIME) continue;
        if (index--) continue;
        *out=(sc2CombatPendingObservation_t){.source=pending->source,.source_identity=pending->source_identity,
            .target=pending->target,.target_identity=pending->target_identity,.launch=pending->launch_time,
            .due=pending->next,.physical_projectile=pending->projectile!=0};
        snprintf(out->impact_effect,sizeof(out->impact_effect),"%s",pending->effect_id);
        snprintf(out->finish_effect,sizeof(out->finish_effect),"%s",pending->finish_effect);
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
static edict_t *sc2_effect_location_unit(edict_t *source,edict_t *target,uint8_t location) {
    return location==SC2_COMBAT_LOCATION_SOURCE_UNIT || location==SC2_COMBAT_LOCATION_CASTER_UNIT ||
        location==SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT || location==SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT ||
        location==SC2_COMBAT_LOCATION_SOURCE_POINT || location==SC2_COMBAT_LOCATION_CASTER_POINT ? source : target;
}
static sc2CombatEffectFrame_t const *sc2_execution_frame(sc2CombatExecution_t const *execution,cstring_t id) {
    if (!execution || !id || !*id) return NULL;
    for (uint32_t i=execution->count;i>0;i--)
        if (execution->frames[i-1].effect && !strcmp(execution->frames[i-1].effect->id,id)) return &execution->frames[i-1];
    return NULL;
}
static edict_t *sc2_execution_unit(sc2CombatEffectFrame_t const *frame,uint8_t scope) {
    if (!frame) return NULL;
    uint32_t number=scope==SC2_COMBAT_SCOPE_SOURCE ? frame->source : frame->target;
    uint32_t identity=scope==SC2_COMBAT_SCOPE_SOURCE ? frame->source_identity : frame->target_identity;
    if (number>=globals.num_edicts) return NULL;
    edict_t *unit=&globals.edicts[number];
    return unit->inuse && unit->combat_identity==identity && unit->unit.initialized ? unit : NULL;
}
static void sc2_persistent_marker_remove(sc2WeaponCombatView_t const *view,cstring_t id,
                                         edict_t *source,edict_t *target,uint32_t scope) {
    sc2CombatEffect_t const *persistent=sc2_effect(view,id);
    cstring_t key=sc2_effect_marker_key(persistent);
    if (key) sc2_marker_remove(sc2_effect_location_unit(source,target,persistent->which_location),
        key,persistent->marker_match_flags,scope);
}
static bool sc2_primary_filter_matches(edict_t const *source,edict_t const *victim,
                                       uint64_t required,uint64_t excluded);
static void sc2_behavior_effect(edict_t *unit,sc2UnitBehaviorRuntime_t const *runtime,
                                cstring_t effect_id,uint32_t due);
static bool sc2_primary_filter_matches_context(edict_t const *source,edict_t const *victim,
                                               uint64_t required,uint64_t excluded,sc2FilterContext_t *context);
static bool sc2_predicate_matches_context(sc2CombatPredicate_t const *predicate,edict_t const *source,
                                          edict_t const *target,sc2FilterContext_t *context);
static bool sc2_damage_filter_matches(edict_t const *source,edict_t const *victim,
                                      sc2DamageEffect_t const *effect);
static bool sc2_damage_radius_matches(sc2DamageEffect_t const *effect,float radius);
static bool sc2_requirement_list_allows(edict_t const *unit,char const requirements[][64],uint32_t count);
static bool sc2_behavior_valid(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime);
static bool sc2_behavior_valid_for_apply(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime);
static bool sc2_behavior_remove_valid(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime);
static bool sc2_predicate_matches_graph(sc2CombatPredicate_t const *predicates,uint8_t count,int32_t index,
                                        edict_t const *source,edict_t const *target,sc2FilterContext_t *context,uint32_t depth);
static bool sc2_effect_targetable(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                  edict_t const *source,edict_t const *target,uint32_t depth,
                                  sc2CombatExecution_t *execution);
static bool sc2_effect_has_energy_cost(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                       uint32_t depth);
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
static bool sc2_launch_motion(sc2CombatEffect_t const *effect,edict_t const *source,edict_t const *target,
                              float *distance,float *speed,float *flight_time,float *gravity,uint8_t *driver) {
    *distance=Vector2_distance(&source->s.origin2,&target->s.origin2);
    sc2CombatMoverChoice_t const *mover=sc2_launch_mover(effect,*distance);
    if (effect->mover_count && !mover) {
        fprintf(stderr,"SC2 combat: missile %s has no mover choice for range %.2f\n",effect->id,*distance);
        return false;
    }
    *speed=mover ? mover->speed : effect->speed;
    *flight_time=mover ? mover->flight_time : effect->flight_time;
    *gravity=mover ? mover->gravity : effect->gravity;
    *driver=mover ? mover->driver : effect->mover_driver;
    return true;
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
    uint32_t travel_due=pending->travel_due ? pending->travel_due : pending->next;
    uint32_t duration=travel_due-pending->launch_time;
    float fraction=duration ? (float)(now-pending->launch_time)/(float)duration : 1.0f;
    fraction=MAX(0.0f,MIN(1.0f,fraction));
    vec2_t destination=pending->target_is_point ? pending->target_point : target->s.origin2;
    float target_z=pending->target_is_point ? pending->target_z : target->s.origin.z;
    missile->s.origin2=(vec2_t){pending->launch_origin.x+(destination.x-pending->launch_origin.x)*fraction,
                               pending->launch_origin.y+(destination.y-pending->launch_origin.y)*fraction};
    missile->s.origin.x=missile->s.origin2.x; missile->s.origin.y=missile->s.origin2.y;
    if (pending->mover_driver==SC2_COMBAT_MOVER_BALLISTIC && pending->gravity>0.0f) {
        float seconds=(float)duration/1000.0f;
        missile->s.origin.z=pending->launch_z+(target_z-pending->launch_z)*fraction+
            0.5f*pending->gravity*seconds*seconds*fraction*(1.0f-fraction);
    } else missile->s.origin.z=pending->launch_z+(target_z-pending->launch_z)*fraction;
    if (gi.LinkEntity) gi.LinkEntity(missile);
}
static edict_t *sc2_behavior_subject(edict_t *source,edict_t *target,uint8_t scope) {
    return scope==SC2_COMBAT_SCOPE_SOURCE ? source : target;
}
static void sc2_effect_behavior_apply(edict_t *unit,cstring_t link) {
    if (!unit || !unit->unit.initialized || !link || !*link) return;
    sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(link);
    if (!runtime || !sc2_behavior_valid_for_apply(unit,runtime)) return;
    uint32_t max_stack=runtime->max_stack_count_present ? runtime->max_stack_count : 1u;
    if (!max_stack) return;
    int32_t found=-1;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++) if (!strcmp(unit->unit.behaviors[i].link,link)) { found=(int32_t)i; break; }
    if (found>=0) {
        if ((uint32_t)unit->unit.behaviors[found].count<max_stack) unit->unit.behaviors[found].count++;
    } else if (unit->unit.behavior_n<SC2_UNIT_BEHAVIORS) {
        sc2UnitBehavior_t *behavior=&unit->unit.behaviors[unit->unit.behavior_n++];
        memset(behavior,0,sizeof(*behavior)); snprintf(behavior->link,sizeof(behavior->link),"%s",link); behavior->count=1;
    } else fprintf(stderr,"SC2 combat: behavior capacity exhausted for unit %u\n",unit->s.number);
    if (runtime->duration>0.0f) {
        for (uint32_t i=0;i<unit->unit.behavior_n;i++) if (!strcmp(unit->unit.behaviors[i].link,link))
            unit->unit.behaviors[i].duration=runtime->duration;
    }
    SC2_UnitChanged(unit);
}
static void sc2_effect_behavior_remove(edict_t *unit,cstring_t link) {
    if (!unit || !unit->unit.initialized || !link || !*link) return;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++) if (!strcmp(unit->unit.behaviors[i].link,link)) {
        if (--unit->unit.behaviors[i].count<=0) {
            sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(link);
            memmove(&unit->unit.behaviors[i],&unit->unit.behaviors[i+1],
                    (unit->unit.behavior_n-i-1)*sizeof(unit->unit.behaviors[0]));
            unit->unit.behavior_n--;
            SC2_UnitChanged(unit);
            if (runtime && runtime->final_effect[0])
                sc2_behavior_effect(unit,runtime,runtime->final_effect,gi.GetTime());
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
    return runtime && sc2_behavior_valid_for_apply(unit,runtime);
}
bool SC2_CombatBehaviorRuntimeValid(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime) {
    return sc2_behavior_valid(unit,runtime);
}
bool SC2_CombatBehaviorRuntimeCanApply(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime) {
    return sc2_behavior_valid_for_apply(unit,runtime);
}
bool SC2_CombatBehaviorRuntimeCanRemove(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime) {
    return sc2_behavior_remove_valid(unit,runtime);
}
void SC2_CombatBehaviorApplyUnit(edict_t *unit,cstring_t link) {
    sc2_effect_behavior_apply(unit,link);
}
void SC2_CombatBehaviorRemoveUnit(edict_t *unit,cstring_t link) {
    sc2_effect_behavior_remove(unit,link);
}
static int32_t sc2_vital_property(cstring_t name) {
    static struct { cstring_t name; int32_t property; } const props[]={{"Life",0},{"Energy",4},{"Shields",8}};
    FOR_LOOP(i,SC2_ARRAY_LEN(props)) if (!strcmp(name,props[i].name)) return props[i].property;
    return -1;
}
static void sc2_effect_modify_unit(edict_t *source,edict_t *target,sc2CombatEffect_t const *effect,
                                   sc2CombatExecution_t const *execution) {
    edict_t *unit=sc2_behavior_subject(source,target,effect->behavior_scope);
    if (!unit || !unit->inuse || !unit->unit.initialized) return;
    cstring_t marker_key=sc2_effect_marker_key(effect);
    if (marker_key) sc2_marker_add(unit,marker_key,effect->marker_match_flags,0,0);
    if (effect->modify_flags&SC2_COMBAT_MODIFY_HIDE) {
        unit->unit.states|=1u<<SC2_UNIT_HIDDEN;
        SC2_UnitChanged(unit);
    }
    if (effect->vital_change_present) {
        int32_t property=sc2_vital_property(effect->vital);
        if (property<0) fprintf(stderr,"SC2 combat: ModifyUnit %s has unknown vital '%s'\n",effect->id,effect->vital);
        else if (property==4 && effect->vital_change<0.0f &&
            SC2_UnitProperty(&unit->unit,4)<-effect->vital_change) {
            fprintf(stderr,"SC2 combat: ModifyUnit %s requires %.3f Energy, unit %u has %.3f\n",
                effect->id,-effect->vital_change,unit->s.number,SC2_UnitProperty(&unit->unit,4));
        }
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
static void sc2_effect_transfer_behavior(edict_t *source,edict_t *target,sc2CombatEffect_t const *effect,
                                         sc2CombatExecution_t const *execution) {
    sc2CombatEffectLink_t const *launch_link=NULL;
    for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_TRANSFER_LAUNCH) launch_link=&effect->links[i];
    sc2CombatEffectFrame_t const *launch_frame=launch_link ? sc2_execution_frame(execution,launch_link->id) : NULL;
    if (!launch_link || !launch_frame) {
        fprintf(stderr,"SC2 combat: TransferBehavior %s has no live LaunchUnit context\n",effect->id); return;
    }
    edict_t *launch=sc2_execution_unit(launch_frame,effect->transfer_launch_scope);
    edict_t *impact=sc2_behavior_subject(source,target,effect->transfer_impact_scope);
    if (!launch || !impact || launch==impact || !effect->behavior_id[0]) return;
    sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(effect->behavior_id);
    if (!runtime || !sc2_behavior_valid_for_apply(impact,runtime)) return;
    int32_t launch_index=-1,impact_count=0;
    for (uint32_t i=0;i<launch->unit.behavior_n;i++)
        if (!strcmp(launch->unit.behaviors[i].link,effect->behavior_id)) launch_index=(int32_t)i;
    for (uint32_t i=0;i<impact->unit.behavior_n;i++)
        if (!strcmp(impact->unit.behaviors[i].link,effect->behavior_id)) impact_count=impact->unit.behaviors[i].count;
    if (launch_index<0 || launch->unit.behaviors[launch_index].count<=0) return;
    int32_t count=launch->unit.behaviors[launch_index].count;
    if (count>INT32_MAX-impact_count || (!impact_count && impact->unit.behavior_n>=SC2_UNIT_BEHAVIORS)) {
        fprintf(stderr,"SC2 combat: TransferBehavior %s exceeds destination behavior capacity\n",effect->id); return;
    }
    for (int32_t i=0;i<count;i++) sc2_effect_behavior_apply(impact,effect->behavior_id);
    for (int32_t i=0;i<count;i++) sc2_effect_behavior_remove(launch,effect->behavior_id);
}
static void sc2_effect_issue_order(edict_t *source,edict_t *target,sc2CombatEffect_t const *effect,
                                   sc2CombatExecution_t const *execution) {
    if (!effect->ability_id[0] || !effect->order_unit_scope || !effect->order_target_location) return;
    edict_t *unit=sc2_behavior_subject(source,target,effect->order_unit_scope);
    sc2CombatEffectLink_t const *target_link=NULL;
    for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_ORDER_EFFECT) target_link=&effect->links[i];
    sc2CombatEffectFrame_t const *target_frame=target_link ? sc2_execution_frame(execution,target_link->id) : NULL;
    if (!target_link || !target_frame) {
        fprintf(stderr,"SC2 combat: IssueOrder %s has no live Target effect context\n",effect->id); return;
    }
    edict_t *order_target=NULL;
    vec2_t point={0}; bool is_point=false;
    if (effect->order_target_location==SC2_COMBAT_LOCATION_SOURCE_UNIT ||
        effect->order_target_location==SC2_COMBAT_LOCATION_CASTER_UNIT ||
        effect->order_target_location==SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT ||
        effect->order_target_location==SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT) order_target=sc2_execution_unit(target_frame,SC2_COMBAT_SCOPE_SOURCE);
    else if (effect->order_target_location==SC2_COMBAT_LOCATION_TARGET_UNIT ||
        effect->order_target_location==SC2_COMBAT_LOCATION_TARGET_UNIT_OR_POINT) order_target=sc2_execution_unit(target_frame,SC2_COMBAT_SCOPE_TARGET);
    if (effect->order_target_location==SC2_COMBAT_LOCATION_SOURCE_POINT ||
        effect->order_target_location==SC2_COMBAT_LOCATION_CASTER_POINT) {
        point=target_frame->source_point; is_point=true;
    } else if (effect->order_target_location==SC2_COMBAT_LOCATION_TARGET_POINT ||
        effect->order_target_location==SC2_COMBAT_LOCATION_ORIGIN_POINT) {
        point=target_frame->target_point; is_point=true;
    } else if (!order_target && (effect->order_target_location==SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT ||
        effect->order_target_location==SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT ||
        effect->order_target_location==SC2_COMBAT_LOCATION_TARGET_UNIT_OR_POINT)) {
        point=(effect->order_target_location==SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT ||
            effect->order_target_location==SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT) ?
            target_frame->source_point : target_frame->target_point;
        is_point=true;
    }
    if (!unit || !unit->inuse || !unit->unit.initialized || (!is_point && (!order_target || !order_target->inuse ||
        !order_target->unit.initialized || !SC2_UnitAlive(&order_target->unit)))) return;
    char command[128]; snprintf(command,sizeof(command),"%s,Execute",effect->ability_id);
    sc2OrderKind_t kind=SC2_ORDER_NONE;
    if (!SC2_CommandEnabled(unit,command,&kind) || kind==SC2_ORDER_NONE) {
        fprintf(stderr,"SC2 combat: IssueOrder %s cannot execute '%s' on unit %u\n",
            effect->id,command,unit->s.number); return;
    }
    unit->order.kind=kind;
    if (kind==SC2_ORDER_ATTACK && is_point) return;
    unit->order.target=is_point ? 0u : order_target->s.number;
    unit->order.destination=is_point ? point : order_target->s.origin2;
    unit->order.returning=false;
    if (kind==SC2_ORDER_MOVE || kind==SC2_ORDER_PATROL) SC2_OrderMove(unit,&unit->order.destination);
    SC2_UnitChanged(unit);
}
static void sc2_effect_run_id(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                              edict_t *outer_target,cstring_t id,uint32_t depth,uint32_t due_time,
                              sc2CombatExecution_t *execution);
static void sc2_effect_create_unit(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                                   edict_t *outer_target,sc2CombatEffect_t const *effect,
                                   uint32_t depth,uint32_t due_time,sc2CombatExecution_t *execution) {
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
    vec2_t anchor_point=anchor->s.origin2;
    if (execution && execution->count) {
        sc2CombatEffectFrame_t const *frame=&execution->frames[execution->count-1];
        anchor_point=source_location ? frame->source_point : frame->target_point;
    }
    float dx=anchor_point.x-source->s.origin2.x,dy=anchor_point.y-source->s.origin2.y;
    float length=sqrtf(dx*dx+dy*dy);
    if (length>0.0001f) { dx/=length; dy/=length; } else { dx=cosf(source->s.angle); dy=sinf(source->s.angle); }
    float facing=(effect->create_flags&SC2_COMBAT_CREATE_SET_FACING) ? atan2f(dy,dx) : anchor->s.angle;
    float spawn_offset=0.0f;
    if (effect->create_flags&SC2_COMBAT_CREATE_OFFSET_BY_RADIUS)
        spawn_offset=anchor->unit.radius+SC2_ObjectRadius(&spawned_object);
    bool provide_food=(effect->create_flags&SC2_COMBAT_CREATE_PROVIDE_FOOD)!=0;
    for (uint32_t i=0;i<count;i++) {
        float angle=atan2f(dy,dx)+(count>1 ? (float)(2.0*M_PI*i/count) : 0.0f);
        float x=anchor_point.x+cosf(angle)*spawn_offset;
        float y=anchor_point.y+sinf(angle)*spawn_offset;
        if (effect->create_flags&SC2_COMBAT_CREATE_PLACEMENT) {
            float placed_x=x,placed_y=y;
            if (!SC2_CombatFindPlacement(&spawned_object,x,y,effect->spawn_range,&placed_x,&placed_y)) {
                fprintf(stderr,"SC2 combat: CreateUnit %s has no placement within SpawnRange %.3f\n",
                    effect->id,effect->spawn_range); return;
            }
            x=placed_x; y=placed_y;
        }
        edict_t *created=SC2_ProductionCreateUnit(effect->spawn_unit,(int)source->s.player,x,y,facing,0.0f,provide_food);
        if (!created) { fprintf(stderr,"SC2 combat: CreateUnit %s failed to create '%s'\n",effect->id,effect->spawn_unit); return; }
        if (effect->create_flags&SC2_COMBAT_CREATE_TECH_COMPLETE) created->construction_complete=true;
        for (uint32_t j=0;j<effect->link_count;j++) if (effect->links[j].role==SC2_COMBAT_LINK_SPAWN_EFFECT)
            sc2_effect_run_id(source,created,view,outer_target,effect->links[j].id,depth+1,due_time,execution);
    }
}
static void sc2_effect_run(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                          edict_t *outer_target,sc2CombatEffect_t const *effect,
                          uint32_t depth,uint32_t due_time,sc2CombatExecution_t *execution);
static bool sc2_effect_set_energy_affordable(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                             edict_t *source,edict_t *target,edict_t *outer_target,
                                             uint32_t depth,sc2CombatExecution_t *execution);
static void sc2_effect_run_id(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                              edict_t *outer_target,cstring_t id,uint32_t depth,uint32_t due_time,
                              sc2CombatExecution_t *execution) {
    if (depth>=SC2_COMBAT_DEPTH) {
        if (!sc2_depth_warning) { fprintf(stderr,"SC2 combat: effect graph exceeded depth %u\n",SC2_COMBAT_DEPTH); sc2_depth_warning=true; }
        return;
    }
    sc2CombatEffect_t const *effect=sc2_effect(view,id);
    if (!effect) { fprintf(stderr,"SC2 combat: unresolved runtime effect '%s'\n",id ? id : ""); return; }
    if (!execution || execution->count>=SC2_COMBAT_DEPTH) {
        fprintf(stderr,"SC2 combat: scoped execution context exhausted at '%s'\n",id); return;
    }
    uint8_t const slot=execution->count++;
    vec2_t source_point=source->s.origin2,target_point=target->s.origin2;
    if (execution->has_location_offset) {
        bool const source_location=execution->offset_location==SC2_COMBAT_LOCATION_SOURCE_UNIT ||
            execution->offset_location==SC2_COMBAT_LOCATION_CASTER_UNIT ||
            execution->offset_location==SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT ||
            execution->offset_location==SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT ||
            execution->offset_location==SC2_COMBAT_LOCATION_SOURCE_POINT ||
            execution->offset_location==SC2_COMBAT_LOCATION_CASTER_POINT;
        if (source_location) source_point=execution->location_point;
        /* Periodic offsets name a world point. Child effects consume it as their TargetPoint,
           even when the persistent was authored at SourcePoint. */
        target_point=execution->location_point;
    }
    execution->frames[slot]=(sc2CombatEffectFrame_t){.effect=effect,.source=source->s.number,
        .target=target->s.number,.outer_target=outer_target->s.number,
        .source_identity=sc2_identity(source),.target_identity=sc2_identity(target),
        .outer_identity=sc2_identity(outer_target),.source_point=source_point,.target_point=target_point};
    sc2_effect_run(source,target,view,outer_target,effect,depth,due_time,execution);
    execution->count=slot;
}
static int32_t sc2_effect_switch_index(sc2CombatEffect_t const *effect,edict_t const *source,edict_t const *target,
                                       sc2CombatExecution_t const *execution);
static bool sc2_persistent_instance_active(sc2CombatEffect_t const *effect,edict_t const *source,edict_t const *target) {
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) {
        sc2PendingCombat_t const *pending=&sc2_pending_combat[i];
        if (!pending->kind || strcmp(pending->period_parent,effect->id) || pending->source!=source->s.number ||
            pending->source_identity!=source->combat_identity || pending->target!=target->s.number ||
            pending->target_identity!=target->combat_identity) continue;
        return true;
    }
    return false;
}
static bool sc2_effect_has_active_persistent(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                              edict_t *source,edict_t *target,sc2CombatExecution_t *execution,
                                              uint32_t depth) {
    if (!effect || depth>=SC2_COMBAT_DEPTH) return false;
    if (effect->kind==SC2_COMBAT_PERSISTENT && effect->persist_until_destroyed &&
        sc2_persistent_instance_active(effect,source,target)) return true;
    if (effect->kind==SC2_COMBAT_SWITCH) {
        int32_t selected=sc2_effect_switch_index(effect,source,target,execution);
        return selected>=0 && sc2_effect_has_active_persistent(view,sc2_effect(view,effect->links[selected].id),
            source,target,execution,depth+1);
    }
    if (effect->kind==SC2_COMBAT_SET)
        for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_CHILD &&
            sc2_effect_has_active_persistent(view,sc2_effect(view,effect->links[i].id),source,target,execution,depth+1)) return true;
    return false;
}
static uint8_t sc2_execution_capture_refs(sc2WeaponCombatView_t const *view,
                                          sc2CombatExecution_t const *execution,
                                          sc2CombatEffectFrame_t frames[SC2_COMBAT_DEPTH],bool *overflow) {
    uint8_t count=0;
    if (overflow) *overflow=false;
    if (!execution) return 0;
    for (uint32_t i=0;i<view->effect_count;i++) {
        sc2CombatEffect_t const *effect=&view->effects[i];
        for (uint32_t j=0;j<effect->link_count;j++) {
            uint8_t role=effect->links[j].role;
            cstring_t reference=(role==SC2_COMBAT_LINK_TRANSFER_LAUNCH || role==SC2_COMBAT_LINK_ORDER_EFFECT) ?
                effect->links[j].id : NULL;
            sc2CombatEffectFrame_t const *frame=reference ? sc2_execution_frame(execution,reference) : NULL;
            if (!frame && effect->links[j].predicate_index>=0 && effect->links[j].predicate_index<effect->predicate_count) {
                sc2CombatPredicate_t const *predicate=&effect->predicates[effect->links[j].predicate_index];
                if (predicate->other_effect[0]) frame=sc2_execution_frame(execution,predicate->other_effect);
            }
            if (!frame) continue;
            bool duplicate=false;
            for (uint32_t k=0;k<count;k++) if (frames[k].effect==frame->effect) { duplicate=true; break; }
            if (!duplicate && count<SC2_COMBAT_DEPTH) frames[count++]=*frame;
            else if (!duplicate && overflow) *overflow=true;
        }
        for (uint32_t j=0;j<effect->predicate_count;j++) {
            cstring_t reference=effect->predicates[j].other_effect;
            if (!reference[0]) continue;
            sc2CombatEffectFrame_t const *frame=sc2_execution_frame(execution,reference);
            if (!frame) continue;
            bool duplicate=false;
            for (uint32_t k=0;k<count;k++) if (frames[k].effect==frame->effect) { duplicate=true; break; }
            if (!duplicate && count<SC2_COMBAT_DEPTH) frames[count++]=*frame;
            else if (!duplicate && overflow) *overflow=true;
        }
    }
    return count;
}
static void sc2_pending_release(sc2PendingCombat_t *pending) {
    if (!pending || !pending->kind) return;
    if (pending->marker_key[0] && pending->marker_unit<globals.num_edicts) {
        edict_t *unit=&globals.edicts[pending->marker_unit];
        if (unit->inuse && unit->combat_identity==pending->marker_identity)
            sc2_marker_remove(unit,pending->marker_key,pending->marker_flags,0);
    }
    uint32_t const marker_scope=pending->marker_scope;
    if (pending->execution_frames) gi.MemFree(pending->execution_frames);
    memset(pending,0,sizeof(*pending));
    if (sc2_pending_count) sc2_pending_count--;
    if (!sc2_pending_scope_active(marker_scope)) sc2_marker_release_scope(marker_scope);
}
static int32_t sc2_pending_add(sc2WeaponCombatView_t const *view,edict_t *source,edict_t *target,edict_t *outer_target,
                               cstring_t effect_id,uint32_t next,uint8_t kind,bool cancel_on_retarget,
                               cstring_t period_parent,uint32_t period_index,uint32_t period_count,
                               sc2CombatExecution_t const *execution) {
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) if (!sc2_pending_combat[i].kind) {
        sc2CombatEffectFrame_t frames[SC2_COMBAT_DEPTH];
        bool frame_overflow=false;
        uint8_t const frame_count=sc2_execution_capture_refs(view,execution,frames,&frame_overflow);
        if (frame_overflow) { fprintf(stderr,"SC2 combat: scoped frame capacity %u exhausted for '%s'\n",SC2_COMBAT_DEPTH,effect_id); return -1; }
        sc2CombatEffectFrame_t *frame_copy=NULL;
        if (frame_count) {
            size_t const bytes=(size_t)frame_count*sizeof(*frame_copy);
            frame_copy=gi.MemAlloc((int)bytes);
            if (!frame_copy) { fprintf(stderr,"SC2 combat: cannot retain scoped execution context for '%s'\n",effect_id); return -1; }
            memcpy(frame_copy,frames,bytes);
        }
        uint32_t generation=sc2_next_pending_generation++;
        if (!sc2_next_pending_generation) sc2_next_pending_generation=1;
        if (!generation) generation=sc2_next_pending_generation++;
        sc2_pending_combat[i]=(sc2PendingCombat_t){.effects=view->effects,.effect_count=view->effect_count,
            .generation=generation,.persistent_instance=execution ? execution->persistent_instance : 0,
            .marker_scope=execution ? execution->marker_scope : 0,
            .weapon_marker_present=view->weapon.marker_present && !view->weapon.marker_invalid &&
                view->weapon.marker_match_flags!=0,
            .weapon_marker_flags=view->weapon.marker_match_flags,
            .source=source->s.number,.target=target->s.number,
            .outer_target=outer_target->s.number,.source_identity=sc2_identity(source),.target_identity=sc2_identity(target),
            .outer_identity=sc2_identity(outer_target),.next=next,.kind=kind,
            .order_revision=source->order.revision,
            .source_point=source->s.origin2,.target_point=target->s.origin2,
            .order_target=source->order.target,
            .cancel_on_retarget=cancel_on_retarget,.execution_count=frame_count,.execution_frames=frame_copy};
        snprintf(sc2_pending_combat[i].effect_id,sizeof(sc2_pending_combat[i].effect_id),"%s",effect_id);
        if (sc2_pending_combat[i].weapon_marker_present) {
            cstring_t key=view->weapon.marker_link[0] ? view->weapon.marker_link : view->weapon.id;
            if (key[0]) snprintf(sc2_pending_combat[i].weapon_marker_key,
                sizeof(sc2_pending_combat[i].weapon_marker_key),"%s",key);
            else sc2_pending_combat[i].weapon_marker_present=false;
        }
        if (period_parent) snprintf(sc2_pending_combat[i].period_parent,sizeof(sc2_pending_combat[i].period_parent),"%s",period_parent);
        if (frame_count) memcpy(sc2_pending_combat[i].execution_frames,frames,(size_t)frame_count*sizeof(*frame_copy));
        sc2_pending_combat[i].period_index=period_index;
        sc2_pending_combat[i].period_count=period_count;
        sc2_pending_count++;
        return (int32_t)i;
    }
    fprintf(stderr,"SC2 combat: pending effect capacity %u exhausted\n",SC2_COMBAT_PENDING);
    return -1;
}
static void sc2_pending_attach_effect_marker(sc2PendingCombat_t *pending,edict_t *source,edict_t *target,
                                             sc2CombatEffect_t const *effect) {
    cstring_t key=sc2_effect_marker_key(effect);
    edict_t *unit=sc2_effect_location_unit(source,target,effect->which_location);
    if (!pending || !key || !unit) return;
    sc2_marker_add(unit,key,effect->marker_match_flags,0,0);
    pending->marker_unit=unit->s.number;
    pending->marker_identity=sc2_identity(unit);
    pending->marker_flags=effect->marker_match_flags;
    snprintf(pending->marker_key,sizeof(pending->marker_key),"%s",key);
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
static void sc2_periodic_location_offset(sc2CombatExecution_t *execution,sc2CombatEffect_t const *effect,
                                         edict_t const *source,edict_t const *target,uint32_t ordinal) {
    execution->has_location_offset=false;
    if (!effect->period_count && effect->persist_until_destroyed && effect->periodic_offset_count)
        ordinal%=effect->periodic_offset_count;
    if (ordinal>=effect->periodic_offset_count) return;
    float angle=atan2f(target->s.origin2.y-source->s.origin2.y,target->s.origin2.x-source->s.origin2.x);
    float x=effect->periodic_offsets[ordinal][0],y=effect->periodic_offsets[ordinal][1];
    vec2_t const offset={x*sinf(angle)-y*cosf(angle),-x*cosf(angle)-y*sinf(angle)};
    execution->offset_location=effect->which_location;
    bool const source_location=effect->which_location==SC2_COMBAT_LOCATION_SOURCE_UNIT ||
        effect->which_location==SC2_COMBAT_LOCATION_CASTER_UNIT ||
        effect->which_location==SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT ||
        effect->which_location==SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT ||
        effect->which_location==SC2_COMBAT_LOCATION_SOURCE_POINT ||
        effect->which_location==SC2_COMBAT_LOCATION_CASTER_POINT ||
        effect->which_location==SC2_COMBAT_LOCATION_ORIGIN_POINT;
    vec2_t const base=source_location ? source->s.origin2 : target->s.origin2;
    execution->location_point=(vec2_t){base.x+offset.x,base.y+offset.y};
    execution->has_location_offset=(x!=0.0f || y!=0.0f);
}
static float sc2_persistent_lifetime(sc2CombatEffect_t const *effect) {
    if (effect->duration>0.0f) return effect->duration;
    float lifetime=0.0f;
    if (effect->period_count) {
        for (uint32_t ordinal=0;ordinal<effect->period_count;ordinal++) {
            sc2CombatEffectLink_t const *period=sc2_periodic_link(effect,ordinal,NULL);
            if (period) lifetime+=MAX(0.0f,sc2_period_interval(effect,ordinal,period));
        }
    } else for (uint32_t i=0;i<effect->link_count;i++)
        if (effect->links[i].role==SC2_COMBAT_LINK_PERIODIC)
            lifetime=MAX(lifetime,MAX(0.0f,effect->links[i].time));
    return lifetime;
}
static void sc2_persistent_end(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                               edict_t *outer_target,sc2CombatEffect_t const *effect,
                               uint32_t due,sc2CombatExecution_t *execution) {
    for (uint32_t i=0;i<effect->link_count;i++)
        if (effect->links[i].role==SC2_COMBAT_LINK_FINAL || effect->links[i].role==SC2_COMBAT_LINK_EXPIRE)
            sc2_effect_run_id(source,target,view,outer_target,effect->links[i].id,0,due,execution);
}
static bool sc2_persistent_periodic_allowed(sc2CombatEffect_t const *effect,edict_t const *source,edict_t const *target,
                                             sc2CombatExecution_t const *execution) {
    if (!effect->periodic_validator[0]) return true;
    if (!effect->periodic_validator_supported) {
        fprintf(stderr,"SC2 combat: persistent %s has unsupported periodic validator '%s'\n",effect->id,effect->periodic_validator);
        return false;
    }
    if (effect->periodic_predicate_index<0) return false;
    sc2FilterContext_t context={.execution=execution};
    return sc2_predicate_matches_graph(effect->predicates,effect->predicate_count,
        effect->periodic_predicate_index,source,target,&context,0);
}
static bool sc2_compare_value(float actual,float expected,uint8_t op) {
    switch (op) {
    case SC2_COMPARE_LT: return actual<expected;
    case SC2_COMPARE_LE: return actual<=expected;
    case SC2_COMPARE_EQ: return actual==expected;
    case SC2_COMPARE_NE: return actual!=expected;
    case SC2_COMPARE_GE: return actual>=expected;
    case SC2_COMPARE_GT: return actual>expected;
    default: return false;
    }
}
static uint32_t sc2_behavior_state_mask(cstring_t state) {
    if (!strcmp(state,"Benign")) return SC2_BEHAVIOR_STATE_BENIGN;
    if (!strcmp(state,"Passive")) return SC2_BEHAVIOR_STATE_PASSIVE;
    if (!strcmp(state,"Cloak")) return SC2_BEHAVIOR_STATE_CLOAK;
    if (!strcmp(state,"SuppressEnergy")) return SC2_BEHAVIOR_STATE_SUPPRESS_ENERGY;
    return 0;
}
static bool sc2_unit_has_behavior_state(edict_t const *unit,uint32_t state) {
    if (!unit || !unit->inuse || !unit->unit.initialized || !state) return false;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++) {
        sc2UnitBehavior_t const *active=&unit->unit.behaviors[i];
        if (active->count<=0) continue;
        sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(active->link);
        if (runtime && (runtime->state_flags&state)) return true;
    }
    return false;
}
static bool sc2_weapon_range_matches(edict_t const *source,edict_t const *target) {
    if (!source || !target || !source->inuse || !target->inuse || !source->unit.initialized || !target->unit.initialized) return false;
    float distance=MAX(0.0f,Vector2_distance(&source->s.origin2,&target->s.origin2)-source->unit.radius-target->unit.radius);
    for (uint32_t slot=0;slot<source->unit.weapon_n;slot++) {
        if (!SC2_WeaponSlotEnabled(source,slot)) continue;
        sc2WeaponPresentation_t weapon={0};
        if (!SC2_MapWeaponFields(source->unit.weapons[slot].link,&weapon) || !isfinite(weapon.range) || weapon.range<=0.0f) continue;
        if (distance>=weapon.minimum_range && distance<=weapon.range) return true;
    }
    return false;
}
static bool sc2_predicate_location_point(uint8_t location,edict_t const *source,edict_t const *target,
                                         vec2_t *point) {
    if (!point) return false;
    switch (location) {
    case SC2_COMBAT_LOCATION_SOURCE_UNIT:
    case SC2_COMBAT_LOCATION_CASTER_UNIT:
    case SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT:
    case SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT:
    case SC2_COMBAT_LOCATION_SOURCE_POINT:
    case SC2_COMBAT_LOCATION_CASTER_POINT:
    case SC2_COMBAT_LOCATION_ORIGIN_POINT:
        *point=source->s.origin2; return true;
    case SC2_COMBAT_LOCATION_TARGET_POINT:
    case SC2_COMBAT_LOCATION_TARGET_UNIT:
    case SC2_COMBAT_LOCATION_TARGET_UNIT_OR_POINT:
        *point=target->s.origin2; return true;
    default: return false;
    }
}
static bool sc2_effect_frame_location_point(sc2CombatEffectFrame_t const *frame,uint8_t location,vec2_t *point);
static bool sc2_context_location_point(sc2FilterContext_t const *context,uint8_t location,
                                       edict_t const *source,edict_t const *target,vec2_t *point) {
    sc2CombatExecution_t const *execution=context ? context->execution : NULL;
    if (execution && execution->count)
        return sc2_effect_frame_location_point(&execution->frames[execution->count-1],location,point);
    return sc2_predicate_location_point(location,source,target,point);
}
static bool sc2_effect_frame_location_point(sc2CombatEffectFrame_t const *frame,uint8_t location,vec2_t *point) {
    if (!frame || !point) return false;
    switch (location) {
    case SC2_COMBAT_LOCATION_SOURCE_UNIT:
    case SC2_COMBAT_LOCATION_CASTER_UNIT:
    case SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT:
    case SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT:
    case SC2_COMBAT_LOCATION_SOURCE_POINT:
    case SC2_COMBAT_LOCATION_CASTER_POINT:
    case SC2_COMBAT_LOCATION_ORIGIN_POINT:
        *point=frame->source_point; return true;
    case SC2_COMBAT_LOCATION_TARGET_POINT:
    case SC2_COMBAT_LOCATION_TARGET_UNIT:
    case SC2_COMBAT_LOCATION_TARGET_UNIT_OR_POINT:
        *point=frame->target_point; return true;
    default: return false;
    }
}
static bool sc2_predicate_matches_context(sc2CombatPredicate_t const *predicate,
                                          edict_t const *source,edict_t const *target,
                                          sc2FilterContext_t *context) {
    if (!predicate) return false;
    edict_t const *subject=predicate->scope==SC2_COMBAT_SCOPE_SOURCE ? source : target;
    if (predicate->kind==SC2_COMBAT_PREDICATE_FILTERS)
        return sc2_primary_filter_matches_context(source,subject,predicate->required,predicate->excluded,context);
    if (predicate->kind==SC2_COMBAT_PREDICATE_RADIUS)
        return sc2_compare_value(subject->unit.radius,predicate->value,predicate->compare);
    if (predicate->kind==SC2_COMBAT_PREDICATE_BEHAVIOR_STATE) {
        uint32_t state=sc2_behavior_state_mask(predicate->reference);
        bool present=sc2_unit_has_behavior_state(subject,state);
        return predicate->find_present && !predicate->find ? !present : present;
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_WEAPON_RANGE) {
        edict_t const *range_source=predicate->scope==SC2_COMBAT_SCOPE_SOURCE ? source : target;
        edict_t const *range_target=predicate->other_scope==SC2_COMBAT_SCOPE_SOURCE ? source : target;
        return sc2_weapon_range_matches(range_source,range_target);
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_UNIT_TYPE) {
        if (!predicate->unit_type[0] || predicate->unit_type_mode>SC2_COMBAT_UNIT_TYPE_SELECT_ALIAS) return false;
        bool matches=predicate->unit_type_mode==SC2_COMBAT_UNIT_TYPE_SELECT_ALIAS ?
            SC2_MapUnitTypeAliasMatches(subject->unit.type,predicate->unit_type) :
            !strcmp(subject->unit.type,predicate->unit_type);
        return predicate->find_present && !predicate->find ? !matches : matches;
    }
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
        return sc2_compare_value(count,predicate->value,predicate->compare);
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_MARKER_COUNT) {
        return sc2_compare_value((float)sc2_marker_count(subject,predicate->reference,
            context && context->execution ? context->execution->marker_scope : 0),predicate->value,predicate->compare);
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_VITAL) {
        static struct { cstring_t name; uint8_t index; } const vitals[]={{"Life",0},{"Energy",1},{"Shields",2}};
        FOR_LOOP(i,SC2_ARRAY_LEN(vitals)) if (!strcmp(predicate->reference,vitals[i].name)) {
            sc2Vital_t const *vital=&subject->unit.vitals[vitals[i].index];
            float actual=vital->value;
            if (predicate->vital_value_type==SC2_COMBAT_VITAL_VALUE_FRACTION) {
                if (vital->max_value<=0.0f) return false;
                actual/=vital->max_value;
            }
            return sc2_compare_value(actual,predicate->value,predicate->compare);
        }
        return false;
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_LOCATION_RANGE) {
        vec2_t point,origin=source->s.origin2;
        if (!sc2_context_location_point(context,predicate->location,source,target,&point)) return false;
        if (predicate->other_effect[0]) {
            sc2CombatEffectFrame_t const *frame=sc2_execution_frame(context ? context->execution : NULL,predicate->other_effect);
            if (!sc2_effect_frame_location_point(frame,predicate->other_location,&origin)) return false;
        } else if (predicate->other_location &&
            !sc2_context_location_point(context,predicate->other_location,source,target,&origin)) return false;
        return sc2_compare_value(Vector2_distance(&origin,&point),predicate->value,predicate->compare);
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_CLIFF_LEVEL) {
        vec2_t point; int32_t level=0;
        if (!sc2_context_location_point(context,predicate->location,source,target,&point) ||
            !SC2_MapCliffLevelAtPoint(point.x,point.y,&level)) return false;
        if (predicate->other_effect[0]) return false;
        if (predicate->other_location) {
            vec2_t other_point; int32_t other_level=0;
            if (!sc2_context_location_point(context,predicate->other_location,source,target,&other_point) ||
                !SC2_MapCliffLevelAtPoint(other_point.x,other_point.y,&other_level)) return false;
            return sc2_compare_value((float)(level-other_level),predicate->value,predicate->compare);
        }
        return sc2_compare_value((float)level,predicate->value,predicate->compare);
    }
    if (predicate->kind==SC2_COMBAT_PREDICATE_MISSILE_ACTIVE)
        return target->inuse && target->unit.initialized && SC2_UnitAlive(&target->unit) &&
            (target->unit.target_flags&(1ull<<SC2_TARGET_MISSILE))!=0;
    return false;
}
static int32_t sc2_predicate_evaluate(sc2CombatPredicate_t const *predicates,uint8_t count,int32_t index,
                                      edict_t const *source,edict_t const *target,
                                      sc2FilterContext_t *context,uint32_t depth) {
    if (!predicates || !source || !target || index<0 || index>=count || depth>=SC2_DAMAGE_EFFECTS) return -1;
    sc2FilterContext_t own={0}; if (!context) context=&own;
    sc2CombatPredicate_t const *predicate=&predicates[index];
    if (predicate->kind==SC2_COMBAT_PREDICATE_COMBINE) {
        uint8_t valid_ops=(predicate->combine_op==SC2_COMBAT_PREDICATE_AND ||
            predicate->combine_op==SC2_COMBAT_PREDICATE_OR || predicate->combine_op==SC2_COMBAT_PREDICATE_NOT);
        if (!predicate->child_mask || !valid_ops ||
            (predicate->combine_op==SC2_COMBAT_PREDICATE_NOT && (predicate->child_mask&(predicate->child_mask-1u)))) return -1;
        bool result=predicate->combine_op==SC2_COMBAT_PREDICATE_AND; uint32_t children=0;
        FOR_LOOP(i,count) if (predicate->child_mask&(1u<<i)) {
            int32_t child=sc2_predicate_evaluate(predicates,count,(int32_t)i,source,target,context,depth+1);
            if (child<0) return -1;
            children++;
            if (predicate->combine_op==SC2_COMBAT_PREDICATE_AND) result&=child!=0;
            else if (predicate->combine_op==SC2_COMBAT_PREDICATE_OR) result|=child!=0;
            else result=child==0;
        }
        if (!children) return -1;
        return (predicate->negate ? !result : result) ? 1 : 0;
    }
    bool numeric=predicate->kind==SC2_COMBAT_PREDICATE_RADIUS ||
        predicate->kind==SC2_COMBAT_PREDICATE_BEHAVIOR_COUNT || predicate->kind==SC2_COMBAT_PREDICATE_MARKER_COUNT ||
        predicate->kind==SC2_COMBAT_PREDICATE_VITAL || predicate->kind==SC2_COMBAT_PREDICATE_LOCATION_RANGE ||
        predicate->kind==SC2_COMBAT_PREDICATE_CLIFF_LEVEL;
    if (numeric && (predicate->compare<SC2_COMPARE_LT || predicate->compare>SC2_COMPARE_GT)) return -1;
    if (predicate->kind==SC2_COMBAT_PREDICATE_UNIT_TYPE &&
        (!predicate->unit_type[0] || predicate->unit_type_mode>SC2_COMBAT_UNIT_TYPE_SELECT_ALIAS)) return -1;
    if (predicate->kind==SC2_COMBAT_PREDICATE_BEHAVIOR_STATE &&
        (!predicate->reference[0] || !sc2_behavior_state_mask(predicate->reference) || !predicate->find_present)) return -1;
    if (predicate->kind==SC2_COMBAT_PREDICATE_WEAPON_RANGE &&
        (!predicate->scope || !predicate->other_scope)) return -1;
    if (predicate->kind==SC2_COMBAT_PREDICATE_PLAYER_REQUIREMENT &&
        (!predicate->reference[0] || (!SC2_MapTechRequirementCount(predicate->reference,SC2_TECH_REQ_USE) &&
         !SC2_MapTechRequirementCount(predicate->reference,SC2_TECH_REQ_SHOW)))) return -1;
    if (predicate->kind==SC2_COMBAT_PREDICATE_BEHAVIOR_COUNT && !predicate->reference[0]) return -1;
    if (predicate->kind==SC2_COMBAT_PREDICATE_VITAL && strcmp(predicate->reference,"Life") &&
        strcmp(predicate->reference,"Energy") && strcmp(predicate->reference,"Shields")) return -1;
    if (predicate->kind==SC2_COMBAT_PREDICATE_LOCATION_RANGE || predicate->kind==SC2_COMBAT_PREDICATE_CLIFF_LEVEL) {
        vec2_t point; if (!sc2_context_location_point(context,predicate->location,source,target,&point)) return -1;
        if (predicate->kind==SC2_COMBAT_PREDICATE_CLIFF_LEVEL) {
            int32_t level=0;
            if (predicate->other_effect[0] || !SC2_MapCliffLevelAtPoint(point.x,point.y,&level)) return -1;
            if (predicate->other_location) {
                vec2_t other_point; int32_t other_level=0;
                if (!sc2_context_location_point(context,predicate->other_location,source,target,&other_point) ||
                    !SC2_MapCliffLevelAtPoint(other_point.x,other_point.y,&other_level)) return -1;
            }
        }
    } else if (predicate->kind!=SC2_COMBAT_PREDICATE_FILTERS &&
        predicate->kind!=SC2_COMBAT_PREDICATE_RADIUS && predicate->kind!=SC2_COMBAT_PREDICATE_UNIT_TYPE &&
        predicate->kind!=SC2_COMBAT_PREDICATE_PLAYER_REQUIREMENT &&
        predicate->kind!=SC2_COMBAT_PREDICATE_BEHAVIOR_COUNT && predicate->kind!=SC2_COMBAT_PREDICATE_MARKER_COUNT &&
        predicate->kind!=SC2_COMBAT_PREDICATE_VITAL && predicate->kind!=SC2_COMBAT_PREDICATE_MISSILE_ACTIVE &&
        predicate->kind!=SC2_COMBAT_PREDICATE_BEHAVIOR_STATE && predicate->kind!=SC2_COMBAT_PREDICATE_WEAPON_RANGE) return -1;
    bool matches=sc2_predicate_matches_context(predicate,source,target,context);
    return (predicate->negate ? !matches : matches) ? 1 : 0;
}
static bool sc2_predicate_matches_graph(sc2CombatPredicate_t const *predicates,uint8_t count,int32_t index,
                                        edict_t const *source,edict_t const *target,sc2FilterContext_t *context,uint32_t depth) {
    return sc2_predicate_evaluate(predicates,count,index,source,target,context,depth)==1;
}
static bool sc2_effect_predicate_matches(sc2CombatEffect_t const *effect,sc2CombatEffectLink_t const *link,
                                         edict_t const *source,edict_t const *target,
                                         sc2CombatExecution_t const *execution) {
    if (link->predicate_index<0 || link->predicate_index>=effect->predicate_count) return false;
    sc2FilterContext_t context={.execution=execution};
    return sc2_predicate_matches_graph(effect->predicates,effect->predicate_count,link->predicate_index,source,target,&context,0);
}
static uint32_t sc2_destroy_persistent(edict_t *source,edict_t *target,sc2CombatEffect_t const *destroy) {
    if (!source || !target || !destroy || !destroy->destroy_effect[0] || !destroy->destroy_count) return 0;
    edict_t *owner=destroy->destroy_owner_scope==SC2_COMBAT_SCOPE_SOURCE ? source : target;
    vec2_t point;
    if (!owner || !sc2_predicate_location_point(destroy->destroy_location,source,target,&point)) return 0;
    uint32_t removed=0;
    for (uint32_t i=0;i<SC2_COMBAT_PENDING && removed<destroy->destroy_count;i++) {
        sc2PendingCombat_t *pending=&sc2_pending_combat[i];
        if (!pending->kind || strcmp(pending->period_parent,destroy->destroy_effect) ||
            (pending->kind!=SC2_PENDING_PERIODIC && pending->kind!=SC2_PENDING_EFFECT && pending->kind!=SC2_PENDING_EXPIRE &&
             pending->kind!=SC2_PENDING_FINAL && pending->kind!=SC2_PENDING_CHANNEL)) continue;
        if (pending->source>=globals.num_edicts) continue;
        edict_t *pending_owner=&globals.edicts[pending->source];
        if (!pending_owner->inuse || pending_owner->combat_identity!=pending->source_identity ||
            pending_owner->s.player!=owner->s.player) continue;
        if (pending->target>=globals.num_edicts) continue;
        edict_t *pending_target=&globals.edicts[pending->target];
        if (!pending_target->inuse || pending_target->combat_identity!=pending->target_identity) continue;
        vec2_t const *pending_point=(destroy->destroy_location==SC2_COMBAT_LOCATION_TARGET_POINT ||
            destroy->destroy_location==SC2_COMBAT_LOCATION_TARGET_UNIT ||
            destroy->destroy_location==SC2_COMBAT_LOCATION_TARGET_UNIT_OR_POINT) ? &pending->target_point : &pending->source_point;
        if (fabsf(point.x-pending_point->x)>0.001f || fabsf(point.y-pending_point->y)>0.001f) continue;
        uint32_t const instance=pending->persistent_instance,generation=pending->generation;
        sc2PendingCombat_t saved=*pending;
        sc2CombatEffectFrame_t saved_frames[SC2_COMBAT_DEPTH];
        if (saved.execution_count) memcpy(saved_frames,saved.execution_frames,(size_t)saved.execution_count*sizeof(*saved_frames));
        sc2WeaponCombatView_t pending_view=sc2_pending_view(&saved);
        sc2CombatEffect_t const *persistent=sc2_effect(&pending_view,destroy->destroy_effect);
        sc2CombatExecution_t execution={.count=saved.execution_count,.persistent_instance=instance,
            .marker_scope=saved.marker_scope};
        if (saved.execution_count) memcpy(execution.frames,saved_frames,(size_t)saved.execution_count*sizeof(*saved_frames));
        for (uint32_t j=0;j<SC2_COMBAT_PENDING;j++) {
            sc2PendingCombat_t *member=&sc2_pending_combat[j];
            if (!member->kind || strcmp(member->period_parent,destroy->destroy_effect) ||
                member->source!=saved.source || member->source_identity!=saved.source_identity ||
                member->target!=saved.target || member->target_identity!=saved.target_identity ||
                (instance ? member->persistent_instance!=instance : member->generation!=generation)) continue;
            if (member->marker_key[0] && member->marker_unit<globals.num_edicts) {
                edict_t *marker_unit=&globals.edicts[member->marker_unit];
                if (marker_unit->inuse && marker_unit->combat_identity==member->marker_identity)
                    sc2_marker_remove(marker_unit,member->marker_key,member->marker_flags,0);
            }
            sc2_pending_projectile_remove(member);
            sc2_pending_release(member);
        }
        edict_t *saved_outer=saved.outer_target<globals.num_edicts ? &globals.edicts[saved.outer_target] : NULL;
        if (saved_outer && (!saved_outer->inuse || saved_outer->combat_identity!=saved.outer_identity)) saved_outer=NULL;
        if (persistent && pending_owner->inuse && pending_target->inuse && saved_outer)
            sc2_persistent_end(pending_owner,pending_target,&pending_view,saved_outer,persistent,gi.GetTime(),&execution);
                sc2_persistent_marker_remove(&pending_view,destroy->destroy_effect,pending_owner,pending_target,0);
        removed++;
    }
    return removed;
}
static int32_t sc2_effect_switch_index(sc2CombatEffect_t const *effect,edict_t const *source,edict_t const *target,
                                       sc2CombatExecution_t const *execution) {
    for (uint32_t i=0;i<effect->link_count;i++) {
        sc2CombatEffectLink_t const *link=&effect->links[i];
        if (link->role==SC2_COMBAT_LINK_SWITCH_CASE && sc2_effect_predicate_matches(effect,link,source,target,execution)) return (int32_t)i;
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
                          uint32_t depth,uint32_t due_time,sc2CombatExecution_t *execution) {
    if (!effect || depth>=SC2_COMBAT_DEPTH || !source->inuse || !target->inuse) return;
    bool target_alive=SC2_UnitAlive(&target->unit);
    bool source_only=(effect->kind==SC2_COMBAT_DAMAGE && effect->damage.kill &&
        (effect->impact_location==SC2_COMBAT_LOCATION_SOURCE_UNIT || effect->impact_location==SC2_COMBAT_LOCATION_CASTER_UNIT ||
         effect->impact_location==SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT || effect->impact_location==SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT)) ||
        ((effect->kind==SC2_COMBAT_APPLY_BEHAVIOR || effect->kind==SC2_COMBAT_REMOVE_BEHAVIOR) &&
         effect->behavior_scope==SC2_COMBAT_SCOPE_SOURCE) ||
        (effect->kind==SC2_COMBAT_MODIFY_UNIT && effect->behavior_scope==SC2_COMBAT_SCOPE_SOURCE);
    if (!target_alive && effect->kind!=SC2_COMBAT_SET && !source_only) return;
    if (!effect->effect_predicate_supported) return;
    if (effect->effect_predicate_weapon_filters && !sc2_primary_filter_matches(source,target,
        view->weapon.target_required,view->weapon.target_excluded)) return;
    if (effect->effect_predicate_index>=0 &&
        !sc2_predicate_matches_graph(effect->predicates,effect->predicate_count,effect->effect_predicate_index,
                                    source,target,&(sc2FilterContext_t){.execution=execution},0)) return;
    if (effect->kind==SC2_COMBAT_SET &&
        !sc2_effect_set_energy_affordable(view,effect,source,target,outer_target,depth,execution)) return;
    if (!sc2_primary_filter_matches(source,source,effect->source_required,effect->source_excluded)) return;
    bool cached_target_filters=execution && execution->weapon_target_validated &&
        execution->validated_target==target->s.number && execution->validated_identity==target->combat_identity &&
        (effect->primary_required&~execution->validated_required)==0 &&
        (effect->primary_excluded&~execution->validated_excluded)==0;
    if (effect->primary_required || effect->primary_excluded) {
        if (!cached_target_filters && !sc2_primary_filter_matches(source,target,effect->primary_required,effect->primary_excluded)) return;
    }
    if (!source_only && SC2_UnitHidden(&target->unit) && !(effect->primary_required&(1ull<<SC2_TARGET_HIDDEN)) &&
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
            if (view->weapon.marker_present && !view->weapon.marker_invalid &&
                view->weapon.marker_match_flags) {
                cstring_t key=view->weapon.marker_link[0] ? view->weapon.marker_link : view->weapon.id;
                if (key[0]) sc2_marker_add(target,key,view->weapon.marker_match_flags,0,
                    execution ? execution->marker_scope : 0);
            }
        }
    } else if (effect->kind==SC2_COMBAT_SET) {
        for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_CHILD)
            sc2_effect_run_id(source,target,view,outer_target,effect->links[i].id,depth+1,due_time,execution);
    } else if (effect->kind==SC2_COMBAT_SWITCH) {
        int32_t selected=sc2_effect_switch_index(effect,source,target,execution);
        if (selected>=0) {
            sc2CombatEffectLink_t const *link=&effect->links[selected];
            sc2_effect_run_id(source,target,view,outer_target,link->id,depth+1,due_time,execution);
            if (link->role==SC2_COMBAT_LINK_SWITCH_CASE && (link->flags&1u))
                for (uint32_t i=(uint32_t)selected+1;i<effect->link_count;i++) {
                    sc2CombatEffectLink_t const *next=&effect->links[i];
                    if (next->role!=SC2_COMBAT_LINK_SWITCH_CASE) break;
                    if (sc2_effect_predicate_matches(effect,next,source,target,execution))
                        sc2_effect_run_id(source,target,view,outer_target,next->id,depth+1,due_time,execution);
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
        if (execution && execution->count) {
            sc2CombatEffectFrame_t const *frame=&execution->frames[execution->count-1];
            center=source_location ? frame->source_point : frame->target_point;
        }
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
                sc2_effect_run_id(source,candidate,view,outer_target,area->id,depth+1,due_time,execution);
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
        bool cancel_on_retarget=effect->channeled;
        uint32_t start=due_time+(uint32_t)(MAX(0.0f,effect->initial_delay)*1000.0f);
        uint32_t count=effect->period_count ? effect->period_count : 1;
        if (count>4096) { fprintf(stderr,"SC2 combat: persistent %s PeriodCount %u exceeds 4096\n",effect->id,count); return; }
        uint32_t old_instance=execution->persistent_instance;
        uint32_t instance=sc2_next_persistent_instance++;
        if (!sc2_next_persistent_instance) sc2_next_persistent_instance=1;
        if (!instance) instance=sc2_next_persistent_instance++;
        execution->persistent_instance=instance;
        if (effect->persist_until_destroyed)
            (void)sc2_pending_add(view,source,target,outer_target,"",now+(uint32_t)INT32_MAX,
                SC2_PENDING_CHANNEL,effect->channeled,effect->id,0,0,execution);
        sc2CombatEffectLink_t const *first_period=NULL;
        for (uint32_t i=0;i<effect->link_count;i++) {
            sc2CombatEffectLink_t const *link=&effect->links[i];
            if (link->role==SC2_COMBAT_LINK_INITIAL) {
                if ((int32_t)(now-start)>=0) sc2_effect_run_id(source,target,view,outer_target,link->id,depth+1,start,execution);
                else (void)sc2_pending_add(view,source,target,outer_target,link->id,start,SC2_PENDING_EFFECT,cancel_on_retarget,effect->id,0,0,execution);
            }
            else if (link->role==SC2_COMBAT_LINK_PERIODIC && (!first_period || link->index<first_period->index)) first_period=link;
        }
        if (first_period && !effect->period_count) {
            for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_PERIODIC) {
                sc2CombatEffectLink_t const *period=&effect->links[i];
                float interval=sc2_period_interval(effect,period->index,period);
                (void)sc2_pending_add(view,source,target,outer_target,period->id,
                    start+(uint32_t)(MAX(0.0f,interval)*1000.0f),SC2_PENDING_PERIODIC,cancel_on_retarget,
                    effect->id,period->index,effect->persist_until_destroyed ? UINT32_MAX : 0u,execution);
            }
        } else if (first_period) {
            float first_interval=sc2_period_interval(effect,0,first_period);
            uint32_t first_due=start+(uint32_t)(MAX(0.0f,first_interval)*1000.0f);
            if (first_interval<=0.0f && (int32_t)(now-start)>=0) {
                bool old_has_offset=execution->has_location_offset;
                uint8_t old_offset_location=execution->offset_location;
                vec2_t old_location_point=execution->location_point;
                sc2_periodic_location_offset(execution,effect,source,target,0);
                if (sc2_persistent_periodic_allowed(effect,source,target,execution))
                    sc2_effect_run_id(source,target,view,outer_target,first_period->id,depth+1,start,execution);
                execution->has_location_offset=old_has_offset;
                execution->offset_location=old_offset_location;
                execution->location_point=old_location_point;
                if (count>1) {
                    sc2CombatEffectLink_t const *next_link=sc2_periodic_link(effect,1,NULL);
                    if (!next_link) fprintf(stderr,"SC2 combat: %s has no periodic effect at index 1\n",effect->id);
                    else (void)sc2_pending_add(view,source,target,outer_target,next_link->id,
                        start+(uint32_t)(MAX(0.0f,sc2_period_interval(effect,1,next_link))*1000.0f),
                        SC2_PENDING_PERIODIC,cancel_on_retarget,effect->id,1,count,execution);
                }
            } else {
                (void)sc2_pending_add(view,source,target,outer_target,first_period->id,first_due,
                    SC2_PENDING_PERIODIC,cancel_on_retarget,effect->id,0,count>1 ? count : 0,execution);
            }
        }
        float lifetime=sc2_persistent_lifetime(effect);
        if (!effect->persist_until_destroyed) for (uint32_t i=0;i<effect->link_count;i++)
            if (effect->links[i].role==SC2_COMBAT_LINK_EXPIRE || effect->links[i].role==SC2_COMBAT_LINK_FINAL) {
            cstring_t finish=effect->links[i].id;
            uint8_t finish_kind=effect->links[i].role==SC2_COMBAT_LINK_FINAL ? SC2_PENDING_FINAL : SC2_PENDING_EXPIRE;
            uint32_t expire_due=start+(uint32_t)((lifetime+MAX(0.0f,effect->expire_delay))*1000.0f);
            if ((int32_t)(now-expire_due)>=0) sc2_effect_run_id(source,target,view,outer_target,finish,depth+1,expire_due,execution);
            else (void)sc2_pending_add(view,source,target,outer_target,finish,expire_due,
                finish_kind,cancel_on_retarget,effect->id,0,0,execution);
        }
        cstring_t marker_key=sc2_effect_marker_key(effect);
        uint32_t marker_expires=effect->persist_until_destroyed ? 0u :
            start+(uint32_t)((lifetime+MAX(0.0f,effect->expire_delay))*1000.0f);
        if (marker_key && (effect->persist_until_destroyed || !lifetime || (int32_t)(now-marker_expires)<0))
            sc2_marker_add(sc2_effect_location_unit(source,target,effect->which_location),marker_key,
                effect->marker_match_flags,lifetime ? marker_expires : 0,0);
        execution->persistent_instance=old_instance;
    } else if (effect->kind==SC2_COMBAT_APPLY_BEHAVIOR) {
        sc2_effect_behavior_apply(sc2_behavior_subject(source,target,effect->behavior_scope),effect->behavior_id);
    } else if (effect->kind==SC2_COMBAT_REMOVE_BEHAVIOR) {
        sc2_effect_behavior_remove(sc2_behavior_subject(source,target,effect->behavior_scope),effect->behavior_id);
    } else if (effect->kind==SC2_COMBAT_USE_MAGAZINE) {
        (void)SC2_MagazineUse(source,target,view,effect,due_time);
    } else if (effect->kind==SC2_COMBAT_RELEASE_MAGAZINE) {
        (void)SC2_MagazineRelease(source,target,view,effect,due_time);
    } else if (effect->kind==SC2_COMBAT_MODIFY_UNIT) {
        sc2_effect_modify_unit(source,target,effect,execution);
    } else if (effect->kind==SC2_COMBAT_CREATE_UNIT) {
        sc2_effect_create_unit(source,target,view,outer_target,effect,depth,due_time,execution);
    } else if (effect->kind==SC2_COMBAT_TRANSFER_BEHAVIOR) {
        sc2_effect_transfer_behavior(source,target,effect,execution);
    } else if (effect->kind==SC2_COMBAT_ISSUE_ORDER) {
        sc2_effect_issue_order(source,target,effect,execution);
    } else if (effect->kind==SC2_COMBAT_DESTROY_PERSISTENT) {
        (void)sc2_destroy_persistent(source,target,effect);
    } else if (effect->kind==SC2_COMBAT_LAUNCH_MISSILE) {
#ifdef BZ_TESTS
        if (sc2_test_launch_count<UINT32_MAX) sc2_test_launch_count++;
#endif
        cstring_t impact=NULL;
        for (uint32_t i=0;i<effect->link_count;i++) {
            if (effect->links[i].role==SC2_COMBAT_LINK_LAUNCH)
                sc2_effect_run_id(source,target,view,outer_target,effect->links[i].id,depth+1,due_time,execution);
            else if (effect->links[i].role==SC2_COMBAT_LINK_IMPACT) impact=effect->links[i].id;
        }
        if (impact) {
            float distance=0.0f,speed=0.0f,flight_time=0.0f,gravity=0.0f; uint8_t driver=0;
            if (!sc2_launch_motion(effect,source,target,&distance,&speed,&flight_time,&gravity,&driver)) return;
            float travel=flight_time>0.0f ? flight_time :
                (speed>0.0f ? distance/speed : sc2_projectile_lifetime(effect->ammo_unit));
            if (!(travel>=0.0f) || !isfinite(travel) || (speed<=0.0f && flight_time<=0.0f)) {
                fprintf(stderr,"SC2 combat: missile %s has invalid selected mover speed %.3f\n",effect->id,speed); return;
            }
            int32_t projectile_mode=sc2_launch_projectile_entity_mode(effect);
            if (projectile_mode<0) return;
            edict_t *missile=projectile_mode ? sc2_projectile_spawn(source,effect->ammo_unit) : NULL;
            if (projectile_mode && !missile) return;
            int32_t pending=sc2_pending_add(view,source,target,outer_target,impact,due_time+(uint32_t)(travel*1000.0f),
                SC2_PENDING_IMPACT,effect->channeled,NULL,0,0,execution);
            if (pending<0) sc2_projectile_remove(missile);
            else {
                sc2PendingCombat_t *record=&sc2_pending_combat[pending];
                if (missile) { record->projectile=missile->s.number; record->projectile_identity=missile->combat_identity; }
                record->launch_time=due_time; record->launch_origin=source->s.origin2;
                record->target_point=target->s.origin2;
                record->target_is_point=effect->impact_location==SC2_COMBAT_LOCATION_TARGET_POINT;
                record->launch_z=source->s.origin.z; record->target_z=target->s.origin.z;
                record->gravity=gravity; record->mover_driver=driver;
                for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_FINAL)
                    snprintf(record->finish_effect,sizeof(record->finish_effect),"%s",effect->links[i].id);
                sc2_pending_attach_effect_marker(record,source,target,effect);
            }
        } else if (effect->impact_optional) {
            float distance=0.0f,speed=0.0f,flight_time=0.0f,gravity=0.0f; uint8_t driver=0;
            if (!sc2_launch_motion(effect,source,target,&distance,&speed,&flight_time,&gravity,&driver)) return;
            float lifetime=sc2_projectile_lifetime(effect->ammo_unit);
            float travel=flight_time>0.0f ? flight_time :
                (speed>0.0f ? distance/speed : lifetime);
            float projectile_lifetime=lifetime>0.0f ? lifetime : travel;
            if (!(travel>=0.0f) || !isfinite(travel) || (speed<=0.0f && flight_time<=0.0f)) {
                fprintf(stderr,"SC2 combat: optional missile %s has invalid selected mover speed\n",effect->id); return;
            }
            int32_t projectile_mode=sc2_launch_projectile_entity_mode(effect);
            if (projectile_mode<0) return;
            edict_t *missile=projectile_mode ? sc2_projectile_spawn(source,effect->ammo_unit) : NULL;
            if (projectile_mode && !missile) return;
            int32_t pending=sc2_pending_add(view,source,target,outer_target,"",
                due_time+(uint32_t)(projectile_lifetime*1000.0f),SC2_PENDING_MISSILE_LIFETIME,
                effect->channeled,NULL,0,0,execution);
            if (pending<0) sc2_projectile_remove(missile);
            else {
                sc2PendingCombat_t *record=&sc2_pending_combat[pending];
                if (missile) { record->projectile=missile->s.number; record->projectile_identity=missile->combat_identity; }
                record->launch_time=due_time; record->launch_origin=source->s.origin2;
                record->target_point=target->s.origin2;
                record->target_is_point=effect->impact_location==SC2_COMBAT_LOCATION_TARGET_POINT;
                record->travel_due=due_time+(uint32_t)(travel*1000.0f);
                record->launch_z=source->s.origin.z; record->target_z=target->s.origin.z;
                record->gravity=gravity; record->mover_driver=driver;
                for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_FINAL)
                    snprintf(record->finish_effect,sizeof(record->finish_effect),"%s",effect->links[i].id);
                sc2_pending_attach_effect_marker(record,source,target,effect);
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
    sc2CombatExecution_t execution={.marker_scope=sc2_weapon_marker_scope(view)};
    sc2_effect_run_id(source,target,view,outer_target,effect_id,0,due_time,&execution);
    if (!sc2_pending_scope_active(execution.marker_scope)) sc2_marker_release_scope(execution.marker_scope);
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
    if (!SC2_WeaponCanTarget(source,target,&view)) return;
    sc2CombatExecution_t execution={.marker_scope=sc2_weapon_marker_scope(&view),
        .weapon_target_validated=true,.validated_target=target->s.number,
        .validated_identity=sc2_identity(target),.validated_required=view.weapon.target_required,
        .validated_excluded=view.weapon.target_excluded};
    if (sc2_effect_has_active_persistent(&view,sc2_effect(&view,view.weapon.effect),source,target,&execution,0)) {
        sc2_marker_release_scope(execution.marker_scope); return;
    }
    sc2_effect_run_id(source,target,&view,target,view.weapon.effect,0,gi.GetTime(),&execution);
    if (!sc2_pending_scope_active(execution.marker_scope)) sc2_marker_release_scope(execution.marker_scope);
}
bool SC2_WeaponCanTarget(edict_t const *source,edict_t const *target,sc2WeaponCombatView_t const *view) {
    if (!source || !target || !view || !view->effects) return false;
    if (SC2_UnitHidden(&target->unit) && !(view->weapon.target_required&(1ull<<SC2_TARGET_HIDDEN))) return false;
    if (!sc2_primary_filter_matches(source,target,view->weapon.target_required,view->weapon.target_excluded)) return false;
    sc2CombatExecution_t context={0};
    return sc2_effect_targetable(view,sc2_effect(view,view->weapon.effect),source,target,0,&context);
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
    bool const resolved=SC2_MapWeaponCombat(link,view);
    if (resolved && view->weapon.effect[0] && view->effect_count) return (!view->weapon.require_enabled_attack_ability || SC2_AttackCommandEnabled(source)) &&
        SC2_WeaponCanTarget(source,target,view);
    sc2WeaponPresentation_t fields=resolved ? view->weapon : (sc2WeaponPresentation_t){0};
    if (!resolved && !SC2_MapWeaponFields(link,&fields)) return false;
    if (!fields.effect_authored || fields.effect[0] ||
        !SC2_MagazineCanAttack(source,target,slot)) return false;
    memset(view,0,sizeof(*view)); view->weapon=fields;
    if (fields.require_enabled_attack_ability && !SC2_AttackCommandEnabled(source)) return false;
    if (SC2_UnitHidden(&target->unit) && !(fields.target_required&(1ull<<SC2_TARGET_HIDDEN))) return false;
    return sc2_primary_filter_matches(source,target,fields.target_required,fields.target_excluded);
}
bool SC2_WeaponSlotCanAcquire(edict_t const *source,edict_t const *target,uint32_t slot,
                              sc2WeaponCombatView_t *view) {
    if (!SC2_WeaponSlotCanTarget(source,target,slot,view)) return false;
    if (view->effects && view->weapon.effect[0] && view->effect_count) return SC2_WeaponCanAcquire(source,target,view);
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
static bool sc2_behavior_valid_phase(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime,bool applying) {
    if (!unit || !unit->inuse || !runtime || !sc2_requirement_list_allows(unit,runtime->requirements,runtime->requirement_count) ||
        (runtime->validator_count && !runtime->validators_supported)) return false;
    for (uint32_t i=0;i<runtime->validator_count;i++) {
        uint8_t phase=runtime->validator_phase[i];
        if (phase==SC2_BEHAVIOR_VALIDATOR_REMOVE ||
            (!applying && phase==SC2_BEHAVIOR_VALIDATOR_APPLY) ||
            (applying && phase==SC2_BEHAVIOR_VALIDATOR_DISABLE)) continue;
        if (!sc2_predicate_matches_graph(runtime->predicates,runtime->predicate_count,
                runtime->validator_predicate_index[i],unit,unit,NULL,0)) return false;
    }
    return true;
}
static bool sc2_behavior_valid(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime) {
    return sc2_behavior_valid_phase(unit,runtime,false);
}
static bool sc2_behavior_valid_for_apply(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime) {
    return sc2_behavior_valid_phase(unit,runtime,true);
}
static bool sc2_behavior_remove_valid(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime) {
    if (!unit || !unit->inuse || !runtime || !sc2_requirement_list_allows(unit,runtime->requirements,runtime->requirement_count) ||
        (runtime->validator_count && !runtime->validators_supported)) return false;
    for (uint32_t i=0;i<runtime->validator_count;i++)
        if (runtime->validator_phase[i]==SC2_BEHAVIOR_VALIDATOR_REMOVE &&
            !sc2_predicate_matches_graph(runtime->predicates,runtime->predicate_count,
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
static bool sc2_effect_targetable_body(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                       edict_t const *source,edict_t const *target,uint32_t depth,
                                       sc2CombatExecution_t *execution) {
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
                                    source,target,&(sc2FilterContext_t){.execution=execution},0))) return false;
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
    if (effect->kind==SC2_COMBAT_DESTROY_PERSISTENT)
        return effect->destroy_effect[0] && effect->destroy_count>0 && effect->destroy_owner_scope && effect->destroy_location;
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
        int32_t selected=sc2_effect_switch_index(effect,source,target,execution);
        if (selected<0) return false;
        sc2CombatEffectLink_t const *link=&effect->links[selected];
        if (sc2_effect_targetable(view,sc2_effect(view,link->id),source,target,depth+1,execution)) return true;
        if (link->role==SC2_COMBAT_LINK_SWITCH_CASE && (link->flags&1u))
            for (uint32_t i=(uint32_t)selected+1;i<effect->link_count;i++) {
                sc2CombatEffectLink_t const *next=&effect->links[i];
                if (next->role!=SC2_COMBAT_LINK_SWITCH_CASE) break;
                if (sc2_effect_predicate_matches(effect,next,source,target,execution) &&
                    sc2_effect_targetable(view,sc2_effect(view,next->id),source,target,depth+1,execution)) return true;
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
            (effect->kind==SC2_COMBAT_PERSISTENT && (role==SC2_COMBAT_LINK_EXPIRE || role==SC2_COMBAT_LINK_FINAL)) ||
            (effect->kind==SC2_COMBAT_LAUNCH_MISSILE && (role==SC2_COMBAT_LINK_IMPACT || role==SC2_COMBAT_LINK_LAUNCH));
        if (relevant && sc2_effect_targetable(view,sc2_effect(view,effect->links[i].id),source,target,depth+1,execution)) return true;
    }
    return effect->kind==SC2_COMBAT_LAUNCH_MISSILE && effect->impact_optional;
}
static bool sc2_effect_targetable(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                  edict_t const *source,edict_t const *target,uint32_t depth,
                                  sc2CombatExecution_t *execution) {
    if (!execution || execution->count>=SC2_COMBAT_DEPTH) return false;
    uint8_t slot=execution->count;
    execution->frames[slot]=(sc2CombatEffectFrame_t){.effect=effect,.source=source->s.number,
        .target=target->s.number,.outer_target=target->s.number,.source_identity=source->combat_identity,
        .target_identity=target->combat_identity,.outer_identity=target->combat_identity,
        .source_point=source->s.origin2,.target_point=target->s.origin2};
    execution->count++;
    bool result=sc2_effect_targetable_body(view,effect,source,target,depth,execution);
    execution->count=slot;
    return result;
}
static bool sc2_effect_energy_costs(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                    edict_t *source,edict_t *target,edict_t *outer_target,uint32_t depth,
                                    sc2CombatExecution_t *execution,float *source_cost,float *target_cost) {
    if (!effect || depth>=SC2_COMBAT_DEPTH) return true;
    if (effect->kind==SC2_COMBAT_MODIFY_UNIT && effect->vital_change_present &&
        !strcmp(effect->vital,"Energy") && effect->vital_change<0.0f) {
        float *cost=effect->behavior_scope==SC2_COMBAT_SCOPE_SOURCE ? source_cost : target_cost;
        *cost+=-effect->vital_change;
        return isfinite(*cost);
    }
    if (effect->kind==SC2_COMBAT_SET) {
        for (uint32_t i=0;i<effect->link_count;i++) {
            sc2CombatEffectLink_t const *link=&effect->links[i];
            if (link->role!=SC2_COMBAT_LINK_CHILD) continue;
            sc2CombatEffect_t const *child=sc2_effect(view,link->id);
            if (sc2_effect_has_energy_cost(view,child,depth+1) &&
                sc2_effect_targetable(view,child,source,target,depth+1,execution) &&
                !sc2_effect_energy_costs(view,child,source,target,outer_target,depth+1,execution,
                                         source_cost,target_cost)) return false;
        }
    } else if (effect->kind==SC2_COMBAT_SWITCH) {
        int32_t selected=sc2_effect_switch_index(effect,source,target,execution);
        if (selected>=0) for (uint32_t i=(uint32_t)selected;i<effect->link_count;i++) {
            sc2CombatEffectLink_t const *link=&effect->links[i];
            if (i!=(uint32_t)selected && (effect->links[i-1].flags&1u)==0) break;
            if (link->role!=SC2_COMBAT_LINK_SWITCH_CASE && link->role!=SC2_COMBAT_LINK_SWITCH_DEFAULT) break;
            sc2CombatEffect_t const *child=sc2_effect(view,link->id);
            if (sc2_effect_has_energy_cost(view,child,depth+1) &&
                sc2_effect_targetable(view,child,source,target,depth+1,execution) &&
                !sc2_effect_energy_costs(view,child,source,target,outer_target,depth+1,execution,
                                         source_cost,target_cost)) return false;
        }
    }
    return true;
}
static bool sc2_effect_has_energy_cost(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                       uint32_t depth) {
    if (!effect || depth>=SC2_COMBAT_DEPTH) return false;
    if (effect->kind==SC2_COMBAT_MODIFY_UNIT && effect->vital_change_present &&
        !strcmp(effect->vital,"Energy") && effect->vital_change<0.0f) return true;
    for (uint32_t i=0;i<effect->link_count;i++) {
        uint8_t const role=effect->links[i].role;
        bool const descends=(effect->kind==SC2_COMBAT_SET && role==SC2_COMBAT_LINK_CHILD) ||
            (effect->kind==SC2_COMBAT_SWITCH &&
                (role==SC2_COMBAT_LINK_SWITCH_CASE || role==SC2_COMBAT_LINK_SWITCH_DEFAULT));
        if (descends && sc2_effect_has_energy_cost(view,sc2_effect(view,effect->links[i].id),depth+1)) return true;
    }
    return false;
}
static bool sc2_effect_set_energy_affordable(sc2WeaponCombatView_t const *view,sc2CombatEffect_t const *effect,
                                             edict_t *source,edict_t *target,edict_t *outer_target,
                                             uint32_t depth,sc2CombatExecution_t *execution) {
    if (!sc2_effect_has_energy_cost(view,effect,depth)) return true;
    float source_cost=0.0f,target_cost=0.0f;
    if (!sc2_effect_energy_costs(view,effect,source,target,outer_target,depth,execution,&source_cost,&target_cost))
        return false;
    if (source==target) source_cost+=target_cost;
    return SC2_UnitProperty(&source->unit,4)+0.0001f>=source_cost &&
        (source==target || SC2_UnitProperty(&target->unit,4)+0.0001f>=target_cost);
}
static void sc2_behavior_effect(edict_t *unit,sc2UnitBehaviorRuntime_t const *runtime,
                                cstring_t effect_id,uint32_t due) {
    SC2_CombatBehaviorRunEffect(unit,runtime,effect_id,due);
}
void SC2_CombatTick(void) {
    SC2_CombatBehaviorTick();
    if (!sc2_pending_count) return;
    uint32_t now=gi.GetTime();
    for (uint32_t i=0;i<SC2_COMBAT_PENDING;i++) {
        sc2PendingCombat_t *p=&sc2_pending_combat[i];
        if (!p->kind) continue;
        sc2CombatExecution_t execution={0};
        if (p->execution_count) {
            execution.count=p->execution_count;
            memcpy(execution.frames,p->execution_frames,
                (size_t)p->execution_count*sizeof(*p->execution_frames));
        }
        execution.persistent_instance=p->persistent_instance;
        execution.marker_scope=p->marker_scope;
        edict_t *projectile=NULL;
        if (p->projectile) {
            if (p->projectile>=globals.num_edicts) { sc2_pending_release(p); continue; }
            projectile=&globals.edicts[p->projectile];
            if (!projectile->inuse || projectile->combat_identity!=p->projectile_identity || !SC2_UnitAlive(&projectile->unit)) {
                sc2_pending_projectile_remove(p); sc2_pending_release(p); continue;
            }
        }
        if (p->kind==SC2_PENDING_MISSILE_LIFETIME) {
            if (sc2_pending_order_cancelled(p)) {
                sc2_pending_projectile_remove(p); sc2_pending_release(p); continue;
            }
            if (!p->target_is_point && (p->target>=globals.num_edicts || p->outer_target>=globals.num_edicts)) {
                sc2_pending_projectile_remove(p); sc2_pending_release(p); continue;
            }
            edict_t *target=p->target<globals.num_edicts ? &globals.edicts[p->target] : NULL;
            edict_t *outer_target=p->outer_target<globals.num_edicts ? &globals.edicts[p->outer_target] : NULL;
            bool target_context_valid=target && target->inuse && target->combat_identity==p->target_identity &&
                outer_target && outer_target->inuse && outer_target->combat_identity==p->outer_identity;
            if (!target_context_valid && !p->target_is_point) {
                sc2_pending_projectile_remove(p); sc2_pending_release(p); continue;
            }
            if (projectile) sc2_projectile_track(projectile,p,target_context_valid ? target : NULL,now);
            if (p->finish_effect[0] && target_context_valid && (int32_t)(now-p->travel_due)>=0 &&
                (int32_t)(p->next-p->travel_due)>=0) {
                if (p->source<globals.num_edicts) {
                    edict_t *source=&globals.edicts[p->source];
                    if (source->inuse && source->combat_identity==p->source_identity) {
                        sc2WeaponCombatView_t view=sc2_pending_view(p);
                        sc2_effect_run_id(source,target,&view,outer_target,p->finish_effect,0,p->travel_due,&execution);
                    }
                }
                p->finish_effect[0]=0;
            }
            if ((int32_t)(now-p->next)>=0) {
                sc2_pending_projectile_remove(p); sc2_pending_release(p);
            }
            continue;
        }
        if (p->target>=globals.num_edicts || p->outer_target>=globals.num_edicts) {
            sc2_pending_projectile_remove(p);
            sc2_pending_release(p); continue;
        }
        edict_t *target=&globals.edicts[p->target],*outer_target=&globals.edicts[p->outer_target];
        edict_t *source=p->source<globals.num_edicts ? &globals.edicts[p->source] : NULL;
        bool source_live=source && source->inuse && source->combat_identity==p->source_identity;
        if (!target->inuse || target->combat_identity!=p->target_identity || !outer_target->inuse ||
            outer_target->combat_identity!=p->outer_identity || !SC2_UnitAlive(&target->unit)) {
            sc2_pending_projectile_remove(p);
            sc2_pending_release(p); continue;
        }
        if (!source_live && projectile && (p->kind==SC2_PENDING_IMPACT)) source=projectile;
        else if (!source_live) {
            sc2_pending_projectile_remove(p);
            sc2_pending_release(p); continue;
        }
        if (projectile) sc2_projectile_track(projectile,p,target,now);
        sc2WeaponCombatView_t view=sc2_pending_view(p);
        if (sc2_pending_order_cancelled(p)) {
            uint32_t const generation=p->generation;
            sc2CombatEffect_t const *persistent=p->period_parent[0] ? sc2_effect(&view,p->period_parent) : NULL;
            if (p->kind==SC2_PENDING_CHANNEL && persistent && persistent->persist_until_destroyed)
                sc2_persistent_end(source,target,&view,outer_target,persistent,now,&execution);
            if (!p->kind || p->generation!=generation) continue;
            if ((p->kind==SC2_PENDING_CHANNEL || p->kind==SC2_PENDING_PERIODIC) && p->period_parent[0] &&
                (p->kind==SC2_PENDING_CHANNEL || !persistent || !persistent->persist_until_destroyed))
                sc2_persistent_marker_remove(&view,p->period_parent,source,target,0);
            sc2_pending_projectile_remove(p);
            sc2_pending_release(p); continue;
        }
        if ((int32_t)(now-p->next)<0) continue;
        uint32_t catchup=0;
        while (p->kind && (int32_t)(now-p->next)>=0 && catchup++<64) {
            uint32_t const generation=p->generation;
            sc2CombatEffect_t const *effect=sc2_effect(&view,p->effect_id);
            sc2CombatEffect_t const *persistent=p->period_parent[0] ? sc2_effect(&view,p->period_parent) : NULL;
            sc2CombatEffectLink_t const *current_period=NULL;
            if (persistent) for (uint32_t j=0;j<persistent->link_count;j++)
                if (persistent->links[j].role==SC2_COMBAT_LINK_PERIODIC && effect &&
                    !strcmp(persistent->links[j].id,effect->id) &&
                    (p->period_count==UINT32_MAX || persistent->links[j].index==p->period_index)) {
                    current_period=&persistent->links[j]; break;
                }
            bool old_has_offset=execution.has_location_offset;
            uint8_t old_offset_location=execution.offset_location;
            vec2_t old_location_point=execution.location_point;
            if (persistent && persistent->kind==SC2_COMBAT_PERSISTENT && p->kind==SC2_PENDING_PERIODIC)
                sc2_periodic_location_offset(&execution,persistent,source,target,p->period_index);
            bool periodic_allowed=!persistent || (persistent->kind==SC2_COMBAT_PERSISTENT &&
                sc2_persistent_periodic_allowed(persistent,source,target,&execution));
            if (!effect) fprintf(stderr,"SC2 combat: pending effect '%s' was not in cached graph\n",p->effect_id);
            else if (periodic_allowed) {
                sc2_effect_run_id(source,target,&view,outer_target,effect->id,0,p->next,&execution);
                if (!p->kind || p->generation!=generation) {
                    execution.has_location_offset=old_has_offset;
                    execution.offset_location=old_offset_location;
                    execution.location_point=old_location_point;
                    break;
                }
                if (p->kind==SC2_PENDING_IMPACT && p->finish_effect[0])
                    sc2_effect_run_id(source,target,&view,outer_target,p->finish_effect,0,p->next,&execution);
                if (p->kind==SC2_PENDING_EXPIRE && p->period_parent[0])
                    sc2_persistent_marker_remove(&view,p->period_parent,source,target,0);
#ifdef BZ_TESTS
                if (p->kind==SC2_PENDING_IMPACT && sc2_test_last_impact.count<UINT32_MAX) {
                    if (!sc2_test_last_impact.count) sc2_test_last_impact.first_due=p->next;
                    sc2_test_last_impact.count++;
                    sc2_test_last_impact.source=source->s.number;
                    sc2_test_last_impact.target=target->s.number;
                    sc2_test_last_impact.source_identity=source->combat_identity;
                    sc2_test_last_impact.target_identity=target->combat_identity;
                    sc2_test_last_impact.due=p->next;
                    snprintf(sc2_test_last_impact.effect_id,sizeof(sc2_test_last_impact.effect_id),"%s",effect->id);
                }
#endif
            }
            execution.has_location_offset=old_has_offset;
            execution.offset_location=old_offset_location;
            execution.location_point=old_location_point;
            if (p->kind==SC2_PENDING_PERIODIC && p->period_count==UINT32_MAX && persistent &&
                persistent->kind==SC2_COMBAT_PERSISTENT) {
                if (!current_period) {
                    fprintf(stderr,"SC2 combat: persistent %s lost repeating link at index %u\n",persistent->id,p->period_index);
                    sc2_pending_release(p); break;
                }
                p->period_index++;
                float interval=sc2_period_interval(persistent,p->period_index,current_period);
                if (interval<=0.0f) {
                    fprintf(stderr,"SC2 combat: persistent %s has nonpositive repeating interval at index %u\n",
                        persistent->id,p->period_index);
                    sc2_pending_release(p); break;
                }
                p->next+=(uint32_t)(MAX(0.0f,interval)*1000.0f);
                continue;
            }
            if (p->kind==SC2_PENDING_PERIODIC && p->period_count && p->period_index+1<p->period_count) {
                if (!persistent || persistent->kind!=SC2_COMBAT_PERSISTENT) {
                    fprintf(stderr,"SC2 combat: persistent parent '%s' missing during repeat\n",p->period_parent);
                    sc2_pending_release(p); break;
                }
                uint32_t next_index=p->period_index+1;
                sc2CombatEffectLink_t const *next_link=sc2_periodic_link(persistent,next_index,NULL);
                if (!next_link) {
                    fprintf(stderr,"SC2 combat: %s has no periodic effect at index %u\n",persistent->id,next_index);
                    sc2_pending_release(p); break;
                }
                p->period_index=next_index;
                snprintf(p->effect_id,sizeof(p->effect_id),"%s",next_link->id);
                float interval=sc2_period_interval(persistent,next_index,next_link);
                p->next+=(uint32_t)(MAX(0.0f,interval)*1000.0f);
                continue;
            }
            sc2_pending_projectile_remove(p);
            sc2_pending_release(p);
        }
    }
}

static bool sc2_damage_radius_matches(sc2DamageEffect_t const *effect, float radius) {
    for (int i=0;i<effect->validator_count;i++) {
        sc2RadiusTest_t const *v=&effect->validators[i];
        if (!sc2_compare_value(radius,v->value,v->compare)) return false;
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
        if (runtime->state_flags&SC2_BEHAVIOR_STATE_CLOAK) flags|=1ull<<SC2_TARGET_CLOAKED;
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
void SC2_WeaponDamage(edict_t *unit, edict_t *target, sc2WeaponPresentation_t const *weapon) {
    /* Capture impact geometry before death/property events can change the target. */
    vec2_t center=target->s.origin2;
    float radius=target->unit.radius;
    for (int i=0;i<weapon->effect_count;i++) {
        sc2DamageEffect_t const *effect=&weapon->effects[i];
        if (!sc2_damage_radius_matches(effect,radius)) continue;
        /* SearchFilters apply to secondary area victims. Primary ValidatorArray
         * conditions are distinct catalog data and are checked by dispatch. */
        SC2_DamageApply(unit,target,effect,1.0f);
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
            SC2_DamageApply(unit,victim,effect,fraction);
        }
    }
}
