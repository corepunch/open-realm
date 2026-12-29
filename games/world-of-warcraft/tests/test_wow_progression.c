#include "shared/test.h"
#include "game/g_progression.h"

#include <limits.h>
#include <string.h>

TEST(wow_progression, derives_classic_level_and_within_level_xp) {
    wowProgressionState_t state;
    Wow_ProgressionState(120, &state);
    T_EQ(state.level, 1);
    T_EQ(state.total_xp, 120);
    T_EQ(state.level_xp, 120);
    T_EQ(state.next_level_xp, 400);
    Wow_ProgressionState(400, &state);
    T_EQ(state.level, 2);
    T_EQ(state.level_xp, 0);
    T_EQ(state.next_level_xp, 900);
    Wow_ProgressionState(UINT32_MAX, &state);
    T_EQ(state.level, WOW_PROGRESS_LEVEL_CAP);
    T_EQ(state.level_xp, 0);
    T_EQ(state.next_level_xp, 0);
}

TEST(wow_progression, kill_xp_uses_creature_entry_template_values) {
    wowCreature_t creature = {.min_level = 10, .max_level = 12, .experience_modifier = 1.0f};
    T_EQ(Wow_ProgressionKillXP(10, &creature), 95);
    creature.min_level = 12;
    T_EQ(Wow_ProgressionKillXP(10, &creature), 115);
    creature.min_level = 10;
    creature.experience_modifier = 2.0f;
    T_EQ(Wow_ProgressionKillXP(10, &creature), 190);
}

TEST(wow_progression, gray_creatures_and_invalid_templates_award_no_xp) {
    wowCreature_t creature = {.min_level = 1, .max_level = 2, .experience_modifier = 1.0f};
    T_EQ(Wow_ProgressionKillXP(6, &creature), 0);
    creature.min_level = 0;
    T_EQ(Wow_ProgressionKillXP(1, &creature), 0);
    creature.min_level = 10;
    creature.experience_modifier = 0.0f;
    T_EQ(Wow_ProgressionKillXP(10, &creature), 0);
    T_EQ(Wow_ProgressionKillXP(WOW_PROGRESS_LEVEL_CAP, &creature), 0);
}

TEST(wow_progression, experience_addition_saturates_without_changing_save_units) {
    edict_t *player = &wow_edicts[0];
    edict_t saved_player = *player;
    wowEntityLocal_t saved_local = wow_entity_locals[0];
    *player = (edict_t){.inuse = true, .client = &wow_clients[0].client};
    wow_entity_locals[0] = (wowEntityLocal_t){.experience = UINT32_MAX - 2};
    T_EQ(Wow_ProgressionAddXP(player, 20), 2);
    T_EQ(wow_entity_locals[0].experience, UINT32_MAX);
    *player = saved_player;
    wow_entity_locals[0] = saved_local;
}

TEST(wow_progression, award_requires_live_player_and_hostile_imported_creature) {
    uint32_t const victim_index = MAX_CLIENTS;
    edict_t *player = &wow_edicts[0], *victim = &wow_edicts[victim_index];
    edict_t saved_player = *player, saved_victim = *victim;
    wowEntityLocal_t saved_player_local = wow_entity_locals[0];
    wowEntityLocal_t saved_victim_local = wow_entity_locals[victim_index];
    *player = (edict_t){.inuse = true, .client = &wow_clients[0].client};
    *victim = (edict_t){.inuse = true, .svflags = SVF_MONSTER};
    wow_entity_locals[0] = (wowEntityLocal_t){.health = 100, .experience = 120};
    wow_entity_locals[victim_index] = (wowEntityLocal_t){.dead = true, .creature_entry = 6};
    T_ASSERT(victim->s.flags == 0);
    T_EQ(Wow_ProgressionAwardKill(player, victim), 0);
    victim->s.flags |= EF_HOSTILE;
    T_EQ(Wow_ProgressionAwardKill(player, victim), 50);
    T_EQ(wow_entity_locals[0].experience, 170);
    victim->s.flags &= ~EF_HOSTILE;
    wow_entity_locals[victim_index].hostile = true;
    T_EQ(Wow_ProgressionAwardKill(player, victim), 50);
    wow_entity_locals[victim_index].hostile = false;
    T_EQ(Wow_ProgressionAwardKill(player, victim), 0);
    wow_entity_locals[victim_index].creature_entry = UINT32_MAX;
    T_EQ(Wow_ProgressionAwardKill(player, victim), 0);
    player->inuse = false;
    T_EQ(Wow_ProgressionAwardKill(player, victim), 0);
    *player = saved_player;
    *victim = saved_victim;
    wow_entity_locals[0] = saved_player_local;
    wow_entity_locals[victim_index] = saved_victim_local;
}
