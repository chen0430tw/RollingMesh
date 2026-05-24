# RollingMesh Engine（RME）技术白皮书 v0.1

**副标题：以多取景稀释网格驱动的虚拟几何、Page 驻留与局部反射引擎原型**

**作者：430**  
**版本：v0.1-draft**  
**状态：Python 原型验证完成，C++20 / Shader 迁移准备阶段**

---

## 0. 摘要

**RollingMesh Engine（RME）** 是一个面向现代实时图形、虚拟几何与自研引擎底层的实验型游戏引擎项目。它不以“先做完整游戏编辑器”为起点，而是从最关键的图形管线细胞开始：几何切簇、Page/Slice 驻留、画面稀释评估、局部反射模块、CPU Debug Renderer 与未来 GPU-driven 管线。

RME 的核心目标是：

> **让几何、显存、反射与可见性调度以连续、低跳变、低浪费的方式运行，使画面不再像离散加载的幻灯片，而像一扇由底层数据流实时维持的现实窗口。**

当前 RME 已经完成两类关键原型：

1. **Raster-TPSR / K-reflection module**  
   通过球面反射、K 结构体与三角形 shape module 跑通可迁移的局部反射 shader 原型。

2. **Clusterized Geometry / Page-Slice / MVDG Debug View**  
   通过 Python CPU 可视化验证 meshlet/cluster、Page 回收、Slice 分组、DPA 画面稀释调度与引擎报告式 cube shading pass。

RME 当前不追求一次性实现完整 Vulkan 引擎，而是建立一套可逐步迁移到 C++20、GLSL/HLSL、Vulkan/DX12 的最小技术骨架。

---

## 1. 核心定位

RME 不是传统的“拖组件游戏引擎”，也不是单纯的图形 Demo。它更接近一个以底层图形系统为起点的现代自研引擎原型。

它关注的问题包括：

- 大规模几何如何切成可调度的 meshlet / cluster；
- 显存资源如何按 Page 而非整模型管理；
- 远景、近景、缺页、HLOD、Proxy 如何统一评价；
- 如何用画面稀释率衡量当前帧质量损失；
- 如何加载最能降低画面稀释的 Page；
- 如何回收最不影响画面的 Page；
- 如何把反射参数压进 K 结构体并迁移到 shader；
- 如何用 Debug Viewport 表达底层数据正在流动的状态。

一句话定义：

> **RME 是一个以画面稀释率为反馈信号、以虚拟几何为填补手段、以 Page/Slice 为显存管理单位、以 Meshlet/Cluster 为 GPU 执行单位、以 K-reflection/TPSR 为局部反射模块的现代流式几何引擎原型。**

---

## 2. 设计哲学

RME 的核心设计哲学可以概括为四句话：

1. **不要整模型粗暴加载。**  
   RME 以 Page 为显存驻留单位，以 Cluster/Meshlet 为几何执行单位。

2. **不要盲目堆高精度。**  
   高精 Page 只有在能显著降低画面稀释时才值得加载。

3. **不要让画面破洞。**  
   高精 Page 缺失时必须使用 HLOD、Proxy 或 Parent Cluster 兜底。

4. **不要把所有算法拆成过重计算图。**  
   能局部化、光栅化、结构体化的模块应尽量压缩到 pass / shader / debug renderer 中。

---

## 3. 总体架构

RME 当前的新版总架构如下：

```text
World Region
→ World Cell
→ Slice
→ Page
→ Cluster / Meshlet
→ MVDG 多取景稀释网格
→ DPA 画面稀释比例分配
→ Page Residency / Eviction
→ GPU Meshlet Culling
→ Indirect Draw
→ K-reflection / TPSR
→ Frame Output
```

总公式可写成：

\[
F_t
=
Draw
\circ
KReflect
\circ
MeshletCull
\circ
Residency
\circ
DPA
\circ
MVDG
\circ
VirtualGeometry
\circ
WorldCell(W_t)
\]

其中：

- \(W_t\)：当前世界状态；
- \(F_t\)：当前输出帧；
- \(MVDG\)：多取景稀释网格；
- \(DPA\)：画面稀释比例分配；
- \(KReflect\)：K-reflection 反射模块；
- \(TPSR\)：K-reflection 中的三角形反射 shape module。

---

## 4. 分层说明

### 4.1 World Region 层

World Region 是大世界持久化与粗粒度地图组织单位，类似开放世界中的大区块。

职责：

- 地图大区块；
- 磁盘文件组织；
- 资源包；
- 大范围预取；
- 持久化；
- 存档边界。

Region 不直接参与显存回收，也不直接执行渲染。

---

### 4.2 World Cell 层

World Cell 是运行时空间加载单位。

它由玩家位置、相机方向、速度、任务源、触发器等 streaming sources 激活。

```text
玩家位置 / 相机方向 / 任务源 / 车辆速度
→ 激活附近 Cell
→ 预取前方 Cell
→ 冷却远离 Cell
```

职责：

- 大世界运行时分区；
- 玩家附近激活；
- 任务区域激活；
- 场景实体绑定；
- HLOD / Proxy fallback；
- streaming source 管理。

---

### 4.3 Slice 层

Slice 是 RME 自己的中间组织层。

它不是渲染最小单位，也不是显存分配单位，而是：

> **空间、资产、Page 的调度分组单位。**

职责：

- 把 Cell 内几何切成若干方向性/区域性切片；
- 管理 Page 组；
- 提供 debug view；
- 聚合稀释统计；
- 辅助预取；
- 辅助回收。

示例：

```text
Cell
→ front_slice
→ side_slice
→ roof_slice
→ interior_slice
```

---

### 4.4 Page 层

Page 是 RME 的显存与 I/O 单位。

这是 RME 吸收虚拟几何 / Nanite 类思想后的关键改动。

```text
Page = streaming / residency / eviction unit
```

职责：

- 压缩几何数据；
- GPU residency；
- 显存池管理；
- 异步加载；
- 回收；
- fence 安全释放；
- proxy / parent fallback。

RME 不按整模型回收，也不按单个 cluster 乱回收，而是：

```text
Cluster / Meshlet = culling / LOD / draw unit
Page = streaming / residency / eviction unit
Slice = organization / debug / prefetch unit
```

---

### 4.5 Cluster / Meshlet 层

Cluster / Meshlet 是几何执行单位。

职责：

- bounds；
- normal cone；
- screen error；
- GPU culling；
- material id；
- draw packet；
- indirect draw。

Page 装载 Cluster，Cluster 被 GPU 剔除和绘制。

---

## 5. MVDG：多取景稀释网格

### 5.1 直觉

RME 不把屏幕看成一个单一画面，而是看成许多小型取景器组成的大画面。

每个取景器都在问：

- 这个区域缺不缺几何？
- 当前画质有没有被稀释？
- 它和其他取景器是不是在重复看同一类内容？
- 是否需要加载新的 Page？
- 是否可以用 Proxy 或 HLOD 维持？

这就是：

# MVDG  
# Multi-Viewport Dilution Grid  
# 多取景稀释网格

---

### 5.2 数学定义

把屏幕切成一组小取景器：

\[
G=\{g_1,g_2,\dots,g_n\}
\]

每个 \(g_i\) 有目标质量：

\[
Q_{target}(g_i)
\]

实际质量：

\[
Q_{actual}(g_i)
\]

定义稀释度：

\[
D_i
=
1-
\frac{Q_{actual}(g_i)}
{Q_{target}(g_i)}
\]

当 \(D_i=0\) 时，该取景器达到目标质量。  
当 \(D_i\to1\) 时，该区域严重稀释。

整帧稀释率：

\[
D_t
=
\frac{
\sum_i A_iD_i
}{
\sum_i A_i
}
\]

其中 \(A_i\) 是该取景器的面积或重要度权重。

---

## 6. 虚拟几何与画面稀释的互补

RME 通过两个机制共同决定是否加载 Page：

```text
Virtual Geometry：看哪里缺
DPA / MVDG：看哪里值得补
```

### 6.1 虚拟几何负责填补空间

虚拟几何解决的是空间缺口：

- 远处只有轮廓；
- 近处缺细节；
- 建筑窗格没有展开；
- 地面裂缝没有出现；
- 反射区域没有结构。

它的作用是：

\[
\text{缺空间} \Rightarrow \text{补 Page / Cluster}
\]

---

### 6.2 DPA 负责减少无效重复

DPA 解决的是重复补细节的问题：

- 多个取景器都在看同一面墙；
- 多个 Page 都在补同类窗格；
- 多个高精 LOD 提供重复细节；
- 显存被堆在同模板结构上。

它的作用是：

\[
\text{重复补} \Rightarrow \text{降优先级}
\]

---

### 6.3 最终 Page 评分

\[
Score(p)
=
\frac{
\Delta D_{empty}(p)
+
\alpha \Delta D_{quality}(p)
-
\beta R_{redundant}(p)
}{
M_p+\lambda B_p
}
\]

其中：

- \(\Delta D_{empty}(p)\)：补空间收益；
- \(\Delta D_{quality}(p)\)：降低稀释收益；
- \(R_{redundant}(p)\)：重复取景惩罚；
- \(M_p\)：显存成本；
- \(B_p\)：带宽成本。

---

## 7. DPA：画面稀释比例分配

DPA 是 RME 当前最核心的 Page 调度算法。

# DPA  
# Dilution-Proportional Allocation  
# 画面稀释比例分配

### 7.1 加载收益

加载 Page \(p\) 后，整帧稀释率从 \(D_t\) 降到 \(D_t^{+p}\)：

\[
\Delta D_t^{load}(p)
=
D_t-D_t^{+p}
\]

加载评分：

\[
Score_{load}(p)
=
\frac{
\Delta D_t^{load}(p)
}{
M_p+\lambda B_p
}
\]

优先加载：

\[
p^*
=
\operatorname*{argmax}_p Score_{load}(p)
\]

---

### 7.2 回收收益

回收 Page \(p\) 后，整帧稀释率从 \(D_t\) 增加到 \(D_t^{-p}\)：

\[
\Delta D_t^{evict}(p)
=
D_t^{-p}-D_t
\]

回收评分：

\[
Score_{evict}(p)
=
\frac{
M_p
}{
\Delta D_t^{evict}(p)+\epsilon
}
\]

优先回收：

\[
p^*
=
\operatorname*{argmax}_p Score_{evict}(p)
\]

即：

> **释放显存多、画面损失小的 Page 优先回收。**

---

## 8. HLOD / Proxy 保底

RME 不允许高精 Page 缺失导致画面空洞。

实际质量定义为：

\[
Q_{actual}
=
\max(
Q_{residentPage},
Q_{HLOD},
Q_{proxy},
Q_{cellFallback}
)
\]

稀释度：

\[
D_i=
1-
\frac{
Q_{actual}
}{
Q_{target}
}
\]

这意味着：

```text
高精 Page 缺失
→ 使用 HLOD / Proxy / Parent Cluster
→ 画面有稀释但不破洞
→ 异步请求高精 Page
```

这也是 RME 面向开放世界时保持连续性的关键。

---

## 9. Page Residency 与显存回收

### 9.1 Residency 状态

```cpp
enum class RMEResidencyState {
    NotResident,
    RequestQueued,
    Streaming,
    Resident,
    EvictCandidate,
    EvictPendingFence
};
```

### 9.2 回收原则

回收不是按整模型，也不是按单 cluster，而是按 Page：

\[
p_{\text{evict}}
=
\operatorname*{argmax}_{p\in SafeResident}
\frac{
M_p
}{
\Delta D_t^{evict}(p)+\epsilon
}
\]

同时必须满足 GPU fence 安全：

\[
CurrentFrame > SafeReleaseFrame(p)
\]

否则只能进入：

```text
EvictPendingFence
```

---

## 10. K-reflection 与 TPSR

### 10.1 通用 K-reflection 管线

RME 把局部反射统一为：

```text
Generic K-reflection pipeline
    ├── reflect(-V, N)
    ├── energy: K0 * Ll^2 * A^(gamma/2)
    ├── edge/core/spec shaping
    └── shape module
            ├── triangle  -> TPSR
            ├── square    -> softbox/window
            ├── ring      -> ring light
            ├── strip     -> bar light
            └── ellipse   -> ordinary glint
```

### 10.2 TPSR 公式

TPSR 是 triangle shape module。

反射向量：

\[
r=\operatorname{reflect}(-V,N)
\]

TPSR 输出：

\[
I_{out}
=
I_{in}
+
K_0L_l^2A^{\gamma/2}
M_{\triangle}(r)
E_{edge}
G_{core}
S_{spec}
\]

其中 \(M_\triangle(r)\) 是球面三角 mask。

### 10.3 和 DPA 的关系

TPSR 质量也会进入 MVDG 稀释：

\[
D_i
=
w_gD_{geo}
+
w_mD_{mat}
+
w_rD_{reflection}
+
w_tD_{TPSR}
\]

如果三角高光失真，相关取景格稀释率上升，DPA 会提高反射相关 Page 或 Shader 预算优先级。

---

## 11. Frozen Flow Debug View

RME 当前已经形成一种独特的调试视觉语言：

# Frozen Flow Debug View  
# 冻结流调试视图

定义：

> **几何体本身保持静止，但通过 cluster 分区、streaming arcs、tile grid、Page/Slice 标号与稀释网格，让人感觉底层数据正在滚动、加载、回收和调度。**

它不是装饰，而是 RME 的可视化调度语言。

典型元素：

- 静态复杂几何体；
- meshlet / cluster 分区；
- streaming arcs；
- Page / Slice 状态；
- hot / warm / proxy / evict 标记；
- 画面稀释网格；
- 引擎报告式 debug panel。

---

## 12. 当前已完成的原型

### 12.1 Raster-TPSR / K-reflection

已验证：

- 三角形反射可读；
- K 结构体路线成立；
- shape module 可替换；
- 过宽 specular 会导致漫反射化；
- TPSR 必须保持 triangle module 专用。

---

### 12.2 RME CPU Cube Shading Comparison

已通过 Python CPU renderer 生成六个 pass：

1. Wireframe
2. Flat Shading
3. Smooth / Lambert
4. Normals RGB
5. PBR-like Lit
6. Depth / AO

这张图是 RME 的基础渲染管线验收图。

---

### 12.3 Meshlet / Cluster Debug View

已验证：

- 单 cube 可以升级为 clusterized geometry；
- 几何体可被切成 meshlet / cluster；
- streaming arcs 能表达数据流动；
- Frozen Flow 视觉成立。

---

### 12.4 Page-Slice Residency 图

已验证：

```text
Mesh
→ Slice
→ Page
→ Cluster / Meshlet
```

并确认：

```text
Cluster = culling / LOD unit
Page = streaming / VRAM unit
Slice = organization / debug unit
```

---

### 12.5 OPaL / DPA / MVDG 图

已验证：

- OPaL 可以表达正交 Page-LOD；
- DPA 可以简化成画面稀释比例调度；
- 近景 / 远景图能表达 HLOD / Proxy / High-detail Page 关系；
- MVDG 是比扫描线更适合最终架构的调度层。

---

## 13. 数据结构草案

### 13.1 World Cell

```cpp
struct RMEWorldCell {
    uint32_t cellId;
    Bounds bounds;

    uint32_t firstSlice;
    uint32_t sliceCount;

    uint32_t entitySetId;
    uint32_t hlodProxyId;

    float streamingPriority;
};
```

### 13.2 Slice

```cpp
struct RMESlice {
    uint32_t sliceId;
    uint32_t cellId;

    uint32_t firstPage;
    uint32_t pageCount;

    float meanDilution;
    float visibleRatio;
    float redundancy;
};
```

### 13.3 Streaming Page

```cpp
struct RMEStreamingPage {
    uint32_t pageId;
    uint32_t sliceId;

    uint64_t gpuOffset;
    uint32_t compressedSize;
    uint32_t decodedSize;

    float dilutionReduction;
    float evictDilutionCost;
    float priority;

    uint64_t lastVisibleFrame;
    uint64_t safeReleaseFrame;

    RMEResidencyState residency;
};
```

### 13.4 Cluster / Meshlet

```cpp
struct RMECluster {
    uint32_t clusterId;
    uint32_t pageId;

    Bounds bounds;
    Cone normalCone;

    float screenError;
    float geometricError;

    uint32_t materialId;
};
```

### 13.5 MVDG Cell

```cpp
struct RMEDilutionCell {
    uint16_t x;
    uint16_t y;

    float targetQuality;
    float actualQuality;
    float dilution;

    float redundancy;
    float reflectionRisk;

    uint32_t dominantPage;
    uint32_t dominantSlice;
};
```

---

## 14. 每帧流程

```text
1. 更新 World Cell 激活状态
   根据玩家位置、相机方向、速度、任务源决定 active cells

2. 生成候选 Slice / Page
   从 active cells 中找出可见或即将可见的 pages

3. GPU / CPU 估计可见性
   使用 meshlet bounds / proxy / HLOD 粗估可见贡献

4. 更新 MVDG
   把屏幕切成小取景器，计算每格 target quality / actual quality

5. 计算 Frame Dilution
   得到 D_t 和各 page 的 dilution contribution

6. DPA 加载调度
   加载最能降低画面稀释且成本最低的 pages

7. DPA 回收调度
   回收释放显存多且画面稀释增加最少的 pages

8. HLOD / Proxy fallback
   对缺失高精 page 的区域，使用 parent/proxy 保底

9. Meshlet GPU Culling
   对 resident pages 内的 clusters 做 GPU culling

10. K-reflection / TPSR
   对需要反射的区域执行 shape module 反射

11. Indirect Draw / Frame Output
   输出最终帧
```

---

## 15. 与现有引擎技术的关系

RME 不是凭空孤立的技术方向，而是位于以下现代图形学谱系中：

- Virtual Geometry / Nanite-like cluster streaming；
- Meshlet / Mesh Shader；
- GPU-driven rendering；
- Page-based residency；
- HLOD / Proxy fallback；
- World Partition / Cell streaming；
- Tile / clustered screen-space evaluation；
- Local shader packet / K-reflection。

RME 的特色在于：

> **把虚拟几何、Page/Slice 驻留、画面稀释率、多取景调度与 K-reflection/TPSR 放进同一个自研引擎生长线。**

---

## 16. 近期路线图

### v0.1：Python 可视化原型

已完成：

- TPSR / K-reflection；
- Cube Shading Pass；
- Meshlet / Cluster Debug View；
- Page-Slice Residency；
- OPaL / DPA / MVDG 可视化。

---

### v0.2：C++ CPU Debug Renderer

目标：

- 迁移 cube shading pass；
- 迁移 clusterized geometry debug view；
- 实现 PPM / PNG 输出；
- 建立 C++ 版 `Vec3 / Mat4 / Mesh / Cluster / DebugRasterizer`。

---

### v0.3：Page / Slice / DPA 数据结构

目标：

- 实现 `RMEWorldCell`；
- 实现 `RMESlice`；
- 实现 `RMEStreamingPage`；
- 实现 `RMECluster`；
- 实现 `RMEDilutionCell`；
- 写 CPU 版 DPA 调度器。

---

### v0.4：K-reflection Shader

目标：

- 将 `KReflectPacket` 接入 GLSL/HLSL；
- 验证 TPSR triangle module；
- 用 Python golden image 对照 shader 输出。

---

### v0.5：Vulkan Minimal Viewport

目标：

- Window；
- Vulkan Instance；
- Device；
- Swapchain；
- Vertex Buffer；
- Index Buffer；
- Basic Pipeline；
- Draw Meshlet Debug Geometry。

---

### v0.6：GPU Meshlet Culling + Indirect Draw

目标：

- resident page 内 meshlet culling；
- bounds / cone 测试；
- compact visible list；
- indirect draw command buffer；
- 初步 GPU-driven rendering。

---

## 17. 风险与边界

当前 RME 仍处于原型期，需注意：

- Python 图像原型不等于实时引擎性能；
- MVDG/DPA 需要 C++ 版实现后才能验证实际成本；
- Page/Slice 结构要避免过度复杂化；
- K-reflection/TPSR 目前是局部 shader module，不应过早扩大成全局反射系统；
- Vulkan 阶段不要一次性加入 FrameGraph、Meshlet、DPA、TPSR 全部功能；
- 先做 CPU Debug Renderer，再做最小 Vulkan viewport。

---

## 18. 结论

RME 当前已经从“概念引擎”进入“可视化技术细胞”阶段。它的核心不再是单纯做一个 meshlet demo，也不是只做一个 TPSR 反射效果，而是逐步形成了一套完整的现代流式几何引擎逻辑：

> **World Cell 负责大世界空间；Virtual Geometry 负责填补几何；MVDG 负责评估画面稀释；DPA 负责加载与回收决策；Page/Slice 负责显存和组织；Meshlet/Cluster 负责 GPU 几何执行；K-reflection/TPSR 负责局部反射质量。**

RME 的当前最小核心可以压缩为：

\[
\boxed{
RME
=
VirtualGeometry
+
MVDG
+
DPA
+
PageResidency
+
MeshletCulling
+
KReflection
}
\]

最终一句话：

> **RME 用虚拟几何补空间，用多取景稀释网格判断补得值不值，用 DPA 选择最能降低画面稀释的 Page，用 Page Residency 管显存，用 Meshlet Culling 执行绘制，用 K-reflection/TPSR 处理局部反射，从而构建一种既连续流动又可控节省的现代自研游戏引擎原型。**

---

**By: 430**
