// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFWaterSurfaceComponent.h"

#include "Algo/BinarySearch.h"
#include "Async/ParallelFor.h"
#include "Engine/World.h"
#include "Terrain/WSFWaterBlockComponent.h"
#include "Terrain/WSFWaterGPU.h"
#include "Terrain/WSFWaterSource.h"
#include "WSFBattleViewModule.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Materials/MaterialInterface.h"
#include "Terrain/WSFTerrainChunkGrid.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFWaterSurfaceComponent)

namespace WSFWaterSurface
{
	using namespace UE::Geometry;

	FIntRect Bounds(FIntPoint Key, FIntPoint Size)
	{
		const FIntPoint Min = Key * Side;
		return FIntRect(Min, FIntPoint(FMath::Min(Min.X + Side, Size.X + 1), FMath::Min(Min.Y + Side, Size.Y + 1)));
	}

	/** 一格面片使用的四角之外，岸线外延和水头法线各需要一圈相邻格。 */
	FIntRect InputRect(FIntRect Area, const FWSFBattleField25D& Field)
	{
		return FIntRect(FMath::Max(0, Area.Min.X - 2), FMath::Max(0, Area.Min.Y - 2),
			FMath::Min(Field.GridWidth, Area.Max.X + 1), FMath::Min(Field.GridHeight, Area.Max.Y + 1));
	}

	struct FInputChanges
	{
		FIntRect Depth = FIntRect(0, 0, 0, 0);
		FIntRect Ice = FIntRect(0, 0, 0, 0);
		FIntRect Bed = FIntRect(0, 0, 0, 0);
		bool bHasIce = false;
		float Low = MAX_flt;
		float High = -MAX_flt;
		bool bWet = false;
		bool bMixed = false;
		bool bLayout = false;
	};

	/** 水面代理以线性字节提交 RGBA。中途换目标时先在原始字节范围内插值，避免 sRGB 解码。 */
	struct FPoint
	{
		float Z;
		FVector3f Normal;
		FVector4f RGBA;

		static FVector4f Channels(FColor C) { return FVector4f(C.R, C.G, C.B, C.A); }

		FColor Color() const
		{
			return FColor(uint8(FMath::RoundToInt(RGBA.X)), uint8(FMath::RoundToInt(RGBA.Y)),
				uint8(FMath::RoundToInt(RGBA.Z)), uint8(FMath::RoundToInt(RGBA.W)));
		}
	};

	/** 借用上一刻已提交的稀疏顶点。共享边上的格心即使在新块中第一次出现，也可从旧邻块恢复。 */
	struct FHistory
	{
		FIntPoint Size;
		int32 Columns;
		float Now;
		float Duration;
		int32 UVCount;
		TArray<FSnapshot> Frames;

		FPoint At(const FSnapshot& Frame, int32 I) const
		{
			FPoint P{ Frame->Positions[I].Z, Frame->Normals[I], FPoint::Channels(Frame->Colors[I]) };
			if (Frame->BlendSeconds > 0.f && Now < Frame->StartSeconds + Frame->BlendSeconds)
			{
				const float T = FMath::Clamp((Now - Frame->StartSeconds) / Frame->BlendSeconds, 0.f, 1.f);
				P.Z = FMath::Lerp(Frame->PreviousZ[I], P.Z, T);
				P.Normal = FMath::Lerp(Frame->PreviousNormals[I], P.Normal, T).GetSafeNormal();
				P.RGBA = FMath::Lerp(FPoint::Channels(Frame->PreviousColors[I]), P.RGBA, T);
			}
			return P;
		}

		FPoint Corner(int32 VX, int32 VY, const FWSFBattleField25D& Field) const
		{
			// 地图外沿半格和最外格心取同一输入。即使旧的外圈面片尚未创建，也要复用格心的岸线。
			VX = FMath::Clamp(VX, 1, Size.X);
			VY = FMath::Clamp(VY, 1, Size.Y);
			for (int32 Y = (VY - 1) / Side; Y <= VY / Side; ++Y)
			{
				for (int32 X = (VX - 1) / Side; X <= VX / Side; ++X)
				{
					const auto& Old = Frames[Y * Columns + X];
					if (!Old) { continue; }
					const FIntRect Box = Bounds(FIntPoint(X, Y), Size);
					const int32 Id = (VY - Box.Min.Y) * (Box.Width() + 1) + VX - Box.Min.X;
					const auto& Ids = Old->Grid->VertexIds;
					const int32 Index = Algo::LowerBound(Ids, Id);
					if (Ids.IsValidIndex(Index) && Ids[Index] == Id) { return At(Old, Index); }
				}
			}
			// 若旧格或它的八邻域有水，必有至少一个旧面片引用这个点并保存 Bank 的结果。
			// 所有相邻块都没有引用时才是纯干格，用与 Bank 相同的地床下沉量起步。
			return { Field.GetCell(VX - 1, VY - 1).BaseHeight - DryDropCm, FVector3f(0, 0, 1), FVector4f(128, 128, 0, 255) };
		}
	};

	/** 水区以外的面片不提交。过渡中的岸线使用相邻两个实际时刻的湿面并集。 */
	struct FTile
	{
		TArray<FVertex> Vertices;
		TArray<uint8> Layout;
		TBitArray<> WetFaces;
		bool bPending = false;
		int32 Width = 0;
		int32 Height = 0;
		bool bHasTint = false;
		bool bIceUV = false;

		void Gather(const FSource& Source, FIntRect Area, const TBitArray<>* PriorWet, bool bGPU = false,
			const TArray<uint8>* InFlight = nullptr)
		{
			Width = Area.Width();
			Height = Area.Height();
			bHasTint = false;
			bIceUV = Source.bIceUV;
			// GPU 只需格心湿标记以决定面片，位置、流速、岸线色与法线留在着色器中求值。
			TBitArray<> WetCorners;
			if (bGPU) { WetCorners.Reserve((Width + 1) * (Height + 1)); }
			else { Vertices.Reset((Width + 1) * (Height + 1)); }
			for (int32 Y = Area.Min.Y; Y <= Area.Max.Y; ++Y)
			{
				for (int32 X = Area.Min.X; X <= Area.Max.X; ++X)
				{
					if (bGPU)
					{
						const int32 Col = FMath::Clamp(X - 1, 0, Source.Field.GridWidth - 1);
						const int32 Row = FMath::Clamp(Y - 1, 0, Source.Field.GridHeight - 1);
						WetCorners.Add(Source.Wet(Source.Field.GetCellIndex(Col, Row)));
					}
					else { Vertices.Add(Source.Sample(X, Y)); }
				}
			}
			// 水上烟幕使用引擎的多材质代理，整块仅提供 UV0。此时同块内的冰仍需旧顶点色，
			// 否则离烟幕几格以外的冰会误用缺少 UV6 的液态材质。烟幕散去后自动恢复厚度通道。
			if (!bGPU && bIceUV && Vertices.ContainsByPredicate([](const FVertex& V) { return V.bTint; }))
			{
				for (auto& V : Vertices) { V.bTint |= V.IceLayer.Y > .5f; }
				bIceUV = false;
			}
			Layout.Reset(Width * Height);
			WetFaces.Init(false, Width * Height);
			// 为每个面片先留两个基础三角，额外细分按分块面积分摊整图预算。
			// 极端锯齿地床只允许降低细分档，绝不删去积水或改变格心位置。
			const int64 Faces = (int64(Source.Field.GridWidth) + 1) * (Source.Field.GridHeight + 1);
			int64 Spare = (WSFBattleGroundPatch::MeshTriangleBudget - Faces * 2) * Width * Height / Faces;
			for (int32 Y = 0; Y < Height; ++Y)
			{
				for (int32 X = 0; X < Width; ++X)
				{
					const int32 A = Y * (Width + 1) + X, C = A + Width + 1;
					const bool bWet = bGPU
						? WetCorners[A] || WetCorners[A+1] || WetCorners[C] || WetCorners[C+1]
						: Vertices[A].bWet || Vertices[A+1].bWet || Vertices[C].bWet || Vertices[C+1].bWet;
					WetFaces[Layout.Num()] = bWet;
					if (!bWet && !(PriorWet && (*PriorWet)[Layout.Num()]) && !(InFlight && (*InFlight)[Layout.Num()]))
					{
						Layout.Add(0);
						continue;
					}
					bPending |= !bWet;
					const bool bTint = !bGPU && (Vertices[A].bTint || Vertices[A+1].bTint || Vertices[C].bTint || Vertices[C+1].bTint);
					bHasTint |= bTint;
					const int32 GX = Area.Min.X + X - 1, GY = Area.Min.Y + Y - 1;
					uint8 Level = GX >= 0 && GY >= 0 && GX + 1 < Source.Field.GridWidth && GY + 1 < Source.Field.GridHeight
						? WSFBattleGroundPatch::ChooseLevel(Source.Field, GX, GY) : 0;
					while (Level && WSFBattleGroundPatch::GetPattern(Level).Triangles.Num() - 2 > Spare) { --Level; }
					Layout.Add(uint8(Level + 1) | (bTint ? TintBit : 0));
					if (!Level) { continue; }
					// 不跨块插入额外边点，格内沿用战场的双线性鞍点精度。先算后追加，扩容时不保留旧指针。
					const auto& Pattern = WSFBattleGroundPatch::GetPattern(Level);
					Spare -= Pattern.Triangles.Num() - 2;
					if (bGPU) { continue; }
					for (int32 I = 4; I < Pattern.Points.Num(); ++I)
					{
						const FVector2f UV = Pattern.Points[I];
						auto Blend = [&](auto Member)
						{
							return FMath::BiLerp(Vertices[A].*Member, Vertices[A+1].*Member,
								Vertices[C].*Member, Vertices[C+1].*Member, UV.X, UV.Y);
						};
						FVertex Extra;
						Extra.Position = Blend(&FVertex::Position);
						Extra.Normal = Blend(&FVertex::Normal).GetSafeNormal();
						Extra.Water = Blend(&FVertex::Water);
						Extra.Tint = Blend(&FVertex::Tint);
						Extra.IceLayer = Blend(&FVertex::IceLayer);
						Vertices.Add(Extra);
					}
				}
			}
		}

		/** 直接从湿面布局生成静态格坐标，不创建动态网格。外沿半格单独定位，相邻面共享角点。 */
		TSharedPtr<const FTopology, ESPMode::ThreadSafe> BuildGrid(FIntRect Area, FIntPoint Size) const
		{
			auto Grid = MakeShared<FTopology, ESPMode::ThreadSafe>();
			TArray<int32, TInlineAllocator<(Side + 1) * (Side + 1)>> Corners;
			Corners.Init(INDEX_NONE, (Width + 1) * (Height + 1));
			auto Vertex = [&](int32 Id)
			{
				int32& Out = Corners[Id];
				if (Out == INDEX_NONE)
				{
					const int32 X = Area.Min.X + Id % (Width + 1);
					const int32 Y = Area.Min.Y + Id / (Width + 1);
					// 分块内格心对应 2 × 2 页，还会引用西侧、北侧及西北角的共边格心。
					// 仅记录实际面片的角点。细分点严格位于四角之间，半格外沿回到最近格心。
					static_assert(Side == PageSide * 2);
					const int32 PX = FMath::Clamp(X - 1, 0, Size.X - 1) / PageSide - Area.Min.X / PageSide + 1;
					const int32 PY = FMath::Clamp(Y - 1, 0, Size.Y - 1) / PageSide - Area.Min.Y / PageSide + 1;
					Grid->PageMask |= uint16(1u << (PY * 3 + PX));
					Out = Grid->GridXY.Emplace(FMath::Clamp(X - 1.f, -.5f, Size.X - .5f),
						FMath::Clamp(Y - 1.f, -.5f, Size.Y - .5f));
				}
				return uint32(Out);
			};
			for (int32 Q = 0; Q < Layout.Num(); ++Q)
			{
				if (!Layout[Q]) { continue; }
				const int32 A = Q + Q / Width, C = A + Width + 1;
				const uint32 V[] = { Vertex(A), Vertex(A + 1), Vertex(C), Vertex(C + 1) };
				// 普通水面保持原西北至东南对角线。其余档位只插入格内点，不在分块间制造悬边。
				if (Layout[Q] == 1)
				{
					Grid->Indices.Append({ V[2], V[3], V[1], V[2], V[1], V[0] });
					continue;
				}
				const auto& Pattern = WSFBattleGroundPatch::GetPattern(Layout[Q] - 1);
				const int32 Base = Grid->GridXY.Num();
				const FVector2f XY = Grid->GridXY[V[0]];
				for (int32 I = 4; I < Pattern.Points.Num(); ++I) { Grid->GridXY.Add(XY + Pattern.Points[I]); }
				auto Point = [&](int32 I) { return I < 4 ? V[I] : uint32(Base + I - 4); };
				for (const auto& T : Pattern.Triangles)
				{
					Grid->Indices.Append({ Point(T.X), Point(T.Y), Point(T.Z) });
				}
			}
			return Grid;
		}

		void Build(FDynamicMesh3& Mesh, TArray<int32>& FirstTriangle) const
		{
			Mesh.Clear();
			Mesh.EnableAttributes();
			auto& Attributes = *Mesh.Attributes();
			Attributes.EnablePrimaryColors();
			if (bHasTint) { Attributes.EnableMaterialID(); }
			auto* Normals = Attributes.PrimaryNormals();
			auto* Colors = Attributes.PrimaryColors();
			auto* UVs = Attributes.PrimaryUV();
			for (const auto& V : Vertices)
			{
				Mesh.AppendVertex(V.Position);
				Normals->AppendElement(V.Normal);
				Colors->AppendElement(V.Water);
				// 固定世界投影，切换显示区域、跨块或扩散后不会重新拉伸纹理。
				UVs->AppendElement((FVector2f(V.Position.X, V.Position.Y) + FVector2f(102400.f)) / 4800.f);
			}
			if (bHasTint)
			{
				// 液体和冰面可以共享位置，但颜色编码不同，不能让冰色污染水面流向。
				for (const auto& V : Vertices) { Colors->AppendElement(V.Tint); }
			}
			int32 Next = (Width + 1) * (Height + 1);
			FirstTriangle.SetNumUninitialized(Layout.Num());
			for (int32 Q = 0; Q < Layout.Num(); ++Q)
			{
				const uint8 Kind = Layout[Q];
				if (!Kind) { FirstTriangle[Q] = INDEX_NONE; continue; }
				FirstTriangle[Q] = Mesh.TriangleCount();
				const bool bTint = (Kind & TintBit) != 0;
				const int32 Offset = bTint ? Vertices.Num() : 0;
				auto Add = [&](int32 I, int32 J, int32 K)
				{
					const FIndex3i T(I, J, K);
					const int32 Id = Mesh.AppendTriangle(T);
					check(Id >= 0);
					Normals->SetTriangle(Id, T);
					Colors->SetTriangle(Id, FIndex3i(I + Offset, J + Offset, K + Offset));
					UVs->SetTriangle(Id, T);
					if (bHasTint) { Attributes.GetMaterialID()->SetValue(Id, bTint ? 1 : 0); }
				};
				const int32 A = Q + Q / Width, C = A + Width + 1;
				const int32 Level = (Kind & ~TintBit) - 1;
				if (Level == 0 && !bTint)
				{
					// 普通河面沿用西北至东南的对角线，冰面与旧图贴地三角顺序保持一致。
					Add(C, C + 1, A + 1);
					Add(C, A + 1, A);
					continue;
				}
				const auto& Pattern = WSFBattleGroundPatch::GetPattern(Level);
				const int32 Corners[] = { A, A + 1, C, C + 1 };
				auto Point = [&](int32 I) { return I < 4 ? Corners[I] : Next + I - 4; };
				for (const auto& T : Pattern.Triangles) { Add(Point(T.X), Point(T.Y), Point(T.Z)); }
				Next += Pattern.Points.Num() - 4;
			}
			check(Next == Mesh.VertexCount());
		}

		/** 换拓扑时只按共享格心寻址，不能复用旧数组下标。细分点按本刻模板的同一组 UV 重采。 */
		void RestoreCorners(const FHistory& History, const FWSFBattleField25D& Field, FIntRect Area,
			const FTopology& Grid, TArray<FPoint>& Points) const
		{
			const int32 Stride = Width + 1;
			int32 Next = Stride * (Height + 1);
			Points.SetNumUninitialized(Vertices.Num());
			for (int32 Id : Grid.VertexIds)
			{
				if (Id >= Next) { break; }
				Points[Id] = History.Corner(Area.Min.X + Id % Stride, Area.Min.Y + Id / Stride, Field);
			}
			if (Next == Vertices.Num()) { return; }
			for (int32 Q = 0; Q < Layout.Num(); ++Q)
			{
				if (Layout[Q] <= 1) { continue; }
				const auto& Pattern = WSFBattleGroundPatch::GetPattern(Layout[Q] - 1);
				const int32 A = Q + Q / Width, C = A + Stride;
				for (int32 I = 4; I < Pattern.Points.Num(); ++I)
				{
					const FVector2f UV = Pattern.Points[I];
					auto Blend = [&](auto Member)
					{
						return FMath::BiLerp(Points[A].*Member, Points[A+1].*Member,
							Points[C].*Member, Points[C+1].*Member, UV.X, UV.Y);
					};
					Points[Next++] = { Blend(&FPoint::Z), Blend(&FPoint::Normal).GetSafeNormal(), Blend(&FPoint::RGBA) };
				}
			}
			check(Next == Vertices.Num());
		}

		/** 仅液体几何具备一对一顶点属性。第一次生成紧凑索引，以后只读静态映射。 */
		FSnapshot Pack(const FDynamicMesh3* Rebuilt, const FSnapshot& Previous,
			const FHistory& History, const FWSFBattleField25D& Field, FIntRect Area, int32& StreamBytes) const
		{
			if (bHasTint) { return {}; }
			auto Frame = MakeShared<FFrame, ESPMode::ThreadSafe>();
			if (Rebuilt)
			{
				auto Grid = MakeShared<FTopology, ESPMode::ThreadSafe>();
				TArray<int32> DenseIds;
				DenseIds.SetNumUninitialized(Vertices.Num());
				const auto* UVs = Rebuilt->Attributes()->PrimaryUV();
				for (int32 I = 0; I < Vertices.Num(); ++I)
				{
					if (!Rebuilt->IsReferencedVertex(I)) { continue; }
					DenseIds[I] = Grid->VertexIds.Add(I);
					Grid->UVs.Add(UVs->GetElement(I));
				}
				Grid->Indices.Reserve(3 * Rebuilt->TriangleCount());
				for (int32 Id : Rebuilt->TriangleIndicesItr())
				{
					const auto T = Rebuilt->GetTriangle(Id);
					Grid->Indices.Add(DenseIds[T.A]);
					Grid->Indices.Add(DenseIds[T.B]);
					Grid->Indices.Add(DenseIds[T.C]);
				}
				Frame->Grid = MoveTemp(Grid);
			}
			else { Frame->Grid = Previous->Grid; }
			const int32 Count = Frame->Grid->VertexIds.Num();
			Frame->Positions.Reserve(Count);
			Frame->Normals.Reserve(Count);
			Frame->Colors.Reserve(Count);
			if (bIceUV) { Frame->IceLayer.Reserve(Count); }
			for (int32 Id : Frame->Grid->VertexIds)
			{
				const auto& Vertex = Vertices[Id];
				Frame->Bounds.Contain(Vertex.Position);
				Frame->Positions.Add(FVector3f(Vertex.Position));
				Frame->Normals.Add(Vertex.Normal);
				Frame->Colors.Add(FLinearColor(Vertex.Water).ToFColor(false));
				if (bIceUV) { Frame->IceLayer.Add(Vertex.IceLayer); }
			}
			// 标准缓冲使用 2 × 4 分量的 16 位高精度切线基，位置为 float3，颜色在此处转成线性字节。
			// 按实际提交格式判断，保留动态网格上的原始浮点数，避免同色阶的微小水深变化触发颜色传输。
			const int32 BasisBytes = 2 * 4 * sizeof(int16);
			if (Rebuilt)
			{
				StreamBytes = Count * (sizeof(FVector3f) + BasisBytes + sizeof(FVector2f) + sizeof(FColor))
					+ Frame->Grid->Indices.Num() * sizeof(uint32);
			}
			else
			{
				if (Frame->Positions != Previous->Positions) { StreamBytes += Count * sizeof(FVector3f); }
				if (Frame->Normals != Previous->Normals) { StreamBytes += Count * BasisBytes; }
				if (Frame->Colors != Previous->Colors) { StreamBytes += Count * sizeof(FColor); }
				// 只有时钟或起点变化时也要发布，特别是相同水位的复位和中途改目标。
				const bool bRebase = Previous->BlendSeconds > 0.f &&
					(History.Duration <= 0.f || History.Now < Previous->StartSeconds + Previous->BlendSeconds);
				if (!StreamBytes && !bRebase && Frame->IceLayer == Previous->IceLayer) { return Previous; }
			}
			if (History.Duration > 0.f)
			{
				TArray<FPoint> Points;
				if (Rebuilt) { RestoreCorners(History, Field, Area, *Frame->Grid, Points); }
				Frame->StartSeconds = History.Now;
				Frame->BlendSeconds = History.Duration;
				Frame->PreviousZ.Reserve(Count);
				Frame->PreviousNormals.Reserve(Count);
				Frame->PreviousColors.Reserve(Count);
				for (int32 I = 0; I < Count; ++I)
				{
					const FPoint P = Rebuilt ? Points[Frame->Grid->VertexIds[I]] : History.At(Previous, I);
					Frame->PreviousZ.Add(P.Z);
					Frame->PreviousNormals.Add(P.Normal);
					Frame->PreviousColors.Add(P.Color());
					// 未到达本刻目标之前，旧端点仍可能在视锥内。包围盒须涵盖完整运动区间。
					Frame->Bounds.Min.Z = FMath::Min(Frame->Bounds.Min.Z, double(P.Z));
					Frame->Bounds.Max.Z = FMath::Max(Frame->Bounds.Max.Z, double(P.Z));
				}
			}
			// 兼容代理将历史和冰层合并在同一个 UV 缓冲。任一字段变化都刷新全部通道，
			// 重建时上方已经计入 UV0，这里只追加其余通道。
			if (History.UVCount > 1 && (Rebuilt || Frame->BlendSeconds > 0.f
				|| (Previous && (Previous->BlendSeconds > 0.f || Frame->IceLayer != Previous->IceLayer))))
			{
				StreamBytes += Count * (History.UVCount - int32(Rebuilt != nullptr)) * sizeof(FVector2f);
			}
			return Frame;
		}

		EMeshRenderAttributeFlags Refresh(FDynamicMesh3& Mesh) const
		{
			auto* Normals = Mesh.Attributes()->PrimaryNormals();
			auto* Colors = Mesh.Attributes()->PrimaryColors();
			EMeshRenderAttributeFlags Flags = EMeshRenderAttributeFlags::None;
			auto SetColor = [&](int32 I, const FVector4f& Color)
			{
				if (Colors->GetElement(I) != Color)
				{
					Colors->SetElement(I, Color);
					Flags |= EMeshRenderAttributeFlags::VertexColors;
				}
			};
			for (int32 I = 0; I < Vertices.Num(); ++I)
			{
				if (!Mesh.IsReferencedVertex(I)) { continue; }
				const auto& V = Vertices[I];
				if (Mesh.GetVertex(I).Z != V.Position.Z)
				{
					Mesh.SetVertex(I, V.Position);
					Flags |= EMeshRenderAttributeFlags::Positions;
				}
				if (Normals->GetElement(I) != V.Normal)
				{
					Normals->SetElement(I, V.Normal);
					Flags |= EMeshRenderAttributeFlags::VertexNormals;
				}
				SetColor(I, V.Water);
				if (bHasTint) { SetColor(I + Vertices.Num(), V.Tint); }
			}
			return Flags;
		}
	};

	UWSFWaterBlockComponent* CreateBlock(AActor* Owner, UMaterialInterface* Material)
	{
		auto* Mesh = NewObject<UWSFWaterBlockComponent>(Owner, NAME_None,
			RF_Transient | RF_DuplicateTransient | RF_TextExportTransient);
		Mesh->SetupAttachment(Owner->GetRootComponent());
		Mesh->SetAbsolute(true, true, true);
		Mesh->SetWorldTransform(FTransform::Identity);
		Mesh->SetDeferredCollisionUpdatesEnabled(true, false);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetCastShadow(false);
		// 水面由材质完成反射。关闭这个动态网格作为其它物体光追目标的几何构建。
		Mesh->SetEnableRaytracing(false);
		Mesh->SetMeshDrawPath(EDynamicMeshDrawPath::DynamicDraw);
		Mesh->SetVertexColorSpaceTransformMode(EDynamicMeshVertexColorTransformMode::NoTransform);
		Mesh->SetTangentsType(EDynamicMeshComponentTangentsMode::NoTangents);
		Mesh->SetMaterial(0, Material);
		Mesh->bSelectable = false;
		return Mesh;
	}
}

bool UWSFWaterSurfaceComponent::FBlock::Capture(const WSFWaterSurface::FSource& Source, const FIntRect& Area)
{
	// 战局已有变化记录，还可能仅因光照变化需要刷新冰面和烟幕。
	if (Source.Sim && !Source.bIceUV)
	{
		Inputs.Empty();
		return true;
	}

	// 面片 [Min, Max) 使用格心 [Min-1, Max)，岸线外延和水头梯度再各向外取一格。
	// 只比较真正影响水面的冰、烟状态，忽略元素计时器等每步都会变化的字段。
	const int32 W = Source.Field.GridWidth;
	const FIntRect Cells = WSFWaterSurface::InputRect(Area, Source.Field);
	const int32 Count = Cells.Width() * Cells.Height();
	const bool bFirst = Inputs.Num() != Count;
	// 战局传入的脏块还可能只有光照变化。即便需要保留格心快照，也要刷新烟幕与冰面的旧色。
	bool bChanged = bFirst || Source.Sim != nullptr;
	Inputs.SetNumUninitialized(Count, EAllowShrinking::No);
	int32 N = 0;
	for (int32 Y = Cells.Min.Y; Y < Cells.Max.Y; ++Y)
	{
		for (int32 X = Cells.Min.X; X < Cells.Max.X; ++X)
		{
			const int32 I = Y * W + X;
			auto& Old = Inputs[N++];
			const float Bed = Source.Field.Cells[I].BaseHeight;
			const float Depth = Source.Depth[I];
			const uint8 Effects = (Source.Ice(I) ? 1 : 0) | (Source.Smoke(I) ? 2 : 0);
			const uint8 Ice = Source.IceByte(I);
			if (bFirst || Old.Bed != Bed || Old.Depth != Depth || Old.Effects != Effects || Old.Ice != Ice)
			{
				Old = { Bed, Depth, Effects, Ice };
				bChanged = true;
			}
		}
	}
	return bChanged;
}

void UWSFWaterSurfaceComponent::FBlock::CaptureGPU(const WSFWaterSurface::FSource& Source,
	const FIntRect& Area, WSFWaterSurface::FInputChanges& Changes)
{
	const FIntRect Cells = WSFWaterSurface::InputRect(Area, Source.Field);
	const int32 Count = Cells.Width() * Cells.Height();
	const bool bFirst = Inputs.Num() != Count;
	Inputs.SetNumUninitialized(Count, EAllowShrinking::No);
	FIntRect DepthRect(Cells.Max, Cells.Min), BedRect(Cells.Max, Cells.Min);
	FIntRect IceRect(Cells.Max, Cells.Min);
	int32 N = 0;
	for (int32 Y = Cells.Min.Y; Y < Cells.Max.Y; ++Y)
	{
		int32 I = Y * Source.Field.GridWidth + Cells.Min.X;
		for (int32 X = Cells.Min.X; X < Cells.Max.X; ++X, ++I, ++N)
		{
			const float Bed = Source.Field.Cells[I].BaseHeight;
			const float Depth = Source.Depth[I];
			const bool bWet = Depth > FWSFBattleTerrainChanges::WetDepthThresholdCm;
			const bool bCore = X >= Area.Min.X - 1 && X < Area.Max.X && Y >= Area.Min.Y - 1 && Y < Area.Max.Y;
			// 季节冰只改 UV6。旧材质、显式干地造冰以及有烟幕的水面仍需引擎的多材质代理。
			const bool bFrozen = Source.Ice(I);
			if ((bFrozen && (!Source.bIceUV || !bWet)) || (bCore && bWet && Source.Smoke(I))) { Changes.bMixed = true; return; }
			Changes.bWet |= bCore && bWet;
			Changes.Low = FMath::Min(Changes.Low, Bed);
			Changes.High = FMath::Max(Changes.High, bWet ? Bed + (bFrozen ? FMath::Max(Depth, 6.f) : Depth) : Bed);
			auto& Old = Inputs[N];
			const uint8 Ice = Source.IceByte(I);
			Changes.bHasIce |= Ice != 0;
			if (bFirst ? Source.bIceUV : Old.Ice != Ice)
			{
				IceRect.Min.X = FMath::Min(IceRect.Min.X, X);
				IceRect.Min.Y = FMath::Min(IceRect.Min.Y, Y);
				IceRect.Max.X = FMath::Max(IceRect.Max.X, X + 1);
				IceRect.Max.Y = Y + 1;
			}
			Old.Ice = Ice;
			Old.Effects = bFrozen ? 1 : 0;
			if (bFirst || Old.Depth != Depth)
			{
				DepthRect.Min.X = FMath::Min(DepthRect.Min.X, X);
				DepthRect.Min.Y = FMath::Min(DepthRect.Min.Y, Y);
				DepthRect.Max.X = FMath::Max(DepthRect.Max.X, X + 1);
				DepthRect.Max.Y = Y + 1;
				// 水头变化不改变静态拓扑，只有跨越湿格阈值时重查岸边面片。
				Changes.bLayout |= bFirst || (bCore && (Old.Depth > FWSFBattleTerrainChanges::WetDepthThresholdCm) != bWet);
				Old.Depth = Depth;
			}
			if (bFirst || Old.Bed != Bed)
			{
				BedRect.Min.X = FMath::Min(BedRect.Min.X, X);
				BedRect.Min.Y = FMath::Min(BedRect.Min.Y, Y);
				BedRect.Max.X = FMath::Max(BedRect.Max.X, X + 1);
				BedRect.Max.Y = Y + 1;
				Old.Bed = Bed;
				Changes.bLayout = true;
			}
		}
	}
	if (DepthRect.Width() > 0) { Changes.Depth = DepthRect; }
	if (IceRect.Width() > 0) { Changes.Ice = IceRect; }
	if (BedRect.Width() > 0) { Changes.Bed = BedRect; }
}

void UWSFWaterSurfaceComponent::ClearBlocks()
{
	for (auto& Pair : Blocks)
	{
		if (auto* Mesh = Pair.Value.Mesh.Get()) { Mesh->DestroyComponent(); }
	}
	Blocks.Empty();
	WaterMap.Reset();
	bDryGPU = false;
	BlendEndSeconds = 0.f;
	TriangleCount = 0;
	bPendingShoreline = false;
}

void UWSFWaterSurfaceComponent::ResetSurface()
{
	ClearBlocks();
	Size = FIntPoint::ZeroValue;
	LastMaterial.Reset();
}

void UWSFWaterSurfaceComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	// 分块直接注册在宿主上。单独移除管理组件时负责清理，整棵销毁由宿主接管。
	if (!bDestroyingHierarchy && !HasAnyFlags(RF_BeginDestroyed) && !IsGarbageCollecting()) { ResetSurface(); }
	Blocks.Empty();
	WaterMap.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

bool UWSFWaterSurfaceComponent::Update(const FWSFBattleField25D& Field, TConstArrayView<float> Depth,
	UMaterialInterface* Material, const FIntRect* DirtyCells, TConstArrayView<uint8> Frozen, TConstArrayView<double> IceCm)
{
	const TConstArrayView<FIntRect> Regions(DirtyCells, DirtyCells ? 1 : 0);
	return Submit({ Field, Depth, Frozen, {}, nullptr, nullptr, false, IceCm, !IceCm.IsEmpty() && SupportsIce(Material) },
		Material, Regions, !DirtyCells);
}

bool UWSFWaterSurfaceComponent::UpdateEnvironment(const FWSFBattleField25D& Field,
	const FWSFEnvironmentSimulator& Environment, UMaterialInterface* Material, const FIntRect* DirtyCells, float BlendSeconds,
	bool bAllowHistory)
{
	const TConstArrayView<FIntRect> Regions(DirtyCells, DirtyCells ? 1 : 0);
	const auto& Ice = Environment.GetWaterSeason().IceCm;
	return Submit({ Field, Environment.GetWaterDepthCells(), {}, Environment.GetElementCells(), nullptr, &Environment, bAllowHistory,
		Ice, !Ice.IsEmpty() && SupportsIce(Material) },
		Material, Regions, !DirtyCells, bAllowHistory ? BlendSeconds : 0.f);
}

bool UWSFWaterSurfaceComponent::UpdateBattle(const FWSFBattleSimulation& Simulation,
	UMaterialInterface* Material, const FWSFBattleTerrainChanges& Changes)
{
	const auto& Field = Simulation.GetBattleField();
	TArray<FIntRect, TInlineAllocator<32>> Regions;
	for (int32 I = 0; I < Changes.Blocks.Num(); ++I)
	{
		if (!Changes.Blocks[I].bWaterDirty) { continue; }
		const FIntPoint Min = FIntPoint(I % Changes.Size.X, I / Changes.Size.X) * WSFTerrainChunkGrid::Side;
		Regions.Emplace(Min, Min + FIntPoint(WSFTerrainChunkGrid::Side, WSFTerrainChunkGrid::Side));
	}
	const auto& Environment = Simulation.GetEnvironmentSimulator();
	const auto& Ice = Environment.GetWaterSeason().IceCm;
	return Submit({ Field, Environment.GetWaterDepthCells(), {}, Environment.GetElementCells(), &Simulation, nullptr, false,
		Ice, !Ice.IsEmpty() && SupportsIce(Material) },
		Material, Regions, false);
}

bool UWSFWaterSurfaceComponent::Submit(const WSFWaterSurface::FSource& Source,
	UMaterialInterface* Material, TConstArrayView<FIntRect> Regions, bool bFull, float BlendSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterSurface);
	using namespace WSFWaterSurface;
	const double Start = FPlatformTime::Seconds();
	const auto& Field = Source.Field;
	if (!GetOwner() || !IsRegistered() || !IsValid(Material) || !UWSFTerrainSurfaceComponent::CanPreviewField(Field)
		|| !FMath::IsFinite(Field.CellSize) || Field.Origin2D.ContainsNaN() || Source.Depth.Num() != Field.GetNumCells()
		|| (!Source.Frozen.IsEmpty() && Source.Frozen.Num() != Source.Depth.Num())
		|| (!Source.IceCm.IsEmpty() && Source.IceCm.Num() != Source.Depth.Num())
		|| (!Source.Elements.IsEmpty() && Source.Elements.Num() != Source.Depth.Num()))
	{
		ResetSurface();
		return false;
	}
	const FIntPoint NewSize(Field.GridWidth, Field.GridHeight);
	if (Size != NewSize || Origin != Field.Origin2D || Spacing != Field.CellSize || LastMaterial.Get() != Material)
	{
		ResetSurface();
		Size = NewSize;
		Origin = Field.Origin2D;
		Spacing = Field.CellSize;
		LastMaterial = Material;
		bFull = true;
		BlendSeconds = 0.f;
	}
	const int32 Columns = Size.X / Side + 1;
	const int32 Rows = Size.Y / Side + 1;
	bool bUseGPU = UseGPU(Material, Size) && (!Source.bIceUV || GPixelFormats[PF_G8].Supported);
	if (bUseGPU && !WaterMap)
	{
		// 旧块没有液态顶点快照时，它正使用冰烟多材质代理。只要其中一块仍需该代理，
		// 就沿用战局已有的局部变更表，不为一次必然失败的 GPU 接管重扫整场。
		for (const auto& Pair : Blocks)
		{
			const auto* Mesh = Cast<UWSFWaterBlockComponent>(Pair.Value.Mesh.Get());
			if (!Mesh || Mesh->GetWaterFrame()) { continue; }
			bool bMixed = false;
			Source.HasWater(Bounds(Pair.Key, Size), &bMixed);
			if (bMixed)
			{
				bUseGPU = false;
				BlendSeconds = 0.f;
				break;
			}
		}
	}
	if (!bUseGPU) { bDryGPU = false; }
	const bool bKeepHistory = Source.KeepsHistory();
	if (WaterMap && (!bUseGPU || GetMapStats(WaterMap).Endpoints != (bKeepHistory ? 2 : 1)))
	{
		// 后端在运行中切换时不借用另一条路径的输入缓存或顶点历史。
		ClearBlocks();
		bFull = true;
		BlendSeconds = 0.f;
	}
	if (bUseGPU && !WaterMap) { bFull = true; }
	TBitArray<> Dirty(bFull && !Source.Activity, Columns * Rows);
	if (bFull && Source.Activity)
	{
		// 原有块即使已经退出活动范围也要检查，涵盖最终退水、可流动邻格以及岸边地床变化。
		Source.AddWetCandidates(Dirty, Columns);
		for (const auto& Pair : Blocks) { Dirty[Pair.Key.Y * Columns + Pair.Key.X] = true; }
	}
	else if (!bFull)
	{
		for (FIntRect Region : Regions)
		{
			if (Region.IsEmpty()) { continue; }
			// 一个格心影响相邻格的流向与干岸高度，再向邻格面片扩一圈，覆盖块边两侧。
			Region.InflateRect(1);
			Region.Clip(FIntRect(FIntPoint::ZeroValue, Size));
			if (Region.IsEmpty()) { continue; }
			for (int32 Y = Region.Min.Y / Side; Y <= Region.Max.Y / Side; ++Y)
			{
				Dirty.SetRange(Y * Columns + Region.Min.X / Side, Region.Max.X / Side - Region.Min.X / Side + 1, true);
			}
		}
	}

	// 上一时刻的格心可来自当前矩形以外的相邻块。先在游戏线程借用不可变的渲染快照。
	const auto* World = GetWorld();
	const float Now = World ? float(World->GetTimeSeconds()) : 0.f;
	if (bUseGPU)
	{
		if (bPendingShoreline)
		{
			for (const auto& Pair : Blocks)
			{
				if (Pair.Value.bPending) { Dirty[Pair.Key.Y * Columns + Pair.Key.X] = true; }
			}
		}
		const float Duration = (WaterMap || bDryGPU) && World && bKeepHistory && FMath::IsFinite(BlendSeconds)
			&& BlendSeconds > 0.f ? BlendSeconds : 0.f;
		if (SubmitGPU(Source, Material, Dirty, Now, Duration)) { return true; }
		bDryGPU = false;
		// 冰烟使用引擎多材质代理，包含查询用的逐面冰层。首次退回时在本次提交重建全部当前面片。
		if (WaterMap)
		{
			ClearBlocks();
			Dirty.Init(true, Columns * Rows);
			bFull = true;
		}
		BlendSeconds = 0.f;
	}
	FHistory History{ Size, Columns, Now,
		World && Source.Activity && FMath::IsFinite(BlendSeconds) && BlendSeconds > 0.f ? BlendSeconds : 0.f,
		SupportsIce(Material) ? 7 : SupportsInterpolation(Material) ? 6 : 1, {} };
	if (History.Duration > 0.f) { History.Frames.SetNum(Columns * Rows); }
	bool bMixedSurface = false;
	for (const auto& Pair : Blocks)
	{
		const int32 Id = Pair.Key.Y * Columns + Pair.Key.X;
		if (Pair.Value.bPending) { Dirty[Id] = true; }
		if (!bFull || History.Duration > 0.f)
		{
			const auto* Mesh = Cast<UWSFWaterBlockComponent>(Pair.Value.Mesh.Get());
			const auto Old = Mesh ? Mesh->GetWaterFrame() : nullptr;
			if (History.Duration > 0.f)
			{
				History.Frames[Id] = Old;
				bMixedSurface |= Mesh && !Old;
			}
			if (Old && Old->BlendSeconds > 0.f) { Dirty[Id] = true; }
		}
	}

	// 固定块表后再发并行任务，每项只改自己的输入缓存和未发布的独立几何。工作线程不读写 UObject。
	struct FJob
	{
		FIntPoint Key;
		FBlock* Old = nullptr;
		bool bLive = false;
		bool bRemove = false;
		bool bChanged = false;
		bool bHasWater = false;
		bool bHasTint = false;
		FSnapshot Previous;
		FSnapshot Frame;
		int32 StreamBytes = 0;
		FTile Tile;
		TUniquePtr<FDynamicMesh3> Rebuilt;
		TArray<int32> FirstTriangle;
	};
	TArray<FJob> Jobs;
	Jobs.Reserve(Dirty.CountSetBits());
	for (TConstSetBitIterator<> It(Dirty); It; ++It)
	{
		auto& Job = Jobs.AddDefaulted_GetRef();
		Job.Key = FIntPoint(It.GetIndex() % Columns, It.GetIndex() / Columns);
		Job.Old = Blocks.Find(Job.Key);
		if (Job.Old)
		{
			if (const auto* Mesh = Cast<UWSFWaterBlockComponent>(Job.Old->Mesh.Get()))
			{
				Job.bLive = true;
				Job.Previous = Mesh->GetWaterFrame();
			}
		}
	}

	const FIntPoint GridSize = Size;
	const auto Parallel = Jobs.Num() < 4 ? EParallelForFlags::ForceSingleThread : EParallelForFlags::Unbalanced;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterCompare);
		ParallelFor(Jobs.Num(), [&](int32 I)
		{
			auto& Job = Jobs[I];
			const auto Area = Bounds(Job.Key, GridSize);
			Job.bChanged = !Job.Old || Job.Old->Capture(Source, Area) || !Job.bLive;
			Job.bHasWater = Job.bChanged
				? Source.HasWater(Area, History.Duration > 0.f ? &Job.bHasTint : nullptr)
				: Job.Old->WetFaces.Find(true) != INDEX_NONE;
		}, Parallel);
	}
	bool bRetarget = false;
	for (const auto& Job : Jobs)
	{
		bMixedSurface |= Job.bHasTint;
		bRetarget |= Job.bChanged && (Job.Old || Job.bHasWater);
	}
	// 多材质块使用标准冰烟代理。整次提交同步落到目标，避免同一条共边一侧瞬时、另一侧仍插值。
	if (bMixedSurface) { History.Duration = 0.f; }
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterPrepare);
		ParallelFor(Jobs.Num(), [&](int32 I)
		{
			auto& Job = Jobs[I];
			const FIntRect Area = Bounds(Job.Key, GridSize);
			const bool bActive = Job.Previous && Job.Previous->BlendSeconds > 0.f;
			const bool bRebase = bActive && (History.Duration <= 0.f ||
				(bRetarget && Now < Job.Previous->StartSeconds + Job.Previous->BlendSeconds));
			if (!Job.bChanged && !Job.Old->bPending && !bRebase) { return; }
			const auto* PriorWet = History.Duration > 0.f && Job.Old ? &Job.Old->WetFaces : nullptr;
			if (!Job.bHasWater && (!PriorWet || PriorWet->Find(true) == INDEX_NONE))
			{
				Job.bRemove = Job.Old != nullptr;
				return;
			}
			TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterSample);
			Job.Tile.Gather(Source, Area, PriorWet);
			if (!Job.bLive || Job.Old->Layout != Job.Tile.Layout)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterRebuild);
				Job.Rebuilt = MakeUnique<FDynamicMesh3>();
				Job.Tile.Build(*Job.Rebuilt, Job.FirstTriangle);
			}
			Job.Frame = Job.Tile.Pack(Job.Rebuilt.Get(), Job.Previous, History, Field, Area, Job.StreamBytes);
		}, Parallel);
	}

	const double Ready = FPlatformTime::Seconds();
	int32 Builds = 0, Refreshes = 0, Submitted = 0, Removed = 0, Mixed = 0;
	int64 StreamBytes = 0;
	bPendingShoreline = false;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterPublish);
		for (auto& Job : Jobs)
		{
			// 下方插入或释放分块可能搬迁 TMap，不能再借用准备阶段的 Old 地址。
			if (Job.bRemove)
			{
				auto& Block = Blocks.FindChecked(Job.Key);
				TriangleCount -= Block.Triangles;
				if (auto* Mesh = Block.Mesh.Get()) { Mesh->DestroyComponent(); }
				Blocks.Remove(Job.Key);
				++Removed;
				continue;
			}
			if (Job.Tile.Layout.IsEmpty()) { continue; }
			Mixed += Job.Tile.bHasTint;
			StreamBytes += Job.StreamBytes;
#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
			++SampledBlocks;
#endif
			auto& Block = Blocks.FindOrAdd(Job.Key);
			Block.WetFaces = MoveTemp(Job.Tile.WetFaces);
			Block.bPending = Job.Tile.bPending;
			bPendingShoreline |= Block.bPending;
			auto* Mesh = Cast<UWSFWaterBlockComponent>(Block.Mesh.Get());
			if (!Mesh)
			{
				Block.Capture(Source, Bounds(Job.Key, GridSize));
				Mesh = CreateBlock(GetOwner(), Material);
				Block.Mesh = Mesh;
			}
			if (Job.Rebuilt)
			{
				*Mesh->GetMesh() = MoveTemp(*Job.Rebuilt);
				if (Job.Tile.bHasTint) { Mesh->SetMaterial(1, GetDefault<UWSFTerrainSurfaceComponent>()->GroundMaterial); }
				Block.FirstTriangle = MoveTemp(Job.FirstTriangle);
				Block.Layout = MoveTemp(Job.Tile.Layout);
				TriangleCount -= Block.Triangles;
				Block.Triangles = Mesh->GetMesh()->TriangleCount();
				TriangleCount += Block.Triangles;
				// 完整重建含顶点流与索引，混合材质由引擎托管，不计入纯液态常驻有效载荷。
				Block.GeometryBytes = Job.StreamBytes;
				Mesh->Publish(MoveTemp(Job.Frame), true, EMeshRenderAttributeFlags::None);
				if (!Mesh->IsRegistered()) { Mesh->RegisterComponent(); }
				++Builds;
			}
			else
			{
				++Refreshes;
				auto Flags = Job.Tile.Refresh(*Mesh->GetMesh());
				if (Flags == EMeshRenderAttributeFlags::None)
				{
					if (Job.Frame == Job.Previous) { continue; }
					// 复位或中途接续可只改变历史端点和时间，不改变目标顶点。
					Flags = EMeshRenderAttributeFlags::VertexUVs;
				}
				const bool bSubmit = !Job.Frame || Job.Frame != Job.Previous;
				Mesh->Publish(MoveTemp(Job.Frame), false, Flags);
				Submitted += bSubmit;
			}
		}
	}
	// 统计包含本次临时分块的释放。字节只计液态水流的逻辑提交，多材质回退和渲染端同帧合并另算。
	const int32 Scanned = Jobs.Num();
	Jobs.Empty();
	int64 GeometryBytes = 0;
	if (UE_LOG_ACTIVE(LogWSFBattleView, Verbose))
	{
		for (const auto& Pair : Blocks) { GeometryBytes += Pair.Value.GeometryBytes; }
	}
	UE_LOG(LogWSFBattleView, Verbose,
		TEXT("WaterSurface scan=%d build=%d refresh=%d submit=%d remove=%d mixed=%d stream_bytes=%lld prepare_ms=%.4f publish_ms=%.4f gpu=0 shared_bytes=0 geometry_bytes=%lld pages=0 capacity=0 endpoints=0"),
		Scanned, Builds, Refreshes, Submitted, Removed, Mixed, StreamBytes,
		(Ready - Start) * 1000., (FPlatformTime::Seconds() - Ready) * 1000., GeometryBytes);
	return true;
}

bool UWSFWaterSurfaceComponent::SubmitGPU(const WSFWaterSurface::FSource& Source, UMaterialInterface* Material,
	const TBitArray<>& Dirty, float Now, float Duration)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterGPU);
	using namespace WSFWaterSurface;
	const double Start = FPlatformTime::Seconds();
	const FIntPoint GridSize = Size;
	const int32 Columns = Size.X / Side + 1;
	const bool bFirst = !WaterMap;
	const bool bInFlight = Duration > 0.f && Now < BlendEndSeconds;
	struct FJob
	{
		FIntPoint Key;
		FBlock* Old = nullptr;
		FBlock Fresh;
		FSnapshot Previous;
		TSharedPtr<WSFWaterSurface::FFrame, ESPMode::ThreadSafe> Frame;
		FInputChanges Changes;
		FTile Tile;
		bool bRemove = false;
		bool bSampled = false;
		bool bRebuild = false;
	};
	TArray<FJob> Jobs;
	Jobs.Reserve(Dirty.CountSetBits());
	for (TConstSetBitIterator<> It(Dirty); It; ++It)
	{
		auto& Job = Jobs.AddDefaulted_GetRef();
		Job.Key = FIntPoint(It.GetIndex() % Columns, It.GetIndex() / Columns);
		if (bFirst) { continue; }
		Job.Old = Blocks.Find(Job.Key);
		if (Job.Old)
		{
			const auto* Mesh = Cast<UWSFWaterBlockComponent>(Job.Old->Mesh.Get());
			if (Mesh) { Job.Previous = Mesh->GetWaterFrame(); }
		}
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterGPU_Prepare);
		ParallelFor(Jobs.Num(), [&](int32 I)
		{
			auto& Job = Jobs[I];
			const auto Area = Bounds(Job.Key, GridSize);
			auto* Old = Job.Old;
			if (!Old && !Source.HasWater(Area, nullptr)) { return; }
			auto& Change = Job.Changes;
			(Old ? *Old : Job.Fresh).CaptureGPU(Source, Area, Change);
			if (Change.bMixed) { return; }
			(Old ? *Old : Job.Fresh).bHasIce = Change.bHasIce;
			const auto* PriorWet = Duration > 0.f && Old ? &Old->WetFaces : nullptr;
			const auto* InFlight = bInFlight && Old && Old->bPending ? &Old->Layout : nullptr;
			if (!Change.bWet && !InFlight && (!PriorWet || PriorWet->Find(true) == INDEX_NONE))
			{
				Job.bRemove = Old != nullptr;
				return;
			}
			// 同一片湿区内单纯涨落只改变共享图。退水结束或跨过阈值时才重查拓扑。
			if (!Change.bLayout && Job.Previous && !Old->bPending && Change.Depth.IsEmpty()) { return; }
			Job.bSampled = true;
			if (!Job.Previous || Change.bLayout || Old->bPending)
			{
				Job.Tile.Gather(Source, Area, PriorWet, true, InFlight);
				Job.bRebuild = !Job.Previous || Old->Layout != Job.Tile.Layout;
			}
			// 干岸高程由地床下沉或邻格水头加权得到。为水位留出余量，避免正常涨落逐块改写包围盒。
			const double Low = double(Change.Low) - DryDropCm;
			const double High = double(Change.High);
			if (!Job.bRebuild && Job.Previous->Bounds.Min.Z <= Low && Job.Previous->Bounds.Max.Z >= High) { return; }
			Job.Frame = MakeShared<WSFWaterSurface::FFrame, ESPMode::ThreadSafe>();
			Job.Frame->Grid = Job.bRebuild ? Job.Tile.BuildGrid(Area, GridSize) : Job.Previous->Grid;
			auto At = [&](FIntPoint P, double Z)
			{
				const auto& Field = Source.Field;
				return FVector3d(Field.Origin2D.X + FMath::Clamp(P.X - .5f, 0.f, float(GridSize.X)) * Field.CellSize,
					Field.Origin2D.Y + FMath::Clamp(P.Y - .5f, 0.f, float(GridSize.Y)) * Field.CellSize, Z);
			};
			auto& Box = Job.Frame->Bounds;
			Box.Contain(At(Area.Min, Low - 128.));
			Box.Contain(At(Area.Max, High + 128.));
			if (Duration > 0.f && Job.Previous)
			{
				Box.Min.Z = FMath::Min(Box.Min.Z, Job.Previous->Bounds.Min.Z);
				Box.Max.Z = FMath::Max(Box.Max.Z, Job.Previous->Bounds.Max.Z);
			}
		}, Jobs.Num() < 4 ? EParallelForFlags::ForceSingleThread : EParallelForFlags::Unbalanced);
	}
	if (Jobs.ContainsByPredicate([](const FJob& Job) { return Job.Changes.bMixed; })) { return false; }
	if (bFirst && !Blocks.IsEmpty()) { ClearBlocks(); }

	// 页表按格心坐标唯一归属。未变化的代理和退水过渡也要继续占用其角点页，不能按本次上传区回收。
	const FIntPoint Grid = PageGrid(GridSize);
	TBitArray<> Required(false, Grid.X * Grid.Y);
	bool bHasIce = false;
	auto Include = [&](FIntPoint Key, uint16 Mask)
	{
		const int32 Base = (Key.Y * 2 - 1) * Grid.X + Key.X * 2 - 1;
		while (Mask)
		{
			const int32 Bit = FMath::CountTrailingZeros(uint32(Mask));
			Required[Base + Bit / 3 * Grid.X + Bit % 3] = true;
			Mask &= Mask - 1;
		}
	};
	for (const auto& Pair : Blocks)
	{
		if (Dirty[Pair.Key.Y * Columns + Pair.Key.X]) { continue; }
		Include(Pair.Key, Pair.Value.PageMask);
		bHasIce |= Pair.Value.bHasIce;
	}
	for (const auto& Job : Jobs)
	{
		if (Job.bRemove) { continue; }
		bHasIce |= Job.Changes.bHasIce;
		if (Job.Frame) { Include(Job.Key, Job.Frame->Grid->PageMask); }
		else if (Job.Old) { Include(Job.Key, Job.Old->PageMask); }
	}

	// 相邻采样块有三格重叠。按每格唯一所属的矩形分区合并上传，远隔两处的水塘不会相互扩大范围。
	TArray<FIntRect> DepthRects, BedRects, IceRects;
	auto Merge = [&](TArray<FIntRect>& Rects, const FIntRect& Rect)
	{
		if (Rect.IsEmpty()) { return; }
		if (Rects.IsEmpty()) { Rects.Init(FIntRect(0, 0, 0, 0), Dirty.Num()); }
		for (int32 Y = Rect.Min.Y / Side; Y <= (Rect.Max.Y - 1) / Side; ++Y)
		{
			for (int32 X = Rect.Min.X / Side; X <= (Rect.Max.X - 1) / Side; ++X)
			{
				auto& Out = Rects[Y * Columns + X];
				FIntRect Part = Rect;
				Part.Clip(FIntRect(X * Side, Y * Side, (X + 1) * Side, (Y + 1) * Side));
				if (Out.IsEmpty()) { Out = Part; }
				else { Out.Union(Part); }
			}
		}
	};
	if (!bFirst)
	{
		for (const auto& Job : Jobs)
		{
			Merge(DepthRects, Job.Changes.Depth);
			Merge(BedRects, Job.Changes.Bed);
			Merge(IceRects, Job.Changes.Ice);
			if (!Job.Frame || Job.Previous || Duration <= 0.f) { continue; }
			// 刚出现的共边可能从旧邻块的高水位接续，过渡期间仍须完整覆盖该高度。
			for (int32 Y = Job.Key.Y - 1; Y <= Job.Key.Y + 1; ++Y)
			{
				for (int32 X = Job.Key.X - 1; X <= Job.Key.X + 1; ++X)
				{
					const auto* Other = Blocks.Find(FIntPoint(X, Y));
					const auto* Mesh = Other ? Cast<UWSFWaterBlockComponent>(Other->Mesh.Get()) : nullptr;
					if (const auto Prior = Mesh ? Mesh->GetWaterFrame() : nullptr)
					{
						auto& Box = Job.Frame->Bounds;
						Box.Min.Z = FMath::Min(Box.Min.Z, Prior->Bounds.Min.Z);
						Box.Max.Z = FMath::Max(Box.Max.Z, Prior->Bounds.Max.Z);
					}
				}
			}
		}
		auto Empty = [](const FIntRect& Rect) { return Rect.IsEmpty(); };
		DepthRects.RemoveAll(Empty);
		BedRects.RemoveAll(Empty);
		IceRects.RemoveAll(Empty);
	}
	int64 DynamicBytes = 0, StaticBytes = 0;
	bDryGPU = Required.Find(true) == INDEX_NONE;
	if (bDryGPU)
	{
		// 只有最后的退水面片已回收才会到达此处。下一次注水从干岸起步，无需整图常驻等待。
		WaterMap.Reset();
		BlendEndSeconds = 0.f;
	}
	else
	{
		DynamicBytes = UpdateMap(WaterMap, Source.Field, Source.Depth, DepthRects, BedRects, Now, Duration,
			Required, Source.KeepsHistory());
		if (!WaterMap) { return false; }
		if (DynamicBytes || Duration <= 0.f) { BlendEndSeconds = Duration > 0.f ? Now + Duration : 0.f; }
		DynamicBytes += UpdateIceMap(WaterMap, Source, IceRects, bHasIce);
	}
	const double Ready = FPlatformTime::Seconds();
	int32 Builds = 0, Refreshes = 0, Submitted = 0, Removed = 0;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterGPU_Publish);
		for (auto& Job : Jobs)
		{
			// 分块增删可能搬迁整个映射，发布阶段不再使用工作线程借用的地址。
			if (Job.bRemove)
			{
				auto& Old = Blocks.FindChecked(Job.Key);
				TriangleCount -= Old.Triangles;
				if (auto* Mesh = Old.Mesh.Get()) { Mesh->DestroyComponent(); }
				Blocks.Remove(Job.Key);
				++Removed;
				continue;
			}
			if (!Job.bSampled) { continue; }
#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
			++SampledBlocks;
#endif
			auto& Block = Blocks.FindOrAdd(Job.Key);
			if (!Job.Fresh.Inputs.IsEmpty())
			{
				Block.Inputs = MoveTemp(Job.Fresh.Inputs);
				Block.bHasIce = Job.Fresh.bHasIce;
			}
			if (!Job.Tile.Layout.IsEmpty())
			{
				Block.WetFaces = MoveTemp(Job.Tile.WetFaces);
				Block.bPending = Job.Tile.bPending;
				Block.Layout = MoveTemp(Job.Tile.Layout);
			}
			if (!Job.bRebuild) { ++Refreshes; }
			if (!Job.Frame) { continue; }
			auto* Mesh = Cast<UWSFWaterBlockComponent>(Block.Mesh.Get());
			if (!Mesh)
			{
				Mesh = CreateBlock(GetOwner(), Material);
				Block.Mesh = Mesh;
			}
			Job.Frame->Map = WaterMap;
			if (Job.bRebuild)
			{
				const auto& Topology = *Job.Frame->Grid;
				Block.PageMask = Topology.PageMask;
				Block.GeometryBytes = int32(Topology.GridXY.Num() * sizeof(FVector2f) + Topology.Indices.Num() * sizeof(uint32));
				StaticBytes += Block.GeometryBytes;
				TriangleCount -= Block.Triangles;
				Block.Triangles = Topology.Indices.Num() / 3;
				TriangleCount += Block.Triangles;
				++Builds;
			}
			Mesh->Publish(MoveTemp(Job.Frame), Job.bRebuild, EMeshRenderAttributeFlags::None);
			if (!Mesh->IsRegistered()) { Mesh->RegisterComponent(); }
			++Submitted;
		}
	}
	bPendingShoreline = false;
	int64 GeometryBytes = 0;
	for (const auto& Pair : Blocks)
	{
		bPendingShoreline |= Pair.Value.bPending;
		GeometryBytes += Pair.Value.GeometryBytes;
	}
	const int32 Scanned = Jobs.Num();
	Jobs.Empty();
	const FMapStats Stats = GetMapStats(WaterMap);
	UE_LOG(LogWSFBattleView, Verbose,
		TEXT("WaterSurface scan=%d build=%d refresh=%d submit=%d remove=%d mixed=0 stream_bytes=%lld prepare_ms=%.4f publish_ms=%.4f gpu=1 static_bytes=%lld dynamic_bytes=%lld shared_bytes=%lld geometry_bytes=%lld pages=%d capacity=%d endpoints=%d"),
		Scanned, Builds, Refreshes, Submitted, Removed, StaticBytes + DynamicBytes, (Ready - Start) * 1000.,
		(FPlatformTime::Seconds() - Ready) * 1000., StaticBytes, DynamicBytes,
		Stats.SharedBytes, GeometryBytes, Stats.Pages, Stats.Capacity, Stats.Endpoints);
	return true;
}

float UWSFWaterSurfaceComponent::SampleIceHeight(FVector2f XY, float Floor) const
{
	using namespace WSFWaterSurface;
	if (Blocks.IsEmpty() || XY.ContainsNaN()) { return Floor; }
	const FVector2f Grid = (XY - Origin) / Spacing;
	const FIntPoint Cell(FMath::Clamp(int32(Grid.X + .5f), 0, Size.X), FMath::Clamp(int32(Grid.Y + .5f), 0, Size.Y));
	const FIntPoint Key(Cell.X / Side, Cell.Y / Side);
	const auto* Block = Blocks.Find(Key);
	if (!Block || !Block->Mesh.IsValid()) { return Floor; }
	const auto Area = Bounds(Key, Size);
	const int32 Q = (Cell.Y - Area.Min.Y) * Area.Width() + Cell.X - Area.Min.X;
	if (!Block->Layout.IsValidIndex(Q) || !Block->Layout[Q]) { return Floor; }
	if (!(Block->Layout[Q] & TintBit))
	{
		// 新水材质不会改三角材质槽。复用当前块的格心输入，在同一静态模板定位单位脚下冰面，
		// 避免为战斗踏冰回读 GPU 或生成另一套全图动态网格。战斗水面始终立即提交、没有历史高度偏移。
		const FIntRect Cells(FMath::Max(0, Area.Min.X - 2), FMath::Max(0, Area.Min.Y - 2),
			FMath::Min(Size.X, Area.Max.X + 1), FMath::Min(Size.Y, Area.Max.Y + 1));
		if (Block->Inputs.Num() != Cells.Area()) { return Floor; }
		auto Input = [&](int32 X, int32 Y) -> const FBlock::FInput&
		{
			return Block->Inputs[(Y - Cells.Min.Y) * Cells.Width() + X - Cells.Min.X];
		};
		const int32 X = FMath::Clamp(FMath::FloorToInt(Grid.X), 0, Size.X - 1);
		const int32 Y = FMath::Clamp(FMath::FloorToInt(Grid.Y), 0, Size.Y - 1);
		if (!(Input(X, Y).Ice & 128)) { return Floor; }
		if (WaterMap)
		{
			auto Height = [&](int32 CX, int32 CY)
			{
				CX = FMath::Clamp(CX, 0, Size.X - 1);
				CY = FMath::Clamp(CY, 0, Size.Y - 1);
				const auto& P = Input(CX, CY);
				if (P.Depth > FWSFBattleTerrainChanges::WetDepthThresholdCm)
				{
					return P.Bed + ((P.Ice & 128) ? FMath::Max(6.f, P.Depth) : P.Depth);
				}
				float Sum = 0.f;
				int32 Total = 0;
				for (int32 Row = FMath::Max(0, CY - 1); Row <= FMath::Min(Size.Y - 1, CY + 1); ++Row)
				{
					for (int32 Col = FMath::Max(0, CX - 1); Col <= FMath::Min(Size.X - 1, CX + 1); ++Col)
					{
						const auto& N = Input(Col, Row);
						if (N.Depth <= FWSFBattleTerrainChanges::WetDepthThresholdCm) { continue; }
						const int32 Weight = Row == CY || Col == CX ? 2 : 1;
						Sum += (N.Bed + N.Depth) * Weight;
						Total += Weight;
					}
				}
				return Total ? FMath::Min(P.Bed - 6.f, Sum / Total) : P.Bed - DryDropCm;
			};
			const float A = Height(Cell.X - 1, Cell.Y - 1), B = Height(Cell.X, Cell.Y - 1);
			const float C = Height(Cell.X - 1, Cell.Y), D = Height(Cell.X, Cell.Y);
			const FVector2f UV = Grid - FVector2f(Cell) + FVector2f(.5f, .5f);
			if (Block->Layout[Q] == 1)
			{
				const float Z = UV.X + UV.Y <= 1.f ? A + UV.X * (B - A) + UV.Y * (C - A)
					: D + (1.f - UV.X) * (C - D) + (1.f - UV.Y) * (B - D);
				return FMath::Max(Floor, Z);
			}
			const auto& Pattern = WSFBattleGroundPatch::GetPattern(Block->Layout[Q] - 1);
			auto At = [&](FVector2f P) { return FMath::BiLerp(A, B, C, D, P.X, P.Y); };
			for (const auto& Tri : Pattern.Triangles)
			{
				const auto P = Pattern.Points[Tri.X], R = Pattern.Points[Tri.Y], S = Pattern.Points[Tri.Z];
				const float Area2 = FVector2f::CrossProduct(R - P, S - P);
				const float V = FVector2f::CrossProduct(UV - P, S - P) / Area2;
				const float W = FVector2f::CrossProduct(R - P, UV - P) / Area2;
				const float U = 1.f - V - W;
				if (FMath::Min3(U, V, W) >= -1.e-6f) { return FMath::Max(Floor, U * At(P) + V * At(R) + W * At(S)); }
			}
			return Floor;
		}
	}
	const auto* Mesh = Block->Mesh->GetMesh();
	const int32 First = Block->FirstTriangle[Q];
	const int32 Count = WSFBattleGroundPatch::GetPattern((Block->Layout[Q] & ~TintBit) - 1).Triangles.Num();
	for (int32 Id = First; Id < First + Count; ++Id)
	{
		FVector3d A, B, C;
		Mesh->GetTriVertices(Id, A, B, C);
		const FVector2d AB(B.X - A.X, B.Y - A.Y), AC(C.X - A.X, C.Y - A.Y), AP(XY.X - A.X, XY.Y - A.Y);
		const double Area2 = FVector2d::CrossProduct(AB, AC);
		if (FMath::Abs(Area2) < UE_DOUBLE_SMALL_NUMBER) { continue; }
		const double V = FVector2d::CrossProduct(AP, AC) / Area2;
		const double W = FVector2d::CrossProduct(AB, AP) / Area2;
		const double U = 1. - V - W;
		if (FMath::Min3(U, V, W) >= -1.e-6) { return FMath::Max(Floor, float(U * A.Z + V * B.Z + W * C.Z)); }
	}
	return Floor;
}

#if WITH_EDITOR || WITH_DEV_AUTOMATION_TESTS
const UDynamicMeshComponent* UWSFWaterSurfaceComponent::GetDisplayBlock(FIntPoint Key) const
{
	const auto* Block = Blocks.Find(Key);
	return Block ? Block->Mesh.Get() : nullptr;
}
#endif
