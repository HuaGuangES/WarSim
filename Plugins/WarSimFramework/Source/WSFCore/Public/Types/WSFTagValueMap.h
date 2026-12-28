// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Determinism/WSFChecksum.h"
#include "GameplayTagContainer.h"
#include "WSFTagValueMap.generated.h"

/**
 * @file WSFTagValueMap.h
 * @brief 轻量化确定性 GameplayTag 驱动底座（替代笨重的 UE GAS）：
 *        包含引用计数状态标签账本（FWSFTagCountLedger）、确定性有序资源账本（FWSFResourceLedger）、
 *        以及支持纯整数 Tick 自动过期、动态上下限钳制（ClampMin/ClampMax）与硬控强制覆写（Override）的六阶段七运算属性修饰器管线（FWSFAttributeSetData）。
 *
 * 确定性存储设计：
 * 本文件所有键值容器均放弃了顺序依赖运行时 FName 注册次序的无序哈希表 TMap<FGameplayTag, ...>，
 * 改用按标签名字符串字典序（LexicalLess）严格有序排列的连续数组 TArray，
 * 既提升了小规模属性/Buff 遍历时的 CPU 缓存命中率（零指针追逐），又确保序列化与 FWSFChecksum 状态指纹 100% 跨运行一致。
 */

/** 引用计数状态标签单条记录。 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFTagCountEntry
{
	GENERATED_BODY()

	/** 状态或能力 GameplayTag（例如 WSF.State.Concealed、WSF.State.Braced）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Tags")
	FGameplayTag Tag;

	/** 当前叠加引用层数（恒 >= 1；减至 0 时自动从账本移除）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Tags")
	int32 Count = 0;
};

/**
 * 引用计数状态标签账本（替代 GAS 的 LooseGameplayTagCountMap）。
 *
 * 解决痛点：
 * 原生 FGameplayTagContainer 仅记录布尔存在性——当一支军团同时获得“树林地形隐蔽”和“军师技浓雾隐蔽”两个同标签来源时，
 * 走出树林若直接 RemoveTag 会错误剥夺仍在生效的浓雾隐蔽。
 * 本账本通过精确叠加计数（AddTag +N / RemoveTag -N，归零才真正移除）彻底解决多源同状态生命周期冲突。
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFTagCountLedger
{
	GENERATED_BODY()

public:
	/** 按 Tag 名称字典序严格升序维护的活跃标签计数表。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|Tags")
	TArray<FWSFTagCountEntry> Entries;

public:
	/** 增加指定 Tag 的引用计数（DeltaCount 必须 > 0），返回增加后的最新层数。 */
	int32 AddTag(const FGameplayTag& Tag, int32 DeltaCount = 1);

	/** 扣减指定 Tag 的引用计数（DeltaCount 必须 > 0）；扣至 <= 0 时自动移除条目并返回 0。 */
	int32 RemoveTag(const FGameplayTag& Tag, int32 DeltaCount = 1);

	/** 无视当前叠加层数，强制彻底清除某个指定 Tag。 */
	bool ClearTag(const FGameplayTag& Tag);

	/** 清空账本中所有标签计数。 */
	void Reset() { Entries.Reset(); }

	/** 查询指定 Tag 的精确叠加层数（未持有则返回 0，二分查找 O(log N)）。 */
	int32 GetTagCount(const FGameplayTag& Tag) const;

	/** 是否持有指定 Tag（精确匹配，层数 > 0）。 */
	bool HasTagExact(const FGameplayTag& Tag) const { return GetTagCount(Tag) > 0; }

	/** 是否持有匹配给定父级/自身层级关系的任意活跃 Tag（例如传入 WSF.Element 可匹配处于活跃态的 WSF.Element.Fire）。 */
	bool HasTagMatching(const FGameplayTag& ParentOrExactTag) const;

	/** 当前活跃的不同 Tag 种类数。 */
	int32 NumActiveTags() const { return Entries.Num(); }

	/** 导出为引擎标准 FGameplayTagContainer 快照（便于与外部资产过滤条件对接）。 */
	FGameplayTagContainer BuildTagContainer() const;

	/** 将账本内所有有序标签与计数写入确定性状态指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};

/** 确定性有序资源账本单条记录。 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFResourceEntry
{
	GENERATED_BODY()

	/** 资源类型标签（如粮草、金钱、铁矿、兵源、军师策力点等，完全题材无关）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Resources")
	FGameplayTag ResourceTag;

	/** 当前资源64位整数存量（避免后期大数值溢出与浮点舍入误差）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Resources")
	int64 Amount = 0;
};

/**
 * 题材无关的确定性 64 位整数资源账本（按 FGameplayTag 字典序有序存储）。
 * 适用于战略大地图势力国库、城池仓库、行军军团随军辎重及战前军师技策力消耗结算。
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFResourceLedger
{
	GENERATED_BODY()

public:
	/** 手工填表时须使用有效标签，按 ResourceTag 全名字典序严格升序排列。优先用 SetBalance 维护顺序。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Resources")
	TArray<FWSFResourceEntry> Entries;

public:
	/** 获取指定资源当前余额（不存在时返回 0）。 */
	int64 GetBalance(const FGameplayTag& ResourceTag) const;

	/** 直接设定指定资源余额。 */
	void SetBalance(const FGameplayTag& ResourceTag, int64 NewValue);

	/**
	 * 增减指定资源余额（内置 64 位整数上下溢饱和保护）：
	 * @param bClampZero 为 true 时若扣减后小于 0 则自动钳制归零（适用于灾害损耗）；支付开销请使用原子校验的 TrySpend。
	 */
	int64 AddBalance(const FGameplayTag& ResourceTag, int64 Delta, bool bClampZero = true);

	/** 清空所有资源记录。 */
	void Reset() { Entries.Reset(); }

	/** 检查单一资源是否足以支付指定开销（Cost <= 0 恒视为可负担）。 */
	bool CanAfford(const FGameplayTag& ResourceTag, int64 Cost) const;

	/** 先检查双方条目。标签无效、重复或乱序时拒绝整包。合法清单只检查正数开销，空包可支付。 */
	bool CanAffordAll(const FWSFResourceLedger& CostBundle) const;

	/** 尝试原子扣除单一资源；余额不足时返回 false 且分毫不扣。 */
	bool TrySpend(const FGameplayTag& ResourceTag, int64 Cost);

	/** 用 CanAffordAll 预检后一次提交。条目非法或余额不足时返回 false，不写入任何条目。 */
	bool TrySpendAll(const FWSFResourceLedger& CostBundle);

	/** 按条目原顺序写入状态指纹，不修正手工输入。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};

/**
 * 属性修饰器六阶段七运算类型枚举。
 *
 * 标准确定性求值管线：
 * 1. 若存在未过期的 `Override` 修饰器：取 `Priority` 最高者（同优先级取栈中最后压入者）作为覆写值，最后经调用方物理安全底线 `MinClamp` 保护后返回；
 * 2. 若不存在 `Override` 修饰器，依次执行以下算术与上下限钳制阶段：
 *    - 阶段 A~D（算术合成）：
 *      `Raw = (Base + SumFlatAdd) * Max(0.0f, 1.0f + SumPercentAdd) * ProductFinalMultiply + SumFinalFlatAdd`
 *    - 阶段 E（动态上下限钳制 `ClampMin` / `ClampMax`）：
 *      按 `Priority` 从低到高分层应用：同一优先级层内多条 `ClampMin` 取最大下界、多条 `ClampMax` 取最小上界；
 *      若同层出现 `TierMin > TierMax` 矛盾，按栈中后压入者胜出；高优先级层的保底或封顶自然裁决覆盖低优先级层的越界约束；
 *    - 阶段 F（物理安全底线）：`Final = Max(MinClamp, ClampedValue)`。
 */
UENUM(BlueprintType)
enum class EWSFModifierOp : uint8
{
	/** 内层基础固定值加减（+X，吃后续百分比放大与终乘，例如宝物武器 +15 武力）。 */
	FlatAdd       UMETA(DisplayName = "Flat Add (基础固定加减 +X)"),

	/** 同乘区百分比累加（+X%，例如官职 +20% 与阵型 +10% 合并为 1.30 倍）。 */
	PercentAdd    UMETA(DisplayName = "Additive Percent (累加百分比 +X%)"),

	/** 独立终乘倍率（*X，例如暴雨泥泞移速 *0.75）。 */
	FinalMultiply UMETA(DisplayName = "Final Multiplier (独立终乘 *X)"),

	/** 终段固定值加减（+X，在所有百分比与独立乘区之后生效，不受倍率放大或缩水，例如城墙最终固定减伤 +8）。 */
	FinalFlatAdd  UMETA(DisplayName = "Final Flat Add (终段固定加减 +X)"),

	/** 动态保底下限（>= X，例如死战不退士气保底不低于 25、水师涉水移速保底不低于 240；与 ClampMax 冲突时按 Priority 裁决）。 */
	ClampMin      UMETA(DisplayName = "Clamp Min (动态保底下限 >=X)"),

	/** 动态封顶上限（<= X，例如子夜大雾全场视野封顶不超过 600、泥沼限速不超过 200；与 ClampMin 冲突时按 Priority 裁决）。 */
	ClampMax      UMETA(DisplayName = "Clamp Max (动态封顶上限 <=X)"),

	/** 硬控/规则强制覆写（= X，最高裁决级，按 Priority 裁决，例如冰封定身强制移速 = 0）。 */
	Override      UMETA(DisplayName = "Override (强制覆写 =X)")
};

/**
 * 轻量化、可存档序列化、绑定纯整数逻辑帧生命周期的属性修饰器条目（零 UObject / 零 GC 开销，彻底替代 GAS UGameplayEffect）。
 * 注意：前 4 个成员变量顺序严格保持 { SourceTag, AttributeTag, Operation, Magnitude }，兼容简写聚合初始化。
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFAttributeModifier
{
	GENERATED_BODY()

	/** 修饰器来源标签（标识装备槽位、官职爵位、武将特质、天气环境或阵型技能 Buff，支持按来源批量剥离）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Attributes")
	FGameplayTag SourceTag;

	/** 目标属性标签（如 WSF.Attr.Hero.Command、WSF.Attr.Hero.MoveSpeed 等）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Attributes")
	FGameplayTag AttributeTag;

	/** 修饰运算阶段。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Attributes")
	EWSFModifierOp Operation = EWSFModifierOp::FlatAdd;

	/** 修饰数值（FlatAdd/FinalFlatAdd 填加减值；PercentAdd 填 +0.20f 代表 +20%；FinalMultiply 填 0.85f；ClampMin/ClampMax/Override 填目标阈值）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Attributes")
	float Magnitude = 0.0f;

	/**
	 * 纯整数到期逻辑帧号（绑定 FWSFFixedStepAccumulator::CurrentTickIndex 或大地图 TotalElapsedPhases）：
	 * - `< 0`（默认 -1）表示永久生效（如装备、被动特质、常驻地形光环）；
	 * - `>= 0` 表示限时 Buff，当传入的 `CurrentTick >= ExpireAtTick` 时自动失效，彻底根除浮点倒计时累积误差。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Attributes")
	int64 ExpireAtTick = -1;

	/** 可选的修饰器实例唯一句柄号（INDEX_NONE 表示未分配独立实例号，分配后可按 ID 精确单条移除）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Attributes")
	int32 ModifierId = INDEX_NONE;

	/**
	 * 规则冲突裁决优先级（同时服务于 Override 多重覆写裁决，以及 ClampMin 与 ClampMax 互相矛盾时的保底/封顶胜出裁决）：
	 * 数值越大优先级越高；优先级相同时，修饰器栈中后添加者覆盖先添加者。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Attributes")
	int32 Priority = 0;

public:
	/** 判断本修饰器在给定整数帧号 CurrentTick 下是否已经到期失效（CurrentTick < 0 时视作不做时间过滤）。 */
	constexpr bool IsExpiredAtTick(int64 CurrentTick) const
	{
		return (CurrentTick >= 0) && (ExpireAtTick >= 0) && (CurrentTick >= ExpireAtTick);
	}

	/** 静态工厂：快速构造一条内层基础固定值加减修饰器（吃百分比缩放）。 */
	static FWSFAttributeModifier MakeFlat(
		const FGameplayTag& InSourceTag,
		const FGameplayTag& InAttributeTag,
		float InDelta,
		int64 InExpireAtTick = -1,
		int32 InModifierId = INDEX_NONE);

	/** 静态工厂：快速构造一条百分比累加修饰器。 */
	static FWSFAttributeModifier MakePercentAdd(
		const FGameplayTag& InSourceTag,
		const FGameplayTag& InAttributeTag,
		float InPercentDelta,
		int64 InExpireAtTick = -1,
		int32 InModifierId = INDEX_NONE);

	/** 静态工厂：快速构造一条独立终乘修饰器。 */
	static FWSFAttributeModifier MakeFinalMultiply(
		const FGameplayTag& InSourceTag,
		const FGameplayTag& InAttributeTag,
		float InMultiplier,
		int64 InExpireAtTick = -1,
		int32 InModifierId = INDEX_NONE);

	/** 静态工厂：快速构造一条终段固定值加减修饰器（不吃百分比与终乘缩放）。 */
	static FWSFAttributeModifier MakeFinalFlat(
		const FGameplayTag& InSourceTag,
		const FGameplayTag& InAttributeTag,
		float InFinalDelta,
		int64 InExpireAtTick = -1,
		int32 InModifierId = INDEX_NONE);

	/** 静态工厂：快速构造一条带裁决优先级的动态保底下限修饰器（>= InMinBound）。 */
	static FWSFAttributeModifier MakeClampMin(
		const FGameplayTag& InSourceTag,
		const FGameplayTag& InAttributeTag,
		float InMinBound,
		int32 InPriority = 0,
		int64 InExpireAtTick = -1,
		int32 InModifierId = INDEX_NONE);

	/** 静态工厂：快速构造一条带裁决优先级的动态封顶上限修饰器（<= InMaxBound）。 */
	static FWSFAttributeModifier MakeClampMax(
		const FGameplayTag& InSourceTag,
		const FGameplayTag& InAttributeTag,
		float InMaxBound,
		int32 InPriority = 0,
		int64 InExpireAtTick = -1,
		int32 InModifierId = INDEX_NONE);

	/** 静态工厂：快速构造一条带裁决优先级的强制覆写修饰器（= InOverrideValue）。 */
	static FWSFAttributeModifier MakeOverride(
		const FGameplayTag& InSourceTag,
		const FGameplayTag& InAttributeTag,
		float InOverrideValue,
		int32 InPriority = 0,
		int64 InExpireAtTick = -1,
		int32 InModifierId = INDEX_NONE);

	/** 将修饰器完整状态写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};

/** 确定性有序基础属性单条记录。 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFAttributeBaseEntry
{
	GENERATED_BODY()

	/** 属性标识标签。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Attributes")
	FGameplayTag AttributeTag;

	/** 该属性的裸基础数值。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Attributes")
	float BaseValue = 0.0f;
};
  
/**
 * 题材无关的确定性属性表与零堆分配修饰器栈求值器（服务于武将、兵种模板与运行时军团）。
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFAttributeSetData
{
	GENERATED_BODY()

public:
	/** 按 AttributeTag 名称字典序严格升序维护的基础属性表。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Attributes")
	TArray<FWSFAttributeBaseEntry> BaseEntries;

public:
	/** 读取指定属性的基础值（未配置时返回 DefaultValue，二分查找 O(log N)）。 */
	float GetBaseValue(const FGameplayTag& AttributeTag, float DefaultValue = 0.0f) const;

	/** 设置或新增指定属性的基础值（自动保持字典序有序）。 */
	void SetBaseValue(const FGameplayTag& AttributeTag, float Value);

	/** 是否显式配置了指定属性的基础值。 */
	bool HasAttribute(const FGameplayTag& AttributeTag) const;

	/** 清空所有基础属性。 */
	void Reset() { BaseEntries.Reset(); }

	/**
	 * 结合当前激活的修饰器栈，零内存分配地求值目标属性最终值。
	 * @param AttributeTag     目标属性标签
	 * @param ActiveModifiers  当前挂载在实体上的修饰器只读视图
	 * @param DefaultBaseValue 若基础表未登记该属性时的回退基础值
	 * @param MinClamp         最终结果保底下限（默认 0.0f）
	 * @param CurrentTick      当前纯整数逻辑帧号（传入 >= 0 时自动跳过所有 ExpireAtTick <= CurrentTick 的到期修饰器）
	 */
	float EvaluateAttribute(
		const FGameplayTag& AttributeTag,
		TConstArrayView<FWSFAttributeModifier> ActiveModifiers,
		float DefaultBaseValue = 0.0f,
		float MinClamp = 0.0f,
		int64 CurrentTick = -1) const;

	/** 静态无状态六阶段修饰器栈求值核心（严格启用 IEEE-754 确定性浮点契约，零堆内存分配）。 */
	static float EvaluateModifierStack(
		float BaseValue,
		const FGameplayTag& AttributeTag,
		TConstArrayView<FWSFAttributeModifier> ActiveModifiers,
		float MinClamp = 0.0f,
		int64 CurrentTick = -1);

	/**
	 * 保序清理修饰器数组中所有在 CurrentTick 已到期的限时修饰器，返回本次清理移除的条目数。
	 * 使用 RemoveAll（稳定保序压缩，绝不使用会打乱末尾元素顺序的 RemoveAtSwap！），确保同优先级 Override 的先后入栈次序永不漂移。
	 */
	static int32 PruneExpiredModifiers(TArray<FWSFAttributeModifier>& InOutModifiers, int64 CurrentTick);

	/** 保序移除来自指定 SourceTag（支持精确或子层级匹配）的所有修饰器，返回移除条数。 */
	static int32 RemoveModifiersBySource(
		TArray<FWSFAttributeModifier>& InOutModifiers,
		const FGameplayTag& SourceTag,
		bool bExactMatchOnly = true);

	/** 保序移除指定 ModifierId 的修饰器实例，返回移除条数。 */
	static int32 RemoveModifierById(TArray<FWSFAttributeModifier>& InOutModifiers, int32 ModifierId);

	/** 将全部基础属性按确定性字典序写入状态指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};
