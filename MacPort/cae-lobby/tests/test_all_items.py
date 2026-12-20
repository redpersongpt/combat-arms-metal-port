#!/usr/bin/env python3
"""Exercise original verified crates, all generated shop products, equipment, function items,
and persistence over the real lobby protocol. Unsupported crates stay unavailable. Original
non-activatable coupon/billing prizes are preserved in the inbox and checked for refusal.
"""
import argparse, os, random, shutil, struct, sys, tempfile, time

from wire import TIMEOUT, Builder, Server, expect, field, off, recv_msg
import test_shop as T

S = 'CLR_CharItemPurchase'
U = 'CLR_CharStoreItemUse'
I = 'CLR_CharInventoryItemUse'
ERR_STORE_ITEM_DB_USE_FAIL = 0x43
ERR_NOT_BUY_UNLOCK_ITEM = 0x39
PERMANENT = T.PERMANENT
EXTRA = T.EXTRA_PRODUCTS
ITEMS = T.ITEMS
PRODUCTS = T.PRODUCTS
GACHA = (2, 6, 8)

SUPER_MAGNUM, BLACK_MAGNUM, TRACKER_KNIFE, TIGER_STRIDER, RECON_VEST = 50000117, 50000148, 50000354, 50000379, 50003030
NAME_COLOR_PERM, NAME_COLOR_90 = 1474, 1473          # Player Name Color Change (BR shop, NX)
NAME_CHANGE = 61009004                                 # Player Name Change (all-items, NX)
MYST_WEAPON_3 = 19701                                  # MYST-Weapon 3.0: a case without contents
NAME_BG = 11100                                        # Name Background Change (BR shop, NX, permanent)
RANK_CAMO, NATION_CAMO = 10957, 10962                  # Rank / Nation Camouflage, 30 days (BR shop, NX)


def ok(msg):
    print('  ok  ' + msg)


def buy(s, pid):
    r = T.purchase(s, pid, balance=0)
    if r.i32(S, 'm_nResult') == 1 and r.u32(S, 'm_dwUItemID') == 0:
        expect(s, 'CLR_CHAR_CASH', 'CLR_CharCash')         # an NX purchase: the balance follows
    return r


def drain_notice(s, consume_type=None):
    """the LC_ITEM_GIFT_NOTICE that follows the activation of a case that fills the inbox
    (consume type 6 / 8: SendResponse_GiftEvent); waited for, since on a loaded machine it can
    come later than a short drain timeout"""
    if consume_type in (6, 8):
        m = recv_msg(s)
        assert m.name == 'LC_ITEM_GIFT_NOTICE', m.name
        return
    s.settimeout(0.05)
    try:
        while True:
            m = recv_msg(s)
            assert m.name == 'LC_ITEM_GIFT_NOTICE', m.name
    except (TimeoutError, OSError):
        pass
    finally:
        s.settimeout(TIMEOUT)


def open_all_inbox(s, what):
    """activate every inbox element (cases put their prize into the inbox: repeat until empty)"""
    done = 0
    deferred = set()
    for _ in range(100):
        total, rows = T.inbox(s)
        rows = [x for x in rows if x['seq'] not in deferred]
        if not rows:
            return done
        for x in rows:
            pr = PRODUCTS.get(x['product'], EXTRA.get(x['product'], {}))
            base = ITEMS.get(pr.get('ItemNo00'), {})
            if pr.get('ConsumeType00') in GACHA and base.get('Functioninfo', -1) != -1:
                # Real HiSec workflow: buy the matching key, move it from inbox, activate it.
                keyno = next(i for i, r in ITEMS.items() if i < 100000000 and r['ItemType'] == 21
                             and r['Detailtype'] == 19 and r['Functioninfo'] == base['Functioninfo'])
                kp = next(p for p, r in EXTRA.items() if r['ItemNo00'] == keyno)
                assert buy(s, kp).i32(S, 'm_nResult') == 1
                _, boxes = T.inbox(s)
                kb = next(b for b in boxes if b['product'] == kp)
                kr = T.activate(s, kb['seq'], kp)
                assert kr.i32(U, 'm_nResult') == 1
                ku = kr.u32(U, 'm_rUItemID[0]')
                assert item_use(s, ku).i32(I, 'm_nResult') == 1
            r = T.activate(s, x['seq'], x['product'])
            name = pr.get('ProductName')
            if pr.get('ConsumeType00') in (9, 10):
                # Original non-activatable billing/coupon rewards stay in the inbox.
                assert r.i32(U, 'm_nResult') == 0
                deferred.add(x['seq'])
                continue
            assert r.i32(U, 'm_nResult') == 1, '%s: inbox %d product %d %s -> reason %#x' % (
                what, x['seq'], x['product'], name, r.u32(U, 'm_nReason'))
            drain_notice(s, pr.get('ConsumeType00'))
            done += 1
    raise AssertionError('inbox never empties')


def item_use(s, uitem, color=0, name='', face=0, change_item=0, used=0):
    b = Builder('CL_CharInventoryItemUse').u32('m_dwUItemID', uitem).u32('m_dwColorID', color).u32('m_dwFace', face) \
        .u32('m_dwUsedUItemID', used).u32('m_dwChangeItemNo', change_item)
    if name:
        b.wstr('m_szChangeName', name)
    s.sendall(b.bytes())
    return expect(s, 'CLR_CHAR_INVENTORY_ITEM_USE', I)


def char_info(s):
    s.sendall(Builder('CL_CharInfo').bytes())
    return expect(s, 'CLR_CHAR_INFO', 'CLR_CharInfo')


def item_of(s, item_no):
    items, _ = T.char_items(s)
    return [(u, x) for u, x in items.items() if x['item'] == item_no]


# ---- scenarios ---------------------------------------------------------------------------------

def br_shop_cases(s):
    cases = [p for p in T.SHOP_VIEW if PRODUCTS[p]['ConsumeType00'] in GACHA and PRODUCTS[p]['ItemNum'] == 1]
    opened = 0
    for p in cases:
        pr = PRODUCTS[p]
        r = buy(s, p)
        assert r.i32(S, 'm_nResult') == 1, 'case %d %s: purchase reason %#x' % (p, pr['ProductName'], r.u32(S, 'm_nReason'))
        if pr['SaleType'] in (0, 3):
            won = r.i32(S, 'm_nItemNo')                 # a GP case opens at the purchase (ResponseGachaPop_BuyProduct)
            assert won > 0 and won in ITEMS, (p, won)
        opened += 1
    n = open_all_inbox(s, 'BR shop case')
    ok('%d supply-case products of the BR shop bought and opened (inbox activations: %d), no ERR_STORE_ITEM_DB_USE_FAIL'
       % (opened, n))

    recovered_cases(s)

    # A case without contents (no table in either BR backup, never opened in the activation log)
    # stays out of the shop: MYST-Weapon 3.0.
    T.assert_reason(buy(s, MYST_WEAPON_3), S, T.ERD_NOT_SALE_PRODUCT_ID)
    ok('MYST-Weapon 3.0: unavailable (no table in either BR backup, no opening in the activation log)')


def case_kinds():
    """every sold case's consume type fits its table: 2 = prize items, 6 = prize products"""
    product_cases = {r['GachaponItemNo'] for r in T.table('CBT_ItemInfo_GachaponInfo_Product')}
    product_cases |= {g for g, rows in T.EXTRA_GACHA.items() if 'ProductID' in rows[0]}
    sold = [(p, PRODUCTS[p]) for p in T.SHOP_VIEW] + [(p, r) for p, r in EXTRA.items() if r['ShopView'] == 1]
    n = 0
    for p, r in sold:
        if r['ConsumeType00'] in (2, 6):
            assert (r['ConsumeType00'] == 6) == (r['ItemNo00'] in product_cases), (p, r['ProductName'], r['ConsumeType00'])
            n += 1
    ok('%d sold cases: consume type 2 only with an item table, 6 only with a product table' % n)


def recovered_cases(s):
    """the cases of data/extra: the prize comes from their table (recover_gacha.py)"""
    def prizes(case):
        rows = T.EXTRA_GACHA[case]
        return {r.get('ItemNo', r.get('ProductID')) for r in rows}, rows[0]['table']

    # MYST-Hisec Case (GP): sold for GP, opens at the purchase; its table is the March 2024 backup's
    want, src = prizes(8944)
    assert src == 'CAE_GachaponInfo_Item'
    r = buy(s, 18810)
    assert r.i32(S, 'm_nResult') == 1, hex(r.u32(S, 'm_nReason'))
    won = r.i32(S, 'm_nItemNo')
    assert won in want, (won, sorted(want)[:10])
    ok('MYST-Hisec Case (GP, product 18810): opened at the purchase -> item %d from the recovered table (%d prizes)'
       % (won, len(want)))

    # MYST-Eternal Gear (NX, consume type 6): the inbox holds the case; activating it puts the prize
    # product into the inbox (odds from the activation log); the case is used up
    for case, pid in ((8909, 18477), (8908, 18476), (8961, 18815)):
        want, src = prizes(case)
        assert src == 'CAE_GachaponInfo_Product_FromLog'
        r = buy(s, pid)
        assert r.i32(S, 'm_nResult') == 1, hex(r.u32(S, 'm_nReason'))
        _, boxes = T.inbox(s)
        box = next(x for x in boxes if x['product'] == pid)
        a = T.activate(s, box['seq'], pid)
        assert a.i32(U, 'm_nResult') == 1, (pid, hex(a.u32(U, 'm_nReason')))
        drain_notice(s, PRODUCTS[pid]['ConsumeType00'])
        _, after = T.inbox(s)
        assert box['seq'] not in [x['seq'] for x in after], 'the case is still in the inbox'
        new = [x for x in after if x['seq'] > box['seq']]
        assert len(new) == 1 and new[0]['product'] in want, (new, sorted(want)[:10])
        ok('%s (product %d): activated -> prize product %d %s in the inbox (estimated table, %d prizes), case used up'
           % (PRODUCTS[pid]['ProductName'], pid, new[0]['product'], PRODUCTS[new[0]['product']]['ProductName'], len(want)))

    # MYST-Bronze Item (all-items NX product of a gachapon-item case): the prize goes to the inventory
    pid = next(p for p, r in EXTRA.items() if r['ItemNo00'] == 8757)
    want, _ = prizes(8757)
    r = buy(s, pid)
    assert r.i32(S, 'm_nResult') == 1
    _, boxes = T.inbox(s)
    box = next(x for x in boxes if x['product'] == pid)
    a = T.activate(s, box['seq'], pid)
    assert a.i32(U, 'm_nResult') == 1, hex(a.u32(U, 'm_nReason'))
    won = a.u32(U, 'm_ItemsFromGacha[0].m_dwItemNo')
    uitem = a.u32(U, 'm_rUItemID[0]')
    assert won in want, won
    items, _ = T.char_items(s)
    assert items[uitem]['item'] == won
    ok('MYST-Bronze Item (product %d): activated -> item %d in the inventory (uitem %d)' % (pid, won, uitem))


def all_items_shop(s):
    s.sendall(Builder('CL_ShopView').u32('m_dwCurrentShopViewNo', 0).bytes())
    m, n = T.counted(s, 'CLR_SHOPVIEW', 'CLR_ShopView', 'm_rdwShopViewProductID')
    shop = set(T.ids(m, 'CLR_ShopView', 'm_rdwShopViewProductID', n))
    for p in (SUPER_MAGNUM, BLACK_MAGNUM, TRACKER_KNIFE, TIGER_STRIDER, RECON_VEST):
        assert p in shop and p in EXTRA, p
    s.sendall(Builder('CL_ProductPrice').bytes())
    m, n = T.counted(s, 'CLR_PRODUCT_PRICE', 'CLR_ProductPrice', 'm_rProductPrice')
    o, esz, _, _ = field('CLR_ProductPrice', 'm_rProductPrice')
    prices = {}
    for k in range(n):
        pid, price, base = struct.unpack_from('<III', m.data, o + k * esz)
        prices[pid] = (price, base)
    assert prices[SUPER_MAGNUM] == (EXTRA[SUPER_MAGNUM]['Price'],) * 2
    ok('CL_SHOPVIEW lists %s; CLR_PRODUCT_PRICE: Super-Magnum %d GP'
       % (', '.join(EXTRA[p]['ProductName'] for p in (SUPER_MAGNUM, BLACK_MAGNUM, TRACKER_KNIFE, TIGER_STRIDER, RECON_VEST)),
          prices[SUPER_MAGNUM][0]))

    got = {}
    for p in (SUPER_MAGNUM, TRACKER_KNIFE, RECON_VEST):
        r = buy(s, p)
        assert r.i32(S, 'm_nResult') == 1, (p, hex(r.u32(S, 'm_nReason')))
        assert T.ft(r, S, 'm_ftEndTime') == PERMANENT and r.u32(S, 'm_dwItemPeriod') == 999
        got[p] = r.u32(S, 'm_dwUItemID')
    T.assert_reason(buy(s, SUPER_MAGNUM), S, T.ERD_PERMANENT_ITEM_EXIST)
    items, _ = T.char_items(s)
    for p, u in got.items():
        assert items[u]['item'] == EXTRA[p]['ItemNo00'] and items[u]['end'] == PERMANENT
    s.sendall(Builder('CL_CharItemEquip').u32('m_dwUItemID', got[SUPER_MAGNUM]).u32('m_dwItemNo', 117)
              .u32('m_etType', 0).u32('m_page', 0).bytes())
    r = expect(s, 'CLR_CHAR_ITEM_EQUIP', 'CLR_CharItemEquip')
    assert r.i32('CLR_CharItemEquip', 'm_nResult') == 1, hex(r.u32('CLR_CharItemEquip', 'm_nReason'))
    s.sendall(Builder('CL_CharEquipInfo').bytes())
    r = expect(s, 'CLR_CHAR_EQUIP_INFO', 'CLR_CharEquipInfo')
    assert struct.unpack_from('<i', r.data, off('CLR_CharEquipInfo', 'm_CharEquip'))[0] == 117
    ok('Super-Magnum, Tracker Knife, Recon Vest bought for GP -> permanent items (uitems %s); the Super-Magnum '
       'again -> ERD_PERMANENT_ITEM_EXIST; equipped as primary' % sorted(got.values()))



def special_characters(s):
    # Original NX specialist, ordinary character, and a previously untranslated
    # character must all use the real figure slot, never a cosmetic substitute.
    for pid, item_no in ((3520, 10048), (50010023, 10023), (50010236, 10236)):
        product = PRODUCTS.get(pid, EXTRA.get(pid))
        assert product and product['ItemNo00'] == item_no
        if pid == 3520:
            assert product['SaleType'] == 1
        result = buy(s, pid)
        assert result.i32(S, 'm_nResult') == 1
        uid = result.u32(S, 'm_dwUItemID')
        if not uid:
            _, boxes = T.inbox(s)
            box = next(x for x in boxes if x['product'] == pid)
            activation = T.activate(s, box['seq'], pid)
            assert activation.i32(U, 'm_nResult') == 1
            uid = activation.u32(U, 'm_rUItemID[0]')
        s.sendall(Builder('CL_CharItemEquip').u32('m_dwUItemID', uid).u32('m_dwItemNo', item_no)
                  .u32('m_etType', 14).u32('m_page', 0).bytes())
        equipped = expect(s, 'CLR_CHAR_ITEM_EQUIP', 'CLR_CharItemEquip')
        assert equipped.i32('CLR_CharItemEquip', 'm_nResult') == 1, (pid, equipped.u32('CLR_CharItemEquip', 'm_nReason'))
        s.sendall(Builder('CL_CharEquipInfo').bytes())
        info = expect(s, 'CLR_CHAR_EQUIP_INFO', 'CLR_CharEquipInfo')
        assert struct.unpack_from('<i', info.data, off('CLR_CharEquipInfo', 'm_CharEquip') + 14 * 4)[0] == item_no
    ok('Codename Viper bought with NX; Classic Viper and Recruit Viper bought; all activated and equipped in the character slot')


def every_product(s):
    exp = 0
    gp = nx = locked = 0
    for p in sorted(EXTRA):
        pr = EXTRA[p]
        if pr['ShopView'] != 1:
            continue
        r = buy(s, p)
        item = ITEMS[pr['ItemNo00']]
        if r.i32(S, 'm_nResult') != 1:
            reason = r.u32(S, 'm_nReason') & 0xFFFF
            if pr['SaleType'] == 0 and item['GPUnlock'] > exp and reason == ERR_NOT_BUY_UNLOCK_ITEM:
                locked += 1                      # the BR rule: a GP item unlocks with the rank (GPUnlock)
                continue
            if reason == T.ERD_PERMANENT_ITEM_EXIST:
                continue                         # already won from a case
            raise AssertionError('product %d %s: reason %#x' % (p, pr['ProductName'], r.u32(S, 'm_nReason')))
        if pr['SaleType'] == 0:
            gp += 1
        else:
            nx += 1
    n = open_all_inbox(s, 'all-items product')
    ok('every all-items shop product bought: %d GP into the inventory, %d NX into the inbox, %d rank-locked GP items '
       '(GPUnlock, ERR_NOT_BUY_UNLOCK_ITEM like the BR server); %d inbox elements activated / opened'
       % (gp, nx, locked, n))


def function_items(s):
    # Player Name Color Change, permanent, colour 5
    r = buy(s, NAME_COLOR_PERM)
    assert r.i32(S, 'm_nResult') == 1
    open_all_inbox(s, 'name colour')
    (u1, _), = item_of(s, 9008)
    r = item_use(s, u1, color=5)
    assert r.i32(I, 'm_nResult') == 1 and r.u32(I, 'm_dwUItemID') == u1 and r.u32(I, 'm_dwExpireUItemID') == 0, hex(r.u32(I, 'm_nReason'))
    assert T.ft(r, I, 'm_ftEndTime') == PERMANENT
    c = char_info(s)
    assert c.u32('CLR_CharInfo', 'm_CharInfo.m_dwNickNameColorID') == 5
    r = item_use(s, u1, color=5)
    assert r.i32(I, 'm_nResult') == 0 and r.u32(I, 'm_nReason') & 0xFFFF == 0x75     # ERR_NICKNAME_COLOR_ALREADY_USED
    ok('Player Name Color Change used with colour 5 -> CLR_CHAR_INVENTORY_ITEM_USE (permanent), CL_CHAR_INFO colour 5; '
       'the same item again -> ERR_NICKNAME_COLOR_ALREADY_USED')
    # a 90-day one with another colour: the new item takes over, the old one is used up
    r = buy(s, NAME_COLOR_90)
    assert r.i32(S, 'm_nResult') == 1
    open_all_inbox(s, 'name colour 90')
    new = [u for u, x in item_of(s, 9008) if u != u1][0]
    r = item_use(s, new, color=7, used=u1)
    assert r.i32(I, 'm_nResult') == 1 and r.u32(I, 'm_dwUItemID') == new and r.u32(I, 'm_dwExpireUItemID') == u1
    assert char_info(s).u32('CLR_CharInfo', 'm_CharInfo.m_dwNickNameColorID') == 7
    assert [u for u, _ in item_of(s, 9008)] == [new]
    ok('a second colour item (colour 7) -> uitem %d active, uitem %d used up, CL_CHAR_INFO colour 7' % (new, u1))

    # Name Background Change (BR NX product 11100, item 9080, ITEM_SUBTYPE_NickName_Background):
    # cbp_user_nickname_background; CL_CHAR_INFO carries the outline / background
    r = buy(s, NAME_BG)
    assert r.i32(S, 'm_nResult') == 1
    open_all_inbox(s, 'name background')
    (b1, _), = item_of(s, 9080)
    s.sendall(Builder('CL_CharInventoryItemUse').u32('m_dwUItemID', b1).u32('m_dwEmblem', 3).u32('m_dwBackground', 2).bytes())
    r = expect(s, 'CLR_CHAR_INVENTORY_ITEM_USE', I)
    assert r.i32(I, 'm_nResult') == 1 and r.u32(I, 'm_dwUItemID') == b1 and r.u32(I, 'm_dwExpireUItemID') == 0, hex(r.u32(I, 'm_nReason'))
    assert T.ft(r, I, 'm_ftEndTime') == PERMANENT
    c = char_info(s)
    assert (c.u32('CLR_CharInfo', 'm_CharInfo.m_dwNickNameEmblem'), c.u32('CLR_CharInfo', 'm_CharInfo.m_dwNickNameBackground')) == (3, 2)
    s.sendall(Builder('CL_CharInventoryItemUse').u32('m_dwUItemID', b1).u32('m_dwEmblem', 1).u32('m_dwBackground', 1).bytes())
    r = expect(s, 'CLR_CHAR_INVENTORY_ITEM_USE', I)
    assert r.i32(I, 'm_nResult') == 0 and r.u32(I, 'm_nReason') & 0xFFFF == 0x79     # ERR_NICKNAME_BACKGROUND_ALREADY_USED
    ok('Name Background Change used with outline 3, background 2 -> permanent, CL_CHAR_INFO 3 / 2; '
       'the same item again -> ERR_NICKNAME_BACKGROUND_ALREADY_USED')

    # Rank / Nation Camouflage (COVER_MARK, BR NX products 10957 / 10962, 30 days):
    # cbp_set_fake_rank_mark -> CLR_SET_FAKE_RANK_MARK; CL_CHAR_INFO carries the emblem
    for pid, item_no, reply, sname, field_name, emblem in (
            (RANK_CAMO, 9078, 'CLR_SET_FAKE_RANK_MARK', 'CLR_SetFakeRankMark', 'm_CharInfo.m_dwRankEmblem', 7),
            (NATION_CAMO, 9079, 'CLR_SET_FAKE_NATION_MARK', 'CLR_SetFakeNationMark', 'm_CharInfo.m_dwNationEmblem', 3)):
        assert buy(s, pid).i32(S, 'm_nResult') == 1
        open_all_inbox(s, 'camouflage')
        (u, _), = item_of(s, item_no)
        s.sendall(Builder('CL_CharInventoryItemUse').u32('m_dwUItemID', u).u32('m_dwEmblem', emblem).bytes())
        r = expect(s, reply, sname)
        assert r.i32(sname, 'm_nResult') == 1 and r.u32(sname, 'm_dwEmblem') == emblem, hex(r.u32(sname, 'm_nReason'))
        assert r.u32(sname, 'm_dwUItemID') == u and r.u32(sname, 'm_dwExpireUItemID') == 0
        days = (T.ft(r, sname, 'm_ftEnddate') - T.ft_now()) / T.DAY
        assert 29.9 < days < 30.1, days
        assert char_info(s).u32('CLR_CharInfo', field_name) == emblem
        # emblem 0 and one above CBT_FakeMarkInfo are refused (H_SetFakeRankMark: ERR_DB_FAIL)
        assert buy(s, pid).i32(S, 'm_nResult') == 1
        open_all_inbox(s, 'camouflage 2')
        u2 = [x for x, _ in item_of(s, item_no) if x != u][0]
        s.sendall(Builder('CL_CharInventoryItemUse').u32('m_dwUItemID', u2).u32('m_dwEmblem', 0).bytes())
        T.assert_reason(expect(s, reply, sname), sname, 0x56)
        # the same emblem again: the active item is extended by 30 days, the new one is used up
        s.sendall(Builder('CL_CharInventoryItemUse').u32('m_dwUItemID', u2).u32('m_dwEmblem', emblem).bytes())
        r = expect(s, reply, sname)
        assert r.i32(sname, 'm_nResult') == 1 and r.u32(sname, 'm_dwUItemID') == u and r.u32(sname, 'm_dwExpireUItemID') == u2
        days = (T.ft(r, sname, 'm_ftEnddate') - T.ft_now()) / T.DAY
        assert 59.9 < days < 60.1, days
        assert [x for x, _ in item_of(s, item_no)] == [u]
        ok('%s: emblem %d for 30 days (%s), CL_CHAR_INFO %s %d; emblem 0 refused; the same emblem again '
           '-> 60 days, the second item used up' % (PRODUCTS[pid]['ProductName'], emblem, reply, field_name, emblem))

    # Player Name Change (all-items product): the nickname changes
    name_product = NAME_CHANGE if NAME_CHANGE in EXTRA else next(p for p in T.SHOP_VIEW if PRODUCTS[p]['ItemNo00'] == 9004)
    r = buy(s, name_product)
    assert r.i32(S, 'm_nResult') == 1
    open_all_inbox(s, 'name change')
    (u, _), = item_of(s, 9004)
    T.assert_reason(item_use(s, u, name='ab'), I, 0x52)                     # ERR_NAME_INVALID_LENGTH
    r = item_use(s, u, name='Renamed01')
    assert r.i32(I, 'm_nResult') == 1 and r.u32(I, 'm_dwUItemID') == u
    assert char_info(s).wstr('CLR_CharInfo', 'm_CharInfo.m_szCharName') == 'Renamed01'
    assert item_of(s, 9004) == []
    ok('Player Name Change: "ab" -> ERR_NAME_INVALID_LENGTH, "Renamed01" -> CL_CHAR_INFO name Renamed01, item used up')

    # a frequency item (Bonus GP Pass (25%), 10 uses) and a period function item
    freq = next(p for p, r in sorted(EXTRA.items()) if r['ConsumeType00'] == 3 and ITEMS[r['ItemNo00']]['Detailtype'] == 14
                and r['ShopView'] == 1)
    r = buy(s, freq)
    assert r.i32(S, 'm_nResult') == 1
    open_all_inbox(s, 'frequency item')
    (u, x), = item_of(s, EXTRA[freq]['ItemNo00'])
    r = item_use(s, u)
    assert r.i32(I, 'm_nResult') == 1 and r.u32(I, 'm_dwRemainCount') == 10, (hex(r.u32(I, 'm_nReason')), r.u32(I, 'm_dwRemainCount'))
    ok('%s (%d): frequency item used -> remain count 10' % (EXTRA[freq]['ProductName'], freq))
    per = next(p for p, r in sorted(EXTRA.items()) if ITEMS[r['ItemNo00']]['Detailtype'] in (18, 24, 27, 37) and r['ShopView'] == 1
               and r['ConsumeType00'] in (0, 1))
    r = buy(s, per)
    assert r.i32(S, 'm_nResult') == 1
    open_all_inbox(s, 'period function item')
    (u, x), = item_of(s, EXTRA[per]['ItemNo00'])
    r = item_use(s, u)
    assert r.i32(I, 'm_nResult') == 1 and T.ft(r, I, 'm_ftEndTime') == PERMANENT, hex(r.u32(I, 'm_nReason'))
    ok('%s (%d): activated -> permanent' % (EXTRA[per]['ProductName'], per))


def option_off(bin_, ports, tmp):
    srv = Server(bin_, *ports, extra=['--state', os.path.join(tmp, 'off.json'), '--all-items-in-shop', 'off'])
    try:
        s, reply = T.login(srv)
        assert reply.u32('CLR_CharLogin', 'm_dwCurrentShopViewNo') == (T.VERSIONS['CBT_ProductInfo_ShopView'] + 2000)
        s.sendall(Builder('CL_ShopView').u32('m_dwCurrentShopViewNo', 0).bytes())
        m, n = T.counted(s, 'CLR_SHOPVIEW', 'CLR_ShopView', 'm_rdwShopViewProductID')
        assert T.ids(m, 'CLR_ShopView', 'm_rdwShopViewProductID', n) == T.SHOP_VIEW
        T.assert_reason(buy(s, SUPER_MAGNUM), S, T.ERD_NOT_SALE_PRODUCT_ID)
        T.assert_reason(buy(s, MYST_WEAPON_3), S, T.ERD_NOT_SALE_PRODUCT_ID)
        ok('option off: BR catalogue only; no synthetic products, no cases without contents')
        s.close()
    finally:
        srv.stop()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--binary', default=os.path.join(T.ROOT, 'cae-lobby'))
    ap.add_argument('--auth-port', type=int, default=random.randint(20000, 29999))
    ap.add_argument('--lobby-port', type=int, default=random.randint(30000, 39999))
    a = ap.parse_args()
    if not EXTRA:
        print('SKIP: no data/extra (MacPort/tools/all_items/gen_all_items.py)')
        return 0
    ports = (a.auth_port, a.lobby_port)
    tmp = tempfile.mkdtemp(prefix='cae-allitems-test-')
    passed = False
    srv = Server(a.binary, *ports, extra=['--state', os.path.join(tmp, 'state.json')])
    try:
        s, _ = T.login(srv, name='AllItems')
        print('[1] the supply cases of the BR shop')
        case_kinds()
        br_shop_cases(s)
        print('[2] all_items_in_shop = on')
        all_items_shop(s)
        special_characters(s)
        print('[4] function items')
        function_items(s)
        print('[3] every all-items product')
        t0 = time.time()
        every_product(s)
        print('      (%.1f s)' % (time.time() - t0))
        s.close()
        assert srv.alive(), 'server died'
        log = srv.log_text()
        assert 'refused' not in log or all('refused' not in l or 'rank too low' in l or 'permanent item owned' in l
                                           or 'GM name' in l or 'name length' in l or 'colour item already used' in l
                                           or 'name background item already used' in l or 'no emblem' in l
                                           or 'already rented' in l or 'clan master item' in l or 'not in the shop' in l or 'not activatable' in l for l in log.splitlines()), \
            [l for l in log.splitlines() if 'refused' in l][:5]
        passed = True
    finally:
        out = srv.stop()
        if not passed:
            print('---- server output ----'); print(out[-4000:])
            print('(server log: %s)' % srv.log)
    print('[5] all_items_in_shop = off')
    option_off(a.binary, ports, tmp)
    shutil.rmtree(tmp, ignore_errors=True)
    print('PASS')
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except AssertionError:
        import traceback
        traceback.print_exc()
        print('FAIL')
        sys.exit(1)
