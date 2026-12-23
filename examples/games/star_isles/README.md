# 星屿拾光（Star Isles）

用 RollingMesh Engine 做的完整小游戏：在漂浮的小岛上收集 10 颗光晶，躲开巡逻无人机，打开星门后离开。
模型、天空、音乐和音效都由 `build_game.py` 生成，没有外部素材。

```powershell
python examples/games/star_isles/build_game.py
.\build_msvc\rhi_viewer.exe --backend=d3d12 --runtime --play out/games/StarIsles/StarIsles.rmeproj
```

需要 Python（numpy、Pillow）、已编译的引擎和 Mono 工具链。生成的 `StarIsles.rmeproj` 可以用 Studio 打开编辑，F4 试玩。

| 操作 | 按键 |
|---|---|
| 移动 / 奔跑 | WASD / Shift |
| 跳跃，结束后重新开始 | 空格 |
| 转视角 | 拖动鼠标 |
| 暂停、返回主画面 | Esc |

限时 2 分钟，3 条命；撞到无人机或掉下小岛各扣一条。

- `StarIsles.cs`：全部玩法，C# `Rme.GameScript`。
- `build_game.py`：关卡、模型、贴图、声音和项目文件。物体编号 101 起是光晶，201–204 是无人机，301 是栅栏。
- 检查：`python tools/validate_star_isles.py` 在 Vulkan、D3D12 和导出的 EXE 上从主画面打到通关，并检查失败、重玩、冲刺中跳跃和返回主画面后重开。
