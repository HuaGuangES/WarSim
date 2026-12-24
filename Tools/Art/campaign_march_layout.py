# Copyright WarSim Team. All Rights Reserved.
"""战略地图只保存初始图和集团军。可交互的道路、驻军、库存全部来自运行中的战略视图。"""

from layouts import Board


def campaign_march():
    board = Board("07_Campaign", 46, 30, 54, 55, -90, 107, "#476957", lawn=False)
    for vertex in board.vertices:
        vertex[2] -= .30
    for side in (-1, 1):
        for x, y, size in ((-18, 10, .9), (-17, 12, .62), (-15.8, 11.8, .8),
                           (-7, 12.2, .54), (9, 11.7, .83), (10.2, 12, .62), (19.4, 4, .82)):
            board.add("Pine", side*x, side*y, size=size, z=-.30)

    def site(i, label, x, y, owner, grain=0):
        return {"label": label, "grain": grain, "node": {"nodeId": {"value": i}, "ownerGroupId": owner,
                "mapPos2D": {"x": x, "y": y}, "bBlocksForeignGroupTransit": owner != -1}}

    def road(i, a, b, cost):
        return {"edgeId": i, "nodeA": {"value": a}, "nodeB": {"value": b}, "baseCostMultiplier": cost}

    def army(i, start, troop, goal=-1):
        return {"id": {"value": i}, "faction": {"value": i}, "troopRow": troop, "soldiers": 500,
                "station": {"value": start}, "destination": {"value": goal}, "speed": 220,
                "grain": 8, "grainCapacity": 12, "rations": 3}

    board.settings_actor = "/Script/WSFScenario.WSFCampaignScenario"
    board.settings = {
        "title": "战略行军与补给", "openingHint": "左键选中西仓驻军，右键东关下令，空格开始相向行军",
        "player": {"value": 1}, "secondsPerPhase": 1.5, "bStartPaused": True,
        "settlements": [site(1, "西仓", -1400, 0, 1, 120), site(2, "西关", -700, 0, 1),
                        site(3, "东关", 700, 0, 2), site(4, "东仓", 1400, 0, 2, 120),
                        site(5, "北岭", 0, -650, -1), site(6, "南渡", 0, 650, -1)],
        "roads": [road(1, 1, 2, 1), road(2, 2, 3, 1), road(3, 3, 4, 1),
                  road(4, 2, 5, 1.5), road(5, 5, 3, 1.5), road(6, 2, 6, 1.2), road(7, 6, 3, 1.2)],
        "armies": [army(1, 1, "Infantry"), army(2, 4, "Guard", 2)]
    }
    return board
