# Character progress

Character select assigns an opaque ID to each entry of `characters.xml` and passes it with the display name to the game. Existing names can be duplicated. Only a committed roster ID selects a save file. ID allocation checks for existing saves, including files left by deleted characters. Sessions without a selected ID are transient.

## Saves

**Character saves require version 4.** The loader checks the exact structure size, version, checksum, character class, learned spell ranks, both talent builds and their separate point budgets, equipment slots, class and level eligibility, item wear and reinforcement, profession skills and recipes and contact records before modifying the character. It rejects older or corrupt files and prevents the session from overwriting them. A missing file starts a new character. The binary format requires a compatible C structure layout and byte order.

The snapshot includes the backpack and bank, copper, total XP, [weapons, clothing, shields and wear](equipment.md), [both talent builds and the active specialization](talents.md), [professions](crafting.md), [contacts](social.md), [learned spell ranks](spellbook.md), class-valid action bindings, quest history and kill credit, known taxi nodes and exploration. Empty action bindings stay empty. Pending crafts, trainer sessions, position, active flight, open panels, current social status, [ghost and corpse state](spirit.md) and combat timers are transient.

On map change, disconnect and shutdown the game writes a temporary file and atomically replaces the previous save. A failed write blocks switching characters. A transition of the same character preserves progress in memory. An aborted spawn cannot overwrite the incoming save before the game restores it.

## Experience and levels

The server keeps total XP in `uint32_t`. The Character panel shows level, XP earned within the level and the amount needed for the next one. It uses full-width counts even where the existing 16-bit cumulative HUD stats saturate. The first 59 thresholds come from the reference client's 3.3.5a `player_xp_for_level` table. This mode caps the level at 60. Quest rewards and cheats can still add total XP up to the integer limit after the cap. Kills stop granting XP at the cap.

`Wow_AIDie` is the single transition that grants credit. A living player must kill a hostile monster with an imported creature entry. The starter encounters pair their existing display overrides with template entries 299, 113, 6 and 735. The game keeps display IDs for art, loot and kill objectives. It reads the encounter level from the template minimum and uses the template's experience modifier. Shared display IDs alone cannot identify a creature's level.

The [reference kill formula](https://github.com/Kelsidavis/WoWee/commit/78442f8aea8054d72e59e67ab363946edb8d0271) excludes trivial opponents. Base XP is 45 plus five times the creature level. Each level of difference adjusts the multiplier by 5 percentage points, clamped to 0.1–2.0, before the experience modifier. The combat feedback layer shows the gain for 1.5 seconds. A level change also rebuilds [character attributes](attributes.md), refills health and power for a living player and refreshes the player frame.

Run `make test-wow-game test-wow-engine test-wow-menu` for spawn-to-kill, XP rollover, training, equipment, roster identity, persistence and rejection coverage.
