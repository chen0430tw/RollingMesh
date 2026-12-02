#pragma once
#include "rme/math/Vec.hpp"

namespace rme {

// LookAt + perspective camera backed by DirectXTK::SimpleMath internally.
// The implementation is hidden in Camera.cpp so the public header does not leak
// <windows.h> / SimpleMath into every translation unit that uses Camera.
//
// Conventions follow D3D / SimpleMath defaults:
//   - Right-handed view space (CreateLookAt = RH)
//   - Clip-space z in [0, 1] (CreatePerspectiveFieldOfView = D3D-style)
//   - Screen-space y points down (top-left origin, matching the existing
//     DebugRasterizer / Image conventions)
class Camera {
public:
    Camera(Vec3 eye, Vec3 target, Vec3 up,
           float fovYRadians, float aspect, float zNear, float zFar);
    // Orthographic: `height` world units fill the viewport vertically; zNear may be
    // negative so geometry behind the eye along the view axis is kept.
    static Camera orthographic(Vec3 eye, Vec3 target, Vec3 up,
                               float height, float aspect, float zNear, float zFar);

    // Project a world-space point to screen-space (x, y) plus depth.
    //   x in [0, screenW]
    //   y in [0, screenH] (top-down)
    //   z in [0, 1] (0 = near plane, 1 = far plane)
    // Caller is responsible for clipping; the result may be outside the
    // viewport when the point is off-screen or behind the camera.
    Vec3 project(Vec3 worldPos, int screenW, int screenH) const;

    // Row-major view*proj as 16 floats, for uploading to a GPU shader.
    // DirectXMath row-major + row-vector convention has the same byte layout
    // a GLSL column-major mat4 expects with column vectors, so this can be
    // memcpy'd straight into a push constant / UBO and used as `mvp * vec4(p,1)`.
    void viewProj(float out16[16]) const;
    void inverseViewProj(float out16[16]) const;

    Vec3 eye()    const { return eye_; }
    Vec3 target() const { return target_; }
    Vec3 up()     const { return up_; }
    float fovY()  const { return fovY_; }
    float aspect() const { return aspect_; }
    float zNear() const { return zNear_; }
    float zFar()  const { return zFar_; }
    float orthoHeight() const { return orthoHeight_; }   // 0 for a perspective camera
    // For an orthographic camera fovY() is the angle that frames orthoHeight() at the target.

private:
    Vec3 eye_;
    Vec3 target_;
    Vec3 up_;
    float fovY_{};
    float aspect_{};
    float zNear_{};
    float zFar_{};
    float orthoHeight_{};

    // Cached view*proj as row-major 4x4 floats.
    // 64 bytes; rebuilt into a SimpleMath::Matrix inside project().
    float viewProj_[16]{};
};

} // namespace rme
