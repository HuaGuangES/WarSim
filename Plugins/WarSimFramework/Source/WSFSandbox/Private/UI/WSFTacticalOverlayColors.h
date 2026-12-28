// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Math/Color.h"

/** 战术面板各区共用的色板。这里只存颜色常量，按钮的选中、冷却和可用状态仍由战局决定。 */
namespace WSFSandboxUIColors
{
	inline constexpr FLinearColor PanelBgDark(0.025f, 0.032f, 0.048f, 0.86f);
	inline constexpr FLinearColor PanelHeaderGold(0.160f, 0.125f, 0.065f, 0.94f);
	inline constexpr FLinearColor BtnIdleSlate(0.085f, 0.105f, 0.145f, 0.92f);
	inline constexpr FLinearColor BtnActiveGold(0.720f, 0.510f, 0.120f, 0.98f);
	inline constexpr FLinearColor BtnDebugActiveEmeraldGold(0.180f, 0.580f, 0.300f, 0.98f);
	inline constexpr FLinearColor BtnWarDrumCrimson(0.620f, 0.140f, 0.095f, 0.98f);
	inline constexpr FLinearColor BtnStratagemAzure(0.105f, 0.340f, 0.650f, 0.95f);
	inline constexpr FLinearColor BtnSkillReady(0.145f, 0.285f, 0.480f, 0.95f);
	inline constexpr FLinearColor BtnSkillCooldown(0.055f, 0.062f, 0.075f, 0.78f);
	inline constexpr FLinearColor TextParchment(0.95f, 0.92f, 0.84f, 1.0f);
	inline constexpr FLinearColor TextGold(1.00f, 0.82f, 0.32f, 1.0f);
	inline constexpr FLinearColor TextMuted(0.68f, 0.72f, 0.78f, 1.0f);
	inline constexpr FLinearColor LeftAzureFill(0.16f, 0.56f, 0.98f, 1.0f);
	inline constexpr FLinearColor RightVermilionBg(0.78f, 0.18f, 0.14f, 0.88f);
}
