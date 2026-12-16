#include "fp3d_item_registry.h"

#include <algorithm>
#include <limits>
#include <ostream>
#include <vector>

#include "cata_utility.h"
#include "character.h"
#include "filesystem.h"
#include "flexbuffer_json.h"
#include "fp3d_identity.h"
#include "item.h"
#include "item_contents.h"
#include "item_location.h"
#include "submap.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "json.h"
#include "realtime_player_simulation.h"
#include "visitable.h"

namespace realtime
{
namespace
{
constexpr std::uint64_t block_size = 65536;
// Leave room for the normal counter even after the last possible block.
constexpr std::uint64_t limit = std::numeric_limits<std::int64_t>::max() - block_size;
}

bool room_item_index::open( const cata_path &directory, const std::string &world_id )
{
    if( !world.empty() || !fp3d_identity::valid_uuid( world_id ) ||
        !assure_dir_exist( directory / "multiplayer" ) ) {
        return false;
    }
    std::uint64_t floor = 0;
    if( !read_floor( directory, world_id, floor ) ) {
        return false;
    }
    path = directory / "multiplayer" / "item_ids.json";
    world = world_id;
    through = floor;
    owner.core.last_entity = std::max( owner.core.last_entity, floor );
    return true;
}

bool room_item_index::read_floor( const cata_path &directory, const std::string &world_id,
                                  std::uint64_t &floor )
{
    const cata_path path = directory / "multiplayer" / "item_ids.json";
    floor = 0;
    if( file_exist( path ) ) {
        bool valid = false;
        const bool read = read_from_file_json( path, [&]( const JsonValue &value ) {
            const auto obj = value.get_object();
            obj.allow_omitted_members();
            valid = obj.get_int( "version" ) == 1 && obj.get_string( "world" ) == world_id &&
                    obj.read( "through", floor, false ) && floor > 0 && floor <= limit;
        } );
        if( !read || !valid ) {
            return false;
        }
    }
    return true;
}

bool room_item_index::reserve( std::uint64_t floor )
{
    // A guest can save independently of the host checkpoint. Persist the
    // entire block before assigning even its first ID. A crash may leave gaps.
    floor = std::max( { floor, through, owner.core.last_entity, std::uint64_t{ 1 } << 32 } );
    if( world.empty() || floor > limit - block_size ) {
        return false;
    }
    const auto end = floor + block_size;
    if( !write_to_file( path, [&]( std::ostream &stream ) {
        JsonOut out( stream );
        out.start_object();
        out.member( "version", 1 );
        out.member( "world", world );
        out.member( "through", end );
        out.end_object();
    }, nullptr ) ) {
        return false;
    }
    owner.core.last_entity = end;
    next = floor + 1;
    through = end;
    return true;
}

item *room_item_index::find( std::uint64_t id ) const
{
    auto it = claims.find( id );
    if( it == claims.end() ) {
        return nullptr;
    }
    item *object = it->second.get();
    return object && object->realtime_item_id == id ? object : nullptr;
}

void room_item_index::prune()
{
    for( auto it = claims.begin(); it != claims.end(); ) {
        if( !it->second || it->second->realtime_item_id != it->first ) {
            it = claims.erase( it );
        } else {
            ++it;
        }
    }
}

bool room_item_index::claim( item &object )
{
    auto &id = object.realtime_item_id;
    const auto *previous = find( id );
    if( previous == &object ) {
        return true;
    }
    const entity_id entity{ id };
    const auto active = owner.key_items.find( entity );
    // Native transfers may replace the object and invalidate its old anchor.
    // A copied stack cannot take over another live object or an actor ID.
    if( !id || id > limit || previous ||
        ( active != owner.key_items.end() && active->second.source &&
          active->second.source.get() != &object ) ||
        ( active == owner.key_items.end() && owner.core.position_of( entity ) ) ) {
        if( ( !next || next > through ) && !reserve( 0 ) ) {
            return false;
        }
        id = next++;
    } else if( id > through ) {
        if( !reserve( id ) ) {
            return false;
        }
    } else if( next && id >= next ) {
        // An imported claim inside an unused block must not be handed out again.
        next = id + 1;
    }
    claims[id] = object.get_safe_reference();
    return true;
}

bool room_item_index::identify( item &root )
{
    if( world.empty() ) {
        return false;
    }
    std::vector<item *> pending{ &root };
    while( !pending.empty() ) {
        item &current = *pending.back();
        pending.pop_back();
        if( current.is_null() ) {
            continue;
        }
        if( !claim( current ) ) {
            return false;
        }
        // visit_items deliberately omits special pockets. Include those here
        // without changing the access rules used by the inventory UI.
        const auto children = current.get_contents().all_items_top( []( item_pocket & ) {
            return true;
        } );
        pending.insert( pending.end(), children.begin(), children.end() );
    }
    return true;
}

bool room_item_index::identify( submap &area )
{
    if( !area.is_uniform() ) {
        for( int y = 0; y < SEEY; ++y ) {
            for( int x = 0; x < SEEX; ++x ) {
                for( item &object : area.get_items( point_sm_ms( x, y ) ) ) {
                    if( !identify( object ) ) {
                        return false;
                    }
                }
            }
        }
    }
    for( const auto &car : area.vehicles ) {
        if( !car ) {
            continue;
        }
        for( const vpart_reference &part : car->get_all_parts() ) {
            auto base = car->part_base( part.part_index() );
            if( base && !identify( *base ) ) {
                return false;
            }
            for( item &object : part.items() ) {
                if( !identify( object ) ) {
                    return false;
                }
            }
            for( item &tool : car->get_tools( part.part() ) ) {
                if( !identify( tool ) ) {
                    return false;
                }
            }
        }
    }
    return true;
}

bool room_item_index::identify( Character &carrier )
{
    const auto pseudo = carrier.get_pseudo_items();
    return carrier.visit_items( [&]( item *object, item * ) {
        if( std::find( pseudo.begin(), pseudo.end(), object ) == pseudo.end() && !identify( *object ) ) {
            return VisitResponse::ABORT;
        }
        return VisitResponse::SKIP;
    } ) != VisitResponse::ABORT;
}
}
