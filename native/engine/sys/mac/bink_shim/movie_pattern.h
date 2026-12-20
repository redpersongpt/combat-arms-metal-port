// engine/sys/mac/bink_shim/movie_pattern.h - the synthetic test movie of the media tests
// (ca_movie_encode --synthetic, ca_movie_test): every frame carries its own number, so a decoded
// picture tells exactly which frame it is, plus colour patches that check the YCbCr -> BGRA path.
//
// Layout (I420, BT.601 video range, any size >= 192x96):
//   background      Y 40 (dark grey)
//   number strip    12 cells across, one cell high, at 1/8 of the height: cells 0..9 = bits 0..9 of
//                   the frame number (white Y 235 = 1, black Y 16 = 0), cell 10 white, cell 11 black
//   patches         red, green and blue (R'G'B' 255 primaries), each a cell wide, in the lower half
//   moving bar      a white column that moves 8 px a frame (gives the encoder real motion)
#ifndef LTMAC_MOVIE_PATTERN_H
#define LTMAC_MOVIE_PATTERN_H

#include <stdint.h>
#include <string.h>

namespace ltmac_pattern {

struct Cell { uint32_t x, y, w, h; };

inline uint32_t cell_size(uint32_t w) { uint32_t c = (w / 14) & ~15u; return c < 16 ? 16 : c; }

inline Cell bit_cell(uint32_t w, uint32_t h, int k)
{
    uint32_t c = cell_size(w), gap = (w - 12 * c) / 13;
    Cell r = { gap + (uint32_t)k * (c + gap), (h / 8) & ~15u, c, c };
    return r;
}

inline Cell patch(uint32_t w, uint32_t h, int k)   // 0 red, 1 green, 2 blue
{
    uint32_t c = cell_size(w), gap = (w - 12 * c) / 13;
    Cell r = { gap + (uint32_t)(2 * k) * (c + gap), (h * 5 / 8) & ~15u, c, c };
    return r;
}

// BT.601 video range Y, Cb, Cr of the R'G'B' primaries
const uint8_t kPatchYUV[3][3] = { { 81, 90, 240 }, { 145, 54, 34 }, { 41, 240, 110 } };

inline void fill(uint8_t *plane, uint32_t stride, Cell c, uint8_t v)
{
    for (uint32_t y = c.y; y < c.y + c.h; ++y)
        memset(plane + (size_t)y * stride + c.x, v, c.w);
}

// Frame `index` into tightly packed I420 planes (Y w x h, U/V (w+1)/2 x (h+1)/2).
inline void make_frame(uint32_t index, uint32_t w, uint32_t h, uint8_t *Y, uint8_t *U, uint8_t *V)
{
    uint32_t cw = (w + 1) / 2, ch = (h + 1) / 2;
    memset(Y, 40, (size_t)w * h);
    memset(U, 128, (size_t)cw * ch);
    memset(V, 128, (size_t)cw * ch);
    uint32_t bx = (index * 8) % w;
    for (uint32_t y = 0; y < h; ++y)
        memset(Y + (size_t)y * w + bx, 235, bx + 8 <= w ? 8 : w - bx);
    for (int k = 0; k < 12; ++k) {
        bool on = k < 10 ? ((index >> k) & 1) != 0 : k == 10;
        fill(Y, w, bit_cell(w, h, k), on ? 235 : 16);
    }
    for (int k = 0; k < 3; ++k) {
        Cell c = patch(w, h, k);
        fill(Y, w, c, kPatchYUV[k][0]);
        Cell cc = { c.x / 2, c.y / 2, c.w / 2, c.h / 2 };
        fill(U, cw, cc, kPatchYUV[k][1]);
        fill(V, cw, cc, kPatchYUV[k][2]);
    }
}

// The pixel at the centre of a cell of a decoded 32-bit B,G,R,A picture.
inline const uint8_t *centre(const uint8_t *bgra, size_t pitch, Cell c)
{
    return bgra + (size_t)(c.y + c.h / 2) * pitch + (size_t)(c.x + c.w / 2) * 4;
}

// The frame number a w x h picture shows, or -1 when the reference cells are not white/black.
// pixel(x, y) returns the B,G,R(,A) bytes of the picture's point (x, y) in movie coordinates
// (the picture may have been scaled and moved, as the engine draws it on the screen).
template <class PixelAt>
inline int read_index_at(uint32_t w, uint32_t h, PixelAt pixel)
{
    auto luma = [&](int k) {
        Cell c = bit_cell(w, h, k);
        const uint8_t *p = pixel(c.x + c.w / 2, c.y + c.h / 2);
        return (p[0] + p[1] + p[2]) / 3;
    };
    if (luma(10) < 200 || luma(11) > 50)
        return -1;
    int v = 0;
    for (int k = 0; k < 10; ++k)
        if (luma(k) > 128)
            v |= 1 << k;
    return v;
}

// The frame number a decoded picture (32-bit B,G,R,A, rows `pitch` bytes apart) shows, or -1.
inline int read_index(const uint8_t *bgra, uint32_t w, uint32_t h, size_t pitch)
{
    return read_index_at(w, h, [&](uint32_t x, uint32_t y) { return bgra + (size_t)y * pitch + (size_t)x * 4; });
}

// Do the patches decode to red, green and blue (within `tol` of 255/0)? rgb receives them (R,G,B).
inline bool check_patches(const uint8_t *bgra, uint32_t w, uint32_t h, size_t pitch, int tol, int rgb[3][3])
{
    bool ok = true;
    for (int k = 0; k < 3; ++k) {
        const uint8_t *p = centre(bgra, pitch, patch(w, h, k));
        rgb[k][0] = p[2]; rgb[k][1] = p[1]; rgb[k][2] = p[0];
        for (int c = 0; c < 3; ++c) {
            int want = c == k ? 255 : 0;
            int d = rgb[k][c] - want;
            if (d < -tol || d > tol)
                ok = false;
        }
    }
    return ok;
}

} // namespace ltmac_pattern

#endif
