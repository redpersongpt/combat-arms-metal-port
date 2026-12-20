#!/usr/bin/env python3
"""bak2json: extract the Combat Arms BR master data from the SQL Server backups (no SQL Server).

usage:
  bak2json.py [extract]   decode DB/COMBATARMS.bak + DB/COMBATARMS_LOG.bak and write
                          MacPort/cae-lobby/data/master/*.json, data/procs/*.sql, manifest.json
  bak2json.py --check     decode the backups and verify (exit 1 on any mismatch):
                          row counts == rcrows, CBT_ProductInfo vs client SHOP_ITEM_LIST(+RENTAL),
                          CBT_ItemInfo vs client ItemInfo, CBT_GradeInfo vs LEVELS.TXT,
                          reward/reference columns, tracked output == fresh extraction
  bak2json.py info        backup / page / table summary
  bak2json.py dump TABLE [--log-db]   print one table (JSON lines) for exploration

options:
  --db PATH            COMBATARMS.bak      (default: <repo>/DB, else the main checkout's DB/)
  --log-db-path PATH   COMBATARMS_LOG.bak  (default: next to --db)
  --out DIR            output data directory (default: <repo>/MacPort/cae-lobby/data)
  --attributes PATH    client Game/ATTRIBUTES.rez for --check (default: <repo>/MacPort/Client/
                       Game/ATTRIBUTES.rez, else the main checkout's); --no-client skips those checks
  --gzip-over BYTES    write table JSON larger than BYTES as .json.gz (default: never)

Environment: BAK2JSON_DB_DIR overrides the default backup directory.
"""

import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import checks  # noqa: E402
import clientdata  # noqa: E402
import export  # noqa: E402
import mssqlbak  # noqa: E402

REPO = os.path.normpath(os.path.join(HERE, '..', '..', '..'))


def main_checkout():
    """Root of the main git checkout when running in a linked worktree (untracked data such as
    DB/*.bak and MacPort/Client live only there)."""
    try:
        common = subprocess.run(['git', '-C', REPO, 'rev-parse', '--path-format=absolute', '--git-common-dir'],
                                capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return None
    root = os.path.dirname(common)
    return root if os.path.isdir(root) and os.path.normpath(root) != REPO else None


def find(rel, env=None):
    cands = []
    if env and os.environ.get(env):
        cands.append(os.path.join(os.environ[env], os.path.basename(rel)))
    cands.append(os.path.join(REPO, rel))
    mc = main_checkout()
    if mc:
        cands.append(os.path.join(mc, rel))
    for c in cands:
        if os.path.isfile(c):
            return c
    return None


def parse_args(argv):
    opts = {'cmd': 'extract', 'db': None, 'log_db': None, 'out': os.path.join(REPO, 'MacPort', 'cae-lobby', 'data'),
            'attributes': None, 'client': True, 'gzip_over': None, 'args': [], 'dump_log': False}
    it = iter(argv)
    for a in it:
        if a in ('-h', '--help'):
            print(__doc__)
            sys.exit(0)
        elif a == '--check':
            opts['cmd'] = 'check'
        elif a == '--db':
            opts['db'] = next(it)
        elif a == '--log-db-path':
            opts['log_db'] = next(it)
        elif a == '--out':
            opts['out'] = next(it)
        elif a == '--attributes':
            opts['attributes'] = next(it)
        elif a == '--no-client':
            opts['client'] = False
        elif a == '--gzip-over':
            opts['gzip_over'] = int(next(it))
        elif a == '--log-db':
            opts['dump_log'] = True
        elif a in ('extract', 'info', 'dump') and opts['cmd'] == 'extract' and not opts['args']:
            opts['cmd'] = a
        elif a.startswith('-'):
            sys.exit('unknown option %s (see --help)' % a)
        else:
            opts['args'].append(a)
    return opts


def load(opts):
    db = opts['db'] or find('DB/COMBATARMS.bak', 'BAK2JSON_DB_DIR')
    if not db:
        sys.exit('COMBATARMS.bak not found (DB/ is not in git; pass --db PATH)')
    log_db = opts['log_db'] or os.path.join(os.path.dirname(db), 'COMBATARMS_LOG.bak')
    if not os.path.isfile(log_db):
        sys.exit('%s not found (pass --log-db-path PATH)' % log_db)
    out = []
    for key, path in (('COMBATARMS', db), ('COMBATARMS_LOG', log_db)):
        t0 = time.time()
        d = mssqlbak.Database(path)
        if d.db_name != key:
            sys.exit('%s holds database %r, expected %s' % (path, d.db_name, key))
        print('%s: %s (%.1f s)' % (key, path, time.time() - t0))
        out.append((key, path, d))
    return out


def cmd_extract(opts):
    dbs = load(opts)
    if opts['gzip_over'] is not None:
        export.GZIP_THRESHOLD = opts['gzip_over']
    files, manifest = export.build(dbs)
    export.write(files, opts['out'])
    total = sum(len(v) for v in files.values())
    print('wrote %d files (%.1f MB) under %s' % (len(files), total / 1e6, opts['out']))
    return 0


def cmd_check(opts):
    dbs = load(opts)
    if opts['gzip_over'] is not None:
        export.GZIP_THRESHOLD = opts['gzip_over']
    client = None
    if opts['client']:
        rez = opts['attributes'] or find('MacPort/Client/Game/ATTRIBUTES.rez')
        if not rez:
            sys.exit('client ATTRIBUTES.rez not found (pass --attributes PATH or --no-client)')
        print('client: %s' % rez)
        client = clientdata.read_rez_files(rez)
    files, manifest = export.build(dbs, log=lambda *a: None)
    results = checks.run(dbs, client, files, opts['out'])
    for r in results:
        print('\n'.join(r.lines()))
    failed = [r for r in results if not r.ok]
    print('%d checks, %d failed, %d mismatches' % (len(results), len(failed), sum(len(r.errors) for r in results)))
    return 1 if failed else 0


def cmd_info(opts):
    for key, path, d in load(opts):
        m = d.mtf
        print('%s: database %s, dbi_version %d, backup set %r written %s' % (key, d.db_name, d.dbi_version,
                                                                         m.set_name, m.media_write_date))
        print('  MTF blocks %s; SQL data %d..%d' % (' '.join(t for o, t in m.blocks), m.data_start, m.data_end))
        print('  pages %s, files %s, max page LSN %s' % (dict(sorted(d.store.stats.items())), d.store.files,
                                                        export.lsn_text(d.store.max_lsn())))
        for name in sorted(d.tables, key=str.lower):
            t = d.tables[name]
            print('  %-48s %-6s %7d rows  %s' % (name, export.classify(key, t), t.rcrows, export.row_order(t)))
    return 0


def cmd_dump(opts):
    if not opts['args']:
        sys.exit('dump TABLE')
    dbs = load(opts)
    key = 'COMBATARMS_LOG' if opts['dump_log'] else 'COMBATARMS'
    d = [x for k, p, x in dbs if k == key][0]
    name = opts['args'][0]
    if name not in d.tables:
        sys.exit('no table %s in %s' % (name, key))
    t = d.tables[name]
    print(json.dumps([export.column_info(d, c) for c in t.columns], ensure_ascii=False))
    for r in d.table_rows(name):
        print('[' + ','.join(export.jval(v) for v in r) + ']')
    return 0


def main(argv):
    opts = parse_args(argv)
    try:
        return {'extract': cmd_extract, 'check': cmd_check, 'info': cmd_info, 'dump': cmd_dump}[opts['cmd']](opts)
    except mssqlbak.BakError as e:
        print('error: %s' % e, file=sys.stderr)
        return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
