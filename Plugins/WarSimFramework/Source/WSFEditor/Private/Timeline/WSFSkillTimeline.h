// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWSFSkillDataAsset;

/**
 * @file WSFSkillTimeline.h
 * @brief 技能编排只使用资产现有的四条原生轨道。选择与游标属于编辑会话，不写入运行时数据。
 */

enum class EWSFSkillTrack : uint8
{
	Animation,
	Hitbox,
	Environment,
	Feel,
	Count
};

/** 下标仅在当前版本的轨道内有效。外部属性编辑和撤销重做后必须丢弃原选择。 */
struct FWSFSkillKey
{
	EWSFSkillTrack Track = EWSFSkillTrack::Animation;
	int32 Index = INDEX_NONE;
};

enum class EWSFKeyEdit : uint8
{
	Add,
	Move,
	Duplicate,
	Remove,
	Earlier,
	Later
};

namespace WSFSkillTimeline
{
	/** 轨道显示名与反射字段名分离，后者供属性通知和详情定位共用。 */
	const TCHAR* GetLabel(EWSFSkillTrack Track);
	FName GetPropertyName(EWSFSkillTrack Track);

	/** 读取原数组顺序，绝不在打开编辑器或绘制时修改资产。 */
	void ReadTimes(const UWSFSkillDataAsset& Skill, EWSFSkillTrack Track, TArray<float>& OutTimes);

	/** 一次操作只产生一次事务。成功后更新选择，删除后仅保留轨道。 */
	bool Edit(UWSFSkillDataAsset& Skill, FWSFSkillKey& Selection, EWSFKeyEdit Operation, float TimeSeconds = 0.0f);
}
