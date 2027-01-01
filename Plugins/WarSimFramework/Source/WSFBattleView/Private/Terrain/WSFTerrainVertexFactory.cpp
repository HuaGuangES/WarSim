// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainVertexFactory.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "GlobalRenderResources.h"
#include "MaterialDomain.h"
#include "MeshBatch.h"
#include "MeshDrawShaderBindings.h"
#include "MeshMaterialShader.h"
#include "RenderUtils.h"

IMPLEMENT_GLOBAL_SHADER_PARAMETER_STRUCT(FWSFTerrainVFParameters, "WSFGridVF");

/** 每个批次的 UserData 指向由代理持有的分块常量缓冲。多视图只读，同一工厂不保存当前块。 */
class FWSFTerrainVertexShaderParameters final : public FLocalVertexFactoryShaderParametersBase
{
	DECLARE_TYPE_LAYOUT(FWSFTerrainVertexShaderParameters, NonVirtual);
public:
	void GetElementShaderBindings(const FSceneInterface* Scene, const FSceneView* View,
		const FMeshMaterialShader* Shader, EVertexInputStreamType InputStreamType, ERHIFeatureLevel::Type FeatureLevel,
		const FVertexFactory* VertexFactory, const FMeshBatchElement& BatchElement, FMeshDrawSingleShaderBindings& ShaderBindings,
		FVertexInputStreamArray& VertexStreams) const
	{
		GetElementShaderBindingsBase(Scene, View, Shader, InputStreamType, FeatureLevel, VertexFactory, BatchElement,
			nullptr, ShaderBindings, VertexStreams);
		const auto* TileUniform = static_cast<const FRHIUniformBuffer*>(BatchElement.UserData);
		ShaderBindings.Add(Shader->GetUniformBufferParameter<FWSFTerrainVFParameters>(), TileUniform);
	}
};

IMPLEMENT_TYPE_LAYOUT(FWSFTerrainVertexShaderParameters);
IMPLEMENT_VERTEX_FACTORY_PARAMETER_TYPE(FWSFTerrainVertexFactory, SF_Vertex, FWSFTerrainVertexShaderParameters);

// 位置流记录的是半区间刻度，不能走跳过地形求值的普通 PositionOnly 快捷路径。
// 光追使用独立的稳定几何，不请求本工厂的光追动态顶点变体。
IMPLEMENT_VERTEX_FACTORY_TYPE(FWSFTerrainVertexFactory, "/Plugin/WarSimFramework/Private/WSFTerrainVertexFactory.ush",
	EVertexFactoryFlags::UsedWithMaterials
	| EVertexFactoryFlags::SupportsDynamicLighting
	| EVertexFactoryFlags::SupportsGPUScene
	| EVertexFactoryFlags::SupportsPSOPrecaching
	| EVertexFactoryFlags::SupportsLumenMeshCards);

FWSFTerrainVertexFactory::FWSFTerrainVertexFactory(ERHIFeatureLevel::Type InFeatureLevel)
	: FLocalVertexFactory(InFeatureLevel, "WSFTerrain")
{
}

void FWSFTerrainVertexFactory::SetGrid(const FVertexBuffer& Grid)
{
	check(!IsInitialized());
	Data.PositionComponent = FVertexStreamComponent(&Grid, 0, sizeof(FVector3f), VET_Float3);
}

// 本地工厂非手动提取时仍声明切线、颜色与各通道 UV 的输入语义。部分编译器保留未用语义，
// 让这些输入引用同一个刻度，不新增数据或顶点流。顶点着色器会在首次使用前覆盖所有附加属性。
static void AddTerrainGridInputs(FVertexDeclarationElementList& Elements, FVertexElement Tick)
{
	for (uint8 Attribute = 0; Attribute <= 7; ++Attribute)
	{
		Tick.AttributeIndex = Attribute;
		Elements.Add(Tick);
	}
	Tick.AttributeIndex = 15;
	Elements.Add(Tick);
}

void FWSFTerrainVertexFactory::InitRHI(FRHICommandListBase& RHICmdList)
{
	check(Data.PositionComponent.VertexBuffer);
	FVertexDeclarationElementList Elements;
	AddTerrainGridInputs(Elements, AccessStreamComponent(Data.PositionComponent, 0));
	AddPrimitiveIdStreamElement(EVertexInputStreamType::Default, Elements, 13);
	InitDeclaration(Elements);

	// LocalVertexFactory.ush 即使没有手动提取，也会查询有效 UV 通道数。
	// 对应统一缓冲的未用字段必须绑定有效空资源，实际光栅属性全部由地形纹理计算。
	Data.NumTexCoords = 1;
	Data.LightMapCoordinateIndex = 0;
	Data.PositionComponentSRV = GNullVertexBuffer.VertexBufferSRV;
	Data.TangentsSRV = GNullColorVertexBuffer.VertexBufferSRV;
	Data.TextureCoordinatesSRV = GNullVertexBuffer.VertexBufferSRV;
	UniformBuffer = CreateLocalVFUniformBuffer(this, 0, nullptr, 0, 0);
}

bool FWSFTerrainVertexFactory::ShouldCompilePermutation(const FVertexFactoryShaderPermutationParameters& Parameters)
{
	// 包括编辑器选中、拾取、线框和阴影使用的特殊引擎材质。普通宿主沿用静态网格材质。
	return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5)
		&& (Parameters.MaterialParameters.bIsSpecialEngineMaterial
			|| (Parameters.MaterialParameters.MaterialDomain == MD_Surface && Parameters.MaterialParameters.bIsUsedWithStaticMesh));
}

void FWSFTerrainVertexFactory::ModifyCompilationEnvironment(const FVertexFactoryShaderPermutationParameters& Parameters,
	FShaderCompilerEnvironment& OutEnvironment)
{
	// 禁止本地工厂再按 VertexId 读取一套不存在的网格属性，否则会覆盖已计算好的着色结果。
	OutEnvironment.SetDefine(TEXT("MANUAL_VERTEX_FETCH"), 0);
	OutEnvironment.SetDefine(TEXT("VF_SUPPORTS_SPEEDTREE_WIND"), 0);
	FLocalVertexFactory::ModifyCompilationEnvironment(Parameters, OutEnvironment);
}

void FWSFTerrainVertexFactory::GetPSOPrecacheVertexFetchElements(EVertexInputStreamType InputStreamType,
	FVertexDeclarationElementList& Elements)
{
	AddTerrainGridInputs(Elements, FVertexElement(0, 0, VET_Float3, 0, sizeof(FVector3f), false));
	if (StaticType.SupportsGPUScene(GMaxRHIFeatureLevel) && !PlatformGPUSceneUsesUniformBufferView(GMaxRHIShaderPlatform))
	{
		Elements.Add(FVertexElement(1, 0, VET_UInt, 13, sizeof(uint32), true));
	}
}
