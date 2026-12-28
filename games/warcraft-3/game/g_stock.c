#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#include "g_local.h"
#include "skills/s_skills.h"

#define SHOP_DEFAULT_ACTIVATION_RADIUS 450.0f // world units; retail custom-data interaction fallback; used when Aneu/Aall DataA is absent

/* Warsmash and retail unit data treat Makeitems as merchandise alongside
 * Sellitems. In particular, the stock Ancient of Wonders authors its list as
 * Makeitems in NightElfUnitFunc.txt. */
static cstring_t G_GetShopItemList(edict_t const *shop) {
    static char items[2048];
    cstring_t sell = shop && shop->data.UnitProfile ? shop->data.UnitProfile->sellItems : NULL;
    cstring_t make = shop && shop->data.UnitProfile ? shop->data.UnitProfile->makeItems : NULL;
    size_t length;

    if (!sell || !*sell) return make && *make ? make : NULL;
    if (!make || !*make) return sell;
    length = (size_t)snprintf(items, sizeof(items), "%s,%s", sell, make);
    if (length >= sizeof(items)) {
        fprintf(stderr, "WC3 shop: Sellitems and Makeitems list exceeds limit on unit %.4s\n",
                shop ? (cstring_t)&shop->class_id : "????");
        items[sizeof(items) - 1] = '\0';
    }
    return items;
}

static unitRace_t G_ShopClientRace(gameClient_t const *client) {
    if (!client) return RACE_UNKNOWN;
    switch (client->ps.race) {
    case kPlayerRaceHuman: return RACE_HUMAN;
    case kPlayerRaceOrc: return RACE_ORC;
    case kPlayerRaceUndead: return RACE_UNDEAD;
    case kPlayerRaceNightElf: return RACE_NIGHTELF;
    default: return RACE_UNKNOWN;
    }
}

static cstring_t G_ShopRequirementName(gameClient_t const *client, uint32_t requirement_id,
                                       cstring_t alternatives) {
    char token[64];
    cstring_t name;

    unitRace_t const player_race = G_ShopClientRace(client);
    if (alternatives && *alternatives && player_race != RACE_UNKNOWN) {
        for (uint32_t i = 0; G_CsvToken(alternatives, i, token, sizeof(token)); i++) {
            uint32_t alternative_id;
            UnitData_t const *data;
            UnitProfile_t const *profile;

            if (strlen(token) != 4) continue;
            memcpy(&alternative_id, token, sizeof(alternative_id));
            data = G_UnitData(alternative_id);
            if (WC3_RaceFromString(data ? data->race : NULL) != player_race) continue;
            profile = G_UnitProfile(alternative_id);
            name = profile && profile->name ? G_LevelString(profile->name) : NULL;
            if ((!name || !*name) && GetClassName(alternative_id))
                name = FindConfigValue(GetClassName(alternative_id), "Name");
            return name && *name ? name : GetClassName(alternative_id);
        }
    }
    name = FindConfigValue(GetClassName(requirement_id), "Name");
    return name && *name ? name : GetClassName(requirement_id);
}

bool G_ShopItemRequirementsSatisfied(gameClient_t *client, uint32_t item_id,
                                      string_t reason, uint32_t reason_size) {
    cstring_t requirements = FindConfigValue(GetClassName(item_id), "Requires");
    char requirement[64];

    if (!requirements || !*requirements || !strcmp(requirements, "_")) return true;
    for (uint32_t i = 0; G_CsvToken(requirements, i, requirement, sizeof(requirement)); i++) {
        uint32_t requirement_id;
        cstring_t alternatives;
        bool satisfied;

        if (strlen(requirement) != 4) {
            fprintf(stderr, "WC3 shop: invalid item Requires entry '%s' for item %.4s\n",
                    requirement, (cstring_t)&item_id);
            if (reason && reason_size) snprintf(reason, reason_size, "Invalid item requirement data.");
            return false;
        }
        memcpy(&requirement_id, requirement, sizeof(requirement_id));
        satisfied = G_PlayerRequirementCount(client, requirement_id) > 0;
        alternatives = FindConfigValue(GetClassName(requirement_id), "DependencyOr");
        if (!satisfied && alternatives && *alternatives) {
            char alternative[64];
            for (uint32_t j = 0; G_CsvToken(alternatives, j, alternative, sizeof(alternative)); j++) {
                uint32_t alternative_id;
                if (strlen(alternative) != 4) {
                    fprintf(stderr, "WC3 shop: invalid DependencyOr entry '%s' for requirement %.4s\n",
                            alternative, (cstring_t)&requirement_id);
                    if (reason && reason_size) snprintf(reason, reason_size, "Invalid item requirement data.");
                    return false;
                }
                memcpy(&alternative_id, alternative, sizeof(alternative_id));
                if (G_PlayerRequirementCount(client, alternative_id) > 0) {
                    satisfied = true;
                    break;
                }
            }
        }
        if (satisfied) continue;
        if (reason && reason_size) {
            cstring_t name = G_ShopRequirementName(client, requirement_id, alternatives);
            snprintf(reason, reason_size, "Requires %s", name);
        }
        return false;
    }
    return true;
}

static bool shop_warned_activation_fallback, shop_warned_interaction_missing;
static bool shop_warned_pawn_rate, shop_warned_give_range;

static void G_ResetItemStock(edict_t *unit) {
    stock_t *wares = G_GetStock(unit);
    if (!unit) return;
    wares->items_initialized = false;
    wares->item_count = 0;
    memset(wares->items, 0, sizeof(wares->items));
}

static void G_ResetUnitStock(edict_t *unit) {
    stock_t *wares = G_GetStock(unit);
    if (!unit) return;
    wares->units_initialized = false;
    wares->unit_count = 0;
    memset(wares->units, 0, sizeof(wares->units));
}

/* Units created after a global slot change inherit the current capacities. */
void G_InitStockSlots(edict_t *unit) {
    stock_t *wares = G_GetStock(unit);
    if (!unit || (!wares && !G_IsItemShop(unit) && !G_IsUnitShop(unit) &&
        !G_ActorHasSkill(unit, "Asid") && !G_ActorHasSkill(unit, "Asud"))) return;
    wares = G_AddStock(unit);

    wares->item_slots = level.stock.item_slots;
    wares->unit_slots = level.stock.unit_slots;
    G_ResetItemStock(unit);
    G_ResetUnitStock(unit);
}

/* Global slot changes affect current shops and become the default for units created later. */
void G_SetAllStockSlots(bool items, int32_t slots) {
    uint32_t value = (uint32_t)MAX(0, slots);
    if (items) level.stock.item_slots = value;
    else level.stock.unit_slots = value;
    FILTER_EDICTS(unit, unit->inuse) {
        stock_t *wares = G_GetStock(unit);
        if (!wares) continue;
        if (items) {
            if (wares->item_slots == value) continue;
            wares->item_slots = value;
            G_ResetItemStock(unit);
        } else {
            if (wares->unit_slots == value) continue;
            wares->unit_slots = value;
            G_ResetUnitStock(unit);
        }
    }
}

/* Unit-specific stock limits override the current global capacity without changing later spawns. */
void G_SetStockSlots(edict_t *unit, bool items, int32_t slots) {
    stock_t *wares = G_GetStock(unit);
    uint32_t value = (uint32_t)MAX(0, slots);
    if (!unit) return;
    if (!wares) {
        wares = G_AddStock(unit);
        wares->item_slots = level.stock.item_slots;
        wares->unit_slots = level.stock.unit_slots;
    }
    if (items) {
        if (wares->item_slots == value) return;
        wares->item_slots = value;
        G_ResetItemStock(unit);
    } else {
        if (wares->unit_slots == value) return;
        wares->unit_slots = value;
        G_ResetUnitStock(unit);
    }
}

/* Identifies live units whose authored merchandise makes them shops. */
bool G_IsItemShop(edict_t const *shop) {
    stock_t *wares = G_GetStock(shop);
    if (!shop || !shop->inuse || !shop->class_id || M_IsDead((edict_t *)shop)) return false;
    cstring_t items = G_GetShopItemList(shop);
    return (items && *items) || (wares && wares->items_initialized && wares->item_count);
}

bool G_IsUnitShop(edict_t const *shop) {
    stock_t *wares = G_GetStock(shop);
    cstring_t units;

    if (!shop || !shop->inuse || !shop->class_id || M_IsDead((edict_t *)shop)) return false;
    units = shop->data.UnitProfile ? shop->data.UnitProfile->sellUnits : NULL;
    return (units && *units) || (wares && wares->units_initialized && wares->unit_count);
}

static bool G_CanUseShop(gameClient_t *client, edict_t const *shop) {
    if (!client || !shop || (!G_IsItemShop(shop) && !G_IsUnitShop(shop))) return false;
    /* Neutral Passive shops are public. Owned/racial shops remain usable by
     * players with normal command authority. Aall/allied shop-sharing is a
     * separate relationship policy and is intentionally not inferred here. */
    return shop->s.player == PLAYER_NEUTRAL_PASSIVE ||
           G_UnitCanControl(client, (edict_t *)shop);
}

/* Applies the neutral/public versus owned/control-authority policy for shop access. */
bool G_CanUseItemShop(gameClient_t *client, edict_t const *shop) {
    return G_IsItemShop(shop) && G_CanUseShop(client, shop);
}

bool G_CanUseUnitShop(gameClient_t *client, edict_t const *shop) {
    bool const is_shop = G_IsUnitShop(shop);
    bool const can_use = is_shop && G_CanUseShop(client, shop);
    return can_use;
}

/* Aneu/Aall DataA is the neutral-building activation radius in Warcraft and
 * Warsmash.  Keep a retail-compatible 450 fallback for custom/minimal data
 * that declares Sellitems without carrying the neutral-building ability. */
float G_ShopActivationRadius(edict_t const *shop) {
    cstring_t abilities;

    if (!shop || !shop->data.UnitAbilities) {
        if (!shop_warned_activation_fallback) {
            fprintf(stderr, "WC3 shop: missing Aneu/Aall DataA; using %.0f activation radius\n",
                    SHOP_DEFAULT_ACTIVATION_RADIUS);
            shop_warned_activation_fallback = true;
        }
        return SHOP_DEFAULT_ACTIVATION_RADIUS;
    }
    abilities = shop->data.UnitAbilities->abilList;
    if (abilities) {
        PARSE_LIST(abilities, ability, parse_segment) {
            uint32_t code;
            float radius;

            if (strlen(ability) != 4) continue;
            code = G_AbilityCodeName(ability);
            if (code != MAKEFOURCC('A','n','e','u') && code != MAKEFOURCC('A','a','l','l')) continue;
            radius = S_SpellData(FS_SLKKey(ability), 1, 1);
            if (radius > 0.0f) return radius;
        }
    }
    if (!shop_warned_activation_fallback) {
        fprintf(stderr, "WC3 shop: invalid or missing Aneu/Aall DataA; using %.0f activation radius\n",
                SHOP_DEFAULT_ACTIVATION_RADIUS);
        shop_warned_activation_fallback = true;
    }
    return SHOP_DEFAULT_ACTIVATION_RADIUS;
}

static bool G_ShopPatronInRange(edict_t const *shop, edict_t const *unit) {
    float reach;
    float distance;

    if (!shop || !unit) return false;
    reach = G_ShopActivationRadius(shop) + MAX(0.0f, shop->collision) + MAX(0.0f, unit->collision);
    distance = Vector2_distance(&shop->s.origin2, &unit->s.origin2);
    return distance <= reach;
}

enum {
    SHOP_INTERACT_INVENTORY = 1,
    SHOP_INTERACT_NON_BUILDING = 2,
    SHOP_INTERACT_ANY = 4,
    SHOP_INTERACT_ANY_ANE2 = 16,
};

static int32_t G_ShopInteractionType(edict_t const *shop) {
    cstring_t abilities;
#if BZ_COMPAT_WORKAROUNDS
    bool missing_interaction_data = false;
#endif

    if (!shop || !shop->data.UnitAbilities) return 0;
    abilities = shop->data.UnitAbilities->abilList;
    if (!abilities) return 0;
    PARSE_LIST(abilities, ability, parse_segment) {
        uint32_t code;
        int32_t type;

        if (strlen(ability) != 4) continue;
        code = G_AbilityCodeName(ability);
        if (code != MAKEFOURCC('A','n','e','u') && code != MAKEFOURCC('A','a','l','l')) continue;
        /* S_SpellData takes (level, Data-slot); neutral interaction is DataB1. */
        type = (int32_t)S_SpellData(FS_SLKKey(ability), 1, 2);
        if (type > 0) return type;
#if BZ_COMPAT_WORKAROUNDS
        /* RoC AbilityData has Aneu DataA (the radius) but no DataB field.
         * Retail's later Aneu DataB1 is 1: select a nearby inventory unit as
         * the shop patron. Preserve that authored compatibility behavior only
         * when the row has no interaction type at all. */
        missing_interaction_data = true;
#endif
    }
#if BZ_COMPAT_WORKAROUNDS
    if (missing_interaction_data) {
        return SHOP_INTERACT_INVENTORY;
    }
#endif
    return 0;
}

static bool G_ShopPatronEligible(edict_t const *shop, edict_t const *unit, bool require_inventory) {
    int32_t const interaction = G_ShopInteractionType(shop);
    bool const is_unit = unit && ((unit->svflags & SVF_MONSTER) || G_UnitIsStructure(unit));

    if (!shop || !unit || M_IsDead((edict_t *)unit) || !G_ShopPatronInRange(shop, unit)) return false;
    /* Hidden and Locust units cannot be customers: maps keep invisible helper units with an inventory,
     * and being nearest they silently received every purchase instead of the hero. */
    if ((unit->s.flags & EF_NOT_SELECTABLE) || (unit->s.renderfx & RF_HIDDEN)) return false;
    /* Item shops retain the existing inventory-carrier contract, which also
     * admits heroes whose edict is not marked as a monster. Mercenary shops
     * use the authored neutral-building interaction to select real units. */
    if (!require_inventory && !is_unit) return false;
    switch (interaction) {
    case SHOP_INTERACT_INVENTORY:
        if (!G_UnitHasInventory((edict_t *)unit)) return false;
        break;
    case SHOP_INTERACT_NON_BUILDING:
        if (G_UnitIsStructure(unit)) return false;
        break;
    case SHOP_INTERACT_ANY:
    case SHOP_INTERACT_ANY_ANE2:
        break;
    default:
        /* Item shops predate Aneu decoding and keep their inventory-carrier
         * fallback. Sellunits has no safe authored fallback, so reject it. */
        if (!shop_warned_interaction_missing) {
            fprintf(stderr, "WC3 shop: missing Aneu/Aall DataB; item fallback only\n");
            shop_warned_interaction_missing = true;
        }
        return require_inventory && G_UnitHasInventory((edict_t *)unit);
    }
    return !require_inventory || G_UnitHasInventory((edict_t *)unit);
}

/* Warsmash's CAbilityNeutralBuilding stores one eligible unit per player and
 * periodically reacquires it within DataA according to DataB interaction type.
 * OpenRealm resolves the nearest valid controllable unit deterministically when
 * shop state is requested; item purchases additionally require inventory capacity. */
static edict_t *G_FindShopPatronInternal(gameClient_t *client, edict_t *shop, bool require_inventory) {
    edict_t *best = NULL;
    float best_distance = FLT_MAX;

    if (!G_CanUseShop(client, shop)) return NULL;
    FILTER_EDICTS(unit,
        unit->inuse && unit != shop && G_UnitCanControl(client, unit) &&
        G_ShopPatronEligible(shop, unit, require_inventory)) {
        float distance = Vector2_distance(&shop->s.origin2, &unit->s.origin2);
        /* A hero in range is the customer even when another inventory carrier stands
         * closer, such as an item-storing building placed next to the shop. */
        bool const hero = G_UnitIsHero(unit);
        bool const best_hero = best && G_UnitIsHero(best);

        if (!best || (hero && !best_hero) ||
            (hero == best_hero && (distance < best_distance ||
             (distance == best_distance && unit->s.number < best->s.number)))) {
            best = unit;
            best_distance = distance;
        }
    }
    return best;
}

edict_t *G_FindShopPatron(gameClient_t *client, edict_t *shop) {
    if (!G_CanUseItemShop(client, shop)) return NULL;
    return G_FindShopPatronInternal(client, shop, true);
}

/* Aneu/Ane2/Aall make a building serve nearby customers. Without one it works like a production
 * building: whoever controls it buys from anywhere, and the shop itself is the buyer. */
static bool G_ShopServesCustomers(edict_t const *shop) {
    cstring_t abilities = shop && shop->data.UnitAbilities ? shop->data.UnitAbilities->abilList : NULL;
    if (!abilities) return false;
    PARSE_LIST(abilities, ability, parse_segment) {
        uint32_t code;
        if (strlen(ability) != 4) continue;
        code = G_AbilityCodeName(ability);
        if (code == MAKEFOURCC('A','n','e','u') || code == MAKEFOURCC('A','n','e','2') ||
            code == MAKEFOURCC('A','a','l','l')) return true;
    }
    return false;
}

edict_t *G_FindUnitShopPatron(gameClient_t *client, edict_t *shop) {
    if (!G_CanUseUnitShop(client, shop)) return NULL;
    if (shop->s.player != PLAYER_NEUTRAL_PASSIVE && !G_ShopServesCustomers(shop)) return shop;
    return G_FindShopPatronInternal(client, shop, false);
}

/* Keep the Aneu customer arrow attached to the patron for the player's
 * currently focused shop. The effect is presentation-only; patron choice and
 * purchase validation remain derived from the authoritative shop rules. */
void G_UpdateShopPatronEffect(gameClient_t *client) {
    static float const patron_arrow_yaw = -0.78539816339f; // radians; southeast-facing authored arrow orientation
    edict_t *client_entity, *shop, *patron = NULL, *existing = NULL;
    cstring_t art;

    if (!client || client->ps.number >= MAX_PLAYERS) return;
    client_entity = G_GetPlayerEntityByNumber(client->ps.number);
    if (!client_entity || client_entity->client != client) return;
    shop = G_GetMainSelectedUnit(client);
    if (G_CanUseItemShop(client, shop))
        patron = G_FindShopPatron(client, shop);
    else if (G_CanUseUnitShop(client, shop)) {
        patron = G_FindUnitShopPatron(client, shop);
        if (patron == shop) patron = NULL; /* no customer to mark */
    }

    FILTER_EDICTS(effect, effect->inuse && effect->status_effect_code == WC3_EFFECT_SHOP_PATRON_ARROW &&
                  effect->owner == client_entity) {
        existing = effect;
        break;
    }
    if (existing && existing->goalentity == patron && patron &&
        existing->damage == patron->spawn_time) return;
    if (existing) G_FreeEdict(existing);
    if (!patron) return;

    /* AbilityFunc TargetArt permits map-authored overrides; the stock asset
     * is the fallback because minimal archives may omit AbilityFunc rows. */
    art = G_AbilityEffectArt(MAKEFOURCC('A','n','e','u'), WC3_EFFECT_TARGET, 0);
    if (!art || !*art)
        art = "Abilities\\Spells\\Other\\Aneu\\AneuTarget.mdx";
    existing = G_SpawnModelEffect(art, NULL, patron, "overhead", false);
    if (existing) {
        existing->status_effect_code = WC3_EFFECT_SHOP_PATRON_ARROW;
        /* A world effect with a personal meaning must never enter another
         * player's snapshot. The server filters SVF_OWNER_ONLY before encoding. */
        existing->s.player = client->ps.number;
        existing->svflags |= SVF_OWNER_ONLY;
        existing->owner = client_entity;
        existing->s.angle = patron_arrow_yaw;
    }
}

static uint32_t G_StockDelayMs(int32_t seconds) {
    if (seconds <= 0) return 0;
    if ((uint32_t)seconds > UINT_MAX / 1000u) return UINT_MAX;
    return (uint32_t)seconds * 1000u;
}

static void G_InitItemStock(edict_t *shop) {
    stock_t *wares = G_GetStock(shop);
    cstring_t items;
    uint32_t limit;

    if (!shop) return;
    if (!wares) { G_SetStockSlots(shop, true, level.stock.item_slots); wares = G_GetStock(shop); }
    assert(wares);
    if (wares->items_initialized) return;
    wares->items_initialized = true;
    wares->item_count = 0;
    memset(wares->items, 0, sizeof(wares->items));
    if (!G_IsItemShop(shop) || !wares->item_slots) return;

    items = G_GetShopItemList(shop);
    limit = MIN(wares->item_slots, (uint32_t)MAX_SHOP_STOCK);
    PARSE_LIST(items, item_name, parse_segment) {
        uint32_t item_id;
        ItemData_t const *item;
        uint32_t index;
        uint32_t start_delay;

        if (wares->item_count >= limit) break;
        if (strlen(item_name) != 4) {
            fprintf(stderr, "WC3 shop: invalid Sellitems entry '%s' on unit %.4s\n", item_name, (cstring_t)&shop->class_id);
            continue;
        }
        memcpy(&item_id, item_name, sizeof(item_id));
        item = G_ItemData(item_id);
        if (!item) {
            fprintf(stderr, "WC3 shop: unresolved Sellitems item %.4s on unit %.4s\n", item_name, (cstring_t)&shop->class_id);
            continue;
        }
        if (!item->file) {
            fprintf(stderr, "WC3 shop: item %.4s on unit %.4s has no model\n", item_name, (cstring_t)&shop->class_id);
            continue;
        }

        index = wares->item_count++;
        wares->items[index].id = item_id;
        wares->items[index].maximum = MAX(0, item->stockMax);
        if (wares->items[index].maximum <= 0) continue;
        start_delay = G_StockDelayMs(item->stockStart);
        if (!start_delay) {
            wares->items[index].current = wares->items[index].maximum;
        } else {
            wares->items[index].current = 0;
            wares->items[index].delay_start = shop->spawn_time;
            wares->items[index].delay_end = shop->spawn_time + start_delay;
        }
    }
}

static void G_UpdateStockEntry(shopStockItem_t *entry, int32_t regen_seconds) {
    uint32_t now, regen, increments, elapsed;
    int32_t max_stock;

    if (!entry) return;
    max_stock = MAX(0, entry->maximum);
    if (entry->current >= max_stock) {
        entry->current = max_stock;
        entry->delay_start = entry->delay_end = 0;
        return;
    }
    if (!entry->delay_end || (now = G_Time()) < entry->delay_end) return;
    regen = G_StockDelayMs(regen_seconds);
    if (!regen) {
        /* A zero interval cannot advance a recurring timer. After an authored
         * start delay expires, expose the configured maximum immediately. */
        entry->current = max_stock;
        entry->delay_start = entry->delay_end = 0;
        return;
    }
    elapsed = now - entry->delay_end;
    increments = 1u + elapsed / regen;
    entry->current = MIN(max_stock, entry->current + (int32_t)increments);
    if (entry->current >= max_stock) entry->delay_start = entry->delay_end = 0;
    else {
        entry->delay_start = entry->delay_end + (increments - 1u) * regen;
        entry->delay_end += increments * regen;
    }
}

static void G_StartStockRestock(shopStockItem_t *entry, int32_t regen_seconds) {
    uint32_t regen, now;

    if (!entry || entry->current >= MAX(0, entry->maximum) || entry->delay_end) return;
    regen = G_StockDelayMs(regen_seconds);
    if (!regen) return;
    now = G_Time();
    entry->delay_start = now;
    entry->delay_end = now + regen;
}

static void G_UpdateItemStockEntry(edict_t *shop, uint32_t index) {
    stock_t *wares = G_GetStock(shop);
    ItemData_t const *item;

    if (!shop || index >= wares->item_count) return;
    item = G_ItemData(wares->items[index].id);
    if (item) G_UpdateStockEntry(&wares->items[index], item->stockRegen);
}

static int32_t G_FindShopItemStock(edict_t *shop, uint32_t item_id) {
    stock_t *wares;
    G_InitItemStock(shop);
    wares = G_GetStock(shop); /* Initialization attaches the record for a shop without stock. */
    FOR_LOOP(i, shop ? wares->item_count : 0) {
        if (wares->items[i].id != item_id) continue;
        G_UpdateItemStockEntry(shop, i);
        return (int32_t)i;
    }
    return -1;
}

/* Initializes and restocks the live merchandise; returns its entry count. */
uint32_t G_UpdateShopItemStock(edict_t *shop) {
    stock_t *wares;
    G_InitItemStock(shop);
    wares = G_GetStock(shop); /* Initialization attaches the record for a shop without stock. */
    FOR_LOOP(i, wares->item_count) G_UpdateItemStockEntry(shop, i);
    return wares->item_count;
}

static void G_StartItemRestock(edict_t *shop, uint32_t index) {
    stock_t *wares = G_GetStock(shop);
    ItemData_t const *item;

    if (!shop || index >= wares->item_count) return;
    item = G_ItemData(wares->items[index].id);
    /* A map that explicitly sets a zero replenish interval means no cooldown: the slot refills at once. */
    if (G_MapItemHasInstantRestock(wares->items[index].id)) {
        wares->items[index].current = MAX(0, wares->items[index].maximum);
        return;
    }
    if (item) G_StartStockRestock(&wares->items[index], item->stockRegen);
}

static int32_t G_FindItemStockEntry(edict_t *shop, uint32_t item_id) {
    stock_t *wares = G_GetStock(shop);
    if (!shop) return -1;
    FOR_LOOP(i, wares->item_count)
        if (wares->items[i].id == item_id) return (int32_t)i;
    return -1;
}

/* Dynamic item stock mirrors Warcraft's neutral-shop natives: supplied
 * current/max values take effect immediately and authored stockRegen owns
 * later replenishment. */
bool G_AddItemStock(edict_t *shop, uint32_t item_id, int32_t current, int32_t maximum) {
    ItemData_t const *item;
    int32_t index;
    uint32_t limit;

    if (!shop || !shop->inuse || !G_ActorHasSkill(shop, "Asid")) return false;
    item = G_ItemData(item_id);
    if (!item || item->id != item_id) return false;

    G_InitItemStock(shop);
    stock_t *wares = G_GetStock(shop); /* Initialization attaches the record for a shop without stock. */
    index = G_FindItemStockEntry(shop, item_id);
    if (index < 0) {
        limit = MIN(wares->item_slots, (uint32_t)MAX_SHOP_STOCK);
        if (wares->item_count >= limit) return false;
        index = (int32_t)wares->item_count++;
    }

    wares->items[index] = (shopStockItem_t){
        .id = item_id,
        .current = MIN(MAX(0, current), MAX(0, maximum)),
        .maximum = MAX(0, maximum),
    };
    G_StartItemRestock(shop, (uint32_t)index);
    return true;
}

void G_RemoveItemStock(edict_t *shop, uint32_t item_id) {
    int32_t index;

    if (!shop || !shop->inuse || !G_ActorHasSkill(shop, "Asid")) return;
    G_InitItemStock(shop);
    stock_t *wares = G_GetStock(shop); /* Initialization attaches the record for a shop without stock. */
    index = G_FindItemStockEntry(shop, item_id);
    if (index < 0) return;
    if ((uint32_t)index + 1u < wares->item_count)
        memmove(&wares->items[index], &wares->items[index + 1],
                (wares->item_count - (uint32_t)index - 1u) * sizeof(wares->items[0]));
    wares->item_count--;
    memset(&wares->items[wares->item_count], 0, sizeof(wares->items[0]));
    G_InvalidateUnitCommands(shop);
}

void G_AddItemStockAll(uint32_t item_id, int32_t current, int32_t maximum) {
    FILTER_EDICTS(shop, shop->inuse && G_ActorHasSkill(shop, "Asid"))
        G_AddItemStock(shop, item_id, current, maximum);
}

void G_RemoveItemStockAll(uint32_t item_id) {
    FILTER_EDICTS(shop, shop->inuse && G_ActorHasSkill(shop, "Asid"))
        G_RemoveItemStock(shop, item_id);
}

static void G_InitUnitStock(edict_t *shop) {
    stock_t *wares = G_GetStock(shop);
    cstring_t units;
    uint32_t limit;

    if (!shop) return;
    if (!wares) { G_SetStockSlots(shop, false, level.stock.unit_slots); wares = G_GetStock(shop); }
    assert(wares);
    if (wares->units_initialized) return;
    wares->units_initialized = true;
    wares->unit_count = 0;
    memset(wares->units, 0, sizeof(wares->units));
    if (!G_IsUnitShop(shop) || !wares->unit_slots) return;

    units = shop->data.UnitProfile->sellUnits;
    limit = MIN(wares->unit_slots, (uint32_t)MAX_SHOP_STOCK);
    PARSE_LIST(units, unit_name, parse_segment) {
        uint32_t unit_id;
        UnitBalance_t const *unit;
        UnitUI_t const *ui;
        uint32_t index;
        uint32_t start_delay;

        if (wares->unit_count >= limit) break;
        if (strlen(unit_name) != 4) {
            fprintf(stderr, "WC3 shop: bad Sellunits '%s' on %.4s\n", unit_name, (cstring_t)&shop->class_id);
            continue;
        }
        memcpy(&unit_id, unit_name, sizeof(unit_id));
        unit = G_UnitBalance(unit_id);
        if (!unit || unit->id != unit_id) {
            fprintf(stderr, "WC3 shop: unresolved Sellunits %.4s on %.4s\n", unit_name, (cstring_t)&shop->class_id);
            continue;
        }
        ui = G_UnitUI(unit_id);
        if (!ui || !ui->modelFile || !*ui->modelFile) {
            fprintf(stderr, "WC3 shop: unit %.4s on unit %.4s has no model\n", unit_name, (cstring_t)&shop->class_id);
            continue;
        }
        index = wares->unit_count++;
        wares->units[index].id = unit_id;
        wares->units[index].maximum = MAX(0, unit->stockMax);
        if (wares->units[index].maximum <= 0) continue;
        start_delay = G_StockDelayMs(unit->stockStart);
        if (!start_delay) {
            wares->units[index].current = wares->units[index].maximum;
        } else {
            wares->units[index].current = 0;
            wares->units[index].delay_start = shop->spawn_time;
            wares->units[index].delay_end = shop->spawn_time + start_delay;
        }
    }
}

static void G_UpdateUnitStockEntry(edict_t *shop, uint32_t index) {
    stock_t *wares = G_GetStock(shop);
    UnitBalance_t const *unit;

    if (!shop || index >= wares->unit_count) return;
    unit = G_UnitBalance(wares->units[index].id);
    if (unit && unit->id == wares->units[index].id)
        G_UpdateStockEntry(&wares->units[index], unit->stockRegen);
}

static int32_t G_FindShopUnitStock(edict_t *shop, uint32_t unit_id) {
    stock_t *wares;
    G_InitUnitStock(shop);
    wares = G_GetStock(shop); /* Initialization attaches the record for a shop without stock. */
    FOR_LOOP(i, shop ? wares->unit_count : 0) {
        if (wares->units[i].id != unit_id) continue;
        G_UpdateUnitStockEntry(shop, i);
        return (int32_t)i;
    }
    return -1;
}

static void G_StartUnitRestock(edict_t *shop, uint32_t index) {
    stock_t *wares = G_GetStock(shop);
    UnitBalance_t const *unit;

    if (!shop || index >= wares->unit_count) return;
    unit = G_UnitBalance(wares->units[index].id);
    if (unit && unit->id == wares->units[index].id)
        G_StartStockRestock(&wares->units[index], unit->stockRegen);
}

static bool G_ShopStockDeadlineReached(shopStockItem_t const *entries, uint32_t count,
                                       uint32_t now) {
    FOR_LOOP(i, count) {
        if (entries[i].delay_end && now >= entries[i].delay_end) return true;
    }
    return false;
}

/* Stock is lazily advanced when a shop card is queried. While a shop is
 * selected, also advance matured timers from the simulation loop and dirty
 * that player's command card so the renewed count is sent without requiring
 * a reselection or another click. */
void G_UpdateSelectedShopStock(gameClient_t *client) {
    edict_t *shop;
    stock_t *wares;
    uint32_t const now = G_Time();
    bool changed = false;

    if (!client) return;
    shop = G_GetMainSelectedUnit(client);
    if (G_CanUseItemShop(client, shop)) {
        G_InitItemStock(shop);
        wares = G_GetStock(shop);
        if (wares && G_ShopStockDeadlineReached(wares->items, wares->item_count, now)) {
            G_UpdateShopItemStock(shop);
            changed = true;
        }
    }
    if (G_CanUseUnitShop(client, shop)) {
        G_InitUnitStock(shop);
        wares = G_GetStock(shop);
        if (wares && G_ShopStockDeadlineReached(wares->units, wares->unit_count, now)) {
            FOR_LOOP(i, wares->unit_count) G_UpdateUnitStockEntry(shop, i);
            changed = true;
        }
    }
    if (changed) G_InvalidateCommands(client);
    /* Unit movement does not inherently dirty the shop command card. Keep
     * the selected patron arrow current without a full per-frame search. */
    if (now >= client->shop_patron_refresh_ms) {
        client->shop_patron_refresh_ms = now + 150u;
        G_UpdateShopPatronEffect(client);
    }
}

static int32_t G_FindUnitStockEntry(edict_t *shop, uint32_t unit_id) {
    stock_t *wares = G_GetStock(shop);
    if (!shop) return -1;
    FOR_LOOP(i, wares->unit_count)
        if (wares->units[i].id == unit_id) return (int32_t)i;
    return -1;
}

/* Asud adds dynamic types alongside the profile's Sellunits. Both share
 * the persisted records; the script's slot budget counts only added types.
 * Match by rawcode, not position: map code can remove and re-add a type. */
static bool G_ProfileSellsUnit(edict_t const *shop, uint32_t id) {
    cstring_t units = shop->data.UnitProfile ? shop->data.UnitProfile->sellUnits : NULL;
    if (!units) return false;
    PARSE_LIST(units, name, parse_segment) {
        if (strlen(name) == 4 && FS_SLKKey(name) == id) return true;
    }
    return false;
}

/* Warcraft's stock natives override the current/max stock immediately; the
 * unit type's authored stockRegen continues to own later replenishment. */
bool G_AddUnitStock(edict_t *shop, uint32_t unit_id, int32_t current, int32_t maximum) {
    UnitBalance_t const *unit;
    int32_t index;

    if (!shop || !shop->inuse || !G_ActorHasSkill(shop, "Asud")) return false;
    unit = G_UnitBalance(unit_id);
    if (!unit || unit->id != unit_id) return false;

    G_InitUnitStock(shop);
    stock_t *wares = G_GetStock(shop); /* Initialization attaches the record for a shop without stock. */
    index = G_FindUnitStockEntry(shop, unit_id);
    if (index < 0) {
        if (!wares->unit_slots || wares->unit_count >= MAX_SHOP_STOCK) return false;
        if (wares->unit_count >= wares->unit_slots && !G_ProfileSellsUnit(shop, unit_id)) {
            uint32_t dynamic = 0;
            FOR_LOOP(i, wares->unit_count)
                if (!G_ProfileSellsUnit(shop, wares->units[i].id)) dynamic++;
            if (dynamic >= wares->unit_slots) return false;
        }
        index = (int32_t)wares->unit_count++;
    }

    wares->units[index] = (shopStockItem_t){
        .id = unit_id,
        .current = MIN(MAX(0, current), MAX(0, maximum)),
        .maximum = MAX(0, maximum),
    };
    G_StartUnitRestock(shop, (uint32_t)index);
    return true;
}

void G_RemoveUnitStock(edict_t *shop, uint32_t unit_id) {
    int32_t index;

    if (!shop || !shop->inuse || !G_ActorHasSkill(shop, "Asud")) return;
    G_InitUnitStock(shop);
    stock_t *wares = G_GetStock(shop); /* Initialization attaches the record for a shop without stock. */
    index = G_FindUnitStockEntry(shop, unit_id);
    if (index < 0) return;
    if ((uint32_t)index + 1u < wares->unit_count)
        memmove(&wares->units[index], &wares->units[index + 1],
                (wares->unit_count - (uint32_t)index - 1u) * sizeof(wares->units[0]));
    wares->unit_count--;
    memset(&wares->units[wares->unit_count], 0, sizeof(wares->units[0]));
    G_InvalidateUnitCommands(shop);
}

void G_AddUnitStockAll(uint32_t unit_id, int32_t current, int32_t maximum) {
    FILTER_EDICTS(shop, shop->inuse && G_ActorHasSkill(shop, "Asud"))
        G_AddUnitStock(shop, unit_id, current, maximum);
}

void G_RemoveUnitStockAll(uint32_t unit_id) {
    FILTER_EDICTS(shop, shop->inuse && G_ActorHasSkill(shop, "Asud"))
        G_RemoveUnitStock(shop, unit_id);
}

bool G_ShopSellsItem(edict_t *shop, uint32_t item_id) {
    return G_IsItemShop(shop) && G_FindShopItemStock(shop, item_id) >= 0;
}

bool G_ShopSellsUnit(edict_t *shop, uint32_t unit_id) {
    return G_IsUnitShop(shop) && G_FindShopUnitStock(shop, unit_id) >= 0;
}

static void G_DisableShopButton(gameCommandButton_t *button, cstring_t reason) {
    size_t used;

    if (!button) return;
    button->disabled = 1;
    if (!reason || !*reason) return;
    used = strlen(button->ubertip);
    snprintf(button->ubertip + used, sizeof(button->ubertip) - used,
             "%s|cffffcc00%s|r", used ? "|n" : "", reason);
}

/* Builds the visible merchandise card while revalidating patron, stock, and resources. */
uint8_t G_GetShopItemButtons(shopItemButtonsParams_t *params) {
    gameClient_t *client = params ? params->client : NULL;
    edict_t *shop = params ? params->shop : NULL;
    stock_t *wares;
    gameCommandButton_t *buttons = params ? params->buttons : NULL;
    uint8_t max_buttons = params ? params->max_buttons : 0;
    edict_t *patron;
    uint8_t count = 0;
    uint32_t stock_count;

    if (!client || !buttons || !max_buttons || !G_CanUseItemShop(client, shop)) return 0;
    memset(buttons, 0, sizeof(*buttons) * max_buttons);
    patron = G_FindShopPatron(client, shop);
    stock_count = G_UpdateShopItemStock(shop);
    wares = G_GetStock(shop); /* The restock pass attaches the record for a shop without stock. */

    FOR_LOOP(i, stock_count) {
        char code[5] = {0};
        char requirement_reason[128] = {0};
        gameCommandButton_t *button;
        ItemData_t const *item;
        uint32_t now;

        if (count >= max_buttons) break;
        memcpy(code, &wares->items[i].id, 4);
        button = &buttons[count];
        if (!G_BuildCommandButton(shop, code, false, 0, button)) continue;
        button->x = count % 4;
        button->y = count / 4;
        item = G_ItemData(wares->items[i].id);
        if (wares->items[i].maximum > 0) button->number = (uint32_t)MAX(0, wares->items[i].current);

        if (!G_ShopItemRequirementsSatisfied(client, wares->items[i].id,
                                              requirement_reason, sizeof(requirement_reason))) {
            G_DisableShopButton(button, requirement_reason);
        } else if (!patron) {
            G_DisableShopButton(button, "No eligible purchaser is nearby.");
        } else if (wares->items[i].current <= 0) {
            G_DisableShopButton(button, "Out of stock.");
            if (wares->items[i].delay_end > wares->items[i].delay_start) {
                now = G_Time();
                button->cooldown_start_time = wares->items[i].delay_start;
                button->cooldown_end_time = wares->items[i].delay_end;
                if (now < wares->items[i].delay_end) {
                    button->cooldown = (float)(wares->items[i].delay_end - now) /
                        (float)(wares->items[i].delay_end - wares->items[i].delay_start);
                }
            }
        } else if (G_FindFreeInventorySlot(patron) < 0) {
            G_DisableShopButton(button, "Inventory is full.");
        } else if (item && client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] < (uint32_t)MAX(0, item->goldcost)) {
            G_DisableShopButton(button, "Not enough gold.");
        } else if (item && client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] < (uint32_t)MAX(0, item->lumbercost)) {
            G_DisableShopButton(button, "Not enough lumber.");
        }
        count++;
    }
    return count;
}


/* SetPlayerUnitAvailableBJ(false) sets a zero type limit for this buyer.
 * It must not consume a card cell or remove the offer for other buyers.
 * Resource shortages, stock timers and positive limits are NOT hidden. */
static bool G_ShopUnitUnavailable(gameClient_t *client, uint32_t id) {
    return G_GetPlayerTechMaxAllowed(client, id) == 0 && !G_BuildAllEnabled();
}

uint8_t G_GetShopUnitButtons(shopItemButtonsParams_t *params) {
    gameClient_t *client = params ? params->client : NULL;
    edict_t *shop = params ? params->shop : NULL;
    stock_t *wares;
    gameCommandButton_t *buttons = params ? params->buttons : NULL;
    uint8_t max_buttons = params ? params->max_buttons : 0;
    edict_t *patron;
    uint8_t count = 0;

    if (!client || !buttons || !max_buttons || !G_CanUseUnitShop(client, shop)) return 0;
    memset(buttons, 0, sizeof(*buttons) * max_buttons);
    G_InitUnitStock(shop);
    wares = G_GetStock(shop); /* Initialization attaches the record for a shop without stock. */
    patron = G_FindUnitShopPatron(client, shop);

    FOR_LOOP(i, wares->unit_count) {
        char code[5] = {0};
        char requirement_reason[128] = {0};
        gameCommandButton_t *button;
        UnitBalance_t const *unit;
        uint32_t now;

        if (count >= max_buttons) break;
        if (G_ShopUnitUnavailable(client, wares->units[i].id)) continue;
        G_UpdateUnitStockEntry(shop, i);
        memcpy(code, &wares->units[i].id, 4);
        button = &buttons[count];
        if (!G_BuildCommandButton(shop, code, false, 0, button)) continue;
        button->x = count % 4;
        button->y = count / 4;
        unit = G_UnitBalance(wares->units[i].id);
        if (wares->units[i].maximum > 0) button->number = (uint32_t)MAX(0, wares->units[i].current);

        if (!patron) {
            G_DisableShopButton(button, "No eligible purchaser is nearby.");
        } else if (G_BalanceIsHero(unit) &&
                   !G_HeroRecruitmentAllowed(client, wares->units[i].id,
                                             requirement_reason, sizeof(requirement_reason))) {
            G_DisableShopButton(button, requirement_reason);
        } else if (wares->units[i].current <= 0) {
            G_DisableShopButton(button, "Out of stock.");
            if (wares->units[i].delay_end > wares->units[i].delay_start) {
                now = G_Time();
                button->cooldown_start_time = wares->units[i].delay_start;
                button->cooldown_end_time = wares->units[i].delay_end;
                if (now < wares->units[i].delay_end) {
                    button->cooldown = (float)(wares->units[i].delay_end - now) /
                        (float)(wares->units[i].delay_end - wares->units[i].delay_start);
                }
            }
        } else if (unit && client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] < (uint32_t)MAX(0, unit->goldCost)) {
            G_DisableShopButton(button, "Not enough gold.");
        } else if (unit && client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] < (uint32_t)MAX(0, unit->lumberCost)) {
            G_DisableShopButton(button, "Not enough lumber.");
        } else if (unit && !G_PlayerHasFoodFor(client, MAX(0, unit->foodUsed))) {
            G_DisableShopButton(button, "Not enough food.");
        }
        count++;
    }
    return count;
}

uint8_t G_GetShopButtons(shopItemButtonsParams_t *params) {
    gameCommandButton_t temp[12];
    shopItemButtonsParams_t sub;
    uint8_t count = 0, added;

    if (!params || !params->buttons || !params->max_buttons) return 0;
    memset(params->buttons, 0, sizeof(*params->buttons) * params->max_buttons);
    sub = *params;
    sub.buttons = temp;

    if (G_CanUseItemShop(params->client, params->shop) && count < params->max_buttons) {
        sub.max_buttons = (uint8_t)MIN((uint32_t)(sizeof(temp) / sizeof(temp[0])), (uint32_t)(params->max_buttons - count));
        added = G_GetShopItemButtons(&sub);
        FOR_LOOP(i, added) {
            params->buttons[count] = temp[i];
            params->buttons[count].x = count % 4;
            params->buttons[count].y = count / 4;
            count++;
        }
    }
    if (G_CanUseUnitShop(params->client, params->shop) && count < params->max_buttons) {
        sub.max_buttons = (uint8_t)MIN((uint32_t)(sizeof(temp) / sizeof(temp[0])), (uint32_t)(params->max_buttons - count));
        added = G_GetShopUnitButtons(&sub);
        FOR_LOOP(i, added) {
            params->buttons[count] = temp[i];
            params->buttons[count].x = count % 4;
            params->buttons[count].y = count / 4;
            count++;
        }
    }
    return count;
}

bool G_ShopPurchaseItem(edict_t *clent, edict_t *shop, uint32_t item_id) {
    stock_t *wares;
    gameClient_t *client = clent ? clent->client : NULL;
    edict_t *patron;
    edict_t *item_ent;
    ItemData_t const *item;
    int32_t stock_index;
    uint32_t gold;
    uint32_t lumber;

    if (!G_CanUseItemShop(client, shop)) return false;
    stock_index = G_FindShopItemStock(shop, item_id);
    if (stock_index < 0) return false;
    wares = G_GetStock(shop); /* The lookup initializes and attaches the stock record. */
    patron = G_FindShopPatron(client, shop);
    if (!patron) {
        G_ShowCommandErrorText(clent, "No eligible purchaser is nearby.");
        return false;
    }
    item = G_ItemData(item_id);
    if (!item || !item->file) return false;
    {
        char reason[128] = {0};
        if (!G_ShopItemRequirementsSatisfied(client, item_id, reason, sizeof(reason))) {
            G_ShowCommandErrorText(clent, reason);
            return false;
        }
    }
    if (wares->items[stock_index].current <= 0) {
        G_ShowCommandErrorKey(clent, "Outofstock", "Out of stock.");
        return false;
    }
    if (G_FindFreeInventorySlot(patron) < 0) {
        G_ShowCommandErrorKey(clent, "Inventoryfull", NULL);
        return false;
    }

    gold = (uint32_t)MAX(0, item->goldcost);
    lumber = (uint32_t)MAX(0, item->lumbercost);
    if (client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] < gold) {
        G_ShowCommandErrorKey(clent, "Nogold", NULL);
        return false;
    }
    if (client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] < lumber) {
        G_ShowCommandErrorKey(clent, "Nolumber", NULL);
        return false;
    }

    item_ent = SP_SpawnAtLocation(item_id, client->ps.number, &shop->s.origin2);
    if (!item_ent || !G_PickupItem(patron, item_ent)) {
        if (item_ent) G_RemoveItem(item_ent);
        return false;
    }

    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] -= gold;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] -= lumber;
    G_RefreshResourceBar(clent);
    wares->items[stock_index].current--;
    G_StartItemRestock(shop, (uint32_t)stock_index);
    G_InvalidateCommands(client);
    /* Sell-item event context: unit=shop (selling), source=patron (buying).
     * eventsolditem stays set through queued trigger execution (same contract as
     * GetEventDamageSource — meaningful only while handling the sell event). */
    eventsolditem = item_ent;
    G_PublishEventWithSource(shop, EVENT_UNIT_SELL_ITEM, patron);
    G_PublishEventWithSource(shop, EVENT_PLAYER_UNIT_SELL_ITEM, patron);
    return true;
}

bool G_ShopPurchaseUnit(edict_t *clent, edict_t *shop, uint32_t unit_id) {
    stock_t *wares;
    gameClient_t *client = clent ? clent->client : NULL;
    edict_t *patron;
    edict_t *unit_ent;
    UnitBalance_t const *unit;
    UnitUI_t const *ui;
    int32_t stock_index;
    uint32_t gold;
    uint32_t lumber;
    vec2_t exit_origin;
    float exit_angle;

    if (!G_CanUseUnitShop(client, shop) || G_ShopUnitUnavailable(client, unit_id)) return false;
    stock_index = G_FindShopUnitStock(shop, unit_id);
    if (stock_index < 0) return false;
    wares = G_GetStock(shop); /* The lookup initializes and attaches the stock record. */
    patron = G_FindUnitShopPatron(client, shop);
    if (!patron) {
        G_ShowCommandErrorText(clent, "No eligible purchaser is nearby.");
        return false;
    }

    unit = G_UnitBalance(unit_id);
    ui = G_UnitUI(unit_id);
    if (!unit || unit->id != unit_id || !ui || !ui->modelFile || !*ui->modelFile) return false;
    if (G_BalanceIsHero(unit)) {
        char requirement_reason[128] = {0};
        if (!G_HeroRecruitmentAllowed(client, unit_id, requirement_reason, sizeof(requirement_reason))) {
            G_ShowCommandErrorText(clent, requirement_reason);
            return false;
        }
    }
    if (wares->units[stock_index].current <= 0) {
        G_ShowCommandErrorKey(clent, "Outofstock", "Out of stock.");
        return false;
    }

    gold = (uint32_t)MAX(0, unit->goldCost);
    lumber = (uint32_t)MAX(0, unit->lumberCost);
    if (client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] < gold) {
        G_ShowCommandErrorKey(clent, "Nogold", NULL);
        return false;
    }
    if (client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] < lumber) {
        G_ShowCommandErrorKey(clent, "Nolumber", NULL);
        return false;
    }
    if (!G_PlayerHasFoodFor(client, MAX(0, unit->foodUsed))) {
        G_ShowCommandErrorKey(clent, G_FoodCommandErrorKey(client, MAX(0, unit->foodUsed)), NULL);
        return false;
    }

    /* Neutral-unit sales are immediate rather than a training queue. Spawn
     * without Birth, find the same deterministic legal exit used by trained
     * units, then activate food only after placement succeeds. */
    unit_ent = SP_SpawnAtLocationNoBirth(unit_id, client->ps.number, &shop->s.origin2);
    if (!unit_ent) return false;
    if (!SP_FindUnitExitPosition(shop, unit_ent, &exit_origin, &exit_angle)) {
        G_FreeEdict(unit_ent);
        return false;
    }

    unit_ent->s.origin2 = exit_origin;
    unit_ent->s.origin.x = exit_origin.x;
    unit_ent->s.origin.y = exit_origin.y;
    unit_ent->s.origin.z = CM_GetHeightAtPoint(exit_origin.x, exit_origin.y);
    unit_ent->s.angle = exit_angle;
    G_ActivateUnitFood(unit_ent);
    if (unit_ent->stand) unit_ent->stand(unit_ent);
    gi.LinkEntity(unit_ent);
    G_UnitEnteredWorld(unit_ent);

    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] -= gold;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] -= lumber;
    G_RefreshResourceBar(clent);
    wares->units[stock_index].current--;
    G_StartUnitRestock(shop, (uint32_t)stock_index);
    if (!G_BalanceIsHero(unit))
        G_PlayerScoreMercenaryHired(client);
    G_InvalidateCommands(client);
    eventsolditem = NULL; /* Item-only callback context does not apply to unit sales. */
    /* GetSellingUnit/GetBuyingUnit resolve from the queued event context;
     * GetSoldUnit is the newly spawned unit, not the purchasing patron. */
    { gameEvent_t *evt = G_PublishEventWithSource(shop, EVENT_UNIT_SELL, patron);
      if (evt) { evt->sold_unit = unit_ent; evt->sold_unit_spawn_time = unit_ent->spawn_time; } }
    { gameEvent_t *evt = G_PublishEventWithSource(shop, EVENT_PLAYER_UNIT_SELL, patron);
      if (evt) { evt->sold_unit = unit_ent; evt->sold_unit_spawn_time = unit_ent->spawn_time; } }
    return true;
}

edict_t *eventsolditem = NULL;

void G_SetPlayerAbilityAvailable(gameClient_t *client, uint32_t abilid, bool avail) {
    uint32_t i;
    if (!client || !abilid) return;
    if (avail) {
        for (i = 0; i < client->jass.disabled_ability_count; i++) {
            if (client->jass.disabled_abilities[i] != abilid) continue;
            client->jass.disabled_abilities[i] =
                client->jass.disabled_abilities[--client->jass.disabled_ability_count];
            G_InvalidateCommands(client);
            return;
        }
        return;
    }
    for (i = 0; i < client->jass.disabled_ability_count; i++)
        if (client->jass.disabled_abilities[i] == abilid) return;
    if (client->jass.disabled_ability_count == client->jass.disabled_ability_capacity) {
        size_t capacity = client->jass.disabled_ability_capacity ?
            client->jass.disabled_ability_capacity * 2 : 8;
        uint32_t *abilities;

        if (capacity < client->jass.disabled_ability_capacity ||
            capacity > SIZE_MAX / sizeof(*abilities)) {
            fprintf(stderr, "SetPlayerAbilityAvailable: disabled ability list capacity overflow\n");
            return;
        }
        abilities = realloc(client->jass.disabled_abilities, capacity * sizeof(*abilities));
        if (!abilities) {
            fprintf(stderr, "SetPlayerAbilityAvailable: unable to grow disabled ability list to %zu entries\n",
                    capacity);
            return;
        }
        client->jass.disabled_abilities = abilities;
        client->jass.disabled_ability_capacity = capacity;
    }
    client->jass.disabled_abilities[client->jass.disabled_ability_count++] = abilid;
    G_InvalidateCommands(client);
}

void G_ClearPlayerAbilityAvailability(gameClient_t *client) {
    if (!client) return;
    free(client->jass.disabled_abilities);
    client->jass.disabled_abilities = NULL;
    client->jass.disabled_ability_count = 0;
    client->jass.disabled_ability_capacity = 0;
}

bool G_IsPlayerAbilityAvailable(gameClient_t const *client, uint32_t abilid) {
    uint32_t i;
    if (!client || !abilid) return true;
    for (i = 0; i < client->jass.disabled_ability_count; i++)
        if (client->jass.disabled_abilities[i] == abilid) return false;
    return true;
}

/* Unmapped owners have no player-wide availability state to consult. Never
 * read the fallback client for neutral or invalid owner numbers. */
bool G_IsUnitAbilityAvailable(edict_t const *unit, uint32_t abilid) {
    gameClient_t const *client;

    if (!unit || !abilid) return true;
    client = G_GetPlayerClientByNumber(unit->s.player);
    return !client || client->ps.number != unit->s.player ||
           G_IsPlayerAbilityAvailable(client, abilid);
}

static float G_ShopPawnRate(void) {
    cstring_t value = Stb_IniCacheFind(&game.config.misc, "Misc", "PawnItemRate");
    float rate;

    if (!value) {
        if (!shop_warned_pawn_rate) {
            fprintf(stderr, "WC3 shop: missing Misc.PawnItemRate; using 0.5\n");
            shop_warned_pawn_rate = true;
        }
        rate = 0.5f;
    } else rate = atof(value);
    return MAX(0.0f, rate);
}

static float G_ShopGiveItemRange(void) {
    cstring_t value = Stb_IniCacheFind(&game.config.misc, "Misc", "GiveItemRange");
    float range;

    if (!value) {
        if (!shop_warned_give_range) {
            fprintf(stderr, "WC3 shop: missing Misc.GiveItemRange; using %.0f\n", ITEM_DROP_RANGE);
            shop_warned_give_range = true;
        }
        range = ITEM_DROP_RANGE;
    } else range = atof(value);
    return MAX(0.0f, range);
}

/* Sells a carried pawnable item only after validating shop authority and authored range. */
bool G_ShopPawnItem(shopPawnItemParams_t *params) {
    edict_t *clent = params ? params->clent : NULL;
    edict_t *shop = params ? params->shop : NULL;
    edict_t *carrier = params ? params->carrier : NULL;
    edict_t *item = params ? params->item : NULL;
    item_t *rec = G_ItemState(item);
    gameClient_t *client = clent ? clent->client : NULL;
    ItemData_t const *data;
    float distance;
    float reach;
    float rate;
    uint32_t gold;
    uint32_t lumber;

    if (!G_CanUseItemShop(client, shop) || !G_ActorHasSkill(shop, "Apit") ||
        !carrier || carrier->s.player != client->ps.number || !rec ||
        rec->carrier != carrier || rec->in_world) return false;
    data = item->data.ItemData ? item->data.ItemData : G_ItemData(item->class_id);
    if (!data) return false;
    if (rec->pawnable_set) { if (!rec->pawnable) return false; }
    else if (!data->pawnable) return false;

    distance = Vector2_distance(&carrier->s.origin2, &shop->s.origin2);
    reach = G_ShopGiveItemRange() + MAX(0.0f, carrier->collision) + MAX(0.0f, shop->collision);
    if (distance > reach) return false;

    rate = G_ShopPawnRate();
    gold = (uint32_t)ceilf((float)MAX(0, data->goldcost) * rate);
    lumber = (uint32_t)ceilf((float)MAX(0, data->lumbercost) * rate);
    G_RemoveItem(item);
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = (uint16_t)MIN((uint32_t)USHRT_MAX,
        (uint32_t)client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] + gold);
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = (uint16_t)MIN((uint32_t)USHRT_MAX,
        (uint32_t)client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] + lumber);
    G_RefreshResourceBar(clent);
    G_InvalidateCommands(client);
    return true;
}
