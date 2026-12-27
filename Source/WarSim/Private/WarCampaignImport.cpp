// Copyright WarSim Team. All Rights Reserved.

#if WITH_EDITOR
#include "WarCampaignBriefing.h"
#include "WSFCampaignPawn.h"
#include "EngineUtils.h"
#include "FileHelpers.h"
#include "JsonObjectConverter.h"

/** 只在编辑器显式执行。以模板方式打开关卡，按可编辑字段导入剧本，始终另存到宿主。 */
static FAutoConsoleCommand GImportCampaign(TEXT("WarSim.ImportCampaign"), TEXT("从宿主 JSON 新建战略地图"),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		const FString Path = TEXT("/Game/Campaign/L_TwoPasses");
		const FString File = FPaths::ProjectDir() / TEXT("Tools/Campaign/TwoPasses.json");
		const FString Template = FPackageName::LongPackageNameToFilename(
			TEXT("/WarSimFramework/Examples/Maps/L_10_Conquest"), FPackageName::GetMapPackageExtension());
		FString Json;
		TSharedPtr<FJsonObject> Data;
		if (FPackageName::DoesPackageExist(Path) || !FFileHelper::LoadFileToString(Json, *File)
			|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Data) || !Data
			|| !FEditorFileUtils::LoadMap(Template, true, false))
		{
			UE_LOG(LogTemp, Error, TEXT("目标地图已存在或剧本与模板无法读取"));
			return;
		}
		auto* World = GEditor->GetEditorWorldContext().World();
		for (TActorIterator<AWSFCampaignPawn> It(World); It; ++It)
		{
			// 只访问关卡允许编辑的剧本属性。宿主不链接插件的私有类型。
			auto* Field = FindFProperty<FStructProperty>(It->GetClass(), TEXT("Settings"));
			if (!Field || !Field->HasAnyPropertyFlags(CPF_Edit)) { continue; }
			FStructOnScope Fresh(Field->Struct);
			if (!FJsonObjectConverter::JsonObjectToUStruct(Data.ToSharedRef(), Field->Struct,
				Fresh.GetStructMemory(), CPF_Edit, CPF_Transient)) { break; }
			Field->CopyCompleteValue(Field->ContainerPtrToValuePtr<void>(*It), Fresh.GetStructMemory());
			auto* Brief = World->SpawnActor<AWarCampaignBriefing>();
			if (!Brief) { break; }
			for (const auto& Item : Data->GetArrayField(TEXT("settlements")))
			{
				FWSFGraphNode Node;
				const auto Site = Item->AsObject();
				if (!FJsonObjectConverter::JsonObjectToUStruct(Site->GetObjectField(TEXT("node")).ToSharedRef(), &Node)) { return; }
				Brief->Labels.Add(FWSFSettlementId::FromGraphNodeId(Node.NodeId), Site->GetStringField(TEXT("label")));
			}
			for (const auto& Item : Data->GetArrayField(TEXT("armies")))
			{
				FWSFCampaignArmy Army;
				if (!FJsonObjectConverter::JsonObjectToUStruct(Item->AsObject().ToSharedRef(), &Army)) { return; }
				Brief->OpeningStrength.Add(Army.Id, Army.Soldiers);
			}
			if (UEditorLoadingAndSavingUtils::SaveMap(World, Path))
			{
				UE_LOG(LogTemp, Display, TEXT("宿主战役地图已生成 %s"), *Path);
				return;
			}
			break;
		}
		UE_LOG(LogTemp, Error, TEXT("战役剧本未能写入地图"));
	}));
#endif
