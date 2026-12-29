#ifndef SC2_ECONOMY_H
#define SC2_ECONOMY_H

#include "games/starcraft-2/game/galaxy/galaxy_host.h"

/* Galaxy player-property slots already mirrored into the SC2 resource HUD. */
enum {
    SC2_ECONOMY_MAX_PLAYERS = 32,
    SC2_PLAYER_PROP_MINERALS = 0,
    SC2_PLAYER_PROP_VESPENE = 1,
    SC2_PLAYER_PROP_SUPPLY_USED = 4,
    SC2_PLAYER_PROP_SUPPLY_CAP = 5
};

typedef struct {
    float supply_used, supply_made;
    uint32_t player;
    bool accounted;
} sc2EconomyUnitState_t;

bool SC2_EconomyCanSpend(uint32_t player, float minerals, float vespene);
bool SC2_EconomySpend(uint32_t player, float minerals, float vespene);
bool SC2_EconomyCredit(uint32_t player, float minerals, float vespene);
bool SC2_EconomyRefund(uint32_t player, float minerals, float vespene);
bool SC2_EconomyCanReserveSupply(uint32_t player, float supply);
bool SC2_EconomyReserveSupply(uint32_t player, float supply);
bool SC2_EconomyReleaseSupply(uint32_t player, float supply);
bool SC2_EconomyChangeSupplyCap(uint32_t player, float delta);
bool SC2_EconomyAccountUnit(struct edict_s *unit);
bool SC2_EconomyAccountUnitState(struct edict_s *unit, bool account_supply_made);
bool SC2_EconomyUnaccountUnit(struct edict_s *unit);
bool SC2_EconomyOwnerChanged(struct edict_s *unit, uint32_t old_player);
bool SC2_EconomyCommitReservedUnit(struct edict_s *unit, float reserved_supply,
                                   bool account_supply_made);
bool SC2_EconomyCompleteUnit(struct edict_s *unit);
bool SC2_EconomyUnitDied(struct edict_s *unit);
bool SC2_EconomyUnitRevived(struct edict_s *unit);

#endif
