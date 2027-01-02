// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFWaterBlockComponent.h"

#include "Components/BaseDynamicMeshSceneProxy.h"
#include "Engine/Engine.h"
#include "MaterialShared.h"
#include "Materials/MaterialRenderProxy.h"
#include "PrimitiveDrawingUtils.h"
#include "PrimitiveSceneProxy.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "Terrain/WSFWaterVertexFactory.h"
#include "Materials/MaterialInterface.h"
#include "SceneInterface.h"
#include "Terrain/WSFWaterSurfaceComponent.h"
#include "UDynamicMesh.h"
#include "VectorUtil.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFWaterBlockComponent)

namespace WSFWaterSurface
{
	/** GPU 水面代理只在拓扑变化时创建。全图水头和时钟由地图统一更新，不发送逐块属性通知。 */
	class FWaterGridProxy final : public FPrimitiveSceneProxy
	{
		FMaterialRelevance Relevance;
		FMaterialRenderProxy* Material;
		FMapRef Map;
		TSharedPtr<const FTopology, ESPMode::ThreadSafe> Grid;
		FVertexBuffer Points;
		FIndexBuffer Indices;
		FWSFWaterVertexFactory Factory;

	public:
		FWaterGridProxy(UWSFWaterBlockComponent& Component, const FFrame& Frame)
			: FPrimitiveSceneProxy(&Component)
			, Relevance(Component.GetMaterialRelevance(GetScene().GetShaderPlatform()))
			, Material(Component.GetMaterial(0)->GetRenderProxy())
			, Map(Frame.Map)
			, Grid(Frame.Grid)
			, Factory(GetScene().GetFeatureLevel())
		{
			EnableGPUSceneSupportFlags();
		}

		virtual SIZE_T GetTypeHash() const override
		{
			static uint8 Type;
			return reinterpret_cast<SIZE_T>(&Type);
		}
		virtual uint32 GetMemoryFootprint() const override { return uint32(sizeof(*this) + FPrimitiveSceneProxy::GetAllocatedSize()); }
		virtual bool CanBeOccluded() const override { return !Relevance.bDisableDepthTest; }

		virtual void CreateRenderThreadResources(FRHICommandListBase& Cmd) override
		{
			check(Grid->GridXY.Num() && Grid->Indices.Num());
			const uint32 Bytes = uint32(Grid->GridXY.Num() * sizeof(FVector2f));
			const auto VB = FRHIBufferCreateDesc::CreateVertex(TEXT("WSF.Water.Grid"), Bytes)
				.AddUsage(BUF_Static).SetInitialState(ERHIAccess::VertexOrIndexBuffer).SetInitActionInitializer();
			FRHIBufferInitializer Vertices = Cmd.CreateBufferInitializer(VB);
			Vertices.WriteData(Grid->GridXY.GetData(), Bytes);
			Points.InitResource(Cmd);
			Points.SetRHI(Vertices.Finalize());
			const auto IB = FRHIBufferCreateDesc::CreateIndex<uint32>(TEXT("WSF.Water.Indices"), Grid->Indices.Num())
				.AddUsage(BUF_Static).SetInitialState(ERHIAccess::VertexOrIndexBuffer).SetInitActionInitializer();
			FRHIBufferInitializer Triangles = Cmd.CreateBufferInitializer(IB);
			Triangles.WriteData(Grid->Indices.GetData(), Grid->Indices.Num() * sizeof(uint32));
			Indices.InitResource(Cmd);
			Indices.SetRHI(Triangles.Finalize());
			Factory.SetGrid(Points);
			Factory.InitResource(Cmd);
		}

		virtual void DestroyRenderThreadResources() override
		{
			Factory.ReleaseResource();
			Indices.ReleaseResource();
			Points.ReleaseResource();
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Result;
			Result.bDrawRelevance = IsShown(View);
			Result.bShadowRelevance = IsShadowCast(View);
			Result.bDynamicRelevance = true;
#if WITH_EDITOR
			Result.bEditorVisualizeLevelInstanceRelevance = IsEditingLevelInstanceChild();
			Result.bEditorStaticSelectionRelevance = IsSelected() || IsHovered();
#endif
			Result.bRenderInMainPass = ShouldRenderInMainPass();
			Result.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
			Result.bRenderCustomDepth = ShouldRenderCustomDepth();
			Result.bTranslucentSelfShadow = bCastVolumetricTranslucentShadow;
			Relevance.SetPrimitiveViewRelevance(Result);
			Result.bVelocityRelevance = DrawsVelocity() && Result.bOpaque && Result.bRenderInMainPass;
			return Result;
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& Family,
			uint32 Mask, FMeshElementCollector& Collector) const override
		{
			const auto& Params = GetParameters(Map);
			if (!Params.GetReference()) { return; }
			const bool bWire = AllowDebugViewmodes() && Family.EngineShowFlags.Wireframe && GEngine->WireframeMaterial;
			FMaterialRenderProxy* RenderMaterial = Material;
			if (bWire)
			{
				auto* Wire = new FColoredMaterialRenderProxy(GEngine->WireframeMaterial->GetRenderProxy(), FLinearColor(0, .6f, 1.f));
				Collector.RegisterOneFrameMaterialProxy(Wire);
				RenderMaterial = Wire;
			}
			for (int32 V = 0; V < Views.Num(); ++V)
			{
				if (!(Mask & (1u << V))) { continue; }
				FMeshBatch& Batch = Collector.AllocateMesh();
				Batch.VertexFactory = &Factory;
				Batch.MaterialRenderProxy = RenderMaterial;
				Batch.ReverseCulling = IsLocalToWorldDeterminantNegative();
				Batch.Type = PT_TriangleList;
				Batch.DepthPriorityGroup = SDPG_World;
				Batch.SegmentIndex = 0;
				Batch.bWireframe = bWire;
				Batch.bCanApplyViewModeOverrides = !bWire;
				auto& Element = Batch.Elements[0];
				Element.UserData = Params.GetReference();
				Element.IndexBuffer = &Indices;
				Element.FirstIndex = 0;
				Element.NumPrimitives = Grid->Indices.Num() / 3;
				Element.MinVertexIndex = 0;
				Element.MaxVertexIndex = Grid->GridXY.Num() - 1;
				Collector.AddMesh(V, Batch);
			}
		}
	};

	/**
	 * 沿用引擎动态网格的材质、线框、视口和缓冲生命周期。按块持有一个真正带索引的缓冲，
	 * 只让渲染线程写入，游戏线程不展开三角形、不等包围盒任务，也不直接修改在用缓冲。
	 */
	class FWaterProxy final : public FBaseDynamicMeshSceneProxy
	{
		FMaterialRelevance Relevance;
		FMeshRenderBufferSet* Buffer;
		FSnapshot Current;

		// UV0 沿用原水纹坐标。仅动态材质申请另外五组全精度 UV，同一代理的顶点布局始终不变。
		// 两端点间由顶点着色器用世界游戏时间求值，暂停或变速不必重传网格。
		static void FillHistory(FMeshRenderBufferSet& Target, const FFrame& Data)
		{
			auto& Vertices = Target.StaticMeshVertexBuffer;
			if (Vertices.GetNumTexCoords() == 1) { return; }
			const int32 Num = Data.Positions.Num();
			const bool bBlend = Data.BlendSeconds > 0.f;
			check(!bBlend || (Data.PreviousZ.Num() == Num && Data.PreviousNormals.Num() == Num && Data.PreviousColors.Num() == Num));
			for (int32 I = 0; I < Num; ++I)
			{
				// 使用旧高度减目标高度，材质到达端点后位移严格为零。旧法线的正 Z 可由 XY 重建。
				const FVector3f N = bBlend ? Data.PreviousNormals[I] : FVector3f::UpVector;
				const FColor C = bBlend ? Data.PreviousColors[I] : Data.Colors[I];
				const float Delta = bBlend ? Data.PreviousZ[I] - Data.Positions[I].Z : 0.f;
				Vertices.SetVertexUV(I, 1, FVector2f(Delta, Data.StartSeconds));
				Vertices.SetVertexUV(I, 2, FVector2f(N.X, N.Y));
				// 顶点色是线性打包的流向、深度与岸边权重，不能经过 sRGB 变换。
				Vertices.SetVertexUV(I, 3, FVector2f(C.R, C.G) / 255.f);
				Vertices.SetVertexUV(I, 4, FVector2f(C.B, C.A) / 255.f);
				// 缺 UV 的冰烟混合网格会重复最后一组 UV。仅接受时间为正且带格式标志的数据。
				Vertices.SetVertexUV(I, 5, FVector2f(Data.BlendSeconds, -4096.f));
				if (Vertices.GetNumTexCoords() > 6)
				{
					Vertices.SetVertexUV(I, 6, Data.IceLayer.IsEmpty() ? FVector2f::ZeroVector : Data.IceLayer[I]);
				}
			}
		}

		static void FillTangents(FMeshRenderBufferSet& Target, const FFrame& Data)
		{
			for (int32 I = 0; I < Data.Normals.Num(); ++I)
			{
				// 与动态网格 NoTangents 路径使用完全相同的正交基和高精度切线缓冲。
				FVector3f X, Y;
				UE::Geometry::VectorUtil::MakePerpVectors(Data.Normals[I], X, Y);
				Target.StaticMeshVertexBuffer.SetVertexTangents(I, X, Y, Data.Normals[I]);
			}
		}

	public:
		FWaterProxy(UWSFWaterBlockComponent& Component, FSnapshot InFrame)
			: FBaseDynamicMeshSceneProxy(&Component)
			, Relevance(Component.GetMaterialRelevance(GetScene().GetShaderPlatform()))
			, Buffer(AllocateNewRenderBufferSet())
			, Current(MoveTemp(InFrame))
		{
			Buffer->Material = GetMaterial(0);
			const bool bHistory = UWSFWaterSurfaceComponent::SupportsInterpolation(Buffer->Material);
			const bool bIce = UWSFWaterSurfaceComponent::SupportsIce(Buffer->Material);
			ENQUEUE_RENDER_COMMAND(WSFCreateWaterBlock)(
				[Target = Buffer, Data = Current, bHistory, bIce](FRHICommandListImmediate&)
				{
					const int32 N = Data->Positions.Num();
					Target->TriangleCount = Data->Grid->Indices.Num() / 3;
					Target->IndexBuffer.Indices = Data->Grid->Indices;
					Target->PositionVertexBuffer.Init(N);
					Target->StaticMeshVertexBuffer.Init(N, bIce ? 7 : bHistory ? 6 : 1);
					Target->ColorVertexBuffer.Init(N);
					for (int32 I = 0; I < N; ++I)
					{
						Target->PositionVertexBuffer.VertexPosition(I) = Data->Positions[I];
						Target->StaticMeshVertexBuffer.SetVertexUV(I, 0, Data->Grid->UVs[I]);
						Target->ColorVertexBuffer.VertexColor(I) = Data->Colors[I];
					}
					FillTangents(*Target, *Data);
					FillHistory(*Target, *Data);
					Target->Upload();
				});
		}

		virtual void GetActiveRenderBufferSets(TArray<FMeshRenderBufferSet*>& Out) const override { Out.Add(Buffer); }

		static SIZE_T TypeId()
		{
			static uint8 Tag;
			return reinterpret_cast<SIZE_T>(&Tag);
		}
		virtual SIZE_T GetTypeHash() const override { return TypeId(); }
		virtual uint32 GetMemoryFootprint() const override { return sizeof(*this) + FPrimitiveSceneProxy::GetAllocatedSize(); }
		virtual bool CanBeOccluded() const override { return !Relevance.bDisableDepthTest; }

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Result;
			Result.bDrawRelevance = IsShown(View);
			Result.bShadowRelevance = IsShadowCast(View);
			Result.bDynamicRelevance = true;
#if WITH_EDITOR
			Result.bEditorVisualizeLevelInstanceRelevance = IsEditingLevelInstanceChild();
			Result.bEditorStaticSelectionRelevance = IsSelected() || IsHovered();
#endif
			Result.bRenderInMainPass = ShouldRenderInMainPass();
			Result.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
			Result.bRenderCustomDepth = ShouldRenderCustomDepth();
			Result.bTranslucentSelfShadow = bCastVolumetricTranslucentShadow;
			Relevance.SetPrimitiveViewRelevance(Result);
			Result.bVelocityRelevance = DrawsVelocity() && Result.bOpaque && Result.bRenderInMainPass;
			return Result;
		}

		void Apply(FRHICommandListBase& Cmd, FSnapshot Next)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterBlockUpload);
			// 拓扑变化会换代理。旧代理销毁前收到的延迟通知不能写入尺寸或索引不同的缓冲。
			if (Next == Current || Next->Grid != Current->Grid) { return; }
			const bool bPosition = Next->Positions != Current->Positions;
			const bool bNormal = Next->Normals != Current->Normals;
			const bool bColor = Next->Colors != Current->Colors;
			const bool bHistory = Buffer->StaticMeshVertexBuffer.GetNumTexCoords() > 1
				&& (Next->BlendSeconds > 0.f || Current->BlendSeconds > 0.f || Next->IceLayer != Current->IceLayer);
			if (bPosition || bNormal || bColor || bHistory)
			{
				FScopeLock Lock(&Buffer->BuffersLock);
				if (bPosition)
				{
					FMemory::Memcpy(Buffer->PositionVertexBuffer.GetVertexData(), Next->Positions.GetData(),
						Next->Positions.Num() * sizeof(FVector3f));
				}
				if (bNormal) { FillTangents(*Buffer, *Next); }
				if (bHistory) { FillHistory(*Buffer, *Next); }
				if (bColor)
				{
					FMemory::Memcpy(Buffer->ColorVertexBuffer.GetVertexData(), Next->Colors.GetData(),
						Next->Colors.Num() * sizeof(FColor));
				}
				Buffer->TransferVertexUpdateToGPU(Cmd, bPosition, bNormal, bHistory, bColor);
			}
			Current = MoveTemp(Next);
		}
	};
}

bool UWSFWaterSurfaceComponent::SupportsIce(const UMaterialInterface* Material)
{
	static const FMaterialParameterInfo Parameter(TEXT("WSFIceStrength"));
	float Strength = 0.f;
	return Material && Material->GetScalarParameterValue(Parameter, Strength);
}

bool UWSFWaterSurfaceComponent::SupportsInterpolation(const UMaterialInterface* Material)
{
	static const FMaterialParameterInfo Parameter(TEXT("WSFWaterInterpolation"));
	float Enabled = 0.f;
	return Material && Material->GetScalarParameterValue(Parameter, Enabled) && Enabled > .5f;
}

void UWSFWaterBlockComponent::Publish(WSFWaterSurface::FSnapshot Next, bool bRebuild, EMeshRenderAttributeFlags Flags)
{
	check(IsInGameThread());
	if (Next && Frame && (Next->Map != Frame->Map || Next->Grid != Frame->Grid)) { bRebuild = true; }
	const bool bSame = Frame && Frame == Next;
	Frame = MoveTemp(Next);
	if (!Frame)
	{
		if (bRebuild) { NotifyMeshUpdated(); }
		else if (Flags != EMeshRenderAttributeFlags::None) { FastNotifyVertexAttributesUpdated(Flags); }
		return;
	}

	// 共享顶点代理不属于引擎私有的 FDynamicMeshSceneProxy，禁止走其专用强转路径。
	bProxyValid = false;
	if (bRebuild || LocalBounds.Min != Frame->Bounds.Min || LocalBounds.Max != Frame->Bounds.Max)
	{
		LocalBounds = Frame->Bounds;
		UpdateBounds();
		if (IsRenderStateCreated()) { MarkRenderTransformDirty(); }
	}
	if (bRebuild) { MarkRenderStateDirty(); }
	else if (!bSame && !Frame->Map) { MarkRenderDynamicDataDirty(); }
	if (Frame->Map) { return; }
	GetDynamicMesh()->PostRealtimeUpdate();
}

void UWSFWaterBlockComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	// 接管、重开及切换后端时立即释放游戏线程的引用。旧代理独立保活待绘制的地图，完成后自行释放。
	Frame.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

FPrimitiveSceneProxy* UWSFWaterBlockComponent::CreateSceneProxy()
{
	if (!Frame) { return Super::CreateSceneProxy(); }
	bProxyValid = false;
	if (Frame->Map) { return new WSFWaterSurface::FWaterGridProxy(*this, *Frame); }
	return new WSFWaterSurface::FWaterProxy(*this, Frame);
}

void UWSFWaterBlockComponent::SendRenderDynamicData_Concurrent()
{
	Super::SendRenderDynamicData_Concurrent();
	using namespace WSFWaterSurface;
	if (Frame && !Frame->Map && SceneProxy && SceneProxy->GetTypeHash() == FWaterProxy::TypeId())
	{
		// 与引擎的组件提交同步。只捕获不可变快照，代理释放命令排在已提交的数据之后。
		ENQUEUE_RENDER_COMMAND(WSFUpdateWaterBlock)(
			[Target = static_cast<FWaterProxy*>(SceneProxy), Data = Frame](FRHICommandListBase& Cmd)
			{
				Target->Apply(Cmd, Data);
			});
	}
}
