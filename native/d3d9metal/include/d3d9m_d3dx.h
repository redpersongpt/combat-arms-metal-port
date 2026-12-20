// d3d9m_d3dx.h - header-only replacement for the D3DX math subset used by render_a / render_b
// (D3DXMATRIX, D3DXVECTOR2/3/4 and the matrix/vector helpers below).  Same conventions as D3DX:
// left-handed, row vectors (v' = v * M), translation in _41.._43.
//
// The rest of D3DX (effects, shader assembly, texture loading/saving) is declared in
// d3d9m_d3dx9.h, included at the end of this header.
#ifndef D3D9M_D3DX_H
#define D3D9M_D3DX_H

#include <cmath>
#include <cstring>

#include "d3d9m_types.h"

#define D3DX_PI ((FLOAT)3.141592654f)
#define D3DXToRadian(degree) ((degree) * (D3DX_PI / 180.0f))
#define D3DXToDegree(radian) ((radian) * (180.0f / D3DX_PI))

struct D3DXVECTOR2 {
    FLOAT x, y;
    D3DXVECTOR2() = default;
    D3DXVECTOR2(FLOAT x_, FLOAT y_) : x(x_), y(y_) {}
};

struct D3DXVECTOR3 : public D3DVECTOR {
    D3DXVECTOR3() = default;
    D3DXVECTOR3(FLOAT x_, FLOAT y_, FLOAT z_) { x = x_; y = y_; z = z_; }
    D3DXVECTOR3(const D3DVECTOR& v) { x = v.x; y = v.y; z = v.z; }
    operator FLOAT*() { return &x; }
    operator const FLOAT*() const { return &x; }
    D3DXVECTOR3 operator+(const D3DXVECTOR3& o) const { return D3DXVECTOR3(x + o.x, y + o.y, z + o.z); }
    D3DXVECTOR3 operator-(const D3DXVECTOR3& o) const { return D3DXVECTOR3(x - o.x, y - o.y, z - o.z); }
    D3DXVECTOR3 operator*(FLOAT s) const { return D3DXVECTOR3(x * s, y * s, z * s); }
    D3DXVECTOR3& operator+=(const D3DXVECTOR3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    D3DXVECTOR3& operator-=(const D3DXVECTOR3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
};

struct D3DXVECTOR4 {
    FLOAT x, y, z, w;
    D3DXVECTOR4() = default;
    D3DXVECTOR4(FLOAT x_, FLOAT y_, FLOAT z_, FLOAT w_) : x(x_), y(y_), z(z_), w(w_) {}
    operator FLOAT*() { return &x; }
    operator const FLOAT*() const { return &x; }
};

struct D3DXMATRIX : public D3DMATRIX {
    D3DXMATRIX() = default;
    D3DXMATRIX(const D3DMATRIX& m) : D3DMATRIX(m) {}
    explicit D3DXMATRIX(const FLOAT* f) { memcpy(&_11, f, sizeof(D3DMATRIX)); }
    D3DXMATRIX(FLOAT f11, FLOAT f12, FLOAT f13, FLOAT f14, FLOAT f21, FLOAT f22, FLOAT f23, FLOAT f24, FLOAT f31,
               FLOAT f32, FLOAT f33, FLOAT f34, FLOAT f41, FLOAT f42, FLOAT f43, FLOAT f44) {
        _11 = f11; _12 = f12; _13 = f13; _14 = f14;
        _21 = f21; _22 = f22; _23 = f23; _24 = f24;
        _31 = f31; _32 = f32; _33 = f33; _34 = f34;
        _41 = f41; _42 = f42; _43 = f43; _44 = f44;
    }
    FLOAT& operator()(UINT r, UINT c) { return m[r][c]; }
    FLOAT operator()(UINT r, UINT c) const { return m[r][c]; }
    operator FLOAT*() { return &_11; }
    operator const FLOAT*() const { return &_11; }
    D3DXMATRIX operator*(const D3DXMATRIX& b) const {
        D3DXMATRIX r;
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++)
                r.m[i][j] = m[i][0] * b.m[0][j] + m[i][1] * b.m[1][j] + m[i][2] * b.m[2][j] + m[i][3] * b.m[3][j];
        return r;
    }
    D3DXMATRIX& operator*=(const D3DXMATRIX& b) { *this = *this * b; return *this; }
    bool operator==(const D3DXMATRIX& o) const { return memcmp(&_11, &o._11, sizeof(D3DMATRIX)) == 0; }
    bool operator!=(const D3DXMATRIX& o) const { return !(*this == o); }
};

typedef D3DXMATRIX* LPD3DXMATRIX;

inline D3DXMATRIX* D3DXMatrixIdentity(D3DXMATRIX* o) {
    memset(o, 0, sizeof(D3DMATRIX));
    o->_11 = o->_22 = o->_33 = o->_44 = 1.0f;
    return o;
}
inline D3D9M_BOOL D3DXMatrixIsIdentity(const D3DXMATRIX* m) {
    D3DXMATRIX i;
    D3DXMatrixIdentity(&i);
    return *m == i;
}
inline D3DXMATRIX* D3DXMatrixMultiply(D3DXMATRIX* o, const D3DXMATRIX* a, const D3DXMATRIX* b) {
    *o = *a * *b;   // safe when o aliases a or b
    return o;
}
inline D3DXMATRIX* D3DXMatrixTranspose(D3DXMATRIX* o, const D3DXMATRIX* a) {
    D3DXMATRIX t;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) t.m[i][j] = a->m[j][i];
    *o = t;
    return o;
}
inline D3DXMATRIX* D3DXMatrixTranslation(D3DXMATRIX* o, FLOAT x, FLOAT y, FLOAT z) {
    D3DXMatrixIdentity(o);
    o->_41 = x; o->_42 = y; o->_43 = z;
    return o;
}
inline D3DXMATRIX* D3DXMatrixScaling(D3DXMATRIX* o, FLOAT x, FLOAT y, FLOAT z) {
    D3DXMatrixIdentity(o);
    o->_11 = x; o->_22 = y; o->_33 = z;
    return o;
}
inline D3DXMATRIX* D3DXMatrixRotationX(D3DXMATRIX* o, FLOAT a) {
    D3DXMatrixIdentity(o);
    o->_22 = cosf(a); o->_23 = sinf(a); o->_32 = -sinf(a); o->_33 = cosf(a);
    return o;
}
inline D3DXMATRIX* D3DXMatrixRotationY(D3DXMATRIX* o, FLOAT a) {
    D3DXMatrixIdentity(o);
    o->_11 = cosf(a); o->_13 = -sinf(a); o->_31 = sinf(a); o->_33 = cosf(a);
    return o;
}
inline D3DXMATRIX* D3DXMatrixRotationZ(D3DXMATRIX* o, FLOAT a) {
    D3DXMatrixIdentity(o);
    o->_11 = cosf(a); o->_12 = sinf(a); o->_21 = -sinf(a); o->_22 = cosf(a);
    return o;
}

// General 4x4 inverse (cofactor expansion).  Returns nullptr when singular, like D3DX.
inline D3DXMATRIX* D3DXMatrixInverse(D3DXMATRIX* o, FLOAT* det, const D3DXMATRIX* a) {
    const float* m = &a->_11;
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    const float d = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (det) *det = d;
    if (d == 0.0f) return nullptr;
    const float s = 1.0f / d;
    for (int i = 0; i < 16; i++) (&o->_11)[i] = inv[i] * s;
    return o;
}

inline D3DXMATRIX* D3DXMatrixPerspectiveFovLH(D3DXMATRIX* o, FLOAT fovy, FLOAT aspect, FLOAT zn, FLOAT zf) {
    memset(o, 0, sizeof(D3DMATRIX));
    const float ys = 1.0f / tanf(fovy * 0.5f);
    o->_11 = ys / aspect; o->_22 = ys; o->_33 = zf / (zf - zn); o->_34 = 1.0f; o->_43 = -zn * zf / (zf - zn);
    return o;
}
inline D3DXMATRIX* D3DXMatrixPerspectiveLH(D3DXMATRIX* o, FLOAT w, FLOAT h, FLOAT zn, FLOAT zf) {
    memset(o, 0, sizeof(D3DMATRIX));
    o->_11 = 2 * zn / w; o->_22 = 2 * zn / h; o->_33 = zf / (zf - zn); o->_34 = 1.0f; o->_43 = zn * zf / (zn - zf);
    return o;
}
inline D3DXMATRIX* D3DXMatrixOrthoLH(D3DXMATRIX* o, FLOAT w, FLOAT h, FLOAT zn, FLOAT zf) {
    D3DXMatrixIdentity(o);
    o->_11 = 2 / w; o->_22 = 2 / h; o->_33 = 1 / (zf - zn); o->_43 = zn / (zn - zf);
    return o;
}
inline D3DXMATRIX* D3DXMatrixOrthoOffCenterLH(D3DXMATRIX* o, FLOAT l, FLOAT r, FLOAT b, FLOAT t, FLOAT zn, FLOAT zf) {
    D3DXMatrixIdentity(o);
    o->_11 = 2 / (r - l); o->_22 = 2 / (t - b); o->_33 = 1 / (zf - zn);
    o->_41 = (l + r) / (l - r); o->_42 = (t + b) / (b - t); o->_43 = zn / (zn - zf);
    return o;
}

inline FLOAT D3DXVec3Dot(const D3DXVECTOR3* a, const D3DXVECTOR3* b) { return a->x * b->x + a->y * b->y + a->z * b->z; }
inline FLOAT D3DXVec3Length(const D3DXVECTOR3* a) { return sqrtf(D3DXVec3Dot(a, a)); }
inline D3DXVECTOR3* D3DXVec3Cross(D3DXVECTOR3* o, const D3DXVECTOR3* a, const D3DXVECTOR3* b) {
    D3DXVECTOR3 r(a->y * b->z - a->z * b->y, a->z * b->x - a->x * b->z, a->x * b->y - a->y * b->x);
    *o = r;
    return o;
}
inline D3DXVECTOR3* D3DXVec3Normalize(D3DXVECTOR3* o, const D3DXVECTOR3* a) {
    const float l = D3DXVec3Length(a);
    *o = l > 0 ? D3DXVECTOR3(a->x / l, a->y / l, a->z / l) : D3DXVECTOR3(0, 0, 0);
    return o;
}

inline D3DXMATRIX* D3DXMatrixLookAtLH(D3DXMATRIX* o, const D3DXVECTOR3* eye, const D3DXVECTOR3* at, const D3DXVECTOR3* up) {
    D3DXVECTOR3 z = *at - *eye, x, y;
    D3DXVec3Normalize(&z, &z);
    D3DXVec3Cross(&x, up, &z);
    D3DXVec3Normalize(&x, &x);
    D3DXVec3Cross(&y, &z, &x);
    D3DXMatrixIdentity(o);
    o->_11 = x.x; o->_12 = y.x; o->_13 = z.x;
    o->_21 = x.y; o->_22 = y.y; o->_23 = z.y;
    o->_31 = x.z; o->_32 = y.z; o->_33 = z.z;
    o->_41 = -D3DXVec3Dot(&x, eye); o->_42 = -D3DXVec3Dot(&y, eye); o->_43 = -D3DXVec3Dot(&z, eye);
    return o;
}

inline D3DXVECTOR4* D3DXVec3Transform(D3DXVECTOR4* o, const D3DXVECTOR3* v, const D3DXMATRIX* m) {
    D3DXVECTOR4 r(v->x * m->_11 + v->y * m->_21 + v->z * m->_31 + m->_41, v->x * m->_12 + v->y * m->_22 + v->z * m->_32 + m->_42,
                  v->x * m->_13 + v->y * m->_23 + v->z * m->_33 + m->_43, v->x * m->_14 + v->y * m->_24 + v->z * m->_34 + m->_44);
    *o = r;
    return o;
}
inline D3DXVECTOR3* D3DXVec3TransformCoord(D3DXVECTOR3* o, const D3DXVECTOR3* v, const D3DXMATRIX* m) {
    D3DXVECTOR4 r;
    D3DXVec3Transform(&r, v, m);
    const float iw = r.w != 0.0f ? 1.0f / r.w : 0.0f;
    *o = D3DXVECTOR3(r.x * iw, r.y * iw, r.z * iw);
    return o;
}
inline D3DXVECTOR3* D3DXVec3TransformNormal(D3DXVECTOR3* o, const D3DXVECTOR3* v, const D3DXMATRIX* m) {
    *o = D3DXVECTOR3(v->x * m->_11 + v->y * m->_21 + v->z * m->_31, v->x * m->_12 + v->y * m->_22 + v->z * m->_32,
                     v->x * m->_13 + v->y * m->_23 + v->z * m->_33);
    return o;
}
// World -> viewport (screen) coordinates.  Null matrices count as identity.
inline D3DXVECTOR3* D3DXVec3Project(D3DXVECTOR3* o, const D3DXVECTOR3* v, const D3DVIEWPORT9* vp, const D3DXMATRIX* proj,
                                    const D3DXMATRIX* view, const D3DXMATRIX* world) {
    D3DXMATRIX m;
    D3DXMatrixIdentity(&m);
    if (world) m = m * *world;
    if (view) m = m * *view;
    if (proj) m = m * *proj;
    D3DXVECTOR3 c;
    D3DXVec3TransformCoord(&c, v, &m);
    if (vp) {
        c.x = vp->X + (1.0f + c.x) * vp->Width * 0.5f;
        c.y = vp->Y + (1.0f - c.y) * vp->Height * 0.5f;
        c.z = vp->MinZ + c.z * (vp->MaxZ - vp->MinZ);
    }
    *o = c;
    return o;
}

// Size of one vertex described by a declaration (stream 0 extent, like D3DX).
inline UINT D3DXGetDeclVertexSize(const D3DVERTEXELEMENT9* el, DWORD stream) {
    static const UINT kSize[] = {4, 8, 12, 16, 4, 4, 4, 8, 4, 4, 8, 4, 8, 4, 4, 4, 8, 0};
    UINT size = 0;
    for (; el->Stream != 0xFF; el++)
        if (el->Stream == stream && el->Type <= D3DDECLTYPE_UNUSED) {
            const UINT end = el->Offset + kSize[el->Type];
            if (end > size) size = end;
        }
    return size;
}

// Effects, shader assembly and texture I/O (declarations; implemented in libd3d9metal.a).
#include "d3d9m_d3dx9.h"

#endif  // D3D9M_D3DX_H
