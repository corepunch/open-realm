#include "g_sc2_local.h"
#include "common/sc2_coords.h"
#include "games/starcraft-2/common/sc2_minimap.h"
#include "server/routing.h"
#include "games/starcraft-2/common/sc2_map.h"
#include "games/starcraft-2/game/hud/hud.h"
#include "games/starcraft-2/game/skills/s_magazine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>

sc2Level_t sc2_level;

#define SC2_MOVE_SPEED  6.0f // world units/second; existing SC2 simulation speed
#define SC2_MOVE_EPS    0.25f // world units; existing destination arrival tolerance
#define SC2_MAX_COLLIDERS 256 // entities/query; bounds local collision candidates

struct game_import gi;
#ifdef BZ_TESTS
gameTestMedia_t game_test_media;
#endif
struct game_export globals;
static bool entity_is_pathing_ignored(edict_t const *ent);
static bool SC2_GalaxyStoragePath(cstring_t name, string_t out, uint32_t size) {
    return Game_StoragePath(&gi, GAME_STORAGE_SAVE, GAME_STORAGE_WRITE, name, out, size);
}
static cstring_t SC2_GalaxyMapName(void) {
    sc2Map_t const *map = SC2_MapCurrent();
    return map && map->map_name[0] ? map->map_name : NULL;
}
static bool SC2_GalaxySettingBool(cstring_t name, bool fallback) {
    cstring_t value=gi.CvarString ? gi.CvarString(name,fallback ? "1" : "0") : NULL;
    if(!value) return fallback;
    if(!strcmp(value,"1") || !strcasecmp(value,"true")) return true;
    if(!strcmp(value,"0") || !strcasecmp(value,"false")) return false;
    fprintf(stderr,"SC2 Galaxy: invalid boolean launch setting %s='%s'\n",name,value);
    return fallback;
}
static int32_t SC2_GalaxySettingInt(cstring_t name, int32_t fallback) {
    cstring_t value=gi.CvarString ? gi.CvarString(name,NULL) : NULL;
    if(!value || !*value) return fallback;
    char *end=NULL; long parsed=strtol(value,&end,10);
    if(!end || *end || parsed<INT32_MIN || parsed>INT32_MAX) {
        fprintf(stderr,"SC2 Galaxy: invalid integer launch setting %s='%s'\n",name,value);
        return fallback;
    }
    return (int32_t)parsed;
}
static cstring_t SC2_GalaxyCampaignEntry(int32_t campaign_index) {
    return campaign_index<0 ? NULL : SC2_MapCampaignEntryForSaveIndex((uint32_t)campaign_index);
}
static bool SC2_GalaxyCampaignBankIndexValid(int32_t campaign_index) {
    return SC2_GalaxyCampaignEntry(campaign_index)!=NULL;
}
static uint32_t SC2_GalaxyCampaignBankCount(int32_t player,int32_t campaign_index) {
    cstring_t entry=SC2_GalaxyCampaignEntry(campaign_index);
    if(player<0 || player>=SC2_GALAXY_HOST_PLAYERS || !entry) return 0;
    return SC2_MapCatalogFieldValueCount(19,entry,"CampaignData.CampaignBanks",player);
}
static cstring_t SC2_GalaxyCampaignBankName(int32_t player,int32_t campaign_index,uint32_t ordinal) {
    cstring_t entry=SC2_GalaxyCampaignEntry(campaign_index);
    if(player<0 || player>=SC2_GALAXY_HOST_PLAYERS || !entry || ordinal>=SC2_GalaxyCampaignBankCount(player,campaign_index)) return NULL;
    char path[96]; snprintf(path,sizeof(path),"CampaignData.CampaignBanks[%u]",ordinal);
    cstring_t value=SC2_MapCatalogFieldValue(19,entry,path,player);
    return value && *value ? value : NULL;
}
static void SC2_GalaxyApplySessionContext(void) {
    sc2GalaxySessionContext_t context={
        .test_config_type=SC2_GalaxySettingInt("sc2_galaxy_test_config_type",0),
        .test_map=SC2_GalaxySettingBool("sc2_galaxy_test_map",false),
        .test_map_auto=SC2_GalaxySettingBool("sc2_galaxy_test_map_auto",false),
        .examinable=SC2_GalaxySettingBool("sc2_galaxy_examinable",false),
        .online=SC2_GalaxySettingBool("online_mode",false),
        .transition_map=SC2_GalaxySettingBool("sc2_galaxy_transition_map",false),
        .blizzard_map=SC2_GalaxySettingBool("sc2_galaxy_blizzard_map",false),
        .data_fully_downloaded_players=(uint32_t)SC2_GalaxySettingInt("sc2_galaxy_data_fully_downloaded_players",0)
    };
    galaxy_set_session_context(&context);
    sc2GalaxyCampaignBankApi_t campaign_banks={SC2_GalaxyCampaignBankIndexValid,SC2_GalaxyCampaignBankCount,SC2_GalaxyCampaignBankName};
    galaxy_set_campaign_bank_api(&campaign_banks);
}

static uint32_t G_WriteClientDatagram(edict_t *ent, uint8_t *data, uint32_t size) {
    (void)ent;
    if (size < sizeof(uint16_t)) return 0;
    memset(data, 0, sizeof(uint16_t));
    return sizeof(uint16_t);
}

static edict_t sc2_edicts[SC2_MAX_EDICTS];
static struct client_s sc2_clients[SC2_MAX_CLIENTS];
static edict_t sc2_waypoints[SC2_MAX_EDICTS];

#include "g_unit.h"

static bool SC2_ObjectIsMobile(sc2MapObject_t const *object) {
    if (!object || object->type != SC2_OBJECT_UNIT) {
        return false;
    }
    if (object->mover[0]) {
        return strcasecmp(object->mover, "None") &&
               strcasecmp(object->mover, "Stationary");
    }
    if (object->unit_flags & SC2_UNIT_FLAG_MOVABLE) {
        return true;
    }
    return object->unit_properties[20] > 0.0f;
}

static float SC2_ObjectSpawnZ(sc2MapObject_t const *object, bool flying) {
    float terrain;

    if (!object) {
        return 0.0f;
    }
    if (object->flags & SC2_OBJECT_HEIGHT_ABSOLUTE) {
        return object->position.z + (flying ? object->move_height : 0.0f);
    }
    terrain = flying ? SC2_MapAirHeightAtPoint(object->position.x, object->position.y) :
                       SC2_MapHeightAtPoint(object->position.x, object->position.y);
    return terrain + object->position.z + (flying ? object->move_height : 0.0f);
}

static float SC2_ObjectRadius(sc2MapObject_t const *object) {
    if (!object) {
        return 0.0f;
    }
    if (object->radius > 0.0f) {
        return object->radius;
    }
    return object->type == SC2_OBJECT_UNIT ? 1.0f : 0.5f;
}

static float SC2_ObjectCollisionRadius(sc2MapObject_t const *object, float radius) {
    if (!object) {
        return radius;
    }
    if (!SC2_ObjectIsMobile(object) && object->footprint_radius > 0.0f) {
        return object->footprint_radius;
    }
    return radius;
}

/* Apply a resolved catalog object to an in-use unit, preserving vital percentages,
 * kills, ownership and selection. Called by SC2_UnitTransform after catalog lookup,
 * and by in-engine tests that construct objects directly. */
static bool SC2_UnitTransformFrom(edict_t *ent, sc2MapObject_t const *obj) {
    if (!ent || !ent->inuse || !ent->unit.initialized || !obj || !obj->model[0]) return false;
    bool const was_accounted=ent->economy.accounted;
    if (was_accounted && !SC2_EconomyUnaccountUnit(ent)) {
        fprintf(stderr,"SC2_UnitTransform: cannot remove previous supply accounting for unit %u\n",ent->s.number);
        return false;
    }
    float lp=SC2_UnitProperty(&ent->unit,1), ep=SC2_UnitProperty(&ent->unit,5), sp=SC2_UnitProperty(&ent->unit,9);
    float kills=ent->unit.kills; uint32_t player=ent->s.player, sel=ent->selected;
    sc2UnitState_t previous=ent->unit;
    SC2_UnitInit(ent,obj);
    SC2_HarvestInitResource(ent);
    ent->construction_complete=true;
    ent->economy_supply_provider_active=ent->unit.supplies_made>0.0f;
    if (was_accounted && !SC2_EconomyAccountUnit(ent)) {
        ent->unit=previous;
        if (!SC2_EconomyAccountUnit(ent))
            fprintf(stderr,"SC2_UnitTransform: failed to restore supply accounting for unit %u\n",ent->s.number);
        fprintf(stderr,"SC2_UnitTransform: cannot account transformed unit %u as '%s'\n",ent->s.number,obj->name);
        return false;
    }
    SC2_HarvestEntityTransformed(ent);
    ent->unit.map_id=previous.map_id; ent->unit.states=previous.states; ent->unit.ai_options=previous.ai_options;
    memcpy(ent->unit.custom,previous.custom,sizeof(ent->unit.custom));
    memcpy(ent->unit.cooldowns,previous.cooldowns,sizeof(ent->unit.cooldowns));
    ent->unit.cooldown_n=previous.cooldown_n;
    SC2_UnitSetProperty(&ent->unit,1,lp); SC2_UnitSetProperty(&ent->unit,5,ep); SC2_UnitSetProperty(&ent->unit,9,sp);
    ent->unit.kills=kills; ent->s.player=player; ent->selected=sel;
    ent->s.model=G_RegisterModel(obj->model); ent->s.radius=SC2_ObjectRadius(obj);
    ent->collision=SC2_ObjectCollisionRadius(obj,ent->s.radius);
    ent->move.mobile=SC2_ObjectIsMobile(obj);
    if (ent->move.mobile) ent->svflags|=SVF_MONSTER; else ent->svflags&=~SVF_MONSTER;
    ent->move.flying=!strcasecmp(obj->mover,"Fly");
    ent->move.moving=false; ent->move.path.valid=false; ent->s.ability=0; ent->order.kind=0; ent->order.target=0;
    SC2_UnitAnimation(ent,"Stand"); SC2_UnitChanged(ent);
    return true;
}
static bool SC2_UnitTransform(edict_t *ent, cstring_t newType) {
    sc2MapObject_t obj;
    if (!SC2_MapResolveUnit(newType,&obj) || !obj.model[0]) return false;
    if (!SC2_UnitTransformFrom(ent,&obj)) return false;
    SC2_ProductionCancel(ent,true);
    return true;
}
bool SC2_ProductionTransformUnit(edict_t *ent,cstring_t newType) {
    sc2MapObject_t obj;
    return SC2_MapResolveUnit(newType,&obj) && obj.model[0] && SC2_UnitTransformFrom(ent,&obj);
}

static uint32_t SC2_EdictNumber(edict_t const *ent) {
    if (!ent || ent < sc2_edicts || ent >= sc2_edicts + SC2_MAX_EDICTS) {
        return SC2_MAX_EDICTS;
    }
    return (uint32_t)(ent - sc2_edicts);
}

/* Flying movers retain their catalog-authored clearance while crossing terrain tiers. */
static void SC2_LinkUnit(edict_t *ent) {
    uint32_t number = SC2_EdictNumber(ent);
    float terrain = sc2_edicts[number].move.flying ? SC2_MapAirHeightAtPoint(ent->s.origin2.x, ent->s.origin2.y) :
                                              SC2_MapHeightAtPoint(ent->s.origin2.x, ent->s.origin2.y);

    ent->s.origin.x = ent->s.origin2.x;
    ent->s.origin.y = ent->s.origin2.y;
    ent->s.origin.z = terrain + sc2_edicts[number].move.height;
    gi.LinkEntity(ent);
}

/* Galaxy UnitSetHeight takes an absolute world-space height. Movement stores the
 * clearance above local terrain, so convert at each step instead of treating
 * the requested world Z as a terrain-relative offset. */
static void SC2_GalaxyUnitSetHeight(void *ptr,float world_z,float duration) {
    edict_t *ent=ptr;
    uint32_t number=SC2_EdictNumber(ent);
    if (number>=SC2_MAX_EDICTS || !ent->inuse || !isfinite(world_z) || !isfinite(duration) || duration<0.0f) return;
    float terrain=ent->move.flying ? SC2_MapAirHeightAtPoint(ent->s.origin2.x,ent->s.origin2.y) :
                                      SC2_MapHeightAtPoint(ent->s.origin2.x,ent->s.origin2.y);
    float current_world=terrain+ent->move.height;
    if (duration==0.0f) {
        ent->move.height=world_z-terrain;
        ent->move.height_duration=0.0f;
        ent->unit.height=ent->move.height;
        SC2_LinkUnit(ent);
        return;
    }
    ent->move.height_start=current_world;
    ent->move.height_target=world_z;
    ent->move.height_elapsed=0.0f;
    ent->move.height_duration=duration;
}
static float SC2_GalaxyUnitWeaponCooldown(void *ptr) {
    edict_t *ent=ptr;
    if (SC2_EdictNumber(ent)>=SC2_MAX_EDICTS || !ent->inuse) return 0.0f;
    int32_t remaining=(int32_t)(ent->order.next_attack-gi.GetTime());
    return remaining>0 ? (float)remaining/1000.0f : 0.0f;
}
static void SC2_GalaxyUnitSetWeaponCooldown(void *ptr,float seconds) {
    edict_t *ent=ptr;
    if (SC2_EdictNumber(ent)>=SC2_MAX_EDICTS || !ent->inuse || !isfinite(seconds) || seconds<0.0f) return;
    double ms=(double)seconds*1000.0;
    if (ms>UINT32_MAX/2u) ms=UINT32_MAX/2u;
    ent->order.next_attack=gi.GetTime()+(uint32_t)lrint(ms);
}
static void SC2_GalaxyUnitSetScale(void *ptr,float scale) {
    edict_t *ent=ptr;
    if (!ent || SC2_EdictNumber(ent)>=SC2_MAX_EDICTS || !ent->inuse || !isfinite(scale) || scale<=0.0f) return;
    ent->s.scale=scale;
    if (gi.LinkEntity) gi.LinkEntity(ent);
}

static bool SC2_GalaxyWeaponExists(cstring_t link) {
    sc2WeaponPresentation_t view;
    return link && SC2_MapWeaponFields(link,&view);
}
static bool SC2_GalaxyUnitWeaponQuery(void *ptr,int index,int query,int argument,bool maximum,float *value) {
    edict_t *ent=ptr;
    if (!ent || SC2_EdictNumber(ent)>=SC2_MAX_EDICTS || !ent->inuse || !ent->unit.initialized || !value) return false;
    sc2UnitState_t *unit=&ent->unit; sc2WeaponPresentation_t weapon;
    if (index<1 || index>unit->weapon_n) return false;
    bool fields=SC2_MapWeaponFields(unit->weapons[index-1].link,&weapon);
    if (!fields) return false;
    if (query==SC2_GALAXY_WEAPON_PERIOD) *value=weapon.period;
    else if (query==SC2_GALAXY_WEAPON_RANGE) *value=weapon.range;
    else if (query==SC2_GALAXY_WEAPON_TARGET_PLANE) {
        if (argument<0 || argument>1) return false;
        uint64_t bit=1ull<<(argument?SC2_TARGET_AIR:SC2_TARGET_GROUND);
        uint64_t other=1ull<<(argument?SC2_TARGET_GROUND:SC2_TARGET_AIR);
        uint64_t plane_required=weapon.target_required&((1ull<<SC2_TARGET_AIR)|(1ull<<SC2_TARGET_GROUND));
        *value=!(weapon.target_excluded&bit) && !(plane_required&other);
    } else if (query==SC2_GALAXY_WEAPON_DAMAGE) {
        if (argument < -1 || argument>=SC2_DAMAGE_ATTRIBUTE_COUNT) return false;
        if (!SC2_MapWeaponPresentation(unit->weapons[index-1].link,&weapon)) return false;
        float result=maximum?0.0f:INFINITY;
        for (int i=0;i<weapon.effect_count;i++) {
            sc2DamageEffect_t const *effect=&weapon.effects[i]; float amount=effect->amount;
            if (argument >= 0 && (effect->attribute_bonus_mask&(1u<<argument)))
                amount+=effect->attribute_bonus[argument];
            result=maximum?MAX(result,amount):MIN(result,amount);
        }
        if (!isfinite(result)) result=weapon.damage;
        *value=result;
    } else return false;
    return true;
}
static bool SC2_GalaxyUnitHarvest(void *ptr,int resource_kind,bool *harvesting,float *carried) {
    edict_t *worker=ptr;
    if (!worker || SC2_EdictNumber(worker)>=SC2_MAX_EDICTS || !worker->inuse ||
        resource_kind<SC2_TECH_RESOURCE_MINERALS || resource_kind>SC2_TECH_RESOURCE_CUSTOM || !harvesting || !carried) return false;
    *harvesting=worker->harvest.phase!=SC2_HARVEST_IDLE && worker->harvest.resource_kind==resource_kind;
    *carried=*harvesting ? worker->harvest.carried : 0.0f;
    return true;
}
static bool SC2_GalaxyUnitThreatens(void *attacker_ptr,void *target_ptr,cstring_t alternate_type) {
    edict_t *attacker=attacker_ptr,*target=target_ptr;
    if (!attacker || !target || !attacker->inuse || !target->inuse || !target->unit.initialized || !SC2_UnitAlive(&target->unit)) return false;
    sc2UnitState_t *victim=&target->unit;
    if (alternate_type && *alternate_type) {
        sc2UnitWeapon_t weapons[SC2_UNIT_WEAPONS]={0};
        uint32_t count=SC2_MapUnitWeapons(alternate_type,weapons,SC2_UNIT_WEAPONS);
        for (uint32_t i=0;i<count;i++) {
            sc2WeaponPresentation_t weapon;
            if (SC2_MapWeaponFields(weapons[i].link,&weapon) &&
                (victim->target_flags&weapon.target_required)==weapon.target_required && !(victim->target_flags&weapon.target_excluded)) return true;
        }
        return false;
    }
    if (!attacker->unit.initialized) return false;
    for (int i=0;i<attacker->unit.weapon_n;i++) {
        sc2UnitWeapon_t const *slot=&attacker->unit.weapons[i]; sc2WeaponPresentation_t weapon;
        if (slot->disabled || slot->catalog_disabled || !SC2_MapWeaponFields(slot->link,&weapon)) continue;
        if ((victim->target_flags&weapon.target_required)==weapon.target_required && !(victim->target_flags&weapon.target_excluded)) return true;
    }
    return false;
}
static uint64_t SC2_GalaxyUnitFilterFlags(void *ptr) {
    edict_t *ent=ptr; uint64_t flags=0;
    if (!ent || SC2_EdictNumber(ent)>=SC2_MAX_EDICTS || !ent->inuse || !ent->unit.initialized) return 0;
    sc2UnitState_t const *unit=&ent->unit;
    for (int i=0;i<unit->behavior_n;i++) if (unit->behaviors[i].count>0) {
        sc2UnitBehaviorRuntime_t const *behavior=SC2_MapBehaviorRuntime(unit->behaviors[i].link);
        if (!behavior) continue;
        if (behavior->state_flags&SC2_BEHAVIOR_STATE_CLOAK) flags|=1ull<<SC2_TARGET_CLOAKED;
        if (behavior->state_flags&SC2_BEHAVIOR_STATE_BENIGN) flags|=1ull<<SC2_TARGET_BENIGN;
        if (behavior->state_flags&SC2_BEHAVIOR_STATE_PASSIVE) flags|=1ull<<SC2_TARGET_PASSIVE;
    }
    return flags;
}
static bool SC2_GalaxyUnitTestFlag(cstring_t type,int index) { return SC2_MapUnitTestFlag(type,index); }
static bool SC2_GalaxyUnitTestAttribute(cstring_t type,int index) { return SC2_MapUnitTestAttribute(type,index); }
static bool SC2_GalaxyUnitTypeExists(cstring_t type) { return SC2_MapUnitTypeExists(type); }
static uint32_t SC2_GalaxyTechReverseCount(bool upgrade,cstring_t id) {
    return upgrade ? SC2_MapTechUpgradeProducerCount(id) : SC2_MapTechUnitProducerCount(id);
}
static bool SC2_GalaxyTechReverseCommand(bool upgrade,cstring_t id,uint32_t index,char *ability,size_t cap,int32_t *command) {
    sc2TechAction_t const *action=upgrade ? SC2_MapTechUpgradeProducerAt(id,index) :
        SC2_MapTechUnitProducerAt(id,index);
    if (!action || !ability || !cap || !command) return false;
    strlcpy(ability,action->ability_id,cap); *command=action->command_index; return true;
}

static uint32_t SC2_ClientPlayer(edict_t const *ent) {
    return ent && ent->client ? ent->client->ps.number : 1;
}

static bool SC2_CanSelectUnit(edict_t const *ent) {
    uint32_t number=SC2_EdictNumber(ent);
    return number<SC2_MAX_EDICTS && ent->inuse && ent->s.model &&
        (ent->unit.initialized ? SC2_UnitAlive(&ent->unit) &&
        (ent->unit.states & (1u<<SC2_UNIT_SELECTABLE)) && !SC2_UnitHidden(&ent->unit) : ent->move.mobile);
}
static bool SC2_IsSelectable(edict_t const *ent, uint32_t player) {
    return SC2_CanSelectUnit(ent) && ent->s.player==player;
}

/* Selection replaces membership, including empty/invalid requests, then reconciles the client cache. */
static void SC2_Select(edict_t *clent, uint32_t argc, cstring_t argv[]) {
    uint32_t player = SC2_ClientPlayer(clent), request_count = 0, count = 0;
    uint32_t ids[MAX_SELECTED_ENTITIES];
    uint32_t requested[MAX_SELECTED_ENTITIES];
    bool desired[SC2_MAX_EDICTS] = { false };
    bool changed[SC2_MAX_EDICTS] = { false };

    for (uint32_t i = 1; i < argc && request_count < MAX_SELECTED_ENTITIES; i++) {
        uint32_t num = (uint32_t)atoi(argv[i]);
        if (num >= (uint32_t)globals.num_edicts || !SC2_CanSelectUnit(&sc2_edicts[num]) || (!sc2_edicts[num].unit.initialized && sc2_edicts[num].s.player!=player)) continue;
        if (!desired[num]) { desired[num] = true; requested[request_count++] = num; }
    }
    FOR_LOOP(i, globals.num_edicts) {
        bool selected = (sc2_edicts[i].selected & (1u << player)) != 0;
        if (selected != desired[i]) changed[i] = SC2_UnitSelectionAssign(&sc2_edicts[i], (int)player, desired[i]);
    }
    /* Apply the full input set before firing callbacks so later entries cannot overwrite their changes. */
    FOR_LOOP(i, globals.num_edicts) if (changed[i] && sc2_edicts[i].inuse &&
            (((sc2_edicts[i].selected & (1u << player)) != 0) == desired[i]) &&
            (!desired[i] || (SC2_CanSelectUnit(&sc2_edicts[i]) &&
                (sc2_edicts[i].unit.initialized || sc2_edicts[i].s.player == player))))
        SC2_UnitSelectionPublish(&sc2_edicts[i], (int)player, desired[i]);
    /* Event callbacks may change membership synchronously; serialize requested survivors first. */
    bool included[SC2_MAX_EDICTS] = { false };
    FOR_LOOP(i, request_count) {
        uint32_t num = requested[i];
        if (sc2_edicts[num].inuse && (sc2_edicts[num].selected & (1u << player))) {
            ids[count++] = num; included[num] = true;
        }
    }
    FOR_LOOP(i, globals.num_edicts)
        if ((sc2_edicts[i].selected & (1u << player)) && !included[i] && count < MAX_SELECTED_ENTITIES) ids[count++] = i;
    gi.Write(PF_BYTE, &(int32_t){svc_set_selection});
    gi.Write(PF_BYTE, &(int32_t){count});
    FOR_LOOP(i, count) gi.Write(PF_LONG, &(int32_t){ids[i]});
    gi.unicast(clent);
    /* This packet includes the complete current set, so it also drains any script dirtiness. */
    sc2_level.selection_dirty &= ~(1u << player);
}

/* Galaxy UnitSelect changes membership on the server; send each affected client its list once per frame. */
static void SC2_FlushScriptSelection(void) {
    FOR_LOOP(c, globals.max_clients) {
        edict_t *clent = &sc2_edicts[c];
        uint32_t player = SC2_ClientPlayer(clent), count = 0;
        uint32_t ids[MAX_SELECTED_ENTITIES];
        if (!clent->client || player >= 32 || !(sc2_level.selection_dirty & (1u << player))) continue;
        for (uint32_t i = globals.max_clients; i < (uint32_t)globals.num_edicts && count < MAX_SELECTED_ENTITIES; i++)
            if (sc2_edicts[i].inuse && (sc2_edicts[i].selected & (1u << player))) ids[count++] = i;
        gi.Write(PF_BYTE, &(int32_t){svc_set_selection});
        gi.Write(PF_BYTE, &(int32_t){count});
        FOR_LOOP(i, count) gi.Write(PF_LONG, &(int32_t){ids[i]});
        gi.unicast(clent);
    }
    sc2_level.selection_dirty = 0;
}

/* Snapshot frames address the M3 sequence timeline, not the server's absolute clock. */
static void SC2_UnitAnimation(edict_t *ent, cstring_t name) {
    sc2MoveState_t *move = &sc2_edicts[SC2_EdictNumber(ent)].move;
    move->anim = G_GetAnimation(ent->s.model, name);
    move->animtime = gi.GetTime();
    if (!move->anim) {
        fprintf(stderr, "SC2: unit %u model %u has no '%s' animation\n", ent->s.number, ent->s.model, name);
        return;
    }
    ent->s.frame = move->anim->interval[0];
}

void SC2_StopUnit(edict_t *ent) {
    uint32_t number = SC2_EdictNumber(ent);
    if (number >= SC2_MAX_EDICTS) {
        return;
    }
    sc2_edicts[number].move.moving = false;
    SC2_UnitAnimation(ent, "Stand");
    ent->s.ability = 0;
}

void SC2_UpdateUnit(edict_t *unit) { SC2_UnitChanged(unit); }
void SC2_SetUnitAnimation(edict_t *unit, cstring_t name) { SC2_UnitAnimation(unit,name); }

void SC2_OrderMove(edict_t *ent, vec2_t const *target) {
    uint32_t number = SC2_EdictNumber(ent);
    vec2_t pathable = *target;

    if (number >= SC2_MAX_EDICTS || !sc2_edicts[number].move.mobile || !SC2_UnitCanMove(number)) {
        return;
    }
    if (!sc2_edicts[number].move.flying && !CM_ClosestPathablePointForRadius(target, ent->collision, &pathable)) return;
    sc2_edicts[number].move.target = pathable;
    sc2_edicts[number].move.moving = true;
    sc2_edicts[number].move.path.valid = false;
    sc2_edicts[number].move.speed = sc2_edicts[number].unit.initialized ? sc2_edicts[number].unit.speed : SC2_MOVE_SPEED;
    sc2_waypoints[number].s.origin2 = pathable;
    sc2_waypoints[number].s.origin.z = SC2_MapHeightAtPoint(pathable.x, pathable.y);
    SC2_UnitAnimation(ent, "Stand");
    ent->s.ability = 0;
}

static void SC2_MoveSelected(edict_t *clent, vec2_t const *target) {
    uint32_t player = SC2_ClientPlayer(clent);
    bool issued = false;

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = &sc2_edicts[i];
        if (!(ent->selected & (1 << player)) || !SC2_IsSelectable(ent, player)) {
            continue;
        }
        /* Smart point orders use the same authored Move permission as buttons. */
        if (ent->unit.initialized && !SC2_CommandEnabled(ent, "move,Move", NULL)) continue;
        SC2_HarvestCancel(ent);
        ent->order.kind=1; ent->order.target=0;
        SC2_OrderMove(ent,target);
        issued=true;
    }
    if (!issued) {
        return;
    }
    gi.Write(PF_BYTE, &(int32_t){svc_temp_entity});
    gi.Write(PF_BYTE, &(int32_t){TE_MOVE_CONFIRMATION});
    gi.Write(PF_POSITION, &(vec3_t){target->x, target->y, 0});
    gi.unicast(clent);
}

static void SC2_MoveToTargetEntity(edict_t *clent, uint32_t target_number) {
    if (target_number >= (uint32_t)globals.num_edicts || !sc2_edicts[target_number].inuse) {
        return;
    }
    SC2_MoveSelected(clent, &sc2_edicts[target_number].s.origin2);
}

/* Use WC3's swept static-path check for both steering candidates and committed steps. */
static bool SC2_MoveIsValid(edict_t *ent, vec2_t const *point) {
    return sc2_edicts[SC2_EdictNumber(ent)].move.flying || CM_LineIsWalkableForRadius(&ent->s.origin2, point, ent->collision);
}

static void SC2_RunUnit(edict_t *ent) {
    uint32_t number = SC2_EdictNumber(ent);
    vec2_t to_goal;
    vec2_t dir;
    float dist;
    float step;

    if (number >= SC2_MAX_EDICTS || !sc2_edicts[number].move.moving || !SC2_UnitCanMove(number)) {
        return;
    }
    to_goal = Vector2_sub(&sc2_edicts[number].move.target, &ent->s.origin2);
    dist = Vector2_len(&to_goal);
    step = sc2_edicts[number].move.speed * (FRAMETIME / 1000.0f);
    if (dist <= step + SC2_MOVE_EPS && (sc2_edicts[number].move.flying ||
        CM_LineIsWalkableForRadius(&ent->s.origin2, &sc2_edicts[number].move.target, ent->collision))) {
        ent->s.origin2 = sc2_edicts[number].move.target;
        SC2_LinkUnit(ent);
        SC2_StopUnit(ent);
        return;
    }
    /* Use the WC3 router's radius-aware direct test, cached incremental field, and bounded A* accelerator. */
    if (sc2_edicts[number].move.flying || CM_LineIsWalkableForRadius(&ent->s.origin2, &sc2_edicts[number].move.target, ent->collision)) {
        sc2_edicts[number].move.path.valid = false;
        dir = to_goal;
    } else {
        uint32_t flow = CM_RequestHeatmapForRadius(&sc2_waypoints[number], ent->collision);
        if (!flow) {
            pathAccelParams_t params = { &ent->s.origin2, &sc2_edicts[number].move.target, ent->collision, 0 };
            if (!CM_AccelerateRoute(&sc2_edicts[number].move.path, &params, &dir)) return;
        } else {
            sc2_edicts[number].move.path.valid = false;
            dir = get_flow_direction(flow, ent->s.origin2.x, ent->s.origin2.y);
            if (Vector2_len(&dir) <= 0.001f) {
                vec2_t closest;
                if (!CM_FlowCanReach(flow, ent->s.origin2.x, ent->s.origin2.y) &&
                    CM_ClosestReachablePointForRadius(&ent->s.origin2, &sc2_edicts[number].move.target, ent->collision, &closest))
                    SC2_OrderMove(ent, &closest);
                return;
            }
        }
    }
    Vector2_normalize(&dir);
    if (!(sc2_edicts[number].unit.states & (1u<<SC2_UNIT_TURN_SUPPRESSED))) ent->s.angle = atan2f(dir.y, dir.x);
    vec2_t next = Vector2_mad(&ent->s.origin2, step, &dir);
    if (!SC2_MoveIsValid(ent, &next)) {
        /* WC3 resolves blocked flow steps with local steering; SC2 previously stalled at the same corner forever. */
        routeSlide_t slide = { .ent = ent, .angle = ent->s.angle, .dist = step,
            .rings = BZ_ROUTE_SLIDE_RINGS, .valid = SC2_MoveIsValid };
        ent->s.angle = CM_SlideRoute(&slide);
        next = Vector2_mad(&ent->s.origin2, step, &MAKE(vec2_t, cosf(ent->s.angle), sinf(ent->s.angle)));
        if (!SC2_MoveIsValid(ent, &next)) return;
    }
    if (ent->order.turreted) { ent->order.turret_angle=ent->s.angle; ent->s.hover_value=SC2_PackTurretAngle(ent->s.angle); }
    if (!ent->s.ability) { SC2_UnitAnimation(ent, "Walk"); ent->s.ability = 1; }
    ent->s.origin2 = next;
    SC2_LinkUnit(ent);
}

static bool sc2_collision_filter(edict_t const *ent) {
    return ent && ent->inuse && !SC2_UnitIsBurrowed(&ent->unit) && !(ent->svflags & SVF_DEADMONSTER) && ent->s.model && ent->collision > 0;
}

static void SC2_PushEntity(edict_t *ent, float distance, vec2_t const *dir) {
    vec2_t next = Vector2_mad(&ent->s.origin2, distance, dir);
    if (!CM_LineIsWalkableForRadius(&ent->s.origin2, &next, ent->collision)) return;
    ent->s.origin2 = next;
    SC2_LinkUnit(ent);
}

static void SC2_SolveCollisions(void) {
    edict_t *colliders[SC2_MAX_COLLIDERS];

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *a = &sc2_edicts[i];
        if (!sc2_edicts[i].move.mobile || sc2_edicts[i].move.flying || !a->inuse || SC2_UnitIsBurrowed(&a->unit) || a->collision <= 0) {
            continue;
        }
        uint32_t num = gi.BoxEdicts(&a->bounds, colliders, SC2_MAX_COLLIDERS, sc2_collision_filter);
        FOR_LOOP(j, num) {
            edict_t *b = colliders[j];
            uint32_t bnum = SC2_EdictNumber(b);
            float radius;
            float distance;
            vec2_t d;

            if (b == a) {
                continue;
            }
            if (bnum < SC2_MAX_EDICTS && sc2_edicts[bnum].move.mobile && bnum >= i) {
                continue;
            }
            radius = a->collision + b->collision;
            distance = Vector2_distance(&a->s.origin2, &b->s.origin2);
            if (distance >= radius || distance <= 0.001f) {
                continue;
            }
            d = Vector2_sub(&a->s.origin2, &b->s.origin2);
            Vector2_normalize(&d);
            if (bnum < SC2_MAX_EDICTS && sc2_edicts[bnum].move.mobile) {
                SC2_PushEntity(a, (radius - distance) * 0.5f, &d);
                SC2_PushEntity(b, -(radius - distance) * 0.5f, &d);
            } else {
                SC2_PushEntity(a, radius - distance, &d);
            }
        }
    }
}

/* -------------------------------------------------------------------------
 * Galaxy callbacks — bridge between galaxy_host.c natives and SC2 game state.
 * ------------------------------------------------------------------------- */
/* playerState.viewangles is ROTATE_ZYX {pitch, roll, yaw}; SC2CAMERA.angles is {pitch, yaw, height}. */
static vec3_t SC2_ViewAngles(vec3_t const *camera_angles) {
    return SC2_EulerFromCamera(camera_angles->x, camera_angles->y);
}

static vec3_t SC2_CameraAnglesFromPlayer(player_t const *ps) {
    return SC2_CameraFromEuler(&ps->viewangles, ps->vieworigin.z - SC2_MapHeightAtPoint(ps->vieworigin.x, ps->vieworigin.y));
}

static void SC2_WriteCamera(vec2_t const *origin, vec3_t const *angles, float distance, float fov) {
    gameCamera_t defaults;

    CL_GameDefaultCamera(&defaults);
    defaults.fov = fov;
    FOR_LOOP(i, SC2_MAX_CLIENTS) {
        sc2_clients[i].ps.vieworigin = (vec3_t){
            origin->x, origin->y, SC2_MapHeightAtPoint(origin->x, origin->y) + angles->z
        };
        sc2_edicts[i].s.origin = sc2_clients[i].ps.vieworigin;
        sc2_clients[i].ps.viewangles = SC2_ViewAngles(angles);
        sc2_clients[i].ps.distance = distance;
        player_set_lens(&sc2_clients[i].ps, &defaults);
    }
}

static float SC2_CameraEyeZ(sc2Camera_t const *camera) {
    return CM_GetHeightAtPoint(camera->origin.x, camera->origin.y) + camera->angles.z +
           sinf((float)DEG2RAD(camera->angles.x)) * camera->distance;
}

/* CameraApplyInfo durations author server snapshots; clients only smooth between those samples. */
static void SC2_UpdateCamera(void) {
    uint32_t now = gi.GetTime();
    uint32_t duration = sc2_level.camera.end_time - sc2_level.camera.start_time;
    sc2Camera_t *a = &sc2_level.camera.old, *b = &sc2_level.camera.state;
    sc2Camera_t cur;
    float k;

    if (!duration || now >= sc2_level.camera.end_time) {
        SC2_WriteCamera(&b->origin, &b->angles, b->distance, b->fov);
        if (duration && sc2_level.camera.log_stage < 2) {
#ifdef SC2_DEBUG_CUTSCENE
            float ground = CM_GetHeightAtPoint(b->origin.x, b->origin.y), eye_z = SC2_CameraEyeZ(b);
            fprintf(stderr, "SC2 camera move: end t=1.00 target=(%.2f %.2f) terrain=%.2f eye_z=%.2f clearance=%.2f pitch=%.2f yaw=%.2f dist=%.2f\n",
                b->origin.x, b->origin.y, ground, eye_z, eye_z - ground, b->angles.x, b->angles.y, b->distance);
#endif
            sc2_level.camera.log_stage = 2;
        }
        return;
    }
    k = (now - sc2_level.camera.start_time) / (float)duration;
    cur.origin = Vector2_lerp(&a->origin, &b->origin, k);
    cur.angles = (vec3_t){ LerpNumber(a->angles.x, b->angles.x, k), SC2_LerpDegrees(a->angles.y, b->angles.y, k),
                            LerpNumber(a->angles.z, b->angles.z, k) };
    cur.distance = LerpNumber(a->distance, b->distance, k);
    cur.fov = LerpNumber(a->fov, b->fov, k);
    SC2_WriteCamera(&cur.origin, &cur.angles, cur.distance, cur.fov);
    if (k >= 0.5f && !sc2_level.camera.log_stage) {
#ifdef SC2_DEBUG_CUTSCENE
        float ground = CM_GetHeightAtPoint(cur.origin.x, cur.origin.y), eye_z = SC2_CameraEyeZ(&cur);
        fprintf(stderr, "SC2 camera move: mid t=%.2f target=(%.2f %.2f) terrain=%.2f eye_z=%.2f clearance=%.2f pitch=%.2f yaw=%.2f dist=%.2f\n",
            k, cur.origin.x, cur.origin.y, ground, eye_z, eye_z - ground, cur.angles.x, cur.angles.y, cur.distance);
#endif
        sc2_level.camera.log_stage = 1;
    }
}

static void SC2_GalaxySetCamera(float target_x, float target_y,
                                float yaw, float pitch,
                                float dist, float fov, float height_offset, float duration) {
    SC2_UpdateCamera();

    sc2_level.camera.old = (sc2Camera_t){
        { sc2_clients[0].ps.vieworigin.x, sc2_clients[0].ps.vieworigin.y },
        SC2_CameraAnglesFromPlayer(&sc2_clients[0].ps),
        sc2_clients[0].ps.distance, sc2_clients[0].ps.fov };
    sc2_level.camera.state = (sc2Camera_t){ { target_x, target_y }, { pitch, yaw, height_offset }, dist, fov };
    sc2_level.camera.start_time = gi.GetTime();
    sc2_level.camera.end_time = sc2_level.camera.start_time + (uint32_t)(MAX(0.0f, duration) * 1000.0f);
    sc2_level.camera.log_stage = duration > 0.0f ? 0 : 2;
    SC2_UpdateCamera();
#ifdef SC2_DEBUG_CUTSCENE
    if (duration > 0.0f) {
        float ground = CM_GetHeightAtPoint(sc2_level.camera.old.origin.x, sc2_level.camera.old.origin.y);
        float eye_z = SC2_CameraEyeZ(&sc2_level.camera.old);
        fprintf(stderr, "SC2 camera move: start t=0.00 target=(%.2f %.2f) terrain=%.2f eye_z=%.2f clearance=%.2f -> target=(%.2f %.2f) duration=%.2f\n",
                sc2_level.camera.old.origin.x, sc2_level.camera.old.origin.y, ground, eye_z,
            eye_z - ground, target_x, target_y, duration);
        fprintf(stderr, "SC2_GalaxySetCamera: target=(%.1f,%.1f) yaw=%.1f pitch=%.1f dist=%.1f fov=%.1f height=%.2f duration=%.2f\n",
            target_x, target_y, yaw, pitch, dist, fov, height_offset, duration);
    }
#endif
}

static void SC2_GalaxyCinematicMode(bool enable, float duration) {
    (void)duration;
    sc2_level.cinematic = enable;
    FOR_LOOP(i, SC2_MAX_CLIENTS)
        sc2_clients[i].ps.client_ui_state = enable ? CLIENT_UI_CINEMATIC : CLIENT_UI_GAME;
}

static void SC2_GalaxyCinematicFade(float alpha, float duration) {
    (void)duration; /* TODO: interpolated fade */
    sc2_level.cinefade = alpha;
    FOR_LOOP(i, SC2_MAX_CLIENTS)
        sc2_clients[i].ps.cinefade = alpha;
}

/* Camera lookup: find SC2_OBJECT_CAMERA in the loaded map by integer ID. */
static bool SC2_GalaxyGetCameraById(uint32_t map_id,
    float *tx, float *ty, float *tz,
    float *pitch, float *yaw, float *dist, float *fov, float *height_offset) {
    sc2Map_t const *map = SC2_MapCurrent();
    if (!map) return false;
    FOR_LOOP(i, map->num_objects) {
        sc2MapObject_t const *obj = &map->objects[i];
        if (obj->type == SC2_OBJECT_CAMERA && obj->id == map_id) {
            *tx = obj->camera.target.x;  *ty = obj->camera.target.y;  *tz = obj->camera.target.z;
            *pitch = obj->camera.pitch;  *yaw = obj->camera.yaw;
            *dist  = obj->camera.distance;  *fov = obj->camera.fov;
            *height_offset = obj->camera.height_offset;
            fprintf(stderr, "SC2_GalaxyGetCameraById: id=%u target=(%.1f,%.1f,%.1f) pitch=%.1f yaw=%.1f dist=%.1f fov=%.1f\n",
                    map_id, *tx, *ty, *tz, *pitch, *yaw, *dist, *fov);
            return true;
        }
    }
    fprintf(stderr, "SC2_GalaxyGetCameraById: id=%u not found in map\n", map_id);
    return false;
}

/* Point lookup: find SC2_OBJECT_POINT in the loaded map by integer ID. */
static bool SC2_GalaxyGetPointById(uint32_t map_id, float *x, float *y) {
    sc2Map_t const *map = SC2_MapCurrent();
    if (!map) return false;
    FOR_LOOP(i, map->num_objects) {
        sc2MapObject_t const *obj = &map->objects[i];
        if (obj->type == SC2_OBJECT_POINT && obj->id == map_id) {
            *x = obj->position.x;  *y = obj->position.y;
            return true;
        }
    }
    fprintf(stderr, "SC2_GalaxyGetPointById: id=%u not found\n", map_id);
    return false;
}

/* Unit model lookup: prefer an already-resolved M3 path from an existing map
 * object with a matching type_name, then fall back to the persistent unit
 * catalog for units created purely at runtime (e.g. cinematic UnitCreate). */
static char const *SC2_GalaxyGetUnitModel(cstring_t unit_type) {
    sc2Map_t const *map = SC2_MapCurrent();
    cstring_t catalog_model;
    if (!unit_type || !*unit_type) return "";
    if (map) {
        FOR_LOOP(i, map->num_objects) {
            sc2MapObject_t const *obj = &map->objects[i];
            if (obj->type == SC2_OBJECT_UNIT && obj->model[0] &&
                (!strcasecmp(obj->type_name, unit_type) || !strcasecmp(obj->name, unit_type))) {
                fprintf(stderr, "SC2_GalaxyGetUnitModel: %s -> %s\n", unit_type, obj->model);
                return obj->model;
            }
        }
    }
    catalog_model = SC2_MapResolveUnitModel(unit_type);
    if (catalog_model && catalog_model[0]) {
        fprintf(stderr, "SC2_GalaxyGetUnitModel: %s -> %s (catalog)\n", unit_type, catalog_model);
        return catalog_model;
    }
    fprintf(stderr, "SC2_GalaxyGetUnitModel: no model found for '%s'\n", unit_type);
    return "";
}

/* Unit entity operations. */
static void SC2_GalaxyUnitSetPosition(void *ent_ptr, float x, float y, float facing) {
    edict_t *ent = (edict_t *)ent_ptr;
    if (!ent || !ent->inuse) return;
    if (x == x) { /* NaN check: NaN != NaN, so x==x is false only for NaN → skip position */
        ent->s.origin2 = (vec2_t){ x, y };
        SC2_LinkUnit(ent);
    }
    if (!isnan(facing)) ent->s.angle = facing;
}

static int SC2_GalaxyUnitOwner(void *ptr) { return ((edict_t const *)ptr)->s.player; }
static bool SC2_GalaxyUnitTransform(void *ptr, cstring_t newType) { return SC2_UnitTransform((edict_t *)ptr, newType); }

static bool SC2_GalaxyUnitIsAlive(void *ent_ptr) {
    edict_t *ent = (edict_t *)ent_ptr;
    return ent && ent->inuse && SC2_UnitAlive(SC2_UnitState(ent));
}
static int32_t SC2_GalaxyUnitNumber(void *ent_ptr) {
    edict_t *ent = ent_ptr;
    return ent && ent >= sc2_edicts && ent < sc2_edicts + globals.num_edicts
        ? (int32_t)(ent - sc2_edicts) : -1;
}

static void SC2_GalaxyUnitMove(void *ent_ptr, float x, float y) {
#ifdef SC2_DEBUG_CUTSCENE
    edict_t *ent = (edict_t *)ent_ptr;
    fprintf(stderr, "SC2 dropship/order move: unit=%u from=(%.2f,%.2f,%.2f) to=(%.2f,%.2f)\n",
            (unsigned)SC2_EdictNumber(ent), ent ? ent->s.origin.x : 0.0f, ent ? ent->s.origin.y : 0.0f,
            ent ? ent->s.origin.z : 0.0f, x, y);
#endif
    SC2_OrderMove((edict_t *)ent_ptr, &(vec2_t){ x, y });
}

static bool SC2_GalaxyUnitIsMoving(void *ent_ptr) {
    edict_t *ent = (edict_t *)ent_ptr;
    uint32_t number = ent ? SC2_EdictNumber(ent) : SC2_MAX_EDICTS;
    return number < SC2_MAX_EDICTS && sc2_edicts[number].move.moving;
}

static void SC2_GalaxyPlaySound(cstring_t sound_id, int asset) {
    cstring_t path = SC2_MapResolveSound(sound_id, asset);
    if (!path || !*path) return;
    sc2_edicts[0].s.sound = GI_SoundIndex(&gi, path);
    sc2_edicts[0].s.event = EV_MOVE;
    fprintf(stderr, "SC2_GalaxyPlaySound: %s -> %s\n", sound_id, path);
}

/* All runtime-created units share the map catalog and render initialization path. */
static edict_t *SC2_CreateRuntimeUnit(cstring_t unit_type, int player, float x, float y,
                                      float angle, bool commit_reserved_supply,
                                      float reserved_supply, bool account_supply_made) {
    sc2MapObject_t object;
    cstring_t model;
    if (!SC2_MapResolveUnit(unit_type, &object)) {
        fprintf(stderr, "SC2_GalaxyCreateUnit: no catalog unit '%s'\n", unit_type ? unit_type : "(null)");
        return NULL;
    }
    model = object.model;
    if (!model[0]) {
        fprintf(stderr, "SC2_GalaxyCreateUnit: catalog unit '%s' has no resolved model\n", unit_type);
        return NULL;
    }
    if (globals.num_edicts >= globals.max_edicts) {
        fprintf(stderr, "SC2_GalaxyCreateUnit: FATAL: edict pool full (%u/%u) — galaxy unit '%s' "
                "(player=%d at %.1f,%.1f) DROPPED, will never render; raise SC2_MAX_EDICTS in g_sc2_local.h\n",
                (unsigned)globals.num_edicts, (unsigned)globals.max_edicts, unit_type, player, x, y);
        return NULL;
    }
    edict_t *ent = &sc2_edicts[globals.num_edicts++];
    memset(ent, 0, sizeof(*ent));
    ent->inuse = true;
    ent->s.number = (uint32_t)(ent - sc2_edicts);
    ent->s.origin.x = x;
    ent->s.origin.y = y;
    ent->s.origin2 = (vec2_t){ x, y };
    ent->s.angle = angle;
    ent->s.scale = 1.0f;
    ent->s.player = (uint32_t)player;
        ent->s.model = G_RegisterModel(model);
        ent->s.radius = SC2_ObjectRadius(&object);
        ent->collision = SC2_ObjectCollisionRadius(&object, ent->s.radius);
        if (SC2_ObjectIsMobile(&object)) ent->svflags |= SVF_MONSTER;
        sc2_edicts[ent->s.number].move.mobile = ent->svflags & SVF_MONSTER;
        sc2_edicts[ent->s.number].move.flying = !strcasecmp(object.mover, "Fly");
        sc2_edicts[ent->s.number].move.speed = SC2_MOVE_SPEED;
        sc2_edicts[ent->s.number].move.height = object.move_height;
        SC2_UnitAnimation(ent, "Stand");
    SC2_UnitInit(ent,&object);
    SC2_HarvestInitResource(ent);
    ent->construction_complete=true;
    ent->economy_supply_provider_active=ent->unit.supplies_made>0.0f;
    bool const accounted=commit_reserved_supply ?
        SC2_EconomyCommitReservedUnit(ent,reserved_supply,account_supply_made) :
        SC2_EconomyAccountUnit(ent);
    if (!accounted) {
        fprintf(stderr,"SC2 runtime create: cannot account supply for '%s' owner %d\n",unit_type,player);
        SC2_UnitRemove(ent);
        return NULL;
    }
    SC2_LinkUnit(ent);
            fprintf(stderr, "SC2_GalaxyCreateUnit: ent=%u type=%s model=%s mover=%s mobile=%d collision=%.2f player=%d at (%.1f,%.1f)\n",
                    ent->s.number, unit_type, model, object.mover, !!sc2_edicts[ent->s.number].move.mobile, ent->collision, player, x, y);
    return ent;
}

edict_t *SC2_ProductionCreateUnit(cstring_t unit_type, int player, float x, float y,
                                  float angle, float reserved_supply,
                                  bool account_supply_made) {
    return SC2_CreateRuntimeUnit(unit_type,player,x,y,angle,true,reserved_supply,
                                 account_supply_made);
}

static void *SC2_GalaxyCreateUnit(cstring_t unit_type, int player, float x, float y, float angle) {
    return SC2_CreateRuntimeUnit(unit_type,player,x,y,angle,false,0.0f,true);
}

static bool SC2_GalaxyWorldHeight(int32_t height_map, float x, float y, float *height) {
    if (!height) return false;
    switch (height_map) {
    case 0: *height = SC2_MapAirHeightAtPoint(x, y); return true; /* c_heightMapAir */
    case 2: *height = SC2_MapHeightAtPoint(x, y); return true;    /* c_heightMapGround */
    default: return false; /* Glide height is not represented by the map API. */
    }
}

static bool SC2_GalaxyCliffLevel(float x, float y, int32_t *level) {
    return SC2_MapCliffLevelAtPoint(x, y, level);
}

static bool SC2_GalaxyServerCheatsEnabled(void);
static uint32_t SC2_GalaxyRegionShapeCount(uint32_t id) { sc2MapRegion_t const *r=SC2_MapRegionById(id); return r ? r->shape_count : 0; }
static bool SC2_GalaxyRegionShape(uint32_t id,uint32_t index,float *x1,float *y1,float *x2,float *y2,uint8_t *kind,bool *positive) {
    sc2MapRegion_t const *r=SC2_MapRegionById(id); sc2Map_t const *m=SC2_MapCurrent();
    if (!r || index>=r->shape_count || !x1 || !y1 || !x2 || !y2 || !kind || !positive) return false;
    sc2MapRegionShape_t const *s=&m->region_shapes[r->first_shape+index];
    *x1=s->x1; *y1=s->y1; *x2=s->x2; *y2=s->y2; *kind=s->kind; *positive=s->positive; return true;
}
static void *SC2_GalaxyDoodadFromId(uint32_t id) { return (void *)SC2_MapDoodadById(id); }
static bool SC2_GalaxyMapBounds(float *x1,float *y1,float *x2,float *y2) { box2_t b=SC2_MapBounds(); if(!x1||!y1||!x2||!y2)return false;*x1=b.min.x;*y1=b.min.y;*x2=b.max.x;*y2=b.max.y;return b.max.x>b.min.x&&b.max.y>b.min.y; }
static bool SC2_GalaxyRegionIdByName(cstring_t name,uint32_t *id) { sc2MapRegion_t const *r=SC2_MapRegionByName(name);if(!r||!id)return false;*id=r->id;return true; }

static void SC2_InitGalaxyHost(void) {
    sc2GalaxyCampaignBankApi_t campaign_banks={SC2_GalaxyCampaignBankIndexValid,SC2_GalaxyCampaignBankCount,SC2_GalaxyCampaignBankName};
    galaxy_set_campaign_bank_api(&campaign_banks);
    galaxy_set_server_cheat_query(SC2_GalaxyServerCheatsEnabled);
    sc2_galaxy_on_camera          = SC2_GalaxySetCamera;
    sc2_galaxy_on_cinematic       = SC2_GalaxyCinematicMode;
    sc2_galaxy_on_fade            = SC2_GalaxyCinematicFade;
    sc2_galaxy_sound_length       = SC2_MapSoundLength;
    sc2_galaxy_conversation_field = SC2_MapConversationField;
    sc2_galaxy_conversation_index_count = SC2_MapConversationStateIndexCount;
    sc2_galaxy_conversation_index = SC2_MapConversationStateIndex;
    sc2_galaxy_userdata = (sc2GalaxyUserDataApi_t){
        .instance_count = SC2_MapUserDataInstanceCount,
        .instance = SC2_MapUserDataInstance,
        .field_count = SC2_MapUserDataFieldCount,
        .field = SC2_MapUserDataField,
        .field_type = SC2_MapUserDataFieldType,
        .field_value_count = SC2_MapUserDataFieldValueCount,
        .modifiable = SC2_MapUserDataFieldModifiable,
        .get = SC2_MapUserDataGet,
        .set = SC2_MapUserDataSet,
        .reset = SC2_MapUserDataReset,
        .reset_all = SC2_MapUserDataResetAll,
    };
    sc2_galaxy_on_sound           = SC2_GalaxyPlaySound;
    sc2_galaxy_on_unit_create     = SC2_GalaxyCreateUnit;
    sc2_galaxy_get_camera_by_id   = SC2_GalaxyGetCameraById;
    sc2_galaxy_get_point_by_id    = SC2_GalaxyGetPointById;
    sc2_galaxy_world_height       = SC2_GalaxyWorldHeight;
    sc2_galaxy_cliff_level        = SC2_GalaxyCliffLevel;
    sc2_galaxy_get_unit_model     = SC2_GalaxyGetUnitModel;
    sc2_galaxy_unit_set_position  = SC2_GalaxyUnitSetPosition;
    sc2_galaxy_unit_move          = SC2_GalaxyUnitMove;
    sc2_galaxy_unit_is_moving     = SC2_GalaxyUnitIsMoving;
    sc2_galaxy_unit_is_alive      = SC2_GalaxyUnitIsAlive;
    sc2_galaxy_unit_owner         = SC2_GalaxyUnitOwner;
    sc2_galaxy_unit_state = SC2_UnitState;
    sc2_galaxy_unit_changed = SC2_UnitChanged;
    sc2_galaxy_unit_location = SC2_UnitLocation;
    sc2_galaxy_unit_number = SC2_GalaxyUnitNumber;
    sc2_galaxy_unit_set_height = SC2_GalaxyUnitSetHeight;
    sc2_galaxy_unit_set_scale = SC2_GalaxyUnitSetScale;
    sc2_galaxy_unit_from_id = SC2_UnitFromId;
    sc2_galaxy_region_shape_count = SC2_GalaxyRegionShapeCount;
    sc2_galaxy_region_shape = SC2_GalaxyRegionShape;
    sc2_galaxy_doodad_from_id = SC2_GalaxyDoodadFromId;
    sc2_galaxy_map_bounds = SC2_GalaxyMapBounds;
    sc2_galaxy_region_id_by_name = SC2_GalaxyRegionIdByName;
    sc2_galaxy_unit_remove = SC2_UnitRemove;
    sc2_galaxy_unit_set_owner = SC2_UnitSetOwner;
    sc2_galaxy_unit_select = SC2_UnitSelect;
    sc2_galaxy_unit_is_selected = SC2_UnitIsSelected;
    sc2_galaxy_unit_team_color = SC2_UnitTeamColor;
    sc2_galaxy_unit_is_flying = SC2_UnitIsFlying;
    sc2_galaxy_unit_weapon_cooldown=SC2_GalaxyUnitWeaponCooldown;
    sc2_galaxy_unit_set_weapon_cooldown=SC2_GalaxyUnitSetWeaponCooldown;
    sc2_galaxy_unit_weapon_query=SC2_GalaxyUnitWeaponQuery;
    sc2_galaxy_unit_harvest=SC2_GalaxyUnitHarvest;
    sc2_galaxy_weapon_exists=SC2_GalaxyWeaponExists;
    sc2_galaxy_unit_threatens=SC2_GalaxyUnitThreatens;
    sc2_galaxy_unit_filter_flags=SC2_GalaxyUnitFilterFlags;
    sc2_galaxy_unit_test_flag=SC2_GalaxyUnitTestFlag;
    sc2_galaxy_unit_test_attribute=SC2_GalaxyUnitTestAttribute;
    sc2_galaxy_unit_type_exists=SC2_GalaxyUnitTypeExists;
    sc2_galaxy_tech_reverse_count=SC2_GalaxyTechReverseCount;
    sc2_galaxy_tech_reverse_command=SC2_GalaxyTechReverseCommand;
    sc2_galaxy_unit_transform = SC2_GalaxyUnitTransform;
}

static void SC2_InitClients(void) {
    gameCamera_t camera;

    CL_GameDefaultCamera(&camera);
    FOR_LOOP(i, SC2_MAX_CLIENTS) {
        edict_t *ent = &sc2_edicts[i];
        ent->inuse = true;
        ent->s.number = i;
        ent->client = &sc2_clients[i];
        ent->client->ps.number = i + 1;
        ent->client->ps.client_ui_state = CLIENT_UI_GAME;
        ent->client->ps.vieworigin = (vec3_t){
            camera.target.x, camera.target.y,
            SC2_MapHeightAtPoint(camera.target.x, camera.target.y) + camera.height_offset
        };
        ent->client->ps.distance = camera.distance;
        ent->client->ps.rdflags = RDF_NOFOG | RDF_NOFOGMASK;
        ent->client->ps.viewangles = (vec3_t){ camera.pitch, 0.0f, camera.yaw };
        player_set_lens(&ent->client->ps, &camera);
    }
    sc2_level.camera.old = sc2_level.camera.state = (sc2Camera_t){ { camera.target.x, camera.target.y },
        SC2_CameraFromEuler(&sc2_clients[0].ps.viewangles, camera.height_offset), camera.distance, camera.fov };
    sc2_level.camera.start_time = sc2_level.camera.end_time = gi.GetTime();
    sc2_level.camera.log_stage = 2;
}

static void SC2_Init(void) {
    SC2_MagazineReset();
    SC2_CombatReset();
    SC2_ProductionReset();
    SC2_HarvestReset();
    memset(sc2_edicts,  0, sizeof(sc2_edicts));
    memset(sc2_clients, 0, sizeof(sc2_clients));
    memset(sc2_waypoints, 0, sizeof(sc2_waypoints));
    memset(&sc2_level, 0, sizeof(sc2_level));
    SC2_TechTreeReset();
    SC2_TechTreeBindCatalog();

    globals.edicts     = sc2_edicts;
    globals.num_edicts = SC2_MAX_CLIENTS;
    globals.max_edicts = SC2_MAX_EDICTS;
    globals.max_clients = SC2_MAX_CLIENTS;
    SC2_InitClients();
    SC2_HUD_InitLayoutHost();
    SC2_InitGalaxyHost();
}

static void SC2_Shutdown(void) {
    SC2_MagazineReset();
    SC2_CombatReset();
    SC2_ProductionReset();
    SC2_HarvestReset();
    if (sc2_level.vm) { galaxy_close(sc2_level.vm); sc2_level.vm = NULL; }
    G_FreeModels();
    SC2_HUD_ResetMap();
    SC2_MapShutdown();
}

static void SC2_SpawnEntities(void);

static bool SC2_LoadMap(cstring_t mapFilename, mapLoadYield_t yield) {
    SC2_MagazineReset();
    SC2_CombatReset();
    SC2_ProductionReset();
    SC2_HarvestReset();
    if (!CM_LoadMap(mapFilename, yield)) {
        return false;
    }
    gi.ApplyLobbySettings((mapInfo_t *)CM_GetMapInfo());
    if (sc2_level.vm) { galaxy_close(sc2_level.vm); sc2_level.vm = NULL; }
    else galaxy_reset();
    SC2_TechTreeReset();
    gi.ClearWorld();
    SC2_SpawnEntities();
    /* Register HUD configstrings after memset(&sv,...) in SV_Map wipes them. */
    SC2_HUD_ResetMap();
    SC2_HUD_EnsureLayout(NULL);

    /* Open Galaxy VM and load map scripts. */
    sc2_level.scriptsStarted = false;
    sc2_galaxy_map_name = SC2_GalaxyMapName;
    /* SC2Map archives contain MapScript.galaxy below the map directory; use that
     * authoritative path before the development-only extracted-script fallback. */
    galaxy_set_script_dir(mapFilename);
    galaxy_set_storage_path(SC2_GalaxyStoragePath);
    sc2_level.vm = galaxy_open(Game_ReadFile, gi.GetTime, gi.MemAlloc, gi.MemFree);
    if (sc2_level.vm) {
        SC2_GalaxyApplySessionContext();
        galaxy_start(sc2_level.vm);  /* map globals, then trigger registration */
    }
    return true;
}

static void SC2_SpawnEntities(void) {
    sc2Map_t const *map = SC2_MapCurrent();

    memset(sc2_edicts + globals.max_clients,
           0,
           sizeof(sc2_edicts) - sizeof(sc2_edicts[0]) * globals.max_clients);
    memset(sc2_waypoints, 0, sizeof(sc2_waypoints));
    SC2_InitClients();
    globals.num_edicts = globals.max_clients;
    /* world_sc2 currently exposes one human lobby slot, mapped to Galaxy player 1. */
    sc2_players[1].type=1; sc2_players[1].active=true;

    FOR_LOOP(i, map->num_objects) {
        sc2MapObject_t const *object = &map->objects[i];
        edict_t *ent;
        uint32_t number;

        if (!object->model[0]) {
            if (object->type == SC2_OBJECT_UNIT)
                fprintf(stderr, "SC2_SpawnEntities: cannot create catalog unit '%s': no resolved model\n",
                        object->type_name[0] ? object->type_name : object->name);
            continue;
        }
        if (globals.num_edicts >= globals.max_edicts) {
            fprintf(stderr, "SC2_SpawnEntities: FATAL: edict pool exhausted at %u/%u map objects "
                    "(SC2_MAX_EDICTS=%u too small) — %u remaining static objects AND every later "
                    "galaxy UnitCreate/UnitCargoCreate (cinematic units!) will be silently invisible; "
                    "raise SC2_MAX_EDICTS in g_sc2_local.h\n",
                    (unsigned)i, (unsigned)map->num_objects, (unsigned)globals.max_edicts,
                    (unsigned)(map->num_objects - i));
            break;
        }
        ent = &sc2_edicts[globals.num_edicts++];
        memset(ent, 0, sizeof(*ent));
        ent->inuse = true;
        ent->s.number = (uint32_t)(ent - sc2_edicts);
        ent->s.class_id = SC2_MapObjectClassId(object);
        ent->s.origin = object->position;
        ent->s.angle = SC2_PlacementHeading(object->angle);
        ent->s.scale = object->scale > 0.0f ? object->scale : 1.0f;
        ent->s.radius = SC2_ObjectRadius(object);
        ent->s.player = object->player;
        ent->s.model = G_RegisterModel(object->model);
        ent->collision = SC2_ObjectCollisionRadius(object, ent->s.radius);
        if (SC2_ObjectIsMobile(object)) {
            ent->svflags |= SVF_MONSTER;
        }
        number = (uint32_t)(ent - sc2_edicts);
        sc2_edicts[number].move.mobile = (ent->svflags & SVF_MONSTER) != 0;
        sc2_edicts[number].move.flying = !strcasecmp(object->mover, "Fly");
        sc2_edicts[number].move.speed = SC2_MOVE_SPEED;
        sc2_edicts[number].move.height = object->move_height;
        if (object->type == SC2_OBJECT_UNIT) {
            SC2_UnitInit(ent,object);
            SC2_HarvestInitResource(ent);
            ent->construction_complete=true;
            ent->economy_supply_provider_active=ent->unit.supplies_made>0.0f;
            if (!SC2_EconomyAccountUnit(ent))
                fprintf(stderr,"SC2_SpawnEntities: cannot account supply for map unit '%s' owner %u\n",
                        object->name,object->player);
            SC2_UnitAnimation(ent, "Stand");
            if (sc2_gunit_n < SC2_MAX_EDICTS) sc2_gunits[sc2_gunit_n++]=ent;

        }
        ent->s.origin.z = SC2_ObjectSpawnZ(object, sc2_edicts[number].move.flying);
        gi.LinkEntity(ent);
    }
    CM_BakeStaticObstacles();
}

static void SC2_RunFrame(void) {
    FOR_LOOP(i, globals.num_edicts) {
        sc2_edicts[i].s.event = EV_NONE;
        sc2_edicts[i].s.sound = 0;
    }
    SC2_CombatTick();
    SC2_MagazineTick();
    /* Tick Galaxy VM — runs pending coroutines (cutscene waits, camera pans). */
    if (sc2_level.vm && sc2_level.scriptsStarted)
        galaxy_tick(sc2_level.vm);
    SC2_ProductionTick();
    SC2_HarvestTick();
    if (sc2_level.selection_dirty) SC2_FlushScriptSelection();
    SC2_UpdateCamera();
    for (uint32_t c=0;c<globals.max_clients;c++) {
        uint32_t p=sc2_clients[c].ps.number; if (p>=32) continue;
        static const int props[]={0,1,4,5};
        static const int stats[]={PLAYERSTATE_RESOURCE_GOLD,PLAYERSTATE_RESOURCE_LUMBER,PLAYERSTATE_RESOURCE_FOOD_USED,PLAYERSTATE_RESOURCE_FOOD_CAP};
        for (int i=0;i<4;i++) sc2_clients[c].ps.stats[stats[i]]=(uint16_t)MAX(0,MIN(65535,sc2_players[p].properties[props[i]]));
    }

#ifdef SC2_DEBUG_CUTSCENE
    {
        static uint32_t trace_frame;
        edict_t *dropship = sc2_gunit_n ? (edict_t *)sc2_gunits[0] : NULL;
        trace_frame++;
        if (trace_frame % 5 == 0) {
            vec3_t const cam = sc2_clients[0].ps.viewangles;
            fprintf(stderr, "SC2 cutscene trace: frame=%u camera=(%.2f,%.2f) pitch=%.2f yaw=%.2f dist=%.2f height=%.2f",
                    (unsigned)trace_frame, sc2_clients[0].ps.vieworigin.x, sc2_clients[0].ps.vieworigin.y,
                    cam.x, cam.z, (double)sc2_clients[0].ps.distance,
                    sc2_clients[0].ps.vieworigin.z - SC2_MapHeightAtPoint(sc2_clients[0].ps.vieworigin.x, sc2_clients[0].ps.vieworigin.y));
            if (dropship) {
                uint32_t number = SC2_EdictNumber(dropship);
                fprintf(stderr, " dropship=(%.2f,%.2f,%.2f) moving=%d target=(%.2f,%.2f) flying=%d height=%.2f",
                        dropship->s.origin.x, dropship->s.origin.y, dropship->s.origin.z,
                        sc2_edicts[number].move.moving, sc2_edicts[number].move.target.x, sc2_edicts[number].move.target.y,
                        sc2_edicts[number].move.flying, sc2_edicts[number].move.height);
            }
            fputc('\n', stderr);
        }
    }
#endif

    FOR_LOOP(i, globals.num_edicts) {
        if (!sc2_edicts[i].inuse) continue;
        SC2_UnitTick(&sc2_edicts[i]);
        SC2_RunOrders(&sc2_edicts[i]);
        SC2_RunUnit(&sc2_edicts[i]);
        animation_t const *anim = sc2_edicts[i].move.anim;
        if (anim && !(sc2_edicts[i].unit.states & (1u<<SC2_UNIT_PAUSED)) && anim->interval[1] > anim->interval[0])
            sc2_edicts[i].s.frame = anim->interval[0] + (gi.GetTime() - sc2_edicts[i].move.animtime) % (anim->interval[1] - anim->interval[0]);
    }
    SC2_SolveCollisions();
    CM_ProcessPathJobs(BZ_PATH_WORK_BUDGET);
    FOR_LOOP(c,globals.max_clients) SC2_HUD_Update(&sc2_edicts[c]);
}

/* Selection is per-connection presentation that SC2_ClientBegin seeds again; units and player state stay. */
static void SC2_ClientDisconnect(edict_t *ent) {
    uint32_t const player = SC2_ClientPlayer(ent);
    FOR_LOOP(i, globals.num_edicts) sc2_edicts[i].selected &= ~(1 << player);
}

static void SC2_ClientBegin(edict_t *ent) {
    uint32_t number = SC2_EdictNumber(ent);

    if (number >= SC2_MAX_CLIENTS) {
        number = 0;
        ent = &sc2_edicts[0];
    }
    ent->client = &sc2_clients[number];
    ent->client->ps.client_ui_state = CLIENT_UI_GAME;

    /* Preserve the session player (also used by Galaxy PlayerGroupPlayer); army size picked the enemy in TRaynor01. */

    /* The native game starts with no selection; Galaxy and player input author it. */
    ent->client->hud_hash=0;
    SC2_HUD_WriteResourcePanel(ent);
    SC2_HUD_Update(ent);
    SC2_HUD_WriteStart(LAYER_WORLD_HOVER);
    SC2_HUD_WriteEnd(ent);

    /* Fire the Galaxy MapInit event on the first client connect. */
    if (sc2_level.vm && !sc2_level.scriptsStarted) {
        sc2_level.scriptsStarted = true;
        galaxy_fire_mapinit(sc2_level.vm);
    }
}

static bool SC2_PrepareMap(cstring_t filename) {
    uiFrame_t frame = { .number = 1, .size = { 1024.0f, 64.0f }, .color = COLOR32_WHITE,
                        .flags.type = FT_STRING, .text = "Loading..." };
    uiLabel_t label = { .font = GI_FontIndex(&gi, "Assets\\Fonts\\Standard.ttf", 18),
                        .textalignx = FONT_JUSTIFYCENTER, .textaligny = FONT_JUSTIFYMIDDLE };

    (void)filename;
    SC2_HUD_WriteStart(LAYER_LOADING);
    frame.buffer.data = &label; frame.buffer.size = sizeof(label);
    gi.Write(PF_UIFRAME, &frame);
    SC2_HUD_WriteEnd(NULL);
    return true;
}

static bool SC2_CheatsEnabled(void) { return atoi(gi.CvarString("sv_cheats", "0")) != 0; }
static bool SC2_GalaxyServerCheatsEnabled(void) { return SC2_CheatsEnabled(); }

static void SC2_CheatPrintf(edict_t *ent, cstring_t fmt, ...) {
    char text[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    fprintf(stderr, "%s\n", text);
    if (ent && ent->client) {
        int32_t opcode = svc_console_print;
        gi.Write(PF_BYTE, &opcode);
        gi.Write(PF_STRING, text);
        gi.unicast(ent);
    }
}

static bool SC2_IsFloat(cstring_t s) {
    cstring_t start = s;
    if (!s || !*s) return false;
    if (*s == '-' || *s == '+') s++;
    if (!*s) return false;
    bool has_digit = false, dot = false;
    while (*s) {
        if (*s == '.' && !dot) { dot = true; s++; continue; }
        if ((unsigned char)*s < '0' || (unsigned char)*s > '9') return false;
        has_digit = true; s++;
    }
    return has_digit && isfinite(strtof(start, NULL));
}

/* spawn <UnitType> [player] [x y] — create a unit by catalog name at the selected unit's
 * position, an explicit coordinate, or the map center. Requires sv_cheats 1.
 * Forms: spawn Unit | spawn Unit N | spawn Unit X Y | spawn Unit N X Y */
static void SC2_CmdSpawn(edict_t *ent, uint32_t argc, cstring_t argv[]) {
    cstring_t type;
    uint32_t player;
    float x, y, angle = 0.0f;
    edict_t *spawned, *selected;

    if (!SC2_CheatsEnabled()) { SC2_CheatPrintf(ent, "SC2: cheats are disabled; set sv_cheats 1"); return; }
    if (argc < 2 || argc > 5) { SC2_CheatPrintf(ent, "SC2: usage: spawn <UnitType> [player] [x y]"); return; }
    type = argv[1];
    player = SC2_ClientPlayer(ent);
    if (argc == 4) {
        if (!SC2_IsFloat(argv[2]) || !SC2_IsFloat(argv[3])) {
            SC2_CheatPrintf(ent, "SC2: spawn: x and y must be numbers"); return;
        }
        x = atof(argv[2]); y = atof(argv[3]); goto have_pos;
    } else if (argc == 3 || argc == 5) {
        char *end;
        long parsed = strtol(argv[2], &end, 10);
        if (end == argv[2] || *end || parsed < 0 || parsed >= 32) {
            SC2_CheatPrintf(ent, "SC2: spawn: player must be an integer from 0 to 31"); return;
        }
        player = (uint32_t)parsed;
        if (argc == 5) {
            if (!SC2_IsFloat(argv[3]) || !SC2_IsFloat(argv[4])) {
                SC2_CheatPrintf(ent, "SC2: spawn: x and y must be numbers"); return;
            }
            x = atof(argv[3]); y = atof(argv[4]); goto have_pos;
        }
    }
    selected = SC2_SelectedUnit(ent);
    if (selected) { x = selected->s.origin2.x + selected->collision + 2.0f; y = selected->s.origin2.y; }
    else { x = 48.0f; y = 48.0f; }
have_pos:
    spawned = SC2_GalaxyCreateUnit(type, (int)player, x, y, angle);
    if (!spawned) { SC2_CheatPrintf(ent, "SC2: failed to create '%s' — unknown type or edict pool full", type); return; }
    SC2_CheatPrintf(ent, "SC2: spawned %s (entity %u) for player %u at (%.1f, %.1f)", type, spawned->s.number, player, x, y);
}

/* god — toggle invulnerability on the selected unit. Requires sv_cheats 1. */
static void SC2_CmdGod(edict_t *ent) {
    edict_t *unit;
    if (!SC2_CheatsEnabled()) { SC2_CheatPrintf(ent, "SC2: cheats are disabled; set sv_cheats 1"); return; }
    unit = SC2_SelectedUnit(ent);
    if (!unit) { SC2_CheatPrintf(ent, "SC2: god requires a selected unit"); return; }
    unit->unit.states ^= 1u << SC2_UNIT_INVULNERABLE;
    SC2_CheatPrintf(ent, "SC2: god %s for entity %u", (unit->unit.states & (1u << SC2_UNIT_INVULNERABLE)) ? "on" : "off", unit->s.number);
}

/* kill — kill the selected unit. Requires sv_cheats 1. */
static void SC2_CmdKill(edict_t *ent) {
    edict_t *unit;
    if (!SC2_CheatsEnabled()) { SC2_CheatPrintf(ent, "SC2: cheats are disabled; set sv_cheats 1"); return; }
    unit = SC2_SelectedUnit(ent);
    if (!unit) { SC2_CheatPrintf(ent, "SC2: kill requires a selected unit"); return; }
    float health = unit->unit.vitals[0].value;
    unit->unit.vitals[0].value = 0;
    galaxy_combat_damage(sc2_level.vm, NULL, unit, health, false, true, true);
    SC2_UnitChanged(unit);
    SC2_CheatPrintf(ent, "SC2: killed entity %u (%s)", unit->s.number, unit->unit.type);
}

/* morph <TargetType> — transform the selected unit to a different catalog type. Requires sv_cheats 1. */
static void SC2_CmdMorph(edict_t *ent, uint32_t argc, cstring_t argv[]) {
    if (!SC2_CheatsEnabled()) { SC2_CheatPrintf(ent, "SC2: cheats are disabled; set sv_cheats 1"); return; }
    if (argc < 2) { SC2_CheatPrintf(ent, "SC2: usage: morph <TargetType>"); return; }
    edict_t *sel=SC2_SelectedUnit(ent);
    if (!sel) { SC2_CheatPrintf(ent, "SC2: morph requires a selected unit"); return; }
    char old_type[64]; strlcpy(old_type,sel->unit.type,sizeof(old_type));
    if (SC2_UnitTransform(sel,argv[1])) SC2_CheatPrintf(ent, "SC2: morph %s -> %s",old_type,argv[1]);
    else SC2_CheatPrintf(ent, "SC2: morph: unknown type '%s'",argv[1]);
}

/* burrow — toggle burrow on the selected unit, or scan for a burrowed unit if none selected.
 * Burrowed units are hidden and cannot move; unburrow restores both. Requires sv_cheats 1. */
static void SC2_CmdBurrow(edict_t *ent) {
    edict_t *unit=NULL,*edicts=globals.edicts;
    if (!SC2_CheatsEnabled()) { SC2_CheatPrintf(ent, "SC2: cheats are disabled; set sv_cheats 1"); return; }
    unit=SC2_SelectedUnit(ent);
    if (!unit) { /* burrowed units are hidden/unselectable; scan for the player's first burrowed unit */
        uint32_t player=SC2_ClientPlayer(ent);
        for (uint32_t i=globals.max_clients;i<globals.num_edicts && !unit;i++)
            if (edicts[i].inuse && edicts[i].unit.initialized && (uint32_t)edicts[i].s.player==player &&
                SC2_UnitIsBurrowed(&edicts[i].unit)) unit=&edicts[i];
    }
    if (!unit) { SC2_CheatPrintf(ent, "SC2: burrow requires a selected unit"); return; }
    if (SC2_UnitIsBurrowed(&unit->unit)) {
        SC2_UnitUnburrow(unit);
        SC2_CheatPrintf(ent, "SC2: unburrowed entity %u",unit->s.number);
    } else {
        SC2_UnitBurrow(unit);
        SC2_CheatPrintf(ent, "SC2: burrowed entity %u",unit->s.number);
    }
}

static void SC2_ClientCommand(edict_t *ent, uint32_t argc, cstring_t argv[]) {
    vec2_t loc;

    if (!ent || argc == 0 || !argv || !argv[0]) {
        return;
    }
    if (!strcmp(argv[0],"unitinfo")) {
        edict_t *unit=SC2_SelectedUnit(ent);
        if (unit) fprintf(stderr,"SC2 selected: entity=%u type=%s player=%u states=%llx life=%.0f position=%.2f,%.2f order=%u moving=%u ability=%u targeting=%u\n",unit->s.number,unit->unit.type,unit->s.player,(unsigned long long)unit->unit.states,unit->unit.vitals[0].value,unit->s.origin2.x,unit->s.origin2.y,unit->order.kind,unit->move.moving,unit->unit.abil_n,ent->client->pending_order);
        else fprintf(stderr,"SC2 selected: none\n");
        return;
    }
    if (!strcmp(argv[0], "spawn")) { SC2_CmdSpawn(ent, argc, argv); return; }
    if (!strcmp(argv[0], "god")) { SC2_CmdGod(ent); return; }
    if (!strcmp(argv[0], "kill")) { SC2_CmdKill(ent); return; }
    if (!strcmp(argv[0], "morph")) { SC2_CmdMorph(ent, argc, argv); return; }
    if (!strcmp(argv[0], "burrow")) { SC2_CmdBurrow(ent); return; }
    if (!strcmp(argv[0],"button") && argc>1) { SC2_CommandButton(ent,argv[1]); return; }
    if (!strcmp(argv[0],"cardbutton") && argc>1) { if (SC2_HUD_CommandAllowed((uint32_t)ent->client->ps.number,0)) SC2_CommandCardButton(ent,(uint32_t)atoi(argv[1])); return; }
    if (!strcmp(argv[0],"cancelproduction")) { SC2_ProductionCancelSelected(ent,true); return; }
    if (!strcmp(argv[0],"cancel")) { SC2_CancelCommand(ent); return; }
    if (!strcmp(argv[0],"minimapping")) {
        ent->client->minimap_signal=!ent->client->minimap_signal;
        ent->client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS]=ent->client->minimap_signal ? CURSOR_INPUT_MINIMAP_POINT : 0;
        return;
    }
    if (!strcmp(argv[0],"minimapterrain")) { ent->client->ps.stats[UI_PLAYERSTAT_GAME_VARIANT]^=SC2_MINIMAP_HIDE_TERRAIN; return; }
    if (!strcmp(argv[0],"minimapcolors")) { ent->client->ps.stats[UI_PLAYERSTAT_GAME_VARIANT]^=SC2_MINIMAP_ALLIANCE_COLORS; return; }
    if (!strcmp(argv[0], "select")) {
        if (ent->client->pending_order || ent->client->pending_action) {
            if (argc>1) SC2_CommandTarget(ent,(uint32_t)atoi(argv[1]));
            return;
        }
        SC2_CancelCommand(ent);
        SC2_Select(ent, argc, argv);
        return;
    }
    if (!strcmp(argv[0], "point") || !strcmp(argv[0], "smartpoint")) {
        if (argc < 3) {
            return;
        }
        /* Shared input sends selection and right-click orders separately; never consume the first move. */
        loc = (vec2_t){ atof(argv[1]), atof(argv[2]) };
        if (!strcmp(argv[0],"point")) {
            if (SC2_CommandPoint(ent,&loc)) return;
            /* A ground click clears selection unless a command is targeting. */
            SC2_Select(ent,1,argv); return;
        }
        if (ent->client->pending_order || ent->client->pending_action) {
            SC2_CommandPoint(ent,&loc);
            return;
        }
        SC2_CancelCommand(ent);
        SC2_MoveSelected(ent,&loc);
        return;
    }
    if (!strcmp(argv[0], "smart")) {
        if (argc < 2) {
            return;
        }
        if (ent->client->pending_order || ent->client->pending_action) {
            SC2_CommandTarget(ent,(uint32_t)atoi(argv[1]));
            return;
        }
        if (!SC2_CommandTarget(ent,(uint32_t)atoi(argv[1]))) SC2_MoveToTargetEntity(ent,(uint32_t)atoi(argv[1]));
    }
}

/* Commit manual input to the same camera state that Galaxy publishes each tick. */
static void SC2_ClientInput(edict_t *ent, inputCmd_t const *cmd) {
    sc2Camera_t *cam = &sc2_level.camera.state;
    if (ent->client->ps.client_ui_state != CLIENT_UI_GAME) return;
    if (cmd->action == BZ_INPUT_MOVE && (!cmd->move.buttons || !cmd->move.msec)) return;
    if (cmd->action == BZ_INPUT_VIEW) {
        cam->angles = SC2_CameraFromEuler(&cmd->view.angles, cam->angles.z);
        cam->distance = cmd->view.distance;
    } else {
        cam->origin = cmd->action == BZ_INPUT_FOCUS ? cmd->focus
            : input_move_focus(cmd, &ent->client->ps, atof(gi.CvarString("cl_camera_scroll_speed", "350")));
    }
    sc2_level.camera.old = *cam;
    sc2_level.camera.start_time = sc2_level.camera.end_time = gi.GetTime();
    SC2_UpdateCamera();
}

static bool SC2_CanSeeEntity(uint32_t player, edict_t const *ent) {
    (void)player;
    (void)ent;
    return true;
}

/* Exclude scenery and hidden units before they fill the client selection list. */
static void SC2_CustomizeEntity(uint32_t player, edict_t const *ent, entityState_t *state) {
    if (!SC2_CanSelectUnit(ent) || (!ent->unit.initialized && ent->s.player!=player)) state->flags|=EF_NOT_SELECTABLE;
    if (ent->unit.initialized && SC2_UnitAlive(&ent->unit) && !SC2_UnitHidden(&ent->unit)) {
        uint32_t other=ent->s.player;
        uint32_t contact=other==player ? SC2_MINIMAP_SELF : !other ? SC2_MINIMAP_NEUTRAL :
            player<32 && other<32 && (sc2_players[player].alliances[other]&1u) ? SC2_MINIMAP_ALLY : SC2_MINIMAP_ENEMY;
        state->effect_flags=EFX_GAME_VARIANT_SET(state->effect_flags,contact);
    }
}

static cstring_t SC2_GetThemeValue(cstring_t filename) {
    return filename ? filename : "";
}

static edict_t *SC2_ClientEntity(uint32_t playernum) {
    return globals.edicts + playernum;
}

struct game_export *GetGameAPI(struct game_import *import) {
    gi = *import;

    globals.Init                  = SC2_Init;
    globals.Shutdown              = SC2_Shutdown;
    globals.RunFrame              = SC2_RunFrame;
    globals.ClientBegin           = SC2_ClientBegin;
    globals.ClientDisconnect      = SC2_ClientDisconnect;
    globals.PrepareMap            = SC2_PrepareMap;
    globals.ClientEntity = SC2_ClientEntity;
    globals.ClientCommand         = SC2_ClientCommand;
    globals.ClientInput = SC2_ClientInput;
    globals.CanSeeEntity          = SC2_CanSeeEntity;
    globals.CustomizeEntity       = SC2_CustomizeEntity;
    globals.WriteClientDatagram    = G_WriteClientDatagram;
    globals.GetThemeValue         = SC2_GetThemeValue;
    globals.LoadMap               = SC2_LoadMap;
    globals.GetWorldBounds        = CM_GetWorldBounds;
    globals.PathingEntityIsIgnored = entity_is_pathing_ignored;
    globals.edict_size            = sizeof(edict_t);
    globals.max_clients           = SC2_MAX_CLIENTS;
    globals.max_edicts            = SC2_MAX_EDICTS;

    return &globals;
}

#ifdef BZ_TESTS
#include "tests/t_control.h"
#include "tests/t_combat.h"
#include "tests/t_roster_coverage.h"
#include "tests/t_roster.h"
#include "tests/t_tech_tree.h"
#include "tests/t_tech_tree_chains.h"
#include "tests/t_economy.h"
#include "tests/t_harvest.h"
#include "tests/t_production.h"
#include "tests/t_unit_actions.h"
#include "tests/t_retail_weapons.h"
#include "tests/t_retail_effects.h"
#include "tests/t_retail_charges.h"
#include "tests/t_retail_magazines.h"
#include "tests/t_retail_economy_actions.h"
#include "tests/t_retail_hud_card.h"
#include "tests/t_campaign.h"
#include "tests/t_retail_startup.h"
#endif
