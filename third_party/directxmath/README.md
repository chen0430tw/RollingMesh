# DirectXMath + DirectXTK::SimpleMath (vendored)

RME 的第一个、并且当前唯一的外部依赖例外。详情见 `docs/RME_Codex_Claude_Implementation_Guide.md` §2.3 例外清单。

## 内容

```
Inc/
  DirectXMath.h               # 主头，header-only SIMD 数学
  DirectXMathConvert.inl
  DirectXMathMatrix.inl
  DirectXMathMisc.inl
  DirectXMathVector.inl
  DirectXCollision.h          # AABB / OBB / Frustum / Sphere 相交
  DirectXCollision.inl
  DirectXPackedVector.h       # HALF / R11G11B10 等 GPU 压缩格式
  DirectXPackedVector.inl
  DirectXColors.h
  SimpleMath.h                # DirectXTK 的友好 C++ 包装
  SimpleMath.inl
Src/
  SimpleMath.cpp              # 上面的非 inline 实现
  pch.h                       # 本仓库自带的最小 shim（仅 #include <windows.h>）
LICENSE_DirectXMath.txt       # MIT
LICENSE_DirectXTK.txt         # MIT
UPSTREAM_DirectXMath.txt      # 拉取时的 upstream commit pin
UPSTREAM_DirectXTK.txt
```

## 为什么这两个 / 为什么不全 fork

- 协议：两者都是 MIT，RME 自身代码也是宽松协议，兼容
- 体量：DirectXMath 是 header-only；SimpleMath 是 `.h + .inl + .cpp` 三文件
- 功能：直接提供 `Matrix::CreateLookAt` / `CreatePerspectiveFieldOfView` / `Vector3` / `Quaternion` / `Plane` / `Ray` / `Viewport`
- 与 HLSL 一致：内存布局与 HLSL `float4x4` / `float3` 对齐，v0.5 Vulkan + v0.6 mesh shader 阶段零摩擦
- 不引入 D3D11：SimpleMath 的 D3D11-绑定函数（如 `Viewport::ComputeDisplayArea`）被 `#if defined(__d3d11_x_h__)` 守卫，本仓库不触发

## Cygwin / MinGW 注意

- `SimpleMath.h` 引用 Win32 `RECT`，需要 `#include <windows.h>` 前置。RME 的 `src/math/Camera.cpp` 是唯一直接 include `SimpleMath.h` 的地方，把 windows.h 限制在这一个 TU，避免宏污染传播到引擎其它部分
- `pch.h` 是本仓库自带的最小 shim（仅 `#include <windows.h>`），用来满足 `SimpleMath.cpp` 第 11 行 `#include "pch.h"`。**不要**从 upstream DirectXTK 拷整套 pch.h（那个会拉进 D3D11 等无关依赖）
- 已确认在 cygwin g++ 13.4 + C++20 下开箱即用，不需要 `_XM_NO_XMVECTOR_OVERLOADS_` 宏

## 升级流程

需要更新 upstream 时：

```bash
git clone --depth 1 https://github.com/microsoft/DirectXMath.git /tmp/dx
git clone --depth 1 https://github.com/microsoft/DirectXTK.git /tmp/tk
# 复制 Inc/*.{h,inl} 和 SimpleMath 三文件，覆盖本目录对应文件
# 更新 UPSTREAM_*.txt 的 commit hash
# 保留本仓库的 Src/pch.h（不要被 upstream 覆盖）
# 跑 smoke_test.cpp 验证：g++ -std=c++20 -I Inc smoke_test.cpp Src/SimpleMath.cpp -o smoke
```

## 不会引入的东西

DirectXTK 的其它部分（SpriteFont、PrimitiveBatch、GeometricPrimitive、Audio、Effects、SimpleAudio 等）**全部不引入**——它们绑死 D3D11，对 Vulkan 路线的 RME 没价值。
