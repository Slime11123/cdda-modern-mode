#include "veh_utils.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_compositor.h"
#include "fp3d_quick_menu.h"
#endif

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cmath>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "activity_actor_definitions.h"
#include "avatar.h"
#include "calendar.h"
#include "cata_imgui.h"
#include "character.h"
#include "coordinates.h"
#include "creature_tracker.h"
#include "realtime_vehicle.h"
#include "realtime_modal_input.h"
#include "debug.h"
#include "enums.h"
#include "fp3d_ui_language.h"
#include "game.h"
#include "game_constants.h"
#include "input_context.h"
#include "input_enums.h"
#include "inventory.h"
#include "item.h"
#include "item_location.h"
#include "line.h"
#include "map.h"
#include "memory_fast.h"
#include "messages.h"
#include "player_activity.h"
#include "point.h"
#include "options.h"
#include "requirements.h"
#include "translation.h"
#include "translations.h"
#include "uilist.h"
#include "units.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "vpart_position.h"
#include "vpart_range.h"

namespace veh_utils
{

int calc_xp_gain( const vpart_info &vp, const skill_id &sk, const Character &who )
{
    const auto iter = vp.install_skills.find( sk );
    if( iter == vp.install_skills.end() ) {
        return 0;
    }

    // how many levels are we above the requirement?
    const int lvl = std::max( static_cast<int>( who.get_skill_level( sk ) ) - iter->second, 1 );

    // scale xp gain per hour according to relative level
    // 0-1: 60 xp /h
    //   2: 15 xp /h
    //   3:  6 xp /h
    //   4:  4 xp /h
    //   5:  3 xp /h
    //   6:  2 xp /h
    //  7+:  1 xp /h
    return std::ceil( to_moves<double>( vp.install_moves ) /
                      to_moves<int>( 1_minutes * std::pow( lvl, 2 ) ) );
}

vehicle_part *most_repairable_part( vehicle &veh, Character &who )
{
    const inventory &inv = who.crafting_inventory();
    vehicle_part *vp_broken = nullptr;
    vehicle_part *vp_most_damaged = nullptr;
    int most_damage = 0;
    for( const vpart_reference &vpr : veh.get_all_parts() ) {
        vehicle_part &vp = vpr.part();
        const vpart_info &info = vpr.info();
        if( vp.removed
            || !vp.is_repairable()
            || veh.would_repair_prevent_flyable( vp, who ) ) {
            continue;
        }

        if( vp.is_broken() ) {
            if( who.meets_skill_requirements( info.install_skills ) &&
                info.install_requirements().can_make_with_inventory( inv, is_crafting_component ) ) {
                vp_broken = &vp;
            }
            continue;
        }

        if( who.meets_skill_requirements( info.repair_skills ) ) {
            const requirement_data reqs = info.repair_requirements() * vp.get_base().repairable_levels();
            if( reqs.can_make_with_inventory( inv, is_crafting_component ) ) {
                const int repairable_damage = vp.get_base().damage();
                if( repairable_damage > most_damage ) {
                    most_damage = repairable_damage;
                    vp_most_damaged = &vp;
                }
            }
        }
    }
    return vp_most_damaged != nullptr ? vp_most_damaged : vp_broken;
}

bool repair_part( map &here, vehicle &veh, vehicle_part &pt, Character &who )
{
    const vpart_info &vp = pt.info();

    const requirement_data reqs = pt.is_broken()
                                  ? vp.install_requirements()
                                  : vp.repair_requirements() * pt.get_base().repairable_levels();

    const inventory &inv = who.crafting_inventory( who.pos_bub(), PICKUP_RANGE, !who.is_npc() );
    inventory map_inv;
    // allow NPCs to use welding rigs they can't see ( on the other side of a vehicle )
    // as they have the handicap of not being able to use the veh interaction menu
    // or able to drag a welding cart etc.
    map_inv.form_from_map( who.pos_bub(), PICKUP_RANGE, &who, false, !who.is_npc() );
    if( !reqs.can_make_with_inventory( inv, is_crafting_component ) ) {
        who.add_msg_if_player( m_info, _( "You don't meet the requirements to repair the %s." ),
                               pt.name() );
        return false;
    }

    // consume items extracting any base item (which we will need if replacing broken part)
    item base( vp.base_item );
    if( who.is_avatar() && get_creature_tracker().continuous_projection() ) {
        std::vector<item> used;
        if( !realtime::consume_vehicle_requirements( *who.as_avatar(), reqs, used,
                pt.is_broken() ? vp.base_item : itype_id::NULL_ID() ) ) {
            who.add_msg_if_player( m_info, _( "You don't meet the requirements to repair the %s." ), pt.name() );
            return false;
        }
        for( item &obj : used ) {
            if( obj.typeId() == vp.base_item ) {
                base = std::move( obj );
            }
        }
    } else {
        for( const auto &e : reqs.get_components() ) {
            for( item &obj : who.consume_items( who.select_item_component( e, 1, map_inv ), 1,
                                                is_crafting_component ) ) {
                if( obj.typeId() == vp.base_item ) {
                    base = obj;
                }
            }
        }
        for( const auto &e : reqs.get_tools() ) {
            who.consume_tools( who.select_tool_component( e, 1, map_inv ), 1 );
        }
    }

    who.invalidate_crafting_inventory();

    for( const auto &sk : pt.is_broken() ? vp.install_skills : vp.repair_skills ) {
        who.practice( sk.first, calc_xp_gain( vp, sk.first, who ) );
    }

    // If part is broken, it will be destroyed and references invalidated
    const std::string partname = pt.name( false );
    const std::string startdurability = pt.get_base().damage_indicator();
    if( pt.is_broken() ) {
        const vpart_id vpid = pt.info().id;
        const point_rel_ms mount = pt.mount;
        const units::angle direction = pt.direction;
        const std::string variant = pt.variant;
        here.spawn_items( who.pos_bub( here ), pt.pieces_for_broken_part() );
        veh.remove_part( pt );
        const int partnum = veh.install_part( here, mount, vpid, std::move( base ) );
        if( partnum >= 0 ) {
            vehicle_part &vp = veh.part( partnum );
            vp.direction = direction;
            vp.variant = variant;
        }
        veh.part_removal_cleanup( here );
        who.add_msg_if_player( m_good, _( "You replace the %1$s's %2$s. (was %3$s)" ),
                               veh.name, partname, startdurability );
    } else {
        veh.set_hp( pt, pt.info().durability, true );
        who.add_msg_if_player( m_good, _( "You repair the %1$s's %2$s. (was %3$s)" ),
                               veh.name, partname, startdurability );
    }
    return true;
}

static bool usable_seed( const item_location &loc, const Character &who )
{
    return loc && loc->is_seed() && loc->count() > 0 && loc->empty() &&
           realtime_transfer_reachable( loc, who ) && who.can_drop( *loc ).success();
}

std::vector<seed_source> planter_seeds( Character &who )
{
    std::vector<seed_source> sources;
    for( item_location &loc : who.all_items_loc() ) {
        if( usable_seed( loc, who ) ) {
            sources.push_back( { loc->get_safe_reference(), loc->typeId(), loc->count() } );
        }
    }
    return sources;
}

int load_planter( Character &who, map &here, vehicle &car, int index,
                  const std::vector<seed_source> &sources, const itype_id &type, int requested )
{
    if( requested <= 0 || index < 0 || index >= car.part_count() || who.is_dead_state() ||
        who.is_mounted() || who.in_sleep_state() || realtime::modal_input_interrupted() ||
        car.is_locked || !realtime::vehicle_stationary_for_work( car ) ) {
        return 0;
    }
    vehicle_part &drill = car.part( index );
    const auto site = car.abs_part_pos( drill );
    if( drill.removed || drill.is_fake || !drill.is_available() ||
        !drill.info().has_flag( "PLANTER" ) || !drill.info().has_flag( VPFLAG_CARGO ) ||
        who.posz() != site.z() || square_dist( who.pos_abs(), site ) > 1 ) {
        return 0;
    }

    // Resolve the original piles in the current pocket tree. Never substitute
    // an identical seed picked up during either of the two prompts.
    std::map<const item *, item_location> carried;
    for( const item_location &loc : who.all_items_loc() ) {
        if( loc && loc->typeId() == type && usable_seed( loc, who ) ) {
            carried.emplace( loc.get_item(), loc );
        }
    }
    std::vector<item_location> selected;
    int needed = requested;
    for( const auto &source : sources ) {
        if( source.type != type ) {
            continue;
        }
        const auto found = carried.find( source.seed.get() );
        if( found == carried.end() || found->second->count() != source.count ) {
            return 0;
        }
        selected.push_back( found->second );
        carried.erase( found );
        needed -= std::min( needed, source.count );
        if( !needed ) {
            break;
        }
    }
    if( needed ) {
        return 0;
    }

    int moved = 0;
    for( item_location &loc : selected ) {
        if( !loc || moved == requested ) {
            break;
        }
        item portion = *loc;
        portion.set_age( 0_turns );
        const int amount = std::min( { requested - moved, loc->count(),
                                      car.get_items( drill ).amount_can_fit( portion ) } );
        if( amount <= 0 ) {
            break;
        }
        const bool partial = amount < loc->count();
        if( partial ) {
            portion.charges = amount;
            portion.realtime_item_id = 0;
        }
        if( !car.add_item( here, drill, portion ) ) {
            break;
        }
        if( partial ) {
            loc->charges -= amount;
            loc.on_contents_changed();
        } else {
            loc.remove_item();
        }
        moved += amount;
    }
    if( moved ) {
        who.invalidate_weight_carried_cache();
        who.invalidate_crafting_inventory();
    }
    return moved;
}

std::string arcade_site( const Character &who, map &here, const item_location &cabinet )
{
    const auto *cursor = cabinet ? cabinet.veh_cursor() : nullptr;
    if( !cursor || cursor->part < 0 || cursor->part >= cursor->veh.part_count() ||
        !get_creature_tracker().continuous_projection() || !who.is_avatar() ||
        who.is_dead_state() || who.in_sleep_state() || who.is_mounted() || who.is_underwater() ||
        who.is_blind() ) {
        return {};
    }
    vehicle &car = cursor->veh;
    const auto &part = car.part( cursor->part );
    if( !car.realtime_entity_id || !part.realtime_part_id || part.is_fake || part.removed ||
        !part.is_available() || !part.enabled || !part.info().has_flag( VPFLAG_ARCADE ) ||
        &part.get_base() != cabinet.get_item() || cabinet->is_broken() || car.is_locked ||
        !realtime::vehicle_stationary_for_work( car ) ) {
        return {};
    }
    const auto tile = cabinet.pos_abs();
    if( tile.z() != who.posz() || square_dist( who.pos_abs(), tile ) > 1 ||
        !here.inbounds( tile ) || veh_pointer_or_null( here.veh_at( tile ) ) != &car ) {
        return {};
    }
    // Enabled appliances are already billed by vehicle::power_parts. It
    // switches the part off when the circuit can no longer sustain the load.
    return std::to_string( car.realtime_entity_id ) + "/" + std::to_string( part.realtime_part_id ) +
           "/" + tile.to_string() + "/" + car.get_owner().str();
}

static bool arcade_program_matches( const player_activity &job, const std::string &program )
{
    if( program == "null" ) {
        return job.id().str() == "ACT_GENERIC_GAME" && job.moves_total == to_moves<int>( 1_hours );
    }
    return job.id().str() == "ACT_GAME" && job.moves_total == to_moves<int>( 15_minutes ) &&
           ( program == "robot_finds_kitten" || program == "snake_game" || program == "sokoban_game" ||
             program == "minesweeper_game" || program == "lightson_game" );
}

bool bind_arcade( player_activity &job, const Character &who, map &here,
                  const item_location &cabinet, const std::string &program )
{
    const std::string site = arcade_site( who, here, cabinet );
    if( site.empty() || !job.targets.empty() || !arcade_program_matches( job, program ) ) {
        return false;
    }
    // The grid may have run dry since the last power update. Check once at
    // submission, without walking the entire circuit every menu frame.
    const auto *cursor = cabinet.veh_cursor();
    if( !cursor || !cursor->veh.can_enable( here, cursor->veh.part( cursor->part ), true ) ) {
        return false;
    }
    job.targets.push_back( cabinet );
    job.str_values = { program, "realtime_arcade", site };
    return true;
}

bool valid_arcade( const player_activity &job, const Character &who, map &here )
{
    if( job.str_values.size() != 3 || job.str_values[1] != "realtime_arcade" ||
        job.str_values.front().empty() || job.str_values.back().empty() || job.targets.size() != 1 ) {
        return false;
    }
    return arcade_program_matches( job, job.str_values.front() ) &&
           arcade_site( who, here, job.targets.front() ) == job.str_values.back();
}

static bool usable_tool_station( const Character &who, const vehicle &car, int index )
{
    if( index < 0 || index >= car.part_count() || who.is_dead_state() || who.is_mounted() ||
        realtime::modal_input_interrupted() ) {
        return false;
    }
    const vehicle_part &vp = car.part( index );
    return !vp.removed && !vp.is_fake && vp.is_available() && vp.info().toolkit_info &&
           vp.info().has_flag( "VEH_TOOLS" ) && car.abs_part_pos( index ).z() == who.posz() &&
           square_dist( who.pos_abs(), car.abs_part_pos( index ) ) <= 1;
}

bool attach_tool( Character &who, vehicle &car, int index, item_location source )
{
    if( !usable_tool_station( who, car, index ) ||
        !realtime_transfer_reachable( source, who ) || !who.can_drop( *source ).success() ||
        !source->empty() || !source->toolmods().empty() ) {
        return false;
    }
    vehicle_part &vp = car.part( index );
    const itype_id type = source->typeId();
    const auto builtin = vp.info().get_pseudo_tools();
    auto &tools = car.get_tools( vp );
    if( !vp.info().toolkit_info->allowed_types.count( type ) ||
        std::any_of( builtin.begin(), builtin.end(), [&]( const auto &entry ) {
        return entry.first == type;
    } ) || std::any_of( tools.begin(), tools.end(), [&]( const item &tool ) {
        return tool.typeId() == type;
    } ) ) {
        return false;
    }
    const auto name = source->tname();
    tools.emplace_back( *source );
    source.remove_item();
    car.invalidate_mass();
    who.invalidate_crafting_inventory();
    who.add_msg_if_player( _( "You attach %s to %s." ), name, vp.name( false ) );
    return true;
}

bool detach_tool( Character &who, vehicle &car, int index, const safe_reference<item> &selected )
{
    if( !selected || !usable_tool_station( who, car, index ) ) {
        return false;
    }
    vehicle_part &vp = car.part( index );
    auto &tools = car.get_tools( vp );
    const auto match = std::find_if( tools.begin(), tools.end(), [&]( const item &tool ) {
        return &tool == selected.get();
    } );
    if( match == tools.end() || match->made_of( phase_id::LIQUID ) ) {
        return false;
    }
    const auto name = match->tname();
    if( !who.add_or_drop_with_msg( *match ) ) {
        return false;
    }
    tools.erase( match );
    car.invalidate_mass();
    who.invalidate_crafting_inventory();
    who.add_msg_if_player( _( "You detach %s from %s." ), name, vp.name( false ) );
    return true;
}

} // namespace veh_utils

veh_menu_item &veh_menu_item::text( const std::string &text )
{
    this->_text = text;
    return *this;
}

veh_menu_item &veh_menu_item::text_color( const nc_color text_color )
{
    this->_text_color = text_color;
    return *this;
}

veh_menu_item &veh_menu_item::desc( const std::string &desc )
{
    this->_desc = desc;
    return *this;
}

veh_menu_item &veh_menu_item::symbol( const int symbol )
{
    this->_symbol = symbol;
    return *this;
}

veh_menu_item &veh_menu_item::symbol_color( const nc_color symbol_color )
{
    this->_symbol_color = symbol_color;
    return *this;
}

veh_menu_item &veh_menu_item::enable( const bool enable )
{
    this->_enabled = enable;
    return *this;
}

veh_menu_item &veh_menu_item::select( const bool select )
{
    this->_selected = select;
    return *this;
}

veh_menu_item &veh_menu_item::skip_theft_check( const bool skip_theft_check )
{
    this->_check_theft = !skip_theft_check;
    return *this;
}

veh_menu_item &veh_menu_item::skip_locked_check( const bool skip_locked_check )
{
    this->_check_locked = !skip_locked_check;
    return *this;
}

static std::optional<input_event> veh_keybind( const std::optional<std::string> &hotkey )
{
    if( !hotkey.has_value() || hotkey->empty() ) {
        return std::nullopt;
    }

    const std::vector<input_event> hk = input_context( "VEHICLE" )
                                        .keys_bound_to( *hotkey, /* maximum_modifier_count = */ 1 );
    if( !hk.empty() ) {
        return hk.front();
    }

    return input_event();
}

veh_menu_item &veh_menu_item::hotkey( const char hotkey_char )
{
    this->_hotkey_action = std::nullopt;
    this->_hotkey_char = hotkey_char;
    return *this;
}

veh_menu_item &veh_menu_item::hotkey( const std::string &action )
{
    this->_hotkey_action = action;
    this->_hotkey_char = std::nullopt;
    return *this;
}

veh_menu_item &veh_menu_item::hotkey_auto()
{
    this->_hotkey_char = std::nullopt;
    this->_hotkey_action = std::nullopt;
    return *this;
}

bool veh_menu_item::devices_valid( bool notify ) const
{
    if( !_devices_valid || _devices_valid() ) {
        return true;
    }
    if( notify ) {
        add_msg( m_info, fp3d_ui::text( "The devices have changed. Select the action again.",
                                        "设备已发生变化，请重新选择操作。" ) );
    }
    return false;
}

veh_menu_item &veh_menu_item::watch_devices( vehicle &car, const std::string &feature,
        bool include_carried )
{
    if( !realtime::live_menu_active() ) {
        return *this;
    }
    struct device {
        std::uint64_t id;
        point_rel_ms mount;
        vpart_id type;
        bool enabled;
    };
    // get_avail_parts is a lazy range. Re-evaluating it in the callback alone
    // would also operate on newly installed parts with the same feature.
    const auto group = include_carried ? car.get_parts_including_carried( feature ) :
                       car.get_avail_parts( feature );
    std::vector<int> indices;
    for( const vpart_reference &ref : group ) {
        indices.push_back( ref.part_index() );
    }
    if( !realtime::ensure_part_identities( car, indices ) ) {
        _enabled = false;
        _devices_valid = [] { return false; };
        return *this;
    }
    std::vector<device> displayed;
    displayed.reserve( indices.size() );
    for( const int index : indices ) {
        const vehicle_part &part = car.part( index );
        displayed.push_back( { part.realtime_part_id, part.mount, part.info().id, part.enabled } );
    }
    // Only scan the selected group at submission, never every frame. Camera
    // systems chain two checks for the cameras and their controls.
    _devices_valid = [previous = std::move( _devices_valid ), chassis = car.get_safe_reference(),
                      group, displayed = std::move( displayed )] {
        if( !chassis || ( previous && !previous() ) ) {
            return false;
        }
        auto next = displayed.begin();
        for( const vpart_reference &ref : group ) {
            const vehicle_part &part = ref.part();
            if( next == displayed.end() || next->id != part.realtime_part_id ||
                next->mount != part.mount || next->type != part.info().id || next->enabled != part.enabled ) {
                return false;
            }
            ++next;
        }
        return next == displayed.end();
    };
    return *this;
}

veh_menu_item &veh_menu_item::on_submit( const std::function<void()> &on_submit )
{
    this->_on_submit = on_submit;
    return *this;
}

veh_menu_item &veh_menu_item::on_select( const std::function<void()> &on_select )
{
    this->_on_select = on_select;
    return *this;
}

veh_menu_item &veh_menu_item::keep_menu_open( const bool keep_menu_open )
{
    this->_keep_menu_open = keep_menu_open;
    return *this;
}

veh_menu_item &veh_menu_item::location( const std::optional<tripoint> &location,
                                        std::optional<int> follow_part )
{
    this->_location = location;
    _location_part = follow_part;
    return *this;
}

veh_menu::veh_menu( vehicle &veh, const std::string &title ) : title( title ), veh( veh )
{
    if( realtime::live_menu_active() ) {
        live_chassis = veh.get_safe_reference();
    }
}

veh_menu::veh_menu( vehicle *veh, const std::string &title ) : veh_menu( *veh, title )
{
}

void veh_menu::watch_part( int index )
{
    if( !live_chassis ) {
        return;
    }
    if( !*live_chassis || !realtime::ensure_part_identity( veh, index ) ) {
        part_checks.emplace_back( [] { return false; } );
        return;
    }
    const vehicle_part &vp = veh.part( index );
    // A repair or a parts-list compaction can reuse an index while the world runs.
    part_checks.emplace_back( [&car = veh, index, id = vp.realtime_part_id, type = vp.info().id,
                               mount = vp.mount, available = vp.is_available(), open = vp.open,
                               locked = vp.locked, enabled = vp.enabled,
                               fuel = vp.info().engine_info ? std::optional<itype_id>( vp.fuel_current() ) :
                               std::nullopt] {
        if( index >= car.part_count() ) {
            return false;
        }
        const vehicle_part &now = car.part( index );
        return !now.removed && !now.is_fake && now.realtime_part_id == id && now.mount == mount &&
               now.info().id == type && now.is_available() == available && now.open == open &&
               now.locked == locked && now.enabled == enabled && ( !fuel || now.fuel_current() == *fuel );
    } );

    if( vp.info().has_flag( "CAPTURE_MONSTER_VEH" ) ) {
        const auto &base = vp.get_base();
        part_checks.emplace_back( [&car = veh, index, name = base.get_var( "contained_name" ),
                                   contents = base.get_var( "contained_json" )] {
            const auto &current = car.part( index ).get_base();
            return current.get_var( "contained_name" ) == name && current.get_var( "contained_json" ) == contents;
        } );
    }

    // A tiedown can change from loading to unloading without a part change.
    if( vp.info().has_flag( "FURNITURE_TIEDOWN" ) ) {
        part_checks.emplace_back( [&car = veh, index,
                                   load = vp.get_base().get_var( "tied_down_furniture" )] {
            return car.part( index ).get_base().get_var( "tied_down_furniture" ) == load;
        } );
    }

    // A nested tool list can outlive a storage vector reallocation. A
    // replacement of the same type must not inherit the old selection.
    if( vp.info().toolkit_info ) {
        std::vector<std::pair<safe_reference<item>, itype_id>> tools;
        for( item &tool : veh.get_tools( veh.part( index ) ) ) {
            tools.emplace_back( tool.get_safe_reference(), tool.typeId() );
        }
        part_checks.emplace_back( [&car = veh, index, tools = std::move( tools ), owner = veh.get_owner()] {
            // handle_potential_theft can assign an unowned vehicle to the
            // interacting character between validation and submission.
            if( car.get_owner() != owner && !car.is_owned_by( get_player_character() ) ) {
                return false;
            }
            const auto &current = car.get_tools( car.part( index ) );
            return std::equal( current.begin(), current.end(), tools.begin(), tools.end(),
            []( const item &tool, const auto &entry ) {
                return entry.first.get() == &tool && entry.second == tool.typeId();
            } );
        } );
    }

    // A cleaning cycle applies to the load the player saw, including while
    // choosing detergent in a nested menu. Never retain a vehicle_stack here.
    if( !vp.enabled && ( vp.info().has_flag( VPFLAG_WASHING_MACHINE ) ||
                         vp.info().has_flag( VPFLAG_DISHWASHER ) ||
                         vp.info().has_flag( VPFLAG_AUTOCLAVE ) ) ) {
        struct load_entry {
            safe_reference<item> object;
            itype_id type;
            int count;
        };
        std::vector<load_entry> load;
        for( item &object : veh.get_items( veh.part( index ) ) ) {
            load.push_back( { object.get_safe_reference(), object.typeId(), object.count() } );
        }
        // The part check immediately above runs first and validates the index.
        part_checks.emplace_back( [&car = veh, index, load = std::move( load )] {
            const auto items = car.get_items( car.part( index ) );
            return std::equal( items.begin(), items.end(), load.begin(), load.end(),
            []( const item &object, const load_entry &entry ) {
                return entry.object.get() == &object && entry.type == object.typeId() &&
                       entry.count == object.count();
            } );
        } );
    }
}

bool veh_menu::watch_work_site( const Character &who, int index )
{
    if( !live_chassis ) {
        return false;
    }
    watch_part( index );
    if( !live_targets_valid() ) {
        return false;
    }
    const auto site = veh.abs_part_pos( index );
    part_checks.emplace_back( [&car = veh, &who, index, site, origin = who.pos_abs(),
                               owner = veh.get_owner(), pose = realtime::ground_vehicle_pose( veh )] {
        const auto current = realtime::ground_vehicle_pose( car );
        return pose.x == current.x && pose.y == current.y && pose.heading == current.heading &&
               !who.is_dead_state() && !who.in_sleep_state() && !who.is_mounted() &&
               who.pos_abs() == origin && site.z() == origin.z() && square_dist( site, origin ) <= 1 &&
               car.abs_part_pos( index ) == site && car.part( index ).is_available() &&
               !car.is_locked && car.get_owner() == owner && realtime::vehicle_stationary_for_work( car );
    } );
    return live_targets_valid();
}

void veh_menu::watch_reservoir( int index )
{
    if( !live_chassis ) {
        return;
    }
    watch_part( index );
    if( !live_targets_valid() ) {
        return;
    }
    // Only material selectors depend on the exact contents. Ordinary vehicle
    // controls should remain open while a running engine draws fuel.
    const auto liquid = []( const vehicle_part &part ) {
        return part.is_tank() && !part.get_base().empty() &&
               part.get_base().legacy_front().made_of( phase_id::LIQUID );
    };
    const vehicle_part &vp = veh.part( index );
    std::optional<safe_reference<item>> contents;
    if( liquid( vp ) ) {
        contents = veh.part_base( index )->legacy_front().get_safe_reference();
    }
    part_checks.emplace_back( [&car = veh, index, type = vp.ammo_current(), amount = vp.ammo_remaining(),
                               liquid, contents] {
        const vehicle_part &part = car.part( index );
        return part.is_available() && part.ammo_current() == type && part.ammo_remaining() == amount &&
               liquid( part ) == contents.has_value() &&
               ( !contents || contents->get() == &part.get_base().legacy_front() );
    } );
}

bool veh_menu::live_targets_valid() const
{
    return !live_chassis || ( *live_chassis && !realtime::modal_input_interrupted() &&
                              std::all_of( part_checks.begin(), part_checks.end(), []( const auto &check ) {
        return check();
    } ) );
}

veh_menu_item &veh_menu::add( const std::string &txt )
{
    veh_menu_item item;
    item._text = txt;
    this->items.push_back( item );
    return items.back();
}

size_t veh_menu::get_items_size() const
{
    return items.size();
}

std::vector<veh_menu_item> veh_menu::get_items() const
{
    return items;
}

void veh_menu::sort( const std::function<int( const veh_menu_item &a, const veh_menu_item &b )>
                     &comparer )
{
    std::sort( items.begin(), items.end(), comparer );
}

std::vector<tripoint> veh_menu::get_locations() const
{
    std::vector<tripoint> locations;

    for( const veh_menu_item &it : items ) {
        if( it._location.has_value() ) {
            locations.push_back( it._location.value() );
        }
    }

    return locations;
}

void veh_menu::reset( bool keep_last_selected )
{
    last_selected = keep_last_selected ? last_selected : std::nullopt;
    items.clear();
    part_checks.clear();
}

std::vector<uilist_entry> veh_menu::get_uilist_entries() const
{
    std::vector<uilist_entry> entries;

    for( size_t i = 0; i < items.size(); i++ ) {
        const veh_menu_item &it = items[i];
        uilist_entry entry( it._text, std::nullopt );
        if( it._hotkey_action.has_value() ) {
            entry = uilist_entry( it._text, veh_keybind( it._hotkey_action ) );
        } else if( it._hotkey_char.has_value() ) {
            entry = uilist_entry( it._text, it._hotkey_char.value() );
        }

        entry.retval = static_cast<int>( i );
        entry.desc = it._desc;
        entry.enabled = it._enabled;
        entry.text_color = it._text_color;
        if( it._symbol != 0 ) {
            entry.extratxt.color = it._symbol_color;
            entry.extratxt.sym = it._symbol;
        }

        if( it._check_locked && veh.is_locked ) {
            entry.enabled = false;
            if( !entry.desc.empty() ) {
                entry.desc += "\n";
            }
            entry.desc += _( "Vehicle is locked." );
        }

        entries.push_back( entry );
    }

    return entries;
}

class veh_menu_cb : public uilist_callback
{
    public:
        explicit veh_menu_cb( const std::vector<tripoint> &pts ) : points( pts ) {
            last = INT_MIN;
            avatar &player_character = get_avatar();
            last_view = player_character.view_offset;
            terrain_draw_cb = make_shared_fast<game::draw_callback_t>( [this, &player_character]() {
                if( draw_trail && last >= 0 && static_cast<size_t>( last ) < points.size() ) {
                    g->draw_trail_to_square( player_character.view_offset, true );
                }
            } );
            g->add_draw_callback( terrain_draw_cb );
        }

        ~veh_menu_cb() override {
            get_avatar().view_offset = last_view;
        }

        std::function<void()> on_select;
        bool draw_trail = true;
        std::function<std::optional<tripoint_rel_ms>( int )> follow;
    private:
        const std::vector< tripoint > &points;
        int last; // to suppress redrawing
        tripoint_rel_ms last_view; // to reposition the view after selecting
        shared_ptr_fast<game::draw_callback_t> terrain_draw_cb;

        void refresh( uilist *menu ) override {
            if( follow && last == menu->selected ) {
                const auto offset = follow( last );
                if( offset && get_avatar().view_offset != *offset ) {
                    get_avatar().view_offset = *offset;
                    g->invalidate_main_ui_adaptor();
                }
            }
        }

        void select( uilist *menu ) override {
            if( last == menu->selected ) {
                return;
            }
            last = menu->selected;
            avatar &player_character = get_avatar();
            if( menu->selected < 0 || menu->selected >= static_cast<int>( points.size() ) ) {
                player_character.view_offset = tripoint_rel_ms::zero;
            } else {
                const tripoint &center = points[menu->selected];
                player_character.view_offset = tripoint_rel_ms( center - player_character.pos_bub().raw() );
                // Remove next line if/when it's wanted/safe to shift view to other zlevels
                player_character.view_offset.z() = 0;
            }
            refresh( menu );
            g->invalidate_main_ui_adaptor();
            if( on_select ) {
                on_select();
                map &here = get_map(); // TODO: Handle getting the correct map.
                here.invalidate_map_cache( here.get_abs_sub().z() );
            }
        }
};

void veh_menu::query_adjacent( bool allow_autoselect )
{
    if( items.empty() || !live_targets_valid() ) {
        return;
    }
    if( allow_autoselect && items.size() == 1 && get_option<bool>( "AUTOSELECT_SINGLE_VALID_TARGET" ) ) {
        submit( 0 );
        return;
    }
#if defined(TILES) && defined(ENABLE_FP3D)
    if( fp3d_compositor::survival_menu_available() ) {
        int page = 0;
        query_radial( page );
        return;
    }
#endif
    query();
}

bool veh_menu::query()
{
    if( !live_targets_valid() || ( live_chassis && items.empty() ) ) {
        return false;
    }
    if( items.empty() ) {
        debugmsg( "veh_menu::query() called with empty items" );
        return false;
    }

    uilist menu;

    menu.input_category = "VEHICLE";
    for( const veh_menu_item &it : items ) {
        if( it._hotkey_action.has_value() ) {
            menu.additional_actions.emplace_back( it._hotkey_action.value(), translation() );
        }
    }

    menu.title = title;
    menu.entries = get_uilist_entries();
    menu.desc_enabled = std::any_of( menu.entries.begin(), menu.entries.end(),
    []( const uilist_entry & it ) {
        return !it.desc.empty();
    } );
    menu.hilight_disabled = true;

    const std::vector<tripoint> locations = get_locations();
    veh_menu_cb cb( locations );

    if( live_chassis ) {
        cb.follow = [this]( int row ) -> std::optional<tripoint_rel_ms> {
            if( static_cast<size_t>( row ) >= items.size() || !items[row]._location_part ||
                !live_targets_valid() ) {
                return std::nullopt;
            }
            const int index = *items[row]._location_part;
            if( index < 0 ) {
                return tripoint_rel_ms::zero;
            }
            tripoint_rel_ms offset = veh.bub_part_pos( get_map(), index ) - get_avatar().pos_bub();
            offset.z() = 0;
            return offset;
        };
    }
    cb.on_select = [this, &menu]() {
        if( static_cast<size_t>( menu.selected ) < items.size() && live_targets_valid() &&
            items[menu.selected]._on_select ) {
            items[menu.selected]._on_select();
        }
    };

    if( locations.size() == items.size() ) { // all items have valid location attached
        menu.callback = &cb;
        menu.desired_bounds = { 4.0, -1.0, -1.0, -1.0 };
    } else {
        menu.callback = nullptr;
    }

    if( last_selected.has_value() ) { // have selection from previous query
        menu.selected = std::min( static_cast<int>( items.size() ) - 1, last_selected.value() );
    } else { // find first element with select enabled
        for( menu.selected = 0; menu.selected < static_cast<int>( items.size() ); menu.selected++ ) {
            if( items[menu.selected]._selected ) {
                break; // found first selected element
            }
        }
    }
    {
        realtime::scoped_menu_target guard( [this] { return live_targets_valid(); } );
        menu.query();
    }
    last_selected = menu.selected;

    return submit( static_cast<size_t>( menu.ret ) );
}

#if defined(TILES) && defined(ENABLE_FP3D)
bool veh_menu::query_radial( int &page, const std::function<bool()> &rebuild )
{
    if( !live_targets_valid() ) {
        return false;
    }
    std::optional<int> choice;
    {
        realtime::scoped_menu_target guard( [this] { return live_targets_valid(); } );
        choice = fp3d_quick_menu::show_paged( get_uilist_entries(), title, page );
    }
    if( !choice || static_cast<size_t>( *choice ) >= items.size() || !live_targets_valid() ) {
        return false;
    }
    const size_t index = static_cast<size_t>( *choice );
    if( rebuild ) {
        // Device callbacks can capture part pointers or positions. Never invoke
        // one from before a live input wait, or a different row at the same index.
        const auto text = items[index]._text;
        const auto hotkey = items[index]._hotkey_action;
        if( !items[index]._enabled || !items[index].devices_valid( true ) || !rebuild() ||
            index >= items.size() ||
            items[index]._text != text || items[index]._hotkey_action != hotkey ) {
            return false;
        }
    }
    return submit( index );
}
#endif

bool veh_menu::submit( size_t index )
{
    if( index >= items.size() || !live_targets_valid() ) {
        return false;
    }
    const veh_menu_item &chosen = items[index];
    if( !chosen._enabled || ( chosen._check_locked && veh.is_locked ) || !chosen.devices_valid( true ) ) {
        return false;
    }
    if( chosen._check_theft ) {
        realtime::scoped_menu_target guard( [this] { return live_targets_valid(); } );
        if( !veh.handle_potential_theft( get_player_character() ) ) {
            return false;
        }
    }
    if( !live_targets_valid() || ( live_chassis && chosen._check_locked && veh.is_locked ) ||
        !chosen.devices_valid( true ) ) {
        return false;
    }

    if( !chosen._on_submit ) {
        debugmsg( "selected veh_menu_item has no attached std::function" );
        return false;
    }

    chosen._on_submit();
    // A successful action can change the watched parts. Rebuild their checks
    // on the next query, but never touch a chassis removed in a nested menu.
    if( live_chassis && ( !*live_chassis || realtime::modal_input_interrupted() ) ) {
        return false;
    }

    veh.refresh( );
    map &here = get_map();
    here.invalidate_visibility_cache();
    here.invalidate_map_cache( here.get_abs_sub().z() );

    return chosen._keep_menu_open;
}
