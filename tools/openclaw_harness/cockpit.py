"""Small, stable public façade over the scenario registry.

The cockpit deliberately returns presentation data only.  Registry authority,
tokens, and launch mechanics remain owned by ``scenario_registry_store`` and
the typed registry CLI.
"""
from __future__ import annotations

from contextlib import closing
from cockpit_archive import ArchiveMap, ArchiveSequence

import json
import secrets
import sqlite3
from pathlib import Path
from typing import Any, Callable, Dict, Mapping, Optional, Sequence

import startup_harness
from semantic_state import valid_surface_breadcrumbs

from scenario_registry_store import (
    ScenarioRegistryStoreError,
    create_source_bound_scenario,
    execute_registry_query,
    open_registry,
    parse_registry_query_request,
    prepare_selected_scenario,
    registry_status,
    validate_source_bound_scenario,
    capability_contracts,
    capability_gaps,
    cockpit_run_authority_status,
    cockpit_run_status,
    finish_cockpit_run_authority,
    open_cockpit_run,
    record_cockpit_run_receipt,
    report_capability_gap,
)
from playtest_witness import (
    WitnessError,
    build_evidence_journal,
    citation_value,
    normalize_witness_charter,
    validate_witness_bundle,
    validate_witness_statement,
)

_FORBIDDEN = {"token", "tokens", "token_id", "query_sha256", "offset", "offsets", "candidate_offsets", "pid", "pids", "ocr", "logs", "raw_logs", "physical_key", "physical_keys", "source_path", "draft_path", "manual", "full_manual", "executable", "executables", "executable_path", "manifest_sha256", "hash", "hashes", "sha256", "path", "paths", "key", "subprocess"}
_ALLOWED = {"action", "frontier", "capability", "scenario", "requirements", "preferences", "id", "name", "detail", "declaration", "world", "required_typeid", "candidate_offsets", "player_save", "handle", "observation_id", "action_id", "stable_id", "parameters", "recovery", "run_id", "scenario_id", "selection_id", "binding_id", "blocked_intent", "missing_kind", "evidence", "reusable_outcome", "affected_scenarios", "expected_signal", "bound", "stop_reason", "unused_authority", "wait", "keep_watch", "raw_wait", "move_relative", "raw_move_relative", "guarded_move_relative", "player_fire_setup", "r019_acceptance_matrix", "witness", "witness_statement", "outcome", "target_delta_game_minutes", "abort", "family", "view", "search"}

_DANGER_HANDLING_MODES = {
    "stop_on_interruption",
    "handle_classified_non_dangerous",
    "ignore_danger_and_interruptions",
}

_BOUND_BASES = {
    "game_mechanic", "scheduler_boundary", "path_progress", "measured_rate",
}

_KEEP_WATCH_SAFE_CLASSIFICATIONS = {"safe_flavour", "safe_prompt"}


def _abort_cleanup_retryable(cleanup: Mapping[str, Any]) -> bool:
    """Only a new explicit request can retry a known pre-termination refusal."""
    status = cleanup.get("status")
    return status in {
        "retained_explicit_abort_refused", "retained_process_identity_unavailable",
        "retained_process_executable_changed", "permission_denied",
        "invalid_pid", "skipped_non_cataclysm_process",
    } or (status == "retained_process_identity_changed" and not cleanup.get("signal"))


def _abort_cleanup_initiated(cleanup: Mapping[str, Any]) -> bool:
    return bool(cleanup.get("signal")) or cleanup.get("status") in {
        "terminated", "terminated_during_kill_escalation", "killed",
        "explicit_abort_terminated", "explicit_abort_exit_unobserved_process_retained",
    }

# Native distraction_type names from enums.h/activity_type.cpp. Unknown future
# types remain untrusted; only the three native stop types and actual damage
# interrupt a typed activity distraction in safe wait mode.
_RECOGNIZED_ACTIVITY_DISTRACTIONS = {
    "noise", "pain", "attacked", "hostile_spotted_far", "hostile_spotted_near",
    "talked_to", "asthma", "motion_alarm",
    "weather_change", "portal_storm_popup", "dangerous_field", "hunger",
    "thirst", "temperature", "mutation", "oxygen", "withdrawal", "eoc",
    "craft_step_complete",
}


class CockpitRunChannel:
    """Read avatar-visible facts from the current native semantic frame only."""

    def __init__(
        self, read_native_frame: Callable[[], Mapping[str, Any]],
        dispatch_advertised_action: Optional[Callable[[Mapping[str, Any], str, Optional[str]], Mapping[str, Any]]] = None,
        *, archive=None, read_evidence: Optional[Callable[[], Mapping[str, Any]]] = None,
        read_process_state: Optional[Callable[[], Mapping[str, Any]]] = None,
        binding_id: str = "",
        read_binding_id: Optional[Callable[[], str]] = None,
        mutate_binding_for_control: Optional[Callable[[], Mapping[str, Any]]] = None,
        finalize_session: Optional[Callable[[Mapping[str, Any]], Mapping[str, Any]]] = None,
        await_native_completion: Optional[Callable[[str], None]] = None,
        enforce_continuation_bounds: bool = False,
        proof_step_label: str = "",
        proof_step_index: Optional[int] = None,
        r019_timed_entry: Optional[Mapping[str, Any]] = None,
        diagnostic_terminal: Optional[Mapping[str, Any]] = None,
        witness_charter: Optional[Mapping[str, Any]] = None,
        witness_identity: Optional[Mapping[str, Any]] = None,
        witness_evidence_ceiling: str = "focused",
        causal_boundary_precondition: Optional[Callable[[], Mapping[str, Any]]] = None,
        dispatch_player_fire_setup: Optional[Callable[[Mapping[str, Any]], Mapping[str, Any]]] = None,
        cancel_request: Optional[Callable[[], Mapping[str, Any]]] = None,
        abort_owned_process: Optional[Callable[[str], Mapping[str, Any]]] = None,
    ) -> None:
        self._read_native_frame = read_native_frame
        self._dispatch_advertised_action = dispatch_advertised_action
        self._run_id = ""
        self.archive = archive
        self._handles = ArchiveMap(archive, "handles") if archive is not None else {}
        self._observations = ArchiveMap(archive, "observations") if archive is not None else {}
        if archive is not None:
            # A fresh controller may read old evidence, never inherit its input grants.
            self._handles.clear()
            self._observations.clear()
        self._next_handle = 0
        self._read_evidence = read_evidence
        self._read_process_state = read_process_state
        self._process_exit_observation: Optional[Dict[str, Any]] = None
        # A process exit belongs to this controller's authority generation.
        self._process_exit_controller_nonce = secrets.token_hex(16)
        self._binding_id = str(binding_id)
        self._read_binding_id = read_binding_id
        self._mutate_binding_for_control = mutate_binding_for_control
        self._finalize_session = finalize_session
        self._abort_owned_process = abort_owned_process
        self._abort_result: Optional[Dict[str, Any]] = None
        self._await_native_completion = await_native_completion
        self._enforce_continuation_bounds = enforce_continuation_bounds
        self._proof_step_label = str(proof_step_label).strip()
        self._proof_step_index = proof_step_index
        self._r019_timed_entry = dict(r019_timed_entry or {})
        self._r019_timed_entry_receipt: Optional[Dict[str, Any]] = None
        self._diagnostic_terminal = dict(diagnostic_terminal or {})
        self._state = "active"
        self._continuation: Optional[Dict[str, Any]] = None
        self._safe_activity_bridge: Optional[Dict[str, Any]] = None
        self._last_public_state: Optional[Dict[str, Any]] = None
        self._transcript = archive.sequence() if archive is not None else []
        self._final_report: Optional[Dict[str, Any]] = None
        self._last_failure: Optional[Dict[str, Any]] = None
        self._witness_charter = normalize_witness_charter(witness_charter) \
            if isinstance(witness_charter, Mapping) else None
        self._witness_identity = dict(witness_identity or {})
        self._witness_evidence_ceiling = str(witness_evidence_ceiling)
        self._sealed_journal: Optional[Dict[str, Any]] = None
        self._sealed_witness_terminal: Optional[Dict[str, Any]] = None
        self._causal_boundary_precondition = causal_boundary_precondition
        self._dispatch_player_fire_setup = dispatch_player_fire_setup
        self._cancel_request = cancel_request
        self._relative_recipe_active = False
        self._last_game_minutes: Optional[float] = None
        # An accepted native activity outlives the surface that accepted it.
        # Keep this separately from ``_continuation``: the latter grants the
        # next input transaction, whereas an operation tells collection what
        # has already reached native code.  In particular, a Pause control is
        # an optional control on a running activity, never the next recipe
        # action merely because it is presently advertised.
        self._active_operation: Optional[Dict[str, Any]] = None

    @staticmethod
    def _stopped_wait_operation( operation, prompt, request, receipt, successor):
        """Native stop semantics require the whole consumed owner/receipt chain.

        Stable IDs are generated per owner. YES means stop only in the native
        CANCEL_ACTIVITY_OR_IGNORE_QUERY producer, not an arbitrary yes/no menu.
        """
        duration, start, now = (operation.get("requested_duration_game_minutes"),
                                operation.get("start_game_minutes"), successor.get("game_minutes"))
        if not all(isinstance(v, (int, float)) and not isinstance(v, bool) for v in (duration, start, now)):
            return None  # A non-scalar operation does not inherit a scalar-wait stop.
        elapsed = now - start
        if not 0 <= elapsed < duration:
            return None  # A later unrelated stop cannot cancel an already elapsed wait.
        options = [a for a in prompt.get("valid_actions", [])
                   if a.get("id") == request.get("action_id")
                   and a.get("stable_id") == request.get("stable_id")]
        payload = prompt.get("payload", {})
        run, process = operation["run_id"], prompt.get("process_instance")
        accepted = operation.get("accepted_receipt", {})
        accepted_sequence = accepted.get("sequence")
        if "sequence" not in accepted:
            # Legacy duration code emits an acceptance at its internal turn
            # frame, without the semantic manager's event clock. Its adapter
            # proves acceptance for the exact issuing descriptor. Order from
            # that native owner only when the clock field is absent. Supplied
            # malformed clocks fail the common clock check below. Never use
            # an unrelated log's row number.
            owner = operation.get("accepted_owner", {})
            native_frame = str(accepted.get("legacy_native_frame_id", "")).rsplit(":", 2)
            if (accepted.get("provenance") != "native_wait_duration_legacy_receipt"
                    or accepted.get("accepted") is not True
                    or owner.get("provenance") != "native_surface_descriptor"
                    or not isinstance(owner.get("frame_id"), str) or not owner["frame_id"]
                    or not isinstance(owner.get("surface_id"), str) or not owner["surface_id"]
                    or not isinstance(owner.get("game_turn"), int) or isinstance(owner["game_turn"], bool)
                    or accepted.get("action_id") != operation.get("request_identity", {}).get("action_id")
                    or owner.get("run_id") != run or owner.get("process_instance") != process
                    or accepted.get("requested_run_id") != run or accepted.get("run_id") != run
                    or accepted.get("requested_frame_id") != owner.get("frame_id")
                    or accepted.get("consuming_frame_id") != owner.get("frame_id")
                    or accepted.get("requested_surface_id") != owner.get("surface_id")
                    or accepted.get("consuming_surface_id") != owner.get("surface_id")
                    or len(native_frame) != 3 or native_frame[0] != run
                    or native_frame[1] != str(owner.get("game_turn"))
                    or not native_frame[2].isdecimal()
                    or accepted.get("descriptor_game_turn") != owner.get("game_turn")):
                raise ValueError("wait_stop_owner_or_receipt_unproved")
            accepted_sequence = owner.get("sequence")
        clocks = (accepted_sequence, prompt.get("sequence"),
                  successor.get("sequence"), receipt.get("sequence"))
        if (not all(isinstance(v, int) and not isinstance(v, bool) and v >= 0 for v in clocks)
                or accepted.get("process_instance", process) != process):
            raise ValueError("wait_stop_owner_or_receipt_unproved")
        if (request.get("action") != "game.act" or request.get("action_id") != "prompt.choose"
                or prompt.get("kind") != "prompt" or payload.get("title") != "CANCEL_ACTIVITY_OR_IGNORE_QUERY"
                or len(options) != 1 or options[0].get("enabled") is not True or options[0].get("label") != "YES"
                or prompt.get("run_id") != run or successor.get("run_id") != run
                or not process or receipt.get("process_instance") != process or successor.get("process_instance") != process
                or request.get("observation_id") != prompt.get("frame_id")
                or receipt.get("accepted") is not True or receipt.get("action_id") != request["action_id"]
                or receipt.get("requested_run_id") != run or receipt.get("run_id") != run
                or receipt.get("requested_surface_id") != prompt.get("surface_id")
                or receipt.get("consuming_surface_id") != prompt.get("surface_id")
                or receipt.get("requested_frame_id") != prompt.get("frame_id")
                or receipt.get("consuming_frame_id") != prompt.get("frame_id")
                or receipt.get("resulting_frame_id") != successor.get("frame_id")
                or successor.get("kind") != "world"
                or prompt.get("sequence", -1) <= accepted_sequence
                or successor.get("sequence", -1) <= prompt.get("sequence", -1)
                or receipt.get("sequence", -1) <= prompt.get("sequence", -1)
                or successor.get("game_minutes") != receipt.get("game_minutes")
                or successor.get("game_turn") != receipt.get("game_turn")):
            raise ValueError("wait_stop_owner_or_receipt_unproved")
        result = dict(operation)
        result.update(state="cancelled", blocker=None, completed_progress_game_minutes=elapsed,
                      termination={"reason": "native_activity_stopped", "receipt": dict(receipt),
                                   "prompt_frame_id": prompt["frame_id"], "stable_id": request["stable_id"],
                                   "world_frame_id": successor["frame_id"], "world_sequence": successor["sequence"],
                                   "game_minutes": successor["game_minutes"], "duration_fulfilled": False})
        return result


    @staticmethod
    def _duration_from_action(action_id: str) -> Optional[float]:
        """Decode only the public native wait-duration action vocabulary."""
        return {
            "wait.20s": 1.0 / 3.0,
            "wait.1m": 1.0,
            "wait.5m": 5.0,
            "wait.30m": 30.0,
            "wait.1h": 60.0,
            "wait.2h": 120.0,
            "wait.3h": 180.0,
            "wait.6h": 360.0,
            "wait.day": 1440.0,
        }.get(action_id)

    def _operation_projection(self, observed: Optional[Mapping[str, Any]] = None) -> Optional[Dict[str, Any]]:
        """Project receipt-bound operation state without treating controls as intent."""
        operation = self._active_operation
        if not isinstance(operation, Mapping):
            return None
        result = dict(operation)
        if isinstance(observed, Mapping):
            current = self._signal_value(observed, "game_minutes")
            if current is not None and result.get("state") != "cancelled":
                result["completed_progress_game_minutes"] = max(
                    0.0, current - float(result.get("start_game_minutes", current)),
                )
                duration = result.get("requested_duration_game_minutes")
                if isinstance(duration, (int, float)) and current >= float(result.get("start_game_minutes", current)) + float(duration):
                    result["state"] = "completed"
            surface = observed.get("surface")
            if isinstance(surface, Mapping):
                result["current_input_owner"] = str(surface.get("kind", "")) or None
                result["current_input_actions"] = list(observed.get("advertised_actions", []))
        return result

    def _accept_wait_operation(self, *, observed: Mapping[str, Any], action_id: str,
                               native_receipt: Mapping[str, Any], next_frame: Mapping[str, Any],
                               issuing_frame: Mapping[str, Any]) -> None:
        """Record one native acceptance; a later collection must never replay it."""
        duration = self._duration_from_action(action_id)
        legacy_activity = str(next_frame.get("state", "")) == "wait_activity" or \
            str(next_frame.get("kind", "")) == "activity_wait"
        # Opening the native wait chooser is itself an accepted operation.
        # It has no scalar duration until the fresh duration owner is chosen,
        # but it must remain receipt-bound across those owner changes instead
        # of being failed as a same-minute no-progress action.
        wait_menu = action_id == "world.wait" and (
            str(next_frame.get("state", "")) in {"wait_mode_choice", "wait_duration_choice"} or
            str(next_frame.get("kind", "")) == "menu"
        )
        if duration is None and not (action_id == "world.wait" and (legacy_activity or wait_menu)):
            return
        start = self._signal_value(observed, "game_minutes")
        if start is None:
            start = self._last_game_minutes
        if start is None:
            return
        continuation = self._continuation or {}
        target = continuation.get("start")
        maximum = continuation.get("maximum")
        request_id = str(native_receipt.get("request_id", "")).strip()
        self._active_operation = {
            "schema": "caol-native-operation-v1",
            "kind": "wait",
            "state": "accepted",
            "run_id": str(observed.get("run_id", "")),
            "binding_id": self._binding_id,
            "request_identity": {
                "request_id": request_id or None,
                "observation_id": str(observed.get("observation_id", "")),
                "action_id": action_id,
            },
            "accepted_receipt": self._public_action_receipt(native_receipt),
            "accepted_owner": {
                **{key: issuing_frame.get(key) for key in
                   ("run_id", "process_instance", "sequence", "surface_id", "frame_id", "game_turn")},
                "provenance": "native_surface_descriptor" if issuing_frame.get("event") == "surface_descriptor" else None,
            },
            "start_game_minutes": start,
            "requested_duration_game_minutes": duration,
            "requested_target_game_minutes": (
                float(target) + float(maximum) if isinstance(target, (int, float)) and
                isinstance(maximum, (int, float)) else None
            ),
            "completed_progress_game_minutes": 0.0,
            "interruption_policy": "native_authority_required",
            "outcome_unknown_on_reconnect": True,
            "evidence_handles": list(observed.get("compact_log", {}).get("evidence_refs", [])),
            "performance": {"status": "retained_by_public_collect"},
            "current_input_owner": str(next_frame.get("kind", next_frame.get("state", ""))) or None,
            "current_input_actions": [],
        }

    def _collect_wait_operation(self, observed: Mapping[str, Any]) -> tuple[str, Optional[Dict[str, Any]]]:
        """Classify a receipt-bound wait independently of a current input surface.

        ``running`` means the operation owns native progress and collection
        must wait; ``decision`` means native authority exposed a new semantic
        owner.  The caller is the only place that chooses an action.
        """
        operation = self._active_operation
        if not isinstance(operation, dict) or operation.get("kind") != "wait":
            return "none", None
        if operation.get("run_id") != observed.get("run_id") or not self._binding_matches():
            operation["state"] = "outcome_unknown"
            operation["blocker"] = "run_or_binding_changed"
            return "unknown", None
        if operation.get("state") == "cancelled":
            return "cancelled", None
        projection = self._operation_projection(observed)
        if projection is not None:
            operation.update(projection)
        record = self._observations.get(str(observed.get("observation_id", "")))
        raw = record.get("issuing_frame") if isinstance(record, Mapping) else {}
        surface = observed.get("surface") if isinstance(observed.get("surface"), Mapping) else {}
        # This is intentionally an operation-state check, not a recipe action
        # selection.  Both legacy actionless frames and modern activity
        # descriptors identify an already accepted native activity; neither
        # makes the visible Pause control mandatory.
        running = str(raw.get("state", "")) in {
            "wait_activity", "activity_resumed", "wait_activity_complete",
        } or str(surface.get("kind", "")) in {"activity_wait", "wait_activity", "activity_resumed"}
        if running:
            operation["state"] = "running"
            operation["blocker"] = None
            activity_frame_id = str(raw.get("paired_raw_frame_id", observed.get("observation_id", "")))
            return "running", {"activity_frame_id": activity_frame_id}
        if (str(surface.get("kind", "")) == "menu" or
                str(raw.get("state", "")) in {"wait_mode_choice", "wait_duration_choice"}) and \
                operation.get("requested_duration_game_minutes") is None:
            operation["state"] = "awaiting_duration_selection"
            operation["blocker"] = None
            return "selecting", None
        if operation.get("state") == "completed":
            return "completed", None
        # A native prompt or an unfamiliar owner is a real decision boundary;
        # do not spin or replay the accepted duration action.
        if str(surface.get("kind", "")) not in {"world", ""} or str(raw.get("state", "")) not in {"world", ""}:
            operation["state"] = "awaiting_decision"
            operation["blocker"] = "native_authority_required"
            return "decision", None
        # A World successor is the completion boundary for an action whose
        # duration is not scalar (legacy primitive waits).  The next macro
        # primitive may now be selected from that fresh World owner.
        return "completed", None

    @staticmethod
    def _surface_descriptor(frame: Mapping[str, Any]) -> Optional[Dict[str, Any]]:
        """Validate the complete native top-owner descriptor without borrowing a parent."""
        if frame.get("event") != "surface_descriptor" or frame.get("schema_version") != 1:
            return None
        run_id = str(frame.get("run_id", "")).strip()
        frame_id = str(frame.get("frame_id", "")).strip()
        surface_id = str(frame.get("surface_id", "")).strip()
        kind = str(frame.get("kind", "")).strip()
        breadcrumbs = frame.get("breadcrumbs")
        payload = frame.get("payload")
        actions = frame.get("valid_actions")
        if any(not isinstance(frame.get(key), str) for key in ("run_id", "frame_id", "surface_id", "kind")) or \
                not run_id or not frame_id or not surface_id or not kind or \
                not valid_surface_breadcrumbs(kind, breadcrumbs) or \
                not isinstance(payload, Mapping) or any(
                    not isinstance(key, str) or not isinstance(value, str)
                    for key, value in payload.items()
                ) or not isinstance(actions, list):
            raise ValueError("native semantic surface descriptor is malformed")
        normalized_actions = []
        action_keys = set()
        for action in actions:
            if not isinstance(action, Mapping):
                raise ValueError("native semantic surface descriptor is malformed")
            action_id = str(action.get("id", "")).strip()
            stable_id = str(action.get("stable_id", ""))
            label = str(action.get("label", ""))
            enabled = action.get("enabled")
            if not action_id or not isinstance(enabled, bool) or (action_id, stable_id) in action_keys:
                raise ValueError("native semantic surface descriptor is malformed")
            action_keys.add((action_id, stable_id))
            normalized_actions.append({
                "id": action_id, "stable_id": stable_id, "label": label, "enabled": enabled,
            })
        family = {
            "world": "World", "overmap": "Overmap", "inventory": "Inventory",
            "dialogue": "Dialogue", "menu": "Menu/Prompt", "prompt": "Menu/Prompt",
            "direction": "Direction", "target": "Target", "unsupported": "Unsupported",
        }.get(kind, "Menu/Prompt" if "menu" in kind or "prompt" in kind else kind)
        # Unsupported is a terminal presentation state, not a disabled menu.
        # Keeping even disabled parent actions here would let a renderer cache
        # or revive an action after the native owner has stopped advertising
        # executable authority.
        if family == "Unsupported" and normalized_actions:
            raise ValueError("unsupported native surface advertised an action")
        return {
            "run_id": run_id, "frame_id": frame_id, "surface_id": surface_id, "kind": kind,
            "family": family, "breadcrumbs": list(breadcrumbs),
            "facts": {str(key): str(value) for key, value in payload.items()},
            "actions": normalized_actions,
        }

    def _observe_surface(self, issuing_raw: Mapping[str, Any]) -> Dict[str, Any]:
        """Replace the active cockpit view with exactly one native top descriptor."""
        descriptor = self._surface_descriptor(issuing_raw)
        assert descriptor is not None
        run_id = descriptor["run_id"]
        frame_id = descriptor["frame_id"]
        if self._run_id and self._run_id != run_id:
            self._handles.clear()
            self._observations.clear()
            self._next_handle = 0
        if self.archive is not None and run_id != self.archive.run_id:
            raise ValueError("archive_frame_run_mismatch")
        self._run_id = run_id
        evidence = dict(self._read_evidence()) if self._read_evidence is not None else {}
        raw_receipt = issuing_raw.get("native_receipt")
        from process_performance import compact_status
        compact_log = {
            "performance": compact_status(evidence.get("performance"), run_id, self._binding_id),
            "receipt_count": int(evidence.get("receipt_count", 0) or 0),
            "latest_receipt": raw_receipt if isinstance(raw_receipt, Mapping) else evidence.get("latest_receipt"),
            "first_divergence": evidence.get("first_divergence"),
            "contradictory_evidence": list(evidence.get("contradictory_evidence", [])),
            "latest_transition": evidence.get("latest_transition"),
            "persistence": evidence.get("persistence", "unavailable"),
            "evidence_refs": list(evidence.get("evidence_refs", [])),
            "production_channel_observation": evidence.get(
                "production_channel_observation", {
                    "status": "unavailable", "eligible": False,
                    "records": [], "channels": [],
                    "issues": ["channel_observation_unavailable"],
                }
            ),
            "unsafe": evidence.get("unsafe") is True,
        }
        enabled_actions = [action for action in descriptor["actions"] if action["enabled"]]
        result = {
            "schema": "caol-cockpit-observation-v2",
            "observation_id": frame_id,
            "frame_id": frame_id,
            "run_id": run_id,
            "surface_id": descriptor["surface_id"],
            # A World surface may inherit the run-bound native frame clock.
            # Keep that authoritative value when replacing the public view.
            "game_minutes": issuing_raw.get("game_minutes"),
            "game_turn": issuing_raw.get("game_turn", issuing_raw.get("observed_turn")),
            "avatar_moves": issuing_raw.get("avatar_moves"),
            **{key: issuing_raw[key] for key in ("wall_time", "process_instance", "sequence") if key in issuing_raw},
            "surface": {
                "family": descriptor["family"], "kind": descriptor["kind"],
                "facts": descriptor["facts"], "breadcrumbs": descriptor["breadcrumbs"],
                "actions": descriptor["actions"],
            },
            "breadcrumbs": descriptor["breadcrumbs"],
            "advertised_actions": [action["id"] for action in enabled_actions],
            "advertised_action_details": enabled_actions,
            "receipt": raw_receipt if isinstance(raw_receipt, Mapping) else None,
            "compact_log": compact_log,
            "expected_postcondition": "matching_native_receipt_and_fresh_observation",
            "evidence_effect": "native_transition_receipt_persisted",
            "delta": {"kind": "full" if self._last_public_state is None else "replace_active_surface"},
        }
        if descriptor["family"] == "Unsupported":
            result["automation"] = {"state": "stopped", "reason": "native_unsupported_surface"}
        self._last_public_state = {"observation_id": frame_id, "game_minutes": result["game_minutes"], "handles": [], "receipt_count": compact_log["receipt_count"]}
        action_stable_ids: Dict[str, set[str]] = {}
        for action in enabled_actions:
            stable_id = action["stable_id"]
            if stable_id and stable_id != action["id"]:
                action_stable_ids.setdefault(action["id"], set()).add(stable_id)
        previous_record = self._observations.get(frame_id, {})
        self._observations[frame_id] = {
            "macro_stop_decision": previous_record.get("macro_stop_decision") is True and not previous_record.get("used"),
            "run_id": run_id,
            "actions": {action["id"] for action in enabled_actions},
            "action_stable_ids": action_stable_ids,
            "handles": set(),
            # World input advances gameplay. A delayed repeat of the same
            # descriptor must not grant its already-consumed input again.
            # Some non-World owners deliberately accept same-frame menu
            # selections, so retain their existing selection behavior.
            "used": previous_record.get("submission_outcome") == "unknown" or (
                descriptor["kind"] == "world" and previous_record.get("submission_outcome") == "accepted"),
            "submission_outcome": previous_record.get("submission_outcome"),
            "public_state": result,
            "issuing_frame": dict(issuing_raw), "native_interruption": False,
        }
        self._transcript.append({"kind": "observation", "value": result})
        return result

    @staticmethod
    def _semantic_wait_menu_choice(
        frame: Mapping[str, Any], recipe: Sequence[Mapping[str, str]],
        *, maximum_duration_game_minutes: Optional[float] = None,
    ) -> Optional[tuple[str, Optional[str]]]:
        """Return the one receipt-bound choice for a native semantic wait menu.

        The live semantic bridge exposes wait submenus as ordinary ``menu``
        surfaces.  Legacy frames name synthetic ``wait_*_choice`` states, but
        neither representation may grant a guessed keypress: the selected
        menu identity must be advertised by this exact descriptor and match
        the caller's declared recipe.
        """
        descriptor = CockpitRunChannel._surface_descriptor(frame)
        if descriptor is None or descriptor["kind"] != "menu":
            return None
        enabled_actions = [
            action for action in descriptor["actions"] if action["enabled"] is True
        ]
        actions = [
            action for action in enabled_actions
            if action["id"] == "menu.choose" and action["stable_id"]
        ]
        wait_mode = [
            action for action in actions
            if action["stable_id"] == "wait-mode:wait-a-while" and
            action["label"] == "Wait a while"
        ]
        if wait_mode:
            return ("menu.choose", wait_mode[0]["stable_id"]) if len(wait_mode) == 1 else None
        # The duration scope is also a menu surface, but its native contract
        # exposes the logical wait operation directly (for example
        # ``wait.1m``), rather than a generic menu selection.  Sending
        # ``menu.choose`` here is accepted by the outer surface but cannot be
        # consumed by the duration scope, which leaves the native query open.
        direct_durations = [
            action for action in enabled_actions
            if action["id"] != "menu.choose" and
            CockpitRunChannel._duration_from_action(action["id"]) is not None and
            any(entry.get("action_id") == action["id"] for entry in recipe) and
            (maximum_duration_game_minutes is None or
             CockpitRunChannel._duration_from_action(action["id"]) <= maximum_duration_game_minutes)
        ]
        if direct_durations:
            # The duration menu is a fresh native authority.  Prefer the
            # longest currently advertised duration that the caller declared
            # and that stays inside the next observation boundary.  A fresh
            # menu owner never authorizes a duration omitted from the recipe.
            selected = max(
                direct_durations,
                key=lambda action: CockpitRunChannel._duration_from_action(action["id"]) or 0.0,
            )
            return selected["id"], None
        labels = {
            "wait.1m": "1 minute",
            "wait.5m": "5 minutes",
            "wait.30m": "30 minutes",
            "wait.1h": "1 hour",
            "wait.6h": "6 hours",
        }
        authorized_labels = {
            labels[entry["action_id"]] for entry in recipe
            if entry["action_id"] in labels
        }
        durations = [action for action in actions if action["label"] in authorized_labels]
        if len(durations) == 1:
            return "menu.choose", durations[0]["stable_id"]
        return None

    @staticmethod
    def _semantic_damage_ignore_choice(
        frame: Mapping[str, Any],
    ) -> Optional[tuple[str, str]]:
        """Return the exact advertised ignore choice for a native activity prompt.

        The native activity-distraction owner normally advertises
        ``activity.ignore``.  The semantic bridge can instead expose the
        same ordinary player prompt as a ``prompt`` surface.  It may only be
        continued after its current native distraction type is classified
        for safe mode, or in explicit ignore mode. Arbitrary prompts never
        inherit that authority.
        """
        descriptor = CockpitRunChannel._surface_descriptor(frame)
        if descriptor is None or descriptor["kind"] != "prompt":
            return None
        facts = descriptor["facts"]
        if facts.get("title") != "CANCEL_ACTIVITY_OR_IGNORE_QUERY" or \
                not descriptor["breadcrumbs"] or \
                descriptor["breadcrumbs"][0] != "Activity distraction":
            return None
        matches = [
            action for action in descriptor["actions"]
            if action["enabled"] is True and action["id"] == "prompt.choose" and
            action["label"] == "IGNORE" and action["stable_id"]
        ]
        if len(matches) != 1:
            return None
        return "prompt.choose", matches[0]["stable_id"]

    @staticmethod
    def _activity_distraction_condition(distraction_type: str) -> tuple[str, bool]:
        """Classify only a type bound to the current native input owner."""
        if distraction_type in {"pain", "attacked"}:
            return "damage_detected", False
        if distraction_type == "hostile_spotted_near":
            return "hostile_proximity", False
        if distraction_type in _RECOGNIZED_ACTIVITY_DISTRACTIONS:
            return "clear", True
        return "unknown_activity_distraction", False

    @staticmethod
    def _semantic_distraction_condition(frame: Mapping[str, Any]) -> tuple[str, bool, str]:
        descriptor = CockpitRunChannel._surface_descriptor(frame)
        distraction_type = (descriptor["facts"].get("distraction_type", "")
                            if descriptor is not None else "")
        classification, ordinary = CockpitRunChannel._activity_distraction_condition(
            distraction_type
        )
        safety = frame.get("keep_watch_safety")
        if isinstance(safety, Mapping) and safety.get("damage") is True:
            return "damage_detected", False, distraction_type
        return classification, ordinary, distraction_type

    @staticmethod
    def _semantic_activity_ignore_choice(
        frame: Mapping[str, Any],
    ) -> Optional[tuple[str, Optional[str]]]:
        """Return the exact ignore action from a native activity owner.

        After a semantic damage prompt is dismissed, the native activity
        query can be republished as its own ``activity_distraction`` surface.
        That successor is still a current native owner, but it must not inherit
        the wait recipe or a guessed prompt choice.
        """
        descriptor = CockpitRunChannel._surface_descriptor(frame)
        if descriptor is None or descriptor["kind"] != "activity_distraction":
            return None
        matches = [
            action for action in descriptor["actions"]
            if action["enabled"] is True and action["id"] == "activity.ignore"
        ]
        if len(matches) != 1:
            return None
        return "activity.ignore", matches[0]["stable_id"] or None

    @staticmethod
    def _frame(frame: Mapping[str, Any]) -> tuple[str, str, Optional[int], Mapping[str, Any], tuple[str, ...]]:
        descriptor = CockpitRunChannel._surface_descriptor(frame)
        if descriptor is not None:
            return (
                descriptor["run_id"], descriptor["frame_id"], None,
                {"schema": "caol-avatar-visible-v1", "avatar": {}, "visible_local": []},
                tuple(action["id"] for action in descriptor["actions"] if action["enabled"]),
            )
        run_id = str(frame.get("run_id", "")).strip()
        frame_id = str(frame.get("frame_id", "")).strip()
        turn = frame.get("observed_turn")
        observation = frame.get("observation")
        is_activity_interruption = frame.get("state") == "activity_distraction" and (
                                      frame.get("provenance") == "native_activity_distraction_query" or
                                      frame.get("producer") == "activity_distraction_query"
                                  )
        is_semantic_ui = (
            frame.get("provenance") == "native_semantic_ui_trace" and
            frame.get("state") == "semantic_ui"
        )
        is_native_activity_return = (
            frame.get("provenance") == "native_activity_distraction_return" and
            frame.get("state") in {"activity_resumed", "activity_stopped"}
        )
        has_native_observation = isinstance(observation, Mapping)
        is_observed_activity_interruption = (
            is_activity_interruption and
            frame.get("producer") == "activity_distraction_query"
        )
        if not run_id or not frame_id or \
                ((not is_activity_interruption and not is_semantic_ui or
                  is_observed_activity_interruption) and has_native_observation and (
                    isinstance(turn, bool) or not isinstance(turn, int) or
                    observation.get("schema") != "caol-avatar-visible-v1"
                )) or \
                (not has_native_observation and not is_activity_interruption and not is_semantic_ui and
                 not is_native_activity_return):
            raise ValueError("current native avatar observation is unavailable")
        # Legacy activity-query and semantic-UI traces carry no avatar
        # observation.  A native activity interruption frame does, and must
        # retain it: replacing it with the old empty placeholder fabricated a
        # disappearance at the cockpit boundary.
        if (is_activity_interruption or is_semantic_ui or is_native_activity_return) and \
                not has_native_observation:
            observation = {
                "schema": "caol-avatar-visible-v1",
                "avatar": {},
                "visible_local": [],
            }
        avatar = observation.get("avatar")
        facts = observation.get("visible_local")
        raw_actions = frame.get("valid_actions")
        actions = (
            [str(action.get("id", "")) for action in raw_actions if isinstance(action, Mapping)]
            if isinstance(raw_actions, list) and any(isinstance(action, Mapping) for action in raw_actions)
            else raw_actions
        )
        if not isinstance(avatar, Mapping) or not isinstance(facts, list) or \
                isinstance(actions, (str, bytes)) or not isinstance(actions, list) or \
                any(not isinstance(action, str) or not action for action in actions):
            raise ValueError("native avatar observation is malformed")
        return run_id, frame_id, turn, observation, tuple(actions)

    @staticmethod
    def _public_action_receipt(receipt: Mapping[str, Any]) -> Dict[str, Any]:
        """Return receipt evidence without the adapter-only successor frame."""
        return {
            key: value for key, value in receipt.items()
            if not key.startswith("_") and key != "next_frame"
        }

    @staticmethod
    def _identity(fact: Mapping[str, Any]) -> Optional[str]:
        identity = fact.get("identity")
        if not isinstance(identity, Mapping):
            return None
        kind = str(identity.get("kind", "")).strip()
        durable_id = str(identity.get("id", "")).strip()
        if kind and durable_id:
            return json.dumps({"kind": kind, "id": durable_id}, sort_keys=True)
        terrain = fact.get("terrain")
        if not isinstance(terrain, str):
            return None
        dx = identity.get("dx")
        dy = identity.get("dy")
        terrain_id = identity.get("terrain")
        if isinstance(dx, bool) or isinstance(dy, bool) or not isinstance(dx, int) or \
                not isinstance(dy, int) or not isinstance(terrain_id, str) or not terrain_id:
            return None
        return f"{dx}:{dy}:{terrain_id}"

    def _binding_matches(self) -> bool:
        if self._read_binding_id is None:
            return True
        return bool(self._binding_id) and self._read_binding_id() == self._binding_id

    def controlled_binding_drift(
        self, *, observation_id: str, attempted_action: str,
        r019_acceptance_matrix: Mapping[str, Any],
    ) -> Dict[str, Any]:
        """Exercise the declared zero-credit R-019 binding-drift control.

        The control owns its one harmless runtime-binding mutation.  It cannot
        dispatch an action after that mutation and immediately seals the
        fail-closed terminal receipt.
        """
        if self._state != "active":
            return {"ok": False, "error": "live_session_finished", "final": self._final_report}
        observed = self._observations.get(str(observation_id))
        if observed is None or observed["used"]:
            return {"ok": False, "error": "unknown_or_stale_observation"}
        if self._continuation is None or self._continuation.get("observation_id") != str(observation_id):
            return {"ok": False, "error": "continuation_bound_required"}
        if self._mutate_binding_for_control is None or not self._binding_matches():
            return self._fail_operation("binding_drift", {"unused_authority": "revoked"})
        role = str(r019_acceptance_matrix.get("role", "")).strip()
        if role != "off:enabled" or not str(attempted_action).strip():
            return {"ok": False, "error": "r019_binding_drift_control_requires_disabled_recipe_and_action"}
        before = self._binding_id
        mutation = self._mutate_binding_for_control()
        after = self._read_binding_id() if self._read_binding_id is not None else ""
        if not isinstance(mutation, Mapping) or not after or after == before:
            return {"ok": False, "error": "r019_binding_drift_control_mutation_unproved"}
        packet = self._r019_receipt(r019_acceptance_matrix, require_primitive_dispatch=True)
        if packet is None:
            return {"ok": False, "error": "r019_off_switch_does_not_match_primitive_live_transcript"}
        receipt = {
            "schema": "caol-r019-binding-drift-terminal-receipt-v1",
            "before": {"identity": "runtime_binding", "hash": before},
            "supported_drift_mutation_receipt": dict(mutation),
            "after": {"identity": "runtime_binding", "hash": after},
            "attempted_action": str(attempted_action),
            "stop_reason": "binding_drift",
            "native_dispatch_after_drift": False,
            "native_dispatch_count_after_drift": 0,
            "guarded_recipe_dispatch_count": 0,
            "guarded_handling_count": 0,
            "hidden_batching": False,
        }
        return self._fail_operation("binding_drift", {
            "observation_id": str(observation_id), "unused_authority": "revoked",
            "r019_acceptance_matrix": packet, "binding_drift_receipt": receipt,
        })

    @staticmethod
    def _signal_value(state: Mapping[str, Any], signal: str) -> Optional[float]:
        if signal == "game_minutes":
            value = state.get("game_minutes")
        elif signal == "scheduler_sequence":
            value = state.get("compact_log", {}).get("latest_transition", {}).get("sequence")
        elif signal == "receipt_sequence":
            value = state.get("compact_log", {}).get("receipt_count")
        else:
            value = None
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            return None
        return float(value)

    @staticmethod
    def _native_turn(state: Mapping[str, Any]) -> Optional[float]:
        value = state.get("game_turn", state.get("observed_turn"))
        return float(value) if isinstance(value, (int, float)) and not isinstance(value, bool) else None

    @classmethod
    def _finer_clock_progress(cls, before: Mapping[str, Any], after: Mapping[str, Any], signal: str) -> bool:
        first, last = cls._native_turn(before), cls._native_turn(after)
        return signal == "game_minutes" and first is not None and last is not None and last > first

    def _native_save_completion_for_reentry(self) -> Dict[str, Any]:
        """Find one serializer completion bound to its World request and YES receipt."""
        world_receipts: list[Mapping[str, Any]] = []
        completion_receipts: list[tuple[Mapping[str, Any], Mapping[str, Any]]] = []
        for entry in self._transcript:
            if not isinstance(entry, Mapping) or entry.get("kind") != "action":
                continue
            result = entry.get("result")
            receipt = result.get("receipt") if isinstance(result, Mapping) else None
            native = receipt.get("native_receipt") if isinstance(receipt, Mapping) else None
            if not isinstance(native, Mapping) or native.get("accepted") is not True:
                continue
            if entry.get("action_id") == "world.save_quit":
                world_receipts.append(native)
            candidate = native.get("native_save_completion")
            if isinstance(candidate, Mapping):
                completion_receipts.append((native, candidate))
        if len(world_receipts) != 1 or len(completion_receipts) != 1:
            return {"status": "missing_or_ambiguous", "world_receipt_count": len(world_receipts),
                    "completion_receipt_count": len(completion_receipts)}
        terminal_native, completion_packet = completion_receipts[0]
        completion = completion_packet.get("completion")
        if completion_packet.get("status") != "matched" or not isinstance(completion, Mapping):
            return {"status": str(completion_packet.get("status", "unproved")),
                    "completion": dict(completion) if isinstance(completion, Mapping) else None}
        world_native = world_receipts[0]
        exact_fields = ("request_id", "requested_run_id", "requested_surface_id", "requested_frame_id")
        bound = (
            completion.get("run_id") == self._run_id and
            completion.get("requested_run_id") == self._run_id and
            completion.get("action_id") == "world.save_quit" and
            completion.get("serializer_result") == "saved" and
            completion.get("save_succeeded") is True and
            all(completion.get(key) == world_native.get(key) for key in exact_fields) and
            isinstance(completion.get("artifact_identity"), Mapping) and
            bool(str(completion["artifact_identity"].get("value", "")).strip()) and
            all(bool(str(completion.get(key, "")).strip()) for key in ("world_name", "player_save_id")) and
            terminal_native.get("run_id") == self._run_id
        )
        if not bound:
            return {"status": "identity_mismatch", "completion": dict(completion)}
        return {"status": "matched", "completion": dict(completion),
                "terminal_action_receipt": dict(terminal_native),
                "world_action_receipt": dict(world_native)}

    def _stop(self, reason: str, detail: Mapping[str, Any]) -> Dict[str, Any]:
        if self._final_report is not None:
            return self._final_report
        # A prompt acceptance is not a saved world.  Reentry needs the native
        # serializer completion, its exact originating World request and an
        # actual exit of the bound native process.
        native_save_completion = self._native_save_completion_for_reentry()
        process = self._read_process_state() if self._read_process_state is not None else {}
        declared_reentry_ready = native_save_completion.get("status") == "matched" and \
            isinstance(process, Mapping) and \
            process.get("alive") is False
        report: Dict[str, Any] = {
            "schema": "caol-cockpit-live-final-v1",
            "run_id": self._run_id,
            "binding_id": self._binding_id,
            "state": "finished",
            "termination_requested": True,
            "stop_reason": str(reason),
            "stop_detail": dict(detail),
            "action_observation_sequence": self._transcript if self.archive is not None else list(self._transcript),
            "bound_derivation": dict(self._continuation or {}),
            "unused_authority": str(detail.get("unused_authority", "none")),
            "declared_reentry_ready": declared_reentry_ready,
            "native_save_completion": native_save_completion,
        }
        if detail.get("explicit_player_abort") is True:
            # An authenticated abort is process termination, never a native
            # save/menu quit receipt or a saved-world reentry authorization.
            report.update(closure_kind="explicit_abort", native_save_credit=False,
                          native_exit_credit=False, normal_exit_credit=False,
                          declared_reentry_ready=False)
        if self._finalize_session is not None:
            finalized = self._finalize_session(report)
            if not isinstance(finalized, Mapping):
                report["cleanup"] = {"status": "invalid_finalizer_result"}
            else:
                report.update(dict(finalized))
        self._state = "finished"
        self._final_report = report
        return report

    def _cancel_result(self, action_outcome: str = "not_dispatched", **detail: Any) -> Optional[Dict[str, Any]]:
        if self._cancel_request is None:
            return None
        try:
            marker = self._cancel_request()
        except Exception:
            marker = {}
        if not isinstance(marker, Mapping) or marker.get("cancelled") is not True:
            return None
        return self._fail_operation("player_cancelled", {
            **dict(marker), **detail, "action_outcome": action_outcome,
            "unused_authority": "revoked",
        })

    def _fail_operation(self, reason: str, detail: Mapping[str, Any]) -> Dict[str, Any]:
        """Stop this operation and revoke its grants; only the player ends a session."""
        released = dict(self._continuation or {})
        if isinstance(self._active_operation, dict) and self._active_operation.get("state") not in {
                "completed", "cancelled", "failed", "outcome_unknown"}:
            self._active_operation["state"] = (
                "cancelled" if reason == "player_cancelled" else "failed"
            )
            self._active_operation["blocker"] = reason
        self._continuation = None
        self._safe_activity_bridge = None
        if isinstance(self._observations, ArchiveMap):
            self._observations.revoke_all()
        else:
            for observed in self._observations.values():
                observed["used"] = True
        failure = {
            "reason": reason, "detail": dict(detail),
            "released_continuation": released, "unused_authority": "revoked",
            "session_state": self._state,
        }
        self._last_failure = failure
        self._transcript.append({"kind": "operation_failure", "value": failure})
        return {"ok": False, "error": reason, "failure": failure,
                "session_state": self._state,
                "next_action": "Observe the current game before choosing another action, or use the current native close controls. An explicitly authorized abort is run.quit with abort=true. Do not replay the failed operation automatically."}

    def _native_receipt_run_matches(
        self, native: Mapping[str, Any], run_id: str, *, surface_owned: bool,
    ) -> bool:
        surface_receipt = native.get("surface_receipt", {})
        requested_run_id = native.get("requested_run_id")
        if requested_run_id is None and isinstance(surface_receipt, Mapping):
            requested_run_id = surface_receipt.get("requested_run_id")
        return native.get("run_id") == run_id == self._run_id and (
            not surface_owned or requested_run_id == self._run_id
        )

    def _interrupt_macro(
        self, reason: str, observed: Mapping[str, Any], detail: Mapping[str, Any],
    ) -> Dict[str, Any]:
        """Release automation authority while preserving the current native decision."""
        if self._state != "active":
            return {"ok": False, "error": reason, "final": self._final_report}
        if not self._binding_matches():
            return self._fail_operation("binding_drift", {"unused_authority": "revoked"})
        record = self._observations.get(str(observed.get("observation_id", "")))
        if not isinstance(record, Mapping) or record.get("used") or \
                record.get("run_id") != self._run_id:
            return self._fail_operation("macro_stop_owner_unavailable", {"unused_authority": "revoked"})
        if observed.get("surface", {}).get("kind") == "process_exited":
            return self._fail_operation("game_process_exited", {"unused_authority": "revoked"})
        released = dict(self._continuation or {})
        self._continuation = None
        self._safe_activity_bridge = None
        # This is one advertised native decision, not permission to resume the
        # abandoned recipe. Legacy modal frames need the same grant as surfaces.
        record["macro_stop_decision"] = True
        terminal = dict(observed)
        terminal["continuation"] = {"state": "released"}
        record["public_state"] = terminal
        result = {
            **dict(detail), "stop_reason": reason, "state": "interrupted",
            "terminal_observation": terminal, "unused_authority": "released",
            "released_continuation": released, "session_state": "active",
        }
        self._transcript.append({"kind": "macro_interruption", "result": result})
        return {"ok": False, "error": reason, "result": result,
                "next_action": "Choose from terminal_observation actions, or observe again; the macro has stopped."}

    def observe_process_exit(self) -> Optional[Dict[str, Any]]:
        """Expose bound process death, never replay the last native World frame."""
        cached = self._process_exit_observation
        if self._read_process_state is None or self._state != "active":
            return cached
        process = dict(self._read_process_state())
        if process.get("alive") is not False:
            return cached  # A known dead process cannot regain native authority.
        run_id = str(process.get("run_id", "")).strip()
        pid = process.get("pid")
        if not run_id or type(pid) is not int or pid <= 0:
            raise ValueError("process_exit_identity_unavailable")
        if self._run_id and run_id != self._run_id:
            raise ValueError("process_exit_run_identity_mismatch")
        reobserved = False
        if cached is not None:
            prior = cached["surface"]["facts"]
            if prior["pid"] != pid:
                raise ValueError("process_exit_pid_identity_mismatch")
            old_generation = prior.get("process_generation")
            new_generation = process.get("process_generation")
            old_birth = old_generation.get("birth_identity") if isinstance(old_generation, Mapping) else None
            new_birth = new_generation.get("birth_identity") if isinstance(new_generation, Mapping) else None
            if old_birth and old_birth != new_birth:
                raise ValueError("process_exit_birth_identity_mismatch")
            record = self._observations.get(str(cached.get("observation_id", "")))
            reobserved = isinstance(record, Mapping) and record.get("used") is True
            if reobserved and process.get("identity_status") in {"identity_changed", "identity_unavailable"}:
                raise ValueError("process_exit_identity_unavailable")
            if not reobserved and (prior.get("exit_code") is not None or process.get("exit_code") is None):
                return cached
        if self.archive is not None and run_id != self.archive.run_id:
            raise ValueError("archive_frame_run_mismatch")
        self._run_id = run_id
        suffix = (f":reobserved:{secrets.token_hex(8)}" if reobserved else
                  ":confirmed" if cached is not None else "")
        observation_id = f"{run_id}:process-exit:{pid}:controller:{self._process_exit_controller_nonce}{suffix}"
        previous = self._last_public_state or {}
        facts = {**process, "gameplay_credit": False,
                 "save_outcome": "not_established_by_process_exit"}
        if self._continuation is not None:
            facts["interrupted_continuation"] = dict(self._continuation)
            self._continuation = None
        result = {
            "schema": "caol-cockpit-process-observation-v1",
            "observation_id": observation_id, "run_id": run_id,
            "provenance": "bound_process_observer", "game_minutes": None,
            "surface": {"family": "Process", "kind": "process_exited", "facts": facts,
                        "breadcrumbs": ["process exited"], "actions": []},
            "breadcrumbs": ["process exited"], "advertised_actions": [],
            "advertised_action_details": [],
            "last_native_observation_id": cached.get("last_native_observation_id") if cached else previous.get("observation_id"),
            "delta": {"kind": "process_exited"},
            "compact_log": {"persistence": "not_established_by_process_exit",
                            "evidence_refs": [process["evidence_ref"]] if process.get("evidence_ref") else [],
                            "contradictory_evidence": []},
            "next_calls": ["run.finish"],
            "note": "The bound game process ended. Its cached native frame is no longer actionable. Exit alone establishes neither saving nor gameplay success.",
        }
        if isinstance(self._observations, ArchiveMap):
            self._observations.revoke_all()
        else:
            for observed in self._observations.values():
                observed["used"] = True
        self._observations[observation_id] = {
            "run_id": run_id, "actions": set(), "action_stable_ids": {}, "handles": set(),
            "used": False, "public_state": result, "issuing_frame": {}, "native_interruption": False,
        }
        self._process_exit_observation = result
        self._last_public_state = {"observation_id": observation_id}
        self._transcript.append({"kind": "observation", "value": result})
        return result

    def observe(self) -> Dict[str, Any]:
        previous_failure = self._last_failure
        try:
            result = self._observe()
            minutes = self._signal_value(result, "game_minutes")
            if minutes is not None:
                self._last_game_minutes = minutes
            projection = self._operation_projection(result)
            if projection is not None:
                result["operation"] = projection
            return result
        except Exception as exc:
            if self._state == "active" and self._last_failure is previous_failure:
                self._fail_operation(str(exc), {"exception_type": type(exc).__name__})
            raise

    def _observe(self) -> Dict[str, Any]:
        if self._state != "active":
            raise ValueError("live session is finished")
        if not self._binding_matches():
            self._fail_operation("binding_drift", {"unused_authority": "revoked"})
            raise ValueError("binding_drift")
        ended = self.observe_process_exit()
        if ended is not None:
            return ended
        issuing_raw = dict(self._read_native_frame())
        if self._surface_descriptor(issuing_raw) is not None:
            return self._observe_surface(issuing_raw)
        run_id, frame_id, turn, observation, actions = self._frame(issuing_raw)
        bridge = self._safe_activity_bridge
        if isinstance(bridge, Mapping) and \
                bridge.get("run_id") == run_id and bridge.get("frame_id") == frame_id:
            if issuing_raw.get("provenance") == "native_activity_distraction_query" and \
                    issuing_raw.get("state") == "activity_distraction" and \
                    issuing_raw.get("activity_type") == bridge.get("activity_type") and \
                    bridge.get("action_id") in actions:
                # A declared safe popup can expose the activity query that
                # interrupted the already-bound wait only after its own
                # acknowledgement returns.  Carry that one exact recovery
                # authority across the native frame; no other activity query
                # inherits it.
                issuing_raw["keep_watch_safety"] = {
                    "classification": "safe_prompt",
                    "monster": False,
                    "danger": False,
                    "damage": False,
                    "action_id": bridge["action_id"],
                    "recovery": {"modal_id": bridge["modal_id"]},
                }
                issuing_raw["safe_recovery"] = {
                    "modal_id": bridge["modal_id"],
                    "actions": [bridge["action_id"]],
                }
            self._safe_activity_bridge = None
        if self._continuation is not None and \
                run_id != str(self._continuation.get("run_id", run_id)):
            self._fail_operation("continuation_wrong_run", {
                "expected_run_id": self._continuation.get("run_id", ""),
                "observed_run_id": run_id,
                "unused_authority": "revoked",
            })
            raise ValueError("continuation belongs to a different run")
        if self._run_id and self._run_id != run_id:
            self._handles.clear()
            self._observations.clear()
            self._next_handle = 0
        if self.archive is not None and run_id != self.archive.run_id:
            raise ValueError("archive_frame_run_mismatch")
        self._run_id = run_id
        facts = []
        for fact in observation["visible_local"]:
            if not isinstance(fact, Mapping):
                continue
            identity = self._identity(fact)
            if identity is None:
                continue
            handle = self._handles.find_identity(identity) if isinstance(self._handles, ArchiveMap) else next(
                (key for key, value in self._handles.items() if value["identity"] == identity), None)
            if handle is None:
                self._next_handle += 1
                handle = f"visible:{run_id}:{self._next_handle}"
                self._handles[handle] = {"identity": identity, "run_id": run_id}
            facts.append({"handle": handle, "terrain": fact["terrain"]})
        entities = []
        raw_entities = observation.get("visible_entities", [])
        if isinstance(raw_entities, list):
            for fact in raw_entities:
                if not isinstance(fact, Mapping):
                    continue
                identity = self._identity(fact)
                if identity is None:
                    continue
                handle = self._handles.find_identity(identity) if isinstance(self._handles, ArchiveMap) else next(
                    (key for key, value in self._handles.items() if value["identity"] == identity), None)
                if handle is None:
                    self._next_handle += 1
                    handle = f"visible:{run_id}:{self._next_handle}"
                    self._handles[handle] = {"identity": identity, "run_id": run_id}
                entities.append({
                    "handle": handle,
                    "kind": str(fact.get("kind", "creature")),
                    "name": str(fact.get("name", "")),
                    "attitude": str(fact.get("attitude", "unknown")),
                    "dx": fact.get("dx"),
                    "dy": fact.get("dy"),
                    "fixture_actor_id": str(fact.get("fixture_actor_id", "")),
                    "typeid": str(fact.get("typeid", "")),
                    "faction": str(fact.get("faction", "")),
                    "friendly": fact.get("friendly"),
                    "aggro_character": fact.get("aggro_character"),
                    # Preserve the native writhing-stalker lifecycle object
                    # verbatim.  It is emitted from monster::persistent_state,
                    # not inferred from planner text or cockpit history.
                    "writhing_stalker_state": dict(fact["writhing_stalker_state"])
                    if isinstance(fact.get("writhing_stalker_state"), Mapping) else {},
                })
        evidence = dict(self._read_evidence()) if self._read_evidence is not None else {}
        scheduler_trace = list(evidence.get("scheduler_trace", []))
        from process_performance import compact_status
        compact_log = {
            "performance": compact_status(evidence.get("performance"), run_id, self._binding_id),
            "receipt_count": int(evidence.get("receipt_count", 0) or 0),
            "latest_receipt": evidence.get("latest_receipt"),
            "first_divergence": evidence.get("first_divergence"),
            "contradictory_evidence": list(evidence.get("contradictory_evidence", [])),
            "latest_transition": evidence.get("latest_transition"),
            "actor_owners": list(evidence.get("actor_owners", [])),
            "persistence": evidence.get("persistence", "unavailable"),
            "evidence_refs": list(evidence.get("evidence_refs", [])),
            "scheduler_trace": scheduler_trace,
            "scheduler_trace_total": int(evidence.get("scheduler_trace_total", len(scheduler_trace)) or 0),
            "scheduler_trace_truncated": evidence.get("scheduler_trace_truncated") is True,
            "production_channel_observation": evidence.get(
                "production_channel_observation", {
                    "status": "unavailable", "eligible": False,
                    "records": [], "channels": [],
                    "issues": ["channel_observation_unavailable"],
                }
            ),
            "child_resources": evidence.get("child_resources", {}),
            "unsafe": evidence.get("unsafe") is True,
        }
        raw_actions = issuing_raw.get("valid_actions", [])
        action_details = [
            {
                "id": str(action.get("id", "")),
                "stable_id": str(action.get("stable_id", "")),
                "label": str(action.get("label", "")),
                "enabled": action.get("enabled") is True,
            }
            for action in raw_actions if isinstance(action, Mapping) and str(action.get("id", ""))
        ]
        result = {
            "observation_id": frame_id,
            "run_id": run_id,
            # The native surface identity is public transaction authority.  A
            # cockpit action cannot construct a frame-bound semantic request
            # without it, and it is not an input binding or renderer detail.
            "surface_id": str(issuing_raw.get("surface_id", "")),
            "observed_turn": turn,
            "game_turn": turn,
            "game_minutes": issuing_raw.get("game_minutes"),
            "avatar_moves": issuing_raw.get("avatar_moves"),
            # Keep the owner kind visible for legacy frames that carry a
            # surface id but predate a full top-owner descriptor.  The native
            # receipt remains the authority for their successor; this is only
            # a normalized public observation shape.
            "surface": {
                "family": "World" if str(issuing_raw.get("state", "")) == "world" else "Legacy",
                "kind": str(issuing_raw.get("state", "")),
            },
            "avatar": {"name": str(observation["avatar"].get("name", ""))},
            "visible_local": facts,
            "minimap": observation.get("minimap", {
                "schema": "caol-native-minimap-v1", "cells": facts,
            }),
            "overmap": observation.get("overmap", {
                "state": "unavailable", "provenance": "none",
                "recency": {"state": "unavailable"}, "cells": [],
            }),
            "visible_entities": entities,
            "visible_zones": observation.get("visible_zones", []),
            "advertised_actions": list(actions),
            "advertised_action_details": action_details,
            "compact_log": compact_log,
            "expected_postcondition": "matching_native_receipt_and_fresh_observation",
            "evidence_effect": "native_transition_receipt_persisted",
        }
        if issuing_raw.get("state") == "activity_distraction" and \
                ( issuing_raw.get("provenance") == "native_activity_distraction_query" or
                  issuing_raw.get("producer") == "activity_distraction_query" ):
            result["active_interruption"] = {
                "id": frame_id,
                "type": str( issuing_raw.get( "activity_type", "" ) ),
                "owner": "native_activity_distraction_query",
            }
        current_public_state = {
            "observation_id": frame_id,
            "game_minutes": result.get("game_minutes"),
            "handles": sorted(
                [str(item["handle"]) for item in facts] +
                [str(item["handle"]) for item in entities]
            ),
            "receipt_count": compact_log["receipt_count"],
            "latest_transition": compact_log["latest_transition"],
        }
        if self._last_public_state is None:
            result["delta"] = {"kind": "full"}
        else:
            prior_handles = set(self._last_public_state["handles"])
            current_handles = set(current_public_state["handles"])
            result["delta"] = {
                "kind": "change",
                "game_minutes": {
                    "before": self._last_public_state.get("game_minutes"),
                    "after": current_public_state.get("game_minutes"),
                },
                "added_handles": sorted(current_handles - prior_handles),
                "removed_handles": sorted(prior_handles - current_handles),
                "new_receipts": max(
                    0, compact_log["receipt_count"] -
                    int(self._last_public_state.get("receipt_count", 0) or 0)
                ),
                "latest_transition": compact_log["latest_transition"],
            }
        continuation_update = self._resolve_continuation_on_frame(
            issuing_raw, current_public_state,
        )
        if self._state != "active":
            raise ValueError("live session is finished")
        if continuation_update is not None:
            result["continuation"] = continuation_update
            continuation = self._continuation
            if isinstance( continuation, Mapping ) and \
                    continuation.get( "observation_id" ) == frame_id:
                result["continuation"] = {
                    **continuation_update,
                    "expected_signal": continuation["expected_signal"],
                    "bound": {
                        key: continuation[key] for key in (
                            "basis", "source", "unit", "start", "maximum", "progress_required",
                        )
                    },
                }
        self._last_public_state = current_public_state
        previous_record = self._observations.get(frame_id, {})
        self._observations[frame_id] = {
            "macro_stop_decision": previous_record.get("macro_stop_decision") is True and not previous_record.get("used"),
            "run_id": run_id, "actions": set(actions),
            "action_stable_ids": {
                str(action["id"]): {str(candidate["stable_id"]) for candidate in action_details
                                    if candidate["id"] == action["id"] and candidate["stable_id"] and
                                    candidate["stable_id"] != candidate["id"]}
                for action in action_details
            },
            "handles": {str(fact["handle"]) for fact in facts + entities}, "used": False,
            "public_state": result,
            # Keep this native frame private.  An activity interruption may
            # close before game.act runs; its issuing frame remains the only
            # authority for the advertised recovery input.
            "issuing_frame": issuing_raw,
            "native_interruption": issuing_raw.get("provenance") in {
                "native_activity_distraction_query", "native_semantic_ui_trace",
            },
        }
        self._transcript.append({"kind": "observation", "value": result})
        return result

    def _resolve_continuation_on_frame(
        self, raw_frame: Mapping[str, Any], public_state: Mapping[str, Any],
    ) -> Optional[Dict[str, Any]]:
        """Resolve an asynchronous wait only after its later native completion frame."""
        continuation = self._continuation
        if continuation is None or continuation.get("phase") != "awaiting_native_completion":
            return None
        frame_id = str(raw_frame.get("frame_id", ""))
        if frame_id == str(continuation.get("activity_frame_id", "")) or \
                str(raw_frame.get("state", "")) == "wait_activity":
            continuation.pop("post_activity_recovery_pending", None)
            return {"state": "awaiting_native_completion"}
        if raw_frame.get("provenance") in {
                "native_activity_distraction_query", "native_semantic_ui_trace",
        } or ( raw_frame.get("state") == "activity_distraction" and
               raw_frame.get("producer") == "activity_distraction_query" ):
            continuation["observation_id"] = frame_id
            return {"state": "awaiting_native_completion"}
        if str(raw_frame.get("state", "")) not in {"world", "wait_activity_complete"}:
            return {"state": "awaiting_native_completion"}
        after = self._signal_value(public_state, continuation["expected_signal"])
        before = float(continuation["start"])
        if str(raw_frame.get("state", "")) == "wait_activity_complete" and after == before:
            # This is only the native completion marker.  A one-minute wait
            # may expose it before the world frame records the elapsed minute;
            # retain the transaction and let that following world frame prove
            # or disprove progress.
            continuation["observation_id"] = frame_id
            return {"state": "awaiting_native_completion"}
        if str(raw_frame.get("state", "")) == "world" and after == before and \
                continuation.get("activity_frame_id") and \
                not continuation.get("post_activity_world_frame_id"):
            # Some native wait paths return straight from an activity frame to
            # a same-minute world frame, without publishing the separate
            # completion marker.  That world frame is the completion bridge,
            # not proof that the just-dispatched duration failed.  Retain the
            # transaction for this one frame only; a later same-minute world
            # result still reaches the normal fail-closed no-progress guard.
            continuation["post_activity_world_frame_id"] = frame_id
            continuation["observation_id"] = frame_id
            return {"state": "awaiting_native_completion"}
        if continuation.get("post_activity_recovery_pending") is True and \
                str(raw_frame.get("state", "")) == "world" and after == before:
            # IGNORE can return directly to a world frame before the selected
            # duration begins.  That same-minute frame proves only recovery of
            # the native interruption, not failed wait progress.  Retain the
            # bound transaction so the next exact world primitive can start a
            # fresh native wait rather than manufacturing no-progress.
            continuation.pop("post_activity_recovery_pending", None)
            continuation["observation_id"] = frame_id
            return {"state": "awaiting_native_completion"}
        self._continuation = None
        if after is None:
            self._fail_operation("continuation_completion_signal_missing", {
                "expected_signal": continuation["expected_signal"],
                "unused_authority": "revoked",
            })
            raise ValueError("continuation_completion_signal_missing")
        # A public bound permits the advertised action to consume its declared
        # maximum exactly.  Only progress beyond that evidence-derived span is
        # an exhaustion; equality is the ordinary completion boundary from
        # which a fresh observation may authorize an independent continuation.
        if after > before + float(continuation["maximum"]):
            self._fail_operation("derived_bound_exhausted", {
                "expected_signal": continuation["expected_signal"],
                "observed": after, "bound": continuation,
                "unused_authority": "none",
            })
            raise ValueError("derived_bound_exhausted")
        if continuation["progress_required"] and after == before:
            self._fail_operation("proved_no_progress", {
                "expected_signal": continuation["expected_signal"],
                "before": before, "after": after,
                "unused_authority": "revoked",
            })
            raise ValueError("proved_no_progress")
        self._transcript.append({
            "kind": "continuation_completion", "value": {
                "expected_signal": continuation["expected_signal"],
                "before": before, "after": after,
            },
        })
        return {"state": "completed", "before": before, "after": after}

    def status(self) -> Dict[str, Any]:
        status = {
            "run_id": self._run_id,
            "binding_id": self._binding_id,
            "state": self._state,
            "continuation": dict(self._continuation or {}),
            "final": self._final_report,
            "last_failure": self._last_failure,
            "operation": self._operation_projection(self._last_public_state),
        }
        return status

    def continue_session(
        self, *, observation_id: str, expected_signal: str, bound: Mapping[str, Any],
    ) -> Dict[str, Any]:
        if self._state != "active":
            return {"ok": False, "error": "live_session_finished", "final": self._final_report}
        if self._causal_boundary_precondition is not None:
            boundary = self._causal_boundary_precondition()
            if boundary.get("status") == "matched":
                return {
                    "ok": False,
                    "error": "causal_boundary_reached",
                    "causal_boundary": dict(boundary),
                    "next_action": "run.finish",
                }
        if not self._binding_matches():
            return self._fail_operation("binding_drift", {"unused_authority": "revoked"})
        observed = self._observations.get(str(observation_id))
        if observed is None or observed["used"]:
            return {"ok": False, "error": "unknown_or_stale_observation"}
        if observed["public_state"].get("compact_log", {}).get("unsafe") is True:
            return self._fail_operation("unsafe_divergence", {
                "first_divergence": observed["public_state"]["compact_log"].get(
                    "first_divergence"
                ),
                "unused_authority": "revoked",
            })
        basis = str(bound.get("basis", "")).strip()
        source = str(bound.get("source", "")).strip()
        unit = str(bound.get("unit", "")).strip()
        supplied_start = bound.get("start")
        maximum = bound.get("maximum")
        progress_required = bound.get("progress_required", False)
        if basis not in _BOUND_BASES or not source or not unit or \
                (supplied_start is not None and (
                    isinstance(supplied_start, bool) or
                    not isinstance(supplied_start, (int, float))
                )) or \
                isinstance(maximum, bool) or not isinstance(maximum, (int, float)) or maximum <= 0 or \
                not isinstance(progress_required, bool):
            return {"ok": False, "error": "invalid_evidence_derived_bound"}
        signal = str(expected_signal).strip()
        current = self._signal_value(observed["public_state"], signal)
        if current is None:
            return {"ok": False, "error": "current_signal_is_unavailable"}
        # The observation is the only authority for a new continuation's
        # origin.  A caller may echo it to make its request auditable, but it
        # may not manufacture a different start from an earlier frame.
        if supplied_start is not None and current != float(supplied_start):
            return {"ok": False, "error": "bound_start_does_not_match_current_signal"}
        start = current
        if current >= start + float(maximum):
            return self._fail_operation("derived_bound_exhausted", {
                "expected_signal": signal, "bound": dict(bound),
                "unused_authority": "none",
            })
        prior_continuation = self._continuation
        self._continuation = {
            "run_id": observed["run_id"],
            "observation_id": str(observation_id),
            "expected_signal": signal,
            "basis": basis,
            "source": source,
            "unit": unit,
            "start": float(start),
            "maximum": float(maximum),
            "progress_required": progress_required,
            "pre_wait_observation_id": str(observation_id),
            "pre_wait_game_minutes": float(start),
        }
        if isinstance(prior_continuation, Mapping) and \
                prior_continuation.get("run_id") == observed["run_id"]:
            # A fresh menu frame needs a renewed one-use observation authority,
            # but remains within the same native wait transaction.  Preserve
            # the private phase so an immediate native interruption can still
            # terminate that transaction rather than being flattened into a
            # generic continuation.
            for key in ("phase", "activity_frame_id"):
                if key in prior_continuation:
                    self._continuation[key] = prior_continuation[key]
            # Menu frames renew the one-use action authority but cannot
            # replace the source-bound time from which this wait began.
            for key in ("pre_wait_observation_id", "pre_wait_game_minutes"):
                if key in prior_continuation:
                    self._continuation[key] = prior_continuation[key]
        # A post-interruption World frame republishes the retained operation,
        # but does not itself restart it.  The matching run.continue request is
        # the one-use authority that permits the native wait to resume.
        self._continuation["resumed_observation_id"] = str( observation_id )
        event = {"kind": "continuation", "value": dict(self._continuation)}
        self._transcript.append(event)
        return {"ok": True, "result": dict(self._continuation), "state": "active"}

    def keep_watch(self, request: Mapping[str, Any]) -> Dict[str, Any]:
        """Run one classified-safe wait recipe without granting it new input authority.

        The recipe is deliberately made from advertised primitive actions.  Either
        the master or recipe off switch performs no action, and a frame that does
        not carry a native, explicit keep-watch classification stops this macro
        and returns the native decision to the player rather than guessing.
        """
        master_enabled = request.get("master_enabled", True)
        if master_enabled is not True:
            result = {"ok": False, "error": "keep_watch_master_disabled_use_primitive_actions"}
            self._transcript.append({"kind": "keep_watch_off", "switch": "master_enabled",
                                     "result": result})
            return result
        enabled = request.get("enabled")
        if enabled is not True:
            result = {"ok": False, "error": "keep_watch_disabled_use_primitive_actions"}
            self._transcript.append({"kind": "keep_watch_off", "switch": "enabled",
                                     "result": result})
            return result
        danger_handling = str(request.get(
            "danger_handling", "handle_classified_non_dangerous",
        ))
        if danger_handling not in _DANGER_HANDLING_MODES:
            return {"ok": False, "error": "invalid_danger_handling"}
        if danger_handling == "stop_on_interruption":
            return self.raw_wait(request)
        target = request.get("target_game_minutes")
        target_delta = request.get("target_delta_game_minutes")
        bound = request.get("bound")
        recipe = request.get("recipe")
        if (target is None) == (target_delta is None) or \
                ( target is not None and (isinstance(target, bool) or not isinstance(target, (int, float))) ) or \
                ( target_delta is not None and (isinstance(target_delta, bool) or not isinstance(target_delta, (int, float)) or target_delta <= 0) ) or \
                not isinstance(bound, Mapping) or isinstance(recipe, (str, bytes)) or \
                not isinstance(recipe, list) or not recipe:
            return {"ok": False, "error": "invalid_keep_watch_recipe"}
        normalized_recipe = []
        for entry in recipe:
            if isinstance(entry, str) and entry.strip():
                normalized_recipe.append({"action_id": entry.strip()})
            elif isinstance(entry, Mapping) and set(entry) == {"action_id", "stable_id", "label"} and \
                    entry.get("action_id") == "menu.choose" and \
                    all(isinstance(entry.get(key), str) and entry[key] for key in ("stable_id", "label")):
                normalized_recipe.append(dict(entry))
            else:
                return {"ok": False, "error": "invalid_keep_watch_recipe"}
        maximum = bound.get("maximum")
        if isinstance(maximum, bool) or not isinstance(maximum, (int, float)) or maximum <= 0:
            return {"ok": False, "error": "invalid_evidence_derived_bound"}

        try:
            observed = self.observe()
        except ValueError as exc:
            return {"ok": False, "error": str(exc)}
        start = self._signal_value(observed, "game_minutes")
        if target is None and start is not None:
            target = float(start) + float(target_delta)
        if start is None or target <= start or target > start + float(maximum):
            return {"ok": False, "error": "keep_watch_target_outside_derived_bound"}
        maximum_terminal_game_minutes = float(start) + float(maximum)
        recipe_index = 0
        last_game_minutes = float(start)
        tool_round_trips = 0
        safety_frames = 0
        handled_interruptions = self.archive.sequence() if self.archive is not None else []
        rejected_owners: set[tuple[str, str]] = set()
        refreshed_distraction_rejection = False

        def refresh_rejected_distraction(outcome, old_observation, old_raw, action_id):
            """Reobserve once after an authenticated rejection, never replay it."""
            nonlocal refreshed_distraction_rejection
            receipt = outcome.get("receipt") if isinstance(outcome, Mapping) else None
            native = receipt.get("native_receipt") if isinstance(receipt, Mapping) else None
            if refreshed_distraction_rejection or outcome.get("error") != "native_action_rejected" or \
                    not isinstance(native, Mapping) or native.get("accepted") is not False or \
                    native.get("rejection_reason") != "wrong_surface" or \
                    not self._native_receipt_run_matches(native, str(old_observation.get("run_id", "")),
                                                         surface_owned=True) or \
                    native.get("requested_frame_id") != old_observation.get("observation_id") or \
                    native.get("requested_surface_id") != old_raw.get("surface_id") or \
                    native.get("action_id") != action_id:
                return None
            refreshed_distraction_rejection = True
            try:
                fresh = self.observe()
            except ValueError:
                return None
            if fresh.get("run_id") != old_observation.get("run_id") or \
                    fresh.get("observation_id") == old_observation.get("observation_id"):
                return None
            fresh_record = self._observations.get(str(fresh.get("observation_id", "")), {})
            fresh_raw = fresh_record.get("issuing_frame", {}) if isinstance(fresh_record, Mapping) else {}
            if not (self._semantic_damage_ignore_choice(fresh_raw) or
                    self._semantic_activity_ignore_choice(fresh_raw)):
                return None
            if self._semantic_distraction_condition(fresh_raw)[0] == "unknown_activity_distraction":
                return None
            handled_interruptions.append({
                "decision": "refresh_rejected_distraction_owner",
                "observation_id": old_observation.get("observation_id", ""),
                "fresh_observation_id": fresh.get("observation_id", ""),
                "rejected_native_receipt": dict(native),
            })
            return fresh

        def interrupt(reason: str, detail: Mapping[str, Any]) -> Dict[str, Any]:
            current = self._signal_value(observed, "game_minutes")
            return self._interrupt_macro(reason, observed, {
                **dict(detail), "target_game_minutes": target, "start_game_minutes": start,
                "partial_progress": None if current is None else current - start,
                "last_observed_game_minutes": last_game_minutes,
                "native_action_count": tool_round_trips, "danger_handling": danger_handling,
                "handled_interruptions": handled_interruptions if isinstance(handled_interruptions, ArchiveSequence) else list(handled_interruptions),
            })

        while True:
            if self._state != "active":
                return {"ok": False, "error": "live_session_finished", "final": self._final_report}
            observed_current = self._signal_value(observed, "game_minutes")
            current = observed_current
            if current is None:
                current = last_game_minutes
            else:
                last_game_minutes = float(current)
            if current is not None and current > maximum_terminal_game_minutes:
                return self._fail_operation("target_crossed", {
                    "target_game_minutes": target,
                    "observed_game_minutes": current,
                    "maximum_terminal_game_minutes": maximum_terminal_game_minutes,
                    "unused_authority": "revoked",
                })
            if current is not None and current >= float(target):
                # The wait's progress obligation ends here. A subsequent menu
                # action (for example chat) need not advance the game clock.
                self._continuation = None
                overshoot = current - float(target)
                result = {
                    "stop_reason": "target_reached" if current == float(target) else "target_reached_within_bound",
                    "terminal_observation": observed,
                    "start_game_minutes": start,
                    "target_game_minutes": target,
                    "terminal_game_minutes": current,
                    "target_overshoot_game_minutes": overshoot,
                    "derived_bound": dict(bound),
                    "native_action_count": tool_round_trips,
                    "model_round_trips": 1,
                    "tool_round_trips": tool_round_trips,
                    "safety_frame_count": safety_frames,
                    "danger_handling": danger_handling,
                    "handled_interruptions": handled_interruptions,
                }
                self._transcript.append({"kind": "keep_watch", "result": result})
                return {"ok": True, "result": result}
            cancelled = self._cancel_result("not_dispatched", native_action_count=tool_round_trips,
                                            terminal_game_minutes=current)
            if cancelled is not None:
                return cancelled
            operation_state, collection = self._collect_wait_operation(observed)
            if operation_state == "unknown":
                return self._fail_operation("native_operation_outcome_unknown", {
                    "operation": self._operation_projection(observed),
                    "unused_authority": "revoked",
                })
            if operation_state == "running":
                if self._await_native_completion is None:
                    return self._fail_operation("native_wait_completion_unavailable", {
                        "operation": self._operation_projection(observed),
                        "unused_authority": "revoked",
                    })
                try:
                    self._await_native_completion(str(collection["activity_frame_id"]))
                    observed = self.observe()
                except ValueError as exc:
                    if str(exc) == "player_cancelled":
                        return self._cancel_result("unknown") or self._fail_operation(
                            "native_wait_completion_unavailable", {"detail": str(exc)}
                        )
                    return self._fail_operation("native_wait_completion_unavailable", {
                        "detail": str(exc), "operation": self._operation_projection(observed),
                        "unused_authority": "revoked",
                    })
                continue
            if operation_state == "completed":
                self._active_operation = None
            # A decision is deliberately left to the existing native safety
            # handling immediately below.  The operation records the blocker;
            # it does not turn a recognized safe recovery into an automatic
            # macro stop or a repeat of the accepted duration action.
            record = self._observations.get(str(observed.get("observation_id", "")))
            raw = record.get("issuing_frame") if isinstance(record, Mapping) else None
            recipe_entry = normalized_recipe[recipe_index % len(normalized_recipe)]
            surface_actions = raw.get("valid_actions") if isinstance(raw, Mapping) else None
            if isinstance(surface_actions, list) and any(isinstance(item, Mapping) for item in surface_actions):
                semantic_prompt_ignore = self._semantic_damage_ignore_choice(raw)
                if semantic_prompt_ignore is not None:
                    interruption_classification, ordinary, distraction_type = \
                        self._semantic_distraction_condition(raw)
                    if not ordinary and danger_handling != "ignore_danger_and_interruptions":
                        return interrupt("keep_watch_unsafe_condition", {
                            "classification": interruption_classification,
                            "distraction_type": distraction_type,
                            "observation_id": observed.get("observation_id", ""),
                            "unused_authority": "revoked",
                        })
                    action_id, stable_id = semantic_prompt_ignore
                    outcome = self.act(
                        observation_id=str(observed["observation_id"]), action_id=action_id,
                        stable_id=stable_id,
                    )
                    tool_round_trips += 1
                    if outcome.get("ok") is not True:
                        fresh = refresh_rejected_distraction(outcome, observed, raw, action_id)
                        if fresh is not None:
                            observed = dict(fresh)
                            continue
                        return outcome
                    handled_interruptions.append({
                        "classification": interruption_classification,
                        "distraction_type": distraction_type,
                        "decision": "ignore_clear_activity_distraction" if ordinary else
                                    "ignore_explicit_activity_distraction",
                        "observation_id": observed.get("observation_id", ""),
                        "action_id": action_id,
                        "stable_id": stable_id,
                    })
                    next_observation = outcome.get("observation")
                    observed = dict(next_observation) if isinstance(
                        next_observation, Mapping
                    ) else self.observe()
                    continue
                semantic_activity_ignore = self._semantic_activity_ignore_choice(raw)
                if semantic_activity_ignore is not None:
                    interruption_classification, ordinary, distraction_type = \
                        self._semantic_distraction_condition(raw)
                    if not ordinary and danger_handling != "ignore_danger_and_interruptions":
                        return interrupt("keep_watch_unsafe_condition", {
                            "classification": interruption_classification,
                            "distraction_type": distraction_type,
                            "observation_id": observed.get("observation_id", ""),
                            "unused_authority": "revoked",
                        })
                    action_id, stable_id = semantic_activity_ignore
                    outcome = self.act(
                        observation_id=str(observed["observation_id"]), action_id=action_id,
                        stable_id=stable_id,
                    )
                    tool_round_trips += 1
                    if outcome.get("ok") is not True:
                        fresh = refresh_rejected_distraction(outcome, observed, raw, action_id)
                        if fresh is not None:
                            observed = dict(fresh)
                            continue
                        return outcome
                    handled_interruptions.append({
                        "classification": interruption_classification,
                        "distraction_type": distraction_type,
                        "decision": "ignore_clear_activity_distraction" if ordinary else
                                    "ignore_explicit_activity_distraction",
                        "observation_id": observed.get("observation_id", ""),
                        "action_id": action_id,
                    })
                    next_observation = outcome.get("observation")
                    observed = dict(next_observation) if isinstance(
                        next_observation, Mapping
                    ) else self.observe()
                    continue
                semantic_wait_choice = self._semantic_wait_menu_choice(
                    raw, normalized_recipe,
                    maximum_duration_game_minutes=max(0.0, float(target) - float(current)),
                )
                if semantic_wait_choice is not None:
                    action_id, stable_id = semantic_wait_choice
                    outcome = self.act(
                        observation_id=str(observed["observation_id"]), action_id=action_id,
                        stable_id=stable_id,
                    )
                    tool_round_trips += 1
                    if outcome.get("ok") is not True:
                        receipt = outcome.get("receipt")
                        native_receipt = receipt.get("native_receipt") if isinstance(
                            receipt, Mapping
                        ) else None
                        if outcome.get("error") == "native_action_rejected" and isinstance(
                                native_receipt, Mapping
                        ) and native_receipt.get("rejection_reason") == "wrong_surface":
                            # A duration owner may retire after its parent menu
                            # completes.  Re-observe the native surface and
                            # restart selection from that exact owner; never
                            # carry the stale frame or advance the recipe.
                            rejected_owners.add((str(observed.get("surface_id", "")),
                                                 str(observed.get("frame_id", observed.get("observation_id", "")))))
                            try:
                                observed = self.observe()
                                owner = (str(observed.get("surface_id", "")),
                                         str(observed.get("frame_id", observed.get("observation_id", ""))))
                                if owner in rejected_owners:
                                    return self._fail_operation("keep_watch_rejected_owner_unchanged", {
                                        "surface_id": owner[0], "frame_id": owner[1],
                                        "action_id": action_id, "unused_authority": "revoked",
                                    })
                            except ValueError as exc:
                                return self._fail_operation(
                                    "keep_watch_fresh_owner_recovery_unavailable", {
                                        "detail": str(exc), "unused_authority": "revoked",
                                    }
                                )
                            continue
                        return outcome
                    if action_id != "menu.choose":
                        # A duration can be exposed as a direct semantic
                        # action on the menu owner.  It consumes the matching
                        # recipe primitive just as the non-semantic branch
                        # does; retaining its cursor would try that expired
                        # duration again on the successor World surface.
                        matching_index = next((
                            index for index, entry in enumerate(normalized_recipe)
                            if entry["action_id"] == action_id
                        ), None)
                        recipe_index = 0 if matching_index is None else (
                            matching_index + 1
                        ) % len(normalized_recipe)
                    # Choosing the native "Wait a while" parent can report a
                    # transient World frame before its duration descriptor is
                    # emitted.  This is after an accepted native dispatch,
                    # not an authority-free retry: obtain the fresh owner so
                    # the next recipe primitive is checked against that owner.
                    next_observation = outcome.get("observation")
                    if action_id.startswith("wait.") and isinstance(next_observation, Mapping):
                        # An accepted duration may still be running without a
                        # World view. Collect that operation on the next loop;
                        # do not demand an avatar or dispatch the wait again.
                        observed = dict(next_observation)
                    else:
                        observed = self.observe()
                    continue
                if recipe_entry["action_id"] != "menu.choose":
                    # The initial semantic world owner is already the exact
                    # authority for its primitive action.  Consume it before
                    # asking for the successor; re-observing here would lose
                    # this one-shot descriptor and force a legacy fallback.
                    primitive = recipe_entry["action_id"]
                    matches = [item for item in surface_actions if isinstance(item, Mapping) and
                               item.get("enabled") is True and item.get("id") == primitive]
                    if len(matches) == 1:
                        outcome = self.act(observation_id=str(observed["observation_id"]),
                                           action_id=primitive,
                                           stable_id=str(matches[0].get("stable_id", "")) or None)
                        tool_round_trips += 1
                        # A native wait menu can advance between its emitted
                        # descriptor and dispatch.  Recover only a rejected
                        # stale surface by obtaining the new native owner and
                        # proving that it still declares this exact primitive.
                        # Any different, missing, disabled, or ambiguous
                        # declaration remains a fail-closed contract change.
                        while outcome.get("ok") is not True and \
                                outcome.get("error") == "native_action_rejected" and \
                                outcome.get("receipt", {}).get("native_receipt", {}).get(
                                    "rejection_reason"
                                ) == "wrong_surface":
                            rejected_owners.add((str(observed.get("surface_id", "")),
                                                 str(observed.get("frame_id", observed.get("observation_id", "")))))
                            try:
                                observed = self.observe()
                                owner = (str(observed.get("surface_id", "")),
                                         str(observed.get("frame_id", observed.get("observation_id", ""))))
                                if owner in rejected_owners:
                                    return self._fail_operation("keep_watch_rejected_owner_unchanged", {
                                        "surface_id": owner[0], "frame_id": owner[1],
                                        "action_id": primitive, "unused_authority": "revoked",
                                    })
                            except ValueError as exc:
                                return self._fail_operation("keep_watch_stale_action_recovery_unavailable", {
                                    "detail": str(exc), "action_id": primitive,
                                    "unused_authority": "revoked",
                                })
                            fresh_record = self._observations.get(
                                str(observed.get("observation_id", ""))
                            )
                            fresh_raw = fresh_record.get("issuing_frame") if isinstance(
                                fresh_record, Mapping
                            ) else None
                            fresh_actions = fresh_raw.get("valid_actions") if isinstance(
                                fresh_raw, Mapping
                            ) else None
                            fresh_matches = [item for item in fresh_actions if isinstance(item, Mapping) and
                                             item.get("enabled") is True and item.get("id") == primitive] \
                                            if isinstance(fresh_actions, list) else []
                            if len(fresh_matches) != 1:
                                return self._fail_operation("keep_watch_stale_action_declaration_changed", {
                                    "action_id": primitive,
                                    "observation_id": observed.get("observation_id", ""),
                                    "match_count": len(fresh_matches),
                                    "unused_authority": "revoked",
                                })
                            outcome = self.act(
                                observation_id=str(observed["observation_id"]), action_id=primitive,
                                stable_id=str(fresh_matches[0].get("stable_id", "")) or None,
                            )
                            tool_round_trips += 1
                        if outcome.get("ok") is not True:
                            return outcome
                        recipe_index += 1
                        next_observation = outcome.get("observation")
                        if primitive == "world.pause" and isinstance(next_observation, Mapping):
                            before_turn = self._native_turn(observed)
                            after_turn = self._native_turn(next_observation)
                            before_moves = observed.get("avatar_moves")
                            after_moves = next_observation.get("avatar_moves")
                            progressed = ((before_turn is not None and after_turn is not None and
                                           after_turn > before_turn) or
                                          (type(before_moves) is int and type(after_moves) is int and
                                           after_moves < before_moves))
                            if not progressed:
                                return self._fail_operation("keep_watch_pause_progress_unproved", {
                                    "action_id": primitive, "before_turn": before_turn,
                                    "after_turn": after_turn, "before_moves": before_moves,
                                    "after_moves": after_moves, "native_action_count": tool_round_trips,
                                    "unused_authority": "revoked",
                                })
                        observed = dict(next_observation) if isinstance(next_observation, Mapping) else self.observe()
                        continue
                    # A descriptor is an immutable action owner.  Without an
                    # advertised primitive it cannot synchronously advance to
                    # a concrete child: re-observing this same owner would
                    # spin forever without ever submitting a native request.
                    return interrupt("keep_watch_recipe_action_not_advertised", {
                        "observation_id": observed.get("observation_id", ""),
                        "state": str(raw.get("state", "")),
                        "action_id": primitive,
                        "advertised_actions": sorted(
                            str(item.get("id", "")) for item in surface_actions
                            if isinstance(item, Mapping) and item.get("enabled") is True
                        ),
                        "recipe_cursor": recipe_index,
                        "unused_authority": "revoked",
                    })
                matches = [item for item in surface_actions if isinstance(item, Mapping) and
                           item.get("enabled") is True and item.get("id") == "menu.choose" and
                           item.get("stable_id") == recipe_entry["stable_id"] and
                           item.get("label") == recipe_entry["label"]]
                if not any(isinstance(item, Mapping) and item.get("id") == "menu.choose"
                           for item in surface_actions):
                    return interrupt("keep_watch_menu_choice_not_advertised", {
                        "observation_id": observed.get("observation_id", ""),
                        "stable_id": recipe_entry["stable_id"], "label": recipe_entry["label"],
                        "match_count": 0,
                        "unused_authority": "revoked",
                    })
                if len(matches) != 1:
                    return interrupt("keep_watch_menu_choice_not_advertised", {
                        "observation_id": observed.get("observation_id", ""),
                        "stable_id": recipe_entry["stable_id"], "label": recipe_entry["label"],
                        "match_count": len(matches), "unused_authority": "revoked",
                    })
                outcome = self.act(observation_id=str(observed["observation_id"]),
                                   action_id="menu.choose", stable_id=recipe_entry["stable_id"])
                tool_round_trips += 1
                if outcome.get("ok") is not True:
                    return outcome
                recipe_index += 1
                next_observation = outcome.get("observation")
                observed = dict(next_observation) if isinstance(next_observation, Mapping) else self.observe()
                continue
            safety = raw.get("keep_watch_safety") if isinstance(raw, Mapping) else None
            if not isinstance(safety, Mapping):
                return interrupt("keep_watch_unknown_safety_frame", {
                    "observation_id": observed.get("observation_id", ""),
                    "unused_authority": "revoked",
                })
            typed_ordinary_distraction = False
            if isinstance(raw, Mapping) and raw.get("state") == "activity_distraction" and \
                    raw.get("producer") == "activity_distraction_query":
                native_type = str(raw.get("activity_type", ""))
                native_classification, ordinary = self._activity_distraction_condition(native_type)
                if not ordinary and danger_handling != "ignore_danger_and_interruptions":
                    return interrupt("keep_watch_unsafe_condition", {
                        "classification": native_classification,
                        "distraction_type": native_type,
                        "observation_id": observed.get("observation_id", ""),
                        "unused_authority": "revoked",
                    })
                # The native safety monster/danger flags cover any visible
                # creature/hostile within SEEX, not the activity's near-hostile
                # distraction gate. A current typed query owns that decision;
                # its next native successor is classified afresh. Preserve a
                # popup bridge's exact recovery, and never mask HP loss.
                typed_ordinary_distraction = (ordinary and safety.get("damage") is not True and
                                              safety.get("classification") not in
                                              _KEEP_WATCH_SAFE_CLASSIFICATIONS)
            recipe_index_before_action = recipe_index
            handled_interruptions_before_action = len(handled_interruptions)
            classification = ("damage_detected" if safety.get("damage") is True else
                              "clear" if typed_ordinary_distraction else
                              str(safety.get("classification", "")))
            if safety.get("damage") is True or (
                    not typed_ordinary_distraction and
                    (safety.get("monster") is True or safety.get("danger") is True)):
                if danger_handling != "ignore_danger_and_interruptions":
                    return interrupt("keep_watch_unsafe_condition", {
                        "classification": classification,
                        "unused_authority": "revoked",
                    })
                handled_interruptions.append({
                    "classification": classification,
                    "decision": "continue_wait",
                    "observation_id": observed.get("observation_id", ""),
                })
                classification = "clear"
            safety_frames += 1
            if classification == "clear":
                if observed_current is None:
                    return self._fail_operation("keep_watch_progress_signal_missing", {
                        "unused_authority": "revoked",
                    })
                state = str(raw.get("state", "")) if isinstance(raw, Mapping) else ""
                advertised = record.get("actions") if isinstance(record, Mapping) else None
                if not isinstance(advertised, set):
                    return self._fail_operation("keep_watch_advertised_actions_missing", {
                        "observation_id": observed.get("observation_id", ""),
                        "unused_authority": "revoked",
                    })
                if state == "wait_mode_choice":
                    # The native wait chooser is a fresh frame between the
                    # primitive ``world.wait`` action and the recipe's chosen
                    # duration.  Dispatch only the action this exact frame
                    # advertises; never carry a prior recipe action or input
                    # into this native menu.
                    action_id = "wait.duration_menu"
                elif state == "wait_duration_choice":
                    # A prior primitive transaction can leave the duration
                    # chooser open before Keep watch receives its first
                    # observation.  The cursor then still names the earlier
                    # world action, which this frame must never re-dispatch.
                    # Select only one duration action that both the recipe
                    # authorizes and this exact native frame advertises.
                    duration_actions = sorted({
                        entry["action_id"] for entry in normalized_recipe if entry["action_id"] in advertised
                    })
                    if len(duration_actions) != 1:
                        return interrupt("keep_watch_recipe_action_not_advertised", {
                            "observation_id": observed.get("observation_id", ""),
                            "state": state,
                            "action_id": (
                                duration_actions[0] if len(duration_actions) == 1 else ""
                            ),
                            "advertised_actions": sorted(advertised),
                            "recipe_actions": [entry["action_id"] for entry in normalized_recipe],
                            "duration_action_resolution": (
                                "absent" if not duration_actions else "ambiguous"
                            ),
                            "recipe_cursor": recipe_index,
                            "unused_authority": "revoked",
                        })
                    action_id = duration_actions[0]
                    recipe_index = (next(index for index, entry in enumerate(normalized_recipe)
                                         if entry["action_id"] == action_id) + 1) % len(normalized_recipe)
                elif state == "activity_distraction" and \
                        raw.get("producer") == "activity_distraction_query" and \
                        "activity.ignore" in advertised:
                    # The native owner has classified this interruption clear,
                    # but its activity query is a fresh input frame.  It must
                    # never inherit the pre-interruption wait recipe: ignore
                    # only this exact, currently advertised distraction and
                    # then let its resumed wait reach a fresh completion
                    # frame.
                    action_id = "activity.ignore"
                    handled_interruptions.append({
                        "classification": classification,
                        "decision": "ignore_clear_activity_distraction",
                        "observation_id": observed.get("observation_id", ""),
                        "action_id": action_id,
                    })
                else:
                    action_id = recipe_entry["action_id"]
                    recipe_index += 1
                if action_id not in advertised:
                    return interrupt("keep_watch_recipe_action_not_advertised", {
                        "observation_id": observed.get("observation_id", ""),
                        "state": state,
                        "action_id": action_id,
                        "advertised_actions": sorted(advertised),
                        "recipe_cursor": recipe_index,
                        "unused_authority": "revoked",
                    })
                recovery = None
            elif classification in _KEEP_WATCH_SAFE_CLASSIFICATIONS:
                action_id = str(safety.get("action_id", "")).strip()
                recovery = safety.get("recovery")
                if not action_id or not isinstance(recovery, Mapping):
                    return interrupt("keep_watch_safe_interruption_unbound", {
                        "classification": classification, "unused_authority": "revoked",
                    })
            else:
                return interrupt("keep_watch_meaningful_or_unknown_event", {
                    "classification": classification, "unused_authority": "revoked",
                })
            if observed_current is None:
                # A run-bound safe semantic UI frame interrupts an already
                # authorized native wait.  It has no independent progress
                # signal, so acknowledge its declared recovery without
                # replacing the pending wait continuation.
                outcome = self.act(
                    observation_id=str(observed["observation_id"]), action_id=action_id,
                    recovery=recovery if isinstance(recovery, Mapping) else None,
                )
                tool_round_trips += 1
                if outcome.get("ok") is not True:
                    if outcome.get("error") == "stale_observation":
                        # The native owner rejected this observation before
                        # dispatch, so neither its recipe cursor nor any
                        # interruption decision may survive.  Re-observe and
                        # classify the currently live frame; never retry the
                        # stale action or inherit its recipe authority.
                        recipe_index = recipe_index_before_action
                        del handled_interruptions[handled_interruptions_before_action:]
                        try:
                            observed = self.observe()
                        except ValueError as exc:
                            return {"ok": False, "error": str(exc)}
                        continue
                    return outcome
                next_observation = outcome.get("observation")
                if isinstance(next_observation, Mapping):
                    observed = dict(next_observation)
                    continue
                try:
                    observed = self.observe()
                except ValueError as exc:
                    return {"ok": False, "error": str(exc)}
                continue
            continuation_bound = dict(bound)
            # The macro target is a completion predicate, not the per-action
            # evidence bound.  A native duration can legitimately settle on
            # the first observable minute after that predicate; retain the
            # remaining *derived* macro budget so the next loop can report a
            # bounded overshoot instead of rejecting an already accepted
            # native action before its terminal frame is classified.
            continuation_bound["maximum"] = float(maximum) - (current - float(start))
            continued = self.continue_session(
                observation_id=str(observed["observation_id"]),
                expected_signal="game_minutes", bound=continuation_bound,
            )
            if continued.get("ok") is not True:
                return continued
            outcome = self.act(
                observation_id=str(observed["observation_id"]), action_id=action_id,
                recovery=recovery if isinstance(recovery, Mapping) else None,
            )
            tool_round_trips += 1
            if outcome.get("ok") is not True:
                if outcome.get("error") == "stale_observation":
                    # A stale action was rejected before the native dispatcher
                    # received it.  Treat the new frame as a fresh authority,
                    # rather than spending an action from this frame's recipe
                    # position or carrying its local interruption receipt.
                    recipe_index = recipe_index_before_action
                    del handled_interruptions[handled_interruptions_before_action:]
                    try:
                        observed = self.observe()
                    except ValueError as exc:
                        return {"ok": False, "error": str(exc)}
                    continue
                return outcome
            next_observation = outcome.get("observation")
            if isinstance(next_observation, Mapping):
                observed = dict(next_observation)
                continue
            try:
                observed = self.observe()
            except ValueError as exc:
                return {"ok": False, "error": str(exc)}

    def raw_wait(self, request: Mapping[str, Any]) -> Dict[str, Any]:
        """Run one bounded primitive wait transaction without interpreting it.

        This is deliberately narrower than :meth:`keep_watch`: no safety
        classification is accepted as permission to recover, and every native
        non-wait frame is terminal.  The public result retains each accepted
        native dispatch receipt in order so it can be compared directly with a
        primitive client executing the same advertised actions.
        """
        if request.get("master_enabled", True) is not True:
            result = {"ok": False, "error": "raw_wait_master_disabled_use_primitive_actions"}
            self._transcript.append({"kind": "raw_wait_off", "switch": "master_enabled", "result": result})
            return result
        if request.get("enabled") is not True:
            result = {"ok": False, "error": "raw_wait_disabled_use_primitive_actions"}
            self._transcript.append({"kind": "raw_wait_off", "switch": "enabled", "result": result})
            return result
        target = request.get("target_game_minutes")
        target_delta = request.get("target_delta_game_minutes")
        bound = request.get("bound")
        recipe = request.get("recipe")
        if (target is None) == (target_delta is None) or \
                (target is not None and (isinstance(target, bool) or not isinstance(target, (int, float)))) or \
                (target_delta is not None and (isinstance(target_delta, bool) or not isinstance(target_delta, (int, float)) or target_delta <= 0)) or \
                not isinstance(bound, Mapping) or isinstance(recipe, (str, bytes)) or \
                not isinstance(recipe, list) or not recipe or \
                any(not isinstance(action, str) or not action.strip() for action in recipe):
            return {"ok": False, "error": "invalid_raw_wait_recipe"}
        maximum = bound.get("maximum")
        if isinstance(maximum, bool) or not isinstance(maximum, (int, float)) or maximum <= 0:
            return {"ok": False, "error": "invalid_evidence_derived_bound"}
        try:
            observed = self.observe()
        except ValueError as exc:
            return {"ok": False, "error": str(exc)}
        start = self._signal_value(observed, "game_minutes")
        if target is None and start is not None:
            target = start + target_delta
        if start is None or target <= start:
            return {"ok": False, "error": "raw_wait_target_invalid"}
        receipts = self.archive.sequence() if self.archive is not None else []
        recipe_index = 0

        def stop(reason: str, detail: Mapping[str, Any]) -> Dict[str, Any]:
            current = self._signal_value(observed, "game_minutes")
            detail = {
                **dict(detail),
                "target_game_minutes": target,
                "start_game_minutes": start,
                "partial_progress": None if current is None else current - start,
                "native_receipts": receipts if isinstance(receipts, ArchiveSequence) else [dict(receipt) for receipt in receipts],
                "guarded_handling_count": 0,
                "unused_authority": "revoked",
            }
            if reason == "native_wait_interrupted":
                return self._interrupt_macro(reason, observed, detail)
            return self._fail_operation(reason, detail)

        while True:
            cancelled = self._cancel_result("not_dispatched",
                                            terminal_game_minutes=self._signal_value(observed, "game_minutes"))
            if cancelled is not None:
                return cancelled
            current = self._signal_value(observed, "game_minutes")
            operation_state, collection = self._collect_wait_operation(observed)
            if operation_state == "unknown":
                return stop("native_operation_outcome_unknown", {
                    "operation": self._operation_projection(observed),
                })
            if operation_state == "running":
                if self._await_native_completion is None:
                    return stop("native_wait_completion_unavailable", {
                        "operation": self._operation_projection(observed),
                    })
                try:
                    self._await_native_completion(str(collection["activity_frame_id"]))
                    observed = self.observe()
                except ValueError as exc:
                    if str(exc) == "player_cancelled":
                        return self._cancel_result("unknown") or stop(
                            "native_wait_completion_unavailable", {"detail": str(exc)}
                        )
                    return stop("native_wait_completion_unavailable", {"detail": str(exc)})
                continue
            if operation_state == "completed":
                self._active_operation = None
            if operation_state == "decision":
                return stop("native_wait_interrupted", {
                    "native_stop_reason": "native_authority_required",
                    "native_frame_id": observed.get("observation_id", ""),
                    "operation": self._operation_projection(observed),
                })
            # Semantic menu descriptors deliberately omit World scalar facts.
            # The accepted operation retains its exact origin, so this
            # zero-time selection owner is not evidence that progress is
            # missing; use that origin only while choosing its duration.
            if current is None and operation_state == "selecting":
                current = start
            if current is None:
                record = self._observations.get(str(observed.get("observation_id", "")), {})
                raw = record.get("issuing_frame", {})
                if raw.get("provenance") in {
                        "native_activity_distraction_query", "native_semantic_ui_trace",
                } or raw.get("state") == "activity_distraction":
                    return stop("native_wait_interrupted", {
                        "native_stop_reason": str(raw.get("activity_type", raw.get("state", "native_interruption"))),
                        "native_frame_id": observed.get("observation_id", ""),
                    })
                return stop("raw_wait_progress_signal_missing", {})
            if current == float(target):
                self._continuation = None
                result = {
                    "stop_reason": "target_reached",
                    "terminal_observation": observed,
                    "native_receipts": receipts if isinstance(receipts, ArchiveSequence) else [dict(receipt) for receipt in receipts],
                    "partial_progress": current - start,
                    "derived_bound": dict(bound),
                    "guarded_handling_count": 0,
                    "danger_handling": "stop_on_interruption",
                    "handled_interruptions": [],
                }
                self._transcript.append({"kind": "raw_wait", "result": result})
                return {"ok": True, "result": result}
            if current > float(target):
                return stop("target_crossed", {"observed_game_minutes": current})
            if current >= start + float(maximum):
                return stop("derived_bound_exhausted", {"observed_game_minutes": current})
            record = self._observations.get(str(observed.get("observation_id", "")))
            raw = record.get("issuing_frame") if isinstance(record, Mapping) else None
            if not isinstance(raw, Mapping):
                return stop("raw_wait_stale_frame", {})
            state = str(raw.get("state", ""))
            if raw.get("provenance") in {
                    "native_activity_distraction_query", "native_semantic_ui_trace",
            } or state == "activity_distraction":
                return stop("native_wait_interrupted", {
                    "native_stop_reason": str(raw.get("activity_type", state or "native_interruption")),
                    "native_frame_id": observed.get("observation_id", ""),
                })
            safety = raw.get("keep_watch_safety")
            if isinstance(safety, Mapping) and any(safety.get(key) is True for key in
                                                   ("monster", "danger", "damage")):
                return stop("native_wait_interrupted", {
                    "native_stop_reason": str(safety.get("classification", "unsafe_native_frame")),
                    "native_frame_id": observed.get("observation_id", ""),
                })
            advertised = record.get("actions") if isinstance(record, Mapping) else None
            if not isinstance(advertised, set):
                return stop("raw_wait_stale_frame", {})
            semantic_choice = self._semantic_wait_menu_choice(
                raw, [{"action_id": action} for action in recipe],
                maximum_duration_game_minutes=max(0.0, float(target) - current),
            )
            stable_id: Optional[str] = None
            if semantic_choice is not None:
                action_id, stable_id = semantic_choice
                if self._duration_from_action(action_id) is not None:
                    # A freshly advertised duration has consumed this wait
                    # cycle.  Resume from World on its successor rather than
                    # carrying the prior recipe cursor onto a different
                    # owner and trying the expired duration a second time.
                    matching_index = next((
                        index for index, candidate in enumerate(recipe)
                        if candidate == action_id
                    ), None)
                    recipe_index = 0 if matching_index is None else (
                        matching_index + 1
                    ) % len(recipe)
            else:
                action_id = recipe[recipe_index % len(recipe)]
                recipe_index += 1
            if action_id not in advertised:
                return stop("native_wait_interrupted", {
                    "native_stop_reason": "wait_action_not_advertised",
                    "action_id": action_id,
                    "advertised_actions": sorted(advertised),
                })
            if operation_state != "selecting":
                continuation_bound = dict(bound)
                continuation_bound["maximum"] = min(float(maximum) - (current - start),
                                                    float(target) - current)
                continued = self.continue_session(
                    observation_id=str(observed["observation_id"]),
                    expected_signal="game_minutes", bound=continuation_bound,
                )
                if continued.get("ok") is not True:
                    return continued
            outcome = self.act(
                observation_id=str(observed["observation_id"]), action_id=action_id,
                stable_id=stable_id,
            )
            if outcome.get("ok") is not True:
                error = str(outcome.get("error", "native_wait_dispatch_failed"))
                if error == "stale_observation":
                    return stop("raw_wait_stale_frame", {"native_stop_reason": error})
                return outcome
            receipt = outcome.get("receipt")
            if isinstance(receipt, Mapping):
                receipts.append(receipt)
            next_observation = outcome.get("observation")
            if isinstance(next_observation, Mapping):
                observed = dict(next_observation)
                continue
            try:
                observed = self.observe()
            except ValueError as exc:
                return stop("raw_wait_stale_frame", {"detail": str(exc)})

    @staticmethod
    def _absolute_ms(observation: Mapping[str, Any]) -> Optional[list[int]]:
        avatar = observation.get("avatar")
        value = avatar.get("absolute_ms") if isinstance(avatar, Mapping) else None
        if not isinstance(value, list) or len(value) != 3 or any(
                isinstance(item, bool) or not isinstance(item, int) for item in value):
            return None
        return list(value)

    def _relative_position(self, observed: Mapping[str, Any]) -> Optional[list[int]]:
        record = self._observations.get(str(observed.get("observation_id", "")))
        raw = record.get("issuing_frame") if isinstance(record, Mapping) else None
        native_observation = raw.get("observation") if isinstance(raw, Mapping) else None
        if isinstance(native_observation, Mapping):
            return self._absolute_ms(native_observation)
        # A current World surface replaces the legacy avatar frame.  Its
        # coordinate remains an authoritative, structured descriptor fact;
        # decode only that local payload rather than borrowing an older frame.
        descriptor = self._surface_descriptor(raw) if isinstance(raw, Mapping) else None
        avatar_fact = descriptor["facts"].get("avatar") if descriptor is not None else None
        if not isinstance(avatar_fact, str):
            return None
        try:
            avatar = json.loads(avatar_fact)
        except json.JSONDecodeError:
            return None
        return self._absolute_ms({"avatar": avatar}) if isinstance(avatar, Mapping) else None

    @staticmethod
    def _relative_action_plan(offset: list[int]) -> list[str]:
        horizontal = "world.move.east" if offset[0] > 0 else "world.move.west"
        vertical = "world.move.south" if offset[1] > 0 else "world.move.north"
        return [horizontal] * abs(offset[0]) + [vertical] * abs(offset[1])

    @staticmethod
    def _relative_delta(action_id: str) -> Optional[tuple[int, int]]:
        return {
            "world.move.north": (0, -1), "world.move.south": (0, 1),
            "world.move.west": (-1, 0), "world.move.east": (1, 0),
        }.get(action_id)

    def _relative_movement_request(
        self, request: Mapping[str, Any], *, guarded: bool,
    ) -> tuple[Optional[list[int]], Optional[Mapping[str, Any]], Optional[Dict[str, Any]]]:
        route = "guarded_move_relative" if guarded else "raw_move_relative"
        if request.get("master_enabled", True) is not True:
            result = {"ok": False, "error": f"{route}_master_disabled_use_primitive_actions"}
            self._transcript.append({"kind": f"{route}_off", "switch": "master_enabled", "result": result})
            return None, None, result
        if request.get("enabled") is not True:
            result = {"ok": False, "error": f"{route}_disabled_use_primitive_actions"}
            self._transcript.append({"kind": f"{route}_off", "switch": "enabled", "result": result})
            return None, None, result
        offset = request.get("offset_ms")
        bound = request.get("bound")
        if not isinstance(offset, list) or len(offset) != 2 or any(
                isinstance(item, bool) or not isinstance(item, int) for item in offset) or \
                offset == [0, 0] or not isinstance(bound, Mapping):
            return None, None, {"ok": False, "error": f"invalid_{route}_request"}
        maximum = bound.get("maximum")
        if isinstance(maximum, bool) or not isinstance(maximum, int) or maximum <= 0 or \
                not str(bound.get("basis", "")).strip() or not str(bound.get("source", "")).strip() or \
                str(bound.get("unit", "")).strip() != "steps":
            return None, None, {"ok": False, "error": "invalid_evidence_derived_bound"}
        if sum(abs(value) for value in offset) > maximum:
            return None, None, {"ok": False, "error": "derived_bound_exhausted"}
        return list(offset), bound, None

    @staticmethod
    def _guarded_world_successor(previous: Mapping[str, Any], current: Mapping[str, Any]
                                 ) -> Optional[Dict[str, Any]]:
        """A moved receipt may lead directly to a World descriptor without a legacy safety frame."""
        if (previous.get("kind") != "world" or current.get("kind") != "world" or
                current.get("event") != "surface_descriptor" or not previous.get("process_instance") or
                any(previous.get(key) != current.get(key) for key in ("run_id", "process_instance")) or
                previous.get("frame_id") == current.get("frame_id")):
            return None
        try:
            old = json.loads(previous["payload"]["avatar_status"])
            payload = current["payload"]
            status = json.loads(payload["avatar_status"])
            parts = status["health"]["body_parts"]
            before = old["health"]["body_parts"]
            if (not old["actor_id"] or old["actor_id"] != status["actor_id"] or
                    old["observed_turn"] != previous["game_turn"] or
                    status["observed_turn"] != current["game_turn"] or
                    not parts or parts.keys() != before.keys() or
                    any(type(part["current"]) is not int or type(before[key]["current"]) is not int
                        for key, part in parts.items())):
                return None
            entities = json.loads(payload["visible_entities"])
            local = json.loads(payload["visible_local"])
            if not isinstance(entities, list) or not isinstance(local, list) or any(
                    e["kind"] not in {"npc", "character", "monster"} or
                    e["attitude"] not in {"friendly", "neutral", "hostile"} or
                    type(e["dx"]) is not int or type(e["dy"]) is not int for e in entities):
                return None
            # The descriptor and the legacy guard both use the avatar's same
            # visible-creatures query and attitude. Check every body part for loss.
            safety = {"monster": any(e["kind"] == "monster" for e in entities),
                      "danger": any(e["attitude"] == "hostile" for e in entities),
                      "damage": any(part["current"] < before[key]["current"] for key, part in parts.items())}
            return {**current, "observation": {"visible_entities": entities, "visible_local": local},
                    "keep_watch_safety": safety}
        except (KeyError, AttributeError, ValueError, TypeError):
            return None

    def _relative_guard_reason(
        self, observed: Mapping[str, Any], raw: Mapping[str, Any], action_id: str,
    ) -> Optional[str]:
        if str(raw.get("state", raw.get("kind", ""))) != "world" or raw.get("provenance", "") not in {
                "native_semantic_step_trace", "",
        }:
            return "guarded_move_relative_prompt_or_unknown_event"
        safety = raw.get("keep_watch_safety")
        if not isinstance(safety, Mapping) or any(not isinstance(safety.get(key), bool)
                                                   for key in ("monster", "danger", "damage")):
            return "guarded_move_relative_unknown_event"
        if safety.get("monster") is True or safety.get("danger") is True:
            return "guarded_move_relative_creature_or_danger"
        if safety.get("damage") is True:
            return "guarded_move_relative_damage"
        native_observation = raw.get("observation")
        if not isinstance(native_observation, Mapping):
            return "guarded_move_relative_unknown_event"
        visible_entities = native_observation.get("visible_entities")
        if not isinstance(visible_entities, list):
            return "guarded_move_relative_unknown_event"
        delta = self._relative_delta(action_id)
        if delta is None:
            return "guarded_move_relative_unknown_event"
        # A visible friendly actor elsewhere in the room is not an encounter
        # on this one-square native movement edge.  Keep the guard fail-closed
        # for an occupant of the next tile; broader danger remains covered by
        # keep_watch_safety above.
        if any(
                isinstance(entity, Mapping) and
                entity.get("dx") == delta[0] and entity.get("dy") == delta[1]
                for entity in visible_entities
        ):
            return "guarded_move_relative_creature"
        visible_local = native_observation.get("visible_local")
        if not isinstance(visible_local, list):
            return "guarded_move_relative_unknown_event"
        terrain = next((fact for fact in visible_local if isinstance(fact, Mapping) and
                        fact.get("dx") == delta[0] and fact.get("dy") == delta[1]), None)
        if not isinstance(terrain, Mapping) or terrain.get("visibility") != "clear" or \
                not isinstance(terrain.get("terrain"), str) or not terrain.get("terrain"):
            return "guarded_move_relative_terrain_unknown"
        return None

    def _move_relative(self, request: Mapping[str, Any], *, guarded: bool) -> Dict[str, Any]:
        """Dispatch a signed cardinal route from one fresh native frame per step."""
        offset, bound, rejected = self._relative_movement_request(request, guarded=guarded)
        if rejected is not None:
            return rejected
        assert offset is not None and bound is not None
        route = "guarded_move_relative" if guarded else "raw_move_relative"
        danger_handling = str(request.get(
            "danger_handling",
            "handle_classified_non_dangerous" if guarded else "stop_on_interruption",
        ))
        if danger_handling not in _DANGER_HANDLING_MODES:
            return {"ok": False, "error": "invalid_danger_handling"}
        ignore_danger = danger_handling == "ignore_danger_and_interruptions"
        try:
            observed = self.observe()
        except ValueError as exc:
            return {"ok": False, "error": str(exc)}
        origin = self._relative_position(observed)
        plan = self._relative_action_plan(offset)
        target = [origin[0] + offset[0], origin[1] + offset[1], origin[2]] if origin is not None else None
        receipts = self.archive.sequence() if self.archive is not None else []
        handled_interruptions = self.archive.sequence() if self.archive is not None else []
        completed_steps = 0

        def stop(reason: str, detail: Mapping[str, Any]) -> Dict[str, Any]:
            current = self._relative_position(observed)
            detail = {
                **dict(detail), "offset_ms": list(offset), "origin_absolute_ms": origin,
                "target_absolute_ms": target, "terminal_absolute_ms": current,
                "partial_progress": completed_steps, "planned_steps": len(plan),
                "native_receipts": receipts if isinstance(receipts, ArchiveSequence) else [dict(receipt) for receipt in receipts],
                "handled_interruptions": handled_interruptions if isinstance(handled_interruptions, ArchiveSequence) else list(handled_interruptions),
                "derived_bound": dict(bound),
                "guarded_handling_count": len(handled_interruptions),
                "unused_authority": "revoked",
            }
            recoverable = {
                "raw_move_relative_interrupted", "guarded_move_relative_prompt_or_unknown_event",
                "guarded_move_relative_creature_or_danger", "guarded_move_relative_damage",
                "guarded_move_relative_creature", "guarded_move_relative_unknown_event",
                "guarded_move_relative_terrain_unknown", f"{route}_action_not_advertised",
                f"{route}_blocked", f"{route}_no_progress", f"{route}_interrupted",
            }
            if reason in recoverable:
                return self._interrupt_macro(reason, observed, detail)
            return self._fail_operation(reason, detail)

        if origin is None:
            record = self._observations.get(str(observed.get("observation_id", "")))
            raw = record.get("issuing_frame") if isinstance(record, Mapping) else None
            if isinstance(raw, Mapping) and raw.get("state", raw.get("kind")) != "world":
                # A current item menu or prompt has no World position.  A
                # premature movement request must leave that owner usable,
                # just like reaching the same menu partway through a macro.
                return stop("guarded_move_relative_prompt_or_unknown_event" if guarded else
                            "raw_move_relative_interrupted", {
                                "native_stop_reason": raw.get("state", raw.get("kind", "unknown_event")),
                            })
            return stop(f"{route}_position_unavailable", {})

        previous_world = None
        for index, action_id in enumerate(plan):
            while True:
                cancelled = self._cancel_result("not_dispatched", step_index=index,
                    partial_progress=completed_steps, origin_absolute_ms=origin,
                    terminal_absolute_ms=self._relative_position(observed),
                    native_receipts=receipts)
                if cancelled is not None:
                    return cancelled
                record = self._observations.get(str(observed.get("observation_id", "")))
                raw = record.get("issuing_frame") if isinstance(record, Mapping) else None
                if not isinstance(raw, Mapping):
                    return stop(f"{route}_stale_frame", {})
                if guarded and raw.get("kind") == "world" and not isinstance(raw.get("keep_watch_safety"), Mapping):
                    # Receipt successors may be bare descriptors. The normal
                    # native reader pairs the same-cycle World safety/avatar
                    # facts to their exact owner; refresh once before guarding.
                    previous_run = self._run_id
                    expected_frame = raw
                    try:
                        observed = self.observe()
                    except ValueError as exc:
                        return stop("guarded_move_relative_fresh_frame_missing", {"detail": str(exc)})
                    if self._run_id != previous_run:
                        return self._fail_operation("binding_drift", {"unused_authority": "revoked"})
                    record = self._observations.get(str(observed.get("observation_id", "")))
                    raw = record.get("issuing_frame") if isinstance(record, Mapping) else None
                    if not isinstance(raw, Mapping):
                        return stop("guarded_move_relative_fresh_frame_missing", {})
                    if any(expected_frame.get(key) != raw.get(key) for key in
                           ("run_id", "process_instance", "surface_id", "frame_id")):
                        return stop("guarded_move_relative_prompt_or_unknown_event", {"step_index": index})
                if guarded and previous_world is not None and not raw.get("keep_watch_safety"):
                    successor = self._guarded_world_successor(previous_world, raw)
                    if successor is not None:
                        raw = successor
                if not guarded or str(raw.get("state", raw.get("kind", ""))) == "world":
                    break
                safety = raw.get("keep_watch_safety")
                classification = str(safety.get("classification", "")) \
                    if isinstance(safety, Mapping) else ""
                fictional_danger = isinstance(safety, Mapping) and any(
                    safety.get(key) is True for key in ("monster", "danger", "damage")
                )
                may_handle = classification in _KEEP_WATCH_SAFE_CLASSIFICATIONS or (
                    ignore_danger and fictional_danger
                )
                recovery = safety.get("recovery") if isinstance(safety, Mapping) else None
                recovery_action = str(safety.get("action_id", "")).strip() \
                    if isinstance(safety, Mapping) else ""
                if not may_handle or not recovery_action or not isinstance(recovery, Mapping):
                    return stop("guarded_move_relative_prompt_or_unknown_event", {
                        "step_index": index,
                        "classification": classification,
                    })
                self._relative_recipe_active = True
                try:
                    outcome = self.act(
                        observation_id=str(observed["observation_id"]),
                        action_id=recovery_action,
                        recovery=recovery,
                    )
                finally:
                    self._relative_recipe_active = False
                if outcome.get("ok") is not True:
                    return outcome
                recovery_receipt = outcome.get("receipt")
                handled_interruptions.append({
                    "classification": classification,
                    "decision": "continue_auto_walk",
                    "observation_id": observed.get("observation_id", ""),
                    "action_id": recovery_action,
                    "receipt": dict(recovery_receipt)
                    if isinstance(recovery_receipt, Mapping) else {},
                })
                next_observation = outcome.get("observation")
                if not isinstance(next_observation, Mapping):
                    try:
                        next_observation = self.observe()
                    except ValueError as exc:
                        return stop("guarded_move_relative_fresh_frame_missing", {
                            "step_index": index,
                            "detail": str(exc),
                        })
                observed = dict(next_observation)
            if guarded:
                guard_reason = self._relative_guard_reason(observed, raw, action_id)
                if ignore_danger and guard_reason in {
                    "guarded_move_relative_creature_or_danger",
                    "guarded_move_relative_damage",
                    "guarded_move_relative_creature",
                }:
                    handled_interruptions.append({
                        "classification": str(
                            raw.get("keep_watch_safety", {}).get(
                                "classification", guard_reason,
                            )
                        ),
                        "decision": "continue_auto_walk",
                        "observation_id": observed.get("observation_id", ""),
                        "guard_reason": guard_reason,
                    })
                    guard_reason = None
                if guard_reason is not None:
                    return stop(guard_reason, {"step_index": index})
            elif str(raw.get("state", raw.get("kind", ""))) != "world" or raw.get("provenance", "") not in {
                    "native_semantic_step_trace", "",
            }:
                return stop("raw_move_relative_interrupted", {
                    "step_index": index, "native_stop_reason": str(raw.get("state", raw.get("kind", "unknown_event"))),
                })
            advertised = record.get("actions") if isinstance(record, Mapping) else None
            if not isinstance(advertised, set) or action_id not in advertised:
                return stop(f"{route}_action_not_advertised", {
                    "step_index": index, "action_id": action_id,
                    "advertised_actions": sorted(advertised) if isinstance(advertised, set) else [],
                })
            before = self._relative_position(observed)
            delta = self._relative_delta(action_id)
            if before is None or delta is None:
                return stop(f"{route}_position_unavailable", {"step_index": index})
            expected = [before[0] + delta[0], before[1] + delta[1], before[2]]
            self._relative_recipe_active = True
            try:
                outcome = self.act(observation_id=str(observed["observation_id"]), action_id=action_id)
            finally:
                self._relative_recipe_active = False
            receipt = outcome.get("receipt")
            if isinstance(receipt, Mapping):
                receipts.append(receipt)
            # Preserve session and player control failures before interpreting
            # any native receipt that may describe an earlier leg.
            if outcome.get("ok") is not True and outcome.get("error") in {
                    "binding_drift", "player_cancelled",
            }:
                return outcome
            if isinstance(receipt, Mapping) and isinstance(receipt.get("native_receipt"), Mapping) and \
                    receipt["native_receipt"].get("outcome") == "melee_attack":
                if outcome.get("ok") is not True:
                    return outcome
                native = receipt["native_receipt"]
                if native.get("accepted") is not True or \
                        native.get("coordinate_space") != "absolute_ms" or \
                        native.get("before_absolute_ms") != before or \
                        native.get("expected_absolute_ms") != expected or \
                        native.get("after_absolute_ms") is None or \
                        (raw.get("surface_id") and (
                            native.get("requested_surface_id") != raw["surface_id"] or
                            native.get("consuming_surface_id") != raw["surface_id"])) or \
                        native.get("requested_frame_id", native.get("frame_id", "")) != str(observed["observation_id"]) or \
                        native.get("action_id") != action_id or \
                        not self._native_receipt_run_matches(native, str(observed["run_id"]), \
                                                            surface_owned=bool(raw.get("surface_id"))):
                    return stop(f"{route}_receipt_mismatch", {"step_index": index, "action_id": action_id})
                next_observation = outcome.get("observation")
                if isinstance(next_observation, Mapping):
                    observed = dict(next_observation)
                else:
                    try:
                        observed = self.observe()
                    except ValueError as exc:
                        return stop(f"{route}_fresh_frame_missing", {"detail": str(exc), "step_index": index})
                if self._relative_position(observed) != native.get("after_absolute_ms"):
                    return stop(f"{route}_receipt_mismatch", {"step_index": index,
                                  "expected_absolute_ms": native.get("after_absolute_ms"),
                                  "terminal_absolute_ms": self._relative_position(observed)})
                return stop(f"{route}_interrupted", {"step_index": index,
                                  "native_stop_reason": "melee_attack",
                                  "action_outcome": "melee_attack"})
            native = receipt.get("native_receipt") if isinstance(receipt, Mapping) else None
            stationary_outcome = isinstance(native, Mapping) and native.get("outcome") in {
                "blocked", "no_progress", "interrupted"}
            if outcome.get("ok") is not True or stationary_outcome:
                if "binding drift" in str(outcome.get("error", "")):
                    return self._fail_operation("binding_drift", {"unused_authority": "revoked"})
                failure = str(native.get("outcome", "native_dispatch_failed")) if isinstance(native, Mapping) else \
                          str(outcome.get("error", "native_dispatch_failed"))
                if failure in {"blocked", "no_progress", "interrupted"}:
                    # A consumed door interaction may be stationary. Its
                    # request identity lives in the surface receipt, while
                    # the movement receipt retains the coordinate outcome.
                    identity = native.get("surface_receipt") if raw.get("surface_id") else None
                    if not isinstance(identity, Mapping):
                        identity = native
                    if str(identity.get("requested_frame_id", identity.get("frame_id", ""))) != str(observed["observation_id"]) or \
                            identity.get("action_id") != action_id or \
                            not self._native_receipt_run_matches(identity, str(observed["run_id"]),
                                    surface_owned=bool(raw.get("surface_id"))) or \
                            (raw.get("surface_id") and (
                                identity.get("requested_surface_id") != raw["surface_id"] or
                                identity.get("consuming_surface_id") != raw["surface_id"])) or \
                            native.get("coordinate_space") != "absolute_ms" or \
                            native.get("before_absolute_ms") != before or \
                            native.get("expected_absolute_ms") != expected or \
                            native.get("after_absolute_ms") != before:
                        return stop(f"{route}_receipt_mismatch", {"step_index": index})
                    previous_run = self._run_id
                    try:
                        observed = self.observe()
                    except ValueError as exc:
                        return stop(f"{route}_fresh_frame_missing", {"detail": str(exc)})
                    if self._run_id != previous_run:
                        return self._fail_operation("binding_drift", {"unused_authority": "revoked"})
                    position = self._relative_position(observed)
                    successor = self._observations.get(str(observed.get("observation_id", "")), {}).get("issuing_frame", {})
                    if position is not None and position != before:
                        return stop(f"{route}_unexpected_displacement", {
                            "step_index": index, "expected_absolute_ms": before,
                        })
                    if position is None and successor.get("state", successor.get("kind")) == "world":
                        return stop(f"{route}_position_unavailable", {"step_index": index})
                return stop(f"{route}_{failure}", {"step_index": index, "action_id": action_id})
            native = receipt.get("native_receipt") if isinstance(receipt, Mapping) else None
            if not isinstance(native, Mapping):
                return stop(f"{route}_receipt_missing", {"step_index": index})
            if native.get("coordinate_space") != "absolute_ms" or \
                    native.get("before_absolute_ms") != before or native.get("expected_absolute_ms") != expected or \
                    native.get("after_absolute_ms") != expected or native.get("outcome") != "moved" or \
                    not isinstance(native.get("after_terrain"), str) or not native.get("after_terrain"):
                return stop(f"{route}_receipt_mismatch", {"step_index": index, "action_id": action_id,
                            "expected_absolute_ms": expected})
            next_observation = outcome.get("observation")
            if not isinstance(next_observation, Mapping):
                return stop(f"{route}_fresh_frame_missing", {"step_index": index})
            observed = dict(next_observation)
            position = self._relative_position(observed)
            successor = self._observations.get(str(observed.get("observation_id", "")), {}).get("issuing_frame", {})
            if position is None and successor.get("state", successor.get("kind")) != "world":
                completed_steps += 1  # The receipt proves movement; this prompt has no position fact.
                return stop("guarded_move_relative_prompt_or_unknown_event" if guarded else "raw_move_relative_interrupted", {
                    "step_index": index, "last_confirmed_absolute_ms": expected,
                })
            if position != expected:
                return stop(f"{route}_unexpected_displacement", {"step_index": index,
                            "expected_absolute_ms": expected})
            previous_world = raw
            completed_steps += 1
            if index + 1 > int(bound["maximum"]):
                return stop("derived_bound_exhausted", {"step_index": index})
        terminal = self._relative_position(observed)
        if terminal != target:
            return stop(f"{route}_target_progress_failed", {})
        result = {
            "stop_reason": "target_reached", "offset_ms": list(offset),
            "origin_absolute_ms": origin, "target_absolute_ms": target,
            "terminal_absolute_ms": terminal,
            "terminal_observation": observed, "native_receipts": receipts if isinstance(receipts, ArchiveSequence) else [dict(receipt) for receipt in receipts],
            "partial_progress": len(receipts), "planned_steps": len(plan), "derived_bound": dict(bound),
            "guarded_handling_count": len(handled_interruptions),
            "danger_handling": danger_handling,
            "handled_interruptions": handled_interruptions,
        }
        self._transcript.append({"kind": route, "result": result})
        return {"ok": True, "result": result}

    def raw_move_relative(self, request: Mapping[str, Any]) -> Dict[str, Any]:
        return self._move_relative(request, guarded=False)

    def guarded_move_relative(self, request: Mapping[str, Any]) -> Dict[str, Any]:
        return self._move_relative(request, guarded=True)

    def wait_with_danger_handling(self, request: Mapping[str, Any]) -> Dict[str, Any]:
        mode = str(request.get("danger_handling", "stop_on_interruption"))
        if mode not in _DANGER_HANDLING_MODES:
            return {"ok": False, "error": "invalid_danger_handling"}
        return self.raw_wait(request) if mode == "stop_on_interruption" else self.keep_watch(request)

    def move_relative_with_danger_handling(self, request: Mapping[str, Any]) -> Dict[str, Any]:
        mode = str(request.get("danger_handling", "stop_on_interruption"))
        if mode not in _DANGER_HANDLING_MODES:
            return {"ok": False, "error": "invalid_danger_handling"}
        return self._move_relative(request, guarded=mode != "stop_on_interruption")

    def look(self, handle: str) -> Dict[str, Any]:
        requested = str(handle)
        known = self._handles.get(requested)
        if known is None:
            return {"ok": False, "error": "unknown_or_stale_visible_handle"}
        try:
            current = self.observe()
        except ValueError as exc:
            return {"ok": False, "error": str(exc)}
        fact = next((item for item in current["visible_local"] if item["handle"] == requested), None)
        if fact is None:
            return {"ok": False, "error": "stale_visible_handle"}
        return {"ok": True, "observation_id": current["observation_id"], "fact": fact}

    def qualify_r019_timed_entry(self, *, observation_id: str) -> Dict[str, Any]:
        """Bind the R-019 primitive wait to the actual post-start hostile frame."""
        if self._state != "active":
            return {"ok": False, "error": "live_session_finished", "final": self._final_report}
        if not self._r019_timed_entry:
            return {"ok": False, "error": "r019_live_timed_entry_qualification_not_declared"}
        if not self._binding_matches():
            return self._fail_operation("binding_drift", {"unused_authority": "revoked"})
        observed = self._observations.get(str(observation_id))
        if observed is None or observed["used"]:
            return {"ok": False, "error": "unknown_or_stale_observation"}
        expected_offset = self._r019_timed_entry.get("target_offset_ms")
        if not isinstance(expected_offset, list) or len(expected_offset) != 3 or \
                any(isinstance(value, bool) or not isinstance(value, int) for value in expected_offset):
            return self._fail_operation("r019_live_timed_entry_contract_malformed", {
                "unused_authority": "revoked",
            })
        dangerous_proximity = self._r019_timed_entry.get("dangerous_proximity")
        maximum_steps = self._r019_timed_entry.get("maximum_boundary_entry_steps")
        if isinstance(dangerous_proximity, bool) or not isinstance(dangerous_proximity, int) or \
                isinstance(maximum_steps, bool) or not isinstance(maximum_steps, int) or maximum_steps <= 0:
            return self._fail_operation("r019_live_timed_entry_contract_malformed", {
                "unused_authority": "revoked",
            })
        candidates = [
            entity for entity in observed["public_state"].get("visible_entities", [])
            if isinstance(entity, Mapping) and entity.get("kind") == "monster" and
            entity.get("attitude") == "hostile"
        ]
        required_actor = self._r019_timed_entry.get("fixture_actor")
        if isinstance(required_actor, Mapping):
            candidates = [
                entity for entity in candidates
                if all(entity.get(key) == value for key, value in required_actor.items())
            ]
        if len(candidates) != 1:
            return self._fail_operation("r019_live_timed_entry_unqualified", {
                "observation_id": str(observation_id),
                "expected_offset_ms": list(expected_offset),
                "required_attitude": "hostile",
                "required_fixture_actor": dict(required_actor) if isinstance(required_actor, Mapping) else {},
                "visible_entities": observed["public_state"].get("visible_entities", []),
                "unused_authority": "revoked",
            })
        projection = self._r019_projection_receipt(
            observed["issuing_frame"], candidates[0], expected_offset,
        )
        if projection.get("status") == "not_declared" and (
                candidates[0].get("dx") != expected_offset[0] or
                candidates[0].get("dy") != expected_offset[1]):
            projection = {
                "status": "rejected", "reason": "mismatched_projection",
                "cockpit_relative_offset_ms": [candidates[0].get("dx"), candidates[0].get("dy"), 0],
                "declared_live_offset_ms": list(expected_offset),
            }
        if projection.get("status") not in {"accepted", "not_declared"}:
            return self._fail_operation("r019_live_timed_entry_unqualified", {
                "observation_id": str(observation_id),
                "projection": projection,
                "unused_authority": "revoked",
            })
        initial_distance = max(abs(expected_offset[0]), abs(expected_offset[1]))
        boundary_entry_steps = initial_distance - dangerous_proximity
        if initial_distance <= dangerous_proximity or boundary_entry_steps > maximum_steps:
            return self._fail_operation("r019_live_timed_entry_unqualified", {
                "observation_id": str(observation_id), "initial_distance": initial_distance,
                "dangerous_proximity": dangerous_proximity,
                "boundary_entry_steps": boundary_entry_steps,
                "maximum_boundary_entry_steps": maximum_steps,
                "unused_authority": "revoked",
            })
        self._r019_timed_entry_receipt = {
            "schema": "caol-r019-live-timed-entry-qualification-v1",
            "observation_id": str(observation_id),
            "target_handle": candidates[0].get("handle"),
            "target_offset_ms": list(expected_offset),
            "attitude": "hostile",
            "visible": True,
            "fixture_route_qualification": "bound_before_start_and_preserved_at_live_offset",
            "dangerous_proximity": dangerous_proximity,
            "initial_distance": initial_distance,
            "boundary_entry_steps": boundary_entry_steps,
            "maximum_boundary_entry_steps": maximum_steps,
            "projection": projection,
        }
        self._transcript.append({"kind": "r019_timed_entry_qualification",
                                 "result": dict(self._r019_timed_entry_receipt)})
        return {"ok": True, "result": dict(self._r019_timed_entry_receipt)}

    def _r019_projection_receipt(
        self, frame: Mapping[str, Any], entity: Mapping[str, Any], expected_offset: list[int],
    ) -> Dict[str, Any]:
        """Preserve the fixture-to-live coordinate proof for the timed entry.

        Absolute coordinates remain private to this receipt.  The cockpit still
        exposes only avatar-relative presentation facts to ordinary callers.
        """
        declared = self._r019_timed_entry
        required = ("saved_player_absolute_ms", "saved_actor_absolute_ms",
                    "live_player_absolute_ms", "live_actor_absolute_ms", "saved_offset_ms")
        if not any(key in declared for key in required):
            return {"status": "not_declared"}

        observation = frame.get("observation")
        avatar = observation.get("avatar") if isinstance(observation, Mapping) else None
        raw_entities = observation.get("visible_entities") if isinstance(observation, Mapping) else None
        raw = next((item for item in raw_entities or [] if isinstance(item, Mapping) and
                    item.get("fixture_actor_id") == entity.get("fixture_actor_id")), None)

        def point(value: Any) -> Optional[list[int]]:
            if not isinstance(value, list) or len(value) != 3 or any(
                    isinstance(item, bool) or not isinstance(item, int) for item in value):
                return None
            return list(value)

        saved_player = point(declared.get("saved_player_absolute_ms"))
        saved_actor = point(declared.get("saved_actor_absolute_ms"))
        live_player = point(avatar.get("absolute_ms") if isinstance(avatar, Mapping) else None)
        live_actor = point(raw.get("absolute_ms") if isinstance(raw, Mapping) else None)
        saved_offset = point(declared.get("saved_offset_ms"))
        if None in (saved_player, saved_actor, live_player, live_actor, saved_offset):
            return {"status": "rejected", "reason": "missing_or_malformed_projection_input"}
        assert saved_player is not None and saved_actor is not None
        assert live_player is not None and live_actor is not None and saved_offset is not None
        saved_relative = [saved_actor[index] - saved_player[index] for index in range(3)]
        live_relative = [live_actor[index] - live_player[index] for index in range(3)]
        expected_live_player = point(declared.get("live_player_absolute_ms"))
        expected_live_actor = point(declared.get("live_actor_absolute_ms"))
        errors = []
        if saved_relative != saved_offset:
            errors.append("saved_placement_mismatch")
        if expected_live_player != live_player:
            errors.append("stale_origin")
        if expected_live_actor != live_actor:
            errors.append("actor_drift")
        if live_relative != expected_offset or [entity.get("dx"), entity.get("dy"), 0] != expected_offset:
            errors.append("mismatched_projection")
        return {
            "schema": "caol-r019-fixture-live-projection-v1",
            "status": "accepted" if not errors else "rejected",
            "saved_player_absolute_ms": saved_player,
            "saved_actor_absolute_ms": saved_actor,
            "saved_offset_ms": saved_offset,
            "live_player_absolute_ms": live_player,
            "live_actor_absolute_ms": live_actor,
            "cockpit_relative_offset_ms": live_relative,
            "declared_live_offset_ms": list(expected_offset),
            "errors": errors,
        }

    def act(
        self, *, observation_id: str, action_id: str, handle: Optional[str] = None,
        stable_id: Optional[str] = None, parameters: Optional[Mapping[str, str]] = None,
        recovery: Optional[Mapping[str, Any]] = None,
        completion_bridge: bool = False,
        _refresh_message_close: bool = True,
    ) -> Dict[str, Any]:
        """Dispatch one current, observed semantic action through its native owner.

        Cockpit has no input translation.  It only grants a one-use observation
        authority to the supplied native dispatcher after every identity check.
        """
        if self._state != "active":
            return {"ok": False, "error": "live_session_finished", "final": self._final_report}
        ended = self.observe_process_exit()
        if ended is not None:
            return {"ok": False, "error": "game_process_exited", "observation": ended,
                    "next_action": "run.witness"}
        if self._causal_boundary_precondition is not None:
            boundary = self._causal_boundary_precondition()
            if boundary.get("status") == "matched":
                return {
                    "ok": False,
                    "error": "causal_boundary_reached",
                    "causal_boundary": dict(boundary),
                    "next_action": "run.finish",
                }
        if not self._binding_matches():
            return self._fail_operation("binding_drift", {"unused_authority": "revoked"})
        observed = self._observations.get(str(observation_id))
        if observed is None:
            return {"ok": False, "error": "unknown_or_stale_observation"}
        if observed["used"]:
            return {"ok": False, "error": "duplicate_submission"}
        def reject_control( error: str, **detail: str ) -> Dict[str, Any]:
            result: Dict[str, Any] = {"ok": False, "error": error, **detail}
            self._transcript.append({
                "kind": "action", "action_id": str(action_id), "stable_id": stable_id,
                "observation_id": str(observation_id), "result": result,
            })
            return result
        if str(action_id) == "world.wait" and self._r019_timed_entry:
            receipt = self._r019_timed_entry_receipt
            if not isinstance(receipt, Mapping) or receipt.get("observation_id") != str(observation_id):
                return {"ok": False, "error": "r019_live_timed_entry_qualification_required"}
        # A surface descriptor already grants one exact native action, bound
        # to its owner and frame and settled by its native receipt.  It is not
        # a time-advancing continuation, so applying the wait-progress guard
        # would falsely reject finite menu and prompt transactions.
        is_surface_action = bool( observed["issuing_frame"].get( "surface_id" ) )
        is_macro_stop_decision = observed.get("macro_stop_decision") is True
        if self._enforce_continuation_bounds and not self._relative_recipe_active and \
                not is_surface_action and not is_macro_stop_decision and (
                self._continuation is None or
                self._continuation.get("observation_id") != str(observation_id) or
                self._continuation.get("run_id") != observed["run_id"]
        ):
            return {"ok": False, "error": "continuation_bound_required"}
        if self._enforce_continuation_bounds and not self._relative_recipe_active and \
                not is_surface_action and str( action_id ) == "world.wait" and \
                self._continuation is not None and \
                self._continuation.get( "phase" ) == "awaiting_native_completion" and \
                self._continuation.get( "resumed_observation_id" ) != str( observation_id ):
            return {"ok": False, "error": "continuation_bound_required"}
        is_completion_bridge = completion_bridge and str(action_id) == "world.wait" and \
                               observed["issuing_frame"].get("state") == "wait_activity_complete" and \
                               not observed["actions"]
        disabled_action = next((
            action for action in observed["issuing_frame"].get("valid_actions", [])
            if isinstance(action, Mapping) and str(action.get("id", "")) == str(action_id) and
            action.get("enabled") is False and
            (stable_id is None or str(action.get("stable_id", "")) == str(stable_id))
        ), None)
        if disabled_action is not None:
            return reject_control(
                "disabled_action_not_dispatchable",
                action_id=str(action_id), stable_id=str(disabled_action.get("stable_id", "")),
            )
        if str(action_id) not in observed["actions"] and not is_completion_bridge:
            return reject_control("action_not_advertised")
        expected_stable_ids = {
            value for value in observed["action_stable_ids"].get(str(action_id), set()) if value
        }
        if expected_stable_ids and stable_id is None:
            return reject_control("stable_id_required")
        if stable_id is not None and str(stable_id) not in expected_stable_ids:
            return reject_control("stable_id_not_advertised")
        if handle is not None and str(handle) not in observed["handles"]:
            return {"ok": False, "error": "unknown_or_stale_visible_handle"}
        issuing_raw = observed["issuing_frame"]
        # A descriptor is the exact native owner/frame grant.  The trace also
        # carries a same-cycle legacy HUD frame for compatibility; rereading
        # it here would falsely revoke the descriptor before its request can
        # reach the native owner.  ``execute_semantic_act`` independently
        # binds the submitted request and its receipt to this exact frame.
        if not observed["native_interruption"] and not is_surface_action:
            try:
                current_raw = self._read_native_frame()
                run_id, frame_id, _, _, _ = self._frame(current_raw)
            except ValueError as exc:
                return {"ok": False, "error": str(exc)}
            if run_id != observed["run_id"] or frame_id != str(observation_id):
                return {"ok": False, "error": "stale_observation"}
        elif is_surface_action and str(action_id).startswith("activity."):
            # An activity surface can be a transient parent of the native
            # CANCEL_ACTIVITY_OR_IGNORE_QUERY prompt.  A prompt may become
            # the actual consuming owner after the parent descriptor was
            # returned as a successor.  Refresh this one continuation path
            # before dispatch so the cached parent cannot submit a request
            # that the child would correctly reject as wrong_surface.
            try:
                current_raw = self._read_native_frame()
            except ValueError as exc:
                return {"ok": False, "error": str(exc)}
            current_descriptor = self._surface_descriptor(current_raw)
            if current_descriptor is None or \
                    current_descriptor["run_id"] != observed["run_id"] or \
                    current_descriptor["surface_id"] != str(issuing_raw.get("surface_id", "")) or \
                    current_descriptor["frame_id"] != str(observation_id):
                return reject_control("stale_observation")
        else:
            # Do not reread here: a later world frame must not revoke the
            # native modal authority already advertised by this frame.
            current_raw = issuing_raw
        if handle is not None:
            identity = self._handles[str(handle)]["identity"]
            current_observation = current_raw.get("observation", {})
            visible = current_observation.get("visible_local", []) if isinstance(
                          current_observation, Mapping) else []
            if not any(isinstance(fact, Mapping) and self._identity(fact) == identity for fact in visible):
                return {"ok": False, "error": "stale_visible_handle"}
        if recovery is not None:
            safe = current_raw.get("safe_recovery")
            if not isinstance(safe, Mapping):
                return {"ok": False, "error": "unknown_native_modal"}
            modal_id = str(recovery.get("modal_id", ""))
            if modal_id != str(safe.get("modal_id", "")):
                return {"ok": False, "error": "stale_native_modal"}
            allowed = safe.get("actions")
            if isinstance(allowed, (str, bytes)) or not isinstance(allowed, list) or \
                    str(action_id) not in allowed:
                return {"ok": False, "error": "unauthorized_recovery_action"}
        if self._dispatch_advertised_action is None:
            return {"ok": False, "error": "native_action_dispatch_unavailable"}
        cancelled = self._cancel_result("not_dispatched", action_id=str(action_id),
                                        observation_id=str(observation_id))
        if cancelled is not None:
            return cancelled
        observed["used"] = True
        if parameters:
            receipt = self._dispatch_advertised_action(
                          issuing_raw, str(action_id), stable_id, parameters
                      )
        elif stable_id is None:
            receipt = self._dispatch_advertised_action(issuing_raw, str(action_id))
        else:
            receipt = self._dispatch_advertised_action(issuing_raw, str(action_id), stable_id)
        ended = self.observe_process_exit()
        if ended is not None:
            native = receipt.get("native_receipt") if isinstance(receipt, Mapping) else None
            matched = isinstance(native, Mapping) and native.get("accepted") is True and \
                native.get("run_id") == self._run_id and \
                str(native.get("requested_frame_id", native.get("frame_id", ""))) == str(observation_id) and \
                str(native.get("action_id", "")) == str(action_id)
            if matched and is_surface_action:
                matched = native.get("requested_run_id") == self._run_id and \
                    native.get("requested_surface_id") == issuing_raw.get("surface_id") and \
                    native.get("consuming_surface_id") == issuing_raw.get("surface_id") and \
                    native.get("consuming_frame_id", native.get("frame_id")) == str(observation_id)
            request = receipt.get("surface_request") if isinstance(receipt, Mapping) else None
            if matched and (stable_id is not None or parameters):
                matched = isinstance(request, Mapping) and request.get("stable_id", "") == str(stable_id or "") and \
                    dict(request.get("parameters", {})) == dict(parameters or {})
            exit_code = ended["surface"]["facts"].get("exit_code")
            exited_normally = type(exit_code) is int and exit_code == 0
            save_completion = native.get("native_save_completion") if isinstance(native, Mapping) else None
            save_completion_status = (
                str(save_completion.get("status", ""))
                if isinstance(save_completion, Mapping) else ""
            )
            confirmed = bool(matched and exited_normally and
                             (not save_completion_status or save_completion_status == "matched"))
            result = {"ok": confirmed, "state": "process_exited" if confirmed else "process_exit_unconfirmed",
                      "observation": ended, "native_receipt_matched": bool(matched),
                      "receipt": self._public_action_receipt(receipt)
                                 if isinstance(receipt, Mapping) else None,
                      "next_action": "run.witness",
                      "note": "Inspect the retained receipt separately; process exit does not establish saving or gameplay success."}
            if not confirmed:
                result["error"] = (
                    "native_save_failed_or_unproved" if save_completion_status and
                    save_completion_status != "matched" else
                    "game_process_exit_action_unconfirmed"
                )
            self._transcript.append({"kind": "action", "action_id": str(action_id),
                                     "observation_id": str(observation_id), "result": result})
            return result
        if isinstance(receipt, Mapping) and receipt.get("reason") == "player_cancelled":
            return {**self._fail_operation("player_cancelled", {
                "action_id": str(action_id), "observation_id": str(observation_id),
                "action_outcome": receipt.get("action_outcome", "unknown"),
                "cancellation": dict(receipt.get("cancellation", {})),
            }), "receipt": dict(receipt)}
        if not isinstance(receipt, Mapping):
            return self._fail_operation("native_receipt_missing", {"action_id": action_id})
        native = receipt.get("native_receipt")
        next_frame = receipt.get("_next_frame") or receipt.get("next_frame")
        if not isinstance(native, Mapping):
            if receipt.get("reason") == "native_surface_receipt_timeout" or receipt.get("action_outcome") == "unknown":
                # Missing acknowledgment does not prove rejection: native code
                # may already have acted. Keep this issuing frame consumed and
                # require a genuinely fresh owner instead of authorizing replay.
                observed["submission_outcome"] = "unknown"
                self._observations[str(observation_id)] = observed
                return {**self._fail_operation(str(receipt.get("reason") or "native_receipt_missing"), {
                    "action_id": str(action_id), "observation_id": str(observation_id),
                    "action_outcome": "unknown",
                }), "receipt": dict(receipt)}
            if receipt.get("accepted") is False:
                # The transport reached a defined native rejection before a
                # receipt could exist.  Keep that rejection observable: a
                # generic missing-receipt verdict would hide the first causal
                # divergence and invite an unsafe retry of the same action.
                observed["used"] = False
                return {
                    "ok": False,
                    "error": "native_action_rejected",
                    "receipt": dict(receipt),
                }
            return self._fail_operation("native_receipt_missing", {"action_id": action_id})
        if is_surface_action and str(action_id).startswith("world.move.") and \
                native.get("coordinate_space") == "absolute_ms" and \
                isinstance(native.get("surface_receipt"), Mapping):
            # Movement outcome and input acceptance are different facts: a
            # consumed movement can open a door without changing position.
            # Validate the actual surface receipt below; retain the original
            # coordinate receipt for movement bounds and player output.
            native = native["surface_receipt"]
        if is_macro_stop_decision:
            # A valid native rejection may name a different consuming owner
            # (stale frame/child takeover). Authenticate its requested identity,
            # but do not mislabel that honest rejection as receipt corruption.
            request_matches = self._native_receipt_run_matches(
                native, str(observed["run_id"]), surface_owned=is_surface_action
            ) and str(native.get("requested_frame_id", native.get("frame_id", ""))) == str(observation_id) and \
                native.get("action_id") == action_id and (
                    not is_surface_action or native.get("requested_surface_id") == issuing_raw.get("surface_id")
                )
            if not request_matches:
                return {**self._fail_operation("native_receipt_mismatch", {
                    "action_id": action_id, "observation_id": str(observation_id),
                    "native_receipt": dict(native), "unused_authority": "revoked",
                }), "receipt": dict(receipt)}
        if native.get("accepted") is not True:
            # A rejection whose consuming owner moved on (or whose frame is
            # explicitly stale) revokes this one-shot authority.  The native
            # receipt may include a successor frame, but that does not make
            # the original observation safe to replay: doing so would submit
            # against an owner that already rejected it.  Other semantic
            # rejections leave the unchanged frame available for a distinct
            # advertised action; exact replays remain idempotent in the
            # native request transport.
            rejection_reason = str(native.get("rejection_reason", ""))
            if rejection_reason not in {"wrong_surface", "stale_frame"}:
                observed["used"] = False
            if _refresh_message_close and action_id == "message_log.close" and \
                    rejection_reason == "stale_frame" and native.get("accepted") is False and \
                    handle is None and not parameters and recovery is None and \
                    self._native_receipt_run_matches(native, str(observed["run_id"]), surface_owned=True) and \
                    native.get("requested_frame_id") == str(observation_id) and \
                    native.get("requested_surface_id") == issuing_raw.get("surface_id") and \
                    native.get("action_id") == action_id:
                # Message population redraws the same menu after opening it.
                # Only a confirmed rejection permits a new close request;
                # never replay an accepted or uncertain native action.
                current = self._read_native_frame()
                descriptor = self._surface_descriptor(current)
                original = self._surface_descriptor(issuing_raw)
                if descriptor and original and descriptor["kind"] == original["kind"] == "message_log" and \
                        descriptor["run_id"] == original["run_id"] and \
                        descriptor["surface_id"] == original["surface_id"] and \
                        descriptor["frame_id"] != original["frame_id"] and \
                        any(action == candidate and action["id"] == action_id and action["enabled"] is True
                            for action in original["actions"] for candidate in descriptor["actions"]):
                    self._transcript.append({"kind": "action", "action_id": str(action_id),
                                             "observation_id": str(observation_id),
                                             "result": {"ok": False, "error": "native_action_rejected",
                                                        "receipt": self._public_action_receipt(receipt)}})
                    fresh = self._observe_surface(current)
                    return self.act(observation_id=fresh["observation_id"], action_id=action_id,
                                    stable_id=stable_id, _refresh_message_close=False)
            return {"ok": False, "error": "native_action_rejected", "receipt": dict(receipt)}
        native_frame_id = str(native.get(
            "requested_frame_id", native.get("frame_id", "")
        ))
        if native_frame_id != str(observation_id) or \
                str(native.get("action_id", "")) != str(action_id):
            return {**self._fail_operation("native_receipt_mismatch", {
                "action_id": action_id, "observation_id": str(observation_id),
                "native_receipt": dict(native), "unused_authority": "revoked",
            }), "receipt": dict(receipt)}
        if is_surface_action:
            surface_id = str(issuing_raw.get("surface_id", ""))
            surface_request = receipt.get("surface_request")
            adapter_bound_activity = str(action_id).startswith("activity.") and \
                isinstance(surface_request, Mapping) and \
                str(surface_request.get("run_id", "")) == str(observed["run_id"]) and \
                str(surface_request.get("surface_id", "")) == surface_id and \
                str(surface_request.get("frame_id", "")) == str(observation_id) and \
                str(surface_request.get("action_id", "")) == str(action_id)
            if (str(native.get("requested_surface_id", "")) != surface_id or \
                    str(native.get("consuming_surface_id", "")) != surface_id) and \
                    not adapter_bound_activity:
                return {**self._fail_operation("native_receipt_mismatch", {
                    "action_id": action_id, "observation_id": str(observation_id),
                    "native_receipt": dict(native), "unused_authority": "revoked",
                }), "receipt": dict(receipt)}
        if is_surface_action and issuing_raw.get("kind") == "world":
            # Persist the accepted World submission even when the archive has
            # compacted the consumed observation to its authority tombstone.
            consumed = self._observations.get(str(observation_id), {})
            consumed["submission_outcome"] = "accepted"
            self._observations[str(observation_id)] = consumed
        if isinstance(next_frame, Mapping):
            self._accept_wait_operation(
                observed=observed["public_state"], action_id=str(action_id),
                native_receipt=native, next_frame=next_frame, issuing_frame=issuing_raw,
            )
        issuing_prompt_payload = issuing_raw.get("payload", {})
        selected_prompt_label = next((str(candidate.get("label", "")) for candidate in
                                      issuing_raw.get("valid_actions", [])
                                      if isinstance(candidate, Mapping) and
                                      str(candidate.get("stable_id", "")) == str(stable_id or "")), "")
        same_frame_selection = (
            str(action_id) in {"menu.select", "overmap.choose_destination"} or
            (str(action_id) == "prompt.choose" and selected_prompt_label == "YES" and
             issuing_raw.get("kind") == "prompt" and isinstance(issuing_prompt_payload, Mapping) and
             "spotted! Cancel auto move?" in str(issuing_prompt_payload.get("text", "")))
        ) and isinstance(next_frame, Mapping) and \
            str(next_frame.get("frame_id", "")) == str(observation_id)
        native_auto_move_resumed = (
            is_surface_action and str(action_id) == "prompt.choose" and
            issuing_raw.get("kind") == "prompt" and
            isinstance(next_frame, Mapping) and
            str(next_frame.get("state", "")) == "native_auto_move_resumed" and
            next_frame.get("provenance") == "native_auto_move_resume"
        )
        if native_auto_move_resumed:
            prompt_payload = issuing_raw.get("payload", {})
            selected_label = next((str(candidate.get("label", "")) for candidate in
                                   issuing_raw.get("valid_actions", [])
                                   if isinstance(candidate, Mapping) and
                                   str(candidate.get("stable_id", "")) == str(stable_id or "")), "")
            travel = next_frame.get("native_travel_receipt")
            resume_proven = (
                selected_label == "NO" and isinstance(prompt_payload, Mapping) and
                "spotted! Cancel auto move?" in str(prompt_payload.get("text", "")) and
                isinstance(travel, Mapping) and str(travel.get("run_id", "")) == str(observed["run_id"]) and
                str(travel.get("state", "")) == "resumed" and
                travel.get("destination_present") is True and
                travel.get("destination_cleared") is False and bool(str(travel.get("travel_id", "")))
            )
            if not resume_proven:
                return self._fail_operation("native_auto_move_resume_unproven", {
                    "action_id": str(action_id), "native_receipt": dict(native),
                    "next_frame": dict(next_frame), "unused_authority": "revoked",
                })
            # The prompt has consumed its one input.  Native travel now owns
            # the next turn, so returning the cached prompt as an actionable
            # successor would authorize an unsafe replay of NO.
            result = {
                "ok": True,
                "receipt": self._public_action_receipt(receipt),
                "expected_postcondition": "accepted_native_auto_move_resume_then_later_observation",
                "evidence_effect": "native_travel_resume_receipt_persisted",
                "continuation": {"state": "released"},
            }
            self._transcript.append({
                "kind": "action", "action_id": str(action_id), "stable_id": stable_id,
                "observation_id": str(observation_id), "result": result,
            })
            return result
        if not isinstance(next_frame, Mapping) and is_surface_action and \
                str(action_id).startswith("activity."):
            # The semantic activity owner can accept IGNORE/CONTINUE while
            # leaving successor publication to the native wait loop.  The
            # transport's surface_request still authenticates the consumed
            # owner above; obtain the post-receipt owner once instead of
            # treating its omitted successor as a missing receipt.
            try:
                next_frame = dict(self._read_native_frame())
            except ValueError as exc:
                return {**self._fail_operation(str(exc), {
                    "action_id": action_id, "exception_type": type(exc).__name__,
                }), "receipt": dict(receipt)}
        if not isinstance(next_frame, Mapping) or ( not same_frame_selection and
                str(next_frame.get("frame_id", "")) == str(observation_id) ):
            if receipt.get("reason") == "native_surface_successor_timeout":
                return self._fail_operation("native_surface_successor_timeout", {
                    "action_id": str(action_id),
                    "native_receipt": dict(native),
                    "receipt": dict(receipt),
                })
            return self._fail_operation("fresh_observation_missing", {"action_id": action_id})
        native_wait_activity = is_surface_action and str(action_id).startswith("wait.") and \
            str(next_frame.get("state", "")) == "wait_activity" and \
            native.get("provenance") == "native_wait_duration_legacy_receipt"
        if is_surface_action and self._surface_descriptor(next_frame) is None and not native_wait_activity:
            return self._fail_operation("fresh_observation_missing", {"action_id": action_id})
        if str(action_id) in {"activity.ignore", "activity.continue"} and \
                issuing_raw.get("state") == "activity_distraction" and \
                ( issuing_raw.get("provenance") == "native_activity_distraction_query" or
                  issuing_raw.get("producer") == "activity_distraction_query" ) and \
                self._continuation is not None and \
                self._continuation.get("phase") == "awaiting_native_completion":
            self._continuation["post_activity_recovery_pending"] = True
        if recovery is not None and issuing_raw.get("provenance") == "native_semantic_ui_trace" and \
                self._continuation is not None and \
                self._continuation.get("phase") == "awaiting_native_completion":
            safe = issuing_raw.get("safe_recovery")
            activity_bridge = safe.get("activity_bridge") if isinstance(safe, Mapping) else None
            if isinstance(activity_bridge, Mapping) and \
                    str(next_frame.get("state", "")) == "activity_distraction" and \
                    next_frame.get("provenance") == "native_activity_distraction_query" and \
                    str(next_frame.get("activity_type", "")) == str(activity_bridge.get("type", "")) and \
                    str(activity_bridge.get("action_id", "")) in next_frame.get("valid_actions", []):
                self._safe_activity_bridge = {
                    "run_id": observed["run_id"],
                    "frame_id": str(next_frame.get("frame_id", "")),
                    "activity_type": str(activity_bridge["type"]),
                    "action_id": str(activity_bridge["action_id"]),
                    "modal_id": str(recovery.get("modal_id", "")),
                }
        native_activity_return = (
            next_frame.get("provenance") == "native_activity_distraction_return" and
            str( next_frame.get( "state", "" ) ) in {"activity_resumed", "activity_stopped"}
        )
        if native_activity_return:
            # IGNORE acknowledges the native distraction but does not finish
            # the interrupted wait.  There is consequently no avatar frame to
            # publish yet.  Keep the bound continuation alive and require the
            # next game.observe to receive a later native avatar observation;
            # turning this receipt into an empty observation would fabricate
            # sight while treating it as a failed action strands the wait.
            continuation = self._continuation
            if (not is_macro_stop_decision and (continuation is None or
                    continuation.get("phase") != "awaiting_native_completion")) or \
                    issuing_raw.get("state") != "activity_distraction" or \
                    ( issuing_raw.get("provenance") != "native_activity_distraction_query" and
                      issuing_raw.get("producer") != "activity_distraction_query" ):
                return self._fail_operation("unexpected_native_activity_return", {
                    "action_id": action_id,
                    "unused_authority": "revoked",
                })
            result: Dict[str, Any] = {
                "ok": True,
                "receipt": self._public_action_receipt(receipt),
                "expected_postcondition": "accepted_native_return_then_later_avatar_observation",
                "evidence_effect": "native_transition_receipt_persisted",
                "continuation": {"state": "released" if is_macro_stop_decision else "awaiting_native_completion"},
            }
            self._transcript.append({
                "kind": "action", "action_id": str(action_id),
                "observation_id": str(observation_id), "result": result,
            })
            return result
        operation = self._active_operation
        if (isinstance(operation, Mapping) and operation.get("state") not in
                {"cancelled", "completed", "outcome_unknown"} and
                issuing_raw.get("payload", {}).get("title") == "CANCEL_ACTIVITY_OR_IGNORE_QUERY" and
                next_frame.get("kind") == "world"):
            selected = [a for a in issuing_raw.get("valid_actions", [])
                        if a.get("id") == action_id and a.get("stable_id") == stable_id]
            if len(selected) == 1 and selected[0].get("label") == "YES":
                # A native acknowledged stop settles this wait, not its duration.
                # It uses the same consumed owner/receipt as the ordinary action.
                try:
                    operation = self._stopped_wait_operation(operation, issuing_raw,
                        {"action": "game.act", "action_id": action_id,
                         "stable_id": stable_id, "observation_id": issuing_raw["frame_id"]},
                        native, next_frame)
                except ValueError as exc:
                    return {**self._fail_operation(str(exc), {"exception_type": type(exc).__name__}),
                            "receipt": dict(receipt)}
                if operation is not None:
                    self._active_operation = operation
                    self._transcript.append({"kind": "operation_collection", "operation": dict(operation),
                                             "action_outcome": "accepted", "native_receipt": dict(native)})
        try:
            # A semantic menu selection changes the native highlight but does
            # not leave its owner.  Its same-frame receipt is therefore the
            # exact postcondition; demanding a fabricated successor would
            # turn a valid native selection into a false failure.
            ended = self.observe_process_exit()
            if ended is not None:
                fresh = ended
            elif same_frame_selection:
                fresh = self._observe_surface(next_frame) if self._surface_descriptor(next_frame) else dict(observed["public_state"])
            # Keep the receipt's immediate successor as evidence, but present
            # a newer native owner when redraw has already populated the menu.
            # Raw compatibility frames cannot replace an actionable descriptor.
            elif self._surface_descriptor(next_frame):
                current = self._read_native_frame()
                display_frame = next_frame
                successor_offset = next_frame.get("_event_offset", -1)
                current_offset = current.get("_event_offset", -1)
                if current.get("run_id") == next_frame.get("run_id") and \
                        isinstance(successor_offset, int) and successor_offset >= 0 and \
                        isinstance(current_offset, int) and current_offset > successor_offset and \
                        self._surface_descriptor(current):
                    display_frame = current
                fresh = self._observe_surface(display_frame)
            elif native_wait_activity:
                # A duration selection immediately hands control to native
                # wait_activity.  It has no actions, but is the authentic
                # successor that carries the bounded wait until a later
                # native World frame proves completion.  It deliberately has
                # no avatar payload, so projecting it through _observe()
                # would incorrectly demand a renderable World observation.
                fresh = {
                    "schema": "caol-cockpit-observation-v2",
                    "observation_id": str(next_frame.get("frame_id", "")),
                    "frame_id": str(next_frame.get("frame_id", "")),
                    "run_id": str(next_frame.get("run_id", observed["run_id"])),
                    "surface_id": "",
                    "game_minutes": next_frame.get("game_minutes"),
                    "surface": {"family": "Legacy", "kind": "wait_activity", "facts": {}, "breadcrumbs": [], "actions": []},
                    "breadcrumbs": [],
                    "advertised_actions": [],
                    "advertised_action_details": [],
                    "expected_postcondition": "accepted_native_wait_then_later_avatar_observation",
                    "evidence_effect": "native_transition_receipt_persisted",
                }
            else:
                fresh = self.observe()
        except ValueError as exc:
            return {**self._fail_operation(str(exc), {"exception_type": type(exc).__name__}),
                    "receipt": dict(receipt)}
        result: Dict[str, Any] = {
            "ok": True, "receipt": self._public_action_receipt(receipt),
            "expected_postcondition": "matching_native_receipt_and_fresh_observation",
            "evidence_effect": "native_transition_receipt_persisted",
            "observation": fresh,
        }
        projection = self._operation_projection(fresh)
        if projection is not None:
            result["operation"] = projection
        if recovery is not None:
            result["recovery_receipt"] = result["receipt"]
        self._transcript.append({
            "kind": "action", "action_id": str(action_id),
            "stable_id": stable_id,
            "observation_id": str(observation_id), "result": result,
        })
        continuation = self._continuation
        if continuation is not None:
            operation = self._active_operation
            pending_wait_menu = isinstance(operation, Mapping) and \
                operation.get("kind") == "wait" and \
                operation.get("requested_duration_game_minutes") is None and \
                (str(action_id) == "menu.choose" or
                 (str(action_id) == "world.wait" and
                  (str(next_frame.get("kind", "")) == "menu" or
                   str(next_frame.get("state", "")) in {
                       "wait_mode_choice", "wait_duration_choice",
                   })))
            if pending_wait_menu:
                # Current semantic menu descriptors use ``kind: menu`` rather
                # than the older wait_* state names.  Both are an accepted
                # pre-duration part of the same operation: no game-time
                # progress is owed until the duration action reaches native
                # activity, and a new menu owner is not a player decision.
                continuation["observation_id"] = str(fresh.get("observation_id", ""))
                continuation["phase"] = "awaiting_wait_dispatch"
                result["continuation"] = {"state": "awaiting_wait_dispatch"}
                return result
            wait_state, _ = self._collect_wait_operation(fresh)
            if wait_state in {"running", "decision"}:
                # Modern semantic activity/prompt owners carry no legacy
                # wait_* state or distraction provenance.  Classify the
                # accepted operation before asking it to prove elapsed time:
                # an immediate interruption legitimately consumes no turn.
                continuation["phase"] = "awaiting_native_completion"
                continuation["observation_id"] = str(fresh.get("observation_id", ""))
                if wait_state == "running":
                    continuation["activity_frame_id"] = str(fresh.get("observation_id", ""))
                result["continuation"] = {"state": "awaiting_native_completion"}
                return result
            if str( next_frame.get( "state", "" ) ) in {
                    "wait_mode_choice", "wait_duration_choice",
            }:
                # Opening the native wait menus is part of the same bounded
                # wait transaction, but advances no game time by itself.
                # Carry the one evidence-derived authority to its fresh menu
                # observation; only the later wait activity may settle its
                # progress obligation.
                continuation["observation_id"] = str( fresh.get( "observation_id", "" ) )
                continuation["phase"] = "awaiting_wait_dispatch"
                result["continuation"] = {"state": "awaiting_wait_dispatch"}
                return result
            if str(issuing_raw.get("state", "")) != "wait_activity" and \
                    str(next_frame.get("state", "")) == "wait_activity":
                continuation["phase"] = "awaiting_native_completion"
                continuation["activity_frame_id"] = str(fresh.get("observation_id", ""))
                result["continuation"] = {"state": "awaiting_native_completion"}
                return result
            if continuation.get("phase") == "awaiting_wait_dispatch" and \
                    ( next_frame.get("provenance") in {
                          "native_activity_distraction_query", "native_semantic_ui_trace",
                      } or ( next_frame.get("state") == "activity_distraction" and
                             next_frame.get("producer") == "activity_distraction_query" ) ):
                # A native interruption can occur as soon as the duration is
                # dispatched, before the activity frame becomes observable.
                # Its advertised recovery is part of this same bounded wait;
                # carry the authority to exactly that fresh interruption frame.
                continuation["observation_id"] = str(fresh.get("observation_id", ""))
                continuation["phase"] = "awaiting_native_completion"
                result["continuation"] = {"state": "awaiting_native_completion"}
                return result
            if continuation.get("phase") == "awaiting_native_completion" and \
                    issuing_raw.get("provenance") in {
                        "native_activity_distraction_query", "native_semantic_ui_trace",
                    }:
                continuation["observation_id"] = str(fresh.get("observation_id", ""))
                result["continuation"] = {"state": "awaiting_native_completion"}
                return result
            self._continuation = None
            before = self._signal_value(observed["public_state"], continuation["expected_signal"])
            after = self._signal_value(fresh, continuation["expected_signal"])
            if continuation["progress_required"] and before == after and not self._finer_clock_progress(
                    observed["public_state"], fresh, continuation["expected_signal"]):
                return self._fail_operation("proved_no_progress", {
                    "expected_signal": continuation["expected_signal"],
                    "before": before, "after": after,
                    "unused_authority": "revoked",
                })
            if after is not None and after > continuation["start"] + continuation["maximum"]:
                return self._fail_operation("derived_bound_exhausted", {
                    "expected_signal": continuation["expected_signal"],
                    "observed": after, "bound": continuation,
                    "unused_authority": "none",
                })
        return result

    def player_fire_setup(self, *, observation_id: str,
                          player_fire_setup: Mapping[str, Any]) -> Dict[str, Any]:
        """Run the bounded normal-UI brazier/lighter transaction.

        The worker supplies an intent, never physical bindings.  Its native UI
        owner must return a fresh source frame that independently shows the
        player-created brazier and fire result; a screenshot, a fixture field,
        or a key sequence alone cannot satisfy this transaction.
        """
        if self._state != "active":
            return {"ok": False, "error": "live_session_finished", "final": self._final_report}
        if not self._binding_matches():
            return self._fail_operation("binding_drift", {"unused_authority": "revoked"})
        observed = self._observations.get(str(observation_id))
        if observed is None or observed["used"]:
            return {"ok": False, "error": "unknown_or_stale_observation"}
        if self._dispatch_player_fire_setup is None:
            return {"ok": False, "error": "player_fire_setup_unavailable"}
        if str(player_fire_setup.get("intent", "")) != "deploy_and_ignite_brazier":
            return {"ok": False, "error": "unsupported_player_fire_setup_intent"}
        try:
            current_raw = self._read_native_frame()
            run_id, frame_id, _, _, _ = self._frame(current_raw)
        except ValueError as exc:
            return {"ok": False, "error": str(exc)}
        if run_id != observed["run_id"] or frame_id != str(observation_id):
            return {"ok": False, "error": "stale_observation"}
        observed["used"] = True
        receipt = self._dispatch_player_fire_setup(current_raw)
        if not isinstance(receipt, Mapping):
            return self._fail_operation("player_fire_setup_receipt_missing", {})
        native = receipt.get("native_receipt")
        next_frame = receipt.get("next_frame")
        if not isinstance(native, Mapping) or native.get("accepted") is not True or \
                native.get("frame_id") != str(observation_id) or \
                native.get("action_id") != "player.fire.setup":
            return {"ok": False, "error": "player_fire_setup_rejected", "receipt": dict(receipt)}
        if not isinstance(next_frame, Mapping) or \
                str(next_frame.get("frame_id", "")) == str(observation_id):
            return self._fail_operation("player_fire_setup_fresh_result_missing", {})
        try:
            fresh = self.observe()
        except ValueError as exc:
            return {**self._fail_operation(str(exc), {"exception_type": type(exc).__name__}),
                    "receipt": dict(receipt)}
        result = {
            "ok": True,
            "receipt": dict(receipt),
            "expected_postcondition": "player_created_f_brazier_and_fd_fire_in_fresh_native_observation",
            "evidence_effect": "normal_player_ui_transaction_and_native_result_persisted",
            "observation": fresh,
        }
        self._transcript.append({
            "kind": "action", "action_id": "player.fire.setup",
            "observation_id": str(observation_id), "result": result,
        })
        return result

    def _r019_receipt(
        self, matrix: Mapping[str, Any], *, require_primitive_dispatch: bool,
    ) -> Optional[Dict[str, Any]]:
        role = str(matrix.get("role", "")).strip()
        off_switch = role.removeprefix("off:") if role.startswith("off:") else ""
        if role not in {"guarded", "primitive"} and off_switch not in {
                "master_enabled", "enabled"}:
            return None
        keep_watch_calls = sum(
            entry.get("kind") == "keep_watch" for entry in self._transcript
            if isinstance(entry, Mapping)
        )
        off_calls = [entry for entry in self._transcript
                     if isinstance(entry, Mapping) and entry.get("kind") == "keep_watch_off"]
        action_calls = sum(
            entry.get("kind") == "action" and isinstance(entry.get("result"), Mapping) and
            entry["result"].get("ok") is True for entry in self._transcript
            if isinstance(entry, Mapping)
        )
        if role in {"guarded", "primitive"} and (role == "guarded") != bool(keep_watch_calls):
            return None
        if off_switch and (keep_watch_calls or len(off_calls) != 1 or
                           off_calls[0].get("switch") != off_switch or
                           (require_primitive_dispatch and not action_calls)):
            return None
        if off_switch and (not str(matrix.get("clean_start_identity", "")).strip() or
                           not str(matrix.get("source_identity", "")).strip()):
            return None
        receipt = {**dict(matrix),
                   "role_receipt": {
                       "schema": "caol-r019-role-receipt-v1", "role": role,
                       "run_id": self._run_id, "binding_id": self._binding_id,
                   },
                   "round_trip_receipt": {
                       "schema": "caol-r019-round-trip-receipt-v1",
                       "model": {"count": keep_watch_calls if role == "guarded" else action_calls,
                                 "measurement": "cockpit transcript decision entries"},
                       "tool": {"count": action_calls,
                                "measurement": "accepted native dispatch receipts"},
                   }}
        if off_switch:
            receipt["off_switch_receipt"] = {
                "schema": "caol-r019-off-switch-receipt-v1", "switch": off_switch,
                "native_dispatch_count": 0, "guarded_recipe_dispatch_count": 0,
                "primitive_native_dispatch_count": action_calls,
                "guarded_handling_count": 0, "hidden_batching": False,
                "native_receipt_actions": [
                    str(entry.get("action_id", "")) for entry in self._transcript
                    if isinstance(entry, Mapping) and entry.get("kind") == "action"
                ],
            }
        return receipt

    def _diagnostic_terminal_receipt(
        self, *, observed: Mapping[str, Any], reason: str,
        r019_acceptance_matrix: Optional[Mapping[str, Any]],
    ) -> Optional[Dict[str, Any]]:
        """Accept the one descriptor-declared zero-credit scheduler stop only.

        This is deliberately not a generic continuation escape hatch.  The
        native wait remains incomplete; this narrow diagnostic terminal merely
        lets its due-turn observation be sealed after the declared popup has
        been acknowledged.
        """
        declared = self._diagnostic_terminal
        if not declared:
            return None
        if r019_acceptance_matrix is not None or self._witness_charter is not None:
            return None
        expected_kind = "r019_scheduler_due_popup_acknowledgement"
        eoc = str(declared.get("scheduler_eoc", "")).strip()
        expected_reason = str(declared.get("stop_reason", "")).strip()
        expected_action = str(declared.get("popup_action", "")).strip()
        if declared.get("kind") != expected_kind or not eoc or not expected_reason or \
                expected_action != "modal.acknowledge" or declared.get("gameplay_credit") is not False:
            return None
        if reason != expected_reason:
            return None
        compact = observed.get("public_state", {}).get("compact_log", {})
        if not isinstance(compact, Mapping) or compact.get("first_divergence") is not None or \
                compact.get("contradictory_evidence") or compact.get("unsafe") is True:
            return None
        traces = compact.get("scheduler_trace")
        if not isinstance(traces, list) or len(traces) != 1 or \
                compact.get("scheduler_trace_total", len(traces)) != 1 or \
                compact.get("scheduler_trace_truncated") is True:
            return None
        trace = traces[0]
        if not isinstance(trace, Mapping) or trace.get("eoc") != eoc or \
                trace.get("decision") != "due" or \
                trace.get("due_turn") != trace.get("current_turn") or \
                trace.get("current_turn") != observed.get("public_state", {}).get("observed_turn"):
            return None
        raw = observed.get("issuing_frame")
        if not isinstance(raw, Mapping) or raw.get("provenance") != "native_activity_distraction_query" or \
                raw.get("state") != "activity_distraction" or raw.get("activity_type") != "eoc":
            return None
        popup_observations = [
            entry for entry in self._transcript
            if isinstance(entry, Mapping) and entry.get("kind") == "observation" and
            isinstance(entry.get("value"), Mapping) and
            entry["value"].get("advertised_actions") == [expected_action]
        ]
        acknowledgements = [
            entry for entry in self._transcript
            if isinstance(entry, Mapping) and entry.get("kind") == "action" and
            entry.get("action_id") == expected_action and isinstance(entry.get("result"), Mapping) and
            entry["result"].get("ok") is True
        ]
        if len(popup_observations) != 1 or len(acknowledgements) != 1:
            return None
        popup_id = str(popup_observations[0]["value"].get("observation_id", ""))
        acknowledgement = acknowledgements[0]
        receipt = acknowledgement["result"].get("receipt")
        native = receipt.get("native_receipt") if isinstance(receipt, Mapping) else None
        popup_instance = popup_id.split(":semantic-ui:", 1)[-1].split(":", 1)[0]
        if not popup_id or ":semantic-ui:" not in popup_id or \
                acknowledgement.get("observation_id") != popup_id or not isinstance(native, Mapping) or \
                native.get("accepted") is not True or native.get("frame_id") != popup_id or \
                native.get("action_id") != expected_action or \
                native.get("semantic_ui_instance_id") != popup_instance:
            return None
        return {
            "schema": "caol-r019-scheduler-diagnostic-terminal-receipt-v1",
            "scheduler_eoc": eoc,
            "due_turn": trace.get("due_turn"),
            "popup_observation_id": popup_id,
            "popup_instance_id": popup_instance,
            "acknowledgement_action": expected_action,
            "gameplay_credit": False,
        }

    def _reporting_exit_refusal(self) -> Optional[Dict[str, Any]]:
        # Reporting is not native termination. Recheck even after sealing: an
        # old exit observation cannot authorize finalizing a replacement game.
        # Pure in-memory channels have neither a native reader nor a process finalizer.
        if self._read_process_state is None and self._finalize_session is None:
            return None
        process = dict(self._read_process_state()) if self._read_process_state else {}
        if (process.get("alive") is False and process.get("run_id") == self._run_id
                and isinstance(process.get("pid"), int) and process["pid"] > 0
                and process.get("identity_status") not in {"identity_changed", "identity_unavailable"}
                and self._binding_matches()):
            return None
        return {"ok": False, "error": "native_exit_required_before_reporting",
                "native_process": process or {"alive": "unknown"},
                "next": "Keep the game and save intact. Use the currently advertised native save/quit action when authorized; then look to observe exit. Live evidence remains available through inspect, evidence, messages and status. A historical sealed journal stays immutable; return that exact held state to its owner."}

    def seal_witness_journal(
        self, *, observation_id: str, stop_reason: str, unused_authority: str,
    ) -> Dict[str, Any]:
        """Seal immutable evidence after the bound native game has exited."""
        refusal = self._reporting_exit_refusal()
        if refusal is not None:
            return refusal
        if self._witness_charter is None:
            # An ordinary selected experiment still owns an honest immutable
            # journal. Proof acceptance remains the later witness validation;
            # missing duplicate prose cannot erase the actual run evidence.
            self._witness_charter = normalize_witness_charter({
                "claim": "Retain the actual selected run outcome",
                "material_proof": "Bound native observations, requests, receipts and saved state",
                "current_uncertainty": "Outcome acceptance requires review of this journal",
            })
        if self._state != "active":
            return {"ok": False, "error": "live_session_not_actionable"}
        observed = self._observations.get(str(observation_id))
        if observed is None or observed["used"]:
            return {"ok": False, "error": "unknown_or_stale_observation"}
        reason = str(stop_reason).strip()
        disposition = str(unused_authority).strip()
        if not reason or not disposition:
            return {"ok": False, "error": "witness_requires_reason_and_unused_authority"}
        if self._continuation is not None:
            return {"ok": False, "error": "continuation_incomplete"}
        if not self._binding_matches():
            return self._fail_operation("binding_drift", {"unused_authority": "revoked"})
        terminal = {
            "observation_id": str(observation_id),
            "stop_reason": reason,
            "unused_authority": disposition,
            "cleanup": {
                "owner": "scenario_terminalization",
                "status": "deferred_to_scenario_terminalization",
            },
        }
        try:
            self._sealed_witness_terminal = terminal
            self._sealed_journal = build_evidence_journal(
                charter=self._witness_charter,
                identity={
                    **self._witness_identity,
                    "run_id": self._run_id,
                    "binding_id": self._binding_id,
                },
                transcript=self._transcript,
                terminal=terminal,
                evidence_ceiling=self._witness_evidence_ceiling,
            )
        except WitnessError as exc:
            return {"ok": False, "error": str(exc)}
        self._state = "witnessing"
        return {
            "ok": True,
            "result": {
                "action": "TERMINAL SEAL / REPORT",
                "native_process": dict(self._read_process_state()) if self._read_process_state else {"owned_native_process": False},
                "save_evidence": "Use retained native save facts; exit alone does not establish a save.",
                "charter": dict(self._witness_charter),
                "evidence_journal": dict(self._sealed_journal),
                "next_calls": ["run.finish"],
            },
        }

    def _outcome_citation_state(self, observation_id: str) -> Optional[Mapping[str, Any]]:
        """Read retained facts without reviving a consumed input grant."""
        record = self._observations.get(observation_id)
        if not isinstance(record, Mapping) or record.get("run_id") != self._run_id:
            return None
        if self.archive is not None:
            if self.archive.run_id != self._run_id or self.archive.binding_id != self._binding_id:
                return None
            entry = self._transcript.lookup(observation_id)
        else:
            entry = next((entry for entry in reversed(self._transcript)
                          if entry.get("kind") == "observation" and
                          entry.get("value", {}).get("observation_id") == observation_id), None)
        if not isinstance(entry, Mapping) or entry.get("kind") != "observation":
            return None
        state = entry.get("value")
        if not isinstance(state, Mapping) or state.get("observation_id") != observation_id or \
                state.get("run_id") != self._run_id:
            return None
        return state

    def finish(
        self, *, observation_id: str, stop_reason: str, unused_authority: str,
        r019_acceptance_matrix: Optional[Mapping[str, Any]] = None,
        witness: Optional[Mapping[str, Any]] = None,
        outcome: Optional[Mapping[str, Any]] = None,
    ) -> Dict[str, Any]:
        refusal = self._reporting_exit_refusal()
        if refusal is not None:
            return refusal
        if self._state not in {"active", "witnessing"}:
            return {"ok": False, "error": "live_session_finished", "final": self._final_report}
        observed = self._observations.get(str(observation_id))
        if observed is None or observed["used"]:
            return {"ok": False, "error": "unknown_or_stale_observation"}
        reason = str(stop_reason).strip()
        disposition = str(unused_authority).strip()
        if not reason or not disposition:
            return {"ok": False, "error": "finish_requires_reason_and_unused_authority"}
        if not self._binding_matches():
            return self._fail_operation("binding_drift", {"unused_authority": "revoked"})
        if r019_acceptance_matrix is not None and not isinstance(r019_acceptance_matrix, Mapping):
            return {"ok": False, "error": "r019_acceptance_matrix must be an object"}
        reported_outcome = None
        if outcome is not None:
            if not isinstance(outcome, Mapping) or not isinstance(outcome.get("summary"), str) or \
                    not outcome["summary"].strip() or outcome.get("verdict") not in {"positive", "negative", "inconclusive"}:
                return {"ok": False, "error": "outcome_requires_summary_and_verdict"}
            unknowns = outcome.get("unknowns", [])
            citations = outcome.get("citations", [])
            if not isinstance(unknowns, list) or any(not isinstance(value, str) for value in unknowns) or \
                    not isinstance(citations, list):
                return {"ok": False, "error": "outcome_unknowns_and_citations_must_be_lists"}
            resolved = []
            for citation in citations:
                if not isinstance(citation, Mapping):
                    return {"ok": False, "error": "outcome_citation_must_be_an_object"}
                source_id = str(citation.get("observation_id", ""))
                source = self._outcome_citation_state(source_id)
                fields = citation.get("select", [])
                if source is None:
                    return {"ok": False, "error": "outcome_citation_observation_unavailable", "observation_id": source_id}
                if not isinstance(fields, list) or any(not isinstance(field, str) or not field for field in fields):
                    return {"ok": False, "error": "outcome_citation_select_requires_paths"}
                try:
                    values = {field: citation_value(source, field) for field in fields}
                except WitnessError as error:
                    return {"ok": False, "error": str(error)}
                resolved.append({"observation_id": source_id, "run_id": self._run_id,
                                 "binding_id": self._binding_id, "values": values})
            reported_outcome = {"summary": outcome["summary"].strip(), "verdict": outcome["verdict"],
                                "unknowns": list(unknowns), "citations": resolved,
                                "attribution": "player_report", "proof_promotion_authority": False}
        witness_validation: Optional[Dict[str, Any]] = None
        if witness is not None:
            if self._sealed_journal is None and self._state == "active":
                sealed = self.seal_witness_journal(observation_id=observation_id,
                    stop_reason=reason, unused_authority=disposition)
                if not sealed.get("ok"):
                    return sealed
            if self._sealed_journal is None or self._state != "witnessing":
                return {"ok": False, "error": "witness_journal_must_be_sealed_before_finish"}
            if not isinstance(witness, Mapping):
                return {"ok": False, "error": "witness_statement_required"}
            sealed_terminal = self._sealed_witness_terminal or {}
            if reason != sealed_terminal.get("stop_reason") or \
                    disposition != sealed_terminal.get("unused_authority"):
                return {"ok": False, "error": "finish_does_not_match_sealed_witness_terminal"}
            try:
                if witness.get("schema") == "caol-playtest-witness-bundle-v1":
                    witness_validation = validate_witness_bundle(
                        charter=self._witness_charter,
                        journal=self._sealed_journal,
                        bundle=witness,
                    )
                else:
                    witness_validation = validate_witness_statement(
                        charter=self._witness_charter,
                        journal=self._sealed_journal,
                        statement=witness,
                    )
            except WitnessError as exc:
                return {"ok": False, "error": str(exc)}
        witness_promoted_target = (
            isinstance(witness_validation, Mapping) and
            witness_validation.get("witness", {}).get("verdict") == "proved"
        )
        if reason == "target_predicate_proved" and reported_outcome is None and not witness_promoted_target:
            return {"ok": False, "error": "target_predicate_proved_requires_validated_witness"}
        r019_receipt: Optional[Dict[str, Any]] = None
        if isinstance(r019_acceptance_matrix, Mapping):
            r019_receipt = self._r019_receipt(
                r019_acceptance_matrix, require_primitive_dispatch=True,
            )
            if r019_receipt is None:
                role = str(r019_acceptance_matrix.get("role", "")).strip()
                if role not in {"guarded", "primitive", "off:master_enabled", "off:enabled"}:
                    return {"ok": False, "error": "r019_role_must_be_guarded_primitive_or_off_switch"}
                return {"ok": False, "error": "r019_role_does_not_match_live_transcript"}
        raw = observed.get("issuing_frame")
        hostile_stop = (
            reason == "hostile_spotted_near" and
            isinstance(r019_receipt, Mapping) and
            r019_receipt.get("role") == "off:master_enabled" and
            isinstance(raw, Mapping) and
            raw.get("provenance") == "native_activity_distraction_query" and
            raw.get("state") == "activity_distraction" and
            raw.get("activity_type") == "hostile_spotted_near" and
            "activity.ignore" in observed.get("actions", set()) and
            self._continuation is not None and
            self._continuation.get("observation_id") == str(observation_id)
        )
        diagnostic_terminal = self._diagnostic_terminal_receipt(
            observed=observed, reason=reason, r019_acceptance_matrix=r019_acceptance_matrix,
        )
        if self._continuation is not None and not hostile_stop and diagnostic_terminal is None:
            return {"ok": False, "error": "continuation_incomplete"}
        if hostile_stop:
            # This is the only terminal path that may leave an activity
            # interruption unanswered.  The active native frame is retained
            # as the post-stop observation; no recovery action is consumed.
            continuation = dict(self._continuation)
            pre_wait_minutes = continuation.get("pre_wait_game_minutes")
            interruption_minutes = raw.get("game_minutes")
            maximum = continuation.get("maximum")
            valid_times = (
                isinstance(pre_wait_minutes, (int, float)) and not isinstance(pre_wait_minutes, bool) and
                isinstance(interruption_minutes, (int, float)) and not isinstance(interruption_minutes, bool) and
                isinstance(maximum, (int, float)) and not isinstance(maximum, bool) and
                raw.get("calendar_time_source") == "native_activity_distraction_query" and
                interruption_minutes > pre_wait_minutes and
                interruption_minutes - pre_wait_minutes <= maximum
            )
            if not valid_times:
                return self._fail_operation("r019_hostile_partial_progress_unproved", {
                    "observation_id": str(observation_id),
                    "pre_wait_game_minutes": pre_wait_minutes,
                    "interruption_game_minutes": interruption_minutes,
                    "calendar_time_source": raw.get("calendar_time_source"),
                    "unused_authority": "revoked",
                })
            partial_progress = interruption_minutes - pre_wait_minutes
            self._continuation = None
        if diagnostic_terminal is not None:
            self._continuation = None
        # A reported gameplay result is independent of formal proof.  Only a
        # validated proved witness can authorize the reserved reason/receipt;
        # a caller-supplied reason is never proof authority.
        canonical_reason = "outcome_reported" if reported_outcome is not None else reason
        if witness_promoted_target:
            canonical_reason = "target_predicate_proved"
        target_receipt: Dict[str, Any] = {}
        if witness_promoted_target:
            target_receipt = {
                "schema": "caol-cockpit-target-receipt-v1",
                "run_id": self._run_id,
                "binding_id": self._binding_id,
                "step_label": self._proof_step_label,
                "step_index": self._proof_step_index,
                "observation_id": str(observation_id),
                "observed_game_minutes": observed["public_state"].get("game_minutes"),
                "stop_reason": canonical_reason,
            }
        return {"ok": True, "result": self._stop(canonical_reason, {
            "observation_id": str(observation_id),
            "unused_authority": disposition,
            **({"abort_requested": True, "abort_cleanup": self._abort_result}
               if self._abort_result is not None else {}),
            **({"explicit_player_quit": True, "explicit_player_abort": True}
               if self._abort_result is not None and
               _abort_cleanup_initiated(self._abort_result) else {}),
            **({"gameplay_outcome": reported_outcome} if reported_outcome is not None else {}),
            **({"requested_stop_reason": reason} if canonical_reason != reason else {}),
            **({"target_receipt": target_receipt} if target_receipt else {}),
            **({"r019_hostile_stop_receipt": {
                "schema": "caol-r019-off-hostile-stop-receipt-v1",
                "type": "hostile_spotted_near",
                "advertised_action": "activity.ignore",
                "advertised_action_dispatched": False,
                "post_stop_observation_id": str(observation_id),
                "pre_wait_game_minutes": pre_wait_minutes,
                "interruption_game_minutes": interruption_minutes,
                "partial_progress": partial_progress,
                "continuation_stopped": True,
            }} if hostile_stop else {}),
            **({"r019_acceptance_matrix": r019_receipt} if r019_receipt is not None else {}),
            **({"diagnostic_terminal_receipt": diagnostic_terminal}
               if diagnostic_terminal is not None else {}),
            **({"evidence_journal": self._sealed_journal,
                "witness_validation": witness_validation}
               if witness_validation is not None else {}),
        })}

    def quit(self, reason: str = "player_quit", *, abort: bool = False) -> Dict[str, Any]:
        """Never translate an ordinary quit request into process termination."""
        if self._state != "active":
            return {"ok": False, "error": "live_session_finished"}
        if abort is not True:
            return {"ok": False, "error": "native_graceful_close_required",
                    "termination_requested": False,
                    "next_action": "Use current native SaveQuit/YES, verify the serializer, then current MainMenuQuit/YES and actual process exit before reporting. An explicitly authorized abort uses abort=true and earns no save or normal-exit credit."}
        if not self._run_id:
            # Startup can be aborted before any native frame exists.  Bind the
            # final to the already-owned process and archive, never a guessed
            # frame or an unauthenticated replacement process.
            process = dict(self._read_process_state()) if self._read_process_state else {}
            run_id = process.get("run_id")
            if (self.archive is None or not isinstance(run_id, str) or not run_id.strip()
                    or type(process.get("pid")) is not int or process["pid"] <= 0
                    or process.get("identity_status") not in {"alive", "exited"}
                    or process.get("alive") is not (process.get("identity_status") == "alive")
                    or run_id != self.archive.run_id or not self._binding_id
                    or self.archive.binding_id != self._binding_id or not self._binding_matches()):
                return {"ok": False, "error": "startup_abort_identity_unavailable"}
            self._run_id = run_id
        if not self._binding_matches():
            return {"ok": False, "error": "binding_drift"}
        if self._abort_result is None or _abort_cleanup_retryable(self._abort_result):
            if self._abort_owned_process is None:
                return {"ok": False, "error": "bound_abort_cleanup_unavailable"}
            cleanup = self._abort_owned_process(reason or "player_abort")
            if not isinstance(cleanup, Mapping):
                return {"ok": False, "error": "bound_abort_cleanup_invalid"}
            self._abort_result = dict(cleanup)
        return {"ok": True, "result": {
            "schema": "caol-cockpit-abort-pending-v1", "state": "exit_observation_pending",
            "cleanup": self._abort_result, "native_exit_credit": False,
            "native_save_credit": False, "normal_exit_credit": False,
            "retry_allowed": _abort_cleanup_retryable(self._abort_result),
            "next_action": "game.observe or a new explicit run.quit abort" if
                           _abort_cleanup_retryable(self._abort_result) else "game.observe",
        }}

    def close_unfinished(self) -> Dict[str, Any]:
        return self._fail_operation("client_disconnected", {"unused_authority": "revoked"})


def _public(value: Any, key: str = "") -> Any:
    if isinstance(value, Mapping):
        return {str(k): _public(v, str(k)) for k, v in value.items()
                if str(k).lower() not in _FORBIDDEN}
    if isinstance(value, (list, tuple)):
        return [_public(item) for item in value]
    return value


def _frontier(connection: Any) -> Dict[str, Any]:
    rows = registry_status(connection)
    return {"kind": "frontier", "count": len(rows), "scenarios": [
        {"id": str(row.get("manifest", {}).get("manifest_id", "")),
         "name": str(row.get("manifest", {}).get("name", "")),
         "lifecycle": str(row.get("lifecycle", {}).get("state", ""))}
        for row in rows
    ]}



def player_controls(availability: Optional[Mapping[str, bool]] = None) -> Dict[str, Any]:
    """Read-only request examples shared by the service and persistent client.

    These describe existing validators; they neither observe nor grant authority.
    Example distances/durations are editable illustrations, not session limits.
    """
    return {
        "usage": "Save an example_request as JSON, edit it for your intent, then call --request FILE and collect. Native actions must be advertised by their current owner.",
        "availability": dict(availability) if availability is not None else {
            "game.wait": None, "game.move_relative": None,
        },
        "availability_note": "Session permission only, not current-surface readiness. null means unknown: look and collect first. The service rechecks permission on every call.",
        "setup": {
            "debug_life_support": {
                "mutation_id": "DEBUG_LS",
                "when": "Before long roof/faction waits when Life Support is the assigned survival setup; inspect at setup or load, not before every wait.",
                "sequence": "Inspect current avatar mutations. Keep Debug Life Support active if already present. Only if missing, use advertised world.debug_menu, then current Player -> Mutate entries, filter Debug Life Support and select that individual trait. Return to World and verify active; use advertised world.pause only if needed to apply setup.",
                "owner": "Resolve each current advertised target. This guidance does not dispatch input or grant debug permission; never reuse historical menu IDs, toggle an active trait off, or use the debug mutation bundle.",
                "scope": "Recorded survival setup, not signal/actor proof or combat immunity. Preserve ordinary vision and actual wounds/incapacity.",
                "recipe": ".agents/skills/caol-harness/references/setup-and-interactions.md#get-and-verify-debug-life-support",
            },
        },
        "danger_handling": {
            "stop_on_interruption": "Default. Stop the macro at a native interruption; movement requires World but does not perform the guarded danger/terrain checks.",
            "handle_classified_non_dangerous": "Handle only recognized non-dangerous native interruptions. Stop for danger, damage, unknown safety, or unavailable recovery. Movement also checks visible next-tile terrain and occupants.",
            "ignore_danger_and_interruptions": "Explicitly continue through classified in-game danger/damage where a supported native continuation exists; not permission to bypass unknown owners, unavailable recovery, or blocked movement.",
        },
        "interruption_caveat": "An ordinary interruption stops only the macro and releases its unused continuation. Inspect result.terminal_observation and partial progress, then choose a native action or observe again; do not replay the recipe automatically. Cancellation is cooperative: an input already emitted may have an unknown outcome, so collect the original request and perform a fresh look. All action and observation failures leave the game running. Failed ownership or receipt checks revoke the current grants; observe again before choosing another action. Only explicit run.quit with abort=true requests termination; ordinary quit never signals the native process. Reporting run.finish requires the bound native game already exited.",
        "speech": {
            "sequence": "Submit free text through the current native prompt. Correlate the utterance/hearer and prompt request ID with llm_request_started, then llm_response_emitted in the runner log. The response event proves calculation ended and was emitted, not that the game applied it. Once completion is evidenced, choose world.pause from the current World owner and inspect the reply/action and game-time change. Advance further turns only as the behavior requires.",
            "launch": "The current npctalk free-text route enqueues the first hearer immediately; later serial hearers can require a turn to apply the prior response and dispatch the next. If no matching request started, inspect launch/queue evidence before waiting.",
            "evidence": "controls.evidence_logs names exact shared logs. Match request ID, prompt/time and runner process; req_N resets between game processes. prewarm is not speech. Missing completion evidence is unobservable, not failed; fixed sleep, look, and request transport acceptance do not prove calculation completion or advance simulation.",
            "apply_request": {"action": "game.act", "action_id": "world.pause"},
            "owner": "Use act world.pause only when advertised by the current owner. If a menu intervenes, inspect and resolve that native owner first. The wait macro advances game time, never waits for an asynchronous calculation. No automatic turn or guessed timeout is supplied by this guidance.",
        },
        "wait": {
            "manual_start_request": {"action": "game.act", "action_id": "world.wait"},
            "manual_sequence": [
                "act advertised world.wait", "inspect the advertised Wait-a-while menu",
                "choose its exact stable ID", "inspect the duration menu", "act its advertised duration",
            ],
            "target": "All danger modes accept either a positive target_delta_game_minutes or an absolute target_game_minutes greater than the starting observed game_minutes. Choose exactly one; changing danger mode does not change the target shape.",
            "recipe": "world.pause passes one native turn; it is not a minute duration. For longer waits, start with world.wait, then inspect and choose each native menu owner manually; never guess menu choices.",
            "menu_entry": {"action_id": "menu.choose", "stable_id": "COPY_CURRENT_CHOICE_ID", "label": "COPY_EXACT_CURRENT_LABEL"},
            "menu_entry_note": "The two non-default danger modes also accept this exact object in recipe. Both ID and label must match the current native menu. stop_on_interruption accepts only action ID strings.",
            "bound": "maximum is a positive game-minute allowance covering the chosen target. basis is game_mechanic, scheduler_boundary, path_progress, or measured_rate; source explains the real derivation; unit is game_minutes; progress_required is boolean. Missing progress, overshoot, or a mismatching owner is not success.",
        },
        "move_relative": {
            "example_request": {"action": "game.move_relative", "move_relative": {
                "enabled": True, "offset_ms": [1, 0],
                "danger_handling": "handle_classified_non_dangerous",
                "bound": {"basis": "path_progress", "source": "Manhattan distance of the chosen relative offset", "unit": "steps", "maximum": 1},
            }},
            "offset": "Two integer map-square offsets [east, south]; negatives mean west/north. Nonzero offset, same z-level. Native cardinal steps run horizontally then vertically; this is not pathfinding or obstacle avoidance.",
            "bound": "maximum is a positive integer at least abs(dx)+abs(dy); unit must be steps; basis and source are nonempty strings explaining the path bound.",
            "outcome": "Each step requires the current World action and a native movement receipt proving expected displacement. Movement consumes game time and may encounter creatures, terrain, or prompts; inspect partial progress on interruption.",
        },
        "completion": "Success returns result.terminal_observation. Wait in the two non-default modes returns native_action_count with individual receipts in the transcript/journal; cautious wait and movement also return native_receipts. CLI adopts that observation; continue with look/act/call. Macro success proves only the recorded wait or displacement, not the feature being tested.",
    }


class CockpitService:
    """Stateless request/response boundary for human-facing exploration."""

    def __init__(self, registry: str | None = None, run_channel: Optional[CockpitRunChannel] = None,
                 allowed_live_operations: Optional[set[str]] = None,
                 run_executable: Optional[str] = None):
        self._run_executable = run_executable
        self.registry = registry
        self.run_channel = run_channel
        self._allowed_live_operations = allowed_live_operations
        self._seen_run_receipts: set[str] = set()
        self._run_owner_id = secrets.token_hex(16)

    def _live_operation_is_allowed(self, action: str) -> bool:
        return action in {"game.observe", "game.look"} or self._allowed_live_operations is None or \
               action in self._allowed_live_operations

    def _player_operation_availability(self) -> Dict[str, bool]:
        return {action: self.run_channel is not None and self.run_channel._abort_result is None and
                self._live_operation_is_allowed(action)
                for action in ("game.act", "game.wait", "game.move_relative")}

    def call(self, request: Mapping[str, Any]) -> Dict[str, Any]:
        channel = self.run_channel
        deferred = getattr(channel, "_deferred_reporting_failure", None) if channel else None
        if deferred is not None:
            try:
                channel._fail_operation(deferred["reason"], deferred["detail"])
            except sqlite3.OperationalError as exc:
                if str(exc) != "database is locked":
                    raise
                return {"ok": False, "error": "reporting_revocation_pending",
                        "journal_state": "unconfirmed", "unused_authority": "revocation_pending",
                        "next_action": "Wait for archive access; then observe the exited process again."}
            channel._deferred_reporting_failure = None
            refusal = channel._reporting_exit_refusal()
            if refusal is not None:
                return refusal
            if not isinstance(request, Mapping) or request.get("action") not in {"game.observe", "game.look"}:
                return {"ok": False, "error": "fresh_observation_required",
                        "unused_authority": "revoked", "next_action": "game.observe"}
        try:
            return self._call(request)
        except Exception as exc:
            # A failed adapter or observation is a request failure, never an
            # implicit instruction to close the game or replay native input.
            if channel is not None:
                try:
                    return channel._fail_operation(str(exc), {"exception_type": type(exc).__name__})
                except sqlite3.OperationalError as revoke_error:
                    action = request.get("action") if isinstance(request, Mapping) else None
                    if (not isinstance(exc, sqlite3.OperationalError) or str(exc) != "database is locked" or
                            str(revoke_error) != "database is locked" or
                            action not in {"run.witness", "run.finish"} or
                            channel._reporting_exit_refusal() is not None):
                        raise
                    # Revocation cannot be persisted while the archive is locked.
                    # Deny every subsequent request until it has succeeded.
                    channel._deferred_reporting_failure = {"reason": str(exc),
                        "detail": {"exception_type": type(exc).__name__}}
                    return {"ok": False, "error": "reporting_revocation_pending",
                            "journal_state": "unconfirmed", "unused_authority": "revocation_pending",
                            "next_action": "Wait for archive access; then observe the exited process again."}
            return {"ok": False, "error": str(exc)}

    def _call(self, request: Mapping[str, Any]) -> Dict[str, Any]:
        if not isinstance(request, Mapping):
            return {"ok": False, "error": "request must be an object"}
        unknown = set(request) - _ALLOWED
        if unknown:
            return {"ok": False, "error": "unsupported fields", "fields": sorted(map(str, unknown))}
        action = str(request.get("action", "")).strip().lower()
        if (self.run_channel is not None and self.run_channel._abort_result is not None and
                action.startswith("game.") and action not in {"game.observe", "game.look", "game.controls"}):
            return {"ok": False, "error": "abort_exit_observation_pending", "next_action": "game.observe"}
        if action == "game.controls":
            return {"ok": True, "result": player_controls(self._player_operation_availability())}
        if action.startswith("game.") and not self._live_operation_is_allowed(action):
            return {"ok": False, "error": "operation_not_authorized_for_live_session"}
        if action.startswith("game.") and action not in {"game.observe", "game.look"} and self.run_channel is not None:
            ended = self.run_channel.observe_process_exit()
            if ended is not None:
                return {"ok": False, "error": "game_process_exited", "observation": ended,
                        "next_action": "run.witness"}
        if action == "game.keep_watch":
            if self.run_channel is None:
                return {"ok": False, "error": "native live session is unavailable"}
            keep_watch = request.get("keep_watch")
            if not isinstance(keep_watch, Mapping):
                return {"ok": False, "error": "keep_watch needs a structured recipe"}
            return self.run_channel.keep_watch(keep_watch)
        if action == "game.wait":
            if self.run_channel is None:
                return {"ok": False, "error": "no active run"}
            wait = request.get("wait")
            if not isinstance(wait, Mapping):
                return {"ok": False, "error": "wait needs a structured request"}
            return self.run_channel.wait_with_danger_handling(wait)
        if action == "game.raw_wait":
            if self.run_channel is None:
                return {"ok": False, "error": "native live session is unavailable"}
            raw_wait = request.get("raw_wait")
            if not isinstance(raw_wait, Mapping):
                return {"ok": False, "error": "raw_wait needs a structured recipe"}
            return self.run_channel.raw_wait(raw_wait)
        if action == "game.raw_move_relative":
            if self.run_channel is None:
                return {"ok": False, "error": "native live session is unavailable"}
            raw_move_relative = request.get("raw_move_relative")
            if not isinstance(raw_move_relative, Mapping):
                return {"ok": False, "error": "raw_move_relative needs a structured request"}
            return self.run_channel.raw_move_relative(raw_move_relative)
        if action == "game.guarded_move_relative":
            if self.run_channel is None:
                return {"ok": False, "error": "native live session is unavailable"}
            guarded_move_relative = request.get("guarded_move_relative")
            if not isinstance(guarded_move_relative, Mapping):
                return {"ok": False, "error": "guarded_move_relative needs a structured request"}
            return self.run_channel.guarded_move_relative(guarded_move_relative)
        if action == "game.move_relative":
            if self.run_channel is None:
                return {"ok": False, "error": "no active run"}
            move_relative = request.get("move_relative")
            if not isinstance(move_relative, Mapping):
                return {"ok": False, "error": "move_relative needs a structured request"}
            return self.run_channel.move_relative_with_danger_handling(move_relative)
        if action == "game.player_fire_setup":
            if self.run_channel is None:
                return {"ok": False, "error": "native live session is unavailable"}
            player_fire_setup = request.get("player_fire_setup")
            if not isinstance(player_fire_setup, Mapping):
                return {"ok": False, "error": "player_fire_setup needs a structured intent"}
            return self.run_channel.player_fire_setup(
                observation_id=str(request.get("observation_id", "")),
                player_fire_setup=player_fire_setup,
            )
        if action == "game.observe":
            if self.run_channel is None:
                return {"ok": False, "error": "native game observation is unavailable"}
            try:
                return {"ok": True, "result": self.run_channel.observe(),
                        "operation_availability": self._player_operation_availability()}
            except ValueError as exc:
                return {"ok": False, "error": str(exc)}
        if action == "game.look":
            if self.run_channel is None:
                return {"ok": False, "error": "native game observation is unavailable"}
            return self.run_channel.look(str(request.get("handle", "")))
        if action == "game.qualify_r019_timed_entry":
            if self.run_channel is None:
                return {"ok": False, "error": "native game observation is unavailable"}
            return self.run_channel.qualify_r019_timed_entry(
                observation_id=str(request.get("observation_id", "")),
            )
        if action == "game.act":
            if self.run_channel is None:
                return {"ok": False, "error": "native game observation is unavailable"}
            recovery = request.get("recovery")
            if recovery is not None and not isinstance(recovery, Mapping):
                return {"ok": False, "error": "recovery must be an object"}
            parameters = request.get("parameters", {})
            if not isinstance(parameters, Mapping) or any(
                    not isinstance(key, str) or not key or not isinstance(value, str)
                    for key, value in parameters.items()):
                return {"ok": False, "error": "parameters must be a string map"}
            return self.run_channel.act(
                observation_id=str(request.get("observation_id", "")),
                action_id=str(request.get("action_id", "")),
                handle=str(request["handle"]) if "handle" in request else None,
                stable_id=str(request["stable_id"]) if "stable_id" in request else None,
                parameters=parameters,
                recovery=recovery,
            )
        if action == "run.continue":
            if self.run_channel is None:
                return {"ok": False, "error": "native live session is unavailable"}
            bound = request.get("bound")
            if not isinstance(bound, Mapping):
                return {"ok": False, "error": "run continuation needs a structured bound"}
            return self.run_channel.continue_session(
                observation_id=str(request.get("observation_id", "")),
                expected_signal=str(request.get("expected_signal", "")),
                bound=bound,
            )
        if action == "run.controlled_binding_drift":
            if self.run_channel is None:
                return {"ok": False, "error": "native live session is unavailable"}
            matrix = request.get("r019_acceptance_matrix")
            if not isinstance(matrix, Mapping):
                return {"ok": False, "error": "r019_binding_drift_control_requires_matrix"}
            return self.run_channel.controlled_binding_drift(
                observation_id=str(request.get("observation_id", "")),
                attempted_action=str(request.get("action_id", "")),
                r019_acceptance_matrix=matrix,
            )
        if action == "run.quit" and self.run_channel is not None:
            return self.run_channel.quit(str(request.get("stop_reason", "player_quit")),
                                         abort=request.get("abort") is True)
        if action == "run.status" and self.run_channel is not None:
            return {"ok": True, "result": self.run_channel.status()}
        if action == "run.witness" and self.run_channel is not None:
            return self.run_channel.seal_witness_journal(
                observation_id=str(request.get("observation_id", "")),
                stop_reason=str(request.get("stop_reason", "")),
                unused_authority=str(request.get("unused_authority", "")),
            )
        if action == "run.finish" and self.run_channel is not None:
            witness = request.get("witness")
            witness_statement = request.get("witness_statement")
            if witness is not None and witness_statement is not None:
                return {"ok": False, "error": "finish_accepts_one_witness_payload"}
            if witness is None:
                witness = witness_statement
            if witness is not None and not isinstance(witness, Mapping):
                return {"ok": False, "error": "witness_statement_must_be_an_object"}
            return self.run_channel.finish(
                observation_id=str(request.get("observation_id", "")),
                stop_reason=str(request.get("stop_reason", "")),
                unused_authority=str(request.get("unused_authority", "")),
                r019_acceptance_matrix=request.get("r019_acceptance_matrix"),
                witness=witness if isinstance(witness, Mapping) else None,
                outcome=request.get("outcome"),
            )
        if action == "scenario.browse" or (action == "scenario" and not any(
                request.get(key) for key in ("requirements", "preferences", "scenario_id", "id"))):
            from catalogue_view import family_view, recipe_families, attach_registry_status
            view = str(request.get("view", "maintained"))
            rows = startup_harness.list_scenarios()
            search = str(request.get("search", ""))
            selected = [row for row in rows if row['membership'] in {'maintained', 'diagnostic'} or
                        (search and search.casefold() in (row['name'] + ' ' + row['description']).casefold())]
            attach_registry_status(selected, self.registry)
            result = family_view(rows, kind=view, family=str(request.get("family", "")), search=search,
                                 recipes=recipe_families(startup_harness.repo_root() / ".agents" / "skills" / "caol-harness" / "references"))
            return {"ok": True, "result": _public({"kind": "scenario_families", **result})}
        try:
            # Finish the SQLite transaction before closing, including early returns.
            with closing(open_registry(self.registry, writable=True)) as connection, connection:
                if request.get("frontier") is True or action == "frontier":
                    return {"ok": True, "result": _frontier(connection)}
                if action == "capability.search":
                    matches = capability_contracts(
                        connection, query=str(request.get("requirements", request.get("name", ""))),
                    )
                    return {"ok": True, "result": _public({
                        "kind": "capability", "matches": [
                            {"id": item["id"], "revision": item["revision"],
                             "summary": item["contract"].get("summary", "")} for item in matches
                        ],
                    })}
                if action in {"capability.describe", "capability_detail"}:
                    capability_id = str(request.get("id", request.get("name", ""))).strip()
                    matches = capability_contracts(connection, capability_id=capability_id)
                    if not matches:
                        return {"ok": False, "error": "capability is not in the durable catalog"}
                    return {"ok": True, "result": _public({"kind": "capability", **matches[0]})}
                if action == "run.open":
                    selection_id = str(request.get("selection_id", request.get("id", ""))).strip()
                    if not selection_id:
                        return {"ok": False, "error": "run.open needs a scenario selection"}
                    result = open_cockpit_run(
                        connection, selection_id=selection_id, owner_id=self._run_owner_id,
                        executable=(Path(self._run_executable)
                                    if self._run_executable else None),
                    )
                    return {"ok": True, "result": _public(result)}
                if action == "run.status":
                    run_id = str(request.get("run_id", request.get("id", ""))).strip()
                    if not run_id:
                        return {"ok": False, "error": "run status needs a run id"}
                    try:
                        status = cockpit_run_authority_status(connection, run_id=run_id)
                    except ScenarioRegistryStoreError:
                        try:
                            status = cockpit_run_status(connection, run_id=run_id)
                        except ScenarioRegistryStoreError:
                            status = record_cockpit_run_receipt(
                                connection, run_id=run_id, scenario_id=str(request.get("scenario_id", "")),
                                binding_id=str(request.get("binding_id", "")), event_kind="status",
                            )
                    receipt_id = str(status["receipt_id"])
                    if receipt_id in self._seen_run_receipts:
                        return {"ok": True, "result": _public({
                            "run_id": run_id, "state": status["state"], "delta": "unchanged",
                            "evidence_effect": status["evidence_effect"], "observed_cost": status["observed_cost"],
                        })}
                    self._seen_run_receipts.add(receipt_id)
                    return {"ok": True, "result": _public(status)}
                if action == "run.finish":
                    run_id = str(request.get("run_id", request.get("id", ""))).strip()
                    if not run_id:
                        return {"ok": False, "error": "run finish needs a run id"}
                    try:
                        result = finish_cockpit_run_authority(
                            connection, run_id=run_id, details={"final_report": "unavailable"},
                        )
                    except ScenarioRegistryStoreError:
                        result = record_cockpit_run_receipt(
                            connection, run_id=run_id, scenario_id=str(request.get("scenario_id", "")),
                            binding_id=str(request.get("binding_id", "")), event_kind="finish",
                            details={"final_report": "unavailable"},
                        )
                    return {"ok": True, "result": _public(result)}
                if action == "gap.report":
                    evidence = request.get("evidence")
                    affected = request.get("affected_scenarios", [])
                    if not isinstance(evidence, Mapping) or isinstance(affected, (str, bytes)) or not isinstance(affected, list):
                        return {"ok": False, "error": "gap report needs structured evidence and affected scenarios"}
                    result = report_capability_gap(
                        connection, run_id=str(request.get("run_id", "")), scenario_id=str(request.get("scenario_id", "")),
                        binding_id=str(request.get("binding_id", "")), blocked_intent=str(request.get("blocked_intent", "")),
                        missing_kind=str(request.get("missing_kind", "")), evidence=evidence,
                        reusable_outcome=str(request.get("reusable_outcome", "")), affected_scenarios=affected,
                    )
                    return {"ok": True, "result": _public(result)}
                if action in {"gap.search", "gap.describe"}:
                    return {"ok": True, "result": _public({"kind": "capability_gap", "matches": capability_gaps(
                        connection, scenario_id=str(request.get("scenario_id", request.get("id", ""))),
                    )})}
                if action == "scenario.create":
                    declaration = request.get("declaration")
                    if not isinstance(declaration, Mapping):
                        return {"ok": False, "error": "scenario declaration must be an object"}
                    name = str(request.get("name", "")).strip()
                    result = create_source_bound_scenario(
                        connection,
                        scenarios_root=startup_harness.scenarios_root(),
                        name=name,
                        declaration=declaration,
                    )
                    return {"ok": True, "result": _public(result)}
                if action == "scenario.validate":
                    result = validate_source_bound_scenario(
                        connection, scenario_name=str(request.get("id", request.get("name", "")).strip()),
                    )
                    return {"ok": True, "result": _public(result)}
                if action == "scenario.prepare":
                    scenario_name = str(request.get("id", request.get("name", "")).strip())
                    typeid = str(request.get("required_typeid", "")).strip()
                    offsets = request.get("candidate_offsets")
                    if not scenario_name or not typeid or not isinstance(offsets, list):
                        return {"ok": False, "error": "scenario prepare needs id, required_typeid, and candidate_offsets"}
                    source_path = startup_harness.scenario_path(scenario_name).resolve()
                    row = connection.execute(
                        "SELECT declaration_json FROM manifest_current WHERE source_path = ? AND present = 1",
                        (str(source_path),),
                    ).fetchone()
                    if row is None:
                        return {"ok": False, "error": "scenario is not a current projected manifest"}
                    declaration = json.loads(str(row["declaration_json"]))
                    profile = str(declaration.get("profile", "")).strip()
                    fixture = str(declaration.get("fixture", "")).strip()
                    fixture_profile = str(declaration.get("fixture_profile", "")).strip()
                    declared_world = str(declaration.get("world", "")).strip()
                    world = str(request.get("world", declared_world)).strip()
                    if not profile or not fixture or not world:
                        return {"ok": False, "error": "scenario fixture, profile, or world is missing"}
                    fixture_install = startup_harness.install_fixture(
                        profile, fixture, replace=True, fixture_profile=fixture_profile,
                    )
                    result = prepare_selected_scenario(
                        connection,
                        scenario_name=scenario_name,
                        world_dir=startup_harness.save_dir_for_profile(profile) / world,
                        required_typeid=typeid,
                        candidate_offsets=offsets,
                        player_save=str(request.get("player_save", "")),
                        fixture_install=fixture_install,
                    )
                    return {"ok": True, "result": _public(result)}
                kind = request.get("capability") or request.get("scenario")
                if action in {"capability", "capability_search", "capability_summary"}:
                    kind = "capability"
                elif action in {"scenario", "scenario.search", "scenario.select", "scenario_search", "scenario_summary", "scenario_detail", "scenario.describe"}:
                    kind = "scenario"
                if kind is None:
                    return {"ok": False, "error": "one continuation is required"}
                query = {"requirements": request.get("requirements", []), "preferences": request.get("preferences", [])}
                selected_id = str(request.get("scenario_id", request.get("id", ""))).strip() if action == "scenario.select" else ""
                execution = execute_registry_query(connection, parse_registry_query_request(query), **(
                    {"scenario_id": selected_id} if selected_id else {}))
                candidates = execution.evaluation.candidates
                rows = [{"id": c.scenario_id, "facts": _public(c.facts), "lifecycle": c.lifecycle_state}
                        for c in candidates]
                selected = next((row for row in rows if row["id"] == getattr(execution, "selected_scenario_id", None)), None)
                if selected is None and not selected_id:
                    selected = rows[0] if rows else None
                result: Dict[str, Any] = {"kind": "capability" if request.get("capability") else "scenario", "matches": rows}
                if request.get("detail") and selected:
                    snap = next(c for c in candidates if c.scenario_id == selected["id"])
                    result["detail"] = _public(snap.explanation)
                if action == "scenario.select" and execution.selection_id:
                    selection = connection.execute(
                        "SELECT fit_reason FROM scenario_selection_history WHERE selection_id = ?",
                        (execution.selection_id,),
                    ).fetchone()
                    if selection is not None:
                        result["selection"] = {
                            "id": execution.selection_id,
                            "scenario_id": execution.selected_scenario_id,
                            "fit_reason": str(selection["fit_reason"]),
                            "evidence_effect": "none_for_manufactured_state",
                        }
                return {"ok": True, "result": result}
        except (ValueError, ScenarioRegistryStoreError, OSError) as exc:
            return {"ok": False, "error": str(exc).splitlines()[0]}
