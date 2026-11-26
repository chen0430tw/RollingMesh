# 插件：导入插件与 Minecraft NBT 示例

「插件」页管理两类插件（`*.rmeplugin` 清单）。从 Studio 安装的插件放在引擎插件文件夹（见 [GUI 的引擎设定档](GUI.md#引擎设定档)），
所有项目都能用；项目自己 `Plugins/` 里的插件也会列出（标「本项目」）。插件只在你点击启用后才运行，启用过的下次启动自动再启用：

| kind | 作用 |
|---|---|
| `mono` | C# 驱动当前 MMD 模型的骨骼与表情（需要 MMD 目标），见 [Mono 编辑器](MONO_EDITOR.md) |
| `importer` | **导入插件**：认领文件扩展名，导入 / 拖放这些文件时由插件读文件、生成网格；不需要 MMD |

## 导入插件约定

清单：

```text
name "Minecraft NBT"
kind importer
entry "MinecraftNbt.cs"
```

入口可以是 `.cs`（启用时用 Mono 编译到清单所在文件夹的 `.build/`，失败时显示编译器输出）或已编译的 `.dll`。插件提供：

```csharp
namespace Rme {
public static class Importer {
  public static string Extensions();      // 例如 ".nbt;.schem"
  public static void Import(string path); // 读文件并调用 Editor.AddMesh
}
}
```

`Rme.Editor.AddMesh(name, positions, triangles, r, g, b, a)` 与
`Rme.Editor.AddTexturedMesh(name, positions, normals, uvs, triangles, texture, r, g, b, a)`（法线、UV、贴图可传 null；UV 的 v=0 在图片顶部）：位置为米、右手 Y 轴向上的 x,y,z 序列，
三角形为从外侧看逆时针的索引；返回网格序号，数据无效时返回 -1。每个网格成为一个场景物体（写入
`Assets/Imported/<文件名>/mesh_N.obj`，颜色为材质），整次导入可撤销，原文件登记到资产库。
`Rme.Editor.OutputFolder()` 返回项目内 `Assets/Imported/<文件名>/files` 文件夹（按需创建），供插件写出解包的贴图等文件，
使项目不依赖临时目录。`Rme.Native.Log` 的输出显示在引擎日志。插件可使用 Mono 的 `System`、`System.IO.Compression` 等标准库。
未启用对应插件时导入会提示到「插件」页启用。C# 插件与引擎同进程运行，不是安全沙箱，只启用信任的插件。

## Minecraft NBT 示例插件

`examples/plugins/MinecraftNbt/`：纯 C# 实现，在「插件」页用绿色 ＋ 选择 `MinecraftNbt.rmeplugin`（或直接选 `.cs`）安装并启用；不要时选中后点红色 − 移除。

- **Java 版结构文件 `.nbt`**（结构方块保存，gzip / zlib / 未压缩，大端 NBT）：`size`、`palette`（多套时用第一套）、`blocks[{pos, state}]`。
- **Sponge 原理图 `.schem`**（版本 2 与 3，`Palette` + varint `BlockData`，索引 `x + z·宽 + y·宽·长`）。
- 每种方块合并为一个网格；两侧都是不透明方块的面被剔除，玻璃、树叶、水等不遮挡相邻面；方块状态 `[...]` 被忽略。
- 颜色按方块名（石头、泥土、木板、羊毛 / 混凝土 / 陶瓦的 16 色等）给定，未知方块使用由名字决定的固定颜色。
- 不支持：贴图、半砖 / 楼梯 / 栅栏等非完整方块形状（显示为整块）、方块实体与实体、基岩版小端 NBT 与 `.mcstructure`、存档区域文件 `.mca`。

## GTA IV 示例插件

`examples/plugins/Gta4OpenFormats/`（插件名 GTA IV openFormats）：读取 OpenIV 导出的 openFormats 文本模型，
以及 PC 版游戏的原生 RSC5 资源。

### openFormats


- `.odr`：取 `LodGroup` 中 High 级别列出的 `.mesh`，以及 `Shaders` 中各 `.sps` 的 `DiffuseSampler` 贴图名；
  也可直接导入单个 `.mesh`。
- `.mesh`：每个 `Geometry`（`ShaderIndex`、`Indices`、`Vertices`）成为一个网格。顶点行以「 / 」分字段：
  第一个为位置，其后第一个三值字段作为法线、第一个二值字段作为 UV，因此有无骨骼的顶点布局都能读。
- RAGE 为 Z 轴向上：位置与法线按 (x, z, −y) 转为引擎的 Y 轴向上；UV 原样使用。
- 贴图按名字在模型旁、同名子文件夹、上级与 `textures` 文件夹中找 `.dds / .png / .tga / .jpg`，或经 `.otx` 的 `Image` 行间接找到。
- 骨骼与蒙皮权重被忽略（静态导入）；只用 High 级 LOD。

openFormats 没有公开规范，以上布局依据社区转换器（OpenFormatObjConverter、openformat-to-obj）的解析代码整理，
未用 OpenIV 实际导出的文件验证；遇到不同版本的文件若导入失败，日志会给出出错的文件与原因。

### 原生 `.wft / .wdr / .wdd`（RSC5）

- 文件头 `RSC` 05、资源类型、标志（虚拟段与物理段大小），其后 zlib 压缩数据；内部指针 `0x5…` 指向虚拟段、`0x6…` 指向物理段（顶点、索引、贴图像素）。
- `.wft`（碎片，如车辆）：主可绘制体的 High 级 LOD；子部件按其骨骼的世界位置摆放。车辆只存一个车轮网格（通常在 `wheel_lf`），
  会复用到其余 `wheel_*` 骨骼，另一侧的车轮绕竖轴转半圈。`.wdr`：单个可绘制体；`.wdd`：字典中的每个可绘制体（`.wdd` 尚无实际文件验证）。
- 每个几何体按顶点声明读取位置、法线和第一组 UV（float2 或 half2）；同一可绘制体中使用同一张漫反射贴图的几何体合并为一个网格。
- 着色器的 `DiffuseSampler` 贴图名到同文件夹的 `.wtd` 贴图字典中找（与模型同名的字典优先）；DXT1 / DXT5 / A8R8G8B8 的最高级
  mipmap 写成 `.dds` 到 `Editor.OutputFolder()`。共享字典（如 `vehshare.wtd`）放在同一文件夹即可一并查找；找不到的贴图名记在日志里，
  该网格用灰色。
- RAGE 模型以原点为中心，整次导入整体抬高到最低点落在地面。蒙皮按绑定姿势导入，骨骼动画、车漆颜色、玻璃透明、损坏模型、
  碰撞（`.wbd`）、`.img` 归档与 `.ide / .wpl` 地图摆放未实现。
- 结构偏移取自实际游戏文件（`admiral.wft / .wtd` 测试通过）并与社区工具记载一致；其他补丁版本或改装文件布局不同时，导入会报出错原因而不会写入半成品。

## 验证

`python tools/validate_nbt.py` 在 Vulkan 与 D3D12 的 Studio 中：先确认未启用插件时的提示，再安装、启用（实际 Mono 编译）
示例插件，导入生成的 `.nbt` 与 `.schem` 小屋（中文路径），核对网格数与三角形数等于独立计算的可见面数，并撤销；
最后确认内置模块不能移除，再用红色 − 确认移除插件并核对项目中的文件已删除。
`python tools/validate_gta4.py` 安装并启用 GTA IV 插件，导入生成的 `.odr`（经 LOD 组引用 `.mesh`，贴图经 `.otx` 指向 PNG）
与骨骼布局的 `.mesh`，核对三角形数、贴图、Z 轴向上换算（墙在 Y 方向高 2 米）与 UV，并保存项目确认材质贴图；
再导入按同一结构生成的最小原生 `fence.wdr` + `fence.wtd`（核对落地、DXT1 贴图解包）。若本地有 `vulkan/assets/GTA4/admiral.wft`
（游戏文件，不在仓库中）也一并导入，核对 43 个网格（含四个车轮）与 `admiral.wtd` 贴图。
