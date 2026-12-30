/* datetime values use UNIX epoch seconds and UTC calendar fields. */
#ifndef SC2_GALAXY_DATETIME_H
#define SC2_GALAXY_DATETIME_H

#include <time.h>

extern handle_t jass_newhandle(jass_t *j, uint32_t size, cstring_t type);
typedef struct { int32_t epoch; } sc2GalaxyDateTime_t;
static int64_t (*sc2_datetime_clock_source)(void);
static int64_t sc2_datetime_initial_epoch;
static bool sc2_datetime_initial_valid;

static int64_t sc2_datetime_platform_clock(void) {
    time_t now = time(NULL);
    return now == (time_t)-1 ? INT64_MIN : (int64_t)now;
}
void galaxy_set_datetime_clock_source(int64_t (*source)(void)) {
    sc2_datetime_clock_source = source;
    sc2_datetime_initial_valid = false;
}
static int64_t sc2_datetime_clock(void) {
    return sc2_datetime_clock_source ? sc2_datetime_clock_source() : sc2_datetime_platform_clock();
}
void galaxy_datetime_capture_initial(void) {
    int64_t now = sc2_datetime_clock();
    sc2_datetime_initial_valid = now >= INT32_MIN && now <= INT32_MAX;
    if (sc2_datetime_initial_valid) sc2_datetime_initial_epoch = now;
}
void galaxy_datetime_reset(void) { sc2_datetime_initial_valid = false; }

static sc2GalaxyDateTime_t *sc2_datetime_arg(jass_t *j, int index) {
    sc2GalaxyDateTime_t *value = jass_checkhandle(j, index, "datetime");
    if (!value) jass_rterror(j, "DateTime operation requires a valid datetime");
    return value;
}
static uint32_t sc2_IntToDateTime(jass_t *j) {
    int32_t epoch = jass_checkinteger(j, 1);
    sc2GalaxyDateTime_t *value = jass_newhandle(j, sizeof(*value), "datetime");
    if (!value) { jass_rterror(j, "IntToDateTime allocation failed"); return 0; }
    value->epoch = epoch;
    return 1;
}
static uint32_t sc2_CurrentDateTimeGet(jass_t *j) {
    int64_t now = sc2_datetime_clock();
    if (now < INT32_MIN || now > INT32_MAX) {
        jass_rterror(j, "CurrentDateTimeGet epoch is outside the native integer range");
        return 0;
    }
    sc2GalaxyDateTime_t *value = jass_newhandle(j, sizeof(*value), "datetime");
    if (!value) { jass_rterror(j, "CurrentDateTimeGet allocation failed"); return 0; }
    value->epoch = (int32_t)now;
    return 1;
}
static uint32_t sc2_InitialDateTimeGet(jass_t *j) {
    if (!sc2_datetime_initial_valid) {
        jass_rterror(j, "InitialDateTimeGet has no representable map-start timestamp");
        return 0;
    }
    sc2GalaxyDateTime_t *value = jass_newhandle(j, sizeof(*value), "datetime");
    if (!value) { jass_rterror(j, "InitialDateTimeGet allocation failed"); return 0; }
    value->epoch = (int32_t)sc2_datetime_initial_epoch;
    return 1;
}
static uint32_t sc2_DateTimeToInt(jass_t *j) {
    sc2GalaxyDateTime_t *value = sc2_datetime_arg(j, 1);
    return value ? jass_pushinteger(j, value->epoch) : 0;
}
static uint32_t sc2_DateTimeIsBefore(jass_t *j) {
    sc2GalaxyDateTime_t *a = sc2_datetime_arg(j, 1), *b = sc2_datetime_arg(j, 2);
    return a && b ? jass_pushboolean(j, a->epoch < b->epoch) : 0;
}
static uint32_t sc2_DateTimeIsAfter(jass_t *j) {
    sc2GalaxyDateTime_t *a = sc2_datetime_arg(j, 1), *b = sc2_datetime_arg(j, 2);
    return a && b ? jass_pushboolean(j, a->epoch > b->epoch) : 0;
}

/* Epoch zero is Thursday, 1970-01-01. Galaxy weekday indexes begin Sunday=0. */
static void sc2_datetime_components(int32_t epoch, int32_t *year, int32_t *month,
                                    int32_t *day, int32_t *hour, int32_t *minute,
                                    int32_t *second, int32_t *weekday) {
    int64_t seconds = epoch;
    int64_t days = seconds / 86400;
    int64_t day_seconds = seconds % 86400;
    if (day_seconds < 0) { day_seconds += 86400; days--; }
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp + (mp < 10 ? 3 : -9);
    y += m <= 2;
    *year = (int32_t)y; *month = (int32_t)m; *day = (int32_t)d;
    *hour = (int32_t)(day_seconds / 3600);
    *minute = (int32_t)((day_seconds / 60) % 60);
    *second = (int32_t)(day_seconds % 60);
    *weekday = (int32_t)((days + 4) % 7);
    if (*weekday < 0) *weekday += 7;
}

enum { SC2_DATETIME_YEAR, SC2_DATETIME_MONTH, SC2_DATETIME_DAY, SC2_DATETIME_HOUR,
       SC2_DATETIME_MINUTE, SC2_DATETIME_SECOND, SC2_DATETIME_WEEKDAY };
static uint32_t sc2_datetime_component(jass_t *j, int component) {
    sc2GalaxyDateTime_t *value = sc2_datetime_arg(j, 1);
    if (!value) return 0;
    int32_t year, month, day, hour, minute, second, weekday;
    sc2_datetime_components(value->epoch, &year, &month, &day, &hour, &minute, &second, &weekday);
    int32_t result[] = { year, month, day, hour, minute, second, weekday };
    return jass_pushinteger(j, result[component]);
}
static uint32_t sc2_GetDateTimeYear(jass_t *j) { return sc2_datetime_component(j, SC2_DATETIME_YEAR); }
static uint32_t sc2_GetDateTimeMonth(jass_t *j) { return sc2_datetime_component(j, SC2_DATETIME_MONTH); }
static uint32_t sc2_GetDateTimeDay(jass_t *j) { return sc2_datetime_component(j, SC2_DATETIME_DAY); }
static uint32_t sc2_GetDateTimeHour(jass_t *j) { return sc2_datetime_component(j, SC2_DATETIME_HOUR); }
static uint32_t sc2_GetDateTimeMinute(jass_t *j) { return sc2_datetime_component(j, SC2_DATETIME_MINUTE); }
static uint32_t sc2_GetDateTimeSecond(jass_t *j) { return sc2_datetime_component(j, SC2_DATETIME_SECOND); }
static uint32_t sc2_GetDateTimeWeekday(jass_t *j) { return sc2_datetime_component(j, SC2_DATETIME_WEEKDAY); }

#endif
