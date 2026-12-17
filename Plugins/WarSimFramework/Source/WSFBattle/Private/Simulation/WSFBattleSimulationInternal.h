// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "BattleField/WSFBattleField25D.h"
#include "GameplayTagContainer.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Tags/WSFBattleTags.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Tags/WSFUnitTags.h"

/**
 * @file WSFBattleSimulationInternal.h
 * @brief 战术仿真各子系统共享的确定性几何运算、物理常量与标签解析规则。
 */

/**
 * 仅供战术模块内部使用。几何计算采用世界厘米，朝向计算采用弧度。
 */
namespace WSFBattleSimInternal
{
	/** 缺少通行配置时使用的相邻格最大高差（厘米）。 */
	inline constexpr float DefaultMaxClimbDelta = 150.0f;

	/** 连续高打低战术优势的基准高差单位（每高出 200cm 折算为 1 档连续高地加成）。 */
	inline constexpr float HighGroundElevationUnitCm = 200.0f;

	/** 发生近战冲击所需的最小闭合速度（厘米/秒）。带速接敌与碰撞结算使用同一阈值。 */
	inline constexpr float MinImpactSpeed = 85.0f;

	/** 抛射轨迹竖直加速度的绝对值（厘米/秒²）。 */
	inline constexpr float ProjectileGravityZ = 980.0f;

	/** 环境更新的固定步长（秒），对应每秒 5 次求解。 */
	inline constexpr float EnvAutomataIntervalSeconds = 0.2f;

	/** 无额外地形变化时，双向流场的刷新间隔（秒）。 */
	inline constexpr float FlowFieldRefreshIntervalSeconds = 0.5f;

	/** WSFBattle 业务层对 WSFSpatial 自定义碰撞位 Custom0 的约定：标记可被破障/爆破技能移除的动态障碍。 */
	inline constexpr uint8 DestructibleObstacleLayerBit = static_cast<uint8>(EWSFObstacleCollisionLayer::Custom0);

	/** 使用预先计算的朝向旋转局部偏移，适用于同一阵型的大批槽位。 */
	FORCEINLINE FVector2f RotateVector2D(const FVector2f& LocalVec, float CosAngle, float SinAngle)
	{
		return FVector2f(
			LocalVec.X * CosAngle - LocalVec.Y * SinAngle,
			LocalVec.X * SinAngle + LocalVec.Y * CosAngle);
	}

	/** 按弧度旋转单个平面向量，正弦和余弦由确定性数学库求值。 */
	FORCEINLINE FVector2f RotateVector2D(const FVector2f& LocalVec, float AngleRad)
	{
		float SinAngle = 0.0f;
		float CosAngle = 1.0f;
		WSFFloatMath::SinCosRad(AngleRad, SinAngle, CosAngle);
		return RotateVector2D(LocalVec, CosAngle, SinAngle);
	}

	/** 将朝向归一到以零为中心的一个周期内。 */
	FORCEINLINE float WrapAngleRad(float AngleRad)
	{
		return WSFFloatMath::WrapAnglePi(AngleRad);
	}

	/** 沿最短角差插值，限制单步权重以避免越过目标方向。 */
	FORCEINLINE float InterpAngleRad(float CurrentRad, float TargetRad, float DeltaTime, float InterpSpeed)
	{
		const float Diff = WrapAngleRad(TargetRad - CurrentRad);
		const float Step = FMath::Clamp(DeltaTime * InterpSpeed, 0.0f, 1.0f);
		return WrapAngleRad(CurrentRad + Diff * Step);
	}

	/** 计算点到有限线段的距离平方，退化线段按起点处理。 */
	FORCEINLINE float PointToSegmentDistSq2D(FVector2f Point, FVector2f SegA, FVector2f SegB)
	{
		const FVector2f AB = SegB - SegA;
		const float LenSq = AB.SizeSquared();
		if (LenSq <= KINDA_SMALL_NUMBER)
		{
			return FVector2f::DistSquared(Point, SegA);
		}
		const float T = FMath::Clamp(FVector2f::DotProduct(Point - SegA, AB) / LenSq, 0.0f, 1.0f);
		const FVector2f Closest = SegA + AB * T;
		return FVector2f::DistSquared(Point, Closest);
	}

	/** 在战场平面内判断目标点是否落入关键帧指定的技能范围。 */
	inline bool IsPointInSkillShape25D(
		FVector2f Point,
		FVector2f ShapeCenter,
		FVector2f ForwardDir,
		EWSFSkillShape25D Shape,
		FVector2f ExtentsOrRadiusAngle)
	{
		switch (Shape)
		{
		case EWSFSkillShape25D::GlobalField:
			return true;

		case EWSFSkillShape25D::Circle:
		{
			const float Radius = FMath::Max(0.0f, ExtentsOrRadiusAngle.X);
			return FVector2f::DistSquared(Point, ShapeCenter) <= (Radius * Radius);
		}

		case EWSFSkillShape25D::SectorCone:
		{
			const float Radius = FMath::Max(0.0f, ExtentsOrRadiusAngle.X);
			const FVector2f Delta = Point - ShapeCenter;
			const float DistSq = Delta.SizeSquared();
			if (DistSq > (Radius * Radius))
			{
				return false;
			}
			if (DistSq <= KINDA_SMALL_NUMBER)
			{
				return true;
			}
			const float HalfAngleRad = FMath::DegreesToRadians(FMath::Clamp(ExtentsOrRadiusAngle.Y, 1.0f, 180.0f));
			const float CosThreshold = WSFFloatMath::CosRad(HalfAngleRad);
			const FVector2f DirToPoint = Delta / FMath::Sqrt(DistSq);
			return FVector2f::DotProduct(DirToPoint, ForwardDir) >= CosThreshold;
		}

		case EWSFSkillShape25D::OrientedBox:
		{
			const FVector2f Rel = Point - ShapeCenter;
			const FVector2f RightDir(-ForwardDir.Y, ForwardDir.X);
			const float ForwardProj = FMath::Abs(FVector2f::DotProduct(Rel, ForwardDir));
			const float RightProj = FMath::Abs(FVector2f::DotProduct(Rel, RightDir));
			return ForwardProj <= FMath::Max(1.0f, ExtentsOrRadiusAngle.X)
				&& RightProj <= FMath::Max(1.0f, ExtentsOrRadiusAngle.Y);
		}

		default:
			return false;
		}
	}

	/** 为宿主自定义标签提供关键词兼容匹配。 */
	FORCEINLINE bool CustomTagContainsKeywordFallback(const FGameplayTag& Tag, const TCHAR* Keyword)
	{
		if (!Tag.IsValid() || Keyword == nullptr)
		{
			return false;
		}
		return Tag.GetTagName().ToString().Contains(Keyword, ESearchCase::IgnoreCase);
	}

	/** 根据兵种能力与标签判断是否采用骑兵规则。 */
	inline bool IsMountedCavalryArchetype(
		bool bExplicitMountedFlag,
		const FGameplayTag& MoveTypeTag,
		const FGameplayTag& TroopCategoryTag)
	{
		if (bExplicitMountedFlag)
		{
			return true;
		}

		if (MoveTypeTag.IsValid())
		{
			if (MoveTypeTag.MatchesTag(WSFTags::MoveType::Cavalry))
			{
				return true;
			}
			const bool bKnownNonCavalryMove = MoveTypeTag.MatchesTag(WSFTags::MoveType::Infantry)
				|| MoveTypeTag.MatchesTag(WSFTags::MoveType::Aquatic)
				|| MoveTypeTag.MatchesTag(WSFTags::MoveType::Siege);
			if (!bKnownNonCavalryMove
				&& (CustomTagContainsKeywordFallback(MoveTypeTag, TEXT("Cavalry"))
					|| CustomTagContainsKeywordFallback(MoveTypeTag, TEXT("Mounted"))))
			{
				return true;
			}
		}

		if (TroopCategoryTag.IsValid())
		{
			if (TroopCategoryTag.MatchesTag(WSFTags::Troop::Cavalry))
			{
				return true;
			}
			const bool bKnownNonCavalryTroop = TroopCategoryTag.MatchesTag(WSFTags::Troop::Infantry)
				|| TroopCategoryTag.MatchesTag(WSFTags::Troop::Spear)
				|| TroopCategoryTag.MatchesTag(WSFTags::Troop::Ranged)
				|| TroopCategoryTag.MatchesTag(WSFTags::Troop::Siege);
			if (!bKnownNonCavalryTroop
				&& (CustomTagContainsKeywordFallback(TroopCategoryTag, TEXT("Cavalry"))
					|| CustomTagContainsKeywordFallback(TroopCategoryTag, TEXT("Mounted"))))
			{
				return true;
			}
		}

		return false;
	}

	/** 读取军团的骑兵能力，兼容仅声明标签的旧数据。 */
	FORCEINLINE bool IsCavalrySquad(const FWSFSquadRuntime& Squad)
	{
		return Squad.bIsMountedCavalry
			|| IsMountedCavalryArchetype(Squad.bIsMountedCavalry, Squad.MovementTypeTag, Squad.TroopCategoryTag);
	}

	/** 结合显式能力与兵种标签识别重型攻城单位。 */
	inline bool IsHeavySiegeArchetype(
		bool bExplicitSiegeFlag,
		const FGameplayTag& MoveTypeTag,
		const FGameplayTag& TroopCategoryTag)
	{
		if (bExplicitSiegeFlag)
		{
			return true;
		}

		if (TroopCategoryTag.IsValid())
		{
			if (TroopCategoryTag.MatchesTag(WSFTags::Troop::Siege))
			{
				return true;
			}
			const bool bKnownNonSiegeTroop = TroopCategoryTag.MatchesTag(WSFTags::Troop::Infantry)
				|| TroopCategoryTag.MatchesTag(WSFTags::Troop::Spear)
				|| TroopCategoryTag.MatchesTag(WSFTags::Troop::Cavalry)
				|| TroopCategoryTag.MatchesTag(WSFTags::Troop::Ranged);
			if (!bKnownNonSiegeTroop
				&& (CustomTagContainsKeywordFallback(TroopCategoryTag, TEXT("Siege"))
					|| CustomTagContainsKeywordFallback(TroopCategoryTag, TEXT("Catapult"))
					|| CustomTagContainsKeywordFallback(TroopCategoryTag, TEXT("Trebuchet"))))
			{
				return true;
			}
		}

		if (MoveTypeTag.IsValid())
		{
			if (MoveTypeTag.MatchesTag(WSFTags::MoveType::Siege))
			{
				return true;
			}
		}

		return false;
	}

	/** 读取军团的重型攻城能力。 */
	FORCEINLINE bool IsSiegeSquad(const FWSFSquadRuntime& Squad)
	{
		return Squad.bIsHeavySiege
			|| IsHeavySiegeArchetype(Squad.bIsHeavySiege, Squad.MovementTypeTag, Squad.TroopCategoryTag);
	}

	/**
	 * 将武将属性标签归入战斗属性类别，未识别的扩展属性保留为 Unmapped。
	 */
	enum class EWSFHeroAttributeSemantic : uint8
	{
		Unmapped = 0,
		MaxHealth,
		AttackDamage,
		Armor,
		MoveSpeed,
		AttackRange,
		Martial,
		Command,
		Intellect
	};

	/** 将武将属性映射到战斗字段，未知属性不参与覆盖。 */
	inline EWSFHeroAttributeSemantic ClassifyHeroAttributeTag(const FGameplayTag& AttrTag)
	{
		if (!AttrTag.IsValid())
		{
			return EWSFHeroAttributeSemantic::Unmapped;
		}

		// 优先按原生武将属性标签的父子层级匹配。
		if (AttrTag.MatchesTag(WSFTags::Attr::Hero::MaxHealth))
		{
			return EWSFHeroAttributeSemantic::MaxHealth;
		}
		if (AttrTag.MatchesTag(WSFTags::Attr::Hero::AttackDamage))
		{
			return EWSFHeroAttributeSemantic::AttackDamage;
		}
		if (AttrTag.MatchesTag(WSFTags::Attr::Hero::Armor))
		{
			return EWSFHeroAttributeSemantic::Armor;
		}
		if (AttrTag.MatchesTag(WSFTags::Attr::Hero::MoveSpeed))
		{
			return EWSFHeroAttributeSemantic::MoveSpeed;
		}
		if (AttrTag.MatchesTag(WSFTags::Attr::Hero::Martial))
		{
			return EWSFHeroAttributeSemantic::Martial;
		}
		if (AttrTag.MatchesTag(WSFTags::Attr::Hero::Command))
		{
			return EWSFHeroAttributeSemantic::Command;
		}
		if (AttrTag.MatchesTag(WSFTags::Attr::Hero::Intellect))
		{
			return EWSFHeroAttributeSemantic::Intellect;
		}

		// 未命中原生层级时再兼容宿主自定义的属性命名。
		if (CustomTagContainsKeywordFallback(AttrTag, TEXT("Health"))
			|| CustomTagContainsKeywordFallback(AttrTag, TEXT("HP")))
		{
			return EWSFHeroAttributeSemantic::MaxHealth;
		}
		if (CustomTagContainsKeywordFallback(AttrTag, TEXT("AttackDamage")))
		{
			return EWSFHeroAttributeSemantic::AttackDamage;
		}
		if (CustomTagContainsKeywordFallback(AttrTag, TEXT("Armor"))
			|| CustomTagContainsKeywordFallback(AttrTag, TEXT("Defense")))
		{
			return EWSFHeroAttributeSemantic::Armor;
		}
		if (CustomTagContainsKeywordFallback(AttrTag, TEXT("MoveSpeed"))
			|| CustomTagContainsKeywordFallback(AttrTag, TEXT("Speed")))
		{
			return EWSFHeroAttributeSemantic::MoveSpeed;
		}
		if (CustomTagContainsKeywordFallback(AttrTag, TEXT("AttackRange")))
		{
			return EWSFHeroAttributeSemantic::AttackRange;
		}
		if (CustomTagContainsKeywordFallback(AttrTag, TEXT("Martial"))
			|| CustomTagContainsKeywordFallback(AttrTag, TEXT("Might"))
			|| CustomTagContainsKeywordFallback(AttrTag, TEXT("Strength"))
			|| CustomTagContainsKeywordFallback(AttrTag, TEXT("Valor")))
		{
			return EWSFHeroAttributeSemantic::Martial;
		}
		if (CustomTagContainsKeywordFallback(AttrTag, TEXT("Command"))
			|| CustomTagContainsKeywordFallback(AttrTag, TEXT("Leadership")))
		{
			return EWSFHeroAttributeSemantic::Command;
		}
		if (CustomTagContainsKeywordFallback(AttrTag, TEXT("Intellect"))
			|| CustomTagContainsKeywordFallback(AttrTag, TEXT("Strategy")))
		{
			return EWSFHeroAttributeSemantic::Intellect;
		}

		return EWSFHeroAttributeSemantic::Unmapped;
	}

	/** 判断技能是否属于战前军师技类别。 */
	inline bool IsAdvisorStratagemSkillCategory(const FGameplayTag& CategoryTag)
	{
		if (!CategoryTag.IsValid())
		{
			return false;
		}
		if (CategoryTag.MatchesTag(WSFTags::Skill::Category::AdvisorStratagem))
		{
			return true;
		}
		if (CategoryTag.MatchesTag(WSFTags::Skill::Category::HeroActive))
		{
			return false;
		}
		return CustomTagContainsKeywordFallback(CategoryTag, TEXT("Stratagem"))
			|| CustomTagContainsKeywordFallback(CategoryTag, TEXT("Advisor"))
			|| CustomTagContainsKeywordFallback(CategoryTag, TEXT("PreBattle"));
	}

	/** 判断技能是否属于战中武将主动技类别。 */
	inline bool IsHeroActiveCombatSkillCategory(const FGameplayTag& CategoryTag)
	{
		if (!CategoryTag.IsValid())
		{
			return false;
		}
		if (CategoryTag.MatchesTag(WSFTags::Skill::Category::HeroActive))
		{
			return true;
		}
		if (CategoryTag.MatchesTag(WSFTags::Skill::Category::AdvisorStratagem))
		{
			return false;
		}
		return CustomTagContainsKeywordFallback(CategoryTag, TEXT("HeroActive"))
			|| CustomTagContainsKeywordFallback(CategoryTag, TEXT("Combat"));
	}

	/** 识别触发结冰语义的元素标签。 */
	inline bool IsFreezeIceElementTag(const FGameplayTag& Tag)
	{
		if (!Tag.IsValid())
		{
			return false;
		}
		if (Tag.MatchesTag(WSFTags::Element::FreezeIce))
		{
			return true;
		}
		if (Tag.MatchesTag(WSFTags::Element::Fire)
			|| Tag.MatchesTag(WSFTags::Element::FlammableOil)
			|| Tag.MatchesTag(WSFTags::Element::DenseSmoke)
			|| Tag.MatchesTag(WSFTags::Element::MudBog)
			|| Tag.MatchesTag(WSFTags::Element::WaterFlood)
			|| Tag.MatchesTag(WSFTags::Element::BoulderShock))
		{
			return false;
		}
		return CustomTagContainsKeywordFallback(Tag, TEXT("Ice"))
			|| CustomTagContainsKeywordFallback(Tag, TEXT("Freeze"))
			|| CustomTagContainsKeywordFallback(Tag, TEXT("Frost"));
	}

	/** 识别可以提供照明的语义标签。 */
	inline bool IsLightSourceSemanticTag(const FGameplayTag& Tag)
	{
		if (!Tag.IsValid())
		{
			return false;
		}
		return Tag.MatchesTag(WSFTags::Element::Fire)
			|| CustomTagContainsKeywordFallback(Tag, TEXT("Light"))
			|| CustomTagContainsKeywordFallback(Tag, TEXT("Torch"))
			|| CustomTagContainsKeywordFallback(Tag, TEXT("Brazier"));
	}

	/** 识别与水坝相关的环境标签。 */
	inline bool IsWaterDamSemanticTag(const FGameplayTag& Tag)
	{
		if (!Tag.IsValid())
		{
			return false;
		}
		return Tag.MatchesTag(WSFTags::Element::WaterFlood)
			|| CustomTagContainsKeywordFallback(Tag, TEXT("Dam"));
	}
}
