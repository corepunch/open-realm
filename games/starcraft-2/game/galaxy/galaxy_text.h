/* Galaxy text formatting and text-tag state. */
#ifndef SC2_GALAXY_TEXT_H
#define SC2_GALAXY_TEXT_H

#include <limits.h>

static bool sc2_text_prefix_equal(cstring_t text, cstring_t word, size_t length, bool case_sensitive) {
    for (size_t i = 0; i < length; i++) {
        if (!text[i] || sc2_string_fold((uint8_t)text[i], case_sensitive) !=
                        sc2_string_fold((uint8_t)word[i], case_sensitive)) return false;
    }
    return true;
}

static uint32_t sc2_TextReplaceWord(jass_t *j) {
    cstring_t src = jass_checkstring(j, 1), word = jass_checkstring(j, 2);
    cstring_t replacement = jass_checkstring(j, 3);
    int32_t max_count = jass_checkinteger(j, 4);
    bool case_sensitive = jass_checkboolean(j, 5);
    if (!src) src = "";
    if (!word) word = "";
    if (!replacement) replacement = "";
    if (!*word) { jass_rterror(j, "TextReplaceWord requires a nonempty word"); return 0; }
    if (max_count < -1) { jass_rterror(j, "TextReplaceWord maxCount must be -1 or nonnegative"); return 0; }
    size_t slen = strlen(src), wlen = strlen(word), rlen = strlen(replacement), count = 0;
    for (cstring_t p = src; *p; ) {
        if ((max_count < 0 || count < (size_t)max_count) &&
            sc2_text_prefix_equal(p, word, wlen, case_sensitive)) {
            count++;
            p += wlen;
        } else p++;
    }
    if (count && rlen > wlen && count > (SIZE_MAX - slen - 1) / (rlen - wlen)) {
        jass_rterror(j, "TextReplaceWord result is too large"); return 0;
    }
    size_t capacity = slen + count * (rlen > wlen ? rlen - wlen : 0) + 1;
    string_t out = jass_alloc((long)capacity);
    if (!out) { jass_rterror(j, "TextReplaceWord allocation failed"); return 0; }
    cstring_t p = src; char *dst = out; count = 0;
    while (*p) {
        bool match = (max_count < 0 || count < (size_t)max_count) &&
                     strlen(p) >= wlen &&
                     sc2_text_prefix_equal(p, word, wlen, case_sensitive);
        if (match) {
            memcpy(dst, replacement, rlen); dst += rlen; p += wlen; count++;
        } else *dst++ = *p++;
    }
    *dst = '\0';
    uint32_t result = jass_pushstring(j, out);
    jass_free(out);
    return result;
}

static uint32_t sc2_TextWithColor(jass_t *j) {
    cstring_t text = jass_checkstring(j, 1);
    uint32_t color = (uint32_t)jass_checkinteger(j, 2);
    if (!text) text = "";
    size_t len = strlen(text);
    if (len > SIZE_MAX - 32) { jass_rterror(j, "TextWithColor input is too large"); return 0; }
    size_t cap = len + 32;
    string_t out = jass_alloc((long)cap);
    if (!out) { jass_rterror(j, "TextWithColor allocation failed"); return 0; }
    snprintf(out, cap, "<c val=\"%02X%02X%02X\">%s</c>",
             (color >> 16) & 255, (color >> 8) & 255, color & 255, text);
    uint32_t result = jass_pushstring(j, out);
    jass_free(out);
    return result;
}

static bool sc2_text_time_value(cstring_t token, uint64_t seconds, char *out, size_t cap) {
    uint64_t minutes = seconds / 60, hours = seconds / 3600;
    uint32_t sec_part = (uint32_t)(seconds % 60), min_part = (uint32_t)((seconds / 60) % 60);
    if (!strcmp(token, "hour")) snprintf(out, cap, "%llu", (unsigned long long)(hours % 24));
    else if (!strcmp(token, "hour2")) snprintf(out, cap, "%02llu", (unsigned long long)(hours % 24));
    else if (!strcmp(token, "hourtotal")) snprintf(out, cap, "%llu", (unsigned long long)hours);
    else if (!strcmp(token, "hourtotaln")) snprintf(out, cap, "%llu", (unsigned long long)((seconds + 1800) / 3600));
    else if (!strcmp(token, "hourtotalu")) snprintf(out, cap, "%llu", (unsigned long long)((seconds + 3599) / 3600));
    else if (!strcmp(token, "min")) snprintf(out, cap, "%u", min_part);
    else if (!strcmp(token, "min2")) snprintf(out, cap, "%02u", min_part);
    else if (!strcmp(token, "mintotal")) snprintf(out, cap, "%llu", (unsigned long long)minutes);
    else if (!strcmp(token, "mintotaln")) snprintf(out, cap, "%llu", (unsigned long long)((seconds + 30) / 60));
    else if (!strcmp(token, "mintotalu")) snprintf(out, cap, "%llu", (unsigned long long)((seconds + 59) / 60));
    else if (!strcmp(token, "sec")) snprintf(out, cap, "%u", sec_part);
    else if (!strcmp(token, "sec2")) snprintf(out, cap, "%02u", sec_part);
    else if (!strcmp(token, "sectotal")) snprintf(out, cap, "%llu", (unsigned long long)seconds);
    else if (!strcmp(token, "short")) {
        if (hours) snprintf(out, cap, "%lluh", (unsigned long long)hours);
        else if (minutes) snprintf(out, cap, "%llum", (unsigned long long)minutes);
        else snprintf(out, cap, "%llus", (unsigned long long)seconds);
    } else return false;
    return true;
}

static uint32_t sc2_TextTimeFormat(jass_t *j) {
    cstring_t format = jass_checkstring(j, 1);
    int32_t input = jass_checkinteger(j, 2);
    if (!format) format = "";
    bool negative = input < 0;
    uint64_t seconds = (uint64_t)(negative ? -(int64_t)input : input);
    size_t len = strlen(format);
    if (len > (SIZE_MAX - 2) / 24 || len > ((size_t)LONG_MAX - 2) / 24) {
        jass_rterror(j, "TextTimeFormat format is too large"); return 0;
    }
    size_t cap = len * 24 + 2;
    string_t out = jass_alloc((long)cap);
    if (!out) { jass_rterror(j, "TextTimeFormat allocation failed"); return 0; }
    char *dst = out;
    if (negative) *dst++ = '-';
    for (cstring_t p = format; *p; ) {
        if (*p == '<') {
            cstring_t end = strstr(p, "/>");
            if (end) {
                size_t token_len = (size_t)(end - p - 1);
                if (token_len < 32) {
                    char token[32], value[48];
                    memcpy(token, p + 1, token_len); token[token_len] = '\0';
                    if (sc2_text_time_value(token, seconds, value, sizeof(value))) {
                        size_t n = strlen(value); memcpy(dst, value, n); dst += n; p = end + 2; continue;
                    }
                }
            }
        }
        *dst++ = *p++;
    }
    *dst = '\0';
    uint32_t result = jass_pushstring(j, out);
    jass_free(out);
    return result;
}

#endif
