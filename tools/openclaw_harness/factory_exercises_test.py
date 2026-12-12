"""Verify the exercise recipe and saved scene without starting a game or model."""
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import factory_exercises as exercises
import factory_play
import startup_harness as harness


class FactoryExercisesTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)

    def test_explicit_interruption_and_open_room_objectives(self):
        pair = exercises.cases(self.root)
        factory_play.validate(pair, 2)
        visit, listen = pair
        self.assertEqual((visit["id"], visit["mode"], visit["visit_and_return"]),
                         ("open-floor", "explore", [3158, 3449, 0]))
        self.assertEqual((listen["mode"], listen["turns"], listen["policy"],
                          listen["interrupt_response"]), ("stationary", 60, "stop", "flee"))
        self.assertNotIn("dog", listen["question"])

    def test_no_overwrite_or_implicit_deadline(self):
        with self.assertRaises(FileExistsError):
            exercises.prepare(self.root)
        with self.assertRaises(ValueError):
            exercises.prepare(self.root / "new", receipt=self.root / "receipt.json")
        self.assertEqual(list(self.root.iterdir()), [])

    @unittest.skipUnless(os.access(harness.repo_root() / "zzip", os.X_OK), "Mac save helper required")
    def test_materializes_an_independent_verified_room(self):
        receipt = self.root / "receipt.json"
        receipt.write_text("{}")
        dest = self.root / "exercise"
        path = exercises.prepare(dest, receipt=receipt, deadline=1893456000)
        config = json.loads(path.read_text())
        self.assertEqual(config["deadline"], 1893456000)
        self.assertEqual(config["cases"], json.loads((dest / "cases.json").read_text()))
        factory_play.validate(config["cases"], config["slots"])
        setup = json.loads((dest / "interrupt/setup.json").read_text())
        world = Path(config["cases"][1]["world"])
        self.assertEqual(world, (dest / "interrupt/save/TestSetup00").resolve())
        self.assertEqual(harness.sha256_tree(world), (setup["world_sha256"], ""))
        self.assertEqual(harness.sha256_tree(Path(setup["source"])), (setup["source_sha256"], ""))
        self.assertNotEqual(setup["world_sha256"], setup["source_sha256"])
        self.assertEqual(setup["qualification"]["boundary_entry_path"], [[-6, 0, 0], [-5, 0, 0]])
        self.assertTrue(setup["setup_only"])
        self.assertFalse(Path(config["root"]).exists())


if __name__ == "__main__":
    unittest.main()
