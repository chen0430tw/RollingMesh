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

文件菜单提供新建、打开、保存、另存为、导出和退出；新建项目不会覆盖已有项目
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

## 验证

`python tools/validate_studio.py` 验证 Windows GUI 子系统、首次初始化、全部菜单
面板、资源登记删除、场景实例删除、Del 焦点、Play 限制、保存重开及两个 RHI 后端。
报告在 `out/profiling/studio/report.json`；CPU 编辑器测试覆盖原文件保留、
跨项目删除拒绝、失效资源登记删除和新建项目不覆盖。
