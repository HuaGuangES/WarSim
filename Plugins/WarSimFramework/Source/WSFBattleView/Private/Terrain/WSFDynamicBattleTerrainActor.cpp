// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "Terrain/WSFBattleGroundPatch.h"

#include "BattleField/WSFBattleField25D.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SceneComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFEnvironmentTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFDynamicBattleTerrainActor)

/**
 * @file WSFDynamicBattleTerrainActor.cpp
 * @brief 动态战场地形、水面与环境着色的增量同步。
 */

namespace
{
	/** 水深超过此值才显示液态水面，刷新判定与顶点生成共用同一分界。 */
	constexpr float WetDepthThresholdCm = 1.0f;
}

namespace WSFTerrainPaletteColors
{
	// 地表调色板使用线性颜色，统一控制地貌与元素的明暗关系。
	static constexpr FLinearColor LowlandPlainOlive(0.145f, 0.225f, 0.088f, 1.0f);
	static constexpr FLinearColor ForestDeepPine(0.048f, 0.128f, 0.052f, 1.0f);
	static constexpr FLinearColor RiverbedSand(0.195f, 0.172f, 0.122f, 1.0f);
	static constexpr FLinearColor RampPackedDirt(0.285f, 0.205f, 0.115f, 1.0f);
	static constexpr FLinearColor CliffOchreTier1(0.245f, 0.208f, 0.158f, 1.0f);
	static constexpr FLinearColor CliffSlateTier2(0.265f, 0.258f, 0.248f, 1.0f);

	static constexpr FLinearColor StaticWallStone(0.195f, 0.192f, 0.188f, 1.0f);
	static constexpr FLinearColor WaterDamTimber(0.225f, 0.138f, 0.068f, 1.0f);
	static constexpr FLinearColor DynamicBarricadeWood(0.275f, 0.162f, 0.072f, 1.0f);
	static constexpr FLinearColor LightBrazierGold(0.920f, 0.520f, 0.120f, 1.0f);

	static constexpr FLinearColor FlammableOilAmber(0.180f, 0.092f, 0.015f, 1.0f);
	static constexpr FLinearColor ActiveFireCore(0.960f, 0.260f, 0.032f, 1.0f);
	static constexpr FLinearColor ActiveFireCrest(1.000f, 0.620f, 0.095f, 1.0f);
	static constexpr FLinearColor ScorchedEarthAsh(0.058f, 0.054f, 0.052f, 1.0f);
	static constexpr FLinearColor MudBogBrown(0.092f, 0.062f, 0.035f, 1.0f);
	static constexpr FLinearColor SmokeVeilGrey(0.320f, 0.340f, 0.365f, 1.0f);

	static constexpr FLinearColor ShallowRiverBlue(0.075f, 0.265f, 0.385f, 0.78f);
	static constexpr FLinearColor DeepRiverBlue(0.032f, 0.135f, 0.255f, 0.88f);
	static constexpr FLinearColor FrozenIceCyan(0.540f, 0.820f, 0.920f, 0.95f);
}

AWSFDynamicBattleTerrainActor::AWSFDynamicBattleTerrainActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	// 运行时动态生成战场可能晚于首次垃圾回收。组件直接持有顶点色材质，
	// 避免场景代理依赖建模插件替换的全局调试材质裸指针。
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> VertexColor(
		TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));

	GroundMeshComponent = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("GroundMeshComponent"));
	GroundMeshComponent->SetupAttachment(SceneRoot);
	GroundMeshComponent->SetMobility(EComponentMobility::Movable);
	GroundMeshComponent->SetMaterial(0, VertexColor.Object);
	GroundMeshComponent->SetVertexColorSpaceTransformMode(EDynamicMeshVertexColorTransformMode::NoTransform);
	GroundMeshComponent->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
	GroundMeshComponent->SetCastShadow(true);
	GroundMeshComponent->bEnableComplexCollision = true;
	GroundMeshComponent->CollisionType = ECollisionTraceFlag::CTF_UseComplexAsSimple;
	GroundMeshComponent->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	GroundMeshComponent->SetCollisionObjectType(ECC_WorldStatic);
	GroundMeshComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
	GroundMeshComponent->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

	WaterMeshComponent = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("WaterMeshComponent"));
	WaterMeshComponent->SetupAttachment(SceneRoot);
	WaterMeshComponent->SetMobility(EComponentMobility::Movable);
	WaterMeshComponent->SetMaterial(0, VertexColor.Object);
	WaterMeshComponent->SetVertexColorSpaceTransformMode(EDynamicMeshVertexColorTransformMode::NoTransform);
	WaterMeshComponent->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
	WaterMeshComponent->SetTwoSided(true);
	WaterMeshComponent->SetCastShadow(false);
	WaterMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AWSFDynamicBattleTerrainActor::BeginPlay()
{
	Super::BeginPlay();
	SetActorLocation(FVector::ZeroVector);
	SetActorRotation(FRotator::ZeroRotator);
	if (UWSFBattleWorldSubsystem* Subsystem = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
	{
		Subsystem->OnBattlePhaseChanged.AddWeakLambda(this, [this](EWSFBattlePhase Phase)
		{
			// 修订号只在单局内递增。同尺寸新战场也可能更换原点、格长和高程。
			// 立刻撤下旧碰撞，让首帧拾取回退到新高度场。宿主主动刷新或下一帧更新时恢复。
			if (Phase == EWSFBattlePhase::PreBattleDeployment)
			{
				bHasBuiltTopology = false;
				GroundMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
		});
	}
	ForceRebuildTerrain();
}

void AWSFDynamicBattleTerrainActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWSFBattleWorldSubsystem* Subsystem = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
	{
		Subsystem->OnBattlePhaseChanged.RemoveAll(this);
	}
	Super::EndPlay(EndPlayReason);
}

void AWSFDynamicBattleTerrainActor::ForceRebuildTerrain()
{
	bHasBuiltTopology = false;
	LastSyncedTerrainRevision = 0;

	UWorld* CurrentWorld = GetWorld();
	UWSFBattleWorldSubsystem* BattleSubsystem = CurrentWorld ? CurrentWorld->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		return;
	}

	const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	const FWSFBattleField25D& Field = Sim.GetBattleField();
	if (!Field.IsValidGrid())
	{
		return;
	}

	if (bGroundPreview)
	{
		bGroundPreview = false;
		PreviewLevelCounts.Reset();
		PreviewLevelLimit = MAX_uint8;
		GroundMeshComponent->bSelectable = bSavedGroundSelectable;
		WaterMeshComponent->bSelectable = bSavedWaterSelectable;
	}
	GroundMeshComponent->SetVisibility(!UsesChunks(), false);
	UpdatePatchLevels(Field);
	RebuildMeshTopology(Field);
	UpdateTerrainMeshes(Sim, /*bForceGeometry=*/true);

	GroundMeshComponent->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	LastSyncedTerrainRevision = Sim.GetTerrainRenderRevision();
	LastSyncedTimeOfDayNormalized = Sim.GetEnvironment().GetWrappedTimeOfDay();
	LastSyncedWetness = Sim.GetEnvironment().AmbientWetness;
	LastSyncedColdness = Sim.GetEnvironment().AmbientColdness;
	ShadingRefreshAccumulator = 0.0f;
}

void AWSFDynamicBattleTerrainActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (bGroundPreview)
	{
		return;
	}

	VisualPulseTimeSeconds += DeltaTime;

	UWorld* CurrentWorld = GetWorld();
	UWSFBattleWorldSubsystem* BattleSubsystem = CurrentWorld ? CurrentWorld->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		return;
	}

	const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	const FWSFBattleField25D& Field = Sim.GetBattleField();
	if (!Field.IsValidGrid())
	{
		return;
	}

	if (!MatchesTopology(Field))
	{
		ForceRebuildTerrain();
		return;
	}

	const FWSFBattleEnvironmentState& Env = Sim.GetEnvironment();
	const uint32 CurrentRevision = Sim.GetTerrainRenderRevision();
	const bool bTerrainRevisionChanged = (CurrentRevision != LastSyncedTerrainRevision);
	const bool bEnvInstantChanged = !FMath::IsNearlyEqual(Env.GetWrappedTimeOfDay(), LastSyncedTimeOfDayNormalized, 0.005f)
		|| !FMath::IsNearlyEqual(Env.AmbientWetness, LastSyncedWetness, 0.02f)
		|| !FMath::IsNearlyEqual(Env.AmbientColdness, LastSyncedColdness, 0.02f);

	ShadingRefreshAccumulator += DeltaTime;
	const bool bPeriodicShadingTick = (ShadingRefreshAccumulator >= EnvironmentShadingRefreshInterval);

	if (!bGroundPaletteDirty && !bTerrainRevisionChanged && !bEnvInstantChanged && !bPeriodicShadingTick)
	{
		if (UsesChunks())
		{
			const FVector Previous = ChunkCamera;
			UpdateBattleViewPosition();
			if (Previous != ChunkCamera)
			{
				UpdateChunks(Field, OptionalTerrainPalette.IsEmpty() ? Sim.GetTerrainPalette() : OptionalTerrainPalette,
					&Sim, nullptr, false);
			}
		}
		return;
	}

	// 仿真修订号也涵盖元素和水文变化，由网格实际高度决定是否需要更新碰撞。
	const bool bTopologyChanged = UpdatePatchLevels(Field);
	if (bTopologyChanged)
	{
		RebuildMeshTopology(Field);
	}
	UpdateTerrainMeshes(Sim, bTopologyChanged);

	LastSyncedTerrainRevision = CurrentRevision;
	LastSyncedTimeOfDayNormalized = Env.GetWrappedTimeOfDay();
	LastSyncedWetness = Env.AmbientWetness;
	LastSyncedColdness = Env.AmbientColdness;
	ShadingRefreshAccumulator = 0.0f;
}

bool AWSFDynamicBattleTerrainActor::MatchesTopology(const FWSFBattleField25D& Field) const
{
	return bHasBuiltTopology && Field.GridWidth == CachedGridWidth && Field.GridHeight == CachedGridHeight
		&& Field.Origin2D == CachedOrigin && Field.CellSize == CachedCellSize;
}

bool AWSFDynamicBattleTerrainActor::UpdatePatchLevels(const FWSFBattleField25D& Field, const FIntRect* DirtyCells)
{
	const int32 Width = Field.GridWidth - 1;
	const int32 Height = Field.GridHeight - 1;
	bool bChanged = PatchLevels.Num() != Width * Height;
	PatchLevels.SetNumZeroed(Width * Height, EAllowShrinking::No);
	// 仅在首次预览或基础网格变化时重建计数。拖动期间只增减脏区内的面片，避免逐笔扫描全图。
	const bool bRecount = bGroundPreview && (bChanged || !MatchesTopology(Field) || PreviewLevelCounts.IsEmpty());
	if (bRecount)
	{
		PreviewLevelCounts.Init(0, WSFBattleGroundPatch::MaxLevel + 1);
	}
	FIntRect Patches(0, 0, Width, Height);
	if (!bRecount && !bChanged && DirtyCells)
	{
		// 每个改动格都是至多四个面片的角点。左下角可能比改动范围早一列或一行。
		Patches.Clip(FIntRect(DirtyCells->Min - FIntPoint(1, 1), DirtyCells->Max));
	}
	for (int32 Y = Patches.Min.Y; Y < Patches.Max.Y; ++Y)
	{
		for (int32 X = Patches.Min.X; X < Patches.Max.X; ++X)
		{
			uint8& Level = PatchLevels[Y * Width + X];
			const uint8 NewLevel = WSFBattleGroundPatch::ChooseLevel(Field, X, Y);
			if (bGroundPreview)
			{
				if (!bRecount)
				{
					--PreviewLevelCounts[Level];
				}
				++PreviewLevelCounts[NewLevel];
			}
			// 两个请求都高于预览上限时，有效拓扑未变。仍要保留真实档位以便精度恢复。
			bChanged |= FMath::Min(Level, PreviewLevelLimit) != FMath::Min(NewLevel, PreviewLevelLimit);
			Level = NewLevel;
		}
	}
	if (bGroundPreview)
	{
		const uint8 Limit = WSFBattleGroundPatch::ChoosePreviewLimit(Field.GridWidth, Field.GridHeight, PreviewLevelCounts);
		bChanged |= Limit != PreviewLevelLimit;
		PreviewLevelLimit = Limit;
	}
	return bChanged;
}

void AWSFDynamicBattleTerrainActor::RebuildMeshTopology(const FWSFBattleField25D& Field)
{
	using namespace UE::Geometry;

	// 新场地可能只改变原点或尾块宽度，区块总数恰好相等时也需要重置原顶点位置。
	if (UsesChunks() && (CachedGridWidth != Field.GridWidth || CachedGridHeight != Field.GridHeight
		|| CachedOrigin != Field.Origin2D || CachedCellSize != Field.CellSize))
	{
		ResetChunks();
	}
	CachedGridWidth = Field.GridWidth;
	CachedGridHeight = Field.GridHeight;

	CachedOrigin = Field.Origin2D;
	CachedCellSize = Field.CellSize;

	// 高度样本位于格心。两侧各补一排边界顶点，覆盖首尾半格并沿用最近格心的高度。
	const int32 NumVertsX = CachedGridWidth + 2;
	const int32 NumVertsY = CachedGridHeight + 2;
	const int32 TotalVertices = NumVertsX * NumVertsY;

	PatchVertices.Reset();
	auto BuildGridTopology = [&](FDynamicMesh3& EditMesh, bool bRecordVertices)
	{
		EditMesh.Clear();
		EditMesh.EnableAttributes();
		EditMesh.Attributes()->EnablePrimaryColors();

		FDynamicMeshNormalOverlay* NormalOverlay = EditMesh.Attributes()->PrimaryNormals();
		FDynamicMeshUVOverlay* UVOverlay = EditMesh.Attributes()->PrimaryUV();
		FDynamicMeshColorOverlay* ColorOverlay = EditMesh.Attributes()->PrimaryColors();

		auto AddVertex = [&](const FVector3d& Position, const FVector2f& UV)
		{
			const int32 Id = EditMesh.AppendVertex(Position);
			if (NormalOverlay)
			{
				NormalOverlay->AppendElement(FVector3f(0.0f, 0.0f, 1.0f));
			}
			if (UVOverlay)
			{
				UVOverlay->AppendElement(UV);
			}
			if (ColorOverlay)
			{
				ColorOverlay->AppendElement(FVector4f(0.2f, 0.3f, 0.15f, 1.0f));
			}
			return Id;
		};

		auto AddTriangle = [&](int32 A, int32 B, int32 C)
		{
			const int32 Id = EditMesh.AppendTriangle(A, B, C);
			check(Id >= 0);
			const FIndex3i Indices(A, B, C);
			if (NormalOverlay)
			{
				NormalOverlay->SetTriangle(Id, Indices);
			}
			if (UVOverlay)
			{
				UVOverlay->SetTriangle(Id, Indices);
			}
			if (ColorOverlay)
			{
				ColorOverlay->SetTriangle(Id, Indices);
			}
		};

		for (int32 Vy = 0; Vy < NumVertsY; ++Vy)
		{
			const float GridY = FMath::Clamp(Vy - 0.5f, 0.0f, static_cast<float>(CachedGridHeight));
			const float WorldY = Field.Origin2D.Y + GridY * Field.CellSize;
			const float VCoord = GridY / CachedGridHeight;

			for (int32 Vx = 0; Vx < NumVertsX; ++Vx)
			{
				const float GridX = FMath::Clamp(Vx - 0.5f, 0.0f, static_cast<float>(CachedGridWidth));
				const float WorldX = Field.Origin2D.X + GridX * Field.CellSize;
				const float UCoord = GridX / CachedGridWidth;

				AddVertex(FVector3d(WorldX, WorldY, 0.0), FVector2f(UCoord, VCoord));
			}
		}

		check(EditMesh.VertexCount() == TotalVertices);
		TArray<int32> VertexIds;
		for (int32 Cy = 0; Cy < NumVertsY - 1; ++Cy)
		{
			for (int32 Cx = 0; Cx < NumVertsX - 1; ++Cx)
			{
				const int32 V00 = Cy * NumVertsX + Cx;
				const int32 V01 = V00 + 1;
				const int32 V10 = (Cy + 1) * NumVertsX + Cx;
				const int32 V11 = V10 + 1;

				// 外围半格只沿单轴变化，不需要细分。平缓区域保留原来的两个三角形。
				const bool bInterior = Cx > 0 && Cx < CachedGridWidth && Cy > 0 && Cy < CachedGridHeight;
				const uint8 Level = bInterior
					? FMath::Min(PatchLevels[(Cy - 1) * (CachedGridWidth - 1) + Cx - 1], PreviewLevelLimit) : 0;
				if (Level == 0)
				{
					AddTriangle(V00, V11, V01);
					AddTriangle(V00, V10, V11);
					continue;
				}

				const auto& Pattern = WSFBattleGroundPatch::GetPattern(Level);
				VertexIds.Reset(Pattern.Points.Num());
				VertexIds.Append({ V00, V01, V10, V11 });
				for (int32 Index = 4; Index < Pattern.Points.Num(); ++Index)
				{
					const FVector2f UV = Pattern.Points[Index];
					const float GridX = Cx - 0.5f + UV.X;
					const float GridY = Cy - 0.5f + UV.Y;
					const FVector3d Position(Field.Origin2D.X + GridX * Field.CellSize,
						Field.Origin2D.Y + GridY * Field.CellSize, 0.0);
					VertexIds.Add(AddVertex(Position, FVector2f(GridX / CachedGridWidth, GridY / CachedGridHeight)));
					if (bRecordVertices)
					{
						PatchVertices.Add({ V00, UV });
					}
				}
				for (const FIntVector& Tri : Pattern.Triangles)
				{
					AddTriangle(VertexIds[Tri.X], VertexIds[Tri.Y], VertexIds[Tri.Z]);
				}
			}
		}
	};

	if (GroundMeshComponent && GroundMeshComponent->GetDynamicMesh())
	{
		FDynamicMesh3* GroundMesh = GroundMeshComponent->GetMesh();
		if (GroundMesh)
		{
			BuildGridTopology(*GroundMesh, /*bRecordVertices=*/true);
		}
	}

	if (!bGroundPreview && WaterMeshComponent && WaterMeshComponent->GetDynamicMesh())
	{
		FDynamicMesh3* WaterMesh = WaterMeshComponent->GetMesh();
		if (WaterMesh)
		{
			BuildGridTopology(*WaterMesh, /*bRecordVertices=*/false);
		}
	}

	bHasBuiltTopology = true;
}

AWSFDynamicBattleTerrainActor::EGroundStyle AWSFDynamicBattleTerrainActor::ResolveGroundStyle(const UWSFTerrainProfile* Profile)
{
	// 允许宿主在独立的标签根节点下扩展地貌。逐级匹配完整名称，不做子串猜测。
	for (FGameplayTag Tag = Profile ? Profile->TerrainTag : FGameplayTag(); Tag.IsValid(); Tag = Tag.RequestDirectParent())
	{
		const FName Name = Tag.GetTagLeafName();
		if (Tag == WSFTags::Terrain::Forest || Name == TEXT("Forest"))
		{
			return EGroundStyle::Forest;
		}
		if (Tag == WSFTags::Terrain::ShallowWater || Name == TEXT("ShallowWater"))
		{
			return EGroundStyle::Riverbed;
		}
		if (Tag == WSFTags::Terrain::ScorchedEarth || Name == TEXT("ScorchedEarth"))
		{
			return EGroundStyle::Scorched;
		}
	}
	return EGroundStyle::Plain;
}

FLinearColor AWSFDynamicBattleTerrainActor::ComputeGroundBaseColor(
	const FWSFBattleField25D& Field, EGroundStyle Style, int32 CellX, int32 CellY, bool bHasWater, int32 OverrideSlot) const
{
	using namespace WSFTerrainPaletteColors;

	const FWSFBattleCell& Cell = Field.GetCell(CellX, CellY);
	const int32 Slot = OverrideSlot == INDEX_NONE ? Cell.TerrainPaletteIndex : OverrideSlot;
	if (GroundPaletteColors.IsValidIndex(Slot))
	{
		const FLinearColor& Color = GroundPaletteColors[Slot];
		if (Color.A >= 0.f && FMath::IsFinite(Color.R) && FMath::IsFinite(Color.G) && FMath::IsFinite(Color.B))
		{
			return FLinearColor(Color.R, Color.G, Color.B);
		}
	}

	// 按格子坐标生成稳定的轻微色差，打破大面积纯色。
	const uint32 HashVal = static_cast<uint32>(CellX) * 73856093u ^ static_cast<uint32>(CellY) * 19349663u;
	const float MicroNoise = (static_cast<float>(HashVal & 0xFF) / 255.0f - 0.5f) * 0.08f;

	FLinearColor BaseColor = LowlandPlainOlive;

	const float LocalSlope = Field.SampleSlopeGradient(Field.CellToWorldCenter(CellX, CellY)).Size();
	const bool bIsWalkableSlope = (LocalSlope > 0.35f && LocalSlope <= 1.50f);

	if (bHasWater && Cell.BaseHeight <= 80.0f)
	{
		BaseColor = RiverbedSand;
	}
	else if (bIsWalkableSlope)
	{
		BaseColor = RampPackedDirt;
	}
	else if (Cell.BaseHeight >= 340.0f)
	{
		BaseColor = CliffSlateTier2;
	}
	else if (Cell.BaseHeight >= 140.0f)
	{
		BaseColor = CliffOchreTier1;
	}
	else if (Style == EGroundStyle::Scorched)
	{
		BaseColor = ScorchedEarthAsh;
	}
	else if (Style == EGroundStyle::Forest)
	{
		BaseColor = ForestDeepPine;
	}
	else if (Style == EGroundStyle::Riverbed)
	{
		BaseColor = RiverbedSand;
	}

	BaseColor.R = FMath::Clamp(BaseColor.R * (1.0f + MicroNoise), 0.01f, 1.0f);
	BaseColor.G = FMath::Clamp(BaseColor.G * (1.0f + MicroNoise), 0.01f, 1.0f);
	BaseColor.B = FMath::Clamp(BaseColor.B * (1.0f + MicroNoise), 0.01f, 1.0f);
	return BaseColor;
}

FLinearColor AWSFDynamicBattleTerrainActor::ComputeCellGroundColor(
	const FWSFBattleSimulation& Simulation,
	const FWSFBattleField25D& Field,
	const FWSFBattleEnvironmentState& Environment,
	EGroundStyle Style,
	bool bBlocked,
	int32 CellX,
	int32 CellY,
	float AnimTimeSeconds, const FLinearColor* LayerColor) const
{
	using namespace WSFTerrainPaletteColors;

	const FWSFBattleCell& Cell = Field.GetCell(CellX, CellY);
	const FWSFCellElementState& CellElem = Simulation.GetCellElement(CellX, CellY);
	const bool bHasWater = Simulation.GetEnvironmentSimulator().HasWater(Field.GetCellIndex(CellX, CellY));
	FLinearColor BaseColor = LayerColor ? *LayerColor : ComputeGroundBaseColor(Field, Style, CellX, CellY, bHasWater);

	// 潮湿地表降低亮度，表现降雨后的浸润。
	if (Environment.AmbientWetness > 0.1f && Cell.BaseHeight <= 80.0f)
	{
		const float MudBlend = FMath::Clamp(Environment.AmbientWetness * 0.45f, 0.0f, 0.45f);
		BaseColor = FMath::Lerp(BaseColor, MudBogBrown, MudBlend);
	}
	if (Environment.AmbientColdness > 0.35f && !CellElem.HasActiveElement())
	{
		const float FrostBlend = FMath::Clamp((Environment.AmbientColdness - 0.35f) * 0.35f, 0.0f, 0.25f);
		BaseColor = FMath::Lerp(BaseColor, FLinearColor(0.55f, 0.62f, 0.68f, 1.0f), FrostBlend);
	}

	// 结构障碍与固定火源。
	if (CellElem.bHydraulicWall != 0)
	{
		BaseColor = StaticWallStone;
	}
	else if (CellElem.bWaterDamBarrier != 0)
	{
		BaseColor = WaterDamTimber;
	}
	else if (bBlocked)
	{
		BaseColor = DynamicBarricadeWood;
	}
	else if (CellElem.bStaticLightSource != 0)
	{
		BaseColor = LightBrazierGold;
	}

	// 燃尽后保留焦土底色。
	if (CellElem.bScorchedInert)
	{
		BaseColor = ScorchedEarthAsh;
	}

	// 读取环境求解器更新的地表元素。
	bool bSelfEmitsFireGlow = (CellElem.bStaticLightSource != 0);
	if (CellElem.HasActiveElement())
	{
		const EWSFBuiltinElementType ElemType = static_cast<EWSFBuiltinElementType>(CellElem.ElementIndex);
		const float NormIntensity = FMath::Clamp(static_cast<float>(CellElem.Intensity) / 255.0f, 0.35f, 1.0f);

		switch (ElemType)
		{
		case EWSFBuiltinElementType::Fire:
		{
			const float Flicker = 0.5f + 0.5f * FMath::Sin(AnimTimeSeconds * 9.5f + static_cast<float>(CellX * 3 + CellY * 5));
			BaseColor = FMath::Lerp(ActiveFireCore, ActiveFireCrest, Flicker * NormIntensity);
			bSelfEmitsFireGlow = true;
			break;
		}
		case EWSFBuiltinElementType::FlammableOil:
			BaseColor = FMath::Lerp(BaseColor, FlammableOilAmber, 0.85f);
			break;
		case EWSFBuiltinElementType::DenseSmoke:
			BaseColor = FMath::Lerp(BaseColor, SmokeVeilGrey, 0.65f);
			break;
		case EWSFBuiltinElementType::MudBog:
			BaseColor = FMath::Lerp(BaseColor, MudBogBrown, 0.88f);
			break;
		default:
			break;
		}
	}
	else if (CellElem.IsSmokeObscured())
	{
		BaseColor = FMath::Lerp(BaseColor, SmokeVeilGrey, 0.55f);
	}

	// 根据时段和局部照明调整明暗，夜间火光对应视野。
	if (!bSelfEmitsFireGlow)
	{
		if (Environment.IsNightBattle())
		{
			const int32 FlatIdx = Field.GetCellIndex(CellX, CellY);
			const float LightFactor = Simulation.GetCellLight(FlatIdx);

			const FLinearColor DarkMidnightColor(
				BaseColor.R * 0.21f,
				BaseColor.G * 0.26f,
				BaseColor.B * 0.38f + 0.012f,
				1.0f);
			const FLinearColor WarmTorchLitColor(
				FMath::Min(1.0f, BaseColor.R * 1.12f),
				FMath::Min(1.0f, BaseColor.G * 1.02f),
				BaseColor.B * 0.88f,
				1.0f);

			BaseColor = FMath::Lerp(DarkMidnightColor, WarmTorchLitColor, LightFactor);
		}
		else if (Environment.IsDuskWindow())
		{
			BaseColor.R = FMath::Min(1.0f, BaseColor.R * 1.14f);
			BaseColor.G = BaseColor.G * 0.90f;
			BaseColor.B = BaseColor.B * 0.72f;
		}
		else if (Environment.IsDawnWindow())
		{
			BaseColor.R = BaseColor.R * 0.96f;
			BaseColor.G = BaseColor.G * 0.98f;
			BaseColor.B = FMath::Min(1.0f, BaseColor.B * 1.08f);
		}
	}

	BaseColor.A = 1.0f;
	return BaseColor;
}

void AWSFDynamicBattleTerrainActor::UpdateTerrainMeshes(
	const FWSFBattleSimulation& Simulation,
	bool bForceGeometry)
{
	using namespace UE::Geometry;
	using namespace WSFTerrainPaletteColors;

	const FWSFBattleField25D& Field = Simulation.GetBattleField();
	const FWSFBattleEnvironmentState& Environment = Simulation.GetEnvironment();
	if (!Field.IsValidGrid())
	{
		return;
	}

	const TConstArrayView<TObjectPtr<UWSFTerrainProfile>> ActivePalette = !OptionalTerrainPalette.IsEmpty()
		? TConstArrayView<TObjectPtr<UWSFTerrainProfile>>(OptionalTerrainPalette)
		: TConstArrayView<TObjectPtr<UWSFTerrainProfile>>(Simulation.GetTerrainPalette());

	// 调色板索引为 uint8，按配置项预解析，避免逐顶点查询标签层级。
	EGroundStyle Styles[256] = {};
	for (int32 Index = 0; Index < FMath::Min(ActivePalette.Num(), 256); ++Index)
	{
		Styles[Index] = ResolveGroundStyle(ActivePalette[Index]);
	}

	FDynamicMesh3* GroundMesh = GroundMeshComponent->GetMesh();
	FDynamicMesh3* WaterMesh = WaterMeshComponent->GetMesh();
	const int32 NumVertsX = Field.GridWidth + 2;
	const int32 NumVertsY = Field.GridHeight + 2;
	const int32 ExpectedVertices = NumVertsX * NumVertsY + PatchVertices.Num();
	if (!GroundMesh || !WaterMesh || !GroundMesh->Attributes() || !WaterMesh->Attributes()
		|| GroundMesh->VertexCount() != ExpectedVertices || WaterMesh->VertexCount() != ExpectedVertices)
	{
		return;
	}

	FDynamicMeshColorOverlay* GroundColors = GroundMesh->Attributes()->PrimaryColors();
	FDynamicMeshColorOverlay* WaterColors = WaterMesh->Attributes()->PrimaryColors();
	bool bGroundChanged = bForceGeometry;
	bool bWaterChanged = bForceGeometry;
	bool bAnyWetCell = false;
	const bool bChunked = UsesChunks();
	for (int32 Vy = 0; Vy < NumVertsY; ++Vy)
	{
		const int32 Cy = FMath::Clamp(Vy - 1, 0, Field.GridHeight - 1);
		for (int32 Vx = 0; Vx < NumVertsX; ++Vx)
		{
			const int32 Cx = FMath::Clamp(Vx - 1, 0, Field.GridWidth - 1);
			const int32 Index = Field.GetCellIndex(Cx, Cy);
			const FWSFBattleCell& Cell = Field.GetCell(Cx, Cy);
			const int32 VertId = Vy * NumVertsX + Vx;

			// 只有缺少独立表现的路障才借地面抬高和着色。树干等已有模型的障碍不能改变拾取高度。
			FVector3d GroundPosition = GroundMesh->GetVertex(VertId);
			const FWSFCellElementState& Element = Simulation.GetCellElement(Cx, Cy);
			const bool bBlocked = !Element.HasHydraulicStructure()
				&& Simulation.GetObstacleField().IsCellCenterBlockedByShapes(Field, Cx, Cy, 0.0f, 0.0f, 180.0f,
					WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement), /*bSkipOwnVisual=*/true);
			double Height = Cell.BaseHeight;
			if (Element.bHydraulicWall)
			{
				Height += 185.0;
			}
			else if (Element.bWaterDamBarrier)
			{
				Height += 170.0;
			}
			else if (bBlocked)
			{
				Height += 115.0;
			}
			const bool bPositionDirty = GroundPosition.Z != Height;
			if (bForceGeometry || bPositionDirty)
			{
				GroundPosition.Z = Height;
				GroundMesh->SetVertex(VertId, GroundPosition);
				bGroundChanged = true;
			}
			if (GroundColors)
			{
				const FLinearColor Color = ComputeCellGroundColor(Simulation, Field, Environment,
					Styles[Cell.TerrainPaletteIndex], bBlocked, Cx, Cy, VisualPulseTimeSeconds);
				const FVector4f NewColor(Color.R, Color.G, Color.B, 1.0f);
				if (bChunked && !bForceGeometry && (bPositionDirty || GroundColors->GetElement(VertId) != NewColor))
				{
					MarkChunkCells(Cx, Cy);
				}
				GroundColors->SetElement(VertId, NewColor);
			}

			// 直接与上次提交的顶点比较。相邻格发生大幅涨落时，本格仍能累计微小水位变化。
			const float Depth = Simulation.GetEnvironmentSimulator().GetWaterDepth(Index);
			const bool bFrozen = Element.bFrozenSurface != 0;
			const bool bWet = bFrozen || Depth > WetDepthThresholdCm;
			bAnyWetCell |= bWet;
			FVector3d WaterPosition = WaterMesh->GetVertex(VertId);
			const double WaterZ = Cell.BaseHeight + (bWet ? FMath::Max(Depth, 6.0f) : -42.0f);
			if (bForceGeometry || !FMath::IsNearlyEqual(WaterPosition.Z, WaterZ, 0.5))
			{
				WaterPosition.Z = WaterZ;
				WaterMesh->SetVertex(VertId, WaterPosition);
				bWaterChanged = true;
			}
			if (!WaterColors || !bWet)
			{
				continue;
			}

			FLinearColor SurfaceColor;
			if (bFrozen)
			{
				SurfaceColor = FrozenIceCyan;
			}
			else
			{
				const float DepthAlpha = FMath::Clamp(Depth / 180.0f, 0.0f, 1.0f);
				const float Phase = VisualPulseTimeSeconds * 3.2f
					+ static_cast<float>(WaterPosition.X) * 0.008f + static_cast<float>(WaterPosition.Y) * 0.011f;
				const float Ripple = 0.5f + 0.5f * FMath::Sin(Phase);
				SurfaceColor = FMath::Lerp(ShallowRiverBlue, DeepRiverBlue, DepthAlpha);
				SurfaceColor.R += Ripple * 0.018f;
				SurfaceColor.G += Ripple * 0.025f;
				SurfaceColor.B += Ripple * 0.032f;
			}

			// 水面遮住河床时，仍须显示水火反应的蒸汽及叠加烟幕。只改顶点色，沿用水深、
			// 波纹和局部照明，烟雾散去后由本格实时状态恢复。火自身的烟标记不计入遮蔽。
			if (Element.SmokeOverlayTicks > 0 || (Element.bObscuredBySmoke
				&& Element.ElementIndex != uint8(EWSFBuiltinElementType::Fire)))
			{
				const float Alpha = SurfaceColor.A;
				SurfaceColor = FMath::Lerp(SurfaceColor, SmokeVeilGrey, .85f);
				SurfaceColor.A = Alpha;
			}
			if (Environment.IsNightBattle())
			{
				const float LitAlpha = FMath::Clamp(Simulation.GetCellLight(Index), 0.0f, 1.0f);
				const FLinearColor NightWater(SurfaceColor.R * 0.24f, SurfaceColor.G * 0.28f, SurfaceColor.B * 0.42f, SurfaceColor.A);
				SurfaceColor = FMath::Lerp(NightWater, SurfaceColor, LitAlpha);
			}
			else if (Environment.IsDuskWindow())
			{
				SurfaceColor.R = FMath::Min(1.0f, SurfaceColor.R * 1.22f + 0.04f);
				SurfaceColor.G *= 0.92f;
				SurfaceColor.B *= 0.80f;
			}
			WaterColors->SetElement(VertId, FVector4f(SurfaceColor.R, SurfaceColor.G, SurfaceColor.B, SurfaceColor.A));
		}
	}

	// 细分点的基础高程服从 Spatial。实体抬升与水面相对河床的偏移单独插值，避免形变时丢失。
	for (int32 Index = 0; Index < PatchVertices.Num(); ++Index)
	{
		const FPatchVertex& Point = PatchVertices[Index];
		const int32 Id = NumVertsX * NumVertsY + Index;
		const int32 A = Point.Corner;
		const int32 B = A + 1;
		const int32 C = A + NumVertsX;
		const int32 D = C + 1;
		const float U = Point.UV.X;
		const float V = Point.UV.Y;

		if (bGroundChanged || bWaterChanged)
		{
			const int32 X = A % NumVertsX - 1;
			const int32 Y = A / NumVertsX - 1;
			FVector3d Position = GroundMesh->GetVertex(Id);
			const double BaseZ = Field.SampleGroundHeight(FVector2f(Position.X, Position.Y));
			auto UpdatePosition = [&](FDynamicMesh3& Mesh)
			{
				Position.Z = BaseZ + FMath::BiLerp(
					Mesh.GetVertex(A).Z - Field.GetCell(X, Y).BaseHeight,
					Mesh.GetVertex(B).Z - Field.GetCell(X + 1, Y).BaseHeight,
					Mesh.GetVertex(C).Z - Field.GetCell(X, Y + 1).BaseHeight,
					Mesh.GetVertex(D).Z - Field.GetCell(X + 1, Y + 1).BaseHeight, U, V);
				Mesh.SetVertex(Id, Position);
			};
			if (bGroundChanged)
			{
				UpdatePosition(*GroundMesh);
			}
			if (bWaterChanged)
			{
				UpdatePosition(*WaterMesh);
			}
		}

		auto UpdateColor = [&](FDynamicMeshColorOverlay* Colors)
		{
			if (Colors)
			{
				Colors->SetElement(Id, FMath::BiLerp(Colors->GetElement(A), Colors->GetElement(B),
					Colors->GetElement(C), Colors->GetElement(D), U, V));
			}
		};
		UpdateColor(GroundColors);
		if (bAnyWetCell)
		{
			UpdateColor(WaterColors);
		}
	}

	if (bGroundChanged)
	{
		FMeshNormals::QuickRecomputeOverlayNormals(*GroundMesh);
		if (bForceGeometry)
		{
			RefreshGroundBuffers();
		}
		else
		{
			GroundMeshComponent->FastNotifyPositionsUpdated(/*bNormals=*/true, /*bColors=*/true, /*bUVs=*/false);
		}
		GroundMeshComponent->UpdateCollision(/*bOnlyIfPending=*/false);
	}
	else
	{
		GroundMeshComponent->FastNotifyVertexAttributesUpdated(/*bNormals=*/false, /*bColors=*/true, /*bUVs=*/false);
	}

	if (bChunked)
	{
		UpdateBattleViewPosition();
		UpdateChunks(Field, OptionalTerrainPalette.IsEmpty() ? Simulation.GetTerrainPalette() : OptionalTerrainPalette,
			&Simulation, nullptr, bForceGeometry || bGroundPaletteDirty);
	}
	bGroundPaletteDirty = false;
	WaterMeshComponent->SetVisibility(bAnyWetCell, false);
	if (bWaterChanged)
	{
		FMeshNormals::QuickRecomputeOverlayNormals(*WaterMesh);
		if (bForceGeometry)
		{
			WaterMeshComponent->NotifyMeshUpdated();
		}
		else
		{
			WaterMeshComponent->FastNotifyPositionsUpdated(/*bNormals=*/true, /*bColors=*/true, /*bUVs=*/false);
		}
	}
	else if (bAnyWetCell)
	{
		WaterMeshComponent->FastNotifyVertexAttributesUpdated(/*bNormals=*/false, /*bColors=*/true, /*bUVs=*/false);
	}
}
