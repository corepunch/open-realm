# Equipment and attacks

Open **Character** to see XP, [attributes](attributes.md), weapon damage, timing, armor and remaining durability. In the [backpack](backpack.md), select an item and choose **Equip**. The starter weapon depends on class. [Leatherworking](crafting.md#skinning-and-leatherworking) makes boots and armor kits. A chest piece retains its reinforcement through exchanges, bank storage and buyback. [Merchants](merchants.md) carry a dagger, a shortbow, a buckler and four pieces of Tattered Cloth.

| Console command | Action |
| --- | --- |
| `cmd character` | Toggle the sheet. |
| `cmd equip 4` | Exchange backpack slot 4 with the main hand. |
| `cmd equip 4 off` | Put an eligible weapon or shield in the off hand. |
| `cmd equip 4 ranged` | Equip a ranged weapon. |
| `cmd unequip` | Move the main-hand weapon into a free backpack slot. |
| `cmd unequip <slot>` | Clear `main`, `off`, `ranged`, `chest`, `legs`, `hands` or `feet`. |
| `cmd shoot` | Begin firing at the selected hostile target while stationary. |
| `cmd stopattack` | Stop attacking and return to the melee display. |

The server checks [weapon proficiency](weapon-rules.md), armor slot, level, player state and two-handed conflicts. An exchange reuses the incoming item's slot, so a full bag can swap gear. Both items retain their wear. Death, casting and combat lock equipment changes. The game checks space and display data before granting supported quest weapon rewards. A failed check leaves the quest ready to turn in.

## Combat

- Main-hand damage and swing time use the equipped weapon. An empty main hand uses unarmed damage. Eligible off-hand weapons swing independently for half damage. Armor mitigates physical melee hits. An intact shield has a separate 5% chance to block.
- Select a hostile target and choose **Shoot**. Bows, crossbows and guns use an [8–35 yard range](https://www.wowhead.com/classic/spell=75/auto-shot). Thrown weapons use 8–30 yards and wands up to 30. Each shot checks the target identity and range and uses the weapon's damage and delay. Movement stops firing. Shots resolve immediately and do not consume ammunition.

## Data flow

`serverdata/weapons.csv` supplies item restrictions, bonuses and combat values. `g_weapon_display.c` reads the model, texture and icon from `ItemDisplayInfo.dbc` fields 1, 3 and 5. The main or active ranged weapon travels in `model2`. A separate entity follows the left hand or shield attachment, and the clothing fields select the equipped textures. Weapon and attachment indices are rebuilt on map load.

The relevant reference changes cover [slot mapping](https://github.com/Kelsidavis/WoWee/commit/40c016ccdbf382ce0702f11684a95ad097d9e94e), [equipped-item exchanges](https://github.com/Kelsidavis/WoWee/commit/d153bcb62cd8dbf413ab5fcf045f65a5f6a3f9ed) and [ranged weapon presentation](https://github.com/Kelsidavis/WoWee/commit/d1d7d05676036292bda07d32c56e21b8c67df3be). Run `make test-wow-game test-wow-entities test-wow-engine test-wow-appearance` for exchanges, damage, clocks, display records and attachment coverage.
