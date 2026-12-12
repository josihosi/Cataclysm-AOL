"""Exercise the actual play client with temporary file-bridge spools. No game."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import play_cli
from factory_session import FactorySession


PAUSE = {"action": "world.pause"}
MOVE = {"action": "world.move.east"}
WAIT = {"action": "wait", "minutes": 1, "policy": "stop"}
WORLD = [{"id": name, "stable_id": ""} for name in (
    "world.pause", "world.move.east", "world.wait", "world.save_quit", "world.debug")]
WORLD.append({"id": "world.move.west", "enabled": False})
YES = [{"id": "prompt.choose", "stable_id": "option:1", "label": "Yes"}]


class Game:
    def __init__(self, path, *, stationary=False):
        self.path = path
        (path / "requests").mkdir(parents=True)
        (path / "responses").mkdir()
        self.assignment = dict(game_id=path.name, run_id="run-" + path.name, player="first",
                               binding_id="bound-" + path.name, objective="Check in by radio",
                               deadline=time.time() + 1800, stationary=stationary)
        self.write("bridge.manifest.json", {"binding_id": self.assignment["binding_id"]})
        self.status()
        self.session = FactorySession(path)
        self.session.bind(**self.assignment)

    def write(self, name, value):
        (self.path / name).write_text(json.dumps(value), encoding="utf-8")

    def status(self, state="ready", **fields):
        self.write("status.json", dict(binding_id=self.assignment["binding_id"], state=state,
                                       session_descriptor={"run_id": self.assignment["run_id"]}, **fields))

    def requests(self):
        return [json.loads(p.read_text())["request"] for p in (self.path / "requests").glob("*.json")]

    def response(self, rid, data, *, binding=None):
        raw = json.dumps(data).encode()
        path = f"responses/{rid}.json"
        (self.path / path).write_bytes(raw)
        self.write(f"responses/{rid}.receipt.json", {
            "request_id": rid, "binding_id": binding or self.assignment["binding_id"],
            "session_generation": 0, "response_sha256": hashlib.sha256(raw).hexdigest(),
            "response_artifact": path,
        })

    def publish(self, turn=500, owner="world", actions=None, facts=None, *, interrupted=False,
                binding=None, pos=None, run=None):
        rid = self.session.state()["pending"]
        self.status()
        frame = {"observation_id": "frame-" + rid, "run_id": run or self.assignment["run_id"],
                 "game_turn": turn, "surface": {
                     "kind": owner,
                     "facts": ({"avatar": {"absolute_ms": pos or [1, 2, 0]}, "private_plan": "DO NOT SHOW"}
                               if facts is None else facts),
                     "actions": WORLD if actions is None else actions}}
        if interrupted:
            frame["continuation"] = {"state": "released"}
            frame = {"state": "interrupted", "session_state": "active",
                     "unused_authority": "released", "terminal_observation": frame}
        self.response(rid, {"ok": not interrupted, "result": frame}, binding=binding)

    def start(self):
        assert self.session.ready()["phase"] == "pending"
        self.publish()
        return self.session.ready()


class FactorySessionTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.a = Game(self.root / "A")
        self.s = self.a.session

    def test_only_visible_hostiles_supply_escape_distances(self):
        session = self.a.session
        self.assertEqual(session.ready()["phase"], "pending")
        visible = [{"name": "dog", "absolute_ms":[3,4,0], "attitude":"hostile"},
                   {"name":"Casey", "absolute_ms":[1,1,0], "attitude":"friendly"}]
        self.a.publish(facts={"avatar":{"absolute_ms":[1,2,0]}, "visible_entities":json.dumps(visible),
                              "diagnostic_active_monsters":[{"absolute_ms":[1,3,0], "attitude":"hostile"}]})
        self.assertEqual(session.ready()["hostiles"], [[3,4,0]])

    def test_hot_takeover_independent_game_and_repeated_ready(self):
        a = self.a.start()
        self.assertNotIn("DO NOT SHOW", a["text"])
        self.assertEqual(a["pos"], [1, 2, 0])
        b = Game(self.root / "B")
        bturn = b.start()
        with self.assertRaises(ValueError):
            b.session.reply(a["ticket"], PAUSE)
        waiting = self.s.reply(a["ticket"], WAIT)
        self.assertEqual(waiting["delivery"], "queued")
        rid = waiting["pending"]
        self.a.status("awaiting_response", inflight_request_id=rid)
        self.a.write("active-request.json", dict(request_id=rid, binding_id="bound-A",
                                                run_id="run-A", session_generation=0))
        other = FactorySession(self.a.path)
        swap = other.takeover("replacement")
        self.assertEqual((swap["delivery"], swap["pending"]), ("active", rid))
        b.session.reply(bturn["ticket"], PAUSE)
        b.publish(501)
        self.assertEqual(b.session.ready()["turn"], 501)
        self.assertEqual(other.ready()["pending"], rid)
        self.a.publish(560)
        fresh = other.ready()
        self.assertEqual((fresh["player"], fresh["objective"]), ("replacement", a["objective"]))
        self.assertEqual(fresh["recent"][-1]["player"], "first")
        self.assertEqual(other.ready()["recent"], fresh["recent"])
        with self.assertRaisesRegex(ValueError, "stale"):
            self.s.reply(a["ticket"], PAUSE)
        other.reply(fresh["ticket"], PAUSE)
        self.assertCountEqual([r["action"] for r in self.a.requests()], ["game.observe", "game.wait", "game.act"])
        self.assertEqual(len(b.requests()), 2)

    def test_swap_before_reply_and_after_receipt(self):
        before = self.a.start()
        self.s.takeover("second")
        after = self.s.ready()
        self.assertEqual(before["frame"], after["frame"])
        with self.assertRaisesRegex(ValueError, "stale"):
            self.s.reply(before["ticket"], PAUSE)
        self.s.reply(after["ticket"], PAUSE)
        self.a.publish(501)
        self.assertEqual(self.s.takeover("third")["delivery"], "recorded")
        self.assertEqual(self.s.ready()["turn"], 501)
        self.assertEqual(len(self.a.requests()), 2)

    def test_explicit_unsafe_wait_is_translated_for_the_native_game(self):
        self.s.reply(self.a.start()["ticket"], dict(WAIT, policy="ignore"))
        wait, = [r["wait"] for r in self.a.requests() if "wait" in r]
        self.assertEqual(wait["danger_handling"], "ignore_danger_and_interruptions")

    def test_interruption_with_partial_minute_and_explicit_pause(self):
        first = self.a.start()
        for bad in ({"action": "wait", "minutes": 1}, dict(WAIT, policy="unknown"),
                    {"action": "world.wait"}, {"action": "world.save_quit"},
                    dict(WAIT, minutes=True), {"action": "world.move.west"}, {"action": "world.debug"}):
            with self.assertRaises(ValueError):
                self.s.reply(first["ticket"], bad)
        self.s.reply(first["ticket"], WAIT)
        submitted = next(r["wait"] for r in self.a.requests() if "wait" in r)
        self.assertEqual(submitted["danger_handling"], "stop_on_interruption")
        self.a.publish(530, "activity_wait", [{"id": "activity.pause"}],
                       {"text": "You heard a distraction"}, interrupted=True)
        paused = self.s.ready()
        self.assertEqual((paused["owner"], paused["remaining_turns"]), ("activity_wait", 30))
        self.assertIn("distraction", paused["text"])
        self.assertEqual(self.s.ready()["ticket"], paused["ticket"])
        self.assertEqual(len(self.a.requests()), 2)
        self.s.reply(paused["ticket"], {"action": "activity.pause"})
        self.a.publish(530, "prompt", YES, {"text": "Stop waiting?"})
        prompt = self.s.ready()
        self.assertIn("Stop waiting?", prompt["text"])
        with self.assertRaises(ValueError):
            self.s.reply(prompt["ticket"], {"action": "prompt.choose", "target": "other"})
        self.s.reply(prompt["ticket"], {"action": "prompt.choose", "target": "option:1"})
        self.a.publish(530)
        remaining = self.s.ready()
        with self.assertRaises(ValueError):
            self.s.reply(remaining["ticket"], WAIT)
        self.s.reply(remaining["ticket"], PAUSE)
        self.a.publish(531)
        self.assertEqual(self.s.ready()["remaining_turns"], 29)
        self.assertEqual(sum(r["action"] == "game.wait" for r in self.a.requests()), 1)

    def test_lost_output_recovers_cached_response_once(self):
        self.s.reply(self.a.start()["ticket"], dict(WAIT, policy="safe"))
        self.a.publish(560)
        # Native client collected it. Controller died before recording progress.
        play_cli.PlayerClient(self.a.path).collect()
        state = FactorySession(self.a.path).ready()
        self.assertEqual(state["remaining_turns"], 0)
        self.assertEqual(self.s.ready()["turn"], 560)
        self.assertEqual(len(self.a.requests()), 2)
        request = next(r["wait"] for r in self.a.requests() if "wait" in r)
        self.assertEqual(request["danger_handling"], "handle_classified_non_dangerous")

    def test_interrupted_before_send_never_guesses_or_replays(self):
        first = self.a.start()
        with patch.object(play_cli.Bridge, "send_request", side_effect=OSError("crash")):
            with self.assertRaises(OSError):
                self.s.reply(first["ticket"], PAUSE)
        rid = self.s.state()["pending"]
        self.assertTrue(rid)
        state = FactorySession(self.a.path).ready()
        self.assertEqual((state["phase"], state["pending"]), ("uncertain", rid))
        self.assertIsNone(self.s.ready()["ticket"])
        self.s.close(wait_seconds=0)
        self.assertEqual(len(self.a.requests()), 1)

    def test_pending_client_file_lost_resume_exact_envelope(self):
        rid = self.s.reply(self.a.start()["ticket"], PAUSE)["pending"]
        (self.a.path / "play-client.json").unlink()
        restart = FactorySession(self.a.path)
        self.assertEqual(restart.ready()["pending"], rid)
        self.a.publish(501)
        self.assertEqual(restart.ready()["turn"], 501)
        self.assertEqual(len(self.a.requests()), 2)

    def test_radio_continuity_only_visible_speech(self):
        self.s.ready()
        self.a.publish(501, "radio_chat", [{"id": "radio_chat.draft"}],
                       {"channel": 1, "status": "ready", "latest_reply": "Can you see the river?",
                        "private_plan": "DO NOT SHOW", "hidden_omt": [999, 999, 0]})
        live = self.s.ready()
        self.assertIn("Can you see the river?", live["text"])
        self.assertNotIn("DO NOT SHOW", live["text"])
        self.assertNotIn("999", live["text"])
        self.s.reply(live["ticket"], {"action": "radio_chat.draft", "params": {"text": "The bridge?"}})
        self.a.publish(501, "radio_chat", [{"id": "radio_chat.send"}], {"draft_ready": True})
        self.s.takeover("replacement")
        new = self.s.ready()
        self.assertEqual(new["recent"][-1]["draft"], "The bridge?")
        self.assertEqual(new["objective"], "Check in by radio")
        self.assertEqual(new["actions"], [{"action": "radio_chat.send"}])

    def test_displacement_cannot_silently_restart_stationary_check(self):
        c = Game(self.root / "control", stationary=True)
        c.session.reply(c.start()["ticket"], PAUSE)
        c.publish(501, pos=[3, 3, 0])
        first_loss = c.session.ready()["stationary_end"]
        self.assertEqual(first_loss["turn"], 501)
        c.session.reply(c.session.ready()["ticket"], PAUSE)
        c.publish(502, pos=[1, 2, 0])
        self.assertEqual(c.session.ready()["stationary_end"], first_loss)

    def test_dead_bridge_and_bad_receipt(self):
        rid = self.s.reply(self.a.start()["ticket"], PAUSE)["pending"]
        self.a.status("process_dead")
        self.assertEqual(self.s.ready()["phase"], "uncertain")
        self.a.publish(501, binding="bound-B")
        state = self.s.ready()
        self.assertEqual((state["pending"], state["error"]), (rid, "response_binding_mismatch"))
        self.assertEqual(len(self.a.requests()), 2)

    def test_deadline_assignment_and_lock(self):
        state = self.a.start()
        with self.assertRaises(ValueError):
            self.s.bind(**dict(self.a.assignment, objective="Different task"))
        with play_cli.session_lock(self.s.lock):
            with self.assertRaisesRegex(ValueError, "another_play_client"):
                self.s.reply(state["ticket"], PAUSE)
        with patch("time.time", return_value=self.a.assignment["deadline"]):
            with self.assertRaises(ValueError):
                self.s.reply(state["ticket"], PAUSE)
            self.assertEqual(self.s.ready()["phase"], "expired")
        self.assertEqual(len(self.a.requests()), 1)

    def test_wrong_game_and_reentry_are_rejected(self):
        self.s.ready()
        self.a.publish(run="run-B")
        with self.assertRaisesRegex(ValueError, "unbound_observation"):
            self.s.ready()
        self.a.status(session_generation=1)
        with self.assertRaisesRegex(ValueError, "bound_game_changed"):
            self.s.ready()
        self.assertEqual(len(self.a.requests()), 1)

    def test_stationary_baseline_and_emergency_exit(self):
        c = Game(self.root / "control", stationary=True)
        frame = c.start()
        with self.assertRaisesRegex(ValueError, "leave_reason"):
            c.session.reply(frame["ticket"], MOVE)
        c.session.reply(frame["ticket"], PAUSE)
        c.publish(501)
        here = c.session.ready()
        self.assertIsNone(here["stationary_end"])
        c.session.reply(here["ticket"], dict(MOVE, leave="nearby danger"))
        c.publish(502, pos=[2, 2, 0])
        end = c.session.ready()["stationary_end"]
        self.assertEqual((end["turn"], end["pos"], end["reason"]), (501, [1, 2, 0], "nearby danger"))

    def test_native_close_only_once_and_never_reopen(self):
        frame = self.a.start()
        self.s.end("observed")
        self.assertEqual(self.s.ready()["phase"], "ended")
        with self.assertRaises(ValueError):
            self.s.reply(frame["ticket"], PAUSE)
        steps = [(("prompt", YES, {"text": "Save and quit?"}), "world.save_quit"),
                 (("main_menu", [{"id": "main_menu.quit"}], {}), "prompt.choose"),
                 (("prompt", YES, {"text": "Really quit?"}), "main_menu.quit"),
                 (("process_exited", [], {}), "prompt.choose")]
        for surface, expected in steps:
            result = self.s.close(wait_seconds=0.1)
            self.assertEqual(result["submitted"], expected)
            self.a.publish(500, *surface)
        finish = self.s.close(wait_seconds=0.1)
        self.assertEqual(finish["submitted"], "run.finish")
        self.a.response(finish["pending"], {"ok": True, "result": {
            "schema": "caol-cockpit-live-final-v1", "state": "finished"}})
        self.a.status("safe_to_cleanup")
        self.assertEqual(self.s.close()["phase"], "closed")
        self.assertEqual(self.s.ready()["phase"], "closed")
        self.assertEqual(self.s.close()["phase"], "closed")
        self.assertEqual(len(self.a.requests()), 6)

    def test_stale_close_gets_a_new_observation_before_another_choice(self):
        self.a.start()
        request = self.s.close(wait_seconds=0)
        self.a.response(request["pending"], {"ok": False, "error": "native_action_rejected",
                                             "receipt": {"native_receipt": {
                                                 "action_id": "world.save_quit", "accepted": False,
                                                 "rejection_reason": "stale_frame"}}})
        refresh = self.s.close(wait_seconds=0.1)
        self.assertEqual(refresh["submitted"], "game.observe")
        self.a.publish(500)
        new = self.s.close(wait_seconds=0.1)
        self.assertEqual(new["submitted"], "world.save_quit")
        attempts = [r for r in self.a.requests() if r.get("action_id") == "world.save_quit"]
        self.assertEqual(len(attempts), 2)
        self.assertNotEqual(attempts[0]["observation_id"], attempts[1]["observation_id"])

    def test_no_blind_confirmation(self):
        self.a.start()
        self.s.close(wait_seconds=0)
        self.a.publish(501, "prompt", YES, {"text": "Discard changes?"})
        self.assertEqual(self.s.close()["error"], "unrecognized_shutdown_control")
        self.assertEqual(len(self.a.requests()), 2)


class ScratchRecoveryTest(unittest.TestCase):
    def test_external_registry_recovers_only_the_bound_scratch_run(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            session = root / "runs" / "game-a" / "bridge-sessions" / "selected"
            session.mkdir(parents=True)
            profile = root / "checkout" / ".userdata" / "scratch-a"
            run = profile / "harness_runs" / "run-a-time"
            run.mkdir(parents=True)
            owner = {"binding_id": "bridge-a", "run_id": "run-a", "userdir": str(profile),
                     "log_paths": {"native_semantic_events": {
                         "scope": "run_bound", "path": str(run / "semantic.native.events.jsonl")}}}
            (session / "game-process.json").write_text(json.dumps(owner))
            bridge = play_cli.Bridge(session, ["unused"], binding_id="bridge-a")
            descriptor = {"schema": "caol-cockpit-live-session-v1", "entry_mode": "cockpit_live_session",
                          "run_id": "run-a", "binding_id": "native", "bridge_binding_id": "bridge-a"}
            name = "operate.cockpit_live_session.json"
            other = run.parent / "other"
            other.mkdir()
            (other / name).write_text(json.dumps(descriptor))
            (run / name).write_text(json.dumps(dict(descriptor, run_id="run-b")))
            self.assertIsNone(bridge._durable_session_descriptor())
            (run / name).write_text(json.dumps(dict(descriptor, bridge_binding_id="bridge-b")))
            self.assertIsNone(bridge._durable_session_descriptor())
            (run / name).write_text(json.dumps(descriptor))
            self.assertEqual(bridge._durable_session_descriptor(), descriptor)
            bridge._child_started_ns = (run / name).stat().st_mtime_ns + 1
            self.assertIsNone(bridge._durable_session_descriptor())


if __name__ == "__main__":
    unittest.main()
