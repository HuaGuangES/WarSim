# Copyright WarSim Team. All Rights Reserved.
"""按米制坐标生成范例地貌和关卡摆放表。仅使用标准库，种子与建模软件相互独立。"""

import json
import math
from pathlib import Path
import random
import sys


def tint(color, amount):
    """保持相邻色块的明度差足够小，避免俯视时盖过士兵轮廓。"""
    return "#" + "".join(f"{min(255, max(0, round(int(color[i:i + 2], 16) * amount))):02X}"
                         for i in (1, 3, 5))


class Board:
    """地表是轻量低模展台。独立物件只写变换，不把可复用的网格焊进地表。"""

    def __init__(self, name, width, depth, scale, pitch, yaw, seed, surface="#92B665", lawn=True):
        self.name = name
        self.width = width
        self.depth = depth
        self.rng = random.Random(seed)
        self.vertices = []
        self.faces = []
        self.props = []
        self.camera = [scale, pitch, yaw]
        self.surface = surface
        self.base()
        if lawn:
            self.lawn()

    def tri(self, ids, color):
        self.faces.append([*ids, color])

    def point(self, p):
        self.vertices.append([round(x, 5) for x in p])
        return len(self.vertices) - 1

    def quad(self, a, b, c, d, color):
        self.tri((a, b, c), color)
        self.tri((a, c, d), color)

    def add(self, mesh, x, y, angle=-90, size=1.0, z=0.0, side=0, action=0, *, company=False):
        # 第九列指定是否按军阵实例化。旧版八列布局由导入器读取模型的动作材质来兼容。
        self.props.append([mesh, x, y, z, angle, size, side, action, company])

    def box(self, x, y, z, w, d, h, color, angle=0):
        c, s = math.cos(angle), math.sin(angle)
        f = [self.point((x + i*w*c - j*d*s, y + i*w*s + j*d*c, z + k*h))
             for k in (0, 1) for i, j in ((-.5, -.5), (.5, -.5), (.5, .5), (-.5, .5))]
        self.quad(*f[4:], color)
        for i in range(4):
            j = (i + 1) % 4
            self.quad(f[i], f[j], f[j+4], f[i+4], tint(color, .87))

    def base(self):
        """分层岩土、细金边和台座下方的深色背景。"""
        unit = self.width / 70
        self.box(0, 0, -4.8*unit, self.width*12, self.width*12, .02, "#0F2435")
        for z, inset, h, color in ((-3.4, -.32, 1.35, "#314B54"), (-2.05, -.25, .15, "#DBA856"),
                                   (-1.9, -.12, .4, "#43535A"), (-1.5, 0, .95, "#8E6550"),
                                   (-.55, .03, .47, "#B89064"), (-.08, .04, .075, "#849856")):
            self.box(0, 0, z*unit, self.width+inset*unit, self.depth+inset*unit, h*unit, color)

    def lawn(self):
        """确定性抖动三角网，边界保持笔直。高差只用于打散表面反光。"""
        r = self.rng
        nx, ny = 26, 17
        old = []
        for j in range(ny+1):
            row = []
            for i in range(nx+1):
                u = (i + (r.uniform(-.31, .31) if 0 < i < nx else 0))/nx - .5
                v = (j + (r.uniform(-.31, .31) if 0 < j < ny else 0))/ny - .5
                row.append(self.point((u*self.width, v*self.depth, .001*r.random())))
                if i and j:
                    color = tint(self.surface, r.uniform(.91, 1.075) + .097*math.sin(11*u + 9*v))
                    self.tri((old[i-1], old[i], row[i]), color)
                    self.tri((old[i-1], row[i], row[i-1]), tint(color, r.uniform(.98, 1.025)))
            old = row

    def road(self, points, width=1.5, color="#CC9657", z=.021):
        """用连续横截面连接路径，保留不规则路肩，折点无需重叠共面几何。"""
        previous = None
        for i, (x, y) in enumerate(points):
            a, b = points[max(0, i-1)], points[min(len(points)-1, i+1)]
            theta = math.atan2(b[1]-a[1], b[0]-a[0])
            row = []
            for j in (-.57, -.44, .44, .57):
                d = width*j*self.rng.uniform(.92, 1.07)
                row.append(self.point((x-d*math.sin(theta), y+d*math.cos(theta), z)))
            if previous:
                for k, value in enumerate((.9, 1, .92)):
                    self.quad(previous[k], row[k], row[k+1], previous[k+1],
                              tint(color, value*self.rng.uniform(.96, 1.04)))
            previous = row

    def water(self, points, width):
        self.road(points, width*1.22, "#C28C51", .035)
        self.road(points, width, "#218E97", .041)
        self.road(points, width*.70, "#106E92", .045)
        for a, b in zip(points, points[1:]):
            theta = math.atan2(b[1]-a[1], b[0]-a[0])
            for _ in range(6):
                t = self.rng.random()
                d = self.rng.uniform(-.4, .4)*width
                x = a[0] + t*(b[0]-a[0]) - d*math.sin(theta)
                y = a[1] + t*(b[1]-a[1]) + d*math.cos(theta)
                self.box(x, y, .047, self.rng.uniform(.06,.25)*width, .012*width,
                         .009, self.rng.choice(("#8DD6D3", "#74CDD4", "#B1DFD5")), theta)

    def meadow_bank(self, x, y, scale):
        """浅滩处一对芦叶和穗。色差让河岸边界在小图上仍可识别。"""
        for _ in range(6):
            u, v = x+self.rng.uniform(-.4,.4)*scale, y+self.rng.uniform(-.5,.5)*scale
            h = self.rng.uniform(.5,1.3)*scale
            self.box(u,v,.02,.055*scale,.055*scale,h,"#63852C")
            self.box(u,v,h,.09*scale,.09*scale,.24*scale,"#B46522")
            for s in (-1,1):
                self.tri([self.point(p) for p in ((u-.12*scale,v,.02),(u+.12*scale,v,.02),
                          (u+.35*s*scale,v+.16*scale,h*.94))], "#7BA531")

    def bridge(self, x, y, length, width):
        for i in range(15):
            h = .17 + math.sin(math.pi*i/14)*length*.042
            self.box(x + (i-7)*length/15, y, .055, length/15*.97, width, h,
                     tint("#AB633F", self.rng.uniform(.89,1.12)))
        for side in (-1,1):
            for i in range(7):
                h = .72 + math.sin(math.pi*i/6)*length*.042
                u, v = x+(i-3)*length/6, y+side*width*.45
                self.box(u, v, .06, .18, .18, h, "#853B30")
                self.box(u, v, h+.06, .22, .22, .09, "#F6C575")
                if i != 6:
                    self.box(u+length/12, v, h-.07, length/6, .12, .11, "#B95038")

    def grove(self, x, y, count, radius, scale=1.0):
        for i in range(count):
            a = i*2.39996 + .17
            d = radius*math.sqrt(i/count)
            u, v = x + math.cos(a)*d, y + math.sin(a)*d
            if abs(u) < self.width*.49 and abs(v) < self.depth*.485:
                kind = self.rng.choice(("Oak", "Pine", "Pine", "Rocks"))
                self.add(kind, u, v, self.rng.uniform(-180,180), scale*self.rng.uniform(.56,1.05))

    def meadow(self, n, exclude):
        """以少量斜面表现草丛和零星花簇。"""
        for _ in range(n):
            x = self.rng.uniform(-.49,.49)*self.width
            y = self.rng.uniform(-.49,.49)*self.depth
            if exclude(x,y):
                continue
            s = self.rng.uniform(.15,.39)*self.width/66
            for k in (-1,0,1):
                u = x + s*k*.42
                f = [self.point(p) for p in ((u-.22*s,y,0),(u+.22*s,y,0),
                     (u+k*s*.56,y+s*.36,s*self.rng.uniform(.72,1.6)))]
                self.tri(f, self.rng.choice(("#6D9946","#628740","#BFD659","#ECE49F")))
            if self.rng.random()<.15:
                self.box(x, y, .5*s, .44*s, .52*s, .28*s, "#FFE480")

    def write(self, directory):
        data = {"name": self.name, "vertices": self.vertices, "faces": self.faces,
                "props": self.props, "camera": self.camera}
        if hasattr(self, "settings_actor"):
            data["settingsActor"], data["settings"] = self.settings_actor, self.settings
        if hasattr(self, "field"):
            data["field"] = self.field
            data["scenario"] = self.scenario
        (directory/f"{self.name}.json").write_text(json.dumps(data, separators=(",",":")), encoding="utf-8")


def campaign():
    b = Board("Campaign", 100, 62, 135, 45, -83, 282, "#7BA843")
    b.road([(-39,8),(-27,6),(-19,1),(-9,-4),(7,-3),(15,0),(29,9),(40,10)], 2)
    b.road([(-27,6),(-29,1),(-32,-6),(-29,-11),(-22,-16),(-14,-20)], 1.7, z=.024)
    b.road([(-14,-20),(-6,-14),(-5,-8),(-9,-4),(-10,6),(-7,16)], 1.65, z=.027)
    b.road([(7,-3),(16,-10),(21,-19),(33,-17),(36,-9),(31,4)], 1.45, z=.025)
    b.water([(4,-31),(6,-25),(5,-18),(2,-12),(0,-6),(0,0),(4,6),(10,13),(9,20),(5,25),(4,31)], 6.3)
    b.bridge(0,-3.5,10,2.7)
    b.add("Citadel",-33,9,-62,1.09)
    b.add("Gate",-10,-4,-12,.9)
    b.add("Village",-16,-20,-100,1.06)
    b.add("Village",33,10,-112,1.15)
    b.add("Farm",21,-17,-95,1.15)
    b.add("Farm",31,-18,-94,.73)
    b.add("Workshop",-9,16,-75,1.25)
    b.add("Gate",30,2,-118,.84)
    b.add("Dam",9,20,-89,1.07,.05)
    for x,y in ((-24,4),(-11,12),(15,-17),(38,5),(-21,-19)):
        b.add("Banner",x,y,-70,.98)
    for x,y,n,d in ((-44,-19,12,7),(-31,-16,7,4),(-38,24,12,7),(-18,21,10,6),
                    (0,20,6,4),(24,21,12,7),(44,13,8,6),(41,-15,9,5),
                    (-3,-24,5,4),(9,-12,5,3),(13,7,6,3),(-19,-8,5,3)):
        b.grove(x,y,n,d,1.12)
    for i in range(5):
        b.add("Cavalry", -23+i*1.65, 4-i*.84, -25, .82, company=True)
    for i in range(8):
        b.add("Rocks", b.rng.choice((-1,1))*4+5,-25+i*6, i*51,.44)
    for x,y in ((10,-22),(-2,-10),(0,5),(12,10),(7,23),(-1,-13)):
        b.meadow_bank(x,y,1.25)
    b.grove(5, -28, 3, 1.8, .52)
    b.grove(-44, -3, 4, 3.0, .82)
    b.grove(20, 1, 4, 3.2, .64)
    b.meadow(540, lambda x,y: abs(x-4)<9 or abs(y)<7)
    return b


def city():
    b = Board("City", 56, 37, 80, 40, -74, 45, "#73993D")
    b.road([(-22,-3),(-12,-4.4),(0,-5),(13,-5),(22,-7)], 2.6)
    b.road([(-4,-18.5),(-4,-11),(-4,-5),(-4,6)], 2.4, z=.023)
    b.road([(12,-14),(11,-4),(12,11)],1.6,z=.025)
    b.water([(22,-18.5),(23,-14),(22,-8),(21,-3),(21,6),(22,12),(22,18.5)], 5)
    b.bridge(21.9,-7,7.6,2.5)
    b.add("Citadel",-5,6.5,-90,.99)
    b.add("Workshop",14,0,-98,1.08)
    b.add("Workshop",-19,1,-76,.91)
    b.add("Village",11,10,-120,.91)
    b.add("Farm",-17,-11,-91,1.02)
    b.add("Farm",5,-12,-90,1.0)
    b.add("Farm",14,-12,-90,.75)
    b.add("Gate",-4,-14,-90,.73)
    for x in (-23,-19,-15,-11,2,6,10,14,18):
        b.add("Palisade",x,-16,-90,.79)
    for x,y in ((-10,-13),(1,-13),(16,-4),(-14,-3),(-3,-2),(-8,-2)):
        b.add("Banner", x,y,-86,.83)
    for x,y,n,r in ((-23,11,10,5),(-24,-11,4,2),(25,11,6,4),
                    (3,13,5,3),(18,14,5,3),(26,-14,4,2),(6,0,3,1.8)):
        b.grove(x,y,n,r,.95)
    b.add("Mount",-14,-5,28,.92)
    b.add("Mount",9,-5,-162,.85)
    for i in range(3):
        b.add("Guard", -6+i*2,-7,-90,.9, company=True)
    for x,y in ((18,9),(19,-3),(25,-2),(19,-13)):
        b.meadow_bank(x,y,.9)
    b.meadow(210, lambda x,y: abs(x-22)<4 or abs(y+5)<2 or abs(x+4)<2)
    return b


def battle():
    b = Board("Battle", 48, 30, 64, 34, -83, 451, "#81A43D")
    b.road([(-24,0),(-13,1),(-6,.3),(0,0),(10,-1),(24,-2)], 4, "#BE8E52")
    b.road([(-13,1),(-7,5),(0,12)],2,z=.025)
    b.add("Gate",0,11,-80,.93)
    for x in (-19,-15,-11,-7,7,11,15,19):
        b.add("Palisade",x,11,-90,.79)
    for x,y,n,r in ((-19,12,7,4),(17,12,9,4),(-10,13,5,3),(7,13,5,3.5),
                    (-21,-10,4,2.6),(20,-11,4,3.2)):
        b.grove(x,y,n,r,1)
    for side,sign in enumerate((-1,1)):
        theta = 0 if sign < 0 else 180
        for x in (4.5,6.35,8.2,10.05,12.15,14.25):
            for line in range(-4,5):
                y = line*1.56
                kind = "Guard" if x<5 else "Infantry" if x<11 else "Archer"
                if line == 0 and x < 5:
                    continue
                b.add(kind,sign*(x+.11*abs(line)),y,theta,1.0,.03,side,1,company=True)
        for x in (9,12.6,16.2):
            for y in (-9.3,-7.6,7.6,9.3):
                b.add("Cavalry", sign*x,y,theta,1,.02,side,2,company=True)
        b.add("Hero",sign*2.62,0,theta,1.35,.05,side)
        b.add("Banner",sign*17,-4,-108,1.15)
        b.add("Banner",sign*17,4,-78,1.15)
        b.add("Campfire",sign*19,0,theta,1.2)
    b.meadow(200,lambda x,y: abs(y)<8)
    return b


def elements():
    b = Board("Elements", 32, 20, 43, 35, -80, 315, "#4D854A")
    b.water([(3,-10),(4,-6),(5,-4),(4,-1),(3,2),(3,5),(4,10)],5)
    b.add("Dam",3.4,5,-90,.83,.04)
    for i,(x,y) in enumerate(((-12,5),(-6,6),(-1,7),(12,6),(14,-5),(-13,-4))):
        b.grove(x,y,4,2.45,.74)
    for i in range(4):
        b.add("Rocks", -7+2.5*math.sin(i*1.57),-1+2.4*math.cos(i*1.57),i*90,.5)
    b.add("Fire",-7,-1,-90,1.75)
    b.add("Smoke",-7,-1,-90,1.3,1.45)
    b.add("Splash",3.3,1,-120,1.25,.06)
    b.add("Ice",4,-5,-90,1.36,.06)
    b.add("Fracture",10,-2,-80,1.6,.02)
    for x,y in ((1,-1),(7,-7),(1,-6),(6,3),(7,-2),(0,5)):
        b.meadow_bank(x,y,.84)
    b.add("Rocks",11,1,-33,.85)
    b.add("Rocks",8,-4.4,-23,.63)
    b.add("Pine",10,3,-90,.83)
    b.add("Rocks",1,-8,-90,.8)
    b.add("Pine",-4.8,3,-90,.68)
    b.meadow(164,lambda x,y: abs(x-4)<4)
    return b


def navigation():
    """以同一份格心数据生成地表网格和仿真高度场。下方坐标与 UE 一致，写入模型时才反转 Y。"""
    b = Board("01_Navigation", 105, 57, 118, 50, -90, 101, lawn=False)
    plain, ridge, forest, ford, ash = range(5)
    colors = ("#89AC57", "#C69357", "#286B50", "#168D9F", "#705044")

    def cell(x, y):
        # 两面各有 10 米长的连续坡道，中间为 6 米高的平台。南北端落差较大，避免绕到坡背爬上平台。
        rise = min(600, (13-abs(x))*60, (12-abs(y))*100)
        if rise > 0:
            return rise, ridge
        if y <= -10 and 4 <= abs(x) <= 14:
            return 0, forest if x < 0 else ford
        # 南侧留出不必经过城门的试验区。缓坡每米抬高 30 厘米，旁边可以单独测试涉水和林地。
        if y >= 7:
            low = max(0, min(300, (12-abs(x+28))*30, (11-abs(y-18))*30))
            if low:
                return low, ridge
            if (x-29)**2/144 + (y-17)**2/56 < 1:
                return 0, ford
            if (x+9)**2/38 + (y-19)**2/30 < 1:
                return 0, forest
            if (x-10)**2/42 + (y-18)**2/30 < 1:
                return 0, ash
        return 0, plain

    grid = {(x, y): cell(x, y) for y in range(-24, 25) for x in range(-48, 49)}
    # 以插件目录为资源根。场地与剧本在 UE 内成为两份可编辑资产，摆放项成为独立场景对象。
    b.field = {
        "width": 97, "height": 49, "cellSize": 100, "cells": list(grid.values()),
        "palette": ["Environment/Terrain/DA_" + name for name in
                    ("Plain", "HighPlateau", "Forest", "ShallowWater", "ScorchedEarth")],
    }
    b.scenario = {
        "mode": "/Script/WSFSandbox.WSFMarchSandboxMode",
        "title": "01   单军团行动与阵型", "tags": ["WSF.MarchComparison"],
        "seed": 101, "unlimitedCombat": True, "dynamicTerrain": False, "startPaused": False, "pauseOnArrival": False,
        "tacticalContactDistance": 800,
        "troops": "Examples/Data/DT_Troops", "heroes": "Examples/Data/DT_Heroes",
        "rules": "Battle/DA_BattleRules", "reactions": "Environment/DA_Reactions",
        "choices": ["Infantry", "Cavalry", "Guard", "Archer"], "costPalette": ridge,
        "terrainSamples": [[-950, -2030], [950, -2030], [820, 475], [1000, 1800]],
        "slopeSamples": [[-820, 475], [-3400, 1620]],
        # 六人军团翻越高台或绕行北门，在东侧平原自动接敌。测试兵种木傀儡不进入玩家的候选列表。
        # 编组指定队形和领袖，行为从兵种行读取。玩家换兵种后仍能沿同一条路线对照。
        "tactics": {
            "formations": [
                {"layout": "Ring", "label": "环阵", "spacing": 168, "rowSpacing": 230, "fitUnitRadius": True},
                {"layout": "Column", "label": "纵队", "spacing": 168, "rowSpacing": 168, "fitUnitRadius": True},
                {"layout": "Wedge", "label": "楔阵", "spacing": 168, "rowSpacing": 168, "fitUnitRadius": True},
            ],
            "groups": [{"leaderSquad": 1, "leaderMember": 0,
                        "squads": [{"number": 1, "formation": 0}]},
                       {"leaderSquad": 0, "leaderMember": 0,
                        "squads": [{"number": 2, "formation": 0}]}],
        },
        "squads": [{"number": 1, "rightSide": False, "troop": "Infantry", "count": 6, "spacing": 210,
                    "x": -3600, "y": 0, "yaw": 0, "target": "RallyPoint"},
                   {"number": 2, "rightSide": True, "troop": "WoodenDummy", "count": 5, "spacing": 210,
                    "x": 4100, "y": 0, "yaw": 180}],
        "targets": [{"key": "RallyPoint", "x": 3400, "y": 0}],
        "barriers": [{"number": 1, "x": 0, "y": 0, "yaw": 0, "halfLength": 2450, "halfThickness": 50, "bottomZ": -100,
                      "topZ": 900, "mesh": "Environment/Props/SM_Palisade", "gates": [
                          {"key": "MainGate", "label": "中门", "offset": 0, "width": 500, "closed": False},
                          {"key": "NorthGate", "label": "北门", "offset": -1700, "width": 500, "closed": False},
                      ]}],
    }

    def sample(x, y):
        return grid[max(-48, min(x, 48)), max(-24, min(y, 24))]

    def height(x, y):
        u, v = math.floor(x), math.floor(y)
        a, c = x-u, y-v
        return sum(sample(u+i, v+j)[0]*wx*wy for i, wx in enumerate((1-a, a))
                   for j, wy in enumerate((1-c, c)))/100

    # 格心和半格边界均有顶点，颜色切换点与逻辑格边界重合。平面、坡面及坡顶共用接缝。
    previous = []
    for j in range(-57, 58):
        y = -j*.5
        row = []
        for i in range(-105, 106):
            x = i*.5
            z = height(x, y)
            row.append(b.point((x, -y, z)))
            if i == -105 or j == -57:
                continue
            u, v = math.floor(x+.25), math.floor(y+.75)
            level, surface = sample(u, v)
            color = colors[surface]
            if surface == ridge:
                # 岩层和草坡随海拔逐层变亮，让迎光面也能看清等高线与平台范围。
                if v > 7 and u < -15:
                    color = ("#6D9852", "#7DA354", "#95B254", "#B3C45C", "#CCCE73", "#E3D48A")[level//60]
                elif abs(v) <= 2:
                    color = tint("#E1A856", .83 + level/1800)
                else:
                    color = ("#82654F", "#946E4D", "#AA835D", "#B9976D",
                             "#CDAB7A", "#DBBE8A", "#E8D09F")[level//100]
            elif surface == plain:
                # 土色行军线只标方向，实际代价仍为草原。
                if (abs(u) <= 38 and abs(v) <= 2) or (abs(u) < 36 and abs(v+min(17, (36-abs(u))*.82)) < 1.8):
                    color = "#D5A968"
            light = b.rng.uniform(.965, 1.035) + .057*math.sin(u*.73+v*.33) + .046*math.cos(v*.55)
            b.quad(previous[len(row)-2], previous[len(row)-1], row[-1], row[-2], tint(color, light))
        previous = row

    # 水纹、矮灌木均贴地，树干和岩石只摆在可行军范围以外，避免制造假阻挡。
    for (x, y), (z, surface) in grid.items():
        if surface == ford and b.rng.random() < .24:
            b.box(x, -y, .018, b.rng.uniform(.4, 1.6), .15, .024, "#A3E6DD", .06)
        elif surface == forest and b.rng.random() < .35:
            for dx in (-.18, .18):
                b.tri([b.point(point) for point in ((x+dx-.2,-y,0), (x+dx+.2,-y,0),
                      (x+dx,-y+.2,b.rng.uniform(.27,.7)))], b.rng.choice(("#78A757", "#99B657", "#529351")))
        elif surface == ash and b.rng.random() < .21:
            b.box(x, -y, .016, .48, .09, .024, "#4A3B38", b.rng.uniform(-1, 1))

    # 攀坡路肩每升高 1.2 米放置一对浅色标记。坡向、长短和高度都由实际采样决定。
    for side in (-1, 1):
        for x in (3, 5, 7, 9, 11, 13):
            for y in (-2.85, 2.85):
                b.box(side*x, y, height(side*x, y)-.09, .32, .7, .23, "#F9DC95")
        for x in (4.8, 7.2, 10, 12.9):
            b.add("Pine" if x != 10 else "Oak", -x, side*26, -90, 1.14, height(-x, side*26))

    # 由可编辑障碍沿实际地表生成墙段和门洞。静态布景只保留外围标记，改动门位时不会留下旧墙。
    for side in (-1, 1):
        b.add("Banner", side*42, 0, -80, 1.1)
        for _ in range(28):
            x, y = b.rng.uniform(-50, 50), side*b.rng.uniform(25.8, 27.7)
            b.add(b.rng.choice(("Pine", "Oak", "Rocks")), x, -y, b.rng.randrange(360),
                  b.rng.uniform(.55, 1.05), height(x, y))
        for y in range(-22, 24, 5):
            b.add(b.rng.choice(("Pine", "Oak", "Rocks")), side*50.6, -y, 90, .92)
    return b


def formation():
    """三支独立军团在开阔地交换位置，再通过有两处门洞的短墙。场地全程等高、同地表。"""
    b = Board("02_Formation", 129, 81, 156, 50, -90, 102, lawn=False)
    width, depth = 121, 73
    b.field = {
        "width": width, "height": depth, "cellSize": 100,
        "cells": [[0, 0] for _ in range(width * depth)],
        "palette": ["Environment/Terrain/DA_Plain"],
    }
    # 第一列是给玩家的固定军团编号。编组各自持有一名领袖，联合选中也保留独立的行军令。
    # 同一兵种可能被选到不同军团，起点间距必须一致，实际成阵由阵型资产按身体半径复核。
    teams = [(1, "Guard", 18, -3900, -2050, 0), (2, "Archer", 15, -3900, 0, 1),
             (3, "Cavalry", 12, -3900, 2050, 2), (4, "WoodenDummy", 5, 5150, 0, 4)]
    profiles = [("Line", "横阵", 168, 168, 9), ("Loose", "散阵", 168, 168, 5),
                ("Wedge", "楔阵", 168, 168, 3), ("Column", "纵队", 168, 168, 3),
                ("Ring", "环阵", 168, 230, 3), ("Line", "方阵", 152, 152, 4)]
    b.scenario = {
        "mode": "/Script/WSFSandbox.WSFMarchSandboxMode",
        "title": "02   多军团协同与阵型对抗", "tags": ["WSF.FormationComparison"],
        "seed": 102, "unlimitedCombat": True, "dynamicTerrain": False,
        "startPaused": False, "pauseOnArrival": False, "tacticalContactDistance": 0,
        "troops": "Examples/Data/Tactics/DT_TacticalTroops", "heroes": "Examples/Data/DT_Heroes",
        "rules": "Battle/DA_BattleRules", "reactions": "Environment/DA_Reactions",
        "choices": ["Guard", "Archer", "Cavalry", "Infantry"],
        "tactics": {
            "formations": [{"layout": layout, "label": label, "spacing": spacing,
                            "rowSpacing": row, "columns": columns, "fitUnitRadius": True}
                           for layout, label, spacing, row, columns in profiles],
            "groups": [{"leaderSquad": number if number != 4 else 0, "leaderMember": 0,
                        "squads": [{"number": number, "formation": style}]}
                       for number, _, _, _, _, style in teams],
        },
        "squads": [{"number": number, "rightSide": number == 4, "troop": troop, "count": count,
                    "spacing": 210, "x": x, "y": y, "yaw": 180 if number == 4 else 0}
                   for number, troop, count, x, y, _ in teams],
        "targets": [],
        "barriers": [{"number": 1, "x": 900, "y": 0, "yaw": 0, "halfLength": 2150,
                      "halfThickness": 50, "bottomZ": -100, "topZ": 900,
                      "mesh": "Environment/Props/SM_Palisade", "gates": [
                          {"key": "MainGate", "label": "中门", "offset": 0, "width": 700, "closed": False},
                          {"key": "NorthGate", "label": "北门", "offset": -1450, "width": 500, "closed": False},
                      ]}],
    }

    # 以错落的修剪草带显示移动距离。两端的边线与仿真边界对齐，所有有体积的布景放在边界外。
    for j in range(-40, 41):
        for i in range(-64, 65):
            inside = abs(i) <= 60 and abs(j) <= 36
            color = "#82A05B" if inside else "#54794C"
            light = (.97 if (i // 10) % 2 else 1.03) + b.rng.uniform(-.023, .023)
            light += .04 * math.sin(.21 * i + .19 * j)
            b.quad(*(b.point((i+dx, j+dy, 0)) for dx, dy in
                     ((-.5, -.5), (.5, -.5), (.5, .5), (-.5, .5))), tint(color, light))

    # 三条训练道的起点与对岸对应。地表粉线只作对照标记，不改变通行代价或提供隐形目标。
    for _, _, _, _, y, _ in teams[:3]:
        lane = -y / 100
        for x, color in ((-42, "#B8E1D1"), (32, "#F2D897")):
            for side in (-1, 1):
                for end in (-1, 1):
                    b.box(x + side*5, lane + end*8.5, .01, 2, .16, .025, color)
                    b.box(x + side*6, lane + end*7.5, .01, .16, 2, .025, color)
        for x in range(-32, 27, 4):
            b.box(x, lane, .008, .9, .13, .02, "#CED097")
        b.add("Banner", -62, lane, -80, 1.25)
    for side in (-1, 1):
        for i in range(-60, 61, 5):
            b.box(i, side * 36.5, .01, .18, 1.4 if i % 10 == 0 else .7, .025, "#E3D394")
            b.add(b.rng.choice(("Pine", "Oak", "Rocks")), i+b.rng.uniform(-1, 1),
                  side*b.rng.uniform(38.5, 39.6), b.rng.randrange(360), b.rng.uniform(.6, 1.0))
        for j in range(-34, 35, 6):
            if side > 0 or min(abs(j+y/100) for _, _, _, _, y, _ in teams[:3]) > 3:
                b.add(b.rng.choice(("Oak", "Rocks")), side*62.8, j, 90, .86)
    return b


if __name__ == "__main__":
    sys.dont_write_bytecode = True
    from combat_layout import combat
    from hydrology_layout import hydrology
    from environment_layout import environment
    from skills_layout import skills
    from showcase_layout import showcase
    from grand_battle_layout import grand_battle
    from campaign_march_layout import campaign_march
    from city_build_layout import city_build
    from conquest_layout import conquest, encounter

    target = Path(sys.argv[1])
    target.mkdir(parents=True, exist_ok=True)
    for build in (campaign, city, battle, elements, navigation, formation, combat, hydrology, environment, skills,
                  showcase, campaign_march, city_build, grand_battle, conquest, encounter):
        board = build()
        board.write(target)
        print(board.name, len(board.props), len(board.faces))
