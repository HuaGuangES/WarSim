# Copyright WarSim Team. All Rights Reserved.
"""河谷会战。地表格、实际水深与部队编制均交给插件既有的场景装配流程。"""

from layouts import Board


def grand_battle():
    seed = 109
    width, height = 112, 104
    b = Board("09_GrandBattle", width + 8, height + 8, 157, 52, -90, seed, lawn=False)
    for vertex in b.vertices:
        vertex[2] -= 1.5

    def terrain(x, y):
        # 中央六米浅滩，两岸林带留出正面通道。坡台逐格抬升，让两翼可沿坡接近。
        if x < 3:
            return [-20, 2]
        if 6 < x < 14 and (13 < y < 22 or 35 < y < 42):
            return [0, 1]
        rise = min(7, x - 4, 26 - x, y - 24, 36 - y)
        if rise > 0:
            return [round(18 * rise), 3]
        return [0, 0]

    b.field = {
        "width": width, "height": height, "cellSize": 100,
        "palette": ["Environment/Terrain/DA_" + name for name in
                    ("Plain", "Forest", "ShallowWater", "HighPlateau")],
        "cells": [terrain(abs(x + .5), abs(y + .5))
                  for y in range(-height // 2, height // 2)
                  for x in range(-width // 2, width // 2)],
    }
    # 前军居中，弓手居后，骑兵在两翼。纵深和排间距按不同体型留足净空，阵间留出主将位置。
    rows = [("Guard", 18, 10), ("Infantry", 18, 30), ("Archer", 34, 10), ("Cavalry", 34, 33)]
    # 独立军团服从会战军令。演武场的阵线防御编组在尚未发现目标时会守位。
    squads = []
    for side in (-1, 1):
        for troop, x, y in rows:
            spacing = 160 if troop == "Cavalry" else 110
            for wing in (-1, 1):
                number = len(squads) + 1
                squads.append({"number": number, "troop": troop, "rightSide": side > 0, "count": 100,
                               "spacing": spacing, "x": side * x * 100, "y": wing * y * 100,
                               "yaw": 0 if side < 0 else 180})

    b.scenario = {
        "mode": "/Script/WSFSandbox.WSFBattleSandboxMode",
        "title": "09   千人会战", "seed": seed, "tags": ["WSF.GrandBattle"],
        "dynamicTerrain": True, "groundBackdrop": True, "startPaused": False,
        "pauseOnArrival": False, "tacticalContactDistance": 0, "unlimitedCombat": False,
        "troops": "Examples/Data/Tactics/DT_TacticalTroops", "heroes": "Examples/Data/DT_SkillHeroes",
        "skillMontage": "Units/Animations/AM_Hero",
        "participants": [{"id": i, "row": "Commander", "rightSide": i == 2} for i in (1, 2)],
        "rules": "Battle/DA_BattleRules", "reactions": "Environment/DA_Reactions",
        "choices": [row[0] for row in rows],
        "waterRegions": [{"x0": width // 2 - 3, "x1": width // 2 + 2,
                          "y0": 0, "y1": height - 1, "depth": 20}],
        "squads": squads, "barriers": [], "targets": [],
    }
    # 景物只沿场外台座摆放，河道两端不放模型，避免遮住可通行边界。
    for sign in (-1, 1):
        for x in range(-54, 55, 3):
            if abs(x) > 5:
                b.add(b.rng.choice(("Oak", "Pine", "Rocks")), x, sign * 54, b.rng.randrange(360), 1.1, -1.5)
        for y in range(-48, 49, 6):
            b.add("Banner" if y % 12 == 0 else "Pine", sign * 58, y, -90 * sign, 1.5, -1.5)
    return b
