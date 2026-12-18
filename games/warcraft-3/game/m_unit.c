#include "g_local.h"
#include "skills/s_skills.h"
#ifdef WC3_SC2API
#include "sc2api/sc2api_server.h"
#endif

//void unit_die(edict_t *self);
//void unit_decay2(edict_t *self);
void unit_decay1(edict_t *self);
void unit_begin_decay(edict_t *self);
void unit_decay_think(edict_t *self);
void unit_cooldown(edict_t *self);
void unit_stand(edict_t *self);
bool G_UnitIsHero(edict_t const *ent);

/* WC3 corpse lifetime: DecayTime (flesh, 2s) + BoneDecayTime (bone, 88s) = 90s
 * after the death animation, then the corpse is removed (MiscData.txt). */
#define UNIT_DEATH_TYPE_RAISE (1 << 0)
#define UNIT_DEATH_TYPE_DECAY (1 << 1)

void ai_birth2(edict_t *self) {
    unit_runwait(self, unit_stand);
}

//static mmove_t unit_move_decay2 = { "Decay Bone", NULL, unit_die };
//static mmove_t unit_move_decay1 = { "Decay Flesh", NULL, unit_decay2 };
static umove_t unit_move_birth = { "birth", ai_birth, unit_stand };
static umove_t unit_move_stand = { "stand", ai_stand, unit_stand };
static umove_t unit_move_stand_ready = { "stand ready", ai_stand, unit_stand };
static void unit_decay_flesh_think(edict_t *self);
static void unit_begin_bone_decay(edict_t *self);
static float unit_decay_flesh_duration(edict_t const *self);
static float unit_decay_bone_duration(edict_t const *self);
static float unit_dissipate_duration(edict_t const *self);
static umove_t unit_move_death = { "death", NULL, unit_begin_decay };
/* Simulation owns corpse lifetime. Presentation stretches the selected Decay
 * sequence across the matching gameplay phase, just as Warsmash does. */
static umove_t unit_move_decay_flesh = { "decay flesh", unit_decay_flesh_think, NULL, NULL, unit_decay_flesh_duration };
static umove_t unit_move_decay_bones = { "decay bone", unit_decay_think, NULL, NULL, unit_decay_bone_duration };
static umove_t unit_move_dissipate = { "dissipate", unit_decay_think, NULL, NULL, unit_dissipate_duration };
static umove_t unit_move_decay_remove = { "death", unit_decay_think, NULL };

void unit_decay1(edict_t *self) {
    self->aiflags |= AI_HOLD_FRAME;
}

static void hero_become_revivable(edict_t *self) {
    gameClient_t *owner;

    if (!self || !self->inuse || !G_UnitIsHero(self) ||
        (self->aiflags & AI_ILLUSION) || !(self->svflags & SVF_DEADMONSTER)) return;
    revival_t *revival = G_AddRevival(self);
    revival->awaiting = true;
    revival->reviving = false;
    self->s.renderfx |= RF_HIDDEN;
    G_PublishEvent(self, EVENT_PLAYER_HERO_REVIVABLE);
    G_PublishEvent(self, EVENT_UNIT_HERO_REVIVABLE);
    owner = G_GetPlayerClientByNumber(self->s.player);
    if (owner && owner->ps.number == self->s.player) G_InvalidateCommands(owner);
}

static float unit_decay_wait(float seconds) {
    /* unit_runwait() deliberately ignores zero, so a zero-authored phase must
     * still advance on the next simulation frame rather than becoming immortal. */
    return MAX(seconds, FRAMETIME / 1000.0f);
}

static float unit_decay_flesh_duration(edict_t const *self) {
    (void)self;
    return unit_decay_wait(game.constants.decayTime);
}

static float unit_decay_bone_duration(edict_t const *self) {
    if (G_UnitIsStructure(self))
        return unit_decay_wait(game.constants.structureDecayTime);
    return unit_decay_wait(game.constants.boneDecayTime);
}

static float unit_dissipate_duration(edict_t const *self) {
    (void)self;
    return unit_decay_wait(game.constants.dissipateTime);
}

float G_UnitDissipatePresentationAlpha(edict_t const *self) {
    float duration;

    if (!self || !self->inuse || self->currentmove != &unit_move_dissipate ||
        !G_UnitIsHero(self) || (self->aiflags & AI_ILLUSION)) return 1.0f;
    duration = unit_dissipate_duration(self);
    if (duration <= 0.0f) return 0.0f;
    return MIN(1.0f, MAX(0.0f, self->wait / duration));
}

static void unit_set_decay_move(edict_t *self, umove_t *move) {
    unit_setmove(self, move);
    /* A missing exact secondary sequence may fall back to another sequence in
     * the same primary family. If the model has no usable family at all, keep
     * the final Death frame while the authoritative timer continues. */
    if (self->animation) self->aiflags &= ~AI_HOLD_FRAME;
    else self->aiflags |= AI_HOLD_FRAME;
}

static void unit_begin_bone_decay(edict_t *self) {
    unit_set_decay_move(self, &unit_move_decay_bones);
    self->wait = unit_decay_wait(game.constants.boneDecayTime);
}

/* Retail cargo preserves corpses indefinitely while stored, but dropping a
 * corpse restarts the bone-decay countdown rather than resuming the old
 * remainder.  Keep this phase-specific: the exact flesh-phase cargo behavior
 * is not established by the available retail evidence. */
void G_RestartCorpseBoneDecayAfterCargo(edict_t *corpse) {
    if (!corpse || !corpse->inuse || corpse->currentmove != &unit_move_decay_bones ||
        G_UnitIsHero(corpse) || G_UnitIsStructure(corpse)) return;
    corpse->wait = unit_decay_wait(game.constants.boneDecayTime);
}

static void unit_decay_flesh_think(edict_t *self) {
    /* An active corpse consumer owns the remains.  Freeze ordinary decay until
     * that reservation is released or, for Cannibalize, the corpse is consumed. */
    if (self->aiflags & (AI_CORPSE_RESERVED | AI_CORPSE_IN_CARGO)) return;
    unit_runwait(self, unit_begin_bone_decay);
}

/* Death animation finished.  UnitData.deathType is authoritative: bit 1 says
 * the remains decay at all.  Ordinary corpses then use the map's separate
 * flesh and bone constants; structures use StructureDecayTime; Heroes retain
 * their distinct dissipation/revival lifecycle. */
void unit_begin_decay(edict_t *self) {
    /* A channeled Tornado's summoned elemental is pure wind. Let the model's
     * real Death clip finish, then retire it without a raisable corpse or the
     * generic 90-second flesh/bone decay path. */
    if (self && self->summon_ability &&
        G_AbilityCode(self->summon_ability) == MAKEFOURCC('A','N','t','o')) {
        G_FreeEdict(self);
        return;
    }
    UnitData_t const *data = self && self->data.UnitData ? self->data.UnitData :
        (self ? G_UnitData(self->class_id) : NULL);
    bool const hero = G_UnitIsHero(self) && !(self->aiflags & AI_ILLUSION);
    bool const no_decay = !hero &&
        ((self->aiflags & AI_CORPSE_NO_DECAY) || !data || !(data->deathType & UNIT_DEATH_TYPE_DECAY));

    if (hero) {
        unit_set_decay_move(self, &unit_move_dissipate);
        self->wait = unit_decay_wait(game.constants.dissipateTime);
        return;
    }
    if (no_decay) {
        unit_setmove(self, &unit_move_decay_remove);
        self->aiflags |= AI_HOLD_FRAME;
        self->wait = FRAMETIME / 1000.0f;
        return;
    }
    if (G_UnitIsStructure(self)) {
        unit_set_decay_move(self, &unit_move_decay_bones);
        self->wait = unit_decay_wait(game.constants.structureDecayTime);
        return;
    }
    unit_set_decay_move(self, &unit_move_decay_flesh);
    self->wait = unit_decay_wait(game.constants.decayTime);
}

/* Ordinary corpses are removed. Heroes instead finish their dissipation timer,
 * become hidden/awaiting-revive, and keep the same authoritative edict. */
void unit_decay_think(edict_t *self) {
    if (self->aiflags & (AI_CORPSE_RESERVED | AI_CORPSE_IN_CARGO)) return;
    if (G_UnitIsHero(self) && !(self->aiflags & AI_ILLUSION)) {
        if (!G_HeroAwaitsRevival(self)) unit_runwait(self, hero_become_revivable);
        return;
    }
    unit_runwait(self, G_FreeEdict);
}

void unit_entercombat(edict_t *self, edict_t *target) {
    if (!self || !target || target == self || M_IsDead(self) || M_IsDead(target)) {
        return;
    }
    self->combatentity = target;
}

void unit_leavecombat(edict_t *self) {
    if (self) {
        self->combatentity = NULL;
    }
}

bool unit_affectingcombat(edict_t *self) {
    if (!self || M_IsDead(self)) {
        return false;
    }
    if (!self->combatentity ||
        !self->combatentity->inuse ||
        M_IsDead(self->combatentity)) {
        self->combatentity = NULL;
        return false;
    }
    return true;
}

static void unit_prepare_stand(edict_t *self) {
    self->build = NULL;
    self->s.renderfx &= ~RF_NO_UBERSPLAT;
    self->s.ability = 255;
    G_FreeMovement(self);
}

/* Let a persistent ability claim the stand transition before the generic idle move is installed. */
static void unit_install_stand_move(edict_t *self) {
    if (S_UnitAbilityEvent(self, A_UNIT_STAND)) return;
    /* Orc07 sets the Enchanted Gemstone Obelisk to the looping Stand Second
     * clip while it is already idle. Let that scripted variant survive the
     * idle clip's completion callback; later orders still replace this move. */
    if (self->class_id == MAKEFOURCC('n', 'g', 'o', 'b') && self->currentmove &&
        self->currentmove->think == ai_stand && self->animation_request &&
        !strcasecmp(self->animation_request, "stand second"))
        return;
    unit_setmove(self, unit_affectingcombat(self) ? &unit_move_stand_ready : &unit_move_stand);
}

void unit_stand_no_queue(edict_t *self) {
    if (!self) return;
    unit_prepare_stand(self);
    unit_install_stand_move(self);
}

void unit_stand(edict_t *self) {
    /* Reaching stand is the common completion edge for Move, direct Attack,
     * Repair, Harvest, and several cast behaviors. Retire transient state first,
     * then let a pending Shift order become authoritative before installing the
     * idle/default stand behavior. */
    unit_prepare_stand(self);
    if (G_UnitStartNextQueuedOrder(self)) return;
    if (G_ResumePatrolContinuation(self)) return;
    unit_install_stand_move(self);
}

/* All runtime unit-health changes pass here so intrinsic ability levels transition exactly once. */
void G_SetHealth(edict_t *ent, float value) {
    uint8_t const old = compress_stat(&ent->health);
    float const old_value = ent->health.value;
    uint8_t next;
    ent->health.value = value;
    next = compress_stat(&ent->health);
    if (old_value != value) {
        uint32_t const registry_high_water = G_EventRegistryHighWater();
        for (uint32_t word = 0; word < (registry_high_water + 63) / 64; ++word) {
            uint64_t events = level.events.game_state_event_mask[word];
            while (events) {
                uint32_t const event_index = word * 64 + (uint32_t)__builtin_ctzll(events);
                event_t *evt = &level.events.handlers[event_index];
                events &= events - 1;
                if (G_EventSubjectIsCurrent(evt) && evt->subject == ent && evt->state == WC3_UNIT_STATE_LIFE &&
                    !G_LimitMatches(evt->limitop, old_value, evt->limitval) &&
                    G_LimitMatches(evt->limitop, value, evt->limitval))
                    G_PublishEventResponse(ent, EVENT_GAME_STATE_LIMIT, evt);
            }
        }
    }
    if (G_UnitIsStructure(ent) && (old != next || value <= 0.0f))
        S_RefreshAbilityLevel(ent, FindAbilityByClassname("Afih"));
}

/* A script can heal a unit through either the unit or the widget native.
 * Apply the live cap before testing threshold crossings, not just when
 * compressing the HUD value. Non-unit widgets and combat's damage writes
 * retain their own semantics; the native still owns the zero-life edge. */
void G_SetScriptHealth(edict_t *ent, float value) {
    if ((ent->s.flags & EF_UNIT) && ent->health.max_value > 0.0f)
        value = MIN(ent->health.max_value, value);
    G_SetHealth(ent, value);
}

void G_AddHealth(edict_t *ent, float value) { G_SetHealth(ent, MIN(ent->health.max_value, ent->health.value + value)); }

static void unit_apply_health_cap_delta(edict_t *ent, float amount, float *ledger) {
    float old_max, fraction;
    if (!ent || amount == 0.0f) return;
    old_max = MAX(1.0f, ent->health.max_value);
    fraction = ent->health.value / old_max;
    *ledger += amount;
    ent->health.max_value = MAX(1.0f, ent->health.max_value + amount);
    G_SetHealth(ent, ent->health.max_value * fraction);
    G_InvalidateUnitInfoPanel(ent);
}

void G_ApplyPermanentMaxHealthBonus(edict_t *ent, float amount) {
    if (ent) unit_apply_health_cap_delta(ent, amount, &ent->unit_state->permanent_health_bonus);
}

void G_ApplyTemporaryMaxHealthBonus(edict_t *ent, float amount) {
    if (ent) unit_apply_health_cap_delta(ent, amount, &ent->unit_state->temporary_health_bonus);
}

void G_ApplyTemporaryMaxManaBonus(edict_t *ent, float amount) {
    float old_max, fraction;
    if (!ent || amount == 0.0f) return;
    old_max = MAX(1.0f, ent->mana.max_value);
    fraction = ent->mana.value / old_max;
    ent->unit_state->temporary_mana_bonus += amount;
    ent->mana.max_value = MAX(0.0f, ent->mana.max_value + amount);
    /* A mana-cap modifier must preserve a Siphon overcharge ratio, rather
     * than converting the excess into a permanent maximum. */
    ent->mana.value = ent->mana.max_value * MIN(WC3_MANA_OVERCHARGE_LIMIT, MAX(0.0f, fraction));
    G_InvalidateUnitInfoPanel(ent);
}

static void unit_apply_armor_delta(edict_t *ent, float amount, float *ledger) {
    if (!ent || amount == 0.0f) return;
    *ledger += amount;
    ent->unit_state->armor_value += amount;
    G_InvalidateUnitInfoPanel(ent);
}

void G_ApplyPermanentArmorBonus(edict_t *ent, float amount) {
    if (ent) unit_apply_armor_delta(ent, amount, &ent->unit_state->permanent_armor_bonus);
}

void G_ApplyTemporaryArmorBonus(edict_t *ent, float amount) {
    if (ent) unit_apply_armor_delta(ent, amount, &ent->unit_state->temporary_armor_bonus);
}

/* Keep the permanent ledger used by hero stat rebuilds in step with the
 * attack roll. A unit's two weapon upgrades need not grant equal damage. */
static bool unit_apply_weapon_damage_delta(unitAttack_t *weapon, int64_t amount) {
    if (!amount || !weapon->numberOfDice) return false;
    weapon->permanentDamageBonus += (float)amount;
    weapon->damageBase = (uint32_t)MAX(0, MIN((int64_t)UINT32_MAX, (int64_t)weapon->damageBase + amount));
    return true;
}

void G_ApplyPermanentAttackDamageBonus(edict_t *ent, int64_t first, int64_t second) {
    if (!ent || !ent->unit_state || (!first && !second)) return;
    bool const changed1 = unit_apply_weapon_damage_delta(&ent->unit_state->attack1, first);
    bool const changed2 = unit_apply_weapon_damage_delta(&ent->unit_state->attack2, second);
    if (changed1 || changed2) G_InvalidateUnitInfoPanel(ent);
}

void G_ApplyTemporaryAttackDamageBonus(edict_t *ent, float amount) {
    if (!ent || amount == 0.0f) return;
    ent->unit_state->attack1.temporaryDamageBonus += amount;
    ent->unit_state->attack2.temporaryDamageBonus += amount;
    G_InvalidateUnitInfoPanel(ent);
}

static bool unit_is_raisable_corpse(edict_t const *ent, bool stored) {
    UnitData_t const *data;
    if (!ent || !ent->inuse || !(ent->svflags & SVF_MONSTER) ||
        !(ent->svflags & SVF_DEADMONSTER) || !M_IsDead(ent) ||
        (ent->aiflags & (AI_CORPSE_UNRAISABLE | AI_CORPSE_RESERVED))) return false;
    if (!!(ent->aiflags & AI_CORPSE_IN_CARGO) != stored) return false;
    data = ent->data.UnitData ? ent->data.UnitData : G_UnitData(ent->class_id);
    return data && (data->deathType & UNIT_DEATH_TYPE_RAISE) != 0;
}

bool G_UnitIsRaisableCorpse(edict_t const *ent) { return unit_is_raisable_corpse(ent, false); }
bool G_UnitIsRaisableStoredCorpse(edict_t const *ent) { return unit_is_raisable_corpse(ent, true); }
int32_t G_CorpseUnitLevel(edict_t const *ent) {
    UnitBalance_t const *balance = ent ? ent->data.UnitBalance : NULL;
    if (!balance && ent) balance = G_UnitBalance(ent->class_id);
    return balance ? balance->level : 0;
}

/* Corpse revival keeps handle identity while retiring every death-state owner.
 * Permanent revival restores ordinary corpse/food policy; temporary raised
 * summons deliberately remain outside food accounting and cannot create a new
 * raisable corpse when their timed life later ends. */
static void revive_corpse_state(edict_t *ent, float life_fraction, bool temporary_summon) {
    if (!ent) return;
    ent->svflags &= ~SVF_DEADMONSTER; ent->s.flags &= ~EF_NOT_SELECTABLE;
    ent->aiflags &= ~AI_HOLD_FRAME; ent->s.renderfx &= ~RF_HIDDEN;
    /* The death animation may be held independently of the corpse state. */
    G_SetUnitFlag(ent, UNIT_FLAG_ANIMATION_OVERRIDE, false);
    ent->combatentity = ent->goalentity = ent->orders->resource_goal = NULL;
    ent->wait = 0; G_ClearUnitOrderQueue(ent);
    ent->aiflags &= ~(AI_CORPSE_RESERVED | AI_CORPSE_IN_CARGO);
    if (temporary_summon) ent->aiflags |= AI_CORPSE_UNRAISABLE | AI_CORPSE_NO_DECAY;
    else ent->aiflags &= ~(AI_CORPSE_UNRAISABLE | AI_CORPSE_NO_DECAY);
    G_SetHealth(ent, ent->health.max_value * MAX(0.0f, MIN(1.0f, life_fraction)));
    if (!temporary_summon) G_ActivateUnitFood(ent);
    unit_stand(ent); gi.LinkEntity(ent);
}

void G_ReviveCorpse(edict_t *ent, float life_fraction) {
    revive_corpse_state(ent, life_fraction, false);
}

void G_ReviveCorpseAsSummon(edict_t *ent, float life_fraction) {
    revive_corpse_state(ent, life_fraction, true);
}

/* Roll each authored bounty die independently using the game-side RNG.
 * Invalid dice/sides do not replace the fixed base portion. */
static int32_t G_RollBounty(int32_t base, int32_t dice, int32_t sides) {
    int64_t amount = MAX(0, base);
    if (dice > 0 && sides > 0) {
        /* Cap pathological custom-map values without signed overflow or unbounded work. */
        dice = MIN(dice, 1024);
        FOR_LOOP(i, (uint32_t)dice) {
            amount += 1 + rand() % sides;
            if (amount >= INT32_MAX / 100) return INT32_MAX / 100;
        }
    }
    return (int32_t)MIN(amount, INT32_MAX / 100);
}

/* Exposed for combat regression coverage. The real death hook calls this
 * once, guarded by unit_die()'s SVF_DEADMONSTER early exit. */
void G_AwardKillBounty(edict_t *victim, edict_t *killer) {
    UnitBalance_t const *bal;
    gameClient_t *victim_owner, *recipient;
    uint32_t killer_player;
    int32_t gold, lumber;

    if (!victim || !killer || killer == victim || !victim->data.UnitBalance ||
        killer->s.player >= MAX_PLAYERS || victim->s.player >= MAX_PLAYERS ||
        killer->s.player == victim->s.player ||
        (victim->aiflags & AI_ILLUSION)) return;
    if (G_PlayerTreatsPlayerAsAlly(killer->s.player, victim->s.player)) return;

    victim_owner = G_GetPlayerClientByNumber(victim->s.player);
    killer_player = killer->s.player;
    recipient = G_GetPlayerClientByNumber(killer_player);
    if (!victim_owner || !recipient || victim_owner->ps.number != victim->s.player ||
        recipient->ps.number != killer_player ||
        !victim_owner->ps.stats[PLAYERSTATE_GIVES_BOUNTY]) return;
    bal = victim->data.UnitBalance;
    gold = G_RollBounty(bal->goldBountyBase, bal->goldBountyDice, bal->goldBountySides);
    lumber = G_RollBounty(bal->lumberBountyBase, bal->lumberBountyDice, bal->lumberBountySides);

    /* Retail upkeep only taxes gold returned from mines. A kill bounty is a
     * direct resource change like Bundle of Gold, so credit the rolled amount
     * in full and clamp it only to the 16-bit resource cap; it used to pass
     * through G_ApplyResourceIncome and lose up to 60% under High Upkeep. */
    if (gold > 0) {
        int32_t available = USHRT_MAX - recipient->ps.stats[PLAYERSTATE_RESOURCE_GOLD];
        int32_t credited = MIN(gold, available);
        if (credited > 0) {
            recipient->ps.stats[PLAYERSTATE_RESOURCE_GOLD] += credited;
            G_BountyGainEvent(victim, killer_player, PLAYERSTATE_RESOURCE_GOLD, credited);
            /* Presentation-only coin model, visible only to the beneficiary. */
            edict_t *effect = G_SpawnModelEffect("UI\\Feedback\\GoldCredit\\GoldCredit.mdl",
                                                  &victim->s.origin2, NULL, NULL, true);
            if (effect) {
                effect->s.player = killer_player;
                effect->svflags |= SVF_OWNER_ONLY;
            }
        }
    }
    if (lumber > 0) {
        int32_t available = USHRT_MAX - recipient->ps.stats[PLAYERSTATE_RESOURCE_LUMBER];
        int32_t credited = MIN(lumber, available);
        if (credited > 0) {
            recipient->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] += credited;
            G_BountyGainEvent(victim, killer_player, PLAYERSTATE_RESOURCE_LUMBER, credited);
        }
    }
}

/* Summoned spirit/beast death uses a magical one-shot effect.
 * Resolve art in the WC3 game module, never through a renderer rawcode table.
 * Prefer the buff's EffectArt and fall back to the summoned unit's SpecialArt,
 * which also covers stock/custom maps with no usable buff effect. */
void G_SpawnSummonMagicalEffect(edict_t *self) {
    AbilityData_t const *ability;
    cstring_t buff, art = NULL;
    UnitProfile_t const *profile;
    edict_t *effect;
    uint32_t id, level;

    if (!self || !self->summon_ability) return;
    level = self->owner && self->owner->inuse
        ? G_UnitAbilityLevel(self->owner, self->summon_ability) : 0;
    if (!level) level = 1;
    buff = G_AbilityLevel(self->summon_ability, level)->buffID;
    ability = G_AbilityData(self->summon_ability);
    if ((!buff || !*buff) && ability->code && ability->code != self->summon_ability)
        buff = G_AbilityLevel(ability->code, level)->buffID;
    if (buff && strlen(buff) >= 4) {
        id = MAKEFOURCC(buff[0], buff[1], buff[2], buff[3]);
        art = G_AbilityEffectArt(id, WC3_EFFECT_EFFECT, 0);
    }
    profile = self->data.UnitProfile ? self->data.UnitProfile : G_UnitProfile(self->class_id);
    if (!art || !*art) art = profile ? profile->specialArt : NULL;
    effect = G_SpawnModelEffect(art, &self->s.origin2, NULL, NULL, true);
    if (effect) {
        /* A point effect should use the summon's true Z (including bridges),
         * not the terrain-sampled ground height at the same XY. */
        effect->s.origin = self->s.origin;
        G_InheritUnitTeamColor(effect, self);
    }
}

/* Explode Unit uses the unit's own SpecialArt, not the summoning ability's
 * BuffID/EffectArt. An absent art field still results in a corpse-free death. */
static void unit_spawn_script_explosion(edict_t *self) {
    UnitProfile_t const *profile = self->data.UnitProfile ? self->data.UnitProfile : G_UnitProfile(self->class_id);
    edict_t *effect;
    if (!profile || !profile->specialArt || !*profile->specialArt) return;
    effect = G_SpawnModelEffect(profile->specialArt, &self->s.origin2, NULL, NULL, true);
    if (effect) {
        effect->s.origin = self->s.origin;
        G_InheritUnitTeamColor(effect, self);
    }
}

void unit_die(edict_t *self, edict_t *attacker) {
    cargo_t *hold = G_GetCargo(self);
    mineOverlay_t *ovl = G_GetMineOverlay(self);
    gameClient_t *owner;
    uint32_t selected_mask;
    bool summon_explodes, script_explodes, phoenix_to_egg;

    if (!self || (self->svflags & SVF_DEADMONSTER)) return;
    S_LocustSwarmCancelForCaster(self);
    S_LavaSpawnRelease(self);
#ifdef WC3_SC2API
    WC3_SC2API_RecordDeath(self);
#endif
    S_DevourUnitExit(self);
    G_ClearActiveUnitOrder(self);
    selected_mask = self->selected;
    summon_explodes = (self->aiflags & AI_SUMMON_EXPLODES_ON_DEATH) != 0;
    script_explodes = (self->aiflags & AI_SCRIPT_EXPLODED) != 0;
    phoenix_to_egg = !script_explodes && self->class_id == MAKEFOURCC('h','p','h','x') &&
                     G_UnitAbilityLevel(self, MAKEFOURCC('A','p','h','x')) != 0;

    S_AvatarExpire(self);
    /* A dead polymorphed unit must not later restore as a living unit when its
     * timed buff expires.  Keep the death presentation chosen at the time of
     * death, but retire the reversible morph contract immediately. */
    G_FreePolymorph(self);
    G_ClearUnitOrderQueue(self);
    G_SetHealth(self, 0.0f);
    /* Marks belong to their applying abilities, even when another unit lands the killing blow. */
    unit_statusdeath(self);
    /* Construction owns Repair workers and a self-linked HUD queue marker.
     * Tear that state down before generic production/revival death cleanup.
     * A structure upgrade is the same edict rather than a queued child; death
     * abandons it without the player-cancel refund. */
    if (G_BuildingUpgradeActive(self)) G_StopBuildingUpgrade(self, false);
    if (G_GetConstruction(self)) G_StopConstruction(self);
    else if (self->build == self) {
        G_SetConstructionLoopSound(self, false);
        /* Legacy construction uses a self-link as a marker, not a production
         * queue. Clear it before generic death cleanup walks build links. */
        self->build = NULL;
    }
    if ((ovl && ovl->parent) || self->think == blight_mine_think) S_MineOverlayRelease(self);
    if (S_AcolyteHarvestIsActive(self)) S_AcolyteHarvestRelease(self);
    S_CargoReleaseUnit(self);
    if (G_UnitHasFlag(self, UNIT_FLAG_TRAINING)) G_ClearTrainingQueueFood(self);
    else { G_CancelHeroRevives(self); G_CancelTrainingQueue(self, true); }
    G_ClearUnitFood(self);
    if (G_UnitIsHero(self)) { /* Death starts a fresh revival lifecycle on the persistent Hero record. */
        revival_t *revival = G_AddRevival(self);
        *revival = (revival_t){ .component = revival->component };
    }
    unit_leavecombat(self);
    self->selected = 0;
    self->s.flags |= EF_NOT_SELECTABLE;
    self->aiflags &= ~AI_HOLD_FRAME;
    /* Effect dummies (a spell model on a unit) have no Death clip: the retail unit vanishes. Here the
     * last Stand frame froze for the whole corpse lifetime, leaving static lightning on the ground. */
    bool const no_death_clip = !summon_explodes && !script_explodes && !G_UnitIsHero(self) &&
        G_GetAnimation(self->s.model, "stand") && !G_GetAnimation(self->s.model, "death");
    unit_setmove(self, (summon_explodes || script_explodes || phoenix_to_egg || no_death_clip) ? &unit_move_decay_remove : &unit_move_death);
    /* Warsmash advances the render Death animation after KillUnit even when
     * the simulation unit is paused by a cinematic. Keep the explicit frame
     * override active until the death move reaches its decay transition. */
    G_SetUnitFlag(self, UNIT_FLAG_ANIMATION_OVERRIDE, true);
    if (self->animation) self->s.frame = self->animation->interval[0];
    if (!summon_explodes && !script_explodes && self->sound && self->sound->death) {
        self->sound->world_pending = self->sound->death;
        self->sound->world_pending_event = EV_DEATH;
    }
    /* Destroying a transport ejects its passengers at the wreck. */
    if (hold && hold->count > 0) {
        cargo_drop_all(self);
    }
    /* Inventory abilities own their death policy. Non-Hero Backpack carriers
     * use inv2/Drop Items On Death; Hero inventory normally leaves this off. */
    G_DropInventoryOnDeath(self);
    /* EVENT_UNIT_DEATH matches widget-specific death triggers
     * (TriggerRegisterDeathEvent/UnitEvent); EVENT_PLAYER_UNIT_DEATH fires the
     * owner's player-unit-death triggers (TriggerRegisterPlayerUnitEvent), e.g.
     * the mission win check that counts the player's dying naga. */
    G_PlayerScoreDeath(self, attacker);
    G_PublishEventWithSource(self, EVENT_UNIT_DEATH, attacker);
    G_PublishEventWithSource(self, EVENT_PLAYER_UNIT_DEATH, attacker);
    self->svflags |= SVF_DEADMONSTER;
    S_UnitAbilityEvent(self, A_DEATH);
    S_ReincarnationOnDeath(self);
    /* Static building footprints are baked into pathmap.original. Rebuild after
     * the death flag becomes authoritative so destroyed/cancelled structures
     * stop blocking routes immediately. */
    if (G_UnitIsStructure(self)) CM_BakeStaticObstacles();
    G_InvalidateRallyTarget(self);
    /* A dead producer cannot retain ownership of a revival.  This clears each
     * Hero's reviving flag and refunds what this Altar charged. */
    G_CancelHeroRevives(self);
    if (self->s.flags & EF_FOW_BLOCKER) G_FowMarkBlockersDirty();
    /* Bounty is credited to the killer owner, independently of nearby Hero XP. */
    if (!(self->aiflags & AI_TRANSMUTE_NO_BOUNTY)) G_AwardKillBounty(self, attacker);
    /* Award experience to the killer's nearby heroes (enemy kills only). */
    if (attacker && attacker != self && attacker->s.player != self->s.player) {
        G_GrantKillXP(self, attacker);
    }
    /* Corpses stop being selection members immediately. Mirror that server
     * mutation to each connected client that had this unit selected; otherwise
     * the packed multiselect layer and local current-selection cache can retain
     * a dead icon until another explicit selection occurs. */
    FOR_LOOP(i, game.max_clients) {
        gameClient_t *client = game.clients + i;
        if (client->connected && client->ps.number < MAX_PLAYERS &&
            (selected_mask & (1u << client->ps.number)))
            G_SyncClientSelection(client);
    }

    owner = G_GetPlayerClientByNumber(self->s.player);
    if (owner && owner->ps.number == self->s.player &&
        (!owner->connected || owner->ps.number >= MAX_PLAYERS ||
         !(selected_mask & (1u << owner->ps.number))))
        G_InvalidateCommands(owner);

    if (no_death_clip) {
        self->s.renderfx |= RF_HIDDEN;
        self->aiflags |= AI_CORPSE_UNRAISABLE | AI_CORPSE_NO_DECAY;
        self->wait = FRAMETIME / 1000.0f;
    }
    if (summon_explodes || script_explodes) {
        /* Keep ordinary death events/resources intact, but suppress the corpse
         * and death animation. Script explosion renders unit SpecialArt; the
         * summon path retains its separately authored magical effect. Heroes
         * still pass through unit_decay_think's revivable lifecycle. */
        if (script_explodes) unit_spawn_script_explosion(self);
        else G_SpawnSummonMagicalEffect(self);
        self->s.renderfx |= RF_HIDDEN;
        self->aiflags |= AI_CORPSE_UNRAISABLE | AI_CORPSE_NO_DECAY;
        self->wait = FRAMETIME / 1000.0f;
    }
    /* Rebuild from the final death state, including any hidden death effect. */
    G_InvalidateUnitShortcutsForUnit(self);
}

void unit_birth(edict_t *self) {
    unit_setmove(self, &unit_move_birth);
    self->wait = self->data.UnitBalance->buildTime;
    self->s.renderfx |= RF_NO_UBERSPLAT;
}

static bool unit_smart_target_is_enemy(edict_t *self, edict_t *target) {
    uint32_t owner;

    if (!self || !target || self->s.player >= MAX_PLAYERS || target->s.player >= MAX_PLAYERS) {
        return false;
    }
    owner = target->s.player;
    if (owner == self->s.player) {
        return false;
    }
    if (owner < PLAYER_NEUTRAL_AGGRESSIVE && level.mapinfo &&
        level.mapinfo->players[owner].playerType == kPlayerTypeNone) {
        return false;
    }
    return !G_PlayerTreatsPlayerAsAlly(self->s.player, owner);
}

static bool unit_smart_target_is_followable(edict_t *self, edict_t *target) {
    uint32_t owner;

    if (!self || !target || self->s.player >= MAX_PLAYERS || target->s.player >= MAX_PLAYERS) {
        return false;
    }
    owner = target->s.player;
    if (owner == self->s.player) {
        return true;
    }
    if (owner < PLAYER_NEUTRAL_AGGRESSIVE && level.mapinfo &&
        level.mapinfo->players[owner].playerType == kPlayerTypeNone) {
        return false;
    }
    return G_PlayerTreatsPlayerAsAlly(self->s.player, owner);
}

static bool unit_order_name_valid(cstring_t order) {
    return order && *order && strlen(order) < UNIT_ORDER_NAME_SIZE;
}

typedef struct {
    cstring_t name;
    uint32_t id;
    uint32_t ability;
} unitOrderDef_t;

/* Warcraft order ids are not FourCCs. Keep this table restricted to stock
 * orders whose ids are established by Warcraft/Warsmash and to spell orders
 * that OpenRealm already implements through ability_t. Duplicate names are
 * intentional when more than one stock ability shares a base order. */
static unitOrderDef_t const unit_order_defs[] = {
    { "smart", 851971, 0 },
    { "stop", 851972, 0 },
    { "attack", 851983, 0 },
    { "attackground", 851984, 0 },
    { "move", 851986, 0 },
    { "patrol", 851990, 0 },
    { "holdposition", 851993, 0 },
    { "repair", 852024, 0 },
    { "ambush", 852131, MAKEFOURCC('A','h','i','d') },
    { "repairon", 852025, 0 },
    { "repairoff", 852026, 0 },

    { "slow", 852075, MAKEFOURCC('A','s','l','o') },
    { "avatar", 852086, MAKEFOURCC('A','H','a','v') },
    { "blizzard", 852089, MAKEFOURCC('A','H','b','z') },
    { "divineshield", 852090, MAKEFOURCC('A','H','d','s') },
    { "holybolt", 852092, MAKEFOURCC('A','H','h','b') },
    { "massteleport", 852093, MAKEFOURCC('A','H','m','t') },
    { "resurrection", 852094, MAKEFOURCC('A','H','r','e') },
    { "thunderbolt", 852095, MAKEFOURCC('A','H','t','b') },
    { "thunderclap", 852096, MAKEFOURCC('A','H','t','c') },
    { "waterelemental", 852097, MAKEFOURCC('A','H','w','e') },
    { "chainlightning", 852119, MAKEFOURCC('A','O','c','l') },
    { "earthquake", 852121, MAKEFOURCC('A','O','e','q') },
    { "farsight", 852122, MAKEFOURCC('A','O','f','s') },
    { "mirrorimage", 852123, MAKEFOURCC('A','O','m','i') },
    { "shockwave", 852125, MAKEFOURCC('A','O','s','h') },
    { "spiritwolf", 852126, MAKEFOURCC('A','O','s','f') },
    { "stomp", 852127, MAKEFOURCC('A','O','w','s') },
    { "whirlwind", 852128, MAKEFOURCC('A','O','w','w') },
    { "windwalk", 852129, MAKEFOURCC('A','O','w','k') },
    { "detonate", 852145, MAKEFOURCC('A','d','t','n') },
    { "eattree", 852146, MAKEFOURCC('A','e','a','t') },
    { "entangle", 852147, 0 },
    { "entangleinstant", 852148, 0 },
    { "autoentangle", 852505, 0 },
    { "autoentangleinstant", 852506, 0 },
    { "barkskin", 852135, MAKEFOURCC('A','b','a','r') },
    { "entanglingroots", 852171, MAKEFOURCC('A','E','e','r') },
    { "forceofnature", 852176, MAKEFOURCC('A','E','f','n') },
    { "manaburn", 852179, MAKEFOURCC('A','E','m','b') },
    { "metamorphosis", 852180, MAKEFOURCC('A','E','m','e') },
    { "starfall", 852183, MAKEFOURCC('A','E','s','f') },
    { "tranquility", 852184, MAKEFOURCC('A','E','t','q') },
    { "cripple", 852189, MAKEFOURCC('A','c','r','i') },
    { "animatedead", 852217, MAKEFOURCC('A','U','a','n') },
    { "carrionswarm", 852218, MAKEFOURCC('A','U','c','s') },
    { "darkritual", 852219, MAKEFOURCC('A','U','d','r') },
    { "darkconversion", 852228, MAKEFOURCC('S','N','d','c') },
    { "darkconversion", 852228, MAKEFOURCC('A','N','d','c') },
    { "deathanddecay", 852221, MAKEFOURCC('A','U','d','d') },
    { "deathcoil", 852222, MAKEFOURCC('A','U','d','c') },
    { "deathpact", 852223, MAKEFOURCC('A','U','d','p') },
    { "frostarmor", 852225, MAKEFOURCC('A','U','f','a') },
    { "frostarmor", 852225, MAKEFOURCC('A','U','f','u') },
    { "frostnova", 852226, MAKEFOURCC('A','U','f','n') },
    { "sleep", 852227, MAKEFOURCC('A','U','s','l') },
    { "polymorph", WC3_ORDER_ID_POLYMORPH, MAKEFOURCC('A','p','l','y') },
    { "firebolt", 852231, MAKEFOURCC('A','N','f','b') },
    { "inferno", 852232, MAKEFOURCC('A','U','i','n') },
    { "rainoffire", 852238, MAKEFOURCC('A','N','r','f') },
    { "drain", 852487, MAKEFOURCC('A','N','d','r') },
    { "flamestrike", 852488, MAKEFOURCC('A','H','f','s') },
    { "flamestrike", 852488, MAKEFOURCC('A','N','f','s') },
    { "healingwave", 852501, MAKEFOURCC('A','O','h','w') },
    { "hex", 852502, MAKEFOURCC('A','O','h','x') },
    { "vengeance", 852521, MAKEFOURCC('A','E','s','v') },
    { "blink", 852525, MAKEFOURCC('A','E','b','l') },
    { "fanofknives", 852526, MAKEFOURCC('A','E','f','k') },
    { "shadowstrike", 852527, MAKEFOURCC('A','E','s','h') },
    { "spiritofvengeance", 852528, MAKEFOURCC('A','E','s','v') },
    { "impale", 852555, MAKEFOURCC('A','U','i','m') },
    { "locustswarm", 852556, MAKEFOURCC('A','U','l','s') },
    { "breathoffire", 852580, MAKEFOURCC('A','N','b','f') },
    { "charm", 852581, MAKEFOURCC('A','N','c','h') },
    { "drunkenhaze", 852585, MAKEFOURCC('A','N','d','h') },
    { "forkedlightning", 852587, MAKEFOURCC('A','N','f','l') },
    { "manashieldon", 852589, 0 },
    { "manashieldoff", 852590, 0 },
    { "manaflareon", 852512, MAKEFOURCC('A','m','f','l') },
    { "manaflareoff", 852513, MAKEFOURCC('A','m','f','l') },
    { "silence", 852592, MAKEFOURCC('A','N','s','i') },
    { "stampede", 852593, MAKEFOURCC('A','N','s','t') },
    { "summongrizzly", 852594, MAKEFOURCC('A','N','s','g') },
    { "summonquillbeast", 852595, MAKEFOURCC('A','N','s','q') },
    { "summonwareagle", 852596, MAKEFOURCC('A','N','s','w') },
    { "tornado", 852597, MAKEFOURCC('A','N','t','o') },
};

uint32_t G_OrderId(cstring_t order) {
    uint32_t id = 0;
    if (!order) return 0;
    FOR_LOOP(i, sizeof(unit_order_defs) / sizeof(unit_order_defs[0])) {
        if (!strcmp(order, unit_order_defs[i].name)) return unit_order_defs[i].id;
    }
    /* Preserve the old custom-order fallback for maps that intentionally used
     * a four-character order string. */
    memcpy(&id, order, MIN(sizeof(id), strlen(order)));
    return id;
}

cstring_t G_OrderId2String(uint32_t id) {
    FOR_LOOP(i, sizeof(unit_order_defs) / sizeof(unit_order_defs[0])) {
        if (id == unit_order_defs[i].id) return unit_order_defs[i].name;
    }
    return GetClassName(id);
}

static uint32_t unit_spell_code_for_base(edict_t const *unit, uint32_t base_code) {
    if (!unit || !base_code) return 0;
    /* A shared order can belong to a concrete campaign alias (for example
     * Rexxar's Arsg inherits AOsf's "spiritwolf" order). Keep that rawcode
     * through dispatch so the alias's authored summon data and handler win. */
    FOR_LOOP(i, unit->unit_state ? MAX_HERO_ABILITIES : 0) {
        heroability_t const *hero_ability = unit->unit_state->ranks + i;
        uint32_t code = hero_ability->code;
        abilityitem_t item;
        if (!hero_ability->level || !code || G_AbilityCode(code) != base_code) continue;
        item = S_AbilityItem(code);
        if (item.ability && (item.ability->flags & AB_SPELL)) return code;
    }
    if (unit->data.UnitAbilities && unit->data.UnitAbilities->abilList) {
        PARSE_LIST(unit->data.UnitAbilities->abilList, token, parse_segment) {
            uint32_t code = 0;
            abilityitem_t item;
            if (strlen(token) != 4) continue;
            memcpy(&code, token, sizeof(code));
            if (G_AbilityCode(code) != base_code || !G_ActorHasSkill(unit, token)) continue;
            item = S_AbilityItem(code);
            if (item.ability && (item.ability->flags & AB_SPELL)) return code;
        }
    }
    FOR_LOOP(i, (unit->unit_state ? ARRAY_COUNT(unit->unit_state->overrides.added) : 0)) {
        uint32_t code = unit->unit_state->overrides.added[i];
        abilityitem_t item;
        if (!code || G_AbilityCode(code) != base_code) continue;
        item = S_AbilityItem(code);
        if (item.ability && (item.ability->flags & AB_SPELL)) return code;
    }
    return G_UnitAbilityLevel(unit, base_code) ? base_code : 0;
}

uint32_t G_OrderDefinitionCount(void) {
    return (uint32_t)(sizeof(unit_order_defs) / sizeof(unit_order_defs[0]));
}

bool G_OrderDefinitionInfo(uint32_t index, uint32_t *id, cstring_t  *name, uint32_t *ability) {
    if (index >= G_OrderDefinitionCount()) return false;
    if (id) *id = unit_order_defs[index].id;
    if (name) *name = unit_order_defs[index].name;
    if (ability) *ability = unit_order_defs[index].ability;
    return true;
}

static uint32_t unit_spell_code_for_order(edict_t const *unit, cstring_t order) {
    if (!unit || !order) return 0;
    if ((!strcmp(order, "burrow") || !strcmp(order, "unburrow")) &&
        (unit->class_id == MAKEFOURCC('u','c','r','y') || unit->class_id == MAKEFOURCC('u','c','r','m'))) {
        uint32_t const code = MAKEFOURCC('A','b','u','r');
        return G_UnitAbilityResearchAvailable(unit, code) ? code : 0;
    }
    ability_t const *ordered = FindAbilityByOrder(order);
    if (ordered && (ordered->flags & AB_SPELL) && ordered->classname) {
        uint32_t code = 0;
        memcpy(&code, ordered->classname, MIN(sizeof(code), strlen(ordered->classname)));
        if (G_UnitAbilityLevel(unit, code) && S_SpellAbilityForCode(code)) return code;
    }
    FOR_LOOP(i, sizeof(unit_order_defs) / sizeof(unit_order_defs[0])) {
        uint32_t const code = unit_order_defs[i].ability;
        ability_t const *spell = code ? S_SpellAbilityForCode(code) : NULL;
        if (code && !strcmp(order, unit_order_defs[i].name) && spell) {
            uint32_t const resolved = unit_spell_code_for_base(unit, G_AbilityCode(code));
            if (resolved && S_SpellAbilityForCode(resolved)) return resolved;
        }
    }
    return 0;
}

static uint32_t issued_order_ids[MAX_ENTITIES];
static uint32_t issued_order_source_spawn_times[MAX_ENTITIES];
static vec2_t issued_order_points[MAX_ENTITIES];
static bool issued_order_point_valid[MAX_ENTITIES];
static uint32_t issued_order_target_numbers[MAX_ENTITIES];
static uint32_t issued_order_target_spawn_times[MAX_ENTITIES];
static bool issued_order_target_valid[MAX_ENTITIES];

/*SC2 Raw Unit.orders describes the command currently being executed, while
 *Warcraft's issued-order event state above intentionally remembers the last
 *command the player issued (including Shift-queued commands). Keep those
 *contracts separate so observing a queue never changes JASS event semantics. */
static uint32_t unit_order_event_id(cstring_t order) {
    return G_OrderId(order);
}

/* Both GetUnitCurrentOrder and the optional observer API use execution
 * state. The last issued event can instead refer to a queued or completed
 * command; it remains available independently through GetIssuedOrderId. */
static unitOrder_t active_unit_orders[MAX_ENTITIES];
static uint32_t active_order_source_spawn_times[MAX_ENTITIES];

static bool unit_active_order_lifetime_valid(edict_t const *self) {
    return self && self->inuse && self->s.number >= 0 && self->s.number < globals.num_edicts &&
           globals.edicts + self->s.number == self &&
           active_order_source_spawn_times[self->s.number] == self->spawn_time;
}

void G_SetActiveUnitOrder(edict_t *self, unitOrder_t const *order) {
    if (!self || !order || self->s.number < 0 || self->s.number >= MAX_ENTITIES) return;
    active_unit_orders[self->s.number] = *order;
    active_order_source_spawn_times[self->s.number] = self->spawn_time;
}

void G_ClearActiveUnitOrder(edict_t *self) {
    uint32_t number;
    if (!self || self->s.number < 0 || self->s.number >= MAX_ENTITIES) return;
    number = (uint32_t)self->s.number;
    memset(&active_unit_orders[number], 0, sizeof(active_unit_orders[number]));
    active_order_source_spawn_times[number] = 0;
}

static void unit_set_active_order(edict_t *self, cstring_t order, unitOrderTargetType_t target_type,
                                  vec2_t const *point, edict_t *target, uint32_t issuer_player,
                                  float group_speed) {
    unitOrder_t *active;
    uint32_t number;
    if (!self || !order || self->s.number < 0 || self->s.number >= MAX_ENTITIES) return;
    number = (uint32_t)self->s.number;
    active = &active_unit_orders[number];
    memset(active, 0, sizeof(*active));
    snprintf(active->order, sizeof(active->order), "%s", order);
    active->target_type = target_type;
    active->issuer_player = issuer_player;
    active->group_speed = group_speed;
    if (point) active->point = *point;
    if (target && target->inuse && target->s.number < globals.num_edicts &&
        globals.edicts + target->s.number == target) {
        active->target_number = target->s.number;
        active->target_spawn_time = target->spawn_time;
    }
    active_order_source_spawn_times[number] = self->spawn_time;
}

bool G_GetActiveUnitOrder(edict_t const *self, unitOrder_t *out) {
    if (out) memset(out, 0, sizeof(*out));
    if (!out || !unit_active_order_lifetime_valid(self) || !active_unit_orders[self->s.number].order[0])
        return false;
    *out = active_unit_orders[self->s.number];
    return true;
}

bool G_GetQueuedUnitOrder(edict_t const *self, uint32_t index, unitOrder_t *out) {
    uint32_t slot;
    if (out) memset(out, 0, sizeof(*out));
    if (!self || !self->orders || !out || index >= self->orders->queue.count || index >= MAX_UNIT_ORDER_QUEUE) return false;
    slot = (self->orders->queue.head + index) % MAX_UNIT_ORDER_QUEUE;
    *out = self->orders->queue.entries[slot];
    return out->order[0] != '\0';
}

static bool unit_issued_order_lifetime_valid(edict_t const *self) {
    return self && self->inuse && self->s.number < globals.num_edicts &&
           globals.edicts + self->s.number == self &&
           issued_order_source_spawn_times[self->s.number] == self->spawn_time;
}

void G_ClearIssuedOrderState(edict_t *self) {
    uint32_t number;

    if (!self || self->s.number >= MAX_ENTITIES) return;
    number = self->s.number;
    issued_order_ids[number] = 0;
    issued_order_source_spawn_times[number] = 0;
    issued_order_points[number] = (vec2_t){ 0.0f, 0.0f };
    issued_order_point_valid[number] = false;
    issued_order_target_numbers[number] = 0;
    issued_order_target_spawn_times[number] = 0;
    issued_order_target_valid[number] = false;
    G_ClearActiveUnitOrder(self);
}

uint32_t G_GetIssuedOrderId(edict_t const *self) {
    if (!unit_issued_order_lifetime_valid(self)) return 0;
    return issued_order_ids[self->s.number];
}

bool G_GetIssuedOrderPoint(edict_t const *self, vec2_t *point) {
    if (point) *point = (vec2_t){ 0.0f, 0.0f };
    if (!point || !unit_issued_order_lifetime_valid(self) ||
        !issued_order_point_valid[self->s.number]) return false;
    *point = issued_order_points[self->s.number];
    return true;
}

edict_t *G_GetIssuedOrderTarget(edict_t const *self) {
    uint32_t number;
    edict_t *target;

    if (!unit_issued_order_lifetime_valid(self) ||
        !issued_order_target_valid[self->s.number]) return NULL;
    number = issued_order_target_numbers[self->s.number];
    if (number >= globals.num_edicts) return NULL;
    target = globals.edicts + number;
    if (!target->inuse || target->spawn_time != issued_order_target_spawn_times[self->s.number]) {
        return NULL;
    }
    return target;
}

void G_PublishIssuedPointOrder(edict_t *self, uint32_t order_id, vec2_t const *point,
                               uint32_t issuer_player, cstring_t debug_order) {
    if (!self || self->s.number >= MAX_ENTITIES || !point) return;
    issued_order_ids[self->s.number] = order_id;
    issued_order_source_spawn_times[self->s.number] = self->spawn_time;
    issued_order_target_valid[self->s.number] = false;
    issued_order_points[self->s.number] = *point;
    issued_order_point_valid[self->s.number] = true;
    if (WC3_TUTORIAL_DEBUG_ENABLED()) {
        fprintf(stderr,
                "WC3_QUEST_ORDER publish event=POINT player=%u unit=%u id=%.4s order=\"%s\" order_id=%u point=(%.1f,%.1f)\n",
                (unsigned)issuer_player, (unsigned)self->s.number,
                (cstring_t)&self->class_id, debug_order ? debug_order : "",
                (unsigned)order_id, point->x, point->y);
    }
    G_PublishEvent(self, EVENT_PLAYER_UNIT_ISSUED_POINT_ORDER);
    G_PublishEvent(self, EVENT_UNIT_ISSUED_POINT_ORDER);
}

void G_PublishIssuedImmediateOrder(edict_t *self, uint32_t order_id,
                                   uint32_t issuer_player, cstring_t debug_order) {
    if (!self || self->s.number >= MAX_ENTITIES) return;
    issued_order_ids[self->s.number] = order_id;
    issued_order_source_spawn_times[self->s.number] = self->spawn_time;
    issued_order_target_valid[self->s.number] = false;
    issued_order_point_valid[self->s.number] = false;
    G_PublishEvent(self, EVENT_PLAYER_UNIT_ISSUED_ORDER);
    G_PublishEvent(self, EVENT_UNIT_ISSUED_ORDER);
}

static void unit_publish_target_order(edict_t *self, cstring_t order,
                                      edict_t *target, uint32_t issuer_player) {
    uint32_t const order_id = unit_order_event_id(order);

    if (!self || self->s.number >= MAX_ENTITIES) return;
    issued_order_ids[self->s.number] = order_id;
    issued_order_source_spawn_times[self->s.number] = self->spawn_time;
    issued_order_point_valid[self->s.number] = false;
    issued_order_target_valid[self->s.number] = false;
    if (target && target->s.number < globals.num_edicts &&
        globals.edicts + target->s.number == target) {
        issued_order_target_numbers[self->s.number] = target->s.number;
        issued_order_target_spawn_times[self->s.number] = target->spawn_time;
        issued_order_target_valid[self->s.number] = true;
    }
    if (WC3_TUTORIAL_DEBUG_ENABLED()) {
        fprintf(stderr,
                "WC3_QUEST_ORDER publish event=TARGET player=%u unit=%u id=%.4s order=\"%s\" order_id=%u target=%u target_id=%.4s\n",
                (unsigned)issuer_player, (unsigned)self->s.number,
                (cstring_t)&self->class_id, order ? order : "",
                (unsigned)order_id, target ? (unsigned)target->s.number : 0u,
                target ? (cstring_t)&target->class_id : "----");
    }
    G_PublishEventWithSource(self, EVENT_PLAYER_UNIT_ISSUED_TARGET_ORDER, target);
    G_PublishEventWithSource(self, EVENT_UNIT_ISSUED_TARGET_ORDER, target);
}

bool G_UnitHasActiveOrder(edict_t const *self) {
    return self && self->currentmove && self->currentmove->proc != NULL &&
           !move_is_terminal_hold(self);
}

bool G_QueueUnitOrder(edict_t *self, cstring_t order, unitOrderTargetType_t target_type,
                      vec2_t const *point, edict_t *target, uint32_t issuer_player,
                      float group_speed, uint32_t order_id) {
    unitOrderQueue_t *queue;
    unitOrder_t *queued;
    uint32_t slot;

    if (!self || !unit_order_name_valid(order)) return false;
    G_InitUnitOrders(self);
    queue = &self->orders->queue;
    if (queue->count >= MAX_UNIT_ORDER_QUEUE) return false;
    slot = (queue->head + queue->count) % MAX_UNIT_ORDER_QUEUE;
    queued = &queue->entries[slot];
    memset(queued, 0, sizeof(*queued));
    snprintf(queued->order, sizeof(queued->order), "%s", order);
    queued->target_type = target_type;
    queued->issuer_player = issuer_player;
    queued->order_id = order_id;
    queued->group_speed = group_speed;
    if (point) queued->point = *point;
    if (target) {
        uint32_t const number = target->s.number;
        if (number >= globals.num_edicts || globals.edicts + number != target) return false;
        queued->target_number = number;
        queued->target_spawn_time = target->spawn_time;
    }
    queue->count++;
    return true;
}

static bool unit_queue_pop(edict_t *self, unitOrder_t *out) {
    unitOrderQueue_t *queue;

    if (!self || !self->orders || !out) return false;
    queue = &self->orders->queue;
    if (!queue->count) return false;
    *out = queue->entries[queue->head];
    memset(&queue->entries[queue->head], 0, sizeof(queue->entries[queue->head]));
    queue->head = (queue->head + 1) % MAX_UNIT_ORDER_QUEUE;
    queue->count--;
    if (!queue->count) queue->head = 0;
    return true;
}

void G_ClearUnitOrderQueue(edict_t *self) {
    unitOrderQueue_t *queue;

    if (!self || !self->orders) return;
    /* Called by unqueued replacement/Stop/death, not by FIFO activation. */
    self->orders->patrol_resume_pending = false;
    self->orders->failed_chase_target = NULL;
    self->orders->chase_unreachable_since = 0;
    queue = &self->orders->queue;
    FOR_LOOP(i, queue->count) {
        uint32_t const slot = (queue->head + i) % MAX_UNIT_ORDER_QUEUE;
        S_UnitQueuedOrderEvent(self, &queue->entries[slot], A_QUEUE_ORDER_CANCEL);
    }
    memset(queue, 0, sizeof(*queue));
}

uint32_t G_UnitQueuedOrderCount(edict_t const *self) {
    return self && self->orders ? self->orders->queue.count : 0;
}

static bool unit_issueorder_now(edict_t *self, cstring_t order, vec2_t const *point, float group_speed);

/* Inside an ordinary mine only. Queue an already validated command instead
 * of switching the worker's uninterruptible mining move or grant timing.
 * Non-Shift replacements remove older successors only after validation. */
static bool unit_defer_goldmine_order(edict_t *self, cstring_t order,
                                       unitOrderTargetType_t type, vec2_t const *point,
                                       edict_t *target, bool queue, uint32_t issuer,
                                       float speed) {
    if (!self || !self->orders || !S_GoldMineWorkerIsInside(self)) return false;
    if (queue && G_UnitQueuedOrderCount(self) >= MAX_UNIT_ORDER_QUEUE) return false;
    if (!queue) G_ClearUnitOrderQueue(self);
    return G_QueueUnitOrder(self, order, type, point, target, issuer, speed, 0);
}

static bool unit_issuetargetorder_now(edict_t *self, cstring_t order, edict_t *target) {
    if (!self || !order || !target) return false;
    if (M_IsDead(self)) return false;
    if (S_GoldMineWorkerIsInside(self)) return false;

    self->orders->holding_position = false;
    if (!strcmp(order, "harvest")) {
        if (S_HarvestCanGold(self) && S_GoldMineCanHarvest(target))
            return harvest_gold_order(self, target);
        if (S_HarvestCanLumber(self) && target->targtype == TARG_TREE && !M_IsDead(target)) {
            harvest_start(self, target);
            return true;
        }
        return false;
    }
    if (!strcmp(order, "repair")) {
        return S_OrderRepair(self, target, 0);
    }
    if (!strcmp(order, "smart")) {
        if (G_IsItem(target)) {
            return G_OrderPickupItem(self, target);
        }
        {
            abilityOrderResult_t const result = S_UnitIssuedTargetOrder(self, order, target);
            if (result != ABILITY_ORDER_UNHANDLED) return result == ABILITY_ORDER_ACCEPTED;
        }
        if (G_ActorHasSkill(self, "Aaha") && G_ActorHasSkill(target, "Abgm")) {
            return S_AcolyteHarvestOrder(self, target);
        }
        if (S_HarvestCanGold(self) && S_GoldMineCanHarvest(target)) {
            return harvest_gold_order(self, target);
        }
        if (S_HarvestCanLumber(self) && target->targtype == TARG_TREE) {
            harvest_start(self, target);
            return true;
        }
        if ((S_HarvestCanLumber(self) || S_HarvestCanGold(self)) &&
            (self->harvest ? self->harvest->lumber : 0) > 0 && harvest_lumber_return_to(self, target))
            return true;
        if ((S_HarvestCanLumber(self) || S_HarvestCanGold(self)) &&
            (self->harvest ? self->harvest->gold : 0) > 0 && harvest_gold_return_to(self, target))
            return true;
        /* Smart/right-click only force-attacks ordinary breakable debris.
         * Other destructable classes require the explicit Attack command, and
         * every destructable must be allowed by the unit weapon target mask. */
        if (G_IsDestructable(target)) {
            if (S_UnitPolymorphed(self) || !G_DestructableAcceptsSmartAttack(self, target)) {
                return false;
            }
            return S_OrderAttack(self, target);
        }
        /* Target-owned Smart interactions run before relation-based attack/follow
         * fallback. The target ability owns validation and any persistent move. */
        if (S_UnitTargetAbilityOrder(target, self, order)) return true;
        if (unit_smart_target_is_enemy(self, target)) {
            if (S_UnitPolymorphed(self)) return false;
            return S_OrderAttack(self, target);
        }
        /* Friendly transports, including Orc Burrows, consume Smart as a
         * boarding order when this unit satisfies their cargo restrictions. */
        if (S_CargoOrderBoard(self, target)) {
            return true;
        }
        if (S_RepairSmart(self, target)) {
            return true;
        }
        if ((target->svflags & SVF_MONSTER) && unit_smart_target_is_followable(self, target)) {
            order_follow(self, target);
            return self->orders->follow_target == target;
        }
        return unit_issueorder_now(self, "move", &target->s.origin2, 0.0f);
    }
    if (!strcmp(order, "move") && (target->svflags & SVF_MONSTER)) {
        order_follow(self, target);
        return self->orders->follow_target == target;
    }
    if (!strcmp(order, "attack")) {
        if (S_UnitPolymorphed(self)) return false;
        if (G_IsDestructable(target) && !G_DestructableCanBeAttackedBy(self, target)) {
            return false;
        }
        return S_OrderAttack(self, target);
    }
    if (!strcmp(order, "militia") || !strcmp(order, "militiaoff")) {
        return S_MilitiaTargetOrder(self, order, target);
    }
    /* Authored unit-target abilities own their concrete order strings. Smart
     * dispatches here earlier so it can precede generic harvesting/following;
     * explicit orders such as Entangle arrive here after built-in commands. */
    {
        abilityOrderResult_t const result = S_UnitIssuedTargetOrder(self, order, target);
        if (result != ABILITY_ORDER_UNHANDLED) return result == ABILITY_ORDER_ACCEPTED;
    }
    return false;
}

static bool unit_issueorder_now(edict_t *self, cstring_t order, vec2_t const *point, float group_speed) {
    vec2_t target;
    edict_t *waypoint;

    if (!self || !order || !point) return false;
    if (M_IsDead(self)) return false;
    if (S_GoldMineWorkerIsInside(self)) return false;
    /* Attack Ground is an artillery firing order, not movement. Keep the exact
     * clicked point and allow immobile artillery to accept it. */
    if (!strcmp(order, "attackground")) return S_OrderAttackGround(self, point);
    if (self->aiflags & AI_IMMOBILE) return false;
    if ((!strcmp(order, "smart") || !strcmp(order, "move")) && !S_UnitCanTranslate(self)) return false;
    if (!strcmp(order, "attack") && S_UnitPolymorphed(self)) return false;

    target = *point;
    if (!G_UnitHasFlag(self, UNIT_FLAG_NO_PATHING))
        CM_ClosestPathablePointForRadiusFlags(point, self->collision, M_UnitStaticPathingFlags(self), &target);
    waypoint = Waypoint_add(&target);
    if (!waypoint) return false;
    if (!strcmp(order, "patrol")) {
        order_patrol(self, waypoint);
        return true;
    }
    self->orders->holding_position = false;
    if (!strcmp(order, "smart") || !strcmp(order, "move")) {
        order_move(self, waypoint);
        self->movement->group_speed = group_speed;
        return true;
    }
    if (!strcmp(order, "attack")) {
        order_attackmove(self, waypoint);
        return true;
    }
    return false;
}

bool G_IssueUnitTargetOrder(edict_t *self, cstring_t order, edict_t *target,
                            bool queue, uint32_t issuer_player) {
    if (!self || !order || !target || !target->inuse || !unit_order_name_valid(order)) {
        return false;
    }
    if (!S_ManaFlareAllowsOrder(self, order)) return false;
    if (M_IsDead(self) || G_BuildingUpgradeActive(self) || !S_AncientCanReceiveOrder(self)) {
        return false;
    }
    /* Rally is producer metadata rather than an interruptible unit behavior. */
    if (!strcmp(order, "setrally") || (!strcmp(order, "smart") && G_UnitHasRally(self))) {
        if (!queue) G_ClearUnitOrderQueue(self);
        return G_SetRallyEntity(self, target);
    }
    if (S_GoldMineWorkerIsInside(self)) {
        /* Only known safe movement/resource orders can be admitted while the
         * miner is hidden. Spells, item pickup, construction and arbitrary
         * Smart ability dispatch still require immediate validation. */
        bool const harvest = !strcmp(order, "harvest") || !strcmp(order, "smart");
        bool const resource = (S_HarvestCanGold(self) && S_GoldMineCanHarvest(target)) ||
            (S_HarvestCanLumber(self) && target->targtype == TARG_TREE && !M_IsDead(target));
        bool const follow = !strcmp(order, "move") && (target->svflags & SVF_MONSTER) &&
            S_UnitCanTranslate(self);
        if ((!harvest || !resource) && !follow) return false;
        if (!unit_defer_goldmine_order(self, order, UNIT_ORDER_TARGET_ENTITY,
                                      NULL, target, queue, issuer_player, 0.0f)) return false;
        unit_publish_target_order(self, order, target, issuer_player);
        return true;
    }
    if (!strcmp(order, "harvest")) {
        /* Shift-Harvest uses the same validated, generation-guarded FIFO as
         * Smart. It must never interrupt a still-active resource phase. */
        bool const valid = (G_ActorHasSkill(self, "Awha") && G_ActorHasSkill(target, "Aegm")) ||
            (G_ActorHasSkill(self, "Aaha") && G_ActorHasSkill(target, "Abgm")) ||
            (S_HarvestCanGold(self) && S_GoldMineCanHarvest(target)) ||
            (S_HarvestCanLumber(self) && target->targtype == TARG_TREE && !M_IsDead(target));
        if (!valid) return false;
        if (queue && G_UnitHasActiveOrder(self) &&
            (S_HarvestCanGold(self) || S_HarvestCanLumber(self))) {
            bool const accepted = G_QueueUnitOrder(self, order, UNIT_ORDER_TARGET_ENTITY,
                                                   NULL, target, issuer_player, 0.0f, 0);
            if (accepted) unit_publish_target_order(self, order, target, issuer_player);
            return accepted;
        }
        bool accepted = false;
        if (G_ActorHasSkill(self, "Awha") && G_ActorHasSkill(target, "Aegm"))
            accepted = S_CargoOrderBoard(self, target);
        else if (G_ActorHasSkill(self, "Aaha") && G_ActorHasSkill(target, "Abgm"))
            accepted = S_AcolyteHarvestOrder(self, target);
        else if (S_HarvestCanGold(self) && S_GoldMineCanHarvest(target))
            accepted = harvest_gold_order(self, target);
        else if (S_HarvestCanLumber(self) && target->targtype == TARG_TREE && !M_IsDead(target)) {
            harvest_start(self, target);
            accepted = true;
        }
        if (accepted) {
            if (!queue) G_ClearUnitOrderQueue(self);
            G_CreepGuardExplicitOrder(self);
            S_UnitAbilityOrderAccepted(self, order);
            unit_set_active_order(self, order, UNIT_ORDER_TARGET_ENTITY, NULL, target, issuer_player, 0.0f);
            unit_publish_target_order(self, order, target, issuer_player);
        }
        return accepted;
    }
    {
        uint32_t const spell_code = unit_spell_code_for_order(self, order);
        if (spell_code) {
            bool accepted;
            /* Shift-queued spell casts need a spell-aware queue entry with a
             * stable target snapshot. Leave that unsupported rather than
             * silently enqueueing them as movement orders. */
            if (queue) return false;
            G_ClearUnitOrderQueue(self);
            accepted = S_IssueUnitTargetSpell(self, spell_code, target);
            if (accepted) {
                G_CreepGuardExplicitOrder(self);
                S_UnitAbilityOrderAccepted(self, order);
                unit_set_active_order(self, order, UNIT_ORDER_TARGET_ENTITY, NULL, target, issuer_player, 0.0f);
                unit_publish_target_order(self, order, target, issuer_player);
            }
            return accepted;
        }
    }
    if (strcmp(order, "smart") && strcmp(order, "move") && strcmp(order, "attack") &&
        strcmp(order, "repair") && strcmp(order, "harvest") && strcmp(order, "militia") && strcmp(order, "militiaoff")) {
        /* Both immediate and queued target orders need an owner. Reject
         * unhandled shapes before dropping the FIFO, Patrol resume or Hold. */
        if (!FindAbilityByOrder(order)) return false;
    }

    if (queue && G_UnitHasActiveOrder(self)) {
        bool const accepted = G_QueueUnitOrder(self, order, UNIT_ORDER_TARGET_ENTITY, NULL, target,
                                               issuer_player, 0.0f, 0);
        if (accepted) {
            unit_publish_target_order(self, order, target, issuer_player);
        }
        return accepted;
    }
    /* Direct script orders bypass the Move menu. Check the same eligibility
     * as order_follow before clearing Hold/FIFO: a retained leader pointer
     * alone cannot prove a new order succeeded after that leader died. */
    if (!strcmp(order, "move") && (target->svflags & SVF_MONSTER) &&
        !G_CanStartUnitFollow(self, target)) return false;
    if (!queue) G_ClearUnitOrderQueue(self);
    {
        bool const accepted = unit_issuetargetorder_now(self, order, target);
        if (accepted) {
            G_CreepGuardExplicitOrder(self);
            S_UnitAbilityOrderAccepted(self, order);
            unit_set_active_order(self, order, UNIT_ORDER_TARGET_ENTITY, NULL, target, issuer_player, 0.0f);
            unit_publish_target_order(self, order, target, issuer_player);
        }
        return accepted;
    }
}

static void unit_set_queued_group_move(edict_t *self, uint32_t group_move_id,
                                       vec2_t const *group_goal) {
    if (!group_goal) return;
    unitOrderQueue_t *fifo = &self->orders->queue;
    unitOrder_t *entry = &fifo->entries[(fifo->head + fifo->count - 1) % MAX_UNIT_ORDER_QUEUE];
    entry->group_move_id = group_move_id;
    entry->group_goal = *group_goal;
}

static bool unit_issue_point_order(edict_t *self, cstring_t order, vec2_t const *point,
                           bool queue, uint32_t issuer_player, float group_speed,
                                   uint32_t group_move_id, vec2_t const *group_goal) {
    /* The path and queue use the member's slot. An issued-order trigger
     * observes the actual command point, before formation offsets. */
    vec2_t const *issued_point = group_goal ? group_goal : point;
    if (!self || !order || !point || !unit_order_name_valid(order)) return false;
    if (!S_ManaFlareAllowsOrder(self, order)) return false;
    if (M_IsDead(self) || G_BuildingUpgradeActive(self) || !S_AncientCanReceiveOrder(self)) return false;
    /* Rally-point changes are metadata and apply immediately even when Shift is down. */
    if (!strcmp(order, "setrally") || (!strcmp(order, "smart") && G_UnitHasRally(self))) {
        bool accepted;
        if (!queue) G_ClearUnitOrderQueue(self);
        accepted = G_SetRallyPoint(self, point);
        if (accepted) {
            G_PublishIssuedPointOrder(self, unit_order_event_id(order), issued_point,
                                      issuer_player, order);
        }
        return accepted;
    }
    if (S_GoldMineWorkerIsInside(self)) {
        /* A point order can be legally admitted while its physical execution
         * is deferred until after the current mine interval. */
        if ((strcmp(order, "move") && strcmp(order, "smart") &&
             strcmp(order, "patrol") && strcmp(order, "attack")) ||
            !S_UnitCanTranslate(self) || (self->aiflags & AI_IMMOBILE) ||
            (!strcmp(order, "attack") && S_UnitPolymorphed(self))) return false;
        if (!unit_defer_goldmine_order(self, order, UNIT_ORDER_TARGET_POINT,
                                      point, NULL, queue, issuer_player, group_speed)) return false;
        unit_set_queued_group_move(self, group_move_id, group_goal);
        G_PublishIssuedPointOrder(self, unit_order_event_id(order), issued_point, issuer_player, order);
        return true;
    }
    {
        uint32_t const spell_code = unit_spell_code_for_order(self, order);
        if (spell_code) {
            bool accepted;
            if (queue) return false;
            G_ClearUnitOrderQueue(self);
            accepted = S_IssuePointTargetSpell(self, spell_code, point);
            if (accepted) {
                G_CreepGuardExplicitOrder(self);
                S_UnitAbilityOrderAccepted(self, order);
                unit_set_active_order(self, order, UNIT_ORDER_TARGET_POINT, point, NULL, issuer_player, group_speed);
                G_PublishIssuedPointOrder(self, unit_order_event_id(order), issued_point,
                                          issuer_player, order);
            }
            return accepted;
        }
    }
    if ((self->aiflags & AI_IMMOBILE) && strcmp(order, "attackground")) return false;
    if (strcmp(order, "smart") && strcmp(order, "move") && strcmp(order, "attack") &&
        strcmp(order, "patrol") &&
        strcmp(order, "attackground")) return false;

    if (queue && G_UnitHasActiveOrder(self)) {
        bool const accepted = G_QueueUnitOrder(self, order, UNIT_ORDER_TARGET_POINT, point, NULL,
                                               issuer_player, group_speed, 0);
        if (accepted) {
            unit_set_queued_group_move(self, group_move_id, group_goal);
            G_PublishIssuedPointOrder(self, unit_order_event_id(order), issued_point,
                                      issuer_player, order);
        }
        return accepted;
    }
    if (!queue) G_ClearUnitOrderQueue(self);
    {
        bool const accepted = unit_issueorder_now(self, order, point, group_speed);
        if (accepted) {
            G_CreepGuardExplicitOrder(self);
            S_UnitAbilityOrderAccepted(self, order);
            unit_set_active_order(self, order, UNIT_ORDER_TARGET_POINT, point, NULL, issuer_player, group_speed);
            if (self->movement && group_goal) {
                self->movement->group_move_id = group_move_id;
                self->movement->group_goal = *group_goal;
                self->movement->group_speed_checked = false;
            }
            G_PublishIssuedPointOrder(self, unit_order_event_id(order), issued_point,
                                      issuer_player, order);
        }
        return accepted;
    }
}

bool G_IssueUnitPointOrder(edict_t *self, cstring_t order, vec2_t const *point,
                           bool queue, uint32_t issuer_player, float group_speed) {
    return unit_issue_point_order(self, order, point, queue, issuer_player,
                                  group_speed, 0, NULL);
}

bool G_IssueGroupSmartOrder(edict_t *self, vec2_t const *slot, bool queue,
                            uint32_t issuer_player, float group_speed,
                            uint32_t group_move_id, vec2_t const *group_goal) {
    return group_goal && unit_issue_point_order(self, "smart", slot, queue, issuer_player,
                                               group_speed, group_move_id, group_goal);
}

bool G_IssueGroupMoveOrder(edict_t *self, vec2_t const *slot, bool queue,
                           uint32_t issuer_player, float group_speed,
                           uint32_t group_move_id, vec2_t const *group_goal) {
    return group_goal && unit_issue_point_order(self, "move", slot, queue, issuer_player,
                                               group_speed, group_move_id, group_goal);
}

static bool unit_start_next_queued_order(edict_t *self) {
    unitOrder_t queued;

    if (!self || M_IsDead(self) || !S_AncientCanReceiveOrder(self)) return false;
    while (unit_queue_pop(self, &queued)) {
        if (queued.target_type == UNIT_ORDER_TARGET_POINT) {
            if (unit_issueorder_now(self, queued.order, &queued.point, queued.group_speed)) {
                if ((!strcmp(queued.order, "move") || !strcmp(queued.order, "smart")) && self->movement) {
                    self->movement->group_move_id = queued.group_move_id;
                    self->movement->group_goal = queued.group_goal;
                    self->movement->group_speed_checked = false;
                }
                S_UnitAbilityOrderAccepted(self, queued.order);
                unit_set_active_order(self, queued.order, queued.target_type, &queued.point,
                                      queued.target_type == UNIT_ORDER_TARGET_ENTITY ? globals.edicts + queued.target_number : NULL,
                                      queued.issuer_player, queued.group_speed);
                return true;
            }
        } else if (queued.target_type == UNIT_ORDER_TARGET_ENTITY) {
            edict_t *target;
            if (queued.target_number >= globals.num_edicts) continue;
            target = globals.edicts + queued.target_number;
            if (!target->inuse || target->spawn_time != queued.target_spawn_time) continue;
            if (unit_issuetargetorder_now(self, queued.order, target)) {
                S_UnitAbilityOrderAccepted(self, queued.order);
                unit_set_active_order(self, queued.order, queued.target_type, &queued.point,
                                      queued.target_type == UNIT_ORDER_TARGET_ENTITY ? globals.edicts + queued.target_number : NULL,
                                      queued.issuer_player, queued.group_speed);
                return true;
            }
        } else if (queued.target_type == UNIT_ORDER_TARGET_NONE) {
            if (!strcmp(queued.order, "returnresources")) {
                if (S_HarvestIssueReturnResources(self)) {
                    S_UnitAbilityOrderAccepted(self, queued.order);
                    unit_set_active_order(self, queued.order, UNIT_ORDER_TARGET_NONE,
                                          NULL, NULL, queued.issuer_player, 0.0f);
                    return true;
                }
                continue; /* cargo/drop-off no longer permits Return */
            }
            if (!strcmp(queued.order, "stop")) {
                G_ClearActiveUnitOrder(self);
                order_stop_queued(self);
                return true;
            }
            if (!strcmp(queued.order, "holdposition")) {
                if (!S_HoldPositionQueued(self)) return false;
                G_SetActiveUnitOrder(self, &queued);
                return true;
            }
            if (S_UnitQueuedOrderEvent(self, &queued, A_QUEUE_ORDER_START)) return true;
        } else if (S_UnitQueuedOrderEvent(self, &queued, A_QUEUE_ORDER_START)) return true;
    }
    return false;
}

/* A queued order takes creep-guard ownership when it starts, not when it is
 * accepted: until then the running auto-acquired attack stays leashed. */
bool G_UnitStartNextQueuedOrder(edict_t *self) {
    bool const started = unit_start_next_queued_order(self);
    if (started) G_CreepGuardExplicitOrder(self);
    else G_ClearActiveUnitOrder(self);
    return started;
}

bool unit_issuetargetorder(edict_t *self, cstring_t order, edict_t *target) {
    if (G_BuildingUpgradeActive(self) || !S_AncientCanReceiveOrder(self)) return false;
    /* The JASS target form of Patrol can degrade to its point form. A
     * non-ally is never an imitation target. Only handle the known two-leg
     * case here; neither an allied imitation nor a short no-leg command is
     * an ordinary waypoint. Leave native entity/Shift dispatch untouched. */
    if (order && !strcmp(order, "patrol") && !FindAbilityByOrder(order) &&
        G_UnitIsWorldActive(self) && G_UnitIsWorldActive(target) &&
        !G_IsDeferredFree(self) && !G_IsDeferredFree(target) &&
        (self->s.flags & EF_UNIT) && (target->s.flags & EF_UNIT) &&
        (self->svflags & SVF_MONSTER) && (target->svflags & SVF_MONSTER) &&
        !((self->svflags | target->svflags) & SVF_NOCLIENT) &&
        !((self->s.renderfx | target->s.renderfx) & RF_HIDDEN) &&
        self->s.player < MAX_PLAYERS && target->s.player < MAX_PLAYERS &&
        self->orders && !M_IsDead(self) && !M_IsDead(target) &&
        !G_PlayerTreatsPlayerAsAlly(self->s.player, target->s.player) &&
        S_UnitCanTranslate(self) && !S_GoldMineWorkerIsInside(self)) {
        vec2_t const point = target->s.origin2;
        vec2_t const delta = Vector2_sub(&point, &self->s.origin2);
        float const distance_sq = Vector2_lengthsq(&delta);
        if (isfinite(distance_sq) && distance_sq >= 100.0f * 100.0f)
            return unit_issueorder(self, order, &point);
    }
    return G_IssueUnitTargetOrder(self, order, target, false,
                                  self ? self->s.player : 0);
}

bool unit_issueorder(edict_t *self, cstring_t order, vec2_t const *point) {
    if (G_BuildingUpgradeActive(self)) return false;
    return G_IssueUnitPointOrder(self, order, point, false,
                                 self ? self->s.player : 0, 0.0f);
}

/* Rebind an existing edict to another WC3 unit type while retaining its
 * authoritative identity and runtime ownership.  Transformation abilities
 * use this instead of CreateUnit/RemoveUnit so JASS handles, selection, and
 * trigger references keep pointing at the same unit. */
bool G_TransformUnitType(edict_t *unit, uint32_t type) {
    gameClient_t *client;
    float health_ratio, mana_ratio, temporary_armor, temporary_health, temporary_mana;
    float temporary_attack1, temporary_attack2;
    doodadHero_t saved_hero;
    heroability_t saved_ranks[MAX_HERO_ABILITIES];
    UnitBalance_t const *source_balance;
    bool preserve_hero_progression;
    uint32_t old_flags;
    bool source_building, target_building;
    /* SP_SpawnUnit initializes guards for new entities; a morph is not a spawn.
     * Snapshot just the guard-owned fields, not the entire movement state. */
    vec2_t creep_guard_origin;
    uint32_t creep_guard_last_hit_ms, creep_guard_outside_ms;
    uint32_t creep_guard_return_retries, creep_guard_retry_at_ms;
    bool creep_guard_enabled;
    creepGuardPhase_t creep_guard_phase;

    if (!unit || !type || !G_UnitUI(type)->modelFile) return false;
    source_balance = unit->data.UnitBalance;
    preserve_hero_progression = G_UnitIsHero(unit);
    if (preserve_hero_progression) {
        saved_hero = unit->unit_state->hero;
        memcpy(saved_ranks, unit->unit_state->ranks, sizeof(saved_ranks));
    }
    source_building = G_UnitIsBuilding(unit->class_id);
    target_building = G_UnitIsBuilding(type);
    /* Keep pathing/lifecycle ownership coherent: morphs may stay within the
     * mobile-unit family or within the building family, but never cross it. */
    if (source_building != target_building) return false;
    health_ratio = unit->health.max_value > 0.0f ? unit->health.value / unit->health.max_value : 1.0f;
    mana_ratio = unit->mana.max_value > 0.0f ? unit->mana.value / unit->mana.max_value : 0.0f;
    temporary_armor = unit->unit_state->temporary_armor_bonus;
    temporary_health = unit->unit_state->temporary_health_bonus;
    temporary_mana = unit->unit_state->temporary_mana_bonus;
    temporary_attack1 = unit->unit_state->attack1.temporaryDamageBonus;
    temporary_attack2 = unit->unit_state->attack2.temporaryDamageBonus;
    old_flags = unit->s.flags;
    creep_guard_origin = unit->orders->creep_guard_origin;
    creep_guard_last_hit_ms = unit->orders->creep_guard_last_hit_ms;
    creep_guard_outside_ms = unit->orders->creep_guard_outside_ms;
    creep_guard_return_retries = unit->orders->creep_guard_return_retries;
    creep_guard_retry_at_ms = unit->orders->creep_guard_retry_at_ms;
    creep_guard_enabled = unit->orders->creep_guard_enabled;
    creep_guard_phase = unit->orders->creep_guard_phase;

    G_ClearUnitFood(unit);
    if (source_building && unit->pathtex) {
        gi.MemFree(unit->pathtex);
        unit->pathtex = NULL;
    }
    if (old_flags & EF_FOW_BLOCKER) G_FowMarkBlockersDirty();
    unit->class_id = unit->s.class_id = type;
    G_BindEntityData(unit);
    unit->s.flags &= ~(EF_BUILDING | EF_FOW_BLOCKER | EF_FOW_REVEALER);
    unit->aiflags &= ~(AI_FLYING | AI_IMMOBILE);
    unit->s.shadow = 0;
    memset(&unit->unit_state->attack1, 0, sizeof(unit->unit_state->attack1));
    memset(&unit->unit_state->attack2, 0, sizeof(unit->unit_state->attack2));
    unit->unit_state->permanent_armor_bonus = 0.0f;
    unit->unit_state->permanent_health_bonus = 0.0f;
    unit->unit_state->temporary_armor_bonus = 0.0f;
    unit->unit_state->temporary_health_bonus = 0.0f;
    unit->unit_state->temporary_mana_bonus = 0.0f;
    SP_SpawnUnit(unit);
    /* Spawn rebinding initializes the new type's base Hero state. A Hero
     * changing into another Hero form keeps its level, XP, learned abilities,
     * and non-level attribute bonuses, while level growth follows the target
     * form's UnitBalance row. */
    if (preserve_hero_progression && G_UnitIsHero(unit)) {
        UnitBalance_t const *target_balance = unit->data.UnitBalance;
        float const steps = (float)(saved_hero.level > 0 ? saved_hero.level - 1 : 0);
        int32_t const old_str_level = source_balance->strength + (int32_t)(steps * source_balance->strengthPerLevel);
        int32_t const old_agi_level = source_balance->agility + (int32_t)(steps * source_balance->agilityPerLevel);
        int32_t const old_int_level = source_balance->intelligence + (int32_t)(steps * source_balance->intelligencePerLevel);
        unit->unit_state->hero = saved_hero;
        unit->unit_state->hero.str = (uint32_t)MAX(0, target_balance->strength +
            (int32_t)(steps * target_balance->strengthPerLevel) + (int32_t)saved_hero.str - old_str_level);
        unit->unit_state->hero.agi = (uint32_t)MAX(0, target_balance->agility +
            (int32_t)(steps * target_balance->agilityPerLevel) + (int32_t)saved_hero.agi - old_agi_level);
        unit->unit_state->hero.intel = (uint32_t)MAX(0, target_balance->intelligence +
            (int32_t)(steps * target_balance->intelligencePerLevel) + (int32_t)saved_hero.intel - old_int_level);
        memcpy(unit->unit_state->ranks, saved_ranks, sizeof(saved_ranks));
        S_AuraProviderOwnershipChanged(unit);
        S_SyncHeroAttributeSkills(unit);
        G_RecomputeHeroStats(unit);
    }
    /* A transformation retains the same handle, owner, and guard post. Do not
     * silently recapture its current position or re-enable a disabled guard. */
    unit->orders->creep_guard_origin = creep_guard_origin;
    unit->orders->creep_guard_last_hit_ms = creep_guard_last_hit_ms;
    unit->orders->creep_guard_outside_ms = creep_guard_outside_ms;
    unit->orders->creep_guard_return_retries = creep_guard_return_retries;
    unit->orders->creep_guard_retry_at_ms = creep_guard_retry_at_ms;
    unit->orders->creep_guard_enabled = creep_guard_enabled;
    unit->orders->creep_guard_phase = creep_guard_phase;
    G_ApplyTemporaryMaxHealthBonus(unit, temporary_health);
    G_ApplyTemporaryMaxManaBonus(unit, temporary_mana);
    G_SetHealth(unit, MIN(unit->health.max_value, MAX(0.0f, unit->health.max_value * health_ratio)));
    /* A transform retains current mana proportion, including temporary
     * overcharge; ordinary mana regeneration will remove the excess. */
    unit->mana.value = MIN(WC3_MANA_OVERCHARGE_LIMIT * unit->mana.max_value, MAX(0.0f, unit->mana.max_value * mana_ratio));
    G_ApplyTemporaryArmorBonus(unit, temporary_armor);
    unit->unit_state->attack1.temporaryDamageBonus = temporary_attack1;
    unit->unit_state->attack2.temporaryDamageBonus = temporary_attack2;
    G_ActivateUnitFood(unit);
    unit->animation = NULL;
    gi.LinkEntity(unit);
    if (target_building) CM_BakeStaticObstacles();
    client = G_GetPlayerClientByNumber(unit->s.player);
    if (client && client->ps.number == unit->s.player) G_InvalidateCommands(client);
    G_InvalidateUnitInfoPanel(unit);
    G_InvalidateUnitPortrait(unit);
    G_InvalidateUnitShortcutsForUnit(unit);
    return true;
}

bool unit_issueimmediateorder(edict_t *self, cstring_t order) {
//    printf("%.4s %s\n", &self->class_id, order);
    if (!self || !order) {
        return false;
    }
    if (!S_AncientCanReceiveOrder(self)) return false;
    if (!S_ManaFlareAllowsOrder(self, order)) return false;
    if (G_BuildingUpgradeActive(self)) return false;
    if (M_IsDead(self)) return false;
    if (S_GoldMineWorkerIsInside(self)) {
        if (strcmp(order, "stop") && strcmp(order, "holdposition")) return false;
        if (!unit_defer_goldmine_order(self, order, UNIT_ORDER_TARGET_NONE,
                                      NULL, NULL, false, self->s.player, 0.0f)) return false;
        G_PublishIssuedImmediateOrder(self, G_OrderId(order), self->s.player, order);
        return true;
    }
    if (!strcmp(order, "returnresources")) {
        if (!S_HarvestIssueReturnResources(self)) return false;
        G_ClearUnitOrderQueue(self);
        G_CreepGuardExplicitOrder(self);
        S_UnitAbilityOrderAccepted(self, order);
        unit_set_active_order(self, order, UNIT_ORDER_TARGET_NONE, NULL, NULL, self->s.player, 0.0f);
        G_PublishIssuedImmediateOrder(self, G_OrderId(order), self->s.player, order);
        return true;
    }
    if (!strcmp(order, "stop")) {
        G_ClearUnitOrderQueue(self);
        order_stop(self);
        G_ClearActiveUnitOrder(self);
        G_CreepGuardExplicitOrder(self);
        S_UnitAbilityOrderAccepted(self, order);
        G_PublishIssuedImmediateOrder(self, G_OrderId(order), self->s.player, order);
        return true;
    }
    if (!strcmp(order, "holdposition")) {
        bool const accepted = S_HoldPosition(self);
        if (accepted) {
            G_CreepGuardExplicitOrder(self);
            S_UnitAbilityOrderAccepted(self, order);
            unit_set_active_order(self, order, UNIT_ORDER_TARGET_NONE, NULL, NULL, self->s.player, 0.0f);
            G_PublishIssuedImmediateOrder(self, G_OrderId(order), self->s.player, order);
        }
        return accepted;
    }
    ability_t const *ability = FindAbilityByOrder(order);
    if (ability) {
        /* Mana Flare remains the only permitted command while its status is
         * active. Pass the concrete ability code so S_AbilityMessage's
         * active-status gate does not mistake its on/off orders for another
         * ability (an order-only item previously had code == 0). */
        uint32_t code = (ability->proc == CAbilityManaFlare ||
                         ability->proc == CAbilityReplenishLife ||
                         ability->proc == CAbilityReplenishMana) ?
            unit_spell_code_for_order(self, order) : 0;
        abilityitem_t item = MAKE(abilityitem_t, .code = code, .ability = ability);
        abilityCall_t call = MAKE(abilityCall_t, .item = &item, .order = order);
        bool const accepted = S_AbilityMessage(self, A_ORDER, &call);
        if (accepted) {
            G_CreepGuardExplicitOrder(self);
            S_UnitAbilityOrderAccepted(self, order);
            unit_set_active_order(self, order, UNIT_ORDER_TARGET_NONE, NULL, NULL, self->s.player, 0.0f);
            G_PublishIssuedImmediateOrder(self, G_OrderId(order), self->s.player, order);
            return true;
        }
    }
    {
        uint32_t const spell_code = unit_spell_code_for_order(self, order);
        if (WC3_MISHA_DEBUG_ENABLED() && !strcmp(order, "spiritwolf")) {
            fprintf(stderr,
                    "WC3_MISHA order unit=%u id=%.4s player=%u order=%s ability=%.4s mana=%.1f/%.1f\n",
                    (unsigned)self->s.number, (cstring_t)&self->class_id,
                    (unsigned)self->s.player, order,
                    spell_code ? (cstring_t)&spell_code : "----",
                    self->mana.value, self->mana.max_value);
        }
        if (spell_code) {
            bool const accepted = S_CastNoTargetSpell(self, spell_code);
            if (WC3_MISHA_DEBUG_ENABLED() && !strcmp(order, "spiritwolf"))
                fprintf(stderr, "WC3_MISHA order-result unit=%u ability=%.4s accepted=%u mana=%.1f/%.1f\n",
                        (unsigned)self->s.number, (cstring_t)&spell_code,
                        (unsigned)accepted, self->mana.value, self->mana.max_value);
            if (accepted) {
                G_CreepGuardExplicitOrder(self);
                S_UnitAbilityOrderAccepted(self, order);
                unit_set_active_order(self, order, UNIT_ORDER_TARGET_NONE, NULL, NULL, self->s.player, 0.0f);
            G_PublishIssuedImmediateOrder(self, G_OrderId(order), self->s.player, order);
            }
            return accepted;
        }
    }
    if (!strcmp(order, "repairon")) {
        bool const accepted = S_SetRepairAutocast(self, true);
        if (accepted) G_PublishIssuedImmediateOrder(self, G_OrderId(order), self->s.player, order);
        return accepted;
    }
    if (!strcmp(order, "repairoff")) {
        bool const accepted = S_SetRepairAutocast(self, false);
        if (accepted) G_PublishIssuedImmediateOrder(self, G_OrderId(order), self->s.player, order);
        return accepted;
    }
    if (!strcmp(order, "autoharvestgold")) {
        bool const accepted = harvest_auto_start_gold(self);
        if (accepted) G_PublishIssuedImmediateOrder(self, G_OrderId(order), self->s.player, order);
        return accepted;
    }
    if (!strcmp(order, "autoharvestlumber")) {
        bool const accepted = harvest_auto_start_lumber(self);
        if (accepted) G_PublishIssuedImmediateOrder(self, G_OrderId(order), self->s.player, order);
        return accepted;
    }
    return false;
}

/* Create a new runtime unit; explicit JASS creation must not reuse a nearby
 * entity because ReplaceUnitBJ destroys the returned replacement handle. */
edict_t *unit_create(uint32_t player, uint32_t unitid, vec2_t const *location, float facing) {
    /* CreateUnit returns an immediately usable unit. SP_SpawnAtLocation's
     * presentation birth is for callers that own a spawn lifecycle; applying
     * it here left a stale birth wait behind the explicit stand transition. */
    edict_t *unit = SP_SpawnAtLocationNoBirth(unitid, player, location);
    if (!unit) {
        return NULL;
    }
    /* A Hero created by map JASS on a fresh mission starts ready to play.
     * Transition-carried Heroes use RestoreUnit, which applies their cached
     * health and mana after spawning and therefore keeps the carried values. */
    if (G_UnitIsHero(unit)) {
        unit->health.value = unit->health.max_value;
        unit->mana.value = unit->mana.max_value;
    }
    /* Warsmash CreateUnit delegates to createUnitSimple, which checks the
     * spawned unit against static pathing and nudges it to a legal point. */
    vec2_t position;
    if (G_FindUnitUnstuckPosition(unit, location, &position)) {
        unit->s.origin2 = position;
        unit->s.origin.x = position.x;
        unit->s.origin.y = position.y;
        M_CheckGround(unit);
        gi.LinkEntity(unit);
    } else fprintf(stderr, "WC3 CreateUnit: no legal spawn point for %c%c%c%c player %u at (%.1f, %.1f); retaining requested position\n",
                   unitid & 255, (unitid >> 8) & 255, (unitid >> 16) & 255, (unitid >> 24) & 255,
                   player, location->x, location->y);
    /* SP_SpawnUnit captured the requested location before the unstuck search.
     * Guard the actual final spawn point, not an obstructed requested point. */
    if (unit->orders->creep_guard_enabled)
        unit->orders->creep_guard_origin = unit->s.origin2;
    if (unit->stand) {
        unit->stand(unit);
    }
    unit->s.angle = facing * M_PI / 180;
    G_ActivateUnitFood(unit);
    G_PlayerScoreUnitTrained(unit); /* immediately entered play, not queued */
    G_BotUnitReady(unit);
    /* Maps send heroes from -ar/-st to their base with "enters playable area" triggers. Units made by
     * the map's own start-up code stay out, like the preload dummies it removes right away. */
    if (level.started) G_UnitEnteredWorld(unit);
    return unit;
}

edict_t *unit_createorfind(uint32_t player, uint32_t unitid, vec2_t const *location, float facing) {
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = &globals.edicts[i];
        if (ent->inuse && !M_IsDead(ent) && ent->class_id == unitid &&
            Vector2_distance(location, &ent->s.origin2) < 10)
        {
            G_SetUnitPlayer(ent, player);
            ent->s.angle = facing * M_PI / 180;
            G_ActivateUnitFood(ent);
            return ent;
        }
    }
    return unit_create(player, unitid, location, facing);
}

bool unit_additemtoslot(edict_t *edict, edict_t *item, uint32_t i) {
    return G_AddItemToSlot(edict, item, i);
}

bool unit_additem(edict_t *edict, edict_t *item) {
    return G_PickupItem(edict, item);
}

static int unit_timed_status_debug_level(void) {
    cstring_t value;

    value = gi.CvarString("wc3_timed_status_debug", "0");
    return value ? atoi(value) : 0;
}

static void unit_timed_status_log(cstring_t stage, edict_t const *ent, heroabilitystatus_t const *status) {
    char code[5] = { 0 };
    uint32_t now;
    int32_t remaining;

    if (unit_timed_status_debug_level() < 1 || !ent || !status ||
        !unit_statusshowstimedbar(status->code))
    {
        return;
    }
    now = G_Time();
    remaining = status->timestamp > now ? (int32_t)(status->timestamp - now) : 0;
    memcpy(code, &status->code, 4);
    fprintf(stderr,
            "WC3_TIMED_STATUS sim stage=%s unit=%u code=%s level=%u now=%u timestamp=%u duration_ms=%u remaining_ms=%ld fraction=%.4f\n",
            stage ? stage : "?", (unsigned)ent->s.number, code,
            (unsigned)status->level, (unsigned)now, (unsigned)status->timestamp,
            (unsigned)status->duration_ms, (long)remaining,
            unit_statusremainingfraction(status));
}

static bool unit_status_timedlife(uint32_t code) {
    return code == MAKEFOURCC('B', 'T', 'L', 'F');
}

bool unit_statusshowstimedbar(uint32_t code) {
    return code == MAKEFOURCC('B', 'T', 'L', 'F') ||
           code == MAKEFOURCC('B', 'm', 'i', 'l') ||
           code == MAKEFOURCC('B', 'H', 'a', 'v') ||
           code == MAKEFOURCC('B', 'E', 'm', 'e') ||
           code == MAKEFOURCC('B', 'O', 'h', 'x');
}

float unit_statusremainingfraction(heroabilitystatus_t const *status) {
    uint32_t now;

    if (!status || !status->level || !status->timestamp || !status->duration_ms) {
        return 0.0f;
    }
    now = G_Time();
    if (now >= status->timestamp) {
        return 0.0f;
    }
    return MIN(1.0f, (float)(status->timestamp - now) / (float)status->duration_ms);
}

heroabilitystatus_t const *unit_findtimedbarstatus(edict_t const *ent) {
    heroabilitystatus_t const *result = NULL;
    uint32_t now;

    if (!ent) return NULL;
    now = G_Time();
    FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t const *status = ent->unit_state->statuses + i;
        if (!status->level || !status->timestamp || !status->duration_ms) continue;
        if (status->timestamp <= now || !unit_statusshowstimedbar(status->code)) continue;
        /* Warsmash owns one timed-status slot; later qualifying buffs replace
         * earlier ones during status population. Preserve that deterministic
         * single-slot behavior using abilstatus[] order. */
        result = status;
    }
    return result;
}

float G_UnitArmorValue(edict_t const *ent) {
    float armor;

    if (!ent) return 0.0f;
    armor = ent->unit_state ? ent->unit_state->armor_value : 0;

    /* Bdef is the stock Scroll of Protection status. Keep the authored armor
     * amount in AbilityData (AIda/DataA) rather than baking it into the unit or
     * status record; status expiry then removes the bonus automatically from
     * both combat and HUD calculations without adding save-state fields. */
    FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t const *status = ent->unit_state->statuses + i;
        if (status->level && status->code == MAKEFOURCC('B', 'd', 'e', 'f')) {
            armor += G_AbilityLevel(MAKEFOURCC('A', 'I', 'd', 'a'), status->level)->data[0].number;
        }
    }
    return armor + unit_status_modifier_total(ent, WC3_STATUS_MOD_ARMOR_FLAT) +
        S_DevotionArmorBonus((edict_t *)ent) + S_SpikedArmorBonus(ent) +
        S_FrenzyArmorDelta(ent) + S_BarkskinArmorBonus(ent) +
        S_ManaFlareArmorBonus(ent);
}



/* Generic status-lifecycle dispatch. The owner procedure resolves from the
 * status's origin ability rawcode, never from the victim's learned abilities
 * (the victim may not own the casting ability). REMOVE arrives while the slot
 * is still valid; the wipe happens after every owner has run. */
#ifdef BZ_TESTS
static uint32_t unit_status_tick_dispatch_attempts;
static uint32_t unit_status_sweep_calls;
void Unit_TestResetStatusUpdateCounts(void) {
    unit_status_tick_dispatch_attempts = 0;
    unit_status_sweep_calls = 0;
}
uint32_t Unit_TestStatusTickDispatchAttempts(void) { return unit_status_tick_dispatch_attempts; }
uint32_t Unit_TestStatusSweepCalls(void) { return unit_status_sweep_calls; }
#endif

static void UnitDispatchStatus(edict_t *ent, heroabilitystatus_t *slot, uint32_t ability, abilityMsg_t msg, status_remove_reason_t reason) {
    abilityitem_t item;
    abilityCall_t call;
#ifdef BZ_TESTS
    if (msg == A_STATUS_TICK) unit_status_tick_dispatch_attempts++;
#endif
    if (!ent || !slot || !slot->level || !ability) return;
    item = S_AbilityItem(ability);
    if (!item.ability || !item.ability->proc) return;
    call = MAKE(abilityCall_t, .item = &item);
    call.status.slot = slot; call.status.ability = ability; call.status.reason = reason;
    S_AbilityMessage(ent, msg, &call);
}

/* Return the live slot so an ability can attach its applying rawcode/source after insertion. */
heroabilitystatus_t *unit_findstatus(edict_t *ent, uint32_t code) {
    if (ent) FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0)
        if (ent->unit_state->statuses[i].level && ent->unit_state->statuses[i].code == code) return ent->unit_state->statuses + i;
    return NULL;
}

heroabilitystatus_t *unit_findstatussource(edict_t *ent, uint32_t code, edict_t const *source) {
    if (ent) FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t *status = ent->unit_state->statuses + i;
        if (status->level && status->code == code && status->source == source &&
            (!status->timestamp || status->timestamp > G_Time()) &&
            (!source || status->source_spawn_time == source->spawn_time)) return status;
    }
    return NULL;
}

/* Notify active victim statuses before death cleanup can discard their applying state. */
void unit_statusdeath(edict_t *ent) {
    FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t *slot = ent->unit_state->statuses + i;
        if (slot->level && (!slot->timestamp || slot->timestamp > G_Time()))
            UnitDispatchStatus(ent, slot, (slot->source_ability ? slot->source_ability : slot->data), A_STATUS_DEATH, STATUS_REMOVE_DEATH);
    }
    /* Status state can remain on the corpse for its death presentation, but
     * attached target art must not keep following the dead unit. */
    FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t const *slot = ent->unit_state->statuses + i;
        if (slot->level && (slot->buff_flags & WC3_STATUS_BUFF_TARGET_ART))
            G_DestroyStatusEffectTarget(slot->code, ent);
    }
}

/* Legacy Warcraft buff identities provide their categorical contributions even
 * when applied by the old unit_addtimedstatus() API. Keep this in the status
 * owner rather than duplicating rawcode checks in movement/spell consumers.
 * The explicit state_mask remains available for custom/app-authored states. */
static uint32_t unit_builtin_status_states(uint32_t code) {
    switch (code) {
    case MAKEFOURCC('B','s','t','u'):
    case MAKEFOURCC('B','s','t','a'):
    case MAKEFOURCC('B','p','o','s'):
    case MAKEFOURCC('B','U','i','m'): /* Impale; stun persists after the 1s lift */
        return WC3_STATUS_STATE_STUNNED;
    case MAKEFOURCC('B','U','s','l'):
        return WC3_STATUS_STATE_STUNNED | WC3_STATUS_STATE_SLEEPING;
    case MAKEFOURCC('B','N','s','i'):
    case MAKEFOURCC('B','N','s','o'):
        return WC3_STATUS_STATE_SILENCED;
    case MAKEFOURCC('B','E','e','r'):
    case MAKEFOURCC('B','e','n','s'):
    case MAKEFOURCC('B','e','n','a'):
    case MAKEFOURCC('B','e','n','g'):
    case MAKEFOURCC('B','w','e','a'):
    case MAKEFOURCC('B','w','e','b'):
    case MAKEFOURCC('B','m','l','t'): /* Aerial Shackles: movement and attack lock */
        return WC3_STATUS_STATE_ROOTED;
    case MAKEFOURCC('B','H','b','n'):
        return WC3_STATUS_STATE_ETHEREAL;
    case MAKEFOURCC('B','H','d','s'):
    case MAKEFOURCC('B','v','u','l'): /* Item Invulnerability */
        return WC3_STATUS_STATE_INVULNERABLE;
    case MAKEFOURCC('B','H','a','v'):
    case MAKEFOURCC('B','a','m','s'):
    case MAKEFOURCC('B','u','n','s'):
        return WC3_STATUS_STATE_MAGIC_IMMUNE;
    default:
        return 0;
    }
}

/* Status records are sparse and 152 bytes each. The timed mask's high bit
 * also validates the occupied-slot index. Restored or directly edited state
 * has an invalid index and must be searched in full until the next rebuild. */
#define TIMED_STATUS_UPDATE_VALID (1u << MAX_UNIT_STATUSES)
#define TIMED_STATUS_UPDATE_BITS (TIMED_STATUS_UPDATE_VALID - 1u)

uint32_t unit_status_occupied_mask(unitState_t const *state) {
    if (!state) return 0;
    return (state->timed_status_update_mask & TIMED_STATUS_UPDATE_VALID) ?
        state->status_occupied_mask : TIMED_STATUS_UPDATE_BITS;
}

/* Query only live contributions; expired slots must never grant a state
 * while waiting for their next authoritative cleanup update. Multiple slots
 * compose by OR, so removing one cannot remove another's contribution.
 * Skip empty records using the same occupied-slot index as status levels. */
bool unit_hasstatusstate(edict_t const *ent, wc3_status_state_t state) {
    uint32_t const mask = (uint32_t)state;
    uint32_t occupied;
    if (!ent || !ent->unit_state || !mask || (mask & (mask - 1u))) return false;
    /* Spirit Walker's ospm form is intrinsically ethereal, not a Banish buff.
     * Check the current unit type before the timed status contributions so
     * dispelling Banish cannot erase the form's immunity. */
    if (state == WC3_STATUS_STATE_ETHEREAL &&
        ent->class_id == MAKEFOURCC('o','s','p','m')) return true;
    occupied = unit_status_occupied_mask(ent->unit_state);
    while (occupied) {
        uint32_t const i = (uint32_t)__builtin_ctz(occupied);
        heroabilitystatus_t const *status = ent->unit_state->statuses + i;
        occupied &= occupied - 1;
        if (!status->level || !((status->state_mask | unit_builtin_status_states(status->code)) & mask)) continue;
        if (!status->timestamp || status->timestamp > G_Time()) return true;
    }
    return false;
}

/* Strongest-only families are resolved separately from independent additions.
 * A slot's values are consulted only while the owning status is live, so
 * removal/expiry/replace cannot leave a stale numeric contribution behind.
 * A nonzero family must use one consistent policy for a given modifier type.
 */
bool unit_status_setmodifier(heroabilitystatus_t *status, uint32_t index,
                             wc3_status_modifier_t const *modifier) {
    if (!status || !status->level || !modifier || index >= WC3_STATUS_MAX_MODIFIERS ||
        modifier->type > WC3_STATUS_MOD_DAMAGE_TAKEN_PERCENT ||
        modifier->policy > WC3_STATUS_MOD_STRONGEST_NEGATIVE ||
        (modifier->policy != WC3_STATUS_MOD_ADD && !modifier->family) || !isfinite(modifier->value)) return false;
    status->modifiers[index] = *modifier;
    if (status->modifier_count <= index) status->modifier_count = index + 1;
    return true;
}

float unit_status_modifier_total(edict_t const *unit, wc3_status_modifier_type_t type) {
    typedef struct {
        uint32_t family;
        uint32_t policy;
        float value;
        bool used;
    } modifierFamily_t;
    /* Most units have no strongest-wins modifiers. Do not zero this
     * table until the first applicable strongest-wins contribution. */
    modifierFamily_t families[MAX_UNIT_STATUSES * WC3_STATUS_MAX_MODIFIERS];
    bool have_families = false;
    float result = 0.0f;
    if (!unit || type > WC3_STATUS_MOD_DAMAGE_TAKEN_PERCENT) return 0.0f;
    FOR_LOOP(i, unit->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t const *status = unit->unit_state->statuses + i;
        if (!status->level || !status->modifier_count ||
            (status->timestamp && status->timestamp <= G_Time())) continue;
        FOR_LOOP(j, MIN(status->modifier_count, WC3_STATUS_MAX_MODIFIERS)) {
            wc3_status_modifier_t const *mod = status->modifiers + j;
            uint32_t key;
            uint32_t probe;
            if (mod->type != (uint32_t)type) continue;
            if (mod->policy == WC3_STATUS_MOD_ADD || !mod->family) {
                result += mod->value;
                continue;
            }
            if (!have_families) {
                memset(families, 0, sizeof(families));
                have_families = true;
            }
            key = (mod->family * 2654435761u ^ (uint32_t)type * 17u ^ mod->policy) & 63u;
            for (probe = 0; probe < sizeof(families) / sizeof(families[0]); probe++) {
                modifierFamily_t *family = families + ((key + probe) & 63u);
                if (!family->used) {
                    family->used = true; family->family = mod->family;
                    family->policy = mod->policy; family->value = mod->value;
                    break;
                }
                if (family->family != mod->family || family->policy != mod->policy) continue;
                if ((mod->policy == WC3_STATUS_MOD_STRONGEST_POSITIVE && mod->value > family->value) ||
                    (mod->policy == WC3_STATUS_MOD_STRONGEST_NEGATIVE && mod->value < family->value))
                    family->value = mod->value;
                break;
            }
        }
    }
    if (have_families)
        FOR_LOOP(i, sizeof(families) / sizeof(families[0]))
            if (families[i].used) result += families[i].value;
    return result;
}

/* Notify live status owners to reconcile flight/height and other inverse state.
 * Categorical locks are queried directly; no stun mirror needs refreshing. */
void unit_refreshstatusflags(edict_t *ent) {
    FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t *status = ent->unit_state->statuses + i;
        if (!status->level || (status->timestamp && status->timestamp <= G_Time())) continue;
        UnitDispatchStatus(ent, status, (status->source_ability ? status->source_ability : status->data), A_STATUS_REFRESH, STATUS_REMOVE_SCRIPT);
    }
}

/* Dispatch the inverse while the old record is still available. Callers may
 * choose the reason, but all termination paths must use this lifecycle. */
/* Zero metadata retains the pre-migration timed-status dispel behavior.
 * Timed-life/verified Cyclone exceptions remain in the existing predicate. */
bool unit_status_can_dispel(heroabilitystatus_t const *status) {
    if (!status || !status->level || !status->timestamp) return false;
    if (status->buff_flags & WC3_STATUS_BUFF_UNDISPELLABLE) return false;
    return !S_StatusIsUndispellable(status);
}

/* Dispel Magic, Purge and Abolish Magic are magical dispels. Explicitly
 * physical-only effects cannot be removed by these abilities. Unclassified
 * legacy statuses keep their existing dispellability until producers are
 * explicitly categorized. Ambiguous dual classification fails closed. */
bool unit_status_can_magic_dispel(heroabilitystatus_t const *status) {
    uint32_t kind;
    if (!unit_status_can_dispel(status)) return false;
    kind = status->buff_flags & (WC3_STATUS_BUFF_MAGICAL | WC3_STATUS_BUFF_PHYSICAL);
    return kind == 0 || kind == WC3_STATUS_BUFF_MAGICAL;
}

/* A transferred status must be explicitly opted in.  Never steal a generic
 * status with unknown payload, callbacks, source or periodic state. */
bool unit_status_can_steal(heroabilitystatus_t const *status) {
    uint32_t classification = status ? status->buff_flags & (WC3_STATUS_BUFF_POSITIVE | WC3_STATUS_BUFF_NEGATIVE) : 0;
    return unit_status_can_dispel(status) && (classification == WC3_STATUS_BUFF_POSITIVE ||
        classification == WC3_STATUS_BUFF_NEGATIVE) &&
        (status->buff_flags & WC3_STATUS_BUFF_TRANSFERABLE);
}

/* JASS UnitRemoveBuffs[Ex]: operate only on explicitly classified status
 * records.  The special categories (timed life, aura ownership and automatic
 * dispel) do not yet have independent metadata: they must not be inferred from
 * an ordinary timed status or a TargetArt attachment.  Likewise, an unknown
 * polarity or resistance cannot safely satisfy a requested filter. */
void unit_removebuffs(edict_t *ent, bool remove_positive, bool remove_negative,
                      bool magic, bool physical, bool timed_life, bool aura, bool auto_dispel) {
    bool changed = false;
    uint32_t polarities = (remove_positive ? WC3_STATUS_BUFF_POSITIVE : 0) |
                          (remove_negative ? WC3_STATUS_BUFF_NEGATIVE : 0);
    uint32_t kinds = (magic ? WC3_STATUS_BUFF_MAGICAL : 0) |
                     (physical ? WC3_STATUS_BUFF_PHYSICAL : 0);
    /* The extra categories are not represented as independent status metadata.
     * Leave them untouched rather than classifying lifetime by a generic timer
     * or aura ownership by a target visual. TODO: category-aware metadata. */
    (void)timed_life; (void)aura; (void)auto_dispel;
    if (!ent || !polarities || !kinds) return;
    FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t *status = ent->unit_state->statuses + i;
        uint32_t polarity, kind;
        if (!unit_status_can_dispel(status)) continue;
        polarity = status->buff_flags & (WC3_STATUS_BUFF_POSITIVE | WC3_STATUS_BUFF_NEGATIVE);
        kind = status->buff_flags & (WC3_STATUS_BUFF_MAGICAL | WC3_STATUS_BUFF_PHYSICAL);
        /* Ambiguous mixed classifications are not a safe removal target. */
        if (!polarity || !kind || (polarity & (polarity - 1)) || (kind & (kind - 1))) continue;
        if (!(polarity & polarities) || !(kind & kinds)) continue;
        unit_removestatus_deferred(ent, status, STATUS_REMOVE_SCRIPT);
        changed = true;
    }
    if (changed) {
        unit_refreshstatusflags(ent);
        G_InvalidateUnitInfoPanel(ent);
    }
}

/* Opt-in only: many existing abilities/aura systems already manage their own
 * visuals. The buff rawcode, not its source ability, resolves TargetArt. */
void unit_status_enabletargetart(edict_t *ent, heroabilitystatus_t *status, cstring_t attach_point) {
    if (!ent || !status || !status->level) return;
    status->buff_flags |= WC3_STATUS_BUFF_TARGET_ART;
    G_SpawnStatusEffectTarget(status->code, ent, attach_point ? attach_point : "origin");
}

/* A_STATUS_REMOVE owners can perform nested cleanup. Keep the original slot
 * readable for callbacks, but never enter removal for the same slot twice. */
typedef struct status_removal_guard_s {
    edict_t *entity;
    heroabilitystatus_t *slot;
    struct status_removal_guard_s *previous;
} status_removal_guard_t;
static status_removal_guard_t *status_removal_stack;
static void unit_status_track_timed_slot(edict_t *, heroabilitystatus_t const *);

static void unit_removestatus_core(edict_t *ent, heroabilitystatus_t *status,
                                   status_remove_reason_t reason, bool reconcile) {
    uint32_t origin;
    bool other_targetart_owner = false;
    status_removal_guard_t guard;
    if (!ent || !status || !status->level) return;
    for (status_removal_guard_t *it = status_removal_stack; it; it = it->previous)
        if (it->entity == ent && it->slot == status) return;
    guard = (status_removal_guard_t){ .entity = ent, .slot = status,
                                    .previous = status_removal_stack };
    status_removal_stack = &guard;
    S_HumanStatusExpired(ent, status->code, status->level);
    origin = status->source_ability ? status->source_ability : status->data;
    UnitDispatchStatus(ent, status, origin, A_STATUS_REMOVE, reason);
    /* Callback can remove its own TargetArt; this second cleanup is safe and
     * ensures ordinary expiry/dispel/replacement also retires owned visuals. */
    if (status->buff_flags & WC3_STATUS_BUFF_TARGET_ART) FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t const *other = ent->unit_state->statuses + i;
        if (other != status && other->level && other->code == status->code &&
            (other->buff_flags & WC3_STATUS_BUFF_TARGET_ART) &&
            (!other->timestamp || other->timestamp > G_Time())) {
            other_targetart_owner = true;
            break;
        }
    }
    if ((status->buff_flags & WC3_STATUS_BUFF_TARGET_ART) && !other_targetart_owner)
        G_DestroyStatusEffectTarget(status->code, ent);
    memset(status, 0, sizeof(*status));
    unit_status_track_timed_slot(ent, status);
    status_removal_stack = guard.previous;
    if (reconcile) {
        unit_refreshstatusflags(ent);
        G_InvalidateUnitInfoPanel(ent);
    }
}

void unit_removestatus(edict_t *ent, heroabilitystatus_t *status, status_remove_reason_t reason) {
    unit_removestatus_core(ent, status, reason, true);
}

void unit_removestatus_deferred(edict_t *ent, heroabilitystatus_t *status, status_remove_reason_t reason) {
    unit_removestatus_core(ent, status, reason, false);
}

/* Compatibility API: existing explicit callers historically use this for all
 * removal causes; new sites should call unit_removestatus with their reason. */
void unit_expirestatus(edict_t *ent, heroabilitystatus_t *status) {
    unit_removestatus(ent, status, STATUS_REMOVE_EXPIRE);
}

bool unit_status_take_due_tick(heroabilitystatus_t *slot, uint32_t interval_ms, uint32_t now_ms) {
    if (!slot || !slot->level || !interval_ms || !slot->next_tick ||
        (slot->timestamp && slot->timestamp <= now_ms) || slot->next_tick > now_ms ||
        (slot->timestamp && slot->next_tick >= slot->timestamp)) return false;
    /* Do not wrap a live deadline back into an earlier game tick. */
    if (UINT32_MAX - slot->next_tick < interval_ms) {
        slot->next_tick = 0;
    } else {
        slot->next_tick += interval_ms;
    }
    return true;
}

static void unit_status_track_timed_slot(edict_t *ent, heroabilitystatus_t const *slot) {
    uint32_t bit;
    if (!ent || !ent->unit_state || !(ent->unit_state->timed_status_update_mask & TIMED_STATUS_UPDATE_VALID)) return;
    bit = 1u << (slot - ent->unit_state->statuses);
    if (slot->level) ent->unit_state->status_occupied_mask |= bit;
    else ent->unit_state->status_occupied_mask &= ~bit;
    /* Persistent status-owned periodic effects (Doom) also need update slots. */
    if (slot->level && (slot->timestamp || slot->next_tick)) ent->unit_state->timed_status_update_mask |= bit;
    else ent->unit_state->timed_status_update_mask &= ~bit;
}

void unit_status_invalidate_update_mask(edict_t *ent) {
    if (!ent || !ent->unit_state) return;
    ent->unit_state->timed_status_update_mask = 0;
    ent->unit_state->status_occupied_mask = 0;
}

void unit_updatestatuses(edict_t *ent) {
    uint32_t now;
    bool changed = false;
    bool kill = false;
    bool militia_expired = false;
    uint32_t mask;

#ifdef BZ_TESTS
    unit_status_sweep_calls++;
#endif
    if (!ent || !ent->unit_state) return;
    mask = ent->unit_state->timed_status_update_mask;
    if (!(mask & TIMED_STATUS_UPDATE_VALID)) {
        uint32_t occupied = 0;
        mask = TIMED_STATUS_UPDATE_VALID;
        FOR_LOOP(i, MAX_UNIT_STATUSES) {
            heroabilitystatus_t const *status = ent->unit_state->statuses + i;
            if (!status->level) continue;
            occupied |= 1u << i;
            if (status->timestamp || status->next_tick) mask |= 1u << i;
        }
        ent->unit_state->status_occupied_mask = occupied;
        ent->unit_state->timed_status_update_mask = mask;
    }
    if (!(mask & TIMED_STATUS_UPDATE_BITS)) return;
    now = G_Time();

    /* Read the live mask on each iteration: callbacks can alter higher slots. */
    for (uint32_t next = 0; next < MAX_UNIT_STATUSES;) {
        uint32_t remaining = ent->unit_state->timed_status_update_mask &
            TIMED_STATUS_UPDATE_BITS & (TIMED_STATUS_UPDATE_BITS << next);
        heroabilitystatus_t *status;
        uint32_t index;
        if (!remaining) break;
        index = (uint32_t)__builtin_ctz(remaining);
        next = index + 1;
        status = ent->unit_state->statuses + index;
        if (!status->level || (!status->timestamp && !status->next_tick)) {
            unit_status_track_timed_slot(ent, status);
            continue;
        }
        if (status->timestamp && now >= status->timestamp) {
            if (unit_status_timedlife(status->code)) {
                kill = true;
            }
            if (status->code == MAKEFOURCC('B', 'm', 'i', 'l')) {
                militia_expired = true;
            }
            unit_timed_status_log("expire", ent, status);
            unit_removestatus_deferred(ent, status, STATUS_REMOVE_EXPIRE);
            changed = true;
        } else if ((!status->next_tick || now >= status->next_tick ||
                    !status->source || !status->source->inuse ||
                    status->source->spawn_time != status->source_spawn_time) &&
                   !M_IsDead(ent)) {
            /* Scheduled Poison, Disease Cloud and Roots pulses do no work
             * before next_tick while their applying source remains valid.
             * Do not defer a missing/recycled source: Disease Cloud's tick
             * callback also retires orphaned infections immediately.
             * Expiry above always takes precedence over either case. */
            UnitDispatchStatus(ent, status,
                               (status->source_ability ? status->source_ability : status->data),
                               A_STATUS_TICK, STATUS_REMOVE_SCRIPT);
        }
        unit_status_track_timed_slot(ent, status);
    }
    if (changed) {
        unit_refreshstatusflags(ent);
        G_InvalidateUnitInfoPanel(ent);
    }
    if (militia_expired && !M_IsDead(ent)) {
        S_MilitiaExpire(ent);
    }
    if (kill && !M_IsDead(ent)) {
        G_SetHealth(ent, 0);
        if (ent->die) {
            ent->die(ent, ent->owner);
        }
    }
}

/* Pure preflight for producers: validate before resource commit.
 * Default and independent records do not replace each other's owners. */
wc3_status_apply_check_t unit_status_checkapplication(edict_t const *ent, status_application_t const *app) {
    uint32_t code;
    bool free_slot = false;
    if (!ent || !app || !app->buff || !app->buff[0] ||
        strlen(app->buff) < 4 || !app->level)
        return WC3_STATUS_APPLY_INVALID;
    memcpy(&code, app->buff, sizeof(code));
    if (!code) return WC3_STATUS_APPLY_INVALID;
    if (!ent->unit_state) return WC3_STATUS_APPLY_FREE_SLOT;
    FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t const *status = ent->unit_state->statuses + i;
        if (status->level && status->code == code &&
            ((app->stack_policy == WC3_STATUS_STACK_DEFAULT &&
              status->stack_policy == WC3_STATUS_STACK_DEFAULT) ||
             (app->stack_policy == WC3_STATUS_STACK_INDEPENDENT &&
              status->stack_policy == WC3_STATUS_STACK_INDEPENDENT &&
              status->source == app->source && (!app->source ||
              status->source_spawn_time == app->source->spawn_time))))
            return WC3_STATUS_APPLY_REUSE;
        if (!status->level) free_slot = true;
    }
    return free_slot ? WC3_STATUS_APPLY_FREE_SLOT : WC3_STATUS_APPLY_FULL;
}

heroabilitystatus_t *unit_applystatus(edict_t *ent, status_application_t const *app) {
    cstring_t skill = app ? app->buff : NULL;
    uint32_t level = app ? app->level : 0;
    float duration = app ? app->duration : 0.0f;
    uint32_t code;
    uint32_t now;
    uint32_t duration_ms;
    heroabilitystatus_t *slot = NULL;
    cstring_t stacktype;
    wc3_status_apply_check_t preflight;
    bool status_replaced = false;

    /* Fail before any removal or state mutation when allocation is impossible. */
    preflight = unit_status_checkapplication(ent, app);
    if (preflight == WC3_STATUS_APPLY_INVALID || preflight == WC3_STATUS_APPLY_FULL) {
        return NULL;
    }

    G_InitUnitState(ent);
    code = *((uint32_t const *)skill);
    now = G_Time();
    duration_ms = duration > 0.0f ? (uint32_t)(duration * 1000.0f) : 0;
    stacktype = S_SpellString(code, "BuffStackType", 0);

    FOR_LOOP(i, ent->unit_state ? MAX_UNIT_STATUSES : 0) {
        heroabilitystatus_t *status = ent->unit_state->statuses + i;
        if (status->level && status->code == code &&
            ((app->stack_policy == WC3_STATUS_STACK_DEFAULT &&
              status->stack_policy == WC3_STATUS_STACK_DEFAULT) ||
             (app->stack_policy == WC3_STATUS_STACK_INDEPENDENT &&
              status->stack_policy == WC3_STATUS_STACK_INDEPENDENT &&
              status->source == app->source && (!app->source ||
              status->source_spawn_time == app->source->spawn_time)))) {
            /* Existing buff of same code found — apply stacking rule. */
            if (stacktype && !strcmp(stacktype, "Stack")) {
                status->level += level;
                if (duration_ms) {
                    status->timestamp = now + duration_ms;
                    status->duration_ms = duration_ms;
                }
            } else if (stacktype && !strcmp(stacktype, "Refresh")) {
                if (duration_ms) {
                    status->timestamp = now + duration_ms;
                    status->duration_ms = duration_ms;
                }
            } else {
                /* Replace must retire the old owner's effects before the new
                 * instance becomes visible (Refresh/Stack must not). */
                unit_removestatus_deferred(ent, status, STATUS_REMOVE_REPLACED);
                status->code = code;
                status_replaced = true;
                status->instance_id = ++ent->unit_state->next_status_id;
                if (!status->instance_id) status->instance_id = ++ent->unit_state->next_status_id;
                status->stack_policy = app->stack_policy;
                status->level = level;
                status->data = app->data;
                status->source_ability = app->source_ability;
                status->state_mask = app->state_mask;
                status->buff_flags = app->buff_flags;
                status->source = app->source;
                status->source_spawn_time = app->source ? app->source->spawn_time : 0;
                status->rank = app->rank;
                status->next_tick = 0;
                if (duration_ms) {
                    status->timestamp = now + duration_ms;
                    status->duration_ms = duration_ms;
                } else {
                    status->timestamp = 0;
                    status->duration_ms = 0;
                }
            }
            unit_status_track_timed_slot(ent, status);
            if (status_replaced) S_HumanStatusApplied(ent, status);
            if (status->buff_flags & WC3_STATUS_BUFF_TARGET_ART)
                G_SpawnStatusEffectTarget(status->code, ent, "origin");
            unit_refreshstatusflags(ent);
            unit_timed_status_log("refresh", ent, status);
            G_InvalidateUnitInfoPanel(ent);
            return status;
        }
        if (!status->level && !slot) {
            slot = status;
        }
    }
    if (!slot) {
        return NULL;
    }

    slot->code = code;
    slot->instance_id = ++ent->unit_state->next_status_id;
    if (!slot->instance_id) slot->instance_id = ++ent->unit_state->next_status_id;
    slot->stack_policy = app->stack_policy;
    slot->level = level;
    slot->timestamp = duration_ms ? now + duration_ms : 0;
    slot->duration_ms = duration_ms;
    slot->data = app->data;
    slot->source_ability = app->source_ability;
    slot->state_mask = app->state_mask;
    slot->buff_flags = app->buff_flags;
    slot->source = app->source;
    slot->source_spawn_time = app->source ? app->source->spawn_time : 0;
    slot->rank = app->rank;
    slot->next_tick = 0;
    unit_status_track_timed_slot(ent, slot);
    S_HumanStatusApplied(ent, slot);
    if (slot->buff_flags & WC3_STATUS_BUFF_TARGET_ART)
        G_SpawnStatusEffectTarget(slot->code, ent, "origin");
    unit_refreshstatusflags(ent);
    unit_timed_status_log("add", ent, slot);
    G_InvalidateUnitInfoPanel(ent);
    return slot;
}


bool unit_addtimedstatus(edict_t *ent, cstring_t skill, uint32_t level, float duration) {
    status_application_t app = { .buff = skill, .level = level, .duration = duration };
    return unit_applystatus(ent, &app) != NULL;
}

bool unit_addstatus(edict_t *ent, cstring_t skill, uint32_t level) {
    return unit_addtimedstatus(ent, skill, level, 0);
}

static uint32_t unit_rawcodefromlisttoken(cstring_t text) {
    char rawcode[5] = { 0 };
    uint32_t length = 0;

    if (!text) return 0;
    while (*text && (isspace((unsigned char)*text) || *text == ',' || *text == ';')) text++;
    while (text[length] && text[length] != ',' && text[length] != ';' &&
           !isspace((unsigned char)text[length]) && length < 4) {
        rawcode[length] = text[length];
        length++;
    }
    return length == 4 ? FS_SLKKey(rawcode) : 0;
}

uint32_t G_UnitStatusBuffCode(heroabilitystatus_t const *status) {
    AbilityData_t const *ability;
    abilityLevel_t const *row;
    uint32_t level;
    uint32_t buff;

    if (!status || !status->level) return 0;
    /* Runtime stun state is Bstu; Warcraft's visible pause buff is BPSE. */
    if (status->code == MAKEFOURCC('B','s','t','u'))
        return MAKEFOURCC('B','P','S','E');
    /* Auhf's TFT BuffID is BUhf, but AbilityBuffData uses Buhf. */
    if (status->code == MAKEFOURCC('B','U','h','f'))
        return MAKEFOURCC('B','u','h','f');
    if ((status->code & 0xff) == 'B') return status->code;
    /* Timed statuses use a separate progress-bar presentation. Persistent
     * Axxx status records (for example Devotion Aura on its caster) have
     * timestamp == 0 and may resolve through AbilityData.BuffID*. Cooldowns
     * are stored independently in edict_t::abilitycooldowns. */
    if (status->timestamp) return 0;
    ability = G_AbilityData(status->code);
    if (!ability || !ability->id) return 0;
    level = MAX(status->level, 1u);
    row = G_AbilityLevel(status->code, level);
    buff = unit_rawcodefromlisttoken(row->buffID);
    if (!buff && level != 1) buff = unit_rawcodefromlisttoken(G_AbilityLevel(status->code, 1)->buffID);
    return buff;
}

uint32_t G_UnitStatusLevel(edict_t const *ent, uint32_t code) {
    uint32_t occupied;
    if (!ent || !code || !ent->unit_state) return 0;
    occupied = unit_status_occupied_mask(ent->unit_state);
    while (occupied) {
        uint32_t const i = (uint32_t)__builtin_ctz(occupied);
        heroabilitystatus_t const *status;
        occupied &= occupied - 1;
        status = ent->unit_state->statuses + i;
        if (status->level && status->code == code &&
            (!status->timestamp || status->timestamp > G_Time())) return status->level;
    }
    return 0;
}

static heroability_t *G_FindRuntimeAbility(edict_t *ent, uint32_t abilcode) {
    if (!ent || !abilcode) {
        return NULL;
    }
    FOR_LOOP(i, ent->unit_state ? MAX_HERO_ABILITIES : 0) {
        heroability_t *ha = ent->unit_state->ranks + i;
        if (ha->level && ha->code == abilcode) {
            return ha;
        }
    }
    return NULL;
}

static uint32_t G_HeroSkillLevel(edict_t const *ent, uint32_t abilcode) {
    uint32_t const base_code = G_AbilityCode(abilcode);
    if (!ent || !abilcode) {
        return 0;
    }
    FOR_LOOP(i, ent->unit_state ? MAX_HERO_ABILITIES : 0) {
        heroability_t const *ha = ent->unit_state->ranks + i;
        if (ha->level && G_AbilityCode(ha->code) == base_code) {
            return ha->level;
        }
    }
    return 0;
}

void G_HeroInitializeProgression(edict_t *ent) {
    uint32_t spent_points = 0;

    if (!G_UnitIsHero(ent)) return;
    G_InitUnitState(ent);
    if (ent->unit_state->hero.level == 0) {
        /* Seed even dynamic types with no UnitUI/model initializer. */
        UnitBalance_t const *b = ent->data.UnitBalance;
        ent->unit_state->hero.str = (uint32_t)MAX(0, b->strength);
        ent->unit_state->hero.agi = (uint32_t)MAX(0, b->agility);
        ent->unit_state->hero.intel = (uint32_t)MAX(0, b->intelligence);
        ent->unit_state->hero.level = 1;
    }
    FOR_LOOP(i, MAX_HERO_ABILITIES) {
        spent_points += ent->unit_state->ranks[i].level;
    }
    if (!ent->unit_state->hero.skillpoints && ent->unit_state->hero.level > spent_points) {
        ent->unit_state->hero.skillpoints = ent->unit_state->hero.level - spent_points;
    }
}

bool G_HeroModifySkillPoints(edict_t *ent, int32_t delta) {
    uint32_t old_points;
    uint32_t new_points;
    gameClient_t *owner;

    if (!ent || !ent->data.UnitBalance || !G_UnitIsHero(ent)) {
        return false;
    }

    old_points = ent->unit_state->hero.skillpoints;
    if (delta < 0) {
        unsigned long long const remove = (unsigned long long)(-(long long)delta);
        if (!old_points) {
            return false;
        }
        new_points = remove >= old_points ? 0 : old_points - (uint32_t)remove;
    } else if (delta > 0) {
        unsigned long long const sum = (unsigned long long)old_points + (unsigned long long)(uint32_t)delta;
        new_points = sum > (unsigned long long)INT32_MAX ? (uint32_t)INT32_MAX : (uint32_t)sum;
    } else {
        new_points = old_points;
    }

    ent->unit_state->hero.skillpoints = new_points;
    owner = G_GetPlayerClientByNumber(ent->s.player);
    if (new_points != old_points) {
        if (owner && owner->ps.number == ent->s.player) G_InvalidateCommands(owner);
        /* Hero shortcut badges used to stay stale after learning/gaining points; refresh every viewer that can control this Hero. */
        G_InvalidateUnitShortcutsForUnit(ent);
    }
    return true;
}

/* Tome of Retraining refunds only learned Hero-candidate ranks. Hero level,
 * XP, attributes, and ordinary UnitAbilities remain owned by their systems. */
bool G_HeroRetrainSkills(edict_t *ent) {
    uint32_t refund = 0;
    if (!ent || !G_UnitIsHero(ent) || !ent->unit_state) return false;
    for (uint32_t i = 0; i < MAX_HERO_ABILITIES; i++) {
        heroability_t const *rank = ent->unit_state->ranks + i;
        if (rank->level && G_HeroHasCandidateSkill(ent, rank->code)) refund += rank->level;
    }
    if (!refund || refund > INT32_MAX || !G_HeroModifySkillPoints(ent, (int32_t)refund)) return false;
    for (uint32_t i = 0; i < MAX_HERO_ABILITIES; i++) {
        heroability_t *rank = ent->unit_state->ranks + i;
        if (!rank->level || !G_HeroHasCandidateSkill(ent, rank->code)) continue;
        /* Retire the ability's active state while its learned rank is still
         * available to its inverse. Do not install a permanent removal override. */
        S_DisableAbility(ent, rank->code);
        rank->level = 0;
        rank->code = 0;
    }
    S_SyncHeroAttributeSkills(ent);
    G_ResetHeroPassiveCaches();
    gameClient_t *owner = G_GetPlayerClientByNumber(ent->s.player);
    if (owner && owner->ps.number == ent->s.player) G_InvalidateCommands(owner);
    return true;
}

/* Direct and spellbook grants are keyed by the exact alias. Siblings
 * can share an order without sharing their cast rank or authored data. */
uint32_t G_UnitGrantedAbilityLevel(edict_t const *ent, uint32_t abilcode) {
    if (!ent || !ent->unit_state || !abilcode) return 0;
    edictAbilities_s const *skills = &ent->unit_state->overrides;
    FOR_LOOP(i, skills->added_count)
        if (skills->added[i] == abilcode) return MAX(1u, skills->added_level[i]);
    return 0;
}

uint32_t G_UnitAbilityLevel(edict_t const *ent, uint32_t abilcode) {
    uint32_t const granted = G_UnitGrantedAbilityLevel(ent, abilcode);
    if (granted) return granted;
    uint32_t const hero_level = G_HeroSkillLevel(ent, abilcode);
    char id[5] = { 0 };
    if (hero_level) {
        return hero_level;
    }
    if (!ent || !abilcode) return 0;
    /* Robo-Goblin's Nrob UnitAbilities row omits Demolish even though the
     * transformed form owns the passive and uses its authored ANd1..3 data. */
    if (ent->class_id == MAKEFOURCC('N','r','o','b') &&
        abilcode == MAKEFOURCC('A','N','d','e')) return 1;
    /* The TFT Bear Form unit row omits Roar even though Mark of the Claw
     * exposes it as a command. Treat the synthesized command as level one;
     * G_UnitAbilityResearchAvailable remains the authoritative cast gate. */
    if (ent->class_id == MAKEFOURCC('e','d','c','m') &&
        abilcode == MAKEFOURCC('A','r','o','a') && gi.CvarString &&
        atoi(gi.CvarString("fs_expansion", "0")) != 0) return 1;
    /* The burrowed Crypt Fiend unit row may omit Abur; its shared ability
     * remains available so the player can issue Unburrow. */
    if ((ent->class_id == MAKEFOURCC('u','c','r','y') ||
         ent->class_id == MAKEFOURCC('u','c','r','m')) &&
        abilcode == MAKEFOURCC('A','b','u','r') &&
        G_UnitAbilityResearchAvailable(ent, abilcode)) return 1;
    /* Both standard Spirit Walker forms author Acpf. The corporeal endpoint
     * exposes Aetf as its reciprocal command without permanently modifying
     * UnitAbilities or giving the morph to other unit classes. */
    if (ent->class_id == MAKEFOURCC('o','s','p','w') &&
        abilcode == MAKEFOURCC('A','e','t','f') && G_ActorHasSkill(ent, "Acpf")) return 1;
    memcpy(id, &abilcode, 4);
    return G_ActorHasSkill(ent, id) ? 1 : 0;
}

static void unit_rank_changed(edict_t *ent, uint32_t alias) {
    uint32_t const base = G_AbilityCode(alias);
    if (base == MAKEFOURCC('A','s','p','b')) G_RefreshSpellBooks(ent);
    if (base == MAKEFOURCC('A','a','m','k')) {
        gameClient_t *owner = G_GetPlayerClientByNumber(ent->s.player);
        S_SyncHeroAttributeSkills(ent);
        if (owner) G_InvalidateCommands(owner);
    }
    S_AuraProviderOwnershipChanged(ent);
}

/* SetUnitAbilityLevel / IncUnitAbilityLevel: update the owning grant.
 * Returns the new level, or 0 when the unit does not own the ability. */
uint32_t G_UnitSetAbilityLevel(edict_t *ent, uint32_t abilcode, int32_t level) {
    heroability_t *existing;
    char id[5] = { 0 };
    uint32_t current;

    if (!ent || !abilcode) return 0;
    current = G_UnitAbilityLevel(ent, abilcode);
    if (!current) return 0;
    if (level < 1) level = 1;
    if (ent->unit_state) {
        edictAbilities_s *skills = &ent->unit_state->overrides;
        FOR_LOOP(i, skills->added_count) {
            if (skills->added[i] != abilcode) continue;
            skills->added_level[i] = (uint32_t)level;
            S_AdjustGrantedCombatBonus(ent, abilcode, current, (uint32_t)level);
            unit_rank_changed(ent, abilcode);
            return (uint32_t)level;
        }
    }
    existing = G_FindRuntimeAbility(ent, abilcode);
    if (existing) {
        existing->level = (uint32_t)level;
        unit_rank_changed(ent, abilcode);
        return existing->level;
    }
    /* A static abilList entry has no script-grant slot. */
    memcpy(id, &abilcode, 4);
    if (!G_ActorHasSkill(ent, id)) return 0;
    FOR_LOOP(i, ent->unit_state ? MAX_HERO_ABILITIES : 0) {
        heroability_t *ha = ent->unit_state->ranks + i;
        if (ha->level == 0) {
            ha->code = abilcode;
            ha->level = (uint32_t)level;
            unit_rank_changed(ent, abilcode);
            return ha->level;
        }
    }
    return 0;
}

void unit_learnability(edict_t *ent, uint32_t abilcode) {
    heroability_t *existing = G_FindRuntimeAbility(ent, abilcode);
    if (existing) {
        existing->level++;
        unit_rank_changed(ent, abilcode);
        return;
    }
    FOR_LOOP(i, ent->unit_state ? MAX_HERO_ABILITIES : 0) {
        heroability_t *ha = ent->unit_state->ranks + i;
        if (ha->level == 0) {
            ha->level = 1;
            ha->code = abilcode;
            unit_rank_changed(ent, abilcode);
            return;
        }
    }
}

static uint32_t G_HeroAbilityLevelSkip(void) {
    cstring_t const value = Stb_IniCacheFind(&game.config.misc, "Misc", "HeroAbilityLevelSkip");
    uint32_t const skip = value ? (uint32_t)atoi(value) : 0;
    return skip > 0 ? skip : 2;
}

bool G_HeroHasCandidateSkill(edict_t const *ent, uint32_t abilcode) {
    uint32_t const base_code = G_AbilityCode(abilcode);
    cstring_t list;
    if (!ent || !G_UnitIsHero(ent) || !ent->data.UnitAbilities || !abilcode) {
        return false;
    }
    list = ent->data.UnitAbilities->heroAbilList;
    if (!list) return false;
    while (*list) {
        cstring_t start;
        cstring_t end;
        uint32_t item = 0;

        while (*list == ',' || isspace((unsigned char)*list)) list++;
        if (!*list) break;
        start = list;
        while (*list && *list != ',') list++;
        end = list;
        while (end > start && isspace((unsigned char)end[-1])) end--;
        if ((size_t)(end - start) == sizeof(item)) {
            memcpy(&item, start, sizeof(item));
            if (G_AbilityCode(item) == base_code) return true;
        }
        if (*list == ',') list++;
    }
    return false;
}

uint32_t G_HeroSkillRequiredLevel(edict_t *ent, uint32_t abilcode) {
    AbilityData_t const *ability = G_AbilityData(abilcode);
    uint32_t const current = G_HeroSkillLevel(ent, abilcode);
    uint32_t const base = ability->reqLevel > 0 ? (uint32_t)ability->reqLevel : 1;
    uint32_t const skip = ability->levelSkip > 0 ? (uint32_t)ability->levelSkip : G_HeroAbilityLevelSkip();
    return base + current * skip;
}

heroSkillState_t G_HeroSkillState(edict_t *ent, uint32_t abilcode, uint32_t *next_level, uint32_t *required_level) {
    AbilityData_t const *ability;
    uint32_t current;
    uint32_t required;

    if (next_level) *next_level = 0;
    if (required_level) *required_level = 0;
    if (!G_HeroHasCandidateSkill(ent, abilcode)) {
        return HERO_SKILL_ABSENT;
    }
    if (!G_IsUnitAbilityAvailable(ent, abilcode)) {
        return HERO_SKILL_DISABLED;
    }

    ability = G_AbilityData(abilcode);
    if (!ability->id || ability->levels <= 0) {
        return HERO_SKILL_ABSENT;
    }
    current = G_HeroSkillLevel(ent, abilcode);
    if (next_level) *next_level = current + 1;
    if (current >= (uint32_t)ability->levels) {
        return HERO_SKILL_MAXED;
    }
    if (!ent->unit_state->hero.skillpoints) {
        return HERO_SKILL_NO_POINTS;
    }

    required = G_HeroSkillRequiredLevel(ent, abilcode);
    if (required_level) *required_level = required;
    if (ent->unit_state->hero.level < required) {
        return HERO_SKILL_LEVEL_LOCKED;
    }
    return HERO_SKILL_AVAILABLE;
}

bool G_HeroLearnSkill(edict_t *ent, uint32_t abilcode) {
    uint32_t const old_level = G_HeroSkillLevel(ent, abilcode);

    if (G_HeroSkillState(ent, abilcode, NULL, NULL) != HERO_SKILL_AVAILABLE) {
        return false;
    }
    unit_learnability(ent, abilcode);
    if (G_HeroSkillLevel(ent, abilcode) != old_level + 1) {
        return false;
    }
    if (!G_HeroModifySkillPoints(ent, -1)) {
        return false;
    }
    if (G_AbilityCode(abilcode) == MAKEFOURCC('A','N','e','g'))
        S_TinkerOnEngineeringLearned(ent, old_level);
    /* GetLearnedSkill() reads the value; maps set up skill behaviour from these two events. */
    G_PublishEventWithValue(ent, EVENT_PLAYER_HERO_SKILL, NULL, (int32_t)abilcode);
    G_PublishEventWithValue(ent, EVENT_UNIT_HERO_SKILL, NULL, (int32_t)abilcode);
    return true;
}

/* WC3 hero attribute -> derived-stat bonuses.  Per-point constants are taken
 * exactly from UnitBalance.slk (consistent across every hero): +25 max HP per
 * Strength, +15 max mana per Intelligence, +0.3 armor per Agility.  The unit's
 * realHP/realM/realdef columns are precomputed at the hero's BASE attributes,
 * so we add the delta for the hero's current attributes.  Current HP/mana move
 * with the max (gaining Strength heals by the HP gained; losing attributes
 * cannot drop a living hero below 1 HP). A Hero may start without a single
 * attribute and acquire all three from a script after creation. */
void G_RecomputeHeroStats(edict_t *ent) {
    if (!G_UnitIsHero(ent) || !ent->unit_state) return;
    UnitBalance_t const *balance = ent->data.UnitBalance;
    int32_t const baseStr = balance->strength;
    int32_t const baseAgi = balance->agility;
    int32_t const baseInt = balance->intelligence;
    bool const loaded = game.constants.combatConstantsLoaded;
    float const hpPerStr = loaded ? game.constants.strHitPointBonus : 25.0f;
    float const manaPerInt = loaded ? game.constants.intManaBonus : 15.0f;
    float const agiDefenseBonus = loaded ? game.constants.agiDefenseBonus : 0.3f;
    float const agiDefenseBase = loaded ? game.constants.agiDefenseBase : -2.0f;
    /* WC3 derives hero stats from the base columns (HP, manaN, def) and the
     * active Misc constants. realHP/realM/realdef are editor previews made
     * with stock constants, so they are only a fallback for rows without HP. */
    bool const base_columns = balance->baseHealth > 0;
    float const hpBase = base_columns ? balance->baseHealth + baseStr * hpPerStr : balance->maxHealth;
    float const manaBase = base_columns ? balance->baseMana + baseInt * manaPerInt : balance->maxMana;
    float const armorBase = base_columns ? balance->baseArmor + baseAgi * agiDefenseBonus + agiDefenseBase
                                         : balance->armor;
    float const newMaxHP = hpBase + ((int32_t)ent->unit_state->hero.str - baseStr) * hpPerStr +
                           ent->unit_state->permanent_health_bonus + ent->unit_state->temporary_health_bonus;
    float const newMaxMana = manaBase + ((int32_t)ent->unit_state->hero.intel - baseInt) * manaPerInt +
                             G_UnitUpgradeEffectBonus(ent, ID_UPGRADE_EFFECT_MAX_MANA) +
                             ent->unit_state->temporary_mana_bonus;
    float const newArmor = armorBase + ((int32_t)ent->unit_state->hero.agi - baseAgi) * agiDefenseBonus + S_TinkerRoboArmor(ent);

    bool const alive = ent->health.value > 0.0f;
    float const dHP = newMaxHP - ent->health.max_value;
    ent->health.max_value = MAX(1.0f, newMaxHP);
    G_AddHealth(ent, dHP);
    if (alive && ent->health.value < 1.0f) {
        G_SetHealth(ent, 1.0f);
    }

    float const oldMaxMana = ent->mana.max_value;
    float const dMana = newMaxMana - oldMaxMana;
    ent->mana.max_value = MAX(0.0f, newMaxMana);
    /* Attribute/level changes must not erase Siphon Mana's temporary excess. */
    float const manaCap = ent->mana.value > oldMaxMana ? WC3_MANA_OVERCHARGE_LIMIT * ent->mana.max_value : ent->mana.max_value;
    ent->mana.value = MAX(0.0f, MIN(manaCap, ent->mana.value + dMana));

    ent->unit_state->armor_value = newArmor + ent->unit_state->permanent_armor_bonus + ent->unit_state->temporary_armor_bonus;

    /* Warsmash applies Misc.StrAttackBonus to whichever attribute is primary.
     * OpenRealm does not yet split hero base-vs-bonus attributes, so the current
     * primary value remains in the permanent displayed range; attack/item
     * bonuses themselves are kept separate below. */
    {
        cstring_t const prim = balance->primaryAttribute;
        uint32_t primVal = ent->unit_state->hero.str;
        float const strAttackBonus = game.constants.combatConstantsLoaded
                                   ? game.constants.strAttackBonus
                                   : 1.0f;
        int32_t primaryDamage;
        if (prim) {
            if (!strcmp(prim, "AGI")) primVal = ent->unit_state->hero.agi;
            else if (!strcmp(prim, "INT")) primVal = ent->unit_state->hero.intel;
        }
        primaryDamage = (int32_t)((float)primVal * strAttackBonus);
        if (ent->data.UnitWeapons) {
            ent->unit_state->attack1.damageBase = (uint32_t)MAX(0,
                (int32_t)ent->data.UnitWeapons->attack1.damageBase + primaryDamage
                + (int32_t)ent->unit_state->attack1.permanentDamageBonus
                + (int32_t)S_TinkerEngineeringDamageBonus(ent));
            ent->unit_state->attack2.damageBase = (uint32_t)MAX(0,
                (int32_t)ent->data.UnitWeapons->attack2.damageBase + primaryDamage
                + (int32_t)ent->unit_state->attack2.permanentDamageBonus
                + (int32_t)S_TinkerEngineeringDamageBonus(ent));
        }
    }
}

/* ---- Hero experience / leveling (verified against WC3/Warsmash data flow) ---
 * - Max level: Misc/MaxHeroLevel gameplay constant (default 10).
 * - XP to REACH level L: sum the per-level Misc/NeedHeroXP table, extending it
 *   with NeedHeroXPFormulaA/B/C when the authored list is exhausted. Stock data
 *   yields L1=0, L2=200, L3=500, L4=900, L10=5400.
 * - Attributes are derived live from level, not stored per level-up: each
 *   primary attribute = base + trunc((level-1) * perLevelGain).  The product is
 *   TRUNCATED toward zero (the binary's attribute getter converts the float via
 *   a bare float->int, no rounding) — a (int32_t) cast matches that exactly.
 * - SetHeroLevel works by granting enough XP to reach the level; XP is the
 *   source of truth and level only ever increases. */
uint32_t G_MaxHeroLevel(void) {
    cstring_t const v = Stb_IniCacheFind(&game.config.misc, "Misc", "MaxHeroLevel");
    uint32_t const m = v ? (uint32_t)atoi(v) : 0;
    return m > 0 ? m : 10;
}

/* Warcraft stores NeedHeroXP as the XP required for each next level, not as
 * cumulative XP.  When the authored list runs out, MiscGame extends it with
 * f(i) = A*f(i-1) + B*i + C, where i is the zero-based table index used by
 * Warsmash's CGameplayConstants parser. */
static uint32_t G_HeroXPRequirement(uint32_t index) {
    cstring_t value = Stb_IniCacheFind(&game.config.misc, "Misc", "NeedHeroXP");
    uint32_t current = 0;
    uint32_t count = 0;

    /* When Misc data is unavailable, use the stock per-level sequence directly:
     * 200, 300, 400, ... .  Do not feed a synthetic single 200 entry through
     * the extension recurrence; doing that with A=1/B=100 produces
     * 200,300,500,... and breaks the canonical cumulative thresholds. */
    if (!value || !*value) {
        unsigned long long const stock = (unsigned long long)200 + (unsigned long long)100 * index;
        return stock > (unsigned long long)UINT32_MAX ? UINT32_MAX : (uint32_t)stock;
    }

    while (*value) {
        char *end = NULL;
        double parsed;
        while (*value == ' ' || *value == '\t') value++;
        parsed = strtod(value, &end);
        if (!end || end == value) break;
        if (parsed < 0.0) parsed = 0.0;
        if (parsed > (double)UINT32_MAX) parsed = (double)UINT32_MAX;
        current = (uint32_t)parsed;
        if (count++ == index) return current;
        value = end;
        while (*value == ' ' || *value == '\t') value++;
        if (*value == ',') value++;
        else if (*value) break;
    }
    if (!count) {
        unsigned long long const stock = (unsigned long long)200 + (unsigned long long)100 * index;
        return stock > (unsigned long long)UINT32_MAX ? UINT32_MAX : (uint32_t)stock;
    }
    if (index < count) return current;

    {
        cstring_t aText = Stb_IniCacheFind(&game.config.misc, "Misc", "NeedHeroXPFormulaA");
        cstring_t bText = Stb_IniCacheFind(&game.config.misc, "Misc", "NeedHeroXPFormulaB");
        cstring_t cText = Stb_IniCacheFind(&game.config.misc, "Misc", "NeedHeroXPFormulaC");
        double const a = (aText && *aText) ? atof(aText) :
            1.0; /* BZ_HARDCODED_DATA_FALLBACK: stock NeedHeroXP formula A. */
        double const b = (bText && *bText) ? atof(bText) :
            100.0; /* BZ_HARDCODED_DATA_FALLBACK: stock NeedHeroXP formula B. */
        double const c = (cText && *cText) ? atof(cText) :
            0.0; /* BZ_HARDCODED_DATA_FALLBACK: stock NeedHeroXP formula C. */

        /* Retail 1.29's stock MiscGame data authors only NeedHeroXP=200,
         * while the measured level requirements are 200,300,400,... . The
         * formula fields describe that stock linear progression; applying
         * B*the absolute table index recursively instead produces
         * 200,300,500,... and makes scripted level-4 heroes carry 1000 XP.
         * Keep custom formula tables on the general recurrence below. */
        if (count == 1 && current == 200 && a == 1.0 && b == 100.0 && c == 0.0) {
            unsigned long long const stock = 200ull + 100ull * index;
            return stock > (unsigned long long)UINT32_MAX ? UINT32_MAX : (uint32_t)stock;
        }

        for (uint32_t i = count; i <= index; i++) {
            double next = a * (double)current + b * (double)i + c;
            if (next < 0.0) next = 0.0;
            if (next > (double)UINT32_MAX) next = (double)UINT32_MAX;
            current = (uint32_t)next;
        }
    }
    return current;
}

uint32_t G_HeroXPForLevel(uint32_t level) {
    uint32_t total = 0;
    if (level <= 1) return 0;

    for (uint32_t i = 0; i < level - 1; i++) {
        uint32_t const need = G_HeroXPRequirement(i);
        if (UINT32_MAX - total < need) return UINT32_MAX;
        total += need;
    }
    return total;
}

uint32_t G_HeroLevelForXP(uint32_t xp) {
    uint32_t const maxLevel = G_MaxHeroLevel();
    uint32_t level = 1;
    while (level < maxLevel && xp >= G_HeroXPForLevel(level + 1)) {
        level++;
    }
    return level;
}

/* Set a hero's level and derive its attributes + HP/mana/armor for that level. */
void G_HeroApplyLevel(edict_t *ent, uint32_t level) {
    if (!G_UnitIsHero(ent) || !ent->unit_state) return;
    UnitBalance_t const *balance = ent->data.UnitBalance;
    int32_t const baseStr = balance->strength;
    int32_t const baseAgi = balance->agility;
    int32_t const baseInt = balance->intelligence;
    if (level < 1) level = 1;
    if (level > G_MaxHeroLevel()) level = G_MaxHeroLevel();

    float const steps = (float)(level - 1);
    ent->unit_state->hero.level = level;
    ent->unit_state->hero.str = (uint32_t)MAX(0, ent->unit_state->hero.bonus_str + baseStr + (int32_t)(steps * balance->strengthPerLevel));
    ent->unit_state->hero.agi = (uint32_t)MAX(0, ent->unit_state->hero.bonus_agi + baseAgi + (int32_t)(steps * balance->agilityPerLevel));
    ent->unit_state->hero.intel = (uint32_t)MAX(0, ent->unit_state->hero.bonus_intel + baseInt + (int32_t)(steps * balance->intelligencePerLevel));
    G_RecomputeHeroStats(ent);
}

/* Adjust only the level-derived fraction of an attribute. The remaining
 * value may contain permanent tome/script bonuses and must survive both gains and losses. */
static uint32_t G_HeroLevelAdjustedAttribute(uint32_t value, float per_level,
                                             float old_steps, float new_steps) {
    int64_t const delta = (int32_t)(new_steps * per_level) -
                          (int32_t)(old_steps * per_level);
    int64_t const result = (int64_t)value + delta;
    return (uint32_t)MAX(0, MIN(result, (int64_t)INT32_MAX));
}

/* A live Hero advances relative to its current stats. Do not rebuild from
 * the type row: that would erase SetHero* and tome changes every level. */
static void G_HeroChangeLevel(edict_t *ent, uint32_t new_level) {
    UnitBalance_t const *balance = ent->data.UnitBalance;
    if (!ent->unit_state->hero.level) {
        G_HeroApplyLevel(ent, new_level);
        return;
    }
    float const old_steps = (float)(ent->unit_state->hero.level - 1);
    float const new_steps = (float)(new_level - 1);
    ent->unit_state->hero.str = G_HeroLevelAdjustedAttribute(ent->unit_state->hero.str,
        balance->strengthPerLevel, old_steps, new_steps);
    ent->unit_state->hero.agi = G_HeroLevelAdjustedAttribute(ent->unit_state->hero.agi,
        balance->agilityPerLevel, old_steps, new_steps);
    ent->unit_state->hero.intel = G_HeroLevelAdjustedAttribute(ent->unit_state->hero.intel,
        balance->intelligencePerLevel, old_steps, new_steps);
    ent->unit_state->hero.level = new_level;
    G_RecomputeHeroStats(ent);
}

/* Update a hero's accumulated XP, leveling it up if a threshold was crossed. */
static void G_HeroSetXPInternal(edict_t *ent, uint32_t xp, bool count_score) {
    if (!G_UnitIsHero(ent) || !ent->unit_state) return;
    uint32_t const oldLevel = ent->unit_state->hero.level;
    uint32_t newLevel;

    /* Retail/Warsmash SetHeroXP is raise-only: a lower requested XP value does
     * not reduce either XP or level.  Keeping that rule in the shared mutation
     * path also prevents internally inconsistent high-level/low-XP states. */
    if (xp <= ent->unit_state->hero.xp) {
        return;
    }
    BZ_WC3_SCORE_LOG("score hero xp transition owner=%u rawcode=%08x entity=%u old=%u new=%u level=%u credited=%u",
        ent->s.player, ent->class_id, ent->s.number, ent->unit_state->hero.xp, xp,
        ent->unit_state->hero.level, (unsigned)count_score);
    if (count_score) G_PlayerScoreExperienceGained(ent, xp - ent->unit_state->hero.xp);
    else ent->unit_state->score_level_xp = (uint32_t)MIN((uint64_t)ent->unit_state->score_level_xp + xp - ent->unit_state->hero.xp, (uint64_t)INT32_MAX);
    ent->unit_state->hero.xp = xp;
    newLevel = G_HeroLevelForXP(xp);
    if (newLevel > oldLevel) {
        /* WC3 exposes both player-unit and unit-specific Hero level events.
         * Queue both once for every crossed level; GetLevelingUnit resolves to
         * the same hero through the ordinary event context. */
        for (uint32_t lv = oldLevel + 1; lv <= newLevel; lv++) {
            G_HeroChangeLevel(ent, lv);
            G_HeroModifySkillPoints(ent, 1);
            G_PublishEvent(ent, EVENT_PLAYER_HERO_LEVEL);
            G_PublishEvent(ent, EVENT_UNIT_HERO_LEVEL);
            G_BotHeroLevelUp(ent);
        }
    }
}

void G_HeroSetXP(edict_t *ent, uint32_t xp) {
    G_HeroSetXPInternal(ent, xp, true);
}

/* SetHeroLevel is a scripted level assignment, not experience earned in play.
 * Keep identical hero-level events and skill updates, but do not score the XP
 * automatically introduced to reach the requested level. */
void G_HeroSetXPForLevel(edict_t *ent, uint32_t xp) {
    G_HeroSetXPInternal(ent, xp, false);
}

/* Remove Hero levels without going through the raise-only XP path. The native
 * returns false if no level can be removed; stripping past level 1 clamps there.
 * Unspent points are removed first. If the lost levels had already been spent,
 * discard ranks that are now illegal and then reclaim remaining spent points.
 * Retail's tie-break among equally legal learned skills is not established;
 * use a deterministic reverse-slot order rather than inventing learn history. */
bool G_HeroStripLevels(edict_t *ent, uint32_t levels) {
    uint32_t old_level, new_level, removed, debt;
    uint32_t old_points;
    gameClient_t *owner;

    if (!G_UnitIsHero(ent) || !ent->unit_state ||
        !levels || ent->unit_state->hero.level <= 1) return false;

    old_level = ent->unit_state->hero.level;
    removed = MIN(levels, old_level - 1);
    new_level = old_level - removed;

    /* XP must not remain above the new level's threshold. Keep the level
     * reached by the strip operation even with custom Misc XP tables. */
    ent->unit_state->hero.xp = MIN(ent->unit_state->hero.xp, G_HeroXPForLevel(new_level));

    G_HeroChangeLevel(ent, new_level);

    old_points = ent->unit_state->hero.skillpoints;
    debt = removed;
    if (old_points) {
        uint32_t const spent = MIN(old_points, debt);
        G_HeroModifySkillPoints(ent, -(int32_t)spent);
        debt -= spent;
    }

    /* First unlearn ranks whose authored Hero-level gate is now too high.
     * Do not mutate ordinary abilities in heroabilities[]: only entries from
     * this Hero's candidate list are subject to level-loss reconciliation. */
    for (uint32_t i = 0; i < MAX_HERO_ABILITIES; i++) {
        heroability_t *ha = ent->unit_state->ranks + i;
        AbilityData_t const *ability;
        uint32_t base, skip;
        if (!ha->level || !G_HeroHasCandidateSkill(ent, ha->code)) continue;
        ability = G_AbilityData(ha->code);
        if (!ability->id) continue;
        base = ability->reqLevel > 0 ? (uint32_t)ability->reqLevel : 1;
        skip = ability->levelSkip > 0 ? (uint32_t)ability->levelSkip : G_HeroAbilityLevelSkip();
        while (ha->level && (uint64_t)base + (uint64_t)(ha->level - 1) * skip > new_level) {
            ha->level--;
            if (debt) debt--;
        }
        if (!ha->level) ha->code = 0;
    }
    /* A lost level also removes a spent skill point when every remaining rank
     * is individually legal. The exact retail ordering needs comparative tests. */
    for (uint32_t i = MAX_HERO_ABILITIES; debt && i > 0; i--) {
        heroability_t *ha = ent->unit_state->ranks + (i - 1);
        if (!ha->level || !G_HeroHasCandidateSkill(ent, ha->code)) continue;
        uint32_t const count = MIN(debt, ha->level);
        ha->level -= count;
        debt -= count;
        if (!ha->level) ha->code = 0;
    }

    owner = G_GetPlayerClientByNumber(ent->s.player);
    if (owner && owner->ps.number == ent->s.player) G_InvalidateCommands(owner);
    G_InvalidateUnitShortcutsForUnit(ent);
    S_AuraProviderOwnershipChanged(ent);
    S_SyncHeroAttributeSkills(ent);
    /* Hero LEVEL events are gain events, so level loss publishes none. */
    return true;
}

/* --- XP-on-kill (data-driven from Units\MiscGame.txt) ------------------------
 * Constants read live from config.misc so map overrides stay 1:1.  Stock TFT
 * uses HeroExpRange=1200, formula-driven normal/Hero kill XP, HeroFactorXP as a
 * receiving-Hero-level creep reduction table, BuildingKillsGiveExp=0,
 * SummonedKillFactor=0.50, and MaxLevelHeroesDrainExp=1. */

static float const WC3_XP_RANGE_DEFAULT =
    1200.0f; /* BZ_HARDCODED_DATA_FALLBACK: stock HeroExpRange. */
static float const WC3_XP_BUILDING_KILLS_DEFAULT =
    0.0f; /* BZ_HARDCODED_DATA_FALLBACK: stock BuildingKillsGiveExp. */
static float const WC3_XP_SUMMON_FACTOR_DEFAULT =
    0.50f; /* BZ_HARDCODED_DATA_FALLBACK: stock SummonedKillFactor. */
static float const WC3_XP_NORMAL_TABLE_DEFAULT[] = {
    25.0f
}; /* BZ_HARDCODED_DATA_FALLBACK: stock GrantNormalXP[0]. */
static float const WC3_XP_NORMAL_FORMULA_A_DEFAULT =
    1.0f; /* BZ_HARDCODED_DATA_FALLBACK: stock GrantNormalXPFormulaA. */
static float const WC3_XP_NORMAL_FORMULA_B_DEFAULT =
    5.0f; /* BZ_HARDCODED_DATA_FALLBACK: stock GrantNormalXPFormulaB. */
static float const WC3_XP_NORMAL_FORMULA_C_DEFAULT =
    5.0f; /* BZ_HARDCODED_DATA_FALLBACK: stock GrantNormalXPFormulaC. */
static float const WC3_XP_HERO_TABLE_DEFAULT[] = {
    100.0f, 120.0f, 160.0f, 220.0f, 300.0f
}; /* BZ_HARDCODED_DATA_FALLBACK: stock GrantHeroXP table. */
static float const WC3_XP_HERO_FORMULA_A_DEFAULT =
    1.0f; /* BZ_HARDCODED_DATA_FALLBACK: stock GrantHeroXPFormulaA. */
static float const WC3_XP_HERO_FORMULA_B_DEFAULT =
    0.0f; /* BZ_HARDCODED_DATA_FALLBACK: stock GrantHeroXPFormulaB. */
static float const WC3_XP_HERO_FORMULA_C_DEFAULT =
    100.0f; /* BZ_HARDCODED_DATA_FALLBACK: stock GrantHeroXPFormulaC. */
static float const WC3_XP_CREEP_FACTOR_DEFAULT[] = {
    80.0f, 70.0f, 60.0f, 50.0f, 0.0f
}; /* BZ_HARDCODED_DATA_FALLBACK: stock HeroFactorXP table. */

static bool G_KillXPDebugEnabled(void) {
    return gi.CvarString && atoi(gi.CvarString("wc3_kill_xp_debug", "0")) != 0;
}

static float G_MiscNum(cstring_t key, float fallback) {
    cstring_t const v = Stb_IniCacheFind(&game.config.misc, "Misc", key);
    return (v && *v) ? (float)atof(v) : fallback;
}

static float G_KillXPMiscNum(cstring_t key, float fallback) {
    cstring_t const value = Stb_IniCacheFind(&game.config.misc, "Misc", key);
    char *end = NULL;
    double parsed;

    if (!value || !*value) return fallback;
    parsed = strtod(value, &end);
    while (end && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')) end++;
    if (!end || end == value || *end || !isfinite(parsed) ||
        parsed > (double)FLT_MAX || parsed < -(double)FLT_MAX) {
        fprintf(stderr, "WC3 kill XP: invalid Misc/%s value '%s'; using fallback %.3f\n",
                key, value, fallback);
        return fallback;
    }
    return (float)parsed;
}

/* n-th (0-based) comma-separated entry of a Misc list, clamped to the last. */
static float G_MiscListNum(cstring_t key, uint32_t n, float fallback) {
    cstring_t v = Stb_IniCacheFind(&game.config.misc, "Misc", key);
    if (!v || !*v) {
        return fallback;
    }
    float val = fallback;
    for (uint32_t i = 0;; i++) {
        char *end = NULL;
        double parsed;
        while (*v == ' ' || *v == '\t') v++;
        parsed = strtod(v, &end);
        if (!end || end == v || !isfinite(parsed) ||
            parsed > (double)FLT_MAX || parsed < -(double)FLT_MAX) {
            fprintf(stderr, "WC3 kill XP: malformed Misc/%s list near '%s'; using %.3f\n",
                    key, v, fallback);
            return fallback;
        }
        if (parsed < 0.0) {
            fprintf(stderr, "WC3 kill XP: negative Misc/%s entry %.3f; using zero\n",
                    key, parsed);
            parsed = 0.0;
        }
        val = (float)parsed;
        if (i >= n) return val;

        v = end;
        while (*v == ' ' || *v == '\t') v++;
        if (*v != ',') {
            if (*v) {
                fprintf(stderr, "WC3 kill XP: malformed Misc/%s list near '%s'; using %.3f\n",
                        key, v, fallback);
            }
            return val;
        }
        v++;
    }
}

/* Warcraft extends the authored kill-XP tables with:
 *   f(level) = A * f(level - 1) + B * level + C
 * The table itself is 1-based by victim level. */
static uint32_t G_KillXPForLevel(cstring_t tableKey, cstring_t formulaAKey,
                                 cstring_t formulaBKey, cstring_t formulaCKey,
                                 uint32_t level, float const *tableFallback,
                                 uint32_t tableFallbackCount,
                                 float formulaAFallback, float formulaBFallback,
                                 float formulaCFallback) {
    cstring_t value = Stb_IniCacheFind(&game.config.misc, "Misc", tableKey);
    uint32_t count = 0;
    double current;
    double requested = 0.0;
    bool hasRequested = false;

    if (level < 1) level = 1;
    if (!value || !*value) {
        value = NULL;
    }
    while (value && *value) {
        char *end = NULL;
        double parsed;
        while (*value == ' ' || *value == '\t') value++;
        parsed = strtod(value, &end);
        if (!end || end == value || !isfinite(parsed)) {
            fprintf(stderr, "WC3 kill XP: malformed Misc/%s XP table near '%s'\n",
                    tableKey, value);
            break;
        }
        if (parsed < 0.0) {
            fprintf(stderr, "WC3 kill XP: negative Misc/%s XP table entry %.3f; using zero\n",
                    tableKey, parsed);
            parsed = 0.0;
        }
        if (parsed > (double)UINT32_MAX) {
            fprintf(stderr, "WC3 kill XP: Misc/%s XP table entry %.3f exceeds the XP limit; clamping\n",
                    tableKey, parsed);
            parsed = (double)UINT32_MAX;
        }
        current = parsed;
        count++;
        if (count == level) {
            requested = current;
            hasRequested = true;
        }
        value = end;
        while (*value == ' ' || *value == '\t') value++;
        if (*value == ',') {
            value++;
            cstring_t next = value;
            while (*next == ' ' || *next == '\t') next++;
            if (!*next) {
                fprintf(stderr, "WC3 kill XP: malformed Misc/%s XP table after trailing comma\n",
                        tableKey);
                break;
            }
        } else if (*value) {
            fprintf(stderr, "WC3 kill XP: malformed Misc/%s XP table near '%s'\n",
                    tableKey, value);
            break;
        }
    }
    if (hasRequested) return (uint32_t)requested;
    if (!count) {
        count = tableFallbackCount;
        current = tableFallback[count - 1];
        if (level <= count) return (uint32_t)tableFallback[level - 1];
    }

    double const a = G_KillXPMiscNum(formulaAKey, formulaAFallback);
    double const b = G_KillXPMiscNum(formulaBKey, formulaBFallback);
    double const c = G_KillXPMiscNum(formulaCKey, formulaCFallback);
    for (uint32_t victimLevel = count + 1; victimLevel <= level; victimLevel++) {
        current = a * current + b * (double)victimLevel + c;
        if (current < 0.0) current = 0.0;
        if (current > (double)UINT32_MAX) current = (double)UINT32_MAX;
    }
    return (uint32_t)current;
}

bool G_BalanceIsHero(UnitBalance_t const *balance) {
    if (!balance) return false;
    if (balance->strength > 0 || balance->agility > 0 || balance->intelligence > 0) return true;
    /* Custom heroes can acquire all their stats after CreateUnit.
     * Retain hero identity from the type id and authored primary stat
     * without assigning any base stats to the unit. */
    unsigned const first = balance->id & 0xff;
    cstring_t primary = balance->primaryAttribute;
    return first >= 'A' && first <= 'Z' && primary &&
        (!strcasecmp(primary, "STR") || !strcasecmp(primary, "AGI") || !strcasecmp(primary, "INT"));
}

bool G_UnitIsHero(edict_t const *ent) {
    return ent && G_BalanceIsHero(ent->data.UnitBalance);
}

static cstring_t G_HeroKillXPRejectReason(edict_t const *hero, edict_t const *victim,
                                         edict_t const *killer, float range) {
    if (!hero->inuse) return "unused";
    if (!(hero->svflags & SVF_MONSTER)) return "not-monster";
    if (!hero->data.UnitBalance) return "no-unit-balance";
    if (hero->health.value <= 0) return "dead";
    if (hero->unit_state->hero.suspend_xp) return "xp-suspended";
    if (hero->aiflags & AI_ILLUSION) return "illusion";
    if (!G_UnitIsHero(hero)) return "not-hero";
    if (G_KillXPMiscNum("MaxLevelHeroesDrainExp", 1.0f) == 0.0f &&
        hero->unit_state->hero.level >= G_MaxHeroLevel()) return "max-level";
    if (range >= 0.0f && Vector2_distance(&hero->s.origin2, &victim->s.origin2) > range)
        return "out-of-range";
    if (hero->s.player != killer->s.player &&
        !(hero->s.player < MAX_PLAYERS && killer->s.player < MAX_PLAYERS &&
          (level.alliances[killer->s.player][hero->s.player] & (1 << ALLIANCE_SHARED_XP))))
        return "not-owned-or-shared-xp";
    return NULL;
}

static bool G_KillXPDebugHeroCandidate(edict_t const *ent) {
    return ent->inuse && ent->data.UnitBalance && G_UnitIsHero(ent);
}

static bool G_HeroReceivesKillXP(edict_t const *hero, edict_t const *victim, edict_t const *killer, float range) {
    return G_HeroKillXPRejectReason(hero, victim, killer, range) == NULL;
}

static bool G_StructureGrantsKillXP(edict_t const *victim) {
    if (!G_UnitIsStructure(victim)) return true;
    return victim->data.UnitWeapons && victim->data.UnitWeapons->attacksEnabled != 0;
}

/* Award experience for killing `victim` to nearby heroes owned by the killer
 * or covered by the killer player's directional SHARED_XP alliance. Warcraft
 * divides the available victim XP across all eligible nearby heroes before
 * applying each receiving Hero's creep/player modifiers. */
void G_GrantKillXP(edict_t *victim, edict_t *killer) {
    bool const debug = G_KillXPDebugEnabled();
    if (!victim || !killer) return;
    if (!victim->data.UnitBalance || (victim->aiflags & AI_ILLUSION)) {
        if (debug) fprintf(stderr, "WC3 kill XP: skip victim=%u killer=%u reason=%s\n",
            (unsigned)(victim - globals.edicts), (unsigned)(killer - globals.edicts),
            !victim->data.UnitBalance ? "no-unit-balance" : "illusion");
        return;
    }
    uint32_t receivers = 0;
    if (G_PlayerTreatsPlayerAsAlly(killer->s.player, victim->s.player)) {
        if (debug) fprintf(stderr, "WC3 kill XP: skip victim=%u owner=%u killer=%u owner=%u reason=allied-victim\n",
            (unsigned)(victim - globals.edicts), victim->s.player,
            (unsigned)(killer - globals.edicts), killer->s.player);
        return; /* forced attacks on passive allies do not award Hero XP */
    }
    /* Retail grants no Hero XP when the killing blow comes from a building,
     * unless the map explicitly enables BuildingKillsGiveExp. */
    if (G_UnitIsStructure(killer) && G_KillXPMiscNum("BuildingKillsGiveExp", WC3_XP_BUILDING_KILLS_DEFAULT) == 0.0f) {
        if (debug) fprintf(stderr, "WC3 kill XP: skip victim=%u killer=%u reason=building-killer\n",
            (unsigned)(victim - globals.edicts), (unsigned)(killer - globals.edicts));
        return;
    }
    /* Enemy buildings award XP only when they have an authored attack (towers,
     * attacking Ancients, etc.); passive structures such as Farms do not. */
    if (!G_StructureGrantsKillXP(victim)) {
        if (debug) fprintf(stderr, "WC3 kill XP: skip victim=%u killer=%u reason=passive-structure\n",
            (unsigned)(victim - globals.edicts), (unsigned)(killer - globals.edicts));
        return;
    }

    bool const victimHero = G_UnitIsHero(victim);
    uint32_t const victimLevel = victimHero ? (uint32_t)MAX(1, (int32_t)victim->unit_state->hero.level)
                                         : (uint32_t)MAX(1, victim->data.UnitBalance->level);
    uint32_t baseXP;
    if (victimHero) {
        baseXP = G_KillXPForLevel("GrantHeroXP", "GrantHeroXPFormulaA",
                                  "GrantHeroXPFormulaB", "GrantHeroXPFormulaC",
                                  victimLevel, WC3_XP_HERO_TABLE_DEFAULT,
                                  (uint32_t)(sizeof(WC3_XP_HERO_TABLE_DEFAULT) /
                                             sizeof(WC3_XP_HERO_TABLE_DEFAULT[0])),
                                  WC3_XP_HERO_FORMULA_A_DEFAULT, WC3_XP_HERO_FORMULA_B_DEFAULT,
                                  WC3_XP_HERO_FORMULA_C_DEFAULT);
    } else {
        baseXP = G_KillXPForLevel("GrantNormalXP", "GrantNormalXPFormulaA",
                                  "GrantNormalXPFormulaB", "GrantNormalXPFormulaC",
                                  victimLevel, WC3_XP_NORMAL_TABLE_DEFAULT,
                                  (uint32_t)(sizeof(WC3_XP_NORMAL_TABLE_DEFAULT) /
                                             sizeof(WC3_XP_NORMAL_TABLE_DEFAULT[0])),
                                  WC3_XP_NORMAL_FORMULA_A_DEFAULT, WC3_XP_NORMAL_FORMULA_B_DEFAULT,
                                  WC3_XP_NORMAL_FORMULA_C_DEFAULT);
    }
    if (victim->summon_ability) {
        double summoned = (double)baseXP *
            (double)G_KillXPMiscNum("SummonedKillFactor", WC3_XP_SUMMON_FACTOR_DEFAULT);
        if (summoned < 0.0) summoned = 0.0;
        if (summoned > (double)UINT32_MAX) summoned = (double)UINT32_MAX;
        baseXP = (uint32_t)(summoned + 0.5);
    }

    if (debug) fprintf(stderr,
        "WC3 kill XP: death victim=%u code=%08x owner=%u level=%u hero=%u summoned=%u killer=%u code=%08x owner=%u pos=(%.1f,%.1f) base=%u range=%.1f global-config=%.1f hero-table='%s' normal-table='%s'\n",
        (unsigned)(victim - globals.edicts), victim->data.UnitBalance->id, victim->s.player,
        victimLevel, victimHero, victim->summon_ability != 0,
        (unsigned)(killer - globals.edicts), killer->data.UnitBalance ? killer->data.UnitBalance->id : 0,
        killer->s.player, victim->s.origin2.x, victim->s.origin2.y, baseXP,
        G_KillXPMiscNum("HeroExpRange", WC3_XP_RANGE_DEFAULT),
        G_KillXPMiscNum("GlobalExperience", 1.0f),
        Stb_IniCacheFind(&game.config.misc, "Misc", "GrantHeroXP") ?: "<default>",
        Stb_IniCacheFind(&game.config.misc, "Misc", "GrantNormalXP") ?: "<default>");

    float const range = G_KillXPMiscNum("HeroExpRange", WC3_XP_RANGE_DEFAULT);

    FOR_LOOP(i, globals.num_edicts) {
        edict_t const *hero = &globals.edicts[i];
        cstring_t const reason = G_HeroKillXPRejectReason(hero, victim, killer, range);
        if (reason) {
            if (debug && G_KillXPDebugHeroCandidate(hero))
                fprintf(stderr, "WC3 kill XP: range candidate hero=%u code=%08x owner=%u level=%u rejected=%s distance=%.1f\n",
                    i, hero->data.UnitBalance ? hero->data.UnitBalance->id : 0,
                    hero->s.player, hero->unit_state->hero.level, reason,
                    Vector2_distance(&hero->s.origin2, &victim->s.origin2));
        } else {
            receivers++;
        }
    }

    /* Warcraft's GlobalExperience policy is a fallback: use global eligible
     * heroes only when no receiver is inside HeroExpRange. */
    bool const global = !receivers &&
        G_KillXPMiscNum("GlobalExperience",
            1.0f /* BZ_HARDCODED_DATA_FALLBACK: stock WC3 default. */) != 0.0f;
    if (global) {
        FOR_LOOP(i, globals.num_edicts) {
            edict_t const *hero = &globals.edicts[i];
            cstring_t const reason = G_HeroKillXPRejectReason(hero, victim, killer, -1.0f);
            if (reason) {
                if (debug && G_KillXPDebugHeroCandidate(hero))
                    fprintf(stderr, "WC3 kill XP: global candidate hero=%u code=%08x owner=%u level=%u rejected=%s distance=%.1f\n",
                        i, hero->data.UnitBalance ? hero->data.UnitBalance->id : 0,
                        hero->s.player, hero->unit_state->hero.level, reason,
                        Vector2_distance(&hero->s.origin2, &victim->s.origin2));
            } else {
                receivers++;
            }
        }
    }
    if (debug) fprintf(stderr, "WC3 kill XP: receivers victim=%u count=%u mode=%s base=%u\n",
        (unsigned)(victim - globals.edicts), receivers,
        global ? "global-fallback" : "range", baseXP);
    if (!receivers || !baseXP) {
        if (debug) fprintf(stderr, "WC3 kill XP: no-award victim=%u reason=%s\n",
            (unsigned)(victim - globals.edicts), !receivers ? "no-eligible-heroes" : "zero-base-xp");
        return;
    }

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *h = &globals.edicts[i];
        if (!G_HeroReceivesKillXP(h, victim, killer, global ? -1.0f : range)) {
            continue;
        }

        double factor = 1.0;
        double creepFactor = 1.0;
        double handicap = 1.0;
        /* HeroFactorXP is the neutral-creep reduction table indexed by the
         * receiving Hero's level. Enemy player-controlled units and Heroes do
         * not use this reduction, so level-5+ Heroes can keep progressing. */
        if (victim->s.player == PLAYER_NEUTRAL_AGGRESSIVE) {
            uint32_t const index = h->unit_state->hero.level ? h->unit_state->hero.level - 1 : 0;
            uint32_t const fallbackIndex = MIN(index,
                (uint32_t)(sizeof(WC3_XP_CREEP_FACTOR_DEFAULT) /
                           sizeof(WC3_XP_CREEP_FACTOR_DEFAULT[0]) - 1));
            creepFactor = (double)G_MiscListNum("HeroFactorXP", index,
                WC3_XP_CREEP_FACTOR_DEFAULT[fallbackIndex]) / 100.0;
            factor *= creepFactor;
        }
        if (h->s.player < game.max_clients) {
            /* The JASS native stores an XP multiplier (1.0 = 100%, 3.0 =
             * 300%); Blizzard.j's *BJ wrapper converts authored percentages
             * to this scale before calling SetPlayerHandicapXP. */
            handicap = (double)MAX(0.0f, game.clients[h->s.player].jass.handicap_xp);
            factor *= handicap;
        }

        double awardValue = ((double)baseXP / (double)receivers) * factor + 0.5;
        if (!isfinite(awardValue) || awardValue > (double)UINT32_MAX) {
            fprintf(stderr, "WC3 kill XP: computed award for player %u exceeds the XP limit; clamping\n",
                    h->s.player);
            awardValue = (double)UINT32_MAX;
        }
        if (awardValue < 0.0) awardValue = 0.0;
        uint32_t const award = (uint32_t)awardValue;
        if (debug) fprintf(stderr,
            "WC3 kill XP: award hero=%u code=%08x owner=%u level=%u xp-before=%u victim=%u receivers=%u base=%u creep-factor=%.3f handicap-multiplier=%.3f total-factor=%.3f award=%u\n",
            i, h->data.UnitBalance->id, h->s.player, h->unit_state->hero.level, h->unit_state->hero.xp,
            (unsigned)(victim - globals.edicts), receivers, baseXP,
            creepFactor, handicap, factor,
            award);
        if (award > 0 && UINT32_MAX - h->unit_state->hero.xp >= award) {
            G_HeroSetXP(h, h->unit_state->hero.xp + award);
        } else if (award > 0) {
            G_HeroSetXP(h, UINT32_MAX);
        }
        if (debug) fprintf(stderr, "WC3 kill XP: result hero=%u xp-after=%u level-after=%u\n",
            i, h->unit_state->hero.xp, h->unit_state->hero.level);
    }
}

/* Scripted hero revival (ReviveHero native): bring a dead hero back to life at
 * (x,y) with HP/mana set from the MiscGame revive factors (defaults: full life,
 * no mana).  Dead heroes persist (unit_decay_think) so the edict is still valid. */
bool G_ReviveHero(edict_t *ent, float x, float y) {
    float mana;

    if (!ent || !ent->inuse || !G_UnitIsHero(ent) || !M_IsDead(ent) ||
        (ent->aiflags & AI_SOUL_TRAPPED)) return false;
    if (G_HeroIsReviving(ent)) G_CancelHeroRevive(G_GetRevival(ent)->producer, ent);
    float const lifeFactor = G_MiscNum("HeroReviveLifeFactor", 1.0f);
    float const manaFactor = G_MiscNum("HeroReviveManaFactor", 0.0f);
    float const manaStart = G_MiscNum("HeroReviveManaStart", 0.0f);
    ent->svflags &= ~SVF_DEADMONSTER;
    ent->s.flags &= ~EF_NOT_SELECTABLE;
    ent->aiflags &= ~AI_HOLD_FRAME;
    ent->combatentity = NULL;
    revival_t *revival = G_AddRevival(ent);
    *revival = (revival_t){ .component = revival->component };
    ent->s.renderfx &= ~RF_HIDDEN;
    G_SetHealth(ent, MIN(ent->health.max_value, MAX(1.0f, ent->health.max_value * lifeFactor)));
    mana = ent->mana.max_value * manaFactor;
    if (ent->data.UnitBalance) mana += ent->data.UnitBalance->initialMana * manaStart;
    ent->mana.value = MAX(0.0f, MIN(ent->mana.max_value, mana));
    ent->s.origin2.x = x;
    ent->s.origin2.y = y;
    ent->s.origin.x = x;
    ent->s.origin.y = y;
    ent->s.origin.z = CM_GetHeightAtPoint(x, y);
    if (ent->s.flags & EF_FOW_BLOCKER) G_FowMarkBlockersDirty();
    G_ActivateUnitFood(ent);
    unit_stand(ent); /* back to a living idle state */
    gi.LinkEntity(ent);
    G_InvalidateUnitShortcutsForUnit(ent);
    return true;
}

void SP_monster_unit(edict_t *self) {
    self->movetype = unit_movedistance(self) > 0 ? MOVETYPE_STEP : MOVETYPE_NONE;
    self->die = unit_die;
    self->stand = unit_stand;
    self->birth = unit_birth;
    
    unit_setmove(self, &unit_move_stand);
    S_GoldMineInitUnit(self);
    monster_start(self);
}
