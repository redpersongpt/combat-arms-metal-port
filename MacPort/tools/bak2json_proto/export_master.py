#!/usr/bin/env python3
"""export_master.py - BR master tables of COMBATARMS.bak -> MacPort/cae-lobby/data/master/*.json

Uses the prototype .bak reader of this directory (bakdump.DB, no MSSQL needed) and writes one JSON
file per table plus manifest.json. The format (documented in MacPort/cae-lobby/data/master/README.md)
is what cae-lobby reads at run time (src/master.cpp) and what the later bak2json tool (WP-SPDATA,
native/PLAN_SINGLEPLAYER.md S2) writes for every table:

  {
   "table": "CBT_ProductInfo",
   "columns": [{"name": "ProductID", "type": "int"}, ...],
   "rows": [
    [0, "Supply Case X-mas", 0, ...],
    ...
   ]
  }

One row per line, columns in the table's column order, SQL NULL = null, datetime as
"YYYY-MM-DD HH:MM:SS[.ffffff]", nvarchar/nchar as strings (nchar right-trimmed, as bakdump does).
Rows are sorted by the full row (deterministic: two runs give byte-identical files).

Checks (exit 1 when one fails): decoded row count == the rowset's rcrows for every table.

usage: export_master.py [--bak PATH] [--out DIR] [TABLE ...]   (default: the tables below)
"""
import argparse, hashlib, json, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from bakdump import DB  # noqa: E402

REPO = os.path.normpath(os.path.join(HERE, '..', '..', '..'))
DEFAULT_BAK = os.path.join(REPO, 'DB', 'COMBATARMS.bak')
DEFAULT_OUT = os.path.join(REPO, 'MacPort', 'cae-lobby', 'data', 'master')

# what the shop / inventory of cae-lobby reads (WP-LSHOP, WP-LINV); WP-SPDATA extends this to every
# table of both backups
TABLES = [
    'CBT_TableVersion',
    'CBT_ItemInfo',
    'CBT__ItemInfo_Openslot',
    'CBT_ItemInfo_SellBackPrice',
    'CBT_ItemInfo_GachaponInfo_Item',
    'CBT_ItemInfo_GachaponInfo_Product',
    'CBT_ItemInfo_GachaponInfo_Item_Double',
    'CBT_ItemInfo_GachaponInfo_Product_Double',
    'CBT_ItemInfo_RenewalKitInfo',
    'CBT_ProductInfo',
    'CBT_ProductInfo_ShopView',
    'CBT_ProductInfo_Gift',
    'CBT_ProductInfo_HotTag',
    'CBT_ProductInfo_NewTag',
    'CBT_ProductInfo_SaleTag',
    'CBT_ProductInfo_Price',
    'CBT_ProductInfo_FirstBuy',
    'CBT_ProductInfo_ShopEvent',
    'CBT_NXSale_Block',
    'CBT_NXSale_Unlock',
    'CBT_ShuffledIndex',
    'CBT_GachaTurn',
    'CBT_OFCR_ItemList',
    'CBT_DefaultEquipmentItemForNewUser',
]

XTYPES = {
    56: 'int', 52: 'smallint', 48: 'tinyint', 127: 'bigint', 104: 'bit', 61: 'datetime',
    58: 'smalldatetime', 62: 'float', 59: 'real', 60: 'money', 122: 'smallmoney', 106: 'decimal',
    108: 'numeric', 239: 'nchar', 175: 'char', 36: 'uniqueidentifier', 40: 'date', 231: 'nvarchar',
    167: 'varchar',
}


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def sort_key(row):
    # None first, numbers before strings; total and deterministic
    return [(0, 0, '') if v is None else (1, v, '') if isinstance(v, (int, float)) else (2, 0, str(v)) for v in row]


def dump_table(db, name, out_dir):
    if name not in db.byname:
        raise SystemExit('table not in the backup: %s' % name)
    oid = db.byname[name]
    cols = db.cols[oid]
    rows, rcrows = db.rows(name)
    names = [c['name'] for c in cols]
    data = [[r.get(n) for n in names] for r in rows]
    for row in data:
        for v in row:
            if v == '<LOB>':
                raise SystemExit('%s: LOB column values are not exported' % name)
    data.sort(key=sort_key)
    lines = ['{', ' "table": %s,' % json.dumps(name),
             ' "columns": %s,' % json.dumps([{'name': c['name'], 'type': XTYPES.get(c['xtype'], 'x%d' % c['xtype'])} for c in cols], ensure_ascii=False),
             ' "rows": [']
    for i, row in enumerate(data):
        lines.append('  ' + json.dumps(row, ensure_ascii=False, separators=(',', ':')) + (',' if i + 1 < len(data) else ''))
    lines += [' ]', '}', '']
    path = os.path.join(out_dir, name + '.json')
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(lines))
    return path, len(data), rcrows


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--bak', default=DEFAULT_BAK)
    ap.add_argument('--out', default=DEFAULT_OUT)
    ap.add_argument('tables', nargs='*')
    a = ap.parse_args()
    tables = a.tables or TABLES
    os.makedirs(a.out, exist_ok=True)
    db = DB(a.bak)
    manifest = {
        'format': 'cae-lobby master table JSON v1 (data/master/README.md)',
        'generator': 'MacPort/tools/bak2json_proto/export_master.py',
        'source': {os.path.basename(a.bak): {'sha256': sha256_file(a.bak), 'size': os.path.getsize(a.bak)}},
        'tables': {},
    }
    bad = 0
    for name in tables:
        path, n, rc = dump_table(db, name, a.out)
        ok = (n == rc)
        bad += 0 if ok else 1
        manifest['tables'][name] = {'rows': n, 'rcrows': rc, 'sha256': sha256_file(path)}
        print('%-44s %7d rows (rcrows %d)%s' % (name, n, rc, '' if ok else '  MISMATCH'))
    with open(os.path.join(a.out, 'manifest.json'), 'w', encoding='utf-8', newline='\n') as f:
        json.dump(manifest, f, indent=1, sort_keys=True)
        f.write('\n')
    if bad:
        sys.exit('%d table(s): decoded rows != rcrows' % bad)


if __name__ == '__main__':
    main()
