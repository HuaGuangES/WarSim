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

    def __init__(self, name, width, depth, scale, pitch, yaw, seed, surface="#92B665"):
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
        self.lawn()

    def tri(self, ids, color):
        self.faces.append([*ids, color])

    def point(self, p):
        self.vertices.append([round(x, 5) for x in p])
        return len(self.vertices) - 1

    def quad(self, a, b, c, d, color):
        self.tri((a, b, c), color)
        self.tri((a, c, d), color)

    def add(self, mesh, x, y, angle=-90, size=1.0, z=0.0, side=0, action=0):
        self.props.append([mesh, x, y, z, angle, size, side, action])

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
        b.add("Cavalry", -23+i*1.65, 4-i*.84, -25, .82)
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
        b.add("Guard", -6+i*2,-7,-90,.9)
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
                b.add(kind,sign*(x+.11*abs(line)),y,theta,1.0,.03,side,1)
        for x in (9,12.6,16.2):
            for y in (-9.3,-7.6,7.6,9.3):
                b.add("Cavalry", sign*x,y,theta,1,.02,side,2)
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


if __name__ == "__main__":
    target = Path(sys.argv[1])
    target.mkdir(parents=True, exist_ok=True)
    for build in (campaign, city, battle, elements):
        board = build()
        board.write(target)
        print(board.name, len(board.props), len(board.faces))
