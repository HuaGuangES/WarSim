// Copyright WarSim Team. All Rights Reserved.

#include "Examples/WSFExampleBuilder.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Dom/JsonObject.h"
#include "Editor/UnrealEdTypes.h"
#include "Engine/DirectionalLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "HAL/FileManager.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

/**
 * @file WSFExampleMaps.cpp
 * @brief 将离线摆放表转换为独立、可编辑的样例关卡。关卡只引用引擎和插件资源，宿主可以单独覆盖游戏模式。
 */

namespace WSFExamples
{
	/** 使用双方向光区分屋檐与地面，避免依赖宿主天空和预计算光照。 */
	static bool AddSun(UWorld& World, FRotator Rotation, float Intensity, FLinearColor Color, bool bShadow)
	{
		auto* Light = World.SpawnActor<ADirectionalLight>(FVector(0, 0, 1800), Rotation);
		if (!Light)
		{
			return false;
		}
		auto* Component = Light->GetLightComponent();
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetIntensity(Intensity);
		Component->SetLightColor(Color);
		Component->SetCastShadows(bShadow);
		// 主光负责前向着色和半透明物体。辅光只作补光，避免两个同优先级的光源争用主光。
		CastChecked<UDirectionalLightComponent>(Component)->SetForwardShadingPriority(bShadow ? 1 : 0);
		Light->SetActorLabel(bShadow ? TEXT("Sun") : TEXT("Sky Fill"));
		return true;
	}

	/** 给场景和游戏玩家设置相同的初始构图。使用实际编辑属性保存自动激活选项。 */
	static bool AddView(UWorld& World, const TArray<TSharedPtr<FJsonValue>>& Lens)
	{
		if (Lens.Num() != 3)
		{
			return false;
		}
		const FRotator Rotation(-Lens[1]->AsNumber(), Lens[2]->AsNumber(), 0);
		constexpr float Fov = 26.0f;
		const double Distance = Lens[0]->AsNumber() * 50.0 / FMath::Tan(FMath::DegreesToRadians(Fov * 0.5));
		const FVector Location = FVector(0, 0, 12) - Rotation.Vector() * Distance;
		auto* Camera = World.SpawnActor<ACameraActor>(Location, Rotation);
		auto* Activation = FindFProperty<FByteProperty>(ACameraActor::StaticClass(), TEXT("AutoActivateForPlayer"));
		if (!Camera || !Activation)
		{
			return false;
		}
		Activation->SetPropertyValue_InContainer(Camera, static_cast<uint8>(EAutoReceiveInput::Player0));
		auto* View = Camera->GetCameraComponent();
		View->SetFieldOfView(Fov);
		View->SetConstraintAspectRatio(false);
		auto& Settings = View->PostProcessSettings;
		Settings.bOverride_AutoExposureMethod = true;
		Settings.AutoExposureMethod = AEM_Manual;
		Settings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
		Settings.AutoExposureApplyPhysicalCameraExposure = false;
		Settings.bOverride_AutoExposureBias = true;
		Settings.AutoExposureBias = -1.2f;
		Settings.bOverride_VignetteIntensity = true;
		Settings.VignetteIntensity = 0.32f;
		Settings.bOverride_BloomIntensity = true;
		Settings.BloomIntensity = 0.12f;

		// 编辑器默认使用更宽的视场角，按关卡宽度另算初始距离。
		if (World.EditorViews.IsValidIndex(LVT_Perspective))
		{
			World.EditorViews[LVT_Perspective] = FLevelViewportInfo(
				FVector(0, 0, 12) - Rotation.Vector() * Lens[0]->AsNumber() * 68.0, Rotation, 10000);
		}
		World.SpawnActor<APlayerStart>(Location, Rotation);
		return Camera->GetAutoActivatePlayerIndex() == 0;
	}

	static bool AddModel(UWorld& World, UStaticMesh* Mesh, const FString& Name, const FTransform& Transform, bool bScenarioGround = false)
	{
		auto* Actor = World.SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Transform);
		if (!Actor || !Mesh)
		{
			return false;
		}
		auto* Component = Actor->GetStaticMeshComponent();
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->SetCanEverAffectNavigation(false);
		Component->SetStaticMesh(Mesh);
		Actor->SetActorLabel(Name);
		// 切换为动态战场时由场景入口隐藏旧布景，避免物理地面和美术地面重叠。
		if (bScenarioGround)
		{
			Actor->Tags.Add(TEXT("WSF.ScenarioGround"));
		}
		// 宿主可在实战演示中用动态角色替换陈列武将，地图本身不依赖任何宿主类。
		if (Name == TEXT("Hero"))
		{
			Actor->Tags.Add(TEXT("WSF.Preview"));
		}
		return true;
	}

	/** 陈列用军阵按兵种复用实例。与运行时约定相同，四个通道依次为时间、动作、阵营和单位序号。 */
	static UInstancedStaticMeshComponent* AddCompany(UWorld& World, UStaticMesh* Mesh, const FString& Name)
	{
		auto* Actor = World.SpawnActor<AActor>();
		if (!Actor)
		{
			return nullptr;
		}
		Actor->SetActorLabel(Name);
		Actor->Tags.Add(TEXT("WSF.Preview"));
		auto* Batch = NewObject<UInstancedStaticMeshComponent>(Actor, TEXT("Formation"), RF_Transactional);
		Actor->AddInstanceComponent(Batch);
		Actor->SetRootComponent(Batch);
		Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Batch->SetCanEverAffectNavigation(false);
		Batch->SetStaticMesh(Mesh);
		Batch->SetNumCustomDataFloats(4);
		Batch->RegisterComponent();
		return Batch;
	}

	static bool Populate(UWorld& World, const TArray<TSharedPtr<FJsonValue>>& Props)
	{
		TMap<FString, UStaticMesh*> Library;
		TMap<FString, UInstancedStaticMeshComponent*> Companies;
		int32 Unit = 0;
		for (const auto& Value : Props)
		{
			const auto& Entry = Value->AsArray();
			if (Entry.Num() != 8)
			{
				return false;
			}
			const FString Name = Entry[0]->AsString();
			const FVector Center(Entry[1]->AsNumber() * 100, -Entry[2]->AsNumber() * 100, Entry[3]->AsNumber() * 100);
			const FTransform Transform(FRotator(0, -Entry[4]->AsNumber(), 0), Center, FVector(Entry[5]->AsNumber()));
			auto*& Mesh = Library.FindOrAdd(Name);
			if (!Mesh)
			{
				for (const FString Folder : { TEXT("Units"), TEXT("Campaign/Buildings"), TEXT("Environment/Props"), TEXT("Environment/Elements") })
				{
					const FString Path = Folder / (TEXT("SM_") + Name);
					if (FPackageName::DoesPackageExist(PackageName(Path)))
					{
						Mesh = Load<UStaticMesh>(Path);
						break;
					}
				}
			}
			if (!Mesh)
			{
				UE_LOG(LogWSFEditor, Error, TEXT("关卡缺少模型：%s"), *Name);
				return false;
			}
			const bool bTroop = Name == TEXT("Infantry") || Name == TEXT("Guard") || Name == TEXT("Cavalry") || Name == TEXT("Archer");
			if (!bTroop)
			{
				if (!AddModel(World, Mesh, Name, Transform))
				{
					return false;
				}
				continue;
			}
			auto*& Batch = Companies.FindOrAdd(Name);
			if (!Batch)
			{
				Batch = AddCompany(World, Mesh, Name);
			}
			if (!Batch)
			{
				return false;
			}
			const int32 Index = Batch->AddInstance(Transform);
			const float Data[] = { 0.25f, static_cast<float>(Entry[7]->AsNumber()),
				static_cast<float>(Entry[6]->AsNumber()), static_cast<float>(Unit++) };
			if (!Batch->SetCustomData(Index, Data, true))
			{
				return false;
			}
		}
		return true;
	}

	static bool BuildMap(const FString& Input, const FString& Name)
	{
		const FString Path = PackageName(TEXT("Examples/Maps/L_") + Name);
		FString Json;
		TSharedPtr<FJsonObject> Layout;
		if (FPackageName::DoesPackageExist(Path)
			|| !FFileHelper::LoadFileToString(Json, *(Input / TEXT("Layouts") / (Name + TEXT(".json"))))
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Layout) || !Layout
			|| !BuildGround(Input, Name))
		{
			return false;
		}
		auto* Package = CreatePackage(*Path);
		Package->SetPackageFlags(PKG_ContainsMap);
		auto* World = UWorld::CreateWorld(EWorldType::Editor, false, *FPackageName::GetShortName(Path), Package);
		if (!World)
		{
			return false;
		}
		ON_SCOPE_EXIT
		{
			World->DestroyWorld(false);
		};
		World->SetFlags(RF_Public | RF_Standalone);
		World->GetWorldSettings()->DefaultGameMode = AGameModeBase::StaticClass();
		World->GetWorldSettings()->bForceNoPrecomputedLighting = true;
		auto* Ground = Load<UStaticMesh>(TEXT("Examples/Ground/SM_") + Name);
		const bool bScenario = Layout->HasField(TEXT("scenario"));
		if (bScenario != Layout->HasField(TEXT("field")))
		{
			UE_LOG(LogWSFEditor, Error, TEXT("布局 %s 必须同时提供场地与剧本，旧版布局请重新生成"), *Name);
			return false;
		}
		// 纯背景台座不提供碰撞与导航。动态地形只需隐藏替代地表的静态网格，保留低于河床的背景。
		bool bBackdrop = false;
		if (bScenario)
		{
			const auto Settings = Layout->GetObjectField(TEXT("scenario"));
			if (Settings->HasField(TEXT("groundBackdrop")) && !Settings->TryGetBoolField(TEXT("groundBackdrop"), bBackdrop))
			{
				return false;
			}
		}
		return AddModel(*World, Ground, TEXT("Ground"), FTransform::Identity, bScenario && !bBackdrop)
			&& AddSun(*World, FRotator(-52, -33, 0), 4.2f, FLinearColor(1.0f, 0.91f, 0.77f), true)
			&& AddSun(*World, FRotator(-32, 147, 0), 1.9f, FLinearColor(0.63f, 0.81f, 1.0f), false)
			&& AddView(*World, Layout->GetArrayField(TEXT("camera")))
			&& Populate(*World, Layout->GetArrayField(TEXT("props")))
			&& (!bScenario || AddScenario(*World, Name, *Layout))
			&& Save(World);
	}

	/** 由布局内容决定是静态陈列还是可操作场景，新布局无需向工具注册地图名。 */
	bool BuildMaps(const FString& Input, const FString& Layout)
	{
		TArray<FString> Files;
		if (Layout.IsEmpty())
		{
			IFileManager::Get().FindFiles(Files, *(Input / TEXT("Layouts") / TEXT("*.json")), true, false);
			Files.Sort();
		}
		else
		{
			Files.Add(Layout + TEXT(".json"));
		}
		for (const FString& File : Files)
		{
			const FString Name = FPaths::GetBaseFilename(File);
			if (Name.IsEmpty() || File != Name + TEXT(".json") || !FPackageName::IsValidLongPackageName(PackageName(Name))
				|| !BuildMap(Input, Name))
			{
				UE_LOG(LogWSFEditor, Error, TEXT("范例关卡生成失败：%s"), *File);
				return false;
			}
		}
		return !Files.IsEmpty();
	}
}
