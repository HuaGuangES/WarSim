# WarSimFramework 0.3.0 范例使用指南

![实战接敌与引燃效果](Examples/Live.png)

*UE 5.9 离屏实拍。士兵由表行对应的顶点动画材质驱动，武将使用独立骨骼角色。*

## 从仓库启动

检出 `codex/review-fixes-20261215` 后，先看[插件内容](../Plugins/WarSimFramework/Content)。仓库直接保存了 76 个资产包与 4 张地图。只看效果不需要 Blender、MCP 或重新导入 FBX。

在 Windows 工程根目录运行下列命令。脚本使用 Python 3.10 及以上版本的标准库，编译需要 UE 5.9 Win64、Visual Studio C++ 工具链与 Windows SDK。若脚本无法定位引擎，追加 `--engine "本机的 UE 5.9 Engine 目录"`，或设置 `UE_ENGINE_DIR`。

```powershell
python Tools/Art/preview.py
```

[预览脚本](../Tools/Art/preview.py)默认为本次运行新建 `Saved/Art03/Preview-*/`，复制源码、配置和仓库内的资产，在副本内编译后启动实战。可复制终端打印的独立工程目录，后续加 `--project "该目录"` 复用该次编译。复用时读取副本已有的源码和资产。修改仓库后省略该参数即可重新取样。指定现有工程时，UE 会在该工程内写入日志及本地配置。

### 实战操作

默认镜头中青方在左，赤方在右。两边各有 20 名步兵、20 名卫队、12 名弓手、6 名骑兵和 1 名统领。顶部数字只统计士兵。士兵根据阵型、寻路和战斗规则自行接敌，玩家控制青方。

| 阶段 | 操作 | 效果 |
| --- | --- | --- |
| 布阵 | Z / X | 起风 / 骤雨，观察顶部风力及天气 |
| 布阵 | 空格 | 开战，双方冲锋 |
| 战中 | 1 / 2 | 冲锋 / 固守，沿用指令冷却 |
| 战中 | Q / E | 震慑 / 引燃，以青方统领最近的在场敌军为目标，检查距离和冷却 |
| 战中 | 空格 | 暂停或恢复逻辑推进 |

`--auto` 跳过战前选择，在开战后前 12 秒内依次尝试一次引燃和震慑。自动操作与手动操作共用距离、阶段及冷却校验。场地中央 36 × 20 米为推演平地。门楼、树木、旗帜和营火属于外围布景，不参与寻路。地表火焰与浓烟由格子状态决定。天气 HUD 反映模拟状态，当前没有全屏雨幕。

## 四张地图

在 UE 内容浏览器设置中打开“显示插件内容”，进入 `WarSimFramework / Examples / Maps`，双击地图后使用 PIE 查看相机构图。地图保存玩家 0 的自动激活镜头、布景和光源，可独立打开。实战需显式指定宿主模式，直接打开战场地图展示陈列军阵。

| 预览参数 | 地图 | 检查重点 |
| --- | --- | --- |
| `--map Campaign` | [L_Campaign](../Plugins/WarSimFramework/Content/Examples/Maps/L_Campaign.umap) | 城寨与村庄之间的道路、桥梁、河谷和农田 |
| `--map City` | [L_City](../Plugins/WarSimFramework/Content/Examples/Maps/L_City.umap) | 主城、门楼、作坊、农田与建筑比例 |
| `--map Battle` | [L_Battle](../Plugins/WarSimFramework/Content/Examples/Maps/L_Battle.umap) | 同一套兵种模型的两侧配色、阵形与静态武将 |
| `--map Elements` | [L_Elements](../Plugins/WarSimFramework/Content/Examples/Maps/L_Elements.umap) | 火焰、烟柱、水花、浮冰和碎冰的循环 |
| `--map Live`（默认） | 同一张 L_Battle | 动态实例、骨骼武将、技能和战局 HUD |

大地图、城镇与元素场景用于美术陈列。战略推演和城建交互仍由既有宿主演示负责。进入实战的关卡 URL 为 `/WarSimFramework/Examples/Maps/L_Battle?game=/Script/WarSim.WSFExampleBattleGameMode`。[实战模式](../Source/WarSim/Private/Demo/WSFExampleBattleGameMode.cpp)加载资源后隐藏带 `WSF.Preview` 标签的陈列军阵与武将，原有宿主默认关卡和插件运行时接口保持不变。

### 地图实拍

以下画面来自独立重建副本的游戏相机，点击可查看原图。

| 大地图 | 城镇 |
| --- | --- |
| [![河谷大地图](Examples/Campaign.png)](Examples/Campaign.png) | [![城镇和农田](Examples/City.png)](Examples/City.png) |
| **战场陈列** | **环境循环** |
| [![双方陈列军阵](Examples/Battle.png)](Examples/Battle.png) | [![火焰烟柱和水冰效果](Examples/Elements.png)](Examples/Elements.png) |

## 资产复用

- [兵种和武将表](../Plugins/WarSimFramework/Content/Examples/Data)含 `Infantry`、`Guard`、`Archer`、`Cavalry` 与 `Commander`。从表行的表现资产进入网格和材质。使用“工具 → WSF 配表校验台”检查选中表、表现资产、技能和规则。
- [战斗配置](../Plugins/WarSimFramework/Content/Battle)含规则与四个技能。双击 `DA_Sweep` 或 `DA_Ignite` 进入时间轴，预览蒙太奇选 [AM_Hero](../Plugins/WarSimFramework/Content/Units/Animations/AM_Hero.uasset)，查看 `Attack` 段。震慑在 0.3 秒触发命中，引燃在 0.4 秒写入地表。起风和骤雨属于战前军师技。
- [环境配置](../Plugins/WarSimFramework/Content/Environment)含平原、森林、浅水、高台、焦土五种地表，以及反应矩阵。实战示例取平原，数据回归另在林地验证引燃持续期。
- [角色资源](../Plugins/WarSimFramework/Content/Units)以足底为原点，正 X 向前。士兵使用顶点动画纹理（VAT），骑兵与坐骑同步采样，另提供独立坐骑模型。主将使用骨骼网格、动画蓝图及蒙太奇。[宿主舞台](../Source/WarSim/Private/Demo/WSFExampleBattleStage.cpp)根据速度切换行军与冲锋，技能段落优先。
- [建筑](../Plugins/WarSimFramework/Content/Campaign/Buildings)与[环境道具](../Plugins/WarSimFramework/Content/Environment/Props)以顶点色着色。范例采用低多边形造型和刚性关节权重。烟火等效果使用不透明动画网格，每段 24 帧、2 秒循环，无 Niagara 依赖。环境材质使用引擎时间，战局暂停时装饰循环仍可播放。

## 从源文件重建

[源模型目录](../Tools/Art/Source)保存可打开的 Blender 场景与武将 FBX。自动重建的输入来自[建模及动作脚本](../Tools/Art/Blender)和[地图布局脚本](../Tools/Art/layouts.py)。美术手改的 .blend 文件请单独保留，脚本不会读取这些手改记录。当前验证环境为 Blender 5.3.1 与 UE 5.9 Win64 Development。

```powershell
python Tools/Art/rebuild.py
```

可用 `--blender` 和 `--engine` 分别指定可执行文件与引擎目录。也可设置 `BLENDER_EXE` 和 `UE_ENGINE_DIR`。只生成源数据可加 `--inputs-only`。使用 `--reuse-inputs "上次的 Inputs 目录"` 将跳过 Blender 和布局生成，仍会创建新的 UE 副本。

1. [重建脚本](../Tools/Art/rebuild.py)在 `Saved/Art03/Rebuild-*/Inputs` 下独立生成角色、场景、元素与布局。Blender 使用后台进程，不依赖桌面已打开的文件。
2. 复制白名单内的工程文件，跳过已有插件内容和构建目录。按模块编译后将本次生成的 DLL 登记到副本内的模块清单。
3. [编辑器命令行工具](../Plugins/WarSimFramework/Source/WSFEditor/Private/Examples/WSFBuildExamplesCommandlet.cpp)分进程执行 Materials、Meshes、Hero、Data、Elements、Maps。禁止覆盖已有同名包。输出位于副本的 `Plugins/WarSimFramework/Content`，不会自动回写工作区。
4. 另起 UE 进程运行 `WarSim.M3`。检查副本的 `Saved/Logs/ArtTests.log`、各阶段同名日志与终端退出码。验收比较资产结构、引用、运动采样和战局行为，UE 包的 GUID 与导入元数据可能变化。

### 审片与回归

使用以下命令在最近一次完整重建的副本中审片。每次截图会更新副本 `Saved` 中该地图的四张同名 PNG。实战和陈列战场使用相同文件名，需对比时请先留存上一组。

```powershell
$Project = (Get-ChildItem Saved/Art03 -Directory -Filter 'Rebuild-*' | Sort-Object Name -Descending | Select-Object -First 1).FullName
python Tools/Art/preview.py --project "$Project" --map Live --auto --capture
python Tools/Art/preview.py --project "$Project" --map Elements --capture
```

[审片命令](../Source/WarSim/Private/Tests/WSFExampleCapture.cpp)在网格和材质编译完成后开始计时，按 30 帧固定步长保存第 18、30、48、96 帧。用于检查构图和动作变化，不能据此推断实机帧率。全量回归范围及交接结论见[进度看板](Roadmap_Status.md)。
