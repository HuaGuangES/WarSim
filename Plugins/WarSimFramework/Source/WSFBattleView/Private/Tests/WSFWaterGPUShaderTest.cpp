// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFBattleField25D.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalShader.h"
#include "Misc/App.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIGPUReadback.h"
#include "RHIResourceUtils.h"
#include "ShaderParameterStruct.h"
#include "Terrain/WSFWaterGPU.h"
#include "Terrain/WSFWaterSource.h"
#include "Terrain/WSFWaterVertexFactory.h"

/** 对生产端点计算与顶点采样做实际读回。游戏和编辑器预览均不依赖本着色器。 */
class FWSFWaterReadCS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FWSFWaterReadCS);
	SHADER_USE_PARAMETER_STRUCT(FWSFWaterReadCS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FWSFWaterVFParameters, WSFWaterVF)
		SHADER_PARAMETER(uint32, TestCount)
		SHADER_PARAMETER_SRV(StructuredBuffer<float2>, TestVertices)
		SHADER_PARAMETER_UAV(RWBuffer<float>, TestSurface)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
	}
};

IMPLEMENT_GLOBAL_SHADER(FWSFWaterReadCS, "/Plugin/WarSimFramework/Private/WSFWaterSurfaceTest.usf", "ReadWaterCS", SF_Compute);

namespace WSFWaterShaderTests
{
	struct FResult
	{
		FVector4f Position;
		FVector4f Normal;
		FVector4f OldNormal;
		FVector4f Color;
		FVector4f OldColor;
		FVector4f UVTime;
	};
	static_assert(sizeof(FResult) == 24 * sizeof(float));

	static void Read(const WSFWaterSurface::FMapRef& Map, const TArray<FVector2f>& Vertices, TArray<FResult>& Result)
	{
		ENQUEUE_RENDER_COMMAND(WSFReadWaterSurface)([Map, Vertices, &Result](FRHICommandListImmediate& Cmd)
		{
			const auto& View = WSFWaterSurface::GetParameters(Map);
			if (!View.GetReference()) { return; }
			const auto Input = UE::RHIResourceUtils::CreateBufferFromArray<FVector2f>(Cmd, TEXT("WSFTest.WaterInput"),
				BUF_Static | BUF_StructuredBuffer | BUF_ShaderResource, ERHIAccess::SRVMask, TConstArrayView<FVector2f>(Vertices));
			const auto SRV = Cmd.CreateShaderResourceView(Input, FRHIViewDesc::CreateBufferSRV().SetTypeFromBuffer(Input));
			const uint32 Bytes = Vertices.Num() * sizeof(FResult);
			const auto Desc = FRHIBufferCreateDesc::CreateVertex(TEXT("WSFTest.WaterOutput"), Bytes)
				.AddUsage(BUF_Static | BUF_UnorderedAccess | BUF_SourceCopy)
				.SetInitialState(ERHIAccess::UAVCompute);
			const FBufferRHIRef Output = Cmd.CreateBuffer(Desc);
			const auto UAV = Cmd.CreateUnorderedAccessView(Output,
				FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_FLOAT));
			FWSFWaterReadCS::FParameters Params;
			Params.WSFWaterVF = View;
			Params.TestCount = Vertices.Num();
			Params.TestVertices = SRV;
			Params.TestSurface = UAV;
			const TShaderMapRef<FWSFWaterReadCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
			FComputeShaderUtils::Dispatch(Cmd, Shader, Params, FComputeShaderUtils::GetGroupCount(Vertices.Num(), 64));
			Cmd.Transition(FRHITransitionInfo(Output, ERHIAccess::UAVCompute, ERHIAccess::CopySrc));
			FRHIGPUBufferReadback Back(TEXT("WSFWaterRead"));
			Back.EnqueueCopy(Cmd, Output, Bytes);
			Cmd.SubmitAndBlockUntilGPUIdle();
			if (const void* Data = Back.Lock(Bytes))
			{
				Result.SetNumUninitialized(Vertices.Num());
				FMemory::Memcpy(Result.GetData(), Data, Bytes);
				Back.Unlock();
			}
		});
		FlushRenderingCommands();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFWaterGPUShaderTest, "WarSim.M2.BattleView.WaterGPU",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFWaterGPUShaderTest::RunTest(const FString&)
{
	using namespace WSFWaterShaderTests;
	using namespace WSFWaterSurface;
	if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5 || !FApp::CanEverRender())
	{
		AddInfo(TEXT("当前环境不执行 SM5 水面着色器，跳过 GPU 读回。"));
		return true;
	}
	FWSFBattleField25D Field;
	Field.Initialize(41, 19, 100.f);
	Field.Origin2D = FVector2f(-800.f, 25.f);
	TArray<float> Depth;
	Depth.Init(0.f, Field.GetNumCells());
	const int32 West = Field.GetCellIndex(15, 4);
	const int32 Bank = West + 1;
	Field.Cells[Bank].BaseHeight = 80.f;
	Depth[West] = 32.f;
	Depth[0] = 1.f;
	FMapRef Map;
	const FIntPoint Pages = PageGrid(FIntPoint(Field.GridWidth, Field.GridHeight));
	const TBitArray<> Full(true, Pages.X * Pages.Y);
	UpdateMap(Map, Field, Depth, {}, {}, 4.f, 0.f, Full, true);
	const TArray<FVector2f> XY = { FVector2f(15, 4), FVector2f(16, 4), FVector2f(16.5f, 4.5f),
		FVector2f(-.5f, 0), FVector2f(40.5f, 18.5f) };
	TArray<FResult> A, B, C, D, E, F;
	Read(Map, XY, A);
	if (!TestEqual(TEXT("首个非方形水面的读回点数"), A.Num(), XY.Num())) { return false; }
	TestTrue(TEXT("首格和尾部半格、薄水阈值"), A[3].Position.Equals(FVector4f(-800.f, 75.f, -64.f, -64.f), .001f)
		&& A[4].Position.Equals(FVector4f(3300.f, 1925.f, -64.f, -64.f), .001f));
	TestTrue(TEXT("正交旧水头跨线程组向岸外延伸"), A[1].Position.Equals(FVector4f(850.f, 475.f, 32.f, 32.f), .001f)
		&& FMath::IsNearlyEqual(A[2].Position.Z, -25.5f, .001f));
	TestTrue(TEXT("浅水深度、浅岸锚点与世界 UV"), FMath::IsNearlyEqual(A[0].Color.Z, 32.f / 230.f, .002f)
		&& FMath::IsNearlyEqual(A[0].Color.W, .19f, .002f)
		&& FMath::IsNearlyEqual(A[0].UVTime.X, (750.f + 102400.f) / 4800.f, .0001f));

	// 一个格心影响左右两组。新水面高 140，西侧低水头为 32，东侧可出流至零高地床。
	const TArray<FIntRect> One{ FIntRect(16, 4, 17, 5) };
	// 冰层与水面历史独立。利用读回法线的空闲 W 通道检查 UV6 在格心、跨页和破冰后的取值。
	TArray<double> Ice;
	TArray<uint8> Frozen;
	Ice.Init(0.0, Field.GetNumCells());
	Frozen.Init(0, Field.GetNumCells());
	Ice[West] = 1.2;
	Ice[Bank] = 3.4;
	Frozen[Bank] = 1;
	const FSource Winter{ Field, Depth, Frozen, {}, nullptr, nullptr, false, Ice, true };
	const int64 Before = GetMapStats(Map).SharedBytes;
	TestTrue(TEXT("冰层每格独立一字节，水面端点不变"), UpdateIceMap(Map, Winter, {}, true) == Field.GetNumCells()
		&& GetMapStats(Map).SharedBytes == Before + Field.GetNumCells());
	TArray<FResult> FrozenResult;
	Read(Map, {XY[0], XY[1], FVector2f(15.5f, 4.f)}, FrozenResult);
	if (!TestTrue(TEXT("格心厚度、冻结位和跨页双线性插值"), FrozenResult.Num() == 3
		&& FMath::IsNearlyEqual(FrozenResult[0].Normal.W, 1.2f, .00001f)
		&& FMath::IsNearlyEqual(FrozenResult[1].Normal.W, 3.4f, .00001f)
		&& FrozenResult[1].OldNormal.W == 1.f && FrozenResult[0].OldNormal.W == 0.f
		&& FMath::IsNearlyEqual(FrozenResult[2].Normal.W, 2.3f, .00001f) && FrozenResult[2].OldNormal.W == .5f)) { return false; }
	Ice[Bank] = 0.0;
	Frozen[Bank] = 0;
	TestTrue(TEXT("单格破冰只上传一个字节"), UpdateIceMap(Map, Winter, One, true) == 1);
	Read(Map, {XY[0], XY[1]}, FrozenResult);
	TestTrue(TEXT("破冰清除旧掩码并保留相邻冰层和旧水面"), FrozenResult.Num() == 2
		&& FMath::IsNearlyEqual(FrozenResult[0].Normal.W, 1.2f, .00001f) && FrozenResult[1].Normal.W == 0.f
		&& FrozenResult[1].OldNormal.W == 0.f && FrozenResult[1].Position == A[1].Position);
	UpdateIceMap(Map, Winter, {}, false);
	Read(Map, {XY[0]}, FrozenResult);
	TestTrue(TEXT("融尽释放冰图并恢复无冰采样"), GetMapStats(Map).SharedBytes == Before
		&& FrozenResult.Num() == 1 && FrozenResult[0].Normal.W == 0.f);
	Depth[Bank] = 60.f;
	const int64 Bytes = UpdateMap(Map, Field, Depth, One, {}, 5.f, .25f, Full, true);
	Read(Map, XY, B);
	if (!TestEqual(TEXT("局部注水读回点数"), B.Num(), XY.Num())) { return false; }
	const FVector3f N = FVector3f(32, 0, 200).GetSafeNormal();
	TestTrue(TEXT("局部更新仅上传一格和两个组号"), Bytes == 12);
	TestTrue(TEXT("水头梯度、线性流速及跨组外扩"), FMath::IsNearlyEqual(B[1].Normal.X, N.X, .001f)
		&& FMath::IsNearlyEqual(B[1].Color.X, (128.f + 127.f * 32.f / 52.f) / 255.f, .002f)
		&& B[0].Normal.X < -.5f && B[0].OldNormal.Equals(A[0].Normal, .001f));
	TestTrue(TEXT("新旧端点、格内双线性采样及时钟"), B[1].Position.Z == 140.f && B[1].Position.W == 32.f
		&& B[1].UVTime.Z == 5.f && B[1].UVTime.W == .25f && B[1].OldColor.Equals(A[1].Color, .001f)
		&& FMath::IsNearlyEqual(B[2].Position.Z, 30.5f, .001f) && B[2].Position.W == A[2].Position.Z);

	Depth[Bank] = 20.f;
	UpdateMap(Map, Field, Depth, One, {}, 5.125f, .25f, Full, true);
	Read(Map, XY, C);
	Field.Cells[Bank].BaseHeight = 100.f;
	UpdateMap(Map, Field, Depth, {}, One, 5.375f, .25f, Full, true);
	Read(Map, XY, D);
	UpdateMap(Map, Field, Depth, {}, {}, 5.4f, 0.f, Full, true);
	Read(Map, XY, E);
	Depth[Bank] = 0.f;
	UpdateMap(Map, Field, Depth, One, {}, 6.f, .25f, Full, true);
	Read(Map, XY, F);
	if (!TestTrue(TEXT("连续提交读回点数"), C.Num() == XY.Num() && D.Num() == XY.Num()
		&& E.Num() == XY.Num() && F.Num() == XY.Num())) { return false; }
	TestTrue(TEXT("中途改目标取真实半程水头与颜色"), C[1].Position.W == 86.f && C[1].Position.Z == 100.f
		&& C[1].OldColor.Equals((A[1].Color + B[1].Color) * .5f, .0021f));
	TestTrue(TEXT("地床独立改变和零秒清理历史"), D[1].Position.Z == 120.f && D[1].Position.W == 100.f
		&& E[1].Position.Z == E[1].Position.W && E[1].UVTime.W == 0.f);
	TestTrue(TEXT("复位后退水恢复旧岸、远端点不受影响"), F[1].Position.Z == 32.f && F[1].Position.W == 120.f
		&& F[4].Position == A[4].Position);

	// 先分配地图右下尾页，扩容时它保留零号槽。保留另一页触发缩容紧排，再让尾页复用零号槽。
	// 全程用同一张稀疏图的真实顶点读取函数，覆盖非整页边长、历史迁移和槽位回收。
	const int32 Far = Field.GetNumCells() - 1;
	const TArray<FIntRect> Last{ FIntRect(40, 18, 41, 19) };
	TBitArray<> Tail(false, Full.Num()), Middle(false, Full.Num()), Empty(false, Full.Num());
	Tail[Full.Num() - 1] = true;
	Middle[1] = true;
	Depth[Far] = 80.f;
	Depth[Bank] = 60.f;
	FMapRef Sparse;
	auto CheckPoint = [&](const TCHAR* Message, int32 Point, float Target, float Previous)
	{
		TArray<FResult> Readback;
		Read(Sparse, { XY[Point] }, Readback);
		return TestTrue(Message, Readback.Num() == 1 && Readback[0].Position.Z == Target && Readback[0].Position.W == Previous);
	};
	UpdateMap(Sparse, Field, Depth, {}, {}, 8.f, .25f, Tail, true);
	const auto First = GetMapStats(Sparse);
	TestTrue(TEXT("第一张稀疏尾页只分配一个双端点槽"), First.Pages == 1 && First.Capacity == 1 && First.Endpoints == 2
		&& First.SharedBytes == int64(Field.GetNumCells()) * 8 + Full.Num() * 4 + 256 * 32);
	CheckPoint(TEXT("全干后初次涨水以干岸为起点"), 4, 80.f, -64.f);
	Depth[Far] = 120.f;
	UpdateMap(Sparse, Field, Depth, Last, {}, 8.125f, .25f, Full, true);
	TestEqual(TEXT("扩容覆盖全部物理页"), GetMapStats(Sparse).Capacity, Full.Num());
	CheckPoint(TEXT("扩容中途接续半程旧水头"), 4, 120.f, 8.f);
	CheckPoint(TEXT("扩容的新槽不能借用旧页的端点"), 1, 160.f, 36.f);
	Depth[Bank] = 90.f;
	UpdateMap(Sparse, Field, Depth, One, {}, 8.25f, .25f, Middle, true);
	TestEqual(TEXT("缩容回收空闲槽"), GetMapStats(Sparse).Capacity, 1);
	CheckPoint(TEXT("紧排搬迁两端点后继续插值"), 1, 190.f, 98.f);
	UpdateMap(Sparse, Field, Depth, {}, {}, 8.375f, .25f, Tail, true);
	CheckPoint(TEXT("重新换入尾页不读取上一租户的岸高"), 4, 120.f, -64.f);
	UpdateMap(Sparse, Field, Depth, {}, {}, 8.5f, 0.f, Tail, false);
	const auto Single = GetMapStats(Sparse);
	TestTrue(TEXT("无过渡入口只保存一个端点"), Single.Endpoints == 1 && First.SharedBytes - Single.SharedBytes == 256 * 16);
	CheckPoint(TEXT("单端点渲染直接读取目标"), 4, 120.f, 120.f);
	UpdateMap(Sparse, Field, Depth, {}, {}, 8.75f, 0.f, Empty, false);
	TestTrue(TEXT("无引用页释放整张共享图"), !Sparse && GetMapStats(Sparse).SharedBytes == 0);
	return !HasAnyErrors();
}

#endif
