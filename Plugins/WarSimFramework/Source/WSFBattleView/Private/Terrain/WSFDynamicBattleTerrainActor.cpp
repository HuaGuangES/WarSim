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
#include "Terrain/WSFVegetationRenderer.h"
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

	/**
	 * 水网与显示地面在格间的细分不同。以左下至右上的对角线为基准，双线性面与两三角形
	 * 的最大高差为四角混合差的四分之一。两种细分都在同一侧逼近，可用这个界保护干坡。
	 * 每行只算一次每个面片的超额高差，同时分给左右端点，调用方再取上下两行的最大值。
	 */
	void ComputeDryPatchRow(const FWSFBattleField25D& Field, int32 Y, TConstArrayView<uint8> Levels,
		int32 FirstRisk, float Clearance, float* Out)
	{
		float Left = 0.f;
		const int32 Width = Field.GridWidth;
		for (int32 X = 0; X < Width; ++X)
		{
			float Right = 0.f;
			if (Y + 1 < Field.GridHeight && X + 1 < Width && Levels[Y * (Width - 1) + X] >= FirstRisk)
			{
				const int32 A = Field.GetCellIndex(X, Y), B = A + Width;
				const double Cross = double(Field.Cells[A].BaseHeight) + Field.Cells[B + 1].BaseHeight
					- Field.Cells[A + 1].BaseHeight - Field.Cells[B].BaseHeight;
				Right = FMath::Max(0.f, float(.25 * FMath::Abs(Cross)) - Clearance);
			}
			Out[X] = FMath::Max(Left, Right);
			Left = Right;
		}
	}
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
	// 该组件只提供地面碰撞和材质引用。可见部分由独立的分块组件绘制。
	GroundMeshComponent->SetVisibility(false, false);
	GroundMeshComponent->SetCastShadow(false);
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
			if (!bGroundPreview && Phase == EWSFBattlePhase::PreBattleDeployment)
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
	if (!CanPreviewField(Field))
	{
		// 允许宿主直接通过战局子系统启动。即使绕过场景预检，也不能继续保留上一局的可见网格或碰撞。
		GroundMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		GroundMeshComponent->SetVisibility(false, false);
		WaterMeshComponent->SetVisibility(false, false);
		ResetChunks();
		return;
	}

	if (bGroundPreview)
	{
		bGroundPreview = false;
		GroundMeshComponent->bSelectable = bSavedGroundSelectable;
		WaterMeshComponent->bSelectable = bSavedWaterSelectable;
	}
	GroundMeshComponent->SetVisibility(false, false);
	UpdatePatchLevels(Field);
	UpdateTerrainMeshes(Sim, /*bForceGeometry=*/true);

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
		if (UpdateBattleViewPosition())
		{
			UpdateChunks(Field, OptionalTerrainPalette.IsEmpty() ? Sim.GetTerrainPalette() : OptionalTerrainPalette,
				&Sim, nullptr, false);
		}
		return;
	}

	// 仿真修订号也涵盖元素和水文变化，由网格实际高度决定是否需要更新碰撞。
	const bool bTopologyChanged = UpdatePatchLevels(Field);
	UpdateTerrainMeshes(Sim, bTopologyChanged, /*bSameBattle=*/true);

	LastSyncedTerrainRevision = CurrentRevision;
	LastSyncedTimeOfDayNormalized = Env.GetWrappedTimeOfDay();
	LastSyncedWetness = Env.AmbientWetness;
	LastSyncedColdness = Env.AmbientColdness;
	ShadingRefreshAccumulator = 0.0f;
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
	const int32 Slot = OverrideSlot == INDEX_NONE
		? (bLogicalSurfacePreview ? Cell.TerrainPaletteIndex : Cell.VisualBase()) : OverrideSlot;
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
	bool bForceGeometry, bool bSameBattle)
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
	// 基础碰撞网格在鞍点误差越过阈值时要重建，显示分块仍可原地更新。
	// 同局同尺寸才短暂保留旧格心，不保留边缘重复点或细分点，避免常驻第二份高度场。
	TArray<double> Previous;
	if (bForceGeometry)
	{
		if (bSameBattle && RenderCache && !bGroundPaletteDirty && MatchesTopology(Field)
			&& GroundMesh && GroundMesh->VertexCount() >= NumVertsX * NumVertsY
			&& BattleCellColors.Num() == Field.GetNumCells())
		{
			Previous.Reserve(Field.GetNumCells());
			for (int32 Y = 1; Y <= Field.GridHeight; ++Y)
			{
				for (int32 X = 1; X <= Field.GridWidth; ++X)
				{
					const int32 Id = Y * NumVertsX + X;
					Previous.Add(GroundMesh->GetVertex(Id).Z);
				}
			}
		}
		RebuildMeshTopology(Field);
	}
	const bool bFullDisplay = bForceGeometry && Previous.IsEmpty();
	const int32 ExpectedVertices = NumVertsX * NumVertsY + PatchVertices.Num();
	if (!GroundMesh || GroundMesh->VertexCount() != ExpectedVertices)
	{
		return;
	}

	// 拓扑重建后不能按顶点数推断水面仍匹配，细分位置可能已经改变。
	// 水网一旦建立就在退水后隐藏复用，直到下次换图或拓扑改变。首场干地无需分配第二份整图网格。
	const bool bForceWater = bForceGeometry || WaterMesh->VertexCount() == 0;
	if (bForceWater)
	{
		const auto& Env = Simulation.GetEnvironmentSimulator();
		bool bNeedsWater = false;
		for (int32 Index = 0; Index < Field.Cells.Num(); ++Index)
		{
			if (Env.GetCellElement(Index).bFrozenSurface || Env.GetWaterDepth(Index) > WetDepthThresholdCm)
			{
				bNeedsWater = true;
				break;
			}
		}
		if (bNeedsWater)
		{
			BuildGridTopology(Field, true);
		}
		else
		{
			if (WaterMesh->VertexCount() != 0)
			{
				WaterMesh->Clear();
				WaterMeshComponent->NotifyMeshUpdated();
			}
			WaterMesh = nullptr;
		}
	}

	// 格心色独立于碰撞拓扑，重建或改档都能复用。边界重复顶点与细分点无需分配颜色。
	BattleCellColors.SetNumUninitialized(Field.GetNumCells(), EAllowShrinking::No);
	FDynamicMeshColorOverlay* WaterColors = WaterMesh ? WaterMesh->Attributes()->PrimaryColors() : nullptr;
	bool bGroundChanged = bForceGeometry;
	bool bWaterChanged = WaterMesh && bForceWater;
	bool bAnyWetCell = false;
	// 分块地面用湿格保护岸线，同时限制旧图的正残差。更新边界依赖干湿转换，与波纹和水深变化解耦。
	if (WaterMesh) { PrepareDryWaterOffsets(Field); }
	const bool bLimitDetail = WaterMesh && !TerrainLayers.DetailCm.IsEmpty()
		&& TerrainLayers.DetailLimitCm > WetLiftCm - SurfaceGapCm;
	const bool bTrackWater = WaterMesh != nullptr;
	if (bTrackWater && WetDetailCells.Num() != Field.GetNumCells())
	{
		WetDetailCells.Init(false, Field.GetNumCells());
	}
	// 完全退水时即使拓扑重建清掉了水网，仍需恢复残差和植被根部。
	auto* Plants = bLimitDetail || (!bTrackWater && !WetDetailCells.IsEmpty()) ? FindComponentByClass<UWSFVegetationRenderer>() : nullptr;
	if (!bTrackWater && !WetDetailCells.IsEmpty())
	{
		// 碰撞重建恰逢最后一格退水时，新水网可能根本不生成，必须主动撤回旧岸线的保护档。
		if (!Previous.IsEmpty())
		{
			for (int32 I = 0; I < WetDetailCells.Num(); ++I)
			{
				if (WetDetailCells[I]) { MarkChunkCells(I % Field.GridWidth, I / Field.GridWidth, false, true); }
			}
		}
		else { bGroundPaletteDirty = true; }
		WetDetailCells.Reset();
		if (Plants) { Plants->RefreshWetDetail(); }
	}
	// 默认干格下沉已留有安全距离。旧图先扣除负残差占用的部分，更深的凹坑另由 DryWaterOffsets 保护。
	// 直接复用基础网格的面片分级直方图。没有超限鞍点时，平地和缓坡不分配临时行。
	const float Allowance = -DryOffsetCm - SurfaceGapCm;
	const float Clearance = TerrainLayers.DetailCm.IsEmpty() ? Allowance
		: Allowance - FMath::Clamp(TerrainLayers.DetailLimitCm, 0.f, Allowance);
	int32 FirstRisk = 0;
	TArray<float> DryRows;
	if (bTrackWater)
	{
		double Limit = WSFBattleGroundPatch::MidpointToleranceCm;
		while (FirstRisk < WSFBattleGroundPatch::MaxLevel && Limit <= Clearance)
		{
			++FirstRisk;
			Limit *= 4.;
		}
		for (int32 Level = FirstRisk; Level < PatchLevelCounts.Num(); ++Level)
		{
			if (PatchLevelCounts[Level] > 0)
			{
				DryRows.SetNumZeroed(2 * Field.GridWidth);
				break;
			}
		}
	}
	int32 PreviousRow = INDEX_NONE;
	for (int32 Vy = 0; Vy < NumVertsY; ++Vy)
	{
		const int32 Cy = FMath::Clamp(Vy - 1, 0, Field.GridHeight - 1);
		if (!DryRows.IsEmpty() && Cy != PreviousRow)
		{
			// 首尾半格会重复使用同一行。覆写隔行以前的缓存，另一行仍供当前格心取最大值。
			ComputeDryPatchRow(Field, Cy, PatchLevels, FirstRisk, Clearance, DryRows.GetData() + (Cy & 1) * Field.GridWidth);
			PreviousRow = Cy;
		}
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
			const bool bPositionDirty = (Previous.IsEmpty() ? GroundPosition.Z : Previous[Index]) != Height;
			if (bForceGeometry || bPositionDirty)
			{
				GroundPosition.Z = Height;
				GroundMesh->SetVertex(VertId, GroundPosition);
				bGroundChanged = true;
			}
			if (Vx == Cx + 1 && Vy == Cy + 1)
			{
				const FLinearColor Color = ComputeCellGroundColor(Simulation, Field, Environment,
					Styles[Cell.VisualBase()], bBlocked, Cx, Cy, VisualPulseTimeSeconds);
				const FVector4f NewColor(Color.R, Color.G, Color.B, 1.0f);
				if (!bFullDisplay && (bPositionDirty || BattleCellColors[Index] != NewColor))
				{
					MarkChunkCells(Cx, Cy, bPositionDirty);
				}
				BattleCellColors[Index] = NewColor;
			}

			if (!WaterMesh) { continue; }
			// 直接与上次提交的顶点比较。相邻格发生大幅涨落时，本格仍能累计微小水位变化。
			const float Depth = Simulation.GetEnvironmentSimulator().GetWaterDepth(Index);
			const bool bFrozen = Element.bFrozenSurface != 0;
			const bool bWet = bFrozen || Depth > WetDepthThresholdCm;
			bAnyWetCell |= bWet;
			if (bTrackWater && bool(WetDetailCells[Index]) != bWet)
			{
				WetDetailCells[Index] = bWet;
				// 新高度场的水陆切换只改变着色与保护档。旧图还要按水深限制残差。
				if (!bFullDisplay) { MarkChunkCells(Cx, Cy, !TerrainLayers.DetailCm.IsEmpty(), true); }
				if (Plants) { Plants->MarkShoreCell(Cx, Cy); }
			}
			FVector3d WaterPosition = WaterMesh->GetVertex(VertId);
			float DryOffset = DryWaterOffsets.IsValidIndex(Index) ? DryWaterOffsets[Index] : DryOffsetCm;
			if (!bWet && !DryRows.IsEmpty())
			{
				DryOffset -= FMath::Max(DryRows[Cx], DryRows[Field.GridWidth + Cx]);
			}
			const double WaterZ = double(Cell.BaseHeight) + (bWet ? FMath::Max(Depth, WetLiftCm) : DryOffset);
			if (bForceWater || !FMath::IsNearlyEqual(WaterPosition.Z, WaterZ, 0.5))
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
	for (int32 Index = 0; (bGroundChanged || bWaterChanged || bAnyWetCell) && Index < PatchVertices.Num(); ++Index)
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

		if (bAnyWetCell && WaterColors)
		{
			WaterColors->SetElement(Id, FMath::BiLerp(WaterColors->GetElement(A), WaterColors->GetElement(B),
				WaterColors->GetElement(C), WaterColors->GetElement(D), U, V));
		}
	}

	if (bGroundChanged)
	{
		// 地面动态网格只供拾取和格心采样，不再刷新隐藏组件的渲染缓冲。
		// 预算截断后的粗面不能作为精确命中。控制器在无碰撞时直接求交原始高度场。
		const bool bExact = PatchLevelLimit == WSFBattleGroundPatch::MaxLevel;
		GroundMeshComponent->SetCollisionEnabled(bExact ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
		if (bExact)
		{
			GroundMeshComponent->UpdateCollision(/*bOnlyIfPending=*/false);
		}
	}

	// 退水后仍缓存水网拓扑。选档只保护本帧可见的水网，避免隐藏水面长期锁住远景精度。
	WaterMeshComponent->SetVisibility(bAnyWetCell, false);
	UpdateBattleViewPosition();
	UpdateChunks(Field, OptionalTerrainPalette.IsEmpty() ? Simulation.GetTerrainPalette() : OptionalTerrainPalette,
		&Simulation, nullptr, bFullDisplay || bGroundPaletteDirty);
	bGroundPaletteDirty = false;
	if (bWaterChanged)
	{
		FMeshNormals::QuickRecomputeOverlayNormals(*WaterMesh);
		if (bForceWater)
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
