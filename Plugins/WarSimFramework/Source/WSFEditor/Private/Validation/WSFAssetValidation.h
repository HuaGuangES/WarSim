// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorValidatorBase.h"
#include "WSFAssetValidation.generated.h"

/**
 * @file WSFAssetValidation.h
 * @brief 原生数据校验与配表校验台共用只读检查，结果只持有路径，不延长资产生命周期。
 */

struct FWSFAssetIssue
{
	FSoftObjectPath Source;
	FString Location;
	FString Message;
	bool bError = false;

	FText Format() const;
};

struct FWSFAssetReport
{
	/** 只统计本次选择中支持的根资产，引用链上的技能不重复计数。 */
	int32 NumChecked = 0;
	int32 NumErrors = 0;
	TArray<FWSFAssetIssue> Issues;

	void Add(const UObject& Source, const FString& Location, const FString& Message, bool bError = true);
};

namespace WSFAssetValidation
{
	bool Supports(const UObject* Asset);

	/** 显式选中的每套战斗规则分别与技能配对。未选择规则时只检查资产自身约束。 */
	FWSFAssetReport Check(TConstArrayView<UObject*> Assets);
}

/** UE 原生校验入口，由编辑器校验子系统发现，仅处理框架资产与对应行类型的数据表。 */
UCLASS()
class UWSFAssetValidator final : public UEditorValidatorBase
{
	GENERATED_BODY()

public:
	virtual bool CanValidateAsset_Implementation(const FAssetData& AssetData, UObject* Asset,
		FDataValidationContext& Context) const override;
	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& AssetData, UObject* Asset,
		FDataValidationContext& Context) override;
};
