/* Game time controls shared by Galaxy callbacks and the server tick. */
typedef struct {
    int32_t speed, minimum_speed;
    float time_scale;
    bool speed_locked, seed_locked;
    int32_t seed;
    uint64_t random_state;
    double fractional_ms;
} sc2GameClock_t;
static sc2GameClock_t sc2_game_clock;

static float sc2_game_speed_scale(int32_t speed) {
    static float const scales[] = { 0.6f, 0.8f, 1.0f, 1.2f, 1.4f };
    return scales[speed];
}
static float sc2_game_clock_scale(void) {
    return sc2_game_speed_scale(sc2_game_clock.speed) * sc2_game_clock.time_scale;
}
static uint32_t sc2_game_clock_advance_ms(void) {
    double elapsed = (double)FRAMETIME * sc2_game_clock_scale() + sc2_game_clock.fractional_ms;
    uint32_t whole = elapsed > 0.0 ? (uint32_t)elapsed : 0;
    sc2_game_clock.fractional_ms = elapsed - whole;
    return whole;
}
static void sc2_game_clock_reset(void) {
    sc2_game_clock = (sc2GameClock_t){ .speed = 2, .time_scale = 1.0f, .random_state = UINT64_C(0x9e3779b97f4a7c15) };
}
static uint32_t sc2_game_random_u32(void) {
    uint64_t x = sc2_game_clock.random_state;
    x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
    sc2_game_clock.random_state = x;
    return (uint32_t)((x * UINT64_C(0x2545f4914f6cdd1d)) >> 32);
}
static uint32_t sc2_game_random_range(uint32_t span) {
    uint32_t value, threshold = (uint32_t)(-span) % span;
    do value = sc2_game_random_u32(); while (value < threshold);
    return value % span;
}
static uint32_t sc2_GameGetSpeedValue(jass_t *j) { return jass_pushinteger(j, sc2_game_clock.speed); }
static uint32_t sc2_GameGetSpeed(jass_t *j) { return jass_pushnumber(j, sc2_game_speed_scale(sc2_game_clock.speed)); }
static uint32_t sc2_GameSetSpeedValue(jass_t *j) {
    int32_t speed = jass_checkinteger(j, 1);
    if (speed < 0 || speed > 4) {
        jass_rterror(j, "GameSetSpeedValue outside configured range"); return 0;
    }
    if (!sc2_game_clock.speed_locked) sc2_game_clock.speed = MAX(speed, sc2_game_clock.minimum_speed);
    return 0;
}
static uint32_t sc2_GameSetSpeedValueMinimum(jass_t *j) {
    int32_t speed = jass_checkinteger(j, 1);
    if (speed < 0 || speed > 4) { jass_rterror(j, "GameSetSpeedValueMinimum outside [0,4]"); return 0; }
    sc2_game_clock.minimum_speed = speed;
    if (sc2_game_clock.speed < speed) sc2_game_clock.speed = speed;
    return 0;
}
static uint32_t sc2_GameGetSpeedValueMinimum(jass_t *j) { return jass_pushinteger(j, sc2_game_clock.minimum_speed); }
static uint32_t sc2_GameSetSpeedLocked(jass_t *j) { sc2_game_clock.speed_locked = jass_checkboolean(j, 1); return 0; }
static uint32_t sc2_GameIsSpeedLocked(jass_t *j) { return jass_pushboolean(j, sc2_game_clock.speed_locked); }
static uint32_t sc2_GameSetGlobalTimeScale(jass_t *j) {
    float scale = jass_checknumber(j, 1);
    double max_scale = (double)UINT32_MAX / ((double)FRAMETIME * (double)sc2_game_speed_scale(4));
    if (!isfinite(scale) || scale < 0.0f || (double)scale > max_scale) { jass_rterror(j, "GameSetGlobalTimeScale requires a finite nonnegative value within frame range"); return 0; }
    sc2_game_clock.time_scale = scale; return 0;
}
static uint32_t sc2_GameGetGlobalTimeScale(jass_t *j) { return jass_pushnumber(j, sc2_game_clock.time_scale); }
static uint32_t sc2_GameSetSeed(jass_t *j) { if (!sc2_game_clock.seed_locked) { sc2_game_clock.seed = jass_checkinteger(j, 1); sc2_game_clock.random_state = (uint32_t)sc2_game_clock.seed | (UINT64_C(1) << 32); } return 0; }
static uint32_t sc2_GameSetSeedLocked(jass_t *j) { sc2_game_clock.seed_locked = jass_checkboolean(j, 1); return 0; }
static uint32_t sc2_GameIsSeedLocked(jass_t *j) { return jass_pushboolean(j, sc2_game_clock.seed_locked); }
static uint32_t sc2_GameMapName(jass_t *j) {
    cstring_t name = sc2_gmap_active && sc2_galaxy_map_name ? sc2_galaxy_map_name() : NULL;
    if (!name || !*name) { jass_rterror(j, "GameMapName: loaded map name is unavailable"); return 0; }
    return jass_pushstring(j, name);
}
static uint32_t sc2_GameMapPath(jass_t *j) {
    if (!sc2_gmap_active) { jass_rterror(j, "GameMapPath: loaded map path is unavailable"); return 0; }
    return jass_pushstring(j, sc2_gdir);
}
