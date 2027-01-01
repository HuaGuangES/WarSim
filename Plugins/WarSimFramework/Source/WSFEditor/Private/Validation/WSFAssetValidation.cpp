// Copyright WarSim Team. All Rights Reserved.

#include "Validation/WSFAssetValidation.h"

#include "Behavior/WSFTactic.h"
#include "Battle/WSFBattleScenario.h"
#include "EngineUtils.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Engine/DataTable.h"
#include "Misc/DataValidation.h"
#include "Misc/PackageName.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Tags/WSFBattleTags.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainLevel.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFAssetValidation)

/**
 * @file WSFAssetValidation.cpp
 * @brief 校验技能时间窗、战斗规则、导表边界及软引用，保留原始行和同刻关键帧顺序。
 */

FText FWSFAssetIssue::Format() const
{
	return FText::FromString(FString::Printf(TEXT("%s  %s  %s"), *Source.ToString(), *Location, *Message));
}

void FWSFAssetReport::Add(const UObject& Source, const FString& Location, const FString& Message, bool bError)
{
	Issues.Add({ FSoftObjectPath(&Source), Location, Message, bError, Source.IsA<AActor>() || Source.IsA<UWorld>() });
	NumErrors += bError ? 1 : 0;
}

namespace WSFAssetValidation
{
	bool Supports(const UObject* Asset)
	{
		if (!Asset)
		{
			return false;
		}
		if (const UDataTable* Table = Cast<UDataTable>(Asset))
		{
			const UScriptStruct* Type = Table->GetRowStruct();
			return Type && (Type->IsChildOf(FWSFTroopTableRow::StaticStruct()) || Type->IsChildOf(FWSFHeroTableRow::StaticStruct()));
		}
		return Asset->IsA<UWSFSkillDataAsset>() || Asset->IsA<UWSFBattleRuleConfig>()
			|| Asset->IsA<UWSFTroopVisualAsset>() || Asset->IsA<UWSFHeroVisualAsset>()
			|| Asset->IsA<UWSFBattleFieldAsset>() || Asset->IsA<UWSFBattleScenarioAsset>()
			|| Asset->IsA<UWSFBehaviorProfile>() || Asset->IsA<UWSFTactic>()
			|| Asset->IsA<UWSFFormationProfile>() || Asset->IsA<UWSFGroupDefinition>();
	}

	/** 按字段声明检查浮点与整型边界。轨道时间由执行窗口单独处理，负时间只警告。 */
	static void CheckNumbers(const UObject& Asset, FWSFAssetReport& Report, const UStruct* Type,
		const void* Data, const FString& Prefix = FString())
	{
		for (TFieldIterator<FNumericProperty> It(Type); It; ++It)
		{
			const FNumericProperty& Property = **It;
			if (!Property.HasAnyPropertyFlags(CPF_Edit) || (!Prefix.IsEmpty() && Property.GetFName() == TEXT("TimeSeconds")))
			{
				continue;
			}

			double Value;
			if (const auto* Float = CastField<FFloatProperty>(&Property))
			{
				Value = Float->GetPropertyValue_InContainer(Data);
			}
			else if (const auto* Integer = CastField<FIntProperty>(&Property))
			{
				Value = Integer->GetPropertyValue_InContainer(Data);
			}
			else
			{
				continue;
			}

			const FString Min = Property.GetMetaData(TEXT("ClampMin"));
			const FString Max = Property.GetMetaData(TEXT("ClampMax"));
			if (!FMath::IsFinite(Value))
			{
				Report.Add(Asset, Prefix + Property.GetName(), TEXT("需要有限数值"));
			}
			else if (!Min.IsEmpty() && Value < FCString::Atof(*Min))
			{
				Report.Add(Asset, Prefix + Property.GetName(), FString::Printf(TEXT("不能小于 %s"), *Min));
			}
			else if (!Max.IsEmpty() && Value > FCString::Atof(*Max))
			{
				Report.Add(Asset, Prefix + Property.GetName(), FString::Printf(TEXT("不能大于 %s"), *Max));
			}
		}
	}

	/** 空槽按运行时约定保留。只加载显式填写的引用，缺包时直接报告原路径。 */
	template<typename TReference>
	static auto Resolve(const TReference& Reference, const UObject& Source, const FString& Location, FWSFAssetReport& Report)
	{
		auto* Target = Reference.Get();
		if (!Target && !Reference.IsNull())
		{
			const FSoftObjectPath Path = Reference.ToSoftObjectPath();
			const FString PackageName = Path.GetLongPackageName();
			if (FPackageName::IsValidLongPackageName(PackageName, true) && FPackageName::DoesPackageExist(PackageName))
			{
				Target = Reference.LoadSynchronous();
			}
			if (!Target)
			{
				Report.Add(Source, Location, FString::Printf(TEXT("引用不存在或类型不匹配  %s"), *Path.ToString()));
			}
		}
		return Target;
	}

	/** 一批只检查一次共享技能和表现资产，行内仍标记每个引用到无效资产的位置。 */
	struct FBatch
	{
		FWSFAssetReport Report;
		TMap<const UObject*, bool> Checked;
		// 间接技能可能仅由武将行软引用。跨表加载期间保活，批次结束后报告仅保留路径。
		TArray<TStrongObjectPtr<const UWSFSkillDataAsset>> Skills;

		void CheckSkill(const UWSFSkillDataAsset& Skill)
		{
			Skills.Emplace(&Skill);
			const int32 Before = Report.NumErrors;
			CheckNumbers(Skill, Report, Skill.GetClass(), &Skill);
			auto CheckTrack = [&](const auto& Keys, const TCHAR* Track)
			{
				for (int32 Index = 0; Index < Keys.Num(); ++Index)
				{
					const float Time = Keys[Index].TimeSeconds;
					const FString Prefix = FString::Printf(TEXT("%s[%d]."), Track, Index);
					CheckNumbers(Skill, Report, Keys[Index].StaticStruct(), &Keys[Index], Prefix);
					const FString Location = Prefix + TEXT("TimeSeconds");
					if (!FMath::IsFinite(Time))
					{
						Report.Add(Skill, Location, TEXT("关键帧时间必须为有限值"));
					}
					else if (Time < 0.0f || Time > Skill.TotalDuration)
					{
						Report.Add(Skill, Location, FString::Printf(
							TEXT("%g 秒超出执行窗口 [0, %g]，战斗中将跳过该关键帧"), Time, Skill.TotalDuration), false);
					}
				}
			};
			CheckTrack(Skill.AnimTrack, TEXT("AnimTrack"));
			CheckTrack(Skill.FeelTrack, TEXT("FeelTrack"));
			CheckTrack(Skill.EnvironmentTrack, TEXT("EnvironmentTrack"));
			CheckTrack(Skill.HitboxTrack, TEXT("HitboxTrack"));

			if (!Skill.HasValidCastParameters() && Report.NumErrors == Before)
			{
				Report.Add(Skill, TEXT("技能参数"), TEXT("未通过运行时施法参数检查，请检查使用次数和各轨数值"));
			}
			if (!Skill.IsAllowedInPhase(WSFTags::Phase::PreBattle) && !Skill.IsAllowedInPhase(WSFTags::Phase::CombatActive))
			{
				Report.Add(Skill, TEXT("AllowedPhaseTags"), TEXT("没有可施放阶段，当前战斗仅支持布阵与交战"));
			}
		}

		bool CheckLeaf(const UObject& Asset)
		{
			if (const bool* Valid = Checked.Find(&Asset))
			{
				return *Valid;
			}
			const int32 Before = Report.NumErrors;
			if (const auto* Skill = Cast<UWSFSkillDataAsset>(&Asset))
			{
				CheckSkill(*Skill);
			}
			else
			{
				// 是否允许缺省整份表现由剧本决定。已经选中的表现资产按正式绑定要求逐字段检查。
				const auto ReportField = [&](const TCHAR* Field, const FString& Reason)
				{
					Report.Add(Asset, Field, Reason);
				};
				if (const auto* Hero = Cast<UWSFHeroVisualAsset>(&Asset))
				{
					WSFScenarioValidation::CheckVisual(*Hero, ReportField);
				}
				else if (const auto* Troop = Cast<UWSFTroopVisualAsset>(&Asset))
				{
					WSFScenarioValidation::CheckVisual(*Troop, ReportField);
				}
				else
				{
					CheckNumbers(Asset, Report, Asset.GetClass(), &Asset);
				}
			}
			const bool bValid = Report.NumErrors == Before;
			Checked.Add(&Asset, bValid);
			return bValid;
		}

		template<typename T>
		void CheckLink(const TSoftObjectPtr<T>& Ref, const UDataTable& Table, const FString& Location)
		{
			const T* Target = Resolve(Ref, Table, Location, Report);
			if (Target && !CheckLeaf(*Target))
			{
				Report.Add(Table, Location, FString::Printf(TEXT("引用的配置未通过校验  %s"), *Target->GetPathName()));
			}
		}

		void CheckTable(const UDataTable& Table)
		{
			TArray<FName> Names = Table.GetRowNames();
			Names.Sort(FNameLexicalLess());
			for (const FName Name : Names)
			{
				const FString Row = Name.ToString();
				TArray<FString> Problems;
				// NormalizeParameters 会修正输入，因此只允许在临时副本上调用。
				if (Table.GetRowStruct()->IsChildOf(FWSFTroopTableRow::StaticStruct()))
				{
					const auto* Data = Table.FindRow<FWSFTroopTableRow>(Name, TEXT("WSFEditor"), false);
					if (!Data)
					{
						Report.Add(Table, Row, TEXT("无法读取数据行"));
						continue;
					}
					auto Copy = *Data;
					Copy.NormalizeParameters(&Problems);
					for (const FString& Field : Problems)
					{
						Report.Add(Table, Row + TEXT(".") + Field, TEXT("兵种参数超出导表边界"));
					}
					// 兵种表可供未编组军团使用。只有场景预检掌握实际摆放，单表校验只检查已填写的行为。
					FString Error;
					if (!WSFScenarioValidation::CheckBehavior(Copy, false, Error))
					{
						Report.Add(Table, Row + TEXT(".BehaviorProfile"), Error);
					}
					CheckLink(Copy.VisualAsset, Table, Row + TEXT(".VisualAsset"));
				}
				else
				{
					const auto* Data = Table.FindRow<FWSFHeroTableRow>(Name, TEXT("WSFEditor"), false);
					if (!Data)
					{
						Report.Add(Table, Row, TEXT("无法读取数据行"));
						continue;
					}
					auto Copy = *Data;
					Copy.NormalizeParameters(&Problems);
					for (const FString& Problem : Problems)
					{
						Report.Add(Table, Row, TEXT("副本规范化结果：") + Problem);
					}
					CheckLink(Copy.VisualAsset, Table, Row + TEXT(".VisualAsset"));
					for (int32 Slot = 0; Slot < Copy.InitialSkills.Num(); ++Slot)
					{
						CheckLink(Copy.InitialSkills[Slot], Table, FString::Printf(TEXT("%s.InitialSkills[%d]"), *Row, Slot));
					}
				}
			}
		}

		/** 使用空战场调用正式阶段判定。每套规则只初始化一次，不生成单位、不推进战斗。 */
		void CheckCompatibility(UWSFBattleRuleConfig& Rules)
		{
			if (Skills.IsEmpty() || !Checked.FindRef(&Rules))
			{
				return;
			}
			FWSFBattleInitContext Context;
			Context.RuleConfigOverride = &Rules;
			FWSFBattleField25D Field;
			Field.Initialize(2, 2, 100.0f, FVector2f::ZeroVector);
			FWSFBattleSimulation Simulation;
			if (!Simulation.InitializeBattle(Context, Field, {}, {}))
			{
				Report.Add(Rules, TEXT("技能阶段"), TEXT("规则预览初始化失败"));
				return;
			}
			for (const auto& Reference : Skills)
			{
				const UWSFSkillDataAsset* Skill = Reference.Get();
				if (Checked.FindRef(Skill)
					&& !Simulation.IsSkillAllowedInPhase(*Skill, EWSFBattlePhase::PreBattleDeployment)
					&& !Simulation.IsSkillAllowedInPhase(*Skill, EWSFBattlePhase::CombatActive))
				{
					Report.Add(*Skill, TEXT("SkillCategoryTag"), FString::Printf(
						TEXT("在所选规则下没有可施放阶段  %s"), *Rules.GetPathName()), false);
				}
			}
		}
	};

	FWSFAssetReport Check(TConstArrayView<UObject*> Assets)
	{
		FBatch Batch;
		TSet<UObject*> Seen;
		TArray<UWSFBattleRuleConfig*> Rules;
		for (UObject* Asset : Assets)
		{
			if (!Supports(Asset) || Seen.Contains(Asset))
			{
				continue;
			}
			Seen.Add(Asset);
			++Batch.Report.NumChecked;
			FString Error;
			if (const auto* Field = Cast<UWSFBattleFieldAsset>(Asset))
			{
				if (!Field->ValidateField(Error))
				{
					Batch.Report.Add(*Field, TEXT("战术地形模板"), Error);
				}
			}
			else if (const auto* Preset = Cast<UWSFBattleScenarioAsset>(Asset))
			{
				if (!Preset->ValidatePreset(Error))
				{
					Batch.Report.Add(*Preset, TEXT("剧本"), Error);
				}
			}
			else if (const auto* Group = Cast<UWSFGroupDefinition>(Asset))
			{
				if (!Group->Validate(Error))
				{
					Batch.Report.Add(*Group, TEXT("战术编组"), Error);
				}
			}
			else if (const auto* Strategy = Cast<UWSFTactic>(Asset))
			{
				if (!Strategy->Validate(Error))
				{
					Batch.Report.Add(*Strategy, TEXT("军团战术策略"), Error);
				}
				else
				{
					// 按入口遍历可达出口。较早的无条件出口若等待更久，后面的短时出口仍可能先触发。
					TArray<FName> Open{ Strategy->Stages[0].Name };
					for (int32 I = 0; I < Open.Num(); ++I)
					{
						const auto* Step = Strategy->Stages.FindByPredicate([&](const auto& Item) { return Item.Name == Open[I]; });
						int64 Deadline = MAX_int64;
						for (const auto& Edge : Step->Transitions)
						{
							if (Edge.MinimumFrames >= Deadline)
							{
								Batch.Report.Add(*Strategy, Step->Name.ToString(), TEXT("出口被前面的无条件跳转遮蔽"), false);
								continue;
							}
							Open.AddUnique(Edge.Next);
							if (Edge.When.IsEmpty())
							{
								Deadline = Edge.MinimumFrames;
							}
						}
					}
					for (const auto& Step : Strategy->Stages)
					{
						if (!Open.Contains(Step.Name))
						{
							Batch.Report.Add(*Strategy, Step.Name.ToString(), TEXT("从入口阶段无法到达"), false);
						}
					}
				}
			}
			else if (const auto* Behavior = Cast<UWSFBehaviorProfile>(Asset))
			{
				if (!Behavior->Validate(Error))
				{
					Batch.Report.Add(*Behavior, TEXT("行为模式"), Error);
				}
			}
			else if (const auto* Formation = Cast<UWSFFormationProfile>(Asset))
			{
				if (!Formation->Validate(Error))
				{
					Batch.Report.Add(*Formation, TEXT("阵型"), Error);
				}
			}
			else if (const auto* Table = Cast<UDataTable>(Asset))
			{
				Batch.CheckTable(*Table);
			}
			else
			{
				Batch.CheckLeaf(*Asset);
				if (auto* Rule = Cast<UWSFBattleRuleConfig>(Asset))
				{
					Rules.Add(Rule);
				}
			}
		}
		for (UWSFBattleRuleConfig* Rule : Rules)
		{
			Batch.CheckCompatibility(*Rule);
		}
		return MoveTemp(Batch.Report);
	}

	FWSFAssetReport CheckLevelTerrain(UWorld& World)
	{
		FWSFAssetReport Report;
		Report.NumChecked = 1;
		FString Error;
		auto* Terrain = WSFTerrainEditor::FindLevelTerrain(World.GetCurrentLevel(), Error);
		if (!Terrain)
		{
			Report.Add(World, TEXT("关卡地形"), Error.IsEmpty() ? FString(TEXT("当前关卡没有 WSF 地形")) : Error);
		}
		else if (!IsValid(Terrain->FieldAsset))
		{
			Report.Add(*Terrain, TEXT("关卡地形"), TEXT("地形尚未初始化，请新建平地或导入模板"));
		}
		else
		{
			if (!Terrain->OwnsField())
			{
				Report.Add(*Terrain, TEXT("关卡地形"), TEXT("旧版外部引用，编辑前请在地形面板迁移到当前关卡"), false);
			}
			if (!Terrain->FieldAsset->ValidateField(Error)) { Report.Add(*Terrain, TEXT("关卡地形"), Error); }
		}
		return Report;
	}

	FWSFAssetReport CheckScenario(UWorld& World)
	{
		FWSFAssetReport Report;
		Report.NumChecked = 1;
		AWSFBattleScenario* Entry = nullptr;
		for (TActorIterator<AWSFBattleScenario> It(&World); It; ++It)
		{
			if (Entry)
			{
				Report.Add(**It, TEXT("场景入口"), TEXT("同一个世界中只能有一个战术场景入口"));
				return Report;
			}
			Entry = *It;
		}
		FString Error;
		if (!Entry || Entry->GetLevel() != World.GetCurrentLevel())
		{
			Report.Add(World, TEXT("场景入口"), Entry
				? TEXT("战术场景入口位于其他关卡，请将其所在关卡设为当前关卡后预检")
				: TEXT("请在当前关卡放置战术场景入口并指定剧本"));
		}
		else if (!Entry->ValidateScenario(Error))
		{
			Report.Add(*Entry, TEXT("场景预检"), Error);
		}
		return Report;
	}
}

bool UWSFAssetValidator::CanValidateAsset_Implementation(const FAssetData& AssetData, UObject* Asset,
	FDataValidationContext& Context) const
{
	return WSFAssetValidation::Supports(Asset);
}

EDataValidationResult UWSFAssetValidator::ValidateLoadedAsset_Implementation(const FAssetData& AssetData, UObject* Asset,
	FDataValidationContext& Context)
{
	const FWSFAssetReport Report = WSFAssetValidation::Check(MakeArrayView(&Asset, 1));
	for (const FWSFAssetIssue& Issue : Report.Issues)
	{
		if (Issue.bError)
		{
			Context.AddError(Issue.Format());
		}
		else
		{
			Context.AddWarning(Issue.Format());
		}
	}
	return Report.NumErrors > 0 ? EDataValidationResult::Invalid : EDataValidationResult::Valid;
}
