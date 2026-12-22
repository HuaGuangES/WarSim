# Copyright WarSim Team. All Rights Reserved.
"""有限蓄水量的渡口。坐标按场地格心填写，运行时水量和流向均由环境仿真计算。"""

from layouts import Board


def hydrology():
    seed = 104
    b = Board("04_Hydrology", 47, 31, 64, 48, -90, seed, lawn=False)

    # 保留一层低于最低河床的台座，战场上方不铺任何静态水面或假地皮。
    for vertex in b.vertices:
        vertex[2] -= 1.35

    def elevation(x, y):
        # 顶部蓄水区利用场地北界封口。两侧山脊和坝肩高于初始水面，中间只留五格泄口。
        if y <= -6:
            if abs(x) <= 5:
                return 400
            return max(220, 980 - 145 * (abs(x) - 6))
        if y == -5:
            return 160 if abs(x) <= 2 else max(220, 980 - 135 * max(0, abs(x) - 6))
        # 西东两岸到浅滩每格高差 44 厘米。下游的低洼河床先吸纳来水。
        return min(220, 44 * max(0, abs(x) - 2)) - max(0, min(90, (y - 6) * 18, (5 - abs(x)) * 30))

    b.field = {
        "width": 45, "height": 27, "cellSize": 100,
        "cells": [[elevation(x, y), 0] for y in range(-13, 14) for x in range(-22, 23)],
        "palette": ["Environment/Terrain/DA_Plain"],
    }

    def region(x0, y0, x1, y1, depth, gate=""):
        return dict(x0=x0+22, y0=y0+13, x1=x1+22, y1=y1+13, depth=depth, damGate=gate)

    b.scenario = {
        "mode": "/Script/WSFSandbox.WSFMarchSandboxMode",
        "title": "04   水文与渡口", "seed": seed, "tags": ["WSF.WaterCrossing"],
        "dynamicTerrain": True, "groundBackdrop": True, "startPaused": True, "pauseOnArrival": False,
        "unlimitedCombat": True, "tacticalContactDistance": 0,
        "troops": "Examples/Data/Tactics/DT_TacticalTroops", "heroes": "Examples/Data/DT_Heroes",
        "rules": "Battle/DA_BattleRules", "reactions": "Environment/DA_Reactions",
        "choices": ["Infantry", "Guard", "Cavalry"],
        "waterRegions": [region(-5, -13, 5, -6, 520), region(-2, -5, 2, -5, 0, "Sluice"),
                         region(-2, -4, 2, 13, 30)],
        "terrainSamples": [[-400, -800], [0, 100], [0, 925]],
        "tactics": {
            "formations": [{"layout": "Line", "label": "横阵", "spacing": 150,
                            "rowSpacing": 150, "columns": 3, "fitUnitRadius": True}],
            "groups": [{"leaderSquad": 1, "leaderMember": 0, "squads": [{"number": 1, "formation": 0}]},
                       {"leaderSquad": 0, "leaderMember": 0, "squads": [{"number": 2, "formation": 0}]}],
        },
        "squads": [{"number": 1, "rightSide": False, "troop": "Infantry", "count": 3,
                    "spacing": 150, "x": -1400, "y": 100, "yaw": 0},
                   {"number": 2, "rightSide": True, "troop": "WoodenDummy", "count": 1,
                    "spacing": 150, "x": 1900, "y": 1000, "yaw": 180}],
        "targets": [],
        "barriers": [{"number": 1, "x": 0, "y": -500, "yaw": 90, "halfLength": 250,
                      "halfThickness": 50, "bottomZ": 140, "topZ": 980, "channels": 7,
                      "mesh": "Environment/Props/SM_Palisade", "fitHeight": True,
                      "gates": [{"key": "Sluice", "label": "水坝", "offset": 0,
                                 "width": 500, "closed": True}]}],
    }
    # 东南角留出封闭观察营，隔开对面部队，避免自动接战打断玩家反复试水。
    for number, x, y, yaw in ((2, 1600, 1000, 0), (3, 1900, 700, 90)):
        b.scenario["barriers"].append({
            "number": number, "x": x, "y": y, "yaw": yaw, "halfLength": 350,
            "halfThickness": 35, "bottomZ": 205, "topZ": 520, "channels": 7,
            "mesh": "Environment/Props/SM_Palisade", "fitHeight": True, "gates": []})

    # 仅在边界外摆放装饰。运行时地面和水面从同一个高度场读取。
    for side in (-1, 1):
        for i in range(-12, 13, 3):
            b.add(b.rng.choice(("Pine", "Oak", "Rocks")), side*23.2, i, b.rng.randrange(360), .96, -1.35)
    return b
