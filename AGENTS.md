# OpenWarcraft Agent Guide

## Project Context

This codebase is inspired by **Quake 2** (id Software). The developer is deeply familiar with Quake 2's architecture and source code. **Quake 2 is the primary reference** for all lifecycle, state communication, UI control, movement, and entity patterns. Use **Quake 3** as a secondary reference for features Q2 lacks, such as client-side UI libraries or renderer module separation.

**The game module is `game.dll`; the client is a universal `client.dll`.** Keep as much logic as possible in `games/<game>/game/` and do not leak it into `client/`. The client decodes, interpolates, predicts the local player's own input and draws what the game authored — it should be able to run a game it has never heard of. See [Game Logic Stays in the Game Module](guides/architecture.md#game-logic-stays-in-the-game-module).

## Work by scope

Use the relevant guide sections for the change. Search the [topic index](guides/topics.md)
by subsystem when needed. Follow the links directly to the owning documents.
Keep paths relative to the repository root when running commands.

- **Implementation** — Follow the [C style and ownership rules](guides/coding.md).
  Resolve behavior from authoritative data. No hacks, silent fallbacks or hidden errors.
  Keep shared engine code game-neutral. Follow the [architecture contracts](guides/architecture.md)
  for module boundaries, datagrams, client mirrors, server authoring and browser support.
  Preserve network wire compatibility unless explicitly approved. Reject incompatible saves.
- **Tests and fixes** — Follow [test discipline](guides/verification.md) and the
  [build matrix](guides/contributing.md#pr-hygiene-and-protocol-stability).
  Record the baseline and reproduce bugs in a failing test before changing code.
  Verify the production path headlessly. Launch only for a named coverage gap.
  Bound launch exceptions with `+com_frame_limit`. Never weaken a failing test.
  Test Warcraft III data and UI changes in both ROC and TFT. Run `make test`
  for code, executable fixtures and build changes. Reuse valid results for the same inputs.
- **Tools** — Use the [command conventions](guides/commands.md) for console and CLI changes.
  After two or three identical failures, stop retrying, explain the failure and
  proposed workaround, and ask how to proceed.
- **Documentation and review** — Record durable findings with the owning subsystem.
  Follow the [documentation, protocol, PR and issue rules](guides/contributing.md).
  Check changed links for documentation-only edits. Add commits without rewriting
  history or force-pushing. Describe what changed and why without comparisons to other games.

## WC3 UI Tooling — fdfbindgen

Follow the [UI guide](guides/ui.md) for FDF generation, mouse input, UI module
boundaries and missing asset placeholders.

## Further Reading

| Topic | File |
|-------|------|
| Architecture, engine boundaries, struct/API discipline, network contracts | [ARCHITECTURE.md](ARCHITECTURE.md) |
| Test discipline, build & linking rules, MPQ fixture rules | [CONTRIBUTING.md](CONTRIBUTING.md) |
| GitHub release publication, contributor notes, platform artifacts and verification | [docs/releasing.md](docs/releasing.md) |
| Agent documentation capture, placement, templates, and indexing | [docs/documentation-guide.md](docs/documentation-guide.md) |
| Subsystem documentation, diagnostics and platform workflows | [Topic index](guides/topics.md) |
