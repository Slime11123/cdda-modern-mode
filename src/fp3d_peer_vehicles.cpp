#include "fp3d_peer_vehicles.h"

#include <algorithm>
#include <cmath>
#include <tuple>

#include "json.h"
#include "avatar.h"
#include "map.h"
#include "level_cache.h"
#include "fp3d_realtime_2d_pose.h"
#include "veh_type.h"
#include "vehicle.h"

namespace fp3d_multiplayer
{
namespace
{
using namespace fp3d_vehicle;
constexpr size_t vehicle_limit = 256;
constexpr size_t part_limit = 8192;

bool seen( const visible_map &cells, const tripoint_abs_ms &pos, int level )
{
    const auto it = cells.find( { pos.x(), pos.y() } );
    return pos.z() == level && it != cells.end() && !it->second.remembered;
}

bool same_pose( const vehicle_view &a, const vehicle_view &b )
{
    const auto pose = []( const vehicle_view &v ) {
        return std::tie( v.origin, v.angle_degrees, v.pivot_x, v.pivot_y, v.velocity_vmi,
                         v.steering_degrees, v.engine_running, v.root_offset, v.continuous );
    };
    return pose( a ) == pose( b );
}

int state( const part_view &part )
{
    return part.broken | ( part.open << 1 ) | ( part.enabled << 2 ) | ( part.glazed_door << 3 );
}

bool same_parts( const vehicle_view &a, const vehicle_view &b )
{
    return std::equal( a.parts.begin(), a.parts.end(), b.parts.begin(), b.parts.end(),
    [&]( const part_view &p, const part_view &q ) {
        return p.index == q.index && p.id == q.id && p.variant == q.variant &&
               p.mount_x == q.mount_x && p.mount_y == q.mount_y &&
               p.native_position - a.origin == q.native_position - b.origin &&
               p.health == q.health && state( p ) == state( q ) && p.kind == q.kind;
    } );
}

bool bounded( double v, double limit )
{
    return std::isfinite( v ) && std::abs( v ) <= limit;
}
} // namespace

std::vector<const part_view *> overhead_parts( const vehicle_view &car, bool aboard )
{
    // Match vehicle::part_displayed_at: preserve installation order on ties
    // and hide roof layers only when riding this particular vehicle.
    std::map<std::pair<int, int>, const part_view *> selected;
    for( const auto &part : car.parts ) {
        if( part.hidden ) {
            continue;
        }
        const int order = vpart_id( part.id )->z_order;
        if( order < 0 || ( aboard && order >= 9 ) ) {
            continue;
        }
        auto &best = selected[{ part.mount_x, part.mount_y }];
        if( !best || order > vpart_id( best->id )->z_order ) {
            best = &part;
        }
    }
    std::vector<const part_view *> result;
    for( const auto &entry : selected ) {
        result.push_back( entry.second );
    }
    return result;
}

void peer_map::update_parked_art( const visible_map &next, const visible_vehicles &cars )
{
    visible_vehicles retained;
    size_t remaining = part_limit;
    for( const auto &[id, car] : cars ) {
        const auto old = parked_art.find( id );
        if( car->velocity_vmi || old == parked_art.end() || !same_pose( *old->second, *car ) ) {
            retained.emplace( id, car );
            continue;
        }
        if( old->second == car ) {
            retained.emplace( id, car );
            continue;
        }
        // Only carry forward the last visible exterior sprite of each mount.
        // A new observation wins even when the replacement has a different index.
        std::set<std::pair<int, int>> mounts;
        for( const auto &part : car->parts ) {
            mounts.emplace( part.mount_x, part.mount_y );
        }
        std::shared_ptr<vehicle_view> combined;
        for( const auto *part : overhead_parts( *old->second, false ) ) {
            if( !remaining || mounts.count( { part->mount_x, part->mount_y } ) ) {
                continue;
            }
            const auto &pos = part->native_position;
            const auto tile = next.find( { pos.x(), pos.y() } );
            if( tile == next.end() || !tile->second.remembered ) {
                continue;
            }
            if( !combined ) {
                combined = std::make_shared<vehicle_view>( *car );
            }
            combined->parts.push_back( *part );
            --remaining;
        }
        retained.emplace( id, combined ? combined : car );
    }
    parked_art.swap( retained );
}

visible_vehicles capture_vehicles( const std::set<const vehicle *> &chassis,
                                   const visible_map &cells, int level, const visible_vehicles &previous )
{
    visible_vehicles cars;
    size_t count = 0;
    for( const vehicle *veh : chassis ) {
        const auto id = veh->realtime_entity_id;
        if( !id || veh->pos_abs().z() != level || cars.size() >= vehicle_limit ) {
            continue;
        }
        auto car = std::make_shared<vehicle_view>();
        fp3d_snapshot::capture_vehicle_root( *car, veh, true );
        // Never serialize a pointer, user-assigned name, cargo, or passenger identity.
        car->render_identity = id;
        car->name.clear();
        for( int i = 0; i < veh->part_count(); ++i ) {
            const auto &part = veh->part( i );
            if( part.removed || part.is_fake || part.hidden ) {
                continue;
            }
            const auto pos = car->continuous ? veh->abs_part_pos( part ) :
                             veh->mount_to_tripoint_abs( part.mount );
            if( seen( cells, pos, level ) ) {
                car->parts.push_back( fp3d_snapshot::capture_vehicle_part( part, i, pos ) );
            }
        }
        if( car->parts.empty() || count + car->parts.size() > part_limit ) {
            continue;
        }
        count += car->parts.size();
        car->real_parts = car->parts.size();
        const auto old = previous.find( id );
        if( old != previous.end() && same_pose( *old->second, *car ) && same_parts( *old->second, *car ) ) {
            cars.emplace( id, old->second );
        } else {
            cars.emplace( id, std::move( car ) );
        }
    }
    return cars;
}

std::vector<fp3d_net::motion> chassis_motion( const avatar &viewer, map &area, const peer_map &terrain )
{
    std::vector<fp3d_net::motion> result;
    if( terrain.vehicles.empty() || viewer.pos_abs().z() != terrain.z ) {
        return result;
    }
    // Send only a transform for vehicles already known to this viewer. Parts,
    // interactions and native positions still come from the map delta.
    std::set<std::uint64_t> sent;
    for( const vehicle *veh : area.get_cache_ref( terrain.z ).vehicle_list ) {
        const auto id = veh->realtime_entity_id;
        const auto known = terrain.vehicles.find( id );
        if( known == terrain.vehicles.end() || veh->pos_abs().z() != terrain.z ||
            ( !veh->velocity && !known->second->velocity_vmi && !veh->realtime_pose ) ||
            sent.count( id ) ) {
            continue;
        }
        const auto &parts = known->second->parts;
        const bool visible = std::any_of( parts.begin(), parts.end(), [&]( const auto &part ) {
            if( part.index < 0 || part.index >= veh->part_count() ) {
                return false;
            }
            const auto &live = veh->part( part.index );
            return !live.removed && !live.hidden && !live.is_fake &&
                   guest_sees_tile( viewer, veh->abs_part_pos( live ) );
        } );
        if( !visible ) {
            continue;
        }
        vehicle_view root;
        fp3d_snapshot::capture_vehicle_root( root, veh, true );
        sent.insert( id );
        fp3d_net::motion m;
        m.id = id;
        m.x = root.origin.x() + .5 + root.root_offset[0];
        m.y = root.origin.y() + .5 + root.root_offset[1];
        m.heading = root.angle_degrees;
        m.z = root.origin.z();
        m.pivot_x = root.pivot_x;
        m.pivot_y = root.pivot_y;
        const double speed = root.velocity_vmi * .0044704;
        m.vx = speed * std::cos( m.heading * .017453292519943295 );
        m.vy = speed * std::sin( m.heading * .017453292519943295 );
        result.push_back( m );
        if( result.size() == 256 ) {
            break;
        }
    }
    return result;
}

void write_chassis_motion( JsonOut &out, const std::vector<fp3d_net::motion> &samples )
{
    if( samples.empty() ) {
        return;
    }
    out.member( "chassis_motion" );
    out.start_array();
    for( const auto &m : samples ) {
        out.start_array();
        out.write( m.id );
        out.write( m.x );
        out.write( m.y );
        out.write( m.heading );
        out.write( m.z );
        out.write( m.pivot_x );
        out.write( m.pivot_y );
        out.end_array();
    }
    out.end_array();
}

bool peer_view::apply_terrain( const std::string &payload, bool full )
{
    const int level = terrain.z;
    if( !terrain.apply( payload, full ) ) {
        return false;
    }
    // Map delivery can lag behind UDP. Forget cars which left sight, but do
    // not roll a still visible vehicle back to an older map position.
    if( level != terrain.z || ( full && !terrain.vehicle_tick ) ) {
        current_chassis.clear();
    }
    for( auto it = current_chassis.begin(); it != current_chassis.end(); ) {
        if( !terrain.vehicles.count( it->first ) ) {
            it = current_chassis.erase( it );
        } else {
            ++it;
        }
    }
    visual_chassis.clear();
    if( terrain.vehicle_tick ) {
        const auto arrival = std::chrono::steady_clock::now();
        for( const auto &[id, car] : terrain.vehicles ) {
            const auto old = current_chassis.find( id );
            if( old == current_chassis.end() || old->second.stamp >= terrain.vehicle_tick ) {
                continue;
            }
            // The reliable map also supplies an absolute transform when a
            // final stop packet was lost and no new motion frame is due.
            record_chassis( id, { { car->origin.x() + .5 + car->root_offset[0],
                                    car->origin.y() + .5 + car->root_offset[1], car->angle_degrees },
                                  terrain.z, car->pivot_x, car->pivot_y, terrain.vehicle_tick,
                                  arrival, {}, interpolation_seconds } );
        }
    }
    return true;
}

realtime::vehicle_pose peer_view::motion_sample::at( std::uint64_t id,
        std::chrono::steady_clock::time_point time ) const
{
    const double age = std::chrono::duration<double>( time - received ).count();
    return fp3d_realtime_2d_pose::blend_chassis( { id, z, from }, { id, z, pose }, age / seconds );
}

void peer_view::motion_sample::bind_rider( peer_pose &rider ) const
{
    if( ( rider.flags & peer_pose::driving ) || rider.position_tick != stamp || z != rider.z ) {
        return;
    }
    // Preserve movement inside the cabin. A player packet and a vehicle packet
    // can be lost independently, so only measure offsets from a matched pair.
    const auto local = fp3d_realtime_2d_pose::reproject_rider(
                           { rider.x, rider.y, rider.z }, pose, {} );
    const double dx = local.x - ( rider.mount_x - pivot_x );
    const double dy = local.y - ( rider.mount_y - pivot_y );
    if( dx * dx + dy * dy <= 2.000001 ) {
        rider.cabin_offset = std::array<double, 2>{ dx, dy };
        rider.cabin_tick = stamp;
    }
}

void peer_view::record_chassis( std::uint64_t id, motion_sample sample )
{
    const auto old = current_chassis.find( id );
    sample.from = sample.pose;
    if( old != current_chassis.end() ) {
        const auto &prior = old->second;
        if( sample.stamp <= prior.stamp ) {
            return;
        }
        if( prior.z == sample.z && prior.pivot_x == sample.pivot_x && prior.pivot_y == sample.pivot_y &&
            sample.received - prior.received < std::chrono::milliseconds( 250 ) ) {
            sample.from = prior.at( id, sample.received );
        }
    } else if( current_chassis.size() >= vehicle_limit ) {
        // Map deltas can replace the visible set before its next pose baseline.
        for( auto it = current_chassis.begin(); it != current_chassis.end(); ) {
            if( !terrain.vehicles.count( it->first ) ) {
                it = current_chassis.erase( it );
            } else {
                ++it;
            }
        }
        if( current_chassis.size() >= vehicle_limit ) {
            return;
        }
    }
    current_chassis[id] = sample;
}

void peer_view::project_vehicles( std::vector<peer_pose> &display,
                                  std::chrono::steady_clock::time_point time )
{
    using namespace fp3d_realtime_2d_pose;
    visual_chassis.clear();
    for( const auto &[id, car] : terrain.vehicles ) {
        const auto found = current_chassis.find( id );
        const auto *now = found == current_chassis.end() ? nullptr : &found->second;
        const realtime::vehicle_pose base{ car->origin.x() + .5 + car->root_offset[0],
                                           car->origin.y() + .5 + car->root_offset[1], car->angle_degrees };
        // A driver can travel more than 16 tiles while a reliable map is
        // still in flight. Falling back to that map would move the entire
        // cabin backwards, then snap it forward on the next delta. Require
        // the same occupied chassis and a newer, authoritative transform.
        // Unversioned maps and unrelated vehicles keep the distance guard.
        const bool matches = now && now->z == car->origin.z() && now->pivot_x == car->pivot_x &&
                             now->pivot_y == car->pivot_y && now->stamp >= terrain.vehicle_tick;
        const bool fresh = matches &&
                           ( std::hypot( now->pose.x - base.x, now->pose.y - base.y ) <= 16 ||
                             ( terrain.vehicle_tick && now->stamp > terrain.vehicle_tick &&
                               std::any_of( players.begin(), players.end(), [&]( const peer_pose &rider ) {
            return rider.chassis == id && rider.z == now->z &&
                   rider.position_tick >= terrain.vehicle_tick;
        } ) ) );
        const auto &native = fresh ? now->pose : base;
        auto visual = native;
        if( fresh ) {
            visual = now->at( id, time );
        } else {
            const auto prev = terrain.previous_vehicles.find( id );
            if( prev != terrain.previous_vehicles.end() && prev->second->pivot_x == car->pivot_x &&
                prev->second->pivot_y == car->pivot_y ) {
                const auto &v = *prev->second;
                const auto age = std::chrono::duration<double>(
                                     time - terrain.vehicle_time ).count();
                visual = blend_chassis( { id, v.origin.z(), { v.origin.x() + .5 + v.root_offset[0],
                                          v.origin.y() + .5 + v.root_offset[1], v.angle_degrees } },
                                        { id, car->origin.z(), native }, age / .05 );
            }
        }
        visual_chassis.emplace( id, visual );
        for( size_t i = 0; i < display.size() && i < players.size(); ++i ) {
            if( players[i].chassis == id && players[i].z == car->origin.z() && display[i].id == players[i].id ) {
                const auto &p = players[i];
                // Match native vehicle movement: the driver is fixed to the controls,
                // while passengers may be walking between mounts.
                const bool driving = p.flags & peer_pose::driving;
                const auto offset = driving ? std::array<double, 2>{} : p.cabin_offset.value_or(
                                        std::array<double, 2>{} );
                const auto pos = driving || p.cabin_offset ?
                                 reproject_rider( { p.mount_x - car->pivot_x + offset[0],
                                                    p.mount_y - car->pivot_y + offset[1], p.z }, {}, visual ) :
                                 reproject_rider( { p.x, p.y, p.z }, native, visual );
                display[i].x = pos.x;
                display[i].y = pos.y;
            }
        }
    }
}

void write_vehicles( JsonOut &out, const visible_vehicles &previous, const visible_vehicles &cars,
                     bool full )
{
    if( full ? cars.empty() : cars == previous ) {
        return;
    }
    out.member( "vehicles" );
    out.start_array();
    if( !full ) {
        for( const auto &entry : previous ) {
            if( !cars.count( entry.first ) ) {
                out.start_array();
                out.write( entry.first );
                out.end_array();
            }
        }
    }
    for( const auto &[id, ptr] : cars ) {
        const auto old = full ? previous.end() : previous.find( id );
        if( old != previous.end() && old->second == ptr ) {
            continue;
        }
        const auto &v = *ptr;
        out.start_array();
        out.write( id );
        out.write( v.origin.x() );
        out.write( v.origin.y() );
        out.write( v.angle_degrees );
        out.write( v.pivot_x );
        out.write( v.pivot_y );
        out.write( v.velocity_vmi );
        out.write( v.steering_degrees );
        out.write( v.engine_running );
        out.write( v.root_offset[0] );
        out.write( v.root_offset[1] );
        out.write( v.continuous );
        if( old == previous.end() || !same_parts( *old->second, v ) ) {
            out.start_array();
            for( const auto &p : v.parts ) {
                out.start_array();
                out.write( p.index );
                out.write( p.mount_x );
                out.write( p.mount_y );
                out.write( p.native_position.x() - v.origin.x() );
                out.write( p.native_position.y() - v.origin.y() );
                out.write( p.id );
                out.write( p.variant );
                out.write( static_cast<int>( p.kind ) );
                out.write( state( p ) );
                out.write( std::clamp( static_cast<int>( std::round( p.health * 1000 ) ), 0, 1000 ) );
                out.end_array();
            }
            out.end_array();
        }
        out.end_array();
    }
    out.end_array();
}

bool read_vehicles( const JsonObject &obj, int level, const visible_map &cells, visible_vehicles &cars )
{
    std::set<std::uint64_t> changed;
    size_t count = 0;
    for( const JsonArray row : obj.get_array( "vehicles" ) ) {
        if( row.size() != 1 && row.size() != 12 && row.size() != 13 ) {
            return false;
        }
        const auto id = row[0].get_uint64();
        if( !id || !changed.insert( id ).second || changed.size() > 2 * vehicle_limit ) {
            return false;
        }
        if( row.size() == 1 ) {
            if( !cars.erase( id ) ) {
                return false;
            }
            continue;
        }
        auto car = std::make_shared<vehicle_view>();
        car->render_identity = id;
        car->realtime_entity_id = id;
        car->origin = tripoint_abs_ms( row.get_int( 1 ), row.get_int( 2 ), level );
        car->angle_degrees = row.get_float( 3 );
        car->pivot_x = row.get_int( 4 );
        car->pivot_y = row.get_int( 5 );
        car->velocity_vmi = row.get_int( 6 );
        car->steering_degrees = row.get_float( 7 );
        car->engine_running = row[8].get_bool();
        car->root_offset = { static_cast<float>( row.get_float( 9 ) ), static_cast<float>( row.get_float( 10 ) ) };
        car->continuous = row[11].get_bool();
        if( !bounded( car->origin.x(), 1e9 ) || !bounded( car->origin.y(), 1e9 ) ||
            !bounded( car->angle_degrees, 3600 ) || !bounded( car->steering_degrees, 3600 ) ||
            !bounded( car->pivot_x, 512 ) || !bounded( car->pivot_y, 512 ) ||
            !bounded( car->root_offset[0], 512 ) || !bounded( car->root_offset[1], 512 ) ||
            !bounded( car->velocity_vmi, 1000000 ) ) {
            return false;
        }
        if( row.size() == 12 ) {
            const auto old = cars.find( id );
            if( old == cars.end() ) {
                return false;
            }
            car->parts = old->second->parts;
            for( auto &p : car->parts ) {
                p.native_position += car->origin - old->second->origin;
            }
        } else {
            const auto parts = row.get_array( 12 );
            if( parts.size() == 0 || ( count += parts.size() ) > part_limit ) {
                return false;
            }
            int last = -1;
            for( const JsonArray data : parts ) {
                if( data.size() != 10 ) {
                    return false;
                }
                auto &p = car->parts.emplace_back();
                p.index = data.get_int( 0 );
                p.mount_x = data.get_int( 1 );
                p.mount_y = data.get_int( 2 );
                const int dx = data.get_int( 3 );
                const int dy = data.get_int( 4 );
                p.id = data.get_string( 5 );
                p.variant = data.get_string( 6 );
                const int kind = data.get_int( 7 );
                const int flags = data.get_int( 8 );
                const int hp = data.get_int( 9 );
                if( p.index <= last || p.index > 1000000 || !bounded( p.mount_x, 512 ) ||
                    !bounded( p.mount_y, 512 ) || !bounded( dx, 512 ) || !bounded( dy, 512 ) ||
                    p.id.size() > 256 || p.variant.size() > 256 || !vpart_id( p.id ).is_valid() ||
                    kind < 0 || kind > static_cast<int>( role::other ) ||
                    flags < 0 || flags > 15 || hp < 0 || hp > 1000 ) {
                    return false;
                }
                last = p.index;
                p.native_position = car->origin + point( dx, dy );
                p.looks_like = vpart_id( p.id )->looks_like;
                p.kind = static_cast<role>( kind );
                p.broken = flags & 1;
                p.open = flags & 2;
                p.enabled = flags & 4;
                p.glazed_door = flags & 8;
                p.health = hp / 1000.f;
            }
        }
        car->real_parts = car->parts.size();
        cars[id] = std::move( car );
    }
    count = 0;
    for( const auto &entry : cars ) {
        for( const auto &part : entry.second->parts ) {
            if( ++count > part_limit || !seen( cells, part.native_position, level ) ) {
                return false;
            }
        }
    }
    return cars.size() <= vehicle_limit;
}
} // namespace fp3d_multiplayer
