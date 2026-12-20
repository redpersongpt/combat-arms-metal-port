/*
 * engine/sys/mac/bink_shim/bink_decoder.h - a native Bink 1 decoder: the game's Game/MOVIES/X.bik
 * played directly by the native binkw32 (binkw32.cpp), no conversion step (WP-MEDIA, B27).
 *
 * Container: RAD's Bink 1 file ("BIK" + version b..k; the game's movies are all 'i'): header,
 * audio track table, frame index (keyframe flag in bit 0), per frame the audio packet of every
 * track then the video packet.
 * Video: all Bink 1 block types (skip, 16x16 scaled with its run/intra/fill/pattern/raw
 * sub-blocks, motion, run, residue, intra DCT, fill, inter DCT, pattern, raw), the bundles with
 * their Huffman trees, the alpha plane; YUV 4:2:0 -> 32-bit B,G,R,A (BT.601 video range).
 * Audio: Bink audio DCT and RDFT (band quantisers, run-length coded coefficients, the overlapped
 * transform), 16-bit PCM.
 * The constant tables (Huffman trees, scans, dequantisers, audio bands) are RAD's own, taken from
 * the game's binkw32.dll by gen_bink_tables.py (bink_tables.h).
 *
 * Plain C interface, the same shape as movie_mac.h's (the shim uses either).
 */
#ifndef LTMAC_BINK_DECODER_H
#define LTMAC_BINK_DECODER_H

#include <stddef.h>
#include <stdint.h>

#include "movie_mac.h"   /* LTMacMovieInfo */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct LTMacBink LTMacBink;

/* 1 when the file is a Bink 1 movie ("BIK" + a version this decoder knows). */
int ltmac_bink_probe(const char *path);
/* Opens a Bink 1 file (host path). NULL (and a message in err) when it is not one or is damaged.
 * info->codec is "BIK" + the version letter. */
LTMacBink *ltmac_bink_open(const char *path, LTMacMovieInfo *info, char *err, size_t errSize);
/* Decodes frame `index` (0-based) into dst: width x height pixels of 32-bit B,G,R,A, rows `pitch`
 * bytes apart (dst NULL: decode only). Forward is sequential decoding; another index decodes
 * from the last keyframe at or before it. Returns 1, or 0 (past the end, damaged frame: dst then
 * holds the last picture that decoded). */
int ltmac_bink_decode_frame(LTMacBink *b, uint32_t index, uint8_t *dst, size_t pitch);
/* The planes of the last decoded frame: 0 Y, 1 U (Cb), 2 V (Cr), 3 alpha (NULL without one).
 * width/height: the picture's size of that plane; stride: bytes between rows. */
const uint8_t *ltmac_bink_plane(LTMacBink *b, int plane, uint32_t *width, uint32_t *height, size_t *stride);
/* Frames whose video packet failed to decode so far (damaged data). */
uint32_t ltmac_bink_errors(LTMacBink *b);
/* 1 when frame `index` is a keyframe in the index. */
int ltmac_bink_is_keyframe(LTMacBink *b, uint32_t index);
/* The whole first sound track as interleaved float samples (-1..1), malloc'ed (the caller frees
 * it); NULL when there is none. frames: sample frames; reported (optional): the sample frames the
 * packets' headers announce (their decompressed byte counts / 2 / channels, summed). */
float *ltmac_bink_read_audio_float(LTMacBink *b, size_t *frames, size_t *reported);
/* The same as interleaved signed 16-bit PCM at info.audioRate with info.audioChannels channels. */
int16_t *ltmac_bink_read_audio(LTMacBink *b, size_t *frames);
void ltmac_bink_close(LTMacBink *b);
/* Tests: the largest error of the audio transforms (DCT, RDFT) against their formulas computed
 * directly, relative to the output's peak. */
double ltmac_bink_selftest_transforms(void);

#ifdef __cplusplus
}
#endif

#endif /* LTMAC_BINK_DECODER_H */
