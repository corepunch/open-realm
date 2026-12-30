/* SC2 menu map paths; one catalog snapshot is owned until SC2_MenuFreeMaps. */
#ifndef sc2_menu_maps_h
#define sc2_menu_maps_h
#include <stdlib.h>
#include <string.h>
#include "client/menu.h"

/* The file list owns all strings referenced by the filtered path array. */
typedef struct {
    ARRAY(cstring_t, paths);
    char *filelist;
} sc2MenuMaps_t;

static inline void SC2_MenuFreeMaps(sc2MenuMaps_t *maps, menuImport_t const *mi) {
    if (!maps) return;
    if (maps->paths) mi->MemFree(maps->paths);
    if (maps->filelist) mi->MemFree(maps->filelist);
    maps->paths = NULL; ARRAY_COUNT(maps->paths) = 0; maps->filelist = NULL;
}

static inline bool SC2_MenuMapValid(char *path) {
    char *part = path;
    if (strlen(path) >= MAX_PATHLEN) return false;
    for (char *p = path; ; p++) {
        if (*p == '\\') *p = '/';
        if (*p && ((unsigned char)*p < 32 || *p == 127 || strchr(";\"", *p))) return false;
        if (*p && *p != '/') continue;
        size_t len = (size_t)(p - part);
        if (!len || (len == 1 && part[0] == '.') || (len == 2 && part[0] == '.' && part[1] == '.')) return false;
        if (!*p) break;
        part = p + 1;
    }
    if (strncasecmp(path, "Maps/", 5)) return false;
    cstring_t dot = strrchr(part, '.');
    return dot && dot != part && (!strcasecmp(dot, ".SC2Map") || !strcasecmp(dot, ".SC2Components"));
}

static inline bool SC2_MenuMapCampaign(cstring_t path) {
    return !strncasecmp(path + 5, "Campaign/", 9) || !strncasecmp(path + 5, "Campaigns/", 10);
}

/* Snapshot once on screen load; retry a truncated FS list before publishing pointers. */
static inline bool SC2_MenuListMaps(sc2MenuMaps_t *maps, menuImport_t const *mi, bool campaign) {
    enum { BZ_SC2_MAP_LIST_START = 4096, BZ_SC2_MAP_LIST_MAX = MAX_PATHLEN * 4096 };
    int cap = BZ_SC2_MAP_LIST_START, returned, complete;
    char *list;
    for (;;) {
        list = mi->MemAlloc(cap);
        if (!list) return false;
        memset(list, 0, (size_t)cap);
        returned = mi->FS_GetFileList("Maps", "", list, cap);
        complete = 0;
        cstring_t cursor = list;
        while (complete < returned && cursor < list + cap) {
            size_t remain = (size_t)(list + cap - cursor), len = 0;
            while (len < remain && cursor[len]) len++;
            if (!len || len == remain) break;
            cursor += len + 1; complete++;
        }
        if (returned < 0) { mi->MemFree(list); return false; }
        if (complete == returned) break;
        mi->MemFree(list);
        if (cap >= BZ_SC2_MAP_LIST_MAX) return false;
        cap *= 2;
        if (cap > BZ_SC2_MAP_LIST_MAX) cap = BZ_SC2_MAP_LIST_MAX;
    }
    SC2_MenuFreeMaps(maps, mi);
    if (!complete) { mi->MemFree(list); return true; }
    maps->paths = mi->MemAlloc((long)complete * (long)sizeof(*maps->paths));
    if (!maps->paths) { mi->MemFree(list); return false; }
    ARRAY_COUNT(maps->paths) = 0;
    char *cursor = list;
    for (int i = 0; i < complete; i++) {
        char *path = cursor;
        cursor += strlen(cursor) + 1;
        if (SC2_MenuMapValid(path) && SC2_MenuMapCampaign(path) == campaign)
            maps->paths[ARRAY_COUNT(maps->paths)++] = path;
    }
    maps->filelist = list;
    return true;
}

static inline cstring_t SC2_MenuMapPath(sc2MenuMaps_t const *maps, uint32_t index) {
    return maps && index < ARRAY_COUNT(maps->paths) ? maps->paths[index] : NULL;
}
#endif
