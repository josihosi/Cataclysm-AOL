#!/usr/bin/env python3
"""Compressed overmap reads follow the game's authoritative archive."""
import json
import gc
import os
import subprocess
import struct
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

    def test_archive_mode_and_alternate_helper_root(self):
        if os.name != 'nt':
            os.chmod(self.archive, 0o640)
        plain, version, data = harness.extract_overmap_payload(self.archive)
        harness.write_overmap_payload(plain, version, data)
        if os.name != 'nt':
            self.assertEqual(self.archive.stat().st_mode & 0o777, 0o640)
        alternate = self.world / 'alternate-repo'
        alternate.mkdir()
        helper = 'zzip.exe' if os.name == 'nt' else 'zzip'
        shutil.copyfile(Path(__file__).resolve().parents[2] / helper, alternate / helper)
        if os.name != 'nt':
            os.chmod(alternate / helper, 0o755)
        with mock.patch.object(audit, 'zzip_binary', wraps=audit.zzip_binary) as selected:
            audit.load_text_from_overmap_file(alternate, self.archive)
        selected.assert_called_once_with(alternate)
        # Older helpers silently return success for unknown arguments; do not
        # let one bypass the member whitelist.
        for output in ('', 'CAOL_SAFE_OVERMAP_V1\n', 'CAOL_SAFE_OVERMAP_V2\n'):
            with mock.patch.object(harness.subprocess, 'run', return_value=subprocess.CompletedProcess([], 0, output, '')):
                with self.assertRaises(SystemExit):
                    audit.load_text_from_overmap_file(alternate, self.archive)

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
        requested_archive = uncompressed / 'overmaps/o.0.0.zzip'
        plain, _, data = harness.extract_overmap_payload(requested_archive)
        self.assertEqual(data['npcs'][0]['location'], [7, 8, 0])
        harness.cleanup_extracted_overmap(plain, keep=False)
        (uncompressed / 'overmaps').mkdir()
        (uncompressed / 'overmaps/o.0.0').write_bytes(self.stale)
        for requested in (uncompressed / 'overmaps/o.0.0', uncompressed / 'o.0.0.zzip'):
            plain, _, data = harness.extract_overmap_payload(requested)
            self.assertEqual(plain, source)
            self.assertEqual(data['npcs'][0]['location'], [7, 8, 0])
            harness.cleanup_extracted_overmap(plain, keep=False)

    def test_world_named_overmaps_accepts_player_archive(self):
        world = self.world / 'other' / 'overmaps'
        world.mkdir(parents=True)
        (world / 'worldoptions.json').write_text('[]')
        player = world / 'player.sav'
        player.write_text('{"player":{}}')
        harness.run_zzip(player)
        player.unlink()
        harness.run_zzip(world / 'player.sav.zzip')
        self.assertEqual(player.read_text(), '{"player":{}}')

    @unittest.skipIf(os.name == 'nt', 'symlink creation is not reliably available on Windows')
    def test_dictionary_alias_is_rejected(self):
        dictionary = self.world / 'overmaps.dict'
        other = self.world / 'other.dict'
        dictionary.rename(other)
        dictionary.symlink_to(other)
        with self.assertRaisesRegex(SystemExit, 'regular, unaliased'):
            harness.extract_overmap_payload(self.archive)

    def test_headerless_and_scratch_lifetime(self):
        self.plain.write_text(json.dumps({'npcs': [{'id': 30, 'location': [9, 8, 0]}]}))
        harness.run_zzip(self.plain)
        plain, version, data = harness.extract_overmap_payload(self.archive)
        self.assertEqual(version, '')
        self.assertEqual(data['npcs'][0]['location'], [9, 8, 0])
        scratch = plain.parent
        del plain
        gc.collect()
        self.assertFalse(scratch.exists())

    def test_archive_rejects_unexpected_member_before_extraction(self):
        contents = self.archive.read_bytes()
        self.assertGreaterEqual(contents.count(b'o.0.0'), 1)
        self.archive.write_bytes(contents.replace(b'o.0.0', b'../ab', 1))
        before = self.archive.read_bytes()
        with self.assertRaises(SystemExit):
            harness.extract_overmap_payload(self.archive)
        self.assertEqual(self.archive.read_bytes(), before)
        self.assertEqual(self.plain.read_bytes(), self.stale)

    def test_helper_rejects_non_overmap_archive_name(self):
        invalid = self.world / 'overmaps/worldoptions.json.zzip'
        shutil.copyfile(self.archive, invalid)
        before = (self.world / 'worldoptions.json').read_bytes()
        with self.assertRaises(SystemExit):
            harness.run_zzip(invalid)
        self.assertEqual((self.world / 'worldoptions.json').read_bytes(), before)

    def test_safe_helper_rejects_misleading_world_root(self):
        (self.world / 'overmaps/worldoptions.json').write_text('[]')
        shutil.copyfile(self.world / 'overmaps.dict', self.world / 'overmaps/overmaps.dict')
        with self.assertRaises(SystemExit):
            harness.run_zzip(self.archive)
        self.assertEqual(self.plain.read_bytes(), self.stale)

    def test_safe_helper_rejects_parent_traversal(self):
        self.plain.unlink()
        helper = Path(__file__).resolve().parents[2] / ('zzip.exe' if os.name == 'nt' else 'zzip')
        path = str(self.world / 'overmaps') + '/../overmaps/o.0.0.zzip'
        result = subprocess.run([str(helper), '--safe-overmap-v3', path], capture_output=True, text=True,
                                env=audit.zzip_environment(helper.parent))
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('Parent traversal', result.stderr)
        self.assertFalse(self.plain.exists())

    def test_reader_ignores_metadata_in_overmap_storage(self):
        (self.world / 'overmaps/worldoptions.json').write_text('[]')
        self.assertEqual(self.read(), [3, 4, 0])
        self.assertEqual(self.plain.read_bytes(), self.stale)

    @unittest.skipIf(os.name == 'nt', 'symlink creation is not reliably available on Windows')
    def test_nested_dimension_alias_is_rejected(self):
        other = self.world / 'other'
        (other / 'overmaps').mkdir(parents=True)
        shutil.copyfile(self.archive, other / 'overmaps/o.0.0.zzip')
        alias = self.world / 'dimension'
        alias.symlink_to(other, target_is_directory=True)
        before = (other / 'overmaps/o.0.0.zzip').read_bytes()
        with self.assertRaises(SystemExit):
            harness.extract_overmap_payload(alias / 'overmaps/o.0.0.zzip')
        self.assertEqual((other / 'overmaps/o.0.0.zzip').read_bytes(), before)

    def test_helper_refuses_truncated_header_and_late_scan_error_without_output(self):
        valid = self.archive.read_bytes()
        self.plain.unlink()
        footer_size = struct.unpack_from('<Q', valid, 8)[0]
        late_error = valid[:-footer_size] + struct.pack('<II', 0x184D2A50, 5) + b'o.0.0' + valid[-footer_size:]
        for content in (valid[:8], late_error):
            self.archive.write_bytes(content)
            with self.assertRaises(SystemExit):
                harness.run_zzip(self.archive)
            self.assertFalse(self.plain.exists())

    def test_writer_refuses_late_scan_error_without_replacing_archive(self):
        valid = self.archive.read_bytes()
        footer_size = struct.unpack_from('<Q', valid, 8)[0]
        corrupt = valid[:-footer_size] + struct.pack('<II', 0x184D2A50, 5) + b'o.0.0' + valid[-footer_size:]
        self.archive.write_bytes(corrupt)
        with self.assertRaises(SystemExit):
            harness.run_zzip(self.plain)
        self.assertEqual(self.archive.read_bytes(), corrupt)

    @unittest.skipIf(os.name == 'nt', 'symlink creation is not reliably available on Windows')
    def test_safe_helper_rejects_output_symlink_and_plain_alias(self):
        outside = self.world / 'outside'
        outside.write_bytes(b'protected')
        self.plain.unlink()
        self.plain.symlink_to(outside)
        with self.assertRaises(SystemExit):
            harness.run_zzip(self.archive)
        self.assertEqual(outside.read_bytes(), b'protected')
        uncompressed = self.world / 'plain-world'
        uncompressed.mkdir()
        (uncompressed / 'worldoptions.json').write_text('[]')
        (uncompressed / 'o.0.0').symlink_to(outside)
        with self.assertRaises(SystemExit):
            harness.extract_overmap_payload(uncompressed / 'overmaps/o.0.0.zzip')
        self.assertEqual(outside.read_bytes(), b'protected')

    @unittest.skipIf(os.name == 'nt', 'RLIMIT_FSIZE is a POSIX control')
    def test_helper_reports_write_failure_without_publishing(self):
        import resource
        import signal
        plain, _, _ = harness.extract_overmap_payload(self.archive)
        before = self.archive.read_bytes()
        helper = Path(__file__).resolve().parents[2] / 'zzip'

        def limit_output():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (1, 1))

        try:
            result = subprocess.run([str(helper), str(plain)], capture_output=True, preexec_fn=limit_output)
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(self.archive.read_bytes(), before)
        finally:
            harness.cleanup_extracted_overmap(plain, keep=False)

    def test_compressed_adoption_requires_overmap_dictionary(self):
        (self.world / 'overmaps.dict').unlink()
        (self.world / 'maps.dict').write_bytes(b'compressed world')
        with self.assertRaisesRegex(SystemExit, 'missing overmaps.dict'):
            harness._audit_staged_representative_source_geometry(
                self.world, {'player_save': 'player.sav.zzip'}, preserve_existing_plaintext=True)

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

    def test_alias_and_audit_source_enumeration(self):
        (self.world / 'overmaps/o.1.1').write_bytes(self.stale)
        self.assertEqual(audit.iter_overmap_sources(self.world), [self.archive])
        uncompressed = self.world / 'plain-world'
        uncompressed.mkdir()
        (uncompressed / 'worldoptions.json').write_text('[]')
        (uncompressed / 'o.2.3').write_bytes(self.stale)
        self.assertEqual(audit.iter_overmap_sources(uncompressed), [uncompressed / 'o.2.3'])
        placement = {'overmap_special_placements': [{'special': 'bandit_camp', 'placements':
                     [{'points': [{'p': [1, 2, 0]}]}]}]}
        (uncompressed / 'o.2.3').write_text('# version 39\n' + json.dumps(placement, separators=(',', ':')))
        found = audit.load_special_placements(Path(__file__).resolve().parents[2], uncompressed, {'bandit_camp'})
        self.assertEqual([(item.overmap_file, item.points) for item in found], [('o.2.3', [(1, 2, 0)])])
        if os.name != 'nt':
            alias = self.world / 'overmaps/o.2.2.zzip'
            alias.symlink_to(self.archive)
            with self.assertRaises(SystemExit):
                harness.extract_overmap_payload(alias)


if __name__ == '__main__':
    unittest.main()
