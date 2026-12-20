"""mssqlbak: read tables and module texts from a Microsoft SQL Server full database backup
(.bak) without SQL Server.

Layers (each validates what it reads and raises BakError instead of guessing):

1. MTF container (Microsoft Tape Format, what BACKUP DATABASE writes): descriptor blocks
   TAPE/SFMB/SSET/VOLB ... ESET with a 16-bit XOR header checksum. SQL Server's own data
   streams sit between the VOLB block and the closing SFMB/ESET blocks; the 8 KB database pages
   are stored in them uncompressed, 512-byte aligned.
2. Pages: 96-byte header, slot array. A candidate is accepted when its header is sane and its
   page checksum (PAGE_VERIFY CHECKSUM, flag 0x200) matches; pages without a checksum are
   accepted only if they pass structural checks and do not overlap a checksummed page. When a
   page is in the backup twice (SQL Server re-copies allocation pages at the end), the copy
   with the higher LSN wins. PFS bytes (allocated bit) drop deallocated pages that are still
   physically present in an allocated extent.
3. Records: FixedVar format (null bitmap, variable-offset array, complex columns), forwarding
   stubs and forwarded records, ghost records skipped, version tags tolerated.
4. LOBs: in-row text pointers, inline roots of (n)varchar(max)/varbinary(max) and row-overflow
   pointers, blob fragments DATA / INTERNAL / SMALL_ROOT / LARGE_ROOT_YUKON.
5. Catalog: sysallocunits, sysrowsets, sysrscols and syscolpars are decoded from their known
   layouts (bootstrap), then every system table is decoded generically from its own
   syscolpars + sysrscols rows and the bootstrap tables are cross-checked against that.

Not supported (raise BakError when met): compressed or encrypted backups, ROW/PAGE compressed
rowsets, sparse columns, torn-page-detection pages. The log portion of the backup is not
replayed: consistency is shown by row counts equal to sysrowsets.rcrows (see bak2json --check).
"""

import collections
import datetime
import struct
import uuid

PAGE = 8192
HDR = 96


class BakError(Exception):
    pass


def _u16(b):
    return b.decode('utf-16le')


# --------------------------------------------------------------------------- MTF

DBLK_TAGS = (b'TAPE', b'SSET', b'VOLB', b'DIRB', b'FILE', b'CFIL', b'ESPB', b'ESET', b'EOTM', b'SFMB')


def mtf_header_ok(buf, off):
    """MTF common block header checksum: XOR of the first 25 16-bit words == word 25."""
    if off + 52 > len(buf):
        return False
    words = struct.unpack_from('<26H', buf, off)
    x = 0
    for w in words[:25]:
        x ^= w
    return x == words[25]


def mtf_date(b5):
    """MTF_DATE_TIME: 40 bits big-endian: year 14, month 4, day 5, hour 5, minute 6, second 6."""
    v = int.from_bytes(b5, 'big')
    sec, v = v & 63, v >> 6
    mi, v = v & 63, v >> 6
    hr, v = v & 31, v >> 5
    day, v = v & 31, v >> 5
    mon, year = v & 15, v >> 4
    return '%04d-%02d-%02d %02d:%02d:%02d' % (year, mon, day, hr, mi, sec)


def _mtf_string(buf, blk, addr_off, string_type):
    size, off = struct.unpack_from('<HH', buf, blk + addr_off)
    raw = buf[blk + off:blk + off + size]
    return raw.decode('utf-16le' if string_type == 2 else 'latin-1').rstrip('\0')


def _mtf_streams_end(buf, p):
    """Walk the MTF stream headers of a descriptor block until (and including) SPAD."""
    while p + 22 <= len(buf):
        sid = buf[p:p + 4]
        if not all(48 <= c <= 57 or 65 <= c <= 90 for c in sid):
            raise BakError('bad MTF stream id %r at %d' % (sid, p))
        length = struct.unpack_from('<Q', buf, p + 8)[0]
        p = (p + 22 + length + 3) & ~3
        if sid == b'SPAD':
            return p
    raise BakError('MTF stream list runs past the end of the file')


class MtfInfo(object):
    def __init__(self):
        self.blocks = []          # [(offset, tag)]
        self.set_name = None
        self.set_description = None
        self.media_write_date = None
        self.software_compression = 0
        self.data_start = None
        self.data_end = None


def parse_mtf(buf):
    if buf[:4] != b'TAPE' or not mtf_header_ok(buf, 0):
        raise BakError('not an MTF (SQL Server .bak) file: no valid TAPE block at offset 0')
    info = MtfInfo()
    for off in range(0, len(buf) - 52, 512):
        tag = buf[off:off + 4]
        if tag in DBLK_TAGS and mtf_header_ok(buf, off):
            info.blocks.append((off, tag.decode()))
    tags = [t for o, t in info.blocks]
    if 'SSET' not in tags or 'VOLB' not in tags or 'ESET' not in tags:
        raise BakError('MTF blocks missing (have %s)' % tags)
    sset = info.blocks[tags.index('SSET')][0]
    stype = buf[sset + 48]
    info.software_compression = struct.unpack_from('<H', buf, sset + 58)[0]
    info.set_name = _mtf_string(buf, sset, 64, stype)
    info.set_description = _mtf_string(buf, sset, 68, stype)
    info.media_write_date = mtf_date(buf[sset + 88:sset + 93])
    volb = info.blocks[tags.index('VOLB')][0]
    info.data_start = _mtf_streams_end(buf, volb + struct.unpack_from('<H', buf, volb + 8)[0])
    after = [o for o, t in info.blocks if o >= info.data_start]
    if not after:
        raise BakError('no MTF block after the SQL Server data streams')
    info.data_end = after[0]
    return info


# --------------------------------------------------------------------------- pages

PAGE_TYPES = {1: 'data', 2: 'index', 3: 'text_mix', 4: 'text_tree', 7: 'sort', 8: 'gam', 9: 'sgam',
              10: 'iam', 11: 'pfs', 13: 'boot', 15: 'file_header', 16: 'diff_map', 17: 'ml_map',
              18: 'dealloc', 19: 'unlink', 20: 'pre_alloc'}


def page_checksum(buf, off):
    """SQL Server 2005+ page checksum: per 512-byte sector XOR of the 32-bit words, rotated left
    by (15 - sector), XORed together; the m_tornBits field (0x3C) counts as zero."""
    words = list(struct.unpack_from('<2048I', buf, off))
    words[15] = 0
    cs = 0
    for i in range(16):
        x = 0
        for w in words[i * 128:(i + 1) * 128]:
            x ^= w
        r = 15 - i
        cs ^= ((x << r) | (x >> (32 - r))) & 0xffffffff if r else x
    return cs


class Page(object):
    __slots__ = ('off', 'type', 'level', 'flags', 'fid', 'pid', 'prev', 'next', 'slots', 'free_data',
                 'lsn', 'auid', 'verified')

    def __init__(self, buf, off):
        self.off = off
        self.type = buf[off + 1]
        self.level = buf[off + 3]
        self.flags, index_id = struct.unpack_from('<HH', buf, off + 4)
        ppid, pfid = struct.unpack_from('<IH', buf, off + 8)
        npid, nfid = struct.unpack_from('<IH', buf, off + 0x10)
        self.prev = (pfid, ppid) if ppid or pfid else None
        self.next = (nfid, npid) if npid or nfid else None
        self.slots = struct.unpack_from('<H', buf, off + 0x16)[0]
        obj_id = struct.unpack_from('<I', buf, off + 0x18)[0]
        self.free_data = struct.unpack_from('<H', buf, off + 0x1e)[0]
        self.pid, self.fid = struct.unpack_from('<IH', buf, off + 0x20)
        self.lsn = struct.unpack_from('<IIH', buf, off + 0x28)
        self.auid = (index_id << 48) | (obj_id << 16)
        self.verified = None


def _page_candidate(buf, off):
    if buf[off] != 1 or buf[off + 1] not in PAGE_TYPES:
        return False
    pid, fid = struct.unpack_from('<IH', buf, off + 0x20)
    slots = struct.unpack_from('<H', buf, off + 0x16)[0]
    free_data = struct.unpack_from('<H', buf, off + 0x1e)[0]
    if fid == 0 or fid > 32767 or free_data < HDR or free_data > PAGE or HDR + 2 * slots > PAGE:
        return False
    if free_data + 2 * slots > PAGE:
        return False
    return True


def _page_structure_ok(buf, off):
    """Slot array entries point into the record area (0 = empty slot)."""
    slots = struct.unpack_from('<H', buf, off + 0x16)[0]
    free_data = struct.unpack_from('<H', buf, off + 0x1e)[0]
    for i in range(slots):
        so = struct.unpack_from('<H', buf, off + PAGE - 2 - 2 * i)[0]
        if so and (so < HDR or so >= free_data):
            return False
    return True


class PageStore(object):
    """All database pages of one backup, keyed by (file id, page id)."""

    def __init__(self, buf, start=0, end=None):
        self.buf = buf
        end = len(buf) if end is None else end
        self.stats = collections.Counter()
        cands = []
        for off in range(start, end - PAGE + 1, 512):
            if _page_candidate(buf, off):
                cands.append(off)
        self.stats['candidates'] = len(cands)
        verified, others = [], []
        for off in cands:
            flags = struct.unpack_from('<H', buf, off + 4)[0]
            if flags & 0x200 and page_checksum(buf, off) == struct.unpack_from('<I', buf, off + 0x3C)[0]:
                verified.append(off)
            else:
                others.append(off)
        taken = set()
        for off in verified:
            for k in range(off // 512, (off + PAGE) // 512):
                taken.add(k)
        # data files of the database = files whose header page (type 15, page 0) checksums
        self.files = sorted({struct.unpack_from('<H', buf, off + 0x24)[0] for off in verified
                             if buf[off + 1] == 15 and struct.unpack_from('<I', buf, off + 0x20)[0] == 0})
        self.corrupt = []
        accepted = [(off, 'checksum') for off in verified]
        for off in others:
            flags = struct.unpack_from('<H', buf, off + 4)[0]
            pid, fid = struct.unpack_from('<IH', buf, off + 0x20)
            if any(k in taken for k in range(off // 512, (off + PAGE) // 512)):
                self.stats['rejected_inside_page'] += 1      # bytes of another page that look like a header
            elif fid not in self.files:
                self.stats['rejected_unknown_file'] += 1
            elif flags & 0x200:
                self.stats['rejected_bad_checksum'] += 1     # a real page that fails its checksum
                self.corrupt.append((fid, pid, off))
            elif not _page_structure_ok(buf, off):
                self.stats['rejected_structure'] += 1
            else:
                accepted.append((off, 'torn' if flags & 0x100 else 'none'))
        self.pages = {}
        for off, how in sorted(accepted):
            p = Page(buf, off)
            p.verified = how
            self.stats['accepted_' + how] += 1
            key = (p.fid, p.pid)
            old = self.pages.get(key)
            if old is not None:
                self.stats['duplicates'] += 1
                if old.lsn > p.lsn:
                    continue
            self.pages[key] = p
        self.stats['pages'] = len(self.pages)
        self.byau = collections.defaultdict(list)
        for key in sorted(self.pages):
            p = self.pages[key]
            self.byau[p.auid].append(p)
        # pages of allocated extents that PFS marks as deallocated (stale contents, never decoded)
        self.deallocated = sorted(k for k, p in self.pages.items()
                                  if p.type in (1, 2, 3, 4) and self.allocated(*k) is False)
        self.stats['deallocated_pages'] = len(self.deallocated)
        # checksum failures without a good copy: a needed one shows up later as a broken B-tree
        # chain, a missing LOB page or a row count that differs from sysrowsets.rcrows
        self.corrupt = [c for c in self.corrupt if (c[0], c[1]) not in self.pages]
        self.stats['corrupt_without_good_copy'] = len(self.corrupt)

    def page(self, fid, pid):
        return self.pages.get((fid, pid))

    def allocated(self, fid, pid):
        """PFS allocated bit (0x40); None if the covering PFS page is not in the backup."""
        base = 0 if pid < 8088 else pid // 8088 * 8088
        pfs_pid = 1 if base == 0 else base
        pfs = self.pages.get((fid, pfs_pid))
        if pfs is None or pfs.type != 11:
            return None
        b = self.buf
        so = struct.unpack_from('<H', b, pfs.off + PAGE - 2)[0]
        idx = pid - base
        pos = pfs.off + so + 4 + idx
        if idx >= 8088 or pos >= pfs.off + PAGE:
            return None
        return bool(b[pos] & 0x40)

    def max_lsn(self):
        return max((p.lsn for p in self.pages.values() if p.verified == 'checksum'), default=None)


# --------------------------------------------------------------------------- records

class Record(object):
    __slots__ = ('page', 'slot', 'so', 'status', 'rtype', 'fixed_end', 'ncols', 'nullbm', 'var', 'buf')

    def is_null(self, bit):
        i = bit - 1
        return bool(self.nullbm[i >> 3] >> (i & 7) & 1)


def parse_record(buf, base, so, end):
    """Parse a FixedVar record at page offset `so` (page starts at buf[base])."""
    r = Record()
    p0 = base + so
    sa = buf[p0]
    r.buf = buf
    r.so = p0
    r.status = sa
    r.rtype = (sa >> 1) & 7
    if r.rtype in (2,):   # forwarding stub: RID only
        r.fixed_end = 9
        r.ncols = 0
        r.nullbm = b''
        r.var = []
        return r
    if r.rtype == 4:      # blob fragment (handled by the LOB reader)
        r.fixed_end = r.ncols = 0
        r.nullbm = b''
        r.var = []
        return r
    fend = struct.unpack_from('<H', buf, p0 + 2)[0]
    if fend < 4 or p0 + fend > end:
        raise BakError('record at %d: fixed length %d out of page' % (so, fend))
    r.fixed_end = fend
    p = p0 + fend
    if sa & 0x10:
        r.ncols = struct.unpack_from('<H', buf, p)[0]
        nb = (r.ncols + 7) >> 3
        r.nullbm = buf[p + 2:p + 2 + nb]
        p += 2 + nb
    else:
        r.ncols = None
        r.nullbm = b''
    r.var = []
    if sa & 0x20:
        nv = struct.unpack_from('<H', buf, p)[0]
        ends = struct.unpack_from('<%dH' % nv, buf, p + 2)
        prev = p + 2 + 2 * nv - p0
        for e in ends:
            cplx = bool(e & 0x8000)
            e &= 0x7fff
            if e < prev or p0 + e > end:
                raise BakError('record at %d: variable column end %d out of order/page' % (so, e))
            r.var.append((p0 + prev, p0 + e, cplx))
            prev = e
    return r


# --------------------------------------------------------------------------- types

TYPE_NAMES = {34: 'image', 35: 'text', 36: 'uniqueidentifier', 40: 'date', 41: 'time', 42: 'datetime2',
              43: 'datetimeoffset', 48: 'tinyint', 52: 'smallint', 56: 'int', 58: 'smalldatetime',
              59: 'real', 60: 'money', 61: 'datetime', 62: 'float', 98: 'sql_variant', 99: 'ntext',
              104: 'bit', 106: 'decimal', 108: 'numeric', 122: 'smallmoney', 127: 'bigint',
              165: 'varbinary', 167: 'varchar', 173: 'binary', 175: 'char', 189: 'timestamp',
              231: 'nvarchar', 239: 'nchar', 241: 'xml'}
VAR_TYPES = {34, 35, 98, 99, 165, 167, 231, 241}
LOB_TYPES = {34, 35, 99}           # text pointer when not in row
STRING_TYPES = {35, 167, 175}

# char/varchar/text of a user table are decoded with the code page of the column's collation
# (syscolpars.collationid). Only the collation the BR databases use is mapped; a value of a
# column with any other collation raises BakError instead of being decoded with a guessed code page.
COLLATION_CODEPAGES = {872468488: 'cp1252'}     # SQL_Latin1_General_CP1_CI_AS (sort id 52 = 0x34)
# System base tables keep their few char columns (object type codes such as 'U ') in the
# catalog's own Latin1 collations (ids 4104 and 65544 in these backups); they are read as cp1252.
CODEPAGE = 'cp1252'


class Float32(float):
    """A real (float32) value; text is the shortest decimal that round-trips through float32."""
    def __new__(cls, v):
        o = float.__new__(cls, v)
        if v != v or v in (float('inf'), float('-inf')):
            o.text = None
            return o
        packed = struct.pack('<f', v)
        for prec in range(1, 10):
            s = '%.*g' % (prec, v)
            if struct.pack('<f', float(s)) == packed:
                break
        o.text = s
        return o


def _dt_days(days):
    return datetime.date(1900, 1, 1) + datetime.timedelta(days=days)


def fmt_datetime(raw):
    ticks, days = struct.unpack('<Ii', raw)
    if ticks >= 25920000:
        raise BakError('datetime time part out of range')
    ms = (ticks * 10 + 1) // 3
    d = _dt_days(days)
    s, ms = divmod(ms, 1000)
    h, s = divmod(s, 3600)
    m, s = divmod(s, 60)
    return '%04d-%02d-%02d %02d:%02d:%02d.%03d' % (d.year, d.month, d.day, h, m, s, ms)


def fmt_smalldatetime(raw):
    mins, days = struct.unpack('<HH', raw)
    d = _dt_days(days)
    return '%04d-%02d-%02d %02d:%02d:00' % (d.year, d.month, d.day, mins // 60, mins % 60)


def fmt_date(raw):
    d = datetime.date(1, 1, 1) + datetime.timedelta(days=int.from_bytes(raw[:3], 'little'))
    return d.isoformat()


def fmt_time(raw, scale):
    units = int.from_bytes(raw, 'little')
    frac_div = 10 ** scale
    secs, frac = divmod(units, frac_div)
    h, rem = divmod(secs, 3600)
    m, s = divmod(rem, 60)
    out = '%02d:%02d:%02d' % (h, m, s)
    if scale:
        out += '.%0*d' % (scale, frac)
    return out


def _decimal_text(neg, mag, scale):
    s = str(mag)
    if scale:
        s = s.rjust(scale + 1, '0')
        s = s[:-scale] + '.' + s[-scale:]
    return ('-' if neg else '') + s


class Decimal(object):
    """Exact decimal/money value kept as text (JSON writers emit it as a number)."""
    __slots__ = ('text',)

    def __init__(self, text):
        self.text = text

    def __eq__(self, other):
        return isinstance(other, Decimal) and other.text == self.text

    def __repr__(self):
        return 'Decimal(%s)' % self.text


def decode_value(col, raw, codepage='cp1252'):
    x = col.xtype
    if x == 56:
        return struct.unpack('<i', raw)[0]
    if x == 52:
        return struct.unpack('<h', raw)[0]
    if x == 48:
        return raw[0]
    if x == 127:
        return struct.unpack('<q', raw)[0]
    if x == 104:
        return (raw[0] >> col.bit_pos) & 1
    if x == 61:
        return fmt_datetime(raw)
    if x == 58:
        return fmt_smalldatetime(raw)
    if x == 40:
        return fmt_date(raw)
    if x == 41:
        return fmt_time(raw, col.scale)
    if x == 42:
        n = len(raw) - 3
        return fmt_date(raw[n:]) + ' ' + fmt_time(raw[:n], col.scale)
    if x == 43:     # UTC time + date, then the offset in minutes; shown as local time + offset
        n = len(raw) - 5
        off = struct.unpack('<h', raw[n + 3:])[0]
        days = int.from_bytes(raw[n:n + 3], 'little')
        units = int.from_bytes(raw[:n], 'little') + off * 60 * 10 ** col.scale
        day_units = 86400 * 10 ** col.scale
        days += units // day_units
        units %= day_units
        tb = units.to_bytes(n, 'little')
        sign = '-' if off < 0 else '+'
        return '%s %s %s%02d:%02d' % (fmt_date(days.to_bytes(3, 'little')), fmt_time(tb, col.scale),
                                       sign, abs(off) // 60, abs(off) % 60)
    if x == 62:
        return struct.unpack('<d', raw)[0]
    if x == 59:
        return Float32(struct.unpack('<f', raw)[0])
    if x == 60:
        hi, lo = struct.unpack('<iI', raw)
        v = (hi << 32) | lo
        return Decimal(_decimal_text(v < 0, abs(v), 4))
    if x == 122:
        v = struct.unpack('<i', raw)[0]
        return Decimal(_decimal_text(v < 0, abs(v), 4))
    if x in (106, 108):
        mag = int.from_bytes(raw[1:], 'little')
        return Decimal(_decimal_text(raw[0] == 0 and mag != 0, mag, col.scale))
    if x == 36:
        return str(uuid.UUID(bytes_le=bytes(raw)))
    if x in (231, 239, 99):
        if len(raw) % 2:
            raise BakError('odd-length UTF-16 value in %s' % col.name)
        return raw.decode('utf-16le')          # nchar keeps its padding, as SQL Server returns it
    if x in (167, 175, 35):
        if codepage is None:
            raise BakError('column %s: collation %d has no known code page' % (col.name, col.collation_id))
        return raw.decode(codepage)
    if x in (165, 173, 34, 189):
        return bytes(raw)
    if x == 241:
        raise BakError('xml columns are not supported (%s)' % col.name)
    if x == 98:
        raise BakError('sql_variant columns are not supported in user tables (%s)' % col.name)
    raise BakError('unsupported column type %d (%s)' % (x, col.name))


# --------------------------------------------------------------------------- catalog objects

class Column(object):
    def __init__(self, **kw):
        self.__dict__.update(kw)

    @property
    def type_name(self):
        return TYPE_NAMES.get(self.xtype, 'type%d' % self.xtype)

    def sql_type(self):
        t = self.type_name
        if self.xtype in (165, 167, 173, 175):
            return '%s(%s)' % (t, 'max' if self.length == -1 else self.length)
        if self.xtype in (231, 239):
            return '%s(%s)' % (t, 'max' if self.length == -1 else self.length // 2)
        if self.xtype in (106, 108):
            return '%s(%d,%d)' % (t, self.prec, self.scale)
        if self.xtype in (41, 42, 43):
            return '%s(%d)' % (t, self.scale)
        return t


class Table(object):
    def __init__(self, oid, name, schema, otype):
        self.oid = oid
        self.name = name
        self.schema = schema
        self.type = otype
        self.columns = []
        self.rowsets = {}     # index id -> rowset id
        self.rcrows = None
        self.indexes = []     # dicts
        self.created = None
        self.modified = None


# --------------------------------------------------------------------------- database


class Database(object):
    # bootstrap layouts (fixed part offsets), verified against the generic decoding
    BOOT_AU = {'sysallocunits': 0x70000, 'sysrowsets': 0x50000, 'sysrscols': 0x30000,
               'syscolpars': (1 << 48) | (41 << 16)}

    def __init__(self, path_or_bytes):
        if isinstance(path_or_bytes, (bytes, bytearray, memoryview)):
            self.buf = bytes(path_or_bytes)
            self.path = None
        else:
            self.path = path_or_bytes
            with open(path_or_bytes, 'rb') as f:
                self.buf = f.read()
        self.mtf = parse_mtf(self.buf)
        if self.mtf.software_compression:
            raise BakError('software-compressed MTF backup (algorithm %d) is not supported'
                           % self.mtf.software_compression)
        self.store = PageStore(self.buf, self.mtf.data_start, self.mtf.data_end)
        if not self.store.pages:
            raise BakError('no database pages found (compressed or encrypted backup?)')
        self.stats = collections.Counter()
        self._boot_page()
        self._bootstrap()
        self._load_catalog()

    def _boot_page(self):
        """Database boot page (1:9): dbi_version (SQL Server on-disk version) and dbi_dbname."""
        p = self.store.page(1, 9)
        if p is None or p.type != 13:
            raise BakError('boot page 1:9 missing')
        so = p.off + struct.unpack_from('<H', self.buf, p.off + PAGE - 2)[0]
        self.dbi_version, self.dbi_create_version = struct.unpack_from('<hh', self.buf, so + 4)
        self.db_name = self.buf[so + 52:so + 52 + 256].decode('utf-16le').rstrip('\0 \u2020')

    # ---- low level record iteration
    def au_pages(self, auid, types=(1,)):
        st = self.store
        out = []
        for p in st.byau.get(auid, []):
            if p.type not in types:
                continue
            if st.allocated(p.fid, p.pid) is False:
                continue      # deallocated page still present in an allocated extent
            out.append(p)
        return out

    def _records(self, auid, ordered=False, stats=None):
        """Yield records (rtype 0/1 resolved through stubs) of an IN_ROW allocation unit."""
        pages = self.au_pages(auid)
        if ordered:
            pages = self._leaf_chain(pages)
        buf = self.buf
        for p in pages:
            base = p.off
            if p.verified == 'torn':
                raise BakError('page %d:%d uses torn page detection (not supported)' % (p.fid, p.pid))
            end = base + p.free_data
            for slot in range(p.slots):
                so = struct.unpack_from('<H', buf, base + PAGE - 2 - 2 * slot)[0]
                if so == 0:
                    continue
                rtype = (buf[base + so] >> 1) & 7
                if rtype == 0:
                    yield p, slot, parse_record(buf, base, so, end)
                elif rtype == 2:
                    yield self._follow_stub(base, so, auid)
                elif rtype == 1:
                    if stats is not None:
                        stats['forwarded'] += 1
                    continue      # emitted at its stub
                elif rtype in (5, 6, 7):
                    if stats is not None:
                        stats['ghost'] += 1
                else:
                    raise BakError('unexpected record type %d in data page %d:%d' % (rtype, p.fid, p.pid))

    def _follow_stub(self, base, so, auid):
        buf = self.buf
        pid, fid, slot = struct.unpack_from('<IHH', buf, base + so + 1)
        p = self.store.page(fid, pid)
        if p is None or p.auid != auid:
            raise BakError('forwarding stub points to missing page %d:%d' % (fid, pid))
        tso = struct.unpack_from('<H', buf, p.off + PAGE - 2 - 2 * slot)[0]
        rec = parse_record(buf, p.off, tso, p.off + p.free_data)
        if rec.rtype != 1:
            raise BakError('forwarding stub target %d:%d:%d is not a forwarded record' % (fid, pid, slot))
        return p, slot, rec

    def _leaf_chain(self, pages):
        """Order the leaf pages of a B-tree by their prev/next links (= key order)."""
        if not pages:
            return pages
        by = {(p.fid, p.pid): p for p in pages}
        heads = [p for p in pages if p.prev is None or p.prev not in by]
        if len(heads) != 1:
            raise BakError('B-tree leaf chain has %d heads' % len(heads))
        out, seen, p = [], set(), heads[0]
        while p is not None:
            k = (p.fid, p.pid)
            if k in seen:
                raise BakError('B-tree leaf chain loops at %d:%d' % k)
            seen.add(k)
            out.append(p)
            p = by.get(p.next) if p.next else None
        if len(out) != len(pages):
            raise BakError('B-tree leaf chain covers %d of %d pages' % (len(out), len(pages)))
        return out

    # ---- LOB reading
    def _blob_record(self, fid, pid, slot):
        p = self.store.page(fid, pid)
        if p is None:
            raise BakError('LOB page %d:%d not in backup' % (fid, pid))
        if p.type not in (3, 4):
            raise BakError('LOB pointer to non-text page %d:%d (type %d)' % (fid, pid, p.type))
        buf = self.buf
        if slot >= p.slots:
            raise BakError('LOB slot %d out of range on %d:%d' % (slot, fid, pid))
        so = struct.unpack_from('<H', buf, p.off + PAGE - 2 - 2 * slot)[0]
        r0 = p.off + so
        if (buf[r0] >> 1) & 7 != 4:
            raise BakError('LOB pointer %d:%d:%d is not a blob fragment' % (fid, pid, slot))
        length = struct.unpack_from('<H', buf, r0 + 2)[0]
        btype = struct.unpack_from('<H', buf, r0 + 12)[0]
        return r0, length, btype

    def _blob_data(self, fid, pid, slot, need):
        """Bytes of the blob tree rooted at a fragment; `need` = expected length or None."""
        buf = self.buf
        r0, length, btype = self._blob_record(fid, pid, slot)
        if btype == 3:      # DATA
            data = buf[r0 + 14:r0 + length]
            if need is not None:
                if len(data) < need:
                    raise BakError('LOB data fragment shorter than its pointer says')
                data = data[:need]
            return data
        if btype == 2:      # INTERNAL: maxlinks curlinks level, links of (offset8, rid8)
            cur = struct.unpack_from('<H', buf, r0 + 16)[0]
            links = [struct.unpack_from('<QIHH', buf, r0 + 20 + 16 * i) for i in range(cur)]
            return self._join_links([(o, f, p_, s) for o, p_, f, s in links], need)
        if btype == 5:      # LARGE_ROOT_YUKON: maxlinks curlinks level unused4, links (size4, rid8)
            cur = struct.unpack_from('<H', buf, r0 + 16)[0]
            links = [struct.unpack_from('<IIHH', buf, r0 + 24 + 12 * i) for i in range(cur)]
            if r0 + 24 + 12 * cur > r0 + length:
                raise BakError('LARGE_ROOT_YUKON links run past the record')
            return self._join_links([(o, f, p_, s) for o, p_, f, s in links], need)
        if btype == 0:      # SMALL_ROOT: size2, unused, data
            size = struct.unpack_from('<H', buf, r0 + 14)[0]
            for skip in (0, 2, 4, 6):
                if 16 + skip + size == length:
                    return buf[r0 + 16 + skip:r0 + 16 + skip + size]
            raise BakError('SMALL_ROOT blob with unexpected layout (size %d, length %d)' % (size, length))
        raise BakError('unsupported blob fragment type %d' % btype)

    def _join_links(self, links, need):
        out = []
        prev = 0
        for end, fid, pid, slot in links:
            if end < prev:
                raise BakError('LOB link offsets not increasing')
            out.append(self._blob_data(fid, pid, slot, end - prev))
            prev = end
        data = b''.join(out)
        if need is not None and len(data) != need:
            raise BakError('LOB tree yields %d bytes, pointer says %d' % (len(data), need))
        return data

    def read_complex(self, raw, xtype):
        """Value of a complex (off-row) variable column."""
        if xtype in LOB_TYPES and len(raw) == 16:     # text pointer: timestamp8 + rid8
            pid, fid, slot = struct.unpack_from('<IHH', raw, 8)
            self.stats['lob_textptr'] += 1
            return self._blob_data(fid, pid, slot, None)
        cid = struct.unpack_from('<H', raw, 0)[0]
        if cid in (2, 4):          # row overflow / inline LOB root: header 12, links (size4, rid8)
            if (len(raw) - 12) % 12 or len(raw) < 24:
                raise BakError('bad inline LOB root length %d' % len(raw))
            n = (len(raw) - 12) // 12
            links = []
            for i in range(n):
                size, pid, fid, slot = struct.unpack_from('<IIHH', raw, 12 + 12 * i)
                links.append((size, fid, pid, slot))
            self.stats['lob_rowoverflow' if cid == 2 else 'lob_inline_root'] += 1
            return self._join_links(links, None)
        raise BakError('unsupported complex column id %d' % cid)

    # ---- generic row decoding
    def decode_rows(self, auid, columns, ordered=False, stats=None):
        """Rows of an allocation unit decoded with column metadata (see decode_record)."""
        return [self.decode_record(rec, columns, (p.fid, p.pid))
                for p, slot, rec in self._records(auid, ordered=ordered, stats=stats)]

    def decode_record(self, rec, columns, where=(0, 0)):
        """Values of one record. Column: leaf_offset (>0 fixed offset, <0 variable index),
        null_bit, bit_pos, xtype, length, nullable, default_absent, codepage."""
        buf = self.buf
        row = []
        for c in columns:
            nb = c.null_bit
            if rec.ncols is not None and nb > rec.ncols:
                # column added after this row was written (metadata-only ALTER TABLE ADD)
                if c.default_absent is not None:
                    row.append(c.default_absent)
                    continue
                if not c.nullable:
                    raise BakError('row on %d:%d lacks NOT NULL column %s' % (where + (c.name,)))
                row.append(None)
                continue
            if nb and rec.nullbm and rec.is_null(nb):
                row.append(None)
                continue
            off = c.leaf_offset
            if off > 0:
                ln = 1 if c.xtype == 104 else c.length
                if off + ln > rec.fixed_end:
                    raise BakError('fixed column %s past fixed data on %d:%d' % ((c.name,) + where))
                row.append(decode_value(c, buf[rec.so + off:rec.so + off + ln], c.codepage))
                continue
            vi = -off - 1
            if vi >= len(rec.var):
                # SQL Server stores the variable-offset array only up to the last non-empty
                # column: a missing entry whose null bit is clear is an empty value
                row.append(None if not nb else decode_value(c, b'', c.codepage))
                continue
            a, b, cplx = rec.var[vi]
            raw = buf[a:b]
            if cplx:
                raw = self.read_complex(raw, c.xtype)
            row.append(raw if c.xtype == 98 else decode_value(c, raw, c.codepage))
        return row

    # ---- bootstrap
    def _boot_rows(self, auid, layout):
        """layout: [(name, kind, offset or -varindex)] for the bootstrap system tables."""
        out = []
        for p, slot, rec in self._records(auid):
            row = {}
            for name, kind, off in layout:
                if off > 0:
                    row[name] = struct.unpack_from(kind, self.buf, rec.so + off)[0]
                else:
                    vi = -off - 1
                    if vi < len(rec.var):
                        a, b, cplx = rec.var[vi]
                        row[name] = None if cplx else self.buf[a:b]
                    else:
                        row[name] = None
            out.append(row)
        return out

    def _bootstrap(self):
        au = self.BOOT_AU
        self.allocunits = self._boot_rows(au['sysallocunits'], [
            ('auid', '<q', 4), ('type', '<B', 12), ('ownerid', '<q', 13)])
        self.rowsets_raw = self._boot_rows(au['sysrowsets'], [
            ('rowsetid', '<q', 4), ('idmajor', '<i', 13), ('idminor', '<i', 17), ('rcrows', '<q', 31),
            ('cmprlevel', '<B', 39)])
        self.rscols_raw = self._boot_rows(au['sysrscols'], [
            ('rsid', '<q', 4), ('rscolid', '<i', 12), ('hbcolid', '<i', 16), ('status', '<i', 40),
            ('offset', '<i', 44), ('nullbit', '<i', 48), ('bitpos', '<h', 52)])
        self.colpars_raw = self._boot_rows(au['syscolpars'], [
            ('id', '<i', 4), ('number', '<h', 8), ('colid', '<i', 10), ('name', None, -1),
            ('xtype', '<B', 14), ('utype', '<i', 15), ('length', '<h', 19), ('prec', '<B', 21),
            ('scale', '<B', 22), ('collationid', '<i', 23), ('status', '<i', 27), ('dflt', '<i', 37)])
        for r in self.colpars_raw:
            r['name'] = _u16(r['name']) if r['name'] is not None else None
        self.au_by_owner = collections.defaultdict(list)
        for r in self.allocunits:
            self.au_by_owner[r['ownerid']].append((r['auid'], r['type']))
        self.rowsets_by_obj = collections.defaultdict(dict)
        for r in self.rowsets_raw:
            self.rowsets_by_obj[r['idmajor']][r['idminor']] = r
        self.rscols_by_rs = collections.defaultdict(dict)
        for r in self.rscols_raw:
            self.rscols_by_rs[r['rsid']][r['rscolid']] = r
        self.colpars_by_obj = collections.defaultdict(list)
        for r in self.colpars_raw:
            if r['number'] == 0:
                self.colpars_by_obj[r['id']].append(r)
        for v in self.colpars_by_obj.values():
            v.sort(key=lambda r: r['colid'])
        # the bootstrap AUs must be what the catalog says
        for name, oid in (('sysallocunits', 7), ('sysrowsets', 5), ('sysrscols', 3), ('syscolpars', 41)):
            if self._in_row_au(oid) != au[name]:
                raise BakError('bootstrap allocation unit of %s does not match sysallocunits' % name)

    def _base_rowset(self, oid):
        rs = self.rowsets_by_obj.get(oid, {})
        for idx in (0, 1):
            if idx in rs:
                return idx, rs[idx]
        return None, None

    def _in_row_au(self, oid, rowset=None):
        if rowset is None:
            idx, rowset = self._base_rowset(oid)
            if rowset is None:
                return None
        aus = [a for a, t in self.au_by_owner.get(rowset['rowsetid'], []) if t == 1]
        if len(aus) != 1:
            raise BakError('object %d: %d IN_ROW allocation units' % (oid, len(aus)))
        return aus[0]

    def columns_of(self, oid, rowset, user_table=False):
        """Column metadata of an object's rowset (syscolpars joined with sysrscols on colid).
        A user table's char/varchar/text column gets the code page of its collation, or None
        (decoding a value then raises BakError); system tables use CODEPAGE."""
        rsc = self.rscols_by_rs.get(rowset['rowsetid'], {})
        cols = []
        for cp in self.colpars_by_obj.get(oid, []):
            r = rsc.get(cp['colid'])
            if r is None:
                raise BakError('object %d column %s has no physical column' % (oid, cp['name']))
            if r['status'] & 2:
                raise BakError('object %d column %s maps to a dropped physical column' % (oid, cp['name']))
            off = struct.unpack('<h', struct.pack('<H', r['offset'] & 0xffff))[0]
            coll = cp['collationid']
            cols.append(Column(name=cp['name'], colid=cp['colid'], xtype=cp['xtype'], utype=cp['utype'],
                               length=cp['length'], prec=cp['prec'], scale=cp['scale'],
                               collation_id=coll,
                               codepage=COLLATION_CODEPAGES.get(coll) if user_table else CODEPAGE,
                               nullable=not (cp['status'] & 1), identity=bool(cp['status'] & 4),
                               computed=bool(cp['status'] & 16), default_object=cp['dflt'],
                               leaf_offset=off,
                               null_bit=r['nullbit'] & 0xffff, bit_pos=r['bitpos'], default_absent=None))
        if rowset.get('cmprlevel'):
            raise BakError('object %d rowset is compressed (level %d)' % (oid, rowset['cmprlevel']))
        return cols

    def system_table(self, oid):
        """Rows of a system base table, decoded generically from its own catalog rows."""
        idx, rs = self._base_rowset(oid)
        cols = self.columns_of(oid, rs)
        rows = self.decode_rows(self._in_row_au(oid, rs), cols)
        names = [c.name for c in cols]
        return [dict(zip(names, r)) for r in rows]

    def _load_catalog(self):
        # self-check: generic decoding of the bootstrap tables agrees with the fixed layouts
        for oid, raw, keys in ((7, self.allocunits, ('auid', 'type', 'ownerid')),
                               (5, self.rowsets_raw, ('rowsetid', 'idmajor', 'idminor', 'rcrows')),
                               (3, self.rscols_raw, ('rsid', 'rscolid', 'hbcolid', 'status', 'offset', 'nullbit', 'bitpos')),
                               (41, self.colpars_raw, ('id', 'number', 'colid', 'name', 'xtype', 'length', 'status'))):
            gen = self.system_table(oid)
            a = sorted(tuple(r[k] for k in keys) for r in raw)
            b = sorted(tuple(r[k] for k in keys) for r in gen)
            if a != b:
                raise BakError('bootstrap layout of system table %d disagrees with its catalog' % oid)
        self.schobjs = self.system_table(34)
        self.objects = {r['id']: r for r in self.schobjs}
        self.idxstats = self.system_table(54)
        self.iscols = self.system_table(55)
        self.types = {r['id']: r for r in self.system_table(50)}
        self.tables = {}
        for r in self.schobjs:
            if r['type'].strip() != 'U' or r['nsid'] != 1:
                continue
            t = Table(r['id'], r['name'], 'dbo', 'U')
            t.created, t.modified = r['created'], r['modified']
            idx, rs = self._base_rowset(r['id'])
            if rs is None:
                continue      # internal tables without a rowset in this database
            t.rowsets = {i: v['rowsetid'] for i, v in self.rowsets_by_obj[r['id']].items()}
            t.base_index = idx
            t.rcrows = rs['rcrows']
            t.columns = self.columns_of(r['id'], rs, user_table=True)
            t.au = self._in_row_au(r['id'], rs)
            t.indexes = self._indexes_of(r['id'], t.columns)
            self.tables[t.name] = t

    def _indexes_of(self, oid, columns):
        """Indexes from sysidxstats/sysiscols; primary key / unique constraint from the PK/UQ
        constraint objects (sysschobjs, parent = table, same name as the index)."""
        byid = {c.colid: c.name for c in columns}
        constraints = {(o['name'], o['type'].strip()) for o in self.schobjs if o['pid'] == oid}
        out = []
        for ix in sorted((x for x in self.idxstats if x['id'] == oid), key=lambda x: x['indid']):
            if ix['indid'] == 0 or ix['type'] not in (1, 2):
                continue
            cols = [c for c in self.iscols if c['idmajor'] == oid and c['idminor'] == ix['indid']]
            keys = sorted((c['tinyprop1'], byid.get(c['intprop']), bool(c['status'] & 4))
                          for c in cols if c['tinyprop1'])
            included = [byid.get(c['intprop']) for c in sorted(cols, key=lambda c: c['subid'])
                        if not c['tinyprop1']]
            out.append({'name': ix['name'], 'index_id': ix['indid'],
                        'clustered': ix['type'] == 1,
                        'unique': bool(ix['status'] & 8),
                        'primary_key': (ix['name'], 'PK') in constraints,
                        'keys': [k for _, k, d in keys],
                        'descending': [k for _, k, d in keys if d],
                        'included': included})
        return out

    # ---- public
    def table_rows(self, name):
        """Rows of a dbo table as lists of values (column order of `tables[name].columns`), in
        clustered key order (B-tree leaf chain) or, for a heap, allocation order. Cached; do not
        modify the returned lists."""
        cache = self.__dict__.setdefault('_rows_cache', {})
        if name not in cache:
            t = self.tables[name]
            st = collections.Counter()
            cache[name] = self.decode_rows(t.au, t.columns, ordered=t.base_index == 1, stats=st)
            for k, v in st.items():
                self.stats[k] += v
        return cache[name]

    def module_texts(self):
        """Definitions stored in sysobjvalues (valclass 1): {(object id, number): utf16 bytes}."""
        if getattr(self, '_module_texts', None) is None:
            texts = collections.defaultdict(list)
            idx, rs = self._base_rowset(60)
            cols = self.columns_of(60, rs)
            names = [c.name for c in cols]
            for row in self.decode_rows(self._in_row_au(60, rs), cols):
                r = dict(zip(names, row))
                if r['valclass'] == 1:
                    texts[(r['objid'], r['subobjid'])].append((r['valnum'], r['imageval']))
            self._module_texts = {k: b''.join(p for n, p in sorted(v, key=lambda x: x[0]) if p is not None)
                                  for k, v in texts.items()}
        return self._module_texts

    @staticmethod
    def decode_definition(raw, codepage='cp1252'):
        """sysobjvalues keeps a definition in the database code page when every character fits
        and as UTF-16LE otherwise. Single-byte SQL text never contains NUL bytes, UTF-16 text of
        SQL (mostly ASCII) always does. Returns (text, storage encoding)."""
        if b'\0' in raw:
            if len(raw) % 2:
                raise BakError('odd-length UTF-16 definition')
            return raw.decode('utf-16le'), 'utf-16le'
        return raw.decode(codepage), codepage

    def definition(self, oid):
        """Text of a module / default / check constraint by object id, or None."""
        raw = self.module_texts().get((oid, 0))
        if raw is None:
            raw = self.module_texts().get((oid, 1))
        return None if raw is None else self.decode_definition(raw)[0]

    def modules(self):
        """dbo modules with a definition: [(name, type, created, modified, utf16 bytes)] sorted
        by name. Numbered procedures (proc;2 ...) get the number appended to the name."""
        out = []
        for (oid, sub), raw in self.module_texts().items():
            o = self.objects.get(oid)
            if o is None or o['nsid'] != 1:
                continue
            name = o['name'] if sub <= 1 else '%s;%d' % (o['name'], sub)
            out.append((name, o['type'].strip(), o['created'], o['modified'], raw))
        out.sort(key=lambda x: (x[0].lower(), x[0]))
        return out

    def check_constraints(self, oid):
        """[(name, definition)] of the CHECK constraints of a table."""
        out = []
        for o in self.schobjs:
            if o['pid'] == oid and o['type'].strip() == 'C':
                out.append((o['name'], self.definition(o['id'])))
        return sorted(out)
