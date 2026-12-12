# Mac playtest factory

Use this for two independent live terminal games, a scout comparison or a development trial. The terminal game, C++ tests and world must belong to a disposable checkout. A fresh game receives a copy of the prepared world, its own PTY, profile, bridge, registry, player ticket and log directory. The working game and personal saves stay outside the trial.

Luna sees the objective, the current game view, recent actions and ordinary choices. The harness owns launch, exact request recovery, routine waits, scripted walking and shutdown. It sends a one-turn Codex request for each player decision. The separate scout observer reads passive samples. An optional `judgment` in a Lite case asks Astra to review player-visible excerpts. A review of a conversation cannot establish a physical meeting.

## Prepare a private build

Start in a clean, disposable Mac **linked Git worktree** containing this harness. Set `run` to an unused private directory outside the checkout. Use CMake, Ninja, Apple Clang, Homebrew ncurses and zstd, and the authenticated Codex executable on PATH. The development trial also needs clang-tidy and a checkout of DE67 Lite containing `factory.py` and `native_factory.py`. Use the CAOL `dev` branch and Lite’s `main` branch. This procedure never requires the Windows release checkout.

```sh
export PATH="$HOME/.codex/packages/app-server-daemon/current/bin:/opt/homebrew/opt/llvm/bin:/opt/homebrew/bin:$PATH"
export TERM=xterm-256color LANG=C LC_CTYPE=en_US.UTF-8 LC_NUMERIC=C PYTHONDONTWRITEBYTECODE=1
h=tools/openclaw_harness
mkdir -m 700 "$run"
cmake -S . -B "$run/build" -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel \
    -DCMAKE_CXX_FLAGS_MINSIZEREL='-O1 -DNDEBUG -g0' -DCMAKE_PREFIX_PATH=/opt/homebrew/opt/ncurses \
    -DCURSES=ON -DTILES=OFF -DSOUND=OFF -DTESTS=ON -DLANGUAGES=OFF \
    -DCATA_CCACHE=OFF -DUSE_PREFIX_DATA_DIR=OFF -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
ninja -C "$run/build" get_version
c++ -std=c++17 -DNDEBUG -DZSTD_STATIC_LINKING_ONLY -DZSTD_DISABLE_ASM \
    -Isrc -isystem src/third-party tools/save/zzip_main.cpp src/third-party/flatbuffers/util.cpp \
    /opt/homebrew/opt/zstd/lib/libzstd.a -o zzip
python3 "$h/factory_build.py" "$run/build" --jobs 4 --timeout 5400 > "$run/receipt"
```

The build receipt pins the game, native test binary, source and data. A loaded game cannot be swapped out under an existing attempt. The startup code also validates the selected profile, world, version and executable. When building in a linked worktree, the builder writes the private generated version header from Git after CMake's version target.

## Run or recover the two-player demonstration

```sh
python3 - "$run" <<'PY'
from pathlib import Path
import json, sys, time
r = Path(sys.argv[1]).resolve()
common = dict(world="live-debug:r050_migo_tower_remote_initial_v1", max_actions=4)
a = dict(common, id="a", mode="stationary", turns=1800, challenge="wait",
         question="Stay here and watch your surroundings.")
b = dict(common, id="b", mode="pause", turns=1, challenge="other",
         question="Pause for one turn on this square.")
spec = dict(root=str(r/"pair"), run_id="pair", deadline=time.time()+1800,
            slots=2, receipt=(r/"receipt").read_text().strip(), cases=[a,b])
with (r/"pair.json").open("x") as f:
    json.dump(spec, f)
PY
python3 "$h/factory_play.py" run "$run/pair.json"
python3 "$h/factory_play.py" status "$run/pair"
```

Reuse the same JSON and `run` command after a client interruption. The persisted identity, deadline and pending request survive a restart. A missing reply triggers collection by ID. A missing final frame can trigger one observation. Unknown delivery stays unresolved. Never replay a command to make a pending request disappear. `close "$run/pair/a"` requests a scoped shutdown using the same controller. A closed attempt stays closed.

Look for `handoff: true` in `report.json`. This requires native wait progress before takeover, rejection of the old ticket, a real turn in B, further progress in A after B returns, and the original A result followed by a new replacement action. The PID, run ID and profile must remain stable and distinct. The extra replacement turn is separate from the stationary interval. An incomplete demonstration has no credit.

For other assignments omit both challenge roles. Each case needs its own ID, world, question and mode. Use `pause`, `stationary` with a positive turn count, `return` for a trip away and back, or `explore` for ordinary play. A `visit_and_return` coordinate on an exploration case requires an observed visit and return. Free-form exploration without a measured completion condition stays inconclusive. A decision to flee ends the stationary watch even if movement is blocked. The next frame determines displacement.

## Set up the player

Every ordinary scratch case starts with Debug Life Support (`DEBUG_LS`) and Debug Invincibility (`DEBUG_NODMG`). The game turns off safe mode and automatic reactivation in that process. The default routine wait uses `policy: "ignore"` to continue through danger and interruptions. Exploration, explicit interruption exercises, handoff demonstrations and `as_saved` use `stop` unless specified otherwise. Use `safe` to delegate only classified non-dangerous interruptions. A prompt the game actually opens still belongs to the player.

Case fields are optional. Pick only the extra effects appropriate to the question.

| Field | Effect |
| --- | --- |
| `preset` | `observer` gives the standard pair. `long_watch` adds temperature immunity and is selected automatically for stationary watches of at least 3,600 turns. `travel` adds stamina, `night_survey` adds night vision and `craft_setup` increases crafting speed and prevents crafting failures. |
| `as_saved` as the preset | Adds no mutations and preserves the existing safe mode unless overridden. Use this for ordinary survival, perception or stamina tests. It does not strip traits already saved. |
| `mutations` | List extra IDs from [debug.json](../../data/json/mutations/debug.json). The game must confirm each trait is active. |
| `safe_mode` | Choose `off`, `on` or `preserve` independently of the wait policy. |
| `damage_after` | Number of protected turns before a stationary damage observation. Zero releases protection before the first action. |
| `distractions` | List exact visible bystanders for native debug removal before the first input. A monster needs `kind`, `name` and `pos`. An NPC also needs its numeric `id`. Use the exact display name and absolute map square. Supply additional protected NPC IDs in `protected_npcs`. |

The harness keeps the initial player position, turn, run ID, active traits, safe mode and intervention receipts in `player-setup.json`. The native NPC and monster handlers differ. Missing, ambiguous and protected targets fail setup. The general helper excludes hostile camp and outing members. A player-camp NPC may be an explicitly selected bystander. Add player-camp participants in the experiment to the protected IDs. The R067 reconstruction below has a separate fixture-specific removal for two out-of-sight bystanders. Debug effects may change perception, resources or encounters. No setup action earns gameplay credit.

For example, set `"mode": "stationary", "turns": 15, "damage_after": 2` in a case. During the first two turns the avatar has both protections. At the next turn boundary the game removes only invincibility, checks damage immunity is gone and records current HP by body part. Every later turn must still match the same game, position and released traits. A drop below that baseline is required. No HP change, incomplete sampling, displacement or death before completion cannot pass. This measures a loss of HP, without attributing it to a particular attacker. Keep invincibility on throughout a normal watch.

## Exercise open play and interruptions

The exercise uses a digest-checked R050 room and reproduces the R019 monster placement procedure on a separate copy. It requires a real interruption and a step that costs time and increases distance from the nearest visible threat if one is present. Set `interrupt_response` to `stop` for a stationary cancellation instead. Both require the `stop` wait policy. The other player can choose the route to a square beside the brazier and back.

```sh
python3 "$h/factory_exercises.py" "$run/exercise" --receipt "$(cat "$run/receipt")" \
    --deadline "$(( $(date +%s) + 1800 ))"
python3 "$h/factory_play.py" run "$run/exercise/campaign.json"
```

Read each case's outcome and evidence in `report.json`. A clean process exit confirms the games closed, including runs where the objective failed.

## Reproduce the eastern lookout

Current `dev` includes the outbound arrival and save corrections. Both scouts should reach the lookout, and a successful comparison needs no repair. To exercise discovery on the historical failure, use an isolated linked worktree at CAOL commit `f441a61da7788f9eb0356649b8880ed8c14b8d70` with its own matching build. Keep the affected code separate from current development.

```sh
testbin="$run/build/tests/cata_test"
python3 "$h/factory_scout.py" prepare "$run/start" --binary "$testbin" \
    --debug-bystanders > "$run/prepared.json"
mv "$run/prepared.json" "$run/start/result.json"
python3 "$h/factory_scout.py" calibrate "$run/still" --binary "$testbin" \
    --debug-bystanders --mode stationary
python3 "$h/factory_scout.py" calibrate "$run/walk" --binary "$testbin" \
    --debug-bystanders --mode walk
python3 "$h/factory_scout.py" compare "$run/still/stationary.jsonl" "$run/walk/walk.jsonl"
```

The setup reconstructs the eastern edge from the retained R067 fixture with actors 4 and 5 at turn 5,274,213. The reported original save had actors 7 and 8 at 5,329,201. RNG 67 alone cannot create that save. Both scouts, job, map origin, player and starting positions are checked. The optional debug step removes only the two verified unrelated bystanders before export, records the action and confirms a separate reload. The native debug path can leave corpses and dropped items. Omitting that flag preserves bystanders, which can interrupt the player. A genuine death or missing trace cannot pass the test.

The player stays at (3157,3449,0) for 600 turns. The other game uses west, west, east, east and waits out the remainder. These independent world copies are separate even if queued behind one slot. Use `move-after` for a delayed diagnostic approach, `reload` at the start, or `reload-arrival` after arrival. A later approach cannot rewrite the original result. Live playable traces start NPC processing on the input turn. The native seam increments the clock before processing. A complete watch needs every frame under the correct convention.

The observer tracks the retained pair, outing owner, active status, phase, positions, destination, waypoint, attempted transfers and interruptions. Its arrival check covers the outbound leg only. It cannot certify a return home, all NPCs in unloaded maps or every other mission.

## Run the development trial

Set `lite` to the absolute Lite checkout. Use a fresh private build and an idle, clean linked worktree for each active job. Lite overlays proposed source and regression tests in that disposable worktree. Only the proposed diff is for review. Nothing is published or applied to other branches.

```sh
python3 "$h/factory_trial.py" "$run/job" "$lite" "$run/build" \
    "$run/start/Factory Eastern Lookout" --seconds 7200
python3 "$lite/factory.py" run "$run/job"
python3 "$lite/factory.py" status "$run/job"
```

Run the same job again to resume. After a revision change, bind a new job with `--existing-budget "$run/job/budget"` to retain the original absolute deadline and retry allowance. The controller reserves 75 seconds for shutdown under Lite. Do not edit dependencies mid-run. See Lite's README for staged discovery, investigation, explicit approval for unrelated repairs and the native sample schema.

The investigator receives the goal, starting geometry, original sources and measured physical samples. The later corrections, calibration implementation and known failure description stay outside its input. The test author can edit the assigned test file only. The runner must see an original failure, a working control and an independent repeat. It freezes the resulting comparison before allowing a production edit. Compiler errors, unrelated assertions and missing samples are diagnostic information. An unresolved comparison stops production work.

After a candidate passes native checks, Lite runs fresh games with the same objectives, checks the original again with only gameplay edits removed and keeps a combined patch for review. Check actual stage verdicts, including model review, clang-tidy coverage and the separate native and gameplay records. In a failed trial, `factory-state.json` and the individual stage results show what ran. Completed Lite turns and Luna game costs are separate. Interrupted model calls may lack usage data.

## Focused checks

```sh
(cd "$h" && python3 -B -m unittest -q factory_session_test factory_history_test factory_terminal_test \
    factory_play_test factory_player_test factory_exercises_test factory_scout_test factory_objectives_test)
(cd "$lite" && python3 -B -m unittest discover -q)
```
