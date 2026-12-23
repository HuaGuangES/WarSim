// Copyright WarSim Team. All Rights Reserved.

#include "Examples/WSFExampleBuilder.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Dom/JsonObject.h"
#include "JsonObjectConverter.h"
#include "Editor/UnrealEdTypes.h"
#include "Engine/DirectionalLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "HAL/FileManager.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/WorldSettings.h"
#include "Materials/Material.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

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

	/** 显式布局优先。兼容八列旧数据时读取模型的实际动作材质，不用模型名猜兵种。 */
	static bool IsCompany(const TArray<TSharedPtr<FJsonValue>>& Entry, UStaticMesh& Mesh)
	{
		if (Entry.Num() == 9) { return Entry[8]->AsBool(); }
		auto* Material = Mesh.GetMaterial(0);
		const auto* Base = Material ? Material->GetMaterial() : nullptr;
		return Base && Base->GetOutermost()->GetName() == PackageName(TEXT("Materials/M_Troop"));
	}

	/** 在创建任何输出包之前拒绝畸形摆放、非法镜头和未配对的可选配置。 */
	static bool CheckLayout(const FJsonObject& Layout)
	{
		const TArray<TSharedPtr<FJsonValue>>* Lens = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Props = nullptr;
		FString Type;
		if (!Layout.TryGetArrayField(TEXT("camera"), Lens) || Lens->Num() != 3
			|| !Layout.TryGetArrayField(TEXT("props"), Props)
			|| Layout.HasField(TEXT("scenario")) != Layout.HasField(TEXT("field"))
			|| (Layout.HasField(TEXT("scenario")) && (!Layout.HasTypedField<EJson::Object>(TEXT("scenario"))
				|| !Layout.HasTypedField<EJson::Object>(TEXT("field"))))
			|| Layout.HasField(TEXT("settingsActor")) != Layout.HasField(TEXT("settings"))
			|| (Layout.HasField(TEXT("settings")) && (!Layout.HasTypedField<EJson::Object>(TEXT("settings"))
				|| !Layout.TryGetStringField(TEXT("settingsActor"), Type) || !Type.StartsWith(TEXT("/Script/WSF")))))
		{
			return false;
		}
		auto Number = [](const auto& Value)
		{
			return Value->Type == EJson::Number && FMath::IsFinite(static_cast<float>(Value->AsNumber()));
		};
		for (const auto& Value : *Lens)
		{
			if (!Number(Value)) { return false; }
		}
		if ((*Lens)[0]->AsNumber() <= 0) { return false; }
		for (const auto& Value : *Props)
		{
			const TArray<TSharedPtr<FJsonValue>>* Row = nullptr;
			FString Name;
			if (!Value->TryGetArray(Row) || (Row->Num() != 8 && Row->Num() != 9)
				|| (*Row)[0]->Type != EJson::String || !(*Row)[0]->TryGetString(Name)
				|| Name.IsEmpty() || !FPackageName::IsShortPackageName(Name)
				|| !FPackageName::IsValidLongPackageName(PackageName(TEXT("Units/SM_") + Name))
				|| (Row->Num() == 9 && (*Row)[8]->Type != EJson::Boolean))
			{
				return false;
			}
			for (int32 I = 1; I <= 7; ++I)
			{
				if (!Number((*Row)[I])) { return false; }
			}
			if ((*Row)[5]->AsNumber() <= 0) { return false; }
		}
		return true;
	}

	static bool Populate(UWorld& World, const TArray<TSharedPtr<FJsonValue>>& Props)
	{
		TMap<FString, UStaticMesh*> Library;
		TMap<FString, UInstancedStaticMeshComponent*> Companies;
		int32 Unit = 0;
		for (const auto& Value : Props)
		{
			const auto& Entry = Value->AsArray();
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
			if (!IsCompany(Entry, *Mesh))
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

	/** 布局可以声明带 Settings 结构的可摆放配置对象。只导入可编辑字段，无需编辑器链接调试模块。 */
	static bool AddSettingsActor(UWorld& World, const FJsonObject& Layout)
	{
		if (!Layout.HasField(TEXT("settingsActor"))) { return true; }
		const TSharedPtr<FJsonObject>* Data = nullptr;
		FString Path;
		if (!Layout.TryGetStringField(TEXT("settingsActor"), Path) || !Path.StartsWith(TEXT("/Script/WSF"))
			|| !Layout.TryGetObjectField(TEXT("settings"), Data)) { return false; }
		auto* Type = LoadClass<AActor>(nullptr, *Path);
		auto* Field = Type ? FindFProperty<FStructProperty>(Type, TEXT("Settings")) : nullptr;
		if (!Field || !Field->HasAnyPropertyFlags(CPF_Edit) || Type->HasAnyClassFlags(CLASS_Abstract)) { return false; }
		auto* Actor = World.SpawnActorDeferred<AActor>(Type, FTransform::Identity);
		if (!Actor || !FJsonObjectConverter::JsonObjectToUStruct(Data->ToSharedRef(), Field->Struct,
			Field->ContainerPtrToValuePtr<void>(Actor), CPF_Edit, CPF_Transient)) { return false; }
		Actor->FinishSpawning(FTransform::Identity);
		return true;
	}

	static bool BuildMap(const FString& Input, const FString& Name, TArray<FString>& NewFiles)
	{
		const FString Path = PackageName(TEXT("Examples/Maps/L_") + Name);
		FString Json;
		TSharedPtr<FJsonObject> Layout;
		if (FPackageName::DoesPackageExist(Path) || FindPackage(nullptr, *Path)
			|| !FFileHelper::LoadFileToString(Json, *(Input / TEXT("Layouts") / (Name + TEXT(".json"))))
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Layout) || !Layout
			|| !CheckLayout(*Layout))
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
		const bool bScenario = Layout->HasField(TEXT("scenario"));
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
		// 地面和场景均先在内存中装配。任一摆放、配置或实际部署失败都不会留下地面包。
		auto* Ground = BuildGround(Input, Name);
		TArray<UObject*> Assets{Ground};
		if (!Ground || !AddModel(*World, Ground, TEXT("Ground"), FTransform::Identity, bScenario && !bBackdrop)
			|| !AddSun(*World, FRotator(-52, -33, 0), 4.2f, FLinearColor(1.0f, 0.91f, 0.77f), true)
			|| !AddSun(*World, FRotator(-32, 147, 0), 1.9f, FLinearColor(0.63f, 0.81f, 1.0f), false)
			|| !AddView(*World, Layout->GetArrayField(TEXT("camera")))
			|| !Populate(*World, Layout->GetArrayField(TEXT("props")))
			|| !AddSettingsActor(*World, *Layout)
			|| (bScenario && !AddScenario(*World, Name, *Layout, Assets)))
		{
			return false;
		}
		Assets.Add(World);
		for (auto* Asset : Assets)
		{
			if (!Save(Asset, &NewFiles)) { return false; }
		}
		return true;
	}

	/** 批处理失败时按依赖逆序只撤销本次成功保存的新包。不得按名称猜测或清空输出目录。 */
	static void RollbackMaps(const TArray<FString>& NewFiles)
	{
		for (int32 I = NewFiles.Num() - 1; I >= 0; --I)
		{
			if (!IFileManager::Get().Delete(*NewFiles[I]))
			{
				UE_LOG(LogWSFEditor, Error, TEXT("无法撤销本次生成的包 %s"), *NewFiles[I]);
			}
		}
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
		TArray<FString> NewFiles;
		for (const FString& File : Files)
		{
			const FString Name = FPaths::GetBaseFilename(File);
			if (Name.IsEmpty() || File != Name + TEXT(".json") || !FPackageName::IsValidLongPackageName(PackageName(Name))
				|| !BuildMap(Input, Name, NewFiles))
			{
				RollbackMaps(NewFiles);
				UE_LOG(LogWSFEditor, Error, TEXT("范例关卡生成失败：%s"), *File);
				return false;
			}
		}
		return !Files.IsEmpty();
	}
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMapBatchTest, "WarSim.M3.Examples.MapBatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFMapBatchTest::RunTest(const FString&)
{
	using namespace WSFExamples;
	// 旧布局使用第五种动作网格，无需给导入器注册名字。显式布局仍可将同一个模型单独摆放。
	TSharedPtr<FJsonObject> Data;
	const FString Json = TEXT("{\"camera\":[35,44,-90],\"props\":[[\"WoodenDummy\",0,0,0,0,1,0,0],")
		TEXT("[\"WoodenDummy\",0,0,0,0,1,0,0,false],[\"Renamed\",1,1,0,0,1,1,1,true]]}");
	if (!TestTrue(TEXT("同时兼容八列与九列数据"), FJsonSerializer::Deserialize(
		TJsonReaderFactory<>::Create(Json), Data) && Data && CheckLayout(*Data))) { return false; }
	const auto& Rows = Data->GetArrayField(TEXT("props"));
	auto* Dummy = Load<UStaticMesh>(TEXT("Units/SM_WoodenDummy"));
	if (!TestNotNull(TEXT("可加载动作网格"), Dummy)) { return false; }
	TestTrue(TEXT("旧布局由材质识别军阵"), IsCompany(Rows[0]->AsArray(), *Dummy));
	TestFalse(TEXT("显式关闭军阵批次"), IsCompany(Rows[1]->AsArray(), *Dummy));
	TestTrue(TEXT("改名不影响显式军阵批次"), IsCompany(Rows[2]->AsArray(), *Dummy));
	Data->SetObjectField(TEXT("field"), MakeShared<FJsonObject>());
	TestFalse(TEXT("地面写入前拦截不配对的场景字段"), CheckLayout(*Data));
	Data->RemoveField(TEXT("field"));
	TestTrue(TEXT("修正后重新通过预检"), CheckLayout(*Data));
	Data->SetStringField(TEXT("props"), TEXT("invalid"));
	TestFalse(TEXT("拒绝非数组摆放数据"), CheckLayout(*Data));

	// 用两份本次测试专用的临时文件验证清单边界，生产资产目录完全不参与读写测试。
	const FString Existing = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("WSFExisting"));
	const FString Output = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("WSFNew"));
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*Output);
		IFileManager::Get().Delete(*Existing);
	};
	if (!TestTrue(TEXT("建立独立输出"), FFileHelper::SaveStringToFile(TEXT("keep"), *Existing)
		&& FFileHelper::SaveStringToFile(TEXT("partial"), *Output))) { return false; }
	RollbackMaps({Output});
	FString Contents;
	TestTrue(TEXT("未登记的旧文件原样保留"), FFileHelper::LoadFileToString(Contents, *Existing) && Contents == TEXT("keep"));
	TestTrue(TEXT("失败后同名输出可重试"), !FPaths::FileExists(Output)
		&& FFileHelper::SaveStringToFile(TEXT("retry"), *Output, FFileHelper::EEncodingOptions::AutoDetect,
			&IFileManager::Get(), FILEWRITE_NoReplaceExisting));
	return true;
}

#endif
