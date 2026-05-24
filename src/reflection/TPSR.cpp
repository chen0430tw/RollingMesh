#include "rme/reflection/TPSR.hpp"
#include <cmath>
#include <algorithm>

namespace rme {

KReflectPacket makeDefaultTPSRPacket() {
    KReflectPacket K;
    K.geo.corneaCenter = {0.0f, 0.0f, 0.0f};
    K.geo.normal = {0.0f, 0.0f, 1.0f};
    K.geo.viewDir = {0.0f, 0.0f, 1.0f};
    K.geo.corneaRadius = 0.43f;

    K.light.lightDir = normalize({-0.35f, -0.25f, 0.90f});
    K.light.Ll = 1.0f;
    K.light.halfVec = normalize(K.light.lightDir + K.geo.viewDir);

    K.shape.a = normalize({-0.50f, -0.48f, 0.72f});
    K.shape.b = normalize({ 0.18f, -0.37f, 0.91f});
    K.shape.c = normalize({-0.27f,  0.25f, 0.93f});
    K.shape.eps = 0.020f;

    K.photo.K0 = 18.0f;
    K.photo.gamma = 2.0f;
    K.photo.A = 0.0025f;

    K.style.edgeBoost = 1.10f;
    K.style.edgeSigma = 0.009f;
    K.style.coreBase = 0.70f;
    K.style.coreSigma = 0.18f;
    K.style.specBase = 0.55f;
    K.style.specPower = 24.0f;

    K.ctrl.gate = 1.0f;
    K.ctrl.temperature = 1.0f;
    K.ctrl.risk = 0.0f;

    return K;
}

Vec3 corneaNormalFromUV(Vec2 uv, float scaleX, float scaleY) {
    Vec2 p = uv * 2.0f - Vec2{1.0f, 1.0f};
    p.x /= scaleX;
    p.y /= scaleY;
    float r2 = dot(p, p);
    float z = std::sqrt(std::max(1.0f - r2, 0.0f));
    return normalize({p.x, p.y, z});
}

float tpsrSphericalTriangleMask(Vec3 r, const KShapeTPSR& shape, float& dTri) {
    Vec3 a = normalize(shape.a);
    Vec3 b = normalize(shape.b);
    Vec3 c = normalize(shape.c);
    Vec3 center = normalize(a + b + c);

    Vec3 n1 = normalize(cross(a, b));
    Vec3 n2 = normalize(cross(b, c));
    Vec3 n3 = normalize(cross(c, a));

    if (dot(n1, center) < 0.0f) n1 = n1 * -1.0f;
    if (dot(n2, center) < 0.0f) n2 = n2 * -1.0f;
    if (dot(n3, center) < 0.0f) n3 = n3 * -1.0f;

    float d1 = dot(n1, r);
    float d2 = dot(n2, r);
    float d3 = dot(n3, r);
    dTri = std::min(d1, std::min(d2, d3));

    return smoothstep(0.0f, shape.eps, dTri);
}

float tpsrEnergy(const KPhotometric& photo, const KLight& light) {
    return photo.K0 * light.Ll * light.Ll * std::pow(std::max(photo.A, 1e-6f), photo.gamma * 0.5f);
}

float tpsrEdgeBright(float dTri, const KStyle& style) {
    float sigma = std::max(style.edgeSigma, 1e-5f);
    return 1.0f + style.edgeBoost * std::exp(-(dTri*dTri)/(2.0f*sigma*sigma));
}

float tpsrCoreSoft(Vec2 uv, Vec2 centerUV, const KStyle& style) {
    float sigma = std::max(style.coreSigma, 1e-5f);
    Vec2 d = uv - centerUV;
    float g = std::exp(-dot(d,d)/(2.0f*sigma*sigma));
    return style.coreBase + (1.0f - style.coreBase) * g;
}

float tpsrNarrowSpecular(Vec3 n, Vec3 h, const KStyle& style) {
    float nh = std::max(dot(normalize(n), normalize(h)), 0.0f);
    return style.specBase + (1.0f - style.specBase) * std::pow(nh, style.specPower);
}

TPSRResult rasterTPSRIntensity(const KReflectPacket& K, Vec2 uv, Vec2 highlightCenterUV) {
    TPSRResult out{};

    Vec3 n = normalize(K.geo.normal);
    Vec3 v = normalize(K.geo.viewDir);
    Vec3 l = normalize(K.light.lightDir);
    Vec3 h = normalize(l + v);
    Vec3 r = reflect(-v, n);

    out.mask = tpsrSphericalTriangleMask(r, K.shape, out.dTri);
    out.energy = tpsrEnergy(K.photo, K.light);
    out.edge = tpsrEdgeBright(out.dTri, K.style);
    out.core = tpsrCoreSoft(uv, highlightCenterUV, K.style);
    out.spec = tpsrNarrowSpecular(n, h, K.style);
    out.intensity = K.ctrl.gate * out.energy * out.mask * out.edge * out.core * out.spec;

    return out;
}

Vec3 rasterTPSRColor(const KReflectPacket& K, Vec2 uv, Vec3 inColor, Vec2 highlightCenterUV, Vec3 highlightColor) {
    TPSRResult t = rasterTPSRIntensity(K, uv, highlightCenterUV);
    return inColor + highlightColor * t.intensity;
}

} // namespace rme
