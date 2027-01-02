// Copyright WarSim Team. All Rights Reserved.

#include "Rendering/WSFBattleCrowdRendererActor.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Simulation/WSFBattleRoster.h"
#include "Skills/WSFSkillDataAsset.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFBattleMixedVisuals.cpp
 * @brief 内置后端的可选顶点动画和武将骨骼表现。模型只跟随逻辑位置，不参与碰撞和寻路。
 */

namespace
{
	// 只在绑定时读取。战局中修改不会打乱已经提交的实例序列。
	TAutoConsoleVariable<int32> TroopBatchSize(TEXT("wsf.Crowd.BatchSize"), 128,
		TEXT("0 为整行单批。正值开启分批，关闭固定槽位时作为紧凑批上限，最少 32。下次绑定生效。"));
	TAutoConsoleVariable<int32> TroopFixedSlots(TEXT("wsf.Crowd.FixedSlots"), 1,
		TEXT("开启分批后，1 按军团保留实例槽位，0 按兵种压紧可见序列。下次绑定生效。"));
}

UInstancedStaticMeshComponent* AWSFBattleCrowdRendererActor::BindTroopVisual(FName Row, const UWSFTroopVisualAsset& Visual)
{
	return BindTroopVisualInternal(Row, Visual, MAX_int32, false)
		? VertexBatches.FindChecked(Row).Components[0].Get() : nullptr;
}

bool AWSFBattleCrowdRendererActor::BindTroopVisualBatches(FName Row, const UWSFTroopVisualAsset& Visual)
{
	const int32 Limit = TroopBatchSize.GetValueOnGameThread();
	return BindTroopVisualInternal(Row, Visual, Limit > 0 ? FMath::Max(32, Limit) : MAX_int32,
		Limit > 0 && TroopFixedSlots.GetValueOnGameThread() != 0);
}

UInstancedStaticMeshComponent* AWSFBattleCrowdRendererActor::CreateVertexComponent(UStaticMesh* Mesh, UMaterialInterface* Material)
{
	auto* Component = NewObject<UInstancedStaticMeshComponent>(this);
	Component->SetupAttachment(GetRootComponent());
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetGenerateOverlapEvents(false);
	Component->SetCanEverAffectNavigation(false);
	Component->SetNumCustomDataFloats(FVertexBatch::FloatsPerInstance);
	Component->SetStaticMesh(Mesh);
	Component->SetMaterial(0, Material);
	Component->RegisterComponent();
	return Component;
}

bool AWSFBattleCrowdRendererActor::BindTroopVisualInternal(
	FName Row, const UWSFTroopVisualAsset& Visual, int32 BatchSize, bool bFixed)
{
	if (Row.IsNone() || !FMath::IsFinite(Visual.MeshScale) || Visual.MeshScale <= 0 || !GetWorld())
	{
		return false;
	}
	auto* Mesh = Visual.VATStaticMesh.LoadSynchronous();
	auto* Material = Visual.VATMaterial.LoadSynchronous();
	if (!Mesh || !Material)
	{
		return false;
	}

	auto& Batch = VertexBatches.FindOrAdd(Row);
	Batch.ClearSquads();
	Batch.Scale = Visual.MeshScale;
	Batch.BatchSize = BatchSize;
	if (bFixed)
	{
		// 绑定只记录资源。首帧遇到真实军团时再创建组件，不额外保留空的兵种组件。
		for (auto& Slot : Batch.Components)
		{
			if (auto* Previous = Slot.Get()) { Previous->DestroyComponent(); }
		}
		Batch.Components.Reset();
		Batch.Transforms.Empty();
		Batch.Data.Empty();
		Batch.FixedMesh.Reset(Mesh);
		Batch.FixedMaterial.Reset(Material);
		return true;
	}
	Batch.FixedMesh.Reset();
	Batch.FixedMaterial.Reset();
	// 新资源全部可用后再退掉旧的尾批，保留宿主可能已持有的首组件。
	while (Batch.Components.Num() > 1)
	{
		if (auto* Tail = Batch.Components.Pop().Get()) { Tail->DestroyComponent(); }
	}
	Batch.Components.SetNum(1);
	auto* Component = Batch.Components[0].Get();
	if (!Component)
	{
		Component = CreateVertexComponent(Mesh, Material);
		Batch.Components[0] = Component;
		return true;
	}
	if (Component->GetInstanceCount() > 0) { Component->ClearInstances(); }
	Component->SetStaticMesh(Mesh);
	Component->SetMaterial(0, Material);
	if (!Component->IsRegistered())
	{
		Component->RegisterComponent();
	}
	return true;
}

ACharacter* AWSFBattleCrowdRendererActor::BindHeroVisual(FWSFHeroId Id, const UWSFHeroVisualAsset& Visual, UAnimMontage* Montage)
{
	if (!Id.IsValid() || !FMath::IsFinite(Visual.ActorScale) || Visual.ActorScale <= 0 || !GetWorld())
	{
		return nullptr;
	}
	auto* Mesh = Visual.HeroSkeletalMesh.LoadSynchronous();
	auto* AnimClass = Visual.AnimBlueprintClass.LoadSynchronous();
	if (!Mesh || (!Visual.AnimBlueprintClass.IsNull() && !AnimClass))
	{
		return nullptr;
	}

	FActorSpawnParameters Params;
	Params.Owner = this;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Character = GetWorld()->SpawnActor<ACharacter>(Params);
	if (!Character)
	{
		return nullptr;
	}
	Character->SetActorHiddenInGame(true);
	Character->SetActorEnableCollision(false);
	Character->GetCharacterMovement()->DisableMovement();
	Character->GetCharacterMovement()->SetComponentTickEnabled(false);
	Character->SetActorScale3D(FVector(Visual.ActorScale));
	auto* Body = Character->GetMesh();
	Body->SetSkeletalMesh(Mesh);
	Body->SetRelativeLocationAndRotation(FVector(0, 0, -Character->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight()),
		FRotator(0, -90, 0));
	if (AnimClass)
	{
		Body->SetAnimInstanceClass(AnimClass);
	}

	// 资源和新角色就绪后才替换旧对象，避免换装失败时短暂丢失主将。
	auto& Previous = Characters.FindOrAdd(Id);
	if (auto* Old = Previous.Get())
	{
		Old->Destroy();
	}
	Previous = Character;
	CharacterMontages.Add(Id, Montage);
	return Character;
}

void AWSFBattleCrowdRendererActor::PlayCharacterSection(FWSFHeroId Id, const FWSFSkillAnimTrackKey& Key)
{
	auto* Character = Characters.FindRef(Id).Get();
	UAnimMontage* Montage = CharacterMontages.FindRef(Id);
	if (Character && Montage && FMath::IsFinite(Key.PlayRate) && Key.PlayRate > 0
		&& (Key.SectionOrSlotName.IsNone() || Montage->GetSectionIndex(Key.SectionOrSlotName) != INDEX_NONE))
	{
		Character->PlayAnimMontage(Montage, Key.PlayRate, Key.SectionOrSlotName);
	}
}

void AWSFBattleCrowdRendererActor::BeginMixedFrame(const FWSFUnitSoA& Units)
{
	VisibleCharacters.Reset();
	if (!VertexBatches.IsEmpty()) { SlotByUnit.SetNumZeroed(Units.NumUnits, EAllowShrinking::No); }
	for (auto& Entry : VertexBatches)
	{
		for (auto& Squad : Entry.Value.Squads) { Squad.Value->BeginFrame(Units, SquadStyles); }
		Entry.Value.Transforms.Reset();
		Entry.Value.Data.Reset();
	}
}

bool AWSFBattleCrowdRendererActor::PositionCharacter(FWSFHeroId Id, const FVector& Feet, float Yaw)
{
	auto* Character = Characters.FindRef(Id).Get();
	if (!Character)
	{
		return false;
	}
	VisibleCharacters.Add(Id);
	const float Height = Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	Character->SetActorLocationAndRotation(Feet + FVector(0, 0, Height), FRotator(0, Yaw, 0));
	return true;
}

void AWSFBattleCrowdRendererActor::EndMixedFrame(float BattleSeconds)
{
	for (auto& Entry : VertexBatches)
	{
		auto& Batch = Entry.Value;
		if (Batch.FixedMesh.IsValid())
		{
			SyncSquadSlots(Batch, BattleSeconds);
			continue;
		}
		auto* First = Batch.Components[0].Get();
		// 始终按可见序列连续切分。即使前排伤亡，前面各满批仍只需更新变换和动画，
		// 不会因为军团或阵营边界移动而让每一批都重新分配 GPU 场景实例。
		const int32 Total = First ? Batch.Transforms.Num() : 0;
		constexpr int32 Stride = FVertexBatch::FloatsPerInstance;
		int32 Index = 0;
		for (int32 Start = 0; Start < Total; ++Index)
		{
			const int32 Count = FMath::Min(Total - Start, Batch.BatchSize);
			if (Index == Batch.Components.Num()) { Batch.Components.AddDefaulted(); }
			auto& Slot = Batch.Components[Index];
			if (!Slot.IsValid())
			{
				Slot = CreateVertexComponent(First->GetStaticMesh(), First->GetMaterial(0));
			}
			SyncISMBatch(Slot.Get(), MakeArrayView(Batch.Transforms).Slice(Start, Count),
				MakeArrayView(Batch.Data).Slice(Start * Stride, Count * Stride));
			Start += Count;
		}
		for (; Index < Batch.Components.Num(); ++Index)
		{
			SyncISMBatch(Batch.Components[Index].Get(), {});
		}
	}
	for (auto& Entry : Characters)
	{
		if (auto* Character = Entry.Value.Get())
		{
			Character->SetActorHiddenInGame(!VisibleCharacters.Contains(Entry.Key));
			if (const auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
			{
				Character->GetMesh()->GlobalAnimRateScale = Battle->GetEffectiveBattleTimeScale();
			}
		}
	}
}

void AWSFBattleCrowdRendererActor::ResetMixedVisuals()
{
	SlotByUnit.Empty();
	SquadStyles.Reset();
	for (auto& Entry : VertexBatches)
	{
		Entry.Value.ClearSquads();
		for (auto& Slot : Entry.Value.Components)
		{
			if (auto* Component = Slot.Get()) { Component->DestroyComponent(); }
		}
	}
	for (auto& Entry : Characters)
	{
		if (auto* Character = Entry.Value.Get())
		{
			Character->Destroy();
		}
	}
	VertexBatches.Reset();
	Characters.Reset();
	CharacterMontages.Reset();
	VisibleCharacters.Reset();
}
