// Copyright WarSim Team. All Rights Reserved.

#include "Examples/WSFExampleBuilder.h"

#include "Algo/AllOf.h"
#include "Dom/JsonObject.h"
#include "Materials/Material.h"
#include "Engine/StaticMesh.h"
#include "MaterialEditingLibrary.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshDescription.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshAttributes.h"

/**
 * @file WSFExampleMeshes.cpp
 * @brief 从 Blender 中间文件重建低多边形网格，按原始顶点序号写入姿态查找坐标。
 */

namespace WSFExamples
{
	using FValues = TArray<TSharedPtr<FJsonValue>>;

	/** 坐标只在这里从右手米转换到左手厘米。绕序仍沿用建模侧的顶点顺序。 */
	static bool ReadPoint(const TSharedPtr<FJsonValue>& Value, FVector3f& Point)
	{
		const FValues* XYZ = nullptr;
		if (!Value->TryGetArray(XYZ) || XYZ->Num() != 3)
		{
			return false;
		}
		for (int32 Index = 0; Index < 3; ++Index)
		{
			double Number;
			if (!(*XYZ)[Index]->TryGetNumber(Number) || !FMath::IsFinite(Number) || FMath::Abs(Number) > 10000.0)
			{
				return false;
			}
			Point[Index] = static_cast<float>(Number * (Index == 1 ? -100.0 : 100.0));
		}
		return true;
	}

	/** 每行是一帧，静止位置不依赖动作的首帧。包围盒同时纳入所有姿态，防止边缘过早裁剪。 */
	static UMaterialInterface* BuildPose(const FString& Name, const FValues& Frames,
		const TArray<FVector3f>& Rest, FBox3f& Bounds, bool bEffect)
	{
		if (Frames.Num() != (bEffect ? 24 : 48) || Rest.Num() > 8192)
		{
			return nullptr;
		}
		TArray<FFloat16Color> Samples;
		Samples.Reserve(Frames.Num() * Rest.Num());
		for (const auto& Frame : Frames)
		{
			const FValues* Points = nullptr;
			if (!Frame->TryGetArray(Points) || Points->Num() != Rest.Num())
			{
				return nullptr;
			}
			for (int32 Index = 0; Index < Rest.Num(); ++Index)
			{
				FVector3f Point;
				if (!ReadPoint((*Points)[Index], Point))
				{
					return nullptr;
				}
				Bounds += Point;
				const FVector3f Offset = Point - Rest[Index];
				if (Offset.GetAbsMax() > 65000.0f)
				{
					return nullptr;
				}
				Samples.Emplace(FLinearColor(Offset.X, Offset.Y, Offset.Z, 1));
			}
		}

		UTexture2D* Texture = MakeMotionTexture(
			(bEffect ? TEXT("Environment/Elements/T_") : TEXT("Units/Animations/T_")) + Name, Rest.Num(), Samples, Frames.Num());
		auto* Parent = Load<UMaterial>(bEffect ? TEXT("Materials/M_Elements") : TEXT("Materials/M_Troop"));
		auto* Instance = Create<UMaterialInstanceConstant>(
			(bEffect ? TEXT("Environment/Elements/MI_") : TEXT("Units/MI_")) + Name);
		if (!Texture || !Parent || !Instance)
		{
			return nullptr;
		}
		Instance->SetParentEditorOnly(Parent);
		if (!UMaterialEditingLibrary::SetMaterialInstanceTextureParameterValue(Instance, TEXT("Motion"), Texture))
		{
			return nullptr;
		}
		UMaterialEditingLibrary::UpdateMaterialInstance(Instance);
		return Save(Instance) ? Instance : nullptr;
	}

	static bool ReadFace(const TSharedPtr<FJsonValue>& Value, int32 Count, FIntVector& Indices, FVector4f& Color)
	{
		const FValues* Values = nullptr;
		if (!Value->TryGetArray(Values) || Values->Num() != 4)
		{
			return false;
		}
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			int32 Index;
			if (!(*Values)[Corner]->TryGetNumber(Index) || Index < 0 || Index >= Count)
			{
				return false;
			}
			Indices[Corner] = Index;
		}

		const FString Code = (*Values)[3]->AsString();
		const bool bTeam = Code == TEXT("team");
		if (!bTeam && (Code.Len() != 7 || Code[0] != '#' || !Algo::AllOf(Code.Mid(1), [](TCHAR C) { return FChar::IsHexDigit(C); })))
		{
			return false;
		}
		const FLinearColor Paint = FLinearColor::FromSRGBColor(FColor::FromHex(bTeam ? TEXT("#15989B") : Code));
		Color = FVector4f(Paint.R, Paint.G, Paint.B, bTeam ? 0.0f : 1.0f);
		return true;
	}

	/** 每个角点独立存储颜色和法线，保持面间硬边，同时允许多个面共用同一个姿态采样列。 */
	static bool BuildOne(const FString& Input, const FString& Folder, const FString& Name, bool bMotion,
		UStaticMesh** DeferredMesh = nullptr)
	{
		FString Source;
		TSharedPtr<FJsonObject> Root;
		const FValues* Positions = nullptr;
		const FValues* Faces = nullptr;
		if (!FFileHelper::LoadFileToString(Source, *(Input / (Name + TEXT(".json"))))
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Root)
			|| !Root || Root->GetStringField(TEXT("name")) != Name
			|| !Root->TryGetArrayField(TEXT("vertices"), Positions) || Positions->IsEmpty()
			|| !Root->TryGetArrayField(TEXT("faces"), Faces) || Faces->IsEmpty())
		{
			return false;
		}

		FMeshDescription Geometry;
		FStaticMeshAttributes Attributes(Geometry);
		Attributes.Register();
		auto UVs = Attributes.GetVertexInstanceUVs();
		UVs.SetNumChannels(bMotion ? 2 : 1);
		const FPolygonGroupID Group = Geometry.CreatePolygonGroup();
		Attributes.GetPolygonGroupMaterialSlotNames()[Group] = TEXT("Paint");

		TArray<FVector3f> Rest;
		FBox3f Bounds(ForceInit);
		Rest.Reserve(Positions->Num());
		for (const auto& Value : *Positions)
		{
			FVector3f Point;
			if (!ReadPoint(Value, Point))
			{
				return false;
			}
			Rest.Add(Point);
			Bounds += Point;
			Attributes.GetVertexPositions()[Geometry.CreateVertex()] = Point;
		}
		for (const auto& Value : *Faces)
		{
			FIntVector Triangle;
			FVector4f Paint;
			if (!ReadFace(Value, Rest.Num(), Triangle, Paint))
			{
				return false;
			}
			const FVector3f A = Rest[Triangle.X];
			const FVector3f B = Rest[Triangle.Y];
			const FVector3f C = Rest[Triangle.Z];
			const FVector3f Normal = FVector3f::CrossProduct(C - A, B - A).GetSafeNormal();
			if (Normal.IsNearlyZero())
			{
				continue;
			}
			const FVector3f Tangent = (B - A).GetSafeNormal();
			FVertexInstanceID Corners[3];
			for (int32 Index = 0; Index < 3; ++Index)
			{
				const int32 Vertex = Triangle[Index];
				const FVertexInstanceID Id = Geometry.CreateVertexInstance(FVertexID(Vertex));
				Corners[Index] = Id;
				Attributes.GetVertexInstanceNormals()[Id] = Normal;
				Attributes.GetVertexInstanceTangents()[Id] = Tangent;
				Attributes.GetVertexInstanceBinormalSigns()[Id] = 1.0f;
				Attributes.GetVertexInstanceColors()[Id] = Paint;
				UVs.Set(Id, 0, FVector2f(Index == 1 ? 1 : 0, Index == 2 ? 1 : 0));
				if (bMotion)
				{
					UVs.Set(Id, 1, FVector2f((Vertex + 0.5f) / Rest.Num(), 0.5f));
				}
			}
			Geometry.CreateTriangle(Group, Corners);
		}
		if (Geometry.Triangles().Num() == 0)
		{
			return false;
		}

		const FBox3f StaticBounds = Bounds;
		UMaterialInterface* Paint = Load<UMaterial>(TEXT("Materials/M_Painted"));
		if (bMotion)
		{
			const FValues* Frames = nullptr;
			if (!Root->TryGetArrayField(TEXT("frames"), Frames))
			{
				return false;
			}
			Paint = BuildPose(Name, *Frames, Rest, Bounds, Folder == TEXT("Environment/Elements"));
		}
		if (!Paint)
		{
			return false;
		}

		auto* Mesh = Create<UStaticMesh>(Folder / (TEXT("SM_") + Name));
		if (!Mesh)
		{
			return false;
		}
		Mesh->GetStaticMaterials().Emplace(Paint, TEXT("Paint"), TEXT("Paint"));
		auto& Settings = Mesh->AddSourceModel().BuildSettings;
		Settings.bRecomputeNormals = false;
		Settings.bRecomputeTangents = false;
		Settings.bGenerateLightmapUVs = false;
		Settings.bUseFullPrecisionUVs = bMotion;
		Mesh->SetLightMapCoordinateIndex(0);
		Mesh->CreateMeshDescription(0, MoveTemp(Geometry));
		Mesh->CommitMeshDescription(0);
		Mesh->SetPositiveBoundsExtension(FVector(Bounds.Max - StaticBounds.Max));
		Mesh->SetNegativeBoundsExtension(FVector(StaticBounds.Min - Bounds.Min));
		Mesh->Build(false);
		// 地面与剧本、地图必须同时通过校验。其他独立网格仍沿用原有的即时保存流程。
		if (DeferredMesh)
		{
			*DeferredMesh = Mesh;
			return true;
		}
		return Save(Mesh);
	}

	UStaticMesh* BuildGround(const FString& Input, const FString& Name)
	{
		UStaticMesh* Ground = nullptr;
		return BuildOne(Input / TEXT("Layouts"), TEXT("Examples/Ground"), Name, false, &Ground) ? Ground : nullptr;
	}

	bool BuildElements(const FString& Input)
	{
		if (!BuildElementMaterial())
		{
			return false;
		}
		for (const FString Name : { TEXT("Fire"), TEXT("Smoke"), TEXT("Splash"), TEXT("Ice"), TEXT("Fracture") })
		{
			if (!BuildOne(Input / TEXT("Elements"), TEXT("Environment/Elements"), Name, true))
			{
				UE_LOG(LogWSFEditor, Error, TEXT("环境动画生成失败：%s"), *Name);
				return false;
			}
		}
		return true;
	}

	bool BuildMeshes(const FString& Input)
	{
		for (const FString Name : { TEXT("Pine"), TEXT("Oak"), TEXT("Rocks"), TEXT("Palisade"),
			TEXT("Dam"), TEXT("Campfire"), TEXT("Banner"), TEXT("Citadel"), TEXT("Gate"),
			TEXT("Village"), TEXT("Farm"), TEXT("Workshop") })
		{
			const bool bCity = Name == TEXT("Citadel") || Name == TEXT("Gate") || Name == TEXT("Village")
				|| Name == TEXT("Farm") || Name == TEXT("Workshop");
			if (!BuildOne(Input / TEXT("Scenery"), bCity ? TEXT("Campaign/Buildings") : TEXT("Environment/Props"), Name, false))
			{
				UE_LOG(LogWSFEditor, Error, TEXT("场景模型生成失败：%s"), *Name);
				return false;
			}
		}
		for (const FString Name : { TEXT("Infantry"), TEXT("Guard"), TEXT("Archer"), TEXT("Cavalry"), TEXT("WoodenDummy"), TEXT("Mount"), TEXT("Hero") })
		{
			if (!BuildOne(Input / TEXT("Figures"), TEXT("Units"), Name, Name != TEXT("Mount") && Name != TEXT("Hero")))
			{
				UE_LOG(LogWSFEditor, Error, TEXT("角色模型生成失败：%s"), *Name);
				return false;
			}
		}
		return true;
	}
}
