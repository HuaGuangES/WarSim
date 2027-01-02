# WarSimFramework 人工维护与重构计划

基线为 `0de749b`，0.3.0，11 个模块。范围限插件、独立测试、复验工具与文档。保留空白宿主，使用内存数据和临时世界。默认玩法只作为兼容基线，禁止通过新增关卡或硬编码题材来解决接入问题。

## 日常开发与验收

验证范围遵循 [AGENTS.md 的分级验证](../AGENTS.md#分级验证)。编辑器打磨默认 L1，同一轮调整合并构建和试用。修改笔刷输入时重点检查落笔、组合键和撤销，修改数据交换时增加导入失败和往返验证。阶段收尾统一做 L3 回归，复用覆盖相同代码与配置的结果。

## 阶段与验收

| 阶段 | 交付 | 重点验证 |
| --- | --- | --- |
| R1 正确性 | 遭遇兵种校验使用真实来源表；资源整包支付拒绝非法条目；换局清理观测；隔离玩家、AI 与观察者身份；消除自定义标签的子串误判 | 空表与异表、重复和乱序、换局成功与失败、交换军团编号、历史标签与未知标签 |
| R2 精简 | 删除无调用的私有代码，核查测试探针、构建依赖和过期说明。保留外部宿主可能使用的接口与旧资产字段 | 非 Unity 构建，编辑器资产注册与校验，公开入口仍可用 |
| R3 唯一写入点 | 统一阵亡与怒气提交，复用索引堆操作，明确渲染后端清理职责 | 多来源伤亡、顺序、路径同值裁决、后端切换 |
| R4 内部拆分 | 分解移动、攻击长函数，拆战局职责、战术与行军、空间查询及大型沙盒面板 | 保持遍历、浮点和随机调用顺序，战斗逐步指纹对照 |
| R5 公共接口 | 按用途拆数据头，减少传递包含，保留旧入口。对混合目标键和复杂谓词集中命名 | 独立头依赖、UHT、非 Unity、生命周期和反射兼容 |
| R6 装配与工具边界 | 复用场地输入校验和部署逻辑，场景命令归口，调试输入移回沙盒，评审并验证 Shipping 裁剪 | 预设与战略名单、默认和无沙盒输入、发布配置及开发性能窗口 |
| R7 收尾 | 整理接口、变更与迁移说明，重新验收独立插件与空白宿主 | 双宿主、BuildPlugin、独立运行与三轮串并行对照，见 [S-01](S01.md) |
| R8 合入前修复 | 依据军团占地调整战略遭遇的默认阵心，保留显式分队配置 | 大编制、随军武将、异构兵种、场地不足后重试及默认平原 |

上表 R1～R8 为重构阶段记录。执行 L3 回归时先检查差异和插件边界，编译 WarSimEditor，再以 D3D12 离屏执行 WarSim.M1、WarSim.M2、WarSim.Performance。检查发现数、逐项结果、错误与退出码，记录实际值。上一阶段未通过先修复。涉及公开契约、数据语义和模块边界的改动单列影响与兼容方案。行为保持型重构比对串并行指纹，缺陷修复说明允许变化的范围。阶段记录见[交接看板](Roadmap_Status.md)，本地日志留在忽略目录 Saved 下。

## 已有宿主升级检查

请将插件与宿主一同重编。本轮保留 11 个 UE 模块，未要求重建资产或换存档版本。验证覆盖本仓库的空白宿主与独立模板，使用自定义模块、蓝图和旧数据的项目还应检查以下内容。

| 遇到的情况 | 处理方式 |
| --- | --- |
| 已有地形关卡或模板 | 新插件可直接打开旧包，再次保存时自动写入[紧凑高度场](../Plugins/WarSimFramework/Source/WSFSpatial/Private/BattleField/WSFBattleFieldSerialization.cpp)。需要回退旧插件时，使用转换前保留的包。编辑器包格式的版本与游戏存档版本分开管理 |
| 宿主调用旧的 `GetTerrainRenderer()` 或绑定兵群地面 | 改用 `GetTerrainSurfaceComponent()`，包含[地形显示组件头文件](../Plugins/WarSimFramework/Source/WSFBattleView/Public/Terrain/WSFTerrainSurfaceComponent.h)。[兵群的 FResolveDisplayGround](../Plugins/WarSimFramework/Source/WSFBattleView/Public/Rendering/WSFBattleCrowdRendererActor.h) 返回 `UWSFTerrainSurfaceComponent*`。绑定负责更新的宿主 Actor，接管时允许返回空，恢复后重新获取。大纲聚焦和植被查找直接用宿主。战时 Actor 蓝图接口不变 |
| C++ 依赖过去由插件间接启用的功能 | 按实际使用声明 EnhancedInput、CommonUI、Niagara 或 GeometryProcessing 插件及所需模块。查看[构建描述](../Plugins/WarSimFramework/WarSimFramework.uplugin)。Shipping 目标移除沙盒依赖与沙盒 HUD、模式的配置引用 |
| 引用场景摆放、场景预设或行军快照后出现不完整类型 | 操作战局时直接包含[仿真入口](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFBattleSimulation.h)，实例化规则时包含[战斗契约](../Plugins/WarSimFramework/Source/WSFBattle/Public/WSFBattleContracts.h)，需要地表配置时包含[地表定义](../Plugins/WarSimFramework/Source/WSFEnvironment/Public/Terrain/WSFTerrainProfile.h)。两份旧汇总头仍可用，拆分前后的反射类型路径保持一致。按需依赖见[公共接口表](Architecture.md#公共战斗接口维护轮-r5) |
| 自动化引用了已删除的开发探针 | `WITH_DEV_AUTOMATION_TESTS` 下移除了 `bSkipReform`、`bSkipSupport`、`bSkipCover`、`ReformSteps`、`SupportAssignments` 和 `WasStoppedByDiscipline`。改为构造实际输入，断言军令、移动、交战或伤亡结果。原有正式接口不依赖这些成员 |
| 旧表可以加载，整包支付却失败 | 检查余额和开销两边的非法标签、重复和乱序。先按项目规则合并同一资源，用[账本](../Plugins/WarSimFramework/Source/WSFCore/Public/Types/WSFTagValueMap.h)的 `SetBalance` 构造有序条目。失败不自动修档、不扣款 |
| 切换天气或施加元素后效果不同 | 优先使用原生标签及其后代。旧别名按完整末级名称识别，例如 `Storm` 表示降雨，`Sandstorm` 不会误触发。对照[天气](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Weather/WSFWeatherSystem.cpp)与[元素](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Elements/WSFElementReactionMatrix.cpp) |
| 遭遇预设原先只提供地形 | 校对环境、规则、水区、真实出征兵种、武将与出生净空。独立野战和同世界内嵌地形读取战斗入口同级关卡的墙和门。兼容旧外链战略背景时继续使用预设。战略时刻、种子和军团来源保持不变，默认适配将参战玩家映射至左侧。手动接入须明确自己的阵营与观察者 |
| 战略遭遇的入场位置改变或默认平原拒绝入场 | [默认部署](Architecture.md#战略遭遇默认部署维护轮-r8)按实际占地调整两军阵心。需要固定位置时配置分队偏移，确保双方在场地内且互不重叠。默认平原也会拒绝越界和冲突，放不下时可提供更大场地或拆分军团 |
| 换局后观察丢失，或快捷键不响应 | 按战局版本重新选择观察单位。宿主可自行调用控制器的图层接口，默认 F1～F5 绑定随调试 HUD 挂载，挂载期间修饰组合也会被消费。场景存在时，沙盒开战、变阵与军令服从该场景的校验和通知 |

为兼容宿主，保留四个旧的 `Sandbox` 转发入口。新增调用直接使用 `SpawnSquad`、`ApplySurfaceElementCircle`、`DeformTerrainCircle`、`BreachObstacleRect`。另保留旧预设的反射字段，显式预检仍检查灯格，正式启动不依赖调试灯格。

## 维护入口

**地形显示生命周期**　[关卡地形](../Plugins/WarSimFramework/Source/WSFScenario/Private/Terrain/WSFTerrainActor.cpp)按需注册显示组件，分块与植被实例均为同一宿主的临时组件。不要把宿主标为仅编辑器可见，也不要将派生组件加入实例保存列表。单独撤下管理组件时同步销毁其创建的网格。显隐检查用 D3D12 [TerrainGameView](../Plugins/WarSimFramework/Source/WSFEditor/Private/Tests/WSFTerrainGameViewTest.cpp) 查询场景代理，另用 [TerrainPlay](../Plugins/WarSimFramework/Source/WSFEditor/Private/Tests/WSFTerrainPlayTest.cpp) 检查重复 PIE。关卡保存和重建见 [TerrainPlacement](../Plugins/WarSimFramework/Source/WSFEditor/Private/Tests/WSFTerrainPlacementTest.cpp)。

**地形显示后端**　改动[规则索引](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainGrid.cpp)、[光栅代理](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainSceneProxy.cpp)或[高度与法线采样](../Plugins/WarSimFramework/Shaders/Private/WSFTerrainSurface.ush)时，保持格心、半格端点、父级三角面和共边系数的 CPU 与 GPU 约定一致。快照应当可以独立恢复，异步渲染命令不能引用可变场地或组件。宿主材质和各渲染通道共用[地形顶点工厂](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainVertexFactory.cpp)。触及这些约定时重跑 [T17 回读、实景和规模测试](TerrainVF.md)。

**地表绘制与战局装配**　[笔刷](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainPaint.cpp)从变化的像素反推格心，导入、预览和装配共用[地表烘焙](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Terrain/WSFSurfaceBake.cpp)和[属性规则](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Terrain/WSFSurfaceBlend.cpp)。旧图在加载时从底色和权重自动更新缓存。检查绘制、撤销与导入后格心配方一致，保留首次绘制前的底色。接入导航时使用相同的扩展代价表和抓地力表。复测方法见 [T19](TerrainSurfaces.md)。

战斗状态由同一个仿真实例持有。下表按修改需求列出读代码的顺序。各实现仍在原模块内，跨阶段的临时结构不进入存档，也不作为宿主扩展协议。

| 需要修改 | 建议从哪里开始 | 必须保持的顺序 |
| --- | --- | --- |
| 切换战局、开局与增援 | [开局预检](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleInitialization.cpp) → [单位编制](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleRoster.cpp) | 预留句柄，严格模式下预检军团槽位。通过后才替换旧局，先军团后武将。场景在水区和障碍入场后再检查整场净空 |
| 固定步与战报 | [调度和 GC](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleSimulation.cpp) → [阶段与结算](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleSettlement.cpp) | 区分在场、撤出和阵亡。判定双方战力后再检查超时 |
| 视野与环境变化 | [环境桥接](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleEnvironment.cpp) → [阵营视野](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleVisibility.cpp) | 批量刷新可见性后再索敌，单次出手仍检查个人眼线 |
| 军令与行军 | [请求与预览](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFSquadMarch.cpp) → [路线刷新](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFMarchRoutes.cpp) → [推进和到达](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFMarchProgress.cpp) | 整批校验后提交。并行工作区按军令独占，实际移动按当前障碍裁剪 |
| 编组战术 | [军团调度](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFTacticalOrders.cpp) → [槽位](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFTacticalSlots.cpp) → [决策](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFSquadDecision.cpp)与[主敌选择](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFSquadEngagement.cpp) → [意图](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFTacticalIntent.cpp) → [纪律](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFTacticalDiscipline.cpp) | 同一军团先发布槽位，再采集和下达意图。暂停预览不得消耗前进、后撤或路线进度 |
| 单位运动 | [运动管线](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleKinematicsSystem.cpp) → [速度与转向](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFUnitMovement.cpp) → [接触与冲撞](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFUnitCollision.cpp) | 主动移动和推挤后的障碍裁剪都要保留，推挤按原顺序提交 |
| 攻击与伤亡 | [近战和伤害](../Plugins/WarSimFramework/Source/WSFBattle/Private/Combat/WSFBattleCombatSystem.cpp) → [远射](../Plugins/WarSimFramework/Source/WSFBattle/Private/Combat/WSFRangedAttack.cpp) → [弹道](../Plugins/WarSimFramework/Source/WSFBattle/Private/Combat/WSFProjectileSimulation.cpp) → [阵亡与怒气](../Plugins/WarSimFramework/Source/WSFBattle/Private/Combat/WSFBattleCasualties.cpp) | 近战与发射按单位交错执行。之后推进在途弹丸，含本步新弹。阵亡最多提交一次，怒气逐次按存活名单计算 |
| 障碍查询 | [索引](../Plugins/WarSimFramework/Source/WSFSpatial/Private/BattleField/WSFObstacleField25D.cpp)、[净空](../Plugins/WarSimFramework/Source/WSFSpatial/Private/BattleField/WSFObstacleClearance25D.cpp)、[运动裁剪](../Plugins/WarSimFramework/Source/WSFSpatial/Private/BattleField/WSFObstacleMotion25D.cpp)、[射线](../Plugins/WarSimFramework/Source/WSFSpatial/Private/BattleField/WSFObstacleRaycast25D.cpp) | 几何与索引仍属于同一个障碍场。只读查询不得改写共享缓存 |
| 调试面板 | [控件入口](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/SWSFBattleTacticalOverlay.cpp)、[技能与军令](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/SWSFBattleTacticalDeck.cpp)、[命令提交](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/SWSFBattleTacticalCommands.cpp) | 控件统一管理绑定和重开刷新，按钮不缓存上一局的技能槽 |

[战略会话](../Plugins/WarSimFramework/Source/WSFCampaignView/Private/WSFCampaignSession.cpp)负责启动、暂停与恢复。[战略快照](../Plugins/WarSimFramework/Source/WSFCampaign/Private/WSFCampaignBattleSetup.cpp)提供原始阵营顺序，[遭遇装配](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignEncounter.cpp)处理宿主身份和预设，[战报回写](../Plugins/WarSimFramework/Source/WSFCampaign/Private/WSFCampaignBattle.cpp)接收合并后的原始军团结果。自建桥接若直接调用 `PrepareBattle`，须自行决定玩家和观察者的位置。

排查战术目标时先看 `ObservedUnit`。独立武将没有所属军团，即使已被观察，`EnemySquad` 也可以是 `INDEX_NONE`。内部目标键和数组下标仅在当前战局有效。

## 人工维护规范

**水文与动态水面**　只读查询使用 `ReadMapEnvironment()`，跨逻辑步重新获取数组视图。旧接口 `GetMapEnvironment()` 会收回在途任务，当前会话改走同步求解。更改通行代价候选块、活动位或天气存量时，对照[跨帧副本](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFMapWaterWork.cpp)检查退水、退出泥泞和取消后重算。修改[显示水源](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFWaterSource.h)的流向、干岸或透明度公式时同步检查[水面计算着色器](../Plugins/WarSimFramework/Shaders/Private/WSFWaterUpdate.usf)。[GPU 读回](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFWaterGPUShaderTest.cpp)和[跨块拓扑](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFWaterSurfaceTest.cpp)需要 D3D12 验收，NullRHI 只能核对 CPU 回退。

**水循环扩展**　[分区供水、冰雪与河段](Architecture.md#同城水循环-e7e12)改动后，同时检查收支、配置校验、存档分版、指纹、分帧镜像及容量统计。基础水情仍写四版，新增反射字段时核对旧版过滤。修改地表颜色要核对后台预计算、格心和半格图、快照、光追，以及中途追步时的 RGBA 历史。地面 A 的约定见[湿土和泥泞](TerrainIO.md#湿土和泥泞)。

**流域实图**　[场景设施](../Plugins/WarSimFramework/Source/WSFScenario/Private/Terrain/WSFWaterFixture.cpp)只观察已经发布的水情，控制与镜头在[流域演示](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Water/WSFWaterTour.cpp)。切换冬季后复位，既要检查冰厚数组长度，也要检查发布态和工作副本的实际分配容量。修改[植被更新](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFVegetationRenderer.cpp)时用 `WaterPlants` 统计跨帧发布开销，注意当步的同步发布已计入土壤更新。农业按时段增量核算，入口限流要核对在途与待排两笔水量，参见[战略用水测试](../Plugins/WarSimFramework/Source/WSFCampaign/Private/Tests/WSFCampaignWaterTest.cpp)。

**水文内存与湿色**　按 [W17～W24](Architecture.md#水文资源与湿色-w17w24) 分开查看 `WaterPipeline`、`WaterSoil`、`WaterSurface`。后台湿色时间单列。工作区、底色缓存、上传暂存、RHI 常驻和编辑器进程分别比较。修改端点布局时检查全干回收、重新注水、边角采样、扩缩容和单端点切换。只有已冻结的地床和底色可跨线程共享。

**地形预算与拾取**　[网格拓扑](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFBattleGroundTopology.cpp)只负责预分配前的档位统计和全图建网。细分模板变更要同时复核面数、半格边界、拾取回退和无水重开。[战局网格刷新](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFDynamicBattleTerrainActor.cpp)允许只有地面。首次水面出现时独立初始化颜色、法线和索引，无需重烘地面碰撞。形变时即使顶点总数不变，也要按新面片位置重建水网。

**城建与读档**　[战略存档](../Plugins/WarSimFramework/Source/WSFCampaign/Private/WSFCampaignSave.cpp)使用定序属性。保留旧版字段顺序，二版按成员所属结构与字段名跳过新增的 Ground 和 ArrivalFrom。修改战报、场地版本或会话接管时，同时检查 [CityEncounterSession](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFCityEncounterSessionTest.cpp) 的首次通知、取消、重开和自然结算分支。新增自动化测试类名要在各模块间保持唯一。已有叶节点下新增同名前缀的子项会使原用例在 UE 发现列表中消失，例如水文预览和流域演示应保留同级名称 `WaterPreview` 与 `WaterPreviewTour`。执行完整套件后用 `CheckRegression.py --host main` 对照源码声明。

**植被与游戏目标**　[内置植被网格](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFVegetationMesh.cpp)创建 `FStaticMaterial` 时只传材质和槽名。带导入槽名的三参数构造在游戏目标不可用。修改运行时网格时同时编译 WarSim 和 WarSimEditor。

**分布与贴地**　开局预检后冻结各株的筛选结果。场景阶段回调仍可能在首帧前改变地形，表现层应按高程版本重采高度，保留原来的株位和实体阻挡。水文更新不应引发整图植被刷新。参见[分布冻结与高程版本测试](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFVegetationTest.cpp)。

**离屏视口初始化**　[地形模式输入测试](../Plugins/WarSimFramework/Source/WSFEditor/Private/Tests/WSFTerrainModeTest.cpp)使用真实编辑视口和引擎输入路由。关卡视口仍为 0 × 0 时，在聚焦前调用 `SetInitialSize`。切页后重新发送移动事件，先核验中心射线，再验证 Alt 反向雕刻及撤销。已有尺寸的视口不调整。

**大图复测**　[笔刷计时用例](../Plugins/WarSimFramework/Source/WSFEditor/Private/Tests/WSFTerrainBrushTimingTest.cpp)按档退出预览并间隔数帧再加载下一张，给渲染线程时间释放旧资源。一次更新内连续创建多张大图会把未回收的显存计入后续测试。具体参数见[规模实测](TerrainScale.md)。

**地形显示与验收**　修改[投影选档](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainChunkSelection.cpp)、[接缝与预算](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainChunkLOD.cpp)或贴地时，先用[离线原型](../Tools/Tests/CheckTerrainLOD.py)核算布局，再跑 `WarSim.M2.BattleView.TerrainLOD` 与场景、编辑器回归。留意最后半格、尺寸刚好整除 64、同一粗格连接多条细边、干坡穿水和预算不足。游戏线程获取 UObject 与网格地址，独立分块可并行写网格，完成后再由游戏线程统一通知组件。相机测试须同时覆盖投影、分辨率、视野边缘和正交缩放。性能对照保持相同的实际 PIE 视口尺寸，详见[实测说明](TerrainScale.md)。

**关卡地形归属**　[当前关卡服务](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainLevel.cpp)统一检查编辑器交互与 MCP 修改目标。仅 [Actor 工厂](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainActorFactory.cpp)的拖放预览使用临时引用，正式放置时复制。旧版外链主动迁移后才能画笔编辑。关卡内地形不能带独立资产或临时标记，保留库和材质的外部引用。战场按入口关卡取图，城市流送遵循[城市关卡说明](CityBattle.md)。

**UE 5.9 资产保存窗口**　最近创建目录可能是带尾斜杠的宿主内容根，直接转换为包目录会触发内容浏览器的路径检查。地形面板用 [SuggestTerrainAsset](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainToolkit.cpp) 先转换完整包名并生成唯一名称，再取父目录交给显式指定目录的 `CreateAssetWithDialog`。需要专用初始化的资产选择器显式设 `AllowCreate(false)`，保留专用创建按钮。回归见 [TerrainField.AssetDirectory](../Plugins/WarSimFramework/Source/WSFEditor/Private/Tests/WSFTerrainFieldTest.cpp)。

1. **从入口能读懂执行顺序。** 一个函数负责一件可描述的事。先写清校验、准备、提交、通知的边界。长于 150 行的函数或超过 800 行的文件优先复核职责，不按行数机械切分。连续算法、测试矩阵和反射声明可保留完整结构。
2. **用中文说明约束。** 文件说明职责与相邻模块分工，公共类型说明所有权和有效期，命令说明可用阶段、失败是否保留旧状态和重入规则。算法解释先后顺序、输入快照、写入范围、失效条件及为什么需要重复检查。修改时同步核实并汉化所在职责的英文说明。保留 UE 标识符和版权声明。
3. **名字消除歧义。** 区分句柄、编号、下标和世代，区分世界厘米、格号、度、弧度、秒、逻辑步和环境刻。混合编码只在一个位置转换。布尔量写清哪一侧生效，复杂条件拆成有名称的判断，保留短路顺序。
4. **让断点有用。** 多次赋值、释放、错误返回和通知分行写。避免多层三元表达式、冗长捕获与跨屏缩写。简单返回可以简写。先复用私有纯函数或现有入口，再判断是否需要新类型，不用宏掩盖控制流。
5. **限制写权限。** 同一状态变化集中提交，调用方保留来源特有的计算。临时缓存由调用方或会话持有，热路径避免逐单位分配。新仿真实现保留确定性浮点作用域，保持同值排序和归并顺序。跨帧 UObject 明确上报 GC。
6. **保证可替换性。** 宿主提供内容与身份，场景负责装配，仿真负责结果，表现与调试不能决定正式运行的必要条件。删除前检查 C++、UHT、蓝图、配置、序列化和外部使用者。公开 API 优先兼容旧调用，涉及破坏性变化单独评审。
7. **让测试说明行为。** 一个用例写明前提、动作和可观察结果。覆盖失败不污染旧状态、重复调用、边界值与会话重建。按职责提交，机械迁移与逻辑变化分开；每阶段更新变更、验证结果和遗留风险。
