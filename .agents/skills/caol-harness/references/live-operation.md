# Operate an existing live session

For a newly launched or interrupted game, use `play --wait-seconds 10 ready --map`
with `CAOL_PLAY_SESSION` set, or pass `--session DIR` before `ready`. This collects an
outstanding request or shows the retained unconsumed owner. It observes a fresh
session or declared reentry once. A pending result keeps its original ID, so use
`play collect` to wait longer. If client state was lost, follow the exact
`play resume --request-id ID` recovery hint. Use `play look` for a fresh observation.
Only the owning player may act on the displayed controls. A second read-only look may
show exactly the same World frame in a turn-based game. If the process, generation,
frame and turn match and the scene fits the task, choose one advertised action and
check its result. Conflicting frame identities need investigation.

For short commands, put `tools/openclaw_harness` on PATH and set `CAOL_PLAY_SESSION`
to the registry-launched session directory. `play` invokes the existing player CLI:
`play look`, `play wait 5m`, `play collect`, `play stop`, `play yes`, `play no`, `play quit`.
`play look` is a read-only observation. When the current World advertises them,
`play act world.look` opens the native look cursor and `play act world.examine` opens
the native adjacent Examine chooser; read the resulting menu and copy its current target.
Short wait defaults to `ignore`, which can continue through damage. Write the mode explicitly:
`play wait 5m safe` handles recognized harmless prompts and stops on danger/damage;
`play wait 5m stop` stops for inspection; `play wait 5m ignore` deliberately allows combat to
unfold, including death. Choose by the test goal; see [Wait and observe](../GAME-MANUAL.md#wait-and-observe). Ordinary replies and `playtest.txt` are plain
text. `look` observes the game; `collect` retrieves a pending result. Once collected, another
`collect` repeats that recorded result. Use `look` to check a running activity's current progress.
Keep the game's safe mode off during live playtests. On entering World, inspect its displayed
safe-mode state and advertised controls. If safe mode is on, use `play act world.toggle_safemode`
and verify the resulting game state says it is off. After reload or a blocked movement action,
check again. The action is a toggle, so do not issue it when safe mode is already off.
No special launch mode
or alternate transport is required. Existing long arguments remain accepted.

World controls print on the first observation and when available actions or permissions change.
Repeated `look` keeps current game facts and says `Controls unchanged`; `play controls` prints
the complete retained World controls without advancing time. A replacement game shows them again.

A menu-opening action already returns the new menu and its controls. Read that reply before
choosing the next action; a separate `look` is needed after stale/rejected input, not routinely
after every successful action. Grouped controls show a shared command template and each target's
available actions. Use the printed action names literally: for example Zone Manager closes with
`play act zone.close`, while the look cursor closes with `play act cursor.cancel`. Neither is a
World owner, so return through its advertised controls before issuing another World action.

Successful action replies are already observations. Use them to choose the next action; do not
append `look` as a routine verification step. Use `look` when fresh surroundings answer a specific
question or after rejected input. "Allowed actions unchanged" refers to the preceding control list.
Verbose item/NPC details show omitted character counts and an
existing `play inspect ...` command for the full text; retrieval does not advance the game.

Native gameplay here means dispatch through the game's own semantic owners. Run the player CLI
in the game worktree, locally or over SSH; it does not require a desktop-control connection.
For a registry-launched file-backed session, use the persistent player client:

Ordinary play replies show game changes, input choices, outcomes and actual performance alarms.
Receipts and routine telemetry stay in the session. Capture ordinary transcripts from the default
plain output; `--diagnostics` deliberately replaces it with transport JSON and is only useful when
investigating transport or telemetry. It works before or after the subcommand. Use `play inspect`
for one retained field, `play evidence --select FIELD` for selected actor/event facts, and
`request-result --request-id ID` for an earlier full request. An ordinary save/quit reply
already shows the current native prompt; completed wait metadata stays in diagnostics/history.
Activity pause remains bound to the same running activity across input polls; a replacement activity or prompt
requires its own current input choice.

```sh
python3 tools/openclaw_harness/play_cli.py --session SESSION look
python3 tools/openclaw_harness/play_cli.py --session SESSION act ACTION [--target STABLE_ID]
python3 tools/openclaw_harness/play_cli.py --session SESSION wait --target-delta-game-minutes 5 --duration-action wait.5m --bound-maximum 5 --bound-basis scheduler_boundary --bound-source "chosen observation window"
python3 tools/openclaw_harness/play_cli.py --session SESSION move --east 1 --south 0 --bound-maximum 1 --bound-basis path_progress --bound-source "one chosen map square"
python3 tools/openclaw_harness/play_cli.py --session SESSION controls
python3 tools/openclaw_harness/play_cli.py --session SESSION messages --contains TEXT
python3 tools/openclaw_harness/play_cli.py --session SESSION --wait-seconds REMAINING_SECONDS call --request REQUEST.json
python3 tools/openclaw_harness/play_cli.py --session SESSION --wait-seconds REMAINING_SECONDS collect
python3 tools/openclaw_harness/play_cli.py --session SESSION resume --request-id REQUEST_ID
python3 tools/openclaw_harness/play_cli.py --session SESSION cancel --reason "stop this pending request"
python3 tools/openclaw_harness/play_cli.py --session SESSION inspect SELECTOR
```

`controls` is read-only, even while a request is pending. It provides copyable wait/movement
requests, native recipe semantics, danger choices, and session permissions after `look`/`collect`.
An ordinary interruption stops only the macro: inspect its terminal observation and partial
progress, then choose the next native action. All action and observation failures leave the game
running. Ownership or receipt failures revoke stale input grants: `look` again before choosing an
action. A failed command does not authorize quitting, cleanup, replay, or a replacement game.

If an activity has visibly finished but collecting its request and one fresh `look` still return
its old owner, inspect the exact owned window and native input state. R051 recovered while the
same process was waiting in ordinary World input: Luna opened the native main menu with
exact-PID Peekaboo Escape, observed it, canceled with Escape, then obtained fresh World through
`look`. Use that bounded recovery only after verifying World/no modal and PID/birth; never send
an action against the stale activity frame or replay the wait. Reobserve each step and retain the
actual result. The original R051 raw recovery records were consumed; this is a bounded historical
recovery example, not evidence that the same condition exists now.

Use the current native save/quit route for ordinary closure. Harness `quit` / `run.quit` or
bridge cleanup can terminate the process and require authority for that disposal; choosing not to
make a gameplay claim does not authorize loss of unsaved state. A client disconnect leaves the
game running. Terminal `journal` and reporting `finish` require native exit first; they are not live evidence commands. See [witness and finish](witness-and-finish.md).

## Save and reload continuation

When the scenario declares a save/reload continuation, first complete the native exit:
`play act world.save_quit`, confirm the save, then use the main menu's advertised
`play act main_menu.quit` and confirm if prompted. Saving to the main menu leaves the game
process alive; `finish` requires both the native save completion and process exit to enable
reentry. Record the completed segment and submit its witness with `finish` only after that exit.
`collect` reports `reentered`, then `look` exposes the restored world's new owner. The bridge handles
the declared process replacement without reinstalling the fixture. `quit` ends the entire scenario
and skips that continuation. Saving alone does not establish new-process persistence.

For a fresh detached selection continuing a task-local saved world, a fixture-based
`next_action` still describes a fresh fixture launch. Add `--profile PROFILE`,
`--post-relaunch-continuation`, and `--saved-world-snapshot ABSOLUTE_WORLD_PATH` to the
selected launch. A profile override alone does not select continuation and can replace an
existing world when the scenario allows replacement. Before launch, verify the intended
snapshot and profile world hashes and that the continuation setup disables fixture installation;
retain the returned selection and process bindings. A scenario that already declares its own
saved-world snapshot can supply those continuation defaults.

## Save a checkpoint

From World, use `play act world.quicksave` alone. Collect a pending request before another
input, then compare the native confirmed saved turn with the state needed for this observation.
A timeout is not proof of save failure; inspect the resulting native checkpoint before retrying.

`not_needed` means no write occurred. An unchanged already-saved state needs no extra action.
If game time advanced but the confirmed save is older, the checkpoint is stale: preserve the
current session and report the persistence gap. Use current native evidence where sufficient;
if the question requires fresh disk state, arrange the existing save repair/recovery route.
Do not move, toggle equipment or otherwise alter the experiment merely to increment the save
counter, and do not copy such a workaround into a replay protocol. The phrase “no counted
action” explains the current save gate; it is not an instruction to perform one.

## Macros, pending requests and current controls

Use `wait` and `move` for ordinary player-chosen bounded operations: they take the target/offset,
native duration, bound provenance and interruption policy directly, so no temporary JSON file is
needed. The wait route uses the current advertised native wait/menu owners and never treats Pause
as a duration. For an already-defined specialized `game.*` macro, `call --request REQUEST.json`
remains available and preserves its exact request; the cockpit checks it against the session and
supplies no recipe defaults.
Give the command the finite task-time budget that remains. Submission and bounded collection then
occur in one tool execution, waking on the response, cooperative cancellation, owner/bridge death,
or the deadline. Continue from its terminal observation, or use `look` only when that observation
does not retain usable authority. Before handing the session to a player for a bounded segment, the input owner observes the current World and runs `play controls --require game.move_relative --require game.wait` for the operations that segment needs. A missing permission blocks that segment at setup. Use individual actions when their intermediate inputs are the proof.

Keep collection inside one tool call. Choose the client and outer wait budgets for the remaining task time. This example collects one outstanding request for up to 60 seconds.

```javascript
// @exec: {"yield_time_ms": 75000}
let r = await tools.exec_command({
  cmd: "python3 tools/openclaw_harness/play_cli.py --session SESSION --wait-seconds 60 collect",
  yield_time_ms: 30000
});
let output = r.output;
while (r.session_id && r.exit_code == null) {
  r = await tools.write_stdin({session_id: r.session_id, chars: "", yield_time_ms: 30000});
  output += r.output;
}
text({exit_code: r.exit_code, output});
```

Only after the original command has exited may a still-pending request be collected again.
Inspect the same request and never resubmit the action or advance game time to recover a client.

When a successful action response contains a complete current World/menu surface, the client
retains that result frame and the next legitimate `act` reuses its observation ID directly; no
redundant `look` is needed. Reuse is bound to the response receipt, binding and current session
generation and requires a native surface owner with advertised actions. A prompt transition,
rejected response without a successor, missing surface facts, stale generation, reentry, process
exit, cancellation, or invalid authority clears the reusable frame: follow the returned
`look`/`collect`/journal recovery route. Controls and static examples never grant live authority,
and movement must not be blindly batched.

The client owns request IDs, binding, pending responses and the last displayed frame. A pending
action needs `collect`, never resubmission. The client selects its recorded pending request; no
request-ID lookup is needed. An optional `--request-id` checks an already known identity.
`collect` is idempotent for the latest collected
request. `resume --request-id` rebuilds only a genuinely outstanding request from its recorded
envelope without sending another action. An older recorded response stays read-only: use
`request-result --request-id` or `inspect --request-id`, never collect/resume it as if it were
new authority. Use `cancel` to stop
a pending request cooperatively; it remains available while another CLI is waiting. Then collect
the original request and look again. Cancellation leaves the game running. Input already emitted can have an unknown outcome, and a native receipt already written remains evidence. Choose from the current surface's actions; supply
`--target` only when that action advertises a stable ID. A rejected stale owner needs a fresh
`look` before deciding what to do. Nested menus are game state, not necessarily failures.

`controls`, `inspect`, `messages`, evidence and performance are read-only. They remain available
while `collect` waits and read the last retained displayed frame or exact receipt; they neither
refresh native input nor make a stale frame actionable.

For retained surface facts use one envelope-independent path:
`play inspect surface.facts --select balance,player_offer_value --request-id REQUEST`.
Ordinary slices and `--view items|actors` accept the same `surface` path. The reader resolves
only the selected authenticated response's sole surface (including terminal observations),
returns `resolved_selector` with its original path, and reports absent/ambiguous surfaces.
Explicit `result.surface...` and `observation.surface...` paths remain exact for full raw retrieval.
Pin a request for reproducible evidence; an old retained frame grants no input authority.
Item action labels are not serialized inventory rows: zero item-view rows does not prove an
empty local pool, and unpublished item owner/location/native price or aggregates stay unavailable.

When handing a session to another worker, use its recorded lifecycle state rather than a generic
`look`: `awaiting_response` or a client-side pending request requires
`collect` in that same session; a retained latest completed result can be replayed
with that same read-only collection; `ready` with neither requires `look`; and
`safe_to_cleanup`, `process_dead`, bridge failure, terminalization failure or reentry failure must
be reported as ended/failed rather than prodded. These are state-dependent continuations, not
interchangeable recovery suggestions.

Ordinary replies show the current menu's facts and advertised controls in plain text. World
actions show changes and messages; `play look` shows the grouped World overview and command menu.
Within the same menu, action replies list changed controls; the other controls remain as previously
shown. If controls disappear, the reply replaces the list with the allowed actions now.
`play look` prints the complete current menu. Shared item actions apply to
every listed target; a row marked `also` adds actions for that target only.
Native filtering still controls large selection lists: when filtering is required, use the
advertised filter command before choosing a target. `--diagnostics` and `inspect` retain access
to the underlying evidence. All ordinary `play` commands, including journal, inspection and
finish, use plain text; use `--diagnostics` explicitly when a program needs JSON.
The journal lists citations and offers exact detail commands rather than printing its history.
New reports reference the existing SQLite archive instead of duplicating complete streams in
JSON sidecars. Read them through `cockpit_report_reference.load_report` when full records are needed.

For evidence questions, select the needed fields with `play evidence --event EVENT --select
event,actor_name,payload.FIELD`. `--select` can be repeated. `--limit` limits records, not the size
of each record; avoid retrieving whole observations when one value answers the question.
Omitted text includes its character count and a retrieval command. New retained snapshots are
compressed; use the printed retrieval command, which also reads older snapshots.

## Trade baskets with current native rows

Trade shows the actual payer and trader, OUR SIDE or TRADER SIDE, the requested demand,
native debt/credit, max credit and both offers. The compact table shows eight filtered groups:
current native letter, group UID, selected/available quantity and unit, displayed Unit price,
selected value and actual location/owner. A dash means no currently mapped native letter; use the current
UID instead. Collapsed contents have unavailable native page/letter rather than invented keys. Unit price is the representative item's displayed cell; selected value uses the
actual selected locations/quantities. Mixed groups expose their individual locations in raw facts.
These are native Trade values, not raw item prices or a promised whole-pool funding total.

Use `play act trade.switch_pane` for OUR SIDE, then `play act inventory.filter --param text=QUERY`
for the native filter. `play inspect --view trade --offset 8 --limit 8` pages the current retained
rows; `--contains TEXT` filters those retained rows without changing the native filter. Read exact
facts with `play inspect surface.facts.trade_rows --diagnostics`; inspect an individual row/location
through that same surface-relative path and its indices. Every page retains request, response SHA
and resolved original path. A page from an older request is evidence, not current selection authority.

`play trade abc` toggles those **currently advertised** letters in one authenticated native batch.
It validates every letter, duplicate and pane/actor identity before selecting anything. It performs
native group toggles only: no Pay, commit or confirmation. A pending result requires `play collect`,
never replay. A prompt, different owner, stale frame or unknown outcome requires observing that
boundary before another batch. For an unlettered row use `play act inventory.toggle --target UID`.
Use current `inventory.increase_quantity`/`inventory.decrease_quantity` controls for partial groups.
`trade.auto_balance` is native F1 for the highlighted group only, not whole-pool selection.
Nested Contents **Close contents** returns to Trade; it does not commit the basket. Review the
native debt/credit and offers, then explicitly `inventory.commit` and the advertised confirmation,
or `inventory.cancel` to leave without transfer. Do not infer transfer from selection or an accepted
receipt; use the native successor/result and physical goods evidence.

A new actual simulation alarm during a long pending `collect` returns immediately with the
same pending request. Inspect `play performance`, then collect that request again; no replay,
cancellation or new frame is created. Existing waiting alarms use a100-turn mean above100ms,
not each individual turn. General non-wait alarms require the explicit session turn config;
missing config is measured_unassessed, missing bound owner/trace is unavailable.

To assess a run with explicit scenario expectations, use `play --session SESSION
performance-configure --config FILE`. The JSON must contain schema
`caol-performance-turn-config-v1`, nonempty `provenance`, positive
`spike_seconds`, `slow_turn_seconds`, `incomplete_turn_seconds` and
`stalled_observation_seconds`, integer `window_turns` (1–256) and
`sustained_turns` (1–window), `tail_percentile` in (0,1], and boolean
`expected_progress`. The command checks the current bound owner, refuses to
overwrite an existing configuration, and sends no game input. Native monitoring
rechecks the file at most every 30 seconds; check `play performance` for actual
native acceptance before interpreting alarms. A threshold is an observation
trigger, not an automatic gameplay failure. Existing waiting alarms remain
independent. Configuration does not add new per-stage instrumentation.

Shakedown Trade marks `payment_destination=bandit_home_stash`; generic Trade marks `trader`.
Successful shakedown goods go to actual persistent items in the bound home OMT, independently
of physical party return. Failed storage retains the offer for native correction/cancel and
changes no goods. Selection/confirmation is not saved stash proof; use the
[compatible resident-payment segment](bandit-journeys.md#ready-report-resident-payment--home-stash).

## Process exit and cleanup

Saving and returning to the main menu differs from quitting the application. An actionless
`process_exited` observation reports the bound process outcome, not save durability or feature
success. After `finish`, `collect` reports actual cleanup separately.

Observe current native state, choose actions, and preserve receipts and contradictions. A first
divergence is a diagnostic anchor, not an automatic stop: inspect it, repair, improvise, rerun, or
finish according to the outcome. Stop only when the claim is settled or continuation requires a
real external decision, unavailable capability, irreversible user-data risk, binding change, or
materially different owner outcome.
