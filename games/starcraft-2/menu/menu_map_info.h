/* Small menu metadata snapshot from a map's localized strings. */
#ifndef sc2_menu_map_info_h
#define sc2_menu_map_info_h
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "client/menu.h"
#include "../common/sc2_map.h"
#include "common/tinyxml.h"

typedef struct {
    char title[128], description[256], tileset[64];
    int width, height;
} sc2MenuMapInfo_t;

static inline void SC2_MenuMapInfoCopy(char *out, size_t capacity, cstring_t value, cstring_t end) {
    while (value < end && (*value == ' ' || *value == '\t' || *value == '\r' || *value == '\n')) value++;
    while (end > value && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n')) end--;
    size_t written = 0;
    while (value < end && written + 1 < capacity) {
        if (*value == '<') {
            cstring_t close = memchr(value, '>', (size_t)(end - value));
            if (close) {
                if (close - value == 3 && !strncasecmp(value, "<n/>", 4)) out[written++] = '\n';
                value = close + 1;
                continue;
            }
        }
        unsigned char c = (unsigned char)*value++;
        if (c == '\r') continue;
        if (c == '\t') c = ' ';
        if (c >= 32 || c == '\n') out[written++] = (char)c;
    }
    out[written] = '\0';
}

/* Read only the metadata of the current selection. The world and its catalogs stay unloaded. */
static inline void SC2_MenuReadMapDocument(sc2MenuMapInfo_t *info, menuImport_t const *host, cstring_t path, cstring_t name) {
    char filename[MAX_PATHLEN];
    if (snprintf(filename, sizeof(filename), "%s/%s", path, name) >= (int)sizeof(filename)) return;
    void *data = NULL;
    int size = host->FS_ReadFile(filename, &data);
    if (!data) return;
    if (size >= (int)offsetof(sc2MapInfo_t, data) && (!memcmp(data, "IpaM", 4) || !memcmp(data, "MapI", 4))) {
        sc2MapInfo_t header;
        memcpy(&header, data, offsetof(sc2MapInfo_t, data));
        info->width = header.width;
        info->height = header.height;
    } else if (size > 0) {
        xmlDoc *doc = xmlParseMemory(data, size);
        xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL;
        for (xmlNode *node = root ? root->children : NULL; node; node = node->next) {
            if (node->type != XML_ELEMENT_NODE) continue;
            cstring_t tag = (cstring_t)node->name;
            if (!strcasecmp(tag, "heightMap")) {
                cstring_t tileset = (cstring_t)xmlGetProp(node, BAD_CAST "tileSet");
                if (tileset) snprintf(info->tileset, sizeof(info->tileset), "%s", tileset);
                break;
            }
            cstring_t value = (cstring_t)xmlGetProp(node, BAD_CAST "value");
            if (!value) continue;
            if (!strcasecmp(tag, "Name")) snprintf(info->title, sizeof(info->title), "%s", value);
            if (!strcasecmp(tag, "Width")) info->width = atoi(value);
            if (!strcasecmp(tag, "Height")) info->height = atoi(value);
        }
        xmlFreeDoc(doc);
    }
    host->FS_FreeFile(data);
}

/* Read one bounded locale file; absent DocInfo/Name intentionally leaves title empty. */
static inline void SC2_MenuReadMapInfo(sc2MenuMapInfo_t *info, menuImport_t const *host, cstring_t path) {
    enum { SC2_MENU_MAP_STRINGS_LIMIT = 4 * 1024 * 1024 };
    if (!info) return;
    memset(info, 0, sizeof(*info));
    if (!host || !host->FS_ReadFile || !host->FS_FreeFile || !path || !*path) return;
    SC2_MenuReadMapDocument(info, host, path, "MapInfo");
    SC2_MenuReadMapDocument(info, host, path, "t3Terrain.xml");
    char filename[MAX_PATHLEN];
    int written = snprintf(filename, sizeof(filename), "%s/enUS.SC2Data/LocalizedData/GameStrings.txt", path);
    if (written < 0 || (size_t)written >= sizeof(filename)) return;
    void *data = NULL;
    int size = host->FS_ReadFile(filename, &data);
    if (size <= 0 || !data || size > SC2_MENU_MAP_STRINGS_LIMIT) {
        if (data) host->FS_FreeFile(data);
        return;
    }
    cstring_t line = data, end = line + size;
    if (size >= 3 && !memcmp(line, "\xef\xbb\xbf", 3)) line += 3;
    while (line < end) {
        cstring_t next = memchr(line, '\n', (size_t)(end - line));
        cstring_t limit = next ? next : end;
        cstring_t eq = memchr(line, '=', (size_t)(limit - line));
        if (eq) {
            size_t key_len = (size_t)(eq - line);
            if (key_len == sizeof("DocInfo/Name") - 1 && !memcmp(line, "DocInfo/Name", key_len))
                SC2_MenuMapInfoCopy(info->title, sizeof(info->title), eq + 1, limit);
            else if (key_len == sizeof("DocInfo/DescLong") - 1 && !memcmp(line, "DocInfo/DescLong", key_len))
                SC2_MenuMapInfoCopy(info->description, sizeof(info->description), eq + 1, limit);
        }
        line = next ? next + 1 : end;
    }
    host->FS_FreeFile(data);
}
#endif
