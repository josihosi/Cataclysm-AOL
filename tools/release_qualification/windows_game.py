"""Stock MSVC builds can fail to serialize semantic JSON under grouped-number locales.

Use the real SDL keyboard path on a private, never activated desktop. No global
keystrokes, window search on the interactive desktop, or physical input device.
"""
import contextlib
import json
import subprocess
import time
import uuid

import win32api
import win32con
import win32event
import win32gui
import win32process
import win32service

import game
from monitor import Limit, MIB, Watch, tree_size, write_json


@contextlib.contextmanager
def private_desktop(name):
    old = win32service.GetThreadDesktop(win32api.GetCurrentThreadId())
    desktop = win32service.CreateDesktop(name, 0, win32con.MAXIMUM_ALLOWED, None)
    try:
        desktop.SetThreadDesktop()
        yield
    finally:
        old.SetThreadDesktop()
        desktop.CloseDesktop()


class Child:
    def __init__(self, argv, cwd, env, **_):
        info = win32process.STARTUPINFO()
        info.lpDesktop = env["OPENCLAW_HARNESS_RUN_ID"]
        self.handle, thread, self.pid, _ = win32process.CreateProcess(
            argv[0], subprocess.list2cmdline(argv), None, None, False, win32con.CREATE_NO_WINDOW,
            env, str(cwd), info)
        thread.Close()
        self.returncode = None

    def poll(self):
        if self.returncode is None and win32event.WaitForSingleObject(self.handle, 0) == 0:
            self.returncode = win32process.GetExitCodeProcess(self.handle)
        return self.returncode

    def wait(self, timeout):
        if win32event.WaitForSingleObject(self.handle, int(timeout * 1000)):
            raise Limit("Windows game did not exit")
        return self.poll()

    def kill(self):
        win32api.TerminateProcess(self.handle, 1)


def window(pid):
    found = []

    def visit(handle, _):
        if (win32process.GetWindowThreadProcessId(handle)[1] == pid
                and win32gui.GetClassName(handle) == "SDL_app" and win32gui.IsWindowVisible(handle)):
            found.append(handle)
        return True
    win32gui.EnumWindows(visit, None)
    game.require(len(found) == 1, "expected one private SDL game window")
    handle = found[0]
    win32api.PostMessage(handle, win32con.WM_ACTIVATEAPP, 1, 0)
    win32api.PostMessage(handle, win32con.WM_SETFOCUS, 0, 0)
    return handle


def key(handle, pid, char):
    def send(code, up=False):
        game.require(win32process.GetWindowThreadProcessId(handle)[1] == pid, "test window ownership changed")
        scan = win32api.MapVirtualKey(code, 0)
        win32api.PostMessage(handle, win32con.WM_KEYUP if up else win32con.WM_KEYDOWN,
                             code, (scan << 16) | 1 | (0xc0000000 if up else 0))
    # Modifier state is asynchronous on a non-interactive desktop. Avoid
    # shifted chords and allow each newly advertised input context to settle.
    code = {"F9": win32con.VK_F9, "F11": win32con.VK_F11}.get(char)
    time.sleep(.35)
    code = code or ord(char.upper())
    send(code)
    time.sleep(.08)
    send(code, True)


def configure(profile):
    config = profile / "config/options.json"
    values = json.loads(config.read_text(encoding="utf-8"))
    options = {"SDL_KEYBOARD_MODE": "keycode", "FORCE_CAPITAL_YN": "false"}
    write_json(config, [v for v in values if v["name"] not in options]
               + [dict(name=k, value=v) for k, v in options.items()])
    # Use ordinary per-profile bindings. The original bundle is read-only.
    write_json(config.with_name("keybindings.json"), [
        dict(type="keybinding", category="DEFAULTMODE", id=action, version=2,
             bindings=[dict(input_method="keyboard_code", key=code),
                       dict(input_method="keyboard_char", key=char)])
        for action, code, char in (("wait", "F9", "|"), ("save", "F11", "S"))
    ])


def published_stamp(directory):
    # Never open the manifest or enumerate a generation while the game
    # rotates candidate -> complete. A reader can deny a Windows rename.
    try:
        info = (directory / "complete/manifest.json").stat()
        if any((directory / name).exists() for name in ("incomplete", "publication-base", "candidate")):
            return None
        return info.st_mtime_ns, info.st_size
    except (FileNotFoundError, PermissionError):
        return None


def lifecycle(exe, folder, profile, idle, reload_only, result):
    run_id = "qa-" + uuid.uuid4().hex
    run_dir = folder / run_id
    run_dir.mkdir()
    log = profile / "config/debug.log"
    configure(profile)
    env = dict(SDL_VIDEO_DRIVER="windows", SDL_VIDEODRIVER="windows", OPENCLAW_HARNESS_RUN_DIR=str(run_dir),
               OPENCLAW_HARNESS_RUN_ID=run_id, OPENCLAW_HARNESS_UI_TRACE="1",
               OPENCLAW_HARNESS_WAIT_INPUT_TRACE_RUN_ID=run_id)
    initial = game.manifest(profile)
    argv = game.arguments(exe, profile) + ["--world", game.WORLD]
    start_size = game.size(log)
    with private_desktop(run_id), Watch(argv, exe.parent, folder, run_dir / "console",
                                       seconds=idle+600, extra=env, launcher=Child) as run:
        result["process"] = run.stats
        pid = run.child.pid
        durations = []

        def observe(marker, count=1, timeout=90):
            start = time.monotonic()
            data = ""
            while time.monotonic()-start < timeout:
                run.sample()
                game.require(run.child.poll() is None, "early game exit")
                try:
                    data = log.read_text(encoding="utf-8", errors="replace")
                    if sum(marker in line and run_id in line for line in data.splitlines()) >= count:
                        durations.append(round(time.monotonic()-start, 3))
                        return
                except (FileNotFoundError, PermissionError):
                    pass
                time.sleep(.15)
            events = [s.split(" event=", 1)[1].split()[0] for s in data.splitlines()
                      if "openclaw_harness_" in s and " event=" in s]
            raise Limit(f"missing {marker}, last events {events[-5:]}")

        ready = "event=native_input_entered"
        observe(ready, timeout=330)
        handle = window(pid)
        result.update(turn=initial["turn"], startup_bytes=run.stats["written"], startup_s=run.stats["elapsed_s"])
        before = run.stats["written"]
        deadline = time.monotonic()+idle
        while time.monotonic() < deadline:
            run.sample()
            game.require(run.child.poll() is None, "game exited while idle")
            if run.stats["written"]-before > 64*MIB:
                raise Limit("idle write quota")
            time.sleep(.25)
        play_start = run.stats["written"]
        result.update(idle_s=idle, idle_bytes=play_start-before)
        durations.clear()
        for i in range(1 if reload_only else 3):
            key(handle, pid, "5")
            observe(ready, i+2)
        if not reload_only:
            key(handle, pid, "F9")
            observe("event=invoke_wait")
            time.sleep(.4)
            key(handle, pid, "2")
            observe(ready, 5)
        before_save = run.stats["written"]
        key(handle, pid, "F11")
        observe('event=open instance_id="save-quit-')
        directory = profile / "save/.save-continuity" / game.WORLD
        manifest = directory / "complete/manifest.json"
        previous = manifest.stat()
        run.publishing_save = True
        key(handle, pid, "y")
        observe('event=return instance_id="save-quit-')
        expected = initial["turn"] + (1 if reload_only else 63)
        deadline = time.monotonic()+90
        while time.monotonic() < deadline:
            run.sample()
            stamp = published_stamp(directory)
            if stamp is not None and stamp != (previous.st_mtime_ns, previous.st_size):
                break
            time.sleep(.15)
        else:
            markers = [name for name in ("incomplete", "publication-base", "candidate", "previous", "complete")
                       if (directory / name).exists()]
            raise Limit(f"no complete save at turn {expected}, markers {markers}")
        run.publishing_save = False
        run.last_scan = 0
        run.sample()
        saved = game.manifest(profile)
        game.require(saved["turn"] == expected and saved["character"] == initial["character"],
                     "saved turn/character did not continue from the loaded profile")
        result.update(played_turns=expected-initial["turn"], play_bytes=before_save-play_start,
                      saved_turn=saved["turn"], save_size=tree_size(profile / "save"),
                      save_bytes=run.stats["written"]-before_save)
        time.sleep(2)
        key(handle, pid, "q")
        observe('resolved_action="QUIT"')
        time.sleep(.4)
        key(handle, pid, "y")
        game.require(run.wait() == 0, "unclean Windows exit")
        content = log.read_bytes()[start_size:]
        game.require(b'event=return instance_id="main-menu-quit-' in content, "missing game exit confirmation")
        result.update(log_growth=game.size(log)-start_size, slow_turns=content.count(b"Performance slow turn"),
                      input="private SDL keyboard", max_action_s=max(durations), clean_exit=True,
                      instrumentation_bytes=sum(len(s) for s in content.splitlines() if b"openclaw_harness_" in s))
