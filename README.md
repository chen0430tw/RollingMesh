# RollingMesh Engine（RME）Refactored Core v0.1

**RollingMesh Engine（RME）** 是一个以虚拟几何、Page/Slice 驻留、MVDG 多取景稀释网格、DPA 画面稀释比例分配、Meshlet/Cluster 调试渲染与 K-reflection/TPSR 局部反射为核心的 C++20 引擎原型。

本包是对前面 Python 原型、TPSR scaffold、Page/Slice、OPaL/DPA/MVDG 与 CPU Debug Renderer 的一次完整重构。

## 当前开发与验证

最新可执行进度与剩余工作见 [引擎实施清单](docs/ENGINE_ROADMAP.md)。
GPU 计时、静态几何显存上传、输入映射、固定步长更新与动画混合的使用方式见
[开发与性能验证](docs/DEVELOPMENT.md)。下文保留早期里程碑说明；功能完成情况以实施清单为准。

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


## Vulkan / D3D12 common RHI

当前新增的 `RenderDevice` 提供自有缓冲 / 纹理、图形 / 计算管线、绑定、绘制、
队列与栅栏。公共视口复用现有场景，并用同源 HLSL 分别输出 SPIR-V / DXIL。

```powershell
cmd /c D:\RollingMesh\build_msvc.bat
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=vulkan
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12
```

`test_render_device.exe vulkan` / `d3d12` 执行真实设备验证。
公共视口目前为 HDR 场景、基础材质和色调映射；完整效果与可玩运行时仍在旧 Vulkan 视口。
实施状态、验证方式和后续迁移见 [FrameGraph / RHI](docs/FRAMEGRAPH_RHI.md)。


## Live2D

有本地官方 Cubism Native 5-r.5 SDK 时，构建会额外生成 `live2d_viewer.exe`。

```powershell
D:\RollingMesh\build_msvc\live2d_viewer.exe --backend=d3d12
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12 --live2d
```

M 切动作、E 切表情、P 切物理，按住鼠标左键控制头部朝向（独立 Live2D 视口）。
两个后端共用 RHI 动态上传、遮罩和混合绘制。SDK 与样例不入库。
完整说明及限制见 [Live2D 接入](docs/LIVE2D.md)。

## MMD

CMake 构建已支持 PMX/PMD 模型、VMD 动作、IK、morph 与 Bullet 物理，
两个 RHI 后端共用贴图、卡通材质和描边绘制。

```powershell
python tools/fetch_mmd_assets.py
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12 --mmd
```

默认样例为作者发布的 Gene；资产保持忽略，保留作者许可与署名。
CPU 蒙皮实现、运行参数、验证结果及边界见 [MMD 接入](docs/MMD.md)。

## MME effects

MMD 视口和通用 RHI 场景已支持一部分 MME `.fx` 物体/后处理效果：

```powershell
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12 --material-fx --mme
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=vulkan --mmd --material-fx --mme
```

支持直接 `.fx` 导入、效果串联、参数调整、材质语义和多 pass 渲染目标。
真实 MME FXAA 已用于双后端验证。完整 MME/Ray-MMD 兼容尚未完成；
支持范围、第三方许可与测试证据见 [MME](docs/MME.md)。
