#!/usr/bin/env python3
"""Fresh-process seeded campaigns; see --help for campaign operations.

The lock is inherited by the native child. If the runner dies, another runner
cannot retry until that child exits. A claimed attempt without a result is
incomplete and is retried only after the lock can be acquired.

For a resumable serial suite use "batch RUN --binary tests/cata_test --plan plan.json".
The plan is a JSON list of {scenario, setup_seeds, game_seeds} objects. Each
scenario gets its own directory, so an incomplete route leaves others runnable.
Use "replay RUN/route-0 0 REPLAY" then "run REPLAY" to retry an exact recipe.
"status" reports both verified outcomes and native events observed before failure.
A mixed or stalker journey needs --world /path/to/McWilliams at init, or a world
field in its plan entry. Supply an unpacked test fixture. Setup seeds 0 and 1
select zero and four additional inactive residents for mixed-journey-v1.
mixed-night-v1 uses the four-member party with no extra inactive residents.
For stalker-handoff-v1 supply the slot 11 test fixture and game seed 124.
Batch --replay-failures checks one example per distinct failure group per route
in a separate, resumable execution. Replays never increase the fresh seed count.
"""
import argparse
import hashlib
import io
import mmap
from collections import Counter
from contextlib import contextmanager
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parent.parent
SCENARIO = 'first-sight-v1'
JOURNEY = 'scout-journey-v1'
CROSSING = 'scout-split-reversal-v1'
CUSTODY = 'bandit-payment-custody-v1'
CUSTODY_AUTH = 'bandit-payment-authenticated-v1'
BROOD = 'migo-earned-brood-v1'
BROOD_RELOAD = 'migo-earned-brood-reload-v1'
BROOD_SCENARIOS = (BROOD, BROOD_RELOAD)
MIXED = 'mixed-journey-v1'
NIGHT = 'mixed-night-v1'
STALKER = 'stalker-handoff-v1'
BUBBLE = {f'bubble-{name}-v1': f'bubble_{name}'
          for name in ('edge', 'long', 'radio', 'interrupt', 'night')}
BUBBLE_NIGHT = 'bubble-night-v1'
WORLD_SCENARIOS = (MIXED, NIGHT, STALKER, BUBBLE_NIGHT)
FINITE = 'cannibal-finite-return-v1'
SMOKE = 'migo-smoke-return-v1'
SCENARIOS = (SCENARIO, JOURNEY, CROSSING, CUSTODY, CUSTODY_AUTH, *BROOD_SCENARIOS, FINITE, SMOKE, *WORLD_SCENARIOS,
             *(s for s in BUBBLE if s != BUBBLE_NIGHT))
FINITE_INPUT = 'tests/data/r067_retained_survivor_11371.json'
FINITE_EVENTS = ('arrival', 'claim', 'return', 'settlement', 'reload')
SMOKE_EVENTS = ('receipt', 'world_reload', 'boundary')
STALKER_EVENTS = ('local', 'offload', 'serviced', 'restored', 'advanced')
NIGHT_EVENTS = ('rally', 'paid', 'services', 'approach')
MIXED_EVENTS = ('split', 'partner_step', 'contact', 'native_demand')
BROOD_TEST = 'seed campaign migo loaded unloaded frozen active clock'
CROSSING_TEST = 'structural staged arrival leaves the distant peer on shared travel'
CROSSING_SECTION = 'player leaves and the staged scout resumes distant travel'
TEST = 'seed campaign first sight pilot'


TEST_FILTERS = {
    **{scenario: f'[{tag}]' for scenario, tag in BUBBLE.items()},
    SCENARIO: TEST, CROSSING: CROSSING_TEST,
    JOURNEY: 'seed campaign connected scout journey',
    CUSTODY: 'seed campaign bandit payment custody journey',
    CUSTODY_AUTH: 'seed campaign bandit payment custody journey',
    BROOD: BROOD_TEST, BROOD_RELOAD: BROOD_TEST,
    FINITE: 'retained physical party uses the native motor before cargo and after return transition',
    SMOKE: 'migo_real_signal_receiver_and_map_spawn_share_saved_residents',
    STALKER: '[stalker_handoff_journey]',
    MIXED: '[mixed_faction_journey]', NIGHT: '[mixed_night_journey]',
}


def bubble_inputs(scenario):
    files = [f'tests/{BUBBLE[scenario]}.inc']
    if scenario == 'bubble-edge-v1':
        files.append('tests/data/r067_light_watch_boundary_8703.json')
    if scenario == 'bubble-interrupt-v1':
        files.append('tests/data/r067_pair_cohesion_5556981.json')
    return {path: digest(ROOT / path) for path in files}


def fixture_source(scenario):
    if scenario == 'bubble-radio-v1':
        return 'tests/bandit_live_world_natural_test.cpp'
    if scenario == BUBBLE_NIGHT:
        return 'tests/mixed_faction_journey_test.cpp'
    if scenario in BROOD_SCENARIOS:
        return 'tests/migo_campaign_active_clock_test.cpp'
    if scenario == STALKER:
        return 'tests/stalker_handoff_journey_test.cpp'
    if scenario in (MIXED, NIGHT):
        return 'tests/mixed_faction_journey_test.cpp'
    return {SCENARIO: 'tests/overmap_ai_seed_campaign_test.cpp',
            SMOKE: 'tests/migo_tower_test.cpp'}.get(scenario, 'tests/bandit_live_world_test.cpp')


def digest(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def recipe_digest(recipe):
    return hashlib.sha256(json.dumps(recipe, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def tree_digest(root):
    """Hash runtime content including symlink targets in projected build trees."""
    h = hashlib.sha256()

    def visit(directory, ancestors):
        resolved = directory.resolve(strict=True)
        if resolved in ancestors:
            raise ValueError(f'cyclic data directory: {directory}')
        for path in sorted(directory.iterdir()):
            name = path.relative_to(root).as_posix().encode()
            if path.is_symlink():
                h.update(b'L' + len(name).to_bytes(4, 'big') + name + os.readlink(path).encode() + b'\0')
                path.resolve(strict=True)
            if path.is_dir():
                visit(path, ancestors | {resolved})
            elif path.is_file():
                h.update(b'F' + len(name).to_bytes(4, 'big') + name + bytes.fromhex(digest(path)))

    visit(root, set())
    return h.hexdigest()


def data_digest():
    return tree_digest(ROOT / 'data')


def fixture_digest(world):
    """Match the original McWilliams fixture digest, without traversing links."""
    if world.is_symlink() or not (world / 'dimension_data.gsav').is_file():
        raise ValueError('supply an unpacked McWilliams fixture directory')
    h = hashlib.sha256()
    for path in sorted(world.rglob('*')):
        if path.is_symlink():
            raise ValueError('fixture links must be resolved before use')
        if path.is_file():
            name = path.relative_to(world).as_posix().encode()
            h.update(len(name).to_bytes(8, 'big'))
            h.update(name)
            with path.open('rb') as stream:
                for block in iter(lambda: stream.read(1024 * 1024), b''):
                    h.update(block)
    return h.hexdigest()


def resolve(seed, game_seed, scenario=SCENARIO):
    if not (0 <= seed < 2**64 and 0 < game_seed < 2**32):
        raise ValueError('setup seed must be uint64; game seed must be nonzero uint32')
    if scenario in BUBBLE:
        if scenario == 'bubble-edge-v1':
            flat = bool(seed & 8192)
            geometry = seed & ~8192
            if (geometry >= 6144 or (geometry & 1024 and geometry & 15) or
                    (geometry >= 2048 and not geometry & 192) or
                    (flat and geometry not in (128, 2176, 4224))):
                raise ValueError('unsupported edge geometry')
            setup = dict(side=('E', 'W', 'S', 'N', 'SE', 'NE', 'SW', 'NW')[seed & 7],
                         motion=('still', 'parallel', 'toward-first', 'away-first')[seed >> 6 & 3],
                         translated=bool(seed & 8), via_at_party=bool(seed & 16), inset=bool(seed & 32),
                         reload=bool(seed & 256), cannibal=bool(seed & 512), reported=bool(seed & 1024))
            if geometry >= 2048:
                setup['steps'] = 2 if geometry & 2048 else 4
            if flat:
                setup['flat_lane'] = True
        else:
            if seed >= (4 if scenario == BUBBLE_NIGHT else 8):
                raise ValueError('unsupported bubble journey')
            setup = dict(motion='walk' if seed & 1 else 'still', reload=bool(seed & 2))
            if scenario != BUBBLE_NIGHT:
                key = {'bubble-long-v1': 'cannibal', 'bubble-radio-v1': 'solo',
                       'bubble-interrupt-v1': 'casualty'}[scenario]
                setup[key] = bool(seed & 4)
        return {'scenario': scenario, 'setup_seed': seed, 'game_seed': game_seed,
                'setup_rng': 'bubble-bits-v1', 'setup': setup,
                'initial_world': 'McWilliams' if scenario == BUBBLE_NIGHT else 'disposable test world',
                'events': [{'transition': BUBBLE[scenario], 'predicate': 'native journey assertions',
                            'action': 'observe'}]}
    if scenario in (FINITE, SMOKE, *WORLD_SCENARIOS):
        names, setup = {
            FINITE: (FINITE_EVENTS, {'checkpoint': FINITE_INPUT, 'actor': 6}),
            SMOKE: (SMOKE_EVENTS, {'roster': 'generated', 'recloak_after_contact': True}),
            STALKER: (STALKER_EVENTS, {'slot': 11, 'reverse_after_services': 3}),
            NIGHT: (NIGHT_EVENTS + ('departure',), {'bandits': 4, 'cannibals': 2, 'inactive': 0}),
            MIXED: (MIXED_EVENTS, {'bandits': 2, 'cannibals': 2, 'inactive': 4 * (seed & 1)}),
        }[scenario]
        return {'scenario': scenario, 'setup_seed': seed, 'game_seed': game_seed,
                'setup_rng': 'low-bit-v1' if scenario == MIXED else 'fixed-fixture-v1',
                'setup': setup, 'initial_world': 'McWilliams' if scenario in WORLD_SCENARIOS else 'disposable test world',
                'events': [{'transition': name, 'predicate': 'native fixture milestone', 'action': 'observe'}
                           for name in names]}
    if scenario in BROOD_SCENARIOS:
        names = ['earned_active_time'] + (['world_reload'] if scenario == BROOD_RELOAD else []) + ['birth_placement']
        return {'scenario': scenario, 'setup_seed': seed, 'game_seed': game_seed,
                'setup_rng': 'fixed-fixture-v1',
                'setup': {'source': 'one pod and resident', 'execution': 'direct native service calls',
                          'observer': 'explicit avatar relocation'},
                'initial_world': 'fresh native test world', 'mods': ['dda', 'test_data'], 'options': {},
                'events': [{'transition': name, 'predicate': 'verified native observation', 'action': 'observe'} for name in names]}
    if scenario in (CUSTODY, CUSTODY_AUTH):
        return {'scenario': scenario, 'setup_seed': seed, 'game_seed': game_seed,
                'setup_rng': 'fixed-fixture-v1',
                'setup': {'faction': 'bandit', 'physical_item': 'knife_combat',
                          'approach': 'declared fixture report and approach',
                          'observer_action': 'move player away after payment',
                          'opportunity_setup': 'declared seven-member roster, alert lead, opportunity and production claim before payment' if scenario == CUSTODY_AUTH else 'not supplied'},
                'initial_world': 'fresh native test world', 'mods': ['dda', 'test_data'],
                'options': {'LLM_INTENT_ENABLE': 'false'},
                'events': [{'transition': 'physical_payment', 'predicate': 'source item in home stash', 'action': 'trade'},
                           {'transition': 'authenticated_return', 'predicate': 'same operation and generation settled paid', 'action': 'observe'},
                           {'transition': 'once_only_credit', 'predicate': 'settlement credit and repeat service checked', 'action': 'observe'},
                           {'transition': 'next_decision', 'predicate': 'post-settlement cooldown observed', 'action': 'observe'}]}
    if scenario == CROSSING:
        return {'scenario': CROSSING, 'setup_seed': seed, 'game_seed': game_seed,
                'setup_rng': 'fixed-fixture-v1',
                'setup': {'faction': 'bandit', 'initial_split': 'fixture relocates first scout along selected route'},
                'initial_world': 'fresh native test world', 'mods': ['dda', 'test_data'],
                'options': {'NO_NPC_FOOD': 'true', 'LLM_INTENT_ENABLE': 'false'},
                'initial_time': 'start of cataclysm, fixture sets daytime',
                'events': [{'transition': 'one_member_staged', 'predicate': 'exactly one original member staged', 'action': 'observe'},
                           {'transition': 'player_departure', 'predicate': 'one member staged', 'action': 'move player away'},
                           {'transition': 'resumed_travel', 'predicate': 'lease released and production travel commits', 'action': 'observe'}]}
    if scenario == JOURNEY:
        bits = hashlib.sha256(b'scout-journey-v1:' + str(seed).encode('ascii')).digest()[0]
        return {'scenario': JOURNEY, 'setup_seed': seed, 'game_seed': game_seed,
                'setup_rng': 'sha256-first-byte-bits-v1',
                'setup': {'cannibal': bits & 1, 'acquire': (bits >> 1) & 1},
                'initial_world': 'fresh native test world; fixture creates camp and signal',
                'mods': ['dda', 'test_data'], 'options': {'NO_NPC_FOOD': 'true', 'LLM_INTENT_ENABLE': 'false'},
                'initial_time': 'start of cataclysm, fixture sets daytime',
                'events': [{'transition': 'watch_arrival', 'predicate': 'both scouts reach selected watch', 'action': 'observe'},
                           {'transition': 'departure', 'predicate': 'acquire setup and watching', 'action': 'leave source during watch'},
                           {'transition': 'physical_return', 'predicate': 'committed physical return event', 'action': 'complete return'}]}
    if scenario != SCENARIO:
        raise ValueError('unknown scenario')
    # SHA-256 and the exact byte encoding are part of the scenario revision.
    rolling = hashlib.sha256(b'first-sight-v1:' + str(seed).encode('ascii')).digest()[0] & 1
    return {'scenario': SCENARIO, 'setup_seed': seed, 'game_seed': game_seed,
            'setup_rng': 'sha256-first-byte-low-bit-v1', 'setup': {'rolling': rolling},
            'initial_world': 'none (nogame fixture)', 'mods': {'selected': ['dda', 'test_data'], 'loaded': []}, 'options': {},
            'initial_time': 'not initialized (nogame fixture)',
            'events': [{'transition': 'first_sight_decision', 'predicate': 'player or follower',
                        'action': 'evaluate first-sight parley'},
                       {'transition': 'unreachable_control', 'predicate': 'never', 'action': 'none'}]}


def atomic_json(path, obj):
    path = Path(path)
    fd, name = tempfile.mkstemp(prefix='.write-', dir=path.parent)
    try:
        with os.fdopen(fd, 'w') as f:
            json.dump(obj, f, sort_keys=True, indent=2)
            f.write('\n')
            f.flush()
            os.fsync(f.fileno())
        os.replace(name, path)
        d = os.open(path.parent, os.O_RDONLY)
        try:
            os.fsync(d)
        finally:
            os.close(d)
    finally:
        if os.path.exists(name):
            os.unlink(name)


def acquire(directory):
    # Native launch needs an inherited POSIX lock. Read-only reporting and
    # the observation parsers can also be used from Windows.
    if os.name != 'posix':
        raise RuntimeError('campaign writers require POSIX inherited locks')
    import fcntl
    directory.mkdir(parents=True, exist_ok=True)
    lock = open(directory / 'writer.lock', 'a+')
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        lock.close()
        raise RuntimeError('campaign or its native child still owns the writer lock')
    return lock


def latest_milestones(attempt):
    """Report one launch per recipe without awarding completion for a recovered marker."""
    if 'result' in attempt:
        return attempt['result'].get('observed_milestones', {})
    for source in ('native_outputs', 'native_milestones'):
        for record in reversed(attempt.get(source, [])):
            if record['launch'] == attempt.get('launches'):
                return record.get('observed_milestones', {})
    return {}


def coverage(state):
    done = [a for a in state['attempts'] if a['status'] == 'completed']
    family = state['attempts'][0]['recipe']['scenario']
    result = {'attempted': sum(a['status'] != 'pending' for a in state['attempts']),
              'completed': len(done), 'distinct_setups': len({json.dumps(a['recipe']['setup'], sort_keys=True) for a in done}),
              'family': family, 'transitions': {}}
    for event in state['attempts'][0]['recipe']['events']:
        transition = event['transition']
        events = [e for a in done for e in a['result']['events'] if e['transition'] == transition]
        result['transitions'][transition] = {'reached': sum(e['reached'] for e in events),
                                             'missed': sum(not e['reached'] for e in events)}
    groups = {}
    for a in done:
        failure = a['result'].get('first_failure')
        if failure:
            key = json.dumps(failure['group'], sort_keys=True, separators=(',', ':'))
            groups.setdefault(key, {'key': failure['group'], 'attempt_ids': [], 'setup_ids': []})
            groups[key]['attempt_ids'].append(a['id'])
            groups[key]['setup_ids'].append(a['recipe']['setup_seed'])
    result['failure_groups'] = list(groups.values())
    result['planned'] = len(state['attempts'])
    result['distinct_game_seeds'] = len({a['recipe']['game_seed'] for a in done})
    result['outcomes'] = dict(Counter(a['result']['outcome'] for a in done))
    result['observed_milestones'] = dict(Counter(
        name for a in state['attempts'] for name, occurred in latest_milestones(a).items() if occurred))
    result['native_wall_seconds'] = round(sum(a.get('native_wall_seconds', 0) for a in state['attempts']), 3)
    # Native diagnostic groups are leads, separate from gameplay invariant failures.
    diagnostics = {}
    for attempt in state['attempts']:
        for output in attempt.get('native_outputs', []):
            if output.get('exit') in (None, 0):
                continue
            error = output.get('first_reported_error') or {}
            text = error.get('detail', error).get('text', '')
            source = re.search(r'[\w./-]+\.(?:cpp|h):\d+', text)
            key = (error.get('kind', 'native_exit'), source[0] if source else text, output['exit'])
            group = diagnostics.setdefault(key, {'kind': key[0], 'source': key[1],
                                                'exit': key[2], 'launches': []})
            group['launches'].append({'attempt_id': attempt['id'], 'game_seed': attempt['recipe']['game_seed'],
                                      'launch': output['launch'], 'path': output['path']})
    result['native_diagnostics'] = list(diagnostics.values())
    return result


def initialize(directory, binary, setup_seeds, game_seeds, scenario=SCENARIO, failure_control='none', world=None):
    if (world is not None) != (scenario in WORLD_SCENARIOS):
        raise ValueError('supply --world exactly for the saved-world journeys')
    extra = {}
    if world is not None:
        world = Path(world).absolute()
        if world.resolve() == directory.resolve() or world.resolve() in directory.resolve().parents or directory.resolve() in world.resolve().parents:
            raise ValueError('fixture and campaign directories must be disjoint')
        extra.update(world=str(world), world_sha256=fixture_digest(world))
    if scenario == FINITE:
        extra['checkpoint_sha256'] = digest(ROOT / FINITE_INPUT)
    if scenario in BUBBLE:
        extra['bubble_inputs'] = bubble_inputs(scenario)
    lock = acquire(directory)
    with lock:
        path = directory / 'campaign.json'
        if path.exists():
            raise RuntimeError('campaign already exists')
        binary = binary.resolve(strict=True)
        controls = failure_control if isinstance(failure_control, list) else [failure_control] * len(setup_seeds)
        if len(controls) != len(setup_seeds):
            raise ValueError('supply one failure control per attempt')
        if any(control != 'none' for control in controls) and scenario != JOURNEY:
            raise ValueError('failure controls require the scout journey scenario')
        attempts = []
        for i, (setup, game) in enumerate(zip(setup_seeds, game_seeds)):
            recipe = resolve(setup, game, scenario)
            if scenario == JOURNEY:
                recipe['reporting_control'] = controls[i]
            attempts.append({'id': i, 'status': 'pending', 'recipe': recipe, 'recipe_sha256': recipe_digest(recipe)})
        if not attempts or len(setup_seeds) != len(game_seeds):
            raise ValueError('supply equally many setup and game seeds')
        commit = None
        dirty_hash = None
        if (ROOT / '.git').exists():
            commit = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
            dirty = subprocess.check_output(['git', 'diff', '--binary', 'HEAD', '--', 'src', fixture_source(scenario)], cwd=ROOT)
            dirty_hash = hashlib.sha256(dirty).hexdigest()
        elif (ROOT / 'src').is_dir():
            extra['source_view_sha256'] = tree_digest(ROOT / 'src')
        atomic_json(path, {**extra, 'version': 1, 'source_root': str(ROOT),
                           'checkout_commit': commit, 'checkout_dirty_sha256': dirty_hash,
                           'runner_sha256': digest(Path(__file__)), 'binary': str(binary), 'binary_sha256': digest(binary),
                           'native_source_sha256': digest(ROOT / fixture_source(scenario)),
                           'native_source_scope': 'working-checkout-only',
                           'compiled_fixture_sha256': None,
                           'data_identity': data_digest() if scenario != SCENARIO else 'nogame listener skips init_global_game_state; no game data loaded', 'attempts': attempts})


def replay(source, attempt_id, destination):
    state = json.loads((source / 'campaign.json').read_text())
    attempt = next((a for a in state['attempts'] if a['id'] == attempt_id), None)
    if attempt is None:
        raise ValueError('attempt not found')
    if state.get('world'):
        world = Path(state['world']).resolve()
        target = destination.resolve()
        if target == world or target in world.parents or world in target.parents:
            raise ValueError('fixture and campaign directories must be disjoint')
    lock = acquire(destination)
    with lock:
        path = destination / 'campaign.json'
        if path.exists():
            raise RuntimeError('campaign already exists')
        if attempt.get('recipe_sha256') and attempt['recipe_sha256'] != recipe_digest(attempt['recipe']):
            raise RuntimeError('recorded recipe changed')
        state['attempts'] = [{'id': 0, 'status': 'pending', 'recipe': attempt['recipe'],
                              'recipe_sha256': recipe_digest(attempt['recipe'])}]
        atomic_json(path, state)


def journey_invariant_result(recipe, observation):
    """Evaluate the native final summary, optionally injecting a labelled reporting control.

    These controls alter a disposable copy, never the native game or its output.
    Earlier fixture-internal failures remain incomplete, not attributed here.
    """
    actual = dict(observation)
    observed = dict(actual)
    control = recipe.get('reporting_control', 'none')
    if control == 'return_before_watch':
        observed['return_minute'] = observed['watch_minute'] - 1
    elif control == 'missing_physical_return':
        observed['physical_returns'] = 0
    elif control != 'none':
        raise ValueError('unknown reporting control')
    checks = [
        ('watch_reached', observed['watch_minute'] >= 0, 'watch_minute', 'nonnegative'),
        ('departure_matches_schedule', observed['departure_fired'] == recipe['setup']['acquire'],
         'departure_fired', recipe['setup']['acquire']),
        ('return_after_watch', observed['return_minute'] >= observed['watch_minute'],
         'return_minute', 'at or after watch_minute'),
        ('return_generation_matches', observed['generation'] > 0 and
         observed['return_generation'] == observed['generation'], 'return_generation', 'active generation'),
        ('physical_return_committed', observed['physical_returns'] > 0, 'physical_returns', 'positive'),
    ]
    passed = []
    first = None
    for invariant, valid, field, expected in checks:
        if not valid:
            first = {'invariant': invariant,
                     'boundary': 'fixture CAMPAIGN_JOURNEY final summary after finish_return',
                     'last_valid': {'checked_invariants': passed.copy(), 'native_summary': actual},
                     'first_invalid': {'field': field, 'value': observed[field], 'expected': expected,
                                       'evaluated_summary': observed},
                     'group': {'invariant': invariant,
                               'faction': 'cannibal' if recipe['setup']['cannibal'] else 'bandit',
                               'phase': 'return_summary', 'owner': 'not observed',
                               'acquire': recipe['setup']['acquire']},
                     'classification': 'test_control' if control != 'none' else 'invariant_contradiction'}
            break
        passed.append(invariant)
    return {'native_summary': actual, 'evaluated_summary': observed, 'control': control,
            'first_failure': first,
            'executed_actions': ['reach_watch'] + (['depart_during_watch'] if actual['departure_fired'] else []) +
                                ['complete_watch', 'finish_return'],
            'observation_boundary': 'fixture CAMPAIGN_JOURNEY final summary after finish_return'}


def crossing_stream(path, run_id):
    """Match the native probe's 64-event window. Fail closed on loss or a mixed launch."""
    events = []
    with path.open('rb') as stream:
        while True:
            row = stream.readline(65537)
            if not row:
                return events
            if len(events) == 64 or len(row) > 65536:
                raise ValueError('crossing event budget exceeded')
            event = json.loads(row)
            if (not isinstance(event, dict) or event.get('run_id') != run_id
                    or type(event.get('sequence')) is not int
                    or event['sequence'] != len(events) + 1):
                raise ValueError('foreign or discontinuous crossing stream')
            events.append(event)


def crossing_observation(output, events):
    """Require actual successful Catch assertions and run-bound production events."""
    records = output if isinstance(output, NativeRecords) else NativeRecords(output)

    def line_containing(fragment):
        for span in records.rows(b'PASSED:'):
            if records.data.find(fragment.encode(), *span) != -1:
                return span
        raise ValueError('missing successful assertion: ' + fragment)
    ids_line = line_containing('outing.member_ids == party_ids')
    ids_match = records.search(ids_line, rb'for: \{\s*(\d{1,20}),\s*(\d{1,20})\s*\}')
    if not ids_match:
        raise ValueError('original member IDs unavailable')
    ids = [int(ids_match.group(1)), int(ids_match.group(2))]
    staged_line = line_containing('structural_admission.staged.size() == 1')
    id_line = line_containing('structural_admission.staged.front().npc_id == first->getID()')
    staged = records.search(id_line, rb'for: (\d{1,20}) == (\d{1,20})')
    lease = line_containing('lease.owner == "admission"')
    lease_info = records.search(lease, rb'minute=(\d{1,20}) phase=([A-Za-z_]+) owner=([A-Za-z_]+) epoch=(\d{1,20}).*native id=(\d{1,20}) at=(\(-?\d+,\s*-?\d+,\s*-?\d+\))')
    work_line = line_containing('serviced_active_turns == journey.site().active_outing.activation.active_turns')
    work = records.search(work_line, rb'for: (\d{1,20}) .*? == (\d{1,20})')
    line_containing('structural_admission_lease_matches( camp, id')
    line_containing('!(first->get_bandit_live_world_projection_lease().present)')
    reversal = line_containing('first->pos_abs() == departure_position')
    movement = line_containing('first->pos_abs() != departure_position')
    position = records.search(movement, rb'for: (\(-?\d+,\s*-?\d+,\s*-?\d+\)) != (\(-?\d+,\s*-?\d+,\s*-?\d+\))')
    if not (staged and lease_info and work and position and int(staged.group(1)) == ids[0] == int(staged.group(2)) == int(lease_info.group(5))):
        raise ValueError('cannot bind the staged member and its boundary')
    departure = records.search(reversal, rb'for: (\(-?\d+,\s*-?\d+,\s*-?\d+\)) == ')
    if (ids[0] == ids[1] or not departure or departure[1] != position[2] or position[1] == position[2]
            or int(work[1]) <= 0 or int(work[1]) != int(work[2])
            or not staged_line[0] < reversal[0] < work_line[0] < movement[0]):
        raise ValueError('inconsistent crossing custody, credit or displacement')
    minute = int(lease_info[1])
    dispatches = [e for e in events if e.get('transition') == 'active_sortie_dispatch'
                  and e.get('outcome') == 'committed' and e.get('actor_ids') == ids]
    if len(dispatches) != 1:
        raise ValueError('missing or ambiguous committed crossing dispatch')
    dispatch = dispatches[0]
    keys = ('run_id', 'site_id', 'operation_id', 'generation', 'handoff_epoch')
    if (not all(dispatch.get(k) for k in keys[:-1]) or dispatch.get('handoff_epoch') != int(lease_info[4])
            or dispatch.get('simulation_owner') != lease_info[3].decode()
            or dispatch.get('game_minutes', minute) >= minute):
        raise ValueError('unbound crossing dispatch')
    selected = [e for e in events if all(e.get(k) == dispatch[k] for k in keys)
                and e.get('sequence', 0) > dispatch['sequence']]
    initial_prepares = [next((e for e in selected if e.get('transition') == 'scout_travel_prepare'
                              and e.get('outcome') == 'prepared' and e.get('actor_ids') == [member]
                              and dispatch['game_minutes'] <= e.get('game_minutes', -1) < minute), None)
                        for member in ids]
    peer, resumed = (next((e for e in selected if e.get('transition') == 'scout_motor_service'
                           and e.get('actor_ids') == [member] and e.get('game_minutes', -1) >= minute
                           and e.get('outcome') == 'shared_travel_committed'), None)
                     for member in reversed(ids))
    if not (all(initial_prepares) and peer and resumed):
        raise ValueError('run-bound dispatch or actual member movement missing')

    def travel(event):
        step = re.search(r'\bbefore=(\(-?\d+,-?\d+,-?\d+\)) after=(\(-?\d+,-?\d+,-?\d+\)) moved=1\b',
                         event.get('reason', ''))
        if not step or step[1] == step[2]:
            raise ValueError('missing physical crossing displacement')
        return step.groups()

    travel(peer)
    if (travel(resumed) != (position[2].decode(), position[1].decode())
            or lease_info[6] != departure[1]
            or not max(e['sequence'] for e in initial_prepares) < peer['sequence'] < resumed['sequence']
            or peer['game_minutes'] > resumed['game_minutes']):
        raise ValueError('crossing event order or movement disagrees with native assertions')
    return {'member_ids': ids, 'staged_id': ids[0], 'stage_minute': int(lease_info.group(1)),
            'phase': lease_info.group(2).decode(), 'owner': lease_info.group(3).decode(), 'epoch': int(lease_info.group(4)),
            'admission_position': lease_info.group(6).decode(), 'admission_lease': 'matched admission',
            'after_departure_lease': 'absent', 'serviced_active_turns': int(work.group(1)),
            'active_turns': int(work.group(2)), 'resume_from': position.group(2).decode(), 'resume_to': position.group(1).decode(),
            'setup_intervention': 'fixture relocates first scout along selected route',
            'assertion_evidence': [records.evidence(s) for s in (staged_line, id_line, lease, reversal, work_line, movement)],
            'production_events': [dispatch, *initial_prepares, peer, resumed]}


def brood_observation(output, reload_requested, milestones):
    phases = set()
    previous = None
    failure = None
    samples = []
    observed_rows = 0
    for span in output.rows(b'MIGO_CLOCK '):
        observed_rows += 1
        if not output.retained:
            samples.append(output.evidence(span))
        if failure is not None:
            continue
        # Adoption/service samples also carry the previous elapsed clock.
        phase_match = output.search(span, rb'\sphase=(loaded|active_unloaded|frozen|loaded_again)(?:\s|$)')
        phase = phase_match[1].decode() if phase_match else None
        if phase is not None:
            phases.add(phase)
        elif not output.search(span, rb'\sphase=\S'):
            raise ValueError('missing clock phase')

        def number(name):
            field = output.search(span, rb'\s' + name + rb'=(-?\d{1,20})(?:\s|$)')
            if not field:
                raise ValueError('missing clock field ' + name.decode())
            return int(field[1])

        elapsed = number(b'elapsed')
        if previous is not None and phase == 'active_unloaded':
            delta = number(b'delta')
            if delta > 0 and elapsed - previous != delta:
                failure = {'group': {'invariant': 'active_unloaded_clock'},
                           'phase': phase, 'step': number(b'step'), 'world_turn': number(b'world'),
                           'production_delta': elapsed - previous, 'activity_delta': delta}
        previous = elapsed
    if not failure:
        if len(phases) != 4:
            raise ValueError('missing clock phase')
        if not milestones['earned_active_time']:
            raise ValueError('missing earned birth')
        if reload_requested and not milestones['world_reload']:
            raise ValueError('missing requested reload event')
        if not milestones['birth_placement']:
            raise ValueError('missing physical placement')
    result = {'first_failure': failure, 'clock_samples': observed_rows,
              'scope': 'direct native services and explicit avatar relocation; not full simulation turns'}
    if not output.retained:
        result.update(samples=samples,
                      cycle=[output.evidence(s) for s in output.rows(b'MIGO_CYCLE ')],
                      reload=[output.evidence(s) for s in output.rows(b'MIGO_RELOAD ')])
    return result


def observed_brood_milestones(output):
    """Record native markers independently of the test verdict or parser completeness."""
    cycles = [line[line.index('MIGO_CYCLE '):] for line in output.splitlines()
              if 'MIGO_CYCLE ' in line]
    def contains(line, **values):
        fields = dict(token.split('=', 1) for token in line.split()[1:] if '=' in token)
        return all(fields.get(key) == value for key, value in values.items())
    return {
        'earned_active_time': any(contains(line, earned='604800', birth_sequence='0') for line in cycles),
        'world_reload': any('MIGO_RELOAD ' in line for line in output.splitlines()),
        'birth_placement': any(contains(line, placed='1', roster='2', native_bodies='1') for line in cycles),
    }


def open_reserved_output(path, identity=None):
    """Open without following links and verify the reserved file identity."""
    descriptor = os.open(path, os.O_RDONLY | getattr(os, 'O_NOFOLLOW', 0))
    try:
        info = os.fstat(descriptor)
        if identity and (info.st_dev, info.st_ino) != (identity['spool_device'], identity['spool_inode']):
            raise RuntimeError('native output does not match the reserved spool')
        return os.fdopen(descriptor, 'rb')
    except BaseException:
        os.close(descriptor)
        raise


def unlink_reserved_output(path, identity):
    info = path.lstat()
    if (info.st_dev, info.st_ino) != (identity['spool_device'], identity['spool_inode']):
        raise RuntimeError('native output does not match the reserved spool')
    path.unlink()


def read_reserved_output(path, identity):
    with open_reserved_output(path, identity) as source:
        raw = source.read()
    if len(raw) != identity['bytes'] or hashlib.sha256(raw).hexdigest() != identity['sha256']:
        raise RuntimeError('native output changed after inspection')
    return raw


def hash_reserved_output(path, identity):
    hasher = hashlib.sha256()
    with open_reserved_output(path, identity) as source:
        size = os.fstat(source.fileno()).st_size
        for block in iter(lambda: source.read(1024 * 1024), b''):
            hasher.update(block)
    return size, hasher.hexdigest()


class NativeRecords:
    """Parse in-place byte ranges. Failed records stay in the original hashed log."""

    def __init__(self, data, retained=False):
        self.data = data.encode() if isinstance(data, str) else data
        self.retained = retained

    def rows(self, marker, anchored=False):
        # A diagnostic can share a line with a marker. Keep neither that prefix nor
        # an arbitrarily large field in the Python heap when parsing the spool.
        for line in re.finditer(rb'[^\r\n]+', self.data):
            start = self.data.find(marker, line.start(), line.end())
            if start != -1 and (not anchored or start == line.start()):
                yield start, line.end()

    def single(self, marker):
        rows = self.rows(marker)
        first = next(rows, None)
        if first is None or next(rows, None) is not None:
            raise ValueError(f'{marker.decode().strip()} observation missing or duplicated')
        return first

    def search(self, span, pattern):
        return re.compile(pattern).search(self.data, *span)

    def evidence(self, span):
        start, end = span
        if self.retained:
            return {'byte_offset': start, 'bytes': end - start}
        return self.data[start:end].decode('utf-8', errors='replace')

    def numeric_summary(self, marker, fields):
        """Read the fixed native JSON object without copying a diagnostic line."""
        start, end = self.single(marker)
        token = re.compile(rb'\s*("[a-z_]+"|-?(?:0|[1-9]\d*)|[{}:,])')
        pos = start + len(marker)

        def take():
            nonlocal pos
            match = token.match(self.data, pos, end)
            # Known keys and decimal native integer fields only.
            if not match or match.end(1) - match.start(1) > max(20, max(map(len, fields)) + 2):
                raise ValueError('invalid native observation field')
            pos = match.end()
            return match[1]

        if take() != b'{':
            raise ValueError('invalid native observation')
        result = {}
        for index in range(len(fields)):
            if index and take() != b',':
                raise ValueError('invalid native observation separator')
            key = take()[1:-1].decode('ascii')
            if key not in fields or key in result or take() != b':':
                raise ValueError('invalid native observation key')
            result[key] = int(take())
        if take() != b'}' or re.compile(rb'\S').search(self.data, pos, end):
            raise ValueError('invalid native observation suffix')
        return result


@contextmanager
def mapped_observations(path, identity):
    with open_reserved_output(path, identity) as source:
        size = os.fstat(source.fileno()).st_size
        if size != identity['bytes']:
            raise RuntimeError('native output changed during observation parsing')
        mapped = mmap.mmap(source.fileno(), 0, access=mmap.ACCESS_READ) if size else None
        try:
            yield NativeRecords(mapped or b'', retained=True)
        finally:
            if mapped is not None:
                mapped.close()
            # Verify the same descriptor that supplied the observations.
            h = hashlib.sha256()
            for chunk in iter(lambda: source.read(65536), b''):
                h.update(chunk)
            if h.hexdigest() != identity['sha256']:
                raise RuntimeError('native output changed during observation parsing')


def native_output_identity(attempt, state):
    launch = attempt['launches']
    return {'path': f"attempt-{attempt['id']}-launch-{launch}.native.log",
            'attempt_id': attempt['id'], 'launch': launch,
            'recipe_sha256': attempt.get('recipe_sha256') or recipe_digest(attempt['recipe']),
            'expected_binary_sha256': state['binary_sha256'],
            'stream': 'raw combined stdout and stderr'}


def inspect_native_output(path, identity=None):
    """Scan a spool with bounded memory, including arbitrarily long log lines."""
    debug = re.compile(r'(?i)(?:^|\s)(?:ERROR(?:\s+(?:PEDANTIC|MAIN|MAP|MAP_GEN|NPC|GAME|SDL|MMAP))*|DEBUGMSG)\s*:')
    catch = re.compile(r':\d+: FAILED:', re.IGNORECASE)
    field = re.compile(r'(?<!\S)([A-Za-z_]+)=([^\s]+)')
    milestones = {'earned_active_time': False, 'world_reload': False, 'birth_placement': False}
    first = None
    wants_detail = False
    number = 0
    with open_reserved_output(path, identity) as source:
        before = os.fstat(source.fileno())
        hasher = hashlib.sha256()
        for block in iter(lambda: source.read(1024 * 1024), b''):
            hasher.update(block)
        source.seek(0)
        with io.TextIOWrapper(source, encoding='utf-8', errors='replace') as stream:
            while True:
                part = stream.readline(65536)
                if not part:
                    break
                number += 1
                prefix = ''
                overlap = ''
                total = 0
                chosen = None
                chosen_position = None
                excerpt = ''
                backtrace = False
                cycle_start = None
                reload_marker = False
                fields = {}
                while True:
                    prefix = (prefix + part)[:4096]
                    window = overlap + part
                    offset = total - len(overlap)
                    for kind, pattern in (('debug_error', debug), ('catch_failure', catch)):
                        match = pattern.search(window)
                        if match and (chosen_position is None or offset + match.start() < chosen_position):
                            chosen_position = offset + match.start()
                            chosen = kind
                            excerpt = window[max(0, match.start() - 200):match.start() + 1000].rstrip('\r\n')
                    backtrace |= 'error message will follow backtrace' in window
                    if cycle_start is None:
                        marker = window.find('MIGO_CYCLE ')
                        if marker >= 0:
                            cycle_start = offset + marker + len('MIGO_CYCLE ')
                    reload_marker |= 'MIGO_RELOAD ' in window
                    field_window = window[max(0, cycle_start - offset):] if cycle_start is not None else ''
                    for match in field.finditer(field_window):
                        # Wait for the next chunk if a field value reaches its end.
                        if (match.group(1) in ('earned', 'birth_sequence', 'placed', 'roster', 'native_bodies') and
                                (match.end() < len(field_window) or len(part) < 65536 or part.endswith(('\n', '\r')))):
                            fields[match.group(1)] = match.group(2)
                    total += len(part)
                    if part.endswith(('\n', '\r')) or len(part) < 65536:
                        break
                    overlap = window[-128:]
                    part = stream.readline(65536)
                    if not part:
                        break
                text = prefix.rstrip('\r\n') if chosen_position is None or chosen_position < 4096 else excerpt
                if chosen:
                    entry = {'line': number, 'text': text, 'kind': chosen}
                    if total > 4096:
                        entry['text_truncated'] = True
                    if first is None:
                        first = entry
                        wants_detail = chosen == 'debug_error' and backtrace
                    elif wants_detail and chosen == 'debug_error' and not backtrace:
                        first['detail'] = {'line': number, 'text': text}
                        if total > 4096:
                            first['detail']['text_truncated'] = True
                        wants_detail = False
                if cycle_start is not None:
                    milestones['earned_active_time'] |= fields.get('earned') == '604800' and fields.get('birth_sequence') == '0'
                    milestones['birth_placement'] |= fields.get('placed') == '1' and fields.get('roster') == '2' and fields.get('native_bodies') == '1'
                milestones['world_reload'] |= reload_marker
            after = os.fstat(stream.fileno())
            if (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns):
                raise RuntimeError('native output changed during inspection')
    return {'sha256': hasher.hexdigest(), 'bytes': before.st_size,
            'first_reported_error': first, 'observed_milestones': milestones}


def describe_native_output(record, source, attempt, returncode, observed_binary, complete):
    if source.exists():
        observed = inspect_native_output(source, record)
    else:
        observed = {'sha256': hashlib.sha256(b'').hexdigest(), 'bytes': 0,
                    'first_reported_error': None,
                    'observed_milestones': observed_brood_milestones('')}
    record.update({'sha256': observed['sha256'], 'bytes': observed['bytes'],
                   'exit': returncode, 'capture_complete': complete,
                   'post_exit_binary_sha256': observed_binary,
                   'executed_binary_verified': False,
                   'first_reported_error': observed['first_reported_error']})
    if attempt['recipe']['scenario'] in BROOD_SCENARIOS:
        record['observed_milestones'] = observed['observed_milestones']


def reconcile_native_output(directory, path, state, attempt):
    """Recover a launch spool after its child releases the inherited lock."""
    pending = attempt.get('pending_native_output')
    if not pending:
        return
    launch = pending['launch']
    attempt_id = attempt['id']
    if (not isinstance(attempt_id, int) or isinstance(attempt_id, bool) or attempt_id < 0 or
            not isinstance(launch, int) or isinstance(launch, bool) or launch < 1):
        raise RuntimeError('pending native output has an invalid launch identity')
    expected = f"attempt-{attempt_id}-launch-{launch}.native.log"
    if pending['path'] != expected or pending['attempt_id'] != attempt['id']:
        raise RuntimeError('pending native output has an invalid launch identity')
    output = directory / expected
    temporary = directory / (expected + '.tmp')
    if output.is_symlink() or temporary.is_symlink():
        raise RuntimeError('pending native output must not be a symlink')
    for candidate in (output, temporary):
        if candidate.exists():
            info = candidate.lstat()
            if (info.st_dev, info.st_ino) != (pending['spool_device'], pending['spool_inode']):
                raise RuntimeError('pending native output does not match the reserved spool')
    if 'launch_error' in pending:
        if output.exists():
            raise RuntimeError('failed native launch has an unexpected output')
        if temporary.exists():
            unlink_reserved_output(temporary, pending)
        attempt.setdefault('native_launch_errors', []).append(pending['launch_error'])
        del attempt['pending_native_output']
        atomic_json(path, state)
        return
    if 'sha256' not in pending:
        # The inherited lock guarantees the child has exited. Preserve the
        # checkpointed exit if available, otherwise label it unknown.
        if output.exists():
            raise RuntimeError('unbound final native output conflicts with interrupted spool')
        source = temporary
        observed_exit = pending.get('exit')
        synced = pending.get('spool_synced', False)
        describe_native_output(pending, source, attempt, observed_exit, None,
                               observed_exit is not None and synced)
        if observed_exit is None:
            pending['capture_error'] = 'runner interrupted before observing native exit'
        elif not synced:
            pending['capture_error'] = 'runner interrupted before syncing native output'
        if source.exists():
            with open_reserved_output(source, pending) as spool:
                os.fsync(spool.fileno())
        atomic_json(path, state)
    record = dict(pending)
    if output.exists():
        if hash_reserved_output(output, pending) != (pending['bytes'], pending['sha256']):
            raise RuntimeError('pending native output differs from its recorded binding')
        if temporary.exists():
            if not os.path.samefile(output, temporary):
                raise RuntimeError('pending native spool conflicts with its published output')
            unlink_reserved_output(temporary, pending)
    elif temporary.exists():
        if hash_reserved_output(temporary, pending) != (pending['bytes'], pending['sha256']):
            raise RuntimeError('pending native spool differs from its recorded binding')
        # Link fails rather than overwriting an existing launch output.
        os.link(temporary, output)
        linked = output.lstat()
        current = temporary.lstat()
        if ((linked.st_dev, linked.st_ino) != (pending['spool_device'], pending['spool_inode']) or
                (current.st_dev, current.st_ino) != (pending['spool_device'], pending['spool_inode'])):
            raise RuntimeError('native spool changed during publication')
        unlink_reserved_output(temporary, pending)
    else:
        record['capture_complete'] = False
        record['capture_error'] = 'native output was not available for recovery'
    attempt.setdefault('native_outputs', []).append(record)
    del attempt['pending_native_output']
    # atomic_json also fsyncs the directory after linking or removing a name.
    atomic_json(path, state)


def observe(recipe, records, code, crossing_events, milestones):
    """Keep the reached transition separate from the child process verdict."""
    scenario = recipe['scenario']
    report = {}
    outcome = 'native_failure' if code else 'pass'
    if scenario in BUBBLE:
        expected = f"BUBBLE_OK {recipe['setup_seed']}".encode()
        matches = records.rows(b'BUBBLE_OK', anchored=True)
        end = next(matches, None)
        valid = (end is not None and end[1] - end[0] == len(expected)
                 and records.data[end[0]:end[1]] == expected and next(matches, None) is None)
        first = last = None
        for span in records.rows(b'BUBBLE_STEP ', anchored=True):
            if first is None:
                first = span
            last = span
        complete = valid and first is not None and first != last and last[0] < end[0]
        if not code and not complete:
            outcome = 'coverage_miss'
        reached = {BUBBLE[scenario]: complete and not code}
        obs = {'complete': complete, 'first': records.evidence(first) if first else None,
               'last': records.evidence(last) if last else None}
    elif scenario in BROOD_SCENARIOS:
        obs = brood_observation(records, scenario == BROOD_RELOAD, milestones)
        failure = obs.pop('first_failure')
        if failure and not code:
            outcome = 'invariant_failure'
        report.update(first_failure=failure, observed_milestones=milestones)
        reached = {event['transition']: outcome == 'pass' for event in recipe['events']}
    elif scenario in (CUSTODY, CUSTODY_AUTH):
        payment = next(records.rows(b'CUSTODY payment ', anchored=True), None)
        boundary = next(records.rows(b'CUSTODY boundary ', anchored=True), None)
        repeat = next(records.rows(b'CUSTODY repeat ', anchored=True), None)
        settled = bool(boundary and records.search(boundary, rb'\ssettled=1(?:\s|$)'))
        decision = bool(repeat and records.search(repeat, rb'\sdecision=cooldown(?:\s|$)'))
        if not code:
            outcome = 'settled' if settled else 'boundary_not_reached'
        obs = {'credit': 'abstract shakedown value',
               'custody': 'physical item deposited directly to home stash before return',
               'native_lines': ([records.evidence(s) for s in (payment, boundary, repeat) if s]
                                if records.retained else
                                [records.evidence(s) for s in records.rows(b'CUSTODY ', anchored=True)])}
        reached = {'physical_payment': bool(payment), 'authenticated_return': settled,
                   'once_only_credit': settled and bool(repeat) and not code,
                   'next_decision': settled and decision}
    elif scenario == CROSSING:
        obs = crossing_observation(records, crossing_events)
        reached = {event['transition']: True for event in recipe['events']}
    elif scenario == JOURNEY:
        obs = records.numeric_summary(b'CAMPAIGN_JOURNEY ', {
            'watch_minute', 'departure_fired', 'return_minute', 'return_generation', 'generation', 'physical_returns'})
        if obs['departure_fired'] not in (0, 1):
            raise ValueError('invalid journey departure')
        report = journey_invariant_result(recipe, obs)
        if code:
            report['unconfirmed_failure'] = report['first_failure']
            report['first_failure'] = None
        elif report['first_failure']:
            outcome = 'invariant_failure'
        reached = {'watch_arrival': obs['watch_minute'] >= 0,
                   'departure': bool(obs['departure_fired']),
                   'physical_return': obs['generation'] > 0 and obs['return_generation'] == obs['generation']
                   and obs['physical_returns'] > 0}
    elif scenario in (FINITE, SMOKE, STALKER):
        marker, names = {FINITE: (b'CANNIBAL_FINITE_111 ', FINITE_EVENTS),
                         SMOKE: (b'MIGO_RESPONSE ', SMOKE_EVENTS),
                         STALKER: (b'STALKER_HANDOFF ', STALKER_EVENTS)}[scenario]
        obs = {}
        for span in records.rows(marker):
            for name in names:
                prefix = marker + name.encode() + b' '
                if records.data.find(prefix, span[0], min(span[1], span[0] + len(prefix))) == -1:
                    continue
                if name in obs:
                    raise ValueError('duplicate milestone ' + name)
                obs[name] = records.evidence(span)
                if scenario == STALKER and name in ('serviced', 'advanced'):
                    def value(field):
                        match = records.search(span, rb'\s' + field + rb'=(\d{1,20})(?:\s|$)')
                        if not match:
                            raise ValueError('missing handoff field ' + field.decode())
                        return int(match[1])

                    observed = report.setdefault('observed_milestones', {})
                    if name == 'serviced':
                        steps, holds = value(b'steps'), value(b'holds')
                        if value(b'services') != 3 or steps + holds > 3:
                            raise ValueError('invalid abstract service count')
                        observed.update(abstract_step=steps > 0, unchanged_hold=holds > 0)
                    else:
                        moved = value(b'moved')
                        if moved not in (0, 1):
                            raise ValueError('invalid local movement')
                        observed['local_step'] = bool(moved)
        if not obs:
            raise ValueError('missing native journey observations')
        reached = {name: name in obs for name in names}
        if tuple(obs) != names and not code:
            outcome = 'coverage_miss'
    elif scenario in (MIXED, NIGHT):
        night = scenario == NIGHT
        names = NIGHT_EVENTS if night else MIXED_EVENTS
        span = records.single(b'MIXED_NIGHT ' if night else b'MIXED_JOURNEY ')
        obs = {}
        times = ('first_due', 'last_complete') if night else ('last_complete',)
        for name in names + times:
            value = records.search(span, rb'\s' + name.encode() + rb'=(-?\d{1,20})(?:\s|$)')
            if not value or (name in names and name != 'services' and value[1] not in (b'0', b'1')):
                raise ValueError('missing or invalid mixed journey field ' + name)
            obs[name] = int(value[1])
        timing = next(records.rows(b'MIXED_TIMING '), None)
        if timing:
            obs['turn_timing'] = records.evidence(timing)
        reached = {name: obs[name] > 0 for name in names}
        # Approach is an order. Only the later physical crossing of both
        # original patrol members emits MIXED_DEPARTURE in the native test.
        marker = b'MIXED_DEPARTURE ' if night else b'MIXED_UNLOAD '
        rows = records.rows(marker)
        event = next(rows, None)
        unique = (event is not None and next(rows, None) is None and
                  records.data.find(marker, event[0] + 1, event[1]) == -1)
        if night:
            reached['departure'] = False
            if not unique:
                obs['departure_error'] = 'missing or duplicated departure marker'
            else:
                fields = records.search(event, rb'MIXED_DEPARTURE turn=(\d{1,20}) ordered=(\d{1,20}) guards=\S')
                if not fields:
                    obs['departure_error'] = 'malformed departure marker'
                else:
                    obs['departure_turn'], obs['ordered_turn'] = int(fields[1]), int(fields[2])
                    if (event[0] < span[0] and obs['first_due'] <= obs['ordered_turn']
                            < obs['departure_turn'] == obs['last_complete']):
                        reached['departure'] = True
                    else:
                        obs['departure_error'] = 'inconsistent departure sequence'
        elif unique and event[0] < span[0]:
            fields = records.search(event, rb'MIXED_UNLOAD turn=(\d{1,20})(?:\s|$)')
            if fields and int(fields[1]) <= obs['last_complete']:
                obs['unload_turn'] = int(fields[1])
                report['observed_milestones'] = {'patrol_unloaded': True}
        if not all(reached.values()) and not code:
            outcome = 'coverage_miss'
    else:
        obs = records.numeric_summary(b'CAMPAIGN_EVENT ', {'player', 'follower', 'rolling', 'reached', 'parley'})
        if (any(v not in (0, 1) for v in obs.values()) or obs['rolling'] != recipe['setup']['rolling']
                or obs['reached'] != bool(obs['player'] or obs['follower'])):
            raise ValueError('invalid native observation')
        reached = {'first_sight_decision': bool(obs['reached']), 'unreachable_control': False}
    return {'exit': code, 'outcome': outcome, 'observation': obs, **report,
            'events': [{'transition': key, 'reached': value, 'fired': value}
                       for key, value in reached.items()]}


def verify_inputs(state, after=False):
    scenario = state['attempts'][0]['recipe']['scenario']
    if state.get('source_root', str(ROOT)) != str(ROOT):
        raise RuntimeError('source root changed; use --source-root for this campaign')
    if state.get('source_view_sha256') and tree_digest(ROOT / 'src') != state['source_view_sha256']:
        raise RuntimeError('source view changed; create a new campaign')
    if scenario != SCENARIO and data_digest() != state['data_identity']:
        raise RuntimeError('game data changed during attempt' if after else 'game data changed; create a new campaign')
    if digest(ROOT / fixture_source(scenario)) != state['native_source_sha256']:
        raise RuntimeError('working fixture changed; create a new campaign')
    if scenario in BUBBLE and bubble_inputs(scenario) != state['bubble_inputs']:
        raise RuntimeError('bubble fixture changed')
    if scenario == FINITE and digest(ROOT / FINITE_INPUT) != state['checkpoint_sha256']:
        raise RuntimeError('retained checkpoint changed')
    if scenario in WORLD_SCENARIOS and fixture_digest(Path(state['world'])) != state['world_sha256']:
        raise RuntimeError('journey source world changed')


def run(directory, limit=None, batch_lock=None):
    lock = acquire(directory)
    with lock:
        path = directory / 'campaign.json'
        state = json.loads(path.read_text())
        for attempt in state['attempts']:
            attempt_id = attempt['id']
            if not isinstance(attempt_id, int) or isinstance(attempt_id, bool) or attempt_id < 0:
                raise RuntimeError('attempt ID must be a nonnegative integer')
            if attempt.get('recipe_sha256') and attempt['recipe_sha256'] != recipe_digest(attempt['recipe']):
                raise RuntimeError('recorded recipe changed')
        # Recovery is independent of whether current inputs permit a retry.
        for attempt in state['attempts']:
            reconcile_native_output(directory, path, state, attempt)
        if state.get('runner_sha256') and digest(Path(__file__)) != state['runner_sha256']:
            raise RuntimeError('campaign runner changed; restore the recorded runner for replay')
        binary = Path(state['binary'])
        if digest(binary) != state['binary_sha256']:
            raise RuntimeError('native executable changed; create a new campaign')
        verify_inputs(state)
        count = 0
        for a in state['attempts']:
            if a['status'] == 'completed':
                continue
            if limit is not None and count >= limit:
                break
            a['status'] = 'claimed'
            a['launches'] = a.get('launches', 0) + 1
            atomic_json(path, state)
            with tempfile.TemporaryDirectory(prefix=f"user-{a['id']}-", dir=directory) as work:
                userdir = Path(work)
                env = {k: v for k, v in os.environ.items() if not k.startswith(('CAOL_', 'OPENCLAW_', 'CATA_'))}
                scenario = a['recipe']['scenario']
                setup = a['recipe']['setup']
                if scenario == JOURNEY:
                    env['CAOL_CAMPAIGN_CANNIBAL'] = str(setup['cannibal'])
                    env['CAOL_CAMPAIGN_ACQUIRE'] = str(setup['acquire'])
                elif scenario == CROSSING:
                    env['OPENCLAW_HARNESS_RUN_ID'] = 'seed-crossing-' + str(a['id'])
                    env['OPENCLAW_HARNESS_TRANSITION_EVENT_PATH'] = str((userdir / 'transitions.jsonl').resolve())
                elif scenario in BROOD_SCENARIOS:
                    env['CAOL_MIGO_EARN_CYCLE'] = '1'
                    if scenario == BROOD_RELOAD:
                        env['CAOL_MIGO_WORLD_RELOAD'] = '1'
                elif scenario == CUSTODY_AUTH:
                    env['CAOL_CAMPAIGN_AUTH_SETUP'] = '1'
                elif scenario in WORLD_SCENARIOS:
                    if scenario == BUBBLE_NIGHT:
                        env['CAOL_BUBBLE_CASE'] = str(a['recipe']['setup_seed'])
                    source = Path(state['world']).resolve()
                    if directory.resolve() == source or directory.resolve() in source.parents or source in directory.resolve().parents:
                        raise ValueError('source world and campaign directories must be disjoint')
                    copied = userdir / 'save' / 'McWilliams'
                    shutil.copytree(source, copied, symlinks=True)
                    if fixture_digest(copied) != state['world_sha256']:
                        raise RuntimeError('journey copied world changed')
                    if scenario in (MIXED, NIGHT):
                        env['CAOL_MIXED_INACTIVE'] = str(setup['inactive'])
                elif scenario == FINITE:
                    env['CAOL_CANNIBAL_FINITE_CAMPAIGN'] = '1'
                elif scenario == SMOKE:
                    for option in ('PILOT', 'SAMPLE_PARTY', 'VISIBLE', 'RECLOAK', 'WORLD_RELOAD'):
                        env['CAOL_MIGO_RESPONSE_' + option] = '1'
                elif scenario in BUBBLE:
                    env['CAOL_BUBBLE_CASE'] = str(a['recipe']['setup_seed'])
                elif scenario != CUSTODY:
                    env['CAOL_CAMPAIGN_ROLLING'] = str(setup['rolling'])
                test_name = TEST_FILTERS[scenario]
                command = [str(binary), test_name, '--rng-seed', str(a['recipe']['game_seed']),
                           '--user-dir', str(userdir.resolve()), '--drop-world']
                lower_priority = scenario in (CUSTODY, CUSTODY_AUTH, CROSSING, FINITE, SMOKE, *WORLD_SCENARIOS)
                if scenario in WORLD_SCENARIOS:
                    command += ['--use-colour', 'no', '--set-debug-level-mask', '12']
                if scenario == CROSSING:
                    command += ['--section', CROSSING_SECTION, '--success', '--reporter', 'compact']
                pending = native_output_identity(a, state)
                output = directory / pending['path']
                temporary = directory / (pending['path'] + '.tmp')
                if output.exists() or output.is_symlink():
                    raise FileExistsError(f'native output already exists: {output}')
                # Reserve our own private spool before publishing its identity.
                descriptor = os.open(temporary, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
                # The inherited lock prevents recovery until an orphaned child has
                # stopped writing its combined output to this spool.
                with os.fdopen(descriptor, 'wb') as spool:
                    reserved = os.fstat(spool.fileno())
                    pending['spool_device'] = reserved.st_dev
                    pending['spool_inode'] = reserved.st_ino
                    a['pending_native_output'] = pending
                    atomic_json(path, state)
                    try:
                        # The runner is single-threaded; lower priority in the child
                        # so target exec failures propagate as launch errors.
                        started = time.monotonic()
                        proc = subprocess.run(command, cwd=ROOT, env=env, stdout=spool,
                                              stderr=subprocess.STDOUT, pass_fds=((lock.fileno(), batch_lock.fileno())
                                                        if batch_lock else (lock.fileno(),)),
                                              preexec_fn=(lambda: os.nice(10)) if lower_priority else None)
                    except (OSError, subprocess.SubprocessError) as error:
                        pending['launch_error'] = {
                            'launch': a['launches'], 'errno': getattr(error, 'errno', None), 'reason': str(error),
                            'recipe_sha256': pending['recipe_sha256'],
                            'expected_binary_sha256': state['binary_sha256']}
                        atomic_json(path, state)
                        unlink_reserved_output(temporary, pending)
                        a.setdefault('native_launch_errors', []).append(pending['launch_error'])
                        del a['pending_native_output']
                        atomic_json(path, state)
                        raise
                    # Record the observed exit before any potentially long scan or sync.
                    pending['exit'] = proc.returncode
                    a['native_wall_seconds'] = round(a.get('native_wall_seconds', 0) + time.monotonic() - started, 6)
                    atomic_json(path, state)
                    # Accommodate existing tests which mock subprocess output.
                    if proc.stdout is not None:
                        spool.write(proc.stdout if isinstance(proc.stdout, bytes) else proc.stdout.encode('utf-8'))
                    spool.flush()
                    os.fsync(spool.fileno())
                    pending['spool_synced'] = True
                    atomic_json(path, state)
                    current = temporary.lstat()
                    if (current.st_dev, current.st_ino) != (reserved.st_dev, reserved.st_ino):
                        raise RuntimeError('native spool changed after reservation')
                try:
                    observed_binary = digest(binary)
                except OSError:
                    observed_binary = None
                describe_native_output(pending, temporary, a, proc.returncode, observed_binary, True)
                if proc.returncode:
                    atomic_json(path, state)
                    reconcile_native_output(directory, path, state, a)
                elif scenario in BROOD_SCENARIOS:
                    a.setdefault('native_milestones', []).append({
                        'launch': a['launches'], 'exit': proc.returncode,
                        'expected_binary_sha256': state['binary_sha256'],
                        'post_exit_binary_sha256': observed_binary,
                        'executed_binary_verified': False,
                        'observed_milestones': pending['observed_milestones']})
                    atomic_json(path, state)
                if observed_binary != state['binary_sha256'] or digest(binary) != state['binary_sha256']:
                    raise RuntimeError('native executable changed during attempt; attempt remains incomplete')
                if proc.returncode < 0:
                    a['last_error'] = {'exit': proc.returncode, 'reason': 'native process terminated by signal'}
                    atomic_json(path, state)
                    raise RuntimeError('native process terminated by signal; attempt remains incomplete')
                verify_inputs(state, after=True)
                result = None
                try:
                    crossing_events = []
                    if scenario == CROSSING and (userdir / 'transitions.jsonl').exists():
                        crossing_events = crossing_stream(userdir / 'transitions.jsonl',
                                                          env['OPENCLAW_HARNESS_RUN_ID'])
                    if proc.returncode:
                        with mapped_observations(output, pending) as records:
                            result = observe(a['recipe'], records, proc.returncode, crossing_events,
                                             pending.get('observed_milestones'))
                    else:
                        records = NativeRecords(read_reserved_output(temporary, pending))
                        result = observe(a['recipe'], records, 0, crossing_events, pending.get('observed_milestones'))
                except (KeyError, ValueError) as error:
                    label = 'brood' if scenario in BROOD_SCENARIOS else scenario
                    a['last_error'] = {'exit': proc.returncode, 'reason': str(error)}
                    atomic_json(path, state)
                    raise RuntimeError(f'{label} observation incomplete: {error}') from error
                finally:
                    if not proc.returncode:
                        atomic_json(path, state)
                        if result is None or result['outcome'] in ('coverage_miss', 'invariant_failure'):
                            # Zero-exit diagnostics matter when native observation or validation fails.
                            reconcile_native_output(directory, path, state, a)
                        else:
                            unlink_reserved_output(temporary, pending)
                            del a['pending_native_output']
                            atomic_json(path, state)
                a.pop('last_error', None)
                a['result'] = result
                a['status'] = 'completed'
                atomic_json(path, state)
                count += 1
                if scenario in BROOD_SCENARIOS and result['outcome'] != 'pass':
                    break
        return coverage(state)


def route_specs(raw):
    if not isinstance(raw, list) or not raw:
        raise ValueError('supply at least one route')
    routes = []
    for route in raw:
        if not isinstance(route, dict) or set(route) - {
                'scenario', 'setup_seeds', 'game_seeds', 'failure_controls', 'world'}:
            raise ValueError('invalid route fields')
        scenario = route.get('scenario')
        setup, game = route.get('setup_seeds'), route.get('game_seeds')
        if (scenario not in SCENARIOS or not isinstance(setup, list) or not setup
                or not isinstance(game, list) or len(setup) != len(game)
                or any(type(value) is not int for value in setup + game)):
            raise ValueError('invalid scenario or seed lists')
        if (scenario in WORLD_SCENARIOS) != ('world' in route):
            raise ValueError('supply a world directory exactly for the saved-world journeys')
        controls = route.get('failure_controls', ['none'] * len(game))
        if (not isinstance(controls, list) or len(controls) != len(game)
                or any(c != 'none' and (scenario != JOURNEY or c not in (
                    'return_before_watch', 'missing_physical_return')) for c in controls)):
            raise ValueError('invalid failure controls')
        for s, g in zip(setup, game):
            resolve(s, g, scenario)
        routes.append({**route, 'failure_controls': controls})
    return routes


def failure_signature(attempt):
    """Distinguish native failures, missed coverage, and a broken gameplay invariant."""
    result = attempt.get('result', {})
    outcome = result.get('outcome')
    if outcome == 'invariant_failure':
        return outcome, result['first_failure']['group']
    if outcome == 'coverage_miss':
        return outcome, [e['transition'] for e in result['events'] if not e['reached']]
    if outcome == 'native_failure' or (not result and attempt.get('native_outputs')):
        launch = attempt['native_outputs'][-1]
        if launch['launch'] != attempt['launches'] or launch.get('exit') is None:
            return None
        error = launch.get('first_reported_error') or {}
        message = error.get('detail', error).get('text', '')
        site = re.search(r'[\w./-]+\.(?:cpp|h):\d+', message)
        # Without a diagnostic, group only byte-identical failures.
        return ('native_failure' if launch['exit'] else 'incomplete_observation',
                launch['exit'], error.get('kind'), site[0] if site else message or launch['sha256'])
    return None


def replay_groups(folder, state, guard):
    """Retry representatives under the same runtime checks; leave original evidence intact."""
    seen = set()
    reports = []
    for attempt in state['attempts']:
        signature = failure_signature(attempt)
        if not signature:
            continue
        key = json.dumps(signature, sort_keys=True)
        if key in seen:
            continue
        seen.add(key)
        attempt_id = attempt['id']
        destination = folder / f'replay-{attempt_id}'
        path = destination / 'campaign.json'
        if not path.exists():
            replay(folder, attempt_id, destination)
        replica = json.loads(path.read_text())
        if (len(replica['attempts']) != 1 or replica['attempts'][0]['recipe'] != attempt['recipe']
                or any(state.get(field) != replica.get(field) for field in
                       ('binary', 'binary_sha256', 'runner_sha256', 'world_sha256', 'data_identity',
                        'source_root', 'source_view_sha256', 'native_source_sha256'))):
            raise RuntimeError('existing replay inputs differ from the original')
        entry = {'attempt_id': attempt_id, 'group': signature, 'directory': destination.name}
        prior = replica['attempts'][0]
        if prior['status'] != 'completed' and not failure_signature(prior):
            try:
                run(destination, batch_lock=guard)
            except (OSError, ValueError, RuntimeError) as error:
                if 'writer lock' in str(error):
                    raise
                entry['interruption'] = str(error)
        check = json.loads(path.read_text())['attempts'][0]
        actual = failure_signature(check)
        entry['reproduced'] = actual == signature if actual or check.get('result') else None
        entry['outcome'] = check.get('result', {}).get('outcome', 'incomplete')
        reports.append(entry)
    return reports


def batch(directory, binary, plan, replay_failures=False):
    """Use each child manifest as the only source of completed work on resume."""
    routes = route_specs(plan)
    binding = {'binary': str(binary.resolve(strict=True)), 'binary_sha256': digest(binary),
               'runner_sha256': digest(Path(__file__)), 'source_root': str(ROOT), 'routes': routes}
    if any(route['scenario'] != SCENARIO for route in routes):
        binding['data_sha256'] = data_digest()
    for route in routes:
        if 'world' in route:
            world = Path(route['world']).resolve(strict=True)
            dest = directory.resolve()
            if dest == world or dest in world.parents or world in dest.parents:
                raise ValueError('fixture and batch directories must be disjoint')
            route['world'] = str(world)
            route['world_sha256'] = fixture_digest(world)
    with acquire(directory) as guard:
        saved = directory / 'batch.json'
        if saved.exists():
            if json.loads(saved.read_text()) != binding:
                raise RuntimeError('batch plan or inputs changed; use a new directory')
        else:
            if any(directory.glob('route-*')):
                raise RuntimeError('unbound route directory already exists')
            atomic_json(saved, binding)

        summary = {'planned': sum(len(r['game_seeds']) for r in routes), 'routes': [],
                   'completed': 0, 'issues': 0}
        distinct = set()
        for index, route in enumerate(routes):
            folder = directory / f'route-{index}'
            manifest = folder / 'campaign.json'
            if not manifest.exists():
                initialize(folder, binary, route['setup_seeds'], route['game_seeds'],
                           route['scenario'], route['failure_controls'], route.get('world'))
            state = json.loads(manifest.read_text())
            if (state['binary'] != binding['binary'] or state['binary_sha256'] != binding['binary_sha256']
                    or state.get('world_sha256') != route.get('world_sha256')
                    or state.get('world') != route.get('world')
                    or (route['scenario'] != SCENARIO and state['data_identity'] != binding['data_sha256'])):
                raise RuntimeError(f'{folder.name} inputs disagree with batch')
            recipes = []
            for setup, game, control in zip(route['setup_seeds'], route['game_seeds'], route['failure_controls']):
                recipe = resolve(setup, game, route['scenario'])
                if route['scenario'] == JOURNEY:
                    recipe['reporting_control'] = control
                recipes.append(recipe)
            if recipes != [a['recipe'] for a in state['attempts']]:
                raise RuntimeError(f'{folder.name} recipes disagree with batch')
            entry = {'directory': folder.name}
            try:
                run(folder, batch_lock=guard)
            except (OSError, ValueError, RuntimeError) as error:
                # A child still active under its inherited lock is not a failed route.
                if 'writer lock' in str(error):
                    raise
                entry['interruption'] = str(error)
            state = json.loads(manifest.read_text())
            report = coverage(state)
            entry.update(report)
            if replay_failures:
                entry['replays'] = replay_groups(folder, state, guard)
            summary['routes'].append(entry)
            summary['completed'] += report['completed']
            if ('interruption' in entry or report['completed'] < report['planned']
                    or any(key in report['outcomes'] for key in ('invariant_failure', 'native_failure', 'coverage_miss'))):
                summary['issues'] += 1
            distinct.update(a['recipe']['game_seed'] for a in state['attempts'] if a['status'] == 'completed')
            summary['distinct_game_seeds'] = len(distinct)
            atomic_json(directory / 'progress.json', summary)
    return summary


def main():
    global ROOT
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--source-root', type=Path, default=ROOT,
                        help='runtime data and source tree for the supplied binary')
    sub = parser.add_subparsers(dest='command', required=True)
    suite = sub.add_parser('batch', help='start or resume independent seeded routes from a JSON plan')
    suite.add_argument('directory', type=Path)
    suite.add_argument('--binary', type=Path, required=True)
    suite.add_argument('--plan', type=Path, required=True)
    suite.add_argument('--replay-failures', action='store_true')
    init = sub.add_parser('init')
    init.add_argument('directory', type=Path)
    init.add_argument('--binary', type=Path, required=True)
    init.add_argument('--scenario', choices=SCENARIOS, default=SCENARIO,
                      help='scout-journey-v1 runs a connected native faction journey')
    init.add_argument('--failure-control', choices=['none', 'return_before_watch', 'missing_physical_return'],
                      default='none', help='test-only reporting mutation, never changes native behavior')
    init.add_argument('--failure-controls', nargs='+', choices=['none', 'return_before_watch', 'missing_physical_return'],
                      help='one test-only control per attempt')
    init.add_argument('--world', type=Path, help='unpacked McWilliams test world for a mixed or stalker journey')
    init.add_argument('--setup-seeds', type=int, nargs='+', required=True)
    init.add_argument('--game-seeds', type=int, nargs='+', required=True)
    clone = sub.add_parser('replay', help='copy an exact resolved recipe into a fresh campaign')
    clone.add_argument('source', type=Path)
    clone.add_argument('attempt_id', type=int)
    clone.add_argument('destination', type=Path)
    execute = sub.add_parser('run')
    execute.add_argument('directory', type=Path)
    execute.add_argument('--limit', type=int)
    status = sub.add_parser('status')
    status.add_argument('directory', type=Path)
    args = parser.parse_args()
    try:
        ROOT = args.source_root.resolve(strict=True)
        if args.command == 'batch':
            summary = batch(args.directory, args.binary, json.loads(args.plan.read_text()), args.replay_failures)
            print(json.dumps(summary, sort_keys=True))
            return int(bool(summary['issues']))
        if args.command == 'init':
            initialize(args.directory, args.binary, args.setup_seeds, args.game_seeds, args.scenario, args.failure_controls or args.failure_control, args.world)
        elif args.command == 'replay':
            replay(args.source, args.attempt_id, args.destination)
        elif args.command == 'run':
            result = run(args.directory, args.limit)
            print(json.dumps(result, sort_keys=True))
            state = json.loads((args.directory / 'campaign.json').read_text())
            if any(a.get('result', {}).get('outcome') in ('invariant_failure', 'native_failure', 'coverage_miss')
                   for a in state['attempts']):
                return 1
        else:
            state = json.loads((args.directory / 'campaign.json').read_text())
            print(json.dumps({'coverage': coverage(state), 'attempts': state['attempts']}, sort_keys=True))
    except (OSError, ValueError, RuntimeError) as e:
        print(str(e), file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
