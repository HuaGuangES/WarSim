# Copyright WarSim Team. All Rights Reserved.
"""战斗与弹道靶场。布局仅提供初始配置、可切换的障碍和地面参照标志。"""

import math

from layouts import Board, tint


def combat():
    """平地靶道左侧一排九人，右侧一人，北侧可登射台，南侧留出近战朝向对照区。"""
    seed = 103
    b = Board("03_Combat", 51, 33, 64, 48, -90, seed, lawn=False)

    # 格心按 UE 世界坐标排列，单位为米，高程保留厘米。全场共用平原地表，
    # 让登台前后的差异仅来自高程。四面坡道每米升高 60 厘米。
    def elevation(x, y):
        return max(0, min(240, 60*(6-abs(x+7)), 60*(5-abs(y+8))))

    b.field = {
        "width": 45, "height": 27, "cellSize": 100,
        "cells": [[elevation(x, y), 0] for y in range(-13, 14) for x in range(-22, 23)],
        "palette": ["Environment/Terrain/DA_Plain"],
    }

    # 使用 EWSFObstacleCollisionLayer 的物理位。各门覆盖整段障碍，打开后无固定墙垛。
    # 视野屏仅模拟烟幕的几何遮挡，不改变天气、地表元素或射击精度。
    movement, projectile, vision = 1, 2, 4
    solid = movement | projectile | vision
    barriers = (
        ("LowWall", "矮墙", 109, solid),
        ("HighWall", "高墙", 420, solid),
        ("Stakes", "拒马", 109, movement),
        ("ShotScreen", "挡箭屏", 420, projectile),
        ("SightScreen", "烟幕屏", 420, vision),
    )
    b.scenario = {
        "mode": "/Script/WSFSandbox.WSFMarchSandboxMode",
        "title": "03   战斗与弹道", "combatInspection": True, "seed": seed,
        "tags": ["WSF.CombatComparison"], "trajectory": 1, "disableScatter": True,
        "unlimitedCombat": True, "dynamicTerrain": False, "startPaused": True,
        "pauseOnArrival": False, "tacticalContactDistance": 0,
        "troops": "Examples/Data/Tactics/DT_TacticalTroops", "heroes": "Examples/Data/DT_Heroes",
        "rules": "Battle/DA_BattleRules", "reactions": "Environment/DA_Reactions",
        "choices": ["Archer", "Infantry", "Guard", "Cavalry"],
        "tactics": {
            "formations": [{"layout": "Line", "label": "横阵", "spacing": 168,
                            "rowSpacing": 168, "columns": 9, "fitUnitRadius": True}],
            "groups": [{"leaderSquad": 1, "leaderMember": 0, "squads": [{"number": 1, "formation": 0}]},
                       {"leaderSquad": 0, "leaderMember": 0, "squads": [{"number": 2, "formation": 0}]}],
        },
        "squads": [{"number": 1, "rightSide": False, "troop": "Archer", "count": 9,
                    "spacing": 210, "x": -700, "y": 0, "yaw": 0},
                   {"number": 2, "rightSide": True, "troop": "WoodenDummy", "count": 1,
                    "spacing": 210, "x": 700, "y": 0, "yaw": 180}],
        "targets": [],
        "barriers": [{"number": i, "x": 0, "y": 0, "yaw": 0, "halfLength": 500, "halfThickness": 35,
                      "bottomZ": 0, "topZ": top, "channels": mask, "fitHeight": True,
                      "mesh": "Environment/Props/SM_Palisade",
                      "gates": [{"key": key, "label": label, "offset": 0, "width": 1000, "closed": False}]}
                     for i, (key, label, top, mask) in enumerate(barriers, 1)],
    }

    # 每半米一顶点。地面沿实际格心做双线性插值，只有输出模型时才翻转南北轴。
    # 靶道两侧的白线、近战圆和射台标志只画在水平面上，避免横切坡体。
    previous = []
    for j in range(-33, 34):
        row = []
        for i in range(-51, 52):
            x, y = i*.5, -j*.5
            u, v = math.floor(x), math.floor(y)
            z = sum(elevation(u+dx, v+dy)*wx*wy for dx, wx in enumerate((1-x+u, x-u))
                    for dy, wy in enumerate((1-y+v, y-v)))
            row.append(b.point((x, -y, z/100)))
            if i == -51 or j == -33:
                continue
            cx, cy = x-.25, y+.25
            level = elevation(cx, cy)
            if abs(cx) > 22.5 or abs(cy) > 13.5:
                color = "#4B7450"
            elif level > 0:
                color = ("#8E764E", "#A37E54", "#B79562", "#C9AC70", "#E7CC8B")[int(level//60)]
            elif (abs(cy) < 1.5 and abs(cx) < 19) or math.hypot(cx-7, cy-8) < 3.5:
                color = "#C39B64"
            else:
                color = "#799B55" if int((cx+22.5)//5) % 2 else "#84A75E"
            light = b.rng.uniform(.97, 1.03) + .04*math.sin(.47*cx+.32*cy)
            b.quad(previous[len(row)-2], previous[len(row)-1], row[-1], row[-2], tint(color, light))
        previous = row

    def ring(x, y, z, radius, color):
        """分成四段，开口标出前后和两翼，地面图形不参与朝向判定。"""
        for k in range(48):
            if k % 12 in (0, 11):
                continue
            a, c = k*math.tau/48, (k+1)*math.tau/48
            b.quad(*(b.point((x+r*math.cos(t), y+r*math.sin(t), z+.022))
                     for t, r in ((a, radius-.12), (a, radius), (c, radius), (c, radius-.12))), color)

    # 以初始发射点为零点，每米一格、每五米一长线。壁障正投影的两端用短线标出。
    chalk, blue, amber = "#F6E0A2", "#9FEEDB", "#FFCA70"
    ring(-7, 0, 0, 1.1, blue)
    ring(-7, 8, elevation(-7, -8)/100, .9, blue)
    ring(7, 0, 0, 1.1, amber)
    ring(7, -8, 0, 3, chalk)
    for k in range(4):
        angle = k*math.pi/2
        b.box(7+3*math.cos(angle), -8+3*math.sin(angle), .005, 1.1, .17, .025, chalk, angle)
    for side in (-1, 1):
        for x in range(-18, 19):
            major = (x+7) % 5 == 0
            b.box(x, side*1.75, .005, .13 if major else .08, .72 if major else .36, .02, chalk)
        b.box(0, side*5.15, .005, 1.1, .15, .02, amber)
        b.box(0, side*13.5, .005, 45, .09, .02, chalk)
        b.box(side*22.5, 0, .005, .09, 27, .02, chalk)
        # 旗帜和林石全部留在可站立边界以外。镜头前沿只摆低矮石块。
        b.add("Banner", side*23.6, 0, -80, .95)
        for y in (-11, -7, -4, 4, 8, 12):
            b.add(b.rng.choice(("Pine", "Oak", "Rocks")), side*24, y, b.rng.randrange(360), .61)
    for x in range(-22, 23, 3):
        b.add(b.rng.choice(("Pine", "Oak", "Rocks")), x, 15.2, b.rng.randrange(360), b.rng.uniform(.53, .77))
        if abs(x) >= 10:
            b.add("Rocks", x, -15.2, b.rng.randrange(360), b.rng.uniform(.4, .65))
    return b
