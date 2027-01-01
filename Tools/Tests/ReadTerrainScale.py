"""核验 T10 地形规模、T15 换档、T16 渲染、T17 顶点工厂与 T18 千人战混合地表采样。"""
import argparse
import json
import math
import re
import sys
from contextlib import redirect_stdout
from pathlib import Path

from AutomationLog import read_log

TEST = "WarSim.Performance.TerrainScale"
SIDES = {256, 512, 1024}
WINDOWS = ("Far", "Sweep", "Near", "Foliage", "Battle")
PROBES = ("Fixed", "Threshold", "Pullback", "Teleport")
GPU_PROBES = ("Projected", "Pan", "Patch")
GPU_CONTROLS = ("NearHidden", "NearRestored")
WORK = ("apply", "upload", "ray", "gather")
MEMORY = ("vertexBytes", "indexBytes", "heightBytes", "colorBytes", "rayBytes")
PASS_FIELDS = {"basePassFrames", "basePass50", "basePass95"}
RT_FIELDS = ({f"{work}{suffix}" for work in WORK for suffix in ("Calls", "Ms", "95")}
             | set(MEMORY) | PASS_FIELDS | {"frames", "peakBytes"})
LABELS = {"Far": "远景", "Sweep": "变焦与平移", "Near": "近景", "Foliage": "同镜头植被", "Battle": "动态千人战",
          "Fixed": "固定", "Threshold": "阈值往返", "Pullback": "拉远", "Teleport": "瞬移",
          "Projected": "实际投影高速", "Pan": "常速横移", "Patch": "局部形变",
          "NearHidden": "近景隐藏地面", "NearRestored": "近景恢复地面"}
VIEW_FIELDS = "width height visible plantParts frames wall50 wall95 gpuFrames gpu50 gpu95 disjoint rss"
VIEW_EXTENDED = "wall99 wallMax gpu99 gpuMax triangles seenTriangles baseTriangles waterTriangles"
LOD_COUNTERS = ("frames minFaces maxFaces budget overBudget rejects maxOverTarget rebuilds peakRebuilds "
                "switches switchFrames peakSwitch maxDelta focusSwitches chatter").split()
LOD_FIELDS = set(LOD_COUNTERS) | set(("cpu50 cpu95 cpu99 cpuMax build95 build99 buildMax "
                                     "submit95 submit99 submitMax jumpCm focal halfDiagonal").split())
RENDER_COUNTERS = set(("frames gpu chunks screen frustum95 frustumMax peakOutside peakDeferred peakPredicted "
                       "topology changedFrames peakTopology seams morph proxies peakProxies heightBytes peakHeightBytes "
                       "attributeBytes peakAttributeBytes dispatches").split())
RENDER_CPU = set("frames cpu50 cpu95 cpu99 cpuMax minFaces maxFaces switches focal stepCm patchErrorCm".split())
FACE_BUDGET = 3_000_000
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
    "Motion": "frames cpu50 cpu95 cpu99 cpuMax minFaces maxFaces changes changed peakChanged",
    "Dynamic": "dryMs collisionMs wetMs baseTriangles dryWater wetWater rss",
    **{name: VIEW_FIELDS for name in WINDOWS},
}
EXTENDED = {
    "Detail": "tileMax",
    "Sim": "step99",
    **{name: VIEW_EXTENDED for name in WINDOWS},
}


def parse_samples(text, require_t15=False, require_t16=False, require_t17=False):
    """只读控制器汇总，防止工作线程镜像造成双计。"""
    result, probes, render, metrics, surfaces = {}, {}, {}, {}, {}
    versions = {"T10": result, "T15": probes, "T16": render, "T17": metrics, "T18": surfaces}
    for version, side, phase, values in re.findall(r"LogAutomationController: (T10|T15|T16|T17|T18)\|(\d+)\|(\w+)\|([^\r\n]*)", text):
        side = int(side)
        rows = versions[version].setdefault(side, {})
        if side not in SIDES or (version == "T10" and phase not in FIELDS) or phase in rows:
            raise ValueError(f"{version} {side} 档的 {phase} 未知或重复")
        row = rows[phase] = {}
        for pair in values.split():
            key, raw = pair.split("=", 1)
            if key in row:
                raise ValueError(f"{side} {phase} 的 {key} 重复")
            if key == "rhi" and version == "T10":
                row[key] = raw
            else:
                value = int(raw) if re.fullmatch(r"-?\d+", raw) else float(raw)
                if not math.isfinite(value):
                    raise ValueError(f"{side} {phase} 的 {key} 非有限值")
                row[key] = value
    if not result:
        raise ValueError("没有 T10 控制器采样")
    if surfaces and surfaces.keys() != result.keys():
        raise ValueError(f"T18 千人战与 T10 规模档位不配套 {sorted(surfaces.keys() ^ result.keys())}")
    if (require_t17 or metrics) and metrics.keys() != result.keys():
        raise ValueError(f"T17 渲染线程与显存采样缺失或尺寸不配套 {sorted(metrics.keys() ^ result.keys())}")
    require_t16 = require_t16 or bool(metrics)
    if (require_t15 or probes or require_t16 or render) and probes.keys() != result.keys():
        raise ValueError(f"T15 换档指标与 T10 规模档位不配套 {sorted(probes.keys() ^ result.keys())}")
    if (require_t16 or render) and render.keys() != result.keys():
        raise ValueError(f"T16 渲染指标与 T10 规模档位不配套 {sorted(render.keys() ^ result.keys())}")
    for side, rows in result.items():
        validate(side, rows)
        if surfaces:
            if set(surfaces[side]) != {"Mix"}:
                raise ValueError(f"T18 {side} 档缺少地表采样或有多余阶段")
            rows["T18"] = surfaces[side]["Mix"]
            validate_mix(side, rows)
        if probes:
            validate_t15(side, rows, probes[side])
            rows["T15"] = probes[side]
        if render:
            rows["T16"] = render[side]
            if metrics:
                rows["T17"] = metrics[side]
                expected = {name + "RT" for name in (*render_windows(side), *GPU_CONTROLS)}
                expected.update(name + suffix for name in GPU_CONTROLS for suffix in ("", "Stats"))
                if metrics[side].keys() != expected:
                    raise ValueError(f"T17 {side} 档窗口缺失或多余 {sorted(metrics[side].keys() ^ expected)}")
                for name in GPU_CONTROLS:
                    control = metrics[side][name]
                    if set(control) != set(VIEW_FIELDS.split() + VIEW_EXTENDED.split()):
                        raise ValueError(f"T17 {side} {name} 控制组视口字段不完整")
                    validate_window(side, name, control, rows["Base"]["chunks"], extended=True, sweep=True)
            validate_t16(side, rows)
            if metrics:
                validate_t17(side, rows)
    return result


def validate_mix(n, rows):
    """核对运行中实际装载的配方和按步取样的轨迹。两种配置允许通过同一原始报告入口查看。"""
    m, sim = rows["T18"], rows["Sim"]
    integers = set("enabled ticks path image recipes keys keyBytes recipeBytes".split())
    if set(m) != integers | {"bakeMs", "compileMs"} or any(type(m[k]) is not int for k in integers):
        raise ValueError(f"T18 {n} 档混合地表字段或计数格式无效")
    if not (m["enabled"] in (0, 1) and m["ticks"] == sim["steps"] + sim["warm"]
            and 0 < m["path"] < 2**64 and 0 < m["image"] < 2**64
            and 0 < m["compileMs"] <= sim["initMs"]):
        raise ValueError(f"T18 {n} 档轨迹、采样步数或编译耗时无效")
    if m["enabled"]:
        if not (m["recipes"] == 16 and m["keys"] == n * n and m["keyBytes"] >= 2 * n * n
                and m["recipeBytes"] >= 19 * m["recipes"] and m["bakeMs"] > 0):
            raise ValueError(f"T18 {n} 档缺失实际混合配方、索引或烘焙计时")
    elif any(m[k] for k in ("recipes", "keys", "keyBytes", "recipeBytes", "bakeMs")):
        raise ValueError(f"T18 {n} 档纯地表对照意外启用了混合")


def compare_mix(sizes, control):
    if sizes.keys() != control.keys():
        raise ValueError("千人战两轮地图尺寸不一致")
    differences = []
    for n, current in sizes.items():
        old = control[n]
        if current.get("T18", {}).get("enabled") != 1 or old.get("T18", {}).get("enabled") != 0:
            raise ValueError(f"{n} 档请按 -WSFTerrainScaleMix、-WSFTerrainScaleMix=Control 顺序提供日志")
        if (current["Run"]["rhi"] != old["Run"]["rhi"] or old.keys() != current.keys()
                or any(old["T18"][k] != current["T18"][k] for k in ("ticks", "path", "image"))
                or any(old["Sim"][k] != current["Sim"][k] for k in ("units", "trunks", "steps", "flowUpdates"))):
            raise ValueError(f"T18 {n} 档图形后端、权重、通行组更新或逐步单位位置不一致")
        if n == 256:
            view = ("width", "height", "visible", "plantParts", "frames", "triangles", "seenTriangles",
                    "baseTriangles", "waterTriangles")
            if (any(old["Battle"][k] != current["Battle"][k] for k in view)
                    or old["Battle"]["disjoint"] or current["Battle"]["disjoint"]
                    or ("T17" in current and (bool(old["T17"]["BattleRT"]["basePassFrames"])
                                               != bool(current["T17"]["BattleRT"]["basePassFrames"])
                                               or old["T16"]["BattleStats"]["rtStampCm"] != current["T16"]["BattleStats"]["rtStampCm"]))):
                raise ValueError("T18 动态战场的视口、地面、植被或计时设置不同")
        keys = ("initMs", "step50", "step95", "step99", "flowMs", "sync50")
        delta = {k: round(current["Sim"][k] - old["Sim"][k], 5) for k in keys}
        if n == 256:
            delta["gpu95"] = round(current["Battle"]["gpu95"] - old["Battle"]["gpu95"], 5)
        differences.append({"side": n, "deltaMs": delta,
                            "slowBefore": old["Sim"]["slow"], "slowAfter": current["Sim"]["slow"]})
    return differences


def validate_window(n, phase, r, chunks, extended, sweep):
    hidden = phase == "NearHidden"
    if not (r["width"] > 0 and r["height"] > 0 and r["frames"] >= 36 and r["visible"] >= (0 if hidden else 1)
            and 0 < r["wall50"] <= r["wall95"]):
        raise ValueError(f"{n} 档 {phase} 帧采样无效")
    # GPU 历史由 RHI 异步提交，样本数可以和墙钟帧数相差一帧或更多。
    if not (r["gpuFrames"] > 0 and 0 < r["gpu50"] <= r["gpu95"]):
        raise ValueError(f"{n} 档 {phase} 缺少有效 GPU 样本")
    if extended and not (r["wall95"] <= r["wall99"] <= r["wallMax"]
                         and r["gpu95"] <= r["gpu99"] <= r["gpuMax"]
                         and r["visible"] <= chunks
                         and (0 if hidden else 1) <= r["seenTriangles"] <= r["triangles"] <= FACE_BUDGET
                         and (r["seenTriangles"] == 0) == (r["visible"] == 0)
                         and r["baseTriangles"] >= 0 and r["waterTriangles"] >= 0):
        raise ValueError(f"{n} 档 {phase} 分位数或分块面数异常")
    if sweep and phase != "Battle" and r["frames"] < 120:
        raise ValueError(f"{n} 档 {phase} 未完成 120 帧采样")


def validate(n, rows):
    extended = "tileMax" in rows.get("Detail", {})
    sweep = "Sweep" in rows
    expected = FIELDS.keys() - {"Motion", "Sweep", "Dynamic", "Battle"}
    if n == 256:
        expected.add("Battle")
    if sweep:
        if not extended:
            raise ValueError(f"{n} 档缺少换档扩展指标")
        expected.update(("Motion", "Sweep"))
        if n == 256:
            expected.add("Dynamic")
    if expected != rows.keys():
        raise ValueError(f"{n} 档阶段有缺失或多余 {sorted(expected ^ rows.keys())}")
    # 旧日志保持原有的强校验，不允许把缺字段的新日志混作已完整采集。
    for phase, row in rows.items():
        fields = set(FIELDS[phase].split())
        if extended:
            fields.update(EXTENDED.get(phase, "").split())
        diff = fields ^ row.keys()
        if diff:
            raise ValueError(f"{n} {phase} 指标结构不一致 {sorted(diff)}")
    field, base, detail, plants, instances, sim = (
        rows[phase] for phase in ("Field", "Base", "Detail", "Plants", "Instances", "Sim"))
    if not (field["cells"] == n*n and field["bytes"] >= n*n*8 and field["rays"] == 256
            and base["chunks"] == (n // 64)**2 and 0 < base["triangles"] <= 2*(n+1)**2
            and base["triangles"] < detail["triangles"] <= FACE_BUDGET
            and 0 < plants["tileCount"] <= plants["grass"] and plants["maskBytes"] >= 3*n*n
            and 0 < instances["before"] <= instances["after"] and instances["meshes"] > 0
            and rows["Hydro"]["wet"] > n*n // 16):
        raise ValueError(f"{n} 档数据规模或负载异常")
    if not extended and base["triangles"] != 2*(n+1)**2:
        raise ValueError(f"{n} 档旧版远景缺失逻辑格")
    if extended and not (2*128**2 <= detail["tileMax"] <= detail["triangles"]
                         and sim["step95"] <= sim["step99"] <= sim["stepMax"]):
        raise ValueError(f"{n} 档近景未升档或逻辑步分位数异常")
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
        validate_window(n, phase, r, base["chunks"], extended, sweep)
        if phase in ("Foliage", "Battle") and r["plantParts"] <= 0:
            raise ValueError(f"{n} 档 {phase} 未渲染植被组件")
        if phase == "Battle" and r["frames"] != sim["steps"]:
            raise ValueError(f"{n} 档战斗窗口帧数与逻辑步数不一致")
    if sweep:
        motion = rows["Motion"]
        if not (motion["frames"] == 120 and 0 < motion["changes"] <= motion["frames"]
                and 0 < motion["peakChanged"] <= base["chunks"]
                and motion["changes"] <= motion["changed"] <= motion["peakChanged"] * motion["changes"]
                and 0 < motion["minFaces"] < motion["maxFaces"] <= FACE_BUDGET
                and 0 <= motion["cpu50"] <= motion["cpu95"] <= motion["cpu99"] <= motion["cpuMax"]
                and motion["cpuMax"] > 0):
            raise ValueError(f"{n} 档切换轨迹缺失或无有效变档")
        if n == 256:
            dynamic = rows["Dynamic"]
            if not (dynamic["dryWater"] == 0 and dynamic["wetWater"] > 0 and dynamic["baseTriangles"] > 0
                    and min(dynamic[k] for k in ("dryMs", "collisionMs", "wetMs", "rss")) > 0):
                raise ValueError("缺少水面、基础地面或拾取碰撞测量")


def validate_t15(n, rows, probes):
    """三档各复用 T10 的 Sweep 窗口，256² 另外采集四条独立镜头和对应的换档计数。"""
    if "Motion" not in rows or "Sweep" not in rows:
        raise ValueError(f"T15 {n} 档缺少配套的 T10 变焦轨迹")
    expected = {"SweepLOD"}
    if n == 256:
        expected.update(PROBES)
        expected.update(name + "LOD" for name in PROBES)
    if expected != probes.keys():
        raise ValueError(f"T15 {n} 档窗口缺失或多余 {sorted(expected ^ probes.keys())}")
    chunks = rows["Base"]["chunks"]
    for name, data in probes.items():
        fields = set(VIEW_FIELDS.split() + VIEW_EXTENDED.split()) if name in PROBES else LOD_FIELDS
        diff = fields ^ data.keys()
        if diff:
            raise ValueError(f"T15 {n} {name} 指标结构不一致 {sorted(diff)}")
        if name in PROBES:
            validate_window(n, name, data, chunks, extended=True, sweep=True)

    for name in (("Sweep", *PROBES) if n == 256 else ("Sweep",)):
        r = probes[name + "LOD"]
        view = rows["Sweep"] if name == "Sweep" else probes[name]
        label = f"T15 {n} {name}"
        if any(not isinstance(r[key], int) or r[key] < 0 for key in LOD_COUNTERS):
            raise ValueError(f"{label} 计数须为非负整数")
        if not (r["frames"] == 120 and r["focal"] > 0 and r["halfDiagonal"] >= 0
                and (name == "Sweep" or r["halfDiagonal"] > 0) and r["jumpCm"] >= 0):
            raise ValueError(f"{label} 采样帧数、投影或落脚点高度变化无效")
        if not (r["budget"] == FACE_BUDGET and r["overBudget"] == 0
                and 0 < r["minFaces"] <= view["triangles"] <= r["maxFaces"] <= r["budget"]
                and r["rejects"] <= chunks * r["frames"] and r["maxOverTarget"] <= chunks):
            raise ValueError(f"{label} 面数预算、窗口末面数或超目标块数异常")
        if not (0 <= r["cpu50"] <= r["cpu95"] <= r["cpu99"] <= r["cpuMax"] and r["cpuMax"] > 0
                and 0 <= r["build95"] <= r["build99"] <= r["buildMax"] <= r["cpuMax"]
                and 0 <= r["submit95"] <= r["submit99"] <= r["submitMax"] <= r["cpuMax"]):
            raise ValueError(f"{label} CPU、构网或提交耗时分位数异常")
        # 单块在不同帧之间可直接跨多级；同一帧的邻接约束由 UE 对每块逐帧检查。
        if not (r["maxDelta"] <= 4 and r["switchFrames"] <= r["frames"]
                and r["switchFrames"] <= r["switches"] <= r["peakSwitch"] * r["switchFrames"]
                and r["peakSwitch"] <= r["switches"] <= r["rebuilds"]
                and r["peakSwitch"] <= r["peakRebuilds"] <= chunks
                and r["peakRebuilds"] <= r["rebuilds"] <= r["peakRebuilds"] * r["frames"]
                and r["focusSwitches"] <= r["switchFrames"]):
            raise ValueError(f"{label} 换档与重建次数或峰值不一致")
        if name == "Fixed":
            if r["rebuilds"] or r["jumpCm"] or r["maxDelta"] or r["minFaces"] != r["maxFaces"]:
                raise ValueError(f"{label} 固定镜头发生重建、换档或高度漂移")
        elif not (r["minFaces"] < r["maxFaces"] and r["switches"] > 0 and r["maxDelta"] > 0):
            raise ValueError(f"{label} 活动镜头没有有效换档")
        if r["chatter"] or r["focusSwitches"] != (2 if name == "Threshold" else 0):
            raise ValueError(f"{label} 焦点换档次数或阈值内抖动异常")

    # 两版轨迹的计时来自同一批采样，但等面数重建不会出现在旧版 changed 中。
    motion, sweep = rows["Motion"], probes["SweepLOD"]
    shared = ("frames", "cpu50", "cpu95", "cpu99", "cpuMax", "minFaces", "maxFaces")
    if (any(motion[key] != sweep[key] for key in shared)
            or motion["changed"] > sweep["rebuilds"] or motion["peakChanged"] > sweep["peakRebuilds"]):
        raise ValueError(f"{n} 档 T15 SweepLOD 与 T10 Motion 的同轨迹采样矛盾")


def render_windows(n):
    return ("Far", "Sweep", "Near", *(PROBES if n == 256 else ()), *GPU_PROBES, "Foliage",
            *(("Battle",) if n == 256 else ()))


def render_view(rows, name):
    if name in GPU_CONTROLS:
        return rows["T17"][name]
    if name in GPU_PROBES:
        return rows["T16"][name]
    return rows["T15"][name] if name in PROBES else rows[name]


def validate_t16(n, rows):
    """保留 T10/T15 原始字段，T16 给同一段采样追加统计，并单列实际投影、常速平移和形变。"""
    data = rows["T16"]
    expected = {name + "Stats" for name in render_windows(n)} | set(GPU_PROBES) | {name + "CPU" for name in GPU_PROBES}
    if expected != data.keys():
        raise ValueError(f"T16 {n} 档窗口缺失或多余 {sorted(expected ^ data.keys())}")
    chunks = rows["Base"]["chunks"]
    current = "T17" in rows
    counters = RENDER_COUNTERS - {"dispatches"} if current else RENDER_COUNTERS
    for name in (*render_windows(n), *(GPU_CONTROLS if current else ())):
        label = f"{'T17' if current else 'T16'} {n} {name}"
        v = render_view(rows, name)
        if name in GPU_PROBES:
            cpu = data[name + "CPU"]
            if set(v) != set(VIEW_FIELDS.split() + VIEW_EXTENDED.split()) or set(cpu) != RENDER_CPU:
                raise ValueError(f"{label} 视口或 CPU 字段不全")
            validate_window(n, name, v, chunks, extended=True, sweep=True)
            if not (v["frames"] == cpu["frames"] == (600 if name == "Pan" else 120)
                    and 0 <= cpu["cpu50"] <= cpu["cpu95"] <= cpu["cpu99"] <= cpu["cpuMax"]
                    and cpu["cpuMax"] > 0 and cpu["focal"] > 0
                    and 0 < cpu["minFaces"] <= v["triangles"] <= cpu["maxFaces"] <= FACE_BUDGET
                    and 0 <= cpu["switches"] <= chunks * cpu["frames"] and 0 <= cpu["patchErrorCm"] < 0.1):
                raise ValueError(f"{label} 帧数、耗时、面数或局部形变误差异常")
            if name != "Patch":
                step = 61.55416667 if name == "Pan" else 1.5 * n
                if not (cpu["switches"] > 0 and math.isclose(cpu["stepCm"], step, abs_tol=1e-5)):
                    raise ValueError(f"{label} 未按轨迹速度移动并换档")
            elif cpu["stepCm"] != 0:
                raise ValueError(f"{label} 测量形变时移动了镜头")
        s = (rows["T17"] if name in GPU_CONTROLS else data)[name + "Stats"]
        if set(s) != counters | {"rtStampCm"}:
            raise ValueError(f"{label} 渲染统计字段有缺失或多余")
        if any(not isinstance(s[key], int) or s[key] < 0 for key in counters):
            raise ValueError(f"{label} 计数须为非负整数")
        if not (s["gpu"] in (0, 1) and (not current or s["gpu"] == 1) and s["chunks"] == chunks and s["frames"] == v["frames"]
                and s["screen"] <= v["visible"] and s["frustum95"] <= s["frustumMax"] <= chunks
                and s["frustumMax"] > 0 and max(s["peakOutside"], s["peakDeferred"], s["peakPredicted"]) <= chunks
                and s["changedFrames"] <= s["frames"] and max(s["changedFrames"], s["seams"]) <= s["topology"]
                and s["peakTopology"] <= s["topology"] <= s["peakTopology"] * s["changedFrames"]
                and s["peakProxies"] <= s["proxies"] <= s["peakProxies"] * s["frames"]
                and s["peakHeightBytes"] <= s["heightBytes"] <= s["peakHeightBytes"] * s["frames"]
                and s["peakAttributeBytes"] <= s["attributeBytes"] <= s["peakAttributeBytes"] * s["frames"]):
            raise ValueError(f"{label} 可见性、拓扑、代理或上传总量与峰值不一致")
        if name == "Sweep" or name in PROBES:
            lod = rows["T15"][name + "LOD"]
            if lod["rebuilds"] != s["topology"] or lod["peakRebuilds"] != s["peakTopology"]:
                raise ValueError(f"{label} 同轨迹重建次数或峰值与 T15 记录不符")
        if s["gpu"]:
            if name == "Patch":
                if not (s["heightBytes"] > 0 and s["peakHeightBytes"] < n * n * 4 and (current or s["dispatches"] > 0)):
                    raise ValueError(f"{label} 缺少局部高度上传，或单帧更新量达到整图")
            elif name != "Battle" and s["heightBytes"]:
                raise ValueError(f"{label} 镜头运动导致了高度场重复上传")


def validate_t17(n, rows):
    """三个近景窗口按相同投影和精度采样，隐藏期间仍保留地形资源和其他视图的可见性。"""
    metrics = rows["T17"]
    near = rows["Near"]
    for name in (*render_windows(n), *GPU_CONTROLS):
        rt = metrics[name + "RT"]
        view = render_view(rows, name)
        label = f"T17 {n} {name}"
        if rt.keys() != RT_FIELDS or any(rt[k] < 0 for k in RT_FIELDS - PASS_FIELDS):
            raise ValueError(f"{label} 渲染线程或资源字段缺失、多余或含负值")
        samples = rt["basePassFrames"]
        if not (isinstance(samples, int) and (
                (samples == 0 and rt["basePass50"] == rt["basePass95"] == -1)
                or (samples > 0 and 0 <= rt["basePass50"] <= rt["basePass95"]))):
            raise ValueError(f"{label} Basepass 忙碌时间或缺测标识无效")
        if any(not isinstance(rt[key], int) for key in RT_FIELDS if key.endswith(("Calls", "Bytes", "frames"))):
            raise ValueError(f"{label} 计数、字节和帧数应为整数")
        if not (rt["frames"] == view["frames"] and view["disjoint"] == 0
                and abs(view["gpuFrames"] - view["frames"]) <= max(4, view["frames"] // 10)):
            raise ValueError(f"{label} 渲染线程、GPU 历史或墙钟采样缺失")
        if not (rt["vertexBytes"] > 0 and rt["indexBytes"] > 0 and rt["heightBytes"] >= 4*n*n
                and rt["colorBytes"] > 0 and rt["peakBytes"] >= sum(rt[k] for k in MEMORY)):
            raise ValueError(f"{label} 缺少地形资源，或窗口末容量超过观测峰值")
        for work in WORK:
            calls, total, p95 = (rt[f"{work}{suffix}"] for suffix in ("Calls", "Ms", "95"))
            if p95 > total or (not calls and total):
                raise ValueError(f"{label} {work} 计数与渲染工作耗时不一致")
        if name in ("Pan", "Projected") and not (rt["applyCalls"] > 0 and rt["applyMs"] > 0):
            raise ValueError(f"{label} 未记录实际相机换档工作")
        if name == "Patch" and not (rt["uploadCalls"] > 0 and rt["uploadMs"] > 0):
            raise ValueError(f"{label} 未记录实际纹理上传工作")
        if name in GPU_CONTROLS:
            control_keys = ("width", "height", "frames", "triangles", "baseTriangles", "waterTriangles", "plantParts")
            if (any(view[key] != near[key] for key in control_keys) or view["frames"] != 120
                    or metrics[name + "Stats"]["rtStampCm"] != rows["T16"]["NearStats"]["rtStampCm"]):
                raise ValueError(f"{label} 控制组与近景的视口、布局或计时配置不相符")


def marginal_cost(rows):
    """相同视角下先显示、隐藏、再恢复。负值和前后漂移照实保留，不能当作单个图形通道耗时。"""
    before, hidden, after = (render_view(rows, name) for name in ("Near", *GPU_CONTROLS))
    result = {}
    for key in ("gpu50", "gpu95", "basePass50", "basePass95"):
        if key.startswith("basePass"):
            targets = [rows["T17"][name + "RT"] for name in ("Near", *GPU_CONTROLS)]
            if any(abs(r["basePassFrames"] - r["frames"]) > r["frames"] // 10 for r in targets):
                continue
            a, b, c = [r[key] for r in targets]
        else:
            a, b, c = before[key], hidden[key], after[key]
        result[key] = {"before": a, "hidden": b, "after": c,
                       "delta": round(0.5 * (a + c) - b, 6), "drift": round(c - a, 6)}
    return result


def compare_render(sizes, legacy, *, against_t16=False):
    """按同档、同相机和同计时方式匹配两个独立进程，避免把后端回退或视口变化误算成收益。"""
    if sizes.keys() != legacy.keys():
        raise ValueError("两轮对照的地图尺寸不一致")
    differences = []
    for n, rows in sizes.items():
        old = legacy[n]
        if "T18" in rows or "T18" in old:
            raise ValueError("混合地表专项请单独使用 --compare-pure 对照")
        if "T17" in old or against_t16 != ("T17" in rows):
            raise ValueError(f"{n} 档对照日志版本错误，T17 需使用 --compare-t16 对照历史 T16 专项")
        if rows["Run"]["rhi"] != old["Run"]["rhi"]:
            raise ValueError(f"{n} 档对照使用了不同的 RHI")
        for name in render_windows(n):
            a, b = render_view(old, name), render_view(rows, name)
            sa, sb = old["T16"][name + "Stats"], rows["T16"][name + "Stats"]
            if sa["gpu"] != int(against_t16) or sb["gpu"] != 1:
                raise ValueError(f"{n} {name} 对照渲染后端不配套，请检查两份日志的实际渲染路径")
            if (any(a[k] != b[k] for k in ("width", "height", "frames"))
                    or sa["rtStampCm"] != sb["rtStampCm"] or a["disjoint"] or b["disjoint"]):
                raise ValueError(f"{n} {name} 视口、计时设置或 GPU 历史不配套")
            if name in GPU_PROBES:
                key = name + "CPU"
                if any(old["T16"][key][k] != rows["T16"][key][k] for k in ("focal", "stepCm")):
                    raise ValueError(f"{n} {name} 投影或步距不配套")
            delta = {k: round(b[k] - a[k], 5) for k in ("gpu50", "gpu95", "gpu99", "wall95", "wall99")}
            differences.append({"side": n, "phase": name, "gpu95Before": a["gpu95"], "gpu95After": b["gpu95"],
                                "deltaMs": delta, "proxiesBefore": sa["proxies"], "proxiesAfter": sb["proxies"]})
    return differences


def load_runs(paths, all_sizes=False, require_d3d12=False, require_t15=False, require_t16=False, require_t17=False):
    sizes = {}
    sessions = set()
    for path in paths:
        lines = path.read_text(encoding="utf-8-sig", errors="replace")
        suites = re.findall(r"Found \d+ automation tests based on '([^']+)'", lines)
        if len(suites) != 1:
            raise ValueError(f"{path} 应为独立专项或全量日志")
        # read_log 在日志缺尾而改用同会话标准输出时会提示，避免这行诊断混入 JSON。
        with redirect_stdout(sys.stderr):
            text, tests, session = read_log(path, suites[0])
        if TEST not in tests or session in sessions:
            raise ValueError(f"{path} 缺少专项或重复使用测试会话")
        sessions.add(session)
        for n, rows in parse_samples(text, require_t15, require_t16, require_t17).items():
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
    print("下表测量游戏线程调用耗时。远近景统计全地图显示分块面数，局部刷新为 9×9 格。\n")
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
    windows = []
    percentiles = []
    for n, rows in sizes.items():
        phases = render_windows(n) if "T16" in rows else (*WINDOWS, *PROBES)
        if "T17" in rows:
            phases += GPU_CONTROLS
        for phase in phases:
            if phase not in rows and not any(phase in rows.get(version, {}) for version in ("T15", "T16", "T17")):
                continue
            w = render_view(rows, phase)
            windows.append((n, LABELS[phase], rows["Run"]["rhi"], f"{w['width']}×{w['height']}", w["visible"],
                            w["plantParts"], w["frames"], *metrics(w, "wall50 wall95"), w["gpuFrames"],
                            *metrics(w, "gpu50 gpu95"), w["disjoint"], mib(w["rss"])))
            if "wall99" in w:
                percentiles.append((n, LABELS[phase], *metrics(w, "wall99 wallMax gpu99 gpuMax"),
                                    w["triangles"], w["seenTriangles"], w["baseTriangles"], w["waterTriangles"]))
    table(("边长", "场景", "RHI", "视口", "渲染块", "植被组件", "帧数", "墙钟 P50", "墙钟 P95", "GPU 帧数",
           "GPU P50", "GPU P95", "GPU 历史间断", "工作集"), windows)
    if percentiles:
        print("曾渲染块按窗口内的组件时间戳识别，面数按窗口末网格统计，不代表实际光栅化数量。\n")
        table(("边长", "场景", "墙钟 P99", "墙钟峰值", "GPU P99", "GPU 峰值", "显示面", "曾渲染块面数", "基础面", "水面"),
              percentiles)
    if any("Motion" in rows for rows in sizes.values()):
        print("### 镜头运动与动态地面\n")
        print("CPU 时间为 120 帧调用预览更新的实测耗时，包含选档、构网和游戏线程提交。变化块仅计面数有变化的组件。\n")
        table(("边长", "低面数", "高面数", "变化帧", "变化块次", "单帧最多变化块", "CPU P50", "CPU P95", "CPU P99", "CPU 峰值"),
              ((n, m["minFaces"], m["maxFaces"], m["changes"], m["changed"], m["peakChanged"],
                *metrics(m, "cpu50 cpu95 cpu99 cpuMax")) for n, rows in sizes.items() if (m := rows.get("Motion"))))
        if 256 in sizes and "Dynamic" in sizes[256]:
            dynamic = sizes[256]["Dynamic"]
            print("干地和首次带水重建都包含全地面与碰撞提交，显式刷新碰撞另测。\n")
            table(("基础面", "注水前水面", "注水后水面", "干地重建", "碰撞刷新", "带水重建", "进程工作集"),
                  [(dynamic["baseTriangles"], dynamic["dryWater"], dynamic["wetWater"],
                    *metrics(dynamic, "dryMs collisionMs wetMs"), mib(dynamic["rss"]))])

    trajectories = [(n, LABELS[name], rows["T15"][name + "LOD"])
                    for n, rows in sizes.items() if "T15" in rows
                    for name in ("Sweep", *PROBES) if name + "LOD" in rows["T15"]]
    if trajectories:
        print("### T15 换档与拓扑切换\n")
        print("每条轨迹采样 120 帧。换档按块的级别变化计数，拓扑切换还包含接缝调整。最大跨档是同一块的帧间变化。"
              "高度跳变取五个固定落脚点的最大帧间差。仅阈值往返统计焦点块和阈值内误换。\n")
        table(("边长", "轨迹", "换档帧", "换档块次", "单帧最多换档", "最大跨档", "拓扑切换块次", "单帧最多切换",
               "焦点换档", "阈内误换", "跳变峰值 cm"),
              ((n, path, r["switchFrames"], r["switches"], r["peakSwitch"], r["maxDelta"], r["rebuilds"],
                r["peakRebuilds"], r["focusSwitches"], r["chatter"], f"{r['jumpCm']:.3f}") for n, path, r in trajectories))
        print("预算回退累计记录因预算未达到请求精度的块次。超目标峰值为单帧中投影误差超过目标的最多块数。"
              "变焦与平移沿用旧轨迹的默认投影，独立窗口读取实际视口投影。\n")
        table(("边长", "轨迹", "最少面", "最多面", "面数预算", "超支帧", "预算回退", "超目标峰值", "焦距 px", "半对角线 px"),
              ((n, path, r["minFaces"], r["maxFaces"], r["budget"], r["overBudget"], r["rejects"],
                r["maxOverTarget"], r["focal"], r["halfDiagonal"]) for n, path, r in trajectories))
        print("游戏线程更新耗时单位为毫秒。各列独立统计，构网和提交的峰值可能出现在不同帧。\n")
        timings = "cpu50 cpu95 cpu99 cpuMax build95 build99 buildMax submit95 submit99 submitMax".split()
        table(("边长", "轨迹", "CPU P50", "CPU P95", "CPU P99", "CPU 峰值", "构网 P95", "构网 P99", "构网峰值",
               "提交 P95", "提交 P99", "提交峰值"),
              ((n, path, *(f"{r[key]:.5f}" for key in timings)) for n, path, r in trajectories))

    stats = [(n, LABELS[name], rows["T16"][name + "Stats"])
             for n, rows in sizes.items() if "T16" in rows for name in render_windows(n)]
    if stats:
        print("### T16 分块渲染与局部更新\n")
        print("屏幕块按屏幕时间戳统计整个窗口内的并集。动态光追也可更新这一时间戳，距离设为 0 时排除这项影响。"
              "主视锥按实际投影和块包围盒逐帧计算，未扣除被遮挡的块。\n")
        table(("边长", "场景", "代理", "屏幕块", "光追更新时间戳距离 cm", "视锥 P95", "视锥峰值", "出屏峰值", "延迟峰值", "预测峰值"),
              ((n, scene, "GPU" if s["gpu"] else "旧版", s["screen"], s["rtStampCm"], s["frustum95"],
                s["frustumMax"], s["peakOutside"], s["peakDeferred"], s["peakPredicted"]) for n, scene, s in stats))
        print("拓扑变化包含接缝，代理重建另计。上传统计为游戏线程提交的有效字节，未计驱动对齐和共享模板初始化。\n")
        table(("边长", "场景", "拓扑", "变化帧", "峰值", "接缝", "渐变", "代理重建", "派发", "高度 B", "峰值 B", "属性 B", "峰值 B"),
              ((n, scene, s["topology"], s["changedFrames"], s["peakTopology"], s["seams"], s["morph"],
                s["proxies"], s.get("dispatches", "—"), s["heightBytes"], s["peakHeightBytes"], s["attributeBytes"],
                s["peakAttributeBytes"]) for n, scene, s in stats))
        print("实际投影高速复用 120 帧轨迹，步距为中段 40 帧横移量。常速平移 600 帧，256 图半程折返。"
              "局部形变每帧改动 9×9 格，统计中心落脚点最大误差。\n")
        table(("边长", "场景", "帧数", "焦距 px", "步距 cm", "CPU P50", "CPU P95", "CPU P99", "CPU 峰值", "换档", "误差 cm"),
              ((n, LABELS[name], c["frames"], c["focal"], c["stepCm"], *metrics(c, "cpu50 cpu95 cpu99 cpuMax"), c["switches"], c["patchErrorCm"])
               for n, rows in sizes.items() if "T16" in rows for name in GPU_PROBES if (c := rows["T16"][name + "CPU"])))

    current = [(n, LABELS[name], rows["T17"][name + "RT"]) for n, rows in sizes.items() if "T17" in rows
               for name in (*render_windows(n), *GPU_CONTROLS)]
    if current:
        print("### T17 同镜头地形可见性对照\n")
        print("主视口在同一张近景地形依次显示、隐藏、恢复。三段间重新预热，均使用 RHI 整帧历史。"
              "边际值取两次显示的均值减去隐藏值，漂移取恢复减初次显示。包含遮挡、光照、阴影等变化，"
              "不能等同于地形绘制通道的 GPU 耗时。负值说明本轮未测到正向差值。"
              "单列引擎 Basepass 的 GPU 忙碌时间，任一段样本数与帧数偏差超过 10% 时省略该项差值。\n")
        table(("边长", "GPU 分位", "显示 ms", "隐藏 ms", "恢复 ms", "边际 ms", "漂移 ms"),
              ((n, key, *(f"{row[k]:.4f}" for k in ("before", "hidden", "after", "delta", "drift")))
               for n, rows in sizes.items() if "T17" in rows for key, row in marginal_cost(rows).items()))
        print("Basepass 读取引擎 GPU 帧尾计数器，含该通道全部对象，跨队列累加。"
              "仅在无人值守、传入 -WSFTerrainScaleBasePass、未运行引擎 AB 测试且引擎暴露计数器时采集。缺测为 NA。\n")
        table(("边长", "场景", "GPU 样本数", "Basepass P50 ms", "Basepass P95 ms"),
              ((n, name, r["basePassFrames"], *metrics(r, "basePass50 basePass95")) for n, name, r in current))
        print("### T17 渲染线程与地形资源\n")
        print("按帧末标记分隔实际工作，时间单位为毫秒。代理更新包含光追几何子项，收集绘制批次可并行，"
              "仅代表任务用时之和。全窗口均值含空闲帧，不等于渲染线程总帧耗时。\n")
        table(("边长", "场景", "帧数", *(title + unit for title in ("代理更新", "纹理上传", "光追几何", "批次收集")
                                for unit in ("次数", "帧均", "帧 P95"))),
              ((n, name, r["frames"],
                *(value for work in WORK for value in (
                    r[work + "Calls"], f"{r[work + 'Ms']/r['frames']:.5f}", f"{r[work + '95']:.5f}")))
               for n, name, r in current))
        print("表中均为 MiB。资源按整个隔离进程存活的地形缓冲和纹理估算，共享资源仅计一次。"
              "各项取窗口末值，峰值为逐帧总量的最大值。不含驱动对齐、延迟释放副本、光追加速结构、"
              "间接资源与材质资产。高度项含旧图残差和湿度。\n")
        table(("边长", "场景", "顶点", "索引", "高度", "颜色", "光追辅助网格", "合计", "观测峰值"),
              ((n, name, *(f"{r[k] / 1048576:.4f}" for k in MEMORY),
                f"{sum(r[k] for k in MEMORY) / 1048576:.4f}", f"{r['peakBytes'] / 1048576:.4f}")
               for n, name, r in current))

    print("### 千人战逻辑步\n")
    print("每边各五队，16 个实体树干。首次逻辑步单列，预热 12 步后统计 30 Hz 固定步。"
          "256 档同步真实地形和兵群，大图在释放静态预览后单测逻辑。流场累计可能包含并行任务等待。\n")
    table(("边长", "战局装配", "表现装配", "首步", "样本", "步 P50", "步 P95", "步 P99", "峰值", "超过 33.33 ms", "流场方向", "流场累计", "同步 P50"),
          ((n, *metrics(s, "initMs viewMs firstMs"), s["steps"], *metrics(s, "step50 step95"), ms(s.get("step99", -1)), ms(s["stepMax"]), s["slow"],
            s["flowUpdates"], *metrics(s, "flowMs sync50")) for n, s in ((n, r["Sim"]) for n, r in sizes.items())))
    if any("T18" in rows for rows in sizes.values()):
        print("### T18 战局实例地表采样\n")
        print("权重烘焙在装配前单独计时。配方编译已计入装配。字节只统计战局实例的索引与配方数组容量。"
              "两轮都在每步后检查全体单位位置，轨迹包含预热，检查耗时未计入仿真步。\n")
        table(("边长", "模式", "烘焙 ms", "编译 ms", "配方数", "索引数", "配方 B", "索引 B", "轨迹步", "轨迹指纹", "权重指纹"),
              ((n, "混合" if m["enabled"] else "对照", *metrics(m, "bakeMs compileMs"), m["recipes"], m["keys"],
                m["recipeBytes"], m["keyBytes"], m["ticks"], f"{m['path']:016x}", f"{m['image']:016x}")
               for n, m in ((n, r["T18"]) for n, r in sizes.items() if "T18" in r)))


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("logs", type=Path, nargs="+", help="完整日志，可合并多次 -WSFTerrainScaleOnly 的不同档位")
    cli.add_argument("--all", action="store_true", help="核对齐全的 256、512、1024 档")
    cli.add_argument("--d3d12", action="store_true", help="核对三维后端为 D3D12")
    cli.add_argument("--lod", action="store_true", help="要求每档均有变焦、横移与回拉轨迹")
    cli.add_argument("--t15", action="store_true", help="要求每档均有 T15 换档指标，256 档还须包含四条独立镜头")
    cli.add_argument("--t16", action="store_true", help="要求 -WSFTerrainScaleGPU 的逐窗口统计、投影高速、常速横移和局部形变")
    cli.add_argument("--t17", action="store_true", help="要求顶点工厂、实际渲染工作、显存快照和主视口显隐对照")
    cli.add_argument("--mix", action="store_true", help="要求 -WSFTerrainScaleMix 的实际混合地表战局、配方和轨迹指标")
    comparisons = cli.add_mutually_exclusive_group()
    comparisons.add_argument("--compare-legacy", type=Path, nargs="+", help="仅供历史 T16 新旧两种后端日志复验")
    comparisons.add_argument("--compare-t16", type=Path, nargs="+", help="将 T17 与相同尺寸和轨迹的 T16 GPU 日志对照")
    comparisons.add_argument("--compare-pure", type=Path, nargs="+", help="与 -WSFTerrainScaleMix=Control 的同权重纯地表战局对照")
    cli.add_argument("--soak", action="store_true", help="要求 256 档实际推进完整的 2700 个逻辑步（含预热）")
    cli.add_argument("--json", action="store_true", help="输出全部采样指标的 JSON")
    args = cli.parse_args()
    compare = args.compare_legacy or args.compare_t16 or args.compare_pure
    try:
        runs = load_runs(args.logs, args.all, args.d3d12, args.t15,
                         args.t16 or bool(args.compare_t16 or args.compare_legacy), args.t17 or bool(args.compare_t16))
        if (args.mix or args.compare_pure) and any(r.get("T18", {}).get("enabled") != 1 for r in runs.values()):
            raise ValueError("缺少 -WSFTerrainScaleMix 的实际千人混合地表采样")
        if args.compare_pure:
            baseline = load_runs(compare, args.all, args.d3d12, args.t15, args.t16, args.t17)
            comparison = compare_mix(runs, baseline)
        elif compare:
            baseline = load_runs(compare, args.all, args.d3d12, require_t16=True)
            if args.compare_t16 and runs.keys() < baseline.keys():
                baseline = {n: baseline[n] for n in runs}
            comparison = compare_render(runs, baseline, against_t16=bool(args.compare_t16))
        if args.lod and any("Motion" not in run for run in runs.values()):
            raise ValueError("缺少完整 LOD 轨迹，请运行 -WSFTerrainScaleLOD")
        if args.soak and (256 not in runs or runs[256]["Sim"]["steps"] + runs[256]["Sim"]["warm"] != 2700):
            raise ValueError("缺少 256² 千人地形持续 90 仿真秒的完整测试")
    except (OSError, ValueError) as exc:
        cli.error(str(exc))
    if args.json:
        output = {"candidate": runs, "legacy": baseline, "comparison": comparison} if compare else runs
        print(json.dumps(output, ensure_ascii=False, indent=2))
    else:
        report(runs)
        if args.compare_pure:
            print("### T18 混合与纯地表同轨迹对照\n")
            print("逐步单位位置及权重图指纹一致。时间单位为毫秒，差值取混合组减去对照组。\n")
            table(("边长", "装配 Δ", "步 ΔP50", "步 ΔP95", "步 ΔP99", "流场累计 Δ", "整帧 GPU ΔP95", "对照超时步", "混合超时步"),
                  ((r["side"], *(f"{r['deltaMs'][k]:+.3f}" for k in ("initMs", "step50", "step95", "step99", "flowMs")),
                    f"{r['deltaMs']['gpu95']:+.3f}" if "gpu95" in r["deltaMs"] else "NA", r["slowBefore"], r["slowAfter"])
                   for r in comparison))
        elif compare:
            print("### T17 顶点工厂与 T16 GPU 同轨迹差值\n" if args.compare_t16 else "### T16 同轨迹新旧代理差值\n")
            if args.compare_t16 and any(rows["T17"]["NearRT"]["basePassFrames"] for rows in runs.values()):
                print("此轮采集了 GPU 通道。请确认两版使用相同的分析设置，比较整帧时建议关闭通道采集。\n")
            print("时间单位为毫秒，差值取新代理减旧代理，负数表示本次耗时下降。\n")
            table(("边长", "场景", "旧 GPU P95", "新 GPU P95", "GPU ΔP95", "GPU ΔP99", "墙钟 ΔP95", "墙钟 ΔP99",
                   "旧代理重建", "新代理重建"),
                  ((r["side"], LABELS[r["phase"]], f"{r['gpu95Before']:.3f}", f"{r['gpu95After']:.3f}",
                    *(f"{r['deltaMs'][k]:+.3f}" for k in ("gpu95", "gpu99", "wall95", "wall99")),
                    r["proxiesBefore"], r["proxiesAfter"]) for r in comparison))
