"""Builders for synthetic SQL Server pages / records / MTF headers used by the unit tests."""

import struct

import mssqlbak

PAGE = mssqlbak.PAGE


def page(fid, pid, ptype=1, records=(), lsn=(1, 0, 0), auid=(0x100, 0x1234), prev=None, nxt=None,
         checksum=True, level=0):
    """An 8 KB page with the given records (bytes) in slots 0..n-1."""
    b = bytearray(PAGE)
    b[0] = 1
    b[1] = ptype
    b[3] = level
    index_id, obj_id = auid
    struct.pack_into('<HH', b, 4, 0x200 if checksum else 0, index_id)
    if prev:
        struct.pack_into('<IH', b, 8, prev[1], prev[0])
    if nxt:
        struct.pack_into('<IH', b, 0x10, nxt[1], nxt[0])
    struct.pack_into('<H', b, 0x16, len(records))
    struct.pack_into('<I', b, 0x18, obj_id)
    struct.pack_into('<IH', b, 0x20, pid, fid)
    struct.pack_into('<IIH', b, 0x28, *lsn)
    off = 96
    for i, r in enumerate(records):
        b[off:off + len(r)] = r
        struct.pack_into('<H', b, PAGE - 2 - 2 * i, off)
        off += len(r)
    struct.pack_into('<H', b, 0x1e, off)
    if checksum:
        struct.pack_into('<I', b, 0x3C, mssqlbak.page_checksum(bytes(b), 0))
    return bytes(b)


def record(fixed, ncols, nulls=(), var=(), complex_cols=(), status_extra=0):
    """FixedVar data record: fixed bytes (after the 4-byte header), null bitmap for `ncols`
    columns with 1-based bits `nulls` set, variable columns (bytes); indexes in complex_cols get
    the complex flag."""
    sa = 0x10 | (0x20 if var else 0) | status_extra
    fend = 4 + len(fixed)
    out = bytearray(struct.pack('<BBH', sa, 0, fend)) + fixed
    nb = bytearray((ncols + 7) // 8)
    for bit in nulls:
        nb[(bit - 1) // 8] |= 1 << ((bit - 1) % 8)
    out += struct.pack('<H', ncols) + nb
    if var:
        out += struct.pack('<H', len(var))
        pos = len(out) + 2 * len(var)
        ends = []
        for i, v in enumerate(var):
            pos += len(v)
            ends.append(pos | (0x8000 if i in complex_cols else 0))
        out += struct.pack('<%dH' % len(var), *ends)
        for v in var:
            out += v
    return bytes(out)


def blob_data(data, blob_id=1):
    """Blob fragment record of type DATA."""
    return struct.pack('<BBHQH', 0x08, 0, 14 + len(data), blob_id, 3) + data


def blob_internal(links, level=0, blob_id=1):
    """Blob fragment record of type INTERNAL: links = [(end offset, fid, pid, slot)]."""
    body = struct.pack('<HHH', 501, len(links), level)
    for end, fid, pid, slot in links:
        body += struct.pack('<QIHH', end, pid, fid, slot)
    return struct.pack('<BBHQH', 0x08, 0, 14 + len(body), blob_id, 2) + body


def inline_root(links, cid=4, level=0):
    """In-row LOB root (complex column): header 12 bytes + (size4, pid4, fid2, slot2) links."""
    out = struct.pack('<HBBII', cid, level, 0, 1, 0x1234)
    for size, fid, pid, slot in links:
        out += struct.pack('<IIHH', size, pid, fid, slot)
    return out


def mtf_block(tag, size=512):
    """A descriptor block with a valid MTF header checksum."""
    b = bytearray(size)
    b[0:4] = tag
    struct.pack_into('<H', b, 8, 52)
    words = struct.unpack_from('<25H', b, 0)
    x = 0
    for w in words:
        x ^= w
    struct.pack_into('<H', b, 50, x)
    return bytes(b)


def column(name, xtype, length, leaf_offset, null_bit, nullable=True, bit_pos=0, scale=0, prec=0):
    return mssqlbak.Column(name=name, colid=null_bit, xtype=xtype, utype=xtype, length=length, prec=prec,
                           scale=scale, collation_id=0, codepage='cp1252', nullable=nullable,
                           identity=False, computed=False, default_object=0, leaf_offset=leaf_offset,
                           null_bit=null_bit, bit_pos=bit_pos, default_absent=None)


def bare_database(buf):
    """A Database object over a synthetic page buffer (no MTF, no catalog)."""
    db = mssqlbak.Database.__new__(mssqlbak.Database)
    db.buf = buf
    db.store = mssqlbak.PageStore(buf)
    db.stats = __import__('collections').Counter()
    return db
