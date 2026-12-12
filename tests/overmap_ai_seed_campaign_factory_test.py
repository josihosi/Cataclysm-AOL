"""Control the actual large-output, restart, source-view and mixed journey paths."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import tracemalloc
import unittest
from unittest import mock

import overmap_ai_seed_campaign as campaign


CLOCK = (b'MIGO_CLOCK phase=loaded_adopt step=0 world=0 elapsed=0 delta=0\n'
         b'MIGO_CLOCK phase=loaded step=1 world=1 elapsed=1 delta=1\n'
         b'MIGO_CLOCK phase=active_unloaded step=1 world=2 elapsed=2 delta=1\n'
         b'MIGO_CLOCK phase=frozen step=1 world=3 elapsed=2 delta=0\n'
         b'MIGO_CLOCK phase=loaded_again step=1 world=4 elapsed=3 delta=1\n'
         b'MIGO_CYCLE earned=604800 birth_sequence=0\n'
         b'MIGO_RELOAD pending=604800\n'
         b'MIGO_CYCLE placed=1 roster=2 native_bodies=1\n')
MIXED = b'MIXED_JOURNEY split=1 partner_step=1 contact=1 native_demand=1 last_complete=5245510\n'


DEPARTURE = 'MIXED_DEPARTURE turn=5255704 ordered=5255700 guards=(3427,1006,0)(3427,1007,0)\n'
NIGHT = 'MIXED_NIGHT rally=1 paid=1 services=1 approach=1 first_due=5255700 last_complete=5255704\n'


class CampaignObservations(unittest.TestCase):
    def check_large_spool(self, flood):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'failure.log'
            path.write_bytes(flood + CLOCK)
            stat = path.stat()
            identity = {'bytes': stat.st_size, 'spool_device': stat.st_dev,
                        'spool_inode': stat.st_ino, 'sha256': campaign.digest(path)}
            recipe = campaign.resolve(0, 7, campaign.BROOD_RELOAD)
            tracemalloc.start()
            try:
                with campaign.mapped_observations(path, identity) as records:
                    result = campaign.observe(recipe, records, 1, [], {
                        'earned_active_time': True, 'world_reload': True, 'birth_placement': True})
                peak = tracemalloc.get_traced_memory()[1]
            finally:
                tracemalloc.stop()
            self.assertLess(peak, len(flood) // 2, 'retained a log-sized Python object')
            self.assertEqual(result['outcome'], 'native_failure')
            self.assertEqual(result['observation']['clock_samples'], 5)
            self.assertLess(len(json.dumps(result)), 2048)
            self.assertEqual(path.read_bytes(), flood + CLOCK)
            identity['sha256'] = 'edited'
            with self.assertRaisesRegex(RuntimeError, 'changed during observation'):
                with campaign.mapped_observations(path, identity):
                    pass

    def test_one_large_marked_record(self):
        self.check_large_spool(b'MIGO_CYCLE irrelevant=' + b'x' * (2 * 1024 * 1024) + b'\n')

    def test_many_marked_records(self):
        self.check_large_spool((b'MIGO_RELOAD ' + b'x' * 1011 + b'\n') * 2048)

    def test_giant_diagnostic_prefix_and_json_whitespace(self):
        raw = (b'x' * (2 * 1024 * 1024) + b'CAMPAIGN_JOURNEY {' + b' ' * (2 * 1024 * 1024)
               + b'"watch_minute":850,"departure_fired":0,"return_minute":1140,'
                 b'"return_generation":1,"generation":1,"physical_returns":2}\n')
        recipe = campaign.resolve(0, 17, campaign.JOURNEY)
        result = campaign.observe(recipe, campaign.NativeRecords(raw, retained=True), 1, [], None)
        self.assertEqual(result['outcome'], 'native_failure')
        self.assertTrue(result['events'][-1]['reached'])
        self.assertLess(len(json.dumps(result)), 2048)
        with self.assertRaisesRegex(ValueError, 'duplicated'):
            campaign.observe(recipe, campaign.NativeRecords(raw + raw), 1, [], None)

    def test_full_mixed_required_for_pass(self):
        recipe = campaign.resolve(1, 2379288997, campaign.MIXED)
        self.assertEqual(recipe['setup']['inactive'], 4)
        for marker, exit_code, expected in ((MIXED, 0, 'pass'), (MIXED, 1, 'native_failure'),
                                            (MIXED.replace(b'split=1', b'split=0'), 0, 'coverage_miss')):
            result = campaign.observe(recipe, campaign.NativeRecords(marker), exit_code, [], None)
            self.assertEqual(result['outcome'], expected)
        with self.assertRaisesRegex(ValueError, 'missing'):
            campaign.observe(recipe, campaign.NativeRecords('No test cases matched'), 0, [], None)

    def test_night_requires_service_after_payment(self):
        recipe = campaign.resolve(7, 2379288997, campaign.NIGHT)
        self.assertEqual(recipe['setup']['inactive'], 0)
        self.assertEqual(recipe['setup']['bandits'], 4)
        signal = DEPARTURE + NIGHT
        result = campaign.observe(recipe, campaign.NativeRecords(signal), 0, [], None)
        self.assertEqual(result['outcome'], 'pass')
        self.assertEqual(result['observation']['ordered_turn'], 5255700)
        self.assertEqual(result['observation']['departure_turn'], 5255704)
        self.assertEqual(result['events'][-1]['transition'], 'departure')
        self.assertTrue(result['events'][-1]['reached'])
        incomplete = signal.replace('services=1', 'services=0')
        result = campaign.observe(recipe, campaign.NativeRecords(incomplete), 0, [], None)
        self.assertEqual(result['outcome'], 'coverage_miss')

    def test_night_requires_unique_physical_departure_before_summary(self):
        recipe = campaign.resolve(0, 2379288997, campaign.NIGHT)
        cases = (NIGHT, NIGHT + DEPARTURE, DEPARTURE * 2 + NIGHT,
                 DEPARTURE.replace('ordered=5255700', 'ordered=5255699') + NIGHT,
                 DEPARTURE.replace('ordered=5255700', 'ordered=5255704') + NIGHT,
                 DEPARTURE.replace('ordered=5255700', 'ordered=5255705') + NIGHT,
                 DEPARTURE.replace('turn=5255704', 'turn=5255703') + NIGHT,
                 DEPARTURE.replace('ordered=', 'corrupt=') + NIGHT)
        for text in cases:
            for code, expected in ((0, 'coverage_miss'), (1, 'native_failure')):
                records = campaign.NativeRecords(text, retained=bool(code))
                result = campaign.observe(recipe, records, code, [], None)
                self.assertEqual(result['outcome'], expected)
                self.assertIn('departure_error', result['observation'])
                self.assertEqual(result['observation']['paid'], 1)
                self.assertFalse(result['events'][-1]['reached'])
        late = DEPARTURE.replace('ordered=5255700', 'ordered=5255702') + NIGHT
        result = campaign.observe(recipe, campaign.NativeRecords(late), 0, [], None)
        self.assertEqual(result['outcome'], 'pass')
        self.assertEqual(result['observation']['ordered_turn'], 5255702)

    def test_mixed_unload_is_optional_and_independent_of_exit(self):
        recipe = campaign.resolve(0, 2379288997, campaign.MIXED)
        for code, expected in ((0, 'pass'), (1, 'native_failure')):
            body = b'MIXED_UNLOAD turn=5244914\n' + MIXED
            result = campaign.observe(recipe, campaign.NativeRecords(body), code, [], None)
            self.assertEqual(result['outcome'], expected)
            self.assertEqual(result['observation']['unload_turn'], 5244914)
            self.assertTrue(result['observed_milestones']['patrol_unloaded'])
        no_event = campaign.observe(recipe, campaign.NativeRecords(MIXED), 0, [], None)
        self.assertEqual(no_event['outcome'], 'pass')
        self.assertNotIn('unload_turn', no_event['observation'])

    def test_stalker_reversal_requires_same_run_milestones(self):
        recipe = campaign.resolve(0, 124, campaign.STALKER)
        self.assertEqual(recipe['setup']['slot'], 11)
        lines = ['STALKER_HANDOFF ' + name + ' turn=5241694\n' for name in campaign.STALKER_EVENTS]
        lines[2] = 'STALKER_HANDOFF serviced turn=5241697 services=3 steps=0 holds=3\n'
        lines[4] = 'STALKER_HANDOFF advanced turn=5241701 moved=1\n'
        for body, code, expected in ((lines, 0, 'pass'), (lines[:3], 1, 'native_failure'),
                                     (lines[:-1], 0, 'coverage_miss')):
            records = campaign.NativeRecords(''.join(body), retained=bool(code))
            result = campaign.observe(recipe, records, code, [], None)
            self.assertEqual(result['outcome'], expected)
            self.assertEqual(sum(event['reached'] for event in result['events']), len(body))
            actual = result['observed_milestones']
            self.assertTrue(actual['unchanged_hold'])
            self.assertFalse(actual['abstract_step'])
            self.assertEqual(actual.get('local_step', False), len(body) == 5)
        invalid = ''.join(lines).replace('steps=0', 'steps=1')
        with self.assertRaisesRegex(ValueError, 'service count'):
            campaign.observe(recipe, campaign.NativeRecords(invalid), 0, [], None)

    def test_finite_and_smoke_event_order(self):
        for scenario, marker, names in ((campaign.FINITE, 'CANNIBAL_FINITE_111 ', campaign.FINITE_EVENTS),
                                        (campaign.SMOKE, 'MIGO_RESPONSE ', campaign.SMOKE_EVENTS)):
            lines = [marker + name + ' minute=2\n' for name in names]
            for body, expected in ((lines, 'pass'), (lines[:-1], 'coverage_miss'),
                                   (lines[::-1], 'coverage_miss')):
                recipe = campaign.resolve(0, 11, scenario)
                result = campaign.observe(recipe, campaign.NativeRecords(''.join(body)), 0, [], None)
                self.assertEqual(result['outcome'], expected)
            with self.assertRaisesRegex(ValueError, 'duplicate'):
                campaign.observe(recipe, campaign.NativeRecords(''.join(lines + lines)), 0, [], None)


@unittest.skipUnless(os.name == 'posix', 'native campaign writers use inherited POSIX locks')
class CampaignSuite(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.binary = self.root / 'native'
        self.runtime = self.root / 'runtime'
        self.work = self.root / 'campaign'
        self.world = self.root / 'McWilliams'
        self.world.mkdir()
        (self.world / 'dimension_data.gsav').write_text('original')
        (self.runtime / 'tests').mkdir(parents=True)
        for scenario in campaign.SCENARIOS:
            (self.runtime / campaign.fixture_source(scenario)).write_text('fixture')
        (self.runtime / 'data').mkdir()
        (self.runtime / 'data' / 'fixtures').symlink_to(self.world, target_is_directory=True)
        self.plan = self.root / 'plan.json'
        self.plan.write_text(json.dumps([
            {'scenario': campaign.SCENARIO, 'setup_seeds': [0, 3], 'game_seeds': [123, 123]},
            {'scenario': campaign.MIXED, 'setup_seeds': [0, 1], 'game_seeds': [88, 88],
             'world': str(self.world)}]))
        self.binary.write_text('#!' + sys.executable + '\n'
                               'from pathlib import Path\nimport sys, os, json\n'
                               'if sys.argv[1] == "[mixed_faction_journey]":\n'
                               '    dest = Path(sys.argv[sys.argv.index("--user-dir")+1])/"save/McWilliams/dimension_data.gsav"\n'
                               '    assert dest.read_text() == "original"\n'
                               '    assert "--rng-seed" in sys.argv and sys.argv[sys.argv.index("--rng-seed")+1] == "88"\n'
                               '    assert os.environ["CAOL_MIXED_INACTIVE"] in ("0", "4")\n'
                               '    dest.write_text("changed")\n'
                               '    print(' + repr(MIXED.decode()) + ')\n'
                               'else:\n'
                               '    print("CAMPAIGN_EVENT " + json.dumps(dict(player=1, follower=0, reached=1, parley=1, '
                               'rolling=int(os.environ["CAOL_CAMPAIGN_ROLLING"]))))\n')
        self.binary.chmod(0o700)

    def cli(self, *args):
        return subprocess.run([sys.executable, campaign.__file__, '--source-root', self.runtime, *map(str, args)],
                              capture_output=True, text=True)

    def launch(self):
        return self.cli('batch', self.work, '--binary', self.binary, '--plan', self.plan)

    def test_repeated_resume_and_replay_bind_source_and_do_not_mutate_original(self):
        run = self.launch()
        self.assertEqual(run.returncode, 0, run.stderr)
        summary = json.loads(run.stdout)
        self.assertEqual((summary['planned'], summary['completed'], summary['distinct_game_seeds']), (4, 4, 2))
        self.assertEqual(summary['routes'][1]['distinct_setups'], 2)
        route = self.work / 'route-1'
        state = (route / 'campaign.json').read_bytes()
        self.assertEqual(self.launch().returncode, 0)
        self.assertEqual(state, (route / 'campaign.json').read_bytes())
        replay = self.root / 'replay'
        self.assertEqual(self.cli('replay', route, 1, replay).returncode, 0)
        self.assertEqual(self.cli('run', replay).returncode, 0)
        self.assertEqual((self.world / 'dimension_data.gsav').read_text(), 'original')
        self.assertFalse(any(route.glob('user-*')))
        (self.world / 'dimension_data.gsav').write_text('changed')
        self.assertIn('inputs changed', self.launch().stderr)
        self.assertIn('game data changed', self.cli('run', replay).stderr)

    def test_independent_route_runs_after_incomplete_observation(self):
        self.binary.write_text(self.binary.read_text().replace('CAMPAIGN_EVENT', 'AMBIGUOUS_EVENT'))
        first = self.launch()
        self.assertEqual(first.returncode, 1, first.stderr)
        report = json.loads(first.stdout)
        self.assertIn('incomplete', report['routes'][0]['interruption'])
        self.assertEqual(report['routes'][1]['completed'], 2)
        self.assertEqual(report['issues'], 1)
        self.assertTrue((self.work / 'route-0' / 'attempt-0-launch-1.native.log').exists())

    def test_only_one_fresh_replay_per_group_and_no_extra_launch_on_resume(self):
        self.binary.write_text(self.binary.read_text() + '\nprint("fixture.cpp:77: FAILED: issue")\nsys.exit(1)\n')
        args = ('batch', self.work, '--binary', self.binary, '--plan', self.plan, '--replay-failures')
        first = self.cli(*args)
        self.assertEqual(first.returncode, 1, first.stderr)
        summary = json.loads(first.stdout)
        self.assertEqual((summary['planned'], summary['completed'], summary['distinct_game_seeds']), (4, 4, 2))
        for route in summary['routes']:
            self.assertEqual(len(route['replays']), 1)
            self.assertTrue(route['replays'][0]['reproduced'])
            self.assertEqual(route['native_diagnostics'][0]['source'], 'fixture.cpp:77')
            self.assertEqual(len(route['native_diagnostics'][0]['launches']), 2)
        original = {p: p.read_bytes() for p in self.work.rglob('campaign.json')}
        self.assertEqual(self.cli(*args).returncode, 1)
        self.assertEqual(original, {p: p.read_bytes() for p in self.work.rglob('campaign.json')})

    def test_night_cli_preserves_native_failure_and_order_without_departure(self):
        self.plan.write_text(json.dumps([{'scenario': campaign.NIGHT, 'setup_seeds': [0],
                                         'game_seeds': [2379288997], 'world': str(self.world)}]))
        self.binary.write_text('#!' + sys.executable + '\nimport sys\n'
                               'assert sys.argv[1] == "[mixed_night_journey]"\n'
                               'sys.stdout.write(' + repr(NIGHT) + ')\nsys.exit(1)\n')
        result = self.launch()
        self.assertEqual(result.returncode, 1, result.stderr)
        route = json.loads(result.stdout)['routes'][0]
        self.assertEqual(route['outcomes'], {'native_failure': 1})
        self.assertEqual(route['transitions']['approach']['reached'], 1)
        self.assertEqual(route['transitions']['departure']['reached'], 0)
        raw = self.work / 'route-0' / 'attempt-0-launch-1.native.log'
        self.assertEqual(raw.read_bytes(), NIGHT.encode())

    def test_refuse_recursive_world_and_changed_plan(self):
        with mock.patch.object(campaign, 'ROOT', self.runtime):
            with self.assertRaisesRegex(ValueError, 'disjoint'):
                campaign.initialize(self.world / 'run', self.binary, [0], [1], campaign.MIXED,
                                    world=self.world)
        self.assertFalse((self.world / 'run').exists())
        self.assertEqual(self.launch().returncode, 0)
        self.plan.write_text(self.plan.read_text().replace('123', '124'))
        self.assertIn('inputs changed', self.launch().stderr)


if __name__ == '__main__':
    unittest.main()
