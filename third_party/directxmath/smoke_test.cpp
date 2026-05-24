// Standalone smoke test: confirm DirectXMath + SimpleMath compile on the
// current cygwin g++ toolchain before we wire them into rme_core.
//
// Build:
//   g++ -std=c++20 -O2 -I Inc smoke_test.cpp Src/SimpleMath.cpp -o smoke_test

// SimpleMath references Win32 RECT; pull in windef via windows.h on Cygwin.
#include <windows.h>
#include "SimpleMath.h"
#include <cstdio>

using namespace DirectX::SimpleMath;

int main() {
    Vector3 eye(3.0f, 2.25f, 3.5f);
    Vector3 target(0.0f, 0.0f, 0.0f);
    Vector3 up(0.0f, 1.0f, 0.0f);

    Matrix view = Matrix::CreateLookAt(eye, target, up);
    Matrix proj = Matrix::CreatePerspectiveFieldOfView(
        DirectX::XMConvertToRadians(60.0f), 300.0f / 200.0f, 0.1f, 100.0f);
    Matrix vp = view * proj;

    Vector3 corner(1.0f, 1.0f, 1.0f);
    Vector3 clip = Vector3::Transform(corner, vp);

    std::printf("LookAt + Perspective smoke test\n");
    std::printf("  cube corner (1,1,1) under view*proj -> (%.4f, %.4f, %.4f)\n",
                clip.x, clip.y, clip.z);
    std::printf("  view[0][0]=%.4f proj[0][0]=%.4f\n", view._11, proj._11);
    return 0;
}
