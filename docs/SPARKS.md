# Niagara 风格 GPU Sparks

这是参考 Unreal Niagara 官方 Sparks 教程结构实现的 RME 原生粒子效果，不依赖 Unreal SDK，也不导入 Epic 资产或 Niagara 二进制。

## 运行

```powershell
# 房间场景：GPU 火花 + 地面和场景 AABB 碰撞
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12 --sparks

# 角色视口：GPU 火花 + 地面反弹；可同时打开已有 C# 编辑器
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=vulkan --script-editor --sparks

# 可调参数示例
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12 --sparks --sparks-rate=600 --sparks-origin=0.65,0.05,0 --sparks-bounce=0.6 --sparks-gravity=-9.81 --sparks-drag=0.35
```

默认关闭；`--sparks` 或 `--sparks=1` 启用，`--sparks=0` 关闭。参数调整本身不隐式启用效果。

| 参数 | 默认 / 范围 |
|---|---|
| `--sparks-rate=N` | 喷泉 900 个/秒；0..20000 |
| `--sparks-capacity=N` | 总池 8192；256..262144 的二次幂 |
| `--sparks-seed=N` | 12345；uint32 随机种子 |
| `--sparks-origin=x,y,z` | 角色视口 `(0.65,0.05,0)`；房间 `(2,0.05,2.5)`，世界坐标 |
| `--sparks-gravity=g` | -9.81，Y 轴加速度，范围 -100..100 |
| `--sparks-drag=d` | 0.35，速度指数衰减系数，0..20 |
| `--sparks-bounce=e` | 0.45，法向反弹系数，0..1 |
| `--sparks-floor=y` | 0，地面高度 |
| `--sparks-smoke=0/1` | 1，独立烟雾部分 |
| `--sparks-burst=0/1` | 1，中心爆发部分 |
| `--sparks-mesh=0/1` | 1，有 MMD 目标时使用实际蒙皮三角面 |
| `--sparks-debug-mesh=0/1` | 0，接触/保守回退着色 |
| `--sparks-mesh-report=0/1` | 0，退出时读取诊断 |

长度使用 RME 场景单位（本场景约为米），不是 Unreal 默认的厘米单位。容量中一半用于喷泉，四分之一用于爆发，四分之一用于烟雾；各部分复用自己的固定槽位。达到容量时覆盖较老粒子，不进行无限分配。

## 实现

参考官方示例的三部分结构：

- 火花喷泉：锥形随机初速度、有限寿命、重力、阻力、反弹，颜色随寿命从亮黄转为橙红并衰减。
- 中心火花：每 2 秒一次、最多 64 个短寿命粒子的爆发。
- 烟雾：低速上升、独立阻力/浮力、随寿命扩大和淡出的半透明 billboard；不是体积流体。

`Sparks::prepare` 通过 RHI compute dispatch 在 GPU 更新固定粒子池，逻辑步长为 `1/120 s`。整数 tick 和发射计数避免随渲染帧率改变出生序列；同一粒子可在一次 dispatch 中推进多个固定步长。平常不将粒子读回 CPU，也没有逐帧 CPU 顶点上传。

阻力按 `exp(-drag*dt)` 衰减，速度使用半隐式更新。碰撞对旧位置到新位置做扫掠点/膨胀 AABB 检测，处理地面、墙和盒子，附带反弹及切向摩擦。每小步只解决第一个接触并保守停在接触处，未求解该步剩余运动时间，也不是完整刚体接触求解器。

绘制是实例化、面向相机的软边四边形；火花沿投影速度拉长，使用加法混合；烟雾用 alpha 混合。使用场景深度检测，不写深度，不会把房间或角色遮挡关系清掉。粒子在角色 pass 后、MME/Live2D 合成前加入输出目标，因此后处理可以作用于它们。

FrameGraph 管理粒子颜色/深度 pass；当前 FrameGraph 只追踪纹理，compute 的存储缓冲依赖通过 RHI 显式 `StorageReadWrite -> ShaderRead` barrier 管理。由于现有 RHI 深度附件接口要求 DepthWrite 布局，图中保守标记深度附件为写依赖；两个粒子管线的实际 depthWrite 均关闭。

## 验证

- Vulkan、D3D12：GPU 重力/阻力/寿命/地面反弹/AABB 碰撞对照 CPU 参考。实测最大物理误差 `1.52588e-5`，阈值 `1e-4`。
- 高速粒子可被薄 AABB 拦住，覆盖穿透风险。
- 同一后端、相同种子和模拟总时长，30 FPS 与 60 FPS 的 GPU 粒子缓冲逐字节一致。
- 验证三部分均产生粒子、实例绘制确实产生像素，深度清为 0 时能完全遮挡粒子。
- `tools/validate_sparks.py`：两个视口 × 开/关/另一种子 × 两个后端，共 12 次实际渲染。脚本驱动角色与粒子同场，原生校验错误为 0；图像差异摘要在 `out/profiling/sparks/verification.json`。

```powershell
ctest --test-dir build_msvc -R test_sparks --output-on-failure
python tools/validate_sparks.py
```

测试和截图输出位于 `out/profiling/sparks`。新测试执行 GPU compute 和图像读回，需要有可用的图形适配器。

## 边界

- 角色窗口和房间中加载的 MMD 目标已接入动态蒙皮三角面碰撞，详见 [TM-AMTS](TM_AMTS.md)。房间另外使用 `.rmscene` AABB（最多 64 个）。未接入的其他模型仍只按原有 AABB/深度方式处理。
- 未实现粒子之间碰撞、粒子对刚体反作用力、SDF/距离场、屏幕空间深度碰撞、体积烟雾/火焰流体或 GPU 排序；烟雾的 alpha 混合未排序。
- 未实现 Niagara 资源格式导入、模块图编辑器或完整 Niagara 功能对等。本轮没有为 C# 增加粒子控制 API。
- 目前两个视口将效果画进 RGBA8 合成目标，亮度会被限制；并非完整 HDR 发光/体积光管线。
- 三角面更新及上传有额外成本，详见 TM-AMTS 的实际测量。这项功能不会修复此前角色渲染性能问题，启用额外 GPU 模拟/绘制会增加开销。

## 官方参考

- [Epic：Niagara Sparks Effect](https://dev.epicgames.com/documentation/en-us/unreal-engine/how-to-create-a-sparks-effect-in-niagara-for-unreal-engine)：喷泉、中心火花和烟雾的多发射器结构。
- [Epic：Niagara Particle Spawn Group](https://dev.epicgames.com/documentation/en-us/unreal-engine/particle-spawn-group-reference-for-niagara-effects-in-unreal-engine)：出生与力/阻力模块概念。
- [Epic：GPU Sprite Effect](https://dev.epicgames.com/documentation/en-us/unreal-engine/how-to-create-a-gpu-sprite-effect-in-niagara-for-unreal-engine)：GPU sprite 模拟的工作流。

RME 的实现代码与 shader 为本项目新增；上述页面用于设计参考。
