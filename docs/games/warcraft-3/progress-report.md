# Warcraft III Progress Report

OpenRealm is a playable reimplementation of Warcraft III built from the game data and campaign scripts. It supports both **Reign of Chaos** and **The Frozen Throne** campaign content.

The browser version is not tested as extensively as the native builds, runs slowly, and does not currently support network play. You can [try it in your web browser](https://corepunch.github.io/open-realm/play/).

It has been tested with the original Reign of Chaos and The Frozen Throne CDs, and with the legacy version 1.29 available through the Reforged download. The Reforged version itself is not supported yet.

OpenRealm is still a work in progress, so changes may occasionally introduce regressions.

## Performance

The frame rate is limited to 60 FPS by default. The contributor reported around 30 FPS on simple levels on an RG40xx H. This is a playtest observation, not a benchmark or a minimum hardware requirement.

## Current status

- The contributor reported playable campaign levels in Reign of Chaos and The Frozen Throne. The [build and automated tests for this report](https://github.com/corepunch/open-realm/actions/runs/46138432397) passed; they do not establish that every campaign level can be completed from start to finish.
- Core base-building mechanics work for all four races: Human, Orc, Undead, and Night Elf.
- The game implements Warcraft III abilities and items, with fidelity gaps noted below.
- Network play works, but has not been tested as extensively as single-player.

## Differences from retail

OpenRealm is a rewrite, not a decompilation of Blizzard's original executable. Some behavior therefore differs from retail, and individual systems can still have bugs or compatibility gaps. In particular:

- Campaign and computer-player AI may behave differently and can be broken in some situations.
- Abilities with complex damage paths may resolve differently.
- Pathfinding can produce different movement and routing.
- Particle and other visual effects may differ.

These differences can affect individual levels. Include the campaign, mission, game-data version, and OpenRealm build when reporting a blocker.

## How to help

- Test the game and compare its behavior with retail Warcraft III; report differences and bugs.
- Try custom maps and report compatibility issues.
- Contribute fixes for gameplay and presentation disparities.
- Join the conversation on our [friendly Discord](https://discord.gg/MxkUMWsKGs).
