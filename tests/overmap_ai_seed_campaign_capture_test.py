import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

import overmap_ai_seed_campaign as campaign


MARKERS = ('MIGO_CLOCK phase=loaded step=1 world=1 elapsed=1 delta=1\n'
           'MIGO_CLOCK phase=active_unloaded step=1 world=2 elapsed=2 delta=1\n'
           'MIGO_CLOCK phase=frozen step=1 world=3 elapsed=2 delta=0\n'
           'MIGO_CLOCK phase=loaded_again step=1 world=4 elapsed=3 delta=1\n'
           'MIGO_CYCLE earned=604800 birth_sequence=0 world=604800\n'
           'MIGO_RELOAD pending=604800 source=pod resident=1\n'
           'MIGO_CYCLE placed=1 roster=2 native_bodies=1 new_member=2\n')


class NativeFailureCapture(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.directory = Path(self.tmp.name) / 'campaign'
        self.binary = Path(self.tmp.name) / 'binary'
        self.binary.write_text('controlled child')
        patcher = mock.patch.object(campaign, 'data_digest', return_value='data')
        patcher.start()
        self.addCleanup(patcher.stop)
        campaign.initialize(self.directory, self.binary, [1], [2026123224], campaign.BROOD_RELOAD)

    def state(self):
        return json.loads((self.directory / 'campaign.json').read_text())

    def child(self, output, code):
        return mock.patch.object(campaign.subprocess, 'run',
                                 return_value=mock.Mock(returncode=code, stdout=output))

    def test_raw_invalid_utf8_crlf_and_class_error(self):
        output = b'12:00:00 ERROR NPC GAME : first\xff\r\nfixture.cpp:5: FAILED:\r\n' + MARKERS.encode()
        with self.child(output, 1):
            campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        ref = attempt['native_outputs'][0]
        self.assertEqual((self.directory / ref['path']).read_bytes(), output)
        self.assertEqual(ref['sha256'], hashlib.sha256(output).hexdigest())
        self.assertEqual(ref['bytes'], len(output))
        self.assertEqual(ref['first_reported_error']['kind'], 'debug_error')
        self.assertIn('ERROR NPC GAME :', ref['first_reported_error']['text'])
        self.assertEqual(attempt['result']['outcome'], 'native_failure')
        self.assertTrue(all(not event['reached'] for event in attempt['result']['events']))

    def test_real_child_binary_stream_is_preserved(self):
        output = b'fixture.cpp:5: FAILED:\r\n\xff\n' + MARKERS.encode()
        self.binary.write_text('#!/usr/bin/env python3\nimport os\nos.write(1, ' + repr(output) + ')\nraise SystemExit(7)\n')
        self.binary.chmod(0o755)
        state = self.state()
        state['binary_sha256'] = campaign.digest(self.binary)
        campaign.atomic_json(self.directory / 'campaign.json', state)
        campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        ref = attempt['native_outputs'][0]
        self.assertEqual(ref['exit'], 7)
        self.assertEqual((self.directory / ref['path']).read_bytes(), output)
        self.assertEqual(attempt['result']['outcome'], 'native_failure')

    def test_backtrace_detail_and_class_qualified_header(self):
        log = Path(self.tmp.name) / 'diagnostic.log'
        log.write_text('ERROR MAIN : error message will follow backtrace\n'
                       'frame\nERROR NPC : source.cpp:55 relevant detail\n')
        first = campaign.inspect_native_output(log)['first_reported_error']
        self.assertEqual(first['line'], 1)
        self.assertEqual(first['detail']['line'], 3)
        self.assertIn('source.cpp:55', first['detail']['text'])

    def test_milestone_fields_before_marker_do_not_count(self):
        log = Path(self.tmp.name) / 'markers.log'
        log.write_text('roster=2 native_bodies=1 MIGO_CYCLE placed=1\n'
                       'earned=604800 MIGO_CYCLE birth_sequence=0\n')
        observed = campaign.inspect_native_output(log)['observed_milestones']
        self.assertFalse(observed['birth_placement'])
        self.assertFalse(observed['earned_active_time'])

    def test_milestone_marker_split_across_scan_chunks(self):
        log = Path(self.tmp.name) / 'split-marker.log'
        log.write_bytes(b'x' * (65536 - 5) +
                        b'MIGO_CYCLE earned=604800 birth_sequence=0\n')
        self.assertTrue(campaign.inspect_native_output(log)['observed_milestones']['earned_active_time'])

    def test_legacy_recipe_hash_is_computed_without_changing_recipe(self):
        path = self.directory / 'campaign.json'
        state = self.state()
        attempt = state['attempts'][0]
        recipe = attempt['recipe']
        del attempt['recipe_sha256']
        campaign.atomic_json(path, state)
        with self.child(MARKERS.encode(), 1):
            campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertNotIn('recipe_sha256', attempt)
        self.assertEqual(attempt['recipe'], recipe)
        self.assertEqual(attempt['native_outputs'][0]['recipe_sha256'], campaign.recipe_digest(recipe))
        self.assertEqual(attempt['result']['outcome'], 'native_failure')

    def test_recover_published_log_once_before_retry(self):
        first = b'fixture.cpp:55: FAILED:\n' + MARKERS.encode()
        real_link = campaign.os.link
        def interrupted_link(source, destination):
            real_link(source, destination)
            raise RuntimeError('interrupted after link')
        with self.child(first, 1), mock.patch.object(campaign.os, 'link', side_effect=interrupted_link):
            with self.assertRaisesRegex(RuntimeError, 'interrupted after link'):
                campaign.run(self.directory, 1)
        self.assertTrue((self.directory / 'attempt-0-launch-1.native.log').exists())
        self.assertIn('pending_native_output', self.state()['attempts'][0])
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertEqual(attempt['result']['outcome'], 'pass')
        self.assertEqual(len(attempt['native_outputs']), 1)
        self.assertEqual(attempt['native_outputs'][0]['launch'], 1)
        self.assertTrue(attempt['native_outputs'][0]['capture_complete'])
        self.assertEqual((self.directory / attempt['native_outputs'][0]['path']).read_bytes(), first)
        self.assertNotIn('pending_native_output', attempt)
        with self.child(MARKERS.encode(), 0) as child:
            campaign.run(self.directory, 1)
        child.assert_not_called()
        self.assertEqual(len(self.state()['attempts'][0]['native_outputs']), 1)

    def test_recovery_removes_redundant_link_after_interruption(self):
        real_unlink = Path.unlink
        def interrupted_unlink(path, *args, **kwargs):
            if path.name.endswith('.native.log.tmp'):
                raise OSError('interrupted after link')
            return real_unlink(path, *args, **kwargs)
        with self.child(MARKERS.encode(), 1), mock.patch.object(Path, 'unlink', interrupted_unlink):
            with self.assertRaisesRegex(OSError, 'interrupted after link'):
                campaign.run(self.directory, 1)
        temp = self.directory / 'attempt-0-launch-1.native.log.tmp'
        self.assertTrue(temp.exists())
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        self.assertFalse(temp.exists())
        self.assertTrue(self.state()['attempts'][0]['native_outputs'][0]['capture_complete'])

    def test_interruption_before_publication_records_partial_without_credit(self):
        with self.child(MARKERS.encode(), 1), mock.patch.object(campaign.os, 'link',
                                                                side_effect=OSError('interrupted before link')):
            with self.assertRaisesRegex(OSError, 'interrupted before link'):
                campaign.run(self.directory, 1)
        self.assertIn('pending_native_output', self.state()['attempts'][0])
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        ref = attempt['native_outputs'][0]
        self.assertTrue(ref['capture_complete'])
        self.assertEqual((self.directory / ref['path']).read_bytes(), MARKERS.encode())
        self.assertEqual(attempt['result']['outcome'], 'pass')
        self.assertEqual(ref['launch'], 1)

    def test_recovery_rejects_modified_published_log(self):
        real_link = campaign.os.link
        def interrupted_link(source, destination):
            real_link(source, destination)
            raise RuntimeError('interrupt')
        with self.child(MARKERS.encode(), 1), mock.patch.object(campaign.os, 'link', side_effect=interrupted_link):
            with self.assertRaisesRegex(RuntimeError, 'interrupt'):
                campaign.run(self.directory, 1)
        (self.directory / 'attempt-0-launch-1.native.log').write_bytes(b'tampered')
        with self.child(MARKERS.encode(), 0) as child:
            with self.assertRaisesRegex(RuntimeError, 'differs from its recorded binding'):
                campaign.run(self.directory, 1)
        child.assert_not_called()
        self.assertIn('pending_native_output', self.state()['attempts'][0])

    def test_milestones_survive_incomplete_brood_parse(self):
        output = b'MIGO_CYCLE earned=604800 birth_sequence=0\nfixture.cpp:3: FAILED:\n'
        with self.child(output, 1):
            with self.assertRaisesRegex(RuntimeError, 'brood observation incomplete'):
                campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertEqual(attempt['status'], 'claimed')
        self.assertNotIn('result', attempt)
        self.assertEqual(attempt['native_outputs'][0]['observed_milestones'], {
            'earned_active_time': True, 'world_reload': False, 'birth_placement': False})

    def test_interrupted_child_spool_is_recovered_with_unknown_exit(self):
        output = b'ERROR NPC : interrupted child\nMIGO_CYCLE earned=604800 birth_sequence=0\n'
        def interrupted_child(*args, **kwargs):
            kwargs['stdout'].write(output)
            raise RuntimeError('runner interrupted while child active')
        with mock.patch.object(campaign.subprocess, 'run', side_effect=interrupted_child):
            with self.assertRaisesRegex(RuntimeError, 'runner interrupted'):
                campaign.run(self.directory, 1)
        self.assertIn('pending_native_output', self.state()['attempts'][0])
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        ref = attempt['native_outputs'][0]
        self.assertIsNone(ref['exit'])
        self.assertFalse(ref['capture_complete'])
        self.assertFalse(ref['executed_binary_verified'])
        self.assertTrue(ref['observed_milestones']['earned_active_time'])
        self.assertEqual((self.directory / ref['path']).read_bytes(), output)
        self.assertEqual(attempt['result']['outcome'], 'pass')

    def test_large_interrupted_spool_scans_without_read_bytes(self):
        output = (b'x' * (2 * 1024 * 1024 + 65520) +
                  b' ERROR NPC : late diagnostic MIGO_CYCLE earned=604800 birth_sequence=0\n')
        def interrupted_child(*args, **kwargs):
            kwargs['stdout'].write(output)
            raise RuntimeError('interrupted')
        with mock.patch.object(campaign.subprocess, 'run', side_effect=interrupted_child):
            with self.assertRaisesRegex(RuntimeError, 'interrupted'):
                campaign.run(self.directory, 1)
        self.binary.write_text('changed')
        real_read_bytes = Path.read_bytes
        def no_spool_read_bytes(path):
            if path.name.endswith('.native.log.tmp'):
                raise AssertionError('spool must be scanned incrementally')
            return real_read_bytes(path)
        with mock.patch.object(Path, 'read_bytes', no_spool_read_bytes):
            with self.assertRaisesRegex(RuntimeError, 'native executable changed'):
                campaign.run(self.directory, 1)
        ref = self.state()['attempts'][0]['native_outputs'][0]
        self.assertEqual(ref['sha256'], hashlib.sha256(output).hexdigest())
        self.assertTrue(ref['observed_milestones']['earned_active_time'])
        self.assertEqual(ref['first_reported_error']['line'], 1)
        self.assertTrue(ref['first_reported_error']['text_truncated'])
        self.assertIn('ERROR NPC :', ref['first_reported_error']['text'])

    def test_real_runner_interruption_waits_for_child_and_recovers_spool(self):
        ready = Path(self.tmp.name) / 'ready'
        release = Path(self.tmp.name) / 'release'
        self.binary.write_text(
            '#!/usr/bin/env python3\nimport os,time\nfrom pathlib import Path\n'
            + 'os.write(1, b"native-start\\xff\\n")\n'
            + f'Path({str(ready)!r}).touch()\n'
            + f'while not Path({str(release)!r}).exists(): time.sleep(0.02)\n'
            + 'os.write(1, b"native-end\\n")\n')
        self.binary.chmod(0o755)
        state = self.state()
        state['binary_sha256'] = campaign.digest(self.binary)
        campaign.atomic_json(self.directory / 'campaign.json', state)
        script = (
            'import importlib.util\nfrom pathlib import Path\n'
            + f's=importlib.util.spec_from_file_location("child_campaign", {campaign.__file__!r})\n'
            + 'c=importlib.util.module_from_spec(s);s.loader.exec_module(c)\n'
            + f'c.ROOT=Path({str(campaign.ROOT)!r});c.data_digest=lambda: "data"\n'
            + f'c.run(Path({str(self.directory)!r}),1)\n')
        runner = subprocess.Popen([sys.executable, '-c', script], stdout=subprocess.DEVNULL,
                                  stderr=subprocess.DEVNULL)
        try:
            deadline = time.monotonic() + 15
            while not ready.exists() and time.monotonic() < deadline:
                self.assertIsNone(runner.poll(), 'runner exited before child startup')
                time.sleep(0.02)
            self.assertTrue(ready.exists(), 'native child did not start')
            runner.kill()
            runner.wait(timeout=5)
            with self.assertRaisesRegex(RuntimeError, 'still owns the writer lock'):
                campaign.acquire(self.directory)
        finally:
            release.touch()
            if runner.poll() is None:
                runner.kill()
                runner.wait(timeout=5)
        deadline = time.monotonic() + 15
        while True:
            try:
                lock = campaign.acquire(self.directory)
            except RuntimeError:
                if time.monotonic() >= deadline:
                    self.fail('native child did not release its inherited lock')
                time.sleep(0.02)
            else:
                lock.close()
                break
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        ref = attempt['native_outputs'][0]
        self.assertIsNone(ref['exit'])
        self.assertFalse(ref['capture_complete'])
        self.assertEqual((self.directory / ref['path']).read_bytes(), b'native-start\xff\nnative-end\n')
        self.assertEqual(attempt['result']['outcome'], 'pass')

    def test_changed_binary_does_not_claim_verified_identity(self):
        def changing_child(*args, **kwargs):
            self.binary.write_text('replacement binary')
            return mock.Mock(returncode=1, stdout=MARKERS.encode())
        with mock.patch.object(campaign.subprocess, 'run', side_effect=changing_child):
            with self.assertRaisesRegex(RuntimeError, 'native executable changed during attempt'):
                campaign.run(self.directory, 1)
        ref = self.state()['attempts'][0]['native_outputs'][0]
        self.assertFalse(ref['executed_binary_verified'])
        self.assertNotEqual(ref['expected_binary_sha256'], ref['post_exit_binary_sha256'])
        self.assertTrue((self.directory / ref['path']).exists())

    def test_recovery_precedes_changed_binary_check(self):
        output = b'ERROR NPC : saved before retry\n'
        def interrupted_child(*args, **kwargs):
            kwargs['stdout'].write(output)
            raise RuntimeError('interrupted')
        with mock.patch.object(campaign.subprocess, 'run', side_effect=interrupted_child):
            with self.assertRaisesRegex(RuntimeError, 'interrupted'):
                campaign.run(self.directory, 1)
        self.binary.write_text('changed')
        with self.child(MARKERS.encode(), 0) as child:
            with self.assertRaisesRegex(RuntimeError, 'native executable changed'):
                campaign.run(self.directory, 1)
        child.assert_not_called()
        attempt = self.state()['attempts'][0]
        ref = attempt['native_outputs'][0]
        self.assertEqual((self.directory / ref['path']).read_bytes(), output)
        self.assertIsNone(ref['exit'])
        self.assertFalse(ref['executed_binary_verified'])
        self.assertNotIn('pending_native_output', attempt)

    def test_invalid_attempt_id_never_accesses_another_campaign(self):
        path = self.directory / 'campaign.json'
        state = self.state()
        state['attempts'][0]['id'] = '../../other'
        campaign.atomic_json(path, state)
        with self.assertRaisesRegex(RuntimeError, 'attempt ID must be a nonnegative integer'):
            campaign.run(self.directory, 0)
        self.assertEqual(self.state()['attempts'][0]['id'], '../../other')

    def test_replaced_spool_is_not_attributed_or_deleted(self):
        temporary = self.directory / 'attempt-0-launch-1.native.log.tmp'
        moved = self.directory / 'moved-original'
        def replacing_child(*args, **kwargs):
            kwargs['stdout'].write(b'original native bytes')
            kwargs['stdout'].flush()
            temporary.rename(moved)
            temporary.write_bytes(b'unrelated replacement')
            return mock.Mock(returncode=1, stdout=None)
        with mock.patch.object(campaign.subprocess, 'run', side_effect=replacing_child):
            with self.assertRaisesRegex(RuntimeError, 'spool changed after reservation'):
                campaign.run(self.directory, 1)
        self.assertEqual(moved.read_bytes(), b'original native bytes')
        self.assertEqual(temporary.read_bytes(), b'unrelated replacement')
        with self.child(MARKERS.encode(), 0) as child:
            with self.assertRaisesRegex(RuntimeError, 'reserved spool'):
                campaign.run(self.directory, 1)
        child.assert_not_called()
        self.assertEqual(temporary.read_bytes(), b'unrelated replacement')
        self.assertNotIn('native_outputs', self.state()['attempts'][0])

    def test_real_priority_child_exec_failure_is_launch_error(self):
        directory = Path(self.tmp.name) / 'custody'
        self.binary.chmod(0o644)
        campaign.initialize(directory, self.binary, [1], [1], campaign.CUSTODY)
        with self.assertRaises(PermissionError):
            campaign.run(directory, 1)
        attempt = json.loads((directory / 'campaign.json').read_text())['attempts'][0]
        self.assertEqual(attempt['status'], 'claimed')
        self.assertEqual(attempt['native_launch_errors'][0]['errno'], 13)
        self.assertNotIn('native_outputs', attempt)
        self.assertNotIn('result', attempt)

    def test_large_failure_is_parsed_without_reading_whole_log(self):
        output = b'x' * (2 * 1024 * 1024) + b'\n' + MARKERS.encode()
        real_read_bytes = Path.read_bytes
        def no_log_read_bytes(path):
            if path.name.endswith(('.native.log', '.native.log.tmp')):
                raise AssertionError('whole failure output must not be read')
            return real_read_bytes(path)
        with self.child(output, 1), mock.patch.object(Path, 'read_bytes', no_log_read_bytes):
            campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertEqual(attempt['result']['outcome'], 'native_failure')
        self.assertTrue(attempt['result']['observed_milestones']['birth_placement'])
        self.assertEqual(attempt['native_outputs'][0]['sha256'], hashlib.sha256(output).hexdigest())

    def test_signal_failure_does_not_read_whole_log(self):
        output = b'x' * (2 * 1024 * 1024)
        real_read_bytes = Path.read_bytes
        def no_log_read_bytes(path):
            if path.name.endswith(('.native.log', '.native.log.tmp')):
                raise AssertionError('signal output must not be read whole')
            return real_read_bytes(path)
        with self.child(output, -9), mock.patch.object(Path, 'read_bytes', no_log_read_bytes):
            with self.assertRaisesRegex(RuntimeError, 'terminated by signal'):
                campaign.run(self.directory, 1)
        self.assertEqual(self.state()['attempts'][0]['native_outputs'][0]['bytes'], len(output))

    def test_exit_survives_interruption_before_spool_sync(self):
        temporary = self.directory / 'attempt-0-launch-1.native.log.tmp'
        real_fsync = campaign.os.fsync
        def interrupted_spool_sync(fd):
            if temporary.exists() and os.fstat(fd).st_ino == temporary.stat().st_ino:
                raise OSError('interrupted spool sync')
            return real_fsync(fd)
        with self.child(MARKERS.encode(), 7), mock.patch.object(campaign.os, 'fsync', interrupted_spool_sync):
            with self.assertRaisesRegex(OSError, 'interrupted spool sync'):
                campaign.run(self.directory, 1)
        pending = self.state()['attempts'][0]['pending_native_output']
        self.assertEqual(pending['exit'], 7)
        self.assertNotIn('spool_synced', pending)
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        ref = self.state()['attempts'][0]['native_outputs'][0]
        self.assertEqual(ref['exit'], 7)
        self.assertFalse(ref['capture_complete'])
        self.assertIn('before syncing', ref['capture_error'])

    def test_known_exit_is_checkpointed_before_spool_inspection(self):
        with self.child(MARKERS.encode(), 7), mock.patch.object(
                campaign, 'describe_native_output', side_effect=RuntimeError('interrupt inspection')):
            with self.assertRaisesRegex(RuntimeError, 'interrupt inspection'):
                campaign.run(self.directory, 1)
        self.assertEqual(self.state()['attempts'][0]['pending_native_output']['exit'], 7)
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        ref = self.state()['attempts'][0]['native_outputs'][0]
        self.assertEqual(ref['exit'], 7)
        self.assertTrue(ref['capture_complete'])
        self.assertFalse(ref['executed_binary_verified'])

    def test_launch_error_cleanup_can_resume_after_interruption(self):
        real_unlink = Path.unlink
        def interrupted_unlink(path, *args, **kwargs):
            if path.name.endswith('.native.log.tmp'):
                raise OSError('interrupt cleanup')
            return real_unlink(path, *args, **kwargs)
        with mock.patch.object(campaign.subprocess, 'run', side_effect=OSError(13, 'permission denied')), \
             mock.patch.object(Path, 'unlink', interrupted_unlink):
            with self.assertRaisesRegex(OSError, 'interrupt cleanup'):
                campaign.run(self.directory, 1)
        pending = self.state()['attempts'][0]['pending_native_output']
        self.assertEqual(pending['launch_error']['errno'], 13)
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertEqual(len(attempt['native_launch_errors']), 1)
        self.assertNotIn('native_outputs', attempt)
        self.assertFalse((self.directory / 'attempt-0-launch-1.native.log.tmp').exists())

    def test_zero_exit_replacement_is_not_parsed_or_deleted(self):
        real_describe = campaign.describe_native_output
        temporary = self.directory / 'attempt-0-launch-1.native.log.tmp'
        moved = self.directory / 'original-spool'
        def replace_after_inspection(*args):
            real_describe(*args)
            temporary.rename(moved)
            temporary.write_bytes(MARKERS.encode())
        with self.child(MARKERS.encode(), 0), mock.patch.object(
                campaign, 'describe_native_output', side_effect=replace_after_inspection):
            with self.assertRaisesRegex(RuntimeError, 'reserved spool'):
                campaign.run(self.directory, 1)
        self.assertTrue(moved.exists())
        self.assertTrue(temporary.exists())
        self.assertNotIn('result', self.state()['attempts'][0])

    def test_existing_final_log_is_not_claimed_or_overwritten(self):
        old = self.directory / 'attempt-0-launch-1.native.log'
        old.write_bytes(b'old unrelated log')
        with self.child(MARKERS.encode(), 1) as child:
            with self.assertRaises(FileExistsError):
                campaign.run(self.directory, 1)
        child.assert_not_called()
        self.assertEqual(old.read_bytes(), b'old unrelated log')
        self.assertNotIn('pending_native_output', self.state()['attempts'][0])
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        self.assertNotIn('native_outputs', self.state()['attempts'][0])

    def test_unknown_exit_never_attributes_unreserved_final_file(self):
        def interrupted_child(*args, **kwargs):
            kwargs['stdout'].write(b'own spool')
            raise RuntimeError('interrupted')
        with mock.patch.object(campaign.subprocess, 'run', side_effect=interrupted_child):
            with self.assertRaisesRegex(RuntimeError, 'interrupted'):
                campaign.run(self.directory, 1)
        old = self.directory / 'attempt-0-launch-1.native.log'
        old.write_bytes(b'unrelated final')
        with self.child(MARKERS.encode(), 0) as child:
            with self.assertRaisesRegex(RuntimeError, 'reserved spool'):
                campaign.run(self.directory, 1)
        child.assert_not_called()
        self.assertEqual(old.read_bytes(), b'unrelated final')
        self.assertIn('pending_native_output', self.state()['attempts'][0])

    def test_known_launch_error_is_not_an_interrupted_child(self):
        with mock.patch.object(campaign.subprocess, 'run', side_effect=OSError(13, 'permission denied')):
            with self.assertRaises(OSError):
                campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertEqual(attempt['native_launch_errors'][0]['errno'], 13)
        self.assertNotIn('pending_native_output', attempt)
        self.assertFalse((self.directory / 'attempt-0-launch-1.native.log.tmp').exists())
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertEqual(attempt['result']['outcome'], 'pass')
        self.assertNotIn('native_outputs', attempt)
        self.assertEqual(attempt['native_launch_errors'][0]['launch'], 1)

    def test_recorded_binary_mismatch_cannot_be_erased_by_later_restore(self):
        original = self.binary.read_bytes()
        def changing_child(*args, **kwargs):
            self.binary.write_text('replacement binary')
            return mock.Mock(returncode=1, stdout=MARKERS.encode())
        real_reconcile = campaign.reconcile_native_output
        def restore_after_capture(directory, path, state, attempt):
            had_pending = bool(attempt.get('pending_native_output'))
            real_reconcile(directory, path, state, attempt)
            if had_pending:
                self.binary.write_bytes(original)
        with mock.patch.object(campaign.subprocess, 'run', side_effect=changing_child), \
             mock.patch.object(campaign, 'reconcile_native_output', side_effect=restore_after_capture):
            with self.assertRaisesRegex(RuntimeError, 'native executable changed during attempt'):
                campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertNotIn('result', attempt)
        ref = attempt['native_outputs'][0]
        self.assertNotEqual(ref['expected_binary_sha256'], ref['post_exit_binary_sha256'])
        self.assertEqual(campaign.digest(self.binary), ref['expected_binary_sha256'])

    def test_recovery_precedes_changed_runner_check(self):
        def interrupted_child(*args, **kwargs):
            kwargs['stdout'].write(b'spool before runner update')
            raise RuntimeError('interrupted')
        with mock.patch.object(campaign.subprocess, 'run', side_effect=interrupted_child):
            with self.assertRaisesRegex(RuntimeError, 'interrupted'):
                campaign.run(self.directory, 1)
        state = self.state()
        state['runner_sha256'] = 'old-runner'
        campaign.atomic_json(self.directory / 'campaign.json', state)
        with self.child(MARKERS.encode(), 0) as child:
            with self.assertRaisesRegex(RuntimeError, 'campaign runner changed'):
                campaign.run(self.directory, 0)
        child.assert_not_called()
        attempt = self.state()['attempts'][0]
        ref = attempt['native_outputs'][0]
        self.assertEqual((self.directory / ref['path']).read_bytes(), b'spool before runner update')
        self.assertIsNone(ref['exit'])
        self.assertNotIn('pending_native_output', attempt)

    def test_existing_spool_is_not_claimed_or_overwritten(self):
        old = self.directory / 'attempt-0-launch-1.native.log.tmp'
        old.write_bytes(b'old unrelated spool')
        with self.child(MARKERS.encode(), 1) as child:
            with self.assertRaises(FileExistsError):
                campaign.run(self.directory, 1)
        child.assert_not_called()
        self.assertEqual(old.read_bytes(), b'old unrelated spool')
        self.assertNotIn('pending_native_output', self.state()['attempts'][0])
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        self.assertEqual(old.read_bytes(), b'old unrelated spool')
        self.assertNotIn('native_outputs', self.state()['attempts'][0])

    def test_spool_and_failure_log_are_owner_only(self):
        def child(*args, **kwargs):
            self.assertEqual(os.fstat(kwargs['stdout'].fileno()).st_mode & 0o077, 0)
            return mock.Mock(returncode=1, stdout=MARKERS.encode())
        with mock.patch.object(campaign.subprocess, 'run', side_effect=child):
            campaign.run(self.directory, 1)
        ref = self.state()['attempts'][0]['native_outputs'][0]
        self.assertEqual((self.directory / ref['path']).stat().st_mode & 0o077, 0)

    def test_zero_exit_milestones_checkpointed_before_spool_removal(self):
        output = ('MIGO_CYCLE earned=604800 birth_sequence=0\n'
                  'MIGO_CYCLE placed=1 roster=2 native_bodies=1\n').encode()
        real_unlink = Path.unlink
        def interrupted_unlink(path, *args, **kwargs):
            if path.name.endswith('.native.log.tmp'):
                raise OSError('interrupted before removal')
            return real_unlink(path, *args, **kwargs)
        with self.child(output, 0), mock.patch.object(Path, 'unlink', interrupted_unlink):
            with self.assertRaisesRegex(OSError, 'interrupted before removal'):
                campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertEqual(attempt['pending_native_output']['exit'], 0)
        self.assertTrue(attempt['native_milestones'][0]['observed_milestones']['birth_placement'])
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertEqual(attempt['native_outputs'][0]['exit'], 0)
        self.assertTrue(attempt['native_outputs'][0]['capture_complete'])
        self.assertEqual((self.directory / attempt['native_outputs'][0]['path']).read_bytes(), output)

    def test_zero_milestones_survive_interruption_after_spool_removal(self):
        output = MARKERS.encode()
        real_atomic = campaign.atomic_json
        def interrupted_atomic(path, state):
            attempt = state['attempts'][0]
            if attempt.get('native_milestones') and 'pending_native_output' not in attempt:
                raise OSError('interrupted after removal')
            return real_atomic(path, state)
        with self.child(output, 0), mock.patch.object(campaign, 'atomic_json', interrupted_atomic):
            with self.assertRaisesRegex(OSError, 'interrupted after removal'):
                campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertTrue(attempt['native_milestones'][0]['observed_milestones']['earned_active_time'])
        self.assertFalse((self.directory / 'attempt-0-launch-1.native.log.tmp').exists())
        with self.child(MARKERS.encode(), 0):
            campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertTrue(attempt['native_milestones'][0]['observed_milestones']['earned_active_time'])
        self.assertFalse(attempt['native_outputs'][0]['capture_complete'])
        self.assertEqual(attempt['native_outputs'][0]['exit'], 0)

    def test_zero_exit_incomplete_brood_keeps_milestones(self):
        output = ('MIGO_CYCLE earned=604800 birth_sequence=0\n'
                  'MIGO_CYCLE placed=1 roster=2 native_bodies=1\n').encode()
        with self.child(output, 0):
            with self.assertRaisesRegex(RuntimeError, 'brood observation incomplete'):
                campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertEqual(attempt['status'], 'claimed')
        self.assertNotIn('result', attempt)
        self.assertEqual(attempt['native_milestones'][0]['observed_milestones'], {
            'earned_active_time': True, 'world_reload': False, 'birth_placement': True})

    def test_compact_catch_lowercase_precedes_later_error(self):
        log = Path(self.tmp.name) / 'compact.log'
        log.write_text('file.cpp:42: failed:\nERROR NPC : later\n')
        first = campaign.inspect_native_output(log)['first_reported_error']
        self.assertEqual((first['kind'], first['line']), ('catch_failure', 1))

    def test_signal_is_captured_before_incomplete_return(self):
        with self.child(b'signal\xff\n', -9):
            with self.assertRaisesRegex(RuntimeError, 'terminated by signal'):
                campaign.run(self.directory, 1)
        attempt = self.state()['attempts'][0]
        self.assertEqual(attempt['status'], 'claimed')
        self.assertEqual((self.directory / attempt['native_outputs'][0]['path']).read_bytes(), b'signal\xff\n')


if __name__ == '__main__':
    unittest.main()
