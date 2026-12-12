"""Private observer controls. The real game and native runner produce the rows."""
import copy
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import factory_scout as scout


class ScoutTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.trace = Path(tmp.name) / "trace.jsonl"
        self.other = Path(tmp.name) / "other.jsonl"

    def row(self, event="start", tick=0, *, arrived=False, moved=False, blocked=None):
        positions = [[3228, 3396, 0], [3228, 3397, 0]] if arrived else scout.PAIR
        if event == "exit":
            positions = [[3228, 3421, 0], [3228, 3423, 0]]
        actors = [dict(id=i, goal=scout.WATCH, pos=p, active=not arrived, dead=False, sleep=False,
                       combat=False, alarm=False, flee=False) for i, p in enumerate(positions, 4)]
        if blocked:
            actors[0][blocked] = True
        party = dict(site="a", job="scout", mission="m", target="t", generation=3,
                     phase="observing" if arrived else "outbound", owner="abstract" if arrived else "local",
                     watch=scout.WATCH, waypoint=2 if arrived else 0, physical=0, epoch=1,
                     observing_since=8704 if arrived else -1, actors=actors)
        return dict(event=event, turn=5274213 + tick, sites=["a", "b"], parties=[party],
                    player=[3155, 3449, 0] if moved else scout.PLAYER,
                    origin=[257, 282, 0] if moved else scout.ORIGIN)

    def write(self, rows, path=None):
        with (path or self.trace).open("w") as f:
            for row in rows:
                f.write(json.dumps(row) + "\n")

    def rollback(self, tick):
        return [self.row(k, tick) for k in ("departure", "exit", "rollback", "frame")]

    def test_watch_is_frozen_before_later_rescue(self):
        rows = [self.row()] + self.rollback(1) + self.rollback(2)
        rows.extend(self.row("frame", n) for n in range(3, 101))
        self.write(rows)
        partial = scout.observe(self.trace)
        self.assertEqual(partial["outcome"], "interrupted")
        self.assertEqual(partial["turns"], 100)
        self.assertFalse(partial["findings"])
        rows.extend(self.row("frame", n) for n in range(101, 601))
        self.write(rows)
        r = scout.observe(self.trace)
        self.assertEqual(r["outcome"], "fail")
        self.assertEqual(r["first_wrong"]["wrong_omts"][0], [134, 142, 0])
        finding, = r["findings"]
        self.assertEqual(finding["turn"], 5274214)
        for record in (finding, r["sample"]):
            for side in ("before", "after"):
                self.assertFalse(record[side]["arrived"])
                self.assertEqual(record[side]["actors"][0]["id"], 4)
                self.assertEqual(record[side]["actors"][0]["pos"], scout.PAIR[0])
                self.assertEqual(record[side]["actors"][0]["owner"], "local")
        self.assertEqual(finding["before"]["positions"], finding["after"]["positions"])
        check = finding["check"]
        self.assertNotEqual(r[check["path"][0]], check["value"])
        self.assertEqual(r["sample"]["after"]["turn"], 5274813)
        rows.append(self.row("frame", 601, moved=True, arrived=True))
        rows.append(self.row("frame", 602, arrived=True))
        self.write(rows)
        self.assertEqual(scout.observe(self.trace), r)
        closer = scout.intervention(self.trace, r)
        self.assertEqual(closer["outcome"], "pass")
        self.assertEqual(closer["arrival_turn"], 5274814)
        self.assertEqual(r["outcome"], "fail")

    def test_arrival_requires_both_physical_actors_and_a_committed_watch(self):
        arrived = self.row("frame", 1, arrived=True)
        self.write([self.row(), arrived])
        r = scout.observe(self.trace)
        self.assertEqual(r["outcome"], "pass")
        self.assertTrue(r["arrived"])
        self.assertTrue(r["sample"]["after"]["arrived"])
        self.assertFalse(r["sample"]["before"]["arrived"])
        self.assertEqual(r["turns"], 1)
        self.assertEqual(r["sample"]["after"]["player"], scout.PLAYER)
        for key, value in (("phase", "outbound"), ("observing_since", -1), ("waypoint", 1)):
            altered = copy.deepcopy(arrived)
            altered["parties"][0][key] = value
            self.write([self.row(), altered])
            self.assertFalse(scout.observe(self.trace)["arrived"])
        arrived["parties"][0]["actors"][1]["pos"] = scout.PAIR[1]
        self.write([self.row(), arrived])
        self.assertFalse(scout.observe(self.trace)["arrived"])

    def test_do_not_diagnose_fighting_flight_sleep_ordinary_wait_or_lost_frames(self):
        for key in ("combat", "flee", "sleep", "alarm", "dead"):
            rows = [self.row()] + self.rollback(1) + self.rollback(2) + [self.row("frame", 3, blocked=key)]
            self.write(rows)
            self.assertEqual(scout.observe(self.trace, turns=3)["outcome"], "inconclusive")
        progressed = copy.deepcopy(self.row("frame", 3))
        progressed["parties"][0]["actors"][0]["pos"] = [3227, 3419, 0]
        self.write([self.row()] + self.rollback(1) + self.rollback(2) + [progressed])
        self.assertEqual(scout.observe(self.trace, turns=3)["outcome"], "inconclusive")
        self.write([self.row(), self.row("frame", 1)])
        self.assertEqual(scout.observe(self.trace, turns=1)["outcome"], "inconclusive")
        for tick in (1, 3):
            self.write([self.row(), self.row("frame", 1), self.row("frame", tick)])
            self.assertIn("Discontinuous", scout.observe(self.trace)["evidence"])
        self.write([self.row(), self.row("rollback", 1)])
        self.assertEqual(scout.observe(self.trace)["outcome"], "interrupted")

    def test_paid_walk_requires_shift_and_return(self):
        rows = [self.row(), self.row("frame", 1, moved=True), self.row("frame", 2, arrived=True)]
        self.write(rows)
        self.assertEqual(scout.observe(self.trace, "stationary")["outcome"], "inconclusive")
        r = scout.observe(self.trace, "walk")
        self.assertEqual(r["outcome"], "pass")
        self.assertEqual(r["shifts"], 2)
        rows[1]["origin"] = scout.ORIGIN
        self.write(rows)
        self.assertEqual(scout.observe(self.trace, "walk", 2)["outcome"], "inconclusive")

    def test_identity_change_and_absence_cannot_be_substituted(self):
        for key, value in (("job", "scavenge"), ("target", "z"), ("generation", 9),
                           ("watch", [1, 1, 0]), ("mission", "replacement")):
            row = self.row("frame", 1, arrived=True)
            row["parties"][0][key] = value
            self.write([self.row(), row])
            self.assertFalse(scout.observe(self.trace)["arrived"])
        row = self.row("frame", 1, arrived=True)
        row["parties"][0]["actors"][0]["id"] = 42
        self.write([self.row(), row])
        self.assertFalse(scout.observe(self.trace)["arrived"])
        row["parties"] = []
        self.write([self.row(), row])
        self.assertEqual(scout.observe(self.trace)["outcome"], "interrupted")

    def test_independent_comparison_reports_initial_or_first_moving_difference(self):
        self.write([self.row(), self.row("frame", 1)])
        self.write([self.row(), self.row("frame", 1, moved=True)], self.other)
        diff = scout.compare(self.trace, self.other)
        self.assertTrue(diff["matched_start"])
        self.assertEqual(diff["turn"], 5274214)
        self.assertIn("origin", diff["first_difference"])
        self.write([self.row(), self.row("frame", 1), self.row("frame", 2)], self.trace)
        self.write([self.row(), self.row("frame", 1, moved=True),
                    self.row("frame", 2, arrived=True)], self.other)
        diff = scout.compare(self.trace, self.other)
        self.assertEqual(diff["first_scout_difference"]["turn"], 5274215)
        self.write([self.row(moved=True)], self.other)
        diff = scout.compare(self.trace, self.other)
        self.assertFalse(diff["matched_start"])
        self.assertIn("Different eastern setup", diff["error"])
        self.write([self.row(tick=1)], self.other)
        self.assertFalse(scout.compare(self.trace, self.other)["matched_start"])

    def test_successful_load_status_cannot_hide_missing_camps_or_corrupt_mission(self):
        before, after = self.row(), self.row("reload")
        self.assertEqual(scout.reload_result(before, after, exit_code=0)["outcome"], "pass")
        self.assertEqual(scout.reload_result(before, after, exit_code=1)["outcome"], "fail")
        after["parties"][0]["phase"] = "assembling"
        self.assertEqual(scout.reload_result(before, after, exit_code=0)["outcome"], "fail")
        after["parties"], after["sites"] = [], []
        r = scout.reload_result(before, after, exit_code=0)
        self.assertEqual((r["camps_before"], r["camps_after"], r["outcome"]), (2, 0, "fail"))
        saved, after = self.row("saving", arrived=True), self.row("reload", arrived=True)
        self.assertEqual(scout.reload_result(saved, after, exit_code=0)["outcome"], "pass")

    def test_unavailable_or_partial_traces_never_pass(self):
        for raw in ("", '{"event": "start"', '{"event": "frame"}'):
            self.trace.write_text(raw)
            self.assertEqual(scout.observe(self.trace)["outcome"], "interrupted")
            self.assertFalse(scout.compare(self.trace, self.other)["matched_start"])
        self.trace.unlink()
        self.assertEqual(scout.observe(self.trace)["outcome"], "interrupted")

    def test_explicit_debug_setup_requires_receipts_from_both_exact_actors(self):
        def old_runner(directory, profile, binary, mode, skip_data_check, debug_bystanders):
            self.assertTrue(debug_bystanders)
            (directory / "export.log").write_text(
                "FACTORY_SCOUT_DEBUG turn=5274213 id=2 name=Tilda Wray dead=1 gameplay_credit=0\\n")
            return 0, self.trace

        with patch.object(scout, "_native", old_runner):
            out = self.trace.parent / "assisted"
            result = scout.native(out, Path(__file__), "export", debug_bystanders=True)
            self.assertEqual(result["outcome"], "interrupted")
            self.assertFalse((out / scout.WORLD).exists())

    def test_existing_destination_is_untouched(self):
        self.trace.write_text("untouched")
        with self.assertRaises(FileExistsError):
            scout.native(self.trace.parent, Path(__file__), "export")
        self.assertEqual(self.trace.read_text(), "untouched")


if __name__ == "__main__":
    unittest.main()
