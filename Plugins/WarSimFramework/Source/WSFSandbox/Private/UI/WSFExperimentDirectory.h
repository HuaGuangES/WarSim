// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFTroopTypes.h"
#include "GameFramework/Actor.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Subsystems/WorldSubsystem.h"
#include "WSFExperimentDirectory.generated.h"

/** 一组可复用的开局条件。未指定兵种或门时沿用目标地图的摆放。 */
USTRUCT()
struct FWSFExperimentPreset
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "WSF")
	FString Label;

	UPROPERTY(EditAnywhere, Category = "WSF")
	FName Troop;

	UPROPERTY(EditAnywhere, Category = "WSF")
	FName Gate;

	UPROPERTY(EditAnywhere, Category = "WSF")
	bool bClosed = false;

	/** 主军团的入场人数与远程方式，留空沿用地图。 */
	UPROPERTY(EditAnywhere, Category = "WSF")
	int32 Count = INDEX_NONE;

	UPROPERTY(EditAnywhere, Category = "WSF")
	EWSFProjectileTrajectory Trajectory = EWSFProjectileTrajectory::None;

	/** 仅覆盖开局时辰，战斗内仍由环境快照锁定。 */
	UPROPERTY(EditAnywhere, Category = "WSF", meta = (ClampMin = "-1", ClampMax = "23"))
	int32 Hour = INDEX_NONE;

	/** 通过剧本中的显式编号切换模板，不改变阵营或其他武将的装备。 */
	UPROPERTY(EditAnywhere, Category = "WSF")
	int32 HeroNumber = INDEX_NONE;

	UPROPERTY(EditAnywhere, Category = "WSF")
	FName HeroRow;
};

/** 地图保持软引用，单独浏览目录不应把所有战场加载到当前世界。 */
USTRUCT()
struct FWSFExperimentEntry
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "WSF")
	FString Title;

	UPROPERTY(EditAnywhere, Category = "WSF")
	FString Hint;

	UPROPERTY(EditAnywhere, Category = "WSF")
	TSoftObjectPtr<UWorld> Map;

	/** 由地图自身提供开局条件，目录只处理旅行、重试和返回，不注入战术参数。 */
	UPROPERTY(EditAnywhere, Category = "WSF")
	bool bMapDefaults = false;

	/** 展示编号允许跳号，未填时沿用目录位置。草稿和切图仍按完整包名识别。 */
	UPROPERTY(EditAnywhere, Category = "WSF")
	int32 DisplayNumber = INDEX_NONE;

	UPROPERTY(EditAnywhere, Category = "WSF")
	int32 Seed = 1;

	UPROPERTY(EditAnywhere, Category = "WSF")
	TArray<FWSFExperimentPreset> Presets;
};

USTRUCT()
struct FWSFExperimentList
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "WSF")
	FString Title;

	UPROPERTY(EditAnywhere, Category = "WSF")
	TArray<FWSFExperimentEntry> Entries;

	/** 未开放项目只展示文字，不能触发旅行。 */
	UPROPERTY(EditAnywhere, Category = "WSF")
	FString Upcoming;

	/** 目录项与草稿共用去除 PIE 前缀的完整包名，条目重新排列不改变身份。 */
	int32 FindPackage(const FString& Package) const;
	bool ValidateUniqueMaps(FString& Error) const;
};

/** 可放置的实验目录。只提供数据，允许不同的目录组织同一组战术地图。 */
UCLASS()
class AWSFExperimentDirectory : public AActor
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "WSF")
	FWSFExperimentList Settings;
};

/** 编辑中的文本与实际下发的数值分开，防止不完整输入被悄悄截断。 */
struct FWSFExperimentDraft
{
	FString Seed;
	int32 Preset = 0;
};

/** 按本地游戏实例隔离。跨图只携带值和包名，绝不保留旧世界的对象或控件。 */
UCLASS()
class UWSFExperimentSession : public UGameInstanceSubsystem
{
	GENERATED_BODY()

	friend class UWSFExperimentWorld;
	FString Home;
	FString Selected;
	TMap<FString, FWSFExperimentDraft> Drafts;
	FString PendingMap;
	/** 只有从目录明确进入的地图，才可在其内部往返期间继续显示返回栏。 */
	FString ActiveRoot;
	FWSFExperimentPreset Requested;
	int32 RequestedSeed = 0;
	bool bMapDefaults = false;

#if WITH_DEV_AUTOMATION_TESTS
public:
	/** 统计跨图会话的值存储，排除引擎对象管理、视口和内容缓存。 */
	SIZE_T MeasureStorage(int32& OutDrafts) const
	{
		OutDrafts = Drafts.Num();
		SIZE_T Bytes = sizeof(*this) + Drafts.GetAllocatedSize() + Home.GetAllocatedSize()
			+ Selected.GetAllocatedSize() + ActiveRoot.GetAllocatedSize() + PendingMap.GetAllocatedSize() + Requested.Label.GetAllocatedSize();
		for (const auto& Item : Drafts)
		{
			Bytes += Item.Key.GetAllocatedSize() + Item.Value.Seed.GetAllocatedSize();
		}
		return Bytes;
	}
#endif
};

/** 只在目录或已匹配的一次性跳转上装配视口。直接打开各实验时不接管输入和战局。 */
UCLASS()
class UWSFExperimentWorld : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& World) override;
	virtual void OnWorldEndPlay(UWorld& World) override;
	virtual void Deinitialize() override;

	bool Select(int32 Index);
	void Cycle();
	void ResetDraft();
	void EditSeed(const FString& Text);
	bool Enter();
	bool Retry();
	bool Return();
	const FWSFExperimentEntry* Entry() const;
	const FWSFExperimentDraft& Draft() const;
	const FString& Message() const { return Feedback; }
	bool UsesMapDefaults() const { return bMapDefaults; }
	bool HasPanel() const { return Panel.IsValid(); }
	TWeakPtr<SWidget> GetPanel() const { return Panel; }
	const AWSFExperimentDirectory* Directory() const { return Menu.Get(); }

private:
	UWSFExperimentSession* Session() const;
	void Prepare(UWSFExperimentSession& State);
	void Show();
	void ReleaseView();
	bool Travel(const FString& Map, bool bApply);
	TSharedRef<class SWidget> BuildMenu();
	TSharedRef<class SWidget> BuildReturn();
	void SyncSeed();
	FString Readback() const;

	TWeakObjectPtr<AWSFExperimentDirectory> Menu;
	TWeakObjectPtr<class UGameViewportClient> Viewport;
	TSharedPtr<class SWidget> Panel;
	TSharedPtr<class SEditableTextBox> SeedField;
	int32 Selection = INDEX_NONE;
	bool bLeaving = false;
	bool bFailed = false;
	bool bMapDefaults = false;
	FDelegateHandle TravelFailure;
	FString Feedback;
};
