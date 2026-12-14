# Current work ledger

## First new assignment — camp bulletin board

Josef requests the [camp board](camp-board/FS.md) first on Mac dev. Use the [approved interactive sketch](camp-board/Camp-board-revised.html) and the [board brief](camp-board/WEC.md). Keep the board separate from radio and campaign work. Preserve prior claims and evidence. Follow the playable order 00–14, starting with the baseline. Retain all 32 action kinds and check variants and consequences. At each checkpoint report what changed, how Josef can try it and what remains unproved. Use Luna for live C-AOL game input.

Phase 2 context audit. Host and project instructions reached the phase owner and fresh probe coordinator. Nonce-only workers did not report instruction receipt. No reviewer ran. Existing project guidance, packed policy, test guidance and mutation queue retain their scopes. No board gameplay or playtest credit.

- [ ] R-CAMP-BOARD-00 — Establish an observable comparison for every original action and independent entry.
  - DFS slices: `R-CAMP-BOARD-00-S001`
  - [Board section 0](camp-board/FS.md#0-establish-the-baseline) · `.de67/camp-board/FS.md` · Establish the baseline.
  - Assignment R-CAMP-BOARD-00-two-camp-fixture-001: Sol prepares a reusable Mac starting save for board testing from the read-only Windows Closed parent. Build two distinct reachable player camps with real boards, assigned contacts and distinguishable stock. Include an expanded or competing-provider case and useful job state where feasible. Bind exact parent, product schema, resulting save and entry locations, and provide concise reset and replay directions. Keep edits in a separate task-owned setup root. Hand native validation to Luna. This is setup evidence for Section 0.
  - Two-camp fixture preparation complete. An independent rebuild matched the save hash, the scratch-launch dry run passed, and 30 harness tests passed. The save and replay notes are under `.userdata/openclaw_harness/R-CAMP-BOARD-00-two-camp-fixture-001/`. Setup receipt `1c584a78d0cabf570c89381b3ab6e035232907ebbffb6f0100e83f315990549a`. Luna is checking both boards in-game on a disposable copy.
  - Two-camp native check. Each physical board and its assigned contact opened the intended selector from separate starts. Travel into Field Camp exposed a map serialization error in the original fixture. A corrected Field Camp start loaded, but the seeded stock, expansion and queued request were not visible. The reusable starting save still needs repair.
  - Assignment R-CAMP-BOARD-00-two-camp-fixture-repair-002: Sol repairs the reusable two-camp fixture. Use Luna's A and corrected B evidence to fix the canonical Field Camp map format and diagnose why the seeded stock, expansion and request were absent. Produce one resettable save and exact replay instructions. Hand native validation to Luna. Preserve the completed setup receipt and the two proven selector bindings.
  - Fixture repair complete. The repaired map pack matches the one Luna loaded at Field Camp. An independent rebuild matched the save hash, launch preflight passed, and 30 harness tests passed. Use `.userdata/openclaw_harness/R-CAMP-BOARD-00-two-camp-fixture-repair-002/` for the resettable save and replay instructions. Setup receipt `b652aecc8ffd98101768df75aa6d414890a115d23019c7d46aca111f2871d631`. Luna is verifying the connected trip and native save readback.
  - Repaired starting save verified in-game. Luna walked from TestCamp01 to Field Camp, saw three logs, two sticks and a pocketknife, and canceled pickup. The game saved those items and their faction ownership, the east farm, the queued tinder request and hidden firewood state. The farm and job state were verified in the written save. Journal `play-2236e2dc879b4aa79676e48e348f9560`. The two-camp fixture is ready for reuse.
  - Closed-save founding observation remained inconclusive: Tilda #2's ordinary Talk destination menu had no enabled destinations, so the route was canceled before movement or founding. No gameplay-proof credit; journal requests `play-b31877317c8a454f8bfefad5597b7d69`, `play-3f53882df07a4adaad59eef5ed3d015d`, `play-b44a612dc5ae4e7a94ef9bf0d42ff2f0`. The disposable save copy was accepted for cleanup and game/helpers exited; run logs remain under harness custody. See [baseline comparison](camp-board/R-CAMP-BOARD-00-baseline.md).
  - Charged-radio observation run `2feb4c006e30084bceaf1914701928595fd68bcc33be40b27485b34fa1cb080f` on the Closed save: native spawn/trade left assigned Tilda with a 16-charge radio; World controls still did not expose Faction Manager. Tilda's Base Missions opened TestCamp01 and was canceled, so the original selector entry works while remote `TALK_RADIO` remains unproved. Game exited cleanly; execution layer rejected removal of the remaining session and run logs. Mutator request `b9c72bc034294ad6b14d3e0668224280` asks how to qualify that control.
  - Live route dependency. The registry quarantined the Windows Closed scenario. Luna needs a supported board scenario to check remote and other camp entries. Mutator request `64efffd0eb8a48a1ae6e45d387b90637` asks how to qualify that route on the same read-only parent.
  - Alternate routes. The R008 roof run found the survivor camp on the overmap and did not reach its selector. The R037 follower run stopped before launch because its API profile references a Windows-only runner path. The R008 game exited and its disposable world was removed. Automatic review rejected deletion of the remaining launch logs. [Route evidence](camp-board/R-CAMP-BOARD-00-baseline.md).
  - Baseline progress. The original board opened by examination, dialogue and the semantic route in the Closed camp. A cancelled picker and a refused start left assignments unchanged. A completed collection added leaves, sticks and a rock to camp storage, and a fresh session confirmed they persisted. Earlier stock disappeared during the wait and its destination is unknown. Charged-radio setup and native trade left Tilda with a loaded 16-charge `TWO_WAY_RADIO`, but World controls did not expose Faction Manager; the original selector opened and was canceled, while remote `TALK_RADIO` remains unproved. The `receiver_absent` terminal label is not a radio-contact diagnostic. A separate second-camp route found a survivor camp but had no safe way down from the roof. Camp creation and the live non-camp outpost route remain unproved; its role builder is now tested. Eleven focused cases passed with 442 assertions across the earlier nine-case baseline run and two legacy-upgrade follow-ups; the serialized upgrade control is synthetic NPC-save data, not a recovered historical campaign. The broader camp run exposed a patrol alarm targeting failure, and local CI reported incomplete include maps. [Baseline comparison](camp-board/R-CAMP-BOARD-00-baseline.md).
  - Assignment R-CAMP-BOARD-00-baseline-001: Establish the comparison on the original Mac dev board at `6e8d463ae862c9dcbd7ba05ef3a9aa62dd4f1b03`. Bind the exact build and disposable saves. Map all 32 action kinds and variants and the independent entry paths to their production callers, choices, gates, effects and cancellation or recovery. Exercise the production builders, dispatch, serialization and semantic actions with the Section 0 controls. As Luna, drive the native old-board routes with exclusive game input, including a failed start and a real collection. Record what Josef can try, what the evidence proves and each unproved branch. Preserve any reusable comparison in the existing board delivery context and clean up disposable run output. Do not start the replacement.
  - Legacy non-camp outpost boundary. No ranch fixture was found; native test `legacy_outpost_builder_routes_ranch_roles_and_level_gates` exercised the production builder: SCAVENGER yields Patrol; FOREMAN yields Menial Labor; Raid, Hospital Raid and Carpentry remain gated. The native selector/dispatch/return route remains open. See [baseline comparison](camp-board/R-CAMP-BOARD-00-baseline.md).
  - Outpost live-route preflight. Registry searches for “Tacoma Ranch”, “scavenger” and “foreman” returned no admitted scenario, so no native route was launched. Refreshed the two affected Make include maps; the helper is now mapped to both consumer translation units. Header-wide clang-tidy coverage remains incomplete because direct-link/plugin translation units are absent, and the explicit header check found broad diagnostics. The focused native case and CI test suites passed. Section 0 stays open.

- [ ] R-CAMP-BOARD-01 — Replace the direction tabs with one accessible camp selector and working native actions.
  - DFS slices: `R-CAMP-BOARD-01-S001`
  - [Board section 1](camp-board/FS.md#1-seven-tab-native-layout) · `.de67/camp-board/FS.md` · Seven-tab native layout.

- [ ] R-CAMP-BOARD-02 — Preserve full identities, separate return eligibility and reversible visibility across saves.
  - DFS slices: `R-CAMP-BOARD-02-S001`
  - [Board section 2](camp-board/FS.md#2-listings-returns-and-visibility) · `.de67/camp-board/FS.md` · Listings, returns and visibility.

- [ ] R-CAMP-BOARD-03 — Show accurate attention, presence and progress without advancing the simulation.
  - DFS slices: `R-CAMP-BOARD-03-S001`
  - [Board section 3](camp-board/FS.md#3-overview) · `.de67/camp-board/FS.md` · Overview.

- [ ] R-CAMP-BOARD-04 — Keep the right person selected through inspection, conversation, repeated offers and changes of post.
  - DFS slices: `R-CAMP-BOARD-04-S001`
  - [Board section 4](camp-board/FS.md#4-people-and-personal-actions) · `.de67/camp-board/FS.md` · People and personal actions.

- [ ] R-CAMP-BOARD-05 — Preserve the union of ordinary orders, stopping, movement and the full rules editor.
  - DFS slices: `R-CAMP-BOARD-05-S001`
  - [Board section 5](camp-board/FS.md#5-personal-orders-and-rules) · `.de67/camp-board/FS.md` · Personal orders and rules.

- [ ] R-CAMP-BOARD-06 — Edit the real job priorities across workers without changing AI scheduling.
  - DFS slices: `R-CAMP-BOARD-06-S001`
  - [Board section 6](camp-board/FS.md#6-recurring-duties) · `.de67/camp-board/FS.md` · Recurring Duties.

- [ ] R-CAMP-BOARD-07 — Show genuine gaps and let the player repair them on the loaded map.
  - DFS slices: `R-CAMP-BOARD-07-S001`
  - [Board section 7](camp-board/FS.md#7-coverage-shifts-and-zone-manager) · `.de67/camp-board/FS.md` · Coverage, shifts and Zone Manager.

- [ ] R-CAMP-BOARD-08 — Attribute a work problem to the right attempt and distinguish absence of evidence.
  - DFS slices: `R-CAMP-BOARD-08-S001`
  - [Board section 8](camp-board/FS.md#8-explain-actual-failures) · `.de67/camp-board/FS.md` · Explain actual failures.

- [ ] R-CAMP-BOARD-09 — Keep all 17 mission paths playable, including choices made after departure.
  - DFS slices: `R-CAMP-BOARD-09-S001`
  - [Board section 9](camp-board/FS.md#9-missions) · `.de67/camp-board/FS.md` · Missions.

- [ ] R-CAMP-BOARD-10 — Separate local blueprints from the four overmap projects and recover old work.
  - DFS slices: `R-CAMP-BOARD-10-S001`
  - [Board section 10](camp-board/FS.md#10-construction) · `.de67/camp-board/FS.md` · Construction.

- [ ] R-CAMP-BOARD-11 — Search real supplies and manage food and locker policy without moving stock on inspection.
  - DFS slices: `R-CAMP-BOARD-11-S001`
  - [Board section 11](camp-board/FS.md#11-stores) · `.de67/camp-board/FS.md` · Stores.

- [ ] R-CAMP-BOARD-12 — Keep the chosen provider, worker, batch and outcome attached to exactly one order through every entry.
  - DFS slices: `R-CAMP-BOARD-12-S001`
  - [Board section 12](camp-board/FS.md#12-one-crafting-request-lifecycle) · `.de67/camp-board/FS.md` · One crafting request lifecycle.

- [ ] R-CAMP-BOARD-13 — Bind every route to the intended camp, preserve local restrictions and settle consequential changes once.
  - DFS slices: `R-CAMP-BOARD-13-S001`
  - [Board section 13](camp-board/FS.md#13-administration-and-access) · `.de67/camp-board/FS.md` · Administration and access.

- [ ] R-CAMP-BOARD-14 — Demonstrate the complete replacement in natural play and established automation across supported builds.
  - DFS slices: `R-CAMP-BOARD-14-S001`
  - [Board section 14](camp-board/FS.md#14-whole-route-comparison) · `.de67/camp-board/FS.md` · Whole-route comparison.

## Next new assignment — Mac mini radio journeys

- [ ] R-RADIO-NATIVE-JOURNEYS — Qualify and play the Windows Closed radio laboratory on the Mac after the camp board and before subsequent new assignments. Existing workers, claims, resumptions and receipts retain their owners. [Active test contract](FS.md#mac-mini-radio-journeys) · [Archived feature contract](archive/FS-2026-12-02-76429518180-16f7988ac7e7.md) · [Original radio WEC](radio-play/WEC.md).
  - DFS slices: `R-RADIO-NATIVE-JOURNEYS-S001`
  - Phase 2 preparation. Windows `764295181807670c4fbf5f924104b469c794a8a6` and mission loader fix `b93ab777036e` are on Mac dev. Mac integration `846643dc601a52cabeae0c2eb0dfcb99fd55fd09` fixes C++17 captures. The dirty merged native test binary (SHA-256 `96d66191ec05795642e9b0ff029c8a88bc0dbef4533a24d31ef61513659b4e42`, seed 12345) exited cleanly. The radio/floor/storm, remote bridge and loaded ramp run passed 1,425 assertions in 13 cases. The radio/floor/storm, river detour and frontier guard resume run passed 4,862 in 13, with overlapping cases. These controls supersede the reported startup obstruction at their tested scope. The original Bandit 005 rerun and receipts stay with that assignment.
  - Mac custody. The six overlapping paths retain their original staged/unstaged split. Recovery stash `7f02b82464df21e15b887ed959cae67d4e078f44` has the pre-sync working tree and its second parent holds the index. The Mac trace closes before the Windows diagnostic gate. Windows frontier bridge travel keeps its validated coarse edge. Other structural bridge handoffs keep Mac physical traversal. These local candidate edits stay with their existing owners.
  - Runtime. Managed Codex 0.173.0 ran fresh isolated nonce probes with the project Luna default. Verified child turn metadata and exact replies for Luna low/high, Sol low/high and Terra medium. Parent sessions `01a235d0-6a88-7f11-9f9f-2557aab17347` and `01a235d3-f26a-7843-90dd-a5e4ba85dd9b`. The latter supplied the successful Luna/low repeat. Host and project guidance apply to this Phase 2 owner. Capability-only probes did no delivery work. Current delivery context assembly remains with the caller.
  - Setup projected the refrozen Mac FS against a disposable copy of durable acceptance, retained clock lineage `semantic-surface-cockpit`, all six existing runtime inputs and sole target `origin/dev`. The installed Python helper needed its native deadline module registered for dataclass loading in that process. The projection and hook guards ran unchanged. The caller can select the verified CLI by prepending `/Users/josefhorvath/.codex/packages/app-server-daemon/current/bin` to PATH for its launch.
  - Assignment R-RADIO-NATIVE-JOURNEYS-lab-001: Qualify one disposable Windows Closed lab. Bind the read-only parent, executable, data, realized geometry, both devices, cargo, identities and clocks. Verify both same-kind landmarks, an ordinary generated site, the bridge and rejection/detour controls. This checkpoint earns setup evidence only.
  - Native proof checkpoint. Playtest witness: required. Follow the [four calls and boundary branches](FS.md#four-connected-calls), with an ordinary-perception replay, API/local backends, shared human/camp calls, Mi-go, the storm, and matched turn timing. Count actual transitions. Keep any unsupported capability, first stalled actor or other divergence open at its demonstrated scope. The original smoke scenario supplies the parent binding. Use a radio-specific native scenario/charter for these setup permissions.

## Parked for Josef


- **NPC AI Lab — locked by Josef.** Only Josef’s explicit instruction to open the lab authorizes importing the [secondary FS](npc-ai-lab/FS.md) into the delivery roadmap. Until then, continue the current work. Leave the lab outside task selection, assignment, implementation and playtests. Completing the current work does not open it.

## Phase 2 preparation — seeded overmap AI campaign, 2026-11-22

The sole incoming WEC was moved exactly to `.de67/WEC.md` (SHA-256
`9e15d3739f7073cd842adcecca3f42f0c25924801411b7e3f9f8d0a5b8820220`).
Canonical `.de67/FS.md` contains eight new unaccepted campaign claims and 79 retained historical
claim/slice identities. All 69 old checked claim lines and 24 delivery-status receipt lines are
preserved with their original scope in the verified Mac archive. SQLite remains authoritative,
including invalidations. No prior acceptance gives new campaign credit. The ledger was consumed
and had no remaining checked entries before this preparation.

Source baseline: `dev`, `876a6c48e226b27db90c9d443f1b6d13fa6c698d`; upstream `origin/dev`.
The archive's difference from the prior active FS was exactly the six withdrawal lines in that
commit; reversing just those changes reproduced the archive hash. Both supplied archives remain
outside this checkpoint. Existing unrelated dirty product/test/harness/policy files are preserved.
Existing soak executable `cataclysm-v2-soak-20261122` was observed at PIDs 43628 and 3291;
this phase neither sends input nor manages those owners' processes or saves.

### Active context audit

- Host `/Users/josefhorvath/.codex/AGENTS.md` and project `AGENTS.md` supply local workspace,
  ownership, process-diagnostic, cleanup, proof and upstream rules. `Agents.md` resolves to the
  same case-insensitive root file. Retain them. The Phase-2 owner received both; no delivery
  coordinator, worker or reviewer context was launched by this phase. Capability-only probes
  are recorded separately below and do not establish delivery-context assembly.
- The existing FS was a historical product/acceptance source with superseded execution prose.
  Preserve its stable identities and scoped receipts in the new canonical FS, with the exact
  verified archive supplying full historical scope. The old WEC is not new intent. Current
  live/paused owners retain their existing assignment and archived contract; this phase grants
  no authority to resume or replace them.
- `work-ledger.md` was an empty consumed queue. `test-and-task-guidelines.md` describes itself as
  a legacy differential fixture and names `policy_kernel.py` plus compiled policy as lifecycle
  authority. Its useful ownership/proof facts are retained; it is not Phase-2 dispatch authority.
- `.de67/phase3-policy.d67`, `.de67/phase3-policy.json` and `.de67/phase3-contracts.json` are
  existing dirty compiled policy/contract inputs. The JSON names clock/ledger/FS-driven lifecycle
  decisions; the binary policy is not prose. Retain their owner and bytes. Do not rewrite them
  to fit the newly read portable skill.
- `.de67/coordinator-guidance.md` is existing delivery guidance with current GPT-6.2 Sol selection
  and dated release planning. `.de67/owner-context.md` explicitly pauses delivery and retains
  GPT-6.2 Sol/Astra migration and active-work custody. Neither commissions this campaign. Their
  historical FS subsection references resolve through the preserved slice and verified archive;
  they are not silently promoted into current WEC requirements. No context file was neutralized
  or moved. Any runtime compatibility conflict must be resolved by its owner, not a phase reset.
- `.de67/mutation-suggestions.md` is a pre-existing dirty deferred queue. It is not new owner
  intent for this phase and remains unchanged/uncommitted here. The mutator guidance applies
  to acting mutators; this specification pass performs no mutation review or recovery.
- `.agents/skills/caol-harness/SKILL.md` and its directly relevant live/setup/search/manual routes
  govern later native ownership and evidence. This phase inspected their scope and actual harness
  entrypoints without running a scenario. `doc/overmap-ai-field-guide.md` supplies maintained code
  navigation, not new product intent; the FS links it and requires changed caller answers to be
  reconciled with later evidence. No current product behavior or guide answer was changed.
- The published setup helper preserves the existing packed-policy runtime: `phase3-policy.d67`,
  `phase3-policy.json`, `phase3-contracts.json`, `test-and-task-guidelines.md`, `work-ledger.md`
  and `mutation-suggestions.md`. Its reported file list differs from the skill prose's older
  four-markdown-file list. Setup found every required installed runtime file and copied none.
  The absent `orchestrator-guidelines.md` was not manufactured as a competing policy surface.
  Existing policy files and the unrelated dirty mutation queue remain outside this checkpoint.

The native project default already reads `[agents] default_subagent_model = "gpt-6-luna"` with
no pinned effort. Existing project configuration is preserved. Freeze, capability proof and
workspace-setup/checkpoint results are recorded below. No Phase 3 or campaign launch.


### Resumed Phase 2 validation and preparation — complete

- Same phase owner and same frozen contract. The incoming WEC, both supplied archives and FS
  remain byte-identical to the first pass. Frozen FS SHA-256:
  `8437b36549122a4557e5985f232c9ff564ad836f563b088bfb10f3ab684dce1d`.
  All 24 recorded production/test/harness/guide hashes still match. The original inspected
  `876a6c48e226b27db90c9d443f1b6d13fa6c698d` baseline remains exact for those bytes.
- On resumption HEAD was `352ea0e64535c8a2ec76035c2f9a452fbcb44f6e`; another operation then
  advanced it to `da6deac939d878c488503ead4a4e3cf05a5274df`. Both intervening commits change
  only `.de67/human-todo.md`. They remain untouched and supply no new campaign owner intent.
  Root/host guidance, the relevant changed method documents and current project ownership,
  configuration and model direction were rechecked. No product source drift requires refreeze.
- Installed DE67 release is clean commit `a89cfaa8666e0f9613beda5f3c1e717ff57e92c7`.
  The user reports its 37 workspace-setup tests and three packaging foundation tests passed;
  those settled tests were not repeated. The actual managed CLI executable
  `/Users/josefhorvath/.codex/packages/app-server-daemon/current/bin/codex` reports 0.171.0.
  Native probe session metadata independently records that version. The separate generic
  shell `codex` wrapper resolves to 0.167.0; it was not used for these probes or altered here.
- Fresh capability-only parent `/root/phase2_updated_capabilities` completed three sequential
  `fork_turns="none"` nonce probes. Luna omitted the model and requested low; Sol explicitly
  requested `gpt-6.2-sol`/high; Terra requested `gpt-6.1-terra`/medium. Exact replies and native
  `turn_context` model/effort metadata confirmed all three:
  - `01a204a4-8813-7153-a069-4a8e280a22a5`: Luna/low,
    `CAOL-P2-RESUME-LUNA-LOW-297d8a31`.
  - `01a204a4-9bb9-7e10-b1ec-bc7510686f09`: Sol/high,
    `CAOL-P2-RESUME-SOL-HIGH-bd704922`.
  - `01a204a4-b84f-7e43-8121-7cad618ea52f`: Terra/medium,
    `CAOL-P2-RESUME-TERRA-MEDIUM-0cf7b856`.
  These three probe contexts received the host and project AGENTS text. They prove capability,
  not delivery-role assembly. No Phase-3 coordinator, product worker or reviewer was launched.
  The earlier successful Luna/low and legacy Sol/high evidence remains valid at its original
  scope; current required Sol proof is the new GPT-6.2 probe. The Luna default required no edit.
- The previous roster blocker is resolved by the published helper. The first resumed invocation
  used a different `python3` from the existing managed hook and was rejected as a modified hook.
  Inspection showed the same helper and guarded push command, bound to
  `/opt/homebrew/opt/python@3.14/bin/python3.14`. Re-running setup with that existing interpreter
  (Python 3.14.7) succeeded; no hook rewrite, guard bypass or policy edit was needed.
- Successful invocation: `workspace_setup.py setup --workspace . --target origin dev` with
  `--worker-capability gpt-6-luna low`, `--worker-capability gpt-6.2-sol high`,
  `--worker-capability gpt-6.1-terra medium` and
  `--guidance-source /Users/josefhorvath/.codex/AGENTS.md`.
  The helper passed its disposable durable-acceptance projection, retained lineage
  `semantic-surface-cockpit`, preserved all six existing runtime files, retained prior model
  capabilities, and recorded the audited host guidance hash
  `e7b6d904d0a5e78f15637b51a82248496d7137e72d075d5d846ce10cff693d69`.
  `.de67/state/` remains ignored. The sole automatic target is `origin/dev`.
  Setup reported successful backlog push at `da6deac939d878c488503ead4a4e3cf05a5274df`.
- Durable acceptance remains 122 rows, including two invalidations; its full row digest
  matches before and after preparation. All prior capability pairs and unrelated dirty bytes remain intact. Historical acceptance supplies no credit to the eight new claims.
  FS marker/receipt/source checks and scoped `git diff --check` validate this documentation handoff.
  No game tests or campaign were run, and no behavioral pass is claimed.
- Scoped checkpoint files: `.de67/WEC.md`, `.de67/FS.md`, `.de67/work-ledger.md` only.
  Configuration, ignore rules and runtime files needed no tracked edit. Archives remain at their
  exact supplied Mac paths outside the checkpoint. The guarded post-commit hook owns publication;
  verify its receipt and the actual remote SHA after committing, without a second routine push.
  Git records the final checkpoint identity. No unresolved preparation blocker remains.

### Campaign obligations

The six checked entries retain their original scope. Their receipts match the pre-sync Mac ledger at `51ab0b3f8e1` and the bound acceptance records. Bandit economy and coverage/load remain open. No campaign receipt applies to the board.

- [x] R-CAMPAIGN-REPLAY — Independent setup/game seeds, resumable attempts and honest reached coverage.
  - Durable acceptance: #1 via `R-CAMPAIGN-REPLAY-proof-reconciliation-002`; SQLite evidence is authoritative.
- [x] R-CAMPAIGN-FAILURES — Detect, fresh-process replay and group the first broken invariant.
  - Durable acceptance: #1 via `R-CAMPAIGN-FAILURES-proof-reconciliation-005`; SQLite evidence is authoritative.
- [x] R-CAMPAIGN-HUMAN-TRAVEL — Split crossings, native local execution, return and the next decision.
  - Durable acceptance: #1 via `R-CAMPAIGN-HUMAN-TRAVEL-connected-roster-journey-007`; SQLite evidence is authoritative.
- [ ] R-CAMPAIGN-BANDIT-ECONOMY — Finite resources, physical payment custody and once-only home credit.
- [x] R-CAMPAIGN-CANNIBAL-ECONOMY — Supply pressure, member availability and provisional/final returns.
  - Durable acceptance: #1 via `R-CAMPAIGN-CANNIBAL-ECONOMY-connected-scavenge-transit-021`; SQLite evidence is authoritative.
- [x] R-CAMPAIGN-MIGO-RESPONSE — Real perception, resident identity and individual retreat across handoffs.
  - Durable acceptance: #1 via `R-CAMPAIGN-MIGO-RESPONSE-proof-reconciliation-005`; SQLite evidence is authoritative.
- [x] R-CAMPAIGN-MIGO-ECONOMY — Population and matched loaded, active-unloaded and frozen brood time.
  - Durable acceptance: #1 via `R-CAMPAIGN-MIGO-ECONOMY-claim-reconciliation-010`; SQLite evidence is authoritative.
- [ ] R-CAMPAIGN-COVERAGE-LOAD — Measured pilot, connected expansion, long cycles and genuine mixed work.

## Recovered delivery records

- [x] R-026 — Restored from durable delivery state.
  - Durable acceptance: #2 via `R-026-closure-final-package-binding-001`; SQLite evidence is authoritative.

- [x] R-027 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-027-closure-008`; SQLite evidence is authoritative.

- [x] R-028 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-028-closure-008`; SQLite evidence is authoritative.

- [x] R-029 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-029-closure-sound-information-semantics-008`; SQLite evidence is authoritative.

- [x] R-030 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-030-closure-008`; SQLite evidence is authoritative.

- [x] R-031 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-031-closure-provenance-acceptance-006`; SQLite evidence is authoritative.

- [x] R-032 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-032-closure-patrol-persistence-001`; SQLite evidence is authoritative.

- [x] R-033 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-033-closure-boundary-evidence-lifecycle-002`; SQLite evidence is authoritative.

- [x] R-034 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-034-closure-native-lifecycle-002`; SQLite evidence is authoritative.

- [x] R-035 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-035-closure-evidence-lifecycle-001`; SQLite evidence is authoritative.

- [x] R-036 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-036-closure-correctness-feel-002`; SQLite evidence is authoritative.

- [x] R-037 — Restored from durable delivery state.
  - Durable acceptance: #2 via `R-037-closure-wait-hold-release-matrix-001`; SQLite evidence is authoritative.

- [x] R-CAOL-BANDIT-QUERIES — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-BANDIT-QUERIES-closure-query-semantics-and-coverage-audit-001`; SQLite evidence is authoritative.

- [x] R-CAOL-CAMP-ASSIGNMENT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-CAMP-ASSIGNMENT-closure-native-proof-binding-001`; SQLite evidence is authoritative.

- [x] R-CAOL-CAMP-DEFENSE — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-CAMP-DEFENSE-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-CAOL-CAMP-LOCKER — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-CAMP-LOCKER-closure-native-transfer-conservation-001`; SQLite evidence is authoritative.

- [x] R-CAOL-CAMP-OBSERVERS — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-CAMP-OBSERVERS-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-CAOL-CAMP-PAY-RETURN — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-CAMP-PAY-RETURN-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-CAOL-CAMP-WAIT-COST — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-CAMP-WAIT-COST-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-CAOL-DIAGNOSTICS — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-DIAGNOSTICS-closure-diagnostic-scope-and-parity-audit-001`; SQLite evidence is authoritative.

- [x] R-CAOL-DISPATCH-VISIT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-DISPATCH-VISIT-bound-evidence-verify-002`; SQLite evidence is authoritative.

- [x] R-CAOL-EXIT-COST — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-EXIT-COST-closure-evidence-001`; SQLite evidence is authoritative.

- [x] R-CAOL-FIRST-SMOKE — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-FIRST-SMOKE-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-CAOL-HANDOFF — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-HANDOFF-closure-ownership-accounting-audit-001`; SQLite evidence is authoritative.

- [x] R-CAOL-HISTORY — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-HISTORY-closure-transient-history-lifecycle-audit-001`; SQLite evidence is authoritative.

- [x] R-CAOL-HOMEWARD-CONTINUITY — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-HOMEWARD-CONTINUITY-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-CAOL-LIGHT-EXTRACT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-LIGHT-EXTRACT-closure-extraction-parity-audit-001`; SQLite evidence is authoritative.

- [x] R-CAOL-LIGHT-FIXTURE — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-LIGHT-FIXTURE-closure-source-repeat-safety-audit-001`; SQLite evidence is authoritative.

- [x] R-CAOL-LIGHT-TURNS — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-LIGHT-TURNS-closure-brief-exposure-recipient-audit-001`; SQLite evidence is authoritative.

- [x] R-CAOL-MIGO-CLAIRVOYANCE — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-MIGO-CLAIRVOYANCE-closure-001`; SQLite evidence is authoritative.

- [x] R-CAOL-NATIVE-REGRESSION — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-NATIVE-REGRESSION-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-CAOL-PATROL-SOUND — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-PATROL-SOUND-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-CAOL-REFERENCE-CAMP — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-REFERENCE-CAMP-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-CAOL-SETUP-LIFETIME — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-SETUP-LIFETIME-closure-run-receipt-lifecycle-audit-001`; SQLite evidence is authoritative.

- [x] R-CAOL-SIGNAL-VISIBILITY — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-SIGNAL-VISIBILITY-closure-001`; SQLite evidence is authoritative.

- [x] R-CAOL-SMARTZONE-NAMES — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-SMARTZONE-NAMES-closure-native-proof-binding-001`; SQLite evidence is authoritative.

- [x] R-CAOL-STALKER-COUNTERATTACK — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-STALKER-COUNTERATTACK-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-CAOL-TRAVELLING-COST — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-TRAVELLING-COST-closure-001`; SQLite evidence is authoritative.

- [x] R-CAOL-WINDOWS-DISPATCH-CRASH — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-CAOL-WINDOWS-DISPATCH-CRASH-closure-crash-proof-binding-001`; SQLite evidence is authoritative.

- [x] R-EFF-CANDIDATES — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-EFF-CANDIDATES-closure-candidate-pool-final-binding-001`; SQLite evidence is authoritative.

- [x] R-EFF-CONTINUATION — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-EFF-CONTINUATION-closure-continuation-authority-and-repeated-read-audit-001`; SQLite evidence is authoritative.

- [x] R-EFF-EVIDENCE — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-EFF-EVIDENCE-closure-exact-projection-and-accounting-audit-001`; SQLite evidence is authoritative.

- [x] R-EFF-FRAME — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-EFF-FRAME-closure-frame-authority-and-comparison-audit-001`; SQLite evidence is authoritative.

- [x] R-EFF-REGISTRY-COST — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-EFF-REGISTRY-COST-closure-query-storage-authority-audit-001`; SQLite evidence is authoritative.

- [x] R-EFF-SEMANTIC — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-EFF-SEMANTIC-closure-production-snapshot-semantic-accounting-002`; SQLite evidence is authoritative.

- [x] R-EFF-WAIT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-EFF-WAIT-closure-single-execution-comparison-audit-001`; SQLite evidence is authoritative.

- [x] R-EXP-PIT-FUNDS — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-EXP-PIT-FUNDS-closure-guard-package-and-admission-integrity-003`; SQLite evidence is authoritative.

- [x] R-HARNESS-CONTINUATION — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-HARNESS-CONTINUATION-closure-whole-item-continuation-binding-001`; SQLite evidence is authoritative.

- [x] R-HARNESS-EVIDENCE — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-HARNESS-EVIDENCE-closure-whole-item-evidence-binding-002`; SQLite evidence is authoritative.

- [x] R-HARNESS-LIFECYCLE — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-HARNESS-LIFECYCLE-closure-wrong-world-snapshot-rejection-001`; SQLite evidence is authoritative.

- [x] R-HARNESS-PERFORMANCE — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-HARNESS-PERFORMANCE-closure-representative-workload-comparison-001`; SQLite evidence is authoritative.

- [x] R-HARNESS-PREMISES — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-HARNESS-PREMISES-closure-whole-item-premises-binding-001`; SQLite evidence is authoritative.

- [x] R-HARNESS-SESSION — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-HARNESS-SESSION-closure-whole-item-session-binding-001`; SQLite evidence is authoritative.

- [x] R-LAUNCHER-GEMMA — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-LAUNCHER-GEMMA-closure-gemma-proof-binding-001`; SQLite evidence is authoritative.

- [x] R-LAUNCHER-OLLAMA-SETUP — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-LAUNCHER-OLLAMA-SETUP-closure-setup-proof-binding-001`; SQLite evidence is authoritative.

- [x] R-MAINT-ASTRA-WORKER — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-ASTRA-WORKER-closure-live-route-integrity-001`; SQLite evidence is authoritative.

- [x] R-MAINT-CHECKPOINT-CONTEXT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-CHECKPOINT-CONTEXT-closure-integrity-001`; SQLite evidence is authoritative.

- [x] R-MAINT-COMPACT-IO — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-COMPACT-IO-closure-build-patrol-001`; SQLite evidence is authoritative.

- [x] R-MAINT-CONSULT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-CONSULT-closure-evidence-lifecycle-001`; SQLite evidence is authoritative.

- [x] R-MAINT-CONTEXT-ROUTING — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-CONTEXT-ROUTING-closure-routing-integrity-001`; SQLite evidence is authoritative.

- [x] R-MAINT-EVIDENCE-SEARCH — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-EVIDENCE-SEARCH-closure-semantic-recommendation-limit-001`; SQLite evidence is authoritative.

- [x] R-MAINT-FEATURE-MAP — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-FEATURE-MAP-handoff-closure-001`; SQLite evidence is authoritative.

- [x] R-MAINT-FS-MIGRATION — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-FS-MIGRATION-closure-activation-reconciliation-006`; SQLite evidence is authoritative.

- [x] R-MAINT-PROMPT-DELIVERY — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-PROMPT-DELIVERY-closure-live-adoption-001`; SQLite evidence is authoritative.

- [x] R-MAINT-RESULT-REUSE — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-RESULT-REUSE-evidence-lifecycle-001`; SQLite evidence is authoritative.

- [x] R-MAINT-REVIEW-CONTEXT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-REVIEW-CONTEXT-closure-context-selection-integrity-001`; SQLite evidence is authoritative.

- [x] R-MAINT-WORKER-LINT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-WORKER-LINT-runtime-exclusion-closure-001`; SQLite evidence is authoritative.

- [x] R-REL-AI-ACTIVATION — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-REL-AI-ACTIVATION-closure-001`; SQLite evidence is authoritative.

- [x] R-REL-EXPEDITION-REACH — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-REL-EXPEDITION-REACH-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-REL-MIGO-ASSAULT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-REL-MIGO-ASSAULT-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-REL-MIGO-POPULATION — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-REL-MIGO-POPULATION-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-REL-RAID-SWEEP — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-REL-RAID-SWEEP-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-REL-RELEASE-PLAYTESTS — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-REL-RELEASE-PLAYTESTS-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-REL-REPEAT-ROBBERY — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-REL-REPEAT-ROBBERY-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-REL-SIGNAL-RANGE — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-REL-SIGNAL-RANGE-closure-consumption-001`; SQLite evidence is authoritative.

- [x] R-REL-SLOW-TURN-ANALYTICS — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-REL-SLOW-TURN-ANALYTICS-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-REL-STALKER-PURSUIT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-REL-STALKER-PURSUIT-closure-verify-001`; SQLite evidence is authoritative.

- [x] R-SOAK-JOURNEYS — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SOAK-JOURNEYS-fire-tending-closure-014`; SQLite evidence is authoritative.

- [x] R-SOAK-SETUP — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SOAK-SETUP-closure-021`; SQLite evidence is authoritative.

- [x] R-SURFACE-001 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SURFACE-001-closure-033`; SQLite evidence is authoritative.

- [x] R-SURFACE-002 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SURFACE-002-closure-003`; SQLite evidence is authoritative.

- [x] R-SURFACE-003 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SURFACE-003-closure-002`; SQLite evidence is authoritative.

- [x] R-SURFACE-004 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SURFACE-004-closure-003`; SQLite evidence is authoritative.

- [x] R-SURFACE-005 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SURFACE-005-closure-003`; SQLite evidence is authoritative.

- [x] R-SURFACE-006 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SURFACE-006-closure-009`; SQLite evidence is authoritative.

- [x] R-SURFACE-007 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SURFACE-007-closure-003`; SQLite evidence is authoritative.

- [x] R-SURFACE-008 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SURFACE-008-closure-010`; SQLite evidence is authoritative.

- [x] R-SURFACE-009 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SURFACE-009-closure-004`; SQLite evidence is authoritative.

- [x] R-SURFACE-010 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SURFACE-010-closure-005`; SQLite evidence is authoritative.

- [x] R-SURFACE-011 — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-SURFACE-011-closure-004`; SQLite evidence is authoritative.

- [x] R-ZL-CREATURE-SPRITES — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-CREATURE-SPRITES-package-native-visual-convergence-002`; SQLite evidence is authoritative.

- [x] R-ZL-ENCOUNTERS — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-ENCOUNTERS-closure-natural-stalker-footing-004`; SQLite evidence is authoritative.

- [x] R-ZL-EVOLUTION — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-EVOLUTION-closure-native-green-binding-002`; SQLite evidence is authoritative.

- [x] R-ZL-LIGHT-CONTINUITY — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-LIGHT-CONTINUITY-closure-native-brief-exposure-continuity-001`; SQLite evidence is authoritative.

- [x] R-ZL-LIGHT-EMISSION — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-LIGHT-EMISSION-closure-native-emission-parity-001`; SQLite evidence is authoritative.

- [x] R-ZL-LIGHT-OPTICS — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-LIGHT-OPTICS-closure-native-observer-approach-002`; SQLite evidence is authoritative.

- [x] R-ZL-PLAYTEST — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-PLAYTEST-closure-light-scope-reconciliation-001`; SQLite evidence is authoritative.

- [x] R-ZL-PREDATOR-LIFECYCLE — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-PREDATOR-LIFECYCLE-native-initially-abstract-consequence-006`; SQLite evidence is authoritative.

- [x] R-ZL-RIDER-BANDS — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-RIDER-BANDS-closure-whole-item-evidence-binding-001`; SQLite evidence is authoritative.

- [x] R-ZL-RIDER-IMPACT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-RIDER-IMPACT-closure-native-multi-rider-recovery-controls-001`; SQLite evidence is authoritative.

- [x] R-ZL-RIDER-PURSUIT — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-RIDER-PURSUIT-closure-native-hunt-continuity-001`; SQLite evidence is authoritative.

- [x] R-ZL-STALKER — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-ZL-STALKER-closure-native-attack-retreat-002`; SQLite evidence is authoritative.

- [x] alpha-readme-windows-delivery — Restored from durable delivery state.
  - Durable acceptance: #1 via `alpha-readme-windows-delivery-closure-001`; SQLite evidence is authoritative.

- [x] amended-closure-gap-candidate — Restored from durable delivery state.
  - Durable acceptance: #1 via `amended-closure-gap-candidate-001`; SQLite evidence is authoritative.

- [x] bandit-clock-recovery — Restored from durable delivery state.
  - Durable acceptance: #1 via `bandit-clock-recovery-001`; SQLite evidence is authoritative.

- [x] caol-film-name-correction — Restored from durable delivery state.
  - Durable acceptance: #1 via `caol-film-name-correction-closure-001`; SQLite evidence is authoritative.

- [x] caol-gameplay-short-video — Restored from durable delivery state.
  - Durable acceptance: #1 via `caol-gameplay-short-video-closure-verify-002`; SQLite evidence is authoritative.

- [x] caol-outer-reality-video — Restored from durable delivery state.
  - Durable acceptance: #1 via `caol-outer-reality-video-closure-001`; SQLite evidence is authoritative.

- [x] catalogue-description-consolidation — Restored from durable delivery state.
  - Durable acceptance: #1 via `catalogue-description-consolidation-001`; SQLite evidence is authoritative.

- [x] current-workspace-hygiene — Restored from durable delivery state.
  - Durable acceptance: #1 via `current-workspace-hygiene-closure-001`; SQLite evidence is authoritative.

- [x] dashboard-responsive-overview — Restored from durable delivery state.
  - Durable acceptance: #1 via `dashboard-responsive-overview-repair-001`; SQLite evidence is authoritative.

- [x] dashboard-token-burn-status — Restored from durable delivery state.
  - Durable acceptance: #1 via `dashboard-token-burn-status-001`; SQLite evidence is authoritative.

- [x] dashboard-worker-lock-recovery — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-DASHBOARD-WORKER-LOCK-repair-001`; SQLite evidence is authoritative.

- [x] dashboard-worker-roster — Restored from durable delivery state.
  - Durable acceptance: #1 via `dashboard-worker-roster-001`; SQLite evidence is authoritative.

- [x] de67-game-development-factory-film — Restored from durable delivery state.
  - Durable acceptance: #1 via `de67-game-development-factory-film-001`; SQLite evidence is authoritative.

- [x] de67-linkedin-machinery-film — Restored from durable delivery state.
  - Durable acceptance: #1 via `de67-linkedin-machinery-film-001`; SQLite evidence is authoritative.

- [x] encounter-session-continuity — Restored from durable delivery state.
  - Durable acceptance: #1 via `encounter-session-continuity-001`; SQLite evidence is authoritative.

- [x] feature-map-parser-correction — Restored from durable delivery state.
  - Durable acceptance: #1 via `feature-map-parser-correction-001`; SQLite evidence is authoritative.

- [x] feature-map-retrieval-candidate — Restored from durable delivery state.
  - Durable acceptance: #1 via `feature-map-retrieval-candidate-001`; SQLite evidence is authoritative.

- [x] mailbox-wait-archive — Restored from durable delivery state.
  - Durable acceptance: #1 via `mailbox-wait-archive-001`; SQLite evidence is authoritative.

- [x] maintained-playtest-family-view — Restored from durable delivery state.
  - Durable acceptance: #1 via `maintained-playtest-family-view-001`; SQLite evidence is authoritative.

- [x] playtest-context-consolidation — Restored from durable delivery state.
  - Durable acceptance: #1 via `playtest-context-consolidation-001`; SQLite evidence is authoritative.

- [x] playtest-evidence-quick-view — Restored from durable delivery state.
  - Durable acceptance: #1 via `playtest-evidence-quick-view-001`; SQLite evidence is authoritative.

- [x] playtest-opportunity-discovery — Restored from durable delivery state.
  - Durable acceptance: #1 via `playtest-opportunity-discovery-001`; SQLite evidence is authoritative.

- [x] playtest-performance-chart-polish — Restored from durable delivery state.
  - Durable acceptance: #1 via `R-MAINT-PLAYTEST-PERFORMANCE-CHART-design-001`; SQLite evidence is authoritative.

- [x] playtest-typed-omt-teleport — Restored from durable delivery state.
  - Durable acceptance: #1 via `playtest-typed-omt-teleport-001`; SQLite evidence is authoritative.

- [x] returned-worker-sibling-clock — Restored from durable delivery state.
  - Durable acceptance: #1 via `returned-worker-sibling-clock-001`; SQLite evidence is authoritative.

- [x] review-countdown-scaling — Restored from durable delivery state.
  - Durable acceptance: #1 via `review-countdown-scaling-001`; SQLite evidence is authoritative.

- [x] scope-routing-recovery — Restored from durable delivery state.
  - Durable acceptance: #1 via `scope-routing-recovery-candidate-001`; SQLite evidence is authoritative.
