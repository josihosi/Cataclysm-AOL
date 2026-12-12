"""Build the native runner once from a clean Linux checkout, with a reusable receipt."""
import argparse
import os
from pathlib import Path
import platform
import shutil
import signal
import subprocess
import time

import psutil

from monitor import MIB, clean_env, digest, write_json

FLAGS = ["RELEASE=1", "LOCALIZE=0", "BACKTRACE=0", "TILES=0", "SOUND=0", "PCH=1",
         "ASTYLE=0", "RELEASE_FLAGS=-O1 -Wno-error=maybe-uninitialized"]


def read(*cmd):
    return subprocess.check_output(cmd, text=True).strip()


def build(commit, out, jobs, cache):
    if read("git", "rev-parse", "HEAD") != commit or read("git", "status", "--porcelain", "--untracked-files=no"):
        raise ValueError("use a clean checkout of the exact requested commit")
    if any(Path(p).exists() for p in ("tests/cata_test", "obj", "tests/obj", "cataclysm.a")):
        raise ValueError("use a clean checkout without build products")
    out.mkdir(exist_ok=True, parents=True)
    stats = dict(commit=commit, machine=platform.platform(), cpu_count=os.cpu_count(),
                 memory=psutil.virtual_memory().total, flags=FLAGS, jobs=jobs, compiler=read("g++-13", "--version").splitlines()[0],
                 packages=read("dpkg-query", "-W", "make", "g++-13", "libncurses-dev", "zlib1g-dev").splitlines(),
                 peak_rss=0, min_free=shutil.disk_usage(".").free, status="incomplete")
    env = clean_env(out)
    env.update(CAOL_RELEASE_VERSION=commit[:11])
    flags = [*FLAGS, "COMPILER=g++-13", "CC=gcc-13"]
    stats["flags"] = flags
    if cache:
        flags.append("CCACHE=1")
        env.update(CCACHE_DIR=str(cache.resolve()), CCACHE_MAXSIZE="1G", CCACHE_BASEDIR=str(Path.cwd()))
    start = time.monotonic()
    size = int(read("du", "-sb", ".").split()[0])
    try:
        log = out / "compile.log"
        with log.open("wb") as stream:
            for targets in (["version", "prefix"], [f"-j{jobs}", "tests"]):
                task = subprocess.Popen(["make", *flags, *targets], stdout=stream, stderr=subprocess.STDOUT,
                                        start_new_session=True, env=env)
                try:
                    while task.poll() is None:
                        if time.monotonic() - start > 10800:
                            raise TimeoutError("native build exceeded three hours")
                        stats["min_free"] = min(stats["min_free"], shutil.disk_usage(".").free)
                        if stats["min_free"] < 2*1024*MIB or log.stat().st_size > 64*MIB:
                            raise RuntimeError("native build space limit")
                        total = 0
                        try:
                            for proc in psutil.Process(task.pid).children(recursive=True):
                                try:
                                    total += proc.memory_info().rss
                                except psutil.NoSuchProcess:
                                    pass
                        except psutil.NoSuchProcess:
                            pass
                        stats["peak_rss"] = max(total, stats["peak_rss"])
                        time.sleep(1)
                    if task.returncode:
                        print(log.read_bytes()[-3000:].decode(errors="replace"))
                        raise RuntimeError("native compilation failed")
                finally:
                    if task.poll() is None:
                        os.killpg(task.pid, signal.SIGKILL)
                        task.wait()
        stats.update(status="pass", binary=digest("tests/cata_test"),
                     disk_growth=int(read("du", "-sb", ".").split()[0])-size)
    finally:
        stats["duration_s"] = round(time.monotonic()-start, 3)
        write_json(out / "build.json", stats)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--commit", required=True)
    p.add_argument("--jobs", type=int, default=3, choices=range(1, 9))
    p.add_argument("--cache", type=Path, help="Optional bounded development-only compiler cache")
    a = p.parse_args()
    build(a.commit, a.out.resolve(), a.jobs, a.cache)
