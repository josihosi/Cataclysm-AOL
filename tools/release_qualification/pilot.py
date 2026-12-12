"""Small, restartable parallelism pilot. Run only on a trusted Linux worker."""
import argparse
import os
from pathlib import Path
import platform
import shutil
import sys
import time

import psutil

import campaign
from game import require
from monitor import digest, write_json
from package import REFERENCE
from report import read


def metrics(data):
    rows = data["rows"]
    return dict(seconds=data["duration_s"], peak_overlap=data["peak_overlap"],
                queue_s=[r["queue_s"] for r in rows], retries=sum(r.get("retries", 0) for r in rows),
                outcomes={r["case"]["id"]: [r["outcome"], r["assertions"]] for r in rows},
                cpu_seconds=sum(r["resources"]["cpu_s"] for r in rows),
                max_worker_rss=max(r["resources"]["peak_rss"] for r in rows),
                writes=sum(r["resources"]["written"] for r in rows))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--build", type=Path, required=True, help="Build receipt from build.py")
    parser.add_argument("--ten", action="store_true", help="Only after confirming allowance for ten workers")
    args = parser.parse_args()
    build = read(args.build)
    commit = REFERENCE["commit"]
    binary = build["binary"]
    require(commit == build["commit"] and build["status"] == "pass", "wrong reference build")
    root, out = Path.cwd(), args.out.resolve()
    out.mkdir(exist_ok=True, parents=True)
    require(not (out/"pilot.json").exists(), "use a fresh directory for new timings")
    require(digest(root/"tests/cata_test") == binary, "unexpected executable")
    tests = [c for c in campaign.CASES if c["id"] in {"move", "eat", "sleep", "fire"}]
    result = dict(commit=commit, binary=binary, machine=platform.platform(), cpu_count=os.cpu_count(),
                  memory=psutil.virtual_memory().total, free=shutil.disk_usage(out).free,
                  credits=None, account_limits=None, queue="local worker admission", batches={})
    batches = result["batches"]
    start = time.monotonic()

    def run(name, jobs, cases, timeout=campaign.TIMEOUT):
        return campaign.run(root, out/name, commit, binary, cases, jobs, timeout)

    for name, jobs in (("serial", 1), ("repeat", 1), ("two", 2), ("four", 4)):
        rows = run(name, jobs, tests)
        batches[name] = m = metrics(rows)
        require(m["outcomes"] == batches["serial"]["outcomes"] and
                all(o == "pass" for o, _ in m["outcomes"].values()), "unstable pilot")
        m["speedup"] = round(batches["serial"]["seconds"]/m["seconds"], 3)
        write_json(out/"pilot.json", result)
    if args.ten:
        require(batches["four"]["peak_overlap"] == 4 and
                12*batches["four"]["max_worker_rss"] < psutil.virtual_memory().available,
                "insufficient measured ten-worker headroom")
        group = campaign.CASES[:10]
        for n in (1, 10):
            batches[f"ten-case-{n}"] = metrics(run(f"ten-case-{n}", n, group))
        require(batches["ten-case-1"]["outcomes"] == batches["ten-case-10"]["outcomes"], "different ten-worker results")
    cases = tests[:2]
    first = run("interrupt", 1, cases[:1])
    cutoff = run("interrupt", 1, cases, .5)
    require(cutoff["rows"][1]["outcome"] == "timeout", "timeout not observed")
    resumed = run("interrupt", 1, cases)
    require(first["rows"][0] == resumed["rows"][0] and resumed["rows"][1]["retries"] == 1
            and all(r["outcome"] == "pass" for r in resumed["rows"]), "checkpoint resume failed")
    result["resumed"] = True
    long = run("long", 1, [c for c in campaign.CASES if c["id"] in {"long-3", "long-7", "day"}])
    result["long"] = metrics(long)
    result["longest_s"] = max((r["duration_s"] for r in long["rows"] if r["outcome"] == "pass"), default=0)
    result["elapsed_s"] = round(time.monotonic()-start, 3)
    write_json(out/"pilot.json", result)
    return int(any(r["outcome"] != "pass" for r in long["rows"]))


if __name__ == "__main__":
    sys.exit(main())
