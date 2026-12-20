"""bak2json --check: consistency of the decoded backups and of the extracted data.

Each check returns a CheckResult. A check fails on any difference that is not in its documented
KNOWN_* list; a known difference that no longer occurs is reported as a warning (the list should
then be updated). Informational numbers never fail.
"""

import re

import clientdata
import export

# ---- known differences (BR data as shipped; documented, not fixed)

# CBT_ProductInfo.ProductName vs the client's SHOP_ITEM_LIST*.TXT: the database lost characters
# that the client keeps (accents stored without them; U+00A0 stored as '?').
KNOWN_PRODUCT_NAME_DIFFS = {
    14760: ('Caldeirão de Doces (Laranja)', 'Caldeirao de Doces (Laranja)'),
    14765: ('Pacote da Infância', 'Pacote da Infancia'),
    15036: ('Mania for Explosives package 1', 'Mania?for Explosives package 1'),
    15037: ('Mania for Explosives package 2', 'Mania?for Explosives package 2'),
    100004045: ('Modular Backpack Advance', 'Modular?Backpack?Advance'),
    100004117: ('Modular Backpack Expert', 'Modular?Backpack?Expert'),
}
# products whose database row fills item slots beyond ItemNum (the client lists only ItemNum
# slots): ProductID -> ((ItemNo, ConsumeType, Period) of the extra slots)
KNOWN_EXTRA_SLOTS = {
    3877: ((9006, 1, 0), (4016, 0, 1)),     # Hero Pack (1 day), ItemNum 1
    3878: ((9006, 1, 0), (4016, 0, 3)),     # Hero Pack (3 days), ItemNum 1
}
# CBT_ItemInfo items (below the rental base) that the client's ITEMS.TXT does not define
KNOWN_DB_ONLY_ITEMS = {3007, 3008, 3009, 5097, 5098, 5099, 6004, 6005, 6006, 6007,
                       8232, 8370, 8373, 8662, 8663, 8664}
# ItemNo -> (client ItemType, CBT_ItemInfo.ItemType)
KNOWN_ITEMTYPE_DIFFS = {7152: (16, 15)}
REF_SENTINELS = (None, -1)


class CheckResult(object):
    def __init__(self, name):
        self.name = name
        self.errors = []
        self.warnings = []
        self.info = []

    @property
    def ok(self):
        return not self.errors

    def lines(self):
        out = ['[%s] %s' % ('OK' if self.ok else 'FAIL', self.name)]
        out += ['    error: ' + e for e in self.errors]
        out += ['    warning: ' + w for w in self.warnings]
        out += ['    ' + i for i in self.info]
        return out


def _rows(db, name):
    t = db.tables[name]
    names = [c.name for c in t.columns]
    return [dict(zip(names, r)) for r in db.table_rows(name)]


def check_rowcounts(dbs):
    r = CheckResult('row counts == sysrowsets.rcrows (every table of every database)')
    for dbkey, path, db in dbs:
        n = rows = 0
        for name in sorted(db.tables):
            t = db.tables[name]
            got = len(db.table_rows(name))
            if got != t.rcrows:
                r.errors.append('%s.%s: %d rows decoded, rcrows %d' % (dbkey, name, got, t.rcrows))
            n += 1
            rows += got
        populated = sum(1 for t in db.tables.values() if t.rcrows)
        r.info.append('%s: %d tables (%d populated), %d rows; pages %s'
                      % (dbkey, n, populated, rows, dict(sorted(db.store.stats.items()))))
        procs = [m for m in db.modules() if m[1] in export.MODULE_TYPES]
        r.info.append('%s: %d modules (%s)' % (dbkey, len(procs), ', '.join(
            '%s %d' % (t, sum(1 for m in procs if m[1] == t)) for t in sorted({m[1] for m in procs}))))
    return r


def check_products(db, client):
    r = CheckResult('CBT_ProductInfo == client SHOP_ITEM_LIST.TXT + SHOP_ITEM_LIST_RENTAL.TXT')
    shop = clientdata.products(clientdata.decode_text(client['SHOP_ITEM_LIST.TXT']))
    rent = clientdata.products(clientdata.decode_text(client['SHOP_ITEM_LIST_RENTAL.TXT']))
    both = set(shop) & set(rent)
    if both:
        r.errors.append('%d product ids in both client lists' % len(both))
    cl = dict(shop)
    cl.update(rent)
    prod = {p['ProductID']: p for p in _rows(db, 'CBT_ProductInfo')}
    only_db, only_cl = sorted(set(prod) - set(cl)), sorted(set(cl) - set(prod))
    if only_db:
        r.errors.append('%d products only in the database: %s' % (len(only_db), only_db[:20]))
    if only_cl:
        r.errors.append('%d products only in the client: %s' % (len(only_cl), only_cl[:20]))
    seen_known = set()
    seen_extra = set()
    nfields = 0
    for pid in sorted(set(prod) & set(cl)):
        p, c = prod[pid], cl[pid]

        def cmp(field, cv, dv):
            if cv != dv:
                r.errors.append('product %d %s: client %r, database %r' % (pid, field, cv, dv))

        if c['productname'] != p['ProductName']:
            if KNOWN_PRODUCT_NAME_DIFFS.get(pid) == (c['productname'], p['ProductName']):
                seen_known.add(pid)
            else:
                cmp('ProductName', c['productname'], p['ProductName'])
        for k, f in (('saletype', 'SaleType'), ('price', 'Price'), ('saleprice', 'SalePrice'),
                     ('bonusgp', 'BonusGP'), ('itemnum', 'ItemNum')):
            cmp(f, clientdata._int(c[k]), p[f])
            nfields += 1
        n = clientdata._int(c['itemnum'])
        extra = tuple((p['ItemNo0%d' % i], p['ConsumeType0%d' % i], p['Period0%d' % i])
                      for i in range(n, 5) if 'itemno%d' % i not in c and p['ItemNo0%d' % i] not in (0, None))
        if extra:
            if KNOWN_EXTRA_SLOTS.get(pid) == extra:
                seen_extra.add(pid)
            else:
                r.errors.append('product %d: database fills slots beyond ItemNum %d: %r' % (pid, n, extra))
        for i in range(5):
            if 'itemno%d' % i not in c:
                if i < n:
                    r.errors.append('product %d: client lacks ItemNo%d' % (pid, i))
                continue
            for ck, f in (('itemno', 'ItemNo0'), ('consumetype', 'ConsumeType0'), ('period', 'Period0')):
                cmp(f + str(i), clientdata._int(c['%s%d' % (ck, i)]), p['%s%d' % (f, i)])
                nfields += 1
        for k, f in (('activationunlock', 'ActivationUnlock'), ('inboxgift', 'InboxGift')):
            if k in c:
                cmp(f, clientdata._int(c[k]), p[f])
            elif p[f] not in (0, None):
                cmp(f, '(absent)', p[f])
            nfields += 1
    for pid in sorted(set(KNOWN_PRODUCT_NAME_DIFFS) - seen_known):
        r.warnings.append('known name difference of product %d no longer occurs' % pid)
    for pid in sorted(set(KNOWN_EXTRA_SLOTS) - seen_extra):
        r.warnings.append('known extra item slots of product %d no longer occur' % pid)
    r.info.append('%d products (%d shop + %d rental), %d fields compared; %d known name differences '
                  '(database lost accents / U+00A0): %s' % (len(prod), len(shop), len(rent), nfields,
                                                            len(seen_known), sorted(seen_known)))
    r.info.append('%d known products fill item slots beyond ItemNum in the database: %s'
                  % (len(seen_extra), sorted(seen_extra)))
    # informational: which products are shown in the shop
    sv = {x['ProductID'] for x in _rows(db, 'CBT_ProductInfo_ShopView') if x['ShopView']}
    csv = {pid for pid, c in cl.items() if clientdata._int(c['shopview'])}
    r.info.append('shop view: CBT_ProductInfo_ShopView %d products, client Shopview=1 %d, both %d '
                  '(the server list is what CL_SHOPVIEW sends; client flags are the default)'
                  % (len(sv), len(csv), len(sv & csv)))
    return r


def check_items(db, client):
    r = CheckResult('CBT_ItemInfo vs client ItemInfo (ITEMS.TXT as CItemInfoMgr::Init loads it)')
    its, dups = clientdata.items(clientdata.decode_text(client['ITEMS.TXT']))
    rows = {x['ItemNo']: x for x in _rows(db, 'CBT_ItemInfo')}
    base = clientdata.RENTALITEM_BASE_NUM
    normal = {k for k in rows if k < base}
    rental = {k - base for k in rows if k >= base}
    if rental != normal:
        r.errors.append('rental mirror differs: %d normal, %d rental, %d unmatched'
                        % (len(normal), len(rental), len(normal ^ rental)))
    db_only = normal - set(its)
    for k in sorted(db_only - KNOWN_DB_ONLY_ITEMS):
        r.errors.append('item %d (%s) is in CBT_ItemInfo but not defined by the client'
                        % (k, rows[k]['Name']))
    for k in sorted(KNOWN_DB_ONLY_ITEMS - db_only):
        r.warnings.append('known database-only item %d is now defined by the client (or gone)' % k)
    common = normal & set(its)
    for k in sorted(common):
        ct, dt = its[k][1], rows[k]['ItemType']
        if ct != dt and KNOWN_ITEMTYPE_DIFFS.get(k) != (ct, dt):
            r.errors.append('item %d ItemType: client %d (%s), database %d' % (k, ct, its[k][0], dt))
    for k in sorted(KNOWN_ITEMTYPE_DIFFS):
        if k not in common or (its[k][1], rows[k]['ItemType']) != KNOWN_ITEMTYPE_DIFFS[k]:
            r.warnings.append('known ItemType difference of item %d no longer occurs' % k)
    # every item a product grants must be in CBT_ItemInfo (the FK the schema declares)
    prod = _rows(db, 'CBT_ProductInfo')
    bad = sorted({(p['ProductID'], p['ItemNo0%d' % i]) for p in prod for i in range(p['ItemNum'])
                  if p['ItemNo0%d' % i] not in rows})
    for pid, no in bad[:20]:
        r.errors.append('product %d grants item %d, not in CBT_ItemInfo' % (pid, no))
    granted_unknown = sorted({p['ItemNo0%d' % i] for p in prod for i in range(p['ItemNum'])
                              if p['ItemNo0%d' % i] % base in db_only})
    r.info.append('database: %d items + %d rental mirrors (ItemNo + %d); client: %d items '
                  '(%d duplicate ItemNos ignored as the client does)' % (len(normal), len(rental), base,
                                                                         len(its), len(dups)))
    r.info.append('%d client items are in the database; %d client-only (not BR items); %d '
                  'database-only (known): %s' % (len(common), len(set(its) - normal), len(db_only),
                                                sorted(db_only)))
    r.info.append('database-only items granted by products (the client cannot show them): %s'
                  % granted_unknown)
    return r


def check_grades(db, client):
    r = CheckResult('CBT_GradeInfo == client LEVELS.TXT [LevelExp]')
    exp = clientdata.level_experience(clientdata.decode_text(client['LEVELS.TXT']))
    g = sorted(_rows(db, 'CBT_GradeInfo'), key=lambda x: x['GradeLevel'])
    if [x['GradeLevel'] for x in g] != list(range(len(g))):
        r.errors.append('GradeLevel is not 0..%d' % (len(g) - 1))
    if len(exp) != len(g):
        r.errors.append('client has %d Experience entries, database %d grades' % (len(exp), len(g)))
    for i, x in enumerate(g):
        if i and x['MinExp'] != g[i - 1]['MaxExp'] + 1:
            r.errors.append('grade %d MinExp %d != previous MaxExp + 1' % (i, x['MinExp']))
        if i < len(exp):
            want = x['MaxExp'] + 1 if i < len(g) - 1 else x['MaxExp']
            if exp[i] != want:
                r.errors.append('grade %d: client Experience%d %d, database MaxExp %d'
                                % (i, i, exp[i], x['MaxExp']))
    r.info.append('%d grades, top MaxExp %d' % (len(g), g[-1]['MaxExp']))
    return r


def reference_columns(dbkey, table):
    """Columns of a master table that hold a ProductID or an ItemNo (by name)."""
    out = []
    for i, c in enumerate(table.columns):
        n = c.name.lower()
        if (table.name, n) in (('CBT_ProductInfo', 'productid'), ('CBT_ItemInfo', 'itemno')):
            continue
        if 'productid' in n:
            out.append((i, c.name, 'CBT_ProductInfo'))
        elif 'itemno' in n:
            out.append((i, c.name, 'CBT_ItemInfo'))
    return out


def check_references(dbs):
    r = CheckResult('reward/reference columns: every ProductID / ItemNo exists (-1 / NULL = none)')
    main = [d for k, p, d in dbs if k == 'COMBATARMS'][0]
    targets = {'CBT_ProductInfo': {x[0] for x in main.table_rows('CBT_ProductInfo')},
               'CBT_ItemInfo': {x[0] for x in main.table_rows('CBT_ItemInfo')}}
    ncols = nrefs = 0
    tables = set()
    for dbkey, path, db in dbs:
        for name in sorted(db.tables):
            t = db.tables[name]
            if export.classify(dbkey, t) not in export.EXPORTED:
                continue
            cols = reference_columns(dbkey, t)
            if not cols:
                continue
            rows = db.table_rows(name)
            for i, cname, target in cols:
                ncols += 1
                if rows:
                    tables.add(name)
                for row in rows:
                    v = row[i]
                    if v in REF_SENTINELS:
                        continue
                    nrefs += 1
                    if v not in targets[target]:
                        r.errors.append('%s.%s = %r: not in %s' % (name, cname, v, target))
    r.info.append('%d reference columns in %d populated tables, %d references checked'
                  % (ncols, len(tables), nrefs))
    return r


def check_up_to_date(files, outdir):
    r = CheckResult('tracked output (data/master, data/procs) == fresh extraction (byte for byte)')
    for rel, problem in export.compare(files, outdir):
        r.errors.append('%s: %s' % (rel, problem))
    r.info.append('%d files compared' % len(files))
    return r


def run(dbs, client, files=None, outdir=None):
    main = [d for k, p, d in dbs if k == 'COMBATARMS'][0]
    results = [check_rowcounts(dbs)]
    if client is not None:
        results += [check_products(main, client), check_items(main, client), check_grades(main, client)]
    results.append(check_references(dbs))
    if files is not None:
        results.append(check_up_to_date(files, outdir))
    return results
