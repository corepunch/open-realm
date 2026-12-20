# WC3 UI Tooling — fdfbindgen

The `fdfbindgen` tool (built at `build/bin/fdfbindgen`) reads one or more FDF files and emits a C header that maps every named frame to a typed struct field. The generated headers live in two locations:

- `games/warcraft-3/menu/generated/` — screen-level frames used by the menu/glue layer (`ui/screens/*.c`).
- `games/warcraft-3/game/generated/` — in-game HUD frames used by `game/hud/*.c`.

**When to regenerate:** any time you add, rename, or remove a named frame in an FDF file that already has a corresponding generated header, run fdfbindgen to keep the header in sync. Do not edit generated headers by hand.

**How to run — glue/menu header from MPQ:**
```
mpqtool -mpq War3.mpq cat UI/FrameDef/Glue/MainMenu.fdf \
  | build/bin/fdfbindgen -prefix MainMenu -root MainMenuFrame \
      -load UI\\FrameDef\\Glue\\MainMenu.fdf - \
  > games/warcraft-3/menu/generated/main_menu.h
```

**How to run — in-game HUD header from MPQ:**
```
mpqtool -mpq War3.mpq cat UI/FrameDef/UI/InfoPanelBuildingDetail.fdf \
  | build/bin/fdfbindgen -prefix InfoPanelBuildingDetail -root InfoPanelBuildingDetail \
      -load UI\\FrameDef\\UI\\InfoPanelTemplates.fdf \
      -load UI\\FrameDef\\UI\\InfoPanelBuildingDetail.fdf - \
  > games/warcraft-3/game/generated/info_panel_building_detail.h
```

All generated headers bind directly to frames parsed from War3.mpq FDF files. Do not generate headers from project-owned FDF files — there are none; use C code instead for frames that have no MPQ equivalent.

Key flags: `-prefix <Name>` sets the struct and function prefix; `-root <FrameName>` selects which top-level frame becomes the binding root; `-optional-root <FrameName>` adds an additional root that is allowed to be absent; `-optional-children` suppresses missing-child errors for frames that may not appear in all archive variants (e.g. TFT-only frames).

## Mouse Input Architecture

- Mouse state is owned by the client: the `mouse` global (`mouseEvent_t` in `client/cl_input.c`) is the single source of truth.
- The UI library receives push-based input callbacks during `SDL_PollEvent` in
  `CL_Input()`: `menu.MouseEvent(event, x, y, param, mods)` and
  `menu.KeyEvent(key, mods, down, time)`. `mods` carries the current
  Shift/Ctrl/Alt modifier bits.
- Game-mode-specific mouse behavior lives in per-game `cl_input_<game>.c` files via the `CL_InputMode*` functions.
- Never create a separate mouse state struct in game UI code. Never poll mouse event state during draw.

## UI Module Boundary

- **The menu library is exclusively main-menu/glue UI. No gameplay exceptions.** Never add player/entity snapshots,
  selected-unit data, HUD update callbacks, gameplay image resolution, or in-game window APIs to `menuImport_t`,
  `menuExport_t`, or a menu screen controller. `UpdateUnitUI`, `UpdatePlayerState`, and `ResolveImagePath` were
  architectural violations, not precedents. Do not replace them with renamed or opaque gameplay callbacks.
- **All in-game UI is game-authored.** HUD, pause/options dialogs, inventory, tooltips, and transient windows are authored
  in `games/<game>/game/` through `svc_layout` / `svc_window`. The generic client owns drawing, hit testing, focus,
  local frame bindings, and window interaction. Resolve recipient-specific skin aliases in the game before registering
  concrete resource paths. If the protocol cannot express a feature, extend its generic contract with tests.
- **Presentation ownership is exclusive.** `CL_MenuActive()` gates menu drawing, keyboard/text/mouse input, lobby updates,
  and registered menu commands. Loading and `ca_active` forbid menu execution even when `key_dest == key_menu`.
  A retained library or cached menu screen does not grant permission to draw or interact. Test active/loading and
  disconnect/return-to-menu paths through real screen/input/command dispatchers.
- Do not add menu imports for loading-state polling, layout decoding, mouse polling, or map gameplay state.
  Loading presentation is game-authored and drawn by the client; only `CL_PrepRefresh()` may activate a prepared world.
- Run `python3 tools/menu_boundary_audit.py` alongside the engine-boundary audit. Removal of an ABI field must remove
  its producers, consumers, screen hooks, tests of the obsolete contract, and misleading authoring documentation.
- The menu library remains loaded, but its resources are shut down on loading and initialized again on return.
  Commands retain function pointers.
  Actual unloading requires explicit command unregistration, resource teardown, and safe reload tests; it is not
  necessary for exclusive presentation. See [menu/HUD boundary](../docs/architecture/ui-system.md).

See [docs/ui-authoring.md](../docs/ui-authoring.md) for FDF conventions, screen controller patterns, ConsoleUI, and stb_fdf.h.

## Missing Asset Placeholders

Follow Quake 2's pattern. Never fail silently, never crash, never log per-frame.

- **Registration always returns a valid handle.** `R_LoadTexture` returns `tr.texture[TEX_PLACEHOLDER]` on file-not-found. `R_LoadModel` returns an empty zeroed `model_t`. Callers never get NULL.
- **Log once per unique asset.** Use a static `last_missing` pointer to suppress repeated warnings for the same filename.
- **Cache the result.** Higher-level caches store the placeholder handle just like a successful load.
- **Do not add per-frame or per-draw warnings.**
- **Do not add local null-check guards for textures returned by `R_LoadTexture`.** The function guarantees a valid pointer.
