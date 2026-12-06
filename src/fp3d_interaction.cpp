#include "fp3d_interaction.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <utility>
#include "activity_actor.h"
#include "avatar.h"
#include "character_id.h"
#include "creature_tracker.h"
#include "fp3d_input.h"
#include "fp3d_inventory.h"
#include "fp3d_journal.h"
#include "fp3d_modern_ui.h"
#include "fp3d_compositor.h"
#include "fp3d_player_actions.h"
#include "fp3d_quick_menu.h"
#include "fp3d_snapshot.h"
#include "game.h"
#include "enums.h"
#include "flag.h"
#include "magic_enchantment.h"
#include "gun_mode.h"
#include "iexamine.h"
#include "item.h"
#include "item_location.h"
#include "json.h"
#include "map.h"
#include "mapdata.h"
#include "submap.h"
#include "messages.h"
#include "monster.h"
#include "mtype.h"
#include "npc.h"
#include "popup.h"
#include "ranged.h"
#include "translations.h"
#include "vehicle.h"
#include "veh_type.h"
namespace fp3d_interaction
{
namespace
{
std::optional<request> arrived_2d_action;
std::optional<action_id> pending_direction_action;
bool matches_target( const fp3d_targeting::target &target, const avatar &you, const map &here );

enum class pipe_end { none, bottom, roof };

// Downspouts are native CLIMBABLE terrain, not stairs.  Keep the E-wheel
// separate so its requests still enter the original climb safety checks.
pipe_end downspout_end( const map &here, const tripoint_bub_ms &p )
{
    const std::string id = here.ter( p ).id().str();
    if( id == "t_gutter_downspout" || id == "t_vitrified_downspout" ) {
        return pipe_end::bottom;
    }
    if( id == "t_gutter_drop" || id == "t_vitrified_gutter_drop" ) {
        return pipe_end::roof;
    }
    return pipe_end::none;
}

class approach_activity : public activity_actor
{
    public:
        std::string action;
        std::string command;
        tripoint_abs_ms target;
        tripoint_abs_ms arrival;
        ter_str_id terrain;
        furn_str_id furniture;
        std::optional<character_id> person;
        std::string monster_type;
        weak_ptr_fast<monster> creature;
        int saved_monster = -1;
        std::optional<tripoint_abs_ms> vehicle_origin;
        int vehicle_part = -1;
        std::string vehicle_part_id;
        point vehicle_mount;

        approach_activity() = default;
        approach_activity( const fp3d_quick_menu::entry &choice, const tripoint_bub_ms &p,
                           const tripoint_bub_ms &destination, map &here,
                           const fp3d_targeting::target *picked ) :
            action( action_ident( choice.action ) ), command( choice.command ? choice.command : "" ),
            target( here.get_abs( p ) ), arrival( here.get_abs( destination ) ),
            terrain( here.ter( p ).id() ), furniture( here.furn( p ).id() ) {
            if( const auto *person_at_target = get_creature_tracker().creature_at<npc>( p ) ) {
                person = person_at_target->getID();
            }
            if( const auto *mon = get_creature_tracker().creature_at<monster>( p ) ) {
                creature = g->shared_from( *mon );
                monster_type = mon->type->id.str();
            }
            if( const auto vp = here.veh_at( p ) ) {
                vehicle_origin = vp->vehicle().pos_abs();
            }
            if( picked && picked->type == fp3d_targeting::kind::vehicle ) {
                vehicle_part = picked->vehicle_part;
                vehicle_part_id = picked->id;
                vehicle_mount = point( picked->vehicle_mount_x, picked->vehicle_mount_y );
            }
        }
        const activity_id &get_type() const override {
            static const activity_id id( "ACT_MODERN_2D_INTERACT" );
            return id;
        }
        std::unique_ptr<activity_actor> clone() const override {
            return std::make_unique<approach_activity>( *this );
        }
        void start( player_activity &act, Character &who ) override {
            act.set_to_null();
            arrived_2d_action.reset();
            if( !who.is_avatar() || who.pos_abs() != arrival ||
                ( fp3d_compositor::controls() != fp3d_input::mode::modern_2d &&
                  !fp3d_compositor::overhead() ) ) {
                return;
            }
            avatar &you = get_avatar();
            map &here = get_map();
            const auto p = here.get_bub( target );
            if( !here.inbounds( p ) || here.ter( p ).id() != terrain ||
                here.furn( p ).id() != furniture ) {
                return;
            }
            if( person ) {
                const auto *person_at_target = get_creature_tracker().creature_at<npc>( p );
                if( !person_at_target || person_at_target->getID() != *person ) { return; }
            }
            if( !monster_type.empty() ) {
                auto original = creature.lock();
                if( !original && saved_monster >= 0 ) {
                    original = get_creature_tracker().from_temporary_id( saved_monster );
                }
                if( !original || original.get() != get_creature_tracker().creature_at<monster>( p ) ||
                    original->type->id.str() != monster_type ) {
                    return;
                }
            }
            const auto vp = here.veh_at( p );
            if( vehicle_origin ? !vp || vp->vehicle().pos_abs() != *vehicle_origin : !!vp ) {
                return;
            }
            std::optional<fp3d_targeting::target> part;
            if( vehicle_part >= 0 ) {
                part = fp3d_targeting::target{ you.pos_abs(), target, fp3d_targeting::kind::vehicle,
                                              vehicle_part_id, std::nullopt, vehicle_part, vehicle_origin,
                                              vehicle_mount.x, vehicle_mount.y };
            }
            const fp3d_quick_menu::entry choice{ "", "", look_up_action( action ),
                                                command.empty() ? nullptr : command.c_str() };
            arrived_2d_action = resolve_2d_choice( choice, p, you, here, part ? &*part : nullptr );
        }
        void do_turn( player_activity &act, Character & ) override {
            act.set_to_null();
        }
        void finish( player_activity &act, Character & ) override {
            act.set_to_null();
        }
        void serialize( JsonOut &out ) const override {
            out.start_object();
            out.member( "action", action );
            out.member( "command", command );
            out.member( "target", target );
            out.member( "arrival", arrival );
            out.member( "terrain", terrain );
            out.member( "furniture", furniture );
            out.member( "person", person );
            out.member( "monster_type", monster_type );
            const auto mon = creature.lock();
            const int monster_id = mon && get_creature_tracker().creature_at<monster>( target ) == mon.get() ?
                                   get_creature_tracker().temporary_id( *mon ) : saved_monster;
            out.member( "monster_id", monster_id );
            out.member( "vehicle_origin", vehicle_origin );
            if( vehicle_part >= 0 ) {
                out.member( "vehicle_part", vehicle_part );
                out.member( "vehicle_part_id", vehicle_part_id );
                out.member( "vehicle_mount", vehicle_mount );
            }
            out.end_object();
        }
};
}

std::optional<request> take_2d_arrival()
{
    return std::exchange( arrived_2d_action, std::nullopt );
}

std::unique_ptr<activity_actor> deserialize_2d_interaction( JsonValue &data )
{
    auto result = std::make_unique<approach_activity>();
    const JsonObject object = data.get_object();
    object.read( "action", result->action );
    object.read( "command", result->command );
    object.read( "target", result->target );
    object.read( "arrival", result->arrival );
    object.read( "terrain", result->terrain );
    object.read( "furniture", result->furniture );
    object.read( "person", result->person );
    object.read( "monster_type", result->monster_type );
    object.read( "monster_id", result->saved_monster );
    object.read( "vehicle_origin", result->vehicle_origin );
    object.read( "vehicle_part", result->vehicle_part );
    object.read( "vehicle_part_id", result->vehicle_part_id );
    object.read( "vehicle_mount", result->vehicle_mount );
    return result;
}

bool can_quick_melee( const avatar &you, map &here, const tripoint_bub_ms &p )
{
    if( !here.inbounds( p ) || p.z() != you.posz() || you.is_dead_state() || you.is_blind() ||
        fp3d_input::vehicle_controls() || you.has_flag( json_character_flag( "CANNOT_ATTACK" ) ) ||
        you.has_active_mutation( trait_id( "SHELL2" ) ) ||
        you.has_active_mutation( trait_id( "SHELL3" ) ) || you.has_effect( efftype_id( "incorporeal" ) ) ) {
        return false;
    }
    const item_location weapon = you.get_wielded_item();
    const int reach = weapon ? weapon->reach_range( you ) : std::max( 1,
                      static_cast<int>( you.calculate_by_enchantment( 1, enchant_vals::mod::MELEE_RANGE_MODIFIER ) ) );
    // Reject distant cells before doing native visibility/path work.
    if( square_dist( you.pos_bub( here ), p ) > reach ) { return false; }
    const Creature *critter = get_creature_tracker().creature_at( p, true );
    return critter && critter->is_monster() && !critter->is_dead_state() &&
           you.sees( here, *critter ) && you.is_targetable_creature( *critter, reach, true ) &&
           ( reach != 1 || you.is_adjacent( critter, true ) );
}

bool melee( avatar &you, map &here, const tripoint_bub_ms &p )
{
    Creature *critter = get_creature_tracker().creature_at( p, true );
    if( you.is_dead_state() || you.is_blind() || fp3d_input::vehicle_controls() ||
        you.has_active_mutation( trait_id( "SHELL2" ) ) ||
        you.has_active_mutation( trait_id( "SHELL3" ) ) || you.has_effect( efftype_id( "incorporeal" ) ) ||
        !here.inbounds( p ) || p.z() != you.posz() ||
        ( square_dist( you.pos_bub( here ), p ) != 1 && !can_quick_melee( you, here, p ) ) ||
        !critter || critter->is_avatar() ||
        critter->is_dead_state() || !you.sees( here, *critter ) ) {
        fp3d_input::world_gestures().cancel();
        return false;
    }
    npc *person = critter->as_npc();
    const bool hostile = person ? person->is_enemy() :
                         critter->attitude_to( you ) == Creature::Attitude::HOSTILE;
    if( !hostile ) {
        // Disarm the held attack before opening a native, default-No dialog.
        // Closing it cannot turn the same physical press into another attack.
        fp3d_input::world_gestures().cancel();
        const auto origin = you.pos_abs();
        const auto identity = person ? person->getID() : character_id();
        const bool confirmed = query_popup().context( "YESNO" )
                               .message( "%s 并非敌对目标。攻击可能导致其反击或失去友好关系。确定攻击？",
                                         critter->disp_name() )
                               .option( "YES" ).option( "NO" ).cursor( 1 ).allow_cancel( true )
                               .default_color( c_light_red ).query().action == "YES";
        fp3d_input::world_gestures().cancel();
        if( !confirmed || you.pos_abs() != origin ||
            get_creature_tracker().creature_at( p, true ) != critter ||
            ( person && person->getID() != identity ) || critter->is_dead_state() ||
            !you.sees( here, *critter ) ) {
            return false;
        }
    }
    if( !g->check_safe_mode_allowed() || !you.move_effects( true ) ||
        !you.try_break_relax_gas( _( "Your willpower asserts itself, and so do you!" ),
                                 _( "You're too pacified to strike anything…" ) ) ) {
        return false;
    }
    const int moves = you.get_moves();
    const int hp_before = critter->get_hp();
    const int hp_maximum = critter->get_hp_max();
    const tripoint_abs_ms impact_position = critter->pos_abs();
    // Native combat directly: a stunned movement command could redirect to
    // another tile, displace a pet or walk after the selected creature dies.
    if( square_dist( you.pos_bub( here ), p ) > 1 ) {
        // Native reach combat retains stamina, intervening-creature checks and costs.
        you.reach_attack( p );
        return you.get_moves() < moves;
    }
    you.melee_attack( *critter, true );
    if( you.get_moves() >= moves ) {
        return false;
    }
    if( person ) {
        person->on_attacked( you );
    } else if( monster *mon = critter->as_monster() ) {
        if( critter->is_hallucination() ) {
            critter->die( &here, &you );
        }
        g->draw_hit_mon( p, *mon, mon->is_dead_state() );
    }
    const int damage = std::max( 0, hp_before - critter->get_hp() );
    if( critter->as_monster() && damage > 0 ) {
        fp3d_compositor::record_hit( impact_position, damage, critter->get_hp(), hp_maximum );
    }
    fp3d_compositor::melee_swing();
    return true;
}

bool begin_direction_selection( action_id action )
{
    switch( action ) {
        case ACTION_GRAB:
        case ACTION_OPEN:
        case ACTION_CLOSE:
        case ACTION_SMASH:
        case ACTION_DIR_DROP:
        case ACTION_EXAMINE:
        case ACTION_EXAMINE_AND_PICKUP:
        case ACTION_PICKUP:
        case ACTION_CHAT:
            pending_direction_action = action;
            add_msg( m_info, fp3d_compositor::overhead() ?
                     "将鼠标指向相邻目标，E/左键确认，Esc/右键取消。" :
                     "将准星对准相邻目标并按 E 确认方向（切换模式可取消）。" );
            return true;
        default:
            return false;
    }
}

void cancel_direction_selection()
{
    pending_direction_action.reset();
}

bool direction_selection_pending()
{
    return pending_direction_action.has_value();
}

std::optional<action_id> direction_selection_action()
{
    return pending_direction_action;
}

std::string direction_selection_hint()
{
    if( !pending_direction_action ) {
        return {};
    }
    const char *name = *pending_direction_action == ACTION_GRAB ? "拖拽" :
                       *pending_direction_action == ACTION_OPEN ? "打开" :
                       *pending_direction_action == ACTION_CLOSE ? "关闭" :
                       *pending_direction_action == ACTION_SMASH ? "砸击" :
                       *pending_direction_action == ACTION_DIR_DROP ? "定向放下" :
                       *pending_direction_action == ACTION_PICKUP ? "拾取" :
                       *pending_direction_action == ACTION_CHAT ? "交谈" : "查看";
    return std::string( "等待目标：" ) + name +
           ( fp3d_compositor::overhead() ? " — 鼠标指向相邻物体，E/左键确认，Esc/右键取消" :
             " — 准星对准相邻物体，按 E 确认" );
}

bool context_visible( const tripoint_bub_ms &p, const avatar &you, const map &here )
{
    return !you.is_dead_state() && !you.is_blind() && here.inbounds( p ) && p.z() == you.posz() &&
           ( fp3d_compositor::overhead() ? fp3d_compositor::overhead_tile_visible( here.get_abs( p ) ) :
             you.sees( here, p ) );
}

std::optional<fp3d_targeting::target> tile_target( const tripoint_bub_ms &p, const avatar &you,
        const map &here )
{
    if( !context_visible( p, you, here ) ) {
        return std::nullopt;
    }
    using fp3d_targeting::kind;
    fp3d_targeting::target result{ you.pos_abs(), here.get_abs( p ), kind::terrain, here.ter( p ).id().str() };
    if( const Creature *critter = get_creature_tracker().creature_at( p );
        critter && !critter->is_avatar() && !critter->is_dead_state() && you.sees( here, *critter ) ) {
        result.type = kind::creature;
        if( const auto *mon = critter->as_monster() ) {
            result.id = mon->type->id.str();
        } else if( const auto *person = critter->as_character() ) {
            result.id = person->male ? "npc_male" : "npc_female";
        }
    } else if( const auto part = here.veh_at( p ).part_displayed();
               part && !part->part().removed && !part->part().is_fake && !part->part().hidden ) {
        result.type = kind::vehicle;
        result.id = part->info().id.str();
        result.vehicle_part = part->part_index();
        result.vehicle_origin = part->vehicle().pos_abs();
        result.vehicle_mount_x = part->part().mount.x();
        result.vehicle_mount_y = part->part().mount.y();
    } else if( here.has_furn( p ) ) {
        result.type = kind::furniture;
        result.id = here.furn( p ).id().str();
    } else if( here.could_see_items( p, you ) ) {
        const auto tile = here.maptile_at( p );
        if( tile.get_item_count() > 0 && tile.get_field().displayed_field_type()->display_items ) {
            result.type = kind::item;
            result.id = fp3d_snapshot::item_sprite_id( tile.get_uppermost_item() );
        }
    }
    return result;
}

namespace
{
bool matches_target( const fp3d_targeting::target &target, const avatar &you, const map &here )
{
    const auto p = here.get_bub( target.position );
    if( target.type == fp3d_targeting::kind::vehicle ) {
        // Pure snapshot selection is NOT authority to mutate a vehicle.
        // Resolve it to the SAME live vehicle and SAME mounted component
        // before returning any native action to handle_action.cpp.
        if( !target.vehicle_origin || target.vehicle_part < 0 ) {
            return false;
        }
        const auto vp = here.veh_at( p );
        if( !vp || vp->vehicle().pos_abs() != *target.vehicle_origin ) {
            return false;
        }
        const vehicle &car = vp->vehicle();
        if( target.vehicle_part >= car.part_count() ) {
            return false;
        }
        const vehicle_part &part = car.part( target.vehicle_part );
        return !part.removed && !part.is_fake && !part.hidden &&
               part.mount.x() == target.vehicle_mount_x &&
               part.mount.y() == target.vehicle_mount_y &&
               car.mount_to_tripoint_abs( part.mount ) == target.position &&
               part.info().id.str() == target.id;
    }
    if( target.type == fp3d_targeting::kind::creature ) {
        const auto *critter = get_creature_tracker().creature_at( p );
        return critter && !critter->is_dead_state() && you.sees( here, *critter );
    }
    if( target.type == fp3d_targeting::kind::item ) {
        if( !here.could_see_items( p, you ) ) {
            return false;
        }
        const auto tile = here.maptile_at( p );
        return tile.get_item_count() > 0 && tile.get_field().displayed_field_type()->display_items &&
               fp3d_snapshot::item_sprite_id( tile.get_uppermost_item() ) == target.id;
    }
    if( target.type == fp3d_targeting::kind::furniture ) {
        return here.furn( p ).id().str() == target.id;
    }
    if( target.type == fp3d_targeting::kind::appliance ) {
        const auto part = here.veh_at( p ).part_with_feature( VPFLAG_APPLIANCE, false );
        return part && part->info().id.str() == target.id;
    }
    return here.ter( p ).id().str() == target.id;
}
}

bool valid( const fp3d_targeting::target &target, const avatar &you, const map &here )
{
    const auto p = here.get_bub( target.position );
    return target.origin == you.pos_abs() && context_visible( p, you, here ) &&
           square_dist( you.pos_bub( here ), p ) <= 1 && matches_target( target, you, here );
}

static const char *direction_selection_error( const fp3d_targeting::target &target,
        const avatar &you, const map &here )
{
    if( !valid( target, you, here ) ) {
        return "准星未对准可触及的相邻目标，请调整视角再按 E。";
    }
    const auto selected = here.get_bub( target.position );
    switch( *pending_direction_action ) {
        case ACTION_GRAB:
            if( selected == you.pos_bub( here ) || target.type == fp3d_targeting::kind::creature ||
                ( !here.has_furn( selected ) && !here.veh_at( selected ) ) ) {
                return "拖拽需要对准相邻家具或车辆，请重新对准后按 E。";
            }
            break;
        case ACTION_PICKUP:
            if( !here.could_see_items( selected, you ) || !here.has_items( selected ) ) {
                return "这个位置没有可拾取的物品，请对准物品后按 E。";
            }
            break;
        case ACTION_CHAT:
            if( !get_creature_tracker().creature_at<npc>( selected ) ) {
                return "请用准星对准相邻人物，再按 E 交谈。";
            }
            break;
        default:
            break;
    }
    return nullptr;
}

bool direction_selection_accepts( const fp3d_targeting::target &target, const avatar &you,
                                  const map &here )
{
    return pending_direction_action && !direction_selection_error( target, you, here );
}

std::optional<request> confirm_direction_selection(
    const std::optional<fp3d_targeting::target> &target, const avatar &you, const map &here,
    bool /*by_mouse*/ )
{
    if( !pending_direction_action ) {
        return std::nullopt;
    }
    const char *error = target ? direction_selection_error( *target, you, here ) :
                        "准星未对准可触及的相邻目标，请调整视角再按 E。";
    if( error ) {
        add_msg( m_info, error );
        return std::nullopt;
    }
    const request selected{ *pending_direction_action, here.get_bub( target->position ) };
    pending_direction_action.reset();
    return selected;
}

static bool has_pickup_storage( const map &here, const tripoint_bub_ms &p );

std::array<fp3d_quick_menu::entry, 8> context_entries( const fp3d_targeting::target &target,
        const avatar &you, const map &here )
{
    const bool reachable = valid( target, you, here );
    const auto p = here.get_bub( target.position );
    const auto *critter = reachable ? get_creature_tracker().creature_at( p ) : nullptr;
    const bool creature = critter && !critter->is_dead_state() && p != you.pos_bub( here ) &&
                          you.sees( here, *critter );
    const auto *person = creature ? get_creature_tracker().creature_at<npc>( p ) : nullptr;
    const bool object = reachable && !creature;
    if( object && target.type == fp3d_targeting::kind::vehicle ) {
        const auto vp = here.veh_at( p );
        const vehicle_part &part = vp->vehicle().part( target.vehicle_part );
        const bool door = part.info().has_flag( VPFLAG_OPENABLE ) && !part.is_broken();
        const bool cargo = part.info().has_flag( VPFLAG_CARGO );
        const bool draggable = !fp3d_input::vehicle_controls() && p != you.pos_bub( here );
        return {{
                { "查看车辆 / 改装", "由原版 CDDA 检查车辆及改装权限",
                  ACTION_EXAMINE, nullptr, true, true },
                { "打开车门", "由原版 CDDA 检查车门状态、上锁及行动消耗",
                  ACTION_OPEN, nullptr, door && !part.open, door && !part.open },
                { "关闭车门", "由原版 CDDA 检查车门状态与行动消耗",
                  ACTION_CLOSE, nullptr, door && part.open, door && part.open },
                { "查看货舱", "由原版 CDDA 查看此格车辆货舱与物品",
                  ACTION_PICKUP, nullptr, cargo, cargo },
                { "拖拽 / 松开", "执行原版拖拽操作；驾驶时不可用",
                  ACTION_GRAB, nullptr, draggable, draggable },
                { "检查零件", "打开原版车辆检查，不绕过修理需求",
                  ACTION_EXAMINE, nullptr, true, true },
                { "查看当前位置", "沿用原版地图物品、车内物品检查",
                  ACTION_EXAMINE_AND_PICKUP, nullptr, true, true },
                { "取消", "返回3D视角", ACTION_NULL, nullptr, true, true }
            }};
    }
    const bool stairs_target = object && target.type == fp3d_targeting::kind::terrain;
    const bool up = stairs_target && here.has_flag( ter_furn_flag::TFLAG_GOES_UP, p );
    const bool down = stairs_target && here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, p );
    if( up || down ) {
        const bool standing = p == you.pos_bub( here );
        std::array<fp3d_quick_menu::entry, 8> choices{};
        for( auto &choice : choices ) {
            choice.visible = false;
        }
        choices[0] = { "上楼", standing ? "沿楼梯上楼。" : "请先走到楼梯上。",
                       ACTION_MOVE_UP, "FP3D_STAIRS_UP", standing && up, true };
        choices[1] = { "下楼", standing ? "沿楼梯下楼。" : "请先走到楼梯上。",
                       ACTION_MOVE_DOWN, "FP3D_STAIRS_DOWN", standing && down, true };
        choices[2] = { "走到楼梯上", "走到这格楼梯，再按 E 选择上下楼。",
                       standing ? ACTION_NULL : get_movement_action_from_delta( p - you.pos_bub( here ), iso_rotate::yes ),
                       nullptr, !standing && here.passable( p ), !standing };
        choices[7] = { "取消", "返回3D视角，不执行动作。", ACTION_NULL, nullptr, true, true };
        return choices;
    }
    const pipe_end pipe = stairs_target ? downspout_end( here, p ) : pipe_end::none;
    if( pipe != pipe_end::none ) {
        std::array<fp3d_quick_menu::entry, 8> choices{};
        for( auto &choice : choices ) {
            choice.visible = false;
        }
        choices[0] = { "爬上", "尝试沿水管向上攀爬；由原版检查落脚点、体力、攀爬能力与风险。",
                       ACTION_MOVE_UP, "FP3D_PIPE_UP", pipe == pipe_end::bottom, true };
        choices[1] = { "爬下", "尝试从屋顶沿排水管向下攀爬；由原版检查落差及安全性。",
                       ACTION_MOVE_DOWN, "FP3D_PIPE_DOWN", pipe == pipe_end::roof, true };
        choices[7] = { "取消", "返回3D视角，不执行动作。", ACTION_NULL, nullptr, true, true };
        return choices;
    }
    const bool surface = object && target.type != fp3d_targeting::kind::item;
    const bool opens = surface && ( here.ter( p ).obj().open || here.furn( p ).obj().open );
    const bool closes = surface && ( here.ter( p ).obj().close || here.furn( p ).obj().close );
    const bool items_on_map = object && here.maptile_at( p ).get_item_count() > 0 &&
                       here.field_at( p ).displayed_field_type()->display_items &&
                       here.accessible_items( p ) && here.could_see_items( p, you );
    const bool items = items_on_map || ( object && has_pickup_storage( here, p ) &&
                                       here.accessible_items( p ) && here.could_see_items( p, you ) );
    const bool corpse = items_on_map && target.type != fp3d_targeting::kind::furniture &&
                        !here.has_flag( ter_furn_flag::TFLAG_SEALED, p ) &&
                        here.maptile_at( p ).get_uppermost_item().is_corpse();
    const bool examine = surface && ( target.type == fp3d_targeting::kind::appliance ||
                                     here.has_furn( p ) || opens || closes ||
                                     ( !here.ter( p ).obj().has_examine( iexamine::none ) &&
                                       !here.ter( p ).obj().has_examine( iexamine::invalid ) && here.ter( p ).obj().can_examine( p ) ) );
    const bool guard = person && npc_orders::can_issue( you, *person, npc_orders::kind::guard );
    const bool follow = person && npc_orders::can_issue( you, *person, npc_orders::kind::follow );
    const bool attack = creature && !person && !fp3d_input::vehicle_controls();
    const bool draggable = object && !fp3d_input::vehicle_controls() &&
                           ( ( here.has_furn( p ) && here.furn( p ).obj().is_movable() ) ||
                             static_cast<bool>( here.veh_at( p ) ) );
    return {{
            { "打开", "打开目标门窗或容器，沿用原版规则。", ACTION_OPEN, nullptr, opens, opens },
            { "关闭", "关闭目标门窗或容器，沿用原版规则。", ACTION_CLOSE, nullptr, closes, closes },
            { "交谈", "与此人物交谈；交易和招募仍由原版确认。", ACTION_CHAT, nullptr, person != nullptr, person != nullptr },
            { "查看 / 搜索", "查看目标或搜索容器，沿用原版检查。", ACTION_EXAMINE_AND_PICKUP, nullptr, examine, examine },
            { "拾取物品", "通过地面及容器图标切换来源。", ACTION_PICKUP, nullptr, items, items },
            corpse ? fp3d_quick_menu::entry{ "屠宰", "处理目标位置的尸体，沿用原版工具与耗时规则。",
                                            ACTION_BUTCHER, nullptr } : fp3d_quick_menu::entry{
                "原地守卫", "让队友守卫当前位置，按原版喊话和行动消耗结算。", ACTION_NULL, "FP3D_GUARD",
                guard, guard
            },
            attack ? fp3d_quick_menu::entry{ "近战攻击", "攻击准星对准的生物，非敌对目标仍需确认。",
                                            ACTION_NULL, "FP3D_ATTACK" } :
            draggable ? fp3d_quick_menu::entry{ "拖拽 / 放开", "用准星选中家具或车辆，无需再选方向。",
                                                ACTION_GRAB, nullptr, true, true } :
            fp3d_quick_menu::entry{
                "继续跟随", "让可听见的守卫队友继续跟随，保留原版营地限制。", ACTION_NULL, "FP3D_FOLLOW",
                follow, follow
            },
            { "取消", "返回3D视角，不执行动作。", ACTION_NULL, nullptr, true, true }
        }};
}

static bool has_pickup_storage( const map &here, const tripoint_bub_ms &p )
{
    const auto cargo = here.veh_at( p ).cargo();
    return ( cargo && !cargo->part().is_cleaner_on() ) ||
           here.furn( p )->has_flag( ter_furn_flag::TFLAG_CONTAINER );
}

bool can_peek_window( const avatar &you, const map &here, const tripoint_bub_ms &p )
{
    return here.inbounds( p ) && p.z() == you.posz() && !here.is_outside( you.pos_bub( here ) ) &&
           here.has_flag( ter_furn_flag::TFLAG_BARRICADABLE_WINDOW_CURTAINS, p ) &&
           !here.ter( p )->close;
}

bool quick_pickup( avatar &you, map &here, const tripoint_bub_ms &p, bool targeted )
{
    if( p.z() != you.posz() || !here.inbounds( p ) || square_dist( p, you.pos_bub( here ) ) > 1 ||
        !you.sees( here, p ) || !here.accessible_items( p ) || !here.could_see_items( p, you ) ) {
        return false;
    }
    auto objects = here.i_at( p );
    if( targeted && has_pickup_storage( here, p ) ) {
        auto action = fp3d_modern_ui::show( you, here, false, -1, here.get_abs( p ) );
        return action && fp3d_inventory::execute( *action, you, here );
    }
    if( objects.empty() ) {
        return false;
    }
    const item *top = &here.maptile_at( p ).get_uppermost_item();
    if( targeted && ( objects.size() > 1 || top->is_corpse() || top->is_container() ) ) {
        auto action = fp3d_modern_ui::show( you, here, false, -1, here.get_abs( p ) );
        return action && fp3d_inventory::execute( *action, you, here );
    }
    // Native pick_up schedules the standard activity, including capacity,
    // theft, pocket selection, time and interruption rules. No item copying.
    for( item &object : objects ) {
        if( &object == top ) {
            you.pick_up( { { item_location( map_cursor( p ), &object ), targeted ? object.count() : 1 } } );
            return true;
        }
    }
    return false;
}

std::vector<fp3d_quick_menu::entry> context_2d_entries( const tripoint_bub_ms &p,
        const avatar &you, const map &here, const fp3d_targeting::target *picked )
{
    if( !context_visible( p, you, here ) ||
        ( picked && ( picked->origin != you.pos_abs() || picked->position != here.get_abs( p ) ||
                      !matches_target( *picked, you, here ) ) ) ) {
        return {};
    }
    const bool self = p == you.pos_bub( here );
    const auto *critter = get_creature_tracker().creature_at( p );
    const bool creature = critter && !critter->is_avatar() && !critter->is_dead_state() && you.sees( here, *critter );
    const auto *person = creature ? critter->as_npc() : nullptr;
    const auto &terrain = here.ter( p ).obj();
    const auto &furniture = here.furn( p ).obj();
    const auto vp = here.veh_at( p );
    const auto door = vp.part_with_feature( VPFLAG_OPENABLE, false );
    const bool opens = terrain.open || furniture.open || ( door && !door->part().open );
    const bool closes = terrain.close || furniture.close || ( door && door->part().open );
    const bool inside = !here.is_outside( you.pos_bub( here ) );
    const bool inside_only = here.has_flag( ter_furn_flag::TFLAG_OPENCLOSE_INSIDE, p );
    const auto occupied_vehicle = here.veh_at( you.pos_bub( here ) );
    const bool outside_vehicle = !vp || !occupied_vehicle ||
                                 &vp->vehicle() != &occupied_vehicle->vehicle();
    const auto tile = here.maptile_at( p );
    const bool items = here.could_see_items( p, you ) &&
                       ( ( tile.get_item_count() > 0 && tile.get_field().displayed_field_type()->display_items ) ||
                         has_pickup_storage( here, p ) );
    const bool can_travel = !self && !creature && ( here.passable( p ) || opens );
    std::vector<fp3d_quick_menu::entry> result{
        { "前往此处", can_travel ? "沿原版安全路线前往此格。" :
          self ? "你已经在这里。" : creature ? "这个位置被生物占用。" : "这个地块无法通行。",
          ACTION_NULL, "MODERN_2D_TRAVEL", can_travel },
    };
    const auto weapon = you.get_wielded_item();
    if( !self && weapon && weapon->is_gun() && !weapon->is_gunmod() ) {
        const gun_mode mode = weapon->gun_current_mode();
        if( mode && !mode.melee() ) {
            result.push_back( { "瞄准", "朝此处进入瞄准，射击需要在瞄准界面确认。", ACTION_FIRE, nullptr, true } );
        }
    }
    if( opens && !creature ) {
        const bool can_open = ( !inside_only || inside ) &&
                              ( !door || vp->vehicle().next_part_to_open( vp->part_index(), outside_vehicle ) >= 0 );
        result.push_back( { door ? "打开车门" : "打开", can_open ? "走近并打开目标。" :
                            "此处无法打开。请检查车门状态或从内侧操作。", ACTION_OPEN, nullptr, can_open } );
    }
    if( closes && !creature ) {
        const bool can_close = !self && ( !inside_only || inside ) &&
                               ( !door || vp->vehicle().next_part_to_close( vp->part_index(), outside_vehicle ) >= 0 );
        result.push_back( { door ? "关闭车门" : "关闭", can_close ? "走近并关闭目标。" :
                            "门口被占用，或需要从内侧操作。", ACTION_CLOSE, nullptr, can_close } );
    }
    if( can_peek_window( you, here, p ) ) {
        result.push_back( { "窥视窗外", "从闭合的窗帘向外窥视。", ACTION_PEEK, nullptr } );
    }
    if( items ) {
        const bool accessible = here.accessible_items( p );
        result.push_back( { "拾取物品", accessible ? "查看并拾取这格物品。" : "当前无法接触这里的物品。",
                            ACTION_PICKUP, nullptr, accessible } );
    }
    bool pulpable = false;
    if( !creature && items && !here.has_flag( ter_furn_flag::TFLAG_SEALED, p ) &&
        here.field_at( p ).displayed_field_type()->display_items ) {
        bool corpse = false;
        for( const item &object : here.maptile_at( p ).get_items() ) {
            if( object.is_corpse() ) {
                corpse = true;
                pulpable |= object.can_revive();
            }
        }
        if( corpse ) {
            result.push_back( { "屠宰", "走近并按原版规则处理这格的尸体。", ACTION_BUTCHER, nullptr } );
        }
    }
    if( person ) {
        result.push_back( { "交谈", "走近并与点中的人物交谈。", ACTION_CHAT, nullptr } );
        result.push_back( { person->is_player_ally() ? "人物操作：治疗 / 交易" : "人物操作：检查 / 治疗",
                            you.is_mounted() ? "请先下坐骑。" : "打开这个人物的原版操作菜单。",
                            ACTION_EXAMINE, nullptr, !you.is_mounted() } );
        if( npc_orders::can_issue( you, *person, npc_orders::kind::guard ) ) {
            result.push_back( { "原地守卫", "让这个队友守卫当前位置。", ACTION_NULL, "FP3D_GUARD" } );
        }
        if( npc_orders::can_issue( you, *person, npc_orders::kind::follow ) ) {
            result.push_back( { "继续跟随", "让这个队友继续跟随。", ACTION_NULL, "FP3D_FOLLOW" } );
        }
    }
    if( creature ) {
        result.push_back( { "近战攻击", "走近并攻击点中的目标；非敌对目标仍需确认。", ACTION_NULL, "FP3D_ATTACK" } );
    } else {
        const map_data_common_t &surface = here.has_furn( p ) ?
                                           static_cast<const map_data_common_t &>( furniture ) : terrain;
        const bool examines = !surface.has_examine( iexamine::none ) &&
                              !surface.has_examine( iexamine::invalid ) && surface.can_examine( p );
        if( vp ) {
            const bool appliance = vp->vehicle().is_appliance();
            const bool controls = vp.avail_part_with_feature( "CONTROLS" ) ||
                                  vp.avail_part_with_feature( "CONTROL_ANIMAL" );
            if( controls ) {
                const bool can_board = self ? you.in_vehicle : here.passable( p );
                result.push_back( { "驾驶", you.is_mounted() ? "请先下坐骑。" :
                                    can_board ? "走到控制器位置，通过原版流程接管车辆。" :
                                    "需要能进入并站在控制器位置。", ACTION_CONTROL_VEHICLE, nullptr,
                                    can_board && !you.is_mounted() } );
            }
            result.push_back( { appliance ? "电器操作" : "车辆操作：检查 / 维修 / 拆卸 / 加油",
                                you.is_mounted() ? "请先下坐骑。" : "打开原版设备或载具菜单，选择可用操作。",
                                ACTION_EXAMINE, nullptr, !you.is_mounted() } );
        } else if( examines || here.has_flag( ter_furn_flag::TFLAG_CONSOLE, p ) ) {
            const bool water = surface.has_examine( iexamine::water_source ) ||
                               surface.has_examine( iexamine::finite_water_source ) ||
                               surface.has_examine( iexamine::keg );
            const bool farming = surface.has_examine( iexamine::dirtmound ) ||
                                 surface.has_examine( iexamine::aggie_plant ) ||
                                 surface.has_examine( iexamine::harvest_plant_ex );
            const bool fuel = surface.has_examine( iexamine::gaspump );
            result.push_back( { water ? "饮用 / 装水" : farming ? "农业操作" : fuel ? "燃油操作" : "使用",
                                you.is_mounted() ? "请先下坐骑。" : "由该地块或家具的原版操作决定可用选项。",
                                ACTION_EXAMINE, nullptr, !you.is_mounted() } );
        }
        if( !vp && ( self || ( furniture.comfort > 0 && here.passable( p ) ) ) ) {
            result.push_back( { "睡眠", "在这格进入原版睡眠确认。", ACTION_SLEEP, nullptr } );
        }
        if( !vp && ( surface.has_examine( iexamine::fireplace ) || here.has_nearby_fire( p, 0 ) ) ) {
            result.push_back( { "烹饪 / 制作", "打开原版制作界面，由配方检查热源、工具和材料。",
                                ACTION_CRAFT, nullptr } );
        }
        if( !self && ( vp || furniture.is_movable() ) ) {
            const bool can_grab = !you.controlling_vehicle && !you.is_mounted();
            result.push_back( { "拖拽 / 放开", can_grab ? "执行原版拖拽操作。" : "请先退出驾驶或下坐骑。",
                                ACTION_GRAB, nullptr, can_grab } );
        }
        if( here.has_furn( p ) || vp || items || opens || closes || examines ) {
            result.push_back( { "查看 / 搜索", "走近并检查这个地块、家具或车辆。",
                                ACTION_EXAMINE_AND_PICKUP, nullptr } );
        }
        if( pulpable ) {
            result.push_back( { "砸碎尸体", "走近并按原版规则砸碎可复活的尸体。", ACTION_SMASH, "FP3D_PULP" } );
        } else if( here.is_bashable( p ) ) {
            result.push_back( { "砸毁", "走近并按原版规则砸击这个物体。", ACTION_SMASH, nullptr, !self } );
        }
    }
    // The dropdown uses the native tile, not the picked mesh kind: a
    // stair or downspout may be under an item or the avatar's sprite.
    const pipe_end pipe = downspout_end( here, p );
    const bool vertical_available = !creature && !you.controlling_vehicle &&
                                    !you.in_vehicle && !you.is_mounted() &&
                                    ( self || here.passable( p ) );
    if( here.has_flag( ter_furn_flag::TFLAG_GOES_UP, p ) || pipe == pipe_end::bottom ) {
        result.insert( result.begin() + 1,
        { "爬上", "走到楼梯或管道，再按原版规则向上移动。", ACTION_MOVE_UP,
          pipe == pipe_end::bottom ? "FP3D_PIPE_UP" : "FP3D_STAIRS_UP", vertical_available } );
    }
    if( here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, p ) || pipe == pipe_end::roof ) {
        result.insert( result.begin() + 1,
        { "爬下", "走到楼梯或管道，再按原版规则向下移动。", ACTION_MOVE_DOWN,
          pipe == pipe_end::roof ? "FP3D_PIPE_DOWN" : "FP3D_STAIRS_DOWN", vertical_available } );
    }
    return result;
}

const fp3d_quick_menu::entry *default_context_entry( const std::vector<fp3d_quick_menu::entry> &choices )
{
    for( const action_id action : { ACTION_CHAT, ACTION_OPEN, ACTION_CLOSE, ACTION_EXAMINE,
                                   ACTION_PICKUP, ACTION_EXAMINE_AND_PICKUP, ACTION_MOVE_UP, ACTION_MOVE_DOWN } ) {
        const auto found = std::find_if( choices.begin(), choices.end(), [&]( const auto &entry ) {
            return entry.action == action && entry.enabled;
        } );
        if( found != choices.end() ) {
            return &*found;
        }
    }
    return nullptr;
}

std::optional<request> resolve_2d_choice( const fp3d_quick_menu::entry &choice,
        const tripoint_bub_ms &p, avatar &you, map &here, const fp3d_targeting::target *picked )
{
    const auto current = context_2d_entries( p, you, here, picked );
    const auto matching = std::find_if( current.begin(), current.end(), [&]( const auto &entry ) {
        return entry.enabled && entry.action == choice.action &&
               std::string( entry.command ? entry.command : "" ) == ( choice.command ? choice.command : "" );
    } );
    if( matching == current.end() ) { return std::nullopt; }
    const std::string command = choice.command ? choice.command : "";
    if( command == "MODERN_2D_TRAVEL" ) {
        if( !g || fp3d_input::vehicle_controls() ) { return std::nullopt; }
        const auto route = g->safe_route_to( you, p, 0, []( const std::string &message ) { add_msg( message ); } );
        if( !route || route->empty() ) { return std::nullopt; }
        you.set_destination( *route );
        const auto action = you.get_next_auto_move_direction();
        if( action == ACTION_NULL ) { you.clear_destination(); return std::nullopt; }
        return request{ action, std::nullopt, false };
    }
    const int reach = choice.action == ACTION_MOVE_UP || choice.action == ACTION_MOVE_DOWN ||
                      choice.action == ACTION_CONTROL_VEHICLE || choice.action == ACTION_SLEEP ? 0 : 1;
    if( choice.action != ACTION_FIRE && square_dist( you.pos_bub( here ), p ) > reach ) {
        if( !g || fp3d_input::vehicle_controls() ) { return std::nullopt; }
        const auto route = g->safe_route_to( you, p, reach, []( const std::string &message ) { add_msg( message ); } );
        if( !route || route->empty() ) { return std::nullopt; }
        you.set_destination( *route, player_activity( approach_activity( choice, p, route->back(), here,
                             picked ) ) );
        const auto step = you.get_next_auto_move_direction();
        if( step == ACTION_NULL ) { you.clear_destination(); return std::nullopt; }
        return request{ step, std::nullopt, false };
    }
    if( command == "FP3D_STAIRS_UP" || command == "FP3D_STAIRS_DOWN" ||
        command == "FP3D_PIPE_UP" || command == "FP3D_PIPE_DOWN" ) {
        // Arrival is revalidated above, including the current terrain and
        // direction. Vertical movement itself remains entirely native.
        return request{ choice.action, std::nullopt, false };
    }
    if( command == "FP3D_ATTACK" ) {
        return resolve( command, fp3d_targeting::target{ you.pos_abs(), here.get_abs( p ),
                        fp3d_targeting::kind::creature, "" }, you, here );
    }
    if( command == "FP3D_GUARD" || command == "FP3D_FOLLOW" ) {
        const auto *person = get_creature_tracker().creature_at<npc>( p );
        if( !person ) { return std::nullopt; }
        fp3d_inventory::operation operation;
        operation.kind = fp3d_inventory::operation_kind::follower_order;
        operation.talking_npc_id = person->getID().get_value();
        operation.destination_tile = here.get_abs( p );
        operation.follower_command = command == "FP3D_GUARD" ? npc_orders::kind::guard : npc_orders::kind::follow;
        fp3d_inventory::stage( std::move( operation ) );
        return request{ ACTION_ITEMACTION, std::nullopt, false };
    }
    return request{ choice.action, p, choice.action == ACTION_PICKUP, choice.action == ACTION_PICKUP };
}

bool fire( avatar &you, map &here )
{
    const item_location weapon = you.get_wielded_item();
    if( !weapon || !weapon->is_gun() || weapon->is_gunmod() ) {
        add_msg( m_info, "需要手持枪械才能使用 3D 准星射击。" );
        return false;
    }

    gun_mode mode = weapon->gun_current_mode();
    if( !mode || mode.melee() ) {
        add_msg( m_info, "当前武器模式无法射击，请切换射击模式。" );
        return false;
    }

    if( mode->has_ammo_data() &&
        !mode->ammo_types().count( mode->loaded_ammo().ammo_type() ) ) {
        add_msg( m_info, "当前弹药与枪械不兼容。" );
        return false;
    }

    std::vector<std::string> warnings;
    const bool common_ok = gunmode_checks_common( you, here, warnings, mode );
    const bool weapon_ok = gunmode_checks_weapon( you, here, warnings, mode );
    if( !common_ok || !weapon_ok ) {
        for( const auto &warning : warnings ) {
            add_msg( m_info, warning );
        }
        return false;
    }
    // Native RELOAD_AND_SHOOT uses a separate ammunition-selection activity;
    // an instant shot never creates that activity or fires unloaded ammunition.
    if( !mode->ammo_sufficient( &you ) ) {
        add_msg( m_info, "弹药不足；请先装填武器。" );
        return false;
    }
    if( !you.try_break_relax_gas( _( "Your eyes steel, and you raise your weapon!" ),
                                  _( "You can't fire your weapon, it's too heavy…" ) ) ) {
        return false;
    }

    const auto target = fp3d_compositor::firing_target( mode->gun_range() );
    if( !target ) {
        add_msg( m_info, "准星方向没有可用的射击轨迹。" );
        return false;
    }
    const tripoint_bub_ms destination = here.get_bub( *target );
    if( !here.inbounds( destination ) || destination == you.pos_bub( here ) ) {
        return false;
    }

    // Reuse CDDA's physical firing path (gun/marksman skill dispersion, recoil,
    // projectiles, cover, burst mode, ammo/energy, sound, time and practice).
    // Only target acquisition and the aiming UI are replaced in first-person.
    // Record actual monsters before the shot, not only the one under the
    // reticle. Native dispersion, penetration and bursts may hit another
    // creature, and only the native post-shot HP difference is displayed.
    std::vector<std::pair<shared_ptr_fast<monster>, int>> before;
    for( const auto &mon : get_creature_tracker().get_monsters_list() ) {
        if( mon && mon->get_hp() > 0 && here.inbounds( here.get_bub( mon->pos_abs() ) ) ) {
            before.emplace_back( mon, mon->get_hp() );
        }
    }
    const bool fired = you.fire_gun( here, destination, mode.qty, *mode ) > 0;
    if( fired ) {
        for( const auto &entry : before ) {
            const auto &mon = entry.first;
            const int damage = std::max( 0, entry.second - mon->get_hp() );
            if( damage > 0 ) {
                fp3d_compositor::record_hit( mon->pos_abs(), damage, mon->get_hp(), mon->get_hp_max() );
            }
        }
    }
    return fired;
}

std::optional<request> resolve( const std::string &command,
                                const std::optional<fp3d_targeting::target> &selected_target, avatar &you, map &here )
{
    auto candidate = selected_target;
    if( ( command == "FP3D_INTERACT" || command == "FP3D_INTERACT_LONG" ) &&
        pending_direction_action ) {
        return confirm_direction_selection( candidate, you, here, false );
    }
    if( !fp3d_compositor::overhead() &&
        ( command == "FP3D_INTERACT" || command == "FP3D_INTERACT_LONG" ) ) {
        const auto standing = you.pos_bub( here );
        if( here.has_flag( ter_furn_flag::TFLAG_GOES_UP, standing ) ||
            here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, standing ) ||
            downspout_end( here, standing ) != pipe_end::none ) {
            const auto choices = candidate ? context_entries( *candidate, you, here ) :
                                 std::array<fp3d_quick_menu::entry, 8>{};
            const bool actionable = std::any_of( choices.begin(), choices.end(), []( const auto &choice ) {
                return choice.visible && choice.enabled && ( choice.action != ACTION_NULL || choice.command );
            } );
            if( !actionable ) {
                candidate = fp3d_targeting::target{ you.pos_abs(), you.pos_abs(),
                            fp3d_targeting::kind::terrain, here.ter( standing ).id().str() };
            }
        }
    }
    if( command == "FP3D_EMOTE_NOD" ) {
        if( fp3d_compositor::character_actions_available() ) {
            fp3d_compositor::player_activity_started( fp3d_player_model::activity_action::nod_yes );
        }
        return std::nullopt;
    }
    if( command == "FP3D_ACTIONS" ) {
        const auto choice = fp3d_quick_menu::show();
        if( !choice || !fp3d_compositor::survival_menu_available() ) {
            return std::nullopt;
        }
        if( choice->command ) {
            return resolve( choice->command, candidate, you, here );
        }
        return request{ choice->action, std::nullopt, false };
    }
    if( command.compare( 0, 10, "FP3D_SLOT_" ) == 0 ) {
        const int current = fp3d_inventory::active_slot();
        const int index = command == "FP3D_SLOT_NEXT" ? ( current + 1 ) % 8 : command == "FP3D_SLOT_PREV" ?
                          ( current + 7 ) % 8 : command.size() == 11 ? command.back() - '1' : -1;
        if( index < 0 || index >= 8 ) {
            return std::nullopt;
        }
        auto operation = fp3d_inventory::select_slot( index, you );
        if( g ) {
            g->invalidate_main_ui_adaptor();
        }
        if( !operation ) {
            return std::nullopt;
        }
        if( operation->kind == fp3d_inventory::operation_kind::completed ) {
            return std::nullopt;
        }
        fp3d_inventory::stage( std::move( *operation ) );
        return request{ ACTION_ITEMACTION, std::nullopt, false };
    }
    if( command == "FP3D_PANEL" || command == "FP3D_PICKUP_LONG" || command == "FP3D_MAP" ) {
        auto operation = fp3d_modern_ui::show( you, here, command == "FP3D_PICKUP_LONG",
                                               command == "FP3D_MAP" ? 4 : -1, std::nullopt,
                                               std::nullopt, command == "FP3D_PANEL" );
        if( !operation ) {
            return std::nullopt;
        }
        if( operation->kind == fp3d_inventory::operation_kind::native ) {
            if( operation->tracking_mission ) {
                fp3d_journal::track( you, *operation->tracking_mission );
                return std::nullopt;
            }
            const auto native_action = operation->native_action;
            if( operation->talking_npc_id ) {
                const auto target = operation->destination_tile ?
                                    fp3d_journal::dialogue_target( you, here, *operation->talking_npc_id,
                                        *operation->destination_tile ) : std::nullopt;
                if( native_action != ACTION_CHAT || !target ) {
                    add_msg( m_info, "此人物已移动或当前无法交谈，请刷新队友页。" );
                    return std::nullopt;
                }
                fp3d_inventory::stage( std::move( *operation ) );
                return request{ ACTION_CHAT, *target, false };
            }
            if( ( native_action == ACTION_CRAFT && operation->crafting_recipe != recipe_id() ) ||
                ( native_action == ACTION_CONSTRUCT && operation->construction_group ) ) {
                fp3d_inventory::stage( std::move( *operation ) );
            }
            return request{ native_action, std::nullopt, false };
        }
        fp3d_inventory::stage( std::move( *operation ) );
        return request{ ACTION_ITEMACTION, std::nullopt, false };
    }
    if( command == "FP3D_AIM" ) {
        // Keep the saved right-mouse binding, but route to the native action
        // dispatcher's immediate first-person shot, never the 2D aim UI.
        return request{ ACTION_FIRE, std::nullopt, false };
    }
    if( ( command == "FP3D_INTERACT" || command == "FP3D_INTERACT_LONG" ) &&
        !fp3d_compositor::overhead() && !you.is_dead_state() && !you.is_mounted() &&
        ( !candidate || !valid( *candidate, you, here ) ) ) {
        // E still works if the steering wheel is below the reticle.
        const auto standing = you.pos_bub( here );
        const auto vp = here.veh_at( standing );
        if( vp && !vp->vehicle().is_appliance() &&
            ( vp.avail_part_with_feature( "CONTROLS" ) ||
              vp.avail_part_with_feature( "CTRL_ELECTRONIC" ) ) ) {
            if( command == "FP3D_INTERACT_LONG" ) {
                candidate = tile_target( standing, you, here );
            }
            if( !candidate || !valid( *candidate, you, here ) || command == "FP3D_INTERACT" ) {
                return request{ ACTION_EXAMINE, standing, false };
            }
        }
    }
    if( !candidate || !valid( *candidate, you, here ) ) {
        fp3d_input::world_gestures().cancel();
        add_msg( m_info, "准星目标当前不可见或无法触及，请靠近并保持同层。" );
        return std::nullopt;
    }
    const auto p = here.get_bub( candidate->position );
    if( command == "FP3D_PIPE_UP" || command == "FP3D_PIPE_DOWN" ) {
        // The pipe must still be the exact same adjacent terrain after the menu.
        // Do not emulate a z-level teleport: native vertical actions enforce all
        // movement, support, encumbrance, slipping and ledge-safety rules.
        const pipe_end pipe = candidate->type == fp3d_targeting::kind::terrain ?
                              downspout_end( here, p ) : pipe_end::none;
        const bool up = command == "FP3D_PIPE_UP";
        if( fp3d_input::vehicle_controls() ||
            pipe != ( up ? pipe_end::bottom : pipe_end::roof ) ) {
            return std::nullopt;
        }
        return request{ up ? ACTION_MOVE_UP : ACTION_MOVE_DOWN, std::nullopt, false };
    }
    if( command == "FP3D_STAIRS_UP" || command == "FP3D_STAIRS_DOWN" ) {
        const bool up = command == "FP3D_STAIRS_UP";
        if( p != you.pos_bub( here ) || fp3d_input::vehicle_controls() ||
            !here.has_flag( up ? ter_furn_flag::TFLAG_GOES_UP : ter_furn_flag::TFLAG_GOES_DOWN, p ) ) {
            return std::nullopt;
        }
        return request{ up ? ACTION_MOVE_UP : ACTION_MOVE_DOWN, std::nullopt, false };
    }
    if( command == "FP3D_ATTACK" ) {
        if( fp3d_input::vehicle_controls() ) {
            fp3d_input::world_gestures().cancel();
            add_msg( m_info, "驾驶时请先停止控制车辆再进行近战。" );
            return std::nullopt;
        }
        Creature *critter = get_creature_tracker().creature_at( p );
        if( critter && !critter->is_avatar() && !critter->is_dead_state() &&
            you.sees( here, *critter ) && p != you.pos_bub( here ) ) {
            return request{ get_movement_action_from_delta( p - you.pos_bub( here ), iso_rotate::yes ),
                            p, false, false, true };
        }
        if( candidate->type == fp3d_targeting::kind::creature ||
            ( critter && !critter->is_avatar() ) ) {
            fp3d_input::world_gestures().cancel();
            return std::nullopt;
        }
        return request{ ACTION_SMASH, p, false };
    }
    if( command == "FP3D_PICKUP" ) {
        const auto tile = here.maptile_at( p );
        const bool storage = has_pickup_storage( here, p );
        if( !here.could_see_items( p, you ) || ( tile.get_item_count() == 0 && !storage ) ) {
            add_msg( m_info, "目标位置没有可拾取的物品。" );
            return std::nullopt;
        }
        const bool choose_source = storage || tile.get_item_count() > 1 ||
                                   tile.get_uppermost_item().is_container();
        return request{ ACTION_PICKUP, p, true, choose_source };
    }
    if( command == "FP3D_INTERACT" || command == "FP3D_INTERACT_LONG" ) {
        const bool opens = here.ter( p ).obj().open || here.furn( p ).obj().open;
        const bool closes = here.ter( p ).obj().close || here.furn( p ).obj().close;
        const bool items = here.accessible_items( p ) && here.could_see_items( p, you ) &&
                           !here.i_at( p ).empty();
        const auto *npc = get_creature_tracker().creature_at<::npc>( p );
        const bool can_chat = npc && you.sees( here, *npc );
        const int npc_id = can_chat ? npc->getID().get_value() : -1;
        action_id action = can_chat ? ACTION_CHAT :
                           opens ? ACTION_OPEN : items ? ACTION_PICKUP : closes ? ACTION_CLOSE : ACTION_EXAMINE_AND_PICKUP;
        // First/third-person long E shares the overhead context catalogue.
        // Keep the dedicated native stair/downspout wheel and adjacent reach.
        const bool vertical_target = candidate->type == fp3d_targeting::kind::terrain &&
                                     !can_chat &&
                                     ( here.has_flag( ter_furn_flag::TFLAG_GOES_UP, p ) ||
                                       here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, p ) ||
                                       downspout_end( here, p ) != pipe_end::none );
        if( command == "FP3D_INTERACT_LONG" && !fp3d_compositor::overhead() && !vertical_target ) {
            auto choices = context_2d_entries( p, you, here, &*candidate );
            choices.erase( std::remove_if( choices.begin(), choices.end(), []( const auto &entry ) {
                return entry.action == ACTION_FIRE ||
                       ( entry.command && std::string( entry.command ) == "MODERN_2D_TRAVEL" ) ||
                       entry.action == ACTION_MOVE_UP || entry.action == ACTION_MOVE_DOWN;
            } ), choices.end() );
            for( auto &entry : choices ) {
                if( p != you.pos_bub( here ) &&
                    ( entry.action == ACTION_SLEEP || entry.action == ACTION_CONTROL_VEHICLE ) ) {
                    entry.enabled = false;
                    entry.description = "请先走到目标所在位置。";
                }
            }
            const auto choice = fp3d_quick_menu::show_context( choices, "目标操作" );
            if( !choice || !choice->enabled || !valid( *candidate, you, here ) ||
                !fp3d_compositor::turn_based() ) {
                return std::nullopt;
            }
            if( choice->action == ACTION_CHAT ) {
                if( !fp3d_journal::dialogue_target( you, here, npc_id, candidate->position ) ) {
                    return std::nullopt;
                }
                fp3d_inventory::operation operation;
                operation.kind = fp3d_inventory::operation_kind::native;
                operation.native_action = ACTION_CHAT;
                operation.talking_npc_id = npc_id;
                operation.destination_tile = candidate->position;
                fp3d_inventory::stage( std::move( operation ) );
            }
            return resolve_2d_choice( *choice, p, you, here, &*candidate );
        }
        if( candidate->type == fp3d_targeting::kind::vehicle ) {
            const auto vp = here.veh_at( p );
            const vehicle_part &part = vp->vehicle().part( candidate->vehicle_part );
            // One E press on the *selected* door opens/closes it using
            // native door rules. Other components open native examine UI.
            if( part.info().has_flag( VPFLAG_OPENABLE ) && !part.is_broken() ) {
                action = part.open ? ACTION_CLOSE : ACTION_OPEN;
            } else {
                action = ACTION_EXAMINE;
                if( !fp3d_compositor::overhead() && !can_chat &&
                    ( vp.avail_part_with_feature( "CONTROLS" ) ||
                      vp.avail_part_with_feature( "CTRL_ELECTRONIC" ) ) &&
                    !vp->vehicle().is_appliance() ) {
                    // Short and long E use the same paged vehicle wheel.
                    return request{ ACTION_EXAMINE, p, false };
                }
            }
        }
        const bool terrain_target = candidate->type == fp3d_targeting::kind::terrain && !can_chat;
        const bool stairs = terrain_target &&
                            ( here.has_flag( ter_furn_flag::TFLAG_GOES_UP, p ) ||
                              here.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, p ) );
        const bool pipe = terrain_target && downspout_end( here, p ) != pipe_end::none;
        if( command == "FP3D_INTERACT_LONG" || stairs || pipe ) {
            const auto choice = fp3d_quick_menu::show( context_entries( *candidate, you, here ),
                                stairs ? "楼梯" : pipe ? "水管攀爬" : "目标操作" );
            if( !choice || !choice->enabled || !valid( *candidate, you, here ) ||
                !fp3d_compositor::turn_based() ) {
                return std::nullopt;
            }
            const auto current_choices = context_entries( *candidate, you, here );
            const std::string choice_command = choice->command ? choice->command : "";
            if( std::none_of( current_choices.begin(), current_choices.end(), [&]( const auto &entry ) {
                return entry.visible && entry.enabled && entry.action == choice->action &&
                       choice_command == ( entry.command ? entry.command : "" );
            } ) ) {
                return std::nullopt;
            }
            if( choice->command ) {
                if( choice_command == "FP3D_STAIRS_UP" || choice_command == "FP3D_STAIRS_DOWN" ||
                    choice_command == "FP3D_PIPE_UP" || choice_command == "FP3D_PIPE_DOWN" ||
                    choice_command == "FP3D_ATTACK" ) {
                    return resolve( choice_command, candidate, you, here );
                }
                if( choice_command != "FP3D_GUARD" && choice_command != "FP3D_FOLLOW" ) {
                    return std::nullopt;
                }
                fp3d_inventory::operation operation;
                operation.kind = fp3d_inventory::operation_kind::follower_order;
                operation.talking_npc_id = npc_id;
                operation.destination_tile = candidate->position;
                operation.follower_command = choice_command == "FP3D_GUARD" ?
                                             npc_orders::kind::guard : npc_orders::kind::follow;
                fp3d_inventory::stage( std::move( operation ) );
                return request{ ACTION_ITEMACTION, std::nullopt, false };
            }
            action = choice->action;
            if( action == ACTION_NULL ) {
                return std::nullopt;
            }
        }
        if( action == ACTION_CHAT ) {
            if( !fp3d_journal::dialogue_target( you, here, npc_id, candidate->position ) ) {
                return std::nullopt;
            }
            fp3d_inventory::operation operation;
            operation.kind = fp3d_inventory::operation_kind::native;
            operation.native_action = ACTION_CHAT;
            operation.talking_npc_id = npc_id;
            operation.destination_tile = candidate->position;
            fp3d_inventory::stage( std::move( operation ) );
        }
        return request{ action, p, action == ACTION_PICKUP, action == ACTION_PICKUP };
    }
    return std::nullopt;
}
}
#endif
