// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFScenarioPlacement.h"

#include "Components/ArrowComponent.h"
#include "Components/BoxComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Simulation/WSFBattleSimulation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFScenarioPlacement)

AWSFSquadSpawner::AWSFSquadSpawner()
{
	auto* Facing = CreateDefaultSubobject<UArrowComponent>(TEXT("Facing"));
	SetRootComponent(Facing);
	Facing->SetHiddenInGame(true);
}

AWSFMarchTarget::AWSFMarchTarget()
{
	auto* Marker = CreateDefaultSubobject<UArrowComponent>(TEXT("Target"));
	SetRootComponent(Marker);
	Marker->ArrowColor = FColor::Green;
	Marker->SetHiddenInGame(true);
}

AWSFScenarioBarrier::AWSFScenarioBarrier()
{
	BoundsPreview = CreateDefaultSubobject<UBoxComponent>(TEXT("BoundsPreview"));
	BoundsPreview->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	BoundsPreview->SetCanEverAffectNavigation(false);
	BoundsPreview->SetHiddenInGame(true);
	SetRootComponent(BoundsPreview);

	Fences = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Fences"));
	Fences->SetupAttachment(BoundsPreview);
	Fences->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Fences->SetCanEverAffectNavigation(false);
}

void AWSFScenarioBarrier::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	BoundsPreview->SetBoxExtent(FVector(FMath::Max(1.f, HalfThickness), FMath::Max(1.f, HalfLength), 25));
}

void AWSFScenarioBarrier::ClearSections()
{
	Fences->ClearInstances();
}

void AWSFScenarioBarrier::ShowSections(const FWSFBattleSimulation& Battle, TConstArrayView<FWSFObstacleId> Sections)
{
	TArray<FWSFObstacleShape25D, TInlineAllocator<8>> Shapes;
	for (const FWSFObstacleId Id : Sections)
	{
		if (const auto* Section = Battle.GetObstacleField().FindObstacle(Id)) { Shapes.Add(*Section); }
	}
	ShowSections(Battle.GetBattleField(), Shapes);
}

void AWSFScenarioBarrier::ShowSections(const FWSFBattleField25D& Field, TConstArrayView<FWSFObstacleShape25D> Sections)
{
	ClearSections();
	if (!FenceMesh)
	{
		return;
	}
	Fences->SetStaticMesh(FenceMesh);
	const FVector Size = FenceMesh->GetBoundingBox().GetSize();
	if (Size.Y <= SMALL_NUMBER || Size.X <= SMALL_NUMBER)
	{
		return;
	}

	// 按实际模型长度分段，在各段中心采样地形。活动开口独立成段，改变门宽时不需重做网格。
	for (const auto& Shape : Sections)
	{
		const auto* Section = &Shape;
		if (!Section->bEnabled)
		{
			continue;
		}
		const float Length = Section->HalfExtents2D.Y * 2;
		const int32 Count = FMath::Max(1, FMath::RoundToInt(Length / Size.Y));
		const float Span = Length / Count;
		FVector Scale(Section->HalfExtents2D.X * 2 / Size.X, Span / Size.Y, 1.0);
		const FRotator Rotation(0, FMath::RadiansToDegrees(Section->YawRadians), 0);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const auto Point = Section->Center2D + Section->CachedAxisY * ((Index + 0.5f) * Span - Length * 0.5f);
			FVector Position(Point.X, Point.Y, Field.SampleGroundHeight(Point));
			if (bFitHeight && Size.Z > UE_SMALL_NUMBER)
			{
				Position.Z = FMath::Max(Position.Z, static_cast<double>(Section->BottomZ));
				Scale.Z = (Section->TopZ - Position.Z) / Size.Z;
				if (Scale.Z <= 0)
				{
					continue;
				}
				Position.Z -= FenceMesh->GetBoundingBox().Min.Z * Scale.Z;
			}
			Fences->AddInstance(FTransform(Rotation, Position, Scale), true);
		}
	}
}
