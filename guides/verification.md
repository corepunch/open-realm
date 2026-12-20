# Test Discipline

- **Verify behavior with automated tests instead of launching the game wherever possible.** Do our best to reproduce in tests the situation we would otherwise inspect in a gameplay session. Use the real production entry points and scheduler/callback path, deterministic simulation time, and representative fixtures; test the action sequence and observable result rather than copying the implementation into the test. Extend the harness or fixture when coverage is missing. A headless test runner may use the game binary without opening the game or playing through a map.
- **Game launches are an exception for a named coverage gap.** Before launching, identify the specific property that cannot be verified through tests or diagnostic tools, such as framebuffer output or platform input behavior. First try to make it testable. If a launch is still needed, exercise only that gap in a bounded run and turn any discovered gameplay failure into a regression test. Once the scenario is covered, use the test; do not repeat game launches just because code was rebased, moved, or rebuilt. See [verification workflow](../CONTRIBUTING.md#test-first-behavior-verification).
- Verify every Warcraft III data/UI change in both ROC (default archives) and TFT (`-tft`). TFT archives override ROC
  paths and may replace whole FDF/string/data files rather than extending them, so cover both variants with fixtures and tests.
- **Fixtures must not hide the authored contract.** Use a non-stock Data cell so the test cannot pass on a hardcoded
  retail constant, *and* a stock-shaped case from the brief (`ability_audit -raw`): omitted ROC columns, sentinel zeros,
  and the actual BuffID/`targs` tokens. Injecting the fourcc or scale the consumer already hardcodes is not coverage.
  See [ability tests](../docs/games/warcraft-3/ability-implementation.md#4-tests-first-from-the-brief).
- **Assert the gameplay lock, not a proxy.** Expiry, cancel, and inverse tests check the observable a player would
  notice (channel code, movement flags, current order), not only the buff or helper execute already set. If another
  ability can strip that status, that path is in scope.

- **Every structural change must include or update tests.** When you add a function, change a behavior path, fix a bug, or modify a struct/API contract, check whether existing tests cover the change.
- **Do not preserve save compatibility.** Saves must match the current format version and serialized layout; reject mismatches with a diagnostic. Bump the save version when a layout, callback identity, or serialized meaning changes, even if the byte size stays the same. Do not add migrations, legacy layouts, compatibility aliases, frozen projections, or optional extensions to keep older saves loading. Store current state through the normal serializer and update rejection and round-trip tests.
- **Audit every WC3 `edict_t` field and C callback against save/load.** Any field added, removed, moved, or retyped in `games/warcraft-3/game/g_local.h` must update the persistence contract in `games/warcraft-3/game/g_save.c` in the same change. Plain value fields are retained by the raw `edict_t` record; entity/client pointers must use a stable `fields[]` fixup, and process-owned pointers must be cleared and rebuilt explicitly. Roster every new `think`/`stand`/`die` in the versioned `save_cfunctions[]` table and add a round-trip while that pointer is live; advancing the thinker with `G_RunEntities` does not prove `WriteGame`. Add a focused ROC/TFT round-trip test for the field and an invalid-reference test when applicable; never rely only on the save header's `sizeof(edict_t)` check.
- **Engine/game-boundary diff check:** Before finishing any diff that touches `client/`, `common/`, `renderer/`, or
  `server/`, check the diff for two things: (1) any new enum member, macro, or struct field whose name contains a
  race/faction/unit/spell/franchise-specific proper noun, and (2) any new `#ifdef <GAME>` guard or hardcoded
  per-game command string added to a function that previously had none. Either one means the change belongs in
  `games/<game>/` instead — route it through the shared dispatcher's existing function-table hook (or add one)
  rather than branching inline. "Franchise-specific" includes generic-sounding resource and mechanic names that are
  unique to one game's design, such as WC3 Gold/Lumber, SC2 Minerals/Vespene, or WoW talent points; it is not limited
  to character, race, or spell names. If a new `common/`, `client/`, `renderer/`, or `server/` symbol is only consumed
  by logic in one `games/<game>/` directory, that is itself the signal to move it, regardless of how generic the name
  sounds. A `client/` change that *evaluates* server-supplied parameters (rate, magnitude, curve, mode) is a third
  violation with no tell-tale name; see [Game Logic Stays in the Game Module](architecture.md#game-logic-stays-in-the-game-module).
  Run the engine-boundary check mechanically with `python3 tools/engine_boundary_audit.py`: it diffs those
  directories against `main` and flags new symbols matching the maintained per-game term list and new `#ifdef <GAME>`
  guards. Run it before finishing any diff touching those directories. See PR #412 (`EF_RESOURCE_GOLD_SOURCE` /
  `RESOURCE_GOLD_SOURCE_MIN_DISTANCE` in `common/shared.h` and `CL_BuildCursorTooCloseToGoldSource` in
  `client/cl_view.c`) for the kind of violation a visual scan missed, and see
  [docs/architecture/server-selected-effects.md](../docs/architecture/server-selected-effects.md) for the reference
  pattern and worked examples of these mistakes and the fixes.
- **New code paths need new tests.** If you add an `if` branch, a new function, a new field, or a new cache/state machine, write a test for the new path and its inverse.
- **A revert must remove the whole feature's wiring, not just the part that failed.** Before finishing a revert, list every symbol the original commits touched and confirm each is either fully removed or still has a complete, live call graph. `git diff <revert>^ <revert>` must read as self-consistent on its own; it must not depend on a later commit to become sound again. Do not leave a production entry point, such as a JASS native or command handler, driving a state machine whose periodic scheduler hookup was reverted out from under it.
- **Periodic functions need scheduler-path tests.** Any function meant to run every frame or tick, such as a `G_Run*` function, queue drain, or periodic sweep, needs a test proving the real scheduler calls it. Run the actual per-frame entry point (`G_RunFrame()` or equivalent) enough times to observe the queued state resolve; calling the drain function directly only proves it works in isolation.
- **A function with zero callers outside `tests/` is a red flag, not a coverage win.** Grep for callers before finishing a diff. If the only call sites are under `games/warcraft-3/game/tests/`, either wire it into the real path or explain in the commit message why it is intentionally test-only.
- **Cache/state-machine changes double-test.** Test both cache hit and cache miss paths, and verify performance counters where tracked.
- **Run `make test` before committing code or executable fixture/build changes.** This umbrella target runs all test binaries: `test_openwarcraft3` (net + tool_common), `test-commands`, `test-server-net`, `test-sc2`, `test-wow-*`, `test-ui`, and `test-wc3-engine` (in-engine WC3 tests). Documentation-only edits need text, link, and diff checks, not builds, game launches, or the full test suite.
- **In-engine WC3 tests** live in `games/warcraft-3/game/tests/` and run headlessly against the generated fixture MPQ via `make test-wc3-engine` (or `build/bin/openwarcraft3-tests -data build/tests +dedicated 1 +test '*'`). They exercise production game code without an interactive gameplay session or a developer's installed archives.
- **In-engine WoW tests** run headlessly via `make test-wow-engine` (or `$(openwow-tests) +dedicated 1 +test '*'`). Standalone WoW tests (no game deps) run via `make test-wow-appearances/abilities/game/entities/ui`.
- **Compile affected code and run tests before finishing implementation work.** Start with the regression reproducer,
  verify it fails before the fix and passes afterward, then run `make test`. Build every game whose shared renderer path
  changed and test the affected contracts. A game launch is not a completion requirement; report any specific coverage gap.
- **Exercise the changed behavior, not just startup.** For order, networking, and UI logic, drive the real command,
  serialization, dispatch, and lifecycle paths from the test harness and assert the resulting state or output. A successful
  main-menu startup proves none of those contracts. If a visual/platform gap still needs a game run, reach the relevant
  connected state and capture the changed behavior, following the exception rule above.
- **Auto-quit the app with `+com_frame_limit N`.** When running a game for verification, pass `+com_frame_limit 100`
  (or similar) so it exits without manual intervention. Example: `make run-wow ARGS="+com_frame_limit 100"`.
- **`git blame` before changing existing struct/API fields.** Understand why a field exists and what trade-offs were made before changing it.
- **Do not disable a failing test.** Fix the code or fix the test — do not comment it out, add `SKIP`, or reduce its coverage.
- **"Pre-existing" failures and warnings are not an excuse.** If `make test` shows failures, fix them. Remove dead dispatchers still calling old harness macros (e.g., `RUN_TEST` in migrated suites), unwrap mock callbacks accidentally wrapped in `TEST()`, and ensure test fixtures are complete (e.g., load GlobalStrings.fdf when tests resolve string-table keys). If the build emits warnings in code you encounter during a task — even in files you did not change — fix them before finishing. A warning that was there before your change is still your responsibility to remove when you touch the surrounding code or discover it during a build.
- **Keep test assertions in sync with content.** When you update action bar names, inventory names, UI strings, or any other literal values the game writes to clients, update the matching `T_STREQ`/`T_EQ` assertions in the test suite immediately. A test that checks a stale string is a silent gap, not a passing test. Do not declare a task finished if `make test` shows any failures — find the root cause and fix it.
