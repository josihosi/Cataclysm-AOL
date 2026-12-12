"""Private, read-only analysis of a factory scout trace. Never feed rows to Luna.

The calibration reconstructs the eastern map edge with retained actors 4 and 5.
The original save used actors 7 and 8. Native fixture runs exercise
the partial NPC turn seam. A playable comparison must launch independent scratch
copies, each with OPENCLAW_FACTORY_SCOUT_TRACE set to its own fresh JSONL file.

From the repository root, use a matching cata_test and new output directories.

  runner=tools/openclaw_harness/factory_scout.py
  python3 "$runner" prepare "$root/start" --binary "$test"
  python3 "$runner" calibrate "$root/still" --mode stationary --binary "$test"
  python3 "$runner" calibrate "$root/walk" --mode walk --binary "$test"
  python3 "$runner" compare "$root/still/stationary.jsonl" "$root/walk/walk.jsonl"

prepare verifies a separate native reload before releasing the source world.
For a controlled player watch, pass --debug-bystanders to prepare and to each
matching calibration. This applies the NPC debug death action to Tilda Wray
and Casey Bolton in the fresh fixture before starting the clock. It preserves
native death effects and records both interventions. Unassisted runs retain
both NPCs, who can attack the avatar independently of the scouts.
To check persistence separately, calibrate with reload at the start or
reload-arrival at the watch. With move-after the initial 600-turn verdict is
frozen before a separate closer approach. The player pauses up to a minute
on the shifted map and walks back. These checks cover outbound travel only.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
WORLD = "Factory Eastern Lookout"
WATCH = [134, 141, 0]
PLAYER = [3157, 3449, 0]
ORIGIN = [258, 282, 0]
PAIR = [[3227, 3421, 0], [3227, 3423, 0]]
IDENTITY = ("site", "job", "mission", "generation", "target", "watch", "ids")


def _sample(row, site=None):
    """Select by site after setup. Never silently follow a substitute pair."""
    parties = [p for p in row["parties"] if (site == p["site"] if site else p["watch"] == WATCH)]
    if len(parties) != 1:
        raise ValueError(f"{row['event']} at {row['turn']} has {len(parties)} matching scout parties")
    party = parties[0]
    actors = sorted(party["actors"], key=lambda a: a["id"])
    if any(len(a.get("pos", ())) != 3 for a in actors):
        raise ValueError(f"Missing physical scout at {row['turn']}")
    sample = {
        "turn": row["turn"], "player": row["player"], "origin": row["origin"],
        "sites": sorted(row["sites"]), **{k: v for k, v in party.items() if k != "actors"},
        "actors": [dict(a, owner=party["owner"]) for a in actors],
        "ids": [a["id"] for a in actors], "positions": [a["pos"] for a in actors],
        "active": [a["active"] for a in actors], "goals": [a["goal"] for a in actors],
        "interrupts": sorted({key for a in actors for key in ("dead", "sleep", "combat", "alarm", "flee")
                             if a[key]}),
    }
    sample["arrived"] = _arrived(sample)
    return sample


def _diff(a, b, keys=None):
    return [k for k in keys or a if a[k] != b[k]]


def _start(row, event="start"):
    s = _sample(row)
    if row["event"] != event:
        raise ValueError("Missing initial observation")
    expected = dict(player=PLAYER, origin=ORIGIN, positions=PAIR, owner="local", phase="outbound",
                    job="scout", watch=WATCH, active=[True, True], observing_since=-1)
    mismatch = _diff(expected, s)
    if s["ids"] not in ([4, 5], [7, 8]) or not s["mission"] or s["site"] not in s["sites"]:
        mismatch.append("identities")
    if mismatch:
        raise ValueError("Different eastern setup: " + ", ".join(mismatch))
    return s


def _omt(pos):
    return [pos[0] // 24, pos[1] // 24, pos[2]]


def _arrived(s):
    return (s["phase"] == "observing" and s["observing_since"] >= 0 and s["waypoint"] == 2
            and "dead" not in s["interrupts"] and len(s["positions"]) == 2
            and s["positions"][0] != s["positions"][1]
            and all(_omt(p) == s["watch"] for p in s["positions"]))


def _rows(path):
    with Path(path).open(encoding="utf-8") as f:
        for line in f:
            yield json.loads(line)


def _rollback(before, crossing, restored):
    if not before or not crossing or not before["turn"] == crossing["turn"] == restored["turn"]:
        raise ValueError("Missing matching departure or exit")
    if _diff(before, restored, ("positions", "owner", "phase", "epoch")):
        raise ValueError("Rollback did not restore both positions")
    if before["phase"] != "outbound" or before["owner"] != "local":
        return None
    wrong = [_omt(p) for p in crossing["positions"] if _omt(p) != before["watch"]]
    if wrong:
        return {"turn": before["turn"], "before": before, "exit": crossing, "after": restored,
                "wrong_omts": wrong}
    return None


def observe(path, mode="stationary", turns=600, *, live=False):
    """Report one outbound watch. Later intervention cannot rewrite a closed result."""
    return _watch(_rows(path), mode, turns, "start", live=live)


def _watch(rows, mode, turns, initial_event, *, live=False):
    if mode not in ("stationary", "walk", "scout_walk") or turns <= 0:
        raise ValueError("Expected stationary/walk mode and a positive watch length")
    walk = mode != "stationary"
    r = dict(outcome="interrupted", evidence="No start observation", findings=[], arrived=False,
             mode=mode, turns=0, shifts=0, walked=False, back=False, rollbacks=0, first_wrong=None,
             arrival_turn=None, interrupts=[])
    prior = crossing = rejected_at = None
    blocked, wrong_turns = set(), set()
    begin = last = None
    moved = False
    try:
        for row in rows:
            event = row["event"]
            if begin is None:
                begin = last = r["start"] = _start(row, initial_event)
                blocked.update(begin["interrupts"])
                continue
            if event in ("departure", "exit", "rollback") and not any(
                    p["site"] == begin["site"] for p in row["parties"]):
                continue
            s = _sample(row, begin["site"])
            if _diff(begin, s, IDENTITY):
                raise ValueError(f"Different scout mission or members at {s['turn']}")
            if event not in ("departure", "exit", "rollback", "frame"):
                raise ValueError(f"Unexpected {event} in watch")
            # A playable turn processes NPCs on the input turn and returns
            # control at the next turn. The isolated native runner increments
            # first. Validate every event against its own clock convention.
            expected = begin["turn"] + r["turns"] + (0 if live else 1)
            if s["turn"] != expected:
                raise ValueError(f"Discontinuous turns {last['turn']} to {s['turn']}")
            moved |= s["player"] != begin["player"] or s["origin"] != begin["origin"]
            blocked.update(s["interrupts"])
            if event == "departure":
                prior, crossing = s, None
            elif event == "exit":
                crossing = s
            elif event == "rollback":
                issue = _rollback(prior, crossing, s)
                if issue:
                    wrong_turns.add(s["turn"])
                    rejected_at = s["positions"]
                    r["rollbacks"] += 1
                    if not r["first_wrong"]:
                        r["first_wrong"] = issue
                prior = crossing = None
            else:
                prior = crossing = None
                r["shifts"] += int(s["origin"] != last["origin"])
                r["walked"] |= s["player"] != begin["player"]
                r["back"] = (r["walked"] and r["shifts"] >= 2 and s["player"] == begin["player"]
                             and s["origin"] == begin["origin"])
                r["turns"] += 1
                r["interrupts"] = sorted(blocked)
                r["last"] = last = s
                if moved and not walk:
                    r.update(outcome="inconclusive",
                             evidence=f"Stationary watch disturbed at {s['turn']}")
                    break
                if not r["arrived"] and s["arrived"]:
                    r.update(arrived=True, arrival_turn=s["turn"], arrival=s)
                summary = (f"{r['turns']} turns, {r['shifts']} map shifts, "
                           f"{r['rollbacks']} wrong exits rolled back")
                if r["arrived"] and (not walk or r["back"]):
                    r.update(outcome="pass", evidence=summary +
                             f". Both scouts reached {WATCH} at {r['arrival_turn']}")
                    break
                if r["turns"] < turns:
                    r["evidence"] = summary + f". Watch incomplete ({turns} planned)"
                    continue
                issue = r["first_wrong"]
                if walk and not r["back"]:
                    r.update(outcome="inconclusive", evidence=summary + ". No verified walk out and back")
                elif (blocked or len(wrong_turns) < 2 or rejected_at != s["positions"]
                      or s["phase"] != "outbound" or s["owner"] != "local"):
                    reason = ", ".join(sorted(blocked)) or "no repeated outbound rollback established"
                    r.update(outcome="inconclusive", evidence=summary + ". " + reason)
                else:
                    evidence = (summary + f". First at {issue['turn']}, exit {issue['wrong_omts'][0]} "
                                f"missed {WATCH}, restored {issue['after']['positions']}")
                    finding = dict(case=mode, signature="scout-wrong-watch-exit-rollback",
                                   expected="Both scouts reach their assigned lookout",
                                   actions=["walk across the map boundary and back" if walk else
                                            "hold the player still", f"observe {turns} advancing turns"],
                                   turn=issue["turn"], before=issue["before"], after=issue["after"],
                                   exit=issue["exit"], evidence=evidence, related=True,
                                   check={"path": ["arrived"], "op": "equals", "value": True})
                    r.update(outcome="fail", evidence=evidence, findings=[finding])
                break
    except (OSError, ValueError, TypeError, KeyError) as e:
        r.update(outcome="interrupted", evidence=f"{r['turns']} turns observed. {e}")
    r["sample"] = {"before": begin, "after": r["arrival"] if r["outcome"] == "pass" else last}
    return r


def intervention(path, original):
    """Diagnose a later approach from the last fully observed stationary frame."""
    def from_boundary():
        rows = _rows(path)
        for row in rows:
            if row["event"] == "frame" and row["turn"] == original["last"]["turn"]:
                if _sample(row) != original["last"]:
                    raise ValueError("Stationary boundary changed")
                yield row
                yield from rows
                return

    if original["outcome"] != "fail" or original["mode"] != "stationary":
        return {"outcome": "inconclusive", "evidence": "No completed stationary stall"}
    return _watch(from_boundary(), "walk", original["turns"], "frame")


def _frames(path):
    site = None
    for row in _rows(path):
        if site is None:
            start = _start(row)
            site = start["site"]
            yield start
        elif row["event"] == "frame":
            yield _sample(row, site)
        elif row["event"] not in ("departure", "exit", "rollback"):
            raise ValueError(f"Unexpected {row['event']} in comparison")
    if site is None:
        raise ValueError("Empty trace")


def compare(base, other):
    """Report the first player or party divergence, and when the scout evidence differs."""
    from itertools import zip_longest

    result = dict(matched_start=False, first_difference=None, first_scout_difference=None)
    try:
        for index, (left, right) in enumerate(zip_longest(_frames(base), _frames(other))):
            if not left or not right:
                if not result["first_difference"]:
                    result.update(first_difference="length", left=left, right=right)
                break
            fields = _diff(left, right)
            if fields and not result["first_difference"]:
                result.update(first_difference=fields, turn=left["turn"], left=left, right=right)
            if index == 0:
                if fields:
                    break
                result["matched_start"] = True
            if left["turn"] != right["turn"]:
                break
            party_fields = [k for k in fields if k not in ("player", "origin", "sites")]
            if party_fields:
                result["first_scout_difference"] = dict(turn=left["turn"], fields=party_fields)
                break
    except (OSError, ValueError, TypeError, KeyError) as e:
        result["error"] = str(e)
    return result


def reload_result(before, after, *, exit_code):
    report = {"outcome": "fail", "exit_code": exit_code, "sample": {}}
    try:
        start, loaded = before, after
        report.update(camps_before=len(start["sites"]), camps_after=len(loaded["sites"]),
                      sites_before=start["sites"], sites_after=loaded["sites"])
        if start["event"] == "saving":
            report["sample"]["before"] = _sample(start)
            if not _arrived(report["sample"]["before"]):
                raise ValueError("Both scouts must physically reach the lookout before this reload")
        else:
            report["sample"]["before"] = _start(start)
        report["sample"]["after"] = _sample(loaded, report["sample"]["before"]["site"])
        mismatch = _diff(report["sample"]["before"], report["sample"]["after"])
        if loaded["event"] != "reload":
            mismatch.append("reload marker")
        if exit_code:
            mismatch.append(f"native status {exit_code}")
        if mismatch:
            report["evidence"] = "Reload changed " + ", ".join(mismatch)
        else:
            report.update(outcome="pass", evidence="Verified camps, player, actors and mission after reload")
    except (ValueError, KeyError, TypeError) as e:
        report["evidence"] = f"Reload could not be verified: {e}"
    return report


def _native(directory, profile, binary, mode, skip_data_check, debug_bystanders):
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("CAOL_", "OPENCLAW_", "CATA_", "LLM_"))}
    trace = directory / f"{mode}.jsonl"
    env.update(CAOL_FACTORY_SCOUT_MODE=mode, OPENCLAW_FACTORY_SCOUT_TRACE=str(trace))
    if debug_bystanders:
        env["CAOL_FACTORY_SCOUT_DEBUG_BYSTANDERS"] = "1"
    tag = "[factory_scout_verify]" if mode == "verify" else "[factory_scout]"
    args = [str(binary), tag, "--user-dir", str(profile) + os.sep, "--rng-seed", "67",
            "--drop-world", "--use-colour", "no"]
    if skip_data_check:
        args += ["--option_overrides", "SKIP_VERIFICATION:true"]
    with (directory / f"{mode}.log").open("xb") as log:
        proc = subprocess.run(args, cwd=ROOT, env=env, stdout=log, stderr=subprocess.STDOUT)
    return proc.returncode, trace


def native(destination, binary, mode, skip_data_check=False, debug_bystanders=False):
    """Only create fresh test profiles. Verification reads a private copy."""
    directory = Path(destination).absolute()
    binary = Path(binary).resolve(strict=True)
    directory.mkdir(mode=0o700, parents=True)
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        profile = Path(tmp) / "game"
        code, trace = _native(directory, profile, binary, mode, skip_data_check, debug_bystanders)
        interventions = []
        if debug_bystanders:
            with (directory / f"{mode}.log").open(encoding="utf-8", errors="replace") as log:
                interventions = [line.strip() for line in log if line.startswith("FACTORY_SCOUT_DEBUG ")]
            if len(interventions) != 2 or not all(f" id={i} " in line and "dead=1 gameplay_credit=0" in line
                                                  for i, line in enumerate(interventions, 2)):
                return dict(outcome="interrupted", evidence="Missing native debug intervention receipts",
                            setup_interventions=interventions, native_exit=code)
        if mode in ("stationary", "walk", "move-after"):
            result = observe(trace, "walk" if mode == "walk" else "stationary")
            result["setup_interventions"] = interventions
            result["native_exit"] = code
            if mode == "move-after" and result["outcome"] == "fail":
                result["intervention"] = intervention(trace, result)
                if code:
                    result["intervention"].update(outcome="interrupted", findings=[],
                                                  evidence=f"Native intervention exited {code}")
            elif code:
                result.update(outcome="interrupted", findings=[], evidence=f"Native test exited {code}")
            return result
        rows = list(_rows(trace)) if trace.exists() else []
        if mode == "reload-arrival":
            saving = [r for r in rows if r["event"] == "saving"]
            return dict(reload_result(saving[0] if len(saving) == 1 else {}, rows[-1] if rows else {},
                                      exit_code=code), setup_interventions=interventions)
        if mode == "reload":
            return dict(reload_result(rows[0] if rows else {}, rows[-1] if rows else {}, exit_code=code),
                        setup_interventions=interventions)
        if code or len(rows) != 1:
            return dict(outcome="interrupted", evidence=f"Export exited {code} with {len(rows)} rows")
        _start(rows[0])
        world, = (p for p in (profile / "save").iterdir() if (p / "worldoptions.json").is_file())
        verify = Path(tmp) / "verify"
        copy = verify / "save" / WORLD
        shutil.copytree(world, copy)
        code, loaded = _native(directory, verify, binary, "verify", skip_data_check, debug_bystanders)
        after = list(_rows(loaded)) if loaded.exists() else []
        result = reload_result(rows[0], after[0] if len(after) == 1 else {}, exit_code=code)
        result["setup_interventions"] = interventions
        if result["outcome"] == "pass":
            path = directory / WORLD
            world.rename(path)
            result["world"] = str(path)
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    watch = sub.add_parser("observe")
    watch.add_argument("trace", type=Path)
    watch.add_argument("--mode", choices=("stationary", "walk", "scout_walk"), default="stationary")
    watch.add_argument("--turns", type=int, default=600)
    comparison = sub.add_parser("compare")
    comparison.add_argument("base", type=Path)
    comparison.add_argument("other", type=Path)
    for name in ("prepare", "calibrate"):
        p = sub.add_parser(name)
        p.add_argument("directory", type=Path, help="new private directory")
        p.add_argument("--binary", type=Path, required=True, help="instrumented cata_test")
        p.add_argument("--debug-bystanders", action="store_true",
                       help="debug kill only unrelated NPCs Tilda and Casey during fresh fixture setup")
        p.add_argument("--skip-data-check", action="store_true",
                       help="skip startup JSON definition checks only. Save integrity checks still run")
        if name == "calibrate":
            p.add_argument("--mode", choices=("stationary", "walk", "move-after", "reload", "reload-arrival"), required=True)
    args = parser.parse_args()
    if args.command == "observe":
        result = observe(args.trace, args.mode, args.turns)
    elif args.command == "compare":
        result = compare(args.base, args.other)
    else:
        mode = "export" if args.command == "prepare" else args.mode
        result = native(args.directory, args.binary, mode, args.skip_data_check, args.debug_bystanders)
        result["skipped_data_check"] = args.skip_data_check
        result["mode"] = mode
    print(json.dumps(result, sort_keys=True))
    if args.command == "prepare" and result["outcome"] != "pass":
        raise SystemExit(1)


if __name__ == "__main__":
    main()
