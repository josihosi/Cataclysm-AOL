# Working on Cataclysm: Arsenic and Old Lace

Start with a short imagination round. Picture someone using the change in a real game.
What would they do next? Where could a test pass while the game still feels wrong?
Use that case to choose what to inspect. For a small change, one good example is enough.

## Finding your way

- [src/](src/) holds the C++ simulation and UI. [data/](data/) holds game definitions and mods.
- [tests/](tests/) contains the C++ regression tests. The [build guide](doc/SETUP.md) and [developer tooling guide](doc/c++/DEVELOPER_TOOLING.md) cover building and checking a change.
- [tools/openclaw_harness/](tools/openclaw_harness/) drives native playtests. For a playtest assignment, use the [harness guide](.agents/skills/caol-harness/SKILL.md).
- For DE67 delivery, the relevant section of the [functional specification](.de67/FS.md) describes the game logic. The [work ledger](.de67/work-ledger.md) identifies the assignment and its evidence. If you are acting as Josef’s DE67 mutator, read the [mutator guide](.de67/mutator-guidance.md) for direct discussions and reviews.

## Workspace and branches

Use one ordinary checkout per host. `dev` is the shared development branch on Mac and
Windows. Switch the clean checkout to the branch you need. Leave inactive work on its
registered GitHub branch after pushing. Reserve `master` for releases. Preserve `dev_w`
as legacy Windows history. Upstream ports and intentional backups have no active
development role.

1. Start with `git fetch origin`. Read the registry with `git show origin/dev:AGENTS.md`
   even on feature branches. Check `git status --short --branch` and `git worktree list`.
   Confirm the base is current and coordinate with anyone using the same files or build.
2. Before creating an extra branch or worktree, commit and push its entry here on `dev`.
   Record the remote branch, owner, purpose, base, host for any extra checkout, and
   criteria for integration and retirement. Keep the entry current. Reuse the branch
   for tests and small changes. Use commit IDs or a recoverable private archive for history.
3. **Commit and push each meaningful checkpoint promptly** to `origin/dev` or the
   registered branch on `origin`. Verify the GitHub SHA against `HEAD`. Record checks
   and limitations. Mark unfinished work **WIP**. Do not leave active work in local-only commits.
   If a push is blocked, report the exact blocker and local commit. Keep credentials,
   private history, personal paths, saves and test artifacts out of published commits.
4. Integrate tested work into `dev` and verify the result on GitHub. Before retiring a
   branch or worktree, confirm all unique work is preserved and its owner is finished.
   Retire the redundant branch and extra checkout safely, then remove the entry.
   Return to one checkout per host when parallel work ends.
5. At handoff, report the pushed SHA and confirm that all extra branches and worktrees
   are registered. Leave no orphan worktrees. Check for clean status or identify the
   remaining edits, owner and blocker.

### Registered exceptions

- `feature/npc-combat-ai` — Mac NPC integration agent, based on `dev` at `78992eef6c6b`.
  Integrate and retire after companion protection, danger response and concealment
  pass playtesting and regression checks.
- `feature/camp-radio-encounters` — Mac camp radio agent, based on `dev` at `78992eef6c6b`.
  Integrate and retire after checking dispatch, offscreen encounters and saved positions
  with NPC movement. The basic bulletin board is in `dev`.
- `fix/dialogue-actions` — Windows dialogue agent, planned branch from `dev` at
  `78992eef6c6b`. No remote branch yet. Keep the Mac WIP private. Windows dialogue
  publication awaits privacy approval. After approval, publish only reviewed changes,
  test dialogue actions, integrate into `dev` and retire the branch.

## Making a change

Implement gameplay changes in the production caller on `dev` or a registered branch. Building and playing that revision should exercise the new behavior by default. Tests and replays may set up a scenario and measure it, but must exercise the same gameplay code. Do not put the change behind a test-only switch or maintain a parallel gameplay implementation for comparison. Use Git revisions to compare behavior and revert a change that proves wrong.

Trace the production caller and the inputs it actually reads. Check the branch you changed and any independent path that can produce the same visible result. For a gameplay finding, identify the build, starting conditions and first observable difference so someone else can reproduce it.

Reuse the existing checkout and build cache. Preserve personal saves and active work. When a run ends, keep the needed build, continuation and concise result, and remove your disposable output.

Run `make local-ci` before publishing a verified development checkpoint or integrating
into `dev`. A WIP push does not satisfy this check. Select focused native tests with
`TEST_FILTER` when behavior changes. Use the full release rehearsal for packaging or
cross-platform changes. Report any incomplete coverage rather than treating an
unavailable check as a pass.

GitHub [mirrors dev](.github/workflows/mirror-dev.yml) automatically.
