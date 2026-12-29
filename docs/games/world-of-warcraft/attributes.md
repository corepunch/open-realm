# Character attributes

The Character panel shows five base attributes, the contribution from equipped items and the resulting combat values. The game rebuilds these values from race, class, XP and gear after loading a character. Level gains refill the living player's health and power. Changing equipment caps the current pools at their new maxima.

## Data

`game/g_attribute_data.h` covers the 40 race and class pairs in `serverdata/playercreateinfo.csv` at levels 1–60. Its 2,400 rows of Strength, Agility, Stamina, Intellect and Spirit come from [player_levelstats](https://github.com/azerothcore/database-classic/blob/master/World/Setup/FullDB/player_levelstats.sql) at blob `43949abb927b7b3775e017048d0a84874b908956`. The 540 base health and mana rows come from [player_classlevelstats](https://github.com/azerothcore/database-classic/blob/master/World/Setup/FullDB/player_classlevelstats.sql) at blob `bda5c53f5309aadfad85bb4ebeaddbb5619ee132`. Keep both tables on the same Vanilla dataset. Unsupported combinations and out-of-range levels fail lookup.

## Combat values

- Stamina grants one health per point through 20 and ten per point thereafter.
- Intellect grants mana users one mana per point through 20 and fifteen per point thereafter. Rage and energy have a maximum of 100.
- Each point of Agility adds two armor. Broken gear contributes no stats.
- Melee attack power follows the [class formulas](https://github.com/cmangos/mangos-classic/blob/master/src/game/Entities/StatSystem.cpp) below, with a minimum of zero. Each 14 attack power adds one damage per second before rounding to whole hits.

| Class | Melee attack power |
| --- | --- |
| Warrior, Paladin, Druid | 3 × level + 2 × Strength − 20 |
| Hunter, Rogue | 2 × level + Strength + Agility − 20 |
| Shaman | 2 × level + 2 × Strength − 20 |
| Mage, Priest, Warlock | Strength − 10 |
