// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFWaterFixture.h"

#include "Battle/WSFScenarioAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Simulation/WSFBattleSimulation.h"
#include "WSFBattleWorldSubsystem.h"
#include "Terrain/WSFTerrainActor.h"
#include "WSFEnvironmentSimulator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFWaterFixture)

AWSFWaterFixture::AWSFWaterFixture()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Anchor")));
	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	Lift = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Lift"));
	Cable = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Cable"));
	for (UStaticMeshComponent* Part : { Body.Get(), Lift.Get(), Cable.Get() })
	{
		Part->SetupAttachment(GetRootComponent());
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetCanEverAffectNavigation(false);
	}
}

void AWSFWaterFixture::BeginPlay()
{
	Super::BeginPlay();
	bool bAmbiguous = false;
	Terrain = AWSFTerrainActor::FindInLevel(GetLevel(), bAmbiguous);
	if (!Terrain.IsValid() || GetNetMode() == NM_DedicatedServer)
	{
		SetActorTickEnabled(false);
		return;
	}
	BasePosition = Lift->GetRelativeLocation();
	BaseScale = Cable->GetRelativeScale3D();
	IntactMesh = Body->GetStaticMesh();
	if (Kind == EWSFWaterFixture::Crop || Kind == EWSFWaterFixture::Dam) { SetActorTickInterval(.2f); }
}

void AWSFWaterFixture::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Terrain.IsValid() || !Terrain->FieldAsset) { return; }
	const auto& Field = Terrain->FieldAsset->Field;
	const auto* Env = Terrain->ReadMapEnvironment();
	// 同图进入战斗后，显示组件和设施必须读取同一个战时环境，不操作战前的水情快照。
	const auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (Battle && Battle->IsBattleActive())
	{
		const auto& Sim = Battle->GetSimulation();
		const auto& Grid = Sim.GetBattleField();
		if (Grid.GridWidth != Field.GridWidth || Grid.GridHeight != Field.GridHeight
			|| Grid.Origin2D != Field.Origin2D || Grid.CellSize != Field.CellSize) { return; }
		Env = &Sim.GetEnvironmentSimulator();
	}
	if (!Env) { return; }
	const auto& Config = Env->GetWaterCycleConfig();
	float Target = 0.f;
	if (Kind == EWSFWaterFixture::Gate || Kind == EWSFWaterFixture::Dam)
	{
		const auto* Work = Config.Works.Items.FindByPredicate([this](const auto& Item) { return Item.Id == Binding; });
		if (!Work) { return; }
		if (Kind == EWSFWaterFixture::Dam)
		{
			if (Work->Kind != EWSFWaterWorkKind::Dam) { return; }
			UStaticMesh* Mesh = Work->bBreached ? BreachedMesh.Get() : IntactMesh.Get();
			if (Body->GetStaticMesh() != Mesh) { Body->SetStaticMesh(Mesh); }
			return;
		}
		if (Work->Kind != EWSFWaterWorkKind::Gate) { return; }
		Target = Work->Opening;
	}
	else if (Kind == EWSFWaterFixture::Crop)
	{
		if (!Config.Supply.Uses.IsValidIndex(Binding)) { return; }
		const auto& Plot = Config.Supply.Uses[Binding];
		const FIntPoint Cell = Field.WorldToCell(FVector2f(float(GetActorLocation().X), float(GetActorLocation().Y)));
		if (!Plot.bIrrigate || Cell.X < Plot.First.X || Cell.X > Plot.Last.X || Cell.Y < Plot.First.Y || Cell.Y > Plot.Last.Y) { return; }
		// 与地表采样同格。材质的图元数据第零通道约定为 1 + 饱和度，零保留为编辑器未接入。
		Target = Env->GetSoilSaturation(Field.GetCellIndex(Cell));
		if (LastAmount != Target) { Body->SetCustomPrimitiveDataFloat(0, 1.f + Target); }
		LastAmount = Target;
		return;
	}
	else
	{
		if (!Config.Supply.Aquifers.IsValidIndex(Binding) || LevelRange.Y <= LevelRange.X) { return; }
		const auto& Zone = Config.Supply.Aquifers[Binding];
		if (Kind == EWSFWaterFixture::Spring && !Zone.bSpring) { return; }
		const double Level = Kind == EWSFWaterFixture::Well ? Env->GetGroundwaterLevelCm(Binding)
			: Env->GetWaterDepth(Field.GetCellIndex(Zone.SpringCell));
		Target = float(FMath::Clamp((Level - LevelRange.X) / (LevelRange.Y - LevelRange.X), 0., 1.));
		const bool bVisible = Level > LevelRange.X;
		if (Lift->IsVisible() != bVisible) { Lift->SetVisibility(bVisible); }
	}
	if (LastAmount == Target) { return; }
	LastAmount = LastAmount < 0.f ? Target : FMath::FInterpConstantTo(LastAmount, Target, DeltaSeconds, 1.4f);
	Lift->SetRelativeLocation(BasePosition + FVector(0., 0., TravelCm * LastAmount));
	if (Kind == EWSFWaterFixture::Gate && Cable->GetStaticMesh())
	{
		// 以卷扬机一端为缩放中心，下端与闸板保持同高。
		const float Fraction = FMath::Max(.001f, 1.f - TravelCm * LastAmount / FMath::Max(1.f, CableCm));
		Cable->SetRelativeScale3D(BaseScale * FVector(1., 1., Fraction));
	}
}
