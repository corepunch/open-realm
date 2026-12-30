/* Galaxy floating text tags use the shared TE_TEXT_TAG client protocol. */
#ifndef SC2_GALAXY_TEXTTAG_H
#define SC2_GALAXY_TEXTTAG_H

#define SC2_GALAXY_TEXT_TAGS 128
#define SC2_GALAXY_TEXT_TAG_TEXT 128
typedef struct {
    bool live, shown, paused, fog;
    uint32_t generation, visible;
    char text[SC2_GALAXY_TEXT_TAG_TEXT];
    float x, y, z, height_offset, speed, angle, gravity;
    float duration, fadeout, fade_duration, current;
    float paused_remaining;
    uint32_t started_ms;
    int32_t font_size, attached;
    float transparency;
    uint32_t text_color;
    sc2TextTagStyleData_t *style;
    uint64_t style_hash;
    bool style_sent;
} sc2TextTag_t;
static sc2TextTag_t sc2_text_tags[SC2_GALAXY_TEXT_TAGS];
static int32_t sc2_text_tag_last;
static uint32_t sc2_text_tag_ui_visible = UINT32_MAX;

static void sc2_text_tags_reset(void) {
    for (int32_t i = 0; i < SC2_GALAXY_TEXT_TAGS; i++) free(sc2_text_tags[i].style);
    memset(sc2_text_tags, 0, sizeof(sc2_text_tags));
    sc2_text_tag_last = 0;
    sc2_text_tag_ui_visible = UINT32_MAX;
}

static sc2TextTagStyleData_t *sc2_text_tag_style(jass_t *j, sc2TextTag_t *tag) {
    if (!tag->style) {
        tag->style = calloc(1, sizeof(*tag->style));
        if (!tag->style) { jass_rterror(j, "TextTag: style allocation failed"); return NULL; }
        tag->style->flags = TE_TEXT_TAG_STYLE_ACTIVE | TE_TEXT_TAG_STYLE_SHADOW;
        tag->style->align_v = 2;
        tag->style->text_align_v = 2;
        tag->style->background_color = 0xffffffffu;
        tag->style->edge_color = 0xffffffffu;
    }
    return tag->style;
}
static bool sc2_text_tag_style_emit(sc2TextTag_t *tag, int32_t id) {
    if (!tag->style) return true;
    /* A remove event also removes the client-side style. Keep it pending until
       a nonempty base tag exists again. */
    if (!tag->live || !tag->text[0]) { tag->style_sent = false; return true; }
    uint64_t hash = UINT64_C(1469598103934665603);
    uint8_t const *bytes = (uint8_t const *)tag->style;
    size_t const prefix = offsetof(sc2TextTagStyleData_t, background_image);
    for (size_t i = 0; i < prefix; i++) { hash ^= bytes[i]; hash *= UINT64_C(1099511628211); }
    cstring_t paths[5] = { tag->style->background_image, tag->style->edge_image[0],
        tag->style->edge_image[1], tag->style->edge_image[2], tag->style->edge_image[3] };
    for (int32_t p = 0; p < 5; p++) {
        cstring_t s = paths[p] ? paths[p] : "";
        for (size_t i = 0; s[i]; i++) { hash ^= (uint8_t)s[i]; hash *= UINT64_C(1099511628211); }
        hash ^= 0xffu; hash *= UINT64_C(1099511628211);
    }
    uint8_t const *tail = (uint8_t const *)&tag->style->edge_x[0];
    for (size_t i = 0; i < sizeof(tag->style->edge_x) + sizeof(tag->style->edge_y); i++) { hash ^= tail[i]; hash *= UINT64_C(1099511628211); }
    if (tag->style_sent && tag->style_hash == hash) return true;
    if (!SC2_HUD_EmitTextTagStyle(id - 1, tag->generation, tag->style)) return false;
    tag->style_hash = hash; tag->style_sent = true;
    return true;
}

static sc2TextTag_t *sc2_text_tag(jass_t *j, int32_t id) {
    if (id <= 0 || id > SC2_GALAXY_TEXT_TAGS || !sc2_text_tags[id - 1].live) {
        jass_rterror(j, "TextTag: invalid tag handle");
        return NULL;
    }
    return &sc2_text_tags[id - 1];
}

static uint32_t sc2_text_tag_mask(jass_t *j, int32_t group_arg, bool shown) {
    sc2GGroup_t *players = sc2_player_group_arg(j, group_arg);
    if (!players) { jass_rterror(j, "TextTag: invalid playergroup"); return 0; }
    uint32_t mask = 0;
    if (shown) for (int32_t i = 0; i < players->count; i++) {
        int32_t player = players->items[i];
        if (player < 0 || player >= 32) { jass_rterror(j, "TextTag: invalid player index"); return 0; }
        mask |= 1u << player;
    }
    return mask;
}

static bool sc2_text_tag_emit(sc2TextTag_t *tag, int32_t id, bool remove) {
    if (remove) { tag->style_sent = false; return SC2_HUD_EmitTextTag(id - 1, tag->generation, true, 0,
        (vec3_t){ tag->x, tag->y, tag->z }, -1, tag->height_offset, NULL, 0, 0, 0, 0, 0, 0, false);
    }
    if (!tag->live) return true;
    if (!tag->text[0]) {
        tag->style_sent = false;
        return SC2_HUD_EmitTextTag(id - 1, tag->generation, true, 0,
            (vec3_t){ tag->x, tag->y, tag->z }, -1, tag->height_offset, NULL, 0, 0, 0, 0, 0, 0, false);
    }
    float current = tag->current + (float)(sc2_clock_ms[0] - tag->started_ms) / 1000.0f;
    float remaining = tag->duration > 0 ? MAX(0.0f, tag->duration - current) : 0.0f;
    if (tag->paused) remaining = tag->paused_remaining;
    bool permanent = tag->duration <= 0 || tag->paused;
    uint32_t lifetime = remaining > 0 ? (uint32_t)(remaining * 1000.0f + 0.5f) : (permanent ? 0 : 1);
    float fade = tag->fadeout > 0 ? tag->fadeout : tag->fade_duration;
    uint32_t fade_start = lifetime && fade > 0
        ? (uint32_t)(MAX(0.0f, remaining - MIN(remaining, fade)) * 1000.0f + 0.5f) : 0;
    if (tag->paused) { lifetime = 0; fade_start = 0; }
    uint32_t rgba = tag->text_color;
    rgba = (rgba & 0xffffff00u) | (uint32_t)lroundf(255.0f * (1.0f - tag->transparency / 100.0f));
    float vx = tag->speed * cosf(tag->angle), vy = tag->speed * sinf(tag->angle);
    if (tag->paused) vx = vy = 0.0f;
    bool emitted = SC2_HUD_EmitTextTag(id - 1, tag->generation, false, tag->visible & sc2_text_tag_ui_visible,
        (vec3_t){ tag->x, tag->y, tag->z }, tag->attached, tag->height_offset, tag->text,
        rgba, tag->font_size, lifetime, fade_start, vx, vy, permanent);
    return emitted && sc2_text_tag_style_emit(tag, id);
}

static bool sc2_text_tag_set_frame_visibility(uint32_t player, bool visible) {
    if (player >= 32) return false;
    uint32_t const bit = UINT32_C(1) << player;
    if (visible) sc2_text_tag_ui_visible |= bit;
    else sc2_text_tag_ui_visible &= ~bit;
    for (int32_t i = 0; i < SC2_GALAXY_TEXT_TAGS; i++)
        if (sc2_text_tags[i].live && !sc2_text_tag_emit(&sc2_text_tags[i], i + 1, false)) return false;
    return true;
}

static bool sc2_text_tag_frame_visible(uint32_t player, bool *visible) {
    if (player >= 32 || !visible) return false;
    *visible = (sc2_text_tag_ui_visible & (UINT32_C(1) << player)) != 0;
    return true;
}

static void sc2_text_tags_tick(void) {
    for (int32_t i = 0; i < SC2_GALAXY_TEXT_TAGS; i++) {
        sc2TextTag_t *tag = &sc2_text_tags[i];
        if (!tag->live || tag->paused || tag->duration <= 0) continue;
        float current = tag->current + (float)(sc2_clock_ms[0] - tag->started_ms) / 1000.0f;
        if (current < tag->duration) continue;
        sc2_text_tag_emit(tag, i + 1, true);
        free(tag->style); tag->style = NULL; tag->live = false;
    }
}

static uint32_t sc2_TextTagCreate(jass_t *j) {
    cstring_t text = jass_checkstring(j, 1);
    int32_t font = jass_checkinteger(j, 2);
    int32_t point_handle = (int32_t)(uintptr_t)jass_checkhandle(j, 3, "point");
    float height = jass_checknumber(j, 4);
    bool show = jass_checkboolean(j, 5), fog = jass_checkboolean(j, 6);
    uint32_t visible = sc2_text_tag_mask(j, 7, show);
    if (jass_rterror_pending(j)) return 0;
    if (font < 1 || font > 128 || !isfinite(height)) {
        jass_rterror(j, "TextTagCreate: invalid font size or height offset"); return 0;
    }
    int32_t slot = -1;
    for (int32_t i = 0; i < SC2_GALAXY_TEXT_TAGS; i++) if (!sc2_text_tags[i].live) { slot = i; break; }
    if (slot < 0) { jass_rterror(j, "TextTagCreate: tag capacity exhausted"); return 0; }
    sc2TextTag_t *tag = &sc2_text_tags[slot];
    uint32_t generation = tag->generation + 1;
    if (!generation) generation = 1;
    memset(tag, 0, sizeof(*tag));
    tag->live = true; tag->shown = show; tag->fog = fog; tag->generation = generation;
    tag->visible = visible; tag->font_size = font; tag->attached = -1; tag->height_offset = height;
    tag->text_color = 0xffffffffu;
    tag->started_ms = sc2_clock_ms[0];
    if (text) {
        if (strlen(text) >= sizeof(tag->text)) { tag->live = false; jass_rterror(j, "TextTagCreate: text exceeds 127 bytes"); return 0; }
        strlcpy(tag->text, text, sizeof(tag->text));
    }
    if (point_handle > 0) {
        if (point_handle >= sc2_gpoint_n) { tag->live = false; jass_rterror(j, "TextTagCreate: invalid point"); return 0; }
        sc2GPoint_t const *point = &sc2_gpoints[point_handle];
        tag->x = point->x; tag->y = point->y; tag->z = point->height;
    }
    sc2_text_tag_last = slot + 1;
    if (!sc2_text_tag_emit(tag, slot + 1, false)) { tag->live = false; jass_rterror(j, "TextTagCreate: HUD text tag emission failed"); return 0; }
    return jass_pushinteger(j, slot + 1);
}

static uint32_t sc2_TextTagLastCreated(jass_t *j) { return jass_pushinteger(j, sc2_text_tag_last); }
static uint32_t sc2_TextTagDestroy(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return 0;
    sc2_text_tag_emit(tag, id, true); free(tag->style); tag->style = NULL; tag->live = false;
    return 0;
}
static uint32_t sc2_TextTagSetText(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); cstring_t text = jass_checkstring(j, 2); sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return 0;
    if (text && strlen(text) >= sizeof(tag->text)) { jass_rterror(j, "TextTagSetText: text exceeds 127 bytes"); return 0; }
    strlcpy(tag->text, text ? text : "", sizeof(tag->text));
    if (!sc2_text_tag_emit(tag, id, false)) jass_rterror(j, "TextTagSetText: HUD text tag emission failed");
    return 0;
}
static uint32_t sc2_TextTagSetFontSize(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1), size = jass_checkinteger(j, 2); sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return 0;
    if (size < 1 || size > 128) { jass_rterror(j, "TextTagSetFontSize: size outside 1..128"); return 0; }
    tag->font_size = size; if (!sc2_text_tag_emit(tag, id, false)) jass_rterror(j, "TextTagSetFontSize: font unavailable");
    return 0;
}
static uint32_t sc2_TextTagSetPosition(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1), point_handle = (int32_t)(uintptr_t)jass_checkhandle(j, 2, "point");
    float height = jass_checknumber(j, 3); sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return 0;
    if (point_handle <= 0 || point_handle >= sc2_gpoint_n || !isfinite(height)) { jass_rterror(j, "TextTagSetPosition: invalid point or height"); return 0; }
    sc2GPoint_t const *point = &sc2_gpoints[point_handle];
    tag->x = point->x; tag->y = point->y; tag->z = point->height; tag->height_offset = height; tag->attached = -1;
    if (!sc2_text_tag_emit(tag, id, false)) jass_rterror(j, "TextTagSetPosition: emission failed");
    return 0;
}
static bool sc2_text_tag_attach(jass_t *j, int32_t id, int32_t unit_handle, float height) {
    sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return false;
    if (unit_handle <= 0 || unit_handle > sc2_gunit_n || !sc2_gunits[unit_handle - 1] || !sc2_galaxy_unit_location || !sc2_galaxy_unit_number) {
        jass_rterror(j, "TextTagAttachToUnit: invalid unit"); return false;
    }
    void *unit = sc2_gunits[unit_handle - 1];
    float facing;
    if (!sc2_galaxy_unit_location(unit, &tag->x, &tag->y, &tag->z, &facing)) { jass_rterror(j, "TextTagAttachToUnit: unit location unavailable"); return false; }
    tag->attached = sc2_galaxy_unit_number(unit); tag->height_offset = height;
    return true;
}
static uint32_t sc2_TextTagAttachToUnit(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1), unit = (int32_t)(uintptr_t)jass_checkhandle(j, 2, "unit");
    float height = jass_checknumber(j, 3);
    if (sc2_text_tag_attach(j, id, unit, height) && !sc2_text_tag_emit(sc2_text_tag(j, id), id, false)) jass_rterror(j, "TextTagAttachToUnit: emission failed");
    return 0;
}
static uint32_t sc2_TextTagShow(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); bool show = jass_checkboolean(j, 3);
    uint32_t mask = sc2_text_tag_mask(j, 2, true);
    sc2TextTag_t *tag = sc2_text_tag(j, id); if (!tag || jass_rterror_pending(j)) return 0;
    if (show) tag->visible |= mask; else tag->visible &= ~mask;
    tag->shown = tag->visible != 0;
    if (!sc2_text_tag_emit(tag, id, false)) jass_rterror(j, "TextTagShow: emission failed");
    return 0;
}
static uint32_t sc2_TextTagVisible(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1), player = jass_checkinteger(j, 2);
    sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag || player < 0 || player >= 32) { if (player < 0 || player >= 32) jass_rterror(j, "TextTagVisible: invalid player"); return 0; }
    return jass_pushboolean(j, (tag->visible & (1u << player)) != 0);
}
static uint32_t sc2_TextTagPause(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); bool pause = jass_checkboolean(j, 2); sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return 0;
    if (pause && !tag->paused) {
        float current = tag->current + (float)(sc2_clock_ms[0] - tag->started_ms) / 1000.0f;
        tag->paused_remaining = tag->duration > 0 ? MAX(0.0f, tag->duration - current) : 0.0f;
        tag->paused = true;
    } else if (!pause && tag->paused) {
        tag->current = tag->duration > 0 ? tag->duration - tag->paused_remaining : 0.0f;
        tag->started_ms = sc2_clock_ms[0];
        tag->paused = false;
    }
    if (!sc2_text_tag_emit(tag, id, false)) jass_rterror(j, "TextTagPause: emission failed");
    return 0;
}
static uint32_t sc2_TextTagSetVelocity(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); float speed = jass_checknumber(j, 2), angle = jass_checknumber(j, 3); sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return 0;
    if (!isfinite(speed) || !isfinite(angle)) { jass_rterror(j, "TextTagSetVelocity requires finite values"); return 0; }
    tag->speed = speed; tag->angle = angle;
    if (!sc2_text_tag_emit(tag, id, false)) jass_rterror(j, "TextTagSetVelocity: emission failed");
    return 0;
}
static uint32_t sc2_TextTagSetGravity(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); float gravity = jass_checknumber(j, 2); sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return 0;
    sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
    if (!isfinite(gravity) || fabsf(gravity) > 100000.0f) { jass_rterror(j, "TextTagSetGravity requires finite bounded gravity"); return 0; }
    style->gravity = gravity;
    if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetGravity: style emission failed");
    return 0;
}
static uint32_t sc2_TextTagSetTime(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1), type = jass_checkinteger(j, 2); float value = jass_checknumber(j, 3); sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return 0;
    if (!isfinite(value) || value < 0) { jass_rterror(j, "TextTagSetTime requires a nonnegative finite value"); return 0; }
    if (type == 0) tag->duration = value;
    else if (type == 1) tag->fadeout = value;
    else if (type == 2) tag->fade_duration = value;
    else if (type == 3) { tag->current = value; tag->started_ms = sc2_clock_ms[0]; tag->generation++; if (!tag->generation) tag->generation = 1; tag->style_sent = false; }
    else { jass_rterror(j, "TextTagSetTime: invalid time type"); return 0; }
    if (!sc2_text_tag_emit(tag, id, false) || !sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetTime: emission failed");
    return 0;
}

static uint32_t sc2_TextTagSetColor(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1), type = jass_checkinteger(j, 2); uint32_t color = (uint32_t)jass_checkinteger(j, 3);
    sc2TextTag_t *tag = sc2_text_tag(j, id); if (!tag) return 0;
    if (type == -1 || type == 0 || type == 1) tag->text_color = color;
    else if (type == -2 || type == 2 || type == 3 || type == -3 || type == 4 || type == 5) {
        sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
        if (type == -2 || type == 2 || type == 3) style->background_color = color;
        else style->edge_color = color;
        if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetColor: style emission failed");
        return 0;
    } else { jass_rterror(j, "TextTagSetColor: invalid color selector"); return 0; }
    if (!sc2_text_tag_emit(tag, id, false)) jass_rterror(j, "TextTagSetColor: emission failed");
    return 0;
}
static uint32_t sc2_TextTagSetFadedTransparency(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1), type = jass_checkinteger(j, 2); float value = jass_checknumber(j, 3);
    sc2TextTag_t *tag = sc2_text_tag(j, id); if (!tag) return 0;
    if (type < -1 || type > 2 || !isfinite(value) || value < 0 || value > 100) { jass_rterror(j, "TextTagSetFadedTransparency: invalid selector or value"); return 0; }
    if (type == -1 || type == 0) tag->transparency = value;
    if (type == -1 || type == 1 || type == 2) {
        sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
        if (type == -1 || type == 1) style->background_transparency = value;
        if (type == -1 || type == 2) style->edge_transparency = value;
        if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetFadedTransparency: style emission failed");
    }
    if (!sc2_text_tag_emit(tag, id, false)) jass_rterror(j, "TextTagSetFadedTransparency: emission failed");
    return 0;
}

static uint32_t sc2_TextTagSetAlignment(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1), h = jass_checkinteger(j, 2), v = jass_checkinteger(j, 3);
    sc2TextTag_t *tag = sc2_text_tag(j, id); if (!tag) return 0;
    if (h < 0 || h > 2 || v < 0 || v > 2) { jass_rterror(j, "TextTagSetAlignment: alignment outside [0,2]"); return 0; }
    sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
    style->align_h = (uint8_t)h; style->align_v = (uint8_t)v;
    if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetAlignment: style emission failed"); return 0;
}
static uint32_t sc2_TextTagSetTextAlignment(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1), h = jass_checkinteger(j, 2), v = jass_checkinteger(j, 3);
    sc2TextTag_t *tag = sc2_text_tag(j, id); if (!tag) return 0;
    if (h < 0 || h > 2 || v < 0 || v > 2) { jass_rterror(j, "TextTagSetTextAlignment: alignment outside [0,2]"); return 0; }
    sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
    style->text_align_h = (uint8_t)h; style->text_align_v = (uint8_t)v;
    if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetTextAlignment: style emission failed"); return 0;
}
static uint32_t sc2_TextTagSetMaxSize(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); float w = jass_checknumber(j, 2), h = jass_checknumber(j, 3); sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return 0; if (!isfinite(w) || !isfinite(h) || w < 0 || h < 0 || w > 4096 || h > 4096) { jass_rterror(j, "TextTagSetMaxSize requires bounded nonnegative values"); return 0; }
    sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
    style->max_width = w; style->max_height = h;
    if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetMaxSize: style emission failed"); return 0;
}
static uint32_t sc2_TextTagShowBackground(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); bool show = jass_checkboolean(j, 2); sc2TextTag_t *tag = sc2_text_tag(j, id); if (!tag) return 0;
    sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
    if (show) style->flags |= TE_TEXT_TAG_STYLE_BACKGROUND; else style->flags &= (uint8_t)~TE_TEXT_TAG_STYLE_BACKGROUND;
    if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagShowBackground: style emission failed"); return 0;
}
static uint32_t sc2_TextTagSetTextShadow(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); bool show = jass_checkboolean(j, 2); sc2TextTag_t *tag = sc2_text_tag(j, id); if (!tag) return 0;
    sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
    if (show) style->flags |= TE_TEXT_TAG_STYLE_SHADOW; else style->flags &= (uint8_t)~TE_TEXT_TAG_STYLE_SHADOW;
    if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetTextShadow: style emission failed"); return 0;
}
static uint32_t sc2_TextTagSetBackgroundImage(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); cstring_t path = jass_checkstring(j, 2); sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return 0; if (path && strlen(path) >= 128) { jass_rterror(j, "TextTagSetBackgroundImage: path exceeds 127 bytes"); return 0; }
    sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
    strlcpy(style->background_image, path ? path : "", sizeof(style->background_image));
    bool tiled = jass_checkboolean(j, 3);
    if (tiled) style->flags |= TE_TEXT_TAG_STYLE_TILED; else style->flags &= (uint8_t)~TE_TEXT_TAG_STYLE_TILED;
    if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetBackgroundImage: style emission failed"); return 0;
}
static uint32_t sc2_TextTagSetBackgroundBorderSize(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); float x = jass_checknumber(j, 2), y = jass_checknumber(j, 3); sc2TextTag_t *tag = sc2_text_tag(j, id); if (!tag) return 0;
    if (!isfinite(x) || !isfinite(y) || x < 0 || y < 0 || x > 512 || y > 512) { jass_rterror(j, "TextTagSetBackgroundBorderSize: invalid bounds"); return 0; }
    sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
    style->background_border_x = x; style->background_border_y = y;
    if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetBackgroundBorderSize: style emission failed"); return 0;
}
static uint32_t sc2_TextTagSetBackgroundOffset(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1); float x = jass_checknumber(j, 2), y = jass_checknumber(j, 3); sc2TextTag_t *tag = sc2_text_tag(j, id); if (!tag) return 0;
    if (!isfinite(x) || !isfinite(y) || fabsf(x) > 2048 || fabsf(y) > 2048) { jass_rterror(j, "TextTagSetBackgroundOffset: invalid bounds"); return 0; }
    sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
    style->background_offset_x = x; style->background_offset_y = y;
    if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetBackgroundOffset: style emission failed"); return 0;
}
static uint32_t sc2_TextTagSetEdgeImage(jass_t *j) {
    int32_t id = jass_checkinteger(j, 1), edge = jass_checkinteger(j, 2); cstring_t path = jass_checkstring(j, 3); sc2TextTag_t *tag = sc2_text_tag(j, id);
    if (!tag) return 0; if (edge < 0 || edge > 3 || (path && strlen(path) >= 128)) { jass_rterror(j, "TextTagSetEdgeImage: invalid edge or oversized path"); return 0; }
    int32_t x = jass_checkinteger(j, 4), y = jass_checkinteger(j, 5);
    if (x < INT16_MIN || x > INT16_MAX || y < INT16_MIN || y > INT16_MAX) { jass_rterror(j, "TextTagSetEdgeImage: offset out of range"); return 0; }
    sc2TextTagStyleData_t *style = sc2_text_tag_style(j, tag); if (!style) return 0;
    strlcpy(style->edge_image[edge], path ? path : "", sizeof(style->edge_image[edge]));
    style->edge_x[edge] = x; style->edge_y[edge] = y;
    if (!sc2_text_tag_style_emit(tag, id)) jass_rterror(j, "TextTagSetEdgeImage: style emission failed"); return 0;
}

#endif
