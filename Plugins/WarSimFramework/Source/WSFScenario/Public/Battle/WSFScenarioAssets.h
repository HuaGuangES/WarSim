// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Engine/DataAsset.h"
#include "Engine/DataTable.h"
#include "Organization/WSFGroupDefinition.h"
#include "Terrain/WSFTerrainLayers.h"
#include "Terrain/WSFTerrainPalette.h"
#include "Terrain/WSFVegetation.h"
#include "WSFBattleEnvironmentState.h"
#include "Hydrology/WSFWaterCycle.h"
#include "WSFScenarioAssets.generated.h"

class UAnimMontage;
class UMaterialInterface;
class UWSFBattleRuleConfig;
class UWSFElementReactionMatrix;
class UWSFSkillDataAsset;
class UWSFTerrainProfile;
struct FWSFScenarioOptions;
struct FWSFTerrainLayerMaterial;

/**
 * @file WSFScenarioAssets.h
 * @brief 关卡制作数据。格子与地表索引表由关卡地形共同保存，独立场地可作为导入模板。
 */

/** 表现子资源由剧本和编辑器共用同一套检查。逐字段报告，便于作者一次定位全部缺项。 */
namespace WSFScenarioValidation
{
	using FReportIssue = TFunctionRef<void(const TCHAR* Field, const FString& Reason)>;

	/** 兵种表与剧本共用的战术行为校验。仅当军团编入战术组时强制要求填写行为。 */
	WSFSCENARIO_API bool CheckBehavior(const FWSFTroopTableRow& Row, bool bRequired, FString& OutError);

	WSFSCENARIO_API void CheckVisual(const UWSFTroopVisualAsset& Visual, FReportIssue Report);
	WSFSCENARIO_API void CheckVisual(const UWSFHeroVisualAsset& Visual, FReportIssue Report);
}

/** 初始水柱或受门控制的坝格。边界为场地格号，包含两端，水深以厘米计。
 *  普通水区只在装配时写入一次。绑定门的区域由关闭的门拦水，开口后由水文求解器接管。
 */
USTRUCT(BlueprintType)
struct WSFSCENARIO_API FWSFScenarioWaterRegion
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Water")
	FIntPoint First = FIntPoint::ZeroValue;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Water")
	FIntPoint Last = FIntPoint::ZeroValue;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Water", meta = (ClampMin = "0", Units = "cm"))
	float Depth = 0;

	/** 可选的一次性坝口。与场景门共用标识，放水后只能通过重开恢复，避免在单位脚下复建坝体。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Water")
	FName DamGate;
};

/**
 * 战术地形模板。拖入关卡时复制到地形 Actor，之后随该关卡独立编辑和保存。
 * 仿真与地表表现共用厘米坐标，原点对应左下格的最小角。
 */
UCLASS(BlueprintType, meta=(DisplayName="战术地形模板"))
class WSFSCENARIO_API UWSFBattleFieldAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	virtual void PostLoad() override;

#if WITH_EDITOR
	/** 只报告本次加载会改变玩法结果的格数。仅内存提示，不写入关卡。 */
	int32 MigratedSurfaceCount = 0;
#endif

	/** 高度场的尺寸与存储长度必须一致。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Field")
	FWSFBattleField25D Field;

	/** 数组下标对应格子底色和图层映射使用的本地编号。主地表编号由二者派生。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Field")
	TArray<TObjectPtr<UWSFTerrainProfile>> Palette;

	/** 动态地面的材质。留空使用引擎顶点色材质。自定义材质可读取顶点色以显示地表和环境变化。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Presentation")
	TObjectPtr<UMaterialInterface> GroundMaterial;

	/** 按 Palette 下标覆盖地表线性底色。未提供的下标沿用默认配色。改色不影响通行和环境规则。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Presentation", meta = (HideAlphaChannel))
	TArray<FLinearColor> PaletteColors;

	/** 共享库由编辑器显式绑定。原有内置调色板和场地的引用路径继续可用。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="WSF|Field")
	TObjectPtr<UWSFTerrainPalette> PaletteLibrary;

	UPROPERTY(VisibleAnywhere, Category="WSF|Field")
	TArray<FName> PaletteIds;

	/** 视觉图层独立于基础高度场，旧资产缺省不产生任何附加绘制。 */
	UPROPERTY(EditAnywhere, Category="WSF|Presentation")
	FWSFTerrainLayers Layers;

	/** 植被分布与视觉图层分开存储，旧场地缺省为空。 */
	UPROPERTY(EditAnywhere, Category="WSF|Field", meta=(DisplayName="植被"))
	FWSFVegetationData Vegetation;

	/** 关卡水文是城建、开战和空场景共用的输入。未开启时仍按旧剧本的初始水区装配。 */
	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="水循环"))
	FWSFWaterCycleConfig WaterCycle;

	/** 按格心闭区间记录初始水深。只在创建城市时填入，已经运行的水情由会话接管。 */
	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="地图初始水区"))
	TArray<FWSFScenarioWaterRegion> WaterRegions;

	/** 使用世界坐标和线性顶点色的水面材质。新水系沿用同一套材质和网格，留空时由宿主决定显示。 */
	UPROPERTY(EditAnywhere, Category="WSF|Water", meta=(DisplayName="水面材质"))
	TObjectPtr<UMaterialInterface> WaterMaterial;

	/** 无格号的剧本只核对闭区间。绑定到地图后统一验证越界、重叠、深度与坝口。 */
	static bool ValidateWaterRegions(TConstArrayView<FWSFScenarioWaterRegion> InRegions,
		const FWSFBattleField25D* Grid, FString& Error);
	bool ApplyPalette(UWSFTerrainPalette* Library, FString& Error);
	bool ResolveSurfaces(TArray<TObjectPtr<UWSFTerrainProfile>>& Profiles,
		TArray<FLinearColor>& Colors, FString& Error) const;
	UMaterialInterface* ResolveGroundMaterial() const;
	/** 按权重通道解析八层材质快照。无共享外观时返回空数组，空通道由宿主材质提供默认值。 */
	TArray<FWSFTerrainLayerMaterial> ResolveGroundLayerMaterials() const;
	/** 无贴图时返回空数组，有贴图时按八个绘制通道返回，未配置的通道保留空指针。 */
	TArray<TObjectPtr<UTexture2D>> ResolveGroundNormals() const;
	/** 仅校验高度和地表。用于迁移旧关卡后修复缺失的植被标识，常规装配必须使用完整校验。 */
	bool ValidateGround(FString& OutError) const;
	bool ValidateField(FString& OutError) const;
	/** 新旧地图统一确认是否需要在装配时重新编译主地表。 */
	bool NeedsSurfaceCompilation() const;
};

/** 场景只保存可复用的开局条件，运行时修改均作用于本局副本。 */
UCLASS(BlueprintType)
class WSFSCENARIO_API UWSFBattleScenarioAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	FText Title;

	/**
	 * 普通战斗与独立遭遇优先使用入口所在关卡的地形，同城战优先使用城市关卡。
	 * 旧关卡未放置地形、旧同世界野战只外链战略背景，或旧城市未配置城市关卡时，才读取此模板。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario", AdvancedDisplay, meta=(DisplayName="备用地形模板（旧版兼容）"))
	TObjectPtr<UWSFBattleFieldAsset> FieldAsset;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	TObjectPtr<UDataTable> TroopTable;

	/** 留空时按表中行名排序。显式列表限定可切换的兵种及其界面顺序。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	TArray<FName> TroopChoices;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	TObjectPtr<UDataTable> HeroTable;

	/** 与军团共用阵营 1、2。武将位置由战局根据所属阵营的部署决定。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	TArray<FWSFHeroInstance> Heroes;

	/** 显式引用模板以外的可装备技能，独立工程无需为这些技能额外配置主资产扫描。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	TArray<TObjectPtr<UWSFSkillDataAsset>> ExtraSkills;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	TObjectPtr<UAnimMontage> SkillMontage;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	TObjectPtr<UWSFBattleRuleConfig> Rules;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	TObjectPtr<UWSFElementReactionMatrix> ReactionMatrix;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	FWSFBattleEnvironmentState Environment;

	/** 区域不能重叠。留空沿用无预置水量的开局。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Water")
	TArray<FWSFScenarioWaterRegion> WaterRegions;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	int32 RandomSeed = 12345;

	/** 按场景摆放编号装配战术编组。成员行为固定取自兵种行，未编组军团沿用原有行军与作战规则。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Tactics")
	TArray<TObjectPtr<UWSFGroupDefinition>> Groups;

	/** 阵型可独立于兵种切换，同一份资产可以被多支军团采用。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Tactics")
	TArray<TObjectPtr<UWSFFormationProfile>> FormationChoices;

	/** 动态地表跟随形变。带 WSF.ScenarioGround 标签的静态地面在此模式下自动隐藏。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Presentation")
	bool bDynamicTerrain = true;

	/** 明确允许没有表现资产的原型使用基础几何体。已填写但无法加载的引用仍报错。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Presentation")
	bool bAllowFallbackVisuals = false;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Interaction")
	bool bStartPaused = false;

	/** 建议调试工具初始显示战斗检查面板。正式场景不据此改变任何战斗规则。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Inspection")
	bool bCombatInspection = false;

	/** 供开发工具对照照明的格号。完整预检检查边界与重复项，运行时不读取，也不自动点亮。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Inspection")
	TArray<FIntPoint> InspectionLightCells;

	/** 持续演练可关闭交战时限。全灭、溃败和追击仍使用常规结算。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Interaction")
	bool bUnlimitedCombat = false;

	/** 全部仍有效的行军命令到达后暂停一次。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Interaction")
	bool bPauseOnArrival = false;

	/** 配置战术编组时的自动接敌距离（厘米）。正值表示直接行进，主军团接敌后自动开战。
	 *  填零沿用场景原有的启动暂停设置，由调用方决定开战时机。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Interaction", meta = (ClampMin = "0", Units = "cm"))
	float TacticalContactDistance = 0.0f;

	/** 布阵和交战时允许整队移动，追击和结算阶段不再受理。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Interaction")
	bool bAllowMarch = true;

	/** 指定单类地表代价覆盖的目标索引。INDEX_NONE 表示没有指定地表。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Inspection")
	int32 CostPaletteIndex = INDEX_NONE;

	/** 用于标注地表与坡度的采样位置，均为战场世界平面坐标。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Inspection")
	TArray<FVector2D> TerrainSamples;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Inspection")
	TArray<FVector2D> SlopeSamples;

	/** 独立资产预检包括全部候选兵种；未配置备用地形时，格号上界与行军半径上限留给关卡预检。 */
	bool ValidatePreset(FString& OutError) const;

private:
	friend class AWSFBattleScenario;
	friend struct FWSFScenarioPlan;

	/** 运行时只解析本局实际部署的表现，编辑器预检再检查候选列表，避免每次重开加载整表。 */
	TArray<FName> CollectTroopNames() const;
	/** 普通战斗和遭遇均要求已解析的地形；只有独立预设校验允许省略地图。 */
	bool ValidateFieldInputs(FString& OutError, bool bRequireField = true) const;
	/** 对照格只在显式预检时检查。 */
	bool ValidateInspectionLights(FString& OutError) const;
	bool ValidateRosterReferences(FString& OutError) const;
	bool ValidateTactics(TSet<int32>& GroupedSquads, FString& OutError) const;
	bool ValidateCandidates(const FWSFScenarioOptions& Settings, bool bPrimaryGrouped, FString& OutError) const;
	/** 战略遭遇可以单独提供兵种表。错误路径始终指向实际读取的表，不要求预设也配置相同的名单。 */
	bool ValidateTroop(const UDataTable& SourceTable, FName Name, const FWSFTroopTableRow& Row,
		bool bOverrideCost, bool bGrouped, FString& OutError) const;
	bool ValidateHero(FName Name, const FWSFHeroTableRow& Row, FString& OutError) const;
};

/**
 * 本次启动的可选覆盖。未指定行名时使用首个军团的原始兵种，负一表示沿用资产值。
 * 只覆盖主军团所用的表行，同兵种的其他军团共享该行。地表代价按移动类型生效。
 */
USTRUCT(BlueprintType)
struct WSFSCENARIO_API FWSFScenarioOptions
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Scenario")
	FName TroopRow;

	/** 用于主兵种所有远程方式，None 沿用原表。近战方式不受影响。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Scenario")
	EWSFProjectileTrajectory TrajectoryOverride = EWSFProjectileTrajectory::None;

	/** 只关闭随机散布，仍然受地形、风和目标运动影响。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Scenario")
	bool bDisableScatter = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Scenario")
	float CollisionRadius = -1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Scenario")
	float MaxSlopeDegrees = -1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Scenario")
	float TerrainCost = -1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Scenario")
	bool bUniformCost = false;

	/** 沿用摆放顺序，调整第一扇门的完整开口宽度，单位为厘米。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Scenario")
	float GateWidth = -1;

	/** 主军团的入场人数（含军团内领袖）。-1 沿用摆放对象，正数只覆盖本次部署，不更改同兵种的其他军团。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Scenario", meta = (ClampMin = "-1"))
	int32 PrimarySquadSize = -1;

	/** 其余军团按关卡摆放编号指定兵种，省略时沿用地图。主军团仍由 TroopRow 单独管理。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Scenario")
	TMap<int32, FName> SquadTroops;

	/** 其余军团按摆放编号指定正数入场人数。重开后句柄世代改变，编号与地图的对应关系不变。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Scenario")
	TMap<int32, int32> SquadSizes;
};
