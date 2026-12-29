# Talents

Talent points begin at level 10. Each build earns one point per level through level 60 for a total of 51. Each class has six choices across three tiers. Tier 2 opens after spending five points in Tier 1. Tier 3 opens after spending fifteen points in the first two tiers. Node rank caps are 5, 5, 10, 10, 12, and 12, so every point earned by level 60 can be spent. Rank caps apply independently to both saved builds.

| Class | Tier 1 | Tier 2 | Tier 3 |
| --- | --- | --- | --- |
| Warrior | Cruelty (+1% melee critical chance/rank), Deflection (+1% parry chance/rank) | Heavy Blows (+1% melee damage/rank), Iron Resolve (+2% health/rank) | Veteran's Guard (+2% armor/rank), Battle Rhythm (+2% attack power/rank) |
| Paladin | Vigilance (+2% armor/rank), Righteous Strikes (+1% melee damage/rank) | Lay on Hands (+1 healing/rank), Sanctuary (+2% health/rank) | Holy Purpose (+2% mana/rank), Blessed Might (+2% attack power/rank) |
| Hunter | Sure Aim (+2% ranged damage/rank), Beast Tactics (+1% melee damage/rank) | Field Dressing (+2% health/rank), Quick Draw (+2% ranged damage/rank) | Keen Senses (+2% attack power/rank), Eagle's Focus (+1 spell damage/rank) |
| Rogue | Precision (+1% melee damage/rank), Fleet Footwork (+2% armor/rank) | Open Wounds (+1% melee critical chance/rank), Shadow Guard (+2% health/rank) | Lethal Tempo (+2% attack power/rank), Deadly Aim (+2% ranged damage/rank) |
| Priest | Renewed Faith (+2% health/rank), Inner Reserve (+2% mana/rank) | Focused Prayer (−50 ms cast time/rank), Divine Bulwark (+2% armor/rank) | Serenity (+1 spell damage/rank), Graceful Recovery (+2% health/rank) |
| Shaman | Totemic Force (+2% attack power/rank), Ancestral Vigor (+2% health/rank) | Stormstrike (+1% melee damage/rank), Clear Current (+2% mana/rank) | Elemental Reach (−50 ms cast time/rank), Spirit's Grace (+1 healing/rank) |
| Mage | Improved Fireball (−100 ms Fireball cast time/rank), Improved Frostbolt (−100 ms Frostbolt cast time/rank) | Arcane Reserve (+2% mana/rank), Elemental Power (+1 spell damage/rank) | Focused Casting (−50 ms cast time/rank), Mystic Recovery (+2% health/rank) |
| Warlock | Demonic Resilience (+2% health/rank), Dark Knowledge (+1 spell damage/rank) | Soul Reserve (+2% mana/rank), Withering Touch (+1% melee damage/rank) | Fel Mastery (−50 ms cast time/rank), Shadow Renewal (+1 healing/rank) |
| Druid | Natural Toughness (+2% health/rank), Predator's Instinct (+1% melee critical chance/rank) | Wild Strikes (+1% melee damage/rank), Living Bark (+2% armor/rank) | Moonlit Focus (+1 spell damage/rank), Renewing Spirit (+1 healing/rank) |

Open **Talents** and use **Learn** to allocate the active build. `cmd talent 0` through `cmd talent 5` spend a point in the corresponding row. `cmd talent reset` clears the current build. Choose **Spec 1** or **Spec 2** to switch, or enter `cmd spec 1` or `cmd spec 2`. Editing and switching require a living player outside combat, casting, crafting and flight.

Both builds and the active choice are [saved with the character](character-progress.md#saves). Switching rebuilds derived stats and caps health and power without refilling them. Improved Fireball and Improved Frostbolt affect both ranks of the matching spell. The six choices per class are local designs. See the [dual specialization reference](https://github.com/Kelsidavis/WoWee/commit/e7556605d73d3ea7719e659860b5f80043ad5a7d) and run `make test-wow-game` for rank, prerequisite, switching and persistence tests.
