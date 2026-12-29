// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainChunkGrid.h"
#include "Terrain/WSFTerrainProfile.h"

/**
 * @file WSFTerrainChunks.cpp
 * @brief 编辑器与战斗共用的分块地面。每个组件有独立包围盒和渲染缓冲，
 *        战局地面原组件只保留与视角无关的拾取碰撞及格心环境采样。
 */
namespace WSFTerrainChunkGrid
{
	using namespace UE::Geometry;

	/** 整块更换精度时重建索引。三角形顶点和各属性覆盖使用同一套局部连续编号。 */
	static void BuildMesh(FDynamicMesh3& Mesh, const FWSFBattleField25D& Field, FIntRect Tile, int32 Scale, FEdges Edges)
	{
		Mesh.Clear();
		Mesh.EnableAttributes();
		Mesh.Attributes()->EnablePrimaryColors();
		auto* Colors = Mesh.Attributes()->PrimaryColors();
		auto* UVs = Mesh.Attributes()->PrimaryUV();
		auto* Normals = Mesh.Attributes()->PrimaryNormals();
		auto Vertex = [&](float X, float Y)
		{
			const float GX = GridCoord(Tile.Min.X + X / Scale, Field.GridWidth);
			const float GY = GridCoord(Tile.Min.Y + Y / Scale, Field.GridHeight);
			const int32 Id = Mesh.AppendVertex(FVector3d(Field.Origin2D.X + double(GX) * Field.CellSize,
				Field.Origin2D.Y + double(GY) * Field.CellSize, 0));
			UVs->AppendElement(FVector2f(GX / Field.GridWidth, GY / Field.GridHeight));
			Normals->AppendElement(FVector3f(0, 0, 1));
			Colors->AppendElement(FVector4f(0, 0, 0, 1));
			return Id;
		};
		auto Triangle = [&](int32 A, int32 B, int32 C)
		{
			const int32 Id = Mesh.AppendTriangle(A, B, C);
			check(Id >= 0);
			const FIndex3i Tri(A, B, C);
			Colors->SetTriangle(Id, Tri);
			UVs->SetTriangle(Id, Tri);
			Normals->SetTriangle(Id, Tri);
		};

		const int32 W = Tile.Width() * Scale;
		const int32 H = Tile.Height() * Scale;
		for (int32 Y = 0; Y <= H; ++Y)
		{
			for (int32 X = 0; X <= W; ++X) { Vertex(X, Y); }
		}
		for (int32 Y = 0; Y < H; ++Y)
		{
			for (int32 X = 0; X < W; ++X)
			{
				const int32 A = (W + 1) * Y + X;
				const int32 B = A + W + 1;
				const int32 West = X == 0 ? Edges.West : 1;
				const int32 North = Y + 1 == H ? Edges.North : 1;
				const int32 East = X + 1 == W ? Edges.East : 1;
				const int32 South = Y == 0 ? Edges.South : 1;
				if (West + North + East + South == 4)
				{
					Triangle(A, B, B + 1);
					Triangle(A, B + 1, A + 1);
					continue;
				}
				// 在低精度侧的边缘小格内生成扇面，角落同时连接两条细边时也没有 T 形接缝。
				const int32 Center = Vertex(X + .5f, Y + .5f);
				auto Fan = [&](int32 First, int32 Last, int32 CountOnEdge, int32 X0, int32 Y0, int32 DX, int32 DY)
				{
					for (int32 I = 1; I < CountOnEdge; ++I)
					{
						const float T = float(I) / CountOnEdge;
						const int32 Mid = Vertex(X0 + T * DX, Y0 + T * DY);
						Triangle(First, Mid, Center);
						First = Mid;
					}
					Triangle(First, Last, Center);
				};
				Fan(A, B, West, X, Y, 0, 1);
				Fan(B, B + 1, North, X, Y + 1, 1, 0);
				Fan(B + 1, A + 1, East, X + 1, Y + 1, 0, -1);
				Fan(A + 1, A, South, X + 1, Y, -1, 0);
			}
		}
	}
}

bool AWSFDynamicBattleTerrainActor::UsesChunks() const
{
	return TerrainLayers.bChunked || TerrainLayers.HasImages();
}

void AWSFDynamicBattleTerrainActor::SetTerrainLayers(const FWSFTerrainLayers& InLayers)
{
	const bool bPrevious = UsesChunks();
	TerrainLayers = InLayers;
	if (!UsesChunks() && !bPrevious) { return; }
	bGroundPaletteDirty = true;
	bChunkMaterialDirty = true;
	if (bPrevious != UsesChunks())
	{
		bHasBuiltTopology = false;
		if (bPrevious) { ResetChunks(); }
	}
}

void AWSFDynamicBattleTerrainActor::ResetChunks()
{
	for (auto& Chunk : ChunkMeshes)
	{
		if (IsValid(Chunk)) { Chunk->DestroyComponent(); }
	}
	ChunkMeshes.Reset();
	ChunkScales.Reset();
	ChangedChunks.Reset();
	ChunkMaterial = nullptr;
	bChunkMaterialDirty = true;
}

void AWSFDynamicBattleTerrainActor::RefreshChunkMaterial()
{
	if (!bChunkMaterialDirty) { return; }
	bChunkMaterialDirty = false;
	UMaterialInterface* Base = GroundMeshComponent->GetMaterial(0);
	ChunkMaterial = Base;
	if (!Base) { return; }
	UMaterialInstanceDynamic* Dynamic = nullptr;
	auto Bind = [&](FName Parameter, const TArray<FColor>& Pixels)
	{
		UTexture* Existing = nullptr;
		if (!Base->GetTextureParameterValue(Parameter, Existing)) { return; }
		// 按 UE 的 FColor 字节顺序上传线性 BGRA8。空组提供全零样本，避免读到材质默认贴图。
		const FColor Clear(0, 0, 0, 0);
		const bool bEmpty = Pixels.IsEmpty();
		const auto* Bytes = reinterpret_cast<const uint8*>(bEmpty ? &Clear : Pixels.GetData());
		const int64 NumBytes = int64(bEmpty ? 1 : Pixels.Num()) * sizeof(FColor);
		UTexture2D* Texture = UTexture2D::CreateTransient(bEmpty ? 1 : TerrainLayers.MaskWidth,
			bEmpty ? 1 : TerrainLayers.MaskHeight, PF_B8G8R8A8, NAME_None, TConstArrayView64<uint8>(Bytes, NumBytes));
		if (!Texture) { return; }
		Texture->SRGB = false;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		Texture->Filter = TF_Bilinear;
		Texture->UpdateResource();
		if (!Dynamic)
		{
			Dynamic = UMaterialInstanceDynamic::Create(Base, this);
			ChunkMaterial = Dynamic;
		}
		Dynamic->SetTextureParameterValue(Parameter, Texture);
	};
	Bind(TEXT("WSFWeights0"), TerrainLayers.Weights0);
	Bind(TEXT("WSFWeights1"), TerrainLayers.Weights1);
}

void AWSFDynamicBattleTerrainActor::UpdatePreviewView(const FWSFBattleField25D& Field,
	const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette, const FVector& Camera)
{
	if (Camera.ContainsNaN() || Camera.Equals(ChunkCamera, 1.0)) { return; }
	ChunkCamera = Camera;
	if (bGroundPreview && UsesChunks() && MatchesTopology(Field) && !bGroundPaletteDirty)
	{
		UpdateChunks(Field, Palette, nullptr, nullptr, false);
	}
}

void AWSFDynamicBattleTerrainActor::UpdateBattleViewPosition()
{
	if (const auto* PC = GetWorld()->GetFirstPlayerController(); PC && PC->PlayerCameraManager)
	{
		const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
		if (!Eye.ContainsNaN() && !Eye.Equals(ChunkCamera, 1.0)) { ChunkCamera = Eye; }
	}
}

void AWSFDynamicBattleTerrainActor::MarkChunkCells(int32 X, int32 Y)
{
	using namespace WSFTerrainChunkGrid;
	const int32 Columns = FMath::DivideAndRoundUp(CachedGridWidth, Side);
	const int32 Rows = FMath::DivideAndRoundUp(CachedGridHeight, Side);
	// 附近两格同时覆盖双线性插值、法线差分和首尾半格，跨块时标记边缘另一侧。
	for (int32 CY = FMath::Max(0, Y - 2) / Side; CY <= FMath::Min(Rows - 1, (Y + 2) / Side); ++CY)
	{
		for (int32 CX = FMath::Max(0, X - 2) / Side; CX <= FMath::Min(Columns - 1, (X + 2) / Side); ++CX)
		{
			ChangedChunks[CY * Columns + CX] = true;
		}
	}
}

namespace WSFTerrainChunkGrid
{
	/** 统一使用逻辑格单位进行插值。地图首尾半格钳制到最近的格心。 */
	template<typename TRead>
	static auto BlendCells(const FWSFBattleField25D& Field, float X, float Y, TRead Read)
	{
		X = FMath::Clamp(X - .5f, 0.f, float(Field.GridWidth - 1));
		Y = FMath::Clamp(Y - .5f, 0.f, float(Field.GridHeight - 1));
		const int32 X0 = int32(X);
		const int32 Y0 = int32(Y);
		const int32 X1 = FMath::Min(X0 + 1, Field.GridWidth - 1);
		const int32 Y1 = FMath::Min(Y0 + 1, Field.GridHeight - 1);
		return FMath::BiLerp(Read(X0, Y0), Read(X1, Y0), Read(X0, Y1), Read(X1, Y1), X - X0, Y - Y0);
	}
}

void AWSFDynamicBattleTerrainActor::UpdateChunks(const FWSFBattleField25D& Field,
	const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette, const FWSFBattleSimulation* Simulation,
	const FIntRect* DirtyCells, bool bAll)
{
	using namespace WSFTerrainChunkGrid;
	const FIntPoint Size = Count(Field);
	const bool bResize = Size.X * Size.Y != ChunkMeshes.Num()
		|| CachedGridWidth != Field.GridWidth || CachedGridHeight != Field.GridHeight
		|| CachedOrigin != Field.Origin2D || CachedCellSize != Field.CellSize;
	if (bResize)
	{
		ResetChunks();
		ChunkMeshes.SetNum(Size.X * Size.Y);
		ChangedChunks.Init(false, ChunkMeshes.Num());
		bAll = true;
	}
	RefreshChunkMaterial();
	TArray<uint8> Scales = ChooseScales(Field, Size, TerrainLayers, ChunkCamera);
	const bool bWeights = !TerrainLayers.Weights0.IsEmpty() || !TerrainLayers.Weights1.IsEmpty();
	const bool bLight = !Simulation && ChunkMaterial
		== GetDefault<AWSFDynamicBattleTerrainActor>()->GetGroundMeshComponent()->GetMaterial(0);
	const auto* Base = Simulation ? GroundMeshComponent->GetMesh() : nullptr;
	const int32 Stride = Field.GridWidth + 2;
	EGroundStyle Styles[256] = {};
	for (int32 I = 0; I < FMath::Min(256, Palette.Num()); ++I) { Styles[I] = ResolveGroundStyle(Palette[I]); }

	// 战局格心取已更新的实体抬升，预览直接读取高度场。残差永远不回写基础高程或拾取碰撞。
	auto BaseZ = [&](int32 X, int32 Y)
	{
		return Base ? float(Base->GetVertex((Y + 1) * Stride + X + 1).Z) : Field.GetCell(X, Y).BaseHeight;
	};
	auto Height = [&](float X, float Y)
	{
		const float Z = BlendCells(Field, X, Y, BaseZ);
		if (TerrainLayers.DetailCm.IsEmpty()) { return Z; }
		const float Limit = FMath::Max(0.f, TerrainLayers.DetailLimitCm);
		const float Detail = TerrainLayers.SampleDetail(X / Field.GridWidth, Y / Field.GridHeight);
		return Z + FMath::Clamp(Detail, -Limit, Limit);
	};
	auto Shade = [&](float GX, float GY, FVector2f UV)
	{
		float Channels[8] = {};
		float Weight = 0.f;
		if (bWeights)
		{
			TerrainLayers.SampleWeights(UV.X, UV.Y, Channels);
			for (float Value : Channels) { Weight += Value; }
		}
		auto Color = [&](int32 X, int32 Y)
		{
			const auto& Cell = Field.GetCell(X, Y);
			if (Base && Weight == 0.f)
			{
				return Base->Attributes()->PrimaryColors()->GetElement((Y + 1) * Stride + X + 1);
			}
			const bool bWater = Simulation && Simulation->GetEnvironmentSimulator().HasWater(Field.GetCellIndex(X, Y));
			// 权重未铺满时由原地表补足。总量超过一时按比例归一化，八个通道共用一次归一化。
			FLinearColor Surface = FLinearColor::Transparent;
			if (Weight < 1.f)
			{
				Surface = ComputeGroundBaseColor(Field, Styles[Cell.TerrainPaletteIndex], X, Y, bWater) * (1.f - Weight);
			}
			if (Weight > 0.f)
			{
				for (int32 Layer = 0; Layer < 8; ++Layer)
				{
					if (Channels[Layer] == 0.f) { continue; }
					const uint8 Slot = TerrainLayers.Slot(Layer);
					Surface += ComputeGroundBaseColor(Field, Styles[Slot], X, Y, bWater, Slot)
						* (Channels[Layer] / FMath::Max(1.f, Weight));
				}
			}
			if (Simulation)
			{
				// 用同一套环境混色叠加火、烟和昼夜，避免权重图盖住战时反馈。
				Surface = ComputeCellGroundColor(*Simulation, Field, Simulation->GetEnvironment(),
					Styles[Cell.TerrainPaletteIndex], BaseZ(X, Y) > Cell.BaseHeight, X, Y, VisualPulseTimeSeconds, &Surface);
			}
			return FVector4f(Surface.R, Surface.G, Surface.B, 1.f);
		};
		return BlendCells(Field, GX, GY, Color);
	};

	FIntRect Dirty = DirtyCells ? *DirtyCells : FIntRect(0, 0, 0, 0);
	if (DirtyCells) { Dirty.InflateRect(2); }
	for (int32 I = 0; I < Scales.Num(); ++I)
	{
		const FIntRect Tile = WSFTerrainChunkGrid::Bounds(Field, Size, I);
		const FEdges Edges(Scales, Size, I);
		const bool bRebuild = !ChunkMeshes[I] || ChunkScales[I] != Scales[I]
			|| !(Edges == FEdges(ChunkScales, Size, I));
		if (!bRebuild && !bAll && !ChangedChunks[I] && (!DirtyCells || !Tile.Intersect(Dirty))) { continue; }
		ChangedChunks[I] = false;
		if (!ChunkMeshes[I])
		{
			auto* Component = NewObject<UDynamicMeshComponent>(this, NAME_None, RF_Transient);
			Component->SetupAttachment(SceneRoot);
			Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Component->SetCanEverAffectNavigation(false);
			Component->SetVertexColorSpaceTransformMode(EDynamicMeshVertexColorTransformMode::NoTransform);
			Component->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
			Component->bSelectable = false;
			ChunkMeshes[I] = Component;
		}
		UDynamicMeshComponent* Component = ChunkMeshes[I];
		if (Component->GetMaterial(0) != ChunkMaterial) { Component->SetMaterial(0, ChunkMaterial); }
		auto& Mesh = *Component->GetMesh();
		if (bRebuild) { BuildMesh(Mesh, Field, Tile, Scales[I], Edges); }

		auto* Colors = Mesh.Attributes()->PrimaryColors();
		auto* UVs = Mesh.Attributes()->PrimaryUV();
		auto* Normals = Mesh.Attributes()->PrimaryNormals();
		for (int32 Id = 0; Id < Mesh.VertexCount(); ++Id)
		{
			FVector3d P = Mesh.GetVertex(Id);
			const float X = float((P.X - Field.Origin2D.X) / Field.CellSize);
			const float Y = float((P.Y - Field.Origin2D.Y) / Field.CellSize);
			if (!bRebuild && !bAll && DirtyCells && (X < Dirty.Min.X || Y < Dirty.Min.Y || X > Dirty.Max.X || Y > Dirty.Max.Y))
			{
				continue;
			}
			P.Z = Height(X, Y);
			Mesh.SetVertex(Id, P);
			// 使用与细分档位无关的固定采样跨度。共享边界的几何、法线和颜色均按同一组坐标计算。
			const float DX = (Height(X + .25f, Y) - Height(X - .25f, Y)) / (.5f * Field.CellSize);
			const float DY = (Height(X, Y + .25f) - Height(X, Y - .25f)) / (.5f * Field.CellSize);
			const FVector3f Normal = FVector3f(-DX, -DY, 1.f).GetSafeNormal();
			Normals->SetElement(Id, Normal);
			FVector4f Color = Shade(X, Y, UVs->GetElement(Id));
			if (bLight)
			{
				Color *= FMath::Clamp(Normal.Z - .85f * Normal.X - .55f * Normal.Y, .36f, 1.45f);
				Color.W = 1.f;
			}
			Colors->SetElement(Id, Color);
		}
		if (bRebuild) { Component->NotifyMeshUpdated(); }
		else { Component->FastNotifyPositionsUpdated(true, true, false); }
		if (!Component->IsRegistered()) { Component->RegisterComponent(); }
	}
	ChunkScales = MoveTemp(Scales);
}
