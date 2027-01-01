// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "WSFVegetation.generated.h"

class UStaticMesh;
class UMaterialInterface;
class UWSFBattleFieldAsset;
struct FWSFBattleField25D;
struct FWSFTerrainLayers;

/** 派生规则由植被类型决定，降低显示密度、裁剪或更换模型不会改动玩法。 */
UENUM(BlueprintType)
enum class EWSFVegetationKind : uint8
{
	Decorative UMETA(DisplayName="纯表现"),
	Area UMETA(DisplayName="区域植被"),
	Solid UMETA(DisplayName="实体植被")
};

/** 同一类型可被多个植被库引用。已绘制的场地按稳定标识查找类型，不按数组序号查找。 */
UCLASS(BlueprintType, meta=(DisplayName="WSF 植被类型"))
class WSFSCENARIO_API UWSFVegetationType : public UDataAsset
{
	GENERATED_BODY()

public:
	/** 同库内必须唯一。被场地使用后，更名需要同时迁移对应密度层。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="外观与用途", meta=(DisplayName="类型标识"))
	FName Id;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="外观与用途", meta=(DisplayName="用途"))
	EWSFVegetationKind Kind = EWSFVegetationKind::Decorative;

	/** 以接地位置为局部原点。留空时可以使用宿主的简易预览。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="外观与用途", meta=(DisplayName="模型"))
	TObjectPtr<UStaticMesh> Mesh;

	/** 可选的外观覆盖，留空时保留模型材质。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="外观与用途", meta=(DisplayName="覆盖材质"))
	TObjectPtr<UMaterialInterface> Material;

	/** 满密度格的期望株数。小数部分使用固定种子的概率门限，低密度层是高密度层的子集。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="分布条件", meta=(DisplayName="每格株数", ClampMin="0", ClampMax="16"))
	float DensityPerCell = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="分布条件", meta=(DisplayName="最低高程", Units="cm"))
	float MinHeightCm = -1000000.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="分布条件", meta=(DisplayName="最高高程", Units="cm"))
	float MaxHeightCm = 1000000.f;

	/** 以逻辑高度场格心邻域最大坡度筛选。90 度允许全部坡度。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="分布条件", meta=(DisplayName="最大坡度", ClampMin="0", ClampMax="90", Units="deg"))
	float MaxSlopeDegrees = 90.f;

	/** 按底色和权重在格心推导出的主地表筛选。空数组允许所有地表，开战后沿用装配时的分布。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="分布条件", meta=(DisplayName="允许地表编号"))
	TArray<uint8> AllowedSurfaces;

	/** 实体的缩放也作用于树干阻挡。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="分布条件", meta=(DisplayName="最小缩放", ClampMin="0.01", ClampMax="100"))
	float MinScale = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="分布条件", meta=(DisplayName="最大缩放", ClampMin="0.01", ClampMax="100"))
	float MaxScale = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="分布条件", meta=(DisplayName="随机朝向"))
	bool bRandomYaw = true;

	/** 只影响显示。零表示不启用距离裁剪。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="外观与用途", meta=(DisplayName="裁剪距离", Units="cm", ClampMin="0"))
	float CullDistanceCm = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="实体阻挡", meta=(DisplayName="树干半径", Units="cm", ClampMin="0.1", EditCondition="Kind == EWSFVegetationKind::Solid", EditConditionHides))
	float RadiusCm = 16.f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="实体阻挡", meta=(DisplayName="阻挡高度", Units="cm", ClampMin="0.1", EditCondition="Kind == EWSFVegetationKind::Solid", EditConditionHides))
	float HeightCm = 250.f;

	/** 参与现有的决堤、破障范围判定。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="实体阻挡", meta=(DisplayName="允许破障清除", EditCondition="Kind == EWSFVegetationKind::Solid", EditConditionHides))
	bool bDestructible = true;

	/** 树干所在格成为焦土时释放障碍。石块等不可燃实体可保持关闭。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="实体阻挡", meta=(DisplayName="焦土移除", EditCondition="Kind == EWSFVegetationKind::Solid", EditConditionHides))
	bool bBurnable = false;

	/** 满密度下附加的远程散射概率。重叠的区域取最大值，燃尽后失效。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="区域效果", meta=(DisplayName="远程掩护", ClampMin="0", ClampMax="0.85", EditCondition="Kind == EWSFVegetationKind::Area", EditConditionHides))
	float RangedEvasionBonus = 0.f;

	/** 满密度下可额外燃烧的 5Hz 环境刻。显式时长和反应矩阵优先。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="区域效果", meta=(DisplayName="附加燃料刻数", ClampMin="0", ClampMax="65535", EditCondition="Kind == EWSFVegetationKind::Area", EditConditionHides))
	int32 FuelTicks = 0;

	bool Validate(FString& Error) const;
};

UCLASS(BlueprintType, meta=(DisplayName="WSF 植被库"))
class WSFSCENARIO_API UWSFVegetationLibrary : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Vegetation", meta=(DisplayName="植被类型"))
	TArray<TObjectPtr<UWSFVegetationType>> Types;

	UWSFVegetationType* Find(FName TypeId) const;
	bool Validate(FString& Error) const;
};

/** 逻辑格密度。坐标和左下角原点与场地一致，每格一字节，0 为空，255 为满。 */
USTRUCT()
struct WSFSCENARIO_API FWSFVegetationLayer
{
	GENERATED_BODY()

	UPROPERTY()
	FName TypeId;

	UPROPERTY()
	TArray<uint8> Density;
};

/** 场地保存共享库引用和稀疏的类型列表。首次画到某个类型时才创建对应的整图密度层。 */
USTRUCT()
struct WSFSCENARIO_API FWSFVegetationData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="WSF|Vegetation", meta=(DisplayName="植被库"))
	TObjectPtr<UWSFVegetationLibrary> Library;

	UPROPERTY(EditAnywhere, Category="WSF|Vegetation", meta=(DisplayName="分布种子"))
	int32 Seed = 1;

	UPROPERTY()
	TArray<FWSFVegetationLayer> Layers;

	/** 城市场地的临时过滤集，来自战略存档，永不写入作者资产。 */
	TSet<uint64> RemovedSolids;

	FWSFVegetationLayer* FindLayer(FName TypeId);
	const FWSFVegetationLayer* FindLayer(FName TypeId) const;
	/** 只检查格数、层数和总容量；绑定库与类型标识由编辑服务另行检查。 */
	bool CanAddLayer(int32 Width, int32 Height) const;
	bool Validate(int32 Width, int32 Height, FString& Error) const;

	/** 改尺寸时按格复制左下角重叠区，新增区域填零。失败则保留原始数据。 */
	bool Resize(int32 OldWidth, int32 OldHeight, int32 NewWidth, int32 NewHeight);
};

/** 分布算法派生的临时实例。稳定标识只由类型、种子、格坐标和格内序号决定。 */
struct WSFSCENARIO_API FWSFVegetationInstance
{
	uint64 StableId = 0;
	FVector Location = FVector::ZeroVector;
	float YawDegrees = 0.f;
	float Scale = 1.f;
	FIntPoint Cell = FIntPoint::ZeroValue;
};

namespace WSFVegetation
{
	inline constexpr int32 MaxTypes = 64;
	inline constexpr int32 MaxDensityBytes = 64 * 1024 * 1024;
	/** 只对空库填入默认类型；类型的 Outer 为该库，随宿主包共同保存。 */
	WSFSCENARIO_API bool InitializeDefaultLibrary(UWSFVegetationLibrary& Library);

	/** 为新场地或库提供可独立保存的草、灌木、乔木占位类型。 */
	WSFSCENARIO_API UWSFVegetationLibrary* CreateDefaultLibrary(UObject* Outer);

	/** 预览、战局和分块更新共用。先清空 Out，左右边界按左闭右开裁到场地，失败不保留部分结果。 */
	WSFSCENARIO_API bool Generate(const UWSFBattleFieldAsset& Asset, const UWSFVegetationType& Type,
		const FIntRect& Bounds, TArray<FWSFVegetationInstance>& Out);

	/** 预览传入原图按格心筛选，已编译战场直接读取格内编号。冻结后的战局由 GenerateVisuals 保留开局分布。 */
	WSFSCENARIO_API bool Generate(const FWSFBattleField25D& Field, const FWSFVegetationData& Data,
		const UWSFVegetationType& Type, const FIntRect& Bounds, TArray<FWSFVegetationInstance>& Out,
		const FWSFTerrainLayers* SourceLayers = nullptr);
}
