#!/usr/bin/env python3
"""File-backed transport for a worker-owned live cockpit session.

The bridge, rather than the command that starts it, owns the cockpit process.
Requests travel through a private FIFO.  Every complete JSONL response is
written to a session artifact before a compact correlated receipt is exposed.
This keeps a large native observation out of an execution tool's stdout pipe.
"""
from __future__ import annotations

from cockpit_archive import ArchiveSequence, is_sequence, json_chunks, resolve_wire
from cockpit_memory_profile import snapshot as memory_snapshot, released as memory_released
from harness_log_window import roll_bound_session_logs

import argparse
import hashlib
import json
import os
from pathlib import Path
import select
import shlex
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
from typing import Any, Mapping, Sequence

try:
    from . import cockpit_evidence
except ImportError:
    import cockpit_evidence


SCHEMA = "caol-cockpit-file-bridge-v1"
TERMINALIZATION_SIGNAL = "cockpit.bridge.safe_to_cleanup.json"
SAVE_TREE_SHA256_ALGORITHM = "caol-bridge-typed-entries-sha256-v1"


def _bridge_identity_error(status: Mapping[str, Any], *, require_alive: bool = True) -> str:
    # Legacy Tiles evidence predates these fields. Current bridges always
    # publish them; terminal lane admission never relies on legacy metadata.
    if "host" not in status:
        return ""
    if status.get("host") != socket.gethostname():
        return "bridge_host_mismatch"
    from startup_harness import process_generation_snapshot, process_generation_matches
    expected = status.get("bridge_process_generation")
    if not isinstance(expected, Mapping):
        return "bridge_process_generation_unavailable"
    observed = process_generation_snapshot(int(status.get("bridge_pid", 0) or 0))
    if observed.get("alive"):
        if not process_generation_matches(expected, observed):
            return "bridge_process_generation_changed"
    elif require_alive:
        return "bridge_process_exited"
    return ""


class _ExplicitPreDescriptorCleanup(Exception):
    """The bound owner requested controller cleanup before public admission."""


def _digest(value: bytes) -> str:
    return hashlib.sha256(value).hexdigest()


def _tree_digest(root: Path) -> str:
    """Return a deterministic content digest for a saved-world directory."""
    digest = hashlib.sha256()
    for path in sorted(root.rglob("*")):
        relative = path.relative_to(root).as_posix().encode("utf-8")
        if path.is_dir():
            digest.update(b"D\\0" + relative + b"\\0")
        elif path.is_file():
            digest.update(b"F\\0" + relative + b"\\0")
            with path.open("rb") as stream:
                for block in iter(lambda: stream.read(1024 * 1024), b""):
                    digest.update(block)
        else:
            raise ValueError("saved_world_contains_unsupported_entry")
    return digest.hexdigest()


def _atomic_json(path: Path, value: Mapping[str, Any]) -> None:
    fd, name = tempfile.mkstemp(prefix=".caol-", suffix=".tmp", dir=path.parent)
    temporary = Path(name)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as stream:
            stream.write(json.dumps(value, ensure_ascii=False, sort_keys=True) + "\n")
        if os.name == "nt":
            from windows_native_process import replace_with_readers
            replace_with_readers(temporary, path)
        else:
            os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


def _json_request_shape(value: Any) -> Any:
    """Materialize a request Mapping into the exact JSON object on the wire.

    Bridge callers commonly construct requests from Mapping subclasses (and
    nested mappings for witness payloads).  ``dict(request)`` only normalizes
    the outer object; leaving nested Mapping instances to the file writer
    makes the dict-to-JSON boundary fail or silently differ from the accepted
    request shape.  Recursively materialize only JSON-shaped values and fail
    closed for unsupported input.
    """
    if isinstance(value, Mapping):
        normalized = {}
        for key, item in value.items():
            if not isinstance(key, str):
                raise TypeError("cockpit request object keys must be strings")
            normalized[key] = _json_request_shape(item)
        return normalized
    if isinstance(value, (list, tuple)):
        return [_json_request_shape(item) for item in value]
    if value is None or isinstance(value, (bool, int, float, str)):
        return value
    raise TypeError(f"unsupported cockpit request value: {type(value).__name__}")


def _request_identity(request_bytes: bytes) -> dict[str, str]:
    """Retain only the public authorization tuple for a bridged request.

    The response hash detects replacement, but it cannot show whether a
    rejected action named the observation that was actually advertised.  Keep
    that causal identity beside the hash without retaining arbitrary request
    payload or any native implementation detail.
    """
    try:
        request = json.loads(request_bytes)
    except (TypeError, ValueError, json.JSONDecodeError):
        return {}
    if not isinstance(request, Mapping):
        return {}
    return {
        key: str(request.get(key, ""))
        for key in ("action", "observation_id", "action_id")
        if str(request.get(key, "")).strip()
    }


def _terminal_declares_verified_native_save(terminal: Mapping[str, Any]) -> bool:
    """Keep bridge reentry closed unless the cockpit retained native save proof."""
    packet = terminal.get("native_save_completion")
    completion = packet.get("completion") if isinstance(packet, Mapping) else None
    artifact = completion.get("artifact_identity") if isinstance(completion, Mapping) else None
    return bool(
        terminal.get("declared_reentry_ready") is True and
        isinstance(packet, Mapping) and packet.get("status") == "matched" and
        isinstance(completion, Mapping) and
        completion.get("schema") == "caol-native-save-completion-v1" and
        completion.get("run_id") == terminal.get("run_id") and
        completion.get("serializer_result") == "saved" and
        completion.get("save_succeeded") is True and
        all(bool(str(completion.get(key, "")).strip()) for key in
            ("request_id", "requested_surface_id", "requested_frame_id", "world_name", "player_save_id")) and
        isinstance(artifact, Mapping) and artifact.get("kind") == "harness_run_directory" and
        bool(str(artifact.get("value", "")).strip())
    )


def _decode_bridge_response(value: Any) -> tuple[Mapping[str, Any], bytes]:
    """Accept either raw JSON text or an already-decoded response object.

    Registry/archive adapters may hand the bridge the post-initial frame as a
    decoded dict.  Passing that value to ``json.loads`` raises at the exact
    dict-to-JSON boundary and loses the request receipt.  Re-encode decoded
    objects once so persistence and hashing still use the same wire bytes.
    """
    if isinstance(value, Mapping):
        response = _json_request_shape(value)
        encoded = (json.dumps(response, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")
        return response, encoded
    if isinstance(value, (str, bytes, bytearray)):
        encoded = value.encode("utf-8") if isinstance(value, str) else bytes(value)
        response = json.loads(encoded)
        if not isinstance(response, Mapping):
            raise TypeError("cockpit response must be a JSON object")
        return response, encoded
    raise TypeError("cockpit response must be JSON text or an object")


def _send_cleanup_control(session_dir: Path, binding_id: str) -> None:
    control = {"control": "cleanup", "binding_id": binding_id}
    if os.name == "nt":
        _atomic_json(session_dir / "controls" / "pre-descriptor-cleanup.json", control)
    else:
        # A ready status can outlive the FIFO reader. Never wait indefinitely
        # for a reader, or claim the control was delivered after a failed write.
        payload = (json.dumps(control) + "\n").encode("utf-8")
        fd = os.open(session_dir / "requests.fifo", os.O_WRONLY | os.O_NONBLOCK)
        try:
            if os.write(fd, payload) != len(payload):
                raise OSError("short cleanup control write")
        finally:
            os.close(fd)


class FileBackedCockpitBridge:
    """Own one cockpit child and correlate durable requests to retained replies."""

    def __init__(self, session_dir: Path, command: Sequence[str], *, binding_id: str,
                 authorization_token_id: str = "",
                 require_session_ready: bool = False,
                 pre_descriptor_prefix: Sequence[Mapping[str, Any]] = (),
                 session_reentries: int = 0,
                 reentry_command: Sequence[str] = ()) -> None:
        self.session_dir = Path(session_dir)
        self.command = [str(part) for part in command]
        self.binding_id = str(binding_id).strip()
        self.authorization_token_id = str(authorization_token_id).strip()
        self.require_session_ready = require_session_ready
        self.pre_descriptor_prefix = tuple(dict(item) for item in pre_descriptor_prefix)
        self.session_reentries = session_reentries
        self.reentry_command = [str(part) for part in reentry_command]
        self.input_path = self.session_dir / "requests.fifo"
        self.status_path = self.session_dir / "status.json"
        self.requests_dir = self.session_dir / "requests"
        self.responses_dir = self.session_dir / "responses"
        self.controls_dir = self.session_dir / "controls"
        self.active_request_path = self.session_dir / "active-request.json"
        self._seen: set[str] = set()
        self._spooled_request_ids: set[str] = set()
        self._sequence = 0
        self._session_generation = 0
        self._child: subprocess.Popen[str] | None = None
        self._stdout_pending = b""
        self._child_stderr = None
        self._bootstrap_run_id = ""
        self._terminal_request_id = ""
        self._startup_progress: dict[str, Any] = {}
        self._startup_failure: dict[str, Any] = {}
        self._acknowledged_cleanup_marker: tuple[int, int, int, int, str] | None = None
        self._active_session_descriptor: dict[str, Any] = {}
        self._reentry_failure: dict[str, Any] | None = None
        self._child_environment: dict[str, str] = {}
        # A replacement has the same run and bridge bindings as the terminal
        # segment.  Keep its launch boundary so durable-descriptor recovery
        # cannot reopen admission from an earlier segment's artifact.
        self._child_started_ns = 0
        from startup_harness import process_generation_snapshot
        self._bridge_generation = process_generation_snapshot(os.getpid())

    def _startup_cleanup_marker_identity(self) -> tuple[int, int, int, int, str] | None:
        """Identify one bound marker; an accepted instance is never replayed."""
        marker = self.controls_dir / "pre-descriptor-cleanup.json"
        try:
            with marker.open("rb") as stream:
                raw = stream.read()
                stat = os.fstat(stream.fileno())
            request = json.loads(raw.decode("utf-8"))
        except (OSError, UnicodeError, ValueError):
            return None
        if not (isinstance(request, Mapping) and request.get("control") == "cleanup"
                and request.get("binding_id") == self.binding_id):
            return None
        identity = (stat.st_dev, stat.st_ino, stat.st_mtime_ns, stat.st_size, _digest(raw))
        return None if identity == self._acknowledged_cleanup_marker else identity

    def _startup_cleanup_requested(self) -> bool:
        return self._startup_cleanup_marker_identity() is not None

    def _start_child(self, command: Sequence[str], *, append_stderr: bool) -> None:
        """Start the declared initial or saved-world continuation owner."""
        stderr_path = self.session_dir / "child.stderr.log"
        self._child_stderr = stderr_path.open("a" if append_stderr else "w", encoding="utf-8")
        self._child_started_ns = time.time_ns()
        self._stdout_pending = b""
        # The long-lived JSONL owner must encode its pipe before it starts.
        # Later player CLI environments cannot change this child's stdio.
        environment = dict(self._child_environment)
        environment["PYTHONIOENCODING"] = "utf-8"
        self._child = subprocess.Popen(
            list(command), stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=self._child_stderr, text=True, encoding="utf-8", bufsize=1,
            env=environment,
        )
        from startup_harness import process_generation_snapshot, public_process_generation
        _atomic_json(self.session_dir / "launcher-process.json", {
            "schema": "caol-owned-launcher-process-v1", "host": socket.gethostname(),
            "binding_id": self.binding_id, "session_generation": self._session_generation,
            "process_generation": process_generation_snapshot(self._child.pid),
            "bridge_process_generation": public_process_generation(self._bridge_generation),
        })

    def _bootstrap_receipt(self, *, sequence: int, stage: Mapping[str, Any],
                           descriptor: Mapping[str, Any]) -> None:
        """Preserve setup-only proof without letting it become gameplay credit."""
        receipt = {
            "schema": "caol-cockpit-pre-descriptor-receipt-v1",
            "sequence": sequence,
            "binding_id": self.binding_id,
            "run_id": self._bootstrap_run_id,
            "stage": dict(stage),
            "semantic_session": dict(descriptor),
            "evidence_effect": "setup_or_diagnostic_only",
            "gameplay_credit": False,
        }
        with (self.session_dir / "pre_descriptor.receipts.jsonl").open("a", encoding="utf-8") as sink:
            sink.write(json.dumps(receipt, ensure_ascii=False, sort_keys=True) + "\n")

    def _consume_pre_descriptor(self, envelope: Mapping[str, Any], sequence: int) -> bool:
        """Accept one declared adaptive setup stage and nothing resembling public proof."""
        if sequence >= len(self.pre_descriptor_prefix):
            return False
        descriptor = envelope.get("semantic_session")
        if not isinstance(descriptor, Mapping) or descriptor.get("schema") != "caol-adaptive-semantic-session-v1":
            raise ValueError("undeclared_pre_descriptor_output")
        expected = self.pre_descriptor_prefix[sequence]
        required_actions = expected.get("required_action_chain")
        interrupts = expected.get("adaptive_interrupt_actions", [])
        if not isinstance(required_actions, list) or not isinstance(interrupts, list):
            raise ValueError("malformed_pre_descriptor_prefix")
        if descriptor.get("objective") != expected.get("objective") or \
                descriptor.get("required_action_chain") != required_actions or \
                descriptor.get("adaptive_interrupt_actions") != interrupts:
            raise ValueError("undeclared_pre_descriptor_action")
        if descriptor.get("gameplay_credit") not in (None, False) or \
                envelope.get("gameplay_credit") not in (None, False):
            raise ValueError("pre_descriptor_credit_firewall")
        run_id = str(descriptor.get("run_id", "")).strip()
        if not run_id:
            raise ValueError("wrong_run_pre_descriptor")
        if self._bootstrap_run_id and self._bootstrap_run_id != run_id:
            raise ValueError("wrong_run_pre_descriptor")
        self._bootstrap_run_id = run_id
        self._bootstrap_receipt(sequence=sequence + 1, stage=expected, descriptor=descriptor)
        self._write_status("preparing", bootstrap_receipts=sequence + 1,
                           bootstrap_gameplay_credit=False)
        return True

    def _status(self, state: str, **extra: Any) -> dict[str, Any]:
        from startup_harness import public_process_generation
        return {
            "schema": SCHEMA,
            "binding_id": self.binding_id,
            "bridge_pid": os.getpid(),
            "host": socket.gethostname(),
            "bridge_process_generation": public_process_generation(self._bridge_generation),
            "state": state,
            "request_count": self._sequence,
            "session_generation": self._session_generation,
            **({"startup_failure": self._startup_failure} if self._startup_failure else {}),
            **extra,
        }

    def _write_status(self, state: str, **extra: Any) -> None:
        _atomic_json(self.status_path, self._status(state, **extra))

    def _termination_signal(self, signum: int, _frame: Any) -> None:
        raise SystemExit(128 + signum)

    def _owned_game_process_evidence(self) -> dict[str, Any]:
        """Observe the registered game identity independently of the bridge child."""
        from startup_harness import (pid_command, process_command_identity, process_generation_matches,
                                     process_generation_snapshot, public_process_generation)
        ownership_path = self.session_dir / "game-process.json"
        if not ownership_path.exists():
            return {"status": "unconfirmed_missing_process_record", "pid": 0}
        try:
            ownership = json.loads(ownership_path.read_text(encoding="utf-8"))
            pid = int(ownership.get("pid", 0) or 0)
            expected_command = process_command_identity(ownership)
        except (OSError, UnicodeDecodeError, json.JSONDecodeError, TypeError, ValueError):
            return {"status": "unconfirmed_invalid_process_record", "pid": 0}
        if ownership.get("binding_id") != self.binding_id or pid <= 0 or not expected_command:
            return {"status": "identity_mismatch", "pid": pid}
        expected_generation = ownership.get("process_generation")
        if isinstance(expected_generation, Mapping):
            observed_generation = process_generation_snapshot(pid)
            if not observed_generation.get("alive") or not process_generation_matches(
                    expected_generation, observed_generation):
                return {
                    "status": "exited_or_identity_changed", "pid": pid,
                    "expected_process_generation": public_process_generation(expected_generation),
                    "observed_process_generation": public_process_generation(observed_generation),
                }
            return {
                "status": "alive", "pid": pid, "command_sha256": process_command_identity(observed_generation),
                "process_generation": public_process_generation(expected_generation),
            }
        observed_command = pid_command(pid)
        observed_identity = process_command_identity({"command": observed_command})
        if observed_identity != expected_command:
            return {"status": "exited_or_identity_changed", "pid": pid,
                    "expected_command_sha256": expected_command, "observed_command_sha256": observed_identity}
        return {"status": "alive", "pid": pid, "command_sha256": observed_identity}

    def _emergency_cleanup(self, *, explicit_quit: bool = False) -> dict[str, Any]:
        """Reap the failed controller; preserve the game unless the player quits."""
        cleanup: dict[str, Any] = {"native_exit_credit": False}
        if self._child is not None and self._child.poll() is None and os.name == "nt":
            from startup_harness import process_generation_snapshot
            cleanup["controller"] = {"status": "retained_native_controller",
                                     "process_generation": process_generation_snapshot(self._child.pid),
                                     "next_action": "supported controller/game quit and exact exit observation"}
        elif self._child is not None and self._child.poll() is None:
            self._child.terminate()
            try:
                self._child.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self._child.kill()
                self._child.wait(timeout=2)
        # Progress is diagnostic, not process ownership authority.
        from startup_harness import cleanup_game_process, process_command_identity
        ownership_path = self.session_dir / "game-process.json"
        if ownership_path.exists():
            try:
                ownership = json.loads(ownership_path.read_text(encoding="utf-8"))
                owned_pid = ownership.get("pid")
                expected_generation = ownership.get("process_generation")
                valid = (isinstance(ownership, Mapping) and
                         ownership.get("binding_id") == self.binding_id and
                         type(owned_pid) is int and owned_pid > 0 and
                         isinstance(expected_generation, Mapping) and
                         expected_generation.get("pid") == owned_pid and
                         expected_generation.get("birth_identity") and
                         process_command_identity(ownership) and
                         process_command_identity(ownership) == process_command_identity(expected_generation))
            except (ValueError, TypeError, AttributeError):
                valid = False
            if valid:
                # The shared cleanup owner distinguishes an absent PID from a
                # live reused PID and never signals without a generation match.
                cleanup["game"] = cleanup_game_process(
                    owned_pid, explicit_quit=explicit_quit,
                    expected_process_generation=expected_generation,
                )
            else:
                cleanup["ownership"] = "unconfirmed_invalid_process_record"
        else:
            cleanup["ownership"] = "unconfirmed_missing_process_record"
        self._close_child_streams()
        return cleanup

    def _close_child_streams(self) -> None:
        if self._child is not None:
            if self._child.stdin is not None:
                try:
                    self._child.stdin.close()
                except BrokenPipeError:
                    pass
            if self._child.stdout is not None:
                self._child.stdout.close()
        if self._child_stderr is not None:
            self._child_stderr.close()
            self._child_stderr = None

    def _retire_exited_game_wrapper_for_reentry(self) -> None:
        """Retire only our registry wrapper after its registered game is gone.

        A registry launch stays alive to ingest the finished segment even
        after it has observed the native game's clean exit.  It is not the
        saved-world continuation owner.  The registered game identity is the
        guard: a live or unverified game must keep the old child in place.
        """
        if self._child is None or self._child.poll() is not None:
            self._close_child_streams()
            return
        game_process = self._owned_game_process_evidence()
        if game_process.get("status") != "exited_or_identity_changed":
            raise ValueError("reentry_child_still_running")
        self._child.terminate()
        try:
            self._child.wait(timeout=2)
        except subprocess.TimeoutExpired:
            self._child.kill()
            self._child.wait(timeout=2)
        self._close_child_streams()

    def _freeze_saved_world_for_reentry(self, terminal: Mapping[str, Any]) -> None:
        """Freeze the native post-save world before starting a replacement child.

        Interactive live sessions cross the process boundary in this bridge,
        rather than in ``run_probe_post_relaunch``.  The continuation launch
        still requires the same immutable handoff, so derive its exact
        userdir/world from the registered owned-game command only after that
        game has exited, then publish the session-local pointer consumed by
        ``--post-relaunch-continuation``.
        """
        ownership_path = self.session_dir / "game-process.json"
        try:
            owner = json.loads(ownership_path.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError) as exc:
            raise ValueError("reentry_saved_world_owner_missing") from exc
        userdir = str(owner.get("userdir", "") or "") if isinstance(owner, Mapping) else ""
        world = str(owner.get("world", "") or "") if isinstance(owner, Mapping) else ""
        if not userdir or not world:
            # Legacy records have no explicit world binding. Read their
            # internal launch identity without echoing argv in diagnostics.
            command = str(owner.get("command", "") or "") if isinstance(owner, Mapping) else ""
            try:
                arguments = shlex.split(command)
                userdir = arguments[arguments.index("--userdir") + 1]
                world = arguments[arguments.index("--world") + 1]
            except (ValueError, IndexError) as exc:
                raise ValueError("reentry_saved_world_command_incomplete") from exc
        if not world or Path(world).name != world:
            raise ValueError("reentry_saved_world_name_invalid")
        completion_packet = terminal.get("native_save_completion")
        completion = completion_packet.get("completion") \
            if isinstance(completion_packet, Mapping) else None
        completion_world = str(completion.get("world_name", "") or "") \
            if isinstance(completion, Mapping) else ""
        if completion_world != world:
            raise ValueError("reentry_saved_world_completion_world_mismatch")
        source = (Path(userdir) / "save" / world).resolve()
        if not source.is_dir():
            raise ValueError("reentry_saved_world_missing")
        source_hash = _tree_digest(source)
        snapshot = self.session_dir / "replacement_saved_world" / world
        if snapshot.exists():
            shutil.rmtree(snapshot)
        snapshot.parent.mkdir(parents=True, exist_ok=True)
        shutil.copytree(source, snapshot)
        snapshot_hash = _tree_digest(snapshot)
        if snapshot_hash != source_hash:
            raise ValueError("reentry_saved_world_copy_mismatch")
        _atomic_json(self.session_dir / "replacement_saved_world.snapshot.json", {
            "schema": "caol-replacement-saved-world-snapshot-v1",
            "source": str(source),
            "snapshot": str(snapshot.resolve()),
            "sha256": source_hash,
            "sha256_algorithm": SAVE_TREE_SHA256_ALGORITHM,
            "immutable_source": True,
        })

    def prepare(self) -> None:
        if self.session_dir.exists():
            raise ValueError("bridge session directory already exists")
        if not self.command or not self.binding_id:
            raise ValueError("bridge needs a cockpit command and binding identity")
        self.session_dir.mkdir(parents=True)
        self.requests_dir.mkdir()
        self.responses_dir.mkdir()
        self.controls_dir.mkdir()
        if os.name != "nt":
            os.mkfifo(self.input_path, 0o600)
        _atomic_json(self.session_dir / "bridge.manifest.json", {
            "schema": SCHEMA,
            "binding_id": self.binding_id,
            "authorization_token_id": self.authorization_token_id,
            "executable_path": self.command[0],
            "input_channel": "requests" if os.name == "nt" else self.input_path.name,
            "request_directory": self.requests_dir.name,
            "response_directory": self.responses_dir.name,
        })
        self._write_status("starting")

    def _persist_response(self, request_id: str, request_bytes: bytes, response_bytes: bytes) -> dict[str, Any]:
        self._sequence += 1
        artifact = self.responses_dir / (request_id + ".json")
        if artifact.exists():
            raise ValueError("stale_response_identity")
        artifact.write_bytes(response_bytes)
        receipt = {
            "schema": SCHEMA,
            "request_id": request_id,
            "sequence": self._sequence,
            "session_generation": self._session_generation,
            "binding_id": self.binding_id,
            "request_sha256": _digest(request_bytes),
            "request_identity": _request_identity(request_bytes),
            "response_sha256": _digest(response_bytes),
            "response_artifact": str(artifact.relative_to(self.session_dir)),
        }
        response = json.loads(response_bytes)
        terminal = response.get("result") if isinstance(response, Mapping) else None
        if not isinstance(terminal, Mapping) and isinstance(response, Mapping):
            terminal = response.get("final")
        is_terminal = response.get("ok") is True and \
            receipt["request_identity"].get("action") in {"run.finish", "run.quit"} and \
            isinstance(terminal, Mapping) and terminal.get("schema") == "caol-cockpit-live-final-v1" and \
            terminal.get("state") == "finished"
        terminal_action = receipt["request_identity"].get("action")
        declared_reentry_ready = isinstance(terminal, Mapping) and \
            _terminal_declares_verified_native_save(terminal)
        next_state = ("transitioning" if self.session_reentries and terminal_action == "run.finish" and
                      declared_reentry_ready
                      else "terminalizing") if is_terminal else "ready"
        # Publish admission state before making the response collectible. A
        # client may submit its next action immediately after seeing a receipt.
        # Final responses must never briefly reopen ordinary admission.
        self._write_status(
            next_state,
            last_response=receipt,
            **({"declared_reentry_skipped": "native_save_completion_not_verified"}
               if is_terminal and terminal_action == "run.finish" and self.session_reentries and
               not declared_reentry_ready else {}),
            **({"session_descriptor": self._active_session_descriptor}
               if self._active_session_descriptor else {}),
        )
        _atomic_json(self.responses_dir / (request_id + ".receipt.json"), receipt)
        return receipt

    def _read_complete_response(self, *, timeout: float | None = None) -> Any:
        """Read one complete JSON value, including a pretty-printed startup descriptor."""
        assert self._child is not None and self._child.stdout is not None
        deadline = None if timeout is None else time.monotonic() + timeout
        while True:
            # Own the read buffer: TextIO.readline() may consume the next record
            # into its private buffer, where select() cannot see it.
            end = self._stdout_pending.find(b"\n")
            while end >= 0:
                candidate = self._stdout_pending[:end + 1].decode("utf-8")
                try:
                    json.loads(candidate)
                except json.JSONDecodeError:
                    end = self._stdout_pending.find(b"\n", end + 1)
                    continue
                self._stdout_pending = self._stdout_pending[end + 1:]
                return candidate
            remaining = None if deadline is None else max(0, deadline - time.monotonic())
            if os.name == "nt":
                from windows_native_process import pipe_readable
                readable = pipe_readable(self._child.stdout.fileno(), remaining)
            else:
                readable, _, _ = select.select([self._child.stdout], [], [], remaining)
            if not readable:
                return None
            chunk = os.read(self._child.stdout.fileno(), 65536)
            if not chunk:
                candidate = self._stdout_pending.decode("utf-8")
                self._stdout_pending = b""
                return candidate
            self._stdout_pending += chunk

    def _record_startup_output(self, response: str) -> None:
        """Retain each child startup envelope before deciding whether to admit it.

        The bridge owns child stdout while it waits for the live-session
        descriptor.  A canonical launch rejection is therefore evidence, not
        disposable transport noise: without this record a child that returns
        an ordinary structured rejection is misreported as merely missing its
        descriptor.
        """
        with (self.session_dir / "child.startup.stdout.jsonl").open("a", encoding="utf-8") as sink:
            sink.write(response)
            if not response.endswith("\n"):
                sink.write("\n")

    def _consume_initial_frame(self, response: Mapping[str, Any], response_bytes: bytes) -> bool:
        """Drain a startup frame that preceded the first public request.

        Detached cockpit children can publish their descriptor and first
        semantic frame before reading stdin.  That frame is startup evidence,
        not the response to the first request; retaining it here prevents the
        bridge from consuming the frame and then waiting forever for a child
        response that was never requested.
        """
        if response.get("event") != "frame" and "surface_descriptor" not in response:
            return False
        self._record_startup_output(response_bytes.decode("utf-8"))
        return True

    def _durable_session_descriptor(self) -> Mapping[str, Any] | None:
        """Recover a bound descriptor when child stdout handoff stalls.

        The startup producer writes the full descriptor atomically before
        publishing its compact stdout envelope.  On macOS the pipe can remain
        unreadable even though that durable artifact exists, so use the
        artifact only as a transport-recovery path and require an exact bridge
        binding match.
        """
        # Private registries need not be under the checkout. Use the existing
        # run-bound path, never a sibling game's most recent descriptor.
        owner_path = self.session_dir / "game-process.json"
        run_id = None
        if owner_path.exists():
            try:
                owner = json.loads(owner_path.read_bytes())
                event = owner["log_paths"]["native_semantic_events"]
                run_id = owner["run_id"]
                directory = Path(event["path"]).resolve().parent
                if (owner["binding_id"] != self.binding_id or not run_id
                        or event["scope"] != "run_bound"
                        or directory.parent != Path(owner["userdir"]).resolve() / "harness_runs"):
                    return None
                candidates = directory.glob("*.cockpit_live_session.json")
            except (OSError, KeyError, TypeError, ValueError):
                return None
        else:
            userdata_root = self.session_dir.parent.parent.parent.parent / ".userdata"
            if not userdata_root.is_dir():
                return None
            candidates = sorted(
                userdata_root.glob("*/harness_runs/*/*.cockpit_live_session.json"),
                key=lambda path: path.stat().st_mtime_ns if path.exists() else 0,
                reverse=True,
            )[:32]
        for path in candidates:
            try:
                if path.stat().st_mtime_ns < self._child_started_ns:
                    continue
            except OSError:
                continue
            try:
                descriptor = json.loads(path.read_text(encoding="utf-8"))
            except (OSError, UnicodeDecodeError, json.JSONDecodeError):
                continue
            if not isinstance(descriptor, Mapping):
                continue
            if run_id is not None and descriptor.get("run_id") != run_id:
                continue
            try:
                return self._session_descriptor({"cockpit_live_session": descriptor})
            except ValueError:
                continue
        return None

    def _session_descriptor(self, ready: str | Mapping[str, Any]) -> Mapping[str, Any]:
        """Accept exactly one bound live-session descriptor before public input."""
        if isinstance(ready, Mapping):
            envelope = ready
        else:
            try:
                envelope = json.loads(ready)
            except (TypeError, json.JSONDecodeError) as exc:
                raise ValueError("malformed_cockpit_session_descriptor") from exc
        descriptor = envelope.get("cockpit_live_session") if isinstance(envelope, Mapping) else None
        if not isinstance(descriptor, Mapping):
            raise ValueError("missing_cockpit_session_descriptor")
        if descriptor.get("schema") != "caol-cockpit-live-session-v1" or \
                descriptor.get("entry_mode") != "cockpit_live_session":
            raise ValueError("legacy_or_wrong_cockpit_session_descriptor")
        run_id = str(descriptor.get("run_id", "")).strip()
        if not run_id or (self._bootstrap_run_id and self._bootstrap_run_id != run_id):
            raise ValueError("wrong_run_cockpit_session_descriptor")
        if not str(descriptor.get("binding_id", "")).strip() or \
                descriptor.get("bridge_binding_id") != self.binding_id:
            raise ValueError("wrong_binding_cockpit_session_descriptor")
        return descriptor

    def _consume_startup_progress( self, envelope: Mapping[str, Any] ) -> bool:
        """Record a bound, zero-credit HUD transition before live entry."""
        progress = envelope.get( "cockpit_bridge_progress" )
        if not isinstance( progress, Mapping ):
            return False
        if progress.get( "schema" ) != "caol-cockpit-bridge-progress-v1" or \
                progress.get( "state" ) != "startup_hud_ready" or \
                progress.get( "bridge_binding_id" ) != self.binding_id or \
                progress.get( "gameplay_credit" ) is not False:
            raise ValueError( "invalid_cockpit_startup_progress" )
        if not str( progress.get( "run_id", "" ) ).strip() or \
                not str( progress.get( "pid", "" ) ).strip():
            raise ValueError( "incomplete_cockpit_startup_progress" )
        self._startup_progress = dict( progress )
        self._write_status( "preparing", child_pid=self._child.pid if self._child else 0,
                            startup_progress=self._startup_progress,
                            gameplay_credit=False )
        return True

    def _consume_pre_descriptor_terminal_report( self, envelope: Mapping[str, Any] ) -> bool:
        """Preserve a declared-prefix abort without misclassifying its compact report as input."""
        abort = envelope.get( "abort" )
        report_path = envelope.get( "report_path" )
        if not isinstance( abort, Mapping ) or not isinstance( report_path, str ) or not report_path:
            return False
        reason = str( abort.get( "reason", "pre_descriptor_terminal_report" ) ).strip()
        self._startup_failure = {
            "reason": reason or "pre_descriptor_terminal_report",
            "abort_guard": abort.get( "guard" ),
            "abort_status": abort.get( "status" ),
            "artifact": "child.startup.stdout.jsonl",
            "report_path": report_path,
        }
        return True

    def _await_session_descriptor(self, *, consume_pre_descriptor_prefix: bool = True) -> Mapping[str, Any]:
        """Run only the declared zero-credit prefix before admitting public input."""
        prefix_index = 0
        while True:
            if self._startup_cleanup_requested():
                raise _ExplicitPreDescriptorCleanup()
            assert self._child is not None and self._child.stdout is not None
            # The child may have already persisted the exact bound descriptor
            # while stdout still contains a partial startup record.  Prefer
            # that durable handoff before reading another startup envelope.
            durable = self._durable_session_descriptor()
            if durable is not None:
                return durable
            # Partial records also yield so the durable handoff can be checked.
            ready = self._read_complete_response(timeout=0.25)
            if ready is None:
                durable = self._durable_session_descriptor()
                if durable is not None:
                    return durable
                if self._child.poll() is not None:
                    raise ValueError("pre_descriptor_no_progress")
                continue
            if not ready:
                raise ValueError("pre_descriptor_no_progress")
            self._record_startup_output(ready)
            try:
                envelope = json.loads(ready)
            except json.JSONDecodeError as exc:
                raise ValueError("malformed_pre_descriptor_output") from exc
            if not isinstance(envelope, Mapping):
                raise ValueError("malformed_pre_descriptor_output")
            if envelope.get("ok") is False:
                startup = envelope.get("startup")
                startup = startup if isinstance(startup, Mapping) else envelope
                preflight = startup.get("contract_preflight", {})
                preflight = preflight if isinstance(preflight, Mapping) else {}
                audit = preflight.get("installed_save_audit", {})
                self._startup_failure = {
                    "reason": startup.get("reason", envelope.get("reason", envelope.get("error", "child_startup_failed"))),
                    "preflight_status": preflight.get("status"),
                    "artifact": "child.startup.stdout.jsonl",
                }
                if isinstance(audit, Mapping):
                    self._startup_failure["installed_save_audit"] = {
                        key: audit[key] for key in ("status", "missing_traits", "missing_needs",
                                                   "observed_forbidden_traits") if key in audit
                    }
                raise ValueError(str(self._startup_failure["reason"]))
            if self._consume_startup_progress( envelope ):
                continue
            if consume_pre_descriptor_prefix and prefix_index < len(self.pre_descriptor_prefix):
                if self._consume_pre_descriptor_terminal_report( envelope ):
                    raise ValueError( str( self._startup_failure["reason"] ) )
                if not self._consume_pre_descriptor(envelope, prefix_index):
                    raise ValueError("missing_declared_pre_descriptor_stage")
                prefix_index += 1
                continue
            descriptor = self._session_descriptor(ready)
            return descriptor

    def _handle_request(self, line: str) -> bool:
        try:
            envelope = json.loads(line)
            if envelope.get("control") == "cleanup":
                if str(envelope.get("binding_id", "")) != self.binding_id:
                    raise ValueError("request_binding_drift")
                marker_identity = self._startup_cleanup_marker_identity()
                if self._reentry_failure is not None:
                    cleanup = self._emergency_cleanup(explicit_quit=True)
                    self._write_status(
                        "cleaned",
                        reason="explicit_cleanup_after_reentry_failure",
                        reentry_failure=self._reentry_failure,
                        cleanup=cleanup,
                    )
                    return True
                if self.require_session_ready:
                    # Cleanup is an explicit player decision, unlike losing
                    # a client connection. Send that decision as a real request.
                    assert self._child is not None and self._child.stdin is not None
                    self._child.stdin.write(json.dumps({"action": "run.quit", "abort": True,
                        "stop_reason": "explicit_bridge_abort_cleanup"}) + "\n")
                    self._child.stdin.flush()
                    terminal_line = self._read_complete_response()
                    terminal = json.loads(terminal_line) if terminal_line else {}
                    final = terminal.get("result") if isinstance(terminal, Mapping) else None
                    if (isinstance(final, Mapping) and
                            final.get("schema") == "caol-cockpit-abort-pending-v1" and
                            final.get("state") == "exit_observation_pending"):
                        if marker_identity is not None:
                            self._acknowledged_cleanup_marker = marker_identity
                        self._write_status("ready", child_pid=self._child.pid,
                                           session_descriptor=self._active_session_descriptor,
                                           abort_cleanup=final.get("cleanup", {}))
                        return False
                    if not isinstance(final, Mapping) or final.get("schema") != "caol-cockpit-live-final-v1":
                        cleanup = self._emergency_cleanup(explicit_quit=True)
                        self._write_status("cleaned", reason="explicit_quit_without_terminal_report", cleanup=cleanup)
                        return True
                    self._terminal_request_id = "bridge_cleanup"
                    self._write_status("terminalizing", terminal_request_id=self._terminal_request_id,
                                       cleanup={"status": "deferred_to_scenario_terminalization"})
                else:
                    self._write_status("cleaned", cleanup=self._emergency_cleanup(explicit_quit=True))
                return True
            if self._reentry_failure is not None:
                self._write_status(
                    "reentry_failed",
                    reentry_failure=self._reentry_failure,
                    admission="closed_until_explicit_cleanup",
                )
                return False
            request_id = str(envelope.get("request_id", "")).strip()
            request = envelope.get("request")
            if not request_id or not isinstance(request, Mapping) or request_id in self._seen:
                raise ValueError("invalid_or_stale_request_identity")
            if str(envelope.get("binding_id", "")) != self.binding_id:
                raise ValueError("request_binding_drift")
            self._seen.add(request_id)
            request_bytes = (json.dumps(request, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")
            assert self._child is not None and self._child.stdin is not None and self._child.stdout is not None
            # Once admitted, a durable envelope is in flight until its receipt
            # exists.  A stale ready status must not invite a duplicate submit.
            self._write_status(
                "awaiting_response",
                child_pid=self._child.pid,
                inflight_request_id=request_id,
                **({"session_descriptor": self._active_session_descriptor}
                   if self._active_session_descriptor else {}),
            )
            _atomic_json(self.active_request_path, {
                "schema": "caol-cockpit-active-request-v1",
                "request_id": request_id, "binding_id": self.binding_id,
                "run_id": str(self._active_session_descriptor.get("run_id", "")),
                "request_identity": _request_identity(request_bytes),
                "session_generation": self._session_generation,
            })
            self._child.stdin.write(request_bytes.decode("utf-8"))
            self._child.stdin.flush()
            memory_snapshot("file_bridge", "before_child_response_read",
                            response_bytes=len(request_bytes))
            # A durable-descriptor fallback can race the child's buffered
            # startup progress/descriptor envelopes.  Drain those envelopes
            # before associating stdout with the in-flight public request.
            while True:
                response_line = self._read_complete_response()
                if not response_line:
                    self._write_status("process_dead", failed_request_id=request_id,
                                       child_exit_code=self._child.poll())
                    return False
                response, response_bytes = _decode_bridge_response(response_line)
                memory_snapshot("file_bridge", "after_child_stdout_delivery",
                                response_bytes=len(response_bytes))
                if isinstance(response, Mapping) and self._consume_startup_progress(response):
                    continue
                if isinstance(response, Mapping) and "cockpit_live_session" in response:
                    descriptor = self._session_descriptor(response)
                    self._active_session_descriptor = dict(descriptor)
                    continue
                if isinstance(response, Mapping) and self._consume_initial_frame(response, response_bytes):
                    continue
                break
            memory_snapshot("file_bridge", "after_response_decode",
                            response_bytes=len(response_bytes))
            if isinstance(response, Mapping) and "cockpit_live_session" in response:
                response = {"ok": False, "error": "duplicate_cockpit_session_descriptor",
                            "action_outcome": "unknown", "next_action": "game.observe"}
                response_line = json.dumps(response)

            self._persist_response(request_id, request_bytes, response_bytes)
            memory_snapshot("file_bridge", "after_response_persist",
                            response_bytes=len(response_line.encode("utf-8")))
            self.active_request_path.unlink(missing_ok=True)
            # Observation responses can return while a native activity is
            # still advancing. Window only disposable diagnostic logs; never
            # rewrite the append-only native authority/receipt stream.
            roll_bound_session_logs(
                self.session_dir,
                str(self._active_session_descriptor.get("run_id", "")),
            )
            terminal = response.get("result") if isinstance(response, Mapping) else None
            # Only a successful explicit player finish/quit can terminalize
            # the controller. An error response cannot authorize game cleanup.
            if request.get("action") in {"run.finish", "run.quit"} and response.get("ok") is True and \
                    isinstance(terminal, Mapping) and terminal.get("schema") == "caol-cockpit-live-final-v1" and \
                    terminal.get("state") == "finished":
                if request.get("action") == "run.finish" and self.session_reentries and \
                        _terminal_declares_verified_native_save(terminal):
                    self.session_reentries -= 1
                    self._write_status(
                        "transitioning",
                        last_response=(self.responses_dir / (request_id + ".receipt.json")).name,
                        remaining_session_reentries=self.session_reentries,
                        phase="awaiting_declared_reentry_descriptor",
                    )
                    try:
                        if self._startup_cleanup_requested():
                            raise _ExplicitPreDescriptorCleanup()
                        if self.reentry_command:
                            if "--post-relaunch-continuation" in self.reentry_command:
                                self._freeze_saved_world_for_reentry(terminal)
                            self._retire_exited_game_wrapper_for_reentry()
                            self._start_child(self.reentry_command, append_stderr=True)
                        descriptor = self._await_session_descriptor(
                            consume_pre_descriptor_prefix=False,
                        )
                        if self._startup_cleanup_requested():
                            raise _ExplicitPreDescriptorCleanup()
                    except _ExplicitPreDescriptorCleanup:
                        cleanup = self._emergency_cleanup()
                        self._write_status(
                            "cleaned",
                            reason="explicit_pre_descriptor_reentry_cleanup",
                            original_finish_request_id=request_id,
                            last_response=(self.responses_dir / (request_id + ".receipt.json")).name,
                            child_exit_code=self._child.returncode if self._child else None,
                            cleanup={"status": "accepted", **cleanup},
                        )
                        return True
                    except ValueError as exc:
                        child_exit_code = self._child.poll() if self._child is not None else None
                        game_process = self._owned_game_process_evidence()
                        self._reentry_failure = {
                            "cause": str(exc),
                            "replacement": {
                                "status": "retained" if game_process.get("status") == "alive" else "unconfirmed",
                                "child_pid": self._child.pid if self._child is not None else 0,
                                "child_exit_code": child_exit_code,
                                "game_process": game_process,
                            },
                            "original_finish_request_id": request_id,
                            "original_finish_receipt": (
                                self.responses_dir / (request_id + ".receipt.json")
                            ).name,
                        }
                        self._write_status(
                            "reentry_failed",
                            last_response=(self.responses_dir / (request_id + ".receipt.json")).name,
                            reentry_failure=self._reentry_failure,
                            admission="closed_until_explicit_cleanup",
                        )
                        return False
                    self._session_generation += 1
                    self._write_status(
                        "ready",
                        child_pid=self._child.pid if self._child else 0,
                        session_descriptor=descriptor,
                        remaining_session_reentries=self.session_reentries,
                        **({"startup_progress": self._startup_progress}
                           if self._startup_progress else {}),
                    )
                    self._active_session_descriptor = dict(descriptor)
                    return False
                self._terminal_request_id = request_id
                self._write_status("terminalizing", last_response=(self.responses_dir / (request_id + ".receipt.json")).name,
                                   terminal_request_id=request_id,
                                   child_pid=self._child.pid if self._child else 0,
                                   cleanup={"status": "deferred_to_scenario_terminalization"})
                return True
            del response, response_line
            memory_released("file_bridge", "after_response_reference_release")
        except (BrokenPipeError, OSError):
            self.active_request_path.unlink(missing_ok=True)
            exit_code = self._child.poll() if self._child is not None else None
            self._write_status("process_dead", failed_request_id=locals().get("request_id", ""),
                               child_exit_code=exit_code)
        except (ValueError, TypeError, json.JSONDecodeError) as exc:
            self.active_request_path.unlink(missing_ok=True)
            if "request_bytes" in locals():
                response = {"ok": False, "error": str(exc), "action_outcome": "unknown",
                            "next_action": "Observe the current game; do not replay the request."}
                self._persist_response(request_id, request_bytes, json.dumps(response).encode("utf-8"))
            else:
                self._write_status("rejected", reason=str(exc))
        return False

    def _await_scenario_terminalization(self) -> int:
        """Only the scenario owner may certify that its final report and ingestion are done."""
        from startup_harness import cleanup_is_accepted
        assert self._child is not None
        # The terminal request reply has already been retained.  The scenario
        # child can now emit its compact immutable-report index before exit;
        # no client is entitled to consume that private stdout.  Drain it to
        # EOF before waiting so a large terminal index cannot leave both sides
        # blocked after the scenario has written its authoritative completion
        # signal.
        assert self._child.stdout is not None
        terminal_stdout = (self._stdout_pending + self._child.stdout.buffer.read()).decode("utf-8")
        self._stdout_pending = b""
        if terminal_stdout:
            (self.session_dir / "terminal.stdout.log").write_text(
                terminal_stdout, encoding="utf-8"
            )
        self._child.wait()
        signal_path = self.session_dir / TERMINALIZATION_SIGNAL
        try:
            signal = json.loads(signal_path.read_text(encoding="utf-8"))
        except (OSError, UnicodeDecodeError, json.JSONDecodeError):
            signal = {}
        accepted = self._child.returncode == 0 and isinstance(signal, Mapping) and \
                   signal.get("schema") == "caol-cockpit-scenario-terminalization-v1" and \
                   signal.get("binding_id") == self.binding_id and \
                   signal.get("state") == "safe_to_cleanup" and \
                   cleanup_is_accepted(signal.get("cleanup"))
        if accepted and (self.session_dir / "game-process.json").exists():
            observed = self._owned_game_process_evidence()
            generation = observed.get("observed_process_generation", {})
            accepted = (observed.get("status") == "exited_or_identity_changed" and
                        isinstance(generation, Mapping) and generation.get("alive") is False)
        if not accepted:
            self._write_status("terminalization_failed", terminal_request_id=self._terminal_request_id,
                               child_exit_code=self._child.returncode, child_stderr="child.stderr.log",
                               cleanup={"status": "rejected_terminalization_incomplete"})
            return 1
        self._write_status("safe_to_cleanup", terminal_request_id=self._terminal_request_id,
                           child_exit_code=self._child.returncode, terminalization=signal,
                           cleanup={"status": "accepted", "owner": "scenario_terminalization"})
        return 0

    def serve(self) -> int:
        prior_handler = None
        main_thread = threading.current_thread() is threading.main_thread()
        if main_thread:
            prior_handler = signal.signal(signal.SIGTERM, self._termination_signal)
        try:
            result = self._serve()
            if result != 0:
                previous = json.loads(self.status_path.read_text(encoding="utf-8"))
                previous["emergency_cleanup"] = self._emergency_cleanup()
                _atomic_json(self.status_path, previous)
            return result
        except BaseException as exc:
            cleanup = self._emergency_cleanup()
            if self.status_path.exists():
                self._write_status("bridge_failed", reason=f"{type(exc).__name__}: {exc}",
                                   cleanup=cleanup, child_stderr="child.stderr.log")
            raise
        finally:
            if main_thread:
                signal.signal(signal.SIGTERM, prior_handler)

    def _serve(self) -> int:
        self.prepare()
        environment = dict(os.environ)
        environment["OPENCLAW_COCKPIT_BRIDGE_BINDING_ID"] = self.binding_id
        if self.authorization_token_id:
            environment["OPENCLAW_COCKPIT_AUTHORIZATION_TOKEN_ID"] = self.authorization_token_id
        environment["OPENCLAW_COCKPIT_BRIDGE_SESSION_DIR"] = str(self.session_dir)
        self._child_environment = environment
        self._start_child(self.command, append_stderr=False)
        if self.require_session_ready:
            self._write_status( "starting", child_pid=self._child.pid,
                                phase="awaiting_startup_hud_or_session_descriptor" )
            try:
                descriptor = self._await_session_descriptor()
                if self._startup_cleanup_requested():
                    raise _ExplicitPreDescriptorCleanup()
            except _ExplicitPreDescriptorCleanup:
                cleanup = self._emergency_cleanup()
                from startup_harness import cleanup_is_accepted
                game_cleanup = cleanup.get("game", {})
                accepted = cleanup_is_accepted(game_cleanup)
                self._write_status("cleaned" if accepted else "terminalization_failed",
                                   reason="explicit_pre_descriptor_cleanup",
                                   child_exit_code=self._child.returncode,
                                   cleanup={"status": "accepted" if accepted else "unconfirmed",
                                            **cleanup})
                return 0 if accepted else 1
            except ValueError as exc:
                self._write_status("process_dead", child_pid=self._child.pid,
                                   reason=str(exc),
                                   **({"startup_progress": self._startup_progress}
                                      if self._startup_progress else {}))
                if self._child.poll() is None:
                    self._child.terminate()
                    self._child.wait()
                self._close_child_streams()
                self._write_status("process_dead", child_exit_code=self._child.returncode,
                                   reason=str(exc),
                                   child_stderr="child.stderr.log", cleanup={"status": "accepted"},
                                   **({"startup_progress": self._startup_progress}
                                      if self._startup_progress else {}))
                return 1
            self._write_status("ready", child_pid=self._child.pid,
                               session_descriptor=descriptor,
                               **({"startup_progress": self._startup_progress}
                                  if self._startup_progress else {}),
                               **({"bootstrap_receipts": len(self.pre_descriptor_prefix),
                                   "bootstrap_gameplay_credit": False}
                                  if self.pre_descriptor_prefix else {}))
            self._active_session_descriptor = dict(descriptor)
            if descriptor.get("bootstrap_only") is True:
                return self._await_scenario_terminalization()
        else:
            self._write_status("ready", child_pid=self._child.pid)
        # Keep independent nonblocking ends open for the bridge lifetime.  A
        # single O_RDWR descriptor can be reported readable on macOS because
        # of its own writer, then block forever in ``read`` before a client
        # request is delivered.  The anchor writer prevents EOF while the
        # read end remains a genuine externally-written FIFO stream.
        descriptor = None if os.name == "nt" else os.open(self.input_path, os.O_RDONLY | os.O_NONBLOCK)
        anchor_writer = None if os.name == "nt" else os.open(self.input_path, os.O_WRONLY | os.O_NONBLOCK)
        pending = b""
        try:
            while True:
                if self._startup_cleanup_requested():
                    if self._handle_request(json.dumps({"control": "cleanup",
                                                        "binding_id": self.binding_id})):
                        return 0
                # A request is first persisted by the public client.  The
                # spool is the authoritative handoff: a FIFO wake-up may be
                # missed on macOS, but a retained envelope cannot vanish
                # between a client accepting the request and the bridge
                # forwarding it to the cockpit.
                for request_path in sorted(self.requests_dir.glob("*.json")):
                    request_id = request_path.stem
                    if request_id in self._spooled_request_ids:
                        continue
                    self._spooled_request_ids.add(request_id)
                    if self._handle_request(request_path.read_text(encoding="utf-8")):
                        if self._terminal_request_id:
                            return self._await_scenario_terminalization()
                        return 0
                # macOS can leave an O_RDWR FIFO descriptor parked in a
                # blocking read after the startup child has emitted its
                # session descriptor.  Ask the kernel for readability before
                # every drain so an accepted public request cannot be lost
                # behind that startup handoff.
                if descriptor is None:
                    # Public requests and cleanup are already durably spooled.
                    # Native Windows has no FIFO; reuse that existing channel.
                    time.sleep(0.01)
                    readable = []
                else:
                    readable, _, _ = select.select([descriptor], [], [], 0.01)
                if readable:
                    try:
                        received = os.read(descriptor, 65536)
                    except BlockingIOError:
                        received = b""
                else:
                    received = b""
                if received:
                    pending += received
                    while b"\n" in pending:
                        raw_line, pending = pending.split(b"\n", 1)
                        if not raw_line:
                            continue
                        if self._handle_request(raw_line.decode("utf-8")):
                            if self._terminal_request_id:
                                return self._await_scenario_terminalization()
                            return 0
                if self._child.poll() is not None:
                    prior = json.loads(self.status_path.read_text(encoding="utf-8"))
                    details = {
                        key: value for key, value in prior.items()
                        if key not in {"schema", "binding_id", "state", "request_count", "child_exit_code"}
                    }
                    self._write_status(
                        "reentry_failed" if self._reentry_failure is not None else "process_dead",
                        child_exit_code=self._child.returncode,
                        child_stderr="child.stderr.log", **details)
                    return 1
        finally:
            if descriptor is not None:
                os.close(descriptor)
            if anchor_writer is not None:
                os.close(anchor_writer)
            launcher_retained = None
            if self._child.poll() is None:
                if os.name != "nt":
                    self._child.terminate()
                    try:
                        self._child.wait(timeout=2)
                    except subprocess.TimeoutExpired:
                        pass
                if self._child.poll() is None:
                    from startup_harness import process_generation_snapshot
                    launcher_retained = process_generation_snapshot(self._child.pid)
            previous = json.loads(self.status_path.read_text(encoding="utf-8"))
            terminal_state = str(previous.get("state", "cleaned"))
            terminal_details = {
                key: value for key, value in previous.items()
                if key not in {"schema", "binding_id", "state", "request_count", "child_exit_code", "cleanup"}
            }
            cleanup = previous.get("cleanup", {"status": "controller_stopped_game_retained"})
            if launcher_retained is not None:
                terminal_state = "controller_retained"
                terminal_details["launcher_retained"] = launcher_retained
                terminal_details["next_action"] = "inspect_controller_shutdown_blocker"
            self._write_status(terminal_state, **terminal_details,
                               child_exit_code=self._child.returncode, cleanup=cleanup)
            self._close_child_streams()
        return 0

    @staticmethod
    def send_request(session_dir: Path, *, request_id: str, binding_id: str,
                     request: Mapping[str, Any]) -> dict[str, Any]:
        session_dir = Path(session_dir)
        status = json.loads((session_dir / "status.json").read_text(encoding="utf-8"))
        identity_error = _bridge_identity_error(status)
        if identity_error:
            # A retained native startup may outlive its failed reporter. Let
            # the existing read-only look projection authenticate that native
            # owner; this is not a request delivered to the dead bridge.
            if (identity_error == "bridge_process_exited"
                    and status.get("binding_id") == binding_id
                    and request.get("action") == "game.observe"):
                return {"ok": False, "error": identity_error, "status": status}
            return {"ok": False, "error": identity_error}
        if status.get("state") != "ready" or status.get("binding_id") != binding_id:
            return {"ok": False, "status": status}
        request_path = session_dir / "requests" / (request_id + ".json")
        if request_path.exists():
            # Preserve the accepted public submission so the bridge, rather
            # than a client-side race, records the duplicate as a rejected
            # stale request identity.
            request_path = session_dir / "requests" / (
                request_id + ".duplicate-" + str(time.time_ns()) + ".json"
            )
        envelope = {"request_id": request_id, "binding_id": binding_id,
                    "request": _json_request_shape(request)}
        _atomic_json(request_path, envelope)
        return {"ok": True, "request_id": request_id}

    @staticmethod
    def send_cancel(session_dir: Path, *, request_id: str, binding_id: str,
                    run_id: str = "", reason: str = "player_cancelled") -> dict[str, Any]:
        session_dir = Path(session_dir)
        try:
            status = json.loads((session_dir / "status.json").read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError):
            return {"ok": False, "error": "session_status_unavailable"}
        identity_error = _bridge_identity_error(status)
        if identity_error:
            return {"ok": False, "error": identity_error}
        if status.get("binding_id") != binding_id:
            return {"ok": False, "error": "request_binding_drift"}
        if status.get("state") != "awaiting_response" or status.get("inflight_request_id") != request_id:
            return {"ok": False, "error": "request_not_in_flight", "request_id": request_id}
        active = session_dir / "active-request.json"
        if not active.is_file():
            return {"ok": False, "error": "active_request_unavailable", "request_id": request_id}
        try:
            identity = json.loads(active.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError):
            return {"ok": False, "error": "active_request_unavailable", "request_id": request_id}
        if identity.get("request_id") != request_id or identity.get("binding_id") != binding_id:
            return {"ok": False, "error": "active_request_identity_mismatch", "request_id": request_id}
        if not run_id or identity.get("run_id") != run_id:
            return {"ok": False, "error": "cancel_run_mismatch", "request_id": request_id}
        generation = status.get("session_generation", 0)
        if identity.get("session_generation", 0) != generation:
            return {"ok": False, "error": "cancel_generation_mismatch", "request_id": request_id}
        cancel_id = "cancel-" + hashlib.sha256(request_id.encode("utf-8")).hexdigest()
        marker = session_dir / "controls" / (cancel_id + ".json")
        _atomic_json(marker, {"schema": "caol-cockpit-cancel-v1", "cancel_id": cancel_id,
                              "request_id": request_id, "binding_id": binding_id,
                              "run_id": run_id, "session_generation": generation, "reason": reason})
        return {"ok": True, "cancel_id": cancel_id, "request_id": request_id}

    @staticmethod
    def startup_diagnostics(session_dir: Path) -> dict[str, Any]:
        """Expose recorded startup/lifecycle uncertainty and exact recovery handles.

        This reads the bridge's already-published metadata only.  It never
        probes, dismisses, kills, or otherwise changes the owned process.
        Missing health is deliberately ``unknown`` rather than a guessed
        ready/failed value.
        """
        session_dir = Path(session_dir).resolve()
        def read_object(path: Path) -> dict[str, Any]:
            try:
                value = json.loads(path.read_text(encoding="utf-8"))
                return dict(value) if isinstance(value, Mapping) else {}
            except (OSError, UnicodeDecodeError, ValueError, TypeError):
                return {}
        status = read_object(session_dir / "status.json")
        owner = read_object(session_dir / "game-process.json")
        progress = status.get("startup_progress") if isinstance(status.get("startup_progress"), Mapping) else {}
        failure = status.get("startup_failure") if isinstance(status.get("startup_failure"), Mapping) else {}
        identity = owner.get("process_identity")
        if not isinstance(identity, Mapping):
            identity = owner.get("birth_identity")
        if not isinstance(identity, Mapping):
            for key in ("process_generation", "expected_process_generation", "observed_process_generation"):
                if isinstance(owner.get(key), Mapping):
                    identity = owner[key]
                    break
        if not isinstance(identity, Mapping) and owner.get("birth_identity"):
            identity = {"birth_identity": owner.get("birth_identity"), "pid": owner.get("pid")}
        if not isinstance(identity, Mapping):
            for key in ("process_generation", "expected_process_generation", "observed_process_generation"):
                if isinstance(status.get(key), Mapping):
                    identity = status[key]
                    break
        identity = dict(identity) if isinstance(identity, Mapping) else None
        handles = []
        candidates = [
            ("child_stderr", status.get("child_stderr")),
            ("startup_output", failure.get("artifact", "child.startup.stdout.jsonl")),
            ("startup_report", failure.get("report_path")),
            ("bridge_stderr", str(session_dir) + ".bridge.stderr.log"),
        ]
        for name, raw in candidates:
            if not raw:
                continue
            path = Path(str(raw))
            if not path.is_absolute():
                path = session_dir / path
            path = path.resolve()
            handles.append({"name": name, "path": str(path), "present": path.is_file(),
                            "role": "recovery_artifact"})
        diagnostics = {
            "schema": "caol-startup-diagnostics-v1",
            "lifecycle_state": status.get("state"),
            "health": status.get("health", "unknown"),
            "pid": status.get("child_pid", owner.get("pid")),
            "bridge_pid": status.get("bridge_pid"),
            "birth": identity,
            "process_identity": identity,
            "run_id": owner.get("run_id", status.get("session_descriptor", {}).get("run_id")
                              if isinstance(status.get("session_descriptor"), Mapping) else None),
            "binding_id": status.get("binding_id"),
            "generation": status.get("session_generation"),
            "phase": status.get("phase", progress.get("state")),
            "error": status.get("error", status.get("reason", failure.get("reason"))),
            "startup_progress": progress or None,
            "startup_failure": failure or None,
            "recovery": {"handles": handles,
                         "note": "Handles point to retained diagnostics; unavailable health or absent files remain unknown."},
        }
        return diagnostics

    @staticmethod
    def request_artifact(session_dir: Path, request_id: str) -> dict[str, Any]:
        """Recover the exact submitted request envelope for one request id."""
        session_dir = Path(session_dir).resolve()
        path = session_dir / "requests" / (request_id + ".json")
        try:
            raw = path.read_bytes()
            value = json.loads(raw)
        except OSError:
            return {"ok": False, "error": "request_artifact_unavailable"}
        except (TypeError, ValueError, json.JSONDecodeError):
            return {"ok": False, "error": "request_artifact_is_not_json"}
        if not isinstance(value, Mapping) or value.get("request_id") != request_id:
            return {"ok": False, "error": "request_artifact_identity_mismatch"}
        receipt_path = session_dir / "responses" / (request_id + ".receipt.json")
        try:
            receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
        except (OSError, ValueError, json.JSONDecodeError):
            receipt = None
        if isinstance(receipt, Mapping) and receipt.get("request_sha256") and \
                receipt.get("request_sha256") != _digest((json.dumps(value.get("request", {}), ensure_ascii=False,
                                                                    separators=(",", ":")) + "\n").encode("utf-8")):
            return {"ok": False, "error": "request_artifact_hash_mismatch"}
        return {"ok": True, "request_id": request_id, "request": value.get("request"),
                "envelope": value, "sha256": _digest(raw), "artifact": str(path.relative_to(session_dir))}

    @staticmethod
    def request_result(session_dir: Path, request_id: str) -> dict[str, Any]:
        """Join only the recorded request envelope and its verified response."""
        request = FileBackedCockpitBridge.request_artifact(session_dir, request_id)
        if not request.get("ok"):
            return request
        receipt = FileBackedCockpitBridge.response_status(session_dir, request_id, summary=False)
        if not receipt.get("ok"):
            return {"ok": False, "request": request, "result": receipt,
                    "links": {"request_to_result": "pending_or_missing"}}
        response = FileBackedCockpitBridge.response_artifact(session_dir, request_id,
                                                              receipt["receipt"]["response_sha256"])
        if not response.get("ok"):
            return {"ok": False, "request": request, "result": response,
                    "links": {"request_to_result": "response_unavailable"}}
        return {"ok": True, "request": request, "receipt": receipt["receipt"],
                "response": response["response"],
                "links": {"request_to_result": "recorded",
                          "request_id": request_id,
                          "ordering": {"request": request.get("sha256"),
                                       "response": receipt["receipt"].get("response_sha256")}},
                "note": "This records request/result linkage; it does not infer gameplay causality from adjacency or spoken text."}

    @staticmethod
    def response_status(session_dir: Path, request_id: str, *, summary: bool = True,
                        selectors: Sequence[str] = (), diagnostics: bool = False) -> dict[str, Any]:
        path = Path(session_dir) / "responses" / (request_id + ".receipt.json")
        if not path.is_file():
            return {"ok": False, "error": "response_not_available_or_stale"}
        try:
            receipt = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return {"ok": False, "error": "response_receipt_unavailable_or_invalid"}
        if not isinstance(receipt, dict) or receipt.get("request_id") != request_id:
            return {"ok": False, "error": "response_receipt_identity_mismatch"}
        if not isinstance(receipt.get("response_sha256"), str) or not receipt.get("response_artifact"):
            return {"ok": False, "error": "response_receipt_unavailable_or_invalid"}
        result = {"ok": True, "receipt": receipt}
        if summary:
            recovered = FileBackedCockpitBridge.response_artifact(
                session_dir, request_id, receipt["response_sha256"])
            if not recovered.get("ok"):
                return {**recovered, "receipt": receipt}
            result["response"] = cockpit_evidence.compact(recovered["response"])
            selected = cockpit_evidence.selected_view(recovered["response"], selectors)
            if selected["selectors"]:
                result["selected"] = selected
            result["request_result"] = {
                "request_id": request_id,
                "status": "recorded" if (Path(session_dir) / "requests" / (request_id + ".json")).is_file() else "unavailable",
                "retrieve": "request-result --session-dir SESSION --request-id REQUEST",
            }
            result["retrieval"] = {
                "fields": "response-slice --session-dir SESSION --request-id REQUEST --selector FIELD [--contains TEXT] [--offset N --limit N]",
                "full": ["response-artifact", "--session-dir", str(session_dir),
                         "--request-id", request_id, "--sha256", receipt["response_sha256"]],
                "logs": "log-query (--path EXACT_LOG | --session-dir SESSION) [--run-id RUN] [--process-instance PROCESS] [--request-id REQUEST] [--actor-id ACTOR] [--actor-name NAME] [--event EVENT] [--where FIELD=JSON] [--select FIELD]",
                "omissions": "Omitted values carry selectors, types and sizes. Explicit fields/full retrieval preserve exact values; transport ok is separate from response ok and native acceptance.",
            }
            # Startup/process metadata is useful while diagnosing a failed
            # operation, but it is neither current player authority nor a
            # routine decision fact.  Keep it in the retained response route
            # and expose it explicitly on demand.
            if diagnostics or recovered["response"].get("ok") is not True:
                result["startup_diagnostics"] = FileBackedCockpitBridge.startup_diagnostics(session_dir)
        elif diagnostics:
            result["startup_diagnostics"] = FileBackedCockpitBridge.startup_diagnostics(session_dir)
        return result

    @staticmethod
    def response_artifact(session_dir: Path, request_id: str, sha256: str) -> dict[str, Any]:
        """Recover one complete retained response only through its exact receipt digest."""
        expected = str(sha256).strip().lower()
        if len(expected) != 64 or any(char not in "0123456789abcdef" for char in expected):
            return {"ok": False, "error": "response SHA-256 must be a lowercase hexadecimal digest"}
        receipt_result = FileBackedCockpitBridge.response_status(session_dir, request_id, summary=False)
        if not receipt_result.get("ok"):
            return receipt_result
        receipt = receipt_result["receipt"]
        if receipt.get("response_sha256") != expected:
            return {"ok": False, "error": "response_artifact_digest_mismatch"}
        artifact = (Path(session_dir) / str(receipt.get("response_artifact", ""))).resolve()
        expected_parent = (Path(session_dir) / "responses").resolve()
        if artifact.parent != expected_parent:
            return {"ok": False, "error": "response_artifact_path_invalid"}
        try:
            raw = artifact.read_bytes()
        except OSError:
            return {"ok": False, "error": "response_artifact_unavailable"}
        if _digest(raw) != expected:
            return {"ok": False, "error": "response_artifact_hash_mismatch"}
        try:
            value = json.loads(raw)
        except (TypeError, ValueError, json.JSONDecodeError):
            return {"ok": False, "error": "response_artifact_is_not_json"}
        if not isinstance(value, Mapping):
            return {"ok": False, "error": "response_artifact_is_not_an_object"}
        try:
            value = resolve_wire(value, directory=session_dir, binding_id=receipt["binding_id"])
        except (OSError, ValueError, KeyError) as error:
            return {"ok": False, "error": str(error)}
        return {"ok": True, "request_id": request_id, "response": value}

    @staticmethod
    def cleanup(session_dir: Path, binding_id: str) -> dict[str, Any]:
        status = json.loads((Path(session_dir) / "status.json").read_text(encoding="utf-8"))
        identity_error = _bridge_identity_error(status, require_alive=False)
        if identity_error:
            return {"ok": False, "error": identity_error}
        if status.get("binding_id") != binding_id:
            return {"ok": False, "error": "request_binding_drift"}
        if status.get("state") == "safe_to_cleanup":
            return {"ok": True, "cleanup": "already_accepted"}
        if status.get("state") == "cleaned" and status.get("cleanup", {}).get("status") == "accepted":
            return {"ok": True, "cleanup": "already_accepted"}
        if status.get("state") in {"starting", "preparing", "transitioning"}:
            _atomic_json(Path(session_dir) / "controls" / "pre-descriptor-cleanup.json",
                         {"control": "cleanup", "binding_id": binding_id})
            return {"ok": True, "cleanup": "requested"}
        if status.get("state") == "terminalizing":
            return {"ok": False, "error": "cleanup_requires_scenario_terminalization", "status": status}
        if status.get("state") == "reentry_failed":
            from startup_harness import pid_is_alive
            bridge_pid = int(status.get("bridge_pid", 0) or 0)
            if bridge_pid > 0 and pid_is_alive(bridge_pid):
                try:
                    _send_cleanup_control(Path(session_dir), binding_id)
                except OSError as error:
                    return {"ok": False, "error": "cleanup_transport_unavailable", "detail": str(error)}
                return {"ok": True, "cleanup": "requested"}
        if status.get("state") in {"process_dead", "bridge_failed", "terminalization_failed", "reentry_failed"}:
            bridge = FileBackedCockpitBridge(Path(session_dir), [], binding_id=binding_id)
            cleanup = bridge._emergency_cleanup(explicit_quit=True)
            _atomic_json(Path(session_dir) / "status.json", {**status, "cleanup": cleanup})
            return {"ok": cleanup.get("game", {}).get("status") in {
                "terminated", "already_exited", "killed", "terminated_during_kill_escalation",
            }, "cleanup": cleanup}
        try:
            _send_cleanup_control(Path(session_dir), binding_id)
        except OSError as error:
            return {"ok": False, "error": "cleanup_transport_unavailable", "detail": str(error)}
        return {"ok": True, "cleanup": "requested"}

    @staticmethod
    def response_slice(session_dir: Path, request_id: str, selector: str,
                       offset: int = 0, limit: int | None = None, contains: str | None = None) -> dict[str, Any]:
        if not str(selector).strip():
            return {"ok": False, "error": "selected_response_slice_is_required"}
        receipt_result = FileBackedCockpitBridge.response_status(session_dir, request_id, summary=False)
        if not receipt_result.get("ok"):
            return receipt_result
        receipt = receipt_result["receipt"]
        recovered = FileBackedCockpitBridge.response_artifact(session_dir, request_id, receipt["response_sha256"])
        if not recovered.get("ok"):
            return recovered
        resolved = cockpit_evidence.resolve_surface_selector(recovered["response"], selector)
        if not resolved["ok"]:
            return {"ok": False, "error": resolved["reason"], "selector": selector,
                    "request_id": request_id, "response_sha256": receipt["response_sha256"],
                    "candidate_selectors": resolved["candidate_selectors"]}
        try:
            value = cockpit_evidence.select(recovered["response"], resolved["resolved_selector"])
        except (KeyError, IndexError):
            return {"ok": False, "error": "selected_response_slice_is_unavailable",
                    "selector": selector, "resolved_selector": resolved["resolved_selector"],
                    "hint": "Inspect a field from the current view." +
                    (" Use play performance for turn timing." if selector == "performance-turn-state" else "")}
        result = {"ok": True, "request_id": request_id, "response_sha256": receipt["response_sha256"],
                  "selector": selector, "resolved_selector": resolved["resolved_selector"]}
        if isinstance(value, ArchiveSequence):
            if offset < 0 or (limit is not None and limit <= 0):
                return {"ok": False, "error": "slice_paging_requires_array_and_valid_range"}
            if contains is None:
                end = len(value) if limit is None else min(len(value), offset + limit)
                page = value if offset == 0 and limit is None else value[offset:end]
                return {**result, "page": {"offset": offset, "total": len(value),
                        "next_offset": end if end < len(value) else None}, "slice": page}
            matched, selected, indices = 0, [], []
            for index, row in enumerate(value):
                text = "".join(json_chunks(row))
                if contains.casefold() not in text.casefold():
                    continue
                if matched >= offset and (limit is None or len(selected) < limit):
                    selected.append(row)
                    indices.append(index)
                matched += 1
            return {**result, "filter": {"contains": contains, "total": len(value), "matched": matched},
                    "source_indices": indices, "page": {"offset": offset, "total": matched,
                    "next_offset": offset + len(selected) if offset + len(selected) < matched else None},
                    "slice": selected}
        if contains is not None:
            if not isinstance(value, list):
                return {"ok": False, "error": "slice_filter_requires_array", "selector": selector,
                        "hint": "--contains filters lists only. Remove --contains to inspect this value; for an object, append .KEY to select one field."}
            total = len(value)
            indices = [i for i, row in enumerate(value) if contains.casefold() in json.dumps(row, ensure_ascii=False).casefold()]
            value = [value[i] for i in indices]
            result["filter"] = {"contains": contains, "total": total, "matched": len(value)}
            result["source_indices"] = indices[offset:None if limit is None else offset + limit]
        if limit is not None or offset:
            if not isinstance(value, list) or offset < 0 or (limit is not None and limit <= 0):
                return {"ok": False, "error": "slice_paging_requires_array_and_valid_range"}
            end = len(value) if limit is None else offset + limit
            result["page"] = {"offset": offset, "total": len(value),
                              "next_offset": end if end < len(value) else None}
            value = value[offset:end]
        return {**result, "slice": value}

    @staticmethod
    def response_compare(session_dir: Path, before_request_id: str, after_request_id: str,
                         selectors: Sequence[str] = ()) -> dict[str, Any]:
        """Compare two retained responses without replaying either request."""
        if before_request_id == after_request_id:
            return {"ok": False, "error": "comparison_requires_distinct_request_ids"}
        before = FileBackedCockpitBridge.response_status(session_dir, before_request_id, summary=False)
        after = FileBackedCockpitBridge.response_status(session_dir, after_request_id, summary=False)
        if not before.get("ok") or not after.get("ok"):
            return {"ok": False, "error": "comparison_response_unavailable",
                    "before": before, "after": after}
        before_full = FileBackedCockpitBridge.response_artifact(
            session_dir, before_request_id, before["receipt"]["response_sha256"])
        after_full = FileBackedCockpitBridge.response_artifact(
            session_dir, after_request_id, after["receipt"]["response_sha256"])
        if not before_full.get("ok") or not after_full.get("ok"):
            return {"ok": False, "error": "comparison_response_artifact_unavailable",
                    "before": before_full, "after": after_full}
        comparison = cockpit_evidence.compare_selected(before_full["response"], after_full["response"], selectors)
        comparison["requests"] = {
            "before": {"request_id": before_request_id, "response_sha256": before["receipt"]["response_sha256"]},
            "after": {"request_id": after_request_id, "response_sha256": after["receipt"]["response_sha256"]},
            "retrieve": "request-result --session-dir SESSION --request-id REQUEST",
        }
        return {"ok": True, "comparison": comparison,
                "startup_diagnostics": FileBackedCockpitBridge.startup_diagnostics(session_dir)}


class FileBackedCockpitClient:
    """Submit a live request once and collect its retained response separately.

    A delayed artifact is an in-flight request, not authority to submit the
    same request identity again.  Callers retain the returned request id and
    use ``collect_response`` until the bridge publishes its receipt.
    """

    @staticmethod
    def submit_once(session_dir: Path, *, request_id: str, binding_id: str,
                    request: Mapping[str, Any]) -> dict[str, Any]:
        return FileBackedCockpitBridge.send_request(
            session_dir, request_id=request_id, binding_id=binding_id, request=request,
        )

    @staticmethod
    def collect_response(session_dir: Path, request_id: str) -> dict[str, Any]:
        return FileBackedCockpitBridge.response_status(session_dir, request_id)


class FreshObservationSequence:
    """Own a single observe/act chain without re-submitting delayed requests.

    The file bridge deliberately rejects repeated request ids.  This small
    client records the outstanding id separately from its response collection
    and permits an action only for the newest, still-unconsumed observation.
    """

    def __init__(self, session_dir: Path, binding_id: str, request_prefix: str):
        self.session_dir = session_dir
        self.binding_id = binding_id
        self.request_prefix = request_prefix
        self._serial = 0
        self._latest_observation_id = ""
        self._consumed_observation_ids: set[str] = set()
        self._submitted_request_ids: set[str] = set()

    def _submit(self, suffix: str, request: Mapping[str, Any]) -> str:
        self._serial += 1
        request_id = f"{self.request_prefix}-{suffix}-{self._serial:04d}"
        if request_id in self._submitted_request_ids:
            raise ValueError("duplicate_cockpit_request_id")
        submitted = FileBackedCockpitClient.submit_once(
            self.session_dir, request_id=request_id, binding_id=self.binding_id, request=request,
        )
        if not submitted.get("ok") or submitted.get("request_id") != request_id:
            raise ValueError("cockpit_request_submission_failed")
        self._submitted_request_ids.add(request_id)
        return request_id

    def collect(self, request_id: str) -> dict[str, Any]:
        """Collect a retained response only; this never sends another request."""
        return FileBackedCockpitClient.collect_response(self.session_dir, request_id)

    def observe(self) -> str:
        request_id = self._submit("observe", {"action": "game.observe"})
        return request_id

    def accept_observation(self, request_id: str) -> str:
        response = self.collect(request_id)
        if not response.get("ok"):
            return ""
        artifact = self.session_dir / str(response["receipt"]["response_artifact"])
        result = json.loads(artifact.read_text(encoding="utf-8"))
        # ``game.observe`` returns its observation under ``result`` while a
        # successful ``game.act`` returns the successor under ``observation``.
        # Keep one handoff path so the next advertised action always receives
        # the newest nonempty authoritative frame id; never retain an empty
        # id or fall back to the consumed frame.
        observation = result.get("observation")
        observation_id = str(result.get("result", {}).get("observation_id", "")).strip()
        if not observation_id and isinstance(observation, Mapping):
            observation_id = str(observation.get("observation_id", "")).strip()
        if not observation_id:
            raise ValueError("fresh_observation_id_is_required")
        self._latest_observation_id = observation_id
        return observation_id

    def act(self, action_id: str, stable_id: str | None = None) -> str:
        observation_id = self._latest_observation_id
        if not observation_id or observation_id in self._consumed_observation_ids:
            raise ValueError("fresh_unconsumed_observation_is_required")
        request: dict[str, Any] = {
            "action": "game.act", "observation_id": observation_id, "action_id": action_id,
        }
        if stable_id is not None:
            request["stable_id"] = stable_id
        request_id = self._submit(
            "act", request,
        )
        self._consumed_observation_ids.add(observation_id)
        return request_id


def main(argv: Sequence[str] | None = None) -> int:
    from evidence_display import emit, PresentationParser
    parser = PresentationParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    serve = commands.add_parser("serve")
    serve.add_argument("--session-dir", required=True)
    serve.add_argument("--binding-id", required=True)
    serve.add_argument("--authorization-token-id", default="")
    serve.add_argument("--require-session-ready", action="store_true")
    serve.add_argument("--pre-descriptor-prefix-json", default="[]")
    serve.add_argument("--session-reentries", type=int, default=0)
    serve.add_argument("--reentry-command-json", default="[]")
    serve.add_argument("cockpit_command", nargs=argparse.REMAINDER)
    start = commands.add_parser("start")
    start.add_argument("--session-dir", required=True)
    start.add_argument("--binding-id", required=True)
    start.add_argument("--authorization-token-id", default="")
    start.add_argument("--require-session-ready", action="store_true")
    start.add_argument("--pre-descriptor-prefix-json", default="[]")
    start.add_argument("--session-reentries", type=int, default=0)
    start.add_argument("--reentry-command-json", default="[]")
    start.add_argument("cockpit_command", nargs=argparse.REMAINDER)
    request = commands.add_parser("request")
    request.add_argument("--session-dir", required=True)
    request.add_argument("--binding-id", required=True)
    request.add_argument("--request-id", required=True)
    request.add_argument("--request-json", required=True)
    status = commands.add_parser("response-status", help="Verified compact observation, action availability, outcomes and field discovery")
    status.add_argument("--session-dir", required=True)
    status.add_argument("--request-id", required=True)
    status.add_argument("--select", "--selection", action="append", default=[], metavar="FIELD",
                        help="Optional exact field path(s) to expose without rendering the whole response")
    status.add_argument("--diagnostics", action="store_true",
                        help="Include retained startup/process diagnostics for recovery; omitted from ordinary success replies")
    compare = commands.add_parser("response-compare", aliases=["compare"], help="Compare selected fields from two retained responses")
    compare.add_argument("--session-dir", required=True)
    compare.add_argument("--before-request-id", "--before", dest="before_request_id", required=True)
    compare.add_argument("--after-request-id", "--after", dest="after_request_id", required=True)
    compare.add_argument("--select", action="append", default=[], metavar="FIELD")
    request_result = commands.add_parser("request-result", help="Retrieve one recorded request and its verified result")
    request_result.add_argument("--session-dir", required=True)
    request_result.add_argument("--request-id", required=True)
    request_artifact = commands.add_parser("request-artifact", help="Retrieve one exact submitted request envelope")
    request_artifact.add_argument("--session-dir", required=True)
    request_artifact.add_argument("--request-id", required=True)
    response = commands.add_parser("response-slice")
    response.add_argument("--session-dir", required=True)
    response.add_argument("--request-id", required=True)
    response.add_argument("--selector", required=True)
    response.add_argument("--offset", type=int, default=0)
    response.add_argument("--limit", type=int)
    response.add_argument("--contains", help="Filter a selected array by case-insensitive text before paging; source indices are preserved")
    artifact = commands.add_parser("response-artifact")
    artifact.add_argument("--session-dir", required=True)
    artifact.add_argument("--request-id", required=True)
    artifact.add_argument("--sha256", required=True)
    logs = commands.add_parser("log-query", help="Filter exact JSONL/debug logs before compact rendering; retain raw record handles")
    log_source = logs.add_mutually_exclusive_group(required=True)
    log_source.add_argument("--path", action="append")
    log_source.add_argument("--session-dir", help="Query retained response artifacts in this exact bridge session")
    for field in ("run-id", "process-instance", "request-id", "actor-id", "actor-name", "frame-id", "event"):
        logs.add_argument("--" + field)
    logs.add_argument("--where", action="append", default=[], metavar="FIELD=JSON")
    logs.add_argument("--select", action="append", default=[], metavar="FIELD")
    logs.add_argument("--contains", help="Case-insensitive text filter within records already selected by semantic identities/fields")
    logs.add_argument("--snapshot", help="Freeze paging to the source ranges and filters of this snapshot digest")
    logs.add_argument("--offset", type=int, default=0)
    logs.add_argument("--limit", type=int, default=20, help="Rows per page; all matches are counted and pageable")
    logs.add_argument("--decisions", action="store_true", help="Compact, source-handled NPC decision and group-search rows")
    logs.add_argument("--operation-id", help="Exact hostile operation for --decisions")
    logs.add_argument("--group-id", help="Exact scenario trace group for --decisions")
    logs.add_argument("--actor", action="append", type=int, default=[], help="Selected actor ID; repeat for --decisions")
    logs.add_argument("--from-turn", type=int, help="First included turn or overlapping repeat span")
    logs.add_argument("--to-turn", type=int, help="Last included turn or overlapping repeat span")
    record = commands.add_parser("record-artifact", help="Verify and retrieve an exact retained log record or selected fields")
    record.add_argument("--path", required=True)
    record.add_argument("--offset", type=int, required=True)
    record.add_argument("--length", type=int, required=True)
    record.add_argument("--sha256", required=True)
    record.add_argument("--select", action="append", default=[], metavar="FIELD")
    cleanup = commands.add_parser("cleanup")
    cleanup.add_argument("--session-dir", required=True)
    cleanup.add_argument("--binding-id", required=True)
    args = parser.parse_args(argv)
    if args.command == "log-query":
        if args.offset < 0 or args.limit <= 0:
            parser.error("offset must be nonnegative and limit positive")
        if args.decisions:
            if (not args.run_id or bool(args.operation_id) == bool(args.group_id) or args.event or args.actor_id or args.actor_name or
                    args.process_instance or args.request_id or args.frame_id or args.where or args.contains):
                parser.error("--decisions requires --run-id and exactly one --operation-id or --group-id")
        elif args.operation_id or args.group_id or args.actor or args.from_turn is not None or args.to_turn is not None:
            parser.error("decision scope options require --decisions")
        filters = {k: getattr(args, k) for k in ("run_id", "process_instance", "request_id", "actor_id", "actor_name", "frame_id", "event")
                   if getattr(args, k) is not None}
        try:
            for expression in args.where:
                key, value = expression.split("=", 1)
                filters[key] = json.loads(value)
        except (ValueError, json.JSONDecodeError):
            parser.error("--where requires FIELD=JSON (quote string values as JSON)")
        if args.session_dir:
            responses_dir = Path(args.session_dir) / "responses"
            if not responses_dir.is_dir():
                emit({"ok": False, "error": "session_responses_unavailable"})
                return 1
            paths = sorted(p for p in responses_dir.glob("*.json") if not p.name.endswith(".receipt.json"))
        else:
            paths = [Path(p) for p in args.path]
        decision = ({"operation_id": args.operation_id, "group_id": args.group_id,
                     "actor_ids": sorted(set(args.actor)),
                     "from_turn": args.from_turn, "to_turn": args.to_turn} if args.decisions else None)
        result = cockpit_evidence.query(paths, filters, args.select, args.offset, args.limit,
                                        args.contains, args.snapshot, decision)
        emit(result)
        return 0 if result["ok"] else 1
    if args.command == "record-artifact":
        result = cockpit_evidence.record_artifact(Path(args.path), args.offset, args.length, args.sha256, args.select)
        emit(result)
        return 0 if result["ok"] else 1
    if args.command == "start":
        try:
            prefix = json.loads(args.pre_descriptor_prefix_json)
        except json.JSONDecodeError:
            parser.error("--pre-descriptor-prefix-json must be valid JSON")
        if not isinstance(prefix, list) or any(not isinstance(item, Mapping) for item in prefix):
            parser.error("--pre-descriptor-prefix-json must be an array of objects")
        if args.session_reentries < 0:
            parser.error("--session-reentries must be non-negative")
        try:
            reentry_command = json.loads(args.reentry_command_json)
        except json.JSONDecodeError:
            parser.error("--reentry-command-json must be valid JSON")
        if not isinstance(reentry_command, list) or any(not isinstance(part, str) for part in reentry_command):
            parser.error("--reentry-command-json must be an array of strings")
        command = list(args.cockpit_command)
        if command[:1] == ["--"]:
            command = command[1:]
        bridge_command = [
            sys.executable, str(Path(__file__).resolve()), "serve",
            "--session-dir", args.session_dir, "--binding-id", args.binding_id,
            "--authorization-token-id", args.authorization_token_id,
            *( ["--require-session-ready"] if args.require_session_ready else [] ),
            "--pre-descriptor-prefix-json", json.dumps(prefix, separators=(",", ":")),
            "--session-reentries", str(args.session_reentries),
            "--reentry-command-json", json.dumps(reentry_command, separators=(",", ":")),
            "--", *command,
        ]
        error_path = Path(str(args.session_dir) + ".bridge.stderr.log")
        error_path.parent.mkdir(parents=True, exist_ok=True)
        with error_path.open("a", encoding="utf-8") as error_log:
            child = subprocess.Popen(bridge_command, stdin=subprocess.DEVNULL,
                                     stdout=subprocess.DEVNULL, stderr=error_log,
                                     **({"creationflags": subprocess.DETACHED_PROCESS |
                                         subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.CREATE_BREAKAWAY_FROM_JOB}
                                        if os.name == "nt" else {"start_new_session": True}))
        from startup_harness import process_generation_snapshot
        print(json.dumps({"ok": True, "schema": SCHEMA, "bridge_pid": child.pid,
                          "host": socket.gethostname(), "bridge_process_generation": process_generation_snapshot(child.pid),
                          "session_dir": args.session_dir, "binding_id": args.binding_id}))
        return 0
    if args.command == "serve":
        try:
            prefix = json.loads(args.pre_descriptor_prefix_json)
        except json.JSONDecodeError:
            parser.error("--pre-descriptor-prefix-json must be valid JSON")
        if not isinstance(prefix, list) or any(not isinstance(item, Mapping) for item in prefix):
            parser.error("--pre-descriptor-prefix-json must be an array of objects")
        if args.session_reentries < 0:
            parser.error("--session-reentries must be non-negative")
        try:
            reentry_command = json.loads(args.reentry_command_json)
        except json.JSONDecodeError:
            parser.error("--reentry-command-json must be valid JSON")
        if not isinstance(reentry_command, list) or any(not isinstance(part, str) for part in reentry_command):
            parser.error("--reentry-command-json must be an array of strings")
        command = list(args.cockpit_command)
        if command[:1] == ["--"]:
            command = command[1:]
        return FileBackedCockpitBridge(
            Path(args.session_dir), command, binding_id=args.binding_id,
            authorization_token_id=args.authorization_token_id,
            require_session_ready=args.require_session_ready,
            pre_descriptor_prefix=prefix,
            session_reentries=args.session_reentries,
            reentry_command=reentry_command,
        ).serve()
    if args.command == "request":
        value = json.loads(args.request_json)
        if not isinstance(value, Mapping):
            parser.error("--request-json must decode to an object")
        print(json.dumps(FileBackedCockpitBridge.send_request(Path(args.session_dir), request_id=args.request_id,
                                                              binding_id=args.binding_id, request=value)))
        return 0
    if args.command == "response-status":
        selectors = [part.strip() for value in args.select for part in value.split(",") if part.strip()]
        emit(FileBackedCockpitBridge.response_status(Path(args.session_dir), args.request_id,
                                                      selectors=selectors, diagnostics=args.diagnostics))
        return 0
    if args.command in {"response-compare", "compare"}:
        selectors = [part.strip() for value in args.select for part in value.split(",") if part.strip()]
        result = FileBackedCockpitBridge.response_compare(
            Path(args.session_dir), args.before_request_id, args.after_request_id, selectors)
        emit(result)
        return 0 if result.get("ok") else 1
    if args.command == "request-result":
        result = FileBackedCockpitBridge.request_result(Path(args.session_dir), args.request_id)
        emit(result)
        return 0 if result.get("ok") else 1
    if args.command == "request-artifact":
        result = FileBackedCockpitBridge.request_artifact(Path(args.session_dir), args.request_id)
        emit(result)
        return 0 if result.get("ok") else 1
    if args.command == "cleanup":
        print(json.dumps(FileBackedCockpitBridge.cleanup(Path(args.session_dir), args.binding_id)))
        return 0
    if args.command == "response-artifact":
        result = FileBackedCockpitBridge.response_artifact(
            Path(args.session_dir), args.request_id, args.sha256)
    else:
        result = FileBackedCockpitBridge.response_slice(
            Path(args.session_dir), args.request_id, args.selector, args.offset, args.limit, args.contains)
    emit(result)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
