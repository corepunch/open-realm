/*
 * s_move.c — Move ability: movement orders for units.
 *
 * When a player right-clicks on empty ground, move_smartlocation() is called
 * on the server.  It creates a waypoint entity at the target position and
 * calls order_move() for each selected unit.
 *
 * order_move() sets the unit's goalentity to the waypoint and switches to the
 * movement state.  Each game frame, ai_move_walk() checks the remaining distance: if
 * the unit has arrived it switches to the stand (idle) state; otherwise it
 * rotates toward the goal and advances by one frame's worth of movement.
 *
 * Steering, collision-aware steps, route goals, and support heights are owned here.
 */
#include "s_skills.h"

/* With move-time collision (block-and-slide), "blocked" now means the unit
 * could not take a step this frame because it was boxed in — common and
 * transient while a group slides around obstacles.  These thresholds are
 * raised from the old free-move-plus-push values so units keep trying to
 * thread through instead of giving up the instant they are briefly packed. */
#define MOVE_BLOCKED_FRAMES 24
#define MOVE_SETTLE_FRAMES 8
#define MOVE_SLOT_MARGIN 8.0f
#define MOVE_MIN_SLOT_SPACING 16.0f
#define MOVE_ARRIVE_TOLERANCE 4.0f
#define MOVE_CONTACT_GRAZE 0.75f  /* contact-boundary slack so packed units can slide, not freeze */
#define EARTHQUAKE_MIN_MOVE_SPEED 140.0f
#define BZ_MOVE_FALLBACK_RETRY_MS 500 // milliseconds; bounds repeated unreachable floods; used as the retry interval

typedef struct {
    vec2_t point;
    float radius;
} moveSlot_t;

#define MOVE_SLIDE_STEP BZ_ROUTE_SLIDE_STEP
#define MOVE_SLIDE_RINGS BZ_ROUTE_SLIDE_RINGS
#define MOVE_SLIDE_RINGS_YIELD 2                               /* +/- 30 deg: faster unit holds its line */
#define MOVE_WORKER_QUEUE_TICKS 4                              /* same-stream blocker: queue before passing */
#define MOVE_WORKER_ESCAPE_TICKS 8                             /* widen bounded escape corridor after this */
#define MOVE_WORKER_CORRIDOR_RESET (30.0f * (float)M_PI / 180.0f)
#define MOVE_WORKER_MAX_DEVIATION 5.0f                         /* collision radii */
#define MOVE_WORKER_ESCAPE_DEVIATION 6.0f                      /* collision radii */
#define MOVE_WORKER_MAX_RETREAT 4.0f                           /* collision radii behind the corridor origin */
#define MAX_MOVE_COLLIDERS     256
#define MOVE_LOCAL_IDLE_BLOCKERS 64
#define MOVE_DETOUR_RETRY_MS 500u
#define MOVE_DETOUR_REACH_CELLS 20.0f

typedef enum {
    MOVE_AVOID_GENERIC,
    MOVE_AVOID_RESOURCE_WORKER,
    MOVE_AVOID_STATIC_ONLY,
} moveAvoidPolicy_t;

typedef enum {
    MOVE_COLLIDE_UNITS,
    MOVE_IGNORE_UNITS,
} moveCollisionPolicy_t;

typedef enum {
    WC3_MOVE_GROUND,
    WC3_MOVE_AIR,
    WC3_MOVE_SEA,
    WC3_MOVE_AMPHIBIOUS,
    WC3_MOVE_DISABLED,
} wc3MovementClass_t;

typedef struct { cstring_t name; wc3MovementClass_t movement_class; } wc3MovementTypeMap_t;
/* UnitData movetp values; unknown authored values (retail uses "_") are disabled. */
static wc3MovementTypeMap_t const movement_types[] = {
    { "foot", WC3_MOVE_GROUND }, { "horse", WC3_MOVE_GROUND },
    { "hover", WC3_MOVE_GROUND }, { "fly", WC3_MOVE_AIR },
    { "float", WC3_MOVE_SEA }, { "amph", WC3_MOVE_AMPHIBIOUS },
};
static edict_t *trymove_self = NULL;
static edict_t *trymove_blocker = NULL;  /* unit that rejected the last candidate (NULL = clear or terrain) */
static edict_t *trymove_colliders[MAX_MOVE_COLLIDERS];

static void unit_apply_heading(edict_t *self, vec2_t const *dir, moveAvoidPolicy_t policy);
static bool move_fallback_steer(edict_t *self, moveAvoidPolicy_t policy);
static bool move_displacement_steer(edict_t *self, moveAvoidPolicy_t policy);
static void move_local_route_clear(edict_t *self);

#define MOVE_ROUTE_RESUME_MS 500u

static void move_route_resume_save(edict_t *self, edict_t *goal, float radius,
                                  uint8_t blocked_flags, vec2_t const *direction) {
    if (!self || !goal || !direction || Vector2_len(direction) <= 0.001f) return;
    self->movement->route_resume_direction = *direction;
    self->movement->route_resume_goal = goal;
    self->movement->route_resume_goal_origin = goal->s.origin2;
    self->movement->route_resume_goal_spawn = goal->spawn_time;
    self->movement->route_resume_time = level.time;
    self->movement->route_resume_revision = CM_GetPathRevision();
    self->movement->route_resume_radius = radius;
    self->movement->route_resume_flags = blocked_flags;
    self->movement->route_resume_valid = true;
}

static bool move_route_resume(edict_t *self, edict_t *goal, float radius,
                              uint8_t blocked_flags, vec2_t *direction) {
    if (!self || !self->movement || !goal || !direction || !self->movement->route_resume_valid ||
        self->movement->route_resume_goal != goal ||
        self->movement->route_resume_goal_spawn != goal->spawn_time ||
        Vector2_distance(&self->movement->route_resume_goal_origin, &goal->s.origin2) > 128.0f ||
        fabsf(self->movement->route_resume_radius - radius) >= 0.01f ||
        self->movement->route_resume_flags != blocked_flags ||
        self->movement->route_resume_revision != CM_GetPathRevision() ||
        (uint32_t)(level.time - self->movement->route_resume_time) > MOVE_ROUTE_RESUME_MS)
        return false;
    *direction = self->movement->route_resume_direction;
    if (Vector2_len(direction) <= 0.001f) return false;
    vec2_t const next = Vector2_mad(&self->s.origin2,
                                     MIN(1.0f, 8.0f / Vector2_len(direction)), direction);
    return CM_LineIsPathableForRadiusFlags(&self->s.origin2, &next,
                                            radius, blocked_flags);
}

#ifdef WC3_DEBUG_ROUTING
static bool move_route_wait_debug_enabled(void) {
    cstring_t value = gi.CvarString ? gi.CvarString("wc3_route_wait_debug", "0") : "0";
    return value && atoi(value) != 0;
}

static cstring_t move_diag_state_name(moveDiagState_t state) {
    return state == MOVE_DIAG_ROUTE_WAIT ? "route_wait" : "none";
}

static void move_route_wait_diag(edict_t *self, bool waiting, moveDiagState_t resume_state) {
    cmPathJobStatus_t job;
    edict_t *goal;
    if (!self) return;
    goal = self->goalentity && self->goalentity->inuse ? self->goalentity : NULL;
    if (waiting) {
        if (self->movement->path_wait_active) return;
        self->movement->path_wait_active = true;
        self->movement->path_wait_start = level.time;
        self->movement->path_wait_goal_number = goal ? goal->s.number : 0;
        self->movement->path_wait_goal_spawn = goal ? goal->spawn_time : 0;
        self->movement->path_wait_origin = self->s.origin2;
        if (!move_route_wait_debug_enabled()) return;
        CM_GetPathJobStatus(&job);
        fprintf(stderr,
            "WC3_ROUTE_WAIT begin t=%u unit=%u rawcode=%08x owner=%u pos=%.1f,%.1f goal=%u@%u goal_rawcode=%08x goal_owner=%u goalpos=%.1f,%.1f collision=%.1f active=%u requester=%u jobgoal=%u target=%d,%d pending=%u queued=%u work=%u\n",
            (unsigned)level.time, (unsigned)self->s.number, (unsigned)self->class_id,
            (unsigned)self->s.player, self->s.origin2.x, self->s.origin2.y,
            (unsigned)(goal ? goal->s.number : 0), (unsigned)(goal ? goal->spawn_time : 0),
            (unsigned)(goal ? goal->class_id : 0), (unsigned)(goal ? goal->s.player : 0),
            goal ? goal->s.origin2.x : 0.0f, goal ? goal->s.origin2.y : 0.0f,
            self->collision, job.active, job.requester_number,
            job.goal_number, job.target_cell_x, job.target_cell_y,
            (unsigned)job.pending_cells, (unsigned)job.pending_jobs, (unsigned)job.work_done);
        return;
    }
    if (!self->movement->path_wait_active) return;
    self->movement->path_wait_active = false;
    if (!move_route_wait_debug_enabled()) return;
    CM_GetPathJobStatus(&job);
    fprintf(stderr,
        "WC3_ROUTE_WAIT end t=%u unit=%u rawcode=%08x duration=%u start_goal=%u@%u goal=%u@%u pos=%.1f,%.1f dpos=%.1f,%.1f result=%s flow=%u direct=%u route=%u active=%u requester=%u jobgoal=%u target=%d,%d pending=%u queued=%u work=%u\n",
        (unsigned)level.time, (unsigned)self->s.number, (unsigned)self->class_id,
        (unsigned)(level.time - self->movement->path_wait_start),
        (unsigned)self->movement->path_wait_goal_number, (unsigned)self->movement->path_wait_goal_spawn,
        (unsigned)(goal ? goal->s.number : 0), (unsigned)(goal ? goal->spawn_time : 0),
        self->s.origin2.x, self->s.origin2.y,
        self->s.origin2.x - self->movement->path_wait_origin.x,
        self->s.origin2.y - self->movement->path_wait_origin.y,
        move_diag_state_name(resume_state), (unsigned)self->movement->flow_generation,
        self->movement->flow_direct, self->movement->path.valid,
        job.active, job.requester_number,
        job.goal_number, job.target_cell_x, job.target_cell_y,
        (unsigned)job.pending_cells, (unsigned)job.pending_jobs, (unsigned)job.work_done);
}
#else
#define move_route_wait_diag(self, waiting, resume_state) ((void)0)
#endif

/* Keep a failed exceptional route search from monopolizing the frame while
 * the same goal remains unreachable; order changes clear this state below. */
static bool move_fallback_throttled(edict_t *self, vec2_t const *target, float radius) {
    if (self->movement->flow_fallback_state == MOVE_FALLBACK_APPLIED &&
        self->movement->flow_fallback_goal == self->goalentity &&
        self->movement->flow_fallback_goal_spawn ==
            (self->goalentity ? self->goalentity->spawn_time : 0) &&
        self->movement->flow_fallback_revision == CM_GetPathRevision() &&
        Vector2_distance(&self->movement->flow_fallback_target, target) < 0.01f) {
        self->movement->flow_unreachable = true;
        return true;
    }
    if (self->movement->flow_fallback_state != MOVE_FALLBACK_RETRY)
        return false;
    if (self->movement->flow_fallback_goal != self->goalentity ||
        fabsf(self->movement->flow_fallback_target.x - target->x) >= 0.01f ||
        fabsf(self->movement->flow_fallback_target.y - target->y) >= 0.01f ||
        fabsf(self->movement->flow_fallback_radius - radius) >= 0.01f ||
        self->movement->flow_fallback_goal_spawn !=
            (self->goalentity ? self->goalentity->spawn_time : 0) ||
        self->movement->flow_fallback_revision != CM_GetPathRevision() ||
        (uint32_t)(level.time - self->movement->flow_fallback_time) >= BZ_MOVE_FALLBACK_RETRY_MS) {
        self->movement->flow_fallback_state = MOVE_FALLBACK_NONE;
        return false;
    }
    self->movement->flow_unreachable = true;
    return true;
}

/* Wrap an angle delta into [-PI, PI]. */
static float angle_wrap(float a) {
    while (a > (float)M_PI)  a -= 2.0f * (float)M_PI;
    while (a < -(float)M_PI) a += 2.0f * (float)M_PI;
    return a;
}

/* unit_changeangle is defined lower down — it needs the move-validity test and
 * the give-way helpers, which are declared below. */

/* A unit is actively executing a ground move order (right-click move). */
bool unit_is_walking(edict_t const *ent) {
    return G_UnitIsMoving(ent) && ent->currentmove && ent->currentmove->proc == CAbilityMove;
}

/* Location orders own a legal ground endpoint; interaction orders route to an
 * entity centre and let their behavior-specific range decide arrival. */
static bool unit_routes_to_location(edict_t const *ent) {
    if (!ent->currentmove)
        return false;
    if (ent->currentmove->proc == CAbilityMove || ent->currentmove->proc == CAbilityPatrol)
        return true;
    return ent->currentmove->proc == CAbilityAttack && ent->goalentity == ent->orders->attackmove_waypoint;
}

/* Construction can temporarily split a location order's route. Keep the
 * mover standing at its best reachable endpoint until the footprint changes. */
static bool move_has_active_construction(void) {
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = &g_edicts[i];
        if (ent->inuse && !(ent->s.flags & EF_NOT_SELECTABLE) &&
            G_UnitIsStructure(ent) && G_GetConstruction(ent))
            return true;
    }
    return false;
}


/* Unit's effective current move speed.  Group moves travel at the slowest
 * member's speed so the selection stays a cohesive formation instead of
 * stringing out (WC3); the cap is gated on the move state so it never leaks
 * into a later attack/harvest order that reuses this.  Using the *capped*
 * speed means members of one group compare equal (no give-way within a group). */
static float unit_apply_earthquake_speed(edict_t const *unit, float speed) {
    float reduction = S_EarthquakeMoveReduction(unit);
    if (reduction <= 0.0f) return speed;
    /* Stock Earthquake cannot force a normally faster unit below 140, and it
     * must never speed up a custom unit whose authored speed is already lower. */
    return MIN(speed, MAX(EARTHQUAKE_MIN_MOVE_SPEED, speed * (1.0f - reduction)));
}

/* Group-cap refresh uses the live Move leg rather than original selection.
 * A member that finished, died, or started another order stops contributing.
 * Refresh the entire group together at most once per 100 simulation ms;
 * do not retain a second physical-group registry or scan every move tick. */
static void move_refresh_group_speed(edict_t *self) {
    movement_t *movement = self->movement;
    uint32_t count = 0;
    float slowest = 0;
    uint32_t const now = G_Time();
    if (!movement || !movement->group_move_id || !move_is_active_order_walk(self)) return;
    if (movement->group_speed_checked &&
        (uint32_t)(now - movement->group_speed_checked_at) < 100u) return;

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *member = globals.edicts + i;
        if (!member->inuse || !member->movement || M_IsDead(member) ||
            !move_is_active_order_walk(member) ||
            member->movement->group_move_id != movement->group_move_id) continue;
        float const speed = unit_effective_speed(member);
        if (speed <= 0) continue;
        if (!count || speed < slowest) slowest = speed;
        count++;
    }
    /* All current members share the same cap and refresh stamp, so a speed
     * modifier cannot give one selected unit a different formation cap. */
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *member = globals.edicts + i;
        if (!member->inuse || !member->movement ||
            member->movement->group_move_id != movement->group_move_id ||
            !move_is_active_order_walk(member)) continue;
        member->movement->group_speed = count > 1 ? slowest : 0;
        member->movement->group_last_effective_speed = unit_effective_speed(member);
        member->movement->group_speed_checked_at = now;
        member->movement->group_speed_checked = true;
    }
}

static float unit_current_speed(edict_t const *self) {
    float speed = unit_effective_speed((edict_t *)self);
    if (self->movement && self->movement->group_move_id) {
        /* A member's speed modifier can change between scheduled 100 ms
         * group refreshes. Immediately resample its active leg on any actual
         * effective-speed change, including a slow expiring; all unchanged
         * members still use the bounded refresh cadence. */
        if (self->movement->group_speed_checked &&
            fabsf(speed - self->movement->group_last_effective_speed) > 0.001f)
            self->movement->group_speed_checked = false;
        move_refresh_group_speed((edict_t *)self);
    }
    if (self->movement && self->movement->group_speed > 0 && self->movement->group_speed < speed && unit_is_walking(self))
        speed = self->movement->group_speed;
    return MAX(0.0f, speed);
}

float unit_movedistance(edict_t *self) {
    return 10 * unit_current_speed(self) / FRAMETIME;
}

/* --- Collision-aware movement (block-and-slide) ---------------------------
 *
 * A unit only commits a step into a position that is valid for its movement class
 * and of other units' collision circles.  When the steered heading is blocked
 * it tries progressively larger left/right deflections ("sliding"), so units
 * flow around obstacles instead of plowing through them.  Idle units are hard,
 * immovable obstacles: walking into one never displaces it (the WC3 invariant
 * that the old post-move push solver violated). */

static bool unit_is_flying(edict_t const *ent) {
    return ent && (ent->aiflags & AI_FLYING) != 0;
}

static cstring_t unit_movement_type_name(edict_t const *ent) {
    return ent && ent->data.UnitData ? ent->data.UnitData->moveTypeName : NULL;
}

static wc3MovementClass_t unit_movement_class(edict_t const *ent) {
    cstring_t const movetp = unit_movement_type_name(ent);

    if (unit_is_flying(ent)) return WC3_MOVE_AIR;
    if (!movetp || !*movetp) return WC3_MOVE_GROUND;
    FOR_LOOP(i, sizeof(movement_types) / sizeof(*movement_types))
        if (!strcmp(movetp, movement_types[i].name)) return movement_types[i].movement_class;
    return WC3_MOVE_DISABLED;
}

uint8_t M_UnitStaticPathingFlags(edict_t const *ent) {
    switch (unit_movement_class(ent)) {
    case WC3_MOVE_AIR: return CM_PATHING_UNFLYABLE;
    case WC3_MOVE_SEA: return CM_PATHING_UNSWIMMABLE;
    case WC3_MOVE_AMPHIBIOUS:
        return CM_PATHING_REQUIRE_ALL | CM_PATHING_UNWALKABLE | CM_PATHING_UNSWIMMABLE;
    default: return CM_PATHING_UNWALKABLE;
    }
}

typedef enum {
    MOVE_DOMAIN_NONE   = 0,
    MOVE_DOMAIN_GROUND = 1 << 0,
    MOVE_DOMAIN_SEA    = 1 << 1,
    MOVE_DOMAIN_AIR    = 1 << 2,
} moveCollisionDomain_t;

static uint8_t unit_collision_domains(edict_t const *ent) {
    if (!ent) return MOVE_DOMAIN_NONE;
    /* Structures remain precise ground/sea blockers in addition to their
     * authored footprint, avoiding leakage through coarse 32u pathing cells. */
    if (G_UnitIsStructure(ent)) return MOVE_DOMAIN_GROUND | MOVE_DOMAIN_SEA;
    switch (unit_movement_class(ent)) {
    case WC3_MOVE_AIR: return MOVE_DOMAIN_AIR;
    case WC3_MOVE_SEA: return MOVE_DOMAIN_SEA;
    case WC3_MOVE_AMPHIBIOUS: return MOVE_DOMAIN_GROUND | MOVE_DOMAIN_SEA;
    case WC3_MOVE_DISABLED: return MOVE_DOMAIN_NONE;
    default: return MOVE_DOMAIN_GROUND;
    }
}

static uint8_t pathing_collision_domains(uint8_t mover_flags) {
    uint8_t domains = 0;
    if (mover_flags & CM_PATHING_UNWALKABLE) domains |= MOVE_DOMAIN_GROUND;
    if (mover_flags & CM_PATHING_UNSWIMMABLE) domains |= MOVE_DOMAIN_SEA;
    if (mover_flags & CM_PATHING_UNFLYABLE) domains |= MOVE_DOMAIN_AIR;
    return domains ? domains : MOVE_DOMAIN_GROUND;
}

bool M_UnitsShareCollisionDomain(edict_t const *a, edict_t const *b) {
    return (unit_collision_domains(a) & unit_collision_domains(b)) != 0;
}

/* Command-time obstacle stamping is game-owned: the shared router asks which
 * pathing channels this blocker occupies for the requesting mover policy. */
uint8_t M_UnitDynamicPathingFlags(edict_t const *ent, uint8_t mover_flags) {
    uint8_t const overlap = unit_collision_domains(ent) & pathing_collision_domains(mover_flags);

    if (!overlap) return 0;
    if (mover_flags & CM_PATHING_REQUIRE_ALL)
        return mover_flags & (CM_PATHING_UNWALKABLE | CM_PATHING_UNFLYABLE | CM_PATHING_UNSWIMMABLE);
    if (overlap & MOVE_DOMAIN_AIR) return CM_PATHING_UNFLYABLE;
    if (overlap & MOVE_DOMAIN_SEA) return CM_PATHING_UNSWIMMABLE;
    return CM_PATHING_UNWALKABLE;
}

/* Warsmash MovementType.DISABLED: a unit row whose movetp names no movement type is pathable anywhere and
 * collides with nothing. Retail UnitData authors "_" on every building and scenery unit, so this is the
 * class that keeps a scripted pedestal or structure exactly where CreateUnit/SetUnitPosition put it.
 * A row with no movetp cell at all stays mobile: retail always authors the column, so absence is a
 * partial row rather than a statement about movement. */
bool M_UnitMoveDisabled(edict_t const *ent) {
    return unit_movement_class(ent) == WC3_MOVE_DISABLED;
}

/* BoxEdicts predicate: solid units/buildings sharing this mover's collision
 * layer.  Excludes self, hollow entities, zero-collision entities (waypoints,
 * effects, missiles), and the opposite air/ground layer (flyers and ground
 * units pass through each other). */
static bool filter_blockers(edict_t const *ent) {
    destructable_t const *dstr;
    if (ent == trymove_self || IS_HOLLOW(ent) || ent->collision <= 0.0f)
        return false;
    /* An alive walkable destructable is a ground surface, not a circle-shaped
     * obstacle. Its authored path texture remains responsible for deck edges.
     * Every spawned destructable carries its record, so one lookup classifies it. */
    dstr = G_GetDestructable(ent);
    if (dstr && !dstr->dead &&
        dstr->placement_solid && ent->pathtex &&
        ent->data.DestructableData && ent->data.DestructableData->walkable) return false;
    /* Trees have collisionSize 0 (they block only via their baked footprint) so
     * they are already excluded above; buildings keep a real collision circle
     * and ARE counted here — relying on the terrain footprint alone lets units
     * leak through coarse 32u cells. Ground, sea and air movers otherwise only
     * collide when their Warsmash-style movement domains overlap. */
    return M_UnitsShareCollisionDomain(ent, trymove_self);
}

/* Distance from point p to the segment [a,b]. */
static float point_segment_distance(vec2_t const *a, vec2_t const *b, vec2_t const *p) {
    vec2_t const ab = Vector2_sub(b, a);
    vec2_t const ap = Vector2_sub(p, a);
    float const ab2 = ab.x * ab.x + ab.y * ab.y;
    float t = ab2 > 0.0001f ? (ap.x * ab.x + ap.y * ab.y) / ab2 : 0.0f;
    if (t < 0.0f) t = 0.0f;
    else if (t > 1.0f) t = 1.0f;
    vec2_t const closest = { a->x + t * ab.x, a->y + t * ab.y };
    return Vector2_distance(&closest, p);
}

static bool move_wisp_egress_tree_valid(edict_t const *self) {
    edict_t const *tree;
    return self && self->orders && self->orders->wisp_egress_active &&
        (tree = self->orders->wisp_egress_tree) && tree->inuse &&
        tree->spawn_time == self->orders->wisp_egress_tree_spawn_time && tree->pathtex;
}

/* Test a short egress corridor. Static pathing is a combined map, so permit a
 * blocked sample only where the harvested tree's own authored footprint covers
 * it. Terrain and any other tree/building remain authoritative blockers. */
static bool move_wisp_egress_corridor_clear(edict_t const *self, edict_t const *tree,
                                             vec2_t const *target, uint8_t flags) {
    float const step = MAX(2.0f, CM_PathCellWorldSize() * 0.25f);
    float const length = Vector2_distance(&self->s.origin2, target);
    int const samples = MAX(1, (int)ceilf(length / step));
    FOR_LOOP(i, samples + 1) {
        float const t = (float)i / (float)samples;
        vec2_t const p = { self->s.origin2.x + (target->x - self->s.origin2.x) * t,
                            self->s.origin2.y + (target->y - self->s.origin2.y) * t };
        if (CM_PointIsPathableForRadiusFlags(&p, self->collision, flags)) continue;
        float const tree_dist = CM_DistanceToPathingFootprintFlags(tree, &p, flags);
        if (!CM_TerrainPointIsWalkable(&p) || tree_dist > self->collision + CM_PathCellWorldSize())
            return false;
        FOR_LOOP(n, globals.num_edicts) {
            edict_t const *other = EDICT_NUM(n);
            if (other == tree || !other->inuse || !other->pathtex ||
                (other->s.renderfx & RF_HIDDEN)) continue;
            float const other_dist = CM_DistanceToPathingFootprintFlags(other, &p, flags);
            /* Adjacent tree footprints may touch the spawn point. They do not
             * own that overlapping sample while it is still inside the
             * harvested tree, but become blockers as the corridor approaches
             * their footprint more closely than the harvested one. */
            if (other_dist + 1.0f < tree_dist && other_dist <= self->collision + CM_PathCellWorldSize())
                return false;
        }
    }
    return true;
}

static bool move_wisp_egress_choose_target(edict_t *self, uint8_t flags) {
    edict_t *tree = self->orders->wisp_egress_tree;
    float const cell = MAX(4.0f, CM_PathCellWorldSize() * 0.5f);
    float const radius = (float)MAX(tree->pathtex->width, tree->pathtex->height) * CM_PathCellWorldSize() * 0.5f +
        self->collision + CM_PathCellWorldSize() * 2.0f;
    float best = FLT_MAX;
    vec2_t chosen = {0, 0};
    bool found = false;
    for (float y = tree->s.origin2.y - radius; y <= tree->s.origin2.y + radius; y += cell) {
        for (float x = tree->s.origin2.x - radius; x <= tree->s.origin2.x + radius; x += cell) {
            vec2_t const p = {x, y};
            float const d = Vector2_distance(&self->s.origin2, &p);
            if (d >= best || !CM_PointIsPathableForRadiusFlags(&p, self->collision, flags)) continue;
            if (!move_wisp_egress_corridor_clear(self, tree, &p, flags)) continue;
            best = d;
            chosen = p;
            found = true;
        }
    }
    self->orders->wisp_egress_target_valid = found;
    if (found) self->orders->wisp_egress_target = chosen;
    return found;
}

void M_StartWispTreeEgress(edict_t *self, edict_t *tree) {
    if (!self || !tree || !tree->inuse || !tree->pathtex || !G_ActorHasSkill(self, "Awha")) return;
    self->orders->wisp_egress_tree = tree;
    self->orders->wisp_egress_tree_spawn_time = tree->spawn_time;
    self->orders->wisp_egress_active = true;
    self->orders->wisp_egress_target_valid = false;
}

/* A mover can legally end up inside a baked static footprint: the primary
 * builder stands on the site it just started, and scripted/teleported units may
 * be inside a structure.  Static routing has no legal node there, so route
 * fields cannot help.  Instead the mover walks out to the nearest pathable
 * point; ordinary route logic resumes as soon as it clears the footprint. */
static bool move_origin_static_blocked(edict_t const *self) {
    if (!self || G_UnitHasFlag(self, UNIT_FLAG_NO_PATHING)) return false;
    return !CM_PointIsPathableForRadiusFlags(&self->s.origin2, self->collision,
                                             M_UnitStaticPathingFlags(self));
}

static bool move_egress_begin(edict_t *self) {
    vec2_t target;

    if (!self || !self->movement) return false;
    if (!move_origin_static_blocked(self)) {
        self->movement->egress_valid = false;
        return false;
    }
    if (self->movement->egress_valid) return true;
    if (!CM_ClosestPathablePointForRadiusFlags(&self->s.origin2, self->collision,
                                               M_UnitStaticPathingFlags(self), &target))
        return false;
    self->movement->egress_target = target;
    self->movement->egress_valid = true;
    return true;
}

/* While egressing, only steps that do not move away from the legal exit point
 * are accepted; this keeps the escape local instead of letting the mover slip
 * through unrelated walls. */
static bool move_egress_step(edict_t const *self, vec2_t const *cand) {
    float const current = Vector2_distance(&self->s.origin2, &self->movement->egress_target);
    float const next = Vector2_distance(cand, &self->movement->egress_target);
    return next <= current + 0.01f;
}

/* Is the position 'cand' free for 'self' (static world + other units)?  On a
 * unit rejection, records the blocking unit in trymove_blocker (NULL otherwise)
 * so the slide can apply speed-priority give-way.
 *
 * 'allow_egress' is set by movement stepping: a mover standing inside a blocked
 * static footprint may leave it even though the origin/intermediate cells fail
 * the radius query.  Placement and arrival queries pass false so a point still
 * has to be legal ground on its own. */
static bool move_is_valid_policy(edict_t *self, vec2_t const *cand,
                                 moveCollisionPolicy_t collision_policy,
                                 bool allow_egress) {
    uint8_t const blocked_flags = M_UnitStaticPathingFlags(self);
    trymove_blocker = NULL;
    /* Pathing-disabled units (SetUnitPathing(false), scripted moves) ignore
     * all collision, matching the old unconditional translate. */
    if (G_UnitHasFlag(self, UNIT_FLAG_NO_PATHING))
        return true;

    /* Static world: terrain + baked building footprints (pathmap.original). */
    bool const egress = allow_egress && self->movement && self->movement->egress_valid &&
        move_egress_step(self, cand);
    bool const wisp_egress = !egress && move_wisp_egress_tree_valid(self) &&
        !CM_PointIsPathableForRadiusFlags(&self->s.origin2, self->collision, blocked_flags);
    if (egress) {
        /* Leaving blocked static pathing: neither the origin nor intermediate
         * cells can pass the radius query, so only live units constrain it. */
    } else if (wisp_egress) {
        if (!move_wisp_egress_corridor_clear(self, self->orders->wisp_egress_tree, cand, blocked_flags)) {
            return false;
        }
    } else if (!CM_PointIsPathableForRadiusFlags(cand, self->collision, blocked_flags)) {
        return false;
    }
    /* WC3's pathing grid rejects a swept step that cuts a diagonal corner. Keep
     * the escape case for units spawned inside stale/changed pathing, where the
     * endpoint remains the authoritative legal position. */
    if (!egress &&
        CM_PointIsPathableForRadiusFlags(&self->s.origin2, self->collision, blocked_flags) &&
        !CM_LineIsPathableForRadiusFlags(&self->s.origin2, cand, self->collision, blocked_flags))
        return false;

    if (collision_policy == MOVE_IGNORE_UNITS)
        return true;

    /* Dynamic units: precise circle test.  The "don't deepen penetration" rule
     * ignores a neighbour the unit already overlaps unless the candidate moves
     * closer to it, so units that start overlapped (spawn / blink / a building
     * dropped on them) can still slide apart instead of dead-locking. */
    /* Broad-phase box must cover the whole swept segment (origin -> cand), not
     * just the endpoint: a fast unit's step spans many units, and a box centred
     * on cand would miss a blocker sitting near the START of the path — letting
     * the unit jump clean over it.  BoxEdicts tests each entity's bounds (which
     * already extend by its own collision radius), so inflating by self's radius
     * is enough to catch any blocker within rr of the corridor. */
    float const reach = self->collision + 1.0f;
    float const ox = self->s.origin2.x, oy = self->s.origin2.y;
    box2_t const box = {
        { (ox < cand->x ? ox : cand->x) - reach, (oy < cand->y ? oy : cand->y) - reach },
        { (ox > cand->x ? ox : cand->x) + reach, (oy > cand->y ? oy : cand->y) + reach },
    };
    trymove_self = self;
    uint32_t const num = gi.BoxEdicts(&box, trymove_colliders, MAX_MOVE_COLLIDERS, filter_blockers);
    FOR_LOOP(i, num) {
        edict_t *const b = trymove_colliders[i];
        float const rr = self->collision + b->collision;
        /* Swept test: the unit's whole PATH this tick (origin -> cand) must
         * clear b, not just the endpoint — otherwise a fast unit (step ~one
         * cell) jumps clean over a smaller unit between ticks.  Mirrors WC3's
         * swept-circle collision. */
        float const seg_d = point_segment_distance(&self->s.origin2, cand, &b->s.origin2);
        if (seg_d >= rr)
            continue;  /* the swept path clears b */
        float const cur_d = Vector2_distance(&self->s.origin2, &b->s.origin2);
        if (cur_d < rr && seg_d >= cur_d - 0.5f)
            continue;  /* already overlapping b: allow only a step whose path does
                        * not go deeper into b — lets it separate, never slide
                        * tangentially or jump THROUGH it. */
        /* A unit resting exactly on another unit's collision boundary has no
         * 15-degree step that clears the circle: every chord cuts inside, so
         * generic slide and the worker pass both report "no candidate" and the
         * unit freezes in the Walk cycle.  Allow a grazing step that never
         * comes closer than the contact tolerance; it may shave at most that
         * much overlap and lets packed units slide along each other instead of
         * locking up.  The tolerance scales with the pair radius: a fixed
         * world-unit slack would be a whole collision diameter for tiny
         * test/creep units and would let a step land on the blocker's centre. */
        float const graze = MIN(MOVE_CONTACT_GRAZE, rr * 0.02f + 0.01f);
        if (cur_d <= rr + graze && seg_d >= rr - graze)
            continue;
        trymove_blocker = b;
        return false;
    }
    return true;
}

static bool move_is_valid(edict_t *self, vec2_t const *cand) {
    return move_is_valid_policy(self, cand, MOVE_COLLIDE_UNITS, true);
}

/* Shared steering uses the same static-only policy as resource interaction movement. */
static bool move_static_is_valid(edict_t *self, vec2_t const *cand) {
    return move_is_valid_policy(self, cand, MOVE_IGNORE_UNITS, true);
}

/* Public: would 'pos' be a free standing spot for 'self' (terrain + units)?
 * Used by the move arrival to avoid snapping a unit onto an occupied goal. */
bool M_MoveIsValid(edict_t *self, vec2_t const *pos) {
    /* A placement/arrival query never inherits the egress bypass: the point
     * must be legal ground for the unit on its own. */
    return move_is_valid_policy(self, pos, MOVE_COLLIDE_UNITS, false);
}

static void unit_commit_step(edict_t *self, vec2_t const *cand) {
    if (self->s.flags & EF_FOW_BLOCKER) G_FowMarkBlockersDirty();
    self->s.origin2 = *cand;
    self->s.origin.x = cand->x;
    self->s.origin.y = cand->y;
    gi.LinkEntity(self);
    /* Reaching legal ground ends a footprint egress; the next think resumes
     * ordinary direct/flow routing. */
    if (self->movement && self->movement->egress_valid &&
        !move_origin_static_blocked(self))
        self->movement->egress_valid = false;
    if (self->movement->route_resume_active && self->movement->route_resume_goal &&
        self->movement->route_resume_goal->inuse) {
        self->movement->route_resume_time = level.time;
        self->movement->route_resume_goal_origin = self->movement->route_resume_goal->s.origin2;
    }
}

/* Walking is a translation pose, not a request pose. Preserve the
 * existing Stand clip while a route is pending or movement speed is zero. */
static void move_stand_without_translation(edict_t *self) {
    /* An already requested Stand may not have become the current sequence
     * yet. Do not restart the request while the model catches up. */
    if (self->animation_request && !strcasecmp(self->animation_request, "stand"))
        return;
    if (!G_AnimationHasPrimary(self->animation, "stand") || self->animation_request)
        unit_setanimation(self, "stand");
}

/* Advance the unit one tick.  Avoidance is decided ONCE per tick in
 * unit_changeangle (which picks a free heading via unit_desired_heading and
 * turns the facing toward it); this function only commits the step.  WC3 moves a
 * unit ALONG ITS FACING, so we try the facing first; if the facing momentarily
 * lags into an obstacle while it is still turning toward the chosen heading, we
 * fall back to that already-validated heading so the unit keeps progressing
 * around the obstacle instead of stalling.
 *
 * We deliberately do NOT run a second deflection search here.  The previous
 * version searched +/- slide rings off the (turn-rate-lagged) facing, which
 * disagreed with the heading unit_changeangle had already chosen and re-decided
 * a different direction every tick — that disagreement is what made units
 * visibly rotate/wobble and crab sideways past each other and trees. */
/* A lumber worker which has made no approach progress for a prolonged
 * interval waits instead of repeatedly stepping away from its tree. A newly
 * opened forward step is retried each frame and resumes the existing order. */
static bool move_lumber_reverses_step(edict_t const *self, vec2_t const *point, float step) {
    (void)step;
    if (!self->orders || !self->goalentity || self->orders->resource_goal != self->goalentity ||
        self->goalentity->targtype != TARG_TREE || !self->movement ||
        self->movement->blocked_frames < 20) return false;
    return Vector2_distance(point, &self->goalentity->s.origin2) >=
        Vector2_distance(&self->s.origin2, &self->goalentity->s.origin2) - 0.01f;
}

static void unit_moveindirection_policy(edict_t *self,
                                        moveCollisionPolicy_t collision_policy) {
    if (self->aiflags & AI_IMMOBILE) return;
    G_BeginMovement(self);
    uint8_t const blocked_flags = M_UnitStaticPathingFlags(self);
    bool const wisp_egress = move_wisp_egress_tree_valid(self) &&
        !CM_PointIsPathableForRadiusFlags(&self->s.origin2, self->collision, blocked_flags);

    if (self->aiflags & AI_IMMOBILE) {
        move_route_wait_diag(self, false, MOVE_DIAG_NONE);
        return;
    }

    /* unit_changeangle* clears both routing fields before resolving this
     * tick's heading.  A resumable cache miss deliberately leaves both clear;
     * in that state there is no valid movement decision yet.  Never commit a
     * step using the unit's previous facing/heading while the requested route
     * is still being built.  This is the common safety net for Move, Harvest,
     * Patrol, Attack, Build, Repair, and resource-return walkers. */
    if (!wisp_egress && !self->movement->flow_direct && !self->movement->path.valid && self->movement->flow_generation == 0 &&
        !self->movement->route_resume_active) {
        move_route_wait_diag(self, true, MOVE_DIAG_ROUTE_WAIT);
        move_stand_without_translation(self);
        return;
    }

    /* A field handle only identifies cached routing state. The current cell
     * may have no descending direction yet (or may be blocked), so it is not
     * proof that this tick has a valid heading. Keep the authored order and
     * wait for a fresh steering decision instead of translating on old facing. */
    if (!wisp_egress && !self->movement->displacement_active &&
        (self->movement->nav_state == MOVE_NAV_WAITING ||
         self->movement->nav_state == MOVE_NAV_BLOCKED_RETRY) &&
        !self->movement->flow_direct && !self->movement->path.valid &&
        !self->movement->route_resume_active) {
        move_stand_without_translation(self);
        return;
    }

    /* The router cannot produce a legal starting node from inside a harvested
     * tree. Egress to a nearby globally pathable point, then resume the order. */
    if (wisp_egress) {
        if (!self->orders->wisp_egress_target_valid ||
            !CM_PointIsPathableForRadiusFlags(&self->orders->wisp_egress_target, self->collision, blocked_flags))
            move_wisp_egress_choose_target(self, blocked_flags);
        if (!self->orders->wisp_egress_target_valid) return;
        vec2_t const delta = Vector2_sub(&self->orders->wisp_egress_target, &self->s.origin2);
        self->movement->heading = atan2f(delta.y, delta.x);
    } else if (self->orders->wisp_egress_active) {
        self->orders->wisp_egress_tree = NULL;
        self->orders->wisp_egress_active = false;
        self->orders->wisp_egress_target_valid = false;
    }

    /* Runtime PropWindow follows SetUnitPropWindow's native radians contract;
     * spawn converts authored UnitData degrees once at the boundary. */
    float const window = self->unitinfo.PropWindow;
    float const delta = fabsf(angle_wrap(self->movement->heading - self->s.angle));
    if (delta >= window) {
        move_route_wait_diag(self, false, MOVE_DIAG_NONE);
        move_stand_without_translation(self);
        return;
    }

    /* Only an admitted, positive-speed translation gets a Walk pose. Speed
     * modifiers are sampled here on every tick, not captured at route setup. */
    float dist = unit_movedistance(self);
    if (dist <= 0.0f) {
        move_stand_without_translation(self);
        return;
    }

    vec2_t const facing_dir = MAKE(vec2_t, cosf(self->s.angle), sinf(self->s.angle));
    vec2_t const heading_dir = MAKE(vec2_t, cosf(self->movement->heading), sinf(self->movement->heading));
    vec2_t const origin = self->s.origin2;
    vec2_t const progress_goal = self->orders->wisp_egress_active && self->orders->wisp_egress_target_valid ?
        self->orders->wisp_egress_target : self->movement->displacement_active ? self->movement->displacement_target :
        self->movement->path.valid && self->movement->local_route.valid ?
            self->movement->path.waypoint :
        self->movement->flow_fallback_state == MOVE_FALLBACK_APPLIED ?
            self->movement->flow_fallback_approach :
        self->goalentity ? self->goalentity->s.origin2 : self->s.origin2;
    /* Never stride beyond the current retained turn or temporary approach.
     * Heading deflection remains legal, and the swept collision check still
     * chooses the accepted candidate. On the next tick the route cursor can
     * advance only after the committed position actually reached this turn. */
    if (wisp_egress || self->movement->displacement_active ||
        (self->movement->path.valid && self->movement->local_route.valid) ||
        self->movement->flow_fallback_state == MOVE_FALLBACK_APPLIED)
        dist = MIN(dist, Vector2_distance(&origin, &progress_goal));
    if (dist <= 0.001f) {
        move_stand_without_translation(self);
        return;
    }
    if (!G_AnimationHasPrimary(self->animation, "walk"))
        unit_setanimation(self, "walk");

    vec2_t const by_facing = Vector2_mad(&self->s.origin2, dist,
                                          &facing_dir);
    bool const facing_progress = !self->goalentity ||
        Vector2_distance(&by_facing, &progress_goal) <=
        Vector2_distance(&origin, &progress_goal) + 0.001f;
    /* A lagging facing is useful while turning around an obstacle, but it must
     * not carry a unit away from the heading selected by the route solver. */
    if (Vector2_dot(&facing_dir, &heading_dir) >= 0.0f && facing_progress &&
        !move_lumber_reverses_step(self, &by_facing, dist) &&
        move_is_valid_policy(self, &by_facing, collision_policy, true)) {
        unit_commit_step(self, &by_facing);
        move_route_wait_diag(self, false, MOVE_DIAG_NONE);
        return;
    }
    vec2_t const by_heading = Vector2_mad(&self->s.origin2, dist,
                                           &MAKE(vec2_t, cosf(self->movement->heading), sinf(self->movement->heading)));
    if (!move_lumber_reverses_step(self, &by_heading, dist) &&
        move_is_valid_policy(self, &by_heading, collision_policy, true)) {
        unit_commit_step(self, &by_heading);
        move_route_wait_diag(self, false, MOVE_DIAG_NONE);
    } else {
        /* The resolved heading is blocked by the crowd or the contact boundary
         * this tick.  Hold the stand pose instead of restarting the walk cycle
         * in place; the next tick re-evaluates and switches back to Walk on the
         * first accepted step.  This is the common no-marching guarantee for
         * Move, Attack, Harvest, Repair, Patrol and resource walkers. */
        if (!G_AnimationHasPrimary(self->animation, "stand"))
            unit_setanimation(self, "stand");
        move_route_wait_diag(self, false, MOVE_DIAG_NONE);
    }
}

void unit_moveindirection(edict_t *self) {
    unit_moveindirection_policy(self,
        S_UnitStatusAbilityEvent(self, A_MOVE_COLLISION_QUERY, NULL) ?
        MOVE_IGNORE_UNITS : MOVE_COLLIDE_UNITS);
}

void unit_moveindirection_ignore_units(edict_t *self) {
    unit_moveindirection_policy(self, MOVE_IGNORE_UNITS);
}

/* Interaction routing may finish at a collision-safe staging point rather
 * than at the blocked building centre.  When that endpoint is within this
 * tick's movement budget, land exactly on it instead of stepping past it and
 * selecting it again from the opposite side next think.  This is the same
 * arrival snap used by ordinary Move, but deliberately ignores live units for
 * Warsmash-style Mine/drop-off legs while retaining all static pathing. */
bool unit_snap_to_point_ignore_units(edict_t *self, vec2_t const *point) {
    if (!self || !point || (self->aiflags & AI_IMMOBILE))
        return false;
    if (Vector2_distance(&self->s.origin2, point) > unit_movedistance(self) + 0.001f)
        return false;
    if (!move_is_valid_policy(self, point, MOVE_IGNORE_UNITS, true))
        return false;
    unit_commit_step(self, point);
    return true;
}

/* Turn the facing vector toward a target heading by at most the unit's turn
 * rate ('umvr', radians/tick; WC3 default 0.5).  Pure 2-D vector math (cross =
 * signed sin of the angle to turn, dot = cos); atan2 only writes the canonical
 * s.angle the renderer/network consume. */
static void unit_turn_toward(edict_t *self, float target) {
    vec2_t const facing = { cosf(self->s.angle), sinf(self->s.angle) };
    vec2_t const goal   = { cosf(target), sinf(target) };
    float const cross = facing.x * goal.y - facing.y * goal.x;
    float const dot   = facing.x * goal.x + facing.y * goal.y;
    float turn = self->data.UnitData->turnRate;
    if (turn <= 0.0f) turn = 0.5f;

    if (dot >= cosf(turn)) {
        self->s.angle = target;  /* within one tick's turn: snap */
    } else {
        float const st = cross >= 0.0f ? sinf(turn) : -sinf(turn);
        float const ct = cosf(turn);
        vec2_t const nf = { facing.x * ct - facing.y * st,
                             facing.x * st + facing.y * ct };
        self->s.angle = atan2f(nf.y, nf.x);
    }
}

/* Stationary attacks/work can face their target without owning route scratch. */
void unit_facegoal(edict_t *self) {
    if (!self || !self->goalentity || ((self->aiflags & AI_IMMOBILE) &&
        !(S_AncientIsRooted(self) && G_GetAncientRoot(self)->rooted_turning))) return;
    vec2_t delta = Vector2_sub(&self->goalentity->s.origin2, &self->s.origin2);
    if (Vector2_len(&delta) > 0.001f) unit_turn_toward(self, atan2f(delta.y, delta.x));
}

/* Walk straight out of a blocked footprint before requesting any route.  The
 * nearest legal point is cached on the mover so the escape stays local and the
 * ordinary direct/flow steering resumes once the unit clears the footprint. */
static bool move_steer_egress(edict_t *self) {
    vec2_t dir;

    if (!move_egress_begin(self)) return false;
    dir = Vector2_sub(&self->movement->egress_target, &self->s.origin2);
    if (Vector2_len(&dir) <= 0.001f) {
        self->movement->egress_valid = false;
        return false;
    }
    self->movement->heading = atan2f(dir.y, dir.x);
    self->movement->flow_direct = true;
    self->movement->flow_generation = 0;
    self->movement->flow_goal_reached = false;
    self->movement->flow_unreachable = false;
    unit_turn_toward(self, self->movement->heading);
    return true;
}

/* Resource workers need a different local crowd rule from ordinary combat
 * movement.  A same-direction worker is a queue, not an obstacle to weave
 * around; crossing traffic may pass immediately.  This is the minimal policy
 * that stayed close to the direct Human02 resource corridor in the 30-worker
 * simulation while still breaking counterflow deadlocks. */
static bool unit_worker_same_stream(edict_t const *blocker, float goal_angle) {
    vec2_t dir, goal;
    float len;

    if (!blocker || !blocker->currentmove || !blocker->goalentity ||
        (blocker->aiflags & AI_IMMOBILE))
        return false;
    dir = Vector2_sub(&blocker->goalentity->s.origin2, &blocker->s.origin2);
    len = Vector2_len(&dir);
    if (len <= 0.001f)
        return false;
    goal = MAKE(vec2_t, cosf(goal_angle), sinf(goal_angle));
    return Vector2_dot(&goal, &dir) / len > 0.25f;
}

static float unit_worker_lateral_deviation(edict_t const *self, vec2_t const *point) {
    vec2_t const delta = Vector2_sub(point, &self->movement->worker_avoid_origin);
    vec2_t const direct = { cosf(self->movement->worker_avoid_heading),
                             sinf(self->movement->worker_avoid_heading) };
    return fabsf(direct.x * delta.y - direct.y * delta.x);
}

static float unit_worker_desired_heading(edict_t *self, float goal_angle, float dist) {
    vec2_t const straight = Vector2_mad(&self->s.origin2, dist,
                                         &MAKE(vec2_t, cosf(goal_angle), sinf(goal_angle)));
    edict_t *blocker;
    float max_deviation;

    if (move_is_valid(self, &straight) && !move_lumber_reverses_step(self, &straight, dist)) {
        self->movement->worker_avoid_blocked_frames = 0;
        self->movement->worker_avoid_active = false;
        return goal_angle;
    }

    blocker = trymove_blocker;
    if (!self->movement->worker_avoid_active ||
        fabsf(angle_wrap(goal_angle - self->movement->worker_avoid_heading)) >
            MOVE_WORKER_CORRIDOR_RESET) {
        self->movement->worker_avoid_origin = self->s.origin2;
        self->movement->worker_avoid_heading = goal_angle;
        self->movement->worker_avoid_blocked_frames = 0;
        self->movement->worker_avoid_active = true;
    }
    self->movement->worker_avoid_blocked_frames++;

    /* Do not turn a short pause in a resource stream into overtaking.  Four
     * blocked decisions let the queue advance naturally; a genuinely pinned
     * queue then gets the same bounded escape used for crossing traffic. */
    if (unit_worker_same_stream(blocker, goal_angle) &&
        self->movement->worker_avoid_blocked_frames <= MOVE_WORKER_QUEUE_TICKS)
        return goal_angle;

    max_deviation = self->collision *
        (self->movement->worker_avoid_blocked_frames <= MOVE_WORKER_ESCAPE_TICKS
            ? MOVE_WORKER_MAX_DEVIATION : MOVE_WORKER_ESCAPE_DEVIATION);

    /* Deterministic right-hand passing avoids the +/- re-decision that made
     * packed Peasants dance.  Retry the exact direct heading next think; no
     * passing lane is cached. */
    for (int sign = -1; sign <= 1; sign += 2) {
        for (int ring = 1; ring <= MOVE_SLIDE_RINGS; ring++) {
            float const angle = angle_wrap(goal_angle + sign * ring * MOVE_SLIDE_STEP);
            vec2_t const cand = Vector2_mad(&self->s.origin2, dist,
                                             &MAKE(vec2_t, cosf(angle), sinf(angle)));
            if (unit_worker_lateral_deviation(self, &cand) > max_deviation)
                continue;
            if (!move_lumber_reverses_step(self, &cand, dist) && move_is_valid(self, &cand)) {
                self->movement->worker_avoid_blocked_frames = 0;
                return angle;
            }
        }
    }
    /* Every forward and side step is blocked: the worker is wedged in a pocket
     * (for example between two neighbours chopping the same tree).  Allow a
     * bounded backward detour out of the pocket up to 180 degrees; backward
     * candidates stay close to the corridor line, so the same deviation limit
     * still applies and the worker re-approaches on the following ticks.
     *
     * The perpendicular deviation bound does not constrain travel *behind* the
     * corridor origin, so an explicit retreat cap prevents a worker from backing
     * up indefinitely instead of re-approaching once a gap opens. */
    {
        vec2_t const corridor = { cosf(self->movement->worker_avoid_heading),
                                  sinf(self->movement->worker_avoid_heading) };
        float const retreat_cap = MAX(self->collision, 8.0f) * MOVE_WORKER_MAX_RETREAT;
        for (int sign = -1; sign <= 1; sign += 2) {
            for (int ring = MOVE_SLIDE_RINGS + 1; ring <= MOVE_SLIDE_RINGS * 2; ring++) {
                float const angle = angle_wrap(goal_angle + sign * ring * MOVE_SLIDE_STEP);
                vec2_t const cand = Vector2_mad(&self->s.origin2, dist,
                                                 &MAKE(vec2_t, cosf(angle), sinf(angle)));
                vec2_t const delta = Vector2_sub(&cand, &self->movement->worker_avoid_origin);
                float const parallel = corridor.x * delta.x + corridor.y * delta.y;
                if (unit_worker_lateral_deviation(self, &cand) > max_deviation)
                    continue;
                if (parallel < -retreat_cap)
                    continue;
                if (!move_lumber_reverses_step(self, &cand, dist) && move_is_valid(self, &cand)) {
                    self->movement->worker_avoid_blocked_frames = 0;
                    return angle;
                }
            }
        }
    }
    return goal_angle;
}

/* Pick the heading the unit actually wants to move along this tick.  Generic
 * units retain speed-priority block-and-slide; resource workers use the
 * queue/pass-right policy above. */
static float unit_desired_heading(edict_t *self, float goal_angle, float dist,
                                  moveAvoidPolicy_t policy) {
    moveCollisionPolicy_t const collision_policy =
        (policy == MOVE_AVOID_STATIC_ONLY ||
         S_UnitStatusAbilityEvent(self, A_MOVE_COLLISION_QUERY, NULL)) ?
        MOVE_IGNORE_UNITS : MOVE_COLLIDE_UNITS;
    vec2_t const straight = Vector2_mad(&self->s.origin2, dist,
                                         &MAKE(vec2_t, cosf(goal_angle), sinf(goal_angle)));
    if (policy == MOVE_AVOID_RESOURCE_WORKER)
        return unit_worker_desired_heading(self, goal_angle, dist);
    if (move_is_valid_policy(self, &straight, collision_policy, true))
        return goal_angle;

    int max_rings = MOVE_SLIDE_RINGS;
    edict_t *const b = trymove_blocker;
    if (b && unit_is_walking(self) && unit_is_walking(b) &&
        unit_current_speed(self) > unit_current_speed(b)) {
        max_rings = MOVE_SLIDE_RINGS_YIELD;
    }
    routeSlide_t slide = { .ent = self, .angle = goal_angle, .dist = dist, .rings = max_rings,
        .valid = collision_policy == MOVE_IGNORE_UNITS ? move_static_is_valid : move_is_valid };
    {
        float angle = CM_SlideRoute(&slide);
        /* No forward or side step clears the crowd/contact ring: try the
         * bounded backward detour (up to 180 degrees) so a wedged unit can
         * leave the pocket instead of standing in the walk cycle.  A faster
         * unit holding its line against a slower one keeps the narrow yield
         * search: swinging wide there would break the speed-priority give-way
         * contract, so it waits instead. */
        if (angle == goal_angle && max_rings == MOVE_SLIDE_RINGS) {
            slide.rings = MOVE_SLIDE_RINGS * 2;
            angle = CM_SlideRoute(&slide);
        }
        return angle;
    }
}

static void unit_apply_heading(edict_t *self, vec2_t const *dir, moveAvoidPolicy_t policy) {
    float const dirlen = Vector2_len(dir);
    if (dirlen <= 0.001f)
        return;  /* no meaningful heading this tick: hold current facing */

    /* Local avoidance resolves into ONE heading; the facing turns toward it and
     * the move step (unit_moveindirection) follows it, keeping facing and motion
     * aligned (no second, disagreeing search). */
    /* A previously pending field becomes actionable only when a real
     * direction was selected. Do not leave WAITING set after a successful
     * shared-field lookup; the translation gate consumes that distinction. */
    if (self->movement->nav_state == MOVE_NAV_WAITING ||
        self->movement->nav_state == MOVE_NAV_BLOCKED_RETRY)
        self->movement->nav_state = MOVE_NAV_MOVING;
    float const goal_angle = atan2f(dir->y, dir->x);
    float const desired = unit_desired_heading(self, goal_angle,
                                                unit_movedistance(self), policy);
    self->movement->heading = desired;
    unit_turn_toward(self, desired);
}

static bool move_displacement_steer(edict_t *self, moveAvoidPolicy_t policy) {
    vec2_t dir;

    if (!self || !self->movement || !self->movement->displacement_active) return false;
    if (move_displacement_reached(self)) return false;
    dir = Vector2_sub(&self->movement->displacement_target, &self->s.origin2);
    self->movement->flow_direct = true;
    unit_apply_heading(self, &dir, policy);
    return true;
}

static void unit_changeangle_towards_point_policy(edict_t *self, vec2_t const *point,
                                                   moveAvoidPolicy_t policy) {
    if (!self || !point || (self->aiflags & AI_IMMOBILE)) return;
    G_BeginMovement(self);
    vec2_t dir;
    if (move_displacement_steer(self, policy)) return;
    if (move_steer_egress(self)) return;
    self->movement->heading = self->s.angle;
    self->movement->flow_generation = 0;
    self->movement->flow_goal_reached = false;
    self->movement->flow_unreachable = false;
    self->movement->flow_direct = true;
    move_local_route_clear(self);
    dir = Vector2_sub(point, &self->s.origin2);
    unit_apply_heading(self, &dir, policy);
}

/* A WC3 mover keeps a complete sequence of turns. The generic bounded A*
 * owns only the search; movement owns task identity, progress and invalidation.
 * Keep path.waypoint as a compatibility view (some movement tests inspect it).
 * No pointers or search-generation handles from this state are serialized. */
static void move_local_route_clear(edict_t *self) {
    if (!self || !self->movement) return;
    self->movement->local_route.valid = false;
    self->movement->local_route.dynamic_detour = false;
    self->movement->path.valid = false;
}

static bool move_local_route_matches(edict_t *self, vec2_t const *target,
                                      float radius, uint8_t flags) {
    wc3LocalRoute_t const *route = &self->movement->local_route;
    edict_t const *goal = self->goalentity;
    return route->valid && route->goal == goal &&
        route->goal_spawn_time == (goal ? goal->spawn_time : 0) &&
        route->map_revision == CM_GetPathRevision() &&
        route->blocked_flags == flags &&
        fabsf(route->radius - radius) < 0.01f &&
        /* Moving targets need a new path after changing grid neighbourhood;
         * sub-cell movement should not rebuild A* every frame. */
        Vector2_distance(&route->requested_goal, target) <
            MAX(1.0f, CM_PathCellWorldSize() * 0.5f);
}

static bool move_local_route_direction(edict_t *self, vec2_t const *target,
                                        float radius, uint8_t flags, vec2_t *dir) {
    wc3LocalRoute_t *route = &self->movement->local_route;
    if (!move_local_route_matches(self, target, radius, flags)) {
        move_local_route_clear(self);
        return false;
    }
    /* Do not advance on facing changes or slide attempts: only actual unit
     * position within the current waypoint's reach can advance the cursor. */
    while (route->cursor < route->count &&
           Vector2_distance(&self->s.origin2, &route->points[route->cursor]) <=
               MIN(8.0f, CM_PathCellWorldSize() * 0.25f))
        route->cursor++;
    if (route->cursor >= route->count ||
        !CM_LineIsPathableForRadiusFlags(&self->s.origin2,
             &route->points[route->cursor], radius, flags)) {
        move_local_route_clear(self);
        return false;
    }
    self->movement->path.waypoint = route->points[route->cursor];
    self->movement->path.target = *target;
    self->movement->path.radius = radius;
    self->movement->path.valid = true;
    self->movement->nav_state = route->status == CM_ROUTE_PARTIAL ?
        MOVE_NAV_PARTIAL : MOVE_NAV_MOVING;
    *dir = Vector2_sub(&route->points[route->cursor], &self->s.origin2);
    return Vector2_len(dir) > 0.001f;
}

static bool unit_accel_direction_to_point(edict_t *self, vec2_t const *target,
                                          float radius, vec2_t *dir) {
    wc3LocalRoute_t *route;
    cmRoutePath_t result;
    uint8_t flags;
    if (!self || !self->movement || !target || !dir) return false;
    flags = M_UnitStaticPathingFlags(self);
    if (move_local_route_direction(self, target, radius, flags, dir))
        return true;

    route = &self->movement->local_route;
    pathAccelParams_t params = { &self->s.origin2, target, radius, flags };
    if (!CM_FindBoundedPath(&params, route->points, WC3_LOCAL_ROUTE_CAPACITY, &result) ||
        result.status == CM_ROUTE_NONE || !result.count) {
        move_local_route_clear(self);
        return false;
    }
    route->requested_goal = *target;
    route->navigation_goal = result.navigation_goal;
    route->goal = self->goalentity;
    route->goal_spawn_time = self->goalentity ? self->goalentity->spawn_time : 0;
    route->map_revision = result.map_revision;
    route->radius = radius;
    route->blocked_flags = flags;
    route->count = (uint8_t)result.count;
    route->cursor = 0;
    route->status = result.status; /* PARTIAL is movement progress, never arrival */
    self->movement->nav_state = result.status == CM_ROUTE_PARTIAL ?
        MOVE_NAV_PARTIAL : MOVE_NAV_MOVING;
    route->valid = true;
    return move_local_route_direction(self, target, radius, flags, dir);
}

static bool unit_accel_direction(edict_t *self, float radius, vec2_t *dir) {
    return unit_accel_direction_to_point(self, &self->goalentity->s.origin2,
                                         radius, dir);
}

void unit_changeangle_towards_point(edict_t *self, vec2_t const *point) {
    unit_changeangle_towards_point_policy(self, point, MOVE_AVOID_GENERIC);
}

void unit_changeangle_towards_point_worker(edict_t *self, vec2_t const *point) {
    unit_changeangle_towards_point_policy(self, point, MOVE_AVOID_RESOURCE_WORKER);
}

bool unit_changeangle_towards_point_ignore_units(edict_t *self, vec2_t const *point) {
    if (!self || !point || (self->aiflags & AI_IMMOBILE)) return false;
    G_BeginMovement(self);
    vec2_t dir;

    self->movement->heading = self->s.angle;
    self->movement->flow_generation = 0;
    self->movement->flow_goal_reached = false;
    self->movement->flow_unreachable = false;
    self->movement->flow_direct = false;

    /* Resource-return behaviors keep the building as their authoritative goal,
     * but navigation may target a worker-relative footprint edge.  Prefer that
     * exact point when it is directly reachable; otherwise use the same
     * collision-sized mover-owned A* accelerator used while shared fields are
     * pending.  Live units remain ignored by the steering/move policy. */
    if (CM_LineIsPathableForRadiusFlags(&self->s.origin2, point, self->collision, M_UnitStaticPathingFlags(self))) {
        move_local_route_clear(self);
        self->movement->flow_direct = true;
        dir = Vector2_sub(point, &self->s.origin2);
    } else if (!unit_accel_direction_to_point(self, point, self->collision, &dir)) {
        return false;
    }

    unit_apply_heading(self, &dir, MOVE_AVOID_STATIC_ONLY);
    return true;
}

/* Idle solids are a temporary local constraint, not part of the WPM or
 * shared flow field. Snapshot only after a genuine blocked-movement window. */
typedef struct {
    vec2_t positions[MOVE_LOCAL_IDLE_BLOCKERS];
    float radii[MOVE_LOCAL_IDLE_BLOCKERS];
    uint32_t count;
} moveIdleSnapshot_t;

static bool move_idle_blocked(vec2_t const *point, void *opaque) {
    moveIdleSnapshot_t const *snapshot = opaque;
    FOR_LOOP(i, snapshot->count) {
        if (Vector2_distance(point, &snapshot->positions[i]) < snapshot->radii[i])
            return true;
    }
    return false;
}

static void move_idle_snapshot(edict_t *self, vec2_t const *target, float radius,
                               moveIdleSnapshot_t *snapshot) {
    float const reach = MOVE_DETOUR_REACH_CELLS * CM_PathCellWorldSize();
    float const padding = radius + 64.0f;
    vec2_t delta = Vector2_sub(target, &self->s.origin2);
    float const dist = Vector2_len(&delta);
    vec2_t const end = dist > reach ?
        Vector2_mad(&self->s.origin2, reach / dist, &delta) : *target;
    box2_t const box = {
        { MIN(self->s.origin2.x, end.x) - padding, MIN(self->s.origin2.y, end.y) - padding },
        { MAX(self->s.origin2.x, end.x) + padding, MAX(self->s.origin2.y, end.y) + padding }
    };
    snapshot->count = 0;
    trymove_self = self;
    uint32_t const count = gi.BoxEdicts(&box, trymove_colliders,
                                        MAX_MOVE_COLLIDERS, filter_blockers);
    FOR_LOOP(i, count) {
        edict_t const *body = trymove_colliders[i];
        if (!body->inuse || (body->s.renderfx & RF_HIDDEN) ||
            (!(body->svflags & SVF_MONSTER) && !G_UnitIsStructure(body)) ||
            M_IsDead(body) || (body->currentmove && body->currentmove->travel) ||
            body == self->goalentity)
            continue;
        float const separation = radius + body->collision;
        /* Already overlapping bodies are resolved by move-time separation;
         * a local cell veto must not trap the mover inside its start node. */
        if (Vector2_distance(&self->s.origin2, &body->s.origin2) < separation)
            continue;
        if (snapshot->count == MOVE_LOCAL_IDLE_BLOCKERS) break;
        uint32_t const at = snapshot->count++;
        snapshot->positions[at] = body->s.origin2;
        snapshot->radii[at] = separation;
    }
}

static bool move_idle_segment_blocked(vec2_t const *start, vec2_t const *goal,
                                      moveIdleSnapshot_t const *snapshot) {
    FOR_LOOP(i, snapshot->count) {
        if (point_segment_distance(start, goal, &snapshot->positions[i]) < snapshot->radii[i])
            return true;
    }
    return false;
}

/* Only normal live-unit collision uses this recovery. Worker resource return
 * and the authored worker queue policy deliberately keep their own rules. */
static bool move_idle_detour_steer(edict_t *self, vec2_t const *target, float radius,
                                   uint8_t flags, moveAvoidPolicy_t policy) {
    wc3LocalRoute_t *route = &self->movement->local_route;
    moveIdleSnapshot_t snapshot;
    vec2_t direction;
    if (policy != MOVE_AVOID_GENERIC || G_UnitHasFlag(self, UNIT_FLAG_NO_PATHING))
        return false;
    float const settle_distance = unit_movedistance(self) + radius + MOVE_SLOT_MARGIN;
    uint32_t const stuck_threshold = self->movement->last_distance >= 0 &&
        self->movement->last_distance <= settle_distance ? MOVE_SETTLE_FRAMES : MOVE_BLOCKED_FRAMES;
    bool const retry_due = !self->movement->dynamic_retry_valid ||
        (uint32_t)(level.time - self->movement->dynamic_retry_time) >= MOVE_DETOUR_RETRY_MS;

    if (route->valid && route->dynamic_detour) {
        /* A later idle body can obstruct the retained segment. Re-search only
         * after a real movement stall and the bounded retry window. */
        if (self->movement->blocked_frames >= stuck_threshold && retry_due) {
            move_local_route_clear(self);
        } else {
            move_idle_snapshot(self, target, radius, &snapshot);
            if (!move_idle_segment_blocked(&self->s.origin2, target, &snapshot) &&
                CM_LineIsPathableForRadiusFlags(&self->s.origin2, target, radius, flags)) {
                move_local_route_clear(self); /* blocker left: recover the authored goal */
            } else if (move_local_route_direction(self, target, radius, flags, &direction)) {
                self->movement->flow_generation = 0;
                self->movement->flow_direct = false;
                self->movement->flow_unreachable = false;
                self->movement->route_resume_active = false;
                unit_apply_heading(self, &direction, policy);
                return true;
            }
        }
    }
    if (self->movement->blocked_frames < stuck_threshold || !retry_due)
        return false;
    self->movement->dynamic_retry_valid = true;
    self->movement->dynamic_retry_time = level.time;
    move_idle_snapshot(self, target, radius, &snapshot);
    if (!snapshot.count || !move_idle_segment_blocked(&self->s.origin2, target, &snapshot))
        return false;
    vec2_t delta = Vector2_sub(target, &self->s.origin2);
    float const distance = Vector2_len(&delta);
    if (distance <= 0.001f) return false;
    float const max_leg = MOVE_DETOUR_REACH_CELLS * CM_PathCellWorldSize();
    vec2_t const local_target = distance > max_leg ?
        Vector2_mad(&self->s.origin2, max_leg / distance, &delta) : *target;
    pathAccelParams_t const params = { &self->s.origin2, &local_target, radius, flags };
    cmRoutePath_t result;
    if (!CM_FindBoundedPathWithBlockers(&params, route->points,
                                        WC3_LOCAL_ROUTE_CAPACITY, &result,
                                        move_idle_blocked, &snapshot) || !result.count)
        return false;
    route->requested_goal = *target;
    route->navigation_goal = result.navigation_goal;
    route->goal = self->goalentity;
    route->goal_spawn_time = self->goalentity ? self->goalentity->spawn_time : 0;
    route->map_revision = result.map_revision;
    route->radius = radius;
    route->blocked_flags = flags;
    route->count = (uint8_t)result.count;
    route->cursor = 0;
    /* The local target may be a staging point, never task completion. */
    route->status = distance > max_leg ? CM_ROUTE_PARTIAL : result.status;
    route->valid = true;
    route->dynamic_detour = true;
    if (!move_local_route_direction(self, target, radius, flags, &direction))
        return false;
    self->movement->flow_generation = 0;
    self->movement->flow_direct = false;
    self->movement->flow_unreachable = false;
    self->movement->route_resume_active = false;
    unit_apply_heading(self, &direction, policy);
    return true;
}

static void unit_changeangle_policy(edict_t *self, moveAvoidPolicy_t policy) {
    if (!self) return;
    if (self->aiflags & AI_IMMOBILE) { unit_facegoal(self); return; }
    G_BeginMovement(self);
    if (move_displacement_steer(self, policy))
        return;
    if (move_wisp_egress_tree_valid(self)) {
        uint8_t const flags = M_UnitStaticPathingFlags(self);
        if (CM_PointIsPathableForRadiusFlags(&self->s.origin2, self->collision, flags)) {
            self->orders->wisp_egress_tree = NULL;
            self->orders->wisp_egress_active = false;
            self->orders->wisp_egress_target_valid = false;
        } else {
            if (!self->orders->wisp_egress_target_valid ||
                !CM_PointIsPathableForRadiusFlags(&self->orders->wisp_egress_target,
                                                   self->collision, flags))
                move_wisp_egress_choose_target(self, flags);
            if (self->orders->wisp_egress_target_valid) {
                move_local_route_clear(self);
                vec2_t const dir = Vector2_sub(&self->orders->wisp_egress_target, &self->s.origin2);
                self->movement->flow_direct = true;
                self->movement->flow_generation = 0;
                self->movement->flow_unreachable = false;
                unit_apply_heading(self, &dir, policy);
            }
            return;
        }
    } else if (self->orders->wisp_egress_active) {
        self->orders->wisp_egress_tree = NULL;
        self->orders->wisp_egress_active = false;
        self->orders->wisp_egress_target_valid = false;
    }
    if (move_steer_egress(self))
        return;
    if (move_fallback_steer(self, policy))
        return;
    self->movement->route_resume_active = false;
    vec2_t to_goal = Vector2_sub(&self->goalentity->s.origin2, &self->s.origin2);
    vec2_t dir;
    /* Attack and pickup retain entity goals. A point route can cut a corner
     * that move-time collision rejects, leaving a carrier sliding in place.
     * Route for the mover's footprint, not the target's. Range, inventory
     * and target validation still belong to the respective behaviors. */
    float const radius = (unit_routes_to_location(self) || G_UnitIsPickingUpItem(self) ||
        (self->currentmove && self->currentmove->proc == CAbilityAttack))
        ? self->collision : 0.0f;
    uint8_t const blocked_flags = M_UnitStaticPathingFlags(self);

    if (self->goalentity && move_idle_detour_steer(self, &self->goalentity->s.origin2,
            radius, blocked_flags, policy))
        return;
    self->movement->heading = self->s.angle;  /* default if no heading is resolved this tick */
    self->movement->flow_generation = 0;
    self->movement->flow_goal_reached = false;
    self->movement->flow_unreachable = false;
    self->movement->flow_direct = false;
    self->movement->nav_state = MOVE_NAV_WAITING;

    /* Interaction range remains owned by the behavior. Routing can use a
     * collision-sized approach field without completing the order at that
     * field's adjusted endpoint; continue toward the real target. */
    if (CM_LineIsPathableForRadiusFlags(&self->s.origin2, &self->goalentity->s.origin2, radius, blocked_flags)) {
        move_local_route_clear(self);
        self->movement->flow_direct = true;
        self->movement->nav_state = MOVE_NAV_MOVING;
        dir = to_goal;
    } else {
        uint32_t heatmap = M_RefreshHeatmapForMover(self, self->goalentity, radius);
        self->movement->flow_generation = heatmap;
        if (!heatmap) {
            if (!unit_accel_direction(self, radius, &dir)) {
                if (!move_route_resume(self, self->goalentity, radius, blocked_flags, &dir))
                    return; /* long incremental route is still building; keep the order */
                self->movement->route_resume_active = true;
            }
            /* path_valid resolves the heading while the shared field builds;
             * this is not a direct line to the requested destination. */
            unit_apply_heading(self, &dir, policy);
            if (!self->movement->route_resume_active)
                move_route_resume_save(self, self->goalentity, radius, blocked_flags, &dir);
            return;
        }
        /* Prefer a still-safe local turn over an abrupt flow-field switch. */
        if (move_local_route_direction(self, &self->goalentity->s.origin2,
                                       radius, blocked_flags, &dir)) {
            unit_apply_heading(self, &dir, policy);
            return;
        }
        if (CM_FlowReachedGoal(heatmap, self->s.origin.x, self->s.origin.y)) {
            /* Location orders stop at their collision-safe route endpoint in
             * the owning behavior. Interaction goals may be blocked or have
             * their own range boundary; once the adjusted route end is reached
             * they steer toward the real entity target so the behavior's
             * range check can complete. */
            self->movement->flow_goal_reached = true;
            /* The flow destination is a navigation result, not an ability
             * arrival. A point order may settle here; interactions decide
             * completion using their own authored range. */
            self->movement->nav_state = MOVE_NAV_APPROACH_REACHED;
            dir = to_goal;
        } else {
            dir = get_flow_direction(heatmap, self->s.origin.x, self->s.origin.y);
            if (Vector2_len(&dir) <= 0.001f) {
                self->movement->flow_unreachable = !CM_FlowCanReach(heatmap, self->s.origin.x, self->s.origin.y);
                self->movement->nav_state = self->movement->flow_unreachable ?
                    MOVE_NAV_BLOCKED_RETRY : MOVE_NAV_WAITING;
                /* Keep the authoritative waypoint/entity at its authored
                 * position. A disconnected component needs a temporary legal
                 * approach stored only in this mover's navigation state. */
                if (radius > 0.0f && self->movement->flow_unreachable) {
                    vec2_t const *from = &self->s.origin2, *target = &self->goalentity->s.origin2;
                    vec2_t closest;
                    if (move_fallback_throttled(self, target, radius))
                        return;
                    self->movement->flow_fallback_target = *target;
                    self->movement->flow_fallback_radius = radius;
                    self->movement->flow_fallback_time = level.time;
                    self->movement->flow_fallback_goal = self->goalentity;
                    self->movement->flow_fallback_goal_spawn = self->goalentity->spawn_time;
                    self->movement->flow_fallback_revision = CM_GetPathRevision();
                    self->movement->flow_fallback_state = MOVE_FALLBACK_RETRY;
                    if (CM_ClosestReachablePointForRadiusFlags(from, target, radius, blocked_flags, &closest)) {
                        if (self->goalentity->route) {
                            self->goalentity->route->field = 0;
                            self->goalentity->route->shared_goal = NULL;
                        }
                        move_reset_progress(self);
                        self->movement->flow_fallback_target = *target;
                        self->movement->flow_fallback_approach = closest;
                        self->movement->flow_fallback_radius = radius;
                        self->movement->flow_fallback_goal = self->goalentity;
                        self->movement->flow_fallback_goal_spawn = self->goalentity->spawn_time;
                        self->movement->flow_fallback_revision = CM_GetPathRevision();
                        /* Never rewrite the point waypoint or the shared entity
                         * target: closest is a temporary route endpoint only. */
                        self->movement->flow_fallback_state = MOVE_FALLBACK_APPLIED;
                        self->movement->nav_state = MOVE_NAV_BLOCKED_RETRY;
                    }
                    return;
                }
                return;
            }
        }
    }

    self->movement->route_resume_active = false;
    unit_apply_heading(self, &dir, policy);
    move_route_resume_save(self, self->goalentity, radius, blocked_flags, &dir);
}

void unit_changeangle(edict_t *self) {
    unit_changeangle_policy(self, MOVE_AVOID_GENERIC);
}

void unit_changeangle_worker(edict_t *self) {
    unit_changeangle_policy(self, MOVE_AVOID_RESOURCE_WORKER);
}

/* Behaviors that route around authored blocked geometry may request a
 * collision-sized field. Lumber uses its route-end state to retarget an
 * unreachable tree. Build and Repair instead route toward behavior-owned legal
 * approach points, so reaching the adjusted flow goal never changes their
 * gameplay target. Generic point movement continues through unit_changeangle(). */
static void unit_changeangle_for_radius_policy(edict_t *self, float radius,
                                               moveAvoidPolicy_t policy,
                                               bool continue_to_target) {
    if (!self) return;
    if (self->aiflags & AI_IMMOBILE) { unit_facegoal(self); return; }
    G_BeginMovement(self);
    vec2_t to_goal = Vector2_sub(&self->goalentity->s.origin2, &self->s.origin2);
    vec2_t dir;
    uint8_t const blocked_flags = M_UnitStaticPathingFlags(self);

    self->movement->heading = self->s.angle;
    self->movement->route_resume_active = false;
    self->movement->flow_generation = 0;
    self->movement->flow_goal_reached = false;
    self->movement->flow_unreachable = false;
    self->movement->flow_direct = false;

    if (move_steer_egress(self))
        return;
    if (move_idle_detour_steer(self, &self->goalentity->s.origin2, radius, blocked_flags, policy))
        return;

    if (CM_LineIsPathableForRadiusFlags(&self->s.origin2, &self->goalentity->s.origin2, radius, blocked_flags)) {
        move_local_route_clear(self);
        self->movement->flow_direct = true;
        dir = to_goal;
    } else {
        uint32_t heatmap = M_RefreshHeatmapForMover(self, self->goalentity, radius);
        self->movement->flow_generation = heatmap;
        if (!heatmap) {
            if (!unit_accel_direction(self, radius, &dir)) {
                if (!move_route_resume(self, self->goalentity, radius, blocked_flags, &dir))
                    return; /* long incremental route is still building */
                self->movement->route_resume_active = true;
            }
            unit_apply_heading(self, &dir, policy);
            if (!self->movement->route_resume_active)
                move_route_resume_save(self, self->goalentity, radius, blocked_flags, &dir);
            return;
        }
        if (move_local_route_direction(self, &self->goalentity->s.origin2,
                                       radius, blocked_flags, &dir)) {
            unit_apply_heading(self, &dir, policy);
            return;
        }

        if (CM_FlowReachedGoal(heatmap, self->s.origin.x, self->s.origin.y)) {
            self->movement->flow_goal_reached = true;
            if (!continue_to_target)
                return;
            /* Ranged interactions target a blocked unit/building centre.  A
             * collision-sized route deliberately ends at the nearest legal
             * cell around that footprint; from there keep steering at the real
             * target and let the behavior's precise range check complete the
             * interaction before a step would enter static pathing. */
            dir = to_goal;
        } else {
            dir = get_flow_direction(heatmap, self->s.origin.x, self->s.origin.y);
        }
        if (!self->movement->flow_goal_reached && Vector2_len(&dir) <= 0.001f) {
            self->movement->flow_unreachable =
                !CM_FlowCanReach(heatmap, self->s.origin.x, self->s.origin.y);
            return;
        }
    }

    self->movement->route_resume_active = false;
    unit_apply_heading(self, &dir, policy);
    move_route_resume_save(self, self->goalentity, radius, blocked_flags, &dir);
}

void unit_changeangle_for_radius(edict_t *self, float radius) {
    unit_changeangle_for_radius_policy(self, radius, MOVE_AVOID_GENERIC, false);
}

void unit_changeangle_for_radius_worker(edict_t *self, float radius) {
    unit_changeangle_for_radius_policy(self, radius, MOVE_AVOID_RESOURCE_WORKER, false);
}

void unit_changeangle_interaction_ignore_units(edict_t *self) {
    /* Warsmash's mover owns a collision-sized path even when the ranged
     * behavior disables unit collision.  Use the worker radius for static
     * routing, but keep mobile-unit collision disabled at steering/move time. */
    unit_changeangle_for_radius_policy(self, self ? self->collision : 0.0f,
                                       MOVE_AVOID_STATIC_ONLY, true);
}

/* Reserve a body-queue-style ring in g_edicts so ordinary F_EDICT relocation owns every waypoint pointer. */
void G_InitWaypoints(void) {
    uint32_t base;
    if (level.waypoints.count) return;
    base = level.waypoints.base = globals.num_edicts;
    FOR_LOOP(i, MAX_WAYPOINTS) {
        edict_t *waypoint = G_Spawn();
        if (waypoint != g_edicts + base + i) gi.error("G_InitWaypoints: waypoint ring is not contiguous\n");
        waypoint->svflags |= SVF_NOCLIENT;
    }
    level.waypoints.count = MAX_WAYPOINTS;
}

/* Recycle one real edict from the fixed ring, matching Quake II's TRAIL/body queue ownership model. */
edict_t *Waypoint_add(vec2_t const *spot) {
    edict_t *waypoint;
    G_InitWaypoints();
    waypoint = g_edicts + level.waypoints.base + level.waypoints.cursor;
    /* A recycled waypoint must never be mistaken for an older Wander order. */
    if (!waypoint->route) waypoint->route = G_AllocRoute();
    waypoint->route->serial++;
    if (!waypoint->route->serial) waypoint->route->serial = 1;
    level.waypoints.cursor = (level.waypoints.cursor + 1) % MAX_WAYPOINTS;
    waypoint->s.origin.x = spot->x;
    waypoint->s.origin.y = spot->y;
    waypoint->route->field = 0;
    waypoint->route->radius = 0;
    waypoint->route->shared_goal = NULL;
    waypoint->collision = 0;
    M_CheckGround(waypoint);
    return waypoint;
}

static int move_harvest_path_debug_level(void) {
    cstring_t value;
    value = gi.CvarString("wc3_harvest_path_debug", "0");
    return value ? atoi(value) : 0;
}

uint32_t M_RefreshHeatmapForMover(edict_t const *mover, edict_t *self, float radius) {
    edict_t *route = self && self->route && self->route->shared_goal ? self->route->shared_goal : self;
    uint8_t const blocked_flags = M_UnitStaticPathingFlags(mover);
    bool radius_matches;
    bool cached = false;
    uint32_t generation;

    if (!route)
        return 0;

    if (!route->route) route->route = G_AllocRoute();
    radius_matches = fabsf(route->route->radius - radius) < 0.01f;
    if (radius_matches && route->route->field)
        cached = CM_ActivateCachedFlowForFlags(route->route->field, blocked_flags);

    /* Fixed waypoints never move, so a still-cached field remains valid until
     * static pathing invalidates the routing cache. */
    if (cached && !(route->svflags & SVF_MONSTER))
        return route->route->field;

    if (cached && (route->svflags & SVF_MONSTER)) {
        float const target_movement = Vector2_distance(&route->s.origin2, &route->route->origin);
        float const refresh_distance = mover
            ? Vector2_distance(&mover->s.origin2, &route->s.origin2) * 0.1f
            : 64.0f;
        bool const moved = target_movement > refresh_distance;
        bool const stale = (uint32_t)(level.time - route->route->time) >= 400;
        if (!moved || !stale)
            return route->route->field;
    }

    /* Cache misses are resumable in common/routing.c.  Return the old field for
     * a moving target while its replacement is being built; fixed goals with
     * no field simply wait until a later tick instead of steering straight into
     * the obstacle that caused routing to be needed. */
    generation = CM_RequestHeatmapForMoverFlags((edict_t *)mover, route, radius, blocked_flags);
    if (!generation)
        return cached ? route->route->field : 0;

    route->route->field = generation;
    route->route->origin = route->s.origin2;
    route->route->time = level.time;
    route->route->radius = radius;

    if (move_harvest_path_debug_level() >= 2 && route->targtype == TARG_TREE) {
        fprintf(stderr,
                "WC3_HARVEST_PATH heatmap target=%d reason=ready generation=%u radius=%.1f\n",
                route->s.number, route->route->field, radius);
    }
    return route->route->field;
}

uint32_t M_RefreshHeatmap(edict_t *self, float radius) {
    return M_RefreshHeatmapForMover(NULL, self, radius);
}

static cstring_t M_UnitMoveTypeName(edict_t const *self) {
    return self && self->data.UnitData ? self->data.UnitData->moveTypeName : NULL;
}

static bool M_UnitUsesWaterSurface(edict_t const *self, cstring_t movetp) {
    if (!movetp) return false;
    if (!strcmp(movetp, "fly") || !strcmp(movetp, "hover") || !strcmp(movetp, "float"))
        return true;
    if (!strcmp(movetp, "amph")) {
        return CM_TerrainPointIsSwimmable(&self->s.origin2) &&
               !CM_TerrainPointIsWalkable(&self->s.origin2);
    }
    return false;
}

static bool move_fallback_steer(edict_t *self, moveAvoidPolicy_t policy) {
    vec2_t dir;

    if (!self || self->movement->flow_fallback_state != MOVE_FALLBACK_APPLIED ||
        self->movement->flow_fallback_goal != self->goalentity)
        return false;
    self->movement->flow_generation = 0;
    self->movement->flow_direct = false;
    self->movement->route_resume_active = false;
    if (!self->goalentity ||
        self->movement->flow_fallback_goal_spawn != self->goalentity->spawn_time ||
        self->movement->flow_fallback_revision != CM_GetPathRevision() ||
        Vector2_distance(&self->movement->flow_fallback_target,
                         &self->goalentity->s.origin2) >= 0.01f) {
        self->movement->flow_fallback_state = MOVE_FALLBACK_NONE;
        move_local_route_clear(self);
        return false;
    }
    if (Vector2_distance(&self->s.origin2, &self->movement->flow_fallback_approach) <=
        unit_movedistance(self) + MOVE_ARRIVE_TOLERANCE &&
        CM_LineIsPathableForRadiusFlags(&self->s.origin2,
            &self->movement->flow_fallback_approach, self->collision,
            M_UnitStaticPathingFlags(self))) {
        /* Only an ordinary point Move may settle at this endpoint. Follow,
         * Attack, Harvest and Repair must consult their own target/range. */
        if (unit_is_walking(self) && !self->orders->follow_target) {
            self->movement->nav_state = MOVE_NAV_APPROACH_REACHED;
            return true;
        }
        self->movement->flow_fallback_state = MOVE_FALLBACK_NONE;
        self->movement->flow_fallback_goal = NULL;
        return false;
    }
    /* Route towards the legal approach, not through the blocked original goal.
     * Failed/partial accelerator searches leave the owning order pending. */
    if (CM_LineIsPathableForRadiusFlags(&self->s.origin2,
            &self->movement->flow_fallback_approach, self->collision,
            M_UnitStaticPathingFlags(self))) {
        move_local_route_clear(self);
        dir = Vector2_sub(&self->movement->flow_fallback_approach, &self->s.origin2);
        self->movement->flow_direct = true;
        self->movement->nav_state = MOVE_NAV_MOVING;
    } else if (!unit_accel_direction_to_point(self, &self->movement->flow_fallback_approach,
                                               self->collision, &dir)) {
        self->movement->nav_state = MOVE_NAV_WAITING;
        return true;
    }
    unit_apply_heading(self, &dir, policy);
    return true;
}

/* Resolve the visual/support surface, then apply the unit's mutable fly height.
 * FOOT/HORSE stay terrain-based; FLY/HOVER/float and swimming AMPH units use
 * max(terrain, water).  Walkable destructables can raise every movement type
 * except float, matching Warsmash's "boats can't go on bridges" rule. */
void M_CheckGround(edict_t *self) {
    cstring_t const movetp = M_UnitMoveTypeName(self);
    bool const floating = movetp && !strcmp(movetp, "float");
    bool const swimming = self && movetp && !strcmp(movetp, "amph") &&
        CM_TerrainPointIsSwimmable(&self->s.origin2) &&
        !CM_TerrainPointIsWalkable(&self->s.origin2);
    float height = CM_GetHeightAtPoint(self->s.origin.x, self->s.origin.y);
    float const cell = CM_PathCellWorldSize();

    /* Amphibious units use their authored Swim animation family on water for
     * both locomotion and idle. Keep this tag synchronized with the support
     * surface so crossing the shoreline restores ordinary land animations. */
    if (self && self->inuse) G_AddUnitAnimationProperties(self, "swim", swimming);

    if (M_UnitUsesWaterSurface(self, movetp))
        height = MAX(height, CM_GetWaterHeightAtPoint(self->s.origin.x, self->s.origin.y));

    if (!floating) {
        for (edict_t *surface = level.ground_surfaces; surface; surface = surface->ground_next) {
            pathTex_t const *pathtex = surface->pathtex;
            pathTexTransform_t const transform = CM_GetPathTexTransform(surface);
            destructable_t const *dstr = G_GetDestructable(surface);
            if (!surface->inuse || dstr->dead ||
                !dstr->placement_solid || !pathtex) continue;
            bool const elevator = surface->class_id == MAKEFOURCC('D','T','r','x') ||
                surface->class_id == MAKEFOURCC('D','T','r','f');
            /* Only animated elevators extend support to the unit collision
             * footprint; existing bridge entry semantics remain unchanged. */
            float const overlap = elevator ? MAX(0.0f, self->collision) : 0.0f;
            if (fabsf(self->s.origin.x - surface->s.origin.x) > transform.width * cell * 0.5f + overlap ||
                fabsf(self->s.origin.y - surface->s.origin.y) > transform.height * cell * 0.5f + overlap) continue;
            /* Blizzard.j synchronously changes the logical elevator level.
             * Other walkable bridges retain their authored world-space Z. */
            height = MAX(height, surface->s.origin.z +
                (elevator ? dstr->occluder_height : 0.0f));
        }
    }
    /* Impale owns a separate temporary lift offset. In particular, do not
     * overwrite FlyHeight, which is already owned by flight/Ensnare/Cyclone. */
    self->s.ground_offset = self->unitinfo.FlyHeight + S_ImpaleLiftOffset(self);
    self->s.origin.z = height + self->s.ground_offset;
}

float M_DistanceToGoal(edict_t *ent) {
    if (ent->goalentity) {
        return Vector2_distance(&ent->goalentity->s.origin2, &ent->s.origin2);
    } else {
        return 0;
    }
}

static float move_slot_spacing(edict_t *const *units, uint32_t count) {
    float max_radius = 0;
    FOR_LOOP(i, count) {
        max_radius = MAX(max_radius, units[i]->collision);
    }
    return MAX(MOVE_MIN_SLOT_SPACING, max_radius * 2 + MOVE_SLOT_MARGIN);
}

static bool move_slot_overlaps(vec2_t const *point,
                               float radius,
                               moveSlot_t const *reserved,
                               uint32_t num_reserved) {
    FOR_LOOP(i, num_reserved) {
        float min_distance = radius + reserved[i].radius + MOVE_SLOT_MARGIN;
        if (Vector2_distance(point, &reserved[i].point) < min_distance) {
            return true;
        }
    }
    return false;
}

static bool move_try_slot(vec2_t const *point,
                          float radius,
                          uint8_t blocked_flags,
                          moveSlot_t const *reserved,
                          uint32_t num_reserved,
                          vec2_t *out) {
    vec2_t pathable = *point;
    if (!CM_ClosestPathablePointForRadiusFlags(point, radius, blocked_flags, &pathable)) {
        return false;
    }
    if (move_slot_overlaps(&pathable, radius, reserved, num_reserved)) {
        return false;
    }
    *out = pathable;
    return true;
}

static bool move_find_reserved_slot(vec2_t const *location,
                                    vec2_t const *preferred,
                                    float radius,
                                    uint8_t blocked_flags,
                                    float spacing,
                                    uint32_t unit_count,
                                    moveSlot_t const *reserved,
                                    uint32_t num_reserved,
                                    vec2_t *out) {
    float best_distance = 0;
    bool found = false;
    vec2_t best = *location;
    int max_ring = (int)ceilf(sqrtf(MAX(1, unit_count))) + 8;

    if (move_try_slot(preferred, radius, blocked_flags, reserved, num_reserved, out)) {
        return true;
    }

    for (int ring = 0; ring <= max_ring; ring++) {
        int min = -ring;
        int max = ring;
        for (int y = min; y <= max; y++) {
            for (int x = min; x <= max; x++) {
                if (ring > 0 && x != min && x != max && y != min && y != max) {
                    continue;
                }
                vec2_t candidate = {
                    location->x + x * spacing,
                    location->y + y * spacing,
                };
                vec2_t pathable;
                float distance;

                if (!move_try_slot(&candidate, radius, blocked_flags, reserved, num_reserved, &pathable)) {
                    continue;
                }

                distance = Vector2_distance(&pathable, preferred);
                if (!found || distance < best_distance) {
                    best_distance = distance;
                    best = pathable;
                    found = true;
                }
            }
        }
        if (found) {
            *out = best;
            return true;
        }
    }
    return false;
}

static vec2_t move_preferred_slot(edict_t *ent,
                                   vec2_t const *group_center,
                                   vec2_t const *location,
                                   float spacing,
                                   uint32_t unit_count) {
    vec2_t offset = Vector2_sub(&ent->s.origin2, group_center);
    float max_offset = spacing * (sqrtf(MAX(1, unit_count)) + 1);
    float len = Vector2_len(&offset);
    if (len > max_offset && len > 0.001f) {
        offset = Vector2_scale(&offset, max_offset / len);
    }
    return Vector2_add(location, &offset);
}

static uint32_t move_collect_selected(gameClient_t *client,
                                   edict_t * *units,
                                   uint32_t max_units,
                                   vec2_t *center) {
    uint32_t count = 0;
    *center = MAKE(vec2_t, 0, 0);

    FOR_CONTROLLABLE_SELECTED_UNITS(client, ent) {
        if (count >= max_units) {
            break;
        }
        if (!S_UnitCanTranslate(ent) || S_GoldMineWorkerIsInside(ent) || ent->data.UnitBalance->speed <= 0) {
            continue;
        }
        units[count++] = ent;
        center->x += ent->s.origin2.x;
        center->y += ent->s.origin2.y;
    }

    if (count > 0) {
        center->x /= count;
        center->y /= count;
    }
    return count;
}

/* Enter travel explicitly: queries never allocate, and Stop/arrival release this record. */
void G_BeginMovement(edict_t *ent) {
    assert(ent);
    G_InitUnitOrders(ent);
    if (!ent->movement) {
        ent->movement = G_AllocMovement();
        ent->movement->last_origin = ent->s.origin2;
        ent->movement->last_distance = -1.0f;
        ent->movement->heading = ent->s.angle;
    }
}

void move_reset_progress(edict_t *self) {
    G_BeginMovement(self);
    self->movement->last_origin = self->s.origin2;
    self->movement->last_distance = -1;
    move_local_route_clear(self);
    self->movement->route_resume_valid = false;
    self->movement->route_resume_active = false;
    self->movement->blocked_frames = 0;
    self->movement->dynamic_retry_valid = false;
    self->movement->dynamic_retry_time = 0;
    self->movement->flow_generation = 0;
    self->movement->flow_goal_reached = false;
    self->movement->flow_unreachable = false;
    self->movement->flow_direct = false;
    self->movement->nav_state = MOVE_NAV_NONE;
    self->movement->flow_fallback_goal = NULL;
    self->movement->flow_fallback_state = MOVE_FALLBACK_NONE;
    self->movement->worker_avoid_origin = self->s.origin2;
    self->movement->worker_avoid_heading = self->s.angle;
    self->movement->worker_avoid_blocked_frames = 0;
    self->movement->worker_avoid_active = false;
    self->movement->egress_valid = false;
    self->movement->group_speed = 0;  /* single-unit/default: travel at own speed */
    self->movement->group_move_id = 0;
    self->movement->group_goal = (vec2_t){ 0, 0 };
    self->movement->group_speed_checked_at = 0;
    self->movement->group_last_effective_speed = 0;
    self->movement->group_speed_checked = false;
}

void move_cancel_displacement(edict_t *self) {
    if (!self || !self->movement) return;
    self->movement->displacement_active = false;
}

bool move_displacement_active(edict_t const *self) {
    return self && self->movement && self->movement->displacement_active;
}

bool move_displacement_reached(edict_t *self) {
    if (!self || !self->movement || !self->movement->displacement_active) return false;
    if (Vector2_distance(&self->s.origin2, &self->movement->displacement_target) >
        unit_movedistance(self) + MOVE_ARRIVE_TOLERANCE)
        return false;
    if (M_MoveIsValid(self, &self->movement->displacement_target)) {
        self->s.origin2 = self->movement->displacement_target;
        self->s.origin.x = self->s.origin2.x;
        self->s.origin.y = self->s.origin2.y;
        self->s.origin.z = CM_GetHeightAtPoint(self->s.origin2.x, self->s.origin2.y);
        gi.LinkEntity(self);
    }
    move_cancel_displacement(self);
    return true;
}

void move_start_displacement(edict_t *self, vec2_t const *target) {
    if (!self || !target) return;
    move_reset_progress(self);
    self->movement->displacement_target = *target;
    self->movement->displacement_active = true;
    unit_setanimation(self, "walk");
}

/* Imvb is a flat integer bonus. Use the first matching owned grant, as in
 * S_ResolveAbilityAlias, but do not scan innate skills or inventory here.
 * Book children share this list; re-reading it leaves no stale bonus after
 * removal, rank changes, or a new SetUnitMoveSpeed base. */
static float granted_move_speed_bonus(edict_t const *unit) {
    edictAbilities_s const *grants = &unit->unit_state->overrides;
    FOR_LOOP(i, grants->added_count) {
        uint32_t const alias = grants->added[i];
        if (G_AbilityCode(alias) != MAKEFOURCC('A','I','m','s')) continue;
        uint32_t rank = MAX(1u, grants->added_level[i]);
        int32_t const levels = G_AbilityData(alias)->levels;
        if (levels > 0) rank = MIN(rank, (uint32_t)levels);
        return truncf(S_SpellData(alias, rank, 1));
    }
    return 0.0f;
}

/* Effective current move speed of a unit (runtime override, else data table). */
float unit_effective_speed(edict_t *ent) {
    if (!ent) return 0;
    float speed = ent->unitinfo.MoveSpeed > 0 || !ent->data.UnitBalance ?
                  ent->unitinfo.MoveSpeed : ent->data.UnitBalance->speed;
    if (!ent->unit_state) return speed;
    if (S_ItemSpeedActive(ent)) return game.constants.maxUnitSpeed;
    /* Apply flat speed before percentage modifiers; never mobilize a stationary unit. */
    float const bonus = speed > 0.0f ? granted_move_speed_bonus(ent) : 0.0f;
    if (bonus != 0.0f) speed = MAX(0.0f, speed + bonus);
    uint32_t level = G_UnitStatusLevel(ent, MAKEFOURCC('B', 'O', 'w', 'k'));
    if (level) speed *= 1.0f + G_AbilityLevel(MAKEFOURCC('A', 'O', 'w', 'k'), level)->data[0].number * 0.01f;
    speed *= 1.0f + S_TinkerEngineeringMoveBonus(ent);
    speed *= 1.0f + S_UnholyMoveBonus(ent);
    /* Status-owned movement contributions are resolved once, not per spell. */
    speed *= S_HumanMoveFactor(ent);
    speed *= MAX(0.0f, 1.0f + unit_status_modifier_total(ent, WC3_STATUS_MOD_MOVE_SPEED_PERCENT));
    speed = unit_apply_earthquake_speed(ent, speed);
    speed *= 1.0f - S_PurgeMoveReduction(ent);
    /* Slow Poison is included in the shared modifier total above. */
    /* Retail Banish slows movement by 50%; other ethereal sources need not. */
    if (S_UnitHasStatus(ent, MAKEFOURCC('B','H','b','n'))) speed *= 0.5f;
    speed *= 1.0f + S_EnduranceMoveBonus(ent);
    if (bonus != 0.0f && game.constants.maxUnitSpeed > 0.0f)
        speed = MIN(speed, game.constants.maxUnitSpeed);
    return speed;
}

/* Slowest move speed across a group, so the whole group travels at it. */
static float move_group_speed(edict_t *const *units, uint32_t count) {
    float slowest = 0;
    FOR_LOOP(i, count) {
        float const s = unit_effective_speed(units[i]);
        if (s > 0 && (slowest == 0 || s < slowest)) {
            slowest = s;
        }
    }
    return slowest;
}

/* Near-goal band where a Move settles when its exact goal is occupied; creep
 * guard arrival uses the same rule so a creep parked beside a filled anchor
 * counts as home. */
float move_settle_distance(edict_t *ent) {
    return unit_movedistance(ent) + ent->collision + MOVE_SLOT_MARGIN;
}

bool move_should_arrive(edict_t *ent, float move_distance) {
    vec2_t to_goal = Vector2_sub(&ent->goalentity->s.origin2, &ent->s.origin2);
    float const distance = Vector2_len(&to_goal);
    bool near = distance <= move_distance;

    if (!near) {
        /* A near-forward endpoint may be reached without a final turn, but
         * an arbitrary point behind the unit may not be snapped to. */
        vec2_t const direction = { cosf(ent->s.angle), sinf(ent->s.angle) };
        float const projected = Vector2_dot(&to_goal, &direction);
        float const lateral = fabsf(to_goal.x * direction.y - to_goal.y * direction.x);
        near = projected >= 0.0f && projected <= move_distance + MOVE_ARRIVE_TOLERANCE &&
               lateral <= MAX(MOVE_ARRIVE_TOLERANCE, ent->collision + MOVE_SLOT_MARGIN);
    }
    if (!near) return false;

    /* Near in Euclidean distance is not necessarily reachable: the final
     * segment must obey the same footprint-aware static legality as routing. */
    return G_UnitHasFlag(ent, UNIT_FLAG_NO_PATHING) ||
        CM_LineIsPathableForRadiusFlags(&ent->s.origin2,
            &ent->goalentity->s.origin2, ent->collision,
            M_UnitStaticPathingFlags(ent));
}

bool move_is_blocked(edict_t *ent, float distance, float move_distance) {
    if (!ent->movement) return false;
    float const settle_distance = move_distance + ent->collision + MOVE_SLOT_MARGIN;
    if (ent->movement->last_distance >= 0) {
        /* move_last_distance is the *closest* the unit has come to its goal (a
         * watermark), not just the previous frame's distance.  With move-time
         * block-and-slide a unit boxed in near its goal orbits it: distance
         * oscillates but never beats the watermark.  Measuring progress against
         * the best-so-far (instead of frame-to-frame) lets the stuck counter
         * accumulate through the orbit so the unit settles, instead of the
         * lateral motion resetting it every frame and walking forever. */
        float const improvement = ent->movement->last_distance - distance;
        float const moved = Vector2_distance(&ent->s.origin2, &ent->movement->last_origin);
        float const min_progress = MAX(1.0f, move_distance * 0.05f);
        float const min_moved = MAX(1.0f, move_distance * 0.25f);

        /* "Near goal" is judged by the watermark (the closest the unit has
         * ever come), not the current position: once a unit has reached its
         * best distance and can no longer improve on it, it is stuck even if
         * its orbit around the blocked goal momentarily flings it back out
         * past settle_distance. */
        if (improvement >= min_progress) {
            ent->movement->blocked_frames = 0;
            ent->movement->last_distance = distance;     /* advance the watermark */
        } else if (ent->movement->last_distance <= settle_distance || moved < min_moved) {
            ent->movement->blocked_frames++;             /* near goal, or barely moving */
        } else {
            ent->movement->blocked_frames = 0;           /* far away but still making way */
        }
    } else {
        ent->movement->last_distance = distance;
    }

    ent->movement->last_origin = ent->s.origin2;
    return ent->movement->last_distance <= settle_distance
        ? ent->movement->blocked_frames >= MOVE_SETTLE_FRAMES
        : ent->movement->blocked_frames >= MOVE_BLOCKED_FRAMES;
}

/* Interaction walkers sometimes stop just outside a blocked building because
 * another worker occupies the final approach lane.  Reuse Move's established
 * near-goal settle window instead of duplicating its margin/frame constants in
 * each behavior.  This only reports true when the unit has both stopped making
 * progress and reached the same near-goal band where an ordinary Move would
 * settle; a wall or disconnected route farther away is not an arrival. */
bool move_is_settled_near_goal(edict_t *ent, float distance, float move_distance) {
    float const settle_distance = move_distance + ent->collision + MOVE_SLOT_MARGIN;
    bool const blocked = move_is_blocked(ent, distance, move_distance);
    return blocked && ent->movement->last_distance <= settle_distance;
}

/* Unit-target Move/Smart is a persistent follow order rather than a snapshot
 * point move. Keep the target entity authoritative so a moving ally can be
 * tracked and the retained goal can be resumed after opportunistic combat. */
static bool follow_target_is_valid(edict_t const *self, edict_t const *target) {
    uint32_t owner;

    if (!self || !target || !target->inuse || !(target->svflags & SVF_MONSTER) || M_IsDead((edict_t *)target)) {
        return false;
    }
    if (self->s.player >= MAX_PLAYERS || target->s.player >= MAX_PLAYERS) {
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

static bool follow_can_auto_attack(edict_t const *self) {
    if (!self || !S_CargoAttacksEnabled(self) || self->unit_state->attack1.cooldown <= 0.0f ||
        (self->unit_state->attack1.damageBase <= 0 && self->unit_state->attack1.numberOfDice <= 0)) {
        return false;
    }
    return !level.mapinfo || level.mapinfo->players[self->s.player].playerType != kPlayerTypeNeutral;
}

float G_FollowStopRange(edict_t const *follower, edict_t const *target) {
    float configured;
    float collision_range;

    if (!follower || !target) return 0.0f;
    configured = G_UnitIsStructure(target)
        ? game.constants.structureFollowRange
        : game.constants.followRange;
    /* A pathing-footprint distance already includes the building extent, so
     * only the follower radius remains as its no-overlap lower bound. */
    collision_range = follower->collision;
    if (!G_UnitIsStructure(target) || !target->pathtex)
        collision_range += target->collision;
    return MAX(configured, collision_range);
}

/* Warsmash's unit canReach() tests a building target against its authored
 * pathing pixels instead of requiring the follower to approach the building
 * centre.  OpenRealm already uses the same footprint distance for Attack,
 * Repair, harvesting, militia, and cargo interactions; follow/rally must use
 * it too or a freshly trained unit can be nudged legally out of its producer
 * and then immediately walk back into the producer's blocked footprint.
 *
 * CM_DistanceToPathingFootprint() measures from the follower centre to the
 * blocked footprint edge.  StructureFollowRange remains the authored follow
 * margin, while the follower radius is the hard no-overlap lower bound.  The
 * target collision radius is intentionally not added when a real footprint is
 * available because that would count the building extent twice. */
static bool follow_footprint_distance(edict_t const *follower, edict_t const *target,
                                      float *distance) {
    float footprint;

    if (!follower || !target || !distance ||
        !G_UnitIsStructure(target) || !target->pathtex) {
        return false;
    }
    footprint = CM_DistanceToPathingFootprint(target, &follower->s.origin2);
    if (footprint >= FLT_MAX) return false;

    *distance = footprint;
    return true;
}

static void ai_follow_walk(edict_t *ent) {
    edict_t *target = ent->orders->follow_target;
    float distance;
    float follow_range;
    bool standing;

    if (!follow_target_is_valid(ent, target) ||
        ent->orders->follow_target_spawn_time != (target ? target->spawn_time : 0)) {
        ent->orders->follow_target = NULL;
        ent->orders->follow_target_spawn_time = 0;
        if (ent->goalentity == target) ent->goalentity = NULL;
        unit_stand(ent);
        return;
    }

    ent->goalentity = target;
    if (follow_can_auto_attack(ent) && G_ShouldAcquireThisFrame(ent) &&
        !S_IsExplicitMoveFollow(ent)) {
        edict_t *enemy = G_FindNearestEnemy(ent, G_AcquisitionRange(ent));
        if (enemy) {
            order_attack(ent, enemy);
            return;
        }
    }

    distance = M_DistanceToGoal(ent);
    follow_range = G_FollowStopRange(ent, target);
    follow_footprint_distance(ent, target, &distance);
    standing = G_AnimationHasPrimary(ent->animation, "stand");
    if (distance <= follow_range) {
        G_FreeMovement(ent);
        if (!standing) unit_setanimation(ent, "stand");
        return;
    }

    if (!ent->movement || standing) move_reset_progress(ent);
    unit_changeangle(ent);
    if (ent->movement->flow_unreachable) {
        unit_setanimation(ent, "stand");
        return;
    }
    unit_moveindirection(ent);
}

static umove_t follow_move_walk = { "walk", ai_follow_walk, NULL, CAbilityMove, .travel = true };

/* Tip24: an explicit unit Move follows without engaging. A Shift order can
 * replace the last issued id before it becomes active, and a follower inside
 * stop range keeps this behavior even after releasing its movement scratch. */
bool S_IsExplicitMoveFollow(edict_t const *unit) {
    unitOrder_t active;
    if (!unit || unit->currentmove != &follow_move_walk || !unit->orders ||
        !G_GetActiveUnitOrder(unit, &active) || active.target_type != UNIT_ORDER_TARGET_ENTITY ||
        strcmp(active.order, "move")) return false;
    edict_t const *leader = unit->orders->follow_target;
    return follow_target_is_valid(unit, leader) &&
           active.target_number == leader->s.number && active.target_spawn_time == leader->spawn_time &&
           unit->orders->follow_target_spawn_time == leader->spawn_time;
}

void order_follow_resume(edict_t *self) {
    edict_t *target;

    if (!self || S_GoldMineWorkerIsInside(self) || (self->aiflags & AI_IMMOBILE)) {
        return;
    }
    target = self->orders->follow_target;
    if (!follow_target_is_valid(self, target) ||
        self->orders->follow_target_spawn_time != (target ? target->spawn_time : 0)) {
        self->orders->follow_target = NULL;
        self->orders->follow_target_spawn_time = 0;
        if (self->goalentity == target) self->goalentity = NULL;
        unit_stand(self);
        return;
    }
    self->goalentity = target;
    self->orders->holding_position = false;
    move_reset_progress(self);
    unit_setmove(self, &follow_move_walk);
}

bool G_CanStartUnitFollow(edict_t const *self, edict_t const *target) {
    return self && !(self->aiflags & AI_IMMOBILE) && !S_GoldMineWorkerIsInside(self) &&
           follow_target_is_valid(self, target);
}

void order_follow(edict_t *self, edict_t *target) {
    if (!G_CanStartUnitFollow(self, target)) return;
    S_SpellCancelChannel(self);
    self->orders->attackmove_waypoint = NULL;
    self->orders->patrol_active = false;
    self->orders->patrol_goal = NULL;
    self->orders->patrol_goal_serial = 0;
    self->orders->follow_target = target;
    self->orders->follow_target_spawn_time = target->spawn_time;
    self->orders->holding_position = false;
    order_follow_resume(self);
}

static umove_t move_move_hold = { "stand", NULL, NULL, CAbilityMove };

bool move_is_terminal_hold(edict_t const *ent) {
    return ent && ent->currentmove == &move_move_hold;
}

static void move_hold(edict_t *ent) {
    if (ent->orders->guard_state == GUARD_RETURNING) {
        /* Treat the normal near-goal blocked settle as completion of the
         * internal guard return; do not strand the unit in an active Move pose. */
        ent->orders->guard_state = GUARD_IDLE;
        ent->goalentity = NULL;
        unit_stand(ent);
        return;
    }
    /* A terminal blocked/unreachable Move is complete for queue purposes.
     * Continue a Shift chain instead of stranding pending commands behind the
     * legacy hold pose. */
    if (G_UnitStartNextQueuedOrder(ent)) return;
    /* Before switching to the terminal Hold state (and A_MOVE_LEAVE),
     * let an internal Wander Move return to idle. Ordinary orders retain
     * their existing Hold behaviour. */
    if (S_UnitAbilityEvent(ent, A_MOVE_BLOCKED)) return;
    ent->build = NULL;
    ent->s.renderfx &= ~RF_NO_UBERSPLAT;
    ent->s.ability = 0;
    ent->movement->last_distance = 0;
    ent->movement->blocked_frames = 0;
    unit_setmove(ent, &move_move_hold);
}

/* Even a one-step Move must respect PropWindow. Arrival may snap a short
 * legal segment, but may not translate that segment while facing away. */
static bool move_arrival_turn_pending(edict_t *ent, vec2_t const *endpoint) {
    vec2_t const delta = Vector2_sub(endpoint, &ent->s.origin2);
    if (Vector2_len(&delta) <= 0.001f) return false; /* already there */
    return fabsf(angle_wrap(atan2f(delta.y, delta.x) - ent->s.angle)) >=
        ent->unitinfo.PropWindow;
}

static uint32_t move_goal_generation(edict_t const *goal) {
    if (goal->route && goal->s.number >= level.waypoints.base &&
        goal->s.number - level.waypoints.base < level.waypoints.count)
        return goal->route->serial;
    return goal->spawn_time;
}

static void ai_move_walk(edict_t *ent) {
    /* Move's destination may be a private waypoint or an interaction entity.
     * Reused edict slots must not silently become this order's destination. */
    if (!ent->goalentity || !ent->goalentity->inuse || !ent->movement ||
        ent->movement->active_move_goal_generation != move_goal_generation(ent->goalentity)) {
        ent->stand(ent); /* includes FIFO handoff */
        return;
    }
    float distance = M_DistanceToGoal(ent);
    float move_distance = unit_movedistance(ent);
    float const settle_distance = move_distance + ent->collision + MOVE_SLOT_MARGIN;
    bool blocked;

    if (S_UnitIsCycloned(ent) || G_UnitStatusLevel(ent, MAKEFOURCC('B', 'E', 'e', 'r'))
        || S_PurgeIsImmobilized(ent)) {
        move_route_wait_diag(ent, false, MOVE_DIAG_NONE);
        ent->stand(ent);
        return;
    }

    if (move_displacement_active(ent) && !move_displacement_reached(ent)) {
        unit_changeangle(ent);
        unit_moveindirection(ent);
        return;
    }

    if (ent->movement && ent->movement->flow_fallback_state == MOVE_FALLBACK_APPLIED &&
        ent->movement->flow_fallback_goal == ent->goalentity &&
        ent->movement->flow_fallback_goal_spawn == ent->goalentity->spawn_time &&
        ent->movement->flow_fallback_revision == CM_GetPathRevision() &&
        Vector2_distance(&ent->movement->flow_fallback_target,
                         &ent->goalentity->s.origin2) < 0.01f &&
        Vector2_distance(&ent->s.origin2, &ent->movement->flow_fallback_approach) <=
            move_distance + MOVE_ARRIVE_TOLERANCE &&
        CM_LineIsPathableForRadiusFlags(&ent->s.origin2,
            &ent->movement->flow_fallback_approach, ent->collision,
            M_UnitStaticPathingFlags(ent))) {
        /* A construction detour is staging, so the authored destination
         * remains active until the footprint changes. */
        bool const staging = move_has_active_construction();
        if (move_arrival_turn_pending(ent, &ent->movement->flow_fallback_approach)) {
            vec2_t const direction = Vector2_sub(&ent->movement->flow_fallback_approach, &ent->s.origin2);
            unit_apply_heading(ent, &direction, MOVE_AVOID_GENERIC);
            move_stand_without_translation(ent);
            return;
        }
        if (!M_MoveIsValid(ent, &ent->movement->flow_fallback_approach)) {
            move_stand_without_translation(ent);
            return;
        }
        if (Vector2_distance(&ent->s.origin2, &ent->movement->flow_fallback_approach) <= move_distance)
            unit_commit_step(ent, &ent->movement->flow_fallback_approach);
        if (staging) {
            move_stand_without_translation(ent);
            return;
        }
        if (S_UnitAbilityMoveArrive(ent)) return;
        ent->stand(ent);
        return;
    }

    if (move_should_arrive(ent, move_distance)) {
        if (move_arrival_turn_pending(ent, &ent->goalentity->s.origin2)) {
            if (G_UnitHasFlag(ent, UNIT_FLAG_NO_PATHING))
                unit_changeangle_towards_point(ent, &ent->goalentity->s.origin2);
            else
                unit_changeangle(ent);
            move_stand_without_translation(ent);
            return;
        }
#ifdef WC3_DEBUG_BUILD
        if (ent->class_id == MAKEFOURCC('h','p','e','a'))
            fprintf(stderr, "WC3_BUILD move-arrive unit=%ld origin=(%.1f,%.1f) target=(%.1f,%.1f) distance=%.1f goal=%ld\n",
                    (long)(ent - g_edicts), ent->s.origin2.x, ent->s.origin2.y,
                    ent->goalentity ? ent->goalentity->s.origin2.x : 0.0f,
                    ent->goalentity ? ent->goalentity->s.origin2.y : 0.0f,
                    distance, ent->goalentity ? (long)(ent->goalentity - g_edicts) : -1L);
#endif
        /* Snap exactly onto the goal only if that spot is actually free; if the
         * goal is occupied (e.g. ordered onto another unit, or an attack target)
         * stop where we are rather than overlapping it. */
        if (M_MoveIsValid(ent, &ent->goalentity->s.origin2))
            unit_commit_step(ent, &ent->goalentity->s.origin2);
        if (S_UnitAbilityMoveArrive(ent)) return;
        if (ent->orders->guard_state == GUARD_RETURNING) {
            ent->orders->guard_state = GUARD_IDLE;
            ent->goalentity = NULL;
        }
        ent->stand(ent);
    } else {
        blocked = move_is_blocked(ent, distance, move_distance);

        /* Plain Move owns a private destination, so location-aware steering
         * uses the mover footprint and retargets a disconnected click before
         * this behavior treats an unresolved route as terminal. */
        if (G_UnitHasFlag(ent, UNIT_FLAG_NO_PATHING)) {
            /* Scripted pathing-disabled units must keep their authored point
             * order. Static route fields can redirect them away from the
             * trigger even though movement itself ignores those blockers. */
            unit_changeangle_towards_point(ent, &ent->goalentity->s.origin2);
            move_route_wait_diag(ent, false, MOVE_DIAG_NONE);
            unit_moveindirection(ent);
            return;
        }
        unit_changeangle(ent);

        if (ent->movement->flow_unreachable &&
            ent->movement->flow_fallback_state == MOVE_FALLBACK_APPLIED) {
            /* The correction was just selected; navigate towards it on the
             * next tick rather than overriding it with a raw-click heading. */
            return;
        }

        if (ent->movement->flow_unreachable) {
            vec2_t approach;
            vec2_t direction;
            /* A map edit may disconnect the authored point. Keep the order
             * and use a legal approach if the bounded search can provide it. */
            if (CM_ClosestReachablePointForRadiusFlags(&ent->s.origin2,
                                                       &ent->goalentity->s.origin2,
                                                       ent->collision,
                                                       M_UnitStaticPathingFlags(ent),
                                                       &approach)) {
#ifdef WC3_DEBUG_BUILD
                if (ent->class_id == MAKEFOURCC('h','p','e','a'))
                    fprintf(stderr, "WC3_BUILD move-approach unit=%ld from=(%.1f,%.1f) approach=(%.1f,%.1f) target=(%.1f,%.1f) goal=%ld\n",
                            (long)(ent - g_edicts), ent->s.origin2.x, ent->s.origin2.y,
                            approach.x, approach.y, ent->goalentity->s.origin2.x,
                            ent->goalentity->s.origin2.y, (long)(ent->goalentity - g_edicts));
#endif
                /* unit_changeangle() normally owns this fallback. Keep the
                 * original waypoint authoritative if it could not install a
                 * temporary approach route for this tick. */
            }
            /* The closest-cell query can return the original point even when
             * the flow interpolation has no descending neighbour. Use the
             * persistent A* accelerator for the actual detour before falling
             * back to local steering; a cinematic move must not be cancelled. */
            if (unit_accel_direction_to_point(ent, &ent->goalentity->s.origin2,
                                              ent->collision, &direction)) {
                ent->movement->flow_unreachable = false;
                ent->movement->flow_direct = false;
                unit_apply_heading(ent, &direction, MOVE_AVOID_GENERIC);
                unit_moveindirection(ent);
                return;
            }
            /* Disconnected or search-exhausted: never charge at the blocked
             * click along the old heading. A subsequent revision/retry may
             * produce a legal approach; the original order remains intact. */
            ent->movement->nav_state = MOVE_NAV_BLOCKED_RETRY;
            return;
        }
        if (!ent->movement->flow_direct && !ent->movement->path.valid && !ent->movement->flow_generation &&
            !ent->movement->route_resume_active) {
            move_route_wait_diag(ent, true, MOVE_DIAG_ROUTE_WAIT);
            move_stand_without_translation(ent);
            return; /* resumable route field is still being built */
        }
        move_route_wait_diag(ent, false, MOVE_DIAG_NONE);
        if (ent->movement->flow_goal_reached) {
            /* A location order whose private waypoint is unreachable ends at
             * the closest legal cell.  Wait there in the stand pose; the order
             * stays alive (nothing is consumed) and resumes when the route
             * becomes reachable again.  Reachable waypoints always settle inside
             * `settle_distance` first, so this branch only covers offset route
             * ends such as a destination inside blocked pathing. */
            if (move_has_active_construction()) {
                if (!G_AnimationHasPrimary(ent->animation, "stand"))
                    unit_setanimation(ent, "stand");
            } else {
                /* The point Move owns its legal adjusted raster endpoint. Its
                 * ability callback/queue, not the routing system, completes it. */
                if (S_UnitAbilityMoveArrive(ent)) return;
                ent->stand(ent);
            }
            return;
        }

        /* Retail move orders keep trying when another unit temporarily blocks
         * the path.  Preserve the old near-goal settle behavior so an occupied
         * final slot does not orbit forever, but do not cancel a distant move
         * merely because local avoidance failed for a short period. */
        if (blocked && ent->movement->last_distance <= settle_distance &&
            ent->movement->flow_fallback_state != MOVE_FALLBACK_APPLIED &&
            !(ent->movement->local_route.valid &&
              (ent->movement->local_route.status == CM_ROUTE_PARTIAL ||
               ent->movement->local_route.dynamic_detour))) {
            moveIdleSnapshot_t stationary;
            move_idle_snapshot(ent, &ent->goalentity->s.origin2, ent->collision, &stationary);
            /* A temporarily occupied final lane must not turn the order into
             * permanent Hold: retry after the body leaves or find a detour. */
            if (move_idle_segment_blocked(&ent->s.origin2,
                                           &ent->goalentity->s.origin2, &stationary))
                return;
            /* A partial/local approach or explicit corrected endpoint is
             * still in progress, even when near the authored click. */
            move_hold(ent);
            return;
        }
        if (blocked)
            ent->movement->blocked_frames = 0;
        unit_moveindirection(ent);
    }
}

static umove_t move_move_walk = { "walk", ai_move_walk, NULL, CAbilityMove, .travel = true };

/* Identify the ordinary walk move so spell approach orders can detect replacement. */
bool move_is_active_order_walk(edict_t const *ent) {
    return ent && ent->currentmove == &move_move_walk;
}

bool S_UnitIsEntanglingRooted(edict_t const *unit) {
    return unit && G_UnitStatusLevel(unit, MAKEFOURCC('B', 'E', 'e', 'r')); /* Distinct from generic ROOTED: Roots also disarms. */
}

bool S_UnitIsDisarmed(edict_t const *unit) {
    return S_UnitIsEntanglingRooted(unit) ||
           (unit && G_UnitStatusLevel(unit, MAKEFOURCC('B', 'm', 'l', 't')));
}

/* Move owns translation eligibility. False means the unit cannot change
 * position this tick (immobile, Cyclone, Entangling Roots, Ensnare, Purge
 * pause). Entangling Roots is also a disarm; attack owns that separate check. */
bool S_UnitCanTranslate(edict_t const *unit) {
    if (!unit) return false;
    if (S_ManaFlareActive(unit)) return false;
    if ((unit->aiflags & AI_IMMOBILE) || S_UnitIsCycloned(unit) ||
        unit_hasstatusstate(unit, WC3_STATUS_STATE_STUNNED) ||
        unit_hasstatusstate(unit, WC3_STATUS_STATE_ROOTED) || S_PurgeIsImmobilized(unit)) return false;
    return true;
}

/* Set the unit's move target and begin walking.
 * goalentity must be a waypoint or any entity whose origin is the destination. */
void order_move(edict_t *self, edict_t *target) {
    if (S_GoldMineWorkerIsInside(self))
        return;
    if ((self->aiflags & AI_IMMOBILE) || S_UnitIsCycloned(self) || unit_hasstatusstate(self, WC3_STATUS_STATE_ROOTED)
        || S_PurgeIsImmobilized(self))
        return;
    S_SpellCancelChannel(self);
    move_cancel_displacement(self);
    {
        abilityCall_t call = MAKE(abilityCall_t, .entity = target);
        S_UnitAbilityEventWithCall(self, A_MOVE_START, &call);
    }
    self->goalentity = target;
    self->unit_state->attack_target_spawn_time = 0;
    self->orders->attackmove_waypoint = NULL;
    self->orders->patrol_active = false;
    self->orders->patrol_goal = NULL;
    self->orders->patrol_goal_serial = 0;
    self->orders->follow_target = NULL;
    self->orders->holding_position = false;
#ifdef WC3_DEBUG_BUILD
    if (self->class_id == MAKEFOURCC('h','p','e','a'))
        fprintf(stderr, "WC3_BUILD move-order unit=%ld origin=(%.1f,%.1f) target=(%.1f,%.1f) goal=%ld\n",
                (long)(self - g_edicts), self->s.origin2.x, self->s.origin2.y,
                target->s.origin2.x, target->s.origin2.y, (long)(target - g_edicts));
#endif
    move_reset_progress(self);
    self->movement->active_move_goal_generation = move_goal_generation(target);
    unit_setmove(self, &move_move_walk);
    /* No route heading exists at submission time. Hold the stand pose instead
     * of showing a walking unit facing its previous, often opposite, heading. */
    unit_setanimation(self, "stand");
}

/* Handle a right-click move command from the client.
 * Creates a shared waypoint at the clicked map position, issues move orders
 * to all currently selected units, and sends a move-confirmation effect back
 * to the commanding client (svc_temp_entity / TE_MOVE_CONFIRMATION). */
static bool move_selection_order(edict_t *clent, vec2_t const *location, bool smart) {
    edict_t *units[MAX_SELECTED_ENTITIES];
    moveSlot_t reserved[MAX_SELECTED_ENTITIES];
    vec2_t center;
    vec2_t confirmation = *location;
    bool have_confirmation = false;
    bool issued = false;
    uint32_t num_units = move_collect_selected(clent->client, units, MAX_SELECTED_ENTITIES, &center);
    float spacing = move_slot_spacing(units, num_units);
    edict_t *route_waypoint;

    if (num_units == 0) {
        return false;
    }
    /* A multi-unit move travels at the slowest member's speed so the group
     * stays together (WC3).  A lone unit keeps its own speed (cap 0). */
    float const group_speed = num_units > 1 ? move_group_speed(units, num_units) : 0;
    /* Per-map monotonic IDs are saved with queued legs; no pointer-based group
     * registry survives unit removal or save/load. A single unit needs no ID. */
    uint32_t group_id = 0;
    if (num_units > 1) {
        group_id = ++level.next_group_move_id;
        if (!group_id) group_id = ++level.next_group_move_id;
    }
    route_waypoint = clent->client->menu.order_queued ? NULL : Waypoint_add(location);

    FOR_LOOP(i, num_units) {
        edict_t *ent = units[i];
        vec2_t preferred = move_preferred_slot(ent, &center, location, spacing, num_units);
        vec2_t target;

        if (!move_find_reserved_slot(location,
                                     &preferred,
                                     ent->collision,
                                     M_UnitStaticPathingFlags(ent),
                                     spacing,
                                     num_units,
                                     reserved,
                                     i,
                                     &target)) {
            target = *location;
            CM_ClosestPathablePointForRadiusFlags(location, ent->collision, M_UnitStaticPathingFlags(ent), &target);
        }
        reserved[i] = (moveSlot_t){ target, ent->collision };
        if (!have_confirmation) {
            confirmation = target;
            have_confirmation = true;
        }
        /* Route immediate and Shift input through the same order admission,
         * FIFO, active-order tracking and JASS notification as script orders. */
        bool const queued = clent->client->menu.order_queued;
        uint32_t const player = clent->client->ps.number;
        bool const accepted = smart
            ? G_IssueGroupSmartOrder(ent, &target, queued, player, group_speed, group_id, location)
            : G_IssueGroupMoveOrder(ent, &target, queued, player, group_speed, group_id, location);
        if (!accepted) continue;
        if (route_waypoint && ent->goalentity && ent->goalentity->route)
            ent->goalentity->route->shared_goal = route_waypoint;
        issued = true;
    }
    if (issued) G_SendPointConfirmation(clent, &confirmation, false);
    return issued;
}

bool move_selectlocation(edict_t *clent, vec2_t const *location) {
    return move_selection_order(clent, location, false);
}

bool move_smartlocation(edict_t *clent, vec2_t const *location) {
    return move_selection_order(clent, location, true);
}

/* CmdMove on a unit issues Move, not Smart: no repair/harvest dispatch or
 * snapshot point. Check follow eligibility before replacing or queueing work. */
static bool move_selecttarget(edict_t *clent, edict_t *target) {
    gameClient_t *client = clent->client;
    edict_t *units[MAX_SELECTED_ENTITIES];
    vec2_t center;
    uint32_t const count = move_collect_selected(client, units, MAX_SELECTED_ENTITIES, &center);
    bool issued = false;

    FOR_LOOP(i, count) {
        edict_t *unit = units[i];
        if (unit == target || !follow_target_is_valid(unit, target)) continue;
        if (G_IssueUnitTargetOrder(unit, "move", target, client->menu.order_queued,
                                   client->ps.number)) issued = true;
    }
    return issued;
}

BZ_COMMAND_PROC(AbilityMove) {
    UI_AddCancelButton(clent);
    clent->client->menu.on_entity_selected = move_selecttarget;
    clent->client->menu.on_location_selected = move_selectlocation;
    clent->client->menu.supports_order_queue = true;
}
