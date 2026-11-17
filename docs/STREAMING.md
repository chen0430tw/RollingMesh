# RHI 资产流式加载

检查结果：RME 已有旧 Vulkan viewport 的 page streaming／页驻留实现（`vulkan/viewport/page_streaming.inc`、DPA 调度模型和示例），但此前 `rhi_viewer` 会在启动时同步读取全部 OBJ、DFF/TXD、GIMI 与贴图。现在给当前 Vulkan / D3D12 共用的 RHI viewer 补了**资产级**流式路径，旧同步模式保留。

## 使用

在 `D:\RollingMesh` 运行：

```powershell
.\build_msvc\rhi_viewer.exe --backend=vulkan --stream --stream-report
.\build_msvc\rhi_viewer.exe --backend=d3d12 --stream --stream-report
```

也可以与 `--host` / `--connect=127.0.0.1:7777`、`--preview` 一起使用。`--stream=0` 或不传 `--stream` 保持同步加载；未更改旧 viewport 的开关。

| 参数 | 默认值 | 含义 |
|---|---|---|
| `--stream-radius=25` | 25 | 进入加载范围的 XZ 距离 |
| `--stream-unload-radius=35` | 35 | 已进入范围的资产超过该距离才退出，避免边界抖动 |
| `--stream-budget-mb=256` | 256MiB | 已知资产的逻辑 GPU 驻留／上传预留预算 |
| `--stream-cpu-mb=128` | 128MiB | 已解码完成的 CPU ready 队列数据预算 |
| `--stream-upload-mb=8` | 8MiB | 每帧按整个资产计算的软上传预算 |
| `--stream-report` | 关闭 | 输出提交、卸载、失败和最终统计 |

默认每帧最多提交一个资产。调度中心使用预览相机的目标点；联网默认跟随本机玩家，因此加载范围跟随玩家。地板、墙、箱子及 goal 等基础几何常驻，其余场景 Model / Prop / Gimi 为独立任务。Live2D、独立 MMD 角色、动画数据和联机占位人形仍按原有路径加载，不属于这个池。

## 处理流程

`Dormant → Queued → Loading → Ready → Uploading → Resident`。CPU 或 GPU 提交失败会进入 `Failed` 并报告原因，当前不自动无限重试。

1. 主线程只解析场景清单并创建基础几何；`AssetStream` 的单个后台线程读取文件、解码贴图、放置模型。工作线程不调用 GPU API。
2. 按 XZ 距离优先处理任务，最多两个 ready 资产；CPU ready 字节预算限制完成队列。相机移远后，过期 ready 数据会丢弃；进行中的读取允许完成，但过期结果不提交 GPU。
3. 知道资产解码后的尺寸后，按距离重新计算 GPU 预算准入。优先保留更近且放得下的资产，放不下的资产会抑制，不会每帧反复解码。预算支持上传预留，不能通过多次 takeReady 越过逻辑容量。
4. 渲染线程在 `beginFrame` 前逐个创建资源，成功后才变成可绘制批次。每个批次单独拥有顶点／索引缓冲、贴图、绑定；不会只隐藏 draw 而永远保留句柄。
5. 超出范围或失去预算准入时移除批次。RHI 已提交的命令持有底层资源引用，直到 GPU fence 完成才实际释放；后台 worker 退出时 join 后再销毁捕获数据。
6. 再进入范围会重新读取、解码、上传；不是从无限 CPU 缓存中假装重新加载。旧 DPA / Meshlet 页面调度保持独立，这里使用距离优先的资产调度。

实现文件：`include/rme/runtime/AssetStream.hpp`、`src/runtime/AssetStream.cpp`、`src/runtime/AssetLoad.cpp`，场景接入在 `examples/rhi_viewer.cpp`。

## 预算与性能边界

**这不是完全异步的 GPU copy queue，也不是虚拟纹理／mip tile／meshlet page streaming。** 现有 RHI `createBuffer/createTexture` 上传接口会等待提交完成，纹理 mip 也仍在创建时生成。当前解决的是后台磁盘／解码、资产逐帧到位、距离驻留和正确回收。

单个资产大于 `--stream-upload-mb` 时，允许该帧只提交这个资产，否则它会永远无法加载；该次统计在 `oversized`，所以字节预算是**软预算**。默认场景的 4K GIMI 角色，网格与 mip 贴图估算约 100,382,940 字节，一次提交仍可能卡顿。下一步若要严格限制每帧上传量，需要新增纹理分块 copy 和异步上传完成状态；不能把当前实现说成已经消除所有加载卡顿。

GPU 预算按几何和解码贴图 mip 链估算，可能包括未使用贴图的保守估计；不是 DXGI／Vulkan 报告的硬显存上限。基础常驻几何、描述符、分配对齐、上传 staging、已退休但 fence 未完成的资源不计入该池。CPU ready 预算也不是进程内存硬上限：当前解码任务、读取临时缓冲、容器开销和提交时正在使用的数据另外占用内存。单个资产超过 CPU ready 预算会明确失败，可增大参数。

可视流送不等于物理世界流送。`--stream` 模式的初始场景碰撞列表只包含常驻 box；粒子的初始静态 AABB 列表不会跟随异步 OBJ 变更。ENet 当前也一直只使用服务器 box 碰撞，流式加载不改变这条规则。完整碰撞资源及动画／脚本状态流送尚未接入。

## 验证

```powershell
.\build_msvc\test_asset_stream.exe
python tools/validate_stream.py
python tools/validate_enet.py --graphics --stream
```

- CPU 测试：独立 worker、预算、距离迟滞、焦点重排、过期结果、失败与满队列关闭，以及真实 OBJ 文件读取。
- 两个 RHI 的实测场景都完成 6 个资产，最高每帧提交 1 个，CPU ready 峰值 77,147,616 字节，逻辑 GPU 驻留峰值 110,017,584 字节。
- Vulkan / D3D12 的同步与流式最终截图比较 MAE 均为 **0**。
- 镜头移出／移回，两个 RHI 均实测 `decoded=2, uploaded=2, evicted=1`，校验错误为 0。
- 8MiB 低预算时，逻辑 GPU 驻留峰值 8,074,712 字节，抑制两项资产，未超预算。

报告和截图在 `out/profiling/stream/`。镜头卸载验证会短暂启动自己的测试窗口并正常关闭，不操作用户已有窗口。以上是本机与当前资产的结果，不是任意大小场景的性能保证。

GPU 资源寿命原则参考微软 [Fence-Based Resource Management](https://learn.microsoft.com/en-us/windows/win32/direct3d12/fence-based-resource-management)。

距离重评估现已接入[统一时钟](WORLD_CLOCK.md)：默认目标约 10Hz，移动阈值立即触发；支持 `--stream-interval` 和 `--stream-lookahead`，结合移动速度及校准 RTT 预取前方区域。GPU ready 提交仍按帧处理，暂停世界时间不停止本地 I/O。
