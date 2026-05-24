# RME 实现规格块（ISB）

## Name

RME Refactored Core v0.1

## Definition

RME Refactored Core v0.1 是 RollingMesh Engine 的最小 C++20 可编译骨架，包含 CPU Debug Renderer、DPA/MVDG/Page/Slice 数据结构、K-reflection/TPSR CPU 参考实现与 GLSL shader skeleton。

## State Variables

```text
WorldCell
Slice
StreamingPage
Cluster
DilutionCell
KReflectPacket
Camera
Mesh
DebugRasterizer
```

## Core Formula

```math
RME = VirtualGeometry + MVDG + DPA + PageResidency + MeshletCulling + KReflection
```

## Minimal Implementation

1. C++ math layer.
2. TPSR CPU reference.
3. PPM image output.
4. Cube shading report.
5. DPA near/far page simulation.
6. GLSL TPSR skeleton.
7. Whitepaper and implementation guide.

## Use Cases

- RME 技术白皮书配套代码。
- C++ CPU Debug Renderer 起点。
- Codex/Claude 继续开发的项目骨架。
- 未来 Vulkan minimal viewport 的前置 scaffold。
