# 曲率弹性与网格接触

这是可选的 CPU XPBD 薄壳参考实现，连接在 MMD 最终蒙皮之后。它补充材料恢复与自由顶点接触响应，不能用“加入曲率”概括成任意模型的一次性无穿透保证。

## 模型与边界

- 面内约束：`(G00-G00_rest)/(2 G00_rest)`、`(G11-G11_rest)/(2 G11_rest)`、`(G01-G01_rest)/sqrt(G00_rest G11_rest)`。三分量独立柔度，对应对角的度量应变能；没有实现完整各向异性织物、泊松耦合或体积 FEM。
- 每顶点质量为相邻参考三角形面积的三分之一乘面密度。独立设置 mobility=0 为运动学绑定；开边界不自动钉住、不凭空补邻面。
- 共享边的有向二面角 theta，由 `atan2(e_hat·(n0×n1), n0·n1)` 得到。参考双单元高度 `h=2(A0+A1)/(3L)`，离散曲率变化为 `wrap(theta-theta_rest)/h`，权重为 `L*h`。非零参考曲率会保留，不强制把所有面展平。
- 十二个坐标的前向自动微分给出解析链式导数，无每迭代有限差分。XPBD 每子步清零乘子，同一子步的迭代保留乘子，用 `alpha=compliance/dt²`。
- 退化参考面不生成弹性约束；退化铰链返回显式 invalid。非流形边或不一致绕序会报错，要求资产预处理。UV/材质重复顶点按独立拓扑处理，不擅自焊接不同蒙皮权重。
- 参考面积与曲率来自启用时的姿势；动画提供附着目标，不逐帧重写材料参考形状。循环重置清除速度历史；改变放置/尺度会重建参考。

## 接触与响应

1. BVH `nearPairs()` 给出带厚度的扫掠候选，接触与拓扑邻接分开。
2. 顶点—面和边—边最近特征进行线性顶点轨迹上的保守推进。只检查顶点会漏掉纯边—边相交，因此两类都实现。
3. 接触约束 `n·sum(coeff_i*x_i)-thickness >= 0` 使用双方顶点逆质量求解，乘子钳为非负，并加入受法向乘子限制的切向摩擦。
4. 每轮弹性修正后追加新特征，保留已经生成的接触乘子。速度由最终位置更新，附带指数阻尼。
5. 外部障碍可以是运动学三角网格；自接触中的两侧自由顶点都会修正。MMD 未选材质作为运动学身体，不能反向推动骨骼/Bullet 刚体；Sparks 仍不会给壳施加反作用。

有限迭代可能留下残差。`penetration` 仅指当前活动约束及地面的最大残差，不是对任意网格交叠深度的全局证明。推进上限 96、候选/约束预算及残差都会报告；高速弧形骨骼轨迹只以采样间线性运动近似。初始深度自交、几何退化、严重附着冲突不保证完全解开。

### 接缝与参考邻域过滤

选一个 MMD 材质时，与未选材质共享的顶点固定在蒙皮目标，避免接缝撕裂。身体和衣料的共享索引邻接面不互撞。

`ElasticConfig.restFilterDistance` 默认 0，不额外排除参考邻域。两个视口的 `ElasticOptions` 默认 0.004 世界单位，以避免高密度资产的近邻/重复表面互相排斥；这是**明确的碰撞过滤**：参考特征距离小于该值的配对以后也不碰撞，不能把它的零残差当成所有接触都解决。`rest_filtered` 输出本帧过滤尝试数，不是唯一配对数。缓存最多四倍 contactBudget 项。

`--elastic-rest-filter=0` 禁用这一额外过滤。在 Gene 上衣试验中，未使用参考过滤的早期结果有约 6 mm 活动约束残差，不能宣称全部解决；开启过滤后的一组短动画为零活动接触，这只验证了稳定和过滤生效。

## 引擎接入

```text
C#/VMD/IK/Bullet → CPU 蒙皮/形变 → ElasticSurface → 最终 vertices()
                                           ├→ MMD 渲染/描边/MME 重绘
                                           └→ Sparks 动态网格碰撞上传
```

功能默认关闭，可按材质选择。材质编号由资产决定，不能假定所有模型编号相同。Gene 的 7 为 top.png（7778 面），11 为 extra.png（192 面）。

```powershell
# 较小区域验证整个链路；CPU 壳并非 GPU 求解器
.\build_msvc\mmd_viewer.exe --backend=d3d12 --elastic-material=11 --elastic-report
.\build_msvc\rhi_viewer.exe --backend=vulkan --mmd --elastic-material=11 --elastic-report --sparks

# 指定曲率柔度；值越大越软，0 是硬约束
.\build_msvc\mmd_viewer.exe --elastic-material=7 --elastic-bend=0.00001 --elastic-stretch=0.0000001 --elastic-attachment=0.000001
```

其他参数：`--elastic` 全网格、`--elastic=0` 关闭、`--elastic-thickness=0.002`、`--elastic-self=0/1`（不影响身体障碍）、`--elastic-rest-filter=0.004`。全网格薄壳不适合作为整个关节角色的默认物理配置。

## 验证与性能

- `test_elastic_surface`：解析曲率梯度与独立有限差分误差约 1.4e-5；刚体不变性、开边界、参考曲率、退化处理、折叠恢复/弯曲消融、拉伸剪切恢复、双层高速穿越、纯边—边扫掠、双向质量守恒、外部障碍、预算与过滤可观测性。
- `test_mmd_elastic`：模拟结果实际进入 Model::vertices()、骨骼不被悄悄改写、重置、缩放重建与关闭。
- `tools/validate_elastic.py`：两个视口 × Vulkan/D3D12，真实 MMD 动画、弹性、粒子网格碰撞与原生校验。结果在 `out/profiling/elastic/`，不能据整进程耗时推断 GPU pass 性能。
- `elastic_probe model.pmx motion.vmd material steps self` 输出参考动画偏差、CPU 总更新时间、约束残差和过滤/推进计数。

本机阶段性测量：Gene 的 192 面材质连同完整身体三角碰撞约 140 ms/帧 CPU 更新；7778 面上衣的一组试验约 2.3 秒/帧。它们含 MMD 更新、CPU 曲率和密集网格碰撞，说明**仍不适合实时全角色默认启用**。需要低分辨率模拟网格、可靠的蒙皮/渲染网格映射、并行化或 GPU 求解后才能压低成本；本轮没有伪称完成这些优化。

最终回归 28/28 通过。四组 12 帧场景中，角色视口两后端均为 624 个本帧接触，房间视口均为 342；活动约束最大残差分别约 1.15e-8、3.16e-8 世界单位，预算与推进上限均未触发，原生校验错误均为 0。两后端截图的 RGB 平均绝对差：角色为 0，房间各通道小于 0.00005（8 bit 色值）。这些是短场景链路/接触验证；最大度量应变误差分别约 0.558、0.394，说明不能把活动接触低残差误称为完整材料解已经收敛。

## 参考

- [Macklin 等，XPBD 原论文](https://matthias-research.github.io/pages/publications/XPBD.pdf)：柔度、乘子和子步迭代关系。
- [NVIDIA PhysX deformables](https://github.com/NVIDIA-Omniverse/PhysX/blob/main/ovphysx/docs/simulation_setup/deformables.md)：表面形变体、绑定点碰撞过滤等工程边界参考。本项目没有调用 PhysX 求解器，也未复制其实现。
- [NVIDIA 参考位置过滤语义](https://docs.omniverse.nvidia.com/kit/docs/omni_physics/107.3/dev_guide/schemas/physxschema.html)：参考距离过滤的用途及显式语义。

TM-AMTS 的 M_A 没有直接加入材料能量，不能声称本次结果证明了一种新的面积耦合材料理论优于已有算法。
