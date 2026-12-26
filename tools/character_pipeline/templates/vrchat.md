# {display} · VRChat 模型

**没有在 Unity 和 VRChat 里试过**：做这个模型的电脑上没装 Unity。第一次使用请按下面的步骤检查。

## 使用步骤

1. 用 VRChat Creator Companion（VCC）新建一个 Avatar 项目。Unity 版本用 VCC 指定的那个（2022.3.22f1）。
2. 把 `Assets/{name}` 整个文件夹拖进 Unity 的 Assets。
3. 点顶部菜单 **{name} → 一键设置**。完成后会弹窗，两个模型都应显示「人形骨骼正常，表情齐全」。
4. 场景里会出现 `{name} PC` 和 `{name} Quest`。打开 VRChat SDK 面板，登录后选 `{name} PC` 上传。
5. 要支持 Quest 和手机：把 `{name} PC` 的 Blueprint ID 复制到 `{name} Quest`，平台切到 Android，再上传 `{name} Quest`。

重做设置时，先删掉场景里的模型，再点一次菜单。已有的材质、菜单和动画会保留；想恢复原样，把 `Generated` 文件夹也删掉。

## 两个版本

| | 电脑版 | Quest 版 |
|---|---|---|
| 三角面 | {pc_tris}（Good 上限 70,000） | {quest_tris}（Medium 上限 15,000） |
| 骨骼 | {pc_bones} | {quest_bones} |
| 材质 | 2 | 2 |

面数按电脑 Good、Quest Medium 的上限控制，评级以 SDK 面板显示为准。身高约 {height} 米。

## 表情

右手手势：✌ 笑、手枪 眨眼、张开手 惊讶、食指 生气、摇滚 困扰、拇指 害羞。
表情菜单里也能选，另外多一个「闭眼」；「手势表情」可以关掉手势触发。
说话有口型，平时会自动眨眼。惊讶和生气时嘴型固定，不跟说话动。

## 已知情况

- 眼睛画在贴图上，眼珠不会转。
{notes}- 头发和衣摆的软硬没有实际调过，不满意就改 PhysBone 的 Pull、Spring、Immobile。
- 材质用的是 `VRChat/Mobile/Toon Lit`。电脑版可以自己换成 lilToon 等着色器。
