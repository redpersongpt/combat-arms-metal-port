"""Integration tests on the real BR backups (skipped when DB/*.bak is not on this machine)."""

import json
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

import bak2json  # noqa: E402
import checks  # noqa: E402
import clientdata  # noqa: E402
import export  # noqa: E402
import mssqlbak  # noqa: E402

DB = bak2json.find('DB/COMBATARMS.bak', 'BAK2JSON_DB_DIR')
LOGDB = DB and os.path.join(os.path.dirname(DB), 'COMBATARMS_LOG.bak')
REZ = bak2json.find('MacPort/Client/Game/ATTRIBUTES.rez')
DATA = os.path.join(bak2json.REPO, 'MacPort', 'cae-lobby', 'data')
_cache = {}


def dbs():
    if 'dbs' not in _cache:
        _cache['dbs'] = [('COMBATARMS', DB, mssqlbak.Database(DB)),
                         ('COMBATARMS_LOG', LOGDB, mssqlbak.Database(LOGDB))]
    return _cache['dbs']


def rows(db, name):
    names = [c.name for c in db.tables[name].columns]
    return [dict(zip(names, r)) for r in db.table_rows(name)]


@unittest.skipUnless(DB and os.path.isfile(LOGDB), 'BR backups not found (DB/*.bak is not in git)')
class BackupTest(unittest.TestCase):
    def test_sources(self):
        (k1, p1, main), (k2, p2, log) = dbs()
        self.assertEqual((main.db_name, log.db_name), ('COMBATARMS', 'COMBATARMS_LOG'))
        self.assertEqual(main.dbi_version, 957)              # SQL Server 2022 on-disk format
        self.assertEqual(main.store.stats['corrupt_without_good_copy'], 0)
        self.assertEqual(main.mtf.media_write_date, '2023-10-06 12:12:31')

    def test_counts(self):
        (k1, p1, main), (k2, p2, log) = dbs()
        for d, ntables, npop, nrows in ((main, 281, 163, 201369), (log, 82, 22, 1453)):
            self.assertEqual(len(d.tables), ntables)
            self.assertEqual(sum(1 for t in d.tables.values() if t.rcrows), npop)
            total = 0
            for name, t in d.tables.items():
                got = len(d.table_rows(name))
                self.assertEqual(got, t.rcrows, name)
                total += got
            self.assertEqual(total, nrows)
        procs = [m for m in main.modules() if m[1] == 'P']
        self.assertEqual(len(procs), 320)
        self.assertEqual(sorted(m[1] for m in log.modules() if m[1] in export.MODULE_TYPES), ['P'] * 60 + ['V'])

    def test_known_values(self):
        main = dbs()[0][2]
        p = rows(main, 'CBT_ProductInfo')
        self.assertEqual(len(p), 24449)
        self.assertEqual(main.table_rows('CBT_ProductInfo')[0][:10],
                         [0, 'Supply Case X-mas', 0, 3000, 3000, 0, 1, 8011, 2, 1])
        self.assertEqual([r['ProductID'] for r in p], sorted(r['ProductID'] for r in p))   # key order
        g = rows(main, 'CBT_GradeInfo')
        self.assertEqual((g[0]['GradeName'], g[0]['MaxExp'], g[0]['ProductID0']), ('TRAINEE', 549, 18136))
        self.assertEqual(g[60]['MaxExp'], 2100000000)
        rate = rows(main, 'CBT_EventEXPGP')
        self.assertTrue(any(r['EXPRate'].text == '2.5' for r in rate))
        self.assertTrue(all(isinstance(r['BeginTime'], str) and len(r['BeginTime']) == 23 for r in rate))
        # a trailing empty nvarchar is '' and not NULL
        self.assertIn('', [r['Desc'] for r in rows(main, 'CBT_HiSecEvent')])
        mods = {m[0]: m for m in main.modules()}
        text, enc = main.decode_definition(mods['cbp_character_info'][4])
        self.assertTrue(text.startswith('CREATE PROCEDURE [dbo].[cbp_character_info]'))
        self.assertEqual(text.count('\n'), 613)          # wc -l; multi-level LOB tree (inline root + INTERNAL)
        self.assertEqual(len(text), 27210)
        t = main.tables['CBT_User']
        self.assertEqual([c.name for c in t.columns][:3], ['oidUser', 'strNexonID', 'NickName'])
        cdef = {c.name: main.definition(c.default_object) for c in t.columns if c.default_object}
        self.assertEqual(cdef['Money'], '((0))')
        self.assertEqual(cdef['CreateDate'], '(getdate())')

    def test_classes(self):
        # the CBT_User* name rule alone never withholds a table: every 'user' table has a player/
        # clan/machine column or is listed; a name-only match is global state (CBT_UserAdvertise)
        for dbkey, path, db in dbs():
            for name, t in db.tables.items():
                cls = export.classify(dbkey, t)
                if cls == 'user':
                    cols = {c.name.lower() for c in t.columns}
                    self.assertTrue(cols & export.USER_COLUMNS or name in export.USER_TABLES, name)
        main = dbs()[0][2]
        self.assertEqual(export.classify('COMBATARMS', main.tables['CBT_UserAdvertise']), 'state')
        self.assertEqual(main.table_rows('CBT_UserAdvertise'), [[1, 1]])
        # every char/varchar/text column of a user table has a mapped collation
        for dbkey, path, db in dbs():
            for t in db.tables.values():
                for c in t.columns:
                    if c.xtype in mssqlbak.STRING_TYPES:
                        self.assertEqual(c.codepage, 'cp1252', (t.name, c.name, c.collation_id))

    def test_deterministic(self):
        quiet = lambda *a: None  # noqa: E731
        f1, m1 = export.build(dbs(), log=quiet)
        d2 = [(k, p, mssqlbak.Database(p)) for k, p, d in dbs()]
        f2, m2 = export.build(d2, log=quiet)
        self.assertEqual(sorted(f1), sorted(f2))
        for k in f1:
            self.assertEqual(f1[k], f2[k], k)
        # user and log rows are never written
        for dbkey, tables in m1['tables'].items():
            for name, e in tables.items():
                if e['class'] in ('user', 'log'):
                    self.assertNotIn('file', e, name)
        for rel, data in f1.items():
            if rel.startswith('master/') and rel.endswith('.json') and rel.count('/') <= 2 \
                    and not rel.endswith(('manifest.json', 'schema.json')):
                head = json.loads(data.decode('utf-8'))
                self.assertIn(head['class'], export.EXPORTED, rel)
                self.assertEqual(len(head['rows']), head['row_count'])

    @unittest.skipUnless(os.path.isfile(os.path.join(DATA, 'master', 'manifest.json')), 'no tracked data')
    def test_tracked_data_up_to_date(self):
        files, manifest = export.build(dbs(), log=lambda *a: None)
        self.assertEqual(export.compare(files, DATA), [])

    def test_checks(self):
        client = clientdata.read_rez_files(REZ) if REZ else None
        results = checks.run(dbs(), client)
        for r in results:
            self.assertTrue(r.ok, '\n'.join(r.lines()))
            self.assertEqual(r.warnings, [], r.name)
        if client is None:
            self.skipTest('client ATTRIBUTES.rez not found: client cross-checks skipped')


if __name__ == '__main__':
    unittest.main()
