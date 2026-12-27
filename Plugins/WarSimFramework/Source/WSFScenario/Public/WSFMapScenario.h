// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "WSFMapScenario.generated.h"

/** 由地图自行装配的玩家入口。调用者只读取结果，不获得修改仿真或直接持有世界的能力。 */
UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UWSFMapScenario : public UInterface
{
	GENERATED_BODY()
};

class WSFSCENARIO_API IWSFMapScenario
{
	GENERATED_BODY()

public:
	/** 地图完成 BeginPlay 后才能查询。未就绪时由调用者保留退出路径。 */
	virtual bool IsMapReady() const = 0;
	virtual FString DescribeMap() const = 0;
	/** 世界开始时只读查询合法交接所属的原始地图。未匹配会话时返回空，不消费交接。 */
	static FString IncomingOrigin(UWorld& World);
	/** 入口正在切图时拒绝另一份目录跳转。 */
	virtual bool IsMapLeaving() const { return false; }
};
