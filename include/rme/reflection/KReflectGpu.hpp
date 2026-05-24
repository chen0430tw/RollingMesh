#pragma once
#include "rme/reflection/KReflectPacket.hpp"
#include <cstddef>
#include <cstdint>

// GPU-facing memory layout for KReflectPacket.
//
// The friendly structs in KReflectPacket.hpp are ergonomic for CPU code but do
// NOT match what a GLSL shader expects (vec3 has 16-byte alignment in both
// std140 and std430). These mirror structs use explicit padding so the bytes
// can be memcpy'd straight into a UBO / SSBO / push constant and read by the
// shader with an identical struct declaration. static_assert guards lock the
// offsets so the C++/GLSL contract can't silently drift.
//
// Canonical sub-struct sizes (16-byte aligned, std140/std430-compatible):
//   KGeometryGpu  48   KLightGpu     32   KShapeTPSRGpu 48
//   KPhotometric  16   KStyleGpu     32   KControlGpu   16
//   KReflectPacketGpu = 192

namespace rme {

struct alignas(16) KGeometryGpu {
    float corneaCenter[3]; float _p0;
    float normal[3];       float _p1;
    float viewDir[3];      float corneaRadius;
};
static_assert(sizeof(KGeometryGpu) == 48, "KGeometryGpu must be 48 bytes");
static_assert(offsetof(KGeometryGpu, normal) == 16, "");
static_assert(offsetof(KGeometryGpu, viewDir) == 32, "");
static_assert(offsetof(KGeometryGpu, corneaRadius) == 44, "");

struct alignas(16) KLightGpu {
    float lightDir[3]; float Ll;
    float halfVec[3];  float _p0;
};
static_assert(sizeof(KLightGpu) == 32, "");
static_assert(offsetof(KLightGpu, Ll) == 12, "");
static_assert(offsetof(KLightGpu, halfVec) == 16, "");

struct alignas(16) KShapeTPSRGpu {
    float a[3]; float eps;
    float b[3]; float _p0;
    float c[3]; float _p1;
};
static_assert(sizeof(KShapeTPSRGpu) == 48, "");
static_assert(offsetof(KShapeTPSRGpu, eps) == 12, "");
static_assert(offsetof(KShapeTPSRGpu, b) == 16, "");
static_assert(offsetof(KShapeTPSRGpu, c) == 32, "");

struct alignas(16) KPhotometricGpu {
    float K0, gamma, A, _p0;
};
static_assert(sizeof(KPhotometricGpu) == 16, "");

struct alignas(16) KStyleGpu {
    float edgeBoost, edgeSigma, coreBase, coreSigma;
    float specBase, specPower, _p0, _p1;
};
static_assert(sizeof(KStyleGpu) == 32, "");

struct alignas(16) KControlGpu {
    float gate, temperature, risk, _p0;
};
static_assert(sizeof(KControlGpu) == 16, "");

struct alignas(16) KReflectPacketGpu {
    KGeometryGpu   geo;
    KLightGpu      light;
    KShapeTPSRGpu  shape;
    KPhotometricGpu photo;
    KStyleGpu      style;
    KControlGpu    ctrl;
};
static_assert(sizeof(KReflectPacketGpu) == 192, "KReflectPacketGpu must be 192 bytes");
static_assert(offsetof(KReflectPacketGpu, light) == 48, "");
static_assert(offsetof(KReflectPacketGpu, shape) == 80, "");
static_assert(offsetof(KReflectPacketGpu, photo) == 128, "");
static_assert(offsetof(KReflectPacketGpu, style) == 144, "");
static_assert(offsetof(KReflectPacketGpu, ctrl) == 176, "");

inline void packVec3(float (&dst)[3], const Vec3& v) { dst[0] = v.x; dst[1] = v.y; dst[2] = v.z; }

// Convert the friendly packet into the GPU memory layout.
inline KReflectPacketGpu toGpu(const KReflectPacket& K) {
    KReflectPacketGpu g{};
    packVec3(g.geo.corneaCenter, K.geo.corneaCenter);
    packVec3(g.geo.normal,       K.geo.normal);
    packVec3(g.geo.viewDir,      K.geo.viewDir);
    g.geo.corneaRadius = K.geo.corneaRadius;

    packVec3(g.light.lightDir, K.light.lightDir);
    g.light.Ll = K.light.Ll;
    packVec3(g.light.halfVec, K.light.halfVec);

    packVec3(g.shape.a, K.shape.a);
    packVec3(g.shape.b, K.shape.b);
    packVec3(g.shape.c, K.shape.c);
    g.shape.eps = K.shape.eps;

    g.photo.K0 = K.photo.K0; g.photo.gamma = K.photo.gamma; g.photo.A = K.photo.A;

    g.style.edgeBoost = K.style.edgeBoost; g.style.edgeSigma = K.style.edgeSigma;
    g.style.coreBase  = K.style.coreBase;  g.style.coreSigma = K.style.coreSigma;
    g.style.specBase  = K.style.specBase;  g.style.specPower = K.style.specPower;

    g.ctrl.gate = K.ctrl.gate; g.ctrl.temperature = K.ctrl.temperature; g.ctrl.risk = K.ctrl.risk;
    return g;
}

} // namespace rme
