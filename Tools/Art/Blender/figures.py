# Copyright WarSim Team. All Rights Reserved.
"""制作七件微缩人物范例。由 Blender 5.3 后台执行，-- 后只需传入目标目录。

坐标约定为米、X 向前、Z 向上，人物左右沿 Y 轴对称。低模采用硬边分件着色，
同一个顶点序列供预览网格、蒙皮、顶点动画采样共用。此脚本无需下载任何外部素材。
"""

import json
import math
import sys
from pathlib import Path

import bpy
from mathutils import Vector, Euler

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from figure_motion import CLIPS, SAMPLES, sample


# 色板保持大色块和窄高光边。team 是交换文件中唯一交给运行时替换的颜色。
TEAM = "team"
TEAL = "#198786"
IVORY = "#fae2ad"
GOLD = "#ebae52"
BRASS = "#b46b32"
DARK = "#232237"
STEEL = "#394660"
LIGHT = "#65758a"
RED = "#c34232"
WINE = "#702833"
LEATHER = "#6a392c"
BELT = "#a45431"
SKIN = "#d98b60"
HAIR = "#32242b"
HORSE = "#a55536"

PI = math.pi
V = Vector


class Figure:
    """构件均使用绑定姿态的全局坐标。每个顶点只归属一根骨骼，两端相交遮住关节缝隙。"""

    def __init__(self, name):
        self.name = name
        self.vertices = []
        self.faces = []
        self.joints = {}
        self.owners = []
        self.joint('Root', None, (0, 0, 0))

    def joint(self, name, parent, point):
        assert parent is None or parent in self.joints
        assert name not in self.joints
        self.joints[name] = (parent, V(point))
        self.use(name)

    def use(self, name):
        assert name in self.joints
        self.active = name

    def face(self, ids, color):
        for b, c in zip(ids[1:], ids[2:]):
            self.faces.append([ids[0], b, c, color])

    def rings(self, rows, colors, sides=8, axis="Z", phase=0.5):
        """按截面序列连接有厚度的封闭构件。行格式 (高度, 中心横, 中心纵, 半宽, 半深)。

        X 向构件的截面位于 YZ，Y 向构件位于 ZX，各自保持右手系。
        接缝按同一角度采样以避免扭曲。四边形固定沿同一对角线拆分。
        """
        if isinstance(colors, str):
            colors = [colors] * (len(rows) - 1)
        assert len(colors) == len(rows) - 1
        offset = len(self.vertices)
        for h, a, b, w, d in rows:
            for i in range(sides):
                t = (i + phase) * 2 * PI / sides
                u = a + w * math.cos(t)
                v = b + d * math.sin(t)
                xyz = (u, v, h) if axis == "Z" else (h, u, v) if axis == "X" else (v, h, u)
                self.vertices.append(V(xyz))
                self.owners.append(self.active)
        for j, color in enumerate(colors):
            base = offset + j * sides
            for k in range(sides):
                a = base + k
                b = base + (k + 1) % sides
                self.face([a, b, b + sides, a + sides], color)
        self.face(list(reversed(range(offset, offset + sides))), colors[0])
        end = offset + (len(rows) - 1) * sides
        self.face(list(range(end, end + sides)), colors[-1])

    def box(self, center, size, color, tilt=(0, 0, 0)):
        """矩形装饰以中心旋转，尺寸为全宽。"""
        c = V(center)
        w, d, h = V(size) * .5
        rotation = Euler(tilt).to_matrix()
        start = len(self.vertices)
        for z in (-h, h):
            for x, y in ((-w, -d), (w, -d), (w, d), (-w, d)):
                self.vertices.append(c + rotation @ V((x, y, z)))
                self.owners.append(self.active)
        self.face([start+i for i in (3, 2, 1, 0)], color)
        self.face([start+i for i in (4, 5, 6, 7)], color)
        for k in range(4):
            a, b = start+k, start+(k+1)%4
            self.face([a, b, b+4, a+4], color)


def horse(f):
    """从胸腔、臀部和颈背的大体块起形，侧视保留腹下负空间及斜向颈线。"""
    f.joint('Barrel', 'Root', (0, 0, 1.22))
    f.rings([(-1.0, 0, 1.31, .14, .2), (-.72, 0, 1.29, .35, .4),
             (-.37, 0, 1.25, .36, .37), (.12, 0, 1.22, .38, .375),
             (.51, 0, 1.27, .36, .43), (.8, 0, 1.32, .18, .27)], HORSE, 8, "X")
    f.rings([(1.22, .49, 0, .34, .3), (1.61, .64, 0, .38, .27),
             (2.04, .875, 0, .21, .175), (2.18, .94, 0, .14, .13)], HORSE)
    f.rings([(1.59, .19, 0, .21, .07), (1.82, .43, 0, .24, .12),
             (2.12, .71, 0, .2, .11), (2.235, .88, 0, .12, .06)], HAIR, 6)
    f.joint('Mask', 'Barrel', (.94, 0, 2.05))
    f.rings([(.795, 0, 2.086, .12, .145), (1.045, 0, 2.028, .208, .225),
             (1.265, 0, 1.912, .155, .157), (1.39, 0, 1.84, .132, .128),
             (1.504, 0, 1.798, .11, .096)], [HORSE, HORSE, LEATHER, HAIR], 8, "X")
    f.rings([(1.265, 0, 1.916, .17, .166), (1.318, 0, 1.885, .164, .162)], GOLD, 8, "X")
    f.box((1.19, 0, 2.143), (.38, .062, .038), IVORY, (0, .68, 0))
    for s in (-1, 1):
        f.rings([(2.14, .99, .091*s, .074, .063), (2.265, .935, .131*s, .055, .045),
                 (2.39, .97, .16*s, .009, .009)], HORSE, 5)
        f.box((1.089, s*.182, 2.053), (.067, .021, .048), DARK, (0, -.21, 0))
        f.box((1.013, s*.19, 2.03), (.056, .022, .354), LEATHER, (0, -.32, 0))
        f.box((1.056, s*.21, 1.945), (.075, .019, .075), GOLD, (0, .78, 0))
    f.joint('Tail', 'Barrel', (-.915, 0, 1.45))
    f.rings([(.42, -1.38, .08, .028, .026), (.69, -1.25, .04, .142, .071),
             (1.25, -1.155, 0, .131, .112), (1.498, -.911, 0, .092, .095)], HAIR, 6)
    f.use('Barrel')
    f.rings([(1.056, -.13, 0, .56, .425), (1.111, -.13, 0, .544, .425),
             (1.458, -.13, 0, .506, .406), (1.641, -.13, 0, .443, .253)], [GOLD, TEAM, TEAM])
    f.rings([(1.512, -.109, 0, .385, .365), (1.633, -.109, 0, .405, .333),
             (1.694, -.109, 0, .359, .295)], [LEATHER, BELT])
    for s in (-1, 1):
        f.box((-.414, .361*s, 1.267), (.154, .042, .154), GOLD, (0, .78, 0))
        for front in (False, True):
            side = ('Fore' if front else 'Rear') + ('L' if s > 0 else 'R')
            x = .545 if front else -.681
            y = s*.19
            bend = -.05 if front else -.135
            f.joint('Leg'+side, 'Barrel', (x, y, 1.313))
            f.rings([(.57, x+bend, y, .08, .076), (.795, x+.053, y, .102, .095),
                     (1.12, x, y, .21, .165), (1.431, x, y, .223, .137)], HORSE, 6)
            f.joint('Cannon'+side, 'Leg'+side, (x+bend, y, .597))
            f.rings([(.091, x, y, .082, .065), (.245, x-.028, y, .059, .054),
                     (.419, x+bend*.63, y, .062, .057), (.631, x+bend, y, .084, .076)],
                    [IVORY, LEATHER, HORSE], 6)
            f.rings([(0, x+.034, y, .134, .093), (.118, x, y, .092, .078)], HAIR, 6)
def wooden_dummy(f):
    """木傀儡用榫接的四肢、外露销钉和前后靶心突出练习用途，沿用步行关节与六段动作。"""
    oak, edge, grain, end = '#bf7638', '#f0b766', '#8a4824', '#ffcf87'
    band, pin = '#493334', '#daad68'

    def axle(x, y, z, width, radius):
        # 穿过两片木料的横销，两端保留一圈深色垫片。
        f.rings([(y + k*width, z, x, r*radius, r*radius)
                 for k, r in [(-.6, .63), (-.5, 1), (.5, 1), (.6, .63)]],
                [pin, band, pin], axis='Y')

    f.joint('Hips', 'Root', (0, 0, .91))
    f.box((0, 0, .87), (.33, .46, .2), grain)
    f.box((0, 0, .91), (.345, .48, .08), TEAM)
    f.joint('Chest', 'Hips', (0, 0, .96))
    # 桶形躯干上收紧两道箍，靶心在俯视时也能从背面认出。
    f.rings([(.92, 0, 0, .14, .2), (1.04, 0, 0, .19, .27),
             (1.4, 0, 0, .22, .31), (1.5, 0, 0, .16, .23)],
            [grain, oak, edge], 10)
    for h, w, d in [(1.035, .206, .293), (1.406, .236, .33)]:
        f.rings([(h-.035, 0, 0, w, d), (h+.035, 0, 0, w, d)], band, 10)
    for s in (-1, 1):
        for i, (radius, color) in enumerate([(.2, grain), (.179, IVORY), (.132, TEAM), (.087, IVORY), (.049, TEAM)]):
            x = s*(.222 + .012*i)
            f.rings([(x-.013, 0, 1.23, radius, radius), (x+.013, 0, 1.23, radius, radius)],
                    color, 12, axis='X')
    f.joint('Head', 'Chest', (0, 0, 1.48))
    f.rings([(1.44, 0, 0, .105, .105), (1.55, 0, 0, .105, .105),
             (1.6, 0, 0, .187, .19), (1.804, 0, 0, .187, .19),
             (1.861, 0, 0, .15, .15)], [band, grain, edge, end])
    f.rings([(1.735, 0, 0, .202, .204), (1.806, 0, 0, .202, .204)], TEAM)
    f.box((0, 0, 1.864), (.215, .018, .012), grain)
    for s, side in ((1, 'L'), (-1, 'R')):
        f.box((.173, s*.068, 1.67), (.027, .042, .064), band)
        f.joint('Thigh'+side, 'Hips', (0, s*.142, .826))
        f.box((0, s*.142, .64), (.17, .155, .38), oak)
        f.box((.086, s*.142, .64), (.012, .03, .27), edge)
        f.joint('Shin'+side, 'Thigh'+side, (0, s*.142, .455))
        axle(0, s*.142, .455, .193, .116)
        f.box((0, s*.142, .29), (.152, .16, .32), edge)
        f.box((0, s*.142, .207), (.169, .178, .06), grain)
        f.joint('Foot'+side, 'Shin'+side, (0, s*.142, .126))
        f.box((.046, s*.142, .074), (.32, .197, .148), grain)
        f.box((.105, s*.142, .092), (.086, .207, .143), band)
        f.joint('Arm'+side, 'Chest', (0, s*.334, 1.38))
        axle(0, s*.34, 1.38, .242, .142)
        f.box((0, s*.352, 1.212), (.163, .157, .29), oak)
        f.joint('Forearm'+side, 'Arm'+side, (0, s*.352, 1.05))
        axle(0, s*.352, 1.05, .166, .096)
        f.rings([(.01, s*.352, 1.049, .07, .077), (.23, s*.352, 1.002, .093, .092),
                 (.27, s*.352, 1, .102, .1), (.395, s*.352, 1, .102, .1),
                 (.429, s*.352, 1, .08, .078)], [edge, band, TEAM, grain], axis='X')


def body(f, kind):
    mounted = kind == 'Cavalry'
    guard = kind == 'Guard'
    hero = kind == 'Hero'
    scout = kind == 'Archer'
    sash = RED if hero else TEAM
    armor = LEATHER if scout else STEEL
    trim = GOLD if guard or hero or mounted else IVORY
    seat = V((-.09, 0, .741)) if mounted else V((0, 0, 0))
    start = len(f.vertices)
    # 骑手相对马背建立独立局部坐标，末尾一次性把关节和顶点移到鞍位。
    prior = set(f.joints)
    f.joint('Hips', 'Barrel' if mounted else 'Root', (0, 0, .956))
    f.rings([(.736, -.018, 0, .179, .29), (.783, -.011, 0, .171, .281),
             (1.047, 0, 0, .134, .191)], [trim, TEAM])
    f.rings([(.842, 0, 0, .19, .287), (.893, 0, 0, .184, .273),
             (1.037, 0, 0, .157, .226)], [DARK, armor])
    f.joint('Chest', 'Hips', (0, 0, .991))
    f.rings([(.979, 0, 0, .153, .203), (1.156, 0, 0, .18, .236),
             (1.319, .015, 0, .201, .282), (1.424, .01, 0, .138, .227)], [DARK, armor, armor])
    f.rings([(1.013, 0, 0, .18, .235), (1.089, 0, 0, .18, .235),
             (1.122, 0, 0, .18, .235)], [LEATHER, sash])
    f.box((.176, 0, 1.055), (.03, .143, .081), GOLD)
    f.box((.199, 0, 1.055), (.022, .075, .046), BRASS)
    for s in (-1, 1):
        f.box((.177, .098*s, 1.277), (.03, .202, .052), trim, (s*.415, .0, s*-.382))
    f.box((.205, 0, 1.27), (.026, .091, .091), GOLD, (.785, 0, 0))
    f.rings([(1.368, .014, 0, .215, .283), (1.423, .006, 0, .209, .256),
             (1.487, .016, 0, .168, .201)], [sash, TEAM])
    if hero or mounted or guard:
        f.joint('Mantle', 'Chest', (-.117, 0, 1.401))
        length = .25 if hero else .49 if mounted else .67
        f.rings([(length, -.47, 0, .101, .439), (length+.054, -.445, 0, .101, .43),
                 (.949, -.272, 0, .081, .356), (1.429, -.114, 0, .123, .294)],
                [GOLD, WINE if hero else TEAM, RED if hero else TEAM], 8)
        if hero:
            f.box((-.518, 0, .55), (.018, .18, .18), GOLD, (.785, .31, 0))
    # 帽檐、眉线和长发轮廓让俯视角与侧面对冲时仍能区分兵种。
    f.joint('Head', 'Chest', (.018, 0, 1.435))
    f.rings([(1.421, .055, 0, .108, .114), (1.543, .036, 0, .151, .15),
             (1.712, .017, 0, .153, .161)], SKIN)
    f.rings([(1.409, -.068, 0, .093, .137), (1.569, -.065, 0, .14, .173),
             (1.735, -.029, 0, .16, .149)], HAIR)
    f.rings([(1.508, .175, 0, .032, .037), (1.588, .168, 0, .013, .024)], SKIN, 5)
    for s in (-1, 1):
        f.box((.17, .067*s, 1.567), (.022, .054, .026), HAIR, (s*.161, 0, -s*.243))
        f.box((.171, .067*s, 1.593), (.021, .08, .02), DARK, (s*.22, 0, -s*.24))
        f.box((.027, .14*s, 1.53), (.117, .048, .203), TEAM if scout else armor, (s*.09, .085, 0))
    if hero:
        f.rings([(1.367, .129, 0, .045, .043), (1.462, .099, 0, .101, .141),
                 (1.501, .083, 0, .102, .131)], HAIR, 6)
        f.box((.188, 0, 1.476), (.016, .068, .012), BELT)
    if scout:
        f.rings([(1.39, -.089, 0, .175, .221), (1.61, -.071, 0, .217, .214),
                 (1.697, -.008, 0, .201, .193), (1.815, -.072, 0, .121, .118),
                 (1.849, -.154, 0, .039, .038)], TEAM)
        f.rings([(1.611, .02, 0, .219, .21), (1.645, .017, 0, .21, .201)], IVORY)
        f.box((-.2, .065, 1.299), (.161, .166, .661), LEATHER, (.48, -.16, 0))
        for i in range(3):
            f.box((-.259, -.052-i*.055, 1.659), (.031, .033, .204+i*.045), IVORY, (.48, -.16, 0))
    elif kind == 'Infantry':
        f.rings([(1.598, 0, 0, .295, .285), (1.64, 0, 0, .298, .282),
                 (1.71, 0, 0, .191, .185), (1.845, 0, 0, .036, .036),
                 (1.889, 0, 0, .029, .029)], [GOLD, STEEL, DARK, GOLD], 10)
    else:
        f.rings([(1.591, 0, 0, .225, .224), (1.634, 0, 0, .226, .218),
                 (1.737, -.012, 0, .201, .192), (1.814, -.034, 0, .117, .121),
                 (1.843, -.037, 0, .071, .07)], [GOLD, DARK, STEEL, GOLD])
        f.box((.201, 0, 1.674), (.043, .096, .096), GOLD, (.785, -.242, 0))
        if guard:
            f.rings([(1.776, -.055, 0, .153, .041), (1.924, -.13, 0, .218, .068),
                     (2.028, -.22, 0, .19, .065)], TEAM, 6)
        else:
            f.rings([(-.657, 0, 1.704, .007, .013), (-.51, 0, 1.914, .06, .088),
                     (-.257, 0, 2.043, .093, .096), (-.067, 0, 2.042, .096, .097),
                     (.026, 0, 1.901, .058, .092)], [WINE, RED, RED, RED], 6, 'X')
            f.rings([(1.797, -.042, 0, .057, .059), (1.956, -.023, 0, .074, .073)], GOLD)
        if hero:
            for s in (-1, 1):
                f.rings([(1.603, .018, s*.158, .061, .035), (1.734, .031, s*.223, .08, .042),
                         (1.921, -.031, s*.348, .017, .016)], GOLD, 5)

    for s in (-1, 1):
        side = "L" if s > 0 else "R"
        y = .283*s
        dx = .15 if mounted else 0
        f.joint('Arm'+side, 'Chest', (0, y, 1.34))
        f.rings([(1.012, dx, y*1.19, .086, .093), (1.229, dx*.41, y*1.11, .104, .106),
                 (1.339, 0, y, .115, .121)], TEAM, 6)
        width = .183 if hero or guard else .143
        f.rings([(1.184, dx*.6, y*1.14, width, width*.87), (1.241, dx*.37, y*1.124, width, width*.87),
                 (1.374, dx*.18, y, width*.98, width*.89), (1.437, 0, y, width*.64, width*.61)],
                [trim, armor, LIGHT if not scout else LEATHER], 6)
        f.joint('Forearm'+side, 'Arm'+side, (dx, y*1.19, 1.063))
        wrist = .309+dx
        f.rings([(-.031+dx, y*1.19, 1.062, .086, .085), (.074+dx, y*1.178, 1.027, .091, .089),
                 (wrist-.057, y*.896, 1.052, .061, .061), (wrist-.028, y*.863, 1.064, .076, .074)],
                [TEAM, LEATHER, GOLD], 6, "X")
        f.box((wrist, y*.851, 1.07), (.118, .142, .151), BELT, (0, -.219, -s*.243))
        if s > 0 and kind in ('Guard', 'Infantry'):
            # 以平面纹章和大面积色块作为军阵识别符。
            h = .423 if guard else .313
            f.rings([(.331, y, 1.131, .258, h), (.394, y, 1.131, .259, h),
                     (.413, y, 1.131, .231, h-.029)], [BRASS, GOLD], 8, 'X')
            f.rings([(.413, y, 1.131, .223, h-.037), (.446, y, 1.131, .215, h-.049)], TEAM, 8, 'X')
            f.box((.455, y, 1.131), (.019, .165, .165), IVORY, (.785, 0, 0))
            f.box((.467, y, 1.131), (.016, .084, .084), GOLD, (.785, 0, 0))
        if s > 0 and scout:
            f.rings([(.595, .228, .284, .009, .009), (.799, .418, .273, .028, .029),
                     (1.074, .394, .267, .04, .041), (1.371, .418, .273, .028, .03),
                     (1.583, .228, .284, .009, .009)], [GOLD, LEATHER, LEATHER, GOLD], 5)

        hip = .126*s
        knee_y = .407*s if mounted else hip
        knee_x = .261 if mounted else .028
        knee_z = .781 if mounted else .489
        floor = .29 if mounted else 0
        heel = .139 if mounted else -.021
        f.joint('Thigh'+side, 'Hips', (0, hip, .926))
        f.rings([(knee_z-.045, knee_x, knee_y, .093, .099),
                 (knee_z+.085, knee_x*.84, knee_y*.96, .118, .119),
                 (.985, 0, hip, .145, .136)], DARK, 6)
        f.joint('Shin'+side, 'Thigh'+side, (knee_x, knee_y, knee_z))
        f.rings([(floor+.066, heel, knee_y, .082, .078), (floor+.229, heel+.022, knee_y, .096, .09),
                 (knee_z-.135, knee_x-.018, knee_y, .113, .104),
                 (knee_z-.09, knee_x-.009, knee_y, .113, .103),
                 (knee_z+.026, knee_x, knee_y, .11, .11)], [LEATHER, LEATHER, BELT, STEEL], 6)
        f.joint('Foot'+side, 'Shin'+side, (heel, knee_y, floor+.094))
        f.rings([(floor, heel+.065, knee_y, .172, .102), (floor+.043, heel+.065, knee_y, .172, .102),
                 (floor+.127, heel+.045, knee_y, .126, .084)], [DARK, LEATHER], 6)
    for i in range(start, len(f.vertices)):
        f.vertices[i] += seat
    for key, (_, point) in f.joints.items():
        if key not in prior:
            point += seat


def make(name):
    f = Figure(name)
    if name in ('Mount', 'Cavalry'):
        horse(f)
    if name == 'WoodenDummy':
        wooden_dummy(f)
    elif name != 'Mount':
        body(f, name)
    return f

def linear(color):
    """交换文件按 sRGB 十六进制保存。Blender 的颜色插槽接收线性值。"""
    rgb = TEAL if color == TEAM else color
    chans = [int(rgb[i:i+2], 16)/255 for i in (1, 3, 5)]
    return tuple(c/12.92 if c < .04045 else ((c+.055)/1.055)**2.4 for c in chans) + (1,)


def triples(points):
    return [[round(x, 5) for x in p] for p in points]


def bake(f, output):
    """在同一三角网格上采样六段动画，先检查面和关节有效性，再输出可复查的交换文件。"""
    vertices = triples(f.vertices)
    for a, b, c, color in f.faces:
        e = V(vertices[b])-V(vertices[a])
        d = V(vertices[c])-V(vertices[a])
        assert e.cross(d).length > 1e-7
    assert abs(min(v[2] for v in vertices)) < 1e-6
    assert len(vertices) < 2000
    clips = [] if f.name == 'Mount' else CLIPS
    samples = [sample(f, clip, i) for clip in clips for i in range(SAMPLES)]
    frames = [triples(verts) for _, verts in samples]
    for index, clip in enumerate(clips):
        chunk = frames[index*SAMPLES:(index+1)*SAMPLES]
        assert len({str(v) for v in chunk}) >= 4, (f.name, clip)
        assert min(v[2] for verts in chunk for v in verts) >= -.00001
    if frames:
        assert frames[-1] == frames[-2]
    data = dict(name=f.name, vertices=vertices, faces=f.faces)
    if frames:
        data['frames'] = frames
    with (output / (f.name+'.json')).open('w', encoding='utf-8') as file:
        json.dump(data, file, separators=(',', ':'), allow_nan=False)
    print(f"{f.name}: {len(vertices)} verts, {len(f.faces)} triangles, {len(frames)} poses", flush=True)
    return samples


def vertex_paint():
    material = bpy.data.materials.new('M_Enamel')
    nodes = material.node_tree.nodes
    colors = nodes.new('ShaderNodeVertexColor')
    colors.layer_name = 'Paint'
    colors.location = (-540, 260)
    surface = nodes.get("Principled BSDF")
    surface.inputs['Roughness'].default_value = .66
    material.node_tree.links.new(colors.outputs["Color"], surface.inputs['Base Color'])
    return material


def build_armature(f, samples, mat):
    """以厘米作为源文件的一个数值单位，保证 FBX 骨架及网格均无根节点缩放。

    所有静置骨骼方向相同，便于把采样变换从绑定空间转到父骨空间。
    关节处使用硬边重叠的甲片而非跨骨软过渡，以保持 VAT 和骨骼预览逐顶点一致。
    """
    mesh = bpy.data.meshes.new(f.name)
    mesh.from_pydata([v*100 for v in f.vertices], [], [face[:3] for face in f.faces])
    mesh.update()
    assert not mesh.validate()
    layer = mesh.color_attributes.new(name='Paint', type='BYTE_COLOR', domain='CORNER')
    for poly, face in zip(mesh.polygons, f.faces):
        for idx in poly.loop_indices:
            layer.data[idx].color = linear(face[3])
    mesh.materials.append(mat)
    obj = bpy.data.objects.new(f.name, mesh)
    scene = bpy.context.scene
    scene.collection.objects.link(obj)
    if not samples:
        return obj, None

    bones = bpy.data.armatures.new(f.name + '_Rig')
    rig = bpy.data.objects.new("Armature" if f.name == "Hero" else f.name+"_Rig", bones)
    scene.collection.objects.link(rig)
    bpy.context.view_layer.objects.active = rig
    bpy.ops.object.mode_set(mode='EDIT')
    for key, (parent, origin) in f.joints.items():
        joint = bones.edit_bones.new(key)
        joint.head = origin*100
        joint.tail = joint.head + V((0, 9, 0))
        if parent:
            joint.parent = bones.edit_bones[parent]
    bpy.ops.object.mode_set(mode='OBJECT')
    groups = {name: obj.vertex_groups.new(name=name) for name in f.joints}
    for i, name in enumerate(f.owners):
        groups[name].add([i], 1.0, 'REPLACE')
    obj.parent = rig
    obj.modifiers.new(name='Skin', type='ARMATURE').object = rig
    prev = {}
    for frame, (world, _) in enumerate(samples, 1):
        for key, (parent, origin) in f.joints.items():
            base = world[parent].inverted() @ world[key] if parent else world[key]
            delta = (base @ origin - origin) * 100
            quat = base.to_quaternion()
            if key in prev and quat.dot(prev[key]) < 0:
                quat.negate()
            prev[key] = quat
            bone = rig.pose.bones[key]
            bone.location = delta
            bone.rotation_quaternion = quat
            if parent is None:
                bone.keyframe_insert(data_path='location', frame=frame, group=key)
            bone.keyframe_insert(data_path='rotation_quaternion', frame=frame, group=key)
    rig.animation_data.action.name = f.name + '_Cycle'
    # 逐段抽检实际 Blender 蒙皮结果，防止骨架空间或单位错误被 JSON 自检遗漏。
    for i in range(0, len(samples), SAMPLES-1):
        scene.frame_set(i+1)
        deps = bpy.context.evaluated_depsgraph_get()
        posed = obj.evaluated_get(deps)
        err = max((v.co/100-samples[i][1][idx]).length for idx, v in enumerate(posed.data.vertices))
        assert err < .0001, (f.name, i, err)
    scene.frame_set(1)
    return obj, rig


def write_fbx(path, objects):
    result = bpy.ops.export_scene.fbx(
        filepath=str(path), use_selection=True, object_types=objects,
        axis_forward='-Y', axis_up='Z', add_leaf_bones=False,
        use_mesh_modifiers=False, use_triangles=True, mesh_smooth_type='FACE',
        bake_anim=True, bake_anim_use_nla_strips=False, bake_anim_use_all_actions=False,
        bake_anim_simplify_factor=0, colors_type='SRGB', use_metadata=False)
    assert result == {'FINISHED'}


def export_loops(rig, output):
    """仅导出骨骼动画。每段有八个独立样本并在第九帧重复首帧，适配循环播放。

    先读取原动作的局部位移和四元数，再用临时动作重建从第 1 帧开始的独立时间轴。
    避免原地修改后续动作的首帧，也避免引擎按原始时间偏移插入空白。
    """
    scene = bpy.context.scene
    animation = rig.animation_data
    original = animation.action
    original_range = scene.frame_start, scene.frame_end
    for clip in ('Idle', 'March', 'Charge'):
        first = CLIPS.index(clip)*SAMPLES + 1
        poses = []
        for i in range(SAMPLES):
            scene.frame_set(first+i)
            poses.append([(bone, bone.location.copy(), bone.rotation_quaternion.copy())
                          for bone in rig.pose.bones])
        animation.action = None
        # 不带网格的 FBX 没有皮肤绑定信息，导出器以当前姿态记录骨骼初始变换。
        # 用导出区间外的第 0 帧记录绑定姿态，避免把首帧动作写入骨架。
        rest = [(bone, V((0, 0, 0)), (1, 0, 0, 0)) for bone in rig.pose.bones]
        for frame, pose in enumerate([rest] + poses + poses[:1]):
            for bone, location, rotation in pose:
                bone.location = location
                bone.rotation_quaternion = rotation
                if bone.parent is None:
                    bone.keyframe_insert(data_path='location', frame=frame, group=bone.name)
                bone.keyframe_insert(data_path='rotation_quaternion', frame=frame, group=bone.name)
        animation.action.name = clip
        scene.frame_start, scene.frame_end = 1, SAMPLES+1
        scene.frame_set(0)
        write_fbx(output/(clip+'.fbx'), {'ARMATURE'})
        animation.action = original
        scene.frame_start, scene.frame_end = original_range
        scene.frame_set(1)


def export_hero(mesh, rig, output):
    bpy.ops.object.select_all(action='DESELECT')
    mesh.select_set(True)
    # 角色材质读取顶点色。额外提供完整 UV0 方便后续换材质，并让导入器能生成稳定切线。
    bpy.context.view_layer.objects.active = mesh
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=math.radians(56), island_margin=.003)
    bpy.ops.object.mode_set(mode='OBJECT')
    uv = mesh.data.uv_layers.active
    for polygon in mesh.data.polygons:
        a, b, c = (uv.uv[index].vector for index in polygon.loop_indices)
        assert abs((b-a).cross(c-a)) > 1e-10
    rig.select_set(True)
    bpy.context.view_layer.objects.active = rig
    write_fbx(output/'Hero.fbx', {'ARMATURE', 'MESH'})
    mesh.select_set(False)
    export_loops(rig, output)
    bpy.ops.object.select_all(action='DESELECT')


def verify_export(output):
    """在全新空场景回读 FBX，独立检查单位、骨骼、顶点色和动作。

    必须在保存源工程和审片之后调用。坐标取求值后的世界坐标，包含 FBX 的单位和轴转换。
    """
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.render.fps = 12
    bpy.ops.import_scene.fbx(filepath=str(output/'Hero.fbx'), use_anim=True, anim_offset=0)
    mesh, = [o for o in scene.objects if o.type == 'MESH']
    rig, = [o for o in scene.objects if o.type == 'ARMATURE']
    assert len(mesh.data.uv_layers) == 1 and len(mesh.data.color_attributes) == 1
    assert rig.pose.bones.get('Root') and rig.animation_data.action
    data = json.loads((output/'Hero.json').read_text(encoding='utf-8'))
    assert len(mesh.data.vertices) == len(data['vertices'])
    assert len(mesh.data.polygons) == len(data['faces'])
    worst = 0
    for frame, expected in enumerate(data['frames'], 1):
        scene.frame_set(frame)
        posed = mesh.evaluated_get(bpy.context.evaluated_depsgraph_get())
        distance = max((posed.matrix_world @ v.co - V(expected[i])).length
                       for i, v in enumerate(posed.data.vertices))
        worst = max(worst, distance)
    assert worst < .0001, worst
    print(f"Hero FBX: {len(rig.pose.bones)} bones, max deviation {worst*1000:.5f} mm", flush=True)
    # 把独立剪辑挂回完整骨架，比较每帧蒙皮顶点，可同时发现骨骼重命名和时间错位。
    hierarchy = [(b.name, b.parent.name if b.parent else None) for b in rig.pose.bones]
    for clip in ('Idle', 'March', 'Charge'):
        existing = set(scene.objects)
        bpy.ops.import_scene.fbx(filepath=str(output/(clip+'.fbx')), use_anim=True, anim_offset=0)
        imported, = set(scene.objects) - existing
        assert imported.type == 'ARMATURE'
        assert hierarchy == [(b.name, b.parent.name if b.parent else None) for b in imported.pose.bones]
        action = imported.animation_data.action
        assert tuple(action.frame_range) == (1, SAMPLES+1)
        rig.animation_data.action = action
        worst = 0
        for i in range(SAMPLES+1):
            scene.frame_set(1+i)
            expected = data['frames'][CLIPS.index(clip)*SAMPLES + i%SAMPLES]
            posed = mesh.evaluated_get(bpy.context.evaluated_depsgraph_get())
            distance = max((posed.matrix_world @ v.co - V(expected[idx])).length
                           for idx, v in enumerate(posed.data.vertices))
            worst = max(worst, distance)
        assert worst < .0001, (clip, worst)
        print(f"{clip} FBX: {SAMPLES+1} samples, max deviation {worst*1000:.5f} mm", flush=True)


def studio(scene):
    """正交微缩摄影棚。地面和灯光只用于源文件中的审片，不参与交换网格导出。"""
    bpy.ops.mesh.primitive_plane_add(size=10000, location=(0, 0, -1))
    floor = bpy.context.object
    floor.name = "Studio"
    material = bpy.data.materials.new('Paper')
    material.diffuse_color = linear('#d3bda0')
    floor.data.materials.append(material)
    bpy.ops.object.camera_add(location=(1400, 0, 671))
    scene.camera = bpy.context.object
    scene.camera.rotation_euler = (V((0, 0, 145))-scene.camera.location).to_track_quat('-Z', 'Y').to_euler()
    scene.camera.data.type = 'ORTHO'
    scene.camera.data.ortho_scale = 1370
    scene.camera.data.clip_end = 10000
    bpy.ops.object.light_add(type='SUN', location=(500, -600, 1100))
    key = bpy.context.object
    key.rotation_euler = (-key.location).to_track_quat('-Z', 'Y').to_euler()
    key.data.energy = 3.15
    key.data.angle = .137
    bpy.ops.object.light_add(type='SUN', location=(-500, 700, 670))
    rim = bpy.context.object
    rim.rotation_euler = (-rim.location).to_track_quat('-Z', 'Y').to_euler()
    rim.data.energy = 1.41
    rim.data.angle = .161
    scene.world = bpy.data.worlds.new('Sky')
    bg = scene.world.node_tree.nodes.get("Background")
    bg.inputs['Color'].default_value = (.71, .81, 1.0, 1.0)
    bg.inputs['Strength'].default_value = .53
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.look = 'AgX - Medium High Contrast'
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 6
    scene.cycles.max_bounces = 2
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 2192
    scene.render.resolution_y = 816
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = 'PNG'
    for area in bpy.context.screen.areas:
        if area.type == 'VIEW_3D':
            viewport = area.spaces.active
            viewport.region_3d.view_perspective = 'CAMERA'
            viewport.clip_end = 10000
            viewport.shading.color_type = 'VERTEX'
            viewport.overlay.show_overlays = False


def main(output):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    output.mkdir(parents=True, exist_ok=True)
    scene = bpy.context.scene
    scene.unit_settings.system = 'METRIC'
    scene.unit_settings.scale_length = .01
    scene.render.fps = 12
    scene.frame_start, scene.frame_end = 1, len(CLIPS)*SAMPLES
    for i, clip in enumerate(CLIPS):
        scene.timeline_markers.new(clip, frame=i*SAMPLES+1)
    palette = vertex_paint()
    for kind, y, angle in [('WoodenDummy', -605, 28), ('Infantry', -461, 24), ('Guard', -309, 38),
                           ('Archer', -174, 36), ('Hero', -19, 27),
                           ('Cavalry', 175, 54), ('Mount', 467, 64)]:
        f = make(kind)
        samples = bake(f, output)
        obj, rig = build_armature(f, samples, palette)
        if kind == 'Hero':
            export_hero(obj, rig, output)
        root = rig or obj
        root.location.y = y
        root.rotation_euler.z = math.radians(angle)
    studio(scene)
    bpy.context.preferences.filepaths.save_version = 0
    scene.render.filepath = "//Figures.png"
    scene.frame_set(1)
    bpy.ops.wm.save_as_mainfile(filepath=str(output/'Figures.blend'), compress=True)
    bpy.ops.render.render(write_still=True)
    verify_export(output)


if __name__ == '__main__':
    if not bpy.app.background:
        raise RuntimeError("请使用 Blender 后台进程生成，避免替换交互窗口中的工程。")
    main(Path(sys.argv[sys.argv.index('--')+1]).resolve())
