#include "g_wow_local.h"
#include <strings.h>

/* The character sheets use the same modal area as crafting and spellbook.
 * Keep the backpack available next to it for equipment changes. */
static bool Wow_ToggleCharacterSheet(wowClient_t *client, cstring_t command) {
    struct { cstring_t name; bool *open; } panels[] = {
        { "character", &client->character_open },
        { "crafting", &client->crafting_open },
        { "spellbook", &client->spellbook_open },
        { "talents", &client->talents_open },
        { "social", &client->social_open }
    };
    FOR_LOOP(i, sizeof(panels) / sizeof(panels[0])) {
        if (strcasecmp(command, panels[i].name)) continue;
        bool open = !*panels[i].open;
        FOR_LOOP(j, sizeof(panels) / sizeof(panels[0])) *panels[j].open = false;
        *panels[i].open = open;
        if (!client->crafting_open) Wow_CancelCraft(client);
        if (!client->crafting_open && !client->spellbook_open) client->trainer_serial = 0;
        return true;
    }
    return false;
}

static int Wow_GearSlot(cstring_t name) {
    if (!name) return WOW_EQUIP_MAIN;
    static struct { cstring_t name; int slot; } const slots[] = {
        { "main", WOW_EQUIP_MAIN }, { "off", WOW_EQUIP_OFF }, { "ranged", WOW_EQUIP_RANGED },
        { "chest", WOW_EQUIP_CHEST }, { "legs", WOW_EQUIP_LEGS },
        { "hands", WOW_EQUIP_HANDS }, { "feet", WOW_EQUIP_FEET }
    };
    FOR_LOOP(i, sizeof(slots) / sizeof(slots[0]))
        if (!strcasecmp(name, slots[i].name)) return slots[i].slot;
    return -1;
}

static bool Wow_ChangeGear(edict_t *ent, uint32_t argc, cstring_t argv[]) {
    bool equip = !strcasecmp(argv[0], "equip");
    uint32_t slot = 0;
    uint32_t required = equip ? 2 : 1;
    if (argc < required || argc > required + 1) return false;
    int dest = Wow_GearSlot(argc > required ? argv[required] : NULL);
    if (dest < 0) return false;
    if (equip) {
        if (!Wow_InventorySlotArg(argv[1], &slot) || !Wow_EquipFromInventory(ent, slot, dest)) return false;
    } else if (!Wow_UnequipToInventory(ent, dest)) return false;
    wowClient_t *client = (wowClient_t *)ent->client;
    client->backpack_selected = 0;
    client->backpack_splitting = false;
    Wow_ApplyEquipment(ent);
    return true;
}

bool Wow_CharacterCommand(edict_t *ent, uint32_t argc, cstring_t argv[]) {
    if (!argc) return false;
    wowClient_t *client = (wowClient_t *)ent->client;
    if (argc == 1 && Wow_ToggleCharacterSheet(client, argv[0])) {
        UI_WriteWowHud(ent);
        return true;
    }
    if (Wow_TradeCommand(ent, argc, argv)) return true;
    if (argc == 2 && !strcasecmp(argv[0], "repair")) {
        char *end;
        unsigned long revision = strtoul(argv[1], &end, 10);
        if (!*argv[1] || *end || revision > UINT32_MAX || !Wow_RepairEquipment(ent, (uint32_t)revision)) {
            Wow_CommandPrintf(ent, "Check the merchant, repair price and available copper.");
            return true;
        }
    } else if (!strcasecmp(argv[0], "social")) {
        if (argc != 2 || strcasecmp(argv[1], "next")) return Wow_SocialCommand(ent, argc, argv);
        if (!client->social_open) return true;
        if (++client->social_page * WOW_CONTACTS_PER_PAGE >= client->social.contacts.count) client->social_page = 0;
    } else if (argc == 2 && !strcasecmp(argv[0], "spec")) {
        if ((argv[1][0] != '1' && argv[1][0] != '2') || argv[1][1] || !Wow_TalentSwitch(ent, argv[1][0] - '1')) {
            Wow_CommandPrintf(ent, "Choose specialization 1 or 2 while out of combat.");
            return true;
        }
        Wow_RebuildStats(ent, false);
    } else if (argc == 2 && !strcasecmp(argv[0], "talent")) {
        bool reset = !strcasecmp(argv[1], "reset");
        bool valid = argv[1][0] >= '0' && argv[1][0] < '0' + WOW_TALENT_NODES && !argv[1][1];
        if (!(reset ? Wow_TalentsReset(ent) : valid && Wow_TalentLearn(ent, argv[1][0] - '0'))) {
            Wow_CommandPrintf(ent, "Cannot change talents. Check available points, class and combat state.");
            return true;
        }
        Wow_RebuildStats(ent, false);
    } else if (!strcasecmp(argv[0], "equip") || !strcasecmp(argv[0], "unequip")) {
        if (!Wow_ChangeGear(ent, argc, argv)) {
            Wow_CommandPrintf(ent, "Cannot change equipment. Check class, proficiency, level, slot, bag space and combat state.");
            return true;
        }
    } else return false;
    ent->client->ps.stats[WOW_STAT_COPPER] = MIN(Wow_EntityLocal(ent)->copper, UINT16_MAX);
    UI_WriteWowHud(ent);
    return true;
}
