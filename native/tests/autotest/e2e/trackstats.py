#!/usr/bin/env python3
"""trackstats.py [--reach R] [--after T] track.csv...

Reads bottrack CSVs (host_autotest.cpp "bottrack start": t,bot,x,y,z,vy,vh,gap,state,nearest,los,stuck)
and prints per file:
  hanging      share of bot samples classified HANG (in the air, vertical speed within +-40)
  hang runs    share of HANG samples in runs of two or more (0.2 s or longer in the air without
               falling or rising: a bot held in the air). A single HANG sample is what the start of
               every fall and the top of every jump look like at 100 ms sampling: the speed averaged
               over the interval is still under 40.
  stuck        share of samples with the stuck flag (no 40-unit progress for 3 s, no enemy within 150)
With --reach R: per bot the first time (after --after T, default the first sample) it is within R of
the player in three dimensions, and its height then.
"""
import csv
import math
import sys
from collections import defaultdict


def main(argv):
    reach = None
    after = None
    files = []
    i = 0
    while i < len(argv):
        if argv[i] == '--reach':
            reach = float(argv[i + 1]); i += 2
        elif argv[i] == '--after':
            after = float(argv[i + 1]); i += 2
        else:
            files.append(argv[i]); i += 1
    if not files:
        print(__doc__)
        return 2
    for path in files:
        bots = defaultdict(list)
        player = []
        with open(path, newline='') as f:
            for r in csv.DictReader(f):
                t = float(r['t'])
                if r['bot'] == 'player':
                    player.append((t, float(r['x']), float(r['y']), float(r['z'])))
                elif r['state'] and r['state'] != '-':
                    bots[r['bot']].append((t, r['state'], r['stuck'] == '1', float(r['x']), float(r['y']), float(r['z'])))
        n = hang = runs = stuck = fall = 0
        for name, v in bots.items():
            states = [s[1] for s in v]
            n += len(v)
            stuck += sum(1 for s in v if s[2])
            fall += states.count('fall')
            for k, s in enumerate(states):
                if s != 'HANG':
                    continue
                hang += 1
                if (k > 0 and states[k - 1] == 'HANG') or (k + 1 < len(states) and states[k + 1] == 'HANG'):
                    runs += 1
        n = max(n, 1)
        print('%s: %d bot samples: hanging %.2f%% (in runs of 2+: %.2f%%), falling %.2f%%, stuck>3s %.2f%%'
              % (path, n, 100.0 * hang / n, 100.0 * runs / n, 100.0 * fall / n, 100.0 * stuck / n))
        if reach is not None and player:
            for name, v in bots.items():
                start = after if after is not None else v[0][0]
                hit = None
                for (t, st, sk, x, y, z) in v:
                    if t < start:
                        continue
                    p = min(player, key=lambda q: abs(q[0] - t))
                    d = math.sqrt((x - p[1]) ** 2 + (y - p[2]) ** 2 + (z - p[3]) ** 2)
                    if d <= reach:
                        hit = (t, d, y, p[2])
                        break
                if hit:
                    print('  %s: within %.0f of the player at t %.2f (%.1f s after %.2f), %.0f away, bot y %.0f, player y %.0f'
                          % (name, reach, hit[0], hit[0] - start, start, hit[1], hit[2], hit[3]))
                else:
                    print('  %s: never within %.0f of the player after %.2f' % (name, reach, start))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
