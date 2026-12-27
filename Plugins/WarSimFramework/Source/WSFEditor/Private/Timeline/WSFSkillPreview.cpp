// Copyright WarSim Team. All Rights Reserved.

#include "Timeline/WSFSkillPreview.h"

#include "Elements/WSFElementReactionMatrix.h"
#include "Tags/WSFEnvironmentTags.h"

/**
 * @file WSFSkillPreview.cpp
 * @brief 重建技能编排视图。射程、形状锚点和环境格半径与战斗执行器保持一致。
 */

float FWSFSkillPreview::Advance(float Current, float Delta, float Duration, bool bLoop)
{
	if (Duration <= 0.0f || !FMath::IsFinite(Duration) || !FMath::IsFinite(Current) || !FMath::IsFinite(Delta))
	{
		return 0.0f;
	}
	const double Next = static_cast<double>(Current) + Delta;
	if (bLoop && Next > Duration)
	{
		return static_cast<float>(FMath::Fmod(Next, static_cast<double>(Duration)));
	}
	return static_cast<float>(FMath::Clamp(Next, 0.0, static_cast<double>(Duration)));
}

void FWSFSkillPreview::Sample(const UWSFSkillDataAsset& Skill, float Seconds, float Distance)
{
	Areas.Reset();
	Animation = Feel = INDEX_NONE;
	TargetX = 0.0f;
	if (!FMath::IsFinite(Seconds) || !FMath::IsFinite(Distance) || !FMath::IsFinite(Skill.TotalDuration)
		|| Seconds < 0.0f || Seconds > Skill.TotalDuration || !FMath::IsFinite(Skill.CastRange))
	{
		return;
	}
	TargetX = FMath::Max(0.0f, Distance);
	if (!Skill.bInfiniteCastRange)
	{
		TargetX = Skill.CastRange > KINDA_SMALL_NUMBER ? FMath::Min(TargetX, Skill.CastRange) : 0.0f;
	}
	const FVector2f Target(TargetX, 0);
	constexpr float DisplaySeconds = 0.2f;
	auto Visible = [Seconds](float Time)
	{
		return Time >= 0.0f && Time <= Seconds && Seconds - Time <= DisplaySeconds;
	};

	// 同刻最后一项决定当前动作与演出。判定与环境则保留同刻的所有项。
	for (int32 Index = 0; Index < Skill.AnimTrack.Num(); ++Index)
	{
		const float Time = Skill.AnimTrack[Index].TimeSeconds;
		if (Time >= 0.0f && Time <= Seconds && (Animation == INDEX_NONE || Time >= Skill.AnimTrack[Animation].TimeSeconds))
		{
			Animation = Index;
		}
	}
	for (int32 Index = 0; Index < Skill.FeelTrack.Num(); ++Index)
	{
		const float Time = Skill.FeelTrack[Index].TimeSeconds;
		if (Visible(Time) && (Feel == INDEX_NONE || Time >= Skill.FeelTrack[Feel].TimeSeconds))
		{
			Feel = Index;
		}
	}
	for (const auto& Key : Skill.HitboxTrack)
	{
		if (!Visible(Key.TimeSeconds) || Key.LocalOffset2D.ContainsNaN() || Key.BoxExtentsOrRadiusAngle.ContainsNaN())
		{
			continue;
		}
		FWSFPreviewArea& Area = Areas.AddDefaulted_GetRef();
		Area.Center = (Key.Shape == EWSFSkillShape25D::SectorCone ? FVector2f::ZeroVector : Target) + Key.LocalOffset2D;
		Area.Shape = Key.Shape;
		Area.Extents = Key.BoxExtentsOrRadiusAngle;
		if (Area.Shape == EWSFSkillShape25D::OrientedBox)
		{
			Area.Extents.X = FMath::Max(1.0f, Area.Extents.X);
			Area.Extents.Y = FMath::Max(1.0f, Area.Extents.Y);
		}
	}
	for (const auto& Key : Skill.EnvironmentTrack)
	{
		if (!Visible(Key.TimeSeconds) || Key.LocalOffset2D.ContainsNaN() || !FMath::IsFinite(Key.Radius))
		{
			continue;
		}
		FWSFPreviewArea& Area = Areas.AddDefaulted_GetRef();
		Area.bEnvironment = true;
		Area.Center = Target + Key.LocalOffset2D;
		// 预览场地每格 100 厘米。环境操作至少覆盖半格。
		const float Radius = FMath::Max(50.0f, Key.Radius);
		Area.Extents = FVector2f(Radius, Radius);
		switch (Key.Operation)
		{
		case EWSFEnvironmentMutationOp::ApplyElementSurface:
			Area.Shape = Key.AreaShape;
			Area.Extents.Y = Key.TargetElementOrWeatherTag.MatchesTag(WSFTags::Element::FreezeIce)
				|| FWSFElementalSurfaceSolver::ResolveElementTagToIndex(Key.TargetElementOrWeatherTag) == 0 ? 90.0f : 60.0f;
			break;
		case EWSFEnvironmentMutationOp::ShatterIce:
		case EWSFEnvironmentMutationOp::DeformTerrainHeight:
			Area.Shape = EWSFSkillShape25D::Circle;
			break;
		case EWSFEnvironmentMutationOp::SpawnDynamicObstacle:
		case EWSFEnvironmentMutationOp::BreachObstacleOrDam:
			Area.Shape = EWSFSkillShape25D::OrientedBox;
			break;
		default:
			Area.Shape = EWSFSkillShape25D::GlobalField;
			break;
		}
	}
}
