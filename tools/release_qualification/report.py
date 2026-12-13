"""Independent, fail-closed collector for a single manual master rehearsal."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import statistics
import sys

import campaign
from game import require
from monitor import MIB, digest, write_json
from package import IDLE, REFERENCE, REPEATS

SYSTEMS = tuple(REFERENCE["assets"])
EXTENSIONS = {"linux": "tar.gz", "macos": "dmg", "windows": "zip"}
SIDES = ("stable", "candidate")


def policy():
    """Only an independently stored, reviewed hash can enable a Ship verdict."""
    h = hashlib.sha256()
    for path in sorted([*(p for p in campaign.HERE.iterdir() if p.suffix in (".py", ".json", ".txt")),
                        campaign.HERE.parent / "openclaw_harness/verify_release_asset.py",
                        *(campaign.HERE.parents[1] / ".github/workflows" / n for n in
                          ("release.yml", "qualification.yml", "codeql-analysis.yml"))]):
        h.update(path.name.encode() + b"\0" + path.read_bytes().replace(b"\r\n", b"\n") + b"\0")
    return h.hexdigest()


def sha(value):
    return isinstance(value, str) and re.fullmatch("[a-f0-9]{64}", value)


def read(path):
    require(path.is_file() and path.stat().st_size < 4*MIB, f"missing or oversized {path.name}")
    return json.loads(path.read_text(encoding="utf-8"))


def resource(record):
    for key in ("cpu_s", "written", "peak_rss", "peak_disk", "samples", "elapsed_s"):
        value = record[key]
        require(type(value) in (float, int) and math.isfinite(value) and value >= 0, "invalid " + key)
    require(record["samples"] and record["peak_rss"] and record["elapsed_s"], "empty process sample")
    for key in ("unavailable", "network", "unexpected_helpers", "leftovers"):
        require(record[key] == [], f"{key} {record[key]}")


def native(root, report):
    groups = {}
    for side in SIDES:
        folder = root / ("native-" + side)
        build, batch = read(folder / "build.json"), read(folder / "campaign.json")
        rev = REFERENCE["commit"] if side == "stable" else report["commit"]
        require(build["status"] == "pass" and rev == build["commit"] == batch["commit"], "build identity")
        expected = "stable" if rev == REFERENCE["commit"] else "candidate"
        if batch.get("fixtures") != REFERENCE["fixtures"][expected]:
            report["missing"].append(f"{side} native test sources changed or absent, review fixture digest")
        binary = build["binary"]
        require(sha(binary) and batch["binary"] == binary and batch["plan"] == campaign.PLAN, "binary/plan mismatch")
        campaign.verify(batch["rows"], campaign.CASES, rev, binary)
        groups[side] = {r["case"]["id"]: r for r in batch["rows"]}
        report["native"][side] = dict(commit=rev, binary=binary, cases=len(groups[side]),
                                      build_s=build["duration_s"], elapsed_s=batch["duration_s"],
                                      peak_overlap=batch["peak_overlap"])
    for case in campaign.CASES:
        key = case["id"]
        stable, new = (groups[s][key] for s in SIDES)
        for side, row in zip(SIDES, (stable, new)):
            label = f"{side} {key}"
            if row["outcome"] not in ("pass", "failed"):
                report["missing"].append(f"{label} {row['outcome']} {row.get('reason', '')}")
                continue
            resource(row["resources"])
            require(row["assertions"] > 0 and bool(row["exit"] == 0) == (row["outcome"] == "pass"),
                    f"{label} inconsistent Catch result")
        reviewed = {"edge-1280": "loaded == sites", "edge-4224": "arrived", "radio-0": "arrival-timeout",
                    "radio-2": "same-turn-travel-after-load", "radio-6": "same-turn-travel-after-load"}
        if stable["outcome"] == "failed" and (key not in reviewed or reviewed[key] not in stable["reason"]):
            report["missing"].append(f"{key} unreviewed baseline failure")
        if new["outcome"] == "failed":
            def signature(item):
                return re.sub(r":\d+ ", " ", item["reason"], count=1)
            same = stable["outcome"] == "failed" and signature(new) == signature(stable)
            report["known" if same else "regressions"].append(f"{key} {new['reason']}")
        elif stable["outcome"] == "failed" and new["outcome"] == "pass":
            report["resolved"].append(key)
        elif stable["outcome"] == new["outcome"] == "pass" and new["assertions"] < stable["assertions"]:
            report["missing"].append(f"{key} assertion count fell, review coverage")
        if new["outcome"] == stable["outcome"] == "pass":
            a, b = stable["resources"], new["resources"]
            for field, slack in (("written", 64*MIB), ("peak_rss", 512*MIB), ("cpu_s", 60)):
                if b[field] > 2*a[field] + slack:
                    report["regressions"].append(f"{key} {field} {a[field]} -> {b[field]}")


def trial_values(trial, binary):
    require(trial["status"] == "pass" and trial["seed"] == 67 and sha(trial["initial"])
            and trial["binary"] == binary, "invalid trial")
    play, reload = trial["play"], trial["reload"]
    for phase in (play, reload):
        resource(phase["process"])
        require(phase["clean_exit"] is True and phase["save_size"] > 0 and phase["save_bytes"] >= 0
                and phase["saved_turn"] >= phase["turn"] + phase["played_turns"], "invalid save/exit")
    require(play["idle_s"] == IDLE and play["process"]["elapsed_s"] >= IDLE and play["played_turns"] >= 63
            and reload["turn"] == play["saved_turn"] and reload["played_turns"] >= 1, "wrong play or reload")
    phases = (play, reload)
    return dict(writes=sum(p["process"]["written"] for p in phases), idle=play["idle_bytes"],
                save=reload["save_size"], cpu=sum(p["process"]["cpu_s"] for p in phases),
                log=sum(p["log_growth"] for p in phases), rss=max(p["process"]["peak_rss"] for p in phases),
                disk=max(p["process"]["peak_disk"] for p in phases),
                slow=sum(p["slow_turns"] for p in phases), max_action=max(p["max_action_s"] for p in phases))


def package(root, system, report):
    name = f"caol_master-rehearsal_{report['build']}_{system}.{EXTENSIONS[system]}"
    folder = root / ("release-" + system)
    require(list(folder.iterdir()) == [folder / name], f"expected exactly {name}")
    actual = digest(folder / name)
    report["assets"][system] = dict(name=name, sha256=actual)
    data = read(root / ("qa-" + system) / f"{system}.json")
    require(data["sha256"] == actual and data["asset"] == name and data["system"] == system
            and data["commit"] == report["commit"] and data["build"] == report["build"]
            and data["run"] == report["run"], "wrong package or run")
    require(data["baseline"] == REFERENCE["assets"][system]["sha256"], "reference changed")
    if data.get("error"):
        raise ValueError(data["error"])
    require(data["mode"] == "full" and data["inventory_unchanged"] is True, "incomplete host checks")
    if system == "macos":
        before, after = (data["checks"][side]["trust"] for side in SIDES)
        require(isinstance(before, list) and isinstance(after, list), "missing macOS trust diagnostics")
        report["macos_trust"] = dict(stable=before, candidate=after)
        report["regressions"].extend("macOS " + item for item in after if item not in before)
    starts = set()
    trials = set()
    stats = {}
    stable_errors = set()
    for side in SIDES:
        batch = data["checks"][side]
        expected = REFERENCE if side == "stable" else report
        v = batch["version"]
        require(v["build type"] == system and v["target branch"] == "master"
                and v["commit sha"] == expected["commit"] and v["build number"] == expected["build"]
                and sha(batch["binary"]), "version mismatch")
        require(len(batch["trials"]) == REPEATS, f"incomplete {side} repetitions")
        resource(batch["setup"])
        samples = []
        for i, t in enumerate(batch["trials"]):
            if t["status"] != "pass":
                error = t.get("error", "")
                message = f"{system} {side} run {i+1} {error}"
                if side == "stable":
                    stable_errors.add(error)
                    report["missing"].append(message)
                elif error in stable_errors:
                    report["missing"].append(message + " (also on stable)")
                else:
                    report["regressions"].append(message)
                continue
            require(re.fullmatch("[0-9a-f]{32}", t["id"]) and t["id"] not in trials,
                    "missing or duplicate trial")
            trials.add(t["id"])
            samples.append(trial_values(t, batch["binary"]))
            starts.add((t["initial"], t["play"]["turn"]))
        if len(samples) == REPEATS:
            stats[side] = {k: sorted(sample[k] for sample in samples) for k in samples[0]}
            stats[side].update(setup=[batch["setup"]["written"]], cache=[batch["cache_growth"]])
    if len(stats) != 2:
        return
    require(len(starts) == 1 and data["status"] == "pass", "save identity or package status")
    report["metrics"][system] = stats
    for field, slack in (("setup", 64*MIB), ("cache", 64*MIB), ("writes", 64*MIB), ("idle", MIB), ("save", 32*MIB), ("log", 4*MIB),
                         ("rss", 512*MIB), ("disk", 64*MIB), ("cpu", 60), ("slow", 5), ("max_action", 10)):
        a, b = (statistics.median(stats[s][field]) for s in SIDES)
        if b > 2*a + slack:
            report["regressions"].append(f"{system} {field} {a:g} -> {b:g}")


def collect(root, commit, build, jobs, approved):
    report = dict(commit=commit, build=build, run=os.getenv("GITHUB_RUN_ID", "local"),
                  control=os.getenv("GITHUB_SHA", ""), policy=policy(), baseline=REFERENCE["commit"],
                  assets={}, metrics={}, native={}, regressions=[], known=[], missing=[], resolved=[], jobs=jobs)
    if not re.fullmatch("[0-9a-f]{40}", commit) or not re.fullmatch(r"\d{4}-\d\d-\d\d-\d{4}", build):
        report["missing"].append("invalid master metadata")
    if report["control"] != commit or os.getenv("GITHUB_REF", "refs/heads/master") != "refs/heads/master":
        report["missing"].append("diagnostic run only, dispatch from the same master head to qualify")
    if report["policy"] != approved:
        report["missing"].append("qualification policy not independently approved")
    for job in ("release", "builds", "qualification"):
        if jobs.get(job) != "success":
            report["missing"].append(job + " job " + str(jobs.get(job, "missing")))
    for name in ("native", *SYSTEMS):
        try:
            if name == "native":
                native(root, report)
            else:
                package(root, name, report)
        except (ValueError, KeyError, TypeError, IndexError, OSError, AttributeError) as exc:
            report["missing"].append(f"{name} {str(exc)[:280]}")
    report["verdict"] = "Incomplete" if report["missing"] else "Hold" if report["regressions"] else "Ship"
    return report


def markdown(r):
    lines = [f"# {r['verdict']} · CAOL {r['build']}", f"Master candidate \x60{r['commit']}\x60 vs v3.0.1.",
             f"Run {r['run']} · elapsed {r.get('minutes', '?')} min · runner minutes {r.get('runner_minutes', '?')}"
             " · billed cost and credits unavailable.",
             "", "| Package | SHA-256 | First setup MiB | Play and reload writes MiB | Idle bytes |",
             "|---|---|---|---|---|"]
    for system in SYSTEMS:
        checksum = r["assets"].get(system, {}).get("sha256", "missing")
        metrics = r["metrics"].get(system)

        def bounds(key, unit):
            if not metrics:
                return "missing"
            return " → ".join("–".join(f"{n/unit:.2f}" for n in metrics[s][key]) for s in SIDES)
        lines.append(f"| {system} | \x60{checksum}\x60 | {bounds('setup', MIB)} | {bounds('writes', MIB)} | {bounds('idle', 1)} |")
    if r["metrics"]:
        lines += ["", "Ranges show stable → candidate. Median changes below are candidate minus stable.",
                  "", "| Package | CPU s | Peak RSS MiB | Peak profile MiB | Save KiB | Log KiB | Slow turns |",
                  "|---|---:|---:|---:|---:|---:|---:|"]
        for system, sides in r["metrics"].items():
            changes = []
            for key, unit in (("cpu", 1), ("rss", MIB), ("disk", MIB), ("save", 1024), ("log", 1024), ("slow", 1)):
                old, new = (statistics.median(sides[s][key]) for s in SIDES)
                changes.append(f"{(new-old)/unit:+.2f}")
            lines.append("| " + " | ".join([system] + changes) + " |")
    if r.get("macos_trust", {}).get("candidate"):
        notes = r["macos_trust"]["candidate"]
        lines.append("\n**macOS distribution limitations** — " + ". ".join(notes) + ".")
    for key, title in (("regressions", "New failures"), ("known", "Also on stable"),
                       ("resolved", "Stable failures now passing"), ("missing", "Incomplete checks")):
        values = r[key]
        if values:
            lines.append(f"\n**{title} ({len(values)})**")
            for item in values[:5]:
                safe = " ".join(item.split()).replace("<", "&lt;").replace(">", "&gt;").replace("\x60", "'")
                lines.append(f"- {safe[:185]}")
            if len(values) > 5:
                lines.append("- See report.json for the remaining items.")
    lines.extend(["", f"Native Linux simulation · {len(campaign.CASES)} expected cases per revision. "
                  "Use the case ID and reproduce command in native-candidate/campaign.json.",
                  "Replay an archive with tools/release_qualification/package.py and the build above. "
                  "Two runs per version include ten minutes idle each, timed play and a fresh-process reload.",
                  "GitHub-hosted runners only. Cloud pilot, live sign-in, physical SSD wear and interactive GPU checks excluded.",
                  "A Ship result still requires explicit approval of these hashes."])
    return "\n".join(lines)+"\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--build")
    parser.add_argument("--overnight", action="store_true")
    args = parser.parse_args()
    if args.overnight:
        r = dict(commit=args.commit, missing=[], native={}, regressions=[], known=[], resolved=[])
        if os.environ.get("CAOL_QUALIFICATION_SHA256") != policy():
            r["missing"].append("qualification policy not independently approved")
        native(args.root, r)
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as f:
            print("### Overnight dev comparison", args.commit, file=f)
            print("No package or publication verdict in this run.", file=f)
            for k in ("regressions", "missing", "known", "resolved"):
                print(f"- {k} {json.dumps(r[k])}", file=f)
        return int(bool(r["missing"] or r["regressions"]))
    if not args.build:
        args.build = ""
    jobs = {k: v["result"] for k, v in json.loads(os.environ["QA_JOBS"]).items()}
    report = collect(args.root, args.commit, args.build, jobs, os.getenv("CAOL_QUALIFICATION_SHA256"))
    if Path("timing.json").exists():
        timeline = read(Path("timing.json"))
        report.update(minutes=timeline.get("minutes"), runner_minutes=timeline.get("runner_minutes"))
    write_json("report.json", report)
    summary = markdown(report)
    Path("report.md").write_text(summary, encoding="utf-8")
    print(summary)
    if os.getenv("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as f:
            f.write(summary)
    return int(report["verdict"] != "Ship")


if __name__ == "__main__":
    sys.exit(main())
