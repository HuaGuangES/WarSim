# 地形编辑 MCP 试用

地形面板和外部工具共用[编辑服务](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainService.cpp)、[笔刷](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainBrush.cpp)、[尺寸调整](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainEdMode.cpp)和[图层交换](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainIO.cpp)。客户端以标准输入输出连接[本地适配器](../Tools/TerrainMCP.py)，编辑器主线程通过[会话队列](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainMCP.cpp)执行操作。无需引擎实验插件或网络服务，游戏包不含编辑器代码。

## 启动与关闭

1. 打开工程，进入 WSF 地形编辑模式，开启「配置」页的 MCP 开关。也可在编辑器启动时传入 `-WSFTerrainMCP`。编辑期间退出 PIE。在同一工程中只让一个编辑器启用此功能。
2. 将本机 Python 3.10 或更高版本与适配器配置到支持 stdio 的 MCP 客户端。下例中的脚本绝对路径随工作区位置修改，客户端的配置文件格式由客户端决定。
3. 客户端先用 `terrain.describe` 读取已有场地，或用 `terrain.create` 建立新场地。地形编辑模式会自动跟随 MCP 成功创建、修改或撤销的场地。确认需要持久化时显式调用 `terrain.save`。
4. 不使用时关闭面板开关。开启期间，能写入本机工程 Saved 目录的进程也能向编辑器提交地形操作，请仅在受信工作区开启。退出编辑器会结束会话。

```json
{
  "mcpServers": {
    "wsf-terrain": {
      "command": "python",
      "args": ["-B", "D:/WorkWork/WarSim/Tools/TerrainMCP.py"]
    }
  }
}
```

**实时观看制图**　开启本地地形 MCP 即启用跟随。「锁定场地」可以暂时保留当前目标，「返回并锁定」回到切换前的目标。锁定只影响跟随，不阻止 MCP 写入。MCP 提交不切换当前标签页，停留在「配置」页也能观看。切换场地时视口自动聚焦，同图连续编辑保留镜头、笔刷和「仅预览逻辑地形」设置。要看视觉权重请取消逻辑预览。查询、导出、保存和失败请求不切换目标。手工笔画期间队列等待收笔。关闭 MCP 保留当前预览，退出模式后不会自动重开。

**与关卡联动**　MCP 创建场地只生成资产。需要在关卡里保留地形时，从内容浏览器把战术场地拖入视口并保存关卡。编辑已放置的场地时，模式直接更新对应 Actor 的地面。退出模式后，已放置的地形仍然可见，并根据场地的修改和撤销通知刷新。MCP 保存场地不会替你保存关卡。

一次 `terrain.batch` 全部成功后只显示最终结果。需要演示形成过程时，把山脊、道路和林地分成多次请求，逐次沿用返回的 `revision`。每次成功提交均可单独撤销。

默认从脚本所在的 Tools 目录定位工程。如使用另一个宿主，在参数末尾添加 `--project` 及该宿主工程的绝对目录。单次调用默认等待 90 秒，可用 `--timeout` 调整。超时后先重新查询场地，避免重复执行尚在处理的操作。

## 参数与数据

- **资产**　`asset` 为项目 Content 下不带扩展名的相对路径，如 `Terrain/Trial`。新建禁止覆盖同名包。地表库路径 `palette` 规则相同。不要加入 Content 目录名。
- **版本**　响应的第一项文本是 JSON，包含场地 `revision`、尺寸、格长、原点、高程范围、调色板、图层、脏状态和文件交换目录。每次修改、撤销和保存均须传入该场地最近一次响应的 `revision`。若版本不匹配，重新读取并核对人工改动后再提交。[地表版本](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFTerrainService.cpp)覆盖显示名、地貌标签、移动代价、抓地力、战斗修饰、弹道阻挡和燃烧配置。同一路径的配置修改也会使旧版本失效。[版本计算](../Plugins/WarSimFramework/Source/WSFEditor/Private/Terrain/WSFVegetationCommands.cpp)包含植被库对象路径，内嵌库随场地改名而变。跨场地复演请比较导出图、采样结果和植被分布。同一场地保存重开时可以直接核对版本号。
- **图像**　大文件放在工程 `Saved/WSFTerrain`。例如 `height` 传 `ridge.png`，描述文件里的相对路径从其所在目录解析。仅允许访问该交换目录内的文件。单次 JSON 请求不超过 1 MiB。
- **坐标**　所有长度为厘米。新建场地以世界原点为中心，格子从左下角开始。格心 X 坐标等于 `originX + (列号 + 0.5) × cellCm`，Y 同理。图像默认上方对应正 Y。
- **事务**　雕刻、平整、平滑、地表及植被单笔操作按块记录撤销数据。适配器在入队前按每个步骤的 `op` 检查必填项、字段名和参数类型。编辑器在装载资产前再次检查字段。将 `weights` 写成 `weight` 或将 `only` 写成 `onyl` 会整批拒绝。批量修改在内存草稿上顺序执行，任一步出错整批取消。成功时进入编辑器的一笔撤销记录。MCP 只能撤销栈顶属于该场地的服务操作，手工笔刷请在编辑器内撤销。保存操作本身不创建撤销记录。

| 工具 | 参数与行为 |
|---|---|
| `terrain.create` | 可选 `width`、`height`、`cellCm`，默认 64 × 32 格、格长 100 cm。创建后尚未保存 |
| `terrain.describe`、`terrain.validate` | 返回当前场地信息，检查尺寸、数据、地表引用和图层有效性 |
| `terrain.sample` | `x`、`y`，返回逻辑高度、坡度估计、行列、地表编号、八通道视觉权重 `weights` 和按植被标识索引的密度 `density` |
| `terrain.preview` | 第二项返回俯视 PNG。默认叠加植被并返回按类型筛选后的株数 `instances`，传 `vegetation=false` 查看原地面。材质、灯光、高频几何请在编辑器视口检查 |
| `terrain.resize` | 可传 `width`、`height`、`cellCm`，固定原点，收缩时裁去右侧或上方 |
| `terrain.apply_palette` | `palette` 指定共享库 |
| `terrain.render` | `bChunked`、`renderScale`（1、2、4）、`detailLimitCm`、`lodDistanceCm` |
| `terrain.import` | 传 `manifest` 或文件参数。可用 `only` 选择 `height`、`indices` 或 `weights`。由既有场地决定目标尺寸 |
| `terrain.export` | 仅传新文件名 `manifest` 导出描述及相应图像，也可单独指定文件。默认拒绝覆盖文件，明确覆盖用 `overwrite=true` |
| `terrain.sculpt`、`terrain.flatten`、`terrain.smooth`、`terrain.paint` | 世界坐标 `x`、`y` 和 `radiusCm` 必填。可选 `strength`、`falloff`。雕刻沿法线偏移，`lower=true` 反向，平整需 `targetCm`。涂绘需 `slot`，为兼容旧脚本默认改逻辑编号。传 `weights=true` 混合视觉权重，可加 `erase=true` 渐擦或 `smooth=true` 平滑。无实际变化的笔刷返回失败 |
| `terrain.vegetation_setup` | 可传有符号 32 位整数 `seed`。用 `defaults=true` 创建场地内嵌库，或传共享植被库相对路径 `library`。已画的类型必须仍能按原标识找到 |
| `terrain.vegetation` | 沿用中心、半径、强度、衰减参数，另传类型标识 `type`，可用 `density` 指定目标密度 0～1。喷刷、`erase=true` 渐擦、`smooth=true` 平滑三选一 |
| `terrain.vegetation_clear` | 传 `type` 移除整个密度层。删除后仍可撤销 |
| `terrain.batch` | `steps` 包含 1～128 个同一资产上的修改，每步使用不含前缀的 `op`。不允许嵌套或包含新建、导出、保存、撤销和查询 |
| `terrain.undo`、`terrain.save` | 撤销或保存当前资产 |

高度图 `height` 支持 16 位灰度 PNG 和小端 R16。R16 可选 `width`、`heightPixels`。用 `minCm`、`maxCm` 指定高程范围，`flipX`、`flipY` 调整朝向。地表编号图 `indices` 使用单通道 8 位 PNG。视觉权重可用 `mask0`、`mask1` 两张 RGBA PNG，或 `mask` 单通道 PNG 配 `channel`（0～7）。`slots` 指定 8 个通道的逻辑地表编号映射，`bake` 控制是否按权重烘焙逻辑地表。

**保留植被**　`describe` 返回 `vegetationLibrary`、`vegetationSeed` 以及 `vegetation` 类型表。使用 `sample` 检查笔触，用 `preview` 检查高程、坡度及地表筛选后的分布。实例统计在画质抽稀和距离裁剪之前。植被库、种子及密度随战术场地保存，地形图像交换清单只包含地形和地表数据。复制场地时记得带上引用的外部库、类型、模型和材质。

## 一次制作示例

先调用 `terrain.create`，参数为 `{"asset":"Terrain/Trial","width":128,"height":64,"cellCm":100}`。将源图放入交换目录。用创建时返回的版本替换示例占位符后调用 `terrain.batch`。

```json
{
  "asset": "Terrain/Trial",
  "revision": "替换为当前版本",
  "steps": [
    {"op":"import","height":"ridge.png","minCm":-100,"maxCm":1800},
    {"op":"render","bChunked":true,"renderScale":2,"detailLimitCm":8},
    {"op":"flatten","x":0,"y":0,"radiusCm":850,"targetCm":50,"strength":1},
    {"op":"paint","x":0,"y":0,"radiusCm":600,"slot":2,"strength":0.6,"weights":true},
    {"op":"vegetation_setup","defaults":true,"seed":731029},
    {"op":"vegetation","type":"Tree","x":1500,"y":1800,"radiusCm":900,"strength":0.8,"density":0.75},
    {"op":"vegetation","type":"Shrub","x":1380,"y":1420,"radiusCm":1100,"strength":0.6}
  ]
}
```

用 `terrain.preview` 检查图像，用 `terrain.sample` 检查原点高度和地表。需要保存时调用 `terrain.save`，传入 `asset` 与最近一次响应里的 `revision`。

## 联调

编辑器启用 MCP 后，在工程根目录执行 `python -X utf8 -B Tools/Tests/CheckTerrainMCP.py`。该[联调脚本](../Tools/Tests/CheckTerrainMCP.py)通过标准输入输出连接适配器，创建唯一试用资产，覆盖版本冲突、事务回滚、预览及图像交换，并在交换目录保留导出结果。默认不保存试用资产。加 `--save` 可持久化，重启后使用 `--asset Terrain/Trial_实际编号` 只读回查。
