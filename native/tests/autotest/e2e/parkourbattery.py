#!/usr/bin/env python3
"""parkourbattery.py gen SPOTS TEMPLATE OUT [--trials N] [--follow-trials N] [--order trail|plan] [--only ID,...]
   parkourbattery.py report CLIENT_LOG OUTDIR SPOTS

The parkour battery of the bots' climbing on Junk Flea (TAG, one knife bot; run.sh case parkourbattery).

gen: the autotest script. TEMPLATE (parkourbattery_1.txt) gets the battery in place of its @BLOCKS@ line.
For every "spot" of SPOTS (parkourbattery_spots.txt), with the bot held at the spot's first release point:
  the proof: the player is put on the ground at the route's start, find-perch plans his way onto the spot
  ("to": jumps up to the spot's max jump, gap jumps with "gaps") and walk-perch walks it with the keys
  (W, the view turned onto each leg, space for each jump, the duck key for a jump higher than 40);
  at-spot logs whether he stands on it;
  the trials: the player put on the spot, the bot held at a release point (500..900 away on the ground;
  the spot's release points in turn), bottrack, the bot let go, wait-reach (30 s, success: the bot within
  64 of him on the floor plane, standing with its feet within 16 of his, or the player dies), on success the AI
  frozen and a screenshot from the player's view turned onto the bot.
  --order trail (default): the proof first, so the bot has the player's own jumps (his trail) to the
  spot; --order plan: the trials first with the player put on the spot (no trail of his onto it, only
  the planned jumps), the proof after them.
For every "follow" route: per trial the player is put at the route's start with the bot held behind
him, the bot is let go as he starts the leg named by release=<k> (default 1), the player walks and
jumps the route onto the spot, then wait-reach as above (the bot's jumps on the player's own trail are
logged: "native bot nav: ... jumps (trail").

report: per trial and per spot from the client log (the battery's log lines, wait-reach results, the
"native bot nav:" lines of CA_BOT_TRACE=1) and the trials' bottrack CSVs: reached / not reached, time,
the bot's jumps (planned up / gap, trail), landings and misses, its highest feet, how close it came, and
a failure mode: does-not-jump, misses (its jumps fail), climbs-partway, up-elsewhere (on a raised floor
at his height but not to him), loops (runs a long way without getting closer), stuck, hangs, lost
(ends far away), player-left (the player did not stay on the spot). One "parkourbattery:" line per spot.

SPOTS lines (# comments):
  spot   <id> <x y z> <sx sy sz> <maxjump> <flags> <description>
  follow <id> <x y z> <sx sy sz> <maxjump> <flags> <description>
  release <id> <bx by bz>
x y z: the spot (feet), sx sy sz: the route's start on the ground (feet), maxjump: the highest jump up
of the route (44 plain, 54 crouched), flags: "-" or a comma list of gaps (gap jumps may be planned),
climb (no walking off ledges deeper than 30: a ledge lower down is jumped onto across its gap),
release=<k> (follow: the bot let go as the player starts leg k of the first part of the route).
"""
import csv
import math
import os
import re
import statistics
import sys


def parse_spots(path):
    spots, order = {}, []
    for raw in open(path):
        line = raw.split('#', 1)[0].strip()
        if not line:
            continue
        f = line.split()
        if f[0] in ('spot', 'follow'):
            s = {
                'kind': f[0], 'id': f[1],
                'spot': tuple(float(v) for v in f[2:5]),
                'start': tuple(float(v) for v in f[5:8]),
                'maxjump': float(f[8]),
                'flags': [] if f[9] == '-' else f[9].split(','),
                'desc': ' '.join(f[10:]),
                'release': [], 'via': [],
            }
            spots[s['id']] = s
            order.append(s['id'])
        elif f[0] in ('release', 'via'):
            spots[f[1]][f[0]].append(tuple(float(v) for v in f[2:5]))
        else:
            raise SystemExit('parkourbattery: unknown line in %s: %s' % (path, raw.strip()))
    for sid in order:
        if not spots[sid]['release']:
            raise SystemExit('parkourbattery: spot %s has no release point' % sid)
    return spots, order


def flat(a, b):
    return math.hypot(a[0] - b[0], a[2] - b[2])


def xyz(p):
    return '%.0f %.0f %.0f' % p


def gen(argv):
    spots_path, template, out = argv[0], argv[1], argv[2]
    trials, ftrials, order, only = 3, 4, 'trail', None
    i = 3
    while i < len(argv):
        if argv[i] == '--trials':
            trials = int(argv[i + 1]); i += 2
        elif argv[i] == '--follow-trials':
            ftrials = int(argv[i + 1]); i += 2
        elif argv[i] == '--order':
            order = argv[i + 1]; i += 2
        elif argv[i] == '--only':
            only = argv[i + 1].split(','); i += 2
        else:
            raise SystemExit('parkourbattery gen: unknown option ' + argv[i])
    spots, ids = parse_spots(spots_path)
    lines = ['log battery begin order %s trials %d follow-trials %d' % (order, trials, ftrials)]

    def plan(s, to=None, radius=4000):
        gaps = ' gaps' if 'gaps' in s['flags'] else ''
        climb = ' fall 30' if 'climb' in s['flags'] else ''
        return 'find-perch 1 %.0f %d 60 1%s%s soft to %s' % (s['maxjump'], radius, gaps, climb, xyz(to or s['spot']))

    def proof(s):
        # the player walks and jumps from the start onto the spot; a second try from the start when the
        # first one did not get him there (skip-if-on)
        sid = s['id']
        walk = []
        for to in s['via'] + [s['spot']]:
            walk += [plan(s, to), 'walk-perch 8000 soft']
        tries = []
        for n in (1, 2):
            tries += ['wait-alive 20000', 'place player %s feet' % xyz(s['start']),
                      'sleep 1500'] + walk + [
                      'sleep 600',
                      'at-spot %s 40 16 %s/proof%d' % (xyz(s['spot']), sid, n)]
        second = len(tries) // 2
        # the screenshot looks down at the top he stands on (a point 90 toward the start, 30 under his feet)
        dx, dz = s['start'][0] - s['spot'][0], s['start'][2] - s['spot'][2]
        dl = max(1.0, math.hypot(dx, dz))
        look = (s['spot'][0] + 90 * dx / dl, s['spot'][1] - 30, s['spot'][2] + 90 * dz / dl)
        return (['log battery proof %s begin' % sid, 'hold-bots on %s feet' % xyz(s['release'][0])] + tries[:second] +
                ['skip-if-on %d' % (len(tries) - second)] + tries[second:] +
                ['face-point %s 2000' % xyz(look), 'screenshot bat_%s_proof.png' % sid])

    def success_shot(name):
        return ['skip-unless-reached 4',
                'server-trigger TDMGameControl AIFREEZE 1',
                'aim-ai 700',
                'screenshot %s.png' % name,
                'server-trigger TDMGameControl AIFREEZE 0']

    def trial(s, k):
        sid = s['id']
        rel = s['release'][(k - 1) % len(s['release'])]
        return ['log battery trial %s %d begin release %s, %.0f from the spot' % (sid, k, xyz(rel), flat(rel, s['spot'])),
                'hold-bots on %s feet' % xyz(rel),
                'wait-alive 20000', 'place player %s feet' % xyz(s['spot']),
                'server-trigger player CANDAMAGE 0',
                'sleep 1500',
                'at-spot %s 40 16 %s/t%d-start' % (xyz(s['spot']), sid, k),
                'bottrack start bat_%s_t%d.csv 100 player-only' % (sid, k),
                'log battery trial %s %d release' % (sid, k),
                'hold-bots off',
                'wait-reach 30000 64 16 %s/t%d hold 500' % (sid, k),
                'bottrack stop %s/t%d' % (sid, k),
                'log battery trial %s %d end' % (sid, k)] + success_shot('bat_%s_t%d' % (sid, k))

    def follow_trial(s, k):
        sid = s['id']
        rel = s['release'][(k - 1) % len(s['release'])]
        leg = 1
        for fl in s['flags']:
            if fl.startswith('release='):
                leg = int(fl.split('=', 1)[1])
        lines = ['log battery trial %s %d begin release %s, %.0f behind the start' % (sid, k, xyz(rel), flat(rel, s['start'])),
                'hold-bots on %s feet' % xyz(rel),
                'wait-alive 20000', 'place player %s feet' % xyz(s['start']),
                'server-trigger player CANDAMAGE 0',
                'sleep 1500',
                'bottrack start bat_%s_t%d.csv 100 player-only' % (sid, k),
                'log battery trial %s %d release' % (sid, k)]
        # the route leg by leg through its via spots (the first one from the start: the bot let go as
        # the player starts its leg <release>; the next ones planned from where he landed, close by)
        stops = s['via'] + [s['spot']]
        for n, to in enumerate(stops):
            lines += [plan(s, to, 4000 if n == 0 else 400),
                      'walk-perch 8000 soft' + (' release %d' % leg if n == 0 else ''),
                      'at-spot %s 40 16 %s/t%d-via%d' % (xyz(to), sid, k, n)]
        return lines + ['log battery trial %s %d player-up' % (sid, k),
                'at-spot %s 40 16 %s/t%d-start' % (xyz(s['spot']), sid, k),
                'wait-reach 30000 64 16 %s/t%d hold 500' % (sid, k),
                'bottrack stop %s/t%d' % (sid, k),
                'log battery trial %s %d end' % (sid, k)] + success_shot('bat_%s_t%d' % (sid, k))

    for sid in ids:
        if only and sid not in only:
            continue
        s = spots[sid]
        lines.append('log battery spot %s begin %s, %.0f above the start, max jump %.0f%s: %s' % (
            sid, s['kind'], s['spot'][1] - s['start'][1], s['maxjump'], ', gaps' if 'gaps' in s['flags'] else '', s['desc']))
        for rel in s['release']:
            d = flat(rel, s['spot']) if s['kind'] == 'spot' else flat(rel, s['start'])
            if s['kind'] == 'spot' and not 500 <= d <= 900:
                print('parkourbattery gen: warning: %s release %s is %.0f from the spot (500..900 wanted)' % (sid, xyz(rel), d))
        if s['kind'] == 'follow':
            for k in range(1, ftrials + 1):
                lines += follow_trial(s, k)
        else:
            if order != 'plan':
                lines += proof(s)
            for k in range(1, trials + 1):
                lines += trial(s, k)
            if order == 'plan':
                lines += proof(s)
        lines.append('log battery spot %s end' % sid)
    lines.append('log battery end')
    text = open(template).read()
    if '\n@BLOCKS@\n' not in text:
        raise SystemExit('parkourbattery gen: no @BLOCKS@ line in ' + template)
    with open(out, 'w') as f:
        f.write(text.replace('\n@BLOCKS@\n', '\n' + '\n'.join(lines) + '\n'))
    return 0


# ---- report ---------------------------------------------------------------------------------------
RE_AT = re.compile(r'^autotest: at-spot line \d+: (\S+) (on|off): player feet \((-?\d+) (-?\d+) (-?\d+)\), (\d+) from')
RE_REACH = re.compile(r'^autotest: wait-reach line \d+: (\S+) (reached|killed|not-reached|stopped) (\d+\.\d)')
RE_FROM = re.compile(r'on his level from (\d+\.\d)')
RE_KILL = re.compile(r'the nearest bot (-?\d+) away, (-?\d+) higher')
RE_LONGEST = re.compile(r'closest on his level (-?\d+), longest there (\d+\.\d) s')
RE_NR = re.compile(r'closest (-?\d+) at (-?\d+\.\d), on his level first at (-?\d+\.\d), highest bot feet (-?\d+) \(player (-?\d+)\), '
                   r'bot ends at \((-?\d+) (-?\d+) (-?\d+)\), (-?\d+) apart, (-?\d+) higher')
RE_JUMP = re.compile(r'^native bot nav: \S+ bot \S+ jumps \((up|gap|trail)(, crouched)?\) from \((-?\d+) (-?\d+) (-?\d+)\) to \((-?\d+) (-?\d+) (-?\d+)\)')
RE_LAND = re.compile(r'^native bot nav: \S+ bot \S+ (landed|MISSED) at')
RE_PJUMP = re.compile(r'^native bot nav: \S+ player jump .* trail link')
RE_FIND = re.compile(r'^autotest: find-perch line \d+: (perch .*|no way .*)')
RE_LEGS = re.compile(r'^autotest: find-perch: legs:(.*)')
RE_WALK = re.compile(r'^autotest: walk-perch line \d+: (on the perch|bots released.*)')
RE_WALKFAIL = re.compile(r'^autotest: walk-to line \d+: not reached')
RE_WALKJUMP = re.compile(r'^autotest: walk-to line \d+: jump ')
RE_ROUTEJ = re.compile(r'(\d+) jump\(s\) \((\d+) across a gap\)')


def read_track(path):
    bot, player = [], []
    if not os.path.exists(path):
        return bot, player
    with open(path, newline='') as f:
        for r in csv.DictReader(f):
            try:
                t, x, y, z = float(r['t']), float(r['x']), float(r['y']), float(r['z'])
                dims = float(r['dimsy']) if r.get('dimsy') else 50.0
            except (ValueError, KeyError, TypeError):
                continue
            if r['bot'] == 'player':
                player.append((t, x, y - dims, z))
            else:
                bot.append((t, x, y - dims, z, r['state'], r['stuck'] == '1'))
    return bot, player


def classify(tr, spot, start):
    """the failure mode of a trial that did not reach"""
    if tr.get('player_left'):
        return 'player-left'
    nr = tr.get('nr')
    jumps = tr['jumps']
    bot = tr['track']
    ground = start[1]
    top = nr['top'] if nr else (max(b[2] for b in bot) if bot else ground)
    pfeet = nr['pfeet'] if nr else spot[1]
    walked = 0.0
    for a, b in zip(bot, bot[1:]):
        d = math.hypot(b[1] - a[1], b[3] - a[3])
        if d < 200:
            walked += d
    stuck = sum(1 for b in bot if b[5]) / max(1, len(bot))
    hang = sum(1 for b in bot if b[4] == 'HANG') / max(1, len(bot))
    tr['walked'], tr['stuckpct'], tr['hangpct'] = walked, 100 * stuck, 100 * hang
    end_apart = nr['apart'] if nr else -1
    if hang > 0.1:
        return 'hangs'
    if top >= pfeet - 24:
        return 'up-elsewhere'
    if sum(jumps.values()) == 0:
        if stuck > 0.3:
            return 'stuck (no jump)'
        if end_apart > 400:
            return 'lost (no jump, ends %d away)' % end_apart
        return 'does-not-jump'
    if tr['missed'] > 0 and tr['landed'] == 0:
        return 'misses'
    if walked > 2500 and nr and nr['closest'] < end_apart - 150:
        return 'loops'
    if stuck > 0.3:
        return 'stuck'
    if top > ground + 24:
        return 'climbs-partway'
    if tr['missed'] > 0:
        return 'misses'
    return 'jumps-but-stays-down'


def report(argv):
    log, outdir, spots_path = argv[0], argv[1], argv[2]
    spots, ids = parse_spots(spots_path)
    trials = {}       # (sid, k) -> trial
    proofs = {}
    routes = {}
    cur_spot = None
    cur = None        # the trial whose window is open (release .. end)
    pending_route = None
    for raw in open(log, errors='replace'):
        line = raw.rstrip('\n')
        if line.startswith('autotest: battery spot '):
            f = line.split()
            cur_spot = f[3]
            pending_route = None
            continue
        if line.startswith('autotest: battery proof '):
            # the route of the first try (its parts through the via points add up)
            pending_route = routes.setdefault(line.split()[3], {'jumps': 0, 'gaps': 0, 'parts': 0})
            continue
        m = RE_FIND.match(line)
        if m and cur_spot:
            j = RE_ROUTEJ.search(m.group(1))
            if pending_route is not None and j:
                pending_route['jumps'] += int(j.group(1))
                pending_route['gaps'] += int(j.group(2))
                pending_route['parts'] += 1
            # (a follow route is planned part by part in each trial: its jumps add up)
            if cur is not None and j:
                cur['route_jumps'] = cur.get('route_jumps', 0) + int(j.group(1))
                cur['route_gaps'] = cur.get('route_gaps', 0) + int(j.group(2))
            continue
        if line.startswith('autotest: battery trial '):
            f = line.split()
            sid, k, what = f[3], int(f[4]), f[5]
            if what == 'release':
                cur = trials.setdefault((sid, k), {'sid': sid, 'k': k, 'jumps': {'up': 0, 'gap': 0, 'trail': 0},
                                                   'landed': 0, 'missed': 0, 'pjumps': 0, 'walk_fail': 0})
            elif what == 'player-up' and cur:
                cur['player_up_seen'] = True
            elif what == 'end':
                cur = None
            continue
        m = RE_AT.match(line)
        if m:
            label, on = m.group(1), m.group(2) == 'on'
            sid, _, which = label.partition('/')
            if which.startswith('proof'):
                pending_route = None   # (only the first try's route)
                # (two tries at most: on when one of them got him there)
                p = proofs.setdefault(sid, {'on': False, 'tries': 0})
                p['tries'] += 1
                if on and not p['on']:
                    p['on'], p['try'] = True, p['tries']
                p['feet'] = (float(m.group(3)), float(m.group(4)), float(m.group(5)))
            elif which.endswith('-start'):
                k = int(which[1:-len('-start')])
                t = trials.setdefault((sid, k), {'sid': sid, 'k': k, 'jumps': {'up': 0, 'gap': 0, 'trail': 0},
                                                 'landed': 0, 'missed': 0, 'pjumps': 0, 'walk_fail': 0})
                t['start_on'] = on
            continue
        if cur is None:
            continue
        m = RE_JUMP.match(line)
        if m:
            cur['jumps'][m.group(1)] += 1
            continue
        m = RE_LAND.match(line)
        if m:
            cur['landed' if m.group(1) == 'landed' else 'missed'] += 1
            continue
        if RE_PJUMP.match(line):
            cur['pjumps'] += 1
            continue
        if RE_WALKFAIL.match(line):
            cur['walk_fail'] += 1
            continue
        if RE_WALKJUMP.match(line):
            cur['player_keys'] = cur.get('player_keys', 0) + 1
            continue
        if 'the player left his place' in line:
            cur['player_left'] = True
            continue
        m = RE_REACH.match(line)
        if m:
            cur['result'], cur['time'] = m.group(2), float(m.group(3))
            f = RE_FROM.search(line)
            if f:
                cur['from'] = float(f.group(1))
            k = RE_KILL.search(line)
            if k:
                cur['kill'] = (float(k.group(1)), float(k.group(2)))
            lg = RE_LONGEST.search(line)
            if lg:
                cur['longest'] = (float(lg.group(1)), float(lg.group(2)))
            n = RE_NR.search(line)
            if n:
                cur['nr'] = {'closest': float(n.group(1)), 'closest_at': float(n.group(2)), 'level_at': float(n.group(3)),
                             'top': float(n.group(4)), 'pfeet': float(n.group(5)),
                             'end': (float(n.group(6)), float(n.group(7)), float(n.group(8))),
                             'apart': float(n.group(9)), 'below': float(n.group(10))}
    out = []
    total = reached_total = invalid_total = killed_total = 0
    follow_total = follow_up = follow_trail = follow_invalid = 0
    for sid in ids:
        s = spots[sid]
        ks = sorted(k for (i, k) in trials if i == sid)
        if not ks and sid not in proofs:
            continue
        height = s['spot'][1] - s['start'][1]
        route = routes.get(sid)
        if s['kind'] == 'follow':
            # the route as planned in the trials (the most jumps of them)
            fj = [(trials[(i, k)].get('route_jumps', 0), trials[(i, k)].get('route_gaps', 0)) for (i, k) in trials if i == sid]
            route = {'jumps': max(fj)[0], 'gaps': max(fj)[1]} if fj else None
        proof = proofs.get(sid)
        if s['kind'] == 'follow':
            proof_txt = ''
        else:
            proof_txt = 'proof %s' % (('ON (the player walked and jumped onto it, try %d)' % proof['try']) if proof and proof['on'] else
                                      ('OFF (the player did not get onto it in %d tries)' % proof['tries']) if proof else 'missing')
        times, modes = [], []
        for k in ks:
            tr = trials[(sid, k)]
            bot, player = read_track(os.path.join(outdir, 'bat_%s_t%d.csv' % (sid, k)))
            tr['track'] = bot
            res = tr.get('result', 'missing')
            # the strict rule: reached = the bot stood on his level (feet within 16, within 64 on the floor
            # plane, a floor under its centre) for 0.5 s within 30 s; a kill does not count. Invalid: a perch
            # trial whose player was not on the spot at the start (after a respawn), a follow trial whose
            # player's own walk did not end on the last spot
            if s['kind'] == 'spot':
                invalid = tr.get('start_on') is False
            else:
                invalid = tr.get('start_on') is not True
            ok = res == 'reached' and not invalid
            total += s['kind'] == 'spot' and not invalid
            invalid_total += s['kind'] == 'spot' and invalid
            if invalid:
                mode = ('invalid (the player was not on the spot)' if s['kind'] == 'spot' else
                        'invalid (the player\'s walk did not end on the last spot)')
            elif ok:
                times.append(tr['time'])
                mode = 'reached %.1f s' % tr['time']
                if 'from' in tr:
                    mode += ' (on his level from %.1f)' % tr['from']
            elif res == 'killed':
                killed_total += 1
                kd = tr.get('kill')
                mode = 'killed %.1f s, not counted%s' % (tr['time'], (' (the bot %.0f away, %.0f higher)' % kd) if kd else '')
            elif res == 'not-reached':
                mode = classify(tr, s['spot'], s['start'])
                if tr.get('longest') and tr['longest'][1] > 0:
                    mode += ' (on his level within 64 for %.1f s at most)' % tr['longest'][1]
            else:
                mode = res
            if s['kind'] == 'spot':
                reached_total += ok
            elif invalid:
                follow_invalid += 1
            else:
                follow_total += 1
                follow_up += ok
                follow_trail += tr['jumps']['trail'] > 0
            modes.append(mode)
            nr = tr.get('nr')
            detail = ('bot jumps %d (up %d, gap %d, trail %d), landed %d, missed %d' %
                      (sum(tr['jumps'].values()), tr['jumps']['up'], tr['jumps']['gap'], tr['jumps']['trail'], tr['landed'], tr['missed']))
            if s['kind'] == 'follow':
                detail += ('; the player\'s route %d jump(s) (%d across a gap), he pressed jump %d time(s), %d of his jumps became trail links, %d leg(s) not walked' %
                           (tr.get('route_jumps', 0), tr.get('route_gaps', 0), tr.get('player_keys', 0), tr['pjumps'], tr['walk_fail']))
            if nr:
                detail += ('; closest %.0f at %.1f s, highest bot feet %.0f (player %.0f), ends %.0f away %.0f lower, walked %.0f, stuck %.0f%%' %
                           (nr['closest'], nr['closest_at'], nr['top'], nr['pfeet'], nr['apart'], -nr['below'], tr.get('walked', 0), tr.get('stuckpct', 0)))
            if tr.get('start_on') is False:
                detail += ('; the player\'s walk ended off the last spot' if s['kind'] == 'follow' else
                           '; the player was not on the spot at the start')
            out.append('  %s t%d: %s; %s' % (sid, k, mode, detail))
        med = statistics.median(times) if times else None
        n_ok = len(times)
        line = ('parkourbattery: %s %s %.0f high, route %s jump(s) (%s gap); %s; valid trials %d, reached (strict) %d, median %s; %s; %s' %
                (sid, s['kind'], height, route['jumps'] if route else '?', route['gaps'] if route else '?', proof_txt or 'route walked each trial',
                 len(ks) - sum(1 for m in modes if m.startswith('invalid')), n_ok, '%.1f s' % med if med is not None else '-', ' / '.join(modes), s['desc']))
        out.insert(len(out) - len(ks), line)
    out.append('parkourbattery: strict rule (on his level within 64, feet within 16, a floor under it, 0.5 s, within 30 s; kills do not count): '
               'perch trials %d valid, reached %d (%.0f%%), %d invalid, %d killed; follow trials %d valid, bot up %d, %d invalid '
               '(the player\'s walk did not end on the spot), bot used a jump of the player\'s trail in %d' %
               (total, reached_total, 100.0 * reached_total / max(1, total), invalid_total, killed_total, follow_total, follow_up,
                follow_invalid, follow_trail))
    print('\n'.join(out))
    if total + follow_total == 0:
        return int(not proofs or any(not proof['on'] for proof in proofs.values()))
    return int(reached_total != total or follow_up != follow_total or invalid_total > 0 or follow_invalid > 0)


def main(argv):
    if len(argv) >= 4 and argv[0] == 'gen':
        return gen(argv[1:])
    if len(argv) >= 4 and argv[0] == 'report':
        return report(argv[1:])
    print(__doc__)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
