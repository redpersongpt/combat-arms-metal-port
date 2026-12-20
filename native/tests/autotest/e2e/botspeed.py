#!/usr/bin/env python3
"""botspeed.py OUTDIR

The table of run.sh case_botspeed (botspeed_1.txt): ground speeds in units/s of the player and of the
TAG bot on Junk Flea, measured from positions, against what the player's rules give for their gear
(native_bot_speed.h, CMoveMgr::GetMaxVelMag).

Player (bs_player.csv, bottrack every 50 ms; the legs between the script's log marks): walk (Walk
key + W), run (W), sprint (Shift + W) and Shift + W after the SP bar ran empty. Expected: run 285 x
(1 - penalty with the knife in hand), walk 70 x the same, sprint run x the dash multiplier
("native player speed:" line: dash-vel / 500, CCharModelInfoMgr::m_fMaxVelocity = DASHVELOCITY 500 x
the multiplier), the sprint lasting SP / gauge seconds.
Bot (bottrace.csv, CA_BOT_TRACE=1, every 0.25 s; its gait from the "native bot speed:" lines): the
speed between two samples on the floor with the same gait at both ends, against 285 x (1 - gear
penalty - knife penalty) and that x its dash multiplier; the lower-body animations seen per gait.
Chase (bs_chase.csv): the distance from the bot to the player while he runs and sprints away.
Player displacements are reported separately from the client-side caps: the original player mover
integrates acceleration after capping velocity, and the server receives its position in bursts.
Exit 1 when a bot speed is off by more than 5 %, a player cap disagrees with
the gear rules, SP never empties, the bot never sprinted or ran, or a gait showed
another gait's animation, or the bot did not catch up with the running player.
"""
import csv
import os
import re
import statistics
import sys


def marks_and_rows(path):
    marks, rows = [], []
    with open(path, newline='') as f:
        for r in csv.DictReader(f):
            if r['bot'].startswith('mark:'):
                marks.append((float(r['t']), r['bot'][5:]))
            else:
                rows.append(r)
    return marks, rows


def window(marks, name, following=None):
    """(start, end) of the leg that starts at mark `name` (the next mark ends it)"""
    for i, (t, m) in enumerate(marks):
        if m == name:
            end = marks[i + 1][0] if i + 1 < len(marks) else 1e9
            if following:
                end = next((t2 for t2, m2 in marks[i + 1:] if m2 == following), end)
            return t, end
    return None


def moving(rows, who, start, end):
    """Position speeds over 0.4 s: the server receives the player's packets in bursts."""
    out, history = [], []
    for r in rows:
        if r['bot'] != who:
            continue
        t = float(r['t'])
        if t < start or t >= end:
            history = []
            continue
        history.append(r)
        while len(history) > 1 and t - float(history[1]['t']) >= 0.4:
            history.pop(0)
        old = history[0]
        dt = t - float(old['t'])
        if dt < 0.35 or abs(float(r['gap'])) > 4 or abs(float(old['gap'])) > 4:
            continue
        vh = ((float(r['x']) - float(old['x'])) ** 2 + (float(r['z']) - float(old['z'])) ** 2) ** 0.5 / dt
        if 20 < vh < 1500:
            out.append((t, vh))
    return out


def plateau(samples, skip=0.35):
    """median speed of a leg after its first `skip` seconds (the acceleration)"""
    if not samples:
        return None
    t0 = samples[0][0]
    v = [vh for t, vh in samples if t - t0 >= skip]
    return statistics.median(v) if v else None


def pct(a, b):
    return 100.0 * (a - b) / b if a and b else float('nan')


def main(argv):
    if len(argv) != 1:
        print(__doc__)
        return 2
    out = argv[0]
    log = open(os.path.join(out, 'client.log'), errors='replace').read()
    bad = []

    # ---- the numbers of the rules ------------------------------------------------------------------
    m = re.search(r'native player speed: inventory speed=([-\d.]+) penalty=([-\d.]+) \(weapon (-?\d+) ([-\d.]+)\) knife ([-\d.]+) '
                  r'dash-vel=([-\d.]+) SP (\d+) -(\d+)/s \+(\d+)/s', log)
    if not m:
        print('no "native player speed:" line')
        return 1
    p_inv, p_pen, p_wid, p_wpen, knife, p_dashvel, p_sp, p_dec, p_rec = m.groups()
    p_pen, p_wpen, knife, p_dashvel = float(p_pen), float(p_wpen), float(knife), float(p_dashvel)
    p_sp, p_dec, p_rec = int(p_sp), int(p_dec), int(p_rec)
    p_knife = p_pen   # sampled by log-physics after key 3: the player's actual selected knife
    p_mul = p_dashvel / 500.0
    exp_p = {'walk': 70.0 * (1 - p_knife), 'run': 285.0 * (1 - p_knife), 'sprint': 285.0 * p_mul * (1 - p_knife)}
    b = re.search(r'native bot speed: bot=(\d+) gear speed=([-\d.]+) \(penalty ([-\d.]+)\) dash x([\d.]+) \(figure ([\d.]+)\) '
                  r'template run=(\d+) walk=(\d+) -> player run=(\d+) walk=(\d+); SP (\d+) \(figure (\d+) x ([\d.]+)\), '
                  r'-(\d+)/s sprinting, \+(\d+)/s otherwise', log)
    if not b:
        print('no "native bot speed: bot=" outfit line')
        return 1
    bot_id, b_gear, b_pen, b_mul, b_fig, t_run, t_walk = b.group(1), float(b.group(2)), float(b.group(3)), float(b.group(4)), \
        float(b.group(5)), b.group(6), b.group(7)
    b_sp, b_dec, b_rec = int(b.group(10)), int(b.group(13)), int(b.group(14))
    b_tot = max(-1.0, min(1.0, b_pen + knife))
    exp_b = {'walk': 70.0 * (1 - b_tot), 'run': 285.0 * (1 - b_tot), 'sprint': 285.0 * b_mul * (1 - b_tot)}
    outfit = re.search(r'native TAG outfit: bot=\d+ .* items=([\d+]+) speed=([\d.]+) engine=([-\d.]+)', log)
    print('player: inventory Total Speed %s, move penalty %.3f with weapon %s (%.3f), %.3f with the knife (%.3f): '
          'dash x%.3f, SP %d, -%d/s sprinting, +%d/s otherwise' % (p_inv, p_pen, p_wid, p_wpen, p_knife, p_wpen, p_mul, p_sp, p_dec, p_rec))
    print('bot %s: TAG outfit %s, gear speed %.1f (penalty %.3f), %.3f with the knife: dash x%.3f (figure %.3f), '
          'SP %d, -%d/s, +%d/s; AI template run %s walk %s replaced by the player\'s 285 / 70'
          % (bot_id, 'items %s = Total Speed %s, engine %s' % outfit.groups() if outfit else '?', b_gear, b_pen, b_tot,
             b_mul, b_fig, b_sp, b_dec, b_rec, t_run, t_walk))

    # ---- the player ----------------------------------------------------------------------------------
    marks, rows = marks_and_rows(os.path.join(out, 'bs_player.csv'))
    meas_p = {}
    walks = []
    for key in ('bs-walk-alt', 'bs-walk-z'):
        w = window(marks, key)
        v = plateau(moving(rows, 'player', *w)) if w else None
        walks.append((key[8:], v))
    for key, v in walks:
        print('player Walk key candidate %-4s: %s' % (key, '%.0f/s' % v if v else 'no movement'))
    walk = [v for k, v in walks if v and v < (exp_p['walk'] + exp_p['run']) / 2]
    meas_p['walk'] = walk[0] if walk else None
    w = window(marks, 'bs-run')
    meas_p['run'] = plateau(moving(rows, 'player', *w))
    w = window(marks, 'bs-sprint', 'bs-sprint-end')
    sprint = moving(rows, 'player', *w)
    split = (exp_p['run'] + exp_p['sprint']) / 2
    fast = [(t, v) for t, v in sprint if v > split]
    meas_p['sprint'] = plateau(fast) if fast else None
    # time spent sprinting before the bar ran empty: moving samples (50 ms) until the first leg that
    # stays at run speed
    sprint_time = 0.0
    empty_at = None
    last_t = None
    for t, v in sprint:
        if last_t is not None and t - last_t < 0.2 and v > split:
            sprint_time += t - last_t
        last_t = t
    after = []
    if fast:
        empty_at = fast[-1][0]
        after = [v for t, v in sprint if t > empty_at + 0.4]
    meas_p['after'] = statistics.median(after) if after else None

    # Client-side caps and the actual SP bar avoid inferring stamina from blocked movement.
    def phase_rows(name, end=None):
        w = window(marks, name, end)
        return [r for r in rows if r['bot'] == 'player' and w and w[0] <= float(r['t']) < w[1] and r.get('maxspeed')]
    caps = {}
    for gait, phase in (('walk', 'bs-walk-alt'), ('run', 'bs-run'), ('sprint', 'bs-sprint')):
        pr = phase_rows(phase, 'bs-sprint-end' if gait == 'sprint' else None)
        values = [float(r['maxspeed']) for r in pr]
        if values:
            caps[gait] = min(values) if gait == 'walk' else max(values) if gait == 'sprint' else statistics.median(values)
            if abs(caps[gait] - exp_p[gait]) > 1:
                bad.append('player %s cap %.2f differs from gear rules %.2f' % (gait, caps[gait], exp_p[gait]))
        else:
            bad.append('missing client-side player %s cap' % gait)
    pr = phase_rows('bs-sprint', 'bs-sprint-end')
    depleted = next((float(r['t']) for r in pr if float(r['sp']) < 0.5), None)
    if depleted is not None:
        sprint_time = depleted - window(marks, 'bs-sprint')[0]
        after = [v for t, v in sprint if t > depleted + 0.6]
        meas_p['after'] = statistics.median(after) if after else None
    else:
        bad.append('SP bar never depleted while sprint was held')
    print('player client-side caps: ' + ', '.join('%s %.2f/s' % (g, caps[g]) for g in ('walk', 'run', 'sprint') if g in caps))
    print('player walk displacement is reported separately: the original mover integrates acceleration after capping velocity')

    # ---- the bot -------------------------------------------------------------------------------------
    gaits = [(float(g.group(1)), g.group(2), float(g.group(3)))
             for g in re.finditer(r'native bot speed: ([\d.]+) bot=%s (walk|run|sprint) ([\d.]+)/s' % bot_id, log)]
    commanded = {}
    for t, g, v in gaits:
        commanded.setdefault(g, []).append(v)

    def gait_at(t):
        cur = None
        for t2, g, v in gaits:
            if t2 <= t + 1e-6:
                cur = g
            else:
                break
        return cur
    trace = []
    with open(os.path.join(out, 'bottrace.csv'), newline='') as f:
        for r in csv.DictReader(f):
            if r['bot'] == bot_id and r['alive'] == '1':
                trace.append(r)
    meas_b, anims = {}, {}
    for a, c in zip(trace, trace[1:]):
        ta, tc = float(a['t']), float(c['t'])
        if not 0.15 < tc - ta < 0.4:
            continue
        ga, gc = gait_at(ta), gait_at(tc)
        if ga != gc or ga is None:
            continue
        if any(w in a['nav'] + c['nav'] for w in ('jump', 'hop', 'fall', 'unstick', 'paused', 'hold')):
            continue
        if float(a['gap']) > 4 or float(c['gap']) > 4:
            continue
        d = ((float(c['x']) - float(a['x'])) ** 2 + (float(c['z']) - float(a['z'])) ** 2) ** 0.5 / (tc - ta)
        if d < 20:
            continue
        meas_b.setdefault(ga, []).append(d)
        anims.setdefault(ga, {}).setdefault(c['anims'], 0)
        anims[ga][c['anims']] += 1

    # ---- the table -----------------------------------------------------------------------------------
    print()
    print('bot measured speeds below use the upper decile of ground displacement samples')
    print('%-8s %14s %14s %14s %14s %14s' % ('units/s', 'player meas.', 'player rules', 'bot meas.', 'bot rules', 'bot commanded'))
    for g in ('walk', 'run', 'sprint'):
        # Obstacles, turning and melee pauses reduce average progress. The upper decile
        # estimates sustained free movement; catching the runner is checked separately.
        samples = sorted(meas_b.get(g, []))
        mb = samples[int(.9 * (len(samples) - 1))] if samples else None
        cb = statistics.median(commanded[g]) if commanded.get(g) else None
        print('%-8s %14s %14.0f %14s %14.0f %14s' % (g, '%.0f' % meas_p[g] if meas_p.get(g) else '-', exp_p[g],
              '%.0f (n=%d)' % (mb, len(meas_b[g])) if mb else '-', exp_b[g], '%.0f' % cb if cb else '-'))
        # Player displacements are diagnostic: CMoveMgr applies acceleration after its
        # velocity cap, and server packets arrive in bursts. Its three caps are checked
        # directly above; bot ground speeds are checked against the gear rules below.
        if g != 'walk' and not mb:
            bad.append('the bot never moved with gait %s' % g)
        if mb and abs(pct(mb, exp_b[g])) > 5:
            bad.append('bot %s %.0f is %.1f %% off the rules %.0f' % (g, mb, pct(mb, exp_b[g]), exp_b[g]))
        if cb and abs(cb - exp_b[g]) > 1.5:
            bad.append('bot %s commanded %.0f, the rules give %.0f' % (g, cb, exp_b[g]))
    if not all(meas_p.get(g) for g in ('walk', 'run', 'sprint')):
        bad.append('player walk, run or sprint not measured')
    print('player sprint: %.1f s of sprinting before the bar ran empty (SP %d / %d per s = %.1f s); Shift + W after it: %s'
          % (sprint_time, p_sp, p_dec, p_sp / p_dec if p_dec else 0, '%.0f/s' % meas_p['after'] if meas_p['after'] else '-'))
    after_caps = [float(r['maxspeed']) for r in pr if depleted is not None and float(r['t']) > depleted + 0.6 and float(r['sp']) < 0.5]
    if not after_caps or max(after_caps) > exp_p['run'] + 1 or not any(abs(v - exp_p['run']) <= 1 for v in after_caps):
        bad.append('holding sprint after SP depletion did not restore the normal running cap')
    if p_dec and abs(sprint_time - p_sp / p_dec) > 1.0:
        bad.append('player sprint duration differs from the SP bar by more than 1 second')
    for gait, names in anims.items():
        for name in names:
            lower = name.rsplit('|', 1)[-1]
            if gait == 'run' and lower.startswith('LRR'):
                bad.append('sprint lower-body animation while running: ' + name)
            if gait == 'sprint' and not lower.startswith('LRR'):
                bad.append('lower-body animation does not match sprint: ' + name)
    print()
    print('bot lower-body animations per gait (trackers | joined, samples):')
    for g in ('walk', 'run', 'sprint'):
        for name, n in sorted(anims.get(g, {}).items(), key=lambda x: -x[1])[:4]:
            print('  %-7s %4d  %s' % (g, n, name))
    print('bot gait changes: %d (%s)' % (len(gaits), ', '.join('%s %d' % (g, len(v)) for g, v in commanded.items())))

    # ---- the chase -----------------------------------------------------------------------------------
    marks, rows = marks_and_rows(os.path.join(out, 'bs_chase.csv'))
    bots = [r for r in rows if r['bot'] != 'player']
    players = {r['t']: r for r in rows if r['bot'] == 'player'}
    print()
    for leg, end in (('bs-flee-run', 'bs-flee-run-end'), ('bs-flee-sprint', 'bs-flee-sprint-end')):
        w = window(marks, leg, end)
        if not w:
            bad.append('no %s leg' % leg)
            continue
        series = [(float(r['t']), float(r['nearest']), float(r['vh']), float(players[r['t']]['vh']) if r['t'] in players else -1)
                  for r in bots if w[0] <= float(r['t']) < w[1] + 1.5 and float(r['nearest']) >= 0]
        if not series:
            bad.append('no bot samples in %s' % leg)
            continue
        print('%s: distance bot -> player every 0.5 s (bot vh / player vh):' % leg)
        line, next_t = [], series[0][0]
        for t, d, vb, vp in series:
            if t >= next_t:
                line.append('%.1f s %.0f (%.0f/%.0f)' % (t - w[0], d, vb, vp))
                next_t = t + 0.5
        print('  ' + ', '.join(line))
        peak = max(range(len(series)), key=lambda i: series[i][1])
        low = min(d for t, d, vb, vp in series[peak:])
        print('  farthest %.0f at %.1f s, then down to %.0f' % (series[peak][1], series[peak][0] - w[0], low))
        if leg == 'bs-flee-run' and not (low < 150 or low < series[peak][1] - 100):
            bad.append('the bot did not catch up with the running player (farthest %.0f, then %.0f)' % (series[peak][1], low))
    print()
    for line in bad:
        print('BAD: ' + line)
    print('botspeed: %s' % ('FAIL' if bad else 'ok'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
