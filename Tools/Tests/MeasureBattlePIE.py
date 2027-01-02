"""同关卡单轮回归。在支持 await 的 UE Python 环境或编辑器 MCP 中执行。

    import runpy, unreal as u
    probe = runpy.run_path(u.Paths.convert_relative_path_to_full(
        u.Paths.project_dir() + "Tools/Tests/MeasureBattlePIE.py"))
    await probe["prepare_view"]()
    measure = probe["run"]
    print(await measure("steps", "original", "Base01"))
    print(await measure("csv", "1600", "Opt01"))

先以单人 PIE 进入已就绪的六阵场景，战局暂停，编辑器保持前台且正常逐帧运行。
固定视口与镜头，不要同时录制其他 CSV。视口尺寸与对应基线 JSON 对齐，刚进入 PIE 后仅
执行一次 prepare_view。该函数调整当前视角，后续切换编制时不再滚动镜头。

每次调用都会重开战局。original 使用摆放编制，1600 使用每侧 300、300、200 人，
临时移动 PIE 中的起点。结束后按原位置和原选项重开并暂停，不恢复已推进的战斗。
不改编辑器世界，不保存关卡。每轮 JSON 写到 Saved/TerrainBattlePerf，保留引擎原始 CSV。
四通道兵模按有效单位统计，空槽不计入兵力。steps 额外记录第 65 步后兵模的世界位置和
四元数，顺序与同轮 unit_ids 对应。可传 mesh_prefix 指定兵模前缀，
也可传 None 跳过姿态记录。csv 只支持引擎默认的未压缩输出目录与自动文件名。
"""
import asyncio
import csv
import json
import math
import time
from pathlib import Path

import unreal as u


def _view(game):
    player = u.GameplayStatics.get_player_controller(game, 0)
    camera = u.GameplayStatics.get_player_camera_manager(game, 0)
    # 镜头震动叠加在相机组件上。用焦点和随滚轮缩放的俯角核对玩家视角，保留战斗反馈。
    pos = u.GameplayStatics.get_player_pawn(game, 0).get_actor_location()
    rot = camera.get_camera_rotation()
    return dict(size=list(player.get_viewport_size()), focus_cm=[round(pos.x, 1), round(pos.y, 1)],
                pitch=round(rot.pitch, 2), yaw=round(rot.yaw, 2), fov=camera.get_fov_angle())


async def prepare_view():
    """只用于新开的基准 PIE，保证不同帧率下的缩放和焦点都精确收敛。"""
    game = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world()
    pawn = u.GameplayStatics.get_player_pawn(game, 0) if game else None
    if not pawn or not isinstance(pawn, u.WSFBattlePawn):
        raise RuntimeError("请等待单人 PIE 的战斗相机就绪")
    # 默认插值会在距目标几个浮点单位时停下，各轮残差与帧长相关。
    # 仅在预热时让相机一步到位，采集前恢复原来的缩放、跟随速度。
    speeds = {key: pawn.get_editor_property(key) for key in ("zoom_interp_speed", "focus_interp_speed")}
    try:
        for key in speeds:
            pawn.set_editor_property(key, 10000.0)
        pawn.add_camera_zoom_step(-4.5)
        await asyncio.sleep(.3)
    finally:
        if u.SystemLibrary.is_valid(pawn):
            for key, value in speeds.items():
                pawn.set_editor_property(key, value)
    await asyncio.sleep(2.7)
    return _view(game)


def _batches(game):
    """每轮重开会替换兵群 Actor，取样时重新获取。"""
    crowd = u.GameplayStatics.get_actor_of_class(game, u.WSFBattleCrowdRendererActor)
    if not crowd:
        raise RuntimeError("当前场景没有兵群表现")
    for component in crowd.get_components_by_class(u.InstancedStaticMeshComponent):
        mesh = component.get_editor_property("static_mesh")
        if mesh and component.get_instance_count():
            yield mesh.get_name(), component


def _snapshot(game, prefix=None):
    """在计时窗口外读取一次兵群。只为指定前缀的模型读取世界变换。"""
    roster, groups, seen = [], {}, set()
    for name, c in _batches(game):
        count = c.get_instance_count()
        record_pose = prefix is not None and name.startswith(prefix)
        # 兵群 Actor 上只有顶点动画兵模使用四通道。旗杆、旗面、投射物仍按原组件计数。
        if c.get_editor_property("num_custom_data_floats") != 4:
            if record_pose:
                raise ValueError(f"{name} 缺少四通道兵模数据")
            roster.append((name, count))
            continue
        data = c.get_editor_property("per_instance_sm_custom_data")
        if len(data) != 4 * count:
            raise ValueError(f"{name} 的动画通道数与实例槽位数不符")
        visible = 0
        for i in range(count):
            unit = data[4 * i + 3]
            # 固定槽位的阵亡和迷雾单位均写 -1。单组件也必须核对编号，不能用物理槽位代替。
            if unit == -1:
                continue
            if not math.isfinite(unit) or not 0 <= unit < 2**31 or unit != int(unit) or unit in seen:
                raise ValueError(f"{name} 槽位 {i} 的单位编号无效或重复 {unit}")
            unit = int(unit)
            seen.add(unit)
            visible += 1
            pose = None
            if record_pose:
                tr = c.get_instance_transform(i, world_space=True)
                pose = [*tr.translation.to_tuple(), *tr.rotation.to_tuple()]
            groups.setdefault(name, {})[unit] = pose
        if visible:
            roster.append((name, visible))
    # 组件枚举顺序不稳定。保留旧版逐人姿态文件格式，只按全局编号排序，避免位置排序掩盖错位。
    ids = {name: sorted(batch) for name, batch in groups.items()}
    poses = {name: [groups[name][i] for i in units] for name, units in ids.items()
             if prefix is not None and name.startswith(prefix)}
    return roster, ids, poses


def _forces(game):
    return _snapshot(game)[0]


def _poses(game, prefix, expected=None):
    _, ids, poses = _snapshot(game, prefix)
    if expected is not None and ids != expected:
        raise ValueError("第 65 步可见单位编号或所属兵模与开场不符")
    if not poses:
        raise RuntimeError(f"没有找到兵模前缀 {prefix}")
    return poses


def _summary(samples):
    """与现有回归一致，百分位取向上取整后的秩。"""
    values = sorted(samples)
    if not values or any(not math.isfinite(v) or v < 0 for v in values):
        raise ValueError("采样为空或含无效时间")
    return dict(mean=sum(values) / len(values), peak=values[-1],
                over_30hz=sum(v > 1000 / 30 for v in values),
                **{f"p{p}": values[math.ceil(len(values) * p / 100) - 1] for p in (50, 95, 99)})


async def _steps(battle):
    """仅计一次暂停单步调用，含同步通知。让出给编辑器的时间不计入本步。"""
    battle.set_battle_paused(True)
    samples = []
    for step in range(1, 66):
        start = time.perf_counter()
        ok = battle.step_paused_battle()
        ms = (time.perf_counter() - start) * 1000
        if not ok or not battle.is_battle_paused():
            raise RuntimeError(f"暂停单步在第 {step} 步中断")
        samples.append(ms)
        if step % 10 == 0 or ms > 90:
            await asyncio.sleep(.001)
    return dict(first_step=1, last_step=65, steps=[round(v, 4) for v in samples],
                step_ms=_summary(samples))


def _read_csv(path):
    # UE 在帧表之后重复完整表头，再附加一行元数据。只取帧表，避免把元数据导出到 JSON。
    with path.open(encoding="utf-8-sig", newline="") as stream:
        rows = list(csv.reader(stream))
    if len(rows) < 2 or not rows[-1] or rows[-1][0] != "[HasHeaderRowAtEnd]":
        return None
    header = rows[-2]
    # 过程中首次出现的统计项会被追加到末尾，早期行及首行表头可能更短。
    if rows[0] != header[:len(rows[0])] or len(rows) < 4:
        raise ValueError(f"CSV 表头不一致或无有效帧 {path}")
    frames = rows[1:-2]
    columns = {}
    for key in ("FrameTime", "GameThreadTime", "RenderThreadTime", "RHIThreadTime", "GPUTime"):
        index = header.index(key)
        columns[key] = _summary([float(row[index]) for row in frames])
    return dict(csv=str(path), frames=len(frames), csv_fps=1000 / columns["FrameTime"]["mean"], ms=columns)


async def _capture(game, battle, directory):
    """从开战算墙钟。记录真实窗口时长，不用目标 12 秒倒推帧率。"""
    await asyncio.sleep(1.2)
    if battle.get_effective_battle_time_scale() != 1:
        raise RuntimeError("未以常速进入战斗")
    view = _view(game)
    # CSV 分析器会记住上次 STARTFILE。给本轮指定唯一文件，避免覆盖同名历史记录。
    filename = f"WSF_BATTLE_{time.time_ns()}"
    path = directory / f"{filename}.csv"
    if path.exists():
        raise FileExistsError(path)
    u.SystemLibrary.execute_console_command(game, f"csvprofile STARTFILE={filename}")
    first = u.SystemLibrary.get_frame_count()
    start = time.perf_counter()
    try:
        u.SystemLibrary.execute_console_command(game, "csvprofile start")
        await asyncio.sleep(12)
    finally:
        elapsed = time.perf_counter() - start
        last = u.SystemLibrary.get_frame_count()
        try:
            if path.exists():
                u.SystemLibrary.execute_console_command(game, "csvprofile stop")
        finally:
            u.SystemLibrary.execute_console_command(game, "csvprofile STARTFILE=")
    if not path.exists():
        raise RuntimeError(f"未生成本轮 CSV，请检查是否有其他采集或自定义输出路径 {path}")
    if battle.get_effective_battle_time_scale() != 1 or _view(game) != view:
        raise RuntimeError("采集中战局倍率、镜头或视口发生变化，不能作为同窗对照")
    battle.set_battle_paused(True)
    post, post_ids, _ = _snapshot(game)
    zoom = str(u.GameplayStatics.get_player_pawn(game, 0).get_actor_location())
    # 等待写盘完成，不能在 stop 所在帧直接读取尚未封口的文件。
    for _ in range(50):
        await asyncio.sleep(.1)
        try:
            result = _read_csv(path)
        except PermissionError:
            continue
        if result:
            return dict(camera=view, size=view["size"], zoom=zoom, scale=1, post=post, post_ids=post_ids,
                        warmup_s=1.2, requested_s=12,
                        t=elapsed, start=first, end=last, fps=(last - first) / elapsed, **result)
    raise RuntimeError(f"CSV 未完整写入 {path}")


async def run(mode, preset, label, mesh_prefix="SM_Soldier"):
    """每轮只测 steps 或 csv，必须显式指定编制和不重复的记录名。"""
    if mode not in ("steps", "csv") or preset not in ("original", "1600") or not label.isidentifier():
        raise ValueError("请指定 steps/csv、original/1600 和合法的记录名，例如 Base01")
    saved = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir()))
    directory = saved / "Profiling" / "CSV"
    if mode == "csv":
        if u.SystemLibrary.get_console_variable_int_value("csv.CompressionMode") == 1:
            raise RuntimeError("需使用引擎默认的未压缩 CSV 配置")
        # Windows 下正在写入的引擎 CSV 独占文件，先检查，避免打断已有测量。
        for path in directory.glob("*.csv"):
            try:
                with path.open("rb"):
                    pass
            except PermissionError as exc:
                raise RuntimeError(f"存在仍在写入的 CSV，请先结束采集 {path}") from exc
    game = u.get_editor_subsystem(u.UnrealEditorSubsystem).get_game_world()
    if not game or u.GameplayStatics.is_game_paused(game):
        raise RuntimeError("需要正在运行的单人 PIE，请只暂停战局")
    actors = u.GameplayStatics.get_all_actors_of_class
    scenarios = actors(game, u.WSFBattleScenario)
    if len(scenarios) != 1 or not scenarios[0].is_ready():
        raise RuntimeError("PIE 中需要唯一且已就绪的战斗场景")
    scenario = scenarios[0]
    battle = scenario.get_battle()
    if not battle.is_battle_paused() or battle.is_tactical_aiming_slow_mo():
        raise RuntimeError("请退出技能瞄准并暂停战局，测量会重开当前部署")
    groups = sorted(actors(game, u.WSFSquadSpawner), key=lambda a: a.get_editor_property("squad_number"))
    if len(groups) != 6 or any(a.get_editor_property("squad_number") != i + 1 or
                               a.get_editor_property("right_side") != (i >= 3) for i, a in enumerate(groups)):
        raise RuntimeError("需要左侧 1～3、右侧 4～6 的六阵场景")
    original = scenario.get_editor_property("options").copy()
    speed = battle.get_user_battle_time_scale()
    positions = [a.get_actor_location() for a in groups]
    counts = [300, 300, 200] * 2 if preset == "1600" else [a.get_editor_property("count") for a in groups]
    base = saved / "TerrainBattlePerf" / f"{label}_{sum(counts)}"
    output = Path(f"{base}_{'steps' if mode == 'steps' else 'active'}.json")
    pose_file = Path(f"{base}_poses.json") if mode == "steps" and mesh_prefix is not None else None
    for path in (output, pose_file):
        if path and path.exists():
            raise FileExistsError(f"保留已有记录，请换名称 {path}")
    output.parent.mkdir(parents=True, exist_ok=True)
    options = u.WSFScenarioOptions()
    try:
        if preset == "1600":
            options.set_editor_property("primary_squad_size", counts[0])
            options.set_editor_property("squad_sizes", dict(enumerate(counts[1:], 2)))
            for i, (a, old) in enumerate(zip(groups, positions)):
                x = (-1 if i < 3 else 1) * (1900, 1900, 3850)[i % 3]
                y = (1850, -1850, 0)[i % 3]
                a.set_actor_location(u.Vector(x, y, old.z), False, True)
        if not scenario.restart_scenario(options):
            raise RuntimeError(str(scenario.get_editor_property("last_message")))
        await asyncio.sleep(.3)
        initial, unit_ids, _ = _snapshot(game)
        if any(units[-1] >= sum(counts) for units in unit_ids.values()):
            raise ValueError("开场兵模编号超出六阵编制范围")
        if not battle.is_battle_paused() or not scenario.begin_combat():
            raise RuntimeError("需要重开后暂停布阵且能显式开战的预设")
        if mode == "steps":
            result = await _steps(battle)
            result.update(forces=initial, view=_view(game)["size"])
            if pose_file:
                await asyncio.sleep(.3)
                poses = _poses(game, mesh_prefix, unit_ids)
        else:
            result = await _capture(game, battle, directory)
            for name, units in result.get("post_ids", {}).items():
                if not set(units).issubset(unit_ids.get(name, [])):
                    raise ValueError(f"{name} 在采集结束时出现非开场单位")
            result.update(initial=initial)
    finally:
        if u.SystemLibrary.is_valid(scenario):
            battle.set_battle_paused(True)
            if preset == "1600":
                for a, old in zip(groups, positions):
                    a.set_actor_location(old, False, True)
            if not scenario.restart_scenario(original):
                raise RuntimeError(f"恢复原布阵失败，{scenario.get_editor_property('last_message')}")
            battle.set_battle_paused(True)
            battle.set_battle_time_scale(speed, False)
    if pose_file:
        with pose_file.open("x", encoding="utf-8") as stream:
            json.dump(poses, stream, allow_nan=False)
    with output.open("x", encoding="utf-8") as stream:
        json.dump(dict(mode=mode, preset=preset, counts=counts, unit_ids=unit_ids, **result), stream,
                  ensure_ascii=False, indent=2, allow_nan=False)
    return str(output)
