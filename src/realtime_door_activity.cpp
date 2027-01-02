#include "realtime_door_activity.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "calendar.h"
#include "character.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "avatar.h"
#include "fp3d_admission.h"
#endif
#include "creature_tracker.h"
#include "enums.h"
#include "flexbuffer_json.h"
#include "fp3d_ui_language.h"
#include "game.h"
#include "gates.h"
#include "iexamine.h"
#include "json.h"
#include "line.h"
#include "map.h"
#include "mapdata.h"
#include "messages.h"
#include "monster.h"
#include "npc.h"
#include "player_activity.h"
#include "realtime_collision.h"
#include "realtime_item_work.h"
#include "realtime_session.h"
#include "realtime_sight.h"
#include "translations.h"
#include "vpart_position.h"

namespace realtime
{

namespace
{

world_position creature_position( const Creature &who )
{
    const auto &offset = who.realtime_tile_position();
    const tripoint_abs_ms &tile = who.pos_abs();
    return { tile.x() + offset[0], tile.y() + offset[1], tile.z() };
}

} // namespace

bool walkable_door( map &here, const tripoint_bub_ms &tile )
{
    if( !here.inbounds( tile ) || here.passable( tile ) ||
        !( here.has_flag( ter_furn_flag::TFLAG_DOOR, tile ) ||
           here.has_flag( ter_furn_flag::TFLAG_WINDOW, tile ) ) ||
        here.has_flag( ter_furn_flag::TFLAG_LOCKED, tile ) || here.veh_at( tile ) ||
        here.impassable_field_at( tile ) ) {
        return false;
    }
    const auto &terrain = here.ter( tile ).obj();
    const auto &furniture = here.furn( tile ).obj();
    // Match map::open_door priority. Opening a shutter or removing curtains
    // alone does not necessarily create a passage.
    if( terrain.open ) {
        return terrain.open->movecost > 0 && furniture.movecost >= 0;
    }
    return furniture.open && terrain.movecost > 0 && furniture.open->movecost >= 0;
}

bool fixed_pickup_storage( const map &area, const tripoint_bub_ms &tile )
{
    if( !area.inbounds( tile ) ) {
        return false;
    }
    return fixed_pickup_storage( area.ter( tile ).obj(),
                                 area.has_furn( tile ) ? &area.furn( tile ).obj() : nullptr,
                                 get_creature_tracker().continuous_projection() );
}

bool fixed_pickup_storage( const ter_t &terrain, const furn_t *furniture, bool continuous )
{
    if( furniture && furniture->has_flag( ter_furn_flag::TFLAG_CONTAINER ) ) {
        return true;
    }
    const auto blocked = []( const map_data_common_t &surface ) {
        return surface.has_flag( ter_furn_flag::TFLAG_NOITEM ) ||
               surface.has_flag( ter_furn_flag::TFLAG_SEALED );
    };
    if( !continuous || blocked( terrain ) || ( furniture && blocked( *furniture ) ) ) {
        return false;
    }
    // Plain shelves have PLACE_ITEM but no CONTAINER. Terrain must have
    // both flags so ordinary floors and special examine actions stay intact.
    const map_data_common_t &fixture = furniture ?
                                      static_cast<const map_data_common_t &>( *furniture ) : terrain;
    return fixture.has_flag( ter_furn_flag::TFLAG_PLACE_ITEM ) && fixture.max_volume > 0_ml &&
           ( furniture || fixture.has_flag( ter_furn_flag::TFLAG_CONTAINER ) ) &&
           ( fixture.has_examine( iexamine::none ) || fixture.has_examine( iexamine::invalid ) );
}

bool can_inspect_dim_storage( const Character &viewer, const map &area, const tripoint_bub_ms &tile )
{
    // The apparent-light cache belongs to the local avatar. Preserve the
    // direction cone and occlusion even when a cabinet is too dark for pl_sees.
    if( !get_creature_tracker().continuous_projection() || &viewer != &get_player_character() ||
        viewer.is_blind() || viewer.is_dead_state() || tile.z() != viewer.posz() ||
        !area.inbounds( tile ) || square_dist( viewer.pos_bub( area ), tile ) > 1 ||
        !fixed_pickup_storage( area, tile ) || area.veh_at( tile ) ) {
        return false;
    }
    return !area.furn( tile )->open &&
           !area.ter( tile )->open && !area.has_flag( ter_furn_flag::TFLAG_SEALED, tile ) &&
           area.accessible_items( tile ) && area.could_see_items( tile, viewer ) &&
           !map::apparent_light_helper( area.access_cache( tile.z() ), tile ).obstructed &&
           sees_tile( viewer, area, tile );
}

bool sees_interaction_tile( const Character &viewer, const map &area, const tripoint_bub_ms &tile )
{
    if( viewer.is_blind() || tile.z() != viewer.posz() || !area.inbounds( tile ) ) {
        return false;
    }
    if( viewer.sees( area, tile ) || can_inspect_dim_storage( viewer, area, tile ) ) {
        return true;
    }
    // The lighting threshold can hide even the tile underfoot from pl_sees.
    // Use the same adjacent line of sight as a guest for fixed access points.
    if( !get_creature_tracker().continuous_projection() ||
        square_dist( viewer.pos_bub( area ), tile ) > 1 || !sees_tile( viewer, area, tile ) ) {
        return false;
    }
    const auto &terrain = area.ter( tile ).obj();
    const auto &fixture = area.furn( tile ).obj();
    return terrain.open || terrain.close || fixture.open || fixture.close ||
           area.has_flag( ter_furn_flag::TFLAG_GOES_UP, tile ) ||
           area.has_flag( ter_furn_flag::TFLAG_GOES_DOWN, tile ) ||
           area.has_flag( ter_furn_flag::TFLAG_CLIMBABLE, tile );
}

bool can_reach_door( const Character &who, const map &here, const tripoint_abs_ms &target )
{
    const auto local = here.get_bub( target );
    if( !here.inbounds( local ) || target.z() != who.posz() ||
        square_dist( local, who.pos_bub( here ) ) > 1 || here.veh_at( local ) ||
#if defined(TILES) && defined(ENABLE_FP3D)
        ( who.is_avatar() && &who != &get_avatar() ?
          !here.sees( who.pos_bub( here ), local, 2 ) : !sees_interaction_tile( who, here, local ) ) ) {
#else
        !who.sees( here, local ) ) {
#endif
        return false;
    }
    const world_position origin = creature_position( who );
    const double x = std::clamp( origin.x, static_cast<double>( target.x() ), target.x() + 1.0 );
    const double y = std::clamp( origin.y, static_cast<double>( target.y() ), target.y() + 1.0 );
    return std::hypot( x - origin.x, y - origin.y ) <= 1.0;
}

namespace
{

bool doorway_occupied( const Character &who, const tripoint_abs_ms &target )
{
    const creature_tracker &creatures = get_creature_tracker();
    const auto blocks_door = [&]( const Creature &actor ) {
        return !actor.is_dead_state() && !actor.is_hallucination() &&
               actor_overlaps_tile( creature_position( actor ), target );
    };
#if defined(TILES) && defined(ENABLE_FP3D)
    if( blocks_door( get_avatar() ) ) {
        return true;
    }
    for( const auto &remote : fp3d_multiplayer::admission_server::visible_guests() ) {
        if( blocks_door( *remote.first ) ) {
            return true;
        }
    }
#endif
    const auto &monsters = creatures.get_monsters_list();
    if( actor_overlaps_tile( creature_position( who ), target ) ||
        std::any_of( monsters.begin(), monsters.end(), [&]( const auto &actor ) {
            return blocks_door( *actor );
        } ) ) {
        return true;
    }
    for( const npc &actor : g->all_npcs() ) {
        if( blocks_door( actor ) ) {
            return true;
        }
    }
    return false;
}

struct door_activity_actor : activity_actor {
    tripoint_abs_ms target;
    ter_str_id terrain;
    furn_str_id furniture;
    std::uint64_t revision = 0;
    bool opening = false;

    const activity_id &get_type() const override {
        return door_activity_id();
    }

    std::unique_ptr<activity_actor> clone() const override {
        return std::make_unique<door_activity_actor>( *this );
    }

    std::optional<int> move_cost( const Character &who, map &here ) const {
        if( !who.is_avatar() || !get_creature_tracker().continuous_projection() ||
            !can_reach_door( who, here, target ) ) {
            return std::nullopt;
        }
        const auto local = here.get_bub( target );
        if( here.ter( local ).id() != terrain || here.furn( local ).id() != furniture ||
            storage_revision( here, local ) != revision ) {
            return std::nullopt;
        }
        if( opening ) {
            return here.open_door( who, local, !here.is_outside( who.pos_bub( here ) ), true ) ?
                   std::optional<int>( to_moves<int>( 1_seconds ) ) : std::nullopt;
        }
        if( doorway_occupied( who, target ) ) {
            return std::nullopt;
        }
        return doors::map_door_close_moves( here, who, local );
    }

    void start( player_activity &act, Character &who ) override {
        const auto cost = move_cost( who, get_map() );
        if( !cost ) {
            if( !opening && actor_overlaps_tile( creature_position( who ), target ) ) {
                who.add_msg_if_player( m_info, fp3d_ui::text( "Step clear of the doorway before closing it.",
                                       "你还挡在门口，退开一点再关门。" ) );
            } else {
                who.add_msg_if_player( m_info, _( "You can't operate that door right now." ) );
            }
            act.set_to_null();
            return;
        }
        act.moves_total = *cost;
        act.moves_left = 0;
    }

    void do_turn( player_activity &act, Character &who ) override {
        const auto cost = move_cost( who, get_map() );
        if( !cost || *cost != act.moves_total ) {
            who.add_msg_if_player( m_info, _( "Door operation interrupted." ) );
            act.set_to_null();
        }
    }

    void finish( player_activity &act, Character &who ) override {
        map &here = get_map();
        const auto cost = move_cost( who, here );
        if( !cost || *cost != act.moves_total ) {
            who.add_msg_if_player( m_info, _( "Door operation interrupted." ) );
            act.set_to_null();
            return;
        }
        const auto local = here.get_bub( target );
        if( opening ) {
            if( here.open_door( who, local, !here.is_outside( who.pos_bub( here ) ) ) ) {
                who.add_msg_if_player( _( "You open the %s." ), here.name( local ) );
            }
        } else {
            // Closing applies a native move charge. A realtime door interaction has no charge.
            const int moves = who.get_moves();
            doors::close_door( here, who, local );
            who.set_moves( moves );
        }
        act.set_to_null();
    }

    std::string get_progress_message( const player_activity & ) const override {
        return opening ? _( "Opening the door" ) : _( "Closing the door" );
    }

    void serialize( JsonOut &out ) const override {
        out.start_object();
        out.member( "target", target );
        out.member( "terrain", terrain );
        out.member( "furniture", furniture );
        out.member( "revision", revision );
        out.member( "opening", opening );
        out.end_object();
    }
};

} // namespace

const activity_id &door_activity_id()
{
    static const activity_id id( "ACT_REALTIME_DOOR" );
    return id;
}

void start_door_interaction( Character &who, map &here, const tripoint_abs_ms &target,
                             std::optional<bool> opening )
{
    if( who.activity || !can_reach_door( who, here, target ) ) {
        who.add_msg_if_player( m_info, _( "You can't operate that door right now." ) );
        return;
    }
    const auto local = here.get_bub( target );
    door_activity_actor action;
    action.target = target;
    action.terrain = here.ter( local ).id();
    action.furniture = here.furn( local ).id();
    action.revision = storage_revision( here, local );
    // Only automatic travel and quick interaction infer the default direction.
    action.opening = opening.value_or( action.terrain->open || action.furniture->open );
    who.assign_activity( action );
}

std::unique_ptr<activity_actor> deserialize_door_activity( JsonValue &data )
{
    auto action = std::make_unique<door_activity_actor>();
    const JsonObject object = data.get_object();
    object.read( "target", action->target );
    object.read( "terrain", action->terrain );
    object.read( "furniture", action->furniture );
    object.read( "revision", action->revision );
    object.read( "opening", action->opening );
    return action;
}

} // namespace realtime
