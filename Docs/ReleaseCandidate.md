# WarSimFramework 0.3.0 发布候选验收与功能封板

**2026-12-27 · 制作人确认 A～D 验收通过，0.3.0 正式功能封板。** P1 从 P0 提交 `b63769a` 开始。范围为 UE 5.9 Win64 Development 的 11 个模块与 00～10 交互范例。保留整帧稳定性和配伍平衡专项。版本状态见[交接看板](Roadmap_Status.md)。

## 分阶段验收

| 阶段 | 工作与通过条件 |
| --- | --- |
| A　干净宿主接入 | 从提交导出插件，装入 UE 5.9 原版 C++ 空白模板。编译编辑器，检查磁盘包和资产注册表，验证目录、跨图与回收。 |
| B　独立程序与打包 | 用同一副本编译 Win64 Development 游戏目标，运行 BuildCookRun。列出烘焙入口和实际入包地图，核对目录软引用与跨图遭遇资源。脱离编辑器启动产物，验证 00、09 昼夜开战、10 遭遇与战报返回。 |
| C　双宿主回归 | 在同一候选版本重建 WarSim 和 TP_Blank，串行运行 M1、M2、M3、Interactive 全量。核对 19 组起点、重试、连续切图、GC 与会话恢复。对照 [P0](BattleWindows.md) 复测千人战时间窗与逐步指纹。 |
| D　候选结论 | 汇总构建命令、资源清单、运行日志、已知问题与适用平台。缺陷修复后重跑受影响阶段。列明阻断项、可接受风险和版本建议，记录制作人的封板决定。 |

## A 阶段复验

在仓库根目录的 PowerShell 中执行。指定含 `Engine`、`Templates` 的引擎根目录和一个全新的短路径。使用[导出工具](../Tools/Tests/PrepareBlankHost.py)创建独立工程，已有目录会被拒绝。模板只增加插件启用项，不替换默认地图、输入类或渲染设置。

```powershell
$ue = $env:UE_ROOT
$hostDir = Join-Path $env:TEMP 'WSF_P1_Blank'
$project = Join-Path $hostDir 'TP_Blank.uproject'
$editor = Join-Path $ue 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
python -B Tools/Tests/PrepareBlankHost.py $ue $hostDir --revision b63769a
if ($LASTEXITCODE) { throw '生成宿主失败' }
& "$ue/Engine/Build/BatchFiles/Build.bat" TP_BlankEditor Win64 Development "-Project=$project" -WaitMutex -NoHotReloadFromIDE
if ($LASTEXITCODE) { throw '编译失败' }
$cases = 'WarSim.M1+WarSim.M2.Scenario.+WarSim.M2.Sandbox.DirectoryMaps+WarSim.M2.Editor.+WarSim.Interactive.DirectoryTrip+WarSim.Interactive.ExperimentDirectory+WarSim.Interactive.Conquest'
$window = '-ini:EditorPerProjectUserSettings:[/Script/UnrealEd.LevelEditorPlaySettings]:NewWindow'
& $editor $project -d3d12 -RenderOffscreen -NoVSync "${window}Width=1600" "${window}Height=900" -NoLiveCoding -DisablePlugins=ModelContextProtocol -unattended -nopause -nosplash -nosound '-TestExit=Automation Test Queue Empty' "-ExecCmds=Automation RunTests $cases;Quit" -Log=P1Blank.log
if ($LASTEXITCODE) { throw '自动化失败' }
```

[包依赖检查](../Tools/Tests/CheckPluginPackages.py)使用 UE PythonScript 插件，仅在检查进程启用。按游戏及仅编辑器、硬引用及软引用分别记录，核对插件包是否存在、是否指向宿主或把编辑器模块带入游戏。输出位于测试工程的 `Saved/WSFPackageDependencies.json`。注册表不能证明代码动态拼接的路径有效，也不能证明软引用已被烘焙，这两项由 B 阶段补测。

```powershell
$script = (Resolve-Path Tools/Tests/CheckPluginPackages.py).Path
& $editor $project -run=PythonScript "-script=$script" -EnablePlugins=PythonScriptPlugin -NullRHI -NoLiveCoding -DisablePlugins=ModelContextProtocol -unattended -nopause -nosplash -nosound -Log=P1Packages.log
if ($LASTEXITCODE) { throw '依赖检查失败' }
& "$ue/Engine/Build/BatchFiles/Build.bat" TP_Blank Win64 Development "-Project=$project" -WaitMutex -NoHotReloadFromIDE -SkipBuild
if ($LASTEXITCODE) { throw '游戏目标预检失败' }
```

## A 阶段实测 · 2026-12-27

[验收摘录](Examples/ReleaseCandidateA.txt)记录了实际用例、地图与回收统计。本机原始记录位于 `Saved/P1`。

- 提交内插件 455 个文件逐一比对通过。全新 TP_BlankEditor 编译通过。Win64 Development 游戏目标仅生成 UBT 构建计划和 UHT 清单，包含 10 个 WSF 运行时模块。编辑器目标另含 WSFEditor。尚未编译游戏二进制或执行烘焙。
- 定向 67/67 通过，其中 M1 17 项、M2 46 项、交互 4 项。D3D12 离屏 1600×900。目录进入、返回各 19 次，重试 10 次。GC 后跟踪的旧对象 0/267、旧面板 0/48，保留 10 份设置草稿。测试队列没有警告或错误。引擎进入队列前仍有 13 条既有的 `Condition failed`，单独的资产检查有一条 D 盘文件日志不可用的缓存警告。
- 磁盘 151 个资产和 16 张地图均已注册，游戏硬引用 464、软引用 50，仅编辑器硬引用 96、软引用 19。未发现插件内部缺包、宿主引用或指向 WSFEditor 的游戏引用。游戏动画硬引用引擎默认启用的 ACLPlugin 压缩设置，游戏目标清单中有该模块。若接入方禁用了该插件，需另测。
- 00 直接软引用 01～10，10 软引用 L_Encounter。沿游戏引用共可达 137 个包、12 张地图。其余四张陈列地图为 L_Battle、L_Campaign、L_City、L_Elements。把这四张图也作为入口后，尚有 A_Charge、A_March 两个动画未被地图引用。B 阶段须区分完整插件源码包与实际运行所需的烘焙内容，核对两段动画用途和独立陈列图交付范围。

## B 阶段 · 独立游戏包

**2026-12-27 通过。** [游戏包验收摘录](Examples/ReleaseCandidateB.txt)包含构建记录、16 张地图清单、跨图和战报。首包发现两项编辑器未暴露的切图错误。目录与战略交接都通过文件名后缀判断地图，IoStore 返回空扩展名，导致已入包的地图被拒绝。两处改用同一[插件内部校验](../Plugins/WarSimFramework/Source/WSFScenario/Internal/WSFMapPackage.h)。先查包是否存在，散装包查扩展名，IoStore 查注册表中的世界类型。普通资产、缺失包和短名称仍拒绝。只在发起切图时执行。

[目录测试](../Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFExperimentDirectoryTest.cpp)和[遭遇测试](../Plugins/WarSimFramework/Source/WSFScenario/Private/Tests/WSFConquestPlayTest.cpp)现可在 Development 客户端运行。第二次验证中，夜战重试因测试假定布阵时世界步数为零而失败。布阵阶段实际允许推进。最终对照正战计时从零到一秒、世界步数增加 30、战斗阶段和时辰，覆盖日间、夜间及夜间重试。

- 最终包使用 Win64 Development、D3D12 离屏、1600×900、Pak 与 IoStore。自动化 3/3 通过。00 遍历 19 组起点并重试 10 次，GC 后旧对象 0/267、旧面板 0/48。09 两种时辰均为 1600 名士兵和 2 名主将。10 完成取消、错误目标恢复、正式遭遇、幸存者和战报回写，结果与 P0 一致。
- 从实际容器核对 151 个资产、16 张地图，缺失 0，多出 0。独立陈列图显式列入地图清单。动画目录显式烘焙，以便交付未被地图直接引用的 A_March 和 A_Charge。此配置用于完整范例验收，不要求业务宿主烘焙所有范例。
- 首次 UnrealPak 返回成功但报告缺少 PlatformCrypto。用本机引擎的 Build.bat 重建 UnrealPak Win64 Development 后重新出包，最终构建和清单读取均未报告该错误。烘焙摘要 0 错误、3 警告，涉及本机文件日志和地址解析。独立程序启动时有引擎工具注册和 Mass 自动化名称前缀警告。
- **本机启动**可在仓库根目录执行下方命令。保持模板默认地图设置，使用命令行指定 00。产物位于被 Git 忽略的 Saved 目录。只交付整个 Windows 目录才包含运行资源。

```powershell
& ".\Saved\P1\Candidate\ArchiveFinal\Windows\TP_Blank.exe" /WarSimFramework/Examples/Maps/L_00_Showcase -d3d12 -windowed -ResX=1600 -ResY=900
```

### 复建与核验

A 阶段的 `b63769a` 是复现故障的基线。重建修复版时将上面的 `--revision` 指向含 P1 修复的提交。未提交时，先在新模板副本中同步当前插件的 Source 和 Content，避免覆盖旧测试工程。沿用上文 PowerShell 变量，串行执行下列命令。若切换不同宿主构建后引擎编号变化，先重编相应编辑器目标。

```powershell
$build = Join-Path $ue 'Engine/Build/BatchFiles/Build.bat'
$uat = Join-Path $ue 'Engine/Build/BatchFiles/RunUAT.bat'
$pak = Join-Path $ue 'Engine/Binaries/Win64/UnrealPak.exe'
$content = Join-Path $hostDir 'Plugins/WarSimFramework/Content'
$maps = (Get-ChildItem "$content/Examples/Maps" -File -Filter *.umap | Sort-Object BaseName | ForEach-Object { '/WarSimFramework/Examples/Maps/' + $_.BaseName }) -join '+'
$out = Join-Path (Get-Location).Path 'Saved/P1/Candidate'
& $build TP_Blank Win64 Development "-Project=$project" -WaitMutex -NoUBTMakefiles -NoHotReloadFromIDE
if ($LASTEXITCODE) { throw '游戏编译失败' }
& $build TP_BlankEditor Win64 Development "-Project=$project" -WaitMutex -NoUBTMakefiles -NoHotReloadFromIDE
if ($LASTEXITCODE) { throw '编辑器编译失败' }
& $uat BuildCookRun "-project=$project" -noP4 -platform=Win64 -clientconfig=Development -skipbuild -skipbuildeditor -nocompileeditor -cook "-MapsToCook=$maps" "-AdditionalCookerOptions=-CookDir=$content/Units/Animations" -stage -pak -iostore -package -archive "-archivedirectory=$out/ArchiveFinal" -nodebuginfo -unattended -utf8output
if ($LASTEXITCODE) { throw '游戏包构建失败' }
$logs = Join-Path $out ("Verify-" + (Get-Date -Format 'yyyyMMdd-HHmmss'))
python -B Tools/Tests/VerifyPackagedHost.py $pak "$out/ArchiveFinal/Windows/TP_Blank" $content $logs
if ($LASTEXITCODE) { throw '游戏包验收失败' }
```

## C 阶段 · 双宿主回归与性能对照

[原始摘录与对照](Examples/ReleaseCandidateC.txt)包含分组用例数、战报、固定窗口、串并行逐步指纹、各轮 P99 范围与峰值。两套独立工程的 456 个插件文件分别与工作区核对，文本统一换行后内容一致。WarSim 从提交恢复源码、配置和测试所需的美术源文件，没有沿用旧测试目录下的额外地图或诊断源码。

| 最终候选 | M1 | M2 | M3 | 交互 | 合计 |
| --- | ---: | ---: | ---: | ---: | ---: |
| WarSim | 37 | 287 | 47 | 30 | 401/401 |
| TP_Blank | 17 | 206 | 45 | 30 | 298/298 |

- 每个宿主分别运行 `WarSim.M1+WarSim.M2+WarSim.M3+WarSim.Interactive`，使用 B 阶段的 D3D12 离屏条件和 A 阶段的窗口设置，追加 `-WSFMeasureUnit -WSFStepWindow -WSFTempo`。按 [P0 的方法](BattleWindows.md)另启进程，每宿主三轮，每轮四项。最终独立专项 24/24，所有进程正常退出。TP_Blank 队列有一次引擎联网探测超时警告。
- 各自全量测试名称与 P0 完全相同。两局历史军令、两局 L-09、三组会战变体、12 场换边、五种子混战、目录预设、选路、战略往返及耐久指纹均逐项一致。两端的 19 组起点、10 次重试、旧对象和旧面板回收均通过。WarSim 插件纯净性与确定性审计通过。
- 首次复核发现闭门重试记录 437 步，首员落点与 438 步一致。原日志只计手动推进。增加接管前计步和重试落点断言后重建游戏包，重跑两个宿主全量和性能。另以 `-UseFixedTimeStep -FPS=20` 复测目录与输入 2/2。接管前 1 步加手动 437 步，合计 438，闭门重试总步数和落点不变。

| 三轮 P99 中位数，毫秒 | P0 WarSim 最终版 | P1 WarSim | P1 TP_Blank |
| --- | ---: | ---: | ---: |
| 远射并行步 | 25.396 | 24.858 | 24.696 |
| 混战并行步 | 20.483 | 20.061 | 20.120 |
| 狭道并行步 | 24.899 | 24.139 | 24.722 |
| 白昼整帧 1 / 2 / 4 倍 | 39.57 / 39.84 / 43.44 | 41.62 / 48.79 / 42.79 | 40.40 / 39.72 / 45.25 |
| 夜间整帧 1 / 2 / 4 倍 | 38.37 / 36.06 / 60.86 | 41.67 / 43.90 / 59.70 | 37.89 / 39.06 / 57.53 |

三类耐久各 2700 步，最终六轮合计 48600 个并行逻辑步均未超过 1/30 秒，最慢 31.779 ms。串行参考仍有超时。测试在同机先后执行，背景负载未锁定。P1 的业务改动只涉及切图，不据此认定仿真性能提升。此表为编辑器测量，独立游戏包只做功能验收。

**异常样本保留。** 改计步前首批 WarSim 曾有三步超时，其中一次混战连续两步超时，峰值 167.489 ms。最终六轮未复现。最终 TP_Blank 第二轮夜间常速整帧峰值 201.424 ms，同窗口逻辑步、游戏线程与 GPU 峰值分别为 17.679、44.015、96.632 ms。峰值可能分属不同帧，无法仅靠这些数据判断原因。WarSim 白昼二倍速整帧 P99 三轮范围 42.355～50.446 ms，后续需同场景对照独立包并采集逐帧时间线。

## D 阶段 · 发布候选结论

**0.3.0 已通过 Win64 Development 功能验收，正式封板。** 验收范围内没有未解决的功能阻断项。当前证据覆盖插件跨宿主、实际入包、独立运行、跨图恢复、战报和确定性。未验证 Shipping、其他操作系统、无开发环境的另一台机器或长时间人工试玩。沿用 0.2.0 的做法，保留 UE 插件 Beta 标记。封板前逐字节比对了源码包内全部 456 个文件，并复核两个 ZIP 的 SHA-256。RC 文件名与校验值保留用于追溯。

[交付核验](Examples/ReleaseCandidateD.txt)记录了校验值与解压复测。交付物留在本机 `Saved/P1/Candidate`，不会随 Git 同步。

- `WSF-0.3.0-RC-Source.zip` 含 WarSimFramework 插件目录，456 个文件。解压到工程 Plugins 下，按源代码插件编译。
- `WSF-0.3.0-RC-Win64-Development.zip` 含完整游戏目录与 `Play-Examples.cmd`，解压后从该入口打开 00。顶层 TP_Blank.exe 也可直接传入上述地图参数。解压后已通过顶层启动器在离屏模式重跑地图判定、战略往返和目录验收 3/3。
- 先跟踪二倍速、夜间常速长帧及偶发的逻辑步尖峰，记录游戏线程、渲染线程、GPU 与任务等待。战斗平衡仍沿用 P0 结论，六局原表换边均短于 60 秒，暂不修改正式数值。后续 P2 的持续战役应保留当前交接与回收测试。
