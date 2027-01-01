"""WSF 地形 LOD 离线原型。只校验分块拓扑和预算，不加载 UE，也不更改地图。"""

import argparse
import math
import struct
from bisect import bisect_right
from collections import Counter
from functools import cache
from itertools import pairwise, product
from pathlib import Path


SIDE = 64
# 单位是半个格心区间，依次对应近景 2×、1× 和每 2、4、8 格采样。
STEPS = (1, 2, 4, 8, 16)
DIRECTIONS = ((-1, 0), (0, 1), (1, 0), (0, -1))


def check(ok, context):
    if not ok:
        raise AssertionError(context)


def tiles(width, height):
    """与 WSFTerrainChunkGrid::Bounds 一致，末块一直覆盖到最外侧半格。"""
    def intervals(size):
        for left in range(0, size, SIDE):
            yield left, (left + SIDE if left + SIDE < size else size + 1)

    return {(x, y): (x0, y0, x1, y1)
            for y, (y0, y1) in enumerate(intervals(height))
            for x, (x0, x1) in enumerate(intervals(width))}


def axis(start, end, size, step):
    """先选全局区间上的点，再映射首尾半格。用八分之一格作整数单位，保证扇心也能精确表示。"""
    def position(t):
        if t < 2:
            return 2 * t
        if t > 2 * size:
            return 8 * size - 2 * (2 * size + 2 - t)
        return 4 * t - 4

    return [position(t) for t in range(2 * start, 2 * end, step)] + [position(2 * end)]


def neighbors(key):
    return [(key[0] + dx, key[1] + dy) for dx, dy in DIRECTIONS]


def finer_edges(key, levels):
    return tuple(levels.get(other, levels[key]) < levels[key] for other in neighbors(key))


@cache
def cost(w, h, level, finer):
    """按真实断点计费。同一个角格有两条细边时只建一次扇心，窄尾块也不能重复计费。"""
    step = STEPS[level]
    nx, ny = ((2 * length + step - 1) // step for length in (w, h))
    # 粗边中只有存在内部细点的段才需切开。最后一段可能恰好等于半个步长。
    added = 0
    fans = set()
    for side, active in enumerate(finer):
        if not active:
            continue
        length = (h if side % 2 == 0 else w) * 2
        for i in range(step // 2, length, step):
            k = i // step
            fans.add(((0, k), (k, ny - 1), (nx - 1, k), (k, 0))[side])
            added += 1
    return 2 * nx * ny + 2 * len(fans) + added


def count(rects, levels):
    return sum(cost(x1 - x0, y1 - y0, levels[key], finer_edges(key, levels))
               for key, (x0, y0, x1, y1) in rects.items())


def promote(rects, levels, target, budget):
    """每次提升一级。先将会跨两档的邻块递归带上，再按完整方案检查预算。失败时保持原布局。"""
    trial = levels.copy()
    trial[target] -= 1
    pending = [target]
    while pending:
        key = pending.pop()
        for other in neighbors(key):
            if other in trial and trial[other] > trial[key] + 1:
                trial[other] = trial[key] + 1
                pending.append(other)
    return trial if count(rects, trial) <= budget else levels


def plan(rects, focus, budget):
    """用指定焦点对邻接约束和预算施压。正式屏幕误差选择器另行验证。"""
    levels = dict.fromkeys(rects, len(STEPS) - 1)
    check(count(rects, levels) <= budget, "最低档已超预算")
    for target in focus:
        while levels[target]:
            candidate = promote(rects, levels, target, budget)
            if candidate is levels:
                break
            levels = candidate
    return levels


def triangles(xs, ys, extra):
    """四角合并为一个拓扑。粗边只接入细邻块实际存在的坐标，不对剩余区间做等分。"""
    for x0, x1 in pairwise(xs):
        for y0, y1 in pairwise(ys):
            a, b, c, d = (x0, y0), (x0, y1), (x1, y1), (x1, y0)
            ring = [a]
            if x0 == xs[0] and y0 in extra[0]:
                ring.append((x0, extra[0][y0]))
            ring.append(b)
            if y1 == ys[-1] and x0 in extra[1]:
                ring.append((extra[1][x0], y1))
            ring.append(c)
            if x1 == xs[-1] and y0 in extra[2]:
                ring.append((x1, extra[2][y0]))
            ring.append(d)
            if y0 == ys[0] and x0 in extra[3]:
                ring.append((extra[3][x0], y0))
            if len(ring) == 4:
                yield a, b, c
                yield a, c, d
            else:
                center = ((x0 + x1) // 2, (y0 + y1) // 2)
                for p, q in pairwise(ring + [a]):
                    yield p, q, center


def validate(width, height, rects, levels):
    """独立枚举每个三角形的有向边。内边须一一反向配对，剩余边只允许组成整张图的外框。"""
    border = set()
    area = total = 0
    for key, (x0, y0, x1, y1) in rects.items():
        step = STEPS[levels[key]]
        xs = axis(x0, x1, width, step)
        ys = axis(y0, y1, height, step)
        extra = []
        for side, other in enumerate(neighbors(key)):
            other_level = levels.get(other, levels[key])
            check(abs(other_level - levels[key]) <= 1, (key, other, "跨档"))
            points = {}
            if other_level < levels[key]:
                lo, hi, size = (y0, y1, height) if side % 2 == 0 else (x0, x1, width)
                fine = axis(lo, hi, size, STEPS[other_level])
                points = {fine[i]: fine[i + 1] for i in range(0, len(fine) - 2, 2)}
            extra.append(points)

        for a, b, c in triangles(xs, ys, extra):
            twice = (b[1] - a[1]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[1] - a[1])
            check(twice > 0, ("翻面或退化", a, b, c))
            area += twice
            total += 1
            for p, q in ((a, b), (b, c), (c, a)):
                if (q, p) in border:
                    border.remove((q, p))
                else:
                    check((p, q) not in border, ("重复边", p, q))
                    border.add((p, q))

    check(area == 2 * 8 * width * 8 * height, "投影面积错误")
    check(total == count(rects, levels), ("预算与实际面数不符", total, levels))
    perimeter = 0
    for (x, y), (u, v) in border:
        check((x == u and x in (0, 8 * width)) or (y == v and y in (0, 8 * height)),
              ("内部裂缝或 T 形接点", (x, y), (u, v)))
        perimeter += abs(x - u) + abs(y - v)
    check(perimeter == 16 * (width + height), "外边界长度错误")
    return total


def profile_errors(path, width, span_cm, bands):
    """在格心比较原始高程与沿左下至右上对角线三角化的粗网格，单位厘米。仅测试统一档位。"""
    raw = path.read_bytes()
    check(width > 0 and raw and len(raw) % (2 * width) == 0, "R16 字节数与宽度不符")
    check(math.isfinite(span_cm) and span_cm > 0, "高程跨度必须为正")
    height = len(raw) // (2 * width)
    rows = [(0, height)] + bands
    check(all(0 <= lo < hi <= height for lo, hi in rows), "行区间超过地图")
    values = memoryview(raw)

    def ground(x, y):
        # R16 首行朝北，逻辑格原点在左下。所有粗档顶点都落在格心或钳制边界。
        col = min(max(0, (x - 4) // 8), width - 1)
        row = min(max(0, (y - 4) // 8), height - 1)
        offset = 2 * ((height - 1 - row) * width + col)
        return struct.unpack_from("<H", values, offset)[0] * span_cm / 65535

    def brackets(size, step):
        # 各块起点都是最粗步长的整数倍，统一档位可以沿全图一次生成。
        points = axis(0, size + 1, size, step)
        for i in range(size):
            pos = 8 * i + 4
            high = bisect_right(points, pos)
            a, b = points[high - 1], points[high]
            yield a, b, (pos - a) / (b - a)

    for step in STEPS[1:]:
        columns = list(brackets(width, step))
        errors = [[] for _ in rows]
        for j, (y0, y1, v) in enumerate(brackets(height, step)):
            line = []
            for i, (x0, x1, u) in enumerate(columns):
                side = ground(x1, y0) if u >= v else ground(x0, y1)
                z = ground(x0, y0) * (1 - max(u, v)) + ground(x1, y1) * min(u, v) + side * abs(u - v)
                line.append(abs(z - ground(8 * i + 4, 8 * j + 4)))
            for (lo, hi), data in zip(rows, errors):
                if lo <= j < hi:
                    data.extend(line)
        for (lo, hi), data in zip(rows, errors):
            data.sort()
            p95 = data[math.ceil(len(data) * .95) - 1]
            print(f"每 {step // 2} 格，行 [{lo}, {hi})，格心误差 P95 {p95:.1f} cm，最大 {data[-1]:.1f} cm")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--r16", type=Path, help="可选的小端 R16 高度数据，首行朝北，每个格心一个值")
    parser.add_argument("--width", type=int, help="逻辑格宽度")
    parser.add_argument("--span-cm", type=float, help="编码高程上限减下限，单位厘米")
    parser.add_argument("--rows", type=int, nargs=2, action="append", default=[], help="可重复指定从南向北的行范围，左闭右开")
    args = parser.parse_args()
    if args.r16 and (args.width is None or args.span_cm is None):
        parser.error("使用 --r16 时需要提供 --width 和 --span-cm")
    if not args.r16 and (args.width is not None or args.span_cm is not None or args.rows):
        parser.error("高度参数需要配合 --r16 使用")
    # 首尾各半格、整除尾块、最窄尾块及短边最后一段的回归样例。
    check(axis(0, 5, 4, 1) == [0, 2, 4, 8, 12, 16, 20, 24, 28, 30, 32], "半格坐标")
    check(axis(64, 129, 128, 16)[-2:] == [1020, 1024], "65 区间尾段")
    check(axis(128, 130, 129, 16) == [1020, 1032], "短尾段")
    layouts = 0
    for level, mask in product(range(1, len(STEPS)), range(16)):
        # 中央块的四边独立选择相同或细一级，实际拼成九块，包含四个交角。
        size = 130
        rects = tiles(size, size)
        levels = dict.fromkeys(rects, level)
        for side, other in enumerate(neighbors((1, 1))):
            levels[other] -= (mask >> side) & 1
        validate(size, size, rects, levels)
        layouts += 1
    for w, h in [(1, 1), (2, 129), (63, 64), (65, 67), (128, 128), (129, 130), (176, 112), (257, 193)]:
        rects = tiles(w, h)
        for focus in (min(rects), max(rects)):
            levels = plan(rects, [focus], 300_000)
            validate(w, h, rects, levels)
            layouts += 1
    print(f"通过 {layouts} 组拓扑检查，四边组合、交角、尾段、面积、朝向、内边配对与预算一致。")

    size = 1024
    rects = tiles(size, size)
    uniform = [count(rects, dict.fromkeys(rects, level)) for level in range(len(STEPS))]
    print(f"{size}² 各档全图显示三角形数 {uniform}")
    check(uniform[1] == 2 * (size + 1) ** 2, "1× 基准")
    levels = plan(rects, [(8, 8)], 3_000_000)
    check(levels[8, 8] == 0 and max(levels.values()) == 4, "近远档覆盖")
    total = validate(size, size, rects, levels)
    print(f"单块升至 2× 并联动邻块，实建 {total:,} 面，各级块数 {sorted(Counter(levels.values()).items())}")
    limited = plan(rects, [(8, 8)], total - 1)
    check(limited[8, 8] == 1, "少一面必须整组回退")
    used = validate(size, size, rects, limited)
    check(used <= total - 1, "预算溢出")
    print(f"预算降至 {total - 1:,} 面，焦点回退至 1×，实建 {used:,} 面。")
    if args.r16:
        profile_errors(args.r16, args.width, args.span_cm, args.rows)


if __name__ == "__main__":
    main()
