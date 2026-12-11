// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "GameplayTagContainer.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Tags/WSFGameplayTags.h"

/**
 * Shared deterministic 2.5D math, geometry, and canonical GameplayTag helpers
 * used across the internal WSFBattle simulation compilation units.
 */
namespace WSFBattleSimInternal
{
	inline constexpr float DefaultMaxClimbDelta = 150.0f;
	inline constexpr float DeepWaterImpassableDepth = 120.0f;
	inline constexpr float ProjectileGravityZ = 980.0f;
	inline constexpr float EnvAutomataIntervalSeconds = 0.2f; // 5Hz natural physics step
	inline constexpr float FlowFieldRefreshIntervalSeconds = 0.5f;

	// ========================================================================
	// 2D / 2.5D Deterministic Geometry & Angle Helpers
	// ========================================================================

	FORCEINLINE FVector2f RotateVector2D(const FVector2f& LocalVec, float CosAngle, float SinAngle)
	{
		return FVector2f(
			LocalVec.X * CosAngle - LocalVec.Y * SinAngle,
			LocalVec.X * SinAngle + LocalVec.Y * CosAngle);
	}

	FORCEINLINE FVector2f RotateVector2D(const FVector2f& LocalVec, float AngleRad)
	{
		float SinAngle = 0.0f;
		float CosAngle = 1.0f;
		FMath::SinCos(&SinAngle, &CosAngle, AngleRad);
		return RotateVector2D(LocalVec, CosAngle, SinAngle);
	}

	FORCEINLINE float WrapAngleRad(float AngleRad)
	{
		while (AngleRad > UE_PI)
		{
			AngleRad -= UE_TWO_PI;
		}
		while (AngleRad < -UE_PI)
		{
			AngleRad += UE_TWO_PI;
		}
		return AngleRad;
	}

	FORCEINLINE float InterpAngleRad(float CurrentRad, float TargetRad, float DeltaTime, float InterpSpeed)
	{
		const float Diff = WrapAngleRad(TargetRad - CurrentRad);
		const float Step = FMath::Clamp(DeltaTime * InterpSpeed, 0.0f, 1.0f);
		return WrapAngleRad(CurrentRad + Diff * Step);
	}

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
			const float CosThreshold = FMath::Cos(HalfAngleRad);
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

	// ========================================================================
	// Canonical WSFGameplayTags + Explicit Flag Resolvers
	// (O(1) native tag hierarchy checks first; fallback ONLY for custom test tags like WarSimTest.*)
	// ========================================================================

	FORCEINLINE bool CustomTagContainsKeywordFallback(const FGameplayTag& Tag, const TCHAR* Keyword)
	{
		if (!Tag.IsValid() || Keyword == nullptr)
		{
			return false;
		}
		return Tag.GetTagName().ToString().Contains(Keyword, ESearchCase::IgnoreCase);
	}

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
			if (MoveTypeTag.MatchesTag(WSFGameplayTags::MoveType_Cavalry))
			{
				return true;
			}
			const bool bKnownNonCavalryMove = MoveTypeTag.MatchesTag(WSFGameplayTags::MoveType_Infantry)
				|| MoveTypeTag.MatchesTag(WSFGameplayTags::MoveType_Aquatic)
				|| MoveTypeTag.MatchesTag(WSFGameplayTags::MoveType_Siege);
			if (!bKnownNonCavalryMove
				&& (CustomTagContainsKeywordFallback(MoveTypeTag, TEXT("Cavalry"))
					|| CustomTagContainsKeywordFallback(MoveTypeTag, TEXT("Mounted"))))
			{
				return true;
			}
		}

		if (TroopCategoryTag.IsValid())
		{
			if (TroopCategoryTag.MatchesTag(WSFGameplayTags::Troop_Cavalry))
			{
				return true;
			}
			const bool bKnownNonCavalryTroop = TroopCategoryTag.MatchesTag(WSFGameplayTags::Troop_Infantry)
				|| TroopCategoryTag.MatchesTag(WSFGameplayTags::Troop_Spear)
				|| TroopCategoryTag.MatchesTag(WSFGameplayTags::Troop_Ranged)
				|| TroopCategoryTag.MatchesTag(WSFGameplayTags::Troop_Siege);
			if (!bKnownNonCavalryTroop
				&& (CustomTagContainsKeywordFallback(TroopCategoryTag, TEXT("Cavalry"))
					|| CustomTagContainsKeywordFallback(TroopCategoryTag, TEXT("Mounted"))))
			{
				return true;
			}
		}

		return false;
	}

	FORCEINLINE bool IsCavalrySquad(const FWSFSquadRuntime& Squad)
	{
		return Squad.bIsMountedCavalry
			|| IsMountedCavalryArchetype(Squad.bIsMountedCavalry, Squad.MovementTypeTag, Squad.TroopCategoryTag);
	}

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
			if (TroopCategoryTag.MatchesTag(WSFGameplayTags::Troop_Siege))
			{
				return true;
			}
			const bool bKnownNonSiegeTroop = TroopCategoryTag.MatchesTag(WSFGameplayTags::Troop_Infantry)
				|| TroopCategoryTag.MatchesTag(WSFGameplayTags::Troop_Spear)
				|| TroopCategoryTag.MatchesTag(WSFGameplayTags::Troop_Cavalry)
				|| TroopCategoryTag.MatchesTag(WSFGameplayTags::Troop_Ranged);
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
			if (MoveTypeTag.MatchesTag(WSFGameplayTags::MoveType_Siege))
			{
				return true;
			}
		}

		return false;
	}

	FORCEINLINE bool IsSiegeSquad(const FWSFSquadRuntime& Squad)
	{
		return Squad.bIsHeavySiege
			|| IsHeavySiegeArchetype(Squad.bIsHeavySiege, Squad.MovementTypeTag, Squad.TroopCategoryTag);
	}

	/**
	 * Semantic buckets for mapping evaluated Hero attributes onto runtime unit combat stats.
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

	inline EWSFHeroAttributeSemantic ClassifyHeroAttributeTag(const FGameplayTag& AttrTag)
	{
		if (!AttrTag.IsValid())
		{
			return EWSFHeroAttributeSemantic::Unmapped;
		}

		// 1. Canonical WSFGameplayTags::Attr_Hero_* hierarchical checks
		if (AttrTag.MatchesTag(WSFGameplayTags::Attr_Hero_MaxHealth))
		{
			return EWSFHeroAttributeSemantic::MaxHealth;
		}
		if (AttrTag.MatchesTag(WSFGameplayTags::Attr_Hero_AttackDamage))
		{
			return EWSFHeroAttributeSemantic::AttackDamage;
		}
		if (AttrTag.MatchesTag(WSFGameplayTags::Attr_Hero_Armor))
		{
			return EWSFHeroAttributeSemantic::Armor;
		}
		if (AttrTag.MatchesTag(WSFGameplayTags::Attr_Hero_MoveSpeed))
		{
			return EWSFHeroAttributeSemantic::MoveSpeed;
		}
		if (AttrTag.MatchesTag(WSFGameplayTags::Attr_Hero_Martial))
		{
			return EWSFHeroAttributeSemantic::Martial;
		}
		if (AttrTag.MatchesTag(WSFGameplayTags::Attr_Hero_Command))
		{
			return EWSFHeroAttributeSemantic::Command;
		}
		if (AttrTag.MatchesTag(WSFGameplayTags::Attr_Hero_Intellect))
		{
			return EWSFHeroAttributeSemantic::Intellect;
		}

		// 2. Fallback for custom downstream or WarSimTest.* attribute tags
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

	inline bool DoesPhaseTagMatchBattlePhase(const FGameplayTag& AllowedTag, EWSFBattlePhase Phase)
	{
		if (!AllowedTag.IsValid())
		{
			return false;
		}

		switch (Phase)
		{
		case EWSFBattlePhase::PreBattleDeployment:
		{
			if (AllowedTag.MatchesTag(WSFGameplayTags::Phase_PreBattle))
			{
				return true;
			}
			if (AllowedTag.MatchesTag(WSFGameplayTags::Phase_CombatActive)
				|| AllowedTag.MatchesTag(WSFGameplayTags::Phase_Pursuit))
			{
				return false;
			}
			return CustomTagContainsKeywordFallback(AllowedTag, TEXT("PreBattle"))
				|| CustomTagContainsKeywordFallback(AllowedTag, TEXT("Deployment"));
		}

		case EWSFBattlePhase::CombatActive:
		{
			if (AllowedTag.MatchesTag(WSFGameplayTags::Phase_CombatActive))
			{
				return true;
			}
			if (AllowedTag.MatchesTag(WSFGameplayTags::Phase_PreBattle)
				|| AllowedTag.MatchesTag(WSFGameplayTags::Phase_Pursuit))
			{
				return false;
			}
			return CustomTagContainsKeywordFallback(AllowedTag, TEXT("Combat"))
				|| CustomTagContainsKeywordFallback(AllowedTag, TEXT("Active"));
		}

		case EWSFBattlePhase::Pursuit:
		{
			if (AllowedTag.MatchesTag(WSFGameplayTags::Phase_Pursuit))
			{
				return true;
			}
			if (AllowedTag.MatchesTag(WSFGameplayTags::Phase_PreBattle)
				|| AllowedTag.MatchesTag(WSFGameplayTags::Phase_CombatActive))
			{
				return false;
			}
			return CustomTagContainsKeywordFallback(AllowedTag, TEXT("Pursuit"));
		}

		default:
			return false;
		}
	}

	inline bool IsAdvisorStratagemSkillCategory(const FGameplayTag& CategoryTag)
	{
		if (!CategoryTag.IsValid())
		{
			return false;
		}
		if (CategoryTag.MatchesTag(WSFGameplayTags::SkillCategory_AdvisorStratagem))
		{
			return true;
		}
		if (CategoryTag.MatchesTag(WSFGameplayTags::SkillCategory_HeroActive))
		{
			return false;
		}
		return CustomTagContainsKeywordFallback(CategoryTag, TEXT("Stratagem"))
			|| CustomTagContainsKeywordFallback(CategoryTag, TEXT("Advisor"))
			|| CustomTagContainsKeywordFallback(CategoryTag, TEXT("PreBattle"));
	}

	inline bool IsHeroActiveCombatSkillCategory(const FGameplayTag& CategoryTag)
	{
		if (!CategoryTag.IsValid())
		{
			return false;
		}
		if (CategoryTag.MatchesTag(WSFGameplayTags::SkillCategory_HeroActive))
		{
			return true;
		}
		if (CategoryTag.MatchesTag(WSFGameplayTags::SkillCategory_AdvisorStratagem))
		{
			return false;
		}
		return CustomTagContainsKeywordFallback(CategoryTag, TEXT("HeroActive"))
			|| CustomTagContainsKeywordFallback(CategoryTag, TEXT("Combat"));
	}

	inline bool IsFreezeIceElementTag(const FGameplayTag& Tag)
	{
		if (!Tag.IsValid())
		{
			return false;
		}
		if (Tag.MatchesTag(WSFGameplayTags::Element_FreezeIce))
		{
			return true;
		}
		if (Tag.MatchesTag(WSFGameplayTags::Element_Fire)
			|| Tag.MatchesTag(WSFGameplayTags::Element_FlammableOil)
			|| Tag.MatchesTag(WSFGameplayTags::Element_DenseSmoke)
			|| Tag.MatchesTag(WSFGameplayTags::Element_MudBog)
			|| Tag.MatchesTag(WSFGameplayTags::Element_WaterFlood)
			|| Tag.MatchesTag(WSFGameplayTags::Element_BoulderShock))
		{
			return false;
		}
		return CustomTagContainsKeywordFallback(Tag, TEXT("Ice"))
			|| CustomTagContainsKeywordFallback(Tag, TEXT("Freeze"))
			|| CustomTagContainsKeywordFallback(Tag, TEXT("Frost"));
	}

	inline uint8 ResolveDynamicObstacleExtraFlags(const FGameplayTag& Tag)
	{
		if (!Tag.IsValid())
		{
			return 0;
		}

		uint8 ExtraFlags = 0;
		if (Tag.MatchesTag(WSFGameplayTags::Element_Fire))
		{
			ExtraFlags |= static_cast<uint8>(EWSFCellObstacleFlags::LightSource);
		}
		else if (Tag.MatchesTag(WSFGameplayTags::Element_WaterFlood))
		{
			ExtraFlags |= static_cast<uint8>(EWSFCellObstacleFlags::WaterDam);
		}
		else
		{
			if (CustomTagContainsKeywordFallback(Tag, TEXT("Light"))
				|| CustomTagContainsKeywordFallback(Tag, TEXT("Torch"))
				|| CustomTagContainsKeywordFallback(Tag, TEXT("Brazier")))
			{
				ExtraFlags |= static_cast<uint8>(EWSFCellObstacleFlags::LightSource);
			}
			if (CustomTagContainsKeywordFallback(Tag, TEXT("Dam")))
			{
				ExtraFlags |= static_cast<uint8>(EWSFCellObstacleFlags::WaterDam);
			}
		}
		return ExtraFlags;
	}
}
