#ifdef BZ_TESTS
#include "test.h"
#include "../skills/s_skills.h"

#define BZ_APRG MAKEFOURCC('A', 'p', 'r', 'g') // rawcode; classic Purge
#define BZ_APG2 MAKEFOURCC('A', 'p', 'g', '2') // rawcode; TFT melee Purge with pause
#define BZ_AILP MAKEFOURCC('A', 'I', 'l', 'p') // rawcode; Item Purge alias
#define BZ_BPRG MAKEFOURCC('B', 'p', 'r', 'g') // rawcode; Purge slow/pause buff
#define BZ_AUAN MAKEFOURCC('A', 'U', 'a', 'n') // rawcode; Animate Dead

edict_t *alloc_test_unit(uint32_t class_id, float x, float y);
void reset_entities(void);
void setup_test_world(void);
void unit_stand(edict_t *self);
slkTestData_t *parse_slk_string(char const *text);
void free_slk_rows(slkTestData_t *rows);

static int purge_test_model_index(cstring_t path) {
	return path && strstr(path, "anim_oneshot.mdx") ? 91 : 0;
}

/* Non-stock DataA/DataC/DataD/DataE/Dur so tests cannot pass on hardcoded retail constants. */
#define PURGE_APG2_SLK \
	"ID;PWXL;N;EBB;Y3;X14\n" \
	"C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n" \
	"C;Y1;X4;K\"targs\"\nC;Y1;X5;K\"Cost1\"\nC;Y1;X6;K\"Cool1\"\n" \
	"C;Y1;X7;K\"Rng1\"\nC;Y1;X8;K\"Dur1\"\nC;Y1;X9;K\"HeroDur1\"\n" \
	"C;Y1;X10;K\"BuffID1\"\nC;Y1;X11;K\"DataA1\"\nC;Y1;X12;K\"DataC1\"\n" \
	"C;Y1;X13;K\"DataD1\"\nC;Y1;X14;K\"DataE1\"\n" \
	"C;Y2;X1;K\"Apg2\"\nC;Y2;X2;K\"Aprg\"\nC;Y2;X3;K\"1\"\n" \
	"C;Y2;X4;K\"air,ground,ward,vuln,invu,tree,friend,enemy\"\nC;Y2;X5;K\"75\"\nC;Y2;X6;K\"0\"\n" \
	"C;Y2;X7;K\"700\"\nC;Y2;X8;K\"12\"\nC;Y2;X9;K\"4\"\n" \
	"C;Y2;X10;K\"Bprg\"\nC;Y2;X11;K\"0.5\"\nC;Y2;X12;K\"180\"\n" \
	"C;Y2;X13;K\"2\"\nC;Y2;X14;K\"1\"\n" \
	"C;Y3;X1;K\"Aprg\"\nC;Y3;X2;K\"Aprg\"\nC;Y3;X3;K\"1\"\n" \
	"C;Y3;X4;K\"air,ground,ward,vuln,invu,tree\"\nC;Y3;X5;K\"75\"\nC;Y3;X6;K\"0\"\n" \
	"C;Y3;X7;K\"700\"\nC;Y3;X8;K\"12\"\nC;Y3;X9;K\"4\"\n" \
	"C;Y3;X10;K\"Bprg\"\nC;Y3;X11;K\"0.5\"\nC;Y3;X12;K\"180\"\n" \
	"C;Y3;X13;K\"0\"\nC;Y3;X14;K\"0\"\nE\n"

typedef struct {
	slkTestData_t *rows, *old;
	edict_t *caster, *enemy;
} purgeFix_t;

static purgeFix_t purge_setup(cstring_t slk, uint32_t code) {
	purgeFix_t fix;
	reset_entities(); setup_test_world(); level.time = 1000;
	((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
	((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
	memset(level.alliances, 0, sizeof(level.alliances));
	fix.rows = parse_slk_string(slk); fix.old = G_SetSLKRows("AbilityData", fix.rows);
	fix.caster = alloc_test_unit(MAKEFOURCC('o','s','h','m'), 0, 0);
	fix.enemy = alloc_test_unit(MAKEFOURCC('o','g','r','u'), 96, 0);
	fix.caster->s.player = 0; fix.enemy->s.player = 1;
	fix.caster->svflags |= SVF_MONSTER; fix.enemy->svflags |= SVF_MONSTER;
	fix.caster->targtype = fix.enemy->targtype = TARG_GROUND;
	fix.caster->unit_state->ranks[0] = MAKE(heroability_t, .code = code, .level = 1);
	fix.caster->mana.value = fix.caster->mana.max_value = 200;
	fix.enemy->health.value = fix.enemy->health.max_value = 500;
	fix.enemy->stand = unit_stand; unit_stand(fix.enemy);
	return fix;
}

static void purge_done(purgeFix_t fix) { G_SetSLKRows("AbilityData", fix.old); free_slk_rows(fix.rows); }

static void fill_area_status_slots(edict_t *unit, uint32_t count, bool protected) {
    FOR_LOOP(i, count) {
        char buff[5] = { 'B', 'q', '0', '0', 0 };
        heroabilitystatus_t *slot;
        buff[2] = (char)('0' + i / 10);
        buff[3] = (char)('0' + i % 10);
        slot = unit_applystatus(unit, &(status_application_t){ .buff = buff, .level = 1, .duration = 30.0f });
        T_NOT_NULL(slot);
        if (protected) slot->buff_flags = WC3_STATUS_BUFF_UNDISPELLABLE;
    }
}

/* Purge dispels before applying its slow. A full target of protected buffs
 * must not lose one just to make room for Bprg. */
TEST(wc3_spell, purge_full_protected_target_preserves_statuses) {
    purgeFix_t fix = purge_setup(PURGE_APG2_SLK, BZ_APG2);
    fill_area_status_slots(fix.enemy, MAX_UNIT_STATUSES, true);
    T_EQ(unit_status_checkapplication(fix.enemy, &(status_application_t){
        .buff = "Bprg", .level = 1 }), WC3_STATUS_APPLY_FULL);
    T_ASSERT(S_CastUnitTargetSpell(fix.caster, BZ_APG2, fix.enemy));
    T_EQ(G_UnitStatusLevel(fix.enemy, BZ_BPRG), 0);
    FOR_LOOP(i, MAX_UNIT_STATUSES) {
        T_EQ(fix.enemy->unit_state->statuses[i].level, 1);
        T_ASSERT(fix.enemy->unit_state->statuses[i].buff_flags & WC3_STATUS_BUFF_UNDISPELLABLE);
    }
    purge_done(fix);
}

/* When a dispellable status frees space, the Purge slow may use it. */
TEST(wc3_spell, purge_reuses_slot_freed_by_dispel) {
    purgeFix_t fix = purge_setup(PURGE_APG2_SLK, BZ_APG2);
    fill_area_status_slots(fix.enemy, MAX_UNIT_STATUSES, true);
    fix.enemy->unit_state->statuses[0].buff_flags = WC3_STATUS_BUFF_NEGATIVE | WC3_STATUS_BUFF_MAGICAL;
    T_ASSERT(S_CastUnitTargetSpell(fix.caster, BZ_APG2, fix.enemy));
    T_EQ(G_UnitStatusLevel(fix.enemy, BZ_BPRG), 1);
    FOR_LOOP(i, MAX_UNIT_STATUSES) T_ASSERT(fix.enemy->unit_state->statuses[i].level);
    purge_done(fix);
}

/* Friendly Purge still dispels, but does not install the hostile movement status. */
TEST(wc3_spell, purge_friendly_dispels_without_slowing) {
    purgeFix_t fix = purge_setup(PURGE_APG2_SLK, BZ_APG2);
    heroabilitystatus_t *status = unit_applystatus(fix.enemy, &(status_application_t){
        .buff = "Bfr1", .level = 1, .duration = 30.0f,
        .buff_flags = WC3_STATUS_BUFF_NEGATIVE | WC3_STATUS_BUFF_MAGICAL
    });
    edict_t *wp;
    T_NOT_NULL(status);
    fix.enemy->s.player = fix.caster->s.player;
    T_ASSERT(S_CastUnitTargetSpell(fix.caster, BZ_APG2, fix.enemy));
    T_EQ(G_UnitStatusLevel(fix.enemy, MAKEFOURCC('B','f','r','1')), 0);
    T_EQ(G_UnitStatusLevel(fix.enemy, BZ_BPRG), 0);
    T_FEQ(S_PurgeMoveReduction(fix.enemy), 0.0f, 0.001f);
    wp = Waypoint_add(&(vec2_t){200, 0});
    order_move(fix.enemy, wp);
    T_ASSERT(fix.enemy->goalentity == wp);
    purge_done(fix);
}

TEST(wc3_spell, purge_aliases_share_procedure) {
	T_EQ(S_AbilityItem(BZ_APRG).ability->proc, CAbilityPurge);
	T_EQ(S_AbilityItem(BZ_APG2).ability->proc, CAbilityPurge);
	T_EQ(S_AbilityItem(BZ_AILP).ability->proc, CAbilityPurge);
}

TEST(wc3_spell, purge_renders_authored_slow_target_art) {
	const char buff_slk[] =
		"ID;PWXL;N;EBB;Y2;X4\n"
		"C;Y1;X1;K\"\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"TargetArt\"\n"
		"C;Y2;X1;K\"Bprg\"\nC;Y2;X2;K\"Bprg\"\n"
		"C;Y2;X3;K\"TestUI\\\\Models\\\\anim_oneshot.mdx\"\nE\n";
	slkTestData_t *buff_rows = parse_slk_string(buff_slk), *old_buff = G_SetSLKRows("AbilityBuffData", buff_rows);
	purgeFix_t fix = purge_setup(PURGE_APG2_SLK, BZ_APG2);
	int (*old_model_index)(cstring_t) = game_test_media.ModelIndex;
	game_test_media.ModelIndex = purge_test_model_index;
	int const buff_model = G_RegisterModel(G_AbilityEffectArt(BZ_BPRG, WC3_EFFECT_TARGET, 0));
	bool buff_seen = false;

	T_ASSERT(buff_model > 0);
	T_ASSERT(S_CastUnitTargetSpell(fix.caster, BZ_APG2, fix.enemy));
	FILTER_EDICTS(effect, effect->goalentity == fix.enemy && effect->damage == fix.enemy->spawn_time) {
		if (effect->s.model == buff_model && effect->status_effect_code == BZ_BPRG) buff_seen = true;
	}
	T_ASSERT(buff_seen);
	game_test_media.ModelIndex = old_model_index;
	purge_done(fix);
	G_SetSLKRows("AbilityBuffData", old_buff);
	free_slk_rows(buff_rows);
}

/* Aprg with DataD=0 slows by authored DataA and does not immobilize. */
TEST(wc3_spell, purge_aprg_slows_by_authored_dataa_without_immobilize) {
	const char slk[] =
		"ID;PWXL;N;EBB;Y2;X12\n"
		"C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
		"C;Y1;X4;K\"targs\"\nC;Y1;X5;K\"Cost1\"\nC;Y1;X6;K\"Rng1\"\n"
		"C;Y1;X7;K\"Dur1\"\nC;Y1;X8;K\"HeroDur1\"\nC;Y1;X9;K\"BuffID1\"\n"
		"C;Y1;X10;K\"DataA1\"\nC;Y1;X11;K\"DataC1\"\nC;Y1;X12;K\"DataD1\"\n"
		"C;Y2;X1;K\"Aprg\"\nC;Y2;X2;K\"Aprg\"\nC;Y2;X3;K\"1\"\n"
		"C;Y2;X4;K\"air,ground,enemy\"\nC;Y2;X5;K\"75\"\nC;Y2;X6;K\"700\"\n"
		"C;Y2;X7;K\"12\"\nC;Y2;X8;K\"4\"\nC;Y2;X9;K\"Bprg\"\n"
		"C;Y2;X10;K\"0.5\"\nC;Y2;X11;K\"180\"\nC;Y2;X12;K\"0\"\nE\n";
	purgeFix_t fix = purge_setup(slk, BZ_APRG);
	edict_t *wp;

	T_ASSERT(S_CastUnitTargetSpell(fix.caster, BZ_APRG, fix.enemy));
	T_EQ(G_UnitStatusLevel(fix.enemy, BZ_BPRG), 1);
	T_FEQ(S_PurgeMoveReduction(fix.enemy), 0.5f, 0.001f);
	T_ASSERT(!S_PurgeIsImmobilized(fix.enemy));
	wp = Waypoint_add(&(vec2_t){200, 0});
	order_move(fix.enemy, wp);
	T_ASSERT(fix.enemy->goalentity == wp);
	purge_done(fix);
}

/* Apg2 DataD immobilizes ordinary units; after pause, DataA slow remains until Dur. */
TEST(wc3_spell, purge_apg2_immobilizes_for_datad_then_slows) {
	purgeFix_t fix = purge_setup(PURGE_APG2_SLK, BZ_APG2);
	edict_t *wp;

	T_ASSERT(S_CastUnitTargetSpell(fix.caster, BZ_APG2, fix.enemy));
	T_EQ(G_UnitStatusLevel(fix.enemy, BZ_BPRG), 1);
	T_ASSERT(S_PurgeIsImmobilized(fix.enemy));
	T_FEQ(S_PurgeMoveReduction(fix.enemy), 1.0f, 0.001f);
	wp = Waypoint_add(&(vec2_t){200, 0});
	fix.enemy->goalentity = NULL;
	order_move(fix.enemy, wp);
	T_ASSERT(fix.enemy->goalentity != wp);

	level.time += 2000; /* DataD=2s pause ends; Bprg slow remains */
	T_ASSERT(!S_PurgeIsImmobilized(fix.enemy));
	T_EQ(G_UnitStatusLevel(fix.enemy, BZ_BPRG), 1);
	T_FEQ(S_PurgeMoveReduction(fix.enemy), 0.5f, 0.001f);
	order_move(fix.enemy, wp);
	T_ASSERT(fix.enemy->goalentity == wp);

	level.time += 12000; unit_updatestatuses(fix.enemy);
	T_EQ(G_UnitStatusLevel(fix.enemy, BZ_BPRG), 0);
	T_FEQ(S_PurgeMoveReduction(fix.enemy), 0.0f, 0.001f);
	purge_done(fix);
}

/* Heroes use DataE pause length, not DataD. */
TEST(wc3_spell, purge_apg2_hero_uses_datae_pause) {
	static UnitBalance_t hero_bal = { .strength = 1 };
	purgeFix_t fix = purge_setup(PURGE_APG2_SLK, BZ_APG2);
	edict_t *hero = alloc_test_unit(MAKEFOURCC('O','g','r','h'), 160, 0);
	edict_t *wp;

	hero->s.player = 1; hero->svflags |= SVF_MONSTER; hero->targtype = TARG_GROUND;
	hero->data.UnitBalance = &hero_bal;
	hero->health.value = hero->health.max_value = 500;
	hero->stand = unit_stand; unit_stand(hero);
	T_ASSERT(G_UnitIsHero(hero));

	T_ASSERT(S_CastUnitTargetSpell(fix.caster, BZ_APG2, hero));
	T_ASSERT(S_PurgeIsImmobilized(hero));
	wp = Waypoint_add(&(vec2_t){220, 0});
	order_move(hero, wp);
	T_ASSERT(hero->goalentity != wp);

	level.time += 1000; /* DataE=1s */
	T_ASSERT(!S_PurgeIsImmobilized(hero));
	T_FEQ(S_PurgeMoveReduction(hero), 0.5f, 0.001f);
	order_move(hero, wp);
	T_ASSERT(hero->goalentity == wp);
	purge_done(fix);
}

/* Apg2 still deals authored DataC to summoned units (owner set). */
TEST(wc3_spell, purge_apg2_damages_summoned_with_datac) {
	purgeFix_t fix = purge_setup(PURGE_APG2_SLK, BZ_APG2);
	edict_t *summon = alloc_test_unit(MAKEFOURCC('o','g','r','u'), 128, 0);
	summon->s.player = 1; summon->svflags |= SVF_MONSTER; summon->targtype = TARG_GROUND;
	summon->health.value = summon->health.max_value = 500;
	summon->owner = fix.caster;
	summon->stand = unit_stand; unit_stand(summon);
	T_ASSERT(S_CastUnitTargetSpell(fix.caster, BZ_APG2, summon));
	T_ASSERT(summon->health.value < 500);
	T_ASSERT(S_PurgeIsImmobilized(summon));
	purge_done(fix);
}

/* Purge may still apply its authored slow/pause, but its summoned-unit damage
 * does not destroy an Animated Dead unit. */
TEST(wc3_spell, purge_does_not_deal_summon_damage_to_animated_dead) {
	purgeFix_t fix = purge_setup(PURGE_APG2_SLK, BZ_APG2);
	edict_t *summon = alloc_test_unit(MAKEFOURCC('o','g','r','u'), 128, 0);
	summon->s.player = 1; summon->svflags |= SVF_MONSTER; summon->targtype = TARG_GROUND;
	summon->health.value = summon->health.max_value = 500;
	summon->owner = fix.caster; summon->summon_ability = BZ_AUAN;
	summon->stand = unit_stand; unit_stand(summon);
	T_ASSERT(S_SummonIsDispelImmune(summon));
	T_ASSERT(S_CastUnitTargetSpell(fix.caster, BZ_APG2, summon));
	T_FEQ(summon->health.value, 500, 0.001f);
	T_ASSERT(S_PurgeIsImmobilized(summon));
	purge_done(fix);
}

/* Zero DataA is a full stop after any pause window (fixture contract, not stock 5). */
TEST(wc3_spell, purge_apg2_zero_dataa_is_full_move_reduction_after_pause) {
	const char slk[] =
		"ID;PWXL;N;EBB;Y2;X14\n"
		"C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
		"C;Y1;X4;K\"targs\"\nC;Y1;X5;K\"Cost1\"\nC;Y1;X6;K\"Rng1\"\n"
		"C;Y1;X7;K\"Dur1\"\nC;Y1;X8;K\"HeroDur1\"\nC;Y1;X9;K\"BuffID1\"\n"
		"C;Y1;X10;K\"DataA1\"\nC;Y1;X11;K\"DataC1\"\n"
		"C;Y1;X12;K\"DataD1\"\nC;Y1;X13;K\"DataE1\"\nC;Y1;X14;K\"Cool1\"\n"
		"C;Y2;X1;K\"Apg2\"\nC;Y2;X2;K\"Aprg\"\nC;Y2;X3;K\"1\"\n"
		"C;Y2;X4;K\"air,ground,enemy\"\nC;Y2;X5;K\"75\"\nC;Y2;X6;K\"700\"\n"
		"C;Y2;X7;K\"12\"\nC;Y2;X8;K\"4\"\nC;Y2;X9;K\"Bprg\"\n"
		"C;Y2;X10;K\"0\"\nC;Y2;X11;K\"180\"\nC;Y2;X12;K\"1\"\n"
		"C;Y2;X13;K\"1\"\nC;Y2;X14;K\"0\"\nE\n";
	purgeFix_t fix = purge_setup(slk, BZ_APG2);
	T_ASSERT(S_CastUnitTargetSpell(fix.caster, BZ_APG2, fix.enemy));
	T_FEQ(S_PurgeMoveReduction(fix.enemy), 1.0f, 0.001f);
	level.time += 1000;
	T_ASSERT(!S_PurgeIsImmobilized(fix.enemy));
	T_FEQ(S_PurgeMoveReduction(fix.enemy), 1.0f, 0.001f);
	purge_done(fix);
}

/* After pause, DataA slow is full at t=0 then weaker later in Dur (non-stock 0.4, not 5). */
TEST(wc3_spell, purge_gradual_recovery_weakens_after_pause) {
	const char slk[] =
		"ID;PWXL;N;EBB;Y2;X14\n"
		"C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
		"C;Y1;X4;K\"targs\"\nC;Y1;X5;K\"Cost1\"\nC;Y1;X6;K\"Rng1\"\n"
		"C;Y1;X7;K\"Dur1\"\nC;Y1;X8;K\"HeroDur1\"\nC;Y1;X9;K\"BuffID1\"\n"
		"C;Y1;X10;K\"DataA1\"\nC;Y1;X11;K\"DataC1\"\n"
		"C;Y1;X12;K\"DataD1\"\nC;Y1;X13;K\"DataE1\"\nC;Y1;X14;K\"Cool1\"\n"
		"C;Y2;X1;K\"Apg2\"\nC;Y2;X2;K\"Aprg\"\nC;Y2;X3;K\"1\"\n"
		"C;Y2;X4;K\"air,ground,enemy\"\nC;Y2;X5;K\"75\"\nC;Y2;X6;K\"700\"\n"
		"C;Y2;X7;K\"10\"\nC;Y2;X8;K\"4\"\nC;Y2;X9;K\"Bprg\"\n"
		"C;Y2;X10;K\"0.4\"\nC;Y2;X11;K\"180\"\nC;Y2;X12;K\"2\"\n"
		"C;Y2;X13;K\"1\"\nC;Y2;X14;K\"0\"\nE\n";
	purgeFix_t fix = purge_setup(slk, BZ_APG2);
	float early, late;

	T_ASSERT(S_CastUnitTargetSpell(fix.caster, BZ_APG2, fix.enemy));
	T_ASSERT(S_PurgeIsImmobilized(fix.enemy));
	level.time += 2000; /* DataD pause ends; initial reduction = 1 - 0.4 = 0.6 */
	T_ASSERT(!S_PurgeIsImmobilized(fix.enemy));
	early = S_PurgeMoveReduction(fix.enemy);
	T_FEQ(early, 0.6f, 0.001f);

	level.time += 4000; /* halfway through remaining 8s slow window */
	late = S_PurgeMoveReduction(fix.enemy);
	T_ASSERT(late < early - 0.05f);
	T_ASSERT(late > 0.05f);
	purge_done(fix);
}

#endif
