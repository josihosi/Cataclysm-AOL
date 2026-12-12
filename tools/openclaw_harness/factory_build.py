"""Build the Mac terminal game and its tests from one private CMake tree."""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import time

import startup_harness as harness


def data_digest(root):
    digest = hashlib.sha256()
    for path in sorted((root / "data").rglob("*")):
        if path.is_file() and path.relative_to(root / "data").parts[0] != "cache":
            digest.update(path.relative_to(root).as_posix().encode() + b"\0")
            digest.update(bytes.fromhex(file_hash(path)))
    return digest.hexdigest()


def file_hash(path):
    digest, error = harness.sha256_file(path)
    if error:
        raise ValueError(error)
    return digest


def verify_config(build, source):
    entries = {}
    for line in (build / "CMakeCache.txt").read_text().splitlines():
        if line.startswith(("/", "#")) or "=" not in line:
            continue
        name, value = line.split("=", 1)
        entries[name.split(":")[0]] = value
    expected = {"CMAKE_HOME_DIRECTORY": str(source), "CURSES": "ON", "TILES": "OFF",
                "SOUND": "OFF", "TESTS": "ON"}
    for key, value in expected.items():
        if entries.get(key) != value:
            raise ValueError(f"{key} must be {value} for this private build")
    return expected


def build_product(build, deadline, jobs=4, *, expected_test=None):
    """Publish a receipt only after a real build with stable source inputs."""
    def remaining():
        seconds = deadline - time.time()
        if seconds <= 0:
            raise TimeoutError("Build deadline expired")
        return seconds

    remaining()
    root = harness.repo_root().resolve()
    build = build.resolve()
    settings = verify_config(build, root)
    head = harness.current_head_short()
    before = harness.product_source_binding()
    if not head or not before.get("ok"):
        raise ValueError("Missing source identity")
    # GetGitRevisionDescription can return HEAD-HASH-NOTFOUND in a linked worktree.
    header = root / "src/version.h"
    text = f'// NOLINT(cata-header-guard)\n#define VERSION "{head}"\n'
    remaining()
    if not header.exists() or header.read_text() != text:
        header.write_text(text)
    cmd = ["cmake", "--build", str(build), "-j", str(jobs), "--target", "cataclysm"]
    if not expected_test:
        cmd.append("cata_test")
    subprocess.run(cmd, check=True, stdout=sys.stderr, timeout=remaining(), cwd=root)
    game, tests = build / "src/cataclysm", build / "tests/cata_test"
    binary = file_hash(game)
    test_hash = file_hash(tests)
    if expected_test and expected_test != test_hash:
        raise ValueError("Candidate native test binary changed before replay")
    if harness.current_head_short() != head or harness.product_source_binding() != before:
        raise ValueError("Source changed during build")
    version = subprocess.check_output([str(game), "--version"], text=True, timeout=min(15, remaining()), cwd=root)
    if head not in version:
        raise ValueError(f"Unexpected game revision {version!r}")
    # SOUND=0 is the equivalent switch in the existing terminal readiness API.
    result = dict(schema=harness.PRODUCT_BUILD_RECEIPT_SCHEMA, executable_path=str(game),
                  captured_head=head, executable_sha256=binary, product_source_sha256=before["sha256"],
                  native_test_sha256=test_hash, data_sha256=data_digest(root), command=cmd,
                  build_configuration=dict(renderer="curses", cmake=settings, make_variables=["SOUND=0"]))
    remaining()
    raw = (json.dumps(result, indent=2, sort_keys=True) + "\n").encode()
    target = harness.product_build_receipt_archive_path(
        game, binary, before["sha256"], hashlib.sha256(raw).hexdigest())
    target.parent.mkdir(parents=True, exist_ok=True)
    try:
        with target.open("xb") as f:
            f.write(raw)
    except FileExistsError:
        if target.read_bytes() != raw:
            raise ValueError("Existing game receipt has changed")
    return target


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--jobs", default=4, type=int)
    parser.add_argument("--timeout", default=2400, type=int)
    args = parser.parse_args()
    print(build_product(args.build, time.time()+args.timeout, args.jobs))
