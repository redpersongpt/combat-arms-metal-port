#!/usr/bin/env python3
"""shop_state_check.py STATE_JSON - checks cae-lobby's state file after shop_1_buy.txt (shop_run.sh).

Expected: one account "ShopTester" with the 6 default items, the rented FAMAS (GP rental, inventory
seq 7, equipped in the weapon slot of page 0) and the activated NX Howa Type 89; an empty inbox;
CBT_User.Money still 2000 (wallet = unlimited never takes GP off). Prints one line per check and
exits with the number of failures.
"""
import json
import sys

FAMAS_RENTAL_ITEM = 100000079   # CBT_ProductInfo 100000137 'FAMAS' (GP, 1 day) -> ItemNo00
HOWA_ITEM = 466                 # CBT_ProductInfo 'Howa Type 89' (NX) -> ItemNo00


def main() -> int:
    with open(sys.argv[1], encoding="utf-8") as f:
        state = json.load(f)
    fails = 0

    def check(ok: bool, what: str) -> None:
        nonlocal fails
        print(("PASS " if ok else "FAIL ") + what)
        fails += 0 if ok else 1

    check(state.get("format") == "cae-lobby state v1", "state format 'cae-lobby state v1'")
    accounts = state.get("accounts", [])
    check(len(accounts) == 1, f"one account ({len(accounts)})")
    if not accounts:
        return fails + 1
    acct = accounts[0]
    user = acct["CBT_User"]
    check(user["NickName"] == "ShopTester", f"nickname {user['NickName']!r}")
    check(user["Money"] == 2000, f"CBT_User.Money unchanged by purchases ({user['Money']})")

    inv = acct["CBT_UserInventory"]
    items = {row["ItemNo"]: row for row in inv}
    check(len(inv) == 8, f"8 inventory items ({len(inv)}: {sorted(items)})")
    famas = items.get(FAMAS_RENTAL_ITEM)
    check(famas is not None and famas["InventorySeqNo"] == 7 and famas["EndDate"] < "2500",
          f"rented FAMAS {FAMAS_RENTAL_ITEM} (seq 7, rental end date): {famas and famas['EndDate']}")
    howa = items.get(HOWA_ITEM)
    check(howa is not None and howa["ProductID"] != 0, f"activated Howa Type 89 {HOWA_ITEM}: {howa and howa['EndDate']}")
    check(acct["CBT_UserStore"] == [], f"inbox empty after the activation ({len(acct['CBT_UserStore'])})")
    equip = acct["CBT_UserEquipItems"]
    check(equip["AssultItemNo"] == FAMAS_RENTAL_ITEM, f"weapon slot holds the FAMAS ({equip['AssultItemNo']})")
    return fails


if __name__ == "__main__":
    sys.exit(main())
