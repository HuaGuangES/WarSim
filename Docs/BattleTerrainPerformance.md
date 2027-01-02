# 大图战斗性能回归

使用当前宿主的同一关卡、兵种表和战局预设。对照前确认没有其他 CSV 录制。进入普通单人 PIE，暂停战局并保持编辑器前台，关闭 F1～F5，固定游戏视口尺寸、渲染设置与镜头。每次测量都重开布阵，不要在需要保留进度的实战中运行。

## 优化范围

| 阶段 | 工作内容 | 一致性检查 |
|---|---|---|
| P0 流场 | [战斗导航](../Plugins/WarSimFramework/Source/WSFBattle/Private/Kinematics/WSFBattleNavigation.cpp)按活兵和军团锚点确定采样范围。[代价传播](../Plugins/WarSimFramework/Source/WSFSpatial/Private/Navigation/WSFFlowFieldBuild.cpp)沿原图求解，可从区域外绕行。越界采样和查看全图时按需补全 | [局部解与整图逐格比对](../Plugins/WarSimFramework/Source/WSFSpatial/Private/Tests/WSFLocalFlowFieldTest.cpp)，[战斗对照](../Plugins/WarSimFramework/Source/WSFBattle/Private/Tests/WSFBattleLocalNavigationTest.cpp)包含形变、危险代价快照和调试读取 |
| P1 地表 | [按块检测变化](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFBattleTerrainChanges.cpp)，复用未变化的干地。水火动画和视距换档仍可独立更新 | [分块回归](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFBattleViewRegressionTest.cpp)核对边界变化及静态刷新 |
| P2 环境 | [环境协调](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/WSFEnvironmentSimulator.cpp)保留 5 Hz。按行处理活跃范围和传播边缘，降雨等全局影响保留整图计算 | [全图对照与可写视图用例](../Plugins/WarSimFramework/Source/WSFEnvironment/Private/Tests/WSFEnvironmentActivityTest.cpp)核对水文、元素和后续状态 |
| P3 验证 | 在同一个主工程关卡分别运行固定步和常速战斗，保存 JSON 与引擎逐帧 CSV | 检查双方兵力、镜头、帧数和逐人姿态，再与长测指纹交叉核对 |
| P4 清理与兼容 | 取消显示组件接管后的岸线重复通知，最后一格退水时同步旧地形残差。按同一批次保存通行表、抓地力和危险代价 | F3 读取、并发越界、热改地表、远端拓扑重建和退水同帧 |
| P5 导航内存 | 无实体占用的调试组按需生成。局部解使用 16 × 16 格紧凑块，堆按原地图行列裁决同代价，越界补全时同方向的两种缓存互斥 | 验证空目标、移动窗口、远端绕行、与完整解逐位一致及分配容量 |
| P6 环境 | 内部点火与破冰登记局部写入，按上次差分范围清缓冲。夜间移动火把只恢复原覆盖区域，静态光源变化时重建基底 | 对照全图光照、再冻结、连续漫灌、技能包围盒和公开可写引用 |
| P7 地形与水面 | 区分形状显示版本和坡度屏障版本。[水网提交](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFBattleWaterUpdates.cpp)合并变化面片、共边及邻接法线 | 真实形变、跨块波纹、局部法线与完整重建对照、旧高度图退水 |
| P8 综合回归 | 同一主工程、参数和实际关卡做两轮配对，分别报告进程提交量、工作集和固定步 | 核对完整回归清单、长测指纹、关卡哈希与第 65 步逐人姿态 |
| P9 兵群渲染 | [实例提交](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Rendering/WSFBattleCrowdRendererActor.cpp)复用 UE 的实例更新通道，[顶点动画](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Rendering/WSFBattleMixedVisuals.cpp)与变换使用同一可见序列，保留动态间接光、光追、投影和材质 | 等数更新不能主动请求整组件重建。增援、减员会改变实例分配，另查常速窗口的 Lumen 高分位 |
| P10 暂停与局部变化 | 每批分别比较局部矩阵和四通道动画数据，从首尾排除未变槽位。暂停时继续计算可见性和贴地，只提交有变化的区间 | 静止帧、单步、布阵、旗面、遮蔽恢复与重新绑定 |
| P11 重开回收 | [动态地形](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFDynamicBattleTerrainActor.cpp)在游戏世界明确销毁且组件注销后释放独占的网格、同步碰撞和缓存。暂退不清理，异步物理仍由引擎回收 | 重开预检失败保留形变，成功重开在垃圾回收前释放旧网格，新局可拾取 |
| P12 生命周期 | [兵群用例](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFBattleViewRegressionTest.cpp)和[战局用例](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFScenarioValidationTest.cpp)覆盖提交与销毁路径 | 在有渲染场景的 D3D12 环境运行 CrowdIncremental、CrowdPausedRefresh、DynamicTerrainRetirement |
| P13 实图回归 | 完整回归与同图配对。常速、暂停和连续重开分别采样 | 保留可见兵模、动画、相机、地形拓扑和串并行长测指纹检查 |
| P14 减员时的场景更新 | [按兵种分批](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Rendering/WSFBattleMixedVisuals.cpp)限制实例数变化引起的 GPU 场景重新分配和 Lumen 更新。保留间接光照、投影、光追和原有材质 | CrowdBatches 覆盖跨批增减、隐藏恢复和整行绑定。实图按模型和单位序号合并核对姿态，单独检查四通道动画与拾取拓扑 |
| P15 军团固定槽 | [同队保留容量](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Rendering/WSFBattleSquadSlots.cpp)，部分减员时清空槽位，补员优先复用。全灭满 1 个战斗秒后回收整队 | [CrowdFixedSlots](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFBattleViewRegressionTest.cpp)覆盖中间槽阵亡、补员、迷雾、跨仿真换队、重绑、暂停、全灭和重开。实图对照保留空槽与删除空槽 |

## 采集

使用[采集脚本](../Tools/Tests/MeasureBattlePIE.py)。本机样例部署为左侧军团 1～3、右侧 4～6，双方兵种和位置对称。每侧刀盾、长枪、弓手依次为 50、50、32 人。蓝方阵心 XY 以厘米计为 (-1660, 720)、(-1660, -720)、(-2700, 0)，红方翻转 X，面向对方。1600 人档只在 PIE 世界临时改为每侧 300、300、200 人，阵心调整为 (±1900, 1850)、(±1900, -1850)、(±3850, 0)。采完恢复原军团位置、选择和倍率，回到战前暂停。

在支持异步执行的编辑器 Python 工具中，刚进入 PIE 时准备一次镜头。预热时临时加快相机插值，使不同帧率下的镜头落在相同位置，采样前恢复原值。采样期间不操作窗口。每轮调用可拆开执行，记录名不得覆盖历史样本。

```python
import runpy
import unreal as u
probe = runpy.run_path(u.Paths.convert_relative_path_to_full(
    u.Paths.project_dir() + "Tools/Tests/MeasureBattlePIE.py"))
await probe["prepare_view"]()
measure = probe["run"]
for roster in ("1600", "original"):
    for mode in ("steps", "csv"):
        print(await measure(mode, roster, "RunA"))
```

保持关卡和硬件条件不变，另一版改用 `RunB`。要采集 GPU 分项时，在两侧测试进程开始录制前都执行控制台命令 `r.GPUCsvStatsEnabled 1`，结束后恢复原值或退出测试进程。用[配对脚本](../Tools/Tests/CompareBattlePIE.py)核验数据。

```powershell
python -B -X utf8 Tools/Tests/CompareBattlePIE.py RunA RunB
```

## 判读

**减员专项**　重开战局前设定下表参数，下次绑定时生效。P14 与 P15 交换顺序各测一次，记录每轮组件数、容量、可见人数和进程内存。测试结束后恢复原值。

| `wsf.Crowd.BatchSize` | `wsf.Crowd.FixedSlots` | 绑定行为 |
|---|---|---|
| 128 | 1 | 默认 P15。每队一个组件，人数可超过 128，补员可扩容 |
| 128 | 0 | P14。按兵种压紧可见序列，每批最多 128 人，其他正值按至少 32 人处理 |
| 0 | 任意 | 每兵种整行单组件 |

固定槽保留空位。采集脚本按第四通道的非负编号汇总可见成员，单独保留实例容量。空槽和迷雾槽均为零缩放且编号为 -1，不能据此区分死亡和不可见。另在暂停状态从第 65 步推进到第 180 步，核对姿态、四通道和幸存者槽号。仅在独立的暂停 PIE 世界里删除空槽并等待渲染收敛，对照正常画面、Lumen 场景和法线。固定步对照不能用于估算常速帧率。

- 配对脚本在两份 CSV 均有完整计数时输出 Lumen 场景更新、投影深度及场景剔除的增删改计数。剔除计数覆盖全视图。枪旗、投射物和特效也会变动，不能把移除数直接当作伤亡人数。引擎 GPU 分项可能包含等待时间，不能直接相加。
- 连续重开采用同样的预热和回收时点。用重开前与最后一次重开后的时点差比较增长，另列回收后的数值，避免将分配器复用的内存误判为旧对象仍然存活。调试时可用 `obj list class=DynamicMesh` 查看旧网格，UE 对象统计不覆盖全部原生内存。
- 逻辑步在暂停状态逐次提交，计入同步通知，排除让出给编辑器的时间。比较前 65 步及最后一步的每个兵模位置、朝向。完整仿真指纹另由[全量回归校验](../Tools/Tests/CheckRegression.py)对照。
- 常速窗口开战后预热 1.2 秒，再录制约 12 秒，平均帧率使用实测帧数除以墙钟时长。帧耗时 P95、P99 取升序样本中对应百分比向上取整的秩。每列独立统计，保留全部尖峰。卡顿会影响推进速度，因此相同墙钟时长的交战进度和剩余兵数可能不同。
- 记录保存在本机 `Saved/TerrainBattlePerf` 和 `Saved/Profiling/CSV`。校验包含开场名单、姿态、倍率、帧覆盖、视口、相机和录制结束事件。可按机器基线传入 `--max-regression-pct` 检查帧率和各列高分位耗时。
- Windows 下取引擎 CSV 的 `VirtualUsedMB`、`PhysicalUsedMB` 作为进程提交量和工作集，单位为 MiB。分别报告录制窗口内的中位数和峰值。两者都包含整个编辑器，不能相加。固定步可另在开战前和第 65 步同步读取同进程的 `PrivateUsage`，差值包含这段时间内所有进程分配和释放。不同兵力档的预热历史不同，只在相同档位、相同顺序之间对照。
- 普通镜头开销与 F3 调试全图分开评估。部队散布超过半图、难以判定可达性的隔离区和大范围动态环境仍可能导致广域求解。请求完整流场会释放同方向的局部场。夜间额外持有静态光照和按需生成的光源快照。水网初建及拓扑变化仍需整网处理，分组会增加绘制批次。
