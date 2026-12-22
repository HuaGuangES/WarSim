# Copyright WarSim Team. All Rights Reserved.
"""天气与视野对照。中央留出没有地形遮挡的射线，光源与观测者分居两侧。"""

from layouts import Board


def environment():
    seed = 105
    b = Board("05_Environment", 47, 31, 64, 48, -90, seed, lawn=False)
    for vertex in b.vertices:
        vertex[2] -= 1.35

    def surface(x, y):
        if -6 <= x <= 6 and 8 <= y <= 11:
            return [-35, 2]
        if y <= -6 and 4 <= abs(x) <= 18:
            return [0, 1]
        return [0, 0]

    b.field = {
        "width": 45, "height": 27, "cellSize": 100,
        "cells": [surface(x, y) for y in range(-13, 14) for x in range(-22, 23)],
        "palette": ["Environment/Terrain/DA_Plain", "Environment/Terrain/DA_Forest",
                    "Environment/Terrain/DA_ShallowWater"],
    }
    # 双方初始相距 16 米，位于晴天有效射程内、浓雾可视距离外。
    # 篝火偏离目标三格，便于独立验证受照目标与未受照观察者。
    b.scenario = {
        "mode": "/Script/WSFSandbox.WSFMarchSandboxMode",
        "title": "05   天气与视野", "seed": seed, "tags": ["WSF.VisibilityComparison"],
        "combatInspection": True, "inspectionLights": [{"x": 30, "y": 16}],
        "trajectory": 1, "disableScatter": True, "unlimitedCombat": True,
        "dynamicTerrain": True, "groundBackdrop": True, "startPaused": True,
        "pauseOnArrival": False, "tacticalContactDistance": 0,
        "troops": "Examples/Data/Tactics/DT_TacticalTroops", "heroes": "Examples/Data/DT_Heroes",
        "rules": "Battle/DA_BattleRules", "reactions": "Environment/DA_Reactions",
        "choices": ["Archer", "Infantry", "Guard", "Cavalry"],
        "waterRegions": [{"x0": 16, "y0": 21, "x1": 28, "y1": 24, "depth": 30}],
        "tactics": {
            "formations": [{"layout": "Line", "label": "横阵", "spacing": 150,
                            "rowSpacing": 150, "columns": 3, "fitUnitRadius": True}],
            "groups": [{"leaderSquad": 1, "leaderMember": 0, "squads": [{"number": 1, "formation": 0}]},
                       {"leaderSquad": 0, "leaderMember": 0, "squads": [{"number": 2, "formation": 0}]}],
        },
        "squads": [{"number": 1, "rightSide": False, "troop": "Archer", "count": 1,
                    "spacing": 150, "x": -800, "y": 0, "yaw": 0},
                   {"number": 2, "rightSide": True, "troop": "WoodenDummy", "count": 1,
                    "spacing": 150, "x": 800, "y": 0, "yaw": 180}],
        "targets": [], "barriers": [],
    }
    for side in (-1, 1):
        for x in range(5, 19, 3):
            for y in (7, 11):
                b.add(b.rng.choice(("Pine", "Oak")), side*x, y+b.rng.uniform(-.7, .7),
                      b.rng.randrange(360), b.rng.uniform(.75, 1.1))
    return b
