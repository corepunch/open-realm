# Professions and crafting

Open **Professions** or use `cmd crafting`. Choose **Next** to browse the recipes. Right-click a nearby [trainer](spellbook.md#trainers) to open the same panel with lessons for that specialty. The server rechecks the instructor, skill, level and funds before applying a purchase.

| Command | Action |
| --- | --- |
| `cmd train_trade 0` | Raise the current First Aid cap. |
| `cmd train_trade 1` or `cmd train_trade 2` | Learn Skinning or Leatherworking respectively. Each requires level 5 and 100 copper. |
| `cmd train_recipe <spell>` | Learn a recipe from its instructor. |
| `cmd craft <spell>` | Start a three-second craft while stationary. |
| `cmd craft_cancel` | Stop the active craft. |

**Create** checks the learned recipe, skill, materials and output space on a copy of the backpack. **Cancel**, movement, damage, death, closing the panel or entering combat stops the craft. At completion the game rechecks the current inventory, takes reagents across stacks and adds the result together. Only successful crafts can raise skill. A pending craft is never saved.

## First Aid

First Aid begins at skill 1 with a cap of 75 and Linen Bandage learned. Journeyman raises the cap to 150 at skill 50 and level 10 for 500 copper. Expert raises it to 225 at skill 125 and level 20 for 5,000 copper. The following values describe the local recipe progression.

| Spell | Recipe | Reagent | Required skill | Orange / yellow / green / gray |
| ---: | --- | --- | ---: | --- |
| 3275 | Linen Bandage (1251) | 1 Linen Cloth (2589) | 1 | 1 / 30 / 45 / 60 |
| 3276 | Heavy Linen Bandage (2581) | 2 Linen Cloth (2589) | 40 | 40 / 50 / 75 / 100 |
| 3277 | Wool Bandage (3530) | 1 Wool Cloth (2592) | 50 | 50 / 75 / 100 / 125 |
| 3278 | Heavy Wool Bandage (3531) | 2 Wool Cloth (2592) | 75 | 75 / 100 / 125 / 150 |
| 7928 | Silk Bandage (6450) | 1 Silk Cloth (4306) | 100 | 100 / 115 / 130 / 150 |
| 7929 | Heavy Silk Bandage (6451) | 2 Silk Cloth (4306) | 125 | 125 / 140 / 155 / 170 |
| 10838 | Mageweave Bandage (8544) | 1 Mageweave Cloth (4338) | 150 | 150 / 170 / 190 / 210 |
| 10839 | Heavy Mageweave Bandage (8545) | 2 Mageweave Cloth (4338) | 210 | 210 / 225 / 240 / 255 |

Learn later recipes at their stated skill. Heavy Linen costs 100 copper, Heavy Wool and Heavy Silk cost 500 each, and Heavy Mageweave costs 1,000. The remaining lessons are free. Humanoid encounters can drop linen. [Merchants](merchants.md) supply wool, silk and mageweave. Use any finished bandage in the backpack to heal over time. Movement or damage interrupts healing.

The skill gain chance is 100% below yellow, 75% from yellow, 25% from green and zero from gray. Skill cannot exceed its cap.

## Skinning and Leatherworking

Both trades begin untrained and have a skill cap of 75. Fully loot a beast with a skin loot record, such as a Stonetusk Boar. Right-click the corpse again to collect one Light Leather (2318). The creature level must be at most `10 + floor(skill / 10)`. A full bag leaves the corpse available for another attempt. The game awards leather and rolls for skill only once per corpse.

| Spell | Recipe | Reagent | Skill bands | Learning |
| ---: | --- | --- | --- | --- |
| 2149 | Handstitched Leather Boots (2302) | 3 Light Leather | 1 / 30 / 45 / 60 | known on training |
| 2152 | Light Armor Kit (2304) | 1 Light Leather | 1 / 25 / 40 / 55 | 100 copper |

A leather wearer can equip the boots from level 3. Using a Light Armor Kit on an intact equipped chest piece adds eight armor. Only one kit fits. The bonus travels with that item through swaps, storage, buyback and saves.

See the [crafting controls reference](https://github.com/Kelsidavis/WoWee/commit/7b03d5363b0c842ac0929660697ef9e57ce4041d) and [gathering skill reference](https://github.com/Kelsidavis/WoWee/commit/37e8767ae9e0afb9e67d15ff7f396188127aebb2). Run `make test-wow-game` for production command, frame, inventory and save coverage.
