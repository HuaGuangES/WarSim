// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFWaterGPU.h"

#include "BattleField/WSFBattleField25D.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIResourceUtils.h"
#include "ShaderParameterStruct.h"
#include "Terrain/WSFBattleTerrainChanges.h"
#include "Terrain/WSFWaterSurfaceComponent.h"
#include "Terrain/WSFWaterSource.h"
#include "Terrain/WSFWaterVertexFactory.h"

/** 一个计算组读取一块格心，水深和地床为独立的 R32 输入。一个线程独占本格的目标与过渡起点。 */
class FWSFWaterUpdateCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FWSFWaterUpdateCS);
	SHADER_USE_PARAMETER_STRUCT(FWSFWaterUpdateCS, FGlobalShader);

	static constexpr int32 Side = WSFWaterSurface::PageSide;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FIntPoint, WaterSize)
		SHADER_PARAMETER(uint32, WaterColumns)
		SHADER_PARAMETER(uint32, WaterEndpoints)
		SHADER_PARAMETER(float, WaterCellSize)
		SHADER_PARAMETER(float, WaterThreshold)
		SHADER_PARAMETER(float, WaterPreviousAlpha)
		SHADER_PARAMETER_TEXTURE(Texture2D, WaterBed)
		SHADER_PARAMETER_TEXTURE(Texture2D, WaterDepth)
		SHADER_PARAMETER_SRV(StructuredBuffer<uint>, WaterTiles)
		SHADER_PARAMETER_SRV(StructuredBuffer<uint>, WaterPages)
		SHADER_PARAMETER_UAV(RWStructuredBuffer<uint4>, WaterOutput)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& Environment)
	{
		FGlobalShader::ModifyCompilationEnvironment(Parameters, Environment);
		Environment.SetDefine(TEXT("WSF_WATER_SIDE"), Side);
	}
};

IMPLEMENT_GLOBAL_SHADER(FWSFWaterUpdateCS, "/Plugin/WarSimFramework/Private/WSFWaterUpdate.usf", "UpdateWaterCS", SF_Compute);

namespace WSFWaterSurface
{
	static TAutoConsoleVariable<int32> CVarGPU(TEXT("wsf.Water.GPU"), 1,
		TEXT("纯液态水面显示后端。0 使用 CPU 顶点流，1 在支持的动态水材质上使用 GPU。下一次水面提交时生效。"));

	static bool SupportedSize(FIntPoint Size)
	{
		if (Size.GetMin() <= 0 || Size.GetMax() > int32(GetMax2DTextureDimension())) { return false; }
		// 结构化缓冲使用 32 位字节数。即使地图通过纹理尺寸检查，所有线程组也须能在 X 方向一次提交。
		const FIntPoint Grid = PageGrid(Size);
		const int64 Groups = int64(Grid.X) * Grid.Y;
		return Groups * PageSide * PageSide <= MAX_uint32 / (2 * sizeof(FUintVector4))
			&& Groups <= GRHIMaxDispatchThreadGroupsPerDimension.X;
	}

	bool UseGPU(const UMaterialInterface* Material, FIntPoint Size)
	{
		return CVarGPU.GetValueOnGameThread() != 0 && GIsRHIInitialized && !GUsingNullRHI && FApp::CanEverRender()
			&& GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5 && GPixelFormats[PF_R32_FLOAT].Supported
			&& SupportedSize(Size)
			&& UWSFWaterSurfaceComponent::SupportsInterpolation(Material)
			&& Material->GetShadingModels().HasShadingModel(MSM_SingleLayerWater);
	}

	struct FMap
	{
		// 游戏线程独占。变化区域向四面扩一格后按线程组去重，旧过渡也要在下一次提交收尾。
		FIntPoint Size;
		FVector2f Origin;
		float CellSize;
		FVector2f Clock = FVector2f::ZeroVector;
		TBitArray<> Pending;
		TBitArray<> Resident;
		// 页表按地图页号索引，值为池中的物理页号。新旧地图不会共享可写缓冲。
		TArray<uint32> Slots;
		int32 Capacity = 0;
		int32 Endpoints = 0;
		bool bHasIce = false;

		// 渲染线程独占。所有液态水块读取同一份端点，岸线扩散到新块时已有完整的旧岸高。
		FTextureRHIRef Bed;
		FTextureRHIRef Depth;
		FTextureRHIRef IceLayer;
		FBufferRHIRef Pages;
		FShaderResourceViewRHIRef PageSRV;
		FBufferRHIRef Points;
		FShaderResourceViewRHIRef SRV;
		FUnorderedAccessViewRHIRef UAV;
		TUniformBufferRef<FWSFWaterVFParameters> Parameters;
	};

	static constexpr int32 CellsPerPage = PageSide * PageSide;
	static constexpr uint32 MissingPage = MAX_uint32;
	// 页号由派发上限保证小于 2^31。最高位通知计算着色器，换入的槽位不可借用上个租户的历史。
	static constexpr uint32 NewPage = 0x80000000u;

	FMapStats GetMapStats(const FMapRef& Map)
	{
		if (!Map) { return {}; }
		const int64 Inputs = int64(Map->Size.X) * Map->Size.Y * (2 * sizeof(float) + (Map->bHasIce ? 1 : 0));
		const int64 Pool = int64(Map->Capacity) * CellsPerPage * Map->Endpoints * sizeof(FUintVector4);
		return { Inputs + Pool + int64(Map->Slots.Num() * sizeof(uint32)), Map->Resident.CountSetBits(),
			Map->Capacity, Map->Endpoints };
	}

	struct FPageCopy
	{
		int32 From;
		int32 To;
		int32 Count;
	};

	/** 仅页归属变化时更新页表。保留页地址在扩容时不变，缩容将存活页按原物理顺序紧排，
	 * 使大部分历史可以整段复制。页表和迁移清单作为本次渲染命令的值传递。
	 */
	struct FPoolUpdate
	{
		TArray<uint32> Slots;
		TArray<FPageCopy> Copies;
		int32 NewCapacity = 0;

		void Plan(FMap& Map, const TBitArray<>& Required)
		{
			const int32 Count = Required.CountSetBits();
			check(Count > 0);
			// 窄水沟按小批次增长。大水面每批最多多留 63 页，退水超过三分之一再收缩，避免反复创建资源。
			const int32 Wanted = FMath::Min(Required.Num(), Count <= 64
				? int32(FMath::RoundUpToPowerOfTwo(uint32(Count))) : int32(Align(Count, 64)));
			if (Wanted > Map.Capacity || Wanted * 3 <= Map.Capacity * 2)
			{
				NewCapacity = Wanted;
			}
			if (NewCapacity && NewCapacity < Map.Capacity)
			{
				TArray<int32> Owner;
				Owner.Init(INDEX_NONE, Map.Capacity);
				for (TConstSetBitIterator<> It(Map.Resident); It; ++It)
				{
					if (Required[It.GetIndex()]) { Owner[Map.Slots[It.GetIndex()]] = It.GetIndex(); }
				}
				int32 Packed = 0;
				for (int32 Src = 0; Src < Owner.Num(); ++Src)
				{
					if (Owner[Src] == INDEX_NONE) { continue; }
					if (Copies.Num() && Copies.Last().From + Copies.Last().Count == Src) { ++Copies.Last().Count; }
					else { Copies.Add({ Src, Packed, 1 }); }
					Map.Slots[Owner[Src]] = uint32(Packed++);
				}
			}
			else if (NewCapacity && Map.Capacity)
			{
				Copies.Add({ 0, 0, Map.Capacity });
			}
			if (NewCapacity) { Map.Capacity = NewCapacity; }
			TBitArray<> Used(false, Map.Capacity);
			for (TConstSetBitIterator<> It(Map.Resident); It; ++It)
			{
				const int32 Id = It.GetIndex();
				if (Required[Id]) { Used[Map.Slots[Id]] = true; }
				else { Map.Slots[Id] = MissingPage; }
			}
			int32 NextSlot = 0;
			for (TConstSetBitIterator<> It(Required); It; ++It)
			{
				const int32 Id = It.GetIndex();
				if (Map.Resident[Id]) { continue; }
				while (Used[NextSlot]) { ++NextSlot; }
				Map.Slots[Id] = uint32(NextSlot++);
			}
			Slots = Map.Slots;
		}
	};

	const TUniformBufferRef<FWSFWaterVFParameters>& GetParameters(const FMapRef& Map)
	{
		return Map->Parameters;
	}

	/** 一份按提交顺序拼接的紧凑行数据。渲染命令持有自己的副本，绝不借用仿真数组。 */
	template<typename T>
	struct TUpload
	{
		TArray<FIntRect> Areas;
		TArray<T> Values;

		void Write(FRHICommandListImmediate& Cmd, const FTextureRHIRef& Texture) const
		{
			int32 Offset = 0;
			for (const auto& Rect : Areas)
			{
				const FUpdateTextureRegion2D Region(Rect.Min.X, Rect.Min.Y, 0, 0, Rect.Width(), Rect.Height());
				Cmd.UpdateTexture2D(Texture, 0, Region, Rect.Width() * sizeof(T),
					reinterpret_cast<const uint8*>(Values.GetData() + Offset));
				Offset += Rect.Width() * Rect.Height();
			}
		}
	};
	using FUpload = TUpload<float>;

	static void BindParameters(FMap& Data, FVector2f Clock)
	{
		FWSFWaterVFParameters Params;
		Params.GridSize = Data.Size;
		Params.MapOrigin = Data.Origin;
		Params.CellSize = Data.CellSize;
		Params.Blend = Clock;
		Params.PageColumns = PageGrid(Data.Size).X;
		Params.Endpoints = Data.Endpoints;
		Params.Bed = Data.Bed;
		Params.HasIce = Data.IceLayer ? 1u : 0u;
		// 无冰时绑定已有的单通道地床纹理作为合法占位，着色器会跳过读取。
		Params.IceLayer = Data.IceLayer ? Data.IceLayer.GetReference() : Data.Bed.GetReference();
		Params.Pages = Data.PageSRV;
		Params.Points = Data.SRV;
		Data.Parameters = TUniformBufferRef<FWSFWaterVFParameters>::CreateUniformBufferImmediate(Params, UniformBuffer_MultiFrame);
	}

	int64 UpdateIceMap(const FMapRef& Map, const FSource& Source, TConstArrayView<FIntRect> Rects, bool bHasIce)
	{
		check(IsInGameThread());
		if (!Map || (Map->bHasIce == bHasIce && (!bHasIce || Rects.IsEmpty()))) { return 0; }
		TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterIceUpload);
		const bool bCreate = bHasIce && !Map->bHasIce;
		Map->bHasIce = bHasIce;
		TUpload<uint8> Upload;
		if (bHasIce)
		{
			const FIntRect Full(FIntPoint::ZeroValue, Map->Size);
			if (bCreate) { Rects = TConstArrayView<FIntRect>(&Full, 1); }
			for (FIntRect Area : Rects)
			{
				Area.Clip(Full);
				if (Area.IsEmpty()) { continue; }
				Upload.Areas.Add(Area);
				int32 Offset = Upload.Values.AddUninitialized(Area.Area());
				for (int32 Y = Area.Min.Y; Y < Area.Max.Y; ++Y)
				{
					const int32 Row = Y * Map->Size.X;
					for (int32 X = Area.Min.X; X < Area.Max.X; ++X) { Upload.Values[Offset++] = Source.IceByte(Row + X); }
				}
			}
		}
		const int64 Bytes = Upload.Values.Num();
		ENQUEUE_RENDER_COMMAND(WSFUploadWaterIce)([Resource = Map, Ice = MoveTemp(Upload), Clock = Map->Clock,
			bCreate, bHasIce](FRHICommandListImmediate& Cmd)
		{
			auto& Data = *Resource;
			if (bCreate)
			{
				Data.IceLayer = Cmd.CreateTexture(FRHITextureCreateDesc::Create2D(TEXT("WSF.Water.Ice"), Data.Size, PF_G8)
					.SetFlags(ETextureCreateFlags::ShaderResource).SetInitialState(ERHIAccess::SRVMask));
			}
			if (bHasIce) { Ice.Write(Cmd, Data.IceLayer); }
			else { Data.IceLayer.SafeRelease(); }
			if (bCreate || !bHasIce) { BindParameters(Data, Clock); }
		});
		return Bytes;
	}

	static void AllocateInputs(FRHICommandListImmediate& Cmd, FMap& Map)
	{
		auto Input = [&](const TCHAR* Name)
		{
			return Cmd.CreateTexture(FRHITextureCreateDesc::Create2D(Name, Map.Size, PF_R32_FLOAT)
				.SetFlags(ETextureCreateFlags::ShaderResource).SetInitialState(ERHIAccess::SRVMask));
		};
		Map.Bed = Input(TEXT("WSF.Water.Bed"));
		Map.Depth = Input(TEXT("WSF.Water.Depth"));
	}

	static void UpdatePool(FRHICommandListImmediate& Cmd, FMap& Map, const FPoolUpdate& Update)
	{
		if (Update.Slots.IsEmpty()) { return; }
		Map.Pages = UE::RHIResourceUtils::CreateBufferFromArray<uint32>(Cmd, TEXT("WSF.Water.Pages"),
			BUF_Static | BUF_StructuredBuffer | BUF_ShaderResource, ERHIAccess::SRVMask, TConstArrayView<uint32>(Update.Slots));
		Map.PageSRV = Cmd.CreateShaderResourceView(Map.Pages, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Map.Pages));
		if (!Update.NewCapacity) { return; }
		const uint32 Count = uint32(Update.NewCapacity * CellsPerPage * Map.Endpoints);
		const auto Desc = FRHIBufferCreateDesc::CreateStructured<FUintVector4>(TEXT("WSF.Water.Points"), Count)
			.AddUsage(BUF_Static | BUF_UnorderedAccess | BUF_ShaderResource | BUF_SourceCopy)
			.SetInitialState(Update.Copies.IsEmpty() ? ERHIAccess::SRVMask : ERHIAccess::CopyDest);
		const FBufferRHIRef Old = Map.Points;
		Map.Points = Cmd.CreateBuffer(Desc);
		if (!Update.Copies.IsEmpty())
		{
			const uint32 Bytes = CellsPerPage * Map.Endpoints * sizeof(FUintVector4);
			Cmd.Transition(FRHITransitionInfo(Old, ERHIAccess::SRVMask, ERHIAccess::CopySrc));
			for (const auto& Copy : Update.Copies)
			{
				Cmd.CopyBufferRegion(Map.Points, Copy.To * Bytes, Old, Copy.From * Bytes, Copy.Count * Bytes);
			}
			Cmd.Transition(FRHITransitionInfo(Map.Points, ERHIAccess::CopyDest, ERHIAccess::SRVMask));
		}
		Map.SRV = Cmd.CreateShaderResourceView(Map.Points, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Map.Points));
		Map.UAV = Cmd.CreateUnorderedAccessView(Map.Points, FRHIViewDesc::CreateBufferUAV().SetTypeFromBuffer(Map.Points));
	}

	static void Dispatch(FRHICommandListImmediate& Cmd, FMap& Map, const TArray<uint32>& Tiles,
		int32 Columns, float PreviousAlpha)
	{
		if (!Tiles.Num()) { return; }
		const auto Input = UE::RHIResourceUtils::CreateBufferFromArray<uint32>(Cmd, TEXT("WSF.Water.Tiles"),
			BUF_Static | BUF_StructuredBuffer | BUF_ShaderResource, ERHIAccess::SRVMask, TConstArrayView<uint32>(Tiles));
		const auto SRV = Cmd.CreateShaderResourceView(Input, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Input));
		FWSFWaterUpdateCS::FParameters Params;
		Params.WaterSize = Map.Size;
		Params.WaterColumns = Columns;
		Params.WaterEndpoints = Map.Endpoints;
		Params.WaterCellSize = Map.CellSize;
		Params.WaterThreshold = FWSFBattleTerrainChanges::WetDepthThresholdCm;
		Params.WaterPreviousAlpha = PreviousAlpha;
		Params.WaterBed = Map.Bed;
		Params.WaterDepth = Map.Depth;
		Params.WaterTiles = SRV;
		Params.WaterPages = Map.PageSRV;
		Params.WaterOutput = Map.UAV;
		const TShaderMapRef<FWSFWaterUpdateCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
		Cmd.Transition(FRHITransitionInfo(Map.Points, ERHIAccess::SRVMask, ERHIAccess::UAVCompute));
		FComputeShaderUtils::Dispatch(Cmd, Shader, Params, FIntVector(Tiles.Num(), 1, 1));
		Cmd.Transition(FRHITransitionInfo(Map.Points, ERHIAccess::UAVCompute, ERHIAccess::SRVMask));
	}

	int64 UpdateMap(FMapRef& Map, const FWSFBattleField25D& Field, TConstArrayView<float> Depth,
		TConstArrayView<FIntRect> Rects, TConstArrayView<FIntRect> BedRects, float StartSeconds, float BlendSeconds,
		const TBitArray<>& Required, bool bKeepHistory)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterPackInputs);
		check(IsInGameThread());
		const FIntPoint Size(Field.GridWidth, Field.GridHeight);
		if (!GIsRHIInitialized || GUsingNullRHI || !FApp::CanEverRender() || !SupportedSize(Size))
		{
			Map.Reset();
			return 0;
		}
		const FIntRect Full(FIntPoint::ZeroValue, Size);
		const FIntPoint Grid = PageGrid(Size);
		const int32 Columns = Grid.X;
		const int32 Groups = Columns * Grid.Y;
		if (Required.Num() != Groups || Required.Find(true) == INDEX_NONE)
		{
			Map.Reset();
			return 0;
		}
		const int32 Endpoints = bKeepHistory ? 2 : 1;
		if (!bKeepHistory) { BlendSeconds = 0.f; }
		const bool bFirst = !Map || Map->Size != Size || Map->Origin != Field.Origin2D || Map->CellSize != Field.CellSize
			|| Map->Endpoints != Endpoints;
		if (bFirst)
		{
			Map = MakeShared<FMap, ESPMode::ThreadSafe>();
			Map->Size = Size;
			Map->Origin = Field.Origin2D;
			Map->CellSize = Field.CellSize;
			Map->Pending.Init(false, Groups);
			Map->Resident.Init(false, Groups);
			Map->Slots.Init(MissingPage, Groups);
			Map->Endpoints = Endpoints;
			Rects = BedRects = TConstArrayView<FIntRect>(&Full, 1);
		}
		FPoolUpdate Pool;
		if (Required != Map->Resident) { Pool.Plan(*Map, Required); }
		if (Pool.Slots.IsEmpty() && Rects.IsEmpty() && BedRects.IsEmpty() && (BlendSeconds > 0.f || Map->Clock.Y <= 0.f)) { return 0; }

		FUpload BedData, DepthData;
		TBitArray<> Dirty(false, Groups);
		auto Capture = [&](FUpload& Data, TConstArrayView<FIntRect> Areas, bool bBed)
		{
			int32 Count = 0;
			for (FIntRect Rect : Areas)
			{
				Rect.Clip(Full);
				if (Rect.IsEmpty()) { continue; }
				Data.Areas.Add(Rect);
				Count += Rect.Width() * Rect.Height();
				Rect.InflateRect(1);
				Rect.Clip(Full);
				const int32 Start = Rect.Min.X / PageSide;
				const int32 Width = (Rect.Max.X - 1) / PageSide + 1 - Start;
				for (int32 Y = Rect.Min.Y / PageSide; Y <= (Rect.Max.Y - 1) / PageSide; ++Y)
				{
					Dirty.SetRange(Y * Columns + Start, Width, true);
				}
			}
			Data.Values.SetNumUninitialized(Count);
			int32 Offset = 0;
			for (const auto& Rect : Data.Areas)
			{
				for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
				{
					const int32 First = Y * Size.X + Rect.Min.X;
					if (bBed)
					{
						for (int32 X = 0; X < Rect.Width(); ++X) { Data.Values[Offset + X] = Field.Cells[First + X].BaseHeight; }
					}
					else { FMemory::Memcpy(Data.Values.GetData() + Offset, Depth.GetData() + First, Rect.Width() * sizeof(float)); }
					Offset += Rect.Width();
				}
			}
		};
		Capture(BedData, BedRects, true);
		Capture(DepthData, Rects, false);

		const FVector2f Clock = BlendSeconds > 0.f ? FVector2f(StartSeconds, BlendSeconds) : FVector2f::ZeroVector;
		const float Alpha = BlendSeconds <= 0.f ? -1.f : Map->Clock.Y <= 0.f ? 1.f
			: FMath::Clamp((StartSeconds - Map->Clock.X) / Map->Clock.Y, 0.f, 1.f);
		TArray<uint32> Tiles;
		for (TConstSetBitIterator<> It(Required); It; ++It)
		{
			const int32 Id = It.GetIndex();
			if (!Map->Resident[Id]) { Tiles.Add(uint32(Id) | NewPage); Dirty[Id] = true; }
			else if (Dirty[Id] || Map->Pending[Id]) { Tiles.Add(uint32(Id)); }
		}
		if (!Pool.Slots.IsEmpty()) { Map->Resident = Required; }
		// 上一步尚未到达目标时，未变化的格心也须接续到显示中的位置，直至过渡真正完成。
		if (Alpha >= 1.f) { Map->Pending = MoveTemp(Dirty); }
		else if (Alpha < 0.f) { Map->Pending.Init(false, Groups); }
		else { for (uint32 Id : Tiles) { Map->Pending[Id & ~NewPage] = true; } }
		Map->Clock = Clock;
		const int64 Bytes = (int64(DepthData.Values.Num()) + BedData.Values.Num()) * sizeof(float)
			+ (Tiles.Num() + Pool.Slots.Num()) * sizeof(uint32);
		ENQUEUE_RENDER_COMMAND(WSFUploadWaterMap)(
			[Resource = Map, Levels = MoveTemp(DepthData), Heights = MoveTemp(BedData), Work = MoveTemp(Tiles),
			Layout = MoveTemp(Pool), Columns, Alpha, Clock](FRHICommandListImmediate& Cmd)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterUpdateGPU);
			SCOPED_DRAW_EVENT(Cmd, WSF_WaterUpdateGPU);
			auto& Data = *Resource;
			if (!Data.Bed) { AllocateInputs(Cmd, Data); }
			UpdatePool(Cmd, Data, Layout);
			Heights.Write(Cmd, Data.Bed);
			Levels.Write(Cmd, Data.Depth);
			Dispatch(Cmd, Data, Work, Columns, Alpha);
			BindParameters(Data, Clock);
		});
		return Bytes;
	}
}
