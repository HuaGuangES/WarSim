// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class AWSFBattlePlayerController;
class FWSFBattleSimulation;
class UCanvas;

/**
 * High-throughput F1~F5 3D->2D UCanvas tactical visual telemetry debugger for WSFSandbox.
 * Renders SC2 collision & bracing/charge mass rings (F1), formation slots & spring tethers (F2),
 * 2.5D Dijkstra flow-fields, SC2 ramps & blocked/dam cells (F3), dual-track 3D ballistics & engagement sightlines (F4),
 * and Midnight fire/torch illumination & night-vision rings (F5) at >90 FPS across 1,600+ units.
 */
class WSFSANDBOX_API FWSFBattleVisualDebugger
{
public:
	static void DrawActiveLayers(
		UCanvas* Canvas,
		const AWSFBattlePlayerController* BattlePC,
		const FWSFBattleSimulation& Sim,
		float InterpAlpha);
};
