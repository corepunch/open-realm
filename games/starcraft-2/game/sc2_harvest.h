#ifndef SC2_HARVEST_H
#define SC2_HARVEST_H

#include "common/common.h"

typedef enum {
    SC2_HARVEST_IDLE,
    SC2_HARVEST_TO_RESOURCE,
    SC2_HARVEST_GATHERING,
    SC2_HARVEST_TO_DROPOFF,
    SC2_HARVEST_RETURNING,
    SC2_HARVEST_CARRYING
} sc2HarvestPhase_t;

typedef struct {
    uint32_t resource_number, depot_number, next_time, active_slot;
    uint8_t resource_kind, phase;
    bool scheduled, remove_when_empty;
    float carried, harvest_amount, harvest_period, range;
} sc2HarvestState_t;

bool SC2_HarvestStart(struct edict_s *worker, struct edict_s *resource, cstring_t ability_id);
bool SC2_HarvestSmart(struct edict_s *worker, struct edict_s *target);
bool SC2_HarvestPoint(struct edict_s *worker, cstring_t ability_id, vec2_t const *point);
bool SC2_HarvestInitResource(struct edict_s *resource);
void SC2_HarvestReset(void);
void SC2_HarvestCancel(struct edict_s *worker);
bool SC2_HarvestReturn(struct edict_s *worker);
void SC2_HarvestTick(void);
void SC2_HarvestEntityRemoved(struct edict_s *unit);
void SC2_HarvestEntityTransformed(struct edict_s *unit);
void SC2_HarvestUnitDied(struct edict_s *unit);

#endif
