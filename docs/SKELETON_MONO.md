# 模块化骨骼、ozz 与 Mono

## 本轮完成

- glTF 的每根骨头独立沿父链求世界矩阵，替换为缓存拓扑顺序、SoA 四关节打包及 ozz `LocalToModelJob`。外部关节编号、逆绑定矩阵与原蒙皮权重保持不变。
- 采样与求值工作缓冲复用；含显式 matrix 节点的资产走一次拓扑矩阵求值，保留 shear 等无法用普通 TRS 完整表达的变换。
- MMD 名称查询与当前世界骨骼矩阵、morph 权重缓存；CONTROLOBJECT 不再每个参数都复制完整名称和矩阵数组。原 Saba 的 IK、morph 和 Bullet 求值顺序保留。
- 增加显式骨骼模块装配和本地关节约束，以及真正嵌入 C++ 进程的 Mono/C# 调用。

## 自组装思路如何落地

这里的“超分子”是用户明确的架构类比：小模块通过接口组成更大的结构，并受连接条件约束。实现没有声称模拟化学过程。

`RigModule` 包含一条或多条关节树、具名 `RigPort` 与 `JointLimit`。模块内关节名字局部唯一，装配后成为 `模块/关节`。`RigLink` 指定子模块根端口、父模块端口及显式 mount 绑定变换；端口 kind 必须匹配。原模块内部骨链保留。

装配检查：父子索引、模块/关节/端口名称、端口类型、重复挂接、成环和骨架深度。模块顺序决定稳定的外部关节编号；内部 ozz 深度优先顺序通过映射转换，不能直接拿内部序号替换资产 JOINTS。

`JointLimit.maxRotation` 是相对装配绑定姿势的四元数角度上限（弧度），不是分别限制三个欧拉角。请求姿势先取最短旋转并限幅，再与 rest rotation 合成。`minOffset/maxOffset` 限制相对 rest 的局部平移；默认不允许拉长骨链。

例子可直接看 `tests/test_rig_modules.cpp`：arm 在 body 之前声明，通过 shoulder 端口装配；请求 90° 时受 45° 约束，手端世界坐标自动沿父链更新。

这是**显式装配与姿势约束**，不是自动给任意网格生成骨架/权重。现有 PMX/glTF 不会被自动重挂父节点。改变它们的绑定拓扑还需要明确映射、重新计算逆绑定与检查蒙皮结果。运行时热插拔、碰撞避让、关节扭转/摆动分离、闭链约束和自动重定向尚未实现。

## 行业实现与来源

使用 [ozz-animation 0.17.0](https://github.com/guillaumeblanc/ozz-animation/releases/tag/0.17.0)，固定 commit `744eb9d99f606eda849acb0b1204f7a3dc20bca1`，MIT 许可保留在 `third_party/ozz`。实际替换的是 [LocalToModelJob](https://github.com/guillaumeblanc/ozz-animation/blob/744eb9d99f606eda849acb0b1204f7a3dc20bca1/include/ozz/animation/runtime/local_to_model_job.h)，并非只引用思路。

glTF 的 LINEAR/STEP/CUBICSPLINE 和局部 TRS crossfade 仍由现有采样器负责；没有把资产离线转换为 ozz 压缩动画。骨架最多 1024 个参与求值节点，当前包装层深度限制 512（含 mesh/辅助节点），超过会明确拒绝导入。一个实例的可变缓冲仅供单线程求值。

没有直接用网格抽稀去“优化绑骨”：骨骼 ID 是离散编号，不能按连续属性插值。参考 [meshoptimizer 维护者对蒙皮简化的讨论](https://github.com/zeux/meshoptimizer/discussions/973)。本轮未引入抽稀库，也没有减少角色三角形或渲染 pass。

## Mono/C# 使用

按 [Mono 官方嵌入 API](https://www.mono-project.com/docs/advanced/embedding/) 初始化运行时、加载程序集、注册 internal calls 并 invoke 托管方法。Mono 是可选构建项，SDK 不入库。

```powershell
# 仅下载验签并解包到 out/toolchains，非系统安装
powershell -File tools/setup_mono.ps1
cmd /c build_msvc.bat

# 使用已有本地 SDK 时设置 CMake 的 RME_MONO_ROOT；可用 RME_ENABLE_MONO=OFF 关闭
.\build_msvc\mmd_viewer.exe --backend=d3d12 --script=build_msvc/scripts/RigScript.dll
.\build_msvc\mmd_viewer.exe --backend=vulkan --script=build_msvc/scripts/RigScript.dll
```

`scripts/RigScript.cs` 编译为 `build_msvc/scripts/RigScript.dll`。入口必须为 `static void Rme.RigScript.Update(float time,float dt)`。接口支持名称查骨、四元数本地旋转增量、morph；同一桥接可驱动 PMX 或 `ModularRig`。

每次 Update 的编辑先暂存，托管调用成功后才提交；异常不会提交该次骨骼/morph 编辑。索引、时间、NaN/Inf、零四元数和方法签名均检查；PMX 的旋转增量在 motion/morph 后、原生 IK/物理前应用。模块化目标还会经过关节限幅。模型必须比 host 活得久，调用固定在创建运行时的线程。

该 host 运行本地可信 C#，不是安全沙箱；托管静态变量/外部 I/O 不在姿势暂存范围内。后续已加入独立域卸载、源码热应用和引擎内编辑器，见 [Mono 编辑器](MONO_EDITOR.md)。示例 fallback 到第 0 根骨头，不代表为任意角色自动识别了正确头骨。

使用官方归档 Mono 6.12.0.206 x64，安装包已验签。官方 [下载页](https://www.mono-project.com/download/stable/) 已说明项目维护转交及 .NET 迁移建议；按本次需求保留 Mono，并隔离在可选模块中。

## 验证与性能边界

- `test_skeleton`：乱序父节点、多根树、稳定编号、矩阵/shear 路径、非法拓扑与非有限数；实际 Fox 的 3 段动画共 360 个姿势与原 cgltf 父链求值对照，矩阵最大误差 `4.76837e-7`。
- `test_animation`：五种测试动画的插值、混合和旧求值参考对照。
- `test_rig_modules`：接口装配、子模块先于父模块、转角/位移约束、连接错误、环与复位。
- `test_mono`：实际 PMX 骨骼旋转 90°、morph 和顶点变形、不累积、托管异常不提交姿势、非法签名，以及同一 C# 请求在模块化骨架中被限到 45°。
- 本机 Release，Fox 完整采样与 palette 生成交替测 6 轮：ozz 约 `9.66 µs/pose`，原父链约 `11.61 µs/pose`，耗时减少约 17%。基准随机器/负载变化，不作为测试通过阈值。
- `python tools/validate_skeleton_mono.py`：真实 Gene，90 帧，两后端有/无脚本共四次运行。脚本确实改变图像；Vulkan/D3D12 对应图像 MAE 为 0，原生校验错误均 0。输出 `out/profiling/skeleton/`。
- 当前 CTest 全部 20 项通过，包括已有双后端 MME/MRT/CONTROLOBJECT 测试。

以上 CPU 求值收益不等于解决角色 GPU 渲染掉帧；本轮没有减少投影、描边或三角形。MMD 仍由原生 Saba CPU 蒙皮求值，不是换成 ozz GPU 蒙皮。

引擎内源码编写、编译应用及错误恢复：[Mono 编辑器](MONO_EDITOR.md)。
