# FrameGraph / 双后端 RHI

当前主渲染循环已经执行 FrameGraph，图像屏障由 Vulkan RHI 状态层生成。
旧 `vk_viewport` 继续使用这层适配器。新增的 `RenderDevice` 是拥有资源的公共 RHI，
缓冲、纹理、管线、材质绑定、绘制、计算与提交都有 Vulkan / D3D12 实现；
`rhi_viewer` 用同一份场景代码运行两个后端。旧视口的全部效果尚未迁入公共视口。

## 已接入的真实 pass

```mermaid
flowchart LR
    Shadow --> Scene
    Scene --> Depth[AO depth reconstruction]
    Depth --> AO[AO evaluate]
    AO --> AH[AO bilateral H]
    AH --> AV[AO bilateral V]
    Scene --> Bright[Bloom bright]
    Bright --> BH[Bloom H]
    BH --> BV[Bloom V]
    AV --> Composite[Composite and UI]
    BV --> Composite
    Scene --> Composite
    Composite --> Present
```

完整配置执行 10 个 pass；关闭 AO 为 6 个；关闭阴影为 9 个；同时关闭为 5 个。
Present 是最终资源状态转换，不另计绘制 pass。AO 深度重建结果也提供给合成调试视图。
Bloom 的 ping/pong 读写复用会形成 RAW/WAR/WAW 依赖，不能只按最后一个写入者排序。

## 实现入口

- `include/rme/render/FrameGraph.hpp`、`src/render/FrameGraph.cpp`：后端无关的图编译与执行。
- `include/rme/rhi/RHI.hpp`：纹理句柄、资源状态、CommandList 屏障/标记契约，无 Vulkan/Win32 类型。
- `vulkan/vulkan_rhi.*`：状态到 Vulkan layout/stage/access 的映射、句柄 generation 校验。
- `vulkan/renderer_frame.cpp`：真实 pass 注册、按交换链图像及功能开关缓存图程序。
- `vulkan/renderer_ao.cpp`：AO 四个独立 pass 的后端命令录制。

FrameGraph 会检查：空/越界资源、未初始化读取、重复别名导入、同 pass 的纹理反馈、
读写状态不匹配、显式依赖循环。它提供稳定拓扑排序、保守的死分支裁剪、资源首次/最后
使用区间、DOT 导出。声明按注册顺序定义资源读写历史；不支持向前引用尚未产生的内容。

DOT 中实线是 pass 依赖，虚线是资源读写。重用的 ping/pong 纹理可能令资源虚线构成环，
这不代表 pass 执行依赖有环；资源使用区间会写在资源节点中。

## 同步与生命周期

图管理的原生 render pass 的 initial/final layout 均保持 attachment 状态，不再隐式
转换成 sampled/present 状态，也不再由旧 external subpass dependency 同时管理依赖。
执行图时，Vulkan RHI 在 pass 前根据声明状态插入 `vkCmdPipelineBarrier`。
同状态的写后写仍生成屏障；纯读后读不生成冗余屏障。

交换链 acquire 等待使用 COLOR_ATTACHMENT_OUTPUT；首次 UNDEFINED -> color 的屏障也从
此阶段衔接等待，不能用 TOP_OF_PIPE 绕过 acquire。最终通过显式 color -> PRESENT 转换。
阴影贴图在初始化时清为全亮，因而第一次启动就关闭阴影也有合法的采样内容和布局。

纹理注册表借用现有资源，只覆盖当前单 mip / 单 layer 的帧目标。资源分配和销毁仍由
原所有者负责。窗口重建前等待现有 GPU 使用结束，清除缓存和注册表、递增 generation，
旧句柄会被拒绝；新目标导入后重编译图。普通帧复用缓存，不每帧重新分配/编译拓扑。

目前为单 graphics queue；缓冲、静态材质贴图和 HUD 上传保留既有同步。资源区间仅用于
检查和观察，尚未实施 transient 显存池/别名、多队列调度或细分 subresource 跟踪。

## 验证与复现

```powershell
cmd /c D:\RollingMesh\build_msvc.bat
python D:\RollingMesh\tools\validate_framegraph.py
$env:VK_VALIDATION_VALIDATE_SYNC='true'
python D:\RollingMesh\tools\validate_session.py --exe D:\RollingMesh\build_msvc\vk_viewport.exe
```

`validate_framegraph.py` 对完整、无 AO、无阴影、两者关闭、1x MSAA、2x MSAA 六种配置
开启 Khronos 同步校验，并检查图缓存没有每帧重编译。输出在 `out/profiling/framegraph/`。
`RME_FRAMEGRAPH_DUMP=<path.dot>` 可导出当前图；此路径的父目录需要已存在。

迁移前后固定相机/时间的 BMP SHA-256 完全一致：
`C3D4B1FA180BB160D0DFF0011E8F08757C2CB56F90BFE2E9175DD6C99C7BCB5C`。
六配置同步校验已通过；完整效果在该验证运行的平均 GPU 帧区间约 0.94 ms。
此数据不是跨机器性能保证，也不能与不同相机、校验或功耗设置的 FPS 直接混用。

CPU 测试包含图依赖/裁剪/生命周期、未初始化读取、循环/反馈/别名拒绝、执行状态导出、
异常时关闭标记，以及 Vulkan RHI 句柄重用/失效/图像 aspect 检查；共 10 个 CTest 目标。

同步映射参考 [Khronos synchronization examples](https://docs.vulkan.org/guide/latest/synchronization_examples.html)，
同步校验开关参考 [LunarG layer configuration](https://vulkan.lunarg.com/doc/view/latest/windows/layer_configuration.html)。

## 拥有资源的 RenderDevice

入口：`include/rme/rhi/RenderDevice.hpp`，实现位于
`src/rhi/{VulkanDevice,D3D12Device}.cpp`，共用资源池在 `ResourcePool.hpp`。
接口没有原生 Vulkan / D3D12 类型；Win32 窗口仅通过 `DeviceDesc::window` 传入。

| 契约 | 两个后端的实现 |
|---|---|
| Buffer | DeviceLocal / Upload / Readback，顶点、索引、常量、storage、indirect 用途 |
| Upload / readback | staging 上传、偏移更新、边界检查、GPU 完成后 CPU 读回 |
| Texture | 自有纹理与借用交换链目标，格式、采样数、RGBA8 上传和完整 mip 链 |
| Pipeline | 图形 / 计算管线，顶点布局、目标格式、深度、剔除、混合与常量 |
| Bindings | 纹理、独立 sampler、常量缓冲、只读 / 可写 structured buffer |
| Commands | 屏障、rendering、绑定、常量、索引 / 非索引 / 实例 / 间接索引绘制、dispatch、buffer copy |
| Queue / Fence | 显式关闭与提交、单调完成票据、等待、两个帧槽及交换链呈现 / resize |
| Lifecycle | generation 句柄拒绝失效 / 异设备资源；命令保留资源及绑定直到 GPU 完成 |

D3D12 使用根签名、PSO、descriptor heap、direct queue、fence、flip-discard
交换链；Vulkan 使用 dynamic rendering、descriptor set、graphics queue 和提交 fence。
原生资源状态由各自后端转换，同状态 storage 写入仍生成 UAV / memory 屏障。
释放句柄立即让它失效；已录制或正在执行的命令通过共享记录保留原生对象。
设备必须活得比其命令列表久。录制 / 状态跟踪在单个 CPU 线程按提交顺序进行，
不支持并行录制或丢弃已改变资源状态的命令；应完成录制并按顺序提交。
`reset()` 等待该命令列表上次提交完成，再重用分配器与资源引用。

初始化上传及 `writeBuffer` 是同步路径：后者写 Upload 内存前等待队列空闲，
写 DeviceLocal 则 staging copy 后等待完成。它保证正确性，但不是异步 streaming 上传器；
大量动态更新需要后续接入批量上传环。缓冲资源使用显式 transition，FrameGraph 目前
自动调度的资源仍是纹理。状态按整个资源跟踪，暂未细分 mip / layer。
当前有多采样 attachment 创建，但尚无公共 resolve 命令；公共视口使用 1x。

## 同源 HLSL 与公共视口

`shaders/rhi/*.hlsl` 同时编译为 SPIR-V 和 DXIL。当前 Windows SDK DXC 不含
SPIR-V codegen，Vulkan SDK DXC 又缺签名模块，因此构建明确使用两者各自支持的目标：
Windows SDK DXC 输出签名 DXIL，Vulkan SDK DXC 输出 SPIR-V。同源代码无须维护两套着色器。

```powershell
cmd /c D:\RollingMesh\build_msvc.bat
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=vulkan
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12
```

程序自动将工作目录设为 `vulkan/`，读取 `scenes/mini.rmscene`，复用现有
OBJ / DFF / GIMI 导入器、车轮装配、纹理和模型落地变换。
方向键转动相机，W/S 调距离，Esc 退出；`--scene=<path>` 指定场景。
`--validation` 启用原生校验；`--hidden --frames=8 --capture=<absolute.ppm>` 用于复现截图。
公共 FrameGraph 为 scene HDR + depth → tonemap → present，同一套绘制代码调用两个后端。
材质包含基础光照、简单环境反射与 cel；它是 RHI 迁移验证入口，不与旧视口效果等价。
旧视口的 AO、shadow、bloom、天空背景、描边、GPU 蒙皮、菜单及音频继续在旧路径工作。

## 实际 GPU 验证

```powershell
D:\RollingMesh\build_msvc\test_render_device.exe vulkan
D:\RollingMesh\build_msvc\test_render_device.exe d3d12
```

测试两者均在真实 RTX 3070 Laptop 上通过：

- DeviceLocal 上传 / 更新 / 复制 / 读回逐字节一致。
- Upload 常量更新、只读 / 可写 storage 绑定、128 个计算输出逐值一致。
- 索引、实例、间接索引绘制；sRGB 纹理 + mip 上传；前后物体的深度遮挡和深度纹理读取。
- FrameGraph 执行；提交后释放资源 / 管线 / 绑定；旧句柄拒绝。
- 28 帧呈现、两个帧槽复用、窗口 resize；两个原生校验层错误均为 0。

公共场景两后端均加载 41 个材质绘制，8 帧后捕获 1280×720 图像，
RGB 平均绝对误差分别约 0.000053 / 0.000050 / 0.000034（8-bit 值）。
少量边缘存在像素差异；不要求跨 API 逐位一致。
截图 / 日志保留在 `out/rhi_*`，含游戏资产的截图不入库。

GPU 集成测试默认不注册到普通 CTest，避免在无显示设备的机器上误失败。
配置 `-DRME_GPU_TESTS=ON` 可注册两个串行测试。既有 10 个 CTest 目标仍用于回归。

## 尚需迁移 / 扩展

1. 逐 pass 迁移旧 Vulkan 完整效果到公共 RHI，同时保留画面对照。
2. 批量异步上传、transient 资源池 / alias、buffer 图依赖、子资源状态和多队列调度。
3. 公共 MSAA resolve、完整材质 / glTF 蒙皮接入、场景级 GPU-driven 调度。
4. 不在本机 Windows 设备上的后端和平台仍需各自真实测试。

## Live2D-driven RHI additions

`BlendState` now exposes separate color/alpha source and destination factors.
`writeUploadBuffer` is nonblocking and checks the buffer's latest GPU-use ticket;
`UploadRing` reuses three Upload buffers after their fences complete. This avoids
per-mesh `waitIdle` while retaining the synchronous `writeBuffer` convenience path.
Vulkan buffer CopyDestination -> CopyDestination also emits a WAW barrier.
The shared Live2D renderer runs mask passes and a model pass on both backends;
see [Live2D integration](LIVE2D.md) for the implementation, controls and tests.
