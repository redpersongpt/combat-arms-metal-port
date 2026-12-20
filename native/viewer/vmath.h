// vmath.h - tiny math helpers matching LithTech conventions.
//
// Mat4 is stored row-major and used with COLUMN vectors exactly like LTMatrix:
//     v' = M * v,  translation lives in m[0][3], m[1][3], m[2][3].
// When uploading to Metal (float4x4 is column-major) the matrix must be
// transposed so that `M * v` in MSL means the same thing (see toGPU()).
#pragma once
#include <cmath>
#include <cstring>

namespace vm {

struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3() = default;
    Vec3(float a, float b, float c) : x(a), y(b), z(c) {}
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
};
inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(const Vec3& a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalize(const Vec3& a) {
    float l = length(a);
    return l > 1e-12f ? a * (1.0f / l) : Vec3(0, 1, 0);
}
inline Vec3 lerp(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;   // LithTech order (x, y, z, w)
};

// LTRotation::Slerp (shortest arc, falls back to nlerp for tiny angles).
inline Quat slerp(const Quat& a, Quat b, float t) {
    float c = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (c < 0.0f) { c = -c; b.x = -b.x; b.y = -b.y; b.z = -b.z; b.w = -b.w; }
    float s0, s1;
    if (1.0f - c > 1e-4f) {
        float om = std::acos(c), so = std::sin(om);
        s0 = std::sin((1.0f - t) * om) / so;
        s1 = std::sin(t * om) / so;
    } else {
        s0 = 1.0f - t;
        s1 = t;
    }
    Quat r{s0 * a.x + s1 * b.x, s0 * a.y + s1 * b.y, s0 * a.z + s1 * b.z, s0 * a.w + s1 * b.w};
    float n = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z + r.w * r.w);
    if (n > 1e-12f) { r.x /= n; r.y /= n; r.z /= n; r.w /= n; }
    return r;
}

struct Mat4 {
    float m[4][4];
    static Mat4 identity() {
        Mat4 r;
        std::memset(r.m, 0, sizeof r.m);
        r.m[0][0] = r.m[1][1] = r.m[2][2] = r.m[3][3] = 1.0f;
        return r;
    }
    Vec3 translation() const { return {m[0][3], m[1][3], m[2][3]}; }
    void setTranslation(const Vec3& t) { m[0][3] = t.x; m[1][3] = t.y; m[2][3] = t.z; }
    Vec3 xformPoint(const Vec3& v) const {
        return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z + m[0][3],
                m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z + m[1][3],
                m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z + m[2][3]};
    }
};

inline Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
    return r;
}

// General 4x4 inverse (Gauss-Jordan with partial pivoting). Returns identity on failure.
inline Mat4 inverse(const Mat4& in, bool* ok = nullptr) {
    double a[4][8];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 8; j++) a[i][j] = j < 4 ? in.m[i][j] : (j - 4 == i ? 1.0 : 0.0);
    for (int c = 0; c < 4; c++) {
        int p = c;
        for (int r = c + 1; r < 4; r++)
            if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
        if (std::fabs(a[p][c]) < 1e-20) {
            if (ok) *ok = false;
            return Mat4::identity();
        }
        if (p != c)
            for (int k = 0; k < 8; k++) std::swap(a[c][k], a[p][k]);
        double inv = 1.0 / a[c][c];
        for (int k = 0; k < 8; k++) a[c][k] *= inv;
        for (int r = 0; r < 4; r++) {
            if (r == c || a[r][c] == 0.0) continue;
            double f = a[r][c];
            for (int k = 0; k < 8; k++) a[r][k] -= f * a[c][k];
        }
    }
    Mat4 r;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) r.m[i][j] = (float)a[i][j + 4];
    if (ok) *ok = true;
    return r;
}

// quat_ConvertToMatrix (LithTech).
inline Mat4 quatToMat(const Quat& q) {
    float n = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    float s = n > 0.0f ? 2.0f / n : 0.0f;
    float xs = q.x * s, ys = q.y * s, zs = q.z * s;
    float wx = q.w * xs, wy = q.w * ys, wz = q.w * zs;
    float xx = q.x * xs, xy = q.x * ys, xz = q.x * zs;
    float yy = q.y * ys, yz = q.y * zs, zz = q.z * zs;
    Mat4 r = Mat4::identity();
    r.m[0][0] = 1.0f - (yy + zz); r.m[0][1] = xy - wz;          r.m[0][2] = xz + wy;
    r.m[1][0] = xy + wz;          r.m[1][1] = 1.0f - (xx + zz); r.m[1][2] = yz - wx;
    r.m[2][0] = xz - wy;          r.m[2][1] = yz + wx;          r.m[2][2] = 1.0f - (xx + yy);
    return r;
}

// D3DXMatrixLookAtLH equivalent in column-vector convention.
inline Mat4 lookAtLH(const Vec3& eye, const Vec3& at, const Vec3& up) {
    Vec3 z = normalize(at - eye);
    Vec3 x = normalize(cross(up, z));
    Vec3 y = cross(z, x);
    Mat4 r = Mat4::identity();
    r.m[0][0] = x.x; r.m[0][1] = x.y; r.m[0][2] = x.z; r.m[0][3] = -dot(x, eye);
    r.m[1][0] = y.x; r.m[1][1] = y.y; r.m[1][2] = y.z; r.m[1][3] = -dot(y, eye);
    r.m[2][0] = z.x; r.m[2][1] = z.y; r.m[2][2] = z.z; r.m[2][3] = -dot(z, eye);
    return r;
}

// D3DXMatrixPerspectiveFovLH (z in [0, 1], same clip space as Metal).
inline Mat4 perspectiveLH(float fovY, float aspect, float zn, float zf) {
    float ys = 1.0f / std::tan(fovY * 0.5f), xs = ys / aspect;
    Mat4 r;
    std::memset(r.m, 0, sizeof r.m);
    r.m[0][0] = xs;
    r.m[1][1] = ys;
    r.m[2][2] = zf / (zf - zn);
    r.m[2][3] = -zn * zf / (zf - zn);
    r.m[3][2] = 1.0f;
    return r;
}

// Row-major/column-vector -> MSL float4x4 memory (column-major): transpose.
inline void toGPU(const Mat4& a, float out[16]) {
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) out[c * 4 + r] = a.m[r][c];
}

}  // namespace vm
