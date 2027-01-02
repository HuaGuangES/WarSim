// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainPalette.h"

#include "Battle/WSFScenarioAssets.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTerrainPalette)

#if WITH_EDITOR
bool FWSFTerrainEntry::UsesAppearance(const UObject* Object) const
{
	return Object && IsValid(Style) && (Style.Get() == Object || Style->BaseColorMap.Get() == Object
		|| Style->NormalMap.Get() == Object || Style->ORMMap.Get() == Object);
}
#endif

bool UWSFTerrainPalette::Resolve(TArray<FName>& Ids, bool bAppend, TArray<TObjectPtr<UWSFTerrainProfile>>& Profiles,
	TArray<FLinearColor>& Colors, FString& Error) const
{
	Error.Reset();
	TMap<FName, const FWSFTerrainEntry*> ById;
	for (const auto& Entry : Entries)
	{
		if (Entry.Style && (!IsValid(Entry.Style) || !FMath::IsFinite(Entry.Style->TileSizeCm) || Entry.Style->TileSizeCm <= 0.f))
		{
			Error = FString::Printf(TEXT("地表「%s」外观无效或平铺边长不是正有限数（厘米）"), *Entry.Id.ToString());
			return false;
		}
		const FLinearColor& Color = Entry.Style ? Entry.Style->BaseColor : Entry.Color;
		if (Entry.Id.IsNone() || !IsValid(Entry.Profile) || ById.Contains(Entry.Id)
			|| !FMath::IsFinite(Color.R) || !FMath::IsFinite(Color.G) || !FMath::IsFinite(Color.B) || !FMath::IsFinite(Color.A))
		{
			Error = FString::Printf(TEXT("地表库条目「%s」标识为空、重复，或缺少有效的地表配置或颜色"), *Entry.Id.ToString());
			return false;
		}
		ById.Add(Entry.Id, &Entry);
	}
	// 库的顺序只影响首次绑定。重排、插入不得改变地表格子、Mask 以及剧本中的已有编号。
	TSet<FName> Bound;
	for (FName Id : Ids)
	{
		if (Bound.Contains(Id) || !ById.Contains(Id))
		{
			Error = FString::Printf(TEXT("本地编号引用的地表「%s」重复或在库中缺失，请检查稳定标识"), *Id.ToString());
			return false;
		}
		Bound.Add(Id);
	}
	if (bAppend)
	{
		for (const auto& Entry : Entries)
		{
			if (Ids.Num() >= 256) { break; }
			if (!Bound.Contains(Entry.Id)) { Ids.Add(Entry.Id); }
		}
	}
	if (Ids.IsEmpty() || Ids.Num() > 256)
	{
		Error = TEXT("场地需要 1 至 256 个本地地表编号");
		return false;
	}
	Profiles.Reset(Ids.Num());
	Colors.Reset(Ids.Num());
	for (FName Id : Ids)
	{
		const auto& Entry = *ById.FindChecked(Id);
		Profiles.Add(Entry.Profile);
		// 底色只使用 RGB。负 Alpha 在已解析的颜色表中表示按格子坡度及地貌自动着色。
		Colors.Add(Entry.Style ? Entry.Style->BaseColor : Entry.bAutomaticColor ? FLinearColor(0, 0, 0, -1) : Entry.Color);
	}
	return true;
}

bool UWSFBattleFieldAsset::ApplyPalette(UWSFTerrainPalette* Library, FString& Error)
{
	if (!IsValid(Library))
	{
		Error = TEXT("请选择有效地表库");
		return false;
	}
	auto Ids = PaletteIds;
	TArray<TObjectPtr<UWSFTerrainProfile>> Profiles;
	TArray<FLinearColor> Colors;
	if (!Library->Resolve(Ids, true, Profiles, Colors, Error) || !Layers.Validate(Ids.Num(), Error)) { return false; }
	for (const auto& Profile : Profiles)
	{
		if (Profile->GetOutermost() != GetOutermost() && !Profile->HasAnyFlags(RF_Public))
		{
			Error = FString::Printf(TEXT("无法引用其他包的私有配置 %s，请改用独立地表资产"), *Profile->GetName());
			return false;
		}
	}
	bool bUpdateSurfaces = !Layers.Weights0.IsEmpty() || !Layers.Weights1.IsEmpty();
	for (const auto& Cell : Field.Cells)
	{
		if (Cell.SurfaceMode > 2 || !Ids.IsValidIndex(Cell.VisualBase()))
		{
			Error = FString::Printf(TEXT("地表底色数据无效或地表库缺少编号 %d"), int32(Cell.VisualBase()));
			return false;
		}
		bUpdateSurfaces |= Cell.SurfaceMode == 2 || Cell.VisualBase() != Cell.TerrainPaletteIndex;
	}
	// 外部工具可能替换了权重或缩小了可用编号范围。只有全部校验通过后，才更新场地的派生数据。
	Field.SurfaceKeys.Reset();
	Field.SurfaceRecipes.Reset();
	if (bUpdateSurfaces) { Layers.BakeSurfaces(Field, FIntRect(0, 0, Field.GridWidth, Field.GridHeight)); }
	// 保留本地快照供旧版工具读取。正式场景与编辑预览均按稳定标识解析当前库。
	PaletteLibrary = Library;
	PaletteIds = MoveTemp(Ids);
	Palette = MoveTemp(Profiles);
	PaletteColors = MoveTemp(Colors);
	return true;
}

bool UWSFBattleFieldAsset::ResolveSurfaces(TArray<TObjectPtr<UWSFTerrainProfile>>& Profiles,
	TArray<FLinearColor>& Colors, FString& Error) const
{
	if (PaletteLibrary)
	{
		if (PaletteIds.Num() != Palette.Num())
		{
			Error = TEXT("地表库与本地编号数量不符，请重新应用地表库");
			return false;
		}
		auto Ids = PaletteIds;
		return PaletteLibrary->Resolve(Ids, false, Profiles, Colors, Error);
	}
	if (!PaletteIds.IsEmpty() || Palette.IsEmpty() || Palette.Num() > 256 || Palette.Contains(nullptr))
	{
		Error = TEXT("地表配置须有 1 至 256 个有效表项，已绑定的库不可丢失");
		return false;
	}
	Profiles = Palette;
	Colors.Reset();
	Colors.Append(PaletteColors.GetData(), FMath::Min(Palette.Num(), PaletteColors.Num()));
	return true;
}

UMaterialInterface* UWSFBattleFieldAsset::ResolveGroundMaterial() const
{
	return !GroundMaterial && PaletteLibrary ? PaletteLibrary->GroundMaterial.Get() : GroundMaterial.Get();
}

TArray<FWSFTerrainLayerMaterial> UWSFBattleFieldAsset::ResolveGroundLayerMaterials() const
{
	TArray<FWSFTerrainLayerMaterial> Materials;
	if (!IsValid(PaletteLibrary)) { return Materials; }
	// 权重图的通道顺序、场地的本地编号和共享库的条目顺序各自独立。只在装配或刷新时解析。
	for (int32 Channel = 0; Channel < 8; ++Channel)
	{
		const int32 Index = Layers.Slot(Channel);
		if (!PaletteIds.IsValidIndex(Index)) { continue; }
		const auto* Entry = PaletteLibrary->Entries.FindByPredicate(
			[Id = PaletteIds[Index]](const FWSFTerrainEntry& Item) { return Item.Id == Id; });
		if (!Entry || !IsValid(Entry->Style)) { continue; }
		if (Materials.IsEmpty()) { Materials.SetNum(8); }
		const auto& Style = *Entry->Style;
		auto& Layer = Materials[Channel];
		Layer.BaseColorMap = IsValid(Style.BaseColorMap) ? Style.BaseColorMap.Get() : nullptr;
		Layer.NormalMap = IsValid(Style.NormalMap) ? Style.NormalMap.Get() : nullptr;
		Layer.ORMMap = IsValid(Style.ORMMap) ? Style.ORMMap.Get() : nullptr;
		Layer.TileSizeCm = Style.TileSizeCm;
	}
	return Materials;
}

TArray<TObjectPtr<UTexture2D>> UWSFBattleFieldAsset::ResolveGroundNormals() const
{
	// 旧调用方以空数组判断是否存在法线覆盖。纯基础色和 ORM 外观保留这一行为。
	TArray<TObjectPtr<UTexture2D>> Normals;
	const auto Materials = ResolveGroundLayerMaterials();
	for (int32 Channel = 0; Channel < Materials.Num(); ++Channel)
	{
		if (!Materials[Channel].NormalMap) { continue; }
		if (Normals.IsEmpty()) { Normals.SetNum(Materials.Num()); }
		Normals[Channel] = Materials[Channel].NormalMap;
	}
	return Normals;
}
