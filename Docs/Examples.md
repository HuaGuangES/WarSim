# WarSimFramework 0.3.0 范例使用指南

## 01 地形与寻路

> 2026-12-18 正式封板。参见[验收记录](Roadmap_Status.md#l-01-封板验收)。

在空白 UE 5.9 工程中启用 WarSimFramework，内容浏览器打开“显示插件内容”，进入 `WarSimFramework / Examples / Maps`，双击 [L_01_Navigation](../Plugins/WarSimFramework/Content/Examples/Maps/L_01_Navigation.umap) 后点击 PIE。无需修改项目默认模式或输入设置。点入游戏视口后，既可以用键盘，也可以点击底部按钮。

| 初始部署 | 中门关闭后按 F3 |
| --- | --- |
| [![初始部署](Examples/Navigation.png)](Examples/Navigation.png) | [![改走北门](Examples/NavigationFlow.png)](Examples/NavigationFlow.png) |

### 第一次实验

1. **试坡度**。保持默认步兵和两门开启，点右侧调试栏中的 01，观察领袖从草原进入中路上坡、翻越高台再下坡时的高度、坡度和实际速度。点左上角“骑兵”，同一目标会改走北门。关掉北门，验证骑兵即使面对开放的中门也不能翻越陡坡。南侧另有约 17° 的缓坡，可右键点击缓坡另一侧做对照。
2. **试地表**。选骑兵，关闭中门，右键指定浅滩东侧、远离敌军的平地，记下到达帧。按 G 统一地表代价，重新关闭中门，比较同一通道上的行军时间。归一只改变通行代价，坡度、抓地力和兵种属性保留。
3. **试推挤**。恢复地表代价，选步兵。按 E 将中门收窄到 1.3 米，再按 2 关北门。指向中门滚轮放大。成员受挤时出现短暂金圈，顶部累计有推挤的逻辑帧数。用 N 单步观察门口如何排队和恢复槽位。按 B 把半径增至 88 厘米，再关北门，检查全队是否无路。
4. **试动态关门**。恢复标准半径和宽门，先按 1 关闭中门并按 F3 查看新路线。全队还在左侧时关北门，确认全队等待，重开任一可通行的门后无需再发目标。按 R 重试，改为有人经过门槛时关门，确认操作被拒绝。等门槛空出时再关门，比较两侧成员路线。

| 输入 | 作用 |
| --- | --- |
| 左上角兵种按钮 / T | 直接选择或依次切换步兵、骑兵、卫队和弓手，切换时换用相应兵种表行、模型、通行组和固定行为模式 |
| 右键点击地面 | 绿圈表示受理，金圈标出实际目标。空间不足会尝试收紧队形或在两格内就近集结。红叉表示拒绝，保留原路线。同一帧连续点地只取最后一次 |
| 左键 / 滚轮 | 左键操作面板和门标记，滚轮以指针处为中心缩放。悬停显示地表、代价、高度、坡度和流场状态 |
| WASD | 按屏幕方向平移。暂停时也可使用，平移会接管跟拍并保留当前倍率 |
| 左上角 − / + 或键盘 − / = | 按当前在场人数补员或减员，包含领袖。按住 Shift 每次增减 5 人。点击中间的人数，在当前战局恢复地图摆放人数 |
| 空格 / N / V | 行军或暂停、暂停并推进一个 30 Hz 逻辑帧、切换倍率 |
| 1 / 2 | 开关中门或北门，也可点击门上的标签。占门时拒绝关闭 |
| F3 | 显示流场、圆盘净空、禁行格和可站立但无路的格子 |
| R | 保留兵种和实验参数，恢复全景、部署、集结点、倍率、双门开启与逻辑时钟 |
| B / X / E | 切换默认半径或 88 cm、默认坡度上限或 22°、中门宽度 5 m 或 1.3 m |
| C / G | 高地代价提高至 5 倍或全部地表统一为 1 倍。两种对照互斥，再按同一键恢复配表 |

进入 01 就开始行军，到达不暂停。交战不限时，仍可因全灭或溃败结束。行军、交战和暂停时都能调整人数，保留时钟、当前军令、领袖、门的开关和在场单位的状态。增援从队友附近可达的空位加入原队，继承兵种与全队能力设置。若整批无法入场或原目标放不下新阵型，保留原队伍并提示原因。

减员从编制末尾依次跳过离场者和现任领袖，至少留一人。减员会阵亡并影响士气和战报。调试列表保留阵亡记录，补员使用新编号。点击人数恢复的是在场人数，已阵亡者不会复活。

切换兵种或修改半径、坡度、门宽和地表参数仍会重新部署并出发，双门恢复开启。重新部署沿用最近一次手动设定的人数。自然伤亡不改写这个设置。

### 领袖与战术

我方默认六人，从西侧出发，1 号担任领袖。中门和北门通向同一片东侧平原，那里有五名木傀儡。任一队员接近 8 米内的可见敌人，且未被墙或陡崖隔开时自动开战。行军、编队、推挤和交战在同一局连续发生。

**队伍调试**默认展开。每行对应场上的同号成员，依次显示命中规则、本步执行的原子行为和目标编号。点击成员行只改变观察对象。详情展示进入或维持条件、通过的全部必选条件和实际命中的第一项可选条件。规则起始帧与最近求值帧可不同。

**判断行为有没有执行**时，先看意图，再看本步执行、冷却和距离。例如弓手可能命中“驻足射击”，在等待冷却时只驻守，发射那一帧才显示射击。交战中右键后撤时，军令接管移动，仍按武器和能力判断能否攻击。按空格暂停，用 N 逐帧观察。

| 操作 | 可以观察的结果 |
| --- | --- |
| **H** 跟拍，**空格** 暂停或继续，**N** 单步 | 金色标记指向领袖，青色标记是成员当前应到的位置。实际单位会受坡度、推挤和障碍影响，允许暂时偏离 |
| **F** 换阵 | 多层环阵、多列纵队、实心楔阵依次切换。暂停时更新槽位与路线，继续后成员自行归位。切阵被拒绝时保留原阵，再按一次尝试后续阵型 |
| **L** 卸任或任命，**K** 轮换 | 卸任后不再跟随移动的个人锚点。轮换可观察原领袖回到普通槽位，新领袖带队。界面从 1 计数，蓝图的原始成员编号从 0 开始 |
| **Q** 收起或展开队伍调试 | 保留时钟、阵型、当前目标和战局。点成员行看条件和执行结果，红线指向当前目标 |
| **J** 或点击右上角能力 | 禁用或恢复当前兵种的一项全队能力。禁用后检查规则降级，已经发出的弹丸仍会继续飞行 |
| **右键** 整队移动 | 接敌前可改道。自动开战后再次右键可让整队转移或后撤，到位后恢复自主行动。受击硬直、推挤和攻击计时继续生效，溃逃、全军撤退、追击和结算时不能改令 |
| **R** 重试 | 恢复初始编组、目标与全景，清除本局能力禁用和战斗结果 |

**领袖、行为与编制对照**

1. 用步兵在行军途中换阵和换帅，暂停观察金标和青色槽位，再逐步推进。交战后右键点己方后方，再改到侧面，观察整队移动和到位后的自主接敌。
2. 依次选步兵、卫队、骑兵和弓手。步兵与卫队共用护卫型，分别观察举盾和架枪。将队伍调到 11 人，观察领袖被围后外围队员如何解除防御、靠近敌人并出手。骑兵固定使用突击型，弓手固定使用远程型。按 J 禁用对应能力，再观察同一模式下的规则变化。
3. 选弓手，跟拍至接敌，观察射程、冷却和近敌退避。背后遇墙时观察“背水还击”，随队弓手拉开距离、快要离阵时观察“依阵还击”。按 L 卸任领袖，再重新任命，比较有无领袖时的归队和索敌条件。
4. 将队伍调到 11 人，选骑兵，接敌后右键下令撤回。观察领袖到位后队员再次冲锋。木傀儡靠墙时，选中追击它的骑兵，按空格暂停，再按 N 单步。命中“冲锋”规则时，已经贴身且失去冲势的骑兵可以执行“驻守”并近战。受阻后应减速，不应连续反向追赶旧位置。
5. 将骑兵调到 6 人和 18 人，让队伍自动接战。观察围攻同一木傀儡的两名骑兵能否各自站稳并继续出手。冲锋第一次接触就会消耗冲势，贴身推挤不会连续触发践踏。右键撤出近战后，留出一个身位的距离再让骑兵重新助跑。

6. 将弓手调到 50 人，在中门左侧集结，再右键指定对岸空地。观察前排能否并行、后排能否跟进。队首穿门时向反方向改令，确认全队能返回。保持同一目标时，成员不应为了补位而大幅折返。
7. 将骑兵调到 40 人，向地图右侧进军，观察领袖贴边时的补位。暂停后依次点选正在近战和正在归队的成员，对照目标、槽位和实际动作。战斗结束后按 Q 切换面板，确认已显示结算提示。按 R 重试，确认旧提示和军令已清除。

下图在同一关卡中分别观察跟随和接敌。

| 跟随与动态槽位 | 远程自主交战 |
| --- | --- |
| [![跟随](Examples/TacticsEscort.png)](Examples/TacticsEscort.png) | [![交战](Examples/TacticsCombat.png)](Examples/TacticsCombat.png) |

### 怎么读这张地图

有效场地 97 × 49 米，中路两侧各有 10 米水平长度的坡道，顶部高 6 米，坡面约 31°。北门平坦，西侧是林地、东侧是浅滩。南侧有缓坡、林地、焦土和独立浅滩。焦土与草原的默认代价相同，可作为对照。浅滩采用地表配置，动态水深与漫灌在 04 关验证。

| 兵种 | 默认爬坡上限 | 草原 / 焦土 | 高地 | 林地 | 浅滩 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 步兵、弓手 | 40° | 1.0 | 1.1 | 1.3 | 1.6 |
| 卫队 | 35° | 1.0 | 1.1 | 1.3 | 1.6 |
| 骑兵 | 28° | 1.0 | 1.2 | 2.1 | 1.9 |

数值为地表通行代价，值越大，移动越慢。上坡减速和下坡加速另由战斗模块按方向计算。顶部跟踪当前观察成员最近一步的实际水平速度，含推挤和转向。青线表示首名在途成员到自身槽位的剩余 A* 路径，F3 箭头表示到公共集结点的流场。金色双环是集结点。

全队同步接受军令，复用战斗模块的运动、推挤及障碍裁剪。在布阵阶段行军，暂不索敌和攻击。推挤允许短暂压缩，持续重叠、穿墙或卡死请反馈。输出日志检索 `行军实验`，请附上种子、配置、帧号、路线修订号和操作顺序。

**连续改令**可在 24 人、2 倍速下沿门口和坡脚快速点地。搜索日志中的 `行军实验`、`行军改令`、`行军慢帧` 和 `战局结束`，对照输入帧、路线编号与实际目标。`WarSim.M3.Navigation.RapidOrders` 复演 18 次补员与 118 次改令，抽查批量与逐兵路线，超过原时限后再发一次指令。

**窄口与边界回归**。运行 `WarSim.M3.Navigation.LargeSquadPassage` 检查 50 人过门、入口回退和途中折返。运行 `WarSim.M2.Battle.Tactics.CornerSlots` 检查墙角净空、占位稳定性和撤墙恢复。运行 `WarSim.M3.Navigation.ChargeBoundary` 复演 40 名骑兵的军令，核对第 1543 帧的归队状态，再检查结算与重试。测试内置军令，无需复制本机日志。

**如何复测**。在 UE 自动化测试面板运行 `WarSim.M3.Navigation` 验证净空、动态障碍、目标、地表与推挤。`WarSim.M3.Navigation.LiveRoster` 检查同局增援、阵亡和战时军令衔接。`WarSim.M3.Navigation.Roster` 验证人数覆盖、换帅、穿门接敌与不合法编制回退。`WarSim.M3.Navigation.CombatMove` 用原图检查后撤、改令与归位，`WarSim.M2.Battle.CombatMarchOrder` 检查隔墙、接敌距离和撤退优先级。`WarSim.M3.Navigation.BehaviorContinuity` 以 4 种兵种分别测试 1、3、6、11、18 人编制，检查交战后是否持续出手、频繁换敌或连续折返。`WarSim.M3.Navigation.ChargeSurround` 检查两骑围攻时的累计绕转与木傀儡硬直时间。`WarSim.M3.Navigation.ChargeReplay` 按逻辑帧复演 11 人骑兵的 18 次点地，检查军令受理、撤回和再接敌时的连续反向位移。运行 `WarSim.M2.Battle.DeploymentMarch` 可以独立检查脱离地图的军团行军。`WarSim.M2.Battle.Tactics`、`WarSim.M2.Battle.Behavior`、`WarSim.M2.Unit.CapabilitySet` 分别验证编组和领袖生命周期、规则求值与能力授权。在有渲染的空白工程运行 `WarSim.Interactive`。其中 `Tactics` 验证调试面板、换帅、能力、自动接敌与交战中右键后撤，`Navigation` 验证沙盒按键、HUD 按钮、地表选点和场地高程变化，`ScenarioCamera` 在同一地图的 PIE 副本中切换正式模式，验证实际玩家视角、地表拾取、右键点击与镜头拖动。命令行追加 `-WSFNavCapture` 可将初始、改道、断路截图写入该工程的 `Saved` 目录。需要用仓库脚本打开同一关卡时可运行 `python Tools/Art/preview.py --map Navigation`。

## 用现有能力搭建战术场景

最快的做法是在插件内复制 01 的地图、[剧本](../Plugins/WarSimFramework/Content/Examples/Data/DA_Scenario_01_Navigation.uasset)和[场地](../Plugins/WarSimFramework/Content/Examples/Data/DA_Field_01_Navigation.uasset)。将新剧本的 Field Asset 改为新场地，再将地图里场景入口的 Preset 改为新剧本。仅复制地图会继续共享原配置。若只想换目标、改门或增减军团，直接编辑摆放对象即可。

### 在空白地图里搭建

1. 在内容浏览器的 **WSF 战场配置** 分类下新建 **战术场地**。先给 Palette 添加地表资产，设置宽、高、格长和地表编号，按 **创建平地**。预览中单击第一格，按住 Shift 单击对角格，使用 **涂地表** 或 **沿 X 铺坡 / 沿 Y 铺坡**。铺坡只改高程，首尾高度以厘米计。地表编号从 0 开始，已有格子会继续使用原下标。
2. 新建 **战术剧本**，指定场地与兵种表。Troop Choices 为空时按行名排序。若兵种表含仅供测试的木傀儡，显式列出玩家可选兵种。兵种表行指向对应表现资产。原型可显式打开 Allow Fallback Visuals。配置武将时一并指定武将表、阵营与表现。独立工程可在 Extra Skills 引用模板外的装备技能。可按需设置规则、环境、随机种子、开局暂停和到达暂停。剧本已配置 Groups 时，Tactical Contact Distance 填正数（厘米）可跳过开局暂停并自动接敌，填 0 则由调用方决定开战时机。
3. 在世界设置中选择 `WSFBattleScenarioMode` 使用正式战场镜头与控制器。若要使用本页的对照按钮和 F3，选择 `WSFMarchSandboxMode`。放置一个 `WSFBattleScenario` 并指定 Preset，开启 Auto Start。场地采用绝对世界 XY 厘米坐标，移动入口不会平移场地。保留地图照明。编辑高程后启用 Dynamic Terrain，运行时会自动隐藏带 `WSF.ScenarioGround` 标签的原静态地面。
4. 放置至少一个 `WSFSquadSpawner`。Squad Number 是唯一正数，编号最小者为实验主军团。填写 Troop Row、Count 和 Formation，用朝向控制部署方向。槽位中心到边界的距离至少要等于单位半径。检查展开后的阵型，边界外的成员会导致整队部署失败。放置 `WSFMarchTarget` 并将其 Key 填入军团的 Initial Target 即可预设目标。留空则原地等待。允许行军时打开 Allow March。正式控制器此时用左键选军、右键点地移动，右键拖动平移镜头，瞄准时右键仍为取消。
5. 按需放置 `WSFScenarioBarrier`，填写唯一的 Barrier Number、半长、半厚、高度和围栏网格。墙沿本地 Y 轴延伸，使用水平旋转、单位缩放。Gates 中每扇门须有全场唯一的 Key，Offset 相对墙中心，Width 是净开口全宽。空列表表示整段实墙。
6. 打开 **工具 → WSF 配表校验台 → 校验当前战术场景**。确认未缺表行、整队部署有效、开口不相交后直接 PIE。校验会遍历 Troop Choices 指定的候选，留空时检查整张兵种表。启用行军的兵种半径最多为四格。需要覆盖地表代价时必须填写 Movement Type Tag。允许原型回退时可以不填表现资产，填了就要补齐其必需的网格和材质。修改模板后重开使其生效。行军实验的换兵种、门宽、代价和坡度对照只改变本局，不写回源资产。

### 配置领袖与队伍

从 [L-01 的配置目录](../Plugins/WarSimFramework/Content/Examples/Data/Tactics) 复制资产，或在编辑器里创建“战术行为模式”“战术阵型”和“战术编组”。场景只引用插件通用类型，关卡无需专属 C++。

1. 在兵种表的 Behavior Profile 指定固定行为模式，再配置 Capabilities。编组内每个兵种都要绑定模式，多个兵种可共用同一资产。默认继承旧表的武器、骑乘和长枪能力。开启 Override Capabilities 后仅以显式列表授予特有能力。共有移动、转向、索敌和跟随仍保留。远程射击还需要实际弹道与射程。
2. 在模式的 Required Capabilities 写入所有使用者都须具备的基础能力。护卫型要求近战，突击型要求近战和冲锋，远程型要求远程攻击。举盾、架枪等可选能力留给具体规则检查。按规则填写 Enter 和 Sustain。All 全部满足、Any 至少满足一项，空组不限制。Negate 反选单项。高优先级先执行，同级按配置次序及最短持续帧裁决。移动、朝向、选敌和战斗通道可组合。某项必要能力缺失时整条规则跳过，建议最后配置听令或驻守。
3. 在阵型详情中调预览人数、领袖序号和朝向。内置形状可以转成自定义槽位，左键添加、右键删除，Shift 加左键调整领袖参考位置。预览不改变战局任命。普通领袖本身占据原点。自动阵型在转向或切阵时按队伍总距离分配位置，自定义阵型保留编制顺序。勾选 Fit Unit Radius 后，自动阵型的中心间距至少为单位直径加 8 厘米，环阵的 Row Spacing 还可指定内圈的最小半径。要支持卸任，须为无领袖的完整人数预留足够的自定义位置。
4. 在编组的 Squads 填军团摆放编号、相对领袖的局部偏移和阵型。一个军团保留一个兵种，混编队伍添加多个军团。Leader Squad Number 与 Leader Member 指定普通领袖，也可单独填 Leader Hero 引用本方独立武将。两者都不填即无领袖。不要让外层军团的槽位重叠。
5. 把编组加入剧本 Groups，按界面顺序填写 Formation Choices。所有编组随场景一起装配。同一领袖下只给一个军团配置 Initial Target，其余军团按偏移跟随。使用 Validate Scenario 检查候选兵种的绑定、弹道、能力和摆放。

通过场景入口调用 `SetLeader`（成员 -1 为卸任）、`SetHeroLeader`、`SetFormationProfile` 和 `BeginCombat`。用 `SetPrimarySquadSize` 调整主军团在场人数，传入 -1 恢复摆放人数。用 `ChangeCapability` 授予、撤销、禁用或恢复能力，成员 -1 表示整支军团。每次授予和封禁分别配对，`HasCapability` 与 `IsCapabilityEnabled` 分别表示拥有和可用。监听 `OnTacticsChanged`、`OnLeaderStateChanged`，用 `GetBehaviorProfile` 只读查询兵种模式，用 `GetTacticalStatus` 查询成员的决策帧、条件、意图、执行结果与槽位。重开后须重新获取军团句柄。调用 `RestartScenario` 时把 `Options.PrimarySquadSize` 设为正整数，可覆盖主军团本局编制。填 -1 沿用军团摆放对象的 Count，其他军团不受影响。

### 蓝图操作

通过关卡中的入口引用或 `Find` 获得[战术场景](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFBattleScenario.h)。若已就绪，直接读取状态。需要监听启动全过程时关闭 Auto Start，先绑定事件，再调用 `RestartScenario`。多个军团可分别下达目标。

| 目的 | 调用及反馈 |
| --- | --- |
| 指定集结点 | `GetPrimarySquad` 取主军团，也可以用 `GetSquadByNumber` 按编号取本局句柄。`PickGround` 将屏幕位置转为世界 XY，交给 `RequestMarch`。布阵和交战都可下达整队军令。用 `GetMarchProgress` 查看已到达人数、受阻人数和推挤。受阻包括静态无路和持续互相顶住。 |
| 改变条件 | `SetGateClosed`、`SetFormation`、`CancelMarch` 返回是否接受。绑定 `OnRejected` 或读取 Last Message 查看原因。门和行军状态变化由 `OnGateChanged`、`OnMarchChanged` 通知。 |
| 控制时间和战斗 | `StepOnce` 暂停并前进一步。通过 `GetBattle` 暂停或调速，需要主动开战时调用 `BeginCombat`。交战后使用 `IssueCommand` 下达阵营军令，`OnFinished` 传出战报。 |
| 重放同一配置 | 保留 Options 调用 `RestartScenario`。等待 `OnReady` 后重新获取完整句柄，旧句柄不能跨局使用。用 `GetActivePreset` 读取本局配置。静态预检失败保留当前局，启动后部署失败则释放局内对象。结束调用 `StopScenario`，在技能回调内请求停止会等当前技能派发或逻辑步结束。 |

复制对照场并换为正式模式后，入口标签 `WSF.MarchComparison`、原生自动相机和同址出生点共同标明原全景镜头。正式模式启动时将视角交给战场 Pawn。要保留自定义镜头，可取消这个入口标签，或使用自己的相机蓝图。

**空白工程的输入配置**。UE 5.9 启用 Enhanced Input 且未设置默认输入类时，直接用 `-game` 启动可能出现两条 `Null player input`。在项目设置的 Input 页面核对 Default Player Input Class 和 Default Input Component Class。WarSim 分别使用 `EnhancedPlayerInput`、`EnhancedInputComponent`。以这两个值复测空白工程后，两条错误消失。插件不会改写项目的输入设置。

正式场景、蓝图和行军实验按场地高度场拾取，选取从镜头出发的首个地表交点。静态地板和装饰物不改变结果。未接入场景的原生控制器仍按原有可见性碰撞过滤遮挡。可在 `OnReady` 中直接下达命令。回调里改变门和军令时，后续通知按操作顺序送达。请避免在事件里无条件反复切换同一个开关。

批量重建只用于仓库的内容生产。已有其他依赖资产时可在空输出位置使用 `-run=WSFEditor.WSFBuildExamples -Stage=Scenario -Layout=01_Navigation -Input=<包含 Layouts 的目录>` 重建这一份布局。日常制作不要求运行脚本。

## 首批代理资产与宿主演示

![实战接敌与引燃效果](Examples/Live.png)

*UE 5.9 离屏实拍。士兵由表行对应的顶点动画材质驱动，武将使用独立骨骼角色。*

## 从仓库启动

检出 `codex/review-fixes-20261215` 后，先看[插件内容](../Plugins/WarSimFramework/Content)。仓库直接保存了 77 个资产包与 5 张地图。只看效果不需要 Blender、MCP 或重新导入 FBX。

在 Windows 工程根目录运行下列命令。脚本使用 Python 3.10 及以上版本的标准库，编译需要 UE 5.9 Win64、Visual Studio C++ 工具链与 Windows SDK。若脚本无法定位引擎，追加 `--engine "本机的 UE 5.9 Engine 目录"`，或设置 `UE_ENGINE_DIR`。

```powershell
python Tools/Art/preview.py
```

[预览脚本](../Tools/Art/preview.py)默认为本次运行新建 `Saved/Art03/Preview-*/`，复制源码、配置和仓库内的资产，在副本内编译后启动实战。可复制终端打印的独立工程目录，后续加 `--project "该目录"` 复用该次编译。复用时读取副本已有的源码和资产。修改仓库后省略该参数即可重新取样。指定现有工程时，UE 会在该工程内写入日志及本地配置。

### 实战操作

默认镜头中青方在左，赤方在右。两边各有 20 名步兵、20 名卫队、12 名弓手、6 名骑兵和 1 名统领。顶部数字只统计士兵。士兵根据阵型、寻路和战斗规则自行接敌，玩家控制青方。

| 阶段 | 操作 | 效果 |
| --- | --- | --- |
| 布阵 | Z / X | 起风 / 骤雨，观察顶部风力及天气 |
| 布阵 | 空格 | 开战，双方冲锋 |
| 战中 | 1 / 2 | 冲锋 / 固守，沿用指令冷却 |
| 战中 | Q / E | 震慑 / 引燃，以青方统领最近的在场敌军为目标，检查距离和冷却 |
| 战中 | 空格 | 暂停或恢复逻辑推进 |

`--auto` 跳过战前选择，在开战后前 12 秒内依次尝试一次引燃和震慑。自动操作与手动操作共用距离、阶段及冷却校验。场地中央 36 × 20 米为推演平地。门楼、树木、旗帜和营火属于外围布景，不参与寻路。地表火焰与浓烟由格子状态决定。天气 HUD 反映模拟状态，当前没有全屏雨幕。

## 首批四张陈列地图

> **首批演示的交互范围**（2026-12-17）。要亲自下令和施法，请选择默认的 `Live`。它仍依赖 WarSim 宿主。其余四个入口用于查看代理资产。后续所有验证展示关卡都在插件内实现，支持直接 PIE、主动操作和对照重试。详见[逐关策划与验收](ExampleLevels.md)。

在 UE 内容浏览器设置中打开“显示插件内容”，进入 `WarSimFramework / Examples / Maps`，双击地图后使用 PIE 查看相机构图。地图保存玩家 0 的自动激活镜头、布景和光源，可独立打开。实战需显式指定宿主模式，直接打开战场地图展示陈列军阵。

| 预览参数 | 地图 | 检查重点 |
| --- | --- | --- |
| `--map Campaign` | [L_Campaign](../Plugins/WarSimFramework/Content/Examples/Maps/L_Campaign.umap) | 城寨与村庄之间的道路、桥梁、河谷和农田 |
| `--map City` | [L_City](../Plugins/WarSimFramework/Content/Examples/Maps/L_City.umap) | 主城、门楼、作坊、农田与建筑比例 |
| `--map Battle` | [L_Battle](../Plugins/WarSimFramework/Content/Examples/Maps/L_Battle.umap) | 同一套兵种模型的两侧配色、阵形与静态武将 |
| `--map Elements` | [L_Elements](../Plugins/WarSimFramework/Content/Examples/Maps/L_Elements.umap) | 火焰、烟柱、水花、浮冰和碎冰的循环 |
| `--map Live`（默认） | 同一张 L_Battle | 动态实例、骨骼武将、技能和战局 HUD |

大地图、城镇与元素场景用于美术陈列。战略推演和城建交互仍由既有宿主演示负责。进入实战的关卡 URL 为 `/WarSimFramework/Examples/Maps/L_Battle?game=/Script/WarSim.WSFExampleBattleGameMode`。[实战模式](../Source/WarSim/Private/Demo/WSFExampleBattleGameMode.cpp)加载资源后隐藏带 `WSF.Preview` 标签的陈列军阵与武将，原有宿主默认关卡和插件运行时接口保持不变。

### 地图实拍

以下画面来自独立重建副本的游戏相机，点击可查看原图。

| 大地图 | 城镇 |
| --- | --- |
| [![河谷大地图](Examples/Campaign.png)](Examples/Campaign.png) | [![城镇和农田](Examples/City.png)](Examples/City.png) |
| **战场陈列** | **环境循环** |
| [![双方陈列军阵](Examples/Battle.png)](Examples/Battle.png) | [![火焰烟柱和水冰效果](Examples/Elements.png)](Examples/Elements.png) |

## 资产复用

- [兵种和武将表](../Plugins/WarSimFramework/Content/Examples/Data)含 `Infantry`、`Guard`、`Archer`、`Cavalry`、`WoodenDummy` 与 `Commander`。从表行的表现资产进入网格和材质。使用“工具 → WSF 配表校验台”检查选中表、表现资产、技能和规则。
- [战斗配置](../Plugins/WarSimFramework/Content/Battle)含规则与四个技能。双击 `DA_Sweep` 或 `DA_Ignite` 进入时间轴，预览蒙太奇选 [AM_Hero](../Plugins/WarSimFramework/Content/Units/Animations/AM_Hero.uasset)，查看 `Attack` 段。震慑在 0.3 秒触发命中，引燃在 0.4 秒写入地表。起风和骤雨属于战前军师技。
- [环境配置](../Plugins/WarSimFramework/Content/Environment)含平原、森林、浅水、高台、焦土五种地表，以及反应矩阵。实战示例取平原，数据回归另在林地验证引燃持续期。
- [角色资源](../Plugins/WarSimFramework/Content/Units)以足底为原点，正 X 向前。士兵使用顶点动画纹理（VAT），骑兵与坐骑同步采样，另提供独立坐骑模型。[木傀儡](../Plugins/WarSimFramework/Content/Units/DA_WoodenDummy.uasset) 使用带有靶心的独立网格和六段顶点动画。体力 3000、基础伤害 1、攻击间隔 3.5 秒，保留真实近战、受击、推挤和士气结算。主将使用骨骼网格、动画蓝图及蒙太奇。[宿主舞台](../Source/WarSim/Private/Demo/WSFExampleBattleStage.cpp)根据速度切换行军与冲锋，技能段落优先。
- [建筑](../Plugins/WarSimFramework/Content/Campaign/Buildings)与[环境道具](../Plugins/WarSimFramework/Content/Environment/Props)以顶点色着色。范例采用低多边形造型和刚性关节权重。烟火等效果使用不透明动画网格，每段 24 帧、2 秒循环，无 Niagara 依赖。环境材质使用引擎时间，战局暂停时装饰循环仍可播放。

## 从源文件重建

[源模型目录](../Tools/Art/Source)保存可打开的 Blender 场景与武将 FBX。自动重建的输入来自[建模及动作脚本](../Tools/Art/Blender)和[地图布局脚本](../Tools/Art/layouts.py)。美术手改的 .blend 文件请单独保留，脚本不会读取这些手改记录。当前验证环境为 Blender 5.3.1 与 UE 5.9 Win64 Development。

```powershell
python Tools/Art/rebuild.py
```

可用 `--blender` 和 `--engine` 分别指定可执行文件与引擎目录。也可设置 `BLENDER_EXE` 和 `UE_ENGINE_DIR`。只生成源数据可加 `--inputs-only`。使用 `--reuse-inputs "上次的 Inputs 目录"` 将跳过 Blender 和布局生成，仍会创建新的 UE 副本。若旧输入缺少 01 布局、`field` 高度场或 `scenario` 剧本描述，请先运行 `python Tools/Art/layouts.py "上次的 Inputs 目录/Layouts"` 重新生成五张布局，手改过的布局请提前备份。

1. [重建脚本](../Tools/Art/rebuild.py)在 `Saved/Art03/Rebuild-*/Inputs` 下独立生成角色、场景、元素与布局。Blender 使用后台进程，不依赖桌面已打开的文件。
2. 复制白名单内的工程文件，跳过已有插件内容和构建目录。按模块编译后将本次生成的 DLL 登记到副本内的模块清单。
3. [编辑器命令行工具](../Plugins/WarSimFramework/Source/WSFEditor/Private/Examples/WSFBuildExamplesCommandlet.cpp)分进程执行 Materials、Meshes、Hero、Data、Elements、Maps。Maps 根据布局中的场景描述自动创建场地、剧本及摆放对象。禁止覆盖已有同名包。输出位于副本的 `Plugins/WarSimFramework/Content`，不会自动回写工作区。
4. 另起 UE 进程运行 `WarSim.M3`。插件的 `HeroAnimation` 检查已导入的骨架、采样、蒙太奇与相对导入记录。仓库的 `ReimportSources` 另查四个 FBX 是否都能从本工程解析。安装插件和运行 PIE 无需复制建模源文件。检查副本的 `Saved/Logs/ArtTests.log`、各阶段同名日志与终端退出码。验收比较资产结构、引用、运动采样和战局行为，UE 包的 GUID 与导入元数据可能变化。

### 审片与回归

使用以下命令在最近一次完整重建的副本中审片。每次截图会更新副本 `Saved` 中该地图的四张同名 PNG。实战和陈列战场使用相同文件名，需对比时请先留存上一组。

```powershell
$Project = (Get-ChildItem Saved/Art03 -Directory -Filter 'Rebuild-*' | Sort-Object Name -Descending | Select-Object -First 1).FullName
python Tools/Art/preview.py --project "$Project" --map Live --auto --capture
python Tools/Art/preview.py --project "$Project" --map Elements --capture
```

[审片命令](../Source/WarSim/Private/Tests/WSFExampleCapture.cpp)在网格和材质编译完成后开始计时，按 30 帧固定步长保存第 18、30、48、96 帧。用于检查构图和动作变化，不能据此推断实机帧率。全量回归范围及交接结论见[进度看板](Roadmap_Status.md)。
