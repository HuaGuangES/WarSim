# WarSim & WarSimFramework — 研发进度与跨端交接看板

> 最后更新：2026-12-16
> 当前状态：`WSFCore`、`WSFSpatial`、`WSFEnvironment` 和 `WSFUnit` 已正式封板。当前评审 `WSFBattle`。验收基线为 `codex/review-fixes-20261215` 工作区，UE 5.9 Win64 Development 独立副本项目模块编译通过，M1 共 20 项、M2 共 56 项无头测试全部通过，其中 Unit 和 Environment 专项各 20 项。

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

## 2. 现有自动化测试回归基线（76 / 76 全绿）

2026-12-16 本地审查分支完成句柄反射、源码审计覆盖、跨场净空缓存、流场导向、正交通道、动态造障、异构推挤、兵种通行、冰封决堤、烟雾和火把视野、残局 AI 修复。战斗和环境分别使用确定性随机流，旧种子的具体战况可能变化。

每次核心重构或模块打磨后，均须保持以下测试套件 100% `Result={Success}`（并随打磨继续扩充新用例）：
1. `WarSim.M1.CoreClockAndAttributes`
2. `WarSim.M1.CoreDeterminismHandlesAndTagModifiers`（`WSFCore` 确定性随机流、跨架构纯多项式三角函数、UTF-8 状态指纹、世代对象池、引用计数标签与限时/覆写修饰器测试）
3. `WarSim.M1.PluginPurityAndDeterminismAudit`（插件 10 模块零 `/Game/` 硬编码污染 + 六个仿真模块的禁用函数、浮点作用域及扫描覆盖校验）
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

长局测试使用小型战场，验证 2700 帧超时结算和人数守恒。无头命令额外传入 `-NullRHI -WSFTestGC` 时在第 1800 帧执行全量垃圾回收并验证资产存活。本次已启用。1600 人 Demo 仍使用独立的短时回归。

---

## 3. 当前激活任务（无缝接力点）

### 当前节点

1. 上一轮已在 PIE 观察 F3 流场、F5 夜战视野、寒潮后决堤及全军冲锋。同期其他游戏和后台节流影响采样，帧耗时不作性能基线。功能搭建阶段优先保证算法、内存使用与实现策略合理。
2. 本轮战略图改用 `GetNodes`、`GetEdges` 只读视图，删除 `FindNodeMutable`，更新经 `AddOrUpdateNode`、`AddOrUpdateEdge` 或 `SetNodeOwner` 完成。存档字段名保持不变。当前运行中的编辑器未加载本轮修改，后续 PIE 前需重新编译并启动。
3. 2026-12-16，`WSFSpatial` 与 `WSFCore` 采用相同封板约定，详见 [架构总蓝图 §3.1](Architecture.md)。跨架构重放与实机性能继续跟踪。
4. `WSFEnvironment` 封板前 6 组问题已修复并纳入正式测试。验收覆盖插件纯净度与确定性静态审计、同种子重放、长局强制 GC 及环境专项回归。后续 PIE 重点观察雾天视距、名牌、固定光源与水火反应，跨架构重放仍待独立平台验证。
5. 2026-12-16，`WSFEnvironment` 正式封板，遵循 [架构总蓝图 §3.2](Architecture.md)。
6. 2026-12-16，`WSFUnit` 正式封板，遵循 [架构总蓝图 §3.3](Architecture.md)。下一步评审 `WSFBattle` 的战局生命周期、帧管线与结算。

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

## 4. 后续打磨排期（第 3 ~ 6 站）

- **第 3 站（已封板）**：`WSFUnit`（兵种物理质量与克制参数、武将成长修饰器、技能时间轴、CSV/JSON 导表与校验管线）
- **第 4 站（当前评审）**：`WSFBattle` + `WSFSandbox`（结合 `F1~F5` 深度打磨阵型弹性、骑枪冲锋碰撞手感、3D 弹道散布、士气博弈曲线与多样化性格敌将 AI）
- **第 5 站**：`WSFBattleView` & `WSFEditor`（升级 VAT+ISM 士兵与 `ACharacter` 武将混合渲染后端；开发 `FAssetEditorToolkit` 3D 技能多轨时间轴编辑器）
- **第 6 站**：`WSFCampaign` & `WSFCampaignView`（点线战略大地图行军/粮道/时辰推进、2D 城建内政闭环、大地图切入单局战场数据桥接与毫秒级存读档）
