// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainService.h"

#include "Determinism/WSFChecksum.h"
#include "Engine/Level.h"
#include "Battle/WSFScenarioAssets.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainDefaults.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainLevel.h"
#include "UObject/ObjectKey.h"

/**
 * 仅在本地编辑器中按需启动。协议进程使用标准输入输出，编辑器通过会话专属队列逐个接单。
 * 主线程完成对象装载、事务、保存。目录和文件名由编辑器生成，不接受外部提供的脚本或可执行命令。
 */
namespace WSFTerrainEditor::Bridge
{
	static FTSTicker::FDelegateHandle Ticker;
	/** 同工程可能同时打开两个编辑器。后进入模式的窗口不能改写第一个窗口的会话入口。 */
	static TUniquePtr<FSystemWideCriticalSection> SessionLock;
	static FString Session;

	/** 与本地适配器的工具声明一致。在读取资产和展开文件路径之前拒绝拼错的字段，
	 * 校验单次和批量操作的字段，避免拼错参数时触发意外的整图导入或手动覆盖。 */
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
			{TEXT("from_template"), false, TEXT("template"), TEXT("")},
			{TEXT("migrate"), false, TEXT(""), TEXT("")},
			{TEXT("describe"), false, TEXT(""), TEXT("")},
			{TEXT("validate"), false, TEXT(""), TEXT("")},
			{TEXT("preview"), false, TEXT(""), TEXT("vegetation")},
			{TEXT("sample"), false, TEXT("x y"), TEXT("")},
			{TEXT("export"), false, TEXT(""), TEXT("manifest height indices mask0 mask1 mask channel minCm maxCm flipX flipY overwrite")},
			{TEXT("resize"), true, TEXT(""), TEXT("width height cellCm")},
			{TEXT("apply_palette"), true, TEXT("palette"), TEXT("")},
			{TEXT("vegetation_setup"), true, TEXT(""), TEXT("seed defaults library")},
			{TEXT("vegetation_clear"), true, TEXT("type"), TEXT("")},
			{TEXT("import"), true, TEXT(""), TEXT("manifest height indices mask0 mask1 mask channel minCm maxCm flipX flipY width heightPixels bake only slots replaceLegacyDetail")},
			{TEXT("sculpt"), true, TEXT("x y radiusCm"), TEXT("strength falloff lower")},
			{TEXT("flatten"), true, TEXT("x y radiusCm targetCm"), TEXT("strength falloff")},
			{TEXT("smooth"), true, TEXT("x y radiusCm"), TEXT("strength falloff")},
			{TEXT("paint"), true, TEXT("x y radiusCm slot"), TEXT("strength falloff erase smooth")},
			{TEXT("override_surface"), true, TEXT("x y radiusCm slot"), TEXT("strength falloff")},
			{TEXT("clear_override"), true, TEXT("x y radiusCm"), TEXT("strength falloff")},
			{TEXT("bake_surfaces"), true, TEXT(""), TEXT("")},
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
				if (Rule.bCanBatch || Op == TEXT("batch") || Op == TEXT("save") || Op == TEXT("undo")
					|| Op == TEXT("create") || Op == TEXT("from_template") || Op == TEXT("migrate"))
				{
					Required.Add(TEXT("revision"));
				}
				else { Optional.Add(TEXT("revision")); }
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

	// 把关卡实例和地形实例编入请求版本。即便两张空图或相同高度场的内容一致，也不能串写。
	// 只在编辑器桥接层使用，不进入地形校验和、存档或战局指纹。
	static FString Scope(ULevel& Level, AWSFTerrainActor* Actor)
	{
		FWSFChecksum Hash;
		Hash.AddStringCaseInsensitive(Session);
		Hash.AddStringCaseInsensitive(Level.GetPathName());
		Hash.AddInt32(GetTypeHash(FObjectKey(&Level)));
		if (Actor)
		{
			Hash.AddStringCaseInsensitive(Actor->GetActorGuid().ToString());
			Hash.AddInt32(GetTypeHash(FObjectKey(Actor)));
			if (Actor->FieldAsset) { Hash.AddInt32(GetTypeHash(FObjectKey(Actor->FieldAsset.Get()))); }
		}
		return FString::Printf(TEXT("%016llx-"), static_cast<unsigned long long>(Hash.Finalize()));
	}

	static bool ReadSize(const TSharedRef<FJsonObject>& Args, FFieldSize& Size, FString& Error)
	{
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
		return Size.Validate(Error);
	}

	static UWSFBattleFieldAsset* LoadTemplate(const FJsonObject& Args, FString& Error)
	{
		FString Name, Package;
		if (!Args.TryGetStringField(TEXT("template"), Name) || !ResolvePackage(Name, Package, Error))
		{
			Error = TEXT("请提供项目内容目录内的地形模板相对路径");
			return nullptr;
		}
		const FString Path = Package + TEXT(".") + FPackageName::GetShortName(Package);
		auto* Source = FindObject<UWSFBattleFieldAsset>(nullptr, *Path);
		if (!Source && FPackageName::DoesPackageExist(Package))
		{
			Source = LoadObject<UWSFBattleFieldAsset>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_NoRedirects);
		}
		if (!IsValid(Source) || !Source->IsAsset() || Source->GetPackage()->GetName() != Package)
		{
			Error = TEXT("找不到指定的战术地形模板");
			return nullptr;
		}
		return Source;
	}

	bool Write(const FString& Filename, const FString& Message)
	{
		const FString Part = Filename + TEXT(".part");
		return FFileHelper::SaveStringToFile(Message, *Part, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			&& IFileManager::Get().Move(*Filename, *Part);
	}

	bool Tick(float)
	{
		if (!GEditor || GEditor->PlayWorld || IsEngineExitRequested() || IsGarbageCollecting() || UE::IsSavingPackage()
			|| GIsTransacting || GEditor->IsTransactionActive() || !IsTerrainMCPEnabled())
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

bool WSFTerrainEditor::DispatchTerrainRequest(const TSharedRef<FJsonObject>& Input, FJsonObject& Result, FString& Error)
{
	using namespace Bridge;
	if (!ValidateTerrainRequest(*Input, Error)) { return false; }
	if (!IsInGameThread() || !IsTerrainMCPEnabled())
	{
		Error = TEXT("请先进入 WSF 地形编辑模式，再调用 describe 获取当前版本");
		return false;
	}
	if (!GEditor || GEditor->PlayWorld || GEditor->IsTransactionActive() || GIsTransacting || IsGarbageCollecting())
	{
		Error = TEXT("请在非 PIE、未进行编辑事务的编辑器中调用");
		return false;
	}
	ULevel* Level = CurrentTerrainLevel();
	auto* Actor = FindLevelTerrain(Level, Error);
	if (!Level || !Error.IsEmpty()) { return false; }
	auto* Asset = Actor ? Actor->FieldAsset.Get() : nullptr;
	const FString Op = Input->GetStringField(TEXT("op"));
	const bool bCreate = Op == TEXT("create") || Op == TEXT("from_template");
	const bool bMigrate = Op == TEXT("migrate");
	const bool bReadOnly = Op == TEXT("describe") || Op == TEXT("sample") || Op == TEXT("validate")
		|| Op == TEXT("preview") || Op == TEXT("export");
	const FString Prefix = Scope(*Level, Actor);
	// 后续路径展开、剥去关卡版本前缀都只改本次副本，避免直接调用者复用请求时读到内部值。
	auto Request = MakeShared<FJsonObject>();
	FJsonObject::Duplicate(Input, Request);
	if (Request->HasField(TEXT("revision")))
	{
		FString Expected;
		if (!Request->TryGetStringField(TEXT("revision"), Expected) || !Expected.RemoveFromStart(Prefix)
			|| (!Asset && !Expected.IsEmpty()))
		{
			Error = TEXT("当前关卡或地形已变化，请重新调用 describe");
			return false;
		}
		Request->SetStringField(TEXT("revision"), Expected);
	}
	if (bCreate)
	{
		if (Asset) { Error = TEXT("当前关卡已有地形，不会覆盖"); return false; }
		if (Op == TEXT("create"))
		{
			FFieldSize Size;
			if (!ReadSize(Request, Size, Error)) { return false; }
			Actor = CreateLevelTerrain(Size, Error);
		}
		else
		{
			auto* Source = LoadTemplate(*Request, Error);
			if (!Source) { return false; }
			if (Level != CurrentTerrainLevel()) { Error = TEXT("加载模板时关卡已切换"); return false; }
			Actor = ImportLevelTerrain(*Source, Error);
		}
		if (!Actor) { return false; }
		Asset = Actor->FieldAsset;
		Request->RemoveField(TEXT("revision"));
	}
	else if (!Asset && Op != TEXT("describe"))
	{
		Error = TEXT("当前关卡还没有地形，请先调用 describe 再创建");
		return false;
	}
	else if (bMigrate)
	{
		// 与面板共用迁移前提。版本和基础地形必须有效，已失效的植被层原样迁入关卡供修复。
		if (!ExecuteTerrainCommand(*Asset, TEXT("describe"), Request, Error) || !MigrateLevelTerrain(*Actor, Error)) { return false; }
		Asset = Actor->FieldAsset;
		Request->RemoveField(TEXT("revision"));
	}
	else if (!bReadOnly && !CanEditLevelTerrain(Actor, Error)) { return false; }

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
	const FString Command = bCreate || bMigrate ? TEXT("describe") : (Op == TEXT("save") ? TEXT("validate") : Op);
	if (Asset && !ExecuteTerrainCommand(*Asset, Command, Request, Error, &Result)) { return false; }
	if (Op == TEXT("save") && !SaveTerrainLevel(Error, false)) { return false; }

	FString Revision;
	Result.TryGetStringField(TEXT("revision"), Revision);
	Result.SetStringField(TEXT("revision"), Scope(*Level, Actor) + Revision);
	Result.SetStringField(TEXT("level"), Level->GetPackage()->GetName());
	Result.SetStringField(TEXT("actor"), Actor ? Actor->GetPathName() : FString());
	Result.SetStringField(TEXT("state"), !Actor ? TEXT("empty") : !Asset ? TEXT("uninitialized")
		: Actor->OwnsField() ? TEXT("owned") : TEXT("legacy"));
	Result.SetBoolField(TEXT("dirty"), IsTerrainLevelDirty(*Level));
	Result.SetStringField(TEXT("exchange"), ExchangeDir());
	// 只通知当前关卡的一次完整提交。读操作、保存和失败的草稿不切换视口。
	if (!bReadOnly && Op != TEXT("save")) { OnMCPFieldEdited().Broadcast(Asset); }
	return true;
}

void WSFTerrainEditor::StartTerrainMCP()
{
	using namespace Bridge;
	if (Ticker.IsValid() || !GEditor || GEditor->PlayWorld || IsRunningCommandlet() || IsEngineExitRequested()
		|| !GLevelEditorModeTools().IsModeActive(UWSFTerrainEdMode::ModeId)) { return; }
	const FString LockName = FString::Printf(TEXT("WSFTerrainMCP_%08x"), GetTypeHash(ControlDir()));
	auto Lock = MakeUnique<FSystemWideCriticalSection>(LockName);
	if (!Lock->IsValid()) { return; }
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	if (!IFileManager::Get().MakeDirectory(*(ControlDir() / Id), true)
		|| !IFileManager::Get().MakeDirectory(*ExchangeDir(), true) || !Write(ControlDir() / TEXT("active"), Id))
	{
		IFileManager::Get().DeleteDirectory(*(ControlDir() / Id), false, false);
		return;
	}
	Session = Id;
	SessionLock = MoveTemp(Lock);
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Bridge::Tick), .1f);
}

void WSFTerrainEditor::StopTerrainMCP()
{
	using namespace Bridge;
	if (!Ticker.IsValid()) { return; }
	FTSTicker::RemoveTicker(Ticker);
	Ticker.Reset();
	const FString Active = ControlDir() / TEXT("active");
	FString Current;
	if (FFileHelper::LoadFileToString(Current, *Active) && Current == Session)
	{
		IFileManager::Get().Delete(*Active);
	}
	// 仅尝试回收空目录。客户端可能正在读取已完成的响应，不删除其他文件。
	IFileManager::Get().DeleteDirectory(*(ControlDir() / Session), false, false);
	Session.Reset();
	SessionLock.Reset();
}

bool WSFTerrainEditor::IsTerrainMCPEnabled()
{
	return Bridge::Ticker.IsValid() && GEditor && !GEditor->PlayWorld && !IsEngineExitRequested()
		&& GLevelEditorModeTools().IsModeActive(UWSFTerrainEdMode::ModeId);
}
