"""Print the SDL3 realtime activity dispatch audit as Markdown (UTF-8)."""

import json
import re
from collections import Counter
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
    "直接执行": "PICKUP DROP STASH WIELD WEAR INSERT_ITEM REALTIME_DOOR",
    "工具改装与枪械配件装卸": "TOOLMOD_ADD GUNMOD_ADD GUNMOD_REMOVE",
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
    "健身（四档强度，所选时长按倍率换算）": "WORKOUT_LIGHT WORKOUT_MODERATE WORKOUT_ACTIVE WORKOUT_HARD",
    "建造（按蓝图、工具和已完工比例结算）": "BUILD",
    "车辆作业（安装、拆卸及维修等）": "VEHICLE",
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
    "扎根计工时，后续探索按日历": "TREE_COMMUNION",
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
    "瞄准走实时战斗输入，原版活动无独立实时入口": "AIM MORTAR_AIMING",
}


def timing(key, route):
    if route.startswith("仅 NPC"):
        return "NPC 专用"
    if key in {"ACT_WAIT", "ACT_WAIT_WEATHER", "ACT_WAIT_STAMINA", "ACT_TRY_SLEEP",
               "ACT_OPERATION", "ACT_CBM_SURGERY"}:
        return "睡眠、麻醉或等待"
    if key in {"ACT_AIM", "ACT_MORTAR_AIMING", "ACT_PULL_CREATURE", "ACT_SPELLCASTING"}:
        return "战斗"
    if key in {"ACT_AUTODRIVE", "ACT_TRAVELLING", "ACT_GLIDE"}:
        return "移动"
    if key in {"ACT_RELOAD", "ACT_TREE_COMMUNION", "ACT_MOVE_ITEMS"}:
        return "分阶段或按目标"
    if route.startswith(("直接执行", "立即执行")):
        return "即时"
    if route.startswith(("实时界面", "原版选点")) or key in {"ACT_MODERN_2D_INTERACT", "ACT_FETCH_REQUIRED"}:
        return "界面或任务调度"
    return "互动与工作"


def definitions():
    counts = Counter()
    for folder in ("json", "mods"):
        for path in sorted((ROOT / "data" / folder).rglob("*.json")):
            raw = path.read_bytes()
            if folder == "mods" and b'activity_type' not in raw:
                continue
            rows = json.loads(raw)
            for row in rows if isinstance(rows, list) else [rows]:
                if not isinstance(row, dict):
                    continue
                kind = row.get("type")
                if kind == "activity_type":
                    yield path, row
                elif folder == "json" and kind in ("recipe", "uncraft", "construction"):
                    counts[kind] += 1
                if folder == "json" and "use_action" in row:
                    counts["use_action"] += 1
    for name, count in sorted(counts.items()):
        yield None, (name, count)


def move_sites():
    # These are source references, including non-player code and refunds.
    pattern = re.compile(r"\b(?:mod_moves|set_moves)\s*\(")
    for file in sorted((ROOT / "src").glob("*.cpp")):
        lines = file.read_text(encoding="utf-8").splitlines()
        sites = [str(i) for i, line in enumerate(lines, 1)
                 if pattern.search(line.split("//", 1)[0])]
        if sites:
            yield file.name, sites


def main():
    data, mods, counts = [], [], {}
    for path, record in definitions():
        if path is None:
            counts[record[0]] = record[1]
        elif path.is_relative_to(ROOT / "data/mods"):
            mods.append((path.relative_to(ROOT / "data/mods"), record))
        else:
            data.append(record)
    actors = registry("activity_actor.cpp", "deserialize_functions")
    turns = registry("activity_handlers.cpp", "do_turn_functions")
    finishes = registry("activity_handlers.cpp", "finish_functions")
    paths = {"ACT_" + key: route for route, keys in routes.items() for key in keys.split()}
    missing = {a["id"] for a in data} - paths.keys()
    if missing:
        raise ValueError(f"请核对新增活动的实际执行路径 {sorted(missing)}")
    totals = Counter(timing(a["id"], paths[a["id"]]) for a in data)
    print("# CDDA 现代实时制互动耗时清单\n")
    print("## 结算规则\n")
    print("单人和联机均使用世界倍率，默认 10 倍，可选 1–100 倍。按角色速度、工具和现场条件计算原工时。"
          "原工时不足 2 现实秒可在首个模拟步结算，达到 2 现实秒的工作按原工时除以倍率，最低 2 现实秒。"
          "可协作的任务继续计入帮手。已开工任务的最后两秒不会重新判定为短动作。\n")
    print("开关门、拾取、放下及指定转移沿用即时操作。拖运按搬运工时，枪械弹药装填走战斗节奏，"
          "设备换电池走互动工时。等待 NPC 提供理发等服务属于互动。地形砸击属于工作。"
          "普通移动、战斗、睡眠和等待维持原节奏，麻醉患者跟随睡眠日历。机器无人值守的运行时间不变。\n")
    print("## 耗时示例（单人，无助手，单位为现实秒）\n")
    print("游戏内一天对应的现实分钟数不参与互动换算。菜单预估与工作倒计时按现实秒显示，"
          "有小数时向上显示到十分之一秒。任务暂停、中断或协作人数变化可能改变实际完成时间。\n")
    print("| 原工时 | 1 倍 | 10 倍 | 100 倍 |\n|---|---|---|---|")
    for seconds in (1.99, 2, 10, 30, 60, 600, 3600):
        cells = ["即时" if seconds < 2 else f"{max(2, seconds / rate):g} 秒" for rate in (1, 10, 100)]
        print(f"| {seconds} 秒 | " + " | ".join(cells) + " |")
    print(f"\n## 原版及本分支的 {len(data)} 个活动定义\n")
    print("、".join(f"{key} {n} 项" for key, n in totals.items()) + "。\n")
    print(f"原版数据还有 {counts['recipe']} 条配方、{counts['uncraft']} 条拆解定义、"
          f"{counts['construction']} 条建造定义、{counts['use_action']} 条含 use_action 的定义。"
          "这些是原始数据条数，包含继承和抽象定义，不能与活动数相加。具体时长随角色、批量和环境变化。\n")
    print("| 活动 | 计时类别 | 原生依据 | 实时执行路径 | 原生处理器 |")
    print("|---|---|---|---|---|")
    for act in data:
        key = act["id"]
        names = [reg[key] for reg in (actors, turns, finishes) if key in reg]
        names.extend(act[k] for k in ("do_turn_eoc", "completion_eoc") if k in act)
        handlers = ", ".join(names)
        route = paths[key]
        print(f"| {key} | {timing(key, route)} | {act.get('based_on', 'speed')} | {route} | {handlers or '—'} |")
    print(f"\n## 随附模组中的 {len(mods)} 条活动定义（{len({a['id'] for _, a in mods})} 个不同 ID）\n")
    print("单独列出，含测试数据和不同模组的同名定义。实际启用内容由世界模组决定。"
          "无原生处理器的纯 JSON 时间任务按倍率推进，每轮回调逐工作秒执行，完成回调只结算一次。\n")
    print("| 来源 | 活动 | 原生依据 | 每轮回调 | 完成回调 |\n|---|---|---|---|---|")
    for path, act in mods:
        print(f"| {path.as_posix()} | {act['id']} | {act.get('based_on', 'speed')} | "
              f"{act.get('do_turn_eoc', '—')} | {act.get('completion_eoc', '—')} |")
    actions = re.findall(r"^\s*ACTION_(\w+)", (ROOT / "src/action.h").read_text(encoding="utf-8"), re.M)
    print(f"\n## 输入入口核查（{len(actions)} 个 ACTION 枚举，含界面及调试项）\n")
    print("每个输入可能打开界面、选择目标或创建多个活动。下面按入口列出，实际扣时按上表的活动或直接行动点计算。\n")
    groups = {
        "门与物品转移": "OPEN CLOSE PICKUP PICKUP_ALL DROP DIR_DROP INSERT_ITEM GRAB HAUL HAUL_TOGGLE",
        "环境、设备与交互": "EXAMINE EXAMINE_AND_PICKUP CHAT SMASH ZONES LOOT USE USE_WIELDED BIONICS MUTATIONS ITEMACTION",
        "装备与个人活动": "WEAR TAKE_OFF EAT OPEN_CONSUME READ WIELD SORT_ARMOR WORKOUT",
        "生产及加工": "BUTCHER CRAFT RECRAFT LONGCRAFT CONSTRUCT DISASSEMBLE MEND",
        "装卸（按目标区分）": "RELOAD_ITEM RELOAD_WEAPON RELOAD_WIELDED UNLOAD UNLOAD_CONTAINER",
        "移动及驾驶": "CYCLE_MOVE CYCLE_MOVE_REVERSE RESET_MOVE TOGGLE_RUN TOGGLE_CROUCH TOGGLE_PRONE OPEN_MOVEMENT CONTROL_VEHICLE",
        "战斗": "FIRE FIRE_BURST AUTOATTACK CAST_SPELL RECAST_SPELL THROW THROW_WIELDED SELECT_FIRE_MODE SELECT_DEFAULT_AMMO PICK_STYLE",
        "睡眠和等待": "SLEEP WAIT PAUSE TIMEOUT",
    }
    seen = set()
    for group, names in groups.items():
        keys = [a for a in actions if a in names.split() or (group == "移动及驾驶" and a.startswith("MOVE_"))]
        seen.update(keys)
        print(f"- {group}（{len(keys)}） " + "、".join(keys))
    print("- 其余输入及菜单 " + "、".join(a for a in actions if a not in seen))
    sites = list(move_sites())
    print("\n## 不建立活动的操作与行动点核查索引\n")
    print("直接扣行动点的互动由 settle_interaction_moves 结算，联机队友指令按 interaction_delay 换算。"
          "界面选择本身不计时，选定后提交的工作按实际活动处理。跑步、驾驶、近战、射击和瞄准有独立时钟。\n")
    print(f"源码中 {len(sites)} 个 cpp 文件共 {sum(len(lines) for _, lines in sites)} 行出现 mod_moves 或 set_moves。"
          "下表供查漏，含 NPC、怪物、回合制、返还行动点和函数定义。行数不能当作玩家动作数。"
          "本清单为静态扫描和调度分类，没有逐项实机验证。运行 tools/realtime_activity_catalog.py 可重新生成。\n")
    print("| src 文件 | 行号 |\n|---|---|")
    for file, lines in sites:
        print(f"| {file} | {', '.join(lines)} |")


if __name__ == "__main__":
    main()
