"""Compare the actual native asset with the pinned previous release, in fresh profiles."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import sys
import tempfile
import time
import urllib.request

import psutil

import game
from game import require
from monitor import MIB, digest, tree_size, write_json

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "openclaw_harness"))
import verify_release_asset as assets  # noqa: E402

REFERENCE = json.loads((HERE / "reference.json").read_text())
IDLE = 600
REPEATS = 2


def download(target, spec):
    url = f"https://github.com/josihosi/Cataclysm-AOL/releases/download/{REFERENCE['tag']}/{spec['file']}"
    with urllib.request.urlopen(url, timeout=90) as stream, target.open("xb") as out:
        while chunk := stream.read(MIB):
            require(out.tell() + len(chunk) <= 1024*MIB, "reference archive too large")
            out.write(chunk)


def unpack(asset, root, system, commit, build, result):
    root.mkdir()
    if system == "windows":
        assets.safe_extract_zip(asset, root)
    elif system == "linux":
        assets.safe_extract_tar(asset, root)
    else:
        assets.verify_dmg(asset)
        mount = assets.mount_dmg(asset)
        try:
            app = assets.copy_macos_app_from_dmg(Path(mount), root)
        finally:
            assets.detach_dmg(mount)
    folder = assets.find_harness_script(root).parents[2]
    exe = folder / ("cataclysm-tiles.exe" if system == "windows" else "cataclysm-tiles")
    result["version"] = assets.require_version_metadata(folder, system, "master", build, commit)
    assets.require_game_binary_version(exe, folder, commit)
    if system == "macos":
        result["trust"] = assets.require_macos_bundle(app, folder)["limitations"]
    result["binary"] = digest(exe)
    return exe


def installations():
    """Detect persistent changes at the usual installation / autostart locations."""
    paths = ["/etc/systemd/system", "/usr/local/bin", "/etc/init.d", "/etc/cron.d",
             "/Library/LaunchAgents", "/Library/LaunchDaemons", "/Applications",
             "~/Library/LaunchAgents", "~/.config/autostart", "~/.config/systemd/user",
             "~/.local/bin"]
    changes = {}
    if sys.platform == "win32":
        import winreg
        paths = [os.environ[k] + r"\Microsoft\Windows\Start Menu\Programs\Startup"
                 for k in ("ProgramData", "APPDATA") if k in os.environ]
        paths += [os.environ[k] for k in ("ProgramFiles", "ProgramFiles(x86)") if k in os.environ]
        changes["services"] = sorted(s.name() for s in psutil.win_service_iter())
        for hive in (winreg.HKEY_CURRENT_USER, winreg.HKEY_LOCAL_MACHINE):
            for key in ("Run", "RunOnce", "Uninstall"):
                try:
                    with winreg.OpenKey(hive, r"Software\Microsoft\Windows\CurrentVersion" + "\\" + key) as h:
                        changes[str(hive) + key] = winreg.QueryInfoKey(h)
                except FileNotFoundError:
                    pass
    for name in paths:
        path = Path(name).expanduser()
        if path.is_dir():
            changes[name] = sorted((p.name, p.lstat().st_mtime_ns if not p.is_dir() else 0)
                                   for p in path.iterdir())
    return hashlib.sha256(repr(sorted(changes.items())).encode()).hexdigest()


def run(args, root, result):
    system = args.system
    assets.require_native_release_platform(system)
    spec = REFERENCE["assets"][system]
    require(shutil.disk_usage(root).free > 5*1024*MIB, "need 5 GiB free before extracting")
    original = args.baseline
    if not original:
        original = root / spec["file"]
        download(original, spec)
    require(digest(original) == spec["sha256"], "reference hash differs from pinned release")
    result.update(asset=args.asset.name, sha256=digest(args.asset), baseline=spec["sha256"],
                  idle_s=args.idle, settings=("private SDL keyboard" if system == "windows" else "SDL dummy") +
                  ", software, English, sound off, offline API without key",
                  machine=platform.platform(), cpu_count=os.cpu_count(), memory=psutil.virtual_memory().total,
                  mode="full" if args.idle == IDLE else "diagnostic", checks={})
    before = installations()
    seed = None
    for side, source, rev, build in [
        ("stable", original, REFERENCE["commit"], REFERENCE["build"]),
        ("candidate", args.asset, args.commit, args.build),
    ]:
        evidence = {"trials": []}
        result["checks"][side] = evidence
        exe = unpack(source, root / side, system, rev, build, evidence)
        # Data caches live in the installation. Prime both fresh installations
        # identically, then exercise the exact same old world on both.
        stage = root / (side + "-setup")
        stage.mkdir()
        cache = exe.parent / "data" / "cache"
        initial_cache = tree_size(cache)
        created, evidence["setup"] = game.generate(exe, stage)
        evidence["cache_growth"] = tree_size(cache) - initial_cache
        if side == "stable":
            seed = created
        require(seed is not None, "reference save missing")
        for i in range(REPEATS):
            trial = {}
            evidence["trials"].append(trial)
            print(f"{side} pass {i+1} ({args.idle}s idle)", flush=True)
            folder = root / f"{side}{i}"
            try:
                game.trial(exe, seed, folder, args.idle, trial)
            except Exception as exc:
                trial.update(status="failed", error=str(exc)[:400])
                print(f"{side} failed: {exc}", flush=True)
                # Repeated safety violations should not be retried.
                if isinstance(exc, game.Limit):
                    raise
            finally:
                write_json(args.result, result)
        require(installations() == before, "installation/startup inventory changed during test")
        require(digest(exe) == evidence["binary"], "package binary changed during play")
    require(result["sha256"] == digest(args.asset), "archive changed during run")
    result["inventory_unchanged"] = True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--system", choices=REFERENCE["assets"], required=True)
    parser.add_argument("--asset", type=Path, required=True)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--build", required=True)
    parser.add_argument("--baseline", type=Path, help="Local copy of the exact pinned asset")
    parser.add_argument("--result", type=Path, required=True)
    parser.add_argument("--idle", type=int, default=IDLE, choices=range(IDLE+1), metavar="SECONDS",
                        help="Shorter diagnostic runs are ineligible for promotion")
    args = parser.parse_args()
    start = time.monotonic()
    report = dict(system=args.system, commit=args.commit, build=args.build, status="incomplete",
                  run=os.getenv("GITHUB_RUN_ID", "local"))
    try:
        with tempfile.TemporaryDirectory(prefix="cq") as tmp:
            run(args, Path(tmp).resolve(), report)
        if all(t["status"] == "pass" for s in report["checks"].values() for t in s["trials"]):
            report["status"] = "pass"
        else:
            report["status"] = "failed"
    except Exception as exc:
        report["error"] = str(exc)[:500]
        raise
    finally:
        report["duration_s"] = round(time.monotonic() - start, 2)
        write_json(args.result, report)
    return int(report["status"] != "pass")


if __name__ == "__main__":
    sys.exit(main())
