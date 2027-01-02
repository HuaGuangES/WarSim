// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainSceneProxy.h"

#include "Terrain/WSFTerrainGPU.h"
#include "Terrain/WSFTerrainRenderComponent.h"
#include "Terrain/WSFTerrainChunkGrid.h"
#include "Terrain/WSFTerrainVertexFactory.h"
#include "PackedNormal.h"
#include "Engine/Engine.h"
#include "LocalVertexFactory.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"
#include "PrimitiveDrawingUtils.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "SceneInterface.h"
#include "SceneView.h"
#if RHI_RAYTRACING
#include "RayTracingGeometry.h"
#include "RayTracingGeometryManagerInterface.h"
#include "RayTracingInstance.h"
#endif

namespace WSFTerrainRendering
{
	static constexpr ERHIAccess VertexRead = ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask;

	/** 同一尺寸一份索引缓冲。所有合法的 LOD 和边掩码都在其中，切换时只选范围。 */
	struct FSharedGrid final
	{
		FIndexBuffer Indices;
		WSFTerrainMetrics::FAllocation Memory;
		uint32 TriangleCount = 0;

		~FSharedGrid() { Indices.ReleaseResource(); }

		template<typename T>
		void InitIndices(FRHICommandListBase& Cmd, const TArray<T>& Values)
		{
			const auto Desc = FRHIBufferCreateDesc::CreateIndex<T>(TEXT("WSF.Terrain.Indices"), Values.Num())
				.AddUsage(EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource)
				.SetInitialState(VertexRead).SetInitActionInitializer();
			FRHIBufferInitializer Upload = Cmd.CreateBufferInitializer(Desc);
			Upload.WriteData(Values.GetData(), Values.Num() * sizeof(T));
			Indices.InitResource(Cmd);
			Indices.SetRHI(Upload.Finalize());
			TriangleCount = uint32(Values.Num() / 3);
			Memory.SetIndices(uint64(Values.Num()) * sizeof(T));
		}
	};

	/** 共享 VB 的每个元素只含 X/Y 半格刻度及扇心标记。高度、颜色、法线均不在流中。 */
	struct FGridCache final
	{
		FVertexBuffer Points;
		WSFTerrainMetrics::FAllocation Memory;
		FWSFTerrainVertexFactory Factory;
		TMap<FIntPoint, TWeakPtr<FSharedGrid>> Grids;
#if RHI_RAYTRACING
		TMap<FIntPoint, TSharedPtr<FSharedGrid>> RayGrids;
#endif
		FGridCache(FRHICommandListBase& Cmd, ERHIFeatureLevel::Type Level) : Factory(Level)
		{
			const TArray<FVector3f> Vertices = WSFTerrainChunkGrid::MakeVertices();
			const uint32 Bytes = uint32(Vertices.Num() * sizeof(FVector3f));
			const auto Desc = FRHIBufferCreateDesc::CreateVertex(TEXT("WSF.Terrain.SharedVertices"), Bytes)
				.AddUsage(EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource)
				.SetInitialState(VertexRead).SetInitActionInitializer();
			FRHIBufferInitializer Upload = Cmd.CreateBufferInitializer(Desc);
			Upload.WriteData(Vertices.GetData(), Bytes);
			Points.InitResource(Cmd);
			Points.SetRHI(Upload.Finalize());
			Memory.SetVertices(Bytes);
			Factory.SetGrid(Points);
			Factory.InitResource(Cmd);
		}

		~FGridCache()
		{
			Factory.ReleaseResource();
			Points.ReleaseResource();
		}

		static TSharedPtr<FGridCache> Acquire(FRHICommandListBase& Cmd, ERHIFeatureLevel::Type Level)
		{
			check(IsInRenderingThread());
			static TWeakPtr<FGridCache> Current[ERHIFeatureLevel::Num];
			auto Cache = Current[Level].Pin();
			if (!Cache)
			{
				Cache = MakeShared<FGridCache>(Cmd, Level);
				Current[Level] = Cache;
			}
			return Cache;
		}

		TSharedPtr<FSharedGrid> Get(FRHICommandListBase& Cmd, const FWSFTerrainGrid& Layout)
		{
			auto& Weak = Grids.FindOrAdd(Layout.Size);
			auto Buffer = Weak.Pin();
			if (!Buffer)
			{
				Buffer = MakeShared<FSharedGrid>();
				Buffer->InitIndices(Cmd, Layout.Family->Indices);
				Weak = Buffer;
			}
			return Buffer;
		}

#if RHI_RAYTRACING
		TSharedPtr<FSharedGrid> GetRayGrid(FRHICommandListBase& Cmd, FIntPoint Size)
		{
			check(IsInRenderingThread());
			if (auto* Existing = RayGrids.Find(Size)) { return *Existing; }
			TArray<uint32> Values;
			Values.Reserve((Size.X - 1) * (Size.Y - 1) * 6);
			for (int32 Y = 0; Y + 1 < Size.Y; ++Y)
			{
				for (int32 X = 0; X + 1 < Size.X; ++X)
				{
					const uint32 A = Y * Size.X + X, B = A + Size.X;
					Values.Append({ A, B, B + 1u, A, B + 1u, A + 1u });
				}
			}
			auto Buffer = MakeShared<FSharedGrid>();
			Buffer->InitIndices(Cmd, Values);
			RayGrids.Add(Size, Buffer);
			return Buffer;
		}
#endif
	};

#if RHI_RAYTRACING
	/** 固定间距的光追网格只在高度改变时更新。切线与颜色保留原生材质命中着色的格式。 */
	struct FTangent
	{
		FPackedNormal X, Z;
		explicit FTangent(const FVector3f& Normal)
		{
			X = FVector3f(Normal.Z, 0, -Normal.X).GetSafeNormal(UE_SMALL_NUMBER, FVector3f(1, 0, 0));
			Z = FVector4f(Normal, 1.f);
		}
	};

	struct FRayStreams final
	{
		FVertexBufferWithSRV Position, Tangents, UVs, Colors;
		FLocalVertexFactory Factory;
		WSFTerrainMetrics::FAllocation Memory;
		int32 Count = 0;

		explicit FRayStreams(ERHIFeatureLevel::Type Level) : Factory(Level, "WSFTerrain") {}
		~FRayStreams() { Release(); }

		void Release()
		{
			if (!Count) { return; }
			Factory.ReleaseResource();
			Position.ReleaseResource();
			Tangents.ReleaseResource();
			UVs.ReleaseResource();
			Colors.ReleaseResource();
			Count = 0;
			Memory.SetRay(0);
		}

		static void InitBuffer(FRHICommandListBase& Cmd, FVertexBufferWithSRV& Buffer,
			const TCHAR* Name, uint32 Bytes, EPixelFormat Format)
		{
			const auto Flags = EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource;
			const auto Desc = FRHIBufferCreateDesc::CreateVertex(Name, Bytes).AddUsage(Flags).SetInitialState(VertexRead);
			Buffer.InitResource(Cmd);
			Buffer.SetRHI(Cmd.CreateBuffer(Desc));
			Buffer.ShaderResourceViewRHI = Cmd.CreateShaderResourceView(Buffer.GetRHI(),
				FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(Format));
		}

		void Init(FRHICommandListBase& Cmd, int32 Needed)
		{
			check(!Count);
			Count = Needed;
			Memory.SetRay(uint64(Count) * (sizeof(FVector3f) + sizeof(FTangent) + sizeof(FVector2f) + sizeof(FColor)));
			InitBuffer(Cmd, Position, TEXT("WSF.Terrain.Position"), Count * sizeof(FVector3f), PF_R32_FLOAT);
			InitBuffer(Cmd, Tangents, TEXT("WSF.Terrain.Tangents"), Count * sizeof(FTangent), PF_R8G8B8A8_SNORM);
			InitBuffer(Cmd, UVs, TEXT("WSF.Terrain.UV"), Count * sizeof(FVector2f), PF_G32R32F);
			InitBuffer(Cmd, Colors, TEXT("WSF.Terrain.Colors"), Count * sizeof(FColor), PF_R8G8B8A8);

			FLocalVertexFactory::FDataType Data;
			Data.PositionComponent = FVertexStreamComponent(&Position, 0, sizeof(FVector3f), VET_Float3);
			Data.PositionComponentSRV = Position.ShaderResourceViewRHI;
			constexpr auto Fetch = EVertexStreamUsage::ManualFetch;
			Data.TangentsSRV = Tangents.ShaderResourceViewRHI;
			Data.TangentBasisComponents[0] = FVertexStreamComponent(&Tangents, 0, sizeof(FTangent), VET_PackedNormal, Fetch);
			Data.TangentBasisComponents[1] = FVertexStreamComponent(&Tangents, sizeof(FPackedNormal), sizeof(FTangent), VET_PackedNormal, Fetch);
			Data.TextureCoordinatesSRV = UVs.ShaderResourceViewRHI;
			Data.TextureCoordinates.Add(FVertexStreamComponent(&UVs, 0, sizeof(FVector2f), VET_Float2, Fetch));
			Data.NumTexCoords = 1;
			Data.ColorComponent = FVertexStreamComponent(&Colors, 0, sizeof(FColor), VET_Color, Fetch);
			Data.ColorComponentsSRV = Colors.ShaderResourceViewRHI;
			Data.ColorIndexMask = ~0u;
			Factory.SetData(Cmd, Data);
			Factory.InitResource(Cmd);
		}

		template<typename T>
		void Upload(FRHICommandListBase& Cmd, const FVertexBuffer& Buffer, const TArray<T>& Values)
		{
			check(Values.Num() == Count);
			const uint32 Size = uint32(Count * sizeof(T));
			void* Dest = Cmd.LockBuffer(Buffer.GetRHI(), 0, Size, RLM_WriteOnly);
			FMemory::Memcpy(Dest, Values.GetData(), Size);
			Cmd.UnlockBuffer(Buffer.GetRHI());
		}
	};
#endif

	/** 代理生命周期与分块一致。换档只更新索引区间、统一参数和包围盒。 */
	class FProxy final : public FPrimitiveSceneProxy
	{
	public:
		FProxy(UWSFTerrainRenderComponent& Component, FSnapshot InSnapshot)
			: FPrimitiveSceneProxy(&Component)
			, Relevance(Component.GetMaterialRelevance(GetScene().GetShaderPlatform()))
			, Snapshot(MoveTemp(InSnapshot))
#if RHI_RAYTRACING
			, bRayEnabled(IsRayTracingEnabled() && Snapshot->RayGrid.IsValid())
			, Ray(GetScene().GetFeatureLevel())
#endif
		{
			// 光栅和光追工厂都读取代理原有的 GPUScene 记录，不为每块、每个视图再注册同值的动态数据。
			EnableGPUSceneSupportFlags();
			UMaterialInterface* Material = Component.GetMaterial(0);
			if (!Material) { Material = UMaterial::GetDefaultMaterial(MD_Surface); }
			RenderMaterial = Material->GetRenderProxy();
		}

		virtual SIZE_T GetTypeHash() const override
		{
			static uint8 Type;
			return reinterpret_cast<SIZE_T>(&Type);
		}

		virtual uint32 GetMemoryFootprint() const override
		{
			return uint32(sizeof(*this) + FPrimitiveSceneProxy::GetAllocatedSize());
		}

		virtual void CreateRenderThreadResources(FRHICommandListBase& Cmd) override
		{
			Cache = FGridCache::Acquire(Cmd, GetScene().GetFeatureLevel());
			Apply(Cmd, MoveTemp(Snapshot));
		}

		virtual void DestroyRenderThreadResources() override
		{
			check(IsInRenderingThread());
#if RHI_RAYTRACING
			RayGeometry.ReleaseResource();
			Ray.Release();
			RayGrid.Reset();
#endif
			Parameters.SafeRelease();
			BoundHistory = nullptr;
			Grid.Reset();
			Cache.Reset();
		}

		void Apply(FRHICommandListBase& Cmd, FSnapshot Next)
		{
			if (Next == Snapshot) { return; }
			WSFTerrainMetrics::FScope Timing(WSFTerrainMetrics::EWork::Apply);
			const auto& Packet = *Next;
			if (!Grid || !Snapshot || Snapshot->Grid->Size != Packet.Grid->Size)
			{
				Grid = Cache->Get(Cmd, *Packet.Grid);
			}
			// 同帧内复位再启动可能合并成一次提交，时间窗完全相同也须改绑新的历史纹理。
			const FRHITexture* History = Packet.SoilBlend.Y > 0.f ? Packet.Height->PreviousColors.GetReference() : nullptr;
			if (!Snapshot || Snapshot->Grid != Packet.Grid || Snapshot->Height != Packet.Height || Snapshot->SoilBlend != Packet.SoilBlend
				|| BoundHistory != History
				|| Snapshot->Morph != Packet.Morph || Snapshot->EdgeMorph != Packet.EdgeMorph
				|| Snapshot->bPreviewLight != Packet.bPreviewLight || Snapshot->Start != Packet.Start
				|| Snapshot->CellSize != Packet.CellSize || Snapshot->Origin != Packet.Origin)
			{
				FWSFTerrainVFParameters Params{};
				WSFTerrainGPU::Bind(Packet, Params);
				Parameters = TUniformBufferRef<FWSFTerrainVFParameters>::CreateUniformBufferImmediate(Params, UniformBuffer_MultiFrame);
				BoundHistory = History;
			}
#if RHI_RAYTRACING
			if (bRayEnabled && IsRayTracingEnabled() && Packet.RayGrid)
			{
				if (!RayGrid || !Snapshot || Snapshot->RayGrid != Packet.RayGrid)
				{
					UpdateRay(Cmd, *Packet.RayGrid, Packet.RayColors.Get());
				}
				else if (Packet.RayColors && Snapshot->RayColors != Packet.RayColors)
				{
					// 权重和地表颜色只影响命中着色，固定网格的几何与加速结构保持不变。
					Ray.Upload(Cmd, Ray.Colors, *Packet.RayColors);
				}
			}
#endif
			Snapshot = MoveTemp(Next);
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Result;
			Result.bDrawRelevance = IsShown(View);
			Result.bShadowRelevance = IsShadowCast(View);
			Result.bDynamicRelevance = true;
			Result.bRenderInMainPass = ShouldRenderInMainPass();
			Result.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
			Result.bRenderCustomDepth = ShouldRenderCustomDepth();
			Result.bTranslucentSelfShadow = bCastVolumetricTranslucentShadow;
			Relevance.SetPrimitiveViewRelevance(Result);
			Result.bVelocityRelevance = DrawsVelocity() && Result.bOpaque && Result.bRenderInMainPass;
			return Result;
		}

		virtual bool CanBeOccluded() const override { return !Relevance.bDisableDepthTest; }

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& Family,
			uint32 Mask, FMeshElementCollector& Collector) const override
		{
			if (!Grid) { return; }
			WSFTerrainMetrics::FScope Timing(WSFTerrainMetrics::EWork::Gather);
			const bool bWire = AllowDebugViewmodes() && Family.EngineShowFlags.Wireframe && GEngine->WireframeMaterial;
			FMaterialRenderProxy* Material = RenderMaterial;
			if (bWire)
			{
				auto* Wire = new FColoredMaterialRenderProxy(GEngine->WireframeMaterial->GetRenderProxy(), FLinearColor(0, .6f, 1.f));
				Collector.RegisterOneFrameMaterialProxy(Wire);
				Material = Wire;
			}
			for (int32 V = 0; V < Views.Num(); ++V)
			{
				if (!(Mask & (1u << V))) { continue; }
				FMeshBatch& Batch = Collector.AllocateMesh();
				const auto& Layout = *Snapshot->Grid;
				SetupBatch(Batch, Cache->Factory, Grid->Indices, Layout.FirstIndex,
					Layout.NumIndices / 3, FWSFTerrainGrid::MasterCount);
				Batch.Elements[0].UserData = Parameters.GetReference();
				Batch.MaterialRenderProxy = Material;
				Batch.bWireframe = bWire;
				Batch.bCanApplyViewModeOverrides = !bWire;
				Collector.AddMesh(V, Batch);
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
				RenderBounds(Collector.GetPDI(V), Family.EngineShowFlags, GetBounds(), IsSelected());
#endif
			}
		}

#if RHI_RAYTRACING
		virtual bool IsRayTracingRelevant() const override { return bRayEnabled; }
		virtual bool HasRayTracingRepresentation() const override { return bRayEnabled; }

		virtual void GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector) override
		{
			const uint32 Mask = Collector.GetVisibilityMap();
			if (!Mask || !RayGrid || !RayGeometry.IsValid()) { return; }
			// 有效的几何也可能因显存压力被逐出。显式登记引用请求回驻，避免把不可用的实例交给渲染器。
			if (RayGeometry.IsEvicted())
			{
				Collector.AddReferencedGeometry(RayGeometry.GetGeometryHandle());
				return;
			}
			if (RayGeometry.HasPendingBuildRequest())
			{
				RayGeometry.BoostBuildPriority();
				return;
			}
			FRayTracingInstance Instance;
			Instance.Geometry = &RayGeometry;
			Instance.InstanceTransforms.Add(GetLocalToWorld());
			FMeshBatch Batch;
			SetupBatch(Batch, Ray.Factory, RayGrid->Indices, 0, RayGrid->TriangleCount, Ray.Count);
			const auto Views = Collector.GetViews();
			Batch.CastRayTracedShadow = IsShadowCast(Views[FMath::CountTrailingZeros(Mask)]);
			Instance.Materials.Add(Batch);
			for (int32 V = 0; V < Views.Num(); ++V)
			{
				if (Mask & (1u << V)) { Collector.AddRayTracingInstance(V, Instance); }
			}
		}
#endif

	private:
		void SetupBatch(FMeshBatch& Batch, const FVertexFactory& Factory,
			const FIndexBuffer& Indices, uint32 FirstIndex, uint32 Triangles, int32 Count) const
		{
			Batch.VertexFactory = &Factory;
			Batch.MaterialRenderProxy = RenderMaterial;
			Batch.ReverseCulling = IsLocalToWorldDeterminantNegative();
			Batch.Type = PT_TriangleList;
			Batch.DepthPriorityGroup = SDPG_World;
			Batch.SegmentIndex = 0;
			auto& Element = Batch.Elements[0];
			Element.IndexBuffer = &Indices;
			Element.FirstIndex = FirstIndex;
			Element.NumPrimitives = Triangles;
			Element.MinVertexIndex = 0;
			Element.MaxVertexIndex = Count - 1;
		}

		FMaterialRelevance Relevance;
		FMaterialRenderProxy* RenderMaterial = nullptr;
		FSnapshot Snapshot;
		TSharedPtr<FGridCache> Cache;
		TSharedPtr<FSharedGrid> Grid;
		TUniformBufferRef<FWSFTerrainVFParameters> Parameters;
		const FRHITexture* BoundHistory = nullptr; // 只比较资源身份，引用由统一缓冲持有。

#if RHI_RAYTRACING
		/** 仅真实高程变化会换掉光追快照。光追和光栅几何分别持有顶点、索引和材质输入。 */
		void UpdateRay(FRHICommandListBase& Cmd, const FWSFTerrainRayGrid& Data, const TArray<FColor>* OverrideColors)
		{
			check(Data.Size.X * Data.Size.Y == Data.Positions.Num());
			WSFTerrainMetrics::FScope Timing(WSFTerrainMetrics::EWork::Ray);
			const bool bFirst = !RayGrid;
			if (bFirst)
			{
				RayGrid = Cache->GetRayGrid(Cmd, Data.Size);
				Ray.Init(Cmd, Data.Positions.Num());
				Ray.Upload(Cmd, Ray.UVs, Data.UVs);
			}
			Ray.Upload(Cmd, Ray.Position, Data.Positions);
			Ray.Upload(Cmd, Ray.Colors, OverrideColors ? *OverrideColors : Data.Colors);
			TArray<FTangent> Tangents;
			Tangents.Reserve(Data.Normals.Num());
			for (const FVector3f& N : Data.Normals) { Tangents.Emplace(N); }
			Ray.Upload(Cmd, Ray.Tangents, Tangents);

			// 同一尺寸的分块沿用顶点地址与 BLAS。已有排队请求会读到最新位置。
			// 已被逐出的资源在重新驻留时由引擎用现有顶点重建。
			if (!bFirst)
			{
				if (RayGeometry.IsValid() && !RayGeometry.IsEvicted() && !RayGeometry.HasPendingBuildRequest())
				{
					GRayTracingGeometryManager->RequestBuildAccelerationStructure(&RayGeometry,
						ERTAccelerationStructureBuildPriority::Normal, EAccelerationStructureBuildMode::Update);
				}
				return;
			}

			FRayTracingGeometryInitializer Init;
			Init.IndexBuffer = RayGrid->Indices.GetRHI();
			Init.IndexBufferStride = sizeof(uint32);
			Init.TotalPrimitiveCount = RayGrid->TriangleCount;
			Init.GeometryType = RTGT_Triangles;
			Init.bFastBuild = true;
			Init.bAllowUpdate = true;
			FRayTracingGeometrySegment Segment;
			Segment.VertexBuffer = Ray.Position.GetRHI();
			Segment.MaxVertices = Ray.Count;
			Segment.NumPrimitives = RayGrid->TriangleCount;
			Init.Segments.Add(Segment);
			RayGeometry.SetInitializer(MoveTemp(Init));
			RayGeometry.InitResource(Cmd);
		}

		const bool bRayEnabled;
		FRayStreams Ray;
		TSharedPtr<FSharedGrid> RayGrid;
		FRayTracingGeometry RayGeometry;
#endif
	};

	FPrimitiveSceneProxy* Create(UWSFTerrainRenderComponent& Component, FSnapshot Snapshot)
	{
		return new FProxy(Component, MoveTemp(Snapshot));
	}

	void Submit(FPrimitiveSceneProxy* Proxy, FSnapshot Snapshot)
	{
		// 该命令在组件发送动态数据时入队。UE 的代理销毁命令串行排在此前已提交的数据之后。
		ENQUEUE_RENDER_COMMAND(WSFUpdateTerrainTile)(
			[Terrain = static_cast<FProxy*>(Proxy), Next = MoveTemp(Snapshot)](FRHICommandListBase& Cmd) mutable
			{
				Terrain->Apply(Cmd, MoveTemp(Next));
			});
	}
}
