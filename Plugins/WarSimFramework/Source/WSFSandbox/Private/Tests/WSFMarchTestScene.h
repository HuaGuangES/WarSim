// Copyright WarSim Team. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFBattleScenario.h"
#include "Components/SceneComponent.h"
#include "Engine/Level.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "UI/WSFMarchReadout.h"
#include "UI/WSFMarchSandboxMode.h"
#include "WSFSandboxModule.h"

/**
 * @file WSFMarchTestScene.h
 * @brief 复用内容中的战术预设、摆放对象和通用实验模式。地图重命名不改变测试入口。
 */
namespace WSFMarchTests
{
	/** 同时按场景标签与模式查找，避免正式实战场景与行军实验共用标签时选错入口。 */
	inline UWorld* FindMap(FName Tag = TEXT("WSF.MarchComparison"), UClass* RequiredMode = AWSFMarchSandboxMode::StaticClass())
	{
		TArray<FString> Paths;
		FString Override;
		if (Tag == TEXT("WSF.MarchComparison") && FParse::Value(FCommandLine::Get(), TEXT("WSFMarchMap="), Override))
		{
			Paths.Add(Override);
		}
		else
		{
			const FString Folder = TEXT("/WarSimFramework/Examples/Maps");
			TArray<FString> Files;
			IFileManager::Get().FindFiles(Files, *(FPackageName::LongPackageNameToFilename(Folder) / TEXT("*.umap")), true, false);
			Files.Sort();
			for (const auto& File : Files)
			{
				Paths.Add(Folder / FPaths::GetBaseFilename(File));
			}
		}

		for (const auto& Path : Paths)
		{
			auto* Package = LoadPackage(nullptr, *Path, LOAD_None);
			auto* Map = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
			if (Map && Map->PersistentLevel && Map->GetWorldSettings())
			{
				const auto Mode = Map->GetWorldSettings()->DefaultGameMode;
				if (Mode && Mode->IsChildOf(RequiredMode))
				{
					// 通用模式可供其他布局共用。默认回归只认显式标记的对照场，避免按文件名碰巧选中别的地图。
					for (const AActor* Actor : Map->PersistentLevel->Actors)
					{
						if (IsValid(Actor) && Actor->IsA<AWSFBattleScenario>()
							&& (!Override.IsEmpty() || Actor->ActorHasTag(Tag)))
						{
							return Map;
						}
					}
				}
			}
		}
		return nullptr;
	}

	/** 每个用例建立独立游戏世界。仅复制摆放描述，正式战局与实例由场景重建。 */
	struct FTestScene
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		AWSFBattleScenario* Scene = nullptr;
		const AWSFMarchSandboxMode* Mode = nullptr;
		TArray<FName> Troops;

		FTestScene()
		{
			// 场景会在重开时销毁旧表现，临时游戏世界也要有自己的引擎上下文。
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		}

		~FTestScene()
		{
			if (Scene)
			{
				Scene->StopScenario();
			}
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}

		bool Initialize(bool bMeasureNavigation = false, FName Tag = TEXT("WSF.MarchComparison"))
		{
			UWorld* Map = FindMap(Tag);
			if (!Map)
			{
				UE_LOG(LogWSFSandbox, Error, TEXT("未找到使用行军实验模式且已标记的对照场景"));
				return false;
			}
			Mode = Map->GetWorldSettings()->DefaultGameMode->GetDefaultObject<AWSFMarchSandboxMode>();
			for (AActor* Source : Map->PersistentLevel->Actors)
			{
				if (!Source || (!Source->IsA<AWSFBattleScenario>() && !Source->IsA<AWSFSquadSpawner>()
					&& !Source->IsA<AWSFMarchTarget>() && !Source->IsA<AWSFScenarioBarrier>()))
				{
					continue;
				}
				FActorSpawnParameters Params;
				Params.Template = Source;
				// 模板已有摆放变换。默认 MultiplyWithRoot 会把相同位移再加一次，起点和目标都会越界。
				Params.TransformScaleMethod = ESpawnActorScaleMethod::OverrideRootScale;
				Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				// 直接加载的地图尚未注册组件。根对象用序列化的局部变换，避免把默认世界变换当成起点。
				const auto* Root = Source->GetRootComponent();
				const FTransform Pose = Root && !Root->GetAttachParent() ? Root->GetRelativeTransform() : Source->GetActorTransform();
				if (!World->SpawnActor(Source->GetClass(), &Pose, Params))
				{
					UE_LOG(LogWSFSandbox, Error, TEXT("复制摆放对象失败，%s"), *Source->GetName());
					return false;
				}
			}
			Scene = AWSFBattleScenario::Find(World);
			if (Scene && Scene->Preset && bMeasureNavigation)
			{
				// 仅为测量完整行军路径关闭接敌切相，保留关卡中的双方、编组、阵型与能力。
				Scene->Preset = DuplicateObject(Scene->Preset.Get(), Scene);
				Scene->Preset->TacticalContactDistance = 0.0f;
				Scene->Preset->bStartPaused = true;
			}
			if (!Scene || !Scene->RestartScenario(Scene->Options))
			{
				UE_LOG(LogWSFSandbox, Error, TEXT("行军试验场启动失败，%s"), Scene ? *Scene->LastMessage : TEXT("缺少入口"));
				return false;
			}
			Troops = Scene->GetTroopNames();
			if (Tag != TEXT("WSF.MarchComparison"))
			{
				// 各对照场自行检查摆放约束。独立布阵不要求地形采样点或初始行军令。
				return true;
			}
			if (Scene->GetGates().Num() < 2 || Troops.Num() < 4 || Scene->Preset->SlopeSamples.Num() < 2
				|| Scene->Preset->TerrainSamples.Num() < 2 || Members().IsEmpty())
			{
				UE_LOG(LogWSFSandbox, Error, TEXT("对照场缺少门、可选兵种、观察点或已部署的行军成员"));
				return false;
			}
			return true;
		}

		const FWSFBattleSimulation& Sim() const { return Scene->GetBattle()->GetSimulation(); }
		const FWSFBattleField25D& Field() const { return Sim().GetBattleField(); }
		const FWSFSquadMarch* March() const { return Sim().GetSquadMarch(Scene->GetPrimarySquad()); }
		FWSFMarchProgress Progress() const { return Scene->GetMarchProgress(Scene->GetPrimarySquad()); }
		const TArray<FWSFMarchMember>& Members() const
		{
			static const TArray<FWSFMarchMember> Empty;
			const auto* Order = March();
			return Order ? Order->GetMembers() : Empty;
		}

		bool Arrived() const { return Progress().Status == EWSFMarchStatus::Arrived; }
		int64 Frame() const { return Scene->GetBattle()->GetStepAccumulator().CurrentTickIndex; }
		bool ToggleGate(int32 Index)
		{
			const auto& Gates = Scene->GetGates();
			return Gates.IsValidIndex(Index) && Scene->SetGateClosed(Gates[Index].Key, !Gates[Index].bClosed);
		}

		/** 以门的实际轴向判定通过的开口，识别绕行时不依赖固定坐标或门名。 */
		bool FinishMarch(int32 ExpectedGate)
		{
			bool bPassed = false;
			for (int32 I = 0; I < 1800 && !Arrived(); ++I)
			{
				if (!Scene->StepOnce())
				{
					return false;
				}
				const WSFMarchSandbox::FReadout Readout(*Scene);
				const auto& Gates = Scene->GetGates();
				for (const auto& Member : Members())
				{
					if (!Sim().GetObstacleField().IsFree(Field(), Member.Position, Readout.Navigation.Body))
					{
						return false;
					}
					for (int32 J = 0; J < Gates.Num(); ++J)
					{
						const FVector2f Delta = Member.Position - FVector2f(Gates[J].Center);
						const FVector2f Axis(Gates[J].Axis);
						if (FMath::Abs(FVector2f::CrossProduct(Delta, Axis)) < Field().CellSize * 0.45f
							&& FMath::Abs(FVector2f::DotProduct(Delta, Axis)) < Gates[J].Width * 0.5f)
						{
							if (J != ExpectedGate)
							{
								return false;
							}
							bPassed = true;
						}
					}
				}
			}
			return Arrived() && bPassed;
		}
	};
}

#endif
