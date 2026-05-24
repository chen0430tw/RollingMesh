# RME 给 Claude / Codex 的实现指南与规范

## 0. 项目定位（v0.6 起：早期防发散 → 中期抢闭环）

本项目是 **RollingMesh Engine（RME）**。

**阶段判断**：v0.1 的"先 CPU debug renderer、别急着 Vulkan、别扩张"规则**已完成历史使命并废除**。
v0.5 起 RME 已经有实时 Vulkan viewport + 相机 + culling（CPU cone + GPU mesh-shader）+
真磁盘 page streaming + MVDG/DPA debug overlay。再用旧的刹车口径就是**拖项目后腿**。

**当前目标（路线 D：最小可玩游戏内核 RME Game Kernel）**：
不复制 Unity/Unreal 的全功能编辑器；近期目标是形成**最小可玩游戏内核**——
能加载真实模型、摆场景、移动相机/角色、碰撞地面、触发简单交互。长期可作为自研图形引擎 / SDK / 游戏底层。

**阶段路线（v0.5 已完成 → v1.0 mini playable）：**

```text
v0.5 Vulkan Viewport ✅ (cube/camera/modes/MVDG/cone-cull/mesh-shader/page-stream)
v0.6 资产导入        ← 当前：OBJ 导入(positions/normals/uv)，让引擎不只画 procedural cube
v0.7 Scene Graph     最小 Entity{Transform, MeshHandle, MaterialHandle} + draw list
v0.8 Gameplay Tick   Update(dt) + 输入状态 + 相机/玩家控制 (C++ hardcoded，不上脚本)
v0.9 Simple Collision AABB/sphere/raycast/ground plane，player 不穿地
v1.0 Mini Playable   一个房间 + 可移动 player + 几个 mesh + 触发器 + debug overlay 可开关
```

功能优先级（按"能否形成可玩闭环"排序，不再优先写白皮书/架构图）：
**资产导入 > 场景组织 > 输入/Update > 简单碰撞 > 完整材质 > 编辑器**

## 1. 强制执行原则

### 1.1 禁止挤牙膏开发

一次任务必须尽量给完整可运行改动：

- 修改源码；
- 更新头文件；
- 更新示例；
- 更新测试；
- 更新 README 或文档；
- 说明如何构建运行。

不要只写片段，不要只给伪代码，不要说“下一步再补”。

### 1.2 不准随意扩大范围

当前阶段禁止自行加入：

- 完整 Vulkan 引擎；
- 完整游戏场景系统；
- 角色控制器；
- 物理系统；
- 编辑器；
- 网络；
- 大世界任务系统；
- ECS 大框架；
- 商业引擎式 UI。

除非用户明确要求。

### 1.3 不准改核心命名

必须保留：

- RollingMesh Engine / RME
- MVDG：Multi-Viewport Dilution Grid
- DPA：Dilution-Proportional Allocation
- K-reflection
- TPSR：Triangular Pupil Spherical-Reflection
- Page / Slice / Cluster / Meshlet
- Frozen Flow Debug View

### 1.4 不准把 TPSR 泛化错

TPSR 是 **triangle shape module**。  
不要把 TPSR 改成所有几何反射的总称。

正确结构：

```text
Generic K-reflection pipeline
    └── shape module
            ├── triangle -> TPSR
            ├── square   -> softbox/window
            ├── ring     -> ring light
            └── strip    -> bar light
```

## 2. 编码规范

### 2.1 C++ 标准

使用 C++20。

### 2.2 命名

- namespace：`rme`
- 类型：PascalCase
- 函数：camelCase
- 成员变量：普通 camelCase
- 不使用匈牙利命名。

### 2.3 依赖

当前阶段尽量零外部依赖。  
输出图片先用 PPM。  
不要为了 PNG 引入大型库。

**允许例外（v0.2 阶段起）：**

- **DirectXMath + DirectXTK::SimpleMath**  
  MIT 协议、header-only / 三文件级别、工业级数学基础、内存布局与 HLSL 一致，
  服务于 v0.5 Vulkan / v0.6 mesh shader 阶段。
  vendored 在 `third_party/directxmath/`，使用入口仅限 `src/math/Camera.cpp`
  与下游 `rme::Camera` 公共 API。

**允许例外扩充（v0.6 路线 D 起，实用主义）：**

- **DirectXMath + DirectXTK::SimpleMath**（已有，数学基础）
- **stb_image / stb (单 header)**（纹理加载，非 RME 创新点）
- **轻量 OBJ/glTF 解析**（资产导入；OBJ 可自写 ~150 行，glTF 可用 cgltf 单 header）
- 判据：数学库 / 图片加载 / 模型解析**都不是 RME 创新点**，可外包

**仍然禁止（会吞掉 RME 核心架构的重依赖）：**

- Eigen / GLM（重复 DirectXMath，且不与 HLSL 内存布局对齐）
- Boost
- 大型渲染框架（Ogre / Magnum / Filament；bgfx 仅在确需 RHI 时评估）
- **完整游戏框架 / 完整 ECS 大库（entt 等）/ 完整物理引擎 / 完整脚本系统**（最小可玩内核阶段自写最小版，不引大库）
- 任何"会把 RME 的 MVDG/DPA/Page-Slice/K-reflection 创新替换掉"的引擎壳

**规则升级说明：**

第一阶段（v0.1）规则是 "别让依赖污染引擎胚胎"——先逼自己搞清楚哪些是 RME 核心，
哪些是通用基础设施。现在 v0.2 阶段 RME 核心已经明确（MVDG / DPA / Page-Slice /
Frozen Flow Debug View / K-reflection/TPSR / Meshlet/Cluster），规则升级为
"**通用基础设施可以外包，RME 创新核心必须自研**"。

### 2.4 数学约束

`Vec.hpp` 保持小型、清楚、可替换（rme 自己的 Vec2/Vec3/Color/Mat3）。  
`Mat4` / `LookAt` / `Perspective` / `Quaternion` 走 `rme::Camera` 包装的 SimpleMath，  
不要在新代码里直接暴露 `DirectX::SimpleMath::*` 类型到公共头文件。  
仍然不要一开始上 Eigen / GLM。

### 2.5 运行输出

示例程序应输出到：

```text
out/
```

### 2.6 图像输出分类规则（v0.4 起）

RME 把所有渲染图像分成两个互斥类别，**必须明确标注**，不允许混用：

1. **Baseline（几何正确性基准）** ─ 默认模式
   - Camera / FOV / mesh scale / projection 严格按 metadata 渲染
   - 所有 metadata 字段必须诚实反映实际渲染参数（**禁止 metadata 撒谎**）
   - 用途：技术验证、shader regression test、Vulkan 路线对照 golden image
   - 命名后缀：`*_baseline.*` 或文件无后缀但 contact sheet 副标题/参数栏明确写 `[Baseline geometry mode]`

2. **Presentation（视觉展示）** ─ 可选模式
   - 允许 zoom、cube scale、bloom、风格化处理让画面饱满好看
   - 但必须在 contact sheet 上明确标注 `[Presentation mode]` + 额外参数（如 `Presentation Zoom 1.5x`）
   - 用途：README 封面、白皮书插图、对外宣传、招聘材料
   - 命名后缀：`*_presentation.*`

**禁止：**

- 用 presentation 图当 golden image / regression baseline
- 用 baseline 的 metadata 写在 presentation 图上（反之亦然）
- 在同一张 contact sheet 上混 baseline 和 presentation 的子图

**Python prototype 的地位：**

`prototypes/python/` 下的产物属于"探索视觉风格"层级，**不是 golden image**。
C++ CPU renderer (v0.2+) 是几何正确性 baseline。
Vulkan renderer (v0.5+) 必须对齐 C++ baseline，不对齐 Python prototype。

## 3. 当前核心公式

### 3.1 TPSR

```math
I_{out}
=
I_{in}
+
K_0 L_l^2 A^{\gamma/2}
M_{\triangle}(r)
E_{edge}
G_{core}
S_{spec}
```

其中：

```math
r = reflect(-V,N)
```

### 3.2 DPA

```math
D_i = 1 - Q_{actual}(g_i) / Q_{target}(g_i)
```

```math
D_t = sum(A_i D_i) / sum(A_i)
```

加载评分：

```math
Score_load(p) = ΔD_load(p) / (M_p + λ B_p)
```

回收评分：

```math
Score_evict(p) = M_p / (ΔD_evict(p) + ε)
```

### 3.3 Page / Slice / Cluster

```text
Cluster / Meshlet = culling / LOD / draw unit
Page = streaming / VRAM residency / eviction unit
Slice = organization / debug / prefetch unit
```

## 4. 必须保持的项目结构

```text
include/rme/math/
include/rme/geometry/
include/rme/reflection/
include/rme/debug/
src/
examples/
tests/
shaders/
docs/
prototypes/python/
```

## 5. 做任务时的标准流程

每次实现功能时，按以下顺序：

1. 读 README 和白皮书。
2. 确认当前模块属于哪个层级。
3. 修改 C++ header/source。
4. 增加或更新 examples/tests。
5. 构建：
   ```bash
   cmake -S . -B build
   cmake --build build
   ```
6. 运行相关测试/示例。
7. 写清楚输出文件与结果。

## 6. 当前推荐下一步

优先级从高到低：

1. `rme_cube_report` 输出更接近 Python 版的六 pass 报告图。
2. `rme_dpa_demo` 加强 MVDG/DPA 可视化。
3. 增加 `MeshletPacket` bounds/cone 计算。
4. 将 `KReflectPacket` GLSL layout 与 C++ layout 对齐。
5. 添加 CPU 版 golden image 比较工具。
6. 最后再考虑 Vulkan minimal viewport。

## 7. 禁止事项

- 禁止把项目改成“游戏玩法项目”。
- 禁止把 TPSR 改成通用反射总名。
- 禁止删除 Python 原型层。
- 禁止删掉白皮书。
- 禁止把 Page 回收退回整模型回收。
- 禁止在没有必要时引入大型第三方库。
- 禁止只写片段不落地。
- 禁止绕过 DPA/MVDG 核心调度概念。

## 8. 交付格式

给用户的交付必须包含：

- 改了哪些文件；
- 如何构建；
- 如何运行；
- 输出在哪里；
- 当前还没做什么；
- 下一步建议。

## 9. 一句话提醒

RME 当前不是“做游戏”，而是在做：

> **一个以画面稀释率为反馈信号，以虚拟几何为填补手段，以 Page/Slice 为显存管理单位，以 Meshlet/Cluster 为几何执行单位，以 K-reflection/TPSR 为局部反射模块的现代流式几何引擎原型。**
