// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "RHIResourceUtils.h"
#include "ShaderParameterStruct.h"
#include "Terrain/WSFTerrainGPU.h"
#include "Terrain/WSFTerrainRenderData.h"
#include "Terrain/WSFTerrainVertexFactory.h"

/** 只让测试调用顶点工厂使用的同一份地形采样代码，正式绘制和贴地均不依赖回读。 */
class FWSFTerrainSurfaceTestCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FWSFTerrainSurfaceTestCS);
	SHADER_USE_PARAMETER_STRUCT(FWSFTerrainSurfaceTestCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FWSFTerrainVFParameters, WSFGridVF)
		SHADER_PARAMETER(uint32, TestCount)
		SHADER_PARAMETER(float, TestGameTime)
		SHADER_PARAMETER_SRV(StructuredBuffer<float4>, TestVertices)
		SHADER_PARAMETER_UAV(RWBuffer<float>, TestSurface)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};

IMPLEMENT_GLOBAL_SHADER(FWSFTerrainSurfaceTestCS, "/Plugin/WarSimFramework/Private/WSFTerrainSurfaceTest.usf",
	"ReadSurfaceCS", SF_Compute);

namespace WSFTerrainShaderTests
{
	struct FSurface
	{
		FVector3f Position;
		FVector3f Normal;
		FVector2f UV;
		FVector4f Color;
		FVector4f Target;
		FVector4f Previous;
		FVector4f Blend;
	};
	static_assert(sizeof(FSurface) == sizeof(float) * 24);

	static void QueueReadback(const FWSFTerrainRenderPacket& Packet, const TArray<FVector4f>& Vertices, TArray<FSurface>& Result,
		float GameTime = 0.f)
	{
		ENQUEUE_RENDER_COMMAND(WSFReadbackTerrainSurface)(
			[Packet, Vertices, &Result, GameTime](FRHICommandListImmediate& Cmd)
		{
			const FBufferRHIRef Input = UE::RHIResourceUtils::CreateBufferFromArray<FVector4f>(
				Cmd, TEXT("WSFTest.TerrainTicks"), BUF_Static | BUF_StructuredBuffer | BUF_ShaderResource,
				ERHIAccess::SRVMask, TConstArrayView<FVector4f>(Vertices));
			const auto SRV = Cmd.CreateShaderResourceView(Input, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Input));
			const uint32 Bytes = Vertices.Num() * sizeof(FSurface);
			const auto Desc = FRHIBufferCreateDesc::CreateVertex(TEXT("WSFTest.TerrainSurface"), Bytes)
				.AddUsage(BUF_Static | BUF_UnorderedAccess | BUF_SourceCopy)
				.SetInitialState(ERHIAccess::UAVCompute);
			const FBufferRHIRef Output = Cmd.CreateBuffer(Desc);
			const auto UAV = Cmd.CreateUnorderedAccessView(Output,
				FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_FLOAT));

			FWSFTerrainVFParameters Uniform;
			WSFTerrainGPU::Bind(Packet, Uniform);
			const auto Tile = TUniformBufferRef<FWSFTerrainVFParameters>::CreateUniformBufferImmediate(Uniform, UniformBuffer_SingleDraw);
			FWSFTerrainSurfaceTestCS::FParameters Parameters;
			Parameters.WSFGridVF = Tile;
			Parameters.TestCount = Vertices.Num();
			Parameters.TestGameTime = GameTime;
			Parameters.TestVertices = SRV;
			Parameters.TestSurface = UAV;
			const TShaderMapRef<FWSFTerrainSurfaceTestCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
			FComputeShaderUtils::Dispatch(Cmd, Shader, Parameters, FComputeShaderUtils::GetGroupCount(Vertices.Num(), 64));
			Cmd.Transition(FRHITransitionInfo(Output, ERHIAccess::UAVCompute, ERHIAccess::CopySrc));

			FRHIGPUBufferReadback Readback(TEXT("WSFTerrainSurfaceTest"));
			Readback.EnqueueCopy(Cmd, Output, Bytes);
			Cmd.SubmitAndBlockUntilGPUIdle();
			if (const void* Data = Readback.Lock(Bytes))
			{
				Result.SetNumUninitialized(Vertices.Num());
				FMemory::Memcpy(Result.GetData(), Data, Bytes);
				Readback.Unlock();
			}
		});
	}

	/** 非平坦地床含交叉项，可区分父格三角形插值、直接双线性采样和没有过渡的实现。 */
	static bool CheckMorph(FAutomationTestBase& Test)
	{
		FWSFTerrainRenderPacket Packet;
		Packet.Cells = FIntPoint(10, 9);
		Packet.Start = FIntPoint(1, 1);
		Packet.Origin = FVector2f(-100.f, 20.f);
		Packet.CellSize = 50.f;
		Packet.Morph = .5f;
		Packet.EdgeMorph = FVector4f(.25f, .75f, .5f, 1.f);
		auto Grid = MakeShared<FWSFTerrainGrid, ESPMode::ThreadSafe>();
		Grid->Size = FIntPoint(8, 8);
		Grid->Level = 2;
		Grid->Mask = 15;
		Packet.Grid = Grid;
		Packet.Height = WSFTerrainGPU::Create(Packet.Cells, false, FIntPoint::ZeroValue, 0.f);
		if (!Test.TestTrue(TEXT("创建非方形格心纹理"), Packet.Height.IsValid())) { return false; }

		TArray<float> Heights;
		for (int32 Y = 0; Y < Packet.Cells.Y; ++Y)
		{
			for (int32 X = 0; X < Packet.Cells.X; ++X)
			{
				Heights.Add(float(4 * X * X - 8 * Y * Y + 12 * X * Y + 10 * X - 20 * Y + 5));
			}
		}
		TArray<FColor> Colors;
		Colors.Init(FColor::Blue, Heights.Num());
		Colors[22] = FColor::Red;
		Colors[18] = FColor(128, 64, 32, 255);
		const FIntRect Full(FIntPoint::ZeroValue, Packet.Cells);
		WSFTerrainGPU::Upload(Packet.Height, Full, MoveTemp(Heights), {});
		WSFTerrainGPU::UploadColors(Packet.Height, Full, MoveTemp(Colors));

		// 内部、四个细边补点、西南双边扇心、右上角。扇心取较小共边系数 0.25。
		const TArray<FVector4f> Ticks = {
			FVector4f(4, 4, 0, 0), FVector4f(0, 2, 0, 0), FVector4f(16, 2, 0, 0), FVector4f(2, 0, 0, 0),
			FVector4f(2, 16, 0, 0), FVector4f(0, 0, 1, 0), FVector4f(16, 16, 0, 0)
		};
		TArray<FSurface> Before, After, Adjacent, Boundary;
		QueueReadback(Packet, Ticks, Before);
		const FIntRect One(2, 2, 3, 3);
		WSFTerrainGPU::Upload(Packet.Height, One, {97.f}, {});
		WSFTerrainGPU::UploadColors(Packet.Height, One, {FColor::Green});
		QueueReadback(Packet, Ticks, After);

		// 粗侧东边的补点，在最右侧窄块恰好是西边普通点。两块使用不同档位和局部刻度。
		FWSFTerrainRenderPacket Fine = Packet;
		auto FineGrid = MakeShared<FWSFTerrainGrid, ESPMode::ThreadSafe>();
		FineGrid->Size = FIntPoint(2, 8);
		FineGrid->Level = 1;
		Fine.Grid = FineGrid;
		Fine.Start.X = 9;
		Fine.EdgeMorph.X = Packet.EdgeMorph.Y;
		Fine.bPreviewLight = true;
		QueueReadback(Fine, {FVector4f(0, 2, 0, 0)}, Adjacent);

		// 首个半格令 X、Y 在父格内各占 3/7 和 1/2，三角形三个顶点的权重都不为零。
		FWSFTerrainRenderPacket Left = Packet;
		Left.Start.X = 0;
		QueueReadback(Left, {FVector4f(4, 4, 0, 0)}, Boundary);
		FlushRenderingCommands();

		if (!Test.TestEqual(TEXT("地形顶点读取数量"), Before.Num(), Ticks.Num())
			|| !Test.TestEqual(TEXT("局部更新后数量"), After.Num(), Ticks.Num())
			|| !Test.TestEqual(TEXT("细侧邻块顶点数量"), Adjacent.Num(), 1)
			|| !Test.TestEqual(TEXT("半格边界顶点数量"), Boundary.Num(), 1)) { return false; }
		// 原始高度 -29；三个父级角点分别为 5、7、-203，目标为 5/2 + 7×3/7 - 203/14 = -9。
		Test.TestTrue(TEXT("不等宽父格保留非对角角点的第三项权重"),
			Boundary[0].Position.Equals(FVector3f(-25, 145, -19), .002f));
		// (2,2) 的初始高度 17 cm，父格对角线目标 49 cm；修改后仅自身及依赖该角点的扇心应变化。
		constexpr float InitialZ[] = {33.f, -25.f, 403.f, 21.f, -553.f, 5.f, 437.f};
		constexpr float UpdatedZ[] = {73.f, -25.f, 403.f, 21.f, -553.f, 15.f, 437.f};
		for (int32 I = 0; I < Ticks.Num(); ++I)
		{
			Test.TestTrue(FString::Printf(TEXT("接缝和扇心的初始高度 %d"), I),
				FMath::IsNearlyEqual(Before[I].Position.Z, InitialZ[I], .002f));
			Test.TestTrue(FString::Printf(TEXT("局部更新后高度 %d"), I),
				FMath::IsNearlyEqual(After[I].Position.Z, UpdatedZ[I], .002f));
		}
		const FVector3f N = (FVector3f(-50, 28, 50).GetSafeNormal() * .5f
			+ FVector3f(-7, 14, 50).GetSafeNormal() * .25f + FVector3f(-90, 36, 50).GetSafeNormal() * .25f).GetSafeNormal();
		Test.TestTrue(TEXT("地面原点、格距、归一化 UV 和父级法线渐变"),
			Before[0].Position.Equals(FVector3f(25, 145, 33), .002f) && Before[0].Normal.Equals(N, .001f)
			&& Before[0].UV.Equals(FVector2f(.25f, 2.5f / 9.f), .0001f));
		Test.TestTrue(TEXT("格心颜色局部更新，未改动区域和通道顺序正确"),
			Before[0].Color.Equals(FVector4f(1, 0, 0, 1), .002f) && After[0].Color.Equals(FVector4f(0, 1, 0, 1), .002f)
			&& After.Last().Color.Equals(FVector4f(0, 0, 1, 1), .002f));
		const FSurface& East = After[2];
		Test.TestTrue(TEXT("相邻粗细块同一接缝顶点的位置、渐变法线和 UV 完全衔接"),
			East.Position.Equals(Adjacent[0].Position, .002f) && East.Normal.Equals(Adjacent[0].Normal, .001f)
			&& East.UV.Equals(Adjacent[0].UV, .0001f));
		const float Light = FMath::Clamp(East.Normal.Z - .85f * East.Normal.X - .55f * East.Normal.Y, .36f, 1.45f);
		Test.TestTrue(TEXT("默认预览光照使用接缝渐变后的法线，保留不透明度"),
			Adjacent[0].Color.Equals(FVector4f(128.f * Light / 255.f, 64.f * Light / 255.f, 32.f * Light / 255.f, 1.f), .002f));
		return !Test.HasAnyErrors();
	}

	/** 最高精度下独立首尾半格、旧残差和湿区压低。11×9 个有效顶点也能验证末尾不足一个线程组的情况。 */
	static bool CheckLegacy(FAutomationTestBase& Test)
	{
		FWSFTerrainRenderPacket Packet;
		Packet.Cells = FIntPoint(4, 3);
		Packet.CellSize = 100.f;
		auto Grid = MakeShared<FWSFTerrainGrid, ESPMode::ThreadSafe>();
		Grid->Size = FIntPoint(5, 4);
		Packet.Grid = Grid;
		Packet.Height = WSFTerrainGPU::Create(Packet.Cells, true, FIntPoint(2, 1), 10.f);
		if (!Test.TestTrue(TEXT("半格颜色和旧图纹理"), Packet.Height && Packet.Height->ColorScale == 2)) { return false; }

		TArray<float> Heights;
		Heights.Init(-25.f, 12);
		TArray<uint8> Wet;
		Wet.Init(0, 12);
		Wet[0] = 255;
		WSFTerrainGPU::Upload(Packet.Height, FIntRect(0, 0, 4, 3), MoveTemp(Heights), MoveTemp(Wet));
		WSFTerrainGPU::UploadDetail(Packet.Height, {15.f, -15.f});
		TArray<FColor> Colors;
		Colors.Init(FColor::Black, 9 * 7);
		Colors[10] = FColor::Green;
		WSFTerrainGPU::UploadColors(Packet.Height, FIntRect(0, 0, 9, 7), MoveTemp(Colors));

		TArray<FVector4f> Ticks;
		for (int32 Y = 0; Y <= 8; ++Y)
		{
			for (int32 X = 0; X <= 10; ++X) { Ticks.Emplace(float(X), float(Y), 0.f, 0.f); }
		}
		TArray<FSurface> Values;
		QueueReadback(Packet, Ticks, Values);
		FlushRenderingCommands();
		if (!Test.TestEqual(TEXT("末尾线程组读回完整"), Values.Num(), 99)) { return false; }
		Test.TestTrue(TEXT("首末半格和残差正负钳制"),
			Values[0].Position.Equals(FVector3f(0, 0, -21), .002f)
			&& Values[1].Position.Equals(FVector3f(25, 0, -21), .002f)
			&& Values[44].Position.Equals(FVector3f(0, 150, -15), .002f)
			&& Values.Last().Position.Equals(FVector3f(400, 300, -35), .002f));
		Test.TestTrue(TEXT("湿格正残差压至 4 cm，岸线半湿插值至 7 cm，干区保留 10 cm"),
			FMath::IsNearlyEqual(Values[24].Position.Z, -21.f, .002f)
			&& FMath::IsNearlyEqual(Values[35].Position.Z, -18.f, .002f)
			&& FMath::IsNearlyEqual(Values[46].Position.Z, -15.f, .002f));
		Test.TestTrue(TEXT("半格颜色与高度的 UV 起点约定互相独立"),
			Values[24].Color.Equals(FVector4f(0, 1, 0, 1), .002f)
			&& Values[25].Color.Equals(FVector4f(0, 0, 0, 1), .002f));
		return !Test.HasAnyErrors();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainGPUSoilBlendTest, "WarSim.M2.BattleView.TerrainLOD.GPUSoilBlend",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainGPUSoilBlendTest::RunTest(const FString&)
{
	using namespace WSFTerrainShaderTests;
	if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
	{
		AddInfo(TEXT("当前 RHI 不执行 SM5 地形着色器，跳过湿色 GPU 读回。"));
		return true;
	}
	for (const bool bFine : {false, true})
	{
		FWSFTerrainRenderPacket Packet;
		Packet.Cells = FIntPoint(4, 3);
		Packet.CellSize = 100.f;
		auto Grid = MakeShared<FWSFTerrainGrid, ESPMode::ThreadSafe>();
		Grid->Size = FIntPoint(5, 4);
		Packet.Grid = Grid;
		Packet.Height = WSFTerrainGPU::Create(Packet.Cells, bFine, FIntPoint::ZeroValue, 0.f);
		if (!TestTrue(TEXT("湿色读回创建颜色资源"), Packet.Height.IsValid())) { return false; }
		const auto Size = Packet.Height->ColorSize;
		TArray<FColor> Colors;
		Colors.Init(FColor::Black, Size.X * Size.Y);
		TArray<float> Heights;
		Heights.Init(50.f, 12);
		WSFTerrainGPU::Upload(Packet.Height, FIntRect(0, 0, 4, 3), MoveTemp(Heights), {});
		WSFTerrainGPU::UploadColors(Packet.Height, FIntRect(FIntPoint::ZeroValue, Size), MoveTemp(Colors));
		const FIntRect A = bFine ? FIntRect(1, 1, 2, 2) : FIntRect(0, 0, 1, 1);
		const FIntRect B = bFine ? FIntRect(3, 1, 4, 2) : FIntRect(1, 0, 2, 1);
		const TArray<FVector4f> Points = {FVector4f(2, 2, 0, 0), FVector4f(4, 2, 0, 0)};
		TArray<FSurface> Begin, Mid, Carried, Continued, Next, Reset;
		Packet.SoilBlend = FVector2f(10.f, .2f);
		WSFTerrainGPU::BeginColorBlend(Packet.Height, 1.f);
		WSFTerrainGPU::UploadColors(Packet.Height, A, {FColor(255, 0, 0, 0)});
		QueueReadback(Packet, Points, Begin, 10.f);
		QueueReadback(Packet, Points, Mid, 10.1f);

		// A 尚在半途时只有 B 再次上传。A 也必须从当前显示值继续走向目标。
		Packet.SoilBlend.X = 10.1f;
		WSFTerrainGPU::BeginColorBlend(Packet.Height, .5f);
		WSFTerrainGPU::UploadColors(Packet.Height, B, {FColor::Green});
		QueueReadback(Packet, Points, Carried, 10.1f);
		QueueReadback(Packet, Points, Continued, 10.2f);
		Packet.SoilBlend.X = 10.4f;
		WSFTerrainGPU::BeginColorBlend(Packet.Height, 1.f);
		WSFTerrainGPU::UploadColors(Packet.Height, A, {FColor::Blue});
		QueueReadback(Packet, Points, Next, 10.4f);
		WSFTerrainGPU::EndColorBlend(Packet.Height);
		Packet.SoilBlend = FVector2f::ZeroVector;
		QueueReadback(Packet, Points, Reset, 10.4f);
		FlushRenderingCommands();
		if (!TestTrue(TEXT("过渡各阶段读回完整"), Begin.Num() == 2 && Mid.Num() == 2 && Carried.Num() == 2
			&& Continued.Num() == 2 && Next.Num() == 2 && Reset.Num() == 2)) { return false; }
		auto Describe = [&](const TCHAR* Stage, const TArray<FSurface>& Samples)
		{
			AddInfo(FString::Printf(TEXT("湿色读回 %s %s，游戏秒/起始秒/持续秒/颜色比例 %s，A 显示 %s 目标 %s 历史 %s，B 显示 %s 目标 %s 历史 %s"),
				bFine ? TEXT("半格") : TEXT("格心"), Stage, *Samples[0].Blend.ToString(),
				*Samples[0].Color.ToString(), *Samples[0].Target.ToString(), *Samples[0].Previous.ToString(),
				*Samples[1].Color.ToString(), *Samples[1].Target.ToString(), *Samples[1].Previous.ToString()));
		};
		Describe(TEXT("起点"), Begin);
		Describe(TEXT("半程"), Mid);
		Describe(TEXT("跨步"), Carried);
		Describe(TEXT("接续"), Continued);
		Describe(TEXT("新步"), Next);
		Describe(TEXT("复位"), Reset);
		TestTrue(TEXT("颜色和材质湿度一起过渡"), Begin[0].Color.Equals(FVector4f(0, 0, 0, 1), .002f)
			&& Mid[0].Color.Equals(FVector4f(.5f, 0, 0, .5f), .002f));
		TestTrue(TEXT("追步从实际显示色接续，两处独立收敛"), Carried[0].Color.Equals(Mid[0].Color, .004f)
			&& Continued[0].Color.Equals(FVector4f(.75f, 0, 0, .25f), .004f)
			&& Continued[1].Color.Equals(FVector4f(0, .5f, 0, 1), .002f));
		TestTrue(TEXT("新一步未上传的格子不闪回，立即复位无需再上传颜色"), Next[0].Color.Equals(FVector4f(1, 0, 0, 0), .002f)
			&& Next[1].Color.Equals(FVector4f(0, 1, 0, 1), .002f) && Reset[0].Color.Equals(FVector4f(0, 0, 1, 1), .002f)
			&& Reset[1].Color == Next[1].Color && Reset[0].Position == Begin[0].Position && Reset[0].Normal == Begin[0].Normal);
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainGPUShaderTest, "WarSim.M2.BattleView.TerrainLOD.GPUHeightShader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainGPUShaderTest::RunTest(const FString&)
{
	if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
	{
		AddInfo(TEXT("当前 RHI 不执行 SM5 地形着色器，跳过 GPU 读回。"));
		return true;
	}
	if (!TestTrue(TEXT("地形回读着色器完成注册"), GetGlobalShaderMap(GMaxRHIFeatureLevel)->HasShader(
		&FWSFTerrainSurfaceTestCS::GetStaticType(), 0))) { return false; }
	return WSFTerrainShaderTests::CheckMorph(*this) && WSFTerrainShaderTests::CheckLegacy(*this);
}

#endif
