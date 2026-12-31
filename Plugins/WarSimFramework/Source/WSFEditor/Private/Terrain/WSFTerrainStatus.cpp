// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Battle/WSFScenarioAssets.h"
#include "Engine/Level.h"
#include "FileHelpers.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainPalette.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationRenderer.h"
#include "UObject/Package.h"

/** 仅在预览目标或配置刷新时收集依赖。控件随时读取包的实际脏状态，兼容从内容浏览器另行保存和撤销。 */
void UWSFTerrainEdMode::RefreshDependencies()
{
	Dependencies.Reset();
	if (!IsValid(Target)) { return; }
	const UPackage* Local = Target->GetOutermost();
	auto Add = [&](const UObject* Object)
	{
		if (!IsValid(Object)) { return; }
		UPackage* Package = Object->GetOutermost();
		if (Package != Local && Package != GetTransientPackage()) { Dependencies.AddUnique(Package); }
	};
	if (const auto* Library = Target->PaletteLibrary.Get(); IsValid(Library))
	{
		Add(Library);
		TSet<FName> Bound;
		Bound.Append(Target->PaletteIds);
		for (const auto& Entry : Library->Entries)
		{
			if (!Bound.Contains(Entry.Id)) { continue; }
			Add(Entry.Profile.Get());
			Add(Entry.Style.Get());
		}
	}
	else
	{
		for (const auto& Profile : Target->Palette) { Add(Profile.Get()); }
	}
	if (const auto* Plants = Target->Vegetation.Library.Get(); IsValid(Plants))
	{
		Add(Plants);
		for (const auto& Type : Plants->Types) { Add(Type.Get()); }
	}
}

TArray<UPackage*> UWSFTerrainEdMode::DirtyDependencies() const
{
	TArray<UPackage*> Dirty;
	for (const auto& Package : Dependencies)
	{
		if (Package.IsValid() && Package->IsDirty()) { Dirty.Add(Package.Get()); }
	}
	return Dirty;
}

void UWSFTerrainEdMode::SaveField()
{
	if (IsReady() && !Transaction) { SaveTargetPackage(Target->GetOutermost()); }
}

void UWSFTerrainEdMode::SaveDependency(UPackage* Package)
{
	if (IsReady() && !Transaction && IsValid(Package) && DirtyDependencies().Contains(Package))
	{
		SaveTargetPackage(Package);
	}
}

void UWSFTerrainEdMode::SaveTargetPackage(UPackage* Package)
{
	// 保存期间可能打开检出或只读提示。返回后只允许把结果挂回发起操作的场地。
	const TWeakObjectPtr<UWSFBattleFieldAsset> Before = Target.Get();
	const TWeakObjectPtr<UPackage> Pending = Package;
	const bool bSaved = UEditorLoadingAndSavingUtils::SavePackages({ Package }, true);
	if (!Before.IsValid() || Before.Get() != Target.Get() || !Pending.IsValid()) { return; }
	if (!bSaved || Pending->IsDirty()) { FailedSaves.AddUnique(Pending); }
	else { FailedSaves.Remove(Pending); }
}

FText UWSFTerrainEdMode::GetStatus() const
{
	if (bSuspended) { return FText::FromString(TEXT("运行期间暂停地形编辑")); }
	if (!IsValid(Target)) { return FText::FromString(TEXT("请在上方选择场地，或在「配置」页新建平地。")); }

	const auto& Field = Target->Field;
	FString StatusLine = FString::Printf(TEXT("%d × %d 格   ·   %g cm / 格   ·   %s   ·   %s"),
		Field.GridWidth, Field.GridHeight, Field.CellSize, Placement.IsValid() ? TEXT("已放置") : TEXT("临时预览"),
		Target->GetOutermost()->IsDirty() ? TEXT("场地未保存") : TEXT("场地已保存"));
	if (Placement.IsValid() && Placement->GetLevel()
		&& (Placement->GetLevel()->GetOutermost()->IsDirty() || Placement->GetPackage()->IsDirty()))
	{
		StatusLine += TEXT("\n关卡有未保存的更改，请另存关卡。");
	}
	return FText::FromString(StatusLine);
}

FText UWSFTerrainEdMode::GetWarning() const
{
	if (bSuspended || !IsValid(Target)) { return FText::GetEmpty(); }
	FString Message;
	for (const auto& Package : FailedSaves)
	{
		if (Package.IsValid() && Package->IsDirty()
			&& (Package.Get() == Target->GetOutermost() || Dependencies.Contains(Package)))
		{
			Message += FString::Printf(TEXT("保存未完成，请检查写入权限并重试  %s\n"), *Package->GetName());
		}
	}
	if (Preview.IsValid() && !Target->Vegetation.Layers.IsEmpty())
	{
		const auto* Renderer = Preview->FindComponentByClass<UWSFVegetationRenderer>();
		if (Renderer && Renderer->HasClippedTrees())
		{
			Message += TEXT("实体植被已超过战局上限，部分未显示。请降低密度。\n");
		}
	}
	Message += Status;
	Message.TrimEndInline();
	return FText::FromString(Message);
}
