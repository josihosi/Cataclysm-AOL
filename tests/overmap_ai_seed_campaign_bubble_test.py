"""Runner contracts for the hidden bubble cases. Marker samples test parsing."""
from contextlib import nullcontext
from functools import partial
import hashlib
import io
import json
from pathlib import Path
import signal
import os
import tempfile
import subprocess
import sys
from types import SimpleNamespace
import unittest
from unittest import mock

import overmap_ai_seed_campaign as campaign


CASES = (
    ('edge', 1024, 'bandit_live_world_test.cpp', 'r067_light_watch_boundary_8703.json'),
    ('long', 4, 'bandit_live_world_test.cpp', None),
    ('radio', 4, 'bandit_live_world_natural_test.cpp', None),
    ('interrupt', 4, 'bandit_live_world_test.cpp', 'r067_pair_cohesion_5556981.json'),
    ('night', 0, 'mixed_faction_journey_test.cpp', None),
)
BEFORE = 'BUBBLE_STEP before turn=10 origin=(12,24,0)\n'
AFTER = 'BUBBLE_STEP after turn=11 origin=(12,24,0)\n'


class BubbleCampaign(unittest.TestCase):
    def test_setup_bits_and_bounds(self):
        for name, stationary, _, _ in CASES:
            with self.subTest(case=name):
                scenario = f'bubble-{name}-v1'
                resolve = partial(campaign.resolve, game_seed=17, scenario=scenario)
                setup = resolve(stationary)['setup']
                self.assertEqual((setup['motion'], setup['reload']), ('still', False))
                if name == 'edge':
                    self.assertEqual(resolve(2032)['setup'], dict(
                        side='E', motion='away-first', translated=False, via_at_party=True,
                        inset=True, reload=True, cannibal=True, reported=True))
                    self.assertEqual(resolve(15)['setup']['side'], 'NW')
                    self.assertTrue(resolve(15)['setup']['translated'])
                    self.assertTrue(setup['reported'])
                    self.assertEqual(resolve(1280)['setup'], {**setup, 'reload': True})
                    self.assertEqual(resolve(2176)['setup']['steps'], 2)
                    self.assertEqual(resolve(4224)['setup']['steps'], 4)
                    self.assertEqual(resolve(12416)['setup'], {**resolve(4224)['setup'], 'flat_lane': True})
                    invalid = (1025, 1032, 2047, 2048, 4096, 6144, 8192, 8321)
                else:
                    flag = {'long': 'cannibal', 'radio': 'solo', 'interrupt': 'casualty'}.get(name)
                    extra = {flag: True} if flag else {}
                    self.assertEqual(resolve(stationary + 2)['setup'],
                                     dict(motion='still', reload=True, **extra))
                    self.assertEqual(resolve(stationary + 3)['setup'],
                                     dict(motion='walk', reload=True, **extra))
                    invalid = (8 if flag else 4,)
                for seed, game in [(seed, 17) for seed in (*invalid, -1, 2**64)] + [(0, 0), (0, 2**32)]:
                    with self.assertRaises(ValueError):
                        campaign.resolve(seed, game, scenario)

    def test_fixture_bindings(self):
        directory, binary, fixture = Path('campaign'), Path('binary'), Path('fixture')
        lock = mock.MagicMock()
        lock.fileno.return_value = 7
        for name, stationary, source, checkpoint in CASES:
            seed = stationary + (256 if name == 'edge' else 2)
            with self.subTest(case=name), \
                    mock.patch.object(campaign, 'digest', side_effect=lambda p: p.name), \
                    mock.patch.object(campaign, 'data_digest', return_value='data'), \
                    mock.patch.object(campaign, 'fixture_digest', return_value='world'), \
                    mock.patch.object(campaign, 'tree_digest', return_value='source'), \
                    mock.patch.object(campaign, 'acquire', return_value=lock), \
                    mock.patch.object(Path, 'exists', return_value=False), \
                    mock.patch.object(Path, 'resolve', autospec=True, side_effect=lambda p, **_: p.absolute()), \
                    mock.patch.object(campaign, 'atomic_json') as write:
                scenario, tag = f'bubble-{name}-v1', f'bubble_{name}'
                definition = (campaign.ROOT / 'tests' / f'{tag}.inc').read_text()
                if name == 'edge':
                    # The .inc supplies the shared journey. Its caller registers
                    # the hidden case and also uses the journey for calibration.
                    self.assertIn('void run_bubble_edge(', definition)
                    definition = (campaign.ROOT / 'tests' / source).read_text()
                    self.assertIn('#include "bubble_edge.inc"', definition)
                    self.assertIn('run_bubble_edge( setting ? std::stoi( setting ) : 0, {} )', definition)
                self.assertRegex(definition, rf'"\[\.\](?:\[\w+\])*\[{tag}\]"')
                self.assertEqual(campaign.fixture_source(scenario), f'tests/{source}')
                include = f'tests/{tag}.inc'
                inputs = {include: f'{tag}.inc'}
                if checkpoint:
                    inputs[f'tests/data/{checkpoint}'] = checkpoint
                saved = name == 'night'
                with self.assertRaisesRegex(ValueError, 'supply --world exactly'):
                    campaign.initialize(directory, binary, [seed], [17], scenario,
                                        world=None if saved else fixture)
                campaign.initialize(directory, binary, [seed], [17], scenario, world=fixture if saved else None)
                state = write.call_args.args[1]
                self.assertEqual(state.get('bubble_inputs'), inputs)
                recipe = state['attempts'][0]['recipe']
                self.assertEqual(recipe['initial_world'], 'McWilliams' if saved else 'disposable test world')
                userdir = directory / 'fresh-user'
                launch_error = FileNotFoundError('launch probe')
                with mock.patch.object(Path, 'read_text', return_value=json.dumps(state)), \
                        mock.patch.object(campaign.tempfile, 'TemporaryDirectory', return_value=nullcontext(userdir)), \
                        mock.patch.object(campaign.shutil, 'copytree') as copy_world, \
                        mock.patch.object(campaign.os, 'open', return_value=8), \
                        mock.patch.object(campaign.os, 'fdopen', return_value=nullcontext(mock.Mock())), \
                        mock.patch.object(campaign.os, 'fstat', return_value=SimpleNamespace(st_dev=1, st_ino=2)), \
                        mock.patch.object(campaign, 'unlink_reserved_output'), \
                        mock.patch.object(campaign.subprocess, 'run', side_effect=launch_error) as launch:
                    with self.assertRaisesRegex(FileNotFoundError, 'launch probe'):
                        campaign.run(directory)
                args, kwargs = launch.call_args
                self.assertEqual(args[0][:7], [str(binary.absolute()), f'[{tag}]', '--rng-seed', '17',
                                             '--user-dir', str(userdir.absolute()), '--drop-world'])
                self.assertEqual(kwargs['env'].get('CAOL_BUBBLE_CASE'), str(seed))
                self.assertEqual(copy_world.call_args_list, [mock.call(
                    fixture.absolute(), userdir / 'save' / 'McWilliams', symlinks=True)] if saved else [])
                state['bubble_inputs'][include] = 'stale'
                with self.assertRaisesRegex(RuntimeError, 'bubble fixture changed'):
                    campaign.verify_inputs(state, after=True)

    def test_stationary_samples_and_final_success(self):
        for name, seed, _, _ in CASES:
            with self.subTest(case=name):
                recipe = campaign.resolve(seed, 17, f'bubble-{name}-v1')
                raw = BEFORE + AFTER + f'BUBBLE_OK {seed}\n'
                result = campaign.observe(recipe, campaign.NativeRecords(raw), 0, [], None)
                self.assertEqual(result['outcome'], 'pass')
                self.assertEqual(result['observation'], {'complete': True, 'first': BEFORE.strip(),
                                                         'last': AFTER.strip()})
                self.assertEqual(result['events'], [
                    {'transition': f'bubble_{name}', 'reached': True, 'fired': True}])

    def test_missing_duplicate_mismatched_and_early_markers(self):
        recipe = campaign.resolve(4, 17, 'bubble-radio-v1')
        ok = 'BUBBLE_OK 4\n'
        for raw in ('', BEFORE + AFTER, ok, BEFORE + ok, BEFORE + AFTER + ok * 2,
                    BEFORE + AFTER + 'BUBBLE_OK 5\n', BEFORE + AFTER + 'prefix ' + ok,
                    BEFORE + ok + AFTER, BEFORE + AFTER + 'BUBBLE_OK 4 extra\n'):
            with self.subTest(raw=raw):
                result = campaign.observe(recipe, campaign.NativeRecords(raw), 0, [], None)
                self.assertEqual(result['outcome'], 'coverage_miss')
                self.assertFalse(result['observation']['complete'])
                self.assertEqual(result['events'], [{'transition': 'bubble_radio', 'reached': False, 'fired': False}])
        # Even a malformed second completion invalidates the result.
        raw = BEFORE + AFTER + ok + 'BUBBLE_OK\t5\n'
        self.assertEqual(campaign.observe(recipe, campaign.NativeRecords(raw), 0, [], None)['outcome'], 'coverage_miss')

    @unittest.skipUnless(os.name == "posix", "campaign writers require POSIX locks")
    def test_failed_child_status_and_replay_binding(self):
        for exit_code, child_code in (
                (1, 'raise SystemExit(1)'),
                (-signal.SIGTERM, 'import os, signal; os.kill(os.getpid(), signal.SIGTERM)')):
            with self.subTest(exit=exit_code):
                self._check_failed_child(exit_code, child_code)

    def _check_failed_child(self, exit_code, child_code):
        recipe = campaign.resolve(1024, 17, 'bubble-edge-v1')
        binding = campaign.recipe_digest(recipe)
        state = {'binary': sys.executable, 'binary_sha256': campaign.digest(Path(sys.executable)),
                 'bubble_inputs': {'tests/bubble_edge.inc': 'fixture-hash'}, 'attempts': [
                     {'id': 0, 'status': 'pending', 'recipe': recipe, 'recipe_sha256': binding}]}
        run_process = subprocess.run

        def launch_probe(command, **kwargs):
            self.assertEqual(command[1:4], ['[bubble_edge]', '--rng-seed', '17'])
            self.assertEqual(kwargs['env']['CAOL_BUBBLE_CASE'], '1024')
            script = ("import sys; print('child output',flush=True); "
                      "print('child diagnostic',file=sys.stderr,flush=True); " + child_code)
            return run_process([sys.executable, '-B', '-c', script], **kwargs)

        with tempfile.TemporaryDirectory() as temp, \
                mock.patch.object(campaign.subprocess, 'run', side_effect=launch_probe), \
                mock.patch.object(campaign, 'verify_inputs'):
            directory = Path(temp)
            path = directory / 'campaign.json'
            campaign.atomic_json(path, state)
            if exit_code < 0:
                with self.assertRaisesRegex(RuntimeError, 'terminated by signal'):
                    campaign.run(directory)
            else:
                self.assertEqual(campaign.run(directory)['outcomes'], {'native_failure': 1})
            recorded = json.loads(path.read_text())
            attempt = recorded['attempts'][0]
            output, = attempt['native_outputs']
            self.assertEqual((output['exit'], output['launch'], output['capture_complete']),
                             (exit_code, 1, True))
            self.assertEqual(output['recipe_sha256'], binding)
            self.assertNotIn('pending_native_output', attempt)
            self.assertEqual((directory / output['path']).read_text().splitlines(),
                             ['child output', 'child diagnostic'])
            if exit_code < 0:
                self.assertEqual(attempt['status'], 'claimed')
                self.assertNotIn('result', attempt)
                self.assertEqual(attempt['last_error']['exit'], exit_code)
            else:
                self.assertEqual(attempt['status'], 'completed')
                self.assertFalse(attempt['result']['events'][0]['reached'])
            diagnostic, = campaign.coverage(recorded)['native_diagnostics']
            self.assertEqual(diagnostic['exit'], exit_code)
            replay = directory / 'repeat'
            campaign.replay(directory, 0, replay)
            self.assertEqual(json.loads((replay / 'campaign.json').read_text()), state)

    def test_failed_process_marker_and_diagnostic_parsing(self):
        recipe = campaign.resolve(1024, 17, 'bubble-edge-v1')
        attempt = {'id': 3, 'status': 'completed', 'launches': 1, 'recipe': recipe,
                   'recipe_sha256': campaign.recipe_digest(recipe)}
        state = {'attempts': [attempt], 'binary_sha256': 'build',
                 'bubble_inputs': {'tests/bubble_edge.inc': 'fixture-hash'}}
        output = campaign.native_output_identity(attempt, state)
        error = 'tests/bandit_live_world_test.cpp:42: FAILED: parser sample'
        raw = (BEFORE + AFTER + 'BUBBLE_OK 1024\n' + error + '\nDEBUGMSG: later\n').encode()
        stream = io.BytesIO(raw)
        info = SimpleNamespace(st_size=len(raw), st_mtime_ns=0)
        with mock.patch.object(campaign, 'open_reserved_output', return_value=stream), \
                mock.patch.object(stream, 'fileno', return_value=0), \
                mock.patch.object(campaign.os, 'fstat', return_value=info):
            campaign.describe_native_output(output, Path(__file__), attempt, 1, 'build', True)
        records = campaign.NativeRecords(raw, retained=True)
        result = campaign.observe(recipe, records, 1, [], None)
        attempt.update(result=result, native_outputs=[output])
        self.assertEqual(result['outcome'], 'native_failure')
        self.assertEqual(result['exit'], 1)
        self.assertFalse(result['events'][0]['reached'])
        self.assertTrue(result['observation']['complete'])
        self.assertEqual(result['observation']['last'], {'byte_offset': len(BEFORE), 'bytes': len(AFTER) - 1})
        self.assertEqual(output['first_reported_error'], {'line': 4, 'text': error, 'kind': 'catch_failure'})
        self.assertEqual(output['sha256'], hashlib.sha256(raw).hexdigest())
        self.assertEqual(output['expected_binary_sha256'], 'build')
        self.assertEqual(campaign.failure_signature(attempt),
                         ('native_failure', 1, 'catch_failure', 'tests/bandit_live_world_test.cpp:42'))
