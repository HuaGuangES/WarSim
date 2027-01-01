# 城市关卡与同城开战试用

每个据点用「城市关卡」指定一张宿主地图。战略入口在进城和同城开战时按需载入这张地图。没有城市绑定的据点和道路遭遇仍按野战流程处理。

> 新关卡使用普通非世界分区地图。作为子关卡载入的城市里不要再放战略或战术剧本入口。共享资源和可选战术预设仍可复用，关卡本身保存地形和摆放。旧版未指定「城市关卡」的据点仍可使用原同城战场预设。

## 搭建最小场景

1. 在新建的城市关卡里进入「WSF 地形编辑」，新建 128 × 128 格、格长 100 cm 的平地。预留城外部署空间，中央做缓坡并刷一些实体乔木。可放置有唯一正编号的 WSF 墙体和门，再摆放普通 UE 装饰。只保留一个 WSF 地形并保存关卡。
2. 在单独的战略关卡放置 [战略场景入口](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignScenario.h) `WSFCampaignScenario`，允许平移，旋转保持零，缩放保持 1。提供照明、玩家控制器和 HUD。战略入口会在进城和战斗时接管城市地面。
3. 在 `Settings` 设置玩家阵营 1。准备两个据点和两支军队，句柄的编号和代次须保持一致。令据点 1 在 (0, 0)，归属 1，据点 2 在 (0, -800)，归属 2。加一条由 2 到 1 的道路，编号 1，保持默认可通行。给两城足够的建材和粮食。将 `StartingCity` 指向据点 1，保留开局暂停。
4. 据点 1 的「城市关卡」选择刚保存的地图。「同城战场预设」可选，提供规则、天气、武将等设置，地形以城市关卡为准。建设网格可设 6 × 6，建设格边长设 4。建设区自动居中，占 24 × 24 个战术格。边长允许 1～32，超出底图拒绝装配。通过 `BlockedCells` 指定不能建设的河道、山壁和道路。带移动阻挡的预摆墙和门会预留相交的建设格。
5. `Plans` 中添加类型名为 Store 的 2 × 1 建筑，工期 1 时段、成本 3。可在该城「建筑模型」按 Store 关联宿主的静态网格体。施工时用低体块，完工后按网格体包围盒底部接地，水平双轴贴合原始占地，按较小轴比例缩放高度，再按占地旋转。未配模型时使用占地体块。已指定但加载失败的模型会阻止开战。
6. `EncounterTroops` 选择使用 `FWSFTroopTableRow` 的数据表，添加一行 Line。两军各 12 人，均使用 Line，分别驻扎在各自据点。为敌军指定目的地 1，速度设 1000，随军带粮。城市和野战入口共用遭遇兵种表。已绑定城市发生同点遭遇时优先在当前世界开战，即使还配置了野战地图。

## 操作与预期

| 操作 | 验收结果 |
| --- | --- |
| 在坡上悬停，Tab 切换建筑，R 旋转，左键开工 | 占地标记贴合地面。施工足迹内地基齐平、清除密度，其他区域与原始关卡不变 |
| 右键拆除，再次施工 | 拆除释放占地，地基和清理记录保留。每次开工独立扣费 |
| Backspace 返回地图，空格恢复推进 | 来军抵达后战略时钟冻结。进城时也可接敌 |
| Enter 进入战术布阵 | 同一关卡、同一原点和格长。完整城市中的建筑既可见也阻挡移动、视野和弹丸。来军沿上一站方向入场，无来路驻军从对侧展开 |
| N 换队，↑ / ↓ 沿部署边移动，Enter 确认 | 战斗开始前暂停。镜头以本方部队为起点，WASD 平移、滚轮缩放、Home 回到当前队伍 |
| 1 冲锋，2 结阵，3 切换四倍速，4 鸣金 | 可绕过建筑跨分块前进。鸣金与溃逃经原入口附近撤离，不能从同侧远处直接消失 |
| 战中按 End，再按 Enter | 取消并保留原遭遇，临时地面、伤亡和战时毁树全部丢弃。可重新布阵 |
| 正常战斗至结算，保存并重新载入 | 仅接受当前会话、当前遭遇的有效战报。保留人员结果和被破坏的实体植被，弹坑、火场和临时水深随战局释放。战败幸存者优先退回安全的己方来路据点，失守时按原安全据点规则处理 |

## T12 来路与战报验收

- 在默认阵位布置预设深水，或在随军武将出生位置放置实体树。应向同一条边的空位平移。试排复用[初始水区](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFScenarioPlan.cpp)和[武将定位](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFHeroDeployment.h)，按各自半径检查入口与撤离目标。整边不通时保留遭遇，制图时仍需检查城内到出口之间的路线。
- 首次布阵回调销毁入口或切换控制器时，释放本次战局并恢复静态地面，保留回调另开的新局。取消重试期间遭遇序号可复用，已接管战局拒绝公开 `SubmitBattle`，只有核验旅程和战局版本的[结算回调](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignEncounter.cpp)可回写。自行处理遭遇的宿主仍可在未接管时直接提交。

## 存档边界

- 由 [战略快照](../Plugins/WarSimFramework/Source/WSFCampaign/Private/WSFCampaignSave.cpp) 保存每个建设格的地基高度、清理标记、按城去重的已毁实体标识以及当期来路。无城市绑定的剧本保持 v2，带绑定的剧本使用 v3。读旧档不会凭空创建地形绑定。需要启用新配置时从该配置开新局。
- 原始关卡和共享库只读。旧据点改绑城市关卡时需开新局。更换地图、改变预摆墙段布局、网格尺寸、格长、原点、植被种子或建设比例会使原绑定失效。原地修改了地形、玩法或撒点规则时由作者递增「底图版本」。读档前检查版本，不兼容时保留当前会话，未提供自动迁移。进入战斗后先退出或结算，再用战略入口读档。
- [战术装配](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFEncounterDeployment.cpp) 取上一站相对城市的主轴，等幅时优先 X。出口被建筑、树干或禁行地表占用时在同边试排。两军同边时分开入口。无法容纳编制时保留遭遇并报告错误。
- 本阶段仍使用单层高度场与已有胜负时限。未加入墙顶、桥面、攻城目标、建筑破坏、区域植被生态或分层导航。动态地形只对本局有效。局部细网格最多显示 32 × 32 个建设格，战斗使用完整底图。

## 自动化复验

在开发版编辑器的自动化窗口运行下列筛选项。测试只构造内存资产和临时世界，不依赖本地试用地图。

| 筛选项 | 检查内容 |
| --- | --- |
| [WarSim.M2.Scenario.CityBattle](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFCityBattleTest.cpp) | 共用底图、旋转地基、入口阻挡、跨区绕路、玩家换侧、版本拒绝、退回原据点、重复结算 |
| [WarSim.M2.Scenario.CityEncounterSession](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFCityEncounterSessionTest.cpp) | 真实世界子系统、相机与拾取、建造、首次通知和战中读档保护、取消重试、破障、自然结算、恢复存档 |
| [WarSim.M2.Scenario.CityLevelSession](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFCityLevelSessionTest.cpp) | 临时地图读写、真实子关卡显隐、预摆城墙、建设占地、存档兼容和释放 |
| WarSim.M2.Battle.Retreat | 四边出口、绕障、溃逃 |
| [WarSim.Performance.CityScale](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFCityScaleTest.cpp) | 256² 同城千人逻辑，4 栋建筑、64 株树、跨区绕障与形变。与 [T10](TerrainScale.md) 的带画面测试分开看 |
