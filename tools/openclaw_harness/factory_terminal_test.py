"""Postmortem shutdown through the real player client and a temporary bridge spool."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from factory_session import FactorySession
from factory_session_test import Game


def prompt_choices():
    return [{"id": "prompt.choose", "stable_id": "option:1", "label": "YES"},
            {"id": "prompt.choose", "stable_id": "option:2", "label": "NO"}]


class FactoryTerminalTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.game = Game(Path(temp.name) / "postmortem")
        self.session = self.game.session
        self.assertEqual(self.session.ready()["phase"], "pending")

    def publish(self, owner, actions, facts):
        rid = self.session.state()["pending"]
        self.assertTrue(rid)
        self.game.publish(501, owner, actions, facts)
        # One nonblocking call consumes the receipt, the next chooses a control.
        self.session.close("Observed terminal", wait_seconds=0)
        self.assertIsNone(self.session.state()["pending"])
        return "frame-" + rid

    def advance(self, owner, action, facts=None, *, target=None):
        controls = prompt_choices() if target else [{"id": action}]
        frame = self.publish(owner, controls, facts or {})
        # Recover independently between frames to exercise durable shutdown state.
        self.session = FactorySession(self.game.path)
        result = self.session.close(wait_seconds=0)
        self.assertEqual(result["submitted"], action, result)
        rid = result["pending"]
        request = json.loads((self.game.path / "requests" / (rid + ".json")).read_text())["request"]
        self.assertEqual(request["action"], "game.act")
        self.assertEqual(request["observation_id"], frame)
        self.assertEqual(request["action_id"], action)
        self.assertEqual(request.get("stable_id"), target)
        return frame

    def test_death_four_summaries_and_confirmed_cleanup(self):
        self.advance("terminal", "terminal.confirm", {"actual_death": True})
        self.advance("prompt", "prompt.choose",
                     {"text": "Watch the last moments of your life\u2026?"}, target="option:2")
        self.advance("message_log", "message_log.close")
        self.advance("prompt", "prompt.choose",
                     {"text": "Open diary for the last time? (Case Sensitive)"}, target="option:2")
        self.advance("scores", "scores.close")
        frames = [self.advance("scrollable_text", "scrollable_text.close",
                               {"native_owner": "SCROLLABLE_TEXT"}) for _ in range(4)]
        self.assertEqual(len(set(frames)), 4)
        self.advance("main_menu", "main_menu.quit")
        self.advance("prompt", "prompt.choose", {"text": "Really quit?"}, target="option:1")
        self.publish("process_exited", [], {})
        finish = self.session.close(wait_seconds=0)
        self.assertEqual(finish["submitted"], "run.finish")
        self.game.response(finish["pending"], {"ok": True, "result": {
            "schema": "caol-cockpit-live-final-v1", "state": "finished"}})
        self.session.close(wait_seconds=0)
        self.assertNotEqual(self.session.close(wait_seconds=0)["phase"], "closed")
        self.game.status("safe_to_cleanup")
        self.assertEqual(self.session.close(wait_seconds=0)["phase"], "closed")
        self.assertEqual(self.session.ready()["phase"], "closed")
        self.assertEqual(self.session.close()["phase"], "closed")
        requests = self.game.requests()
        self.assertEqual(len(requests), 13)  # initial observe, eleven actions, finish
        self.assertEqual(sum(r["action"] == "run.finish" for r in requests), 1)
        self.assertFalse(any(r.get("action_id") == "world.save_quit" for r in requests))

    def assert_blocked(self):
        count = len(self.game.requests())
        for _ in range(2):
            result = self.session.close(wait_seconds=0)
            self.assertEqual(result["error"], "unrecognized_shutdown_control")
            self.assertIsNone(result["pending"])
        self.assertEqual(len(self.game.requests()), count)

    def test_ordinary_prompt_never_answered(self):
        self.publish("prompt", prompt_choices(), {"text": "Discard changes?"})
        self.assert_blocked()

    def test_diary_question_requires_confirmed_death(self):
        self.publish("prompt", prompt_choices(), {"text": "Open diary for the last time?"})
        self.assert_blocked()

    def test_false_death_never_confirmed(self):
        self.publish("terminal", [{"id": "terminal.confirm"}], {"actual_death": False})
        self.assert_blocked()

    def test_unknown_postmortem_question_still_blocks(self):
        self.advance("terminal", "terminal.confirm", {"actual_death": True})
        self.publish("prompt", prompt_choices(), {"text": "Start a new character?"})
        self.assert_blocked()


if __name__ == "__main__":
    unittest.main()
