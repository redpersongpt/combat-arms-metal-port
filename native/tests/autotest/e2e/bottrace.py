#!/usr/bin/env python3
"""bottrace.py [--max-air PCT] [--max-stuck PCT] bottrace.csv

Reads the bot locomotion trace (game/compat/native_bot_trace.h, one row per bot every 0.25 s) and
prints per bot:
  air      share of living samples with the feet more than 8 units above the floor below while the
           bot neither falls nor rises (vertical speed within +-40 units/s): hanging in the air
  fall     share of samples falling (feet above the floor and going down); rise: going up (a hop)
  stuck    share of living samples where the bot wanted to go somewhere (nav note chase / roam / the
           fallback: no target or a target more than 200 units away) for the last 3 s and stayed
           within 32 units of where it was 3 s before; episodes = runs of such samples
  inplace  share of samples with a run / walk lower-body animation while the horizontal speed is
           below 15 units/s before and after the sample; slide = above 60 units/s with a standing pose
Exit code 1 when a bot's air share is above --max-air or the overall stuck share above --max-stuck.
"""
import csv
import math
import sys
from collections import Counter, defaultdict

AIR_GAP = 8.0
FALL_VY = -40.0
STUCK_WINDOW = 3.0
STUCK_DIST = 32.0


def wants_move(row):
    nav = row['nav']
    if nav and nav != '-':
        return nav.split(':')[0] in ('chase', 'roam', 'route', 'search', 'unstick', 'fall', 'blocked', 'wait')
    return row['target'] == '0' or float(row['targetdist']) > 200.0


def is_run_anim(name):
    # lower-body tracker names: LST stand, LRRF / LRF... run, LW.. walk, LD.. dash, LJ.. jump
    if len(name) >= 2 and name[0] == 'L' and name[1] in 'RWDJ':
        return True
    n = name.lower()
    return any(k in n for k in ('run', 'walk', 'dash', 'sprint'))


def main(argv):
    max_air = max_stuck = None
    args = []
    i = 0
    while i < len(argv):
        if argv[i] == '--max-air':
            max_air = float(argv[i + 1]); i += 2
        elif argv[i] == '--max-stuck':
            max_stuck = float(argv[i + 1]); i += 2
        else:
            args.append(argv[i]); i += 1
    if len(args) != 1:
        print(__doc__)
        return 2
    rows = defaultdict(list)
    with open(args[0], newline='') as f:
        for r in csv.DictReader(f):
            for k in ('t', 'x', 'y', 'z', 'gap', 'targetdist'):
                r[k] = float(r[k])
            rows[int(r['bot'])].append(r)
    if not rows:
        print('bottrace: no samples')
        return 1
    total_alive = total_stuck = 0
    worst_air = 0.0
    bad = []
    t0 = min(r['t'] for v in rows.values() for r in v)
    t1 = max(r['t'] for v in rows.values() for r in v)
    print('bottrace: %d bots, %.0f s (%.1f .. %.1f)' % (len(rows), t1 - t0, t0, t1))
    for bot in sorted(rows):
        v = rows[bot]
        alive = air = fall = rise = stuck = inplace = slide = moving = episodes = 0
        path = 0.0
        in_episode = False
        longest = cur = 0.0
        anims_moving, anims_still, navs = Counter(), Counter(), Counter()
        airspots = []
        for i, r in enumerate(v):
            if r['alive'] != '1':
                in_episode = False
                continue
            alive += 1
            navs[r['nav'].split(':')[0]] += 1
            prev = v[i - 1] if i > 0 and v[i - 1]['alive'] == '1' and r['t'] - v[i - 1]['t'] < 0.6 else None
            nxt = v[i + 1] if i + 1 < len(v) and v[i + 1]['alive'] == '1' and v[i + 1]['t'] - r['t'] < 0.6 else None
            vy = hs = 0.0
            ref = nxt or prev
            if ref is not None and ref is not r:
                a, b = (r, nxt) if nxt else (prev, r)
                dt = max(b['t'] - a['t'], 1e-3)
                vy = (b['y'] - a['y']) / dt
                hs = math.hypot(b['x'] - a['x'], b['z'] - a['z']) / dt
                if hs > 2000:   # a respawn / teleport, not movement
                    hs = vy = 0.0
            if prev is not None:
                step = math.hypot(r['x'] - prev['x'], r['z'] - prev['z'])
                if step < 500:
                    path += step
            if r['gap'] > AIR_GAP:
                if vy < FALL_VY:
                    fall += 1
                elif vy > -FALL_VY:
                    rise += 1
                else:
                    air += 1
                    airspots.append((r['t'], r['x'], r['y'], r['z'], r['gap'], r['nav']))
            runanim = is_run_anim(r['anims'].split('|')[-1])
            # the animation is sampled at one moment, the speed over the interval after it: judge the
            # pose only where the intervals before and after agree (not at a start or a stop)
            hs_before = None
            if prev is not None:
                hs_before = math.hypot(r['x'] - prev['x'], r['z'] - prev['z']) / max(r['t'] - prev['t'], 1e-3)
            if hs > 60:
                moving += 1
            if hs_before is None or nxt is None or (hs > 60) != (hs_before > 60) or (hs < 15) != (hs_before < 15):
                pass
            elif hs > 60:
                anims_moving[r['anims']] += 1
                if not runanim:
                    slide += 1
            elif hs < 15:
                anims_still[r['anims']] += 1
                if runanim:
                    inplace += 1
            # stuck: wanted to move for the whole window and stayed near the position 3 s before
            is_stuck = False
            if wants_move(r):
                j = i
                ok = True
                while j > 0 and r['t'] - v[j - 1]['t'] <= STUCK_WINDOW + 1e-3:
                    j -= 1
                    if v[j]['alive'] != '1' or not wants_move(v[j]):
                        ok = False
                        break
                if ok and r['t'] - v[j]['t'] >= STUCK_WINDOW - 0.3:
                    far = max(math.hypot(v[k]['x'] - r['x'], v[k]['z'] - r['z']) for k in range(j, i + 1))
                    is_stuck = far < STUCK_DIST
            if is_stuck:
                stuck += 1
                if not in_episode:
                    episodes += 1
                    cur = 0.0
                in_episode = True
                cur += 0.25
                longest = max(longest, cur + STUCK_WINDOW)
            else:
                in_episode = False
        total_alive += alive
        total_stuck += stuck
        pa = 100.0 * air / max(alive, 1)
        worst_air = max(worst_air, pa)
        print('bot %2d: %4d alive samples, path %6.0f units, moving %5.1f %%, air %5.2f %%, fall %5.2f %%, rise %5.2f %%, '
              'stuck %5.2f %% (%d episodes, longest %.1f s), inplace %5.2f %%, slide %5.2f %%' % (
                  bot, alive, path, 100.0 * moving / max(alive, 1), pa, 100.0 * fall / max(alive, 1), 100.0 * rise / max(alive, 1),
                  100.0 * stuck / max(alive, 1), episodes, longest, 100.0 * inplace / max(alive, 1),
                  100.0 * slide / max(alive, 1)))
        print('        nav: %s' % ', '.join('%s %d' % kv for kv in navs.most_common(6)))
        if anims_moving:
            print('        moving anims: %s' % ', '.join('%s %d' % kv for kv in anims_moving.most_common(3)))
        if anims_still:
            print('        still anims:  %s' % ', '.join('%s %d' % kv for kv in anims_still.most_common(3)))
        for spot in airspots[:3]:
            print('        air at t=%.2f (%.0f %.0f %.0f) gap %.0f nav %s' % spot)
        if max_air is not None and pa > max_air:
            bad.append('bot %d air %.2f %% > %.2f %%' % (bot, pa, max_air))
    ps = 100.0 * total_stuck / max(total_alive, 1)
    print('all bots: air worst %.2f %%, stuck %.2f %% of %d living samples' % (worst_air, ps, total_alive))
    if max_stuck is not None and ps > max_stuck:
        bad.append('stuck %.2f %% > %.2f %%' % (ps, max_stuck))
    if bad:
        print('bottrace: FAIL ' + '; '.join(bad))
        return 1
    print('bottrace: OK')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
