# Spellbook and training

Open **Spellbook** with **P** to see known abilities, costs, range, casting time and cooldowns. Select a spell to cast it or assign it to one of twelve slots. Clearing or rebinding a button preserves the cooldown. Every class starts with Attack and Healing Touch plus the class abilities below.

| Class | Innate class spell | Rank 2 ID | Level | Copper |
| --- | --- | ---: | ---: | ---: |
| Warrior | Throw | 7 | 4 | 100 |
| Paladin | Holy Light | 9 | 4 | 100 |
| Hunter | Arcane Shot | 11 | 4 | 100 |
| Rogue | Poisoned Throw | 13 | 4 | 100 |
| Priest | Smite | 15 | 4 | 100 |
| Shaman | Lightning Bolt | 17 | 4 | 100 |
| Mage | Fireball | 5 | 2 | 100 |
| Mage | Frostbolt | 22 | 6 | 200 |
| Mage | Fire Blast | 23 | 8 | 300 |
| Warlock | Shadow Bolt | 19 | 4 | 100 |
| Druid | Wrath | 21 | 4 | 100 |

The IDs are local catalog indices. Values in this small catalog are local gameplay tuning. Fireball and Frostbolt launch projectiles. Smite, Lightning Bolt, Shadow Bolt and Wrath take 1.5 seconds before talent reductions. Interruption costs no mana. Both Fire Blast ranks share one eight-second clock.

## Trainers

Right-click a living class trainer within ten units to open the spellbook with lesson buttons. For example, a Human Mage can visit Khelden Bremen near Northshire. A [profession instructor](crafting.md) opens the Professions panel. The server verifies the selected NPC's spawn identity, trainer flag, specialty, range and player state again on purchase. Walking away or changing targets prevents a stale button from charging the player.

Use **Learn** or `cmd train_spell <id>` to buy an upgrade when the required level, previous rank and copper balance are available. The previous rank remains in the book. All slots bound to it switch to the new rank. Use `cmd spellbook_select <id>`, `cmd spellbook_cast <id>` and `cmd spellbook_bind <slot> <id|clear>` for explicit selection, casting and assignment. Slots are zero-based.

The [trainer reference](https://github.com/Kelsidavis/WoWee/commit/9a01261401c6091eb442a0cdeaebb655e6a6aff7) covers available lessons and purchases. The [rank upgrade reference](https://github.com/Kelsidavis/WoWee/commit/2d587d0d4b014f75e705e0774544a224c5bcc987) covers action slots. Run `make test-wow-game test-wow-abilities` to check learned ranks, paid lessons, cast effects, interruptions and saved actions.
