"""Print the SDL3 realtime activity dispatch audit as Markdown (UTF-8)."""

import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def registry(file, name):
    text = (ROOT / "src" / file).read_text(encoding="utf-8")
    body = text.split(name + " = {", 1)[1].split("\n};", 1)[0]
    body = body.replace("realtime::door_activity_id()", "ACT_REALTIME_DOOR")
    body = re.sub(r'activity_id\( "(ACT_\w+)" \)', r'\1', body)
    entries = {}
    for key, handler in re.findall(r"\{\s*(ACT_\w+),\s*&?([\w:]+)", body):
        # The SDL3 branch precedes the non-tiles fallback.
        entries.setdefault(key, handler.removesuffix("::deserialize"))
    return entries


# Explicitly reviewed dispatch paths. An actor registration alone is not support.
routes = {
    "专项执行（磨坊、烟熏架、炭窑与晾谷架装卸）": "REALTIME_PROCESSOR",
    "专项执行（枫树采汁嘴与收集容器装卸）": "REALTIME_MAPLE",
    "专项执行（发酵桶与堆肥罐投料、完成与中断）": "REALTIME_VAT",
    "直接执行": "PICKUP DROP STASH WIELD WEAR INSERT_ITEM TOOLMOD_ADD REALTIME_DOOR",
    "指定转移即时执行，地面拖运逐件计时": "MOVE_ITEMS",
    "通用执行（日历）": "WAIT WAIT_WEATHER",
    "通用执行（固定工时）": "WAIT_NPC SOCIALIZE START_ENGINES MEASURE",
    "通用执行（结束 EOC）": "PHONE_RECOVERY_BASIC PHONE_RECOVERY_ADVANCED",
    "通用执行（逐工作秒 EOC）": "SALINE_INFUSE",
    "actor（日历）": "WAIT_STAMINA TRY_SLEEP",
    "actor（固定工时）": (
        "SHAVE HAIRCUT MEDITATE RELOAD PULP BLEED BUTCHER BUTCHER_FULL FIELD_DRESS SKIN "
        "QUARTER DISMEMBER DISSECT"
    ),
    "actor（收线）": "REEL_CABLE",
    "actor（普通容器可按整包、口袋、物品或数量取出固体，放置失败时保留原物）": "UNLOAD",
    "实时界面（仅连接菜单）": "INVOKE_ITEM",
    "actor（指定动物）": "SHEARING PLAY_WITH_PET MILK",
    "actor（便携建筑）": "TENT_PLACE TENT_DECONSTRUCT",
    "actor（单次开锁）": "LOCKPICK",
    "actor（单次手持工具）": "OXYTORCH HACKSAW BOLTCUTTING PRYING CHOP_TREE CHOP_LOGS CHOP_PLANKS",
    "actor（整套换装）": "OUTFIT_SWAP",
    "actor（限实时入口）": "READ FIRSTAID CONSUME",
    "actor（多设备浏览与导入、浏览后移动、单目标导出、逐个删除）": "E_FILE",
    "actor（现实秒）": "WORKOUT_LIGHT WORKOUT_MODERATE WORKOUT_ACTIVE WORKOUT_HARD",
    "专项执行": "BUILD VEHICLE",
    "专项执行（手动选料、工作台、连续制作、液体分装、完工后按份分装到多个车辆储罐、随机副产物、容量不足后恢复、编织与发声练习完成事件）": "CRAFT",
    "专项执行（师生共享工时）": "TRAIN TRAIN_TEACHER",
    "按角色行动时间施法，模拟步外选择目标和支付资源": "SPELLCASTING",
    "按工作秒研习法术（纸质书和电子书）": "STUDY_SPELL",
    "完整地图确认后转入同层连续寻路": "TRAVELLING",
    "专项执行（逐笔结算）": "ATM",
    "专项执行（地形与家具逐次砸击）": "BASH",
    "按角色行动时间准备，按实体选择拉拽目标": "PULL_CREATURE",
    "兼容旧活动计时（无独立下载入口）": "DATA_HANDLING",
    "按实体 ID 停用或切换机器人模式": "DISABLE",
    "设备入口按实体 ID 远程控制机器人": "ROBOT_CONTROL",
    "按工时推进对话等待": "GENERIC_EOC",
    "随睡眠日历推进对话手术": "CBM_SURGERY",
    "专项执行（同层区域搬运与归还）": "MOVE_LOOT TIDY_UP",
    "专项执行（区域普通固体卸货）": "UNLOAD_LOOT",
    "专项执行（同层家具）": "FURNITURE_MOVE",
    "专项执行（单次）": "DISASSEMBLE REPAIR_ITEM MEND_ITEM PLANT_SEED HARVEST CHURN CLEAR_RUBBLE OPEN_GATE",
    "actor（单点觅食）": "FORAGE",
    "专项执行（单点采掘）": "PICKAXE JACKHAMMER",
    "专项执行（生火）": "START_FIRE",
    "专项执行（单点钓鱼）": "FISH",
    "actor（车辆折叠与展开）": "VEHICLE_FOLD VEHICLE_UNFOLD",
    "actor（车辆载架装卸）": "BIKERACK_RACKING BIKERACK_UNRACKING",
    "actor（车辆接线）": "HOTWIRE_CAR",
    "立即执行（读档清理）": "MIGRATION_CANCEL",
    "按活动分钟结算（休闲）": "GAME GENERIC_GAME VIBE",
    "按日历扎根和逐分钟探索": "TREE_COMMUNION",
    "actor（批量拆解回收）": "LONGSALVAGE",
    "actor（清洁区单点）": "MOP",
    "原版选点与连续寻路（清洁区）": "MULTIPLE_MOP",
    "原版选点与连续寻路（区域钓鱼）": "MULTIPLE_FISH",
    "仅 NPC（按实体 ID 寻找坐骑）": "FIND_MOUNT",
    "仅 NPC（连续阅读与章节学习）": "MULTIPLE_READ",
    "仅 NPC（半成品队列与工具结算）": "MULTIPLE_CRAFT",
    "原版选点与连续寻路（车辆作业）": "VEHICLE_REPAIR VEHICLE_DECONSTRUCTION",
    "原版选点与连续寻路（采矿及木工）": "MULTIPLE_MINE MULTIPLE_CHOP_TREES MULTIPLE_CHOP_PLANKS",
    "专项执行（采矿、木工、农田地面取物）": "FETCH_REQUIRED",
    "原版选点与连续寻路（蓝图建造）": "MULTIPLE_CONSTRUCTION",
    "原版选点与连续寻路（拆解）": "MULTIPLE_DIS",
    "原版选点与连续寻路（尸体处理）": "MULTIPLE_BUTCHER",
    "原版选点与连续寻路（农田）": "MULTIPLE_FARM",
    "专项执行（逐株施肥）": "FERTILIZE_PLOT",
    "actor（单件与批量加热）": "HEATING",
    "actor（批量洗涤）": "WASH",
    "actor（逐本扫描）": "EBOOKSAVE",
    "按工时推进设备操作并复核目标": "HACKING",
    "actor（保险柜）": "CRACKING",
    "actor（配方抄写）": "BINDER_COPY_RECIPE",
    "专项执行（手摇充电）": "HAND_CRANK",
    "专项执行（容器、车辆储罐、水源、储液桶和地面，按工作秒转移）": "FILL_LIQUID",
    "实时界面（原版穿戴层次）": "ARMOR_LAYERS",
    "实时界面（食用与分类选择）": "EAT_MENU CONSUME_FOOD_MENU CONSUME_DRINK_MENU CONSUME_MEDS_MENU",
    "专项执行（智能菜单走近后互动）": "MODERN_2D_INTERACT",
    "专项执行（2D 同层地面自动驾驶）": "AUTODRIVE",
    "专项执行（连续滑翔与逐层下降）": "GLIDE",
    "按日历推进手术并在中点结算": "OPERATION",
    "需专门适配": "AIM",
}


def main():
    data = json.loads((ROOT / "data/json/player_activities.json").read_text(encoding="utf-8"))
    actors = registry("activity_actor.cpp", "deserialize_functions")
    turns = registry("activity_handlers.cpp", "do_turn_functions")
    finishes = registry("activity_handlers.cpp", "finish_functions")
    paths = {"ACT_" + key: route for route, keys in routes.items() for key in keys.split()}
    print("# P32 原版活动调度清单\n")
    print(f"共 {len(data)} 项。由 tools/realtime_activity_catalog.py 读取 JSON 和 C++ 注册表生成。")
    print("执行路径按 realtime_player_simulation.cpp、fp3d_realtime_world.cpp 和 npcmove.cpp 人工标注，仅表示已有活动能否推进。")
    print("入口、读档、完成和中断均待实测。未支持指该活动 ID 未接入玩家调度，")
    print("同类操作可能已有独立实时实现，例如驾驶、行走、穿戴和瞄准。")
    print("需专门适配的条目也未计为完成。未扫描 Mod 自定义活动。\n")
    print("| 活动 | based_on | 注册的原生 actor 或回调 | 实时调度（默认玩家） |")
    print("|---|---|---|---|")
    for act in data:
        key = act["id"]
        names = [reg[key] for reg in (actors, turns, finishes) if key in reg]
        names.extend(act[k] for k in ("do_turn_eoc", "completion_eoc") if k in act)
        handlers = ", ".join(names)
        default = "需专门适配" if key.startswith("ACT_MULTIPLE_") else "未支持"
        print(f"| {key} | {act.get('based_on', '默认')} | {handlers or '—'} | {paths.get(key, default)} |")


if __name__ == "__main__":
    main()
