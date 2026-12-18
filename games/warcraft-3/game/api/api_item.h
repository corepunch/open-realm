uint32_t CreateItem(jass_t *j) {
    int32_t itemid = jass_checkinteger(j, 1);
    float x = jass_checknumber(j, 2);
    float y = jass_checknumber(j, 3);
    ItemData_t const *data;

    /* Human09 recreates Muradin's inventory after the Frostmourne cinematic.
     * Empty inventory slots arrive here as item ID 0; do not pass that
     * sentinel into the generic entity spawner. */
    if (!itemid) {
        fprintf(stderr, "CreateItem: refusing empty item ID at (%.1f, %.1f)\n", x, y);
        return jass_pushnullhandle(j, "item");
    }
    data = G_ItemData((uint32_t)itemid);
    if (!data || !data->file) {
        fprintf(stderr, "CreateItem: unresolved item ID 0x%08x at (%.1f, %.1f)\n",
                (uint32_t)itemid, x, y);
        return jass_pushnullhandle(j, "item");
    }
    edict_t *item = SP_SpawnAtLocation(itemid, 0, &MAKE(vec2_t, x, y));
    return jass_pushlighthandle(j, item, "item");
}
uint32_t BlzCreateItemWithSkin(jass_t *j) {
    int32_t itemid = jass_checkinteger(j, 1);
    float x = jass_checknumber(j, 2), y = jass_checknumber(j, 3);
    (void)jass_checkinteger(j, 4); /* presentation skin alias */
    ItemData_t const *data = G_ItemData((uint32_t)itemid);
    edict_t *item = itemid && data && data->file
        ? SP_SpawnAtLocation((uint32_t)itemid, 0, &MAKE(vec2_t, x, y)) : NULL;
    return jass_pushlighthandle(j, item, "item");
}
uint32_t RemoveItem(jass_t *j) {
    edict_t *whichItem = jass_checkhandle(j, 1, "item");
    item_t const *rec = G_ItemState(whichItem);
    /* A script claiming an automatic pickup can retire that object before
     * its queued use actions begin. A last manual charge has a carrier; it
     * must not be mistaken for a ground pickup. Match while the handle is
     * still live and cannot have been recycled by G_RemoveItem. */
    if (rec && rec->pending_use_removal && !rec->pending_use_carrier &&
        rec->pending_use_slot < 0 && whichItem->data.ItemData &&
        whichItem->data.ItemData->powerup && !G_IsDeferredFree(whichItem))
        jass_cancel_pending_powerup_uses(j, whichItem);
    if (whichItem) G_RemoveItem(whichItem);
    return 0;
}
uint32_t GetItemPlayer(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    return item && G_IsItem(item) && item->s.player < MAX_PLAYERS
        ? jass_pushlighthandle(j, G_GetPlayerByNumber(item->s.player), "player")
        : jass_pushnullhandle(j, "player");
}
uint32_t GetItemTypeId(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    return jass_pushinteger(j, item ? (int32_t)item->class_id : 0);
}
uint32_t SetItemColor(jass_t *j) {
    (void)j; /* item player-color tint is presentation-only in dedicated mode */
    return 0;
}
/* GetItemType: the item's classification (itemtype enum), read data-driven from
 * ItemData's "icla"/itemClass column and mapped to the ITEM_TYPE_* indices
 * (common.j: 0=Permanent..6=Miscellaneous, 7=Unknown).  Pushed as an itemtype
 * handle exactly like ConvertItemType, so `set t = GetItemType(i)` gets 1 value
 * (an unregistered/void-returning stub here desynced the VM stack). */
uint32_t GetItemType(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    cstring_t cls = item ? item->data.ItemData->itemClass : NULL;
    API_ALLOC(uint32_t, itemtype);
    *itemtype = G_ItemTypeFromClass(cls);
    return 1;
}
uint32_t GetItemLevel(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    return jass_pushinteger(j, item ? item->data.ItemData->level : 0);
}
uint32_t GetItemCharges(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    return jass_pushinteger(j, item ? (int32_t)G_ItemCharges(item) : 0);
}
uint32_t SetItemCharges(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    int32_t charges = jass_checkinteger(j, 2);
    if (item) G_SetItemCharges(item, (uint32_t)MAX(charges, 0));
    return 0;
}
uint32_t SetItemDropID(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    int32_t unit_id = jass_checkinteger(j, 2);
    item_t *rec = G_ItemState(item);
    if (rec) rec->drop_id = (uint32_t)unit_id;
    return 0;
}
uint32_t GetItemDropID(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    item_t const *rec = G_ItemState(item);
    return jass_pushinteger(j, rec ? (int32_t)rec->drop_id : 0);
}
uint32_t GetItemX(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    return jass_pushnumber(j, item ? item->s.origin.x : 0);
}
uint32_t GetItemY(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    return jass_pushnumber(j, item ? item->s.origin.y : 0);
}
uint32_t SetItemPosition(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    float x = jass_checknumber(j, 2);
    float y = jass_checknumber(j, 3);
    if (item && G_GetItem(item)->in_world) {
        item->s.origin.x = x;
        item->s.origin.y = y;
        item->s.origin.z = CM_GetHeightAtPoint(x, y);
        item->s.origin2 = MAKE(vec2_t, x, y);
        gi.LinkEntity(item);
    }
    return 0;
}
uint32_t SetItemDropOnDeath(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    item_t *rec = G_ItemState(item);
    bool flag = jass_checkboolean(j, 2);
    if (item && rec) {
        rec->drop_on_death_set = true;
        rec->drop_on_death = flag;
    }
    return 0;
}
uint32_t SetItemDroppable(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    item_t *rec = G_ItemState(item);
    bool flag = jass_checkboolean(j, 2);
    if (item && rec) {
        rec->droppable_set = true;
        rec->droppable = flag;
    }
    return 0;
}
uint32_t SetItemPlayer(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    player_t *player = jass_checkhandle(j, 2, "player");
    bool changeColor = jass_checkboolean(j, 3);
    /* Ownership is independent of the item carrier. The changeColor flag
     * controls presentation only; item visuals do not currently expose a
     * separate, mutable player-colour override. */
    (void)changeColor;
    if (item && G_IsItem(item) && player && PLAYER_NUM(player) < MAX_PLAYERS)
        item->s.player = PLAYER_NUM(player);
    return 0;
}
uint32_t SetItemInvulnerable(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    bool flag = jass_checkboolean(j, 2);
    if (item && G_IsItem(item)) G_SetUnitFlag(item, UNIT_FLAG_INVULNERABLE, flag);
    return 0;
}
uint32_t IsItemInvulnerable(jass_t *j) {
    edict_t *item = jass_checkhandle(j, 1, "item");
    return jass_pushboolean(j, item && G_IsItem(item) && G_UnitHasFlag(item, UNIT_FLAG_INVULNERABLE));
}
uint32_t GetManipulatedItem(jass_t *j) {
    edict_t *item = jass_getcontext(j)->source;
    return item && G_IsItem(item) ? jass_pushlighthandle(j, item, "item") : jass_pushnullhandle(j, "item");
}
uint32_t GetOrderTargetItem(jass_t *j) {
    jassContext_t const *ctx = jass_getcontext(j);
    edict_t *target = ctx->source;
    if ((ctx->eventType == EVENT_UNIT_ISSUED_TARGET_ORDER ||
         ctx->eventType == EVENT_PLAYER_UNIT_ISSUED_TARGET_ORDER) &&
        target && target->inuse && G_IsItem(target))
        return jass_pushlighthandle(j, target, "item");
    return jass_pushnullhandle(j, "item");
}
uint32_t GetFilterItem(jass_t *j) {
    extern edict_t *currentenumitem;
    return jass_pushlighthandle(j, currentenumitem, "item");
}
uint32_t GetEnumItem(jass_t *j) {
    extern edict_t *currentenumitem;
    return jass_pushlighthandle(j, currentenumitem, "item");
}
uint32_t EnumItemsInRect(jass_t *j) {
    /* The filter and action both observe the candidate item. Preserve the
     * caller's context across recursive enumerations, including null rects. */
    extern edict_t *currentenumitem;
    edict_t *previous = currentenumitem;
    box2_t *r = jass_checkhandle(j, 1, "rect");
    jassFunc_t const *filter = jass_checkhandle(j, 2, "boolexpr");
    jassFunc_t const *actionFunc = jass_checkcode(j, 3);
    if (!r) return 0;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = &globals.edicts[i];
        item_t const *rec = G_ItemState(ent);
        if (!rec || !rec->in_world ||
            !Box2_containsPoint(r, &ent->s.origin2)) continue;
        currentenumitem = ent;
        if (jass_evaluateboolexpr(j, filter, ent) && actionFunc) {
            /* A filter may recursively enumerate other items. */
            currentenumitem = ent;
            jass_pushfunction(j, actionFunc);
            jass_call(j, 0);
        }
        currentenumitem = previous;
    }
    currentenumitem = previous;
    return 0;
}
uint32_t GetItemName(jass_t *j) {
    edict_t *whichItem = jass_checkhandle(j, 1, "item");
    cstring_t name = whichItem ? G_ObjectName(whichItem->class_id) : NULL;
    return jass_pushstring(j, name ? name : "");
}
uint32_t GetItemUserData(jass_t *j) {
    edict_t *whichItem = jass_checkhandle(j, 1, "item");
    return jass_pushinteger(j, whichItem ? G_GetItem(whichItem)->user_data : 0);
}
uint32_t SetItemUserData(jass_t *j) {
    edict_t *whichItem = jass_checkhandle(j, 1, "item");
    if (whichItem) G_GetItem(whichItem)->user_data = jass_checkinteger(j, 2);
    return 0;
}
uint32_t SetItemVisible(jass_t *j) {
    edict_t *whichItem = jass_checkhandle(j, 1, "item");
    bool show = jass_checkboolean(j, 2);
    if (!whichItem || !G_IsItem(whichItem)) return 0;
    if (show) {
        whichItem->s.renderfx &= ~RF_HIDDEN;
        whichItem->svflags &= ~SVF_NOCLIENT;
    } else {
        whichItem->s.renderfx |= RF_HIDDEN;
        whichItem->svflags |= SVF_NOCLIENT;
    }
    return 0;
}
uint32_t IsItemVisible(jass_t *j) {
    edict_t *whichItem = jass_checkhandle(j, 1, "item");
    return jass_pushboolean(j, whichItem && !(whichItem->s.renderfx & RF_HIDDEN) &&
                              !(whichItem->svflags & SVF_NOCLIENT));
}
uint32_t IsItemOwned(jass_t *j) {
    edict_t *whichItem = jass_checkhandle(j, 1, "item");
    item_t *rec = G_GetItem(whichItem);
    return jass_pushboolean(j, whichItem && rec->carrier && !rec->in_world);
}
uint32_t IsItemPowerup(jass_t *j) {
    edict_t *whichItem = jass_checkhandle(j, 1, "item");
    ItemData_t const *data = whichItem ? whichItem->data.ItemData : NULL;
    if (!data && whichItem) data = G_ItemData(whichItem->class_id);
    return jass_pushboolean(j, data && data->powerup);
}
/* Keep the shop's per-instance override precedence without requiring a
 * carrier: pickup triggers also read still-live, just-consumed powerups. */
uint32_t IsItemPawnable(jass_t *j) {
    edict_t *whichItem = jass_checkhandle(j, 1, "item");
    item_t const *rec = G_ItemState(whichItem);
    if (!rec || G_IsDeferredFree(whichItem)) return jass_pushboolean(j, false);
    if (rec->pawnable_set) return jass_pushboolean(j, rec->pawnable);
    ItemData_t const *data = whichItem->data.ItemData ? whichItem->data.ItemData : G_ItemData(whichItem->class_id);
    return jass_pushboolean(j, data && data->pawnable);
}
uint32_t SetItemPawnable(jass_t *j) {
    edict_t *whichItem = jass_checkhandle(j, 1, "item");
    item_t *rec = G_ItemState(whichItem);
    bool flag = jass_checkboolean(j, 2);
    if (rec && !G_IsDeferredFree(whichItem)) {
        rec->pawnable_set = true;
        rec->pawnable = flag;
    }
    return 0;
}
