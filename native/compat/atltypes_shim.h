/*
 * atltypes_shim.h - ATL CPoint / CSize / CRect (subset). Layout-compatible with POINT/SIZE/RECT
 * (all 32-bit LONG members), so they can be memcpy'd to/from file and network structures.
 */
#ifndef LTCOMPAT_ATLTYPES_SHIM_H
#define LTCOMPAT_ATLTYPES_SHIM_H

#include "ltcompat.h"

class CSize;
class CRect;

class CPoint : public tagPOINT {
public:
    CPoint() { x = 0; y = 0; }
    CPoint(int ix, int iy) { x = ix; y = iy; }
    CPoint(POINT p) { x = p.x; y = p.y; }
    CPoint(SIZE s) { x = s.cx; y = s.cy; }
    explicit CPoint(DWORD dw) { x = (SHORT)LOWORD(dw); y = (SHORT)HIWORD(dw); }
    void SetPoint(int ix, int iy) { x = ix; y = iy; }
    void Offset(int dx, int dy) { x += dx; y += dy; }
    void Offset(POINT p) { x += p.x; y += p.y; }
    bool operator==(POINT p) const { return x == p.x && y == p.y; }
    bool operator!=(POINT p) const { return !(*this == p); }
    void operator+=(POINT p) { x += p.x; y += p.y; }
    void operator-=(POINT p) { x -= p.x; y -= p.y; }
    CPoint operator+(POINT p) const { return CPoint(x + p.x, y + p.y); }
    CPoint operator-(POINT p) const { return CPoint(x - p.x, y - p.y); }
    CPoint operator-() const { return CPoint(-x, -y); }
};

class CSize : public tagSIZE {
public:
    CSize() { cx = 0; cy = 0; }
    CSize(int w, int h) { cx = w; cy = h; }
    CSize(SIZE s) { cx = s.cx; cy = s.cy; }
    CSize(POINT p) { cx = p.x; cy = p.y; }
    void SetSize(int w, int h) { cx = w; cy = h; }
    bool operator==(SIZE s) const { return cx == s.cx && cy == s.cy; }
    bool operator!=(SIZE s) const { return !(*this == s); }
    void operator+=(SIZE s) { cx += s.cx; cy += s.cy; }
    void operator-=(SIZE s) { cx -= s.cx; cy -= s.cy; }
    CSize operator+(SIZE s) const { return CSize(cx + s.cx, cy + s.cy); }
    CSize operator-(SIZE s) const { return CSize(cx - s.cx, cy - s.cy); }
};

class CRect : public tagRECT {
public:
    CRect() { left = top = right = bottom = 0; }
    CRect(int l, int t, int r, int b) { left = l; top = t; right = r; bottom = b; }
    CRect(const RECT &r) { left = r.left; top = r.top; right = r.right; bottom = r.bottom; }
    CRect(const RECT *r) { left = r->left; top = r->top; right = r->right; bottom = r->bottom; }
    CRect(POINT p, SIZE s) { left = p.x; top = p.y; right = p.x + s.cx; bottom = p.y + s.cy; }
    CRect(POINT tl, POINT br) { left = tl.x; top = tl.y; right = br.x; bottom = br.y; }

    operator RECT *() { return this; }
    operator const RECT *() const { return this; }

    int Width() const { return right - left; }
    int Height() const { return bottom - top; }
    CSize Size() const { return CSize(Width(), Height()); }
    CPoint &TopLeft() { return *reinterpret_cast<CPoint *>(&left); }
    CPoint &BottomRight() { return *reinterpret_cast<CPoint *>(&right); }
    const CPoint &TopLeft() const { return *reinterpret_cast<const CPoint *>(&left); }
    const CPoint &BottomRight() const { return *reinterpret_cast<const CPoint *>(&right); }
    CPoint CenterPoint() const { return CPoint((left + right) / 2, (top + bottom) / 2); }
    bool IsRectEmpty() const { return right <= left || bottom <= top; }
    bool IsRectNull() const { return left == 0 && top == 0 && right == 0 && bottom == 0; }
    bool PtInRect(POINT p) const { return p.x >= left && p.x < right && p.y >= top && p.y < bottom; }
    void SetRect(int l, int t, int r, int b) { left = l; top = t; right = r; bottom = b; }
    void SetRectEmpty() { left = top = right = bottom = 0; }
    void CopyRect(const RECT *r) { *static_cast<RECT *>(this) = *r; }
    bool EqualRect(const RECT *r) const { return left == r->left && top == r->top && right == r->right && bottom == r->bottom; }
    void InflateRect(int dx, int dy) { left -= dx; top -= dy; right += dx; bottom += dy; }
    void InflateRect(int l, int t, int r, int b) { left -= l; top -= t; right += r; bottom += b; }
    void DeflateRect(int dx, int dy) { InflateRect(-dx, -dy); }
    void DeflateRect(int l, int t, int r, int b) { InflateRect(-l, -t, -r, -b); }
    void OffsetRect(int dx, int dy) { left += dx; right += dx; top += dy; bottom += dy; }
    void OffsetRect(POINT p) { OffsetRect(p.x, p.y); }
    void MoveToXY(int x, int y) { OffsetRect(x - left, y - top); }
    void NormalizeRect()
    {
        if (left > right) { LONG t = left; left = right; right = t; }
        if (top > bottom) { LONG t = top; top = bottom; bottom = t; }
    }
    bool IntersectRect(const RECT *a, const RECT *b)
    {
        left = a->left > b->left ? a->left : b->left;
        top = a->top > b->top ? a->top : b->top;
        right = a->right < b->right ? a->right : b->right;
        bottom = a->bottom < b->bottom ? a->bottom : b->bottom;
        if (IsRectEmpty()) { SetRectEmpty(); return false; }
        return true;
    }
    bool UnionRect(const RECT *a, const RECT *b)
    {
        left = a->left < b->left ? a->left : b->left;
        top = a->top < b->top ? a->top : b->top;
        right = a->right > b->right ? a->right : b->right;
        bottom = a->bottom > b->bottom ? a->bottom : b->bottom;
        return !IsRectEmpty();
    }
    bool operator==(const RECT &r) const { return EqualRect(&r); }
    bool operator!=(const RECT &r) const { return !EqualRect(&r); }
    void operator+=(POINT p) { OffsetRect(p); }
    void operator-=(POINT p) { OffsetRect(-p.x, -p.y); }
    void operator&=(const RECT &r) { IntersectRect(this, &r); }
    void operator|=(const RECT &r) { UnionRect(this, &r); }
};

#endif /* LTCOMPAT_ATLTYPES_SHIM_H */
