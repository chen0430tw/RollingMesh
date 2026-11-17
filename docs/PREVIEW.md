# 引擎预览窗口

`rhi_viewer` 与 `mmd_viewer` 支持独立 Win32 预览窗口。预览使用同一个 RenderDevice 的第二交换链，在 GPU 上采样主视口的最终 LDR 图像；不会重新加载模型、另跑一遍物理、逐帧 CPU 读回或重复调色。因此现有 MMD、弹性修正、Sparks、MME、Live2D 以及 C# 修改都会随最终画面显示。

当前是**共享相机的最终画面预览**，不是两个独立摄影机同时渲染场景。鼠标在任一视口操作，都会调整这台相机；主渲染分辨率和宽高比决定内容，预览窗口按比例留边。

## 启动

```powershell
# 房间与场景，只显示预览窗口
& 'D:\RollingMesh\build_msvc\rhi_viewer.exe' --backend=d3d12 --preview-only

# 保留主窗口并打开预览，加载 MMD 角色
& 'D:\RollingMesh\build_msvc\rhi_viewer.exe' --backend=vulkan --mmd --preview

# 专用角色查看器；初始视角用度数、目标点用世界坐标
& 'D:\RollingMesh\build_msvc\mmd_viewer.exe' --backend=d3d12 --preview --preview-size=960x720 --preview-yaw=30 --preview-pitch=10 --preview-distance=3.5 --preview-target=0,0.9,0 --preview-fov=45

# 可和已有脚本编辑器、粒子/特效一起使用
& 'D:\RollingMesh\build_msvc\mmd_viewer.exe' --backend=d3d12 --preview --script-editor --sparks --mme
```

| 参数 | 含义 |
|---|---|
| `--preview` / `--preview=1` | 启动时显示独立预览 |
| `--preview=0` | 启动时关闭，不创建额外窗口/交换链；仍可 F7 打开 |
| `--preview-only` | 主视口隐藏但继续渲染，只显示预览 |
| `--preview-size=960x540` | 预览初始客户区尺寸，各边 128–4096 |
| `--preview-camera=front/back/left/right/top/iso` | 方向预设，保留目标点与距离 |
| `--preview-yaw=30`、`--preview-pitch=15` | 水平角与仰角，单位度；仰角限制 ±89° |
| `--preview-distance=5` | 到目标点的距离，0.15–1000 |
| `--preview-target=0,1,0` | 世界空间观察中心 |
| `--preview-fov=60` | 垂直 FOV，5–120° |
| `--preview-report` | 退出时输出预览呈现帧数及最终相机 |

相机参数也作用于主视口，即使预览未打开。参数按命令行顺序覆盖。`--hidden` 优先隐藏两种窗口，供已有自动截图工作流使用。

## 操作

- 右键拖动：绕目标旋转；有鼠标捕获，拖到窗口外仍可操作。
- 中键拖动：在相机平面内平移观察中心。
- 滚轮：按比例缩放；触控板的小幅滚动也保留精度。
- `F`：恢复启动参数指定的初始相机。
- `F7`：显示/隐藏预览；关闭预览不会发送引擎退出消息。
- 方向键旋转，W/S 前进/后退，保留键盘查看方式。

在仅预览模式下关闭预览，会重新显示主视口，避免留下无法操作的隐藏进程。预览可独立缩放、最小化和恢复；最小化时跳过额外呈现。失去鼠标捕获会结束拖动。C# 编辑器的输入框不会触发相机操作或 F7。

## 实现与限制

- `rhi::Presentation`：共享设备/队列的额外交换链，拥有独立 backbuffer、帧命令上下文和 Vulkan acquire/present 信号量。
- 两后端在单线程中按“主帧提交 → 预览帧提交”串行记录；资源与队列不复制。帧间等待使用已有 fence，窗口缩放/释放才等待队列空闲。
- 预览额外消耗交换链图像和一次全屏采样；不宣称完全没有 GPU/呈现开销。
- 目前只支持 Windows 上两个通用 RHI 视口；旧 `vk_viewport` 和独立 Live2D 样例未增加这套参数，但 RHI 场景里的 Live2D 能随最终图像显示。
- 主视口仍是渲染来源，主视口被最小化时其现有循环会暂停。希望只用预览时使用 `--preview-only`（隐藏主窗，不最小化）。
- 不包含完整编辑器、嵌入式 Dock 布局、独立第二相机或选中物体拾取。

## 验证

`test_preview_camera` 检查严格参数解析、预设、旋转距离不变性、平移、滚轮限幅、复位和非法数值。`test_presentation` 在 Vulkan/D3D12 交替提交共享纹理、缩放两个交换链、销毁重建，并验证原生校验错误为 0。

`python tools/validate_preview.py` 实际打开两个视口 × 两后端，验证鼠标、滚轮、复位、宽高比留边、缩放、最小化恢复、主窗口尺寸变化、关闭/F7 重开和编辑器焦点隔离。仅操作测试创建的 PID；截图期间仅测试预览临时置顶，产品窗口不会强制置顶。报告和截图在 `out/profiling/preview/`。

本轮验证结果：完整 CTest 31/31 通过；两视口 × 两后端的四组真实窗口交互全部通过，原生校验错误均为 0。另四组 MME 后处理 + 材质特效 + Sparks + 预览同时运行的 12 帧场景全部通过，预览帧数与引擎帧数一致。日志见 `out/profiling/preview/*_effects.log`。

Xbox/XInput 手柄默认支持：左摇杆平移、右摇杆旋转、LT/RT 缩放、A 复位、Y 开关预览。设备检测、参数与硬件证据见 [手柄输入](GAMEPAD.md)。
