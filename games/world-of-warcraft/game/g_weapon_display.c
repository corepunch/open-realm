#include "g_wow_local.h"
#include <strings.h>

/* ItemDisplayInfo stores the primary model filename in field 1 and the
 * inventory icon stem in field 5. Keep just the indexed file, read on changes. */
static stbDbcCache_t weapon_displays;

typedef struct { cstring_t model, icon; } wowWeaponDisplay_t;
static stbDbcField_t const weapon_fields[] = {
    {1, offsetof(wowWeaponDisplay_t, model), STB_DBC_STR},
    {5, offsetof(wowWeaponDisplay_t, icon), STB_DBC_STR}
};

static cstring_t Wow_WeaponDisplayField(wowWeapon_t const *weapon, bool icon) {
    stbDbcCache_t *dbc = &weapon_displays;
    if (!Stb_DbcCacheLoad(dbc, "DBFilesClient\\ItemDisplayInfo.dbc", &g_dbc_io) ||
        dbc->fields < 6 || dbc->record_size < 24) return NULL;
    int row = Stb_DbcCacheFindID(dbc, weapon->display_id, &g_dbc_io);
    if (row < 0) return NULL;
    uint8_t const *record = Stb_DbcRecordAt(dbc->records_base, row, dbc->record_size);
    wowWeaponDisplay_t display = {0};
    Stb_DbcParseRows(record, 1, dbc->record_size, dbc->strings_base, dbc->string_size,
                     weapon_fields, 2, &display, sizeof(display));
    cstring_t text = icon ? display.icon : display.model;
    if (!text || !memchr(text, 0, (char const *)dbc->strings_base + dbc->string_size - text) || !*text ||
        strpbrk(text, "/\\:") || strstr(text, "..")) return NULL;
    return text;
}

void Wow_FreeWeaponDisplays(void) {
    Stb_DbcCacheFree(&weapon_displays, &g_dbc_io);
}

bool Wow_WeaponItem(uint32_t entry, wowHudIcon_t *item) {
    wowWeapon_t const *weapon = Wow_WeaponByEntry(entry);
    if (!weapon || !item) return false;
    cstring_t icon = Wow_WeaponDisplayField(weapon, true);
    if (!icon) {
        fprintf(stderr, "WoW: missing inventory icon for weapon %u display %u\n", entry, weapon->display_id);
        return false;
    }
    *item = (wowHudIcon_t){ .item_id = entry, .count = 1 };
    if (snprintf(item->icon, sizeof(item->icon), "Interface\\Icons\\%s.blp", icon) >= (int)sizeof(item->icon)) return false;
    strlcpy(item->name, weapon->name, sizeof(item->name));
    return true;
}

/* Model indices expire on map load. Resolve the equipped entry after restoring
 * the character and on each successful exchange, never in the frame loop. */
void Wow_ApplyEquipment(edict_t *player) {
    wowClient_t *client = (wowClient_t *)player->client;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    uint32_t entry = client->equipment.main;
    wowWeapon_t const *weapon = entry ? Wow_WeaponByEntry(entry) : NULL;
    local->weapon_entry = entry;
    local->attack_backswing = weapon && weapon->delay > local->attack_damage_point
        ? weapon->delay - local->attack_damage_point : 450;
    player->s.model2 = 0;
    if (!weapon) return;
    cstring_t name = Wow_WeaponDisplayField(weapon, false);
    if (!name) {
        fprintf(stderr, "WoW: missing model for weapon %u display %u\n", entry, weapon->display_id);
        return;
    }
    size_t n = strlen(name);
    if (n >= 4 && !strcasecmp(name + n - 4, ".mdx")) n -= 4;
    else if (n >= 3 && !strcasecmp(name + n - 3, ".m2")) n -= 3;
    PATHSTR path;
    if (n && n < sizeof(path) && snprintf(path, sizeof(path), "Item\\ObjectComponents\\Weapon\\%.*s.m2", (int)n, name) < (int)sizeof(path))
        player->s.model2 = G_RegisterModel(path);
    if (!player->s.model2) fprintf(stderr, "WoW: cannot register weapon model for item %u\n", entry);
}
