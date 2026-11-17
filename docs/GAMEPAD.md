# 游戏手柄输入

共用 `rme::input::Gamepad` 模块用于两个 RHI 预览视口及旧 `vk_viewport` 的玩家输入。当前 Windows 后端是系统 XInput 1.4，必要时回退 9.1.0；从 System32 加载，未安装或修改设备驱动。不是通用 DirectInput/HID 或原生 DualSense 后端。

## 这台电脑的检测与实际测试

Windows 枚举到 Xbox 控制器（USB VID_045E / PID_0B12）、正常的 XInput HID 节点，以及 ViGEm/Oray 虚拟驱动。HID 节点和控制器节点不能直接按两只手柄计数：实际 XInput 仅槽位 0 在线，其余三个返回未连接。

原生 `gamepad_probe` 读取到 XInput 1.4、connected=1/count=1/slot=0。初始摇杆小偏移在默认死区内，归一化输出为零。用户配合的两段记录共 1579 个变化样本：

- 左摇杆 X/Y 最大绝对值约 0.991/0.996；右摇杆 X/Y 均到过 1.0。
- A/Y 分别记录到 9 次按下边沿。
- RT 记录到连续变化，最高约 0.276（用户未扣到满行程）。
- 这两段记录没有 LT 变化，不能宣称实际验证了 LT 硬件；LT/RT 的归一化逻辑另有合成测试。
- 断连/重连逻辑采用可注入源测试，没有主动停用、卸载驱动或伪造系统设备，也没有将它冒称为实际拔插测试。

记录保存在忽略目录 `out/profiling/skeleton/gamepad_hardware.log`、`gamepad_controls.log`、`gamepad_hardware.json`。

## RHI 预览操作

手柄默认启用，应用主窗口或预览窗口获得前台焦点时响应；C# 编辑器和其他程序在前台时不移动视角。

| 手柄输入 | 预览行为 |
|---|---|
| 左摇杆 | 在相机平面内平移观察中心 |
| 右摇杆 | 旋转视角 |
| RT / LT | 拉近 / 拉远 |
| RB / LB 按住 | 加快 / 放慢平移和缩放 |
| A | 恢复启动参数指定的初始相机 |
| Y | 显示/隐藏独立预览窗口 |

预览视口仍是场景查看器，不把左摇杆冒称为驱动 MMD 角色行走；实际玩家移动接口见下一节。

```powershell
& 'D:\RollingMesh\build_msvc\rhi_viewer.exe' --backend=d3d12 --preview-only --gamepad-report
& 'D:\RollingMesh\build_msvc\mmd_viewer.exe' --backend=vulkan --preview --gamepad-slot=0

# 可禁用或调整死区，数值范围 [0,1)
& 'D:\RollingMesh\build_msvc\rhi_viewer.exe' --preview --gamepad=0
& 'D:\RollingMesh\build_msvc\rhi_viewer.exe' --preview --gamepad-deadzone=0.2

# 不启动渲染器也能查看当前手柄、轴、按键和扳机
& 'D:\RollingMesh\build_msvc\gamepad_probe.exe' --gamepad-report --seconds=30
```

参数：`--gamepad=0/1`、`--gamepad-slot=auto|0|1|2|3`、`--gamepad-deadzone=`、`--gamepad-left-deadzone=`、`--gamepad-right-deadzone=`、`--gamepad-trigger-deadzone=`、`--gamepad-report`。默认左右摇杆死区约 0.240/0.265，扳机约 0.118。

## 玩家与暂停菜单

旧 `vk_viewport` 使用同一模块合并到现有 InputState/ActionMap：

- 左摇杆或十字键移动；右摇杆视角；按住左摇杆加速。
- LB/RB 或 LT/RT 下降/上升；Back 切换飞行；Y 切换视角；X 下一动画；A 交互。
- Start 开关暂停菜单；菜单内十字键上下选择、A 确认、B 返回。
- 菜单消费按键后，会阻止该按钮在恢复游戏时继续触发动作，直到物理释放。

环境参数 `RME_GAMEPAD=0/1`、`RME_GAMEPAD_SLOT=auto/0..3`、`RME_GAMEPAD_DEADZONE=0.2`、`RME_GAMEPAD_REPORT=1`。原键盘配置 `RME_INPUT_CONFIG` 保留。CMake 与两个 BAT 构建脚本均加入共用实现。

## 实现与验证边界

四个槽位独立轮询；在线设备每次更新读取，离线槽位每 0.5 秒重查，避免每帧反复发现断开的设备。自动选择保持当前槽位，只有掉线才换到其他在线槽位；可显式锁定。断连立即清除轴/按钮。新连接或焦点恢复时，已按住的快捷键必须释放后重新按，避免切回引擎时误操作。

摇杆为径向死区并重映射到 0–1 强度，对角线不超过单位长度，-32768/+32767 两端对称。按下/释放边沿与持续按住分开；游戏代码不包含 XInput 类型。键鼠与模拟量合并，预览运动按 dt 积分。

`test_gamepad` 用注入源验证四槽位、稳定选槽、延迟重查、断连回退、重连、焦点、模态按键抑制、死区、扳机、映射、玩家移动和 30/144 FPS 相机一致性。原生设备工具读取真实 XInput，未引入虚拟驱动来通过测试。

没有实现震动、扳机反馈、陀螺仪、触摸板、每位玩家独立视口或手柄按键重绑定 UI；不是所有 USB 控制器都支持 XInput。

参考：[微软 XInput 入门](https://learn.microsoft.com/en-us/windows/win32/xinput/getting-started-with-xinput)、[XInputGetState](https://learn.microsoft.com/en-us/windows/win32/api/xinput/nf-xinput-xinputgetstate)。

本轮完整 CTest 32/32 通过。原生读取还分别在 `mmd_viewer`/`rhi_viewer` × Vulkan/D3D12 的四组 12 帧运行中确认 `connected=1 slot=0 count=1 active=1`，校验错误均为 0；日志在 `out/profiling/gamepad/`。
