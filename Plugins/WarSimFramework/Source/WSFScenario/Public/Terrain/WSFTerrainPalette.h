// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "WSFTerrainPalette.generated.h"

class UMaterialInterface;
class UTexture2D;
class UWSFTerrainProfile;

/** 共享外观只持有表现参数。使用相同规则的地表可以在不同库里使用不同配色。 */
UCLASS(BlueprintType)
class WSFSCENARIO_API UWSFTerrainSurfaceStyle : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface", meta=(HideAlphaChannel))
	FLinearColor BaseColor = FLinearColor::White;

	/** 每层独立的颜色纹理。留空沿用宿主材质的默认贴图，原有底色仍写入顶点色。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface", meta=(DisplayName="地表基础色贴图"))
	TObjectPtr<UTexture2D> BaseColorMap;

	/** 仅用于宿主材质中的地表细节。按绘制通道绑定，不参与高度、坡度、贴地或通行计算。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface", meta=(DisplayName="地表法线贴图"))
	TObjectPtr<UTexture2D> NormalMap;

	/** 线性数据纹理，R 为环境光遮蔽，G 为粗糙度，B 为金属度。请关闭贴图的 sRGB。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface", meta=(DisplayName="地表 ORM 贴图"))
	TObjectPtr<UTexture2D> ORMMap;

	/** 三张贴图沿世界坐标每次平铺的实际边长。与权重图分辨率和地形格长无关。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface", meta=(DisplayName="平铺边长", Units="cm", ClampMin="0.01"))
	float TileSizeCm = 400.f;
};

/** 标识在库内唯一。库中的次序可以改变，已绑定场地只依赖标识查找。 */
USTRUCT(BlueprintType)
struct WSFSCENARIO_API FWSFTerrainEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface")
	FName Id;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface")
	TObjectPtr<UWSFTerrainProfile> Profile;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface")
	TObjectPtr<UWSFTerrainSurfaceStyle> Style;

	/** 没有共享外观时使用本条的线性底色。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface", meta=(HideAlphaChannel))
	FLinearColor Color = FLinearColor::White;

	/** 保留旧地图缺省时的自动地貌着色。指定共享外观后优先读取外观颜色。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface")
	bool bAutomaticColor = false;

#if WITH_EDITOR
	/** 普通视口和地形模式共用外观依赖判断，使修改贴图、替换外观和撤销后的显示一致。 */
	bool UsesAppearance(const UObject* Object) const;
#endif
};

/** 各场地只保存自己的编号到 Id 的对应关系，动态装配时按该顺序读取库。 */
UCLASS(BlueprintType)
class WSFSCENARIO_API UWSFTerrainPalette : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface", meta=(TitleProperty="Id"))
	TArray<FWSFTerrainEntry> Entries;

	/** 场地没有显式设置材质时使用的宿主材质，可读取权重参数和顶点色。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="WSF|Surface")
	TObjectPtr<UMaterialInterface> GroundMaterial;

	/** 保持指定槽位的顺序，只有用户主动应用库时才将新条目追加至尾部。 */
	bool Resolve(TArray<FName>& Ids, bool bAppend, TArray<TObjectPtr<UWSFTerrainProfile>>& Profiles,
		TArray<FLinearColor>& Colors, FString& Error) const;
};
