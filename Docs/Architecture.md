# WarSimFramework (WSF) 系列单机 SLG 通用底座插件架构设计方案（0.3.0 封板基线）

> 2026-12-27，WarSimFramework 0.3.0 的 11 个模块与 00～10 范例正式功能封板。沿用 0.2.0 的变更规则，交付范围与例外见[封板验收](ReleaseCandidate.md)。冻结模块职责、公开接口和数据契约。缺陷修复和必要优化须补充对应测试并通过全量回归，架构及兼容性变更须单独评审。

## WarSim 宿主战役 · P2 已于 2026-12-27 封板

[两关连征](ContinuousCampaign.md)属于宿主产品切片，游戏入口为 `/Game/Campaign/L_TwoPasses`。插件内 00～10 继续独立运行。宿主战略地图复用已封板的战略入口与独立遭遇世界。原战略模拟器持有唯一正式进度，军情面板只在战略地图出现，读取战损、等级和粮食，使用受限时段的临时副本预测首次遭遇。预测不提交军令或战报到正式进度。升级阈值在宿主开局配置，战报仍由战略模拟器校验。独立游戏在开发构建中通过正式剧本入口采样千人战，不改变插件公开契约。

## 0.3.0 范例与生产管线

### R0～R5 运行契约与兼容性

沿用现有 11 个模块。以下变更纳入 0.3.0 封板基线，保留旧调用入口。分段验收和跨宿主记录见[重构验收](Examples/RefactorStages.txt)。

- **R0 同图重开**　已有战局时，[场景](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFBattleScenario.cpp)先在临时仿真中验证整套部署。重叠、越界等预检失败保留原会话、暂停与表现。只有编制调整才允许在原位置附近尝试平移。该保护范围止于部署预检，未承诺接管后表现资源创建失败可自动复原。
- **R1 结算通知**　[世界子系统](../Plugins/WarSimFramework/Source/WSFBattle/Private/WSFBattleWorldSubsystem.cpp)进入自然结算时冻结战报。阶段与末步回调不能同步换局，结束请求按原会话延后。完成事件交付一次，监听器可在此时开新局。主动提前取消仍无战报。战略遭遇到战术会话的映射及跨世界回写见 [S7](ScenarioRefactor.md)。
- **R2 能力与物理**　[标签解析](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleSimulationInternal.h)区分原生层级和兼容用的精确叶名。旧表若靠名称片段获得效果，须改用受支持的标签或显式字段。初次装配和增援时解析军团物理特征，运行中改表需重新装配。骑乘属性与冲锋授权分别判断。
- **R3 冷却**　[计时实现](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleSimulation.cpp)保留秒数接口和步内执行顺序。标准 30 Hz 下，普攻、技能、硬直和军令按起始时长减去已过整数步数除以 30，首个达到时长的逻辑步归零。非标准步长按实际秒数推进。独立步进拒绝非正数、非有限数和超过 60 秒的单次输入。冷却余量参与校验，跨版本复演应重新记录指纹。
- **R4 导航与索引**　[空间索引](../Plugins/WarSimFramework/Source/WSFSpatial/Public/SpatialHash/WSFSpatialHash2D.h)新增活动掩码入口，保留原单位下标和遍历顺序。[在线批量寻路](../Plugins/WarSimFramework/Source/WSFSpatial/Public/Navigation/WSFTacticalPathfinder25D.h)按原顺序接收依赖前次结果的请求。同一批只借用只读地形、障碍和代价视图，阶段、通行组或半径变化时开始新批。仅可见性变化时复核目标，实际地形与通行代价变化仍触发失效。
- **R5 表现与调试**　仿真提供只读可见性修订号，刷新视野时推进。内置群体渲染按受管仿真快照分别缓存成员与军旗可见性。沙盒使用会话、逻辑步、场景修订和观察目标区分读数，徽标还依赖地形与视口投影。采样字段仅在开发自动化构建中启用，计时不参与战斗决策。

**2026-12-21 · 军团战术。** [军团感知与接战](SquadEngagement.md)沿用 WSFBattle 内的编组、战术阶段、武器和运动系统。军令限定移动权限，军团根据成员报告选择主敌、接战距离和阵心，阶段规定动作许可，成员在许可内完成避障、自卫、分援和具体出手。指挥编组可共享领袖、行军和掩护请求，军团分别保存主敌、阵位及分工。阵营情报用于行军引导，目视、弹道和局部可交互性独立复核。

- 战术采样复用成员邻域查询。普通步每三帧更新一次，换令、授权变化和伤亡可提前刷新。只按本轮收到报告的军团和独立武将归并，禁止用远方阵心替代射手的视线。暂停刷新不累计行程和阶段时长。
- 行为配置补充感知、接战和理想距离带，使用厘米和有效武器区间比例。读取旧资产时采用默认值。军团观测经战术状态供运行时及调试器读取，出手权仍由能力、阶段、武器、朝向和战斗规则共同决定。兵种表无需按对手建立特判。

### 交互验证关卡的交付边界（2026-12-17）

所有验证展示关卡均在 `Plugins/WarSimFramework` 内实现。详见[逐关策划与验收](ExampleLevels.md)。每关应能在只安装该插件的空白 UE 5.9 工程中直接 PIE，允许使用者主动改变条件、检查结果和复现问题。目录入口、场景调度、GameMode、输入、镜头、UI、剧本、资源和对应验证用例均归插件管理。不得依赖宿主代码、内容、项目设置或外部启动工具。

关卡负责组织操作和呈现反馈，正式模块负责规则及计算，调试能力复用 WSFSandbox。运行时不得依赖 WSFEditor，底层模块不得反向依赖范例。发现通用缺陷或能力不足时允许迭代所属模块，补充回归并在发现问题的关卡复验。0.2.0 是兼容性基线，涉及架构及公开契约的变更按原有约定单独评审。2026-12-17 经评审确定采用十一模块方案。已有功能的关卡搭建使用编辑器、配置资产和蓝图，禁止要求为单张地图新增 C++、Editor 分支或宿主逻辑。详见[场景接入整改计划](ScenarioRefactor.md)。

#### 会战中的军令、前线与重整（2026-12-24）

- [军令](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleSimulation.cpp)按阵营记录是否成功受理过显式指令。冷却归零不撤销命令，重开清除。初始的默认推进枚举仍允许编组执行原有待命策略。显式推进或猛进时，[战术仲裁](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFTacticalOrders.cpp)允许具备移动能力且有移动纪律的队伍在接敌前行进。领队使用阵心到前导点的方向，不把阵心的目标位置当成个人槽位。守点、贴身威胁、回避、强制行军和接战后的重整仍分别裁决。
- [前线与导航](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleKinematicsSystem.cpp)以可见战团为先。正战有未溃战团可见时，溃军不再吸引全军流场。追击阶段重新纳入溃军。个人近战仍可处理贴身敌人。[默认指挥](../Plugins/WarSimFramework/Source/WSFBattle/Private/AI/WSFBattleAIDirector.cpp)排除已溃双方的兵力，失去迂回条件时改令。未发现有效战线则不据隐藏信息改令。
- 独立军团减员后，阵心与槽位均以幸存者为基准。原槽位减去存活成员的平均槽位，保持相对位置，避免只剩后排时产生反向漂移。仅对减员且未溃的独立军团做线性求和，不新增邻域搜索。编组继续使用自己的领袖、战斗锚点和归槽规则。
- 溃退军团的自然恢复上限为满士气乘以幸存编制比例。已有士气不因上限下调而扣减，重整仍须达到原有士气与人数门槛。此调整作用于所有战场，未改变原有结算顺序与超时平局规则。旧版军令复演须按当前行为重新核对结果和指纹。

#### 交互入口与跨图配置（2026-12-23）

[实验目录](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/WSFExperimentDirectory.h)是可摆放的沙盒对象。每项只软引用一张地图，配置说明、默认种子与可用的开局组合。[布局](../Tools/Art/showcase_layout.py)经[地图生成器](../Plugins/WarSimFramework/Source/WSFEditor/Private/Examples/WSFExampleMaps.cpp)导入，编辑器私有依赖 UE 的 `JsonUtilities`。导入器通过 `settingsActor` 和可编辑的 `Settings` 结构装配配置，无需链接沙盒或按关卡名分支。

- [会话与切图](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/WSFExperimentDirectory.cpp)限定在本地单机。游戏实例只保存目录包名、各目标地图的配置草稿及一次性请求。路径移除 PIE 前缀后按完整包名核对。切换世界即消费请求，直接启动不注入条件。
- [切图前置校验](../Plugins/WarSimFramework/Source/WSFScenario/Internal/WSFMapPackage.h)由目录与战略遭遇共用。确认包已挂载且存在后，散装包检查地图扩展名，IoStore 无扩展名时从资产注册表核实主资产为世界。只在跳转请求时执行，不预加载地图，不向仿真模块引入资源依赖。
- 世界子系统在场景启动前复制临时剧本，按需覆盖种子、主队兵种、人数、弹道、时辰、指定编号的武将模板和当前世界指定关口的开闭。未指定的条件沿用地图。换将时清除原装备覆盖，按新模板装配。蓄水区坝口必须关闭开局。正式场景仍负责装配和校验。启动后从战局读取开局信息，原条件重试使用缓存的请求重载地图。
- [视口面板](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/WSFExperimentPanel.cpp)只在目录和装配失败时接管输入，正常开局保留关卡自身的操作。切图前检查地图包并拦截重复请求，旅行失败时清空待处理请求并解锁。世界结束时解除监听、移除面板和文本框引用，返回目录不保存战局。无需宿主注册输入或配置默认地图，没有目录逻辑步回调。跨图耗时采集、主动 GC 和引用追踪仅用于自动化验收。

#### 实战沙盒与武将装配（2026-12-23）

[实战沙盒模式](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/WSFBattleSandboxMode.h)继承正式场景模式，复用战术 HUD，提供编组试验与事件记录。剧本继续承担战局生命周期与表现绑定。技能按钮读取己方武将的实际技能槽，瞄准、暂停、落点、施放与重开沿用正式控制器和战斗子系统。无需在宿主注册模式或输入。

[布局导入](../Plugins/WarSimFramework/Source/WSFEditor/Private/Examples/WSFExampleScenario.cpp)可选填 `participants` 和 `skillMontage`。前者按顺序写入剧本已有的武将实例，要求唯一正整数编号、武将表行、左右侧以及可选的正整数等级，技能默认继承表行。后者解析插件内的动作蒙太奇。`extraSkills` 按顺序补充可换装技能，`ambientColdness` 设定 0 到 1 的初始寒冷度。省略时沿用原布局。运行时只读取装配后的资产，模块依赖保持不变。

- [宽幅镜头](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Camera/WSFBattlePawn.cpp)的弹簧臂使用世界旋转，避免出生点的旋转抵消横轴偏航。回归同时检查实际玩家视角、世界正 X 方向在屏幕上的投影和地表点击。
- [战术界面](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/WSFBattleSandboxHUD.cpp)使用运行时画布字体显示名称、技力与反馈。风向罗盘始终反映全场风况，只有施加火焰的环境轨或命中轨才附加落点风向箭头。检查仅遍历正在瞄准的技能轨道，不逐兵查询。

#### 光照与视野对照（2026-12-22）

[L-05 天气、元素与视野](ExampleLevels.md#05-天气元素与视野)于 2026-12-23 作为通用环境与战斗视野验证关卡封板。

- [场景预设](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFScenarioAssets.h)可给出 `InspectionLightCells`，使用从零开始的场地格号。预检拒绝越界、重复格。空数组沿用原有操作。只有启用战斗检查的沙盒使用这组开关，正式装配不写入任何光源。
- WSFSandbox 在布阵期选时辰，开战后锁定。固定光源使用 WSFEnvironment 的光源标记，和可蔓延的地表燃烧分开。暂停期间成组切换后按原时辰刷新一次可见性。仅 F5 打开且处于夜间时描绘光照边界，复用正式调试层。
- 点火、铺油、调风、降雨均由 WSFSandbox 转交现有天气和地表反应入口。点火工具只向尚未燃烧的格子请求起燃。补充燃料显式使用铺油，技能给定持续时长的规则不变。天气按钮互斥，从晴天预设推导当前天气的湿度和视距，切换时保留时辰和风场。水面网格根据实际烟幕状态混合顶点颜色，不修改高度、碰撞和透明度。
- 阵营情报取 `IsPositionVisibleToFaction`，个人视线取 `HasUnitSight`，实际攻击取观察对象的 `FWSFCombatTrace`。参照目标仅用于观测和定位烟幕，不能写回索敌。战斗决策、环境求解及正式表现模块沿用原有接口。
- 固定光源与火把共用[径向照明](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Weather/WSFWeatherSystem.cpp)。每个光盘按 32 列分段复用横向距离平方，按行裁掉圆外两端，不新增堆分配。始终从格心坐标计算平方和，保持边界包含、最低亮度和多源取最大值的规则。F5 在同一行比较左邻、上邻，仅在明暗变化处生成边段，外边界按暗格处理。
- [夜战负载测试](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFNightScaleTest.cpp)在真实视口画布提交 F5，同步推进一份无绘制的独立仿真，每步比较光场、地表元素、单位、军团及弹丸状态指纹。渲染计时只覆盖 CPU 提交。另对格心光照用未裁剪算法逐格校验小半径、跨块、贴边、越界与亚格光源。

#### 水文玩法与仿真边界（2026-12-22）

[L-04](ExampleLevels.md#04-水文与地形形变)按通用环境仿真验证关卡封板。WSFSandbox 保留水文实验工具。普通野战通过地表、天气和战场事件体现水文影响，士兵按实际通行条件行动。自由改变河床、筑堤和调水不作为普通野战指令。

后续由城市建设和攻城准备承载水利设施、施工与水攻决策。战略战术交接时再评审水文快照及按事件启动局部演算的方案。本次封板不新增战略、城建或存档数据契约。

#### 剧本初始水区与坝口（2026-12-21，0.3.0 增量）

- [场景资产](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFScenarioAssets.h)新增可选 `WaterRegions`。空数组沿用原行为。以场地格号指定闭区间矩形。每格只能属于一个区域。蓄水区给定有限正水深（厘米），坝口初始深度为零并绑定同名的初始关闭门。门控制的水文区域独立于模型投影，由作者对齐。旧剧本无需重存。
- 在 WSFScenario 的[装配阶段](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFScenarioPlan.cpp)一次写入水柱和阻水格，先刷新环境代价，再核对单位净空和初始军令。预检和实际启动共用路径。战前布阵不演算水流，正式交战沿用环境 5 Hz 固定步。开口由[场景门](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFScenarioBarriers.cpp)协调，释放阻水格后切换物理门并更新军令，拒绝时回退。单次开坝不注水、不复建。普通门仍可反复开关。
- A 阶段的新增数据位于 0.3.0 场景层，不改变既有求解器、存档和模块依赖。后续仿真接口增量单列如下。水区内的数值取自 WSFEnvironment，地表与水面由 WSFBattleView 动态网格生成。布局可通过 `groundBackdrop` 保留无碰撞的背景台座，需低于可能露出的最低河床。未开启时仍在动态模式隐藏静态场地。

#### 动态通行与局部地表操作（2026-12-22，0.3.0 增量评审）

- **归属与兼容性**。形变、破冰和伤亡属于 [WSFBattle](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFBattleSimulation.h)。在 0.2.0 接口上追加两个非反射 C++ 入口。原有单圆形变、战斗弹体、地形配置、剧本字段和存档格式不变。仿真临时对象布局有变化，宿主与插件需一起重编。无新模块依赖。输入、提示、命中后暂停均在 WSFSandbox，正式表现层继续按地形版本同步。
- **形变提交**。[`DeformTerrainCircles`](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleSimulation.cpp) 接收有序格心或世界坐标、统一半径和高差。先检查有限值，再按输入顺序叠加原笔刷，一次重建坡度屏障并使流场和渲染失效。保持原水深，下一环境步按新水面高程守恒扩散。沙盒直堤沿主轴布点，每格一次，不借用水坝标志。
- **冰面交互**。[`ShatterIceCircle`](../Plugins/WarSimFramework/Source/WSFBattle/Private/Combat/WSFBattleCombatSystem.cpp) 在交战逻辑步之间受理无攻击者重击。与弹体共用水文求解器、风险格、空间哈希及伤害基数。实体按中心所属格只结算一次。主动重击走环境伤亡，弹丸沿用原攻击归属、怒气和友伤规则。冰面破碎即刷新液态水代价，是否再冻结由后续环境步决定。
- **批量行军**。[行军系统](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFSquadMarch.cpp)按军令隔离缓冲，朝向串行提交，战中并发重建。仅危险代价变化且编制、几何、调色板不变时，32 人以上军令立即更新集结流场、检查剩余路径并停用被截断的路线。逐人加权寻路按名册分六批，最长再等 5 个逻辑步。新军令、布阵、几何和编制改变仍完整校验。实际移动始终用当前圆盘净空裁剪。[流场](../Plugins/WarSimFramework/Source/WSFSpatial/Private/Navigation/WSFFlowField25D.cpp)保留各格通行检查，同高相邻格省略坡差计算，没有对应障碍通道时省略形状查询。
- **脱困**。[运动学](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleKinematicsSystem.cpp)按单位索引把受困成员分到最多 16 批，批内复用缓冲。读同一帧高程和水深，每人只写自己的步进结果，推挤顺序不变。水文演进开启时，河床不低于浸水足迹最低点的格子允许相对足迹最大水深有小幅波动，上限取半径的 20% 与深水阈值的 10% 中较小值。此容差只在已受困时使用。大圆盘另探测格缝直达和两段转弯，仍受水工设施、坡度、障碍、速度与出口净空约束。完全封死时等待地形恢复，不搬移单位。

#### 兵种、队伍策略与单兵行为（2026-12-20）

- **攻击方式**。[兵种行](../Plugins/WarSimFramework/Source/WSFUnit/Public/Data/WSFTroopTypes.h)默认沿用原字段。启用 `bUseAttackModes` 后，空数组表示没有普通攻击，首项为军团主方式。个人使用[武器选择逻辑](../Plugins/WarSimFramework/Source/WSFBattle/Private/Combat/WSFWeaponSelection.cpp)从上一步的目标和同一份武器状态选择，统一切换。普通攻击冷却跨方式保留。准备要求连续满足条件且目标相同。临时授权、射程下限、受压、驻定与最终出手仍须分别通过检查。
- **局部协作**。军团在阶段名额内分援至最多四处接触点，编组从上一轮有效威胁中选择最多四个掩护目标。具备副远射方式的军团也收集掩护请求，按个人当前武器和授权分派。预约只影响选敌。位移和攻击仍由各自的执行系统负责。
- **流场调度**。[仿真运动学](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleKinematicsSystem.cpp)按通行组和方向收集失效项。至少 4096 格且有多项失效时，一次并行派发。各项独占堆、流场与种子，地形和代价只读，单侧求解顺序不变。全部完成后统一发布版本。见[原四阶段结果](CombatBehaviorResults.md)和[整场验证](CombatBehaviorAcceptance.md)。

- **静态边界**。兵种固定绑定行为模式和初始能力。模式提供可用策略、选择条件和兜底行为。兼容未配置策略的旧模式。策略不能授予额外能力，进入阶段也不能越过战斗层的距离、开角、冷却、硬直和军令约束。
- **第一层**。同兵种军团是策略决策单元。同一领袖带领多个军团时，各军团保留自己的策略和阶段，编组提供共享威胁。Battle 在单位求值前汇总可见敌情、接触、受威胁方向、就绪和编制等事实，按确定顺序选择一个策略。明确区分目视、近敌、近战接触与冲击。策略状态只属于当前战局的军团实例。
- **第二层**。阶段属于策略内部，简单策略只要一个阶段。按阶段选择行为规则，单兵结合个人感知、领袖、队伍事实和任务分配产生移动、朝向与攻击意图。阶段转换统一推进，筛选成员只使用已采集的事实。同一逻辑步的结果不能反过来影响前面的决策。
- **战斗纪律**。行为模式可启用相对个人槽位的活动范围，策略可覆盖基础范围。军团保存战斗阵心、受压状态和本次军令已后撤距离，成员保存归队状态。仿真在能力检查后、主动位移前执行空间限制，冲击和推挤独立结算。无领袖军团也可配置，旧资产全零时维持原行为。沙盒只读取执行快照。
- **刷新与授权**。军团事实采样和阶段推进分别计时。个人不得解除军团持有的能力层。驻守排除需要移动的策略。支援任务按阶段声明必要能力。可射与退避人数来自逐人判断，军团切换阶段后仍保留个人分工。详见[两层战术决策](TacticalDecisions.md)。
- **执行约定**。[军团事实与派员](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFSquadDecision.cpp)共用个人索敌结果，每三逻辑帧采样，人数、领袖、授权与军令变化可提前更新。[策略配置](../Plugins/WarSimFramework/Source/WSFBattle/Public/Behavior/WSFTactic.h)按优先级、最短持续时间与进出阈值选择。策略的首阶段是入口，每次采样至多推进一条边。支援优先续用原任务，未派出成员仍可守位。场景提供 `GetSquadTactic` 和 `GetTacticalStatus` 分别读取整队和单兵快照。
- **分工**。WSFUnit 保留兵种和能力边界。WSFBattle 定义策略配置、校验、决策和运行时只读状态。WSFScenario 暴露快照与通用装配，WSFSandbox 显示实际决策，WSFEditor 生成并检查示例资产。保持十一模块和插件内搭关，不引入关卡特判。详见[实施与验收](TacticalDecisions.md)。

#### 行军朝向与攻击范围（2026-12-18）

- **进场朝向**。行军令保存最后有效路段的朝向。预览、旋转占地、终点净空、重排和实际归槽共用该方向。联合行军先估计各队落点，再按各自进场方向重算占地，第二轮锁定结果，避免相互挤占。非零侧翼偏移由共享领袖维持队形。脱离接触面时保持原正面，未接敌的战中调动仍按进场方向结阵。
- **槽位和身体**。槽位由阵型提供位置和待命偏角。单兵主动移动时朝行进方向，归槽时服从槽位，明确的对敌意图和可攻击目标优先。失去转向能力或硬直时锁定。运动学按固定步限制角速度与角加速度，转身独立于平移。BattleView 按有符号单步转角插值，Sandbox 从战术快照读取逻辑帧朝向。
- **出手与防区**。兵种、武将表新增 `MaxAngularSpeed`、`AngularAcceleration`、`AttackArcDegrees`，旧表缺列使用默认值。普通近战、武将附带横扫和远程发射须同时满足距离与身体扇区。散布、提前量、技能时间轴和冲撞各自保留原判定。受击防区与攻击开角独立，举盾仅保护受击者的正面。规则资产可调侧背伤害倍率（默认 1.12、1.25），近战额外施加士气冲击（默认倍率 1.5、2.2）。

- **兵种防护**。兵种以 `FrontDefenseArcDegrees` 和 `RearDefenseArcDegrees` 配置正、背面完整开角 F、R，缺列及独立武将默认各 120°。0° 关闭对应防区，合计上限 360°，越界时优先保留正面。军团装配时缓存半角余弦。命中时取受击者水平前向与指向来袭源的单位向量的点积 d。先判正面 d ≥ cos(F/2)，再判背面 −d ≥ cos(R/2)，跳过关闭的防区，余下为侧面。边线保留 0.000001 的投影误差。近战取攻击者位置，投射物由水平入射方向反推来源。没有有效水平来向时不计方向加成。
- **继承和覆盖**。受击方兵种表的 `FlankDamageMultiplier`、`RearDamageMultiplier`、`FlankMoraleShockMultiplier`、`RearMoraleShockMultiplier` 逐项覆盖战斗规则。缺列、−1 或非法值继承，合法伤害倍率至少为 1，士气倍率至少为 0。军团建立即保存覆盖，增援复用，独立武将沿用战斗规则。近战侧背命中的额外士气损失为 5.5 × 倍率 ÷ max(10, 初始人数)，阵亡损失为 58 × max(1, 倍率) ÷ max(10, 初始人数)。原先小于等于 1.05 的士气倍率会跳过近战额外冲击，现在只有 0 免除该项，且不再让低倍率抵消基础阵亡损失。

#### 多军团调度（2026-12-18）

- **WSFBattle** 的 `RequestSquadsMarch` 接收同阵营军团和集结点，按队伍位置与占地分配独立目标。先验证整组，再统一提交。保留各队原有行军、槽位、避障与推挤求解。受理军令无法保证动态封路后仍能到达。
- **指定朝向**。蓝图 `RequestFacingMarch` 传入水平向量，Scenario 转成世界偏航弧度。Battle 在净空检验前旋转候选槽位，指定朝向的联合指令只需一轮占地投影，改道时仍锁定目标朝向。无效方向或放不下时保留旧军令。多军团沙盒的右键拖拽和换边只决定选择与输入，不绕过场景入口。场景通过 `SetOpponentManualControl` 接管或交还对手全军指挥，接管时解除驻守，保留军团行军与单位自主行为。Battle 按战局保存自动指挥开关，初始化时恢复，项目注入的决策器保持不变。
- **WSFScenario** 负责把摆放编号解析为当前战局句柄，提供联合行军、按队换兵种及调整人数。旧的主队入口继续可用。选队顺序、屏幕拾取、编号和调试焦点均留在 **WSFSandbox**。单队地图沿用原交互。

#### 01 单军团行动与阵型及共用行军能力

01 由[战术场地](../Plugins/WarSimFramework/Content/Examples/Data/DA_Field_01_Navigation.uasset)、[战术剧本](../Plugins/WarSimFramework/Content/Examples/Data/DA_Scenario_01_Navigation.uasset)和[关卡摆放](../Plugins/WarSimFramework/Content/Examples/Maps/L_01_Navigation.umap)组成。[制作与接入](Examples.md#用现有能力搭建战术场景)说明了如何替换这些数据。

- **制作与启动**由[场地编辑工具](../Plugins/WarSimFramework/Source/WSFEditor/Private/Scenario/WSFFieldDetails.cpp)或[批量布局导入](../Plugins/WarSimFramework/Source/WSFEditor/Private/Examples/WSFExampleScenario.cpp)生成相同的公开数据。[场景装配](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFScenarioPlan.cpp)按编号收集摆放对象，校验表行、表现资源、部署和目标。高度场与地表索引表共同保存在场地资产中，网格只负责显示。
- **转向和切阵**保留领袖、名册索引和自定义槽位顺序。自动阵型在单军团内使用匈牙利算法分配存活随员，最小化成员当前位置到旋转后目标的平面距离之和。候选边不执行寻路，分配后只对换位者更新实际路线。转角累计达到 15° 或停转时余角达到 7.5° 才重新匹配。间距和转向速度由阵型资产指定，环阵逐层加人，纵队随人数加宽，楔阵逐排填实。
- **落点策略**由调用方选定。场景的 `RequestMarch` 精确校验目标，`RequestNearbyMarch` 允许单军团在两格内就近集结。优先点击处的原阵，必要时检查 85%、70% 和 55% 间距，按实体半径排除重叠。调整只改变本条军令的临时槽位。多军团共用锚点时保留原校验。沙盒每帧只消费最后一次有效场地操作，蓝图指令仍逐条同步执行。
- **路径复用**限定在相同通行条件下。批量 A* 共享一次地表扫描和有向格边净空检查，端点、代价和路线按成员独立求解。同格改令可复用集结流场。战斗流场按阵营分别比较目标格序列，几何、环境代价和调色板修订或显式失效均触发重建。
- **演练时限**由场景预设 `bUnlimitedCombat` 带入本局。默认关闭，开启后剩余交战秒数为 -1。全灭、溃败、追击和结算保留原规则。
- **命令与时钟**由[战局子系统](../Plugins/WarSimFramework/Source/WSFBattle/Private/WSFBattleWorldSubsystem.cpp)统一调度。[军团行军](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFSquadMarch.cpp)在战局内部持有目标、流场、各槽位的 A* 路径和成员快照。布阵与交战中的整队行军共用 30 Hz 逻辑步，暂停和单步显示当前快照，继续后恢复插值。独立仿真可手动步进。世界托管贯穿所有阶段，不论有无行军令都必须通过子系统时钟或 `StepPausedBattle` 推进。开战清理布阵意图，交战阶段仍可由同一入口重新下令。
- **运动与失效**复用[战斗运动学](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleKinematicsSystem.cpp)的地表、上下坡倍率、速度响应、连续障碍裁剪、空间哈希、双向质量推挤与二次裁剪。未下令的军团也参与碰撞。实际入槽才算到达。无效目标保留旧令，临时无路保留新意图，开门后恢复。占门拒绝关闭。换阵、地表、环境代价及障碍变化会触发重新规划。独立预览和正式下令使用同一套通行数据。只读查询不能重建缓存，发现待刷新数据时拒绝预览并保留原目标。
- **同局增援与减员**由 [Battle](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleSimulation.cpp) 的 `ChangeSquadStrength` 在两个逻辑步之间处理。[Scenario](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFScenarioTactics.cpp) 的 `SetPrimarySquadSize` 按实际在场人数计算差额。增援预检整组目标槽位和本队附近的落点，通过后按原兵种入场并继承全队能力。减员按无攻击者的阵亡结算，跳过原领袖，保留至少一人。成员编号始终追加，槽号按存活者重排。`InitialCount` 统计累计入场人数，`AliveCount` 统计在场人数。军令保持原目标，调整阵型后重算路径。
- **部署与让行**由 Battle 按最终阵型和朝向生成槽位。Scenario 从摆放对象读取人数，`FWSFScenarioOptions.PrimarySquadSize` 可以只覆盖主军团的人数。重开时先用独立仿真核对新编制、领袖与目标，无效时保留原战局。Scenario 启用严格部署，直接检查原始槽位与身体半径，旧宿主保留原边界修正。减员后，按编制顺序重新分配连续槽号。两支友军迎面推挤且连续八个逻辑步几乎未移动时，按军团和槽位编号选择让行方，用原通行规则检查侧向净空。持续三十步无进展会报告受阻，原目标保留。
- **窄口通行**由 Battle 根据成员路线的转角、圆盘净空和领袖周围的槽位判断。允许压缩的编组在瓶颈处沿独立路线分流，同列后排给前排让行。先行成员在启用等待时兼顾与领袖的距离。离开瓶颈后按实际位置重新匹配常规阵型，自定义槽号不变。反向改令、地形及障碍变化会重新判断通行状态。自主接战或没有独立路线时，保留可用的正式槽位和有效近战站位，受阻成员优先续用附近的临时槽位。补位范围受脱队距离约束，局部净空不足时原地等待。
- **会话与事件**由[场景入口](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFBattleScenario.cpp)持有本局预设快照，军团保留摆放编号并附加会话世代。子系统完成部署才广播首个阶段，技能派发和固定步中的停止请求在安全退出后兑现。宿主结束或接管时解绑旧输入，恢复原地面并移除旧表现。正式控制器通过可解绑委托向场景提交行军，蓝图和沙盒使用同一入口。回调内的行军与门状态变化按提交顺序派发，暂停时也能收到。启用编组并将 `TacticalContactDistance` 设为正数时，场景直接行进，在每个逻辑步后按主军团成员与可见敌人的实际距离和局部通行性判定接敌。单步跨入交战时保持暂停。
- **表现与反馈**由[场景入口](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFBattleScenario.h)绑定 BattleView 批量表现和武将资源。[行军实验](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/WSFMarchSandbox.cpp)提供可复用的对照操作。F3 优先展示当前军团的集结流场和成员路线，无军令时使用战斗导航。推挤统计比较主动移动裁剪后与最终的位置，速度由相邻逻辑帧的实际位移求得。调试显示只读。正式场景控制器、蓝图和沙盒共用[场地拾取](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Camera/WSFBattleTerrainPicking.cpp)，沿格心分界逐段求双线性地表的第一个交点。

### 首批代理资产与宿主试验（2026-12-16）

[范例使用指南](Examples.md)列出当前运行、重建和审片入口。首批交付沿用 0.2.0 的 10 模块分工，新增代码限于编辑器私有工具、测试和宿主演示。下表记录已有实现，宿主实战模式仅供迁移参考。

| 层级 | 职责 | 约束 |
| --- | --- | --- |
| [美术源文件](../Tools/Art/Source)与[生成脚本](../Tools/Art/Blender) | 原创低多边形角色、坐骑、建筑、环境道具及动作采样 | 运行游戏无需 Blender 或导入脚本。自动生产由脚本驱动，源场景可独立查看、修改 |
| [WSFEditor 私有命令行工具](../Plugins/WarSimFramework/Source/WSFEditor/Private/Examples) | 依次生成材质、网格、骨骼与动作、数据、环境效果和地图 | 每阶段使用独立进程，拒绝覆盖同名资产。无须在运行时链接编辑器 |
| [插件内容](../Plugins/WarSimFramework/Content) | 为表行、表现资产与技能提供可直接加载的范例，四张地图内置陈列和镜头 | 全部范例按插件挂载点互相引用。地图不绑定宿主类。FBX 导入源使用相对路径 |
| [宿主实战模式](../Source/WarSim/Private/Demo/WSFExampleBattleGameMode.cpp) | 从数据表构建战局，经现有战斗子系统、混合渲染后端及技能通知驱动表现 | 通过关卡 URL 选择。仅在资源就绪后隐藏带 `WSF.Preview` 标签的陈列对象，默认示例工程入口不变 |

士兵的动作片段按待机、行军、冲锋、攻击、受击、倒地排列。每段 8 个采样，顶点的第二套 UV 对应位移纹理列，纹理为非 sRGB 的 RGBA16F。材质从实例通道读取战斗逻辑秒、动作、阵营和单位序号。固守复用待机，溃逃复用冲锋。战斗后端仍剔除已死亡单位，素材中的倒地片段不改变存活判定。武将通过骨骼动画蓝图的默认插槽接收技能段落，行军与冲锋由宿主按速度选择，技能动画优先。

环境效果独立采样 24 帧循环。[宿主舞台](../Source/WarSim/Private/Demo/WSFExampleBattleStage.cpp)每隔约 0.2 个战斗秒读取平地上的火焰和浓烟，按格子集合变化更新实例。表现层不写回地表状态。四张地图只提供范例几何和布景，不修改原有战略图、城建网格或战场数据契约。

## 1. 核心愿景与架构铁律

本插件 **`WarSimFramework`**（前缀 **`WSF`**）作为系列单机 SLG 的通用技术底座，延续《三国群英传 2 / 3》60~120 秒（默认 90 秒）干脆利落的主帅决策爽感，以**演义写实物理向（保持克制）**补齐战时可变地形、水火冰烟元素联动、天气风向与昼夜视野策略，坚持**“少量关键决策 + 自走”**（杜绝 RTS 散兵微操），并围绕**“硬核物理内核 + 可插拔软规则层 + 局内可视化透视调试”**支撑“边开发、边玩、边定型”。

### 模块化拆分三原则
1. **DLL 模块级拆分看“依赖隔离、玩法可裁剪、正式包与开发沙盒隔离”**：调整为 **11 个 `.Build.cs` 模块**，构成严格单向无环依赖图（DAG）。
2. **强双向物理耦合域采用“外合内分”**：地形、水体、天气与地表元素在同一张 2.5D 栅格上强双向交互，合于 **`WSFEnvironment`** 一个模块内以保障缓存局部性与零循环依赖，但在代码内部严格物理隔离为 **`Terrain / Hydrology / Weather / Elements` 四个可独立开关与单测的子求解器**。
3. **正式表现层与开发调试沙盒彻底解耦**：正式战场渲染（`WSFBattleView`）零测试文案、零作弊代码；所有实时调参面板、刷兵变天抽屉与 **F1~F5 五层可视化透视调试器**全部剥离至独立的 **`WSFSandbox`** 模块。

---

## 2. 11 模块拓扑与依赖关系（`WarSimFramework.uplugin`）

箭头从调用方向依赖模块。图中省略部分对底层模块的重复连线。以各模块的构建声明为准。[WSFScenario 的构建声明](../Plugins/WarSimFramework/Source/WSFScenario/WSFScenario.Build.cs)公开依赖 Core、Spatial、Environment、Unit 和 Battle，私有依赖两个 View、Campaign 和 InputCore。

**战略场景入口（L-07）**　[可摆放的战略场景](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignScenario.h)直接组合空间节点、道路、开局库存和军团，复用战略 Pawn 的输入与唯一仿真。重开时重新装配并通过正式初始化校验，失败保留原会话。InputCore 私有依赖用于本地输入。跨世界会话、切入战斗及战报回写见 [S7](ScenarioRefactor.md)。

**战略命令边界**　[战略仿真](../Plugins/WarSimFramework/Source/WSFCampaign/Public/WSFCampaignSimulation.h)增加暂停单步、修改空闲道路基础代价、变更无驻军据点归属、路线预览、当期粮食转移回执。沿用强类型句柄及图节点归属组，零代价封路。禁止修改军团当前占用的道路，避免封锁造成除零、途中瞬移或非法存档。预览从下一节点起算，实际到站重新寻路。补给先于当期行军，从当前边的出发点沿友方控制链验算粮道。真实到账时记录来源和数量，未到账仍消耗随军存粮。回执与行军插值轨迹一样只在内存中保留，初始化、读档或新时段清空。存档版本仍为 2，既有调用无需改参数，使用插件二进制的宿主须重新编译。

[战略视图](../Plugins/WarSimFramework/Source/WSFCampaignView/Public/WSFCampaignPawn.h)只转发命令并刷新实例批次。场景通过实际投影拾取道路和据点，按键命中时才遍历曲线路段。预计路线随时段、选军、目标和路况变化刷新，不在镜头平移缩放时重复执行 A*。复用这些接口时不得在表现层另算粮源或接敌时间。

**战略遭遇与世界切换（L-10）**　战略 Pawn 和[交接服务](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignJourney.cpp)交替持有同一份战略模拟器。仅切图期间由 GameInstance 子系统持有在途数据，包括出征试验槽、选中军团、城池与原地图包名。世界启动时校验目标包和一次性序号，再消费交接。没有接收者或装配失败时退回原图。沙盒只读查询本次交接来源，正式场景不依赖沙盒。

[入战与回写](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignEncounter.cpp)复用战略快照的阵营、将领、兵力、种子和时辰。场地、规则、武将模板及兵种表可配。[编制转换](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFEncounterRoster.cpp)仅在入战与结算执行，按来源兵种匹配多个分队，按权重守恒分兵，未匹配时保留原队。回写检查交接序号、战局版本和战略遭遇序号，分队人数完整且编号唯一才合并到原军团。未配置战术地图时仍可在本世界布阵。07 不配置入战兵种表，保持接敌冻结。

**城建入口**　[战略场景配置](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignScenario.h)允许据点指定初始建材和禁建格，场景可选开局城市与建筑方案。方案为空时保留既有默认值。开局仅进入己方有效城市，遭遇待处理时留在战略层。城内单步与连续推进共用战略时钟，遭遇或失去控制权时退出城建。[城建状态栏](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCityStatus.cpp)读取预览与施工队列，沿用既有网格、经济结算和 v2 存档格式。

**补给性能边界**　一个时段先结算全部生产，再按稳定军团句柄依次补给，到全部补给结束才移动和换旗。供给期间仓库库存只会减少，因此在归属相同、出发点相同且没有地形覆盖规则时可以复用最近粮源。仓库耗尽后立即重新查询，同段无源结果只对相同条件复用。任何非空地形覆盖表均独立寻源。缓存按时段清空，不进入存档。地图静态标注只在地图批次、相机矩阵、场景变换或视口尺寸变化时重新排布，优先据点、避让重叠，最多显示 64 个静态标签，移动中的选军单独投影。缩放平移可查看密集区。

**城建预检与回执**　[网格](../Plugins/WarSimFramework/Source/WSFSpatial/Public/Grid/WSFCityGrid2D.h)返回越界、占用或地形限制，[战略层](../Plugins/WarSimFramework/Source/WSFCampaign/Public/WSFCampaignSimulation.h)补齐开工条件，原布尔接口与提交都调用相同检查。视图只翻译结果并累加单施工队的剩余工期。进城时订阅一个据点的生产与调粮回执，复用结算已有的四向邻居结果，保留最近一段的实际增量和双方建筑编号。离城、换城或成功读档即清空。回执不影响正式状态、存档与战斗帧管线。试验槽额外记住城池句柄，恢复后重新校验入城权限。

**目录与存读边界**　[地图入口接口](../Plugins/WarSimFramework/Source/WSFScenario/Public/WSFMapScenario.h)只报告玩家角色是否就绪及场景描述。目录中启用 `bMapDefaults` 的条目使用唯一默认条件，不注入战术参数或种子。未启用时沿用原有战术分支，`DisplayNumber` 只影响显示，地图身份仍是包路径。正式层无沙盒依赖。试验槽在当前场景实例中持有正式模拟器生成的快照与选军句柄，重开不清除，跨地图不保留。读档先校验文件头、长度、校验值和领域约束，失败保留当前局。场景不直接修改战略状态，也不访问用户正式存档。

```mermaid
flowchart TD
    WarSim["宿主验证工程 WarSim (演示场景 / 配表资产 / 自动化测试套件)"]

    subgraph DevAndEditor["开发调优与离线工具层"]
        WSFEditor["10. WSFEditor (Editor: 资产注册与配表校验台 / 独立技能时间轴与 3D 试演)"]
        WSFSandbox["9. WSFSandbox (局内调参刷兵沙盒 HUD + F1~F5 五层可视化透视调试器)"]
    end

    subgraph ViewLayer["场景解耦 3D 表现层"]
        WSFBattleView["7. WSFBattleView (DynamicMesh动态地形水体 / 可插拔士兵渲染后端 / 宽幅横轴镜头)"]
        WSFCampaignView["8. WSFCampaignView (战略镜头 / 曲线行军 / 城建摆放)"]
    end

    subgraph SimLayer["玩法纯数据模拟层"]
        WSFBattle["5. WSFBattle (6大子系统: Formation / Kinematics / Combat / Skills / AI / Simulation)"]
        WSFCampaign["6. WSFCampaign (时段行军 / 粮道城建 / 遭遇与战报 / 存读档)"]
    end

    subgraph DomainLayer["领域数据与自然物理层"]
        WSFEnvironment["3. WSFEnvironment (外合内分: Terrain / Hydrology / Weather / Elements)"]
        WSFUnit["4. WSFUnit (兵种显式物理能力表 / 武将成长实例 / 统一多轨技能资产)"]
    end

    subgraph BaseLayer["空间算法与核心契约层"]
        WSFSpatial["2. WSFSpatial (2.5D栅格与射线检测 / 流场寻路 / 零分配空间哈希 / 城建网格 / 点线图A*)"]
        WSFCore["1. WSFCore (强类型ID / 30Hz固定步长与日程时钟 / 原生WSFGameplayTags / Tag账本与修饰器)"]
    end

    WSFScenario["11. WSFScenario 场景装配、摆放、蓝图操作和事件"]
    WSFScenario --> WSFBattleView
    WSFScenario --> WSFCampaignView
    WSFScenario --> WSFBattle
    WSFScenario --> WSFCampaign
    WSFSandbox --> WSFScenario
    WSFEditor --> WSFScenario
    WarSim --> WSFSandbox
    WarSim --> WSFBattleView
    WarSim --> WSFCampaignView
    WarSim --> WSFCampaign
    WSFCampaignView --> WSFCampaign
    WSFCampaignView --> WSFCore
    WSFCampaignView --> WSFSpatial
    WSFCampaignView --> WSFUnit
    WarSim --> WSFBattle
    WSFEditor --> WSFCore
    WSFEditor --> WSFSpatial
    WSFEditor --> WSFEnvironment
    WSFEditor --> WSFUnit
    WSFEditor --> WSFBattle
    WSFSandbox --> WSFBattleView
    WSFBattleView --> WSFBattle
    WSFBattle --> WSFEnvironment
    WSFBattle --> WSFUnit
    WSFCampaign --> WSFCore
    WSFCampaign --> WSFSpatial
    WSFCampaign --> WSFUnit
    WSFCampaign --> WSFEnvironment
    WSFCampaign --> WSFBattle
    WSFEnvironment --> WSFSpatial
    WSFUnit --> WSFCore
    WSFSpatial --> WSFCore
```

---

### 场景接入层 WSFScenario（0.3.0 战术场景）

- 正式 Runtime 模块。场地、剧本、军团与障碍描述、表现装配、蓝图命令和事件由本层协调。内部按战术、战略、交接、摆放与交互分工，按关卡需求逐步落地。场景层无具体关卡名称、试验脚本或作弊权限。正式运行不依赖 Sandbox 和 Editor。
- Battle 持有行军命令、执行物理与通行判定。世界子系统统一分配 30 Hz 步长。视图只读快照，Sandbox 发出实验操作并显示诊断。复用原生时钟、二维空间算法和批量渲染，禁止为每个士兵生成 Actor。地表、障碍及环境变化应同步失效相关通行缓存。
- 生命周期从配置校验、稳定排序、构造战局到表现就绪。重开撤销旧命令及订阅，重新绑定新局的单位表现，失败要能定位到场景对象。蓝图通过领域命令与只读快照访问，禁止修改底层数组。
- 两个 View 不互相依赖。战略战术交接由场景层对接 Campaign 的入战和战报接口，不重复结算。战略剧本和会话所有权按[阶段计划](ScenarioRefactor.md)迁移，下文原有宿主做法为兼容基线。

## 3. 三层空间模型与核心模块设计

### 3.1 `WSFCore` & `WSFSpatial`（底座与三大空间模型）

> **封板约定（2026-12-16）**：`WSFSpatial` 与 `WSFCore` 均已正式封板。冻结架构、公开接口与数据契约。允许修复缺陷、补充回归测试和进行必要的性能优化。新增玩法规则由上层模块承载，涉及底层契约的变更须单独评审。
- **`WSFCore`（零业务概念纯核心）**：
  - 强类型 64 位世代句柄。各领域的反射句柄直接声明 `Value` 和 `Generation` 两个可存档的属性，`WSF_IMPLEMENT_ID_HANDLE_BODY` 只复用普通 C++ 方法。纯 C++ 句柄使用 `WSF_IMPLEMENT_RAW_ID_HANDLE_BODY`。对象池 `TWSFGenerationalArena` 按世代拒绝已回收槽位的旧引用。
  - 跨架构纯多项式 IEEE-754 浮点数学库 `WSFFloatMath`、双流确定性随机源 `FWSFDeterministicRng`（PCG32 + SplitMix64）、64-bit FNV-1a 规范化 UTF-8 状态指纹 `FWSFChecksum`，以及 30Hz 纯整数逻辑帧时钟 / 大地图日程时钟。
  - 确定性引用计数 Tag 账本（`FWSFTagCountLedger`）、按字典序（`LexicalLess`）有序存储的资源账本与六阶段七运算限时属性修饰器管线（`Base -> FlatAdd -> PercentAdd -> FinalMultiply -> FinalFlatAdd -> ClampMin/ClampMax -> Override`）。
- **`WSFSpatial`（零业务耦合空间算法层）**：
  - **战术战场与障碍场**。单层连续可形变高度场 `FWSFBattleField25D` 以相邻格高差、兵种坡度与地表抓地力判定通行。地表遮挡使用逐格 DDA。障碍场 `FWSFObstacleField25D` 支持带高度区间的圆柱、箱体（可带圆角）和胶囊体，独立配置移动、投射物、视线和自定义通道。局部交互前缀和保守覆盖所有通道。地形高程或调色板索引修改后须调用 `RebuildFromField` 更新屏障和净空指纹。
  - **双轨战术导航与异构空间哈希（`FWSFFlowField25D`、`FWSFTacticalPathfinder25D` & `FWSFSpatialHash2D`）**：宏观大军团走支持 `KxK` 多格净空、多地形代价与三维形状身高过滤的 2.5D 流场；单骑武将/攻城器械/动态障碍挤出走连续半径 A*（含代价感知折线平滑）与单向退出 Dijkstra 逃逸搜索（`PlanEscapeFromShape` / `PlanEscapeToTargetField`）；邻域检索采用常规兵种与巨型攻城器械不相交双层分桶、`ParallelFor` 并行只读安全的零堆分配 2D 空间哈希。
  - **网格尺寸**由 `WSFGridDimensions` 在分配前以 64 位整数校验。战场同时检查外扩一行一列后的障碍前缀和表，保证合法索引可以在热路径中使用 32 位整数。
  - **城池建设（`FWSFCityGrid2D`）**按 `BuildingInstanceId` 有序存储占地记录，支持 90° 旋转摆放检测与 Chebyshev 邻接扫描。预览搜索矩形先与地图求交。小范围扫描直接在输出数组中去重，累计 16 个不同建筑后使用局部集合判重，始终按行优先的首次命中顺序输出。
  - **点线拓扑图（`FWSFCampaignGraph`）**：采用纯空间节点句柄 `FWSFGraphNodeId` 与整型分组 `OwnerGroupId`，支持按道路地形标签定制行动代价/水陆禁行、有向边顺逆流回调与关隘阻断感知的可采纳确定性 A* 寻路。

    - `GetNodes` 和 `GetEdges` 提供只读视图。节点及道路经 `AddOrUpdateNode` 和 `AddOrUpdateEdge` 修改，归属变更使用 `SetNodeOwner`。反射读档后自动重建邻接索引与启发距离下界。动态道路倍率未声明可靠下界时采用 Dijkstra，已知下界时使用 A*。

### 3.2 `WSFEnvironment`（“外合内分”的天时地利物理引擎）

> **2026-12-16 正式封板**。沿用 §3.1 的封板约定，冻结四子域边界、公开接口和数据契约。环境层维护格级状态与反应事件，单位伤亡、士气及观察方视距由 Battle 结算。缺陷修复、回归测试和必要优化可继续进行，契约变更须单独评审。

对外通过 `FWSFEnvironmentSimulator` 暴露统一的 `Step5Hz` 与环境修改原语，内部含 `FWSFEnvironmentSolverToggles` 独立开关及 4 个解耦子域：
1. **`Terrain/`（地形与高程形变）**：`UWSFTerrainProfile` 通行/防御/隐蔽/可燃配置，`FWSFTerrainDeformSolver` 弹坑/土垒形变与动态城门/水坝阻挡改写。
2. **`Hydrology/`（水体漫灌与冰封破冰）**：`FWSFHydrologySolver` 多子步质量守恒洪水演进（默认 4 子步 `0.36` 扩散系数满足 `<= 0.40` Jacobi 稳定界）、严寒浅水结冰（`bFrozenSurface`）、巨石/烈火破冰坠河区域解算。
3. **`Weather/`（天气风场与昼夜照明）**。开战时锁定 `FixedTimeOfDayNormalized`。仿真层统一生成夜间光照网格，固定光源半径 6 格，存活持炬单位半径 520cm。模型、地形、索敌和 F5 共用光照结果，近身夜视按观察方补充。远程索敌沿视线逐格检查浓烟。
4. **`Elements/`（地表物理化学反应）**：`FWSFElementalSurfaceSolver` 先读取本次元素步开始时的邻域，记录待点火类型，再处理本格衰减，最后统一点火。最后一刻的火油仍可被点燃，新火源从下一刻起参与传播。即时点火与周期演算共用水文灭火线和蒸汽时长。

水文子步在提交水量时比较禁行状态，跨过深水线即通知导航。元素过期移除地表代价时也通知导航。微小且未改变通行状态的水位波动沿用周期刷新。单刻漫灌子步数在运行时限制为 0 至 16。部署、流场、移动和即时地表刷新统一读取环境实例的 `DefaultDeepWaterThreshold` 与 `DefaultLiquidWadingCostScale`，默认禁行线为 120 cm。

**反应规则匹配**。技能保留原始元素标签。先查宿主标签及其父级，未命中再查内置元素标签，最后使用默认物理行为。每次匹配优先查询已有元素，再查地形，单格只提交一条规则。矩阵生成火焰时也执行水文灭火判定，超过灭火线直接生成蒸汽，不产生过渡火光。即时反应事件仍按命中规则结算一次。

**显式烟幕**。无论规则是否同时生成地表元素，`bCreatesSmokeOcclusion` 均使用 `SmokeOverlayTicks` 独立计时。重复施加取较长剩余时间。该字段参与存档和确定性校验，普通浓烟仍沿用元素寿命。

**图层写入**。按格号写入前先按战场规模初始化图层，格号不触发扩容。外部输入使用 `TryGetCellElementMutable`，越界返回空指针。保留的引用式接口会丢弃越界写入。按坐标访问时先验证两个轴，避免非法坐标折返到有效格。

**冰面与通行**。自然降温、反应矩阵与技能回退均要求水深严格大于 5 cm 且小于 `MaxFreezableDepth`（默认 140 cm）。圆形破冰清除范围内的全部冰面，水深达到 `IceShatterMinWaterDepth`（默认 40 cm）才上报落水风险。即使风险格为空，冰面发生变化也要刷新表现与导航。

**天气与视距**。天气技能和改风技能共用天气开关。宿主同义标签复用原生天气规则，保留传入标签。白昼倍率达到 1 时全场可见，低于 1 时用 `UWSFBattleRuleConfig::DayVisionRadius`（默认 3000 cm）乘天气倍率，默认浓雾下为 1500 cm。阵营共享方阵与主将的可见范围，远程单位还须满足自身视距和烟幕检查。光照与能见度分开计算。固定光源变化独立记录版本，夜间在下一次可见性刷新时重建照明。

**矩阵与单位结算**。矩阵生成的火焰按 `bScorchesTerrainOnBurnout` 决定燃尽结果，普通火焰仍留下焦土。Environment 在命中时按格号输出即时事件，Battle 按稳定单位顺序结算。双方站在命中格内的存活单位各承受一次 `InstantDamage`，同队士气冲击按 `MoraleShock × 命中人数 / 初始编制` 计算。环境伤亡沿用周期灼烧的死亡与士气规则。

### 3.3 `WSFUnit`（“一重两轻”数据契约层）

> **2026-12-16 正式封板**。沿用 §3.1 的封板约定，冻结兵种表、武将模板与存档实例、技能资产的公开接口和数据契约。战局调度与结算由 Battle 负责，表现由 BattleView 负责。

- **兵种（轻配表 `FWSFTroopTableRow`）**：走 `DataTable`（CSV/JSON 导表），显式建模物理半径、质量、移速、结阵抗冲倍率、平射/抛射弹道参数、涉水/攀坡能力与 `bIsMountedCavalry` / `bIsHeavySiege` 等物理标签。
- **武将（轻配表 `FWSFHeroTableRow` + 运行时成长实例）**：统率/武力/智力/体魄、麾下军团增益修饰器、随军护卫纪律与携带的军师技/武将技列表。
- **技能（重资产 `UWSFSkillDataAsset`）**：战前军师技与战中武将技共用一套多轨时间轴数据结构，包含动画、判定、环境和演出四条原生轨道，预留自定义载荷。技能编辑与播放直接读取这四条轨道。
- **编辑器工具（`WSFEditor` E1）** 在内容浏览器注册战场技能、战斗规则、战术场地与战术剧本，战斗规则沿用 UE 数据资产详情编辑。原生数据校验和“工具 → WSF 配表校验台”共享只读检查。校验台对数据行副本执行导表规范化，按引用追踪技能与表现资产。仅在显式选择战斗规则时，才用空战场调用 `IsSkillAllowedInPhase` 检查所选技能和武将初始技能。结果保留来源路径和字段位置，不持有资产。
- **独立时间轴（E2）** 通过 `FAssetEditorToolkit` 管理资产保存、关闭与停靠。详情面板与时间尺操作同一资产。每次拖动只在松开时产生一次编辑事务，按时间稳定排序，仅调整当前轨道。同刻交换是显式操作。外部改动及撤销重做清除过期选择。
- **编排预览（E3）** 每个窗口拥有独立的 `FPreviewScene`。时间尺为播放、逐帧、倒拖和动画采样提供统一游标。使用临时选择的蒙太奇与预览网格，按段落、播放倍率定位，不触发动画通知。橙色与绿色分别表示判定与环境范围，瞬时轮廓保留 0.2 秒便于观察。演出轨显示参数。显示时长不参与战斗计算。
- **战场试演（E4）** 在固定种子的独立小型战场调用 `FWSFBattleSimulation` 正式施法接口。先检查源技能阶段，再对临时副本免除法力与怒气消耗。宿主专有载荷不参与试演。战场使用 100 厘米格，施法原点对齐视口原点，向前按 30 Hz 推进，倒拖时重新入战。单次最多追赶 12 帧，界面显示当前帧和请求帧。

**入战数据边界**。宿主将战略累计时段传入 `CampaignTick`，独立战斗默认取 0。先预留显式武将句柄，再为缺省项分配编号。重复显式句柄使整次初始化失败，原战局保留。武将属性按 Core 字典序重建，重复标签取最后一个有效值。显式零值与未配置分开处理，生命下限为 1。

**装备与资产**。非空 `EquippedSkillIds` 按槽整体覆盖模板，否则沿用 `InitialSkills`。宿主可以预填 `ResolvedSkills`。世界子系统只在准备阶段尝试用 Asset Manager 补齐已注册的主资产，直接调用仿真的宿主自行提供装备映射。无效或无法解析的槽位保持为空。同一武将引用同一资产的槽位共享冷却和次数。Demo 临时技能以类名和技能标签组成稳定 ID。

**技能执行**。阶段和类别由战斗与沙盒共用的查询判定。通过校验后，施放者按时间稳定排序并快照有效区间内的关键帧。相同时间按反馈、环境、判定、动画顺序执行，同轨保留原编排，同帧多技能按施放顺序推进。正在执行的帧不受资产热改影响。BattleView 接收动画通知，内置实例网格以速率驱动前倾，配置动画蓝图与蒙太奇的骨骼角色按有效段落名和倍率播放。动画通知不回写仿真。

**扩展载荷**。宿主通过 `RegisterSkillPayloadHandler` 按结构类型向仿真实例注册确定性函数，传入空函数解除注册。处理器随仿真实例保留，成功施放后、零时刻关键帧之前按数组顺序调用一次。未注册类型报告警告并跳过。处理器不得递归施放、推进或重建战局。

#### 技能状态与观测（2026-12-23）

- **施放与边界**　[执行器](../Plugins/WarSimFramework/Source/WSFBattle/Private/Skills/WSFBattleSkillExecutor.cpp)在扣费前校验场地坐标，包含最小边界、排除最大边界。场内超距按射程裁剪。原有军师技与武将技继续共用阶段、次数、资源与冷却判定。
- **数据扩展**　[技能资产](../Plugins/WarSimFramework/Source/WSFUnit/Public/Skills/WSFSkillDataAsset.h)沿用 `CustomPayloads`，新增内置类型 `FWSFSkillScalingEffect`。成功施放时按数组顺序给施法者登记标签与独立修饰器。到期步等于施放步加持续步数，在当步命中前移除。命中键按当前有效层求值，不改基础表与普通攻击。其他载荷沿用宿主注册规则。环境操作枚举末尾追加 `ShatterIce`，沿用范围冲击、冰面承载与落水结算。
- **调试事件**　[仿真](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFBattleSimulation.h)的 `OnSkillMoment` 发布逻辑步、武将句柄、事件类型、名称和数量。命中按判定键汇总，状态数量为变化后的同标签层数。订阅方只读，禁止在回调中改动战局。[实战沙盒](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/WSFBattleSandboxMode.cpp)用临时剧本与正式预检接口重开，按句柄筛选技能按钮，事件环形缓冲保留 64 条。刷新记录无需扫描单位，命中仍按原有单位索引顺序结算。正式模块不引用沙盒。

### 3.4 `WSFBattle`（战局仿真与可选战术编组）

> **2026-12-16 正式封板**。沿用 §3.1 的封板约定，冻结战局输入输出、固定步长仿真、军令、技能执行与结算的公开接口和数据契约。玩法参数继续通过规则配置调校。表现层与调试沙盒独立验收。

#### 0.3.0 领袖、编组与行为

| 接入位置 | 契约 |
| --- | --- |
| [兵种与能力](../Plugins/WarSimFramework/Source/WSFUnit/Public/Data/WSFCapabilities.h) | 兵种行保存初始授权。内置动作通过位集检查，共有能力与特有能力独立。临时授予、禁用各有一个 Core 标签计数账本。共有的移动、转向、选敌、跟随也能暂时禁用。[兵种行](../Plugins/WarSimFramework/Source/WSFUnit/Public/Data/WSFTroopTypes.h) 通过抽象资产引用固定行为模式。规则实现在 Battle，Unit 无需反向依赖 |
| [编组与阵型](../Plugins/WarSimFramework/Source/WSFBattle/Public/Organization/WSFGroupDefinition.h) | 保留同兵种军团，外层用编组描述多个军团的相对位置。领袖可选军团内的在场成员或独立武将。领袖角色不新增结算单位。编组配置军团、领袖和阵型。行为从兵种读取，换帅和变阵沿用原模式 |
| [规则求值](../Plugins/WarSimFramework/Source/WSFBattle/Public/Behavior/WSFBehaviorProfile.h) | 共享资产描述规则，成员各自保存命中规则和起始帧。过滤器、优先级、最短持续帧、打断和能力门禁共同给出移动、朝向、选敌和战斗意图。动态禁用优先于持续时间 |
| [战术执行](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFTacticalOrders.cpp) | 在布阵和交战共用 30 Hz 逻辑步内刷新槽位，通常每三帧按单位下标错开决策。领袖变化、授权变化、失去目标等情况使旧决策失效。直达受阻时优先沿用现有行军路线，必要时共享寻路器并缓存路点。运动学和战斗负责最终裁剪、推挤、射程、视野、弹道与伤害 |
| [接敌与冲击](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleKinematicsSystem.cpp) | 近战优先保留已接敌者的实际位置，后到者按稳定索引选择可用接触点。领袖转身攻击时保持行军阵型朝向。冲锋须以有效速度主动跑过自身直径，首次接触敌人即消耗冲势。上次接触的敌人阵亡或双方拉开至近战范围以外一个身位后，可以重新助跑。行为规则和实际执行动作分别记录 |
| [场景入口](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFBattleScenario.h) | 编组在军团、武将、地形和障碍全部就绪后统一校验，随后下达初始行军令。蓝图可变阵、换帅和调整能力，行为模式仅供查询。正式场景、沙盒和自动化共用入口 |
| [编辑器预览](../Plugins/WarSimFramework/Source/WSFEditor/Private/Scenario/WSFFormationDetails.cpp) | 直接调用运行时阵型生成器，允许旋转预览、模拟减员和编辑自定义槽位。校验器分别检查行为、阵型、编组以及剧本引用 |

**兵种与行为。** 多个兵种可以共享同一模式。编辑器校验、场景重开与战局初始化均检查模式的必需能力和兵种弹道。编组使用的候选兵种必须有有效绑定。运行时增援须与已部署的同名兵种一致。没有编组的旧兵种表可以保留空引用。临时授权和封禁只影响规则可用性，不更换模式。

**决策与执行。** `GetTacticalStatus` 提供只读快照。行为求值保存决策帧、命中规则、进入或维持条件以及首个满足的 Any 下标。运动学和战斗分别记录本步执行的移动、防御、实际攻击及其目标。[沙盒面板](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/WSFMarchSandboxHUD.cpp) 从快照和规则资产生成说明，不重复运行项目条件。受推发生位移、攻击冷却和军令覆盖可与原意图对照。

**身份和生命周期。** 资产用军团摆放编号，场景解析到本次战局。公开调用使用带会话世代的完整军团句柄和从零开始的原始编制下标。该下标在本局不复用。独立武将沿用武将句柄。紧凑槽号仅服务当前布局。主动卸任、在任、暂时脱队和阵亡分别对应 Unassigned、Active、Separated 和 Fallen。脱队按成员到自己应在槽位的误差判断，内外两个阈值避免频繁切换。阵亡后可手动指定继任者。战局通过 AddReferencedObjects 保持当前阵型和行为资产，重开时清空编组、临时授权和决策记忆。

**行军和交战。** 一组共用一位在任领袖，只接收一个集结点。将受令军团的外层偏移从目标扣除得到领袖终点，成员槽位由领袖位置叠加旋转后的两层偏移得到。普通领袖所在军团的外层偏移视为零，领袖自身保留原点。布阵期允许领袖减速等待、局部槽位临时收拢，最终按真实位置判断入槽。原始军团部署和旧式换阵入口拒绝改写已编组军团，应通过场景换阵。接敌开战时清除布阵目标，保留编组。交战中的新目标只覆盖受令队伍的移动方向，保留攻击冷却与硬直，敌我全场仍每步统一推挤。到达快照保留一个逻辑步，下一步恢复自主行为。溃逃、鸣金和进入追击或结算均解除战时行军。军令、撤退、溃逃和硬直仍受正式战斗规则约束。举盾按自身朝向抵御正面普通攻击，架枪使用驻定质量与冲锋反制。两项授权独立。未启用编组且使用旧兵种表的场景沿用原战斗流程。

**项目扩展。** 首选[场景配置和蓝图](Examples.md#配置领袖与队伍)。需要新的原子条件或动作时，项目模块可通过 `Simulation.GetBehaviorExtensions().RegisterCondition` 和 `RegisterAction` 注册本项目标签、所需能力和只读函数。动作回调只输出意图，返回 false 时继续尝试其他规则，仍经过内置通道授权。扩展表属于仿真实例，重开复用，项目卸载前传入空函数指针注销。不要在回调里直接修改仿真、访问真实时间或使用非确定性随机源。示例见[项目扩展测试](../Plugins/WarSimFramework/Source/WSFBattle/Private/Tests/WSFBehaviorProfileTest.cpp)。阵营 AI 继续负责宏观军令。当前战略军队与战果契约保持 0.2.0 的编制粒度。

#### 0.3.0 战斗、可见性与弹道

- **场景配置**　[障碍摆放](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFScenarioPlacement.h)按物理通道掩码分别控制移动、弹丸与视线，默认三者全开。只有显式要求贴合高度时才缩放模型。已有障碍可在布阵或交战的逻辑步之间启闭，运动体重叠时拒绝关闭相应通道，技能派发和步内回调期间禁改。处理通过后即刻刷新路线与可见性，已发出的弹丸保留。
- **视野**　[个人视线](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleSimulation.cpp)在远程索敌、选武器、掩护、冷却续瞄与实际出手时核验。沿用天气、昼夜照明与烟幕判定，再对地面上方 150 厘米的双方眼线查询 Vision 形状。山脊沿用原有可抛射越障规则。运动体直达、近身接触与弹丸命中分别判定。空间桶保存有效通道摘要，烟幕快速排除与逐格验证共用判据，环境变脏时保守检查。
- **受压退路**　[小队决策](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFSquadDecision.cpp)仅在受困重试、上一轮无方向且本轮常规退路全部被堵时，允许在纪律圈内沿边斜退。起步必须远离最近威胁，预估一个身位后与近敌的最小距离须增加。保持原有决策频率并复用邻域查询。
- **观察与对照**　[场景选项](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFScenarioAssets.h)默认使用原表，不启用诊断。TrajectoryOverride 只覆盖主队兵种表行已有的远程方式，bDisableScatter 只关闭本局普通远射的随机散布。bCombatInspection 供沙盒选用，定位对照通过现有移动和转身能力实现。正式战斗不依赖沙盒。新增字段取默认值时旧资产无需重存。
- **诊断成本**　[战局接口](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFBattleSimulation.h)的 ObserveCombat 只选择一个单位，普通攻击结算同时记录出手检查点、轨迹和首个受害者。观察编号只关联该次出手，不参与选敌、随机数或确定性摘要。未开启时不收集路径。换人或下一次出手时替换旧样本。配置、表现与验证方法见[靶场](Examples.md#03-战斗与弹道)。

#### 战斗管线

- **`Rules/`（`WSFBattleContracts.h`）**：`UWSFBattleRuleConfig` 可热调软规则资产与单局输入/输出契约。
- **`Formation/`** 负责方阵、锋矢和疏阵的槽位排布。战前拖动军团或切换阵型时，先按实际碰撞半径逐兵校验候选位置，全部合法后才提交。战中变阵由单位逐步归位。增援、部署和变阵均检查队内槽距。初始快照保留宿主布局，`GetInitialOverlapCount()` 统计初始化时相交的单位对。战前提交新位置后立即刷新光照和视野。
- **`Kinematics/`** 按移动标签、最大爬坡高差与实际碰撞半径分组复用双向流场。兵种坡角默认值 -1 沿用 150cm 高差，地表抓地力默认 1，非正通行代价禁止进入。推挤按双层空间哈希检索相交圆盘，隔障交互使用 `CanInteractLocally`，常规位移经 `ClipMotion` 裁剪。动态造障按单位顺序预留逃逸出口，任一单位无合法落点时取消本次放置。
  - 地表变化导致当前位置禁行时，使用 `PlanEscapeToTargetField` 搜索合法落点。临时通行范围限于已重叠的禁行地表和不超过当前圆盘覆盖最大水深的液态深水，保留水工设施、几何障碍和坡度限制。每帧按移速向出口移动，无出口时停留。
  - 零半径走廊用 DDA 逐格检查静态与动态禁行，穿过公共顶点时同时检查两侧格子。正半径实体按扫掠胶囊体检查禁行格。
- **[战斗结算](../Plugins/WarSimFramework/Source/WSFBattle/Private/Combat/WSFBattleCombatSystem.cpp)** 在每个逻辑步比较弹道障碍、地表和敌人躯干的最早接触。地表按格心和格边分段，检查双线性高度与射线之间的最小净空。平射另查阻挡材质，抛射上升段也检查实体，下落段检查单位和水面。普通抛射初速度按固定步重力积分反解。比较受击防区、生命和按初始编制归一化的士气变化。
  - 远程索敌按最大高差加成和顺风加成计算候选范围。精确筛选、冷却期目标保留与只读射程查询共用双方所在格的相对高差，只有抛射计算正向风力投影。整体平移地形高程不会改变射程。
  - 平射、下落接触、落地单体和范围效果统一用 `QueryOverlappingDiscs` 获取候选。查询只提供效果自身包络，空间哈希按目标实际半径扩展，后续几何判定沿用同一接触余量。
- **`Skills/`**：战前军师技与战中武将技统一多轨时间轴执行器（受击覆盖率封顶士气震慑、环境联动、原机位顿帧压暗）。
- **`AI/`**：`IWSFBattleAIDirector` 可插拔战术 AI 接口与默认演义对手 AI 实现（含开场技能预热窗口与战术目标评估）。
  - 默认军令、方阵索敌与流场目标共享军团和武将的可见性。目标出现或消失时使流场失效，下一次移动前重建。无可见目标时保持军令，进军部队沿战场纵深搜索。
- **`Simulation/`** 协调帧管线和单局结算。鸣金后单位向己方边界移动，越线后退出在场集合。`bAlive` 表示在场且存活，`bWithdrawn` 表示已经撤出。军团 `AliveCount` 统计在场士兵，`GetTotalAliveSoldiers` 和战后生还人数包含已撤出士兵。撤出的武将不参与俘获判定。
- **世界子系统** 先用时钟副本计算每个渲染帧的可执行步数，再按实际执行步数提交逻辑帧号。顿帧按真实时间消耗，结束后只用剩余时间推进仿真，进入结算立即停止。
  - 每局独立持有规则。传入的规则资产作为模板复制，局内调参随重开复位。暂停、常规倍率、手动减速和技能瞄准分别记录，两种减速均解除后自动恢复常规倍率。阶段切换或施法资格失效时由控制器取消瞄准。

### 3.5 `WSFBattleView` 与 `WSFSandbox`（纯净表现 vs F1~F5 透视调试沙盒）
- **`WSFBattleView`**：内置 `UDynamicMesh` 动态地形水体渲染、`IWSFSoldierRenderBackend` 可插拔士兵渲染后端接口（内置分批 `UInstancedStaticMeshComponent`，可与 VAT 士兵和 `ACharacter` 武将混合绘制）、锁定水平偏航角（`Yaw = -90°`）的宽幅横轴镜头与 `0.1x` 子弹时间瞄准控制器。
  - 每次新战局创建后，宿主可按兵种行名调用 `BindTroopVisual`。网格原点位于足底，正 X 向前。材质第 0 槽使用兵种的 VAT 材质，按实例读取通道 0 至 3，依次为战斗逻辑秒、动作枚举、左右侧（0 / 1）、单位序号。动画纹理、帧区间与采样逻辑由宿主材质提供。
  - 按完整武将句柄调用 `BindHeroVisual`，配置骨骼网格、可选动画蓝图和技能蒙太奇。角色禁用移动与碰撞，位置、视野和动画时间缩放跟随仿真。资源仅在显式绑定时同步加载，建议宿主提前加载。未绑定单位沿用几何表现，重开或切换后端时销毁旧批次和角色。
- **`WSFSandbox`**：承载战术测试 HUD、实时改规则/变天/刷兵抽屉，以及 **`FWSFBattleVisualDebugger` 五层快捷键透视层**（支持键盘 `F1~F5` 或右上角 Sandbox 抽屉按钮开关）：
  - **`F1`**：单位 2.5D 碰撞体积圆、朝向箭头与驻定/冲锋/受围/硬直质量态染色；
  - **`F2`**：军团锚点、阵型目标槽位点与单兵归位弹簧牵引线；
  - **`F3`** 根据所选军团的移动体和通行组区分禁行格、可站立但无路径的格子和可达斜坡。流场失效时只显示禁行格，等下一次逻辑重建后恢复方向箭头。
  - **`F4`** 显示三维弹道、当前目标连线和军团平均基础射程圈。紫线表示单兵面向当前目标时的额外射程。
  - **`F5`**：子夜篝火/火海/火把营动态照明热力网格与夜战视野边界。

### 3.6 战略层当前边界

`WSFCampaign` 声明集团军和据点的强类型句柄。只有据点提供与空间节点的显式双向映射，完整保留 32 位槽位和 32 位世代。业务代码不得只用槽位复建动态据点。空间图与城建网格由 `WSFSpatial` 提供。

- **时段与行军**。每时段先推进各城施工和产出，再处理自主目标选择、补给及行军。沿有向道路按加权代价消耗时段，在节点重新寻路。同一路段按统一方向求两军进度交点，先处理到达或相遇中更早的事件。相遇冻结战略时钟，保存剩余行军时间。
- **城建与粮道**。建造入队立即占地并扣费，单城一支施工队。完工当期产出，邻接只统计已建成的四向相邻建筑，每栋只计一次。粮道从友方仓库沿可达己方据点向出发地输送，每期选择代价最低的一座仓库，断粮倍率可配。自动行军按最低代价选择可达敌城，同代价依次按据点句柄裁决。
- **战略与战斗**。`PrepareBattle` 填充阵营、编制、武将、战略累计时段与锁定时辰，宿主提供规则、地形和技能映射。战报需与当前遭遇序列、双方编制及战前人数匹配。胜方续行，败方退回安全据点，无处可退则解散。成长由每战经验和升级阈值控制，默认交给宿主。
- **存读档**。`Save` 和 `Load` 在内存中处理带版本、长度和 CRC 的完整快照，文件槽位由宿主管理。读档在临时状态中复建图索引、核对占地与世代、重验相遇双方，成功后整体替换。

`WSFCampaignView` 的 `AWSFCampaignPawn` 封装战略仿真和镜头。道路与军团共用同一条二次曲线，反向移动只反转进度。按实际经过的路段插值，接敌立即显示接触位置。城建按网格占地和旋转方向预览，预览与提交共用战略层校验。表现层只通过命令修改状态。

宿主 `AWSFDemoCampaignGameMode` 提供可选战略演示。接到 `OnEncounter` 后，宿主按当前遭遇生成战场，切换视角并订阅结算。仅在 `SubmitBattle` 接受序列号及战报后恢复战略地图。战术表现对象、演示剧本、存档槽和快捷键均由宿主管理，战略视图不依赖战场表现和调试模块。

### 3.7 回归与确定性边界

六个仿真模块的头文件和实现文件均接受禁用函数扫描，实现文件还检查确定性浮点作用域。开局种子派生两条独立的 `FWSFDeterministicRng` 流，分别用于战斗与环境。相同输入的逐帧回归覆盖同一平台的双实例，跨平台一致性仍需多架构实测。

---

## 4. 自底向上“逐模块精细打磨”路线表

1. **阶段 A（已封板）：`WSFCore` & `WSFSpatial`** —— 确定性随机数流与状态快照校验、大体积兵种多格通行半径（Clearance）、流场拐角丝滑度、异构半径空间哈希、2.5D 视线遮挡精度与多线程只读安全。
2. **阶段 B（已封板）：`WSFEnvironment`** —— 地形形变、水文与冰面、天气照明、地表元素反应及跨模块状态同步。
3. **阶段 C（已封板）：`WSFUnit`** —— 核对兵种能力、武将成长修饰器、技能时间轴与配表校验，追踪配置从资产到战斗结算的完整路径。
4. **阶段 D（已封板）：`WSFBattle` + `WSFSandbox`** —— 借助 `F1~F5` 透视层逐项调校阵型保持度、骑枪碰撞反馈、弹道散布、士气曲线与不同性格的敌将 AI。
5. **阶段 E（已封板）：`WSFBattleView` & `WSFEditor`** —— 升级 VAT+ISM 士兵与 `ACharacter` 武将混合渲染，落地 `FAssetEditorToolkit` 3D 技能时间轴可视化编辑器。
6. **阶段 F（已封板）：`WSFCampaign` & `WSFCampaignView`** —— 落地 2D 城市建设与点线战略大地图全流程闭环及毫秒级存读档。
