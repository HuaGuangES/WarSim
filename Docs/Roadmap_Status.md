# WarSim & WarSimFramework — 研发进度与跨端交接看板

> 最后更新：2026-12-12
> 当前状态：**第 1 站上半程 `WSFCore` 深度打磨与全中文注释汉化已完成（10/10 自动化测试全绿），下一步进入第 1 站下半程：`WSFSpatial` 空间与寻路模块深度打磨。**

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
  - 将 `WSFHandleTypes.h` 彻底提纯为强类型 64 位世代句柄生成宏（`WSF_IMPLEMENT_ID_HANDLE_BODY` / `WSF_IMPLEMENT_RAW_ID_HANDLE_BODY`），将全部 6 个业务实体句柄按归属下放至领域模块（`WSFUnit`: `FWSFFactionId` / `FWSFHeroId` / `FWSFSquadId`；`WSFEnvironment`: `FWSFObstacleId`；`WSFCampaign`: `FWSFArmyId` / `FWSFSettlementId`；`WSFSpatial::FWSFCampaignGraph` 提纯为 `FWSFGraphNodeId` + `OwnerGroupId`）。
  - 将 `WSFFixedTickClock.h` 彻底通用化：移除硬编码玩法枚举 `EWSFTimeOfDay` 与 `EWSFBattleSpeedPreset`；战术时钟与战略大地图历法时钟统一采用正交 `bPaused + float TimeScale` 无级变速与防卡顿死亡螺旋保护；战略历法支持任意 `PhasesPerDay`（1/4/12/24）并导出 `[0.0, 1.0)` 连续天时至 `WSFEnvironment` 的 `FixedTimeOfDayNormalized`，实现 **`WSFCore` 与 `WSFSpatial` 100% 零上层业务概念残留**。

---

## 2. 现有自动化测试回归基线（11 / 11 全绿）

每次核心重构或模块打磨后，均须保持以下测试套件 100% `Result={Success}`（并随打磨继续扩充新用例）：
1. `WarSim.M1.CoreClockAndAttributes`
2. `WarSim.M1.CoreDeterminismHandlesAndTagModifiers`（`WSFCore` 确定性随机流、跨架构纯多项式三角函数、UTF-8 状态指纹、世代对象池、引用计数标签与限时/覆写修饰器测试）
3. `WarSim.M1.PluginPurityAndDeterminismAudit`（新增：插件 10 模块零 `/Game/` 硬编码污染 + 已封板仿真模块零 `libm` 超越函数与零 `FRandomStream` 源码静态合规看门狗门禁）
4. `WarSim.M1.BattleField25DAndFlowField`
5. `WarSim.M1.SpatialHash2000Units`
6. `WarSim.M1.CityGridAndCampaignGraph`
7. `WarSim.M2.SC2PushAndBracedSpearVsCavalry`
8. `WarSim.M2.WindFireScorchAndDamFloodQuench`
9. `WarSim.M2.DualTrajectoryAndMidnightIllumination`
10. `WarSim.M2.FullDemoScenario1600Units`
11. `WarSim.M2.Environment4SubSolversToggleAndRay25D`

---

## 3. 当前激活任务（无缝接力点）

### 正在进行：逐模块深度打磨 —— `WSFSpatial`（三大空间模型与寻路/碰撞索引）
围绕 `WSFSpatial` 的核心打磨议题展开讨论与实施（同步将 `WSFSpatial` 既有注释全面汉化为详尽中文）：

1. **2.5D 流场寻路精细化与大体积单位通行半径（Clearance Map）**：
   - 当前 `FWSFFlowField25D` 基于单格中心通行，后续攻城车/冲车/象兵等大尺寸单位是否引入预计算多格通行半径（Clearance）以及流场双线性插值/拐角防卡死平滑？
2. **空间哈希（`FWSFSpatialHash2D`）异构半径支持与并行只读查询安全**：
   - 当半径 `35cm` 的步兵与半径 `180cm+` 的重型攻城器械同场混战时，加固大半径自适应查询，并确保多线程只读查询（`ParallelFor`）零竞争、零堆分配。
3. **2.5D 高程射线检测（`RaycastHeightField25D`）、2D 城建网格与战略拓扑图 A* 细节审视**：
   - 视线/平射弹道与浓烟（`bObscuredBySmoke`）遮挡耦合选项、城建旋转朝向与特殊地形限制、战略大地图边通行条件过滤回调。

---

## 4. 后续打磨排期（第 2 ~ 6 站）

- **第 2 站**：`WSFEnvironment`（地形形变视觉与阻挡联动、洪水冲击力与结冰破冰细节、风火烟泥反应节奏、天气昼夜氛围参数化）
- **第 3 站**：`WSFUnit`（兵种物理质量/克制参数体系、武将成长修饰器、CSV/JSON 导表与校验管线）
- **第 4 站**：`WSFBattle` + `WSFSandbox`（结合 `F1~F5` 深度打磨阵型弹性、骑枪冲锋碰撞手感、3D 弹道散布、士气博弈曲线与多样化性格敌将 AI）
- **第 5 站**：`WSFBattleView` & `WSFEditor`（升级 VAT+ISM 士兵与 `ACharacter` 武将混合渲染后端；开发 `FAssetEditorToolkit` 3D 技能多轨时间轴编辑器）
- **第 6 站**：`WSFCampaign` & `WSFCampaignView`（点线战略大地图行军/粮道/时辰推进、2D 城建内政闭环、大地图切入单局战场数据桥接与毫秒级存读档）
