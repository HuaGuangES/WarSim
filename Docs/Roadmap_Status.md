# WarSim & WarSimFramework — 研发进度与跨端交接看板

> 最后更新 2026-12-24
>
> **2026-12-24 · [L-07 战略行军与补给](#l-07-战略行军与补给) A 阶段通过。** 直接打开独立地图，验证选军下令、跨关补给和相向接敌。下一步是 B 阶段的动态路况与断供对照。
>
> **2026-12-24 · [L-09 千人会战](#l-09-千人会战) A～D 正式封板，提交 `96905d5`。** 从 00 进入正午或子夜，亦可独立开图。两种开局均分出胜负。全量 WarSim 390/390、TP_Blank 287/287。
>
> **2026-12-24 · [L-00 交互入口](#l-00-交互入口)正式封板，[R0～R5 插件重构验收](#r0r5-插件重构验收)完成。** 最终双宿主全量 382/382 与 279/279。保留 R3 冷却修正，第二局历史军令的个人停滞增加，列入 L-09 观察。
>
> **当前开发版为 0.3.0。** 分支 `codex/review-fixes-20261215`。从[范例使用指南](Examples.md)进入 00 交互入口、01 单军团行动与阵型、02 多军团协同与阵型对抗、03 战斗与弹道、04 水文与地形形变、05 天气与视野、06 武将与技能、四张陈列地图、实战演示与美术生产管线。
>
> [L-06 武将与技能](#l-06-武将与技能) A～D 已正式封板，提交 `ec0cf0e`。 [L-05 天气、元素与视野](#l-05-天气元素与视野) A～D 已正式封板，提交 `80dc691`。L-04 封板提交 `f3745b6`。
>
> **2026-12-22 · [L-04 水文与地形形变](#l-04-水文与地形形变)作为通用环境仿真验证关卡正式封板。** [L-03 战斗与弹道](#l-03-战斗与弹道)于 12 月 21 日封板，代码基线 `a6c9c1d`，封板记录 `a86f399`。 [L-02](#l-02-封板验收) 于 12 月 20 日正式封板，基线 `d77d8fc`。[L-01](#l-01-封板验收) 于 12 月 18 日封板。L-00 按原计划在六关齐备后启动。
>
> **WarSimFramework 0.2.0 已正式封板。** 制作人于 2026-12-16 确认全部 10 个模块封板。代码基线为 `codex/review-fixes-20261215` 分支的 `b7586a2`。
>
> UE 5.9 Win64 Development 独立副本编译通过。无头测试 165/165 通过（M1 29 项，M2 136 项），其中 43 项另经离屏渲染复跑通过。此处为 0.2.0 封板时的结果，新增内容验收见下文。封板后的变更遵循[架构约定](Architecture.md)。

---

## L-07 战略行军与补给

[独立地图](../Plugins/WarSimFramework/Content/Examples/Maps/L_07_Campaign.umap) · [操作指南](Examples.md#07-战略行军与补给) · [初态布局](../Tools/Art/campaign_march_layout.py) · [实机验证](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFCampaignMarchPlayTest.cpp)

**A 阶段**　用可摆放的战略场景装配两个势力、六个据点、七条道路。主路代价倍率 1，北岭 1.5，南渡 1.2。双方各 500 人，战略层只推进两个军团。玩家在暂停中下令进攻东关，红方从东仓前往西关。[第 5 段](Examples/CampaignMarch.png)确认经西关补给，西仓余粮 104，随军 9。[第 7 段](Examples/CampaignContact.png)在道路 2 中点接敌，两军进度各 50%，西仓余粮 98。冻结超过一个时段不再扣粮，Home 恢复初态。当前验证的是战略军团，未运行千人战术仿真。

**A 验证**　UE 5.9 D3D12 离屏定向回归，WarSim 24/24、TP_Blank 19/19。两端均跑过 `WarSim.Interactive.CampaignMarch` 的视口投影、鼠标选军与下令、空格推进、接敌冻结和 Home 重开。另覆盖战略仿真、视图和范例资产，WarSim 包含插件纯净性与确定性审计。

**后续计划**

- **B 路况与粮道**　增加逐时段推进、改路况、切换控制权、路线与粮源显示。分别验证出发前封路、途中变化、到站重算、不可达、断粮减速和恢复供给。明确正在通过的边遇到封锁时如何处理。
- **C 存读与遭遇**　独立试验存档，行军中途读回并复现同一事件。覆盖同刻到站、同边相遇、多军团竞争、无效存档和失败保留原状态。
- **D 目录与回归**　接入 00、重试与返回。替换图、阵营、军团及兵种配置，检查大图多军团的时段开销、标注负载及双宿主全量回归。跨世界入战和一次性战报回写按 [S7](ScenarioRefactor.md) 与 L-10 推进。

## L-09 千人会战

**2026-12-24 正式封板。** 保留 90 秒正战时限与原追击规则。首局含追击为 58.43 秒，历史第二局个人停滞 54 人帧，正常速度偶发长帧和二倍、四倍速负载列入后续专项。封板记录仅覆盖下述样本，继续跟踪不同编制与种子的节奏分布。

[独立地图](../Plugins/WarSimFramework/Content/Examples/Maps/L_09_GrandBattle.umap) · [操作指南](Examples.md#09-千人会战) · [布局](../Tools/Art/grand_battle_layout.py) · [交互测试](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFGrandBattlePlayTest.cpp) · [A 版第八秒](Examples/GrandBattleContact.png) · [A 阶段对照与计时](Examples/GrandBattleA.txt) · [B～D 验收](Examples/GrandBattleStages.txt)

- [x] **A　白昼河谷。** 2026-12-24，固定种子 109。112 × 104 米，双方各八个百人军团和一名主将。复用战术场景、军令、技能与结算，未新增关卡专用运行时代码。开战前统一重开到第零步，隔离加载期间的布阵时间差。两局仅改变首道军令，第 240 步后统一推进，不使用技能或调试干预。

| 开局军令 | 第 8 秒左侧平均阵心 X | 左 / 右幸存 | 阵亡 / 被俘 | 终局 |
|---|---:|---:|---:|---|
| 全军推进 | −4.901 米 | 213 / 108 | 1279 / 0 | 90 秒平局 |
| 驻定死守 | −26.000 米 | 180 / 105 | 1315 / 0 | 90 秒平局 |

**A 验证**　UE 5.9 Win64 Development，D3D12 离屏 PIE。WarSim 定向 38/38、TP_Blank 定向 35/35，均含会战、目录、技能、场景、资产和插件审计。两份战报按军团核对身份和人数守恒，主将另计。两宿主的阵心与结算读数一致。工作区编译通过，268 个插件源码与构建文件、11 个关卡相关资产与两份副本各 279/279 SHA-256 匹配。两宿主共四次计时中逻辑步 P99 最高 6.609 ms，帧间隔 P99 最高 15.895 ms，GPU P99 最高 5.758 ms。每个渲染帧至多推进一个逻辑步，截图单独采集。

**A 暴露的问题**　单团绑定演武场防御编组时，指定首员领队与取消指定领队的对照均出现 90 秒零伤亡。独立军团有大量伤亡但未分胜负。密集接战时军团条与主将条互相遮挡。

- [x] **B　编组、命令与胜负。** [通用规则](Architecture.md#会战中的军令前线与重整2026-12-24)区分默认待命与主动推进，领队使用前导方向，保留守点、失敌重整与接战后的纪律。正战优先处理可见战团，迂回失效时重新发令，残部自然恢复受编制约束。独立军团减员后以幸存者为中心平移槽位。未修改默认 90 秒、超时平局或追击时长。单纯提高溃退阈值仍两局超时，单纯放慢重整令先守局末 15 秒只剩 21 次普攻，均弃用。

**B 验证**　战术、指挥与历史复演等 86/86，追加残阵修复后定向 10/10。两个种子 × 有无领队 × 有无移动纪律通过。实图有领队、无领队的 1600 人编组在第 900 步分别减员 263/260、186/193。种子 239 的 256 人缩编第 1621 步结算，人数守恒。历史 3342 / 3407 步远射 342/337、近战 101/82、停滞 0/54 人帧均与封板基线一致，卸任与换帅后的后援仍发射 26/24 次。第二局个人停滞未改善。

| 首令 | 第八秒左军阵心 X | 幸存左 / 右 | 阵亡 / 被俘 | 正战 / 含追击 | 结果 |
|---|---:|---:|---:|---:|---|
| 推进 | −4.912 米 | 194 / 87 | 1319 / 0 | 48.43 / 58.43 秒 | 左胜 |
| 先守八秒 | −26 米 | 219 / 126 | 1255 / 0 | 52.70 / 62.70 秒 | 左胜 |

第一局含追击比目标下限短 1.57 秒，两局均为同种子对照，不能据此推断阵营胜率。B 最后一轮逻辑步 P99 最高 14.634 ms，帧间隔 P99 最高 29.737 ms，有 6 帧超过 33.33 ms。独立军团槽位修正前同机近邻轮逻辑步 P99 最高 14.444 ms，早一轮 7.536 ms，需结合后续实速样本判断。

- [x] **C　决策与可读性。** [名牌布局](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/WSFBattlePlateLayout.h)只处理观察方可见目标。稀疏时保留投影，密集时按侧排开并连到阵心，空间不够优先选中军团与主将。战报在结算时按团列出存亡、俘虏、士气与溃散，记录首次减员、首次溃退、追击与终局原因。

**C 验证**　定向 30/30。前 120 步累计可见军团数由正午 1920 降至子夜 1174。首团前移两米后，第 120 步阵心从 −9.514 米到 −7.612 米。在同一位置施放引燃，静风与起风的火势中心相对落点 X 为 −119.9 / +298.6 厘米，火格 442 / 370，顺风改变传播方向，火格总数并未增加。首轮实速每档采 240 帧，一倍 / 二倍 / 暂停瞄准 / 运行瞄准分别前进 129 / 332 / 0 / 11 步，帧间隔 P99 为 31.379 / 42.205 / 19.447 / 20.906 ms。二倍速有超预算帧。D 复测增加四倍速、单帧步数和群体同步耗时。

- [x] **D　独立交付。** [目录](../Plugins/WarSimFramework/Content/Examples/Maps/L_00_Showcase.umap)新增正午与子夜，覆盖 16 组开局及 7 次原条件重试。第 1879 步故意提交非法军团编号，原会话、暂停和表现保持不变。抬升场边空地后仍在第 1881 步结算，胜方和原因不变。连续重开三次，地形、时钟、人数复位，旧群体表现失效。两端各 16 次返回后主动 GC，追踪的 225 个旧对象、39 个旧面板均无存留。该检查只覆盖跟踪对象。实机见[名牌](Examples/GrandBattlePlates.png)与[战报](Examples/GrandBattleReport.png)。

**D 验证**　首次目录往返暴露测试将重试次数固定为六，改由实际用例统计后，全量 WarSim 390/390、TP_Blank 287/287。空白宿主的 287 项均在主工程通过。两端 37 条会战分段、结果、决策、变体、重开、军令复演及长测指纹记录逐条相同。核对工作区 270 个源码和构建文件、159 个资产及插件描述，两份副本各 430/430 SHA-256 一致。主工程测试副本另有本地跟踪测试和四个历史审查资产，未计入交付清单与筛选器。运行时代码不依赖宿主。

**1600 人压力场**　远射、混战、狭道各跑 2700 步，串并行逐步一致，两端指纹相同。并行 P99 两端最高分别为 29.871、23.884、28.584 ms。狭道每端有 2 步超出 33.33 ms，未连续超时。独立压力场、固定步 PIE 与实速 PIE 的计时口径不同。串行和动态涨水测试仍有长帧，详见[原始读数](Examples/GrandBattleStages.txt)。

**实速抽样**　UE 5.9 Win64 Development，D3D12 离屏 PIE，窗口请求 1600 × 900，开启 stat unit。每档从同图重开，预热 20 帧采样 240 帧。每格按 WarSim / TP_Blank 排列，耗时为 P99 毫秒。逻辑时钟正常为每秒 30 步。各档覆盖的交战时段不同，不能直接用于线性推算。

| 流速 | 实际逻辑步/秒 | 帧间隔 | 游戏线程 | GPU | 每帧推进步数 P99 |
|---|---:|---:|---:|---:|---:|
| 正常 | 30.0 / 29.9 | 34.83 / 33.13 | 28.05 / 28.07 | 9.12 / 8.58 | 1 / 1 |
| 二倍 | 60.0 / 59.9 | 45.40 / 39.41 | 40.40 / 33.65 | 12.66 / 12.55 | 3 / 2 |
| 四倍 | 119.9 / 120.3 | 57.22 / 55.25 | 54.75 / 48.97 | 15.72 / 15.87 | 7 / 7 |
| 暂停瞄准 | 0 / 0 | 21.83 / 20.16 | 21.02 / 19.96 | 11.21 / 7.73 | 0 / 0 |
| 运行瞄准 | 2.9 / 3.0 | 21.03 / 21.02 | 22.12 / 20.88 | 10.04 / 9.14 | 1 / 1 |

**同口径基线**　工作区编译通过后，在第三份独立 TP_Blank 中使用 `c8f89be` 源码、相同会战资产与相同计时测试复跑 A。两局复现正战 90 秒超时和原幸存人数。A → D 的两局逻辑步 P99 最高值 17.149 → 17.480 ms，实速帧间隔 P99 一倍 35.017 → 33.126 ms、二倍 34.692 → 39.408 ms、四倍 55.070 → 55.247 ms。二倍速增加 4.716 ms。每档仅一次 240 帧采样，两次二倍速样本分别覆盖 302 和 321 个逻辑步，包含的战斗阶段有差异。时间和机器负载也不同，不能据此归因为某段代码。

**性能边界**　四倍速群体表现同步 P99 分别为 0.599 / 0.504 ms，单帧推进步数 P99 达到 7。正常速度主工程帧间隔 P99 略超 33.33 ms，二倍、四倍速两端均有长帧。后续优先按固定战斗时间窗重复采样，分析多步推进时游戏线程中的仿真、流场重算与表现提交成本。

## R0～R5 插件重构验收

[运行契约](Architecture.md#r0r5-运行契约与兼容性) · [逐阶段筛选器、旧版对照与性能记录](Examples/RefactorStages.txt)

| 阶段 | 主要变更 | 阶段验证 |
|---|---|---|
| R0 | 活动局部署预检，失败页同步隐藏战术输入 | 先复现两项失败，修复后 66/66 |
| R1 | 自然结算先冻结结果，结束请求绑定原会话 | 28/28，覆盖暂停单步、合帧、回调换局与提前取消 |
| R2 | 物理特征在装配时解析，兼容旧标签的精确叶名 | 103/103，狭道与技能指纹沿用旧值 |
| R3 | 普攻、军令、技能、硬直按整数步计时，保护独立步进 | 245/245，七档近战与远射边界分别为 6、15、16、26、36、45、60 步 |
| R4 | 活动单位空间索引、按方向复核流场、同通行条件共享寻路 | 分段定位 36/36，批量寻路和缓冲优化各 98/98 |
| R5 | 视野与 HUD 快照、目录与增援配置、地图生产回滚 | 定向 94/94，补夜间火烟后双宿主全量见下 |

**双宿主验收**　WarSim 382/382，TP_Blank 279/279。均使用 UE 5.9 Win64 Development、D3D12 离屏 PIE，运行 `WarSim.M1+WarSim.M2+WarSim.M3+WarSim.Interactive`。工作区编译通过，274 个文件（267 个插件源码及构建文件、7 个入口相关资产）与两份副本逐项 SHA-256 匹配。跨宿主 42 项复演读数、结算和序列指纹一致。用新名称在隔离工程做两图命令行生产，第二图故意失败，第一图的地面和地图均已回滚。修正后同名重试生成四个包，再次执行拒绝覆盖且四包哈希不变。

**行为对照**　仅将倒计时恢复为逐步减秒，靶场和历史军令五个用例的 25 条记录全部回到旧版，说明下表变化由 R3 引起。五个正常耐久种子的结算、存活人数及最后出手帧与 L-00 D 一致，三个 1600 人长测的近战与远射次数也与旧版相同。冷却余量影响指纹。R3 之后三组 2700 步结果保持一致。

| 历史军令 | 远射 / 近战，旧 → 新 | 最长接触静止 | 累计停滞人帧 | 最长无正向位移 |
|---|---|---|---|---|
| 3342 步 | 323 / 96 → 342 / 101 | 29 → 9 帧 | 0 → 0 | 10 → 7 帧 |
| 3407 步 | 329 / 78 → 337 / 82 | 0 → 0 帧 | 30 → 54 | 40 → 61 帧 |

两组两米内远射均为 0。停滞统计按成员连续无进展达到 15 帧后逐帧累计。第二局第 2702 帧附近的 47 号单位值得继续观察，仍通过原有单人无正向位移小于 90 帧的要求。连续改令的纪律场射击数从 1112 变为 899，双方最远间距仍在原限制内。保留这些变化，后续按通用接敌、掩护和射击窗口复查，不依赖兵种名或样本帧号调参。

**性能**　原狭道并行峰值 WarSim 67.626 ms、TP_Blank 66.665 ms。R4 在第 0 步定位到 864 次跟随寻路，NullRHI 下分段基准 67.746 ms，在线共享代价与通道后 33.011 ms，再通过堆位置判断访问状态、避免清空四张全图缓冲，降至 22.328 ms。最终双宿主带渲染进程的纯仿真计时如下。每组均为并行模式 1600 人、2700 步，单位 ms。

| 场景 | WarSim P99 / 峰值 | TP_Blank P99 / 峰值 | 超过 33.33 ms 步数，主 / 空 |
|---|---|---|---|
| 远射 | 16.493 / 17.016 | 16.662 / 17.307 | 0 / 0 |
| 混战 | 13.384 / 13.671 | 13.496 / 14.006 | 0 / 0 |
| 狭道 | 16.539 / 22.702 | 16.626 / 22.323 | 0 / 0 |

**视口**　每个宿主在白天、暗区、白天浓雾、夜间火烟下各测 16 / 80 / 160 队，检查面板展开或折叠，固定暂停或移动镜头同时单步。每宿主 48 组共 4800 个有效样本。静止暂停的成员与军旗可见性、战术读数和徽标投影均无重复查询，全部组的成员数组预热后未扩容。各组 P99 最高值为 HUD 1.694 ms、群体后端同步 0.464 ms。覆盖游戏线程对应代码段，未测 GPU 和整帧帧率。移动组同时推进逻辑，不能单独归因于镜头。

**后续**　L-09 保留整帧 CPU / GPU、单人长时间无进展和多组改令专项。战略交接继续按 [S7](ScenarioRefactor.md) 单独推进。

## L-00 交互入口

[入口地图](../Plugins/WarSimFramework/Content/Examples/Maps/L_00_Showcase.umap) · [操作指南](Examples.md#00-交互入口) · [数据与生命周期](Architecture.md#交互入口与跨图配置2026-12-23) · [交互测试](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFExperimentDirectoryTest.cpp) · [输入测试](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFDirectoryInputTest.cpp) · [A 验收](Examples/DirectoryAcceptance.txt) · [B～D 验收](Examples/DirectoryStages.txt)

- [x] **A　目录往返和首个开局对照。** 01～06 可从目录进入，07～10 仅列出状态。按地图保留种子和预设，支持恢复默认、非法种子提示、阻止重复请求。01 提供步兵与骑兵各自的中门开关组合。A 阶段的 02～06 沿用原始编组及独立种子。目录不保存战局进度，不改变各地图独立 PIE 入口。
- **A 双宿主定向验收。** UE 5.9 Win64 Development。WarSim 独立副本 65/65，TP_Blank 62/62，各含 20 项 D3D12 离屏交互。工作区编译通过，259 个插件源码文件和 2 个目录资产与两份副本逐项哈希一致。自动化调用 UI 共用命令，实际切图七次并逐次返回，覆盖所有六关。两边同种子 901 步兵跨墙位置一致，中门开启时首员 Y 为 −154.5 厘米，关闭时 Y 为 −1494.4 厘米，改走北门。随后进入 06 使用种子 106，无前关兵种覆盖。
- **A 性能边界。** 目录不增加战斗逻辑步回调。既有 1600 兵 16 将技能短测指纹仍为 `7d46c8a025294395`，技能与三组夜战短测均未超时，最高逻辑步 32.419 ms。短测不含切图耗时和渲染。01 旧地图在 D3D12 视口可见方向光优先级警告，未修改已封板地图。
- [x] **B　开局对照。** 按字段组合预设，关卡名和兵种名留在[布局](../Tools/Art/showcase_layout.py)。01 四种组合，02 主队 18/9 人，03 平射/抛射，04 步兵/骑兵且坝口保持关闭，05 正午/子夜，06 统领/工师。WarSim 65/65，逐一核对 14 组实际装配及 6 次原条件重试。种子 901 闭门重试仍在第 438 步经过 Y −1494.4 厘米。06 原自动化点击改为等待镜头投影稳定，保留原命中容差。
- [x] **C　边界与交互。** 1024×640 定向 4/4，1280×720 回归 66/66，含 21 项交互。通过 Slate 命中网格点击控件和提交键盘字符。验证缺图、空预设、兵种或关口无效、错误页返回、原条件重试、交战及结算返回。失败页隐藏原 HUD 的重试提示。01～05 主光前向优先级从 0 改为 1，辅光保持 0。00～06 均验证唯一最高优先级，独立启动仍走原场景。
- [x] **D　稳定性与双宿主全量回归。** UE 5.9 Win64 Development，D3D12 离屏 PIE。WarSim 371/371，TP_Blank 268/268，各含 21 项交互。工作区编译通过，260 个插件源码文件与 7 个变更资产逐项匹配两个副本。两边 20 次战场装配读数与 B 阶段一致。
- **加载与释放。** 每个宿主在同一游戏实例中连续切图 34 次，进场 14 次、原条件重试 6 次、返回 14 次。到新面板可用的平均耗时依次为 WarSim 67.4 / 55.6 / 58.6 ms，TP_Blank 64.8 / 52.9 / 55.0 ms。第 7 和 14 次返回后执行完整 GC，最终两边跟踪的 196 个旧对象和 34 个旧面板全部释放，目录无战局。六份草稿所在的会话估算为 2316 B，未计视口、引擎管理与资源缓存。
- **千人战。** 两个宿主的 1600 人远射、混战和狭道各 2700 步串并行逐帧一致，三组指纹与 L-06 相同。技能和夜战短测均未超时。狭道并行 P99 为 18.809 / 18.900 ms，各有一次超过 33.33 ms，峰值 67.626 / 66.665 ms，接近 L-06 的 67.667 ms。保留狭道峰值专项，目录未修改仿真热路径。
- [x] **正式封板。** 2026-12-24 制作人确认。交付 01～06 共 14 组起点、按地图保留草稿、原条件重试、失败返回和独立入口。D 阶段数据保留作历史基准。封板采用 [R0～R5 最终回归](Examples/RefactorStages.txt)，含 06 失败页输入隔离与重开保护。后续新关按地图包路径扩展，未完成的关卡暂不开放。下一关为 [09 千人会战](ExampleLevels.md#09-千人会战)。

## L-06 武将与技能

**2026-12-23 · 制作人确认 A～D 正式封板。** [逐关目标](ExampleLevels.md#06-武将与技能) · [演武场](../Plugins/WarSimFramework/Content/Examples/Maps/L_06_Skills.umap) · [操作指南](Examples.md#06-武将与技能) · [交互测试](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFSkillPlayTest.cpp)

- [x] **A　实战施放。** 种子 106，一名统领和三名卫队，近处三靶、远处单靶。战前起风后技力 100 → 85，战中瞄准 0.1 倍速，取消回到原先二倍速。左键确认震慑后技力 65，冷却 6 秒，第 9 步命中近靶三人。引燃第 12 步点燃林地。错阶段、次数耗尽、冷却重施均未多扣费，重开恢复布阵与资源。
- **实战复查。** 场景复用正式战局与实战沙盒，旧镜头受带旋转的出生点影响，已改用世界旋转并检查左右投影。修复空白宿主信息牌缺字。落点火势箭头仅用于施加火焰的技能。离屏交互等待本场 HUD 实际绘制，再定位鼠标和截图。
- **[A 阶段全量回归](Examples/SkillsAcceptance.txt)。** UE 5.9 Win64 Development，主工程独立副本 365/365，空白宿主 262/262，各含 17 项 D3D12 离屏交互。两边施法生效帧、命中数、技力和冷却相同。战前起风与引燃由自动化直接提交，震慑走实际控制器瞄准与左键输入。技能栏按钮排版另用截图核对。
- **性能界限。** 既有 1600 人三组夜战短测未超时，火烟组 P99 为 28.170 / 27.762 ms。三组 2700 步长测串并行逐帧一致，序列指纹沿用 L-05。狭道超时 25 / 1 步，最长连续 2 / 1 步，继续跟踪峰值。以上顺序为主工程 / 空白宿主。A 阶段技能实验使用小队，多武将并发数据见 D。
- [x] **B　编组与施法边界。** 主工程独立副本定向回归 87/87。临时剧本支持切将、增减、换模板、逐槽换装及敌队切换兵种与人数。近队改为 4 人，远队仍为 1 人。两将技力分别为 60 / 80，同将重复槽共享 10 秒冷却。未拾到地面保留瞄准，场内超距裁剪至射程边缘，场外直接拒绝。资格失效退出慢放、保留暂停，重开清理瞄准。
- [x] **C　时间轴与状态。** 主工程独立副本定向回归 135/135。[时间轴试验](../Plugins/WarSimFramework/Source/WSFEditor/Private/Tests/WSFSkillRoundTripTest.cpp)将震慑副本命中键从 0.3 秒改到 0.5 秒，保存并独立重载。时间尺、试演与实战首次扣血均由第 9 步移到第 15 步，动作仍在第 0 步。PIE 实际播放 `Attack`。工师施放激励后震慑命中三人，护甲 5 的单体损失 46.51 生命。第 61 步叠加，90 / 151 步分别到期。
- **环境与操作。** 筑台第 6 步抬升 60 厘米。初测发现暖天会在环境步融冰。演武场初始寒冷度设为 0.30，浅水深 65 厘米，技能可在第 6 步凝冰、再过 6 步破冰。复用现有环境规则。沙盒记录当前帧、最近六条事件，按键开关。见[数据与事件约定](Architecture.md#技能状态与观测2026-12-23)。
- [x] **D　千人战与双宿主验收。** [并发测试](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFSkillScaleTest.cpp)以种子 6106 装配远近混编 1600 兵、16 将，四轮共 64 次施放和 64 次动作通知。依次打空地、分队、集中、分队，首击实际受伤 0 / 1347 / 138 / 1270 人。每轮延时命中、落烟、独立增益到期与冷却均验证。两宿主开关事件记录逐步一致，序列指纹 `7d46c8a025294395`。
- **[B～D 验收日志](Examples/SkillsStages.txt)。** UE 5.9 Win64 Development，WarSim 独立副本 369/369，TP_Blank 266/266，各含 19 项 D3D12 离屏交互。工作区编辑器编译通过，两份副本的 255 个插件源码文件和 9 个相关资产分别与工作区哈希一致。技能专项预热 15 步、实测 120 步。按主工程 / 空白宿主顺序，关闭记录 P99 为 14.554 / 14.439 ms，开启记录为 14.622 / 14.406 ms，最高 14.906 ms，均未超出 30 Hz 预算。含正式施放与仿真，排除 HUD、渲染和校验开销。
- **继续跟踪。** 既有 1600 人远射、混战、狭道各 2700 步，串并行逐步一致，序列指纹延续 A 阶段。狭道并行两宿主各超时 1 步，峰值 66.378 / 67.667 ms。继续作为狭道性能专项，未调整地形或寻路规则。

## L-05 天气、元素与视野

**2026-12-23 · 制作人确认 A～D 正式封板。** [地图](../Plugins/WarSimFramework/Content/Examples/Maps/L_05_Environment.umap) · [操作和截图](Examples.md#05-天气与视野) · [场景数据约定](Architecture.md#光照与视野对照2026-12-22) · [视口自动化](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFEnvironmentPlayTest.cpp)

- [x] **A　视野与出手。** 种子 105，平射无散布，定位交战，双方相距 16 米。白昼浓雾压缩视距到 15 米，推进 60 步未出手，放晴后第 63 帧发射。夜战开始 60 步目标隐藏，点亮固定篝火后目标可见。施放浓烟后阵营可见、个人视线受阻，烟散前没有发射。第 150 帧发射，伤害 13.64。熄灯后再推进 90 步没有新发射。关闭 F5 并收起检查面板复演，发射帧和剩余生命一致。换装持炬兵后仅自身附近受照。
- **A 阶段验收。** UE 5.9 Win64 Development 定向回归，主工程独立副本 124/124，空白宿主 100/100，各含 13 项 D3D12 离屏 PIE。两边 13 条视野记录逐条一致。248 个插件源码文件与本关 7 个资产分别核对哈希。[测试范围及日志](Examples/EnvironmentResults.txt)。
- **性能观察。** 既有 1600 人战术短测各预热 15 步、记录 120 步。两宿主远射、混战 P99 分别不超过 29.372、22.394 ms。狭道 P99 为 33.506 / 33.804 ms，均略高于 30 Hz 的 33.33 ms 预算。短测不覆盖夜战密集光源或透视层开销，也不足以判定相对前版的性能变化。
- [x] **B　风火和燃料。** 主工程独立副本 50/50。沙盒按格铺油、点火，风向与风力独立调整。种子 105，草地、林地、油料初始时长分别为 45、90、100 个环境步。子夜在第 24 帧点燃下风侧草地，观察者第 27 帧出手。满风反向后第 60 帧火势重心从右偏 3.97 格变为左偏 4.38 格。静风双侧起火时第 186 帧观察者死亡，战斗正常结算。
- [x] **C　降雨与水火交界。** 主工程独立副本 97/97。相同种子静风第 60 帧，晴天 73 格、暴雨 16 格燃烧。湿度 85% 时雨中草地 15 个环境步耗尽，重复点火不续燃。30 cm 浅水上的蒸汽保留 20 步，消散后无焦土。补充水面烟色及透明度、几何回归。普通野战未增加调水操作。
- [x] **D　千人夜战专项。** [负载用例](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFNightScaleTest.cpp)在 D3D12 离屏视口用两份 1600 人仿真对照，每轮 15 步预热、120 步实测。仅一份提交 F5 画线。两份战斗的光照、地表、单位、军团和弹丸状态指纹逐步一致。使用无行裁剪的独立算法另验 28,470 个格子样本。见[使用指南](Examples.md#夜战负载复验)及[阶段日志](Examples/EnvironmentAcceptance.txt)。

| 场景 | 燃烧 / 烟幕峰值格数 | 单次光场重建均值，优化前 → 后 | 完整仿真步均值，优化前 → 后 | 优化后 F5 提交均值 | 逐步结果指纹 |
| --- | ---: | ---: | ---: | ---: | --- |
| 全员持炬 | 0 / 0 | 1.308 → 0.303 ms | 10.516 → 9.138 ms | 0.229 ms | `5dc4779ac825bb6f` |
| 持炬、火区 | 5273 / 0 | 1.590 → 0.456 ms | 11.169 → 9.702 ms | 0.227 ms | `aba9f357e2761fff` |
| 持炬、火区、烟幕 | 5273 / 264 | 1.606 → 0.455 ms | 11.240 → 9.764 ms | 0.241 ms | `582320cbad5083a5` |

- **读数说明。** 表内数据来自主工程优化前 28 项、优化后 32 项的两轮定向验证。每轮使用相同的种子、兵力、火源和风场。三组指纹优化前后一致。仿真已包含所需光照更新，独立重建用于拆分成本。F5 计时仅覆盖 CPU 画线提交，存在帧间波动。测试不测量千人模型渲染帧率。
- [x] **D　双宿主全量回归。** 2026-12-22，UE 5.9 Win64 Development，主工程独立副本 **364/364**，空白宿主 **261/261**，各含 16 项离屏交互验证。两边 249 个插件源码文件及 7 个本关资产均与工作区一致。按顺序比对两边 30 条非计时记录，全部相同。三组 2700 步战斗、三组涨水负载的指纹沿用 L-04，夜战三组指纹与优化前相同。首轮主工程副本遗漏四个动画源文件，补齐并校验后从头全量通过。工作区编译通过。
- **预算与遗留。** 全量复测三组夜战各 120 步，两边均无超过 33.33 ms 的逻辑步，火烟组 P99 为 25.615 / 26.295 ms。既有狭道并行长测 2700 步，P99 为 32.791 / 32.601 ms，峰值 126.649 / 124.844 ms，超时 27 / 23 步，最长连续 2 步。狭道峰值继续留在性能专项，不能据短测推断完整游戏帧率。以上顺序为主工程 / 空白宿主。
- [x] **封板范围。** 昼夜与能见度、风火、降雨与水火交界的通用场景、沙盒工具、自动化和千人夜战验证。普通野战不开放自由调水。

## L-04 水文与地形形变

**2026-12-22 · 制作人确认 A～D 正式封板。** [分阶段复验数据](Examples/HydrologyResults.txt)、[地图](../Plugins/WarSimFramework/Content/Examples/Maps/L_04_Hydrology.umap)与[操作说明](Examples.md#04-水文与地形形变)。军团布阵阶段可正常行军，按 Enter 开战后水流才推进。按 1 释放上游蓄水，U 抬升河床，底栏可筑堤、降温、重击及回暖，R 重置。剧本新增反射数据，换机后请先编译 Win64 Development 编辑器。现有关卡与兵种资产无需迁移。

- [x] **A　有限水量与渡口。** [布局](../Tools/Art/hydrology_layout.py)初始蓄水区 520 cm，浅滩 30 cm，西岸 3 名步兵。东南角围栏隔开对面部队，避免自动接战干扰水位观察。按场景门解除坝格，仿真中不额外注水。水区装配与预检规则见[架构记录](Architecture.md)。
- [x] **A　回归。** [独立场景](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFScenarioTest.cpp)验证重叠、越界、无效引用、深水出生、重开隔离与原军令恢复。[PIE 验证](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFWaterCrossingPlayTest.cpp)在布阵阶段 281 步过河，重开并正式交战 180 步后决口，第 198 步渡口达到 120 cm 深水线，随后拒绝落点，重开恢复。10、20、30 秒采样为 158.88、214.05、235.49 cm。两宿主结果相同。UE 5.9 Win64 Development 主工程独立副本全量 351/351，空白工程专项 72/72（Interactive、M2.Scenario、M3），各含 9 项离屏 PIE。两边核对了 247 个源码文件及本关 7 个资产。既有 1600 人场景三组串并行各 2700 步，指纹与 L-03 基线一致，并行狭道 1 步超时，峰值 67.90 ms。该负载未包含动态涨水。
- [x] **B　渡河途中涨水。** Win64 Development 构建与 84 项验证通过。实际地图 3 个兵种各测 4 种时机，每组 1050 步，每 6 步核对 F3 与真实圆盘净空。入水时和全队渡河后开坝的 6 组均全员到达东岸。先放水、再等 300 步发令，步兵、卫队、骑兵到达东岸的峰值分别是 3、1、0。单独命令停在河心再开坝，三组分别有 111、135、53 步出现受困，末段都已回到合法区域。封岸对照继续禁止穿坝。
- [x] **B　1600 人负载。** [混合半径压测](../Plugins/WarSimFramework/Source/WSFBattle/Private/Tests/WSFCombatScaleTest.cpp)在 64×144 格战场上由 16 支百人军团对向行军，半径为 30 和 45 cm。第 36 步注入水带，保留缺口，峰值 628 人脚下禁行。180 步并行均值从 48.49 降至 13.37 ms，P99 从 326.79 降至 44.26 ms，峰值从 330.50 降至 51.00 ms。超过 33.33 ms 的步数从 38 降至 4，最长连续从 15 降至 2。路径重算从 42052 降至 40704。主要收益来自流场边检查、并发与分批处理。单次最慢帧仍超预算。串并行逐步结果一致，改动前后的脱困轨迹允许不同。
- [x] **C　河床与导流。** 构建与 86 项验证通过。种子 104，开战 180 步后形变、放水，再推进 600 步。原样、抬升、筑堤的渡口水深分别为 214.05、64.45、0.01 cm。各格水深总和保持在 48460 ± 0.003 cm，三组深水格数分别为 210、210、179。西侧横堤使下游东侧比西侧多 847.25 cm 水柱之和。核对了动态网格碰撞、屏幕拾取、缓坡通过、直堤拦截与 F3。1600 人叠加 24 格筑堤，整笔提交 0.29 ms，后续逻辑步均值 13.67 ms，峰值 50.60 ms，串并行逐步一致。
- [x] **D　冰面。** 深度边界对照覆盖 5、40、120、140 cm。开场放水，第 192 步降温，6 步后渡口 124.03 cm 可踏冰，上游 345.34 cm 未冻。拖出下游朝向后按成员实际位置取样，重击格 `(20,14)`，冰下水深 123.89 cm，冰格从 113 变为 112，在场从 3 人变为 2 人。重复重击不再生效，回暖后冰格清零。千人场叠加涨水、形变、降温、重击与回暖，冻结峰值 1406 格，最终全部融化。
- [x] **D　综合回归。** 2026-12-22，UE 5.9 Win64 Development。主工程独立副本 **358/358**，空白工程 **255/255**，均含 12 项 D3D12 离屏 PIE。对照了 247 个插件源码文件及本关 7 个资产。两宿主均用 `WarSim.M1+WarSim.M2+WarSim.M3+WarSim.Interactive`，含 [4 个渡口用例](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFWaterCrossingPlayTest.cpp)、冰面上下界、单向脱困、弹体破冰归属、场景预检、纯净性与确定性审计。两份日志中 36 项非计时记录逐项一致，包含三个水文负载和三个常规长测的结果指纹。下表为最终全量的并行结果。详见[日志摘录与指纹](Examples/HydrologyResults.txt)。

| 1600 人负载 | 主工程均值 / P99 / 峰值，ms | 空白工程均值 / P99 / 峰值，ms | 超 33.33 ms 步数，主 / 空 | 串并行及跨宿主结果指纹 |
| --- | --- | --- | --- | --- |
| 涨水 180 步 | 9.53 / 23.29 / 29.89 | 13.84 / 43.74 / 47.53 | 0 / 4 | `f8f3233ce3ec9a0c` |
| 涨水、筑堤 180 步 | 13.95 / 46.43 / 49.01 | 14.36 / 47.51 / 51.09 | 5 / 5 | `bca560d5d9e409d1` |
| 涨水、筑堤、冰面 180 步 | 14.28 / 41.18 / 49.99 | 14.40 / 37.66 / 54.35 | 5 / 5 | `ac414f164a3e3251` |
| 远射 2700 步 | 12.03 / 30.83 / 32.60 | 11.70 / 30.10 / 32.43 | 0 / 0 | `71535968d55e8ce8` |
| 混战 2700 步 | 9.66 / 24.15 / 25.66 | 9.41 / 23.40 / 25.94 | 0 / 0 | `a8136905de9924f0` |
| 狭道 2700 步 | 11.68 / 33.78 / 125.39 | 11.33 / 31.82 / 123.87 | 30 / 18 | `7516cadc88abe492` |

- **解读。** 计时只包含固定步仿真，未计渲染、注水、手动形变、重击和日志校验。批量输入另测。短测高压洪峰与默认三人地图分开。三组长测的结果指纹延续 L-03，计时随机器负载变化，狭道和动态水文都有超预算步。后续按流场更新、路径重建、脱困和推挤分别计时。正常血量五个种子的较短战局仍留战斗节奏专项。
- **构建注意。** 这一版增加了 [C++ 仿真接口和内部缓存](Architecture.md)。换机请一起重编所有插件模块及宿主。增量构建只链接部分模块曾导致旧战役 DLL 残留，主工程首轮全量在城建用例中断。将全部模块纳入构建、重链接战役 DLL 后从头回归通过。
- [x] **封板范围。** 保留 A～D 全部沙盒操作、场景资产与自动化回归，供后续水文工程复验。普通野战保留河流、涉水、冰面和环境作用，不向玩家提供自由筑堤、改河床和调水操作。
- [ ] **城市建设与攻城专项。** 在城建中规划蓄水、防洪和排水设施，在围城准备中设计施工、反制与决堤时机。后续研究战术场地继承水文快照及按事件启动演算。以上玩法另行立项。
- [ ] **性能与行军体验专项。** 跟踪洪峰截断后队伍分居两岸的行为，拆分水文重规划与狭道峰值的耗时，继续以 30 Hz 预算验收。

## 2026-12-21 军团战术 P0～P5

- P0 修复定位受令、增员换兵与坡边重开。默认自由交战。布阵期 M 切换，R 保留模式，Shift+R 还原自由交战。
- P1～P3 分方向合并观察，共同选敌，按有效武器距离带接近、驻定和交令。F4 上方读军团，右侧读单兵。军令优先于自主移动，阶段攻击许可、贴身自卫和物理约束独立保留。
- P4～P5 同组掩护、追击上限、脱离、重整及恢复推进。完整时长曾发现旧战线消失后转向溃逃目标、其余部队停手的问题，已补充五个种子和末段检查。
- [专项验收](SquadEngagement.md)与[各阶段复演摘录](Examples/SquadReplay.txt)包含原两局、靶场五段、19 项能力矩阵及 1600 人三种负载。主工程专项 58/58，空白工程专项 56/56。六组维距对照覆盖理想区间两端、显式指定值与旧资产。两局原统计保持，靶场主动移动从 0/5 到 5/5，换骑从 0/4 到 4/4。44 次战中行军受理 42 次。第 4 段换骑后有两次落点净空不足，明确拒绝。
- **军团战术 P5 回归**　两个副本均用当时版本串行编译并通过全量。主工程 347/347，空白工程 244/244，各含 8 项离屏交互。三组 1600 人长测各跑 2700 步，两个宿主内的串并行逐步一致，跨宿主序列指纹相同。复演沿用日志中的五条世界朝向，避免不同窗口像素量化改变军令。
- **待跟踪**　1600 人开阔地混战五个种子都能自行结算，正式交战平均 64.35 秒，其中两局只有 39.80 秒和 40.57 秒。保留镜像部署及阵容节奏专项。狭道并行 2700 步在两个宿主上各有 1 步超过 33.33 毫秒，峰值分别 68.65、67.60 毫秒。该步同时重算路径和流场，建议分别计时。未调整全局伤害、生命、士气或战斗时限。
- **换机或本地复验**　战术状态和行为模式涉及反射字段，关闭旧编辑器后完整编译 WarSimEditor Win64 Development 再启动。无需重生成原剧本、地图或兵种资产。优先复验 L-03 自由交战和 L-02 敌方撤退后改令、两翼诱敌及混编支援。

## L-03 战斗与弹道

**当前状态**　[靶场地图](../Plugins/WarSimFramework/Content/Examples/Maps/L_03_Combat.umap)使用插件内剧本、战场、编组和可开关障碍，复用行军沙盒。验证数据见[分阶段验收](CombatRangeAcceptance.md)，操作见[使用指南](Examples.md#03-战斗与弹道)。涉及反射字段与弹道计算，换机后先编译 WarSimEditor Win64 Development，再开图。旧资产沿用原有选项，不需要重新生成地图。

| 阶段 | 已完成内容 | 验证 |
| --- | --- | --- |
| A 基础弹道 | 种子 103 的 14 米靶道，切换平射与抛射，暂停、单步、重置、首碰复核 | 10/10，覆盖高速弹、小目标、薄墙和高台 |
| B 通道与 F4 | 分离直达、视线、弹道判定，处理失锁、烟幕、墙高与受压退路 | 22 组场景、四项视线反例和两局原军令。保留原停滞门槛 |
| C 动态交战与近战 | 战中升降屏障、射程往返、散布、贴墙、近战四个来向、长距离抛射修正 | B、C 合并复验 37/37，含九项通用能力组合、三个 1600 人短测和两项靶场 PIE |
| D 综合 | 百人同帧齐射、1600 人双轨对射、长期混合负载、宿主与空白工程 | 宿主 335/335，空白 232/232，各含 7 项离屏 PIE。两边 84 条关键结果一致，见[验收记录](CombatRangeAcceptance.md#工程复验) |

**制作人复验建议**　打开靶场按 Enter、空格看 9 人自由交战。用 Shift+R 恢复初始剧本，再按 Shift+M 重开单人定位，按 1 升矮墙、Enter 开战，N 单步到第 17 帧，按 Z 重开切抛射，再按 Enter 并复核第 33 帧越墙命中。每次用 Shift+R 清场，按 Shift+M 重开单人定位，再重新开战，两次试验分别在第 6 帧离弦后按 4 和 5。最后用 Shift+R 返回默认自由交战，重新布阵，Y 换边让目标往返。定位模式下主动移动受限，仍保留击退与推挤。手动调整过的站位和朝向在重开后需要重新布置。

**12 月 20 日的原始对照**　1600 人狭道并行长测，宿主和空白分别有 25、29 步超出 33.33 毫秒，峰值 122.36、177.98 毫秒。保留路径重算分摊专项。正常耐久混战补测五个种子，修正抛射半步重力误差后平均 57.23 秒，四局短于 60 秒。详见[同一版本切换初速公式的对照](CombatRangeAcceptance.md#正常耐久与节奏)。下一步先镜像部署并对比不同弹道编成，再评审节奏。本轮未调整全局伤害、生命或士气参数。

### L-03 封板验收

**2026-12-21 制作人确认正式封板，代码与资产基线 `a6c9c1d`。** [分阶段复验](CombatClosure.md)和[实测日志](Examples/CombatClosure.txt)记录了本轮变更、每阶段相同输入的表现、双宿主性能和未解决的问题。以下沿用封板前任务编号，上一轮军团战术 P0～P5 见[原验收](SquadEngagement.md)。

#### P0　默认自由交战与脱离受压

- [x] **停火原因。** 第 6～10 段覆盖单人两令、只保留第一令、无令单人、无令小队与 9 人烟幕。旧默认单人第 142 帧后到第 6966 帧阵亡一直停火。6965 个有效步骤中 6243 步受压，没有失视。最长静止候选只有 2 步，未找到稳定丢失的合法射击窗口。
- [x] **默认试战。** 地图与生成脚本现为主队 9 人，直接自由交战 77.27 秒结算，9/9 参与，最长出手间隔 2.30 秒。布阵 Shift+M 重开单人定位，M 切换现编制模式，R 沿用当前配置，Shift+R 恢复初始 9 人。单人自由交战仍可能被持续压制。没有修改通用仿真规则或特定兵种参数。
- [x] **脱压和泛化。** 封路、开路、途中改令与三种武器权限对照，允许移动射击时第 17 步恢复，强制驻定或撤销授权时第 67 步恢复。保留混编掩护及骑兵分别对卫队、步兵的对照。每阶段复跑 L-02 两局、L-03 原五段与追加五段、能力矩阵和三组 1600 人负载。

#### P1　操作反馈与最终复验

- [x] **实操与逐令断言。** [旧五段](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFCombatOrdersPlayTest.cpp)逐令复核 71 次行军、参与人数与失血。第 4 段布阵 0、559 帧及战中 591、621 帧保持原令并明确拒绝。另测右键 11/12 像素、面板内沿、重开与换边取消拖动。
- [x] **F4。** 军团按采样帧区分目击主敌、有目标、射程覆盖和射击初筛。单兵显示本步检查与最近一次攻击。接战圈外、只接近、准备中和烟幕消退均有实测。
- [x] **工程复验。** 主工程 349/349，空白工程 246/246，各含 8 项离屏 PIE。跨宿主 90 条关键记录相同，三组 1600 人长测的串并行逐步结果与跨宿主序列指纹一致。并行狭道各有 1/2700 步超时，峰值 68.02、68.29 毫秒。主工程并行远射另有 1 步超时。短测波动与强制串行数据见[性能对照](CombatClosure.md#六阶段复演和性能)。
- [x] **制作人确认封板。** 保留单人受压的已知表现。后续修改沿用双宿主复验和历史输入对照。

#### P2　封板后专项

- [ ] **会战节奏。** 镜像部署并增加种子，拆分首接敌、有效交战和追击，先解释 2717、2719 两个短局，再评估阵容和数值。靶场无限交战与正常会战分开验收。
- [ ] **狭道性能。** 分开记录路径重算、流场更新、缓冲扩容与拥挤处理的耗时，检查同帧集中开销，保留 2700 步串并行确定性。若正常靶场也出现持续卡顿或无法操作，提前处理。
- [x] **后续关卡。** 进入 [L-04 水文与地形形变](ExampleLevels.md#04-水文与地形形变)。

## L-02 封板验收

**2026-12-20，制作人确认 L-02 正式封板。** 相对改造前基线 `bc38eb8`，P0–P2 九项工程验收完成。最终宿主 316/316，空白工程 213/213，均含 5 项离屏 PIE。第二局近战从 55 到 78 次，停滞从 190 到 30 人帧。1600 人正常耐久样本 74 秒结束。三组整场串并行逐步一致。见[验收报告](CombatBehaviorAcceptance.md)与[军令分段表](Examples/CombatOrderSegments.csv)。

**封板后跟踪**　以下两项保留为后续专项，不阻塞 L-03。

- [ ] **阵型回稳。** 种子 102，步兵正面受冲击的提前与临敌结阵两组在 360 步内未回稳。结合士气和攻防平衡复查持续接敌与脱战后的归队表现。
- [ ] **狭道耗时。** 种子 2718，1600 人并行狭道每 2700 步，宿主 14 步、空白工程 24 步超过 33.33 毫秒，峰值分别为 124.475 和 128.520 毫秒。优先拆分路径重算和流场更新的单步成本，保留串并行逐步对照。

### P0 · 两局定位与单项对照

第二局从第二阶段到第三阶段，近战出手从 100 次降至 55 次，纪律受限从 6460 降至 5557 人帧。同期第一局近战从 96 次升至 101 次。保留当时参数，分别检查成功脱离、接敌机会减少和有机会却未执行。[分段脚本](../Tools/Tests/AnalyzeEngagement.py)按两局军令自动切段，[能力测试](../Plugins/WarSimFramework/Source/WSFBattle/Private/Tests/WSFCombatCapabilityMatrixTest.cpp)固定最小反例。

- [x] **按军令拆解两局。** 在[复演测试](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFMarchTacticsTest.cpp)中保留旧指标，按军团、成员和相邻两条军令之间的时段统计。分别记录可见且有路接近、已在可攻击位置、全部出手条件满足、实际出手的时长或次数。单列无机会、奉命待命、转向、准备、冷却、硬直与归队。核对第二局第 2801、2882 帧改令前后及最后一次近战之后，列出全局损失机会最多的成员和时段。
- [x] **识别个人无效坚持。** 目前一人移动就能清零全队静止，190 个停滞人帧只计连续停滞第 15 帧起的部分。补记个人连续无进展时长、换靶折返、软减速和完全被拦停。用一人移动而其他人空转、全员奉命驻守、道路完全封死和开门恢复四组对照，确认能区分漏判和合理等待。
- [x] **逐项验证原因。** 先统计[阵心再推进](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFTacticalOrders.cpp)、[分援与掩护](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFSquadDecision.cpp)在两局的实际触发次数。对触发过的机制用同一输入做单项对照，找出首次分歧帧，再核对目标、退路、接触位和军令边界。只在测试中做对照，不给正式行为增加关卡开关。

**进入修复的条件**　能指出哪名成员在哪段时间有合法替代动作、为何没做，并用稳定复演复现。若差异来自对手成功脱离或合法等待，保留该行为并补反例。近战恢复到原先的 105 次不作为验收目标。

### P1 · 验证通用规则与千人负载

- [x] **按 P0 证据修复接敌或恢复逻辑。** 对照推进与驻守、单人追击与整队跟进、开阔地与狭口。检查有可达接触位时能否继续接战，额度耗尽后能否守位或重整，改令后旧任务能否释放。对已复现问题要求修复前失败、修复后通过，且不引入越界追击或反复折返。
- [x] **补跨兵种反例，可与 P0 并行设计。** 固定远靶，另加入近身敌人，逐项改变隔墙、近战授权、武器内圈与射击空间要求，验证受压时不能靠换远靶绕过禁射，解除后能恢复。再测双武器反复跨射程边界、驻定准备与移动射击、大小体型争过窄门。保留一组未参与调参的阵形和出生朝向，单换兵种名称时决策应一致。
- [x] **把[1600 人短测](../Plugins/WarSimFramework/Source/WSFBattle/Private/Tests/WSFCombatScaleTest.cpp)扩到整场。** 保留原 120 步对照，另以混战、长射程、狭道各跑 90 秒固定步负载，穿插改令、增减员和开关通道。记录 P95、P99、超过 33.33 ms 的步数与最长连续超时、邻域扫描量、路径重算和临时分配。对照同机同构建的串行与并行流场，逐步核对状态校验值。耗时只用于分析，不能驱动仿真。另用正常耐久阵容检查 60～120 秒战斗节奏与超时原因。

### P2 · 完成 L-02 验收，再进入 L-03

- [x] **B 阵型对抗实玩。** 固定来袭条件，对照卫队与步兵、正面与侧后、提前结阵与临时结阵，记录首次硬直、离槽峰值和恢复时间。用暂停和单步核对受压、掩护、归队和实际动作，保留异常片段的种子、军令帧与成员编号。
- [x] **C 指挥变化。** 同一局面分别测试主将离场、换帅、友军接应和临敌改令。检查支援名额、旧目标和槽位释放，未被改令的军团继续执行原职责，重开后无残留。现有编组共享掩护目标，跨军团直接调兵另行评审。
- [x] **封板前复核。** UE 5.9 宿主与空白工程串行编译、全量回归及 PIE 验证，复核确定性、插件边界与 L-01 旧资产。汇总手感、已知限制与性能报告供制作人确认。之后进入 [L-03 战斗与弹道](ExampleLevels.md#03-战斗与弹道)，先做平射、抛射与遮挡对照。L-00 入口仍后置。

**每次行为改动都复验**　两局原始军令、对应的能力组合和三组千人场景一起跑，保留改前与改后的同口径结果。定向筛选用 `WarSim.M2.Battle.Tactics+WarSim.M3.Formation`，全量用 `WarSim.M1+WarSim.M2+WarSim.M3+WarSim.Interactive`。按能力、武器和军令实现规则，不按兵种名或样本帧号分支。

---

## 周末跨端交接（2026-12-18）

**历史记录。** 当时代码和资产基线为 `74ae6b2`，前序提交为 `3098a07`（两层决策）和 `36dfdcf`（L-01 封板）。以下保留当时的启动方法和对照数据，当前基线见 [L-02 封板验收](#l-02-封板验收)，下一关见 [L-03 战斗与弹道](#l-03-战斗与弹道)。

### 家中启动

1. 关闭旧编辑器，先看 `git status -sb`。保留家中未提交的修改。工作区可切换时执行下列 PowerShell 命令，已有本地分叉时先核对差异，避免强制覆盖。

   ```powershell
   git fetch origin
   git switch codex/review-fixes-20261215
   git pull --ff-only origin codex/review-fixes-20261215
   git log -4 --oneline
   ```

2. 确认历史包含 `74ae6b2`。用家中 UE 5.9 编译 `WarSimEditor Win64 Development`。本次包含反射结构和二进制资产变更，应先编译再开编辑器。公司端的引擎关联 GUID 和 VS 工具链版本未同步。无需重做资产、安装 Blender MCP 或拷贝公司端的 Saved、DLL 和中间文件。
3. 显示插件内容，打开 [L_02_Formation](../Plugins/WarSimFramework/Content/Examples/Maps/L_02_Formation.umap)，点击 PIE，按 Enter 开战。默认我方卫队 18、弓手 15、骑兵 12，对手为 5 个木傀儡。若初始阵容不同，按 Shift+R。L-02 读取 `DT_TacticalTroops`，木傀儡有独立行为资产，L-01 仍读取 `DT_Troops`。

### 建议先玩这三组对照

1. **弓兵退避与归队**。选弓手，右键拖出向右朝向，部署到木傀儡左侧约 16 米。开战后按 Y 指挥木傀儡走入阵中，再切回弓手。观察先受压者退避、其余人掩护，至少 5 人受压时阵心后移，同一道军令最多退 6 米。再右键撤走弓手，检查木傀儡能否停止追赶，失去目标后是否仍往返。
2. **骑兵、支援与迎击**。按 Y 换对手为骑兵后切回，卫队朝右列阵，Enter 开战、P 让对手前出。比较正面和侧后冲击，再换普通步兵对照。看冲锋后能否脱离重整，后排是否只派有能力的成员支援。
3. **改变编制与地形**。加减成员、换阵、临敌改令和穿门，观察大编制两翼是否掉队。Q 切换调试面板，H 跟拍，空格暂停，N 单步。记录种子、逻辑帧、主选队伍和成员编号，保留对应的 `Saved/Logs/WarSim.log`。原始日志和临时 CSV 仅在公司机，固定输入已经写入仓库里的测试。

### 验收与待办

- UE 5.9 公司端 D3D12 离屏含 PIE，空白工程 185/185、宿主 288/288，确定性审计通过。首次空白工程 L-01 的 `WarSim.Interactive.Tactics` 跟拍输入未及时触发，未改代码原样复跑及宿主均通过。若家中再现，优先对照 H 键输入和 HUD 刷新时序。家中实机尚未验证。
- 快速复验可在编辑器控制台运行 `Automation RunTests WarSim.M2.Battle.Tactics+WarSim.M3.Formation`。重点检查 `ArcherEscape`（退避 1 次、直接折返 0 次）和 `Discipline`（最大成员间距弓手 16.26 米、木傀儡 12.38 米，弓手射击 241 次）。这些是固定部署的观测值。全量筛选为 `WarSim.M1+WarSim.M2+WarSim.M3+WarSim.Interactive`，含 PIE 时使用图形设备。
- 下一步先确认实战手感和调试可读性，尤其关注离阵边缘反复追赶、持续受压后归队、狭窄地形及换帅。当前七套策略参数仍可调。继续遵守插件内搭建、不新增关卡专属 C++、Core 中文注释风格、改动补测试和串行编译回归的约定。
- [关卡操作](Examples.md#02-多军团协同与阵型对抗) · [战斗纪律参数与复演](TacticalDecisions.md#战斗纪律) · [架构边界](Architecture.md) · [后续关卡规划](ExampleLevels.md)

---

## 1. 已完成里程碑回顾

- **[x] 工程基线初始化**（`8bf2bb5`）
  - 建立干净的 UE 5.9 C++ 宿主工程 `WarSim` 与 `.gitignore` 规范。
- **[x] M1：底座核心、三层空间算法与数据契约**（`586b173`）
  - 完成固定步长时钟、Tag 账本与属性修饰器、2.5D 高度场（含 SC2 `CliffLevel` 与 `Ramp`）与流场寻路、零分配 2D 空间哈希、2D 城建网格、点线战略大地图 A*，以及 4 项 `WarSim.M1.*` 自动化测试。
- **[x] M2：首个可玩 2.5D 千人战术沙盒**（`fc0e564`）
  - 落地 1600 人同屏对战（左蓝 vs 右红横轴对冲）、3D 平射/抛射双轨弹道、SC2 双向分离推挤与长枪驻定截停骑兵、顺风火攻蔓延、决堤洪水冲刷灭火、子夜“火光即视野”夜战照明、`UDynamicMesh` 动态地形与水体、宽幅横轴镜头 + `0.1x` 战术子弹时间瞄准、以及局内实时调参 HUD。
- **[x] 实机体验反馈修复：士气与主将压阵调优**（`93486bd`）
  - 修复技能多兵命中士气伤害重复叠加、开场 AI 零预热秒放双技能、单兵伤亡/火焰士气扣减未按编制人数 `InitialCount` 归一化、主将脱离涉水步兵孤军冲阵暴毙导致全军崩溃、以及近距投射物 `PrevPos3D` 反向误判背击等 5 个问题。
- **[x] v0.2 十模块无损架构重构 + F1~F5 可视化透视调试器**（`0ca1371`）
  - 插件正式升级为 10 模块结构（`WSFCore` / `WSFSpatial` / `WSFEnvironment` / `WSFUnit` / `WSFBattle` / `WSFCampaign` / `WSFBattleView` / `WSFCampaignView` / `WSFSandbox` / `WSFEditor`）。
  - `WSFEnvironment` 内部拆解为 `Terrain / Hydrology / Weather / Elements` 四大可独立开关子求解器。
  - `WSFBattle` 原单文件巨石拆解为 `Formation / Kinematics / Combat / Skills / AI / Simulation` 六大子系统。
  - `WSFSandbox` 新增 `F1 ~ F5` 五层实时战场可视化透视层（支持键盘 `F1~F5` 及右上角 Sandbox 抽屉按钮开关）。
- **[x] 逐模块深度打磨 —— `WSFCore` 定型与全模块中文注释汉化**
  - 确立“严格 IEEE-754 浮点（`WSFFloatDeterminism.h`）+ 纯整数逻辑帧时钟 + `FWSFDeterministicRng`（PCG32 + SplitMix64）+ `FWSFChecksum`（64-bit FNV-1a 状态指纹）”单机确定性底座。
  - 强类型句柄升级为 64 位带世代号（`Value + Generation`）结构，新增零碎片确定性保序对象池 `TWSFGenerationalArena<TElement, THandle>` 防 ABA 悬垂引用。
  - 新增替代 GAS 的引用计数状态标签账本 `FWSFTagCountLedger`；将资源账本与基础属性表底层升级为按标签字典序（`LexicalLess`）有序存储的确定性数组；属性修饰器补齐纯整数 `ExpireAtTick` 自动到期与带优先级的 `EWSFModifierOp::Override` 硬控强制覆写。
  - 将 `FWSFBattleEnvironmentState` 与单格元素结构 `FWSFCellElementState`（`WSFEnvironmentTypes.h`）彻底迁出 `WSFCore` / `WSFSpatial` 并归位至 `WSFEnvironment`（以平行连续数组 `ElementCells` + `CellHazardCosts` SoA 图层解耦）。
  - 将全局 `WSFLog` 拆回全部 10 个模块各自的 `Public/WSF<Module>Module.h` 中；将平铺的原生 `GameplayTag` 重构为 C++17 多层嵌套命名空间 `WSFTags::<子域>::*`，补齐 `UE_DEFINE_GAMEPLAY_TAG_COMMENT` 中文编辑器悬浮说明，并按领域就近下放至 `WSFEnvironmentTags.h` / `WSFUnitTags.h` / `WSFBattleTags.h`。
  - 将 `WSFHandleTypes.h` 彻底提纯为强类型 64 位世代句柄生成宏（`WSF_IMPLEMENT_ID_HANDLE_BODY` / `WSF_IMPLEMENT_RAW_ID_HANDLE_BODY`），将全部 6 个业务实体句柄按归属下放至领域模块（`WSFUnit`: `FWSFFactionId` / `FWSFHeroId` / `FWSFSquadId`；`WSFSpatial`: `FWSFObstacleId` / `FWSFGraphNodeId`；`WSFCampaign`: `FWSFArmyId` / `FWSFSettlementId`）。
  - 将 `WSFFixedTickClock.h` 彻底通用化：移除硬编码玩法枚举 `EWSFTimeOfDay` 与 `EWSFBattleSpeedPreset`；战术时钟与战略大地图历法时钟统一采用正交 `bPaused + float TimeScale` 无级变速与防卡顿死亡螺旋保护；战略历法支持任意 `PhasesPerDay`（1/4/12/24）并导出 `[0.0, 1.0)` 连续天时至 `WSFEnvironment` 的 `FixedTimeOfDayNormalized`；加固 `TWSFGenerationalArena` 原位生命周期、`ReleaseIf` 与 `FArchive` 存读档序列化，并补完 `EWSFModifierOp` 六阶段七运算（`FinalFlatAdd / ClampMin / ClampMax`）。
- **[x] 逐模块深度打磨 —— `WSFSpatial` 六大升级与全模块中文注释汉化**
  - **跨架构 100% 确定性**：全面包裹 `WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT`、以精确 `1.0f / FMath::Sqrt` 替换 `FMath::InvSqrt`（并将 `FMath::InvSqrt` 纳入静态门禁审计）、补齐流场二叉最小堆同分 `CellIndex` 平局决胜、将 `FWSFCityGrid2D::PlacedBuildings` 由无序 `TMap` 升级为有序 `TArray`，并为全部 5 大空间结构补齐 `AppendChecksum`。
  - **精确 2D 网格 DDA 射线检测（`RaycastHeightField25D`）**：升级为 Amanatides & Woo 逐格体素步进算法，任意超远射程下 100% 零漏检 1 格宽薄城墙、浓烟遮蔽与对角双墙接缝，同时统一收敛底层圆形高程形变与矩形动态阻挡原语（消除 `FWSFTerrainDeformSolver` 重复代码）。
  - **`KxK` 多格通行净空（True Clearance）与多地形流场代价**：`FWSFFlowField25D` 支持 `ComputeTrueClearanceMap` 及 `RequiredClearanceCells = 1 / 2 / 3+` 大体积兵种自动绕开窄巷与桥门中轴向心导引，并扩展上下坡、涉水、半身掩体、自定义阻挡掩码与地形调色板行动代价。
  - **异构大体积双层空间哈希（`FWSFSpatialHash2D`）**：新增 `RebuildWithRadii` / `QueryOverlappingDiscs` / `ForEachOverlappingDisc` 不相交双层分桶（常规步骑兵走窄网格链表、巨型攻城器械走紧凑数组），零去重位图、100% `ParallelFor` 多线程只读安全且零漏检。
  - **多地形加权/水陆禁行/顺逆流拓扑图 A*（`FWSFCampaignGraph`）**：支持 `FWSFGraphPathParams` 按道路地形标签定制通行代价或禁行（`<= 0`），支持有向边动态代价回调（如顺逆流/大雪封山）与自动可采纳启发缩放。
  - **亚格三维形状与连续屏障几何约束层（`FWSFObstacleField25D`）**：吸收 `RTSMovement` 连续几何约束思想并扩展三维高度区间 `[BottomZ, TopZ]`，支持亚格圆柱（`Circle`）与任意偏航角有向箱体（`OrientedBox`）障碍（`FWSFObstacleId` 下沉归位至 `WSFSpatial`），提取地图边界/星际 2 悬崖断层/阻挡格边为扁平 CSR 屏障桶，提供 100% 多线程只读安全的 `IsFree`（相切合法）、`IsCorridorClear`、`ClipMotion`（轴向/弧面斜墙切向滑移 + 16 步精确二分硬裁剪）、`CanInteractLocally`（二维前缀和 $O(1)$ 隔墙/隔断崖推挤隔离）以及统一 3D 弹道射线求交 `RaycastBattleFieldAndShapes3D`，并与 `FWSFFlowField25D` 实现跨格缝薄障碍及兵种身高包络联动（矮拒马挡骑兵不挡箭、悬空门楣放过步兵与平射箭但拦截高大井阑与高抛投石）。
  - **微观连续半径战术 A* 与动态障碍逃逸搜索器（`FWSFTacticalPathfinder25D`）**：补齐单骑武将/独行攻城车/AI 探路点对点寻路（开阔最优走廊 `DirectClear` 0 节点展开、定容 LRU 体型净空缓存、全序防切角 A*、防切回泥沼火海的代价感知折线拉直 String-Pulling），以及动态关城门/落石/筑土墙时的单向退出 Dijkstra 逃逸搜索（`PlanEscapeFromShape` / `PlanEscapeToTargetField`，严格区分 `AlreadyClear` / `EscapeRouteFound` / `AllExitsOccupied` / `TrappedByTerrain`）。
  - **全模块 5 项架构残留净化与边界提纯**：彻底删除 `EWSFCellObstacleFlags`、`FWSFBattleCell::ObstacleFlags`、`SetDynamicObstacleRect` 与 `WaterDepth`（`FWSFBattleCell` 瘦身至纯 8 字节）；水深（`WaterDepthCells`）与静态光源/水坝/石堤/冰面/烟雾语义全面归位至 `WSFEnvironmentSimulator`；抽出共享 `FWSFNavTerrainCostProfile` 消除流场与战术 A* 重复参数；`WSFCityGrid2D` 切换为题材无关 `EWSFGridTerrainMask`；`WSFCampaignGraph` 净化军事命名并消除 `mutable` 懒更新缓存，实现 100% `ParallelFor` 只读线程安全。
  - **正交物理碰撞通道 + 纯连续 2.5D 高度场 + 兵种/地表可配置坡角**：将 `EWSFObstacleCollisionLayer` 提纯为 `Movement / Projectile / Vision / Custom0..4`（删除冗余 `bBlocksMovement / bBlocksProjectiles` 布尔与单 bit 别名常量，提供 `WSFToObstacleMask(...)` 助手，交还静态/动态与可破坏语义给上层业务）；彻底删除离散 `CliffLevel` 与 `bIsRamp` 阶梯平面约束，全面转向纯连续 `BaseHeight` + 连续高差高打低战斗加成 + 连续缓坡渲染与调试着色；并在 `WSFSpatialTypes`、`WSFObstacleField25D`、`WSFFlowField25D`、`WSFTacticalPathfinder25D` 全链路统一落地确定性 `SlopeDegreesToMaxClimbHeight` 与可选一维地表抓地力系数 `PaletteMaxClimbScales`（单一 `ObstacleField` 零重建支持全兵种差异化爬坡角与地表滑坡/石阶滤坡）。
  - **图元完备化与头文件单向解耦（`WSFSpatialTypes.h`）**：`EWSFObstacleShapeKind` 定型为 2.5D 黄金三图元 `{ Circle, Box, Capsule }`（`Box` 零字段膨胀支持可选圆角半径 `Radius >= 0` 即 `MakeGroundRelativeRoundedBox`，`Capsule` 支持按两端点 `MakeGroundRelativeCapsule` 零缝隙拼接折线墙/倒木）；`ClipMotion` 升级为“精确二分推进至接触点 + 接触点局部外法线切平面滑移”，彻底解决圆弧贴角向内割圆问题；新增根层共享契约 `Public/WSFSpatialTypes.h` 集中承载 `EWSFObstacleCollisionLayer / FWSFNavTerrainCostProfile / FWSFMovementBodySpec`，移除旧 `Navigation/WSFNavCostProfile.h`，实现 `BattleField/` 与 `Navigation/` 完全单向无环依赖。

---

## 2. 现有自动化测试回归基线（无头 254 / 254 通过）

2026-12-16 本地审查分支完成句柄反射、源码审计覆盖、跨场净空缓存、流场导向、正交通道、动态造障、异构推挤、兵种通行、冰封决堤、烟雾和火把视野、残局 AI 修复。战斗和环境分别使用确定性随机流，旧种子的具体战况可能变化。

每次核心重构或模块打磨后，均须保持以下测试套件 100% `Result={Success}`（并随打磨继续扩充新用例）：
1. `WarSim.M1.CoreClockAndAttributes`
2. `WarSim.M1.CoreDeterminismHandlesAndTagModifiers`（`WSFCore` 确定性随机流、跨架构纯多项式三角函数、UTF-8 状态指纹、世代对象池、引用计数标签与限时/覆写修饰器测试）
3. `WarSim.M1.PluginPurityAndDeterminismAudit`（插件 11 模块启动加载、零 `/Game/` 硬编码污染 + 六个仿真模块的禁用函数、浮点作用域及扫描覆盖校验）
4. `WarSim.M1.BattleField25DAndFlowField`
5. `WarSim.M1.ObstacleShapesAndTacticalPathfinder`（新增：三维 `[BottomZ, TopZ]` 矮拒马/悬空门楣地面与弹道过滤、悬崖相切净空、`ClipMotion` 斜墙/悬崖滑移裁剪、`CanInteractLocally` 隔崖隔离、流场骑缝门楣身高联动、连续半径 A* 窄缝/绕沼泽平滑及动态障碍三态逃逸搜索测试）
6. `WarSim.M1.SpatialHash2000Units`
7. `WarSim.M1.CityGridAndCampaignGraph`
8. `WarSim.M2.SC2PushAndBracedSpearVsCavalry`
9. `WarSim.M2.WindFireScorchAndDamFloodQuench`
10. `WarSim.M2.DualTrajectoryAndMidnightIllumination`
11. `WarSim.M2.FullDemoScenario1600Units`
12. `WarSim.M2.Environment4SubSolversToggleAndRay25D`
13. `WarSim.M1.HandleReflectionAndSaveGame`
14. `WarSim.M1.SpatialRegression.ClearanceCache`
15. `WarSim.M1.SpatialRegression.FlowSteering`
16. `WarSim.M1.SpatialRegression.InteractionPrefix`
17. `WarSim.M2.DynamicObstaclePlacement`
18. `WarSim.M2.HeterogeneousPushOrder`
19. `WarSim.M2.PerTroopTraversal`
20. `WarSim.M2.ThinWallAndLargeDeployment`
21. `WarSim.M2.AIHeroFallback`
22. `WarSim.M2.ThawAndBreach`
23. `WarSim.M2.TorchAndSmokeVisibility`
24. `WarSim.M2.SameSeedInputReplay`
25. `WarSim.M2.FullDurationSettlementAndReferences`
26. `WarSim.M1.PointTerrainCorridor`（零半径 DDA 擦角、动态禁行、硬边界与路径平滑）
27. `WarSim.M2.NavigationRadius`（同规格流场复用、宽体跨格净空与窄门分流）
28. `WarSim.M2.DeploymentSlotClearance`（战前拖动与变阵逐兵校验、失败保持原位）
29. `WarSim.M2.OneWayTerrainEscape`（深水逐帧上岸、禁止回流及封岸无出口）
30. `WarSim.M1.SpatialRegression.GraphCache`（节点微移、道路改接及同规模读档后重建索引）
31. `WarSim.M1.SpatialRegression.GraphCallbackBound`（动态道路倍率有无显式下界时的最短路一致性）
32. `WarSim.M1.SpatialRegression.CityPreviewBounds`（完全越界与部分相交的预览范围）
33. `WarSim.M1.SpatialRegression.CityGridOverflow`（旋转占地、查询半径、异常存档及拆除边界）
34. `WarSim.M1.SpatialRegression.CityNeighborOrder`（大范围跨行去重与首次命中顺序）
35. `WarSim.M1.SpatialRegression.GridDimensions`（空间哈希复用、战场前缀和及导航预分配溢出）
36. `WarSim.M2.ProjectileRadiusCoverage`（四种候选查询对常规层与巨型层圆盘的边缘判定）
37. `WarSim.M2.Environment.Resize`（复用求解器时清空水量差分和待点火缓冲）
38. `WarSim.M2.Environment.Topology`（跨越深水禁行线和地表元素到期时通知导航）
39. `WarSim.M2.Environment.SmokeLifetime`（独立烟幕与火油并存、技能时间轴遮蔽消散）
40. `WarSim.M2.Environment.OilOrder`（火油最后一刻的镜像传播及随机流一致性）
41. `WarSim.M2.Environment.Quench`（即时点火与漫灌共用灭火线及蒸汽时长）
42. `WarSim.M2.Environment.HydraulicRect`（水坝与岸壁的外切、反向裁剪及单点编辑）
43. `WarSim.M2.Environment.FreezeLimit`（自然、矩阵与技能结冰深度限制）
44. `WarSim.M2.Environment.IceBreak`（浅水破冰与风险格上报）
45. `WarSim.M2.Environment.StaticLight`（固定光源开关与照明缓存）
46. `WarSim.M2.Environment.WindToggle`（天气开关与改风技能）
47. `WarSim.M2.Environment.WeatherTags`（宿主与原生天气转换一致性）
48. `WarSim.M2.Environment.Burnout`（矩阵火焰燃尽焦土策略）
49. `WarSim.M2.Environment.DayVision`（浓雾视距、昼夜转换及远程索敌）
50. `WarSim.M2.Environment.ReactionImpact`（即时伤害、士气、冷却与编制人数）
51. `WarSim.M2.Environment.WaterPolicy`（自定义禁行线与涉水倍率在跨模块刷新后保持一致）
52. `WarSim.M2.Environment.HostTagPriority`（铺油技能按宿主精确、父级和插件内置标签回退）
53. `WarSim.M2.Environment.ExplicitSmoke`（暴雨下独立烟幕持续、消散与主动清场）
54. `WarSim.M2.Environment.MatrixQuench`（矩阵点火遵守水文灭火线、蒸汽时长及单次事件结算）
55. `WarSim.M2.Environment.IndexBounds`（索引极值、图层长度及二维坐标折返）
56. `WarSim.M2.Environment.FloodSubSteps`（运行时漫灌子步数上下限）
57. `WarSim.M1.Unit.HeroSaveGame`（武将存档往返）
58. `WarSim.M2.Unit.HeroModifierExpiry`（限时修饰器）
59. `WarSim.M2.Unit.SkillSlots`（技能槽位）
60. `WarSim.M2.Unit.SkillTimeline`（时间轴边界）
61. `WarSim.M1.Unit.StableTrackOrder`（同刻稳定排序）
62. `WarSim.M2.Unit.SkillPhase`（阶段标签）
63. `WarSim.M2.Unit.InvalidCastCost`（非法消耗）
64. `WarSim.M2.Unit.TroopBoundaries`（兵种边界）
65. `WarSim.M2.Unit.HeroIdentity`（句柄冲突和世代）
66. `WarSim.M2.Unit.HeroImport`（武将导表）
67. `WarSim.M2.Unit.ExplicitHeroStats`（显式属性）
68. `WarSim.M2.Unit.HeroPhysics`（武将物理边界）
69. `WarSim.M2.Unit.ConcurrentTimelines`（并发施放顺序）
70. `WarSim.M2.Unit.UnsortedTimeline`（乱序关键帧）
71. `WarSim.M2.Unit.InvalidTrackValues`（非有限数值）
72. `WarSim.M2.Unit.CategoryWhitelist`（类别白名单）
73. `WarSim.M2.Unit.EquippedSkills`（装备覆盖）
74. `WarSim.M2.Unit.AnimationEvents`（动画事件）
75. `WarSim.M2.Unit.SkillPayloads`（扩展载荷）
76. `WarSim.M2.Unit.ActiveSkillSnapshot`（热改快照）
77. `WarSim.M2.Battle.SquadIdentity`（小队编号预留与世代）
78. `WarSim.M2.Battle.FactionValidation`（阵营校验与失败回滚）
79. `WarSim.M2.Battle.ReinforcementClearance`（增援净空、编号及随机流）
80. `WarSim.M2.Battle.SettlementLock`（终局拒绝增援和环境操作）
81. `WarSim.M2.Battle.EndReason`（双方溃败、歼灭、直接溃退与追击结束）
82. `WarSim.M2.Battle.IndependentSkillPacing`（双方独立施法节奏）
83. `WarSim.M2.Battle.WallPush`（隔墙击退与无墙推挤对照）
84. `WarSim.M2.Battle.EscapeWater`（造障逃逸读取同帧水深）
85. `WarSim.M2.Battle.SurroundBarrier`（隔墙不计入武将包围）
86. `WarSim.M2.Battle.FormationCentroid`（存活编制与阵型重心）
87. `WarSim.M2.Battle.FormationBorder`（贴边整队平移及空间不足回滚）
88. `WarSim.M2.Battle.OccupiedSlots`（部署和增援占位互斥）
89. `WarSim.M2.Battle.EffectiveRage`（普通攻击和碰撞的溢出伤害不产生怒气）
90. `WarSim.M2.Battle.IceCredit`（破冰波及友军与敌军的击杀和怒气归属）
91. `WarSim.M2.Battle.SkillFrame`（零时刻、非整帧、整帧末尾与同刻多轨顺序）
92. `WarSim.M2.Battle.AIRange`（短射程、边界、自身范围、无限射程及冷却）
93. `WarSim.M2.Battle.AIVisibility`（昼夜和部分可见时的军令决策）
94. `WarSim.M2.Battle.Withdrawal`（左右两侧 75 人撤退、改令与武将生还）
95. `WarSim.M2.Battle.HiddenNavigation`（暗处镜像敌队、昼夜切换与流场失效）
96. `WarSim.M2.Battle.WorldClock`（合帧、分帧、顿帧余量、暂停、倍速与首步结算）
97. `WarSim.M2.Battle.InitialOverlap`（预设冲突计数、原坐标保留与重开清理）
98. `WarSim.M2.Battle.SlotClearance`（增援及战前、战中变阵的队内净空）
99. `WarSim.M2.Battle.DeploymentLight`（战前持炬单位迁移立即更新光照）
100. `WarSim.M2.Sandbox.Elements`（元素开关、暴雨灭火与点火反馈）
101. `WarSim.M2.Sandbox.Hydrology`（自定义结冰上限、深水与独立堤段）
102. `WarSim.M2.Sandbox.Navigation`（所选军团的禁行格、隔离区域与可达格）
103. `WarSim.M2.Sandbox.Outcome`（俘虏、双方溃败、追击视角与结算只读）
104. `WarSim.M2.Sandbox.Preview`（技能落点、偏移与增援占位）
105. `WarSim.M2.Sandbox.Range`（相对高差、风向与近战基础范围）
106. `WarSim.M2.Sandbox.Rules`（调参不代发军令，重开不污染共享规则）
107. `WarSim.M2.Sandbox.Visibility`（白昼能见度受限时隐藏远处敌将名牌）
108. `WarSim.M2.Sandbox.AimLifecycle`（进入追击或失去施法资格时退出瞄准）
109. `WarSim.M2.Sandbox.Elevation`（整体高程平移后索敌与冷却期目标保留一致）
110. `WarSim.M2.Sandbox.PendingFlow`（暂停决堤时屏蔽过期流场，恢复后重建）
111. `WarSim.M2.Sandbox.SlowMotion`（手动减速、瞄准、暂停与常规倍率独立切换）
112. `WarSim.M2.Sandbox.SkillLabels`（战前和战中按钮读取热改后的技能名称）
113. `WarSim.M2.Sandbox.VisionBanner`（昼夜公告使用天气修正后的视野状态）
114. `WarSim.M2.BattleView.TerrainRestart`（重开后地面网格和碰撞同步）
115. `WarSim.M2.BattleView.WaterSnapshot`（微小水位变化累计与干湿切换）
116. `WarSim.M2.BattleView.BackendReset`（新局首帧前清理后端）
117. `WarSim.M2.BattleView.HeroTorch`（无持火标记的主将不显示火焰）
118. `WarSim.M2.BattleView.AnimationClock`（动作跟随战斗倍率与暂停）
119. `WarSim.M2.BattleView.AimMiss`（拾取失败不消费瞄准）
120. `WarSim.M2.BattleView.DragAnchor`（拖拽锚点不随镜头插值漂移）
121. `WarSim.M2.BattleView.CenterHeight`（格心隆起、轴向坡面和半格边界）
122. `WarSim.M2.BattleView.BannerVisibility`（阵心未进入视野时隐藏军旗）
123. `WarSim.M2.BattleView.GroundPicking`（排除非地面碰撞、越界和非有限落点）
124. `WarSim.M2.BattleView.TorchCoverage`（孤立与成队持火单位逐人显示）
125. `WarSim.M2.BattleView.SquadStyle`（重步兵与远程骑兵表现）
126. `WarSim.M2.BattleView.FocusPriority`（宿主焦点、跟随清理和新局居中）
127. `WarSim.M2.BattleView.PaletteOrder`（地貌语义独立于调色板编号和可燃性）
128. `WarSim.M2.BattleView.GeometryRefresh`（元素、水位、形变与实体阻挡分别刷新）
129. `WarSim.M2.BattleView.InstanceGrowth`（增援后多个实例批次前缀和尾部正确）
130. `WarSim.M2.BattleView.ControllerExit`（销毁控制器时释放瞄准慢放，保留暂停、手动慢放和原倍率）
131. `WarSim.M2.BattleView.AimFaction`（拒绝敌方主将，保留己方有效瞄准）
132. `WarSim.M2.BattleView.RestartPicking`（重开立即停用旧碰撞，首次刷新恢复新地面拾取）
133. `WarSim.M2.BattleView.AdaptiveGround`（局部细分、跨档形变、接缝和格间射线高度）
134. `WarSim.M2.Editor.AssetRegistration`（技能与规则资产注册、创建和默认值）
135. `WarSim.M2.Editor.NativeValidation`（UE 原生校验器发现与诊断分级）
136. `WarSim.M2.Editor.TrackWindow`（四轨执行窗口、端点和原始顺序）
137. `WarSim.M2.Editor.TrackFields`（次数、持续帧数和压暗权重边界）
138. `WarSim.M2.Editor.RuleBounds`（规则上下限和非有限值）
139. `WarSim.M2.Editor.TableReadOnly`（武将表、兵种表副本校验与无关表过滤）
140. `WarSim.M2.Editor.SharedReferences`（共享技能去重、空槽与逐行定位）
141. `WarSim.M2.Editor.BrokenReferences`（技能与表现软引用断链）
142. `WarSim.M2.Editor.PhaseCompatibility`（规则白名单、间接技能和不可用阶段）
143. `WarSim.M2.Editor.Panel`（校验台诊断路径与空选择刷新）
144. `WarSim.M1.Campaign.HandleIdentity`（据点与图节点映射、旧世代隔离、集团军目标与校验指纹）
145. `WarSim.M2.Editor.TimelineHistory`（四轨编辑事务与撤销重做）
146. `WarSim.M2.Editor.TimelineOrder`（同刻排序、复制载荷与无效操作）
147. `WarSim.M2.Editor.TimelineRuler`（时间尺选择、边界与资产同步）
148. `WarSim.M2.Editor.TimelineToolkit`（真实资产分发、独立窗口打开与关闭）
149. `WarSim.M2.Editor.PreviewWindow`（循环、末帧与反向采样）
150. `WarSim.M2.Editor.PreviewArea`（范围、锚点、射程与半格边界）
151. `WarSim.M2.Editor.RehearsalIsolation`（试演隔离、追帧预算与地形重算）
152. `WarSim.M2.Editor.RehearsalPhase`（战前风场与阶段限制）
153. `WarSim.M1.Campaign.Construction`（占地、施工、邻接收益与拆除）
154. `WarSim.M1.Campaign.March`（跨路段推进、占领与暂停）
155. `WarSim.M1.Campaign.Supply`（粮道方向、自动行军与断粮）
156. `WarSim.M1.Campaign.Encounter`（路中相遇、真实入战、战报回写与续行）
157. `WarSim.M1.Campaign.Archive`（施工与遭遇存档、损坏和截断保护）
158. `WarSim.M1.Campaign.Growth`（战后成长与快照隔离）
159. `WarSim.M1.Campaign.Replay`（分批推进、存档一致性及中途恢复）
160. `WarSim.M1.Campaign.ArchiveScale`（64 城内存存读档）
161. `WarSim.M2.CampaignView.Map`（军团权限、道路插值与读档清理）
162. `WarSim.M2.CampaignView.City`（边界、旋转、重叠和跨格拆除）
163. `WarSim.M2.CampaignView.Encounter`（接敌退出内政、延迟绑定与单次交接）
164. `WarSim.M2.CampaignView.BattleRoundTrip`（真实战场结算、兵力回写、冻结与恢复）
165. `WarSim.M2.BattleView.MixedVisuals`（混合批次、动画授时、重开与角色释放）

166. `WarSim.M3.Examples.Data`（兵种、统领、技能阶段与时序、地表和反应矩阵）
167. `WarSim.M3.Examples.Elements`（五组环境网格、材质、位移纹理与循环变化）
168. `WarSim.M3.Examples.HeroAnimation`（骨骼、动画蓝图、蒙太奇段落和相对导入源）
169. `WarSim.M3.Examples.LiveBattle`（实例批次、暂停与恢复、移动循环、技能抢占和地表火焰）
170. `WarSim.M3.Examples.Maps`（四张地图独立加载、布景来源、自动镜头、光源和阵营通道）
171. `WarSim.M3.Examples.VertexAnimation`（四种可选兵种与木傀儡各六段动作的真实纹理数据和材质绑定）
172. `WarSim.M3.Navigation.Gates`（行军改道、双门封闭、恢复与连续开关后的到达帧）
173. `WarSim.M3.Navigation.Clearance`（窄门净空、兵种、半径、爬坡与地表代价）
174. `WarSim.M3.Navigation.Input`（插件地图模式、无效目标、占门拒绝、分队过门与反向行军）
175. `WarSim.M2.Battle.DeploymentMarch`（无关卡依赖的军团指令、动态封路、未下令单位推挤、阶段与批量输入校验）
176. `WarSim.M3.Navigation.Terrain`（主坡、缓坡、地表抓地力、实际上下坡速度和北路耗时对照）
177. `WarSim.M3.Navigation.Push`（窄道最小间距、推挤持续时间、疏通后归位和重置）
178. `WarSim.M2.Battle.DeploymentClock`（世界唯一时钟、暂停与单步、释放）
179. `WarSim.M2.Battle.DeploymentLifetime`（重开、换阵与旧令失效）
180. `WarSim.M2.Battle.DeploymentBatch`（多军团同帧执行、取消与独立仿真）
181. `WarSim.M2.Battle.DeploymentNavigation`（地表、通行代价、水深和动态障碍失效）
182. `WarSim.M2.Battle.DeploymentTransition`（途中开战时清理布阵目标）
183. `WarSim.M2.BattleView.DeploymentMarch`（场景控制器、归属与布阵操作）
184. `WarSim.M2.Editor.FieldBrush`（地表、坡面和选区）
185. `WarSim.M2.Editor.ScenarioCheck`（场地与关联剧本校验）
186. `WarSim.M2.Scenario.Blueprint`（蓝图操作和事件反射）
187. `WarSim.M2.Scenario.Composition`（多军团、编号顺序与多开口）
188. `WarSim.M2.Scenario.Lifetime`（无沙盒启动、改令、复位和释放）
189. `WarSim.M2.Scenario.Ownership`（宿主接管后旧入口失效）
190. `WarSim.M3.Navigation.Overlay`（只读透视与回放一致性、投影及过期路线）
191. `WarSim.M3.Navigation.Variant`（替换兵种表、增设开口、移动门位与改变坡度）
192. `WarSim.M2.Scenario.Hero`（独立工程解析武将装备技能与空槽）
193. `WarSim.M3.Examples.ReimportSources`（在完整仓库与重建副本验证四个 FBX 文件可从本工程重新导入）
194. `WarSim.M2.Battle.DeploymentCasualty`（战前减员后的连续槽位和行军版本）
195. `WarSim.M2.Battle.DeploymentFormation`（严格部署与旧宿主边界兼容）
196. `WarSim.M2.Battle.DeploymentManagedClock`（交战与空命令列表的唯一时钟）
197. `WarSim.M2.Battle.DeploymentPassing`（镜像与反向发令、狭路互锁和解除阻挡）
198. `WarSim.M2.Battle.DeploymentPreview`（通行快照失效、预览与正式军令一致）
199. `WarSim.M2.BattleView.ScenarioMarch`（正式玩家发令的权限、委托及拒绝）
200. `WarSim.M2.BattleView.TerrainRay`（双线性地表首个交点和边界）
201. `WarSim.M2.Editor.ScenarioVisual`（必需表现资源的字段定位）
202. `WarSim.M2.Scenario.ActivePreset`（失败重开保留原局操作和暂停规则）
203. `WarSim.M2.Scenario.CandidateVisual`（显式与隐式候选兵种的表现校验）
204. `WarSim.M2.Scenario.Controller`（正式控制器、接管清理和旧军团句柄）
205. `WarSim.M2.Scenario.Deployment`（实际阵型净空和边界拒绝）
206. `WarSim.M2.Scenario.MarchRadius`（实际与候选半径、四格上限）
207. `WarSim.M2.Scenario.Notifications`（回调中发令与切门的通知顺序）
208. `WarSim.M2.Scenario.Passing`（场景内同阵营迎面通行）
209. `WarSim.M2.Scenario.SessionBoundary`（技能通知内停止与阶段回调内开战）
210. `WarSim.M2.Scenario.TerrainCost`（代价覆盖对导航及实际耗时的影响）
211. `WarSim.M2.Battle.Behavior.Decision`（条件、持续帧、打断顺序与降级）
212. `WarSim.M2.Battle.Behavior.Escort`（护卫选敌与特有能力差异）
213. `WarSim.M2.Battle.Behavior.ProjectExtension`（项目条件和动作的注册、门禁与注销）
214. `WarSim.M2.Battle.Behavior.WeaponGating`（弹道类型与移动射击授权）
215. `WarSim.M2.Battle.Tactics.Assembly`（混编、上层槽位、跨军团交接与无效句柄）
216. `WarSim.M2.Battle.Tactics.CombatAuthorization`（动态禁用、原子回滚及真实投射物）
217. `WarSim.M2.Battle.Tactics.HeroAnchor`（独立武将带队、失联归队与集结）
218. `WarSim.M2.Battle.Tactics.LeaderLoss`（阵亡、减员、换阵与继任）
219. `WarSim.M2.Battle.Tactics.MarchReplay`（行军途中变阵换帅和逐帧确定性）
220. `WarSim.M2.Editor.Formation`（阵型预览和自定义位置编辑）
221. `WarSim.M2.Scenario.TacticalControl`（蓝图控制、编组事件与重开）
222. `WarSim.M2.Scenario.TacticalValidation`（编组校验与失败保留旧局）
223. `WarSim.M2.Unit.CapabilitySet`（共有与特有能力、动态来源及封禁）
224. `WarSim.M3.Navigation.TacticalCombat`（四个兵种的固定行为、自动接敌和木傀儡交战观察时间）
225. `WarSim.M3.Navigation.TacticalField`（四兵种实图穿门和恢复环阵）
226. `WarSim.M3.Navigation.TacticalOverlay`（换帅读数、命中条件和执行轨迹一致性）
227. `WarSim.M2.Battle.CombatMarchOrder`（隔墙与距离接敌、战中移动及撤退优先级）
228. `WarSim.M3.Navigation.CombatMove`（实图接敌、后撤改令、全员到位后恢复自主行动）
229. `WarSim.M2.Battle.Behavior.DecisionTrace`（进入和维持条件、实际命中的可选项）
230. `WarSim.M2.Battle.Behavior.TroopBinding`（武器与基础能力匹配、共享模式的可选分支）
231. `WarSim.M2.Battle.Tactics.TroopBinding`（初始化与增援拒绝不兼容的绑定）
232. `WarSim.M2.Scenario.AutomaticContact`（编组接敌距离与开局暂停）
233. `WarSim.M2.Scenario.TroopBehavior`（兵种绑定与重开前校验）
234. `WarSim.M3.Navigation.Roster`（单人到 18 人编制、穿门接敌、换帅、无效编制保留原战局）
235. `WarSim.M2.Battle.Tactics.ChargeContact`（目标背靠墙时，冲到接触面并结算冲击）
236. `WarSim.M2.Battle.Tactics.ChargeAlongWall`（沿墙接敌时选择有净空的侧面）
237. `WarSim.M2.Battle.Tactics.ChargeAtRest`（贴身起步转为近战，不凭空起冲）
238. `WarSim.M2.Battle.Tactics.ChargeBlocked`（临时断路、停止和恢复）
239. `WarSim.M3.Navigation.ChargeReplay`（11 名骑兵、18 条原始军令，撤回后重新接敌）
240. `WarSim.M2.Battle.Tactics.ChargeCycle`（首次冲击、近战、撤出和再次起冲）
241. `WarSim.M2.Battle.Tactics.ChargeRunUp`（助跑距离不足时只能近战）
242. `WarSim.M2.Battle.Tactics.MeleeApproach`（同侧接敌时错开位置）
243. `WarSim.M2.Battle.Tactics.MeleeBehindWall`（已进攻击距离但仍须绕过短墙）
244. `WarSim.M2.Battle.PassiveImpact`（被击退者仍参与推挤，不产生践踏和怒气）
245. `WarSim.M3.Navigation.ChargeSurround`（六骑围攻时检查每对队员的累计转角和木傀儡的连续硬直）
246. `WarSim.M3.Navigation.BehaviorContinuity`（四个兵种各五档人数，检查持续出手、目标切换及折返）
247. `WarSim.M2.Battle.Tactics.Strength`（原队补员、全队与个人授权、领袖保留和阵亡追溯）
248. `WarSim.M2.Battle.Tactics.StrengthBlocked`（无净空时整批拒绝，不消耗随机流）
249. `WarSim.M2.Battle.Tactics.StrengthGoal`（侧翼增援按同组军令验证终点）
250. `WarSim.M3.Navigation.LiveRoster`（行军、暂停、接敌后撤期间调整在场人数，不重开战局）
251. `WarSim.M3.Navigation.RapidOrders`（24 人步兵连续改令、临时缩阵和就近集结，跨 90 秒继续发令）
252. `WarSim.M2.Battle.Tactics.DenseRanks`（1 到 128 人的多层环阵、多列纵队与实心楔阵，含领袖离任和体径适配）
253. `WarSim.M2.Battle.Tactics.SlotAssignment`（转身和切阵对照五名随员的全部 120 种排列，检查军令与槽位同步）
254. `WarSim.M3.Navigation.FormationChange`（四个兵种各 35 人，行军和交战中切阵，覆盖暂停与场地边缘）

另有 `WarSim.Interactive.Navigation`、`WarSim.Interactive.ScenarioCamera` 和 `WarSim.Interactive.Tactics`，分别验证行军交互、正式镜头与地表拾取、队伍调试、换帅、自动接敌与战中后撤。三项均需要渲染视口。连续执行时重新创建 PIE 世界，避免前一项覆盖的模式或控制器影响下一项。

长局测试使用小型战场，验证 2700 帧超时结算和人数守恒。无头命令额外传入 `-NullRHI -WSFTestGC` 时在第 1800 帧执行全量垃圾回收并验证资产存活。本次已启用。1600 人 Demo 仍使用独立的短时回归。

---

## 3. 当前激活任务（无缝接力点）

### L-02 多军团协同与阵型对抗（2026-12-20，已封板）

- **封板记录**。最终结果与遗留项见 [L-02 封板验收](#l-02-封板验收)。此前 `bc38eb8` 已完成执行观测、受压脱离、多点分援与编组掩护、可选攻击方式及大图双向流场并行重建。该阶段宿主 297/297 通过，详见[复演与性能报告](CombatBehaviorResults.md)。下列为历次验收记录。

- **A · 多军团调度**。打开插件地图 [L_02_Formation](../Plugins/WarSimFramework/Content/Examples/Maps/L_02_Formation.umap)，按[操作指南](Examples.md#02-多军团协同与阵型对抗)交叉换位、组队过门、分队改令。默认可自由行军，由玩家按 Enter 开战，木傀儡供接敌观察。
- **接入边界**。沿用场景摆放、行军模式和原有兵种。Battle 验证队伍、计算集结位置并整组提交，Scenario 支持按队配置人数与兵种，Sandbox 处理点选、框选、主选显示和交互日志。L-01 保留原地图路径，显示名更新为“单军团行动与阵型”。
- **新增测试**。`WarSim.M2.Battle.JointMarch`、`WarSim.M2.Scenario.SquadOverrides`、`WarSim.M3.Formation.Movement` 和 `WarSim.Interactive.SquadSelection`。地图测试检查交叉后归队、三队过门全员到达、局内补员和重开，视口测试检查框选、追加、军令范围和主动开战。
- **UE 5.9 Win64 Development 回归**。D3D12 离屏含 PIE，WarSim 宿主 264/264（M1 29、M2 203、M3 28、交互 4），空白工程 161/161（M1 9、M2 122、M3 26、交互 4）。重建的 02 布局与导入源逐字节一致。
- **进场与交战**。补充进场朝向、槽位待命偏角、单兵转速与加速度、普通攻击扇区及侧背防区。保留交战后撤队形。前排接敌时，友军按质量分离，避免额外侧推导致反复换向。旧 40 骑复演第 164 帧在旋转后可接令，测试逐一验证 40 个落点且限制调整距离，继续检查第 1543 帧的回退与掉队。
- **朝向与攻击回归**。`WarSim.M2.Battle.MarchHeading`、`CombatArrival` 检查进场和脱战，`Tactics.SlotFacing`、`CustomFacing` 检查转速、插值和站姿，`Tactics.AttackArc`、`DirectionalHit` 对照近远程出手、伤害与士气。`WarSim.M2.Unit.TurningAndAttackArc` 检查表行边界，`WarSim.M2.Editor.Formation` 复核环阵烘焙和槽位增删。WarSim 宿主全量 271/271（M1 29、M2 210、M3 28、交互 4），空白工程全量 168/168（M1 9、M2 129、M3 26、交互 4）。
- **兵种防护**。受击方逐项配置侧背伤害与士气冲击，保留全局规则继承。卫队和弓手分别示范重甲与轻甲，见[方向倍率与分区](Examples.md#按兵种调整侧击和背击)。新增 `WarSim.M2.Unit.DirectionalDefense` 与 `WarSim.M2.Battle.Tactics.DirectionalDefense`，覆盖导表校验、左右边线、逐项覆盖与阵亡基线，L-02 地图测试复核实际兵种表。UE 5.9 D3D12 全量回归含 PIE，宿主 273/273（M1 29、M2 212、M3 28、交互 4），空白工程 170/170（M1 9、M2 131、M3 26、交互 4）。
- **正背防区**。兵种表分别填写正、背面完整开角，剩余左右平分，缺列默认各 120°。卫队示范 160° / 80°，弓手示范 90° / 140°。新增 `WarSim.M2.Unit.DefenseArcs` 和 `WarSim.M2.Battle.Tactics.DefenseArcs`，覆盖导表、左右边线、零度、整圆、举盾与侧背伤害和士气。扩展 `WarSim.M3.Formation.Movement` 核对关卡实际装配值。UE 5.9 D3D12 全量回归含 PIE，宿主 275/275（M1 29、M2 214、M3 28、交互 4），空白工程 172/172（M1 9、M2 133、M3 26、交互 4）。
- **B · 阵型对抗首轮**。[右键拖出正面、Y 换边、P 对手前出](Examples.md#布置对手与对照冲击)。复用行军沙盒及蓝图场景入口，未增加地图专属运行时代码。R 保留配置，Shift+R 恢复剧本。交战面板记录主选军团的士气、归槽、硬直后离槽峰值与恢复用时。P 成功调动右侧军团后接管本局右侧全军指挥，避免兵力劣势下的驻守令压住单兵冲锋。重开恢复自动指挥。
- **重构前的对照结果**。`WarSim.M3.Formation.Approach` 在中门右侧 (3200, 0) 向右列阵，5 骑分别冲击 18 人卫队和步兵。两轮卫队首次硬直均在前出后的第 106 步，步兵两轮均在第 104 步（从 0 计）。`WarSim.M3.Formation.Recovery` 覆盖读数计时、掉队、暂停和后续冲击。扩展 `Formation.Movement` 及 `Interactive.SquadSelection` 检查单队、批量指定朝向、换边与对手重新部署。UE 5.9 D3D12 全量回归含 PIE，宿主 277/277，空白工程 174/174。
- **两层战术决策**。见[实现与验收](TacticalDecisions.md)和[关卡操作](Examples.md#观察两层决策)。策略按同兵种军团选择，阶段按军团共享，战术任务和原子动作按个人判断。卫队、步兵共用阵线防御和局部互援，卫队可反冲锋。骑兵冲击脱离，禁用冲锋后改为近战突击。弓手协同齐射，遇近敌退避。新增策略资产可在内容浏览器创建和校验。
- **场景与配置**。仅 02 使用 [战术兵种表](../Plugins/WarSimFramework/Content/Examples/Data/Tactics/DT_TacticalTroops.uasset)。这张表从基础表生成，四个兵种仅替换行为模式，木傀儡保持原配置。L-01 和旧资产继续沿用原单兵决策。通过场景入口的 `GetSquadTactic` 读取策略、阶段和触发依据，`GetTacticalStatus` 读取成员分工和动作。
- **重构后对照**。相同部署下，卫队两次均在前出后第 107 步使骑兵硬直，普通步兵两次均在第 104 步被骑兵撞出硬直。两组最多支援 3 人。首轮骑兵第 115 步脱离，第 145 步再次集结。步数从 0 计，仅用于固定部署的复演对照。弓手对照在 (3550, 0) 向右列阵，15 人到位后验证待射、实际齐射、退避和后撤军令。
- **中门通行**。`WarSim.M3.Formation.ArcherPassage` 固定复现弓手外排在中门墙角停步。移动槽位使旧路线失去净空时，停住的成员错峰复查下一段。修复后在 (3900, 0) 全员就位，开战后可正常进入待射。
- **两层决策复核**。补齐阶段时钟、共享与个人权限、鸣金与跟随、派员资格、驻守、齐射窗口、正面架枪的约束。冲锋按预计接触时间选人，阶段图提供不可达和出口遮蔽提示。L-02 弓手采用 3 米起退、7 米解除，受威胁者后撤，安全成员掩护。种子 102 的七次改令复演到第 2501 帧，退避 16 次降到 1 次，末段后撤与归阵切换 1,285 次降到 0 次。见[复演区间与口径](TacticalDecisions.md#合并整改复核2026-12-18)。
- **战斗纪律**。L-02 采用战斗阵心与按槽位计算的自由、限制、归队解除距离。策略可覆盖基础纪律，木傀儡使用独立的无领袖护卫模式。十次改令的长复演中，弓手最大间距从 73.11 米缩到 16.26 米，木傀儡从 69.50 米缩到 12.38 米。短复演未见直接折返。详见[纪律与复演](TacticalDecisions.md#战斗纪律)。空白工程首次全量测试的 L-01 跟拍输入未及时生效，未修改用例原样复跑通过，保留首次日志 `DisciplineBlankFinal.log` 供追踪。
- **两层决策回归**。UE 5.9 Win64 Development 串行编译通过，D3D12 离屏运行含 PIE。空白工程 185/185（M1 9、M2 138、M3 34、交互 4），WarSim 宿主 288/288（M1 29、M2 219、M3 36、交互 4）。宿主覆盖空白工程的全部用例，插件边界与确定性审计通过。本机记录位于 `Saved/ScenarioBlank1217/Saved/Logs/DisciplineBlankGate.log` 与 `Saved/Logs/DisciplineHostGate.log`。
- **协作范围更新（2026-12-20）**。每军团最多对四个接触点分援，同一编组最多共享四个掩护目标。直接调动其他军团的成员另行设计。

### L-01 封板验收

2026-12-18 完成最终综合评审，正式封板 [L_01_Navigation](../Plugins/WarSimFramework/Content/Examples/Maps/L_01_Navigation.umap)。[操作指南](Examples.md#01-单军团行动与阵型)及[交互验收表](ExampleLevels.md#01-单军团行动与阵型)随关卡维护。后续关联修改须复测受影响的关卡行为。

- **接入边界**。行军和交战共用 Battle 的运动、编组和行为决策。Spatial 仅在同批次复用通行与代价数据。Scenario 负责场景装配、军令受理和事件，Sandbox 负责交互与观察。地图及资产均在插件内。
- **窄口与归队**。复演 21 人步兵及 50 人弓兵操作，再用 50 人固定目标对照，三组全部通过。相同军令下，在门两侧各 13.5 米内观测到的最大纵向回退依次为 56.5、8.0、9.4 厘米。常规阵型在通过后重新匹配，主动反向改令仍可折返。
- **贴边接战**。复演 40 人骑兵记录，第 38 名骑兵首次冲锋后的最大纵向回退从 29.46 米降至约 4.19 米。第 1543 帧全队都有目标，无人脱队。补位优先保留有效近战位置和可继续使用的空位。
- **结算反馈**。修复战后切换调试显示时重现旧接敌提示的问题，输入日志按实际战局阶段记录。回归覆盖自然结算、重试和旧消息清除。
- **UE 5.9 Win64 Development 验收**。D3D12 离屏含 PIE，WarSim 宿主副本 260/260（M1 29、M2 201、M3 27、交互 3），空白工程 157/157（M1 9、M2 120、M3 25、交互 3）。重点用例为 `WarSim.M3.Navigation.LargeSquadPassage`、`WarSim.M2.Battle.Tactics.CornerSlots`、`WarSim.M3.Navigation.ChargeBoundary`。本轮未做跨平台打包或性能定标。
- **交接**。L-02 复用本关的编制、换阵和窄口通行，重点验证军团间的调度和受冲击后的恢复。

### 01 旋转、换阵和多排布阵（2026-12-18）

- **原始问题**。35 人编队共 62 次切阵，仅一次成功。原纵队单列长约 71 米，终点校验失败后按钮又反复提交同一阵型。
- **调整**。环阵分圈、楔阵逐排填实、纵队加宽。切阵先检查临时收紧或就近集结，成功后同步移动路线与槽号。转向采用总距离最小的一对一分配，领袖不换位。等候随员时扣除多排阵型内部换位距离。
- **复演**。临时诊断按原日志帧号输入 35 人步兵增援、移动、暂停、换兵种和 62 次切阵，切阵全部受理。通用回归另覆盖过门、精确军令、交战后撤及再次冲锋。
- **验收**。宿主无头 254/254（M1 29、M2 200、M3 25），宿主含 PIE 257/257，独立工程含 PIE 154/154。三套测试均通过。新版阵型下 118 次快速改令受理 115 次。

### 01 连续改令与演练时限（2026-12-18）

- 原日志记录 18 次增援和 118 次点击。原版复演第 3528 帧因正式交战满 90 秒而结算。原始 PIE 缺少卡顿时的调用栈，无法确认窗口失去响应的原因。
- 战术预设可选不限时，01 启用。右键在同帧保留最后一个场地输入，绿色标出点击，金色标出实际目标，拒绝显示红叉。精确落点、交互落点和寻路缓存的适用范围见[架构说明](Architecture.md)。
- 在独立工程复演到第 4000 帧，原先 69 条获准军令全部保留，改后受理 104 条，10 条调整锚点，35 条临时收紧阵型，两者可重叠。宿主无头 251/251（M1 29、M2 198、M3 24），第 1800 帧全量 GC 通过。宿主含 PIE 254/254，独立工程含 PIE 151/151。耗时只记录诊断数据，不设置硬件门槛。

### 01 同局补员与阵亡（2026-12-18）

- **操作**可直接用加减键或点击人数按钮。调整的是在场人数，Shift 一次增减五人。点击数字按当前差额恢复摆放人数，现有军令、领袖、伤亡、门状态与时钟保留。减员按阵亡处理，会扣士气，不给任何一方增加击杀。只剩一人时不再减员。详见[操作指南](Examples.md)。
- **验收**宿主无头 250/250（M1 29、M2 198、M3 23），含三项 PIE 的渲染回归 253/253。独立空白工程含 PIE 150/150。覆盖战中补员、受阻回滚、在场人员编号、队尾领袖、能力继承和原军令衔接。

### 0.3.0 交互验证关卡（2026-12-17）

#### 历史交接 · L-01 单位行为专项

- **当前入口**为插件地图 [L_01_Navigation](../Plugins/WarSimFramework/Content/Examples/Maps/L_01_Navigation.umap)。拉取当前分支后用本机 UE 5.9 编译 WarSimEditor 即可。兵种表、两份更新后的行为资产、编组和阵型、木傀儡及其制作源文件随仓库同步。无需在另一台机器重新生产内容。
- **行动规则**保留已占用的接敌位置，同一目标的后来者优先选择可达侧面。有效助跑至少一个自身直径，首次接触消耗冲势，贴身转近战。主动撤出后可以再次冲击。护卫在领袖被缠住时上前支援。弓手退路受阻或接近离阵边界时停步还击。行军过门和战时归队分别计算队速与槽位误差，领袖转身攻击不会带动整队绕转。
- **旧记录复演**中，六人局第 1001 至 1500 帧，5、6 号骑兵持续围攻 9 号木傀儡，连线绕转由 3.75 圈降为 0 圈。两名骑兵各出手 14 次，木傀儡在该区间内的硬直由 500 帧降至 0 帧。十一人局 18 条军令受理 13 条、拒绝 5 条，第 952 帧进入交战，撤回后能再次接敌。复演的断言已写入自动化，原始本机日志无需随仓库传输。
- **本次验收**使用 UE 5.9 Win64 Development。宿主无头 246/246（M1 29、M2 195、M3 22），第 1800 帧全量 GC 通过。宿主 D3D12 离屏含 PIE 249/249，独立空白工程含 PIE 146/146，均退出码 0。插件描述、222 个源码文件和 97 个内容文件一致。引擎启动阶段仍有既有的 `Condition failed` 和无头浏览器初始化日志，进入测试队列后无错误。未做打包或性能定标。
- **后续验证**先跑 `WarSim.M3.Navigation.BehaviorContinuity` 和 `WarSim.M3.Navigation.Charge`，覆盖步兵、骑兵、卫队、弓手的 1、3、6、11、18 人编制及两次骑兵问题。本轮之后的验收结果见 [L-01 封板验收](#l-01-封板验收)。


**场景重构阶段记录（2026-12-17）**。 [整改计划 S0 至 S6](ScenarioRefactor.md)已完成代码与 01 迁移。正式运行时增加 WSFScenario，保留 0.2.0 十模块兼容基线。现有能力通过场地、剧本、摆放对象和蓝图组合，详见[制作指南](Examples.md#用现有能力搭建战术场景)。后续关卡和 S7 的战略会话迁移另行启动。

[逐关策划与验收](ExampleLevels.md)统一维护关卡目标、操作、反馈、边界实验和复现方法。每次只推进一关，完成后在此记录交互验收、自动化结果、插件改动和遗留项。

- **交付边界**。全部验证展示关卡及其玩法、输入、界面、资源和验证用例在插件内实现。在空白 UE 5.9 工程中打开任一已交付关卡，直接 PIE 即可亲自验证功能。不能以宿主 Demo、自动播放或仅可观察的美术陈列代替。
- **允许迭代插件**。关卡开发中发现插件问题或能力缺口，记录最短复现步骤，修改所属模块并补回归，再回到原关卡复验。涉及公开契约和模块依赖时遵循[架构约定](Architecture.md)。
- **建议顺序**。01 单军团行动与阵型 → 02 多军团协同与阵型对抗 → 03 战斗与弹道 → 04 水文 → 05 天气与视野 → 06 技能 → 00 交互入口 → 09 千人会战 → 07 战略行军 → 08 城建 → 10 战略战术往返。

#### 01 单军团行动与阵型

- **领袖与战术。** 01 只有一场连续实验。我方默认六人，从西侧出发，成员 0 担任领袖。翻越高台或绕行北门后，在东侧接近 8 米内可见且可接触的敌军时自动开战。对手为五名木傀儡。H 跟拍，F 换阵，L 卸任或任命，K 轮换，J 切换能力。步兵与卫队共用护卫型，骑兵固定突击型，弓手固定远程型。行为在兵种行配置，场景和编组不再提供切换入口。[对照说明与截图](Examples.md#领袖与战术)。
- **镜头与编制。** WASD 沿屏幕方向平移，手动接管跟拍并保留倍率。E 切换中门宽度，X 切换爬坡上限。左上角加减或键盘减号、等号调整人数，Shift 每次调整 5 人。点人数恢复摆放值。同局人数变更只作用于主军团，按在场人数补员或结算阵亡，沿用现有军令、领袖与暂停状态。重开时 `PrimarySquadSize` 保留上次手动设置。超过六人可在调试栏翻页查看含阵亡记录的名册。
- **木傀儡。** 新增仅作陪练的 `WoodenDummy` 兵种，采用独立网格、材质、表现资产与六段顶点动画。每个木傀儡体力 3000，基础伤害 1，攻击间隔 3.5 秒。默认种子下，我方六人从接敌起不改令，四组均交战约 90 秒。步兵、骑兵和卫队各有六人仍在场，弓手有五人仍在场。自动化检查连续交战 15 秒后的存活、战斗状态与真实伤害，再记录完整交战时长。
- **队伍调试。** 默认展开成员列表，点击队员查看命中规则、进入或维持条件、行为意图、单步执行结果、目标、距离与冷却。Q 收放面板，保留原战局。
- **连续下令。** 行军和交战统一用右键点地，受理后立即出发，抵达后不自动暂停。战时可以后撤、转移和中途改令，保持下令时的阵型朝向，抵达后恢复自主行动。左键操作面板与门标记。空格和 N 保留暂停、继续和单步功能。其他剧本可独立配置到达暂停与接敌距离。
- **本轮接入。** 沿用十一模块和原军团结算。WSFUnit 提供共有与特有能力，WSFBattle 负责两层阵型、行为规则和运动战斗，WSFScenario 提供编组装配及蓝图操作，WSFEditor 提供资产创建、预览与检查，WSFSandbox 提供观察与输入。独立武将可担任参考点，普通成员可直接交接。战略侧编制和战果尚未扩展。[接口约定](Architecture.md#030-领袖编组与行为)。
- **镜头、人数与木傀儡回归（2026-12-17）。** UE 5.9 Win64 Development 编译通过。宿主无头 234/234（M1 29、M2 186、M3 19），通过第 1800 帧全量 GC。含三项 PIE 的 D3D12 离屏回归 237/237。空白工程无头 132/132（M1 9、M2 106、M3 17），含 PIE 135/135。两个工程的插件描述、222 个源码文件和 97 个内容文件逐一比对一致。四个队列退出码均为 0，发现用例后未记录警告或错误。引擎启动期间仍有既有的 13 条 `Condition failed`，无头启动另有 AI Assistant 浏览器初始化错误。未做打包或性能定标。
- **统一场景与行为调试回归（2026-12-17）。** UE 5.9 Win64 Development 编译通过。宿主无头 233/233（M1 29、M2 186、M3 18），第 1800 帧全量 GC 通过。含三项 PIE 的 D3D12 离屏回归 236/236。独立空白工程无头 131/131（M1 9、M2 106、M3 16），含 PIE 134/134。两工程插件的 222 个源码文件、93 个内容文件与描述文件逐一比对一致。四个队列退出码均为 0，发现用例后无警告或错误。引擎启动期间仍记录 13 条既有的 `Condition failed`，无头启动另有 AI Assistant 浏览器初始化错误。本轮未做打包或性能定标。
- **行军交互回归（2026-12-17）。** UE 5.9 Win64 Development 编译通过。宿主无头 228/228（M1 29、M2 181、M3 18），第 1800 帧全量 GC 通过。含三项 PIE 的 D3D12 离屏回归 231/231。独立空白工程无头 126/126（M1 9、M2 101、M3 16），含 PIE 129/129。两个工程的 221 个源码文件、92 个内容文件和插件描述一致。测试发现前仍有引擎启动阶段的 `Condition failed` 和 AI Assistant 初始化日志。未做性能定标。
- **领袖编队回归（2026-12-17）。** UE 5.9 Win64 Development 主工程编译通过。宿主无头 M1 29 项、M2 180 项、M3 17 项，226/226 通过，包含第 1800 帧全量 GC。D3D12 离屏全量及三项交互测试 229/229 通过。独立空白工程无头 M1 9 项、M2 100 项、M3 15 项，共 124/124 通过，离屏渲染含交互 127/127 通过。两边 221 个源码文件、92 个内容文件及插件描述一致。检查四种兵种通过实际门洞、按环阵重新集结、近端开战、能力禁用与恢复、独立武将行军和领袖阵亡接替。

- **入口与复现**。打开插件地图 [L_01_Navigation](../Plugins/WarSimFramework/Content/Examples/Maps/L_01_Navigation.umap) 直接 PIE。[操作及实拍](Examples.md#01-单军团行动与阵型)包含中途关门、断路和恢复、跨门关门、窄门净空实验。输出日志检索 `行军实验`。
- **试玩反馈与修正**。原场地过小，地表差异不明显，关卡从部署读取参数后自行推进成员，绕过了通用推挤。原按钮只标当前兵种，不容易发现可切换。现改为 97 × 49 米场地，6 米高台、约 31° 的主坡及 17° 的缓坡，使用五种地表配置。左上角直接选择四个兵种，滚轮放大门口，悬停检查地表。保留 T 键循环，G 键可统一地表代价。
- **插件变更**。WSFBattle 增加布阵期军团定点行军，复用交战时的坡度、地表、速度、空间哈希和推挤求解。多个圆盘争抢同一路点时，在一个体宽内检查下一段净空，允许先向可通行的短段前移。未实际入槽不计到达。WSFSandbox 只负责交互、实验配置与观察，WSFEditor 从同一布局生成网格与高度场，详见[公开接口评审](Architecture.md#01-单军团行动与阵型及共用行军能力)。新依赖集中在 Scenario、Sandbox 和 Editor，无需宿主设置。
- **行军对照**。自动化复制同一预设，仅在测量完整路线时将接敌距离设为 0，并从暂停状态开始。保留双方编组、领袖与推挤。种子 101，步兵直达 802 帧，第 16 帧关闭中门后改走北门需 882 帧。连续开关中门十次仍为 802 帧。草原、上坡和下坡的实测水平速度分别为 2.97、1.47 和 3.25 米/秒。骑兵关中门走北路，地表配表下为 683 帧，统一代价后为 517 帧。PIE 原图在终点前就会接敌。
- **碰撞边界**。步兵走 1.3 米窄门、北门关闭时，122 个逻辑帧出现推挤，直径 80 厘米的单位最小中心距为 80 厘米。双门关闭时允许开局收拢成阵，稳定后逐帧验证全员位置和受阻人数。继续观察自由选点、掉头和更多军团同时行军时的拥堵。
- **接入复审（2026-12-17）**。以 `d76e1fe` 为基线，三轮处理 8 项 P1 和 6 项 P2。[逐项回归索引](ScenarioRefactor.md#十一模块接入复审与回归索引)记录原始触发条件与对应断言。新增 17 项 M2 和 1 项正式模式 PIE。UE 5.9 Win64 Development 宿主副本无头 M1 29 项、M2 167 项、M3 14 项，共 210/210 通过，包含第 1800 帧全量 GC。宿主 D3D12 离屏全量加两项交互测试，212/212 通过。在空白工程中，无头 M1 9 项、M2 87 项、M3 12 项，共 108/108 通过。D3D12 离屏全量加两项交互测试，110/110 通过。正式模式验证实际玩家视点和投影拾取，沙盒验证抬升 4500 cm 后的镜头焦点，均使用原地图的 PIE 副本。
- **补充验收**。两个工程的四个自动化队列均以 0 退出，发现用例后未记录警告或错误。无头启动前仍有既有的 13 条 `Condition failed` 和 AI Assistant 浏览器初始化错误。另用 `-game` 直接加载 01 并覆盖为正式模式，两个工程中 ViewTarget 与控制器 Pawn 均为同一 `WSFBattlePawn`。未配置默认输入类的空白工程仍会记录两条 Enhanced Input 初始化错误，命令行临时指定宿主的两个默认输入类后不再出现。未修改项目配置，详见[接入指南](Examples.md#用现有能力搭建战术场景)。本轮未进行打包、长时间人工试玩或性能定标。
- **本轮接口变化**。重新启动后使用 `GetPrimarySquad` 或 `GetSquadByNumber` 获取本局句柄。运行中读取 `GetActivePreset`。托管战局一律通过世界子系统推进，暂停单步使用 `StepPausedBattle`。原生独立仿真可以直接调用 `StepFixedTick`。既有十一个模块的依赖方向不变，未新建地图或修改范例资产。
- **十一模块首次迁移验收（2026-12-17）**。宿主及无宿主代码的空白 UE 5.9 工程分别以 Win64 Development 编译通过。宿主使用 `-NullRHI -WSFTestGC` 回归 M1 29 项、M2 150 项、M3 14 项，193/193 通过，第 1800 帧强制 GC 通过。宿主 D3D12 离屏复验 BattleView、CampaignView、Editor、Scenario、布阵、M3 及 PIE，73/73 通过。空白工程无头回归 91/91（M1 9 项、M2 70 项、M3 12 项，包含本轮 21 项专项），另有 1 项 D3D12 离屏 PIE 通过。核对了输入、投影拾取、门与路线联动、F3、重试、正确的网格与实例数、超过四个兵种的翻页和到达后等待目标。派生副本另验证更换表行、坡度和第三扇门，原资产不变。
- **兼容与限制**。旧版宿主入口仍可直接启动战局。会话被宿主接管后，旧场景不能再推进或关闭新战局。已重存首关四个包，运行时不再引用旧专属类。无头进程在发现用例前仍有 13 条 `Condition failed` 和 AI Assistant 浏览器初始化失败，测试队列没有错误，退出码为 0。PIE 由自动化驱动，未进行长时间自由试玩或打包验证。
- **迁移前的 UE 5.9 验证**。本地 WarSimEditor Win64 Development 编译通过。独立空白工程中 1 项通用行军、5 项导航回归和 1 项离屏 PIE 交互测试全部通过。WarSim 独立副本以 `-NullRHI -WSFTestGC` 运行 M1 29 项、M2 137 项、M3 11 项，177/177 通过。以 `-RenderOffscreen` 运行 BattleView、CampaignView、Editor、通用行军、M3 和交互用例，56/56 通过。队列退出码均为 0。无头启动仍有 13 条 `Condition failed` 及 AI Assistant 浏览器初始化失败，均在发现用例之前。
- **后续入口**。保留直接打开各地图的默认行为，L-00 在后续集中接入。

### 0.3.0 首批代理资产与实战入口（2026-12-16）

- **直接运行**。在工程根目录执行 `python Tools/Art/preview.py`。默认在新副本内编译并打开战前界面，按空格开战。加 `--auto` 可自动开战。详情见[操作及重建指南](Examples.md)。
- **交付范围**。4 兵种、1 名通用统领、独立坐骑、4 个技能、5 个地表配置、反应矩阵、战斗规则、建筑、植被和 5 种环境动画。插件共 76 个资产包、4 张地图。源工程保留 3 份 Blender 场景及 4 份 FBX。
- **边界**。战场可切换实战，其他三张地图为独立陈列。火焰与浓烟读取实际格子状态。演示使用平地与固定相机，不将布景转为战术障碍。原有 0.2.0 运行时接口、默认演示和本机引擎关联均未改动。
- **重建**。Blender 5.3.1 与 UE 5.9 Win64 Development 完整运行 [rebuild.py](../Tools/Art/rebuild.py)。六阶段各自返回 0 错误、0 警告，随后 M3 通过 6/6。两次独立生产的 27 份角色、场景、布局和元素 JSON 逐文件一致。
- **异机接手验证**。从 GitHub 重新拉取 `04ce742`，检查 Git 对象完整性。80 个 UE 包和 7 份美术源文件与工作区逐字节一致。使用远端归档运行 [preview.py](../Tools/Art/preview.py) 的 `--auto --capture`，在同一台机器的新目录完成编译、自动交战与四帧截图。未在家中实机运行。
- **回归**。远端归档副本以 `-NullRHI -WSFTestGC` 运行 M1 29 项、M2 136 项、M3 6 项，171/171 成功，队列退出码 0。再以 `-RenderOffscreen` 复跑 BattleView、CampaignView、Editor 与 M3，49/49 成功，队列退出码 0。启动阶段仍记录 13 条 `Condition failed` 和 AI Assistant 浏览器初始化失败，均早于测试发现。缺失挂载点的两条警告来自故意构造的失效引用。
- **按新要求复核**。`L_Battle` 的 Live 模式已有交互，待补对照重试和反馈复现。直接打开的陈列战场及 `L_Campaign`、`L_City`、`L_Elements` 均未通过交互验收。既有 171 项回归覆盖原有功能，不代表这些关卡已经通过人工操作验收。
- **其他待验收项**。跨架构重放、打包平台和性能基线仍需独立验收。当前不据同机并行应用下的帧耗时倒推优化。

### 0.2.0 封板记录

1. 上一轮已在 PIE 观察 F3 流场、F5 夜战视野、寒潮后决堤及全军冲锋。同期其他游戏和后台节流影响采样，帧耗时不作性能基线。功能搭建阶段优先保证算法、内存使用与实现策略合理。
2. 本轮战略图改用 `GetNodes`、`GetEdges` 只读视图，删除 `FindNodeMutable`，更新经 `AddOrUpdateNode`、`AddOrUpdateEdge` 或 `SetNodeOwner` 完成。存档字段名保持不变。当前运行中的编辑器未加载本轮修改，后续 PIE 前需重新编译并启动。
3. 2026-12-16，`WSFSpatial` 与 `WSFCore` 采用相同封板约定，详见 [架构总蓝图 §3.1](Architecture.md)。跨架构重放与实机性能继续跟踪。
4. `WSFEnvironment` 封板前 6 组问题已修复并纳入正式测试。验收覆盖插件纯净度与确定性静态审计、同种子重放、长局强制 GC 及环境专项回归。后续 PIE 重点观察雾天视距、名牌、固定光源与水火反应，跨架构重放仍待独立平台验证。
5. 2026-12-16，`WSFEnvironment` 正式封板，遵循 [架构总蓝图 §3.2](Architecture.md)。
6. 2026-12-16，`WSFUnit` 正式封板，遵循 [架构总蓝图 §3.3](Architecture.md)。
7. 2026-12-16，`WSFBattle` 正式封板，遵循 [架构总蓝图 §3.4](Architecture.md)。三轮修复和封板前 6 组问题均已完成回归验收。

### CampaignView 阶段 F 往返验收（2026-12-16）

- 独立空关卡将游戏模式覆盖为 `WSFDemoCampaignGameMode`，保留原单局 Demo 默认入口。五座据点、两支军团，每三秒推进一个时段。蓝色为己方，红色为对方，灰色为中立。
- WASD 平移、滚轮缩放、空格暂停。左键选军，右键点据点行军。左键点击己方据点轮选驻军后进入内政。Tab 切换农田与工坊，R 旋转，左键建造，右键拆除，退格键返回。F6 覆盖样例槽 `WarSim_Campaign_Demo`，F7 读档。
- 接敌后自动切换到单局战场，1 冲锋、2 结阵、3 切换四倍速。战略时钟与消耗冻结，战报回写后恢复。正式测试直接驱动独立游戏世界的战场子系统至结算，不触碰本机存档。
- 在独立副本用 D3D12 离屏运行，临时调整双方站位和时段以提前接敌。检查地图、旋转建造、战场与战后回图四张截图。修复切入时动态网格查询全局顶点色覆盖导致的崩溃，地表与水面直接持有材质。补充 `TerrainRestart` 回归。临时截图驱动未纳入源码。
- 全量回归启用十模块加载检查、六个仿真模块确定性审计和长局强制 GC。下文的初审缺口与旧测试数量保留为历史记录。

### CampaignView 与插件整体初审（2026-12-16）

- 战略表现初审时仅注册模块与日志，沿用引擎默认生命周期。移除未使用的 UI、输入和仿真模块依赖，保留宿主设置需要的 CommonUI 插件启用项。
- 在宿主 M1 纯净度与确定性审计中增加启动检查。编辑器环境验证全部 10 个模块已经加载，不主动加载缺失模块。继续逐模块检查头文件、实现文件覆盖和六个仿真模块的确定性约束。
- 本轮审查覆盖现有插件代码。本节为初审记录，阶段 F 进展见下方。各模块的正式封板状态沿用制作人已有决定。

### Campaign 阶段 F 仿真验收（2026-12-16）

- 已接通战略日历、可暂停和变速的时段推进、有向加权行军、同路截击、友方粮道、自主目标选择、城建施工与邻接增产。按时段输出实际道路轨迹供视图插值。
- 遭遇冻结后调用 `PrepareBattle` 生成正式入战上下文。使用当前序列号与战报调用 `ResolveBattle`，按逐队人数守恒校验后回写幸存者、撤退、武将经验和剩余行程。阵营分组禁止跨世代混用。
- 内存存档包含版本、长度与 CRC。版本 2 使用定序属性流，变更反射字段类型、顺序或嵌套布局时需升级版本。64 城基准包含 61 个 16 × 16 网格与 3 个 6 × 4 网格，独立副本单次记录 98,904 字节，写入 5.083 ms，读取 4.901 ms。未包含磁盘耗时。
- 当前策略采用每城单施工队、每期最近可达友方仓库补给、断粮默认半速、战后可配置升级经验。无安全撤退据点的败军解散。战略视图、宿主演示及战局往返联调由 CampaignView 阶段完成。

### Campaign 初始代码审查（2026-12-16）

- 移除未使用的 Engine、GameplayTags、Environment 和 Unit 直接依赖。战略层只公开 Core、CoreUObject、WSFCore 与 WSFSpatial。
- 编译期检查句柄宽度与显式类型隔离。新增测试覆盖旧据点无法命中新世代、极值往返与集团军帧指纹。反射存档仍由 M1 句柄测试覆盖。
- 初审时仅有类型与模块入口，后续实现见上方阶段 F 仿真验收。

### Editor E1 资产注册与配表校验（2026-12-16）

- 内容浏览器的“WSF 战场配置”分类提供战场技能和战斗规则创建入口。规则沿用数据资产详情面板，技能进入独立编辑器。
- 在内容浏览器中选择技能、战斗规则、武将表、兵种表或对应表现资产，打开“工具 → WSF 配表校验台”，点击“校验选中资产”。双击问题打开来源资产，按行名、字段或轨道下标定位。校验不会写回或排序。
- 原生数据校验与校验台共享单资产检查。空技能槽和未配置的可选表现允许保留，已填引用断链报错。时间窗包含首尾帧，普通越界键提示运行时跳过，非有限时间报错。
- 同选规则与技能或武将表时，逐套检查阶段兼容性。某套规则不兼容只警告，技能自身没有可施放阶段则报错。
- UE 5.9 独立副本编译和 143 项无头回归通过，含 10 项 Editor 专项。批量加载时临时持有根资产和间接技能，面板只保留诊断路径。校验台测试覆盖菜单与页签注册、结果刷新和路径保留，双击跳转与实际布局尚未做有渲染的交互验收。

### Editor E2 至 E4 技能编辑器（2026-12-16）

- 双击战场技能进入独立编辑器。点击轨道定位，选择关键帧后拖动改时；也可以只点顶部标尺或输入秒数设定目标位置，再移动或复制。重复点击重叠的键切换选择，使用“同刻提前”和“同刻延后”改变执行顺序。支持撤销、重做与删除。
- 视口提供播放、暂停、逐帧、循环、倍速、目标距离与重置镜头。可选动画蒙太奇，预览网格和选择只在当前会话有效。红色键表示时间异常，允许移动或删除。
- 勾选“战场试演”后观察实际单位位置、生命、地形形变、元素和风场。使用固定测试阵容、免耗副本及原生轨道，不执行宿主自定义载荷。
- UE 5.9 Win64 Development 验收通过 152 项，其中 Editor 专项 18 项。使用 `-RenderOffscreen -WSFCaptureSkill` 跑 Editor 专项并检查真实工具截图，修正镜头左右、时间刻度和详情默认展开。截图用例不依赖具体角色内容，未使用项目角色蒙太奇验收骨骼姿态。

### BattleView 混合表现补验（2026-12-16）

- 兵种行名决定顶点动画实例批次，武将句柄绑定独立骨骼角色。保留原有几何回退、视野裁剪、弹道与军旗。绑定、材质通道和资源边界见架构 §3.5。
- UE 5.9 Win64 Development 全部 165 项无头回归通过。另以 `-RenderOffscreen` 复跑 BattleView 21 项、CampaignView 4 项、Editor 18 项，43 项均成功。两条缺失挂载点警告来自 `BrokenReferences` 的故意失效输入。
- 引擎基础网格及骨骼立方体用于验证实例通道和角色生命周期。0.2.0 封板时尚无对应的项目角色动画与 VAT 美术资源。0.3.0 通过 M3 与实战演示补充验证。

### BattleView 封板前综合验收（2026-12-16）

- 控制器退场释放瞄准请求，玩家瞄准与施法均核对己方阵营。重开时先停用旧地面碰撞，在新网格就绪前使用新局高度场拾取。
- 以格间对角线中点偏差 10 cm 为细分阈值，最多三档。地面和水面共享剖分，外边保持完整，平地不增加顶点。细分设有上限，极端高差下不保证任意位置误差都低于阈值。
- UE 5.9 独立副本编译及 133 项无头回归通过。隔离 PIE 复测控制器销毁、敌方瞄准和重开首帧。复制 Demo 基础高程，排除实体阻挡抬升，6,545 个格间中点射线全部命中，最大偏差 8.75 cm。地面顶点由 7,076 增至 7,390。未做有渲染的视觉验收。

### BattleView 两轮评审（2026-12-16，已修复并完成回归）

- 首轮修复战局重开、拾取失败、渐变水位、后端重置、主将火把、动作授时与镜头拖拽。第二轮修复格心高度、军旗视野、拾取范围、普通士兵火把、兵种外观、焦点优先级和调色板依赖。
- 地面与水面独立比较实际顶点高度，地面几何变化时同步更新拾取碰撞。按军团缓存标签分类，实例扩容时以数组视图更新前缀并复用尾部缓冲。
- UE 5.9 无头 PIE 对照中，单格隆起 400 cm 的格心拾取高度由 100 cm 修正为 400 cm。敌军仅前排 8 人可见时，阵心军旗从 1 面降为 0 面。孤立持火士兵、重步兵、首次聚焦和战场平移均已复测。
- 格心与边界沿用 Spatial 高度样本，格间三角面为双线性曲面的近似。后续可在有渲染的 PIE 中观察坡面与水岸衔接、夜间照明和镜头操作。

### Sandbox 首轮评审（2026-12-16，已修复）

独立副本通过临时 UE 世界调用实际 Slate 按钮回调，复现前四项。后两项为 HUD 与仿真代码对照结果，尚未在 PIE 验证画面。临时诊断不计入正式基线。

| 优先级 | 现象 | 建议验收条件 |
|---|---|---|
| P1 | 结算后点击决堤，干地水深仍从 0 变为 240 cm。 | 结算后禁用修改战局的按钮，回调也校验阶段，保留只读调试和重开。 |
| P1 | 寒潮把 5、40、300 cm 三种水深全部冻结。 | 复用 `CanFreezeDepth` 和当前水文配置，校验上下界、深水通行及水文开关。 |
| P1 | 两处远隔的堤坝被合成一个矩形，中央干地水深变为 210 cm。 | 按独立堤段处理破障与涌水，不影响两坝之间的无关地物。 |
| P1 | 驻定抗冲加号在军令冷却剩 3 秒时将冲锋改为固守，并将溃退阈值从 15 改成 12、侧翼震慑从 1.50 改成 1.35。 | 调参不代发军令，拆分或明确显示联动参数。未传入规则覆盖的会话已复现调参跨局保留，需明确重置策略。 |
| P1 | 武将名牌仅在夜间检查可见性，白昼浓雾下可能暴露隐藏敌将。 | 普通名牌与模型共用可见性规则，独立于开发透视层。 |
| P2 | 技能预览忽略局部偏移，短射程和自身技能可能跟随光标，圆形判定被放大到至少 120 cm。 | 预览与执行统一施法锚点、朝向、有效关键帧、偏移与尺寸。 |

### Sandbox 第二轮评审（2026-12-16，已修复）

UE 5.9 独立副本完成 107 项无头回归，包含上方 8 项沙盒专项。新增用例在临时游戏世界中检查实际 Slate 回调、仿真结果及绘制所用的数据。

- 关闭元素演算后切换暴雨保留现有地表，点火按实际结果反馈。世界子系统按会话复制传入的规则，未传入时由仿真创建本局默认值。
- 战报单列被俘人数，顶部人数与兵力条在结算后使用存留人数。双方溃败与超时分别提示，追击按玩家胜负显示，隐藏常规军令面板。
- F3 使用选中军团的移动体和流场。红色表示禁行，紫色表示可站立但无法到达当前目标，绿色标记可达斜坡。
- F4 以军团在场成员的平均基础攻击距离画圈。紫线沿单兵当前目标方向显示额外射程，与战斗索敌共用相对高差和风向计算。

### Sandbox 封板前综合验收（2026-12-16）

六项问题已修复。UE 5.9 Win64 Development 独立副本编译通过，M1 共 20 项、M2 共 93 项全部成功，其中沙盒专项 14 项。已覆盖确定性审计、同种子输入重放、1600 人场景及第 1800 帧全量 GC。

- 进入追击等新阶段时立即取消技能瞄准，武将失去施法资格时逐帧撤销瞄准。退出手动减速后恢复常规倍率，暂停状态独立保留。
- Battle 修正远程候选筛选与目标保留。两张整体高度相差 400 厘米的地图中，双方距离 1200 厘米，查询射程均为 1300 厘米，实际索敌与冷却期目标保留均通过。
- F3 在流场失效时隐藏旧路径并提示待刷新。战前和战中按钮实时读取技能名称，昼夜公告使用天气修正后的视野。
- 独立副本以无头 PIE 启动 Demo，验证 1604 个单位、HUD 与抽屉初始状态、五个调试层开关、四倍速恢复、瞄准和重开。临时 PIE 检查未计入正式用例，已清理。实际画面的色标、名牌遮挡和预览贴地效果仍需目视检查。

### Battle 封板前综合评审（2026-12-16，已修复并完成回归）

UE 5.9 独立副本编译及 99 项无头回归通过，含确定性静态审计、同种子输入重放、1600 人 Demo 及第 1800 帧全量 GC。新增测试见第 94 至 99 项。已封板模块未修改。本轮未做 PIE，后续可观察新阵距和鸣金撤出的视觉衔接。

| 验收项 | 实现与回归结果 |
|---|---|
| 鸣金收兵 | 两侧 75 人队均可分批撤出。已撤出者不再参与推挤、攻击或俘获，改令不回流，结算计入生还。 |
| 隐蔽目标 | 军团、武将和流场共享可见性。镜像暗处目标不会改变行军方向，重获视野后恢复锁定，再次隐蔽时清除流场目标。 |
| 世界子系统计时 | 正式时钟只记录实际执行的步数。首步顿帧和首步结算均不预扣后续帧，跨过顿帧尾部的真实时间可继续推进和插值。 |
| Demo 布阵 | 每侧保留 800 名士兵和 2 名武将。调整预设队列，初始重叠从 758 对降到 0 对，由空间哈希诊断和环境布置后独立逐对检查共同验证。 |
| 队内净空 | 增援、部署与变阵均校验实际槽距，失败不占用动态编号或写入候选状态。 |
| 光照 | 战前位置提交后同步视野，持炬者离开的旧点立即熄灭，新点立即照亮。 |

### Battle 第三轮评审（2026-12-16，已修复并完成回归）

对应正式回归见第 89 至 93 项。默认 AI 以军团为可见性单位，沿用战场的可见标记。

| 优先级 | 修复前的问题 | 已验证的规则 |
|---|---|---|
| P1 | 残血目标的溢出伤害可使双方怒气回满。 | 普通攻击和碰撞按实际扣血折算怒气，保留武将固定加成。 |
| P1 | 破冰误伤友军仍奖励击杀与进攻怒气。 | 落水影响双方，友军受伤只产生受击怒气。 |
| P1 | 30 Hz 下两秒技能延迟到第 61 帧结束。 | 用连续逻辑步数求时间，第 60 帧按顺序执行末尾键并退出。 |
| P2 | 短射程技能选敌距离被放大到 320 cm。 | 有限射程按实际距离选点，零射程按自身判定区选敌，范围外不消耗次数或冷却。 |
| P2 | 隐蔽军团的位置和人数影响军令。 | 前线距离和兵力比只统计可见敌队，完全失去视野时保持当前军令。冷却期间跳过军团间距离计算。 |

技能士气冲击的覆盖率当前下限为 25%，例如百人队只命中一人仍承受四分之一的震慑。该下限属于玩法取舍，暂予保留。

### Battle 第二轮评审（2026-12-16，已修复并完成回归）

下表记录修复前的复现条件。对应的正式回归见第 83 至 88 项。1600 人 Demo 保留原始布阵，验证首队原地变阵受阻时状态不变，移至空地后可展开锋矢阵。

| 优先级 | 复现结果 | 验收条件 |
|---|---|---|
| P1 | 薄墙两侧单位初始 X 为 -30 和 30，给左侧注入 1550 cm/s 的击退速度。左侧被裁到 -18，右侧却移至 39.38。 | 在参与推挤和冲击结算前先裁剪不可达位移，推挤后仍检查净空，隔墙对照组不受影响。 |
| P1 | 仅保留原地为干地，周围水深 300 cm。直接更新水深后立即造障，逃逸落点进入深水；手动刷新风险代价后能正确拒绝放置。 | 逃逸规划和出口验收共用当前地形与水文代价，无出口时不改变几何及单位。 |
| P1 | 三人横列贴场边部署成功，前两个圆心间距为 0。 | 优先整体平移阵型，无法容纳时整队拒绝，不逐兵夹到同一点。 |
| P1 | 向另一支同阵营小队的原位置部署成功，对应槽位圆心间距为 0。 | 校验其他存活单位的占位，忽略本队迁移前的旧位置。检查变阵和增援入口。 |
| P2 | 薄墙隔开武将和敌兵，局部交互查询为假，包围数仍为 1，速度倍率降至 0.8917。 | 包围与俘获判定检查实际可接触性，覆盖墙体和高差。 |
| P2 | 单兵切换疏阵后相对锚点横移 -23.925 cm。 | 变阵按存活编制重算槽位和重心，单兵偏移为零，不完整末排不引入整体漂移。 |

### Battle 首轮评审（2026-12-16，已修复并完成回归）

- 初始化先校验双方阵营、参战归属和显式小队句柄。环境预览允许无阵营的空场景，但不能直接开战。
- 动态增援仅在战前部署和正式交战阶段开放。按实际兵种半径、坡度、地表及水文禁行条件检查全部槽位，通过后才写入小队、单位并消耗编号和随机流。初始关卡快照仍沿用原布阵方式。
- 结算新增 `EWSFBattleEndReason`，保留旧的超时标志。终局拒绝增援与场景变更指令。AI 的连续施法限制只检查己方活动技能。
- UE 5.9 Win64 Development 独立副本编译通过，82 项正式回归通过，包括 1600 人 Demo 和第 1800 帧全量 GC。

### Unit 第二轮评审（2026-12-16，已修复并完成回归）

原有 64 项基线未覆盖下表中的场景。第二轮新增 12 项正式回归，包含 8 项问题复现、装备覆盖、动画事件、自定义载荷和施放中热改快照。原有与新增回归均已通过。见 [架构总蓝图 §3.3](Architecture.md)。

| 优先级 | 修复前实测现象 | 修复和回归范围 |
|---|---|---|
| P1 | 第一名武将显式使用 ID 2，第二名未填 ID，两人入战后均为 2。按第二人的 ID 施放，第一人的法力从 100 降到 70，第二人仍为 100。 | 预留所有显式句柄再分配缺省 ID，明确拒绝重复显式句柄。覆盖跨阵营、世代及输入顺序。 |
| P1 | 逆序填写武力 76 和统率 88，武将行导入回调未报错，入战两者都变成 0。 | 在 Unit 导表及运行时建表入口保证属性按标签有序且唯一，校验非法标签和重复项，保持 Core 的二分查询契约。 |
| P1 | 显式配置护甲 0、攻击 1、移速 0，入战变成 18、52、420。 | 区分属性缺省和显式值，只有缺省时使用推导公式。覆盖修饰器将有效值降至零的情形。 |
| P1 | 两个同刻改风技能依次设置 0.2 和 0.8，结果为 0.8。提前插入一条无效果且更早结束的时间轴，结果变为 0.2。 | 活动时间轴保序移除，同刻跨技能冲突按施放顺序裁决。 |
| P2 | 环境轨按 0.08 秒、0.02 秒逆序写入，战前快进风力为 0.2，战中按 30Hz 推进为 0.8。 | 在资产或运行时快照入口统一稳定排序，不依赖宿主手动调用排序函数。 |
| P2 | 关键帧时间为 NaN，技能仍施放并扣掉 30 法力，进入 10 秒冷却。 | 校验各轨时间及数值，非有限值在扣费前拒绝。保留对普通越界时间的既有裁剪语义。 |
| P2 | 战前类别白名单仅允许军师技，空类别被规则接口拒绝，但实际能施放。 | 有白名单时拒绝空类别，统一战斗与沙盒的阶段和类别判断。 |
| P2 | 武将半径和质量均填入合法最小值 1，入战变为 25 和 50。 | 统一武将配表、导航和入战的参数边界，避免合法值被静默替换。 |

功能衔接已完成。宿主可注入装备映射，世界子系统可解析已注册主资产。动画事件通过 BattleView 后端消费，默认实例网格按速率前倾。扩展载荷通过显式处理器派发，未注册类型报告并跳过。自动化覆盖逻辑事件，不替代 PIE 观感检查。

### Unit 首轮评审（2026-12-16，8 项已修复，继续评审）

修复前 56 项基线未覆盖下列问题。现已新增 8 项正式回归，UE 5.9 Win64 Development 独立副本通过 M1 共 20 项、M2 共 44 项，包含第 1800 帧强制 GC。

- 武将入战快照读取 `FWSFBattleInitContext::CampaignTick`，由战略层传入累计时段数，独立战斗默认 0。已写入旧档时遗漏的字段无法从空数据恢复。
- 技能空槽和无效引用保留原下标。同一武将重复装备同一技能资产时共享冷却和单局次数。时间轴有效区间为闭区间 `[0, TotalDuration]`。
- 兵种导表和入战共用数值边界。夜视半径为 0 时关闭自身夜视，外部照明仍可提供视野。

| 优先级 | 修复前的复现结果 | 回归验收条件 |
|---|---|---|
| P1 | 按项目现有 `ArIsSaveGame` 路径序列化武将实例。7 级、234 经验、36 体力、1 个修饰器，读回为 1 级、0 经验、100 体力、0 个修饰器，归档未报错。 | 完整往返武将身份、归属、成长、修饰器和装备技能 ID，检查嵌套字段。 |
| P1 | 基础属性 30，附加 10 的修饰器在第 0 刻到期。Core 传入第 0 刻得 30，武将求值得 40。 | 明确大地图与战斗的计时来源，在求值和入战快照中过滤到期项，永久项保留。 |
| P1 | 初始技能为 A、空、B，运行时只剩 A、B。按原槽位 1 施放会命中 B。 | 保留固定槽位，覆盖空引用、加载失败、重复技能及其冷却和次数策略。 |
| P1 | 战前技能总时长 0.10 秒，0.50 秒的改风关键帧仍执行。 | 战前快进与战中末帧均不越过总时长，覆盖零时刻、恰好到期及越界关键帧。 |
| P2 | 32 个同一时间的关键帧排序后有 2 个改变位置。 | 各轨使用稳定排序，重复排序不改变同刻编排顺序。 |
| P2 | 宿主战前阶段标签在资产接口查询原生战前阶段得到拒绝，Battle 实际允许施放。 | 对齐阶段语义，区分阶段匹配与额外的类别、资源限制。 |
| P2 | 运行时注入 -12 法力消耗，施放后法力从 100 增至 112，上限为 100。 | 导入与运行时校验非法消耗；拒绝时不修改资源、冷却和次数。 |
| P2 | 兵种表允许质量 1、攻击间隔 0.10 秒、夜视半径 0、槽距 10，入战后分别变为 5、0.15 秒、100、25。 | 统一编辑器、导表和运行时边界，明确零夜视含义，验证合法边界值不被静默改写。 |

首轮遗留的装备与技能轨道接入已在第二轮完成。

### Environment 封板记录（2026-12-16，制作人已确认）

最终验收使用 UE 5.9 Win64 Development 独立副本，136 个源码文件与工作区哈希一致。M1 18 项、M2 38 项全部通过，其中 Environment 专项 20 项。测试队列运行期间无错误，退出码为 0。启动阶段出现 13 条 `Condition failed` 及 AI Assistant 无法创建浏览器窗口的记录，修复前日志中也存在，发生在发现测试之前，根因未定位。

下表为修复前临时诊断发现的跨模块问题。已将场景转为正式回归，修复后完整基线为 56 项。

| 优先级 | 修复前实测现象 | 验收条件 |
|---|---|---|
| P1 | 深水线设为 100 cm，水深 110 cm 时环境代价为 -1，Battle 地面查询却允许通过。施加烟幕后代价变成 10.9167。 | 水文、导航、部署及地面判定使用同一通行配置。覆盖非默认深水线、涉水倍率和无关元素刷新。 |
| P1 | 用真实铺油技能命中浅滩，配置宿主标签 `WarSim.Element.Oil` 不触发反应，换为插件原生标签才触发。 | 匹配时保留原始输入标签，宿主精确规则优先，未命中再回退至内置类型。验证反应和即时事件只触发一次。 |
| P2 | 反应规则明确要求遮蔽 5 刻，泥沼结果在首刻后丢失遮蔽，火焰结果从未阻断视线，火油结果保持遮蔽。 | 显式烟幕与地表元素独立计时。普通火光仍不遮挡视线。分别验证施加、持续、过期和清除。 |

矩阵点火不覆盖水文规则，超过灭火线时即时转为蒸汽。直接调用 `ApplyReaction` 时传入 `GetElementalStepParams()` 获取的完整参数。按索引写入前需先初始化图层，越界写入不再隐式扩容。水文子步数在运行时限制到 0 至 16。详见 [架构总蓝图 §3.2](Architecture.md)。

### Environment 第二轮评审（2026-12-16，已修复并通过回归）

UE 5.9 独立副本临时诊断记录如下。诊断只采集现象，未纳入正式回归。水量对照使用 8 格等高水域和一格岸壁，推进 300 个环境步后，水深总和由 100 cm 变为 99.99998474 cm，墙后水深为 0。

| 优先级 | 修复前独立副本实测 | 修复与回归 |
|---|---|---|
| P1 | 反应矩阵在 200 cm 深水生成冰面，超过 140 cm 的结冰上限，严寒下一步后仍冻结。 | 自然结冰、矩阵、技能回退共用浅水判定，覆盖上限两侧与等值。 |
| P1 | 35 cm 冰面执行破冰，落水阈值为 40 cm 时仍保留冰面。 | 分离冰面清除和落水风险上报。无风险格时也要刷新冰面和通行状态，统一阈值等号。 |
| P1 | 夜间静止场景通过环境接口开启固定光源，下一逻辑帧直接查询为亮，缓存为暗。 | 记录固定光源变更，在可见性刷新时消费。验证开启、关闭、重复写入。 |
| P2 | 关闭天气后施放借东风，风力仍由 0.25 升至 1.0。 | 风向与天气技能共用天气开关，保留显式沙盒调试能力。 |
| P2 | 子夜从湿度 0.90 切至严寒，原生标签得到湿度 0.25、视野 0.40，宿主同义标签得到 0.90、1.00。 | 同义标签复用原生转换规则，保留原标签，覆盖暴雨与严寒双向切换。 |
| P2 | 矩阵明确关闭燃尽焦土，结果火焰一刻后仍留下焦土。 | 保留普通火焰的默认焦土行为，矩阵生成的火焰按规则决定燃尽结果。 |

矩阵即时伤害与士气冲击由 Environment 生成格级事件，Battle 按单位当前位置和初始编制结算。白昼基础视距默认 3000 cm，可通过规则资产调整，浓雾默认 1500 cm，晴天保留全场视野。详见 [架构总蓝图 §3.2](Architecture.md)。

### Environment 首轮评审（2026-12-16，以下 6 组已修复并通过回归）

| 优先级 | 原问题 | 回归场景 |
|---|---|---|
| P1 | 水文增量和待点火缓冲在尺寸变化时可能保留旧前缀 | 不重新预分配，复用求解器从两格切换到三格及一格。新场地全干、无火，首步应保持原状。 |
| P1 | 深水通行状态跨阈值、烟雾或火油到期时可能漏报导航变化 | 等高两格初始水深 119.99、120.03 cm，默认四子步后检查禁行标记和拓扑通知。另测烟雾、火油到期后代价恢复。 |
| P1 | 仅产生遮蔽且无结果元素的反应缺少消散计时 | 对空地配置限时遮蔽，分别经元素与技能入口触发，到期后视线恢复。 |
| P2 | 火势传播读到同一步已衰减的邻格火油 | 不可燃地表上放置剩余一刻的火油与相邻火源，镜像位置和强顺风，验证点火结果与随机流消耗一致。 |
| P2 | 即时点火与周期演算的灭火阈值、蒸汽时长不一致 | 设阈值 40 cm、蒸汽 7 刻，分别在 30 和 50 cm 水深验证两个入口。 |
| P2 | 场外矩形仅接触边界也会写入边缘格 | 水坝和水工墙分别覆盖四边外切、部分相交、场内单点与反向坐标。 |

---

## 4. 模块打磨进度（第 3 ~ 6 站）

- **第 3 站（已封板）**：`WSFUnit`（兵种物理质量与克制参数、武将成长修饰器、技能时间轴、CSV/JSON 导表与校验管线）
- **第 4 站（已封板）**：`WSFBattle` + `WSFSandbox`（结合 `F1~F5` 深度打磨阵型弹性、骑枪冲锋碰撞手感、3D 弹道散布、士气博弈曲线与多样化性格敌将 AI）
- **第 5 站（已封板）**：`WSFBattleView` & `WSFEditor`（升级 VAT+ISM 士兵与 `ACharacter` 武将混合渲染后端；开发 `FAssetEditorToolkit` 3D 技能多轨时间轴编辑器）
- **第 6 站（已封板）**：`WSFCampaign` & `WSFCampaignView`（点线战略大地图行军/粮道/时辰推进、2D 城建内政闭环、大地图切入单局战场数据桥接与毫秒级存读档）
