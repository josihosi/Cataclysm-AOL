"""Small, isolated tests of factory decisions, dispatch and admission. No real launches."""
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import factory_build as build
import factory_game as game
import factory_play as play
import scenario_registry_cli as cli
import startup_harness as harness
import world_examples
import world_scratch as scratch


def view(turn, pos=(2, 4, 0), **kwargs):
    frame = dict(phase="ready", player="luna", owner="world", turn=turn, run_id="run-a",
                 frame=f"frame-{turn}", ticket=f"token-{turn}", request_id=f"request-{turn}",
                 pos=list(pos) if pos else None, stationary_end=None, pos_current=True, bridge_pid=12,
                 actions=[{"action": "world.pause"}, {"action": "wait", "minutes": [1, 5, 30]}])
    return dict(frame, **kwargs)


class FolderTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.receipt = self.root / "receipt.json"
        game.save(self.receipt, {"executable_sha256": "abc"})
        self.deadline = time.time() + 120
        self.spec = dict(id="a", mode="stationary", turns=60, world="fixture", question="Watch the road")


class PlayerTest(FolderTest):
    def test_isolated_turn_charges_only_fresh_tokens_and_honors_deadline(self):
        events = [{"type": "item.completed", "item": {"type": "agent_message", "text": " 2\n"}},
                  {"type": "turn.completed", "usage": {"input_tokens": 40, "cached_input_tokens": 30,
                                                       "output_tokens": 4}}]
        with patch.object(subprocess, "run") as call:
            call.return_value = SimpleNamespace(returncode=0, stdout="\n".join(map(json.dumps, events)))
            self.assertEqual(game.select("Choose", ["a", "b"], time.time() + 5), (1, 14))
            self.assertLessEqual(call.call_args.kwargs["timeout"], 5)
            self.assertNotEqual(Path(call.call_args.kwargs["cwd"]), Path.cwd())
            with self.assertRaises(ValueError):
                game.select("Choose", ["a"], self.deadline)
            with self.assertRaises(TimeoutError):
                game.ask("Expired", time.time() - 1)
            self.assertEqual(call.call_count, 2)

    def test_stationary_player_does_not_get_private_observations_or_exit_controls(self):
        names = ("world.debug_menu", "world.move.west", "world.quicksave", "world.save_quit",
                 "main_menu.quit", "world.wait", "world.pause")
        state = view(30, actions=[{"action": n} for n in names], text="You hear footsteps.",
                     internal="private mission", recent=[{"action": "world.pause"}])
        with patch.object(game, "select", return_value=(0, 3)) as select:
            action, cost = game.choose(state, self.spec, "30 turns remain", self.deadline)
        prompt, labels, _ = select.call_args.args
        self.assertIn(self.spec["question"], prompt)
        self.assertIn(state["text"], prompt)
        self.assertNotIn("private mission", prompt)
        self.assertEqual([x.strip() for x in labels], ["world.pause"])
        self.assertEqual((action, cost), ({"action": "world.pause"}, 3))

    def test_interrupted_watch_allows_explicit_escape_but_not_another_minute(self):
        state = view(130, remaining_turns=30, actions=[
            {"action": "world.move.west", "requires_leave_reason": True},
            {"action": "wait", "minutes": [1]}, {"action": "world.pause"}])
        with patch.object(game, "select", return_value=(0, 3)) as select:
            action, _ = game.choose(state, self.spec, "30 turns remain", self.deadline)
        self.assertEqual(len(select.call_args.args[1]), 2)
        self.assertEqual(action["action"], "world.move.west")
        self.assertTrue(action["leave"])

    def test_radio_draft_counts_both_decisions(self):
        state = view(100, owner="radio_chat", actions=[{"action": "radio_chat.draft"}])
        with patch.object(game, "ask", side_effect=[("1", 7), ("Meet at the bridge?", 13)]):
            action, cost = game.choose(state, dict(self.spec, mode="explore"), "Talk", self.deadline)
        self.assertEqual(action, {"action": "radio_chat.draft", "params": {"text": "Meet at the bridge?"}})
        self.assertEqual(cost, 20)

    def test_launch_reconnects_after_output_loss_without_a_second_launch(self):
        session = self.root / "bridge"
        session.mkdir()
        def launch(**kwargs):
            if kwargs.get("dry_run"):
                return {"status": "preflight_passed"}
            kwargs["on_launch"](dict(session=str(session), status="starting", binding_id="bound-a"))
            raise OSError("output lost")

        def start():
            return game.launch(self.root, self.spec, self.receipt, self.deadline)

        with patch.object(scratch, "launch_scratch", side_effect=launch) as invoked, \
                patch.object(game, "select", return_value=(0, 11)) as decide:
            with self.assertRaisesRegex(OSError, "output lost"):
                start()
            game.save(session / "status.json", dict(binding_id="bound-a", state="ready",
                                                    session_descriptor={"run_id": "native-a"}))
            attached = start()
            self.assertEqual(start(), attached)
            self.assertEqual((attached["native_run_id"], attached["cost"]), ("native-a", 0))
            self.assertTrue(all(call.kwargs["terminal"] for call in invoked.call_args_list))
            with self.assertRaises(ValueError):
                game.launch(self.root, dict(self.spec, turns=61), self.receipt, self.deadline)
            game.save(self.receipt, {"executable_sha256": "changed"})
            with self.assertRaises(ValueError):
                start()
            self.assertEqual(invoked.call_count, 2)
            decide.assert_not_called()

    def test_missing_handle_or_different_bridge_never_relaunches(self):
        with patch.object(scratch, "launch_scratch", side_effect=[
                {"status": "preflight_passed"}, OSError("launch unresolved")]) as invoked, \
                patch.object(game, "select", return_value=(0, 11)):
            with self.assertRaises(OSError):
                game.launch(self.root, self.spec, self.receipt, self.deadline)
            with self.assertRaises(RuntimeError):
                game.launch(self.root, self.spec, self.receipt, self.deadline)
            self.assertEqual(invoked.call_count, 2)
        game.save(self.root / "status.json", {"binding_id": "wrong", "state": "ready"})
        self.assertEqual(scratch._wait_for_bridge(self.root, "expected", timeout=0)["status"], "blocked")


class ScratchTest(FolderTest):
    def test_private_declaration_rejects_drift_leaves_tiles_unchanged(self):
        original = scratch.DECLARATION.read_bytes()
        registry = self.root / "registry.sqlite3"
        target = scratch._terminal_source(registry)
        self.assertEqual(scratch._terminal_source(registry), target)
        self.assertTrue(target.is_relative_to(self.root))
        contract = game.load(target)["runtime_contract"]
        self.assertEqual((contract["playtest_mode"], contract["terminal_transport"]), ("terminal", "pty"))
        self.assertTrue(contract["disposable_copy"])
        self.assertNotIn("SKIP_VERIFICATION", game.load(target).get("profile_option_overrides", {}))
        self.assertEqual(scratch.DECLARATION.read_bytes(), original)
        target.write_text("{}")
        with self.assertRaises(ValueError):
            scratch._terminal_source(registry)

    @unittest.skipUnless(sys.platform in {"darwin", "win32"}, "Native terminal preflight")
    def test_terminal_preflight_and_detached_launch_share_profile_and_build(self):
        world = self.root / "world"
        world.mkdir()
        (world / "worldoptions.json").write_text("[]")
        (world / "pilot.sav").touch()
        registry = self.root / "registry.sqlite3"
        session = self.root / "session"
        session.mkdir()
        game.save(session / "status.json", dict(binding_id="b", state="ready",
                                               session_descriptor={"run_id": "native-a"}))
        build_info = dict(executable_path=str(self.root / "game"), receipt_path=str(self.receipt),
                          product_source_sha256="source", executable_sha256="exe",
                          build_configuration=dict(renderer="curses", make_variables=["SOUND=0"]))
        selected = {}
        def handle(argv, path):
            self.assertEqual(path, registry)
            if argv[0] == "rebuild":
                self.assertEqual(game.load(Path(argv[-1]))["runtime_contract"]["terminal_transport"], "pty")
                return {}
            if argv[0] == "registry-query":
                self.assertIn(str(self.receipt), argv)
                brief = game.load(Path(argv[argv.index("--coordinator-brief") + 1]))
                token = SimpleNamespace(scenario=scratch.SCENARIO, outcome_brief=brief)
                source, profile, _, player = scratch.selected_scratch(token)
                self.assertEqual((source, player), (world, "pilot.sav"))
                selected["profile"] = profile
                return dict(result=dict(token_id="token", next_action=dict(kind="launch_selected_scenario",
                          command={"argv": ["fake", "registry-detached-launch", "--token", "token"]})))
            self.assertEqual(argv[0], "registry-detached-launch")
            self.assertEqual(argv[argv.index("--profile") + 1], selected["profile"])
            return dict(session_dir=str(session), binding_id="b")

        notify = Mock()
        with patch.object(cli, "_resolve_run_build", return_value=dict(
                executable_path=build_info["executable_path"], selected_product_build=build_info)), \
                patch.object(cli, "_current_source_executable_readiness", return_value=dict(build_info, status="ready")), \
                patch.object(harness, "validate_selected_product_build", return_value=(build_info, None)), \
                patch.object(scratch, "_registry", side_effect=handle) as registry_call, \
                patch.object(world_examples, "record_attempt", return_value={"run_id": "attempt"}), \
                patch.object(sys, "stderr"):
            args = dict(world=world, build_receipt=self.receipt, registry=registry, terminal=True)
            self.assertEqual(scratch.launch_scratch(**args, dry_run=True)["status"], "preflight_passed")
            registry_call.assert_not_called()
            live = scratch.launch_scratch(**args, on_launch=notify)
            self.assertEqual(live["status"], "launched", live)
            self.assertEqual(live["profile"], selected["profile"])
            self.assertEqual(notify.call_args.args[0]["status"], "starting")
            self.assertEqual(live["native_run_id"], "native-a")
            build_info["build_configuration"]["renderer"] = "tiles"
            self.assertEqual(scratch.launch_scratch(**args, dry_run=True)["status"], "blocked")
            self.assertEqual(registry_call.call_count, 3)

    @unittest.skipUnless(os.name == "posix", "POSIX PTY adapter")
    def test_pty_child_uses_machine_numbers_and_retains_utf8(self):
        env = {"LC_ALL": "en_US.UTF-8", "OPENCLAW_HARNESS_CACHE_DIR": "other-game"}
        profile = self.root / "scratch"
        lease = Mock(inherited_fds=())
        with ExitStack() as stack:
            for name, result in (
                ("should_use_curses_terminal", True), ("current_owner", lease),
                ("userdir_for_profile", profile), ("reject_aliases", None),
                ("build_game_command", ["not-a-game"]), ("repo_root", self.root),
                ("bind_transition_event_stream", {"run_id": "r", "event_path": "none"}),
                ("open_semantic_wake_pipe", (101, 102, {})),
            ):
                stack.enter_context(patch.object(harness, name, return_value=result))
            stack.enter_context(patch.object(harness.CursesTerminalTransport, "open", return_value=(Mock(), 103)))
            stack.enter_context(patch.object(os, "close"))
            popen = stack.enter_context(patch.object(subprocess, "Popen", side_effect=RuntimeError("captured")))
            with self.assertRaisesRegex(RuntimeError, "captured"):
                harness.launch_game("scratch", "world", self.root, executable="fake-game",
                                    terminal_transport="pty", child_environment=env)
        child = popen.call_args.kwargs["env"]
        self.assertNotIn("LC_ALL", child)
        self.assertEqual(child["LC_NUMERIC"], "C")
        self.assertEqual(child["LC_CTYPE"], env["LC_ALL"])
        self.assertEqual(child["OPENCLAW_HARNESS_CACHE_DIR"], str(profile / "cache/native"))
        self.assertEqual(child["OPENCLAW_HARNESS_SEMANTIC_RUN_ID"], "r")


class BuildTest(FolderTest):
    """Use a tiny fake tree. Both the compile and --version processes are mocked."""
    def setUp(self):
        super().setUp()
        self.build = self.root / "private"
        self.cache = self.build / "CMakeCache.txt"
        self.test = self.build / "tests/cata_test"
        self.binary = self.build / "src/cataclysm"
        for path in (self.test.parent, self.binary.parent, self.root / "src", self.root / "data"):
            path.mkdir(parents=True)
        self.test.write_bytes(b"native")
        self.binary.write_bytes(b"game")
        self.cache.write_text(f"CMAKE_HOME_DIRECTORY:INTERNAL={self.root}\n"
                              "CURSES:BOOL=ON\nSOUND:BOOL=OFF\nTILES:BOOL=OFF\nTESTS:BOOL=ON\n")
        self.receipt.unlink()
        self.stack = ExitStack()
        self.addCleanup(self.stack.close)
        for name, result in (("repo_root", self.root), ("current_head_short", "abcde"),
                             ("product_build_receipt_archive_path", self.receipt)):
            self.stack.enter_context(patch.object(harness, name, return_value=result))
        self.source = self.stack.enter_context(patch.object(harness, "product_source_binding",
                                               return_value={"ok": True, "sha256": "source-a"}))
        self.compile = self.stack.enter_context(patch.object(subprocess, "run"))
        self.version = self.stack.enter_context(patch.object(subprocess, "check_output", return_value="abcde"))

    def test_receipt_pins_two_products_sources_and_data(self):
        self.assertEqual(build.build_product(self.build, self.deadline), self.receipt)
        info = game.load(self.receipt)
        self.assertEqual(info["executable_sha256"], build.file_hash(self.binary))
        self.assertEqual(info["native_test_sha256"], build.file_hash(self.test))
        self.assertEqual(info["product_source_sha256"], "source-a")
        self.assertIn("cata_test", self.compile.call_args.args[0])
        (self.root / "data/cache").mkdir()
        (self.root / "data/cache/index").write_text("runtime cache")
        self.assertEqual(info["data_sha256"], build.data_digest(self.root))
        (self.root / "data/terrain").write_text("changed")
        self.assertNotEqual(info["data_sha256"], build.data_digest(self.root))

    def test_build_and_version_share_the_campaign_deadline(self):
        with patch.object(build, "time") as clock:
            clock.time.return_value = 100
            with self.assertRaises(TimeoutError):
                build.build_product(self.build, 100)
            self.compile.assert_not_called()
            self.assertFalse((self.root / "src/version.h").exists())
            clock.time.return_value = 97
            self.compile.side_effect = lambda *a, **kw: setattr(clock.time, "return_value", 99)
            build.build_product(self.build, 100)
            self.assertEqual(self.compile.call_args.kwargs["timeout"], 3)
            self.assertEqual(self.version.call_args.kwargs["timeout"], 1)

    def test_config_checks_precede_any_process(self):
        text = self.cache.read_text()
        for value in (str(self.root), "CURSES:BOOL=ON", "SOUND:BOOL=OFF", "TILES:BOOL=OFF", "TESTS:BOOL=ON"):
            with self.subTest(setting=value):
                self.cache.write_text(text.replace(value, value + "-wrong"))
                with self.assertRaises(ValueError):
                    build.build_product(self.build, self.deadline)
        self.compile.assert_not_called()
        self.assertFalse(self.receipt.exists())

    def test_mismatch_refuses_to_publish_or_rebuild_expected_tests(self):
        with self.assertRaises(ValueError):
            build.build_product(self.build, self.deadline, expected_test="other")
        self.assertNotIn("cata_test", self.compile.call_args.args[0])
        self.assertFalse(self.receipt.exists())
        self.version.return_value = "wrong"
        with self.assertRaises(ValueError):
            build.build_product(self.build, self.deadline)
        self.source.side_effect = [{"ok": True, "sha256": "source-a"}, {"ok": True, "sha256": "source-b"}]
        with self.assertRaisesRegex(ValueError, "Source changed"):
            build.build_product(self.build, self.deadline)
        self.assertFalse(self.receipt.exists())


class PilotTest(FolderTest):
    def test_one_deadline_for_retry_and_revalidate_bytes_before_dispatch(self):
        binary = self.root / "game"
        binary.write_bytes(b"first")
        (self.root / "data").mkdir()
        game.save(self.receipt, dict(executable_path=str(binary), executable_sha256=build.file_hash(binary),
                                    data_sha256=build.data_digest(self.root)))
        request = dict(run_id="r", cases=[self.spec], deadline=self.deadline)
        folder = self.root / "campaign"
        with patch.object(harness, "repo_root", return_value=self.root), \
                patch.object(play, "run_child", return_value=dict(case="a", closed=True)) as run:
            play.campaign(folder, request, self.receipt)
            run.assert_called_once_with(folder / "a", self.deadline)
            with self.assertRaisesRegex(ValueError, "deadline"):
                play.campaign(folder, dict(request, deadline=self.deadline + 1), self.receipt)
            binary.write_bytes(b"other")
            with self.assertRaisesRegex(ValueError, "binary"):
                play.campaign(folder, request, self.receipt)
            binary.write_bytes(b"first")
            (self.root / "data/terrain").write_text("changed")
            with self.assertRaisesRegex(ValueError, "data"):
                play.campaign(folder, request, self.receipt)
            run.assert_called_once()

    def test_validate_rejects_case_aliases_and_missing_handoff_partner(self):
        a = dict(self.spec, challenge="wait")
        b = dict(self.spec, id="b", challenge="other", mode="pause")
        play.validate([a, b], 2)
        for cases, slots in (([a], 2), ([a, b], 1), ([a, a], 2), ([dict(self.spec, id="../b")], 1),
                             ([dict(self.spec, turns=True)], 1), ([dict(self.spec, mode="scout_walk")], 1)):
            with self.assertRaises(ValueError):
                play.validate(cases, slots)

    def test_waits_respect_time_left_and_return_interruptions_to_player(self):
        self.assertEqual(play.wait_action(299, view(0), self.spec), dict(action="wait", minutes=1, policy="ignore"))
        self.assertEqual(play.wait_action(300, view(0), dict(self.spec, policy="safe"))["policy"], "safe")
        self.assertEqual(play.wait_action(30, view(0), self.spec), {"action": "world.pause"})
        trace = [view(100), view(130, action="wait")]
        with patch.object(play, "choose", return_value=({"action": "world.pause"}, 8)) as decide:
            choice, cost = play.next_choice(self.spec, trace, view(130, remaining_turns=30), self.deadline)
            self.assertEqual((choice, cost), ({"action": "world.pause"}, 8))
            decide.assert_called_once()
        self.assertEqual(play.next_choice(self.spec, trace, view(160), self.deadline), (None, 0))

    def test_blocked_escape_allows_a_new_decision_but_never_restarts_the_watch(self):
        start = view(100)
        leaving = dict(pos=start["pos"], turn=102, reason="leave after noise")
        block = view(102, stationary_end=leaving, action="world.move.west",
                     actions=[{"action": n} for n in ("world.pause", "world.move.east",
                                                       "world.toggle_safemode", "world.debug_menu")])
        with patch.object(game, "select", return_value=(0, 7)) as decide:
            choice, _ = play.next_choice(self.spec, [start, block], block, self.deadline)
            self.assertEqual(choice, {"action":"world.move.east"})
            self.assertEqual([a.strip() for a in decide.call_args.args[1]][:2],
                             ["world.move.east", "world.toggle_safemode"])
        stopped, reason = play.outcome(self.spec, [start, block])
        self.assertEqual(stopped, "interrupted")
        self.assertIn("No displacement", reason)
        moved = view(103, (3,4,0), stationary_end=leaving)
        self.assertEqual(play.next_choice(self.spec, [start, block, moved], moved, self.deadline),
                         (None, 0))
        result, reason = play.outcome(self.spec, [start, block, moved])
        self.assertEqual(result, "interrupted")
        self.assertIn("Position changed", reason)

    def test_exploration_controls_require_a_visit_and_physical_return(self):
        start = view(100)
        end = view(104)
        spec = dict(self.spec, mode="explore", visit_and_return=[4,4,0])
        one = view(101, (3,4,0))
        two = view(102, (4,4,0))
        trace = [start, one, two, view(103,(3,4,0)), end]
        self.assertEqual(play.outcome(spec, trace)[0], "pass")
        self.assertEqual(play.next_choice(spec, trace, end, self.deadline), (None, 0))
        for bad in ([start, one, end], [start, two, end], trace[:-1]):
            self.assertEqual(play.outcome(spec, bad)[0], "inconclusive")

    def test_interruption_needs_a_cancel_then_a_paid_step(self):
        cancel = [view(100), view(101, owner="prompt", action="wait"),
                  view(102, action="prompt.choose")]
        move = view(103, (3,4,0), action="world.move.east", stationary_end={"turn":102, "pos":[2,4,0]})
        self.assertEqual(play.interruption_outcome("stop", cancel)[0], "pass")
        self.assertEqual(play.interruption_outcome("flee", cancel+[move])[0], "pass")
        cancel[-1]["hostiles"] = [[-1,5,0]]
        self.assertEqual(play.interruption_outcome("flee", cancel+[move])[0], "pass")
        closer = dict(move, pos=[1,3,0], action="world.move.northwest")
        self.assertEqual(play.interruption_outcome("flee", cancel+[closer])[0], "fail")
        for trace in (cancel, cancel+[dict(move, turn=102)], cancel+[dict(move, pos=[2,4,0])],
                      cancel+[dict(move, pos_current=False)], cancel+[dict(move, action="world.pause")],
                      cancel[:2]+[dict(cancel[2],turn=160),dict(move,turn=161)]):
            self.assertNotEqual(play.interruption_outcome("flee", trace)[0], "pass")

    def test_flee_goal_survives_the_cancellation_prompt(self):
        spec = dict(self.spec, interrupt_response="flee")
        now = view(102, action="prompt.choose", remaining_turns=58, hostiles=[[-1,5,0]],
                   actions=[{"action":"world.move.east", "requires_leave_reason":True}])
        with patch.object(game, "select", return_value=(0, 3)) as decide:
            choice, _ = play.next_choice(spec, [view(100), now], now, self.deadline)
        prompt, labels, _ = decide.call_args.args
        self.assertIn("move one square away", prompt)
        self.assertIn("nearest visible threat 4", labels[0])
        self.assertEqual(choice["action"], "world.move.east")

    def test_luna_cancels_and_stays_after_two_turns(self):
        session = Mock()
        session.ready.return_value = view(100)
        session.reply.side_effect = [view(101, owner="prompt", pos_current=False),
                                     view(102, remaining_turns=58)]
        case = dict(self.spec, interrupt_response="stop")
        with patch.object(play, "choose", return_value=({"action":"prompt.choose"}, 4)), \
                patch.object(play, "identity", return_value=[12,14,"run-a","profile-a"]):
            result = play.perform(self.root, {"deadline": self.deadline}, case,
                                  session, dict(native_run_id="run-a", cost=0))
        self.assertEqual(result["outcome"], "pass")
        self.assertEqual(result["actions"], 2)

    def test_a_completed_damage_watch_requires_an_observed_loss(self):
        for loss in (None, 104):
            folder = self.root / str(loss)
            folder.mkdir()
            session = Mock()
            session.ready.return_value = view(100)
            session.reply.return_value = view(160)
            measurement = dict(release_turn=103, first_loss_turn=loss, loss={"torso": 1} if loss else {})
            with patch.object(play.factory_player, "damage_result", return_value=measurement) as assess, \
                    patch.object(play, "identity", return_value=[12,14,"run-a","profile-a"]):
                result = play.perform(folder, {"deadline": self.deadline}, dict(self.spec, damage_after=3),
                                      session, dict(native_run_id="run-a", cost=0, setup={"turn":100, "player":[2,4,0]}))
            self.assertEqual(result["outcome"], "pass" if loss else "inconclusive")
            self.assertEqual(result["damage"], measurement)
            self.assertEqual(assess.call_args.kwargs, {"end_turn":160})

    def test_only_observed_progress_counts(self):
        start = view(100)
        def verdict(*rows, mode="stationary"):
            return play.outcome(dict(self.spec, mode=mode), [start, *rows])[0]

        self.assertEqual(verdict(view(160)), "pass")
        self.assertNotEqual(verdict(view(159)), "pass")
        self.assertNotEqual(verdict(view(160, owner="prompt")), "pass")
        self.assertNotEqual(verdict(view(160, pos=None)), "pass")
        self.assertNotEqual(verdict(view(160, stationary_end={"reason": "left"})), "pass")
        self.assertNotEqual(verdict(view(99), view(160)), "pass")
        self.assertNotEqual(verdict(view(120), view(110), view(160)), "pass")
        self.assertNotEqual(verdict(play.sample(view(160, pos_current=False))), "pass")
        self.assertNotEqual(verdict(view(120, (3, 4, 0)), view(160)), "pass")
        self.assertEqual(verdict(view(101, (3, 4, 0)), view(102), mode="return"), "pass")
        self.assertNotEqual(verdict(view(101, (4, 4, 0)), view(102), mode="return"), "pass")
        self.assertNotEqual(verdict(view(102), mode="return"), "pass")

    def test_recovered_successor_is_accounted_once_without_reissue(self):
        client = Mock()
        client.ready.return_value = view(160)
        progress = dict(trace=[play.sample(view(100))], decisions=1, cost=16, intent={
            "frame": "frame-100", "action": "wait", "choice": dict(action="wait", policy="stop", minutes=1)})
        game.save(self.root / "progress.json", progress)
        with patch.object(play, "identity", return_value=[12, 14, "run-a", "profile-a"]):
            result = play.perform(self.root, {"deadline": self.deadline}, self.spec, client,
                                  {"cost": 3, "native_run_id": "run-a"})
        client.reply.assert_not_called()
        self.assertEqual((result["actions"], result["fresh_tokens"], result["outcome"]), (1, 16, "pass"))
        self.assertNotIn("intent", game.load(self.root / "progress.json"))

    def test_scout_result_requires_a_trace_aligned_with_player_time(self):
        for start, count, x, aligned in ((100, 60, 2, True), (100, 18, 2, True), (101, 60, 2, False),
                                         (100, 61, 2, False), (100, 60, 3, False)):
            with self.subTest(start=start, turns=count, player_x=x):
                folder = self.root / f"{start}-{count}-{x}"
                folder.mkdir()
                session = Mock()
                session.ready.return_value = view(100)
                session.reply.return_value = view(160)
                before = {"turn": start, "player": [x, 4, 0]}
                after = dict(before, turn=start + count - 1, arrived=True)
                facts = dict(start=before, last=after, turns=count, outcome="pass", arrived=True,
                             sample={"before": before, "after": after}, findings=[], evidence="Arrived")
                session.ready.return_value.update(objective=self.spec["question"], text="Visible road")
                with patch.object(play, "select", return_value=(0, 7)), patch("factory_scout.observe", return_value=facts), \
                        patch.object(play, "identity", return_value=[12, 14, "run-a", "profile-a"]):
                    result = play.perform(folder, {"deadline": self.deadline}, dict(self.spec, scouts=True),
                                          session, dict(native_run_id="run-a", cost=3))
                if aligned:
                    self.assertEqual(result["outcome"], "pass")
                    self.assertEqual(result["sample"], facts["sample"])
                else:
                    self.assertNotEqual(result["outcome"], "pass")
                    self.assertIsNone(result.get("sample"))
                    self.assertFalse(result["findings"])

    def worker_inputs(self):
        folder = self.root / "a"
        folder.mkdir()
        game.save(self.root / "campaign.json", dict(run_id="r", cases=[self.spec],
                                                    deadline=self.deadline, receipt=str(self.receipt)))
        controller = Mock(path=folder / "factory-session.json")
        controller.state.return_value = view(100)
        controller.close.return_value = {"phase": "closed"}
        info = dict(session=str(folder), binding_id="bound-a", native_run_id="run-a", cost=3)
        game.save(folder/"player-setup.json", dict(ok=True, player=[2,4,0], turn=100, traits_before=[],
                    run_id="run-a", traits_after=["DEBUG_LS", "DEBUG_NODMG"], interventions=[],
                    safe_mode_before=True, auto_safe_mode_before=True,
                    safe_mode_after=False, auto_safe_mode_after=False))
        return folder, controller, info

    def test_ambiguous_request_stays_reconnectable(self):
        folder, controller, info = self.worker_inputs()
        with patch.object(play, "launch", return_value=info), \
                patch.object(play, "FactorySession", return_value=controller), \
                patch.object(play, "perform", side_effect=RuntimeError("Delivery uncertain for q")):
            with self.assertRaises(RuntimeError):
                play.worker(folder)
            self.assertFalse((folder / "result.json").exists())
            controller.close.assert_not_called()

    def test_bad_decision_closes_once_and_retry_returns_recorded_failure(self):
        folder, controller, info = self.worker_inputs()
        with patch.object(play, "launch", return_value=info) as launch, \
                patch.object(play, "FactorySession", return_value=controller), \
                patch.object(play, "perform", side_effect=ValueError("Unknown action index")) as perform:
            result = play.worker(folder)
            self.assertTrue(result["closed"])
            self.assertNotEqual(result["outcome"], "pass")
            self.assertEqual(play.worker(folder), result)
            launch.assert_called_once()
            perform.assert_called_once()
            controller.close.assert_called_once()

    def test_unknown_delivery_and_expired_campaign_never_replay(self):
        client = Mock()
        pending = dict(pending="q", phase="pending")
        deliveries = ("unknown", "queued", "active", "recorded")
        for delivery in deliveries:
            with self.subTest(delivery=delivery):
                client.ready.reset_mock()
                client.ready.side_effect = [dict(pending="q", phase="uncertain", delivery=delivery,
                                                 error="bridge_ended_before_response"), view(100)]
                with self.assertRaises(RuntimeError):
                    play.settle(client, pending, self.deadline)
                client.ready.assert_called_once()
        client.ready.reset_mock()
        with self.assertRaises(TimeoutError):
            play.settle(client, pending, time.time() - 1)
        client.ready.assert_not_called()
        client.reply.assert_not_called()

    def test_wait_handoff_with_independent_file_spools_and_stale_reply(self):
        # The real controller and play client exchange requests and authenticated
        # response files. Only publication and interleaving are simulated.
        from factory_session_test import Game

        a, b = Game(self.root / "a"), Game(self.root / "b")
        initial, other = a.start(), b.start()
        log = a.path / "events.jsonl"
        a.write("game-process.json", dict(run_id=initial["run_id"], log_paths={
            "native_semantic_events": {"scope": "run_bound", "path": str(log)}}))
        game.save(self.root / "prepared.json", play.sample(other))
        original_reply, other_reply = a.session.reply, b.session.reply
        ready, until = a.session.ready, play.until

        def submit(ticket, action, wait_seconds=0):
            pending = original_reply(ticket, action, 0)
            rid = pending["pending"]
            a.status("awaiting_response", inflight_request_id=rid)
            a.write("active-request.json", dict(request_id=rid, run_id=initial["run_id"],
                                                binding_id=initial["binding_id"], session_generation=0))
            event = dict(run_id=initial["run_id"], requested_run_id=initial["run_id"],
                         event="surface_receipt", action_id="wait.1m",
                         request_id="native-a", game_turn=501, accepted=True, wall_time=time.time_ns() // 1000000)
            log.write_text("openclaw_harness_semantic_step: " + json.dumps(event) + "\n")
            return pending

        def dispatch_other(ticket, action, wait_seconds=0):
            self.assertEqual(a.session.state()["player"], "replacement-luna")
            self.assertIsNotNone(a.session.state()["pending"])
            pending = other_reply(ticket, action, 0)
            b.publish(501)
            return pending

        def barrier(path, deadline):
            if path.name == "other.json":
                play.challenge(b.session, b.path, "other", other, {"action": "world.pause"}, deadline)
            return until(path, deadline)

        def collect(*args):
            self.assertTrue((self.root / "other.json").is_file())
            a.publish(560)
            return ready(*args)

        def identity(session):
            return [12, 14, "run-a", "profile-a"] if session is a.session else [13, 15, "run-b", "profile-b"]

        with patch.object(a.session, "reply", side_effect=submit), patch.object(a.session, "ready", side_effect=collect), \
                patch.object(b.session, "reply", side_effect=dispatch_other), \
                patch.object(play, "until", side_effect=barrier), \
                patch.object(play, "identity", side_effect=identity), \
                patch.object(play, "native_wait_end", return_value={"at": time.time_ns() // 1000000 + 100}) as end:
            result = play.challenge(a.session, a.path, "wait", initial,
                                    dict(action="wait", minutes=1, policy="stop"), time.time() + 2)
        evidence = game.load(self.root / "handoff.json")
        end.assert_called_once_with(a.session, result, evidence["request"], evidence["native"],
                                    evidence["other"]["end"])
        self.assertEqual(evidence["native_end"], end.return_value)
        self.assertTrue(evidence["stale_rejected"])
        self.assertTrue(evidence["still_pending"])
        self.assertEqual(evidence["request"], result["request_id"])
        self.assertEqual(result["player"], "replacement-luna")
        self.assertEqual([len(a.requests()), len(b.requests())], [2, 2])

    def test_native_wait_must_advance_after_other_game_before_matching_final_frame(self):
        client = Mock(session=self.root)
        log = self.root / "events.jsonl"
        game.save(self.root / "game-process.json", dict(run_id="run-a", log_paths={
            "native_semantic_events": {"scope": "run_bound", "path": str(log)}}))
        started = dict(request="wait", turn=101, at=1000)
        final = view(160, request_id="wait")
        progress = dict(event="surface_descriptor", run_id="run-a", wall_time=1201,
                        game_turn=159, frame_id="frame-159")
        end = dict(progress, game_turn=160, wall_time=1210, frame_id=final["frame"])

        def check(*rows, request="wait"):
            log.write_text("".join("openclaw_harness_semantic_step: " + json.dumps(row) + "\n"
                                   for row in rows))
            return play.native_wait_end(client, final, request, started, 1200 * 1_000_000)

        self.assertEqual(check(progress, end)["progress"]["turn"], 159)
        for rows in ((end,), (end, progress), (dict(progress, wall_time=1200), end),
                     (dict(progress, run_id="other"), end), (dict(progress, game_turn=101), end),
                     (progress, dict(end, frame_id="unrelated")), (progress, dict(end, game_turn=161)),
                     (progress, dict(end, run_id="other"))):
            with self.subTest(rows=rows):
                self.assertIsNone(check(*rows))
        self.assertIsNone(check(progress, end, request="different"))

    def test_accepted_wait_requires_advancing_native_turn_in_this_run(self):
        client = Mock(session=self.root)
        client.state.return_value = {"pending": "wait"}
        log = self.root / "events.jsonl"
        receipt = self.root / "wait.receipt.json"
        owner = dict(run_id="run-a", log_paths={"native_semantic_events": {"scope": "run_bound", "path": str(log)}})
        game.save(self.root / "game-process.json", owner)
        event = dict(run_id="run-a", requested_run_id="run-a", wall_time=1000, game_turn=101,
                     event="surface_receipt",
                     action_id="wait.1m", accepted=True, request_id="native-action")
        rows = [dict(event, run_id="run-b", game_turn=202), dict(event, wall_time=800, game_turn=203),
                dict(event, game_turn=100), dict(event, accepted=False, game_turn=204),
                dict(event, requested_run_id="run-b", game_turn=205),
                dict(event, request_id="", game_turn=206), event]
        log.write_text("".join("openclaw_harness_semantic_step: " + json.dumps(row) + "\n" for row in rows))
        def observe():
            return play.native_wait_started(client, 900, view(100), "wait", receipt, time.time() + .2)
        self.assertEqual(observe()["turn"], 101)
        client.state.return_value = {"pending": "different"}
        with self.assertRaises(ValueError):
            observe()
        client.state.return_value = {"pending": "wait"}
        receipt.touch()
        with self.assertRaises(ValueError):
            observe()
        game.save(self.root / "game-process.json", dict(owner, run_id="run-b"))
        with self.assertRaises(ValueError):
            observe()


if __name__ == "__main__":
    unittest.main()
