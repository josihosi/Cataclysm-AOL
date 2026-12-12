"""Replay 009 and 067 context failures using synthetic surfaces and the real player prompt."""
from pathlib import Path
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import factory_game
from factory_session import FactorySession
from factory_session_test import Game


class Scene(Game):
    """Use Game's receipt writer with an assignment specific to this historical case."""
    def __init__(self, path, objective):
        self.path = path
        (path / "requests").mkdir(parents=True)
        (path / "responses").mkdir()
        self.assignment = dict(game_id=path.name, run_id="run-" + path.name, player="first",
                               binding_id="bound-" + path.name, objective=objective,
                               deadline=time.time() + 120)
        self.write("bridge.manifest.json", {"binding_id": self.assignment["binding_id"]})
        self.status()
        self.session = FactorySession(path)
        self.session.bind(**self.assignment)
        self.session.ready()


class HistoricalContextTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)

    def test_009_definition_validity_and_current_state_are_independent(self):
        # wish.cpp draws Nonvalid from mdata.valid, and marks a row (active)
        # from has_trait. Inject the static caption as visible text here.
        # Native uilist labels can be visible even when the action is disabled.
        for active in (False, True):
            with self.subTest(active=active):
                scene = Scene(self.root / f"009-{active}", "Check the current mutation list.")
                label = "Debug Life Support" + (" (active)" if active else "")
                rows = [dict(id=name, stable_id="row-1", enabled=False, label=label)
                        for name in ("menu.select", "menu.choose")]
                rows.append(dict(id="menu.cancel", label="Cancel", enabled=True))
                scene.publish(500, "menu", rows, dict(title="Mutate", text="Nonvalid",
                                                       selected_stable_id="row-1"))
                view = scene.session.ready()
                with patch.object(factory_game, "ask", return_value=("1", 5)) as model:
                    choice, _ = factory_game.choose(view, {"mode": "explore", "question": view["objective"]},
                                                    "Read the current list.", view["deadline"])
                prompt = model.call_args.args[0]
                self.assertIn("Nonvalid", prompt)
                self.assertIn(label, prompt)
                self.assertIn("trait definition", prompt)
                self.assertEqual(prompt.count("Debug Life Support (active)"), int(active))
                self.assertNotIn("menu.choose", prompt)
                self.assertNotIn("menu.select", prompt)
                self.assertEqual(choice, {"action": "menu.cancel"})
                with self.assertRaises(ValueError):
                    scene.session.reply(view["ticket"], {"action": "menu.choose", "target": "row-1"})
                scene.session.reply(view["ticket"], choice)
                scene.publish(501)
                self.assertNotIn("Debug Life Support (active)", scene.session.ready()["text"])

    def test_009_current_filter_and_enabled_row_survive_without_the_caption(self):
        scene = Scene(self.root / "009", "Inspect the mutation list.")
        scene.publish(500, "menu", [dict(id="menu.filter", label="Filter")],
                      dict(title="Mutate", filter_required=True))
        first = scene.session.ready()
        with patch.object(factory_game, "ask", side_effect=[("1", 2), ("Life Support", 3)]):
            choice, _ = factory_game.choose(first, {"mode": "explore"}, "Narrow the list.", first["deadline"])
        self.assertEqual(choice, {"action": "menu.filter", "params": {"text": "Life Support"}})
        scene.session.reply(first["ticket"], choice)
        scene.publish(500, "menu", [
            dict(id="menu.cancel", label="Cancel"),
            dict(id="menu.choose", label="Debug Life Support (active)", stable_id="row-1", enabled=True),
        ], dict(title="Mutate", filter="Life Support"))
        current = scene.session.ready()
        with patch.object(factory_game, "ask", return_value=("1", 2)) as model:
            choice, _ = factory_game.choose(current, {"mode": "explore"}, "Read the list.", current["deadline"])
        prompt = model.call_args.args[0]
        self.assertIn("Debug Life Support (active)", prompt)
        self.assertIn("filter: Life Support", prompt)
        self.assertNotIn("Nonvalid", prompt)
        self.assertEqual(choice, {"action": "menu.cancel"})

    def test_067_fresh_player_sees_assignment_and_unsent_draft_without_a_new_launch(self):
        objective = "Arrange a meeting by radio at a landmark both of you can see."
        scene = Scene(self.root / "067", objective)
        heard = "Can you see the bridge from there?"
        draft = "Yes. Can we meet on the south bank?"
        facts = dict(channel=7, latest_reply_speaker="Traveler", latest_reply=heard,
                     status="ready", private_npc_plan="hidden destination")
        scene.publish(500, "radio_chat", [{"id": "radio_chat.draft"}], facts)
        first = scene.session.ready()
        with patch.object(factory_game, "ask", side_effect=[("1", 2), (draft, 4)]):
            choice, _ = factory_game.choose(first, {"mode": "explore", "question": objective},
                                             "Reply.", first["deadline"])
        pending = scene.session.reply(first["ticket"], choice)
        replacement = FactorySession(scene.path)
        self.assertEqual(replacement.takeover("second")["pending"], pending["pending"])
        scene.publish(500, "radio_chat", [{"id": "radio_chat.send"}, {"id": "radio_chat.close"}],
                      dict(facts, draft_ready=True))
        resumed = replacement.ready()
        for spec in ({"mode": "explore"}, {"mode": "explore", "question": "Stale retry note"}):
            with self.subTest(spec=spec), patch.object(factory_game, "ask", return_value=("1", 3)) as model:
                send, _ = factory_game.choose(resumed, spec, "Continue.", resumed["deadline"])
                prompt = model.call_args.args[0]
                for phrase in (objective, draft, heard, "radio_chat.send"):
                    self.assertIn(phrase, prompt)
                for phrase in ("Stale retry note", "hidden destination"):
                    self.assertNotIn(phrase, prompt)
                self.assertEqual(send, {"action": "radio_chat.send"})
        with self.assertRaisesRegex(ValueError, "stale"):
            scene.session.reply(first["ticket"], choice)
        replacement.reply(resumed["ticket"], {"action": "radio_chat.send"})
        self.assertCountEqual([row.get("action_id", row["action"]) for row in scene.requests()],
                              ["game.observe", "radio_chat.draft", "radio_chat.send"])


if __name__ == "__main__":
    unittest.main()
