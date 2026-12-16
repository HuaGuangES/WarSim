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
#include "Materials/MaterialInterface.h"
#include "Skills/WSFSkillDataAsset.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFBattleMixedVisuals.cpp
 * @brief 内置后端的可选顶点动画和武将骨骼表现。模型只跟随逻辑位置，不参与碰撞和寻路。
 */

UInstancedStaticMeshComponent* AWSFBattleCrowdRendererActor::BindTroopVisual(FName Row, const UWSFTroopVisualAsset& Visual)
{
	if (Row.IsNone() || !FMath::IsFinite(Visual.MeshScale) || Visual.MeshScale <= 0 || !GetWorld())
	{
		return nullptr;
	}
	auto* Mesh = Visual.VATStaticMesh.LoadSynchronous();
	auto* Material = Visual.VATMaterial.LoadSynchronous();
	if (!Mesh || !Material)
	{
		return nullptr;
	}

	auto& Batch = VertexBatches.FindOrAdd(Row);
	auto* Component = Batch.Component.Get();
	if (!Component)
	{
		Component = NewObject<UInstancedStaticMeshComponent>(this);
		Component->SetupAttachment(GetRootComponent());
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->SetCanEverAffectNavigation(false);
		Component->SetNumCustomDataFloats(4);
		Batch.Component = Component;
	}
	Component->ClearInstances();
	Component->SetStaticMesh(Mesh);
	Component->SetMaterial(0, Material);
	Batch.Scale = Visual.MeshScale;
	if (!Component->IsRegistered())
	{
		Component->RegisterComponent();
	}
	return Component;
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

void AWSFBattleCrowdRendererActor::BeginMixedFrame()
{
	VisibleCharacters.Reset();
	for (auto& Entry : VertexBatches)
	{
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

void AWSFBattleCrowdRendererActor::EndMixedFrame()
{
	for (auto& Entry : VertexBatches)
	{
		auto& Batch = Entry.Value;
		if (auto* Component = Batch.Component.Get())
		{
			SyncISMTransforms(Component, Batch.Transforms);
			if (!Batch.Transforms.IsEmpty())
			{
				// 引擎批量接口包含结束下标，数据和变换严格按同一可见序列提交。
				Component->SetCustomData(0, Batch.Transforms.Num() - 1, Batch.Data, true);
			}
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
	for (auto& Entry : VertexBatches)
	{
		if (auto* Component = Entry.Value.Component.Get())
		{
			Component->DestroyComponent();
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
