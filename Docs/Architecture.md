# WarSimFramework (WSF) 系列单机 SLG 通用底座插件架构设计方案（v0.2 10 模块重构版）

## 1. 核心愿景与架构铁律

本插件 **`WarSimFramework`**（前缀 **`WSF`**）作为系列单机 SLG 的通用技术底座，延续《三国群英传 2 / 3》60~120 秒（默认 90 秒）干脆利落的主帅决策爽感，以**演义写实物理向（保持克制）**补齐战时可变地形、水火冰烟元素联动、天气风向与昼夜视野策略，坚持**“少量关键决策 + 自走”**（杜绝 RTS 散兵微操），并围绕**“硬核物理内核 + 可插拔软规则层 + 局内可视化透视调试”**支撑“边开发、边玩、边定型”。

### 模块化拆分三原则
1. **DLL 模块级拆分看“依赖隔离、玩法可裁剪、正式包与开发沙盒隔离”**：精炼为 **10 个 `.Build.cs` 模块**，构成严格单向无环依赖图（DAG）。
2. **强双向物理耦合域采用“外合内分”**：地形、水体、天气与地表元素在同一张 2.5D 栅格上强双向交互，合于 **`WSFEnvironment`** 一个模块内以保障缓存局部性与零循环依赖，但在代码内部严格物理隔离为 **`Terrain / Hydrology / Weather / Elements` 四个可独立开关与单测的子求解器**。
3. **正式表现层与开发调试沙盒彻底解耦**：正式战场渲染（`WSFBattleView`）零测试文案、零作弊代码；所有实时调参面板、刷兵变天抽屉与 **F1~F5 五层可视化透视调试器**全部剥离至独立的 **`WSFSandbox`** 模块。

---

## 2. 10 模块拓扑与依赖关系（`WarSimFramework.uplugin`）

```mermaid
flowchart TD
    WarSim["宿主验证工程 WarSim (演示场景 / 配表资产 / 自动化测试套件)"]

    subgraph DevAndEditor["开发调优与离线工具层"]
        WSFEditor["10. WSFEditor (Editor: 技能3D时间轴编辑器 / 配表校验台)"]
        WSFSandbox["9. WSFSandbox (局内调参刷兵沙盒 HUD + F1~F5 五层可视化透视调试器)"]
    end

    subgraph ViewLayer["场景解耦 3D 表现层"]
        WSFBattleView["7. WSFBattleView (DynamicMesh动态地形水体 / 可插拔士兵渲染后端 / 宽幅横轴镜头)"]
        WSFCampaignView["8. WSFCampaignView (大地图Spline行军表现 / 2D城建摆放虚影与战略镜头)"]
    end

    subgraph SimLayer["玩法纯数据模拟层"]
        WSFBattle["5. WSFBattle (6大子系统: Formation / Kinematics / Combat / Skills / AI / Rules)"]
        WSFCampaign["6. WSFCampaign (点线图大地图行军劫营 / 2D城建队列产出 / 宏观势力AI)"]
    end

    subgraph DomainLayer["领域数据与自然物理层"]
        WSFEnvironment["3. WSFEnvironment (外合内分: Terrain / Hydrology / Weather / Elements)"]
        WSFUnit["4. WSFUnit (兵种显式物理能力表 / 武将成长实例 / 统一多轨技能资产)"]
    end

    subgraph BaseLayer["空间算法与核心契约层"]
        WSFSpatial["2. WSFSpatial (2.5D栅格与射线检测 / 流场寻路 / 零分配空间哈希 / 城建网格 / 点线图A*)"]
        WSFCore["1. WSFCore (强类型ID / 30Hz固定步长与日程时钟 / 原生WSFGameplayTags / Tag账本与修饰器)"]
    end

    WarSim --> WSFSandbox
    WarSim --> WSFBattleView
    WarSim --> WSFBattle
    WSFEditor --> WSFSandbox
    WSFEditor --> WSFCampaignView
    WSFSandbox --> WSFBattleView
    WSFBattleView --> WSFBattle
    WSFCampaignView --> WSFCampaign
    WSFBattle --> WSFEnvironment
    WSFBattle --> WSFUnit
    WSFCampaign --> WSFEnvironment
    WSFCampaign --> WSFUnit
    WSFEnvironment --> WSFSpatial
    WSFUnit --> WSFCore
    WSFSpatial --> WSFCore
```

---

## 3. 三层空间模型与核心模块设计

### 3.1 `WSFCore` & `WSFSpatial`（底座与三大空间模型）
- **`WSFCore`（零业务概念纯核心）**：
  - 强类型 64 位世代句柄。各领域的反射句柄直接声明 `Value` 和 `Generation` 两个可存档的属性，`WSF_IMPLEMENT_ID_HANDLE_BODY` 只复用普通 C++ 方法。纯 C++ 句柄使用 `WSF_IMPLEMENT_RAW_ID_HANDLE_BODY`。对象池 `TWSFGenerationalArena` 按世代拒绝已回收槽位的旧引用。
  - 跨架构纯多项式 IEEE-754 浮点数学库 `WSFFloatMath`、双流确定性随机源 `FWSFDeterministicRng`（PCG32 + SplitMix64）、64-bit FNV-1a 规范化 UTF-8 状态指纹 `FWSFChecksum`，以及 30Hz 纯整数逻辑帧时钟 / 大地图日程时钟。
  - 确定性引用计数 Tag 账本（`FWSFTagCountLedger`）、按字典序（`LexicalLess`）有序存储的资源账本与六阶段七运算限时属性修饰器管线（`Base -> FlatAdd -> PercentAdd -> FinalMultiply -> FinalFlatAdd -> ClampMin/ClampMax -> Override`）。
- **`WSFSpatial`（零业务耦合空间算法层）**：
  - **战术战场与障碍场**。单层连续可形变高度场 `FWSFBattleField25D` 以相邻格高差、兵种坡度与地表抓地力判定通行。地表遮挡使用逐格 DDA。障碍场 `FWSFObstacleField25D` 支持带高度区间的圆柱、箱体（可带圆角）和胶囊体，独立配置移动、投射物、视线和自定义通道。局部交互前缀和保守覆盖所有通道。地形高程或调色板索引修改后须调用 `RebuildFromField` 更新屏障和净空指纹。
  - **双轨战术导航与异构空间哈希（`FWSFFlowField25D`、`FWSFTacticalPathfinder25D` & `FWSFSpatialHash2D`）**：宏观大军团走支持 `KxK` 多格净空、多地形代价与三维形状身高过滤的 2.5D 流场；单骑武将/攻城器械/动态障碍挤出走连续半径 A*（含代价感知折线平滑）与单向退出 Dijkstra 逃逸搜索（`PlanEscapeFromShape` / `PlanEscapeToTargetField`）；邻域检索采用常规兵种与巨型攻城器械不相交双层分桶、`ParallelFor` 并行只读安全的零堆分配 2D 空间哈希。
  - **城池建设（`FWSFCityGrid2D`）**：单层 2D 离散网格，按 `BuildingInstanceId` 有序存储占地记录，支持 90° 旋转摆放检测与 Chebyshev 邻接加成扫描。
  - **点线拓扑图（`FWSFCampaignGraph`）**：采用纯空间节点句柄 `FWSFGraphNodeId` 与整型分组 `OwnerGroupId`，支持按道路地形标签定制行动代价/水陆禁行、有向边顺逆流回调与关隘阻断感知的可采纳确定性 A* 寻路。

### 3.2 `WSFEnvironment`（“外合内分”的天时地利物理引擎）
对外通过 `FWSFEnvironmentSimulator` 暴露统一的 `Step5Hz` 与环境修改原语，内部含 `FWSFEnvironmentSolverToggles` 独立开关及 4 个解耦子域：
1. **`Terrain/`（地形与高程形变）**：`UWSFTerrainProfile` 通行/防御/隐蔽/可燃配置，`FWSFTerrainDeformSolver` 弹坑/土垒形变与动态城门/水坝阻挡改写。
2. **`Hydrology/`（水体漫灌与冰封破冰）**：`FWSFHydrologySolver` 多子步质量守恒洪水演进（默认 4 子步 `0.36` 扩散系数满足 `<= 0.40` Jacobi 稳定界）、严寒浅水结冰（`bFrozenSurface`）、巨石/烈火破冰坠河区域解算。
3. **`Weather/`（天气风场与昼夜照明）**。开战时锁定 `FixedTimeOfDayNormalized`。仿真层统一生成夜间光照网格，固定光源半径 6 格，存活持炬单位半径 520cm。模型、地形、索敌和 F5 共用光照结果，近身夜视按观察方补充。远程索敌沿视线逐格检查浓烟。
4. **`Elements/`（地表物理化学反应）**：`UWSFElementReactionMatrix`、`FWSFElementalSurfaceSolver` 双缓冲顺风火势蔓延、火油助燃、水火化浓烟遮蔽、暴雨软化泥沼与焦土不可复燃退化。

### 3.3 `WSFUnit`（“一重两轻”数据契约层）
- **兵种（轻配表 `FWSFTroopTableRow`）**：走 `DataTable`（CSV/JSON 导表），显式建模物理半径、质量、移速、结阵抗冲倍率、平射/抛射弹道参数、涉水/攀坡能力与 `bIsMountedCavalry` / `bIsHeavySiege` 等物理标签。
- **武将（轻配表 `FWSFHeroTableRow` + 运行时成长实例）**：统率/武力/智力/体魄、麾下军团增益修饰器、随军护卫纪律与携带的军师技/武将技列表。
- **技能（重资产 `UWSFSkillDataAsset`）**：战前军师技与战中武将技共用一套多轨时间轴数据结构（投射物生成轨、3D 判定盒冲击轨、地形形变轨、天气/地表元素注入轨、镜头顿帧压暗演出轨），供后续 `WSFEditor` 独立 3D 时间轴编辑器可视化编排。

### 3.4 `WSFBattle`（从单文件巨石拆解为 6 个高内聚子系统）
- **`Rules/`（`WSFBattleContracts.h`）**：`UWSFBattleRuleConfig` 可热调软规则资产与单局输入/输出契约。
- **`Formation/`**：方阵/锋矢/疏阵几何槽位排布、战前部署区边界校验与原地变阵。
- **`Kinematics/`**。按移动标签与最大爬坡高差分组复用双向流场。兵种坡角默认值 -1 沿用 150cm 高差，地表抓地力默认 1，非正通行代价禁止进入。推挤按双层空间哈希检索相交圆盘，隔障交互使用 `CanInteractLocally`，最终位移经 `ClipMotion` 裁剪。动态造障按单位顺序预留逃逸出口，任一单位无合法落点时取消本次放置。
- **`Combat/`**：高低差双轨三维弹道（`RaycastHeightField25D` 平射棱线/盾墙遮挡 vs 抛物线越障）、子夜火光索敌、背面/侧翼受击倍率、以及按方阵初始编制人数 `1 / InitialCount` 归一化的士气拉锯与主将压阵稳军心光环。
- **`Skills/`**：战前军师技与战中武将技统一多轨时间轴执行器（受击覆盖率封顶士气震慑、环境联动、原机位顿帧压暗）。
- **`AI/`**：`IWSFBattleAIDirector` 可插拔战术 AI 接口与默认演义对手 AI 实现（含开场技能预热窗口与战术目标评估）。

### 3.5 `WSFBattleView` 与 `WSFSandbox`（纯净表现 vs F1~F5 透视调试沙盒）
- **`WSFBattleView`**：内置 `UDynamicMesh` 动态地形水体渲染、`IWSFSoldierRenderBackend` 可插拔士兵渲染后端接口（当前为高帧率分批 `UInstancedStaticMeshComponent`，为后续 VAT+ISM 士兵与 `ACharacter` 武将混合渲染预留无缝替换点）、锁定水平偏航角（`Yaw = -90°`）的宽幅横轴镜头与 `0.1x` 子弹时间瞄准控制器。
- **`WSFSandbox`**：承载战术测试 HUD、实时改规则/变天/刷兵抽屉，以及 **`FWSFBattleVisualDebugger` 五层快捷键透视层**（支持键盘 `F1~F5` 或右上角 Sandbox 抽屉按钮开关）：
  - **`F1`**：单位 2.5D 碰撞体积圆、朝向箭头与驻定/冲锋/受围/硬直质量态染色；
  - **`F2`**：军团锚点、阵型目标槽位点与单兵归位弹簧牵引线；
  - **`F3`** 选中军团所在通行组的流场方向、坡度和阻挡格。
  - **`F4`**：三维平射/抛射实时弹道轨迹线、单兵索敌连线与有效射程圈；
  - **`F5`**：子夜篝火/火海/火把营动态照明热力网格与夜战视野边界。

### 3.6 回归与确定性边界

六个仿真模块的头文件和实现文件均接受禁用函数扫描，实现文件还检查确定性浮点作用域。开局种子派生两条独立的 `FWSFDeterministicRng` 流，分别用于战斗与环境。相同输入的逐帧回归覆盖同一平台的双实例，跨平台一致性仍需多架构实测。

---

## 4. 自底向上“逐模块精细打磨”路线表

1. **阶段 A（第 1 站）：`WSFCore` & `WSFSpatial`** —— 确定性随机数流与状态快照校验、大体积兵种多格通行半径（Clearance）、流场拐角丝滑度、异构半径空间哈希、2.5D 视线遮挡精度与多线程只读安全。
2. **阶段 B（第 2 站）：`WSFEnvironment`** —— 逐项打磨地形高度形变视觉、水淹河谷冲击力、风向火势蔓延速度与雨雪昼夜氛围表现。
3. **阶段 C（第 3 站）：`WSFUnit`** —— 打磨兵种克制矩阵、物理质量梯度、武将成长修饰器与 CSV/JSON 配表导表管线。
4. **阶段 D（第 4 站）：`WSFBattle` + `WSFSandbox`** —— 借助 `F1~F5` 透视层逐项调校阵型保持度、骑枪碰撞反馈、弹道散布、士气曲线与不同性格的敌将 AI。
5. **阶段 E（第 5 站）：`WSFBattleView` & `WSFEditor`** —— 升级 VAT+ISM 士兵与 `ACharacter` 武将混合渲染，落地 `FAssetEditorToolkit` 3D 技能时间轴可视化编辑器。
6. **阶段 F（第 6 站）：`WSFCampaign` & `WSFCampaignView`** —— 落地 2D 城市建设与点线战略大地图全流程闭环及毫秒级存读档。
