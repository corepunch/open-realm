/* Player-scoped Galaxy banks. */
#include <sys/stat.h>
#include <limits.h>

#define SC2_BANK_MAX 128
#define SC2_BANK_RECORD_MAX 4096
#define SC2_BANK_MAGIC UINT32_C(0x42414e4b)
#define SC2_BANK_FORMAT_VERSION 1
#define SC2_BANK_SECTION_MARKER 255

enum {
    SC2_BANK_FIXED = 0,
    SC2_BANK_FLAG = 1,
    SC2_BANK_INT = 2,
    SC2_BANK_STRING = 3,
    SC2_BANK_UNIT = 4,
    SC2_BANK_POINT = 5,
    SC2_BANK_TEXT = 6
};

extern bool (*sc2_galaxy_storage_path)(cstring_t, string_t, uint32_t);
typedef struct {
    char section[64];
    char key[64];
    char value[256];
    int type;
} sc2BankValue_t;
typedef struct {
    bool live;
    bool retired;
    bool loaded;
    char name[96];
    int player;
    int count;
    int capacity;
    sc2BankValue_t *values;
} sc2Bank_t;
static sc2Bank_t sc2_banks[SC2_BANK_MAX];
static int32_t sc2_bank_last;

static bool sc2_bank_path(jass_t *j, const char *name, int player, char *out, size_t cap) {
    const char *root = getenv("SC2_BANK_DIR");
    char rel[192];
    size_t n;
    if (!name || !(n = strlen(name)) || n > 80 || player < 0 || player > 31) {
        jass_rterror(j, "Bank: invalid name or player");
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (!isalnum((unsigned char)name[i]) && name[i] != '_' && name[i] != '-') {
            jass_rterror(j, "Bank: name must contain only letters, digits, _ or -");
            return false;
        }
    }
    snprintf(rel, sizeof(rel), "galaxy-bank-p%d-%s", player, name);
    if (root && *root) {
        if (snprintf(out, cap, "%s/%s.bank", root, rel) >= (int)cap) {
            jass_rterror(j, "Bank: path too long");
            return false;
        }
    } else {
        char saved[1024];
        if (!sc2_galaxy_storage_path || !sc2_galaxy_storage_path(rel, saved, sizeof(saved)) ||
            !saved[0] || snprintf(out, cap, "%s", saved) >= (int)cap) {
            jass_rterror(j, "Bank: save path unavailable");
            return false;
        }
    }
    return true;
}

static int sc2_bank_id(jass_t *j, int arg) {
    int id = (int)(uintptr_t)jass_checkhandle(j, arg, "bank");
    if (id < 1 || id > SC2_BANK_MAX || !sc2_banks[id - 1].live) {
        jass_rterror(j, "Bank: invalid bank handle");
        return 0;
    }
    return id;
}

static bool sc2_bank_record_valid(const sc2BankValue_t *v) {
    char *end;
    if (!v->section[0]) return false;
    if (v->type == SC2_BANK_SECTION_MARKER) return !v->key[0] && !v->value[0];
    if (!v->key[0] || v->type < SC2_BANK_FIXED || v->type > SC2_BANK_TEXT) return false;
    switch (v->type) {
    case SC2_BANK_FIXED: {
        double value = strtod(v->value, &end);
        return end != v->value && *end == '\0' && isfinite(value);
    }
    case SC2_BANK_FLAG:
        return !strcmp(v->value, "0") || !strcmp(v->value, "1");
    case SC2_BANK_INT: {
        long value = strtol(v->value, &end, 10);
        return end != v->value && *end == '\0' && value >= INT_MIN && value <= INT_MAX;
    }
    case SC2_BANK_POINT: {
        float x, y, height, facing;
        int used = 0;
        return sscanf(v->value, "%f,%f,%f,%f%n", &x, &y, &height, &facing, &used) == 4 &&
            v->value[used] == '\0' && isfinite(x) && isfinite(y) && isfinite(height) && isfinite(facing);
    }
    case SC2_BANK_STRING:
    case SC2_BANK_UNIT:
    case SC2_BANK_TEXT:
        return true;
    }
    return false;
}

static bool sc2_bank_read(FILE *f, sc2BankValue_t **out, int *out_count, int *out_capacity) {
    uint32_t magic;
    uint16_t version;
    uint32_t count;
    sc2BankValue_t *values = NULL;
    if (fread(&magic, sizeof(magic), 1, f) != 1 || magic != SC2_BANK_MAGIC ||
        fread(&version, sizeof(version), 1, f) != 1 || version != SC2_BANK_FORMAT_VERSION ||
        fread(&count, sizeof(count), 1, f) != 1 || count > SC2_BANK_RECORD_MAX) return false;
    if (count) {
        values = calloc(count, sizeof(*values));
        if (!values) return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        uint8_t section_len, key_len, type;
        uint16_t value_len;
        sc2BankValue_t *v = &values[i];
        if (fread(&section_len, sizeof(section_len), 1, f) != 1 ||
            fread(&key_len, sizeof(key_len), 1, f) != 1 ||
            fread(&type, sizeof(type), 1, f) != 1 ||
            fread(&value_len, sizeof(value_len), 1, f) != 1 ||
            !section_len || section_len >= sizeof(v->section) || key_len >= sizeof(v->key) ||
            value_len >= sizeof(v->value) ||
            (type != SC2_BANK_SECTION_MARKER && !key_len) ||
            (type == SC2_BANK_SECTION_MARKER && (key_len || value_len))) {
            free(values);
            return false;
        }
        if (fread(v->section, 1, section_len, f) != section_len ||
            (key_len && fread(v->key, 1, key_len, f) != key_len) ||
            (value_len && fread(v->value, 1, value_len, f) != value_len) ||
            memchr(v->section, 0, section_len) || memchr(v->key, 0, key_len) ||
            memchr(v->value, 0, value_len)) {
            free(values);
            return false;
        }
        v->type = type;
        if (!sc2_bank_record_valid(v)) { free(values); return false; }
        for (uint32_t k = 0; k < i; k++) {
            if (!strcmp(v->section, values[k].section) && !strcmp(v->key, values[k].key)) {
                free(values);
                return false;
            }
        }
    }
    if (fgetc(f) != EOF || ferror(f)) { free(values); return false; }
    *out = values;
    *out_count = (int)count;
    *out_capacity = (int)count;
    return true;
}

static bool sc2_bank_load_file(jass_t *j, const char *path, sc2BankValue_t **values, int *count, int *capacity, bool missing_ok) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (missing_ok && errno == ENOENT) { *values = NULL; *count = 0; *capacity = 0; return true; }
        jass_rterror(j, "Bank: cannot read bank file");
        return false;
    }
    bool ok = sc2_bank_read(f, values, count, capacity);
    if (fclose(f) != 0) {
        if (ok) {
            free(*values);
            *values = NULL;
            *count = 0;
            *capacity = 0;
        }
        ok = false;
    }
    if (!ok) jass_rterror(j, "Bank: malformed or unsupported bank file");
    return ok;
}

static uint32_t sc2_BankExists(jass_t *j) {
    char path[1024];
    cstring_t name = jass_checkstring(j, 1);
    int player = jass_checkinteger(j, 2);
    if (!sc2_bank_path(j, name, player, path, sizeof(path))) return jass_pushboolean(j, false);
    FILE *f = fopen(path, "rb");
    bool exists = f != NULL;
    if (f) fclose(f);
    return jass_pushboolean(j, exists);
}

static uint32_t sc2_BankLoad(jass_t *j) {
    char path[1024];
    cstring_t name = jass_checkstring(j, 1);
    int player = jass_checkinteger(j, 2), id;
    sc2BankValue_t *values;
    int count, capacity;
    if (!sc2_bank_path(j, name, player, path, sizeof(path)) ||
        !sc2_bank_load_file(j, path, &values, &count, &capacity, true)) return jass_pushnullhandle(j, "bank");
    for (id = 1; id <= SC2_BANK_MAX && (sc2_banks[id - 1].live || sc2_banks[id - 1].retired); id++);
    if (id > SC2_BANK_MAX) {
        free(values);
        jass_rterror(j, "BankLoad: bank handle capacity exhausted");
        return jass_pushnullhandle(j, "bank");
    }
    sc2Bank_t *b = &sc2_banks[id - 1];
    memset(b, 0, sizeof(*b));
    b->live = b->loaded = true;
    b->player = player;
    b->count = count;
    b->capacity = capacity;
    b->values = values;
    strlcpy(b->name, name, sizeof(b->name));
    sc2_bank_last = id;
    return jass_pushlighthandle(j, (handle_t)(uintptr_t)id, "bank");
}

static uint32_t sc2_BankReload(jass_t *j) {
    int id = sc2_bank_id(j, 1);
    char path[1024];
    sc2BankValue_t *values;
    int count, capacity;
    if (!id) return 0;
    sc2Bank_t *b = &sc2_banks[id - 1];
    if (!sc2_bank_path(j, b->name, b->player, path, sizeof(path)) ||
        !sc2_bank_load_file(j, path, &values, &count, &capacity, true)) return 0;
    free(b->values);
    b->values = values;
    b->count = count;
    b->capacity = capacity;
    b->loaded = true;
    return 0;
}

static uint32_t sc2_BankWait(jass_t *j) {
    int id = sc2_bank_id(j, 1);
    if (id && !sc2_banks[id - 1].loaded) jass_rterror(j, "BankWait: bank load did not complete");
    return 0;
}
static uint32_t sc2_BankLastCreated(jass_t *j) {
    int id = sc2_bank_last;
    return jass_pushlighthandle(j, (handle_t)(uintptr_t)(id && sc2_banks[id - 1].live ? id : 0), "bank");
}
static uint32_t sc2_BankName(jass_t *j) {
    int id = sc2_bank_id(j, 1);
    return jass_pushstring(j, id ? sc2_banks[id - 1].name : "");
}
static uint32_t sc2_BankPlayer(jass_t *j) {
    int id = sc2_bank_id(j, 1);
    return jass_pushinteger(j, id ? sc2_banks[id - 1].player : -1);
}

static uint32_t sc2_BankSave(jass_t *j) {
    int id = sc2_bank_id(j, 1);
    char path[1024], tmp[1100];
    FILE *f;
    bool ok;
    uint32_t magic = SC2_BANK_MAGIC;
    uint16_t version = SC2_BANK_FORMAT_VERSION;
    if (!id) return 0;
    sc2Bank_t *b = &sc2_banks[id - 1];
    if (!sc2_bank_path(j, b->name, b->player, path, sizeof(path)) ||
        snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) return 0;
    f = fopen(tmp, "wb");
    if (!f) { jass_rterror(j, "BankSave: cannot create bank file"); return 0; }
    uint32_t count = (uint32_t)b->count;
    ok = fwrite(&magic, sizeof(magic), 1, f) == 1 && fwrite(&version, sizeof(version), 1, f) == 1 &&
        fwrite(&count, sizeof(count), 1, f) == 1;
    for (int i = 0; ok && i < b->count; i++) {
        sc2BankValue_t *v = &b->values[i];
        uint8_t section_len = (uint8_t)strlen(v->section);
        uint8_t key_len = (uint8_t)strlen(v->key);
        uint8_t type = (uint8_t)v->type;
        uint16_t value_len = (uint16_t)strlen(v->value);
        ok = sc2_bank_record_valid(v) && fwrite(&section_len, sizeof(section_len), 1, f) == 1 &&
            fwrite(&key_len, sizeof(key_len), 1, f) == 1 && fwrite(&type, sizeof(type), 1, f) == 1 &&
            fwrite(&value_len, sizeof(value_len), 1, f) == 1 &&
            fwrite(v->section, 1, section_len, f) == section_len &&
            (!key_len || fwrite(v->key, 1, key_len, f) == key_len) &&
            (!value_len || fwrite(v->value, 1, value_len, f) == value_len);
    }
    if (fflush(f) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    if (!ok || rename(tmp, path) != 0) { remove(tmp); jass_rterror(j, "BankSave: write/replace failed"); }
    return 0;
}

static uint32_t sc2_BankRemove(jass_t *j) {
    int id = sc2_bank_id(j, 1);
    char path[1024];
    if (!id) return 0;
    sc2Bank_t *b = &sc2_banks[id - 1];
    if (sc2_bank_path(j, b->name, b->player, path, sizeof(path)) && remove(path) != 0 && errno != ENOENT)
        jass_rterror(j, "BankRemove: cannot remove bank file");
    free(b->values);
    memset(b, 0, sizeof(*b));
    b->retired = true;
    if (sc2_bank_last == id) sc2_bank_last = 0;
    return 0;
}

static bool sc2_bank_reserve(jass_t *j, sc2Bank_t *b, int needed) {
    if (needed <= b->capacity) return true;
    int capacity = b->capacity ? b->capacity : 8;
    while (capacity < needed) {
        if (capacity > SC2_BANK_RECORD_MAX / 2) { capacity = SC2_BANK_RECORD_MAX; break; }
        capacity *= 2;
    }
    sc2BankValue_t *values = realloc(b->values, (size_t)capacity * sizeof(*values));
    if (!values) { jass_rterror(j, "Bank: allocation failed"); return false; }
    b->values = values;
    b->capacity = capacity;
    return true;
}

static sc2BankValue_t *sc2_bank_value(jass_t *j, int id, cstring_t section, cstring_t key, int type, bool create) {
    if (!section || !key || !*section || !*key || strlen(section) >= 64 || strlen(key) >= 64) {
        jass_rterror(j, "Bank: invalid section or key");
        return NULL;
    }
    sc2Bank_t *b = &sc2_banks[id - 1];
    for (int i = 0; i < b->count; i++) {
        sc2BankValue_t *v = &b->values[i];
        if (v->type != SC2_BANK_SECTION_MARKER && !strcmp(v->section, section) && !strcmp(v->key, key)) {
            if (v->type != type) jass_rterror(j, "Bank: value type mismatch");
            return v->type == type ? v : NULL;
        }
    }
    if (!create) return NULL;
    if (b->count >= SC2_BANK_RECORD_MAX) { jass_rterror(j, "Bank: record capacity exhausted"); return NULL; }
    if (!sc2_bank_reserve(j, b, b->count + 1)) return NULL;
    sc2BankValue_t *v = &b->values[b->count++];
    memset(v, 0, sizeof(*v));
    strlcpy(v->section, section, sizeof(v->section));
    strlcpy(v->key, key, sizeof(v->key));
    v->type = type;
    return v;
}

static uint32_t sc2_BankValueSetFromInt(jass_t *j) {
    int id = sc2_bank_id(j, 1);
    if (id) { sc2BankValue_t *v = sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_INT, true); if (v) snprintf(v->value, sizeof(v->value), "%d", jass_checkinteger(j, 4)); }
    return 0;
}
static uint32_t sc2_BankValueGetAsInt(jass_t *j) {
    int id = sc2_bank_id(j, 1); sc2BankValue_t *v = id ? sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_INT, false) : NULL;
    return jass_pushinteger(j, v ? atoi(v->value) : 0);
}
static uint32_t sc2_BankValueSetFromFlag(jass_t *j) {
    int id = sc2_bank_id(j, 1); if (id) { sc2BankValue_t *v = sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_FLAG, true); if (v) strlcpy(v->value, jass_checkboolean(j, 4) ? "1" : "0", sizeof(v->value)); } return 0;
}
static uint32_t sc2_BankValueGetAsFlag(jass_t *j) {
    int id = sc2_bank_id(j, 1); sc2BankValue_t *v = id ? sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_FLAG, false) : NULL;
    return jass_pushboolean(j, v && v->value[0] == '1');
}
static uint32_t sc2_BankValueSetFromString(jass_t *j) {
    int id = sc2_bank_id(j, 1); cstring_t value = jass_checkstring(j, 4);
    if (id) { if (!value || strlen(value) >= sizeof(((sc2BankValue_t *)0)->value)) jass_rterror(j, "Bank: invalid string value"); else { sc2BankValue_t *v = sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_STRING, true); if (v) strlcpy(v->value, value, sizeof(v->value)); } }
    return 0;
}
static uint32_t sc2_BankValueGetAsString(jass_t *j) {
    int id = sc2_bank_id(j, 1); sc2BankValue_t *v = id ? sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_STRING, false) : NULL;
    return jass_pushstring(j, v ? v->value : "");
}
static uint32_t sc2_BankValueSetFromText(jass_t *j) {
    int id = sc2_bank_id(j, 1); cstring_t value = jass_checkstring(j, 4);
    if (id && value && strlen(value) < sizeof(((sc2BankValue_t *)0)->value)) { sc2BankValue_t *v = sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_TEXT, true); if (v) strlcpy(v->value, value, sizeof(v->value)); }
    else if (id) jass_rterror(j, "Bank: invalid text value");
    return 0;
}
static uint32_t sc2_BankValueGetAsText(jass_t *j) {
    int id = sc2_bank_id(j, 1); sc2BankValue_t *v = id ? sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_TEXT, false) : NULL;
    return jass_pushstring(j, v ? v->value : "");
}
static uint32_t sc2_BankValueSetFromFixed(jass_t *j) {
    int id = sc2_bank_id(j, 1); if (id) { sc2BankValue_t *v = sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_FIXED, true); if (v) snprintf(v->value, sizeof(v->value), "%.9g", (double)jass_checknumber(j, 4)); } return 0;
}
static uint32_t sc2_BankValueGetAsFixed(jass_t *j) {
    int id = sc2_bank_id(j, 1); sc2BankValue_t *v = id ? sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_FIXED, false) : NULL;
    return jass_pushnumber(j, v ? (float)atof(v->value) : 0.0f);
}

static uint32_t sc2_BankValueSetFromPoint(jass_t *j) {
    int id = sc2_bank_id(j, 1);
    if (!id) return 0;
    sc2GPoint_t *point = sc2_point(j, 4);
    if (!point) return 0;
    sc2BankValue_t *v = sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_POINT, true);
    if (v) snprintf(v->value, sizeof(v->value), "%.9g,%.9g,%.9g,%.9g", point->x, point->y, point->height, point->facing);
    return 0;
}
static uint32_t sc2_BankValueGetAsPoint(jass_t *j) {
    int id = sc2_bank_id(j, 1);
    sc2BankValue_t *v = id ? sc2_bank_value(j, id, jass_checkstring(j, 2), jass_checkstring(j, 3), SC2_BANK_POINT, false) : NULL;
    float x, y, height, facing;
    if (!v || sscanf(v->value, "%f,%f,%f,%f", &x, &y, &height, &facing) != 4) return jass_pushnullhandle(j, "point");
    return sc2_point_result(j, (sc2GPoint_t){ x, y, height, facing });
}

static bool sc2_bank_add_marker(jass_t *j, int id, cstring_t section) {
    if (!section || !*section || strlen(section) >= 64) { jass_rterror(j, "Bank: invalid section"); return false; }
    sc2Bank_t *b = &sc2_banks[id - 1];
    for (int i = 0; i < b->count; i++) if (b->values[i].type == SC2_BANK_SECTION_MARKER && !strcmp(b->values[i].section, section)) return true;
    if (b->count >= SC2_BANK_RECORD_MAX) { jass_rterror(j, "Bank: record capacity exhausted"); return false; }
    if (!sc2_bank_reserve(j, b, b->count + 1)) return false;
    sc2BankValue_t *v = &b->values[b->count++]; memset(v, 0, sizeof(*v));
    strlcpy(v->section, section, sizeof(v->section)); v->type = SC2_BANK_SECTION_MARKER;
    return true;
}
static uint32_t sc2_BankSectionCreate(jass_t *j) {
    int id = sc2_bank_id(j, 1);
    if (id) sc2_bank_add_marker(j, id, jass_checkstring(j, 2));
    return 0;
}
static uint32_t sc2_BankSectionExists(jass_t *j) {
    int id = sc2_bank_id(j, 1); cstring_t section = jass_checkstring(j, 2); bool found = false;
    if (id && section) for (int i = 0; i < sc2_banks[id - 1].count; i++) if (!strcmp(sc2_banks[id - 1].values[i].section, section)) found = true;
    return jass_pushboolean(j, found);
}
static uint32_t sc2_BankSectionCount(jass_t *j) {
    int id = sc2_bank_id(j, 1), count = 0;
    if (id) {
        sc2Bank_t *b = &sc2_banks[id - 1];
        for (int i = 0; i < b->count; i++) {
            bool seen = false;
            for (int k = 0; k < i; k++) if (!strcmp(b->values[i].section, b->values[k].section)) seen = true;
            if (!seen) count++;
        }
    }
    return jass_pushinteger(j, count);
}
static uint32_t sc2_BankSectionName(jass_t *j) {
    int id = sc2_bank_id(j, 1), index = jass_checkinteger(j, 2);
    if (id && index >= 0) {
        sc2Bank_t *b = &sc2_banks[id - 1];
        int ordinal = 0;
        for (int i = 0; i < b->count; i++) {
            bool first = true;
            for (int k = 0; k < i; k++) if (!strcmp(b->values[i].section, b->values[k].section)) first = false;
            if (first && ordinal++ == index) return jass_pushstring(j, b->values[i].section);
        }
    }
    return jass_pushstring(j, "");
}
static uint32_t sc2_BankKeyCount(jass_t *j) {
    int id = sc2_bank_id(j, 1), count = 0; cstring_t section = jass_checkstring(j, 2);
    if (id && section) for (int i = 0; i < sc2_banks[id - 1].count; i++) if (sc2_banks[id - 1].values[i].type != SC2_BANK_SECTION_MARKER && !strcmp(sc2_banks[id - 1].values[i].section, section)) count++;
    return jass_pushinteger(j, count);
}
static uint32_t sc2_BankKeyName(jass_t *j) {
    int id = sc2_bank_id(j, 1), index = jass_checkinteger(j, 3), ordinal = 0;
    cstring_t section = jass_checkstring(j, 2);
    if (id && section && index >= 0) {
        sc2Bank_t *b = &sc2_banks[id - 1];
        for (int i = 0; i < b->count; i++) {
            sc2BankValue_t *v = &b->values[i];
            if (v->type != SC2_BANK_SECTION_MARKER && !strcmp(v->section, section) && ordinal++ == index) return jass_pushstring(j, v->key);
        }
    }
    return jass_pushstring(j, "");
}
static uint32_t sc2_BankSectionRemove(jass_t *j) {
    int id = sc2_bank_id(j, 1); cstring_t section = jass_checkstring(j, 2); if (!id || !section) return 0;
    sc2Bank_t *b = &sc2_banks[id - 1];
    for (int i = 0; i < b->count;) { if (!strcmp(b->values[i].section, section)) { memmove(&b->values[i], &b->values[i + 1], (size_t)(b->count - i - 1) * sizeof(*b->values)); b->count--; } else i++; }
    return 0;
}
static uint32_t sc2_BankKeyExists(jass_t *j) {
    int id = sc2_bank_id(j, 1); cstring_t s = jass_checkstring(j, 2), k = jass_checkstring(j, 3); bool found = false;
    if (id && s && k) for (int i = 0; i < sc2_banks[id - 1].count; i++) { sc2BankValue_t *v = &sc2_banks[id - 1].values[i]; if (v->type != SC2_BANK_SECTION_MARKER && !strcmp(v->section, s) && !strcmp(v->key, k)) found = true; }
    return jass_pushboolean(j, found);
}
static uint32_t sc2_BankValueIsType(jass_t *j) {
    int id = sc2_bank_id(j, 1), type = jass_checkinteger(j, 4);
    cstring_t section = jass_checkstring(j, 2), key = jass_checkstring(j, 3);
    bool found = false;
    if (id && section && key) {
        sc2Bank_t *b = &sc2_banks[id - 1];
        for (int i = 0; i < b->count; i++) {
            sc2BankValue_t *v = &b->values[i];
            if (v->type != SC2_BANK_SECTION_MARKER && v->type == type &&
                !strcmp(v->section, section) && !strcmp(v->key, key)) found = true;
        }
    }
    return jass_pushboolean(j, found);
}
static uint32_t sc2_BankKeyRemove(jass_t *j) {
    int id = sc2_bank_id(j, 1); cstring_t s = jass_checkstring(j, 2), k = jass_checkstring(j, 3); if (!id || !s || !k) return 0;
    sc2Bank_t *b = &sc2_banks[id - 1];
    for (int i = 0; i < b->count; i++) if (b->values[i].type != SC2_BANK_SECTION_MARKER && !strcmp(b->values[i].section, s) && !strcmp(b->values[i].key, k)) { memmove(&b->values[i], &b->values[i + 1], (size_t)(b->count - i - 1) * sizeof(*b->values)); b->count--; break; }
    return 0;
}
static void sc2_banks_reset(void) {
    for (int i = 0; i < SC2_BANK_MAX; i++) {
        free(sc2_banks[i].values);
        memset(&sc2_banks[i], 0, sizeof(sc2_banks[i]));
    }
    sc2_bank_last = 0;
}
