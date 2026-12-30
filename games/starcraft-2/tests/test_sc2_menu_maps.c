#include "client/menu.h"
#include "games/starcraft-2/menu/menu_maps.h"
#include "games/starcraft-2/menu/menu_map_info.h"
#include "shared/test.h"
#include <stdlib.h>
#include <stdio.h>

static char const *files[] = { "Maps/Campaign/Liberty/Welcome.SC2Map", "Maps\\Campaigns\\Void\\Hope.SC2Components",
    "Maps/Space Arena.SC2Map", "Maps/Unsafe;quit.SC2Map", "Maps/../Outside.SC2Map", "Maps/readme.txt" };
static bool truncate_first, return_empty;
static int map_list(cstring_t dir, cstring_t ext, char *out, int size) {
    int used = 0, count = 0;
    if (strcmp(dir, "Maps") || *ext || return_empty) return 0;
    if (truncate_first) { truncate_first = false; memcpy(out, files[0], strlen(files[0]) + 1); return 6; }
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        size_t len = strlen(files[i]) + 1;
        if (used + (int)len > size) break;
        memcpy(out + used, files[i], len); used += (int)len; count++;
    }
    return count;
}
static handle_t map_alloc(long size) { return malloc((size_t)size); }
static void map_free(handle_t ptr) { free(ptr); }

TEST(sc2_menu_maps, separates_safe_campaign_and_custom_paths) {
    menuImport_t mi = { .FS_GetFileList = map_list, .MemAlloc = map_alloc, .MemFree = map_free };
    sc2MenuMaps_t maps = {0};
    truncate_first = true;
    T_ASSERT(SC2_MenuListMaps(&maps, &mi, true));
    T_EQ(ARRAY_COUNT(maps.paths), 2u);
    T_STREQ(SC2_MenuMapPath(&maps, 0), "Maps/Campaign/Liberty/Welcome.SC2Map");
    T_STREQ(SC2_MenuMapPath(&maps, 1), "Maps/Campaigns/Void/Hope.SC2Components");
    T_NULL(SC2_MenuMapPath(&maps, ARRAY_COUNT(maps.paths)));
    SC2_MenuFreeMaps(&maps, &mi);
    T_ASSERT(SC2_MenuListMaps(&maps, &mi, false));
    T_EQ(ARRAY_COUNT(maps.paths), 1u);
    T_STREQ(SC2_MenuMapPath(&maps, 0), "Maps/Space Arena.SC2Map");
    SC2_MenuFreeMaps(&maps, &mi);
    T_EQ(ARRAY_COUNT(maps.paths), 0u);
    return_empty = true;
    T_ASSERT(SC2_MenuListMaps(&maps, &mi, false));
    T_EQ(ARRAY_COUNT(maps.paths), 0u);
    SC2_MenuFreeMaps(&maps, &mi);
}


static cstring_t map_info_payload;
static int map_info_reads;
static int map_info_components(cstring_t path, void **out) {
    cstring_t data = NULL;
    if (!strcmp(path, "Maps/Test.SC2Components/MapInfo"))
        data = "<MapInfo><Name value='Test mission'/><Width value='128'/><Height value='80'/></MapInfo>";
    if (!strcmp(path, "Maps/Test.SC2Components/t3Terrain.xml"))
        data = "<terrain><heightMap tileSet='Ice'/></terrain>";
    if (!data) return -1;
    *out = strdup(data);
    return (int)strlen(data);
}

TEST(sc2_menu_maps, component_metadata) {
    menuImport_t host = { .FS_ReadFile = map_info_components, .FS_FreeFile = map_free };
    sc2MenuMapInfo_t info;
    SC2_MenuReadMapInfo(&info, &host, "Maps/Test.SC2Components");
    T_STREQ(info.title, "Test mission");
    T_EQ(info.width, 128); T_EQ(info.height, 80);
    T_STREQ(info.tileset, "Ice");
}

static int map_info_read(cstring_t path, void **out) {
    if (strcmp(path, "Maps/Campaign/Test.SC2Map/enUS.SC2Data/LocalizedData/GameStrings.txt")) return -1;
    map_info_reads++;
    size_t len = strlen(map_info_payload);
    *out = malloc(len);
    if (!*out) return -1;
    memcpy(*out, map_info_payload, len);
    return (int)len;
}

TEST(sc2_menu_maps, reads_bounded_localized_metadata) {
    menuImport_t mi = { .FS_ReadFile = map_info_read, .FS_FreeFile = map_free };
    sc2MenuMapInfo_t info;
    map_info_reads = 0;
    map_info_payload = "\xef\xbb\xbf" "DocInfo/Name=Liberty: First Strike\r\n"
        "DocInfo/DescLong=Save the colony<n/>and hold the line.\n";
    SC2_MenuReadMapInfo(&info, &mi, "Maps/Campaign/Test.SC2Map");
    T_STREQ(info.title, "Liberty: First Strike");
    T_STREQ(info.description, "Save the colony\nand hold the line.");
    T_EQ(map_info_reads, 1);
    map_info_payload = "DocInfo/DescLong=No title authored\n";
    SC2_MenuReadMapInfo(&info, &mi, "Maps/Campaign/Test.SC2Map");
    T_STREQ(info.title, "");
    T_STREQ(info.description, "No title authored");
    T_EQ(map_info_reads, 2);
}

TEST(sc2_menu_maps, metadata_strings_are_truncated_with_terminators) {
    menuImport_t mi = { .FS_ReadFile = map_info_read, .FS_FreeFile = map_free };
    char long_value[400];
    char payload[2 * sizeof(long_value) + sizeof("DocInfo/Name=\nDocInfo/DescLong=\n")];
    memset(long_value, 'x', sizeof(long_value) - 1);
    long_value[sizeof(long_value) - 1] = '\0';
    snprintf(payload, sizeof(payload), "DocInfo/Name=%s\nDocInfo/DescLong=%s\n", long_value, long_value);
    map_info_payload = payload;
    sc2MenuMapInfo_t info;
    SC2_MenuReadMapInfo(&info, &mi, "Maps/Campaign/Test.SC2Map");
    T_EQ(strlen(info.title), sizeof(info.title) - 1);
    T_EQ(strlen(info.description), sizeof(info.description) - 1);
    T_EQ(info.width, 0); T_EQ(info.height, 0);
    T_STREQ(info.tileset, "");
}
