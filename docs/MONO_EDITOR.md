# 引擎内 C# 编辑与运行

## 打开

```powershell
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12 --script-editor
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=vulkan --script-editor
```

两种视口（运行中的成品游戏除外）均有“C# 脚本编辑器”菜单，F6 显示/隐藏引擎拥有的编辑窗口。它在同一个引擎进程中运行；不需要启动外部 IDE，也不需要手工编译 DLL。

RHI 视口使用 `--script-editor`、`--script-source=...` 或 `--script=...` 且未指定角色时，会加载已有的默认 Gene。默认资产仍由 `tools/fetch_mmd_assets.py` 获取，保持忽略。未加载角色时也能查看面板，但不能应用到不存在的目标；可使用 `--mmd=模型路径` 指定角色。

已有源码可用 `--script-source=完整路径.cs` 打开（不自动执行），已有程序集仍可用 `--script=完整路径.dll` 加载执行。视口入口使用 Unicode 命令行，源码文件名、注释及骨骼名支持非 ASCII 字符。

## 编辑流程

1. 在左侧写 C#，右侧查当前角色的骨骼和表情索引、名称及 API。
2. F5 / Ctrl+Enter / “编译并应用”：编译当前缓冲区，包括尚未保存的修改；引擎继续渲染，编译器在独立后台进程运行。
3. 编译成功后替换当前脚本，无需重启引擎；每次替换创建独立 Mono 应用域，旧域卸载，新域静态字段重新初始化，脚本 time 从 0 开始。
4. 编译失败或入口签名错误时，显示诊断（编译错误含文件、行、列），旧脚本继续运行。
5. “暂停/继续”控制脚本 tick；“停止”卸载脚本并恢复它覆盖前的骨骼、表情设置。场景自身的 VMD、IK、物理仍按视口开关更新。
6. 运行异常会显示异常内容与 Mono 提供的堆栈，停止该脚本并恢复覆盖；引擎保持可用，可修改后再次 F5。

Ctrl+O 打开，Ctrl+S 保存，Ctrl+Shift+S 另存为。源码使用 UTF-8 保存。默认工作区 `out/scripts/RigScript.cs`；未保存草稿在引擎关闭时写到 `out/scripts/Recovery.cs`，可从“打开”恢复。关闭编辑窗口仅隐藏，不停止脚本，不丢当前缓冲区。

后台编译使用独立源码快照和 DLL，放在忽略的 `out/script_cache/`。只保存文件不会自动运行，编译也不会覆盖磁盘上的原源码；保存和编译是两个独立操作。

## 脚本入口与 API

```csharp
using System;
using Rme;

namespace Rme {
    public static class RigScript {
        public static void Update(float time, float dt) {
            int head = Native.FindBone("頭");
            if (head >= 0)
                Native.RotateZ(head, (float)Math.Sin(time * 2) * 15);
            if (Native.MorphCount() > 0)
                Native.SetMorph(0, 0.5f + 0.5f * (float)Math.Sin(time));
        }
    }
}
```

| API | 含义 |
|---|---|
| `BoneCount()` / `MorphCount()` | 当前目标的骨骼、表情数量 |
| `BoneName(index)` / `MorphName(index)` | 当前目标的 UTF-8 名称；无效索引返回 null |
| `FindBone(name)` / `FindMorph(name)` | 名称到索引，未找到返回 -1 |
| `RotateZ(bone, degrees)` | 相对当前原生动画的骨骼局部 Z 轴增量，单位为度 |
| `TrySetBoneRotation(bone,x,y,z,w)` | 四元数增量，成功返回 1，否则 0 |
| `SetMorph(morph, weight)` | 表情覆盖，权重 0..1；非法输入抛托管异常 |
| `TrySetMorph(morph, weight)` | 检查式表情设置，成功返回 1，否则 0 |
| `Log(message)` | 输出到面板诊断区；总长度受限 |

公共接口单独编译为 `build_msvc/scripts/Rme.ScriptAPI.dll`。面板自动引用，不要求把 Native 定义复制到用户源码里。`scripts/RigScript.cs` 是可从命令行加载的示例与桥接测试；运行时用户源码不必含其中的测试类。

每次 Update 的骨骼、表情编辑先暂存；托管调用失败则不提交该次修改。停止/替换时只恢复脚本触及的属性，不清空角色其他表情设置。现有 MMD 绑定数据和父子层级不被改写。

## 验证

- `test_script_session`：真实编译器启动、重复编译请求、源码应用、Native.Log、暂停/继续、编译失败保留旧代码、缺失入口、连续 8 次替换后的新代码与静态状态、停止恢复、运行异常恢复、编译期间停止不延迟应用。
- `test_mono`：原 PMX 与模块骨架桥接、约束、异常和顶点变形回归。
- `python tools/validate_script_editor.py`：mmd_viewer / rhi_viewer × Vulkan / D3D12，共四组真实窗口操作；中文文件路径/内容、编译、错误、恢复、保存内容一致性、暂停/停止、F6、编辑输入不触发视口热键及原生验证层。
- 截图和日志：`out/profiling/script_editor/`，验证摘要 `verification.json`。

## 边界

当前编辑器是 Windows 原生多行文本面板，支持基本编辑、撤销和快捷键，没有语法补全、调试断点或多文件 C# 项目管理。当前界面脚本目标是所加载的 MMD 角色；底层 MonoHost 也支持模块骨架。场景对象、音频和输入的 C# API 见下文「玩法脚本」，在游玩时可用。

脚本是进程内可信代码，不是隔离执行环境。无限循环和脚本自行创建的线程不受姿势事务保护；time/dt、目标编辑和日志桥接在引擎主线程工作。热替换会重置脚本静态状态，尚不迁移托管对象或字段。

## 对照的官方资料

- [Mono embedding](https://www.mono-project.com/docs/advanced/embedding/)：嵌入、托管调用与异常捕获。
- [Mono 6.12 应用域实现](https://github.com/mono/mono/blob/mono-6.12.0.206/mono/metadata/appdomain.c)：创建、配置和卸载。`mono_domain_set_config` 的配置文件名必须为非空指针，不能因未提供配置文件就传 nullptr。
- [Microsoft wmain](https://learn.microsoft.com/en-us/cpp/text/support-for-using-wmain)：Windows Unicode 命令行。
- [Microsoft edit controls](https://learn.microsoft.com/en-us/windows/win32/controls/edit-controls)：原生编辑控件。

## 玩法脚本：`Rme.GameScript`

游玩用的程序集在「世界 / 游玩」页指定，入口是 `Rme.GameScript.Update(float time, float dt)`，游玩时每个固定步调用一次。
`Rme.ScriptAPI.dll` 要和游戏 DLL 放在同一个文件夹。`SceneNative` 提供：

| API | 含义 |
|---|---|
| `ObjectCount()` / `ObjectAt(i)` | 场景模型的数量与编号（编号就是项目文件里的对象编号） |
| `TryGetPosition` / `TrySetPosition` / `TryDestroy` | 读取、移动、删除模型，碰撞体同步更新 |
| `TryGetPlayer(out x, out y, out z)` | 玩家脚底的位置；没有可玩角色时返回 0 |
| `TryMovePlayer(x, y, z)` | 把玩家放到指定位置并停下 |
| `ShowText(status, banner)` | 左上角状态栏和画面中间的横幅（第一行大字），持续到下次更换；空文字隐藏对应部分 |
| `ActionValue(action)` | 按键：0 前、1 后、2 左、3 右、13 空格（互动 / 跳跃）、14 奔跑，范围 0..1 |
| `Raycast` / `RequestSound` | 射线检测；在指定位置播放音频文件 |

移动、文字和声音在 `Update` 成功返回后才生效。脚本按文件名播放的声音要登记为项目资源，导出时才会带上。
完整例子见 [星屿拾光](../examples/games/star_isles/README.md)。

自动检查可用 `--play-path=x,z;x,z,j;...` 让玩家依次跑过各点（`j` 表示到达时起跳）；`--play-press=1,1.7,p4,...` 在游玩的第几秒按一下跳跃键（`p` 为暂停键），只按住一帧画面。

从暂停菜单「返回主画面」时，物体、玩家和世界时间回到游玩开始时的样子，脚本也重新载入（静态变量清零），再按「开始游戏」就是新的一局。

用 `--runtime --play` 启动的游戏（包括导出的 EXE）没有 C# 脚本编辑器菜单和 F6，窗口标题是主画面的标题，输入法在游戏窗口里关闭。
