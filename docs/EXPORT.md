# 游戏导出与平台支持

核对日期：2026-11-18。此功能属于公共 RHI / Studio 路径。

| 目标 | 当前状态 | 产物 |
|---|---|---|
| Windows | 已实现并验证 | 游戏名称.exe、资源目录、启动配置、SHA256 清单；可选 ZIP |
| 联机游戏 | 已实现基础导出并验证 | Windows 客户端、可单独部署的 Windows 独立服务器 |
| Android | 目标选择与缺项检查已接入；运行时移植未实现 | 当前不能生成可运行的 APK/AAB |
| iOS | 目标选择与缺项检查已接入；运行时移植未实现 | 当前不能生成可运行的 IPA |
| Xbox / PlayStation / Switch 开发机 | 目标选择与缺项检查已接入；平台后端、SDK 打包和部署未实现 | 当前不能生成开发机包 |

移动与主机目标的导出按钮保持禁用，检查会返回缺项。安装 SDK 本身不会
自动移植引擎中的 Win32 窗口、输入、资源访问与图形后端。

## 在 Studio 导出

打开「项目文件树」页，下半部提供目标、检查支持、输出目录、游戏名称和 ZIP
选项。输出必须是一个新目录；已有游戏包不会被覆盖。相对输出位置以项目
工作区为基准。「选择位置」会在选定父目录中建立以游戏名称命名的输出目录。

点击「导出当前游戏」时，Studio 会保存当前编辑场景的独立快照，并启动原生
`rme_export.exe` 后台进程。无需先覆盖原项目文件；未保存的摆放、材质、角色
配置、动作片段映射、照明和项目中已有的相关设置也会进入该快照。导出期间
可以继续编辑。关闭 Studio 只释放进程句柄，不会取消已启动的导出任务。

游玩期间应先停止游玩，再导出编辑场景。输出目录、项目快照与错误日志均由
每次任务独立管理。缺失资源会报告具体路径，目标目录在完成前不会发布；
失败的临时工作目录可能保留，供排查日志与文件。

Windows 产物采用 **EXE＋资源目录**，启动时不需要 Python、源码目录或 Studio。
ZIP 是该目录的可分享归档；当前没有单文件自解压 EXE、安装器或商店签名流程。
目标电脑仍需匹配的 Windows 图形驱动与 Microsoft Visual C++ 运行库。

## 命令行

```powershell
cmd /c D:\RollingMesh\build_msvc.bat

# 导出自己的项目，保留原文件
D:\RollingMesh\build_msvc\rme_export.exe --project="D:\MyGame\game.rmeproj" --target=windows --name=MyGame --output="D:\Builds\MyGame" --zip

# 导出引擎自制的机器人示例
D:\RollingMesh\build_msvc\rme_export.exe --sample --target=windows --output="D:\RollingMesh\out\exports\SampleWindows" --zip

# 联机客户端＋独立服务器
D:\RollingMesh\build_msvc\rme_export.exe --sample --target=online-windows --name=Client --output="D:\RollingMesh\out\exports\SampleOnline"

# 检查平台支持；未实现的平台返回状态码 2
D:\RollingMesh\build_msvc\rme_export.exe --check --target=android
```

目标标识为 `windows`、`online-windows`、`android`、`ios`、`xbox`、
`playstation` 和 `switch`。`--build=<目录>` 可指定已经构建的运行时；导出器
检查其中的 `runtime_features.rme`，避免向缺少物理、MMD 或 Mono 的运行时
打包需要这些能力的项目。`--mono=<SDK目录>` 可指定托管运行库来源。

## 资源与可迁移性

导出器会重写项目引用并保留必要的相对目录关系，包括：

- 项目引用及已登记资产、静态模型、蒙皮角色、材质覆盖、动作与姿态。
- OBJ 的 MTL 与贴图、glTF/GLB 的外部缓冲和图像。
- GIMI INI 中的缓冲、纹理与递归 include。
- 预制件成员引用，以及 MMD 模型中可解析的纹理依赖。
- Gameplay 程序集、同目录 DLL、随包的 Mono 框架及原生运行库依赖。

内部资源引用应使用相对路径。暂不支持需要重写的绝对 glTF/OBJ/MTL 内部
URI、带额外参数的 MTL 贴图声明或只能在脚本执行时推导出的任意外部文件。
脚本动态读取的资源应先登记进项目，并通过包内相对关系或程序集所在目录访问。
当前资产处理是依赖收集与重定位，还没有完整离线 LOD、纹理转码与跨平台 cook。

导出场景用 `asset_root ".."` 明确指定相对于场景文件的资源根目录，使背景
模型也能独立于进程工作目录解析。没有该字段的旧场景保留原有工作目录语义。
项目 `.rmeproj` 自身继续使用相对引用。每个 EXE 用同名 `.rmerun` 读取默认
启动参数；用户在命令行追加的参数可以覆盖后端、连接地址等设置。

Game.exe 默认进入运行模式，直接读取导出的项目，不会自动打开 Studio。
暂停中的编辑时钟在独立游戏启动时恢复运行。需要调试编辑界面时可以显式
追加 `--gui`。导出的托管游戏使用包内的 Mono；缺失时会报错，不回退到
开发电脑上的 SDK。包中不提供完整源码编译 IDE。

## 联机与独立服务器

联机目标输出客户端 EXE，以及单独的 `server/` 目录。该目录包含
`GameServer.exe`、自己的启动配置、网络碰撞场景、许可证和清单；可以独立
复制到 Windows 服务器，运行时无需 GPU、着色器或客户端模型。

客户端和服务器使用相同的烘焙碰撞场景及世界哈希。编辑后模型的世界 AABB
写入网络场景，场景 `bounds` 字段保存地图的 X/Z 边界。静态网络代理仍是盒体，
没有统一到新的 Bullet 世界。

```powershell
# 默认本机测试；默认持续运行，Ctrl+C 正常结束
.\StartServer.cmd

# 在目标服务器上监听其他机器的连接
.\server\GameServer.exe --listen=0.0.0.0:7777

# 客户端连接指定地址
.\Client.exe --connect=服务器地址:7777

# 自动化验证可限制服务器运行时间
.\server\GameServer.exe --seconds=30
```

现有 ENet 模式支持最多 32 个玩家、服务器输入模拟、快照和时钟同步。账号、
大厅、匹配、数据库持久化、反作弊与 NAT 中继等服务仍待实现。通用 Gameplay
DLL 还没有服务器权威执行与同步，联机导出会拒绝带该 DLL 的项目，避免遗漏玩法。

## 移动端与开发机：官方资料和剩余工作

以下是本次实际查阅的官方资料，供平台移植与后续适配使用：

- Android 官方推荐 [GameActivity](https://developer.android.com/games/agdk/game-activity/get-started)
  作为原生游戏入口，并说明了 [自研引擎接入 Vulkan](https://developer.android.com/games/develop/vulkan/native-engine-support)
  的流程。RollingMesh 还需 Android 窗口/surface、生命周期、触摸输入、资产
  访问、音频后端和图形能力适配，再接入 NDK/Gradle、APK/AAB 与签名。
- [CMake 交叉工具链](https://cmake.org/cmake/help/latest/manual/cmake-toolchains.7.html)
  用于选择目标编译环境，不能替代上述平台运行时实现。
- iOS 可以评估原生 Metal RHI 或 [MoltenVK 官方集成方案](https://github.com/KhronosGroup/MoltenVK/blob/main/Docs/MoltenVK_Runtime_UserGuide.md)。
  仍需 Apple 平台窗口、输入与资源适配，以及 [Xcode](https://developer.apple.com/xcode/)
  和 [代码签名流程](https://developer.apple.com/support/code-signing/)。
- Xbox 的公开资料与 GDK 入口见 [官方发布流程](https://learn.microsoft.com/en-us/xbox/game-publishing/publishing-processes/managed-creators/overview)。
  完整主机发布和开发机接入依照平台流程；RollingMesh 目前没有 Xbox 平台后端或 GDK 打包模块。
- PlayStation 的平台接入入口是 [PlayStation Partners](https://partners.playstation.net/)。
  当前没有接入平台 SDK、签名、打包或开发机部署。
- Nintendo 官方说明 [注册与平台申请流程](https://developer.nintendo.com/the-process)，
  Switch 开发资料需要单独申请访问；当前没有 Switch 平台后端和 SDK 部署模块。

以上目标均未做真机或开发机验证，尚无可运行的移动／主机产物。

## 验证

```powershell
python D:\RollingMesh\tools\validate_export.py
```

验证包括：原生 ZIP 的 CRC、完整清单、中文路径迁移、两个 RHI 后端实际运行、
Studio 导出未保存场景、托管脚本及音频运行、缺失框架的明确失败、独立服务器
部署和两个真实图形客户端连接。CPU 回归还覆盖资源闭包、丢失传递依赖、场景
资源根目录、地图边界和不覆盖已有游戏包。

证据位于 `out/profiling/export/`。成功生成的游戏位置写入
`out/exports/latest.json`，旧导出目录保留。
