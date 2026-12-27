// Copyright WarSim Team. All Rights Reserved.

#include "Tags/WSFEnvironmentTags.h"
#include "Determinism/WSFFloatDeterminism.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


namespace WSFTags::Terrain
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Plain,         "WSF.Terrain.Plain",         "开阔平原：标准机动通行与骑兵冲锋地形");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Forest,        "WSF.Terrain.Forest",        "林地：提供远程闪避与隐蔽，削弱骑兵冲锋，干燥时高度易燃");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(ShallowWater,  "WSF.Terrain.ShallowWater",  "浅滩/河床：涉水减速，严寒可结冰，上游水坝决堤时作为行洪道");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(HighPlateau,   "WSF.Terrain.HighPlateau",   "高台/坡地：提供居高临下射程加成与平射棱线遮挡");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(ScorchedEarth, "WSF.Terrain.ScorchedEarth", "焦土：草木火油燃尽后的惰性地表，本场单局内不再复燃");
}

namespace WSFTags::Element
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Fire,         "WSF.Element.Fire",         "地表烈火：顺风蔓延、持续灼烧扣减士气、子夜动态发光照亮视野");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(FlammableOil, "WSF.Element.FlammableOil", "易燃火油：遇火爆燃并大幅延长燃烧持续时间");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(DenseSmoke,   "WSF.Element.DenseSmoke",   "浓烟/水蒸气：洪水灭火产物，遮蔽远程直线索敌视野");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(MudBog,       "WSF.Element.MudBog",       "泥沼：暴雨浸泡低地形成，严重迟滞骑兵与攻城重械移速及冲锋动量");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(FreezeIce,    "WSF.Element.FreezeIce",    "严寒冰封：冻结浅水表面形成固态承载面，遇巨石或烈火破冰坠河");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(WaterFlood,   "WSF.Element.WaterFlood",   "洪水漫灌：灭火化烟并改写低洼区域水深通行性");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(BoulderShock, "WSF.Element.BoulderShock", "滚石/巨砾冲击：局部地形高程形变并震碎冰封水面");
}

namespace WSFTags::Weather
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Clear,        "WSF.Weather.Clear",        "晴朗无云：标准能见度与正常干湿度");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(EastGale,     "WSF.Weather.EastGale",     "劲风/东风大作：大幅强化顺风火势蔓延与顺风抛射射程");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(HeavyRain,    "WSF.Weather.HeavyRain",    "倾盆暴雨：加速火焰熄灭并使低洼平地软化为泥沼");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(FreezingSnow, "WSF.Weather.FreezingSnow", "严寒暴雪：环境温度降至冰点以下，触发浅水河道结冰");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(DenseFog,     "WSF.Weather.DenseFog",     "迷雾锁江：全局大幅压缩双方基础索敌视野半径");
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
