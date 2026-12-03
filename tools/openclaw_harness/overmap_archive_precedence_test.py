#!/usr/bin/env python3
"""Compressed overmap reads follow the game's authoritative archive."""
import json
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import startup_harness as harness
import bandit_live_world_audit as audit


class OvermapArchivePrecedenceTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.world = Path(self.tmp.name)
        (self.world / 'worldoptions.json').write_text('[]')
        shutil.copyfile(Path(__file__).resolve().parents[2] / 'data/raw/compression/overmaps.dict',
                        self.world / 'overmaps.dict')
        (self.world / 'overmaps').mkdir()
        self.plain = self.world / 'o.0.0'
        self.archive = self.world / 'overmaps/o.0.0.zzip'
        self.plain.write_text('# version 39\n' + json.dumps({'npcs': [{'id': 30, 'location': [3, 4, 0]}]}))
        harness.run_zzip(self.plain)
        self.assertTrue(self.archive.is_file())
        self.plain.write_text('# version 39\n' + json.dumps({'npcs': [{'id': 30, 'location': [1, 2, 0]}]}))
        self.stale = self.plain.read_bytes()

    def tearDown(self):
        self.tmp.cleanup()

    def read(self):
        plain, version, data = harness.extract_overmap_payload(self.archive)
        try:
            return data['npcs'][0]['location']
        finally:
            harness.cleanup_extracted_overmap(plain, keep=False)

    def test_archive_wins_and_write_preserves_plain_sibling(self):
        original = self.archive.read_bytes()
        self.assertEqual(self.read(), [3, 4, 0])
        text = audit.load_text_from_overmap_file(Path(__file__).resolve().parents[2], self.archive)
        self.assertEqual(json.loads(text.split('\n', 1)[1])['npcs'][0]['location'], [3, 4, 0])
        plain, _, data = harness.extract_overmap_payload(self.plain)
        self.assertEqual(data['npcs'][0]['location'], [3, 4, 0])
        harness.cleanup_extracted_overmap(plain, keep=False)
        self.assertEqual(self.archive.read_bytes(), original)
        self.assertEqual(self.plain.read_bytes(), self.stale)
        plain, version, data = harness.extract_overmap_payload(self.archive)
        data['npcs'][0]['location'] = [5, 6, 0]
        harness.write_overmap_payload(plain, version, data)
        harness.cleanup_extracted_overmap(plain, keep=False)
        self.assertEqual(self.read(), [5, 6, 0])
        self.assertEqual(self.plain.read_bytes(), self.stale)

    def test_missing_and_corrupt_archive_never_fall_back(self):
        nested_plain = self.archive.with_suffix('')
        nested_plain.write_bytes(self.stale)
        for content in (None, b'not an archive'):
            if content is None:
                self.archive.unlink()
            else:
                self.archive.write_bytes(content)
            with self.assertRaises((SystemExit, ValueError, OSError)):
                harness.extract_overmap_payload(self.archive)
            with self.assertRaises((SystemExit, ValueError, OSError)):
                harness.extract_overmap_payload(self.plain)
            with self.assertRaises((SystemExit, ValueError, OSError)):
                audit.load_text_from_overmap_file(Path(__file__).resolve().parents[2], nested_plain)
            self.assertEqual(self.plain.read_bytes(), self.stale)
            if content is not None:
                self.assertEqual(self.archive.read_bytes(), content)

    def test_uncompressed_read_write_and_cleanup(self):
        uncompressed = self.world / 'uncompressed'
        uncompressed.mkdir()
        (uncompressed / 'worldoptions.json').write_text('[]')
        source = uncompressed / 'o.0.0'
        source.write_bytes(self.stale)
        plain, version, data = harness.extract_overmap_payload(source)
        self.assertFalse(data['_created_plain'])
        harness.cleanup_extracted_overmap(plain, keep=False)
        self.assertEqual(source.read_bytes(), self.stale)
        data['npcs'][0]['location'] = [7, 8, 0]
        harness.write_overmap_payload(plain, version, data)
        self.assertTrue(source.exists())
        self.assertEqual(self.read(), [3, 4, 0])
        self.assertEqual(json.loads(source.read_text().split('\n', 1)[1])['npcs'][0]['location'], [7, 8, 0])

    def test_nested_dimension_and_failed_write_cleanup(self):
        dimension = self.world / 'dimension'
        (dimension / 'overmaps').mkdir(parents=True)
        nested = dimension / 'overmaps/o.0.0.zzip'
        shutil.copyfile(self.archive, nested)
        plain, version, data = harness.extract_overmap_payload(nested)
        self.assertEqual(data['npcs'][0]['location'], [3, 4, 0])
        before = nested.read_bytes()
        with mock.patch.object(harness, 'run_zzip', side_effect=SystemExit('failed write')):
            with self.assertRaises(SystemExit):
                harness.write_overmap_payload(plain, version, data)
        self.assertFalse(plain.exists())
        self.assertEqual(nested.read_bytes(), before)


if __name__ == '__main__':
    unittest.main()
