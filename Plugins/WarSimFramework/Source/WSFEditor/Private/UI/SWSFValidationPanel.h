// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Validation/WSFAssetValidation.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

/** 只保留最近一次校验的诊断快照，双击时再按路径解析资产。 */
class SWSFValidationPanel final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SWSFValidationPanel) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);

private:
	using FItem = TSharedPtr<FWSFAssetIssue>;

	FReply CheckSelection();
	FReply CheckLevel();
	void ShowReport(FWSFAssetReport Report);
	TSharedRef<ITableRow> MakeRow(FItem Item, const TSharedRef<STableViewBase>& Owner);
	void OpenSource(FItem Item);

	TSharedPtr<STextBlock> Summary;
	TArray<FItem> Items;
	TSharedPtr<SListView<FItem>> List;

#if WITH_DEV_AUTOMATION_TESTS
	friend class FWSFEditorPanelTest;
#endif
};
