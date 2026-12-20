#!/usr/bin/env python3
"""
Shop protocol test of cae-lobby (WP-LSHOP, native/PLAN_SINGLEPLAYER.md L10/L11): the BR catalogue,
purchases with GP and NX, the inbox, equipment, sell back, persistence across restarts, the
unlimited wallet and the unlimited inventory - against the BR client's wire structs
(tests/wire_win32.json) and the BR master data (data/master/*.json).

  [1] login with a fresh state file, CLR_CharLogin list versions (CBT_TableVersion)
  [2] shop lists: CL_SHOPVIEW (4201 products of CBT_ProductInfo_ShopView), the "already current"
      answer, gift / hot / new / sale lists, sell back prices, product price, sale block / unlock,
      first buy products
  [3] wallet = unlimited: CLR_CharCash and the purchase money stay 999,999,999
  [4] GP purchase of a rental weapon (CLR_CharItemPurchase: uitem, end time + 1 day, item no -1),
      ERD_RENT_ALREADY_RENT on the second purchase, ERD_NOT_SALE_PRODUCT_ID / ERD_NO_PRODUCT_ID
  [5] NX purchase -> inbox (CLR_CharStore) -> activation (CLR_CharStoreItemUse) -> inventory;
      ERD_PERMANENT_ITEM_EXIST for a second permanent item
  [6] supply case bought with NX, opened from the inbox (a product of the case into the inbox)
  [7] equip the bought weapon (CLR_CharEquipInfo), sell back an item (CL_CHAR_ITEM_EXPIRE)
  [8] restart: CA_NAUTH answers the stored character (result 1 + AC_SERVER_LIST, no nickname
      screen), the inventory, equipment and inbox are still there
  [9] inventory = unlimited: 300 more items -> CLR_CharItem 250 + LC_IvenItemSupply (3 each)
  [10] inventory = limited (the BR rule): ERR_NOT_ENOUGH_INVENTORY at 250 items
  [11] wallet = normal: 2000 GP for a new character, the price is taken off, no NX
"""
import argparse, datetime, json, os, random, shutil, struct, sys, tempfile, time

from wire import (Builder, Server, connect, expect, field, off, pid, recv_msg, size, ROOT)
import wire

UID = 0xCAE00001
ERR_STATE = 3
ERD_NO_PRODUCT_ID, ERD_NOT_SALE_PRODUCT_ID = 0x5b, 0x5c
ERD_PERMANENT_ITEM_EXIST, ERD_RENT_ALREADY_RENT = 0x65, 0xb6
ERR_NOT_ENOUGH_MONEY, ERR_NOT_ENOUGH_INVENTORY, ERD_NOT_ENOUGH_CASH = 0x35, 0x36, 0x64
ERR_ITEM_EXPIRE_FAIL = 0x15
UNLIMITED = 999999999
DAY = 24 * 3600 * 10 ** 7
PERMANENT = (66126778 << 32) | 3090147712

MASTER = os.path.join(ROOT, 'data', 'master')


def ok(msg):
    print('  ok  ' + msg)


def table_in(directory, name):
    t = json.load(open(os.path.join(directory, name + '.json')))
    cols = [c['name'] for c in t['columns']]
    return [dict(zip(cols, r)) for r in t['rows']]


def table(name):
    return table_in(MASTER, name)


PRODUCTS = {r['ProductID']: r for r in table('CBT_ProductInfo')}
ITEMS = {r['ItemNo']: r for r in table('CBT_ItemInfo')}
SHOP_VIEW = sorted(r['ProductID'] for r in table('CBT_ProductInfo_ShopView') if r['ShopView'] == 1)
# A case is sold only with a complete table: data/master, or data/extra (recover_gacha.py: the
# March 2024 BR backup's own tables, and estimates from its activation log for the cases that have
# a table in neither backup). Cases without contents must never be sold.
ORIGINAL_SHOP_VIEW = list(SHOP_VIEW)
GACHA_TOTALS = {}
for name in ('CBT_ItemInfo_GachaponInfo_Item', 'CBT_ItemInfo_GachaponInfo_Product'):
    for row in table(name):
        GACHA_TOTALS[row['GachaponItemNo']] = GACHA_TOTALS.get(row['GachaponItemNo'], 0) + row['Percentage']
MASTER_CASES = set(GACHA_TOTALS)
EXTRA_GACHA = {}            # case ItemNo -> rows of data/extra (only cases data/master lacks)
for name in ('CAE_GachaponInfo_Item', 'CAE_GachaponInfo_Product', 'CAE_GachaponInfo_Product_FromLog'):
    path = os.path.join(ROOT, 'data', 'extra', name + '.json')
    if os.path.isfile(path):
        for row in table_in(os.path.dirname(path), name):
            if row['GachaponItemNo'] not in MASTER_CASES:
                EXTRA_GACHA.setdefault(row['GachaponItemNo'], []).append(dict(row, table=name))
                GACHA_TOTALS[row['GachaponItemNo']] = GACHA_TOTALS.get(row['GachaponItemNo'], 0) + row['Percentage']
VERIFIED_CASES = {i for i, total in GACHA_TOTALS.items() if total >= 10000}
for name in ('CBT_ItemInfo_GachaponInfo_Item_Double', 'CBT_ItemInfo_GachaponInfo_Product_Double'):
    for row in table(name):
        members = [row['GachaponItemNo%d' % k] for k in range(5) if row['GachaponItemNo%d' % k]]
        if members and all(i in VERIFIED_CASES for i in members):
            VERIFIED_CASES.add(row['DoubleGachaponItemNo'])
UNVERIFIED_PRODUCTS = {p for p, r in PRODUCTS.items() if r['ConsumeType00'] in (2, 6, 8) and r['ItemNo00'] not in VERIFIED_CASES}
SHOP_VIEW = [p for p in SHOP_VIEW if p not in UNVERIFIED_PRODUCTS]

VERSIONS = {r['TableName']: r['VersionNo'] for r in table('CBT_TableVersion')}
SELL_BACK = {r['ItemNo']: r['SellBackPrice'] for r in table('CBT_ItemInfo_SellBackPrice') if r['SellBackPrice'] > 0}

# data/extra (MacPort/tools/all_items): the all-items products; all_items_in_shop = on (the default)
# adds the ShopView 1 rows to CL_SHOPVIEW, every row has a CLR_PRODUCT_PRICE entry, and both lists get
# version + 1000
EXTRA = os.path.join(ROOT, 'data', 'extra')
EXTRA_PRODUCTS = {r['ProductID']: r for r in table_in(EXTRA, 'CAE_AllItems_ProductInfo')} \
    if os.path.isfile(os.path.join(EXTRA, 'CAE_AllItems_ProductInfo.json')) else {}
EXTRA_SHOP = sorted(p for p, r in EXTRA_PRODUCTS.items() if r['ShopView'] == 1)
EXTRA_STEP = 1000 if EXTRA_PRODUCTS else 0
WANT_VERSIONS = dict(VERSIONS)
WANT_VERSIONS['CBT_ProductInfo_ShopView'] = VERSIONS['CBT_ProductInfo_ShopView'] + EXTRA_STEP
WANT_VERSIONS['CBT_ProductInfo_Price'] = VERSIONS['CBT_ProductInfo_Price'] + EXTRA_STEP
for name in ('ShopView', 'Gift', 'HotTag', 'NewTag', 'SaleTag', 'FirstBuy'):
    WANT_VERSIONS['CBT_ProductInfo_' + name] += 2000

GP_RENTAL = 100000001      # MP5A4, 1 day, 1150 GP (sale type 0, a rental: product and item >= 100000000)
NX_DAY = 1259              # (ACE) MP5 MOD, 1 day, 900 NX
NX_PERMANENT = 1263        # (ACE) MP5 MOD, permanent, 24900 NX
NX_CASE = 11807            # MYST-Advanced Gear Mod, 1 case, consume type 6 (gachapon -> inbox)
DEFAULT_ITEMS = [20, 24, 0, 7, 4007, 7001]


def ft_now():
    return int((time.time() + 11644473600) * 10 ** 7)


def ft(msg, sname, path):
    return (msg.u32(sname, path + '.dwHighDateTime') << 32) | msg.u32(sname, path + '.dwLowDateTime')


# ---- session -----------------------------------------------------------------------------------

def login(srv, name='Shopper', expect_stored=False):
    """auth (new character or the stored one) + CL_CHAR_LOGIN; returns the lobby socket"""
    s = connect(srv.auth_port)
    s.sendall(Builder('CA_CrcCheck').bytes())
    expect(s, 'CAR_CRCCHECK', 'CAR_CrcCheck')
    s.sendall(Builder('CA_NAuthEx').wstr('m_szNexonID', 'admin').wstr('m_szPassword', 'admin').bytes())
    r = expect(s, 'CAR_NAUTH', 'CAR_NAuth')
    if expect_stored:
        assert r.i32('CAR_NAuth', 'm_nResult') == 1, 'stored character: CAR_NAuth result %d' % r.i32('CAR_NAuth', 'm_nResult')
        assert r.u32('CAR_NAuth', 'm_dwUID') == UID
        r = expect(s, 'AC_SERVER_LIST', 'AC_ServerList')
        assert r.u32('AC_ServerList', 'm_dwServerNum') == 1
        ok('CA_NAUTH -> CAR_NAUTH result 1 + AC_SERVER_LIST (stored character, no nickname screen)')
    else:
        assert r.i32('CAR_NAuth', 'm_nResult') == 0 and r.u32('CAR_NAuth', 'm_nReason') == (3 << 16 | 30)
        s.sendall(Builder('CA_CharCreate').u32('m_dwFace', 1).wstr('m_szCharName', name).bytes())
        expect(s, 'CAR_CHARCREATE', 'CAR_CharCreate')
        expect(s, 'AC_SERVER_LIST', 'AC_ServerList')
    s.sendall(Builder('CA_ServerSelect').u32('m_dwServerID', 0).bytes())
    expect(s, 'CAR_SERVER_SELECT', 'CAR_ServerSelect')
    s.close()
    time.sleep(0.2)
    s = connect(srv.lobby_port)
    s.sendall(Builder('CL_CharLogin').u32('m_dwUID', UID).bytes())
    r = expect(s, 'CLR_CHAR_LOGIN', 'CLR_CharLogin')
    return s, r


def counted(s, name, sname, array):
    """a SetCount() reply: header + m_dwCount (or count_) elements"""
    m = recv_msg(s)
    assert m.id == pid(name), 'expected %s, got %s' % (name, m.name)
    hdr = off(sname, array)
    esz = field(sname, array)[1]
    cname = 'count_' if sname == 'CLR_FirstBuyProduct' else 'm_dwCount'
    n = m.u32(sname, cname)
    assert len(m.data) == hdr + n * esz, '%s: %d bytes, header %d + %d x %d' % (name, len(m.data), hdr, n, esz)
    return m, n


def ids(m, sname, array, n):
    o, esz, _, _ = field(sname, array)
    return [struct.unpack_from('<I', m.data, o + k * esz)[0] for k in range(n)]


def char_items(s):
    """CL_CHAR_ITEM: CLR_CharItem + the LC_IvenItemSupply messages after it -> ({uitem: item}, supplied)"""
    s.sendall(Builder('CL_CharItem').bytes())
    m, n = counted(s, 'CLR_CHAR_ITEM', 'CLR_CharItem', 'm_CharItem')
    o, esz, _, _ = field('CLR_CharItem', 'm_CharItem')
    items = {}
    for k in range(n):
        uitem, item_no = struct.unpack_from('<II', m.data, o + k * esz)
        end = struct.unpack_from('<Q', m.data, o + k * esz + off('_CHARACTER_ITEM', 'm_ftEndTime'))[0]
        default = struct.unpack_from('<I', m.data, o + k * esz + off('_CHARACTER_ITEM', 'm_dwDefaultWeaponType'))[0]
        items[uitem] = {'item': item_no, 'end': end, 'default': default}
    supplied = 0
    s.settimeout(1.0)
    try:
        while True:
            m = recv_msg(s)
            assert m.id == pid('LC_INVEN_ITEM_SUPPLY'), m.name
            c = m.u32('LC_IvenItemSupply', 'm_dwCount')
            assert 1 <= c <= 3 and len(m.data) == off('LC_IvenItemSupply', 'm_rInvenItemSupply') + 20 * c, (c, len(m.data))
            o = off('LC_IvenItemSupply', 'm_rInvenItemSupply')
            for k in range(c):
                item_no, uitem, end, qty = struct.unpack_from('<iIQI', m.data, o + 20 * k)
                assert uitem not in items, 'uitem %d twice' % uitem
                items[uitem] = {'item': item_no, 'end': end, 'default': 0}
                supplied += 1
    except (TimeoutError, OSError):
        pass
    finally:
        s.settimeout(wire.TIMEOUT)
    return items, supplied


def purchase(s, product_id, balance=0, uitem0=0):
    b = Builder('CL_CharItemPurchase').u32('m_dwProductID', product_id).u32('m_dwBalanceType', balance) \
        .u32('m_rdwUItemID[0]', uitem0)
    for k in range(5):
        b.u32('m_rdwOption[%d]' % k, 0xFFFFFFFF)
    s.sendall(b.bytes())
    return expect(s, 'CLR_CHAR_ITEM_PURCHASE', 'CLR_CharItemPurchase')


def assert_reason(m, sname, detail):
    res, reason = m.i32(sname, 'm_nResult'), m.u32(sname, 'm_nReason')
    assert res == 0 and reason == (ERR_STATE << 16 | detail), (res, hex(reason), hex(ERR_STATE << 16 | detail))


def cash(s):
    s.sendall(Builder('CL_CharCash').bytes())
    r = expect(s, 'CLR_CHAR_CASH', 'CLR_CharCash')
    return r.u32('CLR_CharCash', 'm_dwBalance'), r.u32('CLR_CharCash', 'm_dwPrepaid')


def inbox(s):
    s.sendall(Builder('CL_CharStore').u32('m_dwRequestPage', 50).u32('m_dwLastStoreItemID', 0).bytes())
    m, n = counted(s, 'CLR_CHAR_STORE', 'CLR_CharStore', 'm_rStoreItem')
    o, esz, _, _ = field('CLR_CharStore', 'm_rStoreItem')
    out = []
    for k in range(n):
        seq, product, gift, confirm = struct.unpack_from('<IIII', m.data, o + k * esz)
        out.append({'seq': seq, 'product': product, 'gift': gift, 'confirm': confirm})
    return m.u32('CLR_CharStore', 'm_dwTotalStoreItemNum'), out


def activate(s, seq, product):
    b = Builder('CL_CharStoreItemUse').u32('m_dwInboxUProductID', seq).u32('m_dwProductID', product)
    for k in range(5):
        b.u32('m_rdwOption[%d]' % k, 0xFFFFFFFF)
    s.sendall(b.bytes())
    return expect(s, 'CLR_CHAR_STORE_ITEM_USE', 'CLR_CharStoreItemUse')


# ---- scenarios ---------------------------------------------------------------------------------

def catalogue(s, login_reply):
    L = 'CLR_CharLogin'
    for f, t in [('m_dwCurrentShopViewNo', 'CBT_ProductInfo_ShopView'), ('m_dwCurrentGiftTypeNo', 'CBT_ProductInfo_Gift'),
                 ('m_dwCurrentHotItemsNo', 'CBT_ProductInfo_HotTag'), ('m_dwCurrentNewItemsNo', 'CBT_ProductInfo_NewTag'),
                 ('m_dwCurrentSaleItemsNo', 'CBT_ProductInfo_SaleTag'), ('m_dwCurrentSellBackPriceNo', 'CBT_ItemInfo_SellBackPrice'),
                 ('m_dwCurrentProductPriceNo', 'CBT_ProductInfo_Price'), ('m_dwCurrentSaleBlockNo', 'CBT_NXSale_Block'),
                 ('m_dwCurrentSaleUnlockNo', 'CBT_NXSale_Unlock'), ('m_dwCurrentFirstBuyProductNo', 'CBT_ProductInfo_FirstBuy')]:
        assert login_reply.u32(L, f) == WANT_VERSIONS[t], (f, login_reply.u32(L, f), WANT_VERSIONS[t])
    ok('CLR_CHAR_LOGIN: shop list versions = CBT_TableVersion (shop view and price + %d: data/extra)' % EXTRA_STEP)

    s.sendall(Builder('CL_ShopView').u32('m_dwCurrentShopViewNo', 0).bytes())
    m, n = counted(s, 'CLR_SHOPVIEW', 'CLR_ShopView', 'm_rdwShopViewProductID')
    want = sorted(SHOP_VIEW + EXTRA_SHOP)
    assert len(ORIGINAL_SHOP_VIEW) == 4201 and n == len(want) and ids(m, 'CLR_ShopView', 'm_rdwShopViewProductID', n) == want, n
    assert m.u32('CLR_ShopView', 'm_dwCurrentShopViewNo') == WANT_VERSIONS['CBT_ProductInfo_ShopView']
    ok('CL_SHOPVIEW (0) -> CLR_SHOPVIEW (%d bytes, the 4201 ShopView products + %d all-items products in ProductID order)'
       % (len(m.data), len(EXTRA_SHOP)))
    cur = WANT_VERSIONS['CBT_ProductInfo_ShopView']
    s.sendall(Builder('CL_ShopView').u32('m_dwCurrentShopViewNo', cur).bytes())
    m, n = counted(s, 'CLR_SHOPVIEW', 'CLR_ShopView', 'm_rdwShopViewProductID')
    assert n == 0 and m.u32('CLR_ShopView', 'm_dwCurrentShopViewNo') == cur
    ok('CL_SHOPVIEW (%d, current) -> version only, count 0' % cur)

    for req, rep, sname, arr, want in [
            ('CL_GiftType', 'CLR_GIFTTYPE', 'CLR_GiftType', 'm_rdwGiftTypeProductID', 137),
            ('CL_HotItems', 'CLR_HOTITEMS', 'CLR_HotItems', 'm_rdwHotItemsProductID', 6),
            ('CL_NewItems', 'CLR_NEWITEMS', 'CLR_NewItems', 'm_rdwNewItemsProductID', 6),
            ('CL_SaleItems', 'CLR_SALEITEMS', 'CLR_SaleItems', 'm_rdwSaleItemsProductID', 0),
            ('CL_SellBackPrice', 'CLR_SELLBACK_PRICE', 'CLR_SellBackPrice', 'm_rSellBackPrice', len(SELL_BACK)),
            ('CL_ProductPrice', 'CLR_PRODUCT_PRICE', 'CLR_ProductPrice', 'm_rProductPrice', 1 + len(EXTRA_PRODUCTS)),
            ('CL_SaleBlock', 'CLR_SALE_BLOCK', 'CLR_SaleBlock', 'm_rSaleBlock', 0),
            ('CL_SaleUnlock', 'CLR_SALE_UNLOCK', 'CLR_SaleUnlock', 'm_rSaleUnlock', 194),
            ('CL_FirstBuyProduct', 'CLR_FIRST_BUY_PRODUCT', 'CLR_FirstBuyProduct', 'products_', 8)]:
        s.sendall(Builder(req).bytes())
        m, n = counted(s, rep, sname, arr)
        assert n == want, (rep, n, want)
        ok('%s (0) -> %s (%d entries, %d bytes)' % (req, rep, n, len(m.data)))
    # _SELLBACK_PRICE {WORD, DWORD} packed: 6 bytes each, in ItemNo order
    s.sendall(Builder('CL_SellBackPrice').u32('m_dwCurrentSellBackPriceNo', 0).bytes())
    m, n = counted(s, 'CLR_SELLBACK_PRICE', 'CLR_SellBackPrice', 'm_rSellBackPrice')
    o = off('CLR_SellBackPrice', 'm_rSellBackPrice')
    first = struct.unpack_from('<HI', m.data, o)
    assert field('CLR_SellBackPrice', 'm_rSellBackPrice')[1] == 6 and first == (1, SELL_BACK[1]), first
    s.sendall(Builder('CL_SellBackPrice').u32('m_dwCurrentSellBackPriceNo', VERSIONS['CBT_ItemInfo_SellBackPrice']).bytes())
    m, n = counted(s, 'CLR_SELLBACK_PRICE', 'CLR_SellBackPrice', 'm_rSellBackPrice')
    assert n == 0
    ok('CLR_SELLBACK_PRICE entries are 6 bytes (item 1: %d GP); a current client gets the version only' % SELL_BACK[1])


def wallet_unlimited(s):
    assert cash(s) == (UNLIMITED, UNLIMITED)
    ok('CL_CHAR_CASH -> NX %d, prepaid %d (wallet = unlimited)' % (UNLIMITED, UNLIMITED))


def gp_purchase(s):
    S = 'CLR_CharItemPurchase'
    t0 = ft_now()
    r = purchase(s, GP_RENTAL)
    assert r.i32(S, 'm_nResult') == 1, hex(r.u32(S, 'm_nReason'))
    uitem = r.u32(S, 'm_dwUItemID')
    end = ft(r, S, 'm_ftEndTime')
    assert r.u32(S, 'm_dwMoney') == UNLIMITED and r.i32(S, 'm_nItemNo') == -1 and r.u32(S, 'm_dwItemPeriod') == 1
    assert abs(end - (t0 + DAY)) < 60 * 10 ** 7, (end, t0 + DAY)
    ok('GP purchase %d (%s, 1 day) -> CLR_CHAR_ITEM_PURCHASE (%d, uitem %d, money %d, ends in 1 day)'
       % (GP_RENTAL, PRODUCTS[GP_RENTAL]['ProductName'], len(r.data), uitem, UNLIMITED))
    assert_reason(purchase(s, GP_RENTAL), S, ERD_RENT_ALREADY_RENT)
    ok('the same rental again -> ERR_STATE|ERD_RENT_ALREADY_RENT')
    not_shop = next(p for p in sorted(PRODUCTS) if p not in set(SHOP_VIEW))
    assert_reason(purchase(s, not_shop), S, ERD_NOT_SALE_PRODUCT_ID)
    assert_reason(purchase(s, 7777777), S, ERD_NO_PRODUCT_ID)
    ok('product %d (not ShopView) -> ERD_NOT_SALE_PRODUCT_ID, 7777777 -> ERD_NO_PRODUCT_ID' % not_shop)
    items, _ = char_items(s)
    assert items[uitem]['item'] == PRODUCTS[GP_RENTAL]['ItemNo00'], items[uitem]
    ok('CL_CHAR_ITEM lists the rental (item %d)' % items[uitem]['item'])
    return uitem


def nx_purchase(s):
    S = 'CLR_CharItemPurchase'
    for product in (NX_DAY, NX_PERMANENT):
        r = purchase(s, product, balance=0)       # BUY_BALANCE_NX - 1 = BALANCE_NORMAL
        assert r.i32(S, 'm_nResult') == 1 and r.u32(S, 'm_dwUItemID') == 0, hex(r.u32(S, 'm_nReason'))
        c = expect(s, 'CLR_CHAR_CASH', 'CLR_CharCash')       # wallet = unlimited: the balance put back
        assert c.u32('CLR_CharCash', 'm_dwBalance') == UNLIMITED
    ok('NX purchases %d, %d -> CLR_CHAR_ITEM_PURCHASE (default struct) + CLR_CHAR_CASH %d' % (NX_DAY, NX_PERMANENT, UNLIMITED))

    total, rows = inbox(s)
    assert total == 2 and [x['product'] for x in rows] == [NX_PERMANENT, NX_DAY], rows
    assert all(x['gift'] == 0 and x['confirm'] == 1 for x in rows)
    ok('CL_CHAR_STORE -> 2 inbox products, newest first')

    U = 'CLR_CharStoreItemUse'
    got = {}
    for x in reversed(rows):
        t0 = ft_now()
        r = activate(s, x['seq'], x['product'])
        assert r.i32(U, 'm_nResult') == 1 and r.u32(U, 'm_dwItemNum') == 1, hex(r.u32(U, 'm_nReason'))
        uitem = r.u32(U, 'm_rUItemID[0]')
        end = ft(r, U, 'm_rEndTime[0]')
        if x['product'] == NX_PERMANENT:
            assert end == PERMANENT, end
        else:
            assert abs(end - (t0 + DAY)) < 60 * 10 ** 7
        got[x['product']] = uitem
    # the permanent item was activated after the day item: the same item no is accumulated
    assert got[NX_DAY] == got[NX_PERMANENT], got
    ok('CL_CHAR_STORE_ITEM_USE x2 -> CLR_CHAR_STORE_ITEM_USE (1 day, then permanent on the same uitem %d)' % got[NX_DAY])
    # cbp_product_permanent_check: the item is owned for good now
    assert_reason(purchase(s, NX_PERMANENT), S, ERD_PERMANENT_ITEM_EXIST)
    ok('the permanent product again -> ERD_PERMANENT_ITEM_EXIST')
    total, rows = inbox(s)
    assert total == 0 and rows == []
    r = activate(s, 12345, NX_DAY)
    assert r.i32(U, 'm_nResult') == 0
    ok('inbox empty after the activation; a used element -> result 0')
    return got[NX_PERMANENT]


def supply_case(s):
    S = 'CLR_CharItemPurchase'
    r = purchase(s, NX_CASE)
    assert r.i32(S, 'm_nResult') == 1
    expect(s, 'CLR_CHAR_CASH', 'CLR_CharCash')
    total, rows = inbox(s)
    case = [x for x in rows if x['product'] == NX_CASE]
    assert len(case) == PRODUCTS[NX_CASE]['Period00'] == 1, rows
    U = 'CLR_CharStoreItemUse'
    r = activate(s, case[0]['seq'], NX_CASE)
    assert r.i32(U, 'm_nResult') == 1 and r.u32(U, 'm_dwItemsFromGacha_size') == 1, hex(r.u32(U, 'm_nReason'))
    won_item = r.u32(U, 'm_ItemsFromGacha[0].m_dwItemNo')
    notice = recv_msg(s)
    assert notice.name == 'LC_ITEM_GIFT_NOTICE', notice.name
    total, rows = inbox(s)
    assert total == 1 and rows[0]['gift'] == 1 and rows[0]['confirm'] == 0, rows
    won = PRODUCTS[rows[0]['product']]
    assert won['ItemNo00'] == won_item, (won, won_item)
    ok('supply case %d (NX) opened from the inbox -> product %d "%s" into the inbox + LC_ITEM_GIFT_NOTICE'
       % (NX_CASE, won['ProductID'], won['ProductName']))
    r = activate(s, rows[0]['seq'], rows[0]['product'])
    assert r.i32(U, 'm_nResult') == 1, hex(r.u32(U, 'm_nReason'))
    ok('the won product activated (uitem %d)' % r.u32(U, 'm_rUItemID[0]'))


def equip_and_sell(s, weapon_uitem, sell_uitem):
    s.sendall(Builder('CL_CharItemEquip').u32('m_dwUItemID', weapon_uitem).u32('m_dwItemNo', 11)
              .u32('m_etType', 0).u32('m_page', 0).bytes())
    r = expect(s, 'CLR_CHAR_ITEM_EQUIP', 'CLR_CharItemEquip')
    assert r.i32('CLR_CharItemEquip', 'm_nResult') == 1, hex(r.u32('CLR_CharItemEquip', 'm_nReason'))
    s.sendall(Builder('CL_CharEquipInfo').bytes())
    r = expect(s, 'CLR_CHAR_EQUIP_INFO', 'CLR_CharEquipInfo')
    primary = struct.unpack_from('<i', r.data, off('CLR_CharEquipInfo', 'm_CharEquip'))[0]
    assert primary == 11, primary
    ok('CL_CHAR_ITEM_EQUIP uitem %d (item 11) as primary -> CLR_CHAR_EQUIP_INFO primary 11' % weapon_uitem)

    # the equipped weapon cannot be sold
    s.sendall(Builder('CL_CharItemExpire').u32('m_dwUItemID', weapon_uitem).u32('m_dwItemNo', 11).u32('m_dwTotalSellGP', 0).bytes())
    assert_reason(expect(s, 'CLR_CHAR_ITEM_EXPIRE', 'CLR_CharItemExpire'), 'CLR_CharItemExpire', ERR_ITEM_EXPIRE_FAIL)
    ok('selling the equipped weapon -> ERR_ITEM_EXPIRE_FAIL')

    items, _ = char_items(s)
    it = items[sell_uitem]
    days = min(180, (it['end'] - ft_now()) // DAY + 1)
    total = SELL_BACK.get(it['item'], 0) * days if it['item'] < 100000000 else 0
    s.sendall(Builder('CL_CharItemExpire').u32('m_dwUItemID', sell_uitem).u32('m_dwItemNo', it['item']).u32('m_dwTotalSellGP', total).bytes())
    r = expect(s, 'CLR_CHAR_ITEM_EXPIRE', 'CLR_CharItemExpire')
    if it['item'] >= 100000000:
        # a rental: ERD_RENT_SELLBACK_NOT_ALLOWED first, then the discard itself (HCL_CharItemExpire)
        assert r.i32('CLR_CharItemExpire', 'm_nResult') == 0
        r = expect(s, 'CLR_CHAR_ITEM_EXPIRE', 'CLR_CharItemExpire')
    assert r.i32('CLR_CharItemExpire', 'm_nResult') == 1 and r.u32('CLR_CharItemExpire', 'm_dwTotalSellGP') == total
    items, _ = char_items(s)
    assert sell_uitem not in items
    ok('CL_CHAR_ITEM_EXPIRE uitem %d (item %d, %d GP) -> CLR_CHAR_ITEM_EXPIRE, gone from CLR_CharItem' % (sell_uitem, it['item'], total))


def restart_check(bin_, ports, state, weapon_uitem):
    srv = Server(bin_, *ports, extra=['--state', state])
    try:
        s, _ = login(srv, expect_stored=True)
        items, _ = char_items(s)
        assert items[weapon_uitem]['item'] == 11 and items[weapon_uitem]['end'] == PERMANENT
        assert sorted(x['item'] for x in items.values() if x['default']) == sorted(DEFAULT_ITEMS)
        s.sendall(Builder('CL_CharEquipInfo').bytes())
        r = expect(s, 'CLR_CHAR_EQUIP_INFO', 'CLR_CharEquipInfo')
        assert struct.unpack_from('<i', r.data, off('CLR_CharEquipInfo', 'm_CharEquip'))[0] == 11
        assert cash(s) == (UNLIMITED, UNLIMITED)
        total, rows = inbox(s)
        ok('after the restart: %d items (the permanent weapon uitem %d still equipped), inbox %d, wallet unlimited'
           % (len(items), weapon_uitem, total))
        s.close()
    finally:
        srv.stop()


def many_items(s, n_extra):
    """buy n_extra 1-day GP rentals of different items: the inventory goes past 250"""
    have, _ = char_items(s)
    owned = {x['item'] % 100000000 for x in have.values()}
    bought = 0
    S = 'CLR_CharItemPurchase'
    for p in SHOP_VIEW:
        pr = PRODUCTS[p]
        if bought >= n_extra:
            break
        if pr['SaleType'] != 0 or pr['ItemNum'] != 1 or pr['ConsumeType00'] != 0 or p < 100000000:
            continue
        if pr['ItemNo00'] % 100000000 in owned or pr['ItemNo00'] % 100000000 in DEFAULT_ITEMS:
            continue
        if ITEMS[pr['ItemNo00']]['ClanUnlock']:      # clan items: no clan in single player
            continue
        r = purchase(s, p)
        assert r.i32(S, 'm_nResult') == 1, (p, hex(r.u32(S, 'm_nReason')))
        owned.add(pr['ItemNo00'] % 100000000)
        bought += 1
    assert bought == n_extra, bought
    return len(have) + bought


def unlimited_inventory(s, n_extra=300):
    want = many_items(s, n_extra)
    items, supplied = char_items(s)
    assert len(items) == want and want > 250 and supplied == want - 250, (len(items), want, supplied)
    ok('inventory = unlimited: %d items -> CLR_CHAR_ITEM 250 + %d in %d LC_INVEN_ITEM_SUPPLY'
       % (want, supplied, (supplied + 2) // 3))


def limited_inventory(bin_, ports, state_dir):
    state = os.path.join(state_dir, 'limited.json')
    srv = Server(bin_, *ports, extra=['--state', state, '--inventory', 'limited'])
    try:
        s, _ = login(srv)
        have, _ = char_items(s)
        n = 250 - len(have)
        many_items(s, n)
        items, supplied = char_items(s)
        assert len(items) == 250 and supplied == 0
        # one more distinct item: CheckItemCount
        owned = {x['item'] % 100000000 for x in items.values()}
        p = next(p for p in SHOP_VIEW if PRODUCTS[p]['SaleType'] == 0 and p >= 100000000 and PRODUCTS[p]['ConsumeType00'] == 0
                 and PRODUCTS[p]['ItemNo00'] % 100000000 not in owned and PRODUCTS[p]['ItemNo00'] % 100000000 not in DEFAULT_ITEMS
                 and not ITEMS[PRODUCTS[p]['ItemNo00']]['ClanUnlock'])
        assert_reason(purchase(s, p), 'CLR_CharItemPurchase', ERR_NOT_ENOUGH_INVENTORY)
        ok('inventory = limited: 250 items, the next purchase -> ERR_NOT_ENOUGH_INVENTORY (the BR rule)')
        s.close()
    finally:
        srv.stop()


def normal_wallet(bin_, ports, state_dir):
    state = os.path.join(state_dir, 'normal.json')
    srv = Server(bin_, *ports, extra=['--state', state, '--wallet', 'normal'])
    try:
        s, _ = login(srv)
        assert cash(s) == (0, 0)
        S = 'CLR_CharItemPurchase'
        r = purchase(s, GP_RENTAL)
        price = PRODUCTS[GP_RENTAL]['Price']
        assert r.i32(S, 'm_nResult') == 1 and r.u32(S, 'm_dwMoney') == 2000 - price, r.u32(S, 'm_dwMoney')
        assert_reason(purchase(s, NX_DAY), S, ERD_NOT_ENOUGH_CASH)
        bought = PRODUCTS[GP_RENTAL]['ItemNo00'] % 100000000
        pricey = next(p for p in SHOP_VIEW if PRODUCTS[p]['SaleType'] == 0 and PRODUCTS[p]['Price'] > 2000 - price
                      and p >= 100000000 and PRODUCTS[p]['ItemNo00'] % 100000000 not in DEFAULT_ITEMS + [bought]
                      and not ITEMS[PRODUCTS[p]['ItemNo00']]['ClanUnlock'])
        assert_reason(purchase(s, pricey), S, ERR_NOT_ENOUGH_MONEY)
        ok('wallet = normal: 2000 GP, %d GP purchase -> money %d; NX 0 -> ERD_NOT_ENOUGH_CASH; %d GP -> ERR_NOT_ENOUGH_MONEY'
           % (price, 2000 - price, PRODUCTS[pricey]['Price']))
        s.close()
    finally:
        srv.stop()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--binary', default=os.path.join(ROOT, 'cae-lobby'))
    # private random ports by default (auth 20000-29999, lobby 30000-39999)
    ap.add_argument('--auth-port', type=int, default=random.randint(20000, 29999))
    ap.add_argument('--lobby-port', type=int, default=random.randint(30000, 39999))
    a = ap.parse_args()
    ports = (a.auth_port, a.lobby_port)
    tmp = tempfile.mkdtemp(prefix='cae-shop-test-')
    state = os.path.join(tmp, 'state.json')
    passed = False
    srv = Server(a.binary, *ports, extra=['--state', state])
    try:
        print('[1] login with a new state')
        s, reply = login(srv)
        print('[2] shop lists')
        catalogue(s, reply)
        print('[3] wallet = unlimited')
        wallet_unlimited(s)
        print('[4] GP purchase')
        rental = gp_purchase(s)
        print('[5] NX purchase, inbox, activation')
        weapon = nx_purchase(s)
        print('[6] supply case')
        supply_case(s)
        print('[7] equip, sell back')
        equip_and_sell(s, weapon, rental)
        s.close()
        assert srv.alive(), 'server died'
        passed = True
    finally:
        out = srv.stop()
        if not passed:
            print('---- server output ----'); print(out[-4000:])
            print('(server log: %s)' % srv.log)
    print('[8] restart: the state file')
    restart_check(a.binary, ports, state, weapon)
    print('[9] inventory = unlimited')
    srv = Server(a.binary, *ports, extra=['--state', state])
    try:
        s, _ = login(srv, expect_stored=True)
        unlimited_inventory(s)
        s.close()
    finally:
        srv.stop()
    print('[10] inventory = limited')
    limited_inventory(a.binary, ports, tmp)
    print('[11] wallet = normal')
    normal_wallet(a.binary, ports, tmp)
    shutil.rmtree(tmp, ignore_errors=True)
    print('PASS')
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except AssertionError as e:
        import traceback
        traceback.print_exc()
        print('FAIL')
        sys.exit(1)
