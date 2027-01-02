// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFVegetationRenderer.h"

#include "Algo/Unique.h"
#include "Async/ParallelFor.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "WSFBattleViewModule.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFEnvironmentTypes.h"
#include "WSFEnvironmentSimulator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFVegetationRenderer)

UWSFVegetationRenderer::UWSFVegetationRenderer()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = .2f;
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Color(
		TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
	PreviewMaterial = Color.Object;
}

void UWSFVegetationRenderer::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	CancelMoisture();
	// 战斗接管时关卡宿主仍在，实例与管理器同属该宿主，单独撤下管理器必须同步释放各块。
	// 整个 Actor 销毁时引擎会依次处理所有组件。此时或已进入垃圾回收时不可再次销毁同级组件。
	if (!bDestroyingHierarchy && !HasAnyFlags(RF_BeginDestroyed) && !IsGarbageCollecting())
	{
		for (const auto& Pair : Blocks)
		{
			if (auto* Mesh = Pair.Value.Mesh.Get()) { Mesh->DestroyComponent(); }
		}
	}
	Blocks.Reset();
	InstanceCount = 0;
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UWSFVegetationRenderer::BeginUpdate(bool bFull, bool bBattle)
{
	// 重排实例后旧批次的下标失效。局部重画时先发布其余未重排的块。
	if (MoistureSlices)
	{
		if (!bFull) { MoistureSlices = 1; PublishMoisture(0.f); }
		CancelMoisture();
	}
	bBattleUpdate = bBattle;
	++UpdateIndex;
	bFullUpdate = bFull;
	bNeedsSync = bBattle;
	ShoreTiles.Reset();
	SetComponentTickEnabled(bBattle);
}

void UWSFVegetationRenderer::Submit(FWSFPlantBatch&& Batch)
{
	const TPair<FName, FIntPoint> Key(Batch.TypeId, Batch.Tile);
	if (Batch.Transforms.IsEmpty())
	{
		// 局部更新时擦掉最后一株，必须同时撤下原有批次。
		if (auto* Existing = Blocks.Find(Key))
		{
			if (Existing->Mesh.IsValid()) { Existing->Mesh->DestroyComponent(); }
			Blocks.Remove(Key);
		}
		return;
	}

	auto* Shape = IsValid(Batch.Mesh) ? Batch.Mesh : Builtin(Batch.Shape);
	if (!Shape) { return; }
	auto& Block = Blocks.FindOrAdd(Key);
	Block.LastSubmitted = UpdateIndex;
	Block.Shape = Batch.Shape;
	Block.Anchors = MoveTemp(Batch.Anchors);
	Block.RootCells.Reset();
	Block.RootBlocks.Reset();
	MoistureRevision.Reset();
	auto* Mesh = Block.Mesh.Get();
	if (!Mesh)
	{
		auto* Owner = GetOwner();
		Mesh = NewObject<UInstancedStaticMeshComponent>(Owner, NAME_None,
			RF_Transient | RF_DuplicateTransient | RF_TextExportTransient);
		Mesh->SetupAttachment(Owner->GetRootComponent());
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->bSelectable = false;
		Block.Mesh = Mesh;
	}

	// 同格内移动或同密度贴地不重新分配实例缓冲。数量变化只会重建当前小块。
	Mesh->SetCastShadow(Batch.Shape != EWSFPlantShape::Grass);
	if (Mesh->GetStaticMesh() != Shape) { Mesh->SetStaticMesh(Shape); }
	const int32 End = FMath::RoundToInt(Batch.CullDistanceCm);
	if (Mesh->InstanceEndCullDistance != End) { Mesh->SetCullDistances(End - End / 5, End); }
	if (Mesh->GetMaterial(0) != (Batch.Material ? Batch.Material : Shape->GetMaterial(0)))
	{
		Mesh->SetMaterial(0, Batch.Material);
	}
	static const FMaterialParameterInfo Parameter(TEXT("WSFPlantMoistureStrength"));
	float Strength = 0.f;
	const auto* Material = Mesh->GetMaterial(0);
	Block.bMoisture = Material && Material->GetScalarParameterValue(Parameter, Strength);
	const int32 Floats = Block.bMoisture ? 1 : 0;
	if (Mesh->NumCustomDataFloats != Floats) { Mesh->SetNumCustomDataFloats(Floats); }
	if (Mesh->GetInstanceCount() == Batch.Transforms.Num())
	{
		Mesh->BatchUpdateInstancesTransforms(0, Batch.Transforms, false, true, true);
	}
	else
	{
		Mesh->ClearInstances();
		Mesh->AddInstances(Batch.Transforms, false, false, false);
	}
	if (!Mesh->IsRegistered()) { Mesh->RegisterComponent(); }
}

void UWSFVegetationRenderer::UpdateMoisture(const FWSFBattleField25D& Field, const FWSFEnvironmentSimulator* Env, bool bAdjacent)
{
	const UPTRINT Id = reinterpret_cast<UPTRINT>(Env);
	const bool bSame = bAdjacent && Env && MoistureRevision.IsSet() && MoistureSource == Id;
	const uint64 Revision = Env ? Env->GetWaterLandRevision() : 0;
	if (bSame && MoistureRevision.GetValue() == Revision) { return; }
	const bool bDelta = bSame && MoistureRevision.GetValue() + 1 == Revision;
	const auto Changes = bDelta ? Env->GetWaterLandChanges() : TConstArrayView<uint8>{};
	ApplyMoisture(Field, Env ? Env->GetSoilMm() : TConstArrayView<float>{},
		Env ? Env->GetWaterCycleConfig().SoilCapacityMm : 0.f, Changes, bDelta && !Changes.IsEmpty());
	MoistureSource = Id;
	MoistureRevision = Revision;
}

void UWSFVegetationRenderer::UpdateMoisture(const FWSFBattleField25D& Field, const FWSFWaterState* City)
{
	MoistureRevision.Reset();
	ApplyMoisture(Field, City ? TConstArrayView<float>(City->SoilMm) : TConstArrayView<float>{},
		City ? City->Config.SoilCapacityMm : 0.f, {}, false);
}

void UWSFVegetationRenderer::ApplyMoisture(const FWSFBattleField25D& Field, TConstArrayView<float> Soil,
	float Capacity, TConstArrayView<uint8> Changes, bool bIncremental)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_VegetationMoisture);
	const bool bTrace = UE_LOG_ACTIVE(LogWSFBattleView, Verbose);
	const double Start = bTrace ? FPlatformTime::Seconds() : 0.0;
	// 短时间连续下达命令时，用最新权威值覆盖尚未提交的旧目标。不能只看最后一轮的脏段。
	if (MoistureSlices) { CancelMoisture(); bIncremental = false; }
	const FIntPoint Size(Field.GridWidth, Field.GridHeight);
	const bool bMoved = RootSize != Size || RootOrigin != Field.Origin2D || RootSpacing != Field.CellSize;
	RootSize = Size;
	RootOrigin = Field.Origin2D;
	RootSpacing = Field.CellSize;
	const bool bValid = Capacity > 0.f && Soil.Num() == Field.GetNumCells();
	constexpr int32 Side = FWSFEnvironmentSimulator::WaterLandBlockSize;
	struct FRead
	{
		const int32* Roots;
		const float* Shown;
	};
	TArray<FRead, TInlineAllocator<64>> Reads;
	Reads.Reserve(Blocks.Num());
	int32 Candidates = 0;
	for (auto& Pair : Blocks)
	{
		auto& Block = Pair.Value;
		auto* Mesh = Block.Mesh.Get();
		if (!Block.bMoisture || !Mesh || Mesh->NumCustomDataFloats != 1) { continue; }
		const int32 Count = Mesh->GetInstanceCount();
		if (Count == 0 || Mesh->PerInstanceSMCustomData.Num() != Count) { continue; }
		if (bMoved || Block.RootCells.Num() != Count)
		{
			// 预览批次没有战斗锚点。仅首次绑定或重新摆放时读一次世界位置，之后只读根部格号。
			Block.RootCells.Reset(Count);
			Block.RootBlocks.Reset();
			for (int32 I = 0; I < Count; ++I)
			{
				FIntPoint Cell;
				if (Block.Anchors.IsValidIndex(I)) { Cell = Block.Anchors[I].Cell; }
				else
				{
					FTransform Transform;
					Mesh->GetInstanceTransform(I, Transform, true);
					const FVector P = Transform.GetLocation();
					Cell = Field.WorldToCell(FVector2f(P.X, P.Y));
				}
				const int32 Id = Field.IsValidCell(Cell.X, Cell.Y) ? Field.GetCellIndex(Cell) : INDEX_NONE;
				Block.RootCells.Add(Id);
				if (Id >= 0) { Block.RootBlocks.Add(Id / Side); }
			}
			Block.RootBlocks.Sort();
			Block.RootBlocks.SetNum(Algo::Unique(Block.RootBlocks));
		}
		else if (bIncremental && !Block.RootBlocks.ContainsByPredicate([&](int32 Id)
		{
			return !Changes.IsValidIndex(Id) || (Changes[Id] & FWSFEnvironmentSimulator::WaterTintMask);
		})) { continue; }

		Reads.Add({Block.RootCells.GetData(), Mesh->PerInstanceSMCustomData.GetData()});
		PendingMoisture.Add({Block.Mesh, Candidates, Count, Count, INDEX_NONE});
		Candidates += Count;
	}
	if (!Candidates) { return; }
	// 土壤显示色混入了泥泞及截留水，无法反推根部饱和度。每个候选实例只暂存一字节，
	// 0 表示无水文，32～64 对应材质原约定 1～2，255 为无需提交的空洞。
	MoistureLevels.SetNumUninitialized(Candidates, EAllowShrinking::No);
	auto Quantize = [&](int32 Index)
	{
		auto& Batch = PendingMoisture[Index];
		const FRead& Read = Reads[Index];
		uint8* Levels = MoistureLevels.GetData() + Batch.Offset;
		float Previous = -1.f;
		uint8 Level = 0;
		for (int32 I = 0; I < Batch.Count; ++I)
		{
			const int32 Id = Read.Roots[I];
			const float Value = bValid && Id >= 0 ? Soil[Id] : -1.f;
			if (Value != Previous)
			{
				Previous = Value;
				Level = Value < 0.f ? 0 : uint8(32 + FMath::RoundToInt(FMath::Clamp(Value / Capacity, 0.f, 1.f) * 32.f));
			}
			if (Read.Shown[I] == Level / 32.f) { Levels[I] = 255; continue; }
			Levels[I] = Level;
			Batch.First = FMath::Min(Batch.First, I);
			Batch.Last = I;
		}
	};
	// 只有连续推进的大型非战斗场景才走分帧路径。小图、初次绑定、切图、复位、战斗、城建即时显示。
	const bool bSpread = bIncremental && !bBattleUpdate && !bMoved && bValid
		&& Candidates >= 16384 && Reads.Num() >= 8 && IsRegistered();
	if (bSpread) { ParallelFor(TEXT("WSFPlantRoots"), Reads.Num(), 8, Quantize); }
	else { for (int32 I = 0; I < Reads.Num(); ++I) { Quantize(I); } }
	PendingMoisture.RemoveAll([](const FMoistureBatch& Batch) { return Batch.First > Batch.Last; });
	if (bTrace)
	{
		uint64 RootsBytes = 0, BlocksBytes = 0, CustomBytes = 0;
		for (const auto& Pair : Blocks)
		{
			const auto& Block = Pair.Value;
			RootsBytes += Block.RootCells.GetAllocatedSize();
			BlocksBytes += Block.RootBlocks.GetAllocatedSize();
			if (const auto* Mesh = Block.Mesh.Get()) { CustomBytes += Mesh->PerInstanceSMCustomData.GetAllocatedSize(); }
		}
		UE_LOG(LogWSFBattleView, Verbose,
			TEXT("WaterPlants incremental=%d deferred=%d candidates=%d batches=%d roots_bytes=%llu blocks_bytes=%llu pending_bytes=%llu levels_bytes=%llu custom_bytes=%llu prepare_ms=%.4f"),
			int32(bIncremental), int32(bSpread && PendingMoisture.Num() >= 8), Candidates, PendingMoisture.Num(),
			RootsBytes, BlocksBytes, uint64(PendingMoisture.GetAllocatedSize()), uint64(MoistureLevels.GetAllocatedSize()),
			CustomBytes, (FPlatformTime::Seconds() - Start) * 1000.0);
	}
	if (PendingMoisture.IsEmpty()) { MoistureLevels.Reset(); return; }
	if (bSpread && PendingMoisture.Num() >= 8)
	{
		// 使用引擎帧而非仿真时间，暂停水文后仍能收尾。弱绑定不延长世界或组件生命周期。
		MoistureSlices = 4;
		MoistureTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &UWSFVegetationRenderer::PublishMoisture));
	}
	else { MoistureSlices = 1; PublishMoisture(0.f); }
}

void UWSFVegetationRenderer::CancelMoisture()
{
	if (MoistureTicker.IsValid()) { FTSTicker::RemoveTicker(MoistureTicker); MoistureTicker.Reset(); }
	PendingMoisture.Reset();
	MoistureLevels.Reset();
	MoistureSlices = 0;
}

bool UWSFVegetationRenderer::PublishMoisture(float)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_PlantPublishMoisture);
	if (!MoistureSlices) { return false; }
	const bool bTrace = UE_LOG_ACTIVE(LogWSFBattleView, Verbose);
	const double Start = bTrace ? FPlatformTime::Seconds() : 0.0;
	int32 Uploaded = 0;
	const int32 Num = FMath::DivideAndRoundUp(PendingMoisture.Num(), MoistureSlices--);
	TArray<float, TInlineAllocator<256>> Colors;
	for (int32 N = 0; N < Num; ++N)
	{
		const FMoistureBatch Batch = PendingMoisture.Pop(EAllowShrinking::No);
		auto* Mesh = Batch.Mesh.Get();
		if (!Mesh || Mesh->NumCustomDataFloats != 1 || Mesh->GetInstanceCount() != Batch.Count) { continue; }
		const uint8* Levels = MoistureLevels.GetData() + Batch.Offset;
		int32 I = Batch.First;
		while (I <= Batch.Last)
		{
			// 仅连续有变化的实例调用引擎接口，不再把首尾之间未变的整块植被标脏。
			const int32 First = I;
			Colors.Reset();
			while (I <= Batch.Last && Levels[I] != 255) { Colors.Add(Levels[I++] / 32.f); }
			Mesh->SetCustomData(First, I - 1, TConstArrayView<float>(Colors), false);
			if (bTrace) { Uploaded += I - First; }
			while (I <= Batch.Last && Levels[I] == 255) { ++I; }
		}
		// 引擎的实例管理器会将一次提交内的 CustomDataChanged 合并成一次组件更新。
	}
	if (bTrace)
	{
		UE_LOG(LogWSFBattleView, Verbose,
			TEXT("WaterPlants batches=%d remaining=%d instances=%d publish_ms=%.4f"),
			Num, PendingMoisture.Num(), Uploaded, (FPlatformTime::Seconds() - Start) * 1000.0);
	}
	if (!PendingMoisture.IsEmpty()) { return true; }
	MoistureLevels.Reset();
	MoistureSlices = 0;
	return false;
}

#if WITH_EDITOR
void UWSFVegetationRenderer::GetDisplayBlockKeys(TArray<TPair<FName, FIntPoint>>& OutKeys) const
{
	Blocks.GenerateKeyArray(OutKeys);
}

UInstancedStaticMeshComponent* UWSFVegetationRenderer::GetDisplayBlock(FName TypeId, FIntPoint Tile) const
{
	const auto* Block = Blocks.Find(TPair<FName, FIntPoint>(TypeId, Tile));
	return Block ? Block->Mesh.Get() : nullptr;
}
#endif

int32 UWSFVegetationRenderer::CountTreesOutside(const FIntRect& Tiles) const
{
	int32 Count = 0;
	for (const auto& Pair : Blocks)
	{
		if (Pair.Value.Shape != EWSFPlantShape::Tree || Tiles.Contains(Pair.Key.Value)) { continue; }
		if (auto* Mesh = Pair.Value.Mesh.Get()) { Count += Mesh->GetInstanceCount(); }
	}
	return Count;
}

int32 UWSFVegetationRenderer::FinishUpdate(bool bClippedTrees)
{
	bTreeLimitExceeded = bClippedTrees;
	InstanceCount = 0;
	for (auto It = Blocks.CreateIterator(); It; ++It)
	{
		auto& Block = It.Value();
		auto* Mesh = Block.Mesh.Get();
		if (!Mesh || (bFullUpdate && Block.LastSubmitted != UpdateIndex))
		{
			if (Mesh) { Mesh->DestroyComponent(); }
			It.RemoveCurrent();
			continue;
		}
		InstanceCount += Mesh->GetInstanceCount();
	}
	if (!InstanceCount) { SetComponentTickEnabled(false); }
	return InstanceCount;
}

void UWSFVegetationRenderer::MarkShoreCell(int32 X, int32 Y)
{
	if (bNeedsSync || Blocks.IsEmpty()) { return; }
	// 根部在格心之间双线性插值，外扩一格同时覆盖相邻分块。跨多次水面刷新时合并去重。
	for (int32 Row = FMath::Max(0, Y - 1) / TileSize; Row <= (Y + 1) / TileSize; ++Row)
	{
		for (int32 Col = FMath::Max(0, X - 1) / TileSize; Col <= (X + 1) / TileSize; ++Col)
		{
			ShoreTiles.Add(FIntPoint(Col, Row));
		}
	}
}

void UWSFVegetationRenderer::AlignDisplayGround(const FWSFBattleField25D& Field, TConstArrayView<FIntRect> Regions)
{
	if (Blocks.IsEmpty() || Regions.IsEmpty() || !Field.IsValidGrid()) { return; }
	const auto* Ground = GetOwner() ? GetOwner()->FindComponentByClass<UWSFTerrainSurfaceComponent>() : nullptr;
	if (!Ground || !Ground->GetDisplayGroundRevision()) { return; }

	// 显示网格多一个格心区间。首尾半格先保留，再外扩一格覆盖接缝两侧可能受影响的株位。
	// 每块只合并落在本块的脏区，相距很远的两次换档不会顺带扫描中间的树林。
	const FIntRect Intervals(0, 0, Field.GridWidth + 1, Field.GridHeight + 1);
	const FIntRect Bounds(0, 0, Field.GridWidth, Field.GridHeight);
	TMap<FIntPoint, FIntRect, TInlineSetAllocator<16>> Affected;
	for (FIntRect Cells : Regions)
	{
		Cells.Clip(Intervals);
		if (Cells.Min.X >= Cells.Max.X || Cells.Min.Y >= Cells.Max.Y) { continue; }
		Cells.InflateRect(1);
		Cells.Clip(Bounds);
		const FIntPoint First = Cells.Min / TileSize;
		const FIntPoint Last = (Cells.Max - FIntPoint(1, 1)) / TileSize;
		for (int32 Y = First.Y; Y <= Last.Y; ++Y)
		{
			for (int32 X = First.X; X <= Last.X; ++X)
			{
				const FIntPoint Tile(X, Y);
				if (auto* Previous = Affected.Find(Tile)) { Previous->Union(Cells); }
				else { Affected.Add(Tile, Cells); }
			}
		}
	}
	if (Affected.IsEmpty()) { return; }
	for (const auto& Pair : Blocks)
	{
		const auto* Cells = Affected.Find(Pair.Key.Value);
		if (!Cells) { continue; }
		auto* Mesh = Pair.Value.Mesh.Get();
		if (!Mesh) { continue; }
		const FIntPoint Origin = Pair.Key.Value * TileSize;
		FIntRect Tile(Origin, Origin + FIntPoint(TileSize, TileSize));
		Tile.Clip(Bounds);
		const bool bPartial = !Cells->Contains(Tile);
		const auto& Anchors = Pair.Value.Anchors;
		bool bChanged = false;
		for (int32 Index = 0; Index < Mesh->GetInstanceCount(); ++Index)
		{
			// 战局有原始株位，可在读取实例变换前排除；预览只保存变换，需要由坐标反查格子。
			if (bPartial && Anchors.IsValidIndex(Index) && !Cells->Contains(Anchors[Index].Cell)) { continue; }
			FTransform Instance;
			if (!Mesh->GetInstanceTransform(Index, Instance)) { continue; }
			auto P = Instance.GetLocation();
			const FVector2f XY(P.X, P.Y);
			if (bPartial && !Anchors.IsValidIndex(Index) && !Cells->Contains(Field.WorldToCell(XY))) { continue; }
			const float Height = Ground->SampleDisplayGround(Field, XY);
			if (FMath::Abs(P.Z - Height) < .01) { continue; }
			P.Z = Height;
			Instance.SetLocation(P);
			// 只改变 Z，保留实例标识、障碍句柄、已烧毁或隐藏状态和缩放。
			Mesh->UpdateInstanceTransform(Index, Instance, false, false, true);
			bChanged = true;
		}
		if (bChanged) { Mesh->MarkRenderStateDirty(); }
	}
}

void UWSFVegetationRenderer::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTick)
{
	Super::TickComponent(DeltaTime, TickType, ThisTick);
	auto* World = GetWorld();
	const auto* Battle = World ? World->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
	if (!Battle || !Battle->IsBattleActive()) { return; }

	const auto& Sim = Battle->GetSimulation();
	const auto& Field = Sim.GetBattleField();
	const auto& Obstacles = Sim.GetObstacleField();
	const auto CoverRevision = Sim.GetEnvironmentSimulator().GetGroundCoverRevision();
	const auto* Ground = GetOwner() ? GetOwner()->FindComponentByClass<UWSFTerrainSurfaceComponent>() : nullptr;
	// 已有显示网格时，形变、换档和干湿切换都由提交网格时的回调精确贴地。
	// 独立植被调用方可能只提供了逻辑场地，保留原先的高度刷新逻辑。
	const bool bStandalone = !Ground || !Ground->GetDisplayGroundRevision();
	const bool bHeight = bStandalone && (bNeedsSync || LastTerrainRevision != Sim.GetGroundHeightRevision());
	const bool bSolid = bNeedsSync || LastGeometryRevision != Obstacles.GetGeometryRevision();
	const bool bCover = bNeedsSync || LastCoverRevision != CoverRevision;
	if (!bHeight && !bSolid && !bCover && ShoreTiles.IsEmpty()) { return; }
	bNeedsSync = false;
	LastTerrainRevision = Sim.GetGroundHeightRevision();
	LastGeometryRevision = Obstacles.GetGeometryRevision();
	LastCoverRevision = CoverRevision;

	// 战时形变只移动根部，不能重新随机布点。实例次序与障碍句柄保持一一对应，
	// 树干消失或区域烧尽时隐藏该实例，逻辑障碍的存亡由仿真负责。
	for (auto& Pair : Blocks)
	{
		const auto& Block = Pair.Value;
		const bool bShore = bStandalone && ShoreTiles.Contains(Pair.Key.Value);
		if (!bHeight && !bSolid && !bCover && !bShore) { continue; }
		auto* Mesh = Block.Mesh.Get();
		if (!Mesh || Mesh->GetInstanceCount() != Block.Anchors.Num()) { continue; }
		bool bChanged = false;
		for (int32 Index = 0; Index < Block.Anchors.Num(); ++Index)
		{
			const auto& Anchor = Block.Anchors[Index];
			const bool bHasObstacle = Anchor.Obstacle.IsValid();
			const bool bAlign = bHeight || (bShore && Anchor.DetailCm > 0.f);
			if (!bAlign && !(bHasObstacle ? bSolid : bCover)) { continue; }
			FTransform Transform;
			if (!Mesh->GetInstanceTransform(Index, Transform)) { continue; }
			auto P = Transform.GetLocation();
			double Z = P.Z;
			if (bAlign)
			{
				// 始终保留未限幅的原始偏移，退水后才能恢复到与地面相同的高度。
				const FVector2f XY(P.X, P.Y);
				const FVector2f Grid = (XY - Field.Origin2D) / Field.CellSize;
				const float Detail = Ground ? Ground->LimitWetDetail(Field, Grid.X, Grid.Y, Anchor.DetailCm) : Anchor.DetailCm;
				Z = Field.SampleGroundHeight(XY) + Detail;
			}
			const auto* Shape = bHasObstacle ? Obstacles.FindObstacle(Anchor.Obstacle) : nullptr;
			const bool bHidden = bHasObstacle ? (!Shape || !Shape->bEnabled) : bool(Sim.GetCellElement(Anchor.Cell).bScorchedInert);
			const double Scale = bHidden ? 0.0 : Anchor.Scale;
			if (FMath::Abs(Z - P.Z) < .01 && FMath::Abs(Scale - Transform.GetScale3D().X) < .0001) { continue; }
			P.Z = Z;
			Transform.SetLocation(P);
			if (!bHidden && Transform.GetScale3D().X < .0001)
			{
				Transform.SetRotation(FRotator(0, Anchor.YawDegrees, 0).Quaternion());
			}
			Transform.SetScale3D(FVector(Scale));
			Mesh->UpdateInstanceTransform(Index, Transform, false, false, true);
			bChanged = true;
		}
		if (bChanged) { Mesh->MarkRenderStateDirty(); }
	}
	ShoreTiles.Reset();
}
