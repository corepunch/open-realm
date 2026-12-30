/* UserData natives backed by the merged CUser catalog owned by sc2_map. */

#include "games/starcraft-2/common/sc2_presentation.h"
#include "games/starcraft-2/common/sc2_userdata.h"

static cstring_t sc2_ud_arg(jass_t *j, int index) {
    return jass_checkstring(j, index);
}

static bool sc2_ud_has_type_api(jass_t *j) {
    if (sc2_galaxy_userdata.field_type) return true;
    jass_rterror(j, "UserData catalog is unavailable");
    return false;
}

static bool sc2_ud_instance_is_present(cstring_t type, cstring_t wanted) {
    if (!sc2_galaxy_userdata.instance_count || !sc2_galaxy_userdata.instance || !wanted) return false;
    uint32_t count = sc2_galaxy_userdata.instance_count(type);
    for (uint32_t i = 0; i < count; i++) {
        cstring_t instance = sc2_galaxy_userdata.instance(type, i);
        if (instance && !strcmp(instance, wanted)) return true;
    }
    return false;
}

static int32_t sc2_ud_field_type(jass_t *j, cstring_t type, cstring_t field) {
    return sc2_ud_has_type_api(j) ? sc2_galaxy_userdata.field_type(type, field) : -1;
}

static bool sc2_ud_get(jass_t *j, string_t out, size_t capacity, int32_t expected_type) {
    cstring_t type = sc2_ud_arg(j, 1);
    cstring_t instance = sc2_ud_arg(j, 2);
    cstring_t field = sc2_ud_arg(j, 3);
    int32_t one_based_index = jass_checkinteger(j, 4);
    int32_t type_id = sc2_ud_field_type(j, type, field);

    if (type_id < 0 || !sc2_galaxy_userdata.get) {
        if (type_id >= 0) jass_rterror(j, "UserData catalog is unavailable");
        return false;
    }
    if (type_id != expected_type) {
        jass_rterror(j, "UserData getter type does not match catalog field");
        return false;
    }
    if (one_based_index < 1 ||
        !sc2_galaxy_userdata.get(type, instance, field,
                                 (uint32_t)(one_based_index - 1), out,
                                 (uint32_t)capacity)) {
        cstring_t expected_name = expected_type == SC2_USERDATA_ABILCMD ? "abilcmd" :
            expected_type == SC2_USERDATA_ACTOR ? "actor" :
            expected_type == SC2_USERDATA_COLOR ? "color" :
            expected_type == SC2_USERDATA_COMPARE ? "compare" :
            expected_type == SC2_USERDATA_FIXED ? "fixed" :
            expected_type == SC2_USERDATA_GAMELINK ? "gamelink" :
            expected_type == SC2_USERDATA_IMAGE ? "image" :
            expected_type == SC2_USERDATA_INT ? "int" :
            expected_type == SC2_USERDATA_MODEL ? "model" :
            expected_type == SC2_USERDATA_MOVIE ? "movie" :
            expected_type == SC2_USERDATA_SOUND ? "sound" :
            expected_type == SC2_USERDATA_STRING ? "string" :
            expected_type == SC2_USERDATA_TEXT ? "text" :
            expected_type == SC2_USERDATA_UNIT ? "unit" :
            expected_type == SC2_USERDATA_UPGRADE ? "upgrade" :
            expected_type == SC2_USERDATA_USER ? "user" : "unknown";
        fprintf(stderr, "SC2 UserData missing value: %s/%s.%s[%d] (expected %s)\n",
                type ? type : "", instance ? instance : "", field ? field : "",
                one_based_index, expected_name);
        jass_rterror(j, "UserData field value is absent");
        return false;
    }
    return true;
}

static uint32_t sc2_ud_string(jass_t *j, int32_t type) {
    char value[4096];
    if (!sc2_ud_get(j, value, sizeof(value), type)) return jass_pushstring(j, "");
    if (!value[0] && (type == SC2_USERDATA_ACTOR || type == SC2_USERDATA_GAMELINK ||
        type == SC2_USERDATA_MODEL || type == SC2_USERDATA_MOVIE || type == SC2_USERDATA_SOUND ||
        type == SC2_USERDATA_UNIT || type == SC2_USERDATA_UPGRADE)) return jass_pushnull(j);
    return jass_pushstring(j, value);
}

static uint32_t sc2_UserDataInstanceCount(jass_t *j) {
    if (!sc2_galaxy_userdata.instance_count) {
        jass_rterror(j, "UserData catalog is unavailable");
        return jass_pushinteger(j, 0);
    }
    return jass_pushinteger(j, (int32_t)sc2_galaxy_userdata.instance_count(sc2_ud_arg(j, 1)));
}

static uint32_t sc2_UserDataInstance(jass_t *j) {
    int32_t one_based_index = jass_checkinteger(j, 2);
    if (!sc2_galaxy_userdata.instance) {
        jass_rterror(j, "UserData catalog is unavailable");
        return jass_pushstring(j, "");
    }
    cstring_t value = one_based_index > 0
        ? sc2_galaxy_userdata.instance(sc2_ud_arg(j, 1), (uint32_t)(one_based_index - 1))
        : NULL;
    return jass_pushstring(j, value ? value : "");
}

static uint32_t sc2_UserDataFieldCount(jass_t *j) {
    if (!sc2_galaxy_userdata.field_count) {
        jass_rterror(j, "UserData catalog is unavailable");
        return jass_pushinteger(j, 0);
    }
    return jass_pushinteger(j, (int32_t)sc2_galaxy_userdata.field_count(sc2_ud_arg(j, 1)));
}

static uint32_t sc2_UserDataField(jass_t *j) {
    int32_t one_based_index = jass_checkinteger(j, 2);
    if (!sc2_galaxy_userdata.field) {
        jass_rterror(j, "UserData catalog is unavailable");
        return jass_pushstring(j, "");
    }
    cstring_t value = one_based_index > 0
        ? sc2_galaxy_userdata.field(sc2_ud_arg(j, 1), (uint32_t)(one_based_index - 1))
        : NULL;
    return jass_pushstring(j, value ? value : "");
}

static uint32_t sc2_UserDataFieldType(jass_t *j) {
    return jass_pushinteger(j, sc2_ud_field_type(j, sc2_ud_arg(j, 1), sc2_ud_arg(j, 2)));
}

static uint32_t sc2_UserDataFieldValueCount(jass_t *j) {
    if (!sc2_galaxy_userdata.field_value_count) {
        jass_rterror(j, "UserData catalog is unavailable");
        return jass_pushinteger(j, 0);
    }
    return jass_pushinteger(j, (int32_t)sc2_galaxy_userdata.field_value_count(
        sc2_ud_arg(j, 1), sc2_ud_arg(j, 2)));
}

static uint32_t sc2_UserDataFieldIsModifiable(jass_t *j) {
    if (!sc2_galaxy_userdata.modifiable) {
        jass_rterror(j, "UserData catalog is unavailable");
        return jass_pushboolean(j, false);
    }
    return jass_pushboolean(j, sc2_galaxy_userdata.modifiable(
        sc2_ud_arg(j, 1), sc2_ud_arg(j, 2)));
}

static uint32_t sc2_UserDataGetInt(jass_t *j) {
    char value[256];
    if (!sc2_ud_get(j, value, sizeof(value), SC2_USERDATA_INT)) return jass_pushinteger(j, 0);
    return jass_pushinteger(j, (int32_t)strtol(value, NULL, 0));
}

static uint32_t sc2_UserDataGetFixed(jass_t *j) {
    char value[256];
    if (!sc2_ud_get(j, value, sizeof(value), SC2_USERDATA_FIXED)) return jass_pushnumber(j, 0);
    return jass_pushnumber(j, strtof(value, NULL));
}

#define SC2_UD_GET(name, kind) \
    static uint32_t sc2_UserDataGet##name(jass_t *j) { return sc2_ud_string(j, SC2_USERDATA_##kind); }
SC2_UD_GET(String, STRING)
SC2_UD_GET(Text, TEXT)
SC2_UD_GET(GameLink, GAMELINK)
SC2_UD_GET(Actor, ACTOR)
SC2_UD_GET(Model, MODEL)
SC2_UD_GET(Movie, MOVIE)
SC2_UD_GET(Sound, SOUND)
SC2_UD_GET(Unit, UNIT)
SC2_UD_GET(Upgrade, UPGRADE)

static void sc2_ud_image_part(cstring_t encoded, uint32_t part, string_t out, size_t capacity) {
    cstring_t start = encoded ? encoded : "";
    for (uint32_t i = 0; i < part; i++) {
        cstring_t separator = strchr(start, '|');
        if (!separator) { out[0] = '\0'; return; }
        start = separator + 1;
    }
    cstring_t end = strchr(start, '|');
    size_t length = end ? (size_t)(end - start) : strlen(start);
    if (length >= capacity) length = capacity - 1;
    memcpy(out, start, length);
    out[length] = '\0';
}

static uint32_t sc2_UserDataGetImagePath(jass_t *j) {
    char value[4096], part[4096];
    if (!sc2_ud_get(j, value, sizeof(value), SC2_USERDATA_IMAGE)) return jass_pushstring(j, "");
    sc2_ud_image_part(value, 0, part, sizeof(part));
    return jass_pushstring(j, part);
}

static uint32_t sc2_UserDataGetImageEdge(jass_t *j) {
    char value[4096], edge[32];
    if (!sc2_ud_get(j, value, sizeof(value), SC2_USERDATA_IMAGE)) return jass_pushinteger(j, 0);
    sc2_ud_image_part(value, 1, edge, sizeof(edge));
    if (!strcmp(edge, "Top")) return jass_pushinteger(j, 0);
    if (!strcmp(edge, "Left")) return jass_pushinteger(j, 1);
    if (!strcmp(edge, "Bottom")) return jass_pushinteger(j, 2);
    if (!strcmp(edge, "Right")) return jass_pushinteger(j, 3);
    jass_rterror(j, "UserData image edge is malformed");
    return jass_pushinteger(j, 0);
}

static uint32_t sc2_UserDataGetImageAttachPoint(jass_t *j) {
    char value[4096], attach[4096];
    if (!sc2_ud_get(j, value, sizeof(value), SC2_USERDATA_IMAGE)) return jass_pushstring(j, "");
    sc2_ud_image_part(value, 2, attach, sizeof(attach));
    return jass_pushstring(j, attach);
}

static uint32_t sc2_UserDataGetColor(jass_t *j) {
    char value[256];
    unsigned alpha = 0, red = 0, green = 0, blue = 0;
    if (!sc2_ud_get(j, value, sizeof(value), SC2_USERDATA_COLOR)) return jass_pushinteger(j, 0);
    if (sscanf(value, "%u,%u,%u,%u", &alpha, &red, &green, &blue) != 4 ||
        alpha > 255 || red > 255 || green > 255 || blue > 255) {
        jass_rterror(j, "UserData color catalog value is malformed");
        return jass_pushinteger(j, 0);
    }
    return jass_pushinteger(j, (int32_t)((alpha << 24) | (red << 16) | (green << 8) | blue));
}

static uint32_t sc2_UserDataGetCompare(jass_t *j) {
    char value[256];
    if (!sc2_ud_get(j, value, sizeof(value), SC2_USERDATA_COMPARE)) return jass_pushinteger(j, 0);
    return jass_pushinteger(j, (int32_t)strtol(value, NULL, 0));
}

static uint32_t sc2_UserDataGetAbilCmd(jass_t *j) {
    char value[256];
    if (!sc2_ud_get(j, value, sizeof(value), SC2_USERDATA_ABILCMD)) return jass_pushnullhandle(j, "abilcmd");
    char *separator = strchr(value, '|');
    if (!separator) {
        jass_rterror(j, "UserData AbilCmd value is malformed");
        return jass_pushnullhandle(j, "abilcmd");
    }
    *separator++ = '\0';
    return jass_pushlighthandle(j,
        (handle_t)(uintptr_t)sc2_abilcmd_id(value, atoi(separator)), "abilcmd");
}

static uint32_t sc2_UserDataGetUserType(jass_t *j) {
    char value[4096];
    if (!sc2_ud_get(j, value, sizeof(value), SC2_USERDATA_USER)) return jass_pushstring(j, "");
    char *separator = strchr(value, '|');
    if (separator) *separator = '\0';
    return jass_pushstring(j, value);
}

static uint32_t sc2_UserDataGetUserInstance(jass_t *j) {
    char value[4096];
    if (!sc2_ud_get(j, value, sizeof(value), SC2_USERDATA_USER)) return jass_pushstring(j, "");
    char *separator = strchr(value, '|');
    if (!separator) {
        jass_rterror(j, "UserData User value is malformed");
        return jass_pushstring(j, "");
    }
    return jass_pushstring(j, separator + 1);
}

static bool sc2_ud_set(jass_t *j, cstring_t value, int32_t expected_type) {
    cstring_t type = sc2_ud_arg(j, 1);
    cstring_t instance = sc2_ud_arg(j, 2);
    cstring_t field = sc2_ud_arg(j, 3);
    int32_t one_based_index = jass_checkinteger(j, 4);
    int32_t type_id = sc2_ud_field_type(j, type, field);
    if (type_id < 0 || !sc2_galaxy_userdata.set) {
        if (type_id >= 0) jass_rterror(j, "UserData catalog is unavailable");
        return false;
    }
    if (one_based_index < 1 || type_id != expected_type || !value ||
        !sc2_galaxy_userdata.set(type, instance, field,
                                 (uint32_t)(one_based_index - 1), value)) {
        jass_rterror(j, "UserData setter rejected field or index");
        return false;
    }
    return true;
}

static bool sc2_ud_instance_exists(jass_t *j, cstring_t type, cstring_t wanted) {
    if (!sc2_galaxy_userdata.instance_count || !sc2_galaxy_userdata.instance || !wanted) {
        jass_rterror(j, "UserData catalog is unavailable");
        return false;
    }
    if (!*wanted && sc2_ud_instance_is_present(type, "[Default]")) return true;
    if (sc2_ud_instance_is_present(type, wanted)) return true;
    jass_rterror(j, "UserData instance does not exist");
    return false;
}

#define SC2_UD_SET(name, kind) \
    static uint32_t sc2_UserDataSet##name(jass_t *j) { \
        (void)sc2_ud_set(j, jass_checkstring(j, 5), SC2_USERDATA_##kind); \
        return 0; \
    }
SC2_UD_SET(String, STRING)
SC2_UD_SET(Text, TEXT)
SC2_UD_SET(GameLink, GAMELINK)
SC2_UD_SET(Actor, ACTOR)
SC2_UD_SET(Model, MODEL)
SC2_UD_SET(Movie, MOVIE)
SC2_UD_SET(Sound, SOUND)
SC2_UD_SET(Unit, UNIT)
SC2_UD_SET(Upgrade, UPGRADE)

static char *sc2_ud_image_value(cstring_t old_value, cstring_t replacement,
                                uint32_t replaced_part) {
    cstring_t parts[3] = { "", "", "" };
    char *copy = strdup(old_value ? old_value : "");
    if (!copy) return NULL;
    char *part = copy;
    for (uint32_t i = 0; i < 3; i++) {
        parts[i] = part;
        char *separator = strchr(part, '|');
        if (!separator) break;
        *separator = '\0';
        part = separator + 1;
    }
    parts[replaced_part] = replacement ? replacement : "";
    size_t size = strlen(parts[0]) + strlen(parts[1]) + strlen(parts[2]) + 3;
    char *result = malloc(size);
    if (result) snprintf(result, size, "%s|%s|%s", parts[0], parts[1], parts[2]);
    free(copy);
    return result;
}

static bool sc2_ud_set_image_part(jass_t *j, uint32_t part, cstring_t replacement) {
    char old_value[4096];
    bool have_old = sc2_ud_get(j, old_value, sizeof(old_value), SC2_USERDATA_IMAGE);
    char *value = sc2_ud_image_value(have_old ? old_value : "", replacement, part);
    if (!value) {
        jass_rterror(j, "UserData image value allocation failed");
        return false;
    }
    bool result = sc2_ud_set(j, value, SC2_USERDATA_IMAGE);
    free(value);
    return result;
}

static uint32_t sc2_UserDataSetImagePath(jass_t *j) {
    (void)sc2_ud_set_image_part(j, 0, jass_checkstring(j, 5));
    return 0;
}

static uint32_t sc2_UserDataSetImageAttachPoint(jass_t *j) {
    (void)sc2_ud_set_image_part(j, 2, jass_checkstring(j, 5));
    return 0;
}

static uint32_t sc2_UserDataSetImageEdge(jass_t *j) {
    int32_t edge = jass_checkinteger(j, 5);
    static cstring_t const names[] = { "Top", "Left", "Bottom", "Right" };
    if (edge < 0 || (uint32_t)edge >= sizeof(names) / sizeof(names[0])) {
        jass_rterror(j, "UserDataSetImageEdge: invalid image edge");
        return 0;
    }
    (void)sc2_ud_set_image_part(j, 1, names[edge]);
    return 0;
}

static uint32_t sc2_UserDataSetInt(jass_t *j) {
    char value[40];
    snprintf(value, sizeof(value), "%d", jass_checkinteger(j, 5));
    (void)sc2_ud_set(j, value, SC2_USERDATA_INT);
    return 0;
}

static uint32_t sc2_UserDataSetFixed(jass_t *j) {
    char value[48];
    snprintf(value, sizeof(value), "%.9g", jass_checknumber(j, 5));
    (void)sc2_ud_set(j, value, SC2_USERDATA_FIXED);
    return 0;
}

static uint32_t sc2_UserDataSetCompare(jass_t *j) {
    char value[40];
    snprintf(value, sizeof(value), "%d", jass_checkinteger(j, 5));
    (void)sc2_ud_set(j, value, SC2_USERDATA_COMPARE);
    return 0;
}

static uint32_t sc2_UserDataSetAbilCmd(jass_t *j) {
    int32_t handle = sc2_ev_abil(j, 5);
    if (handle <= 0 || handle >= sc2_gabilcmd_n) {
        jass_rterror(j, "UserDataSetAbilCmd: invalid ability command");
        return 0;
    }
    char value[160];
    snprintf(value, sizeof(value), "%s|%d", sc2_gabilcmds[handle].ability,
             sc2_gabilcmds[handle].cmd_idx);
    (void)sc2_ud_set(j, value, SC2_USERDATA_ABILCMD);
    return 0;
}

static uint32_t sc2_UserDataSetColor(jass_t *j) {
    uint32_t color = (uint32_t)jass_checkinteger(j, 5);
    char value[48];
    snprintf(value, sizeof(value), "%u,%u,%u,%u", color >> 24,
             (color >> 16) & 255, (color >> 8) & 255, color & 255);
    (void)sc2_ud_set(j, value, SC2_USERDATA_COLOR);
    return 0;
}

static uint32_t sc2_UserDataSetUser(jass_t *j) {
    cstring_t type = jass_checkstring(j, 5);
    cstring_t instance = jass_checkstring(j, 6);
    size_t type_length = strlen(type ? type : "");
    size_t instance_length = strlen(instance ? instance : "");
    if (type_length > SIZE_MAX - instance_length - 2) {
        jass_rterror(j, "UserData User value is too large");
        return 0;
    }
    size_t size = type_length + instance_length + 2;
    char *value = malloc(size);
    if (!value) {
        jass_rterror(j, "UserData User value allocation failed");
        return 0;
    }
    snprintf(value, size, "%s|%s", type ? type : "", instance ? instance : "");
    (void)sc2_ud_set(j, value, SC2_USERDATA_USER);
    free(value);
    return 0;
}

static uint32_t sc2_UserDataResetValue(jass_t *j) {
    int32_t one_based_index = jass_checkinteger(j, 4);
    cstring_t type = sc2_ud_arg(j, 1);
    cstring_t instance = sc2_ud_arg(j, 2);
    cstring_t field = sc2_ud_arg(j, 3);
    if (one_based_index < 1 || !sc2_galaxy_userdata.reset ||
        !sc2_galaxy_userdata.field_value_count || !sc2_galaxy_userdata.modifiable) {
        jass_rterror(j, "UserDataResetValue: invalid index or unavailable catalog");
        return 0;
    }
    if (!sc2_ud_instance_exists(j, type, instance)) return 0;
    uint32_t count = sc2_galaxy_userdata.field_value_count(type, field);
    if (!count || (uint32_t)one_based_index > count ||
        !sc2_galaxy_userdata.modifiable(type, field)) {
        jass_rterror(j, "UserDataResetValue: invalid field or index");
        return 0;
    }
    if (!sc2_galaxy_userdata.reset(type, instance, field, one_based_index - 1))
        jass_rterror(j, "UserDataResetValue failed");
    return 0;
}

static uint32_t sc2_UserDataResetInstance(jass_t *j) {
    if (!sc2_galaxy_userdata.reset) {
        jass_rterror(j, "UserData catalog is unavailable");
        return 0;
    }
    cstring_t type = sc2_ud_arg(j, 1);
    cstring_t instance = sc2_ud_arg(j, 2);
    if (!sc2_ud_instance_exists(j, type, instance)) return 0;
    if (!sc2_galaxy_userdata.reset(type, instance, NULL, -1))
        jass_rterror(j, "UserDataResetInstance failed");
    return 0;
}

static uint32_t sc2_UserDataResetType(jass_t *j) {
    cstring_t type = sc2_ud_arg(j, 1);
    if (!sc2_galaxy_userdata.instance_count || !sc2_galaxy_userdata.instance ||
        !sc2_galaxy_userdata.reset || !sc2_galaxy_userdata.field_count ||
        !sc2_galaxy_userdata.field_count(type)) {
        jass_rterror(j, "UserData catalog is unavailable");
        return 0;
    }
    uint32_t count = sc2_galaxy_userdata.instance_count(type);
    for (uint32_t i = 0; i < count; i++) {
        cstring_t instance = sc2_galaxy_userdata.instance(type, i);
        if (instance && !sc2_galaxy_userdata.reset(type, instance, NULL, -1)) {
            jass_rterror(j, "UserDataResetType failed");
            return 0;
        }
    }
    return 0;
}

static uint32_t sc2_UserDataResetAll(jass_t *j) {
    if (!sc2_galaxy_userdata.reset_all) {
        jass_rterror(j, "UserData catalog is unavailable");
        return 0;
    }
    if (!sc2_galaxy_userdata.reset_all()) jass_rterror(j, "UserDataResetAll failed");
    return 0;
}

static uint32_t sc2_UserDataTypeFromReference(jass_t *j) {
    cstring_t reference = jass_checkstring(j, 1);
    char type[4096];
    if (!sc2_userdata_reference_type(reference,type,sizeof(type))) {
        jass_rterror(j, "UserData reference has no type separator");
        return jass_pushstring(j, "");
    }
    return jass_pushstring(j,type);
}

static uint32_t sc2_UserDataInstanceFromReference(jass_t *j) {
    cstring_t reference = jass_checkstring(j, 1);
    char instance[4096], type[4096];
    if (!sc2_userdata_reference_instance(reference,instance,sizeof(instance))) {
        jass_rterror(j, "UserData reference has no instance");
        return jass_pushstring(j, "");
    }
    if (sc2_userdata_reference_type(reference,type,sizeof(type)) && *type)
        (void)SC2_MapUserDataResolveDefaultReference(type,instance);
    return jass_pushstring(j,instance);
}

static bool sc2_userdata_bank_store(jass_t *j, int bank, cstring_t type,
                                     cstring_t instance, cstring_t section) {
    if (!sc2_galaxy_userdata.field_count || !sc2_galaxy_userdata.field ||
        !sc2_galaxy_userdata.modifiable || !sc2_galaxy_userdata.field_value_count ||
        !sc2_galaxy_userdata.get || !instance || !section) {
        jass_rterror(j, "UserData catalog is unavailable");
        return false;
    }
    char row_section[64], key[64], value[4096];
    if (snprintf(row_section, sizeof(row_section), "%s/%s", section, instance) >=
        (int)sizeof(row_section)) {
        jass_rterror(j, "UserData bank section exceeds 63 characters");
        return false;
    }
    uint32_t field_count = sc2_galaxy_userdata.field_count(type);
    for (uint32_t f = 0; f < field_count; f++) {
        cstring_t field = sc2_galaxy_userdata.field(type, f);
        if (!field || !sc2_galaxy_userdata.modifiable(type, field)) continue;
        uint32_t count = sc2_galaxy_userdata.field_value_count(type, field);
        for (uint32_t index = 0; index < count; index++) {
            if (snprintf(key, sizeof(key), "%s#%u", field, index + 1) >= (int)sizeof(key)) {
                jass_rterror(j, "UserData bank key exceeds 63 characters");
                return false;
            }
            if (!sc2_galaxy_userdata.get(type, instance, field, index, value, sizeof(value))) continue;
            sc2BankValue_t *stored = sc2_bank_value(j, bank, row_section, key, SC2_BANK_STRING, true);
            if (!stored) return false;
            if (strlen(value) >= sizeof(stored->value)) {
                jass_rterror(j, "UserData bank value exceeds storage capacity");
                return false;
            }
            strlcpy(stored->value, value, sizeof(stored->value));
        }
    }
    return true;
}

static bool sc2_userdata_bank_load(jass_t *j, int bank, cstring_t type,
                                   cstring_t instance, cstring_t section) {
    if (!sc2_galaxy_userdata.field_count || !sc2_galaxy_userdata.field ||
        !sc2_galaxy_userdata.modifiable || !sc2_galaxy_userdata.field_value_count ||
        !sc2_galaxy_userdata.set || !instance || !section) {
        jass_rterror(j, "UserData catalog is unavailable");
        return false;
    }
    char row_section[64], key[64];
    if (snprintf(row_section, sizeof(row_section), "%s/%s", section, instance) >=
        (int)sizeof(row_section)) {
        jass_rterror(j, "UserData bank section exceeds 63 characters");
        return false;
    }
    uint32_t field_count = sc2_galaxy_userdata.field_count(type);
    for (uint32_t f = 0; f < field_count; f++) {
        cstring_t field = sc2_galaxy_userdata.field(type, f);
        if (!field || !sc2_galaxy_userdata.modifiable(type, field)) continue;
        uint32_t count = sc2_galaxy_userdata.field_value_count(type, field);
        for (uint32_t index = 0; index < count; index++) {
            if (snprintf(key, sizeof(key), "%s#%u", field, index + 1) >= (int)sizeof(key)) {
                jass_rterror(j, "UserData bank key exceeds 63 characters");
                return false;
            }
            sc2BankValue_t *stored = sc2_bank_value(j, bank, row_section, key, SC2_BANK_STRING, false);
            if (stored && !sc2_galaxy_userdata.set(type, instance, field, index, stored->value)) {
                jass_rterror(j, "UserData bank field is not modifiable");
                return false;
            }
        }
    }
    return true;
}

static uint32_t sc2_UserDataSaveInstance(jass_t *j) {
    cstring_t type = jass_checkstring(j, 1);
    cstring_t instance = jass_checkstring(j, 2);
    cstring_t section = jass_checkstring(j, 4);
    int bank = sc2_bank_id(j, 3);
    if (bank && !sc2_userdata_bank_store(j, bank, type, instance, section))
        jass_rterror(j, "UserDataSaveInstance failed");
    return 0;
}

static uint32_t sc2_UserDataLoadInstance(jass_t *j) {
    cstring_t type = jass_checkstring(j, 1);
    cstring_t instance = jass_checkstring(j, 2);
    cstring_t section = jass_checkstring(j, 4);
    int bank = sc2_bank_id(j, 3);
    if (bank && !sc2_userdata_bank_load(j, bank, type, instance, section))
        jass_rterror(j, "UserDataLoadInstance failed");
    return 0;
}

static uint32_t sc2_UserDataSaveType(jass_t *j) {
    cstring_t type = jass_checkstring(j, 1);
    cstring_t section = jass_checkstring(j, 3);
    int bank = sc2_bank_id(j, 2);
    if (!bank) return 0;
    if (!sc2_galaxy_userdata.instance_count || !sc2_galaxy_userdata.instance) {
        jass_rterror(j, "UserData catalog is unavailable");
        return 0;
    }
    uint32_t count = sc2_galaxy_userdata.instance_count(type);
    for (uint32_t i = 0; i < count; i++) {
        cstring_t instance = sc2_galaxy_userdata.instance(type, i);
        if (instance && !sc2_userdata_bank_store(j, bank, type, instance, section)) break;
    }
    return 0;
}

static uint32_t sc2_UserDataLoadType(jass_t *j) {
    cstring_t type = jass_checkstring(j, 1);
    cstring_t section = jass_checkstring(j, 3);
    int bank = sc2_bank_id(j, 2);
    if (!bank) return 0;
    if (!sc2_galaxy_userdata.instance_count || !sc2_galaxy_userdata.instance) {
        jass_rterror(j, "UserData catalog is unavailable");
        return 0;
    }
    uint32_t count = sc2_galaxy_userdata.instance_count(type);
    for (uint32_t i = 0; i < count; i++) {
        cstring_t instance = sc2_galaxy_userdata.instance(type, i);
        if (instance && !sc2_userdata_bank_load(j, bank, type, instance, section)) break;
    }
    return 0;
}
