#include "g_wow_local.h"
#include <strings.h>

/* ItemDisplayInfo stores the primary model filename in field 1 and the
 * inventory icon stem in field 5. Keep just the indexed file, read on changes. */
static stbDbcCache_t weapon_displays;

enum { WOW_GEAR_MODEL, WOW_GEAR_TEXTURE, WOW_GEAR_ICON };
typedef struct { cstring_t model, texture, icon; } wowWeaponDisplay_t;
static stbDbcField_t const weapon_fields[] = {
    {1, offsetof(wowWeaponDisplay_t, model), STB_DBC_STR},
    {3, offsetof(wowWeaponDisplay_t, texture), STB_DBC_STR},
    {5, offsetof(wowWeaponDisplay_t, icon), STB_DBC_STR}
};

static cstring_t Wow_WeaponDisplayField(uint32_t display_id, uint32_t field) {
    stbDbcCache_t *dbc = &weapon_displays;
    if (!Stb_DbcCacheLoad(dbc, "DBFilesClient\\ItemDisplayInfo.dbc", &g_dbc_io) ||
        dbc->fields < 6 || dbc->record_size < 24) return NULL;
    int row = Stb_DbcCacheFindID(dbc, display_id, &g_dbc_io);
    if (row < 0) return NULL;
    uint8_t const *record = Stb_DbcRecordAt(dbc->records_base, row, dbc->record_size);
    wowWeaponDisplay_t display = {0};
    Stb_DbcParseRows(record, 1, dbc->record_size, dbc->strings_base, dbc->string_size,
                     weapon_fields, 3, &display, sizeof(display));
    cstring_t text = field == WOW_GEAR_ICON ? display.icon : field == WOW_GEAR_TEXTURE ? display.texture : display.model;
    if (!text || !memchr(text, 0, (char const *)dbc->strings_base + dbc->string_size - text) || !*text ||
        strpbrk(text, "/\\:") || strstr(text, "..")) return NULL;
    return text;
}

void Wow_FreeWeaponDisplays(void) {
    Stb_DbcCacheFree(&weapon_displays, &g_dbc_io);
}

bool Wow_WeaponItem(uint32_t entry, wowHudIcon_t *item) {
    wowArmor_t const *armor = Wow_ArmorByEntry(entry);
    wowWeapon_t const *weapon = armor ? NULL : Wow_WeaponByEntry(entry);
    if ((!weapon && !armor) || !item) return false;
    uint32_t display = armor ? armor->display : weapon->display_id;
    cstring_t icon = Wow_WeaponDisplayField(display, WOW_GEAR_ICON);
    if (!icon) {
        fprintf(stderr, "WoW: missing inventory icon for item %u display %u\n", entry, display);
        return false;
    }
    *item = (wowHudIcon_t){ .item_id = entry, .count = 1 };
    if (snprintf(item->icon, sizeof(item->icon), "Interface\\Icons\\%s.blp", icon) >= (int)sizeof(item->icon)) return false;
    strlcpy(item->name, armor ? armor->name : weapon->name, sizeof(item->name));
    return true;
}

static uint16_t Wow_HandModel(uint32_t entry, uint16_t *image) {
    *image = 0;
    if (!entry) return 0;
    wowArmor_t const *shield = Wow_ArmorByEntry(entry);
    wowWeapon_t const *weapon = shield ? NULL : Wow_WeaponByEntry(entry);
    if (!shield && !weapon) return 0;
    uint32_t display = shield ? shield->display : weapon->display_id;
    cstring_t name = Wow_WeaponDisplayField(display, WOW_GEAR_MODEL);
    if (!name) {
        fprintf(stderr, "WoW: missing model for item %u display %u\n", entry, display);
        return 0;
    }
    size_t n = strlen(name);
    if (n >= 4 && !strcasecmp(name + n - 4, ".mdx")) n -= 4;
    else if (n >= 3 && !strcasecmp(name + n - 3, ".m2")) n -= 3;
    PATHSTR path;
    int length = snprintf(path, sizeof(path), "Item\\ObjectComponents\\%s\\%.*s.m2",
                          shield ? "Shield" : "Weapon", (int)n, name);
    int model = n && length > 0 && length < (int)sizeof(path) ? G_RegisterModel(path) : 0;
    if (!model) fprintf(stderr, "WoW: cannot register model for item %u\n", entry);
    cstring_t texture = Wow_WeaponDisplayField(display, WOW_GEAR_TEXTURE);
    if (model && texture) {
        size_t stem = strlen(texture);
        if (stem > 4 && !strcasecmp(texture + stem - 4, ".blp")) stem -= 4;
        length = snprintf(path, sizeof(path), "Item\\ObjectComponents\\%s\\%.*s.blp",
                          shield ? "Shield" : "Weapon", (int)stem, texture);
        if (length > 0 && length < (int)sizeof(path)) *image = GI_ImageIndex(&gi, path);
        if (!*image) fprintf(stderr, "WoW: cannot register texture for item %u\n", entry);
    }
    return model;
}

/* The right hand already travels in model2. An optional second model uses the
 * engine's named socket entity so its owner and appearance stay unambiguous. */
static void Wow_EquipLeftHand(edict_t *player, wowClient_t *wc) {
    if (!wc->offhand_model) {
        if (wc->left_hand) wc->left_hand->inuse = false;
        wc->left_hand = NULL;
        return;
    }
    uint16_t socket = Wow_StoreName(Wow_ArmorByEntry(wc->equipment.off) ? "Shield" : "HandLeft");
    if (!wc->left_hand) wc->left_hand = Wow_Spawn();
    edict_t *hand = wc->left_hand;
    if (!hand || !socket) {
        fprintf(stderr, "WoW: cannot allocate attachment for item %u\n", wc->equipment.off);
        return;
    }
    hand->s.flags = EF_NAMED_ATTACHMENT | EF_NOT_SELECTABLE;
    hand->s.renderfx = RF_NO_SHADOW;
    hand->s.image = wc->hand_image[WOW_EQUIP_OFF];
    hand->s.name = socket;
    hand->s.hover_value = player->s.number + 1;
    hand->s.model = wc->offhand_model;
    hand->s.scale = 1;
    hand->s.origin = player->s.origin;
    hand->s.origin2 = player->s.origin2;
}

void Wow_ApplyEquipment(edict_t *player) {
    wowClient_t *wc = (wowClient_t *)player->client;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    wowWeaponSlots_t const *gear = &wc->equipment;
    uint32_t entry = Wow_GearBroken(gear, WOW_EQUIP_MAIN) ? 0 : gear->main;
    wowWeapon_t const *weapon = entry ? Wow_WeaponByEntry(entry) : NULL;
    local->weapon_entry = entry;
    local->attack_backswing = weapon && weapon->delay > local->attack_damage_point
        ? weapon->delay - local->attack_damage_point : 450;
    wc->melee_model = Wow_HandModel(gear->main, &wc->hand_image[WOW_EQUIP_MAIN]);
    wc->offhand_model = Wow_HandModel(gear->off, &wc->hand_image[WOW_EQUIP_OFF]);
    wc->ranged_model = Wow_HandModel(gear->ranged, &wc->hand_image[WOW_EQUIP_RANGED]);
    player->s.model2 = wc->melee_model;
    player->s.image = wc->hand_image[WOW_EQUIP_MAIN];
    Wow_EquipLeftHand(player, wc);
    uint8_t clothing[4];
    FOR_LOOP(i, 4) {
        wowArmor_t const *item = Wow_ArmorByEntry(gear->clothing[i]);
        clothing[i] = item ? item->appearance : 1;
    }
    player->s.equipment = Wow_PackEquipment(clothing[0], clothing[1], clothing[2], clothing[3]);
    Wow_RebuildStats(player, false);
}
