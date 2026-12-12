"""Bind a new DE67 Lite campaign to the prepared scout world and isolated CAOL build."""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import time

from factory_build import verify_config
from factory_game import save
from factory_scout import ROOT, WORLD

FILES = ("src/do_turn.cpp", "src/do_turn.h", "src/bandit_live_world.cpp",
         "src/bandit_live_world.h", "src/bandit_live_world_probe.h",
         "tests/bandit_live_world_test.cpp", "tests/data/r067_light_watch_boundary_8703.json")

# These describe the requested behavior and the retained starting conditions.
# Diagnosis, historical patches and fixture implementations stay outside the projection.
GOAL = """Check whether the same two outbound scouts can physically reach their assigned lookout.
The stationary observation is primary. A separate walk with map shifts is a comparison.
Do not move the observer to make a stalled group advance. Keep normal terrain, safety,
cohesion, route and ownership constraints. Do not credit a route or flag alone.
Only repair a reproduced defect within this objective. Preserve other gameplay behavior.
"""
SETUP = """Use the retained scene r055_scene and tests/data/r067_light_watch_boundary_8703.json.
Use ordinary live-world functions and measured actions. The native runner starts fresh processes.
The controlled start excludes unrelated NPCs 2 and 3. Both are assigned to the player camp. Neither belongs to the party or either hostile camp.
Player MS (3157,3449,0), map origin SM (258,282,0). IDs 4,5 at (3227,3421,0) and (3227,3423,0).
Local outbound intermediate schema-6 handoff assembled at waypoint 0. Departure observed.
Site anchor OMT (129,149,0). Scout outing schema 10, contact minutes -1, no return eligibility.
The lookout OMT is (134,141,0). The preceding and following route entry is (133,142,0).
Reprice the travel duration for the translated route if needed. Preserve the rest of the route and translate stored handoff member positions with the route.
Use the scene's existing target footprint if valid. Test a nearby ordinary working control too.
The expected arrival means two distinct actual party members at the assigned lookout with the job
observing there. Include the measured boolean arrived in each after frame in LITE_SAMPLE.
Keep setup and samples in the assigned test translation unit. No test-only branches in gameplay.
Do not use files outside this projection or reference other revisions or earlier campaigns.
"""


def prepare(job, lite, build, world, seconds, budget=None):
    if not (ROOT / ".git").is_file() or job.is_relative_to(ROOT):
        raise ValueError("Use an isolated linked worktree and a separate campaign directory")
    if not (world / "worldoptions.json").exists() or world.name != WORLD:
        raise ValueError("Use the disposable world returned by factory_scout.py prepare")
    result = json.loads((world.parent / "result.json").read_text())
    if (result.get("outcome") != "pass" or len(result.get("setup_interventions", [])) != 2
            or Path(result["world"]).resolve() != world):
        raise ValueError("This campaign needs the verified, debug-assisted starting fixture")
    verify_config(build, ROOT)
    revision = subprocess.check_output(["git", "-C", str(ROOT), "rev-parse", "HEAD"], text=True).strip()
    if seconds <= 0:
        raise ValueError("A positive campaign budget is required")
    job.mkdir(parents=True, mode=0o700)
    for name in FILES:
        path = job / "input" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / name, path)
    harness = Path(__file__).resolve().parent
    adapter = job / "play.json"
    save(adapter, dict(build=str(build), root=str(job / "games"), slots=2))
    case = dict(world=str(world), scouts=True, discovery=True, turns=600, max_actions=120,
                preset="observer", policy="ignore")
    cases = [dict(case, id="stationary", mode="stationary",
                  question="Observe whether both scouts reach their assigned lookout while you stay here."),
             dict(case, id="walking", mode="scout_walk", walk=["west","west","east","east"],
                  question="Walk two steps west and back, then wait to see whether both scouts reach the lookout.")]
    deps = [harness / name for name in ("factory_scout.py", "factory_build.py", "factory_session.py",
                                        "factory_objectives.py", "factory_game.py", "world_scratch.py",
                                        "factory_player.py")]
    world_inputs = sorted(p for p in world.rglob("*") if p.is_file())
    if not world_inputs or any(p.is_symlink() for p in world.rglob("*")):
        raise ValueError("Empty or linked world")
    database = build / "compile_commands.json"
    if not database.exists():
        # Existing CMake trees may predate CMAKE_EXPORT_COMPILE_COMMANDS.
        units = json.loads(subprocess.check_output(["ninja", "-C", str(build), "-t", "compdb", "-x"]))
        units = [row for row in units if row["file"].endswith(("/do_turn.cpp", "/bandit_live_world.cpp"))]
        if len(units) != 2:
            raise ValueError("No matching compile commands")
        save(database, units)
    limits = (json.loads((budget / "budget.json").read_text()) if budget else
              dict(deadline=time.time()+seconds, retries=2))
    config = dict(revision=revision, cases=cases, deadline=limits["deadline"], retries=limits["retries"],
                  campaign=str(budget or job / "budget"), seed=67, author_repairs=3, repairs=2, rollback=True,
                  game=[sys.executable, "-B", str(harness / "factory_play.py"), "lite", str(adapter)],
                  dependencies=list(map(str, [*deps, database, *world_inputs])),
                  production=["src/do_turn.cpp", "src/bandit_live_world.cpp"],
                  tests=["tests/bandit_live_world_test.cpp"], surrounding=["[light_watch_boundary_067]"],
                  clang_database=str(database))
    save(job / "factory.json", config)
    (job / "WEC.md").write_text(GOAL)
    (job / "FS.md").write_text(SETUP)
    subprocess.run([sys.executable, "-B", str(lite / "native_factory.py"), "bind", str(job),
                    str(ROOT), str(build), "--isolated-worktree"], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("job", "lite", "build", "world"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--seconds", type=int, default=7200)
    parser.add_argument("--existing-budget", type=Path,
                        help="Reuse the original clock and retries after a change of revision")
    args = parser.parse_args()
    prepare(args.job.resolve(), args.lite.resolve(), args.build.resolve(), args.world.resolve(),
            args.seconds, args.existing_budget.resolve() if args.existing_budget else None)
    print(f"Bound {args.job} to {ROOT}")
