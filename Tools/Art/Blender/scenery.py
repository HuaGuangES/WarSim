# Copyright WarSim Team. All Rights Reserved.
"""为通用范例生成一套可拆用的林野与聚落模型。

从 Blender 的后台新进程运行，双横线后的第一个参数是生成目录。内部造型坐标
使用左右、进深、高度，导出时绕竖轴旋转，将正面统一到 Blender 的正 X。
"""

from contextlib import contextmanager
import json
import math
from pathlib import Path
import random
import sys

import bpy
from mathutils import Matrix, Vector


# 同一套色板贯穿聚落、独立景物与标记。颜色均为 sRGB，写入 Blender 前才转线性。
WALL = "#F5DDB3"
STONE = "#A39780"
SHALE = "#505263"
DARK = "#242C39"
CLAY = "#CC6243"
WOOD = "#774333"
OAK = "#AE6A3D"
FIR = "#1C655A"
LEAF = "#80A740"
JADE = "#238784"
GOLD = "#F6AF41"
STRAW = "#EBC054"
EMBER = "#FF5724"
TAU = math.tau


def tint(color, factor):
    """偏亮时混入一点米黄色，避免明面直接溢出。"""
    channels = bytes.fromhex(color[1:])
    return "#" + bytes(round(min(255, c * factor)) for c in channels).hex().upper()


def linear(color):
    def channel(value):
        value /= 255
        return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4
    return tuple(channel(i) for i in bytes.fromhex(color[1:])) + (1.0,)


class Model:
    """在 CPU 端构造闭合棱台、折面和杆件，每件景物只生成一个 Blender 网格。"""

    def __init__(self, name):
        self.name = name
        self.points = []
        self.faces = []
        # 单资产种子可保证修改某一座房屋时不影响其他模型的枝叶分布。
        self.rng = random.Random(name)
        self.transform = Matrix.Identity(4)

    @contextmanager
    def group(self, center, angle=0, scale=1):
        """临时切换局部坐标，便于拼装院落，房屋门窗随整体旋转。"""
        previous = self.transform
        self.transform = (previous @ Matrix.Translation(center)
                          @ Matrix.Rotation(angle, 4, 'Z') @ Matrix.Scale(scale, 4))
        try:
            yield
        finally:
            self.transform = previous

    def patch(self, points, faces):
        offset = len(self.points)
        for point in points:
            x, y, z = self.transform @ Vector(point)
            self.points.append([round(-y, 5), round(x, 5), round(z, 5)])
        for indices, color in faces:
            for j in range(1, len(indices) - 1):
                self.faces.append([offset + indices[0], offset + indices[j],
                                   offset + indices[j + 1], color])

    def rings(self, levels, color, noise=0):
        """逐层环接，顶底封口。各圈统一逆时针，四边形在此拆分，保持两端三角化一致。"""
        n = len(levels[0])
        last = (len(levels) - 1) * n
        colors = [color] * (len(levels) - 1) if isinstance(color, str) else color
        faces = [(list(reversed(range(n))), tint(colors[0], 0.75)),
                 (list(range(last, last + n)), tint(colors[-1], 1.05))]
        for layer in range(len(levels) - 1):
            for i in range(n):
                a = layer * n + i
                b = layer * n + (i + 1) % n
                factor = self.rng.uniform(1 - noise, 1 + noise) if noise else 1
                faces.append(([a, b, b + n, a + n], tint(colors[layer], factor)))
        self.patch([p for level in levels for p in level], faces)

    def block(self, center, size, color, taper=1):
        x, y, z = center
        w, d, h = size
        levels = [[(x + i * f * w / 2, y + j * f * d / 2, z + k * h / 2)
                   for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
                  for f, k in ((1, -1), (taper, 1))]
        self.rings(levels, color)

    def rod(self, start, end, radius, color, top=None, n=6, noise=0):
        a = Vector(start)
        b = Vector(end)
        orient = (b - a).to_track_quat('Z', 'Y')
        rim = [orient @ Vector((math.cos(i * TAU / n), math.sin(i * TAU / n), 0))
               for i in range(n)]
        self.rings([[a + p * radius for p in rim],
                    [b + p * (radius if top is None else top) for p in rim]], color, noise)

    def boulder(self, center, size, color, n=7, irregular=0.18):
        """逐圈错相的岩面。上下圈收口，最大宽度落在中低位，避免形成光滑球体。"""
        x, y, z = center
        rx, ry, rz = size
        levels = []
        phase = self.rng.random() * TAU
        for height, factor in ((-1, .55), (-.42, 1), (.48, .89), (1, .46)):
            ring = []
            phase += .18
            for i in range(n):
                u = phase + i * TAU / n
                r = factor * self.rng.uniform(1 - irregular, 1 + irregular)
                ring.append((x + rx * r * math.cos(u), y + ry * r * math.sin(u),
                             z + rz * height))
            levels.append(ring)
        self.rings(levels, color, .105)

    def save(self, root):
        # 交换文件直接保存图形几何与面色，不含审片用的相机、灯光和陈列缩放。
        referenced = set()
        edges = set()
        assert min(v[2] for v in self.points) == 0, self.name
        for i, j, k, color in self.faces:
            a, b, c = (Vector(self.points[t]) for t in (i, j, k))
            assert (b - a).cross(c - a).length > 1e-8, (self.name, i, j, k)
            referenced.update((i, j, k))
            # 每个棱台独立闭合，检测漏面、重复边和局部绕序反转。
            for edge in ((i, j), (j, k), (k, i)):
                assert edge not in edges, (self.name, edge)
                edges.add(edge)
        assert all((j, i) in edges for i, j in edges), self.name
        assert len(referenced) == len(self.points) and len(self.faces) <= 5000, (self.name, len(self.faces))
        mesh = bpy.data.meshes.new(self.name)
        mesh.from_pydata(self.points, [], [f[:3] for f in self.faces])
        if mesh.validate():
            raise ValueError("网格存在无效拓扑 " + self.name)
        # 面独立着色，保留低多边形轮廓。一个共享材质即可展示整套模型。
        attr = mesh.color_attributes.new(name="Palette", type='BYTE_COLOR', domain='CORNER')
        for poly, face in zip(mesh.polygons, self.faces):
            rgba = linear(face[3])
            for corner in poly.loop_indices:
                attr.data[corner].color = rgba
        mesh.update()
        print(self.name, len(self.points), len(self.faces), flush=True)
        data = {"name": self.name, "vertices": self.points, "faces": self.faces}
        (root / (self.name + ".json")).write_text(
            json.dumps(data, separators=(",", ":")) + "\n", encoding="utf-8")
        return mesh


def pine(m):
    m.rod((0, 0, 0), (0, 0, 4.7), .24, WOOD, .095, 8, .13)
    for i in range(6):
        u = TAU * i / 6
        m.rod((0, 0, .5), (.51 * math.cos(u), .51 * math.sin(u), .035), .15, WOOD, .032, 5)
    # 枝层交错，最低的轮生枝向下垂，顶部逐层收紧并提亮。
    for i, (base, width, h, color) in enumerate([
            (.98, 1.45, 2.24, "#1F5449"), (1.79, 1.31, 2.17, FIR),
            (2.62, 1.12, 1.96, "#30836A"), (3.52, .9, 1.75, "#46936C"),
            (4.29, .66, 1.71, "#75A957")]):
        layers = []
        for dz, f in ((0, .93), (.12, 1), (.42, .51), (1, .025)):
            ring = []
            for j in range(16):
                u = TAU * j / 16 + i * .59
                r = f * width * (1 if j % 2 else .73)
                z = base + dz * h + (.15 if j % 2 == 0 and dz < .2 else 0)
                ring.append((r * math.cos(u), r * math.sin(u), z))
            layers.append(ring)
        m.rings(layers, color, .10)


def oak(m):
    m.rod((0, 0, 0), (0, 0, 1.6), .42, WOOD, .3, 8, .15)
    m.rod((.12, 0, 1.45), (-.13, .15, 3.9), .31, WOOD, .13, 7, .1)
    for j in range(7):
        u = TAU * j / 7
        dx, dy = math.cos(u), math.sin(u)
        m.rod((.05, 0, .75), (.87 * dx, .87 * dy, .073), .22, WOOD, .042, 5)
        z = 2.94 + .34 * math.sin(u * 3)
        mid = (.82 * dx, .82 * dy, z - .77)
        m.rod((.09, 0, 1.18 + .16 * (j % 3)), mid, .18, WOOD, .122, 6)
        m.rod(mid, (1.52 * dx, 1.52 * dy, z), .129, WOOD, .076, 6)
        m.boulder((1.41 * dx, 1.41 * dy, z), (1.12, 1.08, .99),
                  ("#609440", LEAF, "#9DB547", "#509244")[j % 4], 7)
    for j in range(3):
        u = TAU * j / 3
        m.boulder((.77 * math.cos(u), .77 * math.sin(u), 3.94),
                  (1.13, 1.17, 1.01), ("#ACBE43", "#8DB342", "#BFCF5C")[j])


def rocks(m):
    for x, y, w, d, h, color in (
            (-.58, .4, 1.29, .89, 1.85, "#838792"), (.87, .16, .95, .88, 1.22, "#969698"),
            (-1.11, -.71, .71, .59, .68, "#A09D99"), (.26, -.77, .66, .5, .56, "#858993"),
            (1.61, -.59, .37, .32, .39, STONE)):
        m.boulder((x, y, h / 2), (w, d, h / 2), color)
        m.boulder((x - .03, y, h * .95), (.46 * w, .44 * d, h * .069), "#899957", 6)


def campfire(m):
    for i in range(11):
        u = TAU * i / 11
        m.boulder((.66 * math.cos(u), .66 * math.sin(u), .13), (.19, .18, .13),
                  (STONE, SHALE, "#858089")[i % 3], 5)
    for i in range(6):
        with m.group((0, 0, 0), i * TAU / 6):
            m.rod((0, -.55, .14), (.11, .26, .45), .105, WOOD, n=7)
            m.rod((0, -.57, .134), (0, -.55, .14), .08, OAK, n=6)
            x = .23
            h = (.81, 1.29, .93, 1.04, .9, 1.15)[i]
            # 明暗层在同一圈处换色，以免倾斜的小火舌在交界处露出端面。
            levels = []
            for dx, y, z, radius in ((0, 0, .27, .13), (-.02, 0, .54, .21),
                                      (.04, .02, h * .84, .1), (.14, .08, h, .012)):
                levels.append([(x + dx + radius * math.cos(a * TAU / 6),
                                y + radius * math.sin(a * TAU / 6), z) for a in range(6)])
            m.rings(levels, (EMBER, "#FF8A20", GOLD))
    m.rod((0, 0, .28), (.07, 0, 1.03), .32, "#FFDA5D", .21, 7)
    for x, y, z in ((-.36, -.1, 1.38), (.26, -.23, 1.28), (.14, .11, 1.6), (.52, 0, 1.21)):
        m.rod((x, y, z), (x - .028, y, z + .088), .033, GOLD, .005, 4)
    m.rod((.07, 0, 1.01), (-.1, .03, 1.56), .21, "#FFF288", .017, 7)


def palisade(m):
    for i in range(15):
        x = (i - 7) * .328
        z = 2.15 + m.rng.uniform(-.11, .11)
        m.rod((x, 0, 0), (x, 0, z), .169, tint(OAK, .81 + m.rng.random() * .3), n=7, noise=.09)
        m.rod((x, 0, z), (x, 0, z + .29), .17, "#E5AE66", .035, 7, .11)
    for s in (-1, 1):
        for z in (.5, 1.58):
            m.block((0, s * .16, z), (4.98, .145, .17), WOOD)
        for x in (-1.96, 0, 1.96):
            m.rod((x, s * .215, .08), (x, s * .215, 2), .154, WOOD, n=8)
            for z in (.48, .54, 1.55, 1.61):
                m.rod((x, s * .21, z), (x, s * .21, z + .043), .168, STRAW, n=9)
            m.rod((x, s * .72, .065), (x, s * .235, 1.52), .115, OAK, n=6)


def dam(m):
    # 深色木板暗示常水位，端部和中缝以石垛分隔，顶部设置可辨认的检修步道。
    for k in range(10):
        z = .15 + k * .286
        m.block((0, 0, z), (7.14, .69, .277), tint(WOOD if k < 4 else OAK, .93 + k % 4 * .05))
    for x in (-3.55, 0, 3.55):
        for i in range(6):
            m.block((x, 0, .25 + .5 * i), (1.08 - .08 * i, 2.96 - .25 * i, .495),
                    tint(STONE, .85 + i % 3 * .073), .91)
        m.block((x, 0, 3.09), (.84, 1.8, .22), WALL)
    for x in (-2.5, -1.1, 1.1, 2.5):
        for s in (-1, 1):
            m.block((x, s * .4, 1.45), (.26, .29, 2.9), WOOD)
            m.rod((x, 1.35 * s, .11), (x, .46 * s, 2.27), .168, OAK, n=5)
            for z in (.31, 2.58):
                m.block((x, s * .4, z), (.29, .33, .135), SHALE)
                m.rod((x, s * .55, z), (x, s * .61, z), .049, GOLD)
    for x in (-1.78, 1.78):
        m.block((x, 0, 2.935), (2.96, 1.25, .18), "#C38B51")
        for p in (-1.15, 0, 1.15):
            m.block((x + p, .54, 3.26), (.14, .14, .72), WOOD)
        m.block((x, .54, 3.56), (2.77, .16, .104), CLAY)


def banner(m):
    m.boulder((0, 0, .13), (.41, .36, .13), SHALE, 6)
    m.rod((0, 0, .15), (0, 0, 3.84), .073, WOOD, .054, 9)
    m.rod((-.77, 0, 3.53), (.77, 0, 3.53), .058, OAK, n=8)
    m.rod((0, 0, 3.74), (0, 0, 4.03), .13, GOLD, .016, 6)
    for x in (-.77, .77):
        m.rod((.97 * x, 0, 3.53), (1.08 * x, 0, 3.53), .087, GOLD, n=7)
    for x in (-.55, -.28, .28, .55):
        m.block((x, -.062, 3.481), (.102, .102, .213), "#BF3C27")
        m.block((x, -.119, 3.526), (.082, .021, .076), GOLD)
    # 布面按纬线缓慢起伏，下摆开叉。用薄实体展示正反两面，默认材质也能从背面看到。
    xs = [-.62, -.56, -.33, -.19, 0, .19, .33, .56, .62]
    zs = [1.35, 1.94, 2.19, 2.33, 2.52, 2.71, 2.85, 3.109, 3.45]
    points, faces = [], []
    n = len(xs)
    for side in (-1, 1):
        base = len(points)
        for j, z in enumerate(zs):
            for i, x in enumerate(xs):
                fall = (3.45 - z) * .49
                x = x * (.073 if j in (2, 6) and 2 <= i <= 6 else .55 if j in (3, 5) and 2 <= i <= 6 else 1)
                points.append((x + .19 * fall * fall,
                               -.1 - fall * (.26 + .086 * math.sin(z * 5 + x * 3)) + side * .011,
                               z + (.46 * (1 - abs(x / .62)) if not j else 0)))
                a = base + j * n + i
                if i and j:
                    color = GOLD if i in (1, 8) or j == 8 else "#C43D25"
                    if 3 <= j <= 6 and 3 <= i <= 6:
                        color = GOLD if j in (4, 5) and i in (4, 5) else WALL
                    face = [a - n - 1, a - n, a, a - 1]
                    faces.append((face if side < 0 else face[::-1], color))
    # 缝合外缘，确保布面没有裸露的开边。
    edge = list(range(n - 1)) + list(range(n - 1, n * n - 1, n))
    edge += list(range(n * n - 1, n * n - n, -1)) + list(range(n * n - n, 0, -n))
    for i, a in enumerate(edge):
        b = edge[(i + 1) % len(edge)]
        faces.append(([b, a, a + n * n, b + n * n], GOLD))
    m.patch(points, faces)


def roof(m, width, depth, z, h, color=JADE, ribs=True):
    """折线坡屋顶。檐口、主坡与压脊连续收分，正脊和四条垂脊保留清晰金色收头。"""
    x, y = width / 2, depth / 2
    ridge = max(width * .12, x - y * .8)
    corners = [(-1, -1), (1, -1), (1, 1), (-1, 1)]
    m.block((0, 0, z - .08 * h), (width * .94, depth * .94, .19 * h), WOOD)
    levels = []
    for a, b, c in ((1, 1, 0), (1, 1, .1), (.61, .61, .315), (0, .034, 1)):
        radius = ridge + (x - ridge) * a
        levels.append([(i * radius, j * b * y, z + c * h) for i, j in corners])
    m.rings(levels, color, .065)
    m.block((0, 0, z + h), (ridge * 2.22, .16 * h, .16 * h), tint(color, .69))
    for s in (-1, 1):
        m.block((ridge * 1.13 * s, 0, z + h * 1.02), (.12 * h, .18 * h, .22 * h), GOLD)
    if ribs:
        for k in range(4):
            for a, b in ((1, 2), (2, 3)):
                m.rod(levels[a][k], levels[b][k], .064 * h, tint(color, .69), n=5)
            p = levels[1][k]
            m.block(p, (.135 * h, .135 * h, .15 * h), GOLD)
        for s in (-1, 1):
            for i in range(-3, 4):
                # 前后檐亮暗相间的瓦垄，在俯视镜头下仍能分辨层次。
                u = i / 4
                for a, b in ((1, 2), (2, 3)):
                    strip = [(u * levels[k][2][0], s * levels[k][2][1], levels[k][2][2])
                             for k in (a, b)]
                    m.rod(*strip, .018 * h, tint(color, 1.17), n=4)


def house(m, w, d, h, color=JADE, ribs=False, entrance=True):
    """门廊收在屋檐以内，四面另加梁柱，三向旋转后都能作为聚落的一部分。"""
    m.block((0, 0, .11 * h), (w + .24, d + .24, .22 * h), STONE, .97)
    m.block((0, 0, .58 * h), (w, d, .8 * h), WALL)
    for s in (-1, 1):
        for t in (-1, 1):
            m.block((w * .49 * s, d * .49 * t, .57 * h), (.18, .18, .91 * h), CLAY)
        m.block((0, d * .5 * s, h * .88), (w, .14, h * .085), WOOD)
        m.block((w * .5 * s, 0, h * .88), (.14, d, h * .085), WOOD)
        for k in (-1, 1):
            m.block((w * .5 * s, d * .21 * k, .57 * h), (.04, d * .247, h * .37), DARK)
            m.block((w * .51 * s, d * .21 * k, .36 * h), (.11, d * .29, h * .076), OAK)
            m.block((w * .51 * s, d * .21 * k, .57 * h), (.08, .07, h * .37), OAK)
    for i in (-1, 1):
        m.block((w * .296 * i, -d * .5, .56 * h), (w * .168, .066, .38 * h), DARK)
        m.block((w * .296 * i, -d * .5 - .027, .56 * h), (.082, .075, .38 * h), OAK)
        m.block((w * .296 * i, -d * .5 - .03, .35 * h), (w * .198, .13, .062 * h), OAK)
    if entrance:
        m.block((0, -d * .5 - .06, .39 * h), (w * .245, .13, .78 * h), WOOD)
        m.block((0, -d * .5 - .11, .4 * h), (.064, .08, .71 * h), DARK)
        m.block((0, -d * .5 - .16, .075 * h), (w * .36, .42, .15 * h), STONE)
        m.block((0, -d * .5 - .08, .81 * h), (w * .33, .21, .092 * h), CLAY)
    roof(m, w * 1.21, d * 1.25, h, d * .392, color, ribs)


def arch(m, width, depth, height):
    """石拱内缘用等角度分段，外缘齐平至承台，保留贯通的门洞。"""
    r = width * .232
    sill = height - r - .32
    for s in (-1, 1):
        m.block((s * (width / 2 + r) / 2, 0, height / 2), (width / 2 - r, depth, height), STONE)
        m.block((s * (width / 2 + r) / 2, 0, .18), (width / 2 - r + .12, depth + .19, .36), SHALE)
        m.block((s * r * 1.107, 0, sill / 2), (r * .21, depth + .17, sill), WALL)
    for k in range(10):
        a, b = [math.pi * i / 10 for i in (k, k + 1)]
        x1, x2 = r * math.cos(a), r * math.cos(b)
        z1, z2 = sill + r * math.sin(a), sill + r * math.sin(b)
        m.rings([[(x1, -depth / 2, z1), (x1, depth / 2, z1), (x2, depth / 2, z2), (x2, -depth / 2, z2)],
                 [(x1, -depth / 2, height), (x1, depth / 2, height),
                  (x2, depth / 2, height), (x2, -depth / 2, height)]], STONE)
        m.rings([[(p * math.cos(u), y, sill + p * math.sin(u))
                  for u, y in ((a, -depth / 2 - .1), (a, depth / 2 + .1),
                               (b, depth / 2 + .1), (b, -depth / 2 - .1))]
                 for p in (r, r * 1.22)], WALL if k % 2 else "#D8C5A4")
    m.block((0, 0, height + .06), (width + .26, depth + .3, .17), SHALE)


def curtain(m, span, depth, h):
    m.block((0, 0, h / 2), (span, depth, h), STONE, .94)
    m.block((0, 0, .2), (span, depth + .18, .4), SHALE)
    m.block((0, 0, h), (span, depth + .12, .21), WALL)
    count = max(2, round(span / 1.25))
    for i in range(count):
        pos = (i + .5) * span / count - span / 2
        m.block((pos, -depth * .32, h + .36), (span * .57 / count, .46, .54), WALL)


def gate(m):
    arch(m, 5.2, 3.2, 3.64)
    for s in (-1, 1):
        with m.group((s * 3.8, 0, 0)):
            curtain(m, 2.49, 2.36, 2.86)
            m.block((0, -1.16, 1.28), (.52, .41, 2.56), SHALE, .85)
            m.block((0, -1.4, 1.6), (.65, .06, 1.24), CLAY)
            m.block((0, -1.45, 1.6), (.33, .07, .33), GOLD)
    with m.group((0, 0, 3.76)):
        house(m, 5.03, 3.09, 1.91, JADE, True, False)
    for s in (-1, 1):
        m.rod((1.83 * s, -1.74, 3.42), (1.83 * s, -1.74, 4.29), .056, WOOD)
        m.rod((1.83 * s, -1.74, 3.36), (1.83 * s, -1.74, 3.85), .19, GOLD, n=8)


def citadel(m):
    # 中轴从城门引到层叠主楼，四角塔压住墙体接缝，后方塔楼略高。
    m.block((0, 0, .18), (18.26, 16.06, .36), SHALE, .977)
    m.block((0, 0, .4), (17.71, 15.65, .12), "#CBA469")
    m.block((0, -3.76, .48), (3.12, 7.4, .06), WALL)
    for s in (-1, 1):
        with m.group((s * 7.58, 0, .45), s * math.pi / 2):
            curtain(m, 12.7, 1.48, 2.17)
        with m.group((s * 4.91, -6.68, .45)):
            curtain(m, 4.74, 1.48, 2.17)
        for t in (-1, 1):
            with m.group((s * 7.49, t * 6.49, .45)):
                h = 3.98 if t > 0 else 3.05
                m.block((0, 0, h / 2), (2.95, 2.97, h), STONE, .84)
                m.block((0, 0, h), (2.84, 2.89, .29), SHALE)
                m.block((0, 0, h + .67), (2.37, 2.38, 1.23), CLAY)
                for w in (-1, 1):
                    m.block((0, w * 1.19, h + .74), (1.44, .06, .48), DARK)
                    m.block((w * 1.19, 0, h + .74), (.06, 1.46, .48), DARK)
                    m.block((0, w * 1.21, h * .61), (.206, .07, .86), DARK)
                    m.block((w * 1.2, 0, h * .61), (.07, .206, .86), DARK)
                m.block((0, 0, .24), (3.11, 3.12, .48), SHALE)
                roof(m, 3.47, 3.47, h + 1.28, 1.29, ribs=False)
    with m.group((0, 6.78, .45), math.pi):
        curtain(m, 14.8, 1.48, 2.17)
    with m.group((0, -6.58, .38)):
        arch(m, 5.39, 2.28, 3.26)
        m.block((0, 0, 3.86), (4.83, 2.16, 1.02), CLAY)
        for x in (-1.45, 0, 1.45):
            m.block((x, -1.11, 3.85), (1, .19, .44), DARK if x else GOLD)
        for x in (-1.92, 1.92):
            m.block((x, -1.21, 2.31), (.72, .15, 1.67), CLAY)
            m.block((x, -1.31, 2.44), (.32, .06, .41), GOLD)
        roof(m, 6.03, 2.98, 4.36, 1.13)
    with m.group((0, 1.39, .45)):
        m.block((0, 0, .79), (10, 7.79, 1.58), STONE, .86)
        for k in range(4):
            m.block((0, -4.74 + k * .4, .2 + .18 * k), (3.42, 1.18, .4 + .36 * k), WALL)
        with m.group((0, 0, 1.58)):
            house(m, 8.4, 6.6, 2.58)
        with m.group((0, 0, 5.22)):
            house(m, 5.72, 4.47, 2.25, "#286660", True, False)
        roof(m, 4.65, 3.45, 8.95, 1.42)
        m.rod((0, 0, 10.26), (0, 0, 11.16), .23, GOLD, .035, 6)


def village(m):
    m.block((0, 0, .13), (11.24, 9.07, .26), "#938451", .969)
    m.block((0, 0, .265), (10.81, 8.78, .095), "#ADB459")
    m.block((.33, -.17, .317), (1.17, 8.46, .025), "#E1C185")
    m.block((0, -.18, .317), (10.49, .98, .03), "#E1C185")
    for x, y, w, d, h, a, color in (
            (-2.27, 2.08, 4.04, 3.16, 2.92, -.06, JADE),
            (2.76, 2.1, 3.14, 2.77, 2.11, -.14, CLAY),
            (-2.71, -2.07, 2.83, 2.47, 2, .24, "#347374"),
            (3.11, -2.25, 3.04, 2.29, 1.89, .12, "#C4813E")):
        with m.group((x, y, .32), a):
            house(m, w, d, h, color)
    for x, y, scale in ((-4.59, 2.74, .46), (4.67, 2.97, .58), (-4.62, -.94, .39)):
        with m.group((x, y, .3), scale=scale):
            m.rod((0, 0, 0), (0, 0, 4.3), .32, WOOD)
            for i in range(3):
                m.rod((0, 0, 1.4 + .99 * i), (0, 0, 3.87 + i), 1.6 - .34 * i,
                      (FIR, "#609A4B", LEAF)[i], .06, 7, .11)


def farm(m):
    m.block((0, 0, .155), (9, 6, .31), "#AC7A49", .98)
    m.block((0, 0, .316), (8.82, 5.81, .048), "#C6A756")
    for x in (-2.08, 2.08):
        m.block((x, -.17, .359), (3.87, 4.81, .1), "#784835")
        for k in range(7):
            row = x - 1.64 + .54 * k
            m.block((row, -.17, .43), (.39, 4.71, .13), "#AC7346", .76)
            # 用逐垄色泽差和植株高度差打散重复，轮廓在战略视角仍可读。
            height = m.rng.uniform(.32, .53)
            grain = x < 0
            m.block((row, -.17, .47 + height / 2), (.29, 4.59, height),
                    tint("#ABB437" if grain else "#489058", m.rng.uniform(.9, 1.1)), .91)
            for j in range(8):
                pos = (row, -2.18 + j * .57, .47 + height)
                m.rod(pos, (row + .055, pos[1], pos[2] + m.rng.uniform(.23, .46)),
                      .234, STRAW if grain else LEAF, .119, 6, .095)
    for x in (-4.23, 4.23):
        for y in (-2.55, 0, 2.58):
            m.block((x, y, .84), (.16, .16, 1.02), OAK)
        m.block((x, 0, .97), (.12, 5.31, .18), WOOD)
    for x in (-3.91, -2.77):
        m.rod((x, 2.24, .34), (x, 2.24, 1.43), .56, STRAW, .52, 10, .08)
        m.rod((x, 2.24, 1.42), (x, 2.24, 2.04), .59, "#DB8E37", .11, 10)
        m.rod((x, 2.24, .97), (x, 2.24, 1.07), .55, OAK, n=10)


def workshop(m):
    m.block((0, 0, .115), (7.09, 6.06, .23), STONE, .98)
    with m.group((.37, .56, .23)):
        house(m, 4.56, 3.49, 2.86, JADE, True)
    # 屋后方烟囱与侧面大轮是远看时工坊区别于民居的两个特征。
    m.block((1.66, 1.52, 2.43), (1.17, 1.1, 4.81), "#B55E44", .66)
    m.block((1.66, 1.52, 4.86), (.96, .94, .33), WALL)
    m.block((1.66, 1.52, 5.03), (.58, .56, .05), DARK)
    for x in (-1.61, 2.35):
        m.block((x, -2.61, 1.24), (.178, .172, 2.05), WOOD)
    for k in range(7):
        x = .37 + (k - 3) * .64
        m.rod((x, -1.14, 2.8), (x, -2.75, 2.22), .083, OAK, n=4)
        m.rings([[(x + dx, y, z + dz) for dx, y, z in (
                  (-.32, -2.84, 2.23), (.32, -2.84, 2.23),
                  (.32, -1.08, 2.87), (-.32, -1.08, 2.87))] for dz in (0, .075)],
                CLAY if k % 2 == 0 else WALL)
        m.block((x, -2.82, 2.15), (.638, .07, .24), CLAY if k % 2 == 0 else WALL)
    for x, y, z in ((1.35, -2.32, .54), (2, -2.33, .54), (1.61, -2.32, 1.17)):
        m.block((x, y, z), (.62, .61, .62), OAK)
        for dx in (-.23, .23):
            m.block((x + dx, y, z), (.062, .65, .66), WOOD)
    with m.group((-2.54, .25, 1.7)):
        m.rod((-.68, 0, 0), (.75, 0, 0), .224, WOOD, n=10)
        m.rod((-.72, 0, 0), (-.68, 0, 0), .145, GOLD, n=8)
        for i in range(12):
            u, v = TAU * i / 12, TAU * (i + 1) / 12
            y, z = 1.2 * math.cos(u), 1.2 * math.sin(u)
            for x in (-.35, .35):
                m.rod((x, y, z), (x, 1.2 * math.cos(v), 1.2 * math.sin(v)), .132, WOOD, n=6)
                if i % 2 == 0:
                    m.rod((x, 0, 0), (x, y, z), .089, OAK, n=5)
            m.rod((-.42, y, z), (.42, y, z), .18, OAK, n=4)


def display_material():
    material = bpy.data.materials.new("M_Palette")
    nodes = material.node_tree.nodes
    colors = nodes.new("ShaderNodeVertexColor")
    colors.layer_name = "Palette"
    colors.location = (-520, 250)
    shader = nodes.get("Principled BSDF")
    shader.inputs["Roughness"].default_value = .86
    material.node_tree.links.new(colors.outputs["Color"], shader.inputs["Base Color"])
    return material


def studio(scene, catalog, source):
    """正交相机在地平面上方观察。陈列用链接对象单独缩放，保留一套原尺寸源网格。"""
    coll = bpy.data.collections.new("Studio")
    scene.collection.children.link(coll)
    source.hide_render = True
    camera = bpy.data.objects.new("Catalog", bpy.data.cameras.new("Catalog"))
    coll.objects.link(camera)
    camera.data.type = 'ORTHO'
    camera.data.ortho_scale = 16
    axis = Vector((10, -6.8, 8.7)).normalized()
    rotation = (-axis).to_track_quat('-Z', 'Y')
    camera.location = 41 * axis
    camera.rotation_euler = rotation.to_euler()
    scene.camera = camera
    right, up = rotation @ Vector((1, 0, 0)), rotation @ Vector((0, 1, 0))
    far = Vector((up.x, up.y, 0))
    far = far / far.dot(up)

    ink = bpy.data.materials.new("Ink")
    nodes = ink.node_tree.nodes
    emission = nodes.new("ShaderNodeEmission")
    emission.inputs["Color"].default_value = linear("#3B484A")
    ink.node_tree.links.new(emission.outputs[0], nodes.get("Material Output").inputs[0])

    for i, obj in enumerate(catalog):
        x, y = (i % 4 - 1.5) * 4, (1 - i // 4) * 3.51
        # 以实际顶点投影拟合审片框，细长物件不因包围盒空角缩得过小。
        px = [right.dot(v.co) for v in obj.data.vertices]
        py = [up.dot(v.co) for v in obj.data.vertices]
        scale = min(3.45 / (max(px) - min(px)), 2.61 / (max(py) - min(py)))
        copy = bpy.data.objects.new("View_" + obj.name, obj.data)
        coll.objects.link(copy)
        copy.scale = (scale,) * 3
        copy.location = (right * (x - (max(px) + min(px)) * scale / 2)
                         + far * (y + .22 - (max(py) + min(py)) * scale / 2))
        label = bpy.data.curves.new(obj.name, type='FONT')
        label.body = obj.name.upper()
        label.align_x = 'CENTER'
        label.align_y = 'CENTER'
        label.size = .183
        label.offset = .002
        label.space_character = 1.32
        label.materials.append(ink)
        text = bpy.data.objects.new("Label_" + obj.name, label)
        coll.objects.link(text)
        text.location = right * x + up * (y - 1.444) + 19 * axis
        text.rotation_euler = rotation.to_euler()
        text.visible_shadow = False

    plane = bpy.data.meshes.new("Background")
    plane.from_pydata([(-30, -30, -.01), (30, -30, -.01), (30, 30, -.01), (-30, 30, -.01)],
                      [], [(0, 1, 2, 3)])
    paper = bpy.data.materials.new("Paper")
    paper.node_tree.nodes.get('Principled BSDF').inputs['Base Color'].default_value = linear('#EAE4D5')
    plane.materials.append(paper)
    coll.objects.link(bpy.data.objects.new("Background", plane))
    light = bpy.data.lights.new("Key", 'SUN')
    light.energy = 3.05
    light.angle = .21
    light.color = (1, .915, .792)
    sun = bpy.data.objects.new("Key", light)
    coll.objects.link(sun)
    sun.rotation_euler = Vector((-2, 4, -8)).to_track_quat('-Z', 'Y').to_euler()
    scene.world = bpy.data.worlds.new("Day")
    sky = scene.world.node_tree.nodes.get("Background")
    sky.inputs["Color"].default_value = (.695, .81, 1, 1)
    sky.inputs["Strength"].default_value = .82
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 12
    scene.cycles.max_bounces = 3
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 1920
    scene.render.resolution_y = 1280
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'PNG'
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.look = 'AgX - Medium High Contrast'
    coll.hide_viewport = True


def main():
    if not bpy.app.background or "--" not in sys.argv:
        raise RuntimeError("请使用 Blender 后台新进程，双横线后指定输出目录。")
    output = Path(sys.argv[sys.argv.index("--") + 1]).resolve()
    output.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.preferences.filepaths.save_version = 0
    scene = bpy.context.scene
    source = bpy.data.collections.new("Scenery")
    scene.collection.children.link(source)
    material = display_material()
    objects = []
    for i, build in enumerate((citadel, gate, village, workshop, dam, palisade,
                               farm, banner, oak, pine, rocks, campfire)):
        model = Model(build.__name__.capitalize())
        build(model)
        mesh = model.save(output)
        mesh.materials.append(material)
        obj = bpy.data.objects.new(model.name, mesh)
        source.objects.link(obj)
        obj.location = ((i // 4 - 2) * 14, (i % 4 - 1.5) * 17, 0)
        objects.append(obj)
    studio(scene, objects, source)
    # 打开美术源文件时显示角点颜色，视口适配原尺寸陈列。
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type == 'VIEW_3D':
                space = area.spaces.active
                space.shading.color_type = 'VERTEX'
                space.region_3d.view_distance = 66
                space.region_3d.view_location = Vector((-12, 0, 0))
                space.region_3d.view_rotation = scene.camera.rotation_euler.to_quaternion()
    scene.render.filepath = "//Scenery.png"
    bpy.ops.wm.save_as_mainfile(filepath=str(output / "Scenery.blend"), compress=True)
    bpy.ops.render.render(write_still=True)


if __name__ == "__main__":
    main()
