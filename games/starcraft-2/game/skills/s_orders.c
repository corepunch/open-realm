/* Basic CAbilMove/CAbilStop/CAbilAttack orders own their persistent behavior. */
#include "../g_sc2_local.h"
#include "../hud/hud.h"
#include "s_ability_toggle.h"
#include "games/starcraft-2/common/sc2_minimap.h"

static struct { cstring_t ability, command; sc2OrderKind_t kind; } const sc2_order_commands[]={
    {"move","Move",SC2_ORDER_MOVE}, {"stop","Stop",SC2_ORDER_STOP},
    {"move","HoldPos",SC2_ORDER_HOLD}, {"move","Patrol",SC2_ORDER_PATROL},
    {"attack","Execute",SC2_ORDER_ATTACK},
};
static sc2OrderKind_t sc2_order_kind(cstring_t ability, cstring_t command) {
    FOR_LOOP(i,(sizeof(sc2_order_commands)/sizeof(*sc2_order_commands)))
        if (!strcmp(ability,sc2_order_commands[i].ability) && !strcmp(command,sc2_order_commands[i].command)) return sc2_order_commands[i].kind;
    return SC2_ORDER_NONE;
}
bool SC2_CommandSupported(edict_t const *producer,cstring_t ability,cstring_t command) {
    if (!ability || !command) return false;
    if (sc2_order_kind(ability,command)!=SC2_ORDER_NONE) return true;
    if (producer && SC2_AbilityToggleCommandSupported(producer,ability,command)) return true;
    if (!producer || !producer->unit.initialized) return false;
    cstring_t ability_class=SC2_MapAbilityClass(ability);
    if (!strcmp(command,"Execute") && ability_class && !strcmp(ability_class,"CAbilAttack")) return true;
    sc2TechAction_t const *action=NULL;
    sc2TechLookupStatus_t const status=SC2_MapTechActionByAbilCmd(producer->unit.type,ability,command,&action);
    if (status!=SC2_TECH_LOOKUP_FOUND || !action) return false;
    if (action->kind<=SC2_TECH_ACTION_MORPH) return true;
    if (action->kind==SC2_TECH_ACTION_HARVEST) {
        sc2TechHarvestInfo_t harvest;
        if (!SC2_MapHarvestInfo(action->ability_id,&harvest)) return false;
        return !strcmp(command,"Gather") || !strcmp(command,"Return");
    }
    return false;
}
static sc2TechAction_t const *sc2_order_action(edict_t const *unit,cstring_t ability,cstring_t command,
                                               sc2TechLookupStatus_t *status) {
    sc2TechAction_t const *action=NULL;
    *status=SC2_MapTechActionByAbilCmd(unit->unit.type,ability,command,&action);
    return action;
}
static sc2TechAction_t const *sc2_order_resolve_action(edict_t const *unit,sc2TechAction_t const *expected) {
    if (!unit || !expected) return NULL;
    sc2TechLookupStatus_t status=SC2_TECH_LOOKUP_MISSING;
    sc2TechAction_t const *action=sc2_order_action(unit,expected->ability_id,expected->command_slot,&status);
    return status==SC2_TECH_LOOKUP_FOUND && action==expected ? action : NULL;
}
bool SC2_CommandEnabled(edict_t const *unit, cstring_t abilcmd, sc2OrderKind_t *order_kind) {
    if (!unit || !abilcmd || !unit->unit.initialized || !SC2_UnitAlive(&unit->unit) ||
        SC2_UnitHidden(&unit->unit) || (unit->unit.states & (1u<<SC2_UNIT_PAUSED))) return false;
    char ability[64], command[64];
    if (sscanf(abilcmd,"%63[^,],%63s",ability,command)!=2) return false;
    if (SC2_AbilityToggleCommandSupported(unit,ability,command)) {
        if (!SC2_AbilityToggleCommandEnabled(unit,ability,command)) return false;
        if (order_kind) *order_kind=SC2_ORDER_NONE;
        return true;
    }
    sc2OrderKind_t kind=sc2_order_kind(ability,command);
    cstring_t ability_class=SC2_MapAbilityClass(ability);
    if (kind==SC2_ORDER_NONE && !strcmp(command,"Execute") && ability_class && !strcmp(ability_class,"CAbilAttack"))
        kind=SC2_ORDER_ATTACK;
    sc2TechLookupStatus_t action_status=SC2_TECH_LOOKUP_MISSING;
    sc2TechAction_t const *action=sc2_order_action(unit,ability,command,&action_status);
    if (action_status==SC2_TECH_LOOKUP_UNRESOLVED || action_status==SC2_TECH_LOOKUP_AMBIGUOUS) return false;
    if (action_status==SC2_TECH_LOOKUP_FOUND && action->kind<=SC2_TECH_ACTION_MORPH) {
        if (!SC2_ProductionCanEnqueue(unit,action)) return false;
    } else if (action_status==SC2_TECH_LOOKUP_FOUND && action->kind==SC2_TECH_ACTION_HARVEST) {
        sc2TechHarvestInfo_t harvest;
        if (!SC2_MapHarvestInfo(action->ability_id,&harvest) ||
            !SC2_TechTreeActionAllowsForProducer(unit,action)) return false;
        if (!strcmp(command,"Return") && unit->harvest.carried<=0.0f) return false;
    } else if (action_status==SC2_TECH_LOOKUP_FOUND) {
        if (kind==SC2_ORDER_NONE || !SC2_TechTreeActionAllowsForProducer(unit,action)) return false;
    } else if (kind==SC2_ORDER_NONE && !SC2_AbilityToggleCommandEnabled(unit,ability,command)) return false;
    for (uint32_t i=0;i<unit->unit.abil_n;i++) {
        sc2UnitAbil_t const *abil=&unit->unit.abils[i];
        if (strcmp(abil->link,ability)) continue;
        if (abil->disabled || abil->hidden) return false;
        if (order_kind) *order_kind=kind;
        return true;
    }
    return false;
}

void SC2_CommandCardButton(edict_t *client, uint32_t slot) {
    edict_t *unit=SC2_SelectedUnit(client);
    if (!client || !client->client || !unit) return;
    sc2CardButton_t const *cards=NULL,*button=NULL;
    uint32_t count=0;
    if (SC2_MapUnitCardView(unit->unit.type,client->client->command_card,&cards,&count)!=SC2_TECH_LOOKUP_FOUND) return;
    for (uint32_t i=0;i<count;i++) if (cards[i].index==slot) { button=&cards[i]; break; }
    if (!button) return;
    if (button->submenu[0]) {
        snprintf(client->client->command_card,sizeof(client->client->command_card),"%s",button->submenu);
        client->client->pending_action=NULL;
        client->client->pending_order=0;
        client->client->pending_producer=0;
        client->client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS]=0;
        client->client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION]=0;
        SC2_HUD_WriteConsolePanel(client);
        return;
    }
    if (button->abilcmd[0]) SC2_CommandButton(client,button->abilcmd);
}

static bool sc2_order_selected(edict_t const *client, edict_t const *unit) {
    uint32_t player=client->client->ps.number;
    return unit->inuse && unit->s.player==player && (unit->selected & (1u<<player)) &&
        unit->unit.initialized && SC2_UnitAlive(&unit->unit) && !SC2_UnitHidden(&unit->unit) && !(unit->unit.states & (1u<<SC2_UNIT_PAUSED));
}
static uint32_t sc2_order_vespene_target(vec2_t const *point) {
    if (!point) return UINT32_MAX;
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t const *unit=&globals.edicts[i];
        sc2TechUnitEconomy_t economy;
        if (!unit->inuse || !unit->unit.initialized || !SC2_UnitAlive(&unit->unit) ||
            !SC2_MapUnitEconomy(unit->unit.type,&economy) ||
            !(economy.value_mask&SC2_TECH_VALUE_RESOURCE_TYPE) ||
            !(economy.value_mask&SC2_TECH_VALUE_RESOURCE_STATE) ||
            strcmp(economy.resource_type,"Vespene") || strcmp(economy.resource_state,"Raw")) continue;
        if (Vector2_distance(point,&unit->s.origin2)<=MAX(0.5f,unit->unit.radius)) return unit->s.number;
    }
    return UINT32_MAX;
}
edict_t *SC2_SelectedUnit(edict_t const *client) {
    if (!client || !client->client) return NULL;
    edict_t *edicts=globals.edicts;
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) if (edicts[i].inuse && edicts[i].unit.initialized && SC2_UnitAlive(&edicts[i].unit) &&
        (edicts[i].selected & (1u<<client->client->ps.number)) && !SC2_UnitHidden(&edicts[i].unit)) return &edicts[i];
    return NULL;
}
bool SC2_AttackCommandEnabled(edict_t const *unit) {
    if (!unit || !unit->unit.initialized) return false;
    if (SC2_CommandEnabled(unit,"attack,Execute",NULL)) return true;
    for (uint32_t i=0;i<unit->unit.abil_n;i++) {
        cstring_t ability=unit->unit.abils[i].link;
        cstring_t class=SC2_MapAbilityClass(ability);
        if (!class || strcmp(class,"CAbilAttack")) continue;
        char command[128]; snprintf(command,sizeof(command),"%s,Execute",ability);
        if (SC2_CommandEnabled(unit,command,NULL)) return true;
    }
    return false;
}
static bool sc2_order_enemy(edict_t const *unit, edict_t const *target) {
    if (!target->inuse || !target->unit.initialized || !SC2_UnitAlive(&target->unit)) return false;
    uint32_t player=unit->s.player,other=target->s.player;
    return other && player<32 && other<32 && player!=other && !(sc2_players[player].alliances[other]&1u);
}
static bool sc2_order_has_targetable_weapon(edict_t const *unit,edict_t const *target) {
    for (uint32_t i=0;i<unit->unit.weapon_n;i++) {
        sc2WeaponCombatView_t combat;
        if (SC2_WeaponSlotCanTarget(unit,target,i,&combat)) return true;
    }
    return false;
}
static void sc2_order_notify_change(edict_t *unit,sc2OrderKind_t kind,uint32_t target,vec2_t const *destination) {
    bool changed=unit->order.kind!=(uint32_t)kind || unit->order.target!=target;
    if (destination && Vector2_distance(&unit->order.destination,destination)>0.001f) changed=true;
    if (changed) SC2_CombatOrderChanged(unit);
}
void SC2_CommandButton(edict_t *client, cstring_t abilcmd) {
    edict_t *selected=SC2_SelectedUnit(client),*edicts=globals.edicts;
    sc2OrderKind_t kind;
    if (!SC2_CommandEnabled(selected,abilcmd,&kind)) return;
    client->client->minimap_signal=false;
    client->client->pending_action=NULL;
    client->client->pending_producer=0;
    char ability[64],command[64];
    if (sscanf(abilcmd,"%63[^,],%63s",ability,command)==2) {
        if (SC2_AbilityToggleCommandEnabled(selected,ability,command)) {
            bool changed=false;
            for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
                edict_t *unit=&edicts[i];
                if (!sc2_order_selected(client,unit) || !SC2_AbilityToggleCommandEnabled(unit,ability,command)) continue;
                changed|=SC2_AbilityToggleCommand(unit,ability,command);
                SC2_UnitChanged(unit);
            }
            if (changed) {
                client->client->pending_order=0;
                client->client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS]=0;
                client->client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION]=0;
                SC2_HUD_WriteConsolePanel(client);
            }
            return;
        }
        sc2TechLookupStatus_t status=SC2_TECH_LOOKUP_MISSING;
        sc2TechAction_t const *action=sc2_order_action(selected,ability,command,&status);
        if (status==SC2_TECH_LOOKUP_FOUND) {
            if (action->kind==SC2_TECH_ACTION_HARVEST && !strcmp(command,"Return")) {
                for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++)
                    if (sc2_order_selected(client,&edicts[i]) &&
                        !strcmp(edicts[i].unit.type,action->producer_id))
                        SC2_HarvestReturn(&edicts[i]);
                return;
            }
            if (action->kind==SC2_TECH_ACTION_BUILD || action->kind==SC2_TECH_ACTION_HARVEST) {
                client->client->pending_order=0;
                client->client->pending_action=action;
                client->client->pending_producer=selected->s.number;
                client->client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS]=CURSOR_INPUT_LOCATION_POINT;
                client->client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION]=1;
                return;
            }
            if (action->kind<=SC2_TECH_ACTION_MORPH) {
                for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
                    if (!sc2_order_selected(client,&edicts[i]) || strcmp(edicts[i].unit.type,action->producer_id)) continue;
                    sc2TechAction_t const *candidate=NULL;
                    if (SC2_MapTechActionByAbilCmd(edicts[i].unit.type,action->ability_id,action->command_slot,&candidate)==SC2_TECH_LOOKUP_FOUND &&
                        candidate && SC2_ProductionEnqueue(&edicts[i],candidate,NULL,UINT32_MAX)) {
                        break;
                    }
                }
                return;
            }
        }
    }
    client->client->pending_order=kind==SC2_ORDER_STOP || kind==SC2_ORDER_HOLD ? 0 : kind;
    client->client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS]=client->client->pending_order ? CURSOR_INPUT_MINIMAP_POINT : 0;
    client->client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION]=client->client->pending_order ? 1 : 0;
    if (kind==SC2_ORDER_STOP || kind==SC2_ORDER_HOLD) {
        for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
            sc2OrderKind_t unit_kind;
            if (!sc2_order_selected(client,&edicts[i]) || !SC2_CommandEnabled(&edicts[i],abilcmd,&unit_kind) || unit_kind!=kind) continue;
            SC2_HarvestCancel(&edicts[i]);
            sc2_order_notify_change(&edicts[i],kind,0,NULL);
            edicts[i].order.kind=kind; edicts[i].order.target=0; SC2_StopUnit(&edicts[i]);
        }
    }
}
static void sc2_order_clear_targeting(edict_t *client) {
    client->client->pending_order=0; client->client->minimap_signal=false;
    client->client->pending_action=NULL; client->client->pending_producer=0;
    client->client->command_card[0]=0;
    client->client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS]=0;
    client->client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION]=0;
}
void SC2_CancelCommand(edict_t *client) { sc2_order_clear_targeting(client); }
sc2TechAction_t const *SC2_PendingAction(edict_t const *client,uint32_t *producer_number) {
    if (!client || !client->client || !client->client->pending_action) return NULL;
    if (producer_number) *producer_number=client->client->pending_producer;
    return client->client->pending_action;
}
bool SC2_CommandPoint(edict_t *client, vec2_t const *point) {
    if (client->client->minimap_signal) {
        gi.MinimapPing(client,point,3,COLOR32_WHITE,MINIMAP_PING_REMEMBER);
        sc2_order_clear_targeting(client); return true;
    }
    sc2TechAction_t const *pending=SC2_PendingAction(client,NULL);
    if (pending) {
        uint32_t issuer=0;
        SC2_PendingAction(client,&issuer);
        if (issuer>=globals.num_edicts || !sc2_order_selected(client,&globals.edicts[issuer]) ||
            !sc2_order_resolve_action(&globals.edicts[issuer],pending)) return false;
        bool issued=false;
        if (pending->kind==SC2_TECH_ACTION_BUILD) {
            edict_t *unit=&globals.edicts[issuer];
            if (sc2_order_selected(client,unit) && sc2_order_resolve_action(unit,pending))
                issued=SC2_ProductionEnqueue(unit,pending,point,sc2_order_vespene_target(point));
        } else if (pending->kind==SC2_TECH_ACTION_HARVEST) {
            for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
                edict_t *worker=&globals.edicts[i];
                if (!sc2_order_selected(client,worker) || !sc2_order_resolve_action(worker,pending)) continue;
                issued|=SC2_HarvestPoint(worker,pending->ability_id,point);
            }
        }
        if (issued) sc2_order_clear_targeting(client);
        return true;
    }
    uint32_t kind=client->client->pending_order;
    if (!kind) return false;
    edict_t *edicts=globals.edicts;
    cstring_t command=kind==SC2_ORDER_PATROL ? "move,Patrol" : "move,Move";
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t *unit=&edicts[i];
        sc2OrderKind_t resolved_kind=SC2_ORDER_NONE;
        bool enabled=sc2_order_selected(client,unit) &&
            (kind==SC2_ORDER_ATTACK ? SC2_AttackCommandEnabled(unit) : SC2_CommandEnabled(unit,command,&resolved_kind));
        if (!enabled || (kind!=SC2_ORDER_ATTACK && resolved_kind!=kind)) continue;
        SC2_HarvestCancel(unit);
        sc2_order_notify_change(unit,(sc2OrderKind_t)kind,0,point);
        unit->order.kind=kind; unit->order.target=0;
        unit->order.origin=unit->s.origin2; unit->order.destination=*point; unit->order.returning=false;
        SC2_OrderMove(unit,point);
    }
    sc2_order_clear_targeting(client);
    gi.Write(PF_BYTE,&(int32_t){svc_temp_entity}); gi.Write(PF_BYTE,&(int32_t){TE_MOVE_CONFIRMATION});
    gi.Write(PF_POSITION,&(vec3_t){point->x,point->y,0}); gi.unicast(client);
    return true;
}
bool SC2_CommandTarget(edict_t *client, uint32_t number) {
    edict_t *edicts=globals.edicts;
    sc2TechAction_t const *pending=SC2_PendingAction(client,NULL);
    if (pending) {
        uint32_t issuer=0;
        SC2_PendingAction(client,&issuer);
        if (number>=globals.num_edicts || issuer>=globals.num_edicts || !sc2_order_selected(client,&edicts[issuer]) ||
            !sc2_order_resolve_action(&edicts[issuer],pending)) return false;
        edict_t *target=&edicts[number]; bool issued=false;
        edict_t *unit=&edicts[issuer];
        if (sc2_order_selected(client,unit) && sc2_order_resolve_action(unit,pending)) {
            if (pending->kind==SC2_TECH_ACTION_HARVEST)
                issued=SC2_HarvestStart(unit,target,pending->ability_id);
            else if (pending->kind==SC2_TECH_ACTION_BUILD)
                issued=SC2_ProductionEnqueue(unit,pending,&target->s.origin2,number);
        }
        if (issued) sc2_order_clear_targeting(client);
        return issued;
    }
    if (number>=globals.num_edicts || !edicts[number].inuse) return client->client->pending_order!=0;
    edict_t *target=&edicts[number];
    bool harvested=false;
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t *worker=&edicts[i];
        if (sc2_order_selected(client,worker)) harvested|=SC2_HarvestSmart(worker,target);
    }
    if (harvested) return true;
    if (client->client->pending_order && client->client->pending_order!=SC2_ORDER_ATTACK)
        return SC2_CommandPoint(client,&target->s.origin2);
    bool issued=false;
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t *unit=&edicts[i];
        sc2OrderKind_t attack_kind;
        if (!sc2_order_selected(client,unit) || !sc2_order_enemy(unit,target) ||
            !sc2_order_has_targetable_weapon(unit,target) ||
            !SC2_AttackCommandEnabled(unit) || (SC2_CommandEnabled(unit,"attack,Execute",&attack_kind) && attack_kind!=SC2_ORDER_ATTACK)) continue;
        SC2_HarvestCancel(unit);
        sc2_order_notify_change(unit,SC2_ORDER_ATTACK,number,&target->s.origin2);
        unit->order.kind=SC2_ORDER_ATTACK; unit->order.target=number;
        unit->order.destination=target->s.origin2;
        SC2_OrderMove(unit,&target->s.origin2); issued=true;
    }
    if (issued) sc2_order_clear_targeting(client);
    return issued || client->client->pending_order!=0;
}

void SC2_RunOrders(edict_t *unit) {
    if (!unit->unit.initialized || !SC2_UnitAlive(&unit->unit) ||
        (SC2_UnitHidden(&unit->unit) && !(unit->unit.target_flags&(1ull<<SC2_TARGET_BURIED))) ||
        (unit->unit.states & (1u<<SC2_UNIT_PAUSED))) return;
    uint32_t kind=unit->order.kind;
    if (kind==SC2_ORDER_NONE || kind==SC2_ORDER_MOVE) return;
    sc2WeaponPresentation_t weapon={0};
    cstring_t weapon_link=NULL;
    bool armed=false;
    edict_t *edicts=globals.edicts,*target=NULL;
    edict_t *explicit_target=unit->order.target<globals.num_edicts && unit->order.target ? &edicts[unit->order.target] : NULL;
    if (explicit_target && !sc2_order_enemy(unit,explicit_target)) explicit_target=NULL;
    bool auto_target=!explicit_target && SC2_AttackCommandEnabled(unit);
    bool best_in_range=false;
    float best_gap=INFINITY,best_distance=INFINITY;
    for (uint32_t w=0;w<unit->unit.weapon_n;w++) {
        sc2WeaponCombatView_t combat={0};
        uint32_t first=explicit_target ? explicit_target->s.number : globals.max_clients;
        uint32_t last=explicit_target ? first+1 : (auto_target ? globals.num_edicts : first);
        for (uint32_t i=first;i<last;i++) {
            edict_t *candidate=explicit_target ? explicit_target : &edicts[i];
            bool targetable=auto_target ? SC2_WeaponSlotCanAcquire(unit,candidate,w,&combat) :
                SC2_WeaponSlotCanTarget(unit,candidate,w,&combat);
            if (!sc2_order_enemy(unit,candidate) || !targetable) continue;
            float distance=MAX(0.0f,Vector2_distance(&unit->s.origin2,&candidate->s.origin2)-unit->unit.radius-candidate->unit.radius);
            bool in_range=distance>=combat.weapon.minimum_range && distance<=combat.weapon.range;
            if (auto_target && !in_range) continue;
            float gap=in_range ? 0.0f : distance<combat.weapon.minimum_range ? combat.weapon.minimum_range-distance : distance-combat.weapon.range;
            if (!target || (in_range && !best_in_range) ||
                (in_range==best_in_range && (gap<best_gap || (gap==best_gap && distance<best_distance)))) {
                best_in_range=in_range; best_gap=gap; best_distance=distance; target=candidate; weapon=combat.weapon;
                weapon_link=unit->unit.weapons[w].link; armed=true;
                unit->order.turreted=*unit->unit.weapons[w].turret!=0;
            }
        }
        if (!explicit_target && !auto_target) break;
    }
    if (!unit->order.turreted) unit->s.hover_value=0;
    if (explicit_target && !target) return;
    if (target && armed) {
        if (explicit_target) unit->order.target=target->s.number;
        float distance=MAX(0.0f,Vector2_distance(&unit->s.origin2,&target->s.origin2)-unit->unit.radius-target->unit.radius);
        if (distance<weapon.minimum_range) {
            if (kind==SC2_ORDER_ATTACK && unit->move.mobile) {
                vec2_t away={unit->s.origin2.x-target->s.origin2.x,unit->s.origin2.y-target->s.origin2.y};
                float length=Vector2_len(&away);
                if (length>0.0001f) {
                    float center_distance=weapon.minimum_range+unit->unit.radius+target->unit.radius;
                    vec2_t point={target->s.origin2.x+away.x/length*center_distance,
                                  target->s.origin2.y+away.y/length*center_distance};
                    if (!unit->move.moving || Vector2_distance(&unit->move.target,&point)>0.01f)
                        SC2_OrderMove(unit,&point);
                }
            }
            return;
        }
        if (distance>weapon.range) {
            if (kind!=SC2_ORDER_HOLD && kind!=SC2_ORDER_STOP &&
                (!unit->move.moving || Vector2_distance(&unit->move.target,&target->s.origin2)>0.5f)) SC2_OrderMove(unit,&target->s.origin2);
            return;
        }
        if (unit->move.moving) SC2_StopUnit(unit);
        if ((int32_t)(gi.GetTime()-unit->order.next_attack)>=0) {
            float face=atan2f(target->s.origin.y-unit->s.origin.y,target->s.origin.x-unit->s.origin.x);
            if (unit->order.turreted) { unit->order.turret_angle=face; unit->s.hover_value=SC2_PackTurretAngle(face); }
            else unit->s.angle=face;
            SC2_SetUnitAnimation(unit,"Attack");
            unit->order.next_attack=gi.GetTime()+(uint32_t)(weapon.period*1000);
            SC2_WeaponFire(unit,target,weapon_link);
            if (target->inuse && SC2_UnitAlive(&target->unit) && !target->order.kind && SC2_AttackCommandEnabled(target)) {
                sc2_order_notify_change(target,SC2_ORDER_ATTACK,unit->s.number,&unit->s.origin2);
                target->order.kind=SC2_ORDER_ATTACK; target->order.target=unit->s.number;
                target->order.destination=unit->s.origin2;
            }
        }
        return;
    }
    if (unit->order.target) SC2_CombatOrderChanged(unit);
    unit->order.target=0;
    if (kind==SC2_ORDER_PATROL && !unit->move.moving) {
        unit->order.returning=!unit->order.returning;
        SC2_OrderMove(unit,unit->order.returning ? &unit->order.origin : &unit->order.destination);
    } else if (kind==SC2_ORDER_ATTACK && !unit->move.moving && Vector2_distance(&unit->s.origin2,&unit->order.destination)>0.25f)
        SC2_OrderMove(unit,&unit->order.destination);
}
