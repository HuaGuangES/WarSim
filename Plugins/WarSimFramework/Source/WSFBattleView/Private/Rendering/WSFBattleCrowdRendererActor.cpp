// Copyright WarSim Team. All Rights Reserved.

#include "Rendering/WSFBattleCrowdRendererActor.h"

#include "BattleField/WSFBattleField25D.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Data/WSFTroopTypes.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Math/Interval.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Tags/WSFUnitTags.h"
#include "Terrain/WSFBattleGroundPatch.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFWaterSurfaceComponent.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "WSFBattleWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleCrowdRendererActor)

/**
 * @file WSFBattleCrowdRendererActor.cpp
 * @brief 群体表现后端的生命周期、动作采样与实例同步。
 */

namespace WSFCrowdColors
{
	// 左右阵营分别采用靛蓝与朱红，便于远景辨识。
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
	/** 从两端剔除未变槽位，中间合并为一次批量提交。全员移动时只需检查首尾。 */
	template<typename TMatches>
	FInt32Interval ChangedInstanceRange(int32 Count, TMatches Matches)
	{
		int32 First = 0;
		int32 Last = Count - 1;
		while (First <= Last && Matches(First)) { ++First; }
		while (Last > First && Matches(Last)) { --Last; }
		return FInt32Interval(First, Last);
	}

	/** 静态战场和动态战场都可以拥有分块水面。每批只查一次本局的宿主。 */
	const UWSFWaterSurfaceComponent* FindWaterSurface(const UWSFTerrainSurfaceComponent* Ground)
	{
		const auto* Owner = Ground ? Ground->GetOwner() : nullptr;
		return Owner ? Owner->FindComponentByClass<UWSFWaterSurfaceComponent>() : nullptr;
	}

	/** 仅兵、将和军旗可由冰面支撑。浅水仍涉水前进，植被根部始终留在地床。 */
	float SampleCrowdSupport(const FWSFBattleSimulation& Sim, const UWSFTerrainSurfaceComponent* Ground,
		const UDynamicMeshComponent* Water, const UWSFWaterSurfaceComponent* Surface, FVector2f XY)
	{
		const auto& Field = Sim.GetBattleField();
		if (!Ground) { return Field.SampleGroundHeight(XY); }
		const float Floor = Ground->SampleDisplayGround(Field, XY);
		if (!Ground->GetDisplayGroundRevision() || (!Water && !Surface) || XY.ContainsNaN()
			|| !Sim.GetCellElement(Field.WorldToCell(XY)).bFrozenSurface)
		{
			return Floor;
		}

		if (!Water || !Water->IsVisible())
		{
			return Surface ? Surface->SampleIceHeight(XY, Floor) : Floor;
		}
		// 旧水面使用独立的格心网，内部自适应细分，外圈半格保持完整。先定位脚下格间面片的底边，
		// 再根据负重心坐标跨越对边，直接读本帧已提交的冰面，避免另算一次水深带来穿插。
		const auto* WaterMesh = Water->GetMesh();
		if (!WaterMesh) { return Floor; }
		const auto& Mesh = *WaterMesh;
		const FVector2f Grid = (XY - Field.Origin2D) / Field.CellSize;
		const int32 X = FMath::Clamp(int32(Grid.X + .5f), 0, Field.GridWidth);
		const int32 Y = FMath::Clamp(int32(Grid.Y + .5f), 0, Field.GridHeight);
		const int32 Start = Y * (Field.GridWidth + 2) + X;
		if (!Mesh.IsVertex(Start) || !Mesh.IsVertex(Start + 1)) { return Floor; }
		const int32 Edge = Mesh.FindEdge(Start, Start + 1);
		if (Edge < 0) { return Floor; }
		const auto Adjacent = Mesh.GetEdgeT(Edge);
		int32 Triangle = Adjacent.B >= 0 ? Adjacent.B : Adjacent.A;
		const int32 Limit = WSFBattleGroundPatch::GetPattern(WSFBattleGroundPatch::MaxLevel).Triangles.Num() + 1;
		for (int32 Step = 0; Step < Limit && Triangle >= 0; ++Step)
		{
			FVector3d A, B, C;
			Mesh.GetTriVertices(Triangle, A, B, C);
			const FVector2d AB(B.X - A.X, B.Y - A.Y), AC(C.X - A.X, C.Y - A.Y), AP(XY.X - A.X, XY.Y - A.Y);
			const double Area = FVector2d::CrossProduct(AB, AC);
			if (FMath::Abs(Area) < UE_DOUBLE_SMALL_NUMBER) { break; }
			const double V = FVector2d::CrossProduct(AP, AC) / Area;
			const double W = FVector2d::CrossProduct(AB, AP) / Area;
			const double U = 1. - V - W;
			if (FMath::Min3(U, V, W) >= -1.e-6)
			{
				// 岸边冰网会下探到干格的地床之下，不能把脚拉进坡面。
				return FMath::Max(Floor, float(U * A.Z + V * B.Z + W * C.Z));
			}
			const auto Neighbors = Mesh.GetTriNeighbourTris(Triangle);
			Triangle = U <= V && U <= W ? Neighbors.B : (V <= W ? Neighbors.C : Neighbors.A);
		}
		return Floor;
	}

	/**
	 * 默认后端通过基础几何体和实例批次表现士兵与主将。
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
				OwnerCrowdActor->PlayCharacterSection(HeroId, Key);
			}
		}

		virtual void ResetBackend() override
		{
			// 宿主可能暂存旧后端。换装完成后再次重置旧引用，不得清掉现役后端的新实例。
			auto* Owner = OwnerCrowdActor.Get();
			if (Owner && Owner->GetRenderBackend().Get() == this)
			{
				Owner->ClearAllISMs();
			}
		}

	private:
		TWeakObjectPtr<AWSFBattleCrowdRendererActor> OwnerCrowdActor;
	};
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
				// 重开不会经过空闲帧。后端必须在新局复用单位编号之前释放旧实例和动作。
				bResetWhileIdle = false;
				ResetRenderState();
			}
		});
	}
}

void AWSFBattleCrowdRendererActor::PlayBuiltinSkillAnimation(const FWSFHeroId& HeroId, float PlayRate)
{
	// 一帧内可以推进多个逻辑步，通知到达时就要记录对应时刻。
	SkillPoses.Add(HeroId, FSkillPose{ GetBattleAnimationSeconds(), PlayRate });
}

float AWSFBattleCrowdRendererActor::GetBattleAnimationSeconds() const
{
	const UWSFBattleWorldSubsystem* Subsystem = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!Subsystem)
	{
		return 0.0f;
	}

	const FWSFFixedStepAccumulator& Clock = Subsystem->GetStepAccumulator();
	if (Subsystem->GetSimulation().GetPhase() == EWSFBattlePhase::PreBattleDeployment)
	{
		// 布阵位移在上一帧与当前帧之间插值。暂停单步取本步终点，动画不能比地面位置多走一帧。
		const double Tick = Clock.CurrentTickIndex > 0 ? Clock.CurrentTickIndex - 1 + static_cast<double>(Subsystem->GetRenderInterpolationAlpha()) : 0.0;
		return static_cast<float>(Tick * Clock.FixedDeltaSeconds);
	}

	// 交战时沿用连续技能姿态时钟，暂停保留命中瞬间的亚帧进度。
	return static_cast<float>(Clock.GetElapsedLogicSeconds()) + Clock.GetRenderInterpolationAlpha() * Clock.FixedDeltaSeconds;
}

void AWSFBattleCrowdRendererActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	BindDisplayGround(nullptr);
	if (UWSFBattleWorldSubsystem* Subsystem = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
	{
		Subsystem->GetSimulation().OnSkillAnimation.RemoveAll(this);
		Subsystem->OnBattlePhaseChanged.RemoveAll(this);
	}
	ResetRenderState();
	Super::EndPlay(EndPlayReason);
}

void AWSFBattleCrowdRendererActor::BindDisplayGround(AActor* Source, FResolveDisplayGround Resolver)
{
	if (auto* Previous = GroundSource.Get()) { RemoveTickPrerequisiteActor(Previous); }
	GroundSource.Reset();
	ResolveDisplayGround.Unbind();
	if (IsValid(Source) && Source != this && Source->GetWorld() == GetWorld())
	{
		// 两者都在 PostUpdateWork，同帧必须先提交地面拓扑，再定位军旗和单位。
		AddTickPrerequisiteActor(Source);
		GroundSource = Source;
		ResolveDisplayGround = MoveTemp(Resolver);
	}
}

void AWSFBattleCrowdRendererActor::EnsureDefaultRenderBackend()
{
	if (!ActiveRenderBackend.IsValid())
	{
		ActiveRenderBackend = MakeShared<FWSFBuiltinISMCrowdRenderBackend>();
		ActiveRenderBackend->InitializeBackend(this);
	}
}

void AWSFBattleCrowdRendererActor::ResetRenderState()
{
	// 内置后端和部分宿主后端会主动清空实例。退场时弱引用可能已经失效，
	// 也可能只有宿主自己的资源被清理。按本次回调是否真正清理判断，避免依赖后端类型。
	const uint32 BeforeReset = BuiltinClearCount;
	if (ActiveRenderBackend.IsValid())
	{
		ActiveRenderBackend->ResetBackend();
	}
	if (BuiltinClearCount == BeforeReset)
	{
		ClearAllISMs();
	}
}

void AWSFBattleCrowdRendererActor::SetRenderBackend(TSharedPtr<IWSFSoldierRenderBackend> NewBackend)
{
	ResetRenderState();
	bResetWhileIdle = false;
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

bool AWSFBattleCrowdRendererActor::VisibleInFrame(const FWSFBattleSimulation& Simulation, TArray<uint8>& Cache,
	int32 Index, FVector2f Position)
{
	uint8& Value = Cache[Index];
	if (Value == 0)
	{
#if WITH_DEV_AUTOMATION_TESTS
		++LastVisibilityQueries;
#endif
		Value = Simulation.IsPositionVisibleToFaction(Position, Simulation.GetLeftFactionId()) ? 2 : 1;
	}
	return Value == 2;
}

void AWSFBattleCrowdRendererActor::SyncBuiltinISMFrame(
	const FWSFBattleSimulation& Simulation,
	float InterpAlpha,
	float DeltaSeconds)
{
	DecorationSeconds += DeltaSeconds;
	// 只缓存本世界受管的仿真。外部调用允许传入任意独立实例，不能跨实例复用同号快照。
	if (Simulation.GetEnvironment().IsNightBattle() || Simulation.IsDayVisionLimited())
	{
		const auto* WorldBattle = GetWorld() ? GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
		const uint64 Revision = WorldBattle && &WorldBattle->GetSimulation() == &Simulation ? Simulation.GetVisibilityRevision() : 0;
		const float Radius = Simulation.IsDayVisionLimited() ? Simulation.GetDayVisionRadius() : 0;
		if (!Revision || LastVisibilityRevision != Revision || LastDayRadius != Radius
			|| UnitVisibility.Num() != Simulation.GetUnits().NumUnits || BannerVisibility.Num() != Simulation.GetSquads().Num())
		{
			UnitVisibility.Reset();
			BannerVisibility.Reset();
			UnitVisibility.AddZeroed(Simulation.GetUnits().NumUnits);
			BannerVisibility.AddZeroed(Simulation.GetSquads().Num());
			LastVisibilityRevision = Revision;
			LastDayRadius = Radius;
		}
	}
	// 只读取本局宿主的显示组件，即使逻辑地表结冰也不借用其他战场的冰面。
	const UWSFTerrainSurfaceComponent* Ground = nullptr;
	const UDynamicMeshComponent* Water = nullptr;
	if (const auto* Source = GroundSource.Get())
	{
		const auto* Dynamic = Cast<AWSFDynamicBattleTerrainActor>(Source);
		Ground = ResolveDisplayGround.IsBound() ? ResolveDisplayGround.Execute()
			: (Dynamic ? Dynamic->GetTerrainSurfaceComponent() : nullptr);
		if (!IsValid(Ground) || Ground->GetOwner() != Source || !Ground->IsRegistered() || Ground->GetWorld() != GetWorld())
		{
			Ground = nullptr;
		}
		else if (Dynamic) { Water = Dynamic->GetWaterMeshComponent(); }
	}
	RenderUnitsAndHeroes(Simulation, InterpAlpha, Ground, Water);
	RenderProjectiles(Simulation, InterpAlpha);
	RenderSquadBanners(Simulation, Ground, Water);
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

void AWSFBattleCrowdRendererActor::SyncISMBatch(UInstancedStaticMeshComponent* TargetISM,
	TConstArrayView<FTransform> DesiredTransforms, TConstArrayView<float> CustomData)
{
	if (!TargetISM) { return; }
	const int32 DesiredCount = DesiredTransforms.Num();
	const int32 ExistingCount = TargetISM->GetInstanceCount();

	// 只按可见序列收缩尾部。阵亡、隐入迷雾或交换敌我可见性后，保留槽位中的内容仍要重新比对。
	// UE 5.9 的 ClearInstances 会使整个渲染代理失效，战局中即使整批暂时不可见也走实例增删。
	for (int32 Index = ExistingCount - 1; Index >= DesiredCount; --Index)
	{
		TargetISM->RemoveInstance(Index);
	}
	if (DesiredCount == 0) { return; }

	// 按引擎实际存储的局部矩阵精确比较，避免矩阵反解产生旋转误差，也能跟随父组件移动。
	// 暂停不等于画面不变，仍允许贴地、军旗、单步和外部更新各自触发提交。
	const FTransform& ComponentToWorld = TargetISM->GetComponentTransform();
	const FInt32Interval Moved = ChangedInstanceRange(FMath::Min(ExistingCount, DesiredCount), [&](int32 Index)
	{
		const FTransform Local = DesiredTransforms[Index].GetRelativeTransform(ComponentToWorld);
		return TargetISM->PerInstanceSMData[Index].Transform == Local.ToMatrixWithScale();
	});
	if (Moved.IsValid())
	{
		// 变换和自定义数据均由 UE 5.9 的实例管理器自动标脏。额外标记整个组件会让
		// Lumen 反复移除、重新采集同一批士兵，等数更新应复用原渲染代理。
		TargetISM->BatchUpdateInstancesTransforms(Moved.Min,
			TConstArrayView<FTransform>(DesiredTransforms.GetData() + Moved.Min, Moved.Max - Moved.Min + 1),
			/*bWorldSpace=*/true, /*bMarkRenderStateDirty=*/false, /*bTeleport=*/true);
	}
	if (ExistingCount < DesiredCount)
	{
		// 追加接口要求完整数组，各批次串行复用尾部缓冲。
		ScratchAppended.Reset(DesiredCount - ExistingCount);
		ScratchAppended.Append(DesiredTransforms.GetData() + ExistingCount, DesiredCount - ExistingCount);
		TargetISM->AddInstances(ScratchAppended, /*bShouldReturnIndices=*/false, /*bWorldSpace=*/true);
	}

	if (CustomData.IsEmpty()) { return; }
	constexpr int32 Stride = FVertexBatch::FloatsPerInstance;
	const auto& Previous = TargetISM->PerInstanceSMCustomData;
	if (!ensure(CustomData.Num() == DesiredCount * Stride && Previous.Num() == CustomData.Num())) { return; }

	// 即使所有人都站定，动画时钟和动作也可能改变。增删后再按同一槽位核对四个通道，
	// 防止相同位置的不同单位沿用旧阵营或编号。引擎批量接口包含结束下标。
	const FInt32Interval Changed = ChangedInstanceRange(DesiredCount, [&](int32 Index)
	{
		return FMemory::Memcmp(&Previous[Index * Stride], &CustomData[Index * Stride], Stride * sizeof(float)) == 0;
	});
	if (Changed.IsValid())
	{
		TargetISM->SetCustomData(Changed.Min, Changed.Max,
			CustomData.Slice(Changed.Min * Stride, (Changed.Max - Changed.Min + 1) * Stride),
			/*bMarkRenderStateDirty=*/false);
	}
}

void AWSFBattleCrowdRendererActor::ClearAllISMs()
{
	++BuiltinClearCount;
	ResetMixedVisuals();
	SkillPoses.Reset();
	SquadStyles.Reset();
	LastVisibilityRevision = 0;
	// 仅在换局、退场和切换后端时一次性释放内置批次，不清除宿主额外挂载的组件。
	for (UInstancedStaticMeshComponent* Batch : { LeftInfantryISM, RightInfantryISM, LeftCavalryMountISM,
		RightCavalryMountISM, LeftRangedISM, RightRangedISM, WeaponShaftISM, LeftHeroISM, RightHeroISM,
		HeroBeaconISM, HitFlashISM, TorchFlameISM, ProjectileISM, FireProjectileISM, BannerPoleISM,
		LeftBannerFlagISM, RightBannerFlagISM })
	{
		if (Batch && Batch->GetInstanceCount()) { Batch->ClearInstances(); }
	}
}

void AWSFBattleCrowdRendererActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	EnsureDefaultRenderBackend();

	UWorld* CurrentWorld = GetWorld();
	UWSFBattleWorldSubsystem* BattleSubsystem = CurrentWorld ? CurrentWorld->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		if (!bResetWhileIdle)
		{
			bResetWhileIdle = true;
			ResetRenderState();
		}
		return;
	}

	bResetWhileIdle = false;
	const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	const float InterpAlpha = FMath::Clamp(BattleSubsystem->GetRenderInterpolationAlpha(), 0.0f, 1.0f);

	if (ActiveRenderBackend.IsValid())
	{
#if WITH_DEV_AUTOMATION_TESTS
		LastVisibilityQueries = 0;
		const double BeginSync = FPlatformTime::Seconds();
#endif
		ActiveRenderBackend->SyncBattleFrame(Sim, InterpAlpha, DeltaTime);
#if WITH_DEV_AUTOMATION_TESTS
		LastSyncMs = (FPlatformTime::Seconds() - BeginSync) * 1000;
#endif
	}
}

void AWSFBattleCrowdRendererActor::RenderUnitsAndHeroes(const FWSFBattleSimulation& Simulation, float InterpAlpha,
	const UWSFTerrainSurfaceComponent* Ground, const UDynamicMeshComponent* Water)
{
	const FWSFUnitSoA& Units = Simulation.GetUnits();
	const auto* WaterSurface = FindWaterSurface(Ground);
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

	const FWSFBattleEnvironmentState& Env = Simulation.GetEnvironment();
	const TArray<FWSFSquadRuntime>& Squads = Simulation.GetSquads();
	const FWSFFactionId LeftFaction = Simulation.GetLeftFactionId();
	const bool bIsNight = Env.IsNightBattle();
	const float BattleSeconds = GetBattleAnimationSeconds();
	const bool bShowTorches = (bIsNight || Env.IsDuskWindow());

	// 骑乘和弹道直接取仿真能力。只有兵种标签改变时才解析名称，避免逐兵逐帧分配字符串。
	SquadStyles.SetNum(Squads.Num(), EAllowShrinking::No);
	for (int32 Index = 0; Index < Squads.Num(); ++Index)
	{
		const FWSFSquadRuntime& Squad = Squads[Index];
		FSquadStyle& Style = SquadStyles[Index];
		Style.VertexBatch = VertexBatches.Find(Squad.TroopRowName);
		Style.Slots = nullptr;
		if (Style.VertexBatch && Style.VertexBatch->FixedMesh.IsValid() && Squad.AliveCount > 0)
		{
			auto& Slots = Style.VertexBatch->Squads.FindOrAdd(Squad.SquadId);
			if (!Slots) { Slots = MakeUnique<FSquadSlots>(); }
			Style.Slots = Slots.Get();
		}
		const FGameplayTag& Category = Squad.TroopCategoryTag;
		if (Style.CategoryName != Category.GetTagName())
		{
			// 兼容宿主自定义标签时只匹配完整叶名称，不按质量、移速或名称子串推断。
			Style.CategoryName = Category.GetTagName();
			const FName Leaf = Category.GetTagLeafName();
			Style.bRangedCategory = Category.MatchesTag(WSFTags::Troop::Ranged)
				|| Leaf == TEXT("Archer") || Leaf == TEXT("Ranged");
			Style.bSpear = Category.MatchesTag(WSFTags::Troop::Spear) || Leaf == TEXT("Spear") || Leaf == TEXT("Pike");
		}
		Style.bMounted = Squad.bIsMountedCavalry;
		Style.bRanged = Style.bRangedCategory || Squad.TrajectoryType != EWSFProjectileTrajectory::None;
	}

	// 先解析本帧各队对应的槽池，再核对上一帧的槽主，最后为本帧存活成员分配。
	BeginMixedFrame(Units);
	const FSquadStyle DefaultStyle;
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (Units.bAlive[UnitIdx] == 0 || Units.AnimState[UnitIdx] == EWSFUnitAnimState::Dead)
		{
			continue;
		}

		const FVector2f InterpPos2D = Units.GetInterpolatedPos2D(UnitIdx, InterpAlpha);
		const bool bIsLeftSide = (Units.FactionId[UnitIdx] == LeftFaction);
		const int32 SquadIdx = Units.SquadIndex[UnitIdx];
		// 先占槽再判定迷雾。不可见的活兵继续持有原槽，但不提交其真实坐标和动画。
		FSquadSlots* Slots = !Units.bIsHero[UnitIdx] && SquadStyles.IsValidIndex(SquadIdx)
			? SquadStyles[SquadIdx].Slots : nullptr;
		const int32 Slot = Slots ? Slots->Claim(UnitIdx, SlotByUnit[UnitIdx]) : INDEX_NONE;

		// 以当前逻辑位置查询夜间视野，插值只用于渲染，防止目标经过光照边缘时闪烁。
		if ((bIsNight || Simulation.IsDayVisionLimited()) && !bIsLeftSide && !VisibleInFrame(Simulation, UnitVisibility, UnitIdx, Units.Pos2D[UnitIdx]))
		{
			if (Slots) { Slots->Hide(Slot); }
			continue;
		}

		const float GroundZ = SampleCrowdSupport(Simulation, Ground, Water, WaterSurface, InterpPos2D);
		const float Facing = Units.GetInterpolatedFacingRad(UnitIdx, InterpAlpha);
		const float FacingYawDeg = FMath::RadiansToDegrees(Facing);
		const EWSFUnitAnimState State = Units.AnimState[UnitIdx];

		// 复用上方的存活与视野裁剪。资源缺失时继续绘制原有几何外形。
		if (Units.bIsHero[UnitIdx] && !Characters.IsEmpty())
		{
			const auto Id = Simulation.GetHeroes()[Units.HeroRuntimeIndex[UnitIdx]].HeroId;
			if (PositionCharacter(Id, FVector(InterpPos2D.X, InterpPos2D.Y, GroundZ), FacingYawDeg))
			{
				continue;
			}
		}
		else if (!Units.bIsHero[UnitIdx] && !VertexBatches.IsEmpty() && Squads.IsValidIndex(SquadIdx))
		{
			auto* Batch = SquadStyles[SquadIdx].VertexBatch;
			if (Batch && (Slots || (!Batch->Components.IsEmpty() && Batch->Components[0].IsValid())))
			{
				const FTransform Pose(FRotator(0, FacingYawDeg, 0),
					FVector(InterpPos2D.X, InterpPos2D.Y, GroundZ), FVector(Batch->Scale));
				const float Animation[] = { BattleSeconds, static_cast<float>(State), bIsLeftSide ? 0.f : 1.f, static_cast<float>(UnitIdx) };
				static_assert(UE_ARRAY_COUNT(Animation) == FVertexBatch::FloatsPerInstance);
				if (Slots)
				{
					if (Slots->FirstVisible == INDEX_NONE) { Slots->FirstVisible = Slot; }
					Slots->Transforms[Slot] = Pose;
					FMemory::Memcpy(Slots->Data.GetData() + Slot * FVertexBatch::FloatsPerInstance, Animation, sizeof(Animation));
				}
				else
				{
					Batch->Transforms.Add(Pose);
					Batch->Data.Append(Animation, UE_ARRAY_COUNT(Animation));
				}
				continue;
			}
		}

		// 只有基础几何外形需要单独摆放武器和命中闪光。
		const FVector Forward2D(FMath::Cos(Facing), FMath::Sin(Facing), 0.0f);
		const FVector Right2D(-Forward2D.Y, Forward2D.X, 0.0f);
		const float HitFlash = Units.HitFlashTimer[UnitIdx];
		const float FlashScaleBoost = (HitFlash > 0.0f) ? (1.0f + 0.20f * FMath::Clamp(HitFlash * 6.0f, 0.0f, 1.0f)) : 1.0f;

		// 主将单独计算动作与轮廓，硬直优先于技能姿态。
		if (Units.bIsHero[UnitIdx] != 0)
		{
			float HeroPitch = 0.0f;
			if (State == EWSFUnitAnimState::Charge)
			{
				HeroPitch = -14.0f;
			}
			else if (State == EWSFUnitAnimState::Attack)
			{
				HeroPitch = -20.0f * (0.5f + 0.5f * FMath::Sin(BattleSeconds * 16.0f + static_cast<float>(UnitIdx)));
			}
			else if (State == EWSFUnitAnimState::Stagger)
			{
				HeroPitch = 15.0f;
			}

			const FWSFHeroId Id = Simulation.GetHeroes()[Units.HeroRuntimeIndex[UnitIdx]].HeroId;
			if (const FSkillPose* Pose = SkillPoses.Find(Id))
			{
				const float Progress = (BattleSeconds - Pose->StartSeconds) * Pose->PlayRate / 0.35f;
				if (Progress >= 1.0f)
				{
					SkillPoses.Remove(Id);
				}
				else if (State != EWSFUnitAnimState::Stagger)
				{
					HeroPitch = -28.0f * FMath::Sin(UE_PI * Progress);
				}
			}

			// 主将坐骑仅跟随部分躯干俯仰。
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

			// 抬高主将躯干，保持混战中的辨识度。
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

			// 主将手持长兵器。
			const FVector SpearPos = HeroCenter + Forward2D * 85.0f + Right2D * 42.0f + FVector(0.0f, 0.0f, 18.0f);
			ScratchWeapons.Add(FTransform(
				FRotator(-74.0f + HeroPitch, FacingYawDeg, 0.0f),
				SpearPos,
				FVector(0.24f, 0.24f, 3.10f)));

			// 顶部标识采用独立的悬浮和旋转节奏。
			const float BobOffset = 16.0f * FMath::Sin(DecorationSeconds * 3.4f + static_cast<float>(UnitIdx));
			const FVector BeaconCenter(InterpPos2D.X, InterpPos2D.Y, GroundZ + 385.0f + BobOffset);
			ScratchHeroBeacons.Add(FTransform(
				FRotator(180.0f, DecorationSeconds * 55.0f, 0.0f),
				BeaconCenter,
				FVector(0.88f, 0.88f, 1.45f)));

			if (HitFlash > 0.0f)
			{
				ScratchHitFlashes.Add(FTransform(HeroRot, HeroCenter, HeroScale * 1.12f));
			}

			if (bShowTorches && Units.bCarriesTorch[UnitIdx] != 0)
			{
				const FVector TorchPos = HeroCenter - Forward2D * 25.0f - Right2D * 45.0f + FVector(0.0f, 0.0f, 85.0f);
				ScratchTorches.Add(FTransform(FRotator::ZeroRotator, TorchPos, FVector(0.55f, 0.55f, 0.72f)));
			}
			continue;
		}

		// 普通士兵按外观类型分批提交。
		const FSquadStyle& Style = SquadStyles.IsValidIndex(SquadIdx) ? SquadStyles[SquadIdx] : DefaultStyle;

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
			LeanPitchDeg = -22.0f * (0.45f + 0.55f * FMath::Sin(BattleSeconds * 18.0f + static_cast<float>(UnitIdx * 7)));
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

		if (Style.bMounted)
		{
			// 骑兵的坐骑与骑手分别写入实例批次。
			const FVector MountScale(1.52f * FlashScaleBoost, 0.62f * WidthScaleMult * FlashScaleBoost, 0.88f * HeightScaleMult);
			const FVector MountPos(InterpPos2D.X, InterpPos2D.Y, GroundZ + 50.0f * MountScale.Z);
			const FTransform MountTransform(FRotator(LeanPitchDeg * 0.45f, FacingYawDeg, 0.0f), MountPos, MountScale);

			const FVector RiderScale(0.56f * FlashScaleBoost, 0.56f * FlashScaleBoost, 1.12f * HeightScaleMult * FlashScaleBoost);
			const FVector RiderPos(InterpPos2D.X, InterpPos2D.Y, GroundZ + 68.0f * HeightScaleMult + 50.0f * RiderScale.Z);
			const FTransform RiderTransform(UnitRot, RiderPos, RiderScale);

			(bIsLeftSide ? ScratchLeftCavalryMount : ScratchRightCavalryMount).Add(MountTransform);
			if (Style.bRanged)
			{
				(bIsLeftSide ? ScratchLeftRanged : ScratchRightRanged).Add(RiderTransform);
			}
			else
			{
				(bIsLeftSide ? ScratchLeftInfantry : ScratchRightInfantry).Add(RiderTransform);
				const float LancePitch = (State == EWSFUnitAnimState::Charge || State == EWSFUnitAnimState::Attack) ? -87.0f : -62.0f;
				const FVector LancePos = RiderPos + Forward2D * 58.0f + Right2D * 24.0f;
				ScratchWeapons.Add(FTransform(FRotator(LancePitch, FacingYawDeg, 0.0f), LancePos, FVector(0.14f, 0.14f, 2.15f)));
			}

			if (HitFlash > 0.0f)
			{
				ScratchHitFlashes.Add(FTransform(UnitRot, RiderPos, RiderScale * 1.18f));
			}
		}
		else if (Style.bRanged)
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
			// 步兵与长枪方阵。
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

			if (Style.bSpear || State == EWSFUnitAnimState::Brace || State == EWSFUnitAnimState::Attack)
			{
				const bool bLongPike = Style.bSpear;
				float PikePitch = bLongPike ? -55.0f : -45.0f;
				if (State == EWSFUnitAnimState::Brace)
				{
					PikePitch = -76.0f; // 驻定时压低长枪。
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

		if (bShowTorches && Units.bCarriesTorch[UnitIdx] != 0)
		{
			const float FlickerScale = 0.28f + 0.05f * FMath::Sin(DecorationSeconds * 11.0f + static_cast<float>(UnitIdx));
			const FVector TorchPos(InterpPos2D.X - Right2D.X * 22.0f, InterpPos2D.Y - Right2D.Y * 22.0f, GroundZ + 168.0f);
			ScratchTorches.Add(FTransform(FRotator::ZeroRotator, TorchPos, FVector(FlickerScale, FlickerScale, FlickerScale * 1.35f)));
		}
	}

	EndMixedFrame(BattleSeconds);
	SyncISMBatch(LeftInfantryISM, ScratchLeftInfantry);
	SyncISMBatch(RightInfantryISM, ScratchRightInfantry);
	SyncISMBatch(LeftCavalryMountISM, ScratchLeftCavalryMount);
	SyncISMBatch(RightCavalryMountISM, ScratchRightCavalryMount);
	SyncISMBatch(LeftRangedISM, ScratchLeftRanged);
	SyncISMBatch(RightRangedISM, ScratchRightRanged);
	SyncISMBatch(WeaponShaftISM, ScratchWeapons);
	SyncISMBatch(LeftHeroISM, ScratchLeftHeroes);
	SyncISMBatch(RightHeroISM, ScratchRightHeroes);
	SyncISMBatch(HeroBeaconISM, ScratchHeroBeacons);
	SyncISMBatch(HitFlashISM, ScratchHitFlashes);
	SyncISMBatch(TorchFlameISM, ScratchTorches);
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

		// 将锥体局部正 Z 轴对齐三维飞行方向。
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

	SyncISMBatch(ProjectileISM, ScratchProjectiles);
	SyncISMBatch(FireProjectileISM, ScratchFireProjectiles);
}

void AWSFBattleCrowdRendererActor::RenderSquadBanners(const FWSFBattleSimulation& Simulation,
	const UWSFTerrainSurfaceComponent* Ground, const UDynamicMeshComponent* Water)
{
	const auto* WaterSurface = FindWaterSurface(Ground);
	ScratchBannerPoles.Reset();
	ScratchLeftFlags.Reset();
	ScratchRightFlags.Reset();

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
		if ((bIsNight || Simulation.IsDayVisionLimited()) && !bIsLeftSide
			&& !VisibleInFrame(Simulation, BannerVisibility, SquadIdx, Squad.AnchorPos2D))
		{
			continue;
		}

		const float GroundZ = SampleCrowdSupport(Simulation, Ground, Water, WaterSurface, Squad.AnchorPos2D);
		constexpr float PoleHeight = 410.0f;
		const FVector PoleScale(0.13f, 0.13f, PoleHeight / 100.0f);
		const FVector PoleCenter(Squad.AnchorPos2D.X, Squad.AnchorPos2D.Y, GroundZ + PoleHeight * 0.5f);
		ScratchBannerPoles.Add(FTransform(FRotator::ZeroRotator, PoleCenter, PoleScale));

		// 旗面靠近旗杆顶部，随风向与风力摆动。
		const float EffectiveFlagYaw = (WindVec.SizeSquared() > 0.002f)
			? FlagYawDeg
			: FMath::RadiansToDegrees(Squad.FacingRad) + 180.0f;
		const float FlutterDeg = (4.0f + 12.0f * Env.WindStrength)
			* FMath::Sin(DecorationSeconds * (4.5f + 5.0f * Env.WindStrength) + static_cast<float>(SquadIdx * 2));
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

	SyncISMBatch(BannerPoleISM, ScratchBannerPoles);
	SyncISMBatch(LeftBannerFlagISM, ScratchLeftFlags);
	SyncISMBatch(RightBannerFlagISM, ScratchRightFlags);
}
