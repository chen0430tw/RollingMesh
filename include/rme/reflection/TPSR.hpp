#pragma once
#include "rme/reflection/KReflectPacket.hpp"

namespace rme {

struct TPSRResult {
    float intensity{};
    float mask{};
    float dTri{};
    float energy{};
    float edge{};
    float core{};
    float spec{};
};

Vec3 corneaNormalFromUV(Vec2 uv, float scaleX = 0.85f, float scaleY = 0.65f);

float tpsrSphericalTriangleMask(Vec3 r, const KShapeTPSR& shape, float& dTri);

float tpsrEnergy(const KPhotometric& photo, const KLight& light);

float tpsrEdgeBright(float dTri, const KStyle& style);

float tpsrCoreSoft(Vec2 uv, Vec2 centerUV, const KStyle& style);

float tpsrNarrowSpecular(Vec3 n, Vec3 h, const KStyle& style);

TPSRResult rasterTPSRIntensity(const KReflectPacket& K, Vec2 uv, Vec2 highlightCenterUV);

Vec3 rasterTPSRColor(const KReflectPacket& K, Vec2 uv, Vec3 inColor, Vec2 highlightCenterUV, Vec3 highlightColor);

} // namespace rme
