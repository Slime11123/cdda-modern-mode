#include "realtime_vehicle.h"
#include "realtime_vehicle_impact.h"
#include "realtime_monster_motion.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_menu_demo.h"
#endif
#include "realtime_collision.h"
#include "realtime_elevator.h"
#include "trap.h"
#include "realtime_regions.h"
#include "realtime_messages.h"
#include "realtime_saved_seat.h"
#include "activity_handlers.h"
#include "activity_actor_definitions.h"
#include "event_bus.h"
#include "overmap.h"
#include "overmapbuffer.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "avatar.h"
#include "clzones.h"
#include "game_constants.h"
#include "move_mode.h"
#include "craft_command.h"
#include "crafting.h"
#include "creature_tracker.h"
#include "damage.h"
#include "enums.h"
#include "field.h"
#include "flag.h"
#include "flexbuffer_json.h"
#include "game.h"
#include "inventory.h"
#include "item.h"
#include "item_location.h"
#include "json.h"
#include "level_cache.h"
#include "line.h"
#include "map.h"
#include "current_map.h"
#include "mapdata.h"
#include "messages.h"
#include "monster.h"
#include "npc.h"
#include "player_activity.h"
#include "realtime_session.h"
#include "requirements.h"
#include "sounds.h"
#include "translations.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vpart_position.h"

namespace realtime
{

namespace
{

constexpr double radians = 3.14159265358979323846 / 180.0;
constexpr double tiles_per_second_per_velocity = 0.0044704;
constexpr double vehicle_contact_reach = 1.5;
constexpr double brake_rate = 5000.0;

struct rotation {
    double c;
    double s;
};

struct chassis_tile {
    double x;
    double y;
    rotation heading;
};

struct mount_step {
    int part;
    tripoint_abs_ms previous;
    tripoint_abs_ms next;
    bool has_implement = false;
};

struct vehicle_obstacle {
    chassis_tile footprint;
    vehicle *owner;
    int part;
    int z;
    std::size_t contact_order;

    std::pair<int, double> search_key() const {
        return { z, footprint.x };
    }
};

struct vehicle_contact {
    tripoint_abs_ms tile;
    int part = -1;
    Creature *creature = nullptr;
    vehicle *other = nullptr;
    int target_part = -1;
};

rotation axes( double degrees )
{
    return { std::cos( degrees * radians ), std::sin( degrees * radians ) };
}

// SAT for a rotated part's one-tile square and an axis-aligned obstruction.
bool overlaps( double dx, double dy, rotation r, double half_width )
{
    const double diagonal = std::abs( r.c ) + std::abs( r.s );
    const double map_reach = half_width + 0.5 * diagonal;
    const double part_reach = 0.5 + half_width * diagonal;
    return std::abs( dx ) < map_reach && std::abs( dy ) < map_reach &&
           std::abs( dx * r.c + dy * r.s ) < part_reach &&
           std::abs( -dx * r.s + dy * r.c ) < part_reach;
}

chassis_tile part_footprint( const vehicle_pose &pose, const point_rel_ms &local, rotation r )
{
    return { pose.x + local.x() * r.c - local.y() * r.s,
             pose.y + local.x() * r.s + local.y() * r.c, r };
}

bool overlaps( const chassis_tile &a, const chassis_tile &b, double epsilon = 0.0 )
{
    const double dx = a.x - b.x;
    const double dy = a.y - b.y;
    if( std::abs( dx ) >= vehicle_contact_reach || std::abs( dy ) >= vehicle_contact_reach ) {
        return false;
    }
    const double dot = a.heading.c * b.heading.c + a.heading.s * b.heading.s;
    const double cross = a.heading.c * b.heading.s - a.heading.s * b.heading.c;
    const double reach = ( 1.0 + std::abs( dot ) + std::abs( cross ) ) * 0.5 - epsilon;
    return std::abs( dx * a.heading.c + dy * a.heading.s ) < reach &&
           std::abs( -dx * a.heading.s + dy * a.heading.c ) < reach &&
           std::abs( dx * b.heading.c + dy * b.heading.s ) < reach &&
           std::abs( -dx * b.heading.s + dy * b.heading.c ) < reach;
}

// A rounded save or a rotated hull can already clip a wall. Only permit
// sliding or separating along an existing contact, never entering a new one.
static double penetration( const chassis_tile &a, const chassis_tile &b )
{
    const double dx = a.x - b.x;
    const double dy = a.y - b.y;
    const double dot = a.heading.c * b.heading.c + a.heading.s * b.heading.s;
    const double cross = a.heading.c * b.heading.s - a.heading.s * b.heading.c;
    return ( 1.0 + std::abs( dot ) + std::abs( cross ) ) * 0.5 -
           std::max( { std::abs( dx * a.heading.c + dy * a.heading.s ),
                       std::abs( dy * a.heading.c - dx * a.heading.s ),
                       std::abs( dx * b.heading.c + dy * b.heading.s ),
                       std::abs( dy * b.heading.c - dx * b.heading.s ) } );
}

static bool blocks_step( const chassis_tile &before, const chassis_tile &after,
                         const chassis_tile &obstacle )
{
    const double depth = penetration( after, obstacle );
    return depth > 1e-8 && depth > penetration( before, obstacle ) + 1e-8;
}

const vehicle_obstacle *find_vehicle_contact( const chassis_tile &part, const chassis_tile &before, int z,
        const std::vector<vehicle_obstacle> &obstacles )
{
    const auto first = std::lower_bound( obstacles.begin(), obstacles.end(),
                                       std::pair{ z, part.x - vehicle_contact_reach },
    []( const vehicle_obstacle & obstacle, const std::pair<int, double> &key ) {
        return obstacle.search_key() < key;
    } );
    const vehicle_obstacle *hit = nullptr;
    const double right = part.x + vehicle_contact_reach;
    for( auto other = first; other != obstacles.end() && other->z == z &&
         other->footprint.x <= right; ++other ) {
        // The search order differs from the original vehicle/part traversal.
        if( ( !hit || other->contact_order < hit->contact_order ) &&
            blocks_step( before, part, other->footprint ) ) {
            hit = &*other;
        }
    }
    return hit;
}

tripoint_abs_ms projected_origin( const vehicle_pose &pose, int z )
{
    return tripoint_abs_ms( static_cast<int>( std::floor( pose.x ) ),
                           static_cast<int>( std::floor( pose.y ) ), z );
}

// A ramp changes a mount's layer once, when its center first enters the transition tile.
tripoint_abs_ms on_entering_tile( const map &here, const tripoint_abs_ms &previous,
                                 const point_abs_ms &xy, bool airborne = false )
{
    if( airborne || !here.supports_zlevels() || xy == previous.xy() ) {
        return tripoint_abs_ms( xy, previous.z() );
    }
    const tripoint_bub_ms entry = here.get_bub( tripoint_abs_ms( xy, previous.z() ) );
    const int up = here.has_flag( ter_furn_flag::TFLAG_RAMP_UP, entry ) ? 1 : 0;
    const int down = here.has_flag( ter_furn_flag::TFLAG_RAMP_DOWN, entry ) ? 1 : 0;
    return tripoint_abs_ms( xy, previous.z() + up - down );
}

std::optional<vehicle_contact> find_contact( map &here, const vehicle &veh, const vehicle_pose &previous_pose,
        const vehicle_pose &pose,
        const tripoint_abs_ms &origin, std::map<point_rel_ms, mount_step> &mounts,
        const std::set<const Creature *> &riders, const std::vector<vehicle_obstacle> &other_parts,
        std::vector<Creature *> &occupants )
{
    const rotation r = axes( pose.heading );
    if( !here.inbounds( here.get_bub( origin ) ) ) {
        return vehicle_contact{ origin };
    }
    const rotation previous_axes = axes( previous_pose.heading );
    const bool airborne = veh.is_flying_in_air();
    const bool afloat = !airborne && !veh.floating.empty() && veh.can_float( here );
    for( auto &entry : mounts ) {
        mount_step &mount = entry.second;
        const auto before = part_footprint( previous_pose, entry.first - veh.pivot_anchor[0], previous_axes );
        const chassis_tile part = part_footprint( pose, entry.first - veh.pivot_anchor[0], r );
        const double x = part.x;
        const double y = part.y;
        const int tile_x = static_cast<int>( std::floor( x ) );
        const int tile_y = static_cast<int>( std::floor( y ) );
        mount.next = on_entering_tile( here, mount.previous, point_abs_ms( tile_x, tile_y ), airborne );
        if( const vehicle_obstacle *other = find_vehicle_contact( part, before, mount.next.z(), other_parts ) ) {
            return vehicle_contact{ mount.next, mount.part, nullptr, other->owner, other->part };
        }
        for( int tx = tile_x - 1; tx <= tile_x + 1; ++tx ) {
            for( int ty = tile_y - 1; ty <= tile_y + 1; ++ty ) {
                const tripoint_abs_ms abs = tx == tile_x && ty == tile_y ? mount.next :
                                            on_entering_tile( here, mount.previous, point_abs_ms( tx, ty ), airborne );
                const tripoint_bub_ms tile = here.get_bub( abs );
                const bool hits_tile = overlaps( tx + 0.5 - x, ty + 0.5 - y, r, 0.5 );
                if( !here.inbounds( tile ) ) {
                    if( hits_tile ) {
                        return vehicle_contact{ abs };
                    }
                    continue;
                }
                if( hits_tile && blocks_step( before, part, { tx + 0.5, ty + 0.5, { 1, 0 } } ) ) {
                    const bool water = here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, tile );
                    if( here.impassable_ter_furn( tile ) || here.get_impassable_field_at( tile ) ) {
                        return vehicle_contact{ abs, mount.part };
                    }
                    if( airborne && !here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_NO_FLOOR, tile ) ) {
                        return vehicle_contact{ abs };
                    }
                    if( !airborne && ( ( !here.has_floor( tile ) && !( afloat && water ) ) ||
                        ( here.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, tile ) && !afloat ) ||
                        ( afloat && veh.wheelcache.empty() && !water &&
                          here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, here.get_bub( mount.previous ) ) ) ) ) {
                        return vehicle_contact{ abs };
                    }
                    const auto other = here.veh_at( tile );
                    if( other && &other->vehicle() != &veh &&
                        !supports_continuous_ground_motion( other->vehicle() ) ) {
                        return vehicle_contact{ abs, mount.part, nullptr, &other->vehicle(),
                                                static_cast<int>( other->part_index() ) };
                    }
                }
                get_creature_tracker().projected_occupants( abs, occupants );
                for( Creature *actor : occupants ) {
                    if( riders.count( actor ) ) {
                        continue;
                    }
                    const auto &offset = actor->realtime_tile_position();
                    if( overlaps( tx + offset[0] - x, ty + offset[1] - y, r, 0.30 ) ) {
                        return vehicle_contact{ abs, mount.part, actor };
                    }
                }
            }
        }
    }
    return std::nullopt;
}

struct cabin_offset {
    double forward = 0;
    double right = 0;
};

// Recover the passenger's position in the moving frame from the authoritative
// absolute position. It survives save/load without a second position record.
cabin_offset rider_offset( const vehicle &veh, int seat, const Character &rider )
{
    const auto pose = ground_vehicle_pose( veh );
    const rotation r = axes( pose.heading );
    const auto center = part_footprint( pose, veh.part( seat ).mount - veh.pivot_anchor[0], r );
    const auto &fraction = rider.realtime_tile_position();
    const double dx = rider.pos_abs().x() + fraction[0] - center.x;
    const double dy = rider.pos_abs().y() + fraction[1] - center.y;
    const cabin_offset result{ dx * r.c + dy * r.s, dy * r.c - dx * r.s };
    // Boarding occurs at the native tile boundary. The rider and the
    // rotated seat centre can still be a tile diagonal apart at that instant.
    // Preserve that offset through motion until the rider walks into the seat.
    if( dx * dx + dy * dy > 2.000001 ) {
        return {};
    }
    return result;
}

world_position rider_position( const vehicle &veh, int seat, const vehicle_pose &pose,
                               cabin_offset offset, int z )
{
    const auto r = axes( pose.heading );
    const auto center = part_footprint( pose, veh.part( seat ).mount - veh.pivot_anchor[0], r );
    const double x = center.x + offset.forward * r.c - offset.right * r.s;
    const double y = center.y + offset.forward * r.s + offset.right * r.c;
    return { x, y, z };
}

tripoint_abs_ms rider_tile( world_position position )
{
    return tripoint_abs_ms( static_cast<int>( std::floor( position.x ) ),
                            static_cast<int>( std::floor( position.y ) ), position.z );
}

void project_rider( map &here, vehicle &veh, int seat, Character &rider,
                    const vehicle_pose &pose, cabin_offset offset )
{
    const auto position = rider_position( veh, seat, pose, offset, veh.abs_part_pos( veh.part( seat ) ).z() );
    const auto tile = rider_tile( position );
    if( rider.pos_abs() != tile ) {
        rider.setpos( here, here.get_bub( tile ), false );
    }
    rider.set_realtime_tile_position( position.x - tile.x(), position.y - tile.y() );
}

bool project_parts( map &here, vehicle &veh, const vehicle_pose &pose, const tripoint_abs_ms &origin,
                    const std::map<point_rel_ms, mount_step> &mounts,
                    const std::vector<vehicle::implement_step> &path )
{
    const auto delta = origin - veh.pos_abs();
    std::map<character_id, cabin_offset> passengers;
    for( const int seat : veh.boarded_parts() ) {
        const Character *rider = veh.get_passenger( seat );
        if( rider && !rider->controlling_vehicle ) {
            passengers.emplace( rider->getID(), rider_offset( veh, seat, *rider ) );
        }
    }
    const rotation r = axes( pose.heading );
    const auto heading = units::from_degrees( pose.heading );
    bool changed = delta != tripoint_rel_ms::zero;
    bool split = false;
    for( int i = 0; i < veh.part_count(); ++i ) {
        vehicle_part &part = veh.part( i );
        if( part.removed ) {
            continue;
        }
        const auto mount = mounts.find( part.mount );
        if( mount != mounts.end() ) {
            part.precalc[1] = mount->second.previous - origin;
        } else {
            const chassis_tile footprint = part_footprint( pose, part.mount - veh.pivot_anchor[0], r );
            const point_abs_ms projected( static_cast<int>( std::floor( footprint.x ) ),
                                          static_cast<int>( std::floor( footprint.y ) ) );
            const auto next = veh.is_flying_in_air() ? tripoint_abs_ms( projected, origin.z() ) :
                              on_entering_tile( here, veh.abs_part_pos( part ), projected );
            part.precalc[1] = next - origin;
        }
        split |= !part.is_fake && part.precalc[1].z() != 0;
        changed |= part.precalc[0] != part.precalc[1];
    }
    if( changed ) {
        veh.pivot_anchor[1] = veh.pivot_anchor[0];
        veh.pivot_rotation[1] = heading;
        std::map<int, tripoint_abs_ms> rider_targets;
        for( const int seat : veh.boarded_parts() ) {
            const auto prior = passengers.find( veh.part( seat ).passenger_id );
            if( prior != passengers.end() ) {
                const int z = origin.z() + veh.part( seat ).precalc[1].z();
                rider_targets.emplace( seat, rider_tile( rider_position( veh, seat, pose, prior->second, z ) ) );
            }
        }
        if( !here.displace_vehicle( veh, delta, true, {}, true, rider_targets ) ) {
            return false;
        }
    }
    veh.pivot_rotation[0] = heading;
    veh.face.init( heading );
    if( !veh.skidding ) {
        veh.move.init( heading );
    }
    veh.turn_dir = heading;
    veh.is_on_ramp = split;
    veh.realtime_pose = pose;
    for( const int seat : veh.boarded_parts() ) {
        if( Character *rider = veh.get_passenger( seat ) ) {
            const auto prior = passengers.find( rider->getID() );
            project_rider( here, veh, seat, *rider, pose,
                           prior == passengers.end() ? cabin_offset{} : prior->second );
        }
    }
    // displace_vehicle moves animals when the projected tile changes. Between
    // crossings their actual position still follows the centre of the yoke.
    static const efftype_id harnessed( "harnessed" );
    for( int index : veh.engines ) {
        const auto &part = veh.part( index );
        if( !part.removed && part.info().has_flag( "ANIMAL_CTRL" ) ) {
            monster *animal = veh.get_monster( here, index );
            if( animal && animal->has_effect( harnessed ) ) {
                const auto center = mount_position( veh, index );
                const auto site = animal->pos_abs();
                animal->set_realtime_tile_position( center.x - site.x(), center.y - site.y() );
            }
        }
    }
    if( changed || !path.empty() ) {
        veh.on_move( here, &path );
    }
    return true;
}

void resolve_contact( map &here, vehicle &veh, const vehicle_contact &contact )
{
    cancel_cruise( veh );
    if( contact.other ) {
        cancel_cruise( *contact.other );
    }
    const int before = veh.velocity;
    if( contact.part < 0 || std::abs( before ) < 100 ) {
        veh.velocity = 0;
        veh.skidding = false;
        veh.move = veh.face;
        return;
    }
    float impulse = 0.0f;
    if( vehicle *other = contact.other ) {
        veh_collision collision;
        collision.type = veh_coll_veh;
        collision.part = contact.part;
        collision.target = other;
        collision.target_part = contact.target_part;
        vehicle_pose other_pose = ground_vehicle_pose( *other );
        impulse = here.vehicle_vehicle_collision( veh, *other, { collision }, true );
        other_pose.speed = other->velocity;
        other->realtime_pose = other_pose;
        other->skidding = other->velocity != 0;
        if( other->velocity < 0 ) {
            // Native collision returns the actual travel vector. The signed
            // speed applies the reverse direction when the chassis is stepped.
            other->move.init( other->move.dir() + 180_degrees );
        }
        if( !other->skidding ) {
            other->move = other->face;
        }
        veh.velocity = 0;
        if( impulse > 0.0f ) {
            const int volume = std::min<int>( 100, std::sqrt( impulse ) );
            sounds::sound( here.get_bub( contact.tile ), volume, sounds::sound_t::combat,
                           _( "crash!" ), false, "smash_success", "hit_vehicle" );
        }
    } else {
        const veh_collision hit = veh.part_collision( here, contact.part, contact.tile,
                                  false, false, std::optional<Creature *>{ contact.creature } );
        impulse = hit.imp;
        if( hit.imp > 0 ) {
            const int part = veh.get_non_fake_part( hit.part );
            if( part >= 0 ) {
                const point_rel_ms mount = veh.part( part ).mount;
                static const damage_type_id bash( "bash" );
                const int damage = impact_damage( hit.imp );
                const int shock = impact_shock( damage );
                veh.damage( here, part, damage, bash );
                veh.damage_all( here, shock / 2, shock, bash, mount );
            }
        }
        const auto tile = here.get_bub( contact.tile );
        const bool blocked = contact.creature ?
                             ( !contact.creature->is_dead_state() && contact.creature->pos_abs() == contact.tile ) :
                             ( here.impassable_ter_furn( tile ) || here.get_impassable_field_at( tile ) );
        if( blocked || ( before > 0 ) != ( veh.velocity > 0 ) ) {
            veh.velocity = 0;
        }
    }
    if( impulse > 0.0f ) {
        const auto heading = veh.face.dir() + ( before < 0 ? 180_degrees : 0_degrees );
        here.shake_vehicle( veh, before, heading, true );
    }
    veh.move = veh.face;
    veh.turn_dir = veh.face.dir();
    veh.skidding = false;
}

} // namespace

static bool has_propulsion_support( map &here, const vehicle &veh )
{
    if( veh.is_flying_in_air() ) {
        return veh.is_rotorcraft( here );
    }
    return veh.is_watercraft() ? veh.can_float( here ) : veh.valid_wheel_config( here );
}

bool supports_continuous_ground_motion( const vehicle &veh )
{
    return !veh.is_falling && ( veh.is_flying_in_air() || !veh.is_in_water( true ) ||
                                !veh.floating.empty() );
}

std::set<tripoint_abs_ms> elevator_footprint( const vehicle &veh )
{
    std::set<tripoint_abs_ms> result;
    const auto pose = ground_vehicle_pose( veh );
    const auto r = axes( pose.heading );
    for( const vpart_reference &part : veh.get_all_parts() ) {
        const auto center = part_footprint( pose, part.part().mount - veh.pivot_anchor[0], r );
        const int x = static_cast<int>( std::floor( center.x ) );
        const int y = static_cast<int>( std::floor( center.y ) );
        // Ignore mere edge contact, including roundoff at exact quarter turns.
        for( int tx = x - 1; tx <= x + 1; ++tx ) {
            for( int ty = y - 1; ty <= y + 1; ++ty ) {
                if( overlaps( tx + 0.5 - center.x, ty + 0.5 - center.y, r, 0.5 - 1e-8 ) ) {
                    result.emplace( tx, ty, part.pos_abs().z() );
                }
            }
        }
    }
    return result;
}

bool move_elevator_vehicle( map &here, vehicle &veh, const tripoint_abs_ms &anchor, int turns )
{
    if( !here.inbounds( anchor ) || !vehicle_stationary_for_work( veh ) ||
        veh.is_towing() || veh.is_towed() || veh.is_appliance() ) {
        return false;
    }
    auto pose = ground_vehicle_pose( veh );
    const auto offset = rotate_elevator_offset( { pose.x - veh.pos_abs().x(),
                        pose.y - veh.pos_abs().y() }, turns );
    pose.x = anchor.x() + offset[0];
    pose.y = anchor.y() + offset[1];
    pose.heading = std::remainder( pose.heading + 90.0 * turns, 360.0 );
    const auto r = axes( pose.heading );
    std::map<point_rel_ms, mount_step> mounts;
    // Every mount changes level together. Never apply ramp transition rules here.
    for( int i = 0; i < veh.part_count(); ++i ) {
        const auto &part = veh.part( i );
        if( part.removed || mounts.count( part.mount ) ) {
            continue;
        }
        const auto center = part_footprint( pose, part.mount - veh.pivot_anchor[0], r );
        const tripoint_abs_ms tile( static_cast<int>( std::floor( center.x ) ),
                                    static_cast<int>( std::floor( center.y ) ), anchor.z() );
        mounts.emplace( part.mount, mount_step{ i, tile, tile } );
    }
    return project_parts( here, veh, pose, anchor, mounts, {} );
}

void reconcile_loaded_pose( vehicle &veh )
{
    if( !veh.realtime_pose ) {
        return;
    }
    const auto anchor = veh.pos_abs();
    auto &pose = *veh.realtime_pose;
    if( std::floor( pose.x ) == anchor.x() && std::floor( pose.y ) == anchor.y() ) {
        return;
    }
    // Before high-precision saves an axis could round up at the tile edge.
    // Only repair that exact boundary. A relocated vehicle has a new anchor.
    const auto repair_axis = []( double &axis, int tile ) {
        if( axis == static_cast<double>( tile ) + 1.0 ) {
            axis -= 0.00000025;
        }
        return std::floor( axis ) == tile;
    };
    if( !repair_axis( pose.x, anchor.x() ) || !repair_axis( pose.y, anchor.y() ) ) {
        veh.realtime_pose.reset();
    }
    veh.precalc_mounts( 0, veh.face.dir(), veh.pivot_anchor[0] );
    veh.update_active_fakes();
    veh.get_points( true );
}

vehicle_pose ground_vehicle_pose( const vehicle &veh )
{
    const auto pos = veh.pos_abs();
    if( veh.realtime_pose && std::floor( veh.realtime_pose->x ) == pos.x() &&
        std::floor( veh.realtime_pose->y ) == pos.y() ) {
        return *veh.realtime_pose;
    }
    return { pos.x() + 0.5, pos.y() + 0.5, to_degrees( veh.face.dir() ),
             static_cast<double>( veh.velocity ) };
}

region_bounds vehicle_interest_offsets( const vehicle &veh, const vehicle_pose &pose )
{
    // Rotate the cached mount rectangle, including half a tile on each edge.
    // This is a conservative interest query, not a replacement for part collision.
    const auto box = veh.cached_mount_bounds();
    const auto low = box.p1 - veh.pivot_anchor[0];
    const auto high = box.p2 - veh.pivot_anchor[0];
    const double cx = ( low.x() + high.x() ) * 0.5;
    const double cy = ( low.y() + high.y() ) * 0.5;
    const double hx = ( high.x() - low.x() + 1 ) * 0.5;
    const double hy = ( high.y() - low.y() + 1 ) * 0.5;
    const auto r = axes( pose.heading );
    const double x = cx * r.c - cy * r.s;
    const double y = cx * r.s + cy * r.c;
    const double dx = hx * std::abs( r.c ) + hy * std::abs( r.s );
    const double dy = hx * std::abs( r.s ) + hy * std::abs( r.c );
    int low_z = 0;
    int high_z = 0;
    if( veh.is_on_ramp ) {
        for( const vpart_reference &part : veh.get_all_parts() ) {
            const int z = part.pos_abs().z() - veh.pos_abs().z();
            low_z = std::min( low_z, z );
            high_z = std::max( high_z, z );
        }
    }
    return { { x - dx, y - dy, low_z }, { x + dx, y + dy, high_z } };
}

tripoint_rel_ms project_ground_mount( const vehicle_pose &pose, const point_rel_ms &local )
{
    const chassis_tile part = part_footprint( pose, local, axes( pose.heading ) );
    return tripoint_rel_ms( static_cast<int>( std::floor( part.x ) - std::floor( pose.x ) ),
                            static_cast<int>( std::floor( part.y ) - std::floor( pose.y ) ), 0 );
}

tripoint_bub_ms vehicle_work_site( const map &here, const vehicle &veh, const point_rel_ms &mount )
{
    const auto parts = veh.parts_at_relative( mount, true );
    if( !parts.empty() ) {
        return veh.bub_part_pos( here, parts.front() );
    }
    if( veh.realtime_pose && supports_continuous_ground_motion( veh ) ) {
        return veh.pos_bub( here ) + project_ground_mount( ground_vehicle_pose( veh ),
                mount - veh.pivot_anchor[0] );
    }
    return veh.pos_bub( here ) + veh.coord_translate( mount );
}

static const Creature *footprint_blocker( const chassis_tile &target, int z,
        const Creature *departing = nullptr )
{
    constexpr double body = 0.30 - 1e-7;
    const double reach = body + 0.5 * ( std::abs( target.heading.c ) + std::abs( target.heading.s ) );
    std::vector<Creature *> occupants;
    for( int y = static_cast<int>( std::floor( target.y - reach ) ); y <= target.y + reach; ++y ) {
        for( int x = static_cast<int>( std::floor( target.x - reach ) ); x <= target.x + reach; ++x ) {
            get_creature_tracker().projected_occupants( tripoint_abs_ms( x, y, z ), occupants );
            for( const Creature *who : occupants ) {
                if( who == departing ) {
                    continue;
                }
                const auto &offset = who->realtime_tile_position();
                if( overlaps( x + offset[0] - target.x, y + offset[1] - target.y, target.heading, body ) ) {
                    return who;
                }
            }
        }
    }
    return nullptr;
}

static chassis_tile work_footprint( const vehicle &veh, const point_rel_ms &mount,
                                    const tripoint_abs_ms &site )
{
    if( veh.realtime_pose && supports_continuous_ground_motion( veh ) ) {
        const auto pose = ground_vehicle_pose( veh );
        return part_footprint( pose, mount - veh.pivot_anchor[0], axes( pose.heading ) );
    }
    return { site.x() + 0.5, site.y() + 0.5, { 1.0, 0.0 } };
}

const Creature *mount_blocker( const vehicle &veh, int part_index )
{
    const auto &part = veh.part( part_index );
    const auto site = veh.abs_part_pos( part );
    return footprint_blocker( work_footprint( veh, part.mount, site ), site.z() );
}

static installation_space inspect_mount_space( map &here, const vehicle *host,
        const chassis_tile &target, const tripoint_bub_ms &site, const vehicle *replaced )
{
    if( !here.inbounds( site ) || here.impassable_ter_furn( site ) || here.partial_con_at( site ) ) {
        return { true, false };
    }
    // Only the vehicle being merged may vacate this location during commit.
    const auto existing = here.veh_at( site );
    if( existing && &existing->vehicle() != host && &existing->vehicle() != replaced ) {
        return { true, false };
    }
    const auto pos = here.get_abs( site );
    // At 45 degrees the furthest corner lies less than 0.71 tiles from
    // the centre. Roundoff at an exactly touching face is not a collision.
    constexpr double epsilon = 1e-7;
    const double radius = ( std::abs( target.heading.c ) + std::abs( target.heading.s ) ) * 0.5;
    installation_space result;
    result.occupied = footprint_blocker( target, pos.z() ) != nullptr;
    for( const auto &tile : here.points_in_radius( site, 2, 0 ) ) {
        const auto p = here.get_abs( tile );
        const double dx = p.x() + 0.5 - target.x;
        const double dy = p.y() + 0.5 - target.y;
        if( overlaps( dx, dy, target.heading, 0.5 - epsilon ) ) {
            if( !here.inbounds( tile ) || here.impassable_ter_furn( tile ) ||
                here.get_impassable_field_at( tile ) || here.partial_con_at( tile ) ) {
                return { true, false };
            }
            const auto other = here.veh_at( tile );
            if( other && &other->vehicle() != host && &other->vehicle() != replaced &&
                !other->vehicle().realtime_pose ) {
                return { true, false };
            }
        }
    }
    // Another rotated part can intrude without its centre entering any of
    // the tiles covered by the new part. Reject distant chassis by bounds.
    for( const vehicle *other : here.get_cache_ref( pos.z() ).vehicle_list ) {
        if( other == host || other == replaced || !other->realtime_pose ) {
            continue;
        }
        const auto pose = ground_vehicle_pose( *other );
        const auto bounds = vehicle_interest_offsets( *other, pose );
        if( target.x + radius <= pose.x + bounds.min.x + epsilon ||
            target.x - radius >= pose.x + bounds.max.x - epsilon ||
            target.y + radius <= pose.y + bounds.min.y + epsilon ||
            target.y - radius >= pose.y + bounds.max.y - epsilon ) {
            continue;
        }
        const auto r = axes( pose.heading );
        for( const vpart_reference &part : other->get_all_parts() ) {
            if( !part.part().removed && !part.part().is_fake && part.pos_abs().z() == pos.z() &&
                overlaps( target, part_footprint( pose, part.part().mount - other->pivot_anchor[0], r ) ) ) {
                return { true, false };
            }
        }
    }
    return result;
}

bool furniture_destination_clear( map &here, const tripoint_bub_ms &site )
{
    if( !here.inbounds( site ) || here.has_furn( site ) || !here.has_floor_or_water( site ) ||
        !here.tr_at( site ).is_null() ) {
        return false;
    }
    const auto pos = here.get_abs( site );
    const chassis_tile target{ pos.x() + 0.5, pos.y() + 0.5, { 1.0, 0.0 } };
    // No exemption for the unloading vehicle. Its edge may cross the tile.
    const auto space = inspect_mount_space( here, nullptr, target, site, nullptr );
    return !space.blocked && !space.occupied;
}

bool animal_destination_clear( map &here, const tripoint_bub_ms &site )
{
    if( !here.inbounds( site ) || !here.passable( site ) || !here.has_floor_or_water( site ) ) {
        return false;
    }
    const auto pos = here.get_abs( site );
    const world_position center{ pos.x() + 0.5, pos.y() + 0.5, pos.z() };
    std::vector<Creature *> occupants;
    for( const auto &tile : here.points_in_radius( site, 1, 0 ) ) {
        const auto p = here.get_abs( tile );
        get_creature_tracker().projected_occupants( p, occupants );
        for( const Creature *who : occupants ) {
            const auto &offset = who->realtime_tile_position();
            if( actors_overlap( center, { p.x() + offset[0], p.y() + offset[1], p.z() } ) ) {
                return false;
            }
        }
    }
    // An open stall is a legal destination. A rotated wall can reach into
    // the target square even when its indexed tile is next door.
    for( vehicle *car : here.get_cache_ref( pos.z() ).vehicle_list ) {
        if( !car->realtime_pose ) {
            continue;
        }
        const auto pose = ground_vehicle_pose( *car );
        const auto bounds = vehicle_interest_offsets( *car, pose );
        if( center.x + 0.30 <= pose.x + bounds.min.x || center.x - 0.30 >= pose.x + bounds.max.x ||
            center.y + 0.30 <= pose.y + bounds.min.y || center.y - 0.30 >= pose.y + bounds.max.y ) {
            continue;
        }
        const auto r = axes( pose.heading );
        for( const auto &vp : car->get_all_parts() ) {
            if( vp.part().removed || vp.part().is_fake || vp.pos_abs().z() != pos.z() ) {
                continue;
            }
            const auto body = part_footprint( pose, vp.part().mount - car->pivot_anchor[0], r );
            if( overlaps( center.x - body.x, center.y - body.y, r, 0.30 ) &&
                vpart_position( *car, vp.part_index() ).obstacle_at_part() ) {
                return false;
            }
        }
    }
    return true;
}

bool harness_space_clear( const vehicle &car, int index, const Creature &animal )
{
    const auto &part = car.part( index );
    const auto site = car.abs_part_pos( part );
    return !footprint_blocker( work_footprint( car, part.mount, site ), site.z(), &animal );
}

installation_space inspect_installation_space( map &here, const vehicle &veh,
        const point_rel_ms &mount, const tripoint_bub_ms &site, const vehicle *replaced )
{
    return inspect_mount_space( here, &veh, work_footprint( veh, mount, here.get_abs( site ) ),
                                site, replaced );
}

bool unrack_space_clear( map &here, const vehicle &host, const vehicle_pose &detached,
                         const tripoint_bub_ms &pivot, const std::vector<int> &carried )
{
    if( carried.empty() ) {
        return false;
    }
    const std::unordered_set<int> moving( carried.begin(), carried.end() );
    std::unordered_set<tripoint_abs_ms> occupied;
    std::vector<chassis_tile> stationary;
    std::unordered_set<point_rel_ms> checked;
    for( const auto &vp : host.get_all_parts() ) {
        if( !vp.part().removed && !moving.count( vp.part_index() ) && vp.pos_abs().z() == pivot.z() &&
            checked.insert( vp.part().mount ).second ) {
            occupied.insert( vp.pos_abs() );
            stationary.push_back( work_footprint( host, vp.part().mount, vp.pos_abs() ) );
        }
    }
    checked.clear();
    const auto r = axes( detached.heading );
    for( int index : carried ) {
        if( index < 0 || index >= host.part_count() || host.part( index ).carried_stack.empty() ) {
            return false;
        }
        const auto &saved = host.part( index ).carried_stack.top();
        if( saved.realtime_vehicle_id != host.part( carried.front() ).carried_stack.top().realtime_vehicle_id ) {
            return false;
        }
        const auto mount = saved.mount.xy();
        if( !checked.insert( mount ).second ) {
            continue;
        }
        const auto pos = pivot + project_ground_mount( detached, mount );
        const auto target = part_footprint( detached, mount, r );
        const auto space = inspect_mount_space( here, &host, target, pos, nullptr );
        if( space.blocked || space.occupied || occupied.count( here.get_abs( pos ) ) ||
            std::any_of( stationary.begin(), stationary.end(), [&]( const chassis_tile &other ) {
            return overlaps( target, other, 1e-7 );
        } ) ) {
            return false;
        }
    }
    return true;
}

static bool valid_work_mount( const point_rel_ms &mount )
{
    return mount.x() >= -MAPSIZE_X && mount.x() <= MAPSIZE_X &&
           mount.y() >= -MAPSIZE_Y && mount.y() <= MAPSIZE_Y;
}

static bool assign_part_identity( vehicle &veh, vehicle_part &part, bool duplicate )
{
    if( !part.realtime_part_id || duplicate ) {
        if( veh.realtime_last_part >= static_cast<std::uint64_t>( std::numeric_limits<std::int64_t>::max() ) ) {
            return false;
        }
        part.realtime_part_id = ++veh.realtime_last_part;
    }
    return true;
}

bool ensure_part_identity( vehicle &veh, int index )
{
    if( index < 0 || index >= veh.part_count() ) {
        return false;
    }
    vehicle_part &part = veh.part( index );
    if( part.removed || part.is_fake ) {
        return false;
    }
    // Power-grid merges can bring in part numbers issued by another chassis.
    bool duplicate = false;
    for( int i = 0; i < veh.part_count(); ++i ) {
        const auto id = veh.part( i ).realtime_part_id;
        veh.realtime_last_part = std::max( veh.realtime_last_part, id );
        duplicate |= i != index && id == part.realtime_part_id;
    }
    return assign_part_identity( veh, part, duplicate );
}

bool ensure_part_identities( vehicle &veh, const std::vector<int> &indices )
{
    if( indices.size() <= 1 ) {
        return indices.empty() || ensure_part_identity( veh, indices.front() );
    }
    // A merged grid may still contain another part with the same ID outside
    // the requested group. Only renumber the requested parts.
    std::unordered_map<std::uint64_t, int> counts;
    for( const int index : indices ) {
        if( index < 0 || index >= veh.part_count() || veh.part( index ).removed ||
            veh.part( index ).is_fake ) {
            return false;
        }
        const auto id = veh.part( index ).realtime_part_id;
        if( id ) {
            counts.emplace( id, 0 );
        }
    }
    for( int i = 0; i < veh.part_count(); ++i ) {
        const auto id = veh.part( i ).realtime_part_id;
        veh.realtime_last_part = std::max( veh.realtime_last_part, id );
        if( const auto found = counts.find( id ); found != counts.end() ) {
            ++found->second;
        }
    }
    for( const int index : indices ) {
        vehicle_part &part = veh.part( index );
        const auto found = counts.find( part.realtime_part_id );
        const bool duplicate = found != counts.end() && found->second > 1;
        if( !assign_part_identity( veh, part, duplicate ) ) {
            return false;
        }
        if( duplicate ) {
            --found->second;
        }
    }
    return true;
}

bool vehicle_stationary_for_work( const vehicle &veh )
{
    return !vehicle_in_motion( veh ) && veh.vertical_velocity == 0 && !veh.is_falling &&
           !veh.is_flying_in_air();
}

// Keep the native source in slot zero. A second location binds the actual
// contents of a jug, including its stable item ID when the activity is saved.
static item *refill_material( const vehicle_part &part, player_activity &work )
{
    if( work.targets.empty() || !work.targets.front() ) {
        return nullptr;
    }
    item &source = *work.targets.front();
    if( &source == &part.get_base() ) {
        return nullptr;
    }
    if( !part.is_tank() ) {
        return &source;
    }
    return source.is_watertight_container() && source.num_item_stacks() == 1 ?
           &source.only_item() : nullptr;
}

static int tank_refill_limit( const vehicle_part &tank, const item &liquid )
{
    if( !tank.is_available() || !liquid.made_of( phase_id::LIQUID ) || !tank.can_reload( liquid ) ) {
        return 0;
    }
    return std::min( liquid.charges, tank.get_base().get_remaining_capacity_for_liquid( liquid, true ) );
}

// Older live jobs stored six strings, plus source type and quantity for
// refills. Extend their existing record on the first successful revalidation.
static bool check_work_pose( const vehicle &veh, player_activity &work, size_t offset )
{
    const auto pose = ground_vehicle_pose( veh );
    const double heading = pose.heading - 360.0 * std::floor( pose.heading / 360.0 );
    const std::array<std::string, 3> position{ std::to_string( pose.x ), std::to_string( pose.y ),
                                              std::to_string( heading ) };
    if( work.str_values.size() == offset ) {
        work.str_values.insert( work.str_values.end(), position.begin(), position.end() );
        return true;
    }
    return std::equal( position.begin(), position.end(), work.str_values.begin() + offset );
}

// Preserve the native activity format. The first two strings are the part type
// and cosmetic variant. Additional fields identify the chassis and anchor part.
bool bind_vehicle_work( avatar &who, map &here, vehicle &veh, player_activity &work )
{
    if( work.id() != activity_id( "ACT_VEHICLE" ) || work.values.size() != ( work.index == 'i' ? 8u : 7u ) ||
        work.str_values.empty() || !veh.realtime_entity_id || !vehicle_stationary_for_work( veh ) ||
        work.values[6] < 0 || work.values[6] >= veh.part_count() ) {
        return false;
    }
    if( work.index == 'i' ) {
        const point_rel_ms mount( work.values[4], work.values[5] );
        if( !valid_work_mount( mount ) ) {
            return false;
        }
        // Native installation defaults to part zero. On an existing mount
        // bind the frame that actually supports the new part instead.
        for( const int candidate : veh.parts_at_relative( mount, true ) ) {
            const vehicle_part &base = veh.part( candidate );
            if( !base.removed && !base.is_fake && base.info().location == "structure" ) {
                work.values[6] = candidate;
                break;
            }
        }
        work.coords = { here.get_abs( vehicle_work_site( here, veh, mount ) ) };
    }
    vehicle_part &part = veh.part( work.values[6] );
    if( part.removed || part.is_fake || ( work.index != 'i' && part.info().id.str() != work.str_values[0] ) ) {
        return false;
    }
    if( !ensure_part_identity( veh, work.values[6] ) ) {
        return false;
    }
    const auto anchor = veh.abs_part_pos( part );
    work.values[0] = anchor.x();
    work.values[1] = anchor.y();
    work.placement = anchor;
    work.str_values.resize( 2 );
    work.str_values.push_back( std::to_string( veh.realtime_entity_id ) );
    work.str_values.push_back( std::to_string( part.realtime_part_id ) );
    work.str_values.push_back( std::to_string( part.damage() ) );
    // The native menu handles theft/permission. Don't carry its decision over
    // to a new owner if the vehicle changes hands before completion.
    work.str_values.push_back( veh.get_owner().str() );
    if( work.index == 'f' ) {
        const item *material = refill_material( part, work );
        if( work.targets.size() != 1 || !material ) {
            return false;
        }
        work.str_values.push_back( material->typeId().str() );
        work.str_values.push_back( std::to_string( material->charges ) );
        if( part.is_tank() ) {
            // ACT_VEHICLE uses values[6] for the part. Its saved position
            // field is free for the quantity chosen after binding the tank.
            work.position = tank_refill_limit( part, *material );
            if( work.position <= 0 ) {
                return false;
            }
        }
    }
    return validate_vehicle_work( who, here, work );
}

void rack_work::bind( vehicle &host, vehicle *load, const std::vector<int> &racks,
                      const std::vector<int> &carried )
{
    *this = rack_work{};
    if( !host.realtime_entity_id || racks.empty() || ( load && !load->realtime_entity_id ) ||
        ( !load && carried.empty() ) ) {
        return;
    }
    if( !ensure_part_identities( host, racks ) ) {
        return;
    }
    for( int index : racks ) {
        rack_ids.push_back( host.part( index ).realtime_part_id );
    }
    host_tile = host.abs_part_pos( host.part( racks.front() ) );
    host_owner = host.get_owner().str();
    const auto base = ground_vehicle_pose( host );
    poses = { base.x, base.y, base.heading };
    if( load ) {
        std::vector<int> parts;
        for( const vpart_reference &vp : load->get_all_parts() ) {
            if( !vp.part().removed && !vp.part().is_fake ) {
                parts.push_back( vp.part_index() );
            }
        }
        if( parts.empty() || !ensure_part_identities( *load, parts ) ) {
            return;
        }
        load_tile = load->abs_part_pos( parts.front() );
        for( const int index : parts ) {
            part_ids.push_back( load->part( index ).realtime_part_id );
        }
        const auto pose = ground_vehicle_pose( *load );
        poses.insert( poses.end(), { pose.x, pose.y, pose.heading } );
        load_id = load->realtime_entity_id;
        load_owner = load->get_owner().str();
        load_name = load->name;
    } else {
        if( !ensure_part_identities( host, carried ) ) {
            return;
        }
        for( int index : carried ) {
            if( host.part( index ).carried_stack.empty() ) {
                return;
            }
            part_ids.push_back( host.part( index ).realtime_part_id );
        }
        load_tile = host.abs_part_pos( host.part( carried.front() ) );
        load_name = host.part( carried.front() ).carried_stack.top().veh_name;
    }
    host_id = host.realtime_entity_id;
}

bool rack_work::process( Character &who, map &here, bool loading, bool commit ) const
{
    if( !host_id || loading != ( load_id != 0 ) || poses.size() != ( loading ? 6u : 3u ) ||
        rack_ids.empty() || part_ids.empty() || who.is_mounted() || who.is_underwater() ||
        who.posz() != host_tile.z() || !here.inbounds( host_tile ) || !here.inbounds( load_tile ) ) {
        return false;
    }
    const auto stationary = [&]( const vehicle &v, size_t start ) {
        const auto pose = ground_vehicle_pose( v );
        return vehicle_stationary_for_work( v ) &&
               std::abs( pose.x - poses[start] ) < 1e-6 && std::abs( pose.y - poses[start + 1] ) < 1e-6 &&
               std::abs( std::remainder( pose.heading - poses[start + 2], 360.0 ) ) < 1e-6;
    };
    const auto parent = here.veh_at( host_tile );
    const auto child = here.veh_at( load_tile );
    if( !parent || !child ) {
        return false;
    }
    vehicle &host = parent->vehicle();
    vehicle &load = child->vehicle();
    if( host.realtime_entity_id != host_id || host.get_owner().str() != host_owner ||
        !stationary( host, 0 ) || ( !loading && &host != &load ) ||
        ( loading && ( &host == &load || load.realtime_entity_id != load_id ||
                       load.get_owner().str() != load_owner || load.name != load_name ||
                       !stationary( load, 3 ) || !load.get_riders( true ).empty() ) ) ) {
        return false;
    }
    std::set<std::uint64_t> pending_racks( rack_ids.begin(), rack_ids.end() );
    std::set<std::uint64_t> pending_parts( part_ids.begin(), part_ids.end() );
    if( pending_racks.count( 0 ) || pending_parts.count( 0 ) ||
        pending_racks.size() != rack_ids.size() || pending_parts.size() != part_ids.size() ) {
        return false;
    }
    std::vector<int> racks;
    bool reachable = false;
    for( const vpart_reference &vp : host.get_any_parts( "BIKE_RACK_VEH" ) ) {
        const auto &part = vp.part();
        if( part.removed || part.is_fake || !pending_racks.erase( part.realtime_part_id ) ) {
            continue;
        }
        if( ( loading && part.is_broken() ) || part.has_flag( vp_flag::carrying_flag ) == loading ) {
            return false;
        }
        reachable |= square_dist( who.pos_abs(), vp.pos_abs() ) <= 1;
        racks.push_back( vp.part_index() );
    }
    if( !reachable || !pending_racks.empty() ) {
        return false;
    }
    std::vector<int> parts;
    bool pivot = false;
    for( const vpart_reference &vp : load.get_all_parts() ) {
        const auto &part = vp.part();
        if( part.removed || part.is_fake ) {
            continue;
        }
        if( !pending_parts.erase( part.realtime_part_id ) ) {
            if( loading ) {
                return false;
            }
            continue;
        }
        if( part.has_flag( vp_flag::passenger_flag ) || ( !loading &&
                ( part.carried_stack.empty() || part.carried_stack.top().veh_name != load_name ) ) ) {
            return false;
        }
        if( !loading && part.carried_stack.top().mount == tripoint_rel_ms::zero ) {
            pivot = true;
        }
        if( part.info().location == "structure" && mount_blocker( load, vp.part_index() ) ) {
            return false;
        }
        parts.push_back( vp.part_index() );
    }
    if( !pending_parts.empty() || ( !loading && !pivot ) ) {
        return false;
    }
    if( !commit ) {
        return true;
    }
    const auto same = []( const std::vector<int> &a, const std::vector<int> &b ) {
        return std::is_permutation( a.begin(), a.end(), b.begin(), b.end() );
    };
    if( loading ) {
        for( const auto &vp : host.get_any_parts( "BIKE_RACK_VEH" ) ) {
            for( const auto &existing : host.find_vehicles_to_unrack( vp.part_index(), false ) ) {
                if( existing.name == load_name ) {
                    return false;
                }
            }
        }
        for( const auto &candidate : host.find_vehicles_to_rack( &here, racks.front() ) ) {
            if( candidate.veh == &load && same( candidate.racks, racks ) ) {
                return host.merge_rackable_vehicle( &here, &load, candidate.racks );
            }
        }
    } else {
        for( const auto &candidate : host.find_vehicles_to_unrack( racks.front(), false ) ) {
            if( candidate.name == load_name && same( candidate.racks, racks ) &&
                same( candidate.parts, parts ) ) {
                return host.remove_carried_vehicle( here, candidate.parts, candidate.racks, true );
            }
        }
    }
    return false;
}

void rack_work::serialize( JsonOut &out ) const
{
    out.start_object();
    out.member( "host_tile", host_tile );
    out.member( "load_tile", load_tile );
    out.member( "host_id", host_id );
    out.member( "load_id", load_id );
    out.member( "host_owner", host_owner );
    out.member( "load_owner", load_owner );
    out.member( "load_name", load_name );
    out.member( "poses", poses );
    out.member( "rack_ids", rack_ids );
    out.member( "part_ids", part_ids );
    out.end_object();
}

void rack_work::deserialize( const JsonObject &data )
{
    data.read( "host_tile", host_tile );
    data.read( "load_tile", load_tile );
    data.read( "host_id", host_id );
    data.read( "load_id", load_id );
    data.read( "host_owner", host_owner );
    data.read( "load_owner", load_owner );
    data.read( "load_name", load_name );
    data.read( "poses", poses );
    data.read( "rack_ids", rack_ids );
    data.read( "part_ids", part_ids );
}

bool bind_fold_work( const Character &who, map &here, vehicle &veh, player_activity &work )
{
    if( !veh.realtime_entity_id || !ensure_part_identity( veh, 0 ) ) {
        return false;
    }
    const auto pose = ground_vehicle_pose( veh );
    work.placement = veh.abs_part_pos( veh.part( 0 ) );
    work.str_values = { "realtime_fold", std::to_string( veh.realtime_entity_id ),
                        std::to_string( veh.part( 0 ).realtime_part_id ), veh.get_owner().str(),
                        std::to_string( pose.x ), std::to_string( pose.y ), std::to_string( pose.heading ) };
    work.values = { veh.part_count(), passenger_seat( veh, who ) };
    return validate_fold_work( who, here, work );
}

bool validate_fold_work( const Character &who, map &here, const player_activity &work )
{
    if( work.str_values.size() != 7 || work.str_values[0] != "realtime_fold" ||
        work.values.size() != 2 || !here.inbounds( work.placement ) || who.is_mounted() ||
        who.is_underwater() || who.posz() != work.placement.z() ) {
        return false;
    }
    const auto vp = here.veh_at( work.placement );
    if( !vp ) {
        return false;
    }
    vehicle &veh = vp->vehicle();
    const auto pose = ground_vehicle_pose( veh );
    if( !veh.realtime_entity_id || std::to_string( veh.realtime_entity_id ) != work.str_values[1] ||
        veh.part_count() == 0 || veh.part_count() != work.values[0] || veh.part( 0 ).removed ||
        std::to_string( veh.part( 0 ).realtime_part_id ) != work.str_values[2] ||
        veh.abs_part_pos( veh.part( 0 ) ) != work.placement || veh.get_owner().str() != work.str_values[3] ||
        !vehicle_stationary_for_work( veh ) || std::to_string( pose.x ) != work.str_values[4] ||
        std::to_string( pose.y ) != work.str_values[5] || std::to_string( pose.heading ) != work.str_values[6] ||
        passenger_seat( veh, who ) != work.values[1] || !veh.is_foldable() ||
        to_moves<int>( veh.folding_time() ) != work.moves_total ) {
        return false;
    }
    for( const auto &rider : veh.get_riders( true ) ) {
        if( rider.psg != &who ) {
            return false;
        }
    }
    // A long vehicle can be folded from either end, not just from part zero.
    for( const vpart_reference &part : veh.get_all_parts() ) {
        if( !part.part().removed && square_dist( part.pos_abs(), who.pos_abs() ) <= 1 ) {
            return true;
        }
    }
    return false;
}

bool unfold_space_clear( const Character &who, map &here, const player_activity &work,
                         const vehicle *preview )
{
    if( work.coords.empty() || work.placement != who.pos_abs() || who.in_vehicle ||
        who.is_mounted() || who.is_underwater() ) {
        return false;
    }
    std::vector<Creature *> occupants;
    for( const auto &site : work.coords ) {
        if( !here.inbounds( site ) || site.z() != who.posz() ) {
            return false;
        }
        const auto tile = here.get_bub( site );
        const auto vp = here.veh_at( site );
        if( ( vp && &vp->vehicle() != preview ) || here.impassable_ter_furn( tile ) ||
            here.get_impassable_field_at( tile ) ) {
            return false;
        }
        // Restored folded vehicles initially face zero degrees. A creature on
        // the edge of an adjacent tile can still overlap a structural part.
        for( const auto &near : here.points_in_radius( tile, 1 ) ) {
            get_creature_tracker().projected_occupants( here.get_abs( near ), occupants );
            for( const Creature *other : occupants ) {
                if( other == &who ) {
                    continue;
                }
                const auto offset = other->realtime_tile_position();
                if( overlaps( near.x() - tile.x() + offset[0] - 0.5,
                              near.y() - tile.y() + offset[1] - 0.5, { 1.0, 0.0 }, 0.30 ) ) {
                    return false;
                }
            }
        }
    }
    // Check the exact rotated footprints on entry and commit. The fast tile
    // and occupant checks above also run during work without spawning previews.
    if( preview ) {
        for( const vehicle *other : here.get_cache_ref( who.posz() ).vehicle_list ) {
            if( other == preview || !other->realtime_pose ) {
                continue;
            }
            const auto pose = ground_vehicle_pose( *other );
            const auto bounds = vehicle_interest_offsets( *other, pose );
            const auto r = axes( pose.heading );
            for( const auto &site : work.coords ) {
                const chassis_tile target{ site.x() + 0.5, site.y() + 0.5, { 1.0, 0.0 } };
                if( target.x + 0.5 < pose.x + bounds.min.x || target.x - 0.5 > pose.x + bounds.max.x ||
                    target.y + 0.5 < pose.y + bounds.min.y || target.y - 0.5 > pose.y + bounds.max.y ) {
                    continue;
                }
                for( const vpart_reference &vp : other->get_all_parts() ) {
                    if( !vp.part().removed && vp.pos_abs().z() == site.z() &&
                        overlaps( target, part_footprint( pose, vp.part().mount - other->pivot_anchor[0], r ) ) ) {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

bool validate_vehicle_work( avatar &who, map &here, player_activity &work )
{
    const bool refill = work.index == 'f';
    const size_t pose_offset = refill ? 8u : 6u;
    const bool legacy = work.str_values.size() == pose_offset;
    if( work.id() != activity_id( "ACT_VEHICLE" ) || work.values.size() != ( work.index == 'i' ? 8u : 7u ) ||
        ( !legacy && work.str_values.size() != pose_offset + ( refill ? 5u : 3u ) ) ||
        !vpart_id( work.str_values[0] ).is_valid() ||
        who.is_dead_state() || who.in_sleep_state() || who.is_mounted() || who.controlling_vehicle ||
        ( work.index != 'i' && work.placement.z() != who.posz() ) || !here.inbounds( work.placement ) ||
        work.placement.x() != work.values[0] || work.placement.y() != work.values[1] ) {
        return false;
    }
    const auto vp = here.veh_at( work.placement );
    if( !vp ) {
        return false;
    }
    vehicle &veh = vp->vehicle();
    if( !veh.realtime_entity_id || work.str_values[2] != std::to_string( veh.realtime_entity_id ) ||
        work.str_values[5] != veh.get_owner().str() ||
        !vehicle_stationary_for_work( veh ) ) {
        return false;
    }
    const auto matches = [&]( int index ) {
        if( index < 0 || index >= veh.part_count() ) {
            return false;
        }
        const vehicle_part &candidate = veh.part( index );
        return !candidate.removed && !candidate.is_fake && candidate.realtime_part_id &&
               std::to_string( candidate.realtime_part_id ) == work.str_values[3] &&
               veh.abs_part_pos( candidate ) == work.placement;
    };
    int &index = work.values[6];
    if( !matches( index ) ) {
        int found = 0;
        while( found < veh.part_count() && !matches( found ) ) {
            ++found;
        }
        if( found == veh.part_count() ) {
            return false;
        }
        index = found;
    }
    const vehicle_part &part = veh.part( index );
    if( std::to_string( part.damage() ) != work.str_values[4] ||
        ( !refill && !check_work_pose( veh, work, pose_offset ) ) ) {
        return false;
    }
    if( ( work.index == 'i' || work.index == 'r' ) && !who.has_trait( trait_id( "DEBUG_HS" ) ) &&
        ( !who.has_morale_to_craft() || who.fine_detail_vision_mod() > 4 ) ) {
        return false;
    }
    if( work.index == 'i' ) {
        const vpart_info &info = vpart_id( work.str_values[0] ).obj();
        const point_rel_ms mount( work.values[4], work.values[5] );
        if( !valid_work_mount( mount ) || work.coords.size() != 1 ||
            info.has_flag( VPFLAG_APPLIANCE ) || info.has_flag( "NO_INSTALL_HIDDEN" ) ) {
            return false;
        }
        const auto site = vehicle_work_site( here, veh, mount );
        const bool light = info.has_flag( VPFLAG_CONE_LIGHT ) || info.has_flag( VPFLAG_WIDE_CONE_LIGHT ) ||
                           info.has_flag( VPFLAG_HALF_CIRCLE_LIGHT );
        if( !here.inbounds( site ) || here.get_abs( site ) != work.coords.front() ||
            site.z() != who.posz() || square_dist( who.pos_bub(), site ) > 1 ||
            ( !info.variants.empty() && !info.variants.count( work.str_values[1] ) ) ||
            ( light && ( work.values[7] < 0 || work.values[7] >= 360 ) ) ) {
            return false;
        }
        const auto space = inspect_installation_space( here, veh, mount, site );
        return !space.blocked && !( space.occupied && info.has_flag( VPFLAG_OBSTACLE ) ) &&
               veh.can_mount( mount, info ).success();
    }
    if( part.info().id.str() != work.str_values[0] || square_dist( who.pos_abs(), work.placement ) > 1 ) {
        return false;
    }
    // Removing a seat invokes native unboarding. A passenger may have
    // boarded after the menu closed, even on a different projected tile.
    if( ( work.index == 'o' || work.index == 'O' || ( work.index == 'r' && part.is_broken() ) ) &&
        part.has_flag( vp_flag::passenger_flag ) ) {
        return false;
    }
    // Zone work may only continue on a stationary, authorized vehicle inside
    // the original zone. Manual jobs keep the native permission decision.
    const activity_id parent( work.name );
    if( vehicle_zone_job( parent ) ) {
        const bool repair = parent.str() == "ACT_VEHICLE_REPAIR";
        if( work.index != ( repair ? 'r' : 'o' ) ||
            !valid_zone_site( parent, who, here, work.placement ) ||
            !who.meets_skill_requirements( repair ? part.info().repair_skills : part.info().removal_skills ) ) {
            return false;
        }
        if( repair ) {
            return part.is_repairable() && !veh.would_repair_prevent_flyable( part, who );
        }
        if( veh.would_removal_prevent_flyable( part, who ) ) {
            return false;
        }
    }
    switch( work.index ) {
        case 'r':
            return part.is_broken() || part.is_repairable();
        case 'o':
            return !veh.is_appliance() && veh.can_unmount( part ).success();
        case 'O':
            return veh.is_appliance();
        case 'f': {
            item *material = refill_material( part, work );
            const bool tank = part.is_tank();
            if( !material || work.targets.size() != ( tank && !legacy ? 2u : 1u ) ||
                material->typeId().str() != work.str_values[6] ||
                std::to_string( material->charges ) != work.str_values[7] ||
                !material->is_owned_by( who, true ) ||
                !realtime_transfer_reachable( work.targets.front(), who ) ) {
                return false;
            }
            // Legacy jobs saved the default position and filled to capacity.
            const bool unmeasured = work.position == std::numeric_limits<int>::min() || work.position == 0;
            const bool usable = tank ? ( unmeasured || work.position > 0 ) &&
                                tank_refill_limit( part, *material ) >= ( unmeasured ? 1 : work.position ) :
                                part.is_fuel_store() && ( part.can_reload( *material ) ||
                                        part.get_base().can_reload_with( *material, true ) );
            if( !usable || !check_work_pose( veh, work, pose_offset ) ) {
                return false;
            }
            const std::string stored_type = part.ammo_current().str();
            const std::string stored_amount = std::to_string( part.ammo_remaining() );
            if( legacy ) {
                work.str_values.push_back( stored_type );
                work.str_values.push_back( stored_amount );
                if( tank ) {
                    work.targets.push_back( item_location( work.targets.front(), material ) );
                }
                return true;
            }
            return work.str_values[pose_offset + 3] == stored_type &&
                   work.str_values[pose_offset + 4] == stored_amount &&
                   ( !tank || ( work.targets.back() && work.targets.back().get_item() == material &&
                               work.targets.back().parent_item() == work.targets.front() ) );
        }
        default:
            return false;
    }
}

bool consume_vehicle_requirements( avatar &who, const requirement_data &requirements,
                                   std::vector<item> &used, const itype_id &required_base )
{
    return consume_work_requirements( who, requirements, used, required_base );
}

bool vehicle_in_motion( const vehicle &veh )
{
    return veh.is_moving() || ( veh.realtime_pose && veh.realtime_pose->speed != 0.0 );
}

world_position mount_position( const vehicle &veh, int part )
{
    return rider_position( veh, part, ground_vehicle_pose( veh ), {},
                           veh.abs_part_pos( veh.part( part ) ).z() );
}

int passenger_seat( const vehicle &veh, const Character &you )
{
    // A seat can break during the same impact that ejects its passenger.
    for( const vpart_reference &seat : veh.get_any_parts( VPFLAG_BOARDABLE ) ) {
        if( seat.part().has_flag( vp_flag::passenger_flag ) &&
            seat.part().passenger_id == you.getID() ) {
            return seat.part_index();
        }
    }
    return -1;
}

vehicle *passenger_vehicle( const map &here, const Character &you )
{
    if( !you.in_vehicle ) {
        return nullptr;
    }
    if( const auto vp = here.veh_at( you.pos_bub( here ) ); vp && passenger_seat( vp->vehicle(), you ) >= 0 ) {
        return &vp->vehicle();
    }
    // A ramp can put the seat one level away from the vehicle's origin.
    for( const int z : { you.posz(), you.posz() - 1, you.posz() + 1 } ) {
        if( !here.inbounds_z( z ) ) {
            continue;
        }
        for( vehicle *veh : here.access_cache( z ).vehicle_list ) {
            if( passenger_seat( *veh, you ) >= 0 ) {
                return veh;
            }
        }
    }
    return nullptr;
}

vehicle *driven_vehicle( const map &here, const avatar &you )
{
    return you.controlling_vehicle ? passenger_vehicle( here, you ) : nullptr;
}

static const activity_id autodrive_job( "ACT_AUTODRIVE" );

static int driver_controls( const avatar &you, const vehicle &veh )
{
    const int seat = passenger_seat( veh, you );
    return seat < 0 ? -1 : veh.avail_part_with_feature( veh.part( seat ).mount, "CONTROLS" );
}

bool change_altitude( avatar &you, map &area, vehicle &veh, int dz )
{
    const scoped_player_messages recipient( &you );
    if( ( dz != 1 && dz != -1 ) || driven_vehicle( area, you ) != &veh ||
        driver_controls( you, veh ) < 0 || you.activity || you.is_dead_state() || you.in_sleep_state() ||
        !veh.engine_on || veh.is_locked || veh.is_towed() || veh.is_towing() ||
        veh.is_falling || veh.skidding || veh.is_on_ramp || veh.vertical_velocity ||
        ( dz < 0 && !veh.is_flying_in_air() ) || veh.rotors.empty() ) {
        return false;
    }
    if( !veh.can_control_in_air( you ) ) {
        add_msg( m_info, _( "You have no idea how to make the vehicle fly." ) );
        return false;
    }
    // Damage may prohibit the next takeoff. A pilot who still has lift
    // must be able to descend to a safe surface without repairing in flight.
    if( ( dz > 0 && !veh.is_flyable() ) || !veh.is_rotorcraft( area ) ) {
        add_msg( m_info, _( "This vehicle doesn't look very airworthy." ) );
        return false;
    }
    if( vehicle_in_motion( veh ) ) {
        add_msg( m_info, _( "You must stop the vehicle first." ) );
        return false;
    }
    const tripoint_rel_ms shift( 0, 0, dz );
    const auto origin = veh.pos_abs() + shift;
    if( origin.z() < -OVERMAP_DEPTH || origin.z() >= OVERMAP_HEIGHT ) {
        return false;
    }
    const auto column = vehicle_column( area );
    map &here = column ? *column : area;
    const swap_map context( here );
    if( !here.supports_zlevels() || !here.inbounds( origin ) || !veh.is_rotorcraft( here ) ) {
        return false;
    }
    // Include fake edge parts and keep every occupied seat on the same chassis.
    // Reject partial landings and solid roofs, even when the pivot is over open air.
    const bool airborne = here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_NO_FLOOR, here.get_bub( origin ) );
    std::map<point_rel_ms, mount_step> mounts;
    // Inactive edge tiles also appear in get_points() during native landing checks.
    // They must change level with the rotorcraft, even if they activate only after a turn.
    for( const vpart_reference &vp : veh.get_all_parts_with_fakes( true ) ) {
        const vehicle_part &p = vp.part();
        if( p.removed || mounts.count( p.mount ) ) {
            continue;
        }
        const auto to = veh.abs_part_pos( p ) + shift;
        const auto tile = here.get_bub( to );
        if( !here.inbounds( tile ) || to.z() != origin.z() ||
            here.has_flag_ter_or_furn( ter_furn_flag::TFLAG_NO_FLOOR, tile ) != airborne ||
            ( !airborne && ( dz > 0 || here.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, tile ) ) ) ||
            here.get_impassable_field_at( tile ) || guest_at( to ) ) {
            return false;
        }
        mounts.emplace( p.mount, mount_step{ static_cast<int>( vp.part_index() ), to, to } );
    }
    if( !( dz > 0 ? veh.check_heli_ascend( here, you ) : veh.check_heli_descend( here, you ) ) ) {
        return false;
    }
    const bool flying = veh.is_flying_in_air();
    veh.set_flying( airborne );
    if( !project_parts( here, veh, ground_vehicle_pose( veh ), origin, mounts, {} ) ) {
        veh.set_flying( flying );
        return false;
    }
    cancel_cruise( veh );
    veh.check_falling_or_floating();
    veh.consume_realtime_drive( here, 1000 );
    if( column ) {
        refresh_region( area );
        for( const auto &view : active_regions() ) {
            if( view.get() != &area && view->inbounds( origin ) ) {
                refresh_region( *view );
            }
        }
    }
    return true;
}

int autodrive_kmh( const avatar &you )
{
    const auto *saved = you.maybe_get_value( "fp3d_autodrive_kmh" );
    if( saved && saved->is_dbl() ) {
        const double speed = saved->dbl();
        if( speed >= autodrive_min_kmh && speed <= autodrive_max_kmh &&
            std::fmod( speed, autodrive_step_kmh ) == 0 ) {
            return static_cast<int>( speed );
        }
    }
    return autodrive_default_kmh;
}

bool set_autodrive_kmh( const map &here, avatar &you, std::uint64_t chassis, int kmh )
{
    const vehicle *const car = driven_vehicle( here, you );
    if( !valid_autodrive_kmh( kmh ) || !chassis || !car || car->realtime_entity_id != chassis ||
        !you.in_vehicle || you.is_dead_state() || you.in_sleep_state() || driver_controls( you, *car ) < 0 ) {
        return false;
    }
    you.set_value( "fp3d_autodrive_kmh", kmh );
    return true;
}

static bool drive_ready( map &here, const avatar &you, vehicle &veh )
{
    return you.in_vehicle && you.controlling_vehicle && !you.is_dead_state() &&
           !you.in_sleep_state() && !you.is_blind() && veh.realtime_entity_id &&
           veh.engine_on && !veh.is_locked && !veh.skidding && !veh.is_towed() && !veh.is_towing() &&
           !veh.is_flying_in_air() && supports_continuous_ground_motion( veh ) &&
           has_propulsion_support( here, veh ) && veh.steering_effectiveness( here ) > 0 && veh.safe_velocity( here ) > 0 &&
           driver_controls( you, veh ) >= 0;
}

std::vector<tripoint_abs_omt> driving_path( map &here, const avatar &you,
        const tripoint_abs_omt &destination )
{
    vehicle *const veh = driven_vehicle( here, you );
    if( !get_creature_tracker().continuous_projection() || !veh || you.activity ||
        !drive_ready( here, you, *veh ) || destination.is_invalid() ||
        destination.z() != veh->pos_abs().z() || destination == veh->pos_abs_omt() ||
        overmap_buffer.seen( destination ) == om_vision_level::unseen ) {
        return {};
    }
    const float offroad = veh->k_traction( here, veh->wheel_area() * veh->average_offroad_rating() );
    const auto params = overmap_path_params::for_land_vehicle( offroad, veh->get_points().size() <= 3,
                        false );
    auto path = overmap_buffer.get_travel_path( veh->pos_abs_omt(), destination, params ).points;
    if( std::any_of( path.begin(), path.end(), [&]( const tripoint_abs_omt &p ) {
        return p.z() != destination.z();
    } ) ) {
        return {};
    }
    return path;
}

bool begin_autodrive( map &here, avatar &you, std::vector<tripoint_abs_omt> path )
{
    vehicle *const veh = driven_vehicle( here, you );
    if( !get_creature_tracker().continuous_projection() || !veh || you.activity ||
        !drive_ready( here, you, *veh ) || path.size() < 2 || path.back() != veh->pos_abs_omt() ||
        ground_vehicle_pose( *veh ).speed < 0 ) {
        return false;
    }
    const int controls = driver_controls( you, *veh );
    if( !ensure_part_identity( *veh, controls ) ) {
        return false;
    }
    player_activity work{ autodrive_activity_actor() };
    work.str_values = { "realtime_drive", std::to_string( veh->realtime_entity_id ),
                        std::to_string( veh->part( controls ).realtime_part_id ) };
    work.placement = veh->pos_abs();
    path.pop_back();
    // Keep the confirmed route separate from the mutable map preview, including across saves.
    auto previous = veh->pos_abs_omt();
    for( auto it = path.rbegin(); it != path.rend(); ++it ) {
        if( it->z() != previous.z() || square_dist( previous, *it ) != 1 ) {
            return false;
        }
        previous = *it;
    }
    for( const auto &p : path ) {
        work.coords.push_back( midpoint( project_bounds<coords::ms>( p ) ) );
    }
    cancel_cruise( *veh );
    you.omt_path = std::move( path );
    you.assign_activity( work );
    return you.activity.id() == autodrive_job;
}

bool cabin_level_reachable( const map &here, const vehicle &veh, int index, int from_z )
{
    if( index < 0 || index >= veh.part_count() || veh.part( index ).removed ) {
        return false;
    }
    const auto tile = veh.abs_part_pos( index );
    // Only projected mounts on a split chassis can bridge levels. This does
    // not authorize boarding from the street above or below the vehicle.
    return here.inbounds( tile ) && ( tile.z() == from_z ||
                                      ( here.supports_zlevels() && veh.is_on_ramp &&
                                        std::abs( tile.z() - from_z ) == 1 ) );
}

static int free_cabin_mount( const map &here, vehicle &veh, const point_rel_ms &mount, int z,
                             const Character *rider )
{
    const int index = veh.part_with_feature( mount, VPFLAG_BOARDABLE, true );
    if( index < 0 || !veh.part( index ).is_available() ||
        veh.part( index ).has_flag( vp_flag::passenger_flag ) ||
        !cabin_level_reachable( here, veh, index, z ) ||
        vpart_position( veh, index ).obstacle_at_part() || veh.get_monster( here, index ) ) {
        return -1;
    }
    const npc *assigned = veh.part( index ).crew();
    return assigned && assigned != rider ? -1 : index;
}

bool saved_seat::valid() const
{
    return chassis && part && std::isfinite( forward ) && std::isfinite( right ) &&
           forward * forward + right * right <= 2.000001;
}

std::optional<saved_seat> remember_seat( map &area, const avatar &rider )
{
    vehicle *car = passenger_vehicle( area, rider );
    if( !car || !car->realtime_entity_id || rider.is_dead_state() ) {
        return std::nullopt;
    }
    const int index = passenger_seat( *car, rider );
    if( !ensure_part_identity( *car, index ) ) {
        return std::nullopt;
    }
    const auto offset = rider_offset( *car, index, rider );
    return saved_seat{ car->realtime_entity_id, car->part( index ).realtime_part_id,
                       offset.forward, offset.right };
}

static void occupy_seat( map &area, vehicle &car, int index, avatar &rider,
                         const vehicle_pose &pose, cabin_offset offset )
{
    auto &seat = car.part( index );
    seat.passenger_id = rider.getID();
    seat.set_flag( vp_flag::passenger_flag );
    car.invalidate_mass();
    rider.in_vehicle = true;
    project_rider( area, car, index, rider, pose, offset );
}

bool rejoin_seat( map &area, avatar &rider, const saved_seat &saved )
{
    if( !saved.valid() || rider.is_dead_state() || !rider.getID().is_valid() ||
        rider.controlling_vehicle || !rider.in_vehicle || remote_passenger( rider.getID() ) ) {
        return false;
    }
    vehicle *car = nullptr;
    for( const auto &entry : area.get_vehicles() ) {
        if( entry.v->realtime_entity_id == saved.chassis ) {
            if( car && car != entry.v ) {
                return false;
            }
            car = entry.v;
        }
    }
    if( !car ) {
        return false;
    }
    int index = -1;
    for( int i = 0; i < car->part_count(); ++i ) {
        const auto &candidate = car->part( i );
        if( !candidate.removed && !candidate.is_fake && candidate.realtime_part_id == saved.part ) {
            if( index >= 0 ) {
                return false;
            }
            index = i;
        }
    }
    if( index < 0 ) {
        return false;
    }
    auto &seat = car->part( index );
    const int z = car->abs_part_pos( index ).z();
    if( free_cabin_mount( area, *car, seat.mount, z, &rider ) != index ) {
        return false;
    }
    const cabin_offset offset{ saved.forward, saved.right };
    const auto pose = ground_vehicle_pose( *car );
    const auto landing = rider_tile( rider_position( *car, index, pose, offset, z ) );
    if( !area.inbounds( landing ) || !area.passable( area.get_bub( landing ) ) ) {
        return false;
    }
    std::vector<Creature *> occupants;
    get_creature_tracker().projected_occupants( landing, occupants );
    for( const Creature *other : occupants ) {
        if( other != &rider ) {
            return false;
        }
    }
    occupy_seat( area, *car, index, rider, pose, offset );
    return true;
}

bool can_board_mount( const map &here, vehicle &veh, int index, int z )
{
    return index >= 0 && index < veh.part_count() && !vehicle_in_motion( veh ) &&
           veh.vertical_velocity == 0 && !veh.is_flying_in_air() && supports_continuous_ground_motion( veh ) &&
           veh.abs_part_pos( index ).z() == z &&
           free_cabin_mount( here, veh, veh.part( index ).mount, z, nullptr ) == index;
}

int cabin_destination::resolve( const map &here, const Character &who ) const
{
    vehicle *veh = chassis.get();
    if( !veh || !part_id || !who.in_vehicle || who.controlling_vehicle ||
        !supports_continuous_ground_motion( *veh ) || passenger_vehicle( here, who ) != veh ) {
        return -1;
    }
    const int index = veh->part_with_feature( mount, VPFLAG_BOARDABLE, true );
    if( index < 0 || veh->part( index ).realtime_part_id != part_id ||
        !veh->part( index ).is_available() || vpart_position( *veh, index ).obstacle_at_part() ||
        !cabin_level_reachable( here, *veh, index, who.posz() ) ) {
        return -1;
    }
    if( const npc *crew = veh->part( index ).crew(); crew && crew != &who ) {
        return -1;
    }
    return passenger_seat( *veh, who ) == index ||
           free_cabin_mount( here, *veh, mount, who.posz(), &who ) == index ? index : -1;
}

static std::optional<point_rel_ms> cabin_pointer_mount( const vehicle &veh,
        const vehicle_pose &rendered, world_position pointer )
{
    const rotation r = axes( rendered.heading );
    const double dx = pointer.x - rendered.x;
    const double dy = pointer.y - rendered.y;
    const double forward = dx * r.c + dy * r.s;
    const double right = dy * r.c - dx * r.s;
    if( !( std::abs( forward ) < MAPSIZE_X && std::abs( right ) < MAPSIZE_Y ) ) {
        return std::nullopt;
    }
    return veh.pivot_anchor[0] + point_rel_ms(
                           static_cast<int>( std::floor( forward + 0.5 ) ),
                           static_cast<int>( std::floor( right + 0.5 ) ) );
}

std::optional<tripoint_abs_ms> cabin_cargo::resolve( const map &here, const Character &who ) const
{
    vehicle *car = chassis.get();
    if( !car || !part_id || !who.in_vehicle || who.is_dead_state() || who.is_blind() ||
        passenger_vehicle( here, who ) != car ) {
        return std::nullopt;
    }
    const int index = car->part_with_feature( mount, VPFLAG_CARGO, true );
    if( index < 0 || car->part( index ).realtime_part_id != part_id ||
        !car->part( index ).is_available() || car->part( index ).is_cleaner_on() ) {
        return std::nullopt;
    }
    const auto position = car->abs_part_pos( index );
    if( position.z() != who.posz() || square_dist( who.pos_abs(), position ) > 1 ||
        !here.inbounds( position ) ) {
        return std::nullopt;
    }
    const auto tile = here.get_bub( position );
    // Native transfers ultimately resolve a tile. Never substitute another
    // cargo part when two projected mounts overlap or a cache changes.
    const auto cargo = here.veh_at( tile ).cargo();
    if( !cargo || &cargo->vehicle() != car || static_cast<int>( cargo->part_index() ) != index ||
        !here.accessible_items( tile ) || !here.could_see_items( tile, who ) || !who.sees( here, tile ) ) {
        return std::nullopt;
    }
    return position;
}

std::optional<cabin_cargo> bind_cabin_cargo( const map &here, const Character &who,
        const tripoint_bub_ms &tile )
{
    if( !who.in_vehicle || !here.inbounds( tile ) || tile.z() != who.posz() ||
        square_dist( who.pos_bub( here ), tile ) > 1 ) {
        return std::nullopt;
    }
    const auto cargo = here.veh_at( tile ).cargo();
    if( !cargo || &cargo->vehicle() != passenger_vehicle( here, who ) ||
        !ensure_part_identity( cargo->vehicle(), cargo->part_index() ) ) {
        return std::nullopt;
    }
    cabin_cargo target{ cargo->vehicle().get_safe_reference(), cargo->part().mount,
                        cargo->part().realtime_part_id };
    if( target.resolve( here, who ) != here.get_abs( tile ) ) {
        return std::nullopt;
    }
    return target;
}

std::optional<cabin_cargo> pick_cabin_cargo( const map &here, const Character &who,
        const vehicle_pose &rendered, world_position pointer )
{
    vehicle *car = passenger_vehicle( here, who );
    if( !car || pointer.z != who.posz() ) {
        return std::nullopt;
    }
    const auto mount = cabin_pointer_mount( *car, rendered, pointer );
    const int index = mount ? car->part_with_feature( *mount, VPFLAG_CARGO, true ) : -1;
    if( index < 0 ) {
        return std::nullopt;
    }
    auto target = bind_cabin_cargo( here, who, car->bub_part_pos( here, index ) );
    if( !target || target->mount != *mount ) {
        return std::nullopt;
    }
    return target;
}

std::optional<cabin_destination> pick_cabin_destination( const map &here, Character &who,
        const vehicle_pose &rendered, world_position pointer )
{
    vehicle *veh = passenger_vehicle( here, who );
    if( !veh || who.controlling_vehicle || pointer.z != who.posz() ||
        !supports_continuous_ground_motion( *veh ) ) {
        return std::nullopt;
    }
    const auto selected = cabin_pointer_mount( *veh, rendered, pointer );
    if( !selected ) {
        return std::nullopt;
    }
    const auto &mount = *selected;
    const int index = free_cabin_mount( here, *veh, mount, who.posz(), &who );
    if( index < 0 ||
        veh->abs_part_pos( index ).z() != pointer.z ||
        !who.sees( here, here.get_bub( veh->abs_part_pos( veh->part( index ) ) ) ) ||
        !ensure_part_identity( *veh, index ) ) {
        return std::nullopt;
    }
    return cabin_destination{ veh->get_safe_reference(), mount, veh->part( index ).realtime_part_id };
}

int next_cabin_seat( const map &here, vehicle &veh, const Character &who,
                     const std::vector<std::pair<int, int>> &priorities, int current_priority )
{
    const int seat = passenger_seat( veh, who );
    if( seat < 0 || !supports_continuous_ground_motion( veh ) ) {
        return -1;
    }
    std::map<int, int> goals;
    int best = current_priority;
    for( const auto &[priority, index] : priorities ) {
        if( priority > current_priority && index != seat ) {
            goals.emplace( index, priority );
            best = std::max( best, priority );
        }
    }
    if( goals.empty() ) {
        return -1;
    }
    // Breadth first, so equal priority seats prefer the shortest route.
    // Use four directions: squeezing diagonally between seats is not allowed.
    const point_rel_ms start = veh.part( seat ).mount;
    std::set<point_rel_ms> visited{ start };
    // Track elevation at each edge. Two mounts can both be within one
    // level of the rider while still being two levels apart from each other.
    std::vector<std::pair<int, int>> queue{ { seat, -1 } };
    int result = -1;
    for( size_t i = 0; i < queue.size(); ++i ) {
        const auto [from, first] = queue[i];
        const auto mount = veh.part( from ).mount;
        const int z = veh.abs_part_pos( from ).z();
        for( const auto &dir : { point_rel_ms::north, point_rel_ms::east,
                                 point_rel_ms::south, point_rel_ms::west } ) {
            const auto next = mount + dir;
            if( visited.count( next ) ) {
                continue;
            }
            const int part = free_cabin_mount( here, veh, next, z, &who );
            if( part < 0 ) {
                continue;
            }
            visited.insert( next );
            const int step = first < 0 ? part : first;
            const auto goal = goals.find( part );
            if( goal != goals.end() && goal->second > current_priority ) {
                result = step;
                current_priority = goal->second;
                if( current_priority == best ) {
                    return result;
                }
            }
            queue.emplace_back( part, step );
        }
    }
    return result;
}

static bool open_door_at( const vehicle &veh, const point_rel_ms &mount )
{
    const int door = veh.part_with_feature( mount, VPFLAG_OPENABLE, false );
    return door >= 0 && ( veh.part( door ).open || veh.part( door ).is_broken() );
}

static bool walking_through_door( const vehicle &veh, int seat, const Character &who )
{
    return open_door_at( veh, veh.part( seat ).mount ) && who.as_avatar() &&
           !who.controlling_vehicle && !vehicle_in_motion( veh ) && !veh.vertical_velocity &&
           !veh.is_flying_in_air();
}

static bool walk_out_door( map &here, vehicle &veh, avatar &who, int seat, double dx, double dy );

bool cabin_stride( vehicle &veh, const Character &who, double dx, double dy )
{
    const int seat = passenger_seat( veh, who );
    if( seat < 0 || !supports_continuous_ground_motion( veh ) || std::hypot( dx, dy ) < 1e-7 ) {
        return false;
    }
    if( veh.is_flying_in_air() ) {
        // A hovering cabin has zero horizontal speed but no walkable exterior.
        return true;
    }
    const auto pose = ground_vehicle_pose( veh );
    const auto r = axes( pose.heading );
    const auto center = mount_position( veh, seat );
    const auto &fraction = who.realtime_tile_position();
    const double x = who.pos_abs().x() + fraction[0] - center.x;
    const double y = who.pos_abs().y() + fraction[1] - center.y;
    const double forward = x * r.c + y * r.s;
    const double right = y * r.c - x * r.s;
    const double u = dx * r.c + dy * r.s;
    const double v = dy * r.c - dx * r.s;
    // Stay in chassis space until clear of the rotated door posts.
    if( walking_through_door( veh, seat, who ) ) {
        return true;
    }
    if( std::abs( forward ) > 0.500001 || std::abs( right ) > 0.500001 ) {
        // Walking back out of a parked vehicle still uses native unboarding.
        return ( std::abs( forward ) <= 0.500001 || forward * u < 0 ) &&
               ( std::abs( right ) <= 0.500001 || right * v < 0 );
    }
    // Trace to the first mount boundary. An open edge or non-boardable
    // doorway must still use ordinary walking and native unboarding.
    const auto edge = []( double p, double d ) {
        return std::abs( d ) < 1e-9 ? std::numeric_limits<double>::infinity() :
               std::max( 0.0, 0.5 - std::copysign( 1.0, d ) * p ) / std::abs( d );
    };
    const double along = edge( forward, u );
    const double across = edge( right, v );
    const auto interior = [&]( int a, int b ) {
        const auto mount = veh.part( seat ).mount + point_rel_ms( a, b );
        if( veh.part_with_feature( mount, VPFLAG_BOARDABLE, true ) >= 0 ) {
            return true;
        }
        const auto parts = veh.parts_at_relative( mount, true );
        return !parts.empty() && vpart_position( veh, parts.front() ).obstacle_at_part();
    };
    return ( along <= across + 1e-7 && interior( u > 0 ? 1 : -1, 0 ) ) ||
           ( across <= along + 1e-7 && interior( 0, v > 0 ? 1 : -1 ) );
}

void walk_in_vehicle( map &here, vehicle &veh, Character &you, double dx, double dy )
{
    const int seat = passenger_seat( veh, you );
    if( !you.in_vehicle || you.controlling_vehicle || seat < 0 ||
        !supports_continuous_ground_motion( veh ) || !( std::hypot( dx, dy ) <= 0.500001 ) ) {
        return;
    }
    const auto pose = ground_vehicle_pose( veh );
    const rotation r = axes( pose.heading );
    const auto origin = veh.part( seat ).mount;
    if( walking_through_door( veh, seat, you ) &&
        walk_out_door( here, veh, *you.as_avatar(), seat, dx, dy ) ) {
        return;
    }
    // The movement bound plus the body radius can only touch the adjacent
    // eight mounts. Their availability cannot change during this sweep.
    std::array<int, 9> neighbors;
    neighbors.fill( -2 );
    neighbors[4] = seat;
    const auto available = [&]( int x, int y ) {
        if( x < -1 || x > 1 || y < -1 || y > 1 ) {
            return -1;
        }
        int &cached = neighbors[4 + x + y * 3];
        if( cached != -2 ) {
            return cached;
        }
        cached = free_cabin_mount( here, veh, origin + point_rel_ms( x, y ), you.posz(), &you );
        return cached;
    };
    // Keep a body radius at walls, closed doors, other occupants and open edges.
    // Axis separation lets a diagonal input slide down an aisle.
    auto offset = rider_offset( veh, seat, you );
    const double forward = dx * r.c + dy * r.s;
    const double right = dy * r.c - dx * r.s;
    if( std::abs( offset.forward ) > 0.500001 || std::abs( offset.right ) > 0.500001 ) {
        // Still entering the first seat. Resolve only inward travel, with
        // the same speed bound as ordinary steps. Do not transfer the rider
        // to a neighbouring mount on the other side of the entrance.
        const auto inward = []( double current, double delta ) {
            return current + std::clamp( delta, std::min( -current, 0.0 ), std::max( -current, 0.0 ) );
        };
        offset.forward = inward( offset.forward, forward );
        offset.right = inward( offset.right, right );
        project_rider( here, veh, seat, you, pose, offset );
        return;
    }
    const auto clear = [&]( double x, double y ) {
        // Immediately after boarding, the body can still straddle the open
        // edge. Permit only motion back into the current mount's interior.
        if( std::abs( x ) <= std::abs( offset.forward ) &&
            std::abs( y ) <= std::abs( offset.right ) &&
            std::abs( x ) < 0.5 && std::abs( y ) < 0.5 ) {
            return true;
        }
        constexpr double radius = 0.30;
        for( const double a : { x - radius, x + radius } ) {
            for( const double b : { y - radius, y + radius } ) {
                if( available( static_cast<int>( std::floor( a + 0.5 ) ),
                               static_cast<int>( std::floor( b + 0.5 ) ) ) < 0 ) {
                    return false;
                }
            }
        }
        return true;
    };
    // Projecting a rider after a turn or boarding at a tile boundary can leave
    // the body straddling a post. A straight stride towards a free seat/door
    // would then fail every corner test. Spend that stride centering inside the
    // current mount before proceeding. Never change mounts through an obstacle.
    const auto toward_center = []( double value, double amount ) {
        return value - std::clamp( value, -amount, amount );
    };
    const int steps = std::max( 1, static_cast<int>( std::ceil( std::hypot( dx, dy ) / 0.05 ) ) );
    for( int step = 0; step < steps; ++step ) {
        if( !clear( offset.forward + forward / steps, offset.right + right / steps ) ) {
            if( std::abs( right ) > std::abs( forward ) && std::abs( offset.forward ) >= .2 &&
                available( 0, right > 0 ? 1 : -1 ) >= 0 ) {
                offset.forward = toward_center( offset.forward, std::abs( right ) / steps );
                continue;
            }
            if( std::abs( forward ) > std::abs( right ) && std::abs( offset.right ) >= .2 &&
                available( forward > 0 ? 1 : -1, 0 ) >= 0 ) {
                offset.right = toward_center( offset.right, std::abs( forward ) / steps );
                continue;
            }
        }
        if( clear( offset.forward + forward / steps, offset.right ) ) {
            offset.forward += forward / steps;
        }
        if( clear( offset.forward, offset.right + right / steps ) ) {
            offset.right += right / steps;
        }
    }
    const int x = static_cast<int>( std::floor( offset.forward + 0.5 ) );
    const int y = static_cast<int>( std::floor( offset.right + 0.5 ) );
    const int next = available( x, y );
    if( next < 0 ) {
        return;
    }
    if( next != seat ) {
        veh.part( seat ).remove_flag( vp_flag::passenger_flag );
        veh.part( next ).passenger_id = you.getID();
        veh.part( next ).set_flag( vp_flag::passenger_flag );
        veh.invalidate_mass();
    }
    project_rider( here, veh, next, you, pose, { offset.forward - x, offset.right - y } );
}

// The swept player hull is a square extended along the step. Its separating
// axes are the map axes, the part axes and the normal of the step.
static bool step_hits_square( world_position from, world_position to, const chassis_tile &part,
                              double half_size = 0.5 )
{
    const double dx = ( to.x - from.x ) * 0.5;
    const double dy = ( to.y - from.y ) * 0.5;
    const double x = from.x + dx - part.x;
    const double y = from.y + dy - part.y;
    const auto r = part.heading;
    const auto separated = [&]( double a, double b ) {
        const double player = 0.30 * ( std::abs( a ) + std::abs( b ) ) + std::abs( a * dx + b * dy );
        const double obstacle = half_size * ( std::abs( a * r.c + b * r.s ) +
                                             std::abs( b * r.c - a * r.s ) );
        return std::abs( a * x + b * y ) >= player + obstacle;
    };
    return !separated( 1, 0 ) && !separated( 0, 1 ) && !separated( r.c, r.s ) &&
           !separated( -r.s, r.c ) && ( ( dx == 0 && dy == 0 ) || !separated( -dy, dx ) );
}

bool vehicle_blocks_spawn( const map &here, const tripoint_abs_ms &pos )
{
    if( here.veh_at( pos ) ) {
        return true;
    }
    const chassis_tile tile{ pos.x() + 0.5, pos.y() + 0.5, { 1.0, 0.0 } };
    for( const vehicle *veh : here.get_cache_ref( pos.z() ).vehicle_list ) {
        const auto pose = ground_vehicle_pose( *veh );
        const auto r = axes( pose.heading );
        // Allow half a second to take the first step. Sweep the player in
        // the opposite direction so reversing vehicles are handled too.
        const double travel = pose.speed * tiles_per_second_per_velocity * 0.5;
        const world_position from{ tile.x, tile.y, pos.z() };
        const world_position to{ tile.x - travel * r.c, tile.y - travel * r.s, pos.z() };
        const auto bounds = vehicle_interest_offsets( *veh, pose );
        if( std::max( from.x, to.x ) + 0.5 <= pose.x + bounds.min.x ||
            std::min( from.x, to.x ) - 0.5 >= pose.x + bounds.max.x ||
            std::max( from.y, to.y ) + 0.5 <= pose.y + bounds.min.y ||
            std::min( from.y, to.y ) - 0.5 >= pose.y + bounds.max.y ) {
            continue;
        }
        for( const vpart_reference &part : veh->get_all_parts() ) {
            if( part.part().removed || part.part().is_fake || part.pos_abs().z() != pos.z() ) {
                continue;
            }
            // Even an open door, aisle or free seat is not a spawn point.
            const auto box = part_footprint( pose, part.part().mount - veh->pivot_anchor[0], r );
            if( overlaps( tile, box, 1e-7 ) || ( travel != 0.0 && step_hits_square( from, to, box ) ) ) {
                return true;
            }
        }
    }
    return false;
}

// A doorway also contains a frame, and may contain a roof and aisle.
// Resolve the entire mount before testing its rotated footprint.
static bool open_passage( const vehicle &veh, const point_rel_ms &mount )
{
    if( !open_door_at( veh, mount ) ) {
        return false;
    }
    for( const int i : veh.parts_at_relative( mount, true ) ) {
        const auto &part = veh.part( i );
        if( part.has_flag( vp_flag::passenger_flag ) || ( part.is_available() &&
            part.info().has_flag( VPFLAG_OBSTACLE ) &&
            !( part.info().has_flag( VPFLAG_OPENABLE ) && part.open ) ) ) {
            return false;
        }
    }
    return true;
}

bool cycle_saddle( const vehicle &veh, int seat )
{
    return seat >= 0 && seat < veh.part_count() && !veh.wheelcache.empty() &&
           veh.part( seat ).info().base_item == itype_id( "saddle" ) &&
           veh.part( seat ).info().has_flag( "SEAT" );
}

int overlapping_saddle( const vehicle &veh, int index )
{
    if( !veh.realtime_pose || veh.wheelcache.empty() || !g ||
        !get_creature_tracker().continuous_projection() ) {
        return -1;
    }
    // Only cardinal neighbours on the chassis can round into the same tile.
    const auto &part = veh.part( index );
    for( const point &offset : four_adjacent_offsets ) {
        const int seat = veh.part_with_feature( part.mount + offset, VPFLAG_BOARDABLE, true );
        if( seat >= 0 && veh.part( seat ).precalc[0] == part.precalc[0] && cycle_saddle( veh, seat ) ) {
            return seat;
        }
    }
    return -1;
}

// A direct entry or exit grants one step, never a shortcut through another
// mount. Ordinary walking still handles longer paths through the cabin.
static bool passenger_step_clear( map &here, const avatar &you, const vehicle &car, int seat,
                               world_position to )
{
    const auto &offset = you.realtime_tile_position();
    const world_position from{ you.pos_abs().x() + offset[0], you.pos_abs().y() + offset[1], you.posz() };
    if( to.z != from.z || std::hypot( to.x - from.x, to.y - from.y ) > 1.5 ) {
        return false;
    }
    const auto origin = you.pos_bub( here );
    std::vector<Creature *> occupants;
    for( const auto &tile : here.points_in_radius( origin, 2, 0 ) ) {
        const auto pos = here.get_abs( tile );
        if( step_hits_square( from, to, { pos.x() + 0.5, pos.y() + 0.5, { 1, 0 } } ) ) {
            if( !here.inbounds( tile ) ) {
                return false;
            }
            // The car's rounded grid can occupy a corner of an open doorway.
            // Check the actual rotated parts below, and terrain separately.
            const auto part = here.veh_at( tile );
            // A floating deck supports the rider even over deep water. An
            // adjacent open-water tile still requires a swimming action.
            const bool deck = part && &part->vehicle() == &car && !car.floating.empty() &&
                              car.can_float( here ) && here.has_flag( ter_furn_flag::TFLAG_SWIMMABLE, tile );
            if( ( part && &part->vehicle() != &car ) ||
                ( part ? here.impassable_ter_furn( tile ) || here.impassable_field_at( tile ) :
                  !here.passable( tile ) ) ||
                ( !deck && ( !here.has_floor( tile ) || here.has_flag( ter_furn_flag::TFLAG_DEEP_WATER, tile ) ) ) ||
                ( here.has_flag_ter( ter_furn_flag::TFLAG_SMALL_PASSAGE, tile ) &&
                  you.get_size() > creature_size::medium ) ) {
                return false;
            }
        }
        get_creature_tracker().projected_occupants( pos, occupants );
        for( const Creature *other : occupants ) {
            if( other != &you ) {
                const auto &p = other->realtime_tile_position();
                if( step_hits_square( from, to, { pos.x() + p[0], pos.y() + p[1], { 1, 0 } }, 0.30 ) ) {
                    return false;
                }
            }
        }
    }
    // A rotated corner can reach into a tile that has no entry in veh_at().
    const bool saddle = cycle_saddle( car, seat );
    const bool align = saddle || walking_through_door( car, seat, you );
    const auto blocked = [&]( const vehicle &veh ) {
        const auto pose = ground_vehicle_pose( veh );
        const auto r = axes( pose.heading );
        for( const vpart_reference &part : veh.get_all_parts() ) {
            if( part.part().removed || part.part().is_fake || part.pos_abs().z() != from.z ||
                ( &veh == &car && part.part().mount == car.part( seat ).mount ) ) {
                continue;
            }
            const auto box = part_footprint( pose, part.part().mount - veh.pivot_anchor[0], r );
            // Inside a door the player's square is aligned to the chassis,
            // exactly as in walk_in_vehicle. Otherwise merely changing the
            // collision solver would widen the player against the door posts.
            const auto local = [&]( world_position p ) -> world_position {
                return { ( p.x - box.x ) * r.c + ( p.y - box.y ) * r.s,
                         ( p.y - box.y ) * r.c - ( p.x - box.x ) * r.s, p.z };
            };
            // A cycle's open mounts (wheels, frame and saddle) do not fill
            // their whole tile. Solid parts and other vehicles keep full width.
            const double width = saddle && !part.info().has_flag( VPFLAG_OBSTACLE ) ? .30 : .50;
            const bool hit = &veh == &car && align ?
                             step_hits_square( local( from ), local( to ), { 0, 0, { 1, 0 } }, width ) :
                             step_hits_square( from, to, box );
            if( hit && ( &veh != &car || !open_passage( veh, part.part().mount ) ) ) {
                return true;
            }
        }
        return false;
    };
    if( blocked( car ) ) {
        return false;
    }
    for( const vehicle *other : here.get_cache_ref( from.z ).vehicle_list ) {
        if( other == &car || !other->realtime_pose ) {
            continue;
        }
        const auto pose = ground_vehicle_pose( *other );
        const auto box = vehicle_interest_offsets( *other, pose );
        if( pose.x + box.max.x >= std::min( from.x, to.x ) - 0.30 &&
            pose.x + box.min.x <= std::max( from.x, to.x ) + 0.30 &&
            pose.y + box.max.y >= std::min( from.y, to.y ) - 0.30 &&
            pose.y + box.min.y <= std::max( from.y, to.y ) + 0.30 && blocked( *other ) ) {
            return false;
        }
    }
    return true;
}

// Move along the open edge at walking speed. A rounded map-cell centre
// may be behind a pillar, even if the player is already in the doorway.
static bool walk_out_door( map &here, vehicle &veh, avatar &who, int seat, double dx, double dy )
{
    const auto mount = veh.part( seat ).mount;
    const auto center = mount_position( veh, seat );
    const auto r = axes( ground_vehicle_pose( veh ).heading );
    const double u = dx * r.c + dy * r.s;
    const double v = dy * r.c - dx * r.s;
    const point_rel_ms along( u > 0 ? 1 : -1, 0 );
    const point_rel_ms across( 0, v > 0 ? 1 : -1 );
    const bool longitudinal = std::abs( u ) > std::abs( v );
    point_rel_ms step = longitudinal ? along : across;
    if( !veh.parts_at_relative( mount + step, true ).empty() ) {
        // At 45 degrees a cardinal key points equally towards a post and the
        // exit. Don't let floating point rounding choose the post forever.
        step = longitudinal ? across : along;
        if( std::min( std::abs( u ), std::abs( v ) ) < .9 * std::max( std::abs( u ), std::abs( v ) ) ||
            !veh.parts_at_relative( mount + step, true ).empty() ) {
            return false;
        }
    }
    // The rotated doorway can end at a grid corner. Hand the body back
    // to foot collision only when the whole square can stand there.
    const auto clear_on_foot = [&]( world_position pos ) {
        for( const double a : { -.30, .30 } ) {
            for( const double b : { -.30, .30 } ) {
                const auto p = here.get_bub( rider_tile( { pos.x + a, pos.y + b, pos.z } ) );
                if( !here.inbounds( p ) || !here.passable( p ) ) {
                    return false;
                }
            }
        }
        return true;
    };
    const auto safe_tile = [&]( const tripoint_bub_ms &tile ) {
        return here.inbounds( tile ) && !here.has_flag( ter_furn_flag::TFLAG_SHARP, tile ) &&
               !here.has_flag( ter_furn_flag::TFLAG_ROUGH, tile ) && !here.can_see_trap_at( tile, who ) &&
               !who.is_dangerous_fields( here.field_at( tile ) ) &&
               ( here.supports_zlevels() || ( !here.is_open_air( tile ) &&
                 !here.has_flag( ter_furn_flag::TFLAG_NO_FLOOR, tile ) &&
                 !here.has_flag( ter_furn_flag::TFLAG_NO_FLOOR_WATER, tile ) ) );
    };
    const auto &offset = who.realtime_tile_position();
    const double x = who.pos_abs().x() + offset[0];
    const double y = who.pos_abs().y() + offset[1];
    const double outward_x = step.x() * r.c - step.y() * r.s;
    const double outward_y = step.x() * r.s + step.y() * r.c;
    const double progress = ( x - center.x ) * outward_x + ( y - center.y ) * outward_y;
    // At most one more half tile beyond the usual .90 landing. This only
    // selects a direction: each actual movement is still limited to a stride.
    for( int i = 0; i <= 10; ++i ) {
        const double reach = .90 + .05 * i;
        if( reach < progress ) {
            continue;
        }
        const world_position target{ center.x + reach * outward_x, center.y + reach * outward_y, center.z };
        const auto tile = here.get_bub( rider_tile( target ) );
        if( !safe_tile( tile ) || here.veh_at( tile ) || !clear_on_foot( target ) ) {
            continue;
        }
        const double distance = std::hypot( target.x - x, target.y - y );
        const double fraction = std::min( 1., std::hypot( dx, dy ) / std::max( distance, 1e-9 ) );
        const world_position next{ x + fraction * ( target.x - x ), y + fraction * ( target.y - y ), center.z };
        const auto dest = rider_tile( next );
        const auto next_tile = here.get_bub( dest );
        if( !safe_tile( next_tile ) || !passenger_step_clear( here, who, veh, seat,
                distance > 1.5 ? next : target ) ) {
            return false;
        }
        const double outside = ( next.x - center.x ) * outward_x + ( next.y - center.y ) * outward_y;
        if( outside >= .80 && !here.veh_at( next_tile ) && clear_on_foot( next ) ) {
            here.unboard_passenger( who, who.pos_bub( here ) );
        }
        if( dest != who.pos_abs() ) {
            who.setpos( here, next_tile, false );
        }
        who.set_realtime_tile_position( next.x - dest.x(), next.y - dest.y() );
        return true;
    }
    return false;
}

static world_position exit_landing( map &here, const vehicle &veh, const tripoint_bub_ms &tile )
{
    const auto part = here.veh_at( tile );
    const auto pos = here.get_abs( tile );
    if( part && &part->vehicle() == &veh ) {
        // Keep the body inside the selected cell when handing off to foot collision.
        auto center = mount_position( veh, part->part_index() );
        if( rider_tile( center ) == pos ) {
            center.x = std::clamp( center.x, pos.x() + .301, pos.x() + .699 );
            center.y = std::clamp( center.y, pos.y() + .301, pos.y() + .699 );
        }
        return center;
    }
    return { pos.x() + 0.5, pos.y() + 0.5, pos.z() };
}

void place_disembarked_rider( map &here, avatar &you, const vehicle &veh, const tripoint_bub_ms &tile )
{
    const auto pos = exit_landing( here, veh, tile );
    you.setpos( here, tile );
    you.set_realtime_tile_position( pos.x - you.pos_abs().x(), pos.y - you.pos_abs().y() );
}

static bool exit_clear_at_seat( map &here, const avatar &you, const vehicle &veh, int seat,
                                const tripoint_bub_ms &tile,
                                const world_position *landing = nullptr )
{
    // At a fractional saddle position the adjacent grid cell can contain
    // the saddle itself. Only sampled dismounts may look beyond it. The
    // full sweep below still caps the actual step at 1.5 tiles.
    const int grid_distance = square_dist( tile, you.pos_bub( here ) );
    if( !here.inbounds( tile ) || tile.z() != you.posz() ||
        grid_distance < 1 || grid_distance > ( landing && cycle_saddle( veh, seat ) ? 2 : 1 ) ||
        !here.passable( tile ) ||
        here.has_flag( ter_furn_flag::TFLAG_SHARP, tile ) ||
        here.has_flag( ter_furn_flag::TFLAG_ROUGH, tile ) || here.can_see_trap_at( tile, you ) ||
        you.is_dangerous_fields( here.field_at( tile ) ) ) {
        return false;
    }
    const auto part = here.veh_at( tile );
    if( part && ( &part->vehicle() != &veh || !open_passage( veh, part->mount_pos() ) ) ) {
        return false;
    }
    const auto center = mount_position( veh, seat );
    const auto r = axes( ground_vehicle_pose( veh ).heading );
    const auto to = landing ? *landing : exit_landing( here, veh, tile );
    return rider_tile( to ) == here.get_abs( tile ) && center.z == to.z &&
           !overlaps( to.x - center.x, to.y - center.y, r, 0.30 ) &&
           passenger_step_clear( here, you, veh, seat, to );
}

bool hand_cart( const vehicle &veh )
{
    return !veh.wheelcache.empty() && veh.get_points().size() == 1 &&
           !veh.is_appliance() && !veh.is_towed() && !veh.is_towing() &&
           veh.boarded_parts().empty() && !vehicle_in_motion( veh ) &&
           !veh.vertical_velocity && !veh.is_falling && !veh.is_flying_in_air();
}

// A narrow frame has no aisle. Rounding a rotated wheel into the rider's
// requested square should not trap the rider on the saddle. Try the closest
// safe direction on that side, with the same sweep as a driver's exit.
bool dismount_cycle( map &here, avatar &rider, vehicle &veh, double dx, double dy )
{
    if( !rider.in_vehicle || rider.controlling_vehicle || vehicle_in_motion( veh ) ||
        veh.vertical_velocity || veh.is_flying_in_air() || veh.wheelcache.empty() ||
        !supports_continuous_ground_motion( veh ) || ( !dx && !dy ) ) {
        return false;
    }
    const int seat = passenger_seat( veh, rider );
    // A narrow aisle still uses the normal walking and door-exit rules.
    if( seat < 0 || !veh.part( seat ).info().has_flag( "SEAT" ) ) {
        return false;
    }
    // A side basket widens the bike without adding a walkable aisle.
    // The swept step below still checks each basket on the chosen side.
    const bool saddle = cycle_saddle( veh, seat );
    if( !saddle ) {
        for( const auto &part : veh.get_all_parts() ) {
            if( !part.part().is_fake && part.mount_pos().y() != veh.part( seat ).mount.y() ) {
                return false;
            }
        }
    }
    const auto origin = rider.pos_bub( here );
    const auto &offset = rider.realtime_tile_position();
    const double length = std::hypot( dx, dy );
    const auto axis = axes( ground_vehicle_pose( veh ).heading );
    double best = -2;
    std::optional<world_position> exit;
    for( const auto &tile : here.points_in_radius( origin, saddle ? 2 : 1, 0 ) ) {
        if( tile == origin || here.veh_at( tile ) ) {
            continue;
        }
        // A rider can be a fraction of a square off center. At an angle the
        // center-to-center segment often clips a wheel, but a short side step
        // clears it. Keep the entire body (half width .30) inside its tile.
        const auto pos = here.get_abs( tile );
        for( double u : { .5, .301, .699 } ) {
            for( double v : { .5, .301, .699 } ) {
                const double x = tile.x() - origin.x() + u - offset[0];
                const double y = tile.y() - origin.y() + v - offset[1];
                const double distance = std::hypot( x, y );
                if( distance > 1.5 ) {
                    continue;
                }
                // Stay alongside this saddle where possible, so a reverse
                // step returns to the same seat on a tandem.
                const double along = saddle ? std::abs( x * axis.c + y * axis.s ) : 0.;
                const double score = ( dx * x + dy * y ) / ( length * distance ) -
                                     .1 * std::hypot( u - .5, v - .5 ) - .35 * along;
                const world_position candidate{ pos.x() + u, pos.y() + v, pos.z() };
                if( score > best && exit_clear_at_seat( here, rider, veh, seat, tile, &candidate ) ) {
                    best = score;
                    exit = candidate;
                }
            }
        }
    }
    if( !exit ) {
        return false;
    }
    here.unboard_vehicle( vpart_reference( veh, seat ), &rider, false );
    const auto dest = rider_tile( *exit );
    rider.setpos( here, here.get_bub( dest ) );
    rider.set_realtime_tile_position( exit->x - dest.x(), exit->y - dest.y() );
    return true;
}

bool passenger_exit_clear( map &here, const avatar &you, const vehicle &veh,
                           const tripoint_bub_ms &tile )
{
    if( !you.in_vehicle || you.controlling_vehicle || vehicle_in_motion( veh ) ||
        veh.vertical_velocity != 0 || veh.is_flying_in_air() || !supports_continuous_ground_motion( veh ) ) {
        return false;
    }
    const int seat = passenger_seat( veh, you );
    return seat >= 0 && exit_clear_at_seat( here, you, veh, seat, tile );
}

static std::optional<tripoint_bub_ms> driver_exit( map &here, const avatar &you,
        const vehicle &veh, int seat )
{
    const auto origin = you.pos_bub( here );
    const auto &offset = you.realtime_tile_position();
    std::optional<tripoint_bub_ms> best;
    double distance = std::numeric_limits<double>::infinity();
    for( const auto &tile : here.points_in_radius( origin, 1, 0 ) ) {
        const double step = std::hypot( tile.x() - origin.x() + 0.5 - offset[0],
                                        tile.y() - origin.y() + 0.5 - offset[1] );
        if( step < distance && exit_clear_at_seat( here, you, veh, seat, tile ) ) {
            best = tile;
            distance = step;
        }
    }
    return best;
}

bool can_reach_passenger_seat( map &here, const avatar &you, vehicle &veh, int index )
{
    if( you.in_vehicle || you.is_mounted() || !can_board_mount( here, veh, index, you.posz() ) ) {
        return false;
    }
    const auto selected = veh.bub_part_pos( here, index );
    // The native tile can be two cells away from an adjacent angled door.
    // The swept body check below limits the actual distance to 1.5 tiles.
    return here.inbounds( selected ) &&
           ( square_dist( selected, you.pos_bub( here ) ) <= 1 ||
             cycle_saddle( veh, index ) || walking_through_door( veh, index, you ) ) &&
           here.passable( selected ) &&
           passenger_step_clear( here, you, veh, index, mount_position( veh, index ) );
}

bool walk_onto_vehicle( map &here, avatar &you, double dx, double dy )
{
    const double stride = std::hypot( dx, dy );
    if( you.in_vehicle || you.is_mounted() || you.is_underwater() || you.is_hauling() ||
        you.get_grab_type() != object_type::NONE || !( stride > 0 && stride <= .500001 ) ||
        here.get_cache_ref( you.posz() ).vehicle_list.empty() ) {
        return false;
    }
    const auto &offset = you.realtime_tile_position();
    const double x = you.pos_abs().x() + offset[0];
    const double y = you.pos_abs().y() + offset[1];
    // Two adjacent saddles may be in reach. Prefer the one the player is
    // walking toward, independent of map iteration order.
    std::optional<vpart_reference> best_saddle;
    double best_error = std::numeric_limits<double>::infinity();
    const auto try_entry = [&]( const vpart_reference &part ) {
        vehicle &veh = part.vehicle();
        const int seat = part.part_index();
        const bool saddle = cycle_saddle( veh, seat );
        if( !saddle && !open_passage( veh, part.mount_pos() ) ) {
            return false;
        }
        const auto pose = ground_vehicle_pose( veh );
        if( !saddle && std::abs( std::remainder( pose.heading, 90.0 ) ) < .001 ) {
            return false;
        }
        const auto center = mount_position( veh, seat );
        const double distance = std::hypot( center.x - x, center.y - y );
        if( distance > ( saddle ? 1.5 : 1.2 ) || distance < .001 ||
            ( center.x - x ) * dx + ( center.y - y ) * dy < ( saddle ? .8 : .7 ) * distance * stride ||
            !can_reach_passenger_seat( here, you, veh, seat ) ) {
            return false;
        }
        const auto r = axes( pose.heading );
        const double forward = ( x - center.x ) * r.c + ( y - center.y ) * r.s;
        const double right = ( y - center.y ) * r.c - ( x - center.x ) * r.s;
        const auto outside = std::abs( forward ) > std::abs( right ) ?
                             point_rel_ms( forward > 0 ? 1 : -1, 0 ) :
                             point_rel_ms( 0, right > 0 ? 1 : -1 );
        if( !veh.parts_at_relative( part.mount_pos() + outside, true ).empty() ||
            !ensure_part_identity( veh, seat ) ) {
            return false;
        }
        // The nearer saddle can enter reach a step before the intended one.
        // For a side approach use where the walk crosses the bike's centreline.
        const double across = dy * r.c - dx * r.s;
        if( saddle && right * across < 0 && std::abs( across ) > .5 * stride ) {
            const double along = dx * r.c + dy * r.s;
            const double crossing = forward - right * along / across;
            if( std::abs( crossing ) > .5 ) {
                const auto next_mount = part.mount_pos() + point_rel_ms( crossing > 0 ? 1 : -1, 0 );
                if( cycle_saddle( veh, veh.part_with_feature( next_mount, VPFLAG_BOARDABLE, true ) ) ) {
                    return false;
                }
            }
        }
        // Snap onto the actual saddle. Leaving the rider on the threshold
        // can put them on the next mount after a turn.
        const double remaining = saddle ? 0. : std::max( 0., 1. - stride / distance );
        const auto next = rider_position( veh, seat, pose, { forward * remaining, right * remaining }, center.z );
        const auto dest = here.get_bub( rider_tile( next ) );
        if( !here.inbounds( dest ) || here.can_see_trap_at( dest, you ) ||
            you.is_dangerous_fields( here.field_at( dest ) ) ) {
            return false;
        }
        if( saddle ) {
            const double error = std::hypot( center.x - x - dx / stride, center.y - y - dy / stride );
            if( error < best_error ) {
                best_error = error;
                best_saddle = part;
            }
            return false;
        }
        here.board_vehicle( part.pos_bub( here ), &you );
        if( you.in_vehicle ) {
            project_rider( here, veh, seat, you, pose, { forward * remaining, right * remaining } );
            return true;
        }
        return false;
    };
    for( const auto &tile : here.points_in_radius( you.pos_bub( here ), 2, 0 ) ) {
        const auto part = here.veh_at( tile ).part_with_feature( VPFLAG_BOARDABLE, true );
        if( !part ) {
            continue;
        }
        if( try_entry( *part ) ) {
            return true;
        }
        // Two tandem saddles can also project onto one tile. Score both
        // against the actual stride, even when the cached seat is occupied.
        vehicle &veh = part->vehicle();
        if( cycle_saddle( veh, part->part_index() ) ) {
            const int other = overlapping_saddle( veh, part->part_index() );
            if( other >= 0 ) {
                try_entry( vpart_reference( veh, other ) );
            }
        }
    }
    if( !best_saddle ) {
        return false;
    }
    // Do not look the selected mount up by tile again.
    vehicle &veh = best_saddle->vehicle();
    occupy_seat( here, veh, best_saddle->part_index(), you, ground_vehicle_pose( veh ), {} );
    if( &you == &get_avatar() ) {
        g->update_map( you );
    }
    return true;
}

bool board_realtime_passenger( map &here, avatar &you, vehicle &veh, const tripoint_bub_ms &selected )
{
    const auto vp = here.veh_at( selected );
    const auto seat = vp.part_with_feature( VPFLAG_BOARDABLE, true );
    if( !seat || &seat->vehicle() != &veh ||
        !can_reach_passenger_seat( here, you, veh, seat->part_index() ) ) {
        return false;
    }
    here.board_vehicle( selected, &you );
    if( !you.in_vehicle ) {
        return false;
    }
    project_rider( here, veh, seat->part_index(), you, ground_vehicle_pose( veh ), {} );
    return true;
}

bool can_take_vehicle_controls( const avatar &you, map &here, const vehicle &veh )
{
    static const trait_id wayfarer( "WAYFARER" );
    if( you.is_dead_state() || you.in_sleep_state() || you.is_mounted() || you.has_trait( wayfarer ) ||
        !supports_continuous_ground_motion( veh ) || veh.is_locked || !veh.is_owned_by( you, true ) ||
        ( veh.is_flying_in_air() && ( !you.in_vehicle || !veh.can_control_in_air( you ) ) ) ) {
        return false;
    }
    // A second station on the same chassis does not confer a second driving slot.
    if( const Character *driver = veh.get_driver( here ); driver && driver != &you ) {
        return false;
    }
    const auto held = you.get_wielded_item();
    return !held || ( !held->is_two_handed( you ) && you.has_two_arms_lifting() &&
                      !you.worn_with_flag( flag_RESTRICT_HANDS ) );
}

void cancel_cruise( vehicle &veh )
{
    if( veh.realtime_cruise_controls ) {
        veh.cruise_velocity = 0;
        veh.realtime_cruise_controls = 0;
        veh.realtime_cruise_driver = character_id();
    }
}

static bool cruise_ready( const avatar &you, map &here, const vehicle &veh )
{
    return !you.activity && !you.is_dead_state() && !you.in_sleep_state() && !you.is_blind() &&
           you.getID().is_valid() && driven_vehicle( here, you ) == &veh && !veh.is_locked &&
           veh.engine_on && !veh.skidding && !veh.is_towed() && !veh.autopilot_on &&
           supports_continuous_ground_motion( veh ) && has_propulsion_support( here, veh );
}

bool change_cruise( const avatar &you, map &here, vehicle &veh, cruise_change change )
{
    if( !get_creature_tracker().continuous_projection() || driven_vehicle( here, you ) != &veh ) {
        return false;
    }
    if( change == cruise_change::cancel ) {
        cancel_cruise( veh );
        return true;
    }
    const int controls = driver_controls( you, veh );
    if( !cruise_ready( you, here, veh ) || !ensure_part_identity( veh, controls ) ) {
        return false;
    }
    const auto id = veh.part( controls ).realtime_part_id;
    if( veh.realtime_cruise_driver != you.getID() || veh.realtime_cruise_controls != id ) {
        // Manual driving has no target. Start from the current speed, not
        // an old setting left by another driver or an autopilot.
        veh.cruise_velocity = veh.velocity;
    }
    veh.realtime_cruise_driver = you.getID();
    veh.realtime_cruise_controls = id;
    veh.cruise_thrust( here, change == cruise_change::increase ? 400 : -400 );
    if( !veh.cruise_velocity ) {
        cancel_cruise( veh );
    }
    return true;
}

bool interact_with_vehicle_controls( avatar &you, map &here, const tripoint_abs_ms &target )
{
    if( vehicle *veh = driven_vehicle( here, you ) ) {
        cancel_cruise( *veh );
        const auto release_controls = [&] {
            you.controlling_vehicle = false;
            veh->stop_autodriving( false );
            add_msg( m_info, _( "You let go of the controls." ) );
        };
        if( vehicle_in_motion( *veh ) || veh->is_flying_in_air() || veh->vertical_velocity != 0 ||
            !supports_continuous_ground_motion( *veh ) ) {
            // Release the wheel without ejecting the passenger or forcing a skid.
            if( !veh->realtime_pose ) {
                veh->realtime_pose = ground_vehicle_pose( *veh );
            }
            release_controls();
            return true;
        }
        const int seat = passenger_seat( *veh, you );
        if( const auto exit = driver_exit( here, you, *veh, seat ) ) {
            // Stop control before unboarding so a parked vehicle does not skid.
            you.controlling_vehicle = false;
            veh->stop_autodriving( false );
            here.unboard_vehicle( vpart_reference( *veh, seat ), &you, false );
            place_disembarked_rider( here, you, *veh, *exit );
            if( &you == &get_avatar() ) {
                g->update_map( you );
            }
            return true;
        }
        // A driver in the middle of a bus must be able to walk to a door.
        release_controls();
        // A skewed bicycle may have no clear tile center. Use the same
        // sub-tile clearance check as a passenger stepping off the saddle.
        const auto axis = axes( ground_vehicle_pose( *veh ).heading );
        if( dismount_cycle( here, you, *veh, -axis.s, axis.c ) ) {
            if( &you == &get_avatar() ) {
                g->update_map( you );
            }
            return true;
        }
        add_msg( m_info, _( "There is no room to step out of this vehicle." ) );
        return true;
    }
    if( !here.inbounds( target ) ) {
        return false;
    }
    const auto selected = here.get_bub( target );
    const auto vp = here.veh_at( selected );
    vehicle *boarded = passenger_vehicle( here, you );
    if( ( you.in_vehicle ? !boarded : !vp ) || you.is_mounted() ||
        selected.z() != you.posz() || square_dist( you.pos_bub( here ), selected ) > 1 ||
        ( !you.in_vehicle && ( &you == &get_avatar() ? !you.sees( here, selected ) :
                                !here.sees( you.pos_bub( here ), selected, 1 ) ) ) ) {
        return false;
    }
    vehicle &veh = boarded ? *boarded : vp->vehicle();
    const auto entry = vp.part_with_feature( VPFLAG_BOARDABLE, true );
    const auto mount = boarded ? veh.part( passenger_seat( veh, you ) ).mount :
                       entry ? entry->mount_pos() : vp->mount_pos();
    if( veh.avail_part_with_feature( mount, "CONTROLS" ) < 0 ) {
        return false;
    }
    if( !can_take_vehicle_controls( you, here, veh ) ) {
        add_msg( m_info, _( "You can't take control of this vehicle right now." ) );
        return true;
    }
    if( !you.in_vehicle && !board_realtime_passenger( here, you, veh, selected ) ) {
        return true;
    }
    cancel_cruise( veh );
    if( veh.autopilot_on ) {
        veh.stop_autodriving();
    }
    you.controlling_vehicle = true;
    veh.skidding = false;
    if( !veh.engine_on ) {
        veh.start_engines( here, &you, true );
    }
    return true;
}

void restore_towing_links( map &here )
{
    std::vector<vehicle *> loaded;
    for( const auto &entry : here.get_vehicles() ) {
        loaded.push_back( entry.v );
    }
    restore_towing_links( here, loaded );
}

void restore_towing_links( map &here, const std::vector<vehicle *> &loaded )
{
    std::map<std::uint64_t, vehicle *> by_id;
    for( vehicle *veh : loaded ) {
        if( veh->realtime_entity_id ) {
            const auto result = by_id.emplace( veh->realtime_entity_id, veh );
            if( !result.second && result.first->second != veh ) {
                result.first->second = nullptr;
            }
        }
    }
    for( vehicle *veh : loaded ) {
        vehicle &trailer = *veh;
        auto &link = trailer.tow_data;
        if( link.get_towed_by() || link.get_towed() ) {
            continue;
        }
        vehicle *tower = nullptr;
        if( link.pending_tower_id ) {
            const auto found = by_id.find( link.pending_tower_id );
            if( found != by_id.end() ) {
                tower = found->second;
            }
        } else if( link.other_towing_point != tripoint_bub_ms::zero &&
                   here.inbounds( trailer.pos_abs() ) && here.inbounds( link.other_towing_point ) ) {
            // Legacy points are relative to the main map and cannot identify a
            // hitch for a remote trailer. Never fall back from a saved ID.
            const auto part = here.veh_at( link.other_towing_point );
            if( part ) {
                tower = &part->vehicle();
                const int index = tower->get_tow_part();
                if( index < 0 || tower->bub_part_pos( here, index ) != link.other_towing_point ) {
                    continue;
                }
            }
        }
        if( tower && tower != &trailer && !tower->tow_data.get_towed() &&
            !tower->tow_data.get_towed_by() && link.set_towing( tower, &trailer ) ) {
            link.other_towing_point = tripoint_bub_ms::zero;
        }
    }
}

struct cable_pull {
    double heading;
    double speed;
    bool sideways;
};

// Use the physical mount centres. Grid projection can move either end by a
// whole tile while both vehicles are still partway through the same stride.
static std::optional<cable_pull> tow_pull( map &here, vehicle &trailer, double dt )
{
    vehicle *tower = trailer.tow_data.get_towed_by();
    if( !tower || tower == &trailer || tower->tow_data.get_towed() != &trailer ||
        !supports_continuous_ground_motion( *tower ) || dt <= 0.0 ) {
        return std::nullopt;
    }
    const int front = tower->get_tow_part();
    const int rear = trailer.get_tow_part();
    if( front < 0 || rear < 0 || tower->part( front ).is_broken() || trailer.part( rear ).is_broken() ) {
        trailer.invalidate_towing( here, true );
        return std::nullopt;
    }
    const auto anchor = []( const vehicle &veh, int index ) {
        const auto pose = ground_vehicle_pose( veh );
        return part_footprint( pose, veh.part( index ).mount - veh.pivot_anchor[0], axes( pose.heading ) );
    };
    const auto a = anchor( *tower, front );
    const auto b = anchor( trailer, rear );
    const double dx = a.x - b.x;
    const double dy = a.y - b.y;
    const double dz = tower->abs_part_pos( front ).z() - trailer.abs_part_pos( rear ).z();
    const double length = std::hypot( dx, dy, dz );
    if( length >= 25.0 ) {
        add_msg( m_info, _( "A towing cable snaps off of %s." ), trailer.disp_name() );
        trailer.invalidate_towing( here, true );
        return std::nullopt;
    }
    const double tower_speed = std::abs( ground_vehicle_pose( *tower ).speed );
    if( length <= 8.0 + 1e-8 || tower_speed == 0.0 || ( dx == 0.0 && dy == 0.0 ) ) {
        return std::nullopt;
    }
    // Limit take-up to the stretched portion of the cable and the native
    // catch-up speed. Slack cable never pushes the trailer backwards.
    const double speed = std::min( ( length - 8.0 ) / ( tiles_per_second_per_velocity * dt ),
                                   tower_speed * ( length >= 12.0 ? 1.8 : 1.0 ) );
    const bool reverse = trailer.tow_data.tow_direction == TOW_BACK;
    const double heading = std::atan2( dy, dx ) / radians + ( reverse ? 180.0 : 0.0 );
    return cable_pull{ std::remainder( heading, 360.0 ), reverse ? -speed : speed,
                       trailer.tow_data.tow_direction == TOW_SIDE };
}

// Only supply controls. The same integrator advances the chassis, riders and fuel once.
static const zone_type_id patrol_zone( "VEHICLE_PATROL" );

static int pilot_controller( const Character &who, map &here, vehicle &veh )
{
    const Character *driver = veh.get_driver( here );
    if( !get_creature_tracker().continuous_projection() || !who.is_avatar() ||
        who.is_dead_state() || who.in_sleep_state() || ( driver && driver != &who ) ||
        !veh.realtime_entity_id || veh.is_locked || !veh.is_owned_by( who, true ) ||
        veh.is_towed() || veh.is_towing() || !supports_continuous_ground_motion( veh ) ||
        !vehicle_stationary_for_work( veh ) || !has_propulsion_support( here, veh ) ||
        veh.steering_effectiveness( here ) <= 0 ) {
        return -1;
    }
    for( const vpart_reference &part : veh.get_avail_parts( "AUTOPILOT" ) ) {
        if( veh.can_enable( here, part.part() ) && ensure_part_identity( veh, part.part_index() ) ) {
            return part.part_index();
        }
    }
    return -1;
}

bool program_autopilot( avatar &you, map &here, vehicle &veh, bool patrol )
{
    const int index = pilot_controller( you, here, veh );
    if( index < 0 || ( patrol && !zone_manager::get_manager().has_near(
                           patrol_zone, veh.pos_abs(), MAX_VIEW_DISTANCE ) ) ) {
        return false;
    }
    if( !veh.engine_on ) {
        if( you.activity ) {
            return false;
        }
        veh.start_engines( here, &you );
        return bind_engine_start( you, here, veh,
                                  patrol ? ignition_source::patrol : ignition_source::follow, index );
    }
    if( veh.get_driver( here ) == &you ) {
        you.controlling_vehicle = false;
    }
    cancel_cruise( veh );
    veh.stop_autodriving();
    veh.part( index ).enabled = true;
    veh.autopilot_on = true;
    veh.is_following = !patrol;
    veh.is_patrolling = patrol;
    veh.set_autopilot_waypoint( tripoint_abs_ms::zero );
    return true;
}

// A native ignition job may outlive its menu, move with the driver, or be
// saved during startup. Never resolve a live job by the old relative offset.
static const activity_id ignition_job( "ACT_START_ENGINES" );

static int remote_receiver( const Character &who, const vehicle &veh )
{
    for( const vpart_reference &part : veh.get_avail_parts( "REMOTE_CONTROLS" ) ) {
        if( rl_dist( part.pos_abs(), who.pos_abs() ) <= 40 ) {
            return part.part_index();
        }
    }
    return -1;
}

static bool panel_in_reach( const Character &who, const vehicle &veh, int station )
{
    if( station < 0 || station >= veh.part_count() ) {
        return false;
    }
    const vehicle_part &panel = veh.part( station );
    const auto at = veh.abs_part_pos( panel );
    return !panel.removed && !panel.is_fake && panel.is_available() &&
           panel.info().has_flag( "CONTROLS" ) && at.z() == who.posz() &&
           square_dist( at, who.pos_abs() ) <= 1;
}

bool bind_engine_start( Character &who, map &here, vehicle &veh, ignition_source source,
                        int station )
{
    player_activity &work = who.activity;
    if( work.id() != ignition_job || !get_creature_tracker().continuous_projection() ) {
        return false;
    }
    const auto reject = [&]() {
        who.cancel_activity();
        who.add_msg_if_player( m_info, _( "You can't take control of this vehicle right now." ) );
        return false;
    };
    const avatar *driver = who.as_avatar();
    if( !driver || !veh.realtime_entity_id || veh.engine_on || veh.is_locked ||
        work.values.empty() || who.is_dead_state() || who.in_sleep_state() ) {
        return reject();
    }
    const char *mode = "panel";
    switch( source ) {
        case ignition_source::driver:
            station = driver_controls( *driver, veh );
            mode = "driver";
            break;
        case ignition_source::remote:
            station = remote_receiver( who, veh );
            mode = "remote";
            break;
        case ignition_source::panel:
            if( !panel_in_reach( who, veh, station ) ) {
                return reject();
            }
            break;
        case ignition_source::follow:
            mode = "follow";
            break;
        case ignition_source::patrol:
            mode = "patrol";
            break;
    }
    if( !ensure_part_identity( veh, station ) ) {
        return reject();
    }
    const bool pilot = source == ignition_source::follow || source == ignition_source::patrol;
    const int seat = passenger_seat( veh, who );
    if( seat >= 0 && !ensure_part_identity( veh, seat ) ) {
        return reject();
    }
    work.placement = veh.abs_part_pos( station );
    work.coords = { who.pos_abs() };
    work.str_values = { pilot ? "realtime_autopilot" : "realtime_ignition",
                        std::to_string( veh.realtime_entity_id ),
                        std::to_string( veh.part( station ).realtime_part_id ), mode,
                        veh.get_owner().str(), seat < 0 ? "" : std::to_string( veh.part( seat ).realtime_part_id ) };
    for( int p : veh.engines ) {
        const auto &engine = veh.part( p );
        if( veh.is_engine_on( engine ) ) {
            if( !ensure_part_identity( veh, p ) ) {
                return reject();
            }
            work.str_values.push_back( std::to_string( engine.realtime_part_id ) );
            work.str_values.push_back( engine.info().id.str() );
            work.str_values.push_back( engine.fuel_current().str() );
        }
    }
    if( work.str_values.size() == 6 || pending_engine_start( who, here, work ) != &veh ) {
        return reject();
    }
    return true;
}

static bool same_engines( const vehicle &veh, const std::vector<std::string> &binding )
{
    size_t matched = 0;
    for( int p : veh.engines ) {
        const auto &engine = veh.part( p );
        if( !veh.is_engine_on( engine ) ) {
            continue;
        }
        // Parts may have been compacted or reordered during save/load.
        const auto id = std::to_string( engine.realtime_part_id );
        bool found = false;
        for( size_t i = 6; i + 2 < binding.size(); i += 3 ) {
            if( binding[i] == id && binding[i + 1] == engine.info().id.str() &&
                binding[i + 2] == engine.fuel_current().str() ) {
                found = true;
                break;
            }
        }
        if( !found ) {
            return false;
        }
        ++matched;
    }
    return matched > 0 && 6 + 3 * matched == binding.size();
}

vehicle *pending_engine_start( Character &who, map &here, const player_activity &work )
{
    const auto &saved = work.str_values;
    const avatar *driver = who.as_avatar();
    if( !get_creature_tracker().continuous_projection() || !driver || who.is_dead_state() ||
        who.in_sleep_state() || work.id() != ignition_job || saved.size() < 9 ||
        work.values.size() != 1 || work.coords.size() != 1 ) {
        return nullptr;
    }
    const std::string &mode = saved[3];
    const bool pilot = mode == "follow" || mode == "patrol";
    if( saved[0] != ( pilot ? "realtime_autopilot" : "realtime_ignition" ) ||
        work.values.front() != ( mode == "driver" ) ||
        ( remote_passenger( who.getID() ) == &who && mode != "driver" ) ) {
        return nullptr;
    }
    // A remote-control cache can be stale for the remainder of a calendar
    // turn. Resolve the saved ID in the loaded map before touching any parts.
    std::uint64_t id = 0;
    const auto end = saved[1].data() + saved[1].size();
    const auto parsed = std::from_chars( saved[1].data(), end, id );
    if( parsed.ec != std::errc() || parsed.ptr != end ) {
        return nullptr;
    }
    vehicle *car = here.realtime_vehicle_by_id( id );
    if( !car || car->engine_on || car->is_locked || car->get_owner().str() != saved[4] ) {
        return nullptr;
    }
    int station = -1;
    if( mode == "remote" ) {
        if( !g || g->remoteveh() != car ) {
            return nullptr;
        }
        station = remote_receiver( who, *car );
    } else {
        if( !saved[5].empty() ) {
            const int seat = passenger_seat( *car, who );
            if( !who.in_vehicle || seat < 0 || !car->part( seat ).is_available() ||
                std::to_string( car->part( seat ).realtime_part_id ) != saved[5] ) {
                return nullptr;
            }
        } else if( who.in_vehicle || who.pos_abs() != work.coords.front() ||
                   !here.inbounds( work.placement ) ) {
            return nullptr;
        }
        if( mode == "driver" ) {
            station = who.controlling_vehicle ? driver_controls( *driver, *car ) : -1;
        } else if( mode == "panel" ) {
            for( const auto &panel : car->get_avail_parts( "CONTROLS" ) ) {
                if( std::to_string( panel.part().realtime_part_id ) == saved[2] ) {
                    station = panel.part_index();
                    break;
                }
            }
            if( !panel_in_reach( who, *car, station ) ) {
                return nullptr;
            }
        } else if( pilot ) {
            station = pilot_controller( who, here, *car );
            if( mode == "patrol" && !zone_manager::get_manager().has_near(
                    patrol_zone, car->pos_abs(), MAX_VIEW_DISTANCE ) ) {
                return nullptr;
            }
        } else {
            return nullptr;
        }
        if( saved[5].empty() && ( station < 0 || car->abs_part_pos( station ) != work.placement ) ) {
            return nullptr;
        }
    }
    if( station < 0 || std::to_string( car->part( station ).realtime_part_id ) != saved[2] ||
        !same_engines( *car, saved ) ) {
        return nullptr;
    }
    const Character *other = car->get_driver( here );
    return other && other != &who ? nullptr : car;
}

bool apply_engine_settings( avatar &you, map &here, vehicle &veh, int station,
                            const std::vector<engine_setting> &settings )
{
    if( !get_creature_tracker().continuous_projection() ||
        here.realtime_vehicle_by_id( veh.realtime_entity_id ) != &veh ||
        veh.is_locked || you.is_dead_state() || you.in_sleep_state() || you.activity ||
        !panel_in_reach( you, veh, station ) || !ensure_part_identity( veh, station ) ||
        settings.empty() || settings.size() != veh.engines.size() ) {
        return false;
    }
    if( const Character *driver = veh.get_driver( here ); driver && driver != &you ) {
        return false;
    }
    // Validate the entire selection before changing any engine. The wheel may
    // stay open while a part breaks, fuel runs out or the parts list changes.
    bool any_enabled = false;
    bool restart = false;
    bool changed = false;
    for( size_t i = 0; i < settings.size(); ++i ) {
        const auto &next = settings[i];
        const auto &engine = veh.part( veh.engines[i] );
        if( engine.removed || !next.part || engine.realtime_part_id != next.part ) {
            return false;
        }
        any_enabled |= next.enabled && engine.is_available();
        if( next.enabled == engine.enabled && next.fuel == engine.fuel_current() ) {
            continue;
        }
        const auto &options = engine.info().engine_info->fuel_opts;
        if( !engine.is_available() || std::find( options.begin(), options.end(), next.fuel ) == options.end() ||
            ( next.enabled && !veh.is_perpetual_type( engine ) && !veh.fuel_left( here, next.fuel ) ) ) {
            return false;
        }
        changed = true;
        restart |= next.enabled;
    }
    if( !changed ) {
        return true;
    }
    if( veh.engine_on && ( restart || !any_enabled ) ) {
        veh.stop_engines( here );
    }
    for( size_t i = 0; i < settings.size(); ++i ) {
        auto &engine = veh.part( veh.engines[i] );
        if( engine.fuel_current() != settings[i].fuel ) {
            engine.fuel_set( settings[i].fuel );
        }
        engine.enabled = settings[i].enabled;
    }
    veh.refresh();
    if( restart ) {
        // Configuration selects engines. Only native ignition can start them.
        veh.start_engines( here, &you );
        return bind_engine_start( you, here, veh, ignition_source::panel, station );
    }
    return true;
}

enum class drive_state { moving, stopping, blocked };

struct auto_driver {
    avatar *you = nullptr; // A player route owns an activity. A vehicle program does not.
    drive_state state = drive_state::blocked;
    double dx = 0;
    double dy = 0;
    double limit = 0;
    double max_turn = 360.0;
};

static constexpr double corner_speed = 550.0;
static constexpr double velocity_per_kmh = 1.0 / ( tiles_per_second_per_velocity * 3.6 );

// The route is stored in reverse. A straight road may contain many intermediate
// overmap centres. Only brake for the first bend or the actual destination.
static double route_speed_limit( const avatar &you, double bearing, double remaining )
{
    const double requested = autodrive_kmh( you ) * velocity_per_kmh;
    // Reach corner speed before steering starts at 7.5 tiles. Reserve part of
    // the available braking force for the next simulation step and obstacles.
    constexpr double approach = 9.0;
    constexpr double deceleration = 0.7 * brake_rate;
    const double lookahead = approach + requested * requested * tiles_per_second_per_velocity /
                             ( 2.0 * deceleration );
    const auto &points = you.activity.coords;
    for( size_t i = points.size(); i > 1 && remaining < lookahead; --i ) {
        const auto segment = points[i - 2] - points[i - 1];
        const double next = std::atan2( segment.y(), segment.x() ) / radians;
        if( std::abs( std::remainder( next - bearing, 360.0 ) ) > 15.0 ) {
            break;
        }
        remaining += std::hypot( segment.x(), segment.y() );
        bearing = next;
    }
    const double space = std::max( 0.0, remaining - approach );
    return std::min( requested, std::sqrt( corner_speed * corner_speed +
                                          2.0 * deceleration * space / tiles_per_second_per_velocity ) );
}

static drive_state player_route( map &here, vehicle &veh, auto_driver &driver,
                                 const vehicle_pose &pose, const std::map<point_rel_ms, mount_step> &mounts,
                                 double stopping )
{
    avatar &you = *driver.you;
    auto &points = you.activity.coords;
    const auto anchor = veh.pos_abs();
    if( points.empty() || !drive_ready( here, you, veh ) || pose.speed < 0 ||
        points.back().z() != anchor.z() || !here.inbounds( points.back() ) ) {
        return drive_state::blocked;
    }
    const auto distance_to = [&]( const tripoint_abs_ms &p ) {
        return std::hypot( p.x() + 0.5 - pose.x, p.y() + 0.5 - pose.y );
    };
    // Start steering before the intersection. With 8 degrees per tile a healthy
    // chassis needs a little over seven tiles to make a quarter turn.
    if( points.size() > 1 && distance_to( points.back() ) <= 7.5 ) {
        points.pop_back();
        if( !you.omt_path.empty() ) {
            you.omt_path.pop_back();
        }
    }
    const auto goal = points.back();
    const double remaining = distance_to( goal );
    if( points.size() == 1 && veh.pos_abs_omt() == project_to<coords::omt>( goal ) &&
        ( remaining <= 2.0 + stopping || !you.activity.values.empty() ) ) {
        // Latch the final brake across ticks and saves. Discrete braking can
        // stop slightly short of the continuous stopping distance.
        you.activity.values = { 1 };
        return drive_state::stopping;
    }
    // Check the leading edge, as in native autodrive. A blind corner, darkness
    // or a blocked windscreen must not let the controller navigate by map data.
    if( mounts.empty() ) {
        return drive_state::blocked;
    }
    const auto forward = axes( pose.heading );
    const int front = mounts.rbegin()->first.x();
    bool visible = false;
    for( auto it = mounts.rbegin(); it != mounts.rend() && it->first.x() == front; ++it ) {
        const auto edge = part_footprint( pose, it->first - veh.pivot_anchor[0], forward );
        const auto tile = here.get_bub( tripoint_abs_ms(
                                            static_cast<int>( std::floor( edge.x + forward.c ) ),
                                            static_cast<int>( std::floor( edge.y + forward.s ) ), anchor.z() ) );
        if( here.inbounds( tile ) && you.sees( here, tile ) ) {
            visible = true;
            break;
        }
    }
    if( !visible ) {
        return drive_state::blocked;
    }
    driver.dx = goal.x() + 0.5 - pose.x;
    driver.dy = goal.y() + 0.5 - pose.y;
    return drive_state::moving;
}

static drive_state plan_drive_step( map &here, vehicle &veh, auto_driver &driver, const vehicle_pose &pose,
                                    movement_intent &input, const std::map<point_rel_ms, mount_step> &mounts,
                                    const std::set<const Creature *> &riders, const std::vector<vehicle_obstacle> &other_parts,
                                    double radius, double stopping, double ahead, double &speed_limit )
{
    if( driver.you ) {
        const auto state = player_route( here, veh, driver, pose, mounts, stopping );
        if( state != drive_state::moving ) {
            return state;
        }
    }
    const auto anchor = veh.pos_abs();
    const double remaining = std::hypot( driver.dx, driver.dy );
    const double bearing = std::atan2( driver.dy, driver.dx ) / radians;
    const double error = std::remainder( bearing - pose.heading, 360.0 );
    if( driver.you ? std::abs( error ) > 110.0 || pose.speed > autodrive_max_kmh * velocity_per_kmh :
        stopping > 6.0 ) {
        return drive_state::blocked;
    }
    const double steering = 8.0 * std::clamp( veh.steering_effectiveness( here ), 0.0f, 1.0f );
    speed_limit = veh.safe_velocity( here );
    if( driver.you ) {
        speed_limit = std::min( speed_limit, std::abs( error ) > 15.0 ? corner_speed :
                                route_speed_limit( *driver.you, bearing, remaining ) );
    } else {
        speed_limit = std::min( { speed_limit, driver.limit,
                                 std::abs( error ) > 15.0 || remaining < 9.0 ? corner_speed : 1100.0 } );
    }
    const int preferred = std::abs( error ) <= 1.0 ? 0 : ( error > 0 ? 1 : -1 );
    // Sweep the real mount footprints along the intended arc. Preview copies
    // only the mount projections and never calls the damage/commit path.
    const auto clear_arc = [&]( int direction ) {
        auto projected = mounts;
        std::vector<Creature *> occupants;
        vehicle_pose probe = pose;
        const double turn = direction * steering;
        double turn_left = driver.you && direction == preferred ? std::abs( error ) : 360.0;
        const int steps = static_cast<int>( std::ceil( ahead * ( 1.0 + std::abs( turn ) * radians * radius ) / 0.2 ) );
        const double ds = ahead / steps;
        auto origin = anchor;
        for( int i = 0; i < steps; ++i ) {
            const auto before = probe;
            const double delta = std::copysign( std::min( std::abs( turn * ds ), turn_left ), turn );
            turn_left -= std::abs( delta );
            const rotation r = axes( probe.heading + 0.5 * delta );
            probe.heading += delta;
            probe.x += r.c * ds;
            probe.y += r.s * ds;
            origin = on_entering_tile( here, origin, projected_origin( probe, origin.z() ).xy() );
            if( origin.z() != anchor.z() ||
                find_contact( here, veh, before, probe, origin, projected, riders, other_parts, occupants ) ) {
                return false;
            }
            for( auto &entry : projected ) {
                if( entry.second.next.z() != anchor.z() ) {
                    return false;
                }
                entry.second.previous = entry.second.next;
            }
        }
        return true;
    };
    const int side = error >= 0.0 ? 1 : -1;
    // Disabling the optional preview never disables the physical sweep.
    if( ( !driver.you && !veh.precollision_on ) || clear_arc( preferred ) ) {
        input.x = preferred;
        if( driver.you ) {
            driver.max_turn = std::abs( error );
        }
    } else if( driver.you && pose.speed > 1100.0 ) {
        // Brake on the current heading before considering a low-speed detour.
        return drive_state::blocked;
    } else if( preferred && clear_arc( 0 ) ) {
        input.x = 0;
    } else if( !preferred && clear_arc( side ) ) {
        input.x = side;
    } else if( std::abs( error ) < 45.0 && clear_arc( -side ) ) {
        input.x = -side;
    } else {
        return drive_state::blocked;
    }
    input.brake = pose.speed > speed_limit + ( driver.you ? 0.0 : 100.0 );
    input.y = pose.speed < speed_limit ? -1 : 0;
    return drive_state::moving;
}

// Short-lived authority state. A removed chassis cannot transfer its impulse
// to another vehicle with the same address or persistent ID.
struct shove_turn {
    safe_reference<vehicle> chassis;
    double degrees;
};
static std::vector<shove_turn> shove_turns;

void set_shove_turn( vehicle &veh, double lever )
{
    shove_turns.erase( std::remove_if( shove_turns.begin(), shove_turns.end(),
    [&]( const shove_turn &entry ) {
        return !entry.chassis || entry.chassis.get() == &veh || !entry.chassis->skidding;
    } ), shove_turns.end() );
    if( lever != 0 && std::isfinite( lever ) ) {
        shove_turns.push_back( { veh.get_safe_reference(), std::clamp( lever * 4.0, -12.0, 12.0 ) } );
    }
}

static double take_shove_turn( vehicle &veh, double distance )
{
    for( auto it = shove_turns.begin(); it != shove_turns.end(); ++it ) {
        if( it->chassis.get() == &veh ) {
            const double limit = std::abs( distance ) * 8.0;
            const double step = std::clamp( it->degrees, -limit, limit );
            it->degrees -= step;
            if( !veh.skidding || distance == 0 || it->degrees == 0 ) {
                shove_turns.erase( it );
            }
            return veh.skidding ? step : 0.0;
        }
    }
    return 0.0;
}

// The native wheel probes use track bearings in 45 degree increments. Test
// those bearings, not the interpolated body angle, and retain the native
// minimum axle support and track direction rules at points and curves.
static double rail_bearing( map &here, const vehicle &veh, double heading, int steer )
{
    const double straight = std::round( heading / 45.0 ) * 45.0;
    const auto score = [&]( double bearing ) {
        int wheels = 0;
        int axis = 0;
        veh.precalculate_vehicle_turning( here, units::from_degrees( bearing ), true,
                                          ter_furn_flag::TFLAG_RAIL, wheels, axis );
        return veh.is_wheel_state_correct_to_turn_on_rails( wheels,
                static_cast<int>( veh.rail_wheelcache.size() ), axis ) ? wheels : 0;
    };
    const double branch = straight + ( steer > 0 ? 45.0 : -45.0 );
    const int preferred = score( branch );
    if( steer && preferred ) {
        return branch;
    }
    const int forward = score( straight );
    if( forward == static_cast<int>( veh.rail_wheelcache.size() ) ) {
        return straight;
    }
    const double opposite = 2.0 * straight - branch;
    const int other = score( opposite );
    if( forward >= std::max( preferred, other ) ) {
        return straight;
    }
    return preferred >= other ? branch : opposite;
}

static bool step_ground_vehicle( map &here, vehicle &veh, movement_intent input,
                                 std::chrono::milliseconds elapsed, bool driver_ready,
                                 auto_driver *automatic = nullptr )
{
    vehicle_pose pose = ground_vehicle_pose( veh );
    const bool airborne = veh.is_flying_in_air();
    if( !airborne && !veh.floating.empty() && ( driver_ready || pose.speed != 0.0 ) ) {
        const swap_map context( here );
        veh.check_falling_or_floating();
    }
    if( !supports_continuous_ground_motion( veh ) ) {
        return false;
    }
    const double dt = std::chrono::duration<double>( elapsed ).count();
    std::map<point_rel_ms, mount_step> mounts;
    tripoint_abs_ms origin = veh.pos_abs();
    double radius = 1.0;
    std::set<const Creature *> riders;
    std::vector<vehicle_obstacle> other_parts;
    const auto prepare_sweep = [&]( double reach ) {
        int min_z = origin.z();
        int max_z = origin.z();
        for( const vpart_reference &vp : veh.get_all_parts_with_fakes() ) {
            const vehicle_part &part = vp.part();
            if( !part.removed && !part.is_fake ) {
                const auto pos = veh.abs_part_pos( part );
                const auto [mount, new_mount] = mounts.try_emplace( part.mount,
                                                mount_step{ static_cast<int>( vp.part_index() ), pos, pos } );
                if( part.enabled && ( vp.has_feature( "PLANTER" ) || vp.has_feature( "SCOOP" ) ||
                                      vp.has_feature( "REAPER" ) || vp.has_feature( "TRANSFORM_TERRAIN" ) ) ) {
                    mount->second.has_implement = true;
                }
                min_z = std::min( min_z, pos.z() );
                max_z = std::max( max_z, pos.z() );
                if( new_mount ) {
                    const auto local = part.mount - veh.pivot_anchor[0];
                    radius = std::max( radius, std::hypot( local.x(), local.y() ) + 1.0 );
                }
            }
        }
        for( const auto &rider : veh.get_riders( true ) ) {
            if( rider.psg ) {
                riders.insert( rider.psg );
            }
        }
        const double nearby = radius + reach + vehicle_contact_reach;
        std::set<vehicle *> checked_vehicles;
        for( int z = min_z - 2; z <= max_z + 2; ++z ) {
            if( !here.inbounds_z( z ) ) {
                continue;
            }
            for( vehicle *other : here.get_cache_ref( z ).vehicle_list ) {
                if( other == &veh || !checked_vehicles.insert( other ).second ||
                    !supports_continuous_ground_motion( *other ) ) {
                    continue;
                }
                const vehicle_pose other_pose = ground_vehicle_pose( *other );
                // Reject distant chassis before walking every mount in a city.
                const auto bounds = vehicle_interest_offsets( *other, other_pose );
                if( other_pose.x + bounds.max.x < pose.x - nearby ||
                    other_pose.x + bounds.min.x > pose.x + nearby ||
                    other_pose.y + bounds.max.y < pose.y - nearby ||
                    other_pose.y + bounds.min.y > pose.y + nearby ) {
                    continue;
                }
                const rotation r = axes( other_pose.heading );
                std::set<point_rel_ms> checked;
                for( const vpart_reference &vp : other->get_all_parts_with_fakes() ) {
                    const vehicle_part &part = vp.part();
                    if( !part.removed && !part.is_fake && checked.insert( part.mount ).second ) {
                        const chassis_tile tile = part_footprint( other_pose, part.mount - other->pivot_anchor[0], r );
                        if( std::abs( tile.x - pose.x ) < nearby && std::abs( tile.y - pose.y ) < nearby ) {
                            other_parts.push_back( { tile, other, static_cast<int>( vp.part_index() ), vp.pos_abs().z(),
                                                     other_parts.size() } );
                        }
                    }
                }
            }
        }
        std::sort( other_parts.begin(), other_parts.end(), []( const vehicle_obstacle & a,
        const vehicle_obstacle & b ) {
            return a.search_key() < b.search_key();
        } );
    };
    double speed_limit = 0.0;
    if( automatic ) {
        const double stopping = pose.speed * pose.speed * tiles_per_second_per_velocity / ( 2 * brake_rate );
        const double step = std::abs( pose.speed ) * tiles_per_second_per_velocity * dt;
        // Include travel and growth in braking distance during this tick. The
        // vehicle broad phase must cover the same arc as terrain and creatures.
        const double ahead = std::max( 2.75, stopping + 1.25 + ( automatic->you ? 2.0 * step : 0.0 ) );
        prepare_sweep( std::max( { 8.0, step, ahead } ) );
        automatic->state = plan_drive_step( here, veh, *automatic, pose, input, mounts, riders,
                                            other_parts, radius, stopping, ahead, speed_limit );
        if( automatic->state != drive_state::moving ) {
            input.brake = true;
        }
    }
    const auto pull = tow_pull( here, veh, dt );
    // The spectator is not the driver, so its staged car arrives through
    // the coasting path. Use the same powered cruise and collision physics.
#if defined(TILES) && defined(ENABLE_FP3D)
    const bool demo_cruise = fp3d_menu::cruise_vehicle.get() == &veh;
#else
    constexpr bool demo_cruise = false;
#endif
    const bool driving = ( driver_ready || demo_cruise ) && veh.engine_on && !veh.skidding && !pull;
    const bool cruise = driving && !automatic && ( veh.realtime_cruise_controls || demo_cruise ) &&
                        veh.cruise_velocity;
    const double target = cruise ? static_cast<double>( veh.cruise_velocity ) : 0.0;
    const int throttle = cruise ? ( target > 0.0 ? 1 : -1 ) : driving ? -input.y : 0;
    const int speed = static_cast<int>( std::abs( pose.speed ) );
    double acceleration = 0.0;
    if( airborne ) {
        if( throttle && veh.is_rotorcraft( here ) ) {
            acceleration = std::max( 0, veh.rotor_acceleration( here, true, speed ) );
        }
    } else if( throttle && veh.is_watercraft() && veh.can_float( here ) ) {
        acceleration = std::max( 0, veh.water_acceleration( here, true, speed ) );
    } else if( throttle && !veh.is_in_water( true ) && veh.valid_wheel_config( here ) ) {
        acceleration = std::max( 0, veh.ground_acceleration( here, true, speed ) ) *
                       std::max( 0.0f, veh.k_traction( here, here.vehicle_wheel_traction( veh ) ) );
    }
    if( input.brake || ( throttle != 0 && throttle * pose.speed < 0 ) ) {
        const double floor_speed = automatic && automatic->you && automatic->state == drive_state::moving ?
                                   speed_limit : 0.0;
        pose.speed = std::copysign( std::max( floor_speed, std::abs( pose.speed ) - brake_rate * dt ), pose.speed );
    } else if( cruise && std::abs( pose.speed ) > std::abs( target ) ) {
        pose.speed = std::copysign( std::max( std::abs( target ),
                                             std::abs( pose.speed ) - brake_rate * dt ), target );
    } else if( cruise && acceleration > 0.0 ) {
        // Spend only the fraction of this step needed for propulsion. The
        // rest coasts, so at the set point the engine just offsets drag.
        const int drag = std::max( 100, veh.slowdown( here, static_cast<int>( std::abs( pose.speed ) ) ) );
        const double demand = std::abs( target ) - std::abs( pose.speed ) + drag * dt;
        const double powered = demand / ( acceleration + drag );
        const auto billed = std::lround( std::min( dt, powered ) * 1000.0 );
        veh.consume_realtime_drive( here, static_cast<int>( billed ) );
        pose.speed = powered <= dt ? target : pose.speed + throttle * acceleration * dt;
    } else if( throttle && acceleration > 0.0 ) {
        veh.consume_realtime_drive( here, static_cast<int>( elapsed.count() ) );
        pose.speed += throttle * acceleration * dt;
        if( automatic ) {
            pose.speed = std::min( pose.speed, speed_limit );
        }
        pose.speed = std::clamp( pose.speed, -static_cast<double>( std::abs( veh.max_reverse_velocity( here ) ) ),
                                 static_cast<double>( std::max( 0, veh.max_velocity( here ) ) ) );
    } else if( !pull && pose.speed != 0.0 ) {
        const int drag = veh.slowdown( here, static_cast<int>( std::abs( pose.speed ) ) );
        pose.speed = std::copysign( std::max( 0.0, std::abs( pose.speed ) - std::max( 100, drag ) * dt ),
                                   pose.speed );
    }
    if( pull ) {
        pose.speed = pull->speed;
        veh.skidding = pull->sideways;
        if( veh.skidding ) {
            veh.move.init( units::from_degrees( pull->heading ) );
        }
    }
    const double distance = pose.speed * tiles_per_second_per_velocity * dt;
    // A paddle, propeller or rotor can turn even at zero forward speed.
    // Use the normal swept footprint and rider displacement for pivots too.
    const bool helm = driving && !automatic && input.x && !input.brake &&
                      ( airborne ? veh.is_rotorcraft( here ) : veh.is_watercraft() && veh.can_float( here ) );
    double rotation_step = distance * 8.0;
    if( helm && std::abs( rotation_step ) < 25.0 * dt &&
        ( acceleration > 0.0 || ( airborne ? veh.rotor_acceleration( here, true, speed ) :
                                   veh.water_acceleration( here, true, speed ) ) > 0 ) ) {
        rotation_step = ( distance < 0.0 ? -25.0 : 25.0 ) * dt;
        if( !throttle ) {
            veh.consume_realtime_drive( here, static_cast<int>( elapsed.count() ) );
        }
    }
    double turn = driving ? input.x * rotation_step *
                  std::clamp( veh.steering_effectiveness( here ), 0.0f, 1.0f ) : 0.0;
    if( automatic && automatic->you ) {
        turn = std::clamp( turn, -automatic->max_turn, automatic->max_turn );
    }
    std::optional<double> track;
    if( !airborne && distance != 0 && !pull && !veh.skidding && veh.can_use_rails( here ) ) {
        track = rail_bearing( here, veh, pose.heading, driving ? input.x : 0 );
        const double limit = 45.0 * std::abs( distance );
        turn = std::clamp( std::remainder( *track - pose.heading, 360.0 ), -limit, limit );
    }
    if( !shove_turns.empty() ) {
        turn += take_shove_turn( veh, pull ? 0.0 : distance );
    }
    if( pull ) {
        const double limit = std::abs( distance ) * 8.0;
        turn = pull->sideways ? 0.0 : std::clamp( std::remainder( pull->heading - pose.heading, 360.0 ),
                -limit, limit );
    }
    if( distance == 0.0 && turn == 0.0 ) {
        veh.velocity = 0;
        veh.skidding = false;
        veh.move = veh.face;
        if( veh.realtime_pose ) {
            veh.realtime_pose->speed = 0.0;
        }
        return true;
    }
    if( !automatic ) {
        prepare_sweep( std::abs( distance ) );
    }
    const int substeps = std::max( 1, static_cast<int>( std::ceil(
                                      ( std::abs( distance ) + std::abs( turn ) * radians * radius ) / 0.2 ) ) );
    std::optional<vehicle_contact> contact;
    std::vector<vehicle::implement_step> path;
    std::vector<Creature *> occupants;
    for( int i = 0; i < substeps; ++i ) {
        const double heading = veh.skidding ? to_degrees( veh.move.dir() ) :
                               pose.heading + turn / ( 2 * substeps );
        const rotation r = axes( pull ? pull->heading : track.value_or( heading ) );
        vehicle_pose next = pose;
        next.heading = std::remainder( pose.heading + turn / substeps, 360.0 );
        next.x += r.c * distance / substeps;
        next.y += r.s * distance / substeps;
        auto next_origin = on_entering_tile( here, origin, projected_origin( next, origin.z() ).xy(), airborne );
        contact = find_contact( here, veh, pose, next, next_origin, mounts, riders, other_parts, occupants );
        // Along a bank the bow or stern may be unable to swing out, while
        // propulsion parallel to the bank is still possible. Retry this
        // substep without yaw. Never skip the hull or occupant sweep.
        if( contact && helm && distance != 0.0 && turn != 0.0 && !contact->other &&
            !contact->creature && here.inbounds( here.get_bub( contact->tile ) ) ) {
            vehicle_pose straight = pose;
            const rotation forward = axes( pose.heading );
            straight.x += forward.c * distance / substeps;
            straight.y += forward.s * distance / substeps;
            const auto slid = on_entering_tile( here, origin, projected_origin( straight, origin.z() ).xy(), airborne );
            if( !find_contact( here, veh, pose, straight, slid, mounts, riders, other_parts, occupants ) ) {
                next = straight;
                next_origin = slid;
                contact.reset();
            }
        }
        if( contact ) {
            break;
        }
        pose = next;
        origin = next_origin;
        // Never record speculative steering or a partially checked collision step.
        // Keep absolute positions across any map recentering during displacement.
        vehicle::implement_step *entered = nullptr;
        for( auto &[local, mount] : mounts ) {
            if( mount.has_implement && mount.previous != mount.next ) {
                if( !entered ) {
                    entered = &path.emplace_back();
                }
                entered->emplace( local, mount.next );
            }
            mount.previous = mount.next;
        }
    }
    veh.velocity = static_cast<int>( std::lround( pose.speed ) );
    if( !project_parts( here, veh, pose, origin, mounts, path ) ) {
        cancel_cruise( veh );
        veh.velocity = 0;
        veh.realtime_pose.reset();
        return false;
    }
    if( contact ) {
        if( automatic && !automatic->you ) {
            automatic->state = drive_state::blocked;
        }
        take_shove_turn( veh, 0.0 );
        resolve_contact( here, veh, *contact );
        if( veh.realtime_pose ) {
            veh.realtime_pose->speed = veh.velocity;
        }
    }
    return true;
}

bool step_vehicle( avatar &you, map &here, vehicle &veh, const movement_intent &input,
                   std::chrono::milliseconds elapsed )
{
    if( veh.autopilot_on && you.controlling_vehicle && get_creature_tracker().continuous_projection() ) {
        veh.stop_autodriving();
    }
    if( veh.realtime_cruise_controls ) {
        const int controls = driver_controls( you, veh );
        if( input.y || input.brake || controls < 0 || !veh.cruise_velocity ||
            !get_creature_tracker().continuous_projection() || !cruise_ready( you, here, veh ) ||
            veh.realtime_cruise_driver != you.getID() ||
            veh.part( controls ).realtime_part_id != veh.realtime_cruise_controls ) {
            cancel_cruise( veh );
        } else {
            const int limit = veh.cruise_velocity > 0 ? std::max( 0, veh.max_velocity( here ) ) :
                              std::abs( veh.max_reverse_velocity( here ) );
            veh.cruise_velocity = std::clamp( veh.cruise_velocity, -limit, limit );
            if( !veh.cruise_velocity ) {
                cancel_cruise( veh );
            }
        }
    }
    if( you.activity.id() != autodrive_job || !get_creature_tracker().continuous_projection() ) {
        return step_ground_vehicle( here, veh, input, elapsed, you.controlling_vehicle && !you.activity );
    }
    const int controls = driver_controls( you, veh );
    const auto &binding = you.activity.str_values;
    if( input.x || input.y || input.brake || driven_vehicle( here, you ) != &veh ||
        controls < 0 || binding.size() != 3 || binding[0] != "realtime_drive" ||
        binding[1] != std::to_string( veh.realtime_entity_id ) ||
        binding[2] != std::to_string( veh.part( controls ).realtime_part_id ) ||
        you.activity.placement != veh.pos_abs() ) {
        you.cancel_activity();
        return step_ground_vehicle( here, veh, input, elapsed, you.controlling_vehicle );
    }
    auto_driver automatic{ &you };
    const auto chassis = veh.get_safe_reference();
    const bool ok = step_ground_vehicle( here, veh, {}, elapsed, true, &automatic );
    if( you.activity.id() != autodrive_job ) {
        return ok; // A collision or injury has already interrupted the driver.
    }
    if( !ok || !chassis || !you.controlling_vehicle || chassis->skidding ) {
        you.cancel_activity();
        return ok;
    }
    you.activity.placement = chassis->pos_abs();
    if( ground_vehicle_pose( *chassis ).speed == 0.0 ) {
        if( automatic.state == drive_state::stopping ) {
            you.omt_path.clear();
            you.activity = player_activity();
            get_event_bus().send<event_type::character_finished_activity>( you.getID(), autodrive_job, false );
            you.add_msg_if_player( m_info, _( "You have reached your destination." ) );
        } else {
            you.cancel_activity();
        }
    }
    return ok;
}

static bool vehicle_program( const vehicle &veh )
{
    return veh.autopilot_on && ( veh.is_following || veh.is_patrolling );
}

static bool plan_patrol( map &here, vehicle &veh, const vehicle_pose &pose, auto_driver &driver )
{
    const auto origin = veh.pos_abs();
    auto goal = veh.get_autopilot_waypoint();
    const auto &zones = zone_manager::get_manager();
    if( goal == tripoint_abs_ms::zero || goal.z() != origin.z() ||
        !here.inbounds( goal ) || !zones.has( patrol_zone, goal ) || rl_dist( origin, goal ) <= 3 ) {
        // Only scan when a waypoint changes. Choose an actual zone tile,
        // with stable tie breaking regardless of the unordered set's layout.
        int farthest = 3;
        goal = tripoint_abs_ms::zero;
        for( const auto &tile : zones.get_near( patrol_zone, origin, MAX_VIEW_DISTANCE ) ) {
            if( tile.z() != origin.z() || !here.inbounds( tile ) || tile == tripoint_abs_ms::zero ) {
                continue;
            }
            const int distance = rl_dist( origin, tile );
            if( distance > farthest || ( distance == farthest && distance > 3 && tile < goal ) ) {
                farthest = distance;
                goal = tile;
            }
        }
        if( goal == tripoint_abs_ms::zero ) {
            return false;
        }
        veh.set_autopilot_waypoint( goal );
    }
    driver.dx = goal.x() + 0.5 - pose.x;
    driver.dy = goal.y() + 0.5 - pose.y;
    driver.limit = 400;
    return true;
}

static void step_program( map &here, vehicle &veh, std::chrono::milliseconds elapsed,
                          const avatar *leader )
{
    const vehicle_pose pose = ground_vehicle_pose( veh );
    const auto brake = [&]() {
        if( pose.speed != 0.0 ) {
            movement_intent input;
            input.brake = true;
            step_ground_vehicle( here, veh, input, elapsed, false );
        }
    };
    // Native battery processing switches off power consumers on depletion.
    const auto controllers = veh.get_enabled_parts( "AUTOPILOT" );
    if( !veh.engine_on || veh.is_locked || veh.is_towed() || veh.is_towing() ||
        veh.skidding || veh.is_flying_in_air() || pose.speed < 0 || controllers.begin() == controllers.end() ||
        !supports_continuous_ground_motion( veh ) || !has_propulsion_support( here, veh ) ||
        veh.steering_effectiveness( here ) <= 0 || veh.get_driver( here ) ||
        veh.is_following == veh.is_patrolling ) {
        veh.stop_autodriving();
        brake();
        return;
    }
    auto_driver driver;
    if( veh.is_following ) {
        if( !leader || leader->is_dead_state() || leader->posz() != veh.pos_abs().z() ||
            !here.inbounds( leader->pos_abs() ) || !veh.is_owned_by( *leader, true ) ) {
            veh.stop_autodriving();
            brake();
            return;
        }
        const auto &offset = leader->realtime_tile_position();
        driver.dx = leader->pos_abs().x() + offset[0] - pose.x;
        driver.dy = leader->pos_abs().y() + offset[1] - pose.y;
        const int front = veh.cached_mount_bounds().p2.x() - veh.pivot_anchor[0].x();
        const double gap = std::max( 7, front + 4 );
        const double stopping = pose.speed * pose.speed * tiles_per_second_per_velocity / ( 2 * brake_rate );
        if( leader->in_vehicle || std::hypot( driver.dx, driver.dy ) <= gap +
            ( pose.speed == 0 ? 1.0 : stopping ) ) {
            brake();
            return;
        }
        driver.limit = 400.0 * leader->current_movement_mode()->move_speed_mult();
    } else if( !plan_patrol( here, veh, pose, driver ) ) {
        veh.stop_autodriving();
        brake();
        return;
    }
    const auto chassis = veh.get_safe_reference();
    const bool ok = step_ground_vehicle( here, veh, {}, elapsed, true, &driver );
    if( chassis && ( !ok || driver.state == drive_state::blocked || chassis->skidding ||
                     ground_vehicle_pose( *chassis ).speed == 0.0 ) ) {
        chassis->stop_autodriving();
    }
}

// A submap owner need not have the neighbouring collision tiles loaded.
// Choose the same view for a chassis in every overlapping simulation pass.
static bool coasting_view( map &here, const vehicle &veh )
{
    const auto origin = veh.pos_abs();
    if( !active_regions().empty() && !veh.is_on_ramp ) {
        const auto bounds = veh.cached_mount_bounds();
        const auto pivot = veh.pivot_anchor[0];
        const int radius = 2 + std::max( std::abs( bounds.p1.x() - pivot.x() ),
                                         std::abs( bounds.p2.x() - pivot.x() ) ) +
                           std::max( std::abs( bounds.p1.y() - pivot.y() ),
                                     std::abs( bounds.p2.y() - pivot.y() ) );
        const point margin( radius, radius );
        const auto covers = [&]( const map &area ) {
            return ( area.supports_zlevels() || area.get_abs_sub().z() == origin.z() ) &&
                   area.inbounds( origin - margin ) && area.inbounds( origin + margin );
        };
        if( covers( reality_bubble() ) ) {
            return &here == &reality_bubble();
        }
        for( const auto &window : active_regions() ) {
            if( covers( *window ) ) {
                return &here == window.get();
            }
        }
    }
    return owns_submap( here, project_to<coords::sm>( origin ) );
}

void step_coasting_vehicles( map &here, const vehicle *driven, std::chrono::milliseconds elapsed,
                             std::set<vehicle *> *coasted, const avatar *leader )
{
    const bool live = get_creature_tracker().continuous_projection();
    std::vector<safe_reference<vehicle>> rolling;
    std::set<vehicle *> local;
    auto &seen = coasted ? *coasted : local;
    const int lowest = here.supports_zlevels() ? -OVERMAP_DEPTH : here.get_abs_sub().z();
    const int highest = here.supports_zlevels() ? OVERMAP_HEIGHT : lowest;
    for( int z = lowest; z <= highest; ++z ) {
        for( vehicle *veh : here.get_cache_ref( z ).vehicle_list ) {
            const bool rolling_now = ( live && vehicle_program( *veh ) ) || veh->tow_data.get_towed_by() ||
                                     ( veh->realtime_pose && veh->realtime_pose->speed != 0.0 );
            if( veh == driven || ( !rolling_now && !veh->realtime_cruise_controls ) ||
                !coasting_view( here, *veh ) ) {
                continue;
            }
            bool guest_driver = false;
            for( int part : veh->boarded_parts() ) {
                const auto *guest = remote_passenger( veh->part( part ).passenger_id );
                if( guest && guest->controlling_vehicle ) {
                    guest_driver = true;
                    break;
                }
            }
            if( guest_driver ) {
                continue;
            }
            if( veh->realtime_cruise_controls ) {
                cancel_cruise( *veh );
            }
            if( rolling_now && seen.insert( veh ).second ) {
                rolling.push_back( veh->get_safe_reference() );
            }
        }
    }
    std::sort( rolling.begin(), rolling.end(), []( const auto &a, const auto &b ) {
        // Each chassis gets exactly one step, and a coasting tower moves first.
        const bool first_trailer = a->tow_data.get_towed_by() != nullptr;
        const bool second_trailer = b->tow_data.get_towed_by() != nullptr;
        if( first_trailer != second_trailer ) {
            return second_trailer;
        }
        if( a->pos_abs() != b->pos_abs() ) {
            return a->pos_abs() < b->pos_abs();
        }
        return a->realtime_entity_id < b->realtime_entity_id;
    } );
    for( const auto &veh : rolling ) {
        // An earlier impact can remove a later vehicle or unload its submap.
        if( !veh || !here.inbounds( veh->pos_abs() ) ) {
            continue;
        }
        if( live && vehicle_program( *veh ) ) {
            step_program( here, *veh, elapsed, leader );
        } else if( veh->tow_data.get_towed_by() ||
                   ( veh->realtime_pose && veh->realtime_pose->speed != 0 ) ) {
            step_ground_vehicle( here, *veh, {}, elapsed, false );
        }
    }
}

} // namespace realtime
