#!/usr/bin/env python3
"""The opposite-phase lamp fixture must install from its indexed derived save."""
import hashlib
import json
import os
import subprocess
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import startup_harness as h

ROOT = Path(__file__).resolve().parent / "fixtures/saves/live-debug"
PARENT = ROOT / "r050_rural_roof_bandit_only_v1/save/TestSetup00"
DERIVED = ROOT / "r_caol_opposite_phase_lamps_001/save/TestSetup00"
PACK = Path("maps/4.4.0.zzip")
PARENT_PACK_SHA256 = "779962e09150751a50f26cc2aede11aa6fb60095ab03db3d01dec4bf8c5a476a"


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


class LampFixtureTest(unittest.TestCase):
    def test_derived_save_preserves_parent_except_indexed_pack(self):
        parent_files = {p.relative_to(PARENT) for p in PARENT.rglob("*") if p.is_file()}
        derived_files = {p.relative_to(DERIVED) for p in DERIVED.rglob("*") if p.is_file()}
        self.assertEqual(parent_files, derived_files)
        self.assertEqual(digest(PARENT / PACK), PARENT_PACK_SHA256)
        for path in sorted(parent_files - {PACK}):
            with self.subTest(path=path):
                self.assertEqual(digest(PARENT / path), digest(DERIVED / path))
        self.assertNotEqual(digest(PARENT / PACK), digest(DERIVED / PACK))

    def test_packaged_save_contains_declared_complete_tree(self):
        fixture = DERIVED.parent.parent
        repo = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory(prefix="lamp-index-") as temp:
            env = {**os.environ, "GIT_INDEX_FILE": str(Path(temp) / "index")}
            def git(*args):
                return subprocess.run(["git", *args], cwd=repo, env=env, check=True,
                                      stdout=subprocess.PIPE).stdout
            git("read-tree", "--empty")
            git("add", "-f", "--", str(fixture.relative_to(repo)))
            world = DERIVED.relative_to(repo)
            digest_tree = hashlib.sha256()
            files = 0
            rows = [row for row in git("ls-files", "--stage", "-z", "--", str(world)).split(b"\0") if row]
            for row in sorted(rows, key=lambda row: row.split(b"\t", 1)[1]):
                meta, path = row.split(b"\t", 1)
                _, oid, _ = meta.split()
                name = Path(os.fsdecode(path)).relative_to(world).as_posix().encode()
                data = git("cat-file", "blob", oid.decode())
                digest_tree.update(len(name).to_bytes(8, "big"))
                digest_tree.update(name)
                digest_tree.update(data)
                files += 1
            manifest = json.loads((fixture / "manifest.json").read_text())
            self.assertEqual(files, manifest["saved_file_count"])
            self.assertEqual(digest_tree.hexdigest(), manifest["saved_sha256_tree"])

    def test_footerless_parent_rewrite_is_still_refused(self):
        with tempfile.TemporaryDirectory(prefix="lamp-refusal-") as temp:
            world = Path(temp)
            (world / "maps").mkdir()
            for name in ("worldoptions.json", "maps.dict"):
                shutil.copyfile(PARENT / name, world / name)
            archive = world / PACK
            shutil.copyfile(PARENT / PACK, archive)
            h.run_zzip(archive)
            extracted = world / "maps/4.4.0/131.141.0.map"
            self.assertTrue(extracted.is_file())
            with self.assertRaisesRegex(SystemExit, "incomplete or unindexed"):
                h.run_zzip(extracted)
            self.assertEqual(digest(archive), PARENT_PACK_SHA256)

    def test_actual_lamp_install_preserves_archive_and_places_both(self):
        with tempfile.TemporaryDirectory(prefix="lamp-install-") as temp, \
                mock.patch.object(h, "save_dir_for_profile", return_value=Path(temp) / "save"):
            result = h.install_fixture("test", "r_caol_opposite_phase_lamps_001", False,
                                       fixture_profile="live-debug")
            self.assertEqual(result["installed_worlds"], ["TestSetup00"])
            world = Path(temp) / "save/TestSetup00"
            report = h.audit_map_tiles_near_player(world, player_save="#VGVzdDAw.sav.zzip",
                                                  offsets=[(-7, -60, 0), (59, -23, 0)])
            for row in report["tiles"]:
                self.assertTrue(any(item["typeid"] == "smart_lamp_on" and item["active"]
                                    for item in row["item_states"]))
            self.assertEqual(len(report["tiles"]), 2)
            self.assertFalse((world / "maps/4.4.0").exists())
        self.assertEqual(digest(PARENT / PACK), PARENT_PACK_SHA256)


if __name__ == "__main__":
    unittest.main()
