"""读取 T10 专项或全量自动化日志，核验采样后输出可直接放入报告的 Markdown 或原始 JSON。"""
import argparse
import json
import math
import re
from pathlib import Path

from AutomationLog import read_log

TEST = "WarSim.Performance.TerrainScale"
SIDES = {256, 512, 1024}
WINDOWS = ("Far", "Near", "Foliage", "Battle")
FIELDS = {
    "Run": "rhi rss available commitFree minFree",
    "Field": "cells bytes buildMs rays traceMs",
    "Flow": "coldMs reuseMs outputBytes",
    "Hydro": "wet substeps medianMs maxMs bytes",
    "Plants": "maskBytes grass fullMs tileCount tileMs grassBytes",
    "Base": "buildMs chunks vertices triangles",
    "Detail": "zoomMs panMs patch50 patchMax vertices triangles",
    "Instances": "buildMs patchMs before after components meshes",
    "Sim": "units trunks dynamic initMs viewMs firstMs warm steps step50 step95 stepMax slow flowUpdates flowMs sync50 rss",
    **{name: "width height visible plantParts frames wall50 wall95 gpuFrames gpu50 gpu95 disjoint rss" for name in WINDOWS},
}


def parse_samples(text):
    """只读控制器汇总，防止工作线程镜像造成双计。"""
    result = {}
    for side, phase, values in re.findall(r"LogAutomationController: T10\|(\d+)\|(\w+)\|([^\r\n]*)", text):
        side = int(side)
        rows = result.setdefault(side, {})
        if side not in SIDES or phase not in FIELDS or phase in rows:
            raise ValueError(f"{side} 档的 {phase} 未知或重复")
        row = rows[phase] = {}
        for pair in values.split():
            key, raw = pair.split("=", 1)
            if key in row:
                raise ValueError(f"{side} {phase} 的 {key} 重复")
            if key == "rhi":
                row[key] = raw
            else:
                value = int(raw) if re.fullmatch(r"-?\d+", raw) else float(raw)
                if not math.isfinite(value):
                    raise ValueError(f"{side} {phase} 的 {key} 非有限值")
                row[key] = value
        diff = set(FIELDS[phase].split()) ^ row.keys()
        if diff:
            raise ValueError(f"{side} {phase} 指标结构不一致 {sorted(diff)}")
    if not result:
        raise ValueError("没有 T10 控制器采样")
    for side, rows in result.items():
        validate(side, rows)
    return result


def validate(n, rows):
    expected = FIELDS.keys() if n == 256 else FIELDS.keys() - {"Battle"}
    if expected != rows.keys():
        raise ValueError(f"{n} 档阶段有缺失或多余 {sorted(expected ^ rows.keys())}")
    field, base, detail, plants, instances, sim = (
        rows[phase] for phase in ("Field", "Base", "Detail", "Plants", "Instances", "Sim"))
    if not (field["cells"] == n*n and field["bytes"] >= n*n*8 and field["rays"] == 256
            and base["chunks"] == (n // 64)**2 and base["triangles"] == 2*(n+1)**2
            and base["triangles"] < detail["triangles"] <= 3_000_000
            and 0 < plants["tileCount"] <= plants["grass"] and plants["maskBytes"] >= 3*n*n
            and 0 < instances["before"] <= instances["after"] and instances["meshes"] > 0
            and rows["Hydro"]["wet"] > n*n // 16):
        raise ValueError(f"{n} 档数据规模或负载异常")
    if not (sim["units"] == 1000 and sim["trunks"] == 16 and sim["warm"] == 12
            and sim["steps"] in ((90, 2700 - 12) if n == 256 else (30,)) and sim["dynamic"] == int(n == 256)
            and 0 <= sim["slow"] <= sim["steps"] and 0 < sim["step50"] <= sim["step95"] <= sim["stepMax"]
            and (sim["sync50"] > 0 if n == 256 else sim["sync50"] == sim["viewMs"] == -1)):
        raise ValueError(f"{n} 档千人场景信息不完整")
    if sim["flowUpdates"] <= 0:
        raise ValueError(f"{n} 档预热后没有流场更新")
    for phase in WINDOWS:
        if phase not in rows:
            continue
        r = rows[phase]
        if not (r["width"] > 0 and r["height"] > 0 and r["frames"] >= 36 and r["visible"] > 0
                and 0 < r["wall50"] <= r["wall95"]):
            raise ValueError(f"{n} 档 {phase} 帧采样无效")
        if phase in ("Foliage", "Battle") and r["plantParts"] <= 0:
            raise ValueError(f"{n} 档 {phase} 未渲染植被组件")
        if phase == "Battle" and r["frames"] != sim["steps"]:
            raise ValueError(f"{n} 档战斗窗口帧数与逻辑步数不一致")
        # GPU 历史由 RHI 异步提交，样本数可以和墙钟帧数相差一帧或更多。
        if not (r["gpuFrames"] > 0 and 0 < r["gpu50"] <= r["gpu95"]):
            raise ValueError(f"{n} 档 {phase} 缺少有效 GPU 样本")


def load_runs(paths, all_sizes=False, require_d3d12=False):
    sizes = {}
    sessions = set()
    for path in paths:
        lines = path.read_text(encoding="utf-8-sig", errors="replace")
        suites = re.findall(r"Found \d+ automation tests based on '([^']+)'", lines)
        if len(suites) != 1:
            raise ValueError(f"{path} 应为独立专项或全量日志")
        text, tests, session = read_log(path, suites[0])
        if TEST not in tests or session in sessions:
            raise ValueError(f"{path} 缺少专项或重复使用测试会话")
        sessions.add(session)
        for n, rows in parse_samples(text).items():
            if n in sizes:
                raise ValueError(f"{n} 档重复，请分开读取不同轮次")
            if require_d3d12 and rows["Run"]["rhi"] != "D3D12":
                raise ValueError(f"{n} 档没有使用 D3D12")
            sizes[n] = rows
    if all_sizes and sizes.keys() != SIDES:
        raise ValueError(f"缺少尺寸 {sorted(SIDES - sizes.keys())}")
    return dict(sorted(sizes.items()))


def table(headers, values):
    print("| " + " | ".join(headers) + " |")
    print("|" + "---|" * len(headers))
    for row in values:
        print("| " + " | ".join(str(value) for value in row) + " |")
    print()


def report(sizes):
    def mib(value):
        return f"{value / 1048576:.2f}"

    def ms(value):
        return f"{value:.3f}" if value >= 0 else "NA"

    def metrics(record, keys):
        return [ms(record[key]) for key in keys.split()]

    print("### 地形规模与生成\n")
    print("内存为数组实际分配的 MiB。时间单位均为毫秒。流场只统计积分和方向数组，水文包含水深、单元状态和差分缓冲。\n")
    table(("边长", "格子", "密度图", "流场输出", "水文", "建图", "256 射线", "初建流场", "换目标", "水文单步 P50"),
          ((n, mib(r["Field"]["bytes"]), mib(r["Plants"]["maskBytes"]), mib(r["Flow"]["outputBytes"]),
            mib(r["Hydro"]["bytes"]), *metrics(r["Field"], "buildMs traceMs"), *metrics(r["Flow"], "coldMs reuseMs"),
            ms(r["Hydro"]["medianMs"])) for n, r in sizes.items()))
    print("下表测量游戏线程调用耗时。分块显示为远景 1×、近景 2×，局部刷新为 9×9 格。\n")
    table(("边长", "分块", "远景三角形", "近景三角形", "提交整图", "拉近", "平移", "局部 P50", "局部峰值"),
          ((n, r["Base"]["chunks"], r["Base"]["triangles"], r["Detail"]["triangles"], ms(r["Base"]["buildMs"]),
            *metrics(r["Detail"], "zoomMs panMs patch50 patchMax")) for n, r in sizes.items()))
    print("草层分布使用相同种子，局部生成固定为 64×64 格。实例统计含草、灌木和树，计入视距裁剪前的数量。\n")
    table(("边长", "草层株数", "整图分布", "单块分布", "三类总株数", "组件", "提交三层", "局部提交"),
          ((n, r["Plants"]["grass"], *metrics(r["Plants"], "fullMs tileMs"), r["Instances"]["after"],
            r["Instances"]["components"], *metrics(r["Instances"], "buildMs patchMs")) for n, r in sizes.items()))

    print("### 实际视口\n")
    print("各窗口先预热 12 帧。墙钟与 GPU 分别为引擎帧间隔和 RHI 整帧记录，均含场景外开销。"
          "两组计时各自采样，存在流水线延迟。工作集为窗口末整个进程的物理内存 MiB。\n")
    labels = {"Far": "远景", "Near": "近景", "Foliage": "同镜头植被", "Battle": "动态千人战"}
    windows = []
    for n, rows in sizes.items():
        for phase in WINDOWS:
            if phase not in rows:
                continue
            w = rows[phase]
            windows.append((n, labels[phase], rows["Run"]["rhi"], f"{w['width']}×{w['height']}", w["visible"],
                            w["plantParts"], w["frames"], *metrics(w, "wall50 wall95"), w["gpuFrames"],
                            *metrics(w, "gpu50 gpu95"), w["disjoint"], mib(w["rss"])))
    table(("边长", "场景", "RHI", "视口", "渲染块", "植被组件", "帧数", "墙钟 P50", "墙钟 P95", "GPU 帧数",
           "GPU P50", "GPU P95", "GPU 历史间断", "工作集"), windows)

    print("### 千人战逻辑步\n")
    print("每边各五队，16 个实体树干。首次逻辑步单列，预热 12 步后统计 30 Hz 固定步。"
          "256 档同步真实地形和兵群，大图在释放静态预览后单测逻辑。流场累计可能包含并行任务等待。\n")
    table(("边长", "战局装配", "表现装配", "首步", "样本", "步 P50", "步 P95", "峰值", "超过 33.33 ms", "流场方向", "流场累计", "同步 P50"),
          ((n, *metrics(s, "initMs viewMs firstMs"), s["steps"], *metrics(s, "step50 step95 stepMax"), s["slow"],
            s["flowUpdates"], *metrics(s, "flowMs sync50")) for n, s in ((n, r["Sim"]) for n, r in sizes.items())))


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("logs", type=Path, nargs="+", help="完整日志，可合并多次 -WSFTerrainScaleOnly 的不同档位")
    cli.add_argument("--all", action="store_true", help="核对齐全的 256、512、1024 档")
    cli.add_argument("--d3d12", action="store_true", help="核对三维后端为 D3D12")
    cli.add_argument("--soak", action="store_true", help="要求 256 档实际推进完整的 2700 个逻辑步（含预热）")
    cli.add_argument("--json", action="store_true", help="输出全部采样指标的 JSON")
    args = cli.parse_args()
    try:
        runs = load_runs(args.logs, args.all, args.d3d12)
        if args.soak and (256 not in runs or runs[256]["Sim"]["steps"] + runs[256]["Sim"]["warm"] != 2700):
            raise ValueError("缺少 256² 千人地形持续 90 仿真秒的完整测试")
    except (OSError, ValueError) as exc:
        cli.error(str(exc))
    if args.json:
        print(json.dumps(runs, ensure_ascii=False, indent=2))
    else:
        report(runs)
