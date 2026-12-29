#include "games/starcraft-2/game/g_sc2_local.h"
#include "games/starcraft-2/game/sc2_economy.h"

#include <float.h>
#include <math.h>

static bool sc2_economy_amount(float value) { return isfinite(value) && value >= 0.0f; }
static bool sc2_economy_player(uint32_t player) { return player < SC2_ECONOMY_MAX_PLAYERS; }

static bool sc2_economy_resource_pair(uint32_t player, float minerals, float vespene) {
    if (!sc2_economy_player(player) || !sc2_economy_amount(minerals) || !sc2_economy_amount(vespene)) return false;
    float const have_minerals=sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS];
    float const have_vespene=sc2_players[player].properties[SC2_PLAYER_PROP_VESPENE];
    return isfinite(have_minerals) && isfinite(have_vespene) && have_minerals>=minerals && have_vespene>=vespene;
}
static bool sc2_economy_store(uint32_t player, int property, float value) {
    float *slot=&sc2_players[player].properties[property];
    if (*slot==value) return false;
    *slot=value;
    return true;
}
static void sc2_economy_publish(uint32_t player, int property, float value, bool changed) {
    if (changed) galaxy_player_property_changed(sc2_level.vm,(int)player,property,value);
}
static void sc2_economy_set(uint32_t player, int property, float value) {
    bool const changed=sc2_economy_store(player,property,value);
    sc2_economy_publish(player,property,value,changed);
}

bool SC2_EconomyCanSpend(uint32_t player, float minerals, float vespene) {
    return sc2_economy_resource_pair(player,minerals,vespene);
}
bool SC2_EconomySpend(uint32_t player, float minerals, float vespene) {
    if (!SC2_EconomyCanSpend(player,minerals,vespene)) return false;
    float const new_minerals=sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS]-minerals;
    float const new_vespene=sc2_players[player].properties[SC2_PLAYER_PROP_VESPENE]-vespene;
    bool const minerals_changed=sc2_economy_store(player,SC2_PLAYER_PROP_MINERALS,new_minerals);
    bool const vespene_changed=sc2_economy_store(player,SC2_PLAYER_PROP_VESPENE,new_vespene);
    sc2_economy_publish(player,SC2_PLAYER_PROP_MINERALS,new_minerals,minerals_changed);
    sc2_economy_publish(player,SC2_PLAYER_PROP_VESPENE,new_vespene,vespene_changed);
    return true;
}
bool SC2_EconomyCredit(uint32_t player, float minerals, float vespene) {
    if (!sc2_economy_player(player) || !sc2_economy_amount(minerals) || !sc2_economy_amount(vespene)) return false;
    float const have_minerals=sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS];
    float const have_vespene=sc2_players[player].properties[SC2_PLAYER_PROP_VESPENE];
    if (!isfinite(have_minerals) || !isfinite(have_vespene) || minerals>FLT_MAX-have_minerals || vespene>FLT_MAX-have_vespene) return false;
    float const new_minerals=have_minerals+minerals, new_vespene=have_vespene+vespene;
    bool const minerals_changed=sc2_economy_store(player,SC2_PLAYER_PROP_MINERALS,new_minerals);
    bool const vespene_changed=sc2_economy_store(player,SC2_PLAYER_PROP_VESPENE,new_vespene);
    sc2_economy_publish(player,SC2_PLAYER_PROP_MINERALS,new_minerals,minerals_changed);
    sc2_economy_publish(player,SC2_PLAYER_PROP_VESPENE,new_vespene,vespene_changed);
    return true;
}
bool SC2_EconomyRefund(uint32_t player, float minerals, float vespene) {
    return SC2_EconomyCredit(player,minerals,vespene);
}
bool SC2_EconomyCanReserveSupply(uint32_t player, float supply) {
    if (!sc2_economy_player(player) || !sc2_economy_amount(supply)) return false;
    float const used=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_USED];
    float const cap=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_CAP];
    return isfinite(used) && isfinite(cap) && used>=0.0f && cap>=0.0f &&
        (supply==0.0f || supply<=cap-used);
}
bool SC2_EconomyReserveSupply(uint32_t player, float supply) {
    if (!SC2_EconomyCanReserveSupply(player,supply)) return false;
    sc2_economy_set(player,SC2_PLAYER_PROP_SUPPLY_USED,sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_USED]+supply);
    return true;
}
bool SC2_EconomyReleaseSupply(uint32_t player, float supply) {
    if (!sc2_economy_player(player) || !sc2_economy_amount(supply)) return false;
    float const used=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_USED];
    if (!isfinite(used) || used<supply) return false;
    sc2_economy_set(player,SC2_PLAYER_PROP_SUPPLY_USED,used-supply);
    return true;
}
bool SC2_EconomyChangeSupplyCap(uint32_t player, float delta) {
    if (!sc2_economy_player(player) || !isfinite(delta)) return false;
    float const cap=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_CAP];
    if (!isfinite(cap) || cap<0.0f || delta < -cap || delta > FLT_MAX-cap) return false;
    sc2_economy_set(player,SC2_PLAYER_PROP_SUPPLY_CAP,cap+delta);
    return true;
}

bool SC2_EconomyAccountUnitState(edict_t *unit, bool account_supply_made) {
    if (!unit || !unit->inuse || !unit->unit.initialized || unit->economy.accounted ||
        !sc2_economy_player(unit->s.player)) return false;
    float const used=unit->unit.supplies_used, made=account_supply_made ? unit->unit.supplies_made : 0.0f;
    uint32_t const player=unit->s.player;
    float const old_used=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_USED];
    float const old_cap=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_CAP];
    if (!sc2_economy_amount(used) || !sc2_economy_amount(made) ||
        !isfinite(old_used) || !isfinite(old_cap) || old_used<0.0f || old_cap<0.0f ||
        used>FLT_MAX-old_used || made>FLT_MAX-old_cap) return false;
    unit->economy=(sc2EconomyUnitState_t){.supply_used=used,.supply_made=made,.player=player,.accounted=true};
    float const new_used=old_used+used, new_cap=old_cap+made;
    bool const used_changed=sc2_economy_store(player,SC2_PLAYER_PROP_SUPPLY_USED,new_used);
    bool const cap_changed=sc2_economy_store(player,SC2_PLAYER_PROP_SUPPLY_CAP,new_cap);
    sc2_economy_publish(player,SC2_PLAYER_PROP_SUPPLY_USED,new_used,used_changed);
    sc2_economy_publish(player,SC2_PLAYER_PROP_SUPPLY_CAP,new_cap,cap_changed);
    return true;
}
bool SC2_EconomyAccountUnit(edict_t *unit) { return SC2_EconomyAccountUnitState(unit,true); }

bool SC2_EconomyCommitReservedUnit(edict_t *unit, float reserved_supply, bool account_supply_made) {
    if (!unit || !unit->inuse || !unit->unit.initialized ||
        !sc2_economy_player(unit->s.player) || !sc2_economy_amount(reserved_supply) ||
        !sc2_economy_amount(unit->unit.supplies_used) || !sc2_economy_amount(unit->unit.supplies_made)) return false;
    uint32_t const player=unit->s.player;
    float const used=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_USED];
    float const cap=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_CAP];
    float const desired_made=account_supply_made ? unit->unit.supplies_made : 0.0f;
    if (!isfinite(used) || !isfinite(cap) || used<reserved_supply || cap<0.0f) return false;
    bool const already_accounted=unit->economy.accounted;
    if (already_accounted && (unit->economy.player!=player || unit->economy.supply_used!=unit->unit.supplies_used)) return false;
    float const made_before=already_accounted ? unit->economy.supply_made : 0.0f;
    if (made_before>cap || desired_made>FLT_MAX-(cap-made_before)) return false;
    float const unreserved=used-reserved_supply;
    float const actual=unit->unit.supplies_used;
    if (!already_accounted && actual>reserved_supply && actual-reserved_supply>MAX(0.0f,cap-unreserved)) return false;
    float const new_used=already_accounted ? unreserved : unreserved+actual;
    float const new_cap=cap-made_before+desired_made;
    if (!isfinite(new_used) || !isfinite(new_cap)) return false;
    unit->economy=(sc2EconomyUnitState_t){.supply_used=actual,.supply_made=desired_made,.player=player,.accounted=true};
    bool const used_changed=sc2_economy_store(player,SC2_PLAYER_PROP_SUPPLY_USED,new_used);
    bool const cap_changed=sc2_economy_store(player,SC2_PLAYER_PROP_SUPPLY_CAP,new_cap);
    sc2_economy_publish(player,SC2_PLAYER_PROP_SUPPLY_USED,new_used,used_changed);
    sc2_economy_publish(player,SC2_PLAYER_PROP_SUPPLY_CAP,new_cap,cap_changed);
    return true;
}

bool SC2_EconomyUnaccountUnit(edict_t *unit) {
    if (!unit || !unit->economy.accounted || !sc2_economy_player(unit->economy.player)) return false;
    uint32_t const player=unit->economy.player;
    float const used=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_USED];
    float const cap=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_CAP];
    if (!isfinite(used) || !isfinite(cap) || used<unit->economy.supply_used || cap<unit->economy.supply_made) return false;
    float const new_used=used-unit->economy.supply_used, new_cap=cap-unit->economy.supply_made;
    bool const used_changed=sc2_economy_store(player,SC2_PLAYER_PROP_SUPPLY_USED,new_used);
    bool const cap_changed=sc2_economy_store(player,SC2_PLAYER_PROP_SUPPLY_CAP,new_cap);
    sc2_economy_publish(player,SC2_PLAYER_PROP_SUPPLY_USED,new_used,used_changed);
    sc2_economy_publish(player,SC2_PLAYER_PROP_SUPPLY_CAP,new_cap,cap_changed);
    unit->economy=(sc2EconomyUnitState_t){0};
    return true;
}

bool SC2_EconomyOwnerChanged(edict_t *unit, uint32_t old_player) {
    if (!unit || !unit->economy.accounted || unit->economy.player!=old_player ||
        !sc2_economy_player(old_player) || !sc2_economy_player(unit->s.player)) return false;
    uint32_t const new_player=unit->s.player;
    if (new_player==old_player) return true;
    float const old_used=sc2_players[old_player].properties[SC2_PLAYER_PROP_SUPPLY_USED];
    float const old_cap=sc2_players[old_player].properties[SC2_PLAYER_PROP_SUPPLY_CAP];
    float const new_used=sc2_players[new_player].properties[SC2_PLAYER_PROP_SUPPLY_USED];
    float const new_cap=sc2_players[new_player].properties[SC2_PLAYER_PROP_SUPPLY_CAP];
    if (!isfinite(old_used) || !isfinite(old_cap) || !isfinite(new_used) || !isfinite(new_cap) ||
        old_used<unit->economy.supply_used || old_cap<unit->economy.supply_made ||
        new_used<0.0f || new_cap<0.0f || unit->economy.supply_used>FLT_MAX-new_used ||
        unit->economy.supply_made>FLT_MAX-new_cap) return false;
    float const old_used_after=old_used-unit->economy.supply_used;
    float const old_cap_after=old_cap-unit->economy.supply_made;
    float const new_used_after=new_used+unit->economy.supply_used;
    float const new_cap_after=new_cap+unit->economy.supply_made;
    bool const old_used_changed=sc2_economy_store(old_player,SC2_PLAYER_PROP_SUPPLY_USED,old_used_after);
    bool const old_cap_changed=sc2_economy_store(old_player,SC2_PLAYER_PROP_SUPPLY_CAP,old_cap_after);
    bool const new_used_changed=sc2_economy_store(new_player,SC2_PLAYER_PROP_SUPPLY_USED,new_used_after);
    bool const new_cap_changed=sc2_economy_store(new_player,SC2_PLAYER_PROP_SUPPLY_CAP,new_cap_after);
    sc2_economy_publish(old_player,SC2_PLAYER_PROP_SUPPLY_USED,old_used_after,old_used_changed);
    sc2_economy_publish(old_player,SC2_PLAYER_PROP_SUPPLY_CAP,old_cap_after,old_cap_changed);
    sc2_economy_publish(new_player,SC2_PLAYER_PROP_SUPPLY_USED,new_used_after,new_used_changed);
    sc2_economy_publish(new_player,SC2_PLAYER_PROP_SUPPLY_CAP,new_cap_after,new_cap_changed);
    unit->economy.player=new_player;
    return true;
}

bool SC2_EconomyCompleteUnit(edict_t *unit) {
    if (!unit || !unit->inuse || !unit->unit.initialized || !unit->economy.accounted ||
        unit->economy.player!=unit->s.player || !sc2_economy_player(unit->s.player) ||
        !sc2_economy_amount(unit->unit.supplies_made) || unit->unit.supplies_made<unit->economy.supply_made) return false;
    float const cap=sc2_players[unit->s.player].properties[SC2_PLAYER_PROP_SUPPLY_CAP];
    float const delta=unit->unit.supplies_made-unit->economy.supply_made;
    if (!isfinite(cap) || cap<unit->economy.supply_made || delta>FLT_MAX-cap) return false;
    float const new_cap=cap+delta;
    bool const changed=sc2_economy_store(unit->s.player,SC2_PLAYER_PROP_SUPPLY_CAP,new_cap);
    unit->economy.supply_made=unit->unit.supplies_made;
    sc2_economy_publish(unit->s.player,SC2_PLAYER_PROP_SUPPLY_CAP,new_cap,changed);
    return true;
}

bool SC2_EconomyUnitDied(edict_t *unit) { return SC2_EconomyUnaccountUnit(unit); }
bool SC2_EconomyUnitRevived(edict_t *unit) { return SC2_EconomyAccountUnit(unit); }
