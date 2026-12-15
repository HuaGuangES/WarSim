// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Types/WSFHandleTypes.h"
#include "WSFUnitHandleTypes.generated.h"

/**
 * @file WSFUnitHandleTypes.h
 * @brief WSFUnit 模块导出的阵营、武将与作战部队强类型世代句柄。
 *
 * 战略层（WSFCampaign）与战术单局层（WSFBattle）共同依赖 WSFUnit 数据契约层，
 * 因此将跨战局流转的势力、武将与编制方阵句柄收敛于此，保持 WSFCore 与 WSFSpatial 零业务污染。
 */

/** 势力/阵营唯一标识（适用于战略大地图政权或单局战术交战阵营）。 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFFactionId
{
	GENERATED_BODY()

	/** 对象池槽位或静态编号，INDEX_NONE 表示无效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Value = INDEX_NONE;

	/** 静态编号使用第 0 代，动态槽位从第 1 代起，每次回收后递增。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Generation = 0;

	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFFactionId)
};

/** 武将/主帅/军师运行时实例唯一标识。 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFHeroId
{
	GENERATED_BODY()

	/** 对象池槽位或静态编号，INDEX_NONE 表示无效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Value = INDEX_NONE;

	/** 静态编号使用第 0 代，动态槽位从第 1 代起，每次回收后递增。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Generation = 0;

	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFHeroId)
};

/** 单局战术战场或战略集团军配伍中的作战部队/方阵唯一标识。 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFSquadId
{
	GENERATED_BODY()

	/** 对象池槽位或静态编号，INDEX_NONE 表示无效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Value = INDEX_NONE;

	/** 静态编号使用第 0 代，动态槽位从第 1 代起，每次回收后递增。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Generation = 0;

	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFSquadId)
};
