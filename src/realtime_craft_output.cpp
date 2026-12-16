#include "realtime_craft_output.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <list>
#include <map>
#include <set>
#include <sstream>
#include <utility>

#include "cata_scope_helpers.h"
#include "character.h"
#include "creature_tracker.h"
#include "current_map.h"
#include "item.h"
#include "item_location.h"
#include "item_pocket.h"
#include "json.h"
#include "json_loader.h"
#include "line.h"
#include "map.h"
#include "map_selector.h"
#include "pocket_type.h"
#include "realtime_item_work.h"
#include "realtime_session.h"
#include "realtime_sight.h"
#include "realtime_vehicle.h"
#include "recipe.h"
#include "ret_val.h"
#include "scoped_rng.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vehicle_selector.h"
#include "vpart_position.h"

namespace realtime
{
static constexpr char output_key[] = "realtime_craft_output";

void remember_craft_output( item &project, const std::vector<item> &results,
                            const std::vector<item> &byproducts )
{
    // Only blocked completions need a durable record. Keep complete items,
    // including component provenance, variants and any nested contents.
    std::ostringstream pending;
    JsonOut out( pending );
    out.start_object();
    out.member( "version", 1 );
    out.member( "recipe", project.get_making().ident().str() );
    out.member( "batch", project.get_making_batch_size() );
    out.member( "results", results );
    out.member( "byproducts", byproducts );
    out.end_object();
    project.set_var( output_key, pending.str() );
}

craft_roll load_craft_output( const item &project, std::vector<item> &results,
                              std::vector<item> &byproducts )
{
    if( !project.has_var( output_key ) ) {
        return craft_roll::unrolled;
    }
    if( !project.is_craft() || project.item_counter != 10000000 ) {
        return craft_roll::invalid;
    }
    try {
        const auto saved = json_loader::from_string_opt( project.get_var( output_key ) );
        if( !saved || !saved->test_object() ) {
            return craft_roll::invalid;
        }
        const JsonObject record = saved->get_object();
        record.allow_omitted_members();
        const recipe &making = project.get_making();
        if( record.get_int( "version" ) != 1 ||
            record.get_string( "recipe" ) != making.ident().str() ||
            record.get_int( "batch" ) != project.get_making_batch_size() ) {
            return craft_roll::invalid;
        }
        const auto restore = [&]( const char *name, std::vector<item> &items ) {
            if( !record.has_array( name ) ) {
                return false;
            }
            for( const JsonObject row : record.get_array( name ) ) {
                row.allow_omitted_members();
                const itype_id id( row.get_string( "typeid" ) );
                if( id.is_null() || !id.is_valid() ) {
                    return false;
                }
                item &it = items.emplace_back();
                it.deserialize( row );
                if( it.is_null() || it.is_craft() ) {
                    return false;
                }
            }
            return true;
        };
        std::vector<item> main;
        std::vector<item> extra;
        if( !restore( "results", main ) || !restore( "byproducts", extra ) ||
            ( main.empty() && !making.is_practice() && !making.result().is_null() ) ||
            ( !extra.empty() && !making.has_byproducts() ) ) {
            return craft_roll::invalid;
        }
        results.swap( main );
        byproducts.swap( extra );
        return craft_roll::restored;
    } catch( const JsonError & ) {
        return craft_roll::invalid;
    }
}

namespace
{
struct destination {
    item_location container;
    item_pocket *pocket;
    int capacity = 0;
};

struct tank_offer {
    craft_tank_choice choice;
    destination target;
};

static std::vector<tank_offer> nearby_tanks( const Character &who,
        const std::vector<const item *> &liquids )
{
    std::vector<tank_offer> out;
    if( !get_creature_tracker().continuous_projection() || who.is_dead_state() ||
        who.in_sleep_state() || who.controlling_vehicle || who.is_blind() ) {
        return out;
    }
    // Multiple portions of one liquid can come from a batch or its byproducts.
    // Share the available charge count across every offered destination.
    std::map<itype_id, int> totals;
    for( const item *liquid : liquids ) {
        if( !liquid || !liquid->made_of( phase_id::LIQUID ) || !liquid->count_by_charges() ||
            liquid->charges <= 0 ) {
            return {};
        }
        int &total = totals[liquid->typeId()];
        if( liquid->charges > std::numeric_limits<int>::max() - total ) {
            return {};
        }
        total += liquid->charges;
    }
    if( totals.empty() ) {
        return {};
    }
    map &here = get_map();
    const vehicle *ride = passenger_vehicle( here, who );
    const auto &offset = who.realtime_tile_position();
    for( const auto &tile : closest_points_first( who.pos_bub( here ), 1 ) ) {
        if( !here.inbounds( tile ) ) {
            continue;
        }
        const auto at = here.veh_at( tile );
        if( !at ) {
            continue;
        }
        vehicle &car = at->vehicle();
        if( !car.realtime_entity_id || car.is_locked || !car.is_owned_by( who, true ) ||
            ( &car != ride && ( !vehicle_stationary_for_work( car ) ||
                                ( ride && vehicle_in_motion( *ride ) ) ) ) ||
            !sees_interaction_tile( who, here, tile ) ) {
            continue;
        }
        const auto mount = car.part( at->part_index() ).mount;
        for( int index : car.parts_at_relative( mount, true ) ) {
            const auto &part = car.part( index );
            if( part.removed || part.is_fake || !part.is_available() || !part.is_tank() ||
                part.is_leaking() || car.abs_part_pos( part ) != here.get_abs( tile ) ) {
                continue;
            }
            const auto pos = mount_position( car, index );
            if( std::hypot( pos.x - who.pos_abs().x() - offset[0],
                            pos.y - who.pos_abs().y() - offset[1] ) > 1.5 ) {
                continue;
            }
            item_location base = car.part_base( index );
            if( !base || !base->is_owned_by( who, true ) || !part.realtime_part_id ) {
                continue;
            }
            const auto pockets = base->get_all_standard_pockets();
            if( pockets.size() != 1 ) {
                continue;
            }
            auto *pocket = pockets.front();
            if( !pocket->is_type( pocket_type::CONTAINER ) || !pocket->watertight() || pocket->sealed() ||
                ( !pocket->empty() && ( pocket->size() != 1 ||
                                        !pocket->front().made_of( phase_id::LIQUID ) ||
                                        !pocket->front().is_owned_by( who, true ) ) ) ) {
                continue;
            }
            std::set<itype_id> offered;
            for( const item *liquid : liquids ) {
                if( !part.can_reload( *liquid ) || !pocket->settings.accepts_item( *liquid ) ||
                    pocket->remaining_capacity_for_item( *liquid ) <= 0 ||
                    !offered.insert( liquid->typeId() ).second ) {
                    continue;
                }
                const std::string tank = std::to_string( car.realtime_entity_id ) + "/" +
                                         std::to_string( part.realtime_part_id );
                const std::string key = craft_tank_prefix + tank + "/" + car.get_owner().str() +
                                        "/" + part.info().id.str() + "/" + mount.to_string() +
                                        "/" + std::to_string( part.damage() ) + "/" + part.ammo_current().str() +
                                        "/" + std::to_string( part.ammo_remaining() ) + "/" +
                                        std::to_string( pocket->empty() ? 0 : pocket->front().realtime_item_id ) +
                                        "/" + liquid->typeId().str();
                const std::string label = liquid->tname() + " → " + car.name + " / " + part.name() +
                                          " " + ( tile - who.pos_bub( here ) ).to_string();
                const int capacity = std::min( pocket->charges_per_remaining_volume( *liquid ),
                                               pocket->charges_per_remaining_weight( *liquid ) );
                out.push_back( { { key, label, tank, liquid->typeId().str(), totals.at( liquid->typeId() ),
                                   capacity }, { base, pocket } } );
            }
        }
    }
    return out;
}

static void add_container( std::vector<destination> &out, Character &who, item_location loc )
{
    if( !loc || !loc->is_watertight_container() || container_work_site( who, loc ).empty() ) {
        return;
    }
    const bool bucket = loc.where() == item_location::type::map || loc == who.get_wielded_item();
    for( item_pocket *pocket : loc->get_all_standard_pockets() ) {
        if( !pocket->is_type( pocket_type::CONTAINER ) || !pocket->watertight() ||
            pocket->sealed() || ( !bucket && pocket->will_spill() ) ||
            ( !pocket->empty() && ( pocket->size() != 1 ||
                                    !pocket->front().made_of( phase_id::LIQUID ) ||
                                    !pocket->front().is_owned_by( who, true ) ) ) ) {
            continue;
        }
        out.push_back( { loc, pocket } );
    }
}

static void add_nearby( std::vector<destination> &out, Character &who, item_location loc )
{
    add_container( out, who, loc );
    for( item *child : loc->all_items_top( pocket_type::CONTAINER ) ) {
        add_nearby( out, who, item_location( loc, child ) );
    }
}

static std::vector<destination> find_containers( Character &who )
{
    std::vector<destination> out;
    for( const auto &loc : who.all_items_loc() ) {
        add_container( out, who, loc );
    }
    map &here = get_map();
    for( const auto &tile : closest_points_first( who.pos_bub( here ), 1 ) ) {
        if( !here.inbounds( tile ) ) {
            continue;
        }
        for( item &it : here.i_at( tile ) ) {
            add_nearby( out, who, item_location( map_cursor( tile ), &it ) );
        }
        if( const auto cargo = here.veh_at( tile ).cargo() ) {
            for( item &it : cargo->items() ) {
                add_nearby( out, who, item_location( vehicle_cursor( cargo->vehicle(),
                             cargo->part_index() ), &it ) );
            }
        }
    }
    return out;
}
static constexpr char measured_prefix[] = "realtime_craft_tank/v2/";

// Resolve all bindings before touching a pocket. A reordered part list, or a
// different order of nearby tiles, must never redirect a quantity by index.
static bool select_tanks( std::vector<craft_tank_choice> &choices, const std::string &request )
{
    if( choices.empty() || request.empty() ) {
        return false;
    }
    const auto assign = [&]( const std::string &key, int requested ) {
        craft_tank_choice *match = nullptr;
        for( auto &choice : choices ) {
            if( choice.key == key ) {
                if( match || choice.quantity != 0 ) {
                    return false;
                }
                match = &choice;
            }
        }
        if( !match || requested <= 0 || requested > match->limit( choices ) ) {
            return false;
        }
        match->quantity = requested;
        return true;
    };
    if( request.rfind( measured_prefix, 0 ) != 0 ) {
        // The original single-tank activity always filled as much as fit.
        for( const auto &choice : choices ) {
            if( choice.key == request ) {
                return assign( request, choice.limit( choices ) );
            }
        }
        return false;
    }
    try {
        const auto data = json_loader::from_string_opt( request.substr( sizeof( measured_prefix ) - 1 ) );
        if( !data || !data->test_array() ) {
            return false;
        }
        const JsonArray rows = data->get_array();
        if( rows.empty() || rows.size() > choices.size() ) {
            return false;
        }
        for( const JsonValue row : rows ) {
            if( !row.test_array() ) {
                return false;
            }
            const JsonArray pair = row.get_array();
            if( pair.size() != 2 || !pair[0].test_string() || !pair[1].test_int() ) {
                return false;
            }
            // FlexBuffers accepts fractional numbers in test_int() and the
            // integer accessor would silently truncate them.
            const double amount = pair.get_float( 1 );
            if( !std::isfinite( amount ) || amount < 1 || amount > std::numeric_limits<int>::max() ||
                std::trunc( amount ) != amount ||
                !assign( pair.get_string( 0 ), static_cast<int>( amount ) ) ) {
                return false;
            }
        }
        return true;
    } catch( const JsonError & ) {
        return false;
    }
}
} // namespace

int craft_tank_choice::limit( const std::vector<craft_tank_choice> &choices ) const
{
    int left = available;
    for( const auto &other : choices ) {
        if( &other == this || other.quantity == 0 ) {
            continue;
        }
        if( other.tank == tank || other.quantity < 0 ) {
            return 0;
        }
        if( other.liquid == liquid ) {
            if( other.quantity >= left ) {
                return 0;
            }
            left -= other.quantity;
        }
    }
    return std::min( left, capacity );
}

std::string craft_tank_request( const std::vector<craft_tank_choice> &choices )
{
    std::ostringstream buffer;
    JsonOut out( buffer );
    out.start_array();
    bool selected = false;
    for( const auto &choice : choices ) {
        if( choice.quantity == 0 ) {
            continue;
        }
        if( choice.quantity < 0 || choice.quantity > choice.limit( choices ) ) {
            return {};
        }
        out.start_array();
        out.write( choice.key );
        out.write( choice.quantity );
        out.end_array();
        selected = true;
    }
    out.end_array();
    return selected ? measured_prefix + buffer.str() : std::string();
}

bool valid_craft_tank_request( const Character &who, const item &project, const std::string &request )
{
    auto choices = craft_tank_choices( who, project );
    return select_tanks( choices, request );
}

std::vector<craft_tank_choice> craft_tank_choices( const Character &who, const item &project )
{
    scoped_rng_restore preserve_rng;
    std::vector<item> results;
    std::vector<item> extras;
    if( !project.is_owned_by( who, true ) ||
        load_craft_output( project, results, extras ) != craft_roll::restored ) {
        return {};
    }
    std::vector<const item *> liquids;
    for( const auto *batch : { &results, &extras } ) {
        for( const auto &it : *batch ) {
            if( it.made_of( phase_id::LIQUID ) ) {
                liquids.push_back( &it );
            }
        }
    }
    std::vector<craft_tank_choice> choices;
    for( auto &offer : nearby_tanks( who, liquids ) ) {
        choices.push_back( std::move( offer.choice ) );
    }
    return choices;
}

bool store_craft_liquids( Character &who, const std::vector<const item *> &liquids,
                          const std::string &tank_key )
{
    if( liquids.empty() ) {
        return tank_key.empty();
    }
    auto targets = find_containers( who );
    std::vector<tank_offer> offers;
    std::vector<craft_tank_choice> selected;
    if( !tank_key.empty() ) {
        offers = nearby_tanks( who, liquids );
        for( auto &offer : offers ) {
            selected.push_back( std::move( offer.choice ) );
        }
        if( !select_tanks( selected, tank_key ) ) {
            return false;
        }
    }
    // Try each insertion in a copy of the pocket. Temporarily install that
    // copy so sibling bottles compete for the same parent volume and weight.
    // Keep the original stack (including any live item references) for rollback.
    struct reservation {
        destination target;
        item_pocket previous;
        item portion;
    };
    std::list<reservation> undo;
    const auto restore = [&] {
        for( auto &entry : undo ) {
            std::swap( *entry.target.pocket, entry.previous );
        }
    };
    on_out_of_scope rollback( restore );
    for( const item *liquid : liquids ) {
        if( !liquid || !liquid->made_of( phase_id::LIQUID ) || !liquid->count_by_charges() ||
            liquid->charges <= 0 ) {
            return false;
        }
        int remaining = liquid->charges;
        const auto reserve = [&]( const destination &target, int limit ) {
            item_pocket &pocket = *target.pocket;
            if( !pocket.settings.accepts_item( *liquid ) ) {
                return;
            }
            int amount = std::min( limit, pocket.remaining_capacity_for_item( *liquid ) );
            if( amount > 0 && target.container.has_parent() ) {
                const auto parent_limit = target.container.max_charges_by_parent_recursive( *liquid );
                if( !parent_limit.success() ) {
                    return;
                }
                amount = std::min( amount, parent_limit.value() );
            }
            if( amount <= 0 ) {
                return;
            }
            undo.push_front( { target, pocket, *liquid } );
            auto &trial = undo.front().previous;
            item &portion = undo.front().portion;
            portion.charges = amount;
            // Append so a topped-up stack retains its identity and live references.
            if( !trial.insert_item( portion, /*into_bottom=*/true ).success() ) {
                undo.pop_front();
                return;
            }
            std::swap( pocket, trial );
            if( !target.container.check_parent_capacity_recursive() ) {
                std::swap( pocket, trial );
                undo.pop_front();
                return;
            }
            remaining -= amount;
        };
        // Reserve the chosen product first, in the same transaction as the
        // containers used for overflow and the rest of the batch.
        for( size_t i = 0; i < selected.size() && remaining > 0; ++i ) {
            auto &choice = selected[i];
            if( choice.quantity > 0 && choice.liquid == liquid->typeId().str() ) {
                const int before = remaining;
                reserve( offers[i].target, std::min( remaining, choice.quantity ) );
                choice.quantity -= before - remaining;
            }
        }
        // Top off compatible stacks before opening another empty container.
        for( const bool empty : { false, true } ) {
            if( remaining == 0 ) {
                break;
            }
            if( empty && liquids.size() > 1 ) {
                // Prefer the smallest empty bottle that fits. When splitting
                // is unavoidable, try larger bottles first. Parent capacity
                // and pocket filters are still enforced during insertion.
                // remaining_capacity_for_item caps the answer at this
                // portion's charges, hiding the difference between bottles.
                for( auto &target : targets ) {
                    target.capacity = target.pocket->empty() ?
                                      std::min( target.pocket->charges_per_remaining_volume( *liquid ),
                                                target.pocket->charges_per_remaining_weight( *liquid ) ) : 0;
                }
                const auto rank = [remaining]( const destination &target ) {
                    const int capacity = std::max( 0, target.capacity );
                    return std::make_pair( capacity < remaining,
                                           capacity < remaining ? -capacity : capacity );
                };
                std::stable_sort( targets.begin(), targets.end(), [&]( const auto &a, const auto &b ) {
                    return rank( a ) < rank( b );
                } );
            }
            for( const auto &target : targets ) {
                if( remaining == 0 ) {
                    break;
                }
                if( target.pocket->empty() == empty ) {
                    reserve( target, remaining );
                }
            }
        }
        if( remaining != 0 ) {
            return false;
        }
    }
    for( const auto &choice : selected ) {
        if( choice.quantity != 0 ) {
            return false;
        }
    }
    restore();
    rollback.cancel();
    // Replay in insertion order to preserve item_location handles to an
    // existing liquid stack. The validated post-insertion pocket is retained
    // as a fallback until that insertion succeeds.
    for( auto it = undo.rbegin(); it != undo.rend(); ++it ) {
        if( !it->target.pocket->insert_item( it->portion, /*into_bottom=*/true ).success() ) {
            std::swap( *it->target.pocket, it->previous );
        }
        it->target.container.on_contents_changed();
    }
    who.invalidate_weight_carried_cache();
    who.invalidate_crafting_inventory();
    return true;
}
} // namespace realtime
