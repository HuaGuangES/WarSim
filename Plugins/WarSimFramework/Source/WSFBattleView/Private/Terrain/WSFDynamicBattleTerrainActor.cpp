// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "Terrain/WSFBattleGroundPatch.h"
#include "Terrain/WSFBattleTerrainChanges.h"
#include "Terrain/WSFBattleWaterMeshComponent.h"
#include "Terrain/WSFBattleWaterTint.h"
#include "Terrain/WSFWaterSurfaceComponent.h"
#include "Terrain/WSFTerrainChunkGrid.h"

#include "BattleField/WSFBattleField25D.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SceneComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "PhysicsEngine/BodySetup.h"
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
	/** 两种细分对鞍点的最大误差为四角混合差的四分之一。只查看当前干格邻接的四个面片。 */
	float DryPatchOffset(const FWSFBattleField25D& Field, int32 X, int32 Y, TConstArrayView<uint8> Levels,
		int32 FirstRisk, float Clearance)
	{
		const int32 Width = Field.GridWidth;
		float Extra = 0.f;
		for (int32 Row = FMath::Max(0, Y - 1); Row <= Y && Row + 1 < Field.GridHeight; ++Row)
		{
			for (int32 Col = FMath::Max(0, X - 1); Col <= X && Col + 1 < Width; ++Col)
			{
				if (Levels[Row * (Width - 1) + Col] < FirstRisk) { continue; }
				const int32 A = Field.GetCellIndex(Col, Row), B = A + Width;
				const double Cross = double(Field.Cells[A].BaseHeight) + Field.Cells[B + 1].BaseHeight
					- Field.Cells[A + 1].BaseHeight - Field.Cells[B].BaseHeight;
				Extra = FMath::Max(Extra, float(.25 * FMath::Abs(Cross)) - Clearance);
			}
		}
		return Extra;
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
}

AWSFDynamicBattleTerrainActor::AWSFDynamicBattleTerrainActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	// 共享显示组件只读战场数据，水面、碰撞和更新次序仍由本 Actor 负责。
	Surface = CreateDefaultSubobject<UWSFTerrainSurfaceComponent>(TEXT("TerrainSurface"));

	GroundMeshComponent = CreateDefaultSubobject<UDynamicMeshComponent>(TEXT("GroundMeshComponent"));
	GroundMeshComponent->SetupAttachment(SceneRoot);
	GroundMeshComponent->SetMobility(EComponentMobility::Movable);
	GroundMeshComponent->SetMaterial(0, Surface->GroundMaterial);
	// 该组件只提供地面碰撞和材质引用。可见部分由独立的分块组件绘制。
	GroundMeshComponent->SetVisibility(false, false);
	GroundMeshComponent->SetCastShadow(false);
	GroundMeshComponent->bEnableComplexCollision = true;
	GroundMeshComponent->CollisionType = ECollisionTraceFlag::CTF_UseComplexAsSimple;
	GroundMeshComponent->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	GroundMeshComponent->SetCollisionObjectType(ECC_WorldStatic);
	GroundMeshComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
	GroundMeshComponent->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

	WaterSurface = CreateDefaultSubobject<UWSFWaterSurfaceComponent>(TEXT("WaterSurface"));
	WaterMeshComponent = CreateDefaultSubobject<UWSFBattleWaterMeshComponent>(TEXT("WaterMeshComponent"));
	WaterMeshComponent->SetupAttachment(SceneRoot);
	WaterMeshComponent->SetMobility(EComponentMobility::Movable);
	WaterMeshComponent->SetMaterial(0, Surface->GroundMaterial);
	WaterMeshComponent->SetVertexColorSpaceTransformMode(EDynamicMeshVertexColorTransformMode::NoTransform);
	WaterMeshComponent->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
	WaterMeshComponent->SetTwoSided(true);
	WaterMeshComponent->SetCastShadow(false);
	WaterMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AWSFDynamicBattleTerrainActor::SetWaterAppearance(UMaterialInterface* Material)
{
	if (WaterMaterial == Material) { return; }
	WaterMaterial = Material;
	WaterSurface->ResetSurface();
	// 即使正在预览也不立即接入仿真，下一次战局同步会按新契约重判各块的动画和干湿状态。
	Changes.Reset();
	Surface->bGroundPaletteDirty = true;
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
			if (!Surface->bGroundPreview && Phase == EWSFBattlePhase::PreBattleDeployment)
			{
				Surface->bHasBuiltTopology = false;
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

void AWSFDynamicBattleTerrainActor::PostUnregisterAllComponents()
{
	Super::PostUnregisterAllComponents();

	// 重开时旧 Actor 在下一次 GC 前仍可持有整张拾取网格。等所有组件退出场景后再释放，
	// 跳过子关卡暂退、普通重注册和编辑世界的撤销路径。未进入 BeginPlay 的装配失败也能走到这里。
	if (!IsActorBeingDestroyed() || IsGarbageCollecting() || !GetWorld() || !GetWorld()->IsGameWorld()) { return; }

	auto ReleaseMesh = [this](UDynamicMeshComponent* Component)
	{
		// 宿主若改为异步烘焙或仍有异步物理操作，网格和碰撞数据交回引擎按原生命周期回收。
		if (!IsValid(Component) || Component->GetOwner() != this || Component->IsRegistered()
			|| Component->IsRenderStateCreated() || Component->IsPhysicsStateCreated() || Component->bUseAsyncCooking
			|| Component->IsAsyncCreatePhysicsStateRunning() || Component->IsAsyncDestroyPhysicsStateRunning()) { return; }
		auto* Object = Component->GetDynamicMesh();
		if (!IsValid(Object) || Object->GetOuter() != Component) { return; }

		// const 查询不会为从未参与碰撞的水网新建 BodySetup。只解除本组件对已烘焙几何的持有。
		const UDynamicMeshComponent& ReadOnly = *Component;
		if (const UBodySetup* Body = ReadOnly.GetBodySetup(); IsValid(Body) && Body->GetOuter() == Component)
		{
			Component->GetBodySetup()->ClearPhysicsMeshes();
		}
		if (auto* Water = Cast<UWSFBattleWaterMeshComponent>(Component)) { Water->ReleaseWaterBuffers(); }
		// 场景代理上传使用独立缓冲。直接清空已注销的源网格，避免再次通知代理或重烘空碰撞。
		if (auto* Mesh = Object->GetMeshPtr()) { Mesh->Clear(); }
	};
	ReleaseMesh(GroundMeshComponent);
	ReleaseMesh(WaterMeshComponent);

	Changes.Reset();
	PatchLevels.Empty();
	PatchVertices.Empty();
	PatchLevelCounts.Empty();
	if (IsValid(Surface) && Surface->GetOwner() == this)
	{
		// 分块渲染包由游戏线程和渲染线程分别持有。撤掉游戏线程快照，已排队的命令照常完成。
		Surface->ResetChunks();
		Surface->BattleCellColors.Empty();
		Surface->DryWaterOffsets.Empty();
		Surface->WetDetailCells.Empty();
		Surface->TerrainLayers = FWSFTerrainLayers();
		Surface->bHasBuiltTopology = false;
	}
}

void AWSFDynamicBattleTerrainActor::ForceRebuildTerrain()
{
	Surface->bHasBuiltTopology = false;
	Changes.Reset();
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
		WaterSurface->ResetSurface();
		Surface->ResetChunks();
		return;
	}

	if (Surface->bGroundPreview)
	{
		Surface->bGroundPreview = false;
		GroundMeshComponent->bSelectable = bSavedGroundSelectable;
		WaterMeshComponent->bSelectable = bSavedWaterSelectable;
	}
	GroundMeshComponent->SetVisibility(false, false);
	UpdateTerrainMeshes(Sim, /*bRebuild=*/true);

	LastSyncedTerrainRevision = Sim.GetTerrainRenderRevision();
	LastSyncedTimeOfDayNormalized = Sim.GetEnvironment().GetWrappedTimeOfDay();
	LastSyncedWetness = Sim.GetEnvironment().AmbientWetness;
	LastSyncedColdness = Sim.GetEnvironment().AmbientColdness;
	ShadingRefreshAccumulator = 0.0f;
}

void AWSFDynamicBattleTerrainActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (Surface->bGroundPreview)
	{
		return;
	}

	Surface->VisualPulseTimeSeconds += DeltaTime;

	UWorld* CurrentWorld = GetWorld();
	UWSFBattleWorldSubsystem* BattleSubsystem = CurrentWorld ? CurrentWorld->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		return;
	}

	const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	const FWSFBattleField25D& Field = Sim.GetBattleField();
	if (!Surface->MatchesTopology(Field))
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

	if (!Surface->bGroundPaletteDirty && !bTerrainRevisionChanged && !bEnvInstantChanged && !bPeriodicShadingTick)
	{
		if (Surface->UpdateBattleViewPosition())
		{
			Surface->UpdateChunks(Field, OptionalTerrainPalette.IsEmpty() ? Sim.GetTerrainPalette() : OptionalTerrainPalette,
				&Sim, nullptr, false);
		}
		return;
	}

	// 修订号覆盖部分水火事件，直接写入环境数组仍由周期比对兜底。
	UpdateTerrainMeshes(Sim, /*bRebuild=*/false);

	LastSyncedTerrainRevision = CurrentRevision;
	LastSyncedTimeOfDayNormalized = Env.GetWrappedTimeOfDay();
	LastSyncedWetness = Env.AmbientWetness;
	LastSyncedColdness = Env.AmbientColdness;
	ShadingRefreshAccumulator = 0.0f;
}

UWSFTerrainSurfaceComponent::EGroundStyle UWSFTerrainSurfaceComponent::ResolveGroundStyle(const UWSFTerrainProfile* Profile)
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

FLinearColor UWSFTerrainSurfaceComponent::ComputeGroundBaseColor(
	const FWSFBattleField25D& Field, EGroundStyle Style, int32 CellX, int32 CellY, bool bHasWater, int32 OverrideSlot) const
{
	using namespace WSFTerrainPaletteColors;

	const FWSFBattleCell& Cell = Field.GetCell(CellX, CellY);
	const int32 Slot = OverrideSlot == INDEX_NONE
		? Cell.VisualBase() : OverrideSlot;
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

FLinearColor UWSFTerrainSurfaceComponent::ComputeCellGroundColor(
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

void AWSFDynamicBattleTerrainActor::UpdateTerrainMeshes(const FWSFBattleSimulation& Simulation, bool bRebuild)
{
	using namespace UE::Geometry;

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
	UWSFTerrainSurfaceComponent::EGroundStyle Styles[256] = {};
	for (int32 Index = 0; Index < FMath::Min(ActivePalette.Num(), 256); ++Index)
	{
		Styles[Index] = UWSFTerrainSurfaceComponent::ResolveGroundStyle(ActivePalette[Index]);
	}

	if (!Changes) { Changes = MakeShared<FWSFBattleTerrainChanges>(); }
	const bool bExplicitView = bPendingBattleView;
	bPendingBattleView = false;
	const TConstArrayView<uint8> StyleBytes(reinterpret_cast<const uint8*>(Styles), sizeof(Styles));
	const bool bSparseWater = IsValid(WaterMaterial);
	const bool bSoilChanged = Surface->SyncBattleSoil(Field, Simulation.GetEnvironmentSimulator());
	if (!Changes->Collect(Simulation, StyleBytes, Surface->bGroundPaletteDirty, bSparseWater))
	{
		// 纯移镜、预测视锥收敛和单位移动仍需选档，不访问碰撞、水网或全图颜色。
		if (Surface->UpdateBattleViewPosition() || bSoilChanged || bExplicitView || Changes->bReviewView || Surface->TerrainStats.Predicted > 0)
		{
			Surface->UpdateChunks(Field, OptionalTerrainPalette.IsEmpty() ? Simulation.GetTerrainPalette() : OptionalTerrainPalette,
				&Simulation, nullptr, false);
		}
		return;
	}
	const bool bTopologyChanged = Changes->bFieldChanged && UpdatePatchLevels(Field);
	const bool bForceGeometry = bRebuild || bTopologyChanged;
	FDynamicMesh3* GroundMesh = GroundMeshComponent->GetMesh();
	FDynamicMesh3* WaterMesh = WaterMeshComponent->GetMesh();
	const int32 NumVertsX = Field.GridWidth + 2;
	const int32 NumVertsY = Field.GridHeight + 2;
	// 基础碰撞网格在鞍点误差越过阈值时要重建，显示分块仍可原地更新。
	// 同局同尺寸才短暂保留旧碰撞格心。它包含障碍抬升，不能从逻辑格快照直接还原。
	TArray<double> Previous;
	if (bForceGeometry)
	{
		if (!bRebuild && Surface->RenderCache && !Surface->bGroundPaletteDirty && Surface->MatchesTopology(Field)
			&& GroundMesh && GroundMesh->VertexCount() >= NumVertsX * NumVertsY
			&& Surface->BattleCellColors.Num() == Field.GetNumCells())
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
		BuildGridTopology(Field, false);
	}
	const bool bFullDisplay = bForceGeometry && Previous.IsEmpty();
	const int32 ExpectedVertices = NumVertsX * NumVertsY + PatchVertices.Num();
	if (!GroundMesh || GroundMesh->VertexCount() != ExpectedVertices)
	{
		return;
	}

	// 拓扑重建后不能按顶点数推断水面仍匹配，细分位置可能已经改变。
	// 仅旧图在首次积水时建立整图水网并在退水时隐藏复用。使用水材质时只维护下方的稀疏分块。
	const bool bForceWater = !bSparseWater && (bForceGeometry || WaterMesh->VertexCount() == 0);
	if (bSparseWater || bForceWater)
	{
		if (!bSparseWater && Changes->bHasWater)
		{
			BuildGridTopology(Field, true);
		}
		else
		{
			if (WaterMesh->VertexCount() != 0)
			{
				WaterMesh->Clear();
				CastChecked<UWSFBattleWaterMeshComponent>(WaterMeshComponent.Get())->SetWaterGroups(nullptr);
				WaterMeshComponent->NotifyMeshUpdated();
			}
			WaterMesh = nullptr;
		}
	}

	// 格心色独立于碰撞拓扑，重建或改档都能复用。边界重复顶点与细分点无需分配颜色。
	Surface->BattleCellColors.SetNumUninitialized(Field.GetNumCells(), EAllowShrinking::No);
	FDynamicMeshColorOverlay* WaterColors = WaterMesh ? WaterMesh->Attributes()->PrimaryColors() : nullptr;
	bool bGroundChanged = bForceGeometry;
	// 分块地面用湿格保护岸线，同时限制旧图的正残差。更新边界依赖干湿转换，与波纹和水深变化解耦。
	if (WaterMesh) { Surface->PrepareDryWaterOffsets(Field); }
	const bool bTrackWater = bSparseWater ? Changes->bHasWater || !Surface->WetDetailCells.IsEmpty() : WaterMesh != nullptr;
	if (bTrackWater && Surface->WetDetailCells.Num() != Field.GetNumCells())
	{
		Surface->WetDetailCells.Init(false, Field.GetNumCells());
	}
	// 完全退水时即使拓扑重建清掉了水网，仍需恢复残差和植被根部。
	if (!bTrackWater && !Surface->WetDetailCells.IsEmpty())
	{
		// 碰撞重建恰逢最后一格退水时，新水网可能根本不生成，必须主动撤回旧岸线的保护档。
		if (!Previous.IsEmpty())
		{
			for (int32 I = 0; I < Surface->WetDetailCells.Num(); ++I)
			{
				// 和普通退水一致，旧图必须补传湿度并通知显示地面重新贴合植被。
				if (Surface->WetDetailCells[I])
				{
					Surface->MarkChunkCells(I % Field.GridWidth, I / Field.GridWidth, !Surface->TerrainLayers.DetailCm.IsEmpty(), true);
				}
			}
		}
		else { Surface->bGroundPaletteDirty = true; }
		Surface->WetDetailCells.Reset();
	}
	// 默认干格下沉已留有安全距离。旧图先扣除负残差占用的部分，更深的凹坑另由逐顶点下沉量保护。
	// 直接复用基础网格的面片分级直方图。没有超限鞍点时省去邻格查询。
	const float Allowance = -UWSFTerrainSurfaceComponent::DryOffsetCm - UWSFTerrainSurfaceComponent::SurfaceGapCm;
	const float Clearance = Surface->TerrainLayers.DetailCm.IsEmpty() ? Allowance
		: Allowance - FMath::Clamp(Surface->TerrainLayers.DetailLimitCm, 0.f, Allowance);
	int32 FirstRisk = 0;
	bool bRisk = false;
	if (WaterMesh)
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
				bRisk = true;
				break;
			}
		}
	}
	// 新建水网必须同时初始化远处干坡，普通刷新只访问变化块及仍在闪烁或起波的块。
	constexpr int32 Side = WSFTerrainChunkGrid::Side;
	const bool bAllVertices = bForceGeometry || (WaterMesh && bForceWater);
	for (int32 Vy = 0; Vy < NumVertsY; ++Vy)
	{
		const int32 Cy = FMath::Clamp(Vy - 1, 0, Field.GridHeight - 1);
		const int32 RowStart = (Cy / Side) * Changes->Size.X;
		for (int32 Vx = 0; Vx < NumVertsX; ++Vx)
		{
			const int32 Cx = FMath::Clamp(Vx - 1, 0, Field.GridWidth - 1);
			auto& Block = Changes->Blocks[RowStart + Cx / Side];
			if (!bAllVertices && !Block.bDirty)
			{
				// 顶点 0 与 1 共用格子 0，末块同样包含最右侧重复点。
				Vx = (Cx / Side + 1) * Side;
				if (Vx >= Field.GridWidth) { break; }
				continue;
			}
#if WITH_DEV_AUTOMATION_TESTS
			++SyncedTerrainVertices;
#endif
			const int32 Index = Field.GetCellIndex(Cx, Cy);
			const FWSFBattleCell& Cell = Field.GetCell(Cx, Cy);
			const int32 VertId = Vy * NumVertsX + Vx;

			const FWSFCellElementState& Element = Simulation.GetCellElement(Cx, Cy);
			const bool bRippleOnly = !bAllVertices && Block.bRippleOnly;
			if (bRippleOnly)
			{
				// 纯波纹不重查障碍、格心颜色、干坡和静态冰面。
				if (!Surface->WetDetailCells[Index] || Element.bFrozenSurface) { continue; }
			}
			else
			{
				// 只有缺少独立表现的路障才借地面抬高和着色。树干等已有模型的障碍不能改变拾取高度。
				FVector3d GroundPosition = GroundMesh->GetVertex(VertId);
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
					if (!bForceGeometry) { Block.Include(Block.GroundMoves, Vx, Vy); }
				}
				if (Vx == Cx + 1 && Vy == Cy + 1)
				{
					const FLinearColor Color = Surface->ComputeCellGroundColor(Simulation, Field, Environment,
						Styles[Cell.VisualBase()], bBlocked, Cx, Cy, Surface->VisualPulseTimeSeconds);
					const FVector4f NewColor(Color.R, Color.G, Color.B, 1.0f);
					if (!bFullDisplay && (bPositionDirty || Surface->BattleCellColors[Index] != NewColor))
					{
						Surface->MarkChunkCells(Cx, Cy, bPositionDirty);
					}
					Surface->BattleCellColors[Index] = NewColor;
				}
			}

			if (!bTrackWater) { continue; }
			const float Depth = Simulation.GetEnvironmentSimulator().GetWaterDepth(Index);
			const bool bFrozen = Element.bFrozenSurface != 0;
			const bool bWet = bFrozen || Depth > FWSFBattleTerrainChanges::WetDepthThresholdCm;
			if (bool(Surface->WetDetailCells[Index]) != bWet)
			{
				Surface->WetDetailCells[Index] = bWet;
				// 新高度场的水陆切换只改变着色与保护档。旧图还要按水深限制残差。
				if (!bFullDisplay) { Surface->MarkChunkCells(Cx, Cy, !Surface->TerrainLayers.DetailCm.IsEmpty(), true); }
			}
			if (!WaterMesh) { continue; }
			// 旧图直接与上次提交的顶点比较，允许本格累计微小水位变化。
			FVector3d WaterPosition = WaterMesh->GetVertex(VertId);
			float DryOffset = Surface->DryWaterOffsets.IsValidIndex(Index) ? Surface->DryWaterOffsets[Index] : UWSFTerrainSurfaceComponent::DryOffsetCm;
			if (!bWet && bRisk)
			{
				DryOffset -= DryPatchOffset(Field, Cx, Cy, PatchLevels, FirstRisk, Clearance);
			}
			const double WaterZ = double(Cell.BaseHeight) + (bWet ? FMath::Max(Depth, UWSFTerrainSurfaceComponent::WetLiftCm) : DryOffset);
			if (bForceWater || !FMath::IsNearlyEqual(WaterPosition.Z, WaterZ, 0.5))
			{
				WaterPosition.Z = WaterZ;
				WaterMesh->SetVertex(VertId, WaterPosition);
				if (!bForceWater) { Block.Include(Block.WaterMoves, Vx, Vy); }
			}
			if (!WaterColors || !bWet)
			{
				continue;
			}

			const float Phase = Surface->VisualPulseTimeSeconds * 3.2f
				+ static_cast<float>(WaterPosition.X) * 0.008f + static_cast<float>(WaterPosition.Y) * 0.011f;
			const float Ripple = bFrozen ? 0.f : .5f + .5f * FMath::Sin(Phase);
			const FVector4f NewTint = WSFBattleWaterTint::Resolve(Simulation, Index, Depth, Ripple);
			if (bForceWater || WaterColors->GetElement(VertId) != NewTint)
			{
				WaterColors->SetElement(VertId, NewTint);
				if (!bForceWater) { Block.Include(Block.WaterTints, Vx, Vy); }
			}
		}
	}

	UpdateMeshPatches(Field, bForceGeometry, WaterMesh && bForceWater);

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
	WaterMeshComponent->SetVisibility(!bSparseWater && Changes->bHasWater, false);
	if (bSparseWater)
	{
		if (Changes->bHasWater) { WaterSurface->UpdateBattle(Simulation, WaterMaterial, *Changes); }
		else { WaterSurface->ResetSurface(); }
	}
	Surface->BattleGround = GroundMeshComponent;
	Surface->bWaterVisible = bSparseWater ? WaterSurface->GetBlockCount() > 0 : WaterMeshComponent->IsVisible();
#if WITH_DEV_AUTOMATION_TESTS
	// 顶点探针可在提交后再次解码材质，不借用仿真对象。
	Surface->OptionalTerrainPalette = OptionalTerrainPalette;
#endif
	Surface->UpdateBattleViewPosition();
	Surface->UpdateChunks(Field, OptionalTerrainPalette.IsEmpty() ? Simulation.GetTerrainPalette() : OptionalTerrainPalette,
		&Simulation, nullptr, bFullDisplay || Surface->bGroundPaletteDirty);
	Surface->bGroundPaletteDirty = false;
}
