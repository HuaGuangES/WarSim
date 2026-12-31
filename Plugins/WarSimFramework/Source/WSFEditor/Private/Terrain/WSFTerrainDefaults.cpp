// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainDefaults.h"

#include "Battle/WSFScenarioAssets.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainLibrary.h"
#include "Terrain/WSFTerrainProfile.h"

bool WSFTerrainEditor::FFieldSize::Validate(FString& Error) const
{
	Error.Reset();
	if (Width < 1 || Height < 1 || !FMath::IsFinite(CellSize) || CellSize < 1.f)
	{
		Error = TEXT("宽和高至少为 1 格，格长至少为 1 cm。");
		return false;
	}
	if (!AWSFDynamicBattleTerrainActor::CanPreviewGrid(Width, Height))
	{
		Error = TEXT("基础网格超过 300 万个三角形的预览上限，请减少格数。");
		return false;
	}
	if (double(FMath::Max(Width, Height)) * CellSize > WORLD_MAX)
	{
		Error = TEXT("场地跨度超出世界范围，请减小格长或格数。");
		return false;
	}
	return true;
}

namespace WSFTerrainEditor
{
	/** 工厂、面板和 MCP 共用一份地表默认值。每个新资产持有自己的配置，互不引用。 */
	static void CreateDefaultSurfaces(UObject& Owner, TFunctionRef<void(UWSFTerrainProfile*, const FLinearColor&)> Append)
	{
		auto Add = [&](FName Name, const TCHAR* Label, FGameplayTag Tag, const FLinearColor& Color)
		{
			auto* Profile = NewObject<UWSFTerrainProfile>(&Owner, Name, RF_Transactional);
			Profile->DisplayName = FText::FromString(Label);
			Profile->TerrainTag = Tag;
			Append(Profile, Color);
		};
		Add(TEXT("Plain"), TEXT("草地"), WSFTags::Terrain::Plain, FLinearColor(.22f, .38f, .13f));
		Add(TEXT("Forest"), TEXT("林地"), WSFTags::Terrain::Forest, FLinearColor(.038f, .145f, .080f));
		Add(TEXT("HighPlateau"), TEXT("岩地"), WSFTags::Terrain::HighPlateau, FLinearColor(.46f, .35f, .24f));
	}

	void InitializeDefaultPalette(UWSFTerrainPalette& Library)
	{
		CreateDefaultSurfaces(Library, [&](UWSFTerrainProfile* Profile, const FLinearColor& Color)
		{
			// 绑定时场地包会缓存配置引用，库内的子对象必须允许被其他包引用。
			Profile->SetFlags(RF_Public);
			const FName Id = DefaultSurfaceId(Library.Entries.Num());
			auto& Entry = Library.Entries.AddDefaulted_GetRef();
			Entry.Id = Id;
			Entry.Profile = Profile;
			Entry.Color = Color;
		});
	}
}

bool WSFTerrainEditor::InitializeFlatField(UWSFBattleFieldAsset& Asset, const FFieldSize& Size)
{
	FString Error;
	if (!Asset.Field.Cells.IsEmpty() || !Asset.Palette.IsEmpty() || !Size.Validate(Error))
	{
		return false;
	}
	CreateDefaultSurfaces(Asset, [&](UWSFTerrainProfile* Profile, const FLinearColor& Color)
	{
		Asset.Palette.Add(Profile);
		Asset.PaletteColors.Add(Color);
	});
	const FVector2f Origin = FVector2f(-.5f * Size.Width, -.5f * Size.Height) * Size.CellSize;
	Asset.Field.Initialize(Size.Width, Size.Height, Size.CellSize, Origin);
	Asset.MarkPackageDirty();
	return true;
}
