# TM-AMTS 几何、动态蒙皮碰撞与曲率弹性

实现依据用户提供的 Triangle Mesh Area–Metric Tensor System 定义。TM-AMTS 在这里是项目中的研究框架名称，不宣称是已有独立标准或经验证的材料理论。

## 已完成的六元组映射

| 数学对象 | 代码表示 | 当前用途 |
|---|---|---|
| T | `TriangleSurface` 固定索引及参考/前一模拟姿势/当前世界空间顶点 | 蒙皮曲面和运动区间 |
| A | 每个 `FaceMetric.current.area`，隐式对角存储 | 面积测量与诊断 |
| G | 每面 `Metric.gram`，2×2；块对角隐式存储 | 局部长度/夹角及 Gram 重心坐标 |
| C | CSR `offsets/neighbors/weights` | 基于共享索引边的邻接；与接触集合独立 |
| K | `contacts()` / `sweepSphere()` 及 GPU 每粒子接触记录 | 三角形接触和运动面接触 |
| R | 粒子响应 + 可选 `ElasticSurface` XPBD 壳求解 | 粒子仍单向；弹性网格按顶点质量分配接触修正 |

`areaCoupling[k] = weights[k] * sqrt(A_i*A_j)` 对应 M_A。默认共享边权重为 1；可显式修改。不会构造 N×N 稠密矩阵，也不会把邻接当成接触或自动生成弹性力。

## 面积与度量

边矩阵 E=(p1-p0,p2-p0)，每面保存 G=EᵀE，面积 A=0.5 sqrt(det G)。实现用等价的叉积范数计算面积，降低两个接近数相减产生的抵消误差。

面积倍率保存为当前面积/参考面积，等价于 sqrt(det G(t)/det G(0))。参考姿势由首次 `setCollisionMesh` 指定，不必等于资产原始 bind pose。刚体旋转/平移不改变 G，等面积剪切仍会改变 G；测试覆盖了这一区别。

退化/近退化面有明确标志；退化参考面不定义 J，使用 optional 表示，避免除零。碰撞仍可退化为边/点的有限半径查询。`TriangleSurface` 本身仅保存几何；新增的 `ElasticSurface` 在其上定义面积集中质量、面内度量应变及离散曲率弯曲能，详见 [曲率弹性](ELASTIC_SURFACE.md)。

## 三角形—三角形接触

`TriangleSurface::contacts(other, limit, excludeSharedVertices)` 使用 BVH 候选筛选和浮点容差窄相查询：

- 非共面三角形：分离轴检查与交线接触。
- 共面三角形：多边形裁剪，计算真实几何重叠面积；仅边/点接触时面积为 0。
- 退化三角形：降为边/点距离和线段穿面查询。
- 自身查询默认排除共享顶点的面，防止把原有相连关系全部报告为碰撞。
- 接触容量超限返回 `truncated=true`，不会静默声称返回完整集合。

这个 `contacts()` 接口仍是**当前姿势的离散接触查询**，本身不修改网格。可选弹性层另外使用 `nearPairs()`、顶点—面与边—边扫掠特征生成接触约束，并修改自由顶点；不是把离散查询结果直接当成完整连续解算。公开几何入口使用 double 与容差，未使用精确自适应谓词，不保证任意尺度/病态输入的精确判定。

## 粒子—动态蒙皮三角面

两个 RHI 视口现在按以下顺序执行：

```text
C# / VMD / IK / Bullet
→ 最终世界空间蒙皮顶点
→ 每面面积/度量更新与 swept BVH refit
→ 上传前后姿势与 BVH
→ GPU 粒子碰撞及响应
→ 绘制
```

房间视口原先先更新粒子、后更新角色的顺序已修正。碰撞使用最终蒙皮和 morph 顶点，不使用未变形绑定网格，也不使用渲染器的 inward shading normals。

固定拓扑只建一次树，之后更新节点边界；边界覆盖前后姿势的线性顶点轨迹。GPU 用 stackless 遍历，避免每粒子遍历整张网格。上传使用三个独立 slot 和提交 fence 保护，普通帧没有全队列 waitIdle。拓扑重设时才等待并重建资源。

窄相检测包含面、边和顶点的有限半径：

- 静止/近似纯平移三角面：解析球扫掠，分别测试面、边胶囊和顶点球。
- 真正变形三角面：基于最近距离和速度上界的保守推进，最多 96 次。
- 面内接触使用解析面法线，避免球心—接触点短向量的舍入误差被高速响应放大；边/点保留径向法线。
- 响应先减去重心插值得到的表面速度，再按反弹与摩擦处理相对速度，最后加回表面速度。
- 碰撞点随面片剩余运动携带到该子步结束的位置，并沿末端法线分离；不求解该子步剩余的自由运动或多个连续接触。

顶点轨迹按前后采样线性插值，不等于骨骼两次采样间的真实旋转弧线。保守推进极端情况下可能进入保守回退并产生额外接触；这会明确计数和显示，不能视为已证实的精确接触。当前完整角色验证用例未触发回退，但不能推广为所有动画均无回退。

角色是运动学碰撞表面：粒子会被反弹或携带，粒子不会反向推骨骼、衣服或 Bullet 刚体。几何碰撞不按材质透明纹理裁剪孔洞。

## 使用

```powershell
# 角色周围的粒子与实际蒙皮面碰撞
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12 --sparks --sparks-origin=0.15,0.1,0.2

# 青色标记曾与三角面接触的粒子；洋红色标记触发过保守回退的粒子
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=vulkan --sparks --sparks-origin=0.15,0.1,0.2 --sparks-debug-mesh=1 --sparks-mesh-report=1

# 场景中加载的 MMD 角色也使用变形后网格
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12 --mmd --sparks --sparks-origin=4.45,0.1,4.2
```

`--sparks-mesh=0` 关闭三角面碰撞，保留旧有地面/AABB 物理；默认开启，但只有提供网格时才分配动态网格缓冲。`--sparks-mesh-report=1` 在退出时读回诊断，不逐帧读回 GPU。

粒子布局新增 `contact` 四元组：该槽位保留的网格碰撞次数、保守回退次数、最近原始三角面 ID、最近 TOI。重生会清零，所以报告不是整个运行过程的累计接触总数。

## 验证证据

- `test_triangle_surface`：G/面积、刚体不变性、等面积剪切、J、退化、CSR/M_A、非相邻接触、共面重叠面积、边/点接触、运动面 CCD，以及随机 BVH 查询对照逐三角形穷举。
- `test_mesh_particles`（两个后端）：正反面、边/顶点半径、高速穿透、退化边、运动面扫过静止粒子、变形法线、32 层最近面与原始 ID、BVH refit、真实 PMX 骨骼/morph，以及三个上传 slot 的在途复用。
- `surface_probe`：实际 Gene，47106 面、131624 邻接项、32767 BVH 节点；动画网格与测试平面检测到 114 个接触，无截断。
- `tools/validate_mesh_collision.py`：两种视口 × 网格碰撞开/关 × 两后端，8 次完整场景运行。对应后端保留碰撞计数一致：角色 457，房间 442；保守回退均 0，原生校验错误均 0。图像与计数见 `out/profiling/mesh_collision/verification.json`。

```powershell
ctest --test-dir build_msvc -R "test_triangle_surface|test_mesh_particles" --output-on-failure
python tools/validate_mesh_collision.py
.\build_msvc\surface_probe.exe vulkan/assets/MMD/Gene/Gene_light.pmx vulkan/assets/MMD/Gene/motion/01_happy.vmd
```

### 开销与研究结论边界

本机 Release 的 30 帧 CPU 测量中，Gene 面积/度量 + BVH refit 中位数约 5 ms；每姿势上传约 7.60 MB，三个 slot 约 22.8 MB 上传存储。该功能有额外 CPU/GPU 成本，不是性能修复。

验证报告的整进程耗时包含启动、加载和呈现等待，不是 GPU pass 计时，不能据此宣称渲染更快。

几何、接触与粒子响应已经独立验证。曲率弹性层现在有明确质量、柔度与约束，并提供弯曲开/关消融测试；但没有证明“TM-AMTS 比传统材料求解更稳定”。M_A 仍未直接参与材料力，不能把 XPBD 壳的结果当成 M_A 耦合理论得到验证。

## 实现位置与参考

- `include/rme/physics/TriangleSurface.hpp` / `src/physics/TriangleSurface.cpp`：TM-AMTS 几何、CSR、BVH 与 CPU 查询。
- `shaders/rhi/mesh_collision.hlsl`：GPU 连续球—运动三角面查询。
- `src/particles/Sparks.cpp`：上传、同步和响应；`examples/*viewer.cpp`：接入最终蒙皮顶点。
- 用户提供的 TM-AMTS 定义：本项目框架和数学组织规格。
- [PBRT：BVH](https://www.pbr-book.org/4ed/Primitives_and_Intersection_Acceleration/Bounding_Volume_Hierarchies)：层级候选剔除与线性节点组织参考。
- [Shewchuk：稳健几何谓词](https://www.cs.cmu.edu/~quake/robust.html)：几何浮点判定的精度边界；本轮没有引入其精确谓词代码。

现阶段实时接入的是 MMD 的 CPU 最终蒙皮顶点。公开接口可接收其他来源的变形顶点，但尚未连接旧 Vulkan glTF GPU 蒙皮缓冲。
