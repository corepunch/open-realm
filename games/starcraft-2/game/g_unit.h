/* SC2 unit lifecycle. Like WC3 m_unit.c, this owns vitals and the inverse paths;
 * Galaxy wrappers only resolve handles and call the owner. */
#include "skills/s_magazine.h"
static uint32_t SC2_EdictNumber(edict_t const *ent);
static void SC2_UnitAnimation(edict_t *ent,cstring_t name);
static void SC2_LinkUnit(edict_t *ent);

static sc2UnitState_t *SC2_UnitState(void *ptr) {
    edict_t *ent=ptr;
    return SC2_EdictNumber(ent)<SC2_MAX_EDICTS && ent->inuse && ent->unit.initialized ? &ent->unit : NULL;
}
/* Abilities, weapons, and behaviors start from the resolved CUnit arrays; scripts change them afterwards. */
static void SC2_UnitInitLinks(sc2UnitState_t *u) {
    char links[SC2_UNIT_ABILS][SC2_LINK_LEN];
    u->abil_n=(uint8_t)SC2_MapUnitLinks(u->type,SC2_LINK_ABIL,links,SC2_UNIT_ABILS);
    for (int i=0;i<u->abil_n;i++) { strlcpy(u->abils[i].link,links[i],sizeof(u->abils[i].link)); u->abils[i].level=1; }
    u->weapon_n=(uint8_t)SC2_MapUnitWeapons(u->type,u->weapons,SC2_UNIT_WEAPONS);
    u->behavior_n=(uint8_t)SC2_MapUnitLinks(u->type,SC2_LINK_BEHAVIOR,links,SC2_UNIT_BEHAVIORS);
    for (int i=0;i<u->behavior_n;i++) {
        strlcpy(u->behaviors[i].link,links[i],sizeof(u->behaviors[i].link)); u->behaviors[i].count=1;
        sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(links[i]);
        if (runtime) u->behaviors[i].duration=runtime->duration;
    }
}
static void SC2_UnitInit(edict_t *ent,sc2MapObject_t const *object) {
    sc2UnitState_t *u=&ent->unit;
    *u=(sc2UnitState_t){.initialized=true,.map_id=object->id,.states=1u<<SC2_UNIT_SELECTABLE};
    ent->attached_to=0; ent->attached_owner_identity=0;
    snprintf(u->type,sizeof(u->type),"%s",object->name);
    u->target_flags=SC2_MapUnitTargetFlags(u->type);
    for (int i=0;i<3;i++) {
        int p=i*4; u->vitals[i]=(sc2Vital_t){object->unit_properties[p],object->unit_properties[p+2],object->unit_properties[p+3]};
        SC2_UnitSetProperty(u,p,u->vitals[i].value);
        u->expected[i]=u->vitals[i].value;
    }
    u->speed=object->unit_properties[20]; u->base_speed=u->speed; u->height=object->unit_properties[19];
    u->radius=object->radius; u->resources=object->resources;
    (void)SC2_MapUnitDefense(u->type,&u->armor,&u->shield_armor);
    u->supplies_used=object->unit_properties[12]; u->supplies_made=object->unit_properties[13];
    memcpy(u->normal,object->unit_properties,sizeof(object->unit_properties));
    for (int p=0;p<47;p++) u->normal[p]=SC2_UnitProperty(u,p);
    SC2_UnitInitLinks(u);
    (void)SC2_CombatAssignIdentity(ent);
    ent->move.speed=u->speed;
    ent->order.turreted=false;
    for (int i=0;i<u->weapon_n;i++) if (*u->weapons[i].turret) ent->order.turreted=true;
    ent->order.turret_angle=ent->s.angle;
    ent->s.hover_value=ent->order.turreted ? SC2_PackTurretAngle(ent->s.angle) : 0;
    SC2_MagazineInit(ent);
}
static void SC2_UnitChanged(void *ptr) {
    edict_t *ent=ptr; sc2UnitState_t *u=SC2_UnitState(ent);
    if (!u) return;
    uint32_t selected_before=ent->selected;
    bool dead=!SC2_UnitAlive(u), was_dead=!!(ent->svflags & SVF_DEADMONSTER);
    if (dead) ent->svflags |= SVF_DEADMONSTER; else ent->svflags &= ~SVF_DEADMONSTER;
    if (dead != was_dead) {
        ent->move.moving=false; ent->move.path.valid=false; ent->s.ability=0; ent->selected=0;
        if (dead) {
            SC2_ProductionCancel(ent,true);
            SC2_HarvestUnitDied(ent);
            if (ent->economy.accounted && !SC2_EconomyUnitDied(ent))
                fprintf(stderr,"SC2 UnitChanged: supply release failed on death for unit %u\n",ent->s.number);
        } else if (!ent->economy.accounted &&
                   !SC2_EconomyAccountUnitState(ent,ent->economy_supply_provider_active)) {
            fprintf(stderr,"SC2 UnitChanged: supply restore failed on revive for unit %u\n",ent->s.number);
        }
        SC2_UnitAnimation(ent,dead ? "Death" : "Stand");
    }
    if (SC2_UnitHidden(u)) ent->s.renderfx |= RF_HIDDEN;
    else ent->s.renderfx &= ~RF_HIDDEN;
    if (dead || SC2_UnitHidden(u) || !(u->states & (1u<<SC2_UNIT_SELECTABLE))) ent->selected=0;
    if (selected_before!=ent->selected) sc2_level.selection_dirty|=selected_before;
    ent->s.stats[ENT_HEALTH]=(uint8_t)(SC2_UnitProperty(u,1)*255/100);
    ent->s.stats[ENT_MANA]=(uint8_t)(SC2_UnitProperty(u,5)*255/100);
    ent->move.speed=u->speed; ent->move.height=u->height;
    if (ent->order.turreted) ent->s.hover_value=SC2_PackTurretAngle(ent->order.turret_angle);
    SC2_LinkUnit(ent);
}
void SC2_UnitRemove(void *ptr) {
    edict_t *ent=ptr;
    if (SC2_EdictNumber(ent)>=SC2_MAX_EDICTS || !ent->inuse) return;
    SC2_MagazineForget(ent);
    SC2_ProductionCancel(ent,false);
    SC2_HarvestEntityRemoved(ent);
    if (ent->economy.accounted && !SC2_EconomyUnaccountUnit(ent))
        fprintf(stderr,"SC2 UnitRemove: supply accounting failed for unit %u owner %u\n",
                ent->s.number,ent->economy.player);
    sc2_level.selection_dirty|=ent->selected;
    gi.UnlinkEntity(ent); ent->inuse=false; ent->selected=0; ent->combat_identity=0;
    ent->attached_to=0; ent->attached_owner_identity=0;
    memset(&ent->move,0,sizeof(ent->move));
    memset(&ent->unit,0,sizeof(ent->unit));
}
static void SC2_UnitSetOwner(void *ptr,int player,bool change_color) {
    edict_t *ent=ptr;
    if (!ent || !ent->inuse) return;
    if (player<0 || player>=32) {
        fprintf(stderr,"SC2 UnitSetOwner: invalid player %d for unit %u\n",player,ent->s.number);
        return;
    }
    uint32_t const old_player=ent->s.player;
    if (ent->production && (uint32_t)player!=old_player) SC2_ProductionCancel(ent,true);
    uint32_t effect_flags=ent->s.effect_flags;
    if (change_color) effect_flags &= ~EFX_TEAM_COLOR_MASK;
    else if (!(effect_flags & EFX_TEAM_COLOR_MASK)) {
        if (old_player>=31) { fprintf(stderr,"SC2 UnitSetOwner: team color %u cannot fit the existing snapshot override\n",old_player); return; }
        effect_flags |= (old_player+1)<<EFX_TEAM_COLOR_SHIFT;
    }
    ent->s.player=(uint32_t)player;
    if (ent->economy.accounted && !SC2_EconomyOwnerChanged(ent,old_player)) {
        ent->s.player=old_player;
        fprintf(stderr,"SC2 UnitSetOwner: supply transfer failed for unit %u (%u -> %d)\n",
                ent->s.number,old_player,player);
        return;
    }
    ent->s.effect_flags=effect_flags;
    sc2_level.selection_dirty|=ent->selected;
    ent->selected=0;
}
/* All selection producers apply one transition here, then publish the same event payload. */
static bool SC2_UnitSelectionAssign(void *ptr,int player,bool select) {
    edict_t *ent=ptr;
    if (!ent || !ent->inuse || player<0 || player>=32) return false;
    uint32_t bit=1u<<player, before=ent->selected;
    if (select) ent->selected |= bit; else ent->selected &= ~bit;
    if (ent->selected != before) {
        sc2_level.selection_dirty |= bit;
        return true;
    }
    return false;
}
static void SC2_UnitSelectionPublish(void *ptr,int player,bool select) {
    galaxy_unit_selection_changed(sc2_level.vm,ptr,player,select);
}
/* Script selection skips the ownership test player input needs, but never selects the dead or hidden. */
static void SC2_UnitSelect(void *ptr,int player,bool select) {
    edict_t *ent=ptr; sc2UnitState_t const *u=SC2_UnitState(ent);
    if (!ent || !ent->inuse || player<0 || player>=32) return;
    if (select) {
        if (u && SC2_UnitAlive(u) && (u->states & (1u<<SC2_UNIT_SELECTABLE)) && !SC2_UnitHidden(u))
            if (SC2_UnitSelectionAssign(ent,player,true)) SC2_UnitSelectionPublish(ent,player,true);
    } else if (SC2_UnitSelectionAssign(ent,player,false)) SC2_UnitSelectionPublish(ent,player,false);
}
static bool SC2_UnitIsSelected(void *ptr,int player) {
    edict_t const *ent=ptr; return ent && ent->inuse && player>=0 && player<32 && (ent->selected & (1u<<player));
}
/* The override uses the same snapshot field UnitSetOwner(…, false) fills; index is a player color slot. */
static void SC2_UnitTeamColor(void *ptr,int index) {
    edict_t *ent=ptr;
    if (!ent || !ent->inuse) return;
    ent->s.effect_flags &= ~EFX_TEAM_COLOR_MASK;
    if (index>=31) { fprintf(stderr,"SC2 UnitSetTeamColorIndex: color %d cannot fit the snapshot override\n",index); return; }
    if (index>=0) ent->s.effect_flags |= (uint32_t)(index+1)<<EFX_TEAM_COLOR_SHIFT;
}
static bool SC2_UnitIsFlying(void *ptr) { edict_t const *ent=ptr; return ent && ent->inuse && ent->move.flying; }
static bool SC2_UnitLocation(void *ptr,float *x,float *y,float *z,float *facing) {
    edict_t *ent=ptr; if (!ent || !ent->inuse) return false;
    *x=ent->s.origin.x; *y=ent->s.origin.y; *z=ent->s.origin.z;
    *facing=ent->s.angle*180.0f/(float)M_PI; return true;
}
static void *SC2_UnitFromId(uint32_t id) {
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++)
        if (sc2_edicts[i].inuse && sc2_edicts[i].unit.initialized && sc2_edicts[i].unit.map_id==id) return &sc2_edicts[i];
    return NULL;
}
static bool SC2_UnitCanMove(uint32_t n) {
    sc2UnitState_t const *u=&sc2_edicts[n].unit;
    return !u->initialized || (SC2_UnitAlive(u) && !(u->states & ((1u<<SC2_UNIT_PAUSED)|(1u<<SC2_UNIT_MOVE_SUPPRESSED)|(1u<<SC2_UNIT_BURROWED))));
}
static void SC2_UnitBurrow(edict_t *ent) {
    ent->unit.states |= 1ull<<SC2_UNIT_BURROWED;
    ent->move.moving=false; ent->move.path.valid=false; ent->s.ability=0; ent->order.kind=0; ent->order.target=0;
    SC2_UnitAnimation(ent,"Burrow"); SC2_UnitChanged(ent);
}
static void SC2_UnitUnburrow(edict_t *ent) {
    ent->unit.states &= ~(1ull<<SC2_UNIT_BURROWED);
    SC2_UnitAnimation(ent,"UnBurrow"); SC2_UnitChanged(ent);
}
static void SC2_UnitTick(edict_t *ent) {
    sc2UnitState_t *u=SC2_UnitState(ent); if (!u) return;
    bool alive=SC2_UnitAlive(u); SC2_UnitRegenerate(u,FRAMETIME/1000.0f); SC2_UnitAdvanceTimers(u,FRAMETIME/1000.0f);
    if (ent->move.height_duration>0.0f) {
        ent->move.height_elapsed=MIN(ent->move.height_duration,ent->move.height_elapsed+FRAMETIME/1000.0f);
        float t=ent->move.height_elapsed/ent->move.height_duration;
        float world_z=ent->move.height_start+(ent->move.height_target-ent->move.height_start)*t;
        float terrain=ent->move.flying ? SC2_MapAirHeightAtPoint(ent->s.origin2.x,ent->s.origin2.y) :
                                          SC2_MapHeightAtPoint(ent->s.origin2.x,ent->s.origin2.y);
        ent->move.height=world_z-terrain; u->height=ent->move.height;
        if (ent->move.height_elapsed>=ent->move.height_duration) ent->move.height_duration=0.0f;
        SC2_LinkUnit(ent);
    }
    ent->s.stats[ENT_HEALTH]=(uint8_t)(SC2_UnitProperty(u,1)*255/100);
    ent->s.stats[ENT_MANA]=(uint8_t)(SC2_UnitProperty(u,5)*255/100);
    if (alive != SC2_UnitAlive(u)) SC2_UnitChanged(ent);
}
