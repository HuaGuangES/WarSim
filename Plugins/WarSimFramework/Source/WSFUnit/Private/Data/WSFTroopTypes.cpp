// Copyright WarSim Team. All Rights Reserved.

#include "Data/WSFTroopTypes.h"
#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTroopTypes)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFTroopTableRow::NormalizeParameters(TArray<FString>* OutInvalidFields)
{
	const auto ClampField = [OutInvalidFields](float& Value, const TCHAR* Field, float Min, float Max = MAX_flt)
	{
		if (!FMath::IsFinite(Value) || Value < Min || Value > Max)
		{
			Value = FMath::IsFinite(Value) ? FMath::Clamp(Value, Min, Max) : Min;
			if (OutInvalidFields)
			{
				OutInvalidFields->Add(Field);
			}
		}
	};

	if (bUseAttackModes)
	{
		for (auto& Mode : AttackModes)
		{
			ClampField(Mode.Range, TEXT("AttackModes.Range"), 1.0f);
			ClampField(Mode.MinimumRange, TEXT("AttackModes.MinimumRange"), 0.0f, Mode.Range);
			ClampField(Mode.Damage, TEXT("AttackModes.Damage"), 0.0f);
			ClampField(Mode.Interval, TEXT("AttackModes.Interval"), 0.1f);
			ClampField(Mode.ArcDegrees, TEXT("AttackModes.ArcDegrees"), 1.0f, 360.0f);
			ClampField(Mode.ProjectileSpeed, TEXT("AttackModes.ProjectileSpeed"), 1.0f);
			ClampField(Mode.SplashRadius, TEXT("AttackModes.SplashRadius"), 0.0f);
			ClampField(Mode.KnockbackImpulse, TEXT("AttackModes.KnockbackImpulse"), 0.0f);
			Mode.PrepareFrames = FMath::Max(0, Mode.PrepareFrames);
			Mode.SwitchFrames = FMath::Max(0, Mode.SwitchFrames);
		}
		if (!AttackModes.IsEmpty())
		{
			const auto& Primary = AttackModes[0];
			TrajectoryType = Primary.Trajectory;
			AttackRange = Primary.Range;
			AttackDamage = Primary.Damage;
			AttackInterval = Primary.Interval;
			AttackArcDegrees = Primary.ArcDegrees;
			ProjectileSpeed = Primary.ProjectileSpeed;
		}
		else
		{
			TrajectoryType = EWSFProjectileTrajectory::None;
			AttackRange = AttackDamage = 0;
		}
	}
	ClampField(MaxWalkableSlopeDegrees, TEXT("MaxWalkableSlopeDegrees"), -1.0f, 85.0f);
	ClampField(MaxHealth, TEXT("MaxHealth"), 1.0f);
	ClampField(AttackDamage, TEXT("AttackDamage"), 0.0f);
	ClampField(Armor, TEXT("Armor"), 0.0f);

	// 防区分界由两个完整开角决定。非法组合保留正面，背面最多占用余角，导表时报告被修正的列。
	ClampField(FrontDefenseArcDegrees, TEXT("FrontDefenseArcDegrees"), 0.0f, 360.0f);
	ClampField(RearDefenseArcDegrees, TEXT("RearDefenseArcDegrees"), 0.0f, 360.0f - FrontDefenseArcDegrees);

	// 四项独立继承。配置无效时退回规则资产，不能把负值截成免伤或免士气冲击。
	const auto CheckOverride = [OutInvalidFields](float& Value, const TCHAR* Field, float Min)
	{
		if (Value != -1.0f && (!FMath::IsFinite(Value) || Value < Min))
		{
			Value = -1.0f;
			if (OutInvalidFields)
			{
				OutInvalidFields->Add(Field);
			}
		}
	};
	CheckOverride(FlankDamageMultiplier, TEXT("FlankDamageMultiplier"), 1.0f);
	CheckOverride(RearDamageMultiplier, TEXT("RearDamageMultiplier"), 1.0f);
	CheckOverride(FlankMoraleShockMultiplier, TEXT("FlankMoraleShockMultiplier"), 0.0f);
	CheckOverride(RearMoraleShockMultiplier, TEXT("RearMoraleShockMultiplier"), 0.0f);

	ClampField(AttackInterval, TEXT("AttackInterval"), 0.1f);
	ClampField(MoveSpeed, TEXT("MoveSpeed"), 0.0f);
	ClampField(MaxAngularSpeed, TEXT("MaxAngularSpeed"), 1.0f, 3600.0f);
	ClampField(AngularAcceleration, TEXT("AngularAcceleration"), 1.0f, 36000.0f);
	ClampField(CollisionRadius, TEXT("CollisionRadius"), 1.0f);
	ClampField(UnitMass, TEXT("UnitMass"), 1.0f);
	ClampField(BracingMassMultiplier, TEXT("BracingMassMultiplier"), 1.0f);
	ClampField(ChargeBonusMultiplier, TEXT("ChargeBonusMultiplier"), 0.0f);
	ClampField(AttackRange, TEXT("AttackRange"), 0.0f);
	ClampField(AttackArcDegrees, TEXT("AttackArcDegrees"), 1.0f, 360.0f);
	ClampField(ProjectileSpeed, TEXT("ProjectileSpeed"), 1.0f);
	ClampField(FormationSlotSpacing, TEXT("FormationSlotSpacing"), 10.0f);
	ClampField(BaseMorale, TEXT("BaseMorale"), 1.0f);
	ClampField(NightVisionRadius, TEXT("NightVisionRadius"), 0.0f);

	if (DefaultSquadSize < 1)
	{
		DefaultSquadSize = 1;
		if (OutInvalidFields)
		{
			OutInvalidFields->Add(TEXT("DefaultSquadSize"));
		}
	}
}

void FWSFTroopTableRow::OnPostDataImport(const UDataTable* InDataTable, FName InRowName, TArray<FString>& OutCollectedImportProblems)
{
	TArray<FString> InvalidFields;
	NormalizeParameters(&InvalidFields);
	if (!InvalidFields.IsEmpty())
	{
		OutCollectedImportProblems.Add(FString::Printf(TEXT("兵种 %s 的以下字段越界，已按配表边界修正：%s"),
			*InRowName.ToString(), *FString::Join(InvalidFields, TEXT("、"))));
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
