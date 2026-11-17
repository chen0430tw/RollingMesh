# RME 环／网格网络诊断

`tools/network_diag.py` 是独立的 Python 3.10+ 工具，只用标准库。它运行真正的 UDP 探测节点，建立**应用覆盖网络**的链路图，计算候选路径，并实际沿候选路径往返探测。它尚未接管 RME 的游戏消息、ENet 会话或服务器／客户端同步；不会修改系统路由、防火墙或网卡设置。

## 一条命令验证

在 `D:\RollingMesh` 执行：

```powershell
python tools/network_diag.py demo
```

会自动启动四个隐藏的本地子进程 A/B/C/D，组成双向环。B 的诊断转发请求注入 35ms 延迟，工具比较 A→B→C 与 A→D→C 的真实探测 RTT，然后终止**自己创建的 B 测试进程**，再检测失联和剩余路径。最终清理全部自建子进程，不关闭引擎窗口或其他服务。

输出：

- `out/profiling/network/demo.json`：原始链路汇总、图性质、主／备路径、实测路线对照、节点故障报告。
- 同名 `.svg`：直接打开可看图；绿色为主路径，红色为失败探测。
- 同名 `.dot`：可交给 Graphviz 重新布局。

故障注入用于验证算法，**本机演示的收益不是公网性能承诺**。

## 环形、二维网格与环绕网格

```powershell
python tools/network_diag.py init --layout ring --nodes 4 --output out/profiling/network/ring.json
python tools/network_diag.py init --layout grid --nodes 9 --columns 3 --output out/profiling/network/grid.json
python tools/network_diag.py init --layout torus --nodes 9 --columns 3 --output out/profiling/network/torus.json
```

生成 N0、N1…节点，默认 `127.0.0.1:29770` 起的连续端口。`ring` 连接相邻节点与首尾，`grid` 连接水平／垂直邻居，`torus` 再连接左右／上下边界。环绕网格要求完整矩形且行列均至少为 3。限制 2–32 个节点，配置中的 `edges` 是**有向**边；生成器为每条邻接关系添加两个方向。已有配置不会被 `init` 覆盖。

分别开四个终端，或在四台机器按各自节点 ID 运行 agent：

```powershell
python tools/network_diag.py node --config out/profiling/network/ring.json --id N0
python tools/network_diag.py node --config out/profiling/network/ring.json --id N1
python tools/network_diag.py node --config out/profiling/network/ring.json --id N2
python tools/network_diag.py node --config out/profiling/network/ring.json --id N3
```

另一个终端测量并验证原路线和推荐路线：

```powershell
python tools/network_diag.py scan --config out/profiling/network/ring.json --source N0 --target N2 --samples 8 --timeout 0.2 --baseline N0,N1,N2
```

`--delay-ms 35`、`--drop-every 3` 是 agent 可选的故障注入参数，默认均关闭。延迟作用于该节点发出的 ping 请求和路径探测转发包，包含路径返回包；普通 pong 不加延迟。

局域网使用时，把同一份配置里的 endpoint 改为各机器实际 IPv4 地址，不能写 `0.0.0.0`；所有机器使用相同配置和环境变量 `RME_NET_DIAG_TOKEN`，至少 16 字节。默认只允许无密钥的本机探测。报文包含 HMAC-SHA256、协议版本、拓扑指纹、随机探测 nonce；返回包必须匹配预期 endpoint 和待完成探测。密钥不写进报告。工具不提供加密、用户身份系统或 NAT 穿透。

## 数学模型与路径策略

节点／链路建模为有向图 G=(V,E)，不是用面积张量替代网络测量。工具输出：

1. 有向强连通分量：识别单向故障造成的不可达。
2. 无向投影的弱连通分量、桥边、割点。
3. 无向投影的图循环秩 β₁=|E_undirected|−|V|+components。相反方向的两条边只算一条无向边；这不是有向环数量，也不是把网格当二维面复形后的曲面同调。

每个源节点使用自己的单调时钟测量完整 UDP 请求／响应 RTT，不需要机器时钟同步。每条边采样 1–32 次，报告中位数、nearest-rank P95、相继成功 RTT 的平均绝对差，以及超时比例。这里的 `loss` 是**探测失败率**：包含请求／响应丢失、节点不可用和超时，无法区分单向丢包；`jitter_ms` 是本工具的诊断定义，不声称符合 RTP jitter 定义。

非负路径评分为：

```text
edge_score = max(0.001, median_RTT_ms + 2*jitter_ms + 250*probe_failure_fraction)
path_score = sum(edge_score)
```

全部超时或未测到的边不可用。Dijkstra 找最小评分的简单路径；随后移除主路径的全部有向边，再计算有向边不重叠的备用路径。备用路径可能共享中间节点或底层物理链路，不能当作节点不重叠或物理隔离保证。没有可达路径时输出 `null`，不会伪造 0ms 链路。

RTT 相加只是应用覆盖路径的选路启发式，**不能据此声称知道单向时延或底层 IP 跳数**。`scan` 还会让源节点沿选定节点序列转发诊断包，到终点后原路返回，记录端到端 RTT；与 `--baseline` 的实际探测对照。路径长度有界，重复节点、越界 hop 和非配置边会拒绝，因此诊断转发不会产生无限回圈。实际 UDP 往返经过的物理路由仍由操作系统及网络决定。

扫描采用非阻塞事件循环，节点同时响应探测；每条边至多一条在途探针，扫描并行于节点和邻接边，不盲目探测全部地址。消息大小、节点数、采样数、控制并发数和超时均有界。扫描／路径控制消息不重传：丢失时会保守显示缺测／超时，可重新扫描。报告是某次测量快照，不是持续自动故障转移服务；游戏消息转发、路由滞回、可靠控制通道和 ENet 指标接入仍待实现；当前可用的游戏联机循环见 [ENet 文档](ENET.md)。

## 测试与参考

```powershell
python tools/test_network_diag.py -v
```

覆盖环／网格／环绕网格生成、强弱连通区别、循环秩和割点、100 组随机图与独立 Bellman-Ford 结果对照、主备路线、协议鉴权、畸形／深层 JSON、丢包／超时、四进程实际探测和节点故障。CMake 注册为 `test_network_diag`，不依赖 GPU、ENet 编译或外部 Python 包。

参考：[RFC 2681（往返时延与测量误差）](https://www.rfc-editor.org/rfc/rfc2681.html)、[RFC 2328 §16.1（Dijkstra 最短路径树）](https://www.rfc-editor.org/rfc/rfc2328.html#section-16.1)。本工具不是 OSPF 实现，也不声称完成 IPPM 合规测量。
