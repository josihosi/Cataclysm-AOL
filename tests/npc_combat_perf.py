#!/usr/bin/env python3
"""Compare release cata_test programs, requiring identical play unless explicitly opted out."""
import argparse
from hashlib import sha256
import math
from pathlib import Path
from statistics import median
import time

from npc_combat_turns import FIELDS, TURNS, atomic_json, digest, episode


def percentile(values, fraction=.95):
    return sorted(values)[math.ceil(fraction * len(values)) - 1]


def verify(reference, rows, counted):
    """Report the first differing field, including the first actor state difference."""
    keys = ['initial', 'state', 'turn', 'active', 'displaced', 'targeted']
    if counted:
        keys.extend(FIELDS[5:])
    if len(reference) != len(rows):
        raise ValueError('different episode lengths')
    for old, new in zip(reference, rows):
        for key in keys:
            if old.get(key) == new.get(key):
                continue
            left, right = str(old.get(key)), str(new.get(key))
            i = next((i for i, (a, b) in enumerate(zip(left, right)) if a != b),
                     min(len(left), len(right)))
            area = slice(max(0, i - 30), i + 55)
            turn = 0 if key == 'initial' else old['turn']
            raise ValueError(f'turn {turn} {key} mismatch at {i}: '
                             f'{left[area]!r} vs {right[area]!r}')


def summarize(pairs):
    for clock in ('ns', 'cpu_ns'):
        for label, metric in [('first', lambda v: v[0]), ('warm p95', lambda v: percentile(v[1:]))]:
            a, b = ([pair[side][clock] for pair in pairs] for side in ('base', 'new'))
            changes = [metric(y) - metric(x) for x, y in zip(a, b)]
            print(clock, label, 'paired median delta ms', round(median(changes) / 1e6, 3),
                  'faster', sum(d < 0 for d in changes), '/', len(changes))
        for side in ('base', 'new'):
            episodes = [pair[side][clock] for pair in pairs]
            for label, values in [('first', [v[0] for v in episodes]),
                                  ('warm', [n for v in episodes for n in v[1:]])]:
                print(clock, side, label, 'median/p95/p99/max ms',
                      *(round(n / 1e6, 3) for n in (median(values), percentile(values),
                                                    percentile(values, .99), max(values))),
                      'n', len(values))


def describe(rows):
    states = [rows[0]['initial']] + [r['state'] for r in rows]
    return dict(audit=sha256('\n'.join(states).encode()).hexdigest(),
                population=[list(map(int, s.split(maxsplit=2)[:2])) for s in states],
                work=[{k: row[k] for k in FIELDS if k != 'ns'} for row in rows],
                tactics=[row.get('tactics', []) for row in rows])


def first_change(base, new):
    if len(base) != len(new) or any(a['turn'] != b['turn'] for a, b in zip(base, new)):
        raise ValueError('different native turn sequence')
    if base[0]['initial'] != new[0]['initial']:
        raise ValueError('different native starting states')
    return next((a['turn'] for a, b in zip(base, new) if a['state'] != b['state']), None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--baseline', type=Path, required=True)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--layout', choices=TURNS, default='mixed')
    parser.add_argument('--npcs', type=int, choices=(1, 8, 32), default=32)
    parser.add_argument('--seed', type=int, default=211)
    parser.add_argument('--pairs', type=int, required=True)
    parser.add_argument('--same-start', action='store_true',
                        help='allow decisions to differ between builds after identical setup, '
                             'checking each timed run against its own counted replay')
    parser.add_argument('--json', type=Path)
    args = parser.parse_args()
    if args.pairs < 1:
        parser.error('specify at least one pair')
    if args.layout == 'block' and args.npcs != 8:
        parser.error('the block layout has eight humans')
    paths = dict(base=args.baseline.resolve(), new=args.candidate.resolve())
    hashes = {k: digest(v) for k, v in paths.items()}
    print(args.layout, args.npcs, args.seed, hashes, flush=True)

    def run(side, counted):
        print('starting', side, 'counted' if counted else 'timed', time.time_ns(), flush=True)
        return episode(paths[side], args.layout, args.npcs, args.seed, counted, audit=True)

    # Counted replays are for equivalence only. Neither contributes a time.
    references = {side: run(side, True) for side in paths}
    for side, rows in references.items():
        if not sum(row['decisions'] for row in rows) or any(row['unpaid'] for row in rows):
            raise ValueError(f'{side} lacks paid native opportunities or had unpaid actions')
    base, new = references['base'], references['new']
    data = dict(layout=args.layout, npcs=args.npcs, seed=args.seed, binaries=hashes,
                pairs=[], **describe(base))
    if args.same_start:
        first = first_change(base, new)
        data['candidate'] = describe(new)
        data['first_changed_turn'] = first
        print('matched initial state, first changed turn', first, flush=True)
        for side, rows in references.items():
            print(side, 'work', {k: sum(row[k] for row in rows) for k in FIELDS[5:]},
                  'final active', rows[-1]['active'], flush=True)
            for row in rows:
                for event in row.get('tactics', []):
                    print(side, row['turn'], event)
    else:
        verify(base, new, True)
        print('matched work and states', data['audit'], flush=True)
    for i in range(args.pairs):
        pair = dict(order=['new', 'base'] if i % 2 else ['base', 'new'])
        for side in pair['order']:
            start = time.time_ns()
            rows = run(side, False)
            verify(references[side], rows, False)
            pair[side] = dict(start=start, end=time.time_ns(),
                              ns=[r['ns'] for r in rows], cpu_ns=[r['cpu_ns'] for r in rows])
            print(i + 1, side, 'first / warm p95 ms',
                  *(round(n / 1e6, 3) for n in (rows[0]['ns'], percentile(pair[side]['ns'][1:]))),
                  flush=True)
        data['pairs'].append(pair)
        if args.json:
            atomic_json(args.json, data)
    if any(digest(v) != hashes[k] for k, v in paths.items()):
        raise ValueError('binary changed')
    summarize(data['pairs'])


if __name__ == '__main__':
    main()
