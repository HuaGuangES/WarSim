// Copyright WarSim Team. All Rights Reserved.

#include "Examples/WSFExampleBuilder.h"

#include "Engine/Texture2D.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"

/**
 * @file WSFExampleMaterials.cpp
 * @brief 使用可编辑材质节点建立统一的顶点色外观。士兵的顶点动画仅由逻辑时钟驱动。
 */

namespace WSFExamples
{
	template<typename T>
	static T* Node(UMaterial* Material, int32 X, int32 Y)
	{
		return CastChecked<T>(UMaterialEditingLibrary::CreateMaterialExpression(Material, T::StaticClass(), X, Y));
	}

	static void Input(UMaterialExpressionCustom* Expression, FName Name, UMaterialExpression* Source, int32 Output = 0)
	{
		FCustomInput& Pin = Expression->Inputs.AddDefaulted_GetRef();
		Pin.InputName = Name;
		Pin.Input.Connect(Output, Source);
	}

	static UMaterialExpressionPerInstanceCustomData* Channel(UMaterial* Material, int32 Index, int32 Y)
	{
		auto* Value = Node<UMaterialExpressionPerInstanceCustomData>(Material, -1200, Y);
		Value->DataIndex = Index;
		Value->ConstDefaultValue = 0.0f;
		return Value;
	}

	/** 顶点序号写入 UV1，纹理按列定位顶点、按行定位帧。所有样本都是相对于静止姿态的本地厘米位移。 */
	static void AddMotion(UMaterial* Material, UTexture2D* DefaultTexture, bool bEffect)
	{
		auto* Texture = Node<UMaterialExpressionTextureObjectParameter>(Material, -1200, 100);
		Texture->ParameterName = TEXT("Motion");
		Texture->Texture = DefaultTexture;
		Texture->SamplerType = SAMPLERTYPE_LinearColor;
		auto* UV = Node<UMaterialExpressionTextureCoordinate>(Material, -1200, 340);
		UV->CoordinateIndex = 1;

		auto* Motion = Node<UMaterialExpressionCustom>(Material, -760, 240);
		Motion->Description = TEXT("逻辑动作与相邻帧插值");
		Motion->OutputType = CMOT_Float3;
		Motion->Inputs.Reset();
		Input(Motion, TEXT("PoseMap"), Texture);
		Input(Motion, TEXT("VertexUV"), UV);
		if (bEffect)
		{
			// 环境演示使用两秒一圈的世界时间，独立于士兵的逻辑时钟和动作通道。
			Input(Motion, TEXT("Seconds"), Node<UMaterialExpressionTime>(Material, -1200, 480));
			Motion->Code = TEXT(
				"float phase = frac(Seconds*0.5)*24.0;\n"
				"float first = floor(phase);\n"
				"float second = first == 23.0 ? 0.0 : first+1.0;\n"
				"float3 a = Texture2DSampleLevel(PoseMap,PoseMapSampler,float2(VertexUV.x,(first+0.5)/24.0),0).rgb;\n"
				"float3 b = Texture2DSampleLevel(PoseMap,PoseMapSampler,float2(VertexUV.x,(second+0.5)/24.0),0).rgb;\n"
				"return lerp(a,b,frac(phase));");
		}
		else
		{
			Input(Motion, TEXT("Seconds"), Channel(Material, 0, 500));
			Input(Motion, TEXT("Action"), Channel(Material, 1, 650));
			Input(Motion, TEXT("UnitIndex"), Channel(Material, 3, 800));

			// 状态编号遵循 EWSFUnitAnimState。驻定借用待机，溃退借用冲锋。
			// 仅循环动作按单位错开相位，避免成队士兵同时落脚。
			Motion->Code = TEXT(
				"int state = clamp((int)round(Action), 0, 7);\n"
				"int clip = state == 3 ? 0 : (state == 6 ? 2 : (state >= 4 ? min(5,state-1) : state));\n"
				"float rate = clip == 0 ? 4.0 : (clip == 1 ? 9.0 : 12.0);\n"
				"float phase = frac(Seconds*rate/8.0 + (clip < 3 ? UnitIndex*0.618034 : 0.0))*8.0;\n"
				"float first = floor(phase);\n"
				"float second = first == 7.0 ? 0.0 : first+1.0;\n"
				"float row = clip*8.0+0.5;\n"
				"float3 a = Texture2DSampleLevel(PoseMap,PoseMapSampler,float2(VertexUV.x,(row+first)/48.0),0).rgb;\n"
				"float3 b = Texture2DSampleLevel(PoseMap,PoseMapSampler,float2(VertexUV.x,(row+second)/48.0),0).rgb;\n"
				"return lerp(a,b,frac(phase));");
		}
		auto* Transform = Node<UMaterialExpressionTransform>(Material, -380, 270);
		Transform->TransformSourceType = TRANSFORMSOURCE_Instance;
		Transform->TransformType = TRANSFORM_World;
		Transform->Input.Connect(0, Motion);
		UMaterialEditingLibrary::ConnectMaterialProperty(Transform, TEXT(""), MP_WorldPositionOffset);
	}

	static bool BuildPaint(UTexture2D* Motion, bool bEffect = false)
	{
		UMaterial* Material = Create<UMaterial>(bEffect ? TEXT("Materials/M_Elements")
			: Motion ? TEXT("Materials/M_Troop") : TEXT("Materials/M_Painted"));
		if (!Material)
		{
			return false;
		}
		Material->SetMaterialUsage(MATUSAGE_InstancedStaticMeshes);
		if (!Motion)
		{
			Material->SetMaterialUsage(MATUSAGE_SkeletalMesh);
		}
		auto* Color = Node<UMaterialExpressionVertexColor>(Material, -720, -430);
		UMaterialExpression* Base = Color;
		if (Motion && !bEffect)
		{
			// 只有阵营面使用零透明度作为标记，其他区域保留原色。红方替换布料色。
			auto* Team = Node<UMaterialExpressionVertexInterpolator>(Material, -750, -180);
			Team->Input.Connect(0, Channel(Material, 2, -180));
			auto* Paint = Node<UMaterialExpressionCustom>(Material, -400, -350);
			Paint->Inputs.Reset();
			Paint->Description = TEXT("阵营染色");
			Paint->OutputType = CMOT_Float3;
			Input(Paint, TEXT("Pigment"), Color);
			Input(Paint, TEXT("Keep"), Color, 4);
			Input(Paint, TEXT("Side"), Team);
			Paint->Code = TEXT("return lerp(Pigment, float3(0.74,0.066,0.036), saturate(Side)*(1.0-Keep));");
			Base = Paint;
		}
		if (Motion)
		{
			AddMotion(Material, Motion, bEffect);
		}
		UMaterialEditingLibrary::ConnectMaterialProperty(Base, TEXT(""), MP_BaseColor);
		auto* Roughness = Node<UMaterialExpressionConstant>(Material, -210, -90);
		Roughness->R = 0.82f;
		UMaterialEditingLibrary::ConnectMaterialProperty(Roughness, TEXT(""), MP_Roughness);
		const auto Errors = UMaterialEditingLibrary::RecompileMaterial(Material);
		for (const FString& Error : Errors)
		{
			UE_LOG(LogWSFEditor, Error, TEXT("%s"), *Error);
		}
		return Errors.IsEmpty() && Save(Material);
	}

	UTexture2D* MakeMotionTexture(const FString& Path, int32 Width, const TArray<FFloat16Color>& Samples, int32 Height)
	{
		UTexture2D* Texture = Create<UTexture2D>(Path);
		if (!Texture || Samples.Num() != Width * Height)
		{
			return nullptr;
		}
		Texture->Source.Init(Width, Height, 1, 1, TSF_RGBA16F, reinterpret_cast<const uint8*>(Samples.GetData()));
		Texture->SRGB = false;
		Texture->CompressionSettings = TC_HDR;
		Texture->MipGenSettings = TMGS_NoMipmaps;
		Texture->NeverStream = true;
		Texture->Filter = TF_Nearest;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		Texture->PostEditChange();
		return Save(Texture) ? Texture : nullptr;
	}

	bool BuildElementMaterial()
	{
		TArray<FFloat16Color> Zero;
		Zero.SetNumZeroed(24);
		UTexture2D* Rest = MakeMotionTexture(TEXT("Materials/T_Still"), 1, Zero, 24);
		return Rest && BuildPaint(Rest, true);
	}

	bool BuildMaterials()
	{
		TArray<FFloat16Color> Zero;
		Zero.SetNumZeroed(48);
		UTexture2D* Rest = MakeMotionTexture(TEXT("Materials/T_Rest"), 1, Zero);
		return Rest && BuildPaint(nullptr) && BuildPaint(Rest);
	}
}
