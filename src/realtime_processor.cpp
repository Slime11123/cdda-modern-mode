#include "realtime_processor.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "activity_actor_definitions.h"
#include "character.h"
#include "creature_tracker.h"
#include "flag.h"
#include "fp3d_ui_language.h"
#include "game_constants.h"
#include "item.h"
#include "itype.h"
#include "line.h"
#include "map.h"
#include "map_selector.h"
#include "mapdata.h"
#include "messages.h"
#include "player_activity.h"
#include "realtime_item_work.h"
#include "realtime_vehicle.h"
#include "recipe.h"
#include "requirements.h"
#include "type_id.h"
#include "units.h"

namespace realtime
{
namespace
{
const itype_id charcoal( "charcoal" );
const itype_id unfinished( "unfinished_charcoal" );
const itype_id unfinished_carbide( "unfinished_cac2" );
const itype_id carbide( "chem_carbide" );
const furn_str_id kiln( "f_kiln_empty" );
const furn_str_id kiln_metal( "f_kiln_metal_empty" );
const furn_str_id kiln_portable( "f_kiln_portable_empty" );
const furn_str_id kiln_full( "f_kiln_full" );
const furn_str_id metal_full( "f_kiln_metal_full" );
const furn_str_id portable_full( "f_kiln_portable_full" );
const furn_str_id arc_full( "f_arcfurnace_full" );
const furn_str_id arc_empty( "f_arcfurnace_empty" );
const furn_str_id stook( "f_stook_empty" );
const furn_str_id drying( "f_stook_full" );
constexpr auto drying_start = "realtime_stook_start";

bool kiln_site( const furn_id &fixture )
{
    return fixture == kiln || fixture == kiln_metal || fixture == kiln_portable;
}

bool take_from( const furn_id &fixture, const item &it, bool coal )
{
    return kiln_site( fixture ) || fixture == stook || ( it.typeId() == charcoal ) == coal;
}
const itype_id plume( "fake_smoke_plume" );
const itype_id grain( "fake_milling_item" );

bool reachable( const Character &who, const map &here, const tripoint_bub_ms &tile )
{
    if( !get_creature_tracker().continuous_projection() || !who.is_avatar() ||
        who.is_dead_state() || who.is_mounted() || who.in_sleep_state() || who.is_underwater() ||
        who.controlling_vehicle || !here.inbounds( tile ) || who.posz() != tile.z() ||
        square_dist( who.pos_bub( here ), tile ) != 1 || here.veh_at( tile ) ) {
        return false;
    }
    if( who.in_vehicle ) {
        const vehicle *ride = passenger_vehicle( here, who );
        return ride && vehicle_stationary_for_work( *ride );
    }
    return true;
}

std::string site( const map &here, const tripoint_bub_ms &tile )
{
    return here.ter( tile ).id().str() + "/" + storage_fixture_key( here, tile );
}

std::string stamp( const item &it )
{
    return it.typeId().str() + "/" + std::to_string( it.count() );
}

std::string source( const item_location &loc, const Character &who, const map &here )
{
    if( loc.held_by( who ) ) {
        return "carried";
    }
    return here.inbounds( loc.pos_abs() ) ?
           loc.pos_abs().to_string() + "/" + site( here, loc.pos_bub( here ) ) : "";
}

bool marker( const item &it )
{
    return it.typeId() == grain || it.typeId() == plume;
}

// The first target of a fire activity is the tool. Everything after it is
// the rack inventory. Transfer activities keep their sources after the batch.
bool same_batch( const player_activity &job, const Character &who, map &here,
                 size_t first, size_t key, size_t count )
{
    if( !here.inbounds( job.placement ) || job.targets.size() < first + count ||
        job.str_values.size() < key + 1 + count ) {
        return false;
    }
    const auto tile = here.get_bub( job.placement );
    if( !reachable( who, here, tile ) || site( here, tile ) != job.str_values[key] ||
        here.i_at( tile ).size() != count ) {
        return false;
    }
    std::unordered_set<const item *> batch;
    for( size_t i = 0; i < count; ++i ) {
        const auto &loc = job.targets[first + i];
        if( !loc || stamp( *loc ) != job.str_values[key + 1 + i] ||
            ( !marker( *loc ) && !loc->is_owned_by( who, true ) ) ) {
            return false;
        }
        batch.insert( loc.get_item() );
    }
    for( const item &it : here.i_at( tile ) ) {
        if( !batch.count( &it ) ) {
            return false;
        }
    }
    return true;
}

void add_batch( player_activity &job, map &here, const tripoint_bub_ms &tile )
{
    job.placement = here.get_abs( tile );
    job.str_values.push_back( site( here, tile ) );
    for( item &it : here.i_at( tile ) ) {
        job.targets.emplace_back( map_cursor( tile ), &it );
        job.str_values.push_back( stamp( it ) );
    }
}

bool valid( const player_activity &job, const Character &who, map &here )
{
    const size_t n = job.targets.size();
    if( job.index < 0 || static_cast<size_t>( job.index ) > n || job.values.size() != n ||
        job.str_values.size() != 2 + n || job.moves_total <= 0 || job.moves_left > job.moves_total ||
        !same_batch( job, who, here, 0, 1, job.index ) ) {
        return false;
    }
    const auto tile = here.get_bub( job.placement );
    const auto fixture = here.furn( tile );
    const auto &f = fixture.id().str();
    const bool wood = kiln_site( fixture );
    const bool grain_stack = fixture == stook;
    const bool mill = f == "f_wind_mill" || f == "f_water_mill";
    const bool rack = f == "f_smoking_rack" || f == "f_metal_smoking_rack";
    const bool burning = f == "f_smoking_rack_active" || f == "f_metal_smoking_rack_active";
    const auto &op = job.str_values[0];
    const bool load = op == "load" || op == "fuel";
    const bool coal = op == "fuel" || op == "rake";
    const size_t existing = job.index;
    if( ( !load && op != "unload" && op != "rake" ) ||
        ( !rack && !( ( mill || wood || grain_stack ) && !coal ) && !( burning && op == "rake" ) ) ||
        load != ( n > existing ) ) {
        return false;
    }

    units::volume volume = 0_ml;
    int64_t fuel = 0;
    std::unordered_set<const item *> selected;
    for( size_t i = 0; i < n; ++i ) {
        const auto &loc = job.targets[i];
        const int qty = job.values[i];
        if( !loc || qty < 0 || qty > loc->count() ) {
            return false;
        }
        if( i < existing ) {
            const bool take = !load && !marker( *loc ) && take_from( fixture, *loc, coal );
            if( qty != ( take ? loc->count() : 0 ) ) {
                return false;
            }
            if( marker( *loc ) || ( !load && !take ) ) {
                continue;
            }
            if( take ) {
                selected.insert( loc.get_item() );
            }
        } else {
            const int radius = &who == &get_player_character() ? PICKUP_RANGE : 1;
            if( qty == 0 || !realtime_transfer_reachable( loc, who, radius ) ||
                ( !loc.held_by( who ) && loc.pos_abs() == job.placement ) ||
                who.is_worn( *loc ) || loc->is_irremovable() ||
                ( who.is_wielding( *loc ) && !who.can_unwield( *loc ).success() ) ||
                !selected.insert( loc.get_item() ).second ||
                stamp( *loc ) + "/" + source( loc, who, here ) != job.str_values[2 + i] ||
                ( coal ? loc->typeId() != charcoal :
                  wood ? !kiln_input( *loc ) :
                  grain_stack ? !stook_input( *loc ) :
                  loc->rotten() || ( mill ? mill_lot( *loc ) <= 0 || !is_crafting_component( *loc ) :
                                     !loc->has_flag( flag_SMOKABLE ) ) ) ) {
                return false;
            }
        }
        if( load && ( rack || burning ) && loc->typeId() == charcoal ) {
            fuel += i < existing ? loc->count() : qty;
        } else if( i >= existing && qty < loc->count() ) {
            item portion = *loc;
            portion.charges = qty;
            volume += portion.volume();
        } else {
            volume += loc->volume();
        }
    }
    if( selected.empty() ) {
        return false;
    }
    for( size_t i = existing; i < n; ++i ) {
        auto loc = job.targets[i];
        while( loc.has_parent() ) {
            loc = loc.parent_item();
            if( !loc || selected.count( loc.get_item() ) ) {
                return false;
            }
        }
    }
    if( !load ) {
        const auto dest = who.pos_bub( here );
        return here.can_put_items_ter_furn( dest ) && here.free_volume( dest ) >= volume;
    }
    if( coal ) {
        const auto *tool = fixture->crafting_pseudo_item_type();
        const auto ammo = fixture->crafting_ammo_item_types();
        return tool && !ammo.empty() && ammo.front()->ammo &&
               fuel <= item( tool ).ammo_capacity( ammo.front()->ammo->type );
    }
    if( wood || grain_stack ) {
        return volume <= here.max_volume( tile );
    }
    return volume <= ( f == "f_metal_smoking_rack" ? 15_liter : 20_liter );
}

bool commit( player_activity &job, Character &who, map &here )
{
    if( !valid( job, who, here ) ) {
        return false;
    }
    const auto dest = static_cast<size_t>( job.index ) == job.targets.size() ?
                      who.pos_bub( here ) : here.get_bub( job.placement );
    // Avoid merging stacks until the whole transfer has succeeded.
    std::vector<item_location> placed;
    for( size_t i = 0; i < job.targets.size(); ++i ) {
        if( job.values[i] == 0 ) {
            continue;
        }
        item copy = *job.targets[i];
        if( job.values[i] < copy.count() ) {
            copy.charges = job.values[i];
            copy.realtime_item_id = 0;
        }
        item &added = here.add_item( dest, std::move( copy ) );
        if( added.is_null() ) {
            for( auto &loc : placed ) {
                loc.remove_item();
            }
            return false;
        }
        placed.emplace_back( map_cursor( dest ), &added );
    }
    for( size_t i = 0; i < job.targets.size(); ++i ) {
        auto &loc = job.targets[i];
        if( job.values[i] == 0 ) {
            continue;
        }
        if( job.values[i] == loc->count() ) {
            loc.remove_item();
        } else {
            loc->charges -= job.values[i];
            loc.on_contents_changed();
        }
    }
    who.invalidate_crafting_inventory();
    who.invalidate_weight_carried_cache();
    return true;
}
} // namespace

heat_processor heat_processor_at( const furn_id &fixture )
{
    if( kiln_site( fixture ) ) {
        return heat_processor::kiln;
    }
    if( fixture == kiln_full || fixture == metal_full || fixture == portable_full ) {
        return heat_processor::firing;
    }
    const auto &id = fixture.id().str();
    if( id == "f_smoking_rack" || id == "f_metal_smoking_rack" ) {
        return heat_processor::rack;
    }
    if( id == "f_smoking_rack_active" || id == "f_metal_smoking_rack_active" ) {
        return heat_processor::smoking;
    }
    return heat_processor::none;
}

bool valid_processor_transfer( const player_activity &job, const Character &who, map &here )
{
    return job.id().str() == "ACT_REALTIME_PROCESSOR" && job.moves_left > 0 && valid( job, who, here );
}

void bind_processor( player_activity &act, map &here, const tripoint_bub_ms &tile )
{
    act.str_values.emplace_back( "processor" );
    add_batch( act, here, tile );
}

bool processor_unchanged( const player_activity &act, const Character &who, map &here )
{
    const bool fire = act.id().str() == "ACT_START_FIRE";
    const size_t first = fire ? 1 : 0;
    const size_t key = fire ? 5 : 1;
    const bool tinder = fire && !act.str_values.empty() && act.str_values.back() == "kiln_tinder";
    if( act.targets.size() < first + tinder || act.get_str_value( key - 1 ) != "processor" ||
        act.str_values.size() != key + 1 + act.targets.size() - first ||
        !same_batch( act, who, here, first, key, act.targets.size() - first - tinder ) ) {
        return false;
    }
    if( fire ) {
        const auto &tool = act.targets.front();
        if( !tool || ( !tool.held_by( who ) && tool.pos_abs() == act.placement ) ) {
            return false;
        }
        const auto tile = here.get_bub( act.placement );
        if( tinder ) {
            const auto &fuel = act.targets.back();
            return kiln_site( here.furn( tile ) ) && realtime_transfer_reachable( fuel, who, PICKUP_RANGE ) &&
                   fuel->has_flag( flag_TINDER ) && fuel->count() > 0 && fuel != tool &&
                   !fuel.eventually_contains( tool ) && !tool.eventually_contains( fuel ) &&
                   ( fuel.held_by( who ) || fuel.pos_abs() != act.placement );
        }
        if( kiln_site( here.furn( tile ) ) && tool->has_flag( flag_REQUIRES_TINDER ) ) {
            return here.tinder_at( tile );
        }
    }
    return true;
}

bool kiln_input( const item &it )
{
    static const std::set<material_id> materials{ material_id( "wood" ), material_id( "bone" ) };
    // Never fire a wooden container with other items still inside it.
    return it.typeId() != charcoal && it.empty() && it.made_of_any( materials );
}

bool stook_input( const item &it )
{
    return it.has_flag( flag_FRESH_GRAIN ) && !it.rotten() && it.get_comestible() &&
           it.has_flag( flag_SMOKABLE ) && !it.get_comestible()->smoking_result.is_empty();
}

bool prepare_stook( Character &who, map &here, const tripoint_bub_ms &tile )
{
    if( !reachable( who, here, tile ) || here.furn( tile ) != stook || !here.is_outside( tile ) ||
        here.i_at( tile ).empty() || here.free_volume( tile ) < 0_ml ) {
        return false;
    }
    for( const item &it : here.i_at( tile ) ) {
        if( !stook_input( it ) || !it.is_owned_by( who, true ) ) {
            return false;
        }
    }
    for( item &it : here.i_at( tile ) ) {
        it.set_var( drying_start, to_turn<int>( calendar::turn ) );
    }
    here.furn_set( tile, drying );
    return true;
}

time_duration stook_remaining( map &here, const tripoint_bub_ms &tile )
{
    const int now = to_turn<int>( calendar::turn );
    time_duration left = 0_turns;
    for( const item &it : here.i_at( tile ) ) {
        if( it.has_flag( flag_FRESH_GRAIN ) ) {
            // Old stooks only recorded the harvest time. Use the youngest bundle.
            const double start = it.get_var( drying_start, static_cast<double>( to_turn<int>( it.birthday() ) ) );
            const auto elapsed = time_duration::from_turns( static_cast<int>(
                                     std::clamp( now - start, 0.0, to_turns<double>( 14_days ) ) ) );
            left = std::max( left, 14_days - elapsed );
        }
    }
    return left;
}

bool firing( const furn_id &fixture )
{
    return fixture == kiln_full || fixture == metal_full || fixture == portable_full ||
           fixture == arc_full;
}

time_duration firing_remaining( map &here, const tripoint_bub_ms &tile )
{
    const bool arc = here.furn( tile ) == arc_full;
    time_duration left = 0_turns;
    for( const item &it : here.i_at( tile ) ) {
        if( it.typeId() == ( arc ? unfinished_carbide : unfinished ) ) {
            left = std::max( left, ( arc ? 2_hours : 24_hours ) - it.age() );
        }
    }
    return left;
}

bool finish_firing( map &here, const tripoint_bub_ms &tile )
{
    const auto f = here.furn( tile );
    if( !firing( f ) || firing_remaining( here, tile ) > 0_turns ) {
        return false;
    }
    const bool arc = f == arc_full;
    const auto &input = arc ? unfinished_carbide : unfinished;
    const auto &output = arc ? carbide : charcoal;
    units::volume volume = 0_ml;
    time_point ready = calendar::turn_zero;
    map_stack items = here.i_at( tile );
    for( const item &it : items ) {
        if( it.typeId() == input ) {
            volume += it.volume();
            ready = std::max( ready, it.birthday() + ( arc ? 2_hours : 24_hours ) );
        }
    }
    if( volume > 0_ml ) {
        item result( output, ready );
        result.charges = result.type->charges_per_volume( volume );
        if( result.charges <= 0 || here.add_item( tile, std::move( result ) ).is_null() ) {
            return false;
        }
        for( auto it = items.begin(); it != items.end(); ) {
            if( it->typeId() == input ) {
                it = items.erase( it );
            } else {
                ++it;
            }
        }
    }
    // An emptied or damaged kiln must not leave unrelated items sealed inside.
    here.furn_set( tile, arc ? arc_empty : f == metal_full ? kiln_metal :
                   f == portable_full ? kiln_portable : kiln );
    return true;
}

int mill_lot( const item &it )
{
    const auto &data = it.type->milling_data;
    if( !data || data->into_.is_null() || !data->recipe_.is_valid() ) {
        return 0;
    }
    const recipe &rec = *data->recipe_;
    for( const auto &group : rec.simple_requirements().get_components() ) {
        for( const auto &part : group ) {
            if( part.type == it.typeId() ) {
                return part.count;
            }
        }
    }
    return 0;
}

bool transfer_processor( Character &who, map &here, const tripoint_bub_ms &tile,
                         processor_action action, const drop_locations &sources )
{
    const bool load = action == processor_action::load || action == processor_action::fuel;
    if( who.activity || !reachable( who, here, tile ) || load == sources.empty() ) {
        return false;
    }
    player_activity job( activity_id( "ACT_REALTIME_PROCESSOR" ), 1 );
    job.str_values.emplace_back( action == processor_action::load ? "load" :
                                 action == processor_action::fuel ? "fuel" :
                                 action == processor_action::rake ? "rake" : "unload" );
    add_batch( job, here, tile );
    job.index = static_cast<int>( job.targets.size() );
    for( const auto &loc : job.targets ) {
        const bool take = !load && !marker( *loc ) &&
                          take_from( here.furn( tile ), *loc, action == processor_action::rake );
        job.values.push_back( take ? loc->count() : 0 );
    }
    for( const auto &entry : sources ) {
        const auto &loc = entry.first;
        if( !loc || entry.second <= 0 || entry.second > loc->count() ) {
            return false;
        }
        job.targets.push_back( loc );
        job.str_values.push_back( stamp( *loc ) + "/" + source( loc, who, here ) );
        job.values.push_back( entry.second );
    }
    if( !valid( job, who, here ) ) {
        return false;
    }
    int64_t cost = 0;
    for( size_t i = 0; i < job.targets.size(); ++i ) {
        if( job.values[i] > 0 ) {
            item portion = *job.targets[i];
            if( portion.count_by_charges() ) {
                portion.charges = job.values[i];
            }
            cost += std::max( 1, who.item_handling_cost( portion ) );
        }
    }
    if( cost <= to_moves<int>( 1_seconds ) && heat_processor_at( here.furn( tile ) ) == heat_processor::none ) {
        return commit( job, who, here );
    }
    job.moves_total = job.moves_left = std::min<int64_t>( cost, std::numeric_limits<int>::max() );
    who.assign_activity( job );
    return true;
}

void processor_do_turn( player_activity *job, Character *who )
{
    if( !valid( *job, *who, get_map() ) ) {
        job->set_to_null();
        add_msg( m_info, fp3d_ui::text( "Loading or unloading interrupted.", "装卸已中断。" ) );
    }
}

void processor_finish( player_activity *job, Character *who )
{
    if( !commit( *job, *who, get_map() ) ) {
        add_msg( m_info, fp3d_ui::text( "Loading or unloading failed.", "装卸失败。" ) );
    }
    job->set_to_null();
}
} // namespace realtime
