#ifndef SC2_USERDATA_H
#define SC2_USERDATA_H

#include <limits.h>
#include <stdio.h>
#include "common/tinyxml.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    cstring_t name;
    sc2UserDataTypeId_t id;
} sc2UserDataTypeName_t;

static sc2UserDataTypeName_t const sc2_userdata_type_names[] = {
    { "AbilCmd", SC2_USERDATA_ABILCMD }, { "Actor", SC2_USERDATA_ACTOR },
    { "Color", SC2_USERDATA_COLOR }, { "Compare", SC2_USERDATA_COMPARE },
    { "Fixed", SC2_USERDATA_FIXED }, { "GameLink", SC2_USERDATA_GAMELINK },
    { "Image", SC2_USERDATA_IMAGE }, { "Int", SC2_USERDATA_INT },
    { "Model", SC2_USERDATA_MODEL }, { "Movie", SC2_USERDATA_MOVIE },
    { "Sound", SC2_USERDATA_SOUND }, { "String", SC2_USERDATA_STRING },
    { "Text", SC2_USERDATA_TEXT }, { "Unit", SC2_USERDATA_UNIT },
    { "Upgrade", SC2_USERDATA_UPGRADE }, { "User", SC2_USERDATA_USER },
};

/* Galaxy UserData returns the declared type's zero value for a sparse slot. */
static cstring_t sc2_userdata_typed_default(cstring_t type_name) {
    if (!type_name) return NULL;
    if (!strcasecmp(type_name, "User")) return "|";
    if (!strcasecmp(type_name, "AbilCmd")) return "|0";
    if (!strcasecmp(type_name, "Int") || !strcasecmp(type_name, "Fixed") ||
        !strcasecmp(type_name, "Color") || !strcasecmp(type_name, "Compare")) return "0";
    if (!strcasecmp(type_name, "Actor") || !strcasecmp(type_name, "GameLink") ||
        !strcasecmp(type_name, "Image") || !strcasecmp(type_name, "Model") ||
        !strcasecmp(type_name, "Movie") || !strcasecmp(type_name, "Sound") ||
        !strcasecmp(type_name, "String") || !strcasecmp(type_name, "Text") ||
        !strcasecmp(type_name, "Unit") || !strcasecmp(type_name, "Upgrade")) return "";
    return NULL;
}
static bool sc2_userdata_reference_type(cstring_t reference,string_t out,size_t capacity) {
    if (!out || !capacity) return false;
    out[0]='\0';
    if (!reference || !*reference) return true;
    cstring_t separator=strchr(reference,';');
    if (!separator || separator==reference || (size_t)(separator-reference)>=capacity) return false;
    memcpy(out,reference,(size_t)(separator-reference)); out[separator-reference]='\0'; return true;
}
static bool sc2_userdata_reference_instance(cstring_t reference,string_t out,size_t capacity) {
    if (!out || !capacity) return false;
    out[0]='\0';
    if (!reference || !*reference) return true;
    cstring_t separator=strchr(reference,';');
    if (!separator || !separator[1] || strlen(separator+1)>=capacity) return false;
    snprintf(out,capacity,"%s",separator+1); return true;
}

typedef struct {
    char id[80];
    char type_name[24];
    uint32_t count;
    bool modifiable;
} sc2UserField_t;

typedef struct {
    uint32_t field_index, index;
    char *authored_value;
    char *override_value;
} sc2UserValue_t;

typedef struct {
    char id[128];
    sc2UserValue_t *values;
    uint32_t value_count, value_capacity;
} sc2UserInstance_t;

typedef struct {
    char id[64];
    sc2UserField_t *fields;
    uint32_t field_count, field_capacity;
    sc2UserInstance_t *instances;
    uint32_t instance_count, instance_capacity;
    sc2UserInstance_t empty_reference;
    bool empty_reference_created;
} sc2UserType_t;

typedef struct {
    sc2UserType_t *types;
    uint32_t type_count, type_capacity;
} sc2UserDataCatalog_t;

static bool sc2_userdata_reserve(void **items, uint32_t *capacity,
                                 uint32_t needed, size_t item_size) {
    if (needed <= *capacity) return true;
    if (!item_size || needed > SIZE_MAX / item_size) return false;
    uint32_t next = *capacity ? *capacity : 16;
    while (next < needed) {
        if (next > UINT32_MAX / 2) { next = needed; break; }
        next *= 2;
    }
    if (next > SIZE_MAX / item_size) return false;
    void *grown = realloc(*items, (size_t)next * item_size);
    if (!grown) return false;
    *items = grown;
    *capacity = next;
    return true;
}

static bool sc2_userdata_copy_attr(xmlNode *node, cstring_t name,
                                   string_t out, size_t size) {
    xmlChar *raw = node && name ? xmlGetProp(node, (xmlChar *)name) : NULL;
    if (!raw) {
        for (xmlNode *child = node ? node->children : NULL; child; child = child->next) {
            if (child->type == XML_ELEMENT_NODE &&
                !strcasecmp((cstring_t)child->name, name)) {
                raw = xmlGetProp(child, BAD_CAST "value");
                if (raw) break;
            }
        }
    }
    if (!raw) return false;
    size_t length = strlen((cstring_t)raw);
    if (length >= size) {
        fprintf(stderr, "SC2 UserData: %s attribute is %zu bytes; capacity is %zu\n",
                name, length, size - 1);
        xmlFree(raw);
        return false;
    }
    memcpy(out, raw, length + 1);
    xmlFree(raw);
    return true;
}

static char *sc2_userdata_attr(xmlNode *node, cstring_t name) {
    xmlChar *raw = node && name ? xmlGetProp(node, (xmlChar *)name) : NULL;
    if (!raw) {
        for (xmlNode *child = node ? node->children : NULL; child; child = child->next) {
            if (child->type == XML_ELEMENT_NODE &&
                !strcasecmp((cstring_t)child->name, name)) {
                return sc2_userdata_attr(child, "value");
            }
        }
        return NULL;
    }
    size_t length = strlen((cstring_t)raw);
    char *copy = malloc(length + 1);
    if (copy) memcpy(copy, raw, length + 1);
    xmlFree(raw);
    return copy;
}

static char *sc2_userdata_format(cstring_t a, cstring_t b, cstring_t c,
                                 unsigned parts) {
    size_t na = strlen(a ? a : ""), nb = strlen(b ? b : ""), nc = strlen(c ? c : "");
    if (na > SIZE_MAX - nb || na + nb > SIZE_MAX - nc || na + nb + nc > SIZE_MAX - 3) return NULL;
    size_t size = na + nb + nc + (parts - 1) + 1;
    char *value = malloc(size);
    if (!value) return NULL;
    if (parts == 2) snprintf(value, size, "%s|%s", a ? a : "", b ? b : "");
    else snprintf(value, size, "%s|%s|%s", a ? a : "", b ? b : "", c ? c : "");
    return value;
}

static sc2UserType_t *sc2_userdata_type(sc2UserDataCatalog_t *catalog,
                                         cstring_t id, bool create) {
    if (!catalog || !id || !*id) return NULL;
    for (uint32_t i = 0; i < catalog->type_count; i++)
        if (!strcasecmp(catalog->types[i].id, id)) return &catalog->types[i];
    if (!create || strlen(id) >= sizeof(catalog->types[0].id) ||
        catalog->type_count == UINT32_MAX ||
        !sc2_userdata_reserve((void **)&catalog->types, &catalog->type_capacity,
                              catalog->type_count + 1, sizeof(*catalog->types))) return NULL;
    sc2UserType_t *type = &catalog->types[catalog->type_count++];
    memset(type, 0, sizeof(*type));
    strcpy(type->id, id);
    return type;
}

static sc2UserInstance_t *sc2_userdata_instance(sc2UserType_t *type,
                                                 cstring_t id, bool create) {
    if (!type || !id) return NULL;
    if (!*id) {
        if (!type->empty_reference_created && create) {
            type->empty_reference_created = true;
            memset(&type->empty_reference, 0, sizeof(type->empty_reference));
        }
        return type->empty_reference_created ? &type->empty_reference : NULL;
    }
    for (uint32_t i = 0; i < type->instance_count; i++)
        if (!strcmp(type->instances[i].id, id)) return &type->instances[i];
    if (!create || strlen(id) >= sizeof(type->instances[0].id) ||
        type->instance_count == UINT32_MAX ||
        !sc2_userdata_reserve((void **)&type->instances, &type->instance_capacity,
                              type->instance_count + 1, sizeof(*type->instances))) return NULL;
    sc2UserInstance_t *instance = &type->instances[type->instance_count++];
    memset(instance, 0, sizeof(*instance));
    strcpy(instance->id, id);
    return instance;
}

static int32_t sc2_userdata_field_index(sc2UserType_t const *type, cstring_t id) {
    if (!type || !id) return -1;
    for (uint32_t i = 0; i < type->field_count; i++)
        if (!strcmp(type->fields[i].id, id)) return (int32_t)i;
    return -1;
}

static sc2UserField_t *sc2_userdata_field(sc2UserType_t *type,
                                           cstring_t id, bool create) {
    if (!type || !id || !*id) return NULL;
    int32_t found = sc2_userdata_field_index(type, id);
    if (found >= 0) return &type->fields[found];
    if (!create || strlen(id) >= sizeof(type->fields[0].id) ||
        type->field_count == UINT32_MAX ||
        !sc2_userdata_reserve((void **)&type->fields, &type->field_capacity,
                              type->field_count + 1, sizeof(*type->fields))) return NULL;
    sc2UserField_t *field = &type->fields[type->field_count++];
    memset(field, 0, sizeof(*field));
    strcpy(field->id, id);
    field->count = 1;
    return field;
}

static sc2UserValue_t *sc2_userdata_value(sc2UserType_t *type,
                                           sc2UserInstance_t *instance,
                                           uint32_t field_index, uint32_t index,
                                           bool create) {
    if (!type || !instance || field_index >= type->field_count ||
        index >= type->fields[field_index].count) return NULL;
    for (uint32_t i = 0; i < instance->value_count; i++)
        if (instance->values[i].field_index == field_index &&
            instance->values[i].index == index) return &instance->values[i];
    if (!create || instance->value_count == UINT32_MAX ||
        !sc2_userdata_reserve((void **)&instance->values, &instance->value_capacity,
                              instance->value_count + 1, sizeof(*instance->values))) return NULL;
    sc2UserValue_t *value = &instance->values[instance->value_count++];
    *value = (sc2UserValue_t){ .field_index = field_index, .index = index };
    return value;
}

static void sc2_userdata_set_authored(sc2UserValue_t *slot, char *value) {
    if (!slot) { free(value); return; }
    free(slot->authored_value);
    free(slot->override_value);
    slot->authored_value = value;
    slot->override_value = NULL;
}

static bool sc2_userdata_field_type(sc2UserType_t const *type, cstring_t field,
                                    int32_t *out) {
    int32_t index = sc2_userdata_field_index(type, field);
    if (index < 0) return false;
    cstring_t name = type->fields[index].type_name;
    for (uint32_t i = 0; i < sizeof(sc2_userdata_type_names) / sizeof(sc2_userdata_type_names[0]); i++)
        if (!strcasecmp(name, sc2_userdata_type_names[i].name)) {
            if (out) *out = (int32_t)sc2_userdata_type_names[i].id;
            return true;
        }
    return false;
}

static bool sc2_parse_userdata_doc(sc2UserDataCatalog_t *catalog, xmlDoc *doc) {
    xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL;
    if (!root) return true;
    bool success = true;
    for (xmlNode *node = root->children; node; node = node->next) {
        char id[64];
        if (node->type != XML_ELEMENT_NODE || strcasecmp((cstring_t)node->name, "CUser")) continue;
        if (!sc2_userdata_copy_attr(node, "id", id, sizeof(id))) { success = false; continue; }
        sc2UserType_t *type = sc2_userdata_type(catalog, id, true);
        if (!type) { success = false; continue; }
        for (xmlNode *child = node->children; child; child = child->next) {
            if (child->type != XML_ELEMENT_NODE) continue;
            if (!strcasecmp((cstring_t)child->name, "Fields")) {
                char field_id[80], type_name[24], count_text[24];
                if (!sc2_userdata_copy_attr(child, "Id", field_id, sizeof(field_id))) { success = false; continue; }
                sc2UserField_t *field = sc2_userdata_field(type, field_id, true);
                if (!field) { success = false; continue; }
                if (sc2_userdata_copy_attr(child, "Type", type_name, sizeof(type_name))) {
                    memcpy(field->type_name, type_name, sizeof(field->type_name));
                    field->type_name[sizeof(field->type_name) - 1] = '\0';
                }
                if (sc2_userdata_copy_attr(child, "Count", count_text, sizeof(count_text))) {
                    char *end = NULL;
                    unsigned long count = strtoul(count_text, &end, 10);
                    if (!end || *end || !count || count > UINT32_MAX) { success = false; continue; }
                    field->count = (uint32_t)count;
                }
                for (xmlNode *flag = child->children; flag; flag = flag->next) {
                    char index[32], value[32];
                    if (flag->type == XML_ELEMENT_NODE && !strcasecmp((cstring_t)flag->name, "Flags") &&
                        sc2_userdata_copy_attr(flag, "index", index, sizeof(index)) &&
                        !strcasecmp(index, "Modifiable") &&
                        sc2_userdata_copy_attr(flag, "value", value, sizeof(value)))
                        field->modifiable = atoi(value) != 0;
                }
            } else if (!strcasecmp((cstring_t)child->name, "Instances")) {
                char instance_id[128];
                if (!sc2_userdata_copy_attr(child, "Id", instance_id, sizeof(instance_id))) { success = false; continue; }
                sc2UserInstance_t *instance = sc2_userdata_instance(type, instance_id, true);
                if (!instance) { success = false; continue; }
                for (xmlNode *value_node = child->children; value_node; value_node = value_node->next) {
                    if (value_node->type != XML_ELEMENT_NODE) continue;
                    char field_id[80], index_text[32] = "0";
                    char *value = NULL;
                    cstring_t attr = (cstring_t)value_node->name;
                    if (!strcasecmp(attr, "User")) {
                        char user_type[128], user_instance[128];
                        if (sc2_userdata_copy_attr(value_node, "Type", user_type, sizeof(user_type)) &&
                            sc2_userdata_copy_attr(value_node, "Instance", user_instance, sizeof(user_instance)))
                            value = sc2_userdata_format(user_type, user_instance, NULL, 2);
                    } else if (!strcasecmp(attr, "AbilCmd")) {
                        char ability[128], command[32] = "0";
                        if (sc2_userdata_copy_attr(value_node, "Abil", ability, sizeof(ability))) {
                            (void)sc2_userdata_copy_attr(value_node, "Cmd", command, sizeof(command));
                            value = sc2_userdata_format(ability, command, NULL, 2);
                        }
                    } else if (!strcasecmp(attr, "Image")) {
                        char path[128] = "", edge[32] = "", attach[80] = "";
                        (void)sc2_userdata_copy_attr(value_node, "Image", path, sizeof(path));
                        (void)sc2_userdata_copy_attr(value_node, "Edge", edge, sizeof(edge));
                        (void)sc2_userdata_copy_attr(value_node, "Attach", attach, sizeof(attach));
                        value = sc2_userdata_format(path, edge, attach, 3);
                    } else value = sc2_userdata_attr(value_node, attr);
                    if (!value) continue;
                    for (xmlNode *field_node = value_node->children; field_node; field_node = field_node->next) {
                        if (field_node->type != XML_ELEMENT_NODE || strcasecmp((cstring_t)field_node->name, "Field")) continue;
                        if (!sc2_userdata_copy_attr(field_node, "Id", field_id, sizeof(field_id))) { success = false; continue; }
                        (void)sc2_userdata_copy_attr(field_node, "Index", index_text, sizeof(index_text));
                        char *end = NULL;
                        unsigned long index = strtoul(index_text, &end, 10);
                        int32_t field_index = sc2_userdata_field_index(type, field_id);
                        if (!end || *end || index > UINT32_MAX || field_index < 0 || index >= type->fields[field_index].count) {
                            fprintf(stderr, "SC2 UserData %s/%s.%s: invalid field index %s\n", id, instance_id, field_id, index_text);
                            success = false;
                            continue;
                        }
                        sc2UserValue_t *slot = sc2_userdata_value(type, instance, (uint32_t)field_index, (uint32_t)index, true);
                        if (!slot) { success = false; continue; }
                        sc2_userdata_set_authored(slot, strdup(value));
                        if (!slot->authored_value) success = false;
                    }
                    free(value);
                }
            }
        }
    }
    return success;
}

static void sc2_userdata_free(sc2UserDataCatalog_t *catalog) {
    if (!catalog) return;
    for (uint32_t t = 0; t < catalog->type_count; t++) {
        sc2UserType_t *type = &catalog->types[t];
        for (uint32_t i = 0; i < type->instance_count; i++) {
            sc2UserInstance_t *instance = &type->instances[i];
            for (uint32_t v = 0; v < instance->value_count; v++) {
                free(instance->values[v].authored_value);
                free(instance->values[v].override_value);
            }
            free(instance->values);
        }
        if (type->empty_reference_created) {
            for (uint32_t v = 0; v < type->empty_reference.value_count; v++) {
                free(type->empty_reference.values[v].authored_value);
                free(type->empty_reference.values[v].override_value);
            }
            free(type->empty_reference.values);
        }
        free(type->instances);
        free(type->fields);
    }
    free(catalog->types);
    *catalog = (sc2UserDataCatalog_t){0};
}

#endif
