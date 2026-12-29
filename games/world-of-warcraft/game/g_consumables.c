#include "g_consumables.h"

#include "g_wow_local.h"

#include <stdlib.h>
#include <string.h>

static uint32_t Wow_ConsumableMax(uint32_t value, uint32_t amount, uint32_t maximum) {
    if (value >= maximum) return maximum;
    return amount > maximum - value ? maximum : value + amount;
}

uint32_t Wow_ConsumableProgress(uint32_t total, uint32_t elapsed_ms, uint32_t duration_ms) {
    if (duration_ms == 0) return 0;
    if (elapsed_ms > duration_ms) elapsed_ms = duration_ms;
    return (uint32_t)(((uint64_t)total * elapsed_ms) / duration_ms);
}

bool Wow_ConsumableUse(edict_t *ent, uint32_t slot) {
    wowClient_t *client;
    wowEntityLocal_t *local;
    wowHudIcon_t *item;
    uint32_t max_health;
    if (ent == NULL || !ent->inuse || ent->client == NULL || slot >= WOW_UI_INVENTORY_SLOTS) return false;
    client = (wowClient_t *)ent->client;
    local = Wow_EntityLocal(ent);
    if (local == NULL || local->dead || local->health == 0) return false;
    item = &client->inventory[slot];
    if (item->count == 0) return false;
    max_health = Wow_MaxHealth(ent);
    if (item->item_id == 118) {
        uint32_t restore;
        if (local->consumable_cooldown_ms || local->health >= max_health) return false;
        if (!Wow_InventoryRemove(client, slot, 1)) return false;
        restore = 70u + (uint32_t)(rand() % 21);
        local->health = Wow_ConsumableMax(local->health, restore, max_health);
        local->consumable_cooldown_ms = WOW_POTION_COOLDOWN_MS;
        Wow_ConsumableInterrupt(ent);
        return true;
    }
    if (item->item_id == 117) {
        if (local->food_duration_ms || local->health >= max_health || local->bandage_ticks ||
            local->cast_spell != SPELL_NONE || local->cast_release_time || local->attack_time) return false;
        if (!Wow_InventoryRemove(client, slot, 1)) return false;
        local->food_duration_ms = WOW_FOOD_RESTORE_MS;
        local->food_elapsed_ms = 0;
        local->food_health_total = WOW_TOUGH_JERKY_HEALTH;
        local->food_mana_total = 0;
        return true;
    }
    return false;
}

void Wow_ConsumableInterrupt(edict_t *ent) {
    wowEntityLocal_t *local;
    if (ent == NULL) return;
    local = Wow_EntityLocal(ent);
    if (local == NULL) return;
    local->food_duration_ms = 0;
    local->food_elapsed_ms = 0;
    local->food_health_total = 0;
    local->food_mana_total = 0;
}

void Wow_ConsumableFrame(edict_t *ent, uint32_t elapsed_ms, bool interrupted) {
    wowEntityLocal_t *local;
    uint32_t old_elapsed;
    uint32_t new_elapsed;
    uint32_t restore_health;
    uint32_t restore_mana;
    if (ent == NULL) return;
    local = Wow_EntityLocal(ent);
    if (local == NULL) return;
    if (local->consumable_cooldown_ms) {
        local->consumable_cooldown_ms -= MIN(local->consumable_cooldown_ms, elapsed_ms);
    }
    if (!local->food_duration_ms) return;
    if (interrupted || local->dead || local->health == 0) {
        Wow_ConsumableInterrupt(ent);
        return;
    }
    old_elapsed = local->food_elapsed_ms;
    if (old_elapsed > local->food_duration_ms) old_elapsed = local->food_duration_ms;
    new_elapsed = elapsed_ms > local->food_duration_ms - old_elapsed
        ? local->food_duration_ms : old_elapsed + elapsed_ms;
    restore_health = Wow_ConsumableProgress(local->food_health_total, new_elapsed, local->food_duration_ms) -
                     Wow_ConsumableProgress(local->food_health_total, old_elapsed, local->food_duration_ms);
    restore_mana = Wow_ConsumableProgress(local->food_mana_total, new_elapsed, local->food_duration_ms) -
                   Wow_ConsumableProgress(local->food_mana_total, old_elapsed, local->food_duration_ms);
    local->health = Wow_ConsumableMax(local->health, restore_health, Wow_MaxHealth(ent));
    local->mana = Wow_ConsumableMax(local->mana, restore_mana, Wow_MaxMana(ent));
    local->food_elapsed_ms = new_elapsed;
    if (new_elapsed >= local->food_duration_ms) Wow_ConsumableInterrupt(ent);
}
