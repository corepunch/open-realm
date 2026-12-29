#ifndef SC2_PRESENTATION_H
#define SC2_PRESENTATION_H

#include "sc2_combat.h"
#include "sc2_tech_tree.h"

#define SC2_COMMAND_SLOTS 15 // native CommandPanel is three rows of five
#define SC2_COMBAT_GRAPH_NODES 32

typedef struct {
    char face[64], type[32], abilcmd[128], submenu[64];
    uint32_t row, column, index;
    bool removed, row_present, column_present;
} sc2CardButton_t;

typedef struct {
    char id[64], parent[64], icon[256], name[128], tooltip[128], hotkey[128];
} sc2ButtonFace_t;

typedef struct {
    char name[128], icon[256], wireframe[256], portrait[256], portrait_image[256];
    float armor, shield_armor;
    sc2CardButton_t cards[SC2_COMMAND_SLOTS];
} sc2UnitPresentation_t;

typedef struct {
    char id[64], parent[64], effect[64], display_effect[64], target_filters[256], icon[256];
    float range, period, damage, splash;
    uint64_t target_required, target_excluded;
    sc2DamageEffect_t effects[SC2_DAMAGE_EFFECTS];
    uint8_t effect_count;
} sc2WeaponPresentation_t;

enum { SC2_COMBAT_DAMAGE=1, SC2_COMBAT_SET, SC2_COMBAT_PERSISTENT,
       SC2_COMBAT_LAUNCH_MISSILE, SC2_COMBAT_UNSUPPORTED };
enum { SC2_COMBAT_LINK_CHILD=1, SC2_COMBAT_LINK_INITIAL, SC2_COMBAT_LINK_PERIODIC,
       SC2_COMBAT_LINK_LAUNCH, SC2_COMBAT_LINK_IMPACT };
typedef struct { char id[64]; float time; uint8_t role, index; } sc2CombatEffectLink_t;
typedef struct {
    char id[64];
    uint8_t kind;
    bool channeled;
    uint8_t link_count;
    uint32_t period_count;
    uint8_t periods_count;
    float duration, speed;
    char ammo_unit[64], mover[64];
    float periods[SC2_DAMAGE_EFFECTS];
    uint64_t primary_required, primary_excluded;
    uint64_t source_required, source_excluded;
    sc2RadiusTest_t radius_tests[SC2_DAMAGE_VALIDATORS];
    uint8_t radius_test_count;
    sc2CombatEffectLink_t links[SC2_DAMAGE_EFFECTS];
    sc2DamageEffect_t damage;
} sc2CombatEffect_t;
typedef struct {
    sc2WeaponPresentation_t weapon;
    sc2CombatEffect_t const *effects; /* cache-owned; valid until SC2_MapLoad */
    uint32_t effect_count;
} sc2WeaponCombatView_t;

bool SC2_MapUnitPresentation(cstring_t type, sc2UnitPresentation_t *out);
/* card_id is empty for the default card, or the CardId used by a SubmenuCardId button. */
sc2TechLookupStatus_t SC2_MapUnitCard(cstring_t type, cstring_t card_id,
                                      sc2CardButton_t slots[SC2_COMMAND_SLOTS]);
/* Resolves the full effective card array, retaining multiple entries at one physical position.
 * Pass entries=NULL/capacity=0 to query count; returned indices are effective array indices. */
sc2TechLookupStatus_t SC2_MapUnitCardEntries(cstring_t type, cstring_t card_id,
                                              sc2CardButton_t *entries, uint32_t capacity,
                                              uint32_t *count);
/* Read-only cached span for HUD and dispatch; entries live until the next SC2_MapLoad. */
sc2TechLookupStatus_t SC2_MapUnitCardView(cstring_t type, cstring_t card_id,
                                           sc2CardButton_t const **entries, uint32_t *count);
bool SC2_MapButtonFace(cstring_t face, sc2ButtonFace_t *out);
bool SC2_MapWeaponPresentation(cstring_t link, sc2WeaponPresentation_t *out);
bool SC2_MapWeaponCombat(cstring_t link, sc2WeaponCombatView_t *out);
#endif
