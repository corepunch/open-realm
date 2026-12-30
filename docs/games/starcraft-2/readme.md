# StarCraft II

This is an alternate game target for StarCraft II data experiments. It exists mainly to keep the engine honest across more than one Blizzard RTS asset family and to exercise the M3 renderer path behind the same selected-game module boundary.

The code here owns a small game module and the StarCraft II M3 renderer hooks.

## Status

Prototype map-rendering and Galaxy scripting target.

`opensc2` builds, links, and provides a clean place for M3 work. It is not a complete playable StarCraft II implementation. It has a partial server-authored HUD and Galaxy host, including a verified TRaynor01 intro/post-intro script route. The current value is technical: model format coverage, renderer integration, and a second RTS-shaped game module.

## Working

- Separate `opensc2` executable and game/renderer libraries.
- Selected-game module integration for StarCraft II via the shared engine build.
- M3 model loader entry point for StarCraft II model data.
- M3 material, reference table, sequence, keyframe interpolation, and shader scaffolding.
- Basic skeletal/skinned model render path through the compound renderer.
- Minimal game module that can initialize, load map collision through the shared map interface, and provide required game exports.
- Local main menu with campaign and custom map selection, sound and camera preferences, and quit confirmation.
- Build integration through `make opensc2`.

## Partial

- M3 support is actively shaped around the renderer path and is not full StarCraft II asset parity.
- The game module is intentionally minimal and mostly acts as a host for map/model experiments.
- The SC2 HUD parses native layouts and sends server-authored frames; many dynamic gameplay bindings remain incomplete.
- Map/world behavior is placeholder-level compared with the Warcraft III target.

## Not There Yet

- Playable StarCraft II gameplay.
- Complete StarCraft II catalog, trigger/event, ability, race, and campaign systems.
- Full SC2 map format support.
- Complete M3 material, animation, particle, attachment, and lighting fidelity.
- Complete StarCraft II menus/HUD, editor-like behavior, and multiplayer flow.

## Build And Run

Build:

```bash
make opensc2
```

Pass a retail CASC installation or the directory containing the demo's `Mods/Core.SC2Mod` and `Mods/Liberty.SC2Mod`. The default is `SC2DATA` if set, otherwise `data/StarCraft2`. On macOS, `run-sc2` also accepts an ISO and mounts it read-only for the duration of the run. Retail requires the [local CascLib build](map-storage-and-loading.md#retail-casc-storage-and-launch).

```bash
make run-sc2 SC2_DATA="/path/to/StarCraft2.iso"
make run-sc2 SC2_DATA="/path/to/StarCraft2"
make run-sc2 SC2_DATA="/path/to/StarCraft2-demo.iso"
```

Pass a map explicitly to skip the menu. The faction-specific run targets also start directly on their component maps.

```bash
build/bin/opensc2 -data data/StarCraft2 +map TRaynor01
make run-sc2 ARGS="+map Maps/Campaign/TRaynor01.SC2Map"
```

## Front end

`cl_start_menu` queues `menu_main` on a disconnected client. The menu detects the installed layout set before binding the controls.

### Retail

Build 5.0.17 uses a browser for account authentication. The local [OfflineLogin.SC2Layout](https://github.com/corepunch/open-realm/blob/main/games/starcraft-2/share/UI/Layout/Glue/OfflineLogin.SC2Layout) extends the installed `ScreenLoginUnified` template with a Wings of Liberty guest panel based on the original screen reference. It uses the installation's logo, buttons, text fields, styles, and background. The account fields are display-only. The client never accepts credentials or connects to Battle.net.

Choose **Play as Guest** or press Enter to open `ScreenNavigationSC2`. Use the number keys 1, 2, 5 and 7 for Home, Campaign, Custom and Replays. Custom lists local maps. The campaign selector and empty replay panel are for browsing. Online services, campaign progression, and replay playback are unavailable. Escape opens the system menu. Options controls sound, and Quit asks for confirmation.

The menu reads Core and Liberty data with English localization. It resolves the product catalogs alongside the base catalogs and follows the Planets cutscene to its camera actor. The source assets stay in the local installation or ISO.

### Demo

The demo reads `UI/Layout/Glue/ScreenSingle.SC2Layout` and its campaign and standard control templates. Its manifest also lists `ScreenMainMenu`, which is absent from the archives.

The controller in `games/starcraft-2/menu/screens/main_menu.c` binds actions to the original frames. New Campaign and Play Versus A.I. open the local map picker. Select a row, then click Play or press Enter to launch that map. The menu does not set up AI opponents or track campaign progression. Tutorial opens the installed tutorial map when available. Continue, Load and Challenges are disabled. The Game Menu button opens Options and Exit through the game's standard dialog controls.

| Command | Behavior |
| --- | --- |
| `menu_campaign` | Lists standalone maps under `Maps/Campaign/` and `Maps/Campaigns/`. |
| `menu_custom` | Lists other mounted `.SC2Map` and `.SC2Components` paths. |
| `menu_options` | Shows the sound, edge scrolling and control group camera preferences in sequence. |
| `menu_quit` | Opens the original exit confirmation with No selected. |

Use Up/Down to change the selection, Tab to move between controls and Enter to activate. Page Up/Down, Left/Right and the wheel change map pages. Escape returns to the main menu or opens quit confirmation there. The picker takes one snapshot per visit through `FS_GetFileList("Maps", ...)` and displays filename stems. The selected map supplies its English title, dimensions, tileset and minimap when present. Play queues a quoted `map` command with the full normalized path. For localized mission titles and aliases see the separate [terminal picker](map-picker.md).

The layout owns anchors, sizes, label styles, texture references and list metrics. The renderer reads `UI/FontStyles.SC2Style`, resolves `@@` images through layered `GameData/Assets.txt` and resolves `@` strings through `LocalizedData/GameStrings.txt`. The unpopulated campaign progress slot uses the archive's single-player introduction art. `ScreenBackground` hosts the `MainMenuSpace` model from `GameData/ModelData.xml`. Loading releases menu bindings. The [in-game HUD](hud-layout-pipeline.md) has its own layout host.

Run `make test-sc2` or use `build/bin/test_sc2 'sc2_menu*'` after building the fixture binary. Synthetic archives exercise the production parser and menu exports without redistributing game files. For a framebuffer check with a local installation use `make run-sc2 SC2_DATA="/path/to/StarCraft2" ARGS="+set vid_hidden 1 +screenshot 4 +com_frame_limit 10"`.

## Notes

This target expects locally supplied StarCraft II data for real asset experiments. Original assets, names, and game data belong to Blizzard Entertainment. The directory is here so the engine can grow beyond one asset format without pretending the SC2 game is already built.

## Documentation

Public reverse-engineering and modding references for how StarCraft II maps are stored, opened, and rendered. Not Blizzard documentation and not a complete implementation spec — a map for loader and renderer work.

### Documents

- [Unit transforms, burial and Tank combat](unit-transforms-and-combat.md) — native state identity, weapon turret assignments, effect sets, splash bands and regression coverage.

- [Map Storage And Loading](map-storage-and-loading.md) — container format, component folders, dependency/XML loading behavior, and cache/download context.
- [Embedded Map Files](embedded-map-files.md) — full binary specs for all known files inside `.SC2Map` archives.
- [Map, Model, And Unit Data](map-model-unit-data.md) — practical path from placed objects through catalog XML to M3 models.
- [Terrain And World Rendering](terrain-and-world-rendering.md) — cliff normal welding, authoritative texture batches, and texture lifetime rules.
- [Parser Notes](parser-notes.md) — practical loading order and implementation guidance.
- [HUD Layout Pipeline](hud-layout-pipeline.md) — `.SC2Layout` → `sc2BaseFrame_t` → `uiFrame_t` → `svc_layout` pipeline; UI texture resolution via Assets.txt.
- [Galaxy Scripting](galaxy-scripting.md) — VM lifecycle, trigger wrappers, lookup indexes, isolated regressions, and remaining campaign gaps.
- [Galaxy Presentation State](galaxy-presentation.md) — objective IDs/text, actor ABI/scopes, conversation metadata, and presentation boundaries.
- [Galaxy Native Coverage](galaxy-native-coverage.md) — full missing/placeholder inventory, archive extraction, audit limits, and implementation priorities.
- [UI Layout Format](ui-layout-format.md) — `.SC2Layout` XML syntax, DescIndex manifest, layout directory structure, frame class hierarchy, Galaxy Script overview, and community resources.
- [References](references.md) — all public sources, tools, and GitHub repos used.
- [Sounds](sounds.md)

### File Format Details

- [MapInfo](file-formats/mapinfo.md) — complete `MapInfo` binary struct with all fields and player slot layout.
- [PlacedObjects](file-formats/objects.md) — complete `<PlacedObjects>` XML schema.
- [Actors And Models](file-formats/actors-and-models.md) — actor system, `CActorUnit` key fields, `CModel` catalog fields.
- [M3 Model Format](file-formats/m3.md) — M3 binary model format: reference table, geometry, skeleton, animations, materials.
- [Assets.txt (UI Texture Catalog)](file-formats/assets-txt.md) — `GameData/Assets.txt` skin format (`UI/Key=path`), archive priority, and how `hud.c` loads it.

### Short Version

`.SC2Map`, `.SC2Mod`, `.SC2Archive`, and `.s2ma` files are MPQ archives. A map contains metadata, terrain/pathing binary layers, placed-object XML, minimap/loading assets, localized strings, trigger/Galaxy code, and map-local game-data XML.

### Implementation Status

| Area | Status |
| --- | --- |
| MPQ loading | done |
| `MapInfo` | done |
| `Objects` (units, doodads) | done |
| `t3Terrain.xml` (cliff sets, cells, textures) | done |
| `t3HeightMap` | done |
| `t3SyncHeightMap` (fine height detail) | done |
| `t3SyncCliffLevel` | done |
| `t3CellFlags` | done |
| `t3TextureMasks` | done |
| Terrain rendering (ground + cliff walls) | done |
| Cliff config canonicalization | done |
| `t3SyncPathingInfo` (pathing) | **not started** |
| `t3Water` | **not started** |
| `t3FluffDoodad` | **not started** |
| Catalog-driven unit → model resolution | Layered unit/actor/model lookup implemented; broader catalog conformance remains partial |
| `.m3a` animation supplements | **not started** |
| Team-color texture swapping | **not started** |

- [Selection and control](selection-and-control.md): dropped-unit ownership, shared WC3 routing, M3 picking and rings.
