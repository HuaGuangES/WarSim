// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFScenarioAssets.h"

#include "Data/WSFTroopTypes.h"
#include "Terrain/WSFTerrainProfile.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFScenarioAssets)

bool UWSFBattleFieldAsset::ValidateField(FString& OutError) const
{
	OutError.Reset();
	if (!Field.IsValidGrid() || Field.CellSize < 1 || !FMath::IsFinite(Field.CellSize) || Field.Origin2D.ContainsNaN()
		|| (Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * Field.CellSize).ContainsNaN())
	{
		OutError = TEXT("场地尺寸、原点、格长与格子数量不匹配");
		return false;
	}
	if (Palette.IsEmpty() || Palette.Num() > 256 || Palette.Contains(nullptr))
	{
		OutError = TEXT("地表配置须有 1 至 256 个有效表项");
		return false;
	}
	for (int32 Index = 0; Index < Field.Cells.Num(); ++Index)
	{
		const auto& Cell = Field.Cells[Index];
		if (!Palette.IsValidIndex(Cell.TerrainPaletteIndex) || !FMath::IsFinite(Cell.BaseHeight))
		{
			OutError = FString::Printf(TEXT("格子 (%d, %d) 的高度或地表索引无效"), Index % Field.GridWidth, Index / Field.GridWidth);
			return false;
		}
	}
	return true;
}

bool UWSFBattleScenarioAsset::ValidatePreset(FString& OutError) const
{
	if (!FieldAsset)
	{
		OutError = TEXT("未指定场地资产");
		return false;
	}
	if (!FieldAsset->ValidateField(OutError))
	{
		return false;
	}
	if (CostPaletteIndex != INDEX_NONE && !FieldAsset->Palette.IsValidIndex(CostPaletteIndex))
	{
		OutError = TEXT("代价覆盖的地表索引超出范围");
		return false;
	}
	if (!TroopTable || !TroopTable->GetRowStruct() || !TroopTable->GetRowStruct()->IsChildOf(FWSFTroopTableRow::StaticStruct()))
	{
		OutError = TEXT("未指定兵种表或表行类型错误");
		return false;
	}
	TSet<FName> Seen;
	for (const FName Name : TroopChoices)
	{
		if (Seen.Contains(Name) || !TroopTable->FindRow<FWSFTroopTableRow>(Name, TEXT("Scenario"), false))
		{
			OutError = FString::Printf(TEXT("候选兵种 %s 重复或不存在"), *Name.ToString());
			return false;
		}
		Seen.Add(Name);
	}
	for (const auto& Hero : Heroes)
	{
		if (!HeroTable || !HeroTable->GetRowStruct() || !HeroTable->GetRowStruct()->IsChildOf(FWSFHeroTableRow::StaticStruct())
			|| !HeroTable->FindRow<FWSFHeroTableRow>(Hero.HeroRowName, TEXT("Scenario"), false))
		{
			OutError = FString::Printf(TEXT("找不到武将表行 %s"), *Hero.HeroRowName.ToString());
			return false;
		}
	}
	return true;
}
