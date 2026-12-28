// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Determinism/WSFFloatDeterminism.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Misc/AutomationTest.h"
#include "NativeGameplayTags.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Weather/WSFWeatherSystem.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFEnvironmentTagTests
{
	// 原生后代刻意使用与父级冲突的叶名。旧表与未知标签使用独立命名空间，测试不依赖宿主注册表。
	UE_DEFINE_GAMEPLAY_TAG_STATIC(FireChild, "WSF.Element.Fire.WSFTest.Oil");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(IceChild, "WSF.Element.FreezeIce.WSFTest.Fire");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(FogChild, "WSF.Weather.DenseFog.WSFTest.Rain");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacyOil, "WSFTest.Surface.Oil");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacyFlame, "WSFTest.Surface.Flame");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacySmoke, "WSFTest.Surface.DenseSmoke");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacyMud, "WSFTest.Surface.MudBog");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacyRain, "WSFTest.Weather.HeavyRain");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacySnow, "WSFTest.Weather.FreezingSnow");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacyWind, "WSFTest.Weather.Wind");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacyClear, "WSFTest.Weather.Clear");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacyMist, "WSFTest.Weather.Mist");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Soil, "WSFTest.Surface.Soil");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(FireParent, "WSFTest.Fire.Resistant");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Sandstorm, "WSFTest.Weather.Sandstorm");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(RainParent, "WSFTest.Rain.Local");

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnvironmentTagResolution, "WarSim.M2.Environment.TagResolution",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FEnvironmentTagResolution::RunTest(const FString&)
	{
		auto CheckElement = [this](FGameplayTag Tag, EWSFBuiltinElementType Expected)
		{
			TestEqual(Tag.ToString(), FWSFElementalSurfaceSolver::ResolveElementTagToIndex(Tag), static_cast<uint8>(Expected));
		};
		CheckElement(FireChild, EWSFBuiltinElementType::Fire);
		CheckElement(IceChild, EWSFBuiltinElementType::None);
		CheckElement(LegacyOil, EWSFBuiltinElementType::FlammableOil);
		CheckElement(LegacyFlame, EWSFBuiltinElementType::Fire);
		CheckElement(LegacySmoke, EWSFBuiltinElementType::DenseSmoke);
		CheckElement(LegacyMud, EWSFBuiltinElementType::MudBog);
		CheckElement(Soil, EWSFBuiltinElementType::None);
		CheckElement(FireParent, EWSFBuiltinElementType::None);

		auto CheckWeather = [this](FGameplayTag Tag, FGameplayTag ExpectedNative)
		{
			FWSFBattleEnvironmentState Actual;
			Actual.AmbientWetness = 0.3f;
			Actual.AmbientColdness = 0.4f;
			Actual.WindDirection = FVector2f::ZeroVector;
			Actual.GlobalVisionMultiplier = 0.9f;
			auto Expected = Actual;
			// 未识别的天气只更新原始标签。其余效果应与直接应用对应原生天气一致。
			if (ExpectedNative.IsValid())
			{
				FWSFWeatherSystem::ApplyWeatherTagTransition(Expected, ExpectedNative);
			}
			FWSFWeatherSystem::ApplyWeatherTagTransition(Actual, Tag);
			const FString Name = Tag.ToString();
			TestTrue(Name + TEXT("保留原始标签"), Actual.WeatherTag == Tag);
			TestEqual(Name + TEXT("湿度"), Actual.AmbientWetness, Expected.AmbientWetness);
			TestEqual(Name + TEXT("严寒度"), Actual.AmbientColdness, Expected.AmbientColdness);
			TestEqual(Name + TEXT("视距"), Actual.GlobalVisionMultiplier, Expected.GlobalVisionMultiplier);
			TestEqual(Name + TEXT("风力"), Actual.WindStrength, Expected.WindStrength);
			TestTrue(Name + TEXT("风向"), Actual.WindDirection == Expected.WindDirection);
		};
		CheckWeather(FogChild, WSFTags::Weather::DenseFog);
		CheckWeather(LegacyRain, WSFTags::Weather::HeavyRain);
		CheckWeather(LegacySnow, WSFTags::Weather::FreezingSnow);
		CheckWeather(LegacyWind, WSFTags::Weather::EastGale);
		CheckWeather(LegacyClear, WSFTags::Weather::Clear);
		CheckWeather(LegacyMist, WSFTags::Weather::DenseFog);
		CheckWeather(Sandstorm, {});
		CheckWeather(RainParent, {});
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif
