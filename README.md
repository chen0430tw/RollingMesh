# RollingMesh Engine（RME）Refactored Core v0.1

**RollingMesh Engine（RME）** 是一个以虚拟几何、Page/Slice 驻留、MVDG 多取景稀释网格、DPA 画面稀释比例分配、Meshlet/Cluster 调试渲染与 K-reflection/TPSR 局部反射为核心的 C++20 引擎原型。

本包是对前面 Python 原型、TPSR scaffold、Page/Slice、OPaL/DPA/MVDG 与 CPU Debug Renderer 的一次完整重构。

## 当前目标

本包不是完整游戏引擎，不含 Vulkan 主循环。  
当前里程碑是：

> **RME v0.1 / v0.2：可编译的 C++ CPU Debug Renderer + K-reflection/TPSR + DPA/Page/Slice 数据结构。**

## 核心模块

```text
include/rme/math/            Vec / Mat / Camera (LookAt + perspective)
include/rme/geometry/        Mesh / Cluster / Page / Slice / DPA types
include/rme/reflection/      KReflectPacket / TPSR
include/rme/debug/           CPU image + rasterizer + 5x7 bitmap font
src/                         Implementations
examples/                    runnable demo programs
tests/                       minimal CPU tests
shaders/                     GLSL skeleton
docs/                        whitepaper + Claude/Codex guide
prototypes/python/           Python reference generators
third_party/directxmath/     DirectXMath + SimpleMath (MIT, vendored, see local README)
```

## 构建

```bash
cmake -S . -B build
cmake --build build
```

## 运行示例

```bash
./build/rme_cube_report
./build/rme_dpa_demo
./build/test_tpsr_cpu
```

输出：

```text
# rme_cube_report
out/rme_cube_wireframe.ppm                                  # 6 个单 pass tile
out/rme_cube_flat.ppm
out/rme_cube_smooth_lambert.ppm
out/rme_cube_normals.ppm
out/rme_cube_pbr_like.ppm
out/rme_cube_depth_ao.ppm
out/rme_cpu_cube_shading_comparison_baseline.ppm            # 3x2 contact sheet (geom-strict)
out/rme_cpu_cube_shading_comparison_presentation.ppm        # 3x2 contact sheet (cube scale 1.5x)

# rme_dpa_demo
out/rme_dpa_mvdg_visualization.ppm                          # 2x2 MVDG/DPA contact sheet
out/rme_dpa_rank.txt                                         # text dump of load+evict rankings
```

`_baseline.ppm` 是 v0.4 起锁定的几何严格基准（camera / FOV / projection / cube scale 严格对应 metadata）。
`_presentation.ppm` 是 v0.5 加入的可选展示模式（cube 放大 1.5x，camera metadata 不变，画面更饱满，
专供 README 封面 / 白皮书插图等视觉需求）。

按指南 §2.6，所有 RME 渲染图分为：

- **Baseline**（默认）— 几何正确性基准，metadata 严格诚实，用作 Vulkan/shader 回归基线
- **Presentation**（可选）— 允许 zoom/风格化让画面饱满，必须额外标注 `[Presentation mode]`

`prototypes/python/` 下的图属于探索视觉风格，不是 golden image；v0.5 Vulkan 阶段
对齐目标是 C++ baseline，不对齐 Python prototype。

## 当前固定架构

```text
World Cell
→ Virtual Geometry
→ MVDG 多取景稀释网格
→ DPA 画面稀释比例分配
→ Page Residency
→ Meshlet / Cluster Culling
→ K-reflection / TPSR
→ Frame Output
```

最短定义：

```text
RME = VirtualGeometry + MVDG + DPA + PageResidency + MeshletCulling + KReflection
```

## 注意

Python 是参考实验层。  
C++20 是引擎本体。  
GLSL/HLSL 是 GPU 执行层。  
不要把 Python demo 当成最终运行时，也不要在 v0.1 阶段强行加入完整 Vulkan/FrameGraph/编辑器。
