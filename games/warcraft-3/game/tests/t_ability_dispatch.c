#ifdef BZ_TESTS
#include "test.h"
#include "../g_local.h"
#include "../game/skills/s_skills.h"

edict_t *alloc_test_unit(uint32_t class_id, float x, float y);
void reset_entities(void);
void setup_test_world(void);
slkTestData_t *parse_slk_string(char const *slk_text);
void free_slk_rows(slkTestData_t *rows);

/* An object-data Heal alias must retain its authored amount and cost under autocast. */
TEST(wc3_ability_dispatch, autocast_keeps_authored_alias) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y4;X6\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"targs\"\n"
        "C;Y1;X4;K\"Cost1\"\nC;Y1;X5;K\"Rng1\"\nC;Y1;X6;K\"DataA1\"\n"
        "C;Y2;X1;K\"Ahea\"\nC;Y2;X2;K\"Ahea\"\nC;Y2;X3;K\"air,ground,friend\"\n"
        "C;Y2;X4;K\"5\"\nC;Y2;X5;K\"600\"\nC;Y2;X6;K\"25\"\n"
        "C;Y3;X1;K\"A001\"\nC;Y3;X2;K\"Ahea\"\nC;Y3;X3;K\"air,ground,friend\"\n"
        "C;Y3;X4;K\"13\"\nC;Y3;X5;K\"600\"\nC;Y3;X6;K\"37\"\n"
        "C;Y4;X1;K\"A002\"\nC;Y4;X2;K\"Ahea\"\nC;Y4;X3;K\"air,ground,friend\"\n"
        "C;Y4;X4;K\"23\"\nC;Y4;X5;K\"600\"\nC;Y4;X6;K\"89\"\nE\n";
    UnitAbilities_t list = { .abilList = "A001,A002" };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities();
    setup_test_world();
    edict_t *caster = alloc_test_unit(MAKEFOURCC('h','p','r','i'), 0, 0);
    edict_t *target = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 50, 0);
    caster->data.UnitAbilities = &list;
    caster->mana.value = caster->mana.max_value = 200;
    caster->s.player = target->s.player = 0;
    caster->svflags |= SVF_MONSTER;
    target->svflags |= SVF_MONSTER;
    target->targtype = TARG_GROUND;
    target->health.value = 100; target->health.max_value = 1000;
    T_ASSERT(G_SetUnitAutocast(caster, FS_SLKKey("A001"), true));
    T_ASSERT(G_TryUnitAutocast(caster));
    T_FEQ(target->health.value, 137, 0.001f);
    T_FEQ(caster->mana.value, 187, 0.001f);
    T_ASSERT(G_UnitAutocastIsOn(caster, FS_SLKKey("A001")));
    T_ASSERT(!G_UnitAutocastIsOn(caster, FS_SLKKey("A002")));
    T_ASSERT(G_SetUnitAutocast(caster, FS_SLKKey("A001"), false));
    T_ASSERT(!G_TryUnitAutocast(caster));
    T_ASSERT(G_SetUnitAutocast(caster, FS_SLKKey("A002"), true));
    T_ASSERT(G_TryUnitAutocast(caster));
    T_FEQ(target->health.value, 226, 0.001f);
    T_FEQ(caster->mana.value, 164, 0.001f);
    T_ASSERT(G_ActorRemoveSkill(caster, FS_SLKKey("A002")));
    T_EQ(caster->unit_state->autocast, 0);
    T_ASSERT(!G_TryUnitAutocast(caster));
    T_ASSERT(!G_SetUnitAutocast(caster, FS_SLKKey("A002"), true));
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("A002")));
    T_ASSERT(G_SetUnitAutocast(caster, FS_SLKKey("A002"), true));
    T_ASSERT(G_TryUnitAutocast(caster));
    T_FEQ(target->health.value, 315, 0.001f);
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}
/* All Human boolean-message handlers and Repair must switch without leaking the old policy. */
TEST(wc3_ability_dispatch, autocast_boolean_messages_switch_and_remove) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y8;X2\nC;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\n"
        "C;Y2;X1;K\"Ahea\"\nC;Y2;X2;K\"Ahea\"\n"
        "C;Y3;X1;K\"Ainf\"\nC;Y3;X2;K\"Ainf\"\n"
        "C;Y4;X1;K\"Aslo\"\nC;Y4;X2;K\"Aslo\"\n"
        "C;Y5;X1;K\"Asps\"\nC;Y5;X2;K\"Asps\"\n"
        "C;Y6;X1;K\"Arep\"\nC;Y6;X2;K\"Arep\"\n"
        "C;Y7;X1;K\"Aren\"\nC;Y7;X2;K\"Aren\"\n"
        "C;Y8;X1;K\"AEpa\"\nC;Y8;X2;K\"AEpa\"\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    uint32_t const codes[] = { MAKEFOURCC('A','h','e','a'), MAKEFOURCC('A','i','n','f'),
        MAKEFOURCC('A','s','l','o'), MAKEFOURCC('A','s','p','s'),
        MAKEFOURCC('A','r','e','p'), MAKEFOURCC('A','r','e','n') };
    reset_entities(); setup_test_world();
    edict_t *caster = alloc_test_unit(MAKEFOURCC('h','p','r','i'), 0, 0);
    UnitAbilities_t list = { .abilList = "" };
    caster->data.UnitAbilities = &list;
    FOR_LOOP(i, sizeof(codes) / sizeof(codes[0])) {
        T_ASSERT(G_ActorAddSkill(caster, codes[i]));
        T_ASSERT(G_SetUnitAutocast(caster, codes[i], true));
        T_ASSERT(G_UnitAutocastIsOn(caster, codes[i]));
        if (i) T_ASSERT(!G_UnitAutocastIsOn(caster, codes[i - 1]));
    }
    T_ASSERT(G_SetUnitAutocast(caster, codes[4], false));
    T_ASSERT(G_UnitAutocastIsOn(caster, codes[5]));
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("AEpa")));
    T_ASSERT(!G_SetUnitAutocast(caster, FS_SLKKey("AEpa"), true));
    T_ASSERT(G_UnitAutocastIsOn(caster, codes[5]));
    T_ASSERT(G_ActorRemoveSkill(caster, codes[5]));
    T_ASSERT(!(caster->aiflags & AI_AUTOCAST_ACTIVE));
    T_ASSERT(!(caster->aiflags & AI_AUTOCAST_REPAIR));
    T_EQ(caster->unit_state->autocast, 0);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

/* Stock Shackles supplies separate caster/target buffs; cancellation must release only this cast's target. */
TEST(wc3_ability_dispatch, shackles_locks_target_until_its_channel_ends) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X8\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"targs\"\nC;Y1;X4;K\"Rng1\"\n"
        "C;Y1;X5;K\"Dur1\"\nC;Y1;X6;K\"HeroDur1\"\nC;Y1;X7;K\"DataA1\"\nC;Y1;X8;K\"BuffID1\"\n"
        "C;Y2;X1;K\"Amls\"\nC;Y2;X2;K\"Amls\"\nC;Y2;X3;K\"air,enemy\"\nC;Y2;X4;K\"800\"\n"
        "C;Y2;X5;K\"10\"\nC;Y2;X6;K\"10\"\nC;Y2;X7;K\"30\"\nC;Y2;X8;K\"Bmlc,Bmlt\"\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    UnitAbilities_t list = { .abilList = "Amls" };
    reset_entities(); setup_test_world(); level.time = 1000;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    edict_t *caster = alloc_test_unit(MAKEFOURCC('h','p','r','i'), 0, 0);
    edict_t *target = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 100, 0), *first = NULL, *second = NULL;
    caster->data.UnitAbilities = &list; caster->s.player = 0; target->s.player = 1;
    caster->svflags |= SVF_MONSTER;
    target->svflags |= SVF_MONSTER; target->targtype = TARG_AIR;
    target->health.value = target->health.max_value = 1000;
    T_ASSERT(S_CastUnitTargetSpell(caster, FS_SLKKey("Amls"), target));
    FILTER_EDICTS(ent, ent->owner == caster && ent->think == human_ability_think) { first = ent; break; }
    T_NOT_NULL(first);
    T_ASSERT(!S_HumanCanAttack(target)); T_FEQ(S_HumanMoveFactor(target), 0, 0.001f);
    T_ASSERT(!G_UnitStatusLevel(target, FS_SLKKey("Bmlc")));
    T_ASSERT(S_CastUnitTargetSpell(caster, FS_SLKKey("Amls"), target));
    FILTER_EDICTS(ent, ent != first && ent->owner == caster && ent->think == human_ability_think) {
        second = ent; break;
    }
    T_NOT_NULL(second);
    if (first) G_RunEntity(first);
    T_ASSERT(S_SpellIsChanneling(caster)); T_ASSERT(!S_HumanCanAttack(target));
    S_SpellCancelChannel(caster);
    if (second) G_RunEntity(second);
    T_ASSERT(S_HumanCanAttack(target)); T_FEQ(S_HumanMoveFactor(target), 1, 0.001f);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

TEST(wc3_ability_dispatch, resistant_skin_uses_hero_duration_for_aerial_shackles) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X8\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"targs\"\nC;Y1;X4;K\"Rng1\"\n"
        "C;Y1;X5;K\"Dur1\"\nC;Y1;X6;K\"HeroDur1\"\nC;Y1;X7;K\"DataA1\"\nC;Y1;X8;K\"BuffID1\"\n"
        "C;Y2;X1;K\"Amls\"\nC;Y2;X2;K\"Amls\"\nC;Y2;X3;K\"air,enemy\"\nC;Y2;X4;K\"800\"\n"
        "C;Y2;X5;K\"10\"\nC;Y2;X6;K\"3\"\nC;Y2;X7;K\"30\"\nC;Y2;X8;K\"Bmlc,Bmlt\"\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    UnitAbilities_t list = { .abilList = "Amls" };
    edict_t *caster, *target;

    reset_entities(); setup_test_world(); level.time = 1000;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    caster = alloc_test_unit(MAKEFOURCC('h','p','r','i'), 0, 0);
    target = alloc_test_unit(MAKEFOURCC('h','g','r','y'), 100, 0);
    caster->data.UnitAbilities = &list; caster->s.player = 0; target->s.player = 1;
    caster->svflags |= SVF_MONSTER;
    target->svflags |= SVF_MONSTER; target->targtype = TARG_AIR;
    target->health.value = target->health.max_value = 1000;
    target->unit_state->ranks[0] = MAKE(heroability_t,
        .code = MAKEFOURCC('A','C','s','k'), .level = 1);
    T_ASSERT(S_UnitIsResistant(target));
    T_ASSERT(S_CastUnitTargetSpell(caster, FS_SLKKey("Amls"), target));
    {
        heroabilitystatus_t *status = unit_findstatus(target, FS_SLKKey("Bmlt"));
        T_NOT_NULL(status);
        if (status) T_FEQ((float)(status->timestamp - G_Time()) / 1000.0f, 3.0f, 0.001f);
    }

    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

/* Replacing the buff while the old thinker exists must not let that thinker
 * damage the target or remove the newer buff during channel cleanup. */
TEST(wc3_ability_dispatch, shackles_old_thinker_does_not_own_replacement_status) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X8\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"targs\"\nC;Y1;X4;K\"Rng1\"\n"
        "C;Y1;X5;K\"Dur1\"\nC;Y1;X6;K\"HeroDur1\"\nC;Y1;X7;K\"DataA1\"\nC;Y1;X8;K\"BuffID1\"\n"
        "C;Y2;X1;K\"Amls\"\nC;Y2;X2;K\"Amls\"\nC;Y2;X3;K\"air,enemy\"\nC;Y2;X4;K\"800\"\n"
        "C;Y2;X5;K\"10\"\nC;Y2;X6;K\"10\"\nC;Y2;X7;K\"30\"\nC;Y2;X8;K\"Bmlc,Bmlt\"\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    UnitAbilities_t list = { .abilList = "Amls" };
    edict_t *caster, *target, *thinker = NULL;
    heroabilitystatus_t *slot;
    uint32_t new_instance;
    float before;
    reset_entities(); setup_test_world(); level.time = 1000;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    caster = alloc_test_unit(MAKEFOURCC('h','p','r','i'), 0, 0);
    target = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 100, 0);
    caster->data.UnitAbilities = &list; caster->s.player = 0; target->s.player = 1;
    caster->svflags |= SVF_MONSTER;
    target->svflags |= SVF_MONSTER; target->targtype = TARG_AIR;
    target->health.value = target->health.max_value = 1000;
    T_ASSERT(S_CastUnitTargetSpell(caster, FS_SLKKey("Amls"), target));
    FILTER_EDICTS(ent, ent->owner == caster && ent->think == human_ability_think) {
        thinker = ent; break;
    }
    T_NOT_NULL(thinker);
    slot = unit_findstatus(target, FS_SLKKey("Bmlt"));
    T_NOT_NULL(slot);
    T_EQ(thinker->variation, slot->instance_id);
    T_ASSERT(unit_addtimedstatus(target, "Bmlt", 1, 10.0f));
    slot = unit_findstatus(target, FS_SLKKey("Bmlt"));
    T_NOT_NULL(slot);
    new_instance = slot->instance_id;
    T_NE(thinker->variation, new_instance);
    before = target->health.value;
    G_RunEntity(thinker);
    T_FEQ(target->health.value, before, 0.001f);
    slot = unit_findstatus(target, FS_SLKKey("Bmlt"));
    T_NOT_NULL(slot);
    T_EQ(slot->instance_id, new_instance);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}


/* Adversarial object data: a shared child, two aliases of one base spell,
 * a cycle and a missing row. Neither direct grants nor other books are
 * removed when the first source is withdrawn. */
TEST(wc3_jungle, spellbook_grants_use_authored_children_and_independent_ranks) {
    char const slk[] =
        "ID;PWXL;N;EBB;Y8;X4\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"DataA1\"\nC;Y1;X4;K\"levels\"\n"
        "C;Y2;X1;K\"BK01\"\nC;Y2;X2;K\"Aspb\"\nC;Y2;X3;K\"AX01,AX02,NOPE\"\n"
        "C;Y3;X1;K\"BK02\"\nC;Y3;X2;K\"Aspb\"\nC;Y3;X3;K\"AX01,BK03\"\n"
        "C;Y4;X1;K\"BK03\"\nC;Y4;X2;K\"Aspb\"\nC;Y4;X3;K\"BK02,AX03\"\n"
        "C;Y5;X1;K\"AX01\"\nC;Y5;X2;K\"AHad\"\nC;Y5;X3;K1\nC;Y5;X4;K3\n"
        "C;Y6;X1;K\"AX02\"\nC;Y6;X2;K\"AHad\"\nC;Y6;X3;K2\nC;Y6;X4;K3\n"
        "C;Y7;X1;K\"AX03\"\nC;Y7;X2;K\"AUau\"\nC;Y7;X3;K3\nC;Y7;X4;K3\n"
        "C;Y8;X1;K\"BK04\"\nC;Y8;X2;K\"Aspb\"\nC;Y8;X3;K\"AX03\"\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    uint32_t a = FS_SLKKey("AX01"), b = FS_SLKKey("AX02"), c = FS_SLKKey("AX03");
    uint32_t one = FS_SLKKey("BK01"), two = FS_SLKKey("BK02");
    reset_entities();
    setup_test_world();
    edict_t *u = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    T_ASSERT(G_ActorAddSkill(u, one));
    T_ASSERT(G_ActorHasSkill(u, "AX01"));
    T_ASSERT(!G_ActorHasSkill(u, "NOPE"));
    T_EQ(G_UnitAbilityLevel(u, b), 1);
    T_EQ(G_UnitSetAbilityLevel(u, a, 2), 2);
    T_EQ(G_UnitSetAbilityLevel(u, b, 3), 3);
    T_EQ(G_UnitAbilityLevel(u, a), 2);
    T_EQ(G_UnitAbilityLevel(u, b), 3);
    T_EQ(G_UnitAbilityLevel(u, one), 1);
    T_EQ(S_ResolveAbilityAlias(u, FS_SLKKey("AHad")).level, 2);
    T_ASSERT(G_ActorAddSkill(u, two));
    T_EQ(G_UnitAbilityLevel(u, c), 1);
    T_ASSERT(G_ActorRemoveSkill(u, one));
    T_EQ(G_UnitAbilityLevel(u, a), 2);
    T_EQ(G_UnitAbilityLevel(u, b), 0);
    T_ASSERT(G_ActorRemoveSkill(u, two));
    T_EQ(G_UnitAbilityLevel(u, a), 0);
    T_EQ(G_UnitAbilityLevel(u, c), 0);
    T_EQ(G_UnitAbilityLevel(u, FS_SLKKey("BK03")), 0);
    T_ASSERT(G_ActorAddSkill(u, c));
    T_ASSERT(G_ActorAddSkill(u, FS_SLKKey("BK04")));
    T_ASSERT(G_ActorRemoveSkill(u, FS_SLKKey("BK04")));
    T_EQ(G_UnitAbilityLevel(u, c), 1);
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_jungle, passive_child_ticks_real_damage_and_stops_on_removal) {
    char const slk[] =
        "ID;PWXL;N;EBB;Y3;X6\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"DataA1\"\nC;Y1;X4;K\"levels\"\n"
        "C;Y1;X5;K\"Area1\"\nC;Y1;X6;K\"targs1\"\n"
        "C;Y2;X1;K\"BX01\"\nC;Y2;X2;K\"Aspb\"\nC;Y2;X3;K\"AX05\"\nC;Y2;X4;K1\n"
        "C;Y3;X1;K\"AX05\"\nC;Y3;X2;K\"Apig\"\nC;Y3;X3;K0.04\nC;Y3;X4;K1\n"
        "C;Y3;X5;K230\nC;Y3;X6;K\"ground,enemies\"\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities();
    setup_test_world();
    level.time = 0;
    edict_t *caster = alloc_test_unit(FS_SLKKey("hfoo"), 0, 0);
    edict_t *enemy = alloc_test_unit(FS_SLKKey("hfoo"), 55, 0);
    caster->s.player = 0;
    enemy->s.player = 1;
    caster->svflags |= SVF_MONSTER;
    enemy->svflags |= SVF_MONSTER;
    enemy->targtype = TARG_GROUND;
    enemy->health.max_value = enemy->health.value = 100;
    memset(level.alliances, 0, sizeof(level.alliances));
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("BX01")));
    T_EQ(G_UnitAbilityLevel(caster, FS_SLKKey("AX05")), 1);
    T_EQ(S_ResolveAbilityAlias(caster, FS_SLKKey("Apig")).alias, FS_SLKKey("AX05"));
    T_FEQ(G_AbilityLevel(FS_SLKKey("AX05"), 1)->data[0].number, 0.04f, 0.0001f);
    S_RunAbilityUpdates(caster);
    level.time = 1000;
    S_RunAbilityUpdates(caster);
    T_FEQ(enemy->health.value, 99.96f, 0.0001f);
    level.time = 2000;
    S_RunAbilityUpdates(caster);
    T_FEQ(enemy->health.value, 99.92f, 0.0001f);
    T_ASSERT(G_ActorRemoveSkill(caster, FS_SLKKey("BX01")));
    level.time = 3000;
    S_RunAbilityUpdates(caster);
    T_FEQ(enemy->health.value, 99.92f, 0.0001f);
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_jungle, direct_alias_ranks_are_not_the_five_hero_talent_slots) {
    cstring_t file = Test_TempPath("wc3-script-ranks.sav");
    char const slk[] =
        "ID;PWXL;N;EBB;Y10;X4\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"DataA1\"\nC;Y1;X4;K\"levels\"\n"
        "C;Y2;X1;K\"XA01\"\nC;Y2;X2;K\"AHad\"\nC;Y2;X3;K1\nC;Y2;X4;K3\n"
        "C;Y3;X1;K\"XA02\"\nC;Y3;X2;K\"AHad\"\nC;Y3;X3;K2\nC;Y3;X4;K3\n"
        "C;Y4;X1;K\"XA03\"\nC;Y4;X2;K\"AHad\"\nC;Y4;X3;K3\nC;Y4;X4;K3\n"
        "C;Y5;X1;K\"XA04\"\nC;Y5;X2;K\"AHad\"\nC;Y5;X3;K4\nC;Y5;X4;K3\n"
        "C;Y6;X1;K\"XA05\"\nC;Y6;X2;K\"AHad\"\nC;Y6;X3;K5\nC;Y6;X4;K3\n"
        "C;Y7;X1;K\"XA06\"\nC;Y7;X2;K\"AHad\"\nC;Y7;X3;K6\nC;Y7;X4;K3\n"
        "C;Y8;X1;K\"XA07\"\nC;Y8;X2;K\"AHad\"\nC;Y8;X3;K7\nC;Y8;X4;K3\n"
        "C;Y9;X1;K\"XA08\"\nC;Y9;X2;K\"Aspb\"\nC;Y9;X3;K\"PA01\"\nC;Y9;X4;K1\n"
        "C;Y10;X1;K\"PA01\"\nC;Y10;X2;K\"AUau\"\nC;Y10;X3;K2\nC;Y10;X4;K3\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities();
    setup_test_world();
    edict_t *u = alloc_test_unit(FS_SLKKey("hfoo"), 0, 0);
    uint32_t const unit_index = (uint32_t)(u - g_edicts);
    uint32_t codes[] = {
        FS_SLKKey("XA01"), FS_SLKKey("XA02"), FS_SLKKey("XA03"), FS_SLKKey("XA04"),
        FS_SLKKey("XA05"), FS_SLKKey("XA06"), FS_SLKKey("XA07")
    };
    FOR_LOOP(i, sizeof(codes) / sizeof(codes[0])) {
        T_EQ(G_UnitAbilityLevel(u, codes[i]), 0);
        T_ASSERT(G_ActorAddSkill(u, codes[i]));
        T_EQ(G_UnitAbilityLevel(u, codes[i]), 1);
        T_EQ(G_UnitSetAbilityLevel(u, codes[i], 2 + i % 2), 2 + i % 2);
    }
    T_EQ(S_ResolveAbilityAlias(u, FS_SLKKey("AHad")).level, 2);
    T_ASSERT(G_ActorAddSkill(u, FS_SLKKey("XA08")));
    T_EQ(G_UnitSetAbilityLevel(u, FS_SLKKey("PA01"), 3), 3);
    T_ASSERT(G_ActorRemoveSkill(u, codes[0]));
    T_EQ(G_UnitAbilityLevel(u, codes[0]), 0);
    T_EQ(G_UnitAbilityLevel(u, FS_SLKKey("PA01")), 3);
    T_EQ(S_ResolveAbilityAlias(u, FS_SLKKey("AHad")).level, 3);
    T_ASSERT(G_ActorAddSkill(u, codes[0]));
    T_EQ(G_UnitAbilityLevel(u, codes[0]), 1);
    T_ASSERT(WriteGame(file));
    T_ASSERT(ReadGame(file));
    u = &g_edicts[unit_index];
    T_ASSERT(G_ActorRemoveSkill(u, FS_SLKKey("XA08")));
    T_EQ(G_UnitAbilityLevel(u, FS_SLKKey("PA01")), 0);
    for (uint32_t i = 1; i < sizeof(codes) / sizeof(codes[0]); ++i)
        T_EQ(G_UnitAbilityLevel(u, codes[i]), 2 + i % 2);
    FOR_LOOP(i, MAX_HERO_ABILITIES) T_EQ(u->unit_state->ranks[i].level, 0);
    remove(file);
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

/* A script can lend a helper a unit-target alias for just one order. The
 * target's timed status is not the helper's ability or the base spell. */
static const char target_alias_rows[] =
    "ID;PWXL;N;EBB;Y6;X9\n"
    "C;Y1;X1;K\"alias\"\nC;X2;K\"code\"\nC;X3;K\"targs1\"\nC;X4;K\"Rng1\"\n"
    "C;X5;K\"Dur1\"\nC;X6;K\"HeroDur1\"\nC;X7;K\"BuffID1\"\nC;X8;K\"levels\"\nC;X9;K\"Cost1\"\n"
    "C;Y2;X1;K\"AC01\"\nC;X2;K\"Acri\"\nC;X3;K\"ground,air,friend\"\nC;X4;K9000\n"
    "C;X5;K2.999\nC;X6;K2.999\nC;X7;K\"BC01\"\nC;X8;K1\n"
    "C;Y3;X1;K\"AS01\"\nC;X2;K\"Aslo\"\nC;X3;K\"ground,friend\"\nC;X4;K9000\n"
    "C;X5;K0.65\nC;X6;K0.65\nC;X7;K\"BS01\"\nC;X8;K1\n"
    "C;Y4;X1;K\"Acri\"\nC;X2;K\"Acri\"\nC;X3;K\"air,ground,enemy,organic,neutral\"\nC;X4;K600\n"
    "C;X5;K9\nC;X6;K9\nC;X7;K\"Bcri\"\nC;X8;K1\nC;X9;K50\n"
    "C;Y5;X1;K\"Aslo\"\nC;X2;K\"Aslo\"\nC;X3;K\"ground,enemy\"\nC;X4;K600\n"
    "C;X5;K9\nC;X6;K9\nC;X7;K\"Bslo\"\nC;X8;K1\nC;X9;K50\n"
    "C;Y6;X1;K\"AC02\"\nC;X2;K\"Acri\"\nC;X3;K\"ground\"\nC;X4;K600\n"
    "C;X5;K2\nC;X6;K2\nC;X7;K\"BC02\"\nC;X8;K1\nE\n";

static edict_t *target_alias_unit(uint32_t player, float x) {
    edict_t *u = alloc_test_unit(MAKEFOURCC('h','f','o','o'), x, 0);
    u->s.player = player;
    u->svflags |= SVF_MONSTER;
    u->targtype = TARG_GROUND;
    u->health.value = u->health.max_value = 300;
    u->mana.value = u->mana.max_value = 200;
    return u;
}

TEST(wc3_jungle, target_alias_order_ids_roundtrip) {
    T_EQ(G_OrderId("cripple"), 852189);
    T_EQ(G_OrderId("slow"), 852075);
    T_ASSERT(!strcmp(G_OrderId2String(852189), "cripple"));
    T_ASSERT(!strcmp(G_OrderId2String(852075), "slow"));
}

TEST(wc3_jungle, target_alias_temporary_friendly_cast_refresh_and_expiry) {
    slkTestData_t *rows = parse_slk_string(target_alias_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world(); level.time = 1000;
    edict_t *caster = target_alias_unit(PLAYER_NEUTRAL_AGGRESSIVE, 0);
    edict_t *ally = target_alias_unit(PLAYER_NEUTRAL_AGGRESSIVE, 3500);
    edict_t *other = target_alias_unit(0, 3500);
    uint32_t skill = FS_SLKKey("AC01"), marker = FS_SLKKey("BC01");
    uint32_t slow = FS_SLKKey("AS01"), brief = FS_SLKKey("BS01");
    T_ASSERT(G_ActorAddSkill(caster, skill));
    T_ASSERT(!unit_issuetargetorder(caster, "cripple", other));
    T_ASSERT(unit_issuetargetorder(caster, "cripple", ally));
    T_EQ(G_GetIssuedOrderId(caster), 852189);
    T_ASSERT(G_ActorRemoveSkill(caster, skill));
    T_EQ(G_UnitAbilityLevel(caster, skill), 0);
    T_EQ(G_UnitStatusLevel(ally, marker), 1);
    T_EQ(G_UnitStatusLevel(ally, FS_SLKKey("Bcri")), 0);
    T_ASSERT(!unit_issuetargetorder(caster, "cripple", ally));
    level.time = 2100; unit_updatestatuses(ally);
    T_EQ(G_UnitStatusLevel(ally, marker), 1);
    T_ASSERT(G_ActorAddSkill(caster, skill));
    T_ASSERT(unit_issuetargetorder(caster, G_OrderId2String(852189), ally));
    T_ASSERT(G_ActorRemoveSkill(caster, skill));
    T_ASSERT(G_ActorAddSkill(caster, slow));
    T_ASSERT(!unit_issuetargetorder(caster, "slow", other));
    T_ASSERT(unit_issuetargetorder(caster, G_OrderId2String(852075), ally));
    T_EQ(G_GetIssuedOrderId(caster), 852075);
    T_ASSERT(G_ActorRemoveSkill(caster, slow));
    T_EQ(G_UnitStatusLevel(ally, brief), 1);
    T_EQ(G_UnitStatusLevel(ally, FS_SLKKey("Bslo")), 0);
    T_EQ(G_UnitStatusLevel(other, marker), 0);
    T_FEQ(caster->mana.value, 200, 0.001f);
    level.time = 2800; unit_updatestatuses(ally);
    T_EQ(G_UnitStatusLevel(ally, brief), 0);
    level.time = 4100; unit_updatestatuses(ally);
    T_EQ(G_UnitStatusLevel(ally, marker), 1);
    level.time = 5200; unit_updatestatuses(ally);
    T_EQ(G_UnitStatusLevel(ally, marker), 0);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

TEST(wc3_jungle, target_alias_stock_hostile_and_mask_fallback) {
    slkTestData_t *rows = parse_slk_string(target_alias_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world(); level.time = 1000;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    edict_t *caster = target_alias_unit(0, 0);
    edict_t *ally = target_alias_unit(0, 125);
    edict_t *enemy = target_alias_unit(1, 150);
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("AC02")));
    T_ASSERT(!S_CastUnitTargetSpell(caster, FS_SLKKey("AC02"), ally));
    T_ASSERT(G_ActorRemoveSkill(caster, FS_SLKKey("AC02")));
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("Acri")));
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("Aslo")));
    T_ASSERT(!unit_issuetargetorder(caster, "cripple", ally));
    T_ASSERT(!unit_issuetargetorder(caster, "slow", ally));
    T_ASSERT(unit_issuetargetorder(caster, "cripple", enemy));
    T_ASSERT(unit_issuetargetorder(caster, "slow", enemy));
    T_EQ(G_UnitStatusLevel(enemy, FS_SLKKey("Bcri")), 1);
    T_EQ(G_UnitStatusLevel(enemy, FS_SLKKey("Bslo")), 1);
    T_FEQ(caster->mana.value, 100, 0.001f);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

void attack_melee_cooldown(edict_t *self);

TEST(wc3_jungle, target_alias_custom_status_uses_cast_rank_until_expiry) {
    /* Deliberately unrelated identifiers: the debuff payload comes from
     * the ability row, not the marker's rawcode or the helper's current rank. */
    char const slk[] =
        "ID;PWXL;N;EBB;Y3;X15\n"
        "C;Y1;X1;K\"alias\"\nC;X2;K\"code\"\nC;X3;K\"targs1\"\nC;X4;K\"Rng1\"\n"
        "C;X5;K\"Dur1\"\nC;X6;K\"DataA1\"\nC;X7;K\"DataB1\"\nC;X8;K\"BuffID1\"\n"
        "C;X9;K\"levels\"\nC;X10;K\"targs2\"\nC;X11;K\"Rng2\"\nC;X12;K\"Dur2\"\n"
        "C;X13;K\"DataA2\"\nC;X14;K\"DataB2\"\nC;X15;K\"BuffID2\"\n"
        "C;Y2;X1;K\"AT01\"\nC;X2;K\"Aslo\"\nC;X3;K\"ground,friend\"\nC;X4;K700\n"
        "C;X5;K.65\nC;X7;K3.6\nC;X8;K\"BT01\"\nC;X9;K2\nC;X10;K\"ground,friend\"\n"
        "C;X11;K700\nC;X12;K.8\nC;X13;K.25\nC;X14;K.5\nC;X15;K\"BT01\"\n"
        "C;Y3;X1;K\"AT02\"\nC;X2;K\"Acri\"\nC;X3;K\"ground,friend\"\nC;X4;K700\n"
        "C;X5;K1.8\nC;X8;K\"BT02\"\nC;X9;K1\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world(); level.time = 1000;
    edict_t *caster = target_alias_unit(0, 0), *ally = target_alias_unit(0, 150);
    uint32_t skill = FS_SLKKey("AT01"), buff = FS_SLKKey("BT01");
    ally->unitinfo.MoveSpeed = 200;
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("AT02")));
    T_ASSERT(unit_issuetargetorder(caster, "cripple", ally));
    T_EQ(G_UnitStatusLevel(ally, FS_SLKKey("BT02")), 1);
    T_FEQ(unit_effective_speed(ally), 200, 0.001f);
    T_FEQ(unit_status_modifier_total(ally, WC3_STATUS_MOD_ATTACK_SPEED_PERCENT), 0, 0.001f);
    T_ASSERT(G_ActorAddSkill(caster, skill));
    T_ASSERT(unit_issuetargetorder(caster, "slow", ally));
    T_FEQ(unit_status_modifier_total(ally, WC3_STATUS_MOD_ATTACK_SPEED_PERCENT), -3.6f, 0.001f);
    T_FEQ(unit_effective_speed(ally), 200, 0.001f);
    T_EQ(G_UnitSetAbilityLevel(caster, skill, 2), 2);
    level.time = 1500; unit_updatestatuses(ally);
    T_ASSERT(unit_issuetargetorder(caster, "slow", ally));
    T_ASSERT(G_ActorRemoveSkill(caster, skill));
    level.time = 1800; unit_updatestatuses(ally);
    T_ASSERT(unit_findstatus(ally, buff));
    T_FEQ(unit_status_modifier_total(ally, WC3_STATUS_MOD_ATTACK_SPEED_PERCENT), -0.5f, 0.001f);
    T_FEQ(unit_effective_speed(ally), 150, 0.001f);
    ally->unit_state->attack1.cooldown = 1.5f;
    ally->unit_state->attack1.damagePoint = 0.3f;
    attack_melee_cooldown(ally);
    T_FEQ(ally->wait, (1.5f - 0.3f) / 0.5f, 0.001f);
    level.time = 2400; unit_updatestatuses(ally);
    T_EQ(G_UnitStatusLevel(ally, buff), 0);
    T_EQ(G_UnitStatusLevel(ally, FS_SLKKey("BT02")), 1);
    T_FEQ(unit_effective_speed(ally), 200, 0.001f);
    T_FEQ(unit_status_modifier_total(ally, WC3_STATUS_MOD_ATTACK_SPEED_PERCENT), 0, 0.001f);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

TEST(wc3_jungle, target_alias_grant_rank_is_exact_for_temporary_and_learned_siblings) {
    char const slk[] =
        "ID;PWXL;N;EBB;Y4;X9\n"
        "C;Y1;X1;K\"alias\"\nC;X2;K\"code\"\nC;X3;K\"levels\"\nC;X4;K\"targs3\"\n"
        "C;X5;K\"Rng3\"\nC;X6;K\"Dur3\"\nC;X7;K\"HeroDur3\"\nC;X8;K\"DataB3\"\nC;X9;K\"BuffID3\"\n"
        "C;Y2;X1;K\"AP01\"\nC;X2;K\"Aslo\"\nC;X3;K3\nC;X4;K\"ground,air,friend\"\n"
        "C;X5;K700\nC;X6;K.95\nC;X7;K.95\nC;X8;K3.6\nC;X9;K\"BP01\"\n"
        "C;Y3;X1;K\"AP02\"\nC;X2;K\"Aslo\"\nC;X3;K3\n"
        "C;Y4;X1;K\"AP03\"\nC;X2;K\"Aslo\"\nC;X3;K3\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world(); level.time = 1000;
    edict_t *caster = target_alias_unit(0, 0), *ally = target_alias_unit(0, 200);
    uint32_t grant = FS_SLKKey("AP01"), learned = FS_SLKKey("AP02"), absent = FS_SLKKey("AP03");
    uint32_t buff = FS_SLKKey("BP01");
    T_ASSERT(G_ActorAddSkill(caster, grant));
    T_EQ(G_UnitSetAbilityLevel(caster, grant, 3), 3);
    T_EQ(S_SpellLevel(caster, grant), 3);
    T_ASSERT(unit_issuetargetorder(caster, "slow", ally));
    T_ASSERT(G_ActorRemoveSkill(caster, grant));
    T_EQ(S_SpellLevel(caster, grant), 1);
    caster->unit_state->ranks[0] = MAKE(heroability_t, .code = learned, .level = 2);
    T_EQ(S_SpellLevel(caster, learned), 2);
    T_EQ(S_SpellLevel(caster, absent), 1);
    T_ASSERT(G_ActorAddSkill(caster, grant));
    T_EQ(G_UnitSetAbilityLevel(caster, grant, 3), 3);
    T_EQ(S_SpellLevel(caster, learned), 2);
    T_EQ(S_SpellLevel(caster, grant), 3);
    T_EQ(S_SpellLevel(caster, absent), 1);
    level.time = 1900; unit_updatestatuses(ally);
    T_EQ(G_UnitStatusLevel(ally, buff), 3);
    T_FEQ(unit_status_modifier_total(ally, WC3_STATUS_MOD_ATTACK_SPEED_PERCENT), -3.6f, 0.001f);
    ally->unit_state->attack1.cooldown = 1.5f;
    ally->unit_state->attack1.damagePoint = 0.3f;
    attack_melee_cooldown(ally);
    T_FEQ(ally->wait, (1.5f - 0.3f) / 0.1f, 0.001f);
    level.time = 2000; unit_updatestatuses(ally);
    T_EQ(G_UnitStatusLevel(ally, buff), 0);
    T_FEQ(unit_status_modifier_total(ally, WC3_STATUS_MOD_ATTACK_SPEED_PERCENT), 0, 0.001f);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

TEST(wc3_jungle, target_alias_removed_static_entry_does_not_shadow_dynamic_cast) {
    slkTestData_t *rows = parse_slk_string(target_alias_rows), *old = G_SetSLKRows("AbilityData", rows);
    UnitAbilities_t native = { .abilList = "Aslo" };
    reset_entities(); setup_test_world(); level.time = 1000;
    edict_t *caster = target_alias_unit(0, 0), *ally = target_alias_unit(0, 100);
    caster->data.UnitAbilities = &native;
    T_ASSERT(G_ActorRemoveSkill(caster, FS_SLKKey("Aslo")));
    T_ASSERT(!G_ActorHasSkill(caster, "Aslo"));
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("AS01")));
    T_ASSERT(unit_issuetargetorder(caster, "slow", ally));
    T_EQ(G_UnitStatusLevel(ally, FS_SLKKey("BS01")), 1);
    T_EQ(G_UnitStatusLevel(ally, FS_SLKKey("Bslo")), 0);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

TEST(wc3_jungle, target_alias_neutral_filter_is_not_explicit_friend_permission) {
    slkTestData_t *rows = parse_slk_string(target_alias_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world(); level.time = 1000;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeNeutral;
    G_SetPlayerAlliance(&game.clients[0].ps, &game.clients[1].ps, ALLIANCE_PASSIVE, true);
    edict_t *caster = target_alias_unit(0, 0), *ally = target_alias_unit(1, 100);
    T_ASSERT(!S_SpellIsEnemy(caster, ally));
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("Acri")));
    T_ASSERT(!unit_issuetargetorder(caster, "cripple", ally));
    T_EQ(G_UnitStatusLevel(ally, FS_SLKKey("Bcri")), 0);
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("AS01")));
    T_ASSERT(unit_issuetargetorder(caster, "slow", ally));
    T_EQ(G_UnitStatusLevel(ally, FS_SLKKey("BS01")), 1);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

TEST(wc3_jungle, target_alias_full_status_capacity_refuses_cost_but_refreshes) {
    slkTestData_t *rows = parse_slk_string(target_alias_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world(); level.time = 1000;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    edict_t *caster = target_alias_unit(0, 0), *enemy = target_alias_unit(1, 125);
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("Aslo")));
    T_ASSERT(G_ActorAddSkill(caster, FS_SLKKey("Acri")));
    FOR_LOOP(i, MAX_UNIT_STATUSES) {
        char label[16];
        snprintf(label, sizeof(label), "Z%03u", (unsigned)i);
        T_ASSERT(unit_addstatus(enemy, label, 1));
    }
    T_ASSERT(!unit_issuetargetorder(caster, "cripple", enemy));
    T_ASSERT(!unit_issuetargetorder(caster, "slow", enemy));
    T_FEQ(caster->mana.value, 200, 0.001f);
    unit_removestatus(enemy, unit_findstatus(enemy, FS_SLKKey("Z000")), STATUS_REMOVE_SCRIPT);
    T_ASSERT(unit_issuetargetorder(caster, "slow", enemy));
    level.time = 2000; unit_updatestatuses(enemy);
    T_ASSERT(unit_issuetargetorder(caster, "slow", enemy));
    T_FEQ(caster->mana.value, 100, 0.001f);
    level.time = 10500; unit_updatestatuses(enemy);
    T_EQ(G_UnitStatusLevel(enemy, FS_SLKKey("Bslo")), 1);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

/* Some unit rows default to a base ability but grant its concrete variant.
 * Fixtures deliberately give the variant a different cost and duration. */
static const char spawn_default_rows[] =
    "ID;PWXL;N;EBB;Y6;X10\n"
    "C;Y1;X1;K\"alias\"\nC;X2;K\"code\"\nC;X3;K\"targs1\"\nC;X4;K\"Rng1\"\n"
    "C;X5;K\"Dur1\"\nC;X6;K\"HeroDur1\"\nC;X7;K\"BuffID1\"\nC;X8;K\"levels\"\n"
    "C;X9;K\"Cost1\"\nC;X10;K\"DataA1\"\n"
    "C;Y2;X1;K\"Aslo\"\nC;X2;K\"Aslo\"\nC;X3;K\"ground,enemy\"\nC;X4;K600\n"
    "C;X5;K9\nC;X6;K9\nC;X7;K\"Bslo\"\nC;X8;K1\nC;X9;K50\nC;X10;K0.2\n"
    "C;Y3;X1;K\"ACsw\"\nC;X2;K\"Aslo\"\nC;X3;K\"ground,enemy\"\nC;X4;K500\n"
    "C;X5;K5.25\nC;X6;K5.25\nC;X7;K\"Bslo\"\nC;X8;K1\nC;X9;K37\nC;X10;K0.33\n"
    "C;Y4;X1;K\"AS02\"\nC;X2;K\"Aslo\"\n"
    "C;Y5;X1;K\"ACff\"\nC;X2;K\"Afae\"\n"
    "C;Y6;X1;K\"AC01\"\nC;X2;K\"Acri\"\nE\n";

static edict_t *spawn_autocast_fixture(UnitAbilities_t const *row) {
    /* Spawn derives the target mask from the unit row, including for self-casts. */
    static UnitData_t const ground = { .targetType = "ground" };
    edict_t *caster = target_alias_unit(PLAYER_NEUTRAL_AGGRESSIVE, 0);
    caster->data.UnitData = &ground;
    caster->data.UnitAbilities = row;
    SP_SpawnUnit(caster);
    caster->mana.value = caster->mana.max_value = 200;
    caster->health.value = caster->health.max_value = 300;
    return caster;
}

TEST(wc3_ability_dispatch, spawn_default_uses_unique_owned_variant_and_its_cost) {
    UnitAbilities_t row = { .abilList = "ACsw", .defaultActiveAbility = FS_SLKKey("Aslo") };
    slkTestData_t *rows = parse_slk_string(spawn_default_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world(); level.time = 1000;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    edict_t *caster = spawn_autocast_fixture(&row);
    edict_t *target = target_alias_unit(0, 100);
    edict_t *ally = target_alias_unit(PLAYER_NEUTRAL_AGGRESSIVE, 80);
    T_ASSERT(S_SpellIsEnemy(caster, target));
    T_ASSERT(S_SpellIsFriend(caster, ally));
    uint32_t const raw = FS_SLKKey("ACsw");
    T_EQ(G_UnitAbilityLevel(caster, row.defaultActiveAbility), 0);
    T_ASSERT(!G_SetUnitAutocast(caster, row.defaultActiveAbility, true));
    T_ASSERT(G_UnitAutocastIsOn(caster, raw));
    T_ASSERT(caster->aiflags & AI_AUTOCAST_ACTIVE);
    T_ASSERT(G_TryUnitAutocast(caster));
    T_FEQ(caster->mana.value, 163, 0.001f);
    T_EQ(G_UnitStatusLevel(ally, FS_SLKKey("Bslo")), 0);
    heroabilitystatus_t *slot = unit_findstatus(target, FS_SLKKey("Bslo"));
    T_ASSERT(slot != NULL);
    if (slot) {
        T_EQ(slot->source_ability, raw);
        T_EQ(slot->duration_ms, 5250);
        T_FEQ(S_HumanMoveFactor(target), 0.67f, 0.001f);
    }
    T_ASSERT(G_ActorRemoveSkill(caster, raw));
    T_ASSERT(!G_UnitAutocastIsOn(caster, raw));
    T_ASSERT(!G_TryUnitAutocast(caster));
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

TEST(wc3_ability_dispatch, spawn_default_exact_wins_and_no_implicit_sibling) {
    uint32_t const base = FS_SLKKey("Aslo"), raw = FS_SLKKey("ACsw");
    UnitAbilities_t rows_data[] = {
        { .abilList = "ACsw,Aslo", .defaultActiveAbility = base },
        { .abilList = "ACsw,AS02", .defaultActiveAbility = raw },
        { .abilList = "ACsw,AS02", .defaultActiveAbility = base },
        { .abilList = "AS02,ACsw", .defaultActiveAbility = base },
        { .abilList = "ACsw", .defaultActiveAbility = FS_SLKKey("AS02") },
        { .abilList = "ACsw", .defaultActiveAbility = FS_SLKKey("Afae") },
        { .abilList = "ACsw" }, { .abilList = "ACsw", .defaultActiveAbility = '_' },
        { .abilList = "AC01", .defaultActiveAbility = FS_SLKKey("Acri") },
        { .defaultActiveAbility = base }
    };
    slkTestData_t *rows = parse_slk_string(spawn_default_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    T_ASSERT(G_UnitAutocastIsOn(spawn_autocast_fixture(rows_data), base));
    T_ASSERT(G_UnitAutocastIsOn(spawn_autocast_fixture(rows_data + 1), raw));
    for (unsigned i = 2; i < sizeof(rows_data) / sizeof(rows_data[0]); ++i) {
        edict_t *caster = spawn_autocast_fixture(rows_data + i);
        T_EQ(caster->unit_state->autocast, 0);
        T_ASSERT(!(caster->aiflags & AI_AUTOCAST_ACTIVE));
    }
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

TEST(wc3_ability_dispatch, spawn_default_skips_removed_entry_and_unrelated_ability) {
    UnitAbilities_t row = { .abilList = "ACff,ACsw", .defaultActiveAbility = FS_SLKKey("Aslo") };
    slkTestData_t *rows = parse_slk_string(spawn_default_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world();
    edict_t *caster = spawn_autocast_fixture(&row);
    T_ASSERT(G_UnitAutocastIsOn(caster, FS_SLKKey("ACsw")));
    T_ASSERT(G_ActorRemoveSkill(caster, FS_SLKKey("ACsw")));
    SP_SpawnUnit(caster);
    T_EQ(caster->unit_state->autocast, 0);
    T_ASSERT(!(caster->aiflags & AI_AUTOCAST_ACTIVE));
    row.defaultActiveAbility = FS_SLKKey("Afae");
    SP_SpawnUnit(caster);
    T_ASSERT(G_UnitAutocastIsOn(caster, FS_SLKKey("ACff")));
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

/* The concrete autocast row shares a non-modal base with manual Frost Armor. */
static char const frost_armor_rows[] =
    "ID;PWXL;N;EBB;Y4;X12\n"
    "C;Y1;X1;K\"alias\"\nC;X2;K\"code\"\nC;X3;K\"targs1\"\nC;X4;K\"Rng1\"\n"
    "C;X5;K\"Dur1\"\nC;X6;K\"HeroDur1\"\nC;X7;K\"BuffID1\"\nC;X8;K\"levels\"\n"
    "C;X9;K\"Cost1\"\nC;X10;K\"DataA1\"\nC;X11;K\"DataB1\"\nC;X12;K\"Cool1\"\n"
    "C;Y2;X1;K\"AUfu\"\nC;X2;K\"AUfu\"\nC;X3;K\"ground,friend\"\nC;X4;K600\n"
    "C;X7;K\"BUfa\"\nC;X8;K1\nC;X9;K30\nC;X10;K20\nC;X11;K6\n"
    "C;Y3;X1;K\"ACf2\"\nC;X2;K\"AUfu\"\nC;X3;K\"air,ground,friend,self,neutral\"\nC;X4;K800\n"
    "C;X5;K5\nC;X6;K5\nC;X7;K\"BUfa,Bfro\"\nC;X8;K1\n"
    "C;X9;K40\nC;X10;K45\nC;X11;K3\nC;X12;K5\n"
    "C;Y4;X1;K\"AF91\"\nC;X2;K\"ACf2\"\nC;X3;K\"ground,friend,notself\"\nC;X4;K240\n"
    "C;X5;K2\nC;X6;K2\nC;X7;K\"BF91\"\nC;X8;K1\n"
    "C;X9;K17\nC;X10;K19\nC;X11;K7\nE\n";

TEST(wc3_ability_dispatch, frost_armor_default_cast_keeps_concrete_status_and_cooldown) {
    uint32_t const raw = FS_SLKKey("ACf2"), buff = FS_SLKKey("BUfa"), base = FS_SLKKey("AUfu");
    UnitAbilities_t row = { .abilList = "ACf2", .defaultActiveAbility = raw };
    slkTestData_t *rows = parse_slk_string(frost_armor_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world(); level.time = 1000;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    edict_t *caster = spawn_autocast_fixture(&row);
    edict_t *enemy = target_alias_unit(0, 50);
    float const armor = G_UnitArmorValue(caster);
    T_EQ(G_AbilityCode(raw), base);
    T_ASSERT(S_SpellAllowsTarget(raw, caster, caster));
    T_ASSERT(S_AbilityItem(raw).ability == FindAbilityByClassname("ACf2"));
    T_ASSERT(G_UnitAutocastIsOn(caster, raw));
    T_ASSERT(caster->aiflags & AI_AUTOCAST_ACTIVE);
    T_ASSERT(G_TryUnitAutocast(caster)); /* Only the caster is eligible. */
    T_EQ(G_UnitStatusLevel(enemy, buff), 0);
    heroabilitystatus_t *slot = unit_findstatus(caster, buff);
    T_NOT_NULL(slot);
    if (slot) {
        T_EQ(slot->source_ability, raw);
        T_EQ(slot->duration_ms, 45000);
    }
    T_FEQ(G_UnitArmorValue(caster) - armor, 3, 0.001f);
    T_FEQ(caster->mana.value, 160, 0.001f);
    edict_t *ally = target_alias_unit(PLAYER_NEUTRAL_AGGRESSIVE, 700);
    level.time = 5999;
    T_ASSERT(!G_TryUnitAutocast(caster));
    level.time = 6000;
    T_ASSERT(G_TryUnitAutocast(caster));
    T_EQ(G_UnitStatusLevel(ally, buff), 1);
    T_FEQ(caster->mana.value, 120, 0.001f);
    T_ASSERT(G_SetUnitAutocast(caster, raw, false));
    T_ASSERT(!G_UnitAutocastIsOn(caster, raw));
    T_EQ(G_UnitStatusLevel(caster, buff), 1);
    enemy->unit_state->attack1.type = ATK_NORMAL;
    enemy->unit_state->attack1.weapon = WPN_NORMAL;
    S_ResolveAttackHit(enemy, caster, 10);
    slot = unit_findstatus(enemy, FS_SLKKey("Bfro"));
    T_NOT_NULL(slot);
    if (slot) T_EQ(slot->duration_ms, 5000);
    T_ASSERT(G_ActorAddSkill(caster, base));
    T_ASSERT(!G_SetUnitAutocast(caster, base, true));
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

TEST(wc3_ability_dispatch, frost_armor_alias_skips_ineligible_targets_but_allows_manual_refresh) {
    uint32_t const raw = FS_SLKKey("AF91"), buff = FS_SLKKey("BF91");
    UnitAbilities_t row = { .abilList = "AF91", .defaultActiveAbility = raw };
    slkTestData_t *rows = parse_slk_string(frost_armor_rows), *old = G_SetSLKRows("AbilityData", rows);
    reset_entities(); setup_test_world(); level.time = 1000;
    edict_t *caster = spawn_autocast_fixture(&row);
    edict_t *full = target_alias_unit(PLAYER_NEUTRAL_AGGRESSIVE, 50);
    edict_t *far = target_alias_unit(PLAYER_NEUTRAL_AGGRESSIVE, 241);
    edict_t *ally = target_alias_unit(PLAYER_NEUTRAL_AGGRESSIVE, 150);
    FOR_LOOP(i, MAX_UNIT_STATUSES) {
        char label[16];
        snprintf(label, sizeof(label), "F%03u", (unsigned)i);
        T_ASSERT(unit_addstatus(full, label, 1));
    }
    T_ASSERT(G_UnitAutocastIsOn(caster, raw));
    T_ASSERT(!S_SpellAllowsTarget(raw, caster, caster));
    T_ASSERT(!S_CastUnitTargetSpell(caster, raw, full));
    T_ASSERT(G_TryUnitAutocast(caster));
    T_EQ(G_UnitStatusLevel(caster, buff), 0);
    T_EQ(G_UnitStatusLevel(full, buff), 0);
    heroabilitystatus_t *slot = unit_findstatus(ally, buff);
    T_NOT_NULL(slot);
    if (slot) {
        T_EQ(slot->source_ability, raw);
        T_EQ(slot->duration_ms, 19000);
    }
    T_FEQ(unit_status_modifier_total(ally, WC3_STATUS_MOD_ARMOR_FLAT), 7, 0.001f);
    level.time = 2000;
    T_ASSERT(!G_TryUnitAutocast(caster));
    T_EQ(G_UnitStatusLevel(far, buff), 0);
    T_FEQ(caster->mana.value, 183, 0.001f);
    T_ASSERT(S_CastUnitTargetSpell(caster, raw, ally));
    T_FEQ(caster->mana.value, 166, 0.001f);
    T_FEQ(unit_status_modifier_total(ally, WC3_STATUS_MOD_ARMOR_FLAT), 7, 0.001f);
    T_ASSERT(G_ActorRemoveSkill(caster, raw));
    T_ASSERT(!G_UnitAutocastIsOn(caster, raw));
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}
#endif
