# CAOL release checks

The existing [Experimental Release](../../.github/workflows/release.yml) is the manual master gate. It calls [qualification.yml](../../.github/workflows/qualification.yml) and checks the actual three downloads. Only the four explicitly listed port branches retain their old prerelease publisher. Development and the mirror stay on `dev`.

## One evening run

After the approved dev revision has been synchronized onto master, use a clean checkout of that exact master head. The first rollout needs the workflow files themselves on master. No schedule exists on the default branch until that sync.

```sh
git fetch origin master
rev=$(git rev-parse origin/master)
gh workflow run release.yml --ref master -f target_branch=master -f rehearsal_sha="$rev"
```

All build and test jobs use GitHub-hosted runners. The computers at home can sleep. Read **Master release verdict** in the run summary or download **qualification-report** within seven days. A cancelled workflow, missing report or skipped machine is **Incomplete** even if another check succeeded. Rerun the whole check after an interrupted release. Avoid mixing results across runs.

| Result | Meaning |
| --- | --- |
| Ship | Required evidence complete, no new failures or large measured regressions. Review the listed known issues and the exact hashes. |
| Hold | A complete comparison found a regression. Reproduce the first reported difference. |
| Incomplete | A check failed to establish evidence, including a changed policy or an unreviewed baseline failure. Inspect missing checks and any reported regressions. |

Publications are separate. With a trusted checkout of that same master head, Python 3.12, GitHub CLI and the pinned controller requirements, preview the exact run, release text and package bytes. Use the actual run number and release files.

```sh
python -m pip install -r tools/release_qualification/requirements.txt
python tools/release_qualification/promote.py RUN --tag VERSION --title TITLE --notes NOTES.md
```

Preview is read-only. Only after Josef explicitly approves the preview, repeat with `--approve DIGEST`. The digest binds the run, current master SHA, release text and three checksums. The command re-collects evidence, requires a successful master dispatch and current policy, rejects an existing tag, renames the original bytes and generates SHA256SUMS.txt. Never substitute a rebuild or a package from a different run. A controller test dispatched from dev cannot be promoted.

## Policy and evidence

The controller recomputes the policy hash from the release, qualification and CodeQL workflows, archive verifier, reference, cases, requirements, driver, tests and decision code. Review changes independently against the previous master before enrolling a new hash. Inspect changes to the native fixtures and any reduced assertion counts as part of that review. The workflow token has read access and cannot approve a replacement. A repository maintainer records the reviewed value in the Actions repository variable `CAOL_QUALIFICATION_SHA256`. Compute it in the reviewed checkout with

```sh
(cd tools/release_qualification && python -c "import report; print(report.policy())")
```

A missing or mismatched variable stops promotion. Changes to files implementing the native cases also require review. Compare those changes to the previously reviewed revision. From the repository root, compute the SHA-256 with `(cd tools/release_qualification && python -c "import campaign; print(campaign.fixtures('../..'))")`. After review update only `fixtures.candidate` in [reference.json](reference.json) and review the new policy digest. Never copy a changed candidate digest into the stable reference. Keep the approved hash outside the candidate. A contributor with repository administration or publication rights can still change the policy or bypass this tooling. Restrict those rights and review the master sync. The tool does not confer release authority.

- Development pushes run Python contracts, formatting, JSON, and eight native checks from [cases.json](cases.json). Only this tier uses a compiler cache capped at 1 GiB. Superseded quick native jobs cancel. The first cold build can exceed 15 minutes.
- The 22:17 UTC schedule resolves dev and runs after recent changes. Manual qualification.yml dispatch also exercises the overnight path. It compares all cases and performance with the pinned v3.0.1 commit. The legacy migration and simulated day supplement the actual reload journeys. A native comparison has no package verdict.
- Manual releases run both native builds, the separate dependency review, and all three existing package verifiers. Each platform downloads and hashes its own pinned v3.0.1 package, measures first-launch save generation and cache growth separately for both installations, then plays two independent copies of the stable save on each version. The existing packaged fixtures and platform dependencies remain checked. Mac verifies the universal bundle and plays the runner's architecture. Shared signing and Gatekeeper limitations appear in the report. New limitations block approval. Hardware graphics, Finder launch after browser download, live sign-in and physical SSD wear remain manual checks.

Use `native-candidate/campaign.json` or `native-stable/campaign.json` for the first failing assertion, seed, binary hash, timings, queue and reproduction command. Run it at the matching source root, using the controller from the reviewed checkout. A fresh rebuild has its own build receipt. Pass that verified hash when reproducing. Each run gets a new profile and the existing [seeded native campaign](../../tests/overmap_ai_seed_campaign.md) selectors, including stationary and moving boundary controls. Catch XML must show a real nonempty test. The five reviewed v3.0.1 failure signatures remain visible only when stable reproduces the same failure. A new failure, missing test, lower assertion count or unknown common failure requires investigation.

For a native package reproduction use the same OS, matching build number from VERSION.txt and the original archive. Shortening idle is for diagnostics only.

```sh
python tools/release_qualification/package.py --system linux --asset FILE --commit SHA --build BUILD --result linux.json
```

The stock Windows binary uses direct keyboard messages addressed only to its own SDL window on a private desktop. An English MSVC build reached input while its automation journal reported a JSON parse failure. The disposable profile uses F9 for Wait, F11 for Save and unmodified prompt keys to avoid races with modifier state on an inactive desktop. The keyboard route checks the native wait, on-disk character and exact turn progression, fresh-process save and clean exit without relying on that journal. Linux and Mac use the C locale and system language on English workers to keep thousands separators out of the shipped JSON journal. Forcing English in the game can select en_US.UTF-8 even when LC_ALL is set. Both platforms verify native frame and action receipts, serialization and the reloaded character and turn. If an alarm clock is present the driver first selects the advertised Wait a while action by its unique native ID. Each sample includes 600 seconds of idle time, three regular turns, a timed minute, save and quit, then a new process and another saved turn. Dummy software rendering or a private desktop keeps it unattended. Startup, game writes, instrumentation, logs and save size are reported separately. Read both repetitions. Slow-turn diagnostics and action latency include instrumentation.

The watchdog samples the game and observed children, cumulative Linux wchar, Windows process writes or macOS disk I/O, CPU, RSS, profile high-water mark, socket activity, unexpected helpers and survivors. These counters have different semantics. Compare within each OS. It checks common installation and startup locations before and after each side. It samples open files outside the profile and disposable game tree, checking write access on Linux and modification times while open on Windows and macOS. On Windows, directory scans and file-handle sampling pause during Save and Quit because open handles can block the game from rotating saves. Process write counters, memory, CPU, network, time and free-space checks continue. The driver checks publication markers, resumes the scans and verifies the new manifest before exit. These observations can miss short-lived activity and are not an OS-wide audit. Use isolated hosted workers for trusted commits. No personal saves or sign-in credentials are passed. Native hosted campaigns run in an offline network namespace.

A process stops on time, 512 MiB cumulative writes, 512 MiB scratch, 64 MiB idle writes, or less than 1 GiB free. Reserve 5 GiB before archive extraction. The clean build allows three hours, 64 MiB logs and at least 2 GiB free. Game profiles are disposable even on failure. The verdict compares medians with twice the reference plus absolute noise allowances in [report.py](report.py). Thresholds are initial conservative limits. Recheck hardware-sensitive outliers on a fixed host. Preserve short failure records and hashes, never whole personal profiles.

## Portable pilot

Use a trusted Ubuntu 24.04 worker with make, gcc/g++ 13, libncurses-dev, zlib1g-dev, Git and Python 3.12. Install [requirements.txt](requirements.txt) in a dedicated environment. Use a clean, separate reference checkout and the controller from dev or reviewed master. Build records the exact package revisions, flags, peak sampled compiler memory and disk growth. Keep result directories outside the source.

```sh
qa=/absolute/path/to/controller/tools/release_qualification
cd /absolute/path/to/clean-v3.0.1-checkout
out=$(mktemp -d)
python "$qa/build.py" --commit 1754fc8908bb29686245aaecc23835b476fa3047 --out "$out/build"
python "$qa/pilot.py" --build "$out/build/build.json" --out "$out/benchmark"
```

Start another worker with the same clean input and trusted build receipt. Reuse tests/cata_test only after verifying its hash against that receipt. The pilot never compiles. It checks independent profiles, sequential repeats, two and four workers, interruption and resume, and the long runs. Only consider `--ten` with verified account allowance and memory headroom. Unknown task duration, queue and subscription costs stay unknown. A local thread queue does not measure hosted admission. To resume an individual campaign, repeat campaign.py with the same output directory, plan, commit, run ID and binary. Use one controller per directory. Completed results are retained. The next invocation retries interrupted cases.

## Workflow review

Keep the existing mirror, exact metadata checks, maintained fixture verification, native packaging and separate CodeQL analysis. C++ analysis builds the explicit game target so JSON whitespace cannot stop the scan. Keep the PR JSON and Python feedback and broad compiler matrices available for diagnosis. Inspect the first failures before re-enabling those matrices on every push. The independent Python audit covers pinned direct harness packages only. Continue reviewing bundled native dependencies and transitive changes separately. The downstream pages and translation workflows still refer to Experimental Release by name. No workflow was retired.
