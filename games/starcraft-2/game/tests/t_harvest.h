#include "games/starcraft-2/game/sc2_harvest.h"
#include "games/starcraft-2/common/sc2_tech_tree.h"

TEST(sc2_harvest, command_cancel_preserves_cargo_for_explicit_return) {
    edict_t worker={0};
    worker.harvest=(sc2HarvestState_t){.phase=SC2_HARVEST_TO_DROPOFF,.carried=5.0f,
        .resource_kind=SC2_TECH_RESOURCE_MINERALS,.resource_number=7};
    SC2_HarvestCancel(&worker);
    T_EQ(worker.harvest.phase,SC2_HARVEST_CARRYING);
    T_FEQ(worker.harvest.carried,5.0f,0.001f);
    T_EQ(worker.harvest.resource_number,UINT32_MAX);
    T_ASSERT(!worker.harvest.scheduled);
}

TEST(sc2_harvest, death_or_transform_discards_cargo_and_job_state) {
    edict_t worker={0};
    worker.harvest=(sc2HarvestState_t){.phase=SC2_HARVEST_CARRYING,.carried=4.0f,
        .resource_kind=SC2_TECH_RESOURCE_VESPENE,.resource_number=UINT32_MAX};
    SC2_HarvestUnitDied(&worker);
    T_EQ(worker.harvest.phase,SC2_HARVEST_IDLE);
    T_FEQ(worker.harvest.carried,0.0f,0.001f);
    T_ASSERT(!worker.harvest.scheduled);
    T_EQ(worker.harvest.resource_number,UINT32_MAX);
    worker.harvest=(sc2HarvestState_t){.phase=SC2_HARVEST_CARRYING,.carried=3.0f,
        .resource_kind=SC2_TECH_RESOURCE_MINERALS,.resource_number=UINT32_MAX};
    SC2_HarvestEntityTransformed(&worker);
    T_EQ(worker.harvest.phase,SC2_HARVEST_IDLE);
    T_FEQ(worker.harvest.carried,0.0f,0.001f);
}
