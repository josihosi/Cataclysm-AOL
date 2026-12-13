"""Bound each disposable game/test process. Counters are process I/O, not flash wear."""
import contextlib
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import time

import psutil

MIB = 1024 * 1024


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def write_json(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    stage = path.with_suffix(path.suffix + ".tmp")
    stage.write_text(json.dumps(value, sort_keys=True, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    stage.replace(path)


def tree_size(root):
    return sum(p.stat().st_size for p in Path(root).rglob("*") if p.is_file() and not p.is_symlink())


def clean_env(root):
    names = ("PATH", "SystemRoot", "WINDIR", "COMSPEC", "PATHEXT", "SYSTEMDRIVE",
             "LC_ALL", "LANG", "TERM", "TZ", "NUMBER_OF_PROCESSORS", "PROCESSOR_ARCHITECTURE")
    env = {k: os.environ[k] for k in names if k in os.environ}
    for key in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "XDG_CONFIG_HOME",
                "XDG_CACHE_HOME", "XDG_DATA_HOME", "TMP", "TEMP", "TMPDIR"):
        env[key] = str(root)
    env.update(SDL_VIDEO_DRIVER="dummy", SDL_VIDEODRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               SDL_AUDIODRIVER="dummy", SDL_RENDER_DRIVER="software", PYTHONDONTWRITEBYTECODE="1")
    return env


def writes(proc):
    if sys.platform != "darwin":
        counts = proc.io_counters()
        # Linux wchar includes repeated writes to the same dirty page.
        return getattr(counts, "write_chars", counts.write_bytes)
    # Darwin rusage_info_v2 through ri_diskio_byteswritten. Reserve space for later fields.
    usage = (ctypes.c_uint64 * 64)()
    lib = ctypes.CDLL("/usr/lib/libproc.dylib", use_errno=True)
    if lib.proc_pid_rusage(proc.pid, 2, ctypes.byref(usage)) != 0:
        if not proc.is_running():
            raise psutil.NoSuchProcess(proc.pid)
        raise OSError(ctypes.get_errno(), "proc_pid_rusage")
    return usage[19]


class Limit(RuntimeError):
    pass


class Watch:
    def __init__(self, argv, cwd, scratch, log, *, seconds=420, write_limit=512*MIB,
                 reserve=1024*MIB, quota=512*MIB, extra=None, launcher=subprocess.Popen, **options):
        self.argv = list(map(str, argv))
        self.cwd, self.root, self.log = Path(cwd), Path(scratch), Path(log)
        self.seconds, self.limit, self.reserve, self.quota = seconds, write_limit, reserve, quota
        self.env = {**clean_env(self.root), **(extra or {})}
        self.options, self.launcher = options, launcher
        self.known, self.cpu, self.counts, self.denials = {}, {}, {}, {}
        self.stats = dict(written=0, peak_rss=0, peak_disk=0, cpu_s=0, samples=0,
                          network=[], helpers=[], unexpected_helpers=[], leftovers=[], unavailable=[])
        self.checked = set()
        self.last_scan = 0
        self.publishing_save = False

    def __enter__(self):
        if shutil.disk_usage(self.root).free < self.reserve:
            raise Limit("free-space reserve")
        self.start = time.monotonic()
        self.start_ns = time.time_ns()
        with self.log.open("wb") as stream:
            self.child = self.launcher(self.argv, cwd=self.cwd, env=self.env, stdout=stream,
                                          stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                          start_new_session=os.name != "nt", **self.options)
        try:
            self.proc = psutil.Process(self.child.pid)
            self.known[self.proc.pid] = self.proc
            self.sample()
        except BaseException:
            self.close()
            raise
        return self

    def sample(self):
        now = time.monotonic()
        if now - self.start > self.seconds:
            raise Limit("timeout")
        scan = now - self.last_scan >= 1
        if scan:
            self.last_scan = now
            if shutil.disk_usage(self.root).free < self.reserve:
                raise Limit("free-space reserve")
            # A directory iterator or duplicated file handle can prevent
            # Windows save rotation. Counters, network and reserve stay live.
            if not self.publishing_save:
                with contextlib.suppress(FileNotFoundError):
                    size = tree_size(self.root)
                    self.stats["peak_disk"] = max(size, self.stats["peak_disk"])
                    if size > self.quota:
                        raise Limit("output quota")
        with contextlib.suppress(psutil.NoSuchProcess):
            for proc in self.proc.children(recursive=True):
                self.known[proc.pid] = proc
        rss = 0
        for pid, proc in list(self.known.items()):
            try:
                if not proc.is_running() or proc.status() == psutil.STATUS_ZOMBIE:
                    continue
                self.counts[pid] = max(self.counts.get(pid, 0), writes(proc))
                self.denials.pop(pid, None)
                rss += proc.memory_info().rss
                times = proc.cpu_times()
                self.cpu[pid] = times.system + times.user
                if pid != self.child.pid and pid not in self.checked:
                    cmd = proc.cmdline()
                    if len(cmd) >= 1:
                        name = proc.name().lower().removesuffix(".exe")
                        runner = (name.startswith("python") and len(cmd) > 1 and
                                  (self.cwd / cmd[1]).resolve() == (self.cwd / "tools/llm_runner/runner.py").resolve())
                        label = "llm_runner" if runner else name
                        if label not in self.stats["helpers"]:
                            self.stats["helpers"].append(label)
                        self.checked.add(pid)
                        if not runner and name not in ("conhost", "crashpad_handler", "addr2line", "atos"):
                            if name not in self.stats["unexpected_helpers"]:
                                self.stats["unexpected_helpers"].append(name)
                if scan:
                    for f in (() if self.publishing_save else proc.open_files()):
                        path = Path(f.path)
                        if path.is_relative_to(self.root) or path.is_relative_to(self.cwd):
                            continue
                        # Linux exposes descriptor access modes. On the other
                        # systems we can only see a change while a file is open.
                        try:
                            changed = f.mode != "r" if hasattr(f, "mode") else path.stat().st_mtime_ns >= self.start_ns
                        except FileNotFoundError:
                            continue
                        if changed:
                            raise Limit(f"unexpected open write outside sandbox: {path.name}")
                    try:
                        for conn in proc.net_connections(kind="inet"):
                            if conn.raddr or conn.status == psutil.CONN_LISTEN:
                                if pid not in self.stats["network"]:
                                    self.stats["network"].append(pid)
                    except (psutil.AccessDenied, PermissionError, RuntimeError, NotImplementedError):
                        if "socket sampling" not in self.stats["unavailable"]:
                            self.stats["unavailable"].append("socket sampling")
            except psutil.NoSuchProcess:
                continue
            except psutil.AccessDenied:
                # A child between exit and reap may have just lost its /proc/io.
                first = self.denials.setdefault(pid, now)
                if now-first > 1:
                    raise Limit("process counters inaccessible for over one second")
        self.stats.update(written=sum(self.counts.values()), peak_rss=max(rss, self.stats["peak_rss"]),
                          cpu_s=round(sum(self.cpu.values()), 3), samples=self.stats["samples"] + 1,
                          elapsed_s=round(now-self.start, 3))
        if self.stats["written"] > self.limit:
            raise Limit("cumulative write quota")
        if self.stats["network"] or self.stats["unexpected_helpers"]:
            raise Limit("unexpected network activity or child process")

    def wait(self):
        while self.child.poll() is None:
            self.sample()
            time.sleep(.1)
        return self.child.returncode

    def close(self):
        if self.child.poll() is None:
            if os.name == "posix":
                with contextlib.suppress(ProcessLookupError):
                    os.killpg(self.child.pid, signal.SIGKILL)
            else:
                self.child.kill()
        self.child.wait(timeout=15)
        for pid, proc in self.known.items():
            with contextlib.suppress(psutil.NoSuchProcess):
                if proc.is_running() and proc.status() != psutil.STATUS_ZOMBIE:
                    self.stats["leftovers"].append(proc.name())
                    proc.kill()
                    proc.wait(10)
        self.stats["elapsed_s"] = round(time.monotonic()-self.start, 3)

    def __exit__(self, exc, *_):
        self.close()
        if not exc and not self.counts:
            raise Limit("process write counters unavailable")
        if not exc and self.stats["leftovers"]:
            raise Limit("child process survived exit")
