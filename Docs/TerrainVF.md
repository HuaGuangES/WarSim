# T17 地形共享网格与顶点工厂

本页描述当前地形显示实现。历史空间和预算约定见 [T15](TerrainLOD.md)，上一代的测量数据见 [T16](TerrainGPU.md)。

## 在编辑器中验收

1. 完整重启编译后的编辑器，进入 WSF 地形模式。既有关卡和新建平地都自动使用分块显示。首次加载会编译地形材质变体。
2. 输入 `wsf.Terrain.Debug 1`。每格代表一个分块。绿、蓝、紫、橙、灰对应 L0 至 L4，暗色表示视锥外，黄色表示预测即将进入，粉红色表示延后降档。视锥相交仅代表候选，实际遮挡剔除由引擎处理。输入 `wsf.Terrain.Debug 0` 关闭。
3. 沿斜坡移动镜头、缩放并检查共边。只有视角变化时，格心高度和地表属性的累计上传字节应保持不变。跨块雕刻会更新格心，连续涂绘只改颜色，视角换档和笔刷涂绘都不应重建光追几何。
4. 旧图的高度残差直接由同一个着色器读取。切换「仅预览逻辑地形」可对比地床，关卡仍保留原始数据。老资产上的分块、细分倍率和距离字段只为序列化与编辑历史兼容保留。

## 数据流与边界

- **共享几何**　[规则网格](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainGrid.cpp)按 64 格分块。每个特性级一份刻度顶点流，包含规则点、边界补点和扇心编号，共 34,322 个三浮点元素。每种块尺寸预生成一组 16 位索引，L0 只有一个区间，L1 至 L4 各 16 种边掩码。同尺寸的 [场景代理](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainSceneProxy.cpp)共用索引缓冲，按区间绘制，复用 GPUScene 数据。近景每格两段，随后每 1、2、4、8 格取样，边缘保留真实端点。
- **顶点求值**　[地形顶点工厂](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainVertexFactory.cpp)在材质顶点阶段读取[场地纹理](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainGPU.cpp)。[采样函数](../Plugins/WarSimFramework/Shaders/Private/WSFTerrainSurface.ush)还原首尾半格、格心高度、差分法线、顶点色与归一化 UV。旧残差和岸线限幅按需读取。等分辨率权重与空图使用格心颜色，其他权重图在设备尺寸允许时按半格缓存颜色。材质原有的权重和法线纹理参数仍可用。渲染要求 SM5 及可用的 R32 浮点纹理。NullRHI 仅验证 CPU 和组件状态。
- **过渡**　[选档与预测](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainChunkSelection.cpp)根据投影、误差、预算、岸线、道路和地形特征确定档位。邻块最多差一级，粗侧补点，双方共用细侧过渡系数。同档边用较小系数，扇心由相关细边共同控制。固定水平坐标，高度与法线连续靠拢父级三角面。短尾及扇形处两档剖分可能不同，保证共边一致，不承诺换档前后所有内部点严格重合。瞬移或预算突变允许跨档。
- **按需贴地**　[分块提交与采样](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Terrain/WSFTerrainChunks.cpp)只根据已发布的档位、实际剖分与过渡参数定位命中三角面，直接从可行走高度场采样，无 GPU 回读。墙坝抬升仍只影响外观和阻挡。战斗拾取网格只保留位置和三角形，环境色按逻辑格缓存，水面按需单独生成，静态预览没有全图动态显示网格。
- **离屏与光追**　预测外的离屏块从受保护的最粗档开始协调，保留相邻约束与近处退出缓冲。档位稳定时可复用过渡，真实形变仍立即提交。光追采用独立的两格间距几何，保持稳定拓扑。变色只更新颜色，形变复用 UV 和缓冲并请求更新底层加速结构，逐出后先请求恢复驻留。光追轮廓与近景细分可能不同。可动态启用光追的设备维护最近的几何快照。

## 怎样读数据

[规模窗口](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFTerrainScaleStats.h)对近景依次显示、隐藏地形、恢复显示，每段预热 12 帧再测 120 帧，取两段可见测量的均值减隐藏段。整帧差值包含阴影、反射、遮挡和队列调度变化，属于边际估计。Basepass 取引擎该通道 GPU 忙碌时间，跨队列合计。统计器不可用时报告缺测。两者不能相加。

[渲染统计](../Plugins/WarSimFramework/Source/WSFBattleView/Public/Terrain/WSFTerrainMetrics.h)仅在专项中开启。Apply 包含光追更新，Gather 可能并行，均按渲染工作量解读。资源容量按存活的顶点、索引、派生纹理、光追辅助网格统计，共享缓冲只计一次。不含 BLAS、驱动、页对齐、材质资产或暂存。游戏线程累计提交字节也不代表总显存。

## 2027-01-01 实测

UE 5.9、Win64 Development、D3D12、RTX 4070、i7-13700KF、64 GiB，开启光追。使用独立工程中的 1274 × 614 游戏视口。四次独立进程按 T17、T16、T16、T17 顺序启动。整帧对照均不启用 GPU 通道观察器或 RHI 校验。每轮同一尺寸、轨迹、面数与可见性口径，报告工具检查了 26 个对照窗口。下表每格给出第一轮与第二轮，单位毫秒。CPU 只计地形更新，GPU 计整帧，时间越低越好。

| 1024² 场景 | T16 | T17 |
| --- | ---: | ---: |
| 首次远景建图 CPU，单次 | 38.30 / 39.33 | 26.11 / 26.08 |
| 实际投影高速移动 CPU P95 | 6.285 / 5.579 | 0.106 / 0.084 |
| 常速横移 CPU P95 | 0.575 / 0.642 | 0.058 / 0.065 |
| 9 × 9 形变 CPU P95 | 0.799 / 0.621 | 0.301 / 0.225 |
| 实际投影高速移动 GPU P95 | 4.796 / 4.378 | 3.635 / 3.831 |
| 常速横移 GPU P95 | 3.718 / 4.358 | 3.870 / 4.662 |
| 9 × 9 形变 GPU P95 | 3.912 / 4.593 | 3.885 / 2.271 |
| 近景 GPU P95 | 4.670 / 2.513 | 3.700 / 3.870 |

**稳定改善集中在 CPU 和提交量。** 1024² 常速横移 600 帧没有重建分块代理或提交高度、顶点属性。120 帧局部形变每帧提交 324 B 高度，附加属性从 112,868 B 降到 26,620 B，下降 76.4%。1024² 近景 GPU 资源共 22.13 MiB，其中共享顶点 0.39、索引 5.19、高度与颜色各 4、光追辅助网格 8.54 MiB。256² 至 1024² 的共享规则顶点均为 411,864 B。

**整帧 GPU 未全面改善。** 1024² 高速移动两轮 P95 分别降低 24% 和 12%，常速横移反而多用 0.15 和 0.30 ms。512² 常速横移两轮均下降。256² 初次建图从 3.50 / 3.68 ms 变为 5.06 / 5.01 ms，预生成资源的固定开销在小地图更明显。256² 动态千人战的 90 步短窗口为 4.92 / 4.17 → 4.27 / 4.78 ms，不具备稳定的增减趋势。GPU 计时会受整机负载影响，两次可见与中间隐藏的近景对照给出约 0.79 / 0.83 ms 的 1024² 整帧 P50 边际。独立采集的 Basepass P50 边际约 0.091 / 0.091 ms。两个可见段的 P95 本身差异明显，不能将整帧耗时都归于顶点工厂。渲染线程两轮高速移动每帧 Apply 和 Gather 的 P95 分别为 0.209 / 0.220 和 0.115 / 0.127 ms。各图的覆盖范围与原有 300 万面预算未变，512²、1024² 的动态战斗和整图渲染仍分开测量。

### 千人战与通道诊断

256²、每方 500 人、16 个树干障碍，地形、植被、单位和碰撞均启用。为定位短测差异，两个版本都开启引擎 CSV GPU 计时，进程重新启动，游戏视口均为 1280 × 722。预热 12 步后测 2,688 步，共 90 仿真秒。T16 与 T17 的整帧 GPU P95 为 9.304 与 9.275 ms，逻辑步 P95 为 26.86 与 25.99 ms，超过 33.33 ms 的采样步有 39 与 32 步。T17 热身后地形代理更新、纹理上传、光追几何更新均为零。战局表现装配从 76.32 降至 37.96 ms。仍有逻辑步超时，不能据此保证每步都满足 30 Hz。

为比较分项，在战斗画面稳定后取连续 600 个引擎 CSV 样本，按 Lumen 场景更新进入持续高负载的区间对齐，起点再后移 240 帧。T16 取第 3,395 至 3,994 个样本，T17 取第 3,658 至 4,257 个样本。CSV 计时为引擎图形队列各作用域的独占忙碌加等待时间。这里比较各自窗口的 P50，单位毫秒。

| GPU 通道 | T16 | T17 |
| --- | ---: | ---: |
| LumenSceneUpdate | 2.871 | 2.828 |
| RenderDeferredLighting | 0.940 | 0.939 |
| Basepass | 0.185 | 0.187 |
| Prepass | 0.096 | 0.098 |
| RayTracingScene | 0.088 | 0.087 |

启用引擎分项监视的早期 90 步短测中，T17 的 GPU P95 超过 9 ms，而未启用同类监视的 T16 在 5 ms 以内。保留完整轨迹、单独停用 Basepass 监视后，T17 两轮分别为 4.27 和 4.78 ms。两版都开启 CSV 的长测也未复现翻倍。通道分析和整帧基准分开执行，不能直接跨采集设置或跨分辨率比较。上表只解释该诊断窗口，不能据此判定某个光照通道是所有镜头的瓶颈。

## 验收记录与限制

- 主工程 `WarSimEditor`、`WarSim` 均通过 Win64 Development 构建。图形与战局测试使用隔离副本，主工程未加载测试关卡。离线拓扑通过 80 组，覆盖四边掩码、交角、半格尾段、三角形面积和边配对。
- D3D12 开启光追及 RHI 校验，战场表现与场景共 110 项通过。另跑地形模式和开启 Basepass 的 256² 规模验证，均通过。近景 120 帧窗口收到 121 个异步 Basepass 样本。另起进程关闭光追的 D3D12、D3D11 SM5 也均开启 RHI 校验，各 25 项地形专项通过。NullRHI 同组 25 项通过，按设计跳过实际 GPU 读回。
- D3D12 和 D3D11 都在地形模式下导入 192 × 128 的山谷清单，地表权重 352 × 224。复核两种后端的配置页，均显示地形轮廓、道路和 6/6 视锥候选块。D3D11 首轮配置页曾出现空白视口，后续三页及重跑配置页正常。截图使用默认材质，尚未验收生产美术材质、光追反射轮廓、强制逐出后的实际回驻或同一进程反复切换光追。
- **已知失败**　同时使用 `-d3d12 -RenderOffscreen -rhivalidation -WSFTerrainCapture` 时，地形模式测试经 Slate 读取完整停靠窗口，`SlateOffScreenViewportTexture` 的校验状态为 `CopySrc`，跟踪状态为 `Present`，自动化将该项判为失败。T16 独立副本复现同一错误。保留两组日志 `Saved/T16/t17Slate.log` 与 `Saved/T17/debugFinal.log`。单跑 D3D12 RHI 校验或常规 D3D12 离屏截图均通过。未改引擎或过滤校验错误。
- 两版全量测试启动阶段在引擎初始化之前均出现 13 条 `LogAutomationTest: Error: Condition failed`。这些行早于项目测试队列，验收按完整用例名称、结果、退出码和战斗指纹核对。

## 复测

使用 Win64 Development 编辑器，在**独立测试工程**中按以下方式串行运行。具体视口尺寸以日志中 `width` 和 `height` 为准，配对校验会拒绝不同尺寸、RHI、轨迹或样本不完整的日志。性能轮不要叠加 RHI Validation。D3D11 SM5 和无图形设备测试分别将 `-d3d12` 替换为 `-d3d11 -sm5`、`-NullRHI`。D3D12 关闭光追须在新进程内覆盖项目设置，并在日志中确认 `Ray tracing is disabled`。本机仅设置 `r.RayTracing.Enable=0` 时仍会启动光追。

```powershell
$Cmd = "D:\UE_Code\UnrealEngine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$Project = (Resolve-Path "./WarSim.uproject").Path
New-Item -ItemType Directory -Force -Path ./Saved/T17 | Out-Null
$Base = @($Project, "-d3d12", "-RenderOffscreen", "-NoVSync", "-NoLiveCoding", "-Unattended", "-NoSound", "-NoSplash", "-NoPause", "-TestExit=Automation Test Queue Empty", "-ini:Engine:[ConsoleVariables]:HomeScreen.EnableHomeScreen=0")
& $Cmd @Base -rhivalidation "-ExecCmds=Automation RunTests WarSim.M2.BattleView+WarSim.M2.Scenario;Quit" "-abslog=$PWD/Saved/T17/view.log"
$NoRay = @("-ini:Engine:[/Script/Engine.RendererSettings]:r.RayTracing=False", "-ini:Engine:[ConsoleVariables]:r.RayTracing=0")
& $Cmd @Base @NoRay -rhivalidation "-ExecCmds=Automation RunTests WarSim.M2.BattleView.Terrain;Quit" "-abslog=$PWD/Saved/T17/noRay.log"
$Bench = @("-WSFTerrainScaleGPU", "-ini:Engine:[ConsoleVariables]:r.RayTracing.DynamicGeometryLastRenderTimeUpdateDistance=0", "-ExecCmds=Automation RunTests WarSim.Performance.TerrainScale;Quit")
& $Cmd @Base @Bench -WSFTerrainScaleFull "-abslog=$PWD/Saved/T17/gpu.log"
python -X utf8 -B Tools/Tests/ReadTerrainScale.py Saved/T17/gpu.log --all --d3d12 --t17
& $Cmd @Base @Bench -WSFTerrainScaleFull -WSFTerrainScaleBasePass "-abslog=$PWD/Saved/T17/pass.log"
python -X utf8 -B Tools/Tests/ReadTerrainScale.py Saved/T17/pass.log --all --d3d12 --t17
& $Cmd @Base @Bench -WSFTerrainScaleOnly=256 -WSFTerrainScaleSoak "-abslog=$PWD/Saved/T17/soak.log"
python -X utf8 -B Tools/Tests/ReadTerrainScale.py Saved/T17/soak.log --soak --d3d12 --t17
& $Cmd @Base -WSFTerrainCapture "-ExecCmds=Automation RunTests WarSim.M1+WarSim.M2+WarSim.Performance;Quit" "-abslog=$PWD/Saved/T17/full.log"
```

普通整帧基准保持 Basepass 观察器关闭。仅在通道诊断时追加 `-WSFTerrainScaleBasePass`。要复测上述引擎通道，在两版的长测命令中都追加 `-csvCaptureFrames=4400 -csvCompression=0 "-ini:Engine:[ConsoleVariables]:r.GPUCsvStatsEnabled=1"`，在日志的 `Writing CSV to file` 行定位引擎输出。启动采样可能改变游戏视口尺寸，核对日志后再配对。

有同条件的 T16 GPU 原始日志时，在报告命令末尾加 `--compare-t16` 和对应日志路径。两代需独立构建运行。用 [GPU 回读](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFTerrainGPUShaderTest.cpp)验证高度、法线、颜色和相邻点，用[共享索引测试](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFTerrainRenderCacheTest.cpp)核对非方块、半格与实际三角面。另有[战局与离屏](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFTerrainTransitionTest.cpp)、[预览与涂绘](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFTerrainChunksTest.cpp)、[快照寿命](../Plugins/WarSimFramework/Source/WSFBattleView/Private/Tests/WSFTerrainRenderSnapshotTest.cpp)三组回归。
