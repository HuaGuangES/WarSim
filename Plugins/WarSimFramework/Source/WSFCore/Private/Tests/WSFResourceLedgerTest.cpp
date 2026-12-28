// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Determinism/WSFChecksum.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "NativeGameplayTags.h"
#include "Types/WSFTagValueMap.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFResourceLedgerTests
{
	UE_DEFINE_GAMEPLAY_TAG_STATIC(ResourceA, "WSFTest.Resource.A");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(ResourceB, "WSFTest.Resource.B");

	static uint64 Fingerprint(const FWSFResourceLedger& Ledger)
	{
		FWSFChecksum Checksum;
		Ledger.AppendChecksum(Checksum);
		return Checksum.Finalize();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FResourceBundle, "WarSim.M1.Core.ResourceBundle",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FResourceBundle::RunTest(const FString&)
	{
		FWSFResourceLedger Balance;
		Balance.SetBalance(ResourceB, 10);
		Balance.SetBalance(ResourceA, 10);
		FWSFResourceLedger Cost;
		Cost.SetBalance(ResourceA, 6);
		Cost.SetBalance(ResourceB, 6);

		// 直接修改反射数组，模拟宿主绕过 SetBalance 填入重复项、乱序项或空标签。
		// 使用原始指纹检查失败后的金额和顺序，避免对非法账本执行依赖有序性的二分查询。
		auto CheckRejected = [this](const FString& Reason, FWSFResourceLedger Wallet, const FWSFResourceLedger& Bundle)
		{
			const uint64 Before = Fingerprint(Wallet);
			const uint64 BeforeCost = Fingerprint(Bundle);
			TestFalse(Reason + TEXT("应拒绝预检"), Wallet.CanAffordAll(Bundle));
			TestFalse(Reason + TEXT("应拒绝支付"), Wallet.TrySpendAll(Bundle));
			TestEqual(Reason + TEXT("余额账本保持原状"), Fingerprint(Wallet), Before);
			TestEqual(Reason + TEXT("开销清单保持原状"), Fingerprint(Bundle), BeforeCost);
		};

		// 用空开销单独验证余额侧结构，避免把余额查询失败误作结构检查生效。
		const FWSFResourceLedger Empty;
		auto Invalid = Cost;
		Invalid.Entries[1].ResourceTag = ResourceA;
		CheckRejected(TEXT("同资源两笔各六，余额只有十"), Balance, Invalid);
		CheckRejected(TEXT("余额重复"), Invalid, Empty);
		Invalid = Cost;
		Invalid.Entries.Swap(0, 1);
		CheckRejected(TEXT("开销乱序"), Balance, Invalid);
		CheckRejected(TEXT("余额乱序"), Invalid, Empty);
		Invalid = Cost;
		Invalid.Entries[1].ResourceTag = FGameplayTag();
		Invalid.Entries[1].Amount = 0;
		CheckRejected(TEXT("零开销也须有标签"), Balance, Invalid);
		CheckRejected(TEXT("余额标签无效"), Invalid, Empty);

		const uint64 Before = Fingerprint(Balance);
		TestTrue(TEXT("空包不扣款"), Balance.TrySpendAll(Empty));
		FWSFResourceLedger NoCost;
		NoCost.SetBalance(ResourceA, -1);
		NoCost.SetBalance(ResourceB, 0);
		TestTrue(TEXT("合法标签的非正开销仍然跳过"), Balance.TrySpendAll(NoCost));
		TestEqual(TEXT("免扣清单不改余额"), Fingerprint(Balance), Before);
		TestTrue(TEXT("合法整包可支付"), Balance.CanAffordAll(Cost) && Balance.TrySpendAll(Cost));
		FWSFChecksum Expected;
		Expected.AddInt32(2);
		Expected.AddTag(ResourceA);
		Expected.AddInt64(4);
		Expected.AddTag(ResourceB);
		Expected.AddInt64(4);
		TestEqual(TEXT("扣款后按原有标签顺序和金额格式写入指纹"), Fingerprint(Balance), Expected.Finalize());
		CheckRejected(TEXT("再次支付余额不足"), Balance, Cost);
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
