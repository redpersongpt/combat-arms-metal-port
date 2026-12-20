#!/usr/bin/env python3
"""gen_all_items.py: cae-lobby's extra shop data (MacPort/cae-lobby/data/extra/), built from the BR
master data (data/master/*.json) and the client's own item data (Game/ATTRIBUTES.rez:
ITEMS.TXT, STRINGLIST.TXT, SHOP_ITEM_LIST.TXT, SHOP_ITEM_LIST_RENTAL.TXT).

  (read, not written: CAE_GachaponInfo_Item.json, CAE_GachaponInfo_Product.json and
  CAE_GachaponInfo_Product_FromLog.json, the supply case contents recover_gacha.py takes from the
  March 2024 BR backups: a case with such a table counts as openable like one of data/master.
  Client preview lists do not contain probabilities and never generate reward tables.)
  CAE_AllItems_ProductInfo.json
      one synthetic product (CBT_ProductInfo columns + ShopView) for every item the client can show
      that has no product in the BR shop (CBT_ProductInfo_ShopView); lobby.ini all_items_in_shop.
  CAE_AllItems_Skipped.json
      the items left out, with the reason.

Synthetic ProductIDs (never a BR id: BR products are < 30000 or 100000000 + < 30000):
  50000000 + (SaleType * 100 + ConsumeType * 10 + PeriodCode) * 100000 + ItemNo
  PeriodCode: 0 = 999 (permanent), 1 = 1, 2 = 7, 3 = 30, 4 = 90, 5 = 10, 6 = 50, 7 = 100, 8 = 3, 9 = 5
The native client decodes these ids itself (native/patches/GAME/Shared/ShopItemInfoButeMgr.cpp.patch);
the price comes with CLR_PRODUCT_PRICE.

usage:
  gen_all_items.py [--attributes PATH/ATTRIBUTES.rez] [--master DIR] [--out DIR] [--check]
  --check: exit 1 when the files in --out differ from a fresh generation
"""

import argparse
import collections
import json
import os
import statistics
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
REPO = os.path.normpath(os.path.join(TOOLS, '..', '..'))
sys.path.insert(0, os.path.join(TOOLS, 'bak2json'))
import clientdata as cd  # noqa: E402

RENTAL = 100000000
SYNTH_BASE = 50000000
PERIOD_CODES = [999, 1, 7, 30, 90, 10, 50, 100, 3, 5]
PERMANENT = 999
FREQUENCY_COUNT = 10

# CBT_ProductInfo ConsumeType (PRODUCT_CONSUME_TYPE)
CT_NORMAL, CT_FUNCTION, CT_GACHA_ITEM, CT_FREQUENCY, CT_GP, CT_HOUR, CT_GACHA_PRODUCT, CT_MINUTE, CT_GACHA_DOUBLE, \
    CT_NOT_ACTIVATE, CT_SALE_COUPON, CT_EXP = range(12)
GACHA_CTS = (CT_GACHA_ITEM, CT_GACHA_PRODUCT, CT_GACHA_DOUBLE)
# ItemType
T_PLUS, T_DISPOSABLE, T_GP, T_SALE_COUPON, T_EXP = 20, 21, 25, 45, 51
T_MATERIALS = (32, 33, 34, 44)
# ITEM_SUB_TYPE of ItemUseFrequencyItem (UserProcess.cpp InventoryItemUse)
FREQUENCY_SUBTYPES = (13, 14, 15, 21, 22, 23, 28, 48)
CLAN_MASTER_SUBTYPES = (1, 2, 3, 9)         # CUserProcess::IsClanMasterOnlyItem
ACTIVATE_BLOCK_ITEMS = (9033,)              # IsActivateBlockItem (EnableNationCodeChange off)

MASTER_COLUMNS = ['ProductID', 'ProductName', 'SaleType', 'Price', 'SalePrice', 'BonusGP', 'ItemNum'] + \
    [c for k in range(5) for c in ('ItemNo%02d' % k, 'ConsumeType%02d' % k, 'Period%02d' % k)] + \
    ['ActivationUnlock', 'InboxGift']


def main_checkout():
    try:
        common = subprocess.run(['git', '-C', REPO, 'rev-parse', '--path-format=absolute', '--git-common-dir'],
                                capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return None
    root = os.path.dirname(common)
    return root if os.path.isdir(root) and os.path.normpath(root) != REPO else None


def default_attributes():
    for root in (REPO, main_checkout()):
        if root:
            p = os.path.join(root, 'MacPort', 'Client', 'Game', 'ATTRIBUTES.rez')
            if os.path.isfile(p):
                return p
    return os.path.join(REPO, 'MacPort', 'Client', 'Game', 'ATTRIBUTES.rez')


def load_table(master, name):
    t = json.load(open(os.path.join(master, name + '.json'), encoding='utf-8'))
    cols = [c['name'] for c in t['columns']]
    return [dict(zip(cols, r)) for r in t['rows']]


def synth_id(sale, consume, period, item_no):
    assert sale in (0, 1) and 0 <= consume <= 9 and period in PERIOD_CODES and 0 <= item_no < 100000, \
        (sale, consume, period, item_no)
    return SYNTH_BASE + (sale * 100 + consume * 10 + PERIOD_CODES.index(period)) * 100000 + item_no


def round_to(v, step):
    return max(step, int(round(v / step)) * step)


class Client:
    """what the client knows about the items (CItemInfoMgr / CShopItemInfoButeMgr)"""

    def __init__(self, rez):
        files = cd.read_rez_files(rez, ('SHOP_ITEM_LIST.TXT', 'SHOP_ITEM_LIST_RENTAL.TXT', 'ITEMS.TXT', 'STRINGLIST.TXT'))
        text = {k: cd.decode_text(v) for k, v in files.items()}
        self.secs = {}
        for sec, kv in cd.parse_bute(text['ITEMS.TXT']):
            self.secs.setdefault(sec, {k.lower(): v for k, v in kv.items()})
        self.items, _ = cd.items(text['ITEMS.TXT'])
        self.strings = {}
        for sec, kv in cd.parse_bute(text['STRINGLIST.TXT']):
            for k, v in kv.items():
                self.strings.setdefault(k, v)
        self.shop_base = {}       # SHOP_ITEM_LIST [ItemInfo*] / [SetItemInfo*]: ItemNo -> menu names
        for name in ('SHOP_ITEM_LIST.TXT', 'SHOP_ITEM_LIST_RENTAL.TXT'):
            for sec, kv in cd.parse_bute(text[name]):
                if not (sec.startswith('ItemInfo') or sec.startswith('SetItemInfo')):
                    continue
                d = {k.lower(): v for k, v in kv.items()}
                menus = [v for k, v in sorted(d.items()) if k.startswith('menu_name') and v]
                self.shop_base.setdefault(cd._int(d['itemno']), menus)

    def section(self, item_no):
        e = self.items.get(item_no)
        return self.secs[e[0]] if e else None

    def name(self, item_no):
        d = self.section(item_no)
        if not d:
            return ''
        n = d.get('itemname', '')
        if n.startswith('$'):
            n = self.strings.get(n[1:], '')
        return n.strip()

    def has_image(self, item_no):
        d = self.section(item_no) or {}
        return bool(d.get('inventoryicon') or d.get('detailinfoimage'))

    def available(self, item_no):
        """[Supply*] TotalPossibleItem / Available_ItemID*: the case's possible items"""
        d = self.section(item_no) or {}
        if 'totalpossibleitem' not in d:
            return []
        n = cd._int(d['totalpossibleitem'])
        return [cd._int(d['available_itemid%d' % k]) for k in range(n) if ('available_itemid%d' % k) in d]


EXTRA_GACHA = ('CAE_GachaponInfo_Item', 'CAE_GachaponInfo_Product', 'CAE_GachaponInfo_Product_FromLog')


def generate(master, client, extra=None):
    items = {r['ItemNo']: r for r in load_table(master, 'CBT_ItemInfo')}
    products = {r['ProductID']: r for r in load_table(master, 'CBT_ProductInfo')}
    shop_view = {r['ProductID'] for r in load_table(master, 'CBT_ProductInfo_ShopView') if r['ShopView'] == 1}
    gacha = collections.defaultdict(list)
    for name in ('CBT_ItemInfo_GachaponInfo_Item', 'CBT_ItemInfo_GachaponInfo_Product'):
        for r in load_table(master, name):
            gacha[r['GachaponItemNo']].append(r)
    # recover_gacha.py: cases whose table the October 2023 backup lacks (never mixed into a case of master)
    for name in EXTRA_GACHA:
        path = os.path.join(extra or '', name + '.json')
        if extra and os.path.isfile(path):
            for r in load_table(extra, name):
                if r['GachaponItemNo'] not in gacha or gacha[r['GachaponItemNo']][0].get('_extra'):
                    r['_extra'] = True
                    gacha[r['GachaponItemNo']].append(r)
    double = {}
    for name in ('CBT_ItemInfo_GachaponInfo_Item_Double', 'CBT_ItemInfo_GachaponInfo_Product_Double'):
        for r in load_table(master, name):
            double[r['DoubleGachaponItemNo']] = r
    # the items of a new character (cbp_character_create: defaultweapon 1..6) and the base items
    default_items = {20, 24, 0, 7, 4007, 7001}

    singles = collections.defaultdict(list)     # base ItemNo -> its single-item BR products (base + rental)
    for p in sorted(products.values(), key=lambda p: p['ProductID']):
        if p['ItemNum'] == 1:
            singles[p['ItemNo00'] % RENTAL].append(p)
    active = {i for i, ps in singles.items() if any(p['ProductID'] in shop_view for p in ps)}

    def real_prices(i):
        return [p for p in singles.get(i, []) if p['Price'] not in (0, 99999)]

    # BR price relations (medians over the items that have both)
    def first_price(i, sale, consume, period, rental=None):
        for p in real_prices(i):
            if p['SaleType'] == sale and p['ConsumeType00'] == consume and p['Period00'] == period and \
                    (rental is None or (p['ItemNo00'] >= RENTAL) == rental):
                return p['Price']
        return None

    base_items = sorted(i for i in items if i < RENTAL)
    gp_perm = {i: first_price(i, 0, CT_NORMAL, PERMANENT) for i in base_items}
    nx_perm = {i: first_price(i, 1, CT_NORMAL, PERMANENT) or first_price(i, 1, CT_FUNCTION, PERMANENT) for i in base_items}
    gp_day = {i: first_price(i, 0, CT_NORMAL, 1) for i in base_items}

    def ratio(a, b):
        r = [a[i] / b[i] for i in base_items if a.get(i) and b.get(i)]
        return statistics.median(r) if r else None
    gp_per_nx = ratio(gp_perm, nx_perm) or 6.0
    perm_per_day = ratio(gp_perm, gp_day) or 54.0
    nx_perm_per = {}
    for d in (90, 30, 7, 1):
        nx_d = {i: first_price(i, 1, CT_NORMAL, d) for i in base_items}
        nx_perm_per[d] = ratio(nx_perm, nx_d)
    gp_type_median = {}
    nx_type_median = {}
    for t in sorted({it['ItemType'] for it in items.values()}):
        g = [v for i, v in gp_perm.items() if v and items[i]['ItemType'] == t]
        n = [v for i, v in nx_perm.items() if v and items[i]['ItemType'] == t]
        if g:
            gp_type_median[t] = statistics.median(g)
        if n:
            nx_type_median[t] = statistics.median(n)

    def nx_price(i, consume, period):
        it = items[i]
        if consume in GACHA_CTS:
            v = first_price(i, 1, consume, period) or first_price(i, 0, consume, period)
            ps = [p['Price'] for p in real_prices(i) if p['ConsumeType00'] == consume]
            return round_to(v or (min(ps) if ps else 1000), 10)
        if consume == CT_FREQUENCY:
            units = [p['Price'] / p['Period00'] for p in real_prices(i) if p['ConsumeType00'] == CT_FREQUENCY and p['Period00'] > 0
                     and p['SaleType'] == 1]
            return round_to((min(units) if units else 100) * period, 10)
        v = nx_perm.get(i)
        if v is None:
            for d in (90, 30, 7, 1):
                x = first_price(i, 1, consume, d) or first_price(i, 1, CT_NORMAL, d)
                if x and nx_perm_per.get(d):
                    v = x * nx_perm_per[d]
                    break
        if v is None and gp_perm.get(i):
            v = gp_perm[i] / gp_per_nx
        if v is None:
            v = nx_type_median.get(it['ItemType'], 4900)
        return round_to(v, 10)

    def gp_price(i, consume, period):
        it = items[i]
        if consume == CT_FREQUENCY:
            units = [p['Price'] / p['Period00'] for p in real_prices(i) if p['ConsumeType00'] == CT_FREQUENCY and p['Period00'] > 0
                     and p['SaleType'] in (0, 3)]
            return round_to((min(units) if units else 1000) * period, 100)
        v = gp_perm.get(i)
        if v is None and nx_perm.get(i):
            v = nx_perm[i] * gp_per_nx
        if v is None and gp_day.get(i):
            v = gp_day[i] * perm_per_day
        if v is None:
            g1 = first_price(i, 0, CT_NORMAL, 1, rental=True) or first_price(i, 3, CT_NORMAL, 7)
            if g1:
                v = g1 * perm_per_day
        if v is None:
            v = gp_type_median.get(it['ItemType'], 50000)
        return round_to(v, 100)

    # Keep valid items whose localization was omitted from this client release.
    # Names must come from the original master database, never invented labels.
    name_fallbacks = {}
    for i in base_items:
        sec = client.section(i) or {}
        key = sec.get('itemname', '')
        name = (items[i]['Name'] or '').strip()
        if not client.name(i) and key.startswith('$') and name and client.has_image(i) and i in client.shop_base:
            name_fallbacks[key[1:].lower()] = name

    def client_ok(i):
        if i not in client.items:
            return 'not in the client item list (ITEMS.TXT)'
        if not client.name(i) and (client.section(i) or {}).get('itemname', '')[1:].lower() not in name_fallbacks:
            return 'the client has no name for it (STRINGLIST.TXT lacks its ItemName)'
        if not client.has_image(i):
            return 'the client has no image for it (internal item)'
        if i not in client.shop_base:
            return 'no shop entry in the client (SHOP_ITEM_LIST ItemInfo)'
        return None

    #
    # Supply cases require complete original BR probability tables.
    #

    def openable(i):
        if i in gacha and sum(r['Percentage'] for r in gacha[i]) >= 10000:
            return True
        if i in double:
            members = [double[i]['GachaponItemNo%d' % k] for k in range(5)]
            members = [m for m in members if m]
            return bool(members) and all(m in gacha and sum(r['Percentage'] for r in gacha[m]) >= 10000 for m in members)
        return False

    #
    # the synthetic product of an item: (sale type, consume type, period) or the reason to skip it
    #
    def template(i):
        it = items[i]
        t, d = it['ItemType'], it['Detailtype'] or 0
        cts = {p['ConsumeType00'] for p in singles.get(i, [])}
        sales = {p['SaleType'] for p in singles.get(i, [])}
        if i in default_items:
            return 'default equipment of every character (a purchase is refused like on the BR server)'
        if t == T_GP:
            return 'GP item (the wallet itself)'
        if t == T_EXP:
            return 'EXP item (converted to experience, not an inventory item)'
        if t == T_SALE_COUPON or CT_SALE_COUPON in cts:
            return 'sale coupon (consume type 10 cannot be activated on the BR server)'
        if it['ClanUnlock']:
            return 'clan level item (no clan in single player)'
        if t == T_DISPOSABLE and d in CLAN_MASTER_SUBTYPES:
            return 'clan master item (no clan in single player)'
        if i in ACTIVATE_BLOCK_ITEMS:
            return 'activation blocked on the BR server (nation code change)'
        if t == T_PLUS:
            if not openable(i):
                return 'supply case without contents (no verified BR gachapon probability table)'
            # the consume type follows the case's table: prize products into the inbox (6) or prize
            # items into the inventory (2). The BR product of Supply Crate MYST-Bronze game (5917,
            # not in the BR shop) has 2 with a product table: its prizes would not be found.
            if i in double:
                ct = CT_GACHA_DOUBLE
            else:
                ct = CT_GACHA_PRODUCT if any('ProductID' in r for r in gacha[i]) else CT_GACHA_ITEM
            return (1, ct, 1)
        if t == T_DISPOSABLE:
            if CT_FREQUENCY in cts or (not cts and d in FREQUENCY_SUBTYPES):
                return (1, CT_FREQUENCY, FREQUENCY_COUNT)
            if CT_FUNCTION in cts or not cts:
                return (1, CT_FUNCTION, PERMANENT)
            return (1, CT_NORMAL, PERMANENT)
        if t in T_MATERIALS:
            gp = bool(sales & {0, 3}) or not sales
            return (0 if gp else 1, CT_FREQUENCY, FREQUENCY_COUNT)
        gp = bool(sales & {0, 3}) or not singles.get(i)
        return (0 if gp else 1, CT_NORMAL, PERMANENT)

    # Client preview lists contain no odds; only BR tables may grant rewards.

    def product_row(pid, name, sale, price, item_no, consume, period, shop):
        row = [pid, name, sale, price, price, 0, 1, item_no, consume, period] + [0, 0, 0] * 4 + [0, 0, shop]
        return row

    synth = {}          # ProductID -> row
    skipped = []
    for i in base_items:
        if i in active:
            continue
        why = client_ok(i)
        tpl = template(i) if why is None else why
        if isinstance(tpl, str):
            skipped.append([i, items[i]['Name'], items[i]['ItemType'], tpl])
            continue
        sale, consume, period = tpl
        price = gp_price(i, consume, period) if sale == 0 else nx_price(i, consume, period)
        pid = synth_id(sale, consume, period, i)
        synth[pid] = product_row(pid, items[i]['Name'], sale, price, i, consume, period, 1)

    return {
        'name_fallbacks': name_fallbacks,
        'synth': [synth[k] for k in sorted(synth)],
        'skipped': skipped,
        'stats': {
            'items': len(base_items), 'in_br_shop': len(active & set(base_items)),
            'synthetic_in_shop': sum(1 for r in synth.values() if r[-1] == 1),
            'synthetic_case_only': sum(1 for r in synth.values() if r[-1] == 0),
            'skipped': len(skipped),
            'extra_cases': len({g for g, rows in gacha.items() if rows and rows[0].get('_extra')}),
            'ratios': {'gp_per_nx': gp_per_nx, 'perm_per_day': perm_per_day},
        },
    }


def table_json(name, columns, rows):
    cols = ', '.join(json.dumps({'name': c, 'type': t}, ensure_ascii=False) for c, t in columns)
    out = ['{', ' "table": %s,' % json.dumps(name), ' "columns": [%s],' % cols, ' "rows": [']
    out += ['  ' + json.dumps(r, ensure_ascii=False, separators=(',', ':')) + (',' if k + 1 < len(rows) else '')
            for k, r in enumerate(rows)]
    out += [' ]', '}', '']
    return '\n'.join(out)


def render(res):
    prod_cols = [(c, 'nvarchar' if c == 'ProductName' else 'int') for c in MASTER_COLUMNS] + [('ShopView', 'int')]
    sk_cols = [('ItemNo', 'int'), ('Name', 'nvarchar'), ('ItemType', 'int'), ('Reason', 'nvarchar')]
    return {
        'CAE_AllItems_ProductInfo.json': table_json('CAE_AllItems_ProductInfo', prod_cols, res['synth']),
        'CAE_AllItems_Skipped.json': table_json('CAE_AllItems_Skipped', sk_cols, res['skipped']),
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--attributes', default=default_attributes())
    ap.add_argument('--master', default=os.path.join(REPO, 'MacPort', 'cae-lobby', 'data', 'master'))
    ap.add_argument('--out', default=os.path.join(REPO, 'MacPort', 'cae-lobby', 'data', 'extra'))
    ap.add_argument('--native-names', default=os.path.join(REPO, 'native', 'game', 'compat', 'all_items_names.inc'))
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    res = generate(a.master, Client(a.attributes), a.out)
    files = render(res)
    names = '// Generated by MacPort/tools/all_items/gen_all_items.py from original BR master names.\n'
    names += '// Fill only missing or empty localization keys (STRINGLIST.TXT has 83 of these keys with an\n'
    names += '// empty value, e.g. Case_Name_757 = ""); existing translations always win.\n'
    names += '{\n'
    names += 'auto fill_name = [this](const char* key, const char* value) {\n'
    names += '\tstringMap::iterator it = m_kStrings.find(key);\n'
    names += '\tif (it == m_kStrings.end()) m_kStrings.insert(stringMap::value_type(key, value));\n'
    names += '\telse if (it->second.empty()) it->second = value;\n'
    names += '};\n'
    for key, value in sorted(res['name_fallbacks'].items()):
        names += 'fill_name(%s, %s);\n' % (json.dumps(key), json.dumps(value, ensure_ascii=False))
    names += '}\n'

    st = res['stats']
    print('items %d: %d in the BR shop, %d synthetic shop products, %d case-only products, %d skipped; '
          '%d supply cases with a recovered table (recover_gacha.py)'
          % (st['items'], st['in_br_shop'], st['synthetic_in_shop'], st['synthetic_case_only'], st['skipped'],
             st['extra_cases']))
    reasons = collections.Counter(r[3] for r in res['skipped'])
    for r, n in reasons.most_common():
        print('  skipped %4d: %s' % (n, r))
    if a.check:
        bad = [n for n, data in files.items()
               if not os.path.isfile(os.path.join(a.out, n)) or open(os.path.join(a.out, n), encoding='utf-8').read() != data]
        if not os.path.isfile(a.native_names) or open(a.native_names, encoding='utf-8').read() != names:
            bad.append(a.native_names)
        for n in bad:
            print('out of date: %s' % os.path.join(a.out, n))
        return 1 if bad else 0
    with open(a.native_names, 'w', encoding='utf-8') as f:
        f.write(names)
    os.makedirs(a.out, exist_ok=True)
    for n, data in files.items():
        with open(os.path.join(a.out, n), 'w', encoding='utf-8') as f:
            f.write(data)
    print('wrote %s' % a.out)
    return 0


if __name__ == '__main__':
    sys.exit(main())
