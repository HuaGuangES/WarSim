"""分析 -WSFStudy 导出的 Engagement_*.csv，直接运行时读取 Saved/Trace1220/P0。

军令在快照后才产生新的仿真步，帧 f 的命令对应 [f+1, 下一条命令帧]。
全局和基准末次近战后两类行仅供对照，不能与军令段相加。各状态可同时成立。
近战机会来自快照几何与就绪估计，直线净空不保证能穿过人群，远射不推算弹道。
"""

import argparse
import csv
import re
from bisect import bisect_left
from collections import Counter, defaultdict
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "Plugins/WarSimFramework/Source/WSFSandbox/Private/Tests/WSFMarchTacticsTest.cpp"
GEOMETRY = "可见 直线净空 可触及 可触及未入角 入角 入角有替代 估计就绪 就绪未出手 无可见敌人 未发现直达接触位".split()
EXTRA = "宏观驻守 纪律衰减 纪律拦停".split()
COUNTS = GEOMETRY + (
    "近战出手 远射发射 军令接管 硬直 冷却未出手 准备 驻足未出手 归队 受压 "
    "受限 受限且近乎静止 停滞 停滞第15帧起 无正向进展 换靶 折返"
).split() + EXTRA


def order_frames(source):
    """从同一复演用例的输入数组和对照调用取得各局终帧与军令帧。"""
    text = source.read_text(encoding="utf-8-sig")
    result = {}
    for name in ("HandoffOrders", "PressureOrders"):
        body = re.search(rf"\b{name}\s*\[\]\s*=\s*\{{(.*?)\}};", text, re.S)
        test = re.search(rf"\bOrders\s*=\s*{name};.*?CompareDecisions\([^;]*?Orders,\s*\d+,\s*(\d+)\)", text, re.S)
        if not body or not test:
            raise ValueError(f"未找到 {name} 对应的输入或终帧")
        frames = list(map(int, re.findall(r"\{\s*(\d+)\s*,\s*\{", body[1])))
        end = int(test[1])
        if not frames or sorted(set(frames)) != frames or frames[-1] >= end:
            raise ValueError(f"{name} 军令帧无效")
        result[end] = frames + [end]
    return result


def observe(r):
    """冷却在出手后也会大于零，单列未出手帧。受限且近乎静止不等同于完全封路。"""
    hit, shot = int(r["hit"]), int(r["shot"])
    idle = not (hit or shot)
    reach, arc, ready = (int(r[k]) for k in ("reach", "arc", "ready"))
    limit, stall, dry = (int(r[k]) for k in ("limited", "stall", "dry"))
    return (
        int(r["seen"]), int(r["clear"]), reach, reach and not arc, arc, int(r["alternate"]),
        ready, ready and not hit, not int(r["seen"]), int(r["seen"]) and not int(r["clear"]),
        hit, shot, int(r["order"]), int(r["stagger"]),
        idle and float(r["cooldown"]) > 0, int(r["prepare"]) > 0, idle and r["move"] == "2",
        int(r["regroup"]), int(r["pressure"]), limit, limit and int(r["still"]),
        stall > 0, stall >= 15, dry > 0, int(r["switch"]), int(r["reverse"]),
        int(r.get("hold", 0)), limit and r.get("stopped") == "0", int(r.get("stopped", 0)),
    )


def summarize(path, boundaries, base, last_hit, is_base):
    end = boundaries[-1]
    # 先汇总个人，最后合并军团。各段最长连续无进展只计入落在段内的帧。
    stats = defaultdict(Counter)
    worst = defaultdict(lambda: (0, 0, 0))
    melee = set()
    first = None
    previous = None
    with path.open(encoding="utf-8-sig", newline="") as fp:
        reader = csv.reader(fp)
        header = next(reader)
        if header[-3:] != ["reform", "cover", "support"]:
            raise ValueError(f"{path} 末三列不是机制计数")
        for row in reader:
            r = dict(zip(header, row, strict=True))
            frame, squad, member, unit = (int(r[k]) for k in ("frame", "squad", "member", "index"))
            key = frame, squad, member
            if previous is not None and key <= previous:
                raise ValueError(f"{path} 重复或乱序样本 {key}")
            previous = key
            # 导出顺序稳定，按键对齐，机制本身的累计计数不作为行为分歧。
            if is_base:
                base[key] = row[3:-3]
            else:
                original = base.pop(key, None)
                if first is None and original != row[3:-3]:
                    fields = [k for k, a, b in zip(header[3:-3], original or [], row[3:-3]) if a != b]
                    first = (*key, "|".join(fields) or "新增成员")
            i = bisect_left(boundaries, frame)
            start = boundaries[i-1] + 1 if i else 0
            spans = [("全局", 0, end), ("军令", start, boundaries[i])]
            if frame >= last_hit + 1:
                spans.append(("基准末次近战后", last_hit + 1, end))
            if r["seen"] == "1" or r["hit"] == "1":
                melee.add(squad)
            counts = dict(zip(COUNTS, observe(r), strict=True))
            for span in spans:
                group = span, squad, member, unit
                stats[group]["样本"] += 1
                stats[group].update(counts)
                dry = min(int(r["dry"]), frame - span[1] + 1)
                if dry > worst[group][0]:
                    worst[group] = dry, frame, unit
    if previous is None or previous[0] != end:
        raise ValueError(f"{path} 未读到终帧 {end}")
    if not is_base and base and (not first or min(base) < first[:3]):
        first = (*min(base), "缺失成员")
    for (span, squad, member, unit), counts in list(stats.items()):
        parent = span, squad, -1, -1
        stats[parent].update(counts)
        value = worst[span, squad, member, unit]
        if value[0] > worst[parent][0]:
            worst[parent] = value
    return stats, worst, melee, first, row[-3:], "stopped" in header


def analyze(folder, source):
    for end, boundaries in order_frames(source).items():
        prefix = f"Engagement_{end}_"
        baseline = folder / f"{prefix}Base.csv"
        with baseline.open(encoding="utf-8-sig", newline="") as fp:
            last_hit = max((int(r["frame"]) for r in csv.DictReader(fp) if r["hit"] == "1"), default=end)
        base = {}
        paths = sorted(folder.glob(prefix + "*.csv"), key=lambda p: (p != baseline, p.name))
        for path in paths:
            label = path.stem.removeprefix(prefix)
            stats, worst, melee, first, triggers, has_stops = summarize(
                path, boundaries, base if path == baseline else base.copy(), last_hit, path == baseline)
            print(end, label, "再推进/掩护/分援", *triggers, "首次分歧(帧/军团/成员/字段)", first or "-")
            for key in sorted(stats, key=lambda k: (k[0][1], -k[0][2], k[0][0], *k[1:])):
                span, squad, member, unit = key
                data = stats[key]
                # 此导出未记录弹道机会。没有任何近战证据的军团留空，不把未知记成零。
                counts = ["" if (squad not in melee and k in GEOMETRY) or (not has_stops and k in EXTRA)
                          else data[k] for k in COUNTS]
                peak, frame, who = worst[key]
                yield (end, label, *span, squad, member if member >= 0 else "合计", unit if unit >= 0 else "",
                       data["样本"], *counts, peak, frame if peak else "", who if peak else "",
                       *(first or ("",) * 4))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, default=ROOT / "Saved/Trace1220/P0", help="逐帧文件夹")
    parser.add_argument("--output", type=Path, help="输出 CSV，默认在输入目录写入 Segments.csv")
    parser.add_argument("--orders", type=Path, default=SOURCE, help="复演输入所在的 C++ 文件")
    args = parser.parse_args()
    rows = list(analyze(args.input, args.orders))
    with (args.output or args.input / "Segments.csv").open("w", encoding="utf-8-sig", newline="") as fp:
        writer = csv.writer(fp)
        writer.writerow(["局终帧", "对照", "区间", "首帧", "末帧", "军团", "成员", "单位", "样本人帧",
                         *COUNTS, "最长无正向进展", "结束帧", "对应单位",
                         "全局首次分歧帧", "分歧军团", "分歧成员", "分歧字段"])
        writer.writerows(rows)
