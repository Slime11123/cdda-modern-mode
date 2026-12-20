#include "realtime_elevator.h"

#include <algorithm>
#include <utility>

#include "avatar.h"
#include "character.h"
#include "creature_tracker.h"
#include "enums.h"
#include "field.h"
#include "game.h"
#include "iexamine.h"
#include "item.h"
#include "line.h"
#include "map.h"
#include "mapdata.h"
#include "monster.h"
#include "player_activity.h"
#include "realtime_door_activity.h"
#include "realtime_item_work.h"
#include "realtime_vehicle.h"
#include "trap.h"
#include "vehicle.h"
#include "vpart_position.h"

namespace realtime
{
std::array<double, 2> rotate_elevator_offset( std::array<double, 2> offset, int turns )
{
    // Keep contacts on the same half-open tile even after adding a world coordinate.
    for( int i = 0; i < turns; ++i ) {
        offset = { std::min( 1.0 - offset[1], 1.0 - 0.00000025 ), offset[0] };
    }
    return offset;
}

bool elevator_session::intact( const stop &floor ) const
{
    const auto panel = area.get_bub( floor.panel );
    if( !area.inbounds( panel ) || !area.ter( panel )->has_examine( iexamine::elevator ) ||
        storage_revision( area, panel ) != floor.revisions.front() ) {
        return false;
    }
    for( size_t i = 0; i < floor.deck.size(); ++i ) {
        const auto p = area.get_bub( floor.deck[i] );
        if( !area.inbounds( p ) || !area.has_flag( ter_furn_flag::TFLAG_ELEVATOR, p ) ||
            storage_revision( area, p ) != floor.revisions[i + 1] ) {
            return false;
        }
    }
    return true;
}

bool elevator_session::available() const
{
    const auto from = stops.find( origin.z() );
    return from != stops.end() && &area == &get_map() &&
           get_creature_tracker().continuous_projection() && passenger.pos_abs() == origin &&
           !passenger.activity && !passenger.is_dead_state() && !passenger.in_sleep_state() &&
           !passenger.is_mounted() && !passenger.in_vehicle &&
           can_reach_door( passenger, area, control ) && intact( from->second );
}

namespace
{
using tiles = std::set<tripoint_abs_ms>;

// Find reachable exits before moving anyone, without crossing walls or
// reserving the same landing twice.
std::optional<tripoint_abs_ms> exit_for( map &here, const tripoint_abs_ms &start,
        const tiles &deck, const tiles &reserved )
{
    std::vector<tripoint_abs_ms> pending{ start };
    tiles seen{ start };
    std::vector<Creature *> occupants;
    for( size_t i = 0; i < pending.size(); ++i ) {
        for( const auto &d : { point::north, point::east, point::south, point::west } ) {
            const auto cell = pending[i] + d;
            const auto tile = here.get_bub( cell );
            if( !seen.insert( cell ).second || square_dist( start, cell ) > 10 ||
                !here.inbounds( tile ) || !here.passable( tile ) || !here.has_floor( tile ) ||
                here.veh_at( tile ) || here.dangerous_field_at( tile ) ||
                here.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, tile ) ||
                !( here.tr_at( tile ).is_null() || here.tr_at( tile ).is_benign() ) ) {
                continue;
            }
            if( deck.count( cell ) ) {
                pending.push_back( cell );
            } else if( !reserved.count( cell ) && !here.has_flag( ter_furn_flag::TFLAG_ELEVATOR, tile ) ) {
                get_creature_tracker().projected_occupants( cell, occupants );
                if( occupants.empty() ) {
                    return cell;
                }
            }
        }
    }
    return std::nullopt;
}

struct relocation {
    Creature *who;
    tripoint_abs_ms target;
    std::array<double, 2> offset;
};

bool independent( const Creature &actor )
{
    const auto *person = actor.as_character();
    return !( person && ( person->in_vehicle || person->is_mounted() ) ) &&
           !( actor.as_monster() && actor.as_monster()->mounted_player );
}
} // namespace

bool elevator_session::travel( int z )
{
    if( z == origin.z() || !serves( z ) || !available() || !intact( stops.at( z ) ) ) {
        return false;
    }
    const auto &from = stops.at( origin.z() ).deck;
    const auto &dest = stops.at( z );
    const tiles source( from.begin(), from.end() );
    const tiles landing( dest.deck.begin(), dest.deck.end() );
    const auto transform = [&]( const tripoint_abs_ms &p ) {
        return dest.panel + ( p - control ).rotate( dest.rotation );
    };
    // Resolve vehicles only after the picker returns. Test the whole rotated
    // chassis, including pieces whose centres lie outside the platform.
    std::vector<std::pair<vehicle *, tripoint_abs_ms>> vehicles;
    std::set<const Creature *> boarded;
    for( const auto &entry : area.get_vehicles() ) {
        vehicle &veh = *entry.v;
        if( !veh.is_on_ramp && entry.pos.z() != z && entry.pos.z() != origin.z() ) {
            continue;
        }
        const auto footprint = elevator_footprint( veh );
        size_t inside = 0;
        for( const auto &cell : footprint ) {
            if( landing.count( cell ) ) {
                return false;
            }
            inside += source.count( cell );
        }
        if( !inside ) {
            continue;
        }
        if( inside != footprint.size() || !vehicle_stationary_for_work( veh ) ||
            veh.is_towing() || veh.is_towed() || veh.is_appliance() ||
            !area.inbounds( transform( veh.pos_abs() ) ) ) {
            return false;
        }
        for( const auto &rider : veh.get_riders( true ) ) {
            if( !rider.psg || rider.psg->is_avatar() || !source.count( rider.psg->pos_abs() ) ) {
                return false;
            }
            boarded.insert( rider.psg );
        }
        vehicles.emplace_back( &veh, veh.pos_abs() );
    }

    tiles exits;
    std::vector<relocation> moves;
    std::vector<Creature *> occupants;
    auto &tracker = get_creature_tracker();
    for( size_t i = 0; i < from.size(); ++i ) {
        const auto tile = area.get_bub( dest.deck[i] );
        if( area.impassable_ter_furn( tile ) || area.get_impassable_field_at( tile ) ||
            !area.has_floor( tile ) ) {
            return false;
        }
        const auto items = area.i_at( area.get_bub( from[i] ) );
        const auto space = area.i_at( tile );
        if( !items.empty() && ( area.has_flag( ter_furn_flag::TFLAG_NOITEM, tile ) ||
                               area.has_flag( ter_furn_flag::TFLAG_SEALED, tile ) ||
                               space.free_volume() < items.stored_volume() ||
                               items.size() + space.size() > static_cast<size_t>( space.count_limit() ) ) ) {
            return false;
        }
        tracker.projected_occupants( dest.deck[i], occupants );
        for( Creature *other : occupants ) {
            if( other->is_avatar() || !independent( *other ) ) {
                return false;
            }
            const auto outside = exit_for( area, dest.deck[i], landing, exits );
            if( !outside ) {
                return false;
            }
            exits.insert( *outside );
            moves.push_back( { other, *outside, { 0.5, 0.5 } } );
        }
    }
    for( const auto &cell : from ) {
        tracker.projected_occupants( cell, occupants );
        for( Creature *other : occupants ) {
            if( boarded.count( other ) ) {
                continue;
            }
            if( ( other->is_avatar() && other != &passenger ) || !independent( *other ) ) {
                return false;
            }
            moves.push_back( { other, transform( cell ),
                               rotate_elevator_offset( other->realtime_tile_position(), dest.rotation ) } );
        }
    }

    // A guest must be registered in this projection. Never move the contents
    // of the platform alone when its passenger moved to another region.
    if( std::none_of( moves.begin(), moves.end(), [&]( const auto &move ) {
    return move.who == &passenger;
    } ) ) {
        return false;
    }

    // Separate stacks can be rolled back without touching pre-existing charges.
    struct transfer {
        tripoint_bub_ms source;
        item *original;
        tripoint_bub_ms destination;
        item *copy;
    };
    std::vector<transfer> staged;
    const auto undo_items = [&] {
        for( const auto &entry : staged ) {
            area.i_rem( entry.destination, entry.copy );
        }
    };
    for( size_t i = 0; i < from.size(); ++i ) {
        const auto tile = area.get_bub( dest.deck[i] );
        const auto departure = area.get_bub( from[i] );
        for( item &it : area.i_at( departure ) ) {
            item &placed = area.add_item( tile, it );
            if( placed.is_null() ) {
                undo_items();
                return false;
            }
            staged.push_back( { departure, &it, tile, &placed } );
        }
    }
    for( size_t i = 0; i < vehicles.size(); ++i ) {
        const auto &entry = vehicles[i];
        if( !move_elevator_vehicle( area, *entry.first, transform( entry.second ), dest.rotation ) ) {
            while( i > 0 ) {
                const auto &prior = vehicles[--i];
                move_elevator_vehicle( area, *prior.first, prior.second, ( 4 - dest.rotation ) % 4 );
            }
            undo_items();
            area.rebuild_vehicle_level_caches();
            return false;
        }
    }
    if( !vehicles.empty() ) {
        area.rebuild_vehicle_level_caches();
    }
    if( passenger.is_hauling() ) {
        passenger.stop_hauling();
    }
    if( passenger.get_grab_type() != object_type::NONE ) {
        passenger.grab( object_type::NONE );
    }
    for( const auto &entry : staged ) {
        area.i_rem( entry.source, entry.original );
    }
    for( const auto &move : moves ) {
        move.who->setpos( move.target, false );
        move.who->set_realtime_tile_position( move.offset[0], move.offset[1] );
    }
    // Only the primary avatar owns the camera and the global map origin.
    if( &passenger == &get_avatar() ) {
        g->vertical_shift( z );
        g->update_map( passenger, true );
        cata_event_dispatch::avatar_moves( origin, passenger, area );
    }
    area.invalidate_visibility_cache();
    return true;
}
} // namespace realtime
