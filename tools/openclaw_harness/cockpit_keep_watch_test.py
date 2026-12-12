#!/usr/bin/env python3
"""Focused contract checks for the guarded Keep watch cockpit recipe."""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

HARNESS_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(HARNESS_DIR))

import cockpit  # noqa: E402


def frame(sequence: int, minutes: int, safety: dict[str, object]) -> dict[str, object]:
    return {
        "run_id": "keep-watch-proof",
        "frame_id": f"keep-watch-proof:{sequence}",
        "state": "world",
        "observed_turn": sequence,
        "game_minutes": minutes,
        "provenance": "native_semantic_step_trace",
        "observation": {
            "schema": "caol-avatar-visible-v1",
            "avatar": {"name": "Ada"},
            "visible_local": [],
        },
        "valid_actions": ["world.wait"],
        "action_inputs": {"world.wait": "."},
        "keep_watch_safety": safety,
    }


def bound() -> dict[str, object]:
    return {
        "basis": "scheduler_boundary",
        "source": "native scheduler target minus current game minute",
        "unit": "game_minutes",
        "maximum": 2,
        "progress_required": True,
    }


def distraction_surface(sequence: int, kind: str, distraction_type: str | None,
                        *, text: str = "Somebody said something!") -> dict[str, object]:
    payload = {} if distraction_type is None else {"distraction_type": distraction_type}
    if kind == "prompt":
        payload.update({"title": "CANCEL_ACTIVITY_OR_IGNORE_QUERY", "text": text})
        return {
            "schema_version": 1, "event": "surface_descriptor", "run_id": "keep-watch-proof",
            "frame_id": f"keep-watch-proof:{sequence}", "surface_id": f"surface:{sequence}",
            "kind": "prompt", "breadcrumbs": ["Activity distraction", "CANCEL_ACTIVITY_OR_IGNORE_QUERY"],
            "payload": payload, "valid_actions": [
                {"id": "prompt.choose", "stable_id": f"prompt-option:{sequence}",
                 "label": "IGNORE", "enabled": True},
            ],
        }
    return {
        "schema_version": 1, "event": "surface_descriptor", "run_id": "keep-watch-proof",
        "frame_id": f"keep-watch-proof:{sequence}", "surface_id": f"surface:{sequence}",
        "kind": "activity_distraction", "breadcrumbs": ["Activity distraction"],
        "payload": payload, "valid_actions": [
            {"id": "activity.ignore", "stable_id": "", "label": "activity.ignore", "enabled": True},
        ],
    }


class KeepWatchTest(unittest.TestCase):
    def test_rejected_activity_ignore_refreshes_only_fresh_classified_prompt(self):
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        for variant in ("fresh", "unchanged", "unknown", "unknown_type", "foreign_receipt", "timeout", "danger"):
            with self.subTest(variant=variant):
                start = frame(1, 100, clear)
                old = distraction_surface(2, "activity_distraction", "noise")
                prompt = distraction_surface(3, "prompt", "noise")
                if variant == "unchanged":
                    prompt = old
                elif variant == "unknown":
                    prompt["payload"]["title"] = "unrelated prompt"
                elif variant == "unknown_type":
                    prompt["payload"]["distraction_type"] = "unrecognized_event"
                elif variant == "danger":
                    prompt["payload"]["distraction_type"] = "pain"
                target = frame(4, 101, clear)
                target.update({"schema_version": 1, "event": "surface_descriptor", "surface_id": "surface:4",
                               "kind": "world", "breadcrumbs": ["World"], "payload": {},
                               "valid_actions": [{"id": "world.wait", "stable_id": "",
                                                  "label": "Wait", "enabled": True}]})
                current = [start]
                calls = []

                def dispatch(issuing, action_id, stable_id=None):
                    calls.append((issuing["frame_id"], action_id))
                    if action_id == "world.wait":
                        current[0] = old
                        return {"native_receipt": {"run_id": issuing["run_id"],
                            "frame_id": issuing["frame_id"], "action_id": action_id,
                            "accepted": True}, "next_frame": old}
                    if action_id == "activity.ignore":
                        current[0] = prompt
                        if variant == "timeout":
                            return {"accepted": False, "reason": "native_surface_receipt_timeout",
                                    "action_outcome": "unknown"}
                        return {"native_receipt": {"run_id": "foreign" if variant == "foreign_receipt" else issuing["run_id"],
                            "requested_run_id": issuing["run_id"], "requested_frame_id": issuing["frame_id"],
                            "requested_surface_id": issuing["surface_id"], "action_id": action_id,
                            "accepted": False, "rejection_reason": "wrong_surface"}}
                    self.assertEqual(action_id, "prompt.choose")
                    current[0] = target
                    return {"native_receipt": {"run_id": issuing["run_id"], "requested_run_id": issuing["run_id"],
                        "requested_frame_id": issuing["frame_id"], "requested_surface_id": issuing["surface_id"],
                        "consuming_surface_id": issuing["surface_id"], "frame_id": issuing["frame_id"],
                        "action_id": action_id, "accepted": True}, "next_frame": target}

                channel = cockpit.CockpitRunChannel(lambda: current[0], dispatch,
                    binding_id="binding-a", read_binding_id=lambda: "binding-a")
                result = cockpit.CockpitService(run_channel=channel).call({"action": "game.wait", "wait": {
                    "enabled": True, "target_game_minutes": 101, "bound": bound(),
                    "recipe": ["world.wait"], "danger_handling": "handle_classified_non_dangerous"
                              if variant == "danger" else "ignore_danger_and_interruptions"}})
                self.assertEqual(result.get("ok"), variant == "fresh", result)
                self.assertEqual([item[1] for item in calls],
                                 ["world.wait", "activity.ignore", "prompt.choose"] if variant == "fresh"
                                 else ["world.wait", "activity.ignore"])
                if variant == "fresh":
                    rejection = result["result"]["handled_interruptions"][0]
                    self.assertEqual(rejection["rejected_native_receipt"]["rejection_reason"], "wrong_surface")
                if variant == "danger":
                    self.assertEqual(result["error"], "keep_watch_unsafe_condition")

    def service(self, frames: list[dict[str, object]], *,
                omit_activity_successor: bool = False) -> tuple[cockpit.CockpitService, list[str]]:
        index = [0]
        dispatched: list[str] = []

        def dispatch(issuing: dict[str, object], action_id: str,
                     stable_id: str | None = None) -> dict[str, object]:
            dispatched.append(action_id)
            index[0] += 1
            native_receipt = {
                "run_id": issuing["run_id"], "frame_id": issuing["frame_id"],
                "action_id": action_id, "accepted": True,
            }
            if stable_id is not None:
                native_receipt["stable_id"] = stable_id
            if "surface_id" in issuing:
                native_receipt.update({
                    "requested_run_id": issuing["run_id"],
                    "requested_frame_id": issuing["frame_id"],
                    "requested_surface_id": issuing["surface_id"],
                    "consuming_surface_id": issuing["surface_id"],
                })
                if frames[index[0]].get("provenance") == "native_wait_duration_receipt":
                    native_receipt["provenance"] = "native_wait_duration_legacy_receipt"
            if omit_activity_successor and action_id.startswith("activity."):
                native_receipt.pop("requested_surface_id", None)
                native_receipt.pop("consuming_surface_id", None)
                return {
                    "native_receipt": native_receipt,
                    "surface_request": {
                        "run_id": issuing["run_id"], "surface_id": issuing["surface_id"],
                        "frame_id": issuing["frame_id"], "action_id": action_id,
                    },
                    "next_frame": None,
                }
            return {
                "native_receipt": native_receipt,
                "next_frame": frames[index[0]],
                "_next_frame": frames[index[0]],
            }

        def await_native_completion(activity_frame_id: str) -> None:
            self.assertEqual(frames[index[0]]["frame_id"], activity_frame_id)
            index[0] += 1

        channel = cockpit.CockpitRunChannel(
            lambda: frames[index[0]], dispatch,
            binding_id="binding-a", read_binding_id=lambda: "binding-a",
            await_native_completion=await_native_completion,
            enforce_continuation_bounds=True,
        )
        return cockpit.CockpitService(run_channel=channel), dispatched

    @staticmethod
    def menu_frame(sequence: int, *, stable_id: str = "wait-choice", label: str = "Wait a while") -> dict[str, object]:
        return {
            "schema_version": 1, "event": "surface_descriptor", "run_id": "keep-watch-proof",
            "frame_id": f"keep-watch-proof:{sequence}", "surface_id": f"surface:{sequence}",
            "kind": "menu", "breadcrumbs": ["Wait"], "payload": {},
            "valid_actions": [{"id": "menu.choose", "stable_id": stable_id,
                               "label": label, "enabled": True}],
        }

    def test_declared_stable_menu_choice_is_the_only_generic_menu_authority(self) -> None:
        start = frame(1, 100, {"classification": "clear", "monster": False, "danger": False, "damage": False})
        target = frame(3, 101, {"classification": "clear", "monster": False, "danger": False, "damage": False})
        target.update({
            "schema_version": 1, "event": "surface_descriptor", "surface_id": "surface:3",
            "kind": "world", "breadcrumbs": ["World"], "payload": {},
            "valid_actions": [{"id": "world.wait", "stable_id": "", "label": "world.wait", "enabled": True}],
        })
        service, dispatched = self.service([start, self.menu_frame(2), target])
        recipe = ["world.wait", {"action_id": "menu.choose", "stable_id": "wait-choice", "label": "Wait a while"}]
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(), "recipe": recipe,
        }})
        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "menu.choose"])

    def test_semantic_wait_menus_use_advertised_stable_choices(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode = self.menu_frame(
            2, stable_id="wait-mode:wait-a-while", label="Wait a while",
        )
        duration = self.menu_frame(3, stable_id="", label="wait.1m")
        duration["valid_actions"] = [{
            "id": "wait.1m", "stable_id": "", "label": "wait.1m", "enabled": True,
        }]
        after_first_minute = self.menu_frame(4, stable_id="world-wait", label="Wait")
        after_first_minute.update({
            "kind": "world", "game_minutes": 101,
            "valid_actions": [{
                "id": "world.wait", "stable_id": "world-wait", "label": "Wait", "enabled": True,
            }],
        })
        next_mode = self.menu_frame(
            5, stable_id="wait-mode:wait-a-while", label="Wait a while",
        )
        next_duration = self.menu_frame(6, stable_id="", label="wait.1m")
        next_duration["valid_actions"] = [{
            "id": "wait.1m", "stable_id": "", "label": "wait.1m", "enabled": True,
        }]
        target = self.menu_frame(7, stable_id="world-wait", label="Wait")
        target.update({
            "kind": "world", "game_minutes": 102,
            "valid_actions": [{
                "id": "world.wait", "stable_id": "world-wait", "label": "Wait", "enabled": True,
            }],
        })
        service, dispatched = self.service([
            start, mode, duration, after_first_minute, next_mode, next_duration, target,
        ])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 102, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, [
            "world.wait", "menu.choose", "wait.1m",
            "world.wait", "menu.choose", "wait.1m",
        ])

    def test_terminal_exact_target_wins_over_a_late_player_cancel(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        target = frame(2, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        dispatched: list[str] = []
        cancelled = [False]

        def dispatch(issuing: dict[str, object], action_id: str,
                     stable_id: str | None = None) -> dict[str, object]:
            dispatched.append(action_id)
            cancelled[0] = True
            return {
                "native_receipt": {
                    "frame_id": issuing["frame_id"], "action_id": action_id, "accepted": True,
                },
                "next_frame": target, "_next_frame": target,
            }

        channel = cockpit.CockpitRunChannel(
            lambda: start if not dispatched else target, dispatch,
            binding_id="binding-a", read_binding_id=lambda: "binding-a",
            cancel_request=lambda: {"cancelled": cancelled[0], "reason": "player_cancelled"},
        )
        result = cockpit.CockpitService(run_channel=channel).call({
            "action": "game.keep_watch", "keep_watch": {
                "enabled": True, "target_game_minutes": 101, "bound": bound(),
                "recipe": ["world.wait"],
            },
        })

        self.assertTrue(result["ok"], result)
        self.assertEqual(result["result"]["stop_reason"], "target_reached")
        self.assertEqual(dispatched, ["world.wait"])

    def test_bounded_terminal_overshoot_is_explicit_success(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        overshot = frame(2, 102, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        service, dispatched = self.service([start, overshot])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(), "recipe": ["world.wait"],
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(result["result"]["stop_reason"], "target_reached_within_bound")
        self.assertEqual(result["result"]["terminal_game_minutes"], 102)
        self.assertEqual(result["result"]["target_overshoot_game_minutes"], 1)
        self.assertEqual(dispatched, ["world.wait"])

    def test_terminal_overshoot_beyond_derived_bound_fails_closed(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        exceeded = frame(2, 103, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        service, dispatched = self.service([start, exceeded])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(), "recipe": ["world.wait"],
        }})

        self.assertFalse(result["ok"], result)
        self.assertEqual(result["error"], "derived_bound_exhausted")
        self.assertEqual(result["failure"]["detail"]["observed"], 103)
        self.assertEqual(dispatched, ["world.wait"])

    def test_permissive_watch_receipts_the_explicit_semantic_damage_ignore_prompt(self) -> None:
        safety = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, safety)
        damage_prompt = {
            "schema_version": 1, "event": "surface_descriptor", "run_id": "keep-watch-proof",
            "frame_id": "keep-watch-proof:2", "surface_id": "surface:2", "kind": "prompt",
            "breadcrumbs": ["Activity distraction", "CANCEL_ACTIVITY_OR_IGNORE_QUERY"],
            "payload": {
                "title": "CANCEL_ACTIVITY_OR_IGNORE_QUERY",
                "text": "Ouch, something hurts! Stop waiting? (Case Sensitive)",
                "distraction_type": "pain",
            },
            "valid_actions": [
                {"id": "prompt.choose", "stable_id": "prompt-option:1", "label": "YES", "enabled": True},
                {"id": "prompt.choose", "stable_id": "prompt-option:2", "label": "NO", "enabled": True},
                {"id": "prompt.choose", "stable_id": "prompt-option:3", "label": "MANAGER", "enabled": True},
                {"id": "prompt.choose", "stable_id": "prompt-option:4", "label": "IGNORE", "enabled": True},
            ],
        }
        target = self.menu_frame(3, stable_id="world-wait", label="Wait")
        target.update({
            "kind": "world", "breadcrumbs": ["World"], "game_minutes": 101,
            "valid_actions": [{
                "id": "world.wait", "stable_id": "world-wait", "label": "Wait", "enabled": True,
            }],
        })
        service, dispatched = self.service([start, damage_prompt, target])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"], "danger_handling": "ignore_danger_and_interruptions",
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "prompt.choose"])
        self.assertEqual(result["result"]["handled_interruptions"], [{
            "classification": "damage_detected",
            "distraction_type": "pain",
            "decision": "ignore_explicit_activity_distraction",
            "observation_id": "keep-watch-proof:2",
            "action_id": "prompt.choose",
            "stable_id": "prompt-option:4",
        }])

    def test_permissive_watch_receipts_the_explicit_semantic_hostile_proximity_ignore_prompt(self) -> None:
        safety = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, safety)
        hostile_prompt = {
            "schema_version": 1, "event": "surface_descriptor", "run_id": "keep-watch-proof",
            "frame_id": "keep-watch-proof:2", "surface_id": "surface:2", "kind": "prompt",
            "breadcrumbs": ["Activity distraction", "CANCEL_ACTIVITY_OR_IGNORE_QUERY"],
            "payload": {
                "title": "CANCEL_ACTIVITY_OR_IGNORE_QUERY",
                "text": "The writhing stalker is dangerously close! Stop waiting? (Case Sensitive)",
                "distraction_type": "hostile_spotted_near",
            },
            "valid_actions": [
                {"id": "prompt.choose", "stable_id": "prompt-option:1", "label": "YES", "enabled": True},
                {"id": "prompt.choose", "stable_id": "prompt-option:2", "label": "NO", "enabled": True},
                {"id": "prompt.choose", "stable_id": "prompt-option:3", "label": "MANAGER", "enabled": True},
                {"id": "prompt.choose", "stable_id": "prompt-option:4", "label": "IGNORE", "enabled": True},
            ],
        }
        target = frame(3, 101, safety)
        target.update({
            "schema_version": 1, "event": "surface_descriptor", "surface_id": "surface:3",
            "kind": "world", "breadcrumbs": ["World"], "payload": {},
            "valid_actions": [{
                "id": "world.wait", "stable_id": "", "label": "world.wait", "enabled": True,
            }],
        })
        service, dispatched = self.service([start, hostile_prompt, target])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"],
            "danger_handling": "ignore_danger_and_interruptions",
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "prompt.choose"])
        self.assertEqual(result["result"]["handled_interruptions"], [{
            "classification": "hostile_proximity",
            "distraction_type": "hostile_spotted_near",
            "decision": "ignore_explicit_activity_distraction",
            "observation_id": "keep-watch-proof:2",
            "action_id": "prompt.choose",
            "stable_id": "prompt-option:4",
        }])

    def test_wait_menu_choice_reobserves_past_a_transient_world_successor(self) -> None:
        safety = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, safety)
        mode = self.menu_frame(2, stable_id="wait-mode:wait-a-while", label="Wait a while")
        transient = self.menu_frame(3, stable_id="world-wait", label="Wait")
        transient.update({
            "kind": "world", "breadcrumbs": ["World"],
            "valid_actions": [{"id": "world.wait", "stable_id": "", "label": "world.wait",
                               "enabled": True}],
        })
        duration = self.menu_frame(4, stable_id="", label="wait.1m")
        duration["valid_actions"] = [{
            "id": "wait.1m", "stable_id": "", "label": "wait.1m", "enabled": True,
        }]
        target = self.menu_frame(5, stable_id="world-wait", label="Wait")
        target.update({
            "kind": "world", "breadcrumbs": ["World"], "game_minutes": 101,
            "valid_actions": [{"id": "world.wait", "stable_id": "", "label": "world.wait",
                               "enabled": True}],
        })
        frames = [start, mode, transient, duration, target]
        index = [0]
        dispatched: list[str] = []

        def read_frame() -> dict[str, object]:
            return frames[index[0]]

        def dispatch(issuing: dict[str, object], action_id: str,
                     stable_id: str | None = None) -> dict[str, object]:
            dispatched.append(action_id)
            if action_id == "world.wait":
                index[0] = 1
                successor = mode
            elif action_id == "menu.choose":
                # The native receipt can expose World before the duration
                # descriptor is emitted; the next observation owns wait.1m.
                index[0] = 3
                successor = transient
            else:
                index[0] = 4
                successor = target
            receipt = {"accepted": True, "action_id": action_id, "frame_id": issuing["frame_id"]}
            if "surface_id" in issuing:
                receipt.update({"requested_frame_id": issuing["frame_id"],
                                "requested_surface_id": issuing["surface_id"],
                                "consuming_surface_id": issuing["surface_id"]})
            return {"native_receipt": receipt,
                    "next_frame": successor, "_next_frame": successor}

        channel = cockpit.CockpitRunChannel(
            read_frame, dispatch, binding_id="binding-a", read_binding_id=lambda: "binding-a",
        )
        result = cockpit.CockpitService(run_channel=channel).call({
            "action": "game.keep_watch", "keep_watch": {
                "enabled": True, "target_game_minutes": 101, "bound": bound(),
                "recipe": ["world.wait", "wait.1m"],
            },
        })

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "menu.choose", "wait.1m"])

    def test_semantic_world_owner_consumes_its_primitive_before_menu_handoff(self) -> None:
        start = self.menu_frame(1, stable_id="world-wait", label="Wait")
        start.update({
            "kind": "world", "game_minutes": 100,
            "valid_actions": [{"id": "world.wait", "stable_id": "world-wait",
                               "label": "Wait", "enabled": True}],
        })
        target = self.menu_frame(3, stable_id="world-wait", label="Wait")
        target.update({
            "kind": "world", "game_minutes": 101,
            "valid_actions": [{"id": "world.wait", "stable_id": "world-wait",
                               "label": "Wait", "enabled": True}],
        })
        service, dispatched = self.service([start, self.menu_frame(2), target])
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_delta_game_minutes": 1, "bound": bound(),
            "recipe": ["world.wait", {"action_id": "menu.choose", "stable_id": "wait-choice",
                                         "label": "Wait a while"}],
        }})
        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "menu.choose"])


    def test_declared_menu_choice_fails_closed_when_the_label_changes(self) -> None:
        start = frame(1, 100, {"classification": "clear", "monster": False, "danger": False, "damage": False})
        service, dispatched = self.service([start, self.menu_frame(2, label="Set an alarm")])
        recipe = ["world.wait", {"action_id": "menu.choose", "stable_id": "wait-choice", "label": "Wait a while"}]
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(), "recipe": recipe,
        }})
        self.assertEqual(result["error"], "keep_watch_menu_choice_not_advertised")
        self.assertEqual(dispatched, ["world.wait"])

    def test_descriptor_without_authorized_recipe_action_fails_closed_without_reobserving(self) -> None:
        unavailable = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        unavailable.update({
            "schema_version": 1, "event": "surface_descriptor", "surface_id": "surface:1",
            "kind": "world", "breadcrumbs": ["World"], "payload": {}, "valid_actions": [{
                "id": "menu.choose", "stable_id": "unrelated-choice",
                "label": "Set an alarm", "enabled": True,
            }],
        })
        reads = [0]

        def read_frame() -> dict[str, object]:
            reads[0] += 1
            return unavailable

        channel = cockpit.CockpitRunChannel(
            read_frame, lambda *_: self.fail("a non-advertised action must not dispatch"),
            binding_id="binding-a", read_binding_id=lambda: "binding-a",
        )
        result = cockpit.CockpitService(run_channel=channel).call({
            "action": "game.keep_watch", "keep_watch": {
                "enabled": True, "target_game_minutes": 101, "bound": bound(),
                "recipe": ["world.wait"],
            },
        })

        self.assertEqual(result["error"], "keep_watch_recipe_action_not_advertised")
        self.assertEqual(reads[0], 1)

    def test_rejected_owner_must_change_before_retry(self) -> None:
        raw = frame(8, 100, {"classification": "clear", "monster": False,
                             "danger": False, "damage": False})
        raw.update({"surface_id": "surface:8", "valid_actions": [
            {"id": "wait.1m", "stable_id": "", "label": "wait.1m", "enabled": True}]})
        dispatched = []
        def dispatch(*args):
            dispatched.append(args)
            if len(dispatched) > 1:
                self.fail("redispatched an already rejected native frame")
            return {"native_receipt": {"accepted": False, "rejection_reason": "wrong_surface"}}
        channel = cockpit.CockpitRunChannel(lambda: raw, dispatch, binding_id="a",
                                            read_binding_id=lambda: "a")
        result = channel.keep_watch({"enabled": True, "target_game_minutes": 101,
                                     "bound": bound(), "recipe": ["wait.1m"]})
        self.assertEqual(result["error"], "keep_watch_rejected_owner_unchanged")
        self.assertEqual(len(dispatched), 1)

    def test_stale_primitive_retries_only_when_the_fresh_owner_declares_it(self) -> None:
        safety = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(8, 100, safety)
        fresh = frame(11, 100, safety)
        target = frame(12, 101, safety)
        fresh_target = frame(13, 101, safety)
        for raw, surface_id in ((start, "surface:8"), (fresh, "surface:11"),
                                (target, "surface:12"), (fresh_target, "surface:13")):
            raw.update({"surface_id": surface_id, "valid_actions": [
                {"id": "wait.1m", "stable_id": "", "label": "wait.1m", "enabled": True},
            ]})
        current = [start]
        dispatched: list[str] = []

        def dispatch(issuing: dict[str, object], action_id: str, stable_id: str | None = None) -> dict[str, object]:
            dispatched.append(action_id)
            if len(dispatched) == 1:
                current[0] = fresh
                return {"native_receipt": {"accepted": False, "rejection_reason": "wrong_surface"}}
            current[0] = fresh_target
            return {"native_receipt": {"accepted": True, "frame_id": issuing["frame_id"],
                                        "action_id": action_id,
                                        "requested_surface_id": issuing["surface_id"],
                                        "consuming_surface_id": issuing["surface_id"]},
                    "next_frame": target, "_next_frame": target}

        channel = cockpit.CockpitRunChannel(lambda: current[0], dispatch, binding_id="binding-a",
                                            read_binding_id=lambda: "binding-a")
        service = cockpit.CockpitService(run_channel=channel)
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(), "recipe": ["wait.1m"],
        }})
        # The synthetic dispatcher deliberately does not publish the final
        # post-receipt observation.  Reaching this existing fail-closed
        # boundary proves recovery retried the same declaration exactly once.
        self.assertEqual(result["error"], "fresh_observation_missing")
        self.assertEqual(dispatched, ["wait.1m", "wait.1m"])

    def test_stale_primitive_fails_when_the_fresh_owner_changes_the_declaration(self) -> None:
        safety = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(8, 100, safety)
        changed = frame(11, 100, safety)
        start.update({"surface_id": "surface:8", "valid_actions": [
            {"id": "wait.1m", "stable_id": "", "label": "wait.1m", "enabled": True},
        ]})
        changed.update({"surface_id": "surface:11", "valid_actions": [
            {"id": "wait.5m", "stable_id": "", "label": "wait.5m", "enabled": True},
        ]})
        current = [start]

        def dispatch(issuing: dict[str, object], action_id: str, stable_id: str | None = None) -> dict[str, object]:
            current[0] = changed
            return {"native_receipt": {"accepted": False, "rejection_reason": "wrong_surface"}}

        channel = cockpit.CockpitRunChannel(lambda: current[0], dispatch, binding_id="binding-a",
                                            read_binding_id=lambda: "binding-a")
        service = cockpit.CockpitService(run_channel=channel)
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(), "recipe": ["wait.1m"],
        }})
        self.assertEqual(result["error"], "keep_watch_stale_action_declaration_changed")

    def test_guarded_recipe_matches_primitive_wait_transitions_and_terminal_state(self) -> None:
        clean = [
            frame(1, 100, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
            frame(2, 101, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
            frame(3, 102, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
        ]
        guarded, guarded_actions = self.service(clean)
        result = guarded.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 102, "bound": bound(), "recipe": ["world.wait"],
        }})
        self.assertTrue(result["ok"])
        self.assertEqual(result["result"]["stop_reason"], "target_reached")
        self.assertEqual(result["result"]["terminal_observation"]["game_minutes"], 102)
        self.assertEqual(guarded_actions, ["world.wait", "world.wait"])
        self.assertEqual(result["result"]["model_round_trips"], 1)
        self.assertEqual(result["result"]["tool_round_trips"], 2)

        primitive, primitive_actions = self.service(clean)
        observed = primitive.call({"action": "game.observe"})["result"]
        for _ in range(2):
            self.assertTrue(primitive.call({
                "action": "run.continue", "observation_id": observed["observation_id"],
                "expected_signal": "game_minutes", "bound": {
                    **bound(), "maximum": 1,
                },
            })["ok"])
            observed = primitive.call({
                "action": "game.act", "observation_id": observed["observation_id"],
                "action_id": "world.wait",
            })["observation"]
        self.assertEqual(primitive_actions, guarded_actions)
        self.assertEqual(observed["game_minutes"], result["result"]["terminal_observation"]["game_minutes"])

    def test_explicit_danger_modes_keep_cautious_default_and_receipt_permissive_choice(self) -> None:
        danger = frame(1, 100, {
            "classification": "monster_spotted", "monster": True,
            "danger": True, "damage": False,
        })
        clean = frame(2, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        cautious, cautious_actions = self.service([danger])
        stopped = cautious.call({"action": "game.wait", "wait": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"], "danger_handling": "handle_classified_non_dangerous",
        }})
        self.assertEqual(stopped["error"], "keep_watch_unsafe_condition")
        self.assertEqual(cautious_actions, [])

        permissive, permissive_actions = self.service([danger, clean])
        continued = permissive.call({"action": "game.wait", "wait": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"], "danger_handling": "ignore_danger_and_interruptions",
        }})
        self.assertTrue(continued["ok"])
        self.assertEqual(permissive_actions, ["world.wait"])
        self.assertEqual(continued["result"]["danger_handling"], "ignore_danger_and_interruptions")
        self.assertEqual(continued["result"]["handled_interruptions"][0]["decision"], "continue_wait")

    def _completed_guarded_watch(self) -> tuple[cockpit.CockpitService, str]:
        clean = [
            frame(1, 100, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
            frame(2, 101, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
        ]
        service, _ = self.service(clean)
        watched = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(), "recipe": ["world.wait"],
        }})
        self.assertTrue(watched["ok"], watched)
        self.assertEqual(watched["result"]["stop_reason"], "target_reached")
        return service, watched["result"]["terminal_observation"]["observation_id"]

    def test_guarded_receipt_cannot_promote_an_unwitnessed_target(self) -> None:
        service, observation = self._completed_guarded_watch()
        request = {
            "action": "run.finish", "observation_id": observation,
            "stop_reason": "target_predicate_proved", "unused_authority": "none",
            "r019_acceptance_matrix": {"role": "guarded"},
        }
        self.assertEqual(service.call(request), {
            "ok": False, "error": "target_predicate_proved_requires_validated_witness",
        })
        self.assertEqual(service.run_channel.status()["state"], "active")
        reported = service.call({**request, "outcome": {
            "summary": "The watch reached the requested minute.", "verdict": "positive",
        }})
        self.assertTrue(reported["ok"], reported)
        self.assertEqual(reported["result"]["stop_reason"], "outcome_reported")
        detail = reported["result"]["stop_detail"]
        self.assertFalse(detail["gameplay_outcome"]["proof_promotion_authority"])
        self.assertNotIn("target_receipt", detail)

    def test_finish_generates_bound_role_and_measured_cost_receipts(self) -> None:
        service, observation = self._completed_guarded_watch()
        finished = service.call({
            "action": "run.finish", "observation_id": observation,
            "stop_reason": "observation_complete", "unused_authority": "none",
            "r019_acceptance_matrix": {"role": "guarded"},
        })

        self.assertTrue(finished["ok"], finished)
        packet = finished["result"]["stop_detail"]["r019_acceptance_matrix"]
        self.assertEqual(packet["role_receipt"]["role"], "guarded")
        self.assertEqual(packet["role_receipt"]["run_id"], "keep-watch-proof")
        self.assertEqual(packet["round_trip_receipt"]["model"]["count"], 1)
        self.assertEqual(packet["round_trip_receipt"]["tool"]["count"], 1)

    def test_finish_rejects_a_role_contradicted_by_the_live_transcript(self) -> None:
        service, _ = self.service([frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })])
        observed = service.call({"action": "game.observe"})["result"]
        result = service.call({
            "action": "run.finish", "observation_id": observed["observation_id"],
            "stop_reason": "observation_complete", "unused_authority": "none",
            "r019_acceptance_matrix": {"role": "guarded"},
        })
        self.assertEqual(result, {"ok": False, "error": "r019_role_does_not_match_live_transcript"})

    def test_native_wait_completion_frame_ends_the_same_guarded_transaction(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity["state"] = "wait_activity"
        activity["valid_actions"] = []
        activity["action_inputs"] = {}
        complete = frame(3, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        complete["state"] = "wait_activity_complete"
        service, dispatched = self.service([start, activity, complete])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(), "recipe": ["world.wait"],
        }})

        self.assertTrue(result["ok"])
        self.assertEqual(result["result"]["stop_reason"], "target_reached")
        self.assertEqual(dispatched, ["world.wait"])

    def test_same_minute_world_after_wait_activity_keeps_one_completion_bridge(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity.update({"state": "wait_activity", "valid_actions": [], "action_inputs": {}})
        completion_world = frame(3, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        next_activity = frame(4, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        next_activity.update({"state": "wait_activity", "valid_actions": [], "action_inputs": {}})
        target = frame(5, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        target.update({"state": "wait_activity_complete", "valid_actions": [], "action_inputs": {}})
        service, dispatched = self.service([
            start, activity, completion_world, next_activity, target,
        ])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"],
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "world.wait"])

    def test_empty_completion_marker_awaits_its_following_world_frame(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity.update({"state": "wait_activity", "valid_actions": [], "action_inputs": {}})
        completion = frame(3, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        completion.update({"state": "wait_activity_complete", "valid_actions": [],
                           "action_inputs": {}})
        completion_world = frame(4, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        next_activity = frame(5, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        next_activity.update({"state": "wait_activity", "valid_actions": [], "action_inputs": {}})
        target = frame(6, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        target.update({"state": "wait_activity_complete", "valid_actions": [], "action_inputs": {}})
        service, dispatched = self.service([
            start, activity, completion, completion_world, next_activity, target,
        ])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"],
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "world.wait"])

    def test_guarded_recipe_from_pre_menu_selects_the_fresh_advertised_duration_action(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode["state"] = "wait_mode_choice"
        mode["valid_actions"] = ["wait.duration_menu", "alarm.duration_menu"]
        mode["action_inputs"] = {"wait.duration_menu": "w", "alarm.duration_menu": "a"}
        duration = frame(3, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        duration["state"] = "wait_duration_choice"
        duration["valid_actions"] = ["wait.1m"]
        duration["action_inputs"] = {"wait.1m": "1"}
        activity = frame(4, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity["state"] = "wait_activity"
        activity["valid_actions"] = []
        activity["action_inputs"] = {}
        complete = frame(5, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        complete["state"] = "wait_activity_complete"
        service, dispatched = self.service([start, mode, duration, activity, complete])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
        }})

        self.assertTrue(result["ok"])
        self.assertEqual(dispatched, ["world.wait", "wait.duration_menu", "wait.1m"])
        self.assertEqual(result["result"]["terminal_observation"]["game_minutes"], 101)

    def test_guarded_recipe_from_open_duration_chooser_selects_the_advertised_duration_action(self) -> None:
        duration = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        duration["state"] = "wait_duration_choice"
        duration["valid_actions"] = ["wait.1m"]
        duration["action_inputs"] = {"wait.1m": "1"}
        activity = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity["state"] = "wait_activity"
        activity["valid_actions"] = []
        activity["action_inputs"] = {}
        complete = frame(3, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        complete["state"] = "wait_activity_complete"
        service, dispatched = self.service([duration, activity, complete])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
        }})

        self.assertTrue(result["ok"])
        self.assertEqual(dispatched, ["wait.1m"])
        self.assertEqual(result["result"]["terminal_observation"]["game_minutes"], 101)

    def test_guarded_recipe_reobserves_a_retired_duration_owner_before_retrying(self) -> None:
        stale_duration = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        stale_duration.update({
            "schema_version": 1, "event": "surface_descriptor", "surface_id": "surface:1",
            "kind": "menu", "breadcrumbs": ["Wait"], "payload": {},
            "state": "wait_duration_choice", "valid_actions": [{
                "id": "wait.1m", "stable_id": "", "label": "wait.1m", "enabled": True,
            }],
        })
        fresh_duration = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        fresh_duration.update({
            "schema_version": 1, "event": "surface_descriptor", "surface_id": "surface:2",
            "kind": "menu", "breadcrumbs": ["Wait"], "payload": {},
            "state": "wait_duration_choice", "valid_actions": [{
                "id": "wait.1m", "stable_id": "", "label": "wait.1m", "enabled": True,
            }],
        })
        activity = frame(3, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity.update({
            "schema_version": 1, "event": "surface_descriptor", "surface_id": "surface:3",
            "kind": "menu", "breadcrumbs": ["Wait"], "payload": {},
            "state": "wait_activity", "valid_actions": [],
        })
        target = frame(4, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        target.update({
            "schema_version": 1, "event": "surface_descriptor", "surface_id": "surface:4",
            "kind": "world", "breadcrumbs": ["World"], "payload": {},
            "state": "wait_activity_complete", "valid_actions": [],
        })
        current = [stale_duration]
        dispatched: list[str] = []

        def dispatch(issuing: dict[str, object], action_id: str,
                     stable_id: str | None = None) -> dict[str, object]:
            dispatched.append(str(issuing["frame_id"]))
            if issuing["frame_id"] == stale_duration["frame_id"]:
                current[0] = fresh_duration
                return {"native_receipt": {"accepted": False, "rejection_reason": "wrong_surface"}}
            current[0] = activity
            return {"native_receipt": {"accepted": True, "frame_id": issuing["frame_id"],
                                        "action_id": action_id,
                                        "requested_frame_id": issuing["frame_id"],
                                        "requested_surface_id": issuing["surface_id"],
                                        "consuming_surface_id": issuing["surface_id"]}, "next_frame": activity,
                    "_next_frame": activity}

        def await_native_completion(activity_frame_id: str) -> None:
            self.assertEqual(activity_frame_id, activity["frame_id"])
            current[0] = target

        channel = cockpit.CockpitRunChannel(
            lambda: current[0], dispatch, binding_id="binding-a",
            read_binding_id=lambda: "binding-a", await_native_completion=await_native_completion,
            enforce_continuation_bounds=True,
        )
        result = cockpit.CockpitService(run_channel=channel).call({
            "action": "game.keep_watch", "keep_watch": {
                "enabled": True, "target_game_minutes": 101, "bound": bound(),
                "recipe": ["world.wait", "wait.1m"],
            },
        })
        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, [stale_duration["frame_id"], fresh_duration["frame_id"]])

    def test_completed_wait_bridges_only_to_the_next_declared_world_primitive(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode.update({"state": "wait_mode_choice", "valid_actions": ["wait.duration_menu"],
                     "action_inputs": {"wait.duration_menu": "w"}})
        duration = frame(3, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        duration.update({"state": "wait_duration_choice", "valid_actions": ["wait.1m"],
                         "action_inputs": {"wait.1m": "1"}})
        activity = frame(4, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity.update({"state": "wait_activity", "valid_actions": [], "action_inputs": {}})
        complete = frame(5, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        complete.update({"state": "wait_activity_complete", "valid_actions": [], "action_inputs": {}})
        completion_world = frame(6, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        next_mode = frame(7, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        next_mode.update({"state": "wait_mode_choice", "valid_actions": ["wait.duration_menu"],
                          "action_inputs": {"wait.duration_menu": "w"}})
        next_duration = frame(8, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        next_duration.update({"state": "wait_duration_choice", "valid_actions": ["wait.1m"],
                              "action_inputs": {"wait.1m": "1"}})
        next_activity = frame(9, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        next_activity.update({"state": "wait_activity", "valid_actions": [], "action_inputs": {}})
        target = frame(10, 102, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        target.update({"state": "wait_activity_complete", "valid_actions": [], "action_inputs": {}})
        service, dispatched = self.service([
            start, mode, duration, activity, complete, completion_world, next_mode, next_duration,
            next_activity, target,
        ])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 102, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, [
            "world.wait", "wait.duration_menu", "wait.1m",
            "world.wait", "wait.duration_menu", "wait.1m",
        ])

    def test_guarded_recipe_from_open_duration_chooser_rejects_absent_or_ambiguous_recipe_actions(self) -> None:
        for recipe, advertised, resolution in (
                (["world.wait"], ["wait.1m"], "absent"),
                (["world.wait", "wait.1m", "wait.5m"], ["wait.1m", "wait.5m"], "ambiguous"),
        ):
            with self.subTest(recipe=recipe, advertised=advertised):
                duration = frame(1, 100, {
                    "classification": "clear", "monster": False, "danger": False, "damage": False,
                })
                duration["state"] = "wait_duration_choice"
                duration["valid_actions"] = advertised
                duration["action_inputs"] = {action: action for action in advertised}
                service, dispatched = self.service([duration])

                result = service.call({"action": "game.keep_watch", "keep_watch": {
                    "enabled": True, "target_game_minutes": 101, "bound": bound(), "recipe": recipe,
                }})

                self.assertEqual(result["error"], "keep_watch_recipe_action_not_advertised")
                self.assertEqual(result["result"]["duration_action_resolution"], resolution)
                self.assertEqual(dispatched, [])

    def test_guarded_recipe_rejects_wrong_intermediate_advertisement_without_dispatch(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode["state"] = "wait_mode_choice"
        mode["valid_actions"] = ["alarm.duration_menu"]
        mode["action_inputs"] = {"alarm.duration_menu": "a"}
        service, dispatched = self.service([start, mode])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
        }})

        self.assertEqual(result["error"], "keep_watch_recipe_action_not_advertised")
        self.assertEqual(result["result"]["action_id"], "wait.duration_menu")
        self.assertEqual(dispatched, ["world.wait"])

    def test_guarded_recipe_rejects_open_duration_chooser_without_a_recipe_duration(self) -> None:
        duration = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        duration["state"] = "wait_duration_choice"
        duration["valid_actions"] = ["wait.1m"]
        duration["action_inputs"] = {"wait.1m": "1"}
        service, dispatched = self.service([duration])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"],
        }})

        self.assertEqual(result["error"], "keep_watch_recipe_action_not_advertised")
        self.assertEqual(result["result"]["duration_action_resolution"], "absent")
        self.assertEqual(dispatched, [])

    def test_guarded_recipe_reobserves_stale_intermediate_frame_before_dispatch(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode["state"] = "wait_mode_choice"
        mode["valid_actions"] = ["wait.duration_menu"]
        mode["action_inputs"] = {"wait.duration_menu": "w"}
        refreshed_mode = dict(mode)
        refreshed_mode["frame_id"] = "keep-watch-proof:refreshed-mode"
        target = frame(3, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        service, dispatched = self.service([start, mode, target])
        original_read = service.run_channel._read_native_frame
        reads = [0]

        def stale_after_first_dispatch() -> dict[str, object]:
            reads[0] += 1
            if 4 <= reads[0] <= 6:
                return refreshed_mode
            return original_read()

        service.run_channel._read_native_frame = stale_after_first_dispatch
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
        }})

        self.assertTrue(result["ok"])
        self.assertEqual(result["result"]["terminal_observation"]["game_minutes"], 101)
        self.assertEqual(dispatched, ["world.wait", "wait.duration_menu"])

    def test_both_off_switches_and_every_nonclear_safety_frame_fail_without_extra_input(self) -> None:
        unsafe = frame(1, 100, {
            "classification": "hostile_spotted", "monster": True, "danger": True, "damage": False,
        })
        service, dispatched = self.service([unsafe, unsafe])
        master_off = service.call({"action": "game.keep_watch", "keep_watch": {
            "master_enabled": False, "enabled": True, "target_game_minutes": 101,
            "bound": bound(), "recipe": ["world.wait"],
        }})
        self.assertEqual(master_off, {
            "ok": False, "error": "keep_watch_master_disabled_use_primitive_actions",
        })
        off = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": False, "target_game_minutes": 101, "bound": bound(), "recipe": ["world.wait"],
        }})
        self.assertEqual(off, {"ok": False, "error": "keep_watch_disabled_use_primitive_actions"})
        stopped = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(), "recipe": ["world.wait"],
        }})
        self.assertEqual(stopped["error"], "keep_watch_unsafe_condition")
        self.assertEqual(dispatched, [])

    def test_each_off_switch_produces_a_primitive_only_live_receipt(self) -> None:
        clean = [
            frame(1, 100, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
            frame(2, 101, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
        ]
        for switch, request in (
                ("master_enabled", {"master_enabled": False, "enabled": True}),
                ("enabled", {"enabled": False}),
        ):
            with self.subTest(switch=switch):
                service, dispatched = self.service(clean)
                disabled = service.call({"action": "game.keep_watch", "keep_watch": {
                    **request, "target_game_minutes": 101, "bound": bound(), "recipe": ["world.wait"],
                }})
                self.assertFalse(disabled["ok"])
                observed = service.call({"action": "game.observe"})["result"]
                self.assertTrue(service.call({
                    "action": "run.continue", "observation_id": observed["observation_id"],
                    "expected_signal": "game_minutes", "bound": {**bound(), "maximum": 1},
                })["ok"])
                acted = service.call({"action": "game.act", "observation_id": observed["observation_id"],
                                      "action_id": "world.wait"})
                finished = service.call({
                    "action": "run.finish", "observation_id": acted["observation"]["observation_id"],
                    "stop_reason": "observation_complete", "unused_authority": "none",
                    "r019_acceptance_matrix": {
                        "role": "off:" + switch,
                        "clean_start_identity": "fixture:clean:100",
                        "source_identity": "fixture:source",
                    },
                })
                self.assertTrue(finished["ok"], finished)
                receipt = finished["result"]["stop_detail"]["r019_acceptance_matrix"]["off_switch_receipt"]
                self.assertEqual(dispatched, ["world.wait"])
                self.assertEqual(receipt["native_dispatch_count"], 0)
                self.assertEqual(receipt["primitive_native_dispatch_count"], 1)
                self.assertEqual(receipt["native_receipt_actions"], ["world.wait"])

    def test_disabled_recipe_binding_drift_records_failure_without_dispatch(self) -> None:
        clean = [
            frame(1, 100, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
            frame(2, 101, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
            frame(3, 102, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
        ]
        binding = ["binding-a"]
        service, dispatched = self.service(clean)
        service.run_channel._read_binding_id = lambda: binding[0]
        def mutate() -> dict[str, object]:
            binding[0] = "binding-b"
            return {"schema": "caol-r019-supported-binding-drift-v1",
                    "effect": "disposable_control_only"}
        service.run_channel._mutate_binding_for_control = mutate
        disabled = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": False, "target_game_minutes": 102, "bound": bound(), "recipe": ["world.wait"],
        }})
        self.assertEqual(disabled["error"], "keep_watch_disabled_use_primitive_actions")
        observed = service.call({"action": "game.observe"})["result"]
        self.assertTrue(service.call({"action": "run.continue", "observation_id": observed["observation_id"],
                                      "expected_signal": "game_minutes", "bound": {**bound(), "maximum": 1}})["ok"])
        advanced = service.call({"action": "game.act", "observation_id": observed["observation_id"],
                                 "action_id": "world.wait"})["observation"]
        self.assertTrue(service.call({"action": "run.continue", "observation_id": advanced["observation_id"],
                                      "expected_signal": "game_minutes", "bound": {**bound(), "maximum": 1}})["ok"])
        stopped = service.call({"action": "run.controlled_binding_drift",
                                "observation_id": advanced["observation_id"], "action_id": "world.wait",
                                "r019_acceptance_matrix": {"role": "off:enabled",
                                    "clean_start_identity": "fixture:clean:100",
                                    "source_identity": "fixture:source"}})
        self.assertEqual(stopped["error"], "binding_drift")
        receipt = stopped["failure"]["detail"]["binding_drift_receipt"]
        self.assertEqual(receipt["before"]["identity"], "runtime_binding")
        self.assertNotEqual(receipt["before"]["hash"], receipt["after"]["hash"])
        self.assertEqual(receipt["attempted_action"], "world.wait")
        self.assertFalse(receipt["native_dispatch_after_drift"])
        self.assertEqual(receipt["guarded_handling_count"], 0)
        # A supported mutator must itself create the drift; this externally
        # changed binding is therefore a fail-closed counterexample.
        self.assertEqual(dispatched, ["world.wait"])

    def test_binding_drift_control_rejects_missing_unchanged_or_mismatched_control(self) -> None:
        for mutation, expected in (
                (None, "binding_drift"),
                (lambda: {}, "r019_binding_drift_control_mutation_unproved"),
                (lambda: {"schema": "caol-r019-supported-binding-drift-v1"}, "r019_binding_drift_control_mutation_unproved"),
        ):
            with self.subTest(expected=expected):
                service, _ = self.service([
                    frame(1, 100, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
                    frame(2, 101, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
                    frame(3, 102, {"classification": "clear", "monster": False, "danger": False, "damage": False}),
                ])
                observed = service.call({"action": "game.observe"})["result"]
                service.call({"action": "game.keep_watch", "keep_watch": {
                    "enabled": False, "target_game_minutes": 102, "bound": bound(), "recipe": ["world.wait"],
                }})
                self.assertTrue(service.call({"action": "run.continue", "observation_id": observed["observation_id"],
                                              "expected_signal": "game_minutes", "bound": {**bound(), "maximum": 1}})["ok"])
                advanced = service.call({"action": "game.act", "observation_id": observed["observation_id"],
                                         "action_id": "world.wait"})["observation"]
                self.assertTrue(service.call({"action": "run.continue", "observation_id": advanced["observation_id"],
                                              "expected_signal": "game_minutes", "bound": {**bound(), "maximum": 1}})["ok"])
                service.run_channel._mutate_binding_for_control = mutation
                result = service.call({"action": "run.controlled_binding_drift",
                                       "observation_id": advanced["observation_id"], "action_id": "world.wait",
                                       "r019_acceptance_matrix": {"role": "off:enabled",
                                           "clean_start_identity": "fixture:clean", "source_identity": "fixture:source"}})
                self.assertEqual(result["error"], expected)

    def test_declared_safe_prompt_is_the_only_interruption_the_recipe_acknowledges(self) -> None:
        prompt = frame(1, 100, {
            "classification": "safe_prompt", "monster": False, "danger": False, "damage": False,
            "action_id": "modal.acknowledge", "recovery": {"modal_id": "flavour:1"},
        })
        prompt["state"] = "semantic_ui"
        prompt["provenance"] = "native_semantic_ui_trace"
        prompt["observed_turn"] = None
        prompt["valid_actions"] = ["modal.acknowledge"]
        prompt["safe_recovery"] = {"modal_id": "flavour:1", "actions": ["modal.acknowledge"]}
        target = frame(2, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        service, dispatched = self.service([prompt, target])
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(), "recipe": ["world.wait"],
        }})
        self.assertTrue(result["ok"])
        self.assertEqual(dispatched, ["modal.acknowledge"])
        self.assertEqual(result["result"]["terminal_observation"]["game_minutes"], 101)

    def test_safe_prompt_without_progress_signal_is_recovered_before_progress_check(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode["state"] = "wait_mode_choice"
        mode["valid_actions"] = ["wait.duration_menu"]
        mode["action_inputs"] = {"wait.duration_menu": "w"}
        duration = frame(3, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        duration["state"] = "wait_duration_choice"
        duration["valid_actions"] = ["wait.1m"]
        duration["action_inputs"] = {"wait.1m": "1"}
        prompt = frame(4, 100, {
            "classification": "safe_prompt", "monster": False, "danger": False, "damage": False,
            "action_id": "modal.acknowledge", "recovery": {"modal_id": "flavour:1"},
        })
        prompt["state"] = "semantic_ui"
        prompt["provenance"] = "native_semantic_ui_trace"
        prompt["observed_turn"] = None
        prompt.pop("game_minutes")
        prompt["valid_actions"] = ["modal.acknowledge"]
        prompt["safe_recovery"] = {"modal_id": "flavour:1", "actions": ["modal.acknowledge"]}
        activity = frame(5, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity["state"] = "wait_activity"
        activity["valid_actions"] = []
        activity["action_inputs"] = {}
        target = frame(6, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        target["state"] = "wait_activity_complete"
        service, dispatched = self.service([start, mode, duration, prompt, activity, target])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
        }})

        self.assertTrue(result["ok"])
        self.assertEqual(dispatched, [
            "world.wait", "wait.duration_menu", "wait.1m", "modal.acknowledge",
        ])
        self.assertEqual(result["result"]["stop_reason"], "target_reached")

    def test_safe_popup_bridge_keeps_its_bound_continuation_for_one_eoc_activity_frame(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode.update({"state": "wait_mode_choice", "valid_actions": ["wait.duration_menu"],
                     "action_inputs": {"wait.duration_menu": "w"}})
        duration = frame(3, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        duration.update({"state": "wait_duration_choice", "valid_actions": ["wait.1m"],
                         "action_inputs": {"wait.1m": "1"}})
        prompt = frame(4, 100, {
            "classification": "safe_prompt", "monster": False, "danger": False, "damage": False,
            "action_id": "modal.acknowledge", "recovery": {"modal_id": "flavour:1"},
        })
        prompt["state"] = "semantic_ui"
        prompt["provenance"] = "native_semantic_ui_trace"
        prompt["observed_turn"] = None
        prompt.pop("game_minutes")
        prompt["valid_actions"] = ["modal.acknowledge"]
        prompt["safe_recovery"] = {
            "modal_id": "flavour:1", "actions": ["modal.acknowledge"],
            "activity_bridge": {"type": "eoc", "action_id": "activity.continue"},
        }
        activity = frame(5, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity.update({
            "state": "activity_distraction", "provenance": "native_activity_distraction_query",
            "producer": "activity_distraction_query",
            "activity_type": "eoc", "valid_actions": ["activity.continue"],
            "action_inputs": {"activity.continue": "N"},
        })
        returned = frame(6, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        returned.update({"state": "wait_activity", "valid_actions": [], "action_inputs": {}})
        target = frame(7, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        target["state"] = "wait_activity_complete"
        service, dispatched = self.service([start, mode, duration, prompt, activity, returned, target])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "wait.duration_menu", "wait.1m",
                                      "modal.acknowledge", "activity.continue"])
        self.assertEqual(result["result"]["stop_reason"], "target_reached")

    def test_clear_native_activity_uses_its_fresh_ignore_not_the_wait_recipe(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode.update({"state": "wait_mode_choice", "valid_actions": ["wait.duration_menu"],
                     "action_inputs": {"wait.duration_menu": "w"}})
        duration = frame(3, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        duration.update({"state": "wait_duration_choice", "valid_actions": ["wait.1m"],
                         "action_inputs": {"wait.1m": "1"}})
        distraction = frame(4, 100, {
            "classification": "damage_detected", "monster": False, "danger": False,
            "damage": True,
        })
        distraction.update({
            "state": "activity_distraction",
            "producer": "activity_distraction_query",
            "activity_type": "noise",
            "valid_actions": ["activity.ignore"],
            "action_inputs": {"activity.ignore": "I"},
        })
        resumed = frame(5, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        resumed.update({
            "state": "activity_resumed",
            "provenance": "native_activity_distraction_return",
            "valid_actions": [],
            "action_inputs": {},
        })
        target = frame(6, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        service, dispatched = self.service([start, mode, duration, distraction, resumed, target])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
            "danger_handling": "ignore_danger_and_interruptions",
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "wait.duration_menu", "wait.1m",
                                      "activity.ignore"])
        self.assertEqual(result["result"]["handled_interruptions"], [{
            "classification": "damage_detected",
            "decision": "continue_wait",
            "observation_id": "keep-watch-proof:4",
        }, {
            "classification": "clear",
            "decision": "ignore_clear_activity_distraction",
            "observation_id": "keep-watch-proof:4",
            "action_id": "activity.ignore",
        }])

    def test_semantic_activity_owner_uses_its_fresh_ignore_not_the_wait_recipe(self) -> None:
        safety = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, safety)
        activity = {
            "schema_version": 1, "event": "surface_descriptor", "run_id": "keep-watch-proof",
            "frame_id": "keep-watch-proof:2", "surface_id": "surface:2",
            "kind": "activity_distraction", "breadcrumbs": ["Activity distraction"],
            "payload": {"distraction_type": "noise"},
            "valid_actions": [
                {"id": "activity.stop", "stable_id": "", "label": "activity.stop", "enabled": True},
                {"id": "activity.continue", "stable_id": "", "label": "activity.continue", "enabled": True},
                {"id": "activity.manage", "stable_id": "", "label": "activity.manage", "enabled": True},
                {"id": "activity.ignore", "stable_id": "", "label": "activity.ignore", "enabled": True},
            ],
        }
        target = frame(3, 101, safety)
        target.update({
            "schema_version": 1, "event": "surface_descriptor", "surface_id": "surface:3",
            "kind": "world", "breadcrumbs": ["World"], "payload": {},
            "valid_actions": [{
                "id": "world.wait", "stable_id": "", "label": "world.wait", "enabled": True,
            }],
        })
        service, dispatched = self.service(
            [start, activity, target], omit_activity_successor=True,
        )

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"],
            "danger_handling": "ignore_danger_and_interruptions",
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "activity.ignore"])
        self.assertEqual(result["result"]["handled_interruptions"], [{
            "classification": "clear",
            "distraction_type": "noise",
            "decision": "ignore_clear_activity_distraction",
            "observation_id": "keep-watch-proof:2",
            "action_id": "activity.ignore",
        }])

    def test_clear_activity_same_minute_world_recovery_restarts_only_the_declared_wait(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        mode.update({"state": "wait_mode_choice", "valid_actions": ["wait.duration_menu"],
                     "action_inputs": {"wait.duration_menu": "w"}})
        duration = frame(3, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        duration.update({"state": "wait_duration_choice", "valid_actions": ["wait.1m"],
                         "action_inputs": {"wait.1m": "1"}})
        distraction = frame(4, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        distraction.update({
            "state": "activity_distraction",
            "provenance": "native_activity_distraction_query",
            "producer": "activity_distraction_query",
            "activity_type": "noise",
            "valid_actions": ["activity.ignore"],
            "action_inputs": {"activity.ignore": "I"},
        })
        recovered = frame(5, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        next_mode = frame(6, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        next_mode.update({"state": "wait_mode_choice", "valid_actions": ["wait.duration_menu"],
                          "action_inputs": {"wait.duration_menu": "w"}})
        next_duration = frame(7, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        next_duration.update({"state": "wait_duration_choice", "valid_actions": ["wait.1m"],
                              "action_inputs": {"wait.1m": "1"}})
        activity = frame(8, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        activity.update({"state": "wait_activity", "valid_actions": [], "action_inputs": {}})
        target = frame(9, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        target.update({"state": "wait_activity_complete", "valid_actions": [], "action_inputs": {}})
        service, dispatched = self.service([
            start, mode, duration, distraction, recovered, next_mode, next_duration, activity, target,
        ])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, [
            "world.wait", "wait.duration_menu", "wait.1m", "activity.ignore",
            "world.wait", "wait.duration_menu", "wait.1m",
        ])

    def test_accepted_wait_collects_activity_pause_surface_without_dispatching_pause(self) -> None:
        """The current input surface is not the operation's next recipe step."""
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        duration = frame(2, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        duration.update({"state": "wait_duration_choice", "valid_actions": ["wait.1m"],
                         "action_inputs": {"wait.1m": "1"}})
        activity = self.menu_frame(3, stable_id="", label="Pause activity")
        activity.update({"kind": "activity_wait", "breadcrumbs": ["Activity in progress"],
                         "valid_actions": [{"id": "activity.pause", "stable_id": "",
                                            "label": "Pause activity", "enabled": True}]})
        complete = frame(4, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        service, dispatched = self.service([start, duration, activity, complete])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "wait.1m"])
        self.assertNotIn("activity.pause", dispatched)
        operation = service.call({"action": "run.status"})["result"]["operation"]
        self.assertEqual(operation["state"], "completed")
        self.assertEqual(operation["requested_duration_game_minutes"], 1.0)
        self.assertEqual(operation["completed_progress_game_minutes"], 1.0)

    def test_ignore_collects_resumed_descriptor_without_another_worker_command(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, clear)
        duration = frame(2, 100, clear)
        duration.update({"state": "wait_duration_choice", "valid_actions": ["wait.1m"],
                         "action_inputs": {"wait.1m": "1"}})
        prompt = self.menu_frame(3)
        prompt.update({"kind": "prompt",
            "breadcrumbs": ["Activity distraction", "CANCEL_ACTIVITY_OR_IGNORE_QUERY"], "payload": {
            "title": "CANCEL_ACTIVITY_OR_IGNORE_QUERY",
            "text": "The zombie is dangerously close! Stop waiting?"},
            "valid_actions": [{"id": "prompt.choose", "stable_id": "prompt-option:4",
                               "label": "IGNORE", "enabled": True}]})
        resumed = self.menu_frame(4)
        resumed.update({"kind": "activity_resumed", "valid_actions": []})
        complete = frame(5, 101, clear)
        service, dispatched = self.service([start, duration, prompt, resumed, complete])
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "danger_handling": "ignore_danger_and_interruptions",
            "recipe": ["world.wait", "wait.1m"],
        }})
        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "wait.1m", "prompt.choose"])

    def test_stop_wait_immediate_semantic_prompt_is_not_failed_progress(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, clear)
        duration = self.menu_frame(2)
        duration["valid_actions"] = [{"id": "wait.1m", "stable_id": "",
                                      "label": "1 minute", "enabled": True}]
        prompt = self.menu_frame(3)
        prompt.update({"kind": "prompt", "game_minutes": 100, "observed_turn": 1,
            "breadcrumbs": ["Activity in progress", "YESNO"],
            "payload": {"text": "You were attacked! Stop waiting?", "title": "YESNO"},
            "valid_actions": [{"id": "prompt.choose", "stable_id": "prompt-option:1",
                               "label": "YES", "enabled": True}]})
        stopped = frame(4, 100, clear)
        stopped.update({"schema_version": 1, "event": "surface_descriptor",
                        "surface_id": "surface:4", "kind": "world", "breadcrumbs": ["World"],
                        "payload": {}, "valid_actions": []})
        service, dispatched = self.service([start, duration, prompt, stopped])
        result = service.call({"action": "game.raw_wait", "raw_wait": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait", "wait.1m"],
        }})
        self.assertEqual(result.get("error"), "native_wait_interrupted", result)
        self.assertEqual(result["result"]["partial_progress"], 0)
        terminal = result["result"]["terminal_observation"]
        accepted = service.call({"action": "game.act", "observation_id": terminal["observation_id"],
                                 "action_id": "prompt.choose", "stable_id": "prompt-option:1"})
        self.assertTrue(accepted["ok"], accepted)
        self.assertEqual(dispatched, ["world.wait", "wait.1m", "prompt.choose"])

    def test_duration_without_avatar_is_collected_without_repeating_wait(self) -> None:
        duration = self.menu_frame(1, stable_id="", label="wait.1m")
        duration["game_minutes"] = 100
        duration["valid_actions"] = [
            {"id": "wait.1m", "stable_id": "", "label": "1 minute", "enabled": True},
        ]
        activity = {
            "run_id": "keep-watch-proof", "frame_id": "keep-watch-proof:2",
            "state": "wait_activity", "game_minutes": 100,
            "valid_actions": [], "action_inputs": {},
            "provenance": "native_wait_duration_receipt",
        }
        complete = frame(3, 101, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        service, dispatched = self.service([duration, activity, complete])
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["wait.1m"],
        }})
        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["wait.1m"])
        self.assertEqual(result["result"]["terminal_game_minutes"], 101)

    def test_typed_ordinary_prompt_ignores_then_finishes_remaining_wait(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        for native_type in ("talked_to", "thirst", "weather_change"):
            with self.subTest(native_type=native_type):
                start = frame(1, 100, clear)
                prompt = distraction_surface(2, "prompt", native_type)
                prompt["keep_watch_safety"] = {
                    "classification": "hostile_proximity", "monster": True,
                    "danger": True, "damage": False,
                }
                resumed = frame(3, 100, clear)
                target = frame(4, 101, clear)
                for sequence, world in ((3, resumed), (4, target)):
                    world.update({"schema_version": 1, "event": "surface_descriptor",
                                  "surface_id": f"surface:{sequence}", "kind": "world",
                                  "breadcrumbs": ["World"], "payload": {},
                                  "valid_actions": [{"id": "world.wait", "stable_id": "",
                                                     "label": "Wait", "enabled": True}]})
                service, dispatched = self.service([start, prompt, resumed, target])
                result = service.call({"action": "game.keep_watch", "keep_watch": {
                    "enabled": True, "target_game_minutes": 101, "bound": bound(),
                    "recipe": ["world.wait"],
                }})

                self.assertTrue(result["ok"], result)
                self.assertEqual(result["result"]["stop_reason"], "target_reached")
                self.assertEqual(dispatched, ["world.wait", "prompt.choose", "world.wait"])
                self.assertEqual(result["result"]["handled_interruptions"][0]["distraction_type"],
                                 native_type)
                self.assertEqual(result["result"]["handled_interruptions"][0]["stable_id"],
                                 "prompt-option:2")

    def test_typed_activity_owner_ignores_noise_but_successor_prompt_uses_its_own_type(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, clear)
        noise = distraction_surface(2, "activity_distraction", "noise")
        danger = distraction_surface(3, "prompt", "hostile_spotted_near",
                                     text="Somebody said something!")
        service, dispatched = self.service([start, noise, danger])

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"],
        }})

        self.assertFalse(result["ok"], result)
        self.assertEqual(result["result"]["stop_reason"], "keep_watch_unsafe_condition")
        self.assertEqual(result["result"]["classification"], "hostile_proximity")
        self.assertEqual(result["result"]["distraction_type"], "hostile_spotted_near")
        self.assertEqual(dispatched, ["world.wait", "activity.ignore"])

    def test_safe_wait_stops_typed_native_danger_and_untyped_older_owners(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        for kind in ("prompt", "activity_distraction"):
            for native_type in ("hostile_spotted_near", "pain", "attacked", None,
                                "future_category"):
                with self.subTest(kind=kind, native_type=native_type):
                    start = frame(1, 100, clear)
                    distraction = distraction_surface(2, kind, native_type,
                                                       text="Somebody said something!")
                    service, dispatched = self.service([start, distraction])
                    result = service.call({"action": "game.keep_watch", "keep_watch": {
                        "enabled": True, "target_game_minutes": 101, "bound": bound(),
                        "recipe": ["world.wait"],
                    }})
                    self.assertFalse(result["ok"], result)
                    self.assertEqual(result["result"]["stop_reason"], "keep_watch_unsafe_condition")
                    self.assertEqual(dispatched, ["world.wait"])

    def test_new_prompt_does_not_inherit_prior_harmless_type_or_override_real_damage(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, clear)
        harmless = distraction_surface(2, "prompt", "talked_to")
        untyped_successor = distraction_surface(3, "prompt", None,
                                                 text="Somebody said something!")
        service, dispatched = self.service([start, harmless, untyped_successor])
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"],
        }})
        self.assertFalse(result["ok"], result)
        self.assertEqual(result["result"]["classification"], "unknown_activity_distraction")
        self.assertEqual(dispatched, ["world.wait", "prompt.choose"])

        for kind in ("prompt", "activity_distraction"):
            with self.subTest(kind=kind):
                start = frame(1, 100, clear)
                deceptive = distraction_surface(2, kind, "noise")
                deceptive["keep_watch_safety"] = {
                    "classification": "clear", "monster": False,
                    "danger": False, "damage": True,
                }
                service, dispatched = self.service([start, deceptive])
                result = service.call({"action": "game.keep_watch", "keep_watch": {
                    "enabled": True, "target_game_minutes": 101, "bound": bound(),
                    "recipe": ["world.wait"],
                }})
                self.assertFalse(result["ok"], result)
                self.assertEqual(result["result"]["classification"], "damage_detected")
                self.assertEqual(dispatched, ["world.wait"])

    def test_typed_legacy_thirst_and_weather_ignore_misleading_safety(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        for native_type in ("thirst", "weather_change"):
            with self.subTest(native_type=native_type):
                start = frame(1, 100, clear)
                distraction = frame(2, 100, {
                    "classification": "hostile_proximity", "monster": True,
                    "danger": True, "damage": False,
                })
                distraction.update({
                    "state": "activity_distraction", "producer": "activity_distraction_query",
                    "activity_type": native_type, "valid_actions": ["activity.ignore"],
                    "action_inputs": {"activity.ignore": "I"},
                })
                resumed = frame(3, 100, clear)
                target = frame(4, 101, clear)
                service, dispatched = self.service([start, distraction, resumed, target])
                result = service.call({"action": "game.keep_watch", "keep_watch": {
                    "enabled": True, "target_game_minutes": 101, "bound": bound(),
                    "recipe": ["world.wait"],
                }})
                self.assertTrue(result["ok"], result)
                self.assertEqual(result["result"]["stop_reason"], "target_reached")
                self.assertEqual(dispatched, ["world.wait", "activity.ignore", "world.wait"])

    def test_legacy_chatter_with_visible_hostile_stops_at_native_near_successor(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, clear)
        chatter = frame(2, 100, {
            "classification": "monster_spotted", "monster": True, "danger": True, "damage": False,
        })
        chatter.update({
            "state": "activity_distraction", "producer": "activity_distraction_query",
            "activity_type": "talked_to", "valid_actions": ["activity.ignore"],
            "action_inputs": {"activity.ignore": "I"},
        })
        chatter["observation"]["visible_entities"] = [{
            "identity": {"kind": "monster", "id": "near-hostile"},
            "kind": "monster", "name": "hostile", "attitude": "hostile", "dx": 2, "dy": 0,
        }]
        native_near = distraction_surface(3, "prompt", "hostile_spotted_near")
        service, dispatched = self.service([start, chatter, native_near])
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"],
        }})
        self.assertFalse(result["ok"], result)
        self.assertEqual(result["result"]["stop_reason"], "keep_watch_unsafe_condition")
        self.assertEqual(result["result"]["classification"], "hostile_proximity")
        self.assertEqual(result["result"]["distraction_type"], "hostile_spotted_near")
        self.assertEqual(result["result"]["last_observed_game_minutes"], 100)
        self.assertEqual(dispatched, ["world.wait", "activity.ignore"])

    def test_legacy_chatter_with_same_frame_hp_loss_stops_without_ignore(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, clear)
        chatter = frame(2, 100, {
            "classification": "monster_spotted", "monster": True, "danger": True, "damage": True,
        })
        chatter.update({
            "state": "activity_distraction", "producer": "activity_distraction_query",
            "activity_type": "talked_to", "valid_actions": ["activity.ignore"],
            "action_inputs": {"activity.ignore": "I"},
        })
        service, dispatched = self.service([start, chatter])
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"],
        }})
        self.assertFalse(result["ok"], result)
        self.assertEqual(result["result"]["stop_reason"], "keep_watch_unsafe_condition")
        self.assertEqual(result["result"]["classification"], "damage_detected")
        self.assertEqual(dispatched, ["world.wait"])

    def test_explicit_ignore_mode_keeps_advertised_choice_for_untyped_old_prompt(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, clear)
        prompt = distraction_surface(2, "prompt", None)
        target = frame(3, 101, clear)
        target.update({"schema_version": 1, "event": "surface_descriptor",
                       "surface_id": "surface:3", "kind": "world", "breadcrumbs": ["World"],
                       "payload": {}, "valid_actions": []})
        service, dispatched = self.service([start, prompt, target])
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"],
            "danger_handling": "ignore_danger_and_interruptions",
        }})
        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "prompt.choose"])

    def test_untyped_legacy_activity_query_does_not_auto_ignore(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        start = frame(1, 100, clear)
        older = frame(2, 100, clear)
        older.update({"state": "activity_distraction", "producer": "activity_distraction_query",
                      "provenance": "native_activity_distraction_query",
                      "valid_actions": ["activity.ignore"],
                      "action_inputs": {"activity.ignore": "I"}})
        service, dispatched = self.service([start, older])
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["world.wait"],
        }})
        self.assertFalse(result["ok"], result)
        self.assertEqual(result["result"]["classification"], "unknown_activity_distraction")
        self.assertEqual(dispatched, ["world.wait"])

    def test_typed_routine_activity_allowlist_and_explicit_stop_mode(self) -> None:
        clear = {"classification": "clear", "monster": False, "danger": False, "damage": False}
        for native_type in ("noise", "talked_to", "hostile_spotted_far", "asthma",
                            "motion_alarm", "weather_change", "portal_storm_popup",
                            "eoc", "dangerous_field", "hunger", "thirst", "temperature",
                            "mutation", "oxygen", "withdrawal", "craft_step_complete"):
            with self.subTest(native_type=native_type):
                start = frame(1, 100, clear)
                owner = distraction_surface(2, "activity_distraction", native_type)
                target = frame(3, 101, clear)
                target.update({"schema_version": 1, "event": "surface_descriptor",
                               "surface_id": "surface:3", "kind": "world",
                               "breadcrumbs": ["World"], "payload": {},
                               "valid_actions": [{"id": "world.wait", "stable_id": "",
                                                  "label": "Wait", "enabled": True}]})
                service, dispatched = self.service([start, owner, target])
                result = service.call({"action": "game.keep_watch", "keep_watch": {
                    "enabled": True, "target_game_minutes": 101, "bound": bound(),
                    "recipe": ["world.wait"],
                }})
                self.assertTrue(result["ok"], result)
                self.assertEqual(dispatched, ["world.wait", "activity.ignore"])
        start = self.menu_frame(1)
        start["game_minutes"] = 100
        start["valid_actions"] = [{"id": "wait.1m", "stable_id": "",
                                   "label": "1 minute", "enabled": True}]
        owner = distraction_surface(2, "activity_distraction", "talked_to")
        owner["game_minutes"] = 100
        service, dispatched = self.service([start, owner])
        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 101, "bound": bound(),
            "recipe": ["wait.1m"], "danger_handling": "stop_on_interruption",
        }})
        self.assertEqual(result["error"], "native_wait_interrupted")
        self.assertEqual(dispatched, ["wait.1m"])

    def test_duration_owner_prefers_longest_declared_advertisement_inside_boundary(self) -> None:
        start = frame(1, 100, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        start.update({"schema_version": 1, "event": "surface_descriptor", "surface_id": "surface:1",
                      "kind": "world", "breadcrumbs": ["World"], "payload": {},
                      "valid_actions": [{"id": "world.wait", "stable_id": "world-wait",
                                         "label": "Wait", "enabled": True}]})
        mode = self.menu_frame(2, stable_id="wait-mode:wait-a-while", label="Wait a while")
        duration = self.menu_frame(3, stable_id="", label="wait.1m")
        duration["valid_actions"] = [
            {"id": "wait.1m", "stable_id": "", "label": "wait.1m", "enabled": True},
            {"id": "wait.30m", "stable_id": "", "label": "wait.30m", "enabled": True},
        ]
        activity = self.menu_frame(4, stable_id="", label="Pause activity")
        activity.update({"kind": "activity_wait", "breadcrumbs": ["Activity in progress"],
                         "valid_actions": [{"id": "activity.pause", "stable_id": "",
                                            "label": "Pause activity", "enabled": True}]})
        complete = frame(5, 130, {
            "classification": "clear", "monster": False, "danger": False, "damage": False,
        })
        service, dispatched = self.service([start, mode, duration, activity, complete])
        long_bound = {**bound(), "maximum": 30}

        result = service.call({"action": "game.keep_watch", "keep_watch": {
            "enabled": True, "target_game_minutes": 130, "bound": long_bound,
            "recipe": ["world.wait", "wait.1m", "wait.30m"],
        }})

        self.assertTrue(result["ok"], result)
        self.assertEqual(dispatched, ["world.wait", "menu.choose", "wait.30m"])
        operation = service.call({"action": "run.status"})["result"]["operation"]
        self.assertEqual(operation["requested_duration_game_minutes"], 30.0)
        self.assertEqual(operation["completed_progress_game_minutes"], 30.0)

    def test_player_api_reports_accepted_native_receipt_without_successor(self) -> None:
        issuing = self.menu_frame(1, stable_id="wait-choice", label="Wait")

        def dispatch(_issuing: dict[str, object], action_id: str,
                     _stable_id: str | None = None) -> dict[str, object]:
            return {
                "accepted": False, "reason": "native_surface_successor_timeout",
                "native_receipt": {
                    "run_id": "keep-watch-proof", "requested_run_id": "keep-watch-proof",
                    "requested_surface_id": issuing["surface_id"],
                    "requested_frame_id": issuing["frame_id"],
                    "consuming_surface_id": issuing["surface_id"],
                    "consuming_frame_id": issuing["frame_id"],
                    "frame_id": issuing["frame_id"], "action_id": action_id, "accepted": True,
                },
                "next_frame": None,
            }

        channel = cockpit.CockpitRunChannel(
            lambda: issuing, dispatch, binding_id="binding-a", read_binding_id=lambda: "binding-a",
        )
        service = cockpit.CockpitService(run_channel=channel)
        observed = service.call({"action": "game.observe"})["result"]
        result = service.call({
            "action": "game.act", "observation_id": observed["observation_id"],
            "action_id": "menu.choose", "stable_id": "wait-choice",
        })

        self.assertFalse(result["ok"])
        self.assertEqual(result["error"], "native_surface_successor_timeout")
        self.assertTrue(result["failure"]["detail"]["native_receipt"]["accepted"])
        self.assertEqual(result["failure"]["unused_authority"], "revoked")

    def test_player_api_accepts_unchanged_overmap_owner_after_destination_choice(self) -> None:
        issuing = self.menu_frame(1, stable_id="overmap.choose_destination", label="Choose destination")
        issuing.update({
            "state": "overmap", "surface_id": "surface-overmap",
            "valid_actions": [{
                "id": "overmap.choose_destination", "stable_id": "overmap.choose_destination",
                "label": "Choose destination", "enabled": True,
            }],
        })

        def dispatch(_issuing: dict[str, object], action_id: str,
                     _stable_id: str | None = None) -> dict[str, object]:
            return {
                "accepted": True, "reason": "native_surface_transition_accepted",
                "native_receipt": {
                    "run_id": "keep-watch-proof", "requested_run_id": "keep-watch-proof",
                    "requested_surface_id": issuing["surface_id"],
                    "requested_frame_id": issuing["frame_id"],
                    "consuming_surface_id": issuing["surface_id"],
                    "consuming_frame_id": issuing["frame_id"], "frame_id": issuing["frame_id"],
                    "action_id": action_id, "accepted": True,
                },
                "next_frame": dict(issuing),
            }

        channel = cockpit.CockpitRunChannel(
            lambda: issuing, dispatch, binding_id="binding-a", read_binding_id=lambda: "binding-a",
        )
        service = cockpit.CockpitService(run_channel=channel)
        observed = service.call({"action": "game.observe"})["result"]
        result = service.call({
            "action": "game.act", "observation_id": observed["observation_id"],
            "action_id": "overmap.choose_destination",
        })

        self.assertTrue(result["ok"], result)

    def test_player_api_accepts_exact_auto_move_cancel_yes_without_successor(self) -> None:
        issuing = self.menu_frame(1, stable_id="prompt-option:15", label="YES")
        issuing.update({
            "state": "prompt", "kind": "prompt", "surface_id": "surface-prompt",
            "payload": {"text": "tough zombie spotted! Cancel auto move?"},
            "valid_actions": [
                {"id": "prompt.choose", "stable_id": "prompt-option:15",
                 "label": "YES", "enabled": True},
                {"id": "prompt.choose", "stable_id": "prompt-option:16",
                 "label": "NO", "enabled": True},
            ],
        })

        def dispatch(_issuing: dict[str, object], action_id: str,
                     _stable_id: str | None = None) -> dict[str, object]:
            return {
                "accepted": True, "reason": "native_surface_transition_accepted",
                "native_receipt": {
                    "run_id": "keep-watch-proof", "requested_run_id": "keep-watch-proof",
                    "requested_surface_id": issuing["surface_id"],
                    "requested_frame_id": issuing["frame_id"],
                    "consuming_surface_id": issuing["surface_id"],
                    "consuming_frame_id": issuing["frame_id"], "frame_id": issuing["frame_id"],
                    "action_id": action_id, "accepted": True,
                },
                "next_frame": dict(issuing),
            }

        channel = cockpit.CockpitRunChannel(
            lambda: issuing, dispatch, binding_id="binding-a", read_binding_id=lambda: "binding-a",
        )
        service = cockpit.CockpitService(run_channel=channel)
        observed = service.call({"action": "game.observe"})["result"]
        result = service.call({
            "action": "game.act", "observation_id": observed["observation_id"],
            "action_id": "prompt.choose", "stable_id": "prompt-option:15",
        })

        self.assertTrue(result["ok"], result)


if __name__ == "__main__":
    unittest.main()
