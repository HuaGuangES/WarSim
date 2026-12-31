// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFVegetationRenderer.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"

/**
 * 空白宿主也能立即试刷。用草叶、灌丛与松冠三套简单轮廓示意尺寸，
 * 把预览明暗烘入各面顶点色。真实项目在植被类型中指定模型即可替换。
 */
namespace WSFPlantMesh
{
	class FBuilder
	{
	public:
		FMeshDescription Desc;
		FStaticMeshAttributes Attributes{Desc};
		FPolygonGroupID Slot;

		FBuilder()
		{
			Attributes.Register();
			Attributes.GetVertexInstanceUVs().SetNumChannels(1);
			Slot = Desc.CreatePolygonGroup();
			Attributes.GetPolygonGroupMaterialSlotNames()[Slot] = TEXT("Plant");
		}

		void Face(FVector3f A, FVector3f B, FVector3f C, FLinearColor Color)
		{
			// UE 按顺时针顶点次序识别正面。分离三角形的法线，保证所有模型都有清晰的明暗分面。
			const FVector3f Normal = FVector3f::CrossProduct(C - A, B - A).GetSafeNormal();
			const FVector3f Tangent = (B - A).GetSafeNormal();
			const float Shade = .63f + .37f * FVector3f::DotProduct(Normal, FVector3f(-.5f, -.35f, .79f));
			Color *= Shade;
			FVertexInstanceID Corners[3];
			const FVector3f Points[] = { A, B, C };
			for (int32 I = 0; I < 3; ++I)
			{
				const auto Vertex = Desc.CreateVertex();
				Attributes.GetVertexPositions()[Vertex] = Points[I];
				const auto Corner = Desc.CreateVertexInstance(Vertex);
				Attributes.GetVertexInstanceNormals()[Corner] = Normal;
				Attributes.GetVertexInstanceTangents()[Corner] = Tangent;
				Attributes.GetVertexInstanceBinormalSigns()[Corner] = 1.f;
				Attributes.GetVertexInstanceUVs().Set(Corner, 0, FVector2f(I == 1, I == 2));
				Attributes.GetVertexInstanceColors()[Corner] = FVector4f(Color.R, Color.G, Color.B, 1.f);
				Corners[I] = Corner;
			}
			Desc.CreateTriangle(Slot, Corners);
		}

		/** 错开上下冠的顶点和边缘高度，避免等半径树冠连成直线。 */
		void Crown(FVector3f Center, float Radius, float Height, int32 Sides, float Phase, FLinearColor Color)
		{
			const auto Ring = [=](int32 I)
			{
				I %= Sides;
				const float A = Phase + (2.f * UE_PI / Sides) * I;
				const float R = Radius * (I % 2 ? .85f : 1.f);
				return Center + FVector3f(FMath::Cos(A) * R, FMath::Sin(A) * R, (I % 3 - 1) * Height * .055f);
			};
			const auto Tip = Center + FVector3f(Radius * .09f, -Radius * .07f, Height);
			const auto Base = Center - FVector3f(0, 0, Height * .27f);
			for (int32 I = 0; I < Sides; ++I)
			{
				const auto A = Ring(I);
				const auto B = Ring(I + 1);
				Face(A, Tip, B, Color);
				Face(A, B, Base, Color * .72f);
			}
		}

		void Tree()
		{
			const FLinearColor Bark(.095f, .042f, .016f);
			for (int32 I = 0; I < 6; ++I)
			{
				const float A = (UE_PI / 3.f) * I;
				const float B = A + UE_PI / 3.f;
				const auto Foot = FVector3f(16.f * FMath::Cos(A), 16.f * FMath::Sin(A), -7.f);
				const auto Next = FVector3f(16.f * FMath::Cos(B), 16.f * FMath::Sin(B), -7.f);
				const auto Upper = Foot * .55f + FVector3f(0, 0, 146.f);
				const auto Other = Next * .55f + FVector3f(0, 0, 146.f);
				Face(Foot, Upper, Next, Bark);
				Face(Next, Upper, Other, Bark);
			}
			Crown({0, 0, 95}, 87, 104, 9, .0f, {.012f, .067f, .035f});
			Crown({1, 1, 139}, 70, 100, 8, .29f, {.019f, .104f, .048f});
			Crown({2, -1, 178}, 51, 95, 7, .61f, {.043f, .161f, .069f});
		}

		void Bush()
		{
			Crown({-17, 2, 15}, 33, 34, 6, .1f, {.071f, .185f, .03f});
			Crown({17, -5, 14}, 31, 28, 6, .5f, {.035f, .121f, .024f});
			Crown({0, 12, 27}, 28, 37, 5, .9f, {.102f, .226f, .035f});
		}

		void Grass()
		{
			for (int32 I = 0; I < 5; ++I)
			{
				const float Angle = I * 2.4f;
				const FVector3f Dir(FMath::Cos(Angle), FMath::Sin(Angle), 0);
				const FVector3f Edge(-Dir.Y * 4.f, Dir.X * 4.f, 0);
				const FVector3f Root = Dir * (I * 2.f) - FVector3f(0, 0, 2);
				const FVector3f Tip = Root + Dir * (9.f + I * 2.f) + FVector3f(0, 0, 39.f - I * 3.f);
				const FLinearColor Color(.158f + I * .021f, .29f, .035f);
				Face(Root - Edge, Tip, Root + Edge, Color);
				Face(Root + Edge, Tip, Root - Edge, Color);
			}
		}
	};
}

UStaticMesh* UWSFVegetationRenderer::Builtin(EWSFPlantShape Shape)
{
	if (const auto* Found = Builtins.Find(uint8(Shape))) { return Found->Get(); }
	WSFPlantMesh::FBuilder Builder;
	switch (Shape)
	{
	case EWSFPlantShape::Tree: Builder.Tree(); break;
	case EWSFPlantShape::Bush: Builder.Bush(); break;
	default: Builder.Grass(); break;
	}

	auto* Mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	// 导入槽名仅存在于编辑器数据中，留空时引擎会沿用运行时槽名。
	Mesh->GetStaticMaterials().Emplace(PreviewMaterial.Get(), FName(TEXT("Plant")));
	UStaticMesh::FBuildMeshDescriptionsParams Params;
	Params.bFastBuild = true;
	Params.bCommitMeshDescription = false;
	Params.bMarkPackageDirty = false;
	if (!Mesh->BuildFromMeshDescriptions({&Builder.Desc}, Params)) { return nullptr; }
	Builtins.Add(uint8(Shape), Mesh);
	return Mesh;
}
