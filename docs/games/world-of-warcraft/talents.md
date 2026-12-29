# Talents

Open **Talents** to spend one point per level beginning at level 10. Level 60 grants 51 total points. The current two choices per supported class allow ten points to be spent. Each has five ranks. Use `cmd talent 0` or `cmd talent 1` to learn and `cmd talent reset` to return all points for free. Combat, casting and taxi travel lock allocation.

| Class | Talent | Effect per rank | Maximum |
| --- | --- | --- | --- |
| Warrior | Cruelty | +1% melee critical chance | +5% |
| Warrior | Deflection | +1% parry chance | +5% |
| Mage | Improved Fireball | Fireball cast time −100 ms | −500 ms |
| Mage | Improved Frostbolt | Frostbolt cast time −100 ms | −500 ms |

`Wow_TalentCastTime` supplies the spellbook and the cast timer for both Fireball ranks and Frostbolt. `Wow_TalentMeleeDamage` checks a 0–99 roll at the attack damage point. A successful parry cancels damage and a successful critical hit doubles it. [Character saves](character-progress.md) validate the character class and point budget before restoring ranks.

WoWee introduced [full talent trees and dual specialization](https://github.com/Kelsidavis/WoWee/commit/e7556605d73d3ea7719e659860b5f80043ad5a7d) and later [corrected rank handling](https://github.com/Kelsidavis/WoWee/commit/3c13cf4b1297cf3570e13606e0d9fe935741afce). Multi-tier prerequisites, dual specialization and other classes remain open here.

The modeled ranks follow [Cruelty](https://legacyofwarcraft.com/db/classic/spell/12856.html), [Deflection](https://legacyofwarcraft.com/db/classic/spell/16466.html), [Improved Fireball](https://www.wowhead.com/classic/spell=11069/improved-fireball), and [Improved Frostbolt](https://www.wowhead.com/classic/spell=11070/improved-frostbolt). The cited rank records describe one percentage point per Warrior rank and 100 ms per Mage rank.
