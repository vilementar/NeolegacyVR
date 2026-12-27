// ==============================================================================
// AndroidMaths.h - 3D Math & Matrix Stack compatible with OpenXR & 4J Studios
// ==============================================================================

#pragma once

#include "AndroidTypes.h"
#include <cmath>
#include <cstring>

struct Vector2 {
    float x, y;
    Vector2() : x(0), y(0) {}
    Vector2(float _x, float _y) : x(_x), y(_y) {}
};

struct Vector3 {
    float x, y, z;
    Vector3() : x(0), y(0), z(0) {}
    Vector3(float _x, float _y, float _z) : x(_x), y(_y), z(_z) {}

    Vector3 operator+(const Vector3& o) const { return Vector3(x + o.x, y + o.y, z + o.z); }
    Vector3 operator-(const Vector3& o) const { return Vector3(x - o.x, y - o.y, z - o.z); }
    Vector3 operator*(float s) const { return Vector3(x * s, y * s, z * s); }
    Vector3 operator/(float s) const { return Vector3(x / s, y / s, z / s); }

    float Dot(const Vector3& o) const { return x * o.x + y * o.y + z * o.z; }
    Vector3 Cross(const Vector3& o) const {
        return Vector3(
            y * o.z - z * o.y,
            z * o.x - x * o.z,
            x * o.y - y * o.x
        );
    }
    float LengthSq() const { return x*x + y*y + z*z; }
    float Length() const { return sqrtf(LengthSq()); }
    Vector3 Normalized() const {
        float len = Length();
        if (len > 1e-6f) return *this * (1.0f / len);
        return *this;
    }
};

struct Vector4 {
    float x, y, z, w;
    Vector4() : x(0), y(0), z(0), w(1.0f) {}
    Vector4(float _x, float _y, float _z, float _w) : x(_x), y(_y), z(_z), w(_w) {}
};

struct Quaternion {
    float x, y, z, w;
    Quaternion() : x(0), y(0), z(0), w(1.0f) {}
    Quaternion(float _x, float _y, float _z, float _w) : x(_x), y(_y), z(_z), w(_w) {}

    Vector3 TransformDirection(const Vector3& v) const {
        Vector3 qv(x, y, z);
        Vector3 t = qv.Cross(v) * 2.0f;
        return v + (t * w) + qv.Cross(t);
    }
};

struct Matrix4 {
    union {
        float m[16];
        Vector4 r[4];
    };

    Matrix4() { SetIdentity(); }

    void SetIdentity() {
        memset(m, 0, sizeof(m));
        m[0] = m[5] = m[10] = m[15] = 1.0f;
    }

    static Matrix4 Identity() {
        Matrix4 mat;
        mat.SetIdentity();
        return mat;
    }

    static Matrix4 Translation(float tx, float ty, float tz) {
        Matrix4 res;
        res.m[12] = tx; res.m[13] = ty; res.m[14] = tz;
        return res;
    }

    static Matrix4 RotationY(float radians) {
        Matrix4 res;
        float c = cosf(radians);
        float s = sinf(radians);
        res.m[0] = c;  res.m[2] = -s;
        res.m[8] = s;  res.m[10] = c;
        return res;
    }

    static Matrix4 PerspectiveFov(float fovRad, float aspect, float zNear, float zFar) {
        Matrix4 res;
        memset(res.m, 0, sizeof(res.m));
        float tanHalfFov = tanf(fovRad * 0.5f);
        res.m[0] = 1.0f / (aspect * tanHalfFov);
        res.m[5] = 1.0f / tanHalfFov;
        res.m[10] = -(zFar + zNear) / (zFar - zNear);
        res.m[11] = -1.0f;
        res.m[14] = -(2.0f * zFar * zNear) / (zFar - zNear);
        return res;
    }

    static Matrix4 FromOpenXR(const Quaternion& q, const Vector3& pos) {
        Matrix4 res;
        float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;

        res.m[0] = 1.0f - 2.0f * (yy + zz);
        res.m[1] = 2.0f * (xy + wz);
        res.m[2] = 2.0f * (xz - wy);
        res.m[3] = 0.0f;

        res.m[4] = 2.0f * (xy - wz);
        res.m[5] = 1.0f - 2.0f * (xx + zz);
        res.m[6] = 2.0f * (yz + wx);
        res.m[7] = 0.0f;

        res.m[8] = 2.0f * (xz + wy);
        res.m[9] = 2.0f * (yz - wx);
        res.m[10] = 1.0f - 2.0f * (xx + yy);
        res.m[11] = 0.0f;

        res.m[12] = pos.x;
        res.m[13] = pos.y;
        res.m[14] = pos.z;
        res.m[15] = 1.0f;
        return res;
    }

    static Matrix4 ViewFromOpenXR(const Quaternion& q, const Vector3& pos) {
        Vector3 right = q.TransformDirection(Vector3(1.0f, 0.0f, 0.0f));
        Vector3 up = q.TransformDirection(Vector3(0.0f, 1.0f, 0.0f));
        Vector3 back = q.TransformDirection(Vector3(0.0f, 0.0f, 1.0f)); // -forward in OpenGL view space

        Matrix4 res;
        res.m[0] = right.x;
        res.m[1] = up.x;
        res.m[2] = back.x;
        res.m[3] = 0.0f;

        res.m[4] = right.y;
        res.m[5] = up.y;
        res.m[6] = back.y;
        res.m[7] = 0.0f;

        res.m[8] = right.z;
        res.m[9] = up.z;
        res.m[10] = back.z;
        res.m[11] = 0.0f;

        res.m[12] = -pos.Dot(right);
        res.m[13] = -pos.Dot(up);
        res.m[14] = -pos.Dot(back);
        res.m[15] = 1.0f;
        return res;
    }

    Matrix4 operator*(const Matrix4& o) const {
        Matrix4 res;
        for (int c = 0; c < 4; ++c) {
            for (int r = 0; r < 4; ++r) {
                res.m[c*4 + r] = 
                    m[0*4 + r] * o.m[c*4 + 0] +
                    m[1*4 + r] * o.m[c*4 + 1] +
                    m[2*4 + r] * o.m[c*4 + 2] +
                    m[3*4 + r] * o.m[c*4 + 3];
            }
        }
        return res;
    }

    Vector3 TransformPoint(const Vector3& p) const {
        return Vector3(
            p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12],
            p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13],
            p.x * m[2] + p.y * m[6] + p.z * m[10] + m[14]
        );
    }

    Vector3 TransformDirection(const Vector3& d) const {
        return Vector3(
            d.x * m[0] + d.y * m[4] + d.z * m[8],
            d.x * m[1] + d.y * m[5] + d.z * m[9],
            d.x * m[2] + d.y * m[6] + d.z * m[10]
        );
    }
};

// Aliases for DirectX compatibility
typedef Vector3 XMFLOAT3;
typedef Vector4 XMFLOAT4;
typedef Matrix4 XMMATRIX;
typedef Vector4 XMVECTOR;

inline Matrix4 XMMatrixMultiply(const Matrix4& a, const Matrix4& b) {
    Matrix4 res;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            res.m[i * 4 + j] = 
                a.m[i * 4 + 0] * b.m[0 * 4 + j] +
                a.m[i * 4 + 1] * b.m[1 * 4 + j] +
                a.m[i * 4 + 2] * b.m[2 * 4 + j] +
                a.m[i * 4 + 3] * b.m[3 * 4 + j];
        }
    }
    return res;
}

inline Matrix4 MatrixMultiplyColMajor(const Matrix4& a, const Matrix4& b) {
    Matrix4 r;
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a.m[k * 4 + row] * b.m[col * 4 + k];
            }
            r.m[col * 4 + row] = sum;
        }
    }
    return r;
}

inline Vector4 XMMatrixDeterminant(const Matrix4& m) {
    return Vector4(1.0f, 1.0f, 1.0f, 1.0f);
}

inline Matrix4 XMMatrixInverse(Vector4* pDeterminant, const Matrix4& m) {
    float inv[16], det;
    const float* a = m.m;

    inv[0] = a[5]  * a[10] * a[15] - 
             a[5]  * a[11] * a[14] - 
             a[9]  * a[6]  * a[15] + 
             a[9]  * a[7]  * a[14] +
             a[13] * a[6]  * a[11] - 
             a[13] * a[7]  * a[10];

    inv[4] = -a[4]  * a[10] * a[15] + 
              a[4]  * a[11] * a[14] + 
              a[8]  * a[6]  * a[15] - 
              a[8]  * a[7]  * a[14] - 
              a[12] * a[6]  * a[11] + 
              a[12] * a[7]  * a[10];

    inv[8] = a[4]  * a[9] * a[15] - 
             a[4]  * a[11] * a[13] - 
             a[8]  * a[5] * a[15] + 
             a[8]  * a[7] * a[13] + 
             a[12] * a[5] * a[11] - 
             a[12] * a[7] * a[9];

    inv[12] = -a[4]  * a[9] * a[14] + 
               a[4]  * a[10] * a[13] +
               a[8]  * a[5] * a[14] - 
               a[8]  * a[6] * a[13] - 
               a[12] * a[5] * a[10] + 
               a[12] * a[6] * a[9];

    inv[1] = -a[1]  * a[10] * a[15] + 
              a[1]  * a[11] * a[14] + 
              a[9]  * a[2] * a[15] - 
              a[9]  * a[3] * a[14] - 
              a[13] * a[2] * a[11] + 
              a[13] * a[3] * a[10];

    inv[5] = a[0]  * a[10] * a[15] - 
             a[0]  * a[11] * a[14] - 
             a[8]  * a[2] * a[15] + 
             a[8]  * a[3] * a[14] + 
             a[12] * a[2] * a[11] - 
             a[12] * a[3] * a[10];

    inv[9] = -a[0]  * a[9] * a[15] + 
              a[0]  * a[11] * a[13] + 
              a[8]  * a[1] * a[15] - 
              a[8]  * a[3] * a[13] - 
              a[12] * a[1] * a[11] + 
              a[12] * a[3] * a[9];

    inv[13] = a[0]  * a[9] * a[14] - 
              a[0]  * a[10] * a[13] - 
              a[8]  * a[1] * a[14] + 
              a[8]  * a[2] * a[13] + 
              a[12] * a[1] * a[10] - 
              a[12] * a[2] * a[9];

    inv[2] = a[1]  * a[6] * a[15] - 
             a[1]  * a[7] * a[14] - 
             a[5]  * a[2] * a[15] + 
             a[5]  * a[3] * a[14] + 
             a[13] * a[2] * a[7] - 
             a[13] * a[3] * a[6];

    inv[6] = -a[0]  * a[6] * a[15] + 
              a[0]  * a[7] * a[14] + 
              a[4]  * a[2] * a[15] - 
              a[4]  * a[3] * a[14] - 
              a[12] * a[2] * a[7] + 
              a[12] * a[3] * a[6];

    inv[10] = a[0]  * a[5] * a[15] - 
              a[0]  * a[7] * a[13] - 
              a[4]  * a[1] * a[15] + 
              a[4]  * a[3] * a[13] + 
              a[12] * a[1] * a[7] - 
              a[12] * a[3] * a[5];

    inv[14] = -a[0]  * a[5] * a[14] + 
               a[0]  * a[6] * a[13] + 
               a[4]  * a[1] * a[14] - 
               a[4]  * a[2] * a[13] - 
               a[12] * a[1] * a[6] + 
               a[12] * a[2] * a[5];

    inv[3] = -a[1] * a[6] * a[11] + 
              a[1] * a[7] * a[10] + 
              a[5] * a[2] * a[11] - 
              a[5] * a[3] * a[10] - 
              a[9] * a[2] * a[7] + 
              a[9] * a[3] * a[6];

    inv[7] = a[0] * a[6] * a[11] - 
             a[0] * a[7] * a[10] - 
             a[4] * a[2] * a[11] + 
             a[4] * a[3] * a[10] + 
             a[8] * a[2] * a[7] - 
             a[8] * a[3] * a[6];

    inv[11] = -a[0] * a[5] * a[11] + 
               a[0] * a[7] * a[9] + 
               a[4] * a[1] * a[11] - 
               a[4] * a[3] * a[9] - 
               a[8] * a[1] * a[7] + 
               a[8] * a[3] * a[5];

    inv[15] = a[0] * a[5] * a[10] - 
              a[0] * a[6] * a[9] - 
              a[4] * a[1] * a[10] + 
              a[4] * a[2] * a[9] + 
              a[8] * a[1] * a[6] - 
              a[8] * a[2] * a[5];

    det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    Matrix4 res;
    if (fabsf(det) > 1e-8f) {
        float invDet = 1.0f / det;
        for (int i = 0; i < 16; i++) res.m[i] = inv[i] * invDet;
    }
    return res;
}

inline void XMStoreFloat4(XMFLOAT4* pOut, const Vector4& v) {
    *pOut = v;
}

