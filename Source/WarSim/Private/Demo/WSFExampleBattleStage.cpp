// Copyright WarSim Team. All Rights Reserved.

#include "Demo/WSFExampleBattleGameMode.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "WSFBattleWorldSubsystem.h"

AWSFExampleBattleStage::AWSFExampleBattleStage()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Stage")));
	Flames = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Flames"));
	Smoke = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Smoke"));
	for (auto* Batch : { Flames.Get(), Smoke.Get() })
	{
		Batch->SetupAttachment(GetRootComponent());
		Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Batch->SetCanEverAffectNavigation(false);
		Batch->SetCastShadow(false);
	}
}

bool AWSFExampleBattleStage::Initialize()
{
	Flames->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,
		TEXT("/WarSimFramework/Environment/Elements/SM_Fire.SM_Fire")));
	Smoke->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,
		TEXT("/WarSimFramework/Environment/Elements/SM_Smoke.SM_Smoke")));
	March = LoadObject<UAnimSequence>(nullptr, TEXT("/WarSimFramework/Units/Animations/A_March.A_March"));
	Charge = LoadObject<UAnimSequence>(nullptr, TEXT("/WarSimFramework/Units/Animations/A_Charge.A_Charge"));
	return Flames->GetStaticMesh() && Smoke->GetStaticMesh() && March && Charge;
}

void AWSFExampleBattleStage::RegisterLeader(ACharacter* Character, int32 UnitIndex)
{
	auto& Entry = Leaders.AddDefaulted_GetRef();
	Entry.Character = Character;
	Entry.UnitIndex = UnitIndex;
}

void AWSFExampleBattleStage::SyncLeaders(const FWSFBattleSimulation& Simulation)
{
	const auto& Units = Simulation.GetUnits();
	for (auto& Leader : Leaders)
	{
		auto* Character = Leader.Character.Get();
		auto* Anim = Character ? Character->GetMesh()->GetAnimInstance() : nullptr;
		if (!Anim || !Units.bAlive.IsValidIndex(Leader.UnitIndex) || !Units.bAlive[Leader.UnitIndex])
		{
			continue;
		}
		auto* Current = Anim->GetCurrentActiveMontage();
		if (Current && Current != Leader.Movement.Get())
		{
			// 由战斗表现后端启动的技能段落必须播完，不能被同一帧的速度更新抢占。
			continue;
		}
		const float Speed = Units.Vel2D[Leader.UnitIndex].Size();
		auto* Sequence = Speed > 300.0f ? Charge.Get() : Speed > 30.0f ? March.Get() : nullptr;
		if (!Sequence)
		{
			if (Current)
			{
				Anim->Montage_Stop(0.12f, Current);
			}
		}
		else if (!Current || !Anim->IsPlayingSlotAnimation(Sequence, TEXT("DefaultSlot")))
		{
			Leader.Movement = Anim->PlaySlotAnimationAsDynamicMontage(Sequence, TEXT("DefaultSlot"),
				0.12f, 0.12f, 1.0f, 256);
		}
	}
}

void AWSFExampleBattleStage::SyncElements(const FWSFBattleSimulation& Simulation)
{
	const auto& Field = Simulation.GetBattleField();
	PendingFire.Reset();
	PendingSmoke.Reset();
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		for (int32 X = 0; X < Field.GridWidth; ++X)
		{
			const auto Element = static_cast<EWSFBuiltinElementType>(Simulation.GetCellElement(X, Y).ElementIndex);
			if (Element == EWSFBuiltinElementType::Fire)
			{
				PendingFire.Add(Y * Field.GridWidth + X);
			}
			else if (Element == EWSFBuiltinElementType::DenseSmoke)
			{
				PendingSmoke.Add(Y * Field.GridWidth + X);
			}
		}
	}

	// 平地范例的位置固定，以行优先索引判断实例是否需要更新。烟柱缩小，避免完全遮挡军阵。
	auto Refresh = [&Field](UInstancedStaticMeshComponent& Batch, TArray<int32>& Last, TArray<int32>& Pending, float Scale)
	{
		if (Pending == Last)
		{
			return;
		}
		Swap(Last, Pending);
		Batch.ClearInstances();
		Batch.PreAllocateInstancesMemory(Last.Num());
		for (const int32 Index : Last)
		{
			const FVector2f Center = Field.CellToWorldCenter(Index % Field.GridWidth, Index / Field.GridWidth);
			const FVector Position(Center.X, Center.Y, Field.SampleGroundHeight(Center) + 3.0f);
			Batch.AddInstance(FTransform(FRotator(0, (Index * 47) % 360, 0), Position, FVector(Scale)));
		}
	};
	Refresh(*Flames, FireCells, PendingFire, 0.95f);
	Refresh(*Smoke, SmokeCells, PendingSmoke, 0.58f);
}

void AWSFExampleBattleStage::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!Battle || !Battle->IsBattleActive() || Battle->IsBattlePaused())
	{
		return;
	}
	const auto& Simulation = Battle->GetSimulation();
	SyncLeaders(Simulation);
	const float Now = Simulation.GetElapsedCombatSeconds();
	if (Now >= NextSample)
	{
		SyncElements(Simulation);
		NextSample = Now + 0.2f;
	}
}
