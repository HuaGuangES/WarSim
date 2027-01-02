"""离线核对两轮同图 PIE 的 264、1600 人记录。只读取 JSON 和原始 CSV。

    python Tools/Tests/CompareBattlePIE.py Before After --before-264-csv a.csv --before-1600-csv b.csv

MeasureBattlePIE 新记录自带 CSV 路径。旧 JSON 缺少视场角和预热时长，通过 CSV
核验相机位置和方向。对比第 65 步的兵模姿态，新记录还核对每个模型的全局单位编号。
常速窗口按各列独立统计，结束时的存活人数受实际步数影响，不作跨轮相等要求。
"""
import argparse
import csv
import json
import math
import re
from statistics import median
from pathlib import Path

DEFAULT = Path(__file__).resolve().parents[2] / "Saved/TerrainBattlePerf"

# 只作瓶颈定位。场景剔除计数覆盖整个视图，也包含旗帜、植被等非士兵实例。
# 两版均有完整列时才比较，避免把没打开 GPU 分项的旧记录误读为零开销。
RENDER_COLUMNS = {
    "GPU/LumenSceneUpdate": "Lumen 场景更新 ms",
    "GPU/ShadowDepths": "投影深度 ms",
    "SceneCulling/NumAddedInstances": "每帧新增实例",
    "SceneCulling/NumRemovedInstances": "每帧移除实例",
    "SceneCulling/NumUpdatedInstances": "每帧更新实例",
}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def metrics(values):
    """毫秒，百分位按最近秩。保留所有尖峰，不对相邻列做逐行相减。"""
    v = sorted(values)
    require(v and all(math.isfinite(x) and x >= 0 for x in v) and v[-1] > 0, "时间样本无效")
    return (sum(v) / len(v), v[math.ceil(.95 * len(v)) - 1], v[math.ceil(.99 * len(v)) - 1],
            v[-1], sum(x > 100 for x in v))


def read_csv(path, active):
    with path.open(encoding="utf-8-sig", newline="") as file:
        rows = list(csv.reader(file))
    require(len(rows) >= 4 and rows[-1][:2] == ["[HasHeaderRowAtEnd]", "1"], f"{path} 缺少完整末尾表头")
    header, frames = rows[-2], rows[1:-2]
    # 统计项可能在录制中途才注册，初始表头仅包含最终表头的前几列。
    require(rows[0] == header[:len(rows[0])], f"{path} 首尾列顺序不同")
    n = len(frames)
    require(n == active["end"] - active["start"] == active.get("frames", n), f"{path} 帧数与引擎窗口不同")
    elapsed = active["t"]
    require(active.get("warmup_s", 1.2) == 1.2 and active.get("requested_s", 12) == 12
            and math.isfinite(elapsed) and elapsed >= 12 and math.isclose(active["fps"], n / elapsed),
            f"{path} 窗口长度或 FPS 不符")
    stats = {}
    for key in ("FrameTime", "GameThreadTime", "GPUTime"):
        index = header.index(key)
        stats[key] = metrics([float(row[index]) for row in frames])
    # 首尾受帧边界影响，允许一个最慢帧的偏差；同时核对引擎记录的停止事件，防止误配同帧数 CSV。
    mean, _, _, peak, _ = stats["FrameTime"]
    stop = re.search(r"csvprofile stop##([0-9.]+)", frames[-1][header.index("EVENTS")], re.I)
    # 请求录制后的下一帧才启用统计，慢帧时停止事件的相对时钟可落后第一帧。
    # 仍独立核对帧数、帧时总和与实测墙钟长度，不能只按命令文本配对。
    first_seconds = float(frames[0][header.index("FrameTime")]) / 1000
    require(stop and -.02 <= elapsed - float(stop[1]) <= max(.1, first_seconds + .02)
            and abs(mean * n - elapsed * 1000) <= peak + 20
            and elapsed <= 12 + peak / 1000 + .1,
            f"{path} CSV 时长与 JSON 不符")
    require(math.isclose(active.get("csv_fps", 1000 / mean), 1000 / mean), f"{path} 帧时间汇总不符")
    # 即便焦点不变，滚轮缩放仍会改变相机臂长和俯角。核对真实渲染视图的全部采样帧。
    indices = [header.index(f"View/{column}{axis}") for column in ("Pos", "Forward", "Up") for axis in "XYZ"]
    views = {tuple(float(row[i]) for i in indices) for row in frames}
    require(len(views) == 1, f"{path} 采集中镜头移动，无法进行固定视角对照")
    # Windows 的 UE 逐帧计数器以 MiB 为单位，分别取自进程提交量和工作集。
    # 两者包含编辑器、资源与渲染器，不能直接解释为某个子系统的内存。
    memory = {}
    for name in ("VirtualUsedMB", "PhysicalUsedMB"):
        if name not in header:
            continue
        index = header.index(name)
        series = [float(row[index]) for row in frames]
        require(all(math.isfinite(v) and v >= 0 for v in series), f"{path} 内存样本无效")
        if min(series) > 0:
            memory[name] = (median(series), max(series))
    render = {}
    for key in RENDER_COLUMNS:
        if key not in header:
            continue
        index = header.index(key)
        if any(index >= len(row) or not row[index] for row in frames):
            continue
        series = sorted(float(row[index]) for row in frames)
        require(all(math.isfinite(v) and v >= 0 for v in series), f"{path} 的 {key} 样本无效")
        render[key] = median(series), series[math.ceil(.95 * n) - 1]
    return stats, views.pop(), memory, render


def check_ids(tag, ids, roster, size, initial=None):
    """开场核对全员。常速窗口结束时允许减员、整批为空，但每人仍应属于原模型。"""
    require(isinstance(ids, dict), f"{tag} 缺少兵模编号表")
    seen = set()
    for name, units in ids.items():
        require(units and all(type(i) is int and 0 <= i < size for i in units)
                and units == sorted(set(units)) and seen.isdisjoint(units),
                f"{tag} {name} 单位编号越界、重复或顺序异常")
        seen.update(units)
        if initial is not None:
            require(set(units).issubset(initial.get(name, [])), f"{tag} {name} 出现非开场单位")
    if initial is None:
        require(len(seen) == size, f"{tag} 单位编号未覆盖全部兵力")
    for name in (initial if initial is not None else ids):
        total = sum(count for mesh, count in roster if mesh == name)
        require(total == len(ids.get(name, [])), f"{tag} {name} 可见兵力与编号数不符")


def read_round(folder, label, size, override=None):
    def load(kind):
        return json.loads((folder / f"{label}_{size}_{kind}.json").read_text(encoding="utf-8-sig"))

    steps, poses, active = load("steps"), load("poses"), load("active")
    tag = f"{label} {size} 人"
    require(len(steps["steps"]) == 65 and steps.get("first_step", 1) == 1 and steps.get("last_step", 65) == 65,
            f"{tag} 必须覆盖第 1～65 步")
    roster = sorted(steps["forces"])
    require(roster == sorted(active["initial"]), f"{tag} 固定步和真实运行的开场名单不同")
    counts = steps.get("counts")
    if counts is not None:
        require(counts == active["counts"] and len(counts) == 6 and sum(counts) == size, f"{tag} 六阵编制不符")
    ids = steps.get("unit_ids")
    if "unit_ids" in steps or "unit_ids" in active or "post_ids" in active:
        require(ids == active["unit_ids"] and isinstance(ids, dict) and ids.keys() == poses.keys(),
                f"{tag} 固定步、姿态和常速开场的兵模或编号不同")
        check_ids(tag, ids, roster, size)
        check_ids(f"{tag} 窗口结束", active["post_ids"], active["post"], size, ids)
    require(sum(len(batch) for batch in poses.values()) == size, f"{tag} 第 65 步姿态数量不符")
    for name, batch in poses.items():
        require(sum(count for mesh, count in roster if mesh == name) == len(batch), f"{tag} {name} 人数不符")
        for i, pose in enumerate(batch):
            require(len(pose) == 7 and all(map(math.isfinite, pose))
                    and abs(sum(q * q for q in pose[3:]) - 1) < .0001, f"{tag} {name}[{i}] 位置或四元数无效")
    require(active["scale"] == 1 and steps["view"] == active["size"] and len(active["size"]) == 2
            and min(active["size"]) > 0, f"{tag} 视口或战斗倍率不符")
    # 旧版 zoom 是 UE Vector 的打印文本，实例地址在重启时会变化。
    xyz = [float(x) for x in re.findall(r"[xyz]:\s*([-+.eE0-9]+)", active["zoom"])]
    require(len(xyz) == 3 and all(map(math.isfinite, xyz)), f"{tag} 缺少镜头焦点")
    camera = active.get("camera")
    if camera:
        require(camera["size"] == active["size"] and camera["focus_cm"] == [round(v, 1) for v in xyz[:2]],
                f"{tag} 镜头焦点或视口不一致")
    require(override or active.get("csv"), f"{tag} 缺少 CSV 路径，请用 --before-{size}-csv 指定")
    path = Path(override or active["csv"]).resolve(strict=True)
    stats, render_view, memory, render = read_csv(path, active)
    stats["固定步"] = metrics(steps["steps"])
    return dict(path=path, camera=camera, view=active["size"], xyz=xyz, render_view=render_view, poses=poses, roster=roster,
                counts=counts, ids=ids, fps=active["fps"], n=active["end"] - active["start"], stats=stats, memory=memory,
                render=render)


def compare(size, a, b, limit):
    require(a["path"] != b["path"], f"{size} 人前后复用了同一份 CSV")
    # 同一版的固定步和常速开场仍逐组件比较。跨版本允许兵模分批变化，
    # read_round 已按模型校验姿态人数，下面仍逐人比较，其他实例保留原有分组检查。
    def other_batches(record):
        return [(name, count) for name, count in record["roster"] if name not in record["poses"]]

    require(other_batches(a) == other_batches(b), f"{size} 人非兵模批次不同")
    for key in ("view", "xyz", "render_view"):
        require(a[key] == b[key], f"{size} 人 {key} 不同，{a[key]} / {b[key]}")
    for key in ("camera", "counts"):
        if a[key] is not None and b[key] is not None:
            require(a[key] == b[key], f"{size} 人 {key} 不同，{a[key]} / {b[key]}")
    require(a["poses"].keys() == b["poses"].keys(), f"{size} 人兵模分组不同")
    if a["ids"] is not None and b["ids"] is not None:
        require(a["ids"] == b["ids"], f"{size} 人各兵模的单位编号不同")
    for name, batch in a["poses"].items():
        other = b["poses"][name]
        require(len(batch) == len(other), f"{name} 人数变化")
        for i, (old, new) in enumerate(zip(batch, other)):
            if old != new:
                ids = a["ids"] or b["ids"]
                who = f"单位 {ids[name][i]}" if ids else f"第 {i + 1} 人"
                raise ValueError(f"{size} 人第 65 步 {name} {who} 位置或朝向不同，{old} / {new}")
    print(f"\n{size} 人 | 名单与第 65 步逐人姿态一致 | 视口 {a['view']} | 焦点 {a['xyz']}")
    if not a["camera"] or not b["camera"]:
        print("逐帧相机位置、朝向一致。旧记录未单独记录视场角。")
    print(f"帧数 {a['n']} → {b['n']} | 墙钟 FPS {a['fps']:.2f} → {b['fps']:.2f}")
    for key, label in (("VirtualUsedMB", "进程提交量"), ("PhysicalUsedMB", "进程工作集")):
        if key in a["memory"] and key in b["memory"]:
            old, new = a["memory"][key], b["memory"][key]
            print(f"{label} MiB | 中位数 {old[0]:.1f} → {new[0]:.1f} | 窗口峰值 {old[1]:.1f} → {new[1]:.1f}")
        else:
            print(f"{label} 缺少完整计数，不比较此项")
    for key, label in RENDER_COLUMNS.items():
        if key in a["render"] and key in b["render"]:
            old, new = a["render"][key], b["render"][key]
            print(f"{label} | 中位数 {old[0]:.2f} → {new[0]:.2f} | P95 {old[1]:.2f} → {new[1]:.2f}")
    print("毫秒 | 均值 | P95 | P99 | 峰值 | 超过 100 ms 次数")
    failed = []
    if limit is not None and b["fps"] < a["fps"] * (1 - limit / 100):
        failed.append("FPS")
    for name, old in a["stats"].items():
        new = b["stats"][name]
        pairs = [f"{x:.3f} → {y:.3f}" for x, y in zip(old[:4], new[:4])]
        print(" | ".join([name, *pairs, f"{old[4]} → {new[4]}"]))
        if limit is not None:
            for i, metric in ((1, "P95"), (2, "P99")):
                if new[i] > old[i] * (1 + limit / 100):
                    failed.append(f"{name} {metric}")
    return [f"{size} 人 {key}" for key in failed]


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("before", help="基线记录名前缀")
    cli.add_argument("after", help="复测记录名前缀")
    cli.add_argument("--folder", type=Path, default=DEFAULT, help="JSON 目录，默认 Saved/TerrainBattlePerf")
    cli.add_argument("--baseline", type=Path, help="基线 JSON 单独存放时指定其目录")
    for size in (264, 1600):
        cli.add_argument(f"--before-{size}-csv", type=Path, help=f"覆盖旧基线 {size} 人 CSV 路径")
    cli.add_argument("--max-regression-pct", type=float, help="允许 FPS 下降、各项 P95/P99 增长的百分比，默认仅报告")
    args = cli.parse_args()
    limit = args.max_regression_pct
    if limit is not None and not 0 <= limit < 100:
        cli.error("百分比必须在 0 至 100 之间，不含 100")
    failed = []
    for size in (264, 1600):
        a = read_round(args.baseline or args.folder, args.before, size, getattr(args, f"before_{size}_csv"))
        b = read_round(args.folder, args.after, size)
        failed.extend(compare(size, a, b, limit))
    if failed:
        cli.error(f"回退超过 {limit:g}% 的项目有 {', '.join(failed)}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, IndexError, KeyError, TypeError) as error:
        raise SystemExit(f"记录校验失败，{error}")
