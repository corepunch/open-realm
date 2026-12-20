# Architecture

See [ARCHITECTURE.md](../ARCHITECTURE.md) for the full engine/game boundary, module structure, network state contracts, engine struct/API discipline, and UI rendering overview.

Key principles inline:
- Runtime modules communicate through function tables (`R_GetAPI`, `M_GetAPI`, game imports/exports).
- The server controls what the client draws via state bits in `playerState_t`. The client just reads them.
- Logic lives in the game module; the client is universal. Send results, never parameters the client must evaluate —
  see [Game Logic Stays in the Game Module](#game-logic-stays-in-the-game-module).
- Never hardcode game-specific asset names, animation names, or franchise-specific literals in engine code —
  including enum members, macros, and struct field names in `common/`, `renderer/`, `client/`, `server/`.
  A named boolean for one race/unit/spell (e.g. `RF_BUILDING_FIRE_UNDEAD`) does not belong in a shared enum
  even though the flags field itself is generic infrastructure. "Franchise-specific" also includes generic-sounding
  resources and mechanics unique to one game's design, such as WC3 Gold/Lumber, SC2 Minerals/Vespene, and WoW talent
  points. If a symbol added to a non-`games/` path is only consumed by one `games/<game>/` implementation, stop — move
  the resolution into that game directory and expose a generic field or callback instead, even when the name contains
  no obvious proper noun.
- Never use `#ifdef SC2`/`#ifdef WOW`/`#ifdef WC3` (or any per-game macro) to gate *any* code in shared engine
  files (`client/`, `common/`, `renderer/`, `server/`) — not just constants, but branches, command handlers,
  and logic blocks too. If code only matters for one game, it belongs in `games/<game>/`, reached through the
  existing function-table/vtable boundary (`re.*`, `gi.*`/`ge.*`, or a suitable gameplay interface; never `menu.*` for HUD).
  A shared dispatcher should stay entirely game-agnostic even when only one game currently drives it — other
  games simply never send that command, which is already harmless without a compile guard. Per-game constants
  live in `games/*/common/ui_constants.h` and resolve via the per-game `-I` include path.
- **Never widen `entityState_t` or `playerState_t` without asking.** These structs are network contracts — every byte change affects bandwidth, delta compression, and snapshot size. If you need more data in the entity state, discuss with the developer first. Use existing fields, renderer-side caches, or DBC lookups instead.

## Game Logic Stays in the Game Module

Quake 2/3 model: `games/<game>/game/` is `game.dll` and owns logic; `client/` is a universal `client.dll`.
Full rationale, ownership table and worked example: [docs/architecture/game-client-boundary.md](../docs/architecture/game-client-boundary.md).

- **Never evaluate game behaviour in `client/`.** A formula, oscillator, curve, random pick, timer, threshold, or
  state machine whose inputs came from the server is logic. Evaluate it in the game and send the *result*. This holds
  even when nothing in the code is named after a game — a generic-looking `CL_*` helper that turns a rate and a
  magnitude into motion is still game logic in the wrong module.
- **Send results, not parameters.** New `playerState_t`, `entityState_t`, or message fields must be values the client
  can use without interpretation (a position, an offset, a registered asset index, a visibility bit). Fields such as
  magnitude, velocity, mode flags, or rule ids mean the consumer has to know the rule, so the logic travelled with them.
- **The client's whole job is: decode, interpolate two server samples, predict the local player's own generic input,
  draw server-authored payloads.** If a change needs more than that, it belongs in the game or in that game's renderer.
- **Render-rate presentation that needs a game's assets goes in `games/<game>/renderer/`** behind `re.*` (particles,
  MDX event children, weather, terrain deformation), started by a typed one-shot event the client merely forwards.
  There is no `cgame`; do not grow one inside `client/`.
- **Accept the server tick.** A game-evaluated value is sampled at 10 Hz and interpolated. Do not move evaluation into
  the client to gain frequency; raise it with the developer as a contract question instead.
- **Follow the Quake 2 precedent before inventing one.** View shake is `p_view.c` kicks (`playerState_t.viewoffset` /
  `eyeoffset` here), HUD is a server-authored layout, temp entities carry data to draw rather than rules to apply.
- **Reference failure:** PR 547 added WC3 camera-noise parameters to `playerState_t` and ran the waveform in
  `client/cl_view.c`. It passed the engine-boundary audit because no symbol was game-named. The audit is necessary,
  not sufficient — read every `client/` diff for evaluation, not just for names.

## Game Datagram and Client Mirror Discipline

- **Verify the transport before assuming loss.** Before adding resync or ack logic, read `Netchan_Transmit`, `NET_SendPacket` and `sv_user.c`. If frames are actually reliable or acked, stop and report instead of building the fix.
- **Unreliable datagrams must self-heal.** Never clear a row's dirty bit just because it was written into an unreliable datagram; one dropped packet then desyncs the client permanently. Prefer full snapshots (weather, tints) that converge on the next send. When deltas are needed, send dirty rows first, then run a per-client background sweep: a cursor per player, every `INTERVAL` frames send the next band with at most `BYTES` of payload, wrapping at the last row. Define both as `#defines` with units, reset the cursor on full-mark, route sweep chunks through the existing datagram path and size budget, and bump client generation only when a cell actually changed. Test: dropping one datagram still converges after the sweep; dirty rows take priority; prove the sweep through the real scheduler entry point (`G_RunFrame`), not by calling the drain directly.
- **Client mirrors accept multiple chunks per frame.** Never let a later chunk overwrite an earlier chunk's dirty range before render. Add a test that parses two chunks before any render and asserts both ranges are present and generation advanced.
- **Prefer full recompute over incremental caches.** On generation change, recompute all derived corners/active flags from the full mask in a GL-free pure function, plus a second pure function for the tile mask. Remove dirty-band and seam-neighbour logic and delete the removed dirty fields from every owner (`client_state`, `viewDef`, `cl_parse.c`, `cl_view.c`). Unit-test a single corner, a map edge, and a seam at a former chunk boundary.
- **One shared struct, one lookup, one flag registry.** Define the shared mask once (e.g. `terrainMask_t {width, height, origin, cell_size, cells, generation}` in `common/`) and use it in both `client_state` and `viewDef` so the handoff is one assignment. Provide one point-to-cell `static inline` in the same common header (origin, cell_size, width, height) used by both server and client; outside the grid means not present. Test server/client agreement at cell boundaries, the max edge, and outside the grid. Keep all datagram flags in one common registry header with a `COUNT` mask and static asserts; never build ad-hoc `~(A|B)` masks in `cl_parse.c`, and never include one feature header from another just for flags.
- **Wire structs are explicit.** Replace implicit padding with an explicit `USHORT reserved` field written as 0; size and offsets stay identical.
- **Failed parses must not move the cursor.** `CL_Parse*` helpers must not touch `readcount` on failure; the frame parser discards the rest of the message.
- **Check query results before acting.** Call follow-up hooks (e.g. `CL_GameModifyBuildPathing`) only when the query (e.g. `CM_GetPathingFlagsAt`) succeeded.
- **Exact-size renderer buffers.** Count emitted tiles first and allocate exactly N vertices each, or reuse a growing persistent buffer. No world-sized worst-case allocation per rebuild. Keep loud error reporting.
- **Factor, don't fork, existing renderer paths.** Keep existing signatures (e.g. `R_MakeSplatTile`, `R_GenerateSplatTiles`) with no per-feature identity checks; factor shared quad construction into one static helper used by the old path and the new tile maker. Delete dead declarations/definitions and fix error strings that name them; make single-use helpers static.
- **Hoist per-cell work to the mutator.** Compute masks/lookups once per public mutator (point, radius, rect, set-state) and pass the result down, not once per changed cell.

## Server-Authoring Pattern (Quake 2 STAT_LAYOUTS)

- `uiflags` bitmask hides layout layers: each bit corresponds to a `UILAYOUTLAYER` value. Server sets bits to hide layers, client checks `(1 << layer) & uiflags`.
- `client_ui_state` enum (`CLIENT_UI_GAME`, `CLIENT_UI_LOADING`, `CLIENT_UI_CINEMATIC`) controls broad client modes.
- Never hardcode game-mode-specific skip logic in the client. The server sets the appropriate flags; the client respects them.

## Domain

- This is a **real-time strategy game** (RTS), so game logic should account for unit management, pathfinding, resource gathering, building construction, and large numbers of entities — adapted from the Quake 2/3 entity/server model where applicable.

## Browser platform

Browser engine build/run steps and current limitations are recorded in
[Browser run guide](../docs/platform/browser-run.md) and
[Browser platform](../docs/platform/browser.md). The foundation smoke test is not
the Warcraft III runtime. Keep browser adapters outside the universal client
and game simulation modules.
