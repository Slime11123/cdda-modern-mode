#include "fp3d_targeting.h"
#include "realtime_collision.h"
#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#include <unordered_map>
#include "fp3d_cell_index.h"
#include "fp3d_camera.h"
#include "fp3d_model_profile.h"
#include "fp3d_udp_plants.h"
#include "fp3d_vehicle_interior.h"
#include "fp3d_materials.h"
#include "fp3d_snapshot.h"
#include "fp3d_item_float.h"
#include "fp3d_pit.h"
#include "fp3d_ramp.h"
#include "fp3d_scene.h"
namespace fp3d_targeting
{
namespace
{
using vector3 = std::array<float, 3>;

// A slab test also handles horizontal floors and vertical sprite planes.
std::optional<float> intersect( const vector3 &eye, const vector3 &direction,
                                const vector3 &low, const vector3 &high, float max_reach, bool round = false )
{
    float enter = 0;
    float leave = max_reach;
    for( int axis = 0; axis < 3; ++axis ) {
        if( std::abs( direction[axis] ) < .000001f ) {
            if( eye[axis] < low[axis] || eye[axis] > high[axis] ) {
                return std::nullopt;
            }
        } else {
            float a = ( low[axis] - eye[axis] ) / direction[axis];
            float b = ( high[axis] - eye[axis] ) / direction[axis];
            if( a > b ) {
                std::swap( a, b );
            }
            enter = std::max( enter, a );
            leave = std::min( leave, b );
            if( enter > leave ) {
                return std::nullopt;
            }
        }
    }
    if( round ) {
        const float radius_x = ( high[0] - low[0] ) / 2;
        const float radius_y = ( high[1] - low[1] ) / 2;
        const float x = ( eye[0] - ( low[0] + high[0] ) / 2 ) / radius_x;
        const float y = ( eye[1] - ( low[1] + high[1] ) / 2 ) / radius_y;
        const float dx = direction[0] / radius_x;
        const float dy = direction[1] / radius_y;
        const float a = dx * dx + dy * dy;
        const float b = x * dx + y * dy;
        const float c = x * x + y * y - 1;
        if( a < .000001f ) {
            if( c > 0 ) {
                return std::nullopt;
            }
        } else {
            const float discriminant = b * b - a * c;
            if( discriminant < 0 ) {
                return std::nullopt;
            }
            enter = std::max( enter, ( -b - std::sqrt( discriminant ) ) / a );
            leave = std::min( leave, ( -b + std::sqrt( discriminant ) ) / a );
            if( enter > leave ) {
                return std::nullopt;
            }
        }
    }
    return enter >= fp3d_camera::near_clip ? std::optional<float>( enter ) : std::nullopt;
}

std::optional<float> intersect_pit_face( const vector3 &eye, const vector3 &ray,
                                        const vector3 &a, const vector3 &b, const vector3 &c )
{
    const vector3 u{ b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    const vector3 v{ c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    const float area = u[0] * v[2] - v[0] * u[2];
    const float dx = ( u[1] * v[2] - v[1] * u[2] ) / area;
    const float dz = ( u[0] * v[1] - v[0] * u[1] ) / area;
    const float denominator = ray[1] - dx * ray[0] - dz * ray[2];
    if( std::abs( denominator ) < .000001f ) {
        return std::nullopt;
    }
    const float distance = ( a[1] - eye[1] + dx * ( eye[0] - a[0] ) +
                             dz * ( eye[2] - a[2] ) ) / denominator;
    const float x = eye[0] + distance * ray[0] - a[0];
    const float z = eye[2] + distance * ray[2] - a[2];
    const float s = ( x * v[2] - z * v[0] ) / area;
    const float t = ( u[0] * z - u[2] * x ) / area;
    return s >= 0.f && t >= 0.f && s + t <= 1.f ? std::optional<float>( distance ) : std::nullopt;
}
}

std::optional<target> ray( const fp3d_snapshot::scene_snapshot &scene, float yaw, float pitch,
                           fp3d_camera::offset offset, float max_reach,
                           float screen_x, float screen_y, float aspect, bool camera_facing_sprites,
                           bool current_storey_only, float open_structure_opacity, bool dialogue_pick )
{
    if( !std::isfinite( yaw ) || !std::isfinite( pitch ) ||
        !std::isfinite( offset.x ) || !std::isfinite( offset.y ) ||
        !std::isfinite( offset.height ) ||
        !std::isfinite( screen_x ) || !std::isfinite( screen_y ) ) {
        return std::nullopt;
    }
    // The overhead camera stands tens of tiles from its pivot, so the bound has
    // to cover the whole distance the caller may legitimately pick through.
    const float reach = std::clamp( max_reach, 1.0f, 160.0f );
    constexpr float radians = 3.14159265358979323846f / 180;
    const float sy = std::sin( yaw * radians );
    const float cy = std::cos( yaw * radians );
    const float cp = std::cos( pitch * radians );
    const float sp = std::sin( pitch * radians );
    // x/y are native horizontal coordinates; z is height in render units.
    const vector3 eye{ offset.x, offset.y, offset.height };
    // Centre ray, exactly the camera direction the renderer uses.
    const vector3 forward{ sy * cp, -cy * cp, -sp };
    // Off-centre rays reuse the same camera basis as the projection: a plain
    // rotation of the view direction by the frustum tangents.
    const float tangent = fp3d_camera::horizontal_tangent();
    const float safe_aspect = aspect > .000001f ? aspect : 1.0f;
    const float tan_h = screen_x * tangent;
    const float tan_v = screen_y * tangent / safe_aspect;
    // right = ( cos(yaw), sin(yaw), 0 ), up = ( sp*sin(yaw), -sp*cos(yaw), cp ).
    vector3 direction{
        forward[0] + cy * tan_h + sp * sy * tan_v,
        forward[1] + sy * tan_h - sp * cy * tan_v,
        forward[2] + cp * tan_v
    };
    const float length = std::sqrt( direction[0] * direction[0] + direction[1] * direction[1] +
                                    direction[2] * direction[2] );
    if( length < .000001f ) {
        return std::nullopt;
    }
    direction[0] /= length;
    direction[1] /= length;
    direction[2] /= length;
    float nearest = reach + .001f;
    float nearest_opaque = nearest;
    float nearest_solid = nearest;
    tripoint_abs_ms solid_position = tripoint_abs_ms::zero;
    // Tile of the nearest opaque surface. A visible actor is not hidden by the
    // floor, the ceiling or the low furniture of the tile it stands on.
    tripoint_abs_ms nearest_opaque_position = tripoint_abs_ms::zero;
    std::vector<std::pair<tripoint_abs_ms, float>> storage_hits;
    std::optional<target> result;
    std::vector<const fp3d_snapshot::cell *> local;
    // Swept box of the tested ray: it keeps the cell scan proportional to the
    // segment instead of the whole snapshot, and it also works when the eye is
    // far outside the visible square (the overhead camera).
    const vector3 far{ eye[0] + direction[0] * reach, eye[1] + direction[1] * reach,
                       eye[2] + direction[2] * reach };
    const float low_x = std::min( eye[0], far[0] ) - 1.5f;
    const float high_x = std::max( eye[0], far[0] ) + 1.5f;
    const float low_y = std::min( eye[1], far[1] ) - 1.5f;
    const float high_y = std::max( eye[1], far[1] ) + 1.5f;
    const float low_z = std::min( eye[2], far[2] ) - fp3d_camera::floor_height;
    const float high_z = std::max( eye[2], far[2] ) + fp3d_camera::floor_height;
    // Published geometry outlives many camera poses. Store only ordinals so
    // each ray still uses the current cutaway, contents and entity positions.
    // Unpublished snapshots have no identity guarantee and rebuild each time.
    struct pick_grid {
        struct row {
            size_t begin;
            size_t end;
            int y;
            int z;
        };
        unsigned geometry = 0;
        size_t count = 0;
        const fp3d_snapshot::cell *allocation = nullptr;
        fp3d_cell_index cells;
        std::unordered_map<size_t, std::vector<size_t>> duplicates;
        std::vector<row> rows;
    };
    static thread_local pick_grid grid;
    if( !scene.render_generation || !scene.geometry_generation ||
        grid.geometry != scene.geometry_generation || grid.count != scene.cells.size() ||
        grid.allocation != scene.cells.data() ) {
        grid.allocation = scene.cells.data();
        grid.geometry = scene.render_generation ? scene.geometry_generation : 0;
        grid.count = scene.cells.size();
        grid.rows.clear();
        grid.cells.rebuild( scene.cells );
        grid.duplicates.clear();
        for( size_t i = 0; i < grid.count; ++i ) {
            const auto &p = scene.cells[i].position;
            if( grid.rows.empty() || grid.rows.back().y != p.y() || grid.rows.back().z != p.z() ) {
                grid.rows.push_back( { i, i, p.y(), p.z() } );
            }
            ++grid.rows.back().end;
            const auto first = grid.cells.ordinal( p );
            if( first && *first != i ) {
                grid.duplicates[*first].push_back( i );
            }
        }
    }
    // Runs preserve publication order, including sparse or unsorted peer
    // scenes. Equal-depth surfaces therefore keep the original tie break.
    for( const auto &row : grid.rows ) {
        if( current_storey_only && row.z != scene.origin.z() ) {
            continue;
        }
        const float y = row.y - scene.origin.y();
        const float height = ( row.z - scene.origin.z() ) * fp3d_camera::floor_height;
        if( y < low_y || y > high_y || height + fp3d_camera::floor_height < low_z || height > high_z ) {
            continue;
        }
        for( size_t i = row.begin; i < row.end; ++i ) {
            const auto &tile = scene.cells[i];
            const float x = tile.position.x() - scene.origin.x();
            if( x >= low_x && x <= high_x && !fp3d_snapshot::hidden_by_cutaway( scene, tile ) ) {
                local.push_back( &tile );
            }
        }
    }
    const auto cell_at = [&]( const tripoint_abs_ms &p ) -> const fp3d_snapshot::cell * {
        const auto i = grid.cells.ordinal( p );
        if( !i ) {
            return nullptr;
        }
        const auto &tile = scene.cells[*i];
        if( !fp3d_snapshot::hidden_by_cutaway( scene, tile ) ) {
            return &tile;
        }
        // Only a later duplicate could replace a masked first entry.
        const auto extra = grid.duplicates.find( *i );
        if( extra != grid.duplicates.end() ) {
            for( size_t j : extra->second ) {
                const auto &other = scene.cells[j];
                if( !fp3d_snapshot::hidden_by_cutaway( scene, other ) ) {
                    return &other;
                }
            }
        }
        return nullptr;
    };
    const auto monster_walls = camera_facing_sprites ?
                               fp3d_scene::monster_cutaway_walls( scene, offset, cell_at ) :
                               std::unordered_set<tripoint_abs_ms>{};
    const auto wall_at = [&]( const tripoint_abs_ms & p ) {
        const auto *tile = cell_at( p );
        return tile && ( tile->kind == fp3d_snapshot::terrain_kind::wall ||
                         tile->kind == fp3d_snapshot::terrain_kind::glass ||
                         tile->kind == fp3d_snapshot::terrain_kind::window );
    };
    const auto table_at = [&]( const tripoint_abs_ms &p ) {
        const auto *tile = cell_at( p );
        return tile && fp3d_furniture::chair_table( tile->furniture );
    };
    for( const auto *tile : local ) {
        const auto p = tile->position - scene.origin;
        const float x = p.x();
        const float y = p.y();
        const float z = p.z() * fp3d_camera::floor_height;
        const auto *support = fp3d_ramp::support( *tile, cell_at );
        const bool slope_guardrail = support && support != tile;
        if( slope_guardrail && fp3d_ramp::covered( *support,
            cell_at( support->position + tripoint_rel_ms::above ) ) &&
            cell_at( tile->position + tripoint_rel_ms::above ) ) {
            continue;
        }
        const auto rail_plane = slope_guardrail ? fp3d_ramp::plane( *support, cell_at ) :
                                fp3d_ramp::surface{};
        vector3 box_eye = eye;
        vector3 box_direction = direction;
        box_eye[2] -= rail_plane.height( eye[0] - x, eye[1] - y );
        box_direction[2] -= rail_plane.dx * direction[0] + rail_plane.dy * direction[1];
        const auto accept = [&]( const std::optional<float> &hit, const edge_outline &outline,
                                 kind type = kind::terrain ) {
            if( !hit || *hit < fp3d_camera::near_clip || *hit > reach ) {
                return;
            }
            const bool visible = tile->known == fp3d_snapshot::knowledge::visible && !tile->exterior_only;
            if( visible && ( type == kind::furniture || type == kind::appliance ) &&
                fp3d_furniture::shows_contents( tile->furniture->shape ) ) {
                storage_hits.emplace_back( tile->position, *hit );
            } else if( *hit < nearest_opaque ) {
                nearest_opaque = *hit;
                nearest_opaque_position = tile->position;
            }
            // Keep a second depth for dialogue. Glass remains selectable when
            // the reticle misses the visible speaker, and still blocks other actions.
            const bool pane = visible && type == kind::terrain &&
                              ( tile->kind == fp3d_snapshot::terrain_kind::glass ||
                                ( tile->kind == fp3d_snapshot::terrain_kind::window &&
                                  tile->pane == fp3d_snapshot::window_pane::glazed ) );
            if( dialogue_pick && !pane && *hit < nearest_solid ) {
                nearest_solid = *hit;
                solid_position = tile->position;
            }
            if( *hit < nearest ) {
                nearest = *hit;
                result.reset();
                if( visible ) {
                    result = target{ scene.origin, tile->position, type,
                                     type == kind::appliance ? tile->appliance :
                                     type == kind::furniture ? tile->furniture->id : tile->terrain, outline };
                }
            }
        };
        const auto box = [&]( float dx, float dy, float width, float depth, float bottom, float top,
                              kind type = kind::terrain, bool flat = false, bool round = false ) {
            const float left = x + dx - width / 2;
            const float right = x + dx + width / 2;
            const float north = y + dy - depth / 2;
            const float south = y + dy + depth / 2;
            const float base = z + ( flat ? top : bottom );
            accept( intersect( box_eye, box_direction, { left, north, z + bottom },
                               { right, south, z + top }, reach, round ),
            { {{ { left, base + rail_plane.height( left - x, north - y ), north },
                    { right, base + rail_plane.height( right - x, north - y ), north },
                    { right, base + rail_plane.height( right - x, south - y ), south },
                    { left, base + rail_plane.height( left - x, south - y ), south } }},
                flat ? 0 : top - bottom }, type );
        };
        if( tile->furniture ) {
            const auto shape = tile->furniture->shape;
            const unsigned links = fp3d_scene::bed_links( *tile, cell_at );
            const unsigned facing = shape == fp3d_furniture::kind::road_barricade ?
                                    fp3d_scene::furniture_facing( *tile, cell_at ) :
                                    links ? 0 : shape == fp3d_furniture::kind::chair ||
                                    shape == fp3d_furniture::kind::camp_chair ?
                                    fp3d_furniture::facing( shape, {},
            { table_at( tile->position + tripoint_rel_ms::north ),
              table_at( tile->position + tripoint_rel_ms::east ),
              table_at( tile->position + tripoint_rel_ms::south ),
              table_at( tile->position + tripoint_rel_ms::west ) } ) :
            fp3d_furniture::facing( shape, {
                wall_at( tile->position + tripoint_rel_ms::north ),
                wall_at( tile->position + tripoint_rel_ms::east ),
                wall_at( tile->position + tripoint_rel_ms::south ),
                wall_at( tile->position + tripoint_rel_ms::west )
            } );
            unsigned index = 0;
            for( const auto &original : fp3d_models::object_parts( shape, tile->furniture->id ) ) {
                const auto segment = links ? fp3d_furniture::bed_segment_part( shape, index, links ) :
                                     std::optional<fp3d_furniture::part>( original );
                ++index;
                if( !segment ) {
                    continue;
                }
                const auto part = fp3d_furniture::rotated( *segment, ( facing + 4 - tile->furniture_turns ) % 4 );
                box( part.x, part.z, part.width, part.depth, part.bottom, part.top,
                     tile->appliance.empty() ? kind::furniture : kind::appliance, false, part.round );
            }
        }
        if( tile->kind == fp3d_snapshot::terrain_kind::ladder ||
            tile->kind == fp3d_snapshot::terrain_kind::downspout ) {
            const auto facing = fp3d_furniture::facing( fp3d_furniture::kind::cabinet,
            { wall_at( tile->position + tripoint_rel_ms::north ),
              wall_at( tile->position + tripoint_rel_ms::east ),
              wall_at( tile->position + tripoint_rel_ms::south ),
              wall_at( tile->position + tripoint_rel_ms::west ) } );
            for( const auto &original : fp3d_snapshot::climb_parts( *tile ) ) {
                const auto part = fp3d_furniture::rotated( original, facing );
                box( part.x, part.z, part.width, part.depth, part.bottom, part.top,
                     kind::terrain, false, part.round );
            }
        }
        const auto pick_plant = [&]( float base, float height, float width ) {
            for( const float diagonal : {
                     -1.0f, 1.0f
                 } ) {
                const float denominator = direction[1] - diagonal * direction[0];
                if( std::abs( denominator ) < .000001f ) {
                    continue;
                }
                const float distance = ( y - eye[1] + diagonal * ( eye[0] - x ) ) / denominator;
                const float across = eye[0] + distance * direction[0] - x;
                const float up = eye[2] + distance * direction[2] - base;
                if( std::abs( across ) <= width / 2 && up >= 0.f && up <= height ) {
                    const float half = width / 2;
                    accept( distance, { {{ { x - half, base, y - diagonal * half },
                            { x + half, base, y + diagonal * half },
                            { x + half, base + height, y + diagonal * half },
                            { x - half, base + height, y - diagonal * half } }} } );
                }
            }
        };
        if( tile->vegetation_height > 0 ) {
            const float h = tile->vegetation_height;
            float base = z + fp3d_scene::water_surface_offset( *tile ) + .015f;
            if( tile->furniture && tile->vegetation.compare( 0, 12, "f_dirtmound_" ) == 0 ) {
                const auto &parts = fp3d_furniture::parts( tile->furniture->shape );
                if( !parts.empty() ) { base += parts.front().top * .86f; }
            }
            pick_plant( base, h, fp3d_models::undead() ? fp3d_models::udp_plant_width( tile->vegetation, h ) :
                        std::max( .9f, h <= 1.2f ? h : h * .7f ) );
        }
        if( fp3d_models::undead() && tile->furniture ) {
            const auto crop = fp3d_models::udp_planting( *tile->furniture );
            if( crop.height > 0 ) { pick_plant( z + crop.soil + .002f, crop.height, crop.width ); }
        }
        const auto *above = tile->ceiling_present || tile->goes_up || tile->is_ramp ?
                            cell_at( tile->position + tripoint_rel_ms::above ) : nullptr;
        const auto *terrain_prop = fp3d_furniture::world_prop( tile->terrain );
        const bool slope = terrain_prop && terrain_prop->shape == fp3d_furniture::kind::prop_earth_slope;
        if( slope || ( tile->is_ramp && !fp3d_ramp::covered( *tile, above ) ) ) {
            constexpr float h = fp3d_camera::floor_height;
            const auto ramp = slope ? fp3d_ramp::surface{ h / 2, 0, -h } : fp3d_ramp::plane( *tile, cell_at );
            const float denominator = direction[2] - ramp.dx * direction[0] - ramp.dy * direction[1];
            if( std::abs( denominator ) > .000001f ) {
                const float distance = ( z + ramp.height( eye[0] - x, eye[1] - y ) - eye[2] ) /
                                       denominator;
                if( std::abs( eye[0] + distance * direction[0] - x ) <= .5f &&
                    std::abs( eye[1] + distance * direction[1] - y ) <= .5f ) {
                    accept( distance, { {{ { x - .5f, z + ramp.height( -.5f, -.5f ), y - .5f },
                            { x + .5f, z + ramp.height( .5f, -.5f ), y - .5f },
                            { x + .5f, z + ramp.height( .5f, .5f ), y + .5f },
                            { x - .5f, z + ramp.height( -.5f, .5f ), y + .5f } }} } );
                }
            }
        }
        const float bowl = fp3d_pit::bowl_bottom( tile->terrain );
        if( fp3d_pit::has_model( tile ) || ( bowl && tile->floor_present && !tile->exterior_only ) ) {
            const unsigned links = bowl ? 0 : fp3d_pit::mesh_links( tile->position, cell_at );
            const vector3 pit_eye{ eye[0] - x, eye[2] - z, eye[1] - y };
            const vector3 pit_ray{ direction[0], direction[2], direction[1] };
            const auto corner_height = [&]( unsigned corner ) {
                return z + ( links & corner ? fp3d_pit::bottom : 0.f );
            };
            const edge_outline outline{ {{ { x - .5f, corner_height( fp3d_pit::northwest ), y - .5f },
                    { x + .5f, corner_height( fp3d_pit::northeast ), y - .5f },
                    { x + .5f, corner_height( fp3d_pit::southeast ), y + .5f },
                    { x - .5f, corner_height( fp3d_pit::southwest ), y + .5f } }} };
            fp3d_pit::triangles( links, [&]( const auto &a, const auto &b, const auto &c ) {
                accept( intersect_pit_face( pit_eye, pit_ray, a, b, c ), outline );
            }, bowl ? bowl : fp3d_pit::bottom );
        } else if( tile->floor_present && !tile->is_ramp ) {
            const auto *below = tile->goes_down || tile->terrain == "t_radio_tower" ?
                                cell_at( tile->position + tripoint_rel_ms::below ) : nullptr;
            const bool opening = tile->goes_down && ( tile->kind == fp3d_snapshot::terrain_kind::ladder ||
                                 ( below && below->goes_up ) );
            const bool tower_gap = tile->terrain == "t_radio_tower" &&
                                   below && below->terrain == "t_radio_tower";
            if( !opening && !tower_gap ) {
                box( 0, 0, 1, 1, -.08f, 0, kind::terrain, true );
            }
        }
        const bool upper_floor_surface = above && ( above->floor_present || above->is_ramp );
        if( !current_storey_only && tile->ceiling_present && !slope_guardrail && !upper_floor_surface &&
            !( tile->terrain == "t_radio_tower" && above && above->terrain == "t_radio_tower" ) ) {
            box( 0, 0, 1, 1, fp3d_camera::floor_height - .08f, fp3d_camera::floor_height - .08f );
        }
        if( fp3d_scene::stair_flight_visible( *tile, above ) ) {
            for( const auto &part : fp3d_snapshot::stair_parts( *tile ) ) {
                box( part.x, part.z, part.width, part.depth, part.bottom, part.top );
            }
        }
        using terrain = fp3d_snapshot::terrain_kind;
        const auto model_parts = [&] {
            // Avoid four neighbour lookups for every ordinary floor tile.
            const bool special = tile->kind == terrain::fence ||
                                 fp3d_snapshot::is_chain_gate( tile->terrain ) ||
                                 fp3d_snapshot::is_metal_gate( tile->terrain ) ||
                                 fp3d_snapshot::is_picket_gate( tile->terrain ) ||
                                 tile->terrain == "t_radio_tower" ||
                                 tile->terrain == "t_column" ||
                                 tile->terrain == "t_pillar" ||
                                 tile->terrain == "t_little_column" ||
                                 tile->terrain == "t_column_halfway";
            if( !special ) {
                return std::vector<fp3d_furniture::part>{};
            }
            const auto links = fp3d_snapshot::is_prison_barrier( tile->terrain ) ?
                               fp3d_scene::prison_barrier_links( *tile, cell_at ) :
                               fp3d_scene::fence_links( *tile, cell_at );
            const bool along_x = fp3d_snapshot::chain_gate_along_x( links );
            const bool open = fp3d_snapshot::fence_gate_open( tile->terrain );
            const float inward = open ? fp3d_scene::door_inward( *tile, along_x, false, cell_at ) : 0.f;
            if( fp3d_snapshot::is_chain_gate( tile->terrain ) ) {
                return fp3d_snapshot::chain_gate_parts( tile->terrain, along_x, inward );
            }
            return fp3d_snapshot::terrain_model_parts( tile->terrain, links, inward );
        }();
        if( const auto *prop = terrain_prop ) {
            if( fp3d_snapshot::is_connected_fence_prop( tile->terrain ) ) {
                for( const auto &part : fp3d_snapshot::terrain_model_parts( tile->terrain,
                         fp3d_scene::fence_links( *tile, cell_at ) ) ) {
                    box( part.x, part.z, part.width, part.depth, part.bottom, part.top );
                }
            } else if( !slope ) {
                const unsigned turn = fp3d_scene::world_prop_turn( *tile, *prop, cell_at );
                const auto &prop_parts = fp3d_models::undead() ?
                                         fp3d_models::object_parts( prop->shape, tile->terrain ) :
                                         fp3d_furniture::parts( prop->shape );
                for( const auto &original : prop_parts ) {
                    if( original.hollow && original.horizontal ) {
                        // Leave the center of a drain or access shaft open to picking.
                        const float radius = original.width * ( 1.f + original.inner ) / 4;
                        const float edge = original.width * ( 1.f - original.inner ) / 2;
                        for( int i = 0; i < 16; ++i ) {
                            const float a = i * .39269908f;
                            box( original.x + radius * std::cos( a ), original.z + radius * std::sin( a ),
                                 edge, edge, original.bottom, original.top );
                        }
                        continue;
                    }
                    const auto part = fp3d_furniture::rotated( original, ( 4 - turn ) % 4 );
                    box( part.x, part.z, part.width, part.depth, part.bottom, part.top,
                         kind::terrain, false, prop->shape == fp3d_furniture::kind::prop_stump && part.round );
                }
            }
        } else if( fp3d_scene::glass_wall( *tile ) || tile->terrain == "t_glass_railing" ) {
            const bool broken = fp3d_snapshot::broken_glass_wall( tile->terrain );
            for( const auto &part : fp3d_snapshot::glass_barrier_parts(
                     tile->terrain == "t_glass_railing", fp3d_scene::glass_barrier_links( *tile, cell_at ),
                     fp3d_scene::glass_wall_under_ceiling( *tile, cell_at( tile->position + tripoint_rel_ms::above ) ),
                     broken ) ) {
                if( !part.glass || !broken ) {
                    box( part.x, part.z, part.width, part.depth, part.bottom, part.top );
                }
            }
        } else if( !model_parts.empty() ) {
            for( const auto &part : model_parts ) {
                box( part.x, part.z, part.width, part.depth, part.bottom, part.top );
            }
        } else if( tile->kind == terrain::fence ) {
            for( const auto &part : fp3d_snapshot::fence_parts(
                fp3d_scene::fence_links( *tile, cell_at ),
                tile->terrain == "t_chainfence_posts" ||
                tile->terrain == "t_chickenwire_fence_post" ||
                tile->terrain == "t_fence_post" ) ) {
                box( part.x, part.z, part.width, part.depth, part.bottom, part.top );
            }
        } else if( tile->kind == terrain::wall || tile->kind == terrain::obstacle ) {
            const float top = monster_walls.count( tile->position ) ? fp3d_scene::cutaway_wall_height :
                              tile->kind == terrain::wall ? fp3d_camera::floor_height : 1.f;
            box( 0, 0, .98f, .98f, 0, top );
        } else if( tile->kind == terrain::closed_door || tile->kind == terrain::open_door ||
                   tile->kind == terrain::damaged_door || tile->kind == terrain::glass ||
                   tile->kind == terrain::window ) {
            const bool along_x = !fp3d_scene::opening_turn( *tile, cell_at );
            if( tile->kind == terrain::window ) {
                box( 0, 0, along_x ? 1 : .18f, along_x ? .18f : 1, 0, .9f );
                box( 0, 0, along_x ? 1 : .18f, along_x ? .18f : 1, 2.1f, fp3d_camera::floor_height );
                box( along_x ? -.46f : 0, along_x ? 0 : -.46f, along_x ? .08f : .22f,
                     along_x ? .22f : .08f, .9f, 2.1f );
                box( along_x ? .46f : 0, along_x ? 0 : .46f, along_x ? .08f : .22f,
                     along_x ? .22f : .08f, .9f, 2.1f );
                if( tile->pane != fp3d_snapshot::window_pane::opening &&
                    !fp3d_snapshot::broken_window_glass( tile->terrain ) ) {
                    box( 0, 0, along_x ? .84f : 0, along_x ? 0 : .84f, .9f, 2.1f );
                }
            } else {
                const bool swinging = tile->kind == terrain::open_door &&
                                      !fp3d_snapshot::closed_door_id( tile->terrain ).empty();
                const int partner_side = swinging ? fp3d_scene::wooden_door_partner( *tile, along_x, cell_at ) : 0;
                for( const auto &original : fp3d_snapshot::door_parts( tile->kind ) ) {
                    if( original.x * partner_side > 0.f ) {
                        continue;
                    }
                    const auto part = fp3d_furniture::rotated( original, along_x ? 0 : 3 );
                    box( part.x, part.z, part.width, part.depth, part.bottom, part.top );
                }
                if( swinging ) {
                    const float inward = fp3d_scene::door_inward( *tile, along_x, true, cell_at );
                    const auto leaf = fp3d_furniture::rotated( fp3d_snapshot::swing_door_part(
                        { 0, 0, .88f, .075f, .035f, 2.09f }, inward, partner_side < 0 ), along_x ? 0 : 3 );
                    box( leaf.x, leaf.z, leaf.width, leaf.depth, leaf.bottom, leaf.top );
                }
                if( tile->kind == terrain::glass ) {
                    box( 0, 0, along_x ? .88f : 0, along_x ? 0 : .88f,
                         .06f, fp3d_camera::floor_height - .08f );
                }
            }
        }
    }
    // P3-B: pick the actual native-mounted 3D car parts rather than the
    // terrain tile below the vehicle. Geometry stays in continuous mount
    // space, transformed by the SAME rotation as fp3d_vehicle::root().
    // The target carries the exact native occupancy tile plus part index:
    // the game thread MUST revalidate that identity before any action.
    for( const fp3d_vehicle::vehicle_view &car : scene.vehicles ) {
        if( current_storey_only && !car.continuous && car.origin.z() != scene.origin.z() ) {
            continue;
        }
        const tripoint_rel_ms rel = car.origin - scene.origin;
        const float cx = rel.x() + car.root_offset[0];
        const float cz = rel.y() + car.root_offset[1];
        const float base = rel.z() * fp3d_camera::floor_height + car.grade.lift;
        const float angle = car.angle_degrees * radians;
        const float cosine = std::cos( angle );
        const float sine = std::sin( angle );
        const auto local_vector = [&]( float x, float z, float y ) {
            const auto q = car.grade.rotate( x, y, z, true );
            return vector3{ cosine * q[0] + sine * q[2], -sine * q[0] + cosine * q[2], q[1] };
        };
        const vector3 eye_local = local_vector( eye[0] - cx, eye[1] - cz, eye[2] - base );
        const vector3 ray_local = local_vector( direction[0], direction[1], direction[2] );
        // Matching the enclosed-cabin geometry scale used for the opaque
        // vehicle pass. A detached or open frame remains natural height.
        const int frame_count = std::count_if( car.parts.begin(), car.parts.end(),
        []( const auto &p ) { return p.kind == fp3d_vehicle::role::frame; } );
        const int roof_count = std::count_if( car.parts.begin(), car.parts.end(),
        []( const auto &p ) { return p.kind == fp3d_vehicle::role::roof && !p.broken; } );
        const int door_count = std::count_if( car.parts.begin(), car.parts.end(),
        []( const auto &p ) { return p.kind == fp3d_vehicle::role::door; } );
        const int window_count = std::count_if( car.parts.begin(), car.parts.end(),
        []( const auto &p ) { return p.kind == fp3d_vehicle::role::window; } );
        const float vertical_scale = frame_count >= 5 &&
                                     ( roof_count >= 1 || ( door_count >= 2 && window_count >= 1 ) ) ?
                                     1.36f : 1.0f;
        const bool rolling_trash_can = fp3d_vehicle::is_rolling_trash_can( car );
        const auto leaves = fp3d_vehicle::open_door_bounds( car );
        const auto pick = [&]( const fp3d_vehicle::part_view &part, const fp3d_vehicle::door_bounds &bounds ) {
            const auto axes = [&]( const vector3 &v ) {
                return vector3{ v[0] * bounds.dx + v[1] * bounds.dz,
                                v[1] * bounds.dx - v[0] * bounds.dz, v[2] };
            };
            const auto hit = intersect( axes( eye_local ), axes( ray_local ),
                                        { bounds.left, bounds.near_z, bounds.bottom },
                                        { bounds.right, bounds.far_z, bounds.top }, reach );
                if( !hit || *hit >= nearest || *hit >= nearest_opaque - .015f ) {
                    return;
                }
                // Rendered outline shares the same rigid local mount root:
                // XZ corners rotate with the car; heights follow its cabin scale.
                edge_outline outline;
                outline.height = bounds.top - bounds.bottom;
                for( int corner = 0; corner != 4; ++corner ) {
                    const float x = ( corner == 0 || corner == 3 ) ? bounds.left : bounds.right;
                    const float z = corner <= 1 ? bounds.near_z : bounds.far_z;
                    const float lx = x * bounds.dx - z * bounds.dz;
                    const float lz = x * bounds.dz + z * bounds.dx;
                    const auto q = car.grade.rotate( cosine * lx - sine * lz, bounds.bottom, sine * lx + cosine * lz );
                    outline.corners[corner] = { cx + q[0], base + q[1], cz + q[2] };
                }
                if( car.grade.tilted() ) {
                    const auto up = car.grade.rotate( 0.f, outline.height, 0.f );
                    const auto raised = [&]( const std::array<float, 3> &p ) {
                        return std::array<float, 3>{ p[0] + up[0], p[1] + up[1], p[2] + up[2] };
                    };
                    for( size_t i = 0; i < 4; ++i ) {
                        const auto &a = outline.corners[i];
                        const auto &b = outline.corners[( i + 1 ) % 4];
                        outline.segments.push_back( { a, b } );
                        outline.segments.push_back( { raised( a ), raised( b ) } );
                        outline.segments.push_back( { a, raised( a ) } );
                    }
                }
                nearest = *hit;
                // The same selected car panel also occludes item/sprite picking;
                // otherwise items behind a solid door could replace this hit.
                if( nearest < nearest_solid ) {
                    nearest_solid = nearest;
                    solid_position = part.native_position;
                }
                if( nearest < nearest_opaque ) {
                    nearest_opaque = nearest;
                    nearest_opaque_position = part.native_position;
                }
                result = target{ scene.origin, part.native_position, kind::vehicle, part.id,
                                 outline, part.index, car.origin, part.mount_x, part.mount_y };
                result->vehicle_entity_id = car.realtime_entity_id;
        };
        for( const fp3d_vehicle::part_view &part : car.parts ) {
            const int storey = car.continuous ? part.native_position.z() : car.origin.z();
            if( current_storey_only && storey != scene.origin.z() ) {
                continue;
            }
            const auto *tile = cell_at( part.native_position );
            if( part.index < 0 || part.hidden || !tile ||
                tile->known != fp3d_snapshot::knowledge::visible || tile->exterior_only ) {
                continue; // never reveal a vehicle component behind LOS
            }
            if( rolling_trash_can && part.id == "xlframe" ) {
                continue;
            }
            using role = fp3d_vehicle::role;
            // Same-storey vehicle roofs are rendered as translucent cutaway
            // surfaces whenever zoom fading is active. They must neither win
            // the pick nor enter nearest_opaque and block interior objects.
            if( camera_facing_sprites && open_structure_opacity < 1.f &&
                storey == scene.origin.z() && part.kind == role::roof ) {
                continue;
            }
            if( part.kind == role::door && part.open && !part.broken ) {
                for( const auto &leaf : leaves ) {
                    if( leaf.index == part.index ) {
                        pick( part, leaf );
                    }
                }
                continue;
            }
            if( part.kind == role::window && !leaves.empty() &&
                std::any_of( car.parts.begin(), car.parts.end(), [&]( const auto &other ) {
                    return other.mount_x == part.mount_x && other.mount_y == part.mount_y &&
                           other.kind == role::door && other.open && !other.broken;
                } ) ) {
                continue; // The pane moves with the leaf, leaving a clear doorway.
            }
            float width = .82f, depth = .78f, bottom = .20f, top = 1.3f;
            float offset_x = 0.f;
            switch( part.kind ) {
                case role::wheel:
                    if( rolling_trash_can && part.id == "wheel_caster_large" ) {
                        width = .22f;
                        depth = 2.f * fp3d_vehicle::rolling_bin::wheel_z + .08f;
                        bottom = 0.f;
                        top = .225f;
                        offset_x = fp3d_vehicle::rolling_bin::wheel_x;
                    } else {
                        width = .82f; depth = .82f;
                        bottom = .015f; top = .93f;
                    }
                    break;
                case role::door:
                    width = .90f; depth = .90f;
                    // V9 closed native door stops below the upper window
                    // aperture. A selected closed door must not block a
                    // ray aimed at the sky through its missing glazing.
                    bottom = .31f;
                    top = part.open ? 1.29f :
                          part.broken ? .65f : .84f;
                    break;
                case role::roof:
                    width = .93f; depth = .93f;
                    bottom = 1.30f; top = 1.43f;
                    break;
                case role::seat:
                    width = .61f; depth = .63f;
                    bottom = .31f; top = part.broken ? .75f : 1.09f;
                    break;
                case role::cargo:
                    if( rolling_trash_can && part.id == "integrated_trashcan" ) {
                        width = depth = fp3d_vehicle::rolling_bin::lid_width;
                        bottom = fp3d_vehicle::rolling_bin::body_bottom;
                        top = fp3d_vehicle::rolling_bin::lid_top;
                    } else {
                        width = .75f; depth = .75f;
                        bottom = .34f; top = .61f;
                    }
                    break;
                case role::window:
                    bottom = .80f; top = 1.43f;
                    break;
                case role::frame:
                    width = .78f; depth = .78f;
                    bottom = .10f; top = .27f;
                    break;
                case role::engine:
                    bottom = .30f; top = .72f;
                    break;
                default:
                    break;
            }
            float offset_z = 0.f;
            fp3d_vehicle::interior::bounds fitting;
            if( fp3d_vehicle::interior::pick_bounds( car, part, fitting, offset_x, offset_z ) ) {
                width = fitting.width;
                depth = fitting.depth;
                bottom = .34f;
                top = fitting.top;
            }
            bottom *= vertical_scale;
            top *= vertical_scale;
            const float center_x = part.mount_x - car.pivot_x + offset_x;
            const float center_z = part.mount_y - car.pivot_y + offset_z;
            const float left = center_x - width * .5f;
            const float right = center_x + width * .5f;
            const float north = center_z - depth * .5f;
            const float south = center_z + depth * .5f;
            pick( part, { part.index, 1.f, 0.f, left, right, north, south, bottom, top } );
        }
    }
    float nearest_sprite = reach + .001f;
    const auto item_time = fp3d_item_float::clock_ms();
    for( const auto &image : scene.sprites ) {
        if( image.kind == fp3d_snapshot::sprite_kind::held_item ||
            image.kind == fp3d_snapshot::sprite_kind::field ) {
            continue;
        }
        // The overhead avatar sprite is the pointer target's own tile, never a
        // creature to attack or examine through itself.
        if( image.is_avatar || ( current_storey_only && image.position.z() != scene.origin.z() ) ) {
            continue;
        }
        const auto p = image.position - scene.origin;
        const auto *on = cell_at( image.position );
        const bool lying_bedding = image.kind == fp3d_snapshot::sprite_kind::item && on &&
                                  on->furniture &&
                                  ( on->furniture->shape == fp3d_furniture::kind::bed ||
                                    on->furniture->shape == fp3d_furniture::kind::bed_frame );
        if( lying_bedding ) {
            // Bed items are rendered as a flat surface, not a camera-facing
            // upright sprite; use the matching horizontal picking plane.
            if( std::abs( direction[2] ) < .000001f ) {
                continue;
            }
            const float plane = p.z() * fp3d_camera::floor_height +
                                image.elevation + .045f;
            const float distance = ( plane - eye[2] ) / direction[2];
            if( distance < fp3d_camera::near_clip || distance > reach ||
                distance >= nearest_sprite ||
                std::abs( eye[0] + distance * direction[0] - p.x() ) > .34f ||
                std::abs( eye[1] + distance * direction[1] - p.y() ) > .35f ) {
                continue;
            }
            if( distance >= nearest ) {
                const bool blocked = distance >= nearest_opaque ||
                                     std::any_of( storage_hits.begin(), storage_hits.end(),
                                     [&]( const auto &hit ) {
                    return hit.first != image.position && hit.second <= distance;
                } );
                if( blocked ) {
                    continue;
                }
            }
            nearest_sprite = distance;
            result = target{ scene.origin, image.position, kind::item, image.id };
            continue;
        }
        // The sprite quad is upright and camera-facing. Intersect the (possibly
        // off-centre) ray with its own vertical plane, then compare in the
        // camera's own screen axes so the overhead pointer stays exact.
        const vector3 right{ cy, sy, 0 };
        const vector3 up = camera_facing_sprites ? vector3{ sp * sy, -sp * cy, cp } : vector3{ 0, 0, 1 };
        const vector3 normal{ right[1] * up[2], -right[0] * up[2], right[0] * up[1] - right[1] * up[0] };
        const float denominator = direction[0] * normal[0] + direction[1] * normal[1] + direction[2] * normal[2];
        if( std::abs( denominator ) < .000001f ) { continue; }
        const auto motion = image.realtime_offset.value_or( std::array<float, 2>{} );
        const auto wave = fp3d_item_float::sample( image, item_time );
        const vector3 base{ p.x() + motion[0] + wave.x, p.y() + motion[1] + wave.y,
                            p.z() * fp3d_camera::floor_height + image.elevation + wave.lift + .04f };
        const float distance = ( ( base[0] - eye[0] ) * normal[0] +
                                 ( base[1] - eye[1] ) * normal[1] + ( base[2] - eye[2] ) * normal[2] ) / denominator;
        const vector3 hit{ eye[0] + distance * direction[0] - base[0],
                           eye[1] + distance * direction[1] - base[1],
                           eye[2] + distance * direction[2] - base[2] };
        const float side = hit[0] * right[0] + hit[1] * right[1];
        const float rise = hit[0] * up[0] + hit[1] * up[1] + hit[2] * up[2];
        if( distance < fp3d_camera::near_clip || distance > reach || distance >= nearest_sprite ) { continue; }
        fp3d_materials::sprite_quad quad;
        const auto *alpha = fp3d_materials::sprite_alpha( image, SDL_GetTicks(), &quad );
        if( quad.top <= quad.bottom || quad.right <= quad.left ||
            rise < quad.bottom || rise > quad.top || side < quad.left || side > quad.right ) { continue; }
        if( alpha ) {
            float u = ( side - quad.left ) / ( quad.right - quad.left );
            if( image.mirrored && !quad.symbol ) { u = 1.f - u; }
            const float v = ( quad.top - rise ) / ( quad.top - quad.bottom );
            if( !alpha->opaque( std::min( alpha->width - 1, static_cast<int>( u * alpha->width ) ),
                                std::min( alpha->height - 1, static_cast<int>( v * alpha->height ) ) ) ) { continue; }
        }
        const bool item = image.kind == fp3d_snapshot::sprite_kind::item;
        // Hover priority: a visible creature or NPC outranks the surfaces of
        // the tile it stands on, because the pointer rests exactly there when
        // you look at it - its own floor, its own ceiling and the low furniture
        // it shares the tile with can never hide it. Anything genuinely in
        // front still blocks: walls, doors, windows, closed vehicles, terrain
        // on another tile, and storage cabinets, which keep hiding whoever is
        // inside them. Items keep their original surface rule unchanged.
        const bool storage_blocks = std::any_of( storage_hits.begin(), storage_hits.end(),
        [&]( const auto &hit ) {
            return hit.second <= distance && ( !item || hit.first != image.position );
        } );
        const bool opaque_blocks = item ?
                                   distance >= nearest_opaque :
                                   ( distance >= nearest_opaque &&
                                     nearest_opaque_position != image.position );
        const bool speaker = dialogue_pick && image.kind == fp3d_snapshot::sprite_kind::character &&
                             image.position.z() == scene.origin.z() &&
                             std::max( std::abs( p.x() ), std::abs( p.y() ) ) <= realtime::dialogue_range &&
                             ( distance < nearest_solid || solid_position == image.position );
        if( ( opaque_blocks && !speaker ) || storage_blocks ) {
            continue;
        }
        nearest_sprite = distance;
        result = target{ scene.origin, image.position, item ? kind::item : kind::creature, image.id };
        result->creature_offset = image.realtime_offset;
        result->creature_entity_id = image.creature_entity_id;
    }
    // A floor hit under a faded car roof is a useful interior tile even if
    // the small seat/control/cargo model was missed by the precise ray.
    if( current_storey_only && camera_facing_sprites && open_structure_opacity < 1.f &&
        result && result->type == kind::terrain && result->outline &&
        result->outline->height == 0.f ) {
        const bool under_roof = std::any_of( scene.vehicles.begin(), scene.vehicles.end(),
        [&]( const auto &car ) {
            return ( car.continuous || car.origin.z() == scene.origin.z() ) &&
                   std::any_of( car.parts.begin(), car.parts.end(), [&]( const auto &part ) {
                return !part.hidden && part.kind == fp3d_vehicle::role::roof &&
                       part.native_position == result->position;
            } );
        } );
        if( under_roof ) {
            if( auto interior = cutaway_tile_target( scene, result->position );
                interior && interior->type != kind::terrain ) {
                interior->outline = result->outline;
                return interior;
            }
        }
    }
    // The visible treads belong to the lower cell. From the landing,
    // keep the exact outline but interact with this storey's paired opening.
    if( result && result->type == kind::terrain && result->position.z() == scene.origin.z() - 1 ) {
        const auto *lower = cell_at( result->position );
        const auto *entry = cell_at( result->position + tripoint_rel_ms::above );
        if( lower && lower->goes_up && entry && entry->goes_down &&
            entry->known == fp3d_snapshot::knowledge::visible && !entry->exterior_only ) {
            result->position = entry->position;
            result->id = entry->terrain;
        }
    }
    return result;
}

std::optional<target> cutaway_tile_target( const fp3d_snapshot::scene_snapshot &scene,
        const tripoint_abs_ms &position )
{
    if( position.z() != scene.origin.z() ) {
        return std::nullopt;
    }
    const auto tile = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const auto &cell ) {
        return cell.position == position && cell.known == fp3d_snapshot::knowledge::visible &&
               !cell.exterior_only && !fp3d_snapshot::hidden_by_cutaway( scene, cell );
    } );
    if( tile == scene.cells.end() ) {
        return std::nullopt;
    }
    std::optional<target> item;
    for( const auto &image : scene.sprites ) {
        if( image.position != position || image.is_avatar ) {
            continue;
        }
        if( image.kind == fp3d_snapshot::sprite_kind::monster ||
            image.kind == fp3d_snapshot::sprite_kind::character ) {
            target result{ scene.origin, position, kind::creature, image.id };
            result.creature_offset = image.realtime_offset;
            result.creature_entity_id = image.creature_entity_id;
            return result;
        }
        if( image.kind == fp3d_snapshot::sprite_kind::item && !item ) {
            item = target{ scene.origin, position, kind::item, image.id };
        }
    }
    if( tile->furniture ) {
        return target{ scene.origin, position, tile->appliance.empty() ? kind::furniture : kind::appliance,
                       tile->appliance.empty() ? tile->furniture->id : tile->appliance };
    }
    // Interior components outrank the structural chassis. Ignore every roof
    // part, including when it was the native tile's displayed component.
    const fp3d_vehicle::vehicle_view *best_car = nullptr;
    const fp3d_vehicle::part_view *best_part = nullptr;
    int best_rank = -1;
    for( const auto &car : scene.vehicles ) {
        if( !car.continuous && car.origin.z() != position.z() ) {
            continue;
        }
        for( const auto &part : car.parts ) {
            using role = fp3d_vehicle::role;
            if( part.index < 0 || part.hidden || part.native_position != position ||
                part.kind == role::roof ) {
                continue;
            }
            const bool control = part.id.find( "controls" ) != std::string::npos ||
                                 part.id.find( "dashboard" ) != std::string::npos;
            const int rank = control ? 5 : part.kind == role::seat || part.kind == role::cargo ? 4 :
                             part.kind == role::frame ? 0 : 2;
            if( rank > best_rank ) {
                best_rank = rank;
                best_car = &car;
                best_part = &part;
            }
        }
    }
    if( best_part && ( best_rank > 0 || !item ) ) {
        target result{ scene.origin, position, kind::vehicle, best_part->id, std::nullopt,
                       best_part->index, best_car->origin, best_part->mount_x, best_part->mount_y };
        result.vehicle_entity_id = best_car->realtime_entity_id;
        return result;
    }
    if( item ) {
        return item;
    }
    return target{ scene.origin, position, kind::terrain, tile->terrain };
}

std::optional<target> adjacent( const fp3d_snapshot::scene_snapshot &scene, float yaw, float pitch )
{
    if( pitch < -65 ) {
        return std::nullopt;
    }
    const auto position = scene.origin + ( pitch > 65 ? tripoint_rel_ms::zero :
                                           fp3d_camera::movement( yaw, 1, 0 ) );
    const auto cell = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const auto & tile ) {
        return tile.position == position && tile.known == fp3d_snapshot::knowledge::visible &&
               !tile.exterior_only;
    } );
    if( cell == scene.cells.end() ) {
        return std::nullopt;
    }
    target result{ scene.origin, position, kind::terrain, cell->terrain };
    for( const auto &image : scene.sprites ) {
        if( image.position != position || ( image.is_avatar && image.realtime_offset ) ) {
            continue;
        }
        if( image.kind == fp3d_snapshot::sprite_kind::monster ||
            image.kind == fp3d_snapshot::sprite_kind::character ) {
            target actor{ scene.origin, position, kind::creature, image.id };
            actor.creature_offset = image.realtime_offset;
            actor.creature_entity_id = image.creature_entity_id;
            return actor;
        }
        if( image.kind == fp3d_snapshot::sprite_kind::item ) {
            result.type = kind::item;
            result.id = image.id;
        }
    }
    return result;
}
}
#endif
