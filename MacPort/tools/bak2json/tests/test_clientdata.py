"""Unit tests of the client catalog parsers (synthetic ButeMgr text)."""

import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))

import clientdata  # noqa: E402

SHOP = '''﻿[Product0]
ProductID = 0
SaleType = 0
Shopview = 1
Price = 3000
ProductName = "Supply // Case"   // a comment
ItemNo0 = 8011
Consumetype0 = "2"
Period0 = "1"
Itemnum = 1
// a comment line
[Product1]
ProductID = 100000000
ProductName = "M1911 MEU"
'''

ITEMS = '''[WeaponItem0]
ItemID=0
ItemType=7
[WeaponItem1]
ItemID=1500
ItemType=0
[WeaponItem3]
ItemID=3
ItemType=0
[HeadItem0]
ItemID=0
ItemType=11
[Supply0]
ItemID=11
ItemType=20
[Supply1]
ItemID=1001
ItemType=20
[Supply2]
ItemID=11
ItemType=20
'''


class ButeTest(unittest.TestCase):
    def test_parse(self):
        secs = clientdata.parse_bute(SHOP)
        self.assertEqual([s for s, kv in secs], ['Product0', 'Product1'])
        kv = secs[0][1]
        self.assertEqual(kv['ProductName'], 'Supply // Case')
        self.assertEqual(kv['Consumetype0'], '2')
        p = clientdata.products(SHOP)
        self.assertEqual(sorted(p), [0, 100000000])
        self.assertEqual(p[0]['itemno0'], '8011')

    def test_items_like_citeminfomgr(self):
        its, dups = clientdata.items(ITEMS)
        # WeaponItem2 is missing: the client stops at the first gap, so WeaponItem3 is not loaded
        self.assertEqual(list(its), [0, 17500, 4000, 8011, 20001])
        self.assertEqual(dups, [('Supply2', 8011)])
        self.assertEqual(its[4000], ('HeadItem0', 11))

    def test_convert_item_no(self):
        c = clientdata.convert_item_no
        self.assertEqual(c(5, 4), 5)              # pistol
        self.assertEqual(c(1200, 0), 17200)       # weapons 1000..16999 shift by 16000
        self.assertEqual(c(17001, 0), 17001)
        self.assertEqual(c(3, 14), 2003)          # clothe
        self.assertEqual(c(3, 15), 3003)          # class kit
        self.assertEqual(c(3, 17), 1003)          # silencer
        self.assertEqual(c(999, 20), 8999)        # gachapon
        self.assertEqual(c(1000, 20), 20000)
        self.assertEqual(c(1, 21), 9001)          # function
        self.assertEqual(c(1, 34), 15501)         # event item
        self.assertEqual(c(1, 99), -1)
        self.assertEqual(c(-1, 0), -1)

    def test_levels(self):
        text = '[LevelTextures]\nSmallIcon0 = "x"\n[LevelExp]\nExperience0 = "550"\nExperience1 = "1200"\n' \
               'Bonus0 = "0"\n[ClanLevel]\nExperience1 = "735"\n'
        self.assertEqual(clientdata.level_experience(text), [550, 1200])


if __name__ == '__main__':
    unittest.main()
