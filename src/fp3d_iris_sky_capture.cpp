#include "fp3d_iris_block_light.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <cstring>
#include <utility>

#include "fp3d_snapshot.h"
#include "level_cache.h"
#include "map.h"
#include "map_scale_constants.h"
#include "submap.h"

namespace fp3d_iris
{
namespace
{
constexpr size_t page_cells = SEEX * SEEY;
constexpr size_t native_levels = OVERMAP_DEPTH + OVERMAP_HEIGHT + 1;
constexpr size_t sky_level_index( int z )
{
    return static_cast<size_t>( z + OVERMAP_DEPTH );
}
size_t page_index( const tripoint_bub_ms &p )
{
    return ( p.x() % SEEX ) * SEEY + p.y() % SEEY;
}

struct air_entry {
    ter_id ceiling;
    bool capped = false;
    bool examined = false;
    std::optional<block_light_cell> light;
};

struct sample_layer {
    std::array<float, page_cells> transparency{};
    std::array<bool, page_cells> floors{};
    std::array<ter_id, page_cells> terrain{};
    std::array<furn_id, page_cells> furniture{};
    std::array<bool, page_cells> outside{};
    bool dirty_outside = false;
    bool loaded = false;
    bool uniform = true;
    ter_id uniform_terrain;
    bool dirty = false;
    bool dirty_floor = false;
    std::uint64_t revision = 0;
    std::uint64_t compared_frame = 0;
    std::uint64_t air_revision = 0;
    std::unique_ptr<std::array<air_entry, page_cells>> air;

    ter_id terrain_at( size_t index ) const {
        return uniform ? uniform_terrain : terrain[index];
    }
};

struct sampled_page {
    std::array<std::unique_ptr<sample_layer>, native_levels> layers;
    std::array<std::array<std::uint8_t, page_cells>, native_levels> sky{};
    std::array<std::uint64_t, native_levels> roof_revisions{};
    int roof_min_z = 0;
    std::uint64_t used = 0;
    std::uint64_t roof_frame = 0;
    int x = 0;
    int y = 0;
};
} // namespace

struct sky_sampling_cache::impl {
    const map *owner = nullptr;
    int side = 0;
    std::uint64_t frame = 0;
    std::uint64_t revision = 0;
    std::unordered_map<tripoint_abs_sm, std::unique_ptr<sampled_page>> pages;
    std::vector<sampled_page *> frame_pages;
    std::array<const level_cache *, native_levels> levels{};
    std::array<bool, native_levels> dirty{};
    sky_sampling_stats stats;
    scene_sky_inputs inputs;
    // Occupancy includes remembered cells; visibility only selects the
    // slabs from which the ordered receiver search starts.
    std::vector<std::uint8_t> occupied;
    unsigned geometry = 0;
    std::optional<tripoint_abs_sm> map_origin;
    bool blind = false;
    bool camera = false;
    int lowest = 0;
    std::uint64_t inputs_revision = 0;

    sampled_page &page_at( const tripoint_bub_ms &p ) {
        const int x = p.x() / SEEX;
        const int y = p.y() / SEEY;
        auto &page = frame_pages[x * side + y];
        if( !page ) {
            const auto origin = owner->get_abs_sub();
            auto &entry = pages[tripoint_abs_sm( origin.x() + x, origin.y() + y, 0 )];
            if( !entry ) {
                entry = std::make_unique<sampled_page>();
            }
            page = entry.get();
            page->x = x * SEEX;
            page->y = y * SEEY;
            page->used = frame;
        }
        return *page;
    }

    sample_layer &layer_at( sampled_page &page, int z ) {
        const int slot = z + OVERMAP_DEPTH;
        auto &entry = page.layers[slot];
        if( !entry ) {
            entry = std::make_unique<sample_layer>();
        }
        auto &saved = *entry;
        if( saved.compared_frame == frame ) {
            return saved;
        }
        saved.compared_frame = frame;
        if( !levels[slot] ) {
            levels[slot] = &owner->get_cache_ref( z );
            dirty[slot] = levels[slot]->transparency_cache_dirty.any();
        }
        const auto &native = *levels[slot];
        const auto *sub = owner->maptile_at( tripoint_bub_ms( page.x, page.y, z ) ).wrapped_submap();
        const bool uniform = !sub || sub->is_uniform();
        const ter_id first = sub ? sub->get_ter( point_sm_ms::zero ) : ter_id{};
        bool same = saved.revision && saved.loaded == ( sub != nullptr ) && saved.uniform == uniform &&
                    saved.dirty == dirty[slot] && saved.dirty_floor == native.floor_cache_dirty;
        same = same && saved.dirty_outside == native.outside_cache_dirty;
        if( uniform ) {
            same = same && saved.uniform_terrain == first;
        }
        // Compare exact native inputs in contiguous rows. Floors from vehicles
        // and transparency changes still invalidate a page after a cache shift.
        for( int x = 0; same && x < SEEX; ++x ) {
            const size_t row = x * SEEY;
            same = std::memcmp( saved.transparency.data() + row,
                                native.transparency_cache[page.x + x].data() + page.y,
                                SEEY * sizeof( float ) ) == 0 &&
                   std::equal( saved.floors.begin() + row, saved.floors.begin() + row + SEEY,
                               native.floor_cache[page.x + x].begin() + page.y ) &&
                   std::equal( saved.outside.begin() + row, saved.outside.begin() + row + SEEY,
                               native.outside_cache[page.x + x].begin() + page.y );
            if( same && !uniform ) {
                for( int y = 0; same && y < SEEY; ++y ) {
                    const point_sm_ms local( x, y );
                    same = saved.terrain[row + y] == sub->get_ter( local ) &&
                           saved.furniture[row + y] == sub->get_furn( local );
                }
            }
        }
        if( !same ) {
            saved.loaded = sub != nullptr;
            saved.uniform = uniform;
            saved.uniform_terrain = first;
            saved.dirty = dirty[slot];
            saved.dirty_floor = native.floor_cache_dirty;
            saved.dirty_outside = native.outside_cache_dirty;
            saved.revision = ++revision;
            for( int x = 0; x < SEEX; ++x ) {
                const size_t row = x * SEEY;
                std::copy_n( native.transparency_cache[page.x + x].data() + page.y, SEEY,
                             saved.transparency.begin() + row );
                std::copy_n( native.floor_cache[page.x + x].data() + page.y, SEEY,
                             saved.floors.begin() + row );
                std::copy_n( native.outside_cache[page.x + x].data() + page.y, SEEY,
                             saved.outside.begin() + row );
                if( !uniform ) {
                    for( int y = 0; y < SEEY; ++y ) {
                        const point_sm_ms local( x, y );
                        saved.terrain[row + y] = sub->get_ter( local );
                        saved.furniture[row + y] = sub->get_furn( local );
                    }
                }
            }
        }
        return saved;
    }
};

sky_sampling_cache::sky_sampling_cache() : data_( std::make_unique<impl>() ) {}
sky_sampling_cache::~sky_sampling_cache() = default;

void sky_sampling_cache::reset()
{
    *data_ = impl{};
}

void sky_sampling_cache::begin_frame( const map &here )
{
    if( data_->owner != &here ) {
        reset();
        data_->owner = &here;
    }
    ++data_->frame;
    data_->side = here.getmapsize();
    data_->frame_pages.assign( data_->side * data_->side, nullptr );
    data_->levels.fill( nullptr );
    data_->stats = {};
    for( auto it = data_->pages.begin(); it != data_->pages.end(); ) {
        if( it->second->used + 2 < data_->frame ) {
            it = data_->pages.erase( it );
        } else {
            ++it;
        }
    }
}

static block_light_topology sample_receiver_air( const fp3d_snapshot::scene_snapshot &scene,
        const map &here, sky_sampling_cache *cache, std::vector<std::uint8_t> *occupied );

const scene_sky_inputs &sky_sampling_cache::sample_scene(
    const fp3d_snapshot::scene_snapshot &scene, const map &here )
{
    auto &d = *data_;
    const int old_side = d.side;
    begin_frame( here );
    const bool same_grid = scene.geometry_generation && d.geometry &&
                           d.map_origin == here.get_abs_sub() && d.side == old_side &&
                           d.blind == scene.player_blind && d.camera == scene.camera_geometry;
    const bool retained = same_grid && scene.geometry_generation == d.geometry;
    const bool mask_only = same_grid && scene.camera_geometry && scene.visibility_base == d.geometry;
    if( !retained && !mask_only ) {
        d.occupied.clear();
        d.lowest = OVERMAP_HEIGHT;
        for( const auto &tile : scene.cells ) {
            d.lowest = std::min( d.lowest, tile.position.z() - 1 );
        }
        d.lowest = std::max( d.lowest, -OVERMAP_DEPTH );
    }
    // Air reaches one level below a slab. Validate all potential source and
    // roof pages, including previously rejected opaque or dirty cells. Actor
    // motion alone cannot change these world-coordinate inputs.
    if( here.supports_zlevels() ) {
        for( int x = 0; x < d.side; ++x ) {
            for( int y = 0; y < d.side; ++y ) {
                auto &page = d.page_at( tripoint_bub_ms( x * SEEX, y * SEEY, 0 ) );
                for( int z = d.lowest; z <= OVERMAP_HEIGHT; ++z ) {
                    d.layer_at( page, z );
                }
            }
        }
    }
    const bool unchanged_pages = here.supports_zlevels() && d.inputs_revision == d.revision;
    d.inputs.reused = retained && unchanged_pages;
    if( !d.inputs.reused ) {
        const bool check_air = !mask_only || !unchanged_pages ||
                               std::any_of( scene.visibility_changes.begin(), scene.visibility_changes.end(),
        [&]( size_t i ) {
            return scene.cells[i].floor_present || scene.cells[i].ceiling_present;
        } );
        // Camera exposure sees physical ceilings independently of the orbit
        // mask. Re-sample changed slab receivers first. Reuse sky seeds only
        // when every native page and the exact receiver set still agree.
        if( check_air ) {
            auto air = sample_receiver_air( scene, here, this, &d.occupied );
            d.inputs.reused = mask_only && unchanged_pages && air == d.inputs.receiver_air;
            if( !d.inputs.reused ) {
                d.inputs.receiver_air = std::move( air );
            }
        } else {
            d.inputs.reused = true;
        }
        if( !d.inputs.reused ) {
            d.inputs.exposed = capture_sky_exposure( scene, here, d.inputs.receiver_air, this );
        }
        d.geometry = here.supports_zlevels() ? scene.geometry_generation : 0;
        d.map_origin = here.get_abs_sub();
        d.blind = scene.player_blind;
        d.camera = scene.camera_geometry;
        d.inputs_revision = d.revision;
    }
    return d.inputs;
}

bool sky_sampling_cache::active_for( const map &here ) const
{
    return data_->owner == &here;
}

const sky_sampling_stats &sky_sampling_cache::stats() const
{
    return data_->stats;
}

int sky_sampling_cache::sky_at( const tripoint_bub_ms &p )
{
    auto &page = data_->page_at( p );
    if( page.roof_frame != data_->frame || p.z() < page.roof_min_z ) {
        page.roof_frame = data_->frame;
        page.roof_min_z = std::min( page.roof_min_z, p.z() );
        std::array<sample_layer *, native_levels> roofs{};
        bool changed = false;
        // Only fetch underground cache layers where a sample actually needs them.
        for( int z = page.roof_min_z; z <= OVERMAP_HEIGHT; ++z ) {
            const auto index = sky_level_index( z );
            roofs[index] = &data_->layer_at( page, z );
            changed |= page.roof_revisions[index] != roofs[index]->revision;
            page.roof_revisions[index] = roofs[index]->revision;
        }
        if( !changed ) {
            ++data_->stats.reused_roof_pages;
        } else {
            ++data_->stats.rebuilt_roof_pages;
            for( auto &layer : page.sky ) {
                layer.fill( 0 );
            }
            const auto open_air = ter_str_id( "t_open_air" ).id();
            for( size_t cell = 0; cell < page_cells; ++cell ) {
                int incoming = max_block_light;
                for( int z = OVERMAP_HEIGHT; z >= page.roof_min_z && incoming > 0; --z ) {
                    const auto index = sky_level_index( z );
                    const auto &roof = *roofs[index];
                    if( roof.dirty || roof.dirty_floor ||
                        roof.transparency[cell] <= LIGHT_TRANSPARENCY_SOLID ) {
                        break;
                    }
                    page.sky[index][cell] = static_cast<std::uint8_t>( incoming );
                    if( z == page.roof_min_z || roof.floors[cell] ) {
                        break;
                    }
                    const auto terrain = roof.terrain_at( cell );
                    if( roof.loaded && terrain != open_air && fp3d_snapshot::is_glass_roof( terrain.obj() ) ) {
                        incoming -= glass_light_loss;
                    }
                }
            }
        }
    }
    return page.sky[sky_level_index( p.z() )][page_index( p )];
}

std::optional<block_light_cell> sky_sampling_cache::receiver_at( const tripoint_bub_ms &p )
{
    auto &page = data_->page_at( p );
    auto &source = data_->layer_at( page, p.z() );
    if( source.air_revision != source.revision ) {
        source.air_revision = source.revision;
        source.air.reset();
    }
    if( !source.air ) {
        source.air = std::make_unique<std::array<air_entry, page_cells>>();
    }
    const auto index = page_index( p );
    auto &entry = source.air->at( index );
    if( entry.examined && !entry.light ) {
        ++data_->stats.reused_air_samples;
        return std::nullopt;
    }
    const map &here = *data_->owner;
    if( !entry.examined && ( !source.loaded || source.dirty ||
                             source.transparency[index] <= LIGHT_TRANSPARENCY_SOLID ||
                             !here.is_open_air( p ) || here.has_floor( p ) ) ) {
        entry.examined = true;
        ++data_->stats.rebuilt_air_samples;
        return std::nullopt;
    }
    const auto above = p + tripoint_rel_ms::above;
    const bool inbounds = here.inbounds( above );
    const auto ceiling = inbounds ? here.ter( above ) : ter_id{};
    const bool capped = inbounds && here.has_floor( above );
    if( entry.examined && entry.ceiling == ceiling && entry.capped == capped ) {
        ++data_->stats.reused_air_samples;
        return entry.light;
    }
    ++data_->stats.rebuilt_air_samples;
    entry.examined = true;
    entry.ceiling = ceiling;
    entry.capped = capped;
    const auto bit = []( light_face face ) {
        return static_cast<std::uint8_t>( face );
    };
    block_light_cell air;
    air.open_faces = bit( light_face::north ) | bit( light_face::south ) |
                     bit( light_face::east ) | bit( light_face::west ) | bit( light_face::down );
    if( !capped ) {
        air.open_faces |= bit( light_face::up );
    }
    air.glass_above = inbounds && fp3d_snapshot::is_glass_roof( ceiling.obj() );
    entry.light = air;
    return entry.light;
}

block_light_topology capture_receiver_air( const fp3d_snapshot::scene_snapshot &scene, const map &here,
        sky_sampling_cache *cache )
{
    return sample_receiver_air( scene, here, cache, nullptr );
}

static block_light_topology sample_receiver_air( const fp3d_snapshot::scene_snapshot &scene,
        const map &here, sky_sampling_cache *cache, std::vector<std::uint8_t> *occupied )
{
    block_light_topology result;
    if( !here.supports_zlevels() || scene.player_blind ) {
        return result;
    }
    const int width = here.getmapsize() * SEEX;
    const int height = here.getmapsize() * SEEY;
    const auto floor_area = static_cast<std::size_t>( width ) * height;
    std::vector<std::uint8_t> visited;
    const auto index = [&]( const tripoint_bub_ms &point ) {
        return ( point.z() + OVERMAP_DEPTH ) * floor_area +
               static_cast<std::size_t>( point.y() ) * width + point.x();
    };
    if( occupied && !occupied->empty() ) {
        visited = *occupied;
    } else {
        visited.resize( floor_area * native_levels );
        for( const auto &tile : scene.cells ) {
            const auto point = here.get_bub( tile.position );
            if( here.inbounds( point ) ) {
                visited[index( point )] = 1;
            }
        }
        if( occupied ) {
            *occupied = visited;
        }
    }
    std::size_t examined = 0;
    constexpr std::size_t max_receiver_air = 64 * 1024;
    const auto bit = []( light_face face ) { return static_cast<std::uint8_t>( face ); };
    for( const auto &tile : scene.cells ) {
        if( tile.known != fp3d_snapshot::knowledge::visible ||
            ( !tile.floor_present && !tile.ceiling_present ) ) {
            continue;
        }
        // Add the air touching both the center and exposed edges of the real
        // slab, not a general fill for rooms missing from the snapshot.
        const auto point = here.get_bub( tile.position );
        for( int dz = tile.ceiling_present ? 0 : -1; dz >= -1; --dz ) {
            const auto receiver = point + tripoint_rel_ms( 0, 0, dz );
            for( const auto &delta : { tripoint_rel_ms::zero, tripoint_rel_ms::north,
                     tripoint_rel_ms::south, tripoint_rel_ms::east, tripoint_rel_ms::west } ) {
                if( examined >= max_receiver_air ) {
                    return result;
                }
                const auto at = receiver + delta;
                if( !here.inbounds( at ) ) {
                    continue;
                }
                auto &seen = visited[index( at )];
                if( seen ) {
                    continue;
                }
                seen = 1;
                ++examined;
                if( cache && cache->active_for( here ) ) {
                    if( const auto air = cache->receiver_at( at ) ) {
                        result.emplace( here.get_abs( at ), *air );
                    }
                    continue;
                }
                if( !here.is_open_air( at ) || here.has_floor( at ) ) {
                    continue;
                }
                const auto &level = here.get_cache_ref( at.z() );
                if( level.transparency_cache_dirty.any() ||
                    level.transparency_cache[at.xy()] <= LIGHT_TRANSPARENCY_SOLID ) {
                    continue;
                }
                const auto above = at + tripoint_rel_ms::above;
                const bool capped = here.inbounds( above ) && here.has_floor( above );
                block_light_cell air;
                air.open_faces = bit( light_face::north ) | bit( light_face::south ) |
                                 bit( light_face::east ) | bit( light_face::west ) | bit( light_face::down );
                if( !capped ) {
                    air.open_faces |= bit( light_face::up );
                }
                if( here.inbounds( above ) ) {
                    air.glass_above = fp3d_snapshot::is_glass_roof( here.ter( above ).obj() );
                }
                result.emplace( here.get_abs( at ), air );
            }
        }
    }
    return result;
}

std::vector<block_light_source> capture_sky_exposure( const fp3d_snapshot::scene_snapshot &scene,
        const map &here, const block_light_topology &receiver_air, sky_sampling_cache *cache )
{
    const bool use_cache = cache && cache->active_for( here );
    const bool zlevels = here.supports_zlevels();
    const int width = here.getmapsize() * SEEX;
    const int height = here.getmapsize() * SEEY;
    struct sky_column {
        std::array<std::uint8_t, native_levels> levels{};
        int lowest_sample = OVERMAP_HEIGHT + 1;
    };
    std::vector<sky_column> columns( zlevels && !use_cache ? static_cast<std::size_t>( width ) * height : 0 );
    const int submaps_per_side = here.getmapsize();
    std::vector<std::array<const submap *, native_levels>> roof_submaps(
                zlevels && !use_cache ? submaps_per_side * submaps_per_side : 0 );
    struct sky_layer {
        const level_cache *cache = nullptr;
        bool transparency_dirty = false;
    };
    std::array<sky_layer, native_levels> levels{};
    const auto level_at = [&]( int z ) -> const sky_layer & {
        auto &layer = levels[sky_level_index( z )];
        if( !layer.cache ) {
            layer.cache = &here.get_cache_ref( z );
            layer.transparency_dirty = layer.cache->transparency_cache_dirty.any();
        }
        return layer;
    };
    const auto open_air = ter_str_id( "t_open_air" ).id();
    std::vector<block_light_source> exposed;
    const auto exposure_at = [&]( const tripoint_abs_ms &position, bool glass_ceiling ) {
        const auto at = here.get_bub( position );
        if( !here.inbounds( at ) || ( at.z() < 0 && !zlevels ) ) {
            return;
        }
        const auto &layer = level_at( at.z() );
        const auto &level = *layer.cache;
        const auto point = at.xy();
        // Native outside_cache deliberately marks every negative Z as indoors.
        // Below ground use the vertical roof proof, never that flag.
        if( ( at.z() >= 0 && level.outside_cache_dirty ) || layer.transparency_dirty ||
            level.transparency_cache[point] <= LIGHT_TRANSPARENCY_SOLID ) {
            return;
        }
        if( !zlevels ) {
            if( level.outside_cache[point] && !glass_ceiling ) {
                exposed.push_back( { position, max_block_light } );
            }
            return;
        }
        const auto reaches_receiver = [&]( int light ) {
            return light > 0 && ( at.z() < 0 || light < max_block_light ||
                                  ( level.outside_cache[point] && !glass_ceiling ) );
        };
        if( use_cache ) {
            const int light = cache->sky_at( at );
            if( reaches_receiver( light ) ) {
                exposed.push_back( { position, light } );
            }
            return;
        }
        auto &column = columns[static_cast<std::size_t>( point.y() ) * width + point.x()];
        if( column.lowest_sample > at.z() ) {
            column.lowest_sample = std::min( 0, at.z() );
            // A floor receives sky light on its top side. Glass transmits
            // that light to the next storey, even when the roof is out of view.
            const auto [submap_pos, local] = project_remain<coords::sm>( point );
            auto &roof_stack = roof_submaps[submap_pos.y() * submaps_per_side + submap_pos.x()];
            int incoming = max_block_light;
            for( int z = OVERMAP_HEIGHT; z >= column.lowest_sample && incoming > 0; --z ) {
                const auto index = sky_level_index( z );
                const auto &roof_layer = level_at( z );
                const auto &above = *roof_layer.cache;
                if( above.floor_cache_dirty || roof_layer.transparency_dirty ||
                    above.transparency_cache[point] <= LIGHT_TRANSPARENCY_SOLID ) {
                    break;
                }
                column.levels[index] = static_cast<std::uint8_t>( incoming );
                if( z == column.lowest_sample || above.floor_cache[point] ) {
                    break;
                }
                // The native floor cache already treats TRANSPARENT_FLOOR as open.
                auto &roof_submap = roof_stack[index];
                if( !roof_submap ) {
                    roof_submap = here.maptile_at( tripoint_bub_ms( point, z ) ).wrapped_submap();
                }
                if( roof_submap ) {
                    const auto terrain = roof_submap->get_ter( local );
                    if( terrain != open_air && fp3d_snapshot::is_glass_roof( terrain.obj() ) ) {
                        incoming -= glass_light_loss;
                    }
                }
            }
        }
        const int light = column.levels[sky_level_index( at.z() )];
        if( reaches_receiver( light ) ) {
            exposed.push_back( { position, light } );
        }
    };
    for( const auto &tile : scene.cells ) {
        // Camera geometry may include valid static surfaces not directly
        // seen by the avatar; never cut through their actual ceiling.
        if( ( tile.known != fp3d_snapshot::knowledge::visible && !scene.camera_geometry &&
              !tile.exterior_only ) || tile.cutaway_ceiling ||
            ( tile.ceiling_present && !tile.glass_ceiling ) ) {
            continue;
        }
        exposure_at( tile.position, tile.glass_ceiling );
    }
    for( const auto &[position, air] : receiver_air ) {
        if( air.passes( light_face::up ) || air.glass_above ) {
            exposure_at( position, air.glass_above );
        }
    }
    return exposed;
}

block_light_levels scene_sky_light( const fp3d_snapshot::scene_snapshot &scene, const map &here,
                                    const block_light_topology &receiver_air )
{
    return propagate_scene_lights( scene, 0.f, receiver_air,
                                   capture_sky_exposure( scene, here, receiver_air ) ).sky;
}
} // namespace fp3d_iris
#endif
