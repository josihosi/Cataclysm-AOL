"""Seeded Catch campaigns. A shard can be resumed safely, even after a timeout."""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import sys
import tempfile
import time
import xml.etree.ElementTree as ET

import psutil

from monitor import Limit, Watch, digest, write_json

HERE = Path(__file__).resolve().parent
CASES = json.loads((HERE / "cases.json").read_text())
PLAN = hashlib.sha256((HERE / "cases.json").read_bytes().replace(b"\r\n", b"\n")).hexdigest()
TIMEOUT = 600

# Protect the selectors and the actual Catch implementations that exercise them.
# A green replacement with fewer checks is not an approved change to coverage.
FIXTURES = (
    "bandit_live_world_natural_test.cpp", "bandit_live_world_test.cpp",
    "behavior_test.cpp", "bubble_edge.inc", "bubble_long.inc", "bubble_radio.inc",
    "faction_camp_test.cpp", "firestarter_activity_test.cpp", "hostile_boundary_test.cpp",
    "modify_morale_test.cpp", "npc_attack_test.cpp", "npc_test.cpp", "recipe_steps_test.cpp",
    "swim_under_test.cpp", "vehicle_efficiency_test.cpp", "weary_test.cpp",
)


def fixtures(root):
    h = hashlib.sha256()
    for name in FIXTURES:
        contents = (Path(root) / "tests" / name).read_bytes().replace(b"\r\n", b"\n")
        h.update(name.encode() + b"\0" + contents + b"\0")
    return h.hexdigest()


def check(ok, reason):
    if not ok:
        raise ValueError(reason)


def parse_result(path, code, test):
    if not path.is_file():
        return "error", f"no Catch report (exit {code})", 0
    root = ET.parse(path).getroot()
    cases = list(root.iter("TestCase"))
    if len(cases) != 1 or (not test.startswith("[") and cases[0].get("name") != test):
        return "error", f"expected one test matching {test!r}, got {len(cases)}", 0
    case = cases[0]
    totals = root.find("OverallResults")
    assertions = int(totals.get("successes")) + int(totals.get("failures"))
    if code == 0 and assertions and totals.get("failures") == "0" and case.find("OverallResult").get("success") == "true":
        return "pass", "", assertions
    errors = [v for v in case.iter() if v.tag in ("FatalErrorCondition", "Failure", "Exception")
              or (v.tag == "Expression" and v.get("success") == "false")]
    if not errors:
        return "error", f"no confirmed assertion outcome (exit {code})", assertions
    err = errors[0]
    reason = " ".join((err.findtext("Original") or err.text or err.tag).split())
    info = [s.text for s in case.iter("Info") if s.text]
    if info:
        reason += " | " + " ".join(info[-1].split())[:220]
    return "failed", f"{Path(err.get('filename', '')).name}:{err.get('line')} {reason}"[:360], assertions


def identity(commit, binary, case):
    return dict(commit=commit, binary=binary, plan=PLAN, case=case, run=os.getenv("GITHUB_RUN_ID", "local"))


def execute(root, dest, case, commit, binary, queued, timeout):
    path = dest / (case["id"] + ".json")
    row = identity(commit, binary, case)
    if path.exists():
        previous = json.loads(path.read_text())
        check(all(previous.get(k) == v for k, v in row.items()), f"stale checkpoint {path}")
        if previous.get("outcome") in ("pass", "failed"):
            return previous
        row["retries"] = previous.get("retries", 0) + 1
        row["previous"] = previous.get("reason", previous.get("outcome"))
    started = time.monotonic()
    stamp = time.time()
    row.update(outcome="interrupted", queue_s=round(started-queued, 4), started=stamp,
               reproduce=f"python3 tools/release_qualification/campaign.py --only {case['id']}"
                         f" --commit {commit} --binary-sha {binary} --out NEW_DIRECTORY")
    write_json(path, row)
    extra = {}
    if "setup" in case:
        extra["CAOL_BUBBLE_CASE"] = str(case["setup"])
    try:
        # Same command/seed contract as tests/overmap_ai_seed_campaign.py. Request
        # Catch XML too, so a deleted selector or an empty run cannot pass.
        with tempfile.TemporaryDirectory(prefix="world-") as tmp:
            profile = Path(tmp).resolve()
            xml = profile / "catch.xml"
            argv = [root / "tests/cata_test", case["test"], "--rng-seed", case["seed"],
                    "--user-dir", profile, "--drop-world", "--reporter", "xml", "--out", xml]
            log = profile / "output"
            with Watch(argv, root, profile, log, seconds=timeout, extra=extra) as process:
                row["resources"] = process.stats
                code = process.wait()
            status, diagnostic, count = parse_result(xml, code, case["test"])
            row.update(exit=code, outcome=status, reason=diagnostic, assertions=count)
            if status != "pass":
                with log.open("rb") as stream:
                    stream.seek(max(0, log.stat().st_size-650))
                    row["tail"] = stream.read().decode(errors="replace")
    except Limit as exc:
        row.update(outcome="timeout" if str(exc) == "timeout" else "limit", reason=str(exc))
    except Exception as exc:
        row.update(outcome="error", reason=str(exc)[:360])
    finally:
        row.update(duration_s=round(time.monotonic()-started, 4), ended=time.time())
        write_json(path, row)
    print(case["id"], row["outcome"], row["duration_s"], row["reason"], flush=True)
    return row


def verify(rows, expected, commit, binary):
    plan = {case["id"]: case for case in expected}
    seen = set()
    check(len(plan) == len(expected) and plan, "duplicate or empty test plan")
    for row in rows:
        key = row["case"]["id"]
        check(key in plan and key not in seen, f"extra or duplicate case {key}")
        seen.add(key)
        for k, v in identity(commit, binary, plan[key]).items():
            check(row[k] == v, f"{key}: wrong {k}")
    check(seen == set(plan), "missing " + ", ".join(sorted(set(plan)-seen)))


def overlap(rows):
    events = [(r["started"], 1) for r in rows] + [(r["ended"], -1) for r in rows]
    active = peak = 0
    for _, delta in sorted(events):
        active += delta
        peak = max(active, peak)
    return peak


def run(root, out, commit, binary, plan, jobs, timeout):
    start = time.monotonic()
    check(re.fullmatch(r"[a-f0-9]{40}", commit), "expected full Git SHA")
    check(digest(root / "tests/cata_test") == binary, "unexpected native binary")
    sources = fixtures(root)
    checkpoint = out / "cases"
    checkpoint.mkdir(parents=True, exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        futures = [pool.submit(execute, root, checkpoint, c, commit, binary, start, timeout) for c in plan]
        rows = [f.result() for f in futures]
    check({f.stem for f in checkpoint.glob("*.json")} == {c["id"] for c in plan}, "unexpected checkpoint set")
    verify(rows, plan, commit, binary)
    check(digest(root / "tests/cata_test") == binary, "native binary changed")
    check(fixtures(root) == sources, "native test sources changed")
    result = dict(commit=commit, binary=binary, plan=PLAN, fixtures=sources, rows=rows, concurrency=jobs,
                  peak_overlap=overlap(rows), duration_s=round(time.monotonic()-start, 3),
                  machine=platform.platform(), cpu_count=os.cpu_count(), memory=psutil.virtual_memory().total,
                  disk_free=psutil.disk_usage(out).free, usage_credits=None)
    write_json(out / "campaign.json", result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path.cwd())
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--binary-sha", required=True)
    parser.add_argument("--jobs", type=int, default=1, choices=(1, 2, 4, 10))
    parser.add_argument("--paired", action="store_true", help="Collect both versions for a mandatory external verdict")
    parser.add_argument("--timeout", type=float, default=TIMEOUT)
    options = parser.add_mutually_exclusive_group()
    options.add_argument("--quick", action="store_true")
    options.add_argument("--only", nargs="+", choices=[c["id"] for c in CASES])
    args = parser.parse_args()
    plan = [c for c in CASES if (not args.quick or c.get("quick")) and (not args.only or c["id"] in args.only)]
    result = run(args.root.resolve(), args.out.resolve(), args.commit, args.binary_sha, plan, args.jobs, args.timeout)
    if args.paired:
        return int(any(r["outcome"] not in ("pass", "failed") for r in result["rows"]))
    return int(any(r["outcome"] != "pass" for r in result["rows"]))


if __name__ == "__main__":
    sys.exit(main())
