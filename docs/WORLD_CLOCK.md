# 统一世界时钟与距离调度

当前 `rhi_viewer` 的 Vulkan / D3D12 路径已接入统一时钟，ENet 服务器与客户端共享同一世界时间。这里统一的是**时间来源和调度基准**，不是把距离当作时间，也不改变 Windows 系统时钟。

## 使用

离线：

```powershell
.\build_msvc\rhi_viewer.exe --stream --clock-report
.\build_msvc\rhi_viewer.exe --stream --world-time=86400 --time-scale=0.5 --clock-report
```

`--world-time` 是本次世界纪元的起始秒数，默认 0；`--time-scale` 默认 1，范围 0–8，0 表示暂停世界时间。起始值不是本机 UTC 时间。`--clock-report` 输出世界时间、运行时间、逻辑 tick、跳过的模拟步及网络校时状态。

联网由主机指定：

```powershell
.\build_msvc\rhi_viewer.exe --backend=vulkan --host --stream --world-time=3600 --time-scale=0.5 --clock-report
.\build_msvc\rhi_viewer.exe --backend=d3d12 --connect=127.0.0.1:7777 --stream --clock-report
```

客户端只读服务器时间，不能通过自己的 `--world-time` / `--time-scale` 覆盖。独立 `enet_server.exe` 也接受这两个参数，`enet_client.exe --clock-report` 可查看校准结果。没有额外调用 Windows 授时服务，也不需要修改系统时间或安装 NTP 服务。

## 时间层次

1. **单调运行时间**：`MonotonicTimer` 用 `steady_clock` 采样一次帧间隔；用双精度秒累积。不受游戏暂停／慢动作影响，供网络收发、超时和本地资源调度使用。
2. **世界时间**：`WorldClock` 使用 64 位逻辑 tick 和双精度起始秒／余量，固定频率集中定义为 60Hz。动画、脚本、Live2D 的更新步长、GPU 粒子的累计模拟时长和特效时间都从该帧数据取得。
3. **服务器时间估计**：客户端的 `SynchronizedClock` 接收服务器纪元／倍率，经校准后作为窗口的世界时间来源；远端位置插值也改为使用世界时间戳，而不是各端自己累计 render tick。

暂停时世界模拟不推进，但相机、编辑器消息、ENet 收发、房间成员快照和资源流送仍能工作。脚本以 0 delta 处理必要的编辑器更新；脚本若自行忽略 delta 制造副作用，不由时钟自动撤销。

`--frames` 捕获模式继续使用每帧 1/60 的确定性模拟输入，但保留真实运行时间供 I/O 调度。联网时使用服务器世界时间，不能用固定帧捕获替代联网时间。

单帧最多执行 8 个模拟步，超出的步记录为 dropped，**逻辑世界时间仍前进**，不会无限追赶或让整张世界时钟随低帧率变慢。物理、脚本、粒子等有状态系统并没有重演被跳过的步，因此严重卡顿下不保证其状态与完整模拟等价。动画时长由各自播放起点管理；本功能不自动把晚加入角色的完整动画／物理状态复制过来。

世界纪元可在连接新服务器时明确重置；同一服务器纪元内，校时通过限速调整前进速度，避免时间突然倒退。世界时间以秒表示，场景距离仍使用引擎的世界单位；时钟不解决双精度世界坐标或原点重定位。

## ENet 校时

协议升级为 **v2**（连接 tag 同步更新），双方必须用同一新版构建；旧 v1 报文明确拒绝。Welcome／Snapshot 携带 64 位微秒单位世界时间与倍率；Snapshot 另有独立序号，所以暂停后 tick 不变也能更新成员列表。

客户端约每秒发送一个 ClockRequest，保存待完成序号和发送时间。ClockReply 返回：

- c1：客户端发送时的单调时间。
- s2 / s3：服务器收到／发送时的单调时间。
- c4：客户端处理返回包时的单调时间，由客户端取得。
- 对应 s3 的服务器世界时间，以及服务器时间倍率。

```text
RTT = (c4 - c1) - (s3 - s2)
offset = ((s2 - c1) + (s3 - c4)) / 2
estimated_world_now = world_at_s3 + RTT/2 * server_time_scale
```

服务器运行时间与世界时间是不同域，通过报文中的世界时间映射连接起来。使用 RTT/2 估算单向延迟的前提是链路大致对称；不声称可精确测得单向延迟。反向时间戳、异常时延、非预期序号或过期请求不用于校准，低延迟筛选基准约每 5 秒更新。校正速度限制为每实际秒最多 100ms，并保证同一纪元的显示时钟不倒退；暂停保持暂停。

快照与探测约按实际时间 30Hz／1Hz 工作，即使世界倍率为 0 也不停止；网络超时仍使用实际单调时间。远端插值目标约落后 100ms **实际时间**，对应的世界秒数随倍率变化。

`[clock-sync] error` 是当前待平滑修正的残差，**0 不等于对真实服务器时间绝对零误差**。两份退出日志在不同时间捕获，不能直接相减当作同时刻同步误差。本机 native 测试在同一轮循环比较服务器与两客户端，允许 80ms 误差；实际数值打印为 `[clock-test]`。没有覆盖真实公网的链路不对称、长时间丢包或跨服务器时钟协调。

## 时间驱动的距离流送

新增参数：

| 参数 | 默认值 | 含义 |
|---|---|---|
| `--stream-interval=0.1` | 0.1 秒 | 使用运行时间、目标约 10Hz 的距离重评估 |
| `--stream-lookahead=0.5` | 0.5 秒 | 根据移动速度提前准备前方资产 |

移动超过约 1 个世界单位会立即重评估，不必等待下一个定期检查。扫描对齐同一运行时间网格，卡顿后跳过过期检查，不补跑无意义扫描；GPU ready 资源的每帧提交仍继续。

调度器从目标点移动估计平滑速度，前方位置约为 `focus + velocity * (lookahead + RTT/2)`，RTT 附加值最多 0.25 秒，速度估计上限 100 单位／秒。瞬移超过 50 单位则重置速度，避免把瞬移当成极高速运动。

资产的距离准入取“当前位置距离”和“预取位置距离”的较小值，保留当前及前方区域，而不是预取时把脚边资源卸载。原来的加载／卸载半径迟滞和 GPU 预算仍生效。它优化的是**客户端本地资源调度**；ENet 仍广播房间所有玩家，尚未实现服务器空间分区、AOI 订阅或跨区实体迁移。

## 实测

```powershell
.\build_msvc\test_world_clock.exe
.\build_msvc\test_network.exe
python tools/validate_world_clock.py
python tools/validate_enet.py --graphics --stream --clock
```

- 30/60/144Hz 渲染输入都得到相同逻辑 tick 数；大世界起始秒、微秒序列化、暂停、慢动作、异常 RTT、单调校正、瞬移和前方预取测试通过。
- 实际 ENet 测试覆盖服务器暂停时继续同步成员、暂停世界的晚加入、退出成员移除及恢复半速。
- Vulkan／D3D12 各渲染 120 个固定捕获帧，倍率 0／0.5／1 的世界时间增量为 0／1／2 秒，粒子模拟 tick 为 0／120／240；两后端图形校验均为 0，暂停时流式资产仍会加载。
- 双后端联机均采用服务器设置的 3600 秒起点和 0.5 倍率，并实际交换校时探针。

证据：`out/profiling/world_clock/report.json`、对应 GPU 日志，以及 `out/profiling/enet/report.json`。CPU 时间／网络时间戳保留高精度，但旧特效 shader 的时间参数仍为 float，不保证任意巨大纪元下的 shader 亚毫秒精度。旧 Vulkan viewport、旧 120Hz `FixedStep` 示例尚未全部迁移。

实现：`include/rme/runtime/WorldClock.hpp`、`src/runtime/WorldClock.cpp`；网络、RHI viewer 和 AssetStream 已接入。四时间戳计算参考 [RFC 5905](https://www.rfc-editor.org/rfc/rfc5905.html#section-8)，这是应用层校时协议，不是标准 NTP 线协议实现。
