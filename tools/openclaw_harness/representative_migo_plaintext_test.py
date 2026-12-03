#!/usr/bin/env python3
"""Representative Mi-go geometry reads uncompressed native overmaps."""
import json
import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import startup_harness as harness


class RepresentativeMigoPlaintextTest(unittest.TestCase):
    site = "mi-go-tower:(20,20,0)"

    @unittest.skipIf(os.name == 'nt', 'symlink creation is not reliably available on Windows')
    def test_staged_audit_rejects_source_overmap_alias(self):
        with tempfile.TemporaryDirectory() as temporary:
            world = Path(temporary) / 'World'
            world.mkdir()
            (world / 'worldoptions.json').write_text('[]')
            (world / 'player.sav').write_text('{}')
            (world / 'dimension_data.gsav').write_text('{}')
            other = Path(temporary) / 'other'
            other.write_text('{}')
            (world / 'o.0.0').symlink_to(other)
            with self.assertRaisesRegex(SystemExit, 'aliases'):
                harness._audit_staged_representative_source_geometry(world, {'player_save': 'player.sav'})

    def test_uncompressed_staged_audit_reads_plain_overmap_and_preserves_source(self):
        with tempfile.TemporaryDirectory(prefix="representative-migo-plain-") as temporary:
            world = Path(temporary) / "World"
            world.mkdir()
            (world / "worldoptions.json").write_text("[]")
            player = world / "player.sav"
            player.write_text("{}")
            placements = [{"special": "Mi-Go Scout Tower", "placements": [{
                "points": [{"p": [20, 20, z]} for z in range(4)]}]}]
            layers = []
            tiles = {(20, 20, z): f"mi-go_scout_tower_{z + 1}_north" for z in range(4)}
            for z in range(-10, 4):
                flat = ["field" if z == 0 else "open_air" if z > 0 else "empty_rock"] * (180 * 180)
                for (x, y, tz), terrain in tiles.items():
                    if tz == z:
                        flat[y * 180 + x] = terrain
                layers.append(harness.encode_overmap_layer(flat))
            payload = {"layers": layers, "overmap_special_placements": placements}
            overmap = world / "o.0.0"
            overmap.write_text("# version 37\n" + json.dumps(payload))
            dimension = {"overmapbuffer": {
                "bandit_live_world": {"sites": [{"site_id": "human-home",
                                                   "footprint": [[4, 35, 0]]}]},
                "migo_populations": {"sites": [{
                    "id": self.site, "anchor": [20, 20, 0], "tower": True,
                    "new_content": True, "seed_committed": True,
                    "occupancy_verified": True, "source_destroyed": False,
                    "source": None, "source_furniture": "",
                    "members": [],
                }]},
            }}
            dimension_path = world / "dimension_data.gsav"
            dimension_path.write_text("# version 37\n" + json.dumps(dimension))
            guard = {"kind": "representative_human_source_geometry", "player_save": player.name,
                     "source_area_omt": [[20, 35, 0]], "expected_source_terrain_id": "field",
                     "expected_home_site_ids": ["human-home"], "minimum_distance_omt": 15,
                     "expected_migo_site_ids": [self.site]}
            original = {p.name: p.read_bytes() for p in (overmap, dimension_path, player)}
            with mock.patch("startup_harness.load_player_abs_omt",
                            return_value=((20, 35, 0), [492, 852, 0])):
                result = harness._audit_staged_representative_source_geometry(world, guard)
            self.assertEqual(len(result["migo_sites"]), 1)
            self.assertEqual(result["migo_sites"][0]["site_id"], self.site)
            self.assertEqual({p.name: p.read_bytes() for p in (overmap, dimension_path, player)}, original)


if __name__ == "__main__":
    unittest.main()
