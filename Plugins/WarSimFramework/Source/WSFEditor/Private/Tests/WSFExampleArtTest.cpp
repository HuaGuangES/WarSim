// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Examples/WSFExampleBuilder.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshAttributes.h"

/**
 * @file WSFExampleArtTest.cpp
 * @brief 重载落盘的网格、姿态图和骨骼动作，校验采样、动画段落和可迁移的导入记录。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFExampleMotionTest, "WarSim.M3.Examples.VertexAnimation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFExampleMotionTest::RunTest(const FString& Parameters)
{
	using namespace WSFExamples;
	for (const FString Name : { TEXT("Infantry"), TEXT("Guard"), TEXT("Archer"), TEXT("Cavalry"), TEXT("WoodenDummy") })
	{
		auto* Mesh = Load<UStaticMesh>(TEXT("Units/SM_") + Name);
		auto* Texture = Load<UTexture2D>(TEXT("Units/Animations/T_") + Name);
		auto* Material = Load<UMaterialInstanceConstant>(TEXT("Units/MI_") + Name);
		UTexture* Bound = nullptr;
		if (!TestTrue(Name + TEXT(" 网格、材质和姿态图相互对应"), Mesh && Texture && Material
			&& Mesh->GetMaterial(0) == Material && Material->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Motion")), Bound)
			&& Bound == Texture && Mesh->GetMeshDescription(0)))
		{
			return false;
		}

		const FMeshDescription& Geometry = *Mesh->GetMeshDescription(0);
		const auto UVs = FStaticMeshConstAttributes(Geometry).GetVertexInstanceUVs();
		const int32 Width = Texture->Source.GetSizeX();
		TArray64<uint8> Pixels;
		if (!TestTrue(Name + TEXT(" 六段动作的位移纹理完整"), !Texture->SRGB && Texture->Filter == TF_Nearest
			&& Texture->Source.GetFormat() == TSF_RGBA16F && Texture->Source.GetSizeY() == 48
			&& Width == Geometry.Vertices().Num() && Width > 0 && UVs.GetNumChannels() >= 2
			&& Texture->Source.GetMipData(Pixels, 0)
			&& Pixels.Num() == static_cast<int64>(Width) * 48 * sizeof(FFloat16Color)))
		{
			return false;
		}

		// 同一顶点在不同三角面的颜色可以不同，但用于位移查表的列号必须完全相同。
		for (const auto Id : Geometry.VertexInstances().GetElementIDs())
		{
			const float Column = UVs.Get(Id, 1).X * Width;
			if (!FMath::IsNearlyEqual(Column, Geometry.GetVertexInstanceVertex(Id).GetValue() + 0.5f, 0.001f))
			{
				AddError(Name + TEXT(" 拆分角点后姿态采样列发生错位"));
				return false;
			}
		}

		const auto* Values = reinterpret_cast<const FFloat16Color*>(Pixels.GetData());
		for (int32 Clip = 0; Clip < 6; ++Clip)
		{
			bool bMoves = false;
			const int32 First = Clip * 8 * Width;
			for (int32 Sample = 0; Sample < 8 * Width; ++Sample)
			{
				const auto Value = Values[First + Sample].GetFloats();
				if (!FMath::IsFinite(Value.R) || !FMath::IsFinite(Value.G) || !FMath::IsFinite(Value.B))
				{
					AddError(Name + TEXT(" 姿态包含非有限位移"));
					return false;
				}
				bMoves |= !Value.Equals(Values[First + Sample % Width].GetFloats(), 0.01f);
			}
			TestTrue(FString::Printf(TEXT("%s 第 %d 段存在动作变化"), *Name, Clip), bMoves);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFExampleSkeletonTest, "WarSim.M3.Examples.HeroAnimation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFExampleSkeletonTest::RunTest(const FString& Parameters)
{
	using namespace WSFExamples;
	auto* Mesh = Load<USkeletalMesh>(TEXT("Units/SK_Hero"));
	auto* Graph = Load<UAnimBlueprint>(TEXT("Units/Animations/ABP_Hero"));
	auto* Montage = Load<UAnimMontage>(TEXT("Units/Animations/AM_Hero"));
	if (!TestTrue(TEXT("骨骼网格、动画蓝图和蒙太奇共用骨架"), Mesh && Graph && Montage && Mesh->GetSkeleton()
		&& Graph->GeneratedClass && Graph->TargetSkeleton == Mesh->GetSkeleton() && Montage->GetSkeleton() == Mesh->GetSkeleton()
		&& Mesh->GetRefSkeleton().GetNum() >= 15 && Mesh->GetBounds().BoxExtent.Z > 75 && Mesh->GetBounds().BoxExtent.Z < 150))
	{
		return false;
	}
	TestTrue(TEXT("技能段和默认插槽存在"), Montage->GetNumSections() == 6 && Montage->GetSectionIndex(TEXT("Attack")) == 3
		&& Montage->SlotAnimTracks.Num() == 1 && Montage->SlotAnimTracks[0].SlotName == TEXT("DefaultSlot"));
	for (const FString Name : { TEXT("Hero"), TEXT("Idle"), TEXT("March"), TEXT("Charge") })
	{
		const auto* Animation = Load<UAnimSequence>(TEXT("Units/Animations/A_") + Name);
		if (!TestTrue(Name + TEXT(" 骨骼动作的采样数"), Animation && Animation->GetSkeleton() == Mesh->GetSkeleton()
			&& Animation->GetNumberOfSampledKeys() == (Name == TEXT("Hero") ? 48 : 9)))
		{
			return false;
		}
		// 独立安装只交付 UE 资产。导入记录应当可迁移，源文件是否随仓库到位由生产工程另行检查。
		const auto* Import = Animation->AssetImportData.Get();
		if (TestTrue(Name + TEXT(" 保留动作的导入记录"), Import && Import->GetSourceFileCount() == 1))
		{
			const auto& Source = Import->SourceData.SourceFiles[0].RelativeFilename;
			TestTrue(Name + TEXT(" 使用相对路径并指向对应动作"), FPaths::IsRelative(Source)
				&& FPaths::GetCleanFilename(Source) == Name + TEXT(".fbx"));
		}
	}
	return true;
}

#endif
