#include "realtime_vat.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "calendar.h"
#include "character.h"
#include "creature_tracker.h"
#include "fp3d_ui_language.h"
#include "item.h"
#include "item_factory.h"
#include "item_location.h"
#include "itype.h"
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
#include "string_formatter.h"
#include "translations.h"
#include "type_id.h"
#include "uilist.h"
#include "units.h"

namespace realtime
{
namespace
{
struct vessel {
    const char *open;
    const char *closed;
    bool digester;

    bool accepts( const item &it ) const {
        return digester ? it.is_compostable() : it.is_brewable();
    }

    time_duration duration( const item &it ) const {
        return digester ? it.composting_time() : it.brewing_time();
    }

    int capacity( const item &it ) const {
        return it.charges_per_volume( units::from_liter( digester ? 1000 : 50 ), true );
    }
};

const vessel *lookup( const map &here, const tripoint_bub_ms &tile, bool closed )
{
    static constexpr vessel types[] = {
        { "f_fvat_empty", "f_fvat_full", false },
        { "f_fvat_wood_empty", "f_fvat_wood_full", false },
        { "f_compost_empty", "f_compost_full", true }
    };
    if( !here.inbounds( tile ) ) {
        return nullptr;
    }
    const auto id = here.furn( tile ).id().str();
    for( const vessel &v : types ) {
        if( id == ( closed ? v.closed : v.open ) ) {
            return &v;
        }
    }
    return nullptr;
}

bool reachable( const Character &who, const map &here, const tripoint_bub_ms &tile )
{
    if( !get_creature_tracker().continuous_projection() || !who.is_avatar() ||
        who.is_dead_state() || who.in_sleep_state() || who.is_mounted() || who.is_underwater() ||
        who.controlling_vehicle || !here.inbounds( tile ) || who.posz() != tile.z() ||
        square_dist( who.pos_bub( here ), tile ) > 1 ||
        here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, tile ) ||
        here.has_flag( ter_furn_flag::TFLAG_DESTROY_ITEM, tile ) ) {
        return false;
    }
    if( who.in_vehicle ) {
        const vehicle *ride = passenger_vehicle( here, who );
        return ride && vehicle_stationary_for_work( *ride );
    }
    return true;
}

item *ingredient( const Character &who, map &here, const tripoint_bub_ms &tile, const vessel &v )
{
    auto items = here.i_at( tile );
    if( items.size() != 1 ) {
        return nullptr;
    }
    item &batch = *items.begin();
    return v.accepts( batch ) && batch.charges > 0 && !batch.has_infinite_charges() &&
           batch.is_owned_by( who, true ) ? &batch : nullptr;
}

int load_limit( const Character &who, const vessel &v, const item_location &source,
                const item *stored )
{
    if( !source || !source.has_parent() || !source.held_by( who ) ||
        !v.accepts( *source ) || source->has_infinite_charges() || !source->is_owned_by( who, true ) ||
        ( stored && ( stored->typeId() != source->typeId() || !stored->made_of( phase_id::LIQUID ) ) ) ||
        !prepare_pour_source( who, source ) ) {
        return 0;
    }
    return std::min( source->charges, v.capacity( *source ) - ( stored ? stored->charges : 0 ) );
}

constexpr const char *last_collection = "realtime_biogas_day";

void close_vessel( map &here, const tripoint_bub_ms &tile, const vessel &v, item &batch )
{
    batch.set_age( 0_turns );
    batch.erase_var( last_collection );
    here.furn_set( tile, furn_str_id( v.closed ) );
    add_msg( m_info, fp3d_ui::text( "Fermentation started.", "已开始发酵。" ) );
}

bool valid_job( const player_activity &job, const Character &who, map &here )
{
    if( job.str_values.size() < 3 || job.values.empty() || job.targets.empty() ||
        !here.inbounds( job.placement ) ) {
        return false;
    }
    const auto tile = here.get_bub( job.placement );
    const bool loading = job.str_values[0] == "load";
    const vessel *v = lookup( here, tile, !loading );
    if( !v || !reachable( who, here, tile ) || storage_fixture_key( here, tile ) != job.str_values[1] ||
        job.moves_total != to_moves<int>( loading ? 20_seconds : 5_seconds ) ||
        job.moves_left > job.moves_total ) {
        return false;
    }
    const item *batch = ingredient( who, here, tile, *v );
    const auto &source = job.targets.front();
    if( !source || source->typeId().str() != job.str_values[2] ) {
        return false;
    }
    if( !loading ) {
        return job.str_values[0] == "finish" && job.targets.size() == 1 && job.values.size() == 1 &&
               job.str_values.size() == 3 && batch && source.get_item() == batch &&
               batch->charges == job.values[0] && batch->age() >= v->duration( *batch );
    }
    if( job.values.size() != 4 || job.str_values.size() != 4 || job.values[0] <= 0 ||
        ( job.values[3] != 0 && job.values[3] != 1 ) ||
        job.targets.size() != ( job.values[2] ? 3u : 2u ) ||
        !job.targets[1] || !source.has_parent() || source.parent_item() != job.targets[1] ||
        job.targets[1]->typeId().str() != job.str_values[3] || source->charges != job.values[1] ) {
        return false;
    }
    if( job.values[2] ? !batch || job.targets[2].get_item() != batch || batch->charges != job.values[2] :
        !here.i_at( tile ).empty() ) {
        return false;
    }
    return load_limit( who, *v, source, batch ) >= job.values[0];
}

void gather( Character &who, const item &batch, const itype_id &type, int charges, int days )
{
    const int64_t amount = static_cast<int64_t>( batch.count() ) * days * 80 / 30;
    if( amount <= 0 || amount > std::numeric_limits<int>::max() ) {
        return;
    }
    // A full digester can yield thousands of units. Fit whole units into
    // available pockets in batches and vent only the excess.
    int remaining = static_cast<int>( amount );
    while( remaining > 0 ) {
        item gas( type, batch.birthday(), charges );
        int units = gas.count_by_charges() ?
                    std::min( remaining, std::numeric_limits<int>::max() / charges ) : 1;
        while( units > 0 ) {
            gas.charges = units * charges;
            if( who.can_pickVolume( gas ) && who.can_pickWeight( gas ) ) {
                break;
            }
            units /= 2;
        }
        if( !units || !who.i_add_or_drop( gas ) ) {
            break;
        }
        remaining -= units;
    }
    if( remaining < amount ) {
        add_msg( _( "Gathered %s units of biogas." ), amount - remaining );
    }
    if( remaining ) {
        add_msg( _( "You released some biogas from the tank." ) );
    }
}

bool harvest( Character &who, map &here, const tripoint_bub_ms &tile, const vessel &v,
              item_location &source )
{
    const item batch = *source;
    const auto results = v.digester ? batch.composting_results() : batch.brewing_results();
    if( results.empty() ) {
        return false;
    }
    for( const auto &[type, units] : results ) {
        if( !type.is_valid() || item_is_blacklisted( type ) || units <= 0 ||
            units > std::numeric_limits<int>::max() / batch.count() ) {
            return false;
        }
    }
    // Keep the input until the map accepts every liquid product.
    std::vector<item_location> bottles;
    for( const auto &[type, units] : results ) {
        if( type->phase != phase_id::LIQUID ) {
            continue;
        }
        item &product = here.add_item( tile, item( type, batch.birthday(), units * batch.count() ) );
        if( product.is_null() ) {
            for( auto &added : bottles ) {
                added.remove_item();
            }
            return false;
        }
        bottles.emplace_back( map_cursor( tile ), &product );
    }
    source.remove_item();
    if( bottles.empty() ) {
        here.furn_set( tile, furn_str_id( v.open ) );
    }
    for( const auto &[type, units] : results ) {
        const int count = units * batch.count();
        if( type->phase == phase_id::LIQUID ) {
            add_msg( _( "The %s is now ready for bottling." ), type->nname( count ) );
        } else if( v.digester && type->phase == phase_id::GAS ) {
            gather( who, batch, type, units, digester_days_ready( batch ) );
        } else {
            item product( type, batch.birthday() );
            who.i_add_or_drop( product, count );
        }
    }
    who.practice( skill_id( v.digester ? "chemistry" : "cooking" ),
                  std::min( to_minutes<int>( v.duration( batch ) ) / 10, 100 ) );
    return true;
}
} // namespace

bool vat_allows_draw( const map &here, const tripoint_bub_ms &tile, const item &stack )
{
    if( !get_creature_tracker().continuous_projection() || !stack.made_of( phase_id::LIQUID ) ||
        stack.charges <= 0 || stack.has_infinite_charges() ) {
        return false;
    }
    const vessel *closed = lookup( here, tile, true );
    if( closed ) {
        return !closed->accepts( stack );
    }
    const vessel *open = lookup( here, tile, false );
    return open && open->accepts( stack );
}

int vat_load_limit( const Character &who, map &here, const tripoint_bub_ms &tile,
                    const item_location &source )
{
    const auto *v = lookup( here, tile, false );
    if( !v || !reachable( who, here, tile ) ) {
        return 0;
    }
    const auto *stored = ingredient( who, here, tile, *v );
    return !stored && !here.i_at( tile ).empty() ? 0 : load_limit( who, *v, source, stored );
}

int vat_minutes_remaining( const Character &who, map &here, const tripoint_bub_ms &tile )
{
    const auto *v = lookup( here, tile, true );
    const auto *batch = v ? ingredient( who, here, tile, *v ) : nullptr;
    if( !batch ) {
        return -1;
    }
    const auto remaining = v->duration( *batch ) - batch->age();
    return remaining <= 0_turns ? 0 : 1 + to_minutes<int>( remaining - 1_turns );
}

bool start_vat_load( Character &who, map &here, const tripoint_bub_ms &tile,
                     const item_location &source, int amount, bool seal )
{
    const vessel *v = lookup( here, tile, false );
    if( !v || who.activity || !reachable( who, here, tile ) || amount <= 0 ) {
        return false;
    }
    item *stored = ingredient( who, here, tile, *v );
    if( ( !stored && !here.i_at( tile ).empty() ) || load_limit( who, *v, source, stored ) < amount ) {
        return false;
    }
    player_activity job( activity_id( "ACT_REALTIME_VAT" ), to_moves<int>( 20_seconds ) );
    job.placement = here.get_abs( tile );
    job.targets = { source, source.parent_item() };
    job.str_values = { "load", storage_fixture_key( here, tile ), source->typeId().str(),
                       job.targets[1]->typeId().str() };
    job.values = { amount, source->charges, stored ? stored->charges : 0, seal ? 1 : 0 };
    if( stored ) {
        job.targets.emplace_back( map_cursor( tile ), stored );
    }
    who.assign_activity( job );
    return true;
}

bool seal_vat( Character &who, map &here, const tripoint_bub_ms &tile )
{
    const vessel *v = lookup( here, tile, false );
    if( !v || who.activity || !reachable( who, here, tile ) ) {
        return false;
    }
    item *batch = ingredient( who, here, tile, *v );
    if( !batch || !batch->made_of( phase_id::LIQUID ) ) {
        return false;
    }
    close_vessel( here, tile, *v, *batch );
    return true;
}

bool start_vat_finish( Character &who, map &here, const tripoint_bub_ms &tile )
{
    const vessel *v = lookup( here, tile, true );
    if( !v || who.activity || !reachable( who, here, tile ) ) {
        return false;
    }
    item *batch = ingredient( who, here, tile, *v );
    if( !batch || batch->age() < v->duration( *batch ) ) {
        return false;
    }
    player_activity job( activity_id( "ACT_REALTIME_VAT" ), to_moves<int>( 5_seconds ) );
    job.placement = here.get_abs( tile );
    job.targets.emplace_back( map_cursor( tile ), batch );
    job.str_values = { "finish", storage_fixture_key( here, tile ), batch->typeId().str() };
    job.values = { batch->charges };
    who.assign_activity( job );
    return true;
}

int digester_days_ready( const item &batch )
{
    if( !batch.is_compostable() ) {
        return 0;
    }
    const int days = to_days<int>( std::min( batch.age(), batch.composting_time() ) );
    const double last = std::max( 30.0, batch.get_var( last_collection, 30.0 ) );
    return last >= days ? 0 : std::min( days - static_cast<int>( last ), 5 );
}

bool collect_digester_gas( Character &who, map &here, const tripoint_bub_ms &tile )
{
    const vessel *v = lookup( here, tile, true );
    if( !v || !v->digester || who.activity || !reachable( who, here, tile ) ) {
        return false;
    }
    item *batch = ingredient( who, here, tile, *v );
    if( !batch || batch->age() >= v->duration( *batch ) || digester_days_ready( *batch ) == 0 ) {
        return false;
    }
    const int days = digester_days_ready( *batch );
    bool collected = false;
    for( const auto &[type, units] : batch->composting_results() ) {
        if( type.is_valid() && type->phase == phase_id::GAS && units > 0 && !item_is_blacklisted( type ) ) {
            batch->set_var( last_collection, to_days<int>( batch->age() ) );
            gather( who, *batch, type, units, days );
            collected = true;
        }
    }
    return collected;
}

void vat_do_turn( player_activity *job, Character *who )
{
    if( !valid_job( *job, *who, get_map() ) ) {
        job->set_to_null();
        add_msg( m_info, fp3d_ui::text( "Vat work interrupted.", "设备操作已中断。" ) );
    }
}

void vat_finish( player_activity *job, Character *who )
{
    map &here = get_map();
    if( !valid_job( *job, *who, here ) ) {
        job->set_to_null();
        return;
    }
    const auto tile = here.get_bub( job->placement );
    const bool loading = job->str_values[0] == "load";
    const vessel &v = *lookup( here, tile, !loading );
    auto &source = job->targets.front();
    if( loading ) {
        item portion = *source;
        portion.charges = job->values[0];
        portion.realtime_item_id = 0;
        item *batch = ingredient( *who, here, tile, v );
        if( batch ) {
            batch->charges += portion.charges;
        } else {
            batch = &here.add_item( tile, portion );
        }
        if( !batch->is_null() ) {
            debit_poured_liquid( *who, source, portion );
            if( job->values[3] || batch->charges >= v.capacity( *batch ) ) {
                close_vessel( here, tile, v, *batch );
            }
        }
    } else if( !harvest( *who, here, tile, v, source ) ) {
        add_msg( m_info, _( "You can't do that right now." ) );
    }
    job->set_to_null();
}

void examine_vat( Character &who, map &here, const tripoint_bub_ms &tile )
{
    if( !live_menu_active() || who.activity || !reachable( who, here, tile ) ) {
        return;
    }
    const bool closed = lookup( here, tile, true ) != nullptr;
    const vessel *v = lookup( here, tile, closed );
    if( !v ) {
        return;
    }
    const auto where = here.get_abs( tile );
    std::vector<item_location> contents;
    std::vector<int> counts;
    std::vector<itype_id> types;
    for( item &it : here.i_at( tile ) ) {
        contents.emplace_back( map_cursor( tile ), &it );
        counts.push_back( it.charges );
        types.push_back( it.typeId() );
    }
    if( closed && contents.empty() ) {
        here.furn_set( tile, furn_str_id( v->open ) );
        return;
    }
    const auto valid = [&, key = storage_fixture_key( here, tile )] {
        if( modal_input_interrupted() || who.activity || here.get_abs( tile ) != where ||
            !reachable( who, here, tile ) || storage_fixture_key( here, tile ) != key ||
            here.i_at( tile ).size() != contents.size() ) {
            return false;
        }
        for( size_t i = 0; i < contents.size(); ++i ) {
            const auto &loc = contents[i];
            if( !loc || loc.pos_abs() != where || loc->charges != counts[i] ||
                loc->typeId() != types[i] || !loc->is_owned_by( who, true ) ) {
                return false;
            }
        }
        return true;
    };
    scoped_menu_target guard( valid );
    if( !valid() ) {
        return;
    }
    item *batch = ingredient( who, here, tile, *v );
    if( closed && batch ) {
        const auto left = v->duration( *batch ) - batch->age();
        if( left <= 0_turns ) {
            if( query_yn( fp3d_ui::text( "Finish fermentation?", "收取发酵产物？" ) ) && valid() ) {
                start_vat_finish( who, here, tile );
            }
        } else {
            add_msg( m_info, fp3d_ui::text( "Time left to ferment: %s", "发酵剩余时间为 %s" ),
                     to_string_clipped( left ) );
            if( v->digester && digester_days_ready( *batch ) > 0 &&
                query_yn( _( "Gather biogas?  Can't stop once releasing started." ) ) && valid() ) {
                collect_digester_gas( who, here, tile );
            }
        }
        return;
    }
    if( closed ) {
        uilist products;
        products.text = here.name( tile );
        for( size_t i = 0; i < contents.size(); ++i ) {
            const item &it = *contents[i];
            products.addentry( static_cast<int>( i ), vat_allows_draw( here, tile, it ),
                               MENU_AUTOASSIGN, it.display_name() );
        }
        products.query();
        if( valid() && products.ret >= 0 && static_cast<size_t>( products.ret ) < contents.size() ) {
            draw_map_liquid( who, here, tile, contents[products.ret] );
        }
        return;
    }
    if( !contents.empty() ) {
        if( !batch || !batch->made_of( phase_id::LIQUID ) ) {
            add_msg( m_info, _( "You can't do that right now." ) );
            return;
        }
        enum { refill, withdraw, seal };
        uilist actions;
        actions.text = batch->display_name();
        actions.addentry( refill, batch->charges < v->capacity( *batch ), MENU_AUTOASSIGN,
                          fp3d_ui::text( "Add more", "继续投料" ) );
        actions.addentry( withdraw, true, MENU_AUTOASSIGN, fp3d_ui::text( "Withdraw", "取回原料" ) );
        actions.addentry( seal, true, MENU_AUTOASSIGN, fp3d_ui::text( "Seal and ferment", "密封发酵" ) );
        actions.query();
        if( !valid() ) {
            return;
        }
        if( actions.ret == seal ) {
            seal_vat( who, here, tile );
        } else if( actions.ret == withdraw ) {
            draw_map_liquid( who, here, tile, contents.front() );
        }
        if( actions.ret != refill ) {
            return;
        }
    }
    struct offer {
        item_location source;
        item_location parent;
        itype_id type;
        int count;
        int limit;
    };
    std::vector<offer> offers;
    uilist choices;
    choices.text = fp3d_ui::text( "Select ingredients", "选择原料" );
    for( const auto &loc : who.all_items_loc() ) {
        const int limit = load_limit( who, *v, loc, batch );
        if( limit > 0 ) {
            choices.addentry( static_cast<int>( offers.size() ), true, MENU_AUTOASSIGN, "%s — %s",
                              loc.parent_item()->display_name(), loc->display_name() );
            offers.push_back( { loc, loc.parent_item(), loc->typeId(), loc->charges, limit } );
        }
    }
    if( offers.empty() ) {
        add_msg( m_info, fp3d_ui::text( "No suitable ingredients available.", "没有可用的原料。" ) );
        return;
    }
    choices.query();
    if( !valid() || choices.ret < 0 || static_cast<size_t>( choices.ret ) >= offers.size() ) {
        return;
    }
    const auto &pick = offers[choices.ret];
    const auto available = [&] {
        return valid() && pick.source && pick.parent && pick.source.has_parent() &&
               pick.source.parent_item() == pick.parent && pick.source->typeId() == pick.type &&
               pick.source->charges == pick.count && load_limit( who, *v, pick.source, batch ) == pick.limit;
    };
    scoped_menu_target bottle( available );
    int amount = pick.limit;
    if( !available() || ( amount > 1 && !query_int( amount, true,
                          fp3d_ui::text( "Amount to add (1–%d)", "投料份数（1–%d）" ), pick.limit ) ) ||
        !available() || amount < 1 || amount > pick.limit ) {
        return;
    }
    bool seal = amount + ( batch ? batch->charges : 0 ) >= v->capacity( *pick.source );
    if( !seal ) {
        uilist confirmation;
        confirmation.text = fp3d_ui::text( "Seal after filling?", "投料后立即密封发酵？" );
        confirmation.addentry( 0, true, MENU_AUTOASSIGN, fp3d_ui::text( "Fill only", "仅投料" ) );
        confirmation.addentry( 1, true, MENU_AUTOASSIGN, fp3d_ui::text( "Fill and seal", "投料并密封" ) );
        confirmation.query();
        if( confirmation.ret != 0 && confirmation.ret != 1 ) {
            return;
        }
        seal = confirmation.ret == 1;
    }
    if( available() ) {
        start_vat_load( who, here, tile, pick.source, amount, seal );
    }
}
} // namespace realtime
