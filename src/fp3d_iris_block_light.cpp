#include "fp3d_iris_block_light.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_set>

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

block_light_topology scene_topology( const fp3d_snapshot::scene_snapshot &scene,
        const block_light_topology &receiver_air )
{
    block_light_topology topology;
    topology.reserve( scene.cells.size() + receiver_air.size() );
    constexpr auto bit = []( light_face face ) { return static_cast<std::uint8_t>( face ); };
    constexpr auto horizontal = bit( light_face::east ) | bit( light_face::west ) |
                                bit( light_face::south ) | bit( light_face::north );
    for( const auto &tile : scene.cells ) {
        if( tile.known != fp3d_snapshot::knowledge::visible || tile.exterior_only ) {
            continue;
        }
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
        auto [existing, inserted] = topology.try_emplace( tile.position, cell );
        if( !inserted ) {
            existing->second.open_faces &= cell.open_faces;
            existing->second.attenuation = std::max( existing->second.attenuation, cell.attenuation );
            existing->second.glass_above &= cell.glass_above;
            existing->second.glass_floor &= cell.glass_floor;
        }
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

std::optional<scene_light_levels> shutter_surface_lights( const fp3d_snapshot::scene_snapshot &scene,
        const scene_light_levels &lights, const tripoint_abs_ms &viewer )
{
    const auto is_shutter = []( const fp3d_snapshot::cell &tile ) {
        return fp3d_scene::closed_glass_shutter( tile.terrain );
    };
    const auto first = std::find_if( scene.cells.begin(), scene.cells.end(), is_shutter );
    if( first == scene.cells.end() ) {
        return std::nullopt;
    }
    fp3d_cell_index cells;
    cells.rebuild( scene.cells );
    std::optional<scene_light_levels> surfaces;
    for( auto it = first; it != scene.cells.end(); ++it ) {
        if( !is_shutter( *it ) ) {
            continue;
        }
        const auto links = fp3d_scene::glass_barrier_links( *it, [&]( const tripoint_abs_ms &pos ) {
            return cells.get( pos );
        } );
        const auto offset = viewer - it->position;
        const bool north_south = links[0] || links[2];
        const bool east_west = links[1] || links[3];
        const bool sample_x = north_south && ( !east_west || std::abs( offset.x() ) > std::abs( offset.y() ) );
        const auto air = it->position + ( sample_x ?
                         ( offset.x() < 0 ? tripoint_rel_ms::west : tripoint_rel_ms::east ) :
                         ( offset.y() < 0 ? tripoint_rel_ms::north : tripoint_rel_ms::south ) );
        const int block = light_level_at( lights.block, air );
        const int sky = light_level_at( lights.sky, air );
        if( block || sky ) {
            if( !surfaces ) {
                surfaces.emplace( lights );
            }
            if( block ) {
                surfaces->block.try_emplace( it->position, block );
            }
            if( sky ) {
                surfaces->sky.try_emplace( it->position, sky );
            }
        }
    }
    return surfaces;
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
        *this = scene_light_cache{};
        return lights_;
    }
    auto next = scene_topology( scene, receiver_air );
    block_light_levels block_sources, sky_sources, outside;
    block_sources.reserve( sources.size() );
    sky_sources.reserve( exposed.size() );
    outside.reserve( exposed.size() );
    const auto add_seed = []( block_light_levels &seeds, const block_light_source &source ) {
        const auto level = static_cast<std::uint8_t>( std::clamp( source.level, 0, max_block_light ) );
        if( level ) {
            auto &entry = seeds[source.position];
            entry = std::max( entry, level );
        }
    };
    for( const auto &source : sources ) {
        if( next.count( source.position ) ) {
            add_seed( block_sources, source );
        }
    }
    for( const auto &source : exposed ) {
        const auto cell = next.find( source.position );
        if( cell != next.end() && cell->second.open_faces ) {
            add_seed( sky_sources, source );
        }
        outside.try_emplace( source.position, source.level );
    }

    std::unordered_set<tripoint_abs_ms> changed;
    const size_t dirty_limit = std::max<size_t>( 128, next.size() / 8 );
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
        return a.open_faces == b.open_faces && a.attenuation == b.attenuation &&
               a.glass_above == b.glass_above && a.glass_floor == b.glass_floor;
    };
    const auto same_level = []( std::uint8_t a, std::uint8_t b ) {
        return a == b;
    };
    bool incremental = ready_ && compare( topology_, next, same_cell ) &&
                       compare( block_sources_, block_sources, same_level ) &&
                       compare( sky_sources_, sky_sources, same_level ) &&
                       compare( exposed_, outside, same_level );
    last_update_.changed_inputs = changed.size();
    if( incremental && changed.empty() ) {
        last_update_.rebuilt = false;
        return lights_;
    }

    if( incremental ) {
        std::vector<tripoint_abs_ms> work;
        std::unordered_set<tripoint_abs_ms> pending;
        const auto queue = [&]( const tripoint_abs_ms &pos ) {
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
        const size_t budget = std::max<size_t>( 512, next.size() / 2 );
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
                block = light_level_at( block_sources, pos );
                sky = light_level_at( sky_sources, pos );
                for( const auto &direction : steps ) {
                    if( !cell->second.passes( direction.from ) ) {
                        continue;
                    }
                    const auto from = pos + direction.delta;
                    const auto source = next.find( from );
                    if( source == next.end() || !source->second.passes( direction.to ) ) {
                        continue;
                    }
                    block = std::max( block, transmit( light_level_at( lights_.block, from ),
                                      direction.to, source->second, cell->second, false ) );
                    sky = std::max( sky, transmit( light_level_at( lights_.sky, from ),
                                    direction.to, source->second, cell->second, true ) );
                }
            }
            const auto fallback = outside.find( pos );
            const bool wrote_block = write( lights_.block, pos, block, block > 0 );
            const bool wrote_sky = write( lights_.sky, pos,
                                          sky > 0 || fallback == outside.end() ? sky : fallback->second,
                                          sky > 0 || fallback != outside.end() );
            if( wrote_block || wrote_sky ) {
                neighbors( pos );
            }
        }
    }

    if( !incremental ) {
        lights_.block = sources.empty() ? block_light_levels{} : propagate_block_light( next, sources );
        lights_.sky = exposed.empty() ? block_light_levels{} : propagate_sky_light( next, exposed );
        for( const auto &[pos, level] : outside ) {
            lights_.sky.try_emplace( pos, level );
        }
    }
    last_update_.rebuilt = !incremental;
    topology_ = std::move( next );
    block_sources_ = std::move( block_sources );
    sky_sources_ = std::move( sky_sources );
    exposed_ = std::move( outside );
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
