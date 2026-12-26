# 角色一条龙

一个绑好骨骼的 GLB 进去，直接得到多个游戏和软件能用的成品。每个目标都会读回检查并出图，
通过后才打包。

| 目标 | 产物 | 适用角色 |
|---|---|---|
| `sa` | GTA San Andreas 的 DFF 和 TXD | 任意 Mixamo 骨架 |
| `vc` | GTA Vice City 的 DFF 和 TXD | 任意 Mixamo 骨架 |
| `pes` | 实况足球 2021 整身模组 | 任意 Mixamo 骨架 |
| `mmd` | PMX：表情、腿部 IK、头发和衣服物理 | 动画风格的 Mixamo 人物 |
| `vrchat` | PC 和 Quest 两个 FBX，加 Unity 一键设置 | 同上 |
| `live2d` | moc3、物理、表情、动作和分层 PSD | 同上 |

同一个 GLB 也可以直接站进 RollingAnime 的场景当三渲二演员，由律表摆姿势，不必先导出成
别的格式：在场景文件里写一行 `actor`，见 [场景文件](SCENE_FORMAT.md) 和
[RollingAnime](ANIME.md)。

六种一次全做，一个模型只要一条命令。后三种要画表情、拆头发和衣摆，流程会先自动认出眼睛、
眉毛、嘴、下巴、头发、外套和裙子（`detect` 这一步），再按这个角色的比例去做。
没有双马尾、外套或裙子的角色，对应的部分自动省略。

## 用法

不想用命令行，就在 RME Studio 里点「文件 → 导出角色…」，见 [STUDIO.md](STUDIO.md#导出角色)。

```powershell
python tools/character_pipeline/pipeline.py --source D:\models\mira.glb --name Mira --display 米拉
```

已有配置的角色：

```powershell
python tools/character_pipeline/pipeline.py --profile alice
```

### 认错了怎么改

最方便的是在 Studio 的导出角色窗口里直接拖动标记。用命令行时，看输出目录里的 `<名字>-marks.png`，识别到的位置都画在上面。不对的话，
写一个 json 配置，只填要改的项，再用 `--profile 路径.json` 运行，不用改脚本：

```json
{
  "name": "Mira",
  "display": "米拉",
  "source": "D:/models/mira.glb",
  "marks": {"eye": [0.026, 0.067, 1.532, 1.568], "mouth": 1.477, "brow": 1.579, "chin": 1.438},
  "without": ["coat"]
}
```

- `eye` 是一只眼的内侧、外侧、下沿、上沿；`mouth`、`brow`、`chin` 是高度。数字照图上的刻度读。
- `skin`、`hair` 是颜色，写成 0 到 1 的三个数；`cut` 是裙子或外套从腰部开始的高度，0 表示没有。
- `jaw` 是下巴尖度，写在最外层，0 到 1。0（默认）照原模型，1 最尖。原模型脸太圆时用，六种格式都会改；原来的 GLB 不动。
- Live2D 的图层会先清理：去掉贴图放大后的斑驳，保留线条（`detail/l2d_clean.py`，所有角色都做）。
- 爱丽丝的 Live2D 另外按角色立绘重画（`detail/l2d_art.py`）：头发、眼睛、脸、蝴蝶结、衣领、领巾、皮带扣和裙摆花边是矢量线稿，其余衣服照贴图整理成清晰的色块再换成立绘的配色。形状都留在原来的位置，绑定和物理不变。这份画稿只适用于爱丽丝，别的角色只做清理。
- 3D 格式由 `detail/look.py` 改：所有减面后的网格一起把下巴改尖；爱丽丝的贴图另外照立绘重画成 4096（眼睛、脸、头发、配色、星形胸针、皮带扣），GTA 用 1024，实况足球用 2048，MMD 用 4096，VRChat 放 4096 原图、由 Unity 导入设置缩到 2048（手机 1024）。别的角色的 3D 贴图不改。
- `without` 里写 `coat` 或 `skirt`，表示不要当成会飘的外套或裙子。
- 完全认不出时会停下并说明缺哪一项，这时看 `_work/marks_raw.png`（带刻度，没有标记）。

- 默认输出到 `out/exports/characters/<名字>`（已被 git 忽略），`--out` 可以改。
- `--targets sa,vc` 只做一部分；`--targets marks` 只识别五官；`--plan` 只列步骤，不运行。
- 没有变化的步骤自动跳过，中途失败后重新运行会从失败处继续。`--force` 全部重做。
- 改标记只会重做识别和它后面的步骤，减面和拍照不用重来。
- `--progress` 另外输出 `@` 开头的进度行，给 Studio 用。
- `--jobs` 是同时运行的步骤数，默认 3。电脑吃力就改成 1。
- 每一步的日志在输出目录的 `_work/logs`。某个目标失败不影响其他目标。

重新运行会覆盖输出目录里的同名文件。手工改过的成品请先复制到别处。

## 输入要求

- GLB 或 glTF，Mixamo 骨骼名（有没有 `mixamorig:` 前缀都行），包含食指和中指的骨骼
- T 字姿势，面朝前方，单位是米，身高接近真人
- 只有一张颜色贴图；有多个材质时先烘焙成一张
- 名字不认识的骨骼（头发、饰品）会跟着头动
- 后三种适合动画风格的脸：眼睛睁开、嘴闭着、正面没有被头发完全挡住。写实脸、面具和兽头认不出来
- 权重要干净。自动清理袖口上错绑到头发的碎片，只认爱丽丝模型里的骨骼名；别的模型如果
  有这种碎片，检查图里抬手或放下手臂时会看到拉丝，需要先在 Blender 里修好

## 需要准备的东西

- Python 3，装有 `numpy`、`scipy`、`pillow`
- Blender 4.5（自动寻找，或用 `--blender` 指定）
- 参考骨架，默认放在 `out/profiling/character_refs`。这些是第三方数据，不在仓库里：
  - `vcdata.ms`：Vice City 人物的骨骼位置和朝向
  - `pesbones.json`：PES 2021 的骨骼位置和朝向
  - `live2dcubismcore.min.js`：可选。Live2D 官方 Cubism Core，要自行从官网下载并遵守其授权；
    有它和 Node 时，会用官方程序再验一遍 Live2D 模型
- `sa` 和 `vc` 还需要一个 San Andreas 原版人物 DFF，用 `--sa-reference` 指定，
  默认是 `vulkan/assets/GTA3IMG/ALI4.dff`

## 检查了什么，没检查什么

自动检查包括骨骼和权重、三角形朝向、绑定误差、文件引用、面数上限、
MMD 物理是否脱节、Live2D 参数是否都有效。数值超出范围就算失败，不会打包。

画面好不好看要自己看 `<名字><目标>-check.png`。**这些检查不能代替在目标游戏和软件里实际打开**；
GTA、PES、MMD、VRChat、VTube Studio 都没有在流程里启动。

## 结构

- `pipeline.py`：入口、调度、检查标准、打包
- `generic/`：任意角色通用的步骤
- `detail/`：识别、MMD、VRChat、Live2D 的步骤。`canon.py` 负责把各角色的比例换算到同一套标准坐标
- `profiles/`：角色配置；`templates/`：随成品附带的说明和脚本

`python tools/test_character_pipeline.py` 测试调度和参数检查，不需要 Blender。
