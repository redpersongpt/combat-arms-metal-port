"""Client catalog files from the BR client's Game/ATTRIBUTES.rez (the consistency oracle of
bak2json --check): SHOP_ITEM_LIST.TXT, SHOP_ITEM_LIST_RENTAL.TXT, ITEMS.TXT, LEVELS.TXT.

The .rez archive is read with MacPort/tools/rez.py; the ButeMgr TwoFish layer of the .txt files
is removed with MacPort/tools/cafish (built from its C source into a temporary directory when
the binary is not there).
"""

import collections
import hashlib
import os
import re
import subprocess
import sys
import tempfile

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CAFISH_SRC = os.path.join(TOOLS, 'cafish')
WANTED = ('SHOP_ITEM_LIST.TXT', 'SHOP_ITEM_LIST_RENTAL.TXT', 'ITEMS.TXT', 'LEVELS.TXT')


def _cafish_binary():
    built = os.path.join(CAFISH_SRC, 'cafish')
    if os.path.isfile(built) and os.access(built, os.X_OK):
        return built
    srcs = [os.path.join(CAFISH_SRC, n) for n in ('cafish.c', 'cryptmgr_twofish_impl.c')]
    h = hashlib.sha256()
    for s in srcs + [os.path.join(CAFISH_SRC, 'cryptmgr_twofish_impl.h')]:
        with open(s, 'rb') as f:
            h.update(f.read())
    out = os.path.join(tempfile.gettempdir(), 'bak2json-cafish-%s' % h.hexdigest()[:12])
    if not os.path.isfile(out):
        tmp = out + '.%d' % os.getpid()
        subprocess.run(['clang', '-O2', '-D_M_IX86=600', '-o', tmp] + srcs, check=True)
        os.replace(tmp, out)
    return out


def read_rez_files(rez_path, wanted=WANTED):
    """{basename: decrypted bytes} of the wanted ATTRIBUTES/*.TXT files."""
    sys.path.insert(0, TOOLS)
    try:
        import rez
    finally:
        sys.path.pop(0)
    rez.CAFISH = _cafish_binary()
    data, items = rez.entries(rez_path)
    out = {}
    for name, pos, size in items:
        base = name.replace('\\', '/').split('/')[-1].upper()
        if base in wanted:
            out[base] = rez.cafish('stream-dec', data[pos:pos + size])
    missing = [w for w in wanted if w not in out]
    if missing:
        raise RuntimeError('%s lacks %s' % (rez_path, ', '.join(missing)))
    return out


def decode_text(raw):
    if raw.startswith(b'\xef\xbb\xbf'):
        return raw[3:].decode('utf-8')
    try:
        return raw.decode('utf-8')
    except UnicodeDecodeError:
        return raw.decode('cp1252')


def parse_bute(text):
    """ButeMgr text: [Section] then `Key = value` lines; // comments; quoted values.
    Returns [(section, OrderedDict key -> value string)] in file order."""
    secs = []
    cur = None
    for line in text.lstrip('\ufeff').splitlines():
        line = line.strip()
        if not line or line.startswith('//'):
            continue
        m = re.match(r'^\[([^\]]+)\]', line)
        if m:
            cur = collections.OrderedDict()
            secs.append((m.group(1).strip(), cur))
            continue
        if cur is None or '=' not in line:
            continue
        k, v = line.split('=', 1)
        v = v.strip()
        if v.startswith('"'):
            end = v.find('"', 1)
            v = v[1:end] if end > 0 else v[1:]
        else:
            v = v.split('//')[0].strip()
        cur[k.strip()] = v
    return secs


def _int(v):
    v = v.strip()
    if v.endswith('f'):
        v = v[:-1]
    return int(float(v)) if '.' in v else int(v)


def products(text):
    """{ProductID: {lower-case key: value}} of a SHOP_ITEM_LIST*.TXT."""
    out = {}
    for sec, kv in parse_bute(text):
        if not sec.startswith('Product'):
            continue
        d = {k.lower(): v for k, v in kv.items()}
        out[_int(d['productid'])] = d
    return out


# CItemInfoMgr::Init (GAME/Shared/ItemDetailInfoMgr.cpp): section families in load order; each
# family is read as Tag0, Tag1, ... up to the first missing number
ITEM_FAMILIES = ('WeaponItem', 'CamoItem', 'ClassVest', 'HeadItem', 'FaceAttachItem', 'FaceModelItem',
                 'BackpackItem', 'Character', 'Package', 'Coupon', 'DiscountCoupon', 'UseItem', 'Perk',
                 'Option', 'CollectItem', 'ConvertItem', 'EventItem', 'Etc', 'Supply')
RENTALITEM_BASE_NUM = 100000000      # ItemDetailInfoMgr.h


def _weapon_item_no(cid):
    """CItemInfoMgr::ConvertWeaponItemNo."""
    if cid == -1:
        return -1
    return cid if cid < 1000 or cid >= 17000 else cid + 16000


def convert_item_no(cid, item_type):
    """CItemInfoMgr::ConvertItemNo: client ItemID + ItemType (enum ItemType) -> ItemNo."""
    if cid == -1:
        return -1
    t = item_type
    if t in (0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 26, 27, 29, 36):
        return _weapon_item_no(cid)
    if t in (11, 40):
        return cid + 4000
    if t in (12, 41):
        return cid + 5000
    if t == 13:
        return cid + 6000
    if t == 14:
        return cid + 2000
    if t in (15, 42):
        return cid + 3000
    if t in (16, 43):
        return cid + 7000
    if t in (17, 18, 19, 49, 50, 46, 47, 48):
        return cid + 1000
    if t == 20:
        return cid - 1000 + 20000 if cid >= 1000 else cid + 8000
    if t == 21:
        return cid + 9000
    if t in (30, 22, 37, 38, 39):
        return cid + 10000
    if t == 23:
        return cid + 11000
    if t == 24:
        return cid + 12000
    if t in (25, 45, 51):
        return cid + 13000
    if t == 32:
        return cid + 14000
    if t == 33:
        return cid + 15000
    if t == 34:
        return cid + 15500
    if t == 44:
        return cid + 15900
    if t == 35:
        return cid + 16000
    if t == 28:
        return cid + 18000
    return -1


def items(text):
    """The client's ItemInfo list as CItemInfoMgr::Init builds it from ITEMS.TXT:
    {ItemNo: (section, ItemType)}; the first section wins on a duplicate ItemNo.
    Returns (items, [(section, ItemNo) rejected as duplicates])."""
    secs = {}
    for sec, kv in parse_bute(text):
        secs[sec] = {k.lower(): v for k, v in kv.items()}
    out = collections.OrderedDict()
    dups = []
    for fam in ITEM_FAMILIES:
        n = 0
        while '%s%d' % (fam, n) in secs:
            name = '%s%d' % (fam, n)
            d = secs[name]
            cid = _int(d.get('itemid', '-1'))
            typ = _int(d.get('itemtype', '-1'))
            no = convert_item_no(cid, typ)
            if no in out:
                dups.append((name, no))
            else:
                out[no] = (name, typ)
            n += 1
    return out, dups


def level_experience(text):
    """[Experience0, Experience1, ...] of the [LevelExp] section of LEVELS.TXT."""
    for sec, kv in parse_bute(text):
        if sec == 'LevelExp':
            exp = {}
            for k, v in kv.items():
                m = re.match(r'^Experience(\d+)$', k)
                if m:
                    exp[int(m.group(1))] = _int(v)
            return [exp[i] for i in range(len(exp))]
    raise RuntimeError('LEVELS.TXT has no [LevelExp] section')
