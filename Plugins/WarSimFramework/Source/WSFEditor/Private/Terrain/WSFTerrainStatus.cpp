// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Battle/WSFScenarioAssets.h"
#include "Engine/Level.h"
#include "Engine/Texture2D.h"
#include "FileHelpers.h"
#include "Misc/MessageDialog.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainLevel.h"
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
	const UPackage* Local = Target->GetPackage();
	auto Add = [&](const UObject* Object)
	{
		if (!IsValid(Object) || Object->IsIn(Target)) { return; }
		UPackage* Package = Object->GetPackage();
		if (Package != Local && Package != GetTransientPackage() && !Package->ContainsMap()) { Dependencies.AddUnique(Package); }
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
			if (const auto* Style = Entry.Style.Get(); IsValid(Style))
			{
				Add(Style->BaseColorMap.Get());
				Add(Style->NormalMap.Get());
				Add(Style->ORMMap.Get());
			}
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

void UWSFTerrainEdMode::SaveLevel()
{
	FString Error;
	if (CanCommitField(Target.Get()) && !WSFTerrainEditor::SaveTerrainLevel(Error))
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
	}
}

void UWSFTerrainEdMode::SaveDependency(UPackage* Package)
{
	if (!IsReady() || !CanCommitField(Target.Get()) || !IsValid(Package) || !DirtyDependencies().Contains(Package)) { return; }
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
	const auto* Terrain = GetLevelTerrain();
	if (!Terrain || !IsValid(Terrain->FieldAsset))
	{
		return CanInitializeTerrain() ? FText::FromString(TEXT("在当前关卡新建地形，或导入模板副本。")) : FText::GetEmpty();
	}
	if (!Terrain->OwnsField())
	{
		return FText::FromString(FString::Printf(TEXT("旧版地形引用「%s」，当前只读。迁移会将数据复制到关卡，保留原模板，可撤销。"),
			*Terrain->FieldAsset->GetName()));
	}
	const auto& Field = Terrain->FieldAsset->Field;
	if (!CachedLevelDirty.IsSet()) { CachedLevelDirty = WSFTerrainEditor::IsTerrainLevelDirty(*Terrain->GetLevel()); }
	const bool bDirty = CachedLevelDirty.GetValue();
	return FText::FromString(FString::Printf(TEXT("%d × %d 格   ·   %g cm / 格   ·   %s"),
		Field.GridWidth, Field.GridHeight, Field.CellSize, bDirty ? TEXT("关卡未保存") : TEXT("关卡已保存")));
}

FText UWSFTerrainEdMode::GetWarning() const
{
	if (bSuspended) { return FText::GetEmpty(); }
	if (!IsValid(Target)) { return FText::FromString(Status); }
	FString Message;
	// 旧关卡首次按外观恢复属性后，仅在确有差异时提醒复核。保存成功后由关卡地形数据清除提示。
	if (Target->MigratedSurfaceCount > 0)
	{
		Message += FString::Printf(TEXT("旧地图有 %d 格已按外观更新玩法属性。请核对后再保存关卡。\n"), Target->MigratedSurfaceCount);
	}
	for (const auto& Package : FailedSaves)
	{
		if (Package.IsValid() && Package->IsDirty() && Dependencies.Contains(Package))
		{
			Message += FString::Printf(TEXT("保存未完成，请检查写入权限并重试  %s\n"), *Package->GetName());
		}
	}
	if (Preview.IsValid() && Placement.IsValid() && !Target->Vegetation.Layers.IsEmpty())
	{
		const auto* Renderer = Placement->FindComponentByClass<UWSFVegetationRenderer>();
		if (Renderer && Renderer->HasClippedTrees())
		{
			Message += TEXT("植被数量已超出上限，部分植被无法显示。请降低密度。\n");
		}
	}
	Message += Status;
	Message.TrimEndInline();
	return FText::FromString(Message);
}
