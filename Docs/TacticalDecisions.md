# 两层战术决策实施计划

2026-12-18 · 0.3.0 · [架构约定](Architecture.md) · [L-02 对照操作](Examples.md#观察两层决策)

## 目标

兵种提供原子能力与可选策略。军团按战况切换策略，并共享策略内部的阶段。个人仍按能力和局部条件决定具体动作。允许少数人接敌、有限成员支援、其余人守位。无领袖也能独立决策。明确军令优先，禁止经策略绕过溃逃、能力禁用和攻击判定。

## 工作顺序

1. **配置与兼容**。复用现有行为模式、进入与维持过滤器、规则优先级和能力校验。增加策略选择、阶段跳转、响应人数和行为配置。检查重复名、无效目标、不可执行动作及旧表缺项。
2. **战术事实**。以单位、领袖、军团为基础，区分独立军团与共享编组。按固定步采集一次、统一读取。分母采用当前在场编制，避免掉队者或死亡目标污染任务。成员选择按可达代价或距离和稳定编号排序，限制派出人数。
3. **运行与执行**。外层切换策略，内层推进阶段。对进出条件设置不同阈值，允许紧急打断。战中改令、失帅、换帅、增减兵、重开时检查旧阶段与任务。保留个人目标、领袖威胁、行动授权和无策略的旧决策路径。
4. **接入与展示**。场景和沙盒读取同一份决策结果，观察策略、阶段、触发依据、分工和最终动作。通过插件数据资产给 L-02 配置防守、增援与骑兵成队冲击等可重复对照。保留 L-01 基线。无需为地图增加专属 C++。
5. **自动化与验收**。分层覆盖配置校验、策略优先级与保持、阶段条件、派员上限、双队隔离、能力降级和重置。加载实际 L-02 资产进行交战和视口验证。UE 5.9 空白工程与宿主串行编译和全量回归，复查确定性、插件边界、编辑器读回和工作区。

## 已实现的约定

- [行为模式](../Plugins/WarSimFramework/Source/WSFBattle/Public/Behavior/WSFBehaviorProfile.h)保留兵种固定绑定和原有 `Rules`。可选的 `Tactics` 引用[策略资产](../Plugins/WarSimFramework/Source/WSFBattle/Public/Behavior/WSFTactic.h)。未配置策略的旧行为继续按单位错峰求值。木傀儡与 L-01 使用原路径。
- [军团决策](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFSquadDecision.cpp)在求出槽位后统一采集。按 30 Hz 固定步每三帧更新一次，存活人数、领袖、临时授权和军令的变化可提前刷新。策略按军团分别计时，编组共享领袖和威胁。数据资产不保存本局目标、计时和成员分配。
- 每个成员只计一次。发现敌人需要可见且在索敌范围内，接触还要求局部通行和双方至少一方的近战武器可触及。左右按敌人相对军团锚点的位置与阵型朝向确定。冲锋威胁取已进入冲锋状态、正向该成员接近且局部可交互的敌人。接触和威胁均不直接产生伤害。
- [策略与阶段](../Plugins/WarSimFramework/Source/WSFBattle/Private/Behavior/WSFTactic.cpp)先检查必需能力。All 全部成立且 Any 为空或至少符合一项时匹配。优先级高者可打断，低优先级和同级候选受最短持续时间约束，同级按绑定顺序裁决。每次最多跳转一个阶段，按出口顺序选择。暂停刷新不推进阶段。强制军令解除策略和任务，到位后重新判断。
- 局部互援先续用有效接触点。按距离平方和单位编号派遣，优先保留仍符合条件的响应者。排除领袖、正在接战、硬直和缺少选敌、移动或近战能力者。任务只改变个人选敌和条件，支援成员仍走既有导航、攻击距离、开角及冷却判断。本轮每军团同时支援一个接触点，人数由阶段配置。
- [场景查询](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFBattleScenario.h)提供军团 `GetSquadTactic` 和成员 `GetTacticalStatus`。入口快照 `EntryFacts` 解释当时为什么切换，`Facts` 显示最近一次采样。沙盒按当前阶段解析规则，未重复求值。蓝图和 UI 不参与策略裁决。
- [范例生成器](../Plugins/WarSimFramework/Source/WSFEditor/Private/Examples/WSFExampleTactics.cpp)提供七套策略，卫队和步兵复用阵线防御、局部互援，卫队额外拥有反冲锋。骑兵使用冲击脱离和近战突击，弓手使用协同齐射和近敌退避。插件内容中的 02 剧本使用单独的战术兵种表，不改 01 的配置。手动修改基础表后，应按需同步 02 的数值。两表在运行时分别读取。

## 回归范围

| 测试 | 重点 |
| --- | --- |
| [StrategyBinding、StrategySelection](../Plugins/WarSimFramework/Source/WSFBattle/Private/Tests/WSFTacticTest.cpp) | 错误资产、武器限制、条件组合、维持门槛、打断、同级裁决、阶段计时、能力变化、跨军团状态隔离 |
| [编辑器创建与校验](../Plugins/WarSimFramework/Source/WSFEditor/Private/Tests/WSFEditorScenarioValidationTest.cpp) | 内容浏览器可创建策略，独立校验阶段出口，表行再校验能力 |
| [Formation](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFMarchTacticsTest.cpp) | 真实关卡编组、换帅、同局增减员、中门通行、任务上限、前出冲击、架枪、脱离、齐射、退避与改令 |
| [Interactive.SquadSelection](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFMarchTacticsPlayTest.cpp) | PIE 中换边、重开、开战、按军团读取不同策略和实际成员规则 |

### 2026-12-18 验收

UE 5.9 Win64 Development 串行编译通过，D3D12 离屏运行含 PIE。空白工程 179/179（M1 9、M2 135、M3 31、交互 4），WarSim 宿主 282/282（M1 29、M2 216、M3 33、交互 4）。宿主覆盖空白工程的全部用例，插件边界与确定性审计通过。

两套工程均以 5 名骑兵正面冲击 18 人防线，重试结果一致。卫队的反冲锋使骑兵在第 131 步硬直。普通步兵在第 130 步被撞出硬直。两组最多派出 3 名支援者。骑兵在第 139 步脱离，第 169 步再次集结。统计从前出后的第 0 步开始，只代表这组部署。另以 15 名弓手验证实际弹丸、退避与改令。操作与截图见[范例使用指南](Examples.md#观察两层决策)。

**布阵补充回归**。`WarSim.M3.Formation.ArcherPassage` 使用 (3900, 0) 向右列阵。复演时发现外排弓手沿动态槽位走偏，原路点已被门框遮住，静态裁剪未触发推挤后的检查。[行军路线](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFSquadMarch.cpp)对尚未到位且速度低至正常移速 1% 以内的编组成员按编号每 12 帧复查一次下一段。只有该路段不再可走时才重算此人的路线。修复前第 2,400 步仍有一人滞留，修复后同样操作在第 1,108 步全员到位。用例同时验证开战后 15 人进入协同齐射的待射阶段。

## 评审边界

四十余种策略是设计素材库。首轮交付可复用的两层机制与有代表性的可玩组合。独立战役性格、跨军团救援网络与环境专属战术留待相应玩法设计。策略层不替换战斗 AI、物理、索敌和槽位系统。
