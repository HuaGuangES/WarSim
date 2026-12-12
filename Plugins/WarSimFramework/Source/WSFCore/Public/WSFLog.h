// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * @file WSFLog.h
 * @brief WarSimFramework 十模块统一日志分类声明表。
 * 集中于最底层 WSFCore 导出，方便开发者在控制台或日志过滤器中按子域独立开关日志级别（如 `Log LogWSFBattle Verbose`）。
 */

/** 核心底座日志（时钟、确定性随机流、句柄池、Tag 账本与修饰器） */
WSFCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFCore, Log, All);

/** 空间与寻路算法日志（2.5D 高度场、流场寻路、空间哈希、2D 城建网格、点线拓扑图） */
WSFCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFSpatial, Log, All);

/** 自然环境物理日志（地形形变、浅水漫灌与冰封、气象风场与夜战照明、地表元素反应） */
WSFCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFEnvironment, Log, All);

/** 单位与技能数据契约日志（兵种配表、武将成长实例、多轨技能时间轴资产） */
WSFCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFUnit, Log, All);

/** 单局战术仿真日志（阵型、运动学推挤、3D 弹道与士气、技能执行器、战术 AI） */
WSFCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFBattle, Log, All);

/** 战略大地图与内政模拟日志（集团军行军、城池建造队列、宏观势力 AI） */
WSFCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFCampaign, Log, All);

/** 沙盒调试与可视化透视日志（局内调参抽屉、F1~F5 可视化透视调试层） */
WSFCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFSandbox, Log, All);
