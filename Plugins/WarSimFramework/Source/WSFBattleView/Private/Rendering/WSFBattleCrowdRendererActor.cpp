// Copyright WarSim Team. All Rights Reserved.

#include "Rendering/WSFBattleCrowdRendererActor.h"

#include "BattleField/WSFBattleField25D.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Data/WSFTroopTypes.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Tags/WSFUnitTags.h"
#include "UObject/ConstructorHelpers.h"
#include "WSFBattleWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleCrowdRendererActor)

namespace WSFCrowdColors
{
	// Left Faction: Historical Azure-Indigo | Right Faction: Historical Vermilion-Crimson
	static constexpr FLinearColor LeftInfantryAzure(0.085f, 0.340f, 0.790f, 1.0f);
	static constexpr FLinearColor RightInfantryVermilion(0.820f, 0.135f, 0.095f, 1.0f);

	static constexpr FLinearColor LeftMountIndigo(0.052f, 0.205f, 0.510f, 1.0f);
	static constexpr FLinearColor RightMountChestnut(0.490f, 0.085f, 0.055f, 1.0f);

	static constexpr FLinearColor LeftRangedSky(0.180f, 0.540f, 0.940f, 1.0f);
	static constexpr FLinearColor RightRangedCoral(0.940f, 0.290f, 0.140f, 1.0f);

	static constexpr FLinearColor LeftHeroRoyalAzure(0.120f, 0.520f, 1.000f, 1.0f);
	static constexpr FLinearColor RightHeroImperialRed(1.000f, 0.200f, 0.100f, 1.0f);
	static constexpr FLinearColor HeroCrownGold(1.000f, 0.760f, 0.110f, 1.0f);

	static constexpr FLinearColor WeaponSteelGrey(0.680f, 0.710f, 0.750f, 1.0f);
	static constexpr FLinearColor HitFlashIvory(1.000f, 0.930f, 0.680f, 1.0f);
	static constexpr FLinearColor TorchFlameOrange(1.000f, 0.540f, 0.085f, 1.0f);
	static constexpr FLinearColor ProjectileIronTan(0.820f, 0.760f, 0.620f, 1.0f);
	static constexpr FLinearColor FireProjectileBlaze(1.000f, 0.380f, 0.045f, 1.0f);

	static constexpr FLinearColor BannerPoleWood(0.240f, 0.165f, 0.092f, 1.0f);
	static constexpr FLinearColor LeftBannerAzure(0.110f, 0.460f, 0.950f, 1.0f);
	static constexpr FLinearColor RightBannerVermilion(0.920f, 0.170f, 0.110f, 1.0f);
}

namespace
{
	/**
	 * Default zero-asset built-in ISM + Hero silhouette render backend implementation.
	 */
	class FWSFBuiltinISMCrowdRenderBackend final : public IWSFSoldierRenderBackend
	{
	public:
		virtual void InitializeBackend(AActor* OwnerActor) override
		{
			OwnerCrowdActor = Cast<AWSFBattleCrowdRendererActor>(OwnerActor);
			if (OwnerCrowdActor.IsValid())
			{
				OwnerCrowdActor->InitializeBuiltinISMBackend();
			}
		}

		virtual void SyncBattleFrame(const FWSFBattleSimulation& Sim, float InterpAlpha, float DeltaSeconds) override
		{
			if (OwnerCrowdActor.IsValid())
			{
				OwnerCrowdActor->SyncBuiltinISMFrame(Sim, InterpAlpha, DeltaSeconds);
			}
		}

		virtual void PlayHeroSkillAnimation(const FWSFHeroId& HeroId, const FWSFSkillAnimTrackKey& Key) override
		{
			if (OwnerCrowdActor.IsValid())
			{
				OwnerCrowdActor->PlayBuiltinSkillAnimation(HeroId, Key.PlayRate);
			}
		}

		virtual void ResetBackend() override
		{
			if (OwnerCrowdActor.IsValid())
			{
				OwnerCrowdActor->ClearAllISMs();
			}
		}

	private:
		TWeakObjectPtr<AWSFBattleCrowdRendererActor> OwnerCrowdActor;
	};

	enum class EWSFVisualArchetype : uint8
	{
		Infantry,
		SpearPhalanx,
		Cavalry,
		Ranged
	};

	EWSFVisualArchetype ClassifySquadArchetype(const FWSFSquadRuntime* Squad, const FWSFUnitSoA& Units, int32 UnitIdx)
	{
		if (Squad)
		{
			if (Squad->TrajectoryType != EWSFProjectileTrajectory::None
				|| Squad->TroopCategoryTag.MatchesTag(WSFTags::Troop::Ranged))
			{
				return EWSFVisualArchetype::Ranged;
			}

			if (Squad->bIsMountedCavalry
				|| Squad->TroopCategoryTag.MatchesTag(WSFTags::Troop::Cavalry)
				|| Squad->MovementTypeTag.MatchesTag(WSFTags::MoveType::Cavalry))
			{
				return EWSFVisualArchetype::Cavalry;
			}

			if (Squad->TroopCategoryTag.MatchesTag(WSFTags::Troop::Spear))
			{
				return EWSFVisualArchetype::SpearPhalanx;
			}

			const FString CatStr = Squad->TroopCategoryTag.ToString();
			const FString MoveStr = Squad->MovementTypeTag.ToString();
			if (CatStr.Contains(TEXT("Cav"), ESearchCase::IgnoreCase)
				|| MoveStr.Contains(TEXT("Cav"), ESearchCase::IgnoreCase)
				|| MoveStr.Contains(TEXT("Mount"), ESearchCase::IgnoreCase))
			{
				return EWSFVisualArchetype::Cavalry;
			}

			if (CatStr.Contains(TEXT("Spear"), ESearchCase::IgnoreCase)
				|| CatStr.Contains(TEXT("Pike"), ESearchCase::IgnoreCase)
				|| CatStr.Contains(TEXT("Halberd"), ESearchCase::IgnoreCase))
			{
				return EWSFVisualArchetype::SpearPhalanx;
			}
		}

		// Genre-agnostic physics fallback when GameplayTags are omitted
		if (Units.AttackRange[UnitIdx] > 320.0f)
		{
			return EWSFVisualArchetype::Ranged;
		}
		if (Units.MoveSpeed[UnitIdx] >= 460.0f || Units.BaseMass[UnitIdx] >= 150.0f)
		{
			return EWSFVisualArchetype::Cavalry;
		}
		if (Units.BracingMassMult[UnitIdx] >= 2.35f)
		{
			return EWSFVisualArchetype::SpearPhalanx;
		}

		return EWSFVisualArchetype::Infantry;
	}
}

AWSFBattleCrowdRendererActor::AWSFBattleCrowdRendererActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
	SetRootComponent(SceneRoot);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> ConeFinder(TEXT("/Engine/BasicShapes/Cone.Cone"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ShapeMatFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));

	UStaticMesh* CylinderMesh = CylinderFinder.Succeeded() ? CylinderFinder.Object : nullptr;
	UStaticMesh* ConeMesh = ConeFinder.Succeeded() ? ConeFinder.Object : nullptr;
	UStaticMesh* CubeMesh = CubeFinder.Succeeded() ? CubeFinder.Object : nullptr;
	UStaticMesh* SphereMesh = SphereFinder.Succeeded() ? SphereFinder.Object : nullptr;
	BaseShapeMaterial = ShapeMatFinder.Succeeded() ? ShapeMatFinder.Object : nullptr;

	LeftInfantryISM      = CreateCrowdISM(TEXT("LeftInfantryISM"), CylinderMesh, true);
	RightInfantryISM     = CreateCrowdISM(TEXT("RightInfantryISM"), CylinderMesh, true);
	LeftCavalryMountISM  = CreateCrowdISM(TEXT("LeftCavalryMountISM"), CubeMesh, true);
	RightCavalryMountISM = CreateCrowdISM(TEXT("RightCavalryMountISM"), CubeMesh, true);
	LeftRangedISM        = CreateCrowdISM(TEXT("LeftRangedISM"), ConeMesh, true);
	RightRangedISM       = CreateCrowdISM(TEXT("RightRangedISM"), ConeMesh, true);
	WeaponShaftISM       = CreateCrowdISM(TEXT("WeaponShaftISM"), ConeMesh, false);

	LeftHeroISM          = CreateCrowdISM(TEXT("LeftHeroISM"), CylinderMesh, true);
	RightHeroISM         = CreateCrowdISM(TEXT("RightHeroISM"), CylinderMesh, true);
	HeroBeaconISM        = CreateCrowdISM(TEXT("HeroBeaconISM"), ConeMesh, false);

	HitFlashISM          = CreateCrowdISM(TEXT("HitFlashISM"), CylinderMesh, false);
	TorchFlameISM        = CreateCrowdISM(TEXT("TorchFlameISM"), SphereMesh, false);
	ProjectileISM        = CreateCrowdISM(TEXT("ProjectileISM"), ConeMesh, false);
	FireProjectileISM    = CreateCrowdISM(TEXT("FireProjectileISM"), ConeMesh, false);

	BannerPoleISM        = CreateCrowdISM(TEXT("BannerPoleISM"), CylinderMesh, true);
	LeftBannerFlagISM    = CreateCrowdISM(TEXT("LeftBannerFlagISM"), CubeMesh, true);
	RightBannerFlagISM   = CreateCrowdISM(TEXT("RightBannerFlagISM"), CubeMesh, true);
}

UInstancedStaticMeshComponent* AWSFBattleCrowdRendererActor::CreateCrowdISM(
	const FName& ComponentName,
	UStaticMesh* MeshAsset,
	bool bCastDynamicShadow)
{
	UInstancedStaticMeshComponent* NewISM = CreateDefaultSubobject<UInstancedStaticMeshComponent>(ComponentName);
	NewISM->SetupAttachment(SceneRoot);
	NewISM->SetMobility(EComponentMobility::Movable);
	NewISM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	NewISM->SetGenerateOverlapEvents(false);
	NewISM->SetCanEverAffectNavigation(false);
	NewISM->SetCastShadow(bCastDynamicShadow);
	if (MeshAsset)
	{
		NewISM->SetStaticMesh(MeshAsset);
	}
	return NewISM;
}

void AWSFBattleCrowdRendererActor::BeginPlay()
{
	Super::BeginPlay();
	SetActorLocation(FVector::ZeroVector);
	SetActorRotation(FRotator::ZeroRotator);
	EnsureDefaultRenderBackend();
	if (UWSFBattleWorldSubsystem* Subsystem = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
	{
		// 逐次接收通知，不依赖渲染帧轮询，避免同一渲染帧内的多个逻辑步漏播。
		Subsystem->GetSimulation().OnSkillAnimation.AddWeakLambda(this, [this](FWSFHeroId Id, const FWSFSkillAnimTrackKey& Key)
		{
			if (ActiveRenderBackend.IsValid())
			{
				ActiveRenderBackend->PlayHeroSkillAnimation(Id, Key);
			}
		});
		Subsystem->OnBattlePhaseChanged.AddWeakLambda(this, [this](EWSFBattlePhase Phase)
		{
			if (Phase == EWSFBattlePhase::PreBattleDeployment)
			{
				SkillPoses.Reset();
			}
		});
	}
}

void AWSFBattleCrowdRendererActor::PlayBuiltinSkillAnimation(const FWSFHeroId& HeroId, float PlayRate)
{
	SkillPoses.Add(HeroId, FSkillPose{ AnimClockSeconds, PlayRate });
}

void AWSFBattleCrowdRendererActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWSFBattleWorldSubsystem* Subsystem = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
	{
		Subsystem->GetSimulation().OnSkillAnimation.RemoveAll(this);
		Subsystem->OnBattlePhaseChanged.RemoveAll(this);
	}
	if (ActiveRenderBackend.IsValid())
	{
		ActiveRenderBackend->ResetBackend();
	}
	Super::EndPlay(EndPlayReason);
}

void AWSFBattleCrowdRendererActor::EnsureDefaultRenderBackend()
{
	if (!ActiveRenderBackend.IsValid())
	{
		ActiveRenderBackend = MakeShared<FWSFBuiltinISMCrowdRenderBackend>();
		ActiveRenderBackend->InitializeBackend(this);
	}
}

void AWSFBattleCrowdRendererActor::SetRenderBackend(TSharedPtr<IWSFSoldierRenderBackend> NewBackend)
{
	if (ActiveRenderBackend.IsValid())
	{
		ActiveRenderBackend->ResetBackend();
	}
	ClearAllISMs();

	ActiveRenderBackend = MoveTemp(NewBackend);
	if (ActiveRenderBackend.IsValid())
	{
		ActiveRenderBackend->InitializeBackend(this);
	}
	else if (HasActorBegunPlay())
	{
		EnsureDefaultRenderBackend();
	}
}

void AWSFBattleCrowdRendererActor::InitializeBuiltinISMBackend()
{
	InitializeDynamicMaterials();
}

void AWSFBattleCrowdRendererActor::SyncBuiltinISMFrame(
	const FWSFBattleSimulation& Simulation,
	float InterpAlpha,
	float DeltaSeconds)
{
	AnimClockSeconds += DeltaSeconds;
	RenderUnitsAndHeroes(Simulation, InterpAlpha);
	RenderProjectiles(Simulation, InterpAlpha);
	RenderSquadBanners(Simulation);
}

void AWSFBattleCrowdRendererActor::InitializeDynamicMaterials()
{
	using namespace WSFCrowdColors;

	ManagedMIDs.Reset();

	ApplyTintedMaterial(LeftInfantryISM, LeftInfantryAzure);
	ApplyTintedMaterial(RightInfantryISM, RightInfantryVermilion);
	ApplyTintedMaterial(LeftCavalryMountISM, LeftMountIndigo);
	ApplyTintedMaterial(RightCavalryMountISM, RightMountChestnut);
	ApplyTintedMaterial(LeftRangedISM, LeftRangedSky);
	ApplyTintedMaterial(RightRangedISM, RightRangedCoral);
	ApplyTintedMaterial(WeaponShaftISM, WeaponSteelGrey);

	ApplyTintedMaterial(LeftHeroISM, LeftHeroRoyalAzure);
	ApplyTintedMaterial(RightHeroISM, RightHeroImperialRed);
	ApplyTintedMaterial(HeroBeaconISM, HeroCrownGold);

	ApplyTintedMaterial(HitFlashISM, HitFlashIvory);
	ApplyTintedMaterial(TorchFlameISM, TorchFlameOrange);
	ApplyTintedMaterial(ProjectileISM, ProjectileIronTan);
	ApplyTintedMaterial(FireProjectileISM, FireProjectileBlaze);

	ApplyTintedMaterial(BannerPoleISM, BannerPoleWood);
	ApplyTintedMaterial(LeftBannerFlagISM, LeftBannerAzure);
	ApplyTintedMaterial(RightBannerFlagISM, RightBannerVermilion);
}

UMaterialInstanceDynamic* AWSFBattleCrowdRendererActor::ApplyTintedMaterial(
	UInstancedStaticMeshComponent* TargetISM,
	const FLinearColor& ColorTint)
{
	if (!TargetISM || !BaseShapeMaterial)
	{
		return nullptr;
	}

	UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(BaseShapeMaterial, this);
	if (MID)
	{
		MID->SetVectorParameterValue(TEXT("Color"), ColorTint);
		MID->SetVectorParameterValue(TEXT("BaseColor"), ColorTint);
		TargetISM->SetMaterial(0, MID);
		ManagedMIDs.Add(MID);
	}
	return MID;
}

void AWSFBattleCrowdRendererActor::SyncISMTransforms(
	UInstancedStaticMeshComponent* TargetISM,
	const TArray<FTransform>& DesiredTransforms)
{
	if (!TargetISM)
	{
		return;
	}

	const int32 DesiredCount = DesiredTransforms.Num();
	const int32 ExistingCount = TargetISM->GetInstanceCount();

	if (DesiredCount == 0)
	{
		if (ExistingCount > 0)
		{
			TargetISM->ClearInstances();
		}
		return;
	}

	if (ExistingCount == 0)
	{
		TargetISM->AddInstances(DesiredTransforms, /*bShouldReturnIndices=*/false, /*bWorldSpace=*/true);
		return;
	}

	if (ExistingCount == DesiredCount)
	{
		TargetISM->BatchUpdateInstancesTransforms(
			0,
			DesiredTransforms,
			/*bWorldSpace=*/true,
			/*bMarkRenderStateDirty=*/true,
			/*bTeleport=*/true);
		return;
	}

	if (DesiredCount < ExistingCount)
	{
		// If count shrank drastically (e.g. battle reset), clear & rebuild cleanly; otherwise trim tail instances
		if (ExistingCount - DesiredCount > 64)
		{
			TargetISM->ClearInstances();
			TargetISM->AddInstances(DesiredTransforms, /*bShouldReturnIndices=*/false, /*bWorldSpace=*/true);
			return;
		}

		for (int32 RemoveIdx = ExistingCount - 1; RemoveIdx >= DesiredCount; --RemoveIdx)
		{
			TargetISM->RemoveInstance(RemoveIdx);
		}
		TargetISM->BatchUpdateInstancesTransforms(
			0,
			DesiredTransforms,
			/*bWorldSpace=*/true,
			/*bMarkRenderStateDirty=*/true,
			/*bTeleport=*/true);
		return;
	}

	// DesiredCount > ExistingCount: batch-update existing prefix and append newly spawned tail
	TArray<FTransform> PrefixSlice;
	PrefixSlice.Append(DesiredTransforms.GetData(), ExistingCount);
	TargetISM->BatchUpdateInstancesTransforms(
		0,
		PrefixSlice,
		/*bWorldSpace=*/true,
		/*bMarkRenderStateDirty=*/false,
		/*bTeleport=*/true);

	TArray<FTransform> AppendedSlice;
	AppendedSlice.Append(DesiredTransforms.GetData() + ExistingCount, DesiredCount - ExistingCount);
	TargetISM->AddInstances(AppendedSlice, /*bShouldReturnIndices=*/false, /*bWorldSpace=*/true);
}

void AWSFBattleCrowdRendererActor::ClearAllISMs()
{
	SkillPoses.Reset();
	const TArray<FTransform> Empty;
	SyncISMTransforms(LeftInfantryISM, Empty);
	SyncISMTransforms(RightInfantryISM, Empty);
	SyncISMTransforms(LeftCavalryMountISM, Empty);
	SyncISMTransforms(RightCavalryMountISM, Empty);
	SyncISMTransforms(LeftRangedISM, Empty);
	SyncISMTransforms(RightRangedISM, Empty);
	SyncISMTransforms(WeaponShaftISM, Empty);
	SyncISMTransforms(LeftHeroISM, Empty);
	SyncISMTransforms(RightHeroISM, Empty);
	SyncISMTransforms(HeroBeaconISM, Empty);
	SyncISMTransforms(HitFlashISM, Empty);
	SyncISMTransforms(TorchFlameISM, Empty);
	SyncISMTransforms(ProjectileISM, Empty);
	SyncISMTransforms(FireProjectileISM, Empty);
	SyncISMTransforms(BannerPoleISM, Empty);
	SyncISMTransforms(LeftBannerFlagISM, Empty);
	SyncISMTransforms(RightBannerFlagISM, Empty);
}

void AWSFBattleCrowdRendererActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	EnsureDefaultRenderBackend();

	UWorld* CurrentWorld = GetWorld();
	UWSFBattleWorldSubsystem* BattleSubsystem = CurrentWorld ? CurrentWorld->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		if (ActiveRenderBackend.IsValid())
		{
			ActiveRenderBackend->ResetBackend();
		}
		return;
	}

	const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	const float InterpAlpha = FMath::Clamp(BattleSubsystem->GetRenderInterpolationAlpha(), 0.0f, 1.0f);

	if (ActiveRenderBackend.IsValid())
	{
		ActiveRenderBackend->SyncBattleFrame(Sim, InterpAlpha, DeltaTime);
	}
}

void AWSFBattleCrowdRendererActor::RenderUnitsAndHeroes(const FWSFBattleSimulation& Simulation, float InterpAlpha)
{
	ScratchLeftInfantry.Reset();
	ScratchRightInfantry.Reset();
	ScratchLeftCavalryMount.Reset();
	ScratchRightCavalryMount.Reset();
	ScratchLeftRanged.Reset();
	ScratchRightRanged.Reset();
	ScratchWeapons.Reset();
	ScratchLeftHeroes.Reset();
	ScratchRightHeroes.Reset();
	ScratchHeroBeacons.Reset();
	ScratchHitFlashes.Reset();
	ScratchTorches.Reset();

	const FWSFBattleField25D& Field = Simulation.GetBattleField();
	const FWSFBattleEnvironmentState& Env = Simulation.GetEnvironment();
	const FWSFUnitSoA& Units = Simulation.GetUnits();
	const TArray<FWSFSquadRuntime>& Squads = Simulation.GetSquads();
	const FWSFFactionId LeftFaction = Simulation.GetLeftFactionId();
	const bool bIsNight = Env.IsNightBattle();
	const bool bShowTorches = (bIsNight || Env.IsDuskWindow());

	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (Units.bAlive[UnitIdx] == 0 || Units.AnimState[UnitIdx] == EWSFUnitAnimState::Dead)
		{
			continue;
		}

		const FVector2f InterpPos2D = Units.GetInterpolatedPos2D(UnitIdx, InterpAlpha);
		const bool bIsLeftSide = (Units.FactionId[UnitIdx] == LeftFaction);
		const int32 SquadIdx = Units.SquadIndex[UnitIdx];
		const FWSFSquadRuntime* ParentSquad = Squads.IsValidIndex(SquadIdx) ? &Squads[SquadIdx] : nullptr;

		// 以当前逻辑位置查询夜间视野，插值只用于渲染，防止目标经过光照边缘时闪烁。
		if ((bIsNight || Simulation.IsDayVisionLimited()) && !bIsLeftSide && !Simulation.IsPositionVisibleToFaction(Units.Pos2D[UnitIdx], LeftFaction))
		{
			continue;
		}

		const float GroundZ = Field.IsValidGrid() ? Field.SampleGroundHeight(InterpPos2D) : 0.0f;
		const float FacingYawDeg = FMath::RadiansToDegrees(Units.FacingRad[UnitIdx]);
		const FVector Forward2D(FMath::Cos(Units.FacingRad[UnitIdx]), FMath::Sin(Units.FacingRad[UnitIdx]), 0.0f);
		const FVector Right2D(-Forward2D.Y, Forward2D.X, 0.0f);

		const EWSFUnitAnimState State = Units.AnimState[UnitIdx];
		const float HitFlash = Units.HitFlashTimer[UnitIdx];
		const float FlashScaleBoost = (HitFlash > 0.0f) ? (1.0f + 0.20f * FMath::Clamp(HitFlash * 6.0f, 0.0f, 1.0f)) : 1.0f;

		// --- Towering Hero Commander ---
		if (Units.bIsHero[UnitIdx] != 0)
		{
			float HeroPitch = 0.0f;
			if (State == EWSFUnitAnimState::Charge)
			{
				HeroPitch = -14.0f;
			}
			else if (State == EWSFUnitAnimState::Attack)
			{
				HeroPitch = -20.0f * (0.5f + 0.5f * FMath::Sin(AnimClockSeconds * 16.0f + static_cast<float>(UnitIdx)));
			}
			else if (State == EWSFUnitAnimState::Stagger)
			{
				HeroPitch = 15.0f;
			}

			const FWSFHeroId Id = Simulation.GetHeroes()[Units.HeroRuntimeIndex[UnitIdx]].HeroId;
			if (const FSkillPose* Pose = SkillPoses.Find(Id))
			{
				const float Progress = (AnimClockSeconds - Pose->StartSeconds) * Pose->PlayRate / 0.35f;
				if (Progress >= 1.0f)
				{
					SkillPoses.Remove(Id);
				}
				else if (State != EWSFUnitAnimState::Stagger)
				{
					HeroPitch = -28.0f * FMath::Sin(UE_PI * Progress);
				}
			}

			// Heroic Warhorse Base
			const FVector MountScale(2.25f * FlashScaleBoost, 0.96f * FlashScaleBoost, 1.32f);
			const FVector MountCenter(InterpPos2D.X, InterpPos2D.Y, GroundZ + 50.0f * MountScale.Z);
			const FTransform MountTransform(FRotator(HeroPitch * 0.4f, FacingYawDeg, 0.0f), MountCenter, MountScale);
			if (bIsLeftSide)
			{
				ScratchLeftCavalryMount.Add(MountTransform);
			}
			else
			{
				ScratchRightCavalryMount.Add(MountTransform);
			}

			// Towering Hero Commander Torso
			const FVector HeroScale(1.18f * FlashScaleBoost, 1.18f * FlashScaleBoost, 2.15f * FlashScaleBoost);
			const FVector HeroCenter(InterpPos2D.X, InterpPos2D.Y, GroundZ + 95.0f + 50.0f * HeroScale.Z);
			const FQuat HeroRot = FRotator(HeroPitch, FacingYawDeg, 0.0f).Quaternion();
			const FTransform HeroTransform(HeroRot, HeroCenter, HeroScale);

			if (bIsLeftSide)
			{
				ScratchLeftHeroes.Add(HeroTransform);
			}
			else
			{
				ScratchRightHeroes.Add(HeroTransform);
			}

			// Hero Great-Halberd / Spear
			const FVector SpearPos = HeroCenter + Forward2D * 85.0f + Right2D * 42.0f + FVector(0.0f, 0.0f, 18.0f);
			ScratchWeapons.Add(FTransform(
				FRotator(-74.0f + HeroPitch, FacingYawDeg, 0.0f),
				SpearPos,
				FVector(0.24f, 0.24f, 3.10f)));

			// Soaring Golden Command Crest + Inverted Beacon Cone (unmistakable across 2,000 soldiers)
			const float BobOffset = 16.0f * FMath::Sin(AnimClockSeconds * 3.4f + static_cast<float>(UnitIdx));
			const FVector BeaconCenter(InterpPos2D.X, InterpPos2D.Y, GroundZ + 385.0f + BobOffset);
			ScratchHeroBeacons.Add(FTransform(
				FRotator(180.0f, AnimClockSeconds * 55.0f, 0.0f),
				BeaconCenter,
				FVector(0.88f, 0.88f, 1.45f)));

			if (HitFlash > 0.0f)
			{
				ScratchHitFlashes.Add(FTransform(HeroRot, HeroCenter, HeroScale * 1.12f));
			}

			if (bShowTorches)
			{
				const FVector TorchPos = HeroCenter - Forward2D * 25.0f - Right2D * 45.0f + FVector(0.0f, 0.0f, 85.0f);
				ScratchTorches.Add(FTransform(FRotator::ZeroRotator, TorchPos, FVector(0.55f, 0.55f, 0.72f)));
			}
			continue;
		}

		// --- Regular Troop Unit ---
		const EWSFVisualArchetype Archetype = ClassifySquadArchetype(ParentSquad, Units, UnitIdx);

		float LeanPitchDeg = 0.0f;
		float WidthScaleMult = 1.0f;
		float HeightScaleMult = 1.0f;

		switch (State)
		{
		case EWSFUnitAnimState::March:
			LeanPitchDeg = -5.0f;
			break;
		case EWSFUnitAnimState::Charge:
			LeanPitchDeg = -17.0f;
			break;
		case EWSFUnitAnimState::Attack:
			LeanPitchDeg = -22.0f * (0.45f + 0.55f * FMath::Sin(AnimClockSeconds * 18.0f + static_cast<float>(UnitIdx * 7)));
			break;
		case EWSFUnitAnimState::Brace:
			LeanPitchDeg = -6.0f;
			WidthScaleMult = 1.22f;
			HeightScaleMult = 0.80f;
			break;
		case EWSFUnitAnimState::Stagger:
			LeanPitchDeg = 19.0f;
			break;
		case EWSFUnitAnimState::Routing:
			LeanPitchDeg = -11.0f;
			HeightScaleMult = 0.94f;
			break;
		default:
			break;
		}

		const FRotator UnitRot(LeanPitchDeg, FacingYawDeg, 0.0f);

		if (Archetype == EWSFVisualArchetype::Cavalry)
		{
			// Elongated Warhorse Mount + Mounted Rider
			const FVector MountScale(1.52f * FlashScaleBoost, 0.62f * WidthScaleMult * FlashScaleBoost, 0.88f * HeightScaleMult);
			const FVector MountPos(InterpPos2D.X, InterpPos2D.Y, GroundZ + 50.0f * MountScale.Z);
			const FTransform MountTransform(FRotator(LeanPitchDeg * 0.45f, FacingYawDeg, 0.0f), MountPos, MountScale);

			const FVector RiderScale(0.56f * FlashScaleBoost, 0.56f * FlashScaleBoost, 1.12f * HeightScaleMult * FlashScaleBoost);
			const FVector RiderPos(InterpPos2D.X, InterpPos2D.Y, GroundZ + 68.0f * HeightScaleMult + 50.0f * RiderScale.Z);
			const FTransform RiderTransform(UnitRot, RiderPos, RiderScale);

			if (bIsLeftSide)
			{
				ScratchLeftCavalryMount.Add(MountTransform);
				ScratchLeftInfantry.Add(RiderTransform);
			}
			else
			{
				ScratchRightCavalryMount.Add(MountTransform);
				ScratchRightInfantry.Add(RiderTransform);
			}

			// Cavalry Lance leveled forward on Charge/Attack
			const float LancePitch = (State == EWSFUnitAnimState::Charge || State == EWSFUnitAnimState::Attack) ? -87.0f : -62.0f;
			const FVector LancePos = RiderPos + Forward2D * 58.0f + Right2D * 24.0f;
			ScratchWeapons.Add(FTransform(FRotator(LancePitch, FacingYawDeg, 0.0f), LancePos, FVector(0.14f, 0.14f, 2.15f)));

			if (HitFlash > 0.0f)
			{
				ScratchHitFlashes.Add(FTransform(UnitRot, RiderPos, RiderScale * 1.18f));
			}
		}
		else if (Archetype == EWSFVisualArchetype::Ranged)
		{
			const FVector ArcherScale(
				0.64f * WidthScaleMult * FlashScaleBoost,
				0.64f * WidthScaleMult * FlashScaleBoost,
				1.32f * HeightScaleMult * FlashScaleBoost);
			const FVector ArcherPos(InterpPos2D.X, InterpPos2D.Y, GroundZ + 50.0f * ArcherScale.Z);
			const FTransform ArcherTransform(UnitRot, ArcherPos, ArcherScale);

			if (bIsLeftSide)
			{
				ScratchLeftRanged.Add(ArcherTransform);
			}
			else
			{
				ScratchRightRanged.Add(ArcherTransform);
			}

			if (HitFlash > 0.0f)
			{
				ScratchHitFlashes.Add(FTransform(UnitRot, ArcherPos, FVector(0.70f, 0.70f, ArcherScale.Z * 1.08f)));
			}
		}
		else
		{
			// Infantry or Heavy Spear Phalanx
			const FVector InfScale(
				0.62f * WidthScaleMult * FlashScaleBoost,
				0.62f * WidthScaleMult * FlashScaleBoost,
				1.36f * HeightScaleMult * FlashScaleBoost);
			const FVector InfPos(InterpPos2D.X, InterpPos2D.Y, GroundZ + 50.0f * InfScale.Z);
			const FTransform InfTransform(UnitRot, InfPos, InfScale);

			if (bIsLeftSide)
			{
				ScratchLeftInfantry.Add(InfTransform);
			}
			else
			{
				ScratchRightInfantry.Add(InfTransform);
			}

			if (Archetype == EWSFVisualArchetype::SpearPhalanx || State == EWSFUnitAnimState::Brace || State == EWSFUnitAnimState::Attack)
			{
				const bool bLongPike = (Archetype == EWSFVisualArchetype::SpearPhalanx);
				float PikePitch = bLongPike ? -55.0f : -45.0f;
				if (State == EWSFUnitAnimState::Brace)
				{
					PikePitch = -76.0f; // Braced wall of pikes leveled toward oncoming cavalry!
				}
				else if (State == EWSFUnitAnimState::Attack || State == EWSFUnitAnimState::Charge)
				{
					PikePitch = -84.0f;
				}

				const float ForwardOffset = (State == EWSFUnitAnimState::Brace) ? 62.0f : 44.0f;
				const FVector PikePos = InfPos + Forward2D * ForwardOffset + Right2D * 20.0f + FVector(0.0f, 0.0f, 6.0f);
				ScratchWeapons.Add(FTransform(
					FRotator(PikePitch, FacingYawDeg, 0.0f),
					PikePos,
					FVector(0.13f, 0.13f, bLongPike ? 2.10f : 1.35f)));
			}

			if (HitFlash > 0.0f)
			{
				ScratchHitFlashes.Add(FTransform(UnitRot, InfPos, InfScale * 1.16f));
			}
		}

		if (bShowTorches && Units.bCarriesTorch[UnitIdx] != 0 && (UnitIdx % 3 == 0))
		{
			const float FlickerScale = 0.28f + 0.05f * FMath::Sin(AnimClockSeconds * 11.0f + static_cast<float>(UnitIdx));
			const FVector TorchPos(InterpPos2D.X - Right2D.X * 22.0f, InterpPos2D.Y - Right2D.Y * 22.0f, GroundZ + 168.0f);
			ScratchTorches.Add(FTransform(FRotator::ZeroRotator, TorchPos, FVector(FlickerScale, FlickerScale, FlickerScale * 1.35f)));
		}
	}

	SyncISMTransforms(LeftInfantryISM, ScratchLeftInfantry);
	SyncISMTransforms(RightInfantryISM, ScratchRightInfantry);
	SyncISMTransforms(LeftCavalryMountISM, ScratchLeftCavalryMount);
	SyncISMTransforms(RightCavalryMountISM, ScratchRightCavalryMount);
	SyncISMTransforms(LeftRangedISM, ScratchLeftRanged);
	SyncISMTransforms(RightRangedISM, ScratchRightRanged);
	SyncISMTransforms(WeaponShaftISM, ScratchWeapons);
	SyncISMTransforms(LeftHeroISM, ScratchLeftHeroes);
	SyncISMTransforms(RightHeroISM, ScratchRightHeroes);
	SyncISMTransforms(HeroBeaconISM, ScratchHeroBeacons);
	SyncISMTransforms(HitFlashISM, ScratchHitFlashes);
	SyncISMTransforms(TorchFlameISM, ScratchTorches);
}

void AWSFBattleCrowdRendererActor::RenderProjectiles(const FWSFBattleSimulation& Simulation, float InterpAlpha)
{
	ScratchProjectiles.Reset();
	ScratchFireProjectiles.Reset();

	const TArray<FWSFProjectileInstance>& Projectiles = Simulation.GetProjectiles();
	for (const FWSFProjectileInstance& Proj : Projectiles)
	{
		if (!Proj.bActive)
		{
			continue;
		}

		const FVector3f InterpPos3f = FMath::Lerp(Proj.PrevPos3D, Proj.Pos3D, InterpAlpha);
		const FVector WorldPos(InterpPos3f.X, InterpPos3f.Y, InterpPos3f.Z);

		FVector VelDir(Proj.Vel3D.X, Proj.Vel3D.Y, Proj.Vel3D.Z);
		if (!VelDir.Normalize())
		{
			VelDir = FVector::ForwardVector;
		}

		// Align Cone's local +Z tip directly along 3D flight velocity vector
		const FRotator ArrowRot = FRotationMatrix::MakeFromZ(VelDir).Rotator();

		const bool bIsSiegeBoulder = (Proj.SplashRadius >= 80.0f || Proj.bBreaksFrozenIce);
		const FVector ProjScale = bIsSiegeBoulder
			? FVector(0.85f, 0.85f, 0.95f)
			: FVector(0.14f, 0.14f, 0.95f);

		const FTransform ProjTransform(ArrowRot, WorldPos, ProjScale);
		const bool bIsFireProj = (Proj.ApplyElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire));
		if (bIsFireProj)
		{
			ScratchFireProjectiles.Add(ProjTransform);
		}
		else
		{
			ScratchProjectiles.Add(ProjTransform);
		}
	}

	SyncISMTransforms(ProjectileISM, ScratchProjectiles);
	SyncISMTransforms(FireProjectileISM, ScratchFireProjectiles);
}

void AWSFBattleCrowdRendererActor::RenderSquadBanners(const FWSFBattleSimulation& Simulation)
{
	ScratchBannerPoles.Reset();
	ScratchLeftFlags.Reset();
	ScratchRightFlags.Reset();

	const FWSFBattleField25D& Field = Simulation.GetBattleField();
	const FWSFBattleEnvironmentState& Env = Simulation.GetEnvironment();
	const TArray<FWSFSquadRuntime>& Squads = Simulation.GetSquads();
	const FWSFFactionId LeftFaction = Simulation.GetLeftFactionId();
	const bool bIsNight = Env.IsNightBattle();

	const FVector2f WindVec = Env.GetWindVector();
	float FlagYawDeg = 0.0f;
	if (WindVec.SizeSquared() > 0.002f)
	{
		FlagYawDeg = FMath::RadiansToDegrees(FMath::Atan2(WindVec.Y, WindVec.X));
	}

	for (int32 SquadIdx = 0; SquadIdx < Squads.Num(); ++SquadIdx)
	{
		const FWSFSquadRuntime& Squad = Squads[SquadIdx];
		if (Squad.AliveCount <= 0)
		{
			continue;
		}

		const bool bIsLeftSide = (Squad.FactionId == LeftFaction);
		if ((bIsNight || Simulation.IsDayVisionLimited()) && !bIsLeftSide && !Squad.bVisibleToEnemy)
		{
			continue;
		}

		const float GroundZ = Field.IsValidGrid() ? Field.SampleGroundHeight(Squad.AnchorPos2D) : 0.0f;
		constexpr float PoleHeight = 410.0f;
		const FVector PoleScale(0.13f, 0.13f, PoleHeight / 100.0f);
		const FVector PoleCenter(Squad.AnchorPos2D.X, Squad.AnchorPos2D.Y, GroundZ + PoleHeight * 0.5f);
		ScratchBannerPoles.Add(FTransform(FRotator::ZeroRotator, PoleCenter, PoleScale));

		// War Banner cloth near top of pole, streaming along active wind vector (or squad facing when calm)
		const float EffectiveFlagYaw = (WindVec.SizeSquared() > 0.002f)
			? FlagYawDeg
			: FMath::RadiansToDegrees(Squad.FacingRad) + 180.0f;
		const float FlutterDeg = (4.0f + 12.0f * Env.WindStrength)
			* FMath::Sin(AnimClockSeconds * (4.5f + 5.0f * Env.WindStrength) + static_cast<float>(SquadIdx * 2));
		const float FinalYaw = EffectiveFlagYaw + FlutterDeg;
		const float FinalYawRad = FMath::DegreesToRadians(FinalYaw);

		const FVector FlagScale(1.38f, 0.07f, 0.78f);
		const FVector FlagDir(FMath::Cos(FinalYawRad), FMath::Sin(FinalYawRad), 0.0f);
		const FVector FlagCenter = FVector(Squad.AnchorPos2D.X, Squad.AnchorPos2D.Y, GroundZ + PoleHeight - 46.0f)
			+ FlagDir * (50.0f * FlagScale.X);
		const float RoutingTilt = Squad.bIsRouting ? 28.0f : 0.0f;
		const FTransform FlagTransform(FRotator(RoutingTilt, FinalYaw, 0.0f), FlagCenter, FlagScale);

		if (bIsLeftSide)
		{
			ScratchLeftFlags.Add(FlagTransform);
		}
		else
		{
			ScratchRightFlags.Add(FlagTransform);
		}
	}

	SyncISMTransforms(BannerPoleISM, ScratchBannerPoles);
	SyncISMTransforms(LeftBannerFlagISM, ScratchLeftFlags);
	SyncISMTransforms(RightBannerFlagISM, ScratchRightFlags);
}
