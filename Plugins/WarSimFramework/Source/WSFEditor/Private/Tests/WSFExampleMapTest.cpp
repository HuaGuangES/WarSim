// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/CameraActor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Examples/WSFExampleBuilder.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"

/**
 * @file WSFExampleMapTest.cpp
 * @brief 在新进程中加载四张范例关卡，检查地图引用、独立构图、实例通道及环境动画输入。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFExampleElementTest, "WarSim.M3.Examples.Elements",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFExampleElementTest::RunTest(const FString& Parameters)
{
	using namespace WSFExamples;
	for (const FString Name : { TEXT("Fire"), TEXT("Smoke"), TEXT("Splash"), TEXT("Ice"), TEXT("Fracture") })
	{
		auto* Mesh = Load<UStaticMesh>(TEXT("Environment/Elements/SM_") + Name);
		auto* Texture = Load<UTexture2D>(TEXT("Environment/Elements/T_") + Name);
		auto* Material = Load<UMaterialInstanceConstant>(TEXT("Environment/Elements/MI_") + Name);
		UTexture* Sample = nullptr;
		TArray64<uint8> Pixels;
		if (!TestTrue(Name + TEXT(" 绑定两秒循环位移图"), Mesh && Material && Texture && Mesh->GetMaterial(0) == Material
			&& Material->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Motion")), Sample) && Sample == Texture
			&& Texture->Source.GetSizeY() == 24 && Texture->Source.GetSizeX() > 0
			&& Texture->Source.GetFormat() == TSF_RGBA16F && Texture->Source.GetMipData(Pixels, 0)
			&& Pixels.Num() == 24LL * Texture->Source.GetSizeX() * sizeof(FFloat16Color)))
		{
			return false;
		}
		const int64 Bytes = Pixels.Num() / 24;
		TestTrue(Name + TEXT(" 中段区别于起点"), FMemory::Memcmp(Pixels.GetData(), Pixels.GetData() + 12 * Bytes, Bytes) != 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFExampleMapTest, "WarSim.M3.Examples.Maps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFExampleMapTest::RunTest(const FString& Parameters)
{
	using namespace WSFExamples;
	for (const FString Name : { TEXT("Campaign"), TEXT("City"), TEXT("Battle"), TEXT("Elements") })
	{
		const FString Path = PackageName(TEXT("Examples/Maps/L_") + Name);
		UPackage* Package = LoadPackage(nullptr, *Path, LOAD_None);
		UWorld* World = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
		if (!TestTrue(Name + TEXT(" 可独立加载"), World && World->PersistentLevel))
		{
			return false;
		}
		int32 Lights = 0;
		int32 Views = 0;
		int32 Count = 0;
		int32 Models = 0;
		bool bLeft = false;
		bool bRight = false;
		for (AActor* Actor : World->PersistentLevel->Actors)
		{
			if (!IsValid(Actor))
			{
				continue;
			}
			if (const auto* Camera = Cast<ACameraActor>(Actor))
			{
				Views += Camera->GetAutoActivatePlayerIndex() == 0 ? 1 : 0;
				// 编辑器为相机附加了引擎自带的可视化模型，它不属于关卡布景。
				continue;
			}
			Lights += Actor->IsA<ADirectionalLight>() ? 1 : 0;
			if (const auto* Model = Actor->FindComponentByClass<UStaticMeshComponent>())
			{
				++Models;
				if (!Model->GetStaticMesh() || !Model->GetStaticMesh()->GetPathName().StartsWith(PackageName(TEXT(""))))
				{
					AddError(Actor->GetPathName() + TEXT(" 缺少插件模型"));
					return false;
				}
			}
			if (const auto* Batch = Actor->FindComponentByClass<UInstancedStaticMeshComponent>())
			{
				const auto& Data = Batch->PerInstanceSMCustomData;
				if (!TestEqual(TEXT("实例通道与模型个数匹配"), Data.Num(), Batch->GetInstanceCount() * 4))
				{
					return false;
				}
				for (int32 I = 2; I < Data.Num(); I += 4)
				{
					bLeft |= Data[I] == 0;
					bRight |= Data[I] == 1;
				}
				Count += Batch->GetInstanceCount();
			}
		}
		TestTrue(Name + TEXT(" 关卡包含独立照明、唯一镜头与实际布景"), Lights == 2 && Views == 1 && Models >= 20);
		if (Name == TEXT("Battle"))
		{
			TestTrue(TEXT("双方军阵可见且实例已保存"), Count >= 100 && bLeft && bRight);
		}
	}
	return true;
}

#endif
