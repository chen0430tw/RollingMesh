#pragma once
#include "rme/math/Vec.hpp"

namespace rme {

struct KGeometry {
    Vec3 corneaCenter{0.0f, 0.0f, 0.0f};
    Vec3 normal{0.0f, 0.0f, 1.0f};
    Vec3 viewDir{0.0f, 0.0f, 1.0f};
    float corneaRadius{0.43f};
};

struct KLight {
    Vec3 lightDir{-0.35f, -0.25f, 0.90f};
    float Ll{1.0f};
    Vec3 halfVec{0.0f, 0.0f, 1.0f};
};

struct KShapeTPSR {
    Vec3 a{-0.50f, -0.48f, 0.72f};
    Vec3 b{ 0.18f, -0.37f, 0.91f};
    Vec3 c{-0.27f,  0.25f, 0.93f};
    float eps{0.020f};
};

struct KPhotometric {
    float K0{18.0f};
    float gamma{2.0f};
    float A{0.0025f};
};

struct KStyle {
    float edgeBoost{1.10f};
    float edgeSigma{0.009f};
    float coreBase{0.70f};
    float coreSigma{0.18f};
    float specBase{0.55f};
    float specPower{24.0f};
};

struct KControl {
    float gate{1.0f};
    float temperature{1.0f};
    float risk{0.0f};
};

struct KReflectPacket {
    KGeometry geo{};
    KLight light{};
    KShapeTPSR shape{};
    KPhotometric photo{};
    KStyle style{};
    KControl ctrl{};
};

KReflectPacket makeDefaultTPSRPacket();

} // namespace rme
