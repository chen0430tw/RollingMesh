# Winsock 最小双端链路

RME 现在提供两个 Windows 原生控制台程序：`build_msvc/rme_server.exe` 与 `build_msvc/rme_client.exe`。使用 Windows 自带 Winsock 2.2 / TCP，链接 `Ws2_32.lib`，不依赖 ENet 或 Python 运行时。Python 只用于自动验证。

## 直接运行

在 `D:\RollingMesh` 开两个终端。

服务器：

```powershell
.\build_msvc\rme_server.exe --listen=127.0.0.1 --port=7777 --timeout-ms=60000
```

客户端：

```powershell
.\build_msvc\rme_client.exe --connect=127.0.0.1 --port=7777 --message="你好，RME" --count=3
```

客户端会连接、发送 Hello，接收服务器主动返回的 Welcome，再发送三条带序号消息并校验服务器逐字节返回的 Reply，显示往返时延。最后双方交换 Goodbye，调用 `shutdown(SD_SEND)`，读完对端 EOF 后关闭 socket。两端都出现 `graceful=1` 表示协议及 TCP 关闭流程完成。

默认服务器只处理一次会话，结束后退出；需要重复连接时增加 `--sessions=10`，它会**串行**处理十个客户端会话，并非十人同时在线。`--port=0` 可让系统分配空闲端口，实际端口打印在 LISTEN 行。

交互输入：

```powershell
.\build_msvc\rme_client.exe --connect=127.0.0.1 --port=7777 --interactive --timeout-ms=60000
```

每输入一行，服务器回传一行；`/quit` 或标准输入 EOF 正常断开。交互模式不发送后台心跳，空闲超过服务器设置的超时会断开；超时范围 20–60000ms，默认 10000ms。

局域网另一台电脑使用同一套程序时，服务器显式指定 `--listen=0.0.0.0`，客户端把 `--connect` 改成服务器实际 IPv4，端口保持相同。工具不会修改防火墙。两端目前只接受数字 IPv4，不提供域名解析、IPv6、NAT 穿透或登录鉴权。默认本机绑定不对外开放监听。

## 实现

- `include/rme/net/TcpLink.hpp` / `src/net/TcpLink.cpp`：可复用的 Channel / Listener，RAII 管理 `WSAStartup`、`closesocket` 和 `WSACleanup`。
- `tools/net_peer.cpp`：服务器／客户端握手、应用消息、断线与命令行参数。
- socket 采用 nonblocking + `select`，每次完整帧收发有统一截止时间，覆盖部分 send/recv、半帧 EOF、连接失败和静默对端。API 可以等待截止时间，后续引擎集成须放在网络／工作线程，不能直接阻塞渲染线程。
- 每帧 16 字节头：`magic:u32(RMET), version:u16(1), type:u16, sequence:u32, payloadLength:u32`，全部网络字节序；正文最多 65536 字节。先验证长度再分配，TCP 拆包／粘包由完整读取循环处理。
- 消息类型为 Hello / Welcome / Data / Reply / Goodbye，应用层检查类型及序号。正文可以包含 UTF-8 或二进制；日志转义控制字节、无效 UTF-8，并限制预览长度，完整数据仍原样往返。
- 客户端使用 Unicode 命令行转换为 UTF-8，支持中文消息。
- 错误退出码为 1；正常会话为 0。服务器会记录单个失败会话并继续处理剩余会话，最终只要出现失败会话则退出 1。

这个 TCP 示例只负责最小通信基础；引擎的 `rhi_viewer --host/--connect`、玩家移动同步已另外通过 [ENet 实现](ENET.md)。TCP 库独立命名在 `rme::net::tcp`，`rme_server/rme_client` 保留；ENet 使用 `enet_server/enet_client`，两套程序不混用协议。

## 构建与验证

```powershell
cmd /c build_msvc.bat
python tools/test_winsock.py --server build_msvc/rme_server.exe --client build_msvc/rme_client.exe --evidence out/profiling/winsock -v
```

也已注册 CTest `test_winsock`，标签 `network;cpu`。九项测试启动真实原生服务器／客户端进程，覆盖中文往返、二次连接、交互输入和空消息、逐字节拆包、合并消息、64KB 二进制、坏版本、超长消息、错误序号、截断头／正文、意外断开后的下一会话、静默超时和拒绝连接。

本机核对到：500ms 连接截止时间会先报告应用超时，而 Windows 对该无监听端口在约 2 秒后返回 Winsock 10061。拒绝连接测试因此使用 4000ms 截止时间。看到超时不能直接认定对端已经返回某个 Winsock 错误码。

自动验证日志在 `out/profiling/winsock/server.log`、`client-1.log`、`client-2.log`，均是独立原生进程的实际输出。

流程参考微软官方 [Winsock 客户端／服务器示例](https://learn.microsoft.com/en-us/windows/win32/winsock/finished-server-and-client-code)、[发送和接收](https://learn.microsoft.com/en-us/windows/win32/winsock/sending-and-receiving-data-on-the-client)及[正常关闭](https://learn.microsoft.com/en-us/windows/win32/winsock/graceful-shutdown-linger-options-and-socket-closure-2)。
