"""Reporter controls only. Gameplay evidence always comes from cata_test."""
import json
import subprocess
import unittest
from unittest.mock import patch

import npc_combat_lab as lab
import npc_combat_perf as perf


def walk(*positions, **overrides):
    rows = []
    for turn, (before, after) in enumerate(zip(positions, positions[1:]), 1):
        row = dict(id=4, turn=turn, phase='open', before=[before, 0], after=[after, 0],
                   range_before=10 - before, range=10 - after, visible=True, flight=False,
                   decisions=1, target='none', alarm=False, attempted=False)
        rows.append({**row, **overrides})
    return rows


class AcceptanceReaderTests(unittest.TestCase):
    seed = 'INFO : Randomness seeded to: 17\n'
    fixture = ('NPC_CITY scenario=faction-city-clear-30-v1 arm=loaded seed=17 requested=30\n'
               'NPC_DISPATCH turns=6 considered=1 dropped=0 job=none participants=0\n')
    unmet = ("NPC_UNMET city_assignment\ncase.cpp:9: FAILED: explicitly 'unmet: no assignment'\n"
             "Failed 1 test case, failed 1 assertion.\n")
    passed = 'Passed 1 test case with 21 assertions.\n'

    def read(self, text, code=1, arm='loaded'):
        proc = subprocess.CompletedProcess([], code, stdout=text.encode())
        return lab.native_observation('faction-city-clear-30-v1', arm, 17, proc)['status']

    def test_silence_is_neither_a_negative_control_nor_a_pass(self):
        text = self.seed + self.fixture
        self.assertEqual(self.read(text + self.unmet), 'unmet')
        self.assertEqual(self.read(text + self.passed, 0), 'error')
        self.assertEqual(self.read(text + 'NPC_RETURN returned=30\n' + self.passed, 0), 'error')
        denied = text.replace('loaded', 'reserve')
        self.assertEqual(self.read(denied + self.passed, 0, 'reserve'), 'error')
        self.assertEqual(self.read(denied + 'NPC_REFUSAL arm=reserve ready=30\n' +
                                   self.passed, 0, 'reserve'), 'ok')

    def test_missing_capability_cannot_mask_a_contradiction_or_a_crash(self):
        text = self.seed + self.fixture + 'test.cpp:7: FAILED: actual != expected\n'
        mixed = text + self.unmet.replace('1 assertion.', '2 assertions.')
        self.assertEqual(self.read(mixed, 2), 'finding')
        self.assertEqual(self.read(mixed, 1), 'error')
        self.assertEqual(self.read(text + 'ERROR : bad wound\n' + self.unmet, -11), 'error')
        self.assertEqual(self.read(self.seed + self.fixture + self.unmet, 0), 'error')
        self.assertEqual(self.read(self.seed + self.fixture + self.unmet, -11), 'error')
        control = self.seed + 'NPC_CUSTODY arm=horde turns=37 peak=7 entered=3 left=3\n' + self.passed
        for code, expected in ((0, 'ok'), (-11, 'error')):
            proc = subprocess.CompletedProcess([], code, stdout=control.encode())
            result = lab.native_observation('npc-city-custody-v1', 'horde', 17, proc)
            self.assertEqual(result['status'], expected)

    def test_wrong_seed_variant_duplicate_missing_or_truncated_evidence(self):
        text = self.seed + self.fixture + self.unmet
        for bad in (text.replace('17', '18'), text.replace('loaded', 'split'),
                    text.replace('dropped=0', 'dropped=1'), text.replace('considered=1', 'considered=0'),
                    text + self.fixture, text + self.unmet, text[:-44], text + 'NPC_X a\n' * 33,
                    text.replace('NPC_UNMET city_assignment', 'NPC_UNMET squad_formation')):
            with self.subTest(sample=bad[:100]):
                self.assertEqual(self.read(bad), 'error')

    def test_a_single_return_cannot_represent_two_sweeps(self):
        ids = ','.join(str(n) for n in range(2, 32))
        issue = ('considered=1 dropped=0 job=city_clear participants=30 selected_lead=1 '
                 f'selected_city=1\nNPC_PARTY leader=2 ids={ids}, home=15 living=45\n')
        stock = ' retained=0 light=0 group=0 pending=0 population_budget=0'
        settlement = (f'NPC_STOCK dispatch local=12{stock} revivable=1 pulped=0\n'
                      f'NPC_STOCK return local=9{stock} revivable=0 pulped=4\n'
                      'NPC_RETURN returned=30 arrivals=0 generated=0 revived=0 departures=0 '
                      'kills=3 other_kills=0\n')
        text = (self.seed + self.fixture.split('NPC_DISPATCH')[0].replace('loaded', 'repeat')
                + 'NPC_DISPATCH ' + issue + settlement)
        self.assertEqual(self.read(text + self.passed, 0, 'repeat'), 'error')
        second = 'NPC_RECOVERY elapsed=1800\nNPC_REDISPATCH ' + issue + settlement
        good = text + second + self.passed
        self.assertEqual(self.read(good, 0, 'repeat'), 'ok')
        for bad in (good.replace('participants=30', 'participants=2'),
                    good.replace('returned=30', 'returned=0'), good.replace('selected_city=1', ''),
                    good.replace('selected_lead=1', 'selected_lead=0'), good.replace('ids=2,3,', 'ids=2,2,'),
                    good.replace('leader=2', 'leader=32'), good.replace('home=15', 'home=14'),
                    good.replace('return local=9', 'return local=8'), good.replace('other_kills=0', 'other_kills=3'),
                    good.replace('pulped=4', 'pulped=0'), good.replace('revivable=0', 'revivable=1'),
                    good.replace('local=9 retained=0', 'local=9 retained=3'), good.replace('NPC_STOCK return', 'lost')):
            self.assertEqual(self.read(bad, 0, 'repeat'), 'error')

    def test_interleaved_info_and_catch_summary_still_require_the_exact_exit(self):
        text = self.seed + self.fixture + self.unmet.replace('Failed 1', 'INFO : game::load endFailed 1')
        self.assertEqual(self.read(text), 'unmet')
        self.assertEqual(self.read(text, 0), 'error')
        self.assertEqual(self.read(text + self.passed), 'error')


class ReporterTests(unittest.TestCase):
    def test_matched_turns_require_the_same_start_and_each_state(self):
        first = dict(turn=1, initial='start', state='first', ns=10, cpu_ns=9, decisions=1)
        last = dict(turn=2, state='last', ns=20, cpu_ns=19, decisions=1)
        ref = [first, last]
        timed = [dict(first, ns=9, cpu_ns=8, decisions=0), last]
        perf.verify(ref, timed, False)
        with self.assertRaisesRegex(ValueError, 'turn 1 decisions'):
            perf.verify(ref, timed, True)
        for field in ('initial', 'state'):
            with self.assertRaisesRegex(ValueError, field):
                perf.verify(ref, [dict(first, **{field: 'different'}), last], False)
        with self.assertRaisesRegex(ValueError, 'length'):
            perf.verify(ref, [first], True)

    def test_tactical_comparison_only_relaxes_cross_build_decisions(self):
        first = dict(turn=1, initial='start', state='first')
        last = dict(turn=2, state='last')
        ref = [first, last]
        changed = [first, dict(last, state='retreated')]
        self.assertIsNone(perf.first_change(ref, ref))
        self.assertEqual(perf.first_change(ref, changed), 2)
        with self.assertRaisesRegex(ValueError, 'starting states'):
            perf.first_change(ref, [dict(first, initial='other'), last])
        with self.assertRaisesRegex(ValueError, 'turn sequence'):
            perf.first_change(ref, [first, dict(last, turn=3)])
        with self.assertRaisesRegex(ValueError, 'turn 2 state'):
            perf.verify(changed, ref, False)

    def test_scheduled_travel_requires_a_complete_native_journal(self):
        data = dict(scenario='overmap', start_turn=299, end_turn=301, steps=[
            dict(turn=300, id=8, first_action=False, first_move=False),
            dict(turn=301, id=8, first_action=True, first_move=False, before_ms=[2, 4, 0])])
        receipt = dict(stage_names=['overmap_npcs'], row=dict(turn=300, stage_calls=[1]))
        events = [dict(event='turn', owner='game::do_turn', game_turn=t, stage=stage)
                  for t in (300, 301) for stage in ('start', 'end')]
        events.append(dict(event='native_performance_extrema',
                           individual_max=dict(detailed_diagnostic=receipt)))
        events.append(dict(event='raid_actor_action', game_turn=301, reason='execute_action',
                           npc_id=8, position_abs=[2, 4, 0], action='example'))
        with patch.object(lab, 'journal', return_value=events):
            self.assertEqual(lab.ordinary_trace(None, data)['completed'], 2)
            for index in (0, 3, 4, 5):
                event = events.pop(index)
                with self.assertRaises(ValueError):
                    lab.ordinary_trace(None, data)
                events.insert(index, event)
            events[-1]['npc_id'] = 7
            with self.assertRaises(ValueError):
                lab.ordinary_trace(None, data)
            data['steps'][-1].update(first_action=False, first_move=True)
            self.assertEqual(lab.ordinary_trace(None, data)['executions'], [])
            receipt['row']['stage_calls'] = [0]
            with self.assertRaises(ValueError):
                lab.ordinary_trace(None, data)

    def test_motor_repeats_are_per_actor_and_incomplete_data_is_unknown(self):
        events = [dict(event='raid_actor_action', npc_id=4, game_turn=25, action='Pause',
                       reason='execute_action', target=None),
                  dict(event='npc_motor_result', npc_id=4, moves_before=100, moves_after=0),
                  dict(event='raid_trace_repeat', of_event='npc_motor_result', key='motor@4', count=2),
                  dict(event='raid_trace_repeat', of_event='npc_motor_result', key='motor@5', count=3)]
        data = dict(scenario='sighting-bandit', seed=17, faction='hells_raiders', kit='knife_large',
                    steps=walk(0, 0, 0, 0), failures=[], opportunities=3, start_turn=25)
        proc = subprocess.CompletedProcess([], 0, stdout=lab.RESULT + json.dumps(data).encode() + b'\n')
        with patch.object(lab, 'journal', return_value=events):
            result = lab.observe('sighting-bandit', 17, proc, True)
            self.assertEqual(result['status'], 'ok')
            self.assertEqual(len(result['motors']), 2)
            self.assertIsNone(result['actions'][0]['won'])
            del events[2]
            self.assertEqual(lab.observe('sighting-bandit', 17, proc, True)['status'], 'error')

    def test_idle_only_counts_real_opportunities(self):
        rows = walk(*([0] * 10))
        rows[1]['decisions'] = 0
        rows[3]['visible'] = False
        self.assertEqual(lab.metrics(rows)['longest_idle'], 5)
        for condition in (dict(phase='guard'), dict(flight=True), dict(attempted=True),
                          dict(range=1), dict(decisions=0), dict(visible=False)):
            self.assertEqual(lab.metrics(walk(*([0] * 10), **condition))['longest_idle'], 0)

    def test_round_trips_are_distinct_from_a_detour(self):
        self.assertIsNone(lab.metrics(walk(0, 1, 0, 1, 2, 3))['cycle_start'])
        self.assertEqual(lab.metrics(walk(0, 1, 2, 0, 1, 2, 0))['cycle_start'], 1)
        self.assertEqual(lab.metrics(walk(4, 0, 1, 2, 3, 0, 1, 2, 3, 0))['cycle_start'], 2)
        repeated = walk(0, 1, 0, 0, 1, 0)
        self.assertEqual(lab.metrics(repeated)['cycle_start'], 1)
        repeated[2]['phase'] = 'hidden'
        self.assertIsNone(lab.metrics(repeated)['cycle_start'])

    def test_repeated_target_loss_requires_a_stable_stimulus(self):
        rows = walk(0, 1, 2, 3, 4, 5, 6)
        for i in (0, 2, 3, 5):
            rows[i]['target'] = 'player'
        self.assertEqual(lab.metrics(rows)['target_flip_start'], 1)
        rows[1]['visible'] = False
        self.assertIsNone(lab.metrics(rows)['target_flip_start'])

    def test_observation_cannot_hide_a_native_failure(self):
        def read(payload, code=0):
            proc = subprocess.CompletedProcess([], code, stdout=payload)
            return lab.observe('sighting-bandit', 17, proc, None)

        result = dict(scenario='sighting-bandit', seed=17, faction='hells_raiders', kit='test_weapon1',
                      steps=walk(*([0] * 9)), failures=[])
        marker = lab.RESULT + json.dumps(result).encode() + b'\n'
        self.assertEqual(read(marker)['status'], 'finding')
        self.assertEqual(read(marker, 1)['status'], 'error')
        self.assertEqual(read(marker * 2)['status'], 'error')
        self.assertEqual(read(b'')['stage'], 'fixture')
        self.assertEqual(read(b'NPC_LAB_STAGE encounter\n', 1)['stage'], 'encounter')
        self.assertEqual(read(marker.replace(b'"seed": 17', b'"seed": 42'))['status'], 'error')


if __name__ == '__main__':
    unittest.main()
