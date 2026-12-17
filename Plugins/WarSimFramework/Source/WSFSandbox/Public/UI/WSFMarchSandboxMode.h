// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "WSFMarchSandboxMode.generated.h"

/**
 * @file WSFMarchSandboxMode.h
 * @brief 可用于任意战术场景的行军实验。作者在地图上放置场景入口、军团、目标与障碍。
 *        该模式提供镜头、操作与透视面板，正式场景仍可独立使用相同的行军和渲染接口。
 */
UCLASS(Blueprintable)
class WSFSANDBOX_API AWSFMarchSandboxMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AWSFMarchSandboxMode();
	virtual void StartPlay() override;

	/** B 键对照的单位半径，厘米。改动仅作用于本局兵种副本。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "WSF|Comparison", meta = (ClampMin = "1.0"))
	float ComparisonRadius = 88.0f;

	/** S 键对照的最大坡度角，角度。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "WSF|Comparison", meta = (ClampMin = "0", ClampMax = "85"))
	float ComparisonSlope = 22.0f;

	/** W 键调整第一扇活动门的完整开口宽度，厘米。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "WSF|Comparison", meta = (ClampMin = "1.0"))
	float ComparisonGateWidth = 130.0f;

	/** C 键对照地表的通行代价。目标地表取自战术预设，未设置时不提供此项。 */
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "WSF|Comparison", meta = (ClampMin = "0.01"))
	float ComparisonCost = 5.0f;
};
