/* galaxy_game.h — string, text, color, game, AI, and data-table natives */
static uint32_t sc2_StringExternal(jass_t *j)     { cstring_t s = jass_checkstring(j,1); return jass_pushstring(j, s ? s : ""); }

/* Text expressions keep token values per expression ID until map shutdown. GameStrings
 * templates use ~CODE~ tokens; c_textExpressionTokenMain replaces the externalized template. */
#define SC2_TEXT_EXPR_TOKENS 512 // tokens/map; CampaignLib and LibertyLib set a handful per expression
#define SC2_TEXT_EXPR_MAIN "(main)"

typedef struct { string_t id, code, value; } sc2TextToken_t;
static sc2TextToken_t sc2_text_tokens[SC2_TEXT_EXPR_TOKENS];
static uint32_t sc2_text_token_n;

static void sc2_text_expressions_reset(void) {
    for (uint32_t i = 0; i < sc2_text_token_n; i++) {
        free(sc2_text_tokens[i].id); free(sc2_text_tokens[i].code); free(sc2_text_tokens[i].value);
    }
    memset(sc2_text_tokens, 0, sizeof(sc2_text_tokens));
    sc2_text_token_n = 0;
}

static sc2TextToken_t *sc2_text_token(cstring_t id, cstring_t code, size_t code_len) {
    for (uint32_t i = 0; i < sc2_text_token_n; i++)
        if (!strcmp(sc2_text_tokens[i].id, id) && strlen(sc2_text_tokens[i].code) == code_len &&
            !strncmp(sc2_text_tokens[i].code, code, code_len))
            return &sc2_text_tokens[i];
    return NULL;
}

static uint32_t sc2_TextExpressionSetToken(jass_t *j) {
    cstring_t id = jass_checkstring(j, 1), code = jass_checkstring(j, 2), value = jass_checkstring(j, 3);
    if (!id) id = "";
    if (!code) code = "";
    sc2TextToken_t *token = sc2_text_token(id, code, strlen(code));
    if (!token) {
        if (sc2_text_token_n == SC2_TEXT_EXPR_TOKENS) jass_rterror(j, "TextExpressionSetToken: token capacity exhausted");
        token = &sc2_text_tokens[sc2_text_token_n++];
        token->id = strdup(id); token->code = strdup(code);
    }
    free(token->value);
    token->value = strdup(value ? value : "");
    return 0;
}

/* Unset tokens stay literal, so a missing value is visible instead of silently blank. */
static uint32_t sc2_TextExpressionAssemble(jass_t *j) {
    cstring_t id = jass_checkstring(j, 1);
    if (!id) id = "";
    sc2TextToken_t const *main = sc2_text_token(id, SC2_TEXT_EXPR_MAIN, strlen(SC2_TEXT_EXPR_MAIN));
    /* StringExternal does not consult GameStrings yet, so the externalized template is the ID itself. */
    cstring_t src = main ? main->value : id;
    size_t size = strlen(src) + 1;
    for (cstring_t s = src; (s = strchr(s, '~')); ) {
        cstring_t end = strchr(s + 1, '~');
        if (!end) break;
        sc2TextToken_t const *token = sc2_text_token(id, s + 1, (size_t)(end - s - 1));
        if (token) size += strlen(token->value);
        s = end + 1;
    }
    string_t out = jass_alloc((long)size), dst = out;
    if (!out) jass_rterror(j, "TextExpressionAssemble: allocation failed");
    while (*src) {
        cstring_t end = *src == '~' ? strchr(src + 1, '~') : NULL;
        sc2TextToken_t const *token = end ? sc2_text_token(id, src + 1, (size_t)(end - src - 1)) : NULL;
        if (token) {
            size_t len = strlen(token->value);
            memcpy(dst, token->value, len);
            dst += len; src = end + 1;
        } else if (end) {
            /* Match the sizing pass: an unknown token owns both delimiters. */
            size_t len = (size_t)(end - src + 1);
            memcpy(dst, src, len);
            dst += len; src = end + 1;
        } else
            *dst++ = *src++;
    }
    *dst = '\0';
    uint32_t ret = jass_pushstring(j, out);
    jass_free(out);
    return ret;
}
/* Galaxy uses a null result to terminate whitespace-delimited word iteration. */
static uint32_t sc2_StringWord(jass_t *j) {
    cstring_t str = jass_checkstring(j, 1), word;
    int32_t index = jass_checkinteger(j, 2);
    if (!str || index < 1) return jass_pushnull(j);
    while (*str) {
        while (*str && isspace((unsigned char)*str)) str++;
        if (!*str) break;
        word = str;
        while (*str && !isspace((unsigned char)*str)) str++;
        if (!--index) return jass_pushstringlen(j, word, (uint32_t)(str - word));
    }
    return jass_pushnull(j);
}
/* Galaxy text is represented as a VM string; an integer placeholder corrupted objective-name concatenation. */
static uint32_t sc2_IntToText(jass_t *j) {
    char text[32];
    snprintf(text, sizeof(text), "%ld", (long)jass_checkinteger(j, 1));
    return jass_pushstring(j, text);
}
/* Galaxy color components are fixed-point percentages; integer byte reads aborted cinematic fades. */
static uint32_t sc2_color(jass_t *j, uint32_t count) {
    uint32_t packed = count == 3 ? 0xff000000u : 0;
    FOR_LOOP(i, count) {
        float value = jass_checknumber(j, i + 1);
        uint32_t byte = (uint32_t)lroundf(MAX(0.0f, MIN(100.0f, value)) * 255.0f / 100.0f);
        packed |= byte << (i < 3 ? 16 - i * 8 : 24);
    }
    return jass_pushinteger(j, (int32_t)packed);
}
static uint32_t sc2_Color(jass_t *j) { return sc2_color(j, 3); }
static uint32_t sc2_ColorWithAlpha(jass_t *j) { return sc2_color(j, 4); }
static uint32_t sc2_GameSetBackground(jass_t *j)  { (void)j; return jass_pushnull(j); }
static uint32_t sc2_GameSetLighting(jass_t *j)    { (void)j; return jass_pushnull(j); }
static uint32_t sc2_DifficultyEnabled(jass_t *j)  { return jass_pushboolean(j, false); }
static uint32_t sc2_DifficultyName(jass_t *j)     { return jass_pushstring(j, ""); }
static uint32_t sc2_DifficultyNameCampaign(jass_t *j) { return jass_pushstring(j, ""); }
static uint32_t sc2_AITimePause(jass_t *j) {
    sc2_ai_paused = jass_checkboolean(j, 1); return 0;
}
static uint32_t sc2_AITimeIsPaused(jass_t *j) { return jass_pushboolean(j, sc2_ai_paused); }
static uint32_t sc2_AIGetTime(jass_t *j) { return jass_pushnumber(j, (float)sc2_clock_ms[2] / 1000.0f); }
static uint32_t sc2_AIDisableAllScouting(jass_t *j)          { (void)j; return jass_pushnull(j); }
static uint32_t sc2_CampaignMode(jass_t *j)                  { (void)j; return jass_pushnull(j); }
static uint32_t sc2_FixedToInt(jass_t *j)  { return jass_pushinteger(j, (int32_t)jass_checknumber(j, 1)); }
static uint32_t sc2_BoolToInt(jass_t *j) { return jass_pushinteger(j, jass_checkboolean(j, 1) ? 1 : 0); }
static uint32_t sc2_FixedToString(jass_t *j) {
    float value = jass_checknumber(j, 1);
    int32_t precision = jass_checkinteger(j, 2);
    if (!isfinite(value) || value < -524288.0f || value >= 524288.0f) {
        jass_rterror(j, "FixedToString value is not representable as Galaxy fixed");
        return 0;
    }
    if (precision < -1) {
        jass_rterror(j, "FixedToString precision must be -1 or greater");
        return 0;
    }
    int64_t raw = (int64_t)llroundf(value * 4096.0f);
    bool negative = raw < 0;
    uint64_t magnitude = (uint64_t)(negative ? -raw : raw);
    uint64_t whole = magnitude / 4096u;
    uint32_t fraction = (uint32_t)(magnitude % 4096u);
    uint32_t digits = precision < 0 ? 12u : (uint32_t)MIN(precision, 12);
    uint64_t scale = 1;
    for (uint32_t i = 0; i < digits; i++) scale *= 10u;
    uint64_t decimal = digits ? (uint64_t)fraction * scale / 4096u : 0;
    while (digits && decimal % 10u == 0) { decimal /= 10u; digits--; }
    char buf[48];
    if (!digits) {
        snprintf(buf, sizeof(buf), "%s%llu", negative ? "-" : "", (unsigned long long)whole);
    } else {
        uint64_t pad = 1;
        for (uint32_t i = 1; i < digits; i++) pad *= 10u;
        snprintf(buf, sizeof(buf), "%s%llu.%0*llu", negative ? "-" : "",
                 (unsigned long long)whole, (int)digits, (unsigned long long)decimal);
        (void)pad;
    }
    return jass_pushstring(j, buf);
}
static uint32_t sc2_FixedToText(jass_t *j) { return sc2_FixedToString(j); }
static uint32_t sc2_FormatDuration(jass_t *j) {
    int32_t seconds = jass_checkinteger(j, 1);
    bool negative = seconds < 0;
    uint64_t remaining = negative ? (uint64_t)(-(int64_t)seconds) : (uint64_t)seconds;
    uint64_t hours = remaining / 3600u;
    uint32_t minutes = (uint32_t)((remaining / 60u) % 60u);
    uint32_t secs = (uint32_t)(remaining % 60u);
    char buf[48];
    if (hours) snprintf(buf, sizeof(buf), "%s%llu:%02u:%02u", negative ? "-" : "",
                        (unsigned long long)hours, minutes, secs);
    else snprintf(buf, sizeof(buf), "%s%llu:%02u", negative ? "-" : "",
                  (unsigned long long)(remaining / 60u), secs);
    return jass_pushstring(j, buf);
}
/* natives.galaxy declares one integer argument; reading a second boolean aborted campaign credit formatting. */
static uint32_t sc2_FormatNumber(jass_t *j) {
    int32_t v   = jass_checkinteger(j, 1);
    char raw[32], out[48];
    snprintf(raw, sizeof(raw), "%ld", (long)v);
    /* Insert thousands separators. */
    int32_t len = (int32_t)strlen(raw), start = (v < 0) ? 1 : 0;
    int32_t digits = len - start, wr = 0;
    if (start) out[wr++] = '-';
    for (int32_t i = 0; i < digits; i++) {
        if (i > 0 && (digits - i) % 3 == 0) out[wr++] = ',';
        out[wr++] = raw[start + i];
    }
    out[wr] = '\0';
    return jass_pushstring(j, out);
}
enum { SC2_GALAXY_CHEAT_LAST = 24, SC2_GALAXY_CHEAT_CATEGORY_PUBLIC = 0,
       SC2_GALAXY_CHEAT_CATEGORY_DEVELOPMENT = 1 };
static bool sc2_galaxy_cheat_allowed[SC2_GALAXY_CHEAT_LAST + 1];
static bool (*sc2_galaxy_server_cheats_enabled)(void);
void galaxy_set_server_cheat_query(bool (*query)(void)) {
    sc2_galaxy_server_cheats_enabled = query;
}

static void sc2_galaxy_cheats_reset(void) {
    memset(sc2_galaxy_cheat_allowed, 0, sizeof(sc2_galaxy_cheat_allowed));
}
static uint32_t sc2_GameCheatAllow(jass_t *j) {
    int32_t cheat = jass_checkinteger(j, 1);
    bool allow = jass_checkboolean(j, 2);
    if (cheat == -1) {
        for (int32_t i = 0; i <= SC2_GALAXY_CHEAT_LAST; i++) sc2_galaxy_cheat_allowed[i] = allow;
        return 0;
    }
    if (cheat < 0 || cheat > SC2_GALAXY_CHEAT_LAST) {
        jass_rterror(j, "GameCheatAllow: invalid cheat");
        return 0;
    }
    sc2_galaxy_cheat_allowed[cheat] = allow;
    return 0;
}
static uint32_t sc2_GameCheatIsAllowed(jass_t *j) {
    int32_t cheat = jass_checkinteger(j, 1);
    if (cheat == -1) {
        for (int32_t i = 0; i <= SC2_GALAXY_CHEAT_LAST; i++)
            if (sc2_galaxy_cheat_allowed[i]) return jass_pushboolean(j, true);
        return jass_pushboolean(j, false);
    }
    if (cheat < 0 || cheat > SC2_GALAXY_CHEAT_LAST) {
        jass_rterror(j, "GameCheatIsAllowed: invalid cheat");
        return 0;
    }
    return jass_pushboolean(j, sc2_galaxy_cheat_allowed[cheat]);
}
static uint32_t sc2_GameCheatsEnabled(jass_t *j) {
    int32_t category = jass_checkinteger(j, 1);
    if (category != SC2_GALAXY_CHEAT_CATEGORY_PUBLIC &&
        category != SC2_GALAXY_CHEAT_CATEGORY_DEVELOPMENT) {
        jass_rterror(j, "GameCheatsEnabled: invalid category");
        return 0;
    }
    bool enabled = category == SC2_GALAXY_CHEAT_CATEGORY_DEVELOPMENT &&
                   sc2_galaxy_server_cheats_enabled && sc2_galaxy_server_cheats_enabled();
    return jass_pushboolean(j, enabled);
}
static uint32_t sc2_GameIsDebugOptionSet(jass_t *j)          { (void)j; return jass_pushboolean(j, false); }
static uint32_t sc2_GameIsTestMap(jass_t *j)                 { (void)j; return jass_pushboolean(j, false); }
static uint32_t sc2_GameIsTransitionMap(jass_t *j)           { (void)j; return jass_pushboolean(j, false); }
static uint32_t sc2_GameMapIsBlizzard(jass_t *j)             { (void)j; return jass_pushboolean(j, false); }
static uint32_t sc2_GamePauseAllCharges(jass_t *j)           { (void)j; return jass_pushnull(j); }
static uint32_t sc2_IntToFixed(jass_t *j) { return jass_pushnumber(j, (float)jass_checkinteger(j, 1)); }
static uint32_t sc2_IntToString(jass_t *j) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%ld", (long)jass_checkinteger(j, 1));
    return jass_pushstring(j, buf);
}
static uint32_t sc2_StringLength(jass_t *j) {
    cstring_t s = jass_checkstring(j, 1);
    size_t n = s ? strlen(s) : 0;
    if (n > INT32_MAX) { jass_rterror(j, "StringLength result exceeds integer range"); return 0; }
    return jass_pushinteger(j, (int32_t)n);
}
static uint32_t sc2_StringToFixed(jass_t *j) {
    cstring_t s = jass_checkstring(j, 1);
    cstring_t start;
    char *end;
    float value;
    if (!s) { jass_rterror(j, "StringToFixed requires a string"); return 0; }
    start = s;
    while (*start && isspace((unsigned char)*start)) start++;
    value = strtof(start, &end);
    while (*end && isspace((unsigned char)*end)) end++;
    if (end == start || *end || !isfinite(value) || value < -524288.0f || value >= 524288.0f) {
        char message[192];
        snprintf(message, sizeof(message), "StringToFixed input is not a representable fixed value: '%.96s'", s);
        jass_rterror(j, message); return 0;
    }
    return jass_pushnumber(j, value);
}
/* Galaxy uses 1-based, inclusive string indices. */
static uint32_t sc2_StringSub(jass_t *j) {
    cstring_t src = jass_checkstring(j, 1);
    int32_t start = jass_checkinteger(j, 2) - 1;
    int32_t end   = jass_checkinteger(j, 3);
    if (!src) return jass_pushstring(j, "");
    int32_t len = (int32_t)strlen(src);
    if (start < 0) start = 0;
    if (end > len) end = len;
    if (start >= end) return jass_pushstring(j, "");
    return jass_pushstringlen(j, src + start, (uint32_t)(end - start));
}
/* NativeLib passes maxCount before caseSens; reading slot four as bool aborted animation setup. */
static uint32_t sc2_StringReplaceWord(jass_t *j) {
    cstring_t src = jass_checkstring(j, 1), find = jass_checkstring(j, 2), repl = jass_checkstring(j, 3);
    int32_t limit = jass_checkinteger(j, 4);
    bool cs = jass_checkboolean(j, 5);
    if (!src || !find || !*find) return jass_pushstring(j, src ? src : "");
    size_t len = strlen(src), flen = strlen(find), rlen = repl ? strlen(repl) : 0, count = len / flen;
    /* NativeLib uses zero for all replacements; natives.galaxy also defines c_stringReplaceAll as -1. */
    if (limit > 0) count = MIN(count, (size_t)limit);
    size_t size = len + 1 + (rlen > flen ? (rlen - flen) * count : 0);
    string_t out = jass_alloc((long)size), dst = out;
    if (!out) jass_rterror(j, "StringReplaceWord: allocation failed");
    while (*src) {
        bool match = count && !(cs ? strncmp(src, find, flen) : strncasecmp(src, find, flen));
        if (match) {
            if (rlen) memcpy(dst, repl, rlen);
            dst += rlen; src += flen; count--;
        } else
            *dst++ = *src++;
    }
    *dst = '\0';
    uint32_t ret = jass_pushstring(j, out);
    jass_free(out);
    return ret;
}
/* text and string are the same underlying type in Galaxy; just forward the string. */
static uint32_t sc2_StringToText(jass_t *j) {
    cstring_t s = jass_checkstring(j, 1);
    return jass_pushstring(j, s ? s : "");
}
static uint32_t sc2_TextCase(jass_t *j) {
    cstring_t src  = jass_checkstring(j, 1);
    bool upper  = jass_checkboolean(j, 2);
    if (!src) return jass_pushstring(j, "");
    char buf[512]; int32_t i = 0;
    for (; src[i] && i < (int32_t)sizeof(buf) - 1; i++)
        buf[i] = (char)(upper ? toupper((unsigned char)src[i]) : tolower((unsigned char)src[i]));
    buf[i] = '\0';
    return jass_pushstring(j, buf);
}
