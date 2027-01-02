// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Elements/WSFElementReactionMatrix.h"
#include "Simulation/WSFBattleSimulation.h"

namespace WSFBattleWaterTint
{
	inline bool HasSmoke(const FWSFCellElementState& Element)
	{
		return Element.SmokeOverlayTicks > 0 || (Element.bObscuredBySmoke
			&& Element.ElementIndex != uint8(EWSFBuiltinElementType::Fire));
	}

	/** 旧图由顶点色绘制整片水面。指定液态水材质后，仅冰面和水上烟幕继续使用这套配色。 */
	inline FLinearColor BaseColor(float Depth, bool bFrozen, bool bSmoke, float Ripple)
	{
		FLinearColor Color(.540f, .820f, .920f, .95f);
		if (!bFrozen)
		{
			Color = FMath::Lerp(FLinearColor(.075f, .265f, .385f, .78f), FLinearColor(.032f, .135f, .255f, .88f),
				FMath::Clamp(Depth / 180.f, 0.f, 1.f));
			Color.R += Ripple * .018f;
			Color.G += Ripple * .025f;
			Color.B += Ripple * .032f;
		}
		if (bSmoke)
		{
			Color = FMath::Lerp(Color, FLinearColor(.320f, .340f, .365f, Color.A), .85f);
		}
		return Color;
	}

	inline FVector4f Resolve(const FWSFBattleSimulation& Sim, int32 Index, float Depth, float Ripple)
	{
		const auto& Element = Sim.GetEnvironmentSimulator().GetCellElement(Index);
		const auto& Environment = Sim.GetEnvironment();
		auto Color = BaseColor(Depth, Element.bFrozenSurface, HasSmoke(Element), Ripple);
		if (Environment.IsNightBattle())
		{
			const FLinearColor Night(Color.R * .24f, Color.G * .28f, Color.B * .42f, Color.A);
			Color = FMath::Lerp(Night, Color, FMath::Clamp(Sim.GetCellLight(Index), 0.f, 1.f));
		}
		else if (Environment.IsDuskWindow())
		{
			Color.R = FMath::Min(1.f, Color.R * 1.22f + .04f);
			Color.G *= .92f;
			Color.B *= .80f;
		}
		return FVector4f(Color.R, Color.G, Color.B, Color.A);
	}
}
