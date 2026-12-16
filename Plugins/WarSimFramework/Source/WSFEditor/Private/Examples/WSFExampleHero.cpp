// Copyright WarSim Team. All Rights Reserved.

#include "Examples/WSFExampleBuilder.h"

#include "Animation/AnimBlueprint.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNode_Slot.h"
#include "AssetImportTask.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphSchema.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/SkeletalMesh.h"
#include "Factories/AnimBlueprintFactory.h"
#include "Factories/FbxAnimSequenceImportData.h"
#include "Factories/FbxFactory.h"
#include "Factories/FbxImportUI.h"
#include "Factories/FbxSkeletalMeshImportData.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/Material.h"

/**
 * @file WSFExampleHero.cpp
 * @brief 由同一份角色骨架导入外形和动作，创建可预览的六段蒙太奇及带技能插槽的动画蓝图。
 */

namespace WSFExamples
{
	/** 显式选定导入类型和采样率，不沿用工作站上次手工导入的选项。 */
	static UObject* ImportFigure(const FString& Filename, const FString& Path, USkeleton* Skeleton)
	{
		const FString Package = PackageName(Path);
		if (!FPaths::FileExists(Filename) || FPackageName::DoesPackageExist(Package))
		{
			UE_LOG(LogWSFEditor, Error, TEXT("源文件不存在或目标包已存在：%s → %s"), *Filename, *Path);
			return nullptr;
		}

		auto* Factory = NewObject<UFbxFactory>();
		auto* Task = NewObject<UAssetImportTask>();
		Task->bAutomated = true;
		Task->Filename = Filename;
		Factory->SetAssetImportTask(Task);
		Factory->SetDetectImportTypeOnImport(false);
		UFbxImportUI* Options = Factory->ImportUI;
		Options->bAutomatedImportShouldDetectType = false;
		Options->MeshTypeToImport = Skeleton ? FBXIT_Animation : FBXIT_SkeletalMesh;
		Options->OriginalImportType = Options->MeshTypeToImport;
		Options->bImportAsSkeletal = true;
		Options->bOverrideFullName = true;
		Options->bImportMesh = !Skeleton;
		Options->bImportAnimations = Skeleton != nullptr;
		Options->Skeleton = Skeleton;
		Options->bImportMaterials = false;
		Options->bImportTextures = false;
		Options->bCreatePhysicsAsset = false;
		Options->SkeletalMeshImportData->VertexColorImportOption = EVertexColorImportOption::Replace;
		Options->SkeletalMeshImportData->NormalImportMethod = FBXNIM_ImportNormals;
		Options->AnimSequenceImportData->CustomSampleRate = 12;
		Options->AnimSequenceImportData->bUseDefaultSampleRate = false;
		Options->AnimSequenceImportData->AnimationLength = FBXALIT_ExportedTime;
		Options->AnimSequenceImportData->bImportBoneTracks = true;
		bool bCancelled = false;
		UObject* Result = Factory->ImportObject(Skeleton ? UAnimSequence::StaticClass() : USkeletalMesh::StaticClass(),
			CreatePackage(*Package), *FPackageName::GetShortName(Package), RF_Public | RF_Standalone | RF_Transactional,
			Filename, nullptr, bCancelled);
		if (bCancelled || !Result || Result->GetOutermost()->GetName() != Package)
		{
			UE_LOG(LogWSFEditor, Error, TEXT("导入失败或包名不匹配：%s → %s"), *Filename, *GetPathNameSafe(Result));
			return nullptr;
		}
		// 源文件和插件可能一起迁移到不同盘符。相对于资产包记录路径，禁止带入生产副本的绝对路径。
		UAssetImportData* Data = Skeleton ? CastChecked<UAnimSequence>(Result)->AssetImportData.Get()
			: CastChecked<USkeletalMesh>(Result)->GetAssetImportData();
		FString Relative = Filename;
		if (!Data || !FPaths::MakePathRelativeTo(Relative, *FPackageName::LongPackageNameToFilename(Package, TEXT(".uasset"))))
		{
			return nullptr;
		}
		if (Data->SourceData.SourceFiles.IsEmpty())
		{
			Data->Update(Filename);
		}
		Data->SourceData.SourceFiles[0].RelativeFilename = Relative;
		return Result;
	}

	static bool BuildMontage(USkeletalMesh* Mesh, UAnimSequence* Sequence)
	{
		auto* Montage = Create<UAnimMontage>(TEXT("Units/Animations/AM_Hero"));
		if (!Montage || Sequence->GetPlayLength() < 47.0f / 12.0f - 0.001f)
		{
			return false;
		}
		Montage->SetSkeleton(Mesh->GetSkeleton());
		Montage->SetPreviewMesh(Mesh);
		if (Montage->SlotAnimTracks.IsEmpty())
		{
			Montage->AddSlot(TEXT("DefaultSlot"));
		}
		FAnimSegment& Segment = Montage->SlotAnimTracks[0].AnimTrack.AnimSegments.AddDefaulted_GetRef();
		Segment.SetAnimReference(Sequence, true);
		Montage->SetCompositeLength(Sequence->GetPlayLength());

		// 每个动作独立播放，技能结束后交回动画蓝图，禁止自动串到后续受击和倒地段。
		int32 Index = 0;
		for (const FName Name : { FName("Idle"), FName("March"), FName("Charge"), FName("Attack"), FName("Stagger"), FName("Dead") })
		{
			Montage->AddAnimCompositeSection(Name, Index++ * 8.0f / 12.0f);
		}
		for (auto& Section : Montage->CompositeSections)
		{
			Section.NextSectionName = NAME_None;
		}
		Montage->PostEditChange();
		return Montage->GetNumSections() == 6 && Save(Montage);
	}

	/** 只连接姿态引脚，防止编辑器版本新增可见属性后按引脚下标误接。 */
	static UEdGraphPin* Pose(UEdGraphNode* Node, EEdGraphPinDirection Direction)
	{
		for (auto* Pin : Node->Pins)
		{
			if (Pin->Direction == Direction && Pin->PinType.PinSubCategoryObject == FPoseLink::StaticStruct())
			{
				return Pin;
			}
		}
		return nullptr;
	}

	static bool BuildGraph(USkeletalMesh* Mesh, UAnimSequence* Idle)
	{
		const FString Package = PackageName(TEXT("Units/Animations/ABP_Hero"));
		if (FPackageName::DoesPackageExist(Package))
		{
			return false;
		}
		auto* Factory = NewObject<UAnimBlueprintFactory>();
		Factory->ParentClass = UAnimInstance::StaticClass();
		Factory->TargetSkeleton = Mesh->GetSkeleton();
		Factory->PreviewSkeletalMesh = Mesh;
		UFactory* Base = Factory;
		auto* Blueprint = Cast<UAnimBlueprint>(Base->FactoryCreateNew(UAnimBlueprint::StaticClass(),
			CreatePackage(*Package), TEXT("ABP_Hero"), RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
		if (!Blueprint)
		{
			return false;
		}
		TArray<UAnimGraphNode_Root*> Roots;
		FBlueprintEditorUtils::GetAllNodesOfClass(Blueprint, Roots);
		if (Roots.Num() != 1)
		{
			UE_LOG(LogWSFEditor, Error, TEXT("动画图根节点数量异常：%d"), Roots.Num());
			return false;
		}
		auto* Root = Roots[0];
		auto* Graph = Root->GetGraph();
		FGraphNodeCreator<UAnimGraphNode_SequencePlayer> PlayerCreator(*Graph);
		auto* Player = PlayerCreator.CreateNode();
		Player->Node.SetSequence(Idle);
		Player->Node.SetLoopAnimation(true);
		Player->NodePosX = Root->NodePosX - 660;
		Player->NodePosY = Root->NodePosY;
		PlayerCreator.Finalize();

		FGraphNodeCreator<UAnimGraphNode_Slot> SlotCreator(*Graph);
		auto* Slot = SlotCreator.CreateNode();
		Slot->Node.SlotName = TEXT("DefaultSlot");
		Slot->NodePosX = Root->NodePosX - 300;
		Slot->NodePosY = Root->NodePosY;
		SlotCreator.Finalize();

		auto* In = Pose(Slot, EGPD_Input);
		auto* Out = Pose(Slot, EGPD_Output);
		auto* Source = Pose(Player, EGPD_Output);
		auto* End = Pose(Root, EGPD_Input);
		if (!Source || !In || !Out || !End || !Graph->GetSchema()->TryCreateConnection(Source, In)
			|| !Graph->GetSchema()->TryCreateConnection(Out, End))
		{
			UE_LOG(LogWSFEditor, Error, TEXT("无法连接待机、技能插槽和输出姿态"));
			return false;
		}
		FKismetEditorUtilities::CompileBlueprint(Blueprint);
		return Blueprint->GeneratedClass && Blueprint->Status != BS_Error && Save(Blueprint);
	}

	bool BuildHero(const FString& Input)
	{
		const FString Root = Input / TEXT("Figures");
		auto* Mesh = Cast<USkeletalMesh>(ImportFigure(Root / TEXT("Hero.fbx"), TEXT("Units/SK_Hero"), nullptr));
		auto* Paint = Load<UMaterial>(TEXT("Materials/M_Painted"));
		if (!Mesh || !Mesh->GetSkeleton() || !Paint || Mesh->GetMaterials().IsEmpty())
		{
			return false;
		}
		for (auto& Slot : Mesh->GetMaterials())
		{
			Slot.MaterialInterface = Paint;
		}
		auto* Skeleton = Mesh->GetSkeleton();
		Skeleton->SetPreviewMesh(Mesh);
		if (!Save(Skeleton) || !Save(Mesh))
		{
			return false;
		}

		for (const FString Clip : { TEXT("Hero"), TEXT("Idle"), TEXT("March"), TEXT("Charge") })
		{
			auto* Animation = Cast<UAnimSequence>(ImportFigure(Root / (Clip + TEXT(".fbx")),
				TEXT("Units/Animations/A_") + Clip, Skeleton));
			if (!Animation || !Save(Animation))
			{
				return false;
			}
			if ((Clip == TEXT("Hero") && !BuildMontage(Mesh, Animation))
				|| (Clip == TEXT("Idle") && !BuildGraph(Mesh, Animation)))
			{
				return false;
			}
		}
		return true;
	}
}
