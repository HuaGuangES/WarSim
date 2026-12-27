# Copyright WarSim Team. All Rights Reserved.
"""沿用战略道路和城建配方，两军在主路相遇后由正式战略入口交接。"""

from campaign_march_layout import campaign_march
from city_build_layout import city_build


def conquest():
    board = campaign_march()
    board.name = "10_Conquest"
    city = city_build().settings
    settings = board.settings
    settings.update(title="战略战术往返", openingHint="西仓先建农田，退格回图，选西仓军团向东关行军，接敌后按回车",
                    encounterMap="/WarSimFramework/Examples/Maps/L_Encounter.L_Encounter",
                    battleExperience=20, startingCity={"value": 1}, plans=city["plans"],
                    encounterTroops="/WarSimFramework/Examples/Data/Tactics/DT_TacticalTroops.DT_TacticalTroops")
    home = settings["settlements"][0]
    home.update(materials=48, grain=0, gridSize=city["settlements"][0]["gridSize"],
                blockedCells=city["settlements"][0]["blockedCells"])
    for army, count in zip(settings["armies"], (60, 48)):
        army.update(soldiers=count, grain=3,
                    heroes=[{"heroId": army["id"], "heroRowName": "Commander", "factionId": army["faction"]}])
    return board


def encounter():
    board = campaign_march()
    board.name = "Encounter"
    board.settings = {"title": "遭遇战", "bEncounterStage": True,
                      "encounterPreset": "/WarSimFramework/Examples/Data/DA_Scenario_06_Skills.DA_Scenario_06_Skills",
                      "detachments": [
                          {"source": source, "troop": troop, "weight": weight, "offset": {"x": x, "y": y}}
                          for source, troop, weight, x, y in (
                              ("Infantry", "Infantry", 2, -100, -600),
                              ("Infantry", "Archer", 1, -550, 560),
                              ("Guard", "Guard", 2, -100, -600),
                              ("Guard", "Cavalry", 1, -570, 560))],
                      "encounterTroops": "/WarSimFramework/Examples/Data/Tactics/DT_TacticalTroops.DT_TacticalTroops"}
    return board
