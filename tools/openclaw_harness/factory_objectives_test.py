"""Control the distinction between a player observation and a known diagnosis."""
import copy
import hashlib
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import factory_game
import factory_play
import factory_objectives as objectives
import factory_scout as scout
import factory_scout_test


class DiscoveryTest(unittest.TestCase):
    def setUp(self):
        self.rows = factory_scout_test.ScoutTest()
        self.rows.setUp()
        self.addCleanup(self.rows.doCleanups)
        self.spec = dict(id="still", mode="stationary", turns=2)

    def evaluate(self, rows):
        self.rows.write(rows)
        facts = scout.observe(self.rows.trace, turns=2)
        return objectives.flight(self.spec, self.rows.trace, facts)

    def test_only_observations_enter_investigation(self):
        r = self.rows
        outcome, _, findings = self.evaluate([r.row(), *r.rollback(1), *r.rollback(2)])
        self.assertEqual(outcome, "fail")
        issue, = findings
        self.assertEqual(issue["turn"], 5274214)
        self.assertEqual(issue["observations"][0]["positions"][0], [3228,3421,0])
        self.assertNotIn("rollback", str(issue))
        self.assertNotIn("wrong", str(issue))
        copy_of_issue = dict(copy.deepcopy(issue), case="walk")
        separate = copy.deepcopy(issue)
        separate["after"]["positions"][0][0] -= 1
        same, other = objectives.link_comparisons([issue, copy_of_issue, separate])
        self.assertEqual(same["comparisons"][0]["case"], "walk")
        self.assertIs(other, separate)

    def test_missing_data_or_disruption_cannot_establish_failure(self):
        r = self.rows
        for rows in ([r.row()], [r.row(), r.row("frame",1, moved=True)],
                     [r.row(), r.row("frame",1,blocked="combat"), r.row("frame",2)],
                     [r.row(), r.row("frame",2)]):
            outcome, _, issues = self.evaluate(rows)
            self.assertNotIn(outcome, ("pass", "fail"))
            self.assertFalse(issues)
        self.assertEqual(self.evaluate([r.row(), r.row("frame",1,arrived=True)])[0], "pass")

    def test_live_turns_run_on_the_input_clock_and_must_all_be_present(self):
        r = self.rows
        rows = [r.row(), *r.rollback(0), *r.rollback(1)]
        for sequence in (rows[:-1], [r.row(), *r.rollback(1)], rows[:5] + rows[1:]):
            r.write(sequence)
            self.assertEqual(scout.observe(r.trace, turns=2, live=True)["outcome"], "interrupted")
        r.write(rows)
        report = scout.observe(r.trace, turns=2, live=True)
        self.assertEqual((report["outcome"], report["turns"], report["rollbacks"]), ("fail",2,2))
        self.assertEqual(report["last"]["turn"], 5274214)
        self.assertEqual(scout.observe(r.trace, turns=2)["outcome"], "interrupted")

    def test_wait_with_a_missing_final_frame_reobserves_once(self):
        from unittest.mock import Mock
        import time
        client = Mock()
        missing = dict(phase="bound", pending=None, frame=None, request_id="wait")
        present = dict(phase="ready", pending=None, frame="new", turn=200)
        client.ready.side_effect = [present, missing]
        self.assertEqual(factory_play.settle(client, missing, time.time()+5), present)
        with self.assertRaises(RuntimeError):
            factory_play.settle(client, missing, time.time()+5)
        self.assertEqual(client.ready.call_count, 2)
        client.reply.assert_not_called()

    def test_playable_source_must_match_native_projection(self):
        with tempfile.TemporaryDirectory() as tmp, patch(
                "factory_play.subprocess.check_output", return_value="revision\n"):
            root = Path(tmp).resolve()
            game, projection = root / "game", root / "input"
            for p in (game, projection):
                p.mkdir()
                (p/"file.cpp").write_text("one")
            hashes = {"file.cpp":hashlib.sha256(b"one").hexdigest()}
            request = dict(revision="revision", projection=factory_game.key(hashes))
            factory_play.verify_projection(game, projection, request)
            (game/"file.cpp").write_text("two")
            with self.assertRaises(ValueError):
                factory_play.verify_projection(game, projection, request)
            (projection/"file.cpp").write_text("two")
            with self.assertRaises(ValueError):
                factory_play.verify_projection(game, projection, request)


if __name__ == "__main__":
    unittest.main()
