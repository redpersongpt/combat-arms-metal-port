// engine/sys/mac/bink_shim/bink_decoder.cpp - the native Bink 1 decoder (bink_decoder.h).
//
// Bit order: Bink reads its bitstream least significant bit first (bit k of a packet is bit k&7
// of byte k>>3); Huffman codes are read the same way. Every video plane starts on a 32-bit
// boundary; version 'i' and later put a 32-bit word before the planes (and before the alpha
// plane). Planes: alpha (if any), Y, then the chroma planes - V before U from version 'h' on.
//
// Per plane, nine bundles of values (block types, 16x16 sub-block types, colours, patterns,
// motion x/y, intra/inter DC, run lengths) are read in chunks, one chunk per row of 8x8 blocks
// while the previous chunk is used up; each bundle has its own Huffman tree (16 fixed trees, the
// symbols permuted per bundle), colours use 16 more trees for their high nibble, chosen by the
// previous high nibble. DCT blocks: coefficients coded as bit planes over a quad-tree of the scan
// order, dequantised by RAD's tables (bink_tables.h) and put through Bink's 8x8 integer IDCT
// (an AAN factorisation, 11-bit constants, rows rounded by 8 bits). Pixel arithmetic of the
// IDCT/residue adds is modulo 256, as in Bink.
//
// Audio: blocks of frame_len coefficients per channel (DCT: each channel; RDFT: the channels
// interleaved in one transform), two floats for the first two coefficients, one quantiser per
// critical band, run-length coded widths; frame_len/16 samples overlap between blocks (linear
// cross-fade). Every block yields frame_len - overlap samples per channel.
#include "bink_decoder.h"
#include "bink_tables.h"

#include <Accelerate/Accelerate.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <vector>

namespace {

// ---- bit reader (LSB first) -----------------------------------------------------------------
struct BitReader
{
	const uint8_t *buf = nullptr;   // the packet, followed by at least 8 zero bytes
	size_t bytes = 0;
	size_t bits = 0;
	size_t pos = 0;

	void init(const uint8_t *b, size_t n) { buf = b; bytes = n; bits = n * 8; pos = 0; }
	ptrdiff_t left() const { return (ptrdiff_t)bits - (ptrdiff_t)pos; }
	uint64_t peek64() const
	{
		size_t byte = pos >> 3;
		if (byte >= bytes)
			return 0;
		uint64_t v;
		memcpy(&v, buf + byte, 8);
		return v >> (pos & 7);
	}
	uint32_t get(int n)
	{
		if (n <= 0)
			return 0;
		uint32_t v = (uint32_t)(peek64() & (n >= 32 ? 0xFFFFFFFFull : ((1ull << n) - 1)));
		pos += (size_t)n;
		return v;
	}
	uint32_t get1() { return get(1); }
	void skip(size_t n) { pos += n; }
	void align32() { if (pos & 31) pos += 32 - (pos & 31); }
};

// ---- the 16 Huffman trees ---------------------------------------------------------------------
struct VlcTable
{
	int maxbits;
	uint16_t entry[128];    // symbol | length << 8, indexed by the next maxbits bits
};
VlcTable g_vlc[16];

void init_vlc()
{
	static bool done = false;
	if (done)
		return;
	for (int t = 0; t < 16; ++t)
	{
		VlcTable &v = g_vlc[t];
		v.maxbits = bink_tree_lens[t][15];
		for (int i = 0; i < 16; ++i)
		{
			int len = bink_tree_lens[t][i];
			for (int f = 0; f < (1 << (v.maxbits - len)); ++f)
				v.entry[bink_tree_bits[t][i] | (f << len)] = (uint16_t)(i | len << 8);
		}
	}
	done = true;
}

struct Tree
{
	int vlc = 0;
	uint8_t syms[16];
};

inline int get_huff(BitReader &gb, const Tree &t)
{
	const VlcTable &v = g_vlc[t.vlc];
	uint16_t e = v.entry[gb.peek64() & ((1u << v.maxbits) - 1)];
	gb.pos += e >> 8;
	return t.syms[e & 0xFF];
}

void merge(BitReader &gb, uint8_t *dst, const uint8_t *src, int size)
{
	const uint8_t *src2 = src + size;
	int size2 = size;
	do
	{
		if (!gb.get1())
		{
			*dst++ = *src++;
			size--;
		}
		else
		{
			*dst++ = *src2++;
			size2--;
		}
	} while (size && size2);
	while (size--)
		*dst++ = *src++;
	while (size2--)
		*dst++ = *src2++;
}

bool read_tree(BitReader &gb, Tree &tree)
{
	uint8_t tmp1[16] = { 0 }, tmp2[16], *in = tmp1, *out = tmp2;
	if (gb.left() < 4)
		return false;
	tree.vlc = (int)gb.get(4);
	if (!tree.vlc)
	{
		for (int i = 0; i < 16; ++i)
			tree.syms[i] = (uint8_t)i;
		return true;
	}
	if (gb.get1())
	{
		int len = (int)gb.get(3);
		for (int i = 0; i <= len; ++i)
		{
			tree.syms[i] = (uint8_t)gb.get(4);
			tmp1[tree.syms[i]] = 1;
		}
		for (int i = 0; i < 16 && len < 16 - 1; ++i)
			if (!tmp1[i])
				tree.syms[++len] = (uint8_t)i;
	}
	else
	{
		int len = (int)gb.get(2);
		for (int i = 0; i < 16; ++i)
			in[i] = (uint8_t)i;
		for (int i = 0; i <= len; ++i)
		{
			int size = 1 << i;
			for (int t = 0; t < 16; t += size << 1)
				merge(gb, out + t, in + t, size);
			uint8_t *x = in; in = out; out = x;
		}
		memcpy(tree.syms, in, 16);
	}
	return true;
}

// ---- video --------------------------------------------------------------------------------------
enum Sources
{
	SRC_BLOCK_TYPES = 0, SRC_SUB_BLOCK_TYPES, SRC_COLORS, SRC_PATTERN, SRC_X_OFF, SRC_Y_OFF,
	SRC_INTRA_DC, SRC_INTER_DC, SRC_RUN, NB_SRC
};

enum BlockTypes
{
	SKIP_BLOCK = 0, SCALED_BLOCK, MOTION_BLOCK, RUN_BLOCK, RESIDUE_BLOCK, INTRA_BLOCK, FILL_BLOCK,
	INTER_BLOCK, PATTERN_BLOCK, RAW_BLOCK
};

const uint8_t kRleLens[4] = { 4, 8, 12, 32 };
const int DC_START_BITS = 11;

struct Bundle
{
	int len = 0;            // bits of a chunk's entry count
	Tree tree;
	std::vector<uint8_t> store;
	uint8_t *data = nullptr, *data_end = nullptr;
	uint8_t *cur_dec = nullptr;     // not yet decoded part (NULL: the plane's data is complete)
	uint8_t *cur_ptr = nullptr;     // next value to use
};

inline int av_log2(unsigned v) { return v ? 31 - __builtin_clz(v) : 0; }

struct Plane
{
	int width = 0, height = 0;      // picture size of the plane
	int bw = 0, bh = 0;             // 8x8 blocks
	int stride = 0, rows = 0;       // buffer (whole 16x16 blocks)
	size_t offset = 0;              // in a frame buffer
};

struct Video
{
	char version = 'i';
	int width = 0, height = 0;
	bool hasAlpha = false, swapPlanes = false;
	Bundle bundle[NB_SRC];
	Tree colHigh[16];
	int colLastval = 0;
	Plane plane[4];
	std::vector<uint8_t> buf[2];
	int cur = -1;                   // buffer holding the last decoded frame (-1: none)
	size_t frameBytes = 0;

	bool init(int w, int h, uint32_t flags, char ver)
	{
		init_vlc();
		version = ver;
		width = w;
		height = h;
		hasAlpha = (flags & 0x00100000) != 0;
		swapPlanes = ver >= 'h';
		size_t off = 0;
		for (int p = 0; p < 4; ++p)
		{
			bool chroma = p == 1 || p == 2;
			Plane &pl = plane[p];
			pl.width = w >> (chroma ? 1 : 0);
			pl.height = h >> (chroma ? 1 : 0);
			pl.bw = chroma ? (w + 15) >> 4 : (w + 7) >> 3;
			pl.bh = chroma ? (h + 15) >> 4 : (h + 7) >> 3;
			pl.stride = ((pl.bw + 1) & ~1) * 8;
			pl.rows = ((pl.bh + 1) & ~1) * 8;
			pl.offset = off;
			if (p < 3 || hasAlpha)
				off += (size_t)pl.stride * pl.rows;
		}
		frameBytes = off;
		buf[0].assign(frameBytes, 0);
		buf[1].assign(frameBytes, 0);
		int blocks = ((w + 7) >> 3) * ((h + 7) >> 3);
		for (Bundle &b : bundle)
		{
			b.store.assign((size_t)blocks * 64 + 64, 0);
			b.data = b.store.data();
			b.data_end = b.data + (size_t)blocks * 64;
		}
		return true;
	}

	void init_lengths(int w, int bw)
	{
		w = (w + 7) & ~7;
		bundle[SRC_BLOCK_TYPES].len = av_log2((unsigned)(w >> 3) + 511) + 1;
		bundle[SRC_SUB_BLOCK_TYPES].len = av_log2((unsigned)(w >> 4) + 511) + 1;
		bundle[SRC_COLORS].len = av_log2((unsigned)bw * 64 + 511) + 1;
		bundle[SRC_INTRA_DC].len = bundle[SRC_INTER_DC].len = bundle[SRC_X_OFF].len =
			bundle[SRC_Y_OFF].len = av_log2((unsigned)(w >> 3) + 511) + 1;
		bundle[SRC_PATTERN].len = av_log2((unsigned)(bw << 3) + 511) + 1;
		bundle[SRC_RUN].len = av_log2((unsigned)bw * 48 + 511) + 1;
	}

	bool read_bundle(BitReader &gb, int n)
	{
		if (n == SRC_COLORS)
		{
			for (int i = 0; i < 16; ++i)
				if (!read_tree(gb, colHigh[i]))
					return false;
			colLastval = 0;
		}
		if (n != SRC_INTRA_DC && n != SRC_INTER_DC)
			if (!read_tree(gb, bundle[n].tree))
				return false;
		bundle[n].cur_dec = bundle[n].cur_ptr = bundle[n].data;
		return true;
	}

	// a new chunk is read only when the previous one is used up; a count of 0 ends the plane's data.
	// Returns -1 (nothing to read), 0 (error) or the chunk's count.
	static int check_read(BitReader &gb, Bundle &b)
	{
		if (!b.cur_dec || b.cur_dec > b.cur_ptr)
			return -1;
		int t = (int)gb.get(b.len);
		if (!t)
		{
			b.cur_dec = nullptr;
			return -1;
		}
		return t;
	}

	bool read_runs(BitReader &gb, Bundle &b)
	{
		int t = check_read(gb, b);
		if (t < 0)
			return true;
		uint8_t *dec_end = b.cur_dec + t;
		if (dec_end > b.data_end || gb.left() < 1)
			return false;
		if (gb.get1())
		{
			int v = (int)gb.get(4);
			memset(b.cur_dec, v, (size_t)t);
			b.cur_dec += t;
		}
		else
		{
			while (b.cur_dec < dec_end)
				*b.cur_dec++ = (uint8_t)get_huff(gb, b.tree);
		}
		return true;
	}

	bool read_motion_values(BitReader &gb, Bundle &b)
	{
		int t = check_read(gb, b);
		if (t < 0)
			return true;
		uint8_t *dec_end = b.cur_dec + t;
		if (dec_end > b.data_end || gb.left() < 1)
			return false;
		if (gb.get1())
		{
			int v = (int)gb.get(4);
			if (v)
			{
				int sign = -(int)gb.get1();
				v = (v ^ sign) - sign;
			}
			memset(b.cur_dec, v, (size_t)t);
			b.cur_dec += t;
		}
		else
		{
			while (b.cur_dec < dec_end)
			{
				int v = get_huff(gb, b.tree);
				if (v)
				{
					int sign = -(int)gb.get1();
					v = (v ^ sign) - sign;
				}
				*b.cur_dec++ = (uint8_t)v;
			}
		}
		return true;
	}

	bool read_block_types(BitReader &gb, Bundle &b)
	{
		int t = check_read(gb, b);
		if (t < 0)
			return true;
		uint8_t *dec_end = b.cur_dec + t;
		if (dec_end > b.data_end || gb.left() < 1)
			return false;
		if (gb.get1())
		{
			int v = (int)gb.get(4);
			memset(b.cur_dec, v, (size_t)t);
			b.cur_dec += t;
		}
		else
		{
			int last = 0;
			do
			{
				int v = get_huff(gb, b.tree);
				if (v < 12)
				{
					last = v;
					*b.cur_dec++ = (uint8_t)v;
				}
				else
				{
					int run = kRleLens[v - 12];
					if (dec_end - b.cur_dec < run)
						return false;
					memset(b.cur_dec, last, (size_t)run);
					b.cur_dec += run;
				}
			} while (b.cur_dec < dec_end);
		}
		return true;
	}

	bool read_patterns(BitReader &gb, Bundle &b)
	{
		int t = check_read(gb, b);
		if (t < 0)
			return true;
		uint8_t *dec_end = b.cur_dec + t;
		if (dec_end > b.data_end)
			return false;
		while (b.cur_dec < dec_end)
		{
			int v = get_huff(gb, b.tree);
			v |= get_huff(gb, b.tree) << 4;
			*b.cur_dec++ = (uint8_t)v;
		}
		return true;
	}

	bool read_colors(BitReader &gb, Bundle &b)
	{
		int t = check_read(gb, b);
		if (t < 0)
			return true;
		uint8_t *dec_end = b.cur_dec + t;
		if (dec_end > b.data_end || gb.left() < 1)
			return false;
		auto one = [&]() {
			colLastval = get_huff(gb, colHigh[colLastval]);
			int v = get_huff(gb, b.tree);
			v = (colLastval << 4) | v;
			if (version < 'i')
			{
				int sign = ((int8_t)v) >> 7;
				v = ((v & 0x7F) ^ sign) - sign;
				v += 0x80;
			}
			return (uint8_t)v;
		};
		if (gb.get1())
		{
			uint8_t v = one();
			memset(b.cur_dec, v, (size_t)t);
			b.cur_dec += t;
		}
		else
		{
			while (b.cur_dec < dec_end)
				*b.cur_dec++ = one();
		}
		return true;
	}

	bool read_dcs(BitReader &gb, Bundle &b, int start_bits, int has_sign)
	{
		int16_t *dst = (int16_t *)(void *)b.cur_dec;
		int16_t *dst_end = (int16_t *)(void *)b.data_end;
		int len = check_read(gb, b);
		if (len < 0)
			return true;
		int v = (int)gb.get(start_bits - has_sign);
		if (v && has_sign)
		{
			int sign = -(int)gb.get1();
			v = (v ^ sign) - sign;
		}
		if (dst_end - dst < 1)
			return false;
		*dst++ = (int16_t)v;
		len--;
		for (int i = 0; i < len; i += 8)
		{
			int len2 = len - i < 8 ? len - i : 8;
			if (dst_end - dst < len2)
				return false;
			int bsize = (int)gb.get(4);
			if (bsize)
			{
				for (int j = 0; j < len2; ++j)
				{
					int v2 = (int)gb.get(bsize);
					if (v2)
					{
						int sign = -(int)gb.get1();
						v2 = (v2 ^ sign) - sign;
					}
					v += v2;
					*dst++ = (int16_t)v;
					if (v < -32768 || v > 32767)
						return false;
				}
			}
			else
			{
				for (int j = 0; j < len2; ++j)
					*dst++ = (int16_t)v;
			}
		}
		b.cur_dec = (uint8_t *)dst;
		return true;
	}

	// next value of a bundle (byte, signed byte for motion, 16 bits for DCs); 0 past its data
	inline int get_value(int n)
	{
		Bundle &b = bundle[n];
		if (n < SRC_X_OFF || n == SRC_RUN)
			return b.cur_ptr < b.data_end ? *b.cur_ptr++ : 0;
		if (n == SRC_X_OFF || n == SRC_Y_OFF)
			return b.cur_ptr < b.data_end ? (int8_t)*b.cur_ptr++ : 0;
		if (b.cur_ptr + 2 > b.data_end)
			return 0;
		int16_t r;
		memcpy(&r, b.cur_ptr, 2);
		b.cur_ptr += 2;
		return r;
	}

	// DCT coefficients: bit planes over the quad-tree of the scan order. Returns the quantiser
	// (0..15) or -1.
	static int read_dct_coeffs(BitReader &gb, int32_t block[64], const uint8_t *scan, int *coef_count_, int coef_idx[64])
	{
		int coef_list[128];
		int mode_list[128];
		int list_start = 64, list_end = 64;
		int coef_count = 0;
		if (gb.left() < 4)
			return -1;
		coef_list[list_end] = 4;  mode_list[list_end++] = 0;
		coef_list[list_end] = 24; mode_list[list_end++] = 0;
		coef_list[list_end] = 44; mode_list[list_end++] = 0;
		coef_list[list_end] = 1;  mode_list[list_end++] = 3;
		coef_list[list_end] = 2;  mode_list[list_end++] = 3;
		coef_list[list_end] = 3;  mode_list[list_end++] = 3;

		for (int bits = (int)gb.get(4) - 1; bits >= 0; bits--)
		{
			int list_pos = list_start;
			while (list_pos < list_end)
			{
				if (!(mode_list[list_pos] | coef_list[list_pos]) || !gb.get1())
				{
					list_pos++;
					continue;
				}
				int ccoef = coef_list[list_pos];
				int mode = mode_list[list_pos];
				switch (mode)
				{
				case 0:
				case 2:
					if (mode == 0)
					{
						coef_list[list_pos] = ccoef + 4;
						mode_list[list_pos] = 1;
					}
					else
					{
						coef_list[list_pos] = 0;
						mode_list[list_pos++] = 0;
					}
					for (int i = 0; i < 4; i++, ccoef++)
					{
						if (gb.get1())
						{
							if (list_start <= 0)
								return -1;
							coef_list[--list_start] = ccoef;
							mode_list[list_start] = 3;
						}
						else
						{
							int t;
							if (!bits)
								t = 1 - (int)(gb.get1() << 1);
							else
							{
								t = (int)(gb.get(bits) | 1u << bits);
								int sign = -(int)gb.get1();
								t = (t ^ sign) - sign;
							}
							if (ccoef > 63 || coef_count >= 64)
								return -1;
							block[scan[ccoef]] = t;
							coef_idx[coef_count++] = ccoef;
						}
					}
					break;
				case 1:
					mode_list[list_pos] = 2;
					for (int i = 0; i < 3; i++)
					{
						ccoef += 4;
						if (list_end >= 128)
							return -1;
						coef_list[list_end] = ccoef;
						mode_list[list_end++] = 2;
					}
					break;
				case 3:
				{
					int t;
					if (!bits)
						t = 1 - (int)(gb.get1() << 1);
					else
					{
						t = (int)(gb.get(bits) | 1u << bits);
						int sign = -(int)gb.get1();
						t = (t ^ sign) - sign;
					}
					if (ccoef > 63 || coef_count >= 64)
						return -1;
					block[scan[ccoef]] = t;
					coef_idx[coef_count++] = ccoef;
					coef_list[list_pos] = 0;
					mode_list[list_pos++] = 0;
					break;
				}
				}
			}
		}
		*coef_count_ = coef_count;
		return (int)gb.get(4);
	}

	// residue of a motion block: bit planes of differences (at most masks_count of them)
	static bool read_residue(BitReader &gb, int16_t block[64], int masks_count)
	{
		int coef_list[128];
		int mode_list[128];
		int list_start = 64, list_end = 64;
		int nz_coeff[64];
		int nz_coeff_count = 0;

		coef_list[list_end] = 4;  mode_list[list_end++] = 0;
		coef_list[list_end] = 24; mode_list[list_end++] = 0;
		coef_list[list_end] = 44; mode_list[list_end++] = 0;
		coef_list[list_end] = 0;  mode_list[list_end++] = 2;

		for (int mask = 1 << gb.get(3); mask; mask >>= 1)
		{
			for (int i = 0; i < nz_coeff_count; i++)
			{
				if (!gb.get1())
					continue;
				if (block[nz_coeff[i]] < 0)
					block[nz_coeff[i]] -= mask;
				else
					block[nz_coeff[i]] += mask;
				masks_count--;
				if (masks_count < 0)
					return true;
			}
			int list_pos = list_start;
			while (list_pos < list_end)
			{
				if (!(coef_list[list_pos] | mode_list[list_pos]) || !gb.get1())
				{
					list_pos++;
					continue;
				}
				int ccoef = coef_list[list_pos];
				int mode = mode_list[list_pos];
				switch (mode)
				{
				case 0:
				case 2:
					if (mode == 0)
					{
						coef_list[list_pos] = ccoef + 4;
						mode_list[list_pos] = 1;
					}
					else
					{
						coef_list[list_pos] = 0;
						mode_list[list_pos++] = 0;
					}
					for (int i = 0; i < 4; i++, ccoef++)
					{
						if (gb.get1())
						{
							if (list_start <= 0)
								return false;
							coef_list[--list_start] = ccoef;
							mode_list[list_start] = 3;
						}
						else
						{
							if (ccoef > 63 || nz_coeff_count >= 64)
								return false;
							nz_coeff[nz_coeff_count++] = bink_scan[ccoef];
							int sign = -(int)gb.get1();
							block[bink_scan[ccoef]] = (int16_t)((mask ^ sign) - sign);
							masks_count--;
							if (masks_count < 0)
								return true;
						}
					}
					break;
				case 1:
					mode_list[list_pos] = 2;
					for (int i = 0; i < 3; i++)
					{
						ccoef += 4;
						if (list_end >= 128)
							return false;
						coef_list[list_end] = ccoef;
						mode_list[list_end++] = 2;
					}
					break;
				case 3:
				{
					if (ccoef > 63 || nz_coeff_count >= 64)
						return false;
					nz_coeff[nz_coeff_count++] = bink_scan[ccoef];
					int sign = -(int)gb.get1();
					block[bink_scan[ccoef]] = (int16_t)((mask ^ sign) - sign);
					coef_list[list_pos] = 0;
					mode_list[list_pos++] = 0;
					masks_count--;
					if (masks_count < 0)
						return true;
					break;
				}
				}
			}
		}
		return true;
	}

	// raster-order tables (RAD's layout): coefficient idx sits at raster position scan[idx]
	static void unquantize(int32_t block[64], const uint32_t quant[64], int coef_count, const int coef_idx[64])
	{
		block[0] = (int32_t)((uint32_t)block[0] * quant[0]) >> 11;
		for (int i = 0; i < coef_count; i++)
		{
			int p = bink_scan[coef_idx[i]];
			block[p] = (int32_t)((uint32_t)block[p] * quant[p]) >> 11;
		}
	}

	bool decode_plane(BitReader &gb, int pi, bool chroma, uint8_t *frame, const uint8_t *last);
	bool decode(const uint8_t *pkt, size_t size);
};

// ---- Bink's IDCT ------------------------------------------------------------------------------
const int A1 = 2896;    // (1/sqrt(2)) << 12
const int A2 = 2217;
const int A3 = 3784;
const int A4 = -5352;

#define BINK_IDCT(dest, s0, s1, s2, s3, s4, s5, s6, s7, d0, d1, d2, d3, d4, d5, d6, d7, munge, src) { \
	const int a0 = (src)[s0] + (src)[s4]; \
	const int a1 = (src)[s0] - (src)[s4]; \
	const int a2 = (src)[s2] + (src)[s6]; \
	const int a3 = (A1 * ((src)[s2] - (src)[s6])) >> 11; \
	const int a4 = (src)[s5] + (src)[s3]; \
	const int a5 = (src)[s5] - (src)[s3]; \
	const int a6 = (src)[s1] + (src)[s7]; \
	const int a7 = (src)[s1] - (src)[s7]; \
	const int b0 = a4 + a6; \
	const int b1 = (A3 * (a5 + a7)) >> 11; \
	const int b2 = ((A4 * a5) >> 11) - b0 + b1; \
	const int b3 = (A1 * (a6 - a4) >> 11) - b2; \
	const int b4 = ((A2 * a7) >> 11) + b3 - b1; \
	(dest)[d0] = munge(a0 + a2 + b0); \
	(dest)[d1] = munge(a1 + a3 - a2 + b2); \
	(dest)[d2] = munge(a1 - a3 + a2 + b3); \
	(dest)[d3] = munge(a0 - a2 - b4); \
	(dest)[d4] = munge(a0 - a2 + b4); \
	(dest)[d5] = munge(a1 - a3 + a2 - b3); \
	(dest)[d6] = munge(a1 + a3 - a2 - b2); \
	(dest)[d7] = munge(a0 + a2 - b0); \
}
#define MUNGE_NONE(x) (x)
#define MUNGE_ROW(x) (((x) + 0x7F) >> 8)
#define MUNGE_ROW8(x) ((uint8_t)(((x) + 0x7F) >> 8))

inline void idct_col(int *dest, const int32_t *src)
{
	if ((src[8] | src[16] | src[24] | src[32] | src[40] | src[48] | src[56]) == 0)
		dest[0] = dest[8] = dest[16] = dest[24] = dest[32] = dest[40] = dest[48] = dest[56] = src[0];
	else
		BINK_IDCT(dest, 0, 8, 16, 24, 32, 40, 48, 56, 0, 8, 16, 24, 32, 40, 48, 56, MUNGE_NONE, src)
}

void idct_put(uint8_t *dest, int stride, const int32_t *block)
{
	int temp[64];
	for (int i = 0; i < 8; i++)
		idct_col(&temp[i], &block[i]);
	for (int i = 0; i < 8; i++)
	{
		uint8_t *d = dest + i * stride;
		const int *s = &temp[8 * i];
		BINK_IDCT(d, 0, 1, 2, 3, 4, 5, 6, 7, 0, 1, 2, 3, 4, 5, 6, 7, MUNGE_ROW8, s)
	}
}

void idct_add(uint8_t *dest, int stride, int32_t *block)
{
	int temp[64];
	for (int i = 0; i < 8; i++)
		idct_col(&temp[i], &block[i]);
	for (int i = 0; i < 8; i++)
	{
		int32_t *d = &block[8 * i];
		const int *s = &temp[8 * i];
		BINK_IDCT(d, 0, 1, 2, 3, 4, 5, 6, 7, 0, 1, 2, 3, 4, 5, 6, 7, MUNGE_ROW, s)
	}
	for (int i = 0; i < 8; i++, dest += stride, block += 8)
		for (int j = 0; j < 8; j++)
			dest[j] = (uint8_t)(dest[j] + block[j]);
}

inline void put_pixels8(uint8_t *dst, const uint8_t *src, int stride)
{
	for (int i = 0; i < 8; i++)
		memcpy(dst + i * stride, src + i * stride, 8);
}

inline void fill_block(uint8_t *dst, int v, int stride, int size)
{
	for (int i = 0; i < size; i++)
		memset(dst + i * stride, v, (size_t)size);
}

// 8x8 -> 16x16, every pixel doubled
inline void scale_block(const uint8_t src[64], uint8_t *dst, int stride)
{
	for (int j = 0; j < 8; j++, src += 8, dst += 2 * stride)
	{
		uint8_t *d1 = dst, *d2 = dst + stride;
		for (int i = 0; i < 8; i++)
			d1[2 * i] = d1[2 * i + 1] = d2[2 * i] = d2[2 * i + 1] = src[i];
	}
}

inline void add_pixels8(uint8_t *dst, const int16_t *block, int stride)
{
	for (int i = 0; i < 8; i++, dst += stride, block += 8)
		for (int j = 0; j < 8; j++)
			dst[j] = (uint8_t)(dst[j] + block[j]);
}

bool Video::decode_plane(BitReader &gb, int pi, bool chroma, uint8_t *frame, const uint8_t *last)
{
	const Plane &pl = plane[pi];
	const int stride = pl.stride;
	const int bw = pl.bw, bh = pl.bh;
	uint8_t *base = frame + pl.offset;
	const uint8_t *pbase = (last ? last : frame) + pl.offset;
	int32_t dctblock[64];
	int16_t block[64];
	uint8_t ublock[64];
	int coef_idx[64];
	int coef_count = 0;
	int coordmap[64];

	if (version == 'k' && gb.get1())
	{
		int fill = (int)gb.get(8);
		for (int i = 0; i < pl.height; i++)
			memset(base + (size_t)i * stride, fill, (size_t)pl.width);
		gb.align32();
		return true;
	}

	init_lengths(pl.width > 8 ? pl.width : 8, bw);
	for (int i = 0; i < NB_SRC; i++)
		if (!read_bundle(gb, i))
			return false;

	const uint8_t *ref_start = pbase;
	const uint8_t *ref_end = pbase + ((size_t)(bw - 1) + (size_t)stride * (bh - 1)) * 8;
	for (int i = 0; i < 64; i++)
		coordmap[i] = (i & 7) + (i >> 3) * stride;

	for (int by = 0; by < bh; by++)
	{
		if (!read_block_types(gb, bundle[SRC_BLOCK_TYPES]) ||
			!read_block_types(gb, bundle[SRC_SUB_BLOCK_TYPES]) ||
			!read_colors(gb, bundle[SRC_COLORS]) ||
			!read_patterns(gb, bundle[SRC_PATTERN]) ||
			!read_motion_values(gb, bundle[SRC_X_OFF]) ||
			!read_motion_values(gb, bundle[SRC_Y_OFF]) ||
			!read_dcs(gb, bundle[SRC_INTRA_DC], DC_START_BITS, 0) ||
			!read_dcs(gb, bundle[SRC_INTER_DC], DC_START_BITS, 1) ||
			!read_runs(gb, bundle[SRC_RUN]))
			return false;
		if (gb.left() < 0)
			return false;

		uint8_t *dst = base + (size_t)8 * by * stride;
		const uint8_t *prev = pbase + (size_t)8 * by * stride;
		for (int bx = 0; bx < bw; bx++, dst += 8, prev += 8)
		{
			int blk = get_value(SRC_BLOCK_TYPES);
			// a 16x16 block on an odd row/column: part of one already decoded
			if (((by & 1) || (bx & 1)) && blk == SCALED_BLOCK)
			{
				bx++;
				dst += 8;
				prev += 8;
				continue;
			}
			switch (blk)
			{
			case SKIP_BLOCK:
				put_pixels8(dst, prev, stride);
				break;
			case SCALED_BLOCK:
			{
				blk = get_value(SRC_SUB_BLOCK_TYPES);
				switch (blk)
				{
				case RUN_BLOCK:
				{
					if (gb.left() < 4)
						return false;
					const uint8_t *scan = bink_patterns[gb.get(4)];
					int i = 0;
					do
					{
						int run = get_value(SRC_RUN) + 1;
						i += run;
						if (i > 64)
							return false;
						if (gb.get1())
						{
							int v = get_value(SRC_COLORS);
							for (int j = 0; j < run; j++)
								ublock[*scan++] = (uint8_t)v;
						}
						else
						{
							for (int j = 0; j < run; j++)
								ublock[*scan++] = (uint8_t)get_value(SRC_COLORS);
						}
					} while (i < 63);
					if (i == 63)
						ublock[*scan++] = (uint8_t)get_value(SRC_COLORS);
					break;
				}
				case INTRA_BLOCK:
				{
					memset(dctblock, 0, sizeof(dctblock));
					dctblock[0] = get_value(SRC_INTRA_DC);
					int q = read_dct_coeffs(gb, dctblock, bink_scan, &coef_count, coef_idx);
					if (q < 0)
						return false;
					unquantize(dctblock, bink_intra_quant[q], coef_count, coef_idx);
					idct_put(ublock, 8, dctblock);
					break;
				}
				case FILL_BLOCK:
					fill_block(dst, get_value(SRC_COLORS), stride, 16);
					break;
				case PATTERN_BLOCK:
				{
					int col[2];
					for (int i = 0; i < 2; i++)
						col[i] = get_value(SRC_COLORS);
					for (int j = 0; j < 8; j++)
					{
						int v = get_value(SRC_PATTERN);
						for (int i = 0; i < 8; i++, v >>= 1)
							ublock[i + j * 8] = (uint8_t)col[v & 1];
					}
					break;
				}
				case RAW_BLOCK:
					for (int j = 0; j < 8; j++)
						for (int i = 0; i < 8; i++)
							ublock[i + j * 8] = (uint8_t)get_value(SRC_COLORS);
					break;
				default:
					return false;
				}
				if (blk != FILL_BLOCK)
					scale_block(ublock, dst, stride);
				bx++;
				dst += 8;
				prev += 8;
				break;
			}
			case MOTION_BLOCK:
			{
				int xoff = get_value(SRC_X_OFF);
				int yoff = get_value(SRC_Y_OFF);
				const uint8_t *ref = prev + xoff + (ptrdiff_t)yoff * stride;
				if (ref < ref_start || ref > ref_end)
					return false;
				put_pixels8(dst, ref, stride);
				break;
			}
			case RUN_BLOCK:
			{
				const uint8_t *scan = bink_patterns[gb.get(4)];
				int i = 0;
				do
				{
					int run = get_value(SRC_RUN) + 1;
					i += run;
					if (i > 64)
						return false;
					if (gb.get1())
					{
						int v = get_value(SRC_COLORS);
						for (int j = 0; j < run; j++, scan++)
							dst[coordmap[*scan]] = (uint8_t)v;
					}
					else
					{
						for (int j = 0; j < run; j++, scan++)
							dst[coordmap[*scan]] = (uint8_t)get_value(SRC_COLORS);
					}
				} while (i < 63);
				if (i == 63)
					dst[coordmap[*scan++]] = (uint8_t)get_value(SRC_COLORS);
				break;
			}
			case RESIDUE_BLOCK:
			{
				int xoff = get_value(SRC_X_OFF);
				int yoff = get_value(SRC_Y_OFF);
				const uint8_t *ref = prev + xoff + (ptrdiff_t)yoff * stride;
				if (ref < ref_start || ref > ref_end)
					return false;
				put_pixels8(dst, ref, stride);
				memset(block, 0, sizeof(block));
				int v = (int)gb.get(7);
				if (!read_residue(gb, block, v))
					return false;
				add_pixels8(dst, block, stride);
				break;
			}
			case INTRA_BLOCK:
			{
				memset(dctblock, 0, sizeof(dctblock));
				dctblock[0] = get_value(SRC_INTRA_DC);
				int q = read_dct_coeffs(gb, dctblock, bink_scan, &coef_count, coef_idx);
				if (q < 0)
					return false;
				unquantize(dctblock, bink_intra_quant[q], coef_count, coef_idx);
				idct_put(dst, stride, dctblock);
				break;
			}
			case FILL_BLOCK:
				fill_block(dst, get_value(SRC_COLORS), stride, 8);
				break;
			case INTER_BLOCK:
			{
				int xoff = get_value(SRC_X_OFF);
				int yoff = get_value(SRC_Y_OFF);
				const uint8_t *ref = prev + xoff + (ptrdiff_t)yoff * stride;
				if (ref < ref_start || ref > ref_end)
					return false;
				put_pixels8(dst, ref, stride);
				memset(dctblock, 0, sizeof(dctblock));
				dctblock[0] = get_value(SRC_INTER_DC);
				int q = read_dct_coeffs(gb, dctblock, bink_scan, &coef_count, coef_idx);
				if (q < 0)
					return false;
				unquantize(dctblock, bink_inter_quant[q], coef_count, coef_idx);
				idct_add(dst, stride, dctblock);
				break;
			}
			case PATTERN_BLOCK:
			{
				int col[2];
				for (int i = 0; i < 2; i++)
					col[i] = get_value(SRC_COLORS);
				for (int i = 0; i < 8; i++)
				{
					int v = get_value(SRC_PATTERN);
					for (int j = 0; j < 8; j++, v >>= 1)
						dst[i * stride + j] = (uint8_t)col[v & 1];
				}
				break;
			}
			case RAW_BLOCK:
			{
				Bundle &c = bundle[SRC_COLORS];
				if (c.cur_ptr + 64 > c.data_end)
					return false;
				for (int i = 0; i < 8; i++)
					memcpy(dst + i * stride, c.cur_ptr + i * 8, 8);
				c.cur_ptr += 64;
				break;
			}
			default:
				return false;
			}
		}
	}
	gb.align32();   // the next plane starts on a 32-bit boundary
	return true;
}

bool Video::decode(const uint8_t *pkt, size_t size)
{
	BitReader gb;
	gb.init(pkt, size);
	int next = cur < 0 ? 0 : 1 - cur;
	uint8_t *frame = buf[next].data();
	const uint8_t *last = cur < 0 ? nullptr : buf[cur].data();
	if (last)
		memcpy(frame, last, frameBytes);    // planes a short packet leaves out keep the last picture
	if (hasAlpha)
	{
		if (version >= 'i')
			gb.skip(32);
		if (!decode_plane(gb, 3, false, frame, last))
			return false;
	}
	if (version >= 'i')
		gb.skip(32);
	for (int p = 0; p < 3; p++)
	{
		int pi = (!p || !swapPlanes) ? p : (p ^ 3);
		if (!decode_plane(gb, pi, p != 0, frame, last))
			return false;
		if ((size_t)gb.pos >= gb.bits)
			break;
	}
	cur = next;
	return true;
}

// ---- audio --------------------------------------------------------------------------------------
struct Audio
{
	int channels = 0;           // of the track
	int sampleRate = 0;
	bool dct = true;
	int tchannels = 0;          // per transform (DCT: the track's; RDFT: 1, interleaved)
	int frameLen = 0, overlapLen = 0;
	int numBands = 0;
	unsigned bands[26];
	float root = 0;
	float quantTable[96];
	std::vector<float> previous[2];
	bool first = true;
	vDSP_DFT_Setup dctSetup = nullptr;
	vDSP_DFT_Setup dftSetup = nullptr;
	std::vector<float> coeffs[2], tmp, tmpr, tmpi, outr, outi;

	~Audio()
	{
		if (dctSetup)
			vDSP_DFT_DestroySetup(dctSetup);
		if (dftSetup)
			vDSP_DFT_DestroySetup(dftSetup);
	}

	bool init(int rate, int chans, bool useDct)
	{
		sampleRate = rate;
		channels = chans;
		dct = useDct;
		if (chans < 1 || chans > 2 || rate <= 0)
			return false;
		int frame_len_bits = rate < 22050 ? 9 : rate < 44100 ? 10 : 11;
		int srate = rate;
		if (!dct)
		{
			srate *= chans;
			tchannels = 1;
			frame_len_bits += av_log2((unsigned)chans);
		}
		else
			tchannels = chans;
		frameLen = 1 << frame_len_bits;
		overlapLen = frameLen / 16;
		int half = (srate + 1) / 2;
		root = dct ? (float)(frameLen / (sqrt((double)frameLen) * 32768.0))
			: (float)(2.0 / (sqrt((double)frameLen) * 32768.0));
		for (int i = 0; i < 96; i++)
			quantTable[i] = expf((float)i * 0.15289164787221953823f) * root;   // 0.0664 / log10(e)
		for (numBands = 1; numBands < 25; numBands++)
			if (half <= bink_audio_freqs[numBands - 1])
				break;
		bands[0] = 2;
		for (int i = 1; i < numBands; i++)
			bands[i] = (unsigned)(((long long)bink_audio_freqs[i - 1] * frameLen / half) & ~1LL);
		bands[numBands] = (unsigned)frameLen;
		for (int c = 0; c < 2; c++)
		{
			previous[c].assign((size_t)overlapLen, 0.0f);
			coeffs[c].assign((size_t)frameLen + 2, 0.0f);
		}
		tmp.assign((size_t)frameLen, 0.0f);
		tmpr.assign((size_t)frameLen / 2, 0.0f);
		tmpi.assign((size_t)frameLen / 2, 0.0f);
		outr.assign((size_t)frameLen / 2, 0.0f);
		outi.assign((size_t)frameLen / 2, 0.0f);
		if (dct)
			dctSetup = vDSP_DCT_CreateSetup(NULL, (vDSP_Length)frameLen, vDSP_DCT_III);
		else
			dftSetup = vDSP_DFT_zrop_CreateSetup(NULL, (vDSP_Length)frameLen, vDSP_DFT_INVERSE);
		return dct ? dctSetup != nullptr : dftSetup != nullptr;
	}

	static float get_float(BitReader &gb)
	{
		int power = (int)gb.get(5);
		float f = ldexpf((float)gb.get(23), power - 23);
		if (gb.get1())
			f = -f;
		return f;
	}

	// One block of every channel: appends frameLen - overlapLen samples per channel (interleaved).
	bool decode_block(BitReader &gb, std::vector<float> &out)
	{
		float quant[25];
		if (dct)
			gb.skip(2);
		for (int ch = 0; ch < tchannels; ch++)
		{
			float *c = coeffs[ch].data();
			if (gb.left() < 58)
				return false;
			c[0] = get_float(gb) * root;
			c[1] = get_float(gb) * root;
			if (gb.left() < numBands * 8)
				return false;
			for (int i = 0; i < numBands; i++)
			{
				int value = (int)gb.get(8);
				quant[i] = quantTable[value < 95 ? value : 95];
			}
			int k = 0;
			float q = quant[0];
			int i = 2;
			while (i < frameLen)
			{
				int j;
				if (gb.get1())
					j = i + bink_audio_rle[gb.get(4)] * 8;
				else
					j = i + 8;
				if (j > frameLen)
					j = frameLen;
				int width = (int)gb.get(4);
				if (width == 0)
				{
					memset(c + i, 0, (size_t)(j - i) * sizeof(float));
					i = j;
					while (bands[k] < (unsigned)i)
						q = quant[k++];
				}
				else
				{
					while (i < j)
					{
						if (bands[k] == (unsigned)i)
							q = quant[k++];
						int coeff = (int)gb.get(width);
						if (coeff)
							c[i] = gb.get1() ? -q * (float)coeff : q * (float)coeff;
						else
							c[i] = 0.0f;
						i++;
					}
				}
				if (gb.left() < 0)
					return false;
			}
			transform(c);
		}

		// overlap with the previous block's tail (linear cross-fade over overlapLen samples)
		for (int ch = 0; ch < tchannels; ch++)
		{
			float *c = coeffs[ch].data();
			int count = overlapLen * tchannels;
			if (!first)
			{
				int j = ch;
				for (int i = 0; i < overlapLen; i++, j += tchannels)
					c[i] = (previous[ch][(size_t)i] * (float)(count - j) + c[i] * (float)j) / (float)count;
			}
			memcpy(previous[ch].data(), c + frameLen - overlapLen, (size_t)overlapLen * sizeof(float));
		}
		first = false;

		int n = frameLen - overlapLen;
		size_t at = out.size();
		out.resize(at + (size_t)n * tchannels);
		float *o = out.data() + at;
		for (int i = 0; i < n; i++)
			for (int ch = 0; ch < tchannels; ch++)
				*o++ = coeffs[ch][(size_t)i];
		return true;
	}

	// in place: frameLen coefficients -> frameLen samples
	void transform(float *c)
	{
		const int n = frameLen;
		if (dct)
		{
			// y[k] = (X0 + sum_{j>=1} X[j] cos(pi j (k + 1/2) / n)) / n (vDSP's DCT-III: Out[k] =
			// In[0]/2 + sum In[j] cos(...)). Level: the decoded movies peak at 0.48..0.82 of full
			// scale, as 16-bit sources do (FFmpeg 8.1's binkaudio_dct gives the same waveform, within
			// 4e-5, at twice this level: peaks up to 1.64, beyond what a 16-bit source can hold)
			c[0] *= 2.0f;
			vDSP_DCT_Execute(dctSetup, c, tmp.data());
			float s = 1.0f / (float)n;
			vDSP_vsmul(tmp.data(), 1, &s, c, 1, (vDSP_Length)n);
		}
		else
		{
			// inverse real DFT of the packed spectrum (c[0] DC, c[1] Nyquist, then re/im pairs):
			// x[m] = 0.25 * (X0 + XN/2 (-1)^m) + 0.5 * sum_{k=1}^{n/2-1} (Re X_k cos(2 pi k m / n) +
			// Im X_k sin(2 pi k m / n)); vDSP's inverse zrop: x[m] = sum_k Z_k e^{+2 pi i k m / n}
			// over the full spectrum, with the same packing: Z_k = conj(X_k). The level is half of
			// FFmpeg's, as for DCT above (no movie of the game uses RDFT: not checked on data)
			int h = n / 2;
			tmpr[0] = c[0];
			tmpi[0] = c[1];
			for (int k = 1; k < h; k++)
			{
				tmpr[(size_t)k] = c[2 * k];
				tmpi[(size_t)k] = -c[2 * k + 1];
			}
			vDSP_DFT_Execute(dftSetup, tmpr.data(), tmpi.data(), outr.data(), outi.data());
			for (int m = 0; m < h; m++)
			{
				c[2 * m] = outr[(size_t)m] * 0.25f;
				c[2 * m + 1] = outi[(size_t)m] * 0.25f;
			}
		}
	}
};

} // namespace

// ================================================================================================
struct LTMacBink
{
	int fd = -1;
	const uint8_t *map = nullptr;
	size_t mapSize = 0;
	LTMacMovieInfo info;
	char version = 'i';
	uint32_t frames = 0;
	uint32_t videoFlags = 0;
	uint32_t numTracks = 0;
	uint16_t trackRate = 0, trackFlags = 0;
	std::vector<uint32_t> offsets;      // frames + 1 (bit 0: keyframe)
	Video video;
	int64_t decoded = -1;               // index of the frame in video (-1: none)
	bool lastOk = false;
	uint32_t errors = 0;
	std::vector<uint8_t> pkt;           // the video packet, zero-padded
	std::vector<uint8_t> rgbaLast;
};

namespace {

void seterr(char *err, size_t n, const char *fmt, const char *a)
{
	if (err && n)
		snprintf(err, n, fmt, a);
}

inline uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
inline uint16_t rd16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }

bool known_version(const uint8_t *h)
{
	return h[0] == 'B' && h[1] == 'I' && h[2] == 'K' && h[3] >= 'b' && h[3] <= 'k';
}

// the frame's bytes [begin, end) in the file
bool frame_span(LTMacBink *b, uint32_t i, size_t &begin, size_t &end)
{
	begin = b->offsets[i] & ~1u;
	end = b->offsets[i + 1] & ~1u;
	return begin >= 44 && end > begin && end <= b->mapSize;
}

// the video packet of frame i (after the audio packets)
bool video_packet(LTMacBink *b, uint32_t i, const uint8_t *&p, size_t &n)
{
	size_t begin, end;
	if (!frame_span(b, i, begin, end))
		return false;
	size_t at = begin;
	for (uint32_t t = 0; t < b->numTracks; t++)
	{
		if (at + 4 > end)
			return false;
		uint32_t sz = rd32(b->map + at);
		at += 4;
		if (sz > end - at)
			return false;
		at += sz;
	}
	p = b->map + at;
	n = end - at;
	return true;
}

bool decode_index(LTMacBink *b, uint32_t i)
{
	const uint8_t *p;
	size_t n;
	if (!video_packet(b, i, p, n))
		return false;
	b->pkt.assign(p, p + n);
	b->pkt.resize(n + 16, 0);
	return b->video.decode(b->pkt.data(), n);
}

void to_bgra(LTMacBink *b, uint8_t *dst, size_t pitch)
{
	const Video &v = b->video;
	const uint8_t *frame = v.buf[v.cur].data();
	const Plane &py = v.plane[0], &pu = v.plane[1], &pv = v.plane[2], &pa = v.plane[3];
	static int tY[256], tRV[256], tGU[256], tGV[256], tBU[256];
	static bool tables = false;
	if (!tables)
	{
		// BT.601 video range: 255/219 for Y, 255/224 * Kr/Kb terms for chroma (16.16)
		for (int i = 0; i < 256; i++)
		{
			tY[i] = (int)lround(1.164383 * 65536.0 * (i - 16));
			tRV[i] = (int)lround(1.596027 * 65536.0 * (i - 128));
			tGU[i] = (int)lround(0.391762 * 65536.0 * (i - 128));
			tGV[i] = (int)lround(0.812968 * 65536.0 * (i - 128));
			tBU[i] = (int)lround(2.017232 * 65536.0 * (i - 128));
		}
		tables = true;
	}
	auto clip = [](int x) -> uint8_t { x = (x + 32768) >> 16; return (uint8_t)(x < 0 ? 0 : x > 255 ? 255 : x); };
	for (int y = 0; y < v.height; y++)
	{
		const uint8_t *Y = frame + py.offset + (size_t)y * py.stride;
		const uint8_t *U = frame + pu.offset + (size_t)(y >> 1) * pu.stride;
		const uint8_t *V = frame + pv.offset + (size_t)(y >> 1) * pv.stride;
		const uint8_t *A = v.hasAlpha ? frame + pa.offset + (size_t)y * pa.stride : nullptr;
		uint8_t *d = dst + (size_t)y * pitch;
		for (int x = 0; x < v.width; x++, d += 4)
		{
			int yy = tY[Y[x]];
			int u = U[x >> 1], vv = V[x >> 1];
			d[0] = clip(yy + tBU[u]);
			d[1] = clip(yy - tGU[u] - tGV[vv]);
			d[2] = clip(yy + tRV[vv]);
			d[3] = A ? A[x] : 0xFF;
		}
	}
}

} // namespace

extern "C" int ltmac_bink_probe(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return 0;
	uint8_t h[4];
	bool ok = fread(h, 1, 4, f) == 4 && known_version(h);
	fclose(f);
	return ok ? 1 : 0;
}

extern "C" LTMacBink *ltmac_bink_open(const char *path, LTMacMovieInfo *info, char *err, size_t errSize)
{
	int fd = open(path, O_RDONLY);
	if (fd < 0)
	{
		seterr(err, errSize, "%s: cannot open", path);
		return nullptr;
	}
	struct stat st;
	if (fstat(fd, &st) != 0 || st.st_size < 48)
	{
		close(fd);
		seterr(err, errSize, "%s: not a Bink movie (too small)", path);
		return nullptr;
	}
	size_t size = (size_t)st.st_size;
	void *m = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
	if (m == MAP_FAILED)
	{
		close(fd);
		seterr(err, errSize, "%s: cannot map", path);
		return nullptr;
	}
	LTMacBink *b = new LTMacBink();
	b->fd = fd;
	b->map = (const uint8_t *)m;
	b->mapSize = size;
	const uint8_t *h = b->map;
	auto fail = [&](const char *why) -> LTMacBink * {
		if (err && errSize)
			snprintf(err, errSize, "%s: %s", path, why);
		ltmac_bink_close(b);
		return nullptr;
	};
	if (!known_version(h))
		return fail("not a Bink 1 movie");
	b->version = (char)h[3];
	b->frames = rd32(h + 8);
	uint32_t width = rd32(h + 20), height = rd32(h + 24);
	uint32_t rateNum = rd32(h + 28), rateDiv = rd32(h + 32);
	b->videoFlags = rd32(h + 36);
	b->numTracks = rd32(h + 40);
	if (b->version < 'f')
		return fail("Bink versions before 'f' are not supported");
	if (!b->frames || b->frames > 1000000 || !width || !height || width > 7680 || height > 4800 || !rateNum || !rateDiv)
		return fail("bad Bink header");
	if (b->numTracks > 256)
		return fail("bad Bink audio track count");
	size_t at = 44;
	if (b->numTracks)
	{
		if (at + 12 * (size_t)b->numTracks > size)
			return fail("truncated Bink header");
		at += 4 * (size_t)b->numTracks;                 // per track: largest decoded packet
		b->trackRate = rd16(h + at);                    // per track: rate, flags
		b->trackFlags = rd16(h + at + 2);
		at += 4 * (size_t)b->numTracks;
		at += 4 * (size_t)b->numTracks;                 // per track: id
	}
	if (at + 4 * ((size_t)b->frames + 1) > size)
		return fail("truncated Bink frame index");
	b->offsets.resize((size_t)b->frames + 1);
	for (uint32_t i = 0; i <= b->frames; i++)
		b->offsets[i] = rd32(h + at + 4 * (size_t)i);
	// the last entry is the end of the file (RAD writes it; the header's size + 8 otherwise)
	uint32_t fileEnd = rd32(h + 4) + 8;
	if ((b->offsets[b->frames] & ~1u) <= (b->offsets[b->frames - 1] & ~1u) || (b->offsets[b->frames] & ~1u) > size)
		b->offsets[b->frames] = fileEnd <= size ? fileEnd : (uint32_t)size;
	for (uint32_t i = 0; i < b->frames; i++)
	{
		size_t s0, s1;
		if (!frame_span(b, i, s0, s1))
			return fail("bad Bink frame index");
	}
	b->video.init((int)width, (int)height, b->videoFlags, b->version);

	memset(&b->info, 0, sizeof(b->info));
	b->info.width = width;
	b->info.height = height;
	b->info.frames = b->frames;
	b->info.rateNum = rateNum;
	b->info.rateDiv = rateDiv;
	b->info.audioTracks = b->numTracks;
	if (b->numTracks)
	{
		b->info.audioRate = b->trackRate;
		b->info.audioChannels = (b->trackFlags & 0x2000) ? 2 : 1;
	}
	snprintf(b->info.codec, sizeof(b->info.codec), "BIK%c", b->version);
	if (info)
		*info = b->info;
	return b;
}

extern "C" int ltmac_bink_decode_frame(LTMacBink *b, uint32_t index, uint8_t *dst, size_t pitch)
{
	if (!b || index >= b->frames)
		return 0;
	if (b->decoded != (int64_t)index)
	{
		// from the last keyframe at or before index, unless going on from the current frame is shorter
		uint32_t start = index;
		while (start > 0 && !(b->offsets[start] & 1))
			start--;
		if (b->decoded >= 0 && (int64_t)index > b->decoded && (int64_t)start <= b->decoded + 1)
			start = (uint32_t)(b->decoded + 1);
		b->lastOk = true;
		for (uint32_t i = start; i <= index; i++)
		{
			if (!decode_index(b, i))
			{
				b->errors++;
				b->lastOk = false;
			}
			b->decoded = i;
		}
	}
	if (b->video.cur < 0)
		return 0;
	if (dst)
		to_bgra(b, dst, pitch);
	return b->lastOk ? 1 : 0;
}

extern "C" const uint8_t *ltmac_bink_plane(LTMacBink *b, int plane, uint32_t *width, uint32_t *height, size_t *stride)
{
	if (!b || plane < 0 || plane > 3 || b->video.cur < 0 || (plane == 3 && !b->video.hasAlpha))
		return nullptr;
	const Plane &p = b->video.plane[plane];
	if (width) *width = (uint32_t)p.width;
	if (height) *height = (uint32_t)p.height;
	if (stride) *stride = (size_t)p.stride;
	return b->video.buf[b->video.cur].data() + p.offset;
}

extern "C" uint32_t ltmac_bink_errors(LTMacBink *b) { return b ? b->errors : 0; }

extern "C" int ltmac_bink_is_keyframe(LTMacBink *b, uint32_t index)
{
	return b && index < b->frames && (b->offsets[index] & 1) ? 1 : 0;
}

extern "C" float *ltmac_bink_read_audio_float(LTMacBink *b, size_t *frames, size_t *reported)
{
	if (frames)
		*frames = 0;
	if (reported)
		*reported = 0;
	if (!b || !b->numTracks || !b->info.audioRate)
		return nullptr;
	Audio a;
	if (!a.init((int)b->info.audioRate, (int)b->info.audioChannels, (b->trackFlags & 0x1000) != 0))
		return nullptr;
	std::vector<float> out;
	std::vector<uint8_t> buf;
	uint64_t reportedBytes = 0;
	for (uint32_t i = 0; i < b->frames; i++)
	{
		size_t begin, end;
		if (!frame_span(b, i, begin, end) || begin + 4 > end)
			continue;
		uint32_t sz = rd32(b->map + begin);
		if (sz < 4 || sz > end - begin - 4)
			continue;
		const uint8_t *p = b->map + begin + 4;
		reportedBytes += rd32(p);
		buf.assign(p, p + sz);
		buf.resize(sz + 16, 0);
		BitReader gb;
		gb.init(buf.data(), sz);
		gb.skip(32);    // the decompressed size
		while (gb.left() > 0)
		{
			if (!a.decode_block(gb, out))
				break;
			gb.align32();
		}
	}
	size_t ch = b->info.audioChannels;
	if (reported)
		*reported = (size_t)(reportedBytes / (2 * ch));
	if (out.empty())
		return nullptr;
	float *r = (float *)malloc(out.size() * sizeof(float));
	if (!r)
		return nullptr;
	memcpy(r, out.data(), out.size() * sizeof(float));
	if (frames)
		*frames = out.size() / ch;
	return r;
}

extern "C" int16_t *ltmac_bink_read_audio(LTMacBink *b, size_t *frames)
{
	size_t n = 0;
	float *f = ltmac_bink_read_audio_float(b, &n, nullptr);
	if (frames)
		*frames = 0;
	if (!f)
		return nullptr;
	size_t total = n * b->info.audioChannels;
	int16_t *s = (int16_t *)malloc(total * sizeof(int16_t) + 2);
	if (!s)
	{
		free(f);
		return nullptr;
	}
	for (size_t i = 0; i < total; i++)
	{
		long v = lrintf(f[i] * 32768.0f);
		s[i] = (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
	}
	free(f);
	if (frames)
		*frames = n;
	return s;
}

// The audio transforms against their formulas, computed directly (double precision) on
// pseudo-random coefficients: DCT at 44.1 kHz (n = 2048), RDFT at 44.1 kHz stereo (n = 4096).
extern "C" double ltmac_bink_selftest_transforms(void)
{
	double worst = 0;
	for (int variant = 0; variant < 2; variant++)
	{
		Audio a;
		if (!a.init(44100, 2, variant == 0))
			return 1e9;
		const int n = a.frameLen;
		std::vector<float> c((size_t)n + 2);
		std::vector<double> x((size_t)n);
		uint32_t seed = 12345;
		for (int i = 0; i < n; i++)
		{
			seed = seed * 1664525u + 1013904223u;
			c[(size_t)i] = (float)((int)(seed >> 9) - (1 << 22)) / (float)(1 << 22);
			x[(size_t)i] = c[(size_t)i];
		}
		std::vector<double> ref((size_t)n);
		for (int m = 0; m < n; m++)
		{
			double y = 0;
			if (variant == 0)
			{
				y = x[0];
				for (int j = 1; j < n; j++)
					y += x[(size_t)j] * cos(M_PI * j * (m + 0.5) / n);
				y /= n;
			}
			else
			{
				y = 0.25 * (x[0] + x[1] * ((m & 1) ? -1.0 : 1.0));
				for (int k = 1; k < n / 2; k++)
				{
					double t = 2.0 * M_PI * (double)k * m / n;
					y += 0.5 * (x[(size_t)(2 * k)] * cos(t) + x[(size_t)(2 * k + 1)] * sin(t));
				}
			}
			ref[(size_t)m] = y;
		}
		a.transform(c.data());
		double peak = 0, err = 0;
		for (int m = 0; m < n; m++)
		{
			peak = fmax(peak, fabs(ref[(size_t)m]));
			err = fmax(err, fabs(ref[(size_t)m] - c[(size_t)m]));
		}
		worst = fmax(worst, err / (peak > 0 ? peak : 1));
	}
	return worst;
}

extern "C" void ltmac_bink_close(LTMacBink *b)
{
	if (!b)
		return;
	if (b->map)
		munmap((void *)b->map, b->mapSize);
	if (b->fd >= 0)
		close(b->fd);
	delete b;
}
