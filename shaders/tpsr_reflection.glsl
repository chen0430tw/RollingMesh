#version 450

// Raster-TPSR GLSL skeleton.
// Struct layout is locked to rme::KReflectPacketGpu (KReflectGpu.hpp) — same
// byte offsets, so the C++ side can memcpy a KReflectPacketGpu into a UBO/SSBO
// and this shader reads it directly. std430 sizes:
//   KGeometry 48  KLight 32  KShapeTPSR 48  KPhotometric 16  KStyle 32  KControl 16
//   KReflectPacket = 192 bytes.

struct KGeometry  { vec3 corneaCenter; float _p0; vec3 normal; float _p1; vec3 viewDir; float corneaRadius; };
struct KLight     { vec3 lightDir; float Ll; vec3 halfVec; float _p0; };
struct KShapeTPSR { vec3 a; float eps; vec3 b; float _p0; vec3 c; float _p1; };
struct KPhotometric { float K0; float gamma; float A; float _p0; };
struct KStyle     { float edgeBoost; float edgeSigma; float coreBase; float coreSigma; float specBase; float specPower; float _p0; float _p1; };
struct KControl   { float gate; float temperature; float risk; float _p0; };
struct KReflectPacket { KGeometry geo; KLight light; KShapeTPSR shape; KPhotometric photo; KStyle style; KControl ctrl; };

float tpsrMask(vec3 r, KShapeTPSR shape, out float dTri)
{
    vec3 a = normalize(shape.a);
    vec3 b = normalize(shape.b);
    vec3 c = normalize(shape.c);
    vec3 center = normalize(a + b + c);

    vec3 n1 = normalize(cross(a, b));
    vec3 n2 = normalize(cross(b, c));
    vec3 n3 = normalize(cross(c, a));

    if (dot(n1, center) < 0.0) n1 = -n1;
    if (dot(n2, center) < 0.0) n2 = -n2;
    if (dot(n3, center) < 0.0) n3 = -n3;

    float d1 = dot(n1, r);
    float d2 = dot(n2, r);
    float d3 = dot(n3, r);

    dTri = min(d1, min(d2, d3));
    return smoothstep(0.0, shape.eps, dTri);
}
