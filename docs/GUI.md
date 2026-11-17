# RME 中型编辑器 GUI

```powershell
build_msvc/rhi_viewer.exe --backend=d3d12 --gui --stream
build_msvc/rhi_viewer.exe --backend=vulkan --gui --gui-report
```

`--gui` 默认打开整合式 Studio（左视口、右编辑器）。F8 折叠／恢复编辑区；关闭 Studio 退出引擎。`--gui-floating` 恢复独立工具窗口，浮动面板的关闭按钮仅隐藏面板。默认不开启 GUI，`--gui=0` 可明确关闭初始显示，之后仍能用 F8 创建。F7 开关额外的 GPU 预览窗口。

## 面板与真实控制

| 子面板 | 功能 |
|---|---|
| `world` | 世界时间、运行时间、逻辑 tick、丢弃步数、时间倍率；应用 0–8 倍率、暂停／恢复、重置相机、切换预览 |
| `stream` | 驻留数量和字节预算、排队／加载／就绪／失败数量；运行中调整加载与卸载半径 |
| `network` | 会话状态、玩家 ID／人数、校时 RTT；填写 `host:port`，本机开房、加入、断开／关闭房间 |
| `assets` | 项目资源库、文件选择、引用导入、打开已有资产、刷新 |
| `materials` | MTL/RMEMAT 导入，底色、金属度、粗糙度、PNG/JPEG/DDS 基色贴图编辑和保存 |
| `motion` | PMX/PMD 骨骼、VMD/VPD 加载、播放暂停、时间轴定位、局部旋转关键帧写入／删除／保存／重载 |
| `particles` | GPU Sparks 启停、发射率、重力、反弹、位置、烟雾开关、应用和重置 |
| `project` | 项目目录树、文件刷新、双击文件送到 Assets，资产登记文件会解析为原资源路径 |
| `plugins` | 内置模块、C# 或插件清单安装、启停、Mono 编译与运行反馈 |
| `placement` | 对象多选、视口框选、世界范围筛选、坐标／旋转／缩放、点击摆放、预制组合保存和实例化 |


资源控制需要 `--stream`，且要求 `0 < 加载半径 <= 卸载半径 <= 100000`。范围修改会触发下一次距离扫描，实际加载与卸载仍遵循流送预算。大资源 GPU 上传尚不是分块上传。

时间暂停不暂停 GUI、相机、网络或后台加载。服务器控制联机时间；客户端时间按钮只读。开房继承当前本地世界时间和倍率，断开后恢复离线控制。地址错误和连接失败显示反馈，保留窗口供修改和重试。本机测试可使用 `127.0.0.1:0` 自动选择空闲端口，加入方填写实际端口；局域网应使用可达的监听地址，防火墙设置仍由用户管理。

## 与 Window.frames 的关系

参考 [MDN Window.frames](https://developer.mozilla.org/zh-CN/docs/Web/API/Window/frames) 的直接子窗口集合思想：父工具窗口拥有十个具名原生子窗口，可通过索引或名称取得引用。此实现不嵌入浏览器，也不实现 HTML、iframe 或 JavaScript。

`include/rme/platform/ControlGui.hpp` 提供：

```cpp
gui.length();                  // 创建后的注册面板数：10
gui.frame(size_t(0));           // world，越界抛异常
gui.frame("network");          // optional<Frame>，未知名称为空
```

`Frame` 包含名称、原生窗口与父窗口的借用句柄和可见性快照。销毁原生窗口后借用句柄置空；注册面板数量仍为 10。关闭 GUI 不退出引擎。F8 按键由消息泵处理。

`src/platform/ControlGui.cpp` 只生成类型化动作；`examples/rhi_viewer.cpp` 在帧开始前消费动作，统一调用世界时钟、Scene 流送与 ENet 会话。状态刷新约 10Hz，未提交的输入草稿不被常规刷新覆盖。控件 ID 在头文件集中定义，便于原生自动化。

这是 Windows RHI viewer 的整合式 Studio，两个渲染后端共用；也支持浮动编辑面板与 F7 独立预览。尚不包含跨平台游戏 HUD、可停靠布局或撤销栈。

## 验证

```powershell
build_msvc/test_gui.exe
build_msvc/test_editor.exe
python tools/validate_gui.py
python tools/validate_editor.py
```

原生测试覆盖具名／索引子窗口、父子关系、动作和数值校验、客户端只读、输入草稿保留、F8 延迟创建、窗口生命周期及运行中资源半径变更。

实际窗口自动化用标准 Win32 控件消息驱动按钮和输入框，验证暂停／恢复、流送卸载／重载、预览开关、隐藏后重开，以及 Vulkan 主机与 D3D12 客户端的加入／退出／重新加入。跨进程编辑控件使用 `WM_SETTEXT`／`WM_GETTEXT`，按 [Microsoft 文档](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowtextw) 避免 `SetWindowText` 的跨进程限制。自动化只关闭其自行启动的进程。

结果与截图写入 `out/profiling/gui/`：`report.json`、`world_panel.png`、`stream_panel.png`、`network_panel.png` 和两个后端场景图。Python 自动化依赖 Pillow 与可交互的 Windows 桌面；原生单元测试不依赖 Pillow。


## 项目与 Assets

```powershell
build_msvc/rhi_viewer.exe --backend=d3d12 --gui --stream --project=D:/MyRmeProject
```

省略 `--project` 时使用 `out/editor_project/`。项目目录自动建立 `Assets/`、`Materials/`、`Motions/`、`Plugins/`、`Scenes/`、`Prefabs/`。`Assets/*.rmeasset` 保存 UTF-8 原资源引用，重复导入复用登记。引用导入不会复制模型、贴图或版权资产，移动原目录后引用需要重新导入。重启后资源库仍可打开已登记资源，使用 [.rmeproj 项目文件](PROJECTS.md) 可保存和恢复摆放及编辑状态。

支持 OBJ、RenderWare DFF（自动寻找同名 TXD）、GIMI INI、PMX/PMD，以及现有 loader 能读取的绑定 glTF/GLB。PMX/PMD 接入动态 MMD 渲染；其他模型作为独立静态对象上传到当前场景。glTF 当前仅是绑定几何的静态预览，不是此编辑器中的 glTF 动作编辑。模型默认落地并拟合约 2 米，加载时镜头目标转到该位置。

材质作用于当前选中的静态模型整体（支持多选）；无贴图 OBJ 也可应用材质。MTL 读取首个材质的 Kd、Pm、Pr、map_Kd，RMEMAT 保存对应参数。这里不是完整 MTL 规范解析或 PMX 逐子材质编辑。材质和动作保存使用原子替换，数值校验失败会保留旧文件。保存目标限制在项目目录内。

## 动作编辑

先在 Assets 加载 PMX/PMD，再导入 VMD 或 VPD。时间轴可拖动或输入秒数定位，定位不模拟大跨度物理过程。选择骨骼、输入 XYZ 角度，在时间点写入关键帧；同骨骼同时间重复写入会替换。双击关键帧回填时间和角度；删除针对当前骨骼及时间。

`Motions/*.rmeanim` 保存时长和骨骼编号／时间／局部旋转角度，按每根骨骼线性插值角度，随后转四元数参与模型求值。它是叠加到当前底层动作的编辑轨道，不打包原 VMD，也不导出 VMD。重载到其他模型需匹配骨骼编号；越界骨骼会被拒绝。目前没有平移／形态关键帧编辑、Bezier 曲线、骨骼重定向或通用动画状态机界面。编辑轨道播放期间不启用积累物理；VMD 单独播放仍沿用原物理路径。

## 粒子与 Plugins

粒子页直接重建现有 GPU Sparks 参数，保留场景与 MMD 蒙皮碰撞接入；重置清空模拟而不改参数。当前是 Sparks 发射器面板，尚非 Niagara 式节点图。

Plugins 列出内置 GPU Sparks、Mono 脚本编辑器及 `Plugins/*.rmeplugin`。内置模块可启停。安装 `.cs` 会复制该单文件并建立清单；安装清单时会复制其 `.cs` 或 `.dll` 入口。重复同名安装被拒绝，不覆盖现有插件。外部插件只有主动点击启用后才执行，不在发现时自动运行。

```text
name "My Motion Plugin"
kind mono
entry "MyPlugin/Animation.cs"
```

入口相对清单解析，必须位于项目内。C# 使用已有 `Rme.RigScript.Update(float time,float dt)` 和 `Rme.Native` API，编译状态／诊断显示在插件页。当前只支持一个活动的外部 Mono 插件，目标为当前 MMD 模型；更换模型会停止插件，停用时恢复脚本覆盖的骨骼和表情。编辑器轨道与插件修改同一骨骼时，播放中的轨道最后求值。原生 DLL 插件 ABI、依赖包管理与自动恢复启用状态尚未实现。

`tools/validate_editor.py` 在两个后端实际驱动中文 OBJ 导入、材质应用／保存／再导入、Gene PMX/VMD 加载、关键帧定位／保存／重载、GPU 粒子运行／重置、项目树和 C# 插件编译／运行／停用，并检查无校验错误。证据位于 `out/profiling/editor/report.json` 与各页面截图。外部 Gene 示例存在时才运行此集成脚本；单元测试使用生成的小网格且不依赖该素材。


整合布局、范围选择与指定位置摆放的完整操作见 [套装与摆放](PLACEMENT.md)。


项目文件：使用工具栏或 Ctrl+S / Ctrl+Shift+S / Ctrl+O 保存、另存和打开 `.rmeproj`，详情见 [项目文件](PROJECTS.md)。场景原有模型也可选择，拖动优先框选。

渲染光谱与原生三段调色盘：参见 [RS 编辑器说明](RENDERING_SPECTRUM.md)。

空间光学、TM-AMTS 耦合、光源和连续拖曳：[RS 光学说明](RS_OPTICS.md)。项目格式已升级到版本 3，兼容读取版本 1／2。
