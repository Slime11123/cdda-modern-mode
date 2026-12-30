#include "fp3d_iris_block_light.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>
#include <unordered_set>
#include <utility>

#include "fp3d_cell_index.h"
#include "fp3d_scene.h"
#include "fp3d_snapshot.h"

namespace fp3d_iris
{
namespace
{
struct light_step {
    tripoint_rel_ms delta;
    light_face from;
    light_face to;
};

const std::array<light_step, 6> steps{ {
    { tripoint_rel_ms( 1, 0, 0 ), light_face::east, light_face::west },
    { tripoint_rel_ms( -1, 0, 0 ), light_face::west, light_face::east },
    { tripoint_rel_ms( 0, 1, 0 ), light_face::south, light_face::north },
    { tripoint_rel_ms( 0, -1, 0 ), light_face::north, light_face::south },
    { tripoint_rel_ms( 0, 0, 1 ), light_face::up, light_face::down },
    { tripoint_rel_ms( 0, 0, -1 ), light_face::down, light_face::up },
} };

int transmit( int level, light_face direction, const block_light_cell &from,
              const block_light_cell &to, bool sky )
{
    const bool glass = ( direction == light_face::up && from.glass_above ) ||
                       ( direction == light_face::down && to.glass_above );
    const int attenuation = to.attenuation;
    const bool open_sky_column = sky && level == max_block_light &&
                                 direction == light_face::down && !glass && attenuation <= 1;
    return open_sky_column ? level : level - std::max( glass ? glass_light_loss : 1, attenuation );
}

block_light_levels propagate( const block_light_topology &topology,
                              const std::vector<block_light_source> &sources, bool sky )
{
    block_light_levels levels;
    std::array<std::vector<tripoint_abs_ms>, max_block_light + 1> pending;
    const auto raise_light = [&]( const tripoint_abs_ms &position, int level ) {
        auto [found, inserted] = levels.try_emplace( position, static_cast<std::uint8_t>( level ) );
        if( inserted || found->second < level ) {
            found->second = static_cast<std::uint8_t>( level );
            pending[level].push_back( position );
        }
    };
    for( const auto &source : sources ) {
        if( source.level > 0 && topology.count( source.position ) ) {
            raise_light( source.position, std::min( source.level, max_block_light ) );
        }
    }
    for( int level = max_block_light; level > 1; --level ) {
        for( size_t i = 0; i < pending[level].size(); ++i ) {
            const auto position = pending[level][i];
            if( levels.at( position ) != level ) {
                continue;
            }
            const auto &cell = topology.at( position );
            for( const auto &direction : steps ) {
                if( !cell.passes( direction.from ) ) {
                    continue;
                }
                const auto neighbour = position + direction.delta;
                const auto destination = topology.find( neighbour );
                if( destination == topology.end() || !destination->second.passes( direction.to ) ) {
                    continue;
                }
                const int remaining = transmit( level, direction.from, cell, destination->second, sky );
                if( remaining > 0 ) {
                    raise_light( neighbour, remaining );
                }
            }
        }
    }
    return levels;
}

constexpr auto bit = []( light_face face ) { return static_cast<std::uint8_t>( face ); };
constexpr auto horizontal = bit( light_face::east ) | bit( light_face::west ) |
                            bit( light_face::south ) | bit( light_face::north );

block_light_cell light_cell_for( const fp3d_snapshot::cell &tile )
{
    using kind = fp3d_snapshot::terrain_kind;
    const bool opaque = tile.kind == kind::wall || tile.kind == kind::closed_door ||
                        tile.kind == kind::damaged_door || tile.kind == kind::obstacle ||
                        ( tile.kind == kind::window && tile.pane == fp3d_snapshot::window_pane::covered );
    const bool glass = tile.kind == kind::glass || ( tile.kind == kind::window &&
                       tile.pane == fp3d_snapshot::window_pane::glazed );
    block_light_cell cell;
    if( !opaque ) {
        cell.open_faces = horizontal;
        cell.glass_above = tile.glass_ceiling && !tile.cutaway_ceiling;
        cell.glass_floor = tile.terrain.find( "glass" ) != std::string::npos &&
                           fp3d_snapshot::is_glass_roof( tile.terrain );
        if( !tile.ceiling_present && !tile.cutaway_ceiling ) {
            cell.open_faces |= bit( light_face::up );
        }
        if( !tile.floor_present ) {
            cell.open_faces |= bit( light_face::down );
        }
        // A pane spans a snapshotted tile and attenuates entry into it.
        cell.attenuation = glass ? glass_light_loss : 1;
    }
    return cell;
}

block_light_topology scene_topology( const fp3d_snapshot::scene_snapshot &scene,
        const block_light_topology &receiver_air, bool *unique = nullptr )
{
    block_light_topology topology;
    topology.reserve( scene.cells.size() + receiver_air.size() );
    // Native camera grids use Z/Y/X and peer maps use X/Y on the current
    // storey. Include remembered cells in the proof: they can become visible.
    bool rows = true;
    bool columns = true;
    const tripoint_abs_ms *previous = nullptr;
    for( const auto &tile : scene.cells ) {
        if( tile.exterior_only ) {
            continue;
        }
        if( unique ) {
            const auto &p = tile.position;
            if( previous ) {
                const auto &q = *previous;
                rows &= std::make_tuple( q.z(), q.y(), q.x() ) < std::make_tuple( p.z(), p.y(), p.x() );
                columns &= std::make_tuple( q.z(), q.x(), q.y() ) < std::make_tuple( p.z(), p.x(), p.y() );
            }
            previous = &p;
        }
        if( tile.known != fp3d_snapshot::knowledge::visible ) {
            continue;
        }
        const auto cell = light_cell_for( tile );
        auto [existing, inserted] = topology.try_emplace( tile.position, cell );
        if( !inserted ) {
            existing->second.open_faces &= cell.open_faces;
            existing->second.attenuation = std::max( existing->second.attenuation, cell.attenuation );
            existing->second.glass_above &= cell.glass_above;
            existing->second.glass_floor &= cell.glass_floor;
        }
    }
    if( unique ) {
        *unique = rows || columns;
    }
    for( const auto &[position, air] : receiver_air ) {
        topology.try_emplace( position, air );
    }
    const auto connect_through_glass = [&]( block_light_cell &below, block_light_cell &above ) {
        if( ( below.open_faces & horizontal ) && ( above.open_faces & horizontal ) ) {
            below.glass_above = true;
            below.open_faces |= bit( light_face::up );
            above.open_faces |= bit( light_face::down );
        }
    };
    for( auto &[position, cell] : topology ) {
        if( cell.glass_above ) {
            const auto above = topology.find( position + tripoint_rel_ms::above );
            if( above != topology.end() ) {
                connect_through_glass( cell, above->second );
            }
        }
        if( cell.glass_floor ) {
            const auto below = topology.find( position + tripoint_rel_ms::below );
            if( below != topology.end() && !below->second.glass_above ) {
                connect_through_glass( below->second, cell );
            }
        }
    }
    return topology;
}

// A visibility change inserts or removes one physical cell. Glass joins
// modify both ends of a vertical edge, and duplicate positions merge faces.
// Retain the general solver for those layouts. Validate before any mutation.
bool patch_visibility( const fp3d_snapshot::scene_snapshot &scene,
                       const block_light_topology &air, block_light_topology &topology,
                       std::unordered_set<tripoint_abs_ms> &changed )
{
    if( scene.visibility_changes.empty() ||
        scene.visibility_changes.size() > std::max<size_t>( 128, topology.size() / 8 ) ) {
        return false;
    }
    for( const size_t i : scene.visibility_changes ) {
        const auto &tile = scene.cells[i];
        if( tile.exterior_only ) {
            continue;
        }
        const auto &p = tile.position;
        const auto below = topology.find( p + tripoint_rel_ms::below );
        const auto above = topology.find( p + tripoint_rel_ms::above );
        const auto cell = light_cell_for( tile );
        if( air.count( p ) || cell.glass_above || cell.glass_floor ||
            ( below != topology.end() && below->second.glass_above ) ||
            ( above != topology.end() && above->second.glass_floor ) ) {
            return false;
        }
    }
    changed.reserve( scene.visibility_changes.size() );
    for( const size_t i : scene.visibility_changes ) {
        const auto &tile = scene.cells[i];
        if( tile.exterior_only ) {
            continue;
        }
        if( tile.known == fp3d_snapshot::knowledge::visible ) {
            topology.insert_or_assign( tile.position, light_cell_for( tile ) );
        } else {
            topology.erase( tile.position );
        }
        changed.insert( tile.position );
    }
    return true;
}

// Both native camera strips and committed peer maps have unique receiving
// cells. Include air changes independently: opening a ceiling can change a
// receiver even if the surface at the same coordinate has not moved.
bool patch_window( const fp3d_snapshot::scene_snapshot &scene,
                   const block_light_topology &old_air, const block_light_topology &air,
                   block_light_topology &topology, std::unordered_set<tripoint_abs_ms> &changed )
{
    const size_t limit = std::max<size_t>( 128, topology.size() / 2 );
    if( scene.terrain_changes.size() + scene.terrain_mask_changes.size() > limit ) {
        return false;
    }
    std::unordered_set<tripoint_abs_ms> candidates( scene.terrain_changes.begin(),
            scene.terrain_changes.end() );
    for( const size_t i : scene.terrain_mask_changes ) {
        candidates.insert( scene.cells[i].position );
    }
    for( const auto &[p, cell] : air ) {
        const auto old = old_air.find( p );
        if( old == old_air.end() || !( old->second == cell ) ) {
            candidates.insert( p );
            if( candidates.size() > limit ) {
                return false;
            }
        }
    }
    for( const auto &entry : old_air ) {
        if( !air.count( entry.first ) ) {
            candidates.insert( entry.first );
            if( candidates.size() > limit ) {
                return false;
            }
        }
    }
    fp3d_cell_index index;
    index.rebuild( scene.cells );
    std::vector<std::pair<tripoint_abs_ms, std::optional<block_light_cell>>> edits;
    edits.reserve( candidates.size() );
    for( const auto &p : candidates ) {
        std::optional<block_light_cell> next;
        const auto *tile = index.get( p );
        if( tile && !tile->exterior_only && tile->known == fp3d_snapshot::knowledge::visible ) {
            next = light_cell_for( *tile );
        } else if( const auto it = air.find( p ); it != air.end() ) {
            next = it->second;
        }
        const auto it = topology.find( p );
        if( next ? it != topology.end() && it->second == *next : it == topology.end() ) {
            continue;
        }
        // Vertical glass joins rewrite both cells. Validate the entire
        // transaction before committing any edits and let the general
        // topology builder resolve changes touching such a join.
        const auto above = topology.find( p + tripoint_rel_ms::above );
        const auto below = topology.find( p + tripoint_rel_ms::below );
        if( ( next && ( next->glass_above || next->glass_floor ) ) ||
            ( it != topology.end() && ( it->second.glass_above || it->second.glass_floor ) ) ||
            ( above != topology.end() && above->second.glass_floor ) ||
            ( below != topology.end() && below->second.glass_above ) ) {
            return false;
        }
        edits.emplace_back( p, next );
    }
    changed.reserve( edits.size() );
    for( const auto &[p, cell] : edits ) {
        if( cell ) {
            topology.insert_or_assign( p, *cell );
        } else {
            topology.erase( p );
        }
        changed.insert( p );
    }
    return true;
}
} // namespace

int light_level_at( const block_light_levels &levels, const tripoint_abs_ms &position )
{
    const auto entry = levels.find( position );
    return entry == levels.end() ? 0 : std::min<int>( entry->second, max_block_light );
}

std::array<int, 2> eye_brightness_at( const tripoint_abs_ms &position,
                                     const block_light_levels &block, const block_light_levels &sky )
{
    // The pack sees the lightmap coordinates for the avatar. Each level
    // is 16 units, and full block light and full skylight both map to 240.
    return { 16 * light_level_at( block, position ), 16 * light_level_at( sky, position ) };
}

block_light_levels propagate_block_light( const block_light_topology &topology,
        const std::vector<block_light_source> &sources )
{
    return propagate( topology, sources, false );
}

static std::vector<block_light_source> scene_block_sources( const fp3d_snapshot::scene_snapshot &scene,
        float full_level_emission )
{
    if( scene.lights.empty() || !std::isfinite( full_level_emission ) || full_level_emission <= 0.f ) {
        return {};
    }
    std::vector<block_light_source> sources;
    sources.reserve( scene.lights.size() );
    for( const auto &source : scene.lights ) {
        // Directional beams are consumed by the direct-light path.
        if( source.kind == fp3d_snapshot::light_kind::beam || !std::isfinite( source.intensity ) ||
            source.intensity <= 0.f ) {
            continue;
        }
        const float fraction = std::min( 1.f, source.intensity / full_level_emission );
        const int level = std::max( 1, static_cast<int>( std::lround( fraction * max_block_light ) ) );
        sources.push_back( { source.position, level } );
    }
    return sources;
}

block_light_levels scene_block_light( const fp3d_snapshot::scene_snapshot &scene,
                                      float full_level_emission,
                                      const block_light_topology &receiver_air )
{
    const auto sources = scene_block_sources( scene, full_level_emission );
    return sources.empty() ? block_light_levels{} :
           propagate_block_light( scene_topology( scene, receiver_air ), sources );
}

static block_light_levels propagate_sky_light( const block_light_topology &topology,
        const std::vector<block_light_source> &exposed )
{
    std::vector<block_light_source> sources;
    sources.reserve( exposed.size() );
    for( const auto &source : exposed ) {
        const auto cell = topology.find( source.position );
        if( cell != topology.end() && cell->second.open_faces ) {
            sources.push_back( source );
        }
    }
    return propagate( topology, sources, true );
}

block_light_levels scene_sky_light( const fp3d_snapshot::scene_snapshot &scene,
                                    const std::vector<block_light_source> &exposed,
                                    const block_light_topology &receiver_air )
{
    return exposed.empty() ? block_light_levels{} :
           propagate_sky_light( scene_topology( scene, receiver_air ), exposed );
}

void shutter_light_cache::rebuild( const fp3d_snapshot::scene_snapshot &scene )
{
    receivers_.clear();
    rebuilt_ = true;
    const auto is_curtain = []( const fp3d_snapshot::cell &tile ) {
        return tile.kind == fp3d_snapshot::terrain_kind::window &&
               tile.pane == fp3d_snapshot::window_pane::covered;
    };
    const auto is_shutter = [&]( const fp3d_snapshot::cell &tile ) {
        return is_curtain( tile ) || fp3d_scene::closed_glass_shutter( tile.terrain );
    };
    const auto first = std::find_if( scene.cells.begin(), scene.cells.end(), is_shutter );
    if( first == scene.cells.end() ) {
        return;
    }
    fp3d_cell_index cells;
    cells.rebuild( scene.cells );
    for( auto it = first; it != scene.cells.end(); ++it ) {
        if( !is_shutter( *it ) ) {
            continue;
        }
        const auto lookup = [&]( const tripoint_abs_ms &pos ) {
            return cells.get( pos );
        };
        // The curtain is a single two-sided quad. Its fixed mesh normal
        // cannot distinguish the room side from the sunlit exterior.
        if( is_curtain( *it ) ) {
            const bool turned = fp3d_scene::opening_turn( *it, lookup );
            receivers_.push_back( { it->position, turned, !turned } );
        } else {
            const auto links = fp3d_scene::glass_barrier_links( *it, lookup );
            receivers_.push_back( { it->position, links[0] || links[2], links[1] || links[3] } );
        }
    }
}

bool shutter_light_cache::update( const scene_light_levels &lights, const tripoint_abs_ms &viewer,
                                  bool lights_changed )
{
    bool changed = false;
    if( rebuilt_ || lights_changed ) {
        changed = levels_.has_value();
        levels_.reset();
        rebuilt_ = false;
    }
    for( const auto &surface : receivers_ ) {
        const auto offset = viewer - surface.position;
        const bool sample_x = surface.along_x && ( !surface.along_y ||
                              std::abs( offset.x() ) > std::abs( offset.y() ) );
        const auto air = surface.position + ( sample_x ?
                         ( offset.x() < 0 ? tripoint_rel_ms::west : tripoint_rel_ms::east ) :
                         ( offset.y() < 0 ? tripoint_rel_ms::north : tripoint_rel_ms::south ) );
        // Change just the affected bytes when crossing the plane. Travelling
        // along a wall normally leaves the entire GPU volume reusable.
        const auto apply = [&]( block_light_levels scene_light_levels::*channel ) {
            const auto &original = lights.*channel;
            if( original.count( surface.position ) ) {
                return;
            }
            const int value = light_level_at( original, air );
            if( value == ( levels_ ? light_level_at( ( *levels_ ).*channel, surface.position ) : 0 ) ) {
                return;
            }
            if( !levels_ ) {
                levels_.emplace( lights );
            }
            auto &target = ( *levels_ ).*channel;
            if( value ) {
                target.insert_or_assign( surface.position, static_cast<std::uint8_t>( value ) );
            } else {
                target.erase( surface.position );
            }
            changed = true;
        };
        apply( &scene_light_levels::block );
        apply( &scene_light_levels::sky );
    }
    return changed;
}

std::optional<scene_light_levels> shutter_surface_lights( const fp3d_snapshot::scene_snapshot &scene,
        const scene_light_levels &lights, const tripoint_abs_ms &viewer )
{
    shutter_light_cache cache;
    cache.rebuild( scene );
    cache.update( lights, viewer, false );
    return cache.levels();
}

scene_light_levels propagate_scene_lights( const fp3d_snapshot::scene_snapshot &scene,
        float full_level_emission, const block_light_topology &receiver_air,
        const std::vector<block_light_source> &exposed )
{
    const auto sources = scene_block_sources( scene, full_level_emission );
    if( sources.empty() && exposed.empty() ) {
        return {};
    }
    const auto topology = scene_topology( scene, receiver_air );
    scene_light_levels lights;
    if( !sources.empty() ) {
        lights.block = propagate_block_light( topology, sources );
    }
    if( !exposed.empty() ) {
        lights.sky = propagate_sky_light( topology, exposed );
    }
    // Preserve verified exposure on exterior geometry excluded from propagation.
    for( const auto &source : exposed ) {
        lights.sky.try_emplace( source.position, source.level );
    }
    return lights;
}

const scene_light_levels &scene_light_cache::update( const fp3d_snapshot::scene_snapshot &scene,
        float full_level_emission, const block_light_topology &receiver_air,
        const std::vector<block_light_source> &exposed )
{
    const auto sources = scene_block_sources( scene, full_level_emission );
    last_update_ = {};
    if( sources.empty() && exposed.empty() ) {
        const bool block = !lights_.block.empty();
        const bool sky = !lights_.sky.empty();
        *this = scene_light_cache{};
        last_update_.block_changed = block;
        last_update_.sky_changed = sky;
        return lights_;
    }
    // A new realtime tick may publish only actor movement. Geometry identity
    // covers owned cells, but air, emitters and sky can change independently.
    const bool reuse_grid = ready_ && scene.geometry_generation &&
                            geometry_generation_ == scene.geometry_generation && receiver_air_ == receiver_air;
    // Both seed maps depend on which cells can receive light. A different
    // air sample or a new door invalidates them even if all emitters match.
    const bool reuse_block = reuse_grid && block_inputs_ == sources;
    const bool same_sky_inputs = ready_ && geometry_generation_ && sky_inputs_ == exposed;
    const bool reuse_sky = reuse_grid && same_sky_inputs;
    last_update_.topology_reused = reuse_grid;
    last_update_.block_inputs_reused = reuse_block;
    last_update_.sky_inputs_reused = reuse_sky;
    if( reuse_block && reuse_sky ) {
        last_update_.rebuilt = false;
        return lights_;
    }
    std::unordered_set<tripoint_abs_ms> changed;
    const bool window = !reuse_grid && ready_ && unique_positions_ && scene.terrain_delta_base &&
                        geometry_generation_ == scene.terrain_delta_base;
    const bool window_patched = window && patch_window( scene, receiver_air_, receiver_air,
                                topology_, changed );
    const bool patched = window_patched || ( !reuse_grid && ready_ && unique_positions_ &&
                         scene.visibility_base && geometry_generation_ == scene.visibility_base &&
                         receiver_air_ == receiver_air &&
                         patch_visibility( scene, receiver_air, topology_, changed ) );
    last_update_.topology_patched = patched;
    block_light_topology replacement;
    if( !reuse_grid && !patched ) {
        replacement = scene_topology( scene, receiver_air, &unique_positions_ );
    }
    const auto &next = reuse_grid || patched ? topology_ : replacement;
    const bool patch_sky = patched && direct_sky_seeds_ && same_sky_inputs;
    geometry_generation_ = scene.geometry_generation;
    if( geometry_generation_ ) {
        if( !reuse_grid && ( !patched || window_patched ) ) {
            receiver_air_ = receiver_air;
        }
        if( !reuse_block ) {
            block_inputs_ = sources;
        }
        if( !same_sky_inputs ) {
            sky_inputs_ = exposed;
        }
    }
    const auto &sky_seeds = geometry_generation_ ? sky_inputs_ : exposed;
    block_light_levels block_sources, new_sky_sources, new_outside;
    auto &sky_sources = patch_sky ? sky_sources_ : new_sky_sources;
    auto &outside = patch_sky ? exposed_ : new_outside;
    const auto add_seed = []( block_light_levels &seeds, const block_light_source &source ) {
        const auto level = static_cast<std::uint8_t>( std::clamp( source.level, 0, max_block_light ) );
        if( level ) {
            auto &entry = seeds[source.position];
            entry = std::max( entry, level );
        }
    };
    if( !reuse_block ) {
        block_sources.reserve( sources.size() );
        for( const auto &source : sources ) {
            if( next.count( source.position ) ) {
                add_seed( block_sources, source );
            }
        }
    }
    if( patch_sky ) {
        // The exposure vector is identical and contains one valid source
        // per position. Only membership in the receiving grid has changed.
        for( const auto &p : changed ) {
            const auto source = outside.find( p );
            const auto cell = next.find( p );
            if( source != outside.end() && cell != next.end() && cell->second.open_faces ) {
                sky_sources.insert_or_assign( p, source->second );
            } else {
                sky_sources.erase( p );
            }
        }
    } else if( !reuse_sky ) {
        direct_sky_seeds_ = true;
        sky_sources.reserve( sky_seeds.size() );
        outside.reserve( sky_seeds.size() );
        for( const auto &source : sky_seeds ) {
            const auto cell = next.find( source.position );
            if( cell != next.end() && cell->second.open_faces ) {
                add_seed( sky_sources, source );
            }
            const bool inserted = outside.try_emplace( source.position, source.level ).second;
            direct_sky_seeds_ &= inserted && source.level > 0 && source.level <= max_block_light;
        }
    }

    // A one-submap shift has both an entering and a departing edge.
    const size_t dirty_limit = std::max<size_t>( 128, next.size() / ( window ? 2 : 8 ) );
    const auto compare = [&]( const auto &before, const auto &after, const auto &equal ) {
        for( const auto &[position, value] : after ) {
            const auto old = before.find( position );
            if( old == before.end() || !equal( old->second, value ) ) {
                changed.insert( position );
                if( changed.size() > dirty_limit ) {
                    return false;
                }
            }
        }
        for( const auto &entry : before ) {
            if( !after.count( entry.first ) ) {
                changed.insert( entry.first );
                if( changed.size() > dirty_limit ) {
                    return false;
                }
            }
        }
        return true;
    };
    const auto same_cell = []( const block_light_cell &a, const block_light_cell &b ) {
        return a == b;
    };
    const auto same_level = []( std::uint8_t a, std::uint8_t b ) {
        return a == b;
    };
    // Only topology changes couple the two propagation channels. A moving
    // torch cannot alter incoming sky, even if a full block solve is needed.
    bool incremental = reuse_grid || patched || ( ready_ && compare( topology_, next, same_cell ) );
    const bool same_topology = incremental && changed.empty();
    const bool solve_block = !reuse_block && ( !same_topology || block_sources_ != block_sources ) &&
                             ( !block_sources.empty() || !block_sources_.empty() || !lights_.block.empty() );
    const bool solve_sky = !reuse_sky && ( !same_topology || sky_sources_ != sky_sources ||
                                         exposed_ != outside );
    incremental = incremental &&
                       ( !solve_block || compare( block_sources_, block_sources, same_level ) ) &&
                       ( !solve_sky || patch_sky || ( compare( sky_sources_, sky_sources, same_level ) &&
                                         compare( exposed_, outside, same_level ) ) );
    last_update_.changed_inputs = changed.size();
    if( incremental && changed.empty() ) {
        last_update_.rebuilt = false;
        return lights_;
    }

    if( incremental ) {
        std::vector<tripoint_abs_ms> work;
        std::unordered_set<tripoint_abs_ms> pending;
        work.reserve( changed.size() );
        pending.reserve( changed.size() );
        // In an unlit outdoor strip, direct maximum sky cannot be raised by
        // any neighbour. Install these boundary values first, then propagate
        // into the nontrivial receivers. Include removed emitters and roofs.
        const bool fixed_sun = window && solve_sky && !solve_block;
        if( fixed_sun ) {
            for( const auto &pos : changed ) {
                if( light_level_at( sky_sources, pos ) == max_block_light ) {
                    auto &level = lights_.sky[pos];
                    last_update_.sky_changed |= level != max_block_light;
                    level = max_block_light;
                }
            }
        }
        const auto queue = [&]( const tripoint_abs_ms &pos ) {
            if( fixed_sun && light_level_at( sky_sources, pos ) == max_block_light ) {
                return;
            }
            if( pending.insert( pos ).second ) {
                work.push_back( pos );
            }
        };
        const auto neighbors = [&]( const tripoint_abs_ms &pos ) {
            for( const auto &direction : steps ) {
                const auto adjacent = pos + direction.delta;
                if( next.count( adjacent ) ) {
                    queue( adjacent );
                }
            }
        };
        for( const auto &pos : changed ) {
            queue( pos );
            // Changes to a face may affect its neighbors even if this cell
            // still has the same light (e.g. replacing floor glass).
            neighbors( pos );
        }
        const size_t budget = std::max<size_t>( 512, window ? next.size() * 3 / 4 : next.size() / 2 );
        const auto write = []( block_light_levels &levels, const tripoint_abs_ms &pos,
        int value, bool present ) {
            if( present ) {
                auto [it, inserted] = levels.try_emplace( pos, static_cast<std::uint8_t>( value ) );
                const bool different = inserted || it->second != value;
                it->second = static_cast<std::uint8_t>( value );
                return different;
            }
            return levels.erase( pos ) > 0;
        };
        // Re-evaluate local incoming light. A zero-loss sky edge only goes
        // down, so there is no self-supporting light cycle after a removal.
        for( size_t i = 0; i < work.size(); ++i ) {
            if( i >= budget ) {
                incremental = false;
                break;
            }
            ++last_update_.visited;
            const auto pos = work[i];
            pending.erase( pos );
            int block = 0;
            int sky = 0;
            const auto cell = next.find( pos );
            if( cell != next.end() ) {
                if( solve_block ) { block = light_level_at( block_sources, pos ); }
                if( solve_sky ) { sky = light_level_at( sky_sources, pos ); }
                for( const auto &direction : steps ) {
                    if( !cell->second.passes( direction.from ) ) {
                        continue;
                    }
                    const auto from = pos + direction.delta;
                    const auto source = next.find( from );
                    if( source == next.end() || !source->second.passes( direction.to ) ) {
                        continue;
                    }
                    if( solve_block ) {
                        block = std::max( block, transmit( light_level_at( lights_.block, from ),
                                          direction.to, source->second, cell->second, false ) );
                    }
                    if( solve_sky ) {
                        sky = std::max( sky, transmit( light_level_at( lights_.sky, from ),
                                        direction.to, source->second, cell->second, true ) );
                    }
                }
            }
            const auto fallback = solve_sky ? outside.find( pos ) : outside.end();
            const bool wrote_block = solve_block && write( lights_.block, pos, block, block > 0 );
            const bool wrote_sky = solve_sky && write( lights_.sky, pos,
                                          sky > 0 || fallback == outside.end() ? sky : fallback->second,
                                          sky > 0 || fallback != outside.end() );
            last_update_.block_changed |= wrote_block;
            last_update_.sky_changed |= wrote_sky;
            if( wrote_block || wrote_sky ) {
                neighbors( pos );
            }
        }
    }

    if( !incremental ) {
        if( solve_block ) {
            lights_.block = sources.empty() ? block_light_levels{} : propagate_block_light( next, sources );
            last_update_.block_changed = true;
        }
        if( solve_sky ) {
            lights_.sky = sky_seeds.empty() ? block_light_levels{} : propagate_sky_light( next, sky_seeds );
            for( const auto &[pos, level] : outside ) {
                lights_.sky.try_emplace( pos, level );
            }
            last_update_.sky_changed = true;
        }
    }
    last_update_.rebuilt = !incremental;
    if( !same_topology && !patched ) {
        topology_ = std::move( replacement );
    }
    if( solve_block ) {
        block_sources_ = std::move( block_sources );
    }
    if( solve_sky && !patch_sky ) {
        sky_sources_ = std::move( sky_sources );
        exposed_ = std::move( outside );
    }
    ready_ = true;
    return lights_;
}

std::optional<std::vector<std::uint32_t>> pack_light_volume( const light_volume_bounds &bounds,
        const block_light_levels &block, const block_light_levels &sky )
{
    constexpr size_t maximum_cells = 4 * 1024 * 1024;
    size_t count = 1;
    for( const auto extent : bounds.extent ) {
        if( extent == 0 || extent > maximum_cells / count ) {
            return std::nullopt;
        }
        count *= extent;
    }
    std::vector<std::uint32_t> volume( count, 0 );
    const auto add = [&]( const block_light_levels &levels, unsigned shift ) {
        const auto &[width, height, depth] = bounds.extent;
        for( const auto &[position, level] : levels ) {
            const std::int64_t x = std::int64_t( position.x() ) - bounds.origin.x();
            const std::int64_t y = std::int64_t( position.y() ) - bounds.origin.y();
            const std::int64_t z = std::int64_t( position.z() ) - bounds.origin.z();
            if( x >= 0 && x < width && y >= 0 && y < height && z >= 0 && z < depth ) {
                const size_t index = static_cast<size_t>( ( z * height + y ) * width + x );
                volume[index] |= static_cast<std::uint32_t>( std::min<int>( level, max_block_light ) ) << shift;
            }
        }
    };
    add( block, 0 );
    add( sky, 4 );
    return volume;
}
} // namespace fp3d_iris
#endif
