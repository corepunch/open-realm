# Weapon equipment

Open **Character** to see XP and the main-hand, off-hand and ranged slots. In the backpack select a weapon and choose **Equip**. A one-handed weapon that fits either hand also offers **Off hand**. The starter player carries a Worn Axe (37) and has a Worn Shortsword (25) in backpack slot 4.

| Console command | Action |
| --- | --- |
| `cmd character` | Toggle the sheet. |
| `cmd equip 4` | Exchange backpack slot 4 with the main hand. |
| `cmd equip 4 off` | Equip an eligible off-hand weapon. |
| `cmd equip 4 ranged` | Equip an eligible ranged weapon. |
| `cmd unequip` | Move the main-hand weapon into a free backpack slot. |
| `cmd unequip off`, `cmd unequip ranged` | Clear the named slot when space permits. |

The server checks inventory type, required level, character state and two-handed conflicts. An exchange reuses the incoming item's slot, so a full bag can still swap weapons. Dead, casting and combat-locked players cannot change gear. The game preflights all supported quest weapon rewards before changing the bag or completing the quest. If space or display data is missing, the player retains the completed quest.

## Data flow

- `serverdata/weapons.csv` supplies item entry, damage, delay, required level, inventory type and display ID. The character save stores three entry IDs. The main hand controls melee damage and swing time. An empty main hand uses unarmed damage.
- `g_weapon_display.c` reads the main model filename and inventory icon from `ItemDisplayInfo.dbc` columns 1 and 5. The map-local model index is registered again after loading a character. The existing `model2` field carries the weapon. Packed clothing appearance stays separate.
- Off-hand and ranged slots support storage, level checks and exchange. Independent attacks and attachment rendering for these slots remain open. The weapon table has no class proficiency mask. Armor, shields and durability also remain open.

The relevant reference changes cover [slot mapping](https://github.com/Kelsidavis/WoWee/commit/40c016ccdbf382ce0702f11684a95ad097d9e94e) and [equipped-item exchanges](https://github.com/Kelsidavis/WoWee/commit/d153bcb62cd8dbf413ab5fcf045f65a5f6a3f9ed). Run `make test-wow-game test-wow-entities` for synthetic display rows and transaction tests.
