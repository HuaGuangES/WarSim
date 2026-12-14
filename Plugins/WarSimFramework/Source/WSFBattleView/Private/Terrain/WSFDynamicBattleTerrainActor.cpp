// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "BattleField/WSFBattleField25D.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SceneComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/World.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFEnvironmentTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFDynamicBattleTerrainActor)

namespace WSFTerrainPaletteColors
{
	// Historical-Romance restrained palette (Linear RGB)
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

	GroundMeshComponent = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("GroundMeshComponent"));
	GroundMeshComponent->SetupAttachment(SceneRoot);
	GroundMeshComponent->SetMobility(EComponentMobility::Movable);
	GroundMeshComponent->SetColorOverrideMode(EDynamicMeshComponentColorOverrideMode::VertexColors);
	GroundMeshComponent->SetVertexColorSpaceTransformMode(EDynamicMeshVertexColorTransformMode::LinearToSRGB);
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
	WaterMeshComponent->SetColorOverrideMode(EDynamicMeshComponentColorOverrideMode::VertexColors);
	WaterMeshComponent->SetVertexColorSpaceTransformMode(EDynamicMeshVertexColorTransformMode::LinearToSRGB);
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
	ForceRebuildTerrain();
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

	RebuildMeshTopology(Field);
	UpdateTerrainMeshes(Sim, /*bUpdateGroundGeometry=*/true, /*bRebuildGroundCollision=*/true, /*bUpdateWaterGeometry=*/true);

	LastSyncedTerrainRevision = Sim.GetTerrainRenderRevision();
	LastSyncedTimeOfDayNormalized = Sim.GetEnvironment().GetWrappedTimeOfDay();
	LastSyncedWetness = Sim.GetEnvironment().AmbientWetness;
	LastSyncedColdness = Sim.GetEnvironment().AmbientColdness;
	ShadingRefreshAccumulator = 0.0f;
}

void AWSFDynamicBattleTerrainActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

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

	const bool bTopologyMismatch = !bHasBuiltTopology
		|| Field.GridWidth != CachedGridWidth
		|| Field.GridHeight != CachedGridHeight;
	if (bTopologyMismatch)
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

	if (!bTerrainRevisionChanged && !bEnvInstantChanged && !bPeriodicShadingTick)
	{
		return;
	}

	bool bWaterHeightsChanged = bTerrainRevisionChanged || bEnvInstantChanged;
	const TConstArrayView<float> WaterDepths = Sim.GetEnvironmentSimulator().GetWaterDepthCells();
	if (!bWaterHeightsChanged && CachedWaterDepthSnapshot.Num() == Field.Cells.Num() && WaterDepths.Num() >= Field.Cells.Num())
	{
		for (int32 CellIdx = 0; CellIdx < Field.Cells.Num(); ++CellIdx)
		{
			if (!FMath::IsNearlyEqual(WaterDepths[CellIdx], CachedWaterDepthSnapshot[CellIdx], 0.5f))
			{
				bWaterHeightsChanged = true;
				break;
			}
		}
	}

	UpdateTerrainMeshes(
		Sim,
		/*bUpdateGroundGeometry=*/bTerrainRevisionChanged,
		/*bRebuildGroundCollision=*/bTerrainRevisionChanged,
		/*bUpdateWaterGeometry=*/bWaterHeightsChanged);

	LastSyncedTerrainRevision = CurrentRevision;
	LastSyncedTimeOfDayNormalized = Env.GetWrappedTimeOfDay();
	LastSyncedWetness = Env.AmbientWetness;
	LastSyncedColdness = Env.AmbientColdness;
	ShadingRefreshAccumulator = 0.0f;
}

void AWSFDynamicBattleTerrainActor::RebuildMeshTopology(const FWSFBattleField25D& Field)
{
	using namespace UE::Geometry;

	CachedGridWidth = Field.GridWidth;
	CachedGridHeight = Field.GridHeight;

	const int32 NumVertsX = CachedGridWidth + 1;
	const int32 NumVertsY = CachedGridHeight + 1;
	const int32 TotalVertices = NumVertsX * NumVertsY;
	const int32 NumCells = CachedGridWidth * CachedGridHeight;

	CachedCellLightBuffer.SetNumZeroed(NumCells);
	CachedWaterDepthSnapshot.SetNumZeroed(NumCells);

	auto BuildGridTopology = [&](FDynamicMesh3& EditMesh)
	{
		EditMesh.Clear();
		EditMesh.EnableAttributes();
		EditMesh.Attributes()->EnablePrimaryColors();

		FDynamicMeshNormalOverlay* NormalOverlay = EditMesh.Attributes()->PrimaryNormals();
		FDynamicMeshUVOverlay* UVOverlay = EditMesh.Attributes()->PrimaryUV();
		FDynamicMeshColorOverlay* ColorOverlay = EditMesh.Attributes()->PrimaryColors();

		for (int32 Vy = 0; Vy < NumVertsY; ++Vy)
		{
			const float WorldY = Field.Origin2D.Y + static_cast<float>(Vy) * Field.CellSize;
			const float VCoord = static_cast<float>(Vy) / static_cast<float>(FMath::Max(1, CachedGridHeight));

			for (int32 Vx = 0; Vx < NumVertsX; ++Vx)
			{
				const float WorldX = Field.Origin2D.X + static_cast<float>(Vx) * Field.CellSize;
				const float UCoord = static_cast<float>(Vx) / static_cast<float>(FMath::Max(1, CachedGridWidth));

				EditMesh.AppendVertex(FVector3d(WorldX, WorldY, 0.0));
				if (NormalOverlay)
				{
					NormalOverlay->AppendElement(FVector3f(0.0f, 0.0f, 1.0f));
				}
				if (UVOverlay)
				{
					UVOverlay->AppendElement(FVector2f(UCoord, VCoord));
				}
				if (ColorOverlay)
				{
					ColorOverlay->AppendElement(FVector4f(0.2f, 0.3f, 0.15f, 1.0f));
				}
			}
		}

		check(EditMesh.VertexCount() == TotalVertices);

		for (int32 Cy = 0; Cy < CachedGridHeight; ++Cy)
		{
			for (int32 Cx = 0; Cx < CachedGridWidth; ++Cx)
			{
				const int32 V00 = Cy * NumVertsX + Cx;
				const int32 V01 = V00 + 1;
				const int32 V10 = (Cy + 1) * NumVertsX + Cx;
				const int32 V11 = V10 + 1;

				// UE left-handed XY quad winding for +Z upward normal (matches FRectangleMeshGenerator)
				const int32 TriA = EditMesh.AppendTriangle(V00, V11, V01);
				const int32 TriB = EditMesh.AppendTriangle(V00, V10, V11);

				if (TriA >= 0)
				{
					if (NormalOverlay) { NormalOverlay->SetTriangle(TriA, FIndex3i(V00, V11, V01)); }
					if (UVOverlay)     { UVOverlay->SetTriangle(TriA, FIndex3i(V00, V11, V01)); }
					if (ColorOverlay)  { ColorOverlay->SetTriangle(TriA, FIndex3i(V00, V11, V01)); }
				}
				if (TriB >= 0)
				{
					if (NormalOverlay) { NormalOverlay->SetTriangle(TriB, FIndex3i(V00, V10, V11)); }
					if (UVOverlay)     { UVOverlay->SetTriangle(TriB, FIndex3i(V00, V10, V11)); }
					if (ColorOverlay)  { ColorOverlay->SetTriangle(TriB, FIndex3i(V00, V10, V11)); }
				}
			}
		}
	};

	if (GroundMeshComponent && GroundMeshComponent->GetDynamicMesh())
	{
		FDynamicMesh3* GroundMesh = GroundMeshComponent->GetMesh();
		if (GroundMesh)
		{
			BuildGridTopology(*GroundMesh);
			GroundMeshComponent->NotifyMeshUpdated();
		}
	}

	if (WaterMeshComponent && WaterMeshComponent->GetDynamicMesh())
	{
		FDynamicMesh3* WaterMesh = WaterMeshComponent->GetMesh();
		if (WaterMesh)
		{
			BuildGridTopology(*WaterMesh);
			WaterMeshComponent->NotifyMeshUpdated();
		}
	}

	bHasBuiltTopology = true;
}

void AWSFDynamicBattleTerrainActor::BuildNightIlluminationGrid(const FWSFBattleSimulation& Simulation)
{
	const FWSFBattleField25D& Field = Simulation.GetBattleField();
	const int32 NumCells = Field.GetNumCells();
	if (CachedCellLightBuffer.Num() != NumCells)
	{
		CachedCellLightBuffer.SetNumZeroed(NumCells);
	}
	else if (NumCells > 0)
	{
		FMemory::Memzero(CachedCellLightBuffer.GetData(), sizeof(float) * NumCells);
	}

	if (!Simulation.GetEnvironment().IsNightBattle() || NumCells == 0)
	{
		return;
	}

	auto SplatLightDisk = [&](FVector2f CenterPos2D, float RadiusWorld, float PeakIntensity)
	{
		const FIntPoint CenterCell = Field.WorldToCell(CenterPos2D);
		const int32 RadiusCells = FMath::CeilToInt(RadiusWorld / FMath::Max(1.0f, Field.CellSize));
		const float RadiusSq = FMath::Max(1.0f, RadiusWorld * RadiusWorld);

		const int32 MinY = FMath::Max(0, CenterCell.Y - RadiusCells);
		const int32 MaxY = FMath::Min(Field.GridHeight - 1, CenterCell.Y + RadiusCells);
		const int32 MinX = FMath::Max(0, CenterCell.X - RadiusCells);
		const int32 MaxX = FMath::Min(Field.GridWidth - 1, CenterCell.X + RadiusCells);

		for (int32 Cy = MinY; Cy <= MaxY; ++Cy)
		{
			for (int32 Cx = MinX; Cx <= MaxX; ++Cx)
			{
				const FVector2f CellCenter = Field.CellToWorldCenter(Cx, Cy);
				const float DistSq = FVector2f::DistSquared(CenterPos2D, CellCenter);
				if (DistSq < RadiusSq)
				{
					const float NormalizedDist = FMath::Sqrt(DistSq / RadiusSq);
					const float Falloff = FMath::SmoothStep(0.0f, 1.0f, 1.0f - NormalizedDist);
					float& LightEntry = CachedCellLightBuffer[Field.GetCellIndex(Cx, Cy)];
					LightEntry = FMath::Min(1.25f, LightEntry + Falloff * PeakIntensity);
				}
			}
		}
	};

	const float BrazierRadius = 6.5f * Field.CellSize;
	for (int32 Cy = 0; Cy < Field.GridHeight; ++Cy)
	{
		for (int32 Cx = 0; Cx < Field.GridWidth; ++Cx)
		{
			const FWSFCellElementState& CellElem = Simulation.GetCellElement(Cx, Cy);
			const bool bIsFire = CellElem.HasActiveElement()
				&& CellElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire);
			if (CellElem.IsLuminous() || bIsFire)
			{
				SplatLightDisk(Field.CellToWorldCenter(Cx, Cy), BrazierRadius, 1.05f);
			}
		}
	}

	// Dynamic unit torches & Hero commanders cast warm pools of light across the midnight battlefield
	const FWSFUnitSoA& Units = Simulation.GetUnits();
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (Units.bAlive[UnitIdx] == 0)
		{
			continue;
		}
		if (Units.bIsHero[UnitIdx] != 0)
		{
			SplatLightDisk(Units.Pos2D[UnitIdx], 720.0f, 1.0f);
		}
		else if (Units.bCarriesTorch[UnitIdx] != 0)
		{
			// Subsample dense squad torches slightly for crisp performance at 2,000+ units while preserving squad glow
			if ((UnitIdx & 1) == 0)
			{
				SplatLightDisk(Units.Pos2D[UnitIdx], 520.0f, 0.65f);
			}
		}
	}
}

float AWSFDynamicBattleTerrainActor::ComputeCellVisualGroundHeight(
	const FWSFBattleSimulation& Simulation,
	const FWSFBattleField25D& Field,
	int32 CellX,
	int32 CellY) const
{
	const FWSFBattleCell& Cell = Field.GetCell(CellX, CellY);
	const FWSFCellElementState& Elem = Simulation.GetCellElement(CellX, CellY);
	float Height = Cell.BaseHeight;
	if (Elem.bHydraulicWall != 0)
	{
		Height += 185.0f;
	}
	else if (Elem.bWaterDamBarrier != 0)
	{
		Height += 170.0f;
	}
	else if (Simulation.GetObstacleField().IsCellCenterBlockedByShapes(Field, CellX, CellY, 0.0f, 0.0f, 180.0f, WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement)))
	{
		Height += 115.0f;
	}
	return Height;
}

FLinearColor AWSFDynamicBattleTerrainActor::ComputeCellGroundColor(
	const FWSFBattleSimulation& Simulation,
	const FWSFBattleField25D& Field,
	const FWSFBattleEnvironmentState& Environment,
	TConstArrayView<TObjectPtr<UWSFTerrainProfile>> ActiveTerrainPalette,
	int32 CellX,
	int32 CellY,
	float AnimTimeSeconds) const
{
	using namespace WSFTerrainPaletteColors;

	const FWSFBattleCell& Cell = Field.GetCell(CellX, CellY);
	const FWSFCellElementState& CellElem = Simulation.GetCellElement(CellX, CellY);

	// Deterministic subtle spatial variation so large plains/plateaus read with organic depth
	const uint32 HashVal = static_cast<uint32>(CellX * 73856093) ^ static_cast<uint32>(CellY * 19349663);
	const float MicroNoise = (static_cast<float>(HashVal & 0xFF) / 255.0f - 0.5f) * 0.08f;

	FLinearColor BaseColor = LowlandPlainOlive;

	bool bIsFlammableForest = (Cell.TerrainPaletteIndex == 1);
	bool bIsRiverbedTerrain = (Cell.TerrainPaletteIndex == 2);
	bool bIsScorchedTerrain = false;

	if (ActiveTerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && ActiveTerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
	{
		const UWSFTerrainProfile* Profile = ActiveTerrainPalette[Cell.TerrainPaletteIndex];
		if (Profile->bFlammable
			|| Profile->TerrainTag.MatchesTag(WSFTags::Terrain::Forest)
			|| Profile->TerrainTag.ToString().Contains(TEXT("Forest"), ESearchCase::IgnoreCase))
		{
			bIsFlammableForest = true;
		}
		if (Profile->TerrainTag.MatchesTag(WSFTags::Terrain::ShallowWater))
		{
			bIsRiverbedTerrain = true;
		}
		if (Profile->TerrainTag.MatchesTag(WSFTags::Terrain::ScorchedEarth))
		{
			bIsScorchedTerrain = true;
		}
	}

	const float LocalSlope = Field.SampleSlopeGradient(Field.CellToWorldCenter(CellX, CellY)).Size();
	const bool bIsWalkableSlope = (LocalSlope > 0.35f && LocalSlope <= 1.50f);

	if (Simulation.GetEnvironmentSimulator().HasWater(Field.GetCellIndex(CellX, CellY)) && Cell.BaseHeight <= 80.0f)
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
	else if (bIsScorchedTerrain)
	{
		BaseColor = ScorchedEarthAsh;
	}
	else if (bIsFlammableForest)
	{
		BaseColor = ForestDeepPine;
	}
	else if (bIsRiverbedTerrain)
	{
		BaseColor = RiverbedSand;
	}

	BaseColor.R = FMath::Clamp(BaseColor.R * (1.0f + MicroNoise), 0.01f, 1.0f);
	BaseColor.G = FMath::Clamp(BaseColor.G * (1.0f + MicroNoise), 0.01f, 1.0f);
	BaseColor.B = FMath::Clamp(BaseColor.B * (1.0f + MicroNoise), 0.01f, 1.0f);

	// Ambient rain wetness softens and darkens exposed low-ground soil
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

	// Raised structural obstacles & static braziers
	if (CellElem.bHydraulicWall != 0)
	{
		BaseColor = StaticWallStone;
	}
	else if (CellElem.bWaterDamBarrier != 0)
	{
		BaseColor = WaterDamTimber;
	}
	else if (Simulation.GetObstacleField().IsCellCenterBlockedByShapes(Field, CellX, CellY, 0.0f, 0.0f, 180.0f, WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement)))
	{
		BaseColor = DynamicBarricadeWood;
	}
	else if (CellElem.bStaticLightSource != 0)
	{
		BaseColor = LightBrazierGold;
	}

	// Scorched earth inertness after fire burnout
	if (CellElem.bScorchedInert)
	{
		BaseColor = ScorchedEarthAsh;
	}

	// Active 5Hz physical surface elements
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
	else if (CellElem.bObscuredBySmoke)
	{
		BaseColor = FMath::Lerp(BaseColor, SmokeVeilGrey, 0.55f);
	}

	// Time-of-Day & Midnight "Light = Vision" shading
	if (!bSelfEmitsFireGlow)
	{
		if (Environment.IsNightBattle())
		{
			const int32 FlatIdx = Field.GetCellIndex(CellX, CellY);
			const float LightFactor = CachedCellLightBuffer.IsValidIndex(FlatIdx)
				? FMath::Clamp(CachedCellLightBuffer[FlatIdx], 0.0f, 1.0f)
				: (Simulation.IsWorldPosIlluminated(Field.CellToWorldCenter(CellX, CellY), 6.0f) ? 1.0f : 0.0f);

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
	bool bUpdateGroundGeometry,
	bool bRebuildGroundCollision,
	bool bUpdateWaterGeometry)
{
	using namespace UE::Geometry;
	using namespace WSFTerrainPaletteColors;

	const FWSFBattleField25D& Field = Simulation.GetBattleField();
	const FWSFBattleEnvironmentState& Environment = Simulation.GetEnvironment();
	if (!Field.IsValidGrid())
	{
		return;
	}

	BuildNightIlluminationGrid(Simulation);

	const int32 NumCells = Field.GetNumCells();
	if (CachedWaterDepthSnapshot.Num() != NumCells)
	{
		CachedWaterDepthSnapshot.SetNumZeroed(NumCells);
	}
	for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
	{
		CachedWaterDepthSnapshot[CellIdx] = Simulation.GetEnvironmentSimulator().GetWaterDepth(CellIdx);
	}

	const TConstArrayView<TObjectPtr<UWSFTerrainProfile>> ActivePalette = !OptionalTerrainPalette.IsEmpty()
		? TConstArrayView<TObjectPtr<UWSFTerrainProfile>>(OptionalTerrainPalette)
		: TConstArrayView<TObjectPtr<UWSFTerrainProfile>>(Simulation.GetTerrainPalette());

	// Precompute per-cell ground colors once so corner vertices average/prioritize touching cells in O(1)
	TArray<FLinearColor> CellGroundColors;
	CellGroundColors.SetNumUninitialized(NumCells);
	for (int32 Cy = 0; Cy < Field.GridHeight; ++Cy)
	{
		for (int32 Cx = 0; Cx < Field.GridWidth; ++Cx)
		{
			CellGroundColors[Field.GetCellIndex(Cx, Cy)] = ComputeCellGroundColor(
				Simulation,
				Field,
				Environment,
				ActivePalette,
				Cx,
				Cy,
				VisualPulseTimeSeconds);
		}
	}

	const int32 NumVertsX = Field.GridWidth + 1;
	const int32 NumVertsY = Field.GridHeight + 1;

	// 1. Update Solid Ground Mesh
	if (GroundMeshComponent)
	{
		FDynamicMesh3* GroundMesh = GroundMeshComponent->GetMesh();
		if (GroundMesh && GroundMesh->VertexCount() == NumVertsX * NumVertsY && GroundMesh->Attributes())
		{
			FDynamicMeshColorOverlay* GroundColors = GroundMesh->Attributes()->PrimaryColors();

			for (int32 Vy = 0; Vy < NumVertsY; ++Vy)
			{
				const float WorldY = Field.Origin2D.Y + static_cast<float>(Vy) * Field.CellSize;
				for (int32 Vx = 0; Vx < NumVertsX; ++Vx)
				{
					const int32 VertId = Vy * NumVertsX + Vx;
					const float WorldX = Field.Origin2D.X + static_cast<float>(Vx) * Field.CellSize;

					float HeightAccum = 0.0f;
					float ColorWeightAccum = 0.0f;
					FLinearColor BlendedColor(0.0f, 0.0f, 0.0f, 0.0f);
					int32 TouchingCount = 0;

					for (int32 Dy = -1; Dy <= 0; ++Dy)
					{
						for (int32 Dx = -1; Dx <= 0; ++Dx)
						{
							const int32 Cx = Vx + Dx;
							const int32 Cy = Vy + Dy;
							if (Field.IsValidCell(Cx, Cy))
							{
								const FLinearColor& CellColor = CellGroundColors[Field.GetCellIndex(Cx, Cy)];

								HeightAccum += ComputeCellVisualGroundHeight(Simulation, Field, Cx, Cy);
								++TouchingCount;

								// Give active fire, obstacles, and cliffs stronger visual crispness at boundaries
								float Weight = 1.0f;
								const FWSFCellElementState& TouchElem = Simulation.GetCellElement(Cx, Cy);
								if (TouchElem.HasActiveElement())
								{
									Weight = 2.6f;
								}
								else if (TouchElem.HasHydraulicStructure()
									|| Simulation.GetObstacleField().IsCellCenterBlockedByShapes(Field, Cx, Cy, 0.0f, 0.0f, 180.0f, WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement)))
								{
									Weight = 2.2f;
								}

								BlendedColor += CellColor * Weight;
								ColorWeightAccum += Weight;
							}
						}
					}

					if (bUpdateGroundGeometry && TouchingCount > 0)
					{
						const double FinalZ = static_cast<double>(HeightAccum / static_cast<float>(TouchingCount));
						GroundMesh->SetVertex(VertId, FVector3d(WorldX, WorldY, FinalZ));
					}

					if (GroundColors && ColorWeightAccum > KINDA_SMALL_NUMBER)
					{
						const FLinearColor FinalColor = BlendedColor / ColorWeightAccum;
						GroundColors->SetElement(VertId, FVector4f(FinalColor.R, FinalColor.G, FinalColor.B, 1.0f));
					}
				}
			}

			if (bUpdateGroundGeometry)
			{
				FMeshNormals::QuickRecomputeOverlayNormals(*GroundMesh);
				GroundMeshComponent->FastNotifyPositionsUpdated(/*bNormals=*/true, /*bColors=*/true, /*bUVs=*/false);
				if (bRebuildGroundCollision)
				{
					GroundMeshComponent->UpdateCollision(/*bOnlyIfPending=*/false);
				}
			}
			else
			{
				GroundMeshComponent->FastNotifyVertexAttributesUpdated(/*bNormals=*/false, /*bColors=*/true, /*bUVs=*/false);
			}
		}
	}

	// 2. Update Water & Frozen Ice Surface Mesh
	if (WaterMeshComponent)
	{
		FDynamicMesh3* WaterMesh = WaterMeshComponent->GetMesh();
		if (WaterMesh && WaterMesh->VertexCount() == NumVertsX * NumVertsY && WaterMesh->Attributes())
		{
			FDynamicMeshColorOverlay* WaterColors = WaterMesh->Attributes()->PrimaryColors();
			bool bAnyWetCellExists = false;

			for (int32 Vy = 0; Vy < NumVertsY; ++Vy)
			{
				const float WorldY = Field.Origin2D.Y + static_cast<float>(Vy) * Field.CellSize;
				for (int32 Vx = 0; Vx < NumVertsX; ++Vx)
				{
					const int32 VertId = Vy * NumVertsX + Vx;
					const float WorldX = Field.Origin2D.X + static_cast<float>(Vx) * Field.CellSize;

					float WetSurfaceSum = 0.0f;
					float MaxWaterDepth = 0.0f;
					float GroundHeightSum = 0.0f;
					int32 WetCount = 0;
					int32 FrozenCount = 0;
					int32 TouchingCount = 0;
					float MaxLight = 0.0f;

					for (int32 Dy = -1; Dy <= 0; ++Dy)
					{
						for (int32 Dx = -1; Dx <= 0; ++Dx)
						{
							const int32 Cx = Vx + Dx;
							const int32 Cy = Vy + Dy;
							if (Field.IsValidCell(Cx, Cy))
							{
								const FWSFBattleCell& TouchCell = Field.GetCell(Cx, Cy);
								GroundHeightSum += TouchCell.BaseHeight;
								++TouchingCount;

								if (Environment.IsNightBattle())
								{
									const int32 FlatIdx = Field.GetCellIndex(Cx, Cy);
									if (CachedCellLightBuffer.IsValidIndex(FlatIdx))
									{
										MaxLight = FMath::Max(MaxLight, CachedCellLightBuffer[FlatIdx]);
									}
								}

								const bool bTouchFrozen = Simulation.GetCellElement(Cx, Cy).bFrozenSurface != 0;
								const float TouchWaterDepth = Simulation.GetEnvironmentSimulator().GetWaterDepth(Field, Cx, Cy);
								if (TouchWaterDepth > 1.0f || bTouchFrozen)
								{
									WetSurfaceSum += TouchCell.BaseHeight + FMath::Max(TouchWaterDepth, 6.0f);
									MaxWaterDepth = FMath::Max(MaxWaterDepth, TouchWaterDepth);
									++WetCount;
									if (bTouchFrozen)
									{
										++FrozenCount;
									}
								}
							}
						}
					}

					if (WetCount > 0)
					{
						bAnyWetCellExists = true;
					}

					if (bUpdateWaterGeometry && TouchingCount > 0)
					{
						double WaterZ = 0.0;
						if (WetCount > 0)
						{
							WaterZ = static_cast<double>(WetSurfaceSum / static_cast<float>(WetCount));
						}
						else
						{
							// Tuck dry water-grid vertices cleanly underneath solid ground so dry land occludes them
							WaterZ = static_cast<double>(GroundHeightSum / static_cast<float>(TouchingCount)) - 42.0;
						}
						WaterMesh->SetVertex(VertId, FVector3d(WorldX, WorldY, WaterZ));
					}

					if (WaterColors)
					{
						FLinearColor SurfaceColor;
						if (FrozenCount > 0 && FrozenCount >= (WetCount + 1) / 2)
						{
							SurfaceColor = FrozenIceCyan;
						}
						else
						{
							const float DepthAlpha = FMath::Clamp(MaxWaterDepth / 180.0f, 0.0f, 1.0f);
							const float Ripple = 0.5f + 0.5f * FMath::Sin(VisualPulseTimeSeconds * 3.2f + WorldX * 0.008f + WorldY * 0.011f);
							SurfaceColor = FMath::Lerp(ShallowRiverBlue, DeepRiverBlue, DepthAlpha);
							SurfaceColor.R += Ripple * 0.018f;
							SurfaceColor.G += Ripple * 0.025f;
							SurfaceColor.B += Ripple * 0.032f;
						}

						if (Environment.IsNightBattle())
						{
							const float LitAlpha = FMath::Clamp(MaxLight, 0.0f, 1.0f);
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
			}

			WaterMeshComponent->SetVisibility(bAnyWetCellExists, false);
			if (bAnyWetCellExists)
			{
				if (bUpdateWaterGeometry)
				{
					FMeshNormals::QuickRecomputeOverlayNormals(*WaterMesh);
					WaterMeshComponent->FastNotifyPositionsUpdated(/*bNormals=*/true, /*bColors=*/true, /*bUVs=*/false);
				}
				else
				{
					WaterMeshComponent->FastNotifyVertexAttributesUpdated(/*bNormals=*/false, /*bColors=*/true, /*bUVs=*/false);
				}
			}
		}
	}
}
