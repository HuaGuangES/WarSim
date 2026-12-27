// Copyright WarSim Team. All Rights Reserved.

#include "Skills/WSFSkillDataAsset.h"
#include "Determinism/WSFFloatDeterminism.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFSkillDataAsset)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFSkillInternal
{
	enum class EPhase : uint8
	{
		Unknown,
		PreBattle,
		CombatActive,
		Pursuit
	};

	/** 宿主可使用自己的标签根。优先读取 Phase 后的完整字段，避免把 Inactive 误判为战中。 */
	static EPhase ResolvePhase(const FGameplayTag& Tag)
	{
		TStringBuilder<128> Buffer;
		Tag.GetTagName().ToString(Buffer);
		FStringView Path(Buffer.ToView());
		int32 Separator;
		while (Path.FindChar(TEXT('.'), Separator))
		{
			const bool bPhase = Path.Left(Separator).Equals(TEXT("Phase"), ESearchCase::IgnoreCase);
			Path.RightChopInline(Separator + 1);
			if (bPhase)
			{
				if (Path.FindChar(TEXT('.'), Separator))
				{
					Path.LeftInline(Separator);
				}
				break;
			}
		}

		if (Path.Equals(TEXT("PreBattleDeployment"), ESearchCase::IgnoreCase)
			|| Path.Equals(TEXT("Deployment"), ESearchCase::IgnoreCase)
			|| Path.Equals(TEXT("PreBattle"), ESearchCase::IgnoreCase))
		{
			return EPhase::PreBattle;
		}
		if (Path.Equals(TEXT("CombatActive"), ESearchCase::IgnoreCase)
			|| Path.Equals(TEXT("Combat"), ESearchCase::IgnoreCase)
			|| Path.Equals(TEXT("Active"), ESearchCase::IgnoreCase))
		{
			return EPhase::CombatActive;
		}
		return Path.Equals(TEXT("Pursuit"), ESearchCase::IgnoreCase) ? EPhase::Pursuit : EPhase::Unknown;
	}
}

bool UWSFSkillDataAsset::HasValidCastParameters() const
{
	// 关键帧可能来自导入、热重载或运行时构造。普通越界时间由执行窗口裁剪，
	// 非有限时间则破坏排序关系，必须在扣费和派发前拒绝整次施放。
	for (const FWSFSkillAnimTrackKey& Key : AnimTrack)
	{
		if (!FMath::IsFinite(Key.TimeSeconds) || !FMath::IsFinite(Key.PlayRate) || Key.PlayRate <= 0.0f)
		{
			return false;
		}
	}
	for (const FWSFSkillFeelTrackKey& Key : FeelTrack)
	{
		if (!FMath::IsFinite(Key.TimeSeconds) || !FMath::IsFinite(Key.HitStopDuration)
			|| !FMath::IsFinite(Key.EnvironmentDimmingWeight) || !FMath::IsFinite(Key.CameraZoomDelta)
			|| !FMath::IsFinite(Key.ShakeIntensity))
		{
			return false;
		}
	}
	for (const FWSFSkillEnvironmentTrackKey& Key : EnvironmentTrack)
	{
		if (!FMath::IsFinite(Key.TimeSeconds) || Key.LocalOffset2D.ContainsNaN() || Key.NewWindVector.ContainsNaN()
			|| !FMath::IsFinite(Key.HeightDelta) || !FMath::IsFinite(Key.Radius))
		{
			return false;
		}
	}
	for (const FWSFSkillHitboxTrackKey& Key : HitboxTrack)
	{
		if (!FMath::IsFinite(Key.TimeSeconds) || Key.LocalOffset2D.ContainsNaN() || Key.BoxExtentsOrRadiusAngle.ContainsNaN()
			|| !FMath::IsFinite(Key.BaseDamage) || !FMath::IsFinite(Key.ScalingCoefficient)
			|| !FMath::IsFinite(Key.KnockbackImpulse) || !FMath::IsFinite(Key.MoraleDamage))
		{
			return false;
		}
	}
	// 只约束内置载荷。宿主自定义结构仍交给其已注册的处理器。
	for (const auto& Payload : CustomPayloads)
	{
		const auto* Effect = Payload.GetPtr<FWSFSkillScalingEffect>();
		if (Effect && (!Effect->Status.IsValid() || !Effect->Attribute.IsValid() || Effect->DurationSteps <= 0
			|| !FMath::IsFinite(Effect->Magnitude) || Effect->Operation > EWSFModifierOp::Override))
		{
			return false;
		}
	}
	return FMath::IsFinite(ManaCost) && ManaCost >= 0.0f
		&& FMath::IsFinite(RageCost) && RageCost >= 0.0f
		&& FMath::IsFinite(CooldownSeconds) && CooldownSeconds >= 0.0f
		&& FMath::IsFinite(TotalDuration) && TotalDuration >= 0.0f
		&& FMath::IsFinite(CastRange) && CastRange >= 0.0f
		&& MaxUsesPerBattle >= 0;
}

#if WITH_EDITOR
EDataValidationResult UWSFSkillDataAsset::IsDataValid(FDataValidationContext& Context) const
{
	const EDataValidationResult Result = Super::IsDataValid(Context);
	if (!HasValidCastParameters())
	{
		Context.AddError(NSLOCTEXT("WSFUnit", "InvalidCastParameters", "请检查技能消耗、冷却、时长、距离、使用次数、动画速率及各轨关键帧中的非有限值。"));
		return EDataValidationResult::Invalid;
	}
	return Result == EDataValidationResult::Invalid ? Result : EDataValidationResult::Valid;
}
#endif

bool UWSFSkillDataAsset::IsAllowedInPhase(const FGameplayTag& PhaseTag) const
{
	if (AllowedPhaseTags.IsEmpty() || AllowedPhaseTags.HasTag(PhaseTag))
	{
		return true;
	}

	const WSFSkillInternal::EPhase Phase = WSFSkillInternal::ResolvePhase(PhaseTag);
	if (Phase != WSFSkillInternal::EPhase::Unknown)
	{
		for (const FGameplayTag& Allowed : AllowedPhaseTags)
		{
			if (WSFSkillInternal::ResolvePhase(Allowed) == Phase)
			{
				return true;
			}
		}
	}
	return false;
}

void UWSFSkillDataAsset::SortTracksByTime()
{
	auto SortByTime = [](const auto& A, const auto& B)
	{
		return A.TimeSeconds < B.TimeSeconds;
	};

	AnimTrack.StableSort(SortByTime);
	HitboxTrack.StableSort(SortByTime);
	EnvironmentTrack.StableSort(SortByTime);
	FeelTrack.StableSort(SortByTime);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
