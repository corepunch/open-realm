/* ArmMagazine owns authored ammunition counts and external child-unit attacks. */
#include "../g_sc2_local.h"
#include "s_magazine.h"

#define SC2_MAGAZINE_CAP 8

typedef struct {
    uint16_t loaded, max_count, external_count;
    uint32_t next_build;
    bool initialized, external_initialized;
} sc2MagazineRuntime_t;

static sc2MagazineRuntime_t sc2_magazines[SC2_MAX_EDICTS][SC2_MAGAZINE_CAP];
static uint16_t sc2_magazine_owners[SC2_MAX_EDICTS];
static uint32_t sc2_magazine_owner_count;
static bool sc2_magazine_requirement_allows(edict_t const *owner,sc2UnitMagazine_t const *row);

static uint32_t sc2_magazine_edict_number(edict_t const *unit) {
    if (!unit || !globals.edicts) return SC2_MAX_EDICTS;
    uintptr_t const base=(uintptr_t)(void const *)globals.edicts;
    uintptr_t const address=(uintptr_t)(void const *)unit;
    if (address<base) return SC2_MAX_EDICTS;
    uintptr_t const offset=address-base;
    uintptr_t const span=(uintptr_t)SC2_MAX_EDICTS*sizeof(*unit);
    if (offset>=span || offset%sizeof(*unit)) return SC2_MAX_EDICTS;
    uint32_t const number=(uint32_t)(offset/sizeof(*unit));
    return &globals.edicts[number]==unit ? number : SC2_MAX_EDICTS;
}

static uint32_t sc2_magazine_rows(edict_t const *unit,sc2UnitMagazine_t rows[SC2_MAGAZINE_CAP]) {
    if (!unit || !unit->inuse || !unit->unit.initialized) return 0;
    uint32_t count=SC2_MapUnitMagazines(unit->unit.type,rows,SC2_MAGAZINE_CAP);
    if (count>SC2_MAGAZINE_CAP) {
        fprintf(stderr,"SC2 magazine: unit '%s' has %u magazine entries, runtime capacity is %u\n",
                unit->unit.type,count,SC2_MAGAZINE_CAP);
        return 0;
    }
    return count;
}

void SC2_MagazineForget(edict_t *unit) {
    uint32_t number=sc2_magazine_edict_number(unit);
    if (number>=SC2_MAX_EDICTS) return;
    memset(sc2_magazines[number],0,sizeof(sc2_magazines[number]));
    for (uint32_t i=0;i<sc2_magazine_owner_count;i++) if (sc2_magazine_owners[i]==number) {
        memmove(&sc2_magazine_owners[i],&sc2_magazine_owners[i+1],
                (sc2_magazine_owner_count-i-1)*sizeof(sc2_magazine_owners[0]));
        sc2_magazine_owner_count--;
        break;
    }
}

void SC2_MagazineInit(edict_t *unit) {
    uint32_t number=sc2_magazine_edict_number(unit);
    if (number>=SC2_MAX_EDICTS) return;
    SC2_MagazineForget(unit);
    sc2UnitMagazine_t rows[SC2_MAGAZINE_CAP];
    uint32_t count=sc2_magazine_rows(unit,rows);
    if (!count) return;
    for (uint32_t i=0;i<count;i++) {
        sc2UnitMagazine_t const *row=&rows[i];
        if (row->index>=SC2_MAGAZINE_CAP) {
            fprintf(stderr,"SC2 magazine: unit '%s' has invalid magazine index %u\n",unit->unit.type,row->index);
            continue;
        }
        sc2MagazineRuntime_t *state=&sc2_magazines[number][row->index];
        state->initialized=true;
        state->loaded=row->count_start;
        state->max_count=MAX(row->count_max,row->count_start);
        state->external_count=0;
        state->external_initialized=!row->external;
        if (row->auto_build && row->auto_build_on && state->loaded<state->max_count && row->build_time>0.0f &&
            sc2_magazine_requirement_allows(unit,row))
            state->next_build=gi.GetTime()+(uint32_t)(row->build_time*1000.0f);
    }
    if (sc2_magazine_owner_count<SC2_MAX_EDICTS)
        sc2_magazine_owners[sc2_magazine_owner_count++]=(uint16_t)number;
    else fprintf(stderr,"SC2 magazine: owner table full while initializing '%s'\n",unit->unit.type);
}

static bool sc2_magazine_requirement_allows(edict_t const *owner,sc2UnitMagazine_t const *row) {
    for (uint32_t i=0;i<row->requirement_count;i++) if (row->requirements[i][0]) {
        sc2TechRequirementKind_t kind=SC2_MapTechRequirementCount(row->requirements[i],SC2_TECH_REQ_USE) ?
            SC2_TECH_REQ_USE : SC2_TECH_REQ_SHOW;
        if (!SC2_MapTechRequirementCount(row->requirements[i],kind) ||
            !SC2_TechTreeRequirementAllowsForProducer(owner,row->requirements[i],kind)) return false;
    }
    return true;
}

static uint32_t sc2_magazine_child_count(edict_t const *owner,cstring_t ammo_unit) {
    uint32_t count=0;
    for (uint32_t i=MAX(1u,globals.max_clients);i<globals.num_edicts;i++) {
        edict_t const *child=&globals.edicts[i];
        if (child->inuse && child->unit.initialized && SC2_UnitAlive(&child->unit) &&
            child->attached_to==owner->s.number && !strcmp(child->unit.type,ammo_unit)) count++;
    }
    return count;
}

static edict_t *sc2_magazine_child(edict_t const *owner,cstring_t ammo_unit,uint32_t ordinal) {
    for (uint32_t i=MAX(1u,globals.max_clients);i<globals.num_edicts;i++) {
        edict_t *child=&globals.edicts[i];
        if (!child->inuse || !child->unit.initialized || !SC2_UnitAlive(&child->unit) ||
            child->attached_to!=owner->s.number || strcmp(child->unit.type,ammo_unit)) continue;
        if (!ordinal--) return child;
    }
    return NULL;
}

static edict_t *sc2_magazine_spawn(edict_t *owner,cstring_t ammo_unit,uint32_t ordinal) {
    float angle=(float)ordinal*2.39996323f;
    edict_t *child=SC2_GalaxyCreateUnit(ammo_unit,(int)owner->s.player,
        owner->s.origin.x+cosf(angle)*0.4f,owner->s.origin.y+sinf(angle)*0.4f,angle);
    if (!child) return NULL;
    child->attached_to=owner->s.number;
    return child;
}

static void sc2_magazine_tick_owner(edict_t *owner,uint32_t now) {
    sc2UnitMagazine_t rows[SC2_MAGAZINE_CAP];
    uint32_t count=sc2_magazine_rows(owner,rows);
    if (!count) { SC2_MagazineForget(owner); return; }
    uint32_t number=sc2_magazine_edict_number(owner);
    if (number>=SC2_MAX_EDICTS) return;
    for (uint32_t i=0;i<count;i++) {
        sc2UnitMagazine_t const *row=&rows[i];
        if (row->index>=SC2_MAGAZINE_CAP) continue;
        sc2MagazineRuntime_t *state=&sc2_magazines[number][row->index];
        if (!state->initialized) { SC2_MagazineInit(owner); state=&sc2_magazines[number][row->index]; }
        if (!state->initialized) continue;
        bool const rebuild=row->auto_build && row->auto_build_on;
        if (row->external && !state->external_initialized) {
            uint32_t children=sc2_magazine_child_count(owner,row->ammo_unit);
            while (children<state->loaded && sc2_magazine_spawn(owner,row->ammo_unit,children)) {
                children++; state->external_count=(uint16_t)children;
            }
            state->loaded=(uint16_t)children;
            state->external_initialized=true;
            if (state->loaded<state->max_count && rebuild && row->build_time>0.0f)
                state->next_build=now+(uint32_t)(row->build_time*1000.0f);
            continue;
        }
        bool const requirement_allows=sc2_magazine_requirement_allows(owner,row);
        if (!requirement_allows && !state->next_build) continue;
        if (row->external) {
            uint32_t children=sc2_magazine_child_count(owner,row->ammo_unit);
            if (children<state->external_count) {
                uint32_t lost=state->external_count-children;
                state->external_count=(uint16_t)children;
                state->loaded=(uint16_t)(state->loaded>lost ? state->loaded-lost : 0);
                if (rebuild && state->loaded<state->max_count && row->build_time>0.0f)
                    state->next_build=now+(uint32_t)(row->build_time*1000.0f);
            }
            while (rebuild && state->loaded<state->max_count && state->next_build &&
                   (int32_t)(now-state->next_build)>=0) {
                state->loaded++;
                state->external_count++;
                state->next_build+=MAX(1u,(uint32_t)(row->build_time*1000.0f));
            }
            while (children<state->external_count) {
                if (!sc2_magazine_spawn(owner,row->ammo_unit,children)) break;
                children++;
            }
        } else if (rebuild && state->loaded<state->max_count) {
            if (!state->next_build && row->build_time>0.0f) state->next_build=now+(uint32_t)(row->build_time*1000.0f);
            while (state->next_build && (int32_t)(now-state->next_build)>=0 && state->loaded<state->max_count) {
                state->loaded++;
                if (state->loaded<state->max_count) state->next_build+=MAX(1u,(uint32_t)(row->build_time*1000.0f));
                else state->next_build=0;
            }
        }
    }
}

void SC2_MagazineTick(void) {
    uint32_t now=gi.GetTime();
    for (uint32_t i=0;i<sc2_magazine_owner_count;) {
        uint32_t number=sc2_magazine_owners[i];
        if (number>=globals.num_edicts || !globals.edicts[number].inuse || !globals.edicts[number].unit.initialized) {
            if (number<SC2_MAX_EDICTS) memset(sc2_magazines[number],0,sizeof(sc2_magazines[number]));
            memmove(&sc2_magazine_owners[i],&sc2_magazine_owners[i+1],
                    (sc2_magazine_owner_count-i-1)*sizeof(sc2_magazine_owners[0]));
            sc2_magazine_owner_count--;
            continue;
        }
        sc2_magazine_tick_owner(&globals.edicts[number],now);
        i++;
    }
}

uint32_t SC2_MagazineLoaded(edict_t const *unit,uint32_t magazine_index) {
    uint32_t number=sc2_magazine_edict_number(unit);
    if (number>=SC2_MAX_EDICTS || magazine_index>=SC2_MAGAZINE_CAP || !sc2_magazines[number][magazine_index].initialized) return 0;
    return sc2_magazines[number][magazine_index].loaded;
}

uint32_t SC2_MagazineCountAtUnit(edict_t const *unit,cstring_t ammo_type,bool include_queued) {
    uint32_t number=sc2_magazine_edict_number(unit);
    if (number>=SC2_MAX_EDICTS || !ammo_type || !*ammo_type) return UINT32_MAX;
    sc2UnitMagazine_t rows[SC2_MAGAZINE_CAP];
    uint32_t count=sc2_magazine_rows(unit,rows);
    for (uint32_t i=0;i<count && i<SC2_MAGAZINE_CAP;i++) {
        sc2UnitMagazine_t const *row=&rows[i];
        if (row->index>=SC2_MAGAZINE_CAP || strcmp(row->ammo_unit,ammo_type)) continue;
        sc2MagazineRuntime_t const *state=&sc2_magazines[number][row->index];
        if (!state->initialized) return row->count_start;
        uint32_t loaded=state->loaded;
        if (include_queued && state->next_build) loaded++;
        return loaded;
    }
    return UINT32_MAX;
}

static int sc2_magazine_choose(edict_t *source,sc2UnitMagazine_t const *rows,uint32_t count,
                               sc2CombatEffect_t const *effect) {
    if (effect && effect->kind==SC2_COMBAT_USE_MAGAZINE) {
        for (uint32_t i=0;i<count;i++) if (effect->id[0] && !strcmp(rows[i].charge_ability,effect->id)) return (int)i;
    }
    for (uint32_t i=0;i<count;i++) {
        uint32_t index=rows[i].index;
        if (index<SC2_MAGAZINE_CAP && SC2_MagazineLoaded(source,index)>0) return (int)i;
    }
    return -1;
}

static bool sc2_magazine_child_can_target(edict_t const *child,edict_t const *target) {
    if (!child || !child->inuse || !child->unit.initialized || !SC2_UnitAlive(&child->unit)) return false;
    for (uint32_t slot=0;slot<child->unit.weapon_n;slot++) {
        sc2WeaponCombatView_t weapon={0};
        if (SC2_WeaponSlotEnabled(child,slot) && SC2_MapWeaponCombat(child->unit.weapons[slot].link,&weapon) &&
            SC2_WeaponCanTarget(child,target,&weapon)) return true;
    }
    return false;
}

static bool sc2_magazine_child_template_can_target(edict_t const *owner,cstring_t ammo_unit,edict_t const *target) {
    sc2MapObject_t object={0};
    if (!owner || !ammo_unit || !*ammo_unit || !SC2_MapResolveUnit(ammo_unit,&object)) return false;
    edict_t probe={0};
    probe.inuse=true; probe.s.player=owner->s.player;
    probe.move.flying=!strcasecmp(object.mover,"Fly");
    probe.unit.initialized=true; probe.unit.map_id=object.id; probe.unit.states=1u<<SC2_UNIT_SELECTABLE;
    probe.unit.radius=object.radius; probe.unit.target_flags=SC2_MapUnitTargetFlags(ammo_unit);
    strlcpy(probe.unit.type,ammo_unit,sizeof(probe.unit.type));
    probe.unit.vitals[0]=(sc2Vital_t){object.unit_properties[0],object.unit_properties[2],object.unit_properties[3]};
    // MapUnitWeapons provides the effective count while preserving disabled-slot metadata.
    probe.unit.weapon_n=(uint8_t)SC2_MapUnitWeapons(ammo_unit,probe.unit.weapons,SC2_UNIT_WEAPONS);
    char behaviors[SC2_UNIT_BEHAVIORS][SC2_LINK_LEN];
    probe.unit.behavior_n=(uint8_t)SC2_MapUnitLinks(ammo_unit,SC2_LINK_BEHAVIOR,behaviors,SC2_UNIT_BEHAVIORS);
    for (uint32_t i=0;i<probe.unit.behavior_n;i++) {
        strlcpy(probe.unit.behaviors[i].link,behaviors[i],sizeof(probe.unit.behaviors[i].link));
        probe.unit.behaviors[i].count=1;
    }
    return sc2_magazine_child_can_target(&probe,target);
}

bool SC2_MagazineCanAttack(edict_t const *source,edict_t const *target,uint32_t weapon_slot) {
    if (!source || !source->inuse || !source->unit.initialized || !target || !target->inuse ||
        weapon_slot>=source->unit.weapon_n) return false;
    sc2WeaponPresentation_t fields={0};
    cstring_t weapon_link=source->unit.weapons[weapon_slot].link;
    if (!SC2_MapWeaponFields(weapon_link,&fields) || fields.effect[0]) return false;
    sc2UnitMagazine_t rows[SC2_MAGAZINE_CAP];
    uint32_t count=sc2_magazine_rows(source,rows);
    for (uint32_t i=0;i<count;i++) {
        sc2UnitMagazine_t const *row=&rows[i];
        if (!row->external || !row->ammo_unit[0] || row->index>=SC2_MAGAZINE_CAP ||
            !SC2_MagazineLoaded(source,row->index)) continue;
        bool found_child=false;
        for (uint32_t number=MAX(1u,globals.max_clients);number<globals.num_edicts;number++) {
            edict_t const *child=&globals.edicts[number];
            if (!child->inuse || !child->unit.initialized || !SC2_UnitAlive(&child->unit) ||
                child->attached_to!=source->s.number || strcmp(child->unit.type,row->ammo_unit)) continue;
            found_child=true;
            if (sc2_magazine_child_can_target(child,target)) return true;
        }
        if (!found_child && sc2_magazine_child_template_can_target(source,row->ammo_unit,target)) return true;
    }
    return false;
}

bool SC2_MagazineUse(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                     sc2CombatEffect_t const *effect,uint32_t due_time) {
    if (!source || !source->inuse || !target || !target->inuse || !source->unit.initialized) return false;
    sc2UnitMagazine_t rows[SC2_MAGAZINE_CAP];
    uint32_t count=sc2_magazine_rows(source,rows);
    if (!count) return false;
    int selected=sc2_magazine_choose(source,rows,count,effect);
    if (selected<0) return false;
    sc2UnitMagazine_t const *row=&rows[selected];
    if (!row->ammo_unit[0]) return false;
    SC2_MagazineTick();
    edict_t *child=NULL;
    if (row->external) {
        uint32_t children=sc2_magazine_child_count(source,row->ammo_unit);
        if (!children) child=sc2_magazine_spawn(source,row->ammo_unit,0);
        else child=sc2_magazine_child(source,row->ammo_unit,0);
    } else {
        uint32_t number=sc2_magazine_edict_number(source);
        if (number>=SC2_MAX_EDICTS || row->index>=SC2_MAGAZINE_CAP) return false;
        sc2MagazineRuntime_t *state=&sc2_magazines[number][row->index];
        if (!state->initialized || !state->loaded) return false;
        state->loaded--;
        if (row->auto_build && state->loaded<state->max_count && row->build_time>0.0f && !state->next_build &&
            sc2_magazine_requirement_allows(source,row))
            state->next_build=gi.GetTime()+(uint32_t)(row->build_time*1000.0f);
        child=sc2_magazine_spawn(source,row->ammo_unit,0);
    }
    if (!child) return false;
    if (effect && view) {
        bool ran_ammo_effect=false;
        for (uint32_t i=0;i<effect->link_count;i++) if (effect->links[i].role==SC2_COMBAT_LINK_AMMO_EFFECT) {
            ran_ammo_effect|=SC2_CombatRunEffect(child,target,target,view,effect->links[i].id,due_time);
        }
        if (ran_ammo_effect) return true;
    }
    child->order.kind=SC2_ORDER_ATTACK;
    child->order.target=target->s.number;
    child->order.destination=target->s.origin2;
    return true;
}

bool SC2_MagazineAttack(edict_t *source,edict_t *target,uint32_t weapon_slot) {
    if (!SC2_MagazineCanAttack(source,target,weapon_slot)) return false;
    sc2UnitMagazine_t rows[SC2_MAGAZINE_CAP];
    uint32_t count=sc2_magazine_rows(source,rows);
    if (!count) return false;
    SC2_MagazineTick();
    for (uint32_t i=0;i<count;i++) {
        sc2UnitMagazine_t const *row=&rows[i];
        if (!row->external || !row->ammo_unit[0]) continue;
        for (uint32_t number=MAX(1u,globals.max_clients);number<globals.num_edicts;number++) {
            edict_t *child=&globals.edicts[number];
            if (!child->inuse || !child->unit.initialized || !SC2_UnitAlive(&child->unit) ||
                child->attached_to!=source->s.number || strcmp(child->unit.type,row->ammo_unit)) continue;
            for (uint32_t slot=0;slot<child->unit.weapon_n;slot++) {
                sc2WeaponCombatView_t weapon={0};
                if (!SC2_WeaponSlotEnabled(child,slot) ||
                    !SC2_MapWeaponCombat(child->unit.weapons[slot].link,&weapon) ||
                    !SC2_WeaponCanTarget(child,target,&weapon)) continue;
                child->order.kind=SC2_ORDER_ATTACK;
                child->order.target=target->s.number;
                child->order.destination=target->s.origin2;
                child->order.next_attack=0;
                return true;
            }
        }
    }
    return false;
}

bool SC2_MagazineRelease(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                         sc2CombatEffect_t const *effect,uint32_t due_time) {
    (void)view; (void)due_time;
    if (!source || !target || !source->inuse || !target->inuse) return false;
    edict_t *owner=effect && effect->behavior_scope==SC2_COMBAT_SCOPE_TARGET ? target : source;
    edict_t *destination=owner==source ? target : source;
    uint32_t released=0;
    for (uint32_t i=MAX(1u,globals.max_clients);i<globals.num_edicts;i++) {
        edict_t *child=&globals.edicts[i];
        if (!child->inuse || child->attached_to!=owner->s.number) continue;
        child->order.kind=SC2_ORDER_ATTACK;
        child->order.target=destination->s.number;
        child->order.destination=destination->s.origin2;
        released++;
    }
    return released>0;
}
