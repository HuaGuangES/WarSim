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

	ClampField(MaxWalkableSlopeDegrees, TEXT("MaxWalkableSlopeDegrees"), -1.0f, 85.0f);
	ClampField(MaxHealth, TEXT("MaxHealth"), 1.0f);
	ClampField(AttackDamage, TEXT("AttackDamage"), 0.0f);
	ClampField(Armor, TEXT("Armor"), 0.0f);
	ClampField(AttackInterval, TEXT("AttackInterval"), 0.1f);
	ClampField(MoveSpeed, TEXT("MoveSpeed"), 0.0f);
	ClampField(CollisionRadius, TEXT("CollisionRadius"), 1.0f);
	ClampField(UnitMass, TEXT("UnitMass"), 1.0f);
	ClampField(BracingMassMultiplier, TEXT("BracingMassMultiplier"), 1.0f);
	ClampField(ChargeBonusMultiplier, TEXT("ChargeBonusMultiplier"), 0.0f);
	ClampField(AttackRange, TEXT("AttackRange"), 0.0f);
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
