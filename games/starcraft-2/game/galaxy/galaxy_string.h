/* Deterministic Galaxy string and color conversions. */
#ifndef SC2_GALAXY_STRING_H
#define SC2_GALAXY_STRING_H

static unsigned char sc2_string_fold(unsigned char c, bool case_sensitive) {
    if (!case_sensitive && c >= 'A' && c <= 'Z') return (unsigned char)(c + ('a' - 'A'));
    return c;
}
static int32_t sc2_string_compare(cstring_t a, cstring_t b, bool case_sensitive) {
    if (!a) a = "";
    if (!b) b = "";
    while (*a && *b) {
        unsigned char ca = sc2_string_fold((unsigned char)*a++, case_sensitive);
        unsigned char cb = sc2_string_fold((unsigned char)*b++, case_sensitive);
        if (ca != cb) return ca < cb ? -1 : 1;
    }
    return *a ? 1 : (*b ? -1 : 0);
}
static uint32_t sc2_StringCase(jass_t *j) {
    cstring_t src = jass_checkstring(j, 1);
    bool upper = jass_checkboolean(j, 2);
    if (!src) return jass_pushstring(j, "");
    size_t len = strlen(src);
    string_t out = jass_alloc((long)len + 1);
    if (!out) { jass_rterror(j, "StringCase allocation failed"); return 0; }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)src[i];
        out[i] = upper && c >= 'a' && c <= 'z' ? (char)(c - ('a' - 'A')) :
                 !upper && c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : (char)c;
    }
    out[len] = '\0';
    uint32_t result = jass_pushstring(j, out);
    jass_free(out);
    return result;
}
static uint32_t sc2_StringEqual(jass_t *j) {
    return jass_pushboolean(j, sc2_string_compare(jass_checkstring(j, 1), jass_checkstring(j, 2), jass_checkboolean(j, 3)) == 0);
}
static uint32_t sc2_StringCompare(jass_t *j) {
    return jass_pushinteger(j, sc2_string_compare(jass_checkstring(j, 1), jass_checkstring(j, 2), jass_checkboolean(j, 3)));
}
static cstring_t sc2_string_find(cstring_t haystack, cstring_t needle, bool case_sensitive) {
    size_t nlen = strlen(needle);
    if (!nlen) return haystack;
    for (cstring_t p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && sc2_string_fold((unsigned char)p[i], case_sensitive) ==
               sc2_string_fold((unsigned char)needle[i], case_sensitive)) i++;
        if (i == nlen) return p;
    }
    return NULL;
}
static bool sc2_string_prefix_equals(cstring_t text, cstring_t prefix, bool case_sensitive) {
    while (*prefix) {
        if (!*text || sc2_string_fold((unsigned char)*text++, case_sensitive) !=
                      sc2_string_fold((unsigned char)*prefix++, case_sensitive)) return false;
    }
    return true;
}
static uint32_t sc2_StringFind(jass_t *j) {
    cstring_t haystack = jass_checkstring(j, 1), needle = jass_checkstring(j, 2);
    if (!haystack) haystack = "";
    if (!needle) needle = "";
    cstring_t found = sc2_string_find(haystack, needle, jass_checkboolean(j, 3));
    if (!found) return jass_pushinteger(j, -1);
    size_t offset = (size_t)(found - haystack);
    if (offset >= INT32_MAX) { jass_rterror(j, "StringFind position exceeds integer range"); return 0; }
    return jass_pushinteger(j, (int32_t)offset + 1);
}
static uint32_t sc2_StringContains(jass_t *j) {
    cstring_t haystack = jass_checkstring(j, 1), needle = jass_checkstring(j, 2);
    int32_t location = jass_checkinteger(j, 3);
    bool case_sensitive = jass_checkboolean(j, 4), found = false;
    if (!haystack) haystack = "";
    if (!needle) needle = "";
    size_t hlen = strlen(haystack), nlen = strlen(needle);
    if (location == 0) found = nlen <= hlen && sc2_string_prefix_equals(haystack, needle, case_sensitive);
    else if (location == 1) {
        if (nlen <= hlen) found = sc2_string_compare(haystack + hlen - nlen, needle, case_sensitive) == 0;
    } else if (location == 2) found = sc2_string_find(haystack, needle, case_sensitive) != NULL;
    else { jass_rterror(j, "StringContains location is invalid"); return 0; }
    return jass_pushboolean(j, found);
}
static uint32_t sc2_StringReplace(jass_t *j) {
    cstring_t src = jass_checkstring(j, 1), replace = jass_checkstring(j, 2);
    int32_t start = jass_checkinteger(j, 3), end = jass_checkinteger(j, 4);
    if (!src) src = "";
    if (!replace) replace = "";
    size_t len = strlen(src), rlen = strlen(replace);
    if (len > INT32_MAX) { jass_rterror(j, "StringReplace input is too large"); return 0; }
    if (start < 1) start = 1;
    if (end > (int32_t)len) end = (int32_t)len;
    if ((size_t)start > len || end < start) return jass_pushstring(j, src);
    size_t removed = (size_t)(end - start + 1);
    size_t outlen = len - removed + rlen;
    if (outlen >= UINT32_MAX) { jass_rterror(j, "StringReplace result is too large"); return 0; }
    string_t out = jass_alloc((long)outlen + 1);
    if (!out) { jass_rterror(j, "StringReplace allocation failed"); return 0; }
    size_t prefix = (size_t)start - 1;
    memcpy(out, src, prefix); memcpy(out + prefix, replace, rlen);
    memcpy(out + prefix + rlen, src + end, len - (size_t)end);
    out[outlen] = '\0';
    uint32_t result = jass_pushstring(j, out);
    jass_free(out);
    return result;
}
static uint32_t sc2_StringToInt(jass_t *j) {
    cstring_t src = jass_checkstring(j, 1), start;
    char *end;
    long value;
    if (!src) { jass_rterror(j, "StringToInt requires a string"); return 0; }
    start = src;
    while (*start && isspace((unsigned char)*start)) start++;
    errno = 0; value = strtol(start, &end, 10);
    while (*end && isspace((unsigned char)*end)) end++;
    if (end == start || *end || errno == ERANGE || value < INT32_MIN || value > INT32_MAX) {
        jass_rterror(j, "StringToInt input is not a representable integer"); return 0;
    }
    return jass_pushinteger(j, (int32_t)value);
}
static uint32_t sc2_Color255FromFixed(jass_t *j) {
    float component = jass_checknumber(j, 1);
    if (!isfinite(component)) { jass_rterror(j, "Color255FromFixed requires a finite component"); return 0; }
    component = MAX(0.0f, MIN(100.0f, component));
    return jass_pushinteger(j, (int32_t)lroundf(component * 255.0f / 100.0f));
}
static uint32_t sc2_ColorGetComponent(jass_t *j) {
    int32_t packed = jass_checkinteger(j, 1), component = jass_checkinteger(j, 2);
    static uint32_t shifts[] = { 16, 8, 0, 24 };
    if (component < 0 || component > 3) { jass_rterror(j, "ColorGetComponent index is invalid"); return 0; }
    uint32_t channel = ((uint32_t)packed >> shifts[component]) & 0xffu;
    return jass_pushnumber(j, (float)channel * 100.0f / 255.0f);
}
#endif
