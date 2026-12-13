"""Drive the stock SDL executable via its own native action/receipt protocol."""
import json
import os
from pathlib import Path
import re
import shutil
import time
import uuid

from monitor import MIB, Limit, Watch, digest, tree_size, write_json

WORLD = "ReleaseQA"
SEED = 67
PREFIX = "openclaw_harness_semantic_step: "


def require(value, message):
    if not value:
        raise ValueError(message)


def options(profile):
    config = profile / "config"
    config.mkdir(parents=True)
    # Explicit "en" switches the C++ global locale to en_US.UTF-8 if
    # installed, adding thousands separators to the v3.0.1 JSON journal.
    # The C locale selects English on Linux. Use an English Mac worker.
    language = "en" if os.name == "nt" else ""
    values = {"USE_LANG": language, "USE_SOUND": "false", "LLM_INTENT_BACKEND": "api",
              "DEBUG_LLM_INTENT_LOG": "false"}
    write_json(config / "options.json", [{"name": k, "value": v} for k, v in values.items()])


def manifest(profile):
    path = profile / "save" / ".save-continuity" / WORLD / "complete" / "manifest.json"
    data = json.loads(path.read_text(encoding="utf-8"))
    require(data["world"] == WORLD and data["character"] and type(data["turn"]) is int,
            "invalid save identity")
    require(any((profile / "save" / WORLD).glob("*.sav.zzip")), "missing serialized character")
    return data


def verify_reload(saved, frame):
    require(frame["kind"] == "world", "reload did not reach gameplay")
    avatar = json.loads(frame["payload"]["avatar"])
    require(frame["game_turn"] == saved["turn"] and avatar["name"] == saved["character"],
            "reload returned a different turn or character")


def arguments(exe, profile):
    return [exe, "--userdir", str(profile) + os.sep, "--seed", str(SEED)]


def generate(exe, folder):
    profile = folder / "seed"
    options(profile)
    argv = arguments(exe, profile) + ["--harness-new-world", WORLD, "--harness-raw-seed", str(SEED)]
    with Watch(argv, exe.parent, folder, folder / "generation.log",
               extra={"OPENCLAW_HARNESS_RUN_DIR": str(folder), "LC_ALL": "C", "LANG": "C"}) as run:
        require(run.wait() == 0, "shipped game could not create reference save")
    manifest(profile)
    (profile / "save" / WORLD / ".openclaw-harness-owner").unlink(missing_ok=True)
    return profile, run.stats


def journal(path, run_id):
    rows = []
    try:
        lines = path.read_bytes().split(b"\n")[:-1]
    except (PermissionError, FileNotFoundError):
        return rows
    for line in lines:
        if line.startswith(PREFIX.encode()):
            row = json.loads(line[len(PREFIX):])
            require(row.get("run_id") == run_id, "stale journal")
            rows.append(row)
    return rows


class Player:
    def __init__(self, process, request, trace, run_id):
        self.process, self.request, self.trace, self.run_id = process, request, trace, run_id
        self.frame = None
        self.durations = []

    def advance(self, request=None, exiting=False):
        start = time.monotonic()
        while True:
            self.process.sample()
            rows = journal(self.trace, self.run_id)
            if time.monotonic() - start > (100 if request else 330):
                raise Limit("no successor frame after " + (request or {}).get("action_id", "launch"))
            if request:
                receipt = next((r for r in rows if r["event"] == "surface_receipt"
                                and r.get("request_id") == request["request_id"]), None)
                if receipt:
                    require(receipt["accepted"] is True and receipt["action_id"] == request["action_id"]
                            and receipt["requested_frame_id"] == request["frame_id"],
                            "rejected or stale action " + request["action_id"])
                    if exiting:
                        return
                elif self.process.child.poll() is not None:
                    raise RuntimeError("game exited without acknowledging " + request["action_id"])
                else:
                    if time.monotonic() - start > 100:
                        raise Limit("unacknowledged " + request["action_id"])
                    time.sleep(.1)
                    continue
            frames = [r for r in rows if r["event"] == "surface_descriptor"]
            if frames and frames[-1]["kind"] == "activity_wait":
                time.sleep(.1)
                continue
            if frames and (not self.frame or frames[-1]["frame_id"] != self.frame["frame_id"]):
                self.frame = frames[-1]
                return
            require(self.process.child.poll() is None, "game exited before input")
            time.sleep(.15)

    def act(self, action, confirm=False, exiting=False, *, stable_id=None):
        frame = self.frame
        choices = [v for v in frame["valid_actions"] if v["id"] == action and v["enabled"]
                   and (not confirm or v["label"] == "YES")
                   and (stable_id is None or v.get("stable_id") == stable_id)]
        require(len(choices) == 1, f"{frame['kind']} did not advertise {action}")
        req = {key: frame[key] for key in ("run_id", "surface_id", "frame_id")}
        req.update(action_id=action, request_id=uuid.uuid4().hex)
        if choices[0].get("stable_id"):
            req["stable_id"] = choices[0]["stable_id"]
        with self.request.open("a", encoding="utf-8", newline="\n") as out:
            print(json.dumps(req), file=out)
        start = time.monotonic()
        self.advance(req, exiting)
        self.durations.append(round(time.monotonic() - start, 3))
        return req["request_id"]

    def wait_minute(self):
        self.act("world.wait")
        # A character with an alarm clock first chooses between waiting
        # and setting an alarm. Only select the exact native wait binding.
        actions = self.frame["valid_actions"]
        if any(a["id"] == "menu.choose" and a.get("stable_id") == "wait-mode:wait-a-while" for a in actions):
            self.act("menu.choose", stable_id="wait-mode:wait-a-while")
        elif any(a["id"] == "wait.duration_menu" for a in actions):
            self.act("wait.duration_menu")
        self.act("wait.1m")

    def yes(self, text, exiting=False):
        require(self.frame["kind"] == "prompt" and text in self.frame["payload"]["text"],
                "unexpected confirmation")
        self.act("prompt.choose", confirm=True, exiting=exiting)


def size(path):
    return path.stat().st_size if path.is_file() else 0


def lifecycle(exe, folder, profile, idle, reload_only, result):
    run_id = "qa-" + uuid.uuid4().hex
    run_dir = folder / run_id
    run_dir.mkdir()
    trace, request = run_dir / "trace", run_dir / "request"
    trace.touch()
    request.touch()
    log = profile / "config" / "debug.log"
    env = {"LC_ALL": "C", "LANG": "C", "OPENCLAW_HARNESS_RUN_DIR": str(run_dir),
           "OPENCLAW_HARNESS_RUN_ID": run_id,
           "OPENCLAW_HARNESS_SEMANTIC_RUN_ID": run_id,
           "OPENCLAW_HARNESS_SEMANTIC_REQUEST_PATH": str(request),
           "OPENCLAW_HARNESS_SEMANTIC_TRACE_PATH": str(trace),
           "OPENCLAW_HARNESS_SEMANTIC_SNAPSHOT_PATH": str(run_dir / "snapshot")}
    initial = manifest(profile)
    argv = arguments(exe, profile) + ["--world", WORLD]
    start_size = size(log)
    with Watch(argv, exe.parent, folder, run_dir / "console", seconds=idle+600, extra=env) as run:
        result["process"] = run.stats
        player = Player(run, request, trace, run_id)
        try:
            player.advance()
        except Limit as exc:
            # Keep only fixed diagnostic fields. Never upload game log contents.
            if log.is_file():
                with log.open("rb") as stream:
                    stream.seek(max(0, log.stat().st_size - 8192))
                    failure = re.search(rb"Native semantic journal publication failed for run " + run_id.encode()
                                        + rb" stage=(\w+) field=\w+ line=(-?\d+) column=(-?\d+)", stream.read())
                if failure:
                    stage, line, column = (f.decode("ascii") for f in failure.groups())
                    raise Limit(f"native journal {stage} at {line},{column}") from exc
            raise
        verify_reload(initial, player.frame)
        turn = player.frame["game_turn"]
        result.update(turn=turn, startup_bytes=run.stats["written"], startup_s=run.stats["elapsed_s"])
        before = run.stats["written"]
        deadline = time.monotonic() + idle
        while time.monotonic() < deadline:
            run.sample()
            require(run.child.poll() is None, "game exited while idle")
            if run.stats["written"] - before > 64*MIB:
                raise Limit("idle write quota")
            time.sleep(.25)
        result["idle_s"] = idle
        result["idle_bytes"] = run.stats["written"] - before
        play_start = run.stats["written"]
        for _ in range(1 if reload_only else 3):
            player.act("world.pause")
        require(player.frame["game_turn"] > turn, "ordinary turns did not advance")
        if not reload_only:
            waited = player.frame["game_turn"]
            player.wait_minute()
            require(player.frame["kind"] == "world" and player.frame["game_turn"] >= waited + 60,
                    "timed wait interrupted or short")
        result["played_turns"] = player.frame["game_turn"] - turn
        result["play_bytes"] = run.stats["written"] - play_start
        before_save = run.stats["written"]
        rid = player.act("world.save_quit")
        player.yes("Save and quit")
        require(player.frame["kind"] == "main_menu", "save never reached main menu")
        receipts = [v for v in journal(trace, run_id) if v["event"] == "native_save_completion"
                    and v["request_id"] == rid and v["action_id"] == "world.save_quit"]
        saved = manifest(profile)
        require(len(receipts) == 1 and receipts[0]["save_succeeded"] is True and
                receipts[0]["serializer_result"] == "saved" and receipts[0]["game_turn"] == saved["turn"]
                and receipts[0]["player_save_id"] == saved["character"] == initial["character"]
                and saved["turn"] >= turn + result["played_turns"], "save not committed")
        result.update(save_bytes=run.stats["written"]-before_save, saved_turn=saved["turn"],
                      save_size=tree_size(profile / "save"))
        player.act("main_menu.quit")
        player.yes("Really quit", exiting=True)
        require(run.wait() == 0, "unclean exit")
        result.update(log_growth=size(log) - start_size, instrumentation_bytes=tree_size(run_dir),
                      slow_turns=len(re.findall(b"Performance slow turn", log.read_bytes()[start_size:])),
                      max_action_s=max(player.durations), clean_exit=True)


def trial(exe, seed, folder, idle, result):
    folder.mkdir()
    profile = folder / "profile"
    options(profile)
    shutil.copytree(seed / "save", profile / "save")
    result.update(id=uuid.uuid4().hex, binary=digest(exe), seed=SEED, initial=digest(next(profile.rglob("*.sav.zzip"))),
                  play={}, reload={})
    play = lifecycle
    if os.name == "nt":
        from windows_game import lifecycle as play
    play(exe, folder, profile, idle, False, result["play"])
    play(exe, folder, profile, 0, True, result["reload"])
    require(result["reload"]["turn"] == result["play"]["saved_turn"], "wrong restart turn")
    result["status"] = "pass"
