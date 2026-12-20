#!/usr/bin/env python3
"""shop_grow_inventory.py MASTER_DIR STATE_JSON N - adds N GP rental items to the (only) account of a
cae-lobby state file, for the unlimited inventory part of shop_run.sh.

The items are the ItemNo00 of distinct one-item GP rental products of the shop (CBT_ProductInfo
>= 100000000, in CBT_ProductInfo_ShopView, SaleType 0, no clan unlock) the account does not own yet,
rented for 14 days - what N purchases in the shop would have left in CBT_UserInventory.
"""
import datetime
import json
import sys


def table(master, name):
    with open('%s/%s.json' % (master, name), encoding='utf-8') as f:
        d = json.load(f)
    cols = [c['name'] for c in d['columns']]
    return [dict(zip(cols, r)) for r in d['rows']]


def main() -> int:
    master, path, n = sys.argv[1], sys.argv[2], int(sys.argv[3])
    items = {r['ItemNo']: r for r in table(master, 'CBT_ItemInfo')}
    shop_view = {r['ProductID'] for r in table(master, 'CBT_ProductInfo_ShopView')}
    with open(path, encoding='utf-8') as f:
        state = json.load(f)
    inv = state['accounts'][0]['CBT_UserInventory']
    owned = {r['ItemNo'] for r in inv}
    now = datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None)
    fmt = lambda t: t.strftime('%Y-%m-%d %H:%M:%S.0000000')
    seq = state['sequences']['InventorySeqNo']
    added = 0
    for p in table(master, 'CBT_ProductInfo'):
        if added == n:
            break
        it = p['ItemNo00']
        if (p['ProductID'] < 100000000 or p['ProductID'] not in shop_view or p['SaleType'] != 0 or p['ItemNum'] != 1
                or it in owned or it not in items or items[it].get('ClanUnlock')):
            continue
        owned.add(it)
        inv.append({'InventorySeqNo': seq, 'ItemNo': it, 'ParentInventorySeqNo': 0, 'ParentInventorySeqNo_OFCR': 0,
                    'DStyleType': 1, 'StartDate': fmt(now), 'EndDate': fmt(now + datetime.timedelta(days=14)),
                    'UseType': 1, 'Period': 14, 'defaultweapon': 0, 'remaincount': 0, 'Functioninfo': -1,
                    'Functioninfo_OFCR': -1, 'ProductID': p['ProductID'], 'P_TypeSlot': -2, 'B_TypeSlot': -2,
                    'T_TypeSlot': -2})
        seq += 1
        added += 1
    state['sequences']['InventorySeqNo'] = seq
    with open(path, 'w', encoding='utf-8') as f:
        json.dump(state, f, indent=1, ensure_ascii=False)
    print('%d items added, %d in the inventory' % (added, len(inv)))
    return 0 if added == n else 1


if __name__ == '__main__':
    sys.exit(main())
