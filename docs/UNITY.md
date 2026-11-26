# FBX 与 Unity 场景导入

## FBX

FBX 由 [ufbx](https://github.com/ufbx/ufbx) v0.23.1（MIT，`third_party/ufbx`）读取，统一为右手 Y 轴向上、米为单位。
每个网格按材质分面，保留基色、金属度、粗糙度与基色贴图；贴图在 FBX 记录的路径、同文件夹及
`Textures` / `Materials` 等常见子文件夹中查找。像其他模型一样可导入、拖放、设为人物（整体移动）和导出。
骨骼动画、混合形状与多套 UV 暂不导入。

## Unity 场景（`.unity` / `.prefab`）

在资产栏导入或拖入视口即可，整场景成为一次可撤销的操作。要求：

- 场景以**文本格式**保存（Project Settings > Editor > Asset Serialization = Force Text）；二进制场景会提示改设置。
- 场景位于 Unity 项目内（含 `Assets` 与 `ProjectSettings`），用于通过 `.meta` 的 GUID 找到网格、材质、贴图和预制件；
  也会查找 `Packages` 与 `Library/PackageCache`。

导入内容：

| Unity | 结果 |
|---|---|
| GameObject 层级、Transform（位置、任意旋转、非等比缩放） | 每个网格渲染器一个物体；旋转和缩放烘焙进 `Assets/Unity/<场景名>/mesh_N.obj`，导入后仍可移动、转向、缩放 |
| 内置 Cube / Sphere / Cylinder / Plane / Quad | 以引擎基本体按 Unity 尺寸重建；Capsule 以圆柱近似 |
| MeshFilter 引用的 FBX / OBJ 子网格 | 按 `.meta` 的子资源名在模型中查找，找不到时导入整个模型 |
| 模型或 `.prefab` 的预制件实例（可嵌套 8 层） | 应用实例根节点的位置、旋转、缩放修改 |
| `.mat` 材质（URP `_BaseColor` / `_BaseMap`，内置 `_Color` / `_MainTex`，`_Metallic`，`_Smoothness`） | 颜色、贴图（PNG / JPEG / TGA / BMP / DDS）、金属度、粗糙度 |
| 未激活的物体、禁用的渲染器 | 跳过 |
| SkinnedMeshRenderer | 以绑定姿势静态导入 |

Unity 是左手坐标：导入时把模型空间沿 X、世界沿 Z 镜像，朝向与三角形绕序保持正确。
模型的 `globalScale` 会被应用；FBX 文件单位与 Unity「使用文件比例」一致（例如以厘米建模的模型会很小，与 Unity 相同）。

不导入：脚本与组件逻辑、灯光、摄像机、地形、粒子、动画、预制件内非根节点的修改、
着色器效果与法线 / 遮罩等其他贴图、Unity 序列化的 `.asset` 网格。导入后状态栏和输出栏列出未能导入的项目及原因。

## 验证

`python tools/validate_unity.py` 生成一个最小 Unity 项目（中文路径；内置形状、父子层级、45° 旋转与非等比缩放、
材质颜色与贴图、OBJ 模型、模型与嵌套预制件实例、未激活物体），逐一核对导入后的位置、包围盒和材质。
设置 `RME_UNITY_FBX=某个.fbx` 时同时测试 FBX 模型与其预制件实例；加 `--studio` 在 Vulkan / D3D12 的 Studio 中导入、撤销、重做并截图。
目前以生成的项目验证，尚未用完整的真实 Unity 项目测试。
