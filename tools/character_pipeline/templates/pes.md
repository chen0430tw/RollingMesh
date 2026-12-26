# {display} · 实况足球 2021 整身模组

把一名球员换成{display}：{tris} 个三角形，2048 贴图，绑定 PES 2021 的身体骨骼。
**没有在真正的游戏里试过**，只做了文件读回和摆姿势检查。先备份存档再装。

## 内容

| 文件夹 | 作用 |
|---|---|
| `livecpk/{name}PES2021` | {display}本体（放在球鞋 k2180 里）；球员的脸、眼睛、牙齿和手隐藏 |
| `livecpk/{name}PES2021-HideKit` | 空的球衣部件，用来隐藏原来的身体 |
| `setup.py` | 改球员 ID、球鞋编号，生成隐藏腿部的文件 |

## 安装（需要 Sider 7）

1. 设置球员 ID（必做，默认的 00000 不对应任何球员）：
   `python setup.py --player 球员ID`
2. 用 CPK 解包工具从游戏的 `Data/dt00_x64.cpk` 导出
   `Asset/model/character/#Win/common_package.fpk`，然后运行：
   `python setup.py --common-package 导出的文件路径`
   不做这一步，原球员的袜子和大腿可能会从{display}身上穿出来。
3. 把 `livecpk` 里的两个文件夹复制到 Sider 的 `livecpk` 里，在 `sider.ini` 加两行：

   ```
   cpk.root = ".\livecpk\{name}PES2021"
   cpk.root = ".\livecpk\{name}PES2021-HideKit"
   ```

4. 用存档编辑器设置这名球员：
   - 球鞋 ID：**2180**
   - 长袖、球衣下摆塞进裤子、短袜
   - 不戴手套，不穿紧身内衣和紧身裤，不缠手腕和脚踝胶带
   - {display}按约 1.9 米制作，想矮一点就调低身高
5. 这名球员所在球队的**每一套**球衣（包括守门员）都要设置。用 Kitserver 的话写进各套的 `config.txt`：

   ```
   ShirtModel=176
   ShortsModel=16
   Collar=105
   WinterCollar=105
   ```

6. 游戏画面设置里关掉布料模拟。

如果编辑器不能填 2180，先选一双现有的球鞋，再运行 `python setup.py --boots 那双鞋的编号`。
这样所有穿那双鞋的球员都会变成{display}。

## 已知影响

- HideKit 换的是公用部件：场上**其他**球衣塞进裤子或穿短袜的球员，也会少掉球衣或腿。把他们改成下摆放在外面、普通袜子就不会。
- 同队其他球员用同一套球衣设置，领子和短裤也可能不显示。建议给{display}单独建一支队。
- 手指固定成放松的姿势，表情不动，头发和外套没有物理摆动。
