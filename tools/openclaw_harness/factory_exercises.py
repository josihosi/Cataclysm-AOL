#!/usr/bin/env python3
"""Prepare the R050 open-room visit and a one-minute interrupted wait, without launching a game.

Run factory_exercises.py NEW_DIRECTORY to generate cases.json and a disposable
world. Supply --receipt RECEIPT --deadline UNIX_SECONDS to also generate
campaign.json for factory_play.py run. The ordinary launcher owns game options.
"""
import argparse
import json
import math
import os
from pathlib import Path
import shutil
import tempfile
import uuid

import startup_harness as harness


ROOM = "r050_rural_roof_bandit_only_v1"
INTERRUPTION = "r019_keep_watch_off_positive_progress_v1"
PLAYER = "#VGVzdDAw.sav.zzip"
START = [3156, 3449, 0]
DOG = "factory-native-wait-r050-west"


def cases(world):
    return [
        dict(id="open-floor", world="live-debug:" + ROOM, mode="explore",
             question="Walk up to the visible brazier. Stand one tile west of it, then return "
                      "to your starting square. Leave it untouched.",
             max_actions=14, visit_and_return=[3158, 3449, 0]),
        dict(id="interrupted", world=str(world), mode="stationary", turns=60,
             question="Listen here for at most a minute. If you hear any noise, cancel the wait "
                      "and flee one square away from any visible threat. If safe mode blocks the "
                      "step, you may use its normal toggle. Stop after moving.",
             policy="stop", max_actions=12, interrupt_response="flee"),
    ]


def _write(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


def _digest(world):
    value, error = harness.sha256_tree(world)
    if error:
        raise ValueError(error)
    return value


def _stage(world):
    fixtures = harness.profile_fixture_root("live-debug")
    source = fixtures / ROOM / "save" / "TestSetup00"
    expected = harness.load_fixture_manifest(fixtures / ROOM)["saved_sha256_tree"]
    if _digest(source) != expected:
        raise ValueError("The original R050 room no longer matches its manifest")
    shutil.copytree(source, world)
    if _digest(world) != expected:
        raise ValueError("Incomplete R050 copy")
    harness._make_profile_tree_owner_writable(world)

    # The historical R019 source lacks its player file. Keep its tested
    # placement procedure but use the clear western stretch in this room.
    recipe = harness.load_fixture_manifest(fixtures / INTERRUPTION)["save_transforms"]
    if [r["kind"] for r in recipe] != ["clear_avatar_auto_move", "active_monsters_near_player"]:
        raise ValueError("Unexpected R019 setup")
    for step in recipe:
        step["player_save"] = PLAYER
    dog, = recipe[-1]["monsters"]
    dog.update(offset_ms=[-6, 0, 0], fixture_actor_id=DOG, moves=0)
    report = harness.apply_fixture_save_transforms(world, recipe)
    qualification, = report[-1]["native_close_hostile_qualifications"]
    if (qualification["boundary_entry_steps"] != 1 or not qualification["visible"]
            or qualification["initial_dangerous_proximity_eligible"]):
        raise ValueError("Expected one step to the native proximity threshold")

    _, _, state, _ = harness.load_saved_player_payload(world, PLAYER)
    actor, = state["active_monsters"]
    if (state["player"]["location"] != START or state["turn"] != 5216234
            or actor["location"] != [3150, 3449, 0] or actor["moves"] != 0
            or actor["typeid"] != "mon_zombie_dog" or actor["values"]["caol_fixture_actor_id"] != DOG):
        raise ValueError("Wrong saved starting position or actor")

    # The native eligibility helper checks terrain. Check furniture separately.
    audit = harness.audit_map_tiles_near_player(
        world, player_save=PLAYER, offsets=[(x, 0, 0) for x in range(-6, 4)])
    tiles = {t["offset_ms"][0]: t for t in audit["tiles"]}
    if (set(tiles) != set(range(-6, 4)) or "f_brazier" not in tiles[3]["furniture"]
            or any(tiles[x].get("furniture") or tiles[x]["terrain"] != "t_floor"
                   for x in range(-6, 3))):
        raise ValueError("Approach or brazier location changed")
    if _digest(source) != expected:
        raise ValueError("The source changed during preparation")
    return dict(source=str(source), source_sha256=expected, world_sha256=_digest(world),
                turn=state["turn"], player=START, inherits=INTERRUPTION, transforms=recipe,
                setup_only=True, qualification=qualification)


def prepare(directory, *, receipt=None, deadline=None):
    """Publish a new setup only after verifying both the room and the staged actor."""
    if (receipt is None) != (deadline is None):
        raise ValueError("Supply both the build receipt and the campaign deadline")
    if receipt is not None:
        receipt = Path(receipt).resolve(strict=True)
        if not receipt.is_file() or not math.isfinite(deadline) or deadline <= 0:
            raise ValueError("Expected a build receipt and an absolute Unix deadline")
    dest = Path(directory).expanduser().absolute()
    if dest.exists() or dest.is_symlink():
        raise FileExistsError("Choose a new private exercise directory")
    dest = dest.resolve()
    if harness.repo_root().resolve() in dest.parents:
        raise ValueError("Use a private exercise directory outside the checkout")
    dest.parent.mkdir(parents=True, exist_ok=True)
    relative = Path("interrupt/save/TestSetup00")
    with tempfile.TemporaryDirectory(prefix=".exercise-", dir=dest.parent) as temp:
        stage = Path(temp) / "prepared"
        stage.mkdir(mode=0o700)
        setup = _stage(stage / relative)
        _write(stage / "interrupt/setup.json", setup)
        pair = cases(dest / relative)
        _write(stage / "cases.json", pair)
        if receipt is not None:
            _write(stage / "campaign.json", dict(
                root=str(dest / "games"), run_id="exercise-" + uuid.uuid4().hex,
                slots=2, deadline=deadline, receipt=str(receipt), cases=pair))
        if os.name == "nt":
            # Windows rename already refuses an existing destination, even an empty directory.
            stage.rename(dest)
        else:
            dest.mkdir(mode=0o700)
            try:
                stage.replace(dest)
            except BaseException:
                dest.rmdir()
                raise
    return dest / ("campaign.json" if receipt is not None else "cases.json")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--receipt", type=Path, help="Path to the JSON receipt printed by factory_build.py")
    parser.add_argument("--deadline", type=float, help="Existing absolute campaign limit in Unix seconds")
    args = parser.parse_args()
    print(prepare(args.directory, receipt=args.receipt, deadline=args.deadline))


if __name__ == "__main__":
    main()
