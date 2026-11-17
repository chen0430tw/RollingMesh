# ENet 联机：服务器权威移动与双后端显示

当前实现用 ENet v1.3.18，UDP 传输，支持本机或可信局域网。Windows 上 ENet 仍通过 Winsock 工作；上一步的原生 TCP 示例 `rme_server/rme_client` 保留，新的游戏联机程序独立命名为 `enet_server/enet_client`。

## 两个窗口直接联机

在 `D:\RollingMesh` 开两个终端。第一个窗口开房并作为本机玩家：

```powershell
.\build_msvc\rhi_viewer.exe --backend=vulkan --host --net-report
```

第二个窗口加入；可以用不同图形后端：

```powershell
.\build_msvc\rhi_viewer.exe --backend=d3d12 --connect=127.0.0.1:7777 --net-report
```

- 青色为本机玩家，橙色为远端玩家，都是低多边形占位人形。
- 获得焦点的主窗口或预览窗口响应 WASD／左摇杆移动，Shift 跑步。输入按相机水平方向转换；失焦发送零输入。
- 右摇杆／鼠标维持预览相机控制；联网时 W/S 与左摇杆不再同时移动相机。镜头默认跟随本机玩家；`--net-free-camera` 保持自由预览相机。
- `--preview` 可以继续开启额外预览窗口，显示同一份联机画面。
- `--host=127.0.0.1:7780` 可指定端口；`--host=127.0.0.1:0` 由系统分配，实际端口打印在 `[net-host]` 行。
- 主窗口最小化后仍然处理网络；正常关窗会请求断线。

独立无图形服务器与诊断客户端：

```powershell
.\build_msvc\enet_server.exe --listen=127.0.0.1:7777 --seconds=3600
.\build_msvc\enet_client.exe --connect=127.0.0.1:7777 --seconds=8 --move=0.3,0
```

其他游戏窗口也可以直接连接独立服务器。默认两端读取相同的 `vulkan/scenes/mini.rmscene`；独立程序可用绝对 `--scene=...`，窗口程序的场景路径依照原有 viewer 规则从 `vulkan` 解析。两端场景的静态碰撞参数哈希不一致会拒绝加入。最大 32 人，独立服务器可用 `--capacity=...` 限制房间人数。

局域网开房需显式 `--host=0.0.0.0:7777` 或独立服务器 `--listen=0.0.0.0:7777`，另一台机器连接服务器实际 IPv4 地址；使用相同场景。程序不更改防火墙。当前不含身份认证、加密、账号大厅、NAT 穿透或公网中继。

## 实现范围

`rme::net::Server` / `Client` 的实现在 `src/net/Network.cpp`，消息编码位于 `src/net/Protocol.cpp`；公开接口 `include/rme/net/Network.hpp`。客户端连接时调用名称解析，其余逐帧 service 使用零等待事件轮询，控制每次处理事件数。

1. 传输建立后，客户端发送可靠 Hello，带场景碰撞哈希；服务器校验协议、房间容量与哈希后，可靠返回 Welcome，分配服务器玩家 ID。
2. 客户端约 30Hz 发送方向／跑步输入及序号。客户端不提交位置，服务器按 60Hz 固定步长计算、归一化斜向速度，执行地面／边界／实体 box 碰撞。
3. 服务器约 30Hz 广播状态快照，包括玩家列表、位置、朝向、已处理输入序号与服务器 tick。输入与快照走 ENet 的非可靠有序 channel 1；Hello/Welcome 走可靠 channel 0。
4. 本机玩家显示最近服务器位置；远端用有界快照队列和校准后的世界时间插值，目标约落后 100ms 实际时间。**没有本地预测、回滚或输入协调重演**，并非完整商业 netcode。
5. 250ms 无新输入即停步，5 秒应用层无有效消息会超时。握手途中可立即取消；断线后可以重新 connect，分配新的 ID。最新快照控制成员列表，断开的玩家不会作为插值残影继续保留。
6. 单帧最多执行 8 个模拟步，超额记录在 droppedTicks；逻辑 tick／世界时间继续前进，物理不重演被跳过的步。报文最多 1200 字节，消息数量、等待数据和队列均有限制；非法浮点、超长、错误类型及重复玩家 ID 会拒绝。

当前服务器碰撞只来自场景的 `solid box`、floor、默认房间边界；不包含导入道具的三角碰撞、玩家之间的碰撞、MMD／蒙皮物理、Mono 状态或粒子同步。这里只同步玩家占位人形的变换，其他场景资源由各端本地加载，**不传输版权资产**。后续应扩展稳定实体 ID、资产版本校验、动态对象复制及预测系统。

`include/rme/net/NetworkView.hpp` 复用场景 shader/pipeline，通过有 GPU fence 保护的三帧 UploadRing 上传人形顶点；Vulkan、D3D12 走相同 RHI 绘制接口。

窗口的 `--net-input=x,z` 是验证用的固定世界方向输入，绕过焦点检查；平常操作无需此参数。`--net-report` 打印连接状态与快照数量，退出时 `[net-result] max_players=...` 为实际提交绘制的最高玩家数。

拒绝／超时原因码：1 协议错误、2 场景不匹配、3 满员、4 超时、5 包速率超限；0 为正常关闭或未提供专门原因的连接中断。哈希检查不是身份认证。

## 实测与复现

```powershell
cmd /c build_msvc.bat
.\build_msvc\test_network.exe
python tools/validate_enet.py --graphics
```

`test_network` 已注册 CTest，包含编解码、截断／畸形报文、序号回绕、服务器移动与碰撞、实际 ENet 双客户端、输入过期、断线／重连、满员／场景拒绝、取消与超时、固定步长预算等检查。

`validate_enet.py` 先启动独立服务器和两个无图形客户端，再以 Vulkan 窗口开房、D3D12 窗口加入；两端都观察到两名玩家、正常退出，图形校验均为 0。输出在 `out/profiling/enet/`：

- `server.log`、`client_0.log`、`client_1.log`：独立进程输入及状态同步。
- `vulkan.log`、`d3d12.log`：双后端连接、实际绘制数量与关闭结果。
- `d3d12.png`：本机／远端同时显示；`vulkan.png` 在远端退出后捕获，可看到玩家已移除。
- `report.json`：验证结果。

测试只关闭自己启动的窗口／进程。它们是本机实测，尚未覆盖真实公网的延迟、乱序、长时间丢包与断网恢复。

ENet 来源、版本、归档哈希与 MIT 许可证保留在 `third_party/enet/`；上游源码未修改。接口使用参考 [ENet 官方教程](https://github.com/lsalzman/enet/blob/v1.3.18/docs/tutorial.dox)。环网诊断工具仍独立工作，不接管 ENet 路由。

协议现为 v2，Welcome／Snapshot 增加世界时间和倍率，另有 ClockRequest／Reply 校时；暂停时快照继续。详见[统一世界时钟](WORLD_CLOCK.md)。
