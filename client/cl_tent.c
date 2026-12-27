#include "client.h"

#define MAX_MISSILES 64
#define MAX_SPELL_IMPACTS 32
#define MAX_FLOATING_TEXTS 128     /* entries; fits 100 WC3 tags plus transient labels without dropping script text */
#define TEXT_TAG_SHADOW_X 3.0f /* logical pixels; also reserved by column measurement */
#define MAX_ENTITY_INDICATORS 32     /* entries; repeated calls for one entity reuse its slot */
#define ENTITY_INDICATOR_LOOKUP_SIZE 64 /* power-of-two, at most half filled */
#define FLOATING_TEXT_CAPACITY 128 /* bytes including terminator; JASS texttags can contain full labels */
#define SPELL_IMPACT_LIFETIME 800  /* ms — one-shot birth animation duration */
#define ENTITY_INDICATOR_LIFETIME 1000 /* ms — retail AddIndicator flashes twice */
#define ENTITY_INDICATOR_PERIOD 500    /* ms per flash cycle */
#define ENTITY_INDICATOR_ON_TIME 250   /* ms visible at the start of each cycle */

typedef struct  {
    vec3_t origin;
    uint32_t timespamp;
    color32_t tint;
} moveConfirmation_t;

typedef enum {
    MISSILE_FREE,
    MISSILE_NORMAL,
} mistype_t;

typedef struct {
    mistype_t type;
    vec3_t origin;
    float angle;
    float speed;
    uint32_t model;
    uint32_t starttime;
    uint32_t killtime;
} missile_t;

typedef struct {
    bool active;
    uint8_t flags, align_h, align_v, text_align_h, text_align_v;
    uint16_t background_image, edge_image[4];
    color32_t background_color, edge_color;
    float max_width, max_height, border_x, border_y, offset_x, offset_y;
    float gravity, background_transparency, edge_transparency;
    int16_t edge_x[4], edge_y[4];
} textTagStyle_t;

typedef struct {
    bool active;
    vec3_t origin;
    uint32_t model;       /* configstring model index */
    uint32_t starttime;
    uint32_t lifetime;    /* ms */
} spellImpact_t;

typedef struct {
    bool active;
    bool glow;
    uint32_t entity;
    color32_t color;
    uint32_t starttime;
} entityIndicator_t;

typedef struct {
    bool active;
    vec3_t origin;
    char text[FLOATING_TEXT_CAPACITY];
    color32_t color;
    uint32_t font;        /* configstring font index */
    uint32_t starttime;
    uint32_t lifetime;    /* ms */
    uint32_t fade_start;  /* ms from spawn */
    float velocity_x;  /* screen pixels per second */
    float velocity_y;  /* screen pixels per second; positive rises */
    uint32_t texttag_id, texttag_generation;
    uint32_t visible_clients;
    uint32_t attached_entity;
    float height_offset;
    bool is_texttag, permanent, ui_velocity;
    textTagStyle_t style;
} floatingText_t;

struct {
    missile_t missiles[MAX_MISSILES];
    spellImpact_t impacts[MAX_SPELL_IMPACTS];
    entityIndicator_t indicators[MAX_ENTITY_INDICATORS];
    floatingText_t texts[MAX_FLOATING_TEXTS];
} tents = { 0 };

/* The indicator pool is small, but checking every slot for every visible
 * entity is costly. Rebuild a compact index once per client timestamp (or
 * after a received indicator event), preserving the first matching slot. */
static struct {
    uint32_t time;
    uint8_t slots[ENTITY_INDICATOR_LOOKUP_SIZE]; /* slot + 1, 0 = empty */
    uint8_t count;
    bool valid;
} indicator_lookup;

static uint32_t CL_IndicatorHash(uint32_t entity) {
    return (entity * 2654435761u) & (ENTITY_INDICATOR_LOOKUP_SIZE - 1);
}

static void CL_BuildIndicatorLookup(void) {
    if (indicator_lookup.valid && indicator_lookup.time == cl.time) return;

    memset(indicator_lookup.slots, 0, sizeof(indicator_lookup.slots));
    indicator_lookup.count = 0;
    FOR_LOOP(i, MAX_ENTITY_INDICATORS) {
        entityIndicator_t *indicator = &tents.indicators[i];
        uint32_t slot;
        if (!indicator->active) continue;
        if (cl.time - indicator->starttime >= ENTITY_INDICATOR_LIFETIME) {
            indicator->active = false;
            continue;
        }
        slot = CL_IndicatorHash(indicator->entity);
        while (indicator_lookup.slots[slot]) {
            entityIndicator_t const *indexed =
                &tents.indicators[indicator_lookup.slots[slot] - 1];
            /* The previous linear scan took the earliest matching slot. */
            if (indexed->entity == indicator->entity) break;
            slot = (slot + 1) & (ENTITY_INDICATOR_LOOKUP_SIZE - 1);
        }
        if (!indicator_lookup.slots[slot]) {
            indicator_lookup.slots[slot] = i + 1;
            indicator_lookup.count++;
        }
    }
    indicator_lookup.time = cl.time;
    indicator_lookup.valid = true;
}

moveConfirmation_t cl_confs[MAX_CONFIRMATION_OBJECTS] = { 0 };
uint32_t cl_confcounter = 0;

/* Keep impact bursts bounded; overwrite the oldest only when every slot is active. */
static spellImpact_t *CL_AllocSpellImpact(void) {
    spellImpact_t *oldest = &tents.impacts[0];
    FOR_LOOP(i, MAX_SPELL_IMPACTS) {
        if (!tents.impacts[i].active) return &tents.impacts[i];
        if (tents.impacts[i].starttime < oldest->starttime) oldest = &tents.impacts[i];
    }
    return oldest;
}

/* Transient labels are presentation-only. If a pathological burst fills the
 * bounded pool, replacing the oldest label avoids unbounded client memory. */
static floatingText_t *CL_AllocFloatingText(void) {
    floatingText_t *oldest = &tents.texts[0];
    FOR_LOOP(i, MAX_FLOATING_TEXTS) {
        if (!tents.texts[i].active) return &tents.texts[i];
        if (tents.texts[i].starttime < oldest->starttime) oldest = &tents.texts[i];
    }
    return oldest;
}

static floatingText_t *CL_FindTextTag(uint32_t id) {
    FOR_LOOP(i, MAX_FLOATING_TEXTS) {
        floatingText_t *text = &tents.texts[i];
        if (text->active && text->is_texttag && text->texttag_id == id) return text;
    }
    return NULL;
}

static entityIndicator_t *CL_AllocIndicator(uint32_t entity) {
    entityIndicator_t *oldest = &tents.indicators[0];

    FOR_LOOP(i, MAX_ENTITY_INDICATORS) {
        entityIndicator_t *indicator = &tents.indicators[i];
        if (indicator->active && indicator->entity == entity) return indicator;
        if (!indicator->active) return indicator;
        if (indicator->starttime < oldest->starttime) oldest = indicator;
    }
    return oldest;
}

missile_t *CL_AllocMissile(void) {
    FOR_LOOP(i, MAX_MISSILES) {
        if (tents.missiles[i].type == MISSILE_FREE) {
            return &tents.missiles[i];
        }
    }
    return tents.missiles;
}

void CL_AllocateConfirmationObject(vec3_t const *origin, color32_t tint) {
    uint32_t i = cl_confcounter++;
    cl_confs[i % MAX_CONFIRMATION_OBJECTS].origin = *origin;
    cl_confs[i % MAX_CONFIRMATION_OBJECTS].timespamp = cl.time;
    cl_confs[i % MAX_CONFIRMATION_OBJECTS].tint = tint;
}

void CL_ParseTEnt(sizeBuf_t *msg) {
    vec3_t pos;//, pos2, dir;
    tempEvent_t evt = MSG_ReadByte(msg);
    missile_t *missile;
    switch (evt) {
        case TE_MOVE_CONFIRMATION:
            MSG_ReadPos(msg, &pos);
            CL_AllocateConfirmationObject(&pos, (color32_t){ 0, 255, 0, 255 });
            break;
        case TE_ATTACK_CONFIRMATION:
            MSG_ReadPos(msg, &pos);
            CL_AllocateConfirmationObject(&pos, (color32_t){ 255, 0, 0, 255 });
            break;
        case TE_MISSILE:
            missile = CL_AllocMissile();
            MSG_ReadPos(msg, &missile->origin);
            missile->model = MSG_ReadShort(msg);
            missile->speed = MSG_ReadShort(msg);
            missile->killtime = MSG_ReadShort(msg) + cl.time;
            missile->angle = MSG_ReadAngle(msg);
            missile->starttime = cl.time;
            missile->type = MISSILE_NORMAL;
            break;
        case TE_FIREBOLT_IMPACT:
        case TE_FROSTBOLT_IMPACT:
            {
                spellImpact_t *imp = CL_AllocSpellImpact();
                MSG_ReadPos(msg, &imp->origin);
                imp->model     = MSG_ReadShort(msg);
                imp->starttime = cl.time;
                imp->lifetime  = SPELL_IMPACT_LIFETIME;
                imp->active    = true;
            }
            break;
        case TE_ENTITY_INDICATOR:
            {
                entityIndicator_t *indicator;
                int32_t encoded_number = MSG_ReadLong(msg);
                bool const glow = encoded_number < 0;
                uint32_t const number = glow
                    ? (uint32_t)(-(int64_t)encoded_number) : (uint32_t)encoded_number;
                uint32_t packed = (uint32_t)MSG_ReadLong(msg);

                if (!number || number >= MAX_CLIENT_ENTITIES) break;
                indicator = CL_AllocIndicator(number);
                indicator->entity = number;
                indicator->glow = glow;
                indicator->color = MAKE(color32_t,
                    packed & 0xffu, (packed >> 8) & 0xffu,
                    (packed >> 16) & 0xffu, (packed >> 24) & 0xffu);
                indicator->starttime = cl.time;
                indicator->active = indicator->color.a != 0;
                indicator_lookup.valid = false;
            }
            break;
        case TE_FLOATING_TEXT:
            {
                floatingText_t *text = CL_AllocFloatingText();
                uint32_t packed;
                int32_t font, lifetime, fade_start;

                memset(text, 0, sizeof(*text));
                MSG_ReadPos(msg, &text->origin);
                MSG_ReadStringN(msg, text->text, sizeof(text->text));
                packed = (uint32_t)MSG_ReadLong(msg);
                text->color = MAKE(color32_t,
                    packed & 0xffu, (packed >> 8) & 0xffu,
                    (packed >> 16) & 0xffu, (packed >> 24) & 0xffu);
                font = MSG_ReadShort(msg);
                text->font = font > 0 && font < MAX_FONTSTYLES ? (uint32_t)font : 0;
                lifetime = MSG_ReadLong(msg);
                fade_start = MSG_ReadLong(msg);
                text->lifetime = lifetime > 0 ? (uint32_t)lifetime : 0;
                text->fade_start = fade_start > 0 ? (uint32_t)fade_start : 0;
                text->fade_start = MIN(text->fade_start, text->lifetime);
                text->velocity_x = MSG_ReadFloat(msg);
                text->velocity_y = MSG_ReadFloat(msg);
                text->starttime = cl.time;
                text->active = text->text[0] && text->lifetime > 0;
            }
            break;
        case TE_TEXT_TAG:
            {
                int32_t id = MSG_ReadShort(msg);
                uint32_t generation = (uint32_t)MSG_ReadLong(msg);
                int32_t operation = MSG_ReadByte(msg);
                floatingText_t *text;
                uint32_t starttime = cl.time;
                uint32_t packed;
                int32_t font, lifetime, fade_start;

                if (id < 0) break;
                text = CL_FindTextTag((uint32_t)id);
                if (operation == 0) {
                    if (text && text->texttag_generation == generation) {
                        text->active = false;
                        memset(&text->style, 0, sizeof(text->style));
                    }
                    break;
                }
                if (operation != 1) break;
                if (!text) text = CL_AllocFloatingText();
                if (text && text->texttag_generation == generation) starttime = text->starttime;
                textTagStyle_t old_style = text && text->texttag_generation == generation
                    ? text->style : (textTagStyle_t){ 0 };
                memset(text, 0, sizeof(*text));
                text->style = old_style;
                text->texttag_id = (uint32_t)id;
                text->texttag_generation = generation;
                text->is_texttag = true;
                text->visible_clients = (uint32_t)MSG_ReadLong(msg);
                MSG_ReadPos(msg, &text->origin);
                text->attached_entity = (uint32_t)MSG_ReadLong(msg);
                text->height_offset = MSG_ReadFloat(msg);
                MSG_ReadStringN(msg, text->text, sizeof(text->text));
                packed = (uint32_t)MSG_ReadLong(msg);
                text->color = MAKE(color32_t,
                    packed & 0xffu, (packed >> 8) & 0xffu,
                    (packed >> 16) & 0xffu, (packed >> 24) & 0xffu);
                font = MSG_ReadShort(msg);
                text->font = font > 0 && font < MAX_FONTSTYLES ? (uint32_t)font : 0;
                lifetime = MSG_ReadLong(msg);
                fade_start = MSG_ReadLong(msg);
                text->lifetime = lifetime > 0 ? (uint32_t)lifetime : 0;
                text->fade_start = fade_start > 0 ? (uint32_t)fade_start : 0;
                text->fade_start = MIN(text->fade_start, text->lifetime);
                text->velocity_x = MSG_ReadFloat(msg);
                text->velocity_y = MSG_ReadFloat(msg);
                text->permanent = MSG_ReadByte(msg) != 0;
                text->ui_velocity = true;
                text->starttime = starttime;
                text->active = text->text[0] && text->font != 0;
            }
            break;
        case TE_TEXT_TAG_STYLE:
            {
                /* Fixed snapshot payload: reject truncation before consuming
                 * fields so no half-applied style can reach the renderer. */
                if (msg->readcount > msg->cursize || msg->cursize - msg->readcount < 81) {
                    msg->readcount = msg->cursize;
                    break;
                }
                int32_t id = MSG_ReadShort(msg);
                uint32_t generation = (uint32_t)MSG_ReadLong(msg);
                textTagStyle_t style = { 0 };
                int32_t bg, image, edge_x, edge_y;
                uint32_t bg_color, edge_color;
                style.flags = (uint8_t)MSG_ReadByte(msg);
                style.align_h = (uint8_t)MSG_ReadByte(msg);
                style.align_v = (uint8_t)MSG_ReadByte(msg);
                style.text_align_h = (uint8_t)MSG_ReadByte(msg);
                style.text_align_v = (uint8_t)MSG_ReadByte(msg);
                style.max_width = MSG_ReadFloat(msg);
                style.max_height = MSG_ReadFloat(msg);
                bg_color = (uint32_t)MSG_ReadLong(msg);
                edge_color = (uint32_t)MSG_ReadLong(msg);
                bg = MSG_ReadShort(msg);
                style.border_x = MSG_ReadFloat(msg);
                style.border_y = MSG_ReadFloat(msg);
                style.offset_x = MSG_ReadFloat(msg);
                style.offset_y = MSG_ReadFloat(msg);
                style.gravity = MSG_ReadFloat(msg);
                style.background_transparency = MSG_ReadFloat(msg);
                style.edge_transparency = MSG_ReadFloat(msg);
                for (int32_t i = 0; i < 4; i++) {
                    image = MSG_ReadShort(msg); edge_x = MSG_ReadShort(msg); edge_y = MSG_ReadShort(msg);
                    style.edge_image[i] = (uint16_t)image;
                    style.edge_x[i] = (int16_t)edge_x; style.edge_y[i] = (int16_t)edge_y;
                }
                style.background_image = (uint16_t)bg;
                style.background_color = MAKE(color32_t, bg_color & 255u, (bg_color >> 8) & 255u,
                    (bg_color >> 16) & 255u, (bg_color >> 24) & 255u);
                style.edge_color = MAKE(color32_t, edge_color & 255u, (edge_color >> 8) & 255u,
                    (edge_color >> 16) & 255u, (edge_color >> 24) & 255u);
                if (id < 0 || (style.flags & ~(TE_TEXT_TAG_STYLE_ACTIVE | TE_TEXT_TAG_STYLE_SHADOW |
                    TE_TEXT_TAG_STYLE_BACKGROUND | TE_TEXT_TAG_STYLE_TILED)) || style.align_h > 2 ||
                    style.align_v > 2 || style.text_align_h > 2 || style.text_align_v > 2 ||
                    !isfinite(style.max_width) || !isfinite(style.max_height) ||
                    !isfinite(style.border_x) || !isfinite(style.border_y) ||
                    !isfinite(style.offset_x) || !isfinite(style.offset_y) || !isfinite(style.gravity) ||
                    !isfinite(style.background_transparency) || !isfinite(style.edge_transparency) ||
                    style.max_width < 0 || style.max_height < 0 || style.max_width > 4096 || style.max_height > 4096 ||
                    style.border_x < 0 || style.border_y < 0 || style.border_x > 512 || style.border_y > 512 ||
                    fabsf(style.offset_x) > 2048 || fabsf(style.offset_y) > 2048 || fabsf(style.gravity) > 100000 ||
                    style.background_transparency < 0 || style.background_transparency > 100 ||
                    style.edge_transparency < 0 || style.edge_transparency > 100 ||
                    style.background_image >= MAX_IMAGES) break;
                bool images_ok = true;
                FOR_LOOP(i, 4) images_ok &= style.edge_image[i] < MAX_IMAGES;
                if (!images_ok) break;
                floatingText_t *text = CL_FindTextTag((uint32_t)id);
                if (!text || !text->active || text->texttag_generation != generation) break;
                style.active = (style.flags & TE_TEXT_TAG_STYLE_ACTIVE) != 0;
                text->style = style;
            }
            break;
        case TE_TERRAIN_DEFORM:
            {
                terrainDeform_t deformation = { 0 };
                int32_t duration_ms, count, update_ms;
                deformation.id = (uint32_t)MSG_ReadLong(msg);
                deformation.type = (terrainDeformType_t)MSG_ReadByte(msg);
                FOR_LOOP(i, TERRAIN_DEFORM_FLOATS) deformation.data[i] = MSG_ReadFloat(msg);
                duration_ms = MSG_ReadLong(msg);
                count = MSG_ReadLong(msg);
                update_ms = MSG_ReadLong(msg);
                deformation.duration_ms = (uint32_t)MAX(0, duration_ms);
                deformation.count = (uint32_t)MAX(0, count);
                deformation.update_ms = (uint32_t)MAX(0, update_ms);
                deformation.flags = (uint32_t)MSG_ReadByte(msg);
                /* The renderer owns the descriptor: it rejects and logs an id or type it cannot draw, so the
                 * courier must not pre-filter on a type list it has no business knowing. */
                re.StartTerrainDeformation(&deformation);
            }
            break;
        case TE_TERRAIN_DEFORM_STOP:
            {
                uint32_t const id = (uint32_t)MSG_ReadLong(msg);
                uint32_t const fade_ms = (uint32_t)MSG_ReadLong(msg);
                re.StopTerrainDeformation(id, fade_ms);
            }
            break;
        case TE_TERRAIN_DEFORM_STOP_ALL:
            re.StopAllTerrainDeformations();
            break;
        default:
            Com_Error(ERR_DROP, "CL_ParseTEnt: bad type %d", evt);
            break;
    }
}

/* Build the transient point marker payload; the renderer owns support-surface lookup for bridge geometry. */
static renderEntity_t CL_BuildConfirmationEntity(moveConfirmation_t const *mc, model_t *model) {
    renderEntity_t ent;
    memset(&ent, 0, sizeof(ent));
    ent.origin = mc->origin;
    ent.ground_offset = 8.0f;
    ent.origin.z = CM_GetHeightAtPoint(ent.origin.x, ent.origin.y) + ent.ground_offset;
    ent.scale = 1;
    ent.frame = cl.time - mc->timespamp;
    ent.oldframe = cl.time - mc->timespamp;
    ent.model = model;
    ent.tint = mc->tint;
    /* Confirmation art is a world-space ground marker. Let the WC3 renderer
     * replace terrain Z with authored walkable-surface Z when the point lies
     * on a live bridge, while preserving the existing +8 visual offset. */
    ent.flags |= RF_GROUND_CONFORM | RF_NO_FOGOFWAR | RF_NO_SHADOW | RF_NO_LIGHTING;
    return ent;
}

static void CL_AddConfirmationObject(moveConfirmation_t const *mc) {
    renderEntity_t ent;
    if (!cl.moveConfirmation) return; /* An empty server media slot disables the marker. */
    ent = CL_BuildConfirmationEntity(mc, cl.moveConfirmation);
    V_AddEntity(&ent);
}

void CL_AddMissile(missile_t const *missile) {
    vec3_t dir = { cos(missile->angle), sin(missile->angle), 0 };
    float distance = (cl.time - missile->starttime) * missile->speed / 1000;
    renderEntity_t ent;
    memset(&ent, 0, sizeof(ent));
    float k = (float)(cl.time -  missile->starttime) / (float)(missile->killtime - missile->starttime);
    ent.origin = Vector3_mad(&missile->origin, distance, &dir);
    ent.origin.z += sqrt(1.0 - fabs(k - 0.5) * 2.0) * 200;
    ent.scale = 1;
    ent.frame = 0;//cl.time % 1000;
    ent.oldframe = 0;//cl.time % 1000;
    ent.angle = missile->angle;
    ent.model = cl.models[missile->model];
    V_AddEntity(&ent);
}

void CL_AddConfirmations(void) {
    FOR_LOOP(i, MAX_CONFIRMATION_OBJECTS) {
        if (cl.time - cl_confs[i].timespamp > 1000)
            continue;
        CL_AddConfirmationObject(cl_confs+i);
    }
}

void CL_AddMissiles(void) {
    FOR_LOOP(i, MAX_MISSILES) {
        missile_t *missile = tents.missiles+i;
        if (missile->type == MISSILE_FREE)
            continue;
        if (missile->killtime < cl.time) {
            missile->type = MISSILE_FREE;
            continue;;
        }
        CL_AddMissile(tents.missiles+i);
    }
}


static void CL_AddSpellImpacts(void) {
    FOR_LOOP(i, MAX_SPELL_IMPACTS) {
        spellImpact_t *imp = &tents.impacts[i];
        if (!imp->active) continue;
        uint32_t age = cl.time - imp->starttime;
        if (age >= imp->lifetime) { imp->active = false; continue; }
        renderEntity_t ent;
        memset(&ent, 0, sizeof(ent));
        ent.origin    = imp->origin;
        ent.scale     = 1.0f;
        ent.frame     = age;
        ent.oldframe  = age;
        ent.model     = cl.models[imp->model];
        ent.flags     = RF_GROUND_ANCHOR | RF_NO_SHADOW | RF_NO_FOGOFWAR;
        V_AddEntity(&ent);
    }
}

typedef struct {
    vec2_t anchor, size;
    float scale;
    uint16_t slot, group;
    bool multiline;
} columnTag_t;

static vec2_t CL_ColumnTagSize(columnTag_t *entry) {
    if (!(entry->size.y > 0)) {
        floatingText_t const *tag = &tents.texts[entry->slot];
        entry->size = re.GetTextSize(&MAKE(drawText_t,
            .font = cl.fonts[tag->font], .text = tag->text, .textWidth = SCR_UICanvasWidth()));
    }
    return entry->size;
}

static void CL_JoinTagScale(columnTag_t *tags, uint32_t count, uint32_t group, uint32_t merge, float fit) {
    /* Coincident layers and spaces below half size cannot define readable text. */
    if (!(fit >= 0.5f && fit < 1.0f)) return;
    tags[group].scale = MIN(fit, MIN(tags[group].scale, tags[merge].scale));
    if (group != merge) {
        FOR_LOOP(k, count) if (tags[k].group == merge) tags[k].group = group;
    }
}

/* A fully transparent, stationary pick surface may be a script control:
 * geometry and input can be separate entities. Never fit to ordinary actors,
 * moving units, hidden objects or non-selectable decoration. */
static float CL_ColumnControlFit(columnTag_t *upper, columnTag_t *lower, float pixel_x) {
    if (!cl.viewDef.entities || !cl.viewDef.num_entities) return 1;
    float const pitch = lower->anchor.y - upper->anchor.y;
    vec2_t const a = CL_ColumnTagSize(upper), b = CL_ColumnTagSize(lower);
    float const width = MAX(a.x, b.x);
    if (!(width > 0) || pitch > a.y + b.y) return 1;
    float fit = 1;
    FOR_LOOP(i, cl.viewDef.num_entities) {
        renderEntity_t const *e = &cl.viewDef.entities[i];
        if (!e->number || e->number >= MAX_CLIENT_ENTITIES || !e->model ||
            !(e->flags & RF_UNIT) || (e->flags & (RF_HIDDEN | RF_NOT_SELECTABLE)) ||
            !e->tint_valid || e->tint.a) continue;
        centity_t const *cent = &cl.ents[e->number];
        if (cent->prev.origin.x != cent->current.origin.x ||
            cent->prev.origin.y != cent->current.origin.y ||
            cent->prev.origin.z != cent->current.origin.z) continue;
        vec2_t center;
        if (!SCR_ProjectWorldPoint(&e->origin, &center) ||
            center.y < upper->anchor.y || center.y > lower->anchor.y) continue;
        float const dx = center.x - MAX(upper->anchor.x, lower->anchor.x);
        if (dx <= 0) continue;
        /* Project the selection circle on the ground, with one column pitch
         * reserved even for controls that suppress their selection circle. */
        float margin = pitch;
        if (e->radius > 0) {
            vec2_t x, y;
            vec3_t rx = e->origin, ry = e->origin;
            rx.x += e->radius;
            ry.y += e->radius;
            if (SCR_ProjectWorldPoint(&rx, &x) && SCR_ProjectWorldPoint(&ry, &y))
                margin = MAX(margin, hypotf(x.x - center.x, y.x - center.x));
        }
        /* Leave the horizontal shadow and one pixel of sampling clearance. */
        float const ratio = (dx - margin - (TEXT_TAG_SHADOW_X + 1.0f) * pixel_x) / width;
        if (ratio >= 0.5f) fit = MIN(fit, ratio);
    }
    return fit;
}

/* World anchors project with the camera; labels are in UI units. Vertical
 * fitting requires two multiline tags. A static heading and its single-line
 * status can also share a horizontal limit at a stationary pick surface. */
static void CL_FitTextTagColumns(float *scales, float pixel_x, float pixel_y) {
    columnTag_t tags[MAX_FLOATING_TEXTS];
    uint32_t count = 0;

    if (!re.GetTextSize || cl.playerstate.number >= 32) return;
    FOR_LOOP(i, MAX_FLOATING_TEXTS) {
        floatingText_t const *tag = &tents.texts[i];
        vec2_t anchor;
        if (!tag->active || !tag->is_texttag || !tag->permanent ||
            tag->attached_entity != UINT32_MAX || tag->velocity_x || tag->velocity_y ||
            !tag->color.a || !(tag->visible_clients & (1u << cl.playerstate.number)) ||
            !tag->font || !cl.fonts[tag->font]) continue;
        if (!SCR_ProjectWorldPoint(&tag->origin, &anchor)) continue;
        tags[count] = MAKE(columnTag_t, .anchor = anchor, .slot = i, .group = count, .scale = 1.0f,
            .multiline = strchr(tag->text, '\n') || strstr(tag->text, "|n") || strstr(tag->text, "|N"));
        count++;
    }
    FOR_LOOP(i, count) {
        columnTag_t *a = &tags[i], *next = NULL;
        if (!a->multiline && !cl.viewDef.num_entities) continue;
        FOR_LOOP(j, count) {
            columnTag_t *b = &tags[j];
            floatingText_t const *left = &tents.texts[a->slot], *right = &tents.texts[b->slot];
            if (b->anchor.y <= a->anchor.y || left->font != right->font ||
                left->origin.x != right->origin.x || fabsf(a->anchor.x - b->anchor.x) > pixel_x) continue;
            if (!next || b->anchor.y < next->anchor.y) next = b;
            if (!a->multiline || !b->multiline) continue;
            /* Each block grows upward, with the shadow below its own anchor. */
            float const room = b->anchor.y - a->anchor.y - pixel_y;
            float const height = CL_ColumnTagSize(b).y;
            if (height > room && room > 0)
                CL_JoinTagScale(tags, count, a->group, b->group, room / height);
        }
        if (next && (a->multiline || !next->multiline) && next->anchor.y - a->anchor.y > pixel_y) {
            float const fit = CL_ColumnControlFit(a, next, pixel_x);
            CL_JoinTagScale(tags, count, a->group, next->group, fit);
        }
    }
    FOR_LOOP(i, count) scales[tags[i].slot] = tags[tags[i].group].scale;
}

static uiFontJustificationH_t CL_TextTagHAlign(uint8_t align) {
    static uiFontJustificationH_t const values[] = { FONT_JUSTIFYLEFT, FONT_JUSTIFYCENTER, FONT_JUSTIFYRIGHT };
    return values[MIN(align, 2)];
}
static uiFontJustificationV_t CL_TextTagVAlign(uint8_t align) {
    static uiFontJustificationV_t const values[] = { FONT_JUSTIFYTOP, FONT_JUSTIFYMIDDLE, FONT_JUSTIFYBOTTOM };
    return values[MIN(align, 2)];
}
static void CL_DrawTextTagImage(uint16_t image, rect_t const *screen, color32_t color, uint8_t flags) {
    if (!image || image >= MAX_IMAGES || !cl.pics[image] || !re.DrawImageEx) return;
    re.DrawImageEx(&MAKE(drawImage_t, .texture = cl.pics[image], .shader = SHADER_UI,
        .alphamode = BLEND_MODE_BLEND, .screen = *screen, .uv = MAKE(rect_t, 0, 0, 1, 1),
        .color = color, .flags = flags));
}

/* Draw generic world labels after the 3D frame so they remain presentation
 * overlays while still projecting from a stable world-space spawn point. */
void CL_DrawTEnts(void) {
    size2_t const window = re.GetWindowSize();
    float const pixel_x = window.width ? SCR_UICanvasWidth() / (float)window.width : 0.0f;
    float const pixel_y = window.height ? UI_BASE_HEIGHT / (float)window.height : 0.0f;
    /* Three logical points at phone density are wider than a narrow
     * glyph. Keep the existing limit for measurement, moving and unit tags. */
    int const fixed_offset = Cvar_Integer("cl_texttag_shadow_x", 3);
    float const static_shadow = MAX(1.0f, MIN(TEXT_TAG_SHADOW_X, fixed_offset));
    float tag_scales[MAX_FLOATING_TEXTS] = { 0 };
    CL_FitTextTagColumns(tag_scales, pixel_x, pixel_y);

    FOR_LOOP(i, MAX_FLOATING_TEXTS) {
        floatingText_t *text = &tents.texts[i];
        vec2_t screen;
        vec3_t origin;
        uint32_t age;
        float seconds, alpha = 1.0f;
        color32_t color, shadow;
        rect_t rect;

        if (!text->active) continue;
        age = cl.time - text->starttime;
        if (!text->permanent && text->lifetime && age >= text->lifetime) {
            text->active = false;
            continue;
        }
        if (text->is_texttag && (cl.playerstate.number >= 32 ||
            !(text->visible_clients & (1u << cl.playerstate.number)))) continue;
        origin = text->origin;
        if (text->is_texttag) {
            if (text->attached_entity < MAX_CLIENT_ENTITIES &&
                cl.ents[text->attached_entity].current.model)
                origin = cl.ents[text->attached_entity].current.origin;
            origin.z += text->height_offset;
        }
        if (!text->font || !cl.fonts[text->font] || !SCR_ProjectWorldPoint(&origin, &screen))
            continue;

        if (age >= text->fade_start && text->lifetime > text->fade_start) {
            alpha = (float)(text->lifetime - age) /
                    (float)(text->lifetime - text->fade_start);
        }
        seconds = (float)age / 1000.0f;
        if (text->ui_velocity) {
            screen.x += text->velocity_x * seconds;
            screen.y -= text->velocity_y * seconds;
        } else {
            screen.x += text->velocity_x * seconds * pixel_x;
            screen.y -= text->velocity_y * seconds * pixel_y;
        }
        textTagStyle_t const *style = &text->style;
        bool const styled = text->is_texttag && style->active;
        if (styled) screen.y -= 0.5f * style->gravity * seconds * seconds * pixel_y;
        color = text->color;
        color.a = (uint8_t)(color.a * MAX(0.0f, MIN(1.0f, alpha)));
        shadow = MAKE(color32_t, 0, 0, 0, color.a);

        /* A keyed tag grows upward from its lower-left world anchor. Let
         * the renderer align the full text block, including hard breaks;
         * one-shot labels keep their top-left origin. */
        float width = styled && style->max_width > 0 ? style->max_width : SCR_UICanvasWidth();
        float height = styled && style->max_height > 0 ? style->max_height : UI_BASE_HEIGHT;
        float const tag_scale = tag_scales[i] > 0.0f ? tag_scales[i] : 1.0f;
        float left = screen.x, top = screen.y;
        uiFontJustificationH_t halign = FONT_JUSTIFYLEFT;
        uiFontJustificationV_t valign = text->is_texttag ? FONT_JUSTIFYBOTTOM : FONT_JUSTIFYTOP;
        if (styled) {
            if (style->align_h == 1) left -= width * 0.5f;
            else if (style->align_h == 2) left -= width;
            if (style->align_v == 1) top -= height * 0.5f;
            else if (style->align_v == 2) top -= height;
            halign = CL_TextTagHAlign(style->text_align_h);
            valign = CL_TextTagVAlign(style->text_align_v);
        } else if (text->is_texttag) top -= height;
        rect = MAKE(rect_t, left, top, width, height);
        uint8_t fit_flags = tag_scale < 1.0f ? DRAW_TEXT_SCALE_GLYPHS : 0;
        if (styled && (style->max_width > 0 || style->max_height > 0)) fit_flags |= DRAW_CLIP;
        if (styled && (style->flags & TE_TEXT_TAG_STYLE_BACKGROUND)) {
            color32_t bg = style->background_color;
            bg.a = (uint8_t)(bg.a * (1.0f - style->background_transparency / 100.0f));
            rect_t bg_rect = MAKE(rect_t, left + style->offset_x - style->border_x,
                top + style->offset_y - style->border_y,
                width + 2.0f * style->border_x, height + 2.0f * style->border_y);
            if (style->background_image)
                CL_DrawTextTagImage(style->background_image, &bg_rect, bg,
                    (style->flags & TE_TEXT_TAG_STYLE_TILED) ? DRAW_TILE : 0);
            else if (re.DrawFill) re.DrawFill(&bg_rect, bg);
        }
        if (styled) FOR_LOOP(edge, 4) {
            if (!style->edge_image[edge]) continue;
            color32_t ec = style->edge_color;
            ec.a = (uint8_t)(ec.a * (1.0f - style->edge_transparency / 100.0f));
            float bx = MAX(1.0f, style->border_x), by = MAX(1.0f, style->border_y);
            rect_t edge_rect = MAKE(rect_t, left, top, width, height);
            if (edge == 0) { edge_rect.y -= by; edge_rect.h = by; }
            else if (edge == 1) { edge_rect.x += width; edge_rect.w = bx; }
            else if (edge == 2) { edge_rect.y += height; edge_rect.h = by; }
            else { edge_rect.x -= bx; edge_rect.w = bx; }
            edge_rect.x += style->edge_x[edge]; edge_rect.y += style->edge_y[edge];
            CL_DrawTextTagImage(style->edge_image[edge], &edge_rect, ec, 0);
        }
        float const shadow_x = text->is_texttag && text->permanent &&
            text->attached_entity == UINT32_MAX && !text->velocity_x && !text->velocity_y
            ? static_shadow : TEXT_TAG_SHADOW_X;
        if (!styled || (style->flags & TE_TEXT_TAG_STYLE_SHADOW)) {
            rect.x += shadow_x * pixel_x; rect.y += 1.0f * pixel_y;
            re.DrawText(&MAKE(drawText_t,
                .font = cl.fonts[text->font], .text = text->text, .rect = rect,
                .color = shadow, .textWidth = width,
                .lineHeight = tag_scale, .flags = fit_flags | DRAW_TEXT_FIXED_COLOR,
                .halign = halign, .valign = valign, .clip = rect));
        }
        rect = MAKE(rect_t, left, top, width, height);
        re.DrawText(&MAKE(drawText_t,
            .font = cl.fonts[text->font], .text = text->text, .rect = rect,
            .color = color, .textWidth = width,
            .lineHeight = tag_scale, .flags = fit_flags,
            .halign = halign, .valign = valign, .clip = rect));
    }
}

#ifdef BZ_TESTS
#include "shared/test.h"

TEST(client_tent, confirmation_carries_walkable_ground_conform_contract) {
    model_t model = { 0 };
    moveConfirmation_t const confirmation = {
        .origin = { 128.0f, 256.0f, 0.0f },
        .timespamp = 100,
        .tint = { 0, 255, 0, 255 },
    };
    uint32_t const old_time = cl.time;
    renderEntity_t ent;

    cl.time = 250;
    ent = CL_BuildConfirmationEntity(&confirmation, &model);

    T_ASSERT(ent.flags & RF_GROUND_CONFORM);
    T_ASSERT(ent.model == &model);
    T_FEQ(ent.ground_offset, 8.0f, 0.001f);
    T_FEQ(ent.origin.x, confirmation.origin.x, 0.001f);
    T_FEQ(ent.origin.y, confirmation.origin.y, 0.001f);
    T_EQ(ent.frame, 150);
    T_EQ(ent.oldframe, 150);

    cl.time = old_time;
}

static terrainDeform_t test_deform;
static uint32_t test_deform_starts, test_deform_stop_id, test_deform_stop_fade, test_deform_stop_alls;
static void test_start_deform(terrainDeform_t const *deformation) { test_deform = *deformation; test_deform_starts++; }
static void test_stop_deform(uint32_t id, uint32_t fade_ms) { test_deform_stop_id = id; test_deform_stop_fade = fade_ms; }
static void test_stop_all_deforms(void) { test_deform_stop_alls++; }

static drawText_t test_tag_draws[4];
static uint32_t test_tag_draw_count;
static uint32_t test_tag_image_draw_count;

static size2_t test_tag_window(void) { return MAKE(size2_t, 1200, 900); }

static void test_tag_capture(drawText_t const *draw) {
    if (test_tag_draw_count < 4) test_tag_draws[test_tag_draw_count] = *draw;
    test_tag_draw_count++;
}
static void test_tag_image_capture(drawImage_t const *draw) {
    if (draw && draw->texture) test_tag_image_draw_count++;
}
static void test_write_text_tag_style(sizeBuf_t *sb, int32_t id, uint32_t generation,
                                      uint8_t flags, float max_width, int32_t image) {
    MSG_WriteByte(sb, TE_TEXT_TAG_STYLE); MSG_WriteShort(sb, id); MSG_WriteLong(sb, (int32_t)generation);
    MSG_WriteByte(sb, flags);
    MSG_WriteByte(sb, 0); MSG_WriteByte(sb, 0); MSG_WriteByte(sb, 0); MSG_WriteByte(sb, 0);
    MSG_WriteFloat(sb, max_width); MSG_WriteFloat(sb, 60.0f);
    MSG_WriteLong(sb, 0); MSG_WriteLong(sb, 0); MSG_WriteShort(sb, image);
    FOR_LOOP(i, 7) MSG_WriteFloat(sb, 0.0f);
    FOR_LOOP(i, 4) { MSG_WriteShort(sb, 0); MSG_WriteShort(sb, 0); MSG_WriteShort(sb, 0); }
}

TEST(client_tent, texttag_uses_bottom_left_world_anchor) {
    floatingText_t saved_texts[MAX_FLOATING_TEXTS];
    refExport_t const saved_re = re;
    mat4_t const projection = cl.viewDef.viewProjectionMatrix;
    rect_t const viewport = cl.viewDef.viewport, scissor = cl.viewDef.scissor;
    uint32_t const player = cl.playerstate.number;
    font_t const *saved_font = cl.fonts[1];
    float const x = SCR_UICanvasWidth() * 0.5f, y = UI_BASE_HEIGHT * 0.5f;
    floatingText_t const label = {
        .active = true, .font = 1, .permanent = true, .is_texttag = true,
        .text = "|cFF00FFFF首行|r\n第二行|n末行",
        .visible_clients = 1u, .attached_entity = UINT32_MAX,
    };

    memcpy(saved_texts, tents.texts, sizeof(saved_texts));
    memset(tents.texts, 0, sizeof(tents.texts));
    tents.texts[0] = label;
    tents.texts[1] = label;
    tents.texts[1].is_texttag = false; /* independent one-shot label */
    cl.playerstate.number = 0;
    cl.fonts[1] = (font_t const *)&projection; /* opaque to capture */
    memset(&cl.viewDef.viewProjectionMatrix, 0, sizeof(projection));
    cl.viewDef.viewProjectionMatrix.v[15] = 1.0f;
    cl.viewDef.viewport = cl.viewDef.scissor = MAKE(rect_t, 0, 0, 1, 1);
    test_tag_draw_count = 0;
    re.GetWindowSize = test_tag_window;
    re.DrawText = test_tag_capture;
    CL_DrawTEnts();
    re = saved_re;
    cl.viewDef.viewProjectionMatrix = projection;
    cl.viewDef.viewport = viewport;
    cl.viewDef.scissor = scissor;
    cl.fonts[1] = saved_font;
    cl.playerstate.number = player;
    memcpy(tents.texts, saved_texts, sizeof(saved_texts));

    T_EQ(test_tag_draw_count, 4u);
    FOR_LOOP(i, 4) {
        drawText_t const *draw = &test_tag_draws[i];
        bool const shadow = (i % 2) == 0;
        T_EQ(draw->halign, FONT_JUSTIFYLEFT);
        T_EQ(!!(draw->flags & DRAW_TEXT_FIXED_COLOR), shadow);
        T_FEQ(draw->rect.x, x + (shadow ? 3.0f * SCR_UICanvasWidth() / 1200.0f : 0), 0.00001f);
        if (i < 2) {
            T_EQ(draw->valign, FONT_JUSTIFYBOTTOM);
            T_FEQ(draw->rect.y + draw->rect.h, y + (shadow ? UI_BASE_HEIGHT / 900.0f : 0), 0.00001f);
        } else {
            T_EQ(draw->valign, FONT_JUSTIFYTOP);
            T_FEQ(draw->rect.y, y + (shadow ? UI_BASE_HEIGHT / 900.0f : 0), 0.00001f);
        }
    }
}

/* A synthetic font supplies measured layout height (NOT assumed glyph size).
 * Put the lower label in slot zero so draw order cannot dictate the fit. */
static vec2_t test_tag_measure(drawText_t const *d) {
    float const rows = strchr(d->text, '\n') ? 3.0f : 2.0f;
    float const factor = (d->flags & DRAW_TEXT_SCALE_GLYPHS) ? d->lineHeight : 1.0f;
    return MAKE(vec2_t, 0.15f * factor, rows * UI_BASE_HEIGHT * 0.025f * factor);
}

TEST(client_tent, texttag_static_multiline_column_fits) {
    floatingText_t saved_texts[MAX_FLOATING_TEXTS];
    refExport_t const saved_re = re;
    mat4_t const projection = cl.viewDef.viewProjectionMatrix;
    rect_t const viewport = cl.viewDef.viewport, scissor = cl.viewDef.scissor;
    uint32_t const player = cl.playerstate.number;
    font_t const *saved_font = cl.fonts[1];
    float const pixel = UI_BASE_HEIGHT / (float)test_tag_window().height;
    float const gap = UI_BASE_HEIGHT * 0.04f;
    float const fit = (gap - pixel) / (UI_BASE_HEIGHT * 0.05f);
    floatingText_t const lower = {
        .active = true, .font = 1, .permanent = true, .is_texttag = true,
        .text = "甲乙|n丙丁", .color = COLOR32_WHITE, .origin = { 0, -0.08f, 0 },
        .visible_clients = 1u, .attached_entity = UINT32_MAX
    };
    floatingText_t const upper = {
        .active = true, .font = 1, .permanent = true, .is_texttag = true,
        .text = "|cFF00FFFF一|r\n二\n三", .color = COLOR32_WHITE,
        .visible_clients = 1u, .attached_entity = UINT32_MAX
    };

    memcpy(saved_texts, tents.texts, sizeof(saved_texts));
    memset(tents.texts, 0, sizeof(tents.texts));
    cl.playerstate.number = 0;
    cl.fonts[1] = (font_t const *)&projection; /* opaque to capture */
    memset(&cl.viewDef.viewProjectionMatrix, 0, sizeof(projection));
    cl.viewDef.viewProjectionMatrix.v[0] = cl.viewDef.viewProjectionMatrix.v[5] =
        cl.viewDef.viewProjectionMatrix.v[15] = 1.0f;
    cl.viewDef.viewport = cl.viewDef.scissor = MAKE(rect_t, 0, 0, 1, 1);
    re.GetWindowSize = test_tag_window;
    re.GetTextSize = test_tag_measure;
    re.DrawText = test_tag_capture;

    FOR_LOOP(order, 2) {
        tents.texts[order] = lower;
        tents.texts[1 - order] = upper;
        test_tag_draw_count = 0;
        CL_DrawTEnts();
        T_EQ(test_tag_draw_count, 4u);
        FOR_LOOP(i, 4) {
            drawText_t const *d = &test_tag_draws[i];
            bool const shadow = !(i % 2);
            T_ASSERT(d->flags & DRAW_TEXT_SCALE_GLYPHS);
            T_EQ(!!(d->flags & DRAW_TEXT_FIXED_COLOR), shadow);
            T_FEQ(d->lineHeight, fit, 0.00001f);
            T_EQ(d->valign, FONT_JUSTIFYBOTTOM);
            T_STREQ(d->text, i / 2 == order ? lower.text : upper.text);
            T_FEQ(d->rect.y + d->rect.h, UI_BASE_HEIGHT * 0.5f +
                  (i / 2 == order ? gap : 0) + (shadow ? pixel : 0), 0.00001f);
        }
        drawText_t const *a = &test_tag_draws[order * 2 + 1];
        drawText_t const *b = &test_tag_draws[(1 - order) * 2];
        float const top = a->rect.y + a->rect.h - test_tag_measure(a).y;
        T_ASSERT(top + 0.00001f >= b->rect.y + b->rect.h);
    }

    /* No font collapse for coincident/nearly coincident labels, no cross-column
     * fitting or intervention in single lines, private, moving or transient tags. */
    FOR_LOOP(which, 11) {
        tents.texts[0] = lower;
        tents.texts[1] = upper;
        switch (which) {
        case 0: tents.texts[1].origin.y = lower.origin.y; break;
        case 1: tents.texts[1].origin.y = lower.origin.y + 0.001f; break;
        case 2: tents.texts[1].origin.x = 0.5f; break;
        case 3: tents.texts[1].origin.y = 0.3f; break;
        case 4: tents.texts[1].visible_clients = 2u; break;
        case 5: tents.texts[1].velocity_y = 0.1f; break;
        case 6: tents.texts[1].permanent = false; break;
        case 7: tents.texts[1].is_texttag = false; break;
        case 8: tents.texts[1].attached_entity = 0; break;
        case 9: memcpy(tents.texts[1].text, "single", sizeof("single")); break;
        case 10: tents.texts[1].color.a = 0; break;
        }
        test_tag_draw_count = 0;
        CL_DrawTEnts();
        T_ASSERT(test_tag_draw_count >= 2u && test_tag_draw_count <= 4u);
        FOR_LOOP(i, test_tag_draw_count)
            T_ASSERT(!(test_tag_draws[i].flags & DRAW_TEXT_SCALE_GLYPHS));
    }
    re = saved_re;
    cl.viewDef.viewProjectionMatrix = projection;
    cl.viewDef.viewport = viewport;
    cl.viewDef.scissor = scissor;
    cl.fonts[1] = saved_font;
    cl.playerstate.number = player;
    memcpy(tents.texts, saved_texts, sizeof(saved_texts));
}

static vec2_t test_tag_control_measure(drawText_t const *d) {
    float const scale = d->flags & DRAW_TEXT_SCALE_GLYPHS ? d->lineHeight : 1.0f;
    bool const multi = strchr(d->text, '\n') != NULL;
    return MAKE(vec2_t, (strcmp(d->text, "status") ? 0.15f : 0.07f) * scale,
                (multi ? 3.0f : 1.0f) * UI_BASE_HEIGHT * 0.025f * scale);
}

static void test_tag_control_pair(bool single) {
    floatingText_t saved_texts[MAX_FLOATING_TEXTS];
    refExport_t const saved_re = re;
    viewDef_t const view = cl.viewDef;
    centity_t const saved_entity = cl.ents[1];
    uint32_t const player = cl.playerstate.number;
    font_t const *saved_font = cl.fonts[1];
    floatingText_t upper = {
        .active = true, .font = 1, .permanent = true, .is_texttag = true,
        .text = "|cFF00FFFF一|r\n二\n三", .color = COLOR32_WHITE,
        .visible_clients = 1u, .attached_entity = UINT32_MAX
    };
    if (single) memcpy(upper.text, "Long heading", sizeof("Long heading"));
    floatingText_t lower = upper;
    memcpy(lower.text, "status", sizeof("status"));
    lower.origin.y = -0.08f;
    memcpy(saved_texts, tents.texts, sizeof(saved_texts));
    memset(tents.texts, 0, sizeof(tents.texts));
    cl.playerstate.number = 0;
    cl.fonts[1] = (font_t const *)&view; /* opaque to capture */
    memset(&cl.viewDef.viewProjectionMatrix, 0, sizeof(mat4_t));
    cl.viewDef.viewProjectionMatrix.v[0] = cl.viewDef.viewProjectionMatrix.v[5] =
        cl.viewDef.viewProjectionMatrix.v[15] = 1.0f;
    cl.viewDef.viewport = cl.viewDef.scissor = MAKE(rect_t, 0, 0, 1, 1);
    re.GetWindowSize = test_tag_window;
    re.GetTextSize = test_tag_control_measure;
    re.DrawText = test_tag_capture;
    float const saved_width = CL_TestSwapCanvasWidth(UI_BASE_WIDTH);
    float const half = SCR_UICanvasWidth() * 0.5f;
    float const pitch = UI_BASE_HEIGHT * 0.04f;
    renderEntity_t target;
    cl.viewDef.entities = &target;
    cl.viewDef.num_entities = 1;
    FOR_LOOP(which, 17) {
        /* A localized warning above a single status. It clears a
         * stationary transparent pick target, not a passing or idle actor. */
        bool const reverse = which == 1;
        tents.texts[reverse] = upper;
        tents.texts[!reverse] = lower;
        target = MAKE(renderEntity_t, .origin = { 0.125f / half, -0.04f, 0 },
                      .model = (model_t const *)&view, .flags = RF_UNIT,
                      .tint_valid = true, .number = 1, .radius = -1.0f);
        memset(&cl.ents[1], 0, sizeof(cl.ents[1]));
        switch (which) {
        case 2: target.tint.a = 255; break;
        case 3: target.flags |= RF_HIDDEN; break;
        case 4: target.flags |= RF_NOT_SELECTABLE; break;
        case 5: target.origin.y = 0.01f; break;
        case 6: target.origin.x = -target.origin.x; break;
        case 7: target.origin.x *= 2.0f; break;
        case 8: target.origin.x *= 0.25f; break;
        case 9: target.tint_valid = false; break;
        case 10: target.flags = 0; break;
        case 11: target.number = 0; break;
        case 12: break; /* movement below */
        case 13: target.radius = 0.032f / half; break;
        case 14: tents.texts[1].origin.x += 0.25f; break; /* unrelated label */
        case 15: tents.texts[1].origin.y = -0.3f; break; /* separate rows */
        case 16: tents.texts[0].velocity_x = 0.1f; break; /* ordinary moving label */
        }
        cl.ents[1].current.origin = cl.ents[1].prev.origin = target.origin;
        if (which == 12) cl.ents[1].prev.origin.x += 0.1f;
        test_tag_draw_count = 0;
        CL_DrawTEnts();
        T_EQ(test_tag_draw_count, 4u);
        FOR_LOOP(i, 4) {
            drawText_t const *d = &test_tag_draws[i];
            T_EQ(!!(d->flags & DRAW_TEXT_SCALE_GLYPHS), (which < 2 || which == 13));
            T_STREQ(d->text, i / 2 == reverse ? upper.text : lower.text);
            if (which < 2 || which == 13) {
                float const margin = which == 13 ? 0.032f : pitch;
                T_ASSERT(d->lineHeight > 0.55f);
                T_FEQ(d->lineHeight, test_tag_draws[0].lineHeight, 0.00001f);
                T_ASSERT(d->rect.x + test_tag_control_measure(d).x <= half + 0.125f - margin + 0.00001f);
            }
        }
    }
    CL_TestSwapCanvasWidth(saved_width);
    re = saved_re;
    cl.viewDef = view;
    cl.ents[1] = saved_entity;
    cl.fonts[1] = saved_font;
    cl.playerstate.number = player;
    memcpy(tents.texts, saved_texts, sizeof(saved_texts));
}

TEST(client_tent, texttag_static_column_preserves_click_targets) {
    test_tag_control_pair(false);
}

TEST(client_tent, texttag_single_line_pair_preserves_click_targets) {
    test_tag_control_pair(true);
}

TEST(client_tent, texttag_phone_shadow_does_not_print_a_second_copy) {
    floatingText_t saved_texts[MAX_FLOATING_TEXTS];
    refExport_t const saved_re = re;
    viewDef_t const saved_view = cl.viewDef;
    uint32_t const player = cl.playerstate.number;
    font_t const *saved_font = cl.fonts[1];
    int const old_shadow = Cvar_Integer("cl_texttag_shadow_x", 3);
    floatingText_t const stationary = {
        .active = true, .font = 1, .permanent = true, .is_texttag = true,
        .text = "Name 10", .color = COLOR32_WHITE,
        .visible_clients = 1u, .attached_entity = UINT32_MAX
    };
    memcpy(saved_texts, tents.texts, sizeof(saved_texts));
    memset(tents.texts, 0, sizeof(tents.texts));
    cl.playerstate.number = 0;
    cl.fonts[1] = (font_t const *)&saved_view;
    memset(&cl.viewDef, 0, sizeof(cl.viewDef));
    cl.viewDef.viewProjectionMatrix.v[15] = 1.0f;
    cl.viewDef.viewport = cl.viewDef.scissor = MAKE(rect_t, 0, 0, 1, 1);
    re.GetWindowSize = test_tag_window;
    re.DrawText = test_tag_capture;
    re.GetTextSize = NULL;
    float const old_width = CL_TestSwapCanvasWidth(UI_BASE_WIDTH);
    float const px = SCR_UICanvasWidth() / (float)test_tag_window().width;
    T_ASSERT(px > 0.0001f);
    float const py = UI_BASE_HEIGHT / (float)test_tag_window().height;
    FOR_LOOP(which, 8) {
        tents.texts[0] = stationary;
        Cvar_SetValue("cl_texttag_shadow_x", which == 1 ? 3 : which == 6 ? 12 : which == 7 ? -1 : 1);
        switch (which) {
        case 2: tents.texts[0].is_texttag = false; break;
        case 3: tents.texts[0].velocity_x = 0.1f; break;
        case 4: tents.texts[0].permanent = false; break;
        case 5: tents.texts[0].attached_entity = 0; break;
        }
        test_tag_draw_count = 0;
        CL_DrawTEnts();
        drawText_t const *a = &test_tag_draws[0], *b = &test_tag_draws[1];
        T_EQ(test_tag_draw_count, 2u);
        fprintf(stderr, "TAGOFFSET case=%u width=%.3f requested=%d dx=%.3f dy=%.3f\n",
                which, SCR_UICanvasWidth(), Cvar_Integer("cl_texttag_shadow_x", 3),
                (a->rect.x - b->rect.x) / px, (a->rect.y - b->rect.y) / py);
        T_FEQ(a->rect.x - b->rect.x, (which == 0 || which == 7 ? 1.0f : 3.0f) * px, 0.00001f);
        T_FEQ(a->rect.y - b->rect.y, py, 0.00001f);
        T_ASSERT((a->flags & DRAW_TEXT_FIXED_COLOR) && !(b->flags & DRAW_TEXT_FIXED_COLOR));
    }
    CL_TestSwapCanvasWidth(old_width);
    Cvar_SetValue("cl_texttag_shadow_x", old_shadow);
    re = saved_re;
    cl.viewDef = saved_view;
    cl.fonts[1] = saved_font;
    cl.playerstate.number = player;
    memcpy(tents.texts, saved_texts, sizeof(saved_texts));
}

TEST(client_tent, texttag_updates_keep_identity_and_ignore_stale_removal) {
    uint8_t buf[256];
    char label[128];
    sizeBuf_t sb = { .data = buf, .maxsize = sizeof(buf) };
    floatingText_t saved_texts[MAX_FLOATING_TEXTS];
    vec3_t const pos = { 12.0f, 34.0f, 56.0f };
    uint32_t const old_time = cl.time;

    memcpy(saved_texts, tents.texts, sizeof(saved_texts));
    memset(tents.texts, 0, sizeof(tents.texts));
    cl.time = 400;
    memset(label, 'A', 124);
    memcpy(label + 124, "尾", 4);
    MSG_WriteByte(&sb, TE_TEXT_TAG);
    MSG_WriteShort(&sb, 4);
    MSG_WriteLong(&sb, 19);
    MSG_WriteByte(&sb, 1);
    MSG_WriteLong(&sb, 3);
    MSG_WritePos(&sb, &pos);
    MSG_WriteLong(&sb, -1);
    MSG_WriteFloat(&sb, 40.0f);
    MSG_WriteString(&sb, label);
    MSG_WriteLong(&sb, (int32_t)0xff0000ffu);
    MSG_WriteShort(&sb, 2);
    MSG_WriteLong(&sb, 2000);
    MSG_WriteLong(&sb, 1000);
    MSG_WriteFloat(&sb, 0.0f);
    MSG_WriteFloat(&sb, 0.03f);
    MSG_WriteByte(&sb, 0);
    CL_ParseTEnt(&sb);
    T_EQ(sb.readcount, sb.cursize);
    T_ASSERT(tents.texts[0].active);
    T_ASSERT(tents.texts[0].is_texttag);
    T_EQ(tents.texts[0].texttag_id, 4u);
    T_EQ(tents.texts[0].texttag_generation, 19u);
    T_STREQ(tents.texts[0].text, label);
    T_EQ(tents.texts[0].visible_clients, 3u);
    T_EQ(tents.texts[0].attached_entity, UINT32_MAX);
    T_FEQ(tents.texts[0].height_offset, 40.0f, 0.001f);
    T_EQ(tents.texts[0].lifetime, 2000u);
    T_EQ(tents.texts[0].fade_start, 1000u);
    T_FEQ(tents.texts[0].velocity_y, 0.03f, 0.0001f);
    T_EQ(tents.texts[0].starttime, 400u);

    sb.cursize = sb.readcount = 0;
    MSG_WriteByte(&sb, TE_TEXT_TAG_STYLE);
    MSG_WriteShort(&sb, 4); MSG_WriteLong(&sb, 19);
    MSG_WriteByte(&sb, TE_TEXT_TAG_STYLE_ACTIVE | TE_TEXT_TAG_STYLE_SHADOW | TE_TEXT_TAG_STYLE_BACKGROUND);
    MSG_WriteByte(&sb, 1); MSG_WriteByte(&sb, 2); MSG_WriteByte(&sb, 2); MSG_WriteByte(&sb, 2);
    MSG_WriteFloat(&sb, 300.0f); MSG_WriteFloat(&sb, 90.0f);
    /* Wire bytes are the channel-permuted form of game-side RGBA values. */
    MSG_WriteLong(&sb, (int32_t)0xff204080u); MSG_WriteLong(&sb, (int32_t)0xff101020u);
    MSG_WriteShort(&sb, 12);
    MSG_WriteFloat(&sb, 8.0f); MSG_WriteFloat(&sb, 6.0f);
    MSG_WriteFloat(&sb, 1.0f); MSG_WriteFloat(&sb, -2.0f);
    MSG_WriteFloat(&sb, 14.0f); MSG_WriteFloat(&sb, 20.0f); MSG_WriteFloat(&sb, 30.0f);
    FOR_LOOP(i, 4) { MSG_WriteShort(&sb, i == 1 ? 13 : 0); MSG_WriteShort(&sb, i); MSG_WriteShort(&sb, -i); }
    CL_ParseTEnt(&sb);
    T_ASSERT(tents.texts[0].style.active);
    T_EQ(tents.texts[0].style.background_image, 12u);
    T_EQ(tents.texts[0].style.edge_image[1], 13u);
    T_EQ(tents.texts[0].style.background_color.r, 0x80u);
    T_EQ(tents.texts[0].style.background_color.g, 0x40u);
    T_EQ(tents.texts[0].style.background_color.b, 0x20u);
    T_EQ(tents.texts[0].style.background_color.a, 0xffu);
    T_EQ(tents.texts[0].style.edge_color.r, 0x20u);
    T_EQ(tents.texts[0].style.edge_color.g, 0x10u);
    T_EQ(tents.texts[0].style.edge_color.b, 0x10u);
    T_EQ(tents.texts[0].style.edge_color.a, 0xffu);
    T_FEQ(tents.texts[0].style.gravity, 14.0f, 0.0001f);
    T_EQ(tents.texts[0].style.align_h, 1u);

    sb.cursize = sb.readcount = 0;
    cl.time = 750;
    MSG_WriteByte(&sb, TE_TEXT_TAG);
    MSG_WriteShort(&sb, 4);
    MSG_WriteLong(&sb, 19);
    MSG_WriteByte(&sb, 1);
    MSG_WriteLong(&sb, 1);
    MSG_WritePos(&sb, &pos);
    MSG_WriteLong(&sb, -1);
    MSG_WriteFloat(&sb, 40.0f);
    MSG_WriteString(&sb, "updated");
    MSG_WriteLong(&sb, (int32_t)0xff0000ffu);
    MSG_WriteShort(&sb, 2);
    MSG_WriteLong(&sb, 2000);
    MSG_WriteLong(&sb, 1000);
    MSG_WriteFloat(&sb, 0.0f);
    MSG_WriteFloat(&sb, 0.03f);
    MSG_WriteByte(&sb, 0);
    CL_ParseTEnt(&sb);
    T_EQ(tents.texts[0].starttime, 400u);
    T_ASSERT(tents.texts[0].style.active); /* Legacy base updates preserve same-generation styling. */
    T_EQ(tents.texts[0].style.background_image, 12u);
    T_STREQ(tents.texts[0].text, "updated");

    sb.cursize = sb.readcount = 0;
    MSG_WriteByte(&sb, TE_TEXT_TAG);
    MSG_WriteShort(&sb, 4);
    MSG_WriteLong(&sb, 18);
    MSG_WriteByte(&sb, 0);
    CL_ParseTEnt(&sb);
    T_ASSERT(tents.texts[0].active);

    sb.cursize = sb.readcount = 0;
    MSG_WriteByte(&sb, TE_TEXT_TAG_STYLE);
    MSG_WriteShort(&sb, 4); MSG_WriteLong(&sb, 18);
    MSG_WriteByte(&sb, TE_TEXT_TAG_STYLE_ACTIVE);
    MSG_WriteByte(&sb, 0); MSG_WriteByte(&sb, 0); MSG_WriteByte(&sb, 0); MSG_WriteByte(&sb, 0);
    MSG_WriteFloat(&sb, 0); MSG_WriteFloat(&sb, 0); MSG_WriteLong(&sb, 0); MSG_WriteLong(&sb, 0);
    MSG_WriteShort(&sb, 0);
    MSG_WriteFloat(&sb, 0); MSG_WriteFloat(&sb, 0); MSG_WriteFloat(&sb, 0); MSG_WriteFloat(&sb, 0);
    MSG_WriteFloat(&sb, 0); MSG_WriteFloat(&sb, 0); MSG_WriteFloat(&sb, 0);
    FOR_LOOP(i, 4) { MSG_WriteShort(&sb, 0); MSG_WriteShort(&sb, 0); MSG_WriteShort(&sb, 0); }
    CL_ParseTEnt(&sb); /* stale generation must not overwrite live style */
    T_EQ(tents.texts[0].style.background_image, 12u);

    sb.cursize = sb.readcount = 0;
    MSG_WriteByte(&sb, TE_TEXT_TAG_STYLE);
    MSG_WriteShort(&sb, 4); MSG_WriteLong(&sb, 19); MSG_WriteByte(&sb, TE_TEXT_TAG_STYLE_ACTIVE);
    CL_ParseTEnt(&sb);
    T_EQ(sb.readcount, sb.cursize); /* Truncated data is rejected without partial application. */
    T_EQ(tents.texts[0].style.background_image, 12u);

    sb.cursize = sb.readcount = 0;
    test_write_text_tag_style(&sb, 99, 19, TE_TEXT_TAG_STYLE_ACTIVE, 10.0f, 4);
    CL_ParseTEnt(&sb); /* Unknown ids are consumed and ignored. */
    T_EQ(tents.texts[0].style.background_image, 12u);

    sb.cursize = sb.readcount = 0;
    test_write_text_tag_style(&sb, 4, 19, TE_TEXT_TAG_STYLE_ACTIVE, NAN, 4);
    CL_ParseTEnt(&sb); /* Non-finite dimensions are rejected. */
    T_FEQ(tents.texts[0].style.max_width, 300.0f, 0.001f);

    sb.cursize = sb.readcount = 0;
    test_write_text_tag_style(&sb, 4, 19, TE_TEXT_TAG_STYLE_ACTIVE, 5000.0f, MAX_IMAGES);
    CL_ParseTEnt(&sb); /* Out-of-range dimensions and image ids are rejected. */
    T_FEQ(tents.texts[0].style.max_width, 300.0f, 0.001f);

    sb.cursize = sb.readcount = 0;
    MSG_WriteByte(&sb, TE_TEXT_TAG);
    MSG_WriteShort(&sb, 4);
    MSG_WriteLong(&sb, 19);
    MSG_WriteByte(&sb, 0);
    CL_ParseTEnt(&sb);
    T_ASSERT(!tents.texts[0].active);
    T_ASSERT(!tents.texts[0].style.active);

    sb.cursize = sb.readcount = 0;
    MSG_WriteByte(&sb, TE_TEXT_TAG);
    MSG_WriteShort(&sb, 4); MSG_WriteLong(&sb, 20); MSG_WriteByte(&sb, 1);
    MSG_WriteLong(&sb, 1); MSG_WritePos(&sb, &pos); MSG_WriteLong(&sb, -1);
    MSG_WriteFloat(&sb, 0.0f); MSG_WriteString(&sb, "next"); MSG_WriteLong(&sb, (int32_t)0xffffffffu);
    MSG_WriteShort(&sb, 2); MSG_WriteLong(&sb, 0); MSG_WriteLong(&sb, 0);
    MSG_WriteFloat(&sb, 0); MSG_WriteFloat(&sb, 0); MSG_WriteByte(&sb, 1);
    CL_ParseTEnt(&sb);
    T_EQ(tents.texts[0].texttag_generation, 20u);
    T_ASSERT(!tents.texts[0].style.active); /* Reused ids start without stale style. */

    memcpy(tents.texts, saved_texts, sizeof(saved_texts));
    cl.time = old_time;
}

TEST(client_tent, texttag_style_snapshot_changes_real_rendering) {
    floatingText_t saved_texts[MAX_FLOATING_TEXTS];
    refExport_t const saved_re = re;
    viewDef_t const saved_view = cl.viewDef;
    uint32_t const player = cl.playerstate.number;
    font_t const *saved_font = cl.fonts[1];
    texture_t const *saved_pic = cl.pics[1];
    memcpy(saved_texts, tents.texts, sizeof(saved_texts));
    memset(tents.texts, 0, sizeof(tents.texts));
    cl.playerstate.number = 0;
    cl.fonts[1] = (font_t const *)&saved_view;
    cl.pics[1] = (texture_t *)&saved_view;
    memset(&cl.viewDef, 0, sizeof(cl.viewDef));
    cl.viewDef.viewProjectionMatrix.v[15] = 1.0f;
    cl.viewDef.viewport = cl.viewDef.scissor = MAKE(rect_t, 0, 0, 1, 1);
    re.GetWindowSize = test_tag_window;
    re.DrawText = test_tag_capture;
    re.DrawImageEx = test_tag_image_capture;
    re.GetTextSize = NULL;
    tents.texts[0] = MAKE(floatingText_t, .active = true, .font = 1, .is_texttag = true,
        .texttag_id = 4, .texttag_generation = 19, .permanent = false,
        .text = "styled", .color = COLOR32_WHITE, .visible_clients = 1u,
        .attached_entity = UINT32_MAX,
        .style = MAKE(textTagStyle_t, .active = true,
            .flags = TE_TEXT_TAG_STYLE_ACTIVE | TE_TEXT_TAG_STYLE_BACKGROUND,
            .background_image = 1, .max_width = 180.0f, .max_height = 60.0f,
            .background_color = COLOR32_WHITE));
    test_tag_draw_count = test_tag_image_draw_count = 0;
    CL_DrawTEnts();
    T_EQ(test_tag_draw_count, 1u); /* Shadow flag is clear in this snapshot. */
    T_EQ(test_tag_image_draw_count, 1u);
    T_ASSERT(test_tag_draws[0].flags & DRAW_CLIP);
    T_FEQ(test_tag_draws[0].rect.w, 180.0f, 0.001f);
    re = saved_re;
    cl.viewDef = saved_view;
    cl.fonts[1] = saved_font;
    cl.pics[1] = saved_pic;
    cl.playerstate.number = player;
    memcpy(tents.texts, saved_texts, sizeof(saved_texts));
}

/* The client is a pure courier for terrain-deformation events: it decodes the game's field order and hands
 * the descriptor to the renderer. The byte layout here mirrors G_SendTerrainDeformation in the WC3 game. */
TEST(client_tent, terrain_deform_temp_events_reach_the_renderer_intact) {
    uint8_t buf[256];
    sizeBuf_t sb = { .data = buf, .maxsize = sizeof(buf) };
    refExport_t api = re;

    re.StartTerrainDeformation = test_start_deform;
    re.StopTerrainDeformation = test_stop_deform;
    re.StopAllTerrainDeformations = test_stop_all_deforms;
    test_deform_starts = test_deform_stop_alls = 0;

    MSG_WriteByte(&sb, TE_TERRAIN_DEFORM);
    MSG_WriteLong(&sb, 41);
    MSG_WriteByte(&sb, TERRAIN_DEFORM_RIPPLE);
    FOR_LOOP(i, TERRAIN_DEFORM_FLOATS) MSG_WriteFloat(&sb, 10.0f + i);
    MSG_WriteLong(&sb, 1800);
    MSG_WriteLong(&sb, 3);
    MSG_WriteLong(&sb, 200);
    MSG_WriteByte(&sb, TERRAIN_DEFORM_LIMIT_NEGATIVE);
    MSG_WriteByte(&sb, TE_TERRAIN_DEFORM_STOP);
    MSG_WriteLong(&sb, 41);
    MSG_WriteLong(&sb, 300);
    MSG_WriteByte(&sb, TE_TERRAIN_DEFORM_STOP_ALL);
    FOR_LOOP(i, 3) CL_ParseTEnt(&sb);

    T_EQ(test_deform_starts, 1);
    T_EQ(test_deform.id, 41);
    T_EQ(test_deform.type, TERRAIN_DEFORM_RIPPLE);
    FOR_LOOP(i, TERRAIN_DEFORM_FLOATS) T_FEQ(test_deform.data[i], 10.0f + i, 0.001f);
    T_EQ(test_deform.duration_ms, 1800);
    T_EQ(test_deform.count, 3);
    T_EQ(test_deform.update_ms, 200);
    T_EQ(test_deform.flags, TERRAIN_DEFORM_LIMIT_NEGATIVE);
    T_EQ(test_deform_stop_id, 41);
    T_EQ(test_deform_stop_fade, 300);
    T_EQ(test_deform_stop_alls, 1);
    T_EQ(sb.readcount, sb.cursize);
    re = api;
}

static void CL_TestReceiveIndicatorEvent(uint32_t entity, uint32_t packed, bool glow) {
    uint8_t bytes[16];
    sizeBuf_t msg = { .data = bytes, .maxsize = sizeof(bytes) };
    MSG_WriteByte(&msg, TE_ENTITY_INDICATOR);
    MSG_WriteLong(&msg, glow ? -(int32_t)entity : (int32_t)entity);
    MSG_WriteLong(&msg, (int32_t)packed);
    CL_ParseTEnt(&msg);
    T_EQ(msg.readcount, msg.cursize);
}

static void CL_TestReceiveIndicator(uint32_t entity, uint32_t packed) {
    CL_TestReceiveIndicatorEvent(entity, packed, false);
}

TEST(client_tent, indicator_lookup_preserves_flash_events_and_hash_collisions) {
    entityIndicator_t saved[MAX_ENTITY_INDICATORS];
    uint32_t const saved_time = cl.time;
    renderEntity_t ent = { 0 };

    memcpy(saved, tents.indicators, sizeof(saved));
    memset(tents.indicators, 0, sizeof(tents.indicators));
    indicator_lookup.valid = false;
    cl.time = 1000;
    /* The identifiers collide in the power-of-two lookup. */
    CL_TestReceiveIndicator(65, 0xff030201u);
    CL_TestReceiveIndicator(129, 0xff060504u);
    CL_TestReceiveIndicator(193, 0xff090807u);
    ent.number = 129;
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 4);
    T_EQ(ent.indicator.g, 5);
    T_EQ(ent.indicator.b, 6);
    T_EQ(ent.indicator.a, 255);
    ent = (renderEntity_t){ .number = 65 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 1);
    ent = (renderEntity_t){ .number = 193 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 7);
    ent = (renderEntity_t){ .number = 999 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.a, 0);

    cl.time = 1249;
    ent = (renderEntity_t){ .number = 129 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.a, 255);
    cl.time = 1250;
    ent = (renderEntity_t){ .number = 129 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.a, 0);
    cl.time = 1500;
    ent = (renderEntity_t){ .number = 129 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 4);
    /* Same-timestamp updates must invalidate the index and restart the flash. */
    CL_TestReceiveIndicator(129, 0xff0c0b0au);
    ent = (renderEntity_t){ .number = 129 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 10);
    CL_TestReceiveIndicator(129, 0u); /* alpha-zero cancels the effect */
    ent = (renderEntity_t){ .number = 129 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.a, 0);
    ent = (renderEntity_t){ .number = 65 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 1);
    cl.time = 2000;
    ent = (renderEntity_t){ .number = 65 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.a, 0);
    T_ASSERT(!tents.indicators[0].active);
    T_EQ(indicator_lookup.count, 0);

    memcpy(tents.indicators, saved, sizeof(saved));
    indicator_lookup.valid = false;
    cl.time = saved_time;
}

TEST(client_tent, glow_indicator_matches_both_ring_flash_windows) {
    uint8_t saved_tents[sizeof(tents)];
    __typeof__(indicator_lookup) saved_lookup = indicator_lookup;
    uint32_t const saved_time = cl.time;
    renderEntity_t ent;

    memcpy(saved_tents, &tents, sizeof(tents));
    memset(tents.indicators, 0, sizeof(tents.indicators));
    indicator_lookup.valid = false;
    cl.time = 1000;
    CL_TestReceiveIndicatorEvent(42, 0xff00ffffu, true);

    ent = (renderEntity_t){ .number = 42 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 255);
    T_EQ(ent.indicator.g, 255);
    T_EQ(ent.indicator.b, 0);
    T_FEQ(ent.glow, 0.12f, 0.001f);

    cl.time = 1250;
    ent = (renderEntity_t){ .number = 42 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.a, 0);
    T_FEQ(ent.glow, 0.0f, 0.001f);

    cl.time = 1500;
    ent = (renderEntity_t){ .number = 42 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.a, 255);
    T_FEQ(ent.glow, 0.12f, 0.001f);

    cl.time = 1750;
    ent = (renderEntity_t){ .number = 42 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.a, 0);
    T_FEQ(ent.glow, 0.0f, 0.001f);

    cl.time = 2000;
    ent = (renderEntity_t){ .number = 42 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.a, 0);
    T_FEQ(ent.glow, 0.0f, 0.001f);

    memcpy(&tents, saved_tents, sizeof(tents));
    indicator_lookup = saved_lookup;
    cl.time = saved_time;
}

TEST(client_tent, indicator_lookup_preserves_first_slot_and_oldest_replacement) {
    entityIndicator_t saved[MAX_ENTITY_INDICATORS];
    uint32_t const saved_time = cl.time;
    renderEntity_t ent = { 0 };

    memcpy(saved, tents.indicators, sizeof(saved));
    memset(tents.indicators, 0, sizeof(tents.indicators));
    indicator_lookup.valid = false;
    cl.time = 2000;
    FOR_LOOP(i, MAX_ENTITY_INDICATORS) {
        tents.indicators[i] = (entityIndicator_t){
            .active = true, .entity = i + 1,
            .color = { (uint8_t)(i + 1), 0, 0, 255 },
            .starttime = 1900 + i,
        };
    }
    /* A duplicate can exist if an earlier inactive slot was reused while
     * another slot still held that entity; the original scan chose first. */
    tents.indicators[7].entity = 1;
    ent.number = 1;
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 1);
    T_EQ(indicator_lookup.count, MAX_ENTITY_INDICATORS - 1);

    /* A full pool replaces the oldest slot and invalidates this timestamp. */
    CL_TestReceiveIndicator(1000, 0xff00bb00u);
    ent = (renderEntity_t){ .number = 1 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 8); /* duplicate still present at slot 7 */
    ent = (renderEntity_t){ .number = 1000 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.g, 187);
    CL_TestReceiveIndicator(1000, 0xff112233u);
    ent = (renderEntity_t){ .number = 1000 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 51);
    T_EQ(ent.indicator.g, 34);
    T_EQ(ent.indicator.b, 17);

    memcpy(tents.indicators, saved, sizeof(saved));
    indicator_lookup.valid = false;
    cl.time = saved_time;
}

TEST(client_tent, indicator_lookup_expires_across_time_wrap_and_clears_on_reset) {
    uint8_t saved_tents[sizeof(tents)];
    moveConfirmation_t saved_confs[MAX_CONFIRMATION_OBJECTS];
    uint32_t const saved_time = cl.time;
    renderEntity_t ent = { .number = 42 };

    memcpy(saved_tents, &tents, sizeof(tents));
    memcpy(saved_confs, cl_confs, sizeof(cl_confs));
    memset(tents.indicators, 0, sizeof(tents.indicators));
    indicator_lookup.valid = false;
    tents.indicators[0] = (entityIndicator_t){
        .active = true, .entity = 42, .color = { 8, 7, 6, 255 },
        .starttime = UINT32_MAX - 100u,
    };
    cl.time = 100;
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 8);
    cl.time = 900; /* 1,001 ms after start, modulo uint32_t */
    ent.indicator = (color32_t){ 0 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.a, 0);
    T_EQ(indicator_lookup.count, 0);
    CL_TestReceiveIndicator(42, 0xff070605u);
    ent.indicator = (color32_t){ 0 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.r, 5);
    CL_ClearTEnts();
    ent.indicator = (color32_t){ 0 };
    CL_ApplyIndicator(&ent);
    T_EQ(ent.indicator.a, 0);
    T_EQ(indicator_lookup.count, 0);

    memcpy(&tents, saved_tents, sizeof(tents));
    memcpy(cl_confs, saved_confs, sizeof(cl_confs));
    indicator_lookup.valid = false;
    cl.time = saved_time;
}
#endif

void CL_ApplyIndicator(renderEntity_t *ent) {
    uint32_t slot;
    entityIndicator_t const *indicator;

    if (!ent) return;
    ent->glow = 0.0f;
    if (!ent->number) return;
    CL_BuildIndicatorLookup();
    if (!indicator_lookup.count) return;
    slot = CL_IndicatorHash(ent->number);
    while (indicator_lookup.slots[slot]) {
        indicator = &tents.indicators[indicator_lookup.slots[slot] - 1];
        if (indicator->entity == ent->number) {
            uint32_t const age = cl.time - indicator->starttime;
            if (age % ENTITY_INDICATOR_PERIOD < ENTITY_INDICATOR_ON_TIME) {
                ent->indicator = indicator->color;
                if (indicator->glow) ent->glow = 0.12f;
            }
            return;
        }
        slot = (slot + 1) & (ENTITY_INDICATOR_LOOKUP_SIZE - 1);
    }
}

void CL_ClearTEnts(void) {
    memset(&tents, 0, sizeof(tents));
    memset(cl_confs, 0, sizeof(cl_confs));
    indicator_lookup.valid = false;
}

void CL_AddTEnts(void) {
    CL_AddConfirmations();
    CL_AddMissiles();
    CL_AddSpellImpacts();
}
