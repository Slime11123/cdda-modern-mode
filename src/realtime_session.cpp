#include "realtime_session.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace realtime
{

namespace
{

bool valid_position( world_position pos )
{
    // Keep the integer cell and its neighboring collision queries representable.
    const double min = std::numeric_limits<int>::min() + 16.0;
    const double max = std::numeric_limits<int>::max() - 16.0;
    return min <= pos.x && pos.x <= max && min <= pos.y && pos.y <= max;
}

bool valid_input( const movement_intent &movement, const combat_intent &combat )
{
    return movement.x >= -1 && movement.x <= 1 && movement.y >= -1 && movement.y <= 1 &&
           movement.stance >= movement_stance::walk && movement.stance <= movement_stance::prone &&
           std::isfinite( movement.heading_degrees ) && std::isfinite( combat.heading_degrees ) &&
           ( !combat.aim_camera_pitch_degrees ||
             ( std::isfinite( *combat.aim_camera_pitch_degrees ) &&
               std::abs( *combat.aim_camera_pitch_degrees ) <= 90.0 ) ) &&
           ( !combat.aim_point || valid_position( *combat.aim_point ) );
}

bool eligible( const command_envelope &entry, const player_state &state, simulation_tick tick,
               std::uint64_t version )
{
    const auto &cmd = entry.command;
    return state.entity.value && state.connected && entry.connection == state.connection &&
           cmd.observed_tick.value <= tick.value && cmd.observed_version <= version &&
           cmd.sequence > state.acknowledged_sequence && valid_input( cmd.movement, cmd.combat ) &&
           ( !cmd.view_heading_degrees || std::isfinite( *cmd.view_heading_degrees ) );
}

bool valid_item( entity_id id, const item_state &details )
{
    return !details.type_id.empty() && details.quantity >= 0 &&
           ( !details.carrier || ( details.carrier->value && !( *details.carrier == id ) ) );
}

bool same_state( const entity_state &a, const entity_state &b )
{
    return a.kind == b.kind && a.position == b.position && a.motion == b.motion &&
           a.inventory_item == b.inventory_item;
}

} // namespace

bool region_bounds::contains( world_position pos ) const
{
    return min.x <= pos.x && pos.x < max.x && min.y <= pos.y && pos.y < max.y &&
           min.z <= pos.z && pos.z <= max.z;
}

std::optional<world_delta> difference( const world_snapshot &before, const world_snapshot &after )
{
    if( !( before.scope == after.scope ) || before.version >= after.version ) {
        return std::nullopt;
    }
    world_delta result{ before.version, after.clock, after.version, {}, {}, after.viewer, after.scope };
    for( const auto &entry : after.entities ) {
        const auto old = before.entities.find( entry.first );
        if( old == before.entities.end() || !same_state( old->second, entry.second ) ) {
            result.upserts.insert( entry );
        }
    }
    for( const auto &entry : before.entities ) {
        if( after.entities.count( entry.first ) == 0 ) {
            result.removals.push_back( entry.first );
        }
    }
    return result;
}

bool apply_delta( world_snapshot &base, world_delta delta )
{
    if( !( base.scope == delta.scope ) || base.version != delta.base_version ||
        delta.version <= delta.base_version || delta.clock.tick.value < base.clock.tick.value ||
        delta.clock.action_time < base.clock.action_time ||
        delta.clock.calendar_elapsed < base.clock.calendar_elapsed ) {
        return false;
    }
    // Validate the entire update before removing anything from the replica.
    std::set<entity_id> removed;
    for( entity_id id : delta.removals ) {
        if( !base.entities.count( id ) || delta.upserts.count( id ) || !removed.insert( id ).second ) {
            return false;
        }
    }
    const auto resulting_state = [&]( entity_id id ) -> const entity_state * {
        if( const auto updated = delta.upserts.find( id ); updated != delta.upserts.end() ) {
            return &updated->second;
        }
        const auto old = base.entities.find( id );
        return old == base.entities.end() || removed.count( id ) ? nullptr : &old->second;
    };
    if( delta.viewer ) {
        const auto &viewer = *delta.viewer;
        if( viewer.connection != delta.scope.connection || !std::isfinite( viewer.view_heading_degrees ) ||
            !valid_input( viewer.movement, viewer.combat ) ||
            ( base.viewer && viewer.acknowledged_sequence < base.viewer->acknowledged_sequence ) ) {
            return false;
        }
        if( viewer.entity.value ) {
            const auto *actor = resulting_state( viewer.entity );
            if( !actor || actor->kind != entity_kind::player ) {
                return false;
            }
        }
    } else if( base.viewer || delta.scope.connection ) {
        return false;
    }
    for( const auto &entry : delta.upserts ) {
        const entity_state &state = entry.second;
        if( !entry.first.value || !valid_position( state.position ) ||
            state.kind < entity_kind::player || state.kind > entity_kind::item ||
            ( state.inventory_item && ( state.kind != entity_kind::item ||
                                        !valid_item( entry.first, *state.inventory_item ) ) ) ||
            ( state.motion && ( state.kind != entity_kind::vehicle ||
                                !std::isfinite( state.motion->velocity ) ||
                                !( state.motion->heading_degrees >= 0 && state.motion->heading_degrees < 360 ) ) ) ) {
            return false;
        }
        if( state.inventory_item && state.inventory_item->carrier ) {
            const auto *owner = resulting_state( *state.inventory_item->carrier );
            if( !owner || ( owner->kind != entity_kind::player && owner->kind != entity_kind::npc &&
                            owner->kind != entity_kind::monster ) || !( owner->position == state.position ) ) {
                return false;
            }
        }
    }
    for( entity_id entity : delta.removals ) {
        base.entities.erase( entity );
    }
    for( const auto &entry : delta.upserts ) {
        base.entities.erase( entry.first );
    }
    base.entities.merge( delta.upserts );
    base.clock = delta.clock;
    base.version = delta.version;
    base.viewer = delta.viewer;
    return true;
}

bool local_transport::submit( command_envelope command )
{
    constexpr std::size_t pending_command_limit = 1024;
    if( commands.size() >= pending_command_limit ) {
        return false;
    }
    commands.push_back( command );
    return true;
}

bool local_transport::has_input_edge( const simulation &authority, simulation_tick tick,
                                      std::uint64_t version ) const
{
    for( const auto &entry : commands ) {
        const auto state = authority.player_input( entry.sender );
        if( !state || !eligible( entry, *state, tick, version ) ) {
            continue;
        }
        const auto &move = entry.command.movement;
        const auto &combat = entry.command.combat;
        // Repeated held samples, aim coordinates and camera motion are not
        // discrete input. Do not retime the world on every render frame.
        if( move.x != state->movement.x || move.y != state->movement.y ||
            move.stance != state->movement.stance || move.brake != state->movement.brake ||
            combat.auto_melee != state->combat.auto_melee ||
            combat.primary_pressed || combat.primary_held != state->combat.primary_held ||
            combat.aim_held != state->combat.aim_held || combat.reload_pressed ||
            combat.cancel_pressed || combat.cycle_fire_mode ) {
            return true;
        }
    }
    return false;
}

std::vector<command_envelope> local_transport::receive_commands()
{
    return std::exchange( commands, {} );
}

void local_transport::publish( std::vector<game_event> update )
{
    events.insert( events.end(), update.begin(), update.end() );
}

std::vector<game_event> local_transport::receive_events()
{
    return std::exchange( events, {} );
}

bool simulation_checkpoint::valid_clock( int day_minutes ) const
{
    const auto action_ms = clock.action_time.count();
    const auto calendar_ms = clock.calendar_elapsed.count();
    constexpr std::int64_t max_calendar_ms = static_cast<std::int64_t>(
                std::numeric_limits<int>::max() ) * 1000;
    if( day_minutes < world_simulation_settings::min_day_minutes ||
        day_minutes > world_simulation_settings::max_day_minutes ||
        action_ms < 0 || calendar_ms < action_ms || calendar_ms > max_calendar_ms ||
        calendar_remainder < 0 || calendar_remainder >= day_minutes ) {
        return false;
    }
    // V1 saves can include both old 8x sleep and new 36x sleep. One millisecond
    // at 36x adds exactly five old units of bonus time. Use as many new units
    // as possible to find the minimum action time that could produce this clock.
    constexpr auto scale = world_simulation_settings::minutes_per_game_day;
    constexpr int legacy_bonus = 8 - 1;
    constexpr int bonus = local_simulation::sleep_calendar_multiplier - 1;
    static_assert( bonus > 0 && bonus % legacy_bonus == 0 );
    constexpr int ratio = bonus / legacy_bonus;
    constexpr auto unit = legacy_bonus * scale;
    const auto extra = calendar_ms * day_minutes + calendar_remainder - action_ms * scale;
    const auto units = extra / unit;
    return extra >= 0 && extra % unit == 0 && units / ratio + units % ratio <= action_ms;
}

local_simulation::local_simulation( int day_minutes, const simulation_checkpoint &checkpoint ) :
    day_minutes( day_minutes ),
    calendar_remainder( checkpoint.calendar_remainder ),
    last_entity( checkpoint.last_entity ),
    clock( checkpoint.clock ),
    version( checkpoint.version )
{
    if( day_minutes < world_simulation_settings::min_day_minutes ||
        day_minutes > world_simulation_settings::max_day_minutes ) {
        throw std::invalid_argument( "Day length is outside the world setup range" );
    }
    if( !checkpoint.valid_clock( day_minutes ) || version < clock.tick.value ) {
        throw std::invalid_argument( "Invalid simulation checkpoint" );
    }
}

entity_id local_simulation::create_entity( entity_kind kind, world_position position, entity_id saved_id )
{
    if( !valid_position( position ) ) {
        throw std::invalid_argument( "Entity position is outside the simulation coordinates" );
    }
    if( last_entity == std::numeric_limits<std::uint64_t>::max() ) {
        throw std::overflow_error( "Entity ID space exhausted" );
    }
    // Copies and old saves can claim an in-use ID. Allocate above the saved high-water mark.
    const entity_id id = saved_id.value > 0 && saved_id.value < std::numeric_limits<std::uint64_t>::max() &&
                         entities.count( saved_id ) == 0 ? saved_id : entity_id{ last_entity + 1 };
    const auto entry = entities.emplace( id, entity_state{ kind, position } ).first;
    if( is_actor( kind ) ) {
        try {
            actor_cells.emplace( cell_at( position ), &entry->second );
        } catch( ... ) {
            entities.erase( entry );
            throw;
        }
    }
    last_entity = std::max( last_entity, id.value );
    ++version;
    return id;
}

void local_simulation::unlink_item( entity_table::iterator entity )
{
    const auto &details = entity->second.inventory_item;
    if( details && details->carrier ) {
        const auto links = carried_items.find( *details->carrier );
        if( links != carried_items.end() ) {
            links->second.erase( entity->first );
            if( links->second.empty() ) {
                carried_items.erase( links );
            }
        }
    }
}

bool local_simulation::retire_player( player_id player )
{
    // Only for permanently retired session endpoints. Death and reconnect retain replay state.
    const auto it = players.find( player );
    if( it == players.end() ) {
        return false;
    }
    if( it->second.entity.value ) {
        remove_entity( it->second.entity );
    }
    pending_primary.erase( player );
    players.erase( it );
    ++version;
    return true;
}

bool local_simulation::remove_entity( entity_id entity )
{
    const auto found = entities.find( entity );
    if( found == entities.end() ) {
        return false;
    }
    if( is_actor( found->second.kind ) ) {
        forget_actor_cell( cell_at( found->second.position ), found );
        const auto links = carried_items.find( entity );
        if( links != carried_items.end() ) {
            for( const auto id : links->second ) {
                entities.at( id ).inventory_item->carrier.reset();
            }
            carried_items.erase( links );
        }
    }
    unlink_item( found );
    if( found->second.kind == entity_kind::vehicle ) {
        vehicle_offsets.erase( entity );
    }
    entities.erase( found );
    // Preserve player identity and replay protection when a controlled entity dies.
    for( auto &entry : players ) {
        if( entry.second.entity == entity ) {
            entry.second.entity = {};
            if( entry.second.connection ) {
                entry.second.connected = false;
            }
            entry.second.movement = {};
            entry.second.combat = {};
            pending_primary.erase( entry.first );
            entry.second.asleep = false;
        }
    }
    ++version;
    return true;
}

bool local_simulation::set_position( entity_id entity, world_position position )
{
    const auto found = entities.find( entity );
    return found != entities.end() && set_entity_position( found, position );
}

bool local_simulation::set_item_state( entity_id entity, world_position position, item_state details )
{
    const auto found = entities.find( entity );
    if( found == entities.end() || found->second.kind != entity_kind::item ||
        !valid_position( position ) || !valid_item( entity, details ) ) {
        return false;
    }
    if( details.carrier ) {
        const auto owner = entities.find( *details.carrier );
        if( owner == entities.end() || !is_actor( owner->second.kind ) ) {
            return false;
        }
        position = owner->second.position;
    }
    entity_state &state = found->second;
    if( !( state.position == position ) || !( state.inventory_item == details ) ) {
        if( !state.inventory_item || !( state.inventory_item->carrier == details.carrier ) ) {
            if( details.carrier ) {
                carried_items[*details.carrier].insert( entity );
            }
            unlink_item( found );
        }
        state.position = position;
        state.inventory_item = std::move( details );
        ++version;
    }
    return true;
}

bool local_simulation::set_vehicle_state( entity_id entity, world_position position, vehicle_motion motion,
        std::optional<region_bounds> offsets )
{
    const auto found = entities.find( entity );
    if( found == entities.end() || found->second.kind != entity_kind::vehicle ||
        !valid_position( position ) || !std::isfinite( motion.heading_degrees ) ||
        !std::isfinite( motion.velocity ) ) {
        return false;
    }
    bool resized = false;
    if( offsets ) {
        const auto &lo = offsets->min;
        const auto &hi = offsets->max;
        if( !valid_position( lo ) || !valid_position( hi ) || lo.x >= hi.x || lo.y >= hi.y ||
            lo.z > hi.z ) {
            return false;
        }
        auto [it, inserted] = vehicle_offsets.try_emplace( entity, *offsets );
        resized = inserted || !( it->second == *offsets );
        if( resized ) {
            it->second = *offsets;
        }
    } else {
        resized = vehicle_offsets.erase( entity ) != 0;
    }
    motion.heading_degrees = std::fmod( motion.heading_degrees, 360.0 );
    if( motion.heading_degrees < 0 ) {
        motion.heading_degrees += 360.0;
    }
    entity_state &state = found->second;
    if( resized || !( state.position == position ) || !( state.motion == motion ) ) {
        state.position = position;
        state.motion = motion;
        ++version;
    }
    return true;
}

bool local_simulation::set_entity_position( entity_table::iterator entity, world_position position )
{
    if( !valid_position( position ) ) {
        return false;
    }
    entity_state &state = entity->second;
    if( state.inventory_item && state.inventory_item->carrier ) {
        return state.position == position;
    }
    if( !( state.position == position ) ) {
        if( is_actor( state.kind ) ) {
            const spatial_cell old_cell = cell_at( state.position );
            const spatial_cell new_cell = cell_at( position );
            if( old_cell != new_cell ) {
                actor_cells.emplace( new_cell, &state );
                forget_actor_cell( old_cell, entity );
            }
            const auto links = carried_items.find( entity->first );
            if( links != carried_items.end() ) {
                for( const auto id : links->second ) {
                    entities.at( id ).position = position;
                }
            }
        }
        state.position = position;
        ++version;
    }
    return true;
}

bool local_simulation::is_actor( entity_kind kind )
{
    return kind == entity_kind::player || kind == entity_kind::monster || kind == entity_kind::npc;
}

local_simulation::spatial_cell local_simulation::cell_at( world_position position )
{
    // Group each floor's columns contiguously for one lookup per swept column.
    return { position.z, static_cast<int>( std::floor( position.x ) ),
             static_cast<int>( std::floor( position.y ) ) };
}

void local_simulation::forget_actor_cell( spatial_cell cell, entity_table::iterator entity )
{
    const auto occupants = actor_cells.equal_range( cell );
    const auto found = std::find_if( occupants.first, occupants.second, [entity]( const auto & entry ) {
        return entry.second == &entity->second;
    } );
    if( found != occupants.second ) {
        actor_cells.erase( found );
    }
}

bool local_simulation::bind_player( player_id player, entity_id entity, double view_heading )
{
    const auto found = entities.find( entity );
    if( player.value == 0 || found == entities.end() || found->second.kind != entity_kind::player ||
        !std::isfinite( view_heading ) ) {
        return false;
    }
    if( std::any_of( players.begin(), players.end(), [entity]( const auto & entry ) {
        return entry.second.entity == entity;
    } ) ) {
        return false;
    }
    player_state &state = players[player];
    if( state.entity.value != 0 ) {
        return false;
    }
    state.entity = entity;
    state.asleep = false;
    state.sleep_participant = true;
    state.view_heading_degrees = std::remainder( view_heading, 360.0 );
    ++version;
    return true;
}

bool local_simulation::set_connection( player_id player, std::uint64_t generation, bool connected )
{
    const auto found = players.find( player );
    if( found == players.end() || !generation ) {
        return false;
    }
    player_state &state = found->second;
    if( connected ) {
        if( !state.entity.value || ( state.connected && state.connection ) ||
            state.connection == std::numeric_limits<std::uint64_t>::max() ||
            generation != state.connection + 1 ) {
            return false;
        }
        state.connection = generation;
    } else if( !state.connected || generation != state.connection ) {
        return false;
    }
    // Clear held and one-shot inputs without resetting the sequence watermark.
    state.connected = connected;
    state.movement = {};
    state.combat = {};
    pending_primary.erase( player );
    ++version;
    return true;
}

bool local_simulation::reset_after_respawn( player_id player, world_position landing )
{
    const auto it = players.find( player );
    if( it == players.end() || !set_position( it->second.entity, landing ) ) {
        return false;
    }
    // Preserve connection and sequence so packets from before death stay stale.
    it->second.asleep = false;
    it->second.sleep_participant = true;
    it->second.movement = {};
    it->second.combat = {};
    pending_primary.erase( player );
    ++version;
    return true;
}

bool local_simulation::set_player_asleep( player_id player, bool asleep, bool participating )
{
    const auto found = players.find( player );
    if( found == players.end() || found->second.entity.value == 0 ) {
        return false;
    }
    if( found->second.asleep != asleep || found->second.sleep_participant != participating ) {
        found->second.asleep = asleep;
        found->second.sleep_participant = participating;
        ++version;
    }
    return true;
}

int local_simulation::sleep_rate() const
{
    return all_players_asleep() ? sleep_calendar_multiplier : 1;
}

bool local_simulation::all_players_asleep() const
{
    bool has_player = false;
    for( const auto &entry : players ) {
        const player_state &state = entry.second;
        if( !state.entity.value || !state.connected || !state.sleep_participant ) {
            continue;
        }
        if( !state.asleep ) {
            return false;
        }
        has_player = true;
    }
    return has_player;
}

std::optional<player_state> local_simulation::player_input( player_id player ) const
{
    const auto found = players.find( player );
    return found == players.end() ? std::nullopt : std::optional<player_state>( found->second );
}

combat_intent local_simulation::take_combat_input( player_id player )
{
    const auto found = players.find( player );
    if( found == players.end() ) {
        return {};
    }
    combat_intent &input = found->second.combat;
    combat_intent pending = input;
    const auto pressed = pending_primary.find( player );
    if( pressed != pending_primary.end() ) {
        // Multiple packets can arrive in one step. Use the press location once,
        // then fall back to the latest held state (which may already be up).
        pending.aim_held = pressed->second.aim_held;
        pending.aim_point = pressed->second.aim_point;
        pending.ranged_mutation = pressed->second.ranged_mutation;
        pending.melee_target = pressed->second.melee_target;
        pending.heading_degrees = pressed->second.heading_degrees;
        pending.aim_camera_pitch_degrees = pressed->second.aim_camera_pitch_degrees;
        pending_primary.erase( pressed );
    }
    if( pending.primary_pressed || pending.reload_pressed || pending.cancel_pressed ||
        pending.cycle_fire_mode ) {
        input.primary_pressed = false;
        input.ranged_mutation.clear();
        input.reload_pressed = false;
        input.cancel_pressed = false;
        input.cycle_fire_mode = false;
        ++version;
    }
    return pending;
}

std::optional<world_position> local_simulation::position_of( entity_id entity ) const
{
    const auto found = entities.find( entity );
    return found == entities.end() ? std::nullopt :
           std::optional<world_position>( found->second.position );
}

const simulation_clock &local_simulation::time() const
{
    return clock;
}

simulation_checkpoint local_simulation::checkpoint() const
{
    return { clock, version, last_entity, calendar_remainder };
}

std::chrono::milliseconds local_simulation::real_time_for_calendar(
    std::chrono::milliseconds duration ) const
{
    const auto remaining = duration.count() * day_minutes - calendar_remainder;
    if( remaining <= 0 ) {
        return std::chrono::milliseconds::zero();
    }
    return std::chrono::milliseconds( 1 + ( remaining - 1 ) /
                                      world_simulation_settings::minutes_per_game_day );
}

std::vector<game_event> local_simulation::step( std::chrono::milliseconds elapsed,
        const std::vector<command_envelope> &commands )
{
    if( elapsed <= std::chrono::milliseconds::zero() ) {
        throw std::invalid_argument( "Simulation step must advance action time" );
    }
    std::vector<game_event> accepted;
    accepted.reserve( commands.size() );
    // Scale the world calendar using an integer fraction and carry sub-millisecond time.
    const int rate = sleep_rate();
    const auto previous_tick = clock.tick;
    const auto previous_version = version;
    const auto scaled = elapsed.count() * world_simulation_settings::minutes_per_game_day * rate +
                        calendar_remainder;
    ++clock.tick.value;
    clock.action_time += elapsed;
    clock.calendar_elapsed += std::chrono::milliseconds( scaled / day_minutes );
    calendar_remainder = static_cast<int>( scaled % day_minutes );
    ++version;
    for( const command_envelope &entry : commands ) {
        const auto player = players.find( entry.sender );
        if( player == players.end() || !eligible( entry, player->second, previous_tick, previous_version ) ) {
            continue;
        }
        player_state &state = player->second;
        const player_command &command = entry.command;
        state.acknowledged_sequence = command.sequence;
        state.movement = command.movement;
        if( command.view_heading_degrees ) {
            state.view_heading_degrees = std::remainder( *command.view_heading_degrees, 360.0 );
        }
        const bool pressed = state.combat.primary_pressed || command.combat.primary_pressed ||
                             ( command.combat.primary_held && !state.combat.primary_held );
        if( pressed && !state.combat.primary_pressed ) {
            pending_primary.insert_or_assign( entry.sender, command.combat );
        }
        const bool reload = state.combat.reload_pressed || command.combat.reload_pressed;
        const bool cancel = state.combat.cancel_pressed || command.combat.cancel_pressed;
        const bool cycle_fire_mode = state.combat.cycle_fire_mode || command.combat.cycle_fire_mode;
        state.combat = command.combat;
        state.combat.primary_pressed = pressed;
        state.combat.reload_pressed = reload;
        state.combat.cancel_pressed = cancel;
        state.combat.cycle_fire_mode = cycle_fire_mode;
        accepted.push_back( { clock.tick, entry.sender, state.entity, command.sequence,
                              command.local_interaction, entry.connection } );
    }
    return accepted;
}

world_snapshot local_simulation::snapshot( player_id viewer,
        const std::vector<region_bounds> &interest ) const
{
    world_snapshot result{ clock, version, {}, std::nullopt, { viewer, interest } };
    const auto player = players.find( viewer );
    if( player != players.end() ) {
        result.viewer = player->second;
        result.scope.connection = player->second.connection;
    }
    for( const auto &entity : entities ) {
        const auto box = entity.second.kind == entity_kind::vehicle ?
                         vehicle_offsets.find( entity.first ) : vehicle_offsets.end();
        const auto &pos = entity.second.position;
        const auto visible = [&]( const region_bounds &region ) {
            if( box == vehicle_offsets.end() ) {
                return region.contains( pos );
            }
            const auto &offset = box->second;
            return region.min.z <= region.max.z &&
                   static_cast<std::int64_t>( pos.z ) + offset.max.z >= region.min.z &&
                   static_cast<std::int64_t>( pos.z ) + offset.min.z <= region.max.z &&
                   region.min.x < region.max.x && region.min.y < region.max.y &&
                   pos.x + offset.min.x < region.max.x && pos.x + offset.max.x > region.min.x &&
                   pos.y + offset.min.y < region.max.y && pos.y + offset.max.y > region.min.y;
        };
        if( ( result.viewer && result.viewer->entity == entity.first ) ||
            std::any_of( interest.begin(), interest.end(), visible ) ) {
            result.entities.insert( entity );
        }
    }
    return result;
}

game_session::game_session( simulation &authority, transport &connection ) :
    authority( authority ), connection( connection ) {}

bool room_config::accepts( const connection_target &target ) const
{
    const bool address = !target.host.empty() && target.port &&
                         target.host.find_first_of( " \t\r\n/\\" ) == std::string::npos &&
                         target.host.find( '\0' ) == std::string::npos;
    switch( target.route ) {
        case connection_route::local:
            return target.host.empty() && !target.port;
        case connection_route::lan_discovery:
            return allow_lan && advertise_lan && target.host.empty() && !target.port;
        case connection_route::lan_direct:
            return allow_lan && address;
        case connection_route::public_direct:
            return allow_public && address;
    }
    return false;
}

game_session::game_session( simulation &authority, transport &connection, room_config room ) :
    config( std::move( room ) ), authority( authority ), connection( connection )
{
    if( config->world_save_id.empty() || config->roster.empty() ||
        config->data.protocol != data_manifest::current_protocol || config->data.game_version.empty() ||
        config->day_minutes != authority.world_day_minutes() ||
        ( config->advertise_lan && !config->allow_lan ) ) {
        throw std::invalid_argument( "Incomplete room configuration" );
    }
    std::set<std::string> saves;
    std::set<std::string> mod_ids;
    for( const auto &mod : config->data.mods ) {
        if( mod.first.empty() || !mod_ids.insert( mod.first ).second ) {
            throw std::invalid_argument( "Invalid or duplicate room mod" );
        }
    }
    for( const auto &entry : config->roster ) {
        if( !entry.first.value || entry.second.save_id.empty() ||
            !saves.insert( entry.second.save_id ).second ) {
            throw std::invalid_argument( "Invalid or duplicate room player save" );
        }
    }
}

const room_config *game_session::room() const
{
    return config ? &*config : nullptr;
}

bool game_session::active( session_endpoint endpoint ) const
{
    if( !config || !endpoint.generation || !config->roster.count( endpoint.player ) ) {
        return false;
    }
    const auto state = authority.player_input( endpoint.player );
    return state && state->connected && state->connection == endpoint.generation;
}

std::optional<world_snapshot> game_session::join( session_endpoint previous, const data_manifest &data,
        const std::vector<region_bounds> &interest, const connection_target &target )
{
    if( !config || !config->accepts( target ) || !( config->data == data ) ||
        !config->roster.count( previous.player ) ||
        previous.generation == std::numeric_limits<std::uint64_t>::max() ||
        !authority.set_connection( previous.player, previous.generation + 1, true ) ) {
        return std::nullopt;
    }
    return authority.snapshot( previous.player, interest );
}

bool game_session::disconnect( session_endpoint endpoint )
{
    return active( endpoint ) && authority.set_connection( endpoint.player, endpoint.generation, false );
}

bool game_session::submit_from( session_endpoint endpoint, const player_command &command )
{
    return active( endpoint ) && !command.local_interaction &&
           connection.submit( { endpoint.player, command, endpoint.generation } );
}

bool game_session::submit( player_id endpoint, const player_command &command )
{
    return !config && connection.submit( { endpoint, command } );
}

void game_session::step( std::chrono::milliseconds elapsed )
{
    if( elapsed <= std::chrono::milliseconds::zero() ) {
        throw std::invalid_argument( "Simulation step must advance action time" );
    }
    auto commands = connection.receive_commands();
    if( config ) {
        commands.erase( std::remove_if( commands.begin(), commands.end(), [&]( const command_envelope &entry ) {
            return entry.command.local_interaction || !active( { entry.sender, entry.connection } );
        } ), commands.end() );
    }
    connection.publish( authority.step( elapsed, commands ) );
}

world_snapshot game_session::snapshot( player_id viewer,
                                      const std::vector<region_bounds> &interest ) const
{
    return authority.snapshot( viewer, interest );
}

std::vector<game_event> game_session::receive_events()
{
    auto events = connection.receive_events();
    if( config ) {
        events.erase( std::remove_if( events.begin(), events.end(), [&]( const game_event &event ) {
            return !active( { event.player, event.connection } );
        } ), events.end() );
    }
    return events;
}

} // namespace realtime
