#include "realtime_maple.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "activity_actor_definitions.h"
#include "character.h"
#include "creature_tracker.h"
#include "fp3d_ui_language.h"
#include "game.h"
#include "game_constants.h"
#include "inventory.h"
#include "item.h"
#include "item_location.h"
#include "line.h"
#include "map.h"
#include "map_selector.h"
#include "mapdata.h"
#include "messages.h"
#include "output.h"
#include "player_activity.h"
#include "realtime_item_work.h"
#include "realtime_modal_input.h"
#include "realtime_vehicle.h"
#include "submap.h"
#include "translations.h"
#include "type_id.h"
#include "uilist.h"
#include "units.h"

namespace realtime
{
namespace
{
const ter_str_id maple( "t_tree_maple" );
const ter_str_id tapped( "t_tree_maple_tapped" );
const quality_id tap_quality( "TREE_TAP" );
const itype_id sap( "maple_sap" );
constexpr auto last_update = "realtime_maple_turn";
constexpr auto sap_credit = "realtime_maple_credit";

bool reachable( const Character &who, const map &here, const tripoint_bub_ms &tile )
{
    if( !get_creature_tracker().continuous_projection() || !who.is_avatar() ||
        who.is_dead_state() || who.is_mounted() || who.in_sleep_state() || who.is_underwater() ||
        who.controlling_vehicle || !here.inbounds( tile ) || who.posz() != tile.z() ||
        square_dist( who.pos_bub( here ), tile ) != 1 || here.veh_at( tile ) || here.has_furn( tile ) ) {
        return false;
    }
    if( who.in_vehicle ) {
        const vehicle *ride = passenger_vehicle( here, who );
        return ride && vehicle_stationary_for_work( *ride );
    }
    return true;
}

item *collector( map &here, const tripoint_bub_ms &tile )
{
    // Match the first receiver used by map::produce_sap.
    for( item &it : here.i_at( tile ) ) {
        if( it.will_spill() || it.is_watertight_container() ) {
            return &it;
        }
    }
    return nullptr;
}

bool tools_ready( Character &who, bool installing )
{
    who.invalidate_crafting_inventory();
    const auto &tools = who.crafting_inventory();
    if( installing && !tools.has_quality( quality_id( "DRILL" ) ) ) {
        add_msg( m_info, _( "You need a tool to drill the crust to tap this maple tree." ) );
        return false;
    }
    if( !tools.has_quality( quality_id( "HAMMER" ) ) ) {
        add_msg( m_info, fp3d_ui::text( "You need a hammering tool for the tap.",
                                       "装卸采汁嘴需要锤击工具。" ) );
        return false;
    }
    return true;
}

bool movable( const Character &who, const map &here, const item_location &loc )
{
    return loc && !who.is_worn( *loc ) && !loc->is_irremovable() &&
           ( !who.is_wielding( *loc ) || who.can_unwield( *loc ).success() ) &&
           realtime_transfer_reachable( loc, who, PICKUP_RANGE ) &&
           ( loc.held_by( who ) || ( here.inbounds( loc.pos_abs() ) &&
                                     here.ter( loc.pos_bub( here ) ) != tapped ) );
}

std::string source_key( const Character &who, const map &here, const item_location &loc )
{
    if( loc.held_by( who ) ) {
        return "carried";
    }
    if( !here.inbounds( loc.pos_abs() ) ) {
        return {};
    }
    const auto pos = loc.pos_bub( here );
    return loc.pos_abs().to_string() + "/" + storage_fixture_key( here, pos );
}

bool valid( const player_activity &job, const Character &who, map &here )
{
    if( !here.inbounds( job.placement ) || job.str_values.size() != 6 ||
        ( job.targets.size() != 1 && job.targets.size() != 2 ) || job.moves_total <= 0 ||
        job.moves_left > job.moves_total ) {
        return false;
    }
    const auto tile = here.get_bub( job.placement );
    const auto &op = job.str_values[0];
    const bool install = op == "tap";
    const bool hang = op == "hang";
    if( !reachable( who, here, tile ) || here.ter( tile ) != ( install ? maple : tapped ) ||
        storage_fixture_key( here, tile ) != job.str_values[1] ||
        ( !install && !hang && op != "remove" && op != "take" ) ) {
        return false;
    }
    if( ( install || op == "remove" ) && job.moves_total != to_moves<int>( 20_seconds ) ) {
        return false;
    }
    const auto &tap = job.targets.front();
    if( !tap || tap->typeId().str() != job.str_values[2] || !tap->is_owned_by( who, true ) ||
        tap->get_quality_nonrecursive( tap_quality ) <= 0 ||
        source_key( who, here, tap ) != job.str_values[3] ) {
        return false;
    }
    const auto *fixed = maple_tap_at( here, tile );
    if( install ? ( fixed || !movable( who, here, tap ) ) : fixed != tap.get_item() ) {
        return false;
    }
    const auto *current = collector( here, tile );
    if( job.targets.size() == 1 ) {
        return !current && ( install || op == "remove" ) && job.str_values[4].empty();
    }
    const auto &vessel = job.targets[1];
    if( !vessel || tap == vessel || tap.eventually_contains( vessel ) ||
        vessel.eventually_contains( tap ) || !vessel->is_owned_by( who, true ) ||
        vessel->typeId().str() != job.str_values[4] || source_key( who, here, vessel ) != job.str_values[5] ) {
        return false;
    }
    if( install || hang ) {
        return !current && movable( who, here, vessel ) &&
               vessel->get_remaining_capacity_for_liquid( item( sap, calendar::turn_zero ), true ) > 0;
    }
    return current == vessel.get_item();
}

bool commit( player_activity &job, Character &who, map &here )
{
    const auto tile = here.get_bub( job.placement );
    const auto &op = job.str_values[0];
    const bool installing = op == "tap" || op == "hang";
    const bool change_tap = op == "tap" || op == "remove";
    if( change_tap && !tools_ready( who, installing ) ) {
        return false;
    }
    const auto destination = installing ? tile : who.pos_bub( here );
    if( !installing && ( !here.can_put_items_ter_furn( destination ) ||
                         here.has_flag( ter_furn_flag::TFLAG_DESTROY_ITEM, destination ) ) ) {
        return false;
    }
    if( !installing ) {
        // Include the final fraction since the last scheduled crop check.
        update_maple_sap( here, tile, 0_turns );
    }
    // Prepare both objects before taking the originals. Do not clear other items on the tile.
    const size_t first = change_tap ? 0 : 1;
    auto volume = 0_ml;
    for( size_t i = first; i < job.targets.size(); ++i ) {
        volume += job.targets[i]->volume();
    }
    if( volume > here.free_volume( destination ) ) {
        return false;
    }
    std::vector<item_location> placed;
    for( size_t i = first; i < job.targets.size(); ++i ) {
        item copy = *job.targets[i];
        if( i == 0 ) {
            copy.erase_var( last_update );
            copy.erase_var( sap_credit );
            if( installing ) {
                copy.set_var( last_update, to_turn<int>( calendar::turn ) );
            }
        }
        item &added = here.add_item( destination, std::move( copy ) );
        if( added.is_null() ) {
            for( auto &it : placed ) {
                it.remove_item();
            }
            return false;
        }
        placed.emplace_back( map_cursor( destination ), &added );
    }
    for( size_t i = first; i < job.targets.size(); ++i ) {
        job.targets[i].remove_item();
    }
    if( change_tap ) {
        here.ter_set( tile, installing ? tapped : maple );
    } else if( installing ) {
        // The previous interval had no receiver. Spilled sap cannot be recovered.
        job.targets.front()->set_var( last_update, to_turn<int>( calendar::turn ) );
        job.targets.front()->erase_var( sap_credit );
    }
    who.invalidate_crafting_inventory();
    who.invalidate_weight_carried_cache();
    if( installing ) {
        if( change_tap ) {
            add_msg( m_info, _( "You drill the maple tree crust and tap a %s into the prepared hole." ),
                     placed.front()->tname() );
        }
        if( job.targets.size() == 2 ) {
            add_msg( m_info, _( "You hang the %s under the spile to collect sap." ), placed.back()->tname() );
        } else {
            add_msg( m_info, _( "No container added.  The sap will just spill on the ground." ) );
        }
    } else {
        for( const auto &it : placed ) {
            add_msg( _( "You remove the %s." ), it->tname() );
        }
    }
    return true;
}
} // namespace

bool installed_maple_tap( const map &here, const tripoint_bub_ms &tile, const item &it )
{
    if( !here.inbounds( tile ) || here.ter( tile ) != tapped || !get_creature_tracker().continuous_projection() ) {
        return false;
    }
    // A second, loose spile on the tile is still an ordinary item.
    for( const item &candidate : here.maptile_at( tile ).get_items() ) {
        if( candidate.get_quality_nonrecursive( tap_quality ) > 0 ) {
            return &candidate == &it;
        }
    }
    return false;
}

item *maple_tap_at( map &here, const tripoint_bub_ms &tile )
{
    for( item &it : here.i_at( tile ) ) {
        if( it.get_quality_nonrecursive( tap_quality ) > 0 ) {
            return &it;
        }
    }
    return nullptr;
}

int maple_servings( item &tap, time_duration fallback )
{
    const int now = to_turn<int>( calendar::turn );
    const double last = tap.get_var( last_update, static_cast<double>( now ) - to_turns<int>( fallback ) );
    tap.set_var( last_update, now );
    if( !( last >= 0 && last < now ) ) {
        return 0;
    }

    // Integrate only early spring and late winter. Two off-season endpoints
    // can still enclose a whole production window when a region was unloaded.
    const auto season = calendar::season_length();
    const auto year = calendar::year_length();
    const auto window = 0.75 * season;
    const auto interval = window / ( 56 * 4 ); // 56 L at 250 ml per serving.
    if( interval <= 0_turns ) {
        return 0;
    }
    const auto produced_in_year = [&]( const time_point &when ) {
        const auto t = time_past_new_year( when );
        return std::min( t, 0.5 * season ) + std::max( 0_turns, t - 3.75 * season );
    };
    const auto start = time_point::from_turn( static_cast<int>( last ) );
    auto producing = window;
    if( calendar::turn - start < year ) {
        producing = produced_in_year( calendar::turn ) - produced_in_year( start );
        if( time_past_new_year( calendar::turn ) < time_past_new_year( start ) ) {
            producing += window;
        }
    }
    const int period = to_turns<int>( interval );
    const int credit = static_cast<int>( std::clamp( tap.get_var( sap_credit, 0.0 ),
                                        0.0, static_cast<double>( period - 1 ) ) );
    const int accumulated = credit + std::max( 0, to_turns<int>( producing ) );
    tap.set_var( sap_credit, accumulated % period );
    return accumulated / period;
}

bool start_maple_work( Character &who, map &here, const tripoint_bub_ms &tile,
                       maple_action action, const item_location &tap, const item_location &vessel )
{
    if( who.activity || !reachable( who, here, tile ) || !tap ||
        ( !tap.held_by( who ) && !here.inbounds( tap.pos_abs() ) ) ||
        ( vessel && !vessel.held_by( who ) && !here.inbounds( vessel.pos_abs() ) ) ) {
        return false;
    }
    const bool change_tap = action == maple_action::tap || action == maple_action::remove;
    if( !change_tap && !vessel ) {
        return false;
    }
    const int cost = change_tap ? to_moves<int>( 20_seconds ) :
                     std::max( 1, who.item_handling_cost( *vessel ) );
    const char *op = action == maple_action::tap ? "tap" : action == maple_action::remove ? "remove" :
                     action == maple_action::hang ? "hang" : "take";
    player_activity job( activity_id( "ACT_REALTIME_MAPLE" ), cost );
    job.placement = here.get_abs( tile );
    job.targets = { tap };
    job.str_values = { op, storage_fixture_key( here, tile ), tap->typeId().str(),
                       source_key( who, here, tap ), "", "" };
    if( vessel ) {
        job.targets.push_back( vessel );
        job.str_values[4] = vessel->typeId().str();
        job.str_values[5] = source_key( who, here, vessel );
    }
    if( !valid( job, who, here ) ) {
        return false;
    }
    if( change_tap && !tools_ready( who, action == maple_action::tap ) ) {
        return false;
    }
    if( cost <= to_moves<int>( 1_seconds ) ) {
        return commit( job, who, here );
    }
    who.assign_activity( job );
    return true;
}

void maple_do_turn( player_activity *job, Character *who )
{
    if( !valid( *job, *who, get_map() ) ) {
        job->set_to_null();
        add_msg( m_info, fp3d_ui::text( "Maple tap work interrupted.", "采汁操作已中断。" ) );
    }
}

void maple_finish( player_activity *job, Character *who )
{
    map &here = get_map();
    if( !valid( *job, *who, here ) || !commit( *job, *who, here ) ) {
        add_msg( m_info, _( "You can't do that right now." ) );
    }
    job->set_to_null();
}

void examine_maple( Character &who, map &here, const tripoint_bub_ms &tile )
{
    if( !live_menu_active() || who.activity || !reachable( who, here, tile ) ) {
        return;
    }
    const auto where = here.get_abs( tile );
    const bool install = here.ter( tile ) == maple;
    if( !install ) {
        update_maple_sap( here, tile, 0_turns );
    }
    item *fixed = maple_tap_at( here, tile );
    item *bucket = collector( here, tile );
    if( install ? fixed || bucket : here.ter( tile ) != tapped || !fixed ) {
        add_msg( m_info, _( "You can't do that right now." ) );
        return;
    }
    item_location tap;
    item_location vessel;
    if( fixed ) {
        tap = item_location( map_cursor( tile ), fixed );
    }
    if( bucket ) {
        vessel = item_location( map_cursor( tile ), bucket );
    }
    const auto current = [&, key = storage_fixture_key( here, tile )] {
        return !modal_input_interrupted() && !who.activity && here.get_abs( tile ) == where &&
               reachable( who, here, tile ) && storage_fixture_key( here, tile ) == key &&
               ( !fixed || ( tap && tap->is_owned_by( who, true ) ) ) &&
               ( !bucket || ( vessel && vessel->is_owned_by( who, true ) ) ) &&
               maple_tap_at( here, tile ) == fixed && collector( here, tile ) == bucket;
    };
    scoped_menu_target guard( current );
    if( !current() ) {
        return;
    }
    if( install ) {
        if( !tools_ready( who, true ) ) {
            return;
        }
        tap = g->inv_map_splice( [&]( const item_location &it ) {
            return movable( who, here, it ) && it->get_quality_nonrecursive( tap_quality ) > 0;
        }, _( "Use which tapping tool?" ), PICKUP_RANGE, _( "You don't have a tapping tool at hand." ) );
        if( !current() || !tap ) {
            return;
        }
    } else {
        enum { remove, hang, harvest, take };
        const auto source = pour_source( vessel );
        const bool ready = source && source->typeId() == sap && prepare_pour_source( who, source );
        uilist options;
        options.text = _( "Select an action" );
        options.addentry( remove, true, MENU_AUTOASSIGN, _( "Remove tap" ) );
        options.addentry( hang, !vessel, MENU_AUTOASSIGN,
                          _( "Add a container to receive the %s" ), item::nname( sap ) );
        options.addentry( harvest, ready, MENU_AUTOASSIGN, _( "Harvest current %s (%d)" ),
                          item::nname( sap ), ready ? source->charges : 0 );
        options.addentry( take, static_cast<bool>( vessel ), MENU_AUTOASSIGN, _( "Remove container" ) );
        options.query();
        if( !current() ) {
            return;
        }
        if( options.ret == remove || options.ret == take ) {
            start_maple_work( who, here, tile, options.ret == remove ? maple_action::remove :
                              maple_action::take, tap, vessel );
            return;
        }
        if( options.ret == harvest && ready && source ) {
            scoped_menu_target sap_guard( [&] {
                return source && source == pour_source( vessel ) && source->typeId() == sap;
            } );
            auto dest = g->inv_map_splice( [&]( const item_location &it ) {
                return it && source && plan_liquid_pour( who, source, it ).has_value();
            }, fp3d_ui::text( "Collect sap in which container?", "用哪个容器收取树汁？" ),
            1, _( "You don't have a container at hand." ) );
            if( !current() || !dest || !source || source != pour_source( vessel ) || source->typeId() != sap ) {
                return;
            }
            auto plan = plan_liquid_pour( who, source, dest );
            if( !plan ) {
                return;
            }
            const int limit = std::min( plan->amount, plan->available );
            int amount = limit;
            if( limit > 1 && !query_int( amount, true,
                                         fp3d_ui::text( "Amount to transfer (1–%d)", "转移数量（1–%d）" ), limit ) ) {
                return;
            }
            if( current() && amount > 0 && amount <= limit ) {
                plan->requested = amount;
                if( !start_liquid_pour( who, *plan ) ) {
                    add_msg( m_info, _( "You can't do that right now." ) );
                }
            }
            return;
        }
        if( options.ret != hang ) {
            return;
        }
    }
    scoped_menu_target spile( [&] {
        return tap && ( !install || movable( who, here, tap ) );
    } );
    const item sample( sap, calendar::turn_zero );
    vessel = g->inv_map_splice( [&]( const item_location &it ) {
        return tap && movable( who, here, it ) && it != tap && !it.eventually_contains( tap ) &&
               !tap.eventually_contains( it ) && it->get_remaining_capacity_for_liquid( sample, true ) > 0;
    }, _( "Use which container to collect sap?" ), PICKUP_RANGE, _( "You don't have a container at hand." ) );
    if( !current() || !tap || ( !install && !vessel ) ) {
        return;
    }
    if( install && !vessel &&
        ( !query_yn( fp3d_ui::text( "Install the tap without a container?", "不挂容器，直接安装采汁嘴？" ) ) ||
          !current() ) ) {
        return;
    }
    start_maple_work( who, here, tile, install ? maple_action::tap : maple_action::hang, tap, vessel );
}
} // namespace realtime
