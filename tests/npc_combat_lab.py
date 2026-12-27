#!/usr/bin/env python3
"""Run seeded native AI cases. Use --quick for local and offscreen play in two fresh worlds."""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import json
import os
import re
from pathlib import Path
import subprocess
import sys
import tempfile

from overmap_ai_seed_campaign import ROOT, NativeRecords, atomic_json, digest, recipe_digest

QUICK = ('stalker', 'overmap')
COMBAT = ('melee-bandit', 'melee-cannibal', 'sighting-bandit', 'sighting-cannibal',
          'blocked', 'lost-ally', 'hold', 'arrival', 'test-item', 'arrival-test-item')
RANGES = tuple(f'range-{group}-{duty}-{distance}' for group in ('bandit', 'cannibal')
               for duty in ('free', 'home') for distance in (4, 6, 7, 8, 9, 10))
CASES = QUICK + COMBAT
SEEDS = (17, 211, 20261216)
RESULT = b'NPC_LAB_RESULT '


# The first arm is the default. Keep the expensive and intentionally red
# acceptance cases opt-in, with a fresh process for every (case, arm, seed).
MAX_NATIVE_OUTPUT = 4 * 1024 * 1024
CITY = ('loaded', 'unloaded', 'split', 'small', 'large', 'save-staging', 'save-assault',
        'save-cleanup', 'save-extraction', 'horde', 'blocked', 'occupied', 'trapped', 'changed',
        'alien', 'refused', 'unready', 'reserve', 'abort', 'exhausted', 'repeat')
NATIVE = {
    'scout-split-reload-v1': ('npc_scout_split_reload', ('staged',), 'SCOUT'),
    'scout-natural-admission-v1': ('npc_scout_natural', ('natural',), 'SCOUT'),
    'directional-exposure-paired-v1': ('npc_directional_exposure', ('paired',), 'EXPOSURE'),
    'npc-cover-position-v1': ('npc_cover_position', ('protected', 'open', 'oblique-north',
                                                     'oblique-south'), 'COVER'),
    'npc-horde-escape-v1': ('npc_horde_escape', ('north', 'south'), 'ESCAPE'),
    'npc-pulp-threat-resume-v1': ('npc_pulp_threat', ('active', 'discovery', 'approach',
                                                     'reload', 'forbidden'), 'PULP'),
    'npc-city-custody-v1': ('npc_city_stock', ('horde', 'refused'), 'CUSTODY'),
    'npc-squad-circle-rally-v1': ('npc_city_local', ('free', 'hold', 'blocked', 'solo', 'post',
                                                        'hold-long'), 'SQUAD'),
    'faction-city-block-v1': ('npc_city_block', ('loaded', 'abort'), 'DISPATCH'),
    'faction-city-clear-30-v1': ('npc_city_clear_30', CITY, 'DISPATCH'),
}


def native_observation(case, arm, seed, proc):
    """Catch owns the verdict. Never promote a missing capability or an aborted fixture."""
    out = proc.stdout
    records = NativeRecords(out)
    result = dict(scenario=case, variant=arm, seed=seed, status='error', stage='fixture',
                  native_exit=proc.returncode, observations=[], failures=[])
    try:
        if len(out) > MAX_NATIVE_OUTPUT:
            raise ValueError('native diagnostic limit exceeded')
        diagnostic = re.search(rb'\b(?:ERROR|DEBUGMSG)\s*:[^\r\n]{0,320}', out)
        if diagnostic or b'Treating result as failure due to error logged' in out:
            detail = diagnostic[0].decode(errors='replace') if diagnostic else 'native error logged'
            raise ValueError(f'native exit {proc.returncode} {detail}')
        seeds = set(re.findall(rb'Randomness seeded to: (\d+)', out))
        if seeds != {str(seed).encode()}:
            raise ValueError('missing or wrong native seed')
        for span in records.rows(b'NPC_', anchored=True):
            if len(result['observations']) >= 32 or span[1] - span[0] > 2048:
                raise ValueError('observation budget exceeded')
            result['observations'].append(records.evidence(span))
        for span in records.rows(b'FAILED:'):
            if len(result['failures']) >= 16:
                raise ValueError('assertion budget exceeded')
            result['failures'].append(records.evidence(span)[:500])
        if proc.returncode < 0:
            raise ValueError(f'native process terminated by signal {-proc.returncode}')
        failures = len(result['failures'])
        # Catch2 exits with the number of failed assertions for this one case.
        # Native INFO logs can share a line with Catch's compact summary.
        passed = re.findall(rb'Passed (\d+) test case with [1-9]\d* assertions?\.', out)
        failed = re.findall(rb'Failed 1 test case, failed (\d+) assertions?\.', out)
        if not ((passed == [b'1'] and not failed and not failures and proc.returncode == 0)
                or (failed == [str(failures).encode()] and failures and not passed
                    and proc.returncode == failures)):
            raise ValueError(f'inconsistent Catch verdict (exit {proc.returncode}, '
                             f'failed lines {failures}, summaries {passed[:2]}/{failed[:2]})')
        marker = NATIVE[case][2]
        rows = result['observations']

        def select(name):
            return [r for r in rows if r.startswith('NPC_' + name + ' ')]

        def one(name):
            matches = select(name)
            if len(matches) != 1:
                raise ValueError(f'missing or duplicate {name} observation')
            return matches[0].split()

        def number(tokens, field):
            found = [v for k, _, v in (t.partition('=') for t in tokens) if k == field]
            if len(found) != 1 or not found[0].isdecimal():
                raise ValueError(f'missing or invalid {field}')
            return int(found[0])

        if marker == 'SCOUT':
            required = ('entry', 'resume', 'resume') if arm == 'staged' else ('entry', 'entry')
            if tuple(row.split()[1] for row in select(marker)) != required:
                raise ValueError('incomplete scout crossing')
            actors = [number(row.split(), 'id') for row in select(marker)]
            if len(set(actors[-2:])) != 2 or (arm == 'staged' and actors[0] not in actors[-2:]):
                raise ValueError('scout identity mismatch')
        elif marker == 'ESCAPE':
            if [r.split()[1:3] for r in select(marker)] != [[f'arm={arm}', f'turn={t}'] for t in (1, 12)]:
                raise ValueError('incomplete escape')
        elif marker == 'EXPOSURE':
            if not {f'seed={seed}', 'trials=128'} <= set(one(marker)):
                raise ValueError('wrong paired trials')
        elif marker == 'DISPATCH':
            if not {f'scenario={case}', f'arm={arm}', f'seed={seed}'} <= set(one('CITY')):
                raise ValueError('wrong city setup')
            dispatch = one(marker)
            requested = 6 if case == 'faction-city-block-v1' else {'small': 12, 'large': 42}.get(arm, 30)
            if number(one('CITY'), 'requested') != requested:
                raise ValueError('wrong workload')
            if number(dispatch, 'dropped') or not number(dispatch, 'considered'):
                raise ValueError('lost transitions or no opportunity')
            if not failures:
                negative = arm in ('unready', 'reserve')
                if negative:
                    if f'arm={arm}' not in one('REFUSAL') or 'job=none' not in dispatch:
                        raise ValueError('unconfirmed refusal')
                else:
                    count = 2 if arm == 'repeat' else 1
                    expected = ['DISPATCH', 'RETURN']
                    if arm == 'repeat':
                        expected.extend(('RECOVERY', 'REDISPATCH', 'RETURN'))
                    stages = [row.split()[0][4:] for row in rows
                              if row.split()[0][4:] in ('DISPATCH', 'RETURN', 'RECOVERY', 'REDISPATCH')]
                    if stages != expected or len(select('PARTY')) != count:
                        raise ValueError('incomplete settlement')
                    stocks = [row.split() for row in select('STOCK') if row.split()[1] in ('dispatch', 'return')]
                    if [row[1] for row in stocks] != ['dispatch', 'return'] * count:
                        raise ValueError('missing stock at dispatch or return')
                    for before, after, outcome in zip(stocks[::2], stocks[1::2], select('RETURN')):
                        fields = outcome.split()
                        owners = ('local', 'retained', 'light', 'group', 'pending')
                        initial = sum(number(before, owner) for owner in owners)
                        final = sum(number(after, owner) for owner in owners)
                        growth = sum(number(fields, term) for term in ('arrivals', 'generated', 'revived'))
                        removed = number(fields, 'departures') + number(fields, 'kills')
                        if (not initial or initial + growth - removed != final
                                or number(before, 'population_budget') != number(after, 'population_budget')):
                            raise ValueError('unreconciled objective stock')
                        if arm not in ('abort', 'exhausted', 'changed', 'trapped') and (
                                final >= initial or number(fields, 'kills') <= number(fields, 'other_kills')
                                or number(after, 'revivable') >= number(before, 'revivable')
                                or number(after, 'pulped') <= number(before, 'pulped')):
                            raise ValueError('no attributable improvement in objective safety')
                    for issue in select('DISPATCH') + select('REDISPATCH'):
                        fields = issue.split()
                        if (not {'job=city_clear', 'selected_lead=1', 'selected_city=1'} <= set(fields)
                                or number(fields, 'dropped') or not number(fields, 'considered')
                                or number(fields, 'participants') != requested):
                            raise ValueError('wrong assignment')
                    for party, outcome in zip(select('PARTY'), select('RETURN')):
                        members = re.findall(r'\bids=((?:[0-9]+,)+)(?: |$)', party)
                        if len(members) != 1:
                            raise ValueError('missing or duplicate party roster')
                        ids = [int(n) for n in members[0][:-1].split(',')]
                        if (len(ids) != requested or len(set(ids)) != requested
                                or number(party.split(), 'leader') not in ids
                                or number(party.split(), 'home') + requested != number(party.split(), 'living')):
                            raise ValueError('inconsistent party roster')
                        if not 0 < number(outcome.split(), 'returned') <= requested:
                            raise ValueError('no surviving party')
        elif f'arm={arm}' not in one(marker):
            raise ValueError('wrong native variant')
        if marker == 'PULP' and arm == 'reload':
            one('PULP_RELOAD')
        unmet = select('UNMET')
        if unmet:
            expected = ('squad_formation' if marker == 'SQUAD' else
                        'city_refusal' if arm in ('unready', 'reserve') else 'city_assignment')
            if (marker not in ('SQUAD', 'DISPATCH') or unmet != ['NPC_UNMET ' + expected]
                    or not failures or 'unmet:' not in result['failures'][-1]):
                raise ValueError('unconfirmed missing capability')
        result.update(stage=marker.lower(), status='unmet' if unmet and failures == 1 else
                      'finding' if failures else 'ok')
    except (ValueError, IndexError) as error:
        result['error'] = str(error) + ' ' + next(iter(result['failures']), '')
    return result


def metrics(steps):
    """Count runs of unproductive opportunities, excluding movement debt and valid holds."""
    idle = longest = 0
    since = idle_start = cycle_start = flip_start = None
    trail, selections = [], []
    previous_phase = None
    for step in steps:
        excluded = (not step['visible'] or step['flight'] or step['attempted']
                    or step['phase'] == 'guard' or min(step['range_before'], step['range']) <= 1)
        if (step['phase'] != previous_phase or excluded
                or (not step['decisions'] and step['before'] != step['after'])):
            idle, trail, selections = 0, [], []
        previous_phase = step['phase']
        if excluded or not step['decisions']:
            continue
        # Ignore repeated samples of one choice and scripted disappearance/return.
        if not selections or selections[-1][1] != step['target']:
            selections.append((step['turn'], step['target']))
            if len(selections) >= 5 and flip_start is None:
                a, b, c, d, e = selections[-5:]
                if a[1] == c[1] == e[1] and b[1] == d[1]:
                    flip_start = a[0]
        if step['before'] == step['after']:
            idle += 1
            if idle == 1:
                since = step['turn']
            if idle > longest:
                longest, idle_start = idle, since
        else:
            idle = 0
            if not trail or trail[-1][1] != step['before']:
                trail = [(step['turn'], step['before'])]
            trail.append((step['turn'], step['after']))
            # Two consecutive laps of a short loop, allowing intervening waits.
            if cycle_start is None:
                positions = [pos for _, pos in trail]
                for period in (2, 3, 4):
                    if (len(trail) >= 2 * period + 1 and
                            positions[-2 * period - 1:-period] == positions[-period - 1:]):
                        cycle_start = trail[-2 * period][0]
                        break
    return dict(id=steps[0]['id'], turns=len(steps), decisions=sum(s['decisions'] for s in steps),
                visible=sum(s['visible'] for s in steps),
                selected=sum(s['target'] != 'none' and s['decisions'] > 0 for s in steps),
                moves=sum(s['before'] != s['after'] for s in steps),
                alarm_turns=sum(s['alarm'] for s in steps),
                first_attempt=next((s['turn'] for s in steps if s['attempted']), None),
                first_contact=next((s['turn'] for s in steps if s['visible'] and s['range'] <= 1
                                    and s['target'] == ('alternative' if s['phase'] == 'alternative'
                                                        else 'player')), None),
                longest_idle=longest, idle_start=idle_start, cycle_start=cycle_start,
                target_flip_start=flip_start)


def journal(path):
    with path.open() as stream:
        for line in stream:
            event = json.loads(line.removeprefix('openclaw_harness_semantic_step: '))
            if event['event'] == 'raid_trace_truncated':
                raise ValueError('native trace truncated')
            yield event


def read_trace(path, start_turn, ids):
    """Keep actual recorder transitions, not every assessment operand or journal event."""
    rows = []
    for event in journal(path):
        if event['event'] != 'raid_actor_action' or event['npc_id'] not in ids:
            continue
        assessment = event.get('avatar_target_assessment') or {}
        rows.append(dict(turn=event['game_turn'] - start_turn + 1, id=event['npc_id'],
                         action=event['action'], reason=event['reason'],
                         target=(event['target'] or {}).get('type'),
                         hostile=assessment.get('hostile'), tile_sight=assessment.get('tile_sight'),
                         creature_sight=assessment.get('creature_sight'),
                         clear=assessment.get('clear_attack_line'), threat=assessment.get('threat'),
                         scaled=assessment.get('scaled_distance'), defensive=assessment.get('defensive'),
                         won=assessment.get('won_comparison'), evaluated=assessment.get('evaluated'),
                         attack_value=assessment.get('attack_value'), priority=assessment.get('priority'),
                         incumbent=assessment.get('incumbent_priority')))
    if not rows:
        raise ValueError('no native decision trace')
    return rows


def motor_results(path, ids):
    """Keep compact repeats separate. Never give an absent action credit for a step."""
    results = []
    for row in journal(path):
        if row['event'] == 'npc_motor_result' and row['npc_id'] in ids:
            results.append({k: v for k, v in row.items() if k != 'run_id'})
        elif (row['event'] == 'raid_trace_repeat' and row['of_event'] == 'npc_motor_result'
              and row['key'] in {f'motor@{i}' for i in ids}):
            results.append({k: v for k, v in row.items() if k != 'run_id'})
    return results


def ordinary_trace(path, data):
    """Join the turn journal and executor to the fixture's observed world changes."""
    turns, executions = [], {}
    first = data['start_turn'] + 1
    last = data.get('end_turn', data['steps'][-1]['turn'])
    service_calls = None
    for event in journal(path):
        if event['event'] == 'turn' and event['owner'] == 'game::do_turn':
            turns.append((event['game_turn'], event['stage']))
        elif event['event'] == 'native_performance_extrema':
            sample = event['individual_max'] or {}
            detail = sample.get('detailed_diagnostic')
            if detail and detail['row']['turn'] == first:
                index = detail['stage_names'].index('overmap_npcs')
                service_calls = detail['row']['stage_calls'][index]
        elif event['event'] == 'raid_actor_action' and event['reason'] == 'execute_action':
            key = (event['game_turn'], event['npc_id'])
            executions.setdefault(key, dict(turn=key[0], id=key[1], action=event['action'],
                                            position_ms=event['position_abs']))
    expected = [(t, part) for t in range(first, last + 1) for part in ('start', 'end')]
    if turns != expected:
        raise ValueError('incomplete ordinary turn journal')
    proof = dict(owner='game::do_turn', first=first, last=last, completed=last - first + 1)
    if data['scenario'] == 'overmap':
        if service_calls != 1:
            raise ValueError('first scheduled overmap service was not recorded exactly once')
        proof.update(first_turn_overmap_calls=service_calls)
        actions = []
        for step in data['steps']:
            if step['first_action'] or step['first_move']:
                action = executions.get((step['turn'], step['id']))
                if step['first_action'] and (not action or action['position_ms'] != step['before_ms']):
                    raise ValueError(f"unconfirmed local action at turn {step['turn']} #{step['id']}")
                # Some subsequent movements bypass execute_action. Preserve the observed
                # displacement without borrowing the previous decision's name.
                if action and action['position_ms'] == step['before_ms']:
                    actions.append(action)
        proof.update(executions=actions)
    return proof


def ordinary_result(data, trace):
    steps = data['steps']
    summary = {k: v for k, v in data.items() if k != 'steps'}
    if data['scenario'] == 'stalker':
        if data['species'] != 'mon_writhing_stalker' or not data['id']:
            raise ValueError('missing native stalker identity')
        summary.update(stage='local', turns=len(steps),
                       phases=list(dict.fromkeys(s['phase'] for s in steps)),
                       observed=sum(s['player_observed'] for s in steps),
                       moves=sum(s['before_ms'] != s['after_ms'] for s in steps),
                       attempts=sum(s['attempts'] for s in steps))
    else:
        ids = list(dict.fromkeys(s['id'] for s in steps))
        if len(ids) != 3:
            raise ValueError('incomplete radio party')
        actors = []
        for actor in ids:
            rows = [s for s in steps if s['id'] == actor]
            remote = [s for s in rows if s['due'] and not s['local_before'] and not s['local_after']
                      and s['from_omt'] != s['to_omt']]
            actors.append(dict(id=actor, offscreen_steps=len(remote),
                               admitted=next((s['turn'] for s in rows if s['local_after']), None),
                               first_action=next((s['turn'] for s in rows if s['first_action']), None),
                               first_move=next((s['turn'] for s in rows if s['first_move']), None)))
        summary.update(stage='travel', actors=actors, turns=data['end_turn'] - data['start_turn'])
    if trace:
        summary.update(steps=steps, journal=ordinary_trace(trace, data))
    return summary


def observe(case, seed, proc, trace):
    records = NativeRecords(proc.stdout)
    gates = [records.evidence(span).split()[-1] for span in records.rows(b'NPC_LAB_GATE ')]
    stages = [records.evidence(span).split()[-1] for span in records.rows(b'NPC_LAB_STAGE ')]
    result = dict(scenario=case, seed=seed, status='error', stage='fixture',
                  native_exit=proc.returncode, gates=gates)
    try:
        start, end = records.single(RESULT)
        data = json.loads(proc.stdout[start + len(RESULT):end])
        if (data['scenario'], data['seed']) != (case, seed) or not data['steps']:
            raise ValueError('wrong or empty native result')
        if case.startswith('arrival') and gates != ['waiting', 'admitted', 'parley', 'released']:
            raise ValueError('incomplete handover')
        steps = data['steps']
        failures = list(data['failures'])
        if (proc.returncode != int(bool(failures))
                or b'Treating result as failure due to error logged' in proc.stdout):
            raise ValueError('unexpected Catch exit')
        if case in QUICK:
            result.update(ordinary_result(data, trace), observations_sha256=recipe_digest(steps),
                          status='finding' if failures else 'ok')
            return result
        ids = list(dict.fromkeys(s['id'] for s in steps))
        if len(ids) != (2 if case.startswith('arrival') or case == 'lost-ally' else 1):
            raise ValueError('incomplete party')
        actors = [metrics([s for s in steps if s['id'] == actor]) for actor in ids]
        result.update(faction=data['faction'], kit=data['kit'], actors=actors,
                      observations_sha256=recipe_digest(steps))
        result.update(work={key: data.get(key) for key in
                            ('speed', 'foe_speed', 'opportunities', 'unpaid', 'routes', 'expanded',
                             'approach', 'reused', 'deferred', 'attacks_evaluated')})
        if trace:
            results = motor_results(trace, ids)
            if not results or sum(r.get('count', 1) for r in results) != data['opportunities']:
                raise ValueError('incomplete motor accounting')
            result.update(steps=steps, actions=read_trace(trace, data['start_turn'], ids),
                          motors=results)
        for actor in actors:
            if actor['longest_idle'] >= 6:
                failures.append(f"#{actor['id']} stationary from t{actor['idle_start']}")
            if actor['cycle_start'] is not None:
                failures.append(f"#{actor['id']} oscillating from t{actor['cycle_start']}")
            if actor['target_flip_start'] is not None:
                failures.append(f"#{actor['id']} switching targets from t{actor['target_flip_start']}")
        result.update(status='finding' if failures else 'ok', stage='local', failures=failures)
    except (OSError, KeyError, IndexError, TypeError, ValueError) as error:
        if stages:
            result['stage'] = stages[-1]
        lines = proc.stdout.decode(errors='replace').splitlines()
        detail = next((line for line in lines if 'failed:' in line.lower() or 'ERROR' in line), '')
        result['error'] = f'{error} {detail[:500]}'.strip()
    return result


def run(binary, case, seed, tracing, arm=None):
    scratch = ROOT / 'build'
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='npc-lab-', dir=scratch) as profile:
        env = dict(PATH=os.defpath, HOME=profile, TMPDIR=profile, CAOL_COMBAT_CASE=case)
        trace = None
        if tracing:
            trace = Path(profile) / 'decisions.jsonl'
            for key in ('RAID_ACTOR_TRACE', 'RUN_ID', 'SEMANTIC_RUN_ID', 'DECISION_TRACE_GROUP_ID'):
                env['OPENCLAW_HARNESS_' + key] = f'lab-{case}-{seed}'
            env['OPENCLAW_HARNESS_SEMANTIC_TRACE_PATH'] = str(trace)
        tag = f'[npc_lab_{case}]' if case in QUICK else '[npc_combat_lab]'
        if case in NATIVE:
            arm = arm or NATIVE[case][1][0]
            tag = f'[{NATIVE[case][0]}]'
            env['CAOL_CITY_VARIANT'] = arm
        command = [str(binary), tag, '--rng-seed', str(seed),
                   '--user-dir', profile, '--drop-world', '--use-colour', 'no',
                   '--reporter', 'compact', '--option_overrides', 'LLM_INTENT_ENABLE:false']
        try:
            if case in NATIVE:
                # The profile owns the spool. Never retain a runaway assertion log in memory.
                with tempfile.TemporaryFile(dir=profile) as output:
                    proc = subprocess.run(command, cwd=ROOT, env=env, stdout=output,
                                          stderr=subprocess.STDOUT, timeout=1200)
                    output.seek(0)
                    proc.stdout = output.read(MAX_NATIVE_OUTPUT + 1)
            else:
                proc = subprocess.run(command, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, timeout=120)
        except (OSError, subprocess.TimeoutExpired) as error:
            result = dict(scenario=case, seed=seed, status='error', stage='fixture', error=str(error))
            if case in NATIVE:
                result.update(variant=arm, native_exit=None)
            return result
        if case in NATIVE:
            return native_observation(case, arm, seed, proc)
        return observe(case, seed, proc, trace)


def describe(record):
    header = f"{record['scenario']} seed={record['seed']} {record['stage']} {record['status']}"
    if 'error' in record:
        variant = f" {record['variant']}" if 'variant' in record else ''
        return f"{header}{variant} {record['error']}"
    if 'variant' in record:
        return f"{header} {record['variant']} " + ' '.join(record['observations'])
    if record['scenario'] == 'stalker':
        return (f"{header} observed={record['observed']}/{record['turns']} "
                f"phases={','.join(record['phases'])} moves={record['moves']} "
                f"attempts={record['attempts']} " + ' '.join(record['failures'])).rstrip()
    if record['scenario'] == 'overmap':
        actors = ' | '.join(f"#{a['id']} admitted={a['admitted']} "
                            f"acted={a['first_action']}" for a in record['actors'])
        return ' '.join([header, f"party_steps={record['offscreen_party_steps']}", actors,
                         *record['failures']])
    actors = ' | '.join(f"#{a['id']} seen={a['visible']}/{a['turns']} selected={a['selected']} "
                        f"moves={a['moves']} idle={a['longest_idle']} "
                        f"attempt={a['first_attempt'] or '-'}" for a in record['actors'])
    return ' '.join([header, actors, *record['failures']])


def describe_turns(record):
    log = record['journal']
    yield f"  {log['owner']} {log['first']}–{log['last']} ({log['completed']} advancing turns)"
    if record['scenario'] == 'stalker':
        previous = None
        for s in record['steps']:
            if previous != s['phase'] or s['before_ms'] != s['after_ms'] or s['attempts']:
                yield f"  t{s['turn']} {s['phase']} {s['before_ms']} -> {s['after_ms']} map squares"
            previous = s['phase']
        return
    yield f"  t{log['first']} overmap_npcs calls={log['first_turn_overmap_calls']}"
    actions = {(a['id'], a['turn']): a['action'] for a in log['executions']}
    lead = record['actors'][0]['id']
    for s in record['steps']:
        if s['id'] != lead:
            continue
        prefix = f"  t{s['turn']} #{lead} {s['owner_before']} -> {s['owner_after']}"
        if s['first_action'] or s['first_move']:
            name = actions.get((lead, s['turn']), 'action unrecorded')
            yield f"{prefix} {name} {s['before_ms']} -> {s['after_ms']} map squares"
        elif s['due']:
            yield (f"{prefix} {s['from_omt']} -> {s['to_omt']} OMT "
                   f"stored={s['stored']} local={s['local_after']}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=Path, default=ROOT / 'build/npc-lab/tests/cata_test')
    cases = parser.add_mutually_exclusive_group()
    cases.add_argument('--scenario', choices=CASES + RANGES + tuple(NATIVE), action='append',
                       help='repeat to select several')
    cases.add_argument('--ranges', action='store_true', help='cross range, faction and home membership')
    cases.add_argument('--quick', action='store_true', help='ordinary stalker and human travel, seed 17')
    cases.add_argument('--combat', action='store_true', help='the original ten combat fixtures')
    parser.add_argument('--variant', help='native acceptance arm or all (default first arm)')
    parser.add_argument('--seed', type=int, action='append', help='nonzero uint32, repeatable')
    parser.add_argument('--jobs', type=int, default=min(4, os.cpu_count() or 1),
                        help='parallel disposable profiles (default up to 4)')
    parser.add_argument('--trace', action='store_true', help='include steps and native decision changes')
    parser.add_argument('--json', metavar='PATH', help='write JSON, or - for stdout')
    args = parser.parse_args()
    binary = args.binary.resolve()
    if not binary.is_file() or not os.access(binary, os.X_OK):
        parser.error(f'build cata_test first or supply --binary (missing {binary})')
    if args.jobs < 1:
        parser.error('jobs must be positive')
    seeds = args.seed or (SEEDS[:1] if args.quick else SEEDS)
    if any(not 0 < seed < 2**32 for seed in seeds):
        parser.error('seed must be a nonzero uint32')
    report = dict(schema=1, binary_sha256=digest(binary), cases=[])
    chosen = args.scenario or (RANGES if args.ranges else QUICK if args.quick else
                               COMBAT if args.combat else CASES)
    plan = []
    for case in chosen:
        if case not in NATIVE:
            if args.variant:
                parser.error('--variant applies to native acceptance cases only')
            arms = (None,)
        else:
            if args.trace:
                parser.error('native acceptance cases use their own bounded observers')
            options = NATIVE[case][1]
            if args.variant and args.variant != 'all' and args.variant not in options:
                parser.error(f'{case} requires one of {options} or all')
            arms = options if args.variant == 'all' else (args.variant or options[0],)
        plan.extend((case, seed, args.trace, arm) for seed in seeds for arm in arms)
    integrated = any(case in NATIVE for case in chosen)
    workers = min(args.jobs, 2) if integrated else args.jobs
    with ThreadPoolExecutor(max_workers=workers) as pool:
        for record in pool.map(lambda pair: run(binary, *pair), plan):
            report['cases'].append(record)
            print(describe(record), file=sys.stderr, flush=True)
            if args.trace and not args.json:
                if 'journal' in record:
                    for line in describe_turns(record):
                        print(line, file=sys.stderr)
                for row in record.get('actions', []):
                    print(f"  t{row['turn']} #{row['id']} {row['action']} target={row['target']} "
                          f"priority={row['priority']} incumbent={row['incumbent']}", file=sys.stderr)
    if digest(binary) != report['binary_sha256']:
        parser.error('cata_test changed during the run, rebuild and retry')
    counts = Counter(r['status'] for r in report['cases'])
    statuses = ('ok', 'finding', 'unmet', 'error') if integrated else ('ok', 'finding', 'error')
    report['counts'] = {key: counts[key] for key in statuses}
    unmet = f"{counts['unmet']} unmet, " if integrated else ''
    print(f"{counts['ok']} ok, {counts['finding']} findings, {unmet}{counts['error']} errors",
          file=sys.stderr)
    if args.json == '-':
        print(json.dumps(report, sort_keys=True))
    elif args.json:
        atomic_json(args.json, report)
    return 2 if counts['error'] else 1 if counts['finding'] or counts['unmet'] else 0


if __name__ == '__main__':
    sys.exit(main())
