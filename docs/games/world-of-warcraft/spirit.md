# Spirit release and reclaim

On death, choose **Release Spirit** or enter `cmd release`. The server leaves a nonselectable copy of the death pose at the corpse and moves the ghost to the nearest eligible graveyard on the current map. The copy has no loot or interaction state. The ghost can move while dead.

Return to within five horizontal units of the body and choose **Reclaim** or enter `cmd reclaim`. The server validates the owner and corpse identity, then restores half the character's maximum health and power. Death and ghost state are local to the session. See the [corpse lifetime reference](https://github.com/Kelsidavis/WoWee/commit/395a8f77c4bcf403350bb54c90b217f6ac8e73b6).

## Graveyard selection

Positions come from the current map's `WorldSafeLocs` records. The game matches each ID against the faction list in `g_spirit.c` from [graveyard_zone](https://github.com/azerothcore/azerothcore-wotlk/blob/master/data/sql/base/db_world/graveyard_zone.sql). Alliance races 1, 3, 4 and 7 use faction 469. Horde races 2, 5, 6 and 8 use faction 67. Both can use unambiguous neutral entries (0).

The list excludes conflicting faction associations and battleground maps 30, 489 and 529. If there is no eligible location, the player remains at the death position and can retry release.
