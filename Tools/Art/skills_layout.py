# Copyright WarSim Team. All Rights Reserved.
"""武将演武场。近处一组目标测试范围命中，远处单体用于区分不同射程。"""

from layouts import Board


def skills():
    seed = 106
    b = Board("06_Skills", 43, 29, 54, 48, -90, seed, lawn=False)
    for vertex in b.vertices:
        vertex[2] -= 1.35
    b.field = {
        "width": 39, "height": 25, "cellSize": 100,
        "cells": [[-70, 2] if -4 <= x <= 4 and 5 <= y <= 9 else [0, int(6 <= x <= 12 and -7 <= y <= -4)]
                  for y in range(-12, 13) for x in range(-19, 20)],
        "palette": ["Environment/Terrain/DA_Plain", "Environment/Terrain/DA_Forest",
                    "Environment/Terrain/DA_ShallowWater"],
    }
    # 正式场景按同侧军团的平均阵心生成武将。此处初始横坐标为 -300 cm。
    # 两组目标与武将分别相距 600 / 1500 cm，林地提供独立的引燃观察区。
    b.scenario = {
        "mode": "/Script/WSFSandbox.WSFBattleSandboxMode",
        "title": "06   武将与技能", "seed": seed,
        "tags": ["WSF.MarchComparison", "WSF.SkillComparison"],
        "dynamicTerrain": True, "groundBackdrop": True, "startPaused": False,
        "pauseOnArrival": False, "tacticalContactDistance": 0,
        "troops": "Examples/Data/DT_Troops", "heroes": "Examples/Data/DT_SkillHeroes",
        # 处于融冰和自动结冰阈值之间，仅技能令浅水结冰或破冰。
        "ambientColdness": .3,
        "waterRegions": [{"x0": 15, "y0": 17, "x1": 23, "y1": 21, "depth": 65}],
        "extraSkills": ["Battle/Skills/DA_" + name for name in
                        ("Empower", "Earthwork", "Freeze", "Shatter", "Sweep", "Ignite", "Wind", "Rain")],
        "participants": [{"id": 1, "row": "Commander", "rightSide": False}],
        "skillMontage": "Units/Animations/AM_Hero",
        "rules": "Battle/DA_BattleRules", "reactions": "Environment/DA_Reactions",
        "choices": ["Guard", "Infantry", "Archer", "Cavalry"],
        "squads": [{"number": i, "rightSide": i != 1, "troop": troop, "count": count,
                    "spacing": 150, "x": x, "y": 0, "yaw": 0 if i == 1 else 180}
                   for i, troop, count, x in ((1, "Guard", 3, -520), (2, "WoodenDummy", 3, 300),
                                              (3, "WoodenDummy", 1, 1200))],
        "targets": [], "barriers": [],
    }
    # 装饰位于射线和演武区之外，避免用无碰撞布景标示虚假障碍。
    for side in (-1, 1):
        for x in (-16, -10, -4, 4, 10, 16):
            b.add("Banner", x, side * 12, 90 * side, .9)
        for y in range(-10, 11, 3):
            b.add(b.rng.choice(("Oak", "Pine")), side * 19, y, b.rng.randrange(360), .8)
    return b
