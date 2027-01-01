// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFVegetation.h"

#include "Battle/WSFScenarioAssets.h"
#include "Determinism/WSFChecksum.h"
#include "Determinism/WSFDeterministicRng.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFVegetationBattle.h"
#include "WSFGridDimensions.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFVegetation)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFVegetation
{
	/** 先检查整层乘积，再计算内存上限。损坏的外部数据不进入分配与逐格循环。 */
	static bool Fits(int32 Width, int32 Height, int32 NumLayers)
	{
		const int32 Cells = WSFGridDimensions::CheckedBattleCellCount(Width, Height);
		return Cells > 0 && NumLayers >= 0 && NumLayers <= MaxTypes
			&& int64(Cells) * NumLayers <= MaxDensityBytes;
	}

	bool InitializeDefaultLibrary(UWSFVegetationLibrary& Library)
	{
		if (!Library.Types.IsEmpty()) { return false; }
		auto Add = [&Library](FName Id, EWSFVegetationKind Kind, float Density, float Slope, float Distance)
		{
			auto* Type = NewObject<UWSFVegetationType>(&Library, NAME_None, RF_Transactional);
			Type->Id = Id;
			Type->Kind = Kind;
			Type->DensityPerCell = Density;
			Type->MaxSlopeDegrees = Slope;
			Type->MinScale = .8f;
			Type->MaxScale = 1.2f;
			Type->CullDistanceCm = Distance;
			Library.Types.Add(Type);
		};
		Add(TEXT("Grass"), EWSFVegetationKind::Decorative, 2.f, 50.f, 18000.f);
		Add(TEXT("Shrub"), EWSFVegetationKind::Area, .45f, 40.f, 35000.f);
		Library.Types.Last()->RangedEvasionBonus = .15f;
		Library.Types.Last()->FuelTicks = 45;
		Add(TEXT("Tree"), EWSFVegetationKind::Solid, .12f, 35.f, 0.f);
		Library.Types.Last()->bBurnable = true;
		return true;
	}

	UWSFVegetationLibrary* CreateDefaultLibrary(UObject* Outer)
	{
		if (!IsValid(Outer)) { return nullptr; }
		auto* Library = NewObject<UWSFVegetationLibrary>(Outer, NAME_None, RF_Transactional);
		InitializeDefaultLibrary(*Library);
		return Library;
	}
}

bool UWSFVegetationType::Validate(FString& Error) const
{
	if (Id.IsNone() || (Kind != EWSFVegetationKind::Decorative && Kind != EWSFVegetationKind::Area
		&& Kind != EWSFVegetationKind::Solid))
	{
		Error = TEXT("植被类型需要有效的标识与用途");
		return false;
	}
	if (!FMath::IsFinite(DensityPerCell) || DensityPerCell < 0.f || DensityPerCell > 16.f
		|| !FMath::IsFinite(MinHeightCm) || !FMath::IsFinite(MaxHeightCm) || MinHeightCm > MaxHeightCm
		|| !FMath::IsFinite(MaxSlopeDegrees) || MaxSlopeDegrees < 0.f || MaxSlopeDegrees > 90.f
		|| AllowedSurfaces.Num() > 256)
	{
		Error = FString::Printf(TEXT("植被 %s 的密度、高程、坡度或地表过滤设置无效"), *Id.ToString());
		return false;
	}
	if (!FMath::IsFinite(MinScale) || !FMath::IsFinite(MaxScale) || MinScale < .01f
		|| MinScale > MaxScale || MaxScale > 100.f
		|| !FMath::IsFinite(CullDistanceCm) || CullDistanceCm < 0.f || CullDistanceCm > 1.e9f
		|| (Mesh && !IsValid(Mesh)) || (Material && !IsValid(Material)))
	{
		Error = FString::Printf(TEXT("植被 %s 的缩放、裁剪距离或外观引用无效"), *Id.ToString());
		return false;
	}
	if (Kind == EWSFVegetationKind::Solid && (!FMath::IsFinite(RadiusCm) || !FMath::IsFinite(HeightCm)
		|| RadiusCm < .1f || HeightCm < .1f || RadiusCm * MaxScale > 100000.f || HeightCm * MaxScale > 1000000.f))
	{
		Error = FString::Printf(TEXT("实体植被 %s 的阻挡尺寸无效或缩放后过大"), *Id.ToString());
		return false;
	}
	if (Kind == EWSFVegetationKind::Area && (!FMath::IsFinite(RangedEvasionBonus)
		|| RangedEvasionBonus < 0.f || RangedEvasionBonus > .85f || FuelTicks < 0 || FuelTicks > 65535))
	{
		Error = FString::Printf(TEXT("区域植被 %s 的远程掩护比例或燃料刻数无效"), *Id.ToString());
		return false;
	}
	return true;
}

UWSFVegetationType* UWSFVegetationLibrary::Find(FName TypeId) const
{
	for (const auto& Type : Types)
	{
		if (IsValid(Type.Get()) && Type->Id == TypeId) { return Type.Get(); }
	}
	return nullptr;
}

bool UWSFVegetationLibrary::Validate(FString& Error) const
{
	if (Types.Num() > WSFVegetation::MaxTypes)
	{
		Error = FString::Printf(TEXT("单个植被库最多支持 %d 个类型"), WSFVegetation::MaxTypes);
		return false;
	}
	TSet<FName> Unique;
	for (int32 I = 0; I < Types.Num(); ++I)
	{
		const auto* Type = Types[I].Get();
		if (!IsValid(Type))
		{
			Error = FString::Printf(TEXT("植被库第 %d 项没有指定有效类型"), I + 1);
			return false;
		}
		if (!Type->Validate(Error)) { return false; }
		if (Unique.Contains(Type->Id))
		{
			Error = FString::Printf(TEXT("植被库类型标识 %s 重复"), *Type->Id.ToString());
			return false;
		}
		Unique.Add(Type->Id);
	}
	return true;
}

FWSFVegetationLayer* FWSFVegetationData::FindLayer(FName TypeId)
{
	return Layers.FindByPredicate([TypeId](const auto& Layer) { return Layer.TypeId == TypeId; });
}

const FWSFVegetationLayer* FWSFVegetationData::FindLayer(FName TypeId) const
{
	return Layers.FindByPredicate([TypeId](const auto& Layer) { return Layer.TypeId == TypeId; });
}

bool FWSFVegetationData::CanAddLayer(int32 Width, int32 Height) const
{
	return Layers.Num() < WSFVegetation::MaxTypes && WSFVegetation::Fits(Width, Height, Layers.Num() + 1);
}

bool FWSFVegetationData::Validate(int32 Width, int32 Height, FString& Error) const
{
	if (!WSFVegetation::Fits(Width, Height, Layers.Num()))
	{
		Error = TEXT("植被图尺寸无效、层数超过 64 或密度总量超过 64 MiB");
		return false;
	}
	if (!Library && Layers.IsEmpty()) { return true; }
	if (!IsValid(Library.Get()))
	{
		Error = TEXT("场地有植被密度层，必须绑定植被库");
		return false;
	}
	if (!Library->Validate(Error)) { return false; }
	TSet<FName> Unique;
	for (const auto& Layer : Layers)
	{
		if (!Library->Find(Layer.TypeId) || Unique.Contains(Layer.TypeId)
			|| Layer.Density.Num() != Width * Height)
		{
			Error = FString::Printf(TEXT("植被层 %s 缺少类型、存在重复或密度尺寸不匹配"), *Layer.TypeId.ToString());
			return false;
		}
		Unique.Add(Layer.TypeId);
	}
	return true;
}

bool FWSFVegetationData::Resize(int32 OldWidth, int32 OldHeight, int32 NewWidth, int32 NewHeight)
{
	if (!WSFVegetation::Fits(OldWidth, OldHeight, Layers.Num())
		|| !WSFVegetation::Fits(NewWidth, NewHeight, Layers.Num())) { return false; }
	// 全部层通过检查后，才将每一层替换为新缓冲，避免累计两套大图内存。
	for (const auto& Layer : Layers)
	{
		if (Layer.Density.Num() != OldWidth * OldHeight) { return false; }
	}
	if (OldWidth == NewWidth && OldHeight == NewHeight) { return true; }
	const int32 Rows = FMath::Min(OldHeight, NewHeight);
	const int32 Columns = FMath::Min(OldWidth, NewWidth);
	for (auto& Layer : Layers)
	{
		TArray<uint8> Updated;
		Updated.SetNumZeroed(NewWidth * NewHeight);
		for (int32 Y = 0; Y < Rows; ++Y)
		{
			FMemory::Memcpy(Updated.GetData() + Y * NewWidth, Layer.Density.GetData() + Y * OldWidth, Columns);
		}
		Layer.Density = MoveTemp(Updated);
	}
	return true;
}

void FWSFVegetationSlotMask::Record(int32 Cells, int32 Index, uint16 Bits)
{
	if (BlockOffsets.IsEmpty()) { BlockOffsets.Init(INDEX_NONE, FMath::DivideAndRoundUp(Cells, BlockSize)); }
	int32& Base = BlockOffsets[Index / BlockSize];
	if (Base == INDEX_NONE)
	{
		Base = Masks.AddUninitialized(BlockSize);
		// 同块中没有另行记录的格默认允许所有株位。
		FMemory::Memset(Masks.GetData() + Base, 0xff, BlockSize * sizeof(uint16));
	}
	Masks[Base + Index % BlockSize] = Bits;
}

uint16 FWSFVegetationSlotMask::Get(int32 Index) const
{
	if (BlockOffsets.IsEmpty()) { return MAX_uint16; }
	const int32 Base = BlockOffsets[Index / BlockSize];
	return Base == INDEX_NONE ? MAX_uint16 : Masks[Base + Index % BlockSize];
}

namespace WSFVegetation
{
	/** 预览与装配共用格心地表规则。仅当类型限制了地表且格内有密度时才需要查询。 */
	struct FFilter
	{
		const UWSFVegetationType& Type;
		const FWSFTerrainLayers* SourceLayers;
		bool Allowed[256] = {};
		float MaxRise = MAX_flt;

		FFilter(const UWSFVegetationType& InType, float CellSize, const FWSFTerrainLayers* InLayers)
			: Type(InType), SourceLayers(InLayers)
		{
			for (uint8 Surface : Type.AllowedSurfaces) { Allowed[Surface] = true; }
			if (Type.MaxSlopeDegrees < 90.f)
			{
				float Sin, Cos;
				WSFFloatMath::SinCosRad(Type.MaxSlopeDegrees * (WSFFloatMath::Pi / 180.f), Sin, Cos);
				if (Cos > 0.f) { MaxRise = CellSize * (Sin / Cos); }
			}
		}

		bool Allows(const FWSFBattleField25D& Field, int32 X, int32 Y, int32 Index) const
		{
			const auto& Cell = Field.Cells[Index];
			if (!Type.AllowedSurfaces.IsEmpty())
			{
				const uint8 Surface = SourceLayers ? SourceLayers->SurfaceAt(Field, Index).Slots[0] : Cell.TerrainPaletteIndex;
				if (!Allowed[Surface]) { return false; }
			}
			if (MaxRise == MAX_flt) { return true; }
			const auto Steep = [&](int32 Other)
			{
				return FMath::Abs(Cell.BaseHeight - Field.Cells[Other].BaseHeight) > MaxRise;
			};
			return !(X > 0 && Steep(Index - 1)) && !(X + 1 < Field.GridWidth && Steep(Index + 1))
				&& !(Y > 0 && Steep(Index - Field.GridWidth)) && !(Y + 1 < Field.GridHeight && Steep(Index + Field.GridWidth));
		}
	};

	// 不能用 FName 的进程内编号、格子线性下标或分块序号。改尺寸、切换视角和重排库都不应重掷分布。
	static uint64 TypeSeed(FName Id, int32 Seed)
	{
		FWSFChecksum Hash;
		Hash.AddName(Id);
		Hash.AddInt32(Seed);
		return Hash.Finalize();
	}

	static uint64 SeedAt(uint64 Seed, int32 X, int32 Y)
	{
		const uint64 CellKey = (uint64(Y) << 32) | uint64(X);
		return FWSFDeterministicRng::SplitMix64(CellKey ^ Seed);
	}

	static int32 CountAt(uint64 CellSeed, float DensityPerCell, uint8 Density)
	{
		const float Expected = DensityPerCell * (float(Density) / 255.f);
		const int32 Whole = int32(Expected);
		const float Draw = float(CellSeed >> 40) * (1.f / 16777216.f);
		return Whole + (Draw < Expected - float(Whole) ? 1 : 0);
	}

	static FVector2f Position(const FWSFBattleField25D& Field, int32 X, int32 Y, FWSFDeterministicRng& Rng)
	{
		// 每个随机值独立取出，禁止依赖构造参数求值顺序。
		const float U = .04f + .92f * Rng.NextFloat01();
		const float V = .04f + .92f * Rng.NextFloat01();
		return Field.Origin2D + FVector2f(float(X) + U, float(Y) + V) * Field.CellSize;
	}

	/** 开战前完成所有筛选。首次阶段通知即使让陡坡变平，也不能把未部署的树重新画到地面上。 */
	static bool FreezeDistribution(const FWSFBattleField25D& Field, float Lowest, float Highest, int32 Seed,
		const UWSFVegetationType& Type, FWSFVegetationLayer& Layer, FWSFVegetationSlotMask& Slots,
		const FWSFTerrainLayers* SourceLayers)
	{
		// 高程限制覆盖整张图时，双线性采样也在范围内。常规场地只需检查非空格的地表与坡度。
		const bool bTestSamples = Lowest < Type.MinHeightCm || Highest > Type.MaxHeightCm;
		if (Type.DensityPerCell == 0.f || (!bTestSamples && Type.MaxSlopeDegrees == 90.f
			&& Type.AllowedSurfaces.IsEmpty())) { return true; }
		const FFilter Filter(Type, Field.CellSize, SourceLayers);
		const uint64 Base = TypeSeed(Type.Id, Seed);
		for (int32 Index = 0; Index < Layer.Density.Num(); ++Index)
		{
			uint8& Density = Layer.Density[Index];
			if (!Density) { continue; }
			const int32 X = Index % Field.GridWidth;
			const int32 Y = Index / Field.GridWidth;
			if (!Filter.Allows(Field, X, Y, Index)) { Density = 0; continue; }
			if (!bTestSamples) { continue; }

			// 高程按抖动后的根部坐标判定。不能用格心替代，也不能把通过的株位压紧到前几个槽。
			const uint64 CellSeed = SeedAt(Base, X, Y);
			const int32 Count = CountAt(CellSeed, Type.DensityPerCell, Density);
			uint32 Mask = 0;
			for (int32 Slot = 0; Slot < Count; ++Slot)
			{
				FWSFDeterministicRng Rng(FWSFDeterministicRng::SplitMix64(CellSeed + uint64(Slot)));
				const float Height = Field.SampleGroundHeight(Position(Field, X, Y, Rng));
				if (!FMath::IsFinite(Height)) { return false; }
				if (Height >= Type.MinHeightCm && Height <= Type.MaxHeightCm) { Mask |= 1u << Slot; }
			}
			if (!Mask) { Density = 0; }
			else if (Mask != (1u << Count) - 1u) { Slots.Record(Field.GetNumCells(), Index, uint16(Mask)); }
		}
		return true;
	}

	static bool GenerateInternal(const FWSFBattleField25D& Field, const FWSFVegetationData& Data,
		const UWSFVegetationType& Type, const FIntRect& Bounds, TArray<FWSFVegetationInstance>& Out,
		const FWSFVegetationSlotMask* Frozen, const FWSFTerrainLayers* SourceLayers)
	{
		Out.Reset();
		FString Error;
		if (!Field.IsValidGrid() || !FMath::IsFinite(Field.CellSize) || Field.Origin2D.ContainsNaN()
			|| (Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * Field.CellSize).ContainsNaN()
			|| !Type.Validate(Error)) { return false; }
		const auto* Layer = Data.FindLayer(Type.Id);
		if (!Layer) { return true; }
		if (Layer->Density.Num() != Field.GetNumCells()) { return false; }
		if (Type.DensityPerCell == 0.f) { return true; }
		const int32 X0 = FMath::Max(0, Bounds.Min.X);
		const int32 X1 = FMath::Min(Field.GridWidth, Bounds.Max.X);
		const int32 Y0 = FMath::Max(0, Bounds.Min.Y);
		const int32 Y1 = FMath::Min(Field.GridHeight, Bounds.Max.Y);
		if (X0 >= X1 || Y0 >= Y1) { return true; }

		const uint64 Seed = TypeSeed(Type.Id, Data.Seed);
		const FFilter Filter(Type, Field.CellSize, SourceLayers);
		for (int32 Y = Y0; Y < Y1; ++Y)
		{
			for (int32 X = X0; X < X1; ++X)
			{
				const int32 Index = Field.GetCellIndex(X, Y);
				const uint8 Density = Layer->Density[Index];
				if (!Density || (!Frozen && !Filter.Allows(Field, X, Y, Index))) { continue; }
				// 先决定株数再单独生成每株。增加笔刷密度只追加实例，原有实例的位置、方向和缩放都保留。
				const uint64 CellSeed = SeedAt(Seed, X, Y);
				const int32 Count = CountAt(CellSeed, Type.DensityPerCell, Density);
				const uint16 Slots = Frozen ? Frozen->Get(Index) : MAX_uint16;
				for (int32 Slot = 0; Slot < Count; ++Slot)
				{
					if (!(Slots & (1u << Slot))) { continue; }
					const uint64 Id = FWSFDeterministicRng::SplitMix64(CellSeed + uint64(Slot));
					if (Type.Kind == EWSFVegetationKind::Solid && Data.RemovedSolids.Contains(Id)) { continue; }
					FWSFDeterministicRng Rng(Id);
					const FVector2f XY = Position(Field, X, Y, Rng);
					const float Height = Field.SampleGroundHeight(XY);
					if (!FMath::IsFinite(Height)) { Out.Reset(); return false; }
					if (!Frozen && (Height < Type.MinHeightCm || Height > Type.MaxHeightCm)) { continue; }
					// 常规分块最多 64 × 64 × 16 株。限制误传整张超大高密度图造成的单次内存峰值。
					if (Out.Num() >= 1024 * 1024) { Out.Reset(); return false; }
					auto& Item = Out.AddDefaulted_GetRef();
					Item.StableId = Id;
					Item.Cell = FIntPoint(X, Y);
					Item.Location = FVector(XY.X, XY.Y, Height);
					Item.Scale = Rng.RandRangeFloat(Type.MinScale, Type.MaxScale);
					Item.YawDegrees = Type.bRandomYaw ? Rng.NextFloat01() * 360.f : 0.f;
				}
			}
		}
		return true;
	}

	bool Generate(const UWSFBattleFieldAsset& Asset, const UWSFVegetationType& Type,
		const FIntRect& Bounds, TArray<FWSFVegetationInstance>& Out)
	{
		return Generate(Asset.Field, Asset.Vegetation, Type, Bounds, Out, &Asset.Layers);
	}

	bool Generate(const FWSFBattleField25D& Field, const FWSFVegetationData& Data,
		const UWSFVegetationType& Type, const FIntRect& Bounds, TArray<FWSFVegetationInstance>& Out,
		const FWSFTerrainLayers* SourceLayers)
	{
		return GenerateInternal(Field, Data, Type, Bounds, Out, nullptr, SourceLayers);
	}
}

bool FWSFVegetationBake::Bake(const UWSFBattleFieldAsset& Asset, FString& Error, bool bCaptureVisuals)
{
	return Bake(Asset.Field, Asset.Vegetation, Error, bCaptureVisuals, &Asset.Layers);
}

bool FWSFVegetationBake::Bake(const FWSFBattleField25D& Field, const FWSFVegetationData& Data,
	FString& Error, bool bCaptureVisuals, const FWSFTerrainLayers* SourceLayers)
{
	*this = FWSFVegetationBake();
	bReady = false;
	if (!Field.IsValidGrid() || !FMath::IsFinite(Field.CellSize) || Field.Origin2D.ContainsNaN()
		|| (Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * Field.CellSize).ContainsNaN())
	{
		Error = TEXT("无法在无效场地上烘焙植被");
		return false;
	}
	if (!Data.Validate(Field.GridWidth, Field.GridHeight, Error)) { return false; }
	GridSize = FIntPoint(Field.GridWidth, Field.GridHeight);
	Origin = Field.Origin2D;
	CellSize = Field.CellSize;

	// 类型按稳定标识排序。作者绘制类型的先后顺序和共享库内的排序都不能改变句柄分配顺序。
	TArray<FName, TInlineAllocator<WSFVegetation::MaxTypes>> Order;
	for (const auto& Layer : Data.Layers)
	{
		const auto* Type = Data.Library->Find(Layer.TypeId);
		if (Type->Kind != EWSFVegetationKind::Decorative) { Order.Add(Layer.TypeId); }
	}
	Order.Sort(FNameLexicalLess());
	TSet<uint64> Seen;
	TArray<FWSFVegetationInstance> Items;
	for (FName TypeId : Order)
	{
		const auto& Type = *Data.Library->Find(TypeId);
		if (Type.Kind == EWSFVegetationKind::Area)
		{
			// 区域影响来自逻辑格密度，不随模型密度、随机撒点和镜头变化。
			const auto& Layer = *Data.FindLayer(Type.Id);
			const WSFVegetation::FFilter Filter(Type, Field.CellSize, SourceLayers);
			for (int32 Index = 0; Index < Layer.Density.Num(); ++Index)
			{
				const uint8 Amount = Layer.Density[Index];
				if (Amount == 0) { continue; }
				const float Height = Field.Cells[Index].BaseHeight;
				if (!FMath::IsFinite(Height)) { Error = TEXT("区域植被所在格高度无效"); return false; }
				if (Height < Type.MinHeightCm || Height > Type.MaxHeightCm
					|| !Filter.Allows(Field, Index % Field.GridWidth, Index / Field.GridWidth, Index)) { continue; }
				if (Cover.IsEmpty()) { Cover.SetNum(Field.GetNumCells()); }
				auto& Cell = Cover[Index];
				Cell.Coverage = FMath::Max(Cell.Coverage, Amount);
				Cell.Evasion = FMath::Max(Cell.Evasion, uint8(Type.RangedEvasionBonus * float(Amount) + .5f));
				Cell.FuelTicks = FMath::Max(Cell.FuelTicks, uint16((Type.FuelTicks * int32(Amount) + 127) / 255));
			}
			continue;
		}

		// 逐行分段使用同一分布器。单次最多处理 4096 格，避免以整张高密度场地分配临时变换数组。
		constexpr int32 ChunkCells = 4096;
		const int32 Rows = FMath::Max(1, ChunkCells / Field.GridWidth);
		for (int32 Y = 0; Y < Field.GridHeight; Y += Rows)
		{
			for (int32 X = 0; X < Field.GridWidth; X += ChunkCells)
			{
				if (!WSFVegetation::Generate(Field, Data, Type, FIntRect(X, Y, X + ChunkCells, Y + Rows), Items, SourceLayers))
				{
					Error = FString::Printf(TEXT("实体植被 %s 的高程或分布数据无效"), *Type.Id.ToString());
					return false;
				}
				if (Trunks.Num() + Items.Num() > MaxSolids)
				{
					Error = FString::Printf(TEXT("实体植被超过 %d 株，请降低每格株数或缩小密度覆盖范围"), MaxSolids);
					return false;
				}
				for (const auto& Item : Items)
				{
					if (Seen.Contains(Item.StableId))
					{
						Error = TEXT("实体植被稳定标识冲突，请更换场地分布种子");
						return false;
					}
					Seen.Add(Item.StableId);
					if (Type.bBurnable) { BurnableIndices.Add(Trunks.Num()); }
					StableIds.Add(Item.StableId);
					auto& Shape = Trunks.AddDefaulted_GetRef();
					Shape.Kind = EWSFObstacleShapeKind::Circle;
					Shape.Center2D = FVector2f(float(Item.Location.X), float(Item.Location.Y));
					Shape.HalfExtents2D = FVector2f::ZeroVector;
					Shape.Radius = Type.RadiusCm * Item.Scale;
					Shape.GroundHeightCm = Type.HeightCm * Item.Scale;
					// 实体外观由植被实例负责。树干仍参与全部物理查询，地面无需另画一处路障。
					Shape.bHasOwnVisual = true;
					Shape.CollisionLayerMask = WSFDefaultFullObstacleLayers;
					if (Type.bDestructible)
					{
						Shape.CollisionLayerMask |= WSFToObstacleMask(EWSFObstacleCollisionLayer::Custom0);
					}
				}
			}
		}
	}
	if (bCaptureVisuals && !Data.Layers.IsEmpty())
	{
		// 不能只复制库。库中还可能引用外部类型资产，按项复制才能隔离首次阶段回调中对参数的修改。
		// 模型和材质仅复制引用。逻辑网格和高频图层由战局和场景计划持有，此处不重复申请。
		VisualLibrary.Reset(NewObject<UWSFVegetationLibrary>(GetTransientPackage(), NAME_None, RF_Transient));
		VisualLibrary->Types.Reserve(Data.Library->Types.Num());
		for (const auto& Source : Data.Library->Types)
		{
			// 模板复制保留字段值，不继承独立资产的公开、常驻和编辑器事务标记。
			auto* Frozen = NewObject<UWSFVegetationType>(VisualLibrary.Get(), Source->GetClass(),
				NAME_None, RF_Transient, Source.Get());
			if (!Frozen)
			{
				Error = FString::Printf(TEXT("无法保留植被类型 %s 的开局快照"), *Source->Id.ToString());
				return false;
			}
			VisualLibrary->Types.Add(Frozen);
		}
		VisualData = Data;
		VisualData.Library = VisualLibrary.Get();

		// 各层共用全图高程范围。无需备份地形，也不为没有跨越高程阈值的类型逐株生成变换。
		float Lowest = MAX_flt, Highest = -MAX_flt;
		for (const auto& Cell : Field.Cells)
		{
			if (!FMath::IsFinite(Cell.BaseHeight)) { Error = TEXT("植被开局快照遇到无效地形高程"); return false; }
			Lowest = FMath::Min(Lowest, Cell.BaseHeight);
			Highest = FMath::Max(Highest, Cell.BaseHeight);
		}
		VisualSlots.SetNum(VisualData.Layers.Num());
		for (int32 I = 0; I < VisualData.Layers.Num(); ++I)
		{
			auto& Layer = VisualData.Layers[I];
			const auto* Type = VisualLibrary->Find(Layer.TypeId);
			if (!Type || !WSFVegetation::FreezeDistribution(Field, Lowest, Highest, Data.Seed, *Type, Layer, VisualSlots[I], SourceLayers))
			{
				Error = FString::Printf(TEXT("无法冻结植被 %s 的开局分布"), *Layer.TypeId.ToString());
				return false;
			}
		}
	}
	bReady = true;
	return true;
}

bool FWSFVegetationBake::GenerateVisuals(const FWSFBattleField25D& Field, const UWSFVegetationType& Type,
	const FIntRect& Bounds, TArray<FWSFVegetationInstance>& Out) const
{
	Out.Reset();
	if (!bReady || GridSize != FIntPoint(Field.GridWidth, Field.GridHeight) || Field.Origin2D != Origin
		|| Field.CellSize != CellSize || !VisualLibrary.IsValid() || VisualLibrary->Find(Type.Id) != &Type) { return false; }
	const int32 Layer = VisualData.Layers.IndexOfByPredicate([&](const auto& Item) { return Item.TypeId == Type.Id; });
	if (Layer == INDEX_NONE) { return true; }
	return WSFVegetation::GenerateInternal(Field, VisualData, Type, Bounds, Out, &VisualSlots[Layer], nullptr);
}

bool FWSFVegetationBake::Deploy(FWSFBattleSimulation& Sim, TMap<uint64, FWSFObstacleId>& Handles, FString& Error) const
{
	const auto& Field = Sim.GetBattleField();
	auto& Environment = Sim.GetEnvironmentSimulator();
	if (!bReady || (GridSize != FIntPoint::ZeroValue && (GridSize != FIntPoint(Field.GridWidth, Field.GridHeight)
		|| Field.CellSize != CellSize || Field.Origin2D != Origin || !Field.IsValidGrid()))
		|| (!Cover.IsEmpty() && Cover.Num() != Environment.GetElementCells().Num()))
	{
		Error = TEXT("植被数据未完成烘焙或与当前战局的场地尺寸不一致");
		return false;
	}
	Handles.Reset();
	if (!Trunks.IsEmpty())
	{
		TArray<FWSFObstacleId> Placed;
		if (!Sim.GetObstacleFieldMutable().AddObstacles(Field, Trunks, Placed))
		{
			Error = TEXT("实体植被尺寸无效或障碍桶引用估算超过 8388608，请减小阻挡半径或降低密度");
			return false;
		}
		Handles.Reserve(Placed.Num());
		for (int32 I = 0; I < Placed.Num(); ++I) { Handles.Add(StableIds[I], Placed[I]); }
		TArray<FWSFObstacleId> Burnable;
		Burnable.Reserve(BurnableIndices.Num());
		for (int32 Index : BurnableIndices) { Burnable.Add(Placed[Index]); }
		Sim.SetCombustibleObstacles(MoveTemp(Burnable));
	}
	return Environment.SetGroundCover(Cover);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
