#include "s_skills.h"

#define BZ_BSPL MAKEFOURCC('B', 's', 'p', 'l') // rawcode; Spirit Link buff
#define SPL_MAX_CANDS 64 // units; static scratch capacity for DataB nearest selection
#define SPL_CAST_ZAP_MS 300u // milliseconds; short authored Spirit Link cast lightning flash

/* Bounded nearest-N insertion over the full eligible population. Only
 * strictly-closer candidates displace the retained farthest, so equal
 * distances keep edict order (deterministic tie-break). */
static uint32_t spirit_link_nearest_insert(edict_t * *cands, float *dists, uint32_t n, uint32_t maxn, edict_t *target, float dist) {
	/* Android zlib defines far as a legacy memory-model macro. */
	uint32_t farthest = 0;
	if (!maxn) return 0;
	FOR_LOOP(i, n) if (dists[i] > dists[farthest]) farthest = i;
	if (n < maxn) { cands[n] = target; dists[n] = dist; return n + 1; }
	if (dist < dists[farthest]) { cands[farthest] = target; dists[farthest] = dist; }
	return n;
}

/* Apply Bspl to up to DataB nearest valid units in Area of the click target.
 * The click target is kept first when valid; remaining slots go to the
 * nearest others. Equal distances keep edict order. */
static void spirit_link_execute(edict_t *caster, spellTarget_t st, abilityitem_t const *spell, bool powerup) {
	uint32_t level, maxn, n = 0, j, rest, restmax;
	bool clicked;
	float area, dur, dist;
	cstring_t buffstr;
	edict_t *cands[SPL_MAX_CANDS];
	float dists[SPL_MAX_CANDS];
	if (!caster || !st.entity || !spell) return;
	level = powerup ? 1 : S_SpellLevel(caster, spell->code);
	area = S_SpellNumber(spell->code, ABILITY_NUMBER_AREA, level);
	maxn = (uint32_t)S_SpellData(spell->code, level, 2);
	dur = S_SpellHeroDuration(spell->code, level, st.entity);
	buffstr = S_SpellBuffId(spell->code, level);
	if (!buffstr || strlen(buffstr) < 4) buffstr = "Bspl";
	if (!maxn) return;
	if (maxn > SPL_MAX_CANDS) {
		fprintf(stderr, "spirit_link: DataB %u exceeds scratch %d; clamping\n", (unsigned)maxn, SPL_MAX_CANDS);
		maxn = SPL_MAX_CANDS;
	}
	clicked = S_SpellIsAliveTarget(st.entity) && S_SpellAllowsTarget(spell->code, caster, st.entity);
	if (clicked) { cands[0] = st.entity; dists[0] = 0.0f; n = 1; }
	restmax = clicked ? maxn - 1 : maxn;
	FILTER_EDICTS(target, target != st.entity && S_SpellIsAliveTarget(target) && S_SpellAllowsTarget(spell->code, caster, target) &&
	              (dist = Vector2_distance(&target->s.origin2, &st.entity->s.origin2)) <= area) {
		rest = spirit_link_nearest_insert(cands + (clicked ? 1 : 0), dists + (clicked ? 1 : 0),
		                                  n - (clicked ? 1 : 0), restmax, target, dist);
		n = rest + (clicked ? 1 : 0);
	}
	FOR_LOOP(i, n) for (j = i + 1; j < n; j++)
		if (dists[j] < dists[i]) {
			float td = dists[i]; edict_t *te = cands[i];
			dists[i] = dists[j]; cands[i] = cands[j]; dists[j] = td; cands[j] = te;
		}
	if (n > maxn) n = maxn;
	if (!powerup) {
		/* Aspl authors both zap models and SPLK; show the point-target cast
		 * connection once, independent of how many units receive the buff. */
		(void)G_SpawnAbilityEffectTarget(spell->code, WC3_EFFECT_CASTER, 0, caster, NULL, true);
		(void)G_SpawnAbilityEffectTarget(spell->code, WC3_EFFECT_TARGET, 0, st.entity, NULL, true);
		(void)G_SpawnAbilityLightning(&(abilityLightningParams_t){
			.ability_id = spell->code, .index = 0, .source = caster,
			.target = st.entity, .duration_ms = SPL_CAST_ZAP_MS,
		});
	}
	FOR_LOOP(i, n) {
		heroabilitystatus_t *status = S_SpellApplyTimedStatusFromAbility(
			cands[i], spell->code, level, buffstr, dur);
		if (status) {
			status->data = spell->code;
			/* The ability's TargetArt is a one-shot zap. Bspl owns the
			 * persistent Spirit Link model and its authored chest socket. */
			unit_status_enabletargetart(cands[i], status, NULL);
		}
	}
}

BZ_SIMPLE_SPELL_PROC(AbilitySpiritLink) { spirit_link_execute(caster, st, spell, false); }

/* Aspp (Rune of Spirit Link) inherits the Spirit Link procedure through
 * AbilityData.code, but is an immediate power-up: its picker is the centre,
 * and its own authored fields determine target count, radius and duration. */
BZ_ABILITY_PROC(CAbilityItemSpiritLink) {
    edict_t *picker;
    spellTarget_t target;
    if (msg != A_ITEM_USE || !call || !call->item) return false;
    picker = ent && ent->inuse && ent->targtype != TARG_ITEM ? ent : NULL;
    if (!picker) {
        item_t const *rec = G_ItemState(call->source_item);
        picker = rec ? rec->carrier : NULL;
    }
    if (!picker || !S_SpellIsAliveTarget(picker) ||
        !G_AbilityLevel(call->item->code, 1)) return false;
    target = MAKE(spellTarget_t, .type = SPELL_TARGET_UNIT, .entity = picker);
    spirit_link_execute(picker, target, call->item, true);
    return true; /* Power-ups consume on touch, including empty eligible areas. */
}

static heroabilitystatus_t *spirit_link_slot(edict_t *unit) {
	if (!unit) return NULL;
	FOR_LOOP(i, unit->unit_state ? MAX_UNIT_STATUSES : 0)
		if (unit->unit_state->statuses[i].level && unit->unit_state->statuses[i].code == BZ_BSPL &&
		    (!unit->unit_state->statuses[i].timestamp || unit->unit_state->statuses[i].timestamp > G_Time()))
			return unit->unit_state->statuses + i;
	return NULL;
}

static void spirit_link_strip(edict_t *unit) {
	FOR_LOOP(i, unit->unit_state ? MAX_UNIT_STATUSES : 0)
		if (unit->unit_state->statuses[i].level && unit->unit_state->statuses[i].code == BZ_BSPL)
			unit_removestatus(unit, unit->unit_state->statuses + i, STATUS_REMOVE_SCRIPT);
}

/* Flat redirected share: never fatal — clamp to 1 HP and clear Bspl. */
static void spirit_link_apply_share(edict_t *unit, float amount) {
	if (!unit || amount <= 0 || M_IsDead(unit)) return;
	if (unit->health.value <= (float)amount) {
		G_SetHealth(unit, 1); spirit_link_strip(unit); return;
	}
	G_AddHealth(unit, -(float)amount);
}

/* Split DataA of post-mitigation damage across living allied Bspl holders; return primary take.
 * The 64-entry scratch cannot truncate real groups: selection above caps each
 * cast at authored DataB targets, far below this bound. */
float S_SpiritLinkRedirect(edict_t *target, edict_t *attacker, float damage) {
	static bool redirecting;
	heroabilitystatus_t *slot;
	uint32_t code, level, n = 0;
	float ratio;
	float shared, kept, portion;
	static edict_t *linked[MAX_ENTITIES];
	(void)attacker;
	if (redirecting || !target || damage <= 0) return damage;
	slot = spirit_link_slot(target);
	if (!slot) return damage;
	code = slot->data ? slot->data : MAKEFOURCC('A', 's', 'p', 'l');
	level = slot->level ? slot->level : 1;
	ratio = S_SpellData(code, level, 1);
	if (ratio <= 0.0f) return damage;
	if (ratio > 1.0f) ratio = 1.0f;
	FILTER_EDICTS(other, S_SpellIsAliveTarget(other) && spirit_link_slot(other) &&
	              S_SpellIsFriend(target, other)) {
		if (n >= MAX_ENTITIES) continue;
		linked[n++] = other;
	}
	if (n < 1) return damage;
	shared = damage * ratio;
	if (damage == truncf(damage)) shared = truncf(shared);
	kept = damage - shared;
	portion = shared / (float)n;
	if (damage == truncf(damage)) portion = truncf(portion);
	redirecting = true;
	FOR_LOOP(i, n)
		if (linked[i] != target) spirit_link_apply_share(linked[i], portion);
	redirecting = false;
	return kept + portion;
}
