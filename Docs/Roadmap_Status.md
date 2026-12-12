# WarSim & WarSimFramework — 研发进度与跨端交接看板

> 最后更新：2026-12-12
> 当前状态：**10 模块无损架构重构已完成，全量编译与 9/9 自动化回归测试全绿，即将进入“自底向上逐模块深度打磨 —— 第 1 站：`WSFCore` & `WSFSpatial`”。**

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
  - 9/9 无头自动化测试全部通过，插件源码 0 处 `/Game/` 污染。

---

## 2. 现有自动化测试回归基线（9 / 9 全绿）

每次核心重构或模块打磨后，均须保持以下测试套件 100% `Result={Success}`（并随打磨继续扩充新用例）：
1. `WarSim.M1.CoreClockAndAttributes`
2. `WarSim.M1.BattleField25DAndFlowField`
3. `WarSim.M1.SpatialHash2000Units`
4. `WarSim.M1.CityGridAndCampaignGraph`
5. `WarSim.M2.SC2PushAndBracedSpearVsCavalry`
6. `WarSim.M2.WindFireScorchAndDamFloodQuench`
7. `WarSim.M2.DualTrajectoryAndMidnightIllumination`
8. `WarSim.M2.FullDemoScenario1600Units`
9. `WarSim.M2.Environment4SubSolversToggleAndRay25D`

---

## 3. 当前激活任务（到公司后无缝接力点）

### 正在进行：逐模块深度打磨 —— 第 1 站：`WSFCore` & `WSFSpatial`
用户可在 PIE 中体验 `F1 ~ F5` 五层透视调试效果，并围绕第一站（`WSFCore` + `WSFSpatial`）的以下三个核心议题展开讨论与精细化打磨：

1. **`WSFCore` 确定性随机数流与状态快照哈希（`FWSFDeterministicRng` / `StateChecksum`）**：
   - 是否在 `WSFCore` 封装统一的多通道确定性随机流（逻辑物理流 vs 纯表现流彻底隔离）与帧级状态校验哈希，为后续战报录像回放（Replay）与自动化确定性回归测试打牢底座？
2. **`WSFSpatial` 2.5D 流场寻路精细化与大体积单位通行半径（Clearance Map）**：
   - 当前 `FWSFFlowField25D` 基于单格中心通行，后续攻城车/冲车/象兵等大尺寸单位是否引入预计算多格通行半径（Clearance）以及流场双线性插值/拐角平滑，消除方阵过窄口或绕障时的锯齿感？
3. **`WSFSpatial` 空间哈希（`FWSFSpatialHashGrid2D`）异构半径支持与并行只读查询安全**：
   - 当半径 `35cm` 的步兵与半径 `180cm+` 的重型攻城器械同场混战时，加固最大半径自适应/分层包围盒查询，并确保多线程只读查询（`ParallelFor`）零竞争、零堆分配。

---

## 4. 后续打磨排期（第 2 ~ 6 站）

- **第 2 站**：`WSFEnvironment`（地形形变视觉与阻挡联动、洪水冲击力与结冰破冰细节、风火烟泥反应节奏、天气昼夜氛围参数化）
- **第 3 站**：`WSFUnit`（兵种物理质量/克制参数体系、武将成长修饰器、CSV/JSON 导表与校验管线）
- **第 4 站**：`WSFBattle` + `WSFSandbox`（结合 `F1~F5` 深度打磨阵型弹性、骑枪冲锋碰撞手感、3D 弹道散布、士气博弈曲线与多样化性格敌将 AI）
- **第 5 站**：`WSFBattleView` & `WSFEditor`（升级 VAT+ISM 士兵与 `ACharacter` 武将混合渲染后端；开发 `FAssetEditorToolkit` 3D 技能多轨时间轴编辑器）
- **第 6 站**：`WSFCampaign` & `WSFCampaignView`（点线战略大地图行军/粮道/时辰推进、2D 城建内政闭环、大地图切入单局战场数据桥接与毫秒级存读档）
