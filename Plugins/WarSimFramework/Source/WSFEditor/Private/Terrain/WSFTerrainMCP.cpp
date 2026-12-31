// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainService.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Battle/WSFScenarioAssets.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "UObject/SavePackage.h"

/**
 * 仅在本地编辑器中按需启动。协议进程使用标准输入输出，编辑器通过会话专属队列逐个接单。
 * 主线程完成对象装载、事务、保存。目录和文件名由编辑器生成，不接受外部提供的脚本或可执行命令。
 */
namespace WSFTerrainEditor::Bridge
{
	static FTSTicker::FDelegateHandle Ticker;
	static FString Session;

	/** 与本地适配器的工具声明一致。在读取资产和展开文件路径之前拒绝拼错的字段，
	 * 避免外部请求遗漏 weights、only 等参数时意外改成逻辑涂绘或整图导入。 */
	struct FRequestFields
	{
		const TCHAR* Op;
		bool bCanBatch;
		const TCHAR* Required;
		const TCHAR* Optional;
	};

	static bool CheckFields(const FJsonObject& Request, bool bStep, FString& Error)
	{
		static const FRequestFields Rules[] = {
			{TEXT("create"), false, TEXT(""), TEXT("width height cellCm")},
			{TEXT("describe"), false, TEXT(""), TEXT("")},
			{TEXT("validate"), false, TEXT(""), TEXT("")},
			{TEXT("preview"), false, TEXT(""), TEXT("vegetation")},
			{TEXT("sample"), false, TEXT("x y"), TEXT("")},
			{TEXT("export"), false, TEXT(""), TEXT("manifest height indices mask0 mask1 mask channel minCm maxCm flipX flipY overwrite")},
			{TEXT("resize"), true, TEXT(""), TEXT("width height cellCm")},
			{TEXT("apply_palette"), true, TEXT("palette"), TEXT("")},
			{TEXT("vegetation_setup"), true, TEXT(""), TEXT("seed defaults library")},
			{TEXT("vegetation_clear"), true, TEXT("type"), TEXT("")},
			{TEXT("render"), true, TEXT(""), TEXT("bChunked renderScale detailLimitCm lodDistanceCm")},
			{TEXT("import"), true, TEXT(""), TEXT("manifest height indices mask0 mask1 mask channel minCm maxCm flipX flipY width heightPixels bake only slots")},
			{TEXT("sculpt"), true, TEXT("x y radiusCm"), TEXT("strength falloff lower")},
			{TEXT("flatten"), true, TEXT("x y radiusCm targetCm"), TEXT("strength falloff")},
			{TEXT("smooth"), true, TEXT("x y radiusCm"), TEXT("strength falloff")},
			{TEXT("paint"), true, TEXT("x y radiusCm slot"), TEXT("strength falloff weights erase smooth")},
			{TEXT("vegetation"), true, TEXT("x y radiusCm type"), TEXT("strength falloff density erase smooth")},
			{TEXT("batch"), false, TEXT("steps"), TEXT("")},
			{TEXT("undo"), false, TEXT(""), TEXT("")},
			{TEXT("save"), false, TEXT(""), TEXT("")}
		};
		FString Op;
		if (!Request.HasTypedField<EJson::String>(TEXT("op")) || !Request.TryGetStringField(TEXT("op"), Op))
		{
			Error = TEXT("需要操作名 op");
			return false;
		}
		for (const auto& Rule : Rules)
		{
			if (!Op.Equals(Rule.Op, ESearchCase::CaseSensitive) || (bStep && !Rule.bCanBatch)) { continue; }
			TArray<FString> Required, Optional;
			FString(Rule.Required).ParseIntoArrayWS(Required);
			FString(Rule.Optional).ParseIntoArrayWS(Optional);
			if (!bStep)
			{
				Required.Add(TEXT("asset"));
				if (Rule.bCanBatch || Op == TEXT("batch") || Op == TEXT("save") || Op == TEXT("undo"))
				{
					Required.Add(TEXT("revision"));
				}
				else if (Op != TEXT("create")) { Optional.Add(TEXT("revision")); }
			}
			for (const auto& Key : Required)
			{
				if (!Request.HasField(Key)) { Error = Op + TEXT(" 缺少字段 ") + Key; return false; }
			}
			for (const auto& Pair : Request.Values)
			{
				const FString FieldName = FString::ConstructFromPtrSize(*Pair.Key, Pair.Key.Len());
				if (FieldName != TEXT("op") && !Required.Contains(FieldName) && !Optional.Contains(FieldName))
				{
					Error = Op + TEXT(" 包含未知字段 ") + FieldName;
					return false;
				}
			}
			return true;
		}
		Error = TEXT("不支持该操作 ") + Op;
		return false;
	}

	FString ControlDir()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("WSFTerrainMCP"));
	}

	FString ExchangeDir()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("WSFTerrain"));
	}

	/** 只解析项目 Content 下的无后缀相对包名。拒绝重定向文件、设备名和目录跨越。 */
	bool ResolvePackage(const FString& Relative, FString& Package, FString& Error)
	{
		Error = TEXT("请使用项目 Content 下的无扩展名相对路径，例如 Terrain/Trial");
		if (Relative.IsEmpty() || Relative.Len() > 200 || Relative.StartsWith(TEXT("/")) || Relative.EndsWith(TEXT("/"))
			|| Relative.Contains(TEXT("//")) || Relative.Contains(TEXT("\\")) || Relative.Contains(TEXT(":"))
			|| Relative.Contains(TEXT(".")) || !FPaths::ValidatePath(Relative))
		{
			return false;
		}
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir());
		const FString File = Root / Relative + FPackageName::GetAssetPackageExtension();
		if (!FPaths::IsUnderDirectory(File, Root) || !FPackageName::TryConvertFilenameToLongPackageName(File, Package)
			|| !FPackageName::IsValidLongPackageName(Package))
		{
			return false;
		}
		for (FString Item = File; Item.Len() > Root.Len(); Item = FPaths::GetPath(Item))
		{
			if (FPlatformFileManager::Get().GetPlatformFile().IsSymlink(*Item) == ESymlinkResult::Symlink)
			{
				return false;
			}
		}
		Error.Reset();
		return true;
	}

	bool Prepare(const FString& Op, const TSharedRef<FJsonObject>& Args, FString& Error)
	{
		if (Op == TEXT("vegetation_setup") && Args->HasField(TEXT("library")))
		{
			FString Name, Package;
			if (!Args->TryGetStringField(TEXT("library"), Name) || !ResolvePackage(Name, Package, Error))
			{
				Error = TEXT("需要项目内容目录内的植被库相对路径");
				return false;
			}
			Args->SetStringField(TEXT("library"), Package + TEXT(".") + FPackageName::GetShortName(Package));
		}
		if (Op == TEXT("apply_palette"))
		{
			FString Name, Package;
			if (!Args->TryGetStringField(TEXT("palette"), Name) || !ResolvePackage(Name, Package, Error))
			{
				Error = TEXT("需要项目内容目录内的共享地表库路径");
				return false;
			}
			Args->SetStringField(TEXT("palette"), Package + TEXT(".") + FPackageName::GetShortName(Package));
		}
		if (Op == TEXT("import") || Op == TEXT("export"))
		{
			const FString Root = ExchangeDir();
			Args->SetStringField(TEXT("allowedRoot"), Root);
			for (const TCHAR* Key : { TEXT("manifest"), TEXT("height"), TEXT("indices"), TEXT("mask"), TEXT("mask0"), TEXT("mask1") })
			{
				FString File;
				if (Args->TryGetStringField(Key, File) && FPaths::IsRelative(File))
				{
					Args->SetStringField(Key, Root / File);
				}
			}
		}
		return true;
	}

	bool Create(const FString& Package, const TSharedRef<FJsonObject>& Args, UWSFBattleFieldAsset*& Out, FString& Error)
	{
		if (FindPackage(nullptr, *Package) || FPackageName::DoesPackageExist(Package))
		{
			Error = TEXT("该名称已被占用，不会覆盖已有包");
			return false;
		}
		FFieldSize Size;
		double Width = Size.Width, Height = Size.Height;
		auto OptionalNumber = [&Args](const TCHAR* Key, auto& Value)
		{
			return !Args->HasField(Key) || (Args->HasTypedField<EJson::Number>(Key) && Args->TryGetNumberField(Key, Value));
		};
		if (!OptionalNumber(TEXT("width"), Width) || !OptionalNumber(TEXT("height"), Height)
			|| !OptionalNumber(TEXT("cellCm"), Size.CellSize)
			|| !(Width >= 1 && Width <= MAX_int32 && Height >= 1 && Height <= MAX_int32)
			|| Width != int32(Width) || Height != int32(Height))
		{
			Error = TEXT("请输入有效宽、高和格长");
			return false;
		}
		Size.Width = int32(Width);
		Size.Height = int32(Height);
		if (!Size.Validate(Error)) { return false; }
		UPackage* Outer = CreatePackage(*Package);
		if (!Outer) { Error = TEXT("创建场地包失败"); return false; }
		Out = NewObject<UWSFBattleFieldAsset>(Outer, FName(*FPackageName::GetShortName(Package)), RF_Public | RF_Standalone | RF_Transactional);
		if (!InitializeFlatField(*Out, Size)) { Error = TEXT("初始化场地失败"); return false; }
		FAssetRegistryModule::AssetCreated(Out);
		return true;
	}

	bool Write(const FString& Filename, const FString& Message)
	{
		const FString Part = Filename + TEXT(".part");
		return FFileHelper::SaveStringToFile(Message, *Part, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			&& IFileManager::Get().Move(*Filename, *Part);
	}

	bool Tick(float)
	{
		if (!GEditor || IsGarbageCollecting() || UE::IsSavingPackage() || GIsTransacting || GEditor->IsTransactionActive())
		{
			return true;
		}
		// 每次只执行一份完整请求。先领取再处理，崩溃重启后不会重放旧会话命令。
		const FString Dir = ControlDir() / Session;
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(Dir / TEXT("*.request")), true, false);
		Files.Sort();
		for (const FString& File : Files)
		{
			const FString Id = FPaths::GetBaseFilename(File);
			FGuid Parsed;
			if (!FGuid::ParseExact(Id, EGuidFormats::Digits, Parsed)) { continue; }
			const FString Path = Dir / File;
			const FString Claimed = Path + TEXT(".busy");
			if (!IFileManager::Get().Move(*Claimed, *Path, false)) { continue; }
			FString Text;
			TSharedPtr<FJsonObject> Request;
			auto Response = MakeShared<FJsonObject>();
			FString Error = TEXT("请求 JSON 无效或超过 1 MiB");
			const bool bOk = IFileManager::Get().FileSize(*Claimed) <= 1024 * 1024
				&& FFileHelper::LoadFileToString(Text, *Claimed)
				&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Request) && Request
				&& DispatchTerrainRequest(Request.ToSharedRef(), *Response, Error);
			Response->SetBoolField(TEXT("ok"), bOk);
			if (!bOk) { Response->SetStringField(TEXT("error"), Error); }
			FString Reply;
			FJsonSerializer::Serialize(Response, TJsonWriterFactory<>::Create(&Reply));
			Write(Dir / (Id + TEXT(".response")), Reply);
			IFileManager::Get().Delete(*Claimed);
			break;
		}
		return true;
	}
}

WSFTerrainEditor::FOnMCPFieldEdited& WSFTerrainEditor::OnMCPFieldEdited()
{
	static FOnMCPFieldEdited Edited;
	return Edited;
}

bool WSFTerrainEditor::ValidateTerrainRequest(const FJsonObject& Request, FString& Error)
{
	Error.Reset();
	if (!Bridge::CheckFields(Request, false, Error)) { return false; }
	if (Request.GetStringField(TEXT("op")) != TEXT("batch")) { return true; }
	const TArray<TSharedPtr<FJsonValue>>* Steps = nullptr;
	if (!Request.TryGetArrayField(TEXT("steps"), Steps) || Steps->IsEmpty() || Steps->Num() > 128)
	{
		Error = TEXT("批量编辑需要 1～128 个 steps");
		return false;
	}
	for (int32 Index = 0; Index < Steps->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* Step = nullptr;
		if (!(*Steps)[Index]->TryGetObject(Step) || !Bridge::CheckFields(**Step, true, Error))
		{
			Error = FString::Printf(TEXT("第 %d 步无效，整批取消。%s"), Index + 1, *Error);
			return false;
		}
	}
	return true;
}

bool WSFTerrainEditor::DispatchTerrainRequest(const TSharedRef<FJsonObject>& Request, FJsonObject& Result, FString& Error)
{
	using namespace Bridge;
	if (!ValidateTerrainRequest(*Request, Error)) { return false; }
	FString Op, Name, Package;
	if (!GEditor || !IsInGameThread() || GEditor->PlayWorld || GEditor->IsTransactionActive()
		|| !Request->TryGetStringField(TEXT("op"), Op) || !Request->TryGetStringField(TEXT("asset"), Name))
	{
		Error = TEXT("请在非 PIE 的编辑器中提供 op 和 asset");
		return false;
	}
	if (!ResolvePackage(Name, Package, Error)) { return false; }
	UWSFBattleFieldAsset* Asset = nullptr;
	// 创建后借用 describe 生成响应，保留原始意图以区分主动创建和后台查询。
	const bool bCreate = Op == TEXT("create");
	if (bCreate)
	{
		if (!Create(Package, Request, Asset, Error)) { return false; }
		Op = TEXT("describe");
	}
	else
	{
		// 限制操作对象为指定资产本身。不能沿重定向器继续写入另一张地图。
		const FString ObjectPath = Package + TEXT(".") + FPackageName::GetShortName(Package);
		Asset = FindObject<UWSFBattleFieldAsset>(nullptr, *ObjectPath);
		if (!Asset && FPackageName::DoesPackageExist(Package))
		{
			Asset = LoadObject<UWSFBattleFieldAsset>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_NoRedirects);
		}
		if (!Asset || Asset->GetPackage()->GetName() != Package)
		{
			Error = TEXT("场地不存在、资产类型不符或已经移动");
			return false;
		}
	}
	const bool bReadOnly = Op == TEXT("describe") || Op == TEXT("sample") || Op == TEXT("validate")
		|| Op == TEXT("preview") || Op == TEXT("export");
	if (!Prepare(Op, Request, Error)) { return false; }
	if (Op == TEXT("batch"))
	{
		const TArray<TSharedPtr<FJsonValue>>* Steps = nullptr;
		if (!Request->TryGetArrayField(TEXT("steps"), Steps)) { Error = TEXT("缺少 steps"); return false; }
		for (const auto& Value : *Steps)
		{
			const TSharedPtr<FJsonObject>* Step = nullptr;
			FString Action;
			if (!Value->TryGetObject(Step) || !(*Step)->TryGetStringField(TEXT("op"), Action))
			{
				Error = TEXT("每步均需提供 op");
				return false;
			}
			if (!Prepare(Action, Step->ToSharedRef(), Error)) { return false; }
		}
	}
	if (!ExecuteTerrainCommand(*Asset, Op == TEXT("save") ? FString(TEXT("validate")) : Op, Request, Error, &Result))
	{
		return false;
	}
	if (Op == TEXT("save"))
	{
		const FString File = FPackageName::LongPackageNameToFilename(Package, FPackageName::GetAssetPackageExtension());
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		if (!UPackage::SavePackage(Asset->GetPackage(), Asset, *File, SaveArgs))
		{
			Error = TEXT("无法保存场地包，请在编辑器检查只读状态和关联对象");
			return false;
		}
		Result.SetBoolField(TEXT("dirty"), Asset->GetPackage()->IsDirty());
	}
	Result.SetStringField(TEXT("asset"), Name);
	Result.SetStringField(TEXT("exchange"), ExchangeDir());
	// 只发布最终提交的资产。批量命令共享一笔事务，失败的草稿和中间步骤均不能切换视口。
	if (bCreate || (!bReadOnly && Op != TEXT("save")))
	{
		OnMCPFieldEdited().Broadcast(Asset);
	}
	return true;
}

void WSFTerrainEditor::SetTerrainMCPEnabled(bool bEnabled)
{
	using namespace Bridge;
	if (bEnabled == Ticker.IsValid()) { return; }
	const FString Active = ControlDir() / TEXT("active");
	if (bEnabled)
	{
		Session = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (IFileManager::Get().MakeDirectory(*(ControlDir() / Session), true)
			&& IFileManager::Get().MakeDirectory(*ExchangeDir(), true) && Write(Active, Session))
		{
			Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Bridge::Tick), .1f);
		}
	}
	else
	{
		FTSTicker::RemoveTicker(Ticker);
		Ticker.Reset();
		FString Current;
		if (FFileHelper::LoadFileToString(Current, *Active) && Current == Session)
		{
			IFileManager::Get().Delete(*Active);
		}
		IFileManager::Get().DeleteDirectory(*(ControlDir() / Session), false, false);
		Session.Reset();
	}
}

bool WSFTerrainEditor::IsTerrainMCPEnabled()
{
	return Bridge::Ticker.IsValid();
}

void WSFTerrainEditor::RegisterTerrainMCP()
{
	if (!IsRunningCommandlet() && FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainMCP")))
	{
		SetTerrainMCPEnabled(true);
	}
}

void WSFTerrainEditor::UnregisterTerrainMCP()
{
	SetTerrainMCPEnabled(false);
}
