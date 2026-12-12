"""Player-only setup for isolated playtests. Apply once, before the first live input."""
from functools import lru_cache
import json
from pathlib import Path


STANDARD = ("DEBUG_LS", "DEBUG_NODMG")
PRESETS = {
    "as_saved": (),
    "observer": STANDARD,
    "long_watch": (*STANDARD, "DEBUG_NOTEMP"),
    "travel": (*STANDARD, "DEBUG_STAMINA"),
    "night_survey": (*STANDARD, "DEBUG_NIGHTVISION"),
    "craft_setup": (*STANDARD, "DEBUG_CS", "DEBUG_CNF"),
}


@lru_cache(maxsize=1)
def catalog():
    path = Path(__file__).resolve().parents[2] / "data/json/mutations/debug.json"
    return frozenset(t["id"] for t in json.loads(path.read_bytes())
                     if t.get("type") == "mutation" and t.get("id"))


def point(pos):
    return isinstance(pos, list) and len(pos) == 3 and all(type(n) is int for n in pos)


def _damage_traits(traits):
    if not set(STANDARD) <= traits:
        raise ValueError("Damage observations require life support and initial invincibility")
    modifiers = {"DEBUG_PREVENT_DEATH", "DEBUG_HP", "DEBUG_HP_REGEN", "MUT_DEBUG_FREE_DODGES"}
    if traits & modifiers:
        raise ValueError("Extra health or avoidance modifiers invalidate damage observations")


def settings(spec):
    """Choose observational conveniences by task. No visibility or travel changes by default."""
    if not isinstance(spec, dict):
        raise ValueError("Expected player settings")
    if spec.get("mode") == "stationary" and type(spec.get("turns", 0)) is not int:
        raise ValueError("Expected an integer watch duration")
    long_watch = spec.get("mode") == "stationary" and spec.get("turns", 0) >= 3600
    profile = spec.get("preset", "long_watch" if long_watch else "observer")
    if not isinstance(profile, str) or profile not in PRESETS:
        raise ValueError(f"Unknown player preset: {profile}")
    mode = spec.get("safe_mode", "preserve" if profile == "as_saved" else "off")
    if mode not in ("on", "off", "preserve"):
        raise ValueError("safe_mode must be on, off or preserve")
    traits = spec.get("mutations", [])
    if not isinstance(traits, list) or not all(isinstance(t, str) for t in traits):
        raise ValueError("mutations must be a list of debug trait IDs")
    traits = sorted(set(PRESETS[profile]).union(traits))
    if not set(traits) <= catalog():
        raise ValueError("Unknown debug mutation in case")
    targets = spec.get("distractions", [])
    if not isinstance(targets, list):
        raise ValueError("Expected a list of identified distractions")
    protected_ids = spec.get("protected_npcs", [])
    if not isinstance(protected_ids, list) or not all(type(i) is int and i > 0 for i in protected_ids):
        raise ValueError("Expected positive protected NPC IDs")
    protected = set(protected_ids)
    selected = set()
    if spec.get("scouts"):
        protected.update((4, 5, 7, 8))
    positions = set()
    for entry in targets:
        if (not isinstance(entry, dict) or entry.get("kind") not in ("npc", "monster")
                or not isinstance(entry.get("name"), str) or not entry["name"].strip()
                or not point(entry.get("pos")) or tuple(entry["pos"]) in positions):
            raise ValueError("Expected a named distraction at a unique exact position")
        if entry["kind"] == "npc":
            actor = entry.get("id")
            if len(entry) != 4 or type(actor) is not int or actor <= 0 or actor in protected or actor in selected:
                raise ValueError("NPC setup requires a unique, unprotected positive ID")
            selected.add(actor)
        elif len(entry) != 3:
            raise ValueError("Monster setup uses only kind, name and position")
        positions.add(tuple(entry["pos"]))
    config = dict(preset=profile, mutations=traits, safe_mode=mode, distractions=targets)
    if "damage_after" in spec:
        offset = spec["damage_after"]
        if (spec.get("mode") != "stationary" or spec.get("scouts") or type(offset) is not int
                or not 0 <= offset < spec.get("turns", 0)):
            raise ValueError("Release requires a turn inside a stationary, non-scout observation")
        _damage_traits(set(traits))
        config["damage_after"] = offset
    return config


def environment(folder, spec):
    cfg = settings(spec)
    env = dict(OPENCLAW_FACTORY_PLAYER_RESULT=str(folder / "player-setup.json"),
               OPENCLAW_FACTORY_PLAYER_TRAITS=",".join(cfg["mutations"]),
               OPENCLAW_FACTORY_SAFE_MODE=cfg["safe_mode"],
               OPENCLAW_FACTORY_DISTRACTIONS=json.dumps(cfg["distractions"]))
    if "damage_after" in cfg:
        env.update(OPENCLAW_FACTORY_DAMAGE_AFTER=str(cfg["damage_after"]),
                   OPENCLAW_FACTORY_DAMAGE_TRACE=str(folder.resolve() / "damage.jsonl"))
    return env


def _traits(record, field):
    values = record.get(field)
    if (not isinstance(values, list) or not all(isinstance(t, str) and t.strip() for t in values)
            or len(set(values)) != len(values)):
        raise ValueError(f"Invalid debug traits in {field}")
    return set(values)


def _verify_interventions(record, requested):
    receipts = record.get("interventions")
    if not isinstance(receipts, list) or len(receipts) != len(requested):
        raise ValueError("Unexpected setup intervention count")
    seen = set()
    for i, (target, result) in enumerate(zip(requested, receipts)):
        if not isinstance(result, dict):
            raise ValueError("Missing intervention record")
        identity = result.get("identity")
        if target["kind"] == "npc":
            matched = identity == f"character:{target['id']}"
        else:
            matched = (isinstance(identity, str) and identity.startswith("process:")
                       and identity.removeprefix("process:").strip())
        before, after = result.get("before"), result.get("after")
        if (not matched or identity in seen
                or result.get("schema") != "caol-debug-creature-intervention-v1"
                or result.get("operation") != "native_debug_kill"
                or result.get("request_id") != f"factory-setup-{i}"
                or result.get("run_id") != record["run_id"]
                or not point(result.get("absolute_ms")) or result["absolute_ms"] != target["pos"]
                or result.get("name") != target["name"] or result.get("gameplay_credit") is not False
                or type(result.get("observed_turn")) is not int or result["observed_turn"] != record["turn"]
                or not isinstance(before, dict) or before.get("dead") is not False
                or not isinstance(after, dict) or after.get("dead") is not True):
            raise ValueError("Unverified setup intervention")
        seen.add(identity)


def verify(folder, spec, *, run_id=None):
    cfg = settings(spec)
    try:
        record = json.loads((folder / "player-setup.json").read_bytes())
    except (OSError, ValueError) as exc:
        raise ValueError("No native player setup receipt. Rebuild the terminal game.") from exc
    if not isinstance(record, dict):
        raise ValueError("Invalid player setup receipt")
    if (record.get("ok") is not True or not point(record.get("player"))
            or type(record.get("turn")) is not int or not isinstance(record.get("run_id"), str)
            or not record["run_id"].strip() or (run_id is not None and record["run_id"] != run_id)):
        raise ValueError(f"Player setup failed: {record.get('error', 'invalid receipt or run')}")
    before = _traits(record, "traits_before")
    after = _traits(record, "traits_after")
    if before.union(cfg["mutations"]) != after:
        raise ValueError("Active debug traits differ from the requested setup")
    mode = cfg["safe_mode"]
    safe = record.get("safe_mode_before")
    auto = record.get("auto_safe_mode_before")
    expected = safe if mode == "preserve" else mode == "on"
    expected_auto = False if mode == "off" else auto
    if (type(safe) is not bool or type(auto) is not bool or record.get("safe_mode_after") is not expected
            or record.get("auto_safe_mode_after") is not expected_auto):
        raise ValueError("Unexpected safe mode after setup")
    if "damage_after" in cfg:
        _damage_traits(after)
    _verify_interventions(record, cfg["distractions"])
    return dict(record, preset=cfg["preset"], requested=cfg["mutations"])


def damage_result(folder, spec, setup, *, end_turn):
    """Check every turn after release, retaining the first measured loss even after healing."""
    cfg = settings(spec)
    if ("damage_after" not in cfg or not isinstance(setup, dict) or setup.get("ok") is not True
            or type(setup.get("turn")) is not int or not point(setup.get("player"))
            or not isinstance(setup.get("run_id"), str) or not setup["run_id"].strip()):
        raise ValueError("Expected a verified damage observation setup")
    release = setup["turn"] + cfg["damage_after"]
    if type(end_turn) is not int or not release <= end_turn <= setup["turn"] + spec["turns"]:
        raise ValueError("End turn outside the damage observation window")
    original = _traits(setup, "traits_after")
    _damage_traits(original)
    if not set(cfg["mutations"]) <= original:
        raise ValueError("Missing requested traits before release")
    expected = original - {"DEBUG_NODMG"}
    turn = release
    first_loss = None
    loss = {}
    baseline = first_hp = last_hp = None
    try:
        with (folder / "damage.jsonl").open(encoding="utf-8") as trace:
            for line in trace:
                row = json.loads(line)
                if (not isinstance(row, dict) or row.get("ok") is not True or "error" in row
                        or row.get("run_id") != setup["run_id"] or type(row.get("turn")) is not int
                        or row["turn"] != turn or turn > end_turn):
                    raise ValueError(f"Unverified damage sample for turn {turn}")
                if not point(row.get("player")) or row["player"] != setup["player"]:
                    raise ValueError(f"Player displaced at turn {turn}")
                if _traits(row, "traits") != expected:
                    raise ValueError(f"Unexpected active traits at turn {turn}")
                hp = row.get("hp")
                if (not isinstance(hp, dict) or not hp
                        or not all(k.strip() and type(v) is int for k, v in hp.items())):
                    raise ValueError(f"Invalid health sample at turn {turn}")
                if turn == release:
                    if _traits(row, "traits_before") != original:
                        raise ValueError("Wrong traits immediately before invincibility release")
                    baseline = hp
                elif "traits_before" in row or hp.keys() != baseline.keys():
                    raise ValueError(f"Repeated release or changed body parts at turn {turn}")
                elif first_loss is None:
                    # A simultaneous gain elsewhere must not conceal a wounded limb.
                    loss = {part: value - hp[part] for part, value in baseline.items() if hp[part] < value}
                    if loss:
                        first_loss, first_hp = turn, hp
                last_hp = hp
                turn += 1
    except OSError as exc:
        raise ValueError("Missing native damage trace") from exc
    if turn != end_turn + 1:
        raise ValueError(f"Missing damage sample at turn {turn}")
    return dict(run_id=setup["run_id"], player=setup["player"], release_turn=release,
                traits_before=sorted(original), traits_after=sorted(expected), samples=turn - release,
                first_loss_turn=first_loss, end_turn=end_turn, baseline_hp=baseline,
                first_loss_hp=first_hp, loss=loss, end_hp=last_hp)


def wait_policy(spec):
    if "policy" in spec:
        if spec["policy"] not in ("stop", "safe", "ignore"):
            raise ValueError("Unknown interruption policy")
        return spec["policy"]
    if spec.get("interrupt_response") or spec.get("challenge") or spec.get("mode") == "explore":
        return "stop"
    return "ignore" if spec.get("preset") != "as_saved" else "stop"
