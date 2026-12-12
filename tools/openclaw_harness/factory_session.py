"""One durable player per already-launched CAOL scratch game.

Bind the session directory once with launch_scratch's binding_id and
native_run_id (status.json binding_id and session_descriptor.run_id).
Use ready() to get/collect the current frame. Echo its ticket separately
from the chosen action. A native choice has action and optional target
(stable_id) and params (string map). A bounded wait has action="wait",
minutes and policy="stop", "safe" or "ignore". A stationary observer can flee with
an explicit leave reason on a movement action, ending that observation.

takeover() replaces the player without collecting input. end() seals play.
Only the operator calls close(), which requests ordinary native save/quit
then main-menu quit and reports an outcome after exit. No launch, reentry,
abort, or force-kill fallback. Use the same session directory after a crash.
"""
from __future__ import annotations

import json
import math
import time
from pathlib import Path

import play_cli as cli
from cockpit_file_bridge import _atomic_json, _bridge_identity_error
from gameplay_display import world_look


_DURATIONS = {1: "1m", 5: "5m", 30: "30m", 60: "1h", 120: "2h",
              180: "3h", 360: "6h", 1440: "day"}
_POLICIES = {"stop": "stop_on_interruption", "safe": "handle_classified_non_dangerous",
             "ignore": "ignore_danger_and_interruptions"}
_QUIT = {"world": "world.save_quit", "main_menu": "main_menu.quit"}


def _read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def _text(value):
    return isinstance(value, str) and bool(value.strip())


def _position(facts):
    pos = facts.get("avatar", {}).get("absolute_ms")
    if isinstance(pos, list) and len(pos) == 3 and all(type(n) is int for n in pos):
        return pos


def _visible_hostiles(facts):
    """Expose only the positions already visible to the player in this frame."""
    rows = facts.get("visible_entities", [])
    if isinstance(rows, str):
        try:
            rows = json.loads(rows)
        except ValueError:
            return []
    if not isinstance(rows, list):
        return []
    positions = []
    for row in rows:
        if isinstance(row, dict) and row.get("attitude") == "hostile":
            pos = row.get("absolute_ms")
            if isinstance(pos, list) and len(pos) == 3 and all(type(n) is int for n in pos):
                positions.append(pos)
    return positions


def _situation(snapshot):
    """Project player-visible text. Never dump a raw surface, save, or runner log."""
    current = snapshot["current"]
    facts = current["facts"]
    if snapshot["owner"] == "world":
        text = world_look(snapshot, show_controls=False, show_local_map=True)
        text = text.partition("\nControls unchanged")[0].partition("\nCurrent avatar-visible tiles only;")[0]
        messages = facts.get("messages", [])
        if isinstance(messages, list):
            for item in messages[-3:]:
                line = item.get("text") if isinstance(item, dict) else item
                if _text(line):
                    text += "\n" + line[:240]
        return text[:4800]
    keys = ("title", "text", "prompt", "description", "message", "question",
            "distraction_type", "channel", "selected_channel", "tuned_channel", "status", "storm_warning",
            "latest_reply_speaker", "latest_reply", "draft_ready", "activity", "remaining")
    lines = [snapshot["owner"]]
    if snapshot["owner"] == "menu":
        if facts.get("filter"):
            lines.append(f"Current filter: {facts['filter']}")
        if facts.get("text") == "Nonvalid":
            lines.append("In a mutation list, validity describes the trait definition. "
                         "The (active) marker shows what the character has.")
        # uilist publishes both select and choose for a row. A disabled
        # operation can still carry a visible status, never an input grant.
        selected = facts.get("selected_stable_id")
        visible = []
        for row in current["actions"]:
            label = row.get("label")
            if (row.get("id") in ("menu.select", "menu.choose") and not row.get("enabled", True)
                    and _text(label) and (label.endswith(" (active)")
                                         or selected and row.get("stable_id") == selected)):
                visible.append(label)
        lines.extend(dict.fromkeys(visible))
    if snapshot["owner"] == "activity_wait":
        lines.append("Activity in progress. Pause opens a cancellation question.")
    for key in keys:
        value = facts.get(key)
        if isinstance(value, (str, int)) and value != "":
            lines.append(f"{key}: {value}")
    return "\n".join(lines)[:3200]


def _enabled(snapshot):
    return [a for a in snapshot["current"]["actions"] if a.get("enabled", True)]


def _choices(snapshot, state, operations):
    if snapshot["owner"] == "main_menu":
        return []
    stationary = state["stationary"] and not state["stationary_end"]
    choices = []
    for native in _enabled(snapshot):
        name = native["id"]
        if name == "world.wait":
            minutes = [n for n in _DURATIONS if not state["remaining_turns"]
                       or n * 60 <= state["remaining_turns"]]
            if minutes and operations.get("game.wait", True) and type(state["turn"]) is int:
                choices.append({"action": "wait", "minutes": minutes, "policy": list(_POLICIES)})
            continue
        if (not operations.get("game.act", True) or name in _QUIT.values()
                or name == "world.quicksave" or name.startswith(("wait.", "debug.", "world.debug", "main_menu.", "run."))):
            continue
        choice = {"action": name}
        if native.get("stable_id"):
            choice["target"] = native["stable_id"]
        if native.get("label"):
            choice["label"] = native["label"]
        if stationary:
            if name.startswith("world.move."):
                choice["requires_leave_reason"] = True
            elif name not in ("world.pause", "activity.pause", "prompt.choose", "prompt.cancel",
                              "prompt.acknowledge", "activity.stop", "activity.continue", "activity.ignore"):
                continue
        choices.append(choice)
    if snapshot["owner"] == "activity_wait":
        choices.append({"action": "game.observe"})
    return choices


def _validate(action, choices):
    if not isinstance(action, dict):
        raise ValueError("action_object_required")
    choice = next((c for c in choices if c["action"] == action.get("action")
                   and c.get("target") == action.get("target")), None)
    if not choice:
        raise ValueError("action_or_target_not_available")
    if choice["action"] == "wait":
        if (set(action) != {"action", "minutes", "policy"} or
                type(action["minutes"]) is not int or action["minutes"] not in choice["minutes"]
                or action["policy"] not in choice["policy"]):
            raise ValueError("choose_available_minutes_and_wait_policy")
        return
    params = action.get("params", {})
    if not isinstance(params, dict) or not all(_text(k) and isinstance(v, str)
                                               for k, v in params.items()):
        raise ValueError("invalid_parameters")
    allowed = {"action", "target", "params"}
    if choice.get("requires_leave_reason"):
        if not _text(action.get("leave")):
            raise ValueError("stationary_observation_requires_leave_reason")
        allowed.add("leave")
    if set(action) - allowed:
        raise ValueError("unexpected_action_fields")


class _Client(cli.PlayerClient):
    """Mirror the exact native request ID before Bridge.send_request can run."""
    on_pending = None

    def save(self):
        if self.on_pending and self.state.get("pending"):
            self.on_pending(self.state["pending"]["request_id"])
            self.on_pending = None
        super().save()


class FactorySession:
    def __init__(self, session_dir):
        self.session = Path(session_dir)
        self.path = self.session / "factory-session.json"
        self.lock = self.session / "play-client.lock"

    def state(self):
        """Read the last durable snapshot without claiming, collecting or sending."""
        return _read(self.path)

    def _status(self, state):
        status = _read(self.session / "status.json")
        descriptor = status.get("session_descriptor") or {}
        if (status.get("binding_id") != state["binding_id"]
                or status.get("session_generation", 0) != state["generation"]
                or status.get("bridge_pid") != state["bridge_pid"]
                or status.get("bridge_process_generation") != state["bridge_process_generation"]
                or descriptor.get("run_id", state["run_id"]) != state["run_id"]):
            raise ValueError("bound_game_changed")
        return status

    def _open(self, state):
        status = self._status(state)
        client = _Client(self.session)
        if client.binding != state["binding_id"] or client.reentered:
            raise ValueError("bound_game_changed")
        pending = (client.state.get("pending") or {}).get("request_id")
        if pending and pending != state["pending"]:
            raise ValueError("unowned_pending_request")
        latest = client.state.get("last_request_id")
        if latest and latest not in (state["request_id"], state["pending"]):
            raise ValueError("unowned_completed_request")
        if state["request_id"] and not latest and not state["pending"]:
            raise ValueError("lost_client_state_no_current_grant")
        return client, status

    def bind(self, *, game_id, binding_id, run_id, objective, player, deadline, stationary=False):
        if (not all(map(_text, (game_id, binding_id, run_id, objective, player)))
                or type(deadline) not in (float, int) or not math.isfinite(deadline)
                or type(stationary) is not bool):
            raise ValueError("invalid_assignment")
        assignment = dict(game_id=game_id, binding_id=binding_id, run_id=run_id,
                          objective=objective, deadline=deadline, stationary=stationary)
        with cli.session_lock(self.lock):
            if self.path.exists():
                state = self.state()
                if any(state[k] != v for k, v in assignment.items()) or player != state["player"]:
                    raise ValueError("assignment_changed_use_takeover_to_replace_player")
                return state
            status = _read(self.session / "status.json")
            if status["state"] != "ready" or (status.get("session_descriptor") or {}).get("run_id") != run_id:
                raise ValueError("expected_run_not_ready")
            state = dict(assignment, generation=status.get("session_generation", 0),
                         bridge_pid=status.get("bridge_pid"),
                         bridge_process_generation=status.get("bridge_process_generation"),
                         player=player, decision=1, phase="bound", ticket=None, pending=None,
                         delivery=None, request_id=None, frame=None, pos=None, turn=None,
                         owner=None, recent=[], remaining_turns=0, stationary_end=None)
            self._open(state)
            _atomic_json(self.path, state)
            return state

    def takeover(self, new_player):
        with cli.session_lock(self.lock):
            state = self.state()
            if not _text(new_player) or new_player == state["player"] or state.get("end_reason"):
                raise ValueError("new_player_and_live_assignment_required")
            _, status = self._open(state)
            state.update(player=new_player, decision=state["decision"] + 1, ticket=None)
            if state["pending"]:
                state["delivery"] = self._delivery(state, status)
            elif state["phase"] == "ready":
                state["phase"] = "bound"
            _atomic_json(self.path, state)
            return state

    def _delivery(self, state, status):
        rid = state["pending"]
        if (self.session / "responses" / (rid + ".receipt.json")).is_file():
            return "recorded"
        if (self.session / "responses" / (rid + ".json")).is_file():
            return "unknown"  # Result appearing, receipt not yet committed.
        if status["state"] == "awaiting_response" and status.get("inflight_request_id") == rid:
            try:
                active = _read(self.session / "active-request.json")
            except FileNotFoundError:
                return "unknown"
            if (active.get("request_id") == rid and active.get("binding_id") == state["binding_id"]
                    and active.get("run_id") == state["run_id"]
                    and active.get("session_generation") == state["generation"]):
                return "active"
        if (self.session / "requests" / (rid + ".json")).is_file():
            return "queued"
        return "unknown"

    def _dispatch(self, state, client, action, seconds, *, status=None):
        """No action is replayed. A crash before publication leaves a durable ID to investigate."""
        name = action["action"]

        def remember(request_id):
            state.update(pending=request_id, phase="pending", delivery="unknown",
                         ticket=None, decision=state["decision"] + 1, submitted=name,
                         submitted_by=state["player"])
            if name == "radio_chat.draft":
                state["draft"] = action.get("params", {}).get("text", "")[:400]
            if action.get("leave"):
                state["stationary_end"] = dict(reason=action["leave"], turn=state["turn"],
                                               pos=state["pos"], action=name)
            if name == "wait" and not state["remaining_turns"]:
                state["target_turn"] = state["turn"] + 60 * action["minutes"]
                state["remaining_turns"] = 60 * action["minutes"]
            _atomic_json(self.path, state)

        client.on_pending = remember
        if name == "ready":
            return client.ready(status, seconds)
        if name == "game.observe":
            return client.submit({"action": name}, seconds)
        if name == "run.finish":
            return client.finish(None, seconds, outcome=state["outcome"])
        if name == "wait":
            minutes = action["minutes"]
            return client.wait(target_game_minutes=None, target_delta_game_minutes=minutes,
                               duration_action="wait." + _DURATIONS[minutes],
                               bound_maximum=minutes, bound_basis="game_mechanic",
                               bound_source=f"Player requested {minutes} game minutes",
                               danger_handling=_POLICIES[action["policy"]], wait_seconds=seconds)
        return client.act(name, action.get("target"), action.get("params", {}), seconds)

    def _settle(self, state, client, result):
        """One progress event per authenticated receipt, including released interruptions."""
        rid = state["pending"]
        if not rid:
            return
        if client.state.get("last_request_id") != rid:
            status = self._status(state)
            state["delivery"] = self._delivery(state, status)
            issue = result.get("error") or _bridge_identity_error(status)
            if status["state"] not in ("ready", "awaiting_response"):
                issue = status["state"]
            if issue or state["delivery"] == "unknown":
                state.update(phase="uncertain", error=issue or "delivery_unconfirmed")
            else:
                state.update(phase="pending")
                state.pop("error", None)
            return

        previous = state["turn"]
        previous_frame = state["frame"]
        state.update(request_id=rid, pending=None, delivery="collected", ticket=None, frame=None)
        snapshot = client.display_snapshot()
        if client.state.get("observation_id"):
            self._snapshot(client, state)
            turn = snapshot.get("game_turn")
            pos = _position(snapshot["current"]["facts"])
            if state["stationary"] and not state["stationary_end"] and pos and state["pos"] and pos != state["pos"]:
                state["stationary_end"] = dict(reason="observed displacement", turn=turn, pos=pos,
                                               previous_pos=state["pos"])
            state.update(frame=client.frame(), owner=snapshot["owner"], turn=turn,
                         pos=pos or state["pos"], pos_current=pos is not None)
            if "target_turn" in state and type(turn) is int:
                state["remaining_turns"] = max(0, state["target_turn"] - turn)
                if state["remaining_turns"] == 0:
                    del state["target_turn"]
        elif client.state.get("process_exited"):
            state.update(owner="process_exited", frame=client.state.get("terminal_observation_id"),
                         pos_current=False)
        else:
            state.update(owner=None, pos_current=False)

        response = result.get("response") or {}
        outcome = response.get("outcome") or {}
        chain = outcome.get("chain") or {}
        receipt = response.get("receipt") or {}
        native = outcome.get("native_receipt") or receipt.get("native_receipt") or receipt
        event = dict(action=state["submitted"], player=state["submitted_by"],
                     request_id=rid, before=previous, turn=state["turn"], owner=state["owner"],
                     pos=state["pos"] if state.get("pos_current") else None,
                     result=chain.get("state") or result.get("state"))
        if "accepted" in native:
            event["accepted"] = native["accepted"]
        if state["submitted"] == "radio_chat.draft" and "draft" in state:
            event["draft"] = state.pop("draft")
        if native.get("accepted") is False:
            event["rejection"] = native.get("rejection_reason")
            if (event["rejection"] in ("wrong_surface", "stale_frame") and state.get("close_steps")
                    and native.get("action_id") == state["submitted"]):
                state["rejected_close"] = [state["close_steps"][-1], previous_frame]
        if chain.get("state") == "interrupted":
            event["interruption"] = str(chain.get("reason", "interrupted"))[:160]
        state.update(recent=(state["recent"] + [event])[-5:], phase="bound")
        state.pop("error", None)

    def _snapshot(self, client, state):
        snapshot = client.display_snapshot()
        if (not snapshot or snapshot.get("run_id") != state["run_id"]
                or str(snapshot["current"]["observation_id"]) != client.frame()):
            raise ValueError("unbound_observation")
        return snapshot

    def _recover(self, state, client, status, seconds):
        rid = state["pending"]
        if rid:
            if _bridge_identity_error(status) or self._delivery(state, status) == "unknown":
                seconds = 0
            result = client.resume(rid, seconds)
        elif client.state.get("last_request_id") and not client.state.get("observation_id"):
            # A revoked grant requires a new observation, never replay the input.
            if state.get("submitted") in ("ready", "game.observe"):
                state.update(phase="uncertain", error="observation_unavailable")
                return
            result = self._dispatch(state, client, {"action": "game.observe"}, seconds)
        else:
            result = self._dispatch(state, client, {"action": "ready"}, seconds, status=status)
        self._settle(state, client, result)
        if not state["pending"] and result.get("error"):
            state.update(phase="uncertain", error=result["error"])
        elif not state["pending"] and state["phase"] == "uncertain":
            state.update(phase="bound")

    def _view(self, state, client):
        state["ticket"] = None
        extra = {}
        if state.get("end_reason"):
            state["phase"] = "closing" if "outcome" in state else "ended"
        elif not state["pending"]:
            if client.state.get("process_exited") or client.state.get("finished"):
                state.update(phase="ended", end_reason="native_exit")
            elif time.time() >= state["deadline"]:
                state.update(phase="expired")
            elif client.state.get("observation_id") and state["phase"] != "uncertain":
                status = self._status(state)
                issue = _bridge_identity_error(status)
                if issue or status["state"] != "ready":
                    state.update(phase="uncertain", error=issue or "bridge_not_ready")
                else:
                    snapshot = self._snapshot(client, state)
                    if state["frame"] != client.frame():
                        raise ValueError("stale_controller_frame")
                    state.pop("error", None)
                    ticket = {k: state[k] for k in ("game_id", "binding_id", "run_id",
                                                      "player", "decision", "frame")}
                    state.update(phase="ready", ticket=ticket)
                    if snapshot["owner"] == "world":
                        extra["hostiles"] = _visible_hostiles(snapshot["current"]["facts"])
                    extra.update(text=_situation(snapshot), actions=_choices(
                        snapshot, state, client.state.get("operation_availability", {})))
        _atomic_json(self.path, state)
        return {**state, **extra}

    def ready(self, wait_seconds=0):
        with cli.session_lock(self.lock):
            state = self.state()
            if state.get("end_reason") and not state["pending"]:
                return state
            client, status = self._open(state)
            if state["pending"] or time.time() < state["deadline"]:
                self._recover(state, client, status, min(wait_seconds, max(0, state["deadline"] - time.time())))
            return self._view(state, client)

    def reply(self, ticket, action, wait_seconds=0):
        with cli.session_lock(self.lock):
            state = self.state()
            if (not ticket or ticket != state["ticket"] or state["phase"] != "ready"
                    or state["pending"] or state.get("end_reason") or time.time() >= state["deadline"]):
                raise ValueError("stale_player_or_decision")
            client, status = self._open(state)
            if status["state"] != "ready" or _bridge_identity_error(status) or state["frame"] != client.frame():
                raise ValueError("bridge_or_frame_changed")
            snapshot = self._snapshot(client, state)
            _validate(action, _choices(snapshot, state, client.state.get("operation_availability", {})))
            seconds = min(wait_seconds, max(0, state["deadline"] - time.time()))
            result = self._dispatch(state, client, action, seconds)
            self._settle(state, client, result)
            return self._view(state, client)

    def end(self, reason):
        with cli.session_lock(self.lock):
            state = self.state()
            if not _text(reason):
                raise ValueError("end_reason_required")
            if not state.get("end_reason"):
                state.update(phase="ended", end_reason=reason, ticket=None)
                _atomic_json(self.path, state)
            return state

    def _close_choice(self, state, client):
        if client.state.get("process_exited"):
            return {"action": "run.finish"}
        snapshot = self._snapshot(client, state)
        controls = _enabled(snapshot)
        owner = snapshot["owner"]
        facts = snapshot["current"]["facts"]
        # A dead survivor has no world.save_quit. Advance only the native
        # postmortem sequence, never start another character.
        if (owner == "terminal" and str(facts.get("actual_death")).lower() == "true"
                and any(c["id"] == "terminal.confirm" for c in controls)):
            state["actual_death"] = True
            return {"action": "terminal.confirm"}
        if (owner == "prompt" and state.get("actual_death")
                and facts.get("text", "").removesuffix(" (Case Sensitive)") in (
                    "Watch the last moments of your life\u2026?", "Open diary for the last time?")):
            no = [c["stable_id"] for c in controls if c["id"] == "prompt.choose"
                  and c.get("label", "").casefold() == "no" and c.get("stable_id")]
            if len(no) == 1:
                return {"action": "prompt.choose", "target": no[0]}
        if (owner == "scrollable_text" and facts.get("native_owner") == "SCROLLABLE_TEXT"
                and any(c["id"] == "scrollable_text.close" for c in controls)):
            return {"action": "scrollable_text.close"}
        close = {"message_log": "message_log.close", "scores": "scores.close"}.get(owner)
        if close and state.get("actual_death") and any(c["id"] == close for c in controls):
            return {"action": close}
        name = _QUIT.get(owner)
        if name and any(c["id"] == name for c in controls):
            return {"action": name}
        if owner == "prompt" and state.get("quit_requested"):
            question = snapshot["current"]["facts"].get("text", "").strip()
            expected = {"world.save_quit": "Save and quit?", "main_menu.quit": "Really quit?"}
            if question.removesuffix(" (Case Sensitive)") == expected[state["quit_requested"]]:
                yes = [c for c in controls if c["id"] == "prompt.choose"
                       and c.get("label", "").strip().casefold() == "yes" and c.get("stable_id")]
                if len(yes) == 1:
                    return {"action": "prompt.choose", "target": yes[0]["stable_id"]}

    def close(self, reason="operator finished", wait_seconds=15, *, outcome=None):
        """Seal immediately. Only safe_to_cleanup after run.finish is closed."""
        self.end(reason)
        deadline = time.monotonic() + max(0, wait_seconds)
        with cli.session_lock(self.lock):
            state = self.state()
            if state["phase"] == "closed":
                return state
            state.setdefault("outcome", outcome or dict(summary=state["end_reason"],
                                                       verdict="inconclusive", citations=[], unknowns=[]))
            state.update(phase="closing")
            _atomic_json(self.path, state)
            client, status = self._open(state)
            while True:
                seconds = max(0, deadline - time.monotonic())
                status = self._status(state)
                if state["pending"]:
                    self._recover(state, client, status, seconds)
                elif client.state.get("finished"):
                    terminal = client.collect()
                    if terminal.get("state") == "finished":
                        state.update(phase="closed")
                        state.pop("error", None)
                        break
                    if not terminal["ok"] or not seconds:
                        state["error"] = terminal.get("state")
                        break
                    time.sleep(min(0.1, seconds))
                    continue
                elif (status["state"] == "awaiting_response" and seconds
                      and status.get("inflight_request_id") == state["request_id"]):
                    time.sleep(min(0.05, seconds))
                    continue
                elif status["state"] != "ready" or _bridge_identity_error(status):
                    state["error"] = _bridge_identity_error(status) or "bridge_not_ready"
                    break
                elif not client.state.get("observation_id") and not client.state.get("process_exited"):
                    self._recover(state, client, status, seconds)
                else:
                    choice = self._close_choice(state, client)
                    if not choice:
                        state["error"] = "unrecognized_shutdown_control"
                        break
                    name = choice["action"]
                    step = (state.get("quit_requested", "") + ":yes" if name == "prompt.choose" else name)
                    if name == "prompt.choose" and not state.get("quit_requested"):
                        step = "death:" + client.frame()
                    if name in ("scrollable_text.close", "terminal.confirm", "message_log.close", "scores.close"):
                        step += ":" + client.frame()
                    # Only a confirmed native stale rejection can authorize
                    # a second shutdown attempt, on a fresh matching choice.
                    rejected, old_frame = state.pop("rejected_close", (None, None))
                    tried = state.setdefault("close_steps", []).count(step)
                    if tried and (tried > 1 or rejected != step or client.frame() == old_frame):
                        state["error"] = "shutdown_step_already_attempted"
                        break
                    state["close_steps"].append(step)
                    if name in _QUIT.values():
                        state["quit_requested"] = name
                    result = self._dispatch(state, client, choice, seconds)
                    self._settle(state, client, result)
                state.update(phase="closing")
                _atomic_json(self.path, state)
                if state["pending"] or state.get("error") or time.monotonic() >= deadline:
                    break
            _atomic_json(self.path, state)
            return state
