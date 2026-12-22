// Copyright WarSim Team. All Rights Reserved.

#include "Tags/WSFUnitTags.h"
#include "Determinism/WSFFloatDeterminism.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


namespace WSFTags::Status
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Empowered, "WSF.Status.Empowered", "技能属性强化");
}

namespace WSFTags::MoveType
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Infantry, "WSF.MoveType.Infantry", "徒步步兵移动介质：全地形适应性均衡，可攀爬斜坡与涉浅滩");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Cavalry,  "WSF.MoveType.Cavalry",  "骑乘战马移动介质：开阔地高速高冲量，深水与泥沼严重受限，可踏冰过河");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Aquatic,  "WSF.MoveType.Aquatic",  "两栖/水军移动介质：深水畅行无涉水惩罚");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Siege,    "WSF.MoveType.Siege",    "重型攻城器械移动介质：大体积低转向，受斜坡与窄口通行半径严格约束");
}

namespace WSFTags::Capability
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Move, "WSF.Capability.Movement.Move", "主动移动");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Turn, "WSF.Capability.Movement.Turn", "转向");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Target, "WSF.Capability.Targeting.Select", "选择目标");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Follow, "WSF.Capability.Movement.Follow", "跟随与返回阵型槽位");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Melee, "WSF.Capability.Combat.Melee", "近战攻击");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Ranged, "WSF.Capability.Combat.Ranged", "远程攻击");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(MovingFire, "WSF.Capability.Combat.MovingFire", "移动射击，需同时具备远程攻击能力");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Charge, "WSF.Capability.Movement.Charge", "冲锋接敌");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Brace, "WSF.Capability.Defense.Brace", "驻定架枪");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Shield, "WSF.Capability.Defense.RaiseShield", "举盾防御");
}

namespace WSFTags::Troop
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Infantry, "WSF.Troop.Infantry", "常规近战步兵（刀盾/重甲步兵）");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Spear,    "WSF.Troop.Spear",    "长柄反骑步兵（长枪/戟兵）：驻定结阵时具备极高接地抗冲质量壁垒");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Cavalry,  "WSF.Troop.Cavalry",  "冲击/突击骑兵：高机动侧翼包抄与冲锋践踏破阵");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Ranged,   "WSF.Troop.Ranged",   "远程投射部队（弓兵抛射越障 / 弩兵平射高穿透）");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Siege,    "WSF.Troop.Siege",    "攻城与重型器械部队（投石车 / 冲车 / 井阑）");
}

namespace WSFTags::Skill::Category
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(AdvisorStratagem, "WSF.Skill.Category.AdvisorStratagem", "战前军师技：布阵阶段施放，改写天时风向、地利陷阱、夜战视野或全局阵法");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(HeroActive,       "WSF.Skill.Category.HeroActive",       "战中主动武将技：瞄准时触发 0.1x 战术子弹时间，执行破阵杀伤与环境元素联动");
}

namespace WSFTags::State
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Concealed,   "WSF.State.Concealed",   "隐蔽潜伏态：支持林地掩护与军师技雾隐多源引用计数叠加");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Braced,      "WSF.State.Braced",      "驻定结阵迎敌态：原地锁定锚点并成倍放大抗冲锋物理质量");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Routing,     "WSF.State.Routing",     "动摇溃逃态：士气跌破阈值，脱离阵型向己方底线溃散");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Immobilized, "WSF.State.Immobilized", "硬控定身态：冰封或陷阵导致移速被强制覆写归零");
}

namespace WSFTags::Attr::Hero
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Command,      "WSF.Attr.Hero.Command",      "统率：决定麾下军团攻防加成、阵型维持力与主将压阵稳军心光环强度");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Martial,      "WSF.Attr.Hero.Martial",      "武力：决定主将近战拼杀伤害、破阵冲击力与外功型武将技倍率");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Intellect,    "WSF.Attr.Hero.Intellect",    "智力：决定军师技策力上限、计略强度与火水风元素技能持续时间");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(MaxHealth,    "WSF.Attr.Hero.MaxHealth",    "最大生命值/体魄上限");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(AttackDamage, "WSF.Attr.Hero.AttackDamage", "基础单次攻击伤害");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Armor,        "WSF.Attr.Hero.Armor",        "护甲减伤属性");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(MoveSpeed,    "WSF.Attr.Hero.MoveSpeed",    "基础移动速度（cm/s）");
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
