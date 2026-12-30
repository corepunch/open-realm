/* Only keep references requested by the installed glue screens. Later archives override earlier ones. */
#include "menu_local.h"
#include "menu_catalog.h"
#include <ctype.h>
#include <stdlib.h>

typedef struct {
    cstring_t key;
    char *value;
    size_t length;
    bool asset;
} sc2CatalogEntry_t;

static struct { ARRAY(sc2CatalogEntry_t, entries); unsigned capacity; bool failed; } catalog;

/* The reference strings belong to the layout or the controller for the catalog's lifetime. */
static sc2CatalogEntry_t *SC2_CatalogFind(cstring_t key, size_t length, bool asset) {
    FOR_EACH_ARRAY(sc2CatalogEntry_t, e, catalog.entries) {
        if (e->asset == asset && e->length == length && !strncasecmp(e->key, key, length)) return e;
    }
    return NULL;
}

void SC2_CatalogRequest(cstring_t ref, bool asset) {
    if (!ref || *ref != '@') return;
    cstring_t key = ref + (ref[1] == '@' ? 2 : 1);
    size_t length = strlen(key);
    if (SC2_CatalogFind(key, length, asset)) return;
    if (ARRAY_COUNT(catalog.entries) == catalog.capacity) {
        unsigned capacity = catalog.capacity ? catalog.capacity * 2 : 16;
        sc2CatalogEntry_t *entries = realloc(catalog.entries, sizeof(*entries) * capacity);
        if (!entries) { catalog.failed = true; return; }
        catalog.entries = entries;
        catalog.capacity = capacity;
    }
    catalog.entries[ARRAY_COUNT(catalog.entries)++] = (sc2CatalogEntry_t){ .key = key, .length = length, .asset = asset };
}

/* Strip hotkey and rich-text tags, retaining their contents and explicit line breaks. */
static void SC2_CatalogSet(sc2CatalogEntry_t *entry, cstring_t value, cstring_t end) {
    while (value < end && isspace((unsigned char)*value)) value++;
    while (value < end && isspace((unsigned char)end[-1])) end--;
    char *out = malloc((size_t)(end - value) + 1);
    if (!out) { catalog.failed = true; return; }
    free(entry->value);
    entry->value = out;
    while (value < end) {
        if (!entry->asset && *value == '<') {
            cstring_t close = memchr(value, '>', (size_t)(end - value));
            if (close) {
                if (close - value == 3 && !strncasecmp(value, "<n/>", 4)) *out++ = '\n';
                value = close + 1;
                continue;
            }
        }
        *out++ = entry->asset && *value == '\\' ? '/' : *value;
        value++;
    }
    while (out > entry->value && out[-1] == '\n') out--;
    *out = 0;
}

static void SC2_CatalogReadLayer(handle_t data, uint32_t size, void *userdata) {
    bool asset = *(bool const *)userdata;
    cstring_t line = data, end = line + size;
    if (size >= 3 && !memcmp(line, "\xef\xbb\xbf", 3)) line += 3;
    while (line < end) {
        cstring_t next = memchr(line, '\n', (size_t)(end - line));
        cstring_t limit = next ? next : end;
        cstring_t eq = memchr(line, '=', (size_t)(limit - line));
        if (eq && eq > line) {
            sc2CatalogEntry_t *entry = SC2_CatalogFind(line, (size_t)(eq - line), asset);
            if (entry) SC2_CatalogSet(entry, eq + 1, limit);
        }
        line = next ? next + 1 : end;
    }
}

bool SC2_ReadCatalog(void) {
    if (catalog.failed || !mi.FS_ReadFileAll) return false;
    bool asset = true;
    mi.FS_ReadFileAll("GameData/Assets.txt", SC2_CatalogReadLayer, &asset);
    /* Product UI glue tokens are in a distinct catalog layer. */
    mi.FS_ReadFileAll("GameData/AssetsProduct.txt", SC2_CatalogReadLayer, &asset);
    asset = false;
    mi.FS_ReadFileAll("LocalizedData/GameStrings.txt", SC2_CatalogReadLayer, &asset);
    mi.FS_ReadFileAll("LocalizedData/GameStringsProduct.txt", SC2_CatalogReadLayer, &asset);
    return !catalog.failed;
}

cstring_t SC2_CatalogValue(cstring_t ref, bool asset) {
    if (!ref || *ref != '@') return ref;
    cstring_t key = ref + (ref[1] == '@' ? 2 : 1);
    sc2CatalogEntry_t *entry = SC2_CatalogFind(key, strlen(key), asset);
    return entry ? entry->value : NULL;
}

void SC2_FreeCatalog(void) {
    FOR_EACH_ARRAY(sc2CatalogEntry_t, entry, catalog.entries) free(entry->value);
    free(catalog.entries);
    memset(&catalog, 0, sizeof(catalog));
}
