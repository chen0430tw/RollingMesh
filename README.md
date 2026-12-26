# RollingMesh Engine（RME）

**RollingMesh Engine（RME）** 是一个采用 **TM-AMTS 动态蒙皮几何分析与渲染光谱（Rendering Spectrum，RS）技术**的 C++20 游戏引擎与编辑器原型。当前以 Windows 上的 **Vulkan / Direct3D 12 双后端**运行，集成 Mono/C# 脚本编辑、Niagara Sparks 风格 GPU 火花粒子，以及游戏主机开发机风格的独立实时预览窗口。

RME 保留虚拟几何、Page/Slice 驻留、MVDG 多取景稀释网格、DPA 画面稀释比例分配、Meshlet/Cluster 与 K-reflection/TPSR 实验管线，并通过公共 RHI、FrameGraph 和 Studio 编辑器组织场景、资产、动画与视觉效果。

## 主要技术特色

| 技术 | RME 中的实现 |
|---|---|
| **TM-AMTS 动态蒙皮** | 在骨骼蒙皮结果上计算三角网格面积、局部度量与主应变，结合邻面弯曲、接触检测和可选曲率弹性修正；几何变化可驱动 RS 材质／介质响应。[动态网格](docs/TM_AMTS.md) · [曲率弹性](docs/ELASTIC_SURFACE.md) |
| **渲染光谱（RS）** | 提供视觉风格预设、横向滑条与精确数值输入、三段 RGB 调色盘和可编辑光源；DPFMS 将网格采样为粒子密度场，实现实时折射、吸收与单次散射，并与 TM-AMTS 耦合。[光谱与调色](docs/RENDERING_SPECTRUM.md) · [空间光学](docs/RS_OPTICS.md) |
| **Unity 风格的 Mono/C# 脚本编辑** | 采用 Mono 嵌入式运行时，自建引擎内 C# 编辑器，支持后台编译、运行诊断、暂停／停止和程序集热替换；开发流程参考 Unity 的 C#／Mono 脚本体验。[脚本编辑器](docs/MONO_EDITOR.md) |
| **虚幻引擎 Niagara Sparks 风格火花** | 参考 Unreal Engine Niagara 的 Sparks 方案，在 RME 原生 GPU 粒子管线中实现火花喷泉、中心爆发和烟雾，支持重力、阻力、反弹及动态蒙皮网格碰撞。[GPU Sparks](docs/SPARKS.md) |
| **游戏主机开发机风格预览窗口** | 借鉴开发机的独立画面预览工作方式，使用同一 GPU 设备的第二交换链显示最终渲染结果；支持命令行开关、视角参数、鼠标和手柄控制。主窗口与预览共享场景及相机。[预览窗口](docs/PREVIEW.md) |

Mono 是实际集成的脚本运行时；Unity、Unreal Niagara 与游戏主机开发机分别作为工作流、特效方案和预览交互的设计参考。当前构建与验证平台为 Windows／Vulkan／D3D12；光学近似、采样精度及各模块支持范围见上方专项文档。

## Studio 快速启动

在当前 Windows/MSVC 开发环境中，从仓库根目录运行：

```powershell
cmd /c build_msvc.bat

# D3D12 编辑器：资产、场景、动画、粒子、光源、光谱与调色盘
.\build_msvc\rhi_viewer.exe --backend=d3d12 --gui --stream

# Vulkan 编辑器
.\build_msvc\rhi_viewer.exe --backend=vulkan --gui

# 开发机风格的独立预览，设置初始水平角和仰角
.\build_msvc\rhi_viewer.exe --backend=d3d12 --preview-only --preview-yaw=30 --preview-pitch=15
```

动画程序 **RollingAnime**（`.\build_msvc\RollingAnime.exe`）与 Studio 共用引擎和编辑功能，去掉了游玩、剧本和导出游戏这些做游戏的功能，并另外提供这些功能：

- Flash 式关键帧时间轴，可撤销
- 卡通着色与描边
- 3D 洋葱皮
- 光源关键帧
- 2.5D 动画
- MMD 动作与表情关键帧
- 三渲二：场景里带骨骼的 glTF 角色，走位、朝向和动作全由律表决定
- 手绘 2D 赛璐璐作画：笔、油漆桶、光桌、2D 镜头
- OpenToonz 式的色指定表、律表格子和每层動画台（pegbar）
- 撮影（透过光 / 柔光 / 渐变）和三档画风预设：低画质 / アニメ風 / 高画质
- 视频导出：PNG 序列 / ffmpeg MP4，可自定义分辨率
- 律表导出、分层导出（颜色层 / 线条层 / 赛璐璐层）

示例小游戏：[星屿拾光](examples/games/star_isles/README.md)，从关卡、C# 玩法到导出 EXE 的完整例子。

Studio 和 RollingAnime 的界面都可以在「语言」菜单里切换中文、English 和日本語。「编辑 → 背景和地板」可以换场景背景和地板的颜色，或导入图片代替，随项目保存，游玩和导出的游戏也一样。

详见 [RollingAnime](docs/ANIME.md)。

Studio 使用 [`.rmeproj` 项目文件](docs/PROJECTS.md) 保存并恢复场景编辑状态；支持 Ctrl+S 保存、Ctrl+Shift+S 另存为、Ctrl+O 打开。F7 切换独立预览，F8 显示／隐藏编辑区。场景支持鼠标框选、直接拖动模型和预制套装摆放。场景本身是一行一条指令的文本，见 [场景文件 `.rmscene`](docs/SCENE_FORMAT.md)。

## 当前开发与验证

最新可执行进度与剩余工作见 [引擎实施清单](docs/ENGINE_ROADMAP.md)。
GPU 计时、静态几何显存上传、输入映射、固定步长更新与动画混合的使用方式见
[开发与性能验证](docs/DEVELOPMENT.md)。下文同时保留早期 CPU 里程碑；当前功能及实现边界以专项文档、代码和验证结果为准。

## 早期 CPU 核心里程碑（历史）

以下记录最初的 CPU Debug Renderer 重构目标。当前项目已扩展为包含 Vulkan／D3D12 主循环、FrameGraph 与 Studio 的引擎原型。
早期里程碑为：

> **RME v0.1 / v0.2：可编译的 C++ CPU Debug Renderer + K-reflection/TPSR + DPA/Page/Slice 数据结构。**

## 核心模块

```text
include/rme/math/            Vec / Mat / Camera (LookAt + perspective)
include/rme/geometry/        Mesh / Cluster / Page / Slice / DPA types
include/rme/reflection/      KReflectPacket / TPSR
include/rme/debug/           CPU image + rasterizer + 5x7 bitmap font
include/rme/rhi/             Vulkan / D3D12 resource, pipeline and submission interfaces
include/rme/render/          FrameGraph / Rendering Spectrum / lighting / particle-field optics
include/rme/physics/         TM-AMTS dynamic surfaces / contact / curvature elasticity
include/rme/editor/          Projects / assets / placement / prefabs
include/rme/platform/        Studio / preview window / input
include/rme/mmd/             MMD model / animation / renderer
src/                         Implementations
examples/                    runnable demo programs
tests/                       CPU / GPU / native GUI regression tests
shaders/                     GLSL / shared HLSL shaders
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
Python demo 用于参考实验；早期 CPU 示例保留独立入口，当前 GPU 运行时与 Studio 使用公共 RHI 和 FrameGraph。


## Vulkan / D3D12 common RHI

当前新增的 `RenderDevice` 提供自有缓冲 / 纹理、图形 / 计算管线、绑定、绘制、
队列与栅栏。公共视口复用现有场景，并用同源 HLSL 分别输出 SPIR-V / DXIL。

```powershell
cmd /c D:\RollingMesh\build_msvc.bat
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=vulkan
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12
```

`test_render_device.exe vulkan` / `d3d12` 执行真实设备验证。
公共视口已接入 HDR 场景、材质与色调映射、MMD/MME、GPU 粒子、RS 空间光学及 Studio；旧 Vulkan 视口保留原有的可玩演示和渲染实验。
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

## 角色一条龙

一个绑好 Mixamo 骨骼的动画风格 GLB，一条命令同时做成 GTA SA/VC、PES 2021、MMD、VRChat
和 Live2D 模型，五官、头发和衣摆自动识别。在 RME Studio 里点「文件 → 导出角色…」就能用，认错的位置可以直接拖动修正。用法及限制见 [角色一条龙](docs/CHARACTER_PIPELINE.md)。

```powershell
python tools/character_pipeline/pipeline.py --source model.glb --name Mira
```

## MME effects

MMD 视口和通用 RHI 场景已支持一部分 MME `.fx` 物体/后处理效果：

```powershell
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12 --material-fx --mme
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=vulkan --mmd --material-fx --mme
```

支持直接 `.fx` 导入、效果串联、参数调整、材质语义和多 pass 渲染目标。
真实 MME FXAA 已用于双后端验证。完整 MME/Ray-MMD 兼容尚未完成；
支持范围、第三方许可与测试证据见 [MME](docs/MME.md)。

MME 现已接通四目标 MRT、DefaultEffect 离屏物体重绘和实时 CONTROLOBJECT，
包括 morph、骨骼矩阵及真实 Ray 控制器的 VMD 动画。运行方式与完整 Ray-MMD
尚缺的能力见 [MME 离屏/控制器](docs/MME_OFFSCREEN.md)。

## Modular skeletons and C#

骨骼层级求值已接入 ozz；支持具名端口装配骨链、局部关节约束，以及可选 Mono/C# 驱动 PMX 或模块骨架。
运行方式、实测收益和实现边界见 [骨骼与 Mono](docs/SKELETON_MONO.md)。

## In-engine C# editor

```powershell
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12 --script-editor
```

F6 打开/隐藏 C# 面板，F5 编译并应用，Ctrl+S 保存；支持运行日志、暂停/停止、错误恢复和无需重启的程序集替换。
使用范围和快捷键见 [Mono 编辑器](docs/MONO_EDITOR.md)。

## GPU Sparks

```powershell
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12 --sparks
```

参考 Niagara Sparks 的 GPU 火花喷泉、中心爆发与烟雾；支持重力、阻力、地面/AABB 反弹和场景深度遮挡。
开关及物理参数见 [Sparks](docs/SPARKS.md)。

## Dynamic skinned mesh collision

Sparks 已与 MMD 最终蒙皮三角面碰撞；`--sparks-debug-mesh=1` 标记接触粒子。
按用户 TM-AMTS 定义增加面积/局部度量、稀疏邻接与独立三角形接触查询。实现、测量与边界见 [TM-AMTS](docs/TM_AMTS.md)。

可选曲率弹性：MMD 最终蒙皮之后支持 XPBD 度量应变、二面角弯曲和顶点—面/边—边接触响应，`--elastic-material=N` 启用。当前为昂贵的 CPU 参考实现，过滤与残差限制见 [曲率弹性](docs/ELASTIC_SURFACE.md)。

独立 GPU 预览窗口：`build_msvc/rhi_viewer.exe --backend=d3d12 --preview-only`；右键旋转、中键平移、滚轮缩放，F 复位、F7 开关。视角参数及双后端验证见 [预览窗口](docs/PREVIEW.md)。

中型编辑器：`build_msvc/rhi_viewer.exe --backend=d3d12 --gui --stream`；F8 开关，加入 Assets、模型／材质导入、动作关键帧、GPU 粒子、项目文件树和 Mono Plugins，同时保留时间／流送／联机；`--project=路径` 选择工作区。操作与验证见 [GUI](docs/GUI.md)。

整合式 Studio 默认把 GPU 场景与编辑区放在同一窗口；新增 [范围选择与预制套装摆放](docs/PLACEMENT.md)：左键点选／框选、世界坐标范围筛选、XYZ／旋转／缩放、地面射线落点和网格吸附。`--gui-floating` 可回到分离窗口。

游戏手柄：当前 Windows Xbox/XInput 默认启用，支持预览摇杆/扳机控制与旧视口玩家操作，`--gamepad-report` 查看连接信息。实际设备测试及参数见 [手柄输入](docs/GAMEPAD.md)。

着色器预编译：RHI 与 MME/FX 的 DXC 任务使用反比例并发预算（默认 6→4→3→2→1）和内容缓存。构建时自动启用，参数与测量见 [预编译说明](docs/SHADER_PRECOMPILE.md)。

### ENet multiplayer prototype

Native ENet server/client with authoritative movement, remote interpolation and shared Vulkan/D3D12 avatar rendering: [usage and validation](docs/ENET.md). Use `rhi_viewer --host` and a second `rhi_viewer --connect=127.0.0.1:7777`. The independent [Winsock TCP demo](docs/NETWORK_LINK.md) and [overlay diagnostics](docs/NETWORK_DIAGNOSTICS.md) remain available.

### RHI asset streaming

Optional `rhi_viewer --stream --stream-report`: background OBJ/DFF/GIMI decoding, per-frame asset commits, distance hysteresis, bounded ready data and logical GPU residency. Vulkan/D3D12 usage, measured results and upload limitations: [streaming](docs/STREAMING.md).

### Shared world time

The RHI viewer, ENet world snapshots, fixed-step updates and distance streaming share a [world clock](docs/WORLD_CLOCK.md). Supports server-authoritative epoch/rate, bounded clock slewing, pause/slow motion and timed forward prefetch; use `--clock-report`.


项目保存与打开：[`.rmeproj` 项目文件](docs/PROJECTS.md) 保存布局、材质、未另存的动作关键帧、粒子与视角；支持 Ctrl+S / Ctrl+Shift+S / Ctrl+O、文件参数启动和可选 Windows 双击关联。原场景模型已可框选，点击摆放模式下拖动仍进行框选。

渲染光谱与原生三段调色盘：参见 [RS 编辑器说明](docs/RENDERING_SPECTRUM.md)。

空间光学、TM-AMTS 耦合、光源和连续拖曳：[RS 光学说明](docs/RS_OPTICS.md)。项目格式已升级到版本 3，兼容读取版本 1／2。
