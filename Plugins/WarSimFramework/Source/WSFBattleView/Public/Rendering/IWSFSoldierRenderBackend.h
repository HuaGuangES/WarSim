// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class AActor;
class FWSFBattleSimulation;

/**
 * Pluggable soldier, hero, projectile, and banner rendering backend seam for WSFBattleView.
 * Defaults to AWSFBattleCrowdRendererActor's zero-asset built-in ISM + Hero silhouette renderer today,
 * while ready to accept M3 VAT+ISM crowd & SkeletalMesh ACharacter hero rendering backends without
 * touching WSFBattle simulation or camera/controller code.
 */
class WSFBATTLEVIEW_API IWSFSoldierRenderBackend
{
public:
	virtual ~IWSFSoldierRenderBackend() = default;

	/** Binds or initializes rendering components on OwnerActor. */
	virtual void InitializeBackend(AActor* OwnerActor) = 0;

	/** Synchronizes visual instances/actors against the latest interpolated battle simulation frame. */
	virtual void SyncBattleFrame(const FWSFBattleSimulation& Sim, float InterpAlpha, float DeltaSeconds) = 0;

	/** Clears all active visual instances when a battle session ends or resets. */
	virtual void ResetBackend() = 0;
};
