#!/usr/bin/env python3
"""Measure paid native turns separately from the identical counted workload."""
import argparse
import math
import os
from pathlib import Path
import subprocess
import tempfile

from overmap_ai_seed_campaign import ROOT, atomic_json, digest

ORIGINAL_FIELDS = ('turn ns active displaced targeted decisions unpaid assessments contenders '
                   'evaluations routes expanded approach reused deferred rays cells party_routes').split()
FIELDS = ORIGINAL_FIELDS + ['positions', 'claims', 'personal_routes', 'searches']
TURNS = dict(post=64, contact=8, mixed=12, sealed=32, door=24, lane=32, block=36)


def episode(binary, layout, count, seed, counters, *, audit=False):
    with tempfile.TemporaryDirectory(dir=ROOT / 'build', prefix='npc-turns-') as tmp:
        env = dict(PATH=os.defpath, HOME=tmp, TMPDIR=tmp, CAOL_TURN_LAYOUT=layout,
                   CAOL_TURN_NPCS=str(count))
        if counters:
            env['CAOL_COUNT_WORK'] = '1'
        if audit:
            env['CAOL_TURN_AUDIT'] = '1'
        result = subprocess.run([binary, '[npc_combat_turns]', '--user-dir', tmp, '--drop-world',
                                 '--rng-seed', str(seed), '--reporter', 'compact',
                                 '--option_overrides', 'LLM_INTENT_ENABLE:false'],
                                cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True)
    if result.returncode:
        raise RuntimeError(result.stdout[-3000:])
    rows = []
    states = []
    tactics = {}
    for line in result.stdout.splitlines():
        if 'NPC_TACTICS ' in line:
            turn, event = line.split('NPC_TACTICS ', 1)[1].split(maxsplit=1)
            tactics.setdefault(int(turn), []).append(event)
        if audit and 'NPC_AUDIT ' in line:
            turn, cpu, state = line.split('NPC_AUDIT ', 1)[1].split(maxsplit=2)
            if int(turn) != len(states) or int(cpu) < 0:
                raise ValueError('invalid native audit')
            states.append((int(cpu), state))
        if 'NPC_TURN ' in line:
            values = line.split('NPC_TURN ', 1)[1].split()
            # Keep the instrumented baseline usable. Omit counters it never recorded.
            if len(values) not in (len(ORIGINAL_FIELDS), len(FIELDS)):
                raise ValueError('invalid native row')
            rows.append(dict(zip(FIELDS, map(int, values))))
    expected = TURNS[layout]
    if rows and any(row.keys() != rows[0].keys() for row in rows):
        raise ValueError('inconsistent native counters')
    if [r['turn'] for r in rows] != list(range(1, expected + 1)):
        raise ValueError('missing or discontinuous native turns')
    for row in rows:
        if row['turn'] in tactics:
            row['tactics'] = tactics[row['turn']]
    if audit:
        if len(states) != expected + 1:
            raise ValueError('missing native audit')
        rows[0]['initial'] = states[0][1]
        for row, (cpu, state) in zip(rows, states[1:]):
            row.update(cpu_ns=cpu, state=state)
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary', type=Path, default=ROOT / 'build/npc-lab/tests/cata_test')
    parser.add_argument('--seed', type=int, action='append')
    parser.add_argument('--layout', choices=TURNS, action='append')
    parser.add_argument('--npcs', type=int, choices=(1, 8, 32), action='append')
    parser.add_argument('--json', type=Path)
    args = parser.parse_args()
    binary = args.binary.resolve()
    data = dict(binary=digest(binary), episodes=[])
    for seed in args.seed or [17]:
        for layout in args.layout or ['post', 'contact', 'mixed']:
            for count in args.npcs or ([8] if layout == 'block' else [1, 8, 32]):
                if layout == 'block' and count != 8:
                    parser.error('the block layout has eight humans')
                times = episode(binary, layout, count, seed, False)
                work = episode(binary, layout, count, seed, True)
                if (len(times) != len(work) or
                        any(a[k] != b[k] for a, b in zip(times, work)
                            for k in ('turn', 'active', 'displaced', 'targeted'))):
                    raise ValueError('counted replay diverged')
                ns = sorted(r['ns'] for r in times)
                totals = {k: sum(r[k] for r in work) for k in FIELDS[5:] if k in work[0]}
                if not totals['decisions']:
                    raise ValueError('no local opportunities')
                if layout in ('sealed', 'door') and not totals['approach']:
                    raise ValueError('blocked approach never tried')
                if layout == 'lane' and not totals.get('positions'):
                    raise ValueError('no alternate firing square evaluated')
                print(layout, seed, count, len(ns), 'p50/p95/max ms',
                      *(round(ns[math.ceil(q * len(ns)) - 1] / 1e6, 3) for q in (.5, .95, 1)),
                      'slow', sum(t > 30000000 for t in ns), 'last', times[-1]['displaced'],
                      totals, flush=True)
                data['episodes'].append(dict(seed=seed, layout=layout, npcs=count,
                                             ns=[r['ns'] for r in times], work=work))
    if digest(binary) != data['binary']:
        raise ValueError('binary changed')
    if args.json:
        atomic_json(str(args.json), data)


if __name__ == '__main__':
    main()
