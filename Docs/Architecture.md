# WarSimFramework 0.3.0 通用插件架构

当前维护遵循[重构计划与人工维护规范](Refactoring.md)。宿主接入与升级参见[升级检查](Refactoring.md#已有宿主升级检查)，R1～R7 验证口径和保留的大文件见[验收记录](R7.md)，后续回归见[交接看板](Roadmap_Status.md)。

### 地形与构筑物（T 系列设计共识）

**关卡高度场存储**　[WSFSpatial 的包序列化](../Plugins/WarSimFramework/Source/WSFSpatial/Private/BattleField/WSFBattleFieldSerialization.cpp)为未烘焙二进制关卡和模板登记独立版本 `WSFBattleField`。V1 的 28 字节头保存标识、宽高、格长、原点和格数。后面按行连续写入每格 7 字节，依次为小端 32 位浮点高程原始位、主地表、底色和兼容标记。运行时每格仍为 8 字节。运行时配方表不落盘，权重、残差和植被仍由场地资产独立保存。无该版本的旧包走 UE 原有属性读取和场地加载迁移。游戏存档、撤销事务、复制和烘焙输出保持原有序列化路径。

**T20 地形显示归属**　[关卡地形](../Plugins/WarSimFramework/Source/WSFScenario/Public/Terrain/WSFTerrainActor.h)直接持有临时[地形显示组件](../Plugins/WarSimFramework/Source/WSFBattleView/Public/Terrain/WSFTerrainSurfaceComponent.h)。分块网格和植被实例挂在同一个 Actor 根上，跟随大纲和游戏视图显隐。普通选择、地形编辑与城建使用静态显示路径，不创建战时碰撞和水网。组件不自行推进时间，编辑器或运行时宿主提交镜头和脏区。保存、复制与 PIE 只携带源数据，各世界自行建网。

**战时显示权**　[动态地形 Actor](../Plugins/WarSimFramework/Source/WSFBattleView/Public/Terrain/WSFDynamicBattleTerrainActor.h)保留碰撞、水冰、仿真事件和更新节奏，复用同一个显示组件类型。战局接管期间，静态宿主撤下分块和植被，保留原图。取消、失败或结束时按世界重新检查各关卡，恢复仍存在的地面。无预置地形也可独立开战。兵群依赖宿主的 Tick，随后查询当前显示组件，只有战时宿主提供冰面支撑。

**战局退场**　[动态地形注销回调](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFDynamicBattleTerrainActor.cpp)仅在游戏世界明确销毁 Actor、组件完成注销后提前释放独占的地形网格、同步碰撞和显示缓存。子关卡暂退、组件重注册及编辑器世界保留源数据。开启异步烘焙或物理状态仍在切换的网格沿用引擎回收流程。重开预检失败时原战局继续持有可用的拾取网格。

**地表外观**　WSFScenario 按绘制通道、本地编号和稳定标识[解析共享外观](../Plugins/WarSimFramework/Source/WSFScenario/Private/Terrain/WSFTerrainPalette.cpp)。关卡、地形模式和战局共用八个通道的贴图与平铺边长快照。战局装配期间由装配计划保活纹理，随后由 WSFBattleView 的显示组件持有。首次落笔复用空通道时先更新外观，再提交权重。[动态材质](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainMaterials.cpp)只覆盖宿主已声明的[材质参数](TerrainIO.md#地表法线与材质)。基础色、法线、ORM 贴图与平铺边长均不进入仿真或战斗指纹。

**T19 地表属性**　[统一地表绘制](TerrainSurfaces.md)以底色和视觉权重作为唯一编辑来源。格内的玩法主地表是可重建的缓存。WSFEnvironment 在格心合并同槽通道和底色。WSFScenario 在战局装配时为私有战场副本建立去重配方。WSFSpatial 保留 8 字节空间格和可选的 16 位索引表。主编号决定标签与植被，战斗与导航按配方查询属性，原始视觉图不进入逐帧仿真。

**T17 地形渲染**　[共享网格与顶点工厂](TerrainVF.md)保持单一格心高度来源。WSFBattleView 在 PostConfigInit 注册插件着色器。关卡、地形模式、城建与战斗共用按块独立裁剪的场景代理。每个特性级共享一份规则顶点，各种块尺寸分别预生成多档索引和接缝区间。GPU 读取高度与颜色，计算法线和父面过渡。CPU 按需解码命中的三角形供贴地。旧高度残差作为附加输入沿用，未保留单独的显示后端。战局碰撞、水面与光追几何各自更新。

以[设计共识与分期验收](Terrain.md#已确认的设计共识)为准。目标是在城池原图直接开战，按空间分区控制计算成本，保留全域通路。战斗沿用城市实际建筑和永久变化。场地、地表、自研植被、独立构筑物共用坐标，逻辑格与视觉分辨率解耦。共享地表库使用稳定标识，每图保留 256 个逻辑槽位和首批 8 个视觉权重通道。植被分为表现、区域和实体三类，不依赖 UE 植被系统。T9 已接入野战场景，T10 记录[规模实测](TerrainScale.md)，T11 已将[同城战](CityBattle.md)接入战略城建、战术会话及战略存档。

采用[地形系统与编辑模式计划](Terrain.md)。战术地面保持单层连续可形变高度场。空间层提供格心高程和地表编号，环境层定义通行、反应与水文，战场表现层负责网格和可替换外观。关卡编辑模式直接编辑当前关卡唯一地形 Actor 持有的数据，使用相同的厘米坐标、采样和表现约定。插件独立于 UE Landscape，宿主继续保留空白入口。

**T14 单高度场与 T15 自动分块**　关卡持有唯一可雕刻的格心高度场。近景按每轴 2× 双线性插值建网。地表权重和材质法线独立。旧图原始残差保留在资产中，按上限参与显示。新地形不生成残差。重新导入高度时须显式同意替换旧残差。参见[高度交换与材质约定](TerrainIO.md)和[地形 LOD 验收](TerrainLOD.md)。

**投影与贴地**　[视口投影](../Plugins/WarSimFramework/Source/WSFBattleView/Public/Terrain/WSFTerrainView.h)由编辑器或本地玩家提供。[分块选档](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainChunkSelection.cpp)结合块高程、误差和屏幕尺寸，远景允许每 2、4、8 格采样。运行时与静态地面共用显示路径。[地形显示组件](../Plugins/WarSimFramework/Source/WSFBattleView/Public/Terrain/WSFTerrainSurfaceComponent.h)在提交后一并更新接缝与贴地版本。[单位与旗帜](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Rendering/WSFBattleCrowdRendererActor.cpp)读取当帧显示的可行走三角面，冻结水面覆盖时取冰面，排除墙坝与障碍的模型抬升。植被随地床变化。显示档位不参与地形指纹、碰撞、战局或存档。

城墙和桥梁由场景独立摆放。模型、带高度区间的阻挡体、局部可行走面和有宽度的通行连接分开描述。地面上方可以存在局部可行走面，地形本身仍只有一层。后续由单位的行走面归属和 XY 共同决定站立高度。桥面不抬高河床，开门只切换门扇阻挡。全局地面高度查询保持原义。详见[构筑物设计与验收](Terrain.md#构筑物设计与验收)，本轮只确定边界，尚未实现构筑物行走。

#### 一城一关卡

每座城池对应一个由宿主维护的 UE 关卡（`.umap`）。城建和同城战使用同一关卡。地形 Actor 内嵌高度场、逻辑地表、视觉图层、植被分布与局部配置，随关卡及其外部 Actor 包一起保存。模板只在复制时读取，复用资源通过共享库和材质引用。城墙、桥梁、建筑等在 UE 编辑器中直接摆放，初始位置、朝向及实例配置随关卡保存和加载。不同城池可复用构筑物类型资产，无需再建一份 Scene Asset 记录摆放清单。

进城或同城遭遇时载入指定关卡，叠加战略存档中的建设、地基和实体植被损失。离城释放本次加载的关卡，战略模拟依靠数据继续运行。战中水火、临时形变和墙体损伤均不回写原图。

[城市关卡](CityBattle.md)由据点的 `CityMap` 软引用指定。开局和读档读取地基及布局信息，进城与战斗按需装配关卡。当前支持普通非世界分区地图，预摆墙和门参与建设占地及战斗。一般装饰沿用 UE 显示。任意建筑的永久拆毁与重建不在此范围。未指定关卡的旧据点继续兼容原预设与存档布局键。

#### T12 容量与会话边界

- 动态地面和场地预览共用[模板面数检查](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFBattleGroundPatch.h)。基础拓扑超限时在动态场景装配前返回错误。高差或战中形变触发降档时，关闭粗碰撞并沿用高度场首交。地面、水面、分块显示独立计费，视觉残差及植被贴地不改变仿真采样。
- 同城来路试排和正式装配复用水区及[武将出场规则](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFHeroDeployment.h)。场景持有战局期间，[战略视图](../Plugins/WarSimFramework/Source/WSFCampaignView/Private/WSFCampaignSession.cpp)拒绝无战局版本的外部报告。取消重试和首次阶段通知均按本次战局版本处理。存档格式沿用 T11。

#### T11 同城开战与存档边界

- **WSFCampaign**　[城市快照](../Plugins/WarSimFramework/Source/WSFCampaign/Public/WSFCampaignState.h)只保存布局签名、建设格平均高程、清理标记、已移除实体标识及军团当期来路。首次绑定时从底图取样，之后由施工逻辑按旋转足迹求统一高程。拆除保留地基。未绑定剧本沿用 v2，已绑定剧本使用 v3。[战报入口](../Plugins/WarSimFramework/Source/WSFCampaign/Private/WSFCampaignBattle.cpp)同时验证遭遇序号、双方人数与胜方、城市和布局，确认后追加本城变化，再继续冻结时段。
- **WSFCampaignView / WSFScenario**　战略视图提供城建坐标和拾取接口。[同城装配](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCityBattle.cpp)解析场景软引用，生成临时底图，应用地基、视觉残差清理与植被过滤。施工和完工建筑使用同一份占地变换生成模型及连续阻挡体。进入战术会话时保留整个世界的战术坐标，按原路选择部署和撤离边。城建与战斗分别接管关卡地面，结束、失败或取消时释放临时对象。底图签名不兼容、正在切图或持有战局时，场景入口拒绝读档。
- **WSFBattle / WSFSpatial**　阵营入口为可选的场地边与世界坐标。未指定时保持普通野战逻辑。战术流场和 A* 可跨越表现分块。鸣金、溃逃和追击期败方使用各自来路，按通行组复用撤离流场。贴地障碍按实际高程区间参与查询，拥有独立模型的树木和建筑无需再将地面画高。
- **生命周期**　城市的常驻状态、战斗用的高度场与地表动态、编辑器资产彼此分离。战中使用稳定标识到本局障碍句柄的映射。正常结算只回写本局消失的实体，取消不提交。临时伤害、战场水火与形变不写入原场地。玩法不读取镜头和实例密度设置。

#### T9～T10 的数据契约与模块边界

- **WSFScenario** 在[地形数据](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFScenarioAssets.h)中追加可选的[植被数据](../Plugins/WarSimFramework/Source/WSFScenario/Public/Terrain/WSFVegetation.h)。库可外部引用或由场地持有，密度层按稳定类型标识匹配，首次绘制才分配。格内株位取决于标识、种子、格坐标与序号。地表和植被使用各自的标识。旧场地的植被层为空，无须重导。
- **战局装配** 由[植被烘焙器](../Plugins/WarSimFramework/Source/WSFScenario/Public/Terrain/WSFVegetationBattle.h)在预检时固定类型和逻辑分布。剧情场景与战略遭遇共享装配方案。需要动态表现时保留有效密度，对同格部分通过高程限制的株位另存稀疏位图，地形在阶段回调中变化也不会产生隐形阻挡。模型和材质只由表现使用。玩法数据通过显式数值与句柄进入仿真，开战后不再读取美术资产。
- **WSFSpatial** 的 [AddObstacles](../Plugins/WarSimFramework/Source/WSFSpatial/Public/BattleField/WSFObstacleField25D.h) 保留逐株插入的顺序、句柄和版本，只建一次索引。树干贴地更新，不给模型注册第二份碰撞。[流场生成](../Plugins/WarSimFramework/Source/WSFSpatial/Private/Navigation/WSFFlowFieldBuild.cpp)在单次单格足迹建场内缓存有向步进结果，复用已有工作区。只有实际扫掠的地表、坡度、障碍与屏障均确定通行时才省略走廊复测。多格净空和跨帧失效契约保留。
- **WSFEnvironment / WSFBattle** 按需存放每格区域掩护及燃料，区域重叠取最大值，焦土失效。树干可按破障和可燃标记撤除。独立高程版本用于贴地更新，水面变化不触发全图植被重新采高。无植被的既有战局继续走原判定，不额外消耗随机序列。
- **WSFBattleView** 的[实例渲染器](../Plugins/WarSimFramework/Source/WSFBattleView/Public/Terrain/WSFVegetationRenderer.h)只接收分块变换和战时锚点。过量实体在预览中给出提示且战前拒绝，合法实体不会被画质抽稀。草丛和灌木按块限量，显示密度不影响燃料、掩护或障碍。战斗中按高程、障碍及焦土版本刷新。
- **WSFEditor** 负责植被类型、植被库资产菜单、参数草稿、密度笔刷与 MCP 操作。局部画笔使用小块撤销，清整层和更换库沿用关卡内地形对象的事务。共享配置独立保存。地形网格、实例与预览材质始终是派生对象。

#### T5～T8 的接口和兼容性

- **WSFEnvironment** 的[附加栅格](../Plugins/WarSimFramework/Source/WSFEnvironment/Public/Terrain/WSFTerrainLayers.h)是按格心采样的数据结构，保存两组线性 RGBA8 权重和旧图已有的视觉残差。各自独立分辨率，不改变战术高程。战斗指纹覆盖主地表编号、装配后的混合索引和配方，排除原始图像和旧图迁移标记。逻辑格仍为 8 字节。
- **WSFScenario** 的[共享地表库](../Plugins/WarSimFramework/Source/WSFScenario/Public/Terrain/WSFTerrainPalette.h)按场地保存的稳定 Id 列表解析玩法资产和颜色。地形内保存库引用、稳定映射和附加图层。没有库时读取原数组。战术与战略两条装配路径共用地表解析、保活与表现快照。
- **WSFScenario** 的[关卡地形 Actor](../Plugins/WarSimFramework/Source/WSFScenario/Public/Terrain/WSFTerrainActor.h)持有关卡内的地形副本，沿用场地世界坐标。静态地面复用 WSFBattleView 的预览网格，按需重建，不写入地图包。开启动态地形的[战术剧本](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFBattleScenario.cpp)接管显示，停止或启动失败后恢复关卡地形。战局与预检优先读取入口同关卡的地形与摆放物，缺失时兼容旧预设，空 Actor 或多个地形均拒绝装配。对外提供本局临时剧本，不修改源预设。
- **WSFBattleView** 的[分块地面](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainChunks.cpp)统一接收场地快照，按投影与预算自动分档，旧图的手动倍率和距离设置不参与选档。格心和世界坐标均由同一套区间映射得出，粗边按相邻细边实际序列补点。
- **WSFEditor** 的[编辑服务](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainService.cpp)复用场地初始化、尺寸调整、笔刷和[图像交换](TerrainIO.md)。[本地 MCP](TerrainMCP.md)由关卡编辑器的地形模式自动启停，进入 PIE 或模拟时暂停，离开模式立即关闭，外部进程仅交换命令与结果。编辑器主线程负责对象生命周期、版本检查、事务和显式保存。[关卡服务](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainLevel.cpp)负责当前关卡检查、创建、导入、迁移与保存。MCP 将会话、关卡、Actor 和内容绑定到同一版本，禁止路径选图。面板直接复用 Actor 网格。[放置工厂](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainActorFactory.cpp)对正式放置复制模板，临时拖放预览不写入关卡。运行时模块不依赖 MCP、Python 或编辑器。

#### T1～T4 实现入口

- **WSFEditor** 的[资产定义与创建工厂](../Plugins/WarSimFramework/Source/WSFEditor/Private/Assets/WSFAssetDefinitions.cpp)使用 UE 内容浏览器的原生分类路径。地形与战场配置共用 WSF 根菜单。地形模板、共享库、面板和 MCP 使用同一份[地表默认值](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainDefaults.cpp)。已有场地复制为共享库时保留源配置。
- **WSFScenario** 在[地形数据](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFScenarioAssets.h)追加可选的 `GroundMaterial` 和 `PaletteColors`。场景和战略遭遇由[装配计划](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFScenarioPlan.cpp)保留材质引用和配色快照，生成地面时传给表现层。旧资产缺省沿用原地貌。格子仍为 8 字节，仿真指纹不含外观。
- **WSFBattleView** 在[动态地形](../Plugins/WarSimFramework/Source/WSFBattleView/Public/Terrain/WSFDynamicBattleTerrainActor.h)提供外观设置、容量检查和静态预览。运行时与预览共享拓扑和底色。静态预览支持脏格局部刷新，关闭水面和碰撞。[网格细分](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFBattleGroundPatch.h)在战局维护独立的基础网格预算，兼顾拾取和水网。
- **WSFEditor** 私有依赖战场表现和交互工具框架。[关卡模式](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainEdMode.cpp)托管临时地面与目标资产。[地形面板](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainToolkit.cpp)与视口共享当前标签，配置页只预览，雕刻和绘制页分别启用对应工具。[输入](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainInput.cpp)按落笔组合键选择整笔操作并按距离补点。[笔刷](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainBrush.cpp)在固定格心换算法线偏移。[地表涂绘](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainPaint.cpp)在权重图原分辨率混合八通道，按实际改动像素反查受影响格心，保留固定底色，自动更新主地表。未映射的地表首次画入时只复用整张图均为零的通道。绘制页只保留美术操作。表现层通过 `PreviewWeights`、`PreviewSurfaceColors` 和 `PreviewField` 局部同步权重、材质纹理和地表颜色。首次创建权重图或新增通道组允许完整刷新。
- 视口的[逐笔撤销](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainStrokeChange.cpp)记录首次触及的 16 × 16 格或像素块，撤销与重做交换同一份原值。新增的通道组随整笔交换数组。导入、缩放和编辑服务保留完整资产事务。操作见[试用说明](Terrain.md#试用步骤)。

### 战略遭遇默认部署（维护轮 R8）

[战略快照](../Plugins/WarSimFramework/Source/WSFCampaign/Private/WSFCampaignBattleSetup.cpp)仍提供 ±600 厘米的初始阵心。仅在使用[默认遭遇入口](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignEncounter.cpp)且双方均未匹配[分队配置](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFEncounterRoster.cpp)时，场景层按出征兵种的实际半径、槽距、朝向和[正式阵型槽位](../Plugins/WarSimFramework/Source/WSFBattle/Private/Formation/WSFBattleFormationSystem.cpp)计算两军占地。整队先移到场地允许的最近阵心。若前沿相交或随军武将的格心落位空间不足，两军沿 X 分开，尽量保留原阵心间距作为前沿间隙。场地较窄时缩减间隙，一侧抵边时另一侧补足退距。

任一侧匹配分队配置后，保留双方指定阵位，包括零偏移。场地预设与默认平原共用严格部署。全场校验仍检查水区、地表、障碍和单位重叠，武将仍按原有八格范围找位。自动调整只计算几何占地，不跨禁行地形搜索替代阵位。失败保留原遭遇，直接调用 `PrepareBattle` 的宿主仍自行安排部署。参见[遭遇装配回归](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFEncounterAssemblyTest.cpp)。

### 场地、指令与开发工具（维护轮 R6）

| 决策 | 来源与校验 |
| --- | --- |
| 战场输入 | [装配计划](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFScenarioPlan.cpp)统一读取场地、地表、环境、规则和水区。先检查配置，再按实际兵种与队形部署。写入初始水深和场景障碍后检查净空，通过才发布战局。显式预检仍检查观察用灯格，运行开局忽略这些工具数据 |
| 战略遭遇 | [遭遇入口](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignEncounter.cpp)保留战略时刻、随机种子、参战者与真实兵种表。当前入口不采集地图摆放物，引用坝门的水区无法匹配初始关闭的门时拒绝装配。仅在主动留空预设且无随军武将时使用默认平原。失败保留原遭遇 |
| 武将出生 | [初始化](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleInitialization.cpp)在严格模式下检查自动生成的武将坐标。与单位重叠时，在横纵各八格内按距离、行、列选可用格心。军团槽位保持不动。落位后仍须通过整场的障碍、地表和单位净空检查 |
| 沙盒军令 | [调试面板](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/SWSFBattleTacticalCommands.cpp)的开战、变阵与军令走唯一就绪的场景入口，沿用校验、冷却和通知。没有场景时保留直接操作独立战局的路径。有多个入口、未就绪或正在换局时拒绝提交。同步通知返回后检查会话版本 |
| 调试输入 | [沙盒 HUD](../Plugins/WarSimFramework/Source/WSFSandbox/Private/UI/WSFBattleSandboxHUD.cpp)挂载期间在默认控制器之前消费 F1～F5 整键，包含带修饰键的组合和松开事件。只在按下时切换，卸载后恢复宿主输入。正式控制器保留图层接口，不再默认绑定这五个键 |

[插件声明](../Plugins/WarSimFramework/WarSimFramework.uplugin)保留 11 个模块。Win64 Development 游戏含 10 个运行时模块，Shipping 排除 WSFSandbox，仅含 9 个正式运行时模块。宿主若曾在正式目标中引用沙盒，须同时移除构建依赖、默认模式或 HUD 配置和硬资产引用。开发工具应只在需要它的目标中启用。

### 公共战斗接口（维护轮 R5）

现有 [战斗契约](../Plugins/WarSimFramework/Source/WSFBattle/Public/WSFBattleContracts.h) 和 [仿真入口](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFBattleSimulation.h) 继续汇总原有类型。拆分保持模块、类型名、枚举编号和反射字段。使用源码的宿主更新插件后应重新编译。只需要一种数据时，推荐直接引用下表中的头文件。

| 用途 | 公共头 | 维护边界 |
| --- | --- | --- |
| 战局阶段、军令、阵型 | [WSFBattleOrders.h](../Plugins/WarSimFramework/Source/WSFBattle/Public/WSFBattleOrders.h) | 可以只声明操作意图，不依赖开局资产 |
| 战略回写、结算显示 | [WSFBattleResult.h](../Plugins/WarSimFramework/Source/WSFBattle/Public/WSFBattleResult.h) | 值快照可复制。旧超时位只代表超时，具体原因以 EndReason 为准 |
| 单位、军团、武将运行数据 | [WSFBattleRoster.h](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFBattleRoster.h) | 会话拥有数组，增援可能重分配。不要跨增援保留元素引用或跨局保存下标 |
| 弹丸与普通攻击观测 | [WSFCombatTrace.h](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFCombatTrace.h) | 同一射手可能有多发在途，按观测序号识别 |
| 技能轨道快照和同步事件 | [WSFSkillExecution.h](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFSkillExecution.h) | 施放时复制关键帧。接收回调时不得重入推进或替换战局 |

不依赖偶然的传递包含。只引用行军快照、场景摆放或预设的代码若还会操作战局或战斗规则，需要直接包含相应的仿真或契约头。世界子系统仍按值持有战局，保留原有引用上报与释放顺序。

### 宿主输入和会话约定（维护轮 R1）

- [资源账本](../Plugins/WarSimFramework/Source/WSFCore/Public/Types/WSFTagValueMap.h)由公开方法维护严格升序。来自反射、手填数组或旧档的余额与成本若含非法标签、重复或乱序，整包预检及支付均失败，不修改原数据。合法非正成本仍跳过。指纹记录实际顺序，不隐式排序。
- [元素识别](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Elements/WSFElementReactionMatrix.cpp)和[天气识别](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Weather/WSFWeatherSystem.cpp)优先匹配原生标签层级。自定义标签仅兼容明确列出的完整末级名称。以前靠名字局部匹配的自定义资源应改为原生标签后代或明确别名。未知天气保留原标签，不借名称改写物理量。
- [默认战略遭遇](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFEncounterRoster.cpp)以完整阵营句柄判断玩家身份。参战玩家在战术快照中映射至左侧，默认观察者在左、AI 在右。非参战玩家保留相遇顺序。战略层仍按原始军团句柄回写。兵种行和诊断都使用实际遭遇表，预设可以不提供自己的兵种表。
- [换局时的战斗观测](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleInitialization.cpp)按会话清空，直接换局成功后须重新选择观察单位。输入预检失败保留旧局记录，实例上的扩展注册与通知监听不随观测记录清空。

主干以空白 WarSim 工程承载开发自动化。使用插件的项目负责资产、地图、剧本和游戏入口。完整体验版保存在本地 `archive/0.3.0-demo` 的 `8192574`，不构成主干依赖。版本边界和验证方法见[交接看板](Roadmap_Status.md)。

## 1. 核心愿景与架构铁律

本插件 **`WarSimFramework`**（前缀 **`WSF`**）作为系列单机 SLG 的通用技术底座，延续《三国群英传 2 / 3》60~120 秒（默认 90 秒）干脆利落的主帅决策爽感，以**演义写实物理向（保持克制）**补齐战时可变地形、水火冰烟元素联动、天气风向与昼夜视野策略，坚持**“少量关键决策 + 自走”**（杜绝 RTS 散兵微操），并围绕**“硬核物理内核 + 可插拔软规则层 + 局内可视化透视调试”**支撑“边开发、边玩、边定型”。

### 模块化拆分三原则
1. **DLL 模块级拆分看“依赖隔离、玩法可裁剪、正式包与开发沙盒隔离”**：调整为 **11 个 `.Build.cs` 模块**，构成严格单向无环依赖图（DAG）。
2. **强双向物理耦合域采用“外合内分”**：地形、水体、天气与地表元素在同一张 2.5D 栅格上强双向交互，合于 **`WSFEnvironment`** 一个模块内以保障缓存局部性与零循环依赖，但在代码内部严格物理隔离为 **`Terrain / Hydrology / Weather / Elements` 四个可独立开关与单测的子求解器**。
3. **正式表现层与开发调试沙盒彻底解耦**：正式战场渲染（`WSFBattleView`）零测试文案、零作弊代码；所有实时调参面板、刷兵变天抽屉与 **F1~F5 五层可视化透视调试器**全部剥离至独立的 **`WSFSandbox`** 模块。

---

## 2. 11 模块拓扑与依赖关系（`WarSimFramework.uplugin`）

维护轮 R2 清理了范例生成工具留下的编辑器依赖。[插件描述](../Plugins/WarSimFramework/WarSimFramework.uplugin)不再代替宿主启用 EnhancedInput、CommonUI、Niagara 和 GeometryProcessing。需要这些功能的宿主应自行声明插件和模块依赖。引擎或其他插件也可能启用它们。动态网格仍由 GeometryCore 和 GeometryFramework 提供。

开发自动化专用的跳过重整、支援和掩护开关、无消费者的重整与支援累计值及纪律停止探针已移除。它们只存在于 `WITH_DEV_AUTOMATION_TESTS`。原有正式接口与序列化字段保留。

箭头从调用方向依赖模块。图中省略部分对底层模块的重复连线。以各模块的构建声明为准。[WSFScenario 的构建声明](../Plugins/WarSimFramework/Source/WSFScenario/WSFScenario.Build.cs)公开依赖 Core、Spatial、Environment、Unit 和 Battle，私有依赖两个 View、Campaign 和 InputCore。

**战略场景入口**　[可摆放的战略场景](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignScenario.h)直接组合空间节点、道路、开局库存和军团，复用战略 Pawn 的输入与唯一仿真。重开时重新装配并通过正式初始化校验，失败保留原会话。InputCore 私有依赖用于本地输入。

**战略命令边界**　[战略仿真](../Plugins/WarSimFramework/Source/WSFCampaign/Public/WSFCampaignSimulation.h)增加暂停单步、修改空闲道路基础代价、变更无驻军据点归属、路线预览、当期粮食转移回执。沿用强类型句柄及图节点归属组，零代价封路。禁止修改军团当前占用的道路，避免封锁造成除零、途中瞬移或非法存档。预览从下一节点起算，实际到站重新寻路。补给先于当期行军，从当前边的出发点沿友方控制链验算粮道。真实到账时记录来源和数量，未到账仍消耗随军存粮。回执与行军插值轨迹一样只在内存中保留，初始化、读档或新时段清空。存档版本仍为 2，既有调用无需改参数，使用插件二进制的宿主须重新编译。

[战略视图](../Plugins/WarSimFramework/Source/WSFCampaignView/Public/WSFCampaignPawn.h)只转发命令并刷新实例批次。交互由视图转发，路线、归属、粮源和接敌时间以战略层的校验与结算为准。

**战略遭遇与世界切换**　战略 Pawn 和[交接服务](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignJourney.cpp)交替持有同一份战略模拟器。仅切图期间由 GameInstance 子系统持有在途数据，包括选中军团、城池与原地图包名。世界启动时校验目标包和一次性序号，再消费交接。没有接收者或装配失败时退回原图。

[入战与回写](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignEncounter.cpp)复用战略快照的阵营、将领、兵力、种子和时辰。场地、规则、武将模板及兵种表可配。[编制转换](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFEncounterRoster.cpp)仅在入战与结算执行，按来源兵种匹配多个分队，按权重守恒分兵，未匹配时保留原队。回写检查交接序号、战局版本和战略遭遇序号，分队人数完整且编号唯一才合并到原军团。未配置战术地图时仍可在本世界布阵。未指定入战兵种表时保留遭遇，等待宿主处理。

**城建入口**　[战略场景配置](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCampaignScenario.h)允许据点指定初始建材和禁建格，场景可选开局城市与建筑方案。方案为空时保留既有默认值。开局仅进入己方有效城市，遭遇待处理时留在战略层。城内单步与连续推进共用战略时钟，遭遇或失去控制权时退出城建。[城建状态栏](../Plugins/WarSimFramework/Source/WSFScenario/Private/Campaign/WSFCityStatus.cpp)读取预览与施工队列，沿用既有网格、经济结算和 v2 存档格式。

**补给性能边界**　一个时段先结算全部生产，再按稳定军团句柄依次补给，到全部补给结束才移动和换旗。供给期间仓库库存只会减少，因此在归属相同、出发点相同且没有地形覆盖规则时可以复用最近粮源。仓库耗尽后立即重新查询，同段无源结果只对相同条件复用。任何非空地形覆盖表均独立寻源。缓存按时段清空，不进入存档。地图静态标注只在地图批次、相机矩阵、场景变换或视口尺寸变化时重新排布，优先据点、避让重叠，最多显示 64 个静态标签，移动中的选军单独投影。缩放平移可查看密集区。

**城建预检与回执**　[网格](../Plugins/WarSimFramework/Source/WSFSpatial/Public/Grid/WSFCityGrid2D.h)返回越界、占用或地形限制，[战略层](../Plugins/WarSimFramework/Source/WSFCampaign/Public/WSFCampaignSimulation.h)补齐开工条件，原布尔接口与提交都调用相同检查。视图只翻译结果并累加单施工队的剩余工期。进城时订阅一个据点的生产与调粮回执，复用结算已有的四向邻居结果，保留最近一段的实际增量和双方建筑编号。离城、换城或成功读档即清空。回执不影响正式状态、存档与战斗帧管线。

**存读边界**　快照版本、校验与恢复由战略模拟器管理。宿主自行设置存档槽位、触发方式和持久化位置。

```mermaid
flowchart TD
    WarSim["空白宿主 WarSim（开发自动化）"]

    subgraph DevAndEditor["开发调优与离线工具层"]
        WSFEditor["10. WSFEditor (Editor: 资产注册与配表校验台 / 独立技能时间轴与 3D 试演)"]
        WSFSandbox["9. WSFSandbox (局内调参刷兵沙盒 HUD + F1~F5 五层可视化透视调试器)"]
    end

    subgraph ViewLayer["场景解耦 3D 表现层"]
        WSFBattleView["7. WSFBattleView (DynamicMesh动态地形水体 / 可插拔士兵渲染后端 / 宽幅横轴镜头)"]
        WSFCampaignView["8. WSFCampaignView (战略镜头 / 曲线行军 / 城建摆放)"]
    end

    subgraph SimLayer["玩法纯数据模拟层"]
        WSFBattle["5. WSFBattle (Simulation / Formation / Organization / Behavior / Kinematics / Combat / Skills / AI)"]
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
    WarSim --> WSFCore
    WarSim --> WSFSpatial
    WarSim --> WSFEnvironment
    WarSim --> WSFUnit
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

- 正式 Runtime 模块。场地、剧本、军团与障碍描述、表现装配、蓝图命令和事件由本层协调。内部按战术、战略、交接、摆放与交互分工。场景层无具体关卡名称、试验脚本或作弊权限。正式运行不依赖 Sandbox 和 Editor。
- Battle 持有行军命令、执行物理与通行判定。世界子系统统一分配 30 Hz 步长。视图只读快照，Sandbox 发出实验操作并显示诊断。复用原生时钟、二维空间算法和批量渲染，禁止为每个士兵生成 Actor。地表、障碍及环境变化应同步失效相关通行缓存。
- 生命周期从配置校验、稳定排序、构造战局到表现就绪。重开撤销旧命令及订阅，重新绑定新局的单位表现，失败要能定位到场景对象。蓝图通过领域命令与只读快照访问，禁止修改底层数组。
- 两个 View 不互相依赖。战略战术交接由场景层对接 Campaign 的入战和战报接口，不重复结算。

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
  - **大图战斗流场**　[战斗导航](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleNavigation.cpp)在至少 65,536 格且部队采样区小于半图时使用[局部流场](../Plugins/WarSimFramework/Source/WSFSpatial/Private/Navigation/WSFFlowFieldBuild.cpp)。只为实际触达的 16 × 16 格区块分配积分、方向、堆槽和通行缓存，按世界行列裁决同代价格。空目标释放工作区，不分配整图。积分继续沿原网格按代价、格号排序，搜索可越过采样区。方向需要的邻格全部结算或已证明没有路径进入时才停止。默认零半径组无实体使用时仅保留建场输入。单位越界或调试读取时，在写锁内释放对应方向的局部缓存并生成完整场。目标、几何、危险代价和调色板独立检查。两条路径使用同轮建场的通行表、抓地力与危险快照，几何已过期时等待重新建场。多格净空和单独的行军、撤退寻路仍沿用完整求解。
  - **城池建设（`FWSFCityGrid2D`）**按 `BuildingInstanceId` 有序存储占地记录，支持 90° 旋转摆放检测与 Chebyshev 邻接扫描。预览搜索矩形先与地图求交。小范围扫描直接在输出数组中去重，累计 16 个不同建筑后使用局部集合判重，始终按行优先的首次命中顺序输出。
  - **点线拓扑图（`FWSFCampaignGraph`）**：采用纯空间节点句柄 `FWSFGraphNodeId` 与整型分组 `OwnerGroupId`，支持按道路地形标签定制行动代价/水陆禁行、有向边顺逆流回调与关隘阻断感知的可采纳确定性 A* 寻路。

    - `GetNodes` 和 `GetEdges` 提供只读视图。节点及道路经 `AddOrUpdateNode` 和 `AddOrUpdateEdge` 修改，归属变更使用 `SetNodeOwner`。反射读档后自动重建邻接索引与启发距离下界。动态道路倍率未声明可靠下界时采用 Dijkstra，已知下界时使用 A*。

### 3.2 `WSFEnvironment`（“外合内分”的天时地利物理引擎）

[环境协调器](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/WSFEnvironmentSimulator.cpp)每 64 个连续格跟踪水冰、元素、计时器和危险代价活动。按水文子步数和点火邻域扩展逐行区间，保留原来先行后列的计算顺序与随机数消耗次序。暴雨可在任意低地生泥，元素求解退回全图。发放可写视图后持续检查外部写入。活动位与区间仅用于调度。

> **2026-12-16 正式封板**。沿用 §3.1 的封板约定，冻结四子域边界、公开接口和数据契约。环境层维护格级状态与反应事件，单位伤亡、士气及观察方视距由 Battle 结算。缺陷修复、回归测试和必要优化可继续进行，契约变更须单独评审。

对外通过 `FWSFEnvironmentSimulator` 暴露统一的 `Step5Hz` 与环境修改原语，内部含 `FWSFEnvironmentSolverToggles` 独立开关及 4 个解耦子域：
1. **`Terrain/`（地形与高程形变）**：`UWSFTerrainProfile` 通行/防御/隐蔽/可燃配置，`FWSFTerrainDeformSolver` 弹坑/土垒形变与动态城门/水坝阻挡改写。
2. **`Hydrology/`（水体漫灌与冰封破冰）**：`FWSFHydrologySolver` 多子步质量守恒洪水演进（默认 4 子步 `0.36` 扩散系数满足 `<= 0.40` Jacobi 稳定界）、严寒浅水结冰（`bFrozenSurface`）、巨石/烈火破冰坠河区域解算。
3. **`Weather/`（天气风场与昼夜照明）**。开战时锁定 `FixedTimeOfDayNormalized`。仿真层统一生成夜间光照网格，固定光源半径 6 格，存活持炬单位半径 520cm。模型、地形、索敌和 F5 共用光照结果，近身夜视按观察方补充。远程索敌沿视线逐格检查浓烟。
4. **`Elements/`（地表物理化学反应）**：`FWSFElementalSurfaceSolver` 先读取本次元素步开始时的邻域，记录待点火类型，再处理本格衰减，最后统一点火。最后一刻的火油仍可被点燃，新火源从下一刻起参与传播。即时点火与周期演算共用水文灭火线和蒸汽时长。

[环境协调器](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/WSFEnvironmentSimulator.cpp)为内部点火、破冰等操作登记受影响范围。公开可写视图允许长期持有，继续复核。漫灌按上一次实际差分范围清理临时缓冲。夜战[照明](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Weather/WSFWeatherSystem.cpp)按光源变化重建静态层，恢复旧火把范围后按原顺序叠加移动光源。夜间静态层占每格 4 字节，光源快照按需另占每格 2 字节。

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
- **编辑器工具（`WSFEditor` E1）** 在内容浏览器注册战场技能、战斗规则、战术地形模板与战术剧本，战斗规则沿用 UE 数据资产详情编辑。原生数据校验和“工具 → WSF 配表校验台”共享只读检查。校验台对数据行副本执行导表规范化，按引用追踪技能与表现资产。仅在显式选择战斗规则时，才用空战场调用 `IsSkillAllowedInPhase` 检查所选技能和武将初始技能。结果保留来源路径和字段位置，不持有资产。
- **独立时间轴（E2）** 通过 `FAssetEditorToolkit` 管理资产保存、关闭与停靠。详情面板与时间尺操作同一资产。每次拖动只在松开时产生一次编辑事务，按时间稳定排序，仅调整当前轨道。同刻交换是显式操作。外部改动及撤销重做清除过期选择。
- **编排预览（E3）** 每个窗口拥有独立的 `FPreviewScene`。时间尺为播放、逐帧、倒拖和动画采样提供统一游标。使用临时选择的蒙太奇与预览网格，按段落、播放倍率定位，不触发动画通知。橙色与绿色分别表示判定与环境范围，瞬时轮廓保留 0.2 秒便于观察。演出轨显示参数。显示时长不参与战斗计算。
- **战场试演（E4）** 在固定种子的独立小型战场调用 `FWSFBattleSimulation` 正式施法接口。先检查源技能阶段，再对临时副本免除法力与怒气消耗。宿主专有载荷不参与试演。战场使用 100 厘米格，施法原点对齐视口原点，向前按 30 Hz 推进，倒拖时重新入战。单次最多追赶 12 帧，界面显示当前帧和请求帧。

**入战数据边界**。宿主将战略累计时段传入 `CampaignTick`，独立战斗默认取 0。先预留显式武将句柄，再为缺省项分配编号。重复显式句柄使整次初始化失败，原战局保留。武将属性按 Core 字典序重建，重复标签取最后一个有效值。显式零值与未配置分开处理，生命下限为 1。

**装备与资产**。非空 `EquippedSkillIds` 按槽整体覆盖模板，否则沿用 `InitialSkills`。宿主可以预填 `ResolvedSkills`。世界子系统只在准备阶段尝试用 Asset Manager 补齐已注册的主资产，直接调用仿真的宿主自行提供装备映射。无效或无法解析的槽位保持为空。同一武将引用同一资产的槽位共享冷却和次数。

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
| [接敌位置](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFTacticalIntent.cpp)、[移动朝向](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFUnitMovement.cpp)与[冲击](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFUnitCollision.cpp) | 近战优先保留已接敌者的实际位置，后到者按稳定索引选择可用接触点。领袖转身攻击时保持行军阵型朝向。冲锋须以有效速度主动跑过自身直径，首次接触敌人即消耗冲势。上次接触的敌人阵亡或双方拉开至近战范围以外一个身位后，可以重新助跑。行为规则和实际执行动作分别记录 |
| [场景入口](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFBattleScenario.h) | 编组在军团、武将、地形和障碍全部就绪后统一校验，随后下达初始行军令。蓝图可变阵、换帅和调整能力，行为模式仅供查询。正式场景、沙盒和自动化共用入口 |
| [编辑器预览](../Plugins/WarSimFramework/Source/WSFEditor/Private/Scenario/WSFFormationDetails.cpp) | 直接调用运行时阵型生成器，允许旋转预览、模拟减员和编辑自定义槽位。校验器分别检查行为、阵型、编组以及剧本引用 |

**兵种与行为。** 多个兵种可以共享同一模式。编辑器校验、场景重开与战局初始化均检查模式的必需能力和兵种弹道。编组使用的候选兵种必须有有效绑定。运行时增援须与已部署的同名兵种一致。没有编组的旧兵种表可以保留空引用。临时授权和封禁只影响规则可用性，不更换模式。

**决策与执行。** `GetTacticalStatus` 提供只读快照。行为求值保存决策帧、命中规则、进入或维持条件以及首个满足的 Any 下标。运动学和战斗分别记录本步执行的移动、防御、实际攻击及其目标。

**身份和生命周期。** 资产用军团摆放编号，场景解析到本次战局。公开调用使用带会话世代的完整军团句柄和从零开始的原始编制下标。该下标在本局不复用。独立武将沿用武将句柄。紧凑槽号仅服务当前布局。主动卸任、在任、暂时脱队和阵亡分别对应 Unassigned、Active、Separated 和 Fallen。脱队按成员到自己应在槽位的误差判断，内外两个阈值避免频繁切换。阵亡后可手动指定继任者。战局通过 AddReferencedObjects 保持当前阵型和行为资产，重开时清空编组、临时授权和决策记忆。

**行军和交战。** 一组共用一位在任领袖，只接收一个集结点。将受令军团的外层偏移从目标扣除得到领袖终点，成员槽位由领袖位置叠加旋转后的两层偏移得到。普通领袖所在军团的外层偏移视为零，领袖自身保留原点。布阵期允许领袖减速等待、局部槽位临时收拢，最终按真实位置判断入槽。原始军团部署和旧式换阵入口拒绝改写已编组军团，应通过场景换阵。接敌开战时清除布阵目标，保留编组。交战中的新目标只覆盖受令队伍的移动方向，保留攻击冷却与硬直，敌我全场仍每步统一推挤。到达快照保留一个逻辑步，下一步恢复自主行为。溃逃、鸣金和进入追击或结算均解除战时行军。军令、撤退、溃逃和硬直仍受正式战斗规则约束。举盾按自身朝向抵御正面普通攻击，架枪使用驻定质量与冲锋反制。两项授权独立。未启用编组且使用旧兵种表的场景沿用原战斗流程。

**项目扩展。** 首选场景配置和蓝图。需要新的原子条件或动作时，项目模块可通过 `Simulation.GetBehaviorExtensions().RegisterCondition` 和 `RegisterAction` 注册本项目标签、所需能力和只读函数。动作回调只输出意图，返回 false 时继续尝试其他规则，仍经过内置通道授权。扩展表属于仿真实例，重开复用，项目卸载前传入空函数指针注销。不要在回调里直接修改仿真、访问真实时间或使用非确定性随机源。示例见[项目扩展测试](../Plugins/WarSimFramework/Source/WSFBattle/Private/Tests/WSFBehaviorProfileTest.cpp)。阵营 AI 继续负责宏观军令。当前战略军队与战果契约保持 0.2.0 的编制粒度。

#### 0.3.0 战斗、可见性与弹道

- **场景配置**　[障碍摆放](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFScenarioPlacement.h)按物理通道掩码分别控制移动、弹丸与视线，默认三者全开。只有显式要求贴合高度时才缩放模型。已有障碍可在布阵或交战的逻辑步之间启闭，运动体重叠时拒绝关闭相应通道，技能派发和步内回调期间禁改。处理通过后即刻刷新路线与可见性，已发出的弹丸保留。
- **视野**　[个人视线](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleVisibility.cpp)在远程索敌、选武器、掩护、冷却续瞄与实际出手时核验。沿用天气、昼夜照明与烟幕判定，再对地面上方 150 厘米的双方眼线查询 Vision 形状。山脊沿用原有可抛射越障规则。运动体直达、近身接触与弹丸命中分别判定。空间桶保存有效通道摘要，烟幕快速排除与逐格验证共用判据，环境变脏时保守检查。
- **受压退路**　[小队决策](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFSquadDecision.cpp)仅在受困重试、上一轮无方向且本轮常规退路全部被堵时，允许在纪律圈内沿边斜退。起步必须远离最近威胁，预估一个身位后与近敌的最小距离须增加。保持原有决策频率并复用邻域查询。
- **观察与对照**　[场景选项](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFScenarioAssets.h)默认使用原表，不启用诊断。TrajectoryOverride 只覆盖主队兵种表行已有的远程方式，bDisableScatter 只关闭本局普通远射的随机散布。保留已有的调试元数据，正式战斗不依赖沙盒。
- **诊断成本**　[战局接口](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFBattleSimulation.h)的 ObserveCombat 只选择一个单位，普通攻击结算同时记录出手检查点、轨迹和首个受害者。观察编号只关联该次出手，不参与选敌、随机数或确定性摘要。未开启时不收集路径。换人或下一次出手时替换旧样本。

#### 战斗管线

- [战斗契约](../Plugins/WarSimFramework/Source/WSFBattle/Public/WSFBattleContracts.h)声明 `UWSFBattleRuleConfig` 与开局参数，并汇总军令与战报。
- **`Formation/`** 负责方阵、锋矢和疏阵的槽位排布。战前拖动军团或切换阵型时，先按实际碰撞半径逐兵校验候选位置，全部合法后才提交。战中变阵由单位逐步归位。增援、部署和变阵均检查队内槽距。严格部署保留军团槽位，自动生成的武将可在重叠时另选位置，`GetInitialOverlapCount()` 统计初始化时相交的单位对。战前提交新位置后立即刷新光照和视野。
- **`Kinematics/`** 按移动标签、最大爬坡高差与实际碰撞半径分组复用双向流场。兵种坡角默认值 -1 沿用 150cm 高差，地表抓地力默认 1，非正通行代价禁止进入。推挤按双层空间哈希检索相交圆盘，隔障交互使用 `CanInteractLocally`，常规位移经 `ClipMotion` 裁剪。动态造障按单位顺序预留逃逸出口，任一单位无合法落点时取消本次放置。
  - 地表变化导致当前位置禁行时，使用 `PlanEscapeToTargetField` 搜索合法落点。临时通行范围限于已重叠的禁行地表和不超过当前圆盘覆盖最大水深的液态深水，保留水工设施、几何障碍和坡度限制。每帧按移速向出口移动，无出口时停留。
  - 零半径走廊用 DDA 逐格检查静态与动态禁行，穿过公共顶点时同时检查两侧格子。正半径实体按扫掠胶囊体检查禁行格。
- **[弹道模拟](../Plugins/WarSimFramework/Source/WSFBattle/Private/Combat/WSFProjectileSimulation.cpp)** 在每个逻辑步比较弹道障碍、地表和敌人躯干的最早接触。地表按格心和格边分段，检查双线性高度与射线之间的最小净空。平射另查阻挡材质，抛射上升段也检查实体，下落段检查单位和水面。普通抛射初速度按固定步重力积分反解。比较受击防区、生命和按初始编制归一化的士气变化。
  - 远程索敌按最大高差加成和顺风加成计算候选范围。精确筛选、冷却期目标保留与只读射程查询共用双方所在格的相对高差，只有抛射计算正向风力投影。整体平移地形高程不会改变射程。
  - 平射、下落接触、落地单体和范围效果统一用 `QueryOverlappingDiscs` 获取候选。查询只提供效果自身包络，空间哈希按目标实际半径扩展，后续几何判定沿用同一接触余量。
- **`Skills/`**：战前军师技与战中武将技统一多轨时间轴执行器（受击覆盖率封顶士气震慑、环境联动、原机位顿帧压暗）。
- **`AI/`**：`IWSFBattleAIDirector` 可插拔战术 AI 接口与默认演义对手 AI 实现（含开场技能预热窗口与战术目标评估）。
  - 默认军令、方阵索敌与流场目标共享军团和武将的可见性。目标出现或消失时使流场失效，下一次移动前重建。无可见目标时保持军令，进军部队沿战场纵深搜索。
- **`Simulation/`** 协调帧管线和单局结算。鸣金后单位向己方边界移动，越线后退出在场集合。`bAlive` 表示在场且存活，`bWithdrawn` 表示已经撤出。军团 `AliveCount` 统计在场士兵，`GetTotalAliveSoldiers` 和战后生还人数包含已撤出士兵。撤出的武将不参与俘获判定。
- **世界子系统** 先用时钟副本计算每个渲染帧的可执行步数，再按实际执行步数提交逻辑帧号。顿帧按真实时间消耗，结束后只用剩余时间推进仿真，进入结算立即停止。
  - [世界子系统](../Plugins/WarSimFramework/Source/WSFBattle/Private/WSFBattleWorldSubsystem.cpp)复制传入的规则模板，局内调参随重开复位。直接调用仿真初始化会持有传入对象，若要局内独立修改，调用方应传入副本。暂停、常规倍率、手动减速和技能瞄准分别记录，两种减速均解除后自动恢复常规倍率。阶段切换或施法资格失效时由控制器取消瞄准。

### 3.5 `WSFBattleView` 与 `WSFSandbox`（纯净表现 vs F1~F5 透视调试沙盒）

**动态地表更新**　[分块变化检测](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFBattleTerrainChanges.cpp)按 64 × 64 格核对场地、水深、元素与夜间光照，静止干地跳过顶点和拓扑计算。高度变化扩展至相邻块，液态水和火焰继续动画。跟随地面升降且需要地表代绘的障碍才会因高程变化推进形状显示版本。显式编辑障碍、天气、拓扑换级和水网初建仍可触发全图工作。[水网更新](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFBattleWaterUpdates.cpp)按块定位受影响面片，波纹只更新颜色，水位变化同时更新相邻法线及共边缓冲。原始高度、坡度判定、近景插值和相机换档沿用既有精度。[实图性能回归](BattleTerrainPerformance.md)分开测量 30 Hz 逻辑步与固定镜头帧时间。
- **`WSFBattleView`**：内置 `UDynamicMesh` 动态地形水体渲染、`IWSFSoldierRenderBackend` 可插拔士兵渲染后端接口（内置分批 `UInstancedStaticMeshComponent`，可与 VAT 士兵和 `ACharacter` 武将混合绘制）、锁定水平偏航角（`Yaw = -90°`）的宽幅横轴镜头与 `0.1x` 子弹时间瞄准控制器。
  - 每次新战局创建后，宿主可按兵种行名调用 `BindTroopVisual`。网格原点位于足底，正 X 向前。材质第 0 槽使用兵种的 VAT 材质，按实例读取通道 0 至 3，依次为战斗逻辑秒、动作枚举、左右侧（0 / 1）、单位序号。动画纹理、帧区间与采样逻辑由宿主材质提供。
  - 场景、遭遇战和增援使用 [`BindTroopVisualBatches`](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Rendering/WSFBattleMixedVisuals.cpp)。同兵种共享网格和材质，默认每个军团独占一个实例组件。需要持有整行唯一组件的宿主继续调用 `BindTroopVisual`。控制台可在绑定前[切换回按兵种连续分批](BattleTerrainPerformance.md#判读)。
  - [军团固定槽](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Rendering/WSFBattleSquadSlots.cpp)以军团完整句柄和兵种行区分归属。阵亡立即清空所属槽，增援先复用本队空槽，超过原容量才扩容。迷雾中的活兵保留槽位。两种隐藏均清除真实位置、三轴缩放归零，四通道写入 `[0, 0, 0, -1]`。可见兵的通道 3 仍是仿真单位序号。实例总数表示容量，战斗人数由仿真提供。整队不可见时隐藏组件，全灭持续 1 个战斗秒后回收，暂停不计时。重绑和重开清理旧槽。
  - [内置批量提交](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Rendering/WSFBattleCrowdRendererActor.cpp)把各批的目标序列与组件已存的局部矩阵、实例动画数据分别比较。按需增删尾部，未变前缀和后缀无需重传，等数变换和动画更新由 UE 的实例管理器登记变化。暂停仍处理单步、布阵、可见性、地形贴合及独立计时的军旗。插件自定义后端的同步契约保持不变。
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

### 3.7 回归与确定性边界

六个仿真模块的头文件和实现文件均接受禁用函数扫描，实现文件还检查确定性浮点作用域。开局种子派生两条独立的 `FWSFDeterministicRng` 流，分别用于战斗与环境。相同输入的逐帧回归覆盖同一平台的双实例，跨平台一致性仍需多架构实测。

## 4. 场景与战术运行契约

### 0.3.0 封板时的运行契约与兼容性（历史编号 R0～R5）

沿用现有 11 个模块。以下变更纳入 0.3.0 封板基线，保留旧调用入口。

- **R0 同图重开**　已有战局时，[场景](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFBattleScenario.cpp)先在临时仿真中验证整套部署。重叠、越界等预检失败保留原会话、暂停与表现。只有编制调整才允许在原位置附近尝试平移。该保护范围止于部署预检，未承诺接管后表现资源创建失败可自动复原。
- **R1 结算通知**　[世界子系统](../Plugins/WarSimFramework/Source/WSFBattle/Private/WSFBattleWorldSubsystem.cpp)进入自然结算时冻结战报。阶段与末步回调不能同步换局，结束请求按原会话延后。完成事件交付一次，监听器可在此时开新局。主动提前取消仍无战报。跨世界回写见第 2 节。
- **R2 能力与物理**　[标签解析](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleSimulationInternal.h)区分原生层级和兼容用的精确叶名。旧表若靠名称片段获得效果，须改用受支持的标签或显式字段。初次装配和增援时解析军团物理特征，运行中改表需重新装配。骑乘属性与冲锋授权分别判断。
- **R3 冷却**　[计时实现](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleSimulation.cpp)保留秒数接口和步内执行顺序。标准 30 Hz 下，普攻、技能、硬直和军令按起始时长减去已过整数步数除以 30，首个达到时长的逻辑步归零。非标准步长按实际秒数推进。独立步进拒绝非正数、非有限数和超过 60 秒的单次输入。冷却余量参与校验，跨版本复演应重新记录指纹。
- **R4 导航与索引**　[空间索引](../Plugins/WarSimFramework/Source/WSFSpatial/Public/SpatialHash/WSFSpatialHash2D.h)新增活动掩码入口，保留原单位下标和遍历顺序。[在线批量寻路](../Plugins/WarSimFramework/Source/WSFSpatial/Public/Navigation/WSFTacticalPathfinder25D.h)按原顺序接收依赖前次结果的请求。同一批只借用只读地形、障碍和代价视图，阶段、通行组或半径变化时开始新批。仅可见性变化时复核目标，实际地形与通行代价变化仍触发失效。
- **R5 表现与调试**　仿真提供只读可见性修订号，刷新视野时推进。内置群体渲染按受管仿真快照分别缓存成员与军旗可见性。采样字段仅在开发自动化构建中启用，计时不参与战斗决策。

**2026-12-21 · 军团战术。** 军团感知与接战沿用 WSFBattle 内的编组、战术阶段、武器和运动系统。军令限定移动权限，军团根据成员报告选择主敌、接战距离和阵心，阶段规定动作许可，成员在许可内完成避障、自卫、分援和具体出手。指挥编组可共享领袖、行军和掩护请求，军团分别保存主敌、阵位及分工。阵营情报用于行军引导，目视、弹道和局部可交互性独立复核。

- 战术采样复用成员邻域查询。普通步每三帧更新一次，换令、授权变化和伤亡可提前刷新。只按本轮收到报告的军团和独立武将归并，禁止用远方阵心替代射手的视线。暂停刷新不累计行程和阶段时长。
- 行为配置补充感知、接战和理想距离带，使用厘米和有效武器区间比例。读取旧资产时采用默认值。军团观测经战术状态供运行时及调试器读取，出手权仍由能力、阶段、武器、朝向和战斗规则共同决定。兵种表无需按对手建立特判。

#### 会战中的军令、前线与重整（2026-12-24）

- [军令](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleSimulation.cpp)按阵营记录是否成功受理过显式指令。冷却归零不撤销命令，重开清除。初始的默认推进枚举仍允许编组执行原有待命策略。显式推进或猛进时，[战术仲裁](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFTacticalOrders.cpp)允许具备移动能力且有移动纪律的队伍在接敌前行进。领队使用阵心到前导点的方向，不把阵心的目标位置当成个人槽位。守点、贴身威胁、回避、强制行军和接战后的重整仍分别裁决。
- [前线与导航](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleNavigation.cpp)以可见战团为先。正战有未溃战团可见时，溃军不再吸引全军流场。追击阶段重新纳入溃军。个人近战仍可处理贴身敌人。[默认指挥](../Plugins/WarSimFramework/Source/WSFBattle/Private/AI/WSFBattleAIDirector.cpp)排除已溃双方的兵力，失去迂回条件时改令。未发现有效战线则不据隐藏信息改令。
- 独立军团减员后，阵心与槽位均以幸存者为基准。原槽位减去存活成员的平均槽位，保持相对位置，避免只剩后排时产生反向漂移。仅对减员且未溃的独立军团做线性求和，不新增邻域搜索。编组继续使用自己的领袖、战斗锚点和归槽规则。
- 溃退军团的自然恢复上限为满士气乘以幸存编制比例。已有士气不因上限下调而扣减，重整仍须达到原有士气与人数门槛。此调整作用于所有战场，未改变原有结算顺序与超时平局规则。旧版军令复演须按当前行为重新核对结果和指纹。

### 水文与战场通行

#### 同城水循环 E1～E6

- **场地与归属**　[地图水文](../Plugins/WarSimFramework/Source/WSFScenario/Private/Terrain/WSFMapWater.cpp)沿用原高度场、格距和已编译主地表。空场景按 5 Hz 推进，城建由战略时钟结算，开战时冻结战略时间，布阵和交战从同一快照开始。重试、取消和战报提交均丢弃战时副本。开发演示借用地图时钟，战前装配只能读取演示前的水情。
- **长期状态**　[战略推进](../Plugins/WarSimFramework/Source/WSFCampaign/Private/WSFCampaignWater.cpp)在结算生产前按日历秒和时段中点的昼夜状态积分，每时段统一处理一次气象收支与有限次扩散。镜头、加载、局内倍速均不改变结算次数。通过 `SetCityWaterWeather` 给指定城市设置下一时段采用的降雨和潜在蒸散率。遭遇时拒绝修改。离城仍推进，失败时整批保留原水情。战略时段内的河流传播属于近似，不能据此还原真实洪峰到时。
- **存档**　[四版存档](../Plugins/WarSimFramework/Source/WSFCampaign/Private/WSFCampaignSave.cpp)逐城保留已结算时段、地表水、截留、单层土壤、舍入余量、冰面、泥泞、河床、边界和收支，以及离城计算需要的地基和主地表。未启用水文沿用二版或三版。载入仍核对城市布局及水文配置，已改布局的关卡不能直接套用旧版城市快照。每座 1024² 启用城市的逐格长期数组约 24 MiB，另有临时工作区。
- **求解**　[水量收支](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFWaterStep.cpp)依次结算天气和土壤交换、来水、原精度漫灌与冻结、出水。边界在场景装配时按唯一编号编译。静水平衡时跳过重复扩散，水量、地形、阻水和冻结条件变化会唤醒。旧图沿用原有暴雨低地生泥。启用后按土壤饱和度、入渗倍率和滞回决定泥泞，覆盖明水的地面只计涉水代价，湿土抑制蔓延并加快燃料消耗。
- **表现与调试**　[水面组件](../Plugins/WarSimFramework/Source/WSFBattleView/Public/Terrain/WSFWaterSurfaceComponent.h)负责分块水面和冰层，宿主指定水面材质。关卡设置、边界单位、试验时长和收支口径见[地图水文与空场景演示](Terrain.md#地图水文与空场景演示)。地面湿色、粗糙度与泥泞的输入约定见[地表材质](TerrainIO.md#地表法线与材质)。

#### 同城水循环 E7～E12

扩展均为可选。未配置的地图不分配逐格冰厚、分区库存或用水记录，不附加扩展指纹。单位统一采用场地厘米、气象毫米与收支立方米。气象倍速影响降水、蒸散及土壤过程，泉口、井泵和设施流量仍按仿真秒计算。城池按日历秒结算。

- **E7 地下水**　[供水分区](../Plugins/WarSimFramework/Source/WSFEnvironment/Public/Hydrology/WSFWaterSupply.h)使用互不重叠的格号闭矩形。先按气象账本的固定次序汇总深排，再按分区剩余容量回补。超量和未分区部分流出系统。水位等于空库高程加储量除以给水度及面积，统一换算为厘米。泉口按两侧水头、可用库存和额定流量供水，水面抬高和地下水位下降同时限制本步出泉量。
- **E8 过水设施**　[设施](../Plugins/WarSimFramework/Source/WSFEnvironment/Public/Hydrology/WSFWaterWorks.h)按相邻格之间的边配置，只有使用时才为当前步展开稀疏格边。墙、坝和关闭的闸允许漫顶。沟渠双向过流，可能倒灌。闸门开度和破坝状态跟随水情。技能按影响区命中坝边，战时改动遵循已有战局副本生命周期。设施负责过水条件，建筑网格、外观及通行障碍由相应系统提供。
- **E9 冰雪**　[季节](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFWaterSeason.cpp)按四季时长与气温偏移驱动。积雪以全图统一的水当量记录，融雪复用入渗、截留与明水通道。降水相态由雨雪两项独立给出。冰厚按格计算，封冻后沿用原有阻流、通行和破冰处理。启用时 1024² 格每份双精度冰厚约 8 MiB，分帧时另有工作副本。未开启时保留既有寒冷度规则。
- **E10 用水**　[井与地块](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFWaterSupply.cpp)按配置次序取水，每口井先保障本站生活需求，再按地块各格缺水比例灌溉。土壤蒸发和根系蒸腾共用一份潜在蒸散上限。供水满足率、根系用水满足率按累计需求和实际量查询。战略时段只取本段新增的实际蒸腾量和需求量。[产粮结算](../Plugins/WarSimFramework/Source/WSFCampaign/Public/WSFCampaignWater.h)按旋转后占地与灌溉地块的交集加权，未覆盖的面积按原产量计入。植被按根区分格取样，材质干湿状态不参与仿真。
- **E11 上下游**　[城际河段](../Plugins/WarSimFramework/Source/WSFCampaign/Private/WSFCampaignWater.cpp)按上游城池所有出口的实际出流之和分支。流量按权重分配，最短水程为一个战略时段。到期后按下游入口高程、冰坝、剩余容量和限流量交付，余量在入口等待。河段与所有城市同时提交，不能在下游相同位置再配置独立常流源。
- **E12 回放与兼容**　[五版存档](../Plugins/WarSimFramework/Source/WSFCampaign/Private/WSFCampaignSave.cpp)保存分区、耗水、雪冰、设施、河段及在途批次。普通水情沿用四版，未启用水文的存档保留原有格式。载入时核对地形与配置、雪和地下水收支、河段库存及已交付量。发现无效快照时保留原状态。参见[跨季混合回放](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Tests/WSFWaterReplayTest.cpp)。

**原图接线**　[流域演示](Terrain.md#流域演示)由[沙盒](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Water/WSFWaterTour.cpp)借用地图时钟，每步 0.2 秒。预演与真实城池共用河段分流、在途队列、到岸限流及产粮函数，空场景不创建战略城市。战时及空图的[水工外观](../Plugins/WarSimFramework/Source/WSFScenario/Private/Terrain/WSFWaterFixture.cpp)按 ID 读取已发布的状态。原始出生水情、季节开关、井泉库存及闸坝状态随回退点恢复，表现插值不会反写过水量。

**材质契约**　地形参数 `WSFSnowMm` 取当前雪水当量。动态水面以 UV5 的第二分量识别动态标记，UV6 为冰厚厘米与封冻位，`WSFIceStrength` 显式启用。GPU 以可释放的 R8 贴图保存 7 位厚度及 1 位冻结标志，显示步长 0.1 厘米，显示上限 12.7 厘米。通行与水量仍使用 CPU 原值。普通植被以 `WSFPlantMoistureStrength` 选择响应强度，每实例自定义数据第 0 通道为 1 加饱和度，零保留作者原色。独立作物模型使用相同约定的图元自定义数据。

**工作区**　跨步只同步两端活动水域内的冰厚，静水增厚也同步。只有跨越封冻阈值才改变导航，破冰单独刷新代价，无需额外的全图光源副本。无根系需水的区块保留原相邻同值段蒸散，设施只对接触设施边的源格执行过流约束。收支按既有行序累计。

#### 水文更新 W0～W4

- **仿真与统计**　[气象积分](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFWaterForcing.cpp)在无水、无冰、无元素的候选块内按连续主地表分段，仅复用输入存量完全相同的通量。水深、泥泞、截留和余量仍逐格保存，双精度收支按原格号累加。显示和统计通过 [VisitWaterCellRanges](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFWaterStorage.cpp) 读取当前可能有水或冰的半开区间。旧可写视图仍可修改时保守放宽范围。退水检查另保留所有上轮有网格的块。
- **水面与地面**　[水面组件](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFWaterSurfaceComponent.cpp)固定块表后并行计算岸线和几何，游戏线程按块序更新组件。[液态水代理](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFWaterBlockComponent.cpp)通过不可变快照复用拓扑和 UV，渲染线程对比上次实际接收的各顶点流。冰面和烟幕继续走引擎多材质路径。[地表湿色](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainChunks.cpp)只登记发生色阶变化的矩形。在格心采样的静态预览上按需分配未量化底色缓存及有效标记，1024² 格约 13 MiB，半格图与战斗动态颜色保留原路径。
- **时序与复位**　[地图水文](../Plugins/WarSimFramework/Source/WSFScenario/Private/Terrain/WSFMapWater.cpp)在空场景大图采用单个待显示请求，下一帧直接读取最新一份权威状态。战局接管、切换地图或复位时丢弃过期请求。默认手动接口、战斗与城市快照仍同步显示。复位使用本场接管时已核验的只读回退点和预计算活动块，仍检查网格几何，重新派生危险代价。回退点不会写入存档，外部水情走完整校验。

#### 水文显示 W5～W8

- **W5 时间与历史**　[地图水文](../Plugins/WarSimFramework/Source/WSFScenario/Private/Terrain/WSFMapWater.cpp)只给空场景的连续单步指定 0.2 游戏秒。呈现时用同一世界时钟记录两个端点。下一步提前到达时先还原当前显示值。复位、切换数据源、合并多步和直接提交使用零秒。历史只驻留在表现层，不进入地形序列化、仿真或水量统计。
- **W6 动态水材质**　[液态水代理](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFWaterBlockComponent.cpp)保留目标位置、法线、线性顶点色和 UV0。材质以标量 `WSFWaterInterpolation > 0.5` 启用五组额外的全精度 UV。UV1 为旧高减目标高和起始游戏秒，UV2 为旧法线 XY，UV3、UV4 为旧流向 RG 和深度、岸边 BA，UV5 为时长与格式标记 −4096。材质用游戏时间驱动世界位置偏移和顶点插值。静态或旧材质无需历史数据。额外快照约 20 字节每点，额外 UV 在渲染缓冲的 CPU 和 GPU 副本各占 40 字节每点。
- **W7 岸线**　[水面组件](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFWaterSurfaceComponent.cpp)按两步湿面并集构造过渡拓扑，重排后从旧块及相邻块恢复共边格心，包围盒同时覆盖两端。下一步自然回收已退水面片。休眠或演示暂停时由宿主在到期后收尾一次。遇到冰烟混合块，同次水面更新整体直达目标，以免共边裂开。
- **W8 地表湿色**　[地表 GPU 资源](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainGPU.cpp)首次混合时采样整张目标色，此后只同步上轮变化的包围矩形。[历史色着色器](../Plugins/WarSimFramework/Shaders/Private/WSFTerrainColorHistory.usf)在新目标写入前覆盖或混合该区域。D3D12 专项曾复现连续 `CopyTexture` 和 `UpdateTexture2D` 把起始色读成新目标，保留 [GPU 阶段读回](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFTerrainGPUShaderTest.cpp)检查。格心采样 1024² 纹理增加约 4 MiB 显存，复位可释放。主视图按游戏时钟混色，独立光追命中颜色使用目标值。

#### 水文更新 W9～W16

- **W9 计时**　[地图水文](../Plugins/WarSimFramework/Source/WSFScenario/Private/Terrain/WSFMapWater.cpp)用 `WaterStep` 记录到期的主线程耗时、步数和收支。配对同帧 `WaterPipeline` 的各阶段耗时及下一帧 `WaterDisplay` 的土色和水面耗时。`WaterSurface` 记录拓扑重建数与逻辑提交字节。各阶段毫秒相加得到分段耗时，不代表各核 CPU 时间之和或玩家等待的单帧时长。
- **W10 共享求解**　同步和分帧共用[气象与明水两阶段](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFWaterStep.cpp)，先结算气象，再执行入流、扩散、冻融、出流与闭合差。地表、边界和水量仍使用全图原始分辨率。只在明水提交之后派生涉水与泥泞代价。
- **W11 确定性并行**　[天气积分](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFWaterForcing.cpp)按连续活动块分发。每批最多 128 个任务，每个任务最多 4096 格，分派时允许动态领取任务，汇合后按格号顺序累加五笔双精度收支。每批最多保留 524,288 条通量记录，同质地面每段只需一条。即使整段通量相同也不对段长做乘法归约。[明水求解](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFHydrologySolver.cpp)按目标行划带，各带多读一行相邻源，按原遍历顺序写本带差分。每子步统一汇合再写回。危险代价按 64 格对齐泥泞位图，按任务顺序发布计数和修订号。小任务直接串行。
- **W12 跨帧调度**　[空场景调度](../Plugins/WarSimFramework/Source/WSFScenario/Private/Terrain/WSFMapWaterPipeline.cpp)只预计算下一个 0.2 游戏秒。根据已流逝时间在 0、40、80、120 毫秒附近依次提交同步副本、天气、明水及代价任务。每次最多一个在途阶段，低帧率合并到期阶段。[暂存区](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFMapWaterWork.cpp)独占写入，地床只读，权威查询始终读取上一步。到期核对地床与气候，迟到补完再交换，换指令或复位丢弃预测。战斗、战略时钟、手动多步、活动元素和旧接口外借可写环境仍同步。仅读取时使用 `ReadMapEnvironment()`，不得跨提交保存图层视图。
- **W13 水面输入**　[水面组件](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFWaterSurfaceComponent.cpp)保留 CPU 稀疏湿面与岸线拓扑，稳定块复用索引和格心坐标。[共享 GPU 资源](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFWaterGPU.cpp)首次上传地床和深度两张 R32F 图，后续分别合并改动矩形，计算范围向外扩一格并去重。1024² 格两张图共 8 MiB，加双端点缓冲 32 MiB，另计块几何和临时上传。
- **W14 着色与历史**　[计算着色器](../Plugins/WarSimFramework/Shaders/Private/WSFWaterUpdate.usf)从权威水深和地床求显示水位、坡差流向、法线及岸线权重。每格独占一对端点，提前改目标时接续当前值。[顶点工厂](../Plugins/WarSimFramework/Shaders/Private/WSFWaterVertexFactory.ush)按格心或细分位置采样，复用 W6 的材质通道，时间插值只做一次。无 GPU 到玩法的回读。
- **W15 兼容与清理**　动态单层水材质显式启用历史通道后自动使用新路径。无可用 RHI、超出资源限制、旧材质或冰烟混合时保留 CPU 路径，后端切换时释放失效块。两条路径共用水源、湿面判定与岸线网格规则，GPU 路径不生成整套 CPU 水面顶点历史。后端开关及观测方法见[地图水文](Terrain.md#地图水文与空场景演示)。
- **W16 验收**　[串并逐位对照](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Tests/WSFWaterForcingTest.cpp)、[调度与撤销](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFMapWaterPipelineTest.cpp)及[水面拓扑](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFWaterSurfaceTest.cpp)配合 D3D12 端点采样、主工程关卡实测及全量指纹回归。性能比较应拆开主线程、后台步骤、上传量与实际帧时间。

#### 水文资源与湿色 W17～W24

- **W17 计量**　沿用 W9 的逐步配对。分开记录求解工作区、独占地床、气象账本、湿色缓存与准备缓冲、GPU 共享池和分块几何。工作区按发布交换后持有的数组容量统计，包含其中的差分数组。账本可在两侧移动，单列观察，不能把各项峰值直接相加。显存另用 RHI 资源清单确认。
- **W18 生命周期**　[空场景时钟](../Plugins/WarSimFramework/Source/WSFScenario/Private/Terrain/WSFMapWater.cpp)切换指令时取消预测，短暂停顿复用分配。停止安排预测满五个游戏秒并且没有在途步骤时回收工作区。战斗接管时收回借用。水面最后一片退水几何消失后释放 GPU 资源。再唤醒从完整发布态重建。
- **W19 地床**　[调度器](../Plugins/WarSimFramework/Source/WSFScenario/Private/Terrain/WSFMapWaterPipeline.cpp)只与会话共享编译冻结的地床，强引用保证版本身份有效。可写场地仅复制格心数组与空间参数，到期按字节检查全部格心。任意不符均丢弃预测并按当前地床同步重算。
- **W20 暂存**　[分帧工作区](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFMapWaterWork.cpp)复用气象临时账本、共享只读静水快照。休眠及零子步保留上次可查询差分，真实退干则发布已清零的差分。取消后从权威状态完整重建。
- **W21 分层变化**　[气象结算](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Hydrology/WSFWaterForcing.cpp)按活动块分别记录土壤、截留、余量和泥泞变化，镜像合并相邻区间。只有影响湿色的变化推进显示修订号，保留最后一次对应的掩码。明水和冻融另查前后两份活动位。
- **W22 湿色**　[地形组件](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainChunks.cpp)在同源连续步上按变化块量化，后台只读冻结的原始浮点底色。大范围变化按原密度规则生成一份整片或多份离散上传数组。游戏线程接收前核对来源、尺寸、修订及矩形，失配、复位或多步追赶重新检查。保持既有材质、岸线、光追颜色和地形网格。
- **W23 端点池**　[水面 GPU 资源](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFWaterGPU.cpp)保留全图两张 R32F 输入，将 W13～W14 的整图端点改成 16×16 格页，分配范围覆盖有效三角形所需采样及退水历史。每页单端点 4 KiB、双端点 8 KiB。无历史需求时只存目标值。扩缩容复制仍可见的旧端点，新增页重新生成。显存随水面覆盖率变化，全图洪水可能接近稠密布局。
- **W24 验收**　逐步对照旧构建的收支、泥泞与面数，分别记录主线程提交、后台计算、湿色准备与显示、帧时间及显存。补充[暂存与串并对照](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Tests/WSFWaterForcingTest.cpp)、[湿色回收与失效](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFTerrainSoilCacheTest.cpp)和[跨页读回](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFWaterGPUShaderTest.cpp)。

#### 剧本初始水区与坝口（2026-12-21，0.3.0 增量）

- [场景资产](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFScenarioAssets.h)新增可选 `WaterRegions`。空数组沿用原行为。以场地格号指定闭区间矩形。每格只能属于一个区域。蓄水区给定有限正水深（厘米），坝口初始深度为零并绑定同名的初始关闭门。门控制的水文区域独立于模型投影，由作者对齐。旧剧本无需重存。
- 在 WSFScenario 的[装配阶段](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFScenarioPlan.cpp)一次写入水柱和阻水格，先刷新环境代价，再核对单位净空和初始军令。预检和实际启动共用路径。战前布阵不演算水流，正式交战沿用环境 5 Hz 固定步。开口由[场景门](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFScenarioBarriers.cpp)协调，释放阻水格后切换物理门并更新军令，拒绝时回退。单次开坝不注水、不复建。普通门仍可反复开关。
- A 阶段的新增数据位于 0.3.0 场景层，不改变既有求解器、存档和模块依赖。后续仿真接口增量单列如下。水区内的数值取自 WSFEnvironment，地表与水面由 WSFBattleView 动态网格生成。布局可通过 `groundBackdrop` 保留无碰撞的背景台座，需低于可能露出的最低河床。未开启时仍在动态模式隐藏静态场地。

#### 动态通行与局部地表操作（2026-12-22，0.3.0 增量评审）

- **归属与兼容性**。形变、破冰和伤亡属于 [WSFBattle](../Plugins/WarSimFramework/Source/WSFBattle/Public/Simulation/WSFBattleSimulation.h)。在 0.2.0 接口上追加两个非反射 C++ 入口。原有单圆形变、战斗弹体、地形配置、剧本字段和存档格式不变。仿真临时对象布局有变化，宿主与插件需一起重编。无新模块依赖。输入、提示、命中后暂停均在 WSFSandbox，正式表现层继续按地形版本同步。
- **形变提交**。[`DeformTerrainCircles`](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleEnvironment.cpp) 接收有序格心或世界坐标、统一半径和高差。先检查有限值，再按输入顺序叠加原笔刷，一次重建坡度屏障并使流场和渲染失效。保持原水深，下一环境步按新水面高程守恒扩散。沙盒直堤沿主轴布点，每格一次，不借用水坝标志。
- **冰面交互**。[`ShatterIceCircle`](../Plugins/WarSimFramework/Source/WSFBattle/Private/Combat/WSFProjectileSimulation.cpp) 在交战逻辑步之间受理无攻击者重击。与弹体共用水文求解器、风险格、空间哈希及伤害基数。实体按中心所属格只结算一次。主动重击走环境伤亡，弹丸沿用原攻击归属、怒气和友伤规则。冰面破碎即刷新液态水代价，是否再冻结由后续环境步决定。
- **批量行军**。[行军系统](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFMarchRoutes.cpp)按军令隔离缓冲，朝向串行提交，战中并发重建。仅危险代价变化且编制、几何、调色板不变时，32 人以上军令立即更新集结流场、检查剩余路径并停用被截断的路线。逐人加权寻路按名册分六批，最长再等 5 个逻辑步。新军令、布阵、几何和编制改变仍完整校验。实际移动始终用当前圆盘净空裁剪。[流场](../Plugins/WarSimFramework/Source/WSFSpatial/Private/Navigation/WSFFlowFieldBuild.cpp)保留各格通行检查，同高相邻格省略坡差计算，没有对应障碍通道时省略形状查询。
- **脱困**。[运动学](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleKinematicsSystem.cpp)按单位索引把受困成员分到最多 16 批，批内复用缓冲。读同一帧高程和水深，每人只写自己的步进结果，推挤顺序不变。水文演进开启时，河床不低于浸水足迹最低点的格子允许相对足迹最大水深有小幅波动，上限取半径的 20% 与深水阈值的 10% 中较小值。此容差只在已受困时使用。大圆盘另探测格缝直达和两段转弯，仍受水工设施、坡度、障碍、速度与出口净空约束。完全封死时等待地形恢复，不搬移单位。

#### 兵种、队伍策略与单兵行为（2026-12-20）

- **攻击方式**。[兵种行](../Plugins/WarSimFramework/Source/WSFUnit/Public/Data/WSFTroopTypes.h)默认沿用原字段。启用 `bUseAttackModes` 后，空数组表示没有普通攻击，首项为军团主方式。个人使用[武器选择逻辑](../Plugins/WarSimFramework/Source/WSFBattle/Private/Combat/WSFWeaponSelection.cpp)从上一步的目标和同一份武器状态选择，统一切换。普通攻击冷却跨方式保留。准备要求连续满足条件且目标相同。临时授权、射程下限、受压、驻定与最终出手仍须分别通过检查。
- **局部协作**。军团在阶段名额内分援至最多四处接触点，编组从上一轮有效威胁中选择最多四个掩护目标。具备副远射方式的军团也收集掩护请求，按个人当前武器和授权分派。预约只影响选敌。位移和攻击仍由各自的执行系统负责。
- **流场调度**。[仿真运动学](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleNavigation.cpp)按通行组和方向收集失效项。至少 4096 格且有多项失效时，一次并行派发。各项独占堆、流场与种子，地形和代价只读，单侧求解顺序不变。全部完成后统一发布版本。

- **静态边界**。兵种固定绑定行为模式和初始能力。模式提供可用策略、选择条件和兜底行为。兼容未配置策略的旧模式。策略不能授予额外能力，进入阶段也不能越过战斗层的距离、开角、冷却、硬直和军令约束。
- **第一层**。同兵种军团是策略决策单元。同一领袖带领多个军团时，各军团保留自己的策略和阶段，编组提供共享威胁。Battle 在单位求值前汇总可见敌情、接触、受威胁方向、就绪和编制等事实，按确定顺序选择一个策略。明确区分目视、近敌、近战接触与冲击。策略状态只属于当前战局的军团实例。
- **第二层**。阶段属于策略内部，简单策略只要一个阶段。按阶段选择行为规则，单兵结合个人感知、领袖、队伍事实和任务分配产生移动、朝向与攻击意图。阶段转换统一推进，筛选成员只使用已采集的事实。同一逻辑步的结果不能反过来影响前面的决策。
- **战斗纪律**。行为模式可启用相对个人槽位的活动范围，策略可覆盖基础范围。军团保存战斗阵心、受压状态和本次军令已后撤距离，成员保存归队状态。仿真在能力检查后、主动位移前执行空间限制，冲击和推挤独立结算。无领袖军团也可配置，旧资产全零时维持原行为。沙盒只读取执行快照。
- **刷新与授权**。军团事实采样和阶段推进分别计时。个人不得解除军团持有的能力层。驻守排除需要移动的策略。支援任务按阶段声明必要能力。可射与退避人数来自逐人判断，军团切换阶段后仍保留个人分工。
- **执行约定**。[军团事实与派员](../Plugins/WarSimFramework/Source/WSFBattle/Private/Organization/WSFSquadDecision.cpp)共用个人索敌结果，每三逻辑帧采样，人数、领袖、授权与军令变化可提前更新。[策略配置](../Plugins/WarSimFramework/Source/WSFBattle/Public/Behavior/WSFTactic.h)按优先级、最短持续时间与进出阈值选择。策略的首阶段是入口，每次采样至多推进一条边。支援优先续用原任务，未派出成员仍可守位。场景提供 `GetSquadTactic` 和 `GetTacticalStatus` 分别读取整队和单兵快照。
- **分工**。WSFUnit 保留兵种和能力边界。WSFBattle 定义策略配置、校验、决策和运行时只读状态。WSFScenario 暴露快照与通用装配，WSFSandbox 提供开发调试，WSFEditor 负责资产编辑与预检。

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

#### 单军团行动与阵型

正式场景通过场地、剧本和可摆放对象装配。输入由宿主提供，主干没有预制地图和默认兵种表。

- **制作与启动**在关卡内建立 WSF 地形，可选用[模板详情工具](../Plugins/WarSimFramework/Source/WSFEditor/Private/Scenario/WSFFieldDetails.cpp)制作可复用的初始地形。[场景装配](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFScenarioPlan.cpp)在入口所在关卡按编号收集摆放对象，校验表行、表现资源、部署和目标。高度场与地表索引表由关卡持有，网格只负责显示。
- **转向和切阵**保留领袖、名册索引和自定义槽位顺序。自动阵型在单军团内使用匈牙利算法分配存活随员，最小化成员当前位置到旋转后目标的平面距离之和。候选边不执行寻路，分配后只对换位者更新实际路线。转角累计达到 15° 或停转时余角达到 7.5° 才重新匹配。间距和转向速度由阵型资产指定，环阵逐层加人，纵队随人数加宽，楔阵逐排填实。
- **落点策略**由调用方选定。场景的 `RequestMarch` 精确校验目标，`RequestNearbyMarch` 允许单军团在两格内就近集结。优先点击处的原阵，必要时检查 85%、70% 和 55% 间距，按实体半径排除重叠。调整只改变本条军令的临时槽位。多军团共用锚点时保留原校验。沙盒每帧只消费最后一次有效场地操作，蓝图指令仍逐条同步执行。
- **路径复用**限定在相同通行条件下。批量 A* 共享一次地表扫描和有向格边净空检查，端点、代价和路线按成员独立求解。同格改令可复用集结流场。战斗流场按阵营分别比较目标格序列，几何、环境代价和调色板修订或显式失效均触发重建。
- **演练时限**由场景预设 `bUnlimitedCombat` 带入本局。默认关闭，开启后剩余交战秒数为 -1。全灭、溃败、追击和结算保留原规则。
- **命令与时钟**由[战局子系统](../Plugins/WarSimFramework/Source/WSFBattle/Private/WSFBattleWorldSubsystem.cpp)统一调度。[军团行军](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFSquadMarch.cpp)在战局内部持有目标、流场、各槽位的 A* 路径和成员快照。布阵与交战中的整队行军共用 30 Hz 逻辑步，暂停和单步显示当前快照，继续后恢复插值。独立仿真可手动步进。世界托管贯穿所有阶段，不论有无行军令都必须通过子系统时钟或 `StepPausedBattle` 推进。开战清理布阵意图，交战阶段仍可由同一入口重新下令。
- **运动与失效**复用[战斗运动学](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleKinematicsSystem.cpp)的地表、上下坡倍率、速度响应、连续障碍裁剪、空间哈希、双向质量推挤与二次裁剪。未下令的军团也参与碰撞。实际入槽才算到达。无效目标保留旧令，临时无路保留新意图，开门后恢复。占门拒绝关闭。换阵、地表、环境代价及障碍变化会触发重新规划。独立预览和正式下令使用同一套通行数据。只读查询不能重建缓存，发现待刷新数据时拒绝预览并保留原目标。
- **同局增援与减员**由 [Battle](../Plugins/WarSimFramework/Source/WSFBattle/Private/Simulation/WSFBattleRoster.cpp) 的 `ChangeSquadStrength` 在两个逻辑步之间处理。[Scenario](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFScenarioTactics.cpp) 的 `SetPrimarySquadSize` 按实际在场人数计算差额。增援预检整组目标槽位和本队附近的落点，通过后按原兵种入场并继承全队能力。减员按无攻击者的阵亡结算，跳过原领袖，保留至少一人。成员编号始终追加，槽号按存活者重排。`InitialCount` 统计累计入场人数，`AliveCount` 统计在场人数。军令保持原目标，调整阵型后重算路径。
- **部署与让行**由 Battle 按最终阵型和朝向生成槽位。Scenario 从摆放对象读取人数，`FWSFScenarioOptions.PrimarySquadSize` 可以只覆盖主军团的人数。重开时先用独立仿真核对新编制、领袖与目标，无效时保留原战局。Scenario 启用严格部署，直接检查原始槽位与身体半径，旧宿主保留原边界修正。减员后，按编制顺序重新分配连续槽号。两支友军迎面推挤且连续八个逻辑步几乎未移动时，按军团和槽位编号选择让行方，用原通行规则检查侧向净空。持续三十步无进展会报告受阻，原目标保留。
- **窄口通行**由 Battle 根据成员路线的转角、圆盘净空和领袖周围的槽位判断。允许压缩的编组在瓶颈处沿独立路线分流，同列后排给前排让行。先行成员在启用等待时兼顾与领袖的距离。离开瓶颈后按实际位置重新匹配常规阵型，自定义槽号不变。反向改令、地形及障碍变化会重新判断通行状态。自主接战或没有独立路线时，保留可用的正式槽位和有效近战站位，受阻成员优先续用附近的临时槽位。补位范围受脱队距离约束，局部净空不足时原地等待。
- **会话与事件**由[场景入口](../Plugins/WarSimFramework/Source/WSFScenario/Private/Battle/WSFBattleScenario.cpp)持有本局预设快照，军团保留摆放编号并附加会话世代。子系统完成部署才广播首个阶段，技能派发和固定步中的停止请求在安全退出后兑现。宿主结束或接管时解绑旧输入，恢复原地面并移除旧表现。正式控制器通过可解绑委托向场景提交行军，蓝图和沙盒使用同一入口。回调内的行军与门状态变化按提交顺序派发，暂停时也能收到。启用编组并将 `TacticalContactDistance` 设为正数时，场景直接行进，在每个逻辑步后按主军团成员与可见敌人的实际距离和局部通行性判定接敌。单步跨入交战时保持暂停。
- **表现与反馈**由[场景入口](../Plugins/WarSimFramework/Source/WSFScenario/Public/Battle/WSFBattleScenario.h)绑定 BattleView 批量表现和武将资源。
