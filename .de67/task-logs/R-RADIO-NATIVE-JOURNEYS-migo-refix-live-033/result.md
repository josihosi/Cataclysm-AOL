# Mi-go refix live 033 — result

## Native sequence

The scored native run used the retained 032 bunker source tree (`439a467c878d91f66e2b8a1fbefe1a7ee7f9e97fc9754535bb63385341119726`) and pinned executable `cataclysm-radio-footer-029-final` (`04f8d48b4be88b4b5bab243e113cb6ec211c53f8b8840a67796ce731eeb8d5fd`). One setup send/service at A created generation 1 for the original three responders. A send and ordinary service at reachable B `(153,138,0)` retargeted the same generation and IDs. At C `(160,135,0)`, the current preview did not establish terrain, floor, support or hazard safety, so no teleport or send was attempted.

The B state was natively quicksaved at turn 5217891. The game used `world.save_quit`, the advertised menu quit and confirmation; PID 92435 exited with code 0. The first bridge recorded only this one game-process generation and finalized `safe_to_cleanup`, without a replacement process. Its pre-reentry raw operation snapshot was not retained.

## Separate fresh-process continuation

A new selected continuation reused profile `radio-migo-refix-live-033` and its saved `TestSetup00` world (prelaunch tree SHA-256 `616d6f317984505aa2c1683af90b21411067f886213b42ae10d7e170f398f2a5`). The pinned build receipt matched. A distinct process, PID 79921 born `posix-lstart:Fri Dec 4 02:43:49 2026`, produced an initial native World at turn 5217891 with avatar `Test00` at `(3672,3324,0)`—the saved B position. No gameplay time or responder movement was added.

After ordinary save and exit (code 0), settled `world inspect --site mi-go --json` and the saved `migo_towers` state show tower `mi-go-tower:(176,143,0)`, operation generation 1 unresolved, signal and operation source `(153,138,0)`, sample `radio:5217890:1`, and the same three operation members:

- `DCHYGKQkDVgqIVuVmqKmXJixgNCEngws`
- `JOdhbqXGGzFrdkbdTJwVgbxWELSkvoQt`
- `HzRmWUCUnNgZeRVdpKVMZDYohmffQsyz`

None is settled or returned. The post-reload saved operation has `sweep.source=(153,138,0)`, `sweep.generation=1`, `activity.last_world_turn=5217891`, and `overdue_after_active=89472`. Exact pre/post equality for sweep/order and overdue fields cannot be claimed because the first bridge did not retain a raw pre-reentry operation snapshot. The final writable save tree is `3697d64f24793b335184a2832870507ce6a707c11ea7ec381481e0623bf30ffa`.

The second session finished `inconclusive` with `safe_to_cleanup`; OS checks found no remaining game, bridge, startup wrapper or semantic broker among its owned PIDs. Both bandit prompts remained untouched. C was not attempted in that session because its first preview was unknown.

## Retained run evidence

- Initial A/B run: session `selected-01af09bbe818425890cbc6285cb3d927`; report `7a235d37b131a54c800dc976f779dde178ed7c37561ae2c8f11a12a51e650185`.
- Fresh-process continuation: session `selected-bedf2dac7afa4fecb6c73edce993a7cb`; report `34502ce5c5b260bb8cd620d5847a98cddb723560544d943c4aa114309b7c7079`.
- Current saved world: `.userdata/radio-migo-refix-live-033/save/TestSetup00`.

## C-only continuation (positive)

The continuation started from the exact B save tree `3697d64f24793b335184a2832870507ce6a707c11ea7ec381481e0623bf30ffa` in separate profile `.userdata/radio-migo-refix-live-033-c`, using executable `cataclysm-radio-footer-029-final` (`04f8d48b4be88b4b5bab243e113cb6ec211c53f8b8840a67796ce731eeb8d5fd`). Run `bf5e63934f3119fc6feb5b0042a1ba19b9a73d81a11761e77de55c1d3e50b4ef`, session `selected-fdc8e27fcdc3402398aebbf922f5e5ed`, binding `0355bd69cf0da760129bdd6c52bdeba1303d1b57dc75d67a4e8741de99f4a423`; game PID 3910, born `Fri Dec 4 02:57:16 2026`.

At turn 5217891 the World refreshed at B `(153,138,0)`, avatar square `(3672,3324,0)`. A fresh preview from B to `(158,138,0)` was unknown and was not used. Instead, fresh preview/matched avatar-only hops followed generated grass at `(154,138)`, `(155,138)`, `(156,138)`, `(157,138)`, then `(158,138)`; each reported `t_grass` and a present floor. From `(158,138)`, a fresh C preview `(160,135,0)` reported generated `t_concrete`, `f_null`, and a present floor. Teleport landed at `(3840,3240,0)`, the exact C OMT. The actual local view showed concrete, the adjacent solar unit and two neutral TALON UGVs; HP remained 86/86.

The handheld dial showed channel 30 Voice selected/tuned. Exactly one native draft, `Signal check from C.`, was sent. The chat then received `Who's there?`; it was closed without a second send. Exactly one ordinary `world.pause` advanced to turn 5217892 at C. Paired saved `migo_towers` state for `mi-go-tower:(176,143,0)`:

- B: signal and operation source `(153,138,0)`, sample `radio:5217890:1`; generation 1 unresolved; same three members below, all `returned=false`, `settled=false`; `overdue_after_active=89472`; sweep source `(153,138,0)`, generation 1, active elapsed 0.
- C: signal source `(160,135,0)`, sample `radio:5217891:1`; operation still sourced at B, sample `radio:5217890:1`; generation 1 unresolved and same three members, all still unreturned/unsettled; `overdue_after_active=89472`; sweep source `(153,138,0)`, generation 1, active elapsed 1 after the one service. Last service advanced from turn 5217891 to 5217892.
- Member IDs: `DCHYGKQkDVgqIVuVmqKmXJixgNCEngws`, `JOdhbqXGGzFrdkbdTJwVgbxWELSkvoQt`, `HzRmWUCUnNgZeRVdpKVMZDYohmffQsyz`.

Native quicksave recorded turn 5217892. `world.save_quit`, main-menu quit and confirmation exited PID 3910 with code 0; OS reconciliation found no game, bridge or launcher among the owned PIDs. Harness finish verdict was positive and cleanup completed. The retained C save tree is `c9f167a23ea79a3b886a87d46c12f1e82a61ce4119272dd7305c2140c91c3955`. Final report: `.userdata/radio-migo-refix-live-033-c/harness_runs/20261204_025714_2bebe027f55b48ad9893212820d37d6c/migo_refix_C_only_033.cockpit.live.final.json`.

## C-only fresh-process reload (positive, focused)

The exact C checkpoint above was loaded into the disposable `radio-migo-refix-live-033-c-reload` profile with the pinned `cataclysm-radio-footer-029-final` build (SHA-256 `04f8d48b4be88b4b5bab243e113cb6ec211c53f8b8840a67796ce731eeb8d5fd`). Run `39334394e1d810945915f13684091c233a142790b4c7f661ba2efb9634c0c4e5`, session `selected-23c3062225724461b0dfbe19750650da`, binding `6766ddd58bd2f2bb699a1631eddab1172e76cd586e2bef58221c03ce84f79858`; game PID 97075, born `Fri Dec 4 03:29:03 2026`.

The native World frame remained at turn 5217892 and player square `(3840,3240,0)` / C `(160,135,0)`. Native `world.save_quit` completed successfully at that same turn, followed by ordinary menu quit and process exit code 0. The source C tree remained hash-identical. Saved `migo_towers` state retained the C signal `radio:5217891:1`, unresolved generation 1 operation from B `(153,138,0)` / `radio:5217890:1`, all three original member IDs and `returned=false` / `settled=false`, `overdue_after_active=89472`, and the B sweep source/generation/cursor and active elapsed. The saved source, member IDs, raw fields, and differences are recorded in `reload-C-after.json`.

The operation members’ `last_position` values differed from the C source, but the source `migo_populations.current_position` values already matched the reloaded positions. This supports normal service reconciliation of a stale operation snapshot, not extra actor movement on reload. `game::do_turn` runs the initial `new_game` pipeline without incrementing the calendar, then calls `migo_tower::service_operations` before horde movement and `migo_population::service_loaded`; the service refreshes `last_position` from each body. The closed save still exposes no per-NPC order records. Repeated read-only looks were labeled stale or unchanged at observation generation 0, so no fresh-render claim is made. The run is positive for the recorded signal/operation persistence claim, with these movement/order limits. Save/exit and `run.finish` completed; owned game, broker and launcher PIDs were absent. Both bandit prompts remained untouched. Final report: `.userdata/radio-migo-refix-live-033-c-reload/harness_runs/20261204_032902_0424c4aa49cf40f6b0b225d060bb5aaf/migo_refix_post_C_reload_033.cockpit.live.final.json` (SHA-256 `04e49db8995f36de72242ca1362e5d5bd1ec6d3710fd8a52be7ea4726c4fac63`); the bound archive is `.userdata/openclaw_harness/bridge-sessions/selected-23c3062225724461b0dfbe19750650da/cockpit-evidence.sqlite`.
