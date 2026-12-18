#include "g_local.h"
#include "skills/s_skills.h"

/* Keep the native itemtype mapping in one table shared by GetItemType and the
 * random-item selectors. */
uint32_t G_ItemTypeFromClass(cstring_t cls) {
    static struct { cstring_t name; uint32_t type; } const types[] = {
        { "Permanent", 0 }, { "Charged", 1 }, { "PowerUp", 2 }, { "Artifact", 3 },
        { "Purchasable", 4 }, { "Campaign", 5 }, { "Miscellaneous", 6 },
    };
    if (cls) FOR_LOOP(i, sizeof(types) / sizeof(*types)) if (!strcasecmp(cls, types[i].name)) return types[i].type;
    return 7; /* ITEM_TYPE_UNKNOWN */
}

static float G_MiscVectorValue(cstring_t name, uint32_t index) {
    cstring_t value = Stb_IniCacheFind(&game.config.misc, "Misc", name);
    if (!value) {
        return 0;
    }

    for (uint32_t i = 0; i < index; i++) {
        value = strchr(value, ',');
        if (!value) {
            return 0;
        }
        value++;
    }

    return atof(value);
}

static void G_RefreshInventoryUI(edict_t *unit) {
    bool refresh_status = false;
    if (!unit) {
        return;
    }

    /* Player/client edicts occupy the reserved [0, max_clients) range and are
     * intentionally not normal in-use gameplay entities.  Refresh inventory by
     * connection state instead of edict->inuse, otherwise a successful pickup
     * never re-sends LAYER_INVENTORY to the selecting client. */
    FOR_LOOP(i, game.max_clients) {
        edict_t *player = globals.edicts + i;
        if (player->client && player->client->connected &&
            G_IsEntitySelected(player->client, unit)) {
            G_RefreshInventoryLayer(player);
            refresh_status = true;
        }
    }
    if (refresh_status) G_InvalidateUnitInfoPanel(unit);
}

static void G_ShowInventoryFull(edict_t *unit) {
    edict_t *player;

    if (!unit || unit->s.player >= MAX_PLAYERS || !level.mapinfo) {
        return;
    }
    player = G_GetPlayerEntityByNumber(unit->s.player);
    if (player && player->client) {
        G_ShowCommandErrorKey(player, "Inventoryfull", NULL);
    }
}

cstring_t G_ItemAbilityList(edict_t const *item) {
    cstring_t abilities;

    if (!item || !item->class_id) return NULL;

    /* abilList is authored on ItemData.slk. Prefer the normalized typed row:
     * FindConfigValue() searches the TXT/INI configuration tables and cannot
     * be relied on to find this SLK field. Keep the config lookup only as a
     * compatibility fallback for hand-authored/custom data that did not make
     * it into the typed item row. */
    if (item->data.ItemData && item->data.ItemData->abilList && *item->data.ItemData->abilList)
        return item->data.ItemData->abilList;

    abilities = FindConfigValue(GetClassName(item->class_id), "abilList");
    return abilities && *abilities ? abilities : NULL;
}

uint32_t G_ItemCooldownCode(edict_t const *item, uint32_t ability_code) {
    ItemData_t const *data;
    if (!item) return ability_code;
    data = item->data.ItemData ? item->data.ItemData : G_ItemData(item->class_id);
    if (!data || data->ignoreCD) return 0;
    return data->cooldownID && strlen(data->cooldownID) == 4 ?
        FS_SLKKey(data->cooldownID) : ability_code;
}

void G_StartItemCooldown(edict_t *unit, edict_t const *item, uint32_t ability_code, uint32_t level) {
    uint32_t const cooldown_code = G_ItemCooldownCode(item, ability_code);
    float const duration = S_SpellNumber(ability_code, ABILITY_NUMBER_COOLDOWN, level);
    if (unit && cooldown_code && duration > 0.0f)
        S_SpellStartCooldownDuration(unit, cooldown_code, duration);
}

static bool G_ItemSendAbilityMessage(edict_t *unit, edict_t const *item, abilityMsg_t msg) {
    abilityCall_t call = MAKE(abilityCall_t, .source_item = (edict_t *)item,
                              .source_item_spawn_time = item ? item->spawn_time : 0);
    return G_IsItem((edict_t *)item) && S_UnitAbilityMessage(unit, msg, &call);
}

bool G_ItemAbilitiesPreventDrop(edict_t *unit, edict_t const *item) {
    return G_ItemSendAbilityMessage(unit, item, A_ITEM_PREVENT_DROP);
}

bool G_ItemAbilityScriptedRemove(edict_t *unit, edict_t const *item) {
    return G_ItemSendAbilityMessage(unit, item, A_ITEM_SCRIPT_REMOVE);
}

bool G_ItemAbilityScriptedReattach(edict_t *unit, edict_t const *item) {
    return G_ItemSendAbilityMessage(unit, item, A_ITEM_SCRIPT_REATTACH);
}

/* ItemData stores passive effects as an ability list; the item rawcode itself
 * is not an ability code. */
static void G_ApplyItemStats(edict_t *unit, edict_t const *item, bool apply) {
    cstring_t abilities;

    /* Item-use permission gates gaining passive item effects, but removal must
     * always reverse effects that were already applied. The permission can
     * change while an item is carried (custom abilities/tech/scripted data),
     * and blocking A_ITEM_REMOVE would leak the old stat bonus after a drop. */
    if (apply && !G_InventoryCanUseItems(unit)) return;
    abilities = G_ItemAbilityList(item);
    if (!abilities || !*abilities) return;
    PARSE_LIST(abilities, ability, parse_segment) {
        abilityitem_t entry = S_AbilityItem(FS_SLKKey(ability));
        abilityCall_t call = MAKE(abilityCall_t, .item = &entry,
                                  .source_item = (edict_t *)item,
                                  .source_item_spawn_time = item->spawn_time);
        S_AbilityMessage(unit, apply ? A_ITEM_ADD : A_ITEM_REMOVE, &call);
    }
    S_AuraProviderOwnershipChanged(unit);
    /* The info panel shows the new stats right away, not at the next selection. */
    FOR_LOOP(i, game.max_clients) {
        if (game.clients[i].connected && G_IsEntitySelected(game.clients + i, unit))
            game.clients[i].selection_dirty = true;
    }
}

void SP_SpawnItem(edict_t *self) {
    item_t *rec;
    PATHSTR model_filename;
    cstring_t model;
    float scale;

    if (!self || !(model = self->data.ItemData->file)) {
        return;
    }
    strlcpy(model_filename, model, sizeof(model_filename));
    self->s.model = G_RegisterModel(model_filename);
    /* World items do not run the unit animation state machine. Start them on
     * their authored idle frame instead of frame 0, which can fall outside
     * every sequence and leave sequence-keyed geoset alpha at its static
     * default (visible). Some item models use those hidden geosets for wakes
     * or other presentation meshes. */
    animation_t const *stand = G_GetAnimation(self->s.model, "Stand");
    if (stand && stand->interval[1] > stand->interval[0]) {
        self->s.frame = stand->interval[0];
    }
    scale = self->data.ItemData->scale;
    if (scale > 0) {
        self->s.scale = scale;
    }
    self->s.radius = self->data.ItemData->selectionSize;
#ifndef USE_SHADOWMAPS
    self->s.shadow = G_LoadShadowTexture(Stb_IniCacheFind(&game.config.misc, "Misc", "ItemShadowFile"), false);
    self->s.shadow_rect = ShadowPackRect(
        G_MiscVectorValue("ItemShadowOffset", 0),
        G_MiscVectorValue("ItemShadowOffset", 1),
        G_MiscVectorValue("ItemShadowSize", 0),
        G_MiscVectorValue("ItemShadowSize", 1));
#endif
    self->movetype = MOVETYPE_NONE;
    self->targtype = TARG_ITEM;
    /* Initialize widget life once, not on pickup, transfer, or load. A
     * missing HP column remains unset; subsequent SetWidgetLife wins. */
    if (self->data.ItemData->HP > 0) {
        self->health.value = self->health.max_value = (float)self->data.ItemData->HP;
    }
    rec = G_AddItem(self);
    rec->carrier = NULL;
    rec->inventory_slot = -1;
    rec->in_world = true;
    rec->drop_id = 0;
    rec->charges = (uint32_t)MAX(0, (int32_t)(G_ItemData(self->class_id) ? G_ItemData(self->class_id)->uses : 0));
}

/* Reject other entity kinds before traversing optional state; callers can reuse the validated record. */
item_t *G_ItemState(edict_t const *item) {
    if (!item || !item->inuse || !item->class_id || item->targtype != TARG_ITEM) return NULL;
    item_t *rec = G_GetItem(item);
    return rec && (rec->in_world || rec->carrier || rec->pending_use_removal ||
        (item->data.ItemData && item->data.ItemData->file)) ? rec : NULL;
}

bool G_IsItem(edict_t const *item) { return G_ItemState(item) != NULL; }

/* The item currently being visited by EnumItemsInRect, read back by the
 * GetEnumItem native inside the enum action (mirrors currentdestructable). */
edict_t *currentenumitem = NULL;

static uint32_t G_InventoryRequiredUpgrade(uint32_t ability_id) {
    /* Stock unit-inventory abilities are present on the unit before the race
     * Backpack upgrade is researched. UpgradeData effects are not normalized
     * yet, so keep this small stock dependency table explicit until that data
     * becomes authoritative here. Hero/custom AInv-derived abilities remain
     * immediately available. */
    switch (ability_id) {
        case MAKEFOURCC('A','i','h','n'): return MAKEFOURCC('R','h','p','m');
        case MAKEFOURCC('A','i','o','n'):
        case MAKEFOURCC('A','p','a','k'): return MAKEFOURCC('R','o','p','m');
        case MAKEFOURCC('A','i','e','n'): return MAKEFOURCC('R','e','p','m');
        case MAKEFOURCC('A','i','u','n'): return MAKEFOURCC('R','u','p','m');
        default: return 0;
    }
}

/* Changing a player's Backpack research changes the *effective* inventory
 * capacity and permissions of owned carriers. Command-card invalidation alone
 * does not rebuild LAYER_INVENTORY for an already selected carrier. Refresh
 * its focused presentation for every viewer, including shared-control allies.
 * This remains generic: object data chooses the inventory ability and the
 * player-tech table chooses whether that ability is unlocked. */
void G_RefreshInventoryAfterTechChange(gameClient_t const *owner, uint32_t techid) {
    if (!owner || !techid || !globals.edicts) return;
    if (techid != MAKEFOURCC('R','h','p','m') &&
        techid != MAKEFOURCC('R','o','p','m') &&
        techid != MAKEFOURCC('R','e','p','m') &&
        techid != MAKEFOURCC('R','u','p','m')) return;

    FOR_LOOP(i, game.max_clients) {
        edict_t *player = globals.edicts + i;
        edict_t *focused;
        cstring_t abilities;
        bool affected = false;
        if (!player->client || !player->client->connected) continue;
        focused = G_GetMainSelectedUnit(player->client);
        if (!focused || focused->s.player != owner->ps.number ||
            !focused->data.UnitAbilities) continue;
        abilities = focused->data.UnitAbilities->abilList;
        if (!abilities) continue;
        PARSE_LIST(abilities, abil, parse_segment) {
            if (strlen(abil) == 4 && G_InventoryRequiredUpgrade(FS_SLKKey(abil)) == techid) {
                affected = true;
                break;
            }
        }
        if (affected) G_RefreshInventoryLayer(player);
    }
}

static bool G_InventoryAbilityAvailable(edict_t const *unit, cstring_t ability) {
    uint32_t ability_id;
    uint32_t required_upgrade;
    gameClient_t *owner;

    if (!unit || !ability || strlen(ability) != 4) return false;
    memcpy(&ability_id, ability, sizeof(ability_id));
    required_upgrade = G_InventoryRequiredUpgrade(ability_id);
    if (!required_upgrade) return true;

    owner = G_GetPlayerClientByNumber(unit->s.player);
    if (!owner || owner->ps.number != unit->s.player) return false;
    return G_GetPlayerTechResearchedLevel(owner, required_upgrade) > 0;
}

/* Classic ROC has a built-in six-slot hero inventory and no AInv data row.
 * AIab/AIa6 are attribute bonuses, never inventory aliases. An authored AInv
 * row (including zero capacity) remains authoritative when present. */
static bool G_UsesClassicHeroInventory(edict_t const *unit, cstring_t ability) {
    return !strcmp(ability, "AInv") && G_IsReignOfChaosMap(level.mapinfo) &&
        G_UnitIsHero(unit) && !G_AbilityDataName(ability)->id;
}

static bool G_InventoryAbilityFlag(edict_t const *unit, uint32_t data_index, bool roc_hero_default) {
    cstring_t abilities = NULL;
    bool has_inventory_ability = false;

    if (!unit || !unit->inuse) return false;
    if (unit->data.UnitAbilities) abilities = unit->data.UnitAbilities->abilList;
    if (abilities) {
        PARSE_LIST(abilities, abil, parse_segment) {
            abilityLevel_t const *ability_level;
            uint32_t const code = G_AbilityCodeName(abil);

            if (code != MAKEFOURCC('A','I','n','v')) continue;
            has_inventory_ability = true;
            if (!G_InventoryAbilityAvailable(unit, abil)) continue;
            if (G_UsesClassicHeroInventory(unit, abil)) return roc_hero_default;
            ability_level = G_AbilityLevel(FS_SLKKey(abil), 1);
            return ability_level &&
                   data_index < sizeof(ability_level->data) / sizeof(ability_level->data[0]) &&
                   ability_level->data[data_index].number != 0.0f;
        }
    }

    /* Reign of Chaos synthesizes the normal hero inventory when no inventory
     * ability is authored. That stock hero inventory can use items and does
     * not drop them on death; callers supply the appropriate default. */
    if (!has_inventory_ability && G_IsReignOfChaosMap(level.mapinfo) && G_UnitIsHero(unit))
        return roc_hero_default;
    return false;
}

bool G_InventoryCanUseItems(edict_t const *unit) {
    /* inv3 / DataC: heroes may use/equip item abilities; Backpack carriers
     * such as Aihn have this disabled and therefore only transport items. */
    return G_InventoryAbilityFlag(unit, 2, true);
}

bool G_InventoryCanGetItems(edict_t const *unit) {
    /* inv4 / DataD gates player-issued pickup orders. Scripted/native item
     * insertion deliberately uses G_PickupItem/G_AddItemToSlot directly,
     * matching Warsmash's giveItem path which bypasses canGetItems. */
    return G_InventoryAbilityFlag(unit, 3, true);
}

bool G_InventoryCanDropItems(edict_t const *unit) {
    /* inv5 / DataE gates player-issued drop/handoff orders. ItemData.droppable
     * (plus SetItemDroppable overrides) is a separate per-item gate. */
    return G_InventoryAbilityFlag(unit, 4, true);
}

bool G_ItemDroppable(edict_t const *item) {
    item_t *rec = G_ItemState(item);
    ItemData_t const *data;

    if (!rec) return false;
    if (rec->droppable_set) return rec->droppable;
    data = item->data.ItemData ? item->data.ItemData : G_ItemData(item->class_id);
    if (!data || !data->id) {
        fprintf(stderr, "WC3 ItemData: row unresolved for item %.4s; drop rejected\n",
                (cstring_t)&item->class_id);
        return false;
    }
    return data->droppable;
}

static bool G_InventoryDropsItemsOnDeath(edict_t const *unit) {
    /* inv2 / DataB: ordinary Backpack carriers drop their contents, while the
     * stock hero inventory retains items across death/revival. */
    return G_InventoryAbilityFlag(unit, 1, false);
}

static uint32_t G_InventoryAbilityCapacity(edict_t const *unit, cstring_t ability) {
    int32_t capacity;

    if (!unit || !ability || strlen(ability) != 4) return 0;
    capacity = (int32_t)AB_Data(ability, 1, 1); /* inv1 / Item Capacity */
    if (G_UsesClassicHeroInventory(unit, ability)) return MAX_INVENTORY;
    if (capacity < 0 || !G_AbilityDataName(ability)->id) {
        fprintf(stderr, "G_InventoryCapacity: %.4s inventory ability %.4s has invalid inv1=%ld\n",
                (char *)&unit->class_id, ability, (long)capacity);
        return 0;
    }
    return (uint32_t)MIN(capacity, MAX_INVENTORY);
}

uint32_t G_InventoryCapacity(edict_t const *unit) {
    cstring_t abilities = NULL;
    bool has_inventory_ability = false;

    if (!unit || !unit->inuse) return 0;
    if (unit->data.UnitAbilities) abilities = unit->data.UnitAbilities->abilList;
    if (abilities) {
        PARSE_LIST(abilities, abil, parse_segment) {
            uint32_t const code = G_AbilityCodeName(abil);
            if (code != MAKEFOURCC('A','I','n','v')) continue;
            has_inventory_ability = true;
            if (!G_InventoryAbilityAvailable(unit, abil)) continue;
            return G_InventoryAbilityCapacity(unit, abil);
        }
    }

    /* Restore the classic hero inventory when no inventory ability is authored.
     * ROC map formats are <= 24; TFT/custom data may
     * intentionally omit inventory, so do not synthesize there. */
    if (!has_inventory_ability && G_IsReignOfChaosMap(level.mapinfo) && G_UnitIsHero(unit))
        return G_InventoryAbilityCapacity(unit, "AInv");
    return 0;
}

bool G_UnitHasInventory(edict_t *unit) {
    return G_InventoryCapacity(unit) > 0;
}

uint32_t G_ItemCharges(edict_t const *item) {
    item_t const *rec = G_ItemState(item);
    return rec ? rec->charges : 0;
}

/* Attaching inventory state is independent of how an item was obtained.
 * In particular, a script refund is not a second pickup or a score event. */
static void G_StoreItemInSlot(edict_t *unit, edict_t *item, item_t *rec, uint32_t slot) {
    item->s.renderfx |= RF_HIDDEN;
    item->svflags |= SVF_NOCLIENT;
    rec->in_world = false;
    rec->carrier = unit;
    rec->inventory_slot = (int32_t)slot;
    G_InitInventory(unit);
    unit->inventory->slots[slot] = item;
    G_ApplyItemStats(unit, item, true);
    G_RefreshInventoryUI(unit);
}

void G_SetItemCharges(edict_t *item, uint32_t charges) {
    item_t *rec = G_ItemState(item);
    if (!rec || rec->charges == charges) return;
    rec->charges = charges;
    if (rec->carrier) G_RefreshInventoryUI(rec->carrier);
    /* The final use hides a perishable until the queued use event returns.
     * SetItemCharges can refund that same item from the event. Never give it
     * to a different lifetime of its old carrier or overwrite a new item. */
    edict_t *unit = rec->pending_use_carrier;
    if (charges && rec->pending_use_removal && unit && unit->inuse &&
        unit->spawn_time == rec->pending_use_carrier_spawn_time && !G_IsDeferredFree(unit)) {
        int32_t slot = rec->pending_use_slot;
        if (slot < 0 || (uint32_t)slot >= G_InventoryCapacity(unit) || G_InventoryItem(unit, slot))
            slot = G_FindFreeInventorySlot(unit);
        if (slot < 0) return;
        rec->pending_use_removal = false;
        rec->pending_use_carrier = NULL;
        rec->pending_use_carrier_spawn_time = 0;
        rec->pending_use_slot = -1;
        G_StoreItemInSlot(unit, item, rec, (uint32_t)slot);
    }
}

void G_ConsumeItemCharge(edict_t *item) {
    item_t *rec = G_ItemState(item);
    if (!rec || !item->data.ItemData || rec->charges == 0) return;

    /* All charged item uses decrement charges. Perishable only controls the
     * zero-charge lifetime: Warsmash removes perishables, while reusable
     * zero-charge items remain held. Avoid publishing a transient zero-charge
     * copy immediately before final perishable removal. */
    if (rec->charges == 1 && item->data.ItemData->perishable) {
        rec->charges = 0;
        G_RemoveItem(item);
        return;
    }
    G_SetItemCharges(item, rec->charges - 1);
}

static void G_RetainConsumedItemForUseEvent(edict_t *item) {
    item_t *rec = G_ItemState(item);
    edict_t *carrier;
    int32_t slot;

    if (!rec || rec->pending_use_removal) return;
    carrier = rec->carrier;
    slot = rec->inventory_slot;
    rec->pending_use_carrier = carrier;
    rec->pending_use_carrier_spawn_time = carrier ? carrier->spawn_time : 0;
    rec->pending_use_slot = slot;
    if (carrier && carrier->inuse) {
        if (slot < 0 || slot >= MAX_INVENTORY || G_InventoryItem(carrier, slot) != item) {
            slot = -1;
            FOR_LOOP(i, MAX_INVENTORY) {
                if (G_InventoryItem(carrier, i) == item) { slot = (int32_t)i; break; }
            }
        }
        if (slot >= 0) {
            G_ApplyItemStats(carrier, item, false);
            carrier->inventory->slots[slot] = NULL;
        }
        G_RefreshInventoryUI(carrier);
    }

    gi.UnlinkEntity(item);
    rec->carrier = NULL;
    rec->inventory_slot = -1;
    rec->in_world = false;
    rec->pending_use_removal = true;
    item->s.renderfx |= RF_HIDDEN;
    item->svflags |= SVF_NOCLIENT;
    level.pending_consumed_item_cleanup = true;
}

void G_CompleteItemUse(edict_t *unit, edict_t *item) {
    item_t *rec = G_ItemState(item);
    if (!unit || !unit->inuse || !rec || rec->pending_use_removal) return;

    /* Some successful uses, especially permanent tomes, do not alter the
     * item's charges or inventory slot. Still refresh attributes/statuses. */
    G_InvalidateUnitInfoPanel(unit);
    G_PublishEventWithSource(unit, EVENT_PLAYER_UNIT_USE_ITEM, item);
    G_PublishEventWithSource(unit, EVENT_UNIT_USE_ITEM, item);

    /* A one-charge perishable has to leave gameplay immediately, but its JASS
     * handle remains observable as GetManipulatedItem() until the queued event
     * and any sleeping response action have released that event context. */
    if (item->data.ItemData && rec->charges == 1 && item->data.ItemData->perishable) {
        rec->charges = 0;
        G_RetainConsumedItemForUseEvent(item);
        return;
    }
    G_ConsumeItemCharge(item);
}

static bool G_ConsumedItemHasQueuedEvent(edict_t const *item) {
    if (!item) return false;
    for (uint32_t i = level.events.read; i < level.events.write; i++) {
        gameEvent_t const *evt = &level.events.queue[i % MAX_EVENT_QUEUE];
        if (evt->source == item &&
            (!evt->source_spawn_tracked || evt->source_spawn_time == item->spawn_time))
            return true;
    }
    return false;
}

void G_RunConsumedItemFrees(void) {
    if (!level.pending_consumed_item_cleanup) return;
    level.pending_consumed_item_cleanup = false;

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *item = globals.edicts + i;
        item_t *rec = item->inuse && item->targtype == TARG_ITEM ? G_GetItem(item) : NULL;
        if (!rec || !rec->pending_use_removal) continue;
        if (G_ConsumedItemHasQueuedEvent(item) ||
            (level.vm && jass_context_references_entity(level.vm, item))) {
            level.pending_consumed_item_cleanup = true;
            continue;
        }
        if (rec->pending_use_carrier && rec->pending_use_carrier->inuse &&
            rec->pending_use_carrier->spawn_time == rec->pending_use_carrier_spawn_time &&
            !G_IsDeferredFree(rec->pending_use_carrier)) {
            abilityCall_t call = MAKE(abilityCall_t, .source_item = item,
                                      .source_item_spawn_time = item->spawn_time);
            S_UnitAbilityMessage(rec->pending_use_carrier, A_ITEM_FINALIZE, &call);
        }
        G_FreeEdict(item);
    }
}

int32_t G_FindFreeInventorySlot(edict_t const *unit) {
    uint32_t capacity = G_InventoryCapacity(unit);

    FOR_LOOP(i, capacity) if (!G_InventoryItem(unit, i)) return (int32_t)i;
    return -1;
}

/* A zero-slot inventory may still use a rune or ability-less quest powerup.
 * Ordinary items still require an available inventory slot. */
static bool G_IsAbilitylessPowerup(edict_t const *item);
static bool G_CanConsumePickupPowerup(edict_t *unit, edict_t *item) {
    return G_InventoryCanUseItems(unit) &&
           (S_ItemPowerup(unit, item).ability || G_IsAbilitylessPowerup(item));
}

bool G_CanPickupItem(edict_t *unit, edict_t *item) {
    item_t *rec = G_ItemState(item);
    if (!G_UnitIsWorldActive(unit) || G_IsDeferredFree(unit) || M_IsDead(unit) ||
        !rec || G_IsDeferredFree(item) ||
        (!G_UnitHasInventory(unit) && !G_CanConsumePickupPowerup(unit, item))) {
        return false;
    }
    return rec->in_world && !rec->carrier && rec->inventory_slot == -1 &&
           !(item->s.renderfx & RF_HIDDEN) && !(item->svflags & SVF_NOCLIENT);
}

bool G_AddItemToSlotInternal(edict_t *unit, edict_t *item, uint32_t slot, bool publish_event) {
    item_t *rec = G_GetItem(item);
    if (slot >= G_InventoryCapacity(unit) || !G_CanPickupItem(unit, item) || G_InventoryItem(unit, slot)) {
        return false;
    }

    gi.UnlinkEntity(item);
    G_StoreItemInSlot(unit, item, rec, slot);
    if (publish_event) {
        G_PlayerScoreItemGained(unit);
        G_PublishEventWithSource(unit, EVENT_PLAYER_UNIT_PICKUP_ITEM, item);
        G_PublishEventWithSource(unit, EVENT_UNIT_PICKUP_ITEM, item);
    }
    return true;
}

bool G_AddItemToSlot(edict_t *unit, edict_t *item, uint32_t slot) {
    return G_AddItemToSlotInternal(unit, item, slot, true);
}

/* Transfer a carried item without manufacturing a world item. Native callers
 * may move an item regardless of player-issued drop permissions; order callers
 * validate those permissions before beginning an approach. The source and
 * recipient inventories change together only after every check succeeds. */
static bool G_TransferCarriedItemInternal(edict_t *recipient, edict_t *item, bool publish_drop) {
    item_t *rec = G_ItemState(item);
    edict_t *source;
    int32_t source_slot, target_slot;

    if (!rec || rec->in_world || rec->pending_use_removal ||
        !recipient || !recipient->inuse || recipient->targtype == TARG_ITEM ||
        G_GetDestructable(recipient) || recipient->client || M_IsDead(recipient) ||
        !G_UnitHasInventory(recipient))
        return false;
    source = rec->carrier;
    source_slot = rec->inventory_slot;
    if (!source || !source->inuse || source_slot < 0 || source_slot >= MAX_INVENTORY ||
        G_InventoryItem(source, source_slot) != item) return false;
    if (source == recipient) return true;
    /* Ability-bound items (notably the filled Soul Gem) are never transferable
     * to a different carrier, even through a scripted UnitAddItem. Plain
     * ItemData.droppable=false remains bypassable by scripted natives. */
    if (G_ItemAbilitiesPreventDrop(source, item)) return false;
    target_slot = G_FindFreeInventorySlot(recipient);
    if (target_slot < 0) return false;

    G_ApplyItemStats(source, item, false);
    source->inventory->slots[source_slot] = NULL;
    G_InitInventory(recipient);
    recipient->inventory->slots[target_slot] = item;
    rec->carrier = recipient;
    rec->inventory_slot = target_slot;
    G_ApplyItemStats(recipient, item, true);
    G_RefreshInventoryUI(source);
    G_RefreshInventoryUI(recipient);
    if (publish_drop) {
        G_PublishEventWithSource(source, EVENT_PLAYER_UNIT_DROP_ITEM, item);
        G_PublishEventWithSource(source, EVENT_UNIT_DROP_ITEM, item);
    }
    G_PublishEventWithSource(recipient, EVENT_PLAYER_UNIT_PICKUP_ITEM, item);
    G_PublishEventWithSource(recipient, EVENT_UNIT_PICKUP_ITEM, item);
    return true;
}

bool G_TransferCarriedItem(edict_t *recipient, edict_t *item) {
    return G_TransferCarriedItemInternal(recipient, item, false);
}

/* Ability-less powerups such as campaign Shimmerweed are quest pickups,
 * not inventory items. Keep ability-bearing powerups on the existing ability
 * dispatch path; an unsupported ability must not silently lose its effect. */
static bool G_IsAbilitylessPowerup(edict_t const *item) {
    cstring_t abilities;
    if (!G_IsItem(item) || !item->data.ItemData || !item->data.ItemData->powerup)
        return false;
    abilities = G_ItemAbilityList(item);
    return !abilities || !*abilities || !strcmp(abilities, "_");
}

static void G_CompletePowerupUse(edict_t *unit, edict_t *item) {
    /* Power-up effects can change Hero attributes without changing an
     * inventory slot or a charge count. Dirty the status panel after a rune
     * or tome pickup independently of the inventory refresh. */
    G_InvalidateUnitInfoPanel(unit);
    G_PublishEventWithSource(unit, EVENT_PLAYER_UNIT_PICKUP_ITEM, item);
    G_PublishEventWithSource(unit, EVENT_UNIT_PICKUP_ITEM, item);
    G_PublishEventWithSource(unit, EVENT_PLAYER_UNIT_USE_ITEM, item);
    G_PublishEventWithSource(unit, EVENT_UNIT_USE_ITEM, item);
    G_GetItem(item)->charges = 0;
    G_RetainConsumedItemForUseEvent(item);
}

bool G_PickupItem(edict_t *unit, edict_t *item) {
    abilityitem_t powerup = S_ItemPowerup(unit, item);
    int32_t slot;
    bool added;

    if (powerup.ability && G_CanPickupItem(unit, item)) {
        abilityCall_t call = MAKE(abilityCall_t, .item = &powerup, .source_item = item, .source_item_spawn_time = item->spawn_time);
        bool const used = S_AbilityMessage(unit, A_ITEM_USE, &call);
        /* Resurrection is a validated use: with no legal corpse, WC3 reports
         * failure and leaves the powerup in the world. Other supported runes
         * keep their consume-on-touch behavior even when no target qualifies. */
        if (!used && (powerup.ability->proc == CAbilityItemResurrection ||
                      powerup.ability->proc == CAbilityItemRebirth)) return false;
        G_QueueOwnerSoundAlias(unit, "ItemGet");
        G_CompletePowerupUse(unit, item);
        return true;
    }
    if (G_CanConsumePickupPowerup(unit, item) &&
        G_IsAbilitylessPowerup(item) && G_CanPickupItem(unit, item)) {
        G_InvalidateUnitInfoPanel(unit);
        G_QueueOwnerSoundAlias(unit, "ItemGet");
        G_PublishEventWithSource(unit, EVENT_PLAYER_UNIT_PICKUP_ITEM, item);
        G_PublishEventWithSource(unit, EVENT_UNIT_PICKUP_ITEM, item);
        /* A quest powerup is consumed just once even without an ability.
         * Retain its live handle for pickup-trigger callbacks, but do not
         * fabricate a use-item event for an ability-less pickup. There is
         * no use to spend its charges: scripts may copy or merge the whole
         * stack during the pickup event. The pending flag prevents reuse. */
        G_RetainConsumedItemForUseEvent(item);
        return true;
    }
    slot = G_FindFreeInventorySlot(unit);
    if (slot < 0) {
        return false;
    }
    added = G_AddItemToSlot(unit, item, (uint32_t)slot);
    if (added) G_QueueOwnerSoundAlias(unit, "ItemGet");
    return added;
}

static void G_StopPickupOrder(edict_t *unit) {
    unit->goalentity = NULL;
    if (unit->stand) {
        unit->stand(unit);
    } else {
        unit_stand(unit);
    }
}

static void G_PickupItemThink(edict_t *unit) {
    edict_t *item = unit->goalentity;
    float distance;
    float move_distance;

    /* Tech or an ability override may revoke player pickup permission while
     * the carrier is walking. Recheck at execution, not just at order issue. */
    if (!G_InventoryCanGetItems(unit) || !G_CanPickupItem(unit, item)) {
        G_StopPickupOrder(unit);
        return;
    }
    if (G_FindFreeInventorySlot(unit) < 0 && !G_CanConsumePickupPowerup(unit, item)) {
        G_ShowInventoryFull(unit);
        G_StopPickupOrder(unit);
        return;
    }

    distance = M_DistanceToGoal(unit);
    if (distance <= ITEM_PICKUP_RANGE) {
        if (!G_PickupItem(unit, item) && G_FindFreeInventorySlot(unit) < 0 &&
            !G_CanConsumePickupPowerup(unit, item)) {
            G_ShowInventoryFull(unit);
        }
        G_StopPickupOrder(unit);
        return;
    }

    move_distance = unit_movedistance(unit);
    if (move_is_blocked(unit, distance, move_distance)) {
        G_StopPickupOrder(unit);
        return;
    }
    unit_changeangle(unit);
    unit_moveindirection(unit);
}

static umove_t item_move_pickup = { "walk", G_PickupItemThink, NULL, CAbilityInventory, .travel = true };

bool G_UnitIsPickingUpItem(edict_t const *unit) {
    return unit && unit->currentmove == &item_move_pickup && G_IsItem(unit->goalentity);
}

bool G_OrderPickupItem(edict_t *unit, edict_t *item) {
    if (!G_InventoryCanGetItems(unit) || !G_CanPickupItem(unit, item) ||
        (unit->aiflags & AI_IMMOBILE)) {
        return false;
    }
    if (G_FindFreeInventorySlot(unit) < 0 && !G_CanConsumePickupPowerup(unit, item)) {
        G_ShowInventoryFull(unit);
        return false;
    }

    unit->goalentity = item;
    move_reset_progress(unit);
    unit_setmove(unit, &item_move_pickup);
    return true;
}

static bool G_DropItemAtInternal(edict_t *unit, uint32_t slot, vec2_t const *position, bool play_sound) {
    edict_t *item;
    item_t *rec;
    vec2_t drop_position;

    if (!unit || !position || slot >= (uint32_t)G_InventoryCapacity(unit)) {
        return false;
    }
    item = G_InventoryItem(unit, slot);
    rec = G_GetItem(item);
    if (!G_IsItem(item) || rec->carrier != unit || rec->inventory_slot != (int32_t)slot ||
        rec->in_world) {
        return false;
    }

    /* Warsmash finishes a point drop through setPointAndCheckUnstuck rather
     * than assigning the requested coordinates blindly. Reuse OpenRealm's
     * deterministic WC3 unstuck search so blocked terrain resolves to a legal
     * nearby position while preserving the requested point as its fallback. */
    drop_position = *position;
    G_FindUnitUnstuckPosition(item, position, &drop_position);

    G_ApplyItemStats(unit, item, false);
    unit->inventory->slots[slot] = NULL;
    rec->carrier = NULL;
    rec->inventory_slot = -1;
    rec->in_world = true;
    item->s.origin.x = drop_position.x;
    item->s.origin.y = drop_position.y;
    item->s.origin.z = CM_GetHeightAtPoint(drop_position.x, drop_position.y);
    item->s.origin2 = drop_position;
    item->s.renderfx &= ~RF_HIDDEN;
    item->svflags &= ~SVF_NOCLIENT;
    gi.LinkEntity(item);
    G_RefreshInventoryUI(unit);
    if (play_sound) G_QueueOwnerSoundAlias(unit, "ItemDrop");
    return true;
}

bool G_DropItemAt(edict_t *unit, uint32_t slot, vec2_t const *position) {
    edict_t *item;

    if (!unit || slot >= (uint32_t)G_InventoryCapacity(unit)) return false;
    item = G_InventoryItem(unit, slot);
    if (!G_ItemDroppable(item) || G_ItemAbilitiesPreventDrop(unit, item)) return false;
    return G_DropItemAtInternal(unit, slot, position, true);
}

bool G_DropItemAtScripted(edict_t *unit, uint32_t slot, vec2_t const *position) {
    if (unit && slot < G_InventoryCapacity(unit) &&
        G_ItemAbilitiesPreventDrop(unit, G_InventoryItem(unit, slot))) return false;
    return G_DropItemAtInternal(unit, slot, position, true);
}

bool G_DropItem(edict_t *unit, uint32_t slot) {
    if (!unit) {
        return false;
    }
    return G_DropItemAt(unit, slot, &unit->s.origin2);
}

void G_DropInventoryOnDeath(edict_t *unit) {
    uint32_t capacity;
    bool default_drop;

    if (!unit) return;
    default_drop = G_InventoryDropsItemsOnDeath(unit);
    capacity = G_InventoryCapacity(unit);
    FOR_LOOP(slot, capacity) {
        edict_t *item = G_InventoryItem(unit, slot);
        item_t *rec = G_ItemState(item);
        if (!rec || G_ItemAbilitiesPreventDrop(unit, item)) continue;
        if (rec->drop_on_death_set ? rec->drop_on_death : default_drop)
            G_DropItemAtInternal(unit, slot, &unit->s.origin2, false);
    }
}

bool G_DetachItemAtScripted(edict_t *unit, uint32_t slot) {
    edict_t *item;
    item_t *rec;

    if (!unit || slot >= (uint32_t)G_InventoryCapacity(unit)) return false;
    item = G_InventoryItem(unit, slot);
    rec = G_ItemState(item);
    if (!rec || rec->carrier != unit || rec->inventory_slot != (int32_t)slot ||
        rec->in_world) return false;
    G_ApplyItemStats(unit, item, false);
    unit->inventory->slots[slot] = NULL;
    rec->inventory_slot = -1;
    G_RefreshInventoryUI(unit);
    return true;
}

bool G_ReattachItemAtScripted(edict_t *unit, edict_t *item, uint32_t slot) {
    item_t *rec = G_ItemState(item);
    if (!unit || slot >= (uint32_t)G_InventoryCapacity(unit) || G_InventoryItem(unit, slot) ||
        !rec || rec->carrier != unit || rec->inventory_slot != -1 ||
        rec->in_world || rec->pending_use_removal) return false;
    rec->inventory_slot = (int32_t)slot;
    G_InitInventory(unit);
    unit->inventory->slots[slot] = item;
    G_ApplyItemStats(unit, item, true);
    G_RefreshInventoryUI(unit);
    G_PublishEventWithSource(unit, EVENT_PLAYER_UNIT_PICKUP_ITEM, item);
    G_PublishEventWithSource(unit, EVENT_UNIT_PICKUP_ITEM, item);
    return true;
}

static void G_StopDropItemOrder(edict_t *unit) {
    if (!unit) return;
    unit->goalentity = NULL;
    if (unit->orders) unit->orders->item_drop = NULL;
    if (unit->stand) unit->stand(unit);
    else unit_stand(unit);
}

static void G_DropItemThink(edict_t *unit) {
    edict_t *item = unit && unit->orders ? unit->orders->item_drop : NULL;
    edict_t *destination = unit ? unit->goalentity : NULL;
    item_t *rec = G_ItemState(item);
    float distance;
    float move_distance;
    int32_t slot;

    if (!unit || !destination || !rec || rec->carrier != unit || rec->in_world) {
        G_StopDropItemOrder(unit);
        return;
    }
    slot = rec->inventory_slot;
    if (slot < 0 || slot >= MAX_INVENTORY || G_InventoryItem(unit, slot) != item) {
        G_StopDropItemOrder(unit);
        return;
    }

    distance = M_DistanceToGoal(unit);
    if (distance <= ITEM_DROP_RANGE) {
        vec2_t const position = destination->s.origin2;
        G_DropItemAt(unit, (uint32_t)slot, &position);
        G_StopDropItemOrder(unit);
        return;
    }

    move_distance = unit_movedistance(unit);
    if (move_is_blocked(unit, distance, move_distance)) {
        G_StopDropItemOrder(unit);
        return;
    }
    unit_changeangle(unit);
    unit_moveindirection(unit);
}

static umove_t item_move_drop = {
    .animation = "walk", .think = G_DropItemThink, .endfunc = NULL, .proc = CAbilityInventory, .travel = true
};

/* Use the authored GiveItemRange for unit-target handoff (separate from
 * DropItemRange). The two collision radii are included in unit reach. */
static float G_GiveItemReach(edict_t const *source, edict_t const *recipient) {
    cstring_t value = Stb_IniCacheFind(&game.config.misc, "Misc", "GiveItemRange");
    float range = value ? atof(value) : ITEM_DROP_RANGE;
    return MAX(0.0f, range) + MAX(0.0f, source->collision) + MAX(0.0f, recipient->collision);
}

static bool G_CanGiveItemTarget(edict_t *source, edict_t *item, edict_t *recipient) {
    item_t *rec = G_ItemState(item);
    int32_t slot;
    if (!source || !G_UnitIsWorldActive(source) || M_IsDead(source) ||
        !G_UnitIsWorldActive(recipient) || M_IsDead(recipient) ||
        recipient == source || (recipient->s.renderfx & RF_HIDDEN) ||
        G_IsDeferredFree(recipient) || recipient->targtype == TARG_ITEM ||
        G_GetDestructable(recipient) || recipient->client || !G_UnitHasInventory(recipient) ||
        !G_PlayerTreatsPlayerAsAlly(source->s.player, recipient->s.player) ||
        !G_InventoryCanDropItems(source) || !rec || rec->in_world ||
        rec->carrier != source || !G_ItemDroppable(item) ||
        G_ItemAbilitiesPreventDrop(source, item)) return false;
    slot = rec->inventory_slot;
    return slot >= 0 && slot < MAX_INVENTORY && G_InventoryItem(source, slot) == item;
}

static void G_GiveItemThink(edict_t *source) {
    edict_t *item = source && source->orders ? source->orders->item_drop : NULL;
    edict_t *recipient = source ? source->goalentity : NULL;
    float distance, move_distance;

    if (!G_CanGiveItemTarget(source, item, recipient)) {
        G_StopDropItemOrder(source);
        return;
    }
    distance = M_DistanceToGoal(source);
    if (distance <= G_GiveItemReach(source, recipient)) {
        if (!G_TransferCarriedItemInternal(recipient, item, true)) {
            /* Warcraft drops an unaccepted item at the recipient's feet. A
             * full inventory is not grounds for deleting the carried item. */
            vec2_t const position = recipient->s.origin2;
            if (G_DropItemAt(source, (uint32_t)G_GetItem(item)->inventory_slot, &position)) {
                G_PublishEventWithSource(source, EVENT_PLAYER_UNIT_DROP_ITEM, item);
                G_PublishEventWithSource(source, EVENT_UNIT_DROP_ITEM, item);
            }
        } else {
            G_QueueOwnerSoundAlias(source, "ItemDrop");
        }
        G_StopDropItemOrder(source);
        return;
    }
    move_distance = unit_movedistance(source);
    if (move_is_blocked(source, distance, move_distance)) {
        G_StopDropItemOrder(source);
        return;
    }
    unit_changeangle(source);
    unit_moveindirection(source);
}

static umove_t item_move_give = {
    .animation = "walk", .think = G_GiveItemThink, .endfunc = NULL, .proc = CAbilityInventory, .travel = true
};

bool G_OrderGiveItemTarget(edict_t *source, edict_t *item, edict_t *recipient) {
    if (!G_CanGiveItemTarget(source, item, recipient))
        return false;
    source->goalentity = recipient;
    if (source->aiflags & AI_IMMOBILE) {
        /* Buildings such as Rexxar's Stash cannot approach a Hero. Permit a
         * direct handoff when the recipient is already within GiveItemRange. */
        if (M_DistanceToGoal(source) > G_GiveItemReach(source, recipient)) {
            source->goalentity = NULL;
            return false;
        }
        source->orders->item_drop = item;
        G_GiveItemThink(source);
        return true;
    }
    move_reset_progress(source);
    unit_setmove(source, &item_move_give);
    /* unit_setmove clears a pending item_drop when replacing an old order. */
    source->orders->item_drop = item;
    unit_setanimation(source, "stand");
    return true;
}

bool G_OrderDropItemAt(edict_t *unit, edict_t *item, vec2_t const *position) {
    item_t *rec = G_GetItem(item);
    if (!unit || !item || !position || !G_InventoryCanDropItems(unit) ||
        !G_ItemDroppable(item) || G_ItemAbilitiesPreventDrop(unit, item) || (unit->aiflags & AI_IMMOBILE) ||
        !G_IsItem(item) || rec->carrier != unit || rec->in_world ||
        rec->inventory_slot < 0 || rec->inventory_slot >= MAX_INVENTORY ||
        G_InventoryItem(unit, rec->inventory_slot) != item) {
        return false;
    }

    unit->goalentity = Waypoint_add(position);
    if (!unit->goalentity) return false;
    move_reset_progress(unit);
    unit_setmove(unit, &item_move_drop);
    unit->orders->item_drop = item;
    unit_setanimation(unit, "stand");
    return true;
}

void G_RemoveItem(edict_t *item) {
    item_t *rec = G_GetItem(item);
    edict_t *carrier;
    int32_t slot;

    if (!item || !item->inuse) {
        return;
    }
    carrier = rec->carrier;
    slot = rec->inventory_slot;
    if (carrier && carrier->inuse) {
        if (slot < 0 || slot >= MAX_INVENTORY || G_InventoryItem(carrier, slot) != item) {
            slot = -1;
            FOR_LOOP(i, MAX_INVENTORY) {
                if (G_InventoryItem(carrier, i) == item) {
                    slot = (int32_t)i;
                    break;
                }
            }
        }
        if (slot >= 0) {
            G_ApplyItemStats(carrier, item, false);
            carrier->inventory->slots[slot] = NULL;
        }
        G_RefreshInventoryUI(carrier);
    }
    rec->carrier = NULL;
    rec->inventory_slot = -1;
    rec->in_world = false;
    G_FreeEdict(item);
}

/* RemoveUnit is not a death drop: inventory objects carried by the retired
 * unit are disposed of, not spawned into the world or orphaned. Run after
 * A_UNIT_REMOVE so ability-owned releases (e.g. Soul Trap) happen first.
 *
 * A script may temporarily detach an item from its slot while keeping the
 * carrier pointer (A_ITEM_SCRIPT_REMOVE). Also, consumed items can retain a
 * pending-use carrier pointer while an event action reads their JASS handle.
 * Scan only inventory-capable owners; ordinary unit and effect removal must
 * not turn into an O(num_edicts) operation on every frame. */
void G_ReleaseInventoryOnUnitRemoval(edict_t *unit) {
    bool inventory_owner;

    if (!unit || !unit->inuse || unit->targtype == TARG_ITEM) return;
    inventory_owner = G_InventoryCapacity(unit) > 0;
    FOR_LOOP(slot, MAX_INVENTORY) {
        edict_t *item = G_InventoryItem(unit, slot);
        if (!item) continue;
        inventory_owner = true;
        item_t const *rec = G_ItemState(item);
        if (rec && rec->carrier == unit)
            G_RemoveItem(item);
        else
            unit->inventory->slots[slot] = NULL;
    }
    if (!inventory_owner) return;
    /* Detached items have carrier==unit but are not present in any slot.
     * Pending-use items keep their own handle until queued events complete;
     * clear only the obsolete carrier link in that case. */
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *item = globals.edicts + i;
        item_t *rec = item->inuse && item->targtype == TARG_ITEM ? G_GetItem(item) : NULL;
        if (!rec) continue;
        if (rec->carrier == unit) G_RemoveItem(item);
        else if (rec->pending_use_carrier == unit) {
            rec->pending_use_carrier = NULL;
            rec->pending_use_carrier_spawn_time = 0;
        }
    }
}

/* The HUD caller may share-control a unit owned by another player.
 * Preserve that actual command client for item targeting and feedback while
 * retaining G_UseItem as the owner-context/script-compatible wrapper. */
void G_UseItemWithController(edict_t *unit, uint32_t slot, edict_t *controller) {
    edict_t *item;
    edict_t *clent;
    cstring_t abilities;

    if (!unit || !G_InventoryCanUseItems(unit) ||
        slot >= G_InventoryCapacity(unit) || unit->s.player >= MAX_PLAYERS) {
        return;
    }
    item = G_InventoryItem(unit, slot);
    if (!item) {
        return;
    }

    clent = controller ? controller : G_GetPlayerEntityByNumber(unit->s.player);
    if (!clent || !clent->client || !G_UnitCanControl(clent->client, unit)) return;
    abilities = G_ItemAbilityList(item);
    if (!abilities) return;

    PARSE_LIST(abilities, ability_name, parse_segment) {
        ability_t const *ability = FindAbilityForCommand(ability_name);
        abilityitem_t ability_item = MAKE(abilityitem_t, .code = FS_SLKKey(ability_name), .ability = ability);
        abilityCall_t call = MAKE(abilityCall_t, .item = &ability_item, .entity = clent);
        bool succeeded = false;

        if (!ability) continue;
        clent->client->menu.ability_code = FS_SLKKey(ability_name);
        if (ability->flags & AB_ITEM) {
            uint32_t const cooldown_code = G_ItemCooldownCode(item, ability_item.code);
            if (cooldown_code && !S_SpellCooldownReady(unit, cooldown_code)) {
                G_ShowCommandErrorKey(clent, "Cooldown", NULL);
                return;
            }
            succeeded = S_AbilityMessage(clent, A_ITEM_USE, &call);
        } else if (S_AbilityHasCommand(ability)) {
            clent->client->menu.ability_item = item;
            clent->client->menu.ability_item_spawn_time = item->spawn_time;
            S_AbilityCommand(clent, ability);
            if (!clent->client->menu.on_entity_selected && !clent->client->menu.on_location_selected) {
                clent->client->menu.ability_item = NULL;
                clent->client->menu.ability_item_spawn_time = 0;
            }
            return;
        } else {
            continue;
        }

        if (succeeded) {
            if (ability->flags & AB_ITEM)
                G_StartItemCooldown(unit, item, ability_item.code, 1);
            G_CompleteItemUse(unit, item);
        }
        return;
    }
}

void G_UseItem(edict_t *unit, uint32_t slot) {
    G_UseItemWithController(unit, slot, NULL);
}

/* A held-item command refers to an inventory instance, never a recycled edict. */
edict_t *G_GetDraggedItem(gameClient_t *client) {
    edict_t *item = client ? client->menu.dragged_item : NULL;
    item_t *rec = G_ItemState(item);
    edict_t *carrier = rec ? rec->carrier : NULL;
    if (!item || !carrier || item->spawn_time != client->menu.dragged_item_spawn_time ||
        !G_UnitCanControl(client, carrier) || !G_InventoryCanDropItems(carrier) || rec->in_world ||
        rec->inventory_slot >= G_InventoryCapacity(carrier) ||
        G_InventoryItem(carrier, rec->inventory_slot) != item) return NULL;
    return item;
}

void G_UpdateItemDrag(gameClient_t *client) {
    if (client && client->menu.dragged_item && !G_GetDraggedItem(client))
        G_CancelTargetMode(G_GetPlayerEntityByNumber(client->ps.number));
}
