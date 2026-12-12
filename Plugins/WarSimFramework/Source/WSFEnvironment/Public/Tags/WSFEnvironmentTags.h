// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NativeGameplayTags.h"

/**
 * @file WSFEnvironmentTags.h
 * @brief 自然环境物理层（WSFEnvironment）注册导出的分层嵌套原生 GameplayTags。
 * C++17 嵌套命名空间层级与 UE GameplayTag 字符串层级（"WSF.<Domain>.<Name>"）严格 1:1 镜像对齐。
 */
namespace WSFTags::Terrain
{
	/** 开阔平原（WSF.Terrain.Plain） */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Plain);
	/** 林地（WSF.Terrain.Forest）：提供隐蔽与远程遮挡，干燥时高度易燃 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Forest);
	/** 浅滩/河床（WSF.Terrain.ShallowWater）：涉水减速，严寒结冰，上游决堤行洪道 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(ShallowWater);
	/** 高台/坡地（WSF.Terrain.HighPlateau）：居高临下射程与平射遮挡优势 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(HighPlateau);
	/** 焦土（WSF.Terrain.ScorchedEarth）：火海燃尽后的惰性地表，单局内不再复燃 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(ScorchedEarth);
}

namespace WSFTags::Element
{
	/** 烈火（WSF.Element.Fire）：顺风蔓延、灼烧伤士气、子夜动态发光照亮视野 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Fire);
	/** 易燃火油（WSF.Element.FlammableOil）：遇火爆燃并延长燃烧时间 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(FlammableOil);
	/** 浓烟/水蒸气（WSF.Element.DenseSmoke）：水火交融产物，阻断跨格直线索敌视线 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(DenseSmoke);
	/** 泥沼（WSF.Element.MudBog）：暴雨浸泡低洼地形成，大幅迟滞骑兵与重械移速 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MudBog);
	/** 严寒冰封（WSF.Element.FreezeIce）：冻结浅水表面供部队踏冰通行 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(FreezeIce);
	/** 洪水漫灌（WSF.Element.WaterFlood）：决堤洪水，灭火化烟并冲刷低地 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(WaterFlood);
	/** 滚石/巨砾冲击（WSF.Element.BoulderShock）：改变地形高程并砸碎冰面 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(BoulderShock);
}

namespace WSFTags::Weather
{
	/** 晴朗无云（WSF.Weather.Clear） */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Clear);
	/** 劲风/东风大作（WSF.Weather.EastGale）：显著加速顺风火势蔓延并影响抛射箭矢射程 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(EastGale);
	/** 倾盆暴雨（WSF.Weather.HeavyRain）：提高湿度抑制起火，软化低地泥沼 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(HeavyRain);
	/** 严寒暴雪（WSF.Weather.FreezingSnow）：触发浅水河面结冰 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(FreezingSnow);
	/** 迷雾锁江（WSF.Weather.DenseFog）：全局压缩白昼与夜间基础索敌视野半径 */
	WSFENVIRONMENT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(DenseFog);
}
