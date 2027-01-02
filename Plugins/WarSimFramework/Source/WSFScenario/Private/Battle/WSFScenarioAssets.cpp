// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFScenarioAssets.h"

#include "Animation/AnimInstance.h"
#include "Data/WSFTroopTypes.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Navigation/WSFTacticalPathfinder25D.h"
#include "Terrain/WSFTerrainProfile.h"
#include "UObject/StrongObjectPtr.h"
#include "WSFScenarioModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFScenarioAssets)

namespace WSFScenarioValidation
{
	/** 瞬态对象可以没有包。磁盘上缺包时直接报告原始路径，避免编辑器在加载器里重复报错。 */
	template<typename TReference>
	static auto Resolve(const TReference& Reference)
	{
		auto* Target = Reference.Get();
		if (!Target && !Reference.IsNull())
		{
#if WITH_EDITOR
			const FString PackageName = Reference.ToSoftObjectPath().GetLongPackageName();
			if (!FPackageName::IsValidLongPackageName(PackageName, true) || !FPackageName::DoesPackageExist(PackageName))
			{
				return Target;
			}
#endif
			Target = Reference.LoadSynchronous();
		}
		return Target;
	}

	template<typename TReference>
	static void CheckResource(const TReference& Reference, const TCHAR* Field, FReportIssue Report)
	{
		if (Reference.IsNull())
		{
			Report(Field, TEXT("表现资产缺少必填资源"));
		}
		else if (!Resolve(Reference))
		{
			Report(Field, FString::Printf(TEXT("引用不存在或类型不匹配  %s"), *Reference.ToString()));
		}
	}

	bool CheckBehavior(const FWSFTroopTableRow& Row, bool bRequired, FString& OutError)
	{
		if (!Row.BehaviorProfile && !bRequired)
		{
			return true;
		}
		const auto* Profile = Cast<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
		if (!IsValid(Profile))
		{
			OutError = TEXT("战术编组成员需要有效的战斗行为资产");
			return false;
		}
		if (!Profile->ValidateForTroop(Row, OutError))
		{
			OutError = FString::Printf(TEXT("%s 与该兵种不兼容，%s"), *Profile->GetPathName(), *OutError);
			return false;
		}
		return true;
	}

	void CheckVisual(const UWSFTroopVisualAsset& Visual, FReportIssue Report)
	{
		if (!FMath::IsFinite(Visual.MeshScale) || Visual.MeshScale < 0.01f)
		{
			Report(TEXT("MeshScale"), TEXT("兵种模型缩放须为不小于 0.01 的有限值"));
		}
		CheckResource(Visual.VATStaticMesh, TEXT("VATStaticMesh"), Report);
		CheckResource(Visual.VATMaterial, TEXT("VATMaterial"), Report);
	}

	void CheckVisual(const UWSFHeroVisualAsset& Visual, FReportIssue Report)
	{
		if (!FMath::IsFinite(Visual.ActorScale) || Visual.ActorScale < 0.01f)
		{
			Report(TEXT("ActorScale"), TEXT("武将模型缩放须为不小于 0.01 的有限值"));
		}
		CheckResource(Visual.HeroSkeletalMesh, TEXT("HeroSkeletalMesh"), Report);
		if (!Visual.AnimBlueprintClass.IsNull())
		{
			CheckResource(Visual.AnimBlueprintClass, TEXT("AnimBlueprintClass"), Report);
		}
	}

	/** 原型可省略整份表现。主动选择了资产就按正式绑定所需的字段检查，不能用占位物掩盖残缺引用。 */
	template<typename T>
	static bool CheckRowVisual(const UDataTable& Table, FName Name, const TSoftObjectPtr<T>& Reference,
		bool bAllowFallback, FString& OutError)
	{
		if (Reference.IsNull() && bAllowFallback)
		{
			return true;
		}
		TStrongObjectPtr<T> Visual(Resolve(Reference));
		if (!Visual.IsValid())
		{
			OutError = FString::Printf(TEXT("%s 行 %s.VisualAsset 未指定或无法加载  %s"),
				*Table.GetPathName(), *Name.ToString(), *Reference.ToString());
			return false;
		}

		// 场景入口返回首条错误，独立编辑表现资产时可展开全部错误。
		bool bValid = true;
		CheckVisual(*Visual.Get(), [&](const TCHAR* Field, const FString& Reason)
		{
			if (bValid)
			{
				OutError = FString::Printf(TEXT("%s 行 %s.VisualAsset 指向 %s.%s，%s"),
					*Table.GetPathName(), *Name.ToString(), *Visual->GetPathName(), Field, *Reason);
				bValid = false;
			}
		});
		return bValid;
	}
}

void UWSFBattleFieldAsset::PostLoad()
{
	Super::PostLoad();
	// T18 之前的原始格以主编号为底色，T18 另有可能阻止后续笔画生效的旧覆盖标记。
	// 先完整检查、报告差异，再更新内存副本。加载期间不启动事务，不脏包，不自动保存。
	FString Error;
	if (!Field.IsValidGrid() || !Layers.Validate(Palette.Num(), Error)) { return; }
	const bool bHasWeights = !Layers.Weights0.IsEmpty() || !Layers.Weights1.IsEmpty();
	int32 Changes = 0;
	bool bNeedsRefresh = false;
	for (int32 I = 0; I < Field.Cells.Num(); ++I)
	{
		const auto& Cell = Field.Cells[I];
		if (Cell.SurfaceMode > 2 || !Palette.IsValidIndex(Cell.VisualBase())) { return; }
		if (!bHasWeights && Cell.SurfaceMode == 0) { continue; }
		const auto Mix = Layers.SurfaceAt(Field, I);
		const bool bChanged = Cell.TerrainPaletteIndex != Mix.Slots[0] || (Cell.SurfaceMode != 1 && Mix.Count > 1);
		Changes += int32(bChanged);
		bNeedsRefresh |= bChanged || Cell.SurfaceMode == 2;
	}
	if (!bNeedsRefresh) { return; }
	if (Changes)
	{
		UE_LOG(LogWSFScenario, Warning, TEXT("%s 旧地表与当前外观有差异，将按底色和权重更新 %d 格玩法属性。原文件尚未写入。"),
			*GetPathName(), Changes);
#if WITH_EDITOR
		MigratedSurfaceCount = Changes;
#endif
	}
	Layers.BakeSurfaces(Field, FIntRect(0, 0, Field.GridWidth, Field.GridHeight));
}

bool UWSFBattleFieldAsset::ValidateWaterRegions(TConstArrayView<FWSFScenarioWaterRegion> InRegions,
	const FWSFBattleField25D* Grid, FString& OutError)
{
	// 同一格只允许一个初始来源，避免资产顺序影响水量。没有水区的旧剧本不分配标记。
	if (!InRegions.IsEmpty())
	{
		TBitArray<> Used(false, Grid ? Grid->GetNumCells() : 0);
		for (int32 I = 0; I < InRegions.Num(); ++I)
		{
			const auto& Region = InRegions[I];
			if (Region.First.X < 0 || Region.First.Y < 0 || (Grid && !Grid->IsValidCell(Region.Last))
				|| Region.First.X > Region.Last.X || Region.First.Y > Region.Last.Y
				|| !FMath::IsFinite(Region.Depth) || Region.Depth < 0
				|| (Region.DamGate.IsNone() ? Region.Depth == 0 : Region.Depth != 0))
			{
				OutError = TEXT("水区格号或水深无效，蓄水区需要正水深，坝口须为干格");
				return false;
			}
			if (!Grid)
			{
				// 独立剧本没有网格尺寸，直接比较闭区间，避免按未经约束的格号分配或遍历。
				for (int32 J = 0; J < I; ++J)
				{
					const auto& Other = InRegions[J];
					if (Region.First.X <= Other.Last.X && Region.Last.X >= Other.First.X
						&& Region.First.Y <= Other.Last.Y && Region.Last.Y >= Other.First.Y)
					{
						OutError = FString::Printf(TEXT("水区 %d 与 %d 重叠"), I, J);
						return false;
					}
				}
				continue;
			}
			for (int32 Y = Region.First.Y; Y <= Region.Last.Y; ++Y)
			{
				for (int32 X = Region.First.X; X <= Region.Last.X; ++X)
				{
					const int32 Index = Grid->GetCellIndex(X, Y);
					if (Used[Index])
					{
						OutError = FString::Printf(TEXT("水区在格 (%d, %d) 重叠"), X, Y);
						return false;
					}
					Used[Index] = true;
				}
			}
		}
	}
	return true;
}

bool UWSFBattleFieldAsset::NeedsSurfaceCompilation() const
{
	return !Field.SurfaceKeys.IsEmpty() || !Field.SurfaceRecipes.IsEmpty()
		|| !Layers.Weights0.IsEmpty() || !Layers.Weights1.IsEmpty()
		|| Field.Cells.ContainsByPredicate([](const FWSFBattleCell& Cell)
			{ return Cell.SurfaceMode == 2 || Cell.VisualBase() != Cell.TerrainPaletteIndex; });
}

bool UWSFBattleFieldAsset::ValidateField(FString& OutError) const
{
	return ValidateGround(OutError) && Vegetation.Validate(Field.GridWidth, Field.GridHeight, OutError)
		&& (!WaterCycle.bEnabled || (WaterCycle.Validate(Field, OutError) && ValidateWaterRegions(WaterRegions, &Field, OutError)));
}

bool UWSFBattleFieldAsset::ValidateGround(FString& OutError) const
{
	OutError.Reset();
	if (!Field.IsValidGrid() || Field.CellSize < 1 || !FMath::IsFinite(Field.CellSize) || Field.Origin2D.ContainsNaN()
		|| (Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * Field.CellSize).ContainsNaN())
	{
		OutError = TEXT("场地尺寸、原点、格长与格子数量不匹配");
		return false;
	}
	TArray<TObjectPtr<UWSFTerrainProfile>> Resolved;
	TArray<FLinearColor> Colors;
	if (!ResolveSurfaces(Resolved, Colors, OutError) || !Layers.Validate(Resolved.Num(), OutError))
	{
		return false;
	}
	for (int32 Index = 0; Index < Field.Cells.Num(); ++Index)
	{
		const auto& Cell = Field.Cells[Index];
		// 旧格的主编号就是底色。已有独立底色时主编号只是可重建的缓存，过期值不能阻止装配。
		if (Cell.SurfaceMode > 2 || !Resolved.IsValidIndex(Cell.VisualBase()) || !FMath::IsFinite(Cell.BaseHeight))
		{
			OutError = FString::Printf(TEXT("格子 (%d, %d) 的高度或地表索引无效"), Index % Field.GridWidth, Index / Field.GridWidth);
			return false;
		}
	}
	return true;
}

bool UWSFBattleScenarioAsset::ValidateFieldInputs(FString& OutError, bool bRequireField) const
{
	OutError.Reset();
	if ((bRequireField || FieldAsset) && !IsValid(FieldAsset))
	{
		OutError = TEXT("缺少地图数据，请在战术入口所在关卡放置 WSF 地形，或为旧版剧本指定备用地形模板");
		return false;
	}
	if (FieldAsset && !FieldAsset->ValidateField(OutError))
	{
		return false;
	}
	if (FieldAsset && FieldAsset->WaterCycle.bEnabled && !FieldAsset->WaterRegions.IsEmpty()) { return true; }
	return UWSFBattleFieldAsset::ValidateWaterRegions(WaterRegions, FieldAsset ? &FieldAsset->Field : nullptr, OutError);
}

// 完整预检在场地校验之后调用。对照格没有参与正式装配，不应阻止宿主运行或重开。
bool UWSFBattleScenarioAsset::ValidateInspectionLights(FString& OutError) const
{
	TSet<FIntPoint> Used;
	for (const FIntPoint Cell : InspectionLightCells)
	{
		if (Cell.X < 0 || Cell.Y < 0 || (FieldAsset && !FieldAsset->Field.IsValidCell(Cell)) || Used.Contains(Cell))
		{
			OutError = FString::Printf(TEXT("照明对照格 (%d, %d) 越界或重复"), Cell.X, Cell.Y);
			return false;
		}
		Used.Add(Cell);
	}
	return true;
}

bool UWSFBattleScenarioAsset::ValidateRosterReferences(FString& OutError) const
{
	if (CostPaletteIndex != INDEX_NONE && (CostPaletteIndex < 0 || CostPaletteIndex > MAX_uint8
		|| (FieldAsset && !FieldAsset->Palette.IsValidIndex(CostPaletteIndex))))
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
			OutError = FString::Printf(TEXT("%s 候选兵种 %s 重复或不存在"), *TroopTable->GetPathName(), *Name.ToString());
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

TArray<FName> UWSFBattleScenarioAsset::CollectTroopNames() const
{
	if (!TroopTable)
	{
		return {};
	}
	if (!TroopChoices.IsEmpty())
	{
		return TroopChoices;
	}
	auto Names = TroopTable->GetRowNames();
	Names.Sort(FNameLexicalLess());
	return Names;
}

bool UWSFBattleScenarioAsset::ValidateTroop(const UDataTable& SourceTable, FName Name, const FWSFTroopTableRow& Row,
	bool bOverrideCost, bool bGrouped, FString& OutError) const
{
	if (!WSFScenarioValidation::CheckBehavior(Row, bGrouped, OutError))
	{
		OutError = FString::Printf(TEXT("%s 行 %s.BehaviorProfile，%s"), *SourceTable.GetPathName(), *Name.ToString(), *OutError);
		return false;
	}
	// 地表以有效移动标签为键。普通剧本可沿用默认代价，请求覆盖时须有实际可命中的键。
	if (bOverrideCost && !Row.MovementTypeTag.IsValid())
	{
		OutError = FString::Printf(TEXT("%s 行 %s.MovementTypeTag 为空，无法覆盖地表代价"),
			*SourceTable.GetPathName(), *Name.ToString());
		return false;
	}
	if (bAllowMarch)
	{
		if (!FMath::IsFinite(Row.CollisionRadius) || Row.CollisionRadius < 1.0f)
		{
			OutError = FString::Printf(TEXT("%s 行 %s.CollisionRadius 必须是至少 1 cm 的有限半径"),
				*SourceTable.GetPathName(), *Name.ToString());
			return false;
		}
		const float Limit = FieldAsset
			? FieldAsset->Field.CellSize * FWSFTacticalPathfinder25D::MaxSupportedRadiusInCells : MAX_flt;
		if (Row.CollisionRadius > Limit)
		{
			OutError = FString::Printf(TEXT("%s 行 %s.CollisionRadius 为 %g cm，当前格长允许的行军半径为 1 至 %g cm"),
				*SourceTable.GetPathName(), *Name.ToString(), Row.CollisionRadius, Limit);
			return false;
		}
	}
	return WSFScenarioValidation::CheckRowVisual(SourceTable, Name, Row.VisualAsset, bAllowFallbackVisuals, OutError);
}

bool UWSFBattleScenarioAsset::ValidateHero(FName Name, const FWSFHeroTableRow& Row, FString& OutError) const
{
	return WSFScenarioValidation::CheckRowVisual(*HeroTable, Name, Row.VisualAsset, bAllowFallbackVisuals, OutError);
}

bool UWSFBattleScenarioAsset::ValidateCandidates(const FWSFScenarioOptions& Settings, bool bPrimaryGrouped, FString& OutError) const
{
	// 切换兵种时主军团保留实验参数。候选行使用相同的半径和地表代价覆盖，原始表行保持不变。
	for (const FName Name : CollectTroopNames())
	{
		const auto* Source = TroopTable->FindRow<FWSFTroopTableRow>(Name, TEXT("Scenario"), false);
		if (!Source)
		{
			OutError = FString::Printf(TEXT("%s 无法读取候选兵种 %s"), *TroopTable->GetPathName(), *Name.ToString());
			return false;
		}
		auto Row = *Source;
		if (Settings.CollisionRadius > 0)
		{
			Row.CollisionRadius = Settings.CollisionRadius;
		}
		if (!ValidateTroop(*TroopTable, Name, Row, Settings.TerrainCost > 0, bPrimaryGrouped, OutError))
		{
			return false;
		}
	}
	return true;
}

bool UWSFBattleScenarioAsset::ValidateTactics(TSet<int32>& GroupedSquads, FString& OutError) const
{
	GroupedSquads.Reset();
	if (!FMath::IsFinite(TacticalContactDistance) || TacticalContactDistance < 0.0f)
	{
		OutError = TEXT("TacticalContactDistance 必须是非负的有限距离");
		return false;
	}
	// 资产阶段没有关卡起点，只检查资源本身与跨组冲突。阵营、领袖编号及实际槽位由部署时的战局核对。
	const auto CheckList = [&](const auto& Assets, const TCHAR* Label)
	{
		TSet<const UObject*> Seen;
		for (int32 I = 0; I < Assets.Num(); ++I)
		{
			const auto* Asset = Assets[I].Get();
			if (!IsValid(Asset) || Seen.Contains(Asset))
			{
				OutError = FString::Printf(TEXT("%s[%d] 为空或重复"), Label, I);
				return false;
			}
			if (!Asset->Validate(OutError))
			{
				OutError = FString::Printf(TEXT("%s[%d] %s 无效，%s"), Label, I, *Asset->GetName(), *OutError);
				return false;
			}
			Seen.Add(Asset);
		}
		return true;
	};
	if (!CheckList(Groups, TEXT("Groups")) || !CheckList(FormationChoices, TEXT("FormationChoices")))
	{
		return false;
	}
	for (const auto& Group : Groups)
	{
		for (const auto& Squad : Group->Squads)
		{
			if (GroupedSquads.Contains(Squad.SquadNumber))
			{
				OutError = FString::Printf(TEXT("军团 %d 被多个编组引用"), Squad.SquadNumber);
				return false;
			}
			GroupedSquads.Add(Squad.SquadNumber);
		}
	}
	return true;
}

bool UWSFBattleScenarioAsset::ValidatePreset(FString& OutError) const
{
	// 独立剧本没有摆放对象，不能断言主军团是否入组。已填写的行为仍须与兵种能力匹配。
	TSet<int32> GroupedSquads;
	if (!ValidateFieldInputs(OutError, false) || !ValidateInspectionLights(OutError)
		|| !ValidateRosterReferences(OutError) || !ValidateCandidates({}, false, OutError)
		|| !ValidateTactics(GroupedSquads, OutError))
	{
		return false;
	}
	for (const auto& Hero : Heroes)
	{
		const auto* Row = HeroTable->FindRow<FWSFHeroTableRow>(Hero.HeroRowName, TEXT("Scenario"), false);
		if (!Row || !ValidateHero(Hero.HeroRowName, *Row, OutError))
		{
			return false;
		}
	}
	return true;
}
