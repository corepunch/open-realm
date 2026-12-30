#ifndef SC2_PRODUCTION_H
#define SC2_PRODUCTION_H

#include "games/starcraft-2/common/sc2_tech_tree.h"

enum { SC2_PRODUCTION_QUEUE_LIMIT = 5 };

typedef struct {
    sc2TechAction_t const *action;
    uint32_t started_at, target_number, result_number, source_number, travel_started_at;
    uint8_t owner;
    float reserved_supply;
    vec2_t point;
    bool has_point, active, travel_started;
} sc2ProductionItem_t;

typedef struct {
    uint8_t head, count;
    uint16_t active_slot;
    uint32_t last_tick;
    bool scheduled;
    sc2ProductionItem_t items[SC2_PRODUCTION_QUEUE_LIMIT];
} sc2ProductionQueue_t;

bool SC2_ProductionCanEnqueue(struct edict_s const *producer, sc2TechAction_t const *action);
bool SC2_ProductionEnqueue(struct edict_s *producer, sc2TechAction_t const *action,
                           vec2_t const *point, uint32_t target_number);
void SC2_ProductionCancel(struct edict_s *producer, bool refund);
void SC2_ProductionCancelSelected(struct edict_s *client, bool refund);
void SC2_ProductionReset(void);
void SC2_ProductionTick(void);
uint32_t SC2_ProductionCountOutput(uint32_t player, cstring_t unit_id, sc2TechCountMode_t mode);
uint32_t SC2_ProductionCountBehavior(uint32_t player,cstring_t behavior_id,sc2TechCountMode_t mode);
uint32_t SC2_ProductionCountUnitBehavior(edict_t const *unit,cstring_t behavior_id,sc2TechCountMode_t mode);
uint32_t SC2_ProductionCountRequirement(uint32_t player, sc2TechReqNode_t const *node,
                                        sc2TechCountMode_t mode, struct edict_s const *producer);
bool SC2_ProductionHasQueuedUpgrade(uint32_t player, cstring_t upgrade_id,
                                    struct edict_s const *excluding_producer,
                                    sc2ProductionItem_t const *excluding_item);
bool SC2_ProductionIsBuilding(struct edict_s const *unit);

bool SC2_BuildStart(struct edict_s *producer, sc2ProductionItem_t *item);
bool SC2_BuildValidate(struct edict_s *producer, sc2TechAction_t const *action,
                       vec2_t const *point, uint32_t target_number);
bool SC2_BuildComplete(struct edict_s *producer, sc2ProductionItem_t *item);
void SC2_BuildCancel(struct edict_s *producer, sc2ProductionItem_t *item, bool refund);
bool SC2_TrainStart(struct edict_s *producer, sc2ProductionItem_t *item);
bool SC2_TrainComplete(struct edict_s *producer, sc2ProductionItem_t *item);
void SC2_TrainCancel(struct edict_s *producer, sc2ProductionItem_t *item, bool refund);
bool SC2_ResearchStart(struct edict_s *producer, sc2ProductionItem_t *item);
bool SC2_ResearchComplete(struct edict_s *producer, sc2ProductionItem_t *item);
void SC2_ResearchCancel(struct edict_s *producer, sc2ProductionItem_t *item, bool refund);
bool SC2_MorphStart(struct edict_s *producer, sc2ProductionItem_t *item);
bool SC2_MorphComplete(struct edict_s *producer, sc2ProductionItem_t *item);
void SC2_MorphCancel(struct edict_s *producer, sc2ProductionItem_t *item, bool refund);

#endif
