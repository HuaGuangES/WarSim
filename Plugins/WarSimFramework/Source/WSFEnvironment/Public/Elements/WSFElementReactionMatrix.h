// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Determinism/WSFDeterministicRng.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentTypes.h"
#include "WSFElementReactionMatrix.generated.h"

/**
 * 单格地表元素的内置编号，存入 FWSFCellElementState::ElementIndex。
 * 编号 5 及以上预留给宿主自定义元素。
 */
UENUM(BlueprintType)
enum class EWSFBuiltinElementType : uint8
{
	None         = 0 UMETA(DisplayName = "None"),
	Fire         = 1 UMETA(DisplayName = "Fire"),
	FlammableOil = 2 UMETA(DisplayName = "Flammable Oil"),
	DenseSmoke   = 3 UMETA(DisplayName = "Dense Smoke / Steam"),
	MudBog       = 4 UMETA(DisplayName = "Mud Bog")
};

/**
 * 单条反应规则，由施加元素和目标地表共同决定反应结果。
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFElementReactionRule
{
	GENERATED_BODY()

	/** 施加到目标格的元素标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	FGameplayTag IncomingElementTag;

	/** 目标格已有元素或地形的标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	FGameplayTag TargetSurfaceOrTerrainTag;

	/** 反应后的地表元素。留空时可单独生成限时烟幕。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	FGameplayTag ResultingElementTag;

	/** 结果元素或独立烟幕的持续时间，单位为 5Hz 环境刻。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction", meta = (ClampMin = "0"))
	int32 ResultDurationTicks = 50;

	/** 反应格内单位受到的即时范围伤害配置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	float InstantDamage = 0.0f;

	/** 反应格内单位受到的即时士气冲击配置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	float MoraleShock = 0.0f;

	/** 反应是否产生阻挡视线的浓烟或蒸汽。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	bool bCreatesSmokeOcclusion = false;

	/** 是否将浅水冻结成可通行冰面。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	bool bFreezesWater = false;

	/** 是否打破现有冰面并恢复液态水。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	bool bBreaksFrozenIce = false;

	/** 燃尽后是否留下不可复燃的焦土。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	bool bScorchesTerrainOnBurnout = false;
};

/**
 * 按施加元素与目标标签查找地表反应规则。
 */
UCLASS(BlueprintType)
class WSFENVIRONMENT_API UWSFElementReactionMatrix : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|ElementReaction")
	TArray<FWSFElementReactionRule> ReactionRules;

public:
	/**
	 * 优先精确匹配两个标签，再按标签层级匹配。
	 * 同一优先级按配置顺序返回首条命中规则。
	 */
	const FWSFElementReactionRule* FindMatchingRule(const FGameplayTag& IncomingTag, const FGameplayTag& TargetTag) const;

	/** 宿主原始标签优先于内置编号。每一层先匹配已有元素，再回退到地形，只返回一条规则。 */
	const FWSFElementReactionRule* FindCellRule(
		FGameplayTag SourceTag, FGameplayTag BuiltinTag, const FWSFCellElementState& Elem,
		const UWSFTerrainProfile* Terrain) const;
};

/**
 * 地表元素单步演算参数。
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFElementalStepParams
{
	GENERATED_BODY()

	/** 施加反应时由模拟器同步水文上限。 */
	float MaxFreezableDepth = 140.0f;

	/** 满风力下正顺风传播的额外倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Elements", meta = (ClampMin = "0.0"))
	float DownwindFireSpreadBoost = 2.5f;

	/** 灭火水深阈值（厘米）。经环境模拟器调用时取自水文配置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Elements", meta = (ClampMin = "0.0"))
	float FireQuenchWaterDepth = 25.0f;

	/** 水火反应生成的蒸汽持续刻数，最少一刻。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Elements")
	uint16 QuenchSteamTicks = 20;
};

/** 单格即时反应。仅传递格号和数值，单位伤亡与士气由上层结算。 */
struct FWSFElementReactionEvent
{
	int32 CellIndex;
	float InstantDamage;
	float MoraleShock;
};

/** 地表元素求解器。先读取步初邻域，再衰减本格状态，最后统一提交点火请求。 */
class WSFENVIRONMENT_API FWSFElementalSurfaceSolver
{
public:
	/** 预分配每格一个字节的点火缓冲，供后续环境步复用。 */
	void ReserveBuffers(int32 NumCells);

	/** 只在格子首次成为焦土时递增。表现可用它跳过没有覆盖变化的环境刻。 */
	uint32 GetScorchRevision() const { return ScorchRevision; }

	/** 原生标签及其后代优先，其余标签只按完整叶名匹配旧别名。未识别时返回 None，不影响宿主按原标签匹配矩阵。 */
	static uint8 ResolveElementTagToIndex(const FGameplayTag& ElementTag);

	/** 将内置元素还原为反应矩阵使用的原生标签。 */
	static FGameplayTag ResolveBuiltinElementToTag(EWSFBuiltinElementType Element);

	/** 统一提交矩阵规则。按格号顺序追加即时事件，未配置单位效果时不写事件。 */
	static bool ApplyReaction(
		FWSFCellElementState& Elem, int32 CellIndex, float Depth, const FWSFElementalStepParams& Params,
		const FWSFElementReactionRule& Rule, int32 FallbackTicks, TArray<FWSFElementReactionEvent>* OutEvents);

	/** 圆形区域即时反应。调用方传入与周期演算相同的灭火参数，独立求解时使用默认值。 */
	static bool ApplySurfaceElementCircle(
		const FWSFBattleField25D& Field,
		TConstArrayView<float> WaterDepthCells,
		TArrayView<FWSFCellElementState> ElementCells,
		FVector2f Center2D,
		float Radius,
		EWSFBuiltinElementType Element,
		int32 DurationTicks,
		const UWSFElementReactionMatrix* ReactionMatrix = nullptr,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette = {},
		const FWSFElementalStepParams& Params = FWSFElementalStepParams(),
		TArray<FWSFElementReactionEvent>* OutEvents = nullptr,
		FGameplayTag SourceTag = FGameplayTag(),
		TConstArrayView<FWSFCellGroundCover> GroundCover = {});

	/** 推进一刻水火反应、雨天地表软化、顺风蔓延和燃料消耗，分别报告表现与导航变化。 */
	void StepElementalAutomata(
		const FWSFBattleField25D& Field,
		TConstArrayView<float> WaterDepthCells,
		TArrayView<FWSFCellElementState> ElementCells,
		const FWSFBattleEnvironmentState& EnvState,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
		FWSFDeterministicRng& RandomStream,
		const FWSFElementalStepParams& Params,
		bool& bOutVisualChanged,
		bool& bOutTopologyChanged,
		TConstArrayView<FWSFCellGroundCover> GroundCover = {});

private:
	friend struct FWSFMapWaterWork;
	friend class FWSFEnvironmentSimulator;
	/** 协调器已检查暴雨，并为所有潜在火源预留八邻域。 */
	void StepActiveRows(
		const struct FWSFEnvironmentRows& Rows,
		const FWSFBattleField25D& Field,
		TConstArrayView<float> WaterDepthCells,
		TArrayView<FWSFCellElementState> ElementCells,
		const FWSFBattleEnvironmentState& EnvState,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
		FWSFDeterministicRng& RandomStream,
		const FWSFElementalStepParams& Params,
		bool& bOutVisualChanged,
		bool& bOutTopologyChanged,
		TConstArrayView<FWSFCellGroundCover> GroundCover,
		TConstArrayView<float> SoilMm = {}, TConstArrayView<float> RetainedMm = {}, float SoilCapacityMm = 0.f);

	uint32 ScorchRevision = 0;

	/** 待点火类型（0 无、1 地表、2 火油）。同一目标有多个来源时优先保留火油。 */
	TArray<uint8> ScratchNextElementBuffer;
};
