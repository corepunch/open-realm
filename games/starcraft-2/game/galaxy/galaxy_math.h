/* galaxy_math.h — math natives */
static uint32_t sc2_math_push_fixed(jass_t *j, float value, cstring_t native) {
    if (!isfinite(value) || value < -524288.0f || value >= 524288.0f) {
        char message[96]; snprintf(message, sizeof(message), "%s result is outside Galaxy fixed range", native);
        jass_rterror(j, message); return 0;
    }
    return jass_pushnumber(j, value);
}
static uint32_t sc2_math_push_integer(jass_t *j, double value, cstring_t native) {
    if (!isfinite(value) || value < (double)INT32_MIN || value > (double)INT32_MAX) {
        char message[96]; snprintf(message, sizeof(message), "%s result is outside integer range", native);
        jass_rterror(j, message); return 0;
    }
    return jass_pushinteger(j, (int32_t)value);
}
static uint32_t sc2_AbsI(jass_t *j) {
    int32_t value = jass_checkinteger(j, 1);
    if (value == INT32_MIN) { jass_rterror(j, "AbsI result is outside integer range"); return 0; }
    return jass_pushinteger(j, value < 0 ? -value : value);
}
static uint32_t sc2_Floor(jass_t *j) { return sc2_math_push_fixed(j, floorf(jass_checknumber(j, 1)), "Floor"); }
static uint32_t sc2_Ceiling(jass_t *j) { return sc2_math_push_fixed(j, ceilf(jass_checknumber(j, 1)), "Ceiling"); }
static uint32_t sc2_Trunc(jass_t *j) { return sc2_math_push_fixed(j, truncf(jass_checknumber(j, 1)), "Trunc"); }
static uint32_t sc2_Round(jass_t *j) { return sc2_math_push_fixed(j, roundf(jass_checknumber(j, 1)), "Round"); }
static uint32_t sc2_Pow2(jass_t *j) { return sc2_math_push_fixed(j, exp2f(jass_checknumber(j, 1)), "Pow2"); }
static uint32_t sc2_Log2(jass_t *j) {
    float value = jass_checknumber(j, 1);
    if (value <= 0.0f) { jass_rterror(j, "Log2 requires a positive value"); return 0; }
    return sc2_math_push_fixed(j, log2f(value), "Log2");
}
static uint32_t sc2_FloorI(jass_t *j) { return sc2_math_push_integer(j, floor((double)jass_checknumber(j, 1)), "FloorI"); }
static uint32_t sc2_CeilingI(jass_t *j) { return sc2_math_push_integer(j, ceil((double)jass_checknumber(j, 1)), "CeilingI"); }
static uint32_t sc2_TruncI(jass_t *j) { return sc2_math_push_integer(j, trunc((double)jass_checknumber(j, 1)), "TruncI"); }
static uint32_t sc2_RoundI(jass_t *j) { return sc2_math_push_integer(j, round((double)jass_checknumber(j, 1)), "RoundI"); }
static uint32_t sc2_SquareRootI(jass_t *j) {
    float value = jass_checknumber(j, 1);
    if (value < 0.0f) { jass_rterror(j, "SquareRootI requires a non-negative value"); return 0; }
    return sc2_math_push_integer(j, sqrt((double)value), "SquareRootI");
}
static uint32_t sc2_Pow2I(jass_t *j) { return sc2_math_push_integer(j, exp2((double)jass_checknumber(j, 1)), "Pow2I"); }
static uint32_t sc2_Log2I(jass_t *j) {
    float value = jass_checknumber(j, 1);
    if (value <= 0.0f) { jass_rterror(j, "Log2I requires a positive value"); return 0; }
    return sc2_math_push_integer(j, log2((double)value), "Log2I");
}
static uint32_t sc2_PowI(jass_t *j) {
    return sc2_math_push_integer(j, pow((double)jass_checknumber(j, 1),
                                        (double)jass_checknumber(j, 2)), "PowI");
}
static uint32_t sc2_MaxI(jass_t *j)  { int32_t a = jass_checkinteger(j,1), b = jass_checkinteger(j,2); return jass_pushinteger(j, a > b ? a : b); }
static uint32_t sc2_MinI(jass_t *j)  { int32_t a = jass_checkinteger(j,1), b = jass_checkinteger(j,2); return jass_pushinteger(j, a < b ? a : b); }
static uint32_t sc2_ModI(jass_t *j) {
    int32_t a = jass_checkinteger(j, 1), b = jass_checkinteger(j, 2);
    if (!b) { jass_rterror(j, "ModI divisor is zero"); return 0; }
    return jass_pushinteger(j, a == INT32_MIN && b == -1 ? 0 : a % b);
}
static uint32_t sc2_AbsF(jass_t *j)  { float x = jass_checknumber(j, 1); return jass_pushnumber(j, x < 0 ? -x : x); }
static uint32_t sc2_MaxF(jass_t *j)  { float a = jass_checknumber(j,1), b = jass_checknumber(j,2); return jass_pushnumber(j, a > b ? a : b); }
static uint32_t sc2_MinF(jass_t *j)  { float a = jass_checknumber(j,1), b = jass_checknumber(j,2); return jass_pushnumber(j, a < b ? a : b); }
static uint32_t sc2_ModF(jass_t *j)  { float a = jass_checknumber(j,1), b = jass_checknumber(j,2); if (!b) { jass_rterror(j, "ModF divisor is zero"); return 0; } return jass_pushnumber(j, fmodf(a, b)); }
static uint32_t sc2_Pow(jass_t *j) {
    float value = powf(jass_checknumber(j, 1), jass_checknumber(j, 2));
    return sc2_math_push_fixed(j, value, "Pow");
}
static uint32_t sc2_SquareRoot(jass_t *j) {
    float x = jass_checknumber(j, 1);
    if (x < 0.0f) { jass_rterror(j, "SquareRoot requires a non-negative value"); return 0; }
    return sc2_math_push_fixed(j, sqrtf(x), "SquareRoot");
}
static float const sc2_galaxy_radians_per_degree = (float)(M_PI / 180.0);
static float const sc2_galaxy_degrees_per_radian = (float)(180.0 / M_PI);
static uint32_t sc2_Sin(jass_t *j)   { return jass_pushnumber(j, sinf(jass_checknumber(j,1) * sc2_galaxy_radians_per_degree)); }
static uint32_t sc2_Cos(jass_t *j)   { return jass_pushnumber(j, cosf(jass_checknumber(j,1) * sc2_galaxy_radians_per_degree)); }
static uint32_t sc2_Tan(jass_t *j)   { return jass_pushnumber(j, tanf(jass_checknumber(j,1) * sc2_galaxy_radians_per_degree)); }
static uint32_t sc2_ASin(jass_t *j)  { return jass_pushnumber(j, asinf(jass_checknumber(j,1)) * sc2_galaxy_degrees_per_radian); }
static uint32_t sc2_ACos(jass_t *j)  { return jass_pushnumber(j, acosf(jass_checknumber(j,1)) * sc2_galaxy_degrees_per_radian); }
static uint32_t sc2_ATan(jass_t *j)  { return jass_pushnumber(j, atanf(jass_checknumber(j,1)) * sc2_galaxy_degrees_per_radian); }
static uint32_t sc2_ATan2(jass_t *j) { return jass_pushnumber(j, atan2f(jass_checknumber(j,1), jass_checknumber(j,2)) * sc2_galaxy_degrees_per_radian); }
static uint32_t sc2_RandomFixed(jass_t *j) {
    float lo = jass_checknumber(j, 1), hi = jass_checknumber(j, 2);
    float r = lo + (hi - lo) * ((float)sc2_game_random_u32() / (float)UINT32_MAX);
    return jass_pushnumber(j, r);
}
static uint32_t sc2_RandomInt(jass_t *j) {
    int32_t lo = jass_checkinteger(j, 1), hi = jass_checkinteger(j, 2);
    uint64_t span = hi > lo ? (uint64_t)((int64_t)hi - lo) + 1 : 0;
    int32_t r = span == UINT64_C(0x100000000) ? (int32_t)sc2_game_random_u32() :
                span ? (int32_t)((int64_t)lo + sc2_game_random_range((uint32_t)span)) : lo;
    return jass_pushinteger(j, r);
}
