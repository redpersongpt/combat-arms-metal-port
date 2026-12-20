#!/usr/bin/env python3
"""recover_gacha.py: supply case contents that the BR master data (DB/COMBATARMS.bak, October 2023)
lacks, taken from the second BR backup set (DB2/COMBATARMS + DB2/COMBATARMS_LOG, full backups of
2024-03-01). Writes MacPort/cae-lobby/data/extra/:

  CAE_GachaponInfo_Item.json / CAE_GachaponInfo_Product.json
      original gachapon tables (CBT_ItemInfo_GachaponInfo_Item / _Product rows) of the cases that
      have no table in data/master: read from the March 2024 backup's own table pages. Only a case
      whose rows add up to exactly MAX_SHUFFLEDINDEX (10000) and whose contents all exist in
      CBT_ItemInfo / CBT_ProductInfo is taken.
  CAE_GachaponInfo_Product_FromLog.json
      for the cases that have a table in neither backup: the BR server's own record of every opening
      (COMBATARMS_LOG CBT_CharacterActivateProductLog, unitGachaClass / unitClass, 2017-12 .. 2024-02).
      Percentage = the observed share of each prize, scaled to 10000 (largest remainder); Observed =
      the number of openings that gave it. These odds are an estimate: prizes nobody won in the log
      are missing (Good-Turing estimate of their total share printed per case, 1.6-2.8 %).

The March 2024 backup files hold about half of the database pages (the system catalog cannot be
read from them), so they are decoded with the October 2023 backup's catalog: same object ids,
same allocation units, same column layout. Only aggregates leave the log (prize and count, no user
column). Validation printed for every case that has both a table and log entries: total variation
distance between the logged openings and the table against its sampling noise.

usage:
  recover_gacha.py [--db DIR] [--db2 DIR] [--master DIR] [--out DIR] [--check]
  --db   directory of COMBATARMS.bak + COMBATARMS_LOG.bak   (default: <repo>/DB, else the main checkout's)
  --db2  directory of COMBATARMS + COMBATARMS_LOG (2024)     (default: <repo>/DB2, else the main checkout's)
  --check: exit 1 when the files in --out differ from a fresh recovery
"""

import argparse
import collections
import copy
import json
import math
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
REPO = os.path.normpath(os.path.join(TOOLS, '..', '..'))
sys.path.insert(0, os.path.join(TOOLS, 'bak2json'))
import mssqlbak  # noqa: E402

MAX_SHUFFLEDINDEX = 10000
TABLES = {'item': 'CBT_ItemInfo_GachaponInfo_Item', 'product': 'CBT_ItemInfo_GachaponInfo_Product'}
LOG_TABLE = 'CBT_CharacterActivateProductLog'


def main_checkout():
    try:
        common = subprocess.run(['git', '-C', REPO, 'rev-parse', '--path-format=absolute', '--git-common-dir'],
                                capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return None
    root = os.path.dirname(common)
    return root if os.path.isdir(root) and os.path.normpath(root) != REPO else None


def default_dir(name, probe):
    for root in (REPO, main_checkout()):
        if root and os.path.isfile(os.path.join(root, name, probe)):
            return os.path.join(root, name)
    return os.path.join(REPO, name)


def load_table(master, name):
    t = json.load(open(os.path.join(master, name + '.json'), encoding='utf-8'))
    cols = [c['name'] for c in t['columns']]
    return [dict(zip(cols, r)) for r in t['rows']]


def with_pages_of(schema_db, path):
    """schema_db's catalog over the pages of another backup of the same database"""
    buf = open(path, 'rb').read()
    mtf = mssqlbak.parse_mtf(buf)
    if mtf.software_compression:
        raise SystemExit('%s: compressed backup' % path)
    other = copy.copy(schema_db)
    other.buf = buf
    other.store = mssqlbak.PageStore(buf, mtf.data_start, mtf.data_end)
    other.mtf = mtf
    other.__dict__.pop('_rows_cache', None)
    return other


def rows_of(db, name):
    t = db.tables[name]
    cols = [c.name for c in t.columns]
    return [dict(zip(cols, r)) for r in db.decode_rows(t.au, t.columns)]


def largest_remainder(counts, total):
    n = sum(counts.values())
    exact = {k: v * total / n for k, v in counts.items()}
    out = {k: int(math.floor(x)) for k, x in exact.items()}
    left = total - sum(out.values())
    for k in sorted(counts, key=lambda k: (-(exact[k] - out[k]), -counts[k], k))[:left]:
        out[k] += 1
    return out


def recover(db_dir, db2_dir, master):
    items = {r['ItemNo']: r for r in load_table(master, 'CBT_ItemInfo')}
    products = {r['ProductID']: r for r in load_table(master, 'CBT_ProductInfo')}
    known = {}
    for kind, name in TABLES.items():
        for r in load_table(master, name):
            known.setdefault(r['GachaponItemNo'], kind)
    doubles = {}
    for name in ('CBT_ItemInfo_GachaponInfo_Item_Double', 'CBT_ItemInfo_GachaponInfo_Product_Double'):
        for r in load_table(master, name):
            doubles[r['DoubleGachaponItemNo']] = r

    old = mssqlbak.Database(os.path.join(db_dir, 'COMBATARMS.bak'))
    new = with_pages_of(old, os.path.join(db2_dir, 'COMBATARMS'))
    report = ['backup set %r written %s' % (new.mtf.set_name, new.mtf.media_write_date)]

    # 1. complete original tables of cases without a table in data/master
    tables = {'item': {}, 'product': {}}
    for kind, name in TABLES.items():
        content = 'ItemNo' if kind == 'item' else 'ProductID'
        by_case = collections.defaultdict(list)
        for r in rows_of(new, name):
            by_case[r['GachaponItemNo']].append(r)
        for g, rows in sorted(by_case.items()):
            if g in known or g not in items:
                continue
            total = sum(r['Percentage'] for r in rows)
            missing = [r[content] for r in rows if r[content] not in (items if kind == 'item' else products)]
            if total != MAX_SHUFFLEDINDEX or missing:
                report.append('  skipped %s case %d: percentages add up to %d, %d unknown contents' %
                              (kind, g, total, len(missing)))
                continue
            rows.sort(key=lambda r: (r[content], r['Percentage'], r['ConsumeType'], r['Period'], r['Broadcast']))
            tables[kind][g] = rows
            report.append('  table %-7s %5d %-28s %4d rows (March 2024 backup)' % (kind, g, items[g]['Name'], len(rows)))

    # 2. the activation log: validation of the tables, estimates for cases without one
    old_log = mssqlbak.Database(os.path.join(db_dir, 'COMBATARMS_LOG.bak'))
    new_log = with_pages_of(old_log, os.path.join(db2_dir, 'COMBATARMS_LOG'))
    log_rows = rows_of(new_log, LOG_TABLE)
    report.append('activation log: %d rows, %s .. %s' % (len(log_rows), min(r['loggedAt'] for r in log_rows),
                                                          max(r['loggedAt'] for r in log_rows)))
    opened = collections.defaultdict(collections.Counter)
    for r in log_rows:
        if r['unitGachaClass'] != -1:
            opened[r['unitGachaClass']][(r['unitType'].strip(), r['unitClass'])] += 1

    def table_of(g):
        for kind, name in TABLES.items():
            if g in tables[kind]:
                return kind, tables[kind][g]
        kind = known.get(g)
        if kind:
            return kind, [r for r in load_table(master, TABLES[kind]) if r['GachaponItemNo'] == g]
        return None, None

    estimated = {}
    for g in sorted(opened):
        obs = opened[g]
        n = sum(obs.values())
        kind, rows = table_of(g)
        if rows:
            content = 'ItemNo' if kind == 'item' else 'ProductID'
            p = collections.Counter()
            for r in rows:
                p[r[content]] += r['Percentage']
            tot = sum(p.values())
            seen = collections.Counter()
            for (_, c), v in obs.items():
                seen[c] += v
            tvd = 0.5 * sum(abs(seen.get(k, 0) / n - p.get(k, 0) / tot) for k in set(p) | set(seen))
            noise = 0.5 * sum(math.sqrt((v / tot) * (1 - v / tot) / n) * math.sqrt(2 / math.pi) for v in p.values())
            report.append('  log check %5d %-28s %5d openings, TVD %.3f (sampling noise %.3f), %d outside the table' %
                          (g, items.get(g, {}).get('Name', '?'), n, tvd, noise,
                           sum(v for k, v in seen.items() if k not in p)))
            continue
        if g in doubles or g not in items:
            continue
        kinds = {t for t, _ in obs}
        if kinds != {'PRD'} or any(c not in products for _, c in obs):
            report.append('  no estimate for %d: prize kinds %s' % (g, sorted(kinds)))
            continue
        pct = largest_remainder({c: v for (_, c), v in obs.items()}, MAX_SHUFFLEDINDEX)
        rows = []
        for (_, c), v in sorted(obs.items(), key=lambda x: x[0][1]):
            pr = products[c]
            rows.append({'GachaponItemNo': g, 'Percentage': pct[c], 'ProductID': c,
                         'ConsumeType': pr['ConsumeType00'], 'Period': pr['Period00'], 'Broadcast': 0,
                         'Observed': v})
        singles = sum(1 for v in obs.values() if v == 1)
        estimated[g] = rows
        report.append('  estimate  %5d %-28s %5d openings, %3d prizes, unseen share ~%.1f %% (Good-Turing)' %
                      (g, items[g]['Name'], n, len(rows), 100.0 * singles / n))
    return tables, estimated, report


def table_json(name, columns, rows):
    cols = ', '.join(json.dumps({'name': c, 'type': 'int'}) for c in columns)
    out = ['{', ' "table": %s,' % json.dumps(name), ' "columns": [%s],' % cols, ' "rows": [']
    out += ['  ' + json.dumps([r[c] for c in columns], separators=(',', ':')) + (',' if k + 1 < len(rows) else '')
            for k, r in enumerate(rows)]
    out += [' ]', '}', '']
    return '\n'.join(out)


def render(tables, estimated):
    base = ['GachaponItemNo', 'Percentage']
    tail = ['ConsumeType', 'Period', 'Broadcast']
    flat = lambda d: [r for g in sorted(d) for r in d[g]]  # noqa: E731
    return {
        'CAE_GachaponInfo_Item.json': table_json('CAE_GachaponInfo_Item', base + ['ItemNo'] + tail, flat(tables['item'])),
        'CAE_GachaponInfo_Product.json': table_json('CAE_GachaponInfo_Product', base + ['ProductID'] + tail,
                                                    flat(tables['product'])),
        'CAE_GachaponInfo_Product_FromLog.json': table_json('CAE_GachaponInfo_Product_FromLog',
                                                            base + ['ProductID'] + tail + ['Observed'], flat(estimated)),
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--db', default=default_dir('DB', 'COMBATARMS.bak'))
    ap.add_argument('--db2', default=default_dir('DB2', 'COMBATARMS'))
    ap.add_argument('--master', default=os.path.join(REPO, 'MacPort', 'cae-lobby', 'data', 'master'))
    ap.add_argument('--out', default=os.path.join(REPO, 'MacPort', 'cae-lobby', 'data', 'extra'))
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    tables, estimated, report = recover(a.db, a.db2, a.master)
    print('\n'.join(report))
    files = render(tables, estimated)
    if a.check:
        bad = [n for n, data in files.items()
               if not os.path.isfile(os.path.join(a.out, n)) or open(os.path.join(a.out, n), encoding='utf-8').read() != data]
        for n in bad:
            print('out of date: %s' % os.path.join(a.out, n))
        return 1 if bad else 0
    os.makedirs(a.out, exist_ok=True)
    for n, data in files.items():
        with open(os.path.join(a.out, n), 'w', encoding='utf-8') as f:
            f.write(data)
    print('wrote %s' % a.out)
    return 0


if __name__ == '__main__':
    sys.exit(main())
