#ifndef WOW_ARMOR_H
#define WOW_ARMOR_H

#include <stdint.h>

/* Clothing bytes 0 and 1 belong to the base appearance. Each populated slot
 * selects its own ItemDisplayInfo record from the shared equipment catalog. */
enum { WOW_CLOTH_CHEST, WOW_CLOTH_LEGS, WOW_CLOTH_HANDS, WOW_CLOTH_FEET, WOW_SHIELD };
typedef struct {
    uint16_t entry, display;
    uint8_t slot, appearance, armor, block, durability, item_level, quality;
    char const *name;
} wowArmor_t;

static wowArmor_t const wow_armor[] = {
    {193, 16579, WOW_CLOTH_CHEST, 2, 10, 0, 40, 5, 1, "Tattered Cloth Vest"},
    {194, 16580, WOW_CLOTH_LEGS,  2,  9, 0, 30, 5, 1, "Tattered Cloth Pants"},
    {711, 16581, WOW_CLOTH_HANDS, 2,  6, 0, 14, 5, 1, "Tattered Cloth Gloves"},
    {195, 16582, WOW_CLOTH_FEET,  2,  7, 0, 20, 5, 1, "Tattered Cloth Boots"},
    {2302, 4713, WOW_CLOTH_FEET,  3, 31, 0, 25, 8, 1, "Handstitched Leather Boots"},
    {2210, 2552, WOW_SHIELD,      0, 12, 1, 25, 2, 0, "Battered Buckler"}
};

static inline wowArmor_t const *Wow_ArmorByEntry(uint32_t entry) {
    for (unsigned i = 0; i < sizeof(wow_armor) / sizeof(*wow_armor); ++i)
        if (wow_armor[i].entry == entry) return &wow_armor[i];
    return 0;
}

static inline uint32_t Wow_ClothingDisplay(uint32_t slot, uint8_t appearance) {
    if (appearance < 2) return 0;
    for (unsigned i = 0; i < sizeof(wow_armor) / sizeof(*wow_armor); ++i)
        if (wow_armor[i].slot == slot && wow_armor[i].appearance == appearance) return wow_armor[i].display;
    return 0;
}
#endif
