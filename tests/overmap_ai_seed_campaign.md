# Seeded native campaigns

From a CAOL checkout with a matching curses `tests/cata_test`, use a POSIX host
for execution. Each attempt starts the native test in a disposable user directory.
These are directed fixture journeys. They exercise game code with controlled
inputs and interventions, and do not establish unscripted player behavior.

```sh
runner=tests/overmap_ai_seed_campaign.py
run_dir="$(mktemp -d)"
cat > "$run_dir/plan.json" <<'JSON'
[
  {"scenario":"scout-journey-v1","setup_seeds":[0],"game_seeds":[2026127003]},
  {"scenario":"migo-earned-brood-reload-v1","setup_seeds":[0],"game_seeds":[2026127004]},
  {"scenario":"cannibal-finite-return-v1","setup_seeds":[0],"game_seeds":[2026126001]},
  {"scenario":"migo-smoke-return-v1","setup_seeds":[1],"game_seeds":[2026126017]}
]
JSON
python3 "$runner" batch "$run_dir/batch" --binary tests/cata_test \
  --plan "$run_dir/plan.json" --replay-failures
python3 "$runner" status "$run_dir/batch/route-0"
```

Repeat the batch command to resume. Seed lists are paired in order. Setup seeds
choose scenario parameters, while the nonzero game seed goes to Catch. Fixed
fixtures can resolve many setup seeds to one setup. Check `distinct_setups`,
`distinct_game_seeds` and the reached/missed transitions in `progress.json`.
Each route's `campaign.json` is authoritative after an interruption. If a
child still holds the writer lock, allow it to finish before resuming.
For a separate matching source view insert `--source-root /path/to/source`
before each subcommand. Use a fresh directory after changing inputs. The
manifest records executable, script, fixture and runtime data identities.
Those hashes alone cannot establish what source was compiled into a binary.

The four routes check scout watch and physical return, an earned Mi-go brood
cycle with a world reload and physical placement, a finite cannibal return
through settlement and reload, and a Mi-go smoke response across reload and
the simulation boundary. Brood uses direct services and avatar relocation.
A debug error can terminate a test even after it emits milestones. Raw combined
output for a failure stays beside the manifest, with SHA-256, launch number and
the first reported diagnostic when available. `observed_milestones` records
what the child emitted independently of the verdict.

`--replay-failures` runs one representative per distinct signature in each
route. Compare `reproduced` and the underlying logs for both attempts. A single
diagnostic site can have several causes. Replays are separate
from fresh attempts. To manually repeat attempt zero of the first route once,
use a new destination.

```sh
python3 "$runner" replay "$run_dir/batch/route-0" 0 "$run_dir/replay"
python3 "$runner" run "$run_dir/replay"
```

On the Mac curses build used for this check, all four example seeds reached
the listed milestones. Scout setup 0 did not exercise departure during the
watch. A passing route can still leave such optional transitions uncovered.

## Mixed factions

Use an unpacked McWilliams **test fixture** supplied via `world` in a batch
entry or `--world` below. The campaign copies it into scratch for each launch.
Keep the source and output directories disjoint. With the harness fixture
library installed, prepare an unused profile from the repository root.

```sh
profile="campaign-mixed-$(python3 -c 'import uuid; print(uuid.uuid4().hex[:12])')"
python3 tools/openclaw_harness/startup_harness.py install-fixture \
  performance_mixed_hostile_stalker_horde_v0_2026-04-30 \
  --fixture-profile live-debug --profile "$profile"
fixture=".userdata/$profile/save/McWilliams"
```

Check the campaign manifest for `world_sha256`
`280b54e529a0c49ff3a710fa7fa03362bf721eb6d5f42ebf2b4f9ee6e8956c24`.
The paired day control uses one game seed twice. Setup 0 uses two bandits and
two cannibals. Setup 1 adds four inactive residents. The night control uses a four-bandit party.

```sh
python3 "$runner" init "$run_dir/day" --binary tests/cata_test \
  --world "$fixture" --scenario mixed-journey-v1 \
  --setup-seeds 0 1 --game-seeds 2379288997 2379288997
python3 "$runner" run "$run_dir/day"
python3 "$runner" init "$run_dir/night" --binary tests/cata_test \
  --world "$fixture" --scenario mixed-night-v1 \
  --setup-seeds 0 --game-seeds 2379288997
python3 "$runner" run "$run_dir/night"
python3 "$runner" status "$run_dir/night"
```

The day case checks the split, partner movement, contact and native demand.
If the same patrol goes offscreen, the day observation also records
`unload_turn`. Night checks the rally, payment, native service, approach
order and physical departure of both original patrol members. A single
`MIXED_DEPARTURE` marker must precede the night summary. Its `ordered_turn`
must be at or after `first_due`. The later `departure_turn` must equal
`last_complete`. For the example seed, the order was issued at 5255700 and
both members had left the rally by 5255704. A missing or inconsistent
departure leaves the other observations intact and cannot earn a pass.

Preserve the seed and exact fixture digest when comparing runs. For reporter controls, run
`python3 -m unittest discover -s tests -p 'overmap_ai_seed_campaign*_test.py'`.

## Stalker handoff and reversal

Use the preserved McWilliams slot 11 test world from the stalker and horde
control, separate from the mixed-faction fixture. Set `slot11` to that unpacked
world. The source save is an external checkpoint, separate from the packaged
fixture library. On the Mac campaign host use the preserved city-context setup
from `R-SOAK-SETUP-city-context-016`. The original setup relocated the avatar
and spawned the stalker before saving. The subsequent replay walks normally.

```sh
slot11=.userdata/scratch-2b26fd018a0949ba/save/McWilliams
```

The checkpoint's `dimension_data.gsav` SHA-256 is
`25d9cfbd10906c7dddd21d67849204d03540ca9bfcd6cee464752d1e3978cb61`.
Its harness `sha256_tree` is
`e416aac56dbcf6fdef197d54fb0ab4b1d1ca14ac827e773e35fb0f7d283b546e`.
The campaign hashes relative path components in a different sort order.
Expect `world_sha256` in the manifest to be
`dcacc59f19b139cb6efa693609ebeb4a8bbf869acaf8265bc6cdbc35a7a5d854`.

```sh
python3 "$runner" init "$run_dir/stalker" --binary tests/cata_test \
  --world "$slot11" --scenario stalker-handoff-v1 \
  --setup-seeds 0 0 --game-seeds 124 125
python3 "$runner" run "$run_dir/stalker"
python3 "$runner" status "$run_dir/stalker"
```

The test disables safe mode, pauses once and walks north with native movement.
After three abstract services it reverses. It checks the original predator's
local tracker and horde payload against the registry at each sample. Both
transfers must preserve position, health and prey evidence. A nearby zombie
remains locally tracked by process identity during this replay.

Read `serviced` for the first three services. A position change requires the
intent clock to advance that turn. A hold here means the position and intent
clock both stayed unchanged. Idle work with an advancing clock is separate.
The `advanced` marker distinguishes the first local update from actual movement.
The earlier control recorded holds. The newer Mac build reached three abstract
steps and one local step for seed 124. Seed 125 exercised stationary updates.
Use the recorded binary and fixture identities when comparing observations.
A seed that keeps the predator loaded can miss this handoff entirely.

## Reality bubble

Pair each setup seed (`CAOL_BUBBLE_CASE`) with a Catch game seed from 1 to
4294967295. Stationary cases need no map shift. For these four hidden tags,
start at 0 (still), add 1 to walk and 2 for a journey reload.

- `bubble-long-v1` / `[bubble_long]` (0–7) adds 4 for cannibals. The adapted
  scout watch is at `target+(0,-3)` in overmap tiles.
- `bubble-radio-v1` / `[bubble_radio]` (0–7) adds 4 for solo travel.
  Use 4 for stationary solo and 6 for the same control with reload.
- `bubble-interrupt-v1` / `[bubble_interrupt]` (0–7) adds 4 for a casualty.
- `bubble-night-v1` / `[bubble_night]` (0–3) alone requires `--world "$world"`
  pointing to an unpacked McWilliams test fixture in a directory disjoint from the campaign. Neither directory may contain the other.

For `bubble-edge-v1` / `[bubble_edge]` (base 0–6143, valid combinations below), choose side 0–7 in order
E, W, S, N, SE, NE, SW, NW. Add one motion value and any applicable flags.

- Motion is 0 still, 64 parallel, 128 toward first or 192 away first.
- Motion normally uses six steps. Add 2048 for two or 4096 for four, exclusively and only for motion.
  Compare 2176 and 4224 with 128 at game seed 67. Only these three cases
  accept an extra 8192 to select the flat player lane. Compare 4224 at
  y=3461 with 12416 at y=3462. Both use four paid steps, E W E W.
  The north and south runs select open ground before the first step.
- Add 8 for translation, 16 for a waypoint at the party, 32 for inset,
  256 for reload and 512 for cannibals.
- Add 1024 for reported geometry only with side E and no translation.
  Case 1024 places retained actors 4 and 5 at (3227,3421,0) and (3227,3423,0)
  with the avatar at (3157,3449,0). This reconstructs Test00 geometry in
  a disposable fixture without loading the original world. Use 1280 for reload.

With a matching build and fresh destinations, run the stationary examples
and replay solo attempt 0 in a new process. These controls use game seed 67.

```sh
runner=tests/overmap_ai_seed_campaign.py
python3 -B "$runner" init "$run_dir/edge" --binary tests/cata_test \
  --scenario bubble-edge-v1 --setup-seeds 1024 1280 --game-seeds 67 67
python3 -B "$runner" run "$run_dir/edge"
python3 -B "$runner" init "$run_dir/solo" --binary tests/cata_test \
  --scenario bubble-radio-v1 --setup-seeds 4 6 --game-seeds 67 67
python3 -B "$runner" run "$run_dir/solo"
python3 -B "$runner" replay "$run_dir/solo" 0 "$run_dir/solo-repeat"
python3 -B "$runner" run "$run_dir/solo-repeat"
```

For a failure, substitute its campaign and attempt ID from `campaign.json`.
Keep the recorded binary, runner and fixtures unchanged. Compare each launch's
exit and first diagnostic with the first and last `BUBBLE_STEP` records for
before/after context. Step counts alone cannot establish a particular crossing.

The adapter counts only line-start markers with a literal space after
`BUBBLE_STEP` or `BUBBLE_OK`. A second completion prefix, even malformed, invalidates the run.
A pass requires exit 0, at least two counted steps and exactly one counted
completion line matching `BUBBLE_OK <setup_seed>` after the last counted step.
Other output may follow. With exit 0, a failed marker check gives `coverage_miss`.
A positive child exit gives `native_failure` even with valid markers. A signal
(e.g. return code `-15`) leaves the attempt incomplete. Read `last_error` in
`campaign.json` for the exit code and reason before retrying.
