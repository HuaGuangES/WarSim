// Copyright WarSim Team. All Rights Reserved.

#include "Campaign/WSFCityLevel.h"

#include "Battle/WSFScenarioPlan.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "WSFMapScenario.h"

ULevel* FWSFCityLevel::GetLevel() const
{
	return Level.Get();
}

bool FWSFCityLevel::Load(UWorld& Host, const TSoftObjectPtr<UWorld>& Map, FString& Error)
{
	if (Map.IsNull()) { return true; }
	const FString Package = UWorld::RemovePIEPrefix(Map.ToSoftObjectPath().GetLongPackageName());
	// 已在本图的宿主直接借用持久关卡。归还时仅清理由本次会话创建的墙段。
	if (Package == UWorld::RemovePIEPrefix(Host.GetOutermost()->GetName()))
	{
		Level = Host.PersistentLevel;
		return Level.IsValid();
	}
	if (Host.bIsTearingDown || Host.GetIsInUpdateLevelStreaming() || !FPackageName::DoesPackageExist(Package))
	{
		Error = FString::Printf(TEXT("世界正在切图或找不到城市关卡 %s"), *Package);
		return false;
	}

	// 进城和开战具有同步的成功/失败语义。装配前先载入不可见实例，避免触发两次地形构建，
	// 也避免错误配置的第二个剧本入口抢走控制器。沿用场地的世界坐标，不叠加战略入口平移。
	ULevelStreamingDynamic::FLoadLevelInstanceParams Params(&Host, Package, FTransform::Identity);
	Params.bInitiallyVisible = false;
	bool bLoaded = false;
	Instance = ULevelStreamingDynamic::LoadLevelInstance(Params, bLoaded);
	if (bLoaded && Instance.IsValid())
	{
		Host.FlushLevelStreaming();
		if (Instance.IsValid()) { Level = Instance->GetLoadedLevel(); }
	}
	if (!Level.IsValid() || Level->GetWorldPartition())
	{
		Error = FString::Printf(TEXT("无法载入城市关卡，需使用非分区地图 %s"), *Package);
		return false;
	}
	return ValidateSource(*Level.Get(), Error);
}

bool FWSFCityLevel::ValidateSource(ULevel& Source, FString& Error)
{
	for (AActor* Actor : Source.Actors)
	{
		if (!IsValid(Actor) || Actor->HasAnyFlags(RF_Transient) || Actor->IsActorBeingDestroyed()) { continue; }
		const auto* Battle = Cast<AWSFBattleScenario>(Actor);
		if ((Battle && Battle->bAutoStart) || Actor->GetClass()->ImplementsInterface(UWSFMapScenario::StaticClass()))
		{
			Error = FString::Printf(TEXT("城市子关卡不能重复摆放剧本入口 %s"), *Actor->GetPathName());
			return false;
		}
	}
	return true;
}

bool FWSFCityLevel::ShowInstance()
{
	auto* Stream = Instance.Get();
	if (!Stream) { return !Instance.IsStale() && !Level.IsStale(); }
	if (!Level.IsValid()) { return false; }
	if (Stream->IsLevelVisible()) { return true; }
	auto* World = Stream->GetWorld();
	if (!World || World->bIsTearingDown || World->GetIsInUpdateLevelStreaming()) { return false; }
	Stream->SetShouldBeVisible(true);
	World->FlushLevelStreaming(EFlushLevelStreamingType::Visibility);
	return Instance.IsValid() && Instance->IsLevelVisible();
}

void FWSFCityLevel::Release()
{
	for (const auto& Previous : SuppressedGround)
	{
		if (auto* Ground = Previous.Actor.Get())
		{
			Ground->SetActorHiddenInGame(Previous.bHidden);
			Ground->SetActorEnableCollision(Previous.bCollision);
		}
	}
	SuppressedGround.Reset();
	for (auto& Wall : Walls)
	{
		if (Wall.IsValid()) { Wall->ClearSections(); }
	}
	Walls.Reset();
	Level.Reset();
	auto* Stream = Instance.Get();
	Instance.Reset();
	if (!Stream) { return; }
	auto* World = Stream->GetWorld();
	if (!World || World->bIsTearingDown) { return; }
	// 先同步隐藏，避免原地面恢复时与退出中的城市重叠。包卸载交给世界流送和正常 GC。
	Stream->SetShouldBeVisible(false);
	Stream->SetShouldBeLoaded(false);
	Stream->SetIsRequestingUnloadAndRemoval(true);
	// 宿主可能在流式关卡 EndPlay 时终止战局。引擎禁止重入 UpdateLevelStreaming。
	if (!World->GetIsInUpdateLevelStreaming()) { World->FlushLevelStreaming(EFlushLevelStreamingType::Visibility); }
}

UWSFBattleScenarioAsset* FWSFCityLevel::MakePreset(FWSFScenarioPlan& Plan, UWSFBattleScenarioAsset* Rules,
	UWSFBattleFieldAsset& Field)
{
	auto* Preset = NewObject<UWSFBattleScenarioAsset>(GetTransientPackage(),
		Rules ? Rules->GetClass() : UWSFBattleScenarioAsset::StaticClass(), NAME_None, RF_Transient, Rules);
	Plan.Retain(Preset);
	if (!Rules) { Preset->bAllowFallbackVisuals = true; }
	Preset->FieldAsset = &Field;
	return Preset;
}

bool FWSFCityLevel::Show(ULevel* Entry, const FWSFScenarioPlan& Plan, const UWSFBattleFieldAsset* Field)
{
	if (!ShowInstance()) { return false; }
	if (SuppressedGround.IsEmpty())
	{
		// 兼容已有剧本的自定义地面标签。只接管本次入口与城市关卡，原先隐藏或无碰撞的状态也要保留。
		auto Collect = [this](ULevel* Source)
		{
			if (!IsValid(Source)) { return; }
			for (AActor* Actor : Source->Actors)
			{
				if (IsValid(Actor) && Actor->ActorHasTag(TEXT("WSF.ScenarioGround")))
				{
					SuppressedGround.Add({Actor, Actor->IsHidden(), Actor->GetActorEnableCollision()});
				}
			}
		};
		Collect(Entry);
		if (GetLevel() != Entry) { Collect(GetLevel()); }
		for (const auto& Previous : SuppressedGround)
		{
			if (auto* Ground = Previous.Actor.Get())
			{
				Ground->SetActorHiddenInGame(true);
				Ground->SetActorEnableCollision(false);
			}
		}
	}
	if (!Field) { return true; }
	for (const auto& Wall : Plan.Walls)
	{
		if (!IsValid(Wall.Source)) { return false; }
		Wall.Source->ShowSections(Field->Field, Wall.Shapes);
		Walls.AddUnique(Wall.Source);
	}
	return true;
}
