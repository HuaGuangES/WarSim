# Copyright WarSim Team. All Rights Reserved.
"""可摆放的实验目录。地图路径、显示顺序和可选起点都只在内容侧声明。"""

from layouts import campaign


def showcase():
    board = campaign()
    board.name = "00_Showcase"
    board.settings_actor = "/Script/WSFSandbox.WSFExperimentDirectory"

    def entry(name, title, hint, presets=None):
        number = int(name[:2])
        package = "L_" + name
        return {"title": title, "hint": hint, "seed": 100 + number, "displayNumber": number,
                "map": f"/WarSimFramework/Examples/Maps/{package}.{package}",
                "presets": presets or [{"label": "地图默认"}]}

    gates = [{"label": troop_name + "   /   中门" + ("关闭" if closed else "开启"),
              "troop": troop, "gate": "MainGate", "bClosed": closed}
             for troop, troop_name in (("Infantry", "步兵"), ("Cavalry", "骑兵"))
             for closed in (False, True)]
    board.settings = {
        "title": "战略与战术演武场",
        "entries": [
            entry("01_Navigation", "单军团行动与阵型", "保持兵种和种子相同，切换中门开关。观察军团直行或绕经北门。", gates),
            entry("02_Formation", "多军团协同与阵型", "让多支军团同时穿过隘口，观察队形收缩、分流与重新集结。", [
                {"label": f"主队 {n} 人", "count": n} for n in (18, 9)]),
            entry("03_Combat", "战斗与弹道", "比较平射与抛射。检查障碍对视野、通行和弹道各有什么影响。", [
                {"label": "平射", "trajectory": "DirectFlat"},
                {"label": "抛射", "trajectory": "ParabolicArc"}]),
            entry("04_Hydrology", "水文与地形形变", "改变坝口和河床高度，比较渡口的水深与通行条件。水坝初始关闭。", [
                {"label": "步兵渡口", "troop": "Infantry"},
                {"label": "骑兵渡口", "troop": "Cavalry"}]),
            entry("05_Environment", "天气、元素与视野", "切换昼夜、风向和火源，观察烟雾对发现敌军和出手时机的影响。", [
                {"label": "正午", "hour": 12}, {"label": "子夜", "hour": 0}]),
            entry("06_Skills", "武将与技能", "更换武将和技能。暂停并单步推进，核对动作、命中和状态到期。", [
                {"label": "统领", "heroNumber": 1, "heroRow": "Commander"},
                {"label": "工师", "heroNumber": 1, "heroRow": "Engineer"}]),
            {**entry("07_Campaign", "战略行军与补给", "左键西仓驻军，右键东关，按句号单步。指向道路按 B 封路，指向据点按 O 换旗，F6 保存、F7 复演。"), "bMapDefaults": True},
            {**entry("08_City", "城建与内政", "左键开工，Tab 换建筑，R 旋转，右键拆除。按句号单步，比较相邻与分散布局。F6 存、F7 读。"), "bMapDefaults": True},
            entry("09_GrandBattle", "千人会战", "双方各八百人。比较直接推进与先守八秒再推进，查看渡口、侧翼和各团损失。", [
                {"label": "正午", "hour": 12}, {"label": "子夜", "hour": 0}]),
            {**entry("10_Conquest", "战略战术往返", "西仓建田，退格回图，选军进攻东关。接敌按回车进入布阵，再按回车开战。End 取消返回。"), "bMapDefaults": True},
        ],
        "upcoming": "战略与战术实验    01 — 10",
    }
    return board
