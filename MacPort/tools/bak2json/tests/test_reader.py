"""Unit tests of the backup reader on synthetic pages (no .bak needed)."""

import datetime
import os
import struct
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import mssqlbak  # noqa: E402
import synth  # noqa: E402

PAGE = mssqlbak.PAGE


class ChecksumTest(unittest.TestCase):
    def test_roundtrip_and_corruption(self):
        p = bytearray(synth.page(1, 7, records=[b'\x10\x00\x08\x00abcd\x01\x00\x00']))
        stored = struct.unpack_from('<I', p, 0x3C)[0]
        self.assertEqual(mssqlbak.page_checksum(bytes(p), 0), stored)
        p[5000] ^= 1
        self.assertNotEqual(mssqlbak.page_checksum(bytes(p), 0), stored)

    def test_torn_bits_field_is_ignored(self):
        p = bytearray(synth.page(1, 7))
        a = mssqlbak.page_checksum(bytes(p), 0)
        p[0x3C:0x40] = b'\xff\xff\xff\xff'
        self.assertEqual(mssqlbak.page_checksum(bytes(p), 0), a)


class PageStoreTest(unittest.TestCase):
    def build(self):
        hdr = synth.page(1, 0, ptype=15)
        old = synth.page(1, 5, records=[b'old!'], lsn=(1, 0, 0))
        new = synth.page(1, 5, records=[b'new!'], lsn=(2, 0, 0))
        bad = bytearray(synth.page(1, 6, records=[b'xx']))
        bad[200] ^= 0xff                                   # checksum no longer matches
        # bytes inside a real page that look like a page header at a 512-byte boundary
        fake = synth.page(1, 9, checksum=False)[:512]
        inner = synth.page(1, 8, records=[b'y' * (1024 - 96) + fake + b'y'])
        return hdr + inner + new + bytes(bad) + old

    def test_selection(self):
        st = mssqlbak.PageStore(self.build())
        self.assertEqual(st.files, [1])
        self.assertEqual(sorted(st.pages), [(1, 0), (1, 5), (1, 8)])
        p = st.page(1, 5)
        self.assertEqual(p.lsn, (2, 0, 0))                  # higher LSN copy wins
        self.assertEqual(st.stats['duplicates'], 1)
        self.assertEqual(st.stats['rejected_bad_checksum'], 1)
        self.assertEqual(st.corrupt[0][:2], (1, 6))
        self.assertGreaterEqual(st.stats['rejected_inside_page'], 1)


class RecordTest(unittest.TestCase):
    def setUp(self):
        dt = datetime.datetime(2023, 10, 6, 12, 12, 31, 3000)    # .003 = 1 tick
        days = (dt.date() - datetime.date(1900, 1, 1)).days
        ticks = (dt.hour * 3600 + dt.minute * 60 + dt.second) * 300 + 1
        fixed = struct.pack('<ihB', -5, 300, 0b101) + struct.pack('<Ii', ticks, days) + \
            struct.pack('<d', 0.1) + struct.pack('<f', 2.5) + struct.pack('<q', 1 << 40)
        self.cols = [
            synth.column('i', 56, 4, 4, 1, nullable=False),
            synth.column('s', 52, 2, 8, 2),
            synth.column('b0', 104, 1, 10, 3, bit_pos=0),
            synth.column('b1', 104, 1, 10, 4, bit_pos=1),
            synth.column('b2', 104, 1, 10, 5, bit_pos=2),
            synth.column('dt', 61, 8, 11, 6),
            synth.column('f', 62, 8, 19, 7),
            synth.column('r', 59, 4, 27, 8),
            synth.column('big', 127, 8, 31, 9),
            synth.column('nv', 231, 100, -1, 10),
            synth.column('v', 167, 50, -2, 11),
            synth.column('nul', 231, 100, -3, 12),
            synth.column('empty_tail', 231, 100, -4, 13),
        ]
        rec = synth.record(fixed, 13, nulls=(12,), var=['Prêmio'.encode('utf-16le'), 'Ação'.encode('cp1252')])
        hdr = synth.page(1, 0, ptype=15)
        self.buf = hdr + synth.page(1, 3, records=[rec])
        self.db = synth.bare_database(self.buf)

    def test_decode(self):
        p = self.db.store.page(1, 3)
        so = struct.unpack_from('<H', self.buf, p.off + PAGE - 2)[0]
        rec = mssqlbak.parse_record(self.buf, p.off, so, p.off + p.free_data)
        row = self.db.decode_record(rec, self.cols)
        self.assertEqual(row[:5], [-5, 300, 1, 0, 1])
        self.assertEqual(row[5], '2023-10-06 12:12:31.003')
        self.assertEqual(row[6], 0.1)
        self.assertEqual(row[7].text, '2.5')
        self.assertEqual(row[8], 1 << 40)
        self.assertEqual(row[9], 'Prêmio')
        self.assertEqual(row[10], 'Ação')
        self.assertIsNone(row[11])                 # null bit set
        self.assertEqual(row[12], '')              # not stored, null bit clear: empty string

    def test_bad_var_offsets(self):
        rec = bytearray(synth.record(b'\0\0\0\0', 1, var=[b'abcd']))
        struct.pack_into('<H', rec, len(rec) - 4 - 2, 2)   # end offset before the data start
        buf = synth.page(1, 0, ptype=15) + synth.page(1, 3, records=[bytes(rec)])
        st = mssqlbak.PageStore(buf)
        p = st.page(1, 3)
        so = struct.unpack_from('<H', buf, p.off + PAGE - 2)[0]
        with self.assertRaises(mssqlbak.BakError):
            mssqlbak.parse_record(buf, p.off, so, p.off + p.free_data)


class LobTest(unittest.TestCase):
    def test_inline_root_internal_data(self):
        a, b, c = b'A' * 3000, b'B' * 3000, b'C' * 123
        text1 = synth.page(1, 20, ptype=3, records=[synth.blob_data(a), synth.blob_data(b)])
        text2 = synth.page(1, 21, ptype=3, records=[
            synth.blob_data(c),
            synth.blob_internal([(3000, 1, 20, 0), (6000, 1, 20, 1), (6123, 1, 21, 0)])])
        db = synth.bare_database(synth.page(1, 0, ptype=15) + text1 + text2)
        root = synth.inline_root([(6123, 1, 21, 1)], level=1)
        self.assertEqual(db.read_complex(root, 165), a + b + c)
        # a row-overflow pointer to one DATA fragment
        self.assertEqual(db.read_complex(synth.inline_root([(123, 1, 21, 0)], cid=2), 167), c)
        # a pointer that claims more data than the tree holds is an error
        with self.assertRaises(mssqlbak.BakError):
            db.read_complex(synth.inline_root([(9999, 1, 21, 0)], cid=2), 167)

    def test_text_pointer(self):
        text = synth.page(1, 30, ptype=3, records=[synth.blob_data(b'x' * 10)])
        db = synth.bare_database(synth.page(1, 0, ptype=15) + text)
        ptr = struct.pack('<Q', 0) + struct.pack('<IHH', 30, 1, 0)
        self.assertEqual(db.read_complex(ptr, 34), b'x' * 10)


class ValueTest(unittest.TestCase):
    def test_float32_shortest(self):
        for v in (0.1, 1.0, 2.5, 1 / 3, 1e-7, 123456.789, 0.048):
            f = mssqlbak.Float32(struct.unpack('<f', struct.pack('<f', v))[0])
            self.assertEqual(struct.pack('<f', float(f.text)), struct.pack('<f', f))
            if '.' in f.text and 'e' not in f.text and len(f.text) > 3:
                shorter = '%.*g' % (len(f.text.replace('.', '').lstrip('0')) - 1, f)
                self.assertNotEqual(struct.pack('<f', float(shorter)), struct.pack('<f', f))

    def test_datetime_ticks(self):
        raw = struct.pack('<Ii', 2, 0)
        self.assertEqual(mssqlbak.fmt_datetime(raw), '1900-01-01 00:00:00.007')
        raw = struct.pack('<Ii', 25919999, -1)
        self.assertEqual(mssqlbak.fmt_datetime(raw), '1899-12-31 23:59:59.997')

    def test_other_types(self):
        col = synth.column('x', 106, 9, 4, 1, scale=2, prec=10)
        self.assertEqual(mssqlbak.decode_value(col, b'\x01' + (12345).to_bytes(8, 'little')).text, '123.45')
        self.assertEqual(mssqlbak.decode_value(col, b'\x00' + (5).to_bytes(8, 'little')).text, '-0.05')
        money = synth.column('m', 60, 8, 4, 1)
        v = 123456789
        self.assertEqual(mssqlbak.decode_value(money, struct.pack('<iI', v >> 32, v & 0xffffffff)).text, '12345.6789')
        g = synth.column('g', 36, 16, 4, 1)
        import uuid
        u = uuid.UUID('b2b186b6-aa36-42bb-aae6-17c20c94dda9')
        self.assertEqual(mssqlbak.decode_value(g, u.bytes_le), str(u))
        d = synth.column('d', 40, 3, 4, 1)
        self.assertEqual(mssqlbak.decode_value(d, (738798).to_bytes(3, 'little')), '2023-10-06')
        sm = synth.column('sm', 58, 4, 4, 1)
        self.assertEqual(mssqlbak.decode_value(sm, struct.pack('<HH', 61, 1)), '1900-01-02 01:01:00')
        dto = synth.column('o', 43, 10, 4, 1, scale=7)
        # 2023-10-06 10:00:00 UTC, offset -03:00 -> local 07:00
        units = 10 * 3600 * 10 ** 7
        raw = units.to_bytes(5, 'little') + (738798).to_bytes(3, 'little') + struct.pack('<h', -180)
        self.assertEqual(mssqlbak.decode_value(dto, raw), '2023-10-06 07:00:00.0000000 -03:00')

    def test_unmapped_collation(self):
        # a varchar whose collation has no known code page is never decoded with a guessed one
        self.assertEqual(mssqlbak.COLLATION_CODEPAGES[872468488], 'cp1252')
        col = synth.column('v', 167, 10, 4, 1)
        col.collation_id, col.codepage = 53256, mssqlbak.COLLATION_CODEPAGES.get(53256)
        with self.assertRaisesRegex(mssqlbak.BakError, 'collation 53256'):
            mssqlbak.decode_value(col, b'abc', col.codepage)
        with self.assertRaises(mssqlbak.BakError):
            mssqlbak.decode_value(col, b'', col.codepage)        # '' is a value too
        n = synth.column('n', 231, 10, 4, 1)                      # nvarchar does not need a code page
        n.codepage = None
        self.assertEqual(mssqlbak.decode_value(n, 'Ação'.encode('utf-16le'), None), 'Ação')

    def test_definition_encoding(self):
        t, enc = mssqlbak.Database.decode_definition('CREATE PROCEDURE p -- Ação'.encode('cp1252'))
        self.assertEqual((t, enc), ('CREATE PROCEDURE p -- Ação', 'cp1252'))
        t, enc = mssqlbak.Database.decode_definition('CREATE PROCEDURE p -- 한글'.encode('utf-16le'))
        self.assertEqual((t, enc), ('CREATE PROCEDURE p -- 한글', 'utf-16le'))


class MtfTest(unittest.TestCase):
    def test_header_checksum(self):
        blk = bytearray(synth.mtf_block(b'TAPE'))
        self.assertTrue(mssqlbak.mtf_header_ok(bytes(blk), 0))
        blk[20] ^= 1
        self.assertFalse(mssqlbak.mtf_header_ok(bytes(blk), 0))

    def test_date(self):
        v = (((((2023 << 4 | 10) << 5 | 6) << 5 | 12) << 6 | 12) << 6) | 31
        self.assertEqual(mssqlbak.mtf_date(v.to_bytes(5, 'big')), '2023-10-06 12:12:31')

    def test_not_a_backup(self):
        with self.assertRaises(mssqlbak.BakError):
            mssqlbak.parse_mtf(b'\0' * 4096)


if __name__ == '__main__':
    unittest.main()
