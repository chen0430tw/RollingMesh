# RME Studio 统一入口

构建完成后双击 `build_msvc/rme_studio.exe`，即可进入编辑器，无需添加 `--gui`。
这是 Windows GUI 程序，不弹出控制台；使用与公共 RHI 视口相同的 Vulkan / D3D12
运行时和功能模块，并嵌入 RollingMesh 原始图标。

## 工作区初始化

首次无参数启动会在 `%LOCALAPPDATA%/RollingMesh/Studio/DefaultProject` 建立
`Studio.rmeproj`、初始地面场景、自制机器人角色配置及资产登记，并创建
Assets、Materials、Motions、Plugins、Scenes、Prefabs、Scripts、Audio、Builds
目录。再次启动读取已有项目，不覆盖编辑结果。

```powershell
D:\RollingMesh\build_msvc\rme_studio.exe
D:\RollingMesh\build_msvc\rme_studio.exe --project="D:\MyGame"
D:\RollingMesh\build_msvc\rme_studio.exe "D:\MyGame\game.rmeproj" --backend=d3d12
```

工作区路径可以包含中文和空格。显式传入 `--scene=` 时保留原有场景编辑启动方式。
当前是本机开发构建，仍需同一构建目录中的依赖、着色器与示例资源；游戏分发请
使用[游戏导出](EXPORT.md)，不要只复制 Studio 的一个 EXE。

## 统一菜单

文件菜单提供新建、打开、保存、另存为、导出游戏、[导出角色](CHARACTER_PIPELINE.md)和退出；新建项目不会覆盖已有项目
或同名初始场景。工具面板菜单直接切换已有的 13 个面板：世界时间／游玩配置、
流式资源、联机、Assets、模型／材质、动作、粒子、项目／导出、插件、
选择／套装、渲染光谱、光源和 DPFMS 光学。

运行菜单提供 Play/Stop（F4）与原生 C# 脚本编辑器。脚本编辑器沿用已有的
Mono 实现，骨骼操作仍需加载 MMD 目标。菜单整合不代表新增了各平台的图形后端。

工具栏提供打开、保存、撤销、重做、游玩、暂停、重置相机、预览、脚本和面板开关。布局、撤销和点击选取见 [GUI 说明](GUI.md)。

AVG（视觉小说 / Galgame）剧本的写法与使用见 [AVG 模式](AVG.md)；FBX 与 Unity 场景导入见 [UNITY.md](UNITY.md)；导入插件与 Minecraft NBT 示例见 [PLUGINS.md](PLUGINS.md)。2.5D 切片模式（模型切片堆叠 + 阴影渐变 + 俯视正交镜头，横向卷轴，可导出切片图）见 [STACK25D.md](STACK25D.md)。

## 删除资产与场景对象

Assets 面板的「删除所选资产」移除本项目的 `.rmeasset` 登记。
勾选「同时移除该资源的场景实例」（默认勾选）会移除同一来源的场景实例，
并清除匹配的游玩角色预览；不勾选则保留场景中的引用。原始素材及依赖文件始终保留。
缺失源文件的登记也可以移除。再次导入原文件可重新添加。

选择／套装面板的「删除所选对象」只删除选中的场景实例，保留资产登记与原文件。
场景改动通过正常保存项目持久化；资产登记在点击删除时即更新。
刷新资源列表或重新打开已保存项目，不会自动把移除的登记加回来。

Del 键仅在 Assets 列表、场景对象列表或视口拥有键盘焦点时触发相应删除，
在文本输入框中仍用于编辑文字。Play 期间禁用资产和对象删除，先停止游玩再编辑。

## 导出角色

「文件 → 导出角色…」把一个绑好骨骼的 GLB 一次做成 GTA SA、GTA VC、实况足球 2021、MMD、VRChat 和 Live2D 的成品。

1. 点「浏览…」选模型，或把 GLB 拖进窗口。先在资产栏选中 GLB 再打开窗口，会自动填好。
2. 点「识别五官」（约 20 秒），右边显示脸部和找到的眼睛、眉毛、嘴、下巴。
3. 位置不对就直接拖。红框拖边改大小，拖中间整体移动，左右眼对称；方向键每次移动 0.5 毫米。
   外套、裙子不该飘就取消勾选。肤色、发色不对，用取色按钮在图上点一下。
4. 勾选格式，点「开始导出」。六种全做约四到五分钟；完成后可在「查看」里看各格式的检查图。

- 没动过的标记继续自动识别。改动存在输出文件夹的 `<名字>-profile.json`，下次选同一模型和文件夹会自动读回，命令行也能用。
- 虚线表示没认出来，只是占位。把认不出的那项拖到位，再点「识别五官」。
- 「停止」或关闭 Studio 会结束后台的 Blender 和 Python。做完的步骤会保留，再次开始时跳过。关闭这个窗口不影响导出。
- 输出文件夹里已有别的模型做的同名角色时，会先询问再覆盖。
- 格式旁写着「缺少 …」表示没有需要的参考文件，见[需要准备的东西](CHARACTER_PIPELINE.md#需要准备的东西)。
- 会自动选用装有 `numpy`、`scipy`、`pillow` 的 Python；也可以用环境变量 `RME_PYTHON` 指定。

## 验证

`python tools/validate_character_export.py` 用替身流程检查导出角色窗口，约 15 秒，不需要 Blender；
加 `--real 模型.glb` 会再用真正的流程识别一次。


`python tools/validate_studio.py` 验证 Windows GUI 子系统、首次初始化、全部菜单
面板、资源登记删除、场景实例删除、Del 焦点、Play 限制、保存重开及两个 RHI 后端。
报告在 `out/profiling/studio/report.json`；CPU 编辑器测试覆盖原文件保留、
跨项目删除拒绝、失效资源登记删除和新建项目不覆盖。
