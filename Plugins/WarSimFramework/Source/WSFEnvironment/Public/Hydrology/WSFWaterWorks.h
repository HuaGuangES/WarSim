// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFWaterWorks.generated.h"

struct FWSFBattleField25D;
class FWSFChecksum;

/** 设施改变相邻格之间的过水条件。地面碰撞、导航障碍和建筑外观仍由各自的系统提供。 */
UENUM(BlueprintType)
enum class EWSFWaterWorkKind : uint8
{
	Wall UMETA(DisplayName="挡水墙"),
	Drain UMETA(DisplayName="排水沟"),
	Dam UMETA(DisplayName="可决口水坝"),
	Gate UMETA(DisplayName="水闸")
};

/**
 * 一段连续的格边。First 到 Last 为递增闭区间，每个格与沿 Direction 的邻格组成一条过水边。
 * 墙坝和闸的排列方向垂直于过水方向，沟渠沿过水方向延伸。水流都由两侧实际水位决定。
 * 例如 (4,2) 到 (4,7) 配 (1,0) 在第 4、5 列之间筑六格长的坝，开闸位置要独立留出一段。
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterWork
{
	GENERATED_BODY()

	/** 同一场地内唯一的正整数。拆分多段可分别控制开度或局部决口。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="1"))
	int32 Id = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	EWSFWaterWorkKind Kind = EWSFWaterWorkKind::Wall;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	FIntPoint First = FIntPoint::ZeroValue;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	FIntPoint Last = FIntPoint::ZeroValue;

	/** 仅允许四个正交单位向量，不能斜跨、跳格或超出场地。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	FIntPoint Direction = FIntPoint(1, 0);

	/** 相对于两侧较高地面的挡水高度。水面高于堰顶后可漫溢。排水沟忽略此项。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0", Units="cm"))
	float CrestHeightCm = 300.f;

	/** 仅用于闸门。关闸仍允许漫顶，全开按普通格边通水并受额定能力约束。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0", ClampMax="1"))
	float Opening = 0.f;

	/** 全开闸门总流量或单条沟渠的过流能力，单位立方米每秒。零表示仅按水面高差限流。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0"))
	float CapacityM3PerSecond = 0.f;

	/** 仅水坝可被破坏。决口后该段完全恢复原格边，本局内不可复建。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	bool bBreached = false;
};

/** 参数和当前开度、破损状态一起随水情复制、存档和校验，不持有对场景对象的引用。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterWorks
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	TArray<FWSFWaterWork> Items;

	bool IsEmpty() const { return Items.IsEmpty(); }
	bool Validate(const FWSFBattleField25D& Field, FString& Error) const;
	bool Validate(int32 Width, int32 Height, FString& Error) const;
	void AppendChecksum(FWSFChecksum& Sum) const;

	/** 仅实际修改返回 true，便于协调器唤醒已休眠水面。 */
	bool SetGateOpening(int32 Id, float Opening);
	bool BreachDam(int32 Id);
	/** 按世界坐标闭矩形命中真实坝边，既不移动水量，也不影响未命中的邻段。 */
	bool BreachDams(const FWSFBattleField25D& Field, FVector2f WorldMin, FVector2f WorldMax);
};
