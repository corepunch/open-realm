/* Authoritative SC2 world clocks. */
typedef struct sc2WorldClock_s {
    double day_phase;
    double day_length;
    double mission_seconds;
    double remaining_seconds;
    bool day_paused;
    bool mission_paused;
    bool remaining_paused;
} sc2WorldClock_t;
static sc2WorldClock_t sc2_world_clock;

static void sc2_world_reset(void) {
    sc2_world_clock = (sc2WorldClock_t){ .day_length = 86400.0 };
}
static void sc2_world_tick(float seconds) {
    sc2WorldClock_t *clock = &sc2_world_clock;
    if (!clock->day_paused && clock->day_length > 0.0)
        clock->day_phase = fmod(clock->day_phase + (double)seconds / clock->day_length, 1.0);
    if (!clock->mission_paused) clock->mission_seconds += (double)seconds;
    if (!clock->remaining_paused && clock->remaining_seconds > 0.0) {
        clock->remaining_seconds -= (double)seconds;
        if (clock->remaining_seconds < 0.0) clock->remaining_seconds = 0.0;
    }
}
static uint32_t sc2_GameTimeOfDayGet(jass_t *j) {
    unsigned total = (unsigned)(sc2_world_clock.day_phase * 86400.0 + 0.5);
    unsigned h = (total / 3600) % 24, m = (total / 60) % 60, s = total % 60;
    char text[16];
    snprintf(text, sizeof(text), "%02u:%02u:%02u", h, m, s);
    return jass_pushstring(j, text);
}
static bool sc2_world_parse_two(cstring_t *cursor, unsigned *out) {
    if (!(*cursor)[0] || !(*cursor)[1] || !isdigit((unsigned char)(*cursor)[0]) ||
        !isdigit((unsigned char)(*cursor)[1])) return false;
    *out = (unsigned)((*cursor)[0] - '0') * 10u + (unsigned)((*cursor)[1] - '0');
    *cursor += 2;
    return true;
}
static uint32_t sc2_GameTimeOfDaySet(jass_t *j) {
    cstring_t cursor = jass_checkstring(j, 1);
    unsigned h, m = 0, s = 0;
    bool valid = cursor && sc2_world_parse_two(&cursor, &h);
    if (valid && *cursor) {
        valid = *cursor++ == ':' && sc2_world_parse_two(&cursor, &m) && *cursor++ == ':' && sc2_world_parse_two(&cursor, &s) && *cursor == '\0';
    }
    if (!valid || h >= 24 || m >= 60 || s >= 60) {
        jass_rterror(j, "GameTimeOfDaySet requires HH or HH:MM:SS");
        return 0;
    }
    sc2_world_clock.day_phase = (double)(h * 3600 + m * 60 + s) / 86400.0;
    return 0;
}
static uint32_t sc2_GameTimeOfDayGetLength(jass_t *j) { return jass_pushnumber(j, (float)sc2_world_clock.day_length); }
static uint32_t sc2_GameTimeOfDaySetLength(jass_t *j) {
    float length = jass_checknumber(j, 1);
    if (!isfinite(length) || length < 0.0f) { jass_rterror(j, "day length must be nonnegative and finite"); return 0; }
    sc2_world_clock.day_length = (double)length;
    return 0;
}
static uint32_t sc2_GameTimeOfDayPause(jass_t *j) { sc2_world_clock.day_paused = jass_checkboolean(j, 1); return 0; }
static uint32_t sc2_GameTimeOfDayIsPaused(jass_t *j) { return jass_pushboolean(j, sc2_world_clock.day_paused); }
static uint32_t sc2_GameSetMissionTimePaused(jass_t *j) { sc2_world_clock.mission_paused = jass_checkboolean(j, 1); return 0; }
static uint32_t sc2_GameIsMissionTimePaused(jass_t *j) { return jass_pushboolean(j, sc2_world_clock.mission_paused); }
static uint32_t sc2_GameGetMissionTime(jass_t *j) { return jass_pushnumber(j, (float)sc2_world_clock.mission_seconds); }
static uint32_t sc2_GameSetAbsoluteTimeRemaining(jass_t *j) {
    float seconds = jass_checknumber(j, 1);
    if (!isfinite(seconds)) { jass_rterror(j, "absolute time must be finite"); return 0; }
    sc2_world_clock.remaining_seconds = seconds > 0.0f ? (double)seconds : 0.0;
    return 0;
}
static uint32_t sc2_GameGetAbsoluteTimeRemaining(jass_t *j) { return jass_pushnumber(j, (float)sc2_world_clock.remaining_seconds); }
static uint32_t sc2_GameSetAbsoluteTimeRemainingPaused(jass_t *j) { sc2_world_clock.remaining_paused = jass_checkboolean(j, 1); return 0; }
static uint32_t sc2_GameGetAbsoluteTimeRemainingPaused(jass_t *j) { return jass_pushboolean(j, sc2_world_clock.remaining_paused); }
