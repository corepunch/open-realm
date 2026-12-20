# Documentation Discipline

- **Documentation is part of the task, not optional cleanup.** Any fact that required looking through code, authoritative game data,
  runtime logs, history, issues/PRs, or external references must be written into reusable agent-facing documentation before finishing.
- Capture the answer a future agent would otherwise have to reconstruct: ownership and data flow, schema/field meanings, defaults and
  sentinels, lookup chains, version differences, exact diagnostic commands, confirmed root cause, and misleading approaches to avoid.
- When implementing or changing a feature, add or adjust agent-friendly documentation if the change introduces a new workflow, tool,
  convention, subsystem, or non-obvious constraint.
- Put durable documentation under `docs/`: shared workflows at `docs/`, engine architecture at `docs/architecture/`, and game-specific material at `docs/games/<game>/`.
- Keep AGENTS.md as a concise index and rule set. Detailed workflows and reference material belong in dedicated files.
- Keep documentation concise and actionable — prefer command examples and file paths over prose.
- **Populate docs as you go.** Do not leave findings only in conversation context, terminal output, or code comments. If no document
  exists for the subsystem, create one.
- Add every new dedicated document to the nearest table of contents (`AGENTS.md`, a game `readme.md`, or an architecture index) and add
  cross-links from adjacent workflow/reference documents when that makes the knowledge easier to find.
- Follow [docs/documentation-guide.md](../docs/documentation-guide.md) for what to capture, where to put it, and the completion checklist.
- **Before finishing any diff that touches `common/`, `renderer/`, `client/`, or `server/`**, re-read every
  new enum member, macro, and struct field you added. If any symbol name contains a race, faction, unit, or
  spell name from a specific game's fiction, stop and move it into `games/<game>/` — see
  [docs/architecture/server-selected-effects.md](../docs/architecture/server-selected-effects.md).

## PR Hygiene and Protocol Stability

- **Add commits; never rewrite history or force-push.**
- **Commit messages and PR descriptions describe only what the change does and why.** Do not name other games or engines (Quake 2, etc.) or justify the change by comparison with them; state the problem, the behavior now, and the tests. Reference-engine comparisons belong in code comments or docs only where they explain a contract.
- **Network wire format stays bit-compatible unless explicitly approved.** Network flags and message layouts remain unchanged. Save formats follow the strict rejection policy above; bump their version when their contract changes. State network and save-format impact separately in the PR description.
- **Note the baseline before fixing.** Run `make test` first and record pre-existing failures. Write each new test before its fix and confirm it fails.
- **Build the matrix.** Finish with `make test` plus the affected engine suites, building with and without each relevant `DEBUG` define, and building every game target whose shared path changed (e.g. SC2 and WoW for `common/`/`client/`/`renderer/` changes).
- **Write the PR description:** summary, protocol impact, test commands, and a proposed split with dependency order (e.g. (1) server state, JASS, save and tests; (2) wire and client mirror; (3) renderer). Propose the split; do not split or squash the PR yourself.
- **Docs move with code; plans do not survive.** Fold durable plan content (target model, constraints) into the subsystem doc, delete the plan file, fix its links, and grep for other references. Update coverage docs to list only what the subsystem doc still calls remaining, and check adjacent docs (construction, race mechanics, save/load, JASS) for stale statements.

## GitHub Issues

- Before creating a GitHub issue, check available labels with `gh label list`.
- When creating issues, assign appropriate labels (e.g. `enhancement`, `warcraft-3`, `world-of-warcraft`, `renderer`, `ui`).
- If a needed label doesn't exist, create it first with `gh label create`.
- Keep issue titles at most 80 characters.
- Keep issues scoped to one game/title when possible.
