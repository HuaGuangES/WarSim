# WarSim & WarSimFramework — AI 协作开发规范与记忆中枢

> 新会话先看[交接看板顶部](Docs/Roadmap_Status.md#新会话入口)，确认当前分支、工作区和最新验收结果。再按任务阅读[架构总蓝图](Docs/Architecture.md)与[人工维护规范和实现入口](Docs/Refactoring.md)的相关章节。历史阶段记录供追溯，当前操作以最新交接和实现为准。
>
> 日常打磨默认采用 [L1 验证](#分级验证)。按实际影响调整等级，集中开发，增量验证，阶段收尾再做全量回归。

---

## 1. 项目定位与核心玩法调性（已拍板共识）

1. **插件与宿主分离**：
   - **`Plugins/WarSimFramework`**（C++ 前缀 **`WSF`**）：面向系列单机 SLG 的**题材无关（Genre-Agnostic）通用技术底座插件**。**严禁出现任何 `/Game/` 硬编码资产路径或具体历史题材专属命名**。
   - **`Source/WarSim`**：空白宿主与独立自动化测试。主干使用引擎 Entry 和 GameModeBase，不引入项目地图、演示专属代码、资产生成脚本或目录界面。完整验证工程留在本地归档分支 `archive/0.3.0-demo`。
2. **精神续作调性（《三国群英传 2 / 3》游玩感受延续 + 现代次世代补完）**：
   - **不是复刻旧数值，而是延续游玩爽感**：单局战斗干脆利落（**60~120 秒，默认 90 秒**决出胜负）。
   - **少量关键决策 + 自走（严禁 RTS 局部微操）**：玩家扮演主帅，单局战前负责**布阵、军师技**；单局战中仅下达**宏观行军/结阵指令与释放武将技**（瞄准时触发 `0.1x` 战术子弹时间），士兵索敌、推挤、接战完全自走，不搞星际式拉扯散兵微操。
   - **演义写实物理向，保持克制**：呼风唤雨、火计、决堤水淹、落石改变地形高程均有扎实物理规则支撑（如顺风火势蔓延、水淹灭火化烟、浅水严寒结冰与重击破冰），不做玄幻浮夸的漫天光波。
3. **三层空间模型**：
   - **战略大地图（`FWSFCampaignGraph`）**：点线拓扑图（城池/关隘/据点为节点，道路/水道为带通行属性与行军插值的边）；大地图时间连续流转（含昼夜节气、武将成长、军团配伍、资源后勤）。
   - **城池内政建设（`FWSFCityGrid2D`）**：单层 2D 离散网格（占地摆放、邻接加成、建造产出队列）。
   - **战术单局战场（`FWSFBattleField25D`）**：**单层纯连续 2.5D 可形变高度场**（已移除离散 `CliffLevel`/`bIsRamp` 阶梯平面束缚，无缝兼容 UE Landscape 自然起伏与人工高台），以相邻格连续高差阈值（兵种可配最大坡度角 × 可选地表抓地力一维缩放系数 `PaletteMaxClimbScales`）、亚格三维正交物理通道障碍（`FWSFObstacleField25D`）与战时平滑高程形变统一表达地形与阻挡。
   - **单局昼夜尺度**：开战瞬间继承大地图当前时辰并**整场锁定 `FixedTimeOfDay`**（例如子夜开战则整场均为夜战，执行“火光即视野”的篝火/火把/火海动态照明规则）。
4. **镜头与工具链选型**：
   - **宽幅横轴俯视镜头**：锁定水平偏航角（`BroadsideYawDegrees = -90.0f`，确保左方阵营 `-X` 在屏幕左侧、右方阵营 `+X` 在屏幕右侧对冲），滚轮缩放动态耦合俯仰角（`-33° ~ -58°`）。
   - **不依赖 UE GAS**：采用轻量化自研确定性 Tag 账本、属性修饰器与多轨时间轴技能系统。
   - **“一重两轻”编辑器管线**：**武将技/军师技**配备重度 `FAssetEditorToolkit` 独立 3D 视口多轨时间轴编辑器（`WSFEditor`）；**兵种与武将**走轻量级 `DataTable`（CSV/JSON 导表）+ `DataAsset` 配置，支持热重载。
5. **“边开发、边玩、边定型”可塑性法则**：
   - 底层硬核仿真内核（物理运动学、2.5D 碰撞、水火风演进）与上层可调玩法规则（`UWSFBattleRuleConfig` 士气权重、朝向倍率、技能节奏）彻底解耦，配合 `WSFSandbox` 局内调参抽屉与 **`F1 ~ F5` 五层可视化透视调试层**随时边玩边改。

---

## 2. 11 模块架构边界（`WarSimFramework.uplugin`）

1. **`WSFCore`**：最底层零业务概念纯核心——强类型 64 位世代句柄生成宏（`WSFHandleTypes.h` 零具体业务句柄，各业务句柄按领域就近声明于上层模块）、零碎片保序对象池 `TWSFGenerationalArena`、30Hz 纯整数逻辑帧时钟与日程时钟、严格 IEEE-754 纯多项式浮点库 `WSFFloatMath` 与 `FWSFDeterministicRng` / `FWSFChecksum`、引用计数 `FWSFTagCountLedger` 与有序六阶段七运算限时属性修饰器（`FlatAdd / PercentAdd / FinalMultiply / FinalFlatAdd / ClampMin / ClampMax / Override`；各模块日志分类均内聚在各自模块的 `WSF<Module>Module.h` 中；原生业务标签按 `WSFTags::<子域>::*` 嵌套命名空间就近下放至所属领域模块）。
2. **`WSFSpatial`**：纯连续 2.5D 可形变战场高度场（8 字节单格）与精确 2D 网格 DDA `RaycastHeightField25D` 山脊棱线射线遮挡、共享导航代价与坡度换算契约 `FWSFNavTerrainCostProfile`（含确定性 `SlopeDegreesToMaxClimbHeight` 与可选一维地表抓地力 `PaletteMaxClimbScales`）、带 `[BottomZ, TopZ]` 三维高度区间与正交物理通道（`Movement / Projectile / Vision / Custom0..4`）的亚格圆柱/有向箱体与按兵种动态滤坡连续屏障几何场 `FWSFObstacleField25D`（含 `IsFree / IsCorridorClear / ClipMotion / CanInteractLocally` 与三维综合射线求交）、宏观 `KxK` 多格净空与多地形代价 2.5D 流场寻路 `FWSFFlowField25D` + 微观连续半径战术 A* 与动态障碍逃逸搜索器 `FWSFTacticalPathfinder25D`、支持异构巨型单位双层分桶且多线程只读安全的零分配 2D 空间哈希、确定性有序 2D 城建网格（题材无关 `EWSFGridTerrainMask`）、多线程只读安全且多地形加权/水陆禁行点线图 A*。
3. **`WSFEnvironment`（“外合内分”单模块四子域）**：内部严格划分为 `Terrain/`（地形配置与形变）、`Hydrology/`（浅水漫灌与冰封破冰）、`Weather/`（天气风场与子夜照明网格）、`Elements/`（地表元素反应矩阵），由 `FWSFEnvironmentSimulator` 按 5Hz 确定性协调并支持 `FWSFEnvironmentSolverToggles` 独立开关。
4. **`WSFUnit`**：兵种显式物理/战术能力表（`WSFTroopTypes`）、武将属性与成长结构（`WSFHeroTypes`）、军师技/武将技统一多轨时间轴资产（`UWSFSkillDataAsset`）。
5. **`WSFBattle`**：按职责组织实现文件，包括 `Formation`（阵型槽位）、`Organization`（军团决策、战术和纪律）、`Behavior`（行为规则）、`Kinematics`（SC2 双向质量分离推挤与主将随军纪律）、`Combat`（平射/抛射双轨 3D 弹道、朝向倍率、按编制人数归一化的士气系统）、`Skills`（技能时间轴执行器）、`AI`（`IWSFBattleAIDirector`）、`Simulation`（帧管线编排）。
6. **`WSFCampaign`**：点线大地图战略推演、2D 城建模拟与宏观势力 AI。
7. **`WSFBattleView`**：纯净运行时 3D 战场表现（分块共享网格与顶点工厂地形、动态水体、`IWSFSoldierRenderBackend` 可插拔群体渲染后端、宽幅横轴镜头与子弹时间控制器），**严禁混入测试作弊代码**。
8. **`WSFCampaignView`**：纯净运行时战略大地图与 2D 城建 3D 表现层。
9. **`WSFSandbox`**：开发调优专用沙盒 HUD、实时变天/刷兵/改规则抽屉，以及 **`F1 ~ F5` 战场可视化透视调试器**（`FWSFBattleVisualDebugger`）。快捷键随调试 HUD 挂载和卸载。Development 游戏保留该模块，Shipping 排除该模块。
10. **`WSFEditor`**（`Editor` 模块）：3D 技能时间轴编辑器与配表资产校验工具、战术场地编辑与场景预检。地形模式直接编辑当前关卡唯一地形 Actor，MCP 随模式启停。美术只绘制外观，底色和权重自动推导玩法地表。详见[地表工作流](Docs/TerrainSurfaces.md)。
11. **`WSFScenario`**（Runtime 模块）：通用场景预设、摆放对象、战局装配、蓝图操作和事件。复用战略遭遇、编制转换与战报回写。正式层不依赖 Sandbox 或 Editor。新测试采用内存数据与临时世界，项目内容由使用插件的宿主自行组织。

---

## 3. 多 Agent 协作与沟通约定

- **交互语言与代码注释规范**：始终使用简明、清晰的**中文**与用户沟通；所有引用的代码文件均提供可点击的 Markdown 文件链接。**代码注释采用详尽中文注释规范**：在逐模块打磨与新增代码过程中，统一编写详尽的中文架构/字段/算法注释，并将当前打磨模块内的既有英文注释同步翻译为中文（按打磨进度逐模块推进汉化）。
- **协作分工**　用户拍板设计，主 Agent 统筹实现。小改动默认由主 Agent 完成。复杂、可独立推进的工作按需拆分。UBT 编译和 UE 自动化测试统一由主 Agent 串行触发，避免全局互斥锁冲突。
- **双端交接习惯**：当用户准备下班/切机并要求同步进度时，务必先将最新进展、已拍板结论与下一步待办更新至 [Docs/Roadmap_Status.md](Docs/Roadmap_Status.md)（架构变动同步更新 [Docs/Architecture.md](Docs/Architecture.md)），再提交并 `git push`。

### 分级验证

按受影响的行为和依赖选级。多项关联变更按其中最高风险集中验收。用户明确指定的验收范围优先。

| 等级 | 适用范围 | 验证方式 |
| --- | --- | --- |
| L0 | 文档、文案、图标和纯布局微调 | 检查差异、引用和格式。纯文档无需编译。界面代码合并到下一次编辑器构建，涉及可见效果时集中看一次实际界面 |
| L1（默认） | 编辑器交互、局部功能打磨、影响范围明确的小修复 | 增量编译受影响目标，试用改动路径或运行直接关联用例。只改编辑器时只构建 WarSimEditor |
| L2 | 新功能、跨模块改动、数据结构或公共接口调整 | 编译受影响目标，集中跑相关用例，覆盖关键边界和失败路径。涉及持久化时核对保存与重载，影响旧数据兼容则升至 L3 |
| L3 | 仿真内核、确定性、存档兼容、阶段交付或版本封板 | 在最终代码上完成一次全量回归，按风险追加指纹、兼容性或性能专项。既有发布和插件封板要求见 [S-01](Docs/S01.md) |

- **开发中**　相邻改动合并编译，优先复用已有构建和隔离工程。可兼容的专项共用 UE 会话。失败时先复现，修复后复测失败项及受影响路径。性能基准只在改动涉及性能关键路径、存在回退迹象或有明确验收要求时运行。
- **交付时**　普通提交、推送、切机和重开会话本身不触发全量回归。阶段收尾可集中或安排在夜间执行。已覆盖的实现、依赖、配置和输入均未改变时，复用已有验证结果。只在影响结论的条件变化时重跑相应检查。
- **记录**　缺陷修复和优化补充对应的行为验证。交接写明已验证范围、复用的结果、遗留风险和下一步，区分已通过和待验证。不得把尚未执行的检查写成通过。

---

## 4. UE 5.9 工程技术铁律与避坑清单（必读）

1. **UHT 反射类型限制（UE 5.9 LWC）**：
   - `FVector2f`（引擎内定义为 `USTRUCT(immutable, noexport)`）与 `uint16` **绝对不能**添加 `BlueprintReadWrite` 或 `BlueprintReadOnly`，否则 UHT 报错 `Type '...' is not supported by blueprint`。仅保留 `UPROPERTY(EditAnywhere, Category = "...")` 即可。
2. **`UDynamicMeshComponent` 构造函数 CDO 崩溃陷阱**：
   - **严禁**在 `AActor` 构造函数中调用 `UBaseDynamicMeshComponent::SetShadowsEnabled(...)`（内部在 CDO 阶段触发 `FlushRenderingCommands()` 导致启动即崩溃）。构造函数中一律使用 `SetCastShadow(bool)`。
3. **长单局 UObject GC 生命周期保护**：
   - 纯 C++ 仿真核心（如 `FWSFBattleSimulation`）持有的运行时或配置 `UObject` 指针（`UWSFBattleRuleConfig`、`UWSFTerrainProfile`、`UWSFElementReactionMatrix`、`UWSFSkillDataAsset` 等）必须通过 `FGCObject::AddReferencedObjects` 显式上报引用，防止 60s 周期 GC 在 90s 单局中途回收导致野指针崩溃。
4. **命令行编译与无头自动化测试**：
   - **Windows PowerShell 5.1 环境**：命令拼接用 `;`（禁用 `&&`）。引擎路径可从本机关联或环境变量定位（如 `Build.bat WarSimEditor Win64 Development -Project="<工程路径>\WarSim.uproject" -WaitMutex -NoHotReloadFromIDE`）。
   - **专项和全量**　无视口依赖的专项可用 `-NullRHI`，指定目标用例名。L3 全量示例为 `UnrealEditor-Cmd.exe "<工程路径>\WarSim.uproject" -d3d12 -RenderOffscreen -Unattended -NoSplash -NoSound -NoPause -TestExit="Automation Test Queue Empty" -ExecCmds="Automation RunTests WarSim.M1+WarSim.M2+WarSim.Performance;Quit"`。核对发现数、实际完成项、逐项结果、异常与退出码。离屏 Slate 截图与 RHI 校验分开运行。
   - **防止 INI 脏改动污染提交**：`UnrealEditor-Cmd.exe` 退出时经常往 `Config/DefaultEngine.ini` 自动刷入大量默认渲染器与 Android 配置；若本次未主动修改 `DefaultEngine.ini`，提交 Git 前先检查并还原非预期的 INI 刷写。
5. **仿真层跨架构浮点确定性红线（静态审计单测 `WarSim.M1.PluginPurityAndDeterminismAudit` 强制门禁）**：
   - 在 6 个纯数据/仿真模块（`WSFCore` / `WSFSpatial` / `WSFEnvironment` / `WSFUnit` / `WSFBattle` / `WSFCampaign`）中，`.cpp` 实现须包裹在 `WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT` / `WSF_PRAGMA_END_DETERMINISTIC_FLOAT` 作用域内以禁用隐式 FMA。
   - 仿真模块中允许使用纯 IEEE-754 四则/比较/开方函数（如 `FMath::Min / Max / Clamp / Abs / Lerp / Sqrt`），但**严禁**调用依赖操作系统 `libm` 的超越函数、硬件近似指令与引擎非确定性随机源：
     - 禁用 `FMath::Sin / Cos / SinCos / Tan / Asin / Acos / Atan / Atan2 / Exp / Loge / Log2 / Pow / Fmod` $\rightarrow$ 一律改用 **`WSFFloatMath::SinCosRad / SinRad / CosRad / Atan2Rad / WrapAnglePi / ExpDecayFactor`**；
     - 禁用 `FMath::InvSqrtEst` 与 `FMath::InvSqrt` $\rightarrow$ 改用精确 `1.0f / FMath::Sqrt(...)`；
     - 禁用 `FMath::Rand / FRand / RandRange / FRandRange / VRand` 与 `FRandomStream` $\rightarrow$ 一律改用 **`FWSFDeterministicRng`**。
   - 自动化测试 `WarSim.M1.PluginPurityAndDeterminismAudit` 已覆盖上述 6 个仿真模块的确定性检查，并扫描插件源码中的 `/Game/` 路径污染。审计覆盖与封板状态分开记录。2026-12-16，WarSimFramework 0.2.0 全部 10 个模块正式封板。0.3.0 主干保留 11 个模块，验收边界见 [Docs/S01.md](Docs/S01.md)。模块职责、公开接口和数据契约变更须单独评审。涉及上述仿真模块的改动保留确定性审计，其他验证按[分级验证](#分级验证)执行。
