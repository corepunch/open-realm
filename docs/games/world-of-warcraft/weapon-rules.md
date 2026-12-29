# Weapon rules and durability

## Eligibility

Equipping a weapon checks its required level, slot, `AllowableClass` bit mask and the class's weapon proficiencies. Polearms require level 20. Rogues can dual wield at level 10, Warriors and Hunters at 20. Class permissions include weapons that can be learned from a weapon master. Individual training purchases and weapon skill ratings remain outside this check.

## Wear and repairs

Each item carries the number of durability points lost. Zero means pristine. The value travels with the item through equipment exchanges, the backpack, bank and buyback. The server rejects values above the item's maximum. Death costs equipped gear 10% of its maximum durability, rounded down to whole points. Backpack items are spared. Broken gear supplies no attacks or bonuses.

A [repair merchant](merchants.md) quotes the cost of restoring all damaged equipped and backpack gear. The game checks the active vendor, repair flag (`0x1000`), distance, revision and funds before deducting copper and clearing wear. Missing price rows prevent a repair.

`DurabilityCosts.dbc` supplies the weapon or armor subclass multiplier at the item's level. `DurabilityQuality.dbc` supplies the quality multiplier at ID `(quality + 1) * 2`. Each damaged item costs `round(wear × subclass multiplier × quality multiplier)` copper with a minimum of one copper.

## References

- [Blizzard's WoW Classic manual: weapon skills and proficiency](https://us.media.blizzard.com/manuals/wow/wow-classic-manual-enUS.pdf)
- [Classic class weapon skill table](https://wow-guides.com/knowledge/weapon-skills)
- [Classic Dual Wield spell](https://www.wowhead.com/classic/spell=674/dual-wield)
- [Wrath `DurabilityCosts.dbc` schema](https://trinitycore.info/files/DBC/335/durabilitycosts)
- [Wrath `DurabilityQuality.dbc` schema](https://trinitycore.info/files/DBC/335/durabilityquality)
- [TrinityCore 3.3.5 repair-cost implementation](https://335.trinitycore.net/dc/d3f/item_8cpp_source)
- [Durability and merchant repair handling](https://github.com/Kelsidavis/WoWee/commit/1dd1a431f4c2109159ed36ea23f9cca57e497653)
