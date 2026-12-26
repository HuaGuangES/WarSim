# Copyright WarSim Team. All Rights Reserved.
"""城建实验采用通用据点和施工模板。网格、占地、资源与队列由战略仿真维护。"""

from layouts import Board


def city_build():
    board = Board("08_City", 22, 13, 24, 76, -90, 108, "#507552", lawn=False)
    for vertex in board.vertices:
        vertex[2] -= .25
    for side in (-1, 1):
        for x, y, size in ((7.5, -2.7, .66), (8.6, -2.1, .48), (8.4, 1.6, .58),
                           (7.3, 2.4, .45), (8.5, 3.0, .44), (5.6, 4.4, .36)):
            board.add("Pine", side*x, side*y, size=size, z=-.25)

    def plan(name, w, h, price, phases, grain=0, materials=0, bonus=0):
        return {"type": name, "size": {"x": w, "y": h}, "cost": price, "phases": phases,
                "grain": grain, "materials": materials, "neighborBonus": bonus}

    board.settings_actor = "/Script/WSFScenario.WSFCampaignScenario"
    board.settings = {
        "title": "城建与内政", "openingHint": "灰格禁建    让工坊紧邻农田，比较第 5 段的粮食库存",
        "player": {"value": 1}, "startingCity": {"value": 11}, "secondsPerPhase": 1.5, "bStartPaused": True,
        "settlements": [{"label": "河谷城", "grain": 0, "materials": 48, "gridSize": {"x": 12, "y": 6},
                         "node": {"nodeId": {"value": 11}, "ownerGroupId": 1, "mapPos2D": {"x": 0, "y": 0}},
                         "blockedCells": [{"x": x, "y": y} for x, y in
                                          ((0, 0), (1, 0), (0, 1), (6, 0), (6, 1), (10, 4), (10, 5), (11, 5))]}],
        "plans": [plan("农田", 2, 2, 12, 2, grain=4, bonus=2), plan("工坊", 2, 1, 18, 2, materials=3)]
    }
    return board
