/* The Planets state names a cutscene. Its active camera belongs to the
 * model actor, whose file is inherited from the UIGlue catalog template. */
#include "menu_local.h"
#include "menu_background.h"
#include "common/tinyxml.h"
#include <math.h>
#include <stdlib.h>

typedef struct {
    char cutscene[MAX_PATHLEN], model[128], light_id[128], path[MAX_PATHLEN];
    environLight_t *lights;
} sc2BackgroundLookup_t;

static cstring_t SC2_BackgroundAttr(xmlNode *node, cstring_t key) {
    return node ? (cstring_t)xmlGetProp(node, BAD_CAST key) : NULL;
}

static xmlNode *SC2_BackgroundNode(xmlNode *node, cstring_t tag, cstring_t key, cstring_t value) {
    for (; node; node = node->next) {
        if (node->type != XML_ELEMENT_NODE) continue;
        if (!strcasecmp((cstring_t)node->name, tag)) {
            cstring_t attr = key ? SC2_BackgroundAttr(node, key) : NULL;
            if (!key || (attr && (!value || !strcasecmp(attr, value)))) return node;
        }
        xmlNode *child = SC2_BackgroundNode(node->children, tag, key, value);
        if (child) return child;
    }
    return NULL;
}

static bool SC2_BackgroundReadVector(xmlNode *node, cstring_t key, vec3_t *value) {
    xmlChar *text = node ? xmlGetProp(node, BAD_CAST key) : NULL;
    xmlNode *child = NULL;
    if (!text && node) {
        child = SC2_BackgroundNode(node->children, key, NULL, NULL);
        text = child ? xmlGetProp(child, BAD_CAST "value") : NULL;
    }
    if (!text) return false;
    cstring_t cursor = (cstring_t)text;
    float components[3];
    bool valid = true;
    FOR_LOOP(i, 3) {
        char *end;
        components[i] = strtof(cursor, &end);
        if (end == cursor || !isfinite(components[i])) { valid = false; break; }
        cursor = end;
        while (*cursor == ' ' || *cursor == '\t') cursor++;
        if (i < 2) {
            if (*cursor != ',') { valid = false; break; }
            cursor++;
        }
    }
    while (*cursor == ' ' || *cursor == '\t') cursor++;
    if (*cursor) valid = false;
    if (valid) *value = (vec3_t){ components[0], components[1], components[2] };
    xmlFree(text);
    return valid;
}

static bool SC2_BackgroundReadFloat(xmlNode *node, cstring_t key, float *value) {
    xmlChar *text = node ? xmlGetProp(node, BAD_CAST key) : NULL;
    if (!text && node) {
        xmlNode *child = SC2_BackgroundNode(node->children, key, NULL, NULL);
        text = child ? xmlGetProp(child, BAD_CAST "value") : NULL;
    }
    if (!text) return false;
    char *end;
    float result = strtof((cstring_t)text, &end);
    while (*end == ' ' || *end == '\t') end++;
    bool valid = end != (cstring_t)text && !*end && isfinite(result);
    if (valid) *value = result;
    xmlFree(text);
    return valid;
}

static void SC2_ReadLayout(handle_t data, uint32_t size, void *userdata) {
    sc2BackgroundLookup_t *lookup = userdata;
    xmlDoc *doc = xmlParseMemory(data, size);
    xmlNode *state = doc ? SC2_BackgroundNode(xmlDocGetRootElement(doc), "State", "name", "Planets") : NULL;
    xmlNode *when = state ? SC2_BackgroundNode(state->children, "When", "ActiveCutscene", NULL) : NULL;
    cstring_t file = SC2_BackgroundAttr(when, "ActiveCutscene");
    if (file && strlen(file) < sizeof(lookup->cutscene)) strcpy(lookup->cutscene, file);
    xmlFreeDoc(doc);
}

static void SC2_ReadCutscene(handle_t data, uint32_t size, void *userdata) {
    sc2BackgroundLookup_t *lookup = userdata;
    xmlDoc *doc = xmlParseMemory(data, size);
    xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL;
    xmlNode *camera = SC2_BackgroundNode(root, "CCutsceneElementActiveCamera", "objectGuid", NULL);
    cstring_t guid = SC2_BackgroundAttr(camera, "objectGuid");
    xmlNode *actor = guid ? SC2_BackgroundNode(root, "CCutsceneNodeActor", "guid", guid) : NULL;
    cstring_t model = SC2_BackgroundAttr(actor, "modelLink");
    if (model && strlen(model) < sizeof(lookup->model)) strcpy(lookup->model, model);
    if (lookup->lights) {
        xmlNode *active = SC2_BackgroundNode(root, "CCutsceneElementActiveLight", "lightID", NULL);
        cstring_t light_id = SC2_BackgroundAttr(active, "lightID");
        if (light_id && strlen(light_id) < sizeof(lookup->light_id)) strcpy(lookup->light_id, light_id);
    }
    xmlFreeDoc(doc);
}

static void SC2_ReadLightData(handle_t data, uint32_t size, void *userdata) {
    sc2BackgroundLookup_t *lookup = userdata;
    static cstring_t const names[] = { "Key", "Fill", "Back" };
    if (!lookup->lights || !lookup->light_id[0]) return;
    xmlDoc *doc = xmlParseMemory(data, size);
    xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL;
    xmlNode *entry = SC2_BackgroundNode(root, "CLight", "id", lookup->light_id);
    xmlNode *tod = SC2_BackgroundNode(entry ? entry->children : NULL, "ToDInfoArray", "index", "0");
    environLight_t result[3] = {0};
    vec3_t ambient;
    bool valid = tod && SC2_BackgroundReadVector(tod, "AmbientColor", &ambient);
    if (valid) {
        xmlNode *hdr = SC2_BackgroundNode(tod->children, "Param", "index", "HDRSpecMultiplier");
        float spec_gain = 1;
        if (hdr && !SC2_BackgroundReadFloat(hdr, "value", &spec_gain)) valid = false;
        FOR_LOOP(i, 3) {
            xmlNode *directional = SC2_BackgroundNode(tod->children, "DirectionalLight", "index", names[i]);
            if (!directional) continue;
            environLight_t *light = &result[i];
            bool parsed = SC2_BackgroundReadVector(directional, "Direction", &light->dir) &&
                SC2_BackgroundReadVector(directional, "Color", &light->color) &&
                SC2_BackgroundReadFloat(directional, "ColorMultiplier", &light->intensity);
            if (!parsed) {
                if (i == 0) valid = false;
                continue;
            }
            light->dir = Vector3_unm(&light->dir);
            vec3_t specular;
            float intensity;
            if (SC2_BackgroundReadVector(directional, "SpecularColor", &specular) &&
                SC2_BackgroundReadFloat(directional, "SpecColorMultiplier", &intensity))
                light->specular = Vector3_scale(&specular, intensity * spec_gain);
            if (i == 0) {
                light->ambient = ambient;
                light->ambient_intensity = 1.0f;
            }
            light->type = 1; /* R_MODEL_LIGHT_DIRECT */
            light->valid = true;
        }
    }
    if (valid && result[0].valid) {
        memcpy(lookup->lights, result, sizeof(result));
        lookup->lights[0].next = lookup->lights[1].valid ? &lookup->lights[1] :
                                 lookup->lights[2].valid ? &lookup->lights[2] : NULL;
        lookup->lights[1].next = lookup->lights[2].valid ? &lookup->lights[2] : NULL;
        lookup->lights[2].next = NULL;
    }
    xmlFreeDoc(doc);
}

/* Resolve the model's own file first, then its parents. The data token
 * always expands to the leaf ID, even when the path comes from a parent. */
static void SC2_ReadModelData(handle_t data, uint32_t size, void *userdata) {
    sc2BackgroundLookup_t *lookup = userdata;
    xmlDoc *doc = xmlParseMemory(data, size);
    xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL;
    cstring_t id = lookup->model;
    for (unsigned depth = 0; id && depth < 16; ++depth) {
        xmlNode *entry = SC2_BackgroundNode(root, "CModel", "id", id);
        if (!entry) break;
        xmlNode *model = SC2_BackgroundNode(entry->children, "Model", "value", NULL);
        cstring_t value = SC2_BackgroundAttr(model, "value");
        if (!value) {
            id = SC2_BackgroundAttr(entry, "parent");
            continue;
        }
        size_t used = 0;
        while (*value) {
            bool token = !strncmp(value, "##id##", 6);
            size_t length = token ? strlen(lookup->model) : 1;
            if (used + length >= sizeof(lookup->path)) { used = 0; break; }
            memcpy(lookup->path + used, token ? lookup->model : value, length);
            value += token ? 6 : 1;
            used += length;
        }
        lookup->path[used] = 0;
        break;
    }
    xmlFreeDoc(doc);
}

bool SC2_RetailBackgroundPath(char *path, size_t capacity, environLight_t *lights) {
    sc2BackgroundLookup_t lookup = { .lights = lights };
    if (!path || !capacity || !mi.FS_ReadFileAll) return false;
    if (lights) memset(lights, 0, sizeof(*lights) * 3);
    mi.FS_ReadFileAll("UI/Layout/Glue/ScreenBackgroundSC2.SC2Layout", SC2_ReadLayout, &lookup);
    if (!lookup.cutscene[0]) return false;
    mi.FS_ReadFileAll(lookup.cutscene, SC2_ReadCutscene, &lookup);
    if (!lookup.model[0]) return false;
    mi.FS_ReadFileAll("GameData/ModelData.xml", SC2_ReadModelData, &lookup);
    if (!lookup.path[0] || strlen(lookup.path) >= capacity) return false;
    if (lights) {
        if (!lookup.light_id[0]) return false;
        mi.FS_ReadFileAll("GameData/LightData.xml", SC2_ReadLightData, &lookup);
        if (!lights[0].valid) return false;
    }
    strcpy(path, lookup.path);
    return true;
}
