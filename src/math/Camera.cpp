#include "rme/math/Camera.hpp"

// SimpleMath transitively references Win32 RECT — pull in <windows.h> here
// rather than from any public header so the Win32 macro pollution stays scoped
// to this translation unit.
#include <windows.h>
#include "SimpleMath.h"

#include <cmath>
#include <cstring>

namespace rme {

using DirectX::SimpleMath::Matrix;
using DirectX::SimpleMath::Vector3;

Camera::Camera(Vec3 eye, Vec3 target, Vec3 up,
               float fovYRadians, float aspect, float zNear, float zFar)
    : eye_(eye), target_(target), up_(up),
      fovY_(fovYRadians), aspect_(aspect), zNear_(zNear), zFar_(zFar) {
    Matrix view = Matrix::CreateLookAt(
        Vector3(eye.x, eye.y, eye.z),
        Vector3(target.x, target.y, target.z),
        Vector3(up.x, up.y, up.z));
    Matrix proj = Matrix::CreatePerspectiveFieldOfView(
        fovYRadians, aspect, zNear, zFar);
    Matrix vp = view * proj;
    std::memcpy(viewProj_, &vp._11, sizeof(float) * 16);
}

Camera Camera::orthographic(Vec3 eye, Vec3 target, Vec3 up,
                            float height, float aspect, float zNear, float zFar) {
    Camera c(eye, target, up, 1.0f, aspect, .05f, 10.0f);
    // The field of view that frames the same height at the target, for effects
    // (ambient occlusion radius, LOD) that think in perspective terms.
    Vec3 d{target.x - eye.x, target.y - eye.y, target.z - eye.z};
    float distance = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    c.fovY_ = distance > 1e-6f ? 2 * std::atan(height * .5f / distance) : 1.0f;
    c.zNear_ = zNear;
    c.zFar_ = zFar;
    c.orthoHeight_ = height;
    Matrix view = Matrix::CreateLookAt(
        Vector3(eye.x, eye.y, eye.z),
        Vector3(target.x, target.y, target.z),
        Vector3(up.x, up.y, up.z));
    Matrix proj = Matrix::CreateOrthographic(height * aspect, height, zNear, zFar);
    Matrix vp = view * proj;
    std::memcpy(c.viewProj_, &vp._11, sizeof(float) * 16);
    return c;
}

void Camera::viewProj(float out16[16]) const {
    std::memcpy(out16, viewProj_, sizeof(float) * 16);
}

void Camera::inverseViewProj(float out16[16]) const {
    Matrix vp;std::memcpy(&vp._11,viewProj_,64);auto inverse=vp.Invert();std::memcpy(out16,&inverse._11,64);
}

Vec3 Camera::project(Vec3 worldPos, int screenW, int screenH) const {
    Matrix vp;
    std::memcpy(&vp._11, viewProj_, sizeof(float) * 16);
    Vector3 ndc = Vector3::Transform(
        Vector3(worldPos.x, worldPos.y, worldPos.z), vp);
    // ndc.x / ndc.y in [-1, 1]; ndc.z in [0, 1] (D3D-style after perspective divide,
    // which SimpleMath::Vector3::Transform handles for points).
    float sx = (ndc.x * 0.5f + 0.5f) * float(screenW);
    float sy = (1.0f - (ndc.y * 0.5f + 0.5f)) * float(screenH);
    return {sx, sy, ndc.z};
}

} // namespace rme
