#include "realtime_collision.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "realtime_session.h"

namespace realtime
{

namespace
{

constexpr double actor_half_width = 0.30;
constexpr double max_actor_step = 8.0;
constexpr double contact_margin = 1e-8;

struct axis_window {
    double enter;
    double leave;
};

axis_window axis_intersection( double start, double motion, double low, double high )
{
    constexpr double infinity = std::numeric_limits<double>::infinity();
    if( motion == 0.0 ) {
        // Travel parallel to a face is free when the hull is only touching it.
        return start <= low || start >= high ? axis_window{ infinity, -infinity } :
               axis_window{ -infinity, infinity };
    }
    const double near = ( low - start ) / motion;
    const double far = ( high - start ) / motion;
    return { std::min( near, far ), std::max( near, far ) };
}

struct contact {
    double time = 1.0;
    bool blocks_x = false;
    bool blocks_y = false;
    const world_position *peer = nullptr;
};

void test_obstacle( contact &first, world_position start, double dx, double dy,
                    double left, double top, double right, double bottom, double radius,
                    const world_position *peer = nullptr )
{
    // Expand the obstacle by the actor hull, then sweep its center.
    left -= radius;
    right += radius;
    top -= radius;
    bottom += radius;
    const axis_window x = axis_intersection( start.x, dx, left, right );
    const axis_window y = axis_intersection( start.y, dy, top, bottom );
    const double enter = std::max( x.enter, y.enter );
    const double leave = std::min( x.leave, y.leave );
    if( enter >= leave || leave <= 0.0 || enter > first.time + contact_margin ) {
        return;
    }

    bool blocks_x = x.enter >= y.enter - contact_margin;
    bool blocks_y = y.enter >= x.enter - contact_margin;
    if( enter < 0.0 ) {
        // An authoritative relocation or a changed obstacle can leave an overlap.
        // Permit separation along the nearest exit face.
        const double depth = std::min( { start.x - left, right - start.x,
                                        start.y - top, bottom - start.y } );
        if( ( dx < 0.0 && start.x - left <= depth + contact_margin ) ||
            ( dx > 0.0 && right - start.x <= depth + contact_margin ) ||
            ( dy < 0.0 && start.y - top <= depth + contact_margin ) ||
            ( dy > 0.0 && bottom - start.y <= depth + contact_margin ) ) {
            return;
        }
        blocks_x = true;
        blocks_y = true;
    }
    const double time = std::max( 0.0, enter );
    if( time < first.time - contact_margin ) {
        first = { time, blocks_x, blocks_y, peer };
    } else {
        // Simultaneous contacts do not define a unique free side.
        first.peer = nullptr;
        first.time = std::min( first.time, time );
        first.blocks_x |= blocks_x;
        first.blocks_y |= blocks_y;
    }
}

} // namespace

bool has_clear_segment( world_position from, world_position to, const collision_map &terrain )
{
    if( from.z != to.z ) {
        return false;
    }
    const double dx = to.x - from.x;
    const double dy = to.y - from.y;
    const int left = static_cast<int>( std::floor( std::min( from.x, to.x ) ) );
    const int right = static_cast<int>( std::floor( std::max( from.x, to.x ) ) );
    const int top = static_cast<int>( std::floor( std::min( from.y, to.y ) ) );
    const int bottom = static_cast<int>( std::floor( std::max( from.y, to.y ) ) );
    contact hit;
    for( int x = left; x <= right; ++x ) {
        for( int y = top; y <= bottom; ++y ) {
            if( terrain.blocks_actor( x, y, from.z ) ) {
                if( ( from.x >= x && from.x < x + 1.0 && from.y >= y && from.y < y + 1.0 ) ||
                    ( to.x >= x && to.x < x + 1.0 && to.y >= y && to.y < y + 1.0 ) ) {
                    return false;
                }
                test_obstacle( hit, from, dx, dy, x, y, x + 1.0, y + 1.0, 0.0 );
                if( hit.blocks_x || hit.blocks_y ) {
                    return false;
                }
            }
        }
    }
    return true;
}

double ground_travel_fraction( world_position from, world_position to,
                               const collision_map &terrain, const std::vector<world_position> &other_actors )
{
    if( from.z != to.z ) {
        return 0;
    }
    const double dx = to.x - from.x;
    const double dy = to.y - from.y;
    const double extent = std::max( std::abs( dx ), std::abs( dy ) );
    if( extent == 0 ) {
        return 1;
    }
    if( !std::isfinite( dx ) || !std::isfinite( dy ) || extent > max_actor_step ) {
        return 0;
    }
    const int left = static_cast<int>( std::floor( std::min( from.x, to.x ) - actor_half_width ) );
    const int right = static_cast<int>( std::floor( std::max( from.x, to.x ) + actor_half_width ) );
    const int top = static_cast<int>( std::floor( std::min( from.y, to.y ) - actor_half_width ) );
    const int bottom = static_cast<int>( std::floor( std::max( from.y, to.y ) + actor_half_width ) );
    contact hit;
    for( int x = left; x <= right; ++x ) {
        for( int y = top; y <= bottom; ++y ) {
            if( terrain.blocks_actor( x, y, from.z ) ) {
                test_obstacle( hit, from, dx, dy, x, y, x + 1.0, y + 1.0, actor_half_width );
            }
        }
    }
    for( const world_position &other : other_actors ) {
        if( other.z == from.z ) {
            test_obstacle( hit, from, dx, dy, other.x - actor_half_width, other.y - actor_half_width,
                           other.x + actor_half_width, other.y + actor_half_width, actor_half_width );
        }
    }
    return hit.blocks_x || hit.blocks_y ? std::max( 0.0, hit.time - contact_margin / extent ) : 1.0;
}

double paired_ground_fraction( world_position first, world_position first_end,
                               world_position second, world_position second_end )
{
    if( first.z != first_end.z || second.z != second_end.z ) {
        return 0;
    }
    if( first.z != second.z ) {
        return 1;
    }
    const world_position relative{ first.x - second.x, first.y - second.y, first.z };
    const double dx = ( first_end.x - second_end.x ) - relative.x;
    const double dy = ( first_end.y - second_end.y ) - relative.y;
    const double extent = std::max( std::abs( dx ), std::abs( dy ) );
    if( extent < contact_margin ) {
        return 1;
    }
    contact hit;
    test_obstacle( hit, relative, dx, dy, -actor_half_width, -actor_half_width,
                   actor_half_width, actor_half_width, actor_half_width );
    return hit.blocks_x || hit.blocks_y ? std::max( 0.0, hit.time - contact_margin / extent ) : 1.0;
}

bool actor_intercepts_segment( world_position from, world_position to, world_position other )
{
    if( from.z != to.z || other.z != from.z ) {
        return false;
    }
    const auto x = axis_intersection( from.x, to.x - from.x, other.x - actor_half_width,
                                      other.x + actor_half_width );
    const auto y = axis_intersection( from.y, to.y - from.y, other.y - actor_half_width,
                                      other.y + actor_half_width );
    return std::max( { 0.0, x.enter, y.enter } ) < std::min( { 1.0, x.leave, y.leave } );
}

bool actors_overlap( world_position a, world_position b )
{
    return a.z == b.z && std::abs( a.x - b.x ) < 2 * actor_half_width &&
           std::abs( a.y - b.y ) < 2 * actor_half_width;
}

bool actor_overlaps_tile( world_position position, int x, int y, int z )
{
    return position.z == z &&
           position.x + actor_half_width > x && position.x - actor_half_width < x + 1.0 &&
           position.y + actor_half_width > y && position.y - actor_half_width < y + 1.0;
}

std::optional<world_position> local_simulation::move_actor( entity_id entity, double dx, double dy,
        const collision_map &terrain, entity_id mount, stride_policy policy )
{
    const auto found = entities.find( entity );
    if( found == entities.end() || !is_actor( found->second.kind ) ||
        !std::isfinite( dx ) || !std::isfinite( dy ) ||
        std::abs( dx ) > max_actor_step || std::abs( dy ) > max_actor_step ) {
        return std::nullopt;
    }
    world_position pos = found->second.position;
    const auto paired = mount.value ? entities.find( mount ) : entities.end();
    if( mount.value && ( paired == entities.end() || paired->second.kind != entity_kind::monster ||
                         ( found->second.kind != entity_kind::player && found->second.kind != entity_kind::npc ) ||
                         !( paired->second.position == pos ) ) ) {
        return std::nullopt;
    }
    const entity_state *const rider = &found->second;
    const entity_state *const companion = mount.value ? &paired->second : nullptr;
    // One stride can probe the same cell on both sidesteps, their exits
    // and the final slide. No map or index mutation occurs until the
    // endpoint is committed. Keep normal and hazard-aware queries distinct.
    struct tile_probe {
        int x;
        int y;
        bool detour;
        bool blocked;
    };
    std::array<tile_probe, 16> probes;
    unsigned populated = 0;
    const auto blocked = [&]( int x, int y, bool detour ) {
        const unsigned index = ( static_cast<unsigned>( x ) & 3u ) |
                               ( ( static_cast<unsigned>( y ) & 3u ) << 2 );
        auto &probe = probes[index];
        if( !( populated & ( 1u << index ) ) || probe.x != x || probe.y != y || probe.detour != detour ) {
            probe = { x, y, detour, detour ? terrain.blocks_detour( x, y, pos.z ) :
                      terrain.blocks_actor( x, y, pos.z ) };
            populated |= 1u << index;
        }
        return probe.blocked;
    };
    const auto trace = [&]( world_position pos, double dx, double dy, bool detour ) {
        const double left = std::min( pos.x, pos.x + dx );
        const double right = std::max( pos.x, pos.x + dx );
        const double top = std::min( pos.y, pos.y + dy );
        const double bottom = std::max( pos.y, pos.y + dy );
        // Actor centers can be two half-widths apart at contact. Terrain
        // already fills a whole cell and needs only the moving hull's radius.
        constexpr double reach = 2 * actor_half_width;
        constexpr double padding = actor_half_width + max_actor_step * contact_margin;
        const auto [level, min_x, min_y] = cell_at( { left - reach, top - reach, pos.z } );
        const auto high = cell_at( { right + reach, bottom + reach, pos.z } );
        contact first;
        auto occupant = actor_cells.lower_bound( { level, min_x, min_y } );
        for( int x = min_x; x <= high[1]; ++x ) {
            // The cursor can already point beyond an empty column. Seek
            // only when unvisited rows precede the next candidate range.
            const spatial_cell start{ level, x, min_y };
            if( occupant != actor_cells.end() && occupant->first < start ) {
                occupant = actor_cells.lower_bound( start );
            }
            const bool touches_column = x + 1.0 + padding >= left && x - padding <= right;
            for( int y = min_y; y <= high[2]; ++y ) {
                if( touches_column && y + 1.0 + padding >= top && y - padding <= bottom &&
                    blocked( x, y, detour ) ) {
                    test_obstacle( first, pos, dx, dy, x, y, x + 1.0, y + 1.0, actor_half_width );
                }
                // Preserve terrain-before-actor order and all occupants of a shared cell.
                while( occupant != actor_cells.end() && occupant->first == spatial_cell{ level, x, y } ) {
                    const entity_state *other_actor = occupant++->second;
                    if( other_actor == rider || other_actor == companion ) {
                        continue;
                    }
                    const world_position &other = other_actor->position;
                    test_obstacle( first, pos, dx, dy, other.x - actor_half_width,
                                   other.y - actor_half_width, other.x + actor_half_width,
                                   other.y + actor_half_width, actor_half_width,
                                   other_actor->kind == rider->kind ? &other : nullptr );
                }
            }
        }
        return first;
    };
    // A contact removes at least one axis. The second sweep resolves the slide.
    for( int sweep = 0; sweep < 2 && ( dx != 0.0 || dy != 0.0 ); ++sweep ) {
        const contact first = trace( pos, dx, dy, false );
        if( sweep == 0 && policy == stride_policy::avoid_peers && first.peer &&
            first.blocks_x != first.blocks_y && first.time < 0.25 &&
            found->second.kind != entity_kind::player && !mount.value ) {
            // Only sidestep a peer. Probe to the edge of its hull before
            // committing any motion, so narrow queues never shuffle into walls.
            const bool x = first.blocks_x;
            const double offset = x ? pos.y - first.peer->y : pos.x - first.peer->x;
            const double tangent = x ? dy : dx;
            const double stride = std::hypot( dx, dy );
            const double prefer = std::abs( offset ) > contact_margin ? offset :
                                  ( tangent != 0.0 ? tangent : ( entity.value % 2 ? 1.0 : -1.0 ) );
            for( const double sign : { std::copysign( 1.0, prefer ), -std::copysign( 1.0, prefer ) } ) {
                // Clear the corner even when repeated fractional steps round just inside it.
                if( std::abs( offset ) >= 2 * actor_half_width + contact_margin ) {
                    break;
                }
                const double clearance = sign * ( 2 * actor_half_width + 0.05 ) - offset;
                const auto side = trace( pos, x ? 0.0 : clearance, x ? clearance : 0.0, true );
                if( side.blocks_x || side.blocks_y ) {
                    continue;
                }
                world_position edge = pos;
                ( x ? edge.y : edge.x ) += clearance;
                const double forward = std::copysign( actor_half_width, x ? dx : dy );
                const auto exit = trace( edge, x ? forward : 0.0, x ? 0.0 : forward, true );
                if( exit.blocks_x || exit.blocks_y ) {
                    continue;
                }
                const double step = sign * std::min( stride, std::abs( clearance ) );
                if( x ) {
                    pos.y += step;
                } else {
                    pos.x += step;
                }
                break;
            }
            if( !( pos == found->second.position ) ) {
                break;
            }
        }
        if( !first.blocks_x && !first.blocks_y ) {
            pos.x += dx;
            pos.y += dy;
            break;
        }
        const double fraction = std::max( 0.0, first.time -
                                         contact_margin / std::max( std::abs( dx ), std::abs( dy ) ) );
        pos.x += fraction * dx;
        pos.y += fraction * dy;
        dx = first.blocks_x ? 0.0 : ( 1.0 - fraction ) * dx;
        dy = first.blocks_y ? 0.0 : ( 1.0 - fraction ) * dy;
    }
    if( !set_entity_position( found, pos ) ) {
        return std::nullopt;
    }
    if( paired != entities.end() ) {
        // Both actors share the validated endpoint and retain separate spatial entries.
        set_entity_position( paired, pos );
    }
    return pos;
}

} // namespace realtime
