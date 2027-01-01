# 地形编辑 MCP 试用

地形面板和外部工具共用[编辑服务](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainService.cpp)、[笔刷](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainBrush.cpp)、[尺寸调整](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainEdMode.cpp)和[图层交换](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainIO.cpp)。客户端以标准输入输出连接[本地适配器](../Tools/TerrainMCP.py)，编辑器主线程通过[会话队列](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainMCP.cpp)执行操作。无需引擎实验插件或网络服务，游戏包不含编辑器代码。

## 启动与关闭

1. 进入关卡编辑器的「WSF 地形编辑」模式，会话自动开启。调用 `terrain.describe` 确认连接和当前关卡。切换配置、雕刻、绘制或植被标签时会话保持有效。旧启动参数 `-WSFTerrainMCP` 不再单独开启会话。
2. 将本机 Python 3.10 或更高版本与适配器配置到支持 stdio 的 MCP 客户端。下例中的脚本绝对路径随工作区位置修改，客户端的配置文件格式由客户端决定。
3. 使用 `terrain.describe` 确认 `level`、`actor`、`state` 和 `revision`。空关卡可创建平地或导入模板，已有地形直接编辑。新关卡先在 UE 中选择保存位置。后续确认需要保存整张关卡时才调用 `terrain.save`。
4. 离开地形模式立即停止接收请求，已绘制的地形保留。播放（PIE）或模拟（SIE）期间暂停，结束后若仍在地形模式则自动恢复。重新进入或恢复后先调用 `terrain.describe`，旧版本失效。

**同一工程打开多个编辑器时**，先进入地形模式的窗口持有会话。要换窗口，请先在原窗口退出地形模式，再在目标窗口重新进入。若仍未就绪，请检查工程的 Saved 目录是否可写。

**仅在受信工作区使用**。地形模式开启时，能写入本机工程 Saved 目录的进程也能向编辑器提交地形操作。退出编辑器会结束会话。

```json
{
  "mcpServers": {
    "wsf-terrain": {
      "command": "python",
      "args": ["-B", "D:/Projects/WarSim/Tools/TerrainMCP.py"]
    }
  }
}
```

**实时观看制图**　面板与 MCP 共用当前关卡的唯一地形 Actor。保持地形模式开启，在任何标签页都能看见变化。新建时自动聚焦，连续笔画保留相机。若视口没有对准目标，可点「聚焦」。手工落笔期间队列等待收笔。单笔与批处理中的绘制、植被涂绘和清空操作遵守当前会话的锁层。导入和替换整图不受锁层保护。

**与关卡联动**　`empty` 表示关卡尚无地形，`uninitialized` 表示已有空 Actor，创建时复用。`owned` 表示数据已内嵌。`legacy` 表示旧版外部引用，须显式迁移后才能修改。多个正式地形会阻断请求，请先在关卡大纲中处理。切换关卡后重新调用 `describe`。

一次 `terrain.batch` 全部成功后只显示最终结果。需要演示形成过程时，把山脊、道路和林地分成多次请求，逐次沿用返回的 `revision`。每次成功提交均可单独撤销。

默认从脚本所在的 Tools 目录定位工程。如使用另一个宿主，在参数末尾添加 `--project` 及该宿主工程的绝对目录。单次调用默认等待 90 秒，可用 `--timeout` 调整。超时后先重新查询场地，避免重复执行尚在处理的操作。

## 参数与数据

- **目标**　工具不再接受 `asset`。只有导入模板的 `template`、共享库的 `palette` 和 `library` 使用项目 Content 下无后缀的相对路径，例如 `Terrain/Trial`。模板只读，导入生成独立副本。
- **版本**　第一次查询传 `{}`。每次新建、导入、迁移、修改、撤销和保存均须传最新 `revision`。版本包含会话、关卡、Actor、地形对象与[地形内容](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainService.cpp)，包括地表配置、已映射的法线纹理引用及[植被参数](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFVegetationCommands.cpp)。视口换档不改变版本。冲突时重新查询并核对目标，避免盲目重试。重开后通过采样、导出图和植被分布检查保存结果，版本号在新会话会变化。
- **图像**　大文件放在工程 `Saved/WSFTerrain`。例如 `height` 传 `ridge.png`，描述文件里的相对路径从其所在目录解析。仅允许访问该交换目录内的文件。单次 JSON 请求不超过 1 MiB。
- **坐标**　所有长度为厘米。新建场地以世界原点为中心，格子从左下角开始。格心 X 坐标等于 `originX + (列号 + 0.5) × cellCm`，Y 同理。图像默认上方对应正 Y。
- **事务**　雕刻、平整、平滑、地表及植被单笔操作按块记录撤销数据。适配器在入队前按每个步骤的 `op` 检查必填项、字段名和参数类型。编辑器在装载资产前再次检查字段。沿用旧参数 `weights` 或将 `only` 写成 `onyl` 会整批拒绝。批量修改在内存草稿上顺序执行，任一步出错整批取消。成功时进入编辑器的一笔撤销记录。MCP 只能撤销栈顶属于该场地的服务操作，手工笔刷请在编辑器内撤销。保存操作本身不创建撤销记录。

| 工具 | 参数与行为 |
|---|---|
| `terrain.create` | 可选 `width`、`height`、`cellCm`，默认 64 × 32 格、格长 100 cm。创建后尚未保存 |
| `terrain.from_template` | `template` 指定战术地形模板，仅空关卡或空 Actor 可导入 |
| `terrain.migrate` | 将当前 Actor 的旧版外部引用复制进关卡，原资产保留。在 UE 内撤销迁移 |
| `terrain.describe`、`terrain.validate` | 返回当前场地信息，检查尺寸、数据、地表引用和图层有效性 |
| `terrain.sample` | `x`、`y`，返回逻辑高度、坡度估计、行列、地表编号 `slot`、底色 `baseSlot`、格心配方 `surfaceMix`、地表库实际配置的移动标签对应的 `traversalCosts`、未配置时的 `defaultTraversalCost`（1）、防御、闪避、冲锋、抓地力、可燃、燃料、拦射、采样坐标的八通道原始 `weights` 和植被 `density` |
| `terrain.preview` | 第二项返回俯视 PNG。默认叠加植被并返回按类型筛选后的株数 `instances`，传 `vegetation=false` 查看原地面。材质和灯光请在编辑器视口检查 |
| `terrain.resize` | 可传 `width`、`height`、`cellCm`，固定原点，收缩时裁去右侧或上方 |
| `terrain.apply_palette` | `palette` 指定共享库 |
| `terrain.import` | 传 `manifest` 或文件参数。可用 `only` 选择 `height`、`indices` 或 `weights`。由既有场地决定目标尺寸 |
| `terrain.export` | 仅传新文件名 `manifest` 导出描述及相应图像，也可单独指定文件。默认拒绝覆盖文件，明确覆盖用 `overwrite=true` |
| `terrain.sculpt`、`terrain.flatten`、`terrain.smooth`、`terrain.paint` | 世界坐标 `x`、`y` 和 `radiusCm` 必填。可选 `strength`、`falloff`。雕刻沿法线偏移，`lower=true` 反向，平整需 `targetCm`。涂绘需 `slot`，自动计算地表属性，可加 `erase=true` 渐擦或 `smooth=true` 平滑。无实际变化的笔刷返回失败 |
| `terrain.vegetation_setup` | 可传有符号 32 位整数 `seed`。用 `defaults=true` 创建场地内嵌库，或传共享植被库相对路径 `library`。已画的类型必须仍能按原标识找到 |
| `terrain.vegetation` | 沿用中心、半径、强度、衰减参数，另传类型标识 `type`，可用 `density` 指定目标密度 0～1。喷刷、`erase=true` 渐擦、`smooth=true` 平滑三选一 |
| `terrain.vegetation_clear` | 传 `type` 移除整个密度层。删除后仍可撤销 |
| `terrain.batch` | `steps` 包含 1～128 个当前关卡地形上的修改，每步使用不含前缀的 `op`。不允许嵌套或包含新建、模板导入、迁移、导出、保存、撤销和查询 |
| `terrain.undo`、`terrain.save` | 前者只撤销本地形栈顶的服务编辑。后者保存当前关卡、该关卡的其他修改及外部 Actor。首次保存、只读文件或工程内容目录外的关卡请回到 UE 处理 |

## 自动精度与旧图兼容

**T19 脚本升级**　重启适配器，工具清单应有 21 项。删去旧命令 `override_surface`、`clear_override` 和 `bake_surfaces` 及批处理中的同名步骤。去掉 `paint.weights` 和导入请求中的 `bake`，涂绘和导入都会自动推导属性。配置通行规则请修改共享地表库。读取 `sample.surfaceMix` 获取格心混合结果，`surfaceMode` 和 `visualMix` 已移除。光标坐标的 `weights` 仍是原始通道值。不要预设固定的移动标签列表。

**自动地形精度**　已移除 `terrain.render`。客户端更新后重启适配器，删除脚本及批处理里的手动渲染步骤。`terrain.describe` 对已创建的地形返回只读字段 `autoLod=true` 和 `renderScale=2`。后者是近景每轴插值上限，实际网格按视口逐块选档。地形只有一份可编辑高度场，导入高度时按逻辑格心重采样，地表权重独立保存。

**核对结果**　`heightCm` 来自逻辑高度场，`terrain.preview` 根据格心高程、底色、权重和可选植被生成俯视图。两者都不读取当前视口的换档结果。检查接缝、单位贴地和[地表法线](TerrainIO.md#地表法线与材质)时请看 UE 视口。

**旧图兼容**　`state=legacy` 指 Actor 仍引用外部地形模板，`hasLegacyDetail=true` 指地形还保留旧版高度细节。两者相互独立。后者为真时才返回 `detailWidth`、`detailHeight`。迁移旧引用会保留高度细节。只重导权重或底色也会保留。

**植被校验失败**　基础地形仍有效时，`terrain.describe` 返回 `vegetationWarning`、地形数据和版本，省略植被类型、库和种子。可用 `terrain.export` 传 `{"height":"recovery.png"}` 单独备份高度。此时不能导出整套清单、采样、预览、改图或通过 MCP 保存。若 `state=legacy`，可携带最新版本调用 `terrain.migrate`，原始密度层会一并复制进关卡，源模板不变。按警告修复植被库或密度层后重新查询版本，再用 `terrain.validate` 确认。若基础地形本身也有错误，上述查询、导出和迁移都会被拒绝。

要替换旧高度，先保留完整关卡副本。可调用 `terrain.export` 并传 `{"manifest":"ridge_backup.json"}` 另存合并后的图像，详见[旧版高度细节](TerrainIO.md#旧版高度细节)。如确定要用新图替换，在本次 `terrain.import` 或批量中对应的导入步骤显式传 `replaceLegacyDetail=true`。此选项不能通过磁盘上的 JSON 清单授权。成功后旧细节清除，撤销导入可一并恢复。

高度图 `height` 支持 16 位灰度 PNG 和小端 R16。R16 可选 `width`、`heightPixels`。用 `minCm`、`maxCm` 指定高程范围，`flipX`、`flipY` 调整朝向。地表底色图 `indices` 使用单通道 8 位 PNG。视觉权重可用 `mask0`、`mask1` 两张 RGBA PNG，或 `mask` 单通道 PNG 配 `channel`（0～7）。`slots` 指定 8 个通道的逻辑地表编号映射，单独导入权重保留目标场地的底色。新清单使用 `surfaceVersion: 2`，旧清单遵循[兼容规则](TerrainIO.md)。

**保留植被**　`describe` 返回 `vegetationLibrary`、`vegetationSeed` 以及 `vegetation` 类型表。使用 `sample` 检查笔触，用 `preview` 检查高程、坡度及地表筛选后的分布。实例统计在画质抽稀和距离裁剪之前。植被库、种子及密度随关卡保存，地形图像交换清单只包含地形和地表数据。复制场地时记得带上引用的外部库、类型、模型和材质。

## 一次制作示例

向 `terrain.describe` 传 `{}`。确认 `state` 是 `empty` 后，以 `{"revision":"替换为空关卡版本","width":128,"height":64,"cellCm":100}` 调用 `terrain.create`。将源图放入交换目录。用创建时返回的新版本替换下面的占位符，调用 `terrain.batch`。

```json
{
  "revision": "替换为当前版本",
  "steps": [
    {"op":"import","height":"ridge.png","minCm":-100,"maxCm":1800},
    {"op":"flatten","x":0,"y":0,"radiusCm":850,"targetCm":50,"strength":1},
    {"op":"paint","x":0,"y":0,"radiusCm":600,"slot":2,"strength":0.6},
    {"op":"vegetation_setup","defaults":true,"seed":731029},
    {"op":"vegetation","type":"Tree","x":1500,"y":1800,"radiusCm":900,"strength":0.8,"density":0.75},
    {"op":"vegetation","type":"Shrub","x":1380,"y":1420,"radiusCm":1100,"strength":0.6}
  ]
}
```

用 `terrain.preview` 检查图像，用 `terrain.sample` 检查原点高度和地表。确认需要保存当前关卡的所有改动后，用最近一次响应里的 `revision` 调用 `terrain.save`。

## 联调

在独立空白试验关卡进入 WSF 地形编辑模式后，在工程根目录执行 `python -X utf8 -B Tools/Tests/CheckTerrainMCP.py`。该[联调脚本](../Tools/Tests/CheckTerrainMCP.py)创建地形并覆盖版本冲突、事务回滚、预览及图像交换。默认只改内存中的关卡并在交换目录保留导出文件。传 `--save` 前请先在编辑器内保存试验关卡，重开后用 `--inspect` 只读回查。
