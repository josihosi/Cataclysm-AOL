"""Fault injections for the release decision. Never call publication APIs."""
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock
import uuid

import yaml

import campaign
import game
from monitor import Limit, MIB, Watch, digest, write_json
import promote
import report

FULL = {"release": "success", "builds": "success", "qualification": "success"}
CURRENT = "a"*40
BUILD = "2030-07-07-1111"


def sample():
    return dict(cpu_s=3, written=10, peak_disk=25, peak_rss=20, elapsed_s=630, samples=30,
                unavailable=[], network=[], unexpected_helpers=[], leftovers=[])


def phase(turn, turns):
    return dict(turn=turn, played_turns=turns, saved_turn=turn+turns, idle_s=600, idle_bytes=0,
                clean_exit=True, max_action_s=.2, save_bytes=1, save_size=5, process=sample(),
                log_growth=20, slow_turns=0)


class Faults(unittest.TestCase):
    def test_hot_overwrites(self):
        # At most 16 MiB of traffic into a single 64 KiB file. A size-only
        # monitor will miss this and the test will fail.
        script = """import os, time
with open('small', 'wb', buffering=0) as f:
    for _ in range(256):
        f.seek(0)
        f.write(b'x'*65536)
        os.fsync(f.fileno())
        time.sleep(.01)
"""
        with tempfile.TemporaryDirectory() as d:
            root = Path(d).resolve()
            with self.assertRaisesRegex(Limit, "cumulative write quota"):
                with Watch([sys.executable, "-c", script], root, root, root/"log",
                           write_limit=MIB, seconds=15) as w:
                    w.wait()
            self.assertGreater(w.stats["written"], MIB)
            self.assertEqual((root/"small").stat().st_size, 65536)
            self.assertIsNotNone(w.child.poll())
        self.assertFalse(root.exists())

    def test_save_counters_and_resumed_scan(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d).resolve()
            with Watch([sys.executable, "-c", "import time;time.sleep(10)"],
                       root, root, root/"log", seconds=8) as w:
                w.publishing_save = True
                w.last_scan = 0
                before = w.stats["samples"]
                with mock.patch("monitor.tree_size") as walk, mock.patch.object(w.proc, "open_files") as handles:
                    w.sample()
                    self.assertEqual(w.stats["samples"], before+1)
                    walk.assert_not_called()
                    handles.assert_not_called()
                w.publishing_save = False
                w.last_scan = 0
                w.quota = 1
                (root/"bytes").write_bytes(b"xx")
                with self.assertRaisesRegex(Limit, "output quota"):
                    w.sample()

    @unittest.skipUnless(os.name == "nt", "Win32 save rotation")
    def test_save_rotation(self):
        import windows_game
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            stage = root/"candidate"
            stage.mkdir()
            (stage/"manifest.json").write_text("{}")
            self.assertIsNone(windows_game.published_stamp(root))
            stage.rename(root/"complete")
            for marker in ("incomplete", "publication-base"):
                (root/marker).touch()
                self.assertIsNone(windows_game.published_stamp(root))
                (root/marker).unlink()
            with mock.patch.object(Path, "open", side_effect=AssertionError("read during rotation")):
                self.assertIsNotNone(windows_game.published_stamp(root))
                (root/"complete").rename(root/"previous")
                self.assertIsNone(windows_game.published_stamp(root))

    def test_external_write(self):
        # The sibling file is outside the profile but still owned by this test.
        with tempfile.TemporaryDirectory() as d:
            root = Path(d).resolve()/"profile"
            root.mkdir()
            script = """import os,time
with open('../spill', 'wb') as f:
    f.write(b'x')
    f.flush()
    os.fsync(f.fileno())
time.sleep(.4)
with open('../spill', 'rb+') as f:
    time.sleep(8)
"""
            with self.assertRaisesRegex(Limit, "outside sandbox"):
                with Watch([sys.executable, "-c", script], root, root, root/"log", seconds=6) as w:
                    w.wait()
            self.assertIsNotNone(w.child.poll())

    def test_reserve_and_timeout(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d).resolve()
            for limit, msg in (({"seconds": .1}, "timeout"), ({"reserve": 2**64}, "reserve")):
                with self.assertRaisesRegex(Limit, msg):
                    with Watch([sys.executable, "-c", "import time;time.sleep(10)"],
                               root, root, root/"log", **limit) as w:
                        w.wait()
            self.assertIsNotNone(w.child.poll())

    def test_stock_game_locale(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            game.options(root)
            values = json.loads((root/"config/options.json").read_text())
            lang = next(v for v in values if v["name"] == "USE_LANG")
            self.assertEqual(lang["value"], "en" if os.name == "nt" else "")

    @unittest.skipUnless(os.name == "nt", "Win32 private desktop bindings")
    def test_windows_profile(self):
        import windows_game
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            game.options(root)
            for _ in range(2):
                windows_game.configure(root)
            settings = json.loads((root/"config/options.json").read_text())
            self.assertEqual([o["value"] for o in settings if o["name"] == "FORCE_CAPITAL_YN"], ["false"])
            bindings = json.loads((root/"config/keybindings.json").read_text())
            self.assertEqual({b["id"]: b["bindings"][0]["key"] for b in bindings}, {"wait": "F9", "save": "F11"})

    def test_failed_reload(self):
        saved = dict(turn=50, character="Test")
        frame = dict(game_turn=50, kind="world", payload=dict(avatar='{"name":"Test"}'))
        game.verify_reload(saved, frame)
        for override in (dict(game_turn=51), dict(kind="main_menu"), dict(payload=dict(avatar='{"name":"wrong"}'))):
            with self.assertRaises(ValueError):
                game.verify_reload(saved, {**frame, **override})

    def test_alarm_clock_path(self):
        def frame(number, actions):
            return dict(frame_id=str(number), surface_id="wait", run_id="qa", kind="menu",
                        valid_actions=[dict(id=k, stable_id=s, enabled=True) for k, s in actions])

        alarm = ("menu.choose", "wait-mode:set-alarm")
        wait = ("menu.choose", "wait-mode:wait-a-while")
        for offered in ([], [alarm, wait], [alarm], [wait, wait]):
            with self.subTest(offered=offered), tempfile.TemporaryDirectory() as d:
                request = Path(d)/"request"
                player = game.Player(None, request, None, "qa")
                player.frame = frame(0, [("world.wait", "")])
                menus = [frame(2, [("wait.1m", "")]), frame(3, [])]
                if offered:
                    menus.insert(0, frame(1, offered))

                def advance(*_):
                    player.frame = menus.pop(0)
                player.advance = advance
                if offered and offered.count(wait) != 1:
                    with self.assertRaises(ValueError):
                        player.wait_minute()
                    self.assertEqual(len(request.read_text().splitlines()), 1)
                    continue
                player.wait_minute()
                rows = [json.loads(line) for line in request.read_text().splitlines()]
                self.assertEqual([r["action_id"] for r in rows],
                                 ["world.wait"] + (["menu.choose"] if offered else []) + ["wait.1m"])
                if offered:
                    self.assertEqual(rows[1]["stable_id"], wait[1])

    def test_exact_selectors(self):
        with tempfile.TemporaryDirectory() as d:
            xml = Path(d)/"result"
            xml.write_text("<Catch/>")
            self.assertEqual(campaign.parse_result(xml, 0, "required")[0], "error")
        self.assertTrue({"move", "sleep", "eat", "craft", "fire", "drive", "recruit", "camp"}
                        <= {c["id"] for c in campaign.CASES if c.get("quick")})

    def test_existing_master_path(self):
        root = Path(__file__).resolve().parents[2]
        release = yaml.load((root/".github/workflows/release.yml").read_text(), Loader=yaml.BaseLoader)
        jobs = release["jobs"]
        self.assertIn("master", jobs["qualification"]["if"])
        self.assertEqual(jobs["qualification"]["uses"], "./.github/workflows/qualification.yml")
        self.assertIn("always()", jobs["verdict"]["if"])
        self.assertEqual(set(jobs["verdict"]["needs"]), set(FULL))
        self.assertTrue(any("package.py" in s.get("run", "") for s in jobs["builds"]["steps"]))
        self.assertNotIn('"master"', jobs["publish"]["if"])
        self.assertNotIn("dev", release["on"]["push"]["branches"])
        self.assertNotIn("master", release["on"]["push"]["branches"])


class Verdict(unittest.TestCase):
    def setUp(self):
        env = mock.patch.dict(os.environ, GITHUB_RUN_ID="42", GITHUB_SHA=CURRENT, GITHUB_REF="refs/heads/master")
        env.start()
        self.addCleanup(env.stop)
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.approval = report.policy()
        for side in report.SIDES:
            commit = CURRENT if side == "candidate" else report.REFERENCE["commit"]
            binary = "b"*64
            rows = [dict(campaign.identity(commit, binary, case), outcome="pass", assertions=3,
                         exit=0, resources=sample(), reason="") for case in campaign.CASES]
            write_json(self.root/("native-"+side)/"campaign.json",
                       dict(commit=commit, binary=binary, plan=campaign.PLAN, rows=rows,
                            fixtures=report.REFERENCE["fixtures"][side],
                            duration_s=600, peak_overlap=2))
            write_json(self.root/("native-"+side)/"build.json",
                       dict(status="pass", binary=binary, commit=commit, duration_s=800))
        for system in report.SYSTEMS:
            name = f"caol_master-rehearsal_{BUILD}_{system}.{report.EXTENSIONS[system]}"
            asset = self.root/("release-"+system)/name
            asset.parent.mkdir()
            asset.write_bytes(name.encode())
            data = dict(system=system, status="pass", mode="full", run="42", asset=name,
                        commit=CURRENT, build=BUILD, inventory_unchanged=True, sha256=digest(asset),
                        baseline=report.REFERENCE["assets"][system]["sha256"], checks={})
            for side in report.SIDES:
                v = report.REFERENCE if side == "stable" else data
                version = {"build type": system, "build number": v["build"], "commit sha": v["commit"],
                           "target branch": "master"}
                data["checks"][side] = dict(version=version, binary="f"*64, setup=sample(), trust=[], cache_growth=1, trials=[
                    dict(id=uuid.uuid4().hex, binary="f"*64, status="pass", seed=67, initial="c"*64,
                         play=phase(1, 63), reload=phase(64, 1)) for _ in range(2)])
            write_json(self.root/("qa-"+system)/(system+".json"), data)

    def evaluate(self, verdict):
        result = report.collect(self.root, CURRENT, BUILD, FULL, self.approval)
        self.assertEqual(result["verdict"], verdict, result)
        self.assertIn(verdict, report.markdown(result))
        return result

    def test_ship_exact_approved_bytes(self):
        receipt = self.evaluate("Ship")
        run = dict(path=".github/workflows/release.yml", event="workflow_dispatch", head_branch="master",
                   status="completed", conclusion="success", id=42, head_sha=CURRENT,
                   head_repository=dict(full_name=promote.REPO))
        promote.eligible(run, CURRENT, receipt)
        for bad in (dict(id=41), dict(head_branch="dev"), dict(conclusion="cancelled"), dict(event="push")):
            with self.assertRaises(ValueError):
                promote.eligible({**run, **bad}, CURRENT, receipt)
        files = promote.verified_files(self.root, receipt, "v99.0.0")
        self.assertEqual({digest(p) for p in files[:-1]}, {s["sha256"] for s in receipt["assets"].values()})

    def test_missing_duplicate_wrong_version(self):
        path = self.root/"native-candidate/campaign.json"
        data = report.read(path)
        case = data["rows"].pop()
        write_json(path, data)
        self.evaluate("Incomplete")
        data["rows"].append(data["rows"][0])
        write_json(path, data)
        self.evaluate("Incomplete")
        data["rows"][-1] = {**case, "binary": "d"*64}
        write_json(path, data)
        self.evaluate("Incomplete")
        data["rows"][-1] = {**case, "commit": "a"*39+"0"}
        write_json(path, data)
        self.evaluate("Incomplete")

    def test_changed_native_fixture_or_unexpected_baseline_failure(self):
        path = self.root/"native-stable/campaign.json"
        data = report.read(path)
        data["fixtures"] = "0"*64
        write_json(path, data)
        self.evaluate("Incomplete")
        data["fixtures"] = report.REFERENCE["fixtures"]["stable"]
        data["rows"][0].update(exit=1, outcome="failed", reason="unexpected")
        write_json(path, data)
        self.evaluate("Incomplete")

    def test_wrong_package(self):
        next((self.root/"release-linux").iterdir()).write_bytes(b"other")
        self.evaluate("Incomplete")

    def test_missing_platform_approval_or_duplicate_trial(self):
        path = self.root/"qa-linux/linux.json"
        data = report.read(path)
        trials = data["checks"]["candidate"]["trials"]
        trials[1] = trials[0]
        write_json(path, data)
        self.evaluate("Incomplete")
        path.unlink()
        self.evaluate("Incomplete")

    def test_diagnostic_run(self):
        for env in (dict(GITHUB_REF="refs/heads/dev"), dict(GITHUB_SHA="f"*40)):
            with mock.patch.dict(os.environ, **env):
                self.evaluate("Incomplete")

    def test_policy_change(self):
        self.approval = "d"*64
        self.evaluate("Incomplete")

    def test_wrong_reload_or_short_idle(self):
        path = self.root/"qa-linux/linux.json"
        for section, key, value in (("reload", "turn", 42), ("play", "idle_s", 59)):
            data = report.read(path)
            trial = data["checks"]["candidate"]["trials"][0]
            trial["reload"]["turn"] = 64
            trial[section][key] = value
            write_json(path, data)
            self.evaluate("Incomplete")

    def test_missing_cold_start(self):
        path = self.root/"qa-linux/linux.json"
        data = report.read(path)
        del data["checks"]["candidate"]["setup"]
        write_json(path, data)
        self.evaluate("Incomplete")

    def test_mac_trust_is_visible_and_compared(self):
        path = self.root/"qa-macos/macos.json"
        data = report.read(path)
        data["checks"]["candidate"]["trust"] = ["no ticket"]
        write_json(path, data)
        self.evaluate("Hold")
        data["checks"]["stable"]["trust"] = ["no ticket"]
        write_json(path, data)
        self.assertIn("no ticket", report.markdown(self.evaluate("Ship")))

    def test_shared_package_failure_is_incomplete(self):
        path = self.root/"qa-macos/macos.json"
        data = report.read(path)
        for side in report.SIDES:
            data["checks"][side]["trials"][0].update(status="failed", error="missing wait action")
        data["status"] = "failed"
        write_json(path, data)
        result = self.evaluate("Incomplete")
        self.assertFalse(result["regressions"])
        self.assertIn("also on stable", str(result["missing"]))

    def test_writes_regression(self):
        path = self.root/"qa-linux/linux.json"
        data = report.read(path)
        data["checks"]["candidate"]["trials"][0]["play"]["process"]["written"] = 300*MIB
        write_json(path, data)
        self.evaluate("Hold")

    def test_known_vs_new_vs_unreviewed(self):
        for side in ("candidate", "stable"):
            path = self.root/("native-"+side)/"campaign.json"
            data = report.read(path)
            row = next(r for r in data["rows"] if r["case"]["id"] == "radio-6")
            row.update(exit=1, outcome="failed", reason="same-turn-travel-after-load")
            write_json(path, data)
            self.evaluate("Hold" if side == "candidate" else "Ship")
        for side in report.SIDES:
            path = self.root/("native-"+side)/"campaign.json"
            data = report.read(path)
            data["rows"][0].update(exit=1, outcome="failed", reason="different")
            write_json(path, data)
        self.evaluate("Incomplete")


if __name__ == "__main__":
    unittest.main()
