#!/usr/bin/env python3
"""From the repo root, run a matched release Tiles replay in disposable profiles.

Use the same driver against the test-only baseline and the candidate. Run
without flags for uninstrumented step times, --clock for macOS SDL return
intervals and sleeps, or --audit for an ordered actor/RNG digest. Normal
native tests also include [npc_hit_check] without this driver. Use 'block'
for eight ordinary player waits during combat in the local city fixture.
'street' saves an encounter and opens it in a second process. 'follow',
'follow-reload', 'hold', 'hold-wait', 'hold-fire' and 'stand-down' start with two companions. Add
--play PATH_TO_TILES to play a save yourself, or --actions for native
decision records during an automated companion run.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile


def build(tmp, clock, block=False):
    binary = tmp / 'hit_test'
    flags = ('make -j2 TILES=1 SOUND=0 RELEASE=1 LOCALIZE=0 LINTJSON=0 ASTYLE=0 TESTS=0 '
             'USE_HOME_DIR=1 DYNAMIC_LINKING=1 BACKTRACE=0 OPTLEVEL=-Os RELEASE_FLAGS=-DNDEBUG').split()
    subprocess.run(flags + ['version', 'prefix', 'cataclysm.a'], check=True)
    observer = ''
    if clock:
        symbols = subprocess.check_output(['nm', '-u', 'obj/tiles/animation.o'], text=True)
        symbol, = [s for s in symbols.split() if '11this_thread9sleep_for' in s]
        cflags = subprocess.check_output(['pkg-config', '--cflags', 'sdl3'], text=True)
        observer = tmp / 'mac_clock.o'
        subprocess.run(['clang++', '-O2', '-std=c++17', *shlex.split(cflags),
                        f'-DHIT_SLEEP_SYMBOL="{symbol}"', '-c', Path(__file__).with_name('mac_clock.cpp'),
                        '-o', observer], check=True)

    # Keep the game's actual messages and HUD. Leave tests/cata_test alone.
    sources = ('test_main.cpp stringmaker.cpp options_helpers.cpp map_helpers_tests.cpp '
               'player_helpers.cpp npc_combat_turn_test.cpp npc_hit_animation_test.cpp')
    if block:
        sources += ' npc_city_test.cpp'
    target = (f"hit-test:\n\t$(MAKE) -C tests TEST_TARGET='{binary}' SOURCES='{sources}' "
              f"CATA_LIB='{observer} ../obj/tiles/messages.o ../cataclysm.a'\n")
    subprocess.run(flags + ['-f', 'Makefile', '-f', '-', 'hit-test'],
                   input=target, text=True, check=True)
    return binary


def summary(label, values):
    values = sorted(values)
    if not values:
        raise ValueError(f'no samples for {label}')
    print(label, 'n', len(values), 'p50/p95/p99/max ms',
          *(values[math.ceil(q * len(values)) - 1] / 1000 for q in (.5, .95, .99, 1)))


SAVES = ('street', 'follow', 'hold', 'hold-wait', 'hold-fire', 'stand-down', 'follow-reload')


def street(binary, game, scene, actions, verify_orders=False, game_seed=None):
    with tempfile.TemporaryDirectory(prefix='caol-street-') as home:
        (Path(home) / '.caol-street').touch()
        env = dict(PATH=os.defpath, HOME=home, TMPDIR=home, CAOL_STREET_PROFILE=home,
                   CAOL_CITY_VARIANT=scene,
                   SDL_VIDEO_DRIVER='dummy', SDL_VIDEODRIVER='dummy', SDL_AUDIO_DRIVER='dummy')

        def run(tag, marker):
            result = subprocess.run([binary, tag, '--user-dir', home, '--drop-world',
                                     '--rng-seed', '211', '--reporter', 'compact',
                                     '--option_overrides', 'LLM_INTENT_ENABLE:false'],
                                    env=env, text=True, stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, timeout=180)
            for line in result.stdout.splitlines():
                if line.startswith('NPC_TRAIL '):
                    print(line, flush=True)
            row = re.search(r'^' + marker + r' .*', result.stdout, re.MULTILINE)
            if result.returncode or not row or 'Passed 1 test case with' not in result.stdout:
                raise RuntimeError(result.stdout[-3500:])
            print(row[0], flush=True)
            return row[0]

        pair = scene != 'street'
        setup = run('[npc_followers_start]' if pair else '[npc_street_start]', 'NPC_STREET_SAVE')
        world = setup.split(' world=', 1)[1]
        if not (Path(home) / 'save' / world).is_dir():
            raise RuntimeError('missing city save in the temporary profile')
        if game is None:
            if actions:
                ids = re.search(r' followers=(\d+,\d+) ', setup).group(1)
                trace = Path(home) / 'shop.jsonl'
                env.update(OPENCLAW_HARNESS_RAID_ACTOR_TRACE='shop', OPENCLAW_HARNESS_RUN_ID='shop',
                           OPENCLAW_HARNESS_SEMANTIC_RUN_ID='shop',
                           OPENCLAW_HARNESS_SEMANTIC_TRACE_PATH=str(trace),
                           OPENCLAW_HARNESS_DECISION_TRACE_GROUP_ID='shop',
                           OPENCLAW_HARNESS_DECISION_TRACE_NPC_IDS=ids)
            try:
                run('[npc_followers_resume]' if pair else '[npc_street_resume]', 'NPC_STREET_PLAY')
            finally:
                if actions and trace.is_file():
                    seen = set()
                    for line in trace.read_text().splitlines():
                        if not line.startswith('{'):
                            continue
                        entry = json.loads(line)
                        if entry['event'] == 'raid_actor_action':
                            seen.add(str(entry['npc_id']))
                            print('NPC_ACTION', entry['game_turn'], entry['npc_id'], entry['position_abs'],
                                  entry['action'], entry['reason'])
            if actions and (not trace.is_file() or seen != set(ids.split(','))):
                raise RuntimeError('missing a companion decision trace')
        else:
            # Use normal video and input. Only this invocation owns the profile.
            command = [str(game.resolve()), '--userdir', home + os.sep, '--world', world]
            if game_seed is not None:
                command.extend(['--seed', game_seed])
            print('Starting', shlex.join(command), flush=True)
            subprocess.run(command, env=dict(PATH=os.defpath, HOME=home, TMPDIR=home), check=True)
            if verify_orders:
                fields = re.search(r' player=(\S+) turn=(\d+) followers=(\d+),(\d+) ', setup)
                if not fields:
                    raise RuntimeError('missing initial shop identities')
                env['CAOL_SHOP_START'] = ' '.join(fields.groups())
                run('[npc_shop_orders]', 'NPC_SHOP_ORDERS')


def replay(binary, scene, args):
    if scene in SAVES:
        return street(binary, args.play, scene, args.actions, args.verify_orders, args.game_seed)
    selector = {'check': '[npc_hit_check],[npc_aim_tiles]',
                'block': '[npc_city_tiles]'}.get(scene, '[npc_hit_replay]')
    with tempfile.TemporaryDirectory() as home:
        env = dict(PATH=os.defpath, HOME=home, TMPDIR=home, SDL_VIDEO_DRIVER='dummy',
                   SDL_VIDEODRIVER='dummy', SDL_AUDIO_DRIVER='dummy', CAOL_HIT_REPLAY=scene)
        if args.audit:
            env['CAOL_TURN_AUDIT'] = '1'
        result = subprocess.run([binary, selector, '--user-dir', home, '--drop-world',
                                 '--rng-seed', '211', '--reporter', 'compact', '--option_overrides',
                                 'LLM_INTENT_ENABLE:false'], env=env, text=True, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=120)
    output = result.stdout
    if result.returncode:
        raise RuntimeError(output[-3000:])
    # Catch accepts a union even when only one tag exists in an older binary.
    if scene == 'check' and not re.search(r'Passed (?:both |all )?2 test cases ', output):
        raise ValueError('expected both the hit and the aim preview checks')
    if scene == 'block':
        row = re.search(r'^NPC_CITY_TILES .*', output, re.MULTILINE)
        if not row:
            raise ValueError('missing city block observation')
        print(row[0])
    if scene in ('check', 'block'):
        for line in output.splitlines():
            if 'OBSERVE ' in line:
                print(line[line.index('OBSERVE '):])
        print(re.search(r'Passed .*? assertions?\.', output)[0])
        return
    if f'REPLAY_BEGIN {scene} dummy software' not in output:
        raise ValueError('replay did not use the isolated SDL software renderer')
    print(re.search(r'REPLAY_END \w+ draws=\d+', output)[0])
    if args.audit:
        states = re.findall(r'HIT_STATE .*', output)
        if not states:
            raise ValueError('missing states')
        print('turns', len(states), 'state/RNG', hashlib.sha256('\n'.join(states).encode()).hexdigest())
        return
    steps = [tuple(map(int, row)) for row in re.findall(r'HIT_US (\d+) (\d+) (\d+)', output)]
    summary('queue to acceptance', [q for q, _, _ in steps])
    summary('queue to step end', [q + d for q, d, _ in steps])
    if args.clock:
        start, stop = steps[0][2], steps[-1][2] + steps[-1][1] + 1
        samples = [(k, int(t), int(d)) for k, t, d in re.findall(r'HIT_CLOCK (\w) (\d+) (\d+)', output)
                   if start <= int(t) <= stop]
        if any(k == 'F' for k, _, _ in samples):
            raise ValueError('SDL present failed')
        for kind, label in [('P', 'presents'), ('S', 'sleeps')]:
            times = [d for k, _, d in samples if k == kind]
            print(label, len(times), 'total ms', sum(times) / 1000)
        ends = [t for k, t, _ in samples if k == 'P']
        gaps = [b - a for a, b in zip(ends, ends[1:])]
        summary('present returns', gaps)
        print('gaps >33.33/50 ms', *(sum(d > cutoff for d in gaps) for cutoff in (100000 / 3, 50000)))
        summary('acceptance to first present', [next(t - a for t in ends if a <= t <= a + d + 1)
                                                 for _, d, a in steps])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=Path, help='reuse an existing Tiles test binary with the real messages and HUD')
    parser.add_argument('--play', type=Path, help='open the temporary street save in this Tiles game until exit')
    parser.add_argument('--verify-orders', action='store_true',
                        help='after saving and quitting a companion game, reopen it to check the original orders')
    parser.add_argument('--game-seed', help='pass a seed string to the game executable with --play')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--actions', action='store_true', help='show both companion decisions after each shop replay')
    mode.add_argument('--clock', action='store_true', help='macOS with dynamically linked SDL3 and libc++')
    mode.add_argument('--audit', action='store_true')
    parser.add_argument('scenes', nargs='+', choices=['check', 'block', *SAVES, 'single', 'burst', 'projectile', 'quiet', 'mixed8', 'mixed'])
    options = parser.parse_args()
    if options.verify_orders and (not options.play or not set(options.scenes).issubset(SAVES[1:])):
        parser.error('--verify-orders requires --play with a companion scene')
    if options.game_seed is not None and not options.play:
        parser.error('--game-seed requires --play')
    if options.actions and (options.play or not set(options.scenes).issubset(SAVES[1:])):
        parser.error('--actions requires automated companion scenes')
    if options.play and (len(options.scenes) != 1 or options.scenes[0] not in SAVES or not options.play.is_file()):
        parser.error('--play requires one saved scene and a Tiles executable')
    if set(SAVES).intersection(options.scenes) and (options.clock or options.audit):
        parser.error('the street save has no timing or audit mode')
    if options.clock and sys.platform != 'darwin':
        parser.error('--clock requires macOS and dynamically linked SDL3 and libc++')
    with tempfile.TemporaryDirectory() as directory:
        executable = (options.binary.resolve() if options.binary else
                      build(Path(directory), options.clock, bool({'block', *SAVES} & set(options.scenes))))
        for scenario in options.scenes:
            replay(executable, scenario, options)
