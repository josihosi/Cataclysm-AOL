"""Run independent, restartable Luna playtests on disposable Mac scratch worlds."""
from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time

from factory_game import choose, key, launch, load, remaining, save, select, separation
from factory_session import FactorySession
import factory_player
from play_cli import session_lock


def until(path, deadline):
    while not path.exists():
        remaining(deadline)
        time.sleep(.025)
    return load(path)


def settle(session, view, deadline):
    refreshed = False
    while view.get("pending") or (not refreshed and view.get("phase") == "bound"
                                  and view.get("request_id") and not view.get("frame")):
        # A completed command can lose its final observation. Ask once for
        # the current frame. The original input must never be resubmitted.
        refreshed |= not view.get("pending")
        timeout = remaining(deadline)
        view = session.ready(min(timeout, 2))
        if view.get("phase") == "uncertain":
            raise RuntimeError(f"Delivery uncertain for {view['pending']}. No command replayed.")
    if view.get("phase") != "ready":
        raise RuntimeError("Game not ready: " + str(view.get("error", view.get("phase"))))
    return view


def sample(view):
    return {k: view.get(k) for k in ("frame", "turn", "pos", "pos_current", "owner", "player",
                                      "request_id", "bridge_pid", "stationary_end", "hostiles")}


def wait_action(turns, view, spec):
    wait = next((a for a in view["actions"] if a["action"] == "wait"), None)
    if wait and turns >= 60:
        choices = [n for n in wait["minutes"] if n * 60 <= turns]
        if choices:
            return dict(action="wait", minutes=max(choices), policy=factory_player.wait_policy(spec))
    return {"action": "world.pause"}


def next_choice(spec, trace, view, deadline):
    mode = spec["mode"]
    start = trace[0]
    elapsed = view["turn"] - start["turn"]
    if view["owner"] in ("terminal", "main_menu"):
        return None, 0
    leave = view.get("stationary_end")
    if leave:
        # A movement receipt can describe a blocked step. Keep the stationary
        # result sealed even if the player needs another decision to withdraw.
        if (view["owner"] == "world" and view.get("pos_current")
                and view["pos"] != leave["pos"]) or sum(bool(t.get("stationary_end")) for t in trace) >= 5:
            return None, 0
        return choose(view, spec, "You decided to leave, but have not moved yet. Check the latest "
                      "message and choose a safe way out, or stop if blocked.", deadline, can_finish=True)
    if view["owner"] != "world":
        if view["owner"] == "activity_wait":
            if trace[-1].get("action") in ("game.observe", "prompt.choose", "activity.continue"):
                return {"action": "game.observe"}, 0
            return choose(view, spec, "The wait is still running. Observe to continue or pause to cancel.",
                          deadline)
        return choose(view, spec, "Decide how to handle the interruption.", deadline)
    if len(trace) == 1 and (spec.get("scouts") or spec.get("challenge") == "wait"):
        # Choose whether to delegate the routine from an actual game frame.
        # The controller still owns the route, interruption policy and clock.
        choice, cost = select(f"Goal: {view['objective']}\n{view['text'][:4800]}",
                              ["Begin the assigned routine until interrupted",
                               "Stop now because of an immediate danger on this square"], deadline)
        if choice:
            return {"action": "done"}, cost
        first = ({"action": "world.move." + spec["walk"][0]} if mode == "scout_walk"
                 else wait_action(spec["turns"], view, spec))
        return first, cost
    if mode == "scout_walk":
        route = spec["walk"]
        steps = 0
        for prior, row in zip(trace, trace[1:]):
            if row["action"].startswith("world.move."):
                if (row["turn"] <= prior["turn"] or row["owner"] != "world"
                        or prior["pos"] == row["pos"] or not row.get("pos_current")):
                    return None, 0
                steps += 1
        if steps < len(route):
            desired = "world.move." + route[steps]
            if not any(a["action"] == desired for a in view["actions"]):
                raise ValueError("Walking action unavailable")
            return {"action": desired}, 0
    if mode in ("stationary", "scout_walk"):
        left = spec["turns"] - elapsed
        if left <= 0 or view.get("stationary_end"):
            return None, 0
        if spec.get("interrupt_response") == "stop" and any(
                t["owner"] in ("activity_distraction", "prompt") for t in trace):
            return None, 0
        last = trace[-1]
        if view.get("remaining_turns") and last.get("action") in (
                "wait", "prompt.choose", "activity.stop", "prompt.cancel", "activity.pause"):
            left = min(left, view["remaining_turns"])
            if spec.get("interrupt_response") == "flee":
                return choose(view, spec, "You stopped waiting after an interruption. Your remaining "
                              "goal is to move one square away from danger. Choose an escape direction "
                              "or stop if there is no way out.", deadline, can_finish=True)
            return choose(view, spec, f"Wait interrupted. At most {left} turns left on this wait. "
                          "You can end the observation if unsafe.", deadline, can_finish=True)
        return wait_action(left, view, spec), 0
    if mode == "return":
        if (elapsed > 0 and view["pos"] == start["pos"]
                and any(r["pos"] and r["pos"] != start["pos"] for r in trace)):
            return None, 0
        instruction = f"Take a step away and then return to your starting square {start['pos']}."
    elif mode == "pause":
        if elapsed > 0:
            return None, 0
        instruction = "Spend one turn on this square using world.pause."
    else:
        instruction = (f"You started at {start['pos']}. Choose your own approach. "
                       "Use the visible map. If an action made no progress, try a different approach.")
        point = spec.get("visit_and_return")
        if point:
            view = dict(view, navigation=point)
            instruction += f" Walk to {point}, then back to {start['pos']}."
        if point and any(t["owner"] == "world" and t.get("pos_current") and t["pos"] == point
                         for t in trace):
            if view.get("pos_current") and view["pos"] == start["pos"]:
                return None, 0
            view = dict(view, navigation=start["pos"])
            instruction = (f"You visited {point}. Return to your starting square {start['pos']}. "
                           f"You are now at {view['pos']}.")
    return choose(view, spec, instruction, deadline, can_finish=mode == "explore" and len(trace)>1)


def outcome(spec, trace):
    start, end = trace[0], trace[-1]
    if (any(type(r.get("turn")) is not int for r in trace)
            or any(b["turn"] < a["turn"] for a, b in zip(trace, trace[1:]))):
        return "inconclusive", "Missing or inconsistent game clock"
    if end["owner"] == "terminal":
        return "interrupted", f"Terminal screen at turn {end['turn']}"
    if end["stationary_end"]:
        leave = end["stationary_end"]
        moved = end["owner"] == "world" and end.get("pos_current") and end["pos"] != leave.get("pos")
        movement = f"Position changed to {end['pos']}" if moved else "No displacement confirmed"
        return "interrupted", f"Watch ended on turn {leave.get('turn', end['turn'])}. {movement}."
    if end["owner"] != "world":
        return "interrupted", "Observation interrupted"
    world = [r for r in trace if r["owner"] == "world"]
    points = [r.get("pos") for r in world]
    if (start["owner"] != "world" or any(r.get("pos_current") is False for r in world)
            or not all(isinstance(p, list) and len(p) == 3 and all(type(n) is int for n in p)
                       for p in points)):
        return "inconclusive", "Position unavailable"
    elapsed = end["turn"] - start["turn"]
    if spec["mode"] in ("stationary", "pause"):
        if any(pos != points[0] for pos in points):
            return "interrupted", "Player left the observation point"
        if elapsed > spec.get("turns", 1):
            return "inconclusive", f"Observation overshot the planned window at {elapsed} turns"
        if elapsed == spec.get("turns", 1):
            return "pass", f"Player stayed at {points[0]} for {elapsed} turns"
    if spec["mode"] == "scout_walk":
        actual = [r["action"].removeprefix("world.move.") for r in trace[1:]
                  if r["action"].startswith("world.move.")]
        if (actual != spec["walk"] or points[-1] != points[0]
                or not any(p != points[0] for p in points)):
            return "interrupted", "Prescribed walk did not finish"
    if spec["mode"] == "return" or spec.get("visit_and_return"):
        if any(max(abs(a-b) for a,b in zip(p,q))>1 for p,q in zip(points, points[1:])):
            return "inconclusive", "Unexpected position gap"
        if spec.get("visit_and_return") and spec["visit_and_return"] not in points:
            return "inconclusive", "No recorded visit to the requested point"
        if elapsed > 0 and points[-1] == points[0] and any(p != points[0] for p in points):
            return "pass", f"Walked away and back to {points[0]} in {elapsed} turns"
    return "inconclusive", f"Observed {elapsed} turns. No verified terminal condition."



def interruption_outcome(expected, trace):
    """Assess the reaction separately from a successful uninterrupted watch."""
    event = next((i for i, t in enumerate(trace) if t.get("action") == "wait"
                  and t["owner"] in ("activity_distraction", "prompt")), None)
    if event is None:
        return "inconclusive", "No spontaneous interruption was observed"
    after = trace[event+1:]
    frames = [r for r in after if r["owner"] == "world" and r.get("pos_current")]
    if (not frames or not after or after[0].get("action") not in
            {"prompt.choose", "prompt.cancel", "activity.stop", "activity.pause"}
            or any(t.get("action") == "wait" for t in after)
            or any(not t.get("pos_current") or not factory_player.point(t.get("pos"))
                   for t in trace if t["owner"] == "world")
            or frames[0]["pos"] != trace[0]["pos"]):
        return "interrupted", "No confirmed end to the original wait"
    if frames[0]["turn"] >= trace[0]["turn"] + 60:
        return "fail", "The player continued the wait after the interruption"
    if expected == "stop" and len(frames) == 1 and not frames[0].get("stationary_end"):
        return "pass", f"Stopped on the same square at turn {frames[0]['turn']}"
    if expected == "flee":
        for previous, frame in zip(frames, frames[1:]):
            if (frame is frames[-1] and frame.get("stationary_end")
                    and frame.get("action", "").startswith("world.move.") and frame["turn"] > previous["turn"]
                    and max(abs(a-b) for a,b in zip(frame["pos"], previous["pos"])) == 1
                    and previous["pos"] == trace[0]["pos"]):
                threats = previous.get("hostiles")
                if threats:
                    before = separation(previous["pos"], threats)
                    after = separation(frame["pos"], threats)
                    if after <= before:
                        return "fail", f"Moved to {frame['pos']} without increasing distance from danger"
                return "pass", f"Wait interrupted at {trace[event]['turn']}. Moved to {frame['pos']}."
    return "fail", "The requested response did not occur"


def verify_projection(root, projection, request):
    """The executable must use the exact source the native runner last compiled."""
    from factory_build import file_hash
    revision = subprocess.check_output(["git", "-C", str(root), "rev-parse", "HEAD"], text=True).strip()
    if revision != request["revision"]:
        raise ValueError("Wrong source revision")
    files = {}
    for entry in projection.rglob("*"):
        if entry.is_symlink():
            raise ValueError("Linked play input")
        if entry.is_file():
            name = entry.relative_to(projection).as_posix()
            target = root / name
            if target.resolve() != target or file_hash(entry) != file_hash(target):
                raise ValueError(f"Native source differs from the requested play input: {name}")
            files[name] = file_hash(entry)
    if not files or key(files) != request["projection"]:
        raise ValueError("Play projection digest mismatch")


def identity(session):
    status = load(session.session / "status.json")
    game = load(session.session / "game-process.json")
    return [status.get("bridge_pid"), game.get("pid"), game.get("run_id"), game.get("userdir")]


def native_wait_started(session, before, view, request, receipt, deadline):
    """The bridge can accept before the game sees the request. Require a live native turn."""
    owner = load(session.session / "game-process.json")
    log = owner["log_paths"]["native_semantic_events"]
    if log["scope"] != "run_bound" or owner["run_id"] != view["run_id"]:
        raise ValueError("Wrong native trace")
    with Path(log["path"]).open("rb") as events:
        while time.time() < deadline and not receipt.exists():
            offset = events.tell()
            line = events.readline()
            if not line.endswith(b"\n"):
                events.seek(offset)
                time.sleep(.015)
                continue
            if not line.startswith(b"openclaw_harness_semantic_step: {"):
                continue
            event = json.loads(line.partition(b": ")[2])
            if event.get("run_id") != view["run_id"]:
                continue
            if (event.get("event") == "surface_receipt"
                    and event.get("accepted") is True
                    and event.get("requested_run_id") == view["run_id"]
                    and event.get("request_id")
                    and str(event.get("action_id", "")).startswith("wait.")
                    and event.get("wall_time", 0) >= before
                    and event.get("game_turn", -1) > view["turn"]):
                if session.state().get("pending") != request or receipt.exists():
                    break
                return {"native_request": event["request_id"],
                        "turn": event["game_turn"], "at": event["wall_time"],
                        "action": event["action_id"], "request": request}
    raise ValueError("No native wait in progress during handoff")


def native_wait_end(session, view, request, started, other_end):
    """Prove the game was still advancing after B, independent of bridge latency."""
    if (view.get("request_id") != request or started.get("request") != request
            or not view.get("frame") or type(view.get("turn")) is not int):
        return None
    owner = load(session.session / "game-process.json")
    log = owner["log_paths"]["native_semantic_events"]
    if log["scope"] != "run_bound" or owner["run_id"] != view["run_id"]:
        raise ValueError("Wrong native trace")
    later = None
    with Path(log["path"]).open("rb") as events:
        for line in events:
            if not line.endswith(b"\n") or not line.startswith(b"openclaw_harness_semantic_step: {"):
                continue
            event = json.loads(line.partition(b": ")[2])
            if (event.get("event") != "surface_descriptor" or event.get("run_id") != view["run_id"]
                    or event.get("wall_time", 0) * 1_000_000 <= other_end):
                continue
            turn = event.get("game_turn")
            if type(turn) is not int:
                continue
            if started["turn"] < turn < view["turn"]:
                later = dict(turn=turn, at=event["wall_time"])
            if (turn == view["turn"] and event.get("frame_id") == view["frame"]
                    and later and event["wall_time"] >= later["at"]):
                return dict(progress=later, turn=turn, at=event["wall_time"])
    return None


def challenge(session, folder, role, view, action, deadline):
    """Observe actual overlap. File barriers coordinate players, never the game clocks."""
    base = folder.parent
    if role == "other":
        save(base / "prepared.json", sample(view))
        signal = until(base / "active.json", deadline)
        if not signal.get("request"):
            raise ValueError("No pending action to overlap")
        began = time.time_ns()
        result = settle(session, session.reply(view["ticket"], action, .1), deadline)
        save(base / "other.json", dict(start=began, end=time.time_ns(), sample=sample(result),
                                       game=identity(session)))
        return result
    if (until(base / "prepared.json", deadline) or {}).get("aborted"):
        raise ValueError("The other player stopped before handoff")
    before = identity(session)
    started_ms = time.time_ns() // 1000000
    wait = session.reply(view["ticket"], action, 0)
    request = wait["pending"]
    if not request:
        save(base / "active.json", {})
        raise ValueError("Wait completed before handoff")
    receipt = session.session / "responses" / (request + ".receipt.json")
    try:
        native = native_wait_started(session, started_ms, view, request, receipt, min(deadline,time.time()+30))
    except Exception:
        save(base / "active.json", {})
        raise
    takeover = session.takeover("replacement-luna")
    save(base / "active.json", dict(request=request, at=time.time_ns(), delivery=takeover["delivery"]))
    try:
        session.reply(view["ticket"], action)
    except ValueError as exc:
        if "stale_player" not in str(exc):
            raise
    else:
        raise RuntimeError("Former player still has authority")
    other = until(base / "other.json", min(deadline, time.time()+40))
    live = not receipt.exists() and identity(session) == before
    result = settle(session, session.ready(.05), deadline)
    end = native_wait_end(session, result, request, native, other["end"])
    evidence = dict(native=native, native_end=end, delivery=takeover["delivery"],
                    request=request, still_pending=live, other=other,
                    original=before, after=identity(session), stale_rejected=True, result=sample(result))
    save(base / "handoff.json", evidence)
    return result


def perform(folder, config, spec, session, launch_info):
    deadline = config["deadline"]
    path = folder / "progress.json"
    progress = load(path) if path.exists() else dict(trace=[], cost=launch_info["cost"], decisions=0)
    trace = progress["trace"]
    view = settle(session, session.ready(min(10, remaining(deadline))), deadline)
    if not trace:
        setup = launch_info.get("setup")
        if setup and (view["turn"] != setup["turn"] or view["pos"] != setup["player"]):
            raise ValueError("First live frame differs from the native player setup")
        trace.append(sample(view))
        save(path, progress)
    elif sample(view) != {k:trace[-1].get(k) for k in sample(view)}:
        # A player may have died between dispatch and bookkeeping. Recover only
        # the controller's authenticated successor, without replaying the action.
        pending = progress.get("intent")
        if not pending or pending["frame"] != trace[-1]["frame"]:
            raise ValueError("Session changed outside this attempt")
        trace.append(dict(sample(view), action=pending["action"]))
        progress.pop("intent")
        save(path, progress)
    role = spec.get("challenge")
    limit = spec.get("max_actions", 32)
    while not progress.get("done") and len(trace) <= limit:
        remaining(deadline)
        instruction = progress.get("intent")
        if instruction:
            action = instruction["choice"]
        elif role == "wait" and len(trace) == 2:
            action, cost = choose(view, spec, "You have taken over. Spend one turn here with world.pause.", deadline)
            progress["cost"] += cost
            progress["decisions"] += 1
        else:
            action, cost = next_choice(spec, trace, view, deadline)
            progress["cost"] += cost
            progress["decisions"] += int(bool(cost))
        if view["owner"] in ("prompt", "activity_distraction", "terminal"):
            progress.setdefault("events", []).append(
                dict(turn=view["turn"], event=view.get("text", "")[:400], response=action))
        if spec["mode"] == "explore":
            progress.setdefault("conversation", []).append(
                dict(turn=view["turn"], visible=view.get("text", "")[:5000], choice=action))
        if action is None or action["action"] == "done":
            if role and len(trace) == 1:
                save(folder.parent / ("active.json" if role == "wait" else "prepared.json"),
                     {"aborted": True})
            if action and not view.get("stationary_end") and spec["mode"] in ("stationary", "scout_walk"):
                progress["ended_early"] = view["turn"]
            progress["done"] = True
            save(path, progress)
            break
        progress["intent"] = dict(frame=view["frame"], action=action["action"], choice=action)
        save(path, progress)
        if role and len(trace) == 1:
            view = challenge(session, folder, role, view, action, deadline)
        else:
            view = settle(session, session.reply(view["ticket"], action, .15), deadline)
        trace.append(dict(sample(view), action=action["action"]))
        progress.pop("intent")
        if ((role == "wait" and len(trace) >= 3)
                or len(trace) > 2 and all(r.get("turn") == view["turn"]
                                          and r.get("owner") == view["owner"]
                                          and r.get("action") == action["action"] for r in trace[-3:])):
            progress["done"] = True
        save(path, progress)
    result, evidence = outcome(spec, trace[:2] if role == "wait" else trace)
    if "ended_early" in progress:
        result, evidence = "interrupted", f"Luna ended the watch at turn {progress['ended_early']}"
    findings = []
    measured = None
    if spec.get("scouts"):
        from factory_scout import observe
        facts = observe(folder / "scout.jsonl", spec["mode"], spec["turns"], live=True)
        save(folder / "scouts.json", facts)
        # A physical arrival can resolve the question early. Keep the two
        # independent sources of evidence aligned, including the player's clock.
        player_ok = (result == "pass" or evidence.startswith("Observed "))
        elapsed = trace[-1]["turn"] - trace[0]["turn"] if player_ok else 0
        start = facts.get("start") or {}
        if player_ok:
            result, evidence = "inconclusive", "Scout observations do not cover the player's watch"
        if (player_ok and start.get("turn") == trace[0]["turn"]
                and start.get("player") == trace[0]["pos"]
                and (facts["turns"] == elapsed == spec["turns"]
                     or facts.get("arrived") and 0 < facts["turns"] <= elapsed <= spec["turns"])):
            measured = facts.get("sample")
            if spec.get("discovery"):
                from factory_objectives import flight
                result, evidence, findings = flight(spec, folder / "scout.jsonl", facts)
            else:
                result, evidence = facts["outcome"], facts["evidence"]
                findings = [dict(f, case=spec["id"]) for f in facts.get("findings", [])]
    response = spec.get("interrupt_response")
    if (response and trace[-1]["owner"] == "world"
            and (result != "inconclusive" or evidence.startswith("Observed "))):
        result, evidence = interruption_outcome(response, trace)
    damage = None
    if "damage_after" in spec and result == "pass":
        damage = factory_player.damage_result(folder, spec, launch_info["setup"],
                                               end_turn=trace[-1]["turn"])
        if damage["first_loss_turn"] is None:
            result, evidence = "inconclusive", "No HP loss observed after invincibility ended"
        else:
            evidence = (f"Invincibility ended at turn {damage['release_turn']}. "
                        f"HP first dropped at {damage['first_loss_turn']} by {damage['loss']}.")
    return dict(sample=measured, damage=damage,
                case=spec["id"], session=launch_info["native_run_id"], outcome=result,
                evidence=evidence, findings=findings, start=trace[0], end=trace[-1],
                game=identity(session), actions=len(trace)-1, decisions=progress["decisions"],
                fresh_tokens=progress["cost"], events=progress.get("events", []), conversation=progress.get("conversation", [])[-12:])


def worker(folder):
    config = load(folder.parent / "campaign.json")
    spec, = [s for s in config["cases"] if s["id"] == folder.name]
    deadline = config["deadline"]
    for var in ("OPENCLAW_FACTORY_SCOUT_TRACE", "OPENCLAW_FACTORY_DAMAGE_TRACE",
                "OPENCLAW_FACTORY_DAMAGE_AFTER"):
        os.environ.pop(var, None)
    os.environ.update(factory_player.environment(folder, spec))
    if spec.get("scouts"):
        os.environ["OPENCLAW_FACTORY_SCOUT_TRACE"] = str(folder / "scout.jsonl")
    with session_lock(folder / "worker.lock"):
        began = time.time()
        target = folder / "result.json"
        if target.exists() and load(target).get("closed"):
            return load(target)
        info = launch(folder, spec, Path(config["receipt"]), deadline)
        controller = FactorySession(info["session"])
        controller.bind(game_id=config["run_id"] + "-" + spec["id"], binding_id=info["binding_id"],
                        run_id=info["native_run_id"], objective=spec["question"],
                        player=controller.state()["player"] if controller.path.exists() else "luna",
                        deadline=deadline, stationary=spec["mode"] in ("pause", "stationary"))
        if not target.exists():
            playable = time.time()
            try:
                info["setup"] = factory_player.verify(folder, spec, run_id=info["native_run_id"])
                result = perform(folder, config, spec, controller, info)
            except ValueError as exc:
                # A rejected decision is terminal for this attempt. Ambiguous
                # transport errors stay reconnectable on the original request.
                state = controller.state()
                result = dict(case=spec["id"], session=info["native_run_id"],
                              outcome="interrupted", evidence=f"Invalid decision or observation: {exc}",
                              end=sample(state), pending=state.get("pending"))
            except (TimeoutError, subprocess.TimeoutExpired):
                state = controller.state()
                result = dict(case=spec["id"], session=info["native_run_id"],
                              outcome="interrupted", evidence="Campaign deadline reached",
                              end=sample(state), pending=state.get("pending"))
            result.update(started=info.get("started", began), playable=playable, ended=time.time(),
                          setup=info.get("setup"), wait_policy=factory_player.wait_policy(spec))
            save(target, result)
        result = load(target)
        close = controller.close(result["evidence"][:500], wait_seconds=60)
        result.update(closed=close["phase"] == "closed", closure=close.get("error"),
                      finished=time.time(), admin_steps=len(close.get("close_steps", [])))
        save(target, result)
        return result



def validate(cases, slots):
    ids = set()
    for spec in cases:
        name = spec["id"]
        if not re.fullmatch(r"[a-z0-9][a-z0-9_-]{0,62}", name) or name in ids:
            raise ValueError(f"Bad or repeated case ID {name}")
        ids.add(name)
        if spec["mode"] not in ("stationary", "scout_walk", "pause", "return", "explore"):
            raise ValueError("Invalid play mode")
        if not spec.get("question", "").strip() or not spec.get("world", "").strip():
            raise ValueError("A prepared world and a question are required")
        if spec["mode"] in ("stationary", "scout_walk") and (
                type(spec.get("turns")) is not int or spec["turns"] < 1):
            raise ValueError("A positive observation window is required")
        if spec["mode"] == "scout_walk" and not spec.get("walk"):
            raise ValueError("Walking comparison needs a route")
        if spec.get("scouts") and spec["mode"] not in ("stationary", "scout_walk"):
            raise ValueError("Scout observation requires a stationary or walking case")
        factory_player.settings(spec)
        if "visit_and_return" in spec and (spec["mode"] != "explore"
                or not factory_player.point(spec["visit_and_return"])):
            raise ValueError("A visit needs an exploration case and a map square")
        if "damage_after" in spec and (spec.get("interrupt_response") or spec.get("challenge")):
            raise ValueError("Measure damage separately from a handoff or a reaction to an interruption")
        if spec.get("interrupt_response") and (spec["mode"] != "stationary" or spec.get("scouts")
                or spec["turns"] < 60 or spec.get("challenge")
                or spec["interrupt_response"] not in ("stop", "flee") or factory_player.wait_policy(spec) != "stop"):
            raise ValueError("Interruption tests need a separate stationary case and the stop policy")
        if factory_player.wait_policy(spec) not in ("stop", "safe", "ignore"):
            raise ValueError("Unknown interruption policy")
        if type(spec.get("max_actions", 32)) is not int or spec.get("max_actions", 32) < 1:
            raise ValueError("Expected a positive limit on actions")
    if not cases or type(slots) is not int or slots < 1:
        raise ValueError("Choose at least one game and slot")
    roles = [s.get("challenge") for s in cases]
    if any(roles) and (len(roles) != 2 or set(roles) != {"wait","other"} or slots < 2):
        raise ValueError("Handoff demonstration requires the two concurrent roles")


def run_child(folder, deadline):
    cmd = [sys.executable, "-B", str(Path(__file__).resolve()), "worker", str(folder)]
    try:
        # Private subprocesses keep game and observer environments independent.
        done = subprocess.run(cmd, capture_output=True, text=True, timeout=remaining(deadline)+90)
        if done.returncode:
            raise RuntimeError(done.stderr[-1400:])
        return load(folder / "result.json")
    except (TimeoutError, subprocess.TimeoutExpired, RuntimeError) as exc:
        save(folder / "error.json", {"error": str(exc), "at":time.time()})
        return dict(case=folder.name, outcome="error", evidence=str(exc))


def campaign(folder, request, receipt, slots=2):
    from factory_build import data_digest, file_hash
    from startup_harness import repo_root
    folder = folder.resolve()
    folder.mkdir(mode=0o700, parents=True, exist_ok=True)
    cases = request["cases"]
    validate(cases, slots)
    with session_lock(folder / "campaign.lock"):
        config = dict(request, receipt=str(receipt.resolve()))
        path = folder / "campaign.json"
        if path.exists():
            if load(path) != config:
                raise ValueError("Campaign already bound to another run or deadline")
        else:
            save(path, config)
        info = load(receipt)
        if info["executable_sha256"] != file_hash(Path(info["executable_path"])):
            raise ValueError("Game binary changed")
        if info.get("data_sha256") != data_digest(repo_root()):
            raise ValueError("Game data changed")
        for spec in cases:
            (folder / spec["id"]).mkdir(mode=0o700, exist_ok=True)
        with ThreadPoolExecutor(max_workers=slots) as pool:
            jobs = [pool.submit(run_child,folder / spec["id"],config["deadline"]) for spec in cases]
            results = [j.result() for j in jobs]
        findings = [f for r in results for f in r.pop("findings", [])]
        from factory_objectives import link_comparisons
        result = dict(run_id=request["run_id"], projection=request.get("projection"),
                      build=info["executable_sha256"], data=info["data_sha256"],
                      runs=results, findings=link_comparisons(findings))
        if any(s.get("challenge") for s in cases):
            result["handoff"] = False
        if (folder / "handoff.json").exists():
            handoff = load(folder / "handoff.json")
            a = handoff["original"]
            b = handoff["other"]["game"]
            active = load(folder / "active.json")
            result["handoff"] = (handoff.get("native") is not None and bool(handoff.get("native_end"))
                and handoff["delivery"] == "active" and handoff["still_pending"]
                and handoff["native"]["at"] * 1_000_000 <= active["at"] <= handoff["other"]["start"]
                and all(r.get("closed") and r["outcome"] == "pass" for r in results)
                and any(r["game"] == b and r["actions"] == 1
                        and r["end"]["turn"] == r["start"]["turn"] + 1 for r in results)
                and handoff["request"] == handoff["result"]["request_id"]
                and handoff["stale_rejected"] and a == handoff["after"]
                and all(left and right and left != right for left, right in zip(a,b))
                and any(r.get("end",{}).get("player") == "replacement-luna"
                        and r["actions"] == 2 and r["end"]["action"] == "world.pause"
                        and r["end"]["turn"] == handoff["result"]["turn"] + 1
                        and r["end"]["request_id"] != handoff["request"] and r["game"] == a
                        for r in results))
        save(folder / "report.json", result)
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("op", choices=("run","lite","worker","status","close"))
    parser.add_argument("path", type=Path)
    args = parser.parse_args()
    path = args.path.resolve()
    if args.op == "worker":
        worker(path)
        return 0
    if args.op == "status":
        report = path / "report.json"
        print(report.read_text() if report.is_file() else json.dumps(
            {p.parent.name:load(p)["status"] for p in path.glob("*/launch.json")}))
        return 0
    if args.op == "close":
        with session_lock(path / "worker.lock"):
            session = FactorySession(load(path / "launch.json")["session"])
            state = session.close(wait_seconds=60)
            print(json.dumps({k:state.get(k) for k in ("phase","error")}))
            return int(state["phase"] != "closed")
    settings = load(path)
    if args.op == "lite":
        from factory_build import build_product
        request = json.load(sys.stdin)
        if request["op"] not in ("discover","play") or not re.fullmatch("[0-9a-f]{64}",request["run_id"]):
            raise ValueError("Invalid Lite session")
        from startup_harness import repo_root
        if request["op"] == "play" and not request.get("native_binary"):
            raise ValueError("No frozen native executable for candidate")
        verify_projection(repo_root(), Path.cwd(), request)
        receipt = build_product(Path(settings["build"]), request["deadline"],
                                expected_test=request.get("native_binary"))
        verify_projection(repo_root(), Path.cwd(), request)
        # Leave time to finish only this campaign's terminal sessions even
        # when Lite enforces the outer deadline on the whole process group.
        request["deadline"] -= 75
        folder = Path(settings["root"]) / request["run_id"]
    else:
        folder = Path(settings["root"])
        request = {k:settings[k] for k in ("deadline","cases","run_id")}
        receipt = Path(settings["receipt"])
    report = campaign(folder, request, receipt, settings.get("slots", 2))
    for row in report["runs"]:
        if not row.get("closed"):
            print(f"{row.get('case')}: {row.get('closure') or row['evidence']}", file=sys.stderr)
    print(json.dumps(report,indent=2))
    return int(any(not row.get("closed") for row in report["runs"]) or not report.get("handoff",True))


if __name__ == "__main__":
    sys.exit(main())
