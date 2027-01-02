#include "fp3d_snapshot.h"
#include "fp3d_item_float.h"
#include "fp3d_interaction.h"
#include "fp3d_realtime_approach.h"
#include "fp3d_targeting.h"
#include "gates.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <sstream>
#include <string_view>
#include <thread>
#include <unordered_map>

#include "avatar.h"
#include "avatar_action.h"
#include "calendar.h"
#include "cached_options.h"
#include "cata_catch.h"
#include "cata_tiles.h"
#include "sdltiles.h"
#include "fp3d_model_profile.h"
#include "enums.h"
#include "field.h"
#include "game.h"
#include "field_type.h"
#include "fp3d_camera.h"
#include "fp3d_geometry_curved.h"
#include "fp3d_gpu_camera_math.h"
#include "fp3d_horizons.h"
#include "fp3d_horizons_search.h"
#include "fp3d_iris_block_light.h"
#include "fp3d_iris_frame.h"
#include "fp3d_iris_materials.h"
#include "fp3d_iris_pack.h"
#include "fp3d_local_lights.h"
#include "creature_tracker.h"
#include "realtime_vehicle.h"
#include "realtime_sight.h"
#include "fp3d_materials.h"
#include "fp3d_peer_scene.h"
#include "fp3d_peer_view.h"
#include "fp3d_peer_vehicles.h"
#include "fp3d_scene.h"
#include "item.h"
#include "item_location.h"
#include "json.h"
#include "json_loader.h"
#include "level_cache.h"
#include "map.h"
#include "map_helpers.h"
#include "map_memory.h"
#include "mapgen.h"
#include "mapdata.h"
#include "monster.h"
#include "npc.h"
#include "omdata.h"
#include "options.h"
#include "options_helpers.h"
#include "overmapbuffer.h"
#include "cata_scope_helpers.h"
#include "player_helpers.h"
#include "rng.h"
#include "submap.h"
#include "tile_variation.h"
#include "type_id.h"
#include "veh_type.h"
#include "vehicle.h"

namespace
{
void refresh_vision( map &here, int z )
{
    here.invalidate_map_cache( z );
    here.invalidate_visibility_cache();
    here.build_map_cache( z );
    here.update_visibility_cache( z );
}

void prepare_scene()
{
    clear_avatar();
    clear_map();
    set_time_to_day();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const tripoint_bub_ms p = you.pos_bub( here );
    you.prepare_map_memory_region( here.get_abs( p - tripoint_rel_ms( fp3d_snapshot::radius,
                                   fp3d_snapshot::radius, 0 ) ),
                                   here.get_abs( p + tripoint_rel_ms( fp3d_snapshot::radius,
                                           fp3d_snapshot::radius, 0 ) ) );
}

const fp3d_snapshot::cell *find_cell( const fp3d_snapshot::scene_snapshot &scene,
                                      const tripoint_abs_ms &p )
{
    const auto it = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const auto & tile ) {
        return tile.position == p && !fp3d_snapshot::hidden_by_cutaway( scene, tile );
    } );
    return it == scene.cells.end() ? nullptr : &*it;
}

// Perception assertions for world actors and items omit the overhead avatar
// and independently tested native map fields.
size_t world_sprite_count( const fp3d_snapshot::scene_snapshot &scene )
{
    return static_cast<size_t>( std::count_if( scene.sprites.begin(), scene.sprites.end(),
    []( const auto & sprite ) {
        return !sprite.is_avatar && sprite.kind != fp3d_snapshot::sprite_kind::field;
    } ) );
}
} // namespace

TEST_CASE( "fp3d_vehicle_rebuilds_only_the_damaged_row_and_keeps_glass_aligned",
           "[fp3d][geometry][vehicle]" )
{
    using fp3d_vehicle::role;
    fp3d_snapshot::scene_snapshot scene;
    auto &v = scene.vehicles.emplace_back();
    v.origin = scene.origin + tripoint_rel_ms( 8, 0, 0 );
    const auto part = [&]( int x, int z, role kind, const char *id, bool broken = false ) {
        auto &p = v.parts.emplace_back();
        p.mount_x = x;
        p.mount_y = z;
        p.kind = kind;
        p.id = id;
        p.broken = broken;
    };
    for( int x = -2; x <= 2; ++x ) {
        for( int z = -1; z <= 1; ++z ) {
            if( x != 0 || z != 0 ) {
                part( x, z, role::frame, "frame" );
            }
        }
        if( x < 2 ) {
            part( x, 0, role::roof, "roof", x == 0 );
            part( x, -1, role::door, "door" );
        }
    }
    part( 2, -1, role::window, "windshield" );
    part( 2, 0, role::window, "windshield", true );
    part( 2, 1, role::window, "windshield" );
    part( 0, -1, role::window, "window" );

    const auto original_signature = fp3d_vehicle::topology_signature( v );
    for( const float rotation : { 0.f, 37.f, 90.f, 180.f, 270.f } ) {
        CAPTURE( rotation );
        v.angle_degrees = rotation;
        v.origin += tripoint_rel_ms( 1, 0, 0 );
        CHECK( fp3d_vehicle::topology_signature( v ) == original_signature );
        fp3d_geometry::mesh opaque;
        fp3d_geometry::mesh glass;
        std::vector<fp3d_geometry::draw_range> ranges;
        CHECK( fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 640, 480, opaque, ranges )
               .connected_shells == 1 );
        ranges.clear();
        const fp3d_camera::frustum view( 90.f, 0.f, 640.f / 480.f );
        REQUIRE( fp3d_vehicle::append_gpu_vehicle_glass( scene, view, {}, glass, ranges ) >= 3 );
        const float theta = rotation * .01745329252f;
        const auto local = [&]( const auto &vertex ) {
            const auto [x, y, z] = vertex.position;
            const auto rel = v.origin - scene.origin;
            return std::array<float, 3>{ std::cos( theta ) * ( x - rel.x() ) + std::sin( theta ) * ( z - rel.y() ),
                        y, -std::sin( theta ) * ( x - rel.x() ) + std::cos( theta ) * ( z - rel.y() ) };
        };
        for( const float side : { -1.f, 1.f } ) {
            CHECK( std::any_of( glass.vertices.begin(), glass.vertices.end(), [&]( const auto &vertex ) {
                const auto p = local( vertex );
                return std::abs( p[0] - 1.49f ) < .01f && std::abs( p[1] - .82f * 1.36f ) < .01f &&
                       std::abs( p[2] - side * 1.46f ) < .01f;
            } ) );
        }
        // One broken windshield module leaves a gap between two real panes.
        for( const auto &vertex : glass.vertices ) {
            const auto p = local( vertex );
            if( p[0] > 2.f ) {
                CHECK( std::abs( p[2] ) > .49f );
                CHECK( p[1] == Approx( 1.02f * 1.36f ) );
                CHECK( std::any_of( opaque.vertices.begin(), opaque.vertices.end(), [&]( const auto &frame ) {
                    const auto q = local( frame );
                    return std::hypot( q[0] - p[0], q[1] - p[1], q[2] - p[2] ) < .09f;
                } ) );
            }
        }
        // An empty centre mount receives no floor or roof vertices.
        CHECK_FALSE( std::any_of( opaque.vertices.begin(), opaque.vertices.end(), [&]( const auto &vertex ) {
            const auto p = local( vertex );
            return std::abs( p[0] ) < .48f && p[1] < .55f && std::abs( p[2] ) < .48f;
        } ) );
    }
    v.parts.back().variant = "different";
    CHECK( fp3d_vehicle::topology_signature( v ) != original_signature );
}

TEST_CASE( "fp3d_vehicle_front_and_cab_rear_glass_merge_only_intact_mounts",
           "[fp3d][geometry][vehicle]" )
{
    using fp3d_vehicle::role;
    fp3d_snapshot::scene_snapshot scene;
    auto &vehicle = scene.vehicles.emplace_back();
    vehicle.origin = scene.origin + tripoint_rel_ms( 8, 0, 0 );
    const auto part = [&]( int x, int z, role kind, const char *id ) -> auto & {
        auto &mount = vehicle.parts.emplace_back();
        mount.mount_x = x;
        mount.mount_y = z;
        mount.kind = kind;
        mount.id = id;
        return mount;
    };
    for( int x = -3; x <= 2; ++x ) {
        for( int z = -1; z <= 1; ++z ) {
            part( x, z, role::frame, "frame" );
        }
    }
    for( int x = -1; x <= 1; ++x ) {
        part( x, 0, role::roof, "roof" );
    }
    part( -3, 0, role::cargo, "cargo_space" );
    part( 0, -1, role::door, "door" );
    part( 0, 1, role::door, "door" );
    for( int z = -1; z <= 1; ++z ) {
        part( 2, z, role::window, "windshield" );
        part( -1, z, role::window, "windshield" ).variant = "horizontal_rear";
    }
    const auto count_end_panes = [&]() {
        fp3d_geometry::mesh glass;
        std::vector<fp3d_geometry::draw_range> ranges;
        const fp3d_camera::frustum view( 90.f, 0.f, 640.f / 480.f );
        fp3d_vehicle::append_gpu_vehicle_glass( scene, view, {}, glass, ranges );
        std::array<int, 2> counts{};
        for( std::size_t i = 0; i + 3 < glass.vertices.size(); i += 4 ) {
            const auto near_x = [&]( std::size_t offset, float local_x ) {
                return std::abs( glass.vertices[i + offset].position[0] - ( 8.f + local_x ) ) < .005f;
            };
            // Two lower front corners exclude the triangular side glass.
            counts[0] += near_x( 0, 2.50f ) && near_x( 1, 2.50f );
            counts[1] += near_x( 0, -1.46f ) && near_x( 1, -1.46f ) &&
                         near_x( 2, -1.46f ) && near_x( 3, -1.46f );
        }
        return counts;
    };
    CHECK( ( count_end_panes() == std::array<int, 2>{ 1, 1 } ) );
    for( auto &mount : vehicle.parts ) {
        if( mount.kind == role::window && mount.mount_y == 0 ) {
            mount.broken = true;
        }
    }
    CHECK( ( count_end_panes() == std::array<int, 2>{ 2, 2 } ) );
}

TEST_CASE( "fp3d_station_wagon_rear_quarters_follow_the_fixed_body", "[fp3d][geometry][vehicle]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "car" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &car = scene.vehicles.front();
    car.angle_degrees = 0.f;
    const auto hatch = std::find_if( car.parts.begin(), car.parts.end(), []( const auto &p ) {
        return p.id == "door_trunk" && p.glazed_door;
    } );
    REQUIRE( hatch != car.parts.end() );
    const int rear_row = hatch->mount_x;
    const int left = hatch->mount_y - 1;
    const int right = hatch->mount_y + 2;
    const auto offset = car.origin - scene.origin;
    const float rear = offset.x() + rear_row - .49f - car.pivot_x;
    const float pillar = rear + 1.f;
    for( auto &part : car.parts ) {
        part.open = false;
    }
    const auto quarter_exists = [&]( int column, float sign ) {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges );
        const float center = offset.y() + column - car.pivot_y;
        const float side = center + sign * .46f;
        const float eave = center - sign * .22f;
        for( std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3 ) {
            bool touches_sill = false;
            bool touches_roof = false;
            for( std::size_t j = 0; j < 3; ++j ) {
                const auto &p = mesh.vertices[mesh.indices[i + j]].position;
                touches_sill |= std::abs( p[0] - rear ) < .005f && std::abs( p[2] - side ) < .005f;
                touches_roof |= std::abs( p[0] - pillar ) < .005f && std::abs( p[2] - eave ) < .005f &&
                                p[1] > 1.7f;
            }
            if( touches_sill && touches_roof ) {
                return true;
            }
        }
        return false;
    };
    CHECK( quarter_exists( left, -1.f ) );
    CHECK( quarter_exists( right, 1.f ) );
    for( auto &part : car.parts ) {
        if( part.id == "door_trunk" ) {
            part.open = true;
        }
    }
    CHECK( quarter_exists( left, -1.f ) );
    CHECK( quarter_exists( right, 1.f ) );
    const auto left_panel = std::find_if( car.parts.begin(), car.parts.end(), [&]( const auto &p ) {
        return p.id == "halfboard" && p.mount_x == rear_row && p.mount_y == left;
    } );
    REQUIRE( left_panel != car.parts.end() );
    left_panel->broken = true;
    CHECK_FALSE( quarter_exists( left, -1.f ) );
    CHECK( quarter_exists( right, 1.f ) );
}

TEST_CASE( "vehicle_windscreen_has_no_internal_posts_or_holes_below_the_sill",
           "[fp3d][geometry][vehicle][vehicle_finish]" )
{
    using fp3d_vehicle::role;
    for( const std::string id : { "SmallFlier1", "2seater2", "Medevac1", "helicopter_apache_1a",
                                  "helicopter_blackhawk_3a", "helicopter_osprey_2a", "car_micro",
                                  "car_sedan", "pickup_technical", "bus", "train_diesel_locomotive",
                                  "train_electrical_loco1300", "boat_motor_single", "excavator",
                                  "fire_engine", "fire_truck", "trencher", "road_roller" } ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            auto &here = get_map();
            auto &you = get_avatar();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 0_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            auto &v = scene.vehicles.front();
            const auto rel = v.origin - scene.origin;
            const bool boat = id == "boat_motor_single";
            int front = std::numeric_limits<int>::min();
            for( const auto &p : v.parts ) {
                if( p.kind == role::window && p.id.find( "windshield" ) != std::string::npos ) {
                    front = std::max( front, p.mount_x );
                }
            }
            REQUIRE( front != std::numeric_limits<int>::min() );
            const float x = rel.x() - v.pivot_x + front;
            int lo = 100, hi = -100;
            for( auto &p : v.parts ) {
                p.open = false;
                if( p.mount_x == front && p.kind == role::window ) {
                    lo = std::min( lo, p.mount_y );
                    hi = std::max( hi, p.mount_y );
                }
            }
            REQUIRE( ( boat ? hi == lo : hi - lo >= 2 ) );
            const float z = rel.y() - v.pivot_y + .5f * ( lo + hi );
            const auto panes = [&]() {
                fp3d_geometry::mesh glass;
                std::vector<fp3d_geometry::draw_range> ranges;
                fp3d_vehicle::append_gpu_vehicle_glass( scene, fp3d_camera::frustum( 90.f, 0.f, 1.33f ),
                                                       {}, glass, ranges );
                int count = 0;
                for( size_t i = 0; i + 3 < glass.vertices.size(); i += 4 ) {
                    const auto &a = glass.vertices[i].position;
                    const auto &b = glass.vertices[i + 1].position;
                    // Lateral glazing and triangular quarter lights do not
                    // have a transverse bottom/top edge on the front row.
                    if( std::abs( a[0] - b[0] ) < .001f && std::abs( a[0] - x ) < .55f &&
                        std::abs( a[2] - b[2] ) > .3f ) {
                        ++count;
                    }
                }
                return count;
            };
            CHECK( panes() == 1 );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges );
            // Shoot a horizontal ray through the projected triangles. No
            // opaque face may cross the center of the windscreen.
            const auto hit = [&]( float y, float lateral, float near, float far ) {
                for( size_t i = 0; i < mesh.indices.size(); i += 3 ) {
                    const auto &a = mesh.vertices[mesh.indices[i]].position;
                    const auto &b = mesh.vertices[mesh.indices[i + 1]].position;
                    const auto &c = mesh.vertices[mesh.indices[i + 2]].position;
                    const float by = b[1] - a[1], bz = b[2] - a[2];
                    const float cy = c[1] - a[1], cz = c[2] - a[2];
                    const float det = by * cz - bz * cy;
                    if( std::abs( det ) < 1e-7f ) {
                        continue;
                    }
                    const float u = ( ( y - a[1] ) * cz - ( z + lateral - a[2] ) * cy ) / det;
                    const float w = ( by * ( z + lateral - a[2] ) - bz * ( y - a[1] ) ) / det;
                    const float dx = a[0] - x + u * ( b[0] - a[0] ) + w * ( c[0] - a[0] );
                    if( u >= 0 && w >= 0 && u + w <= 1 && dx >= near && dx <= far ) {
                        return true;
                    }
                }
                return false;
            };
            for( int i = -15; i <= 15; ++i ) {
                CAPTURE( i );
                CHECK_FALSE( hit( boat ? 1.10f : 1.64f, i * ( boat ? .02f : .04f ), -.45f, .56f ) );
                if( id == "excavator" ) {
                    CHECK_FALSE( hit( 1.64f, i * .04f, .56f, 1.85f ) );
                }
                if( id == "pickup_technical" ) {
                    // Additional armor must stay below the windscreen.
                    CHECK_FALSE( hit( 1.50f, i * .04f, .10f, .56f ) );
                }
            }
            if( id == "helicopter_blackhawk_3a" || id == "helicopter_osprey_2a" ) {
                for( const auto &part : v.parts ) {
                    if( part.id == "controls" ) {
                        const float pilot = rel.y() + part.mount_y - v.pivot_y - z;
                        for( float y : { 1.42f, 1.55f, 1.64f } ) {
                            CHECK_FALSE( hit( y, pilot, -.45f, .56f ) );
                        }
                    }
                }
            }
            CHECK( hit( boat ? .83f : .80f, .08f, .35f, 1.65f ) );
            for( auto &p : v.parts ) {
                if( p.mount_x == front && p.mount_y == ( boat ? lo : lo + 1 ) && p.kind == role::window ) {
                    p.broken = true;
                }
            }
            CHECK( panes() == ( boat ? 0 : 2 ) );
        }
    }
}

TEST_CASE( "vehicle_open_frame_windshield_merges_only_present_panes",
           "[fp3d][geometry][vehicle][vehicle_finish]" )
{
    fp3d_snapshot::scene_snapshot scene;
    auto &car = scene.vehicles.emplace_back();
    car.origin = scene.origin + tripoint_rel_ms( 6, 0, 0 );
    for( int z = -1; z <= 1; ++z ) {
        auto &p = car.parts.emplace_back();
        p.kind = fp3d_vehicle::role::window;
        p.id = "windshield";
        p.mount_y = z;
    }
    const auto panes = [&]() {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        return fp3d_vehicle::append_gpu_vehicle_glass( scene, fp3d_camera::frustum( 90.f, 0.f, 1.33f ),
                {}, mesh, ranges );
    };
    CHECK( panes() == 1 );
    car.parts[1].broken = true;
    CHECK( panes() == 2 );
}

TEST_CASE( "fp3d_four_cabin_finishes_keep_the_blackhawk_cargo_well_open",
           "[fp3d][vehicle][cabin]" )
{
    using namespace fp3d_vehicle;
    using fp3d_models::pack;
    const pack original = fp3d_models::current();
    on_out_of_scope restore( [original] { fp3d_models::active.store( original ); } );
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "helicopter_blackhawk_3a" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &car = scene.vehicles.front();
    const auto parts = car.parts;
    const auto render = [&]() {
        fp3d_geometry::mesh body;
        std::vector<fp3d_geometry::draw_range> ranges;
        append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, body, ranges );
        return body;
    };
    const auto find_part = [&]( std::string_view id ) {
        const auto it = std::find_if( parts.begin(), parts.end(), [&]( const auto &p ) {
            return p.id == id;
        } );
        REQUIRE( it != parts.end() );
        return *it;
    };
    const auto tray = find_part( "cargo_space" );
    REQUIRE( tray.kind == role::cargo );
    const auto rel = car.origin - scene.origin;
    const float x = rel.x() + tray.mount_x - car.pivot_x;
    const float z = rel.y() + tray.mount_y - car.pivot_y;
    std::vector<std::size_t> sizes;
    for( const auto style : { pack::undead, pack::ultica, pack::altica, pack::chibi } ) {
        CAPTURE( static_cast<int>( style ) );
        fp3d_models::active.store( style );
        car.parts = parts;
        const auto intact = render();
        for( const auto id : { "cargo_space", "stowboard", "aisle", "controls", "dashboard" } ) {
            CAPTURE( id );
            const auto p = find_part( id );
            car.parts = parts;
            car.parts.erase( std::remove_if( car.parts.begin(), car.parts.end(), [&]( const auto &q ) {
                return p.index == q.index;
            } ), car.parts.end() );
            CHECK( render().indices.size() < intact.indices.size() );
        }
        // Isolate the native mount. No filled block or opaque texture
        // can span the upper half even when approached from inside.
        car.parts = { tray };
        const auto well = render();
        CHECK( well.indices.size() > 12 * 36 );
        sizes.push_back( well.indices.size() );
        const auto surface = [&]( float dx, float dz ) {
            float high = 0.f;
            for( size_t i = 0; i < well.indices.size(); i += 3 ) {
                const auto &a = well.vertices[well.indices[i]].position;
                const auto &b = well.vertices[well.indices[i + 1]].position;
                const auto &c = well.vertices[well.indices[i + 2]].position;
                const float bx = b[0] - a[0], bz = b[2] - a[2];
                const float cx = c[0] - a[0], cz = c[2] - a[2];
                const float det = bx * cz - bz * cx;
                if( std::abs( det ) < 1e-7f ) {
                    continue;
                }
                const float u = ( ( x + dx - a[0] ) * cz - ( z + dz - a[2] ) * cx ) / det;
                const float w = ( bx * ( z + dz - a[2] ) - bz * ( x + dx - a[0] ) ) / det;
                if( u >= 0 && w >= 0 && u + w <= 1 ) {
                    high = std::max( high, a[1] + u * ( b[1] - a[1] ) + w * ( c[1] - a[1] ) );
                }
            }
            return high;
        };
        for( float sign : { -1.f, 1.f } ) {
            CHECK( surface( .35f * sign, .01f ) == Approx( .61f ) );
            CHECK( surface( .01f, .35f * sign ) == Approx( .61f ) );
        }
        for( float dx : { -.24f, .01f, .24f } ) {
            for( float dz : { -.23f, .02f, .23f } ) {
                const float y = surface( dx, dz );
                CHECK( y >= .38f );
                CHECK( y < .47f );
            }
        }
        car.parts.front().broken = true;
        const auto damaged = render();
        CHECK( damaged.indices.size() < well.indices.size() );
        CHECK( std::all_of( damaged.vertices.begin(), damaged.vertices.end(),
        []( const auto &v ) { return v.position[1] <= .441f; } ) );
    }
    std::sort( sizes.begin(), sizes.end() );
    CHECK( std::unique( sizes.begin(), sizes.end() ) == sizes.end() );
}

TEST_CASE( "fp3d_audit_native_vehicle_geometry", "[.][fp3d][vehicle][p12]" )
{
    // Optional installed-art pass. The normal audit remains usable on
    // installations without external tilesets or a display.
    const char *pack_name = std::getenv( "CDDA_FP3D_VEHICLE_AUDIT_PACK" );
    SDL_Surface_Ptr surface;
    SDL_Renderer_Ptr renderer;
    tileset_cache cache;
    GeometryRenderer_Ptr geometry;
    restore_on_out_of_scope restore_tiles( tilecontext );
    restore_on_out_of_scope restore_names( TILESETS );
    on_out_of_scope cleanup( [&] {
        if( pack_name ) {
            fp3d_materials::release();
        }
    } );
    if( pack_name ) {
        const char *folder = std::getenv( "CDDA_FP3D_VEHICLE_AUDIT_GFX" );
        REQUIRE( folder );
        surface.reset( SDL_CreateSurface( 128, 128, SDL_PIXELFORMAT_RGBA32 ) );
        REQUIRE( surface );
        renderer.reset( SDL_CreateSoftwareRenderer( surface.get() ) );
        REQUIRE( renderer );
        geometry = std::make_unique<DefaultGeometryRenderer>();
        tilecontext = std::make_shared<cata_tiles>( renderer, geometry, cache );
        TILESETS.insert_or_assign( pack_name,
                                   cata_path( cata_path::root_path::unknown, std::filesystem::u8path( folder ) ) );
        const auto set = cache.load_tileset( pack_name, renderer, false, false, false, true );
        REQUIRE( set );
        fp3d_materials::set_tileset( set, renderer );
        REQUIRE( fp3d_models::current() == fp3d_models::identify( pack_name ) );
    }
    const char *ids_path = std::getenv( "CDDA_FP3D_VEHICLE_AUDIT_IDS" );
    const char *report_path = std::getenv( "CDDA_FP3D_VEHICLE_AUDIT_REPORT" );
    REQUIRE( ids_path );
    REQUIRE( report_path );
    std::ifstream input( std::filesystem::u8path( ids_path ) );
    std::ofstream report( std::filesystem::u8path( report_path ) );
    REQUIRE( input );
    REQUIRE( report );
    report << "prototype\tparts\tstate\tangle\tvertices\ttriangles\tranges\tglass_panes\t"
              "wheels\tshells\tzero_normals\tmesh_ms\tstatus\n";
    std::map<std::string, int> native;
    for( const vehicle_prototype &prototype : vehicles::get_all_prototypes() ) {
        if( prototype.blueprint && prototype.blueprint->part_count_real() > 0 &&
            !prototype.src.empty() && prototype.src.back().second.str() == "dda" ) {
            native.emplace( prototype.id.str(), prototype.blueprint->part_count_real() );
        }
    }
    std::unordered_map<std::string, bool> seen;
    const auto valid_mesh = []( const fp3d_geometry::mesh &mesh,
    const std::vector<fp3d_geometry::draw_range> &ranges ) {
        if( mesh.indices.size() % 3 ||
            !std::all_of( mesh.indices.begin(), mesh.indices.end(), [&]( const auto i ) {
            return i < mesh.vertices.size();
        } ) ) {
            return false;
        }
        std::size_t offset = 0;
        for( const auto &r : ranges ) {
            if( r.first_index != offset || r.index_count == 0 || r.index_count % 3 ) {
                return false;
            }
            offset += r.index_count;
        }
        if( offset != mesh.indices.size() ) {
            return false;
        }
        const auto finite = []( const auto &a ) {
            return std::all_of( a.begin(), a.end(), []( float f ) {
                return std::isfinite( f );
            } );
        };
        return std::all_of( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &v ) {
            return finite( v.position ) && finite( v.normal ) && finite( v.uv ) && finite( v.color );
        } );
    };
    std::string id;
    while( std::getline( input, id ) ) {
        if( !id.empty() && id.back() == '\r' ) {
            id.pop_back();
        }
        if( id.empty() ) {
            continue;
        }
        CAPTURE( id );
        CHECK( seen.emplace( id, true ).second );
        if( native.count( id ) == 0 ) {
            CHECK( native.count( id ) == 1 );
            report << id << "\t0\tmissing_prototype\t0\t0\t0\t0\t0\t0\t0\t0\t0\tFAIL\n";
            continue;
        }
        prepare_scene();
        avatar &you = get_avatar();
        map &here = get_map();
        const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
        auto *spawned = here.add_vehicle( vproto_id( id ), mount, 0_degrees, 100, 0 );
        CHECK( spawned != nullptr );
        if( !spawned ) {
            report << id << "\t0\tspawn_failed\t0\t0\t0\t0\t0\t0\t0\t0\t0\tFAIL\n";
            continue;
        }
        refresh_vision( here, mount.z() );
        auto scene = fp3d_snapshot::capture( you, here );
        CHECK( scene.vehicles.size() == 1 );
        if( scene.vehicles.size() != 1 ) {
            report << id << "\t0\tcapture_failed\t0\t0\t0\t0\t0\t0\t0\t0\t0\tFAIL\n";
            continue;
        }
        auto &vehicle = scene.vehicles.front();
        const auto original = vehicle.parts;
        // Use the same visible mounts on all three paths. The remote
        // renderer receives no prototype name or local vehicle pointer.
        using namespace fp3d_multiplayer;
        spawned->realtime_entity_id = 97;
        visible_map visible;
        for( const auto &p : original ) {
            visible[{ p.native_position.x(), p.native_position.y() }].first = "t_pavement";
        }
        const auto host = capture_vehicles( {spawned}, visible, mount.z(), {} );
        REQUIRE( host.count( 97 ) );
        REQUIRE( host.at( 97 )->parts.size() == original.size() );
        visible_vehicles previous, received;
        CHECK_FALSE( original.empty() );
        for( int state = 0; state < 3; ++state ) {
            vehicle.parts = original;
            vehicle.angle_degrees = state == 0 ? 0.f : state == 1 ? 37.f : 90.f;
            if( state == 1 ) {
                for( auto &part : vehicle.parts ) {
                    if( part.kind == fp3d_vehicle::role::door ) {
                        part.open = true;
                    }
                }
            } else if( state == 2 ) {
                for( std::size_t i = 0; i < vehicle.parts.size(); i += 5 ) {
                    auto &part = vehicle.parts[i];
                    part.broken = true;
                    part.health = 0.f;
                }
                for( std::size_t i = 1; i < vehicle.parts.size(); i += 3 ) {
                    if( !vehicle.parts[i].broken ) {
                        vehicle.parts[i].health = .35f;
                    }
                }
            }
            CAPTURE( state );
            if( pack_name ) {
                fp3d_snapshot::scene_snapshot materials;
                materials.vehicles.push_back( vehicle );
                fp3d_materials::prepare( materials );
            }
            fp3d_geometry::mesh opaque, glass;
            std::vector<fp3d_geometry::draw_range> ranges, glass_ranges;
            const auto start = std::chrono::steady_clock::now();
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry(
                                    scene, {}, {}, 800, 600, opaque, ranges );
            const fp3d_camera::frustum view( 90.f, 0.f, 800.f / 600.f );
            const auto panes = fp3d_vehicle::append_gpu_vehicle_glass(
                                   scene, view, {}, glass, glass_ranges );
            const double ms = std::chrono::duration<double, std::milli>(
                                  std::chrono::steady_clock::now() - start ).count();
            auto update = std::make_shared<fp3d_vehicle::vehicle_view>( *host.at( 97 ) );
            update->angle_degrees = vehicle.angle_degrees;
            for( size_t i = 0; i < vehicle.parts.size(); ++i ) {
                update->parts[i].open = vehicle.parts[i].open;
                update->parts[i].broken = vehicle.parts[i].broken;
                update->parts[i].health = vehicle.parts[i].health;
            }
            const visible_vehicles current{ {97, update} };
            std::ostringstream packet;
            JsonOut out( packet );
            out.start_object();
            write_vehicles( out, previous, current, state == 0 );
            out.end_object();
            REQUIRE( read_vehicles( json_loader::from_string( packet.str() ).get_object(),
                                    mount.z(), visible, received ) );
            previous = current;
            REQUIRE( received.count( 97 ) );
            const auto matches = []( const fp3d_geometry::mesh &a, const fp3d_geometry::mesh &b ) {
                return a.indices == b.indices && a.vertices.size() == b.vertices.size() &&
                       std::equal( a.vertices.begin(), a.vertices.end(), b.vertices.begin(),
                []( const auto &u, const auto &w ) {
                    return u.position == w.position && u.normal == w.normal && u.color == w.color;
                } );
            };
            for( const auto *source : { &current, static_cast<const visible_vehicles *>( &received ) } ) {
                CAPTURE( source == &current );
                fp3d_snapshot::scene_snapshot remote;
                remote.origin = scene.origin;
                remote.vehicles.push_back( *source->at( 97 ) );
                fp3d_geometry::mesh body, windows;
                std::vector<fp3d_geometry::draw_range> body_ranges, window_ranges;
                fp3d_vehicle::append_gpu_vehicle_geometry( remote, {}, {}, 800, 600, body, body_ranges );
                fp3d_vehicle::append_gpu_vehicle_glass( remote, view, {}, windows, window_ranges );
                CHECK( matches( opaque, body ) );
                CHECK( matches( glass, windows ) );
            }
            const bool ok = valid_mesh( opaque, ranges ) && valid_mesh( glass, glass_ranges ) &&
                            ( !opaque.indices.empty() || !glass.indices.empty() );
            CHECK( ok );
            const auto zero_normals = std::count_if( opaque.vertices.begin(), opaque.vertices.end(),
            []( const auto &v ) {
                return v.normal[0] == 0.f && v.normal[1] == 0.f && v.normal[2] == 0.f;
            } );
            CHECK( zero_normals == 0 );
            report << id << '\t' << vehicle.parts.size() << '\t'
                   << ( state == 0 ? "native" : state == 1 ? "open" : "damaged" ) << '\t'
                   << vehicle.angle_degrees << '\t' << opaque.vertices.size() << '\t'
                   << opaque.indices.size() / 3 << '\t' << ranges.size() << '\t'
                   << panes << '\t' << counts.wheels << '\t' << counts.connected_shells << '\t'
                   << zero_normals << '\t' << ms << '\t' << ( ok ? "PASS" : "FAIL" ) << '\n';
        }
        report.flush();
    }
    CHECK( seen.size() == 246 );
    REQUIRE( report.good() );
}

TEST_CASE( "fp3d_vehicle_prototype_manifest", "[.][vehicle_manifest]" )
{
    const char *path = std::getenv( "CDDA_FP3D_VEHICLE_MANIFEST" );
    REQUIRE( path );
    std::map<std::string, int> installed_parts;
    for( const vehicle_prototype &prototype : vehicles::get_all_prototypes() ) {
        if( prototype.blueprint && prototype.blueprint->part_count_real() > 0 &&
            !prototype.src.empty() && prototype.src.back().second.str() == "dda" ) {
            const auto count = prototype.blueprint->part_count_real();
            CHECK( installed_parts.emplace( prototype.id.str(), count ).second );
        }
    }
    REQUIRE_FALSE( installed_parts.empty() );
    std::ofstream output( std::filesystem::u8path( path ) );
    REQUIRE( output );
    output << "prototype\tinstalled_parts\n";
    for( const auto &[id, count] : installed_parts ) {
        output << id << '\t' << count << '\n';
    }
    REQUIRE( output.good() );
}

TEST_CASE( "realtime_vehicle_grade_is_rigid_and_invertible", "[fp3d][vehicle][ramp]" )
{
    using fp3d_vehicle::fit_body_grade;
    const auto plane = fit_body_grade( { { 0, .25f, 0 }, { 2, 1.25f, 0 },
                                         { 0, -.25f, 2 }, { 2, .75f, 2 } } );
    CHECK( plane.lift == Approx( .25f ) );
    const auto wheel = plane.rotate( 2, 0, 1 );
    CHECK( wheel[1] == Approx( wheel[0] * .5f - wheel[2] * .25f ) );
    CHECK( std::hypot( wheel[0], wheel[1], wheel[2] ) == Approx( std::sqrt( 5.f ) ) );
    const auto roof = plane.rotate( 2, 1.8f, 1 );
    const auto local = plane.rotate( roof[0], roof[1], roof[2], true );
    CHECK( local[0] == Approx( 2.f ) );
    CHECK( local[1] == Approx( 1.8f ) );
    CHECK( local[2] == Approx( 1.f ) );
    const auto bike = fit_body_grade( { { -1, 0, -1 }, { 1, 1, 1 } } );
    CHECK( bike.sx == Approx( bike.sz ) );
    CHECK( bike.lift == Approx( .5f ) );
    CHECK_FALSE( fit_body_grade( { { 0, 0, 0 } } ).tilted() );
    CHECK_FALSE( fit_body_grade( {} ).tilted() );
}

TEST_CASE( "realtime_passenger_and_chassis_use_independent_subtile_positions",
           "[fp3d][vehicle][realtime_native]" )
{
    prepare_scene();
    auto &you = get_avatar();
    auto &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const auto origin = you.pos_bub( here ) + tripoint_rel_ms::east;
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin, 0_degrees, 0, 0, false );
    REQUIRE( car );
    on_out_of_scope cleanup( [&] {
        if( you.in_vehicle ) {
            here.unboard_vehicle( you.pos_bub( here ) );
        }
        you.set_realtime_tile_position( .5, .5 );
        tracker.set_continuous_projection( previous );
        clear_vehicles();
    } );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "seat" ) ) >= 0 );
    here.rebuild_vehicle_level_caches();
    refresh_vision( here, 0 );
    here.board_vehicle( origin, &you );
    REQUIRE( you.in_vehicle );
    tracker.set_continuous_projection( true );
    car->realtime_pose = realtime::ground_vehicle_pose( *car );
    car->realtime_pose->x += .125;
    car->realtime_pose->y -= .25;
    you.set_realtime_tile_position( .875, .375 );
    refresh_vision( here, 0 );
    const auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.rider );
    REQUIRE( scene.vehicles.size() == 1 );
    const auto &body = scene.vehicles.front();
    CHECK( body.continuous );
    CHECK( body.root_offset[0] == Approx( .125f ) );
    CHECK( body.root_offset[1] == Approx( -.25f ) );
    CHECK( scene.rider->continuous );
    CHECK( scene.player_eye().x == Approx( .375f ) );
    CHECK( scene.player_eye().y == Approx( -.125f ) );
    CHECK( scene.player_eye().height == Approx( 1.42f ) );
    SECTION( "a one-frame cabin follows the actual ramp surface" ) {
        here.ter_set( origin, ter_str_id( "t_ramp_up_low" ) );
        here.ter_set( origin + tripoint_rel_ms::east, ter_str_id( "t_ramp_up_high" ) );
        refresh_vision( here, 0 );
        const auto slope = fp3d_snapshot::capture( you, here );
        REQUIRE( slope.rider );
        const float lift = fp3d_camera::floor_height * ( .25f + .125f * .5f );
        CHECK( slope.rider->deck_elevation == Approx( lift ) );
        CHECK( slope.player_eye().height == Approx( 1.42f + lift ) );
        const fp3d_camera::orbit orbit;
        const auto flat = fp3d_camera::orbit_pose( orbit, 0, 0 );
        const auto uphill = fp3d_camera::orbit_pose( orbit, 0, 0, slope.rider->deck_elevation );
        CHECK( uphill.eye.height == Approx( flat.eye.height + lift ) );
        here.ter_set( origin, ter_str_id( "t_pavement" ) );
        here.ter_set( origin + tripoint_rel_ms::east, ter_str_id( "t_pavement" ) );
    }
    tracker.set_continuous_projection( false );
    refresh_vision( here, 0 );
    const auto classic = fp3d_snapshot::capture( you, here );
    REQUIRE( classic.rider );
    CHECK_FALSE( classic.rider->continuous );
    REQUIRE( classic.vehicles.size() == 1 );
    CHECK_FALSE( classic.vehicles.front().continuous );
}

TEST_CASE( "fp3d_local_light_budget_preserves_priority_and_ties", "[fp3d][lights]" )
{
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 20, 20, 0 );
    const fp3d_camera::offset camera{ 0.f, 0.f, 1.f };
    for( int x : { 7, 2, -2, 4, 1, -1, 30 } ) {
        scene.lights.push_back( { scene.origin + tripoint_rel_ms( x, 0, 0 ),
                                 fp3d_snapshot::light_kind::fixture, 15.f, 1.f, "lamp" } );
    }
    CHECK( fp3d_local_lights::select( scene, camera, 0 ).empty() );
    const auto all = fp3d_local_lights::select( scene, camera, 100 );
    REQUIRE( all.size() == 6 );
    const std::array<float, 6> expected{ 1, -1, 2, -2, 4, 7 };
    for( size_t count = 1; count <= expected.size(); ++count ) {
        const auto selected = fp3d_local_lights::select( scene, camera, count );
        REQUIRE( selected.size() == count );
        for( size_t i = 0; i < count; ++i ) {
            CHECK( selected[i].position[0] == expected[i] );
        }
    }
}

TEST_CASE( "realtime_held_light_stays_on_carrier_when_camera_zooms_out",
           "[fp3d][realtime_native][lights]" )
{
    fp3d_snapshot::scene_snapshot scene;
    scene.origin = tripoint_abs_ms( 65, 65, 0 );
    scene.lights.push_back( { scene.origin, fp3d_snapshot::light_kind::beam, 20.f, 1.24f,
                              "native:flashlight_active_light", std::array<float, 2>{ .25f, -.375f } } );
    const fp3d_camera::offset camera{ -4.f, 1.f, 48.f };
    const auto live = fp3d_local_lights::select( scene, camera );
    REQUIRE( live.size() == 1 );
    CHECK( live.front().position[0] == Approx( .25f ) );
    CHECK( live.front().position[1] == Approx( 1.24f ) );
    CHECK( live.front().position[2] == Approx( -.375f ) );
    scene.lights.front().realtime_offset.reset();
    const auto classic = fp3d_local_lights::select( scene, camera );
    REQUIRE( classic.size() == 1 );
    CHECK( classic.front().position[0] == Approx( camera.x ) );
    CHECK( classic.front().position[2] == Approx( camera.y ) );
}

TEST_CASE( "fp3d_vehicle_rider_pose_matches_interpolated_seat", "[fp3d][geometry][vehicle][p18]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "pickup" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &v = scene.vehicles.front();
    v.render_identity = 12347;
    v.velocity_vmi = 0;
    v.steering_degrees = 0.f;
    fp3d_camera::rider_pose rider;
    rider.mount_x = v.pivot_x;
    rider.mount_y = v.pivot_y;
    rider.world_x = v.origin.x();
    rider.world_y = v.origin.y();
    rider.storey = v.origin.z();
    scene.rider = rider;
    const fp3d_camera::offset seat{
        static_cast<float>( rider.world_x - scene.origin.x() ) - .4f,
        static_cast<float>( rider.world_y - scene.origin.y() ) + .2f
    };
    const auto build = [&]( std::uint64_t tick, const fp3d_camera::offset *offset ) {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges,
                nullptr, nullptr, tick, offset );
        return mesh;
    };
    const auto native = build( 0, nullptr );
    const auto moving = build( 3000, &seat );
    REQUIRE_FALSE( native.vertices.empty() );
    REQUIRE( native.vertices.size() == moving.vertices.size() );
    CHECK( moving.vertices.front().position[0] == Approx( native.vertices.front().position[0] - .4f ) );
    CHECK( moving.vertices.front().position[2] == Approx( native.vertices.front().position[2] + .2f ) );
    v.continuous = true;
    v.root_offset = { .25f, -.125f };
    const auto live = build( 3050, &seat );
    REQUIRE( live.vertices.size() == native.vertices.size() );
    CHECK( live.vertices.front().position[0] == Approx( native.vertices.front().position[0] + .25f ) );
    CHECK( live.vertices.front().position[2] == Approx( native.vertices.front().position[2] - .125f ) );
}

TEST_CASE( "fp3d_open_door_pick_follows_the_leaf_and_clears_the_aperture",
           "[fp3d][vehicle][door_pick3d]" )
{
    using fp3d_vehicle::role;
    for( int side : { -1, 1 } ) {
        CAPTURE( side );
        fp3d_snapshot::scene_snapshot scene;
        scene.origin = tripoint_abs_ms( 0, 0, 0 );
        auto &v = scene.vehicles.emplace_back();
        v.origin = scene.origin;
        v.realtime_entity_id = 27;
        v.parts.emplace_back().kind = role::frame;
        auto &door = v.parts.emplace_back();
        door.kind = role::door;
        door.id = "door";
        door.variant = "vertical";
        door.glazed_door = true;
        door.open = true;
        door.mount_y = side;
        door.index = 5;
        door.native_position = scene.origin + tripoint_rel_ms( 0, side, 0 );
        scene.cells.emplace_back().position = door.native_position;
        const auto test = [&]( const fp3d_camera::offset &eye, float yaw, float pitch ) {
            const auto hit = fp3d_targeting::ray( scene, yaw, pitch, eye );
            REQUIRE( hit );
            CHECK( hit->vehicle_entity_id == 27 );
            CHECK( hit->vehicle_part == door.index );
            CHECK( hit->position == door.native_position );
            CHECK( fp3d_interaction::vehicle_door_hit( *hit ) );
        };
        test( { -1.f, side * 2.f, .68f }, 90.f, 0.f );
        test( { .31f, side * 2.f, 4.f }, 0.f, 90.f );
        const auto gap = fp3d_targeting::ray( scene, 90.f, 0.f, { -1.f, side * 1.f, .68f } );
        CHECK_FALSE( ( gap && gap->vehicle_part == door.index ) );
        v.angle_degrees = 90.f;
        test( { side * -2.f, -1.f, .68f }, 180.f, 0.f );
    }
}

TEST_CASE( "fp3d_medevac_open_cabin_door_interact", "[fp3d][vehicle][door_pick3d]" )
{
    prepare_scene();
    auto &here = get_map();
    auto &you = get_avatar();
    auto *car = here.add_vehicle( vproto_id( "Medevac1" ), you.pos_bub( here ) +
                                  tripoint_rel_ms( 4, 4, 0 ), 0_degrees, 100, 0, false );
    REQUIRE( car );
    const on_out_of_scope remove( [&] { here.destroy_vehicle( car ); } );
    car->is_locked = false;
    car->realtime_entity_id = 8615;
    const int door = car->part_with_feature( point_rel_ms( 0, -1 ), VPFLAG_OPENABLE, true );
    REQUIRE( door >= 0 );
    if( !car->part( door ).open ) {
        car->open( here, door );
    }
    here.rebuild_vehicle_level_caches();
    const auto pos = car->abs_part_pos( door );
    const auto tile = here.get_bub( pos );
    const auto outside = tile + point( -1, -1 );
    you.setpos( here, outside );
    here.add_item_or_charges( tile, item( itype_id( "rock" ) ) );
    refresh_vision( here, tile.z() );
    const auto cockpit = tile + point( 0, 1 );
    const auto pick = [&]( const fp3d_snapshot::scene_snapshot &scene ) {
        REQUIRE( scene.vehicles.size() == 1 );
        const bool aboard = scene.origin == here.get_abs( cockpit );
        const auto hit = aboard ?
                         fp3d_targeting::ray( scene, 10.f, 7.f, { 0.f, 0.f, 1.42f } ) :
                         fp3d_targeting::ray( scene, 90.f, 0.f, { 0.f, 0.f, 1.1f } );
        REQUIRE( hit );
        CHECK( hit->position == pos );
        CHECK( hit->vehicle_part == door );
        CHECK( fp3d_interaction::vehicle_door_hit( *hit ) );
        return hit;
    };
    SECTION( "local E closes the door even with an item underneath" ) {
        SECTION( "outside" ) {
            CHECK_FALSE( you.in_vehicle );
        }
        SECTION( "pilot" ) {
            here.board_vehicle( cockpit, &you );
            REQUIRE( you.in_vehicle );
            you.controlling_vehicle = true;
            refresh_vision( here, tile.z() );
        }
        const on_out_of_scope leave( [&] {
            if( you.in_vehicle ) {
                here.unboard_vehicle( cockpit );
            }
        } );
        const auto hit = fp3d_interaction::realtime_camera_target( here, you,
                         pick( fp3d_snapshot::capture( you, here ) ) );
        REQUIRE( hit );
        const auto choices = fp3d_interaction::context_2d_entries( tile, you, here, &*hit );
        const auto *choice = fp3d_interaction::default_context_entry( choices,
                             fp3d_interaction::prefer_pickup_on_interact( here, *hit ) );
        REQUIRE( choice );
        REQUIRE( choice->action == ACTION_CLOSE );
        const fp3d_interaction::target_binding binding( here, *hit );
        CHECK( binding.matches( here, *hit, *choice ) );
        const auto command = fp3d_interaction::resolve( "FP3D_INTERACT", hit, you, here );
        REQUIRE( command );
        CHECK( command->action == ACTION_CLOSE );
        doors::close_door( here, you, tile );
        CHECK_FALSE( car->part( door ).open );
        CHECK( you.controlling_vehicle == you.in_vehicle );
    }
#if defined(_WIN32)
    SECTION( "guest targets the same door and host closes it" ) {
        using namespace fp3d_multiplayer;
        you.setpos( here, tile + point( -4, -4 ) );
        avatar guest;
        guest.set_body();
        guest.normalize();
        guest.setID( character_id( 81386 ) );
        guest.setpos( here, outside );
        SECTION( "outside" ) {
            CHECK_FALSE( guest.in_vehicle );
        }
        SECTION( "pilot" ) {
            here.board_vehicle( cockpit, &guest );
            REQUIRE( guest.in_vehicle );
            guest.controlling_vehicle = true;
        }
        const auto seat = here.veh_at( cockpit ).part_with_feature( VPFLAG_BOARDABLE, true );
        REQUIRE( seat );
        const on_out_of_scope leave( [&] {
            if( guest.in_vehicle ) {
                here.unboard_vehicle( *seat, &guest );
            }
        } );
        here.build_map_cache( 0, true );
        const auto vp = here.veh_at( tile );
        REQUIRE( vp );
        peer_map source;
        source.version = 1;
        for( int dx = -8; dx <= 8; ++dx ) {
            for( int dy = -8; dy <= 8; ++dy ) {
                source.cells[{ pos.x() + dx, pos.y() + dy }].first = "t_pavement";
            }
        }
        auto &cell = source.cells[{ pos.x(), pos.y() }];
        cell.capture_vehicle_door( *vp, !guest.in_vehicle );
        REQUIRE( cell.door == 4 );
        peer_view peer;
        peer.terrain.version = source.version;
        peer.terrain.cells = source.cells;
        peer.terrain.vehicles = capture_vehicles( { car }, source.cells, 0, {} );
        peer_pose local;
        local.id = 77;
        local.x = guest.pos_abs().x() + .5;
        local.y = guest.pos_abs().y() + .5;
        if( guest.in_vehicle ) {
            local.chassis = car->realtime_entity_id;
            local.flags = peer_pose::driving;
        }
        local.layers = { "player_male" };
        const auto hit = pick( capture_peer_scene( peer, { local }, false ) );
        REQUIRE( hit->vehicle_entity_id == car->realtime_entity_id );
        const auto start = std::chrono::steady_clock::now();
        using gesture = peer_view::tile_gesture;
        REQUIRE( peer.poll_tile_press( hit->position, true, false, start ) == gesture::none );
        REQUIRE( peer.poll_tile_press( hit->position, false, true,
                                       start + std::chrono::milliseconds( 40 ) ) == gesture::tap );
        // Admission recalculates the guest's sight before publishing the
        // visible cells. A bare normalized avatar still has zero sight_max.
        guest.recalc_sight_limits();
        REQUIRE( realtime::sees_tile( guest, here, tile ) );
        REQUIRE( source.interact( guest, R"({"version":1,"token":0,"x":)" +
                                  std::to_string( hit->position.x() ) + R"(,"y":)" +
                                  std::to_string( hit->position.y() ) + R"(,"hatch":4,"sequence":1})" ) );
        CHECK_FALSE( car->part( door ).open );
        cell.capture_vehicle_door( *vp, !guest.in_vehicle );
        CHECK( cell.door == 3 );
        const auto updated = capture_vehicles( { car }, source.cells, 0, peer.terrain.vehicles );
        REQUIRE( updated.count( car->realtime_entity_id ) == 1 );
        const auto &parts = updated.at( car->realtime_entity_id )->parts;
        CHECK( std::any_of( parts.begin(), parts.end(), [&]( const auto &part ) {
            return part.index == door && !part.open;
        } ) );
        CHECK( guest.controlling_vehicle == guest.in_vehicle );
    }
#endif
}

TEST_CASE( "fp3d_vehicle_side_doors_hinge_at_the_front_and_glass_moves",
           "[fp3d][geometry][vehicle][p18]" )
{
    using fp3d_vehicle::role;
    fp3d_snapshot::scene_snapshot scene;
    auto &v = scene.vehicles.emplace_back();
    v.origin = scene.origin + tripoint_rel_ms( 8, 0, 0 );
    const auto part = [&]( int x, int z, role kind, const char *id ) {
        auto &p = v.parts.emplace_back();
        p.mount_x = x;
        p.mount_y = z;
        p.kind = kind;
        p.id = id;
    };
    for( int x = -1; x <= 1; ++x ) {
        for( int z = -1; z <= 1; ++z ) {
            part( x, z, role::frame, "frame" );
        }
    }
    const fp3d_camera::frustum view( 90.f, 0.f, 800.f / 600.f );
    for( int side : { -1, 1 } ) {
        CAPTURE( side );
        part( 0, side, role::door, "door" );
        auto &door = v.parts.back();
        door.variant = "vertical";
        door.glazed_door = true;
        door.open = true;
        fp3d_geometry::mesh glass;
        std::vector<fp3d_geometry::draw_range> ranges;
        REQUIRE( fp3d_vehicle::append_gpu_vehicle_glass( scene, view, {}, glass, ranges ) == 1 );
        REQUIRE_FALSE( glass.vertices.empty() );
        const float hinge = 8.f + .43f;
        const float wall = side * 1.48f;
        for( const auto &vertex : glass.vertices ) {
            CHECK( ( vertex.position[2] - wall ) * side > 0.f );
        }
        // The front edge stays at the same pillar on either side of the car.
        CHECK( std::any_of( glass.vertices.begin(), glass.vertices.end(), [&]( const auto &vertex ) {
            return std::abs( vertex.position[0] - hinge ) < .025f &&
                   std::abs( vertex.position[2] - wall ) < .06f;
        } ) );
        CHECK( std::any_of( glass.vertices.begin(), glass.vertices.end(), [&]( const auto &vertex ) {
            return ( vertex.position[2] - wall ) * side > .65f;
        } ) );
        v.parts.pop_back();
    }
}

TEST_CASE( "fp3d_vehicle_open_door_removes_stationary_window_waist",
           "[fp3d][geometry][vehicle][p18]" )
{
    using fp3d_vehicle::role;
    fp3d_snapshot::scene_snapshot scene;
    auto &v = scene.vehicles.emplace_back();
    v.origin = scene.origin + tripoint_rel_ms( 8, 0, 0 );
    const auto part = [&]( int x, int z, role kind, const char *id ) {
        auto &p = v.parts.emplace_back();
        p.mount_x = x;
        p.mount_y = z;
        p.kind = kind;
        p.id = id;
    };
    for( int x = -2; x <= 2; ++x ) {
        for( int z = -1; z <= 1; ++z ) {
            part( x, z, role::frame, "frame" );
        }
        if( x < 2 ) {
            part( x, 0, role::roof, "roof" );
        }
    }
    part( 2, 0, role::window, "windshield" );
    part( -1, 1, role::body, "halfboard" );
    part( 1, 1, role::body, "halfboard" );
    part( 0, -1, role::door, "door" );
    part( 0, 1, role::door, "door" );
    v.parts.back().variant = "vertical";
    v.parts.back().glazed_door = true;
    const auto count_waist = [&]() {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        REQUIRE( fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh,
                 ranges ).connected_shells == 1 );
        unsigned count = 0;
        for( size_t i = 0; i + 2 < mesh.indices.size(); i += 3 ) {
            const auto &a = mesh.vertices[mesh.indices[i]].position;
            const auto &b = mesh.vertices[mesh.indices[i + 1]].position;
            const auto &c = mesh.vertices[mesh.indices[i + 2]].position;
            const float x = ( a[0] + b[0] + c[0] ) / 3.f - 8.f;
            const float y = ( a[1] + b[1] + c[1] ) / 3.f;
            const float z = ( a[2] + b[2] + c[2] ) / 3.f;
            if( std::abs( x ) < .30f && std::abs( y - .82f * 1.36f ) < .065f &&
                std::abs( z - 1.46f ) < .065f ) {
                ++count;
            }
        }
        return count;
    };
    CHECK( count_waist() > 0 );
    v.parts.back().open = true;
    CHECK( count_waist() == 0 );
}

TEST_CASE( "fp3d_vehicle_powered_attachments_use_native_work_state",
           "[fp3d][geometry][vehicle][p18]" )
{
    fp3d_snapshot::scene_snapshot scene;
    auto &v = scene.vehicles.emplace_back();
    v.origin = scene.origin + tripoint_rel_ms( 8, 0, 0 );
    v.render_identity = 12499;
    auto &part = v.parts.emplace_back();
    part.index = 0;
    part.kind = fp3d_vehicle::role::other;
    const auto build = [&]( std::uint64_t tick ) {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges,
                nullptr, nullptr, tick );
        std::vector<std::array<float, 3>> positions;
        for( const auto &vertex : mesh.vertices ) {
            positions.push_back( vertex.position );
        }
        return positions;
    };
    for( const char *id : { "rockwheel", "reaper" } ) {
        CAPTURE( id );
        ++v.render_identity;
        part.id = id;
        part.enabled = false;
        part.broken = false;
        v.engine_running = true;
        v.velocity_vmi = 1000;
        const auto idle = build( 6000 );
        REQUIRE_FALSE( idle.empty() );
        CHECK( idle == build( 6100 ) );
        part.enabled = true;
        CHECK( idle == build( 6100 ) );
        const auto working = build( 6200 );
        CHECK( idle != working );
        part.enabled = false;
        CHECK( working == build( 6200 ) );
        CHECK( working == build( 6300 ) );
        part.enabled = true;
        v.velocity_vmi = 0;
        CHECK( working == build( 6400 ) );
        CHECK( working == build( 6500 ) );
    }
}

TEST_CASE( "fp3d_vehicle_door_leaf_animates_both_directions", "[fp3d][geometry][vehicle][p18]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "pickup" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &v = scene.vehicles.front();
    v.render_identity = 12348;
    v.velocity_vmi = 0;
    v.steering_degrees = 0.f;
    auto door = std::find_if( v.parts.begin(), v.parts.end(), []( const auto &p ) {
        return p.kind == fp3d_vehicle::role::door && !p.broken && p.id != "door_shutter";
    } );
    REQUIRE( door != v.parts.end() );
    door->open = false;
    door->glazed_door = true;
    const auto build = [&]( std::uint64_t tick ) {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges,
                nullptr, nullptr, tick );
        return mesh;
    };
    const auto differs = []( const auto &a, const auto &b ) {
        return a.vertices.size() != b.vertices.size() ||
               !std::equal( a.vertices.begin(), a.vertices.end(), b.vertices.begin(),
        []( const auto &x, const auto &y ) {
            return x.position == y.position && x.normal == y.normal;
        } );
    };
    const auto closed = build( 4000 );
    door->open = true;
    const auto start = build( 4010 );
    const auto middle = build( 4100 );
    const auto opened = build( 4190 );
    CHECK( start.vertices.size() == middle.vertices.size() );
    CHECK( differs( start, middle ) );
    CHECK( differs( middle, opened ) );
    CHECK_FALSE( differs( opened, build( 4200 ) ) );
    door->open = false;
    const auto closing = build( 4210 );
    CHECK_FALSE( differs( opened, closing ) );
    CHECK( differs( closing, build( 4300 ) ) );
    CHECK_FALSE( differs( closed, build( 4390 ) ) );
}

TEST_CASE( "fp3d_vehicle_render_pose_interpolates_confirmed_steps", "[fp3d][geometry][vehicle][p18]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "pickup" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &v = scene.vehicles.front();
    v.render_identity = 12346;
    v.velocity_vmi = 0;
    v.steering_degrees = 0.f;
    const auto build = [&]( std::uint64_t tick ) {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges,
                nullptr, nullptr, tick );
        return mesh;
    };
    const auto initial = build( 2000 );
    REQUIRE_FALSE( initial.vertices.empty() );
    const float first_x = initial.vertices.front().position[0];
    v.origin = v.origin + tripoint_rel_ms( 1, 0, 0 );
    CHECK( build( 2010 ).vertices.front().position[0] == Approx( first_x ) );
    CHECK( build( 2055 ).vertices.front().position[0] == Approx( first_x + .5f ) );
    CHECK( build( 2100 ).vertices.front().position[0] == Approx( first_x + 1.f ) );
    const auto before_turn = build( 2110 );
    v.angle_degrees = 30.f;
    const auto turn_start = build( 2120 );
    REQUIRE( turn_start.vertices.size() == before_turn.vertices.size() );
    CHECK( turn_start.vertices.front().position[0] == Approx( before_turn.vertices.front().position[0] ) );
    CHECK( turn_start.vertices.front().position[2] == Approx( before_turn.vertices.front().position[2] ) );
    const auto turn_end = build( 2210 );
    const auto native = build( 0 );
    CHECK( turn_end.vertices.front().position[0] == Approx( native.vertices.front().position[0] ) );
    CHECK( turn_end.vertices.front().position[2] == Approx( native.vertices.front().position[2] ) );
    v.origin = v.origin + tripoint_rel_ms( 8, 0, 0 );
    CHECK( build( 2220 ).vertices.front().position[0] == Approx( build( 0 ).vertices.front().position[0] ) );
}

TEST_CASE( "fp3d_vehicle_wheel_phase_retains_native_speed_history", "[fp3d][geometry][vehicle][p18]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "pickup" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &v = scene.vehicles.front();
    v.render_identity = 12345;
    // This case measures wheel phase, independently of the now-live speedometer.
    v.parts.erase( std::remove_if( v.parts.begin(), v.parts.end(), []( const auto &p ) {
        return p.kind == fp3d_vehicle::role::other && p.id.find( "dashboard" ) != std::string::npos;
    } ), v.parts.end() );
    v.velocity_vmi = 0;
    v.steering_degrees = 0.f;
    const auto build = [&]( std::uint64_t tick ) {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges,
                nullptr, nullptr, tick );
        return mesh;
    };
    const auto different = []( const auto &a, const auto &b ) {
        return a.vertices.size() != b.vertices.size() ||
               !std::equal( a.vertices.begin(), a.vertices.end(), b.vertices.begin(),
        []( const auto &x, const auto &y ) {
            return x.position == y.position && x.normal == y.normal;
        } );
    };
    const auto idle = build( 1000 );
    CHECK_FALSE( different( idle, build( 1100 ) ) );
    v.velocity_vmi = 1000;
    CHECK_FALSE( different( idle, build( 1100 ) ) );
    const auto moving = build( 1200 );
    CHECK( moving.vertices.size() == idle.vertices.size() );
    CHECK( different( idle, moving ) );
    v.velocity_vmi = 0;
    const auto stopped = build( 1200 );
    CHECK_FALSE( different( moving, stopped ) );
    CHECK_FALSE( different( stopped, build( 1300 ) ) );
    v.velocity_vmi = -1000;
    build( 1300 );
    CHECK( different( stopped, build( 1400 ) ) );
    v.velocity_vmi = 0;
    for( auto &part : v.parts ) {
        if( part.kind == fp3d_vehicle::role::wheel ) {
            part.broken = true;
        }
    }
    v.velocity_vmi = 1000;
    CHECK_FALSE( different( build( 1600 ), build( 1700 ) ) );
}

TEST_CASE( "fp3d_vehicle_front_wheels_follow_native_turns", "[fp3d][geometry][vehicle][p18]" )
{
    const int direction = GENERATE( -1, 1 );
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    vehicle *car = here.add_vehicle( vproto_id( "car" ), mount, 0_degrees, 100, 0 );
    REQUIRE( car );
    car->velocity = 1000;
    refresh_vision( here, mount.z() );
    car->turn( 15_degrees * direction );
    const auto pending = fp3d_snapshot::capture( you, here );
    REQUIRE( pending.vehicles.size() == 1 );
    CHECK( pending.vehicles.front().steering_degrees == Approx( 15.f * direction ) );

    REQUIRE( here.move_vehicle( *car, tripoint_rel_ms( 1, 0, 0 ), tileray( car->turn_dir ) ) == car );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &v = scene.vehicles.front();
    REQUIRE( v.steering_degrees == Approx( 14.f * direction ) );

    // Isolate the road wheels from the body yaw and the cabin steering wheel.
    v.angle_degrees = 0.f;
    v.parts.erase( std::remove_if( v.parts.begin(), v.parts.end(), []( const auto &p ) {
        return p.id == "controls";
    } ), v.parts.end() );
    const auto build = [&]() {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        CHECK( fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                mesh, ranges ).wheels == 4 );
        return mesh;
    };
    const auto steered = build();
    v.steering_degrees = 0.f;
    const auto straight = build();
    REQUIRE( steered.vertices.size() == straight.vertices.size() );
    const auto offset = v.origin - scene.origin;
    const float rear_of_front_wheels = offset.x() - v.pivot_x;
    const float centerline = offset.y() - v.pivot_y + .5f;
    std::array<bool, 2> front_wheels_turned{};
    for( size_t i = 0; i < straight.vertices.size(); ++i ) {
        const auto &a = straight.vertices[i];
        const auto &b = steered.vertices[i];
        if( a.position == b.position && a.normal == b.normal ) {
            continue;
        }
        CHECK( a.position[0] > rear_of_front_wheels );
        if( std::abs( a.normal[2] ) > .99f ) {
            CHECK( b.normal[0] * a.normal[2] * direction < -.2f );
            front_wheels_turned[a.position[2] > centerline] = true;
        }
    }
    CHECK( front_wheels_turned[0] );
    CHECK( front_wheels_turned[1] );
}

TEST_CASE( "fp3d_special_vehicle_details_follow_installed_modules", "[fp3d][geometry][vehicle][p17]" )
{
    const std::array<std::pair<const char *, const char *>, 5> fixtures{{
            {"underlift_tow_truck", "crane_medium_internal"},
            {"forklift", "forklift_fork"},
            {"boat_motor_single", "engine_1cyl_large"},
            {"cabin_cruiser_wood", "engine_v8"},
            {"apc", "turret_mount"}
        }};
    for( const auto &[id, module] : fixtures ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 0_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            auto &vehicle = scene.vehicles.front();
            const auto installed = [&]( const auto &p ) {
                return p.id == module;
            };
            REQUIRE( std::any_of( vehicle.parts.begin(), vehicle.parts.end(), installed ) );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry(
                                    scene, {}, {}, 800, 600, mesh, ranges );
            REQUIRE_FALSE( mesh.vertices.empty() );
            vehicle.parts.erase( std::remove_if( vehicle.parts.begin(), vehicle.parts.end(), installed ),
                                 vehicle.parts.end() );
            fp3d_geometry::mesh stripped;
            ranges.clear();
            const auto after = fp3d_vehicle::append_gpu_vehicle_geometry(
                                   scene, {}, {}, 800, 600, stripped, ranges );
            CHECK( counts.wheels == after.wheels );
            CHECK( stripped.vertices.size() != mesh.vertices.size() );
        }
    }
}

TEST_CASE( "fp3d_worn_vehicle_panels_and_cracked_glass_follow_damage", "[fp3d][geometry][vehicle][p16]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "pickup" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &vehicle = scene.vehicles.front();
    for( auto &part : vehicle.parts ) {
        part.health = 1.f;
        part.broken = false;
    }
    const auto count_color = [&]( const std::array<float, 4> &color ) {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges );
        return std::count_if( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &v ) {
            return v.color == color;
        } );
    };
    const std::array<float, 4> fracture{ .64f, .69f, .72f, 1.f };
    const std::array<float, 4> chip{ .35f, .20f, .115f, 1.f };
    CHECK( count_color( fracture ) == 0 );
    CHECK( count_color( chip ) == 0 );
    for( auto &part : vehicle.parts ) {
        if( part.kind == fp3d_vehicle::role::body || part.kind == fp3d_vehicle::role::door ||
            part.kind == fp3d_vehicle::role::window ) {
            part.health = .35f;
        }
    }
    CHECK( count_color( fracture ) > 0 );
    CHECK( count_color( chip ) > 0 );
    for( auto &part : vehicle.parts ) {
        if( part.kind == fp3d_vehicle::role::window || part.kind == fp3d_vehicle::role::door ) {
            part.broken = true;
            part.health = 0.f;
        }
    }
    CHECK( count_color( fracture ) == 0 );
}

TEST_CASE( "fp3d_road_wheel_details_follow_wheel_condition", "[fp3d][geometry][vehicle][p15]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "pickup" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &vehicle = scene.vehicles.front();
    const auto count_color = [&]( const std::array<float, 4> &color ) {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges );
        return std::count_if( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &v ) {
            return v.color == color;
        } );
    };
    // The centre strip now alternates two rubber tones on the wheel cylinder.
    const std::array<float, 4> tread{ .093f, .093f + .003f, .093f + .004f, 1.f };
    const std::array<float, 4> groove{ .080f, .080f + .003f, .080f + .004f, 1.f };
    const std::array<float, 4> lug{ .71f, .72f, .73f, 1.f };
    CHECK( count_color( tread ) > 0 );
    CHECK( count_color( groove ) > 0 );
    CHECK( count_color( lug ) > 0 );
    for( auto &part : vehicle.parts ) {
        if( part.kind == fp3d_vehicle::role::wheel ) {
            part.broken = true;
        }
    }
    CHECK( count_color( tread ) == 0 );
    CHECK( count_color( groove ) == 0 );
    CHECK( count_color( lug ) == 0 );
    vehicle.parts.erase( std::remove_if( vehicle.parts.begin(), vehicle.parts.end(),
    []( const auto &p ) {
        return p.kind == fp3d_vehicle::role::wheel;
    } ), vehicle.parts.end() );
    CHECK( count_color( tread ) == 0 );
    CHECK( count_color( groove ) == 0 );
    CHECK( count_color( lug ) == 0 );
}

TEST_CASE( "fp3d_cabin_details_follow_installed_seats_controls_and_exhaust", "[fp3d][geometry][vehicle][p14]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "pickup" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &vehicle = scene.vehicles.front();
    const auto count_color = [&]( const std::array<float, 4> &color ) {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges );
        return std::count_if( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &v ) {
            return v.color == color;
        } );
    };
    const std::array<float, 4> belt{ .105f, .115f, .125f, 1.f };
    const std::array<float, 4> dial{ .36f, .40f, .42f, 1.f };
    const std::array<float, 4> pedal{ .13f, .145f, .16f, 1.f };
    const std::array<float, 4> exhaust{ .075f, .08f, .085f, 1.f };
    CHECK( count_color( belt ) > 0 );
    CHECK( count_color( dial ) > 0 );
    CHECK( count_color( pedal ) > 0 );
    CHECK( count_color( exhaust ) > 0 );
    vehicle.parts.erase( std::remove_if( vehicle.parts.begin(), vehicle.parts.end(), []( const auto &p ) {
        return p.id.find( "seatbelt" ) == 0 || p.id == "dashboard" || p.id == "controls" || p.id == "muffler";
    } ), vehicle.parts.end() );
    CHECK( count_color( belt ) == 0 );
    CHECK( count_color( dial ) == 0 );
    CHECK( count_color( pedal ) == 0 );
    CHECK( count_color( exhaust ) == 0 );
}

TEST_CASE( "fp3d_road_body_details_follow_installed_engine_and_glass", "[fp3d][geometry][vehicle][p13]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "pickup" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &vehicle = scene.vehicles.front();
    const auto count_color = [&]( const std::array<float, 4> &color ) {
        fp3d_geometry::mesh mesh;
        std::vector<fp3d_geometry::draw_range> ranges;
        fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges );
        return std::count_if( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &v ) {
            return v.color == color;
        } );
    };
    const std::array<float, 4> grille{ .12f, .13f, .14f, 1.f };
    const std::array<float, 4> wiper{ .095f, .105f, .115f, 1.f };
    CHECK( count_color( grille ) > 0 );
    CHECK( count_color( wiper ) > 0 );
    for( auto &part : vehicle.parts ) {
        if( part.kind == fp3d_vehicle::role::engine ||
            part.kind == fp3d_vehicle::role::window ) {
            part.broken = true;
        }
    }
    CHECK( count_color( grille ) == 0 );
    CHECK( count_color( wiper ) == 0 );
}

TEST_CASE( "fp3d_pickup_dashboard_is_rendered_inside_the_cab", "[fp3d][geometry][vehicle]" )
{
    prepare_scene();
    auto &you = get_avatar();
    auto &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 2, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "pickup" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    const auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    const auto &parts = scene.vehicles.front().parts;
    const auto dash = std::find_if( parts.begin(), parts.end(), []( const auto &part ) {
        return part.id == "dashboard";
    } );
    REQUIRE( dash != parts.end() );
    CHECK( dash->kind == fp3d_vehicle::role::other );
    fp3d_geometry::mesh mesh;
    std::vector<fp3d_geometry::draw_range> ranges;
    fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 640, 480, mesh, ranges );
    const std::array<float, 4> dashboard_color{ .16f, .16f, .18f, 1.f };
    CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &vertex ) {
        return vertex.position[1] > 1.f && vertex.position[1] < 1.3f &&
               vertex.color == dashboard_color;
    } ) );
    CHECK_FALSE( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), []( const auto &vertex ) {
        return vertex.position[1] > 2.f && vertex.color[0] == .89f && vertex.color[1] == .85f;
    } ) );
}

TEST_CASE( "fp3d_reverse_trike_connects_the_native_front_wheel_slots", "[fp3d][geometry]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 2, 3, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "motorcycle_3wheel" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    const auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    fp3d_geometry::mesh mesh;
    std::vector<fp3d_geometry::draw_range> ranges;
    const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges );
    CHECK( counts.wheels == 3 );
    CHECK( counts.connected_shells == 0 );
    const auto &vehicle = scene.vehicles.front();
    const auto rel = vehicle.origin - scene.origin;
    for( const float side : { -1.f, 1.f } ) {
        CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &vertex ) {
            const auto [x, y, z] = vertex.position;
            return std::abs( x - rel.x() - ( 2.f - vehicle.pivot_x ) ) < .4f &&
                   y > .43f && y < .54f &&
                   std::abs( z - rel.y() - ( side * .42f - vehicle.pivot_y ) ) < .08f;
        } ) );
    }
}

TEST_CASE( "fp3d_native_cycle_models_render_their_installed_running_gear",
           "[fp3d][geometry][vehicle][p1]" )
{
    const std::map<std::string, unsigned> fixtures = {
        { "bicycle", 2 }, { "bicycle_dirt", 2 }, { "bicycle_electric", 2 }, { "tandem", 2 },
        { "unicycle", 1 }, { "tricycle", 3 }, { "scooter", 2 }, { "scooter_electric", 2 },
        { "motorcycle", 2 }, { "motorcycle_chassis", 1 }, { "motorcycle_sidecart", 3 },
        { "motorcycle_cross", 2 }, { "motorcycle_enduro", 2 }, { "superbike", 2 },
        { "motorcycle_3wheel", 3 }, { "motorcycle_3wheel_super", 3 },
        { "quad_bike", 4 }, { "quad_bike_chassis", 3 }
    };
    for( const auto &[id, wheels] : fixtures ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 4, 4, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 37_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            const auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                                mesh, ranges );
            CHECK( counts.wheels == wheels );
            CHECK( counts.connected_shells == 0 );
            REQUIRE_FALSE( mesh.vertices.empty() );
            CHECK( std::all_of( mesh.vertices.begin(), mesh.vertices.end(), []( const auto &vertex ) {
                return vertex.position[1] >= -.04f && vertex.position[1] <= 1.25f;
            } ) );
        }
    }
}

TEST_CASE( "fp3d_native_vans_and_coaches_have_tall_shells", "[fp3d][geometry][vehicle][p3]" )
{
    const std::array<const char *, 21> fixtures{ {
            "cube_van", "cube_van_cheap", "fridge_van", "hippie_van", "van_full-size",
            "van_full-size_hybrid", "van_mini", "van_mini_hybrid", "van_cargo", "van_camper",
            "van_motorhome", "traveler_van_motorhome", "rv", "lux_rv", "surv_rv", "schoolbus",
            "bus", "bus_prison", "bus_tour", "security_van", "prisoner_van_1"
        } };
    for( const char *id : fixtures ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 37_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            const auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                                mesh, ranges );
            CHECK( counts.connected_shells == 1 );
            CHECK( counts.wheels >= 4 );
            CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), []( const auto &vertex ) {
                return vertex.position[1] > 2.13f && vertex.normal[1] > .99f;
            } ) );
            fp3d_geometry::mesh glass;
            ranges.clear();
            const fp3d_camera::frustum view( 90.f, 0.f, 800.f / 600.f );
            const fp3d_camera::offset eye{ 0.f, 16.f, 2.4f };
            REQUIRE( fp3d_vehicle::append_gpu_vehicle_glass( scene, view, eye, glass, ranges ) > 0 );
            CHECK( std::any_of( glass.vertices.begin(), glass.vertices.end(), []( const auto &vertex ) {
                return vertex.position[1] > 1.98f;
            } ) );
        }
    }
}

TEST_CASE( "fp3d_tall_bus_side_glass_uses_the_installed_window_and_matching_roof",
           "[fp3d][geometry][vehicle][p3]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "bus" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &bus = scene.vehicles.front();
    const auto window = std::find_if( bus.parts.begin(), bus.parts.end(), []( const auto &p ) {
        return p.mount_x == -3 && p.mount_y == 3 && p.kind == fp3d_vehicle::role::window;
    } );
    REQUIRE( window != bus.parts.end() );
    const auto offset = bus.origin - scene.origin;
    const float x = offset.x() + window->mount_x - bus.pivot_x;
    const float z = offset.y() + window->mount_y - bus.pivot_y + .40f;
    fp3d_geometry::mesh opaque;
    std::vector<fp3d_geometry::draw_range> ranges;
    fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, opaque, ranges );
    const auto reaches_eave = [&]( const auto &vertex ) {
        return std::abs( vertex.position[0] - x ) < .485f &&
               std::abs( vertex.position[2] - z ) < .1f && vertex.position[1] > 2.30f;
    };
    CHECK( std::any_of( opaque.vertices.begin(), opaque.vertices.end(), reaches_eave ) );
    const auto floor_trunk = std::find_if( bus.parts.begin(), bus.parts.end(), []( const auto &p ) {
        return p.id == "trunk_floor" && p.mount_y == 1;
    } );
    REQUIRE( floor_trunk != bus.parts.end() );
    CHECK_FALSE( std::any_of( opaque.vertices.begin(), opaque.vertices.end(), [&]( const auto &vertex ) {
        return std::abs( vertex.position[0] - ( offset.x() + floor_trunk->mount_x - bus.pivot_x ) ) < .48f &&
               std::abs( vertex.position[2] - ( offset.y() + floor_trunk->mount_y - bus.pivot_y ) ) < .48f &&
               vertex.position[1] > .52f && vertex.position[1] < .92f;
    } ) );
    const auto glass_reaches_eave = [&]() {
        fp3d_geometry::mesh glass;
        ranges.clear();
        const fp3d_camera::frustum view( 90.f, 0.f, 800.f / 600.f );
        const fp3d_camera::offset eye{ 0.f, 16.f, 2.4f };
        fp3d_vehicle::append_gpu_vehicle_glass( scene, view, eye, glass, ranges );
        return std::any_of( glass.vertices.begin(), glass.vertices.end(), reaches_eave );
    };
    CHECK( glass_reaches_eave() );
    window->broken = true;
    CHECK_FALSE( glass_reaches_eave() );
}

TEST_CASE( "fp3d_native_trucks_keep_real_wheels_and_heavy_cab_roofs", "[fp3d][geometry][vehicle][p4]" )
{
    const std::map<std::string, bool> fixtures = {
        { "flatbed_truck", true }, { "pickup", false }, { "extended_pickup", false },
        { "4seat_pickup", false }, { "semi_truck", true }, { "semi_truck_scenario", true },
        { "truck_trailer", true }, { "tatra_truck", true }, { "animalctrl", false },
        { "underlift_tow_truck", true }, { "underlift_tow_truck_lack_wheels", true }
    };
    for( const auto &[id, heavy] : fixtures ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 37_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            const auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            const auto &vehicle = scene.vehicles.front();
            const auto wheels = std::count_if( vehicle.parts.begin(), vehicle.parts.end(),
            []( const fp3d_vehicle::part_view &part ) {
                return part.kind == fp3d_vehicle::role::wheel;
            } );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                                mesh, ranges );
            CHECK( counts.wheels == static_cast<unsigned>( wheels ) );
            CHECK( counts.connected_shells == 1 );
            REQUIRE_FALSE( mesh.vertices.empty() );
            if( heavy ) {
                CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), []( const auto &vertex ) {
                    return vertex.position[1] > 2.16f && vertex.normal[1] > .99f;
                } ) );
            }
        }
    }
}

TEST_CASE( "fp3d_native_emergency_vehicles_render_installed_warning_lamps", "[fp3d][geometry][vehicle][p5]" )
{
    const std::array<const char *, 10> fixtures{ {
            "ambulance", "car_fbi", "fire_engine", "fire_truck", "policecar",
            "policecar_k9", "policesuv", "policesuv_k9", "police_k9tpt", "truck_swat"
        } };
    for( const char *id : fixtures ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 37_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            auto &vehicle = scene.vehicles.front();
            const auto lamps = std::count_if( vehicle.parts.begin(), vehicle.parts.end(),
            []( const fp3d_vehicle::part_view &part ) {
                return part.id == "light_red" || part.id == "light_blue";
            } );
            CHECK( lamps > 0 );
            const auto wheels = std::count_if( vehicle.parts.begin(), vehicle.parts.end(),
            []( const fp3d_vehicle::part_view &part ) {
                return part.kind == fp3d_vehicle::role::wheel;
            } );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                                mesh, ranges );
            CHECK( counts.wheels == static_cast<unsigned>( wheels ) );
            CHECK( counts.connected_shells == 1 );
            const auto lens = []( const auto &vertex ) {
                return ( vertex.color[0] == .73f && vertex.color[1] == .11f ) ||
                       ( vertex.color[0] == .11f && vertex.color[1] == .31f );
            };
            CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), lens ) );
            if( std::string( id ) == "ambulance" ) {
                CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), []( const auto &vertex ) {
                    return vertex.position[1] > 2.5f && vertex.normal[1] > .99f;
                } ) );
            }
            for( auto &part : vehicle.parts ) {
                if( part.id == "light_red" || part.id == "light_blue" ) {
                    part.broken = true;
                }
            }
            fp3d_geometry::mesh broken;
            ranges.clear();
            fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, broken, ranges );
            // The blue lens is unique to the blue beacon; tail/brake lights
            // may legitimately retain the red lens color after this edit.
            CHECK_FALSE( std::any_of( broken.vertices.begin(), broken.vertices.end(), []( const auto &vertex ) {
                return vertex.color[0] == .11f && vertex.color[1] == .31f;
            } ) );
        }
    }
}

TEST_CASE( "fp3d_native_military_chassis_keep_wheels_and_cabin_geometry", "[fp3d][geometry][vehicle][p6]" )
{
    const std::map<std::string, bool> fixtures = {
        { "aapc-gl", true }, { "aapc-mg", true }, { "apc", true }, { "apc-gl", true },
        { "humvee", true }, { "humvee_gl", true }, { "humvee_tow", true },
        { "military_cargo_truck", true }, { "military_cargo_truck_b", true },
        { "cannon_3in", false }, { "cannon_3in_plugged", false }
    };
    for( const auto &[id, enclosed] : fixtures ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 37_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            auto &vehicle = scene.vehicles.front();
            const auto wheels = std::count_if( vehicle.parts.begin(), vehicle.parts.end(),
            []( const fp3d_vehicle::part_view &part ) {
                return part.kind == fp3d_vehicle::role::wheel;
            } );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                                mesh, ranges );
            CHECK( counts.wheels == static_cast<unsigned>( wheels ) );
            CHECK( counts.connected_shells == ( enclosed ? 1u : 0u ) );
            REQUIRE_FALSE( mesh.vertices.empty() );
            if( enclosed ) {
                CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), []( const auto &vertex ) {
                    return vertex.position[1] > 2.f && vertex.normal[1] > .99f;
                } ) );
                fp3d_geometry::mesh glass;
                ranges.clear();
                const fp3d_camera::frustum view( 90.f, 0.f, 800.f / 600.f );
                const fp3d_camera::offset eye{ 0.f, 16.f, 2.4f };
                CHECK( fp3d_vehicle::append_gpu_vehicle_glass( scene, view, eye, glass, ranges ) > 0 );
                vehicle.parts.erase( std::remove_if( vehicle.parts.begin(), vehicle.parts.end(),
                []( const fp3d_vehicle::part_view &part ) {
                    return part.id == "plating_military";
                } ), vehicle.parts.end() );
                fp3d_geometry::mesh stripped;
                ranges.clear();
                const auto stripped_counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {},
                                             800, 600, stripped, ranges );
                CHECK( stripped_counts.wheels == counts.wheels );
                CHECK_FALSE( stripped.vertices.empty() );
            }
        }
    }
}

TEST_CASE( "fp3d_native_farm_vehicles_keep_installed_wheels_and_attachments", "[fp3d][geometry][vehicle][p7]" )
{
    const std::array<const char *, 11> fixtures{ {
            "oldtractor", "autotractor", "tractor_plow", "tractor_reaper", "tractor_seed",
            "uncovered_wagon", "covered_wagon", "stagecoach", "gig_carriage",
            "horse_trailer", "disconnected_floodlight"
        } };
    for( const char *id : fixtures ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 37_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            auto &vehicle = scene.vehicles.front();
            const auto wheels = std::count_if( vehicle.parts.begin(), vehicle.parts.end(),
            []( const fp3d_vehicle::part_view &part ) {
                return part.kind == fp3d_vehicle::role::wheel;
            } );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                                mesh, ranges );
            CHECK( counts.wheels == static_cast<unsigned>( wheels ) );
            REQUIRE_FALSE( mesh.vertices.empty() );
            const auto remove_implement = []( const fp3d_vehicle::part_view &part ) {
                return part.id == "plow" || part.id.find( "reaper" ) == 0 ||
                       part.id.find( "seed_drill" ) == 0 || part.id == "yoke_harness";
            };
            const auto removed = std::count_if( vehicle.parts.begin(), vehicle.parts.end(), remove_implement );
            if( removed > 0 ) {
                vehicle.parts.erase( std::remove_if( vehicle.parts.begin(), vehicle.parts.end(),
                                     remove_implement ), vehicle.parts.end() );
                fp3d_geometry::mesh stripped;
                ranges.clear();
                const auto stripped_counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {},
                                             800, 600, stripped, ranges );
                CHECK( stripped_counts.wheels == counts.wheels );
                CHECK( stripped.vertices.size() != mesh.vertices.size() );
            }
        }
    }
}

TEST_CASE( "fp3d_native_engineering_vehicles_keep_removable_tools_and_drums", "[fp3d][geometry][vehicle][p8]" )
{
    const std::map<std::string, std::string> fixtures = {
        { "autosweeper", "vehicle_scoop" }, { "excavator", "crane_medium" },
        { "road_roller", "roller_drum" }, { "forklift", "forklift_fork" },
        { "forklift_diesel", "forklift_fork" }, { "trencher", "rockwheel" }
    };
    for( const auto &fixture : fixtures ) {
        DYNAMIC_SECTION( fixture.first ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
            REQUIRE( here.add_vehicle( vproto_id( fixture.first ), mount, 37_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            auto &vehicle = scene.vehicles.front();
            const auto wheels = std::count_if( vehicle.parts.begin(), vehicle.parts.end(),
            []( const fp3d_vehicle::part_view &part ) {
                return part.kind == fp3d_vehicle::role::wheel;
            } );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                                mesh, ranges );
            CHECK( counts.wheels == static_cast<unsigned>( wheels ) );
            REQUIRE_FALSE( mesh.vertices.empty() );
            const auto tool = [&]( const fp3d_vehicle::part_view &part ) {
                return part.id == fixture.second;
            };
            REQUIRE( std::any_of( vehicle.parts.begin(), vehicle.parts.end(), tool ) );
            const auto removed_wheels = std::count_if( vehicle.parts.begin(), vehicle.parts.end(),
            [&]( const fp3d_vehicle::part_view &part ) {
                return tool( part ) && part.kind == fp3d_vehicle::role::wheel;
            } );
            vehicle.parts.erase( std::remove_if( vehicle.parts.begin(), vehicle.parts.end(), tool ),
                                 vehicle.parts.end() );
            fp3d_geometry::mesh stripped;
            ranges.clear();
            const auto stripped_counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {},
                                         800, 600, stripped, ranges );
            CHECK( stripped_counts.wheels == counts.wheels - static_cast<unsigned>( removed_wheels ) );
            CHECK( stripped.vertices.size() != mesh.vertices.size() );
        }
    }
}

TEST_CASE( "fp3d_native_boats_render_hulls_and_keep_amphibious_wheels", "[fp3d][geometry][vehicle][p9]" )
{
    const std::array<const char *, 9> fixtures{ {
            "canoe", "DUKW", "kayak", "kayak_racing", "raft", "inflatable_boat",
            "boat_motor_single", "wood_rowboat_double", "cabin_cruiser_wood"
        } };
    const auto is_hull = []( const fp3d_vehicle::part_view &part ) {
        return part.id == "boat_board" || part.id == "metal_boat_hull" ||
               part.id == "plastic_boat_hull" || part.id == "carbonfiber_boat_hull" ||
               part.id == "inflatable_section" || part.id == "inflatable_airbag";
    };
    for( const char *id : fixtures ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 37_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            auto &vehicle = scene.vehicles.front();
            REQUIRE( std::any_of( vehicle.parts.begin(), vehicle.parts.end(), is_hull ) );
            const auto wheels = std::count_if( vehicle.parts.begin(), vehicle.parts.end(),
            []( const fp3d_vehicle::part_view &part ) {
                return part.kind == fp3d_vehicle::role::wheel;
            } );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                                mesh, ranges );
            CHECK( counts.wheels == static_cast<unsigned>( wheels ) );
            REQUIRE_FALSE( mesh.vertices.empty() );
            CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), []( const auto &vertex ) {
                return vertex.position[1] < -.18f;
            } ) );
            vehicle.parts.erase( std::remove_if( vehicle.parts.begin(), vehicle.parts.end(), is_hull ),
                                 vehicle.parts.end() );
            fp3d_geometry::mesh stripped;
            ranges.clear();
            const auto stripped_counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {},
                                         800, 600, stripped, ranges );
            CHECK( stripped_counts.wheels == counts.wheels );
            CHECK( stripped.vertices.size() != mesh.vertices.size() );
        }
    }
}

TEST_CASE( "fp3d_native_rail_vehicles_keep_native_wheels_and_shells", "[fp3d][geometry][vehicle][p10]" )
{
    const std::array<const char *, 13> fixtures{ {
            "train_car_passenger", "motorized_draisine_2seats", "motorized_draisine_6seats",
            "motorcycle_rail", "miniature_train_loco", "train_electrical_loco1300", "trolley",
            "miniature_train_loco_steerable", "miniature_train_loco_steerable_2",
            "miniature_train_loco_steerable_3", "train_diesel_locomotive",
            "train_car_passenger_small", "train_chassis"
        } };
    const auto rail_wheel = []( const fp3d_vehicle::part_view &part ) {
        return part.kind == fp3d_vehicle::role::wheel && part.id.find( "rail_wheel" ) == 0;
    };
    for( const char *id : fixtures ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 0_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            auto &vehicle = scene.vehicles.front();
            const auto wheels = std::count_if( vehicle.parts.begin(), vehicle.parts.end(), rail_wheel );
            REQUIRE( wheels > 0 );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            std::vector<fp3d_vehicle::gpu_vehicle_draw_group> groups;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                                mesh, ranges, nullptr, &groups );
            CHECK( counts.wheels == static_cast<unsigned>( wheels ) );
            REQUIRE_FALSE( mesh.vertices.empty() );
            REQUIRE( groups.size() == 1 );
            CHECK( groups.front().rail_vehicle );
            vehicle.parts.erase( std::remove_if( vehicle.parts.begin(), vehicle.parts.end(), rail_wheel ),
                                 vehicle.parts.end() );
            fp3d_geometry::mesh stripped;
            ranges.clear();
            const auto stripped_counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {},
                                         800, 600, stripped, ranges );
            CHECK( stripped_counts.wheels == 0 );
            CHECK( stripped.vertices.size() != mesh.vertices.size() );
        }
    }
}

TEST_CASE( "fp3d_native_aircraft_keep_installed_rotors_and_wrecks", "[fp3d][geometry][vehicle][p11]" )
{
    const std::array<const char *, 22> fixtures{ {
            "2seater2", "2seater2_scenario", "SmallFlier1", "SmallFlier2", "SmallFlier3",
            "Medevac1", "Medevac2", "2seater2_Wreck", "Smallflier1_Wreck",
            "SmallFlier2_Wreck", "SmallFlier3_Wreck", "Medevac1_Wreck", "Medevac2_Wreck",
            "helicopter_apache_1a", "helicopter_apache_1b", "helicopter_apache_1c",
            "helicopter_osprey_2a", "helicopter_osprey_2b", "helicopter_osprey_2c",
            "helicopter_blackhawk_3a", "helicopter_blackhawk_3b", "helicopter_blackhawk_3c"
        } };
    const auto is_rotor = []( const fp3d_vehicle::part_view &part ) {
        return part.id.find( "rotor" ) != std::string::npos;
    };
    for( const char *id : fixtures ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 5, 5, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 0_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            auto &vehicle = scene.vehicles.front();
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                                mesh, ranges );
            REQUIRE_FALSE( mesh.vertices.empty() );
            CHECK( counts.wheels == 0 );
            const auto rotors = std::count_if( vehicle.parts.begin(), vehicle.parts.end(), is_rotor );
            if( rotors > 0 ) {
                for( auto &part : vehicle.parts ) {
                    if( is_rotor( part ) ) {
                        part.broken = true;
                    }
                }
                fp3d_geometry::mesh damaged;
                ranges.clear();
                fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, damaged, ranges );
                CHECK( damaged.vertices.size() <= mesh.vertices.size() );
                vehicle.parts.erase( std::remove_if( vehicle.parts.begin(), vehicle.parts.end(), is_rotor ),
                                     vehicle.parts.end() );
                fp3d_geometry::mesh stripped;
                ranges.clear();
                fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, stripped, ranges );
                CHECK( stripped.vertices.size() != mesh.vertices.size() );
            }
        }
    }
}

TEST_CASE( "fp3d_native_carts_render_the_installed_wheel_sets", "[fp3d][geometry][vehicle][p2]" )
{
    const std::map<std::string, unsigned> fixtures = {
        { "shopping_cart", 4 }, { "grocery_cart", 4 }, { "laundry_cart", 4 },
        { "luggage_cart", 4 }, { "rolling_trash_can", 2 }, { "wheelchair", 2 },
        { "wheelbarrow", 1 }, { "skateboard", 4 }, { "swivel_chair", 4 }, { "medical_cart", 4 },
        { "hospital_bed", 8 }, { "hospital_bed_small", 4 }, { "handjack", 4 },
        { "engine_crane", 4 }, { "water_cart", 4 }, { "welding_cart", 4 },
        { "food_cart", 8 }, { "ice_cream_cart", 4 }, { "golf_cart", 4 }, { "golf_cart_4seat", 4 },
        { "cart_chassis", 4 }, { "cart_chassis_2", 0 }, { "cart_livestock_stall", 4 },
        { "cart_animal_compartment", 4 }
    };
    for( const auto &[id, wheels] : fixtures ) {
        DYNAMIC_SECTION( id ) {
            prepare_scene();
            avatar &you = get_avatar();
            map &here = get_map();
            const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 4, 4, 0 );
            REQUIRE( here.add_vehicle( vproto_id( id ), mount, 37_degrees, 100, 0 ) );
            refresh_vision( here, mount.z() );
            const auto scene = fp3d_snapshot::capture( you, here );
            REQUIRE( scene.vehicles.size() == 1 );
            fp3d_geometry::mesh mesh;
            std::vector<fp3d_geometry::draw_range> ranges;
            const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600,
                                mesh, ranges );
            CHECK( counts.wheels == wheels );
            CHECK( counts.connected_shells == 0 );
            REQUIRE_FALSE( mesh.vertices.empty() );
            const float ceiling = id == "skateboard" ? .22f : 1.52f;
            CHECK( std::all_of( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &vertex ) {
                return vertex.position[1] >= -.04f && vertex.position[1] <= ceiling;
            } ) );
        }
    }
}

TEST_CASE( "fp3d_cart_basket_handle_and_wheels_are_separate_parts", "[fp3d][geometry][vehicle][p2]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 4, 4, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "grocery_cart" ), mount, 90_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    auto &parts = scene.vehicles.front().parts;
    fp3d_geometry::mesh mesh;
    std::vector<fp3d_geometry::draw_range> ranges;
    const auto draw = [&]() {
        mesh.vertices.clear();
        ranges.clear();
        return fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges );
    };
    const auto highest = [&]() {
        return std::max_element( mesh.vertices.begin(), mesh.vertices.end(),
        []( const auto &a, const auto &b ) {
            return a.position[1] < b.position[1];
        } )->position[1];
    };
    const auto remove = [&]( const std::string &id ) {
        const auto where = std::find_if( parts.begin(), parts.end(), [&]( const auto &part ) {
            return part.id == id;
        } );
        REQUIRE( where != parts.end() );
        parts.erase( where );
    };
    const auto &cart = scene.vehicles.front();
    const auto handle = std::find_if( parts.begin(), parts.end(), []( const auto &part ) {
        return part.id == "cart_handle";
    } );
    REQUIRE( handle != parts.end() );
    const float joint_x = handle->mount_x - cart.pivot_x + .65f;
    const float handle_z = handle->mount_y - cart.pivot_y;
    const auto rel = cart.origin - scene.origin;
    const float theta = cart.angle_degrees * 3.14159265358979323846f / 180.f;
    const auto joint_vertices = [&]() {
        return std::count_if( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &vertex ) {
            const auto [x, y, z] = vertex.position;
            const float lx = std::cos( theta ) * ( x - rel.x() ) + std::sin( theta ) * ( z - rel.y() );
            const float lz = -std::sin( theta ) * ( x - rel.x() ) + std::cos( theta ) * ( z - rel.y() );
            return std::abs( lx - joint_x ) < .05f && std::abs( y - .245f ) < .04f &&
                   std::abs( std::abs( lz - handle_z ) - .27f ) < .04f;
        } );
    };
    REQUIRE( draw().wheels == 4 );
    CHECK( highest() > .95f );
    const auto with_handle = joint_vertices();
    remove( "cart_handle" );
    REQUIRE( draw().wheels == 4 );
    CHECK( joint_vertices() < with_handle );
    CHECK( highest() > .85f );
    CHECK( highest() < .92f );
    remove( "basketlg" );
    REQUIRE( draw().wheels == 4 );
    CHECK( highest() < .29f );
    remove( "wheel_caster_large" );
    CHECK( draw().wheels == 0 );
}

TEST_CASE( "fp3d_rolling_trash_can_renders_two_small_wheels_under_a_box", "[fp3d][geometry]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto mount = you.pos_bub( here ) + tripoint_rel_ms( 2, 3, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "rolling_trash_can" ), mount, 0_degrees, 100, 0 ) );
    refresh_vision( here, mount.z() );
    const auto scene = fp3d_snapshot::capture( you, here );
    REQUIRE( scene.vehicles.size() == 1 );
    const auto &vehicle = scene.vehicles.front();
    REQUIRE( fp3d_vehicle::is_rolling_trash_can( vehicle ) );
    fp3d_geometry::mesh mesh;
    std::vector<fp3d_geometry::draw_range> ranges;
    const auto counts = fp3d_vehicle::append_gpu_vehicle_geometry( scene, {}, {}, 800, 600, mesh, ranges );
    CHECK( counts.modular_parts == 1 );
    CHECK( counts.wheels == 2 );
    CHECK( counts.connected_shells == 0 );
    const auto rel = vehicle.origin - scene.origin;
    for( const float side : { -.295f, .295f } ) {
        CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &vertex ) {
            const auto [x, y, z] = vertex.position;
            return std::abs( x - rel.x() + vehicle.pivot_x + .21f ) < .12f &&
                   y < .14f && std::abs( z - rel.y() + vehicle.pivot_y - side ) < .05f;
        } ) );
    }
    CHECK( std::count_if( mesh.vertices.begin(), mesh.vertices.end(), []( const auto & vertex ) {
        return vertex.normal[1] > .99f && vertex.position[1] > 1.f;
    } ) == 4 );
}

TEST_CASE( "fp3d_fences_reach_adjacent_tiles_at_corners_and_gates", "[fp3d][geometry]" )
{
    using namespace fp3d_snapshot;
    REQUIRE( fence_connects( "t_fence_barbed", "t_fence_wire" ) );
    REQUIRE( fence_connects( "t_privacy_fence", "t_privacy_fencegate_c" ) );
    REQUIRE( fence_connects( "t_splitrail_fence", "t_splitrail_fencegate_o" ) );
    const std::array<bool, 4> corner{ true, true, false, false };
    for( const std::string id : { "t_fence_barbed", "t_privacy_fence", "t_splitrail_fence" } ) {
        CAPTURE( id );
        const auto parts = terrain_model_parts( id, corner );
        CHECK( std::any_of( parts.begin(), parts.end(), []( const auto &part ) {
            return part.x + part.width / 2.f >= .499f;
        } ) );
        CHECK( std::any_of( parts.begin(), parts.end(), []( const auto &part ) {
            return part.z - part.depth / 2.f <= -.499f;
        } ) );
        CHECK( std::none_of( parts.begin(), parts.end(), []( const auto &part ) {
            return part.x < -.15f || part.z > .15f;
        } ) );
    }
    const auto gate = terrain_model_parts( "t_privacy_fencegate_o", { false, true, false, true }, 1.f );
    REQUIRE( gate.size() > 2 );
    CHECK( gate[0].x == Approx( -.45f ) );
    CHECK( gate[1].x == Approx( .45f ) );
    CHECK( gate.back().z > .4f );
}

TEST_CASE( "realtime_zombie_art_follows_each_body_across_shared_tiles_and_reload",
           "[fp3d][monster_sprite_variant]" )
{
    prepare_scene();
    auto &you = get_avatar();
    auto &here = get_map();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    const auto tile = you.pos_bub( here ) + tripoint_rel_ms::east;
    const auto other = tile + tripoint_rel_ms::south;
    monster &a = spawn_test_monster( "mon_zombie", tile, false );
    monster &b = spawn_test_monster( "mon_zombie", other, false );
    tracker.set_continuous_projection( true );
    on_out_of_scope cleanup( [&] {
        b.setpos( here, other );
        tracker.set_continuous_projection( previous );
    } );
    a.set_realtime_entity_id( 42 );
    b.set_realtime_entity_id( ( std::uint64_t{ 1 } << 32 ) + 42 );
    const auto first = tile_variation::monster_roll( &a );
    const auto second = tile_variation::monster_roll( &b );
    REQUIRE( first != second );
    const auto check_bodies = [&]( const fp3d_snapshot::scene_snapshot &scene ) {
        for( const monster *body : { &a, &b } ) {
            const auto it = std::find_if( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &s ) {
                return s.creature_entity_id == body->realtime_entity_id();
            } );
            REQUIRE( it != scene.sprites.end() );
            CHECK( it->monster_sprite_roll == ( body == &a ? first : second ) );
        }
    };
    b.setpos( here, tile );
    a.set_realtime_tile_position( .25, .5 );
    b.set_realtime_tile_position( .75, .5 );
    refresh_vision( here, tile.z() );
    check_bodies( fp3d_snapshot::capture( you, here, 0, 0 ) );

    fp3d_multiplayer::peer_view peer;
    for( const monster *body : { &a, &b } ) {
        auto &pose = peer.creatures[body->realtime_entity_id()];
        pose.id = body->realtime_entity_id();
        pose.layers = { "mon_zombie" };
        pose.actor_only = true;
    }
    peer.creature_time = std::chrono::steady_clock::now();
    check_bodies( fp3d_multiplayer::capture_peer_scene( peer, { fp3d_multiplayer::peer_pose{} }, true ) );

    b.setpos( here, other );
    b.facing = FacingDirection::LEFT;
    refresh_vision( here, tile.z() );
    check_bodies( fp3d_snapshot::capture( you, here, 0, 0 ) );
    std::ostringstream saved;
    JsonOut out( saved );
    b.serialize( out );
    monster restored;
    restored.deserialize( json_loader::from_string( saved.str() ).get_object() );
    REQUIRE( restored.realtime_entity_id() == b.realtime_entity_id() );
    CHECK( tile_variation::monster_roll( &restored ) == second );
}

TEST_CASE( "fp3d_winged_zombie_and_mi_go_have_intended_display_heights", "[fp3d][geometry]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto start = you.pos_bub( here );
    spawn_test_monster( "mon_zombie", start + tripoint_rel_ms( 1, 2, 0 ), false );
    spawn_test_monster( "mon_zombie_winged", start + tripoint_rel_ms( 2, 2, 0 ), false );
    spawn_test_monster( "mon_mi_go", start + tripoint_rel_ms( 3, 2, 0 ), false );
    refresh_vision( here, start.z() );
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto display_height = [&]( std::string_view id ) {
        const auto found = std::find_if( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &image ) {
            return image.id == id;
        } );
        REQUIRE( found != scene.sprites.end() );
        return found->height * found->display_scale;
    };
    const float human = display_height( "mon_zombie" );
    CHECK( display_height( "mon_zombie_winged" ) == Approx( human ) );
    CHECK( display_height( "mon_mi_go" ) / human == Approx( 1.12f ).margin( .01f ) );
}

TEST_CASE( "fp3d_satellite_reflector_rim_projects_ahead_of_its_center", "[fp3d][geometry]" )
{
    const auto dish = fp3d_furniture::describe( "f_small_satellite_dish" );
    REQUIRE( dish );
    REQUIRE( dish->shape == fp3d_furniture::kind::udp_dish );
    const auto &reflector = fp3d_furniture::parts( dish->shape ).at( 2 );
    fp3d_geometry::mesh mesh;
    std::vector<fp3d_geometry::draw_range> ranges;
    fp3d_geometry::primitive_mesh_sink sink( mesh, ranges );
    fp3d_geometry::satellite_reflector( sink, reflector );
    REQUIRE_FALSE( mesh.indices.empty() );
    CHECK( std::any_of( mesh.vertices.begin(), mesh.vertices.end(), [&]( const auto &vertex ) {
        return vertex.position[0] > .4f && vertex.position[2] > reflector.z + .10f;
    } ) );
}

TEST_CASE( "fp3d_radio_tower_has_open_steel_lattice_picking_geometry", "[fp3d][geometry]" )
{
    CHECK( fp3d_snapshot::terrain_shape( "t_radio_tower" ) ==
           fp3d_snapshot::terrain_kind::obstacle );
    const auto parts = fp3d_snapshot::terrain_model_parts( "t_radio_tower" );
    REQUIRE( parts.size() == 64 ); // 4 posts, 12 rails, 48 brace proxies.
    for( const auto &part : parts ) {
        CHECK( part.width > 0.f );
        CHECK( part.depth > 0.f );
        CHECK( part.bottom >= 0.f );
        CHECK( part.top <= fp3d_camera::floor_height );
        CHECK( part.top > part.bottom );
        // The lattice must never regain the old full-tile solid cube.
        CHECK_FALSE( ( part.width > .80f && part.depth > .80f ) );
    }
    CHECK( fp3d_snapshot::terrain_model_parts( "t_dirt" ).empty() );
}

TEST_CASE( "fp3d_chainlink_gates_have_hollow_open_and_closed_models", "[fp3d][geometry]" )
{
    using namespace fp3d_snapshot;
    CHECK( is_chain_gate( "t_chaingate_c" ) );
    CHECK( is_chain_gate( "t_chaingate_l" ) );
    CHECK( is_chain_gate( "t_chaingate_o" ) );
    CHECK( is_chain_gate( "t_chickenwire_gate_c" ) );
    CHECK( is_chain_gate( "t_chickenwire_gate_o" ) );
    CHECK_FALSE( is_chain_gate( "t_door_c" ) );
    CHECK( fence_connects( "t_chainfence", "t_chaingate_c" ) );
    CHECK( fence_connects( "t_chaingate_o", "t_chainfence_posts" ) );
    CHECK( fence_connects( "t_chickenwire_fence", "t_chickenwire_gate_c" ) );
    CHECK( fence_connects( "t_chickenwire_fence", "t_chaingate_o" ) );
    CHECK_FALSE( fence_connects( "t_chainfence", "t_wooden_fence" ) );
    CHECK( chain_gate_along_x( { false, true, false, true } ) );
    CHECK_FALSE( chain_gate_along_x( { true, false, true, false } ) );
    const auto closed = chain_gate_parts( "t_chaingate_c", true );
    const auto locked = chain_gate_parts( "t_chaingate_l", true );
    const auto opened = chain_gate_parts( "t_chaingate_o", true );
    REQUIRE( closed.size() == 10 );
    CHECK( locked.size() == closed.size() + 1 );
    REQUIRE( opened.size() == closed.size() );
    CHECK( chain_gate_parts( "t_door_c", true ).empty() );
    CHECK( chain_gate_parts( "t_chickenwire_gate_c", true ).size() == closed.size() );
    CHECK( chain_gate_parts( "t_chickenwire_gate_o", true ).size() == opened.size() );
    CHECK( terrain_shape( "t_chainfence" ) == terrain_kind::fence );
    CHECK( terrain_shape( "t_chickenwire_fence" ) == terrain_kind::fence );
    CHECK( terrain_shape( "t_chickenwire_fence_post" ) == terrain_kind::fence );
    CHECK( terrain_shape( "t_fence_post" ) == terrain_kind::fence );
    CHECK( terrain_shape( "t_screened_porch_wall" ) == terrain_kind::fence );
    CHECK( terrain_shape( "t_fence_metal" ) == terrain_kind::fence );
    CHECK( fence_connects( "t_fence_metal", "t_gate_metal_c" ) );
    CHECK( fence_parts( { true, true, true, true }, true ).size() == 1 );
    CHECK( fence_parts( { false, true, false, true }, false ).size() == 3 );
    for( const auto &part : closed ) {
        CHECK( part.width > 0.f );
        CHECK( part.depth > 0.f );
        CHECK_FALSE( ( part.width > .8f && part.depth > .8f ) );
    }
    // The open leaf folds toward the hinge, leaving the center passage free.
    CHECK( opened[5].x < -.3f );
    CHECK( opened[6].x < -.3f );
    CHECK( std::abs( chain_gate_parts( "t_chaingate_o", false )[5].z + .43f ) < .01f );
    const auto metal_closed = terrain_model_parts( "t_gate_metal_c", { false, true, false, true } );
    const auto metal_open = terrain_model_parts( "t_gate_metal_o", { false, true, false, true } );
    REQUIRE( metal_closed.size() == 11 );
    REQUIRE( metal_open.size() == metal_closed.size() );
    CHECK( metal_closed.back().x > .4f );
    CHECK( metal_closed.back().z == 0.f );
    CHECK( metal_open.back().x < -.4f );
    CHECK( metal_open.back().z < -.8f );
}

TEST_CASE( "fp3d_glass_barriers_fill_connected_edges_and_turn_corners", "[fp3d][geometry]" )
{
    using namespace fp3d_snapshot;
    CHECK( terrain_shape( "t_glass_railing" ) == terrain_kind::fence );
    CHECK( terrain_shape( "t_laminated_glass" ) == terrain_kind::glass );
    for( const bool railing : { false, true } ) {
        const auto corner = glass_barrier_parts( railing, { true, true, false, false } );
        REQUIRE( corner.size() == 7 );
        CHECK( corner.front().top == Approx( railing ? 1.10f : fp3d_camera::floor_height ) );
        CHECK( corner[3].glass );
        CHECK( corner[3].z - corner[3].depth / 2 == Approx( -.5f ) );
        CHECK( corner[1].z + corner[1].depth / 2 == Approx( -corner.front().depth / 2 ) );
        CHECK( corner[6].glass );
        CHECK( corner[6].x + corner[6].width / 2 == Approx( .5f ) );
        CHECK( corner[4].x - corner[4].width / 2 == Approx( corner.front().width / 2 ) );
        const auto covered = glass_barrier_parts( railing, { true, true, false, false }, true );
        REQUIRE( covered.size() == corner.size() );
        CHECK( covered.front().top == Approx( railing ? 1.10f : fp3d_camera::floor_height - .08f ) );
        CHECK( covered[1].top == Approx( covered.front().top ) );
        CHECK( covered[3].top == Approx( covered[1].bottom ) );
    }
}

TEST_CASE( "fp3d_monster_cutaway_uses_only_camera_side_walls_for_visible_monsters",
           "[fp3d][overhead][geometry]" )
{
    using namespace fp3d_snapshot;
    scene_snapshot scene;
    scene.origin = tripoint_abs_ms::zero;
    cell support;
    support.position = scene.origin;
    cell near_wall;
    near_wall.kind = terrain_kind::wall;
    near_wall.position = scene.origin + tripoint_rel_ms::south;
    cell far_wall = near_wall;
    far_wall.position = scene.origin + tripoint_rel_ms::north;
    scene.cells = { support, near_wall, far_wall };
    sprite monster;
    monster.position = support.position;
    monster.kind = sprite_kind::monster;
    monster.height = 1.2f;
    scene.sprites.push_back( monster );
    const auto cell_at = [&]( const tripoint_abs_ms &position ) -> const cell * {
        const auto found = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const cell &tile ) {
            return tile.position == position;
        } );
        return found == scene.cells.end() ? nullptr : &*found;
    };
    const fp3d_camera::offset eye{ 0.f, 8.f, 9.f };
    const auto walls = fp3d_scene::monster_cutaway_walls( scene, eye, cell_at );
    CHECK( walls.count( near_wall.position ) == 1 );
    CHECK( walls.count( far_wall.position ) == 0 );
    scene.cells.front().known = knowledge::remembered;
    CHECK( fp3d_scene::monster_cutaway_walls( scene, eye, cell_at ).empty() );
}

TEST_CASE( "Paired metal doors follow the jamb row when either leaf opens", "[fp3d][world_prop_fixes]" )
{
    using fp3d_snapshot::cell;
    using kind = fp3d_snapshot::terrain_kind;
    cell opening;
    opening.position = tripoint_abs_ms( 20, 20, 0 );
    opening.terrain = "t_door_metal_locked";
    opening.kind = kind::closed_door;
    cell partner;
    partner.kind = kind::closed_door;
    partner.terrain = "t_door_metal_pickable";
    cell wall;
    wall.kind = kind::wall;
    for( const bool north_south : { true, false } ) {
        const auto row = north_south ? tripoint_rel_ms::north : tripoint_rel_ms::east;
        const auto side = north_south ? tripoint_rel_ms::west : tripoint_rel_ms::south;
        const auto known = [&]( const tripoint_abs_ms &p ) -> const cell * {
            if( p == opening.position + row ) {
                return &partner;
            }
            if( p == opening.position - row || p == opening.position + side ) {
                return &wall;
            }
            return nullptr;
        };
        CHECK( fp3d_scene::opening_turn( opening, known ) == north_south );
        partner.kind = kind::open_door;
        partner.terrain = "t_door_metal_o";
        CHECK( fp3d_scene::opening_turn( opening, known ) == north_south );
        partner.kind = kind::closed_door;
        partner.terrain = "t_door_metal_pickable";
    }
}

TEST_CASE( "Utility shelves and entertainment centers retain real separate surfaces",
           "[fp3d][world_prop_fixes]" )
{
    using namespace fp3d_furniture;
    const auto rack = describe( "f_utility_shelf" );
    const auto media = describe( "f_entertainment_center" );
    const auto books = describe( "f_bookcase" );
    REQUIRE( rack );
    REQUIRE( media );
    REQUIRE( books );
    CHECK( rack->shape == kind::rack );
    CHECK( media->shape == kind::entertainment_center );
    CHECK( books->shape == kind::cabinet );
    const auto &render_parts = parts( media->shape );
    REQUIRE( render_parts.size() == 13 );
    CHECK( item_surface( media->shape ) == render_parts[5].top );
    // A TV-sized opening centered at +Z is unobstructed above the base.
    CHECK( std::none_of( render_parts.begin(), render_parts.end(), []( const part &box ) {
        return std::abs( box.x ) < box.width * .5f && box.z + box.depth * .5f > .20f &&
               box.bottom <= 1.f && box.top >= 1.f;
    } ) );
    CHECK( facing( media->shape, { true, false, false, false } ) !=
           facing( media->shape, { false, true, false, false } ) );
}

TEST_CASE( "fp3d_snapshot_keeps_hidden_door_memory", "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms player = you.pos_bub( here );
    for( int dy = -12; dy <= 12; ++dy ) {
        REQUIRE( here.ter_set( player + tripoint_rel_ms( 1, dy, 0 ), ter_str_id( "t_wall" ) ) );
    }
    const tripoint_bub_ms target = player + tripoint_rel_ms( 2, 0, 0 );
    const tripoint_bub_ms unknown = player + tripoint_rel_ms( 3, 0, 0 );
    REQUIRE( here.ter_set( target, ter_str_id( "t_door_c" ) ) );
    you.memorize_terrain( here.get_abs( target ), "t_door_c", 0, 0 );
    you.memorize_terrain( here.get_abs( unknown ), "", 0, 0 );
    refresh_vision( here, player.z() );
    const auto &variables = here.get_visibility_variables_cache();
    REQUIRE( here.get_visibility( here.access_cache(
                                      player.z() ).visibility_cache[target.x()][target.y()],
                                  variables ) != visibility_type::CLEAR );
    const auto before = fp3d_snapshot::capture( you, here );
    const auto *remembered = find_cell( before, here.get_abs( target ) );
    REQUIRE( remembered );
    CHECK( remembered->known == fp3d_snapshot::knowledge::remembered );
    CHECK( remembered->terrain == "t_door_c" );

    // A live change behind the wall must not reach the presentation snapshot.
    REQUIRE( here.ter_set( target, ter_str_id( "t_door_o" ) ) );
    refresh_vision( here, player.z() );
    const auto after = fp3d_snapshot::capture( you, here );
    remembered = find_cell( after, here.get_abs( target ) );
    REQUIRE( remembered );
    CHECK( remembered->known == fp3d_snapshot::knowledge::remembered );
    CHECK( remembered->terrain == "t_door_c" );
    CHECK( remembered->kind == fp3d_snapshot::terrain_kind::closed_door );
    CHECK( find_cell( after, here.get_abs( unknown ) ) == nullptr );
}

TEST_CASE( "fp3d_snapshot_obeys_visibility_cache_freshness", "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms target = you.pos_bub( here ) + tripoint_rel_ms::east;
    REQUIRE( here.ter_set( target, ter_str_id( "t_door_c" ) ) );
    you.memorize_terrain( here.get_abs( target ), "t_door_c", 0, 0 );
    refresh_vision( here, target.z() );
    const auto closed = fp3d_snapshot::capture( you, here );
    const auto *door = find_cell( closed, here.get_abs( target ) );
    REQUIRE( door );
    CHECK( door->known == fp3d_snapshot::knowledge::visible );
    CHECK( door->kind == fp3d_snapshot::terrain_kind::closed_door );

    REQUIRE( here.open_door( you, target, true, false ) );
    here.invalidate_visibility_cache();
    const auto stale = fp3d_snapshot::capture( you, here );
    door = find_cell( stale, here.get_abs( target ) );
    REQUIRE( door );
    CHECK( door->known == fp3d_snapshot::knowledge::remembered );
    CHECK( door->terrain == "t_door_c" );
    CHECK( here.get_visibility_variables_cache().visibility_cache_dirty );

    refresh_vision( here, target.z() );
    const auto opened = fp3d_snapshot::capture( you, here );
    door = find_cell( opened, here.get_abs( target ) );
    REQUIRE( door );
    CHECK( door->known == fp3d_snapshot::knowledge::visible );
    CHECK( door->terrain == "t_door_o" );
    CHECK( door->kind == fp3d_snapshot::terrain_kind::open_door );
    CHECK( you.get_memorized_tile( here.get_abs( target ) ).get_ter_id() == "t_door_c" );
}

TEST_CASE( "fp3d_snapshot_classifies_visible_wall", "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const tripoint_bub_ms wall_pos = you.pos_bub( here ) + tripoint_rel_ms::west;
    const std::string wall_id = GENERATE( "t_wall", "t_brick_wall", "t_wall_wood" );
    REQUIRE( here.ter_set( wall_pos, ter_str_id( wall_id ) ) );
    refresh_vision( here, wall_pos.z() );
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto *wall = find_cell( scene, here.get_abs( wall_pos ) );
    REQUIRE( wall );
    CHECK( wall->terrain == wall_id );
    CHECK( wall->known == fp3d_snapshot::knowledge::visible );
    CHECK( wall->kind == fp3d_snapshot::terrain_kind::wall );
}

TEST_CASE( "fp3d_iris_water_uses_native_terrain_definitions", "[fp3d][iris_water]" )
{
    using fp3d_snapshot::terrain_water;
    using fp3d_snapshot::water_depth;
    const auto traits = []( const char *id ) {
        const ter_str_id terrain( id );
        REQUIRE( terrain.is_valid() );
        return terrain_water( terrain.obj() );
    };
    const auto tidal = traits( "t_swater_surf" );
    REQUIRE( tidal );
    CHECK( tidal->salt );
    const auto sewage = traits( "t_sewage" );
    REQUIRE( sewage );
    CHECK( sewage->sewage );
    CHECK( sewage->depth == water_depth::shallow );
    const auto flood = traits( "t_water_sh_flood" );
    REQUIRE( flood );
    CHECK( flood->depth == water_depth::shallow );
    CHECK_FALSE( flood->current );
    for( const char *id : { "t_puddle", "t_puddle_underground" } ) {
        const auto puddle = traits( id );
        REQUIRE( puddle );
        CHECK( puddle->depth == water_depth::shallow );
        fp3d_snapshot::cell tile;
        tile.terrain = id;
        tile.water = puddle;
        CHECK( fp3d_scene::water_surface_offset( tile ) < 0.f );
        CHECK( fp3d_iris::terrain_material( tile ).shader_id == "minecraft:water" );
    }
    const auto volume = traits( "t_water_cube" );
    REQUIRE( volume );
    CHECK( volume->submerged );
    CHECK( volume->depth == water_depth::deep );
    fp3d_snapshot::cell submerged;
    submerged.terrain = "t_water_cube";
    submerged.water = volume;
    CHECK( fp3d_scene::water_surface_offset( submerged ) == 0.f );
    CHECK_FALSE( traits( "t_water_pump" ) );
    CHECK_FALSE( traits( "t_lava" ) );

    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto pool_location = you.pos_bub( here ) + tripoint_rel_ms::east;
    const auto river_location = you.pos_bub( here ) + tripoint_rel_ms::west;
    REQUIRE( here.ter_set( pool_location, ter_str_id( "t_water_pool" ) ) );
    REQUIRE( here.ter_set( river_location, ter_str_id( "t_water_moving_dp" ) ) );
    refresh_vision( here, you.posz() );
    for( const bool camera : { false, true } ) {
        const auto scene = camera ? fp3d_snapshot::capture_camera( you, here, 0, 0 ) :
                           fp3d_snapshot::capture( you, here, 0, 0 );
        const auto *pool = find_cell( scene, here.get_abs( pool_location ) );
        const auto *river = find_cell( scene, here.get_abs( river_location ) );
        REQUIRE( pool );
        REQUIRE( river );
        REQUIRE( pool->water );
        REQUIRE( river->water );
        const auto material = fp3d_iris::terrain_material( *pool );
        CHECK( material.shader_id == "minecraft:water" );
        CHECK( material.deep_water );
        CHECK_FALSE( material.flowing_water );
        CHECK( fp3d_iris::terrain_material( *river ).flowing_water );
    }
}

TEST_CASE( "fp3d_iris_distant_water_resolves_native_and_pack_materials", "[fp3d][horizons][iris_water]" )
{
    const fp3d_iris::material_id_map materials( {
        { 10001, { "minecraft:water" } },
        { 10002, { "cdda:t_water_moving_dp:depth=deep:flowing=true" } }
    } );
    const auto river = fp3d_iris::distant_water_material( "t_water_moving_dp", true );
    CHECK( river.surface == fp3d_iris::material_surface::water );
    CHECK( materials.resolve( river ) == 10002 );
    const auto puddle = fp3d_iris::distant_water_material( "t_puddle", false );
    CHECK( puddle.states.at( "depth" ) == "shallow" );
    CHECK( materials.resolve( puddle ) == 10001 );

    const auto unknown = fp3d_iris::distant_water_material( "test_missing_distant_water", true );
    CHECK( unknown.states.at( "depth" ) == "deep" );
    CHECK( materials.resolve( unknown ) == 10001 );
    const fp3d_iris::material_id_map unmapped( {} );
    CHECK_FALSE( unmapped.resolve( unknown ) );
}

TEST_CASE( "fp3d_iris_uses_native_submersion_only_for_the_player_camera", "[fp3d][iris_water]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto position = you.pos_bub( here );
    REQUIRE( here.ter_set( position, ter_str_id( "t_water_dp" ) ) );
    refresh_vision( here, you.posz() );
    fp3d_iris::frame_history history;
    const fp3d_camera::pose camera{};
    const auto clock = fp3d_iris::read_world_clock( calendar::turn );
    const auto frame = [&]( const fp3d_snapshot::scene_snapshot &scene, bool overhead ) {
        return history.prepare( scene, camera, {}, 640, 480, overhead, clock, 1 );
    };

    const bool original_underwater = you.is_underwater();
    on_out_of_scope restore( [&]() { you.set_underwater( original_underwater ); } );
    you.set_underwater( false );
    const auto surface = fp3d_snapshot::capture_camera( you, here, 0, 0 );
    CHECK_FALSE( surface.submerged_eye_height );
    const auto above = frame( surface, false );
    REQUIRE( above );
    CHECK( above->current.eye_in_water == 0 );
    history.presented( *above );

    you.set_underwater( true );
    const auto submerged = fp3d_snapshot::capture_camera( you, here, 0, 0 );
    CHECK( submerged.player_underwater );
    REQUIRE( submerged.submerged_eye_height );
    CHECK( *submerged.submerged_eye_height < fp3d_scene::water_surface_height );
    const auto below = frame( submerged, false );
    REQUIRE( below );
    CHECK( below->current.eye_in_water == 1 );
    REQUIRE( below->previous );
    CHECK( below->previous->eye_in_water == 0 );
    CHECK( below->frame_counter == 1 );
    history.presented( *below );
    const auto still_below = frame( submerged, false );
    REQUIRE( still_below );
    REQUIRE( still_below->previous );
    CHECK( still_below->previous->eye_in_water == 1 );

    const auto orbit = frame( submerged, true );
    REQUIRE( orbit );
    CHECK( orbit->current.eye_in_water == 0 );
    CHECK_FALSE( orbit->previous );
    const auto resurfaced = frame( surface, false );
    REQUIRE( resurfaced );
    REQUIRE( resurfaced->previous );
    CHECK( resurfaced->previous->eye_in_water == 1 );
    CHECK( resurfaced->current.eye_in_water == 0 );
    CHECK( resurfaced->frame_counter == 2 );
    CHECK( you.is_underwater() );
}

TEST_CASE( "fp3d_snapshot_preserves_state_and_absolute_coordinates", "[fp3d]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    refresh_vision( here, you.posz() );
    const auto position = you.pos_abs();
    const auto turn = calendar::turn;
    const int moves = you.get_moves();
    const int stamina = you.get_stamina();
    const int hp = you.get_hp();
    for( int i = 0; i < 10; ++i ) {
        const auto scene = fp3d_snapshot::capture( you, here );
        CHECK( scene.origin == position );
        const auto *east = find_cell( scene, position + tripoint_rel_ms::east );
        REQUIRE( east );
        CHECK( east->position - scene.origin == tripoint_rel_ms::east );
    }
    CHECK( you.pos_abs() == position );
    CHECK( calendar::turn == turn );
    CHECK( you.get_moves() == moves );
    CHECK( you.get_stamina() == stamina );
    CHECK( you.get_hp() == hp );

    you.set_moves( 1000 );
    avatar_action::move( you, here, tripoint_rel_ms::east );
    REQUIRE( you.pos_abs() == position + tripoint_rel_ms::east );
    refresh_vision( here, you.posz() );
    const auto moved = fp3d_snapshot::capture( you, here );
    CHECK( moved.origin == you.pos_abs() );
    const auto *old_ground = find_cell( moved, position );
    REQUIRE( old_ground );
    CHECK( old_ground->position - moved.origin == tripoint_rel_ms::west );
}

TEST_CASE( "fp3d_overhead_gait_badges_do_not_resize_the_avatar_body", "[fp3d][overhead][avatar]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    restore_on_out_of_scope restore_icons( show_creature_overlay_icons );
    show_creature_overlay_icons = true;
    const auto player_image = [&]() {
        fp3d_snapshot::prepare_view( you, here );
        const auto scene = fp3d_snapshot::capture( you, here );
        const auto player = std::find_if( scene.sprites.begin(), scene.sprites.end(),
        []( const auto &image ) { return image.is_avatar; } );
        REQUIRE( player != scene.sprites.end() );
        return *player;
    };
    you.set_movement_mode( move_mode_id( "walk" ) );
    const auto walking = player_image();
    const auto body_key = fp3d_materials::sprite_key( walking );
    for( const std::string gait : { "run", "crouch", "prone", "walk" } ) {
        CAPTURE( gait );
        you.set_movement_mode( move_mode_id( gait ) );
        REQUIRE( you.current_movement_mode() == move_mode_id( gait ) );
        const auto image = player_image();
        CHECK( fp3d_materials::sprite_key( image ) == body_key );
        CHECK( image.overlays == walking.overlays );
        CHECK( std::count( image.status_icons.begin(), image.status_icons.end(),
                          "overlay_" + gait ) == ( gait == "walk" ? 0 : 1 ) );
        if( gait == "run" ) {
            CHECK( image.height == walking.height );
        }
    }
    you.add_effect( efftype_id( "bleed" ), 10_minutes );
    you.add_effect( efftype_id( "webbed" ), 10_minutes );
    const auto affected = player_image();
    CHECK( fp3d_materials::sprite_key( affected ) == body_key );
    CHECK( affected.height == walking.height );
    CHECK( affected.bleeding );
    CHECK( affected.status_icons == std::vector<std::string>{ "overlay_effect_webbed" } );
}

TEST_CASE( "fp3d_snapshot_filters_creatures_separately_from_terrain", "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto target = you.pos_bub( here ) + tripoint_rel_ms( 2, 0, 0 );
    monster &zombie = spawn_test_monster( "mon_zombie", target, false );
    here.add_item_or_charges( target, item( itype_id( "rock" ) ) );
    refresh_vision( here, target.z() );
    REQUIRE( you.sees( here, zombie ) );
    const auto position = here.get_abs( target );
    const auto has = [&]( const fp3d_snapshot::scene_snapshot & scene, const std::string & id ) {
        return std::any_of( scene.sprites.begin(), scene.sprites.end(), [&]( const auto & image ) {
            return image.position == position && image.id == id;
        } );
    };
    const auto rng_before = rng_get_engine();
    const auto visible = fp3d_snapshot::capture( you, here );
    CHECK( has( visible, "mon_zombie" ) );
    CHECK( has( visible, "rock" ) );
    const auto rock = std::find_if( visible.sprites.begin(), visible.sprites.end(),
    []( const auto & image ) {
        return image.id == "rock";
    } );
    REQUIRE( rock != visible.sprites.end() );
    CHECK( rock->height == Approx( .7f ) );
    CHECK( rng_get_engine() == rng_before );
    zombie.add_effect( efftype_id( "invisibility" ), 1_hours );
    REQUIRE_FALSE( you.sees( here, zombie ) );
    const auto cloaked = fp3d_snapshot::capture( you, here );
    const auto *ground = find_cell( cloaked, position );
    REQUIRE( ground );
    CHECK( ground->known == fp3d_snapshot::knowledge::visible );
    CHECK_FALSE( has( cloaked, "mon_zombie" ) );
    CHECK( has( cloaked, "rock" ) );
    zombie.remove_effect( efftype_id( "invisibility" ) );
    REQUIRE( here.ter_set( target - tripoint_rel_ms::east, ter_str_id( "t_wall" ) ) );
    refresh_vision( here, target.z() );
    REQUIRE_FALSE( you.sees( here, zombie ) );
    const auto blocked = fp3d_snapshot::capture( you, here );
    CHECK_FALSE( has( blocked, "mon_zombie" ) );
    CHECK_FALSE( has( blocked, "rock" ) );
}

TEST_CASE( "fp3d_snapshot_does_not_reveal_sealed_items_or_stale_sprites", "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto target = you.pos_bub( here ) + tripoint_rel_ms::south;
    here.add_item_or_charges( target, item( itype_id( "rock" ) ) );
    here.furn_set( target, furn_str_id( "f_crate_c" ) );
    refresh_vision( here, target.z() );
    REQUIRE_FALSE( here.sees_some_items( target, you ) );
    const auto closed = fp3d_snapshot::capture( you, here );
    const auto *ground = find_cell( closed, here.get_abs( target ) );
    REQUIRE( ground );
    CHECK( ground->known == fp3d_snapshot::knowledge::visible );
    CHECK( world_sprite_count( closed ) == 0 );
    here.furn_set( target, furn_str_id( "f_crate_o" ) );
    refresh_vision( here, target.z() );
    REQUIRE( here.sees_some_items( target, you ) );
    const auto opened = fp3d_snapshot::capture( you, here );
    REQUIRE( world_sprite_count( opened ) == 1 );
    CHECK( opened.sprites.front().id == "rock" );
    here.invalidate_visibility_cache();
    const auto stale = fp3d_snapshot::capture( you, here );
    CHECK( world_sprite_count( stale ) == 0 );
}

TEST_CASE( "fp3d_detects_revivable_corpses_below_visible_items", "[fp3d][mp_badges]" )
{
    prepare_scene();
    auto &here = get_map();
    avatar &you = get_avatar();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::east;
    here.add_item_or_charges( p, item::make_corpse( mtype_id( "mon_zombie" ), calendar::turn ) );
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    refresh_vision( here, p.z() );
    const auto check = [&]( bool marker ) {
        const auto scene = fp3d_snapshot::capture( you, here );
        const auto it = std::find_if( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &s ) {
            return s.position == here.get_abs( p ) && s.kind == fp3d_snapshot::sprite_kind::item;
        } );
        REQUIRE( it != scene.sprites.end() );
        CHECK( it->id == "rock" );
        CHECK( it->revivable == marker );
    };
    check( true );
    auto stack = here.i_at( p );
    stack.begin()->set_damage( stack.begin()->max_damage() );
    check( false );
    here.i_clear( p );
}

TEST_CASE( "surface_item_waves_follow_world_positions_in_local_and_guest_views", "[fp3d][water_float]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::east;
    const auto dry = p + tripoint_rel_ms::south;
    here.ter_set( p, ter_str_id( "t_water_sh" ) );
    here.ter_set( dry, ter_str_id( "t_pavement" ) );
    here.add_item_or_charges( p, item( itype_id( "rock" ) ) );
    here.add_item_or_charges( dry, item( itype_id( "rock" ) ) );
    refresh_vision( here, p.z() );
    const auto check = []( const auto &scene, const tripoint_abs_ms &water, const tripoint_abs_ms &land ) {
        const auto find = [&]( const tripoint_abs_ms &at ) {
            return std::find_if( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &s ) {
                return s.position == at && s.kind == fp3d_snapshot::sprite_kind::item;
            } );
        };
        const auto wet = find( water );
        const auto stationary = find( land );
        REQUIRE( wet != scene.sprites.end() );
        REQUIRE( stationary != scene.sprites.end() );
        CHECK( wet->floating_item );
        CHECK( wet->elevation == Approx( fp3d_scene::water_surface_height ) );
        CHECK_FALSE( stationary->floating_item );
        float low = 1;
        float high = 0;
        for( int ms = 0; ms < 5000; ms += 100 ) {
            const auto wave = fp3d_item_float::sample( *wet, ms );
            low = std::min( low, wave.lift );
            high = std::max( high, wave.lift );
            const auto drift = fp3d_item_float::overhead( water, ms );
            CHECK( std::abs( drift.x ) < .06f );
            CHECK( std::abs( drift.y ) < .08f );
            CHECK( fp3d_item_float::sample( *stationary, ms ).lift == 0 );
        }
        CHECK( low >= 0 );
        CHECK( high < .08f );
        CHECK( high - low > .04f );
        CHECK( wet->position == water );
    };
    check( fp3d_snapshot::capture( you, here ), here.get_abs( p ), here.get_abs( dry ) );
    here.i_clear( p );
    here.i_clear( dry );
#if defined(_WIN32)
    using namespace fp3d_multiplayer;
    peer_view guest;
    REQUIRE( guest.apply_terrain(
                 R"({"base":0,"version":1,"z":0,"cells":[[0,0,"t_water_sh","","rock",0,0],[0,1,"t_pavement","","rock",0,0]]})", true ) );
    for( bool overhead : { false, true } ) {
        check( capture_peer_scene( guest, { peer_pose{} }, overhead ),
               tripoint_abs_ms( 0, 0, 0 ), tripoint_abs_ms( 0, 1, 0 ) );
    }
#endif
}

TEST_CASE( "fp3d_zombie_effect_badges_preserve_body_and_native_detection", "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms( 0, -2, 0 );
    monster &zombie = spawn_test_monster( "mon_zombie", p, false );
    refresh_vision( here, p.z() );
    const auto capture = [&]() {
        const auto rng_before = rng_get_engine();
        const auto scene = fp3d_snapshot::capture( you, here );
        CHECK( rng_get_engine() == rng_before );
        const auto image = std::find_if( scene.sprites.begin(), scene.sprites.end(),
        []( const auto &sprite ) { return sprite.id == "mon_zombie"; } );
        REQUIRE( image != scene.sprites.end() );
        return *image;
    };
    REQUIRE( zombie.sees( here, you ) );
    REQUIRE( zombie.attitude_to( you ) == Creature::Attitude::HOSTILE );
    const auto normal = capture();
    CHECK( normal.alerted );
    CHECK( normal.overlays.empty() );
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto player = std::find_if( scene.sprites.begin(), scene.sprites.end(),
    []( const auto &image ) { return image.is_avatar; } );
    REQUIRE( player != scene.sprites.end() );
    CHECK( normal.height == Approx( player->height ) );
    const auto before_time = calendar::turn;
    const auto before_moves = you.get_moves();
    for( const std::string effect : { "stunned", "downed", "webbed", "onfire" } ) {
        CAPTURE( effect );
        zombie.add_effect( efftype_id( effect ), 10_minutes );
        const auto affected = capture();
        CHECK( affected.height == normal.height );
        CHECK( affected.display_scale == normal.display_scale );
        CHECK( affected.overlays.empty() );
        CHECK( affected.status_icons == std::vector<std::string>{ "overlay_effect_" + effect } );
        zombie.remove_effect( efftype_id( effect ) );
    }
    zombie.add_effect( efftype_id( "bleed" ), 10_minutes );
    CHECK( capture().bleeding );
    zombie.remove_effect( efftype_id( "bleed" ) );
    zombie.add_effect( efftype_id( "attention" ), 10_minutes );
    const auto attention = capture();
    CHECK( attention.status_icons == std::vector<std::string>{ "overlay_effect_attention" } );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    // Native perception, rather than the attention effect, owns the alert.
    zombie.add_effect( efftype_id( "blind" ), 10_minutes );
    REQUIRE_FALSE( zombie.sees( here, you ) );
    CHECK_FALSE( capture().alerted );
}

TEST_CASE( "fp3d_snapshot_copies_visible_npc_appearance_by_value", "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    npc &person = spawn_npc( ( you.pos_bub( here ) + tripoint_rel_ms( 0, -2, 0 ) ).xy(),
                             "test_talker" );
    refresh_vision( here, you.posz() );
    REQUIRE( you.sees( here, person ) );
    const auto rng_before = rng_get_engine();
    const auto first = fp3d_snapshot::capture( you, here );
    const auto find_person = [&]( const fp3d_snapshot::scene_snapshot & scene ) {
        return std::find_if( scene.sprites.begin(), scene.sprites.end(), [&]( const auto & image ) {
            return image.kind == fp3d_snapshot::sprite_kind::character &&
                   image.position == person.pos_abs();
        } );
    };
    const auto appearance = find_person( first );
    REQUIRE( appearance != first.sprites.end() );
    CHECK( appearance->overlays == person.get_overlay_ids() );
    CHECK( appearance->male == person.male );
    const auto player = std::find_if( first.sprites.begin(), first.sprites.end(),
    []( const auto &image ) { return image.is_avatar; } );
    REQUIRE( player != first.sprites.end() );
    CHECK( appearance->height == Approx( player->height ) );
    CHECK( rng_get_engine() == rng_before );
    const bool old_male = person.male;
    person.male = !old_male;
    const auto second = fp3d_snapshot::capture( you, here );
    const auto changed = find_person( second );
    REQUIRE( changed != second.sprites.end() );
    CHECK( changed->male != old_male );
    CHECK( appearance->male == old_male );
    CHECK( appearance->id == ( old_male ? "npc_male" : "npc_female" ) );

    restore_on_out_of_scope restore_icons( show_creature_overlay_icons );
    show_creature_overlay_icons = true;
    person.add_effect( efftype_id( "bleed" ), 10_minutes );
    person.add_effect( efftype_id( "stunned" ), 10_minutes );
    person.add_effect( efftype_id( "webbed" ), 10_minutes );
    const auto third = fp3d_snapshot::capture( you, here );
    const auto affected = find_person( third );
    REQUIRE( affected != third.sprites.end() );
    CHECK( affected->bleeding );
    CHECK( affected->status_icons == std::vector<std::string>{
        "overlay_effect_stunned", "overlay_effect_webbed"
    } );
    CHECK( affected->display_scale == changed->display_scale );
    CHECK( fp3d_materials::sprite_key( *affected ) == fp3d_materials::sprite_key( *changed ) );
}

TEST_CASE( "fp3d_snapshot_captures_native_visible_clouds_and_energy_fields",
           "[fp3d][vision][field_sprites]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here );
    const auto has_field = [&]( const fp3d_snapshot::scene_snapshot &scene, const std::string &id ) {
        return std::any_of( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &image ) {
            return image.kind == fp3d_snapshot::sprite_kind::field &&
                   image.position == here.get_abs( p ) && image.id == id && image.field_intensity == 1;
        } );
    };
    for( const char *id : { "fd_toxic_gas", "fd_tear_gas", "fd_nuke_gas", "fd_fungal_haze",
                           "fd_fog", "fd_electricity", "fd_plasma", "fd_fire", "fd_smoke" } ) {
        const field_type_str_id type( id );
        REQUIRE( here.add_field( p, type, 1, 10_minutes ) );
        refresh_vision( here, p.z() );
        const auto scene = fp3d_snapshot::capture( you, here );
        CHECK( has_field( scene, id ) );
        here.delete_field( p, type );
        refresh_vision( here, p.z() );
        CHECK_FALSE( has_field( fp3d_snapshot::capture( you, here ), id ) );
    }
    for( const char *id : { "fd_hot_air1", "fd_electricity_unlit", "fd_clairvoyant", "fd_blood" } ) {
        const field_type_str_id type( id );
        REQUIRE( here.add_field( p, type, 1, 10_minutes ) );
        refresh_vision( here, p.z() );
        CHECK_FALSE( has_field( fp3d_snapshot::capture( you, here ), id ) );
        here.delete_field( p, type );
    }
}
TEST_CASE( "fp3d_snapshot_respects_native_field_item_suppression", "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto target = you.pos_bub( here ) + tripoint_rel_ms( 0, 2, 0 );
    here.add_item_or_charges( target, item( itype_id( "rock" ) ) );
    here.add_field( target, fd_fire, 1, 10_minutes );
    const auto smoke_at = target + tripoint_rel_ms::east;
    here.add_field( smoke_at, field_type_str_id( "fd_smoke" ), 2, 10_minutes );
    refresh_vision( here, target.z() );
    REQUIRE_FALSE( here.field_at( target ).displayed_field_type()->display_items );
    REQUIRE( here.sees_some_items( target, you ) );
    const auto fire = fp3d_snapshot::capture( you, here );
    const auto *ground = find_cell( fire, here.get_abs( target ) );
    REQUIRE( ground );
    CHECK( ground->known == fp3d_snapshot::knowledge::visible );
    CHECK( world_sprite_count( fire ) == 0 );
    const auto has_field = []( const fp3d_snapshot::scene_snapshot &scene, const tripoint_abs_ms &p,
                               const std::string &id, int intensity ) {
        return std::any_of( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &image ) {
            return image.kind == fp3d_snapshot::sprite_kind::field && image.position == p &&
                   image.id == id && image.field_intensity == intensity;
        } );
    };
    CHECK( has_field( fire, here.get_abs( target ), "fd_fire", 1 ) );
    CHECK( has_field( fire, here.get_abs( smoke_at ), "fd_smoke", 2 ) );
    here.remove_field( target, fd_fire );
    refresh_vision( here, target.z() );
    // Native removal first sets intensity zero; its displayed field remains
    // until normal field cleanup. The snapshot must not perform that cleanup.
    CHECK_FALSE( here.field_at( target ).displayed_field_type()->display_items );
    const auto dead_fire = fp3d_snapshot::capture( you, here );
    CHECK( world_sprite_count( dead_fire ) == 0 );
    CHECK_FALSE( has_field( dead_fire, here.get_abs( target ), "fd_fire", 1 ) );
    here.delete_field( target, fd_fire );
    refresh_vision( here, target.z() );
    REQUIRE( here.field_at( target ).displayed_field_type()->display_items );
    const auto cleared = fp3d_snapshot::capture( you, here );
    REQUIRE( world_sprite_count( cleared ) == 1 );
    CHECK( cleared.sprites.front().id == "rock" );
}

TEST_CASE( "fp3d_blood_capture_tracks_visible_native_fields_without_memory_leaks", "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms( 0, 2, 0 );
    here.add_field( p, fd_blood, 3, 10_minutes );
    refresh_vision( here, p.z() );
    const auto before_rng = rng_get_engine();
    const auto before_time = calendar::turn;
    const auto before_moves = you.get_moves();
    const auto bloody = fp3d_snapshot::capture( you, here );
    const auto *tile = find_cell( bloody, here.get_abs( p ) );
    REQUIRE( tile );
    REQUIRE( tile->ground_fields.size() == 1 );
    CHECK( tile->ground_fields.front().id == "fd_blood" );
    CHECK( tile->ground_fields.front().intensity == 3 );
    CHECK( rng_get_engine() == before_rng );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    here.invalidate_visibility_cache();
    const auto hidden = fp3d_snapshot::capture( you, here );
    CHECK( std::none_of( hidden.cells.begin(), hidden.cells.end(), []( const auto &cell ) {
        return !cell.ground_fields.empty();
    } ) );
    here.delete_field( p, fd_blood );
    refresh_vision( here, p.z() );
    const auto clean = fp3d_snapshot::capture( you, here );
    REQUIRE( find_cell( clean, here.get_abs( p ) ) );
    CHECK( find_cell( clean, here.get_abs( p ) )->ground_fields.empty() );
}

TEST_CASE( "fp3d_ground_fields_keep_mixed_coverings_and_native_intensity",
           "[fp3d][vision][ground_fields]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms( 0, 2, 0 );
    const std::vector<std::string> ids{
        "fd_blood", "fd_blood_veggy", "fd_blood_insect", "fd_blood_invertebrate",
        "fd_acid", "fd_bile", "fd_slime", "fd_sap", "fd_sludge",
        "fd_gibs_flesh", "fd_gibs_veggy", "fd_gibs_insect", "fd_gibs_invertebrate",
        "fd_web", "fd_web_nostick", "fd_void_web", "fd_churned_earth",
        "fd_congealed_light", "fd_rubble", "fd_acid_vent"
    };
    for( const auto &id : ids ) {
        const field_type_str_id field( id );
        REQUIRE( field.is_valid() );
        REQUIRE( here.add_field( p, field, field->get_max_intensity(), 10_minutes ) );
    }
    // Invisible markers and volumetric gases must not become floor decals.
    here.add_field( p, field_type_str_id( "fd_clairvoyant" ), 1 );
    here.add_field( p, field_type_str_id( "fd_smoke" ), 1 );
    refresh_vision( here, p.z() );
    const auto before_rng = rng_get_engine();
    const auto before_time = calendar::turn;
    const auto before_moves = you.get_moves();
    const auto snapshot = fp3d_snapshot::capture( you, here );
    const auto *tile = find_cell( snapshot, here.get_abs( p ) );
    REQUIRE( tile );
    REQUIRE( tile->ground_fields.size() == ids.size() );
    for( const auto &id : ids ) {
        CAPTURE( id );
        const auto found = std::find_if( tile->ground_fields.begin(), tile->ground_fields.end(),
        [&]( const auto &field ) { return field.id == id; } );
        REQUIRE( found != tile->ground_fields.end() );
        CHECK( found->intensity == field_type_str_id( id )->get_max_intensity() );
    }
    CHECK( rng_get_engine() == before_rng );
    CHECK( calendar::turn == before_time );
    CHECK( you.get_moves() == before_moves );
    here.invalidate_visibility_cache();
    const auto hidden = fp3d_snapshot::capture( you, here );
    CHECK( std::none_of( hidden.cells.begin(), hidden.cells.end(), []( const auto &cell ) {
        return !cell.ground_fields.empty();
    } ) );
    // Native removal marks the entry dead, retaining intensity 1 until cleanup.
    here.remove_field( p, field_type_str_id( "fd_acid" ) );
    refresh_vision( here, p.z() );
    const auto changed = fp3d_snapshot::capture( you, here );
    const auto *updated = find_cell( changed, here.get_abs( p ) );
    REQUIRE( updated );
    CHECK( updated->ground_fields.size() == ids.size() - 1 );
    CHECK( std::none_of( updated->ground_fields.begin(), updated->ground_fields.end(),
    []( const auto &field ) { return field.id == "fd_acid"; } ) );
}

TEST_CASE( "fp3d_ground_coverings_connect_same_type_visible_neighbours", "[fp3d][ground_fields]" )
{
    const std::array<tripoint_rel_ms, 4> dirs{ tripoint_rel_ms::south,
        tripoint_rel_ms::east, tripoint_rel_ms::west, tripoint_rel_ms::north };
    for( const std::string id : { "fd_blood", "fd_acid", "fd_slime", "fd_web", "fd_gibs_flesh" } ) {
        for( int mask = 0; mask < 16; ++mask ) {
            CAPTURE( id, mask );
            fp3d_snapshot::scene_snapshot scene;
            fp3d_snapshot::cell center;
            center.position = tripoint_abs_ms::zero;
            center.ground_fields = { { id, 3 } };
            scene.cells.push_back( center );
            for( unsigned i = 0; i < dirs.size(); ++i ) {
                auto neighbour = center;
                neighbour.position += dirs[i];
                neighbour.ground_fields = { { mask & ( 1 << i ) ? id : "fd_bile", 1 } };
                scene.cells.push_back( neighbour );
            }
            fp3d_snapshot::connect_ground_fields( scene );
            CHECK( scene.cells.front().ground_fields.front().connections == mask );
            scene.cells[1].known = fp3d_snapshot::knowledge::remembered;
            fp3d_snapshot::connect_ground_fields( scene );
            CHECK( scene.cells.front().ground_fields.front().connections == ( mask & ~1 ) );
            scene.cells[2].ground_fields.clear();
            fp3d_snapshot::connect_ground_fields( scene );
            CHECK( scene.cells.front().ground_fields.front().connections == ( mask & ~3 ) );
        }
    }
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms( 0, 2, 0 );
    here.add_field( p, fd_blood, 3 );
    here.add_field( p + tripoint_rel_ms::east, fd_blood, 1 );
    refresh_vision( here, p.z() );
    auto previous = fp3d_snapshot::capture_camera( you, here );
    REQUIRE( find_cell( previous, here.get_abs( p ) ) );
    CHECK( find_cell( previous, here.get_abs( p ) )->ground_fields.front().connections == 2 );
    here.delete_field( p + tripoint_rel_ms::east, fd_blood );
    refresh_vision( here, p.z() );
    const auto updated = fp3d_snapshot::capture_camera_reusing( you, here, &previous, 0, 0, false );
    REQUIRE( find_cell( updated, here.get_abs( p ) ) );
    CHECK( find_cell( updated, here.get_abs( p ) )->ground_fields.front().connections == 0 );
}

TEST_CASE( "fp3d_adjacent_stair_tiles_share_one_continuous_flight", "[fp3d][stairs]" )
{
    fp3d_snapshot::scene_snapshot scene;
    for( int y = 0; y < 3; ++y ) {
        for( int x = 0; x < 2; ++x ) {
            fp3d_snapshot::cell tile;
            tile.position = tripoint_abs_ms( x, y, 0 );
            tile.terrain = "t_stairs_up";
            tile.goes_up = true;
            scene.cells.push_back( tile );
        }
    }
    fp3d_snapshot::connect_stairs( scene );
    for( const auto &tile : scene.cells ) {
        REQUIRE( tile.stairs );
        CHECK( tile.stairs->rows == 3 );
        CHECK( tile.stairs->width == 2 );
        CHECK( tile.stairs->south == 2 - tile.position.y() );
    }
    scene.cells[2].goes_up = false;
    fp3d_snapshot::connect_stairs( scene );
    CHECK_FALSE( scene.cells[2].stairs );
    REQUIRE( scene.cells.front().stairs );
    CHECK( scene.cells.front().stairs->rows == 1 );
}

TEST_CASE( "fp3d_landscape_extends_beyond_reality_bubble_without_simulation", "[fp3d][landscape]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto distant = project_to<coords::omt>( you.pos_abs() + tripoint_rel_ms( 0, -168, 0 ) );
    const auto original = overmap_buffer.ter( distant );
    on_out_of_scope restore( [&]() {
        overmap_buffer.ter_set( distant, original );
    } );
    for( const std::string &id : {
             "field", "forest", "river_center", "road_ns"
         } ) {
        overmap_buffer.ter_set( distant, oter_id( id ) );
        fp3d_snapshot::prepare_view( you, here );
        const auto rng_before = rng_get_engine();
        const auto time_before = calendar::turn;
        const auto position_before = you.pos_abs();
        const auto explored = overmap_buffer.seen( distant );
        const auto scene = fp3d_snapshot::capture( you, here );
        REQUIRE_FALSE( scene.landscape.empty() );
        bool found = false;
        bool outside_details = true;
        for( const auto &patch : scene.landscape ) {
            const auto delta = patch.position - scene.origin;
            outside_details &= delta.x() > fp3d_snapshot::radius ||
                               delta.x() + patch.width <= -fp3d_snapshot::radius ||
                               delta.y() > fp3d_snapshot::radius ||
                               delta.y() + patch.depth <= -fp3d_snapshot::radius;
            if( project_to<coords::omt>( patch.position ) == distant ) {
                found = true;
                CHECK( patch.wooded == ( id == "forest" ) );
                CHECK( patch.terrain == ( id == "forest" ? "t_dirt" : id == "road_ns" ?
                                          "t_pavement" : id == "river_center" ? "t_water_dp" : "t_grass" ) );
            }
        }
        CHECK( found );
        CHECK( outside_details );
        CHECK( std::all_of( scene.landscape.begin(), scene.landscape.end(), []( const auto & patch ) {
            return patch.width != fp3d_snapshot::landscape_patch_size ||
                   patch.depth != fp3d_snapshot::landscape_patch_size ||
                   ( patch.position.x() % fp3d_snapshot::landscape_patch_size == 0 &&
                     patch.position.y() % fp3d_snapshot::landscape_patch_size == 0 );
        } ) );
        CHECK( rng_get_engine() == rng_before );
        CHECK( calendar::turn == time_before );
        CHECK( you.pos_abs() == position_before );
        CHECK( overmap_buffer.seen( distant ) == explored );
    }
    const auto city = project_to<coords::omt>( you.pos_abs() + tripoint_rel_ms( 0, -720, 0 ) );
    const auto old_city = overmap_buffer.ter( city );
    on_out_of_scope restore_city( [&]() {
        overmap_buffer.ter_set( city, old_city );
    } );
    const auto city_type = string_id<oter_type_t>( "s_gas_1" );
    REQUIRE( city_type.is_valid() );
    const oter_id city_terrain = city_type->get_first();
    REQUIRE( city_terrain != oter_id() );
    overmap_buffer.ter_set( city, city_terrain );
    fp3d_snapshot::prepare_view( you, here );
    const auto city_rng = rng_get_engine();
    const auto distant_city = fp3d_snapshot::capture( you, here );
    CHECK( std::any_of( distant_city.landscape.begin(),
    distant_city.landscape.end(), [&]( const auto & patch ) {
        return project_to<coords::omt>( patch.position ) == city && patch.building_height > 0 &&
               !patch.ground_present && patch.wall_material == "t_brick_wall";
    } ) );
    CHECK( rng_get_engine() == city_rng );

    // Multi-level silhouettes use existing overmap storeys; a roof marker at
    // z=2 must not produce a third floor or change the wall family.
    const tripoint_abs_omt second = city + tripoint_rel_omt( 0, 0, 1 );
    const tripoint_abs_omt roof = city + tripoint_rel_omt( 0, 0, 2 );
    const oter_id old_second = overmap_buffer.ter( second );
    const oter_id old_roof = overmap_buffer.ter( roof );
    on_out_of_scope restore_upper( [&]() {
        overmap_buffer.ter_set( second, old_second );
        overmap_buffer.ter_set( roof, old_roof );
    } );
    const oter_str_id house_base( "house_2story_base_north" );
    const oter_str_id house_second( "house_2story_second_north" );
    const oter_str_id house_roof( "house_2story_roof_north" );
    REQUIRE( house_base.is_valid() );
    REQUIRE( house_second.is_valid() );
    REQUIRE( house_roof.is_valid() );
    overmap_buffer.ter_set( city, house_base.id() );
    overmap_buffer.ter_set( second, house_second.id() );
    overmap_buffer.ter_set( roof, house_roof.id() );
    fp3d_snapshot::prepare_view( you, here );
    const auto tall_city = fp3d_snapshot::capture( you, here );
    CHECK( std::any_of( tall_city.landscape.begin(), tall_city.landscape.end(),
    [&]( const auto & patch ) {
        return project_to<coords::omt>( patch.position ) == city &&
               patch.building_height == 2 * fp3d_camera::floor_height &&
               patch.wall_material == "t_wall_wood";
    } ) );
    calendar::turn = calendar::turn_zero;
    fp3d_snapshot::prepare_view( you, here );
    CHECK( fp3d_snapshot::capture( you, here ).landscape.empty() );
    set_time_to_day();
    you.add_effect( efftype_id( "blind" ), 1_hours );
    fp3d_snapshot::prepare_view( you, here );
    CHECK( fp3d_snapshot::capture( you, here ).landscape.empty() );
}

TEST_CASE( "Legacy landscape joins ground to the distant skyline", "[fp3d][landscape][legacy_far_ground]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const override_option landscape_option( "FP3D_LANDSCAPE", "true" );
    const override_option landscape_detail( "FP3D_LANDSCAPE_DETAIL", "legacy" );
    const auto origin = you.pos_abs();
    const auto skyline = project_to<coords::omt>( origin + tripoint_rel_ms( 0, -720, 0 ) );
    constexpr int side = SEEX * 2;
    constexpr int near = fp3d_snapshot::landscape_radius;
    const std::array<tripoint_abs_ms, 4> seam{{
        origin + tripoint_rel_ms( 0, -near - 1, 0 ), origin + tripoint_rel_ms( 0, -near, 0 ),
        origin + tripoint_rel_ms( 0, near - 1, 0 ), origin + tripoint_rel_ms( 0, near, 0 )
    }};
    const std::array<oter_id, 4> terrains{{
        oter_id( "field" ), oter_id( "forest" ), oter_id( "river_center" ), oter_id( "road_ns" )
    }};
    const std::array<std::string_view, 4> materials{{ "t_grass", "t_dirt", "t_water_dp", "t_pavement" }};
    std::vector<std::pair<tripoint_abs_omt, oter_id>> restore;
    const on_out_of_scope restore_terrain( [&]() {
        for( auto it = restore.rbegin(); it != restore.rend(); ++it ) {
            overmap_buffer.ter_set( it->first, it->second );
        }
    } );
    const auto seed = [&]( const tripoint_abs_omt &omt, const oter_id &terrain ) {
        restore.emplace_back( omt, overmap_buffer.ter( omt ) );
        overmap_buffer.ter_set( omt, terrain );
    };
    for( size_t i = 0; i < terrains.size(); ++i ) {
        seed( skyline + tripoint_rel_omt( static_cast<int>( i ), 0, 0 ), terrains[i] );
    }
    const auto industrial = skyline + tripoint_rel_omt( 4, -1, 0 );
    const auto building_type = string_id<oter_type_t>( "s_gas_1" );
    REQUIRE( building_type.is_valid() );
    seed( industrial, building_type->get_first() );
    for( const auto &point : seam ) {
        seed( project_to<coords::omt>( point ), terrains.front() );
    }
    const oter_str_id cabin_type( "cabin_north" );
    REQUIRE( cabin_type.is_valid() );
    const std::array<tripoint_abs_omt, 3> cabins{{
        project_to<coords::omt>( origin + tripoint_rel_ms( 2 * side, near - 2 * side, 0 ) ),
        project_to<coords::omt>( origin + tripoint_rel_ms( 2 * side, near, 0 ) ),
        skyline + tripoint_rel_omt( 2, 1, 0 )
    }};
    for( const auto &cabin : cabins ) {
        seed( cabin, cabin_type.id() );
        seed( cabin + tripoint_rel_omt( 0, 0, 1 ), oter_id( "open_air" ) );
    }
    fp3d_snapshot::prepare_view( you, here );
    const auto rng_before = rng_get_engine();
    const auto frame = fp3d_snapshot::capture( you, here );
    const auto unique_ground = [&]( const tripoint_abs_ms &point, std::string_view material ) {
        int count = 0;
        for( const auto &patch : frame.landscape ) {
            const auto rel = point - patch.position;
            if( patch.ground_present && rel.x() >= 0 && rel.x() < patch.width &&
                rel.y() >= 0 && rel.y() < patch.depth ) {
                ++count;
                CHECK( patch.terrain == material );
            }
        }
        CHECK( count == 1 );
    };
    for( size_t i = 0; i < materials.size(); ++i ) {
        unique_ground( project_to<coords::ms>( skyline + tripoint_rel_omt(
                           static_cast<int>( i ), 0, 0 ) ) +
                       tripoint_rel_ms( side / 2, side / 2, 0 ), materials[i] );
    }
    for( const auto &point : seam ) {
        unique_ground( point, materials.front() );
    }
    for( const auto &cabin : cabins ) {
        int buildings = 0;
        for( const auto &patch : frame.landscape ) {
            if( patch.building_height > 0 && project_to<coords::omt>( patch.position ) == cabin ) {
                ++buildings;
                CHECK( patch.position == project_to<coords::ms>( cabin ) );
                CHECK( patch.building_height == fp3d_camera::floor_height );
                CHECK( patch.wall_material == "t_wall_wood" );
                CHECK_FALSE( patch.ground_present );
            }
        }
        CHECK( buildings == 1 );
    }
    CHECK( std::any_of( frame.landscape.begin(), frame.landscape.end(), [&]( const auto &patch ) {
        return patch.position == project_to<coords::ms>( industrial ) && patch.building_height > 0;
    } ) );
    // Even a diagonally positioned facade needs ground under all four corners.
    for( const int dx : { 0, side - 1 } ) {
        for( const int dy : { 0, side - 1 } ) {
            unique_ground( project_to<coords::ms>( industrial ) + tripoint_rel_ms( dx, dy, 0 ),
                           materials.front() );
        }
    }
    CHECK( rng_get_engine() == rng_before );

    // A stationary camera must see both upper-only and ground-level edits.
    auto initial = fp3d_snapshot::capture_camera( you, here, 0, 0 );
    REQUIRE_FALSE( initial.landscape.empty() );
    const auto check_sources = [&]( const fp3d_snapshot::scene_snapshot &snapshot ) {
        constexpr int reach = fp3d_snapshot::city_radius / side;
        constexpr int width = 2 * reach + 1;
        REQUIRE( snapshot.landscape_sources.size() == width * width );
        const auto center = project_to<coords::omt>( snapshot.origin );
        for( int y = 0; y < width; ++y ) {
            for( int x = 0; x < width; ++x ) {
                const auto omt = center + tripoint_rel_omt( x - reach, y - reach, -center.z() );
                if( snapshot.landscape_sources[y * width + x] != overmap_buffer.ter_existing( omt ) ) {
                    CAPTURE( x, y, omt );
                    FAIL( "Batched landscape source differs from the native terrain lookup" );
                }
            }
        }
    };
    check_sources( initial );
    const auto *storage = initial.landscape.data();
    const auto *sources = initial.landscape_sources.data();
    const auto cabin = cabins.back();
    seed( cabin + tripoint_rel_omt( 0, 0, 1 ), oter_id( "house_2story_second_north" ) );
    seed( cabin + tripoint_rel_omt( 0, 0, 2 ), oter_id( "house_2story_roof_north" ) );
    auto raised = fp3d_snapshot::capture_camera_reusing( you, here, &initial, 0, 0, false );
    CHECK( raised.landscape.data() == storage );
    CHECK( raised.landscape_sources.data() == sources );
    const auto facade = [&]( const auto &patch ) {
        return patch.position == project_to<coords::ms>( cabin ) && patch.building_height > 0;
    };
    const auto tall = std::find_if( raised.landscape.begin(), raised.landscape.end(), facade );
    REQUIRE( tall != raised.landscape.end() );
    CHECK( tall->building_height == 2 * fp3d_camera::floor_height );
    seed( cabin, terrains.back() );
    const auto road = fp3d_snapshot::capture_camera_reusing( you, here, &raised, 0, 0, false );
    check_sources( road );
    CHECK( std::none_of( road.landscape.begin(), road.landscape.end(), facade ) );
    const auto fresh = fp3d_snapshot::capture_camera( you, here, 0, 0 );
    REQUIRE( road.landscape.size() == fresh.landscape.size() );
    CHECK( std::equal( road.landscape.begin(), road.landscape.end(), fresh.landscape.begin(),
    []( const auto &a, const auto &b ) {
        return a.position == b.position && a.terrain == b.terrain && a.wooded == b.wooded &&
               a.width == b.width && a.depth == b.depth && a.building_height == b.building_height &&
               a.ground_present == b.ground_present && a.wall_material == b.wall_material;
    } ) );
}

TEST_CASE( "fp3d_landscape_modes_keep_native_scene", "[fp3d][landscape][horizons]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    auto &enabled = get_options().get_option( "FP3D_LANDSCAPE" );
    auto &detail = get_options().get_option( "FP3D_LANDSCAPE_DETAIL" );
    const auto saved_enabled = enabled.getValue();
    const auto saved_detail = detail.getValue();
    on_out_of_scope restore( [&]() {
        enabled.setValue( saved_enabled );
        detail.setValue( saved_detail );
    } );
    enabled.setValue( "true" );
    detail.setValue( "legacy" );
    fp3d_snapshot::prepare_view( you, here );
    const auto legacy = fp3d_snapshot::capture( you, here );
    REQUIRE_FALSE( legacy.landscape.empty() );
    detail.setValue( "advanced" );
    CHECK( fp3d_horizons::selected_mode() == fp3d_horizons::mode::advanced );
    const auto advanced = fp3d_snapshot::capture( you, here );
    CHECK( advanced.landscape.empty() );
    enabled.setValue( "false" );
    CHECK( fp3d_horizons::selected_mode() == fp3d_horizons::mode::off );
    const auto off = fp3d_snapshot::capture( you, here );
    CHECK( off.landscape.empty() );
    CHECK( off.cells.size() == legacy.cells.size() );
    CHECK( advanced.cells.size() == legacy.cells.size() );
    CHECK( off.sky.visible == legacy.sky.visible );
    CHECK( off.origin == legacy.origin );
    enabled.setValue( "true" );
    CHECK( fp3d_horizons::selected_mode() == fp3d_horizons::mode::advanced );
}

TEST_CASE( "fp3d_legacy_landscape_returns_after_advanced", "[fp3d][landscape][horizons]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const override_option enabled( "FP3D_LANDSCAPE", "true" );
    const override_option detail( "FP3D_LANDSCAPE_DETAIL", "legacy" );
    fp3d_snapshot::prepare_view( you, here );
    auto frame = fp3d_snapshot::capture_camera( you, here, 0, 0 );
    const auto count = frame.landscape.size();
    REQUIRE( count > 0 );
    {
        const override_option advanced( "FP3D_LANDSCAPE_DETAIL", "advanced" );
        frame = fp3d_snapshot::capture_camera_reusing( you, here, &frame, 0, 0, false );
        REQUIRE( frame.landscape.empty() );
        REQUIRE( frame.landscape_sources.empty() );
    }
    REQUIRE( fp3d_horizons::selected_mode() == fp3d_horizons::mode::legacy );
    SECTION( "Stationary camera reuses the advanced frame" ) {
        const auto *cells = frame.cells.data();
        CHECK( fp3d_snapshot::ensure_legacy_landscape( frame ) );
        CHECK( frame.landscape.size() == count );
        CHECK( frame.cells.data() == cells );
        CHECK_FALSE( fp3d_snapshot::ensure_legacy_landscape( frame ) );
        frame = fp3d_snapshot::capture_camera_reusing( you, here, &frame, 0, 0, false );
        CHECK( frame.landscape.size() == count );
    }
    SECTION( "Moving with an invalidated native visibility cache" ) {
        you.setpos( here, you.pos_bub( here ) + tripoint_rel_ms::east );
        here.invalidate_visibility_cache();
        frame = fp3d_snapshot::capture_camera_reusing( you, here, &frame, 0, 0, false );
        CHECK( frame.origin == you.pos_abs() );
        CHECK_FALSE( frame.landscape.empty() );
    }
    SECTION( "The only exterior on the upper storey is open air" ) {
        const auto upstairs = you.pos_bub( here ) + tripoint_rel_ms::above;
        REQUIRE( here.ter_set( upstairs, ter_str_id( "t_floor" ) ) );
        you.setpos( here, upstairs );
        fp3d_snapshot::prepare_view( you, here );
        REQUIRE_FALSE( here.is_outside( upstairs ) );
        frame = fp3d_snapshot::capture_camera_reusing( you, here, &frame, 0, 0, false );
        CHECK( frame.sky.visible );
        CHECK_FALSE( frame.landscape.empty() );
    }
    SECTION( "Night lighting does not remove the 3D terrain" ) {
        calendar::turn = calendar::turn_zero;
        on_out_of_scope day( []() { set_time_to_day(); } );
        fp3d_snapshot::prepare_view( you, here );
        frame = fp3d_snapshot::capture_camera_reusing( you, here, &frame, 0, 0, false );
        REQUIRE( frame.sky.daylight < .25f );
        CHECK( frame.landscape.size() == count );
    }
    SECTION( "No terrain is restored for a blind player or underground" ) {
        frame.player_blind = true;
        CHECK_FALSE( fp3d_snapshot::ensure_legacy_landscape( frame ) );
        frame.player_blind = false;
        frame.origin.z() = -1;
        CHECK_FALSE( fp3d_snapshot::ensure_legacy_landscape( frame ) );
        CHECK( frame.landscape.empty() );
    }
}

TEST_CASE( "fp3d_horizons_numeric_settings_accept_menu_values", "[fp3d][horizons]" )
{
    const auto name = GENERATE( "FP3D_HORIZONS_DISTANCE", "FP3D_HORIZONS_QUALITY",
                                "FP3D_HORIZONS_LOAD" );
    CAPTURE( name );
    auto option = get_options().get_option( name );
    REQUIRE( option.getType() == "int_map" );
    const bool distance = option.getName() == "FP3D_HORIZONS_DISTANCE";
    const int selected = distance ? 2048 : 3;
    option.setValue( selected );
    CHECK( option.getValue() == std::to_string( selected ) );
    option.setValue( distance ? 1536 : 4 );
    CHECK( option.getValue() == option.getDefaultValue() );
    option.setValue( std::to_string( selected ) );
    CHECK( option.getValue() == std::to_string( selected ) );
    option.setValue( distance ? "1536" : "4" );
    CHECK( option.getValue() == option.getDefaultValue() );
}

TEST_CASE( "fp3d_horizons_stationary_publication_and_teleport", "[fp3d][horizons]" )
{
    prepare_scene();
    fp3d_horizons::manager manager;
    // Keep exactly one region in range, including on the negative side.
    constexpr int side = SEEX * 8;
    const auto update = [&]( int x, float yaw ) {
        return manager.update( tripoint_abs_ms( x, 0, 0 ), std::nullopt, side / 2, side / 2,
                               yaw, 1.6f, 960, 1, 2, 3, true, true, false );
    };
    for( int x : { 0, -side * 2 } ) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 5 );
        while( manager.visible().empty() && std::chrono::steady_clock::now() < deadline ) {
            update( x, 0.f );
            std::this_thread::yield();
        }
        REQUIRE( manager.visible().size() == 1 );
        const auto &region = *manager.visible().front().data;
        CHECK( region.position == tripoint_abs_ms( x, 0, 0 ) );
        CHECK( region.bytes >= sizeof( region ) );
        std::vector<std::string> ids;
        std::vector<size_t> expected;
        for( size_t i = 0; i < region.patches.size(); ++i ) {
            const auto &part = region.patches[i];
            const size_t before = ids.size();
            for( const auto *id : { &part.material, &part.roof } ) {
                if( !id->empty() && std::find( ids.begin(), ids.end(), *id ) == ids.end() ) {
                    ids.push_back( *id );
                }
            }
            if( ids.size() != before ) {
                expected.push_back( i );
            }
        }
        CHECK( region.material_patches == expected );
        CHECK_FALSE( update( x, 90.f ) );
        REQUIRE( manager.visible().size() == 1 );
        CHECK( manager.visible().front().data.get() == &region );
        if( x == 0 ) {
            CHECK( update( -side * 2, 90.f ) );
            CHECK( manager.visible().empty() );
        }
    }
    manager.clear();
    CHECK( manager.visible().empty() );
}

TEST_CASE( "fp3d_horizons_ring_search_matches_row_order", "[fp3d][horizons]" )
{
    constexpr int side = 96;
    for( int distance : { 256, 1024, 4096 } ) {
        for( int start : { 0, 1, 4, 16, 48 } ) {
            for( float east : { -192.f, -96.125f, 0.f, 47.f, 95.875f } ) {
                const float south = -east;
                const auto cell = []( float pos ) {
                    return static_cast<int>( std::floor( pos / side ) );
                };
                const int left = cell( east - distance );
                const int top = cell( south - distance );
                const int right = cell( std::ceil( east ) + distance );
                const int bottom = cell( std::ceil( south ) + distance );
                int visits = 0;
                const auto score = [&]( int x, int y ) -> std::optional<float> {
                    ++visits;
                    const float dx = ( x + .5f ) * side - east;
                    const float dy = ( y + .5f ) * side - south;
                    const float d = std::hypot( std::max( 0.f, std::abs( dx ) - side * .5f ),
                                                std::max( 0.f, std::abs( dy ) - side * .5f ) );
                    if( d > distance || d < start * side ) {
                        return std::nullopt;
                    }
                    return d - .2f * dy;
                };
                std::optional<std::pair<int, int>> expected;
                float best = 0;
                for( int y = top; y <= bottom; ++y ) {
                    for( int x = left; x <= right; ++x ) {
                        const auto value = score( x, y );
                        if( value && ( !expected || *value < best ) ) {
                            best = *value;
                            expected.emplace( x, y );
                        }
                    }
                }
                const int full = visits;
                visits = 0;
                const auto actual = fp3d_horizons::closest_request( cell( east ), cell( south ), side,
                                    left, top, right, bottom, score );
                CHECK( actual == expected );
                CHECK( visits <= full );
                if( start == 0 ) {
                    CHECK( visits <= 9 );
                }
            }
        }
    }
}

TEST_CASE( "fp3d_horizons_lod_replaces_overlapping_footprints_together", "[fp3d][horizons]" )
{
    using namespace fp3d_horizons;
    constexpr int omt_side = SEEX * 2;
    constexpr int side = omt_side * 4;
    const tripoint_abs_ms base( -side, -side, 0 );
    const patch house{ base, omt_side + 1, 2, surface::building, source::saved, "t_wall_wood", {} };
    const patch shed{ base + tripoint_rel_ms( 3 * omt_side, 3 * omt_side, 0 ),
                      4, 4, surface::building, source::saved, "t_wall_wood", {} };
    const patch river{ base + tripoint_rel_ms( 0, omt_side, 0 ),
                       side, omt_side, surface::water_deep, source::overmap, "t_water_dp", {} };
    auto previous = std::make_shared<region>();
    previous->position = base;
    previous->side = side;
    previous->lod = 2;
    previous->version = 7;
    previous->patches = { house, shed, river };
    auto next = std::make_shared<region>( *previous );
    next->lod = 3;
    auto west_house = house;
    west_house.width = omt_side;
    auto east_house = house;
    east_house.position = base + tripoint_rel_ms( omt_side, 0, 0 );
    east_house.width = 1;
    next->patches = { west_house, east_house, shed, river };

    visible_region visible{ next, plan_lod_transition( previous, *next ) };
    REQUIRE( visible.previous() == previous.get() );
    for( unsigned step = 0; step <= 4; ++step ) {
        visible.step = step;
        CHECK( visible.includes( house, true ) != visible.includes( west_house, false ) );
        CHECK( visible.includes( west_house, false ) == visible.includes( east_house, false ) );
        CHECK( visible.includes( shed, true ) != visible.includes( shed, false ) );
        CHECK( visible.includes( river, false ) );
        CHECK_FALSE( visible.includes( river, true ) );
    }
    visible.step = 1;
    CHECK( visible.includes( west_house, false ) );
    CHECK( visible.includes( shed, true ) );
    auto changed = *next;
    ++changed.version;
    CHECK_FALSE( plan_lod_transition( previous, changed ) );
    auto neighboring = *next;
    neighboring.position = next->position + tripoint_rel_ms( side, 0, 0 );
    CHECK_FALSE( plan_lod_transition( previous, neighboring ) );
}

TEST_CASE( "fp3d_horizons_mapgen_literal_preview_is_read_only", "[fp3d][horizons]" )
{
    const auto &terrain = oter_id( "field" ).obj();
    mapgen_function_json literal( json_loader::from_string( R"({
        "fill_ter": "t_grass",
        "place_terrain": [{"x": 2, "y": 1, "ter": "t_brick_wall"}]
    })" ).get_object(), dbl_or_var( 1000 ), "Horizons literal terrain fixture", point_rel_omt::zero,
    point_rel_omt( 1, 1 ) );
    mapgen_function_json variable( json_loader::from_string( R"({
        "fill_ter": "t_grass",
        "place_terrain": [{"x": [1, 2], "y": 1, "ter": "t_brick_wall"}]
    })" ).get_object(), dbl_or_var( 1000 ), "Horizons variable terrain fixture", point_rel_omt::zero,
    point_rel_omt( 1, 1 ) );
    literal.setup();
    variable.setup();
    const auto rng_before = rng_get_engine();
    const auto turn_before = calendar::turn;
    const auto layout = literal.preview_terrain( terrain );
    REQUIRE( layout.size() == SEEX * 2 * SEEY * 2 );
    CHECK( layout.front() == ter_id( "t_grass" ) );
    CHECK( layout[SEEX * 2 + 2] == ter_id( "t_brick_wall" ) );
    CHECK( variable.preview_terrain( terrain ).empty() );
    CHECK( rng_get_engine() == rng_before );
    CHECK( calendar::turn == turn_before );
}

TEST_CASE( "fp3d_horizons_clips_at_world_terrain_bounds", "[fp3d][horizons]" )
{
    using rect = half_open_rectangle<point_abs_ms>;
    const fp3d_horizons::patch road{ tripoint_abs_ms( -5, -4, 0 ), 10, 8,
                                   fp3d_horizons::surface::ground, fp3d_horizons::source::saved,
                                   "t_pavement", {} };
    const rect near( point_abs_ms( -2, -1 ), point_abs_ms( 2, 2 ) );
    const auto pieces = fp3d_horizons::clip_to_distant_terrain( road, near );
    for( int y = -4; y < 4; ++y ) {
        for( int x = -5; x < 5; ++x ) {
            const point_abs_ms p( x, y );
            CAPTURE( p );
            const auto count = std::count_if( pieces.begin(), pieces.end(), [&]( const rect &piece ) {
                return piece.contains( p );
            } );
            CHECK( count == ( near.contains( p ) ? 0 : 1 ) );
        }
    }
    const rect touching( point_abs_ms( 5, -4 ), point_abs_ms( 9, 4 ) );
    const auto untouched = fp3d_horizons::clip_to_distant_terrain( road, touching );
    CHECK( untouched.front().p_min == road.position.xy() );
    CHECK( untouched.front().p_max == point_abs_ms( 5, 4 ) );
}

TEST_CASE( "fp3d_horizons_exposes_only_the_departing_submaps", "[fp3d][horizons]" )
{
    using rect = half_open_rectangle<point_abs_ms>;
    const fp3d_horizons::patch previous{ tripoint_abs_ms( -SEEX, -SEEY, 0 ), 3 * SEEX, 3 * SEEY,
                                        fp3d_horizons::surface::ground, fp3d_horizons::source::loaded,
                                        "t_pavement", {} };
    const rect current( point_abs_ms( 0, 0 ), point_abs_ms( 3 * SEEX, 3 * SEEY ) );
    const auto exposed = fp3d_horizons::clip_to_distant_terrain( previous, current );
    for( int y = -SEEY; y < 3 * SEEY; ++y ) {
        for( int x = -SEEX; x < 3 * SEEX; ++x ) {
            const point_abs_ms p( x, y );
            CAPTURE( p );
            const auto count = std::count_if( exposed.begin(), exposed.end(), [&]( const rect &piece ) {
                return piece.contains( p );
            } );
            CHECK( count == ( x < 2 * SEEX && y < 2 * SEEY && ( x < 0 || y < 0 ) ? 1 : 0 ) );
        }
    }
}

TEST_CASE( "fp3d_horizons_road_tiles_have_exclusive_surface_coverage", "[fp3d][horizons]" )
{
    const int half_width = GENERATE( 1, 3, 5 );
    for( unsigned connections = 0; connections < 16; ++connections ) {
        CAPTURE( half_width, connections );
        const auto pieces = fp3d_horizons::road_partition( half_width, connections );
        std::array<unsigned char, SEEX * 2 * SEEY * 2> coverage{};
        for( const auto &piece : pieces ) {
            for( int y = piece.begin.y; y < piece.end.y; ++y ) {
                for( int x = piece.begin.x; x < piece.end.x; ++x ) {
                    ++coverage[y * SEEX * 2 + x];
                }
            }
        }
        CHECK( std::all_of( coverage.begin(), coverage.end(), []( auto count ) {
            return count == 1;
        } ) );
        CHECK( pieces[4].paved );
        CHECK( pieces[1].paved == ( ( connections & 1u ) != 0 ) );
        CHECK( pieces[5].paved == ( ( connections & 2u ) != 0 ) );
        CHECK( pieces[7].paved == ( ( connections & 4u ) != 0 ) );
        CHECK( pieces[3].paved == ( ( connections & 8u ) != 0 ) );
    }
}

TEST_CASE( "fp3d_horizons_canopy_sampling_stays_on_the_world_grid", "[fp3d][horizons]" )
{
    using fp3d_horizons::first_canopy_coordinate;
    CHECK( first_canopy_coordinate( -9 ) == -5 );
    CHECK( first_canopy_coordinate( -5 ) == -5 );
    CHECK( first_canopy_coordinate( -4 ) == 3 );
    CHECK( first_canopy_coordinate( 0 ) == 3 );
    CHECK( first_canopy_coordinate( 4 ) == 11 );
    CHECK( first_canopy_coordinate( 11696 ) == 11699 );
    CHECK( first_canopy_coordinate( 11697 ) == 11699 );
}

TEST_CASE( "fp3d_iris_photon_dh_preserves_fractional_vertices", "[fp3d][iris][horizons]" )
{
    std::string source = R"glsl(void main() {
        vec3 camera_offset = fract(cameraPosition);
        vec3 pos = gl_Vertex.xyz;
        pos = floor(pos + camera_offset + 0.5) - camera_offset;
        pos = transform(gl_ModelViewMatrix, pos);
        scene_pos = transform(gbufferModelViewInverse, pos);
        vec4 clip_pos = dhProjection * vec4(pos, 1.0);
    })glsl";
    auto ordinary = source;
    ordinary.replace( ordinary.find( "dhProjection" ), std::string_view( "dhProjection" ).size(),
                      "gbufferProjection" );
    const auto ordinary_original = ordinary;
    CHECK_FALSE( fp3d_iris::preserve_native_dh_vertex_positions( ordinary ) );
    CHECK( ordinary == ordinary_original );
    CHECK( fp3d_iris::preserve_native_dh_vertex_positions( source ) );
    CHECK( source.find( "floor(pos" ) == std::string::npos );
    CHECK( source.find( "transform(gl_ModelViewMatrix, pos)" ) != std::string::npos );
    CHECK( source.find( "dhProjection * vec4(pos, 1.0)" ) != std::string::npos );
    CHECK_FALSE( fp3d_iris::preserve_native_dh_vertex_positions( source ) );
}

TEST_CASE( "fp3d_iris_photon_levels_water_vertices_at_the_dh_boundary", "[fp3d][iris][horizons]" )
{
    std::string source = R"glsl(#ifdef WATER_DISPLACEMENT
float get_water_displacement(vec3 world_pos, float skylight) {
    float wave = skylight;
#ifdef LOD_MOD_ACTIVE
    float fade = cubic_length(world_pos.xz - cameraPosition.xz) / far;
    wave *= exp2(-8.0 * cube(fade));
#endif
    return wave;
}
#endif)glsl";
    CHECK( fp3d_iris::align_native_dh_water_edges( source ) );
    CHECK( source.find( "uniform vec4 cata_iris_near_water_bounds;" ) <
           source.find( "float get_water_displacement" ) );
    CHECK( source.find( "cubic_length" ) == std::string::npos );
    CHECK( source.find( "smoothstep(0.0, 8.0, min(edge_distance.x, edge_distance.y))" ) != std::string::npos );
    CHECK( source.find( "return wave;" ) != std::string::npos );
    CHECK_FALSE( fp3d_iris::align_native_dh_water_edges( source ) );
}

TEST_CASE( "fp3d_iris_dh_inventory_obeys_program_conditions", "[fp3d][iris][horizons]" )
{
    fp3d_iris::pack_source pack;
    pack.program_directory = "world0";
    pack.programs = { "world0/dh_terrain", "world0/dh_water", "world0/dh_shadow" };
    using stage = fp3d_iris::shader_stage;
    for( const auto &path : pack.programs ) {
        pack.inventory.programs[path] = { { stage::vertex, path + ".vsh" }, { stage::fragment, path + ".fsh" } };
    }
    pack.text.files["shaders.properties"] =
        "#ifdef DISTANT_HORIZONS\nprogram.world0/dh_shadow.enabled=false\n#endif\n";
    const auto detected = fp3d_iris::inspect_distant_horizons( pack, {} );
    CHECK( detected.terrain );
    CHECK( detected.water );
    CHECK_FALSE( detected.shadow );
    CHECK( detected.macro );
    CHECK_FALSE( detected.invalid );
    pack.inventory.programs["world0/dh_water"].erase( stage::fragment );
    const auto partial = fp3d_iris::inspect_distant_horizons( pack, {} );
    CHECK( partial.terrain );
    CHECK_FALSE( partial.water );
    CHECK( partial.invalid );
}

TEST_CASE( "fp3d_iris_biome_landscape_and_stable_climate", "[fp3d][iris]" )
{
    using landscape = fp3d_snapshot::landscape_climate;
    const auto mapped = []( landscape land, float temperature, float humidity ) {
        return fp3d_iris::map_scene_biome( { land, temperature, humidity } );
    };
    const auto constant = []( const char *name ) {
        return fp3d_iris::biome_constant( name ).value_or( -999 );
    };
    const auto scrub = mapped( landscape::brushland, 22.f, 42.f );
    CHECK( scrub.id == constant( "BIOME_SAVANNA" ) );
    CHECK( scrub.category == constant( "CAT_SAVANNA" ) );
    CHECK( scrub.precipitation == constant( "PPT_RAIN" ) );
    CHECK( mapped( landscape::brushland, 22.f, 25.f ).id == constant( "BIOME_DESERT" ) );
    CHECK( mapped( landscape::brushland, 22.f, 56.f ).id == constant( "BIOME_PLAINS" ) );
    CHECK( mapped( landscape::plains, 22.f, 42.f ).id == constant( "BIOME_PLAINS" ) );
    CHECK( mapped( landscape::beach, -3.f, 80.f ).id == constant( "BIOME_SNOWY_BEACH" ) );
    CHECK( mapped( landscape::wetland, 22.f, 80.f ).id == constant( "BIOME_SWAMP" ) );
    CHECK( mapped( landscape::coastal_wetland, 22.f, 80.f ).id ==
           constant( "BIOME_MANGROVE_SWAMP" ) );
    const auto invalid = mapped( landscape::brushland, std::numeric_limits<float>::quiet_NaN(),
                                 std::numeric_limits<float>::infinity() );
    CHECK( invalid.id == constant( "BIOME_PLAINS" ) );
    CHECK( std::isfinite( invalid.temperature ) );
    CHECK( std::isfinite( invalid.rainfall ) );
}

TEST_CASE( "fp3d_iris_portable_pack_prefers_explicit_cdda_overworld", "[fp3d][iris]" )
{
    fp3d_iris::pack_properties properties;
    properties.dimensions = {
        { "other", { "minecraft:the_end" } },
        { "fallback", { "*" } },
        { "shared", { "minecraft:overworld" } },
        { "modern", { "cdda:overworld" } }
    };
    std::string error;
    CHECK( fp3d_iris::resolve_pack_dimension( properties, error ) == "modern" );
    CHECK( error.empty() );
    properties.dimensions["duplicate"] = { "cdda:overworld" };
    CHECK( fp3d_iris::resolve_pack_dimension( properties, error ).empty() );
    CHECK( error.find( "Conflicting Iris dimension mapping" ) != std::string::npos );
    error.clear();
    properties.dimensions.erase( "duplicate" );
    properties.dimensions.erase( "modern" );
    CHECK( fp3d_iris::resolve_pack_dimension( properties, error ) == "shared" );
    properties.dimensions.erase( "shared" );
    CHECK( fp3d_iris::resolve_pack_dimension( properties, error ) == "fallback" );
    properties.dimensions.erase( "fallback" );
    CHECK( fp3d_iris::resolve_pack_dimension( properties, error ).empty() );
    CHECK( error.empty() );
}

TEST_CASE( "fp3d_iris_graphics_stage_capability_diagnostic", "[fp3d][iris]" )
{
    using fp3d_iris::shader_stage;
    fp3d_iris::pack_source pack;
    pack.programs = { "gbuffers_terrain", "shadow", "dh_terrain" };
    for( const auto &program : pack.programs ) {
        pack.inventory.programs[program] = {
            { shader_stage::vertex, program + ".vsh" },
            { shader_stage::fragment, program + ".fsh" }
        };
    }
    pack.inventory.programs["gbuffers_terrain"][shader_stage::geometry] = "gbuffers_terrain.gsh";
    pack.inventory.programs["shadow"][shader_stage::tess_control] = "shadow.tcs";
    const auto plan = fp3d_iris::prepare_pack_compilation( pack, {} );
    REQUIRE( plan.error.empty() );
    REQUIRE( plan.programs.size() == 3 );
    CHECK( plan.programs[0].error.find( "geometry shader stage" ) != std::string::npos );
    CHECK( plan.programs[1].error.find( "tessellation shader stages" ) != std::string::npos );
    CHECK( plan.programs[2].error.empty() );
    CHECK( fp3d_iris::inspect_distant_horizons( pack, {} ).terrain );
}

TEST_CASE( "fp3d_snapshot_includes_native_visible_distance_beyond_old_2d_preview",
           "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto ground = you.pos_bub( here ) + tripoint_rel_ms( 0, -40, 0 );
    const auto target = you.pos_bub( here ) + tripoint_rel_ms( 30, 0, 0 );
    monster &zombie = spawn_test_monster( "mon_zombie", target, false );
    refresh_vision( here, you.posz() );
    REQUIRE( you.sees( here, zombie ) );
    const auto position = you.pos_abs();
    const auto turn = calendar::turn;
    const int moves = you.get_moves();
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto *distant = find_cell( scene, here.get_abs( ground ) );
    REQUIRE( distant );
    CHECK( distant->known == fp3d_snapshot::knowledge::visible );
    CHECK( distant->terrain == here.ter( ground ).id().str() );
    CHECK( scene.cells.size() > 25 * 25 );
    CHECK( std::any_of( scene.sprites.begin(), scene.sprites.end(), [&]( const auto & image ) {
        return image.position == zombie.pos_abs() && image.id == "mon_zombie";
    } ) );
    CHECK( you.pos_abs() == position );
    CHECK( calendar::turn == turn );
    CHECK( you.get_moves() == moves );
}
TEST_CASE( "fp3d_low_plants_use_visible_or_remembered_appearance", "[fp3d][vision][plants]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here );
    const auto grass = p + tripoint_rel_ms( 0, -2, 0 );
    const auto shrub = p + tripoint_rel_ms( 2, 0, 0 );
    const auto flower = p + tripoint_rel_ms( -2, 0, 0 );
    const auto tree = p + tripoint_rel_ms( 0, 2, 0 );
    const auto sapling = p + tripoint_rel_ms( -2, -2, 0 );
    const auto short_grass = p + tripoint_rel_ms( 2, -2, 0 );
    const auto dead_grass = p + tripoint_rel_ms( 2, 2, 0 );
    here.ter_set( short_grass, ter_str_id( "t_grass" ) );
    here.ter_set( dead_grass, ter_str_id( "t_grass_dead" ) );
    REQUIRE( here.ter_set( grass, ter_str_id( "t_grass_long" ) ) );
    REQUIRE( here.ter_set( shrub, ter_str_id( "t_shrub" ) ) );
    here.furn_set( flower, furn_str_id( "f_dandelion" ) );
    REQUIRE( here.ter_set( tree, ter_str_id( "t_tree" ) ) );
    REQUIRE( here.ter_set( sapling, ter_str_id( "t_tree_young" ) ) );
    refresh_vision( here, p.z() );
    const auto position = you.pos_abs();
    const auto turn = calendar::turn;
    const int moves = you.get_moves();
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto *g = find_cell( scene, here.get_abs( grass ) );
    const auto *s = find_cell( scene, here.get_abs( shrub ) );
    const auto *f = find_cell( scene, here.get_abs( flower ) );
    const auto *t = find_cell( scene, here.get_abs( tree ) );
    const auto *short_tile = find_cell( scene, here.get_abs( short_grass ) );
    const auto *dead_tile = find_cell( scene, here.get_abs( dead_grass ) );
    REQUIRE( short_tile );
    REQUIRE( dead_tile );
    CHECK( short_tile->vegetation.empty() );
    CHECK( dead_tile->vegetation.empty() );
    CHECK( short_tile->vegetation_height == 0 );
    REQUIRE( g );
    REQUIRE( s );
    REQUIRE( f );
    REQUIRE( t );
    const auto *young = find_cell( scene, here.get_abs( sapling ) );
    REQUIRE( young );
    CHECK( young->vegetation == "t_tree_young" );
    CHECK( young->vegetation_height < t->vegetation_height );
    CHECK( young->vegetation_height > s->vegetation_height );
    CHECK( g->vegetation == "t_grass_long" );
    CHECK( s->vegetation == "t_shrub" );
    CHECK( s->vegetation_height == Approx( 1.2f ) );
    CHECK( f->vegetation == "f_dandelion" );
    CHECK( t->vegetation == "t_tree" );
    CHECK( t->kind == fp3d_snapshot::terrain_kind::floor );
    CHECK( t->vegetation_height > s->vegetation_height );
    CHECK( g->vegetation_height == Approx( s->vegetation_height ) );
    CHECK( you.pos_abs() == position );
    CHECK( calendar::turn == turn );
    CHECK( you.get_moves() == moves );
    you.memorize_terrain( here.get_abs( shrub ), "t_shrub", 0, 0 );
    you.memorize_terrain( here.get_abs( flower ), "t_floor", 0, 0 );
    // New live furniture must not leak through a stale visibility cache.
    here.furn_set( flower, furn_str_id( "f_flower_tulip" ) );
    here.invalidate_visibility_cache();
    const auto hidden = fp3d_snapshot::capture( you, here );
    const auto *remembered = find_cell( hidden, here.get_abs( shrub ) );
    REQUIRE( remembered );
    CHECK( remembered->known == fp3d_snapshot::knowledge::remembered );
    CHECK( remembered->vegetation == "t_shrub" );
    const auto *hidden_flower = find_cell( hidden, here.get_abs( flower ) );
    REQUIRE( hidden_flower );
    CHECK( hidden_flower->vegetation.empty() );
}
TEST_CASE( "fp3d_held_item_follows_equipment_without_advancing_simulation", "[fp3d][held_item]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    you.remove_weapon();
    CHECK_FALSE( fp3d_snapshot::capture( you, here ).held_item );
    item knife( itype_id( "knife_combat" ) );
    REQUIRE( you.wield( knife ) );
    const auto position = you.pos_abs();
    const auto turn = calendar::turn;
    const int moves = you.get_moves();
    const int stamina = you.get_stamina();
    const auto rng_before = rng_get_engine();
    const auto first = fp3d_snapshot::capture( you, here );
    REQUIRE( first.held_item );
    CHECK( first.held_item->id == "knife_combat" );
    CHECK( first.held_item->kind == fp3d_snapshot::sprite_kind::held_item );
    CHECK( you.pos_abs() == position );
    CHECK( calendar::turn == turn );
    CHECK( you.get_moves() == moves );
    CHECK( you.get_stamina() == stamina );
    CHECK( rng_get_engine() == rng_before );
    CHECK( you.get_wielded_item()->typeId() == itype_id( "knife_combat" ) );
    you.remove_weapon();
    CHECK_FALSE( fp3d_snapshot::capture( you, here ).held_item );
    // The previous snapshot retains owned appearance after the item is removed.
    CHECK( first.held_item->id == "knife_combat" );
    item hammer( itype_id( "hammer" ) );
    REQUIRE( you.wield( hammer ) );
    const auto second = fp3d_snapshot::capture( you, here );
    REQUIRE( second.held_item );
    CHECK( second.held_item->id == "hammer" );
    CHECK( first.held_item->id == "knife_combat" );
    here.invalidate_visibility_cache();
    CHECK( fp3d_snapshot::capture( you, here ).held_item.has_value() );
    you.add_effect( efftype_id( "blind" ), 1_minutes );
    CHECK_FALSE( fp3d_snapshot::capture( you, here ).held_item );
    you.remove_effect( efftype_id( "blind" ) );
    REQUIRE_FALSE( you.is_blind() );
    CHECK( fp3d_snapshot::capture( you, here ).held_item.has_value() );
}
TEST_CASE( "fp3d_view_requires_neither_2d_exploration_nor_2d_visibility_mask", "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto target = you.pos_bub( here ) + tripoint_rel_ms( 25, 0, 0 );
    const auto absolute = here.get_abs( target );
    you.memorize_terrain( absolute, "", 0, 0 );
    here.invalidate_map_cache( you.posz() );
    here.invalidate_visibility_cache();
    const auto position = you.pos_abs();
    const auto turn = calendar::turn;
    const int moves = you.get_moves();
    const auto rng_before = rng_get_engine();
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE( you.sees( here, target ) );
    REQUIRE( you.get_memorized_tile( absolute ).get_ter_id().empty() );
    // Simulate a hidden/undrawn 2D cell without changing the native LOS/light.
    here.access_cache( target.z() ).visibility_cache[target.x()][target.y()] = lit_level::DARK;
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto *tile = find_cell( scene, absolute );
    REQUIRE( tile );
    CHECK( tile->known == fp3d_snapshot::knowledge::visible );
    CHECK( tile->terrain == here.ter( target ).id().str() );
    CHECK( you.get_memorized_tile( absolute ).get_ter_id().empty() );
    CHECK( you.pos_abs() == position );
    CHECK( calendar::turn == turn );
    CHECK( you.get_moves() == moves );
    CHECK( rng_get_engine() == rng_before );
    set_time( calendar::turn_zero + 1_hours );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE_FALSE( you.sees( here, target ) );
    const auto night_scene = fp3d_snapshot::capture( you, here );
    const auto *night_tile = find_cell( night_scene, absolute );
    REQUIRE( night_tile );
    CHECK( night_tile->known == fp3d_snapshot::knowledge::visible );
    CHECK_FALSE( night_tile->exterior_only );
    CHECK_FALSE( you.sees( here, target ) );
}

TEST_CASE( "fp3d_dark_contents_use_los_without_changing_native_perception", "[fp3d][vision]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    const auto target = player + tripoint_rel_ms( 15, 0, 0 );
    monster &zombie = spawn_test_monster( "mon_zombie", target, false );
    here.furn_set( target, furn_str_id( "f_table" ) );
    here.add_item_or_charges( target, item( itype_id( "rock" ) ) );
    set_time( calendar::turn_zero + 1_hours );
    refresh_vision( here, player.z() );
    REQUIRE_FALSE( you.sees( here, target ) );
    REQUIRE_FALSE( you.sees( here, zombie ) );
    const auto position = here.get_abs( target );
    const auto has = [&]( const fp3d_snapshot::scene_snapshot & scene, const std::string & id ) {
        return std::any_of( scene.sprites.begin(), scene.sprites.end(), [&]( const auto & image ) {
            return image.position == position && image.id == id;
        } );
    };
    const auto rng = rng_get_engine();
    const auto time = calendar::turn;
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto *tile = find_cell( scene, position );
    REQUIRE( tile );
    CHECK( tile->furniture.has_value() );
    CHECK_FALSE( tile->exterior_only );
    CHECK( has( scene, "rock" ) );
    CHECK( has( scene, "mon_zombie" ) );
    const auto overhead = fp3d_snapshot::capture_camera_reusing( you, here, nullptr, 10, 2, true );
    CHECK( has( overhead, "mon_zombie" ) );
    CHECK_FALSE( has( overhead, "rock" ) );
    CHECK_FALSE( you.sees( here, target ) );
    CHECK_FALSE( you.sees( here, zombie ) );
    CHECK( rng_get_engine() == rng );
    CHECK( calendar::turn == time );

    zombie.add_effect( efftype_id( "invisibility" ), 1_hours );
    CHECK_FALSE( has( fp3d_snapshot::capture( you, here ), "mon_zombie" ) );
    CHECK_FALSE( has( fp3d_snapshot::capture_camera_reusing( you, here, nullptr, 10, 2, true ),
                     "mon_zombie" ) );
    zombie.remove_effect( efftype_id( "invisibility" ) );

    for( int dy = -20; dy <= 20; ++dy ) {
        here.ter_set( player + tripoint_rel_ms( 7, dy, 0 ), ter_str_id( "t_wall" ) );
    }
    refresh_vision( here, player.z() );
    const auto blocked = fp3d_snapshot::capture( you, here );
    CHECK_FALSE( has( blocked, "rock" ) );
    CHECK_FALSE( has( blocked, "mon_zombie" ) );
    CHECK_FALSE( has( fp3d_snapshot::capture_camera_reusing( you, here, nullptr, 10, 2, true ),
                     "mon_zombie" ) );
    const auto *hidden = find_cell( blocked, position );
    CHECK( ( hidden == nullptr || !hidden->furniture.has_value() ) );
}

TEST_CASE( "fp3d_radio_tower_upper_walkway_is_metal_from_ground",
           "[fp3d][multilevel][radio_tower]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    REQUIRE( here.supports_zlevels() );
    const auto ground = you.pos_bub( here );
    const auto metal = ground + tripoint_rel_ms( 4, 0, 1 );
    const auto frame = ground + tripoint_rel_ms( 6, 0, 1 );
    const auto rail = ground + tripoint_rel_ms( 6, 1, 1 );
    // A connected 3x3 exterior deck: the middle metal panel has no
    // adjacent open-air cells, but the paved surface directly beneath it
    // is visible from the ground. It must not turn into neutral t_floor.
    for( int dx = 3; dx <= 5; ++dx ) {
        for( int dy = -1; dy <= 1; ++dy ) {
            REQUIRE( here.ter_set( ground + tripoint_rel_ms( dx, dy, 1 ),
                                   ter_str_id( "t_metal_floor_no_roof" ) ) );
        }
    }
    // Native military radio towers use an open steel frame surrounded by
    // elevated metal flooring, not an ordinary wooden upper-storey ceiling.
    REQUIRE( here.ter_set( frame, ter_str_id( "t_radio_tower" ) ) );
    REQUIRE( here.ter_set( rail, ter_str_id( "t_railing" ) ) );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    const auto scene = fp3d_snapshot::capture( you, here );
    CHECK( scene.max_z >= 1 );
    const auto *walkway = find_cell( scene, here.get_abs( metal ) );
    REQUIRE( walkway );
    CHECK( walkway->terrain == "t_metal_floor_no_roof" );
    CHECK( walkway->floor_present );
    // Open tower decks have no invented ceiling above an actual sky cell.
    CHECK_FALSE( walkway->ceiling_present );
    // From ground level, a missing upper LOS endpoint must not replace the
    // real metal deck underside with the generic wooden t_floor texture.
    const auto *under = find_cell( scene,
                                  here.get_abs( ground + tripoint_rel_ms( 4, 0, 0 ) ) );
    REQUIRE( under );
    CHECK( under->ceiling_present );
    CHECK( under->ceiling_surface == "t_metal_floor_no_roof" );
    const auto *steel = find_cell( scene, here.get_abs( frame ) );
    REQUIRE( steel );
    CHECK( steel->terrain == "t_radio_tower" );
    // Steel-frame terrain must NEVER manufacture an opaque ceiling in
    // the open space underneath it merely because native has_floor()
    // considers the impassable lattice a supporting tile.
    const auto *under_steel = find_cell( scene,
                                        here.get_abs( frame + tripoint_rel_ms::below ) );
    if( under_steel ) {
        CHECK_FALSE( under_steel->ceiling_present );
        CHECK( under_steel->ceiling_surface.empty() );
    }
    const auto *guardrail = find_cell( scene, here.get_abs( rail ) );
    REQUIRE( guardrail );
    CHECK( guardrail->kind == fp3d_snapshot::terrain_kind::fence );
    // The tower's metal railing base must have the same appearance even if
    // its neighbouring metal panels are excluded from the 3D render cache.
    // The material decision is taken from the native map during capture.
    CHECK( guardrail->metal_deck_railing );
    const auto *under_rail = find_cell( scene,
                                       here.get_abs( rail + tripoint_rel_ms::below ) );
    if( under_rail && under_rail->ceiling_present ) {
        CHECK( under_rail->ceiling_surface == "t_metal_floor_no_roof" );
    }
}

TEST_CASE( "fp3d_overhead_fades_the_structure_above_the_current_radio_tower_floor",
           "[fp3d][camera_geometry][overhead][radio_tower]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto ground = you.pos_bub( here );
    const auto first_deck = ground + tripoint_rel_ms::above;
    const auto second_deck = first_deck + tripoint_rel_ms::above;
    for( const auto &p : { first_deck, second_deck } ) {
        REQUIRE( here.ter_set( p, ter_str_id( "t_metal_floor_no_roof" ) ) );
        REQUIRE( here.ter_set( p + tripoint_rel_ms::west, ter_str_id( "t_radio_tower" ) ) );
        REQUIRE( here.ter_set( p + tripoint_rel_ms::east, ter_str_id( "t_railing" ) ) );
        REQUIRE( here.ter_set( p + tripoint_rel_ms::south, ter_str_id( "t_ladder_up_down" ) ) );
    }
    const auto detached = first_deck + tripoint_rel_ms( 3, 0, 0 );
    REQUIRE( here.ter_set( detached, ter_str_id( "t_metal_floor_no_roof" ) ) );
    const auto faded = [&]( const fp3d_snapshot::scene_snapshot &scene, const tripoint_bub_ms &p ) {
        const auto *tile = find_cell( scene, here.get_abs( p ) );
        REQUIRE( tile );
        CHECK( tile->floor_present );
        return tile->open_structure_above;
    };
    auto scene = fp3d_snapshot::capture_camera( you, here, 2, 0, true );
    CHECK_FALSE( faded( scene, ground ) );
    CHECK( faded( scene, first_deck ) );
    CHECK( faded( scene, second_deck ) );
    CHECK( faded( scene, first_deck + tripoint_rel_ms::east ) );
    CHECK( faded( scene, first_deck + tripoint_rel_ms::west ) );
    CHECK( faded( scene, first_deck + tripoint_rel_ms::south ) );
    CHECK_FALSE( faded( scene, detached ) );
    CHECK_FALSE( faded( fp3d_snapshot::capture_camera( you, here, 2, 0 ), first_deck ) );

    scene.render_generation = scene.geometry_generation = 1;
    auto reused = fp3d_snapshot::capture_camera_reusing( you, here, &scene, 2, 0, true );
    CHECK( reused.geometry_generation == 1 );
    CHECK( faded( reused, first_deck ) );

    you.setpos( here, first_deck );
    const auto climbed = fp3d_snapshot::capture_camera_reusing( you, here, &reused, 2, 1, true );
    CHECK_FALSE( faded( climbed, first_deck ) );
    CHECK_FALSE( faded( climbed, first_deck + tripoint_rel_ms::west ) );
    CHECK_FALSE( faded( climbed, first_deck + tripoint_rel_ms::east ) );
    CHECK_FALSE( faded( climbed, first_deck + tripoint_rel_ms::south ) );
    CHECK( faded( climbed, second_deck ) );

    you.setpos( here, detached + tripoint_rel_ms::below );
    const auto left = fp3d_snapshot::capture_camera( you, here, 2, 0, true );
    CHECK_FALSE( faded( left, first_deck ) );
    CHECK_FALSE( faded( left, detached ) );
}

TEST_CASE( "fp3d_overhead_mask_matches_planar_sight_after_movement_and_door_changes",
           "[fp3d][camera_geometry][overhead_bulk_los]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto start = you.pos_bub( here );
    const auto door = start + tripoint_rel_ms( 2, 0, 0 );
    const auto behind = start + tripoint_rel_ms( 3, 0, 0 );
    const auto roof = behind + tripoint_rel_ms::above;
    REQUIRE( here.ter_set( roof, ter_str_id( "t_flat_roof" ) ) );
    const auto compare = [&]( const fp3d_snapshot::scene_snapshot &scene ) {
        const auto player = you.pos_bub( here );
        std::size_t checked = 0;
        std::size_t different = 0;
        for( const auto &tile : scene.cells ) {
            const auto square = here.get_bub( tile.position );
            const tripoint_bub_ms column( square.xy(), player.z() );
            if( here.inbounds( square ) ) {
                ++checked;
                different += ( ( tile.known == fp3d_snapshot::knowledge::visible ) !=
                               ( player == column || here.sees( player, column, -1 ) ) );
            }
        }
        CHECK( checked > 1000 );
        CHECK( different == 0 );
    };
    REQUIRE( here.ter_set( door, ter_str_id( "t_door_c" ) ) );
    fp3d_snapshot::prepare_view( you, here );
    auto closed = fp3d_snapshot::capture_camera( you, here, 1, 0, true );
    compare( closed );
    const auto *behind_closed = find_cell( closed, here.get_abs( behind ) );
    REQUIRE( behind_closed );
    CHECK( behind_closed->known == fp3d_snapshot::knowledge::remembered );
    closed.geometry_generation = 1;

    REQUIRE( here.ter_set( door, ter_str_id( "t_door_o" ) ) );
    you.setpos( here, start + tripoint_rel_ms::east );
    fp3d_snapshot::prepare_view( you, here );
    const auto opened = fp3d_snapshot::capture_camera_reusing( you, here, &closed, 1, 0, true );
    compare( opened );
    const auto *behind_open = find_cell( opened, here.get_abs( behind ) );
    REQUIRE( behind_open );
    CHECK( behind_open->known == fp3d_snapshot::knowledge::visible );
}

TEST_CASE( "fp3d_open_structure_capture_separates_adjacent_rooms_from_canopies",
           "[fp3d][camera_geometry][overhead][open_structure]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    const std::string ground = GENERATE( "t_pavement", "t_concrete", "t_floor" );
    CAPTURE( ground );
    const auto pos = [&]( int x, int y, int z = 0 ) {
        return player + tripoint_rel_ms( x, y, z );
    };
    for( int y = -2; y <= 2; ++y ) {
        for( int x = -3; x <= 5; ++x ) {
            const bool room_wall = x >= 1 && ( x == 1 || x == 5 || std::abs( y ) == 2 );
            const auto id = room_wall ? ( x == 1 && y == 0 ? "t_door_o" : "t_wall" ) :
                            x > 1 ? "t_floor" : ground;
            REQUIRE( here.ter_set( pos( x, y ), ter_str_id( id ) ) );
            REQUIRE( here.ter_set( pos( x, y, 1 ), ter_str_id( "t_flat_roof" ) ) );
        }
    }
    REQUIRE( here.ter_set( pos( -2, -2 ), ter_str_id( "t_column" ) ) );
    REQUIRE( here.ter_set( pos( -1, -2 ), ter_str_id( "t_chainfence" ) ) );
    REQUIRE( here.ter_set( pos( -3, 1 ), ter_str_id( "t_railing" ) ) );
    here.furn_set( pos( -1, 0 ), furn_str_id( "f_table" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto selected = [&]( const fp3d_snapshot::scene_snapshot &scene, int x, int y, int z ) {
        const auto tile = std::find_if( scene.cells.begin(), scene.cells.end(), [&]( const auto &t ) {
            return t.position == here.get_abs( pos( x, y, z ) );
        } );
        REQUIRE( tile != scene.cells.end() );
        return tile->open_structure_above;
    };
    const auto initial = fp3d_snapshot::capture_camera( you, here, 2, 1, true );
    CHECK( selected( initial, 0, 0, 1 ) );
    CHECK( selected( initial, -2, -2, 1 ) );
    CHECK( selected( initial, -1, -2, 1 ) );
    CHECK( selected( initial, -3, 1, 1 ) );
    CHECK_FALSE( selected( initial, 0, 0, 0 ) );
    CHECK_FALSE( selected( initial, 1, 0, 1 ) );
    CHECK_FALSE( selected( initial, 3, 0, 1 ) );
    CHECK_FALSE( selected( fp3d_snapshot::capture_camera( you, here, 2, 1 ), 0, 0, 1 ) );
    you.setpos( here, pos( 3, 0 ) );
    const auto room = fp3d_snapshot::capture_camera( you, here, 2, 1, true );
    CHECK_FALSE( selected( room, 3, 0, 1 ) );
    CHECK_FALSE( selected( room, 0, 0, 1 ) );
    you.setpos( here, pos( -4, 0 ) );
    CHECK_FALSE( selected( fp3d_snapshot::capture_camera( you, here, 2, 1, true ), 0, 0, 1 ) );
    you.setpos( here, pos( 0, 0, 1 ) );
    CHECK_FALSE( selected( fp3d_snapshot::capture_camera( you, here, 2, 1, true ), 0, 0, 1 ) );
}

TEST_CASE( "fp3d_upper_facades_enclose_a_multistorey_building", "[fp3d][multilevel]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    for( int z = 0; z < 4; ++z ) {
        for( int y = -3; y <= 3; ++y ) {
            for( int x = 4; x <= 9; ++x ) {
                const bool wall = x == 4 || x == 9 || std::abs( y ) == 3;
                const bool window = x == 4 && std::abs( y ) == 1;
                here.ter_set( origin + tripoint_rel_ms( x, y, z ),
                              ter_str_id( window ? "t_window" : wall ? "t_wall" : "t_floor" ) );
            }
        }
    }
    for( int y = -3; y <= 3; ++y ) {
        for( int x = 4; x <= 9; ++x ) {
            here.ter_set( origin + tripoint_rel_ms( x, y, 4 ), ter_str_id( "t_flat_roof" ) );
        }
    }
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    const auto scene = fp3d_snapshot::capture( you, here );
    for( int z = 1; z < 4; ++z ) {
        for( int y = -3; y <= 3; ++y ) {
            CAPTURE( z, y );
            const auto *tile = find_cell( scene, here.get_abs( origin + tripoint_rel_ms( 4, y, z ) ) );
            REQUIRE( tile );
            CHECK( tile->kind == ( std::abs( y ) == 1 ? fp3d_snapshot::terrain_kind::window :
                                   fp3d_snapshot::terrain_kind::wall ) );
        }
    }
}

TEST_CASE( "fp3d_balconies_do_not_drop_ray_visible_facade_surfaces", "[fp3d][multilevel]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    for( int z = 0; z <= 4; ++z ) {
        for( int y = -4; y <= 4; ++y ) {
            for( int x = 7; x <= 14; ++x ) {
                const bool wall = x == 10 || x == 14 || std::abs( y ) == 4;
                const char *id = z == 4 ? "t_flat_roof" : x == 7 ? "t_metal_railing" :
                                 wall ? "t_concrete_wall_w" : x < 10 ? "t_thconc_floor" : "t_floor";
                REQUIRE( here.ter_set( origin + tripoint_rel_ms( x, y, z ), ter_str_id( id ) ) );
            }
        }
    }
    fp3d_snapshot::prepare_view( you, here );
    const auto scene = fp3d_snapshot::capture( you, here );
    int ray_visible = 0;
    for( int z = 1; z < 4; ++z ) {
        for( int y = -3; y <= 3; ++y ) {
            const auto p = origin + tripoint_rel_ms( 10, y, z );
            if( here.sees( origin, p, you.unimpaired_range() ) ) {
                ++ray_visible;
                CAPTURE( z, y );
                const auto *wall = find_cell( scene, here.get_abs( p ) );
                REQUIRE( wall );
                CHECK( wall->kind == fp3d_snapshot::terrain_kind::wall );
                CHECK_FALSE( wall->furniture );
            }
        }
    }
    CHECK( ray_visible > 0 );
}

TEST_CASE( "fp3d_unknown_mask_contains_no_terrain_and_preserves_known_openings", "[fp3d][snapshot]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    const auto hidden = origin + tripoint_rel_ms( 6, 0, 0 );
    for( int y = -2; y <= 2; ++y ) {
        for( int x = -2; x <= 2; ++x ) {
            here.ter_set( hidden + tripoint_rel_ms( x, y, 0 ),
                          ter_str_id( std::abs( x ) == 2 || std::abs( y ) == 2 ? "t_wall" : "t_floor" ) );
        }
    }
    you.memorize_terrain( here.get_abs( hidden ), "", 0, 0 );
    const auto opening = origin + tripoint_rel_ms( 0, -2, 0 );
    REQUIRE( here.ter_set( opening, ter_str_id( "t_open_air" ) ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto before = fp3d_snapshot::capture( you, here );
    const auto masked = [&]( const auto &scene, const tripoint_abs_ms &p ) {
        return std::any_of( scene.unknown.begin(), scene.unknown.end(), [&]( const auto &span ) {
            return p.z() == span.position.z() && p.y() == span.position.y() &&
                   p.x() >= span.position.x() && p.x() < span.position.x() + span.width;
        } );
    };
    REQUIRE_FALSE( you.sees( here, hidden ) );
    CHECK( masked( before, here.get_abs( hidden ) ) );
    CHECK_FALSE( masked( before, here.get_abs( origin ) ) );
    CHECK_FALSE( masked( before, here.get_abs( opening ) ) );
    here.ter_set( hidden, ter_str_id( "t_lava" ) );
    here.furn_set( hidden, furn_str_id( "f_bookcase" ) );
    fp3d_snapshot::prepare_view( you, here );
    const auto after = fp3d_snapshot::capture( you, here );
    CHECK( masked( after, here.get_abs( hidden ) ) );
    CHECK_FALSE( find_cell( after, here.get_abs( hidden ) ) );
    REQUIRE( before.unknown.size() == after.unknown.size() );
    for( size_t i = 0; i < before.unknown.size(); ++i ) {
        CHECK( before.unknown[i].position == after.unknown[i].position );
        CHECK( before.unknown[i].width == after.unknown[i].width );
    }
}

TEST_CASE( "fp3d_flora_cards_cover_wildflowers_and_water_plants", "[fp3d][plants]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms( 0, -2, 0 );
    for( const std::string id : {
             "f_black_eyed_susan", "f_bluebell", "f_burdock", "f_chamomile", "f_chicory",
             "f_dahlia", "f_dandelion", "f_datura", "f_flower_spurge", "f_flower_tulip",
             "f_lily", "f_mustard", "f_mutpoppy", "f_sunflower", "f_brambles", "f_cattails",
             "f_lotus", "f_algae_green", "f_algae_red", "f_bladderwrack", "f_kelp_sugar",
             "f_sea_lettuce", "f_lilypad", "f_region_flower", "f_region_flower_decorative",
             "f_region_water_plant", "f_region_weed"
         } ) {
        CAPTURE( id );
        here.ter_set( p, ter_str_id( "t_water_sh" ) );
        here.furn_set( p, furn_str_id( id ) );
        refresh_vision( here, p.z() );
        for( const bool camera : { false, true } ) {
            CAPTURE( camera );
            const auto scene = camera ? fp3d_snapshot::capture_camera( you, here, 1, 0 ) :
                               fp3d_snapshot::capture( you, here );
            const auto *tile = find_cell( scene, here.get_abs( p ) );
            REQUIRE( tile );
            CHECK_FALSE( tile->furniture );
            if( id.compare( 0, 9, "f_region_" ) == 0 ) {
                CHECK( tile->vegetation.empty() );
            } else {
                CHECK( tile->vegetation == id );
                if( id == "f_lilypad" ) {
                    CHECK( tile->vegetation_height == 0.f );
                } else {
                    CHECK( tile->vegetation_height > 0.f );
                }
            }
        }
    }
}

TEST_CASE( "fp3d_camera_geometry_reuse_tracks_live_map_changes", "[fp3d][camera_geometry]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms( 4, 0, 0 );
    here.ter_set( p, ter_str_id( "t_wall" ) );
    auto previous = fp3d_snapshot::capture_camera( you, here, 1, 0 );
    previous.render_generation = 100;
    fp3d_snapshot::reuse_geometry( previous, nullptr );
    unsigned generation = 101;
    const auto *initial_cells = previous.cells.data();
    const auto changed = [&]() {
        auto scene = fp3d_snapshot::capture_camera_reusing( you, here, &previous, 1, 0, false );
        scene.render_generation = generation++;
        fp3d_snapshot::reuse_geometry( scene, &previous );
        CHECK( scene.geometry_generation == scene.render_generation );
        previous = std::move( scene );
    };
    here.ter_set( p, ter_str_id( "t_door_o" ) );
    changed();
    REQUIRE( find_cell( previous, here.get_abs( p ) ) );
    CHECK( find_cell( previous, here.get_abs( p ) )->kind == fp3d_snapshot::terrain_kind::open_door );
    here.furn_set( p, furn_str_id( "f_chair" ) );
    changed();
    REQUIRE( find_cell( previous, here.get_abs( p ) )->furniture );
    CHECK( find_cell( previous, here.get_abs( p ) )->furniture->id == "f_chair" );
    here.add_field( p, fd_blood, 3, 10_minutes );
    changed();
    REQUIRE_FALSE( find_cell( previous, here.get_abs( p ) )->ground_fields.empty() );
    CHECK( find_cell( previous, here.get_abs( p ) )->ground_fields.front().id == "fd_blood" );
    here.delete_field( p, fd_blood );
    changed();
    CHECK( find_cell( previous, here.get_abs( p ) )->ground_fields.empty() );
    CHECK( previous.cells.data() == initial_cells );
    here.furn_set( p, furn_str_id( "f_null" ) );
    here.ter_set( p, ter_str_id( "t_open_air" ) );
    changed();
    CHECK_FALSE( find_cell( previous, here.get_abs( p ) ) );
    const auto *allocation = previous.cells.data();
    auto same = fp3d_snapshot::capture_camera_reusing( you, here, &previous, 1, 0, false );
    same.render_generation = generation;
    CHECK( same.geometry_generation == generation - 1 );
    CHECK( same.cells.data() == allocation );
}

TEST_CASE( "fp3d_camera_terrain_bounds_do_not_follow_each_step", "[fp3d][camera_geometry][horizons]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto first = fp3d_snapshot::capture_camera( you, here, 0, 0 );
    REQUIRE( first.camera_terrain_bounds );
    const auto player = you.pos_bub( here );
    const auto map_origin = here.get_abs( tripoint_bub_ms( 0, 0, player.z() ) ).xy();
    CHECK( first.camera_terrain_bounds->p_min == map_origin );
    CHECK( first.camera_terrain_bounds->p_max ==
           map_origin + point( here.getmapsize() * SEEX, here.getmapsize() * SEEY ) );

    you.setpos( here, player + tripoint_rel_ms::east );
    const auto second = fp3d_snapshot::capture_camera( you, here, 0, 0 );
    REQUIRE( second.camera_terrain_bounds );
    CHECK( second.origin != first.origin );
    CHECK( second.camera_terrain_bounds->p_min == first.camera_terrain_bounds->p_min );
    CHECK( second.camera_terrain_bounds->p_max == first.camera_terrain_bounds->p_max );
}

TEST_CASE( "fp3d_camera_capture_reuses_overlap_after_a_submap_shift",
           "[fp3d][snapshot][camera_geometry]" )
{
    prepare_scene();
    auto &you = get_avatar();
    auto &here = get_map();
    const auto avatar_position = you.pos_abs();
    const auto player = you.pos_bub( here );
    const auto left = here.get_abs( tripoint_bub_ms( SEEX, player.y(), player.z() ) );
    const auto right = here.get_abs( tripoint_bub_ms( here.getmapsize() * SEEX - 1,
                                    player.y(), player.z() ) );
    const auto leaving = left + tripoint_rel_ms::west;
    const auto entering = right + tripoint_rel_ms::east;
    const auto edited = avatar_position + tripoint_rel_ms::north;
    const auto paint = [&]( const auto &p ) {
        const auto local = here.get_bub( p );
        here.ter_set( local, ter_str_id( "t_grass" ) );
        here.add_field( local, fd_blood, 3, 10_minutes );
    };
    for( const auto &p : { leaving, left, right, edited, edited + tripoint_rel_ms::east } ) {
        paint( p );
    }
    refresh_vision( here, player.z() );
    auto previous = fp3d_snapshot::capture_camera( you, here, 0, 0 );
    previous.geometry_generation = 1;
    REQUIRE( find_cell( previous, leaving ) );
    REQUIRE_FALSE( find_cell( previous, entering ) );
    REQUIRE( find_cell( previous, left ) );
    REQUIRE_FALSE( find_cell( previous, left )->ground_fields.empty() );
    CHECK( ( find_cell( previous, left )->ground_connections & 4 ) != 0 );
    CHECK( ( find_cell( previous, left )->ground_fields.front().connections & 4 ) != 0 );

    here.shift( point_rel_sm::east );
    const on_out_of_scope restore_map( [&] {
        here.shift( point_rel_sm::west );
        you.setpos( here, here.get_bub( avatar_position ) );
    } );
    you.setpos( here, here.get_bub( avatar_position ) );
    paint( entering );
    here.ter_set( here.get_bub( edited ), ter_str_id( "t_pavement" ) );
    here.delete_field( here.get_bub( edited ), fd_blood );
    refresh_vision( here, player.z() );

    auto updated = fp3d_snapshot::capture_camera_reusing( you, here, &previous, 0, 0, false );
    REQUIRE_FALSE( find_cell( updated, leaving ) );
    REQUIRE( find_cell( updated, entering ) );
    REQUIRE( find_cell( updated, left ) );
    REQUIRE( find_cell( updated, right ) );
    CHECK( ( find_cell( updated, left )->ground_connections & 4 ) == 0 );
    CHECK( ( find_cell( updated, right )->ground_connections & 2 ) != 0 );
    REQUIRE_FALSE( find_cell( updated, left )->ground_fields.empty() );
    CHECK( ( find_cell( updated, left )->ground_fields.front().connections & 4 ) == 0 );
    REQUIRE_FALSE( find_cell( updated, right )->ground_fields.empty() );
    CHECK( ( find_cell( updated, right )->ground_fields.front().connections & 2 ) != 0 );
    REQUIRE( find_cell( updated, edited ) );
    CHECK( find_cell( updated, edited )->terrain == "t_pavement" );
    CHECK( find_cell( updated, edited )->ground_fields.empty() );

    auto full = fp3d_snapshot::capture_camera( you, here, 0, 0 );
    full.geometry_generation = 2;
    updated.render_generation = 3;
    fp3d_snapshot::reuse_geometry( updated, &full );
    CHECK( updated.geometry_generation == 2 );
}

TEST_CASE( "fp3d_camera_geometry_is_independent_of_native_visibility",
           "[fp3d][camera_geometry]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    for( int z = 0; z <= 3; ++z ) {
        for( int y = -4; y <= 4; ++y ) {
            for( int x = 4; x <= 12; ++x ) {
                const bool wall = x == 4 || x == 12 || std::abs( y ) == 4;
                here.ter_set( player + tripoint_rel_ms( x, y, z ),
                              ter_str_id( z == 3 ? "t_flat_roof" : wall ? "t_wall" : "t_floor" ) );
            }
        }
    }
    const auto hidden = player + tripoint_rel_ms( 8, 0, 1 );
    here.furn_set( hidden, furn_str_id( "f_bookcase" ) );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE_FALSE( here.sees( player, hidden, MAX_VIEW_DISTANCE ) );
    const auto absolute = here.get_abs( hidden );
    const auto native = fp3d_snapshot::capture( you, here );
    const auto *native_tile = find_cell( native, absolute );
    REQUIRE( ( !native_tile || !native_tile->furniture ) );
    const auto memory = you.get_memorized_tile( absolute ).get_ter_id();
    const float seen = here.access_cache( hidden.z() ).seen_cache[hidden.x()][hidden.y()];
    const auto random_before = rng_get_engine();
    const auto camera = fp3d_snapshot::capture_camera( you, here );
    const auto *tile = find_cell( camera, absolute );
    REQUIRE( tile );
    CHECK( tile->terrain == "t_floor" );
    CHECK( tile->floor_present );
    REQUIRE( tile->furniture );
    CHECK_FALSE( tile->exterior_only );
    CHECK( camera.unknown.empty() );
    CHECK( you.get_memorized_tile( absolute ).get_ter_id() == memory );
    CHECK( here.access_cache( hidden.z() ).seen_cache[hidden.x()][hidden.y()] == seen );
    CHECK( rng_get_engine() == random_before );
    const auto native_after = fp3d_snapshot::capture( you, here );
    CHECK( native_after.cells.size() == native.cells.size() );
    CHECK( native_after.visible == native.visible );
    CHECK( native_after.remembered == native.remembered );
    const auto *still_hidden = find_cell( native_after, absolute );
    CHECK( ( !still_hidden || !still_hidden->furniture ) );
    here.ter_set( hidden, ter_str_id( "t_wall" ) );
    here.invalidate_visibility_cache();
    const auto changed = fp3d_snapshot::capture_camera( you, here );
    REQUIRE( find_cell( changed, absolute ) );
    CHECK( find_cell( changed, absolute )->terrain == "t_wall" );
    CHECK( you.get_memorized_tile( absolute ).get_ter_id() == memory );
}

TEST_CASE( "fp3d_camera_geometry_preserves_real_open_air_and_upper_facades",
           "[fp3d][camera_geometry]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    const auto air = player + tripoint_rel_ms( 3, 0, 1 );
    const auto wall = player + tripoint_rel_ms( 12, 0, 4 );
    here.ter_set( air, ter_str_id( "t_open_air" ) );
    here.ter_set( wall, ter_str_id( "t_wall" ) );
    here.invalidate_visibility_cache();
    const auto camera = fp3d_snapshot::capture_camera( you, here );
    const auto *opening = find_cell( camera, here.get_abs( air ) );
    CHECK( ( !opening || ( opening->open_air && !opening->floor_present ) ) );
    const auto *facade = find_cell( camera, here.get_abs( wall ) );
    REQUIRE( facade );
    CHECK( facade->kind == fp3d_snapshot::terrain_kind::wall );
    CHECK_FALSE( facade->exterior_only );
}

TEST_CASE( "fp3d_camera_geometry_cuts_only_the_current_room_roof",
           "[fp3d][camera_geometry][overhead]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    for( int y = -3; y <= 3; ++y ) {
        for( int x = -3; x <= 7; ++x ) {
            const auto p = player + tripoint_rel_ms( x, y, 0 );
            const bool wall = x == -3 || x == 3 || x == 7 || std::abs( y ) == 3;
            here.ter_set( p, ter_str_id( wall ? "t_wall" : "t_floor" ) );
            here.ter_set( p + tripoint_rel_ms::above, ter_str_id( "t_flat_roof" ) );
        }
    }
    fp3d_snapshot::prepare_view( you, here );
    const auto eye = fp3d_snapshot::capture_camera( you, here );
    const auto cut = fp3d_snapshot::capture_camera( you, here,
                     fp3d_snapshot::render_above, fp3d_snapshot::render_below, true );
    REQUIRE( find_cell( eye, here.get_abs( player + tripoint_rel_ms::above ) ) );
    CHECK_FALSE( find_cell( cut, here.get_abs( player + tripoint_rel_ms::above ) ) );
    const auto *floor = find_cell( cut, here.get_abs( player ) );
    REQUIRE( floor );
    CHECK( floor->floor_present );
    CHECK_FALSE( floor->ceiling_present );
    CHECK( floor->cutaway_ceiling );
    const auto *wall = find_cell( cut, here.get_abs( player + tripoint_rel_ms( 3, 0, 0 ) ) );
    REQUIRE( wall );
    CHECK( wall->kind == fp3d_snapshot::terrain_kind::wall );
    CHECK( find_cell( cut, here.get_abs( player + tripoint_rel_ms( 5, 0, 1 ) ) ) );
}

TEST_CASE( "fp3d_overhead_hidden_roof_keeps_only_opaque_light_boundaries",
           "[fp3d][snapshot][overhead]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    for( int y = -2; y <= 2; ++y ) {
        for( int x = -2; x <= 2; ++x ) {
            const auto p = player + tripoint_rel_ms( x, y, 0 );
            here.ter_set( p, ter_str_id( std::abs( x ) == 2 || std::abs( y ) == 2 ?
                                       "t_wall" : "t_floor" ) );
            here.ter_set( p + tripoint_rel_ms::above, ter_str_id( "t_flat_roof" ) );
        }
    }
    // The adjacent solid roof keeps this an indoor region even with an opening.
    const auto aperture = player + tripoint_rel_ms::east;
    for( bool camera : { false, true } ) {
        auto previous = fp3d_snapshot::scene_snapshot{};
        for( const std::string roof : { "t_flat_roof", "t_glass_roof", "t_open_air", "t_flat_roof" } ) {
            CAPTURE( camera, roof );
            here.ter_set( aperture + tripoint_rel_ms::above, ter_str_id( roof ) );
            fp3d_snapshot::prepare_view( you, here );
            auto scene = camera ? fp3d_snapshot::capture_camera_reusing( you, here, &previous,
                         fp3d_snapshot::render_above, fp3d_snapshot::render_below, true ) :
                         fp3d_snapshot::capture( you, here, fp3d_snapshot::render_above,
                                 fp3d_snapshot::render_below, true );
            const auto *tile = find_cell( scene, here.get_abs( aperture ) );
            REQUIRE( tile );
            REQUIRE( tile->over_avatar_region );
            CHECK_FALSE( tile->ceiling_present );
            CHECK( tile->cutaway_ceiling == ( roof == "t_flat_roof" ) );
            if( camera ) {
                // Exercise the fast retained-cell path as well as roof edits.
                previous = std::move( scene );
                previous.render_generation = 1; // Simulate compositor publication.
                previous.geometry_generation = previous.render_generation;
                auto reused = fp3d_snapshot::capture_camera_reusing( you, here, &previous,
                              fp3d_snapshot::render_above, fp3d_snapshot::render_below, true );
                tile = find_cell( reused, here.get_abs( aperture ) );
                REQUIRE( tile );
                CHECK( tile->cutaway_ceiling == ( roof == "t_flat_roof" ) );
                CHECK( reused.geometry_generation == 1 );
                previous = std::move( reused );
            }
        }
    }
}

TEST_CASE( "fp3d_multistorey_visibility_reaches_upper_floors_and_ground",
           "[fp3d][multilevel]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    REQUIRE( here.supports_zlevels() );
    const auto ground = you.pos_bub( here );
    // A vertical facade taller than the old four-storey snapshot budget.
    for( int z = 0; z <= 8; ++z ) {
        REQUIRE( here.ter_set( ground + tripoint_rel_ms( 5, 0, z ),
                               ter_str_id( "t_wall" ) ) );
    }
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    const auto from_ground = fp3d_snapshot::capture( you, here );
    CHECK( from_ground.min_z <= 0 );
    CHECK( from_ground.max_z >= 8 );
    const auto *high_facade = find_cell( from_ground,
                                        here.get_abs( ground + tripoint_rel_ms( 5, 0, 8 ) ) );
    REQUIRE( high_facade );
    CHECK( high_facade->kind == fp3d_snapshot::terrain_kind::wall );

    // At fourth floor, z=0 must remain captured rather than turning into
    // empty sky. The native LOS/depth test still controls which cells draw.
    const auto upper = ground + tripoint_rel_ms( 0, 0, 4 );
    REQUIRE( here.ter_set( upper, ter_str_id( "t_floor" ) ) );
    for( int z = 1; z <= 4; ++z ) {
        // ter_set returns false for an already-open cell; assert the fixture state.
        const auto shaft = ground + tripoint_rel_ms( 3, 0, z );
        here.ter_set( shaft, ter_str_id( "t_open_air" ) );
        REQUIRE( here.is_open_air( shaft ) );
    }
    const auto pavement = ground + tripoint_rel_ms( 3, 0, 0 );
    REQUIRE( here.ter_set( pavement, ter_str_id( "t_pavement" ) ) );
    you.setpos( here, upper );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    const auto from_fourth = fp3d_snapshot::capture( you, here );
    CHECK( from_fourth.origin.z() == upper.z() );
    CHECK( from_fourth.min_z <= ground.z() );
    CHECK( from_fourth.max_z >= upper.z() );
    CHECK( find_cell( from_fourth, here.get_abs( pavement ) ) != nullptr );
}

TEST_CASE( "fp3d_multilevel_native_visibility_and_memory", "[fp3d][multilevel]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    REQUIRE( here.supports_zlevels() );
    const auto player = you.pos_bub( here );
    // An exposed facade has three real storeys, not three overlapping copies.
    for( int z = 0; z <= 2; ++z ) {
        REQUIRE( here.ter_set( player + tripoint_rel_ms( 4, 0, z ), ter_str_id( "t_wall" ) ) );
    }
    const auto roof = player + tripoint_rel_ms( 4, 0, 3 );
    REQUIRE( here.ter_set( roof, ter_str_id( "t_flat_roof" ) ) );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    const auto origin = you.pos_abs();
    const auto turn = calendar::turn;
    const int moves = you.get_moves();
    const auto rng = rng_get_engine();
    auto scene = fp3d_snapshot::capture( you, here );
    CHECK( scene.min_z == -2 );
    CHECK( scene.max_z == fp3d_snapshot::render_above );
    for( int z = 0; z <= 2; ++z ) {
        const auto p = player + tripoint_rel_ms( 4, 0, z );
        INFO( "facade z=" << z << " seen=" << here.access_cache( z ).seen_cache[p.x()][p.y()]
              << " light=" << here.ambient_light_at( p ) << " los=" << here.sees( player, p, 60 ) );
        REQUIRE( you.Creature::sees( here, p, false, you.unimpaired_range() ) );
        const auto *tile = find_cell( scene, here.get_abs( p ) );
        REQUIRE( tile );
        CHECK( tile->kind == fp3d_snapshot::terrain_kind::wall );
        CHECK( tile->position.z() == z );
    }
    const auto *roof_tile = find_cell( scene, here.get_abs( roof ) );
    REQUIRE( roof_tile );
    CHECK( roof_tile->terrain == "t_flat_roof" );
    CHECK( roof_tile->floor_present );
    CHECK( find_cell( scene, here.get_abs( roof + tripoint_rel_ms( 0, 0, 1 ) ) ) == nullptr );
    const auto air = player + tripoint_rel_ms( 2, 0, 1 );
    REQUIRE( you.sees( here, air ) );
    const auto *gap = find_cell( scene, here.get_abs( air ) );
    // Empty air is sparse: absence means no synthetic surface or ceiling.
    CHECK( gap == nullptr );
    // An unknown sealed room upstairs must not be disclosed or updated live.
    const auto hidden = player + tripoint_rel_ms( 8, 0, 1 );
    for( int dy = -2; dy <= 2; ++dy ) {
        for( int dx = -2; dx <= 2; ++dx ) {
            REQUIRE( here.ter_set( hidden + tripoint_rel_ms( dx, dy, 0 ), ter_str_id( "t_floor" ) ) );
            if( std::abs( dx ) == 2 || std::abs( dy ) == 2 ) {
                REQUIRE( here.ter_set( hidden + tripoint_rel_ms( dx, dy, 0 ), ter_str_id( "t_wall" ) ) );
            }
        }
    }
    you.memorize_terrain( here.get_abs( hidden ), "", 0, 0 );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE_FALSE( you.sees( here, hidden ) );
    scene = fp3d_snapshot::capture( you, here );
    CHECK( find_cell( scene, here.get_abs( hidden ) ) == nullptr );
    you.memorize_terrain( here.get_abs( hidden ), "t_stairs_down", 0, 0 );
    REQUIRE( here.ter_set( hidden, ter_str_id( "t_open_air" ) ) );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE_FALSE( you.sees( here, hidden ) );
    scene = fp3d_snapshot::capture( you, here );
    const auto *memory = find_cell( scene, here.get_abs( hidden ) );
    REQUIRE( memory );
    CHECK( memory->known == fp3d_snapshot::knowledge::remembered );
    CHECK( memory->terrain == "t_stairs_down" );
    CHECK( memory->goes_down );
    CHECK( memory->floor_present );
    CHECK_FALSE( memory->open_air );
    you.memorize_terrain( here.get_abs( hidden ), "t_floor", 0, 0 );
    scene = fp3d_snapshot::capture( you, here );
    memory = find_cell( scene, here.get_abs( hidden ) );
    REQUIRE( memory );
    CHECK( memory->known == fp3d_snapshot::knowledge::remembered );
    CHECK( memory->ceiling_present );

    CHECK( you.pos_abs() == origin );
    CHECK( calendar::turn == turn );
    CHECK( you.get_moves() == moves );
    CHECK( rng_get_engine() == rng );
    set_time( calendar::turn_zero + 1_hours );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    const auto dark = fp3d_snapshot::capture( you, here );
    const auto *night_wall = find_cell( dark, here.get_abs( player + tripoint_rel_ms( 4, 0, 1 ) ) );
    REQUIRE( night_wall );
    CHECK( night_wall->kind == fp3d_snapshot::terrain_kind::wall );
    set_time_to_day();
    player_wear_blindfold();
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    const auto blind = fp3d_snapshot::capture( you, here );
    CHECK( find_cell( blind, here.get_abs( player + tripoint_rel_ms( 4, 0, 1 ) ) ) == nullptr );
}

TEST_CASE( "fp3d_multilevel_origin_and_basement", "[fp3d][multilevel]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto surface = you.pos_bub( here );
    const auto basement = surface + tripoint_rel_ms( 0, 0, -1 );
    REQUIRE( here.ter_set( basement, ter_str_id( "t_floor" ) ) );
    REQUIRE( here.ter_set( basement + tripoint_rel_ms::east, ter_str_id( "t_stairs_up" ) ) );
    you.setpos( here, basement );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    auto scene = fp3d_snapshot::capture( you, here );
    CHECK( scene.origin.z() == -1 );
    CHECK( scene.min_z == -3 );
    CHECK( scene.max_z == 9 );
    const auto *stairs = find_cell( scene, here.get_abs( basement + tripoint_rel_ms::east ) );
    REQUIRE( stairs );
    CHECK( stairs->goes_up );
    CHECK( stairs->floor_present );
    CHECK_FALSE( scene.sky.visible );
    // Rebasing the presentation never moves the native character.
    CHECK( you.pos_bub( here ) == basement );
    REQUIRE( here.ter_set( surface + tripoint_rel_ms( 0, 0, 1 ), ter_str_id( "t_floor" ) ) );
    you.setpos( here, surface + tripoint_rel_ms( 0, 0, 1 ) );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    scene = fp3d_snapshot::capture( you, here );
    CHECK( scene.origin.z() == 1 );
    CHECK( you.pos_bub( here ).z() == 1 );
}

TEST_CASE( "fp3d_visible_ceiling_boundary_keeps_upstairs_private", "[fp3d][multilevel]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here );
    const auto overhead = p + tripoint_rel_ms( 0, 0, 1 );
    REQUIRE( here.ter_set( overhead, ter_str_id( "t_floor" ) ) );
    you.memorize_terrain( here.get_abs( overhead ), "", 0, 0 );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE_FALSE( you.sees( here, overhead ) );
    const auto enclosed = fp3d_snapshot::capture( you, here );
    const auto *room = find_cell( enclosed, here.get_abs( p ) );
    REQUIRE( room );
    CHECK( room->ceiling_present );
    CHECK( find_cell( enclosed, here.get_abs( overhead ) ) == nullptr );
    CHECK( you.get_memorized_tile( here.get_abs( overhead ) ).get_ter_id().empty() );
    REQUIRE( here.ter_set( overhead, ter_str_id( "t_open_air_rooved" ) ) );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    const auto opened = fp3d_snapshot::capture( you, here );
    room = find_cell( opened, here.get_abs( p ) );
    REQUIRE( room );
    CHECK_FALSE( room->ceiling_present );

    // Being indoors does not put a ceiling across a known open-air volume.
    REQUIRE( here.ter_set( p, ter_str_id( "t_floor" ) ) );
    REQUIRE( here.ter_set( overhead, ter_str_id( "t_open_air" ) ) );
    refresh_vision( here, p.z() );
    fp3d_snapshot::prepare_view( you, here );
    CHECK_FALSE( here.has_floor( overhead ) );
    CHECK_FALSE( here.is_outside( p ) );
    const auto indoor_open = fp3d_snapshot::capture( you, here );
    room = find_cell( indoor_open, here.get_abs( p ) );
    REQUIRE( room );
    CHECK_FALSE( room->ceiling_present );
}

TEST_CASE( "fp3d_skylight_is_a_translucent_ceiling_not_an_opaque_roof", "[fp3d][multilevel]" )
{
    // The native skylight stays walkable roof glass; only its presentation
    // changes from an opaque t_floor sheet to a pane like a glass wall.
    CHECK( fp3d_snapshot::terrain_shape( "t_glass_roof" ) ==
           fp3d_snapshot::terrain_kind::floor );
    CHECK( fp3d_snapshot::is_glass_roof( "t_glass_roof" ) );
    CHECK_FALSE( fp3d_snapshot::is_glass_roof( "t_flat_roof" ) );
    CHECK_FALSE( fp3d_snapshot::is_glass_roof( "t_floor" ) );
    CHECK_FALSE( fp3d_snapshot::is_glass_roof( "t_open_air" ) );

    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here );
    const auto overhead = p + tripoint_rel_ms( 0, 0, 1 );
    REQUIRE( here.ter_set( overhead, ter_str_id( "t_glass_roof" ) ) );
    refresh_vision( here, p.z() );
    fp3d_snapshot::prepare_view( you, here );
    const auto glazed = fp3d_snapshot::capture( you, here );
    const auto *room = find_cell( glazed, here.get_abs( p ) );
    REQUIRE( room );
    CHECK( room->ceiling_present );
    CHECK( room->glass_ceiling );
    // The roof glass must still be a normal floor cell in the snapshot, not a
    // synthetic wall/obstacle or an invented hole in the roof.
    const auto *roof = find_cell( glazed, here.get_abs( overhead ) );
    if( roof ) {
        CHECK( roof->kind == fp3d_snapshot::terrain_kind::floor );
        CHECK( fp3d_snapshot::is_glass_roof( roof->terrain ) );
    }

    // The same room under a solid roof keeps an opaque ceiling.
    REQUIRE( here.ter_set( overhead, ter_str_id( "t_flat_roof" ) ) );
    refresh_vision( here, p.z() );
    fp3d_snapshot::prepare_view( you, here );
    const auto solid = fp3d_snapshot::capture( you, here );
    room = find_cell( solid, here.get_abs( p ) );
    REQUIRE( room );
    CHECK( room->ceiling_present );
    CHECK_FALSE( room->glass_ceiling );
}

TEST_CASE( "Iris skylight reaches open underground shafts but stops at solid roofs",
           "[fp3d][iris_open_underground]" )
{
    prepare_scene();
    map &here = get_map();
    const auto surface = get_avatar().pos_bub( here );
    const auto open = surface + tripoint_rel_ms( 0, 0, -1 );
    const auto sealed = surface + tripoint_rel_ms( 5, 0, -1 );
    const auto deep = surface + tripoint_rel_ms( 0, 0, -2 );
    REQUIRE( here.ter_set( surface, ter_str_id( "t_open_air" ) ) );
    REQUIRE( here.ter_set( open, ter_str_id( "t_open_air" ) ) );
    REQUIRE( here.ter_set( deep, ter_str_id( "t_floor" ) ) );
    REQUIRE( here.ter_set( sealed, ter_str_id( "t_floor" ) ) );
    REQUIRE( here.ter_set( sealed + tripoint_rel_ms::above, ter_str_id( "t_flat_roof" ) ) );
    refresh_vision( here, surface.z() );
    fp3d_snapshot::scene_snapshot scene;
    for( const auto &p : { surface, open, deep, sealed } ) {
        scene.cells.emplace_back().position = here.get_abs( p );
    }
    fp3d_iris::sky_sampling_cache cache;
    const auto check = [&]( bool expect_open ) {
        cache.begin_frame( here );
        const auto plain = fp3d_iris::capture_sky_exposure( scene, here );
        const auto cached = fp3d_iris::capture_sky_exposure( scene, here, {}, &cache );
        const auto exposure = []( const auto &seeds, const auto &p ) {
            const auto it = std::find_if( seeds.begin(), seeds.end(), [&]( const auto &seed ) {
                return seed.position == p;
            } );
            return it == seeds.end() ? 0 : it->level;
        };
        for( const auto &p : { open, deep, sealed } ) {
            const auto abs = here.get_abs( p );
            const int wanted = p != sealed && expect_open ? fp3d_iris::max_block_light : 0;
            CHECK( exposure( plain, abs ) == wanted );
            CHECK( exposure( cached, abs ) == wanted );
        }
        const auto levels = fp3d_iris::propagate_scene_lights( scene, 15.f, {}, cached );
        CHECK( fp3d_iris::light_level_at( levels.sky, here.get_abs( sealed ) ) == 0 );
    };
    check( true );
    REQUIRE( here.ter_set( surface, ter_str_id( "t_flat_roof" ) ) );
    refresh_vision( here, surface.z() );
    check( false );
}


TEST_CASE( "fp3d_iris_capture_sky_from_native_map_caches", "[fp3d][iris_sky_capture]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto open = you.pos_bub( here );
    const auto covered = open + tripoint_rel_ms( 1, 0, 0 );
    const auto remembered = open + tripoint_rel_ms( 2, 0, 0 );
    const auto proxy = open + tripoint_rel_ms( 3, 0, 0 );
    const auto cutaway = open + tripoint_rel_ms( 4, 0, 0 );
    REQUIRE( here.ter_set( covered + tripoint_rel_ms( 0, 0, 2 ), ter_str_id( "t_flat_roof" ) ) );
    refresh_vision( here, open.z() );

    fp3d_snapshot::scene_snapshot scene;
    scene.weather.particles = fp3d_weather::precipitation::none;
    for( const auto &pos : { open, covered, remembered, proxy, cutaway } ) {
        scene.cells.emplace_back().position = here.get_abs( pos );
    }
    scene.cells[2].known = fp3d_snapshot::knowledge::remembered;
    scene.cells[3].exterior_only = true;
    scene.cells[4].cutaway_ceiling = true;
    const auto exposed_positions = [&]() {
        std::vector<tripoint_abs_ms> positions;
        for( const auto &source : fp3d_iris::capture_sky_exposure( scene, here ) ) {
            CHECK( source.level == fp3d_iris::max_block_light );
            positions.push_back( source.position );
        }
        return positions;
    };
    const auto exposed = exposed_positions();
    CHECK( exposed == std::vector<tripoint_abs_ms>{ here.get_abs( open ), here.get_abs( proxy ) } );
    const auto levels = fp3d_iris::scene_sky_light( scene, here );
    CHECK( levels.at( here.get_abs( open ) ) == 15 );
    CHECK( levels.at( here.get_abs( covered ) ) == 14 );
    CHECK( !levels.count( here.get_abs( remembered ) ) );

    const auto roof = covered + tripoint_rel_ms( 0, 0, 2 );
    auto &roof_cell = scene.cells.emplace_back();
    roof_cell.position = here.get_abs( roof );
    roof_cell.known = fp3d_snapshot::knowledge::remembered;
    scene.camera_geometry = true;
    const auto camera_exposed = exposed_positions();
    CHECK( camera_exposed == std::vector<tripoint_abs_ms>{ here.get_abs( open ),
            here.get_abs( remembered ), here.get_abs( proxy ), here.get_abs( roof ) } );
    const auto camera_levels = fp3d_iris::scene_sky_light( scene, here );
    CHECK( fp3d_iris::light_level_at( camera_levels, here.get_abs( remembered ) ) == 15 );
    CHECK( fp3d_iris::light_level_at( camera_levels, here.get_abs( roof ) ) == 15 );
    CHECK( fp3d_iris::light_level_at( camera_levels, here.get_abs( covered ) ) == 14 );
    CHECK( fp3d_iris::light_level_at( camera_levels, here.get_abs( proxy ) ) == 15 );
    CHECK( fp3d_iris::light_level_at( camera_levels, here.get_abs( cutaway ) ) == 0 );

    scene.camera_geometry = false;
    scene.cells.pop_back();
    REQUIRE( here.ter_set( covered + tripoint_rel_ms( 0, 0, 2 ), ter_str_id( "t_open_air" ) ) );
    refresh_vision( here, open.z() );
    const auto opened = exposed_positions();
    CHECK( std::find( opened.begin(), opened.end(), here.get_abs( covered ) ) != opened.end() );

    // Only the room is captured. The native column still knows its skylight lets light in.
    const auto skylight = covered + tripoint_rel_ms::above;
    REQUIRE( here.ter_set( skylight, ter_str_id( "t_glass_roof" ) ) );
    refresh_vision( here, open.z() );
    fp3d_snapshot::scene_snapshot room;
    auto &ceiling = room.cells.emplace_back();
    ceiling.position = here.get_abs( covered );
    ceiling.ceiling_present = ceiling.glass_ceiling = true;
    const auto under_glass = fp3d_iris::scene_sky_light( room, here );
    CHECK( fp3d_iris::light_level_at( under_glass, ceiling.position ) ==
           fp3d_iris::max_block_light - fp3d_iris::glass_light_loss );
    REQUIRE( here.ter_set( roof, ter_str_id( "t_flat_roof" ) ) );
    refresh_vision( here, open.z() );
    CHECK( fp3d_iris::light_level_at( fp3d_iris::scene_sky_light( room, here ), ceiling.position ) == 0 );
}

TEST_CASE( "Iris sampled pages preserve native skylight and receiver air", "[fp3d][iris_sampling_cache]" )
{
    using namespace fp3d_iris;
    prepare_scene();
    map &here = get_map();
    const auto center = get_avatar().pos_bub( here );
    sky_sampling_cache retained;
    sky_sampling_cache cache;
    fp3d_snapshot::scene_snapshot scene;
    scene.camera_geometry = true;
    const auto fill = [&]( int step ) {
        ++scene.geometry_generation;
        scene.cells.clear();
        for( int x = -15 + step; x <= 15 + step; ++x ) {
            for( int y = -12; y <= 12; ++y ) {
                if( x == 2 && y == 1 ) {
                    continue;
                }
                auto &tile = scene.cells.emplace_back();
                tile.position = here.get_abs( center + tripoint_rel_ms( x, y, 0 ) );
                tile.floor_present = true;
            }
        }
        auto &slab = scene.cells.emplace_back();
        slab.position = here.get_abs( center + tripoint_rel_ms( 2, 1, 1 ) );
        slab.floor_present = true;
    };
    const auto check = [&]( const char *state, bool expect_reuse = false ) {
        CAPTURE( state );
        cache.begin_frame( here );
        const auto old_air = capture_receiver_air( scene, here );
        const auto new_air = capture_receiver_air( scene, here, &cache );
        REQUIRE( new_air.size() == old_air.size() );
        for( const auto &[position, air] : old_air ) {
            const auto found = new_air.find( position );
            REQUIRE( found != new_air.end() );
            CHECK( found->second.open_faces == air.open_faces );
            CHECK( found->second.glass_above == air.glass_above );
        }
        const auto old_sky = capture_sky_exposure( scene, here, old_air );
        const auto new_sky = capture_sky_exposure( scene, here, new_air, &cache );
        const auto normalize = []( const std::vector<block_light_source> &values ) {
            std::vector<std::pair<tripoint_abs_ms, int>> ordered;
            for( const auto &source : values ) {
                ordered.emplace_back( source.position, source.level );
            }
            std::sort( ordered.begin(), ordered.end() );
            return ordered;
        };
        const auto &inputs = retained.sample_scene( scene, here );
        CHECK( inputs.reused == expect_reuse );
        CHECK( inputs.receiver_air == old_air );
        CHECK( normalize( inputs.exposed ) == normalize( old_sky ) );
        CHECK( normalize( old_sky ) == normalize( new_sky ) );
    };
    REQUIRE( here.ter_set( center + tripoint_rel_ms( 2, 1, 0 ), ter_str_id( "t_open_air" ) ) );
    REQUIRE( here.ter_set( center + tripoint_rel_ms( 2, 1, 1 ), ter_str_id( "t_glass_roof" ) ) );
    refresh_vision( here, center.z() );
    fill( 0 );
    check( "cold" );
    CHECK( cache.stats().rebuilt_roof_pages > 0 );
    check( "unchanged", true );
    CHECK( cache.stats().rebuilt_roof_pages == 0 );
    CHECK( cache.stats().reused_roof_pages > 0 );
    CHECK( cache.stats().reused_air_samples > 0 );

    fill( 2 );
    check( "shift visible window across a submap boundary" );
    CHECK( cache.stats().reused_roof_pages > 0 );
    const auto roof = center + tripoint_rel_ms( 2, 1, 1 );
    REQUIRE( here.ter_set( roof, ter_str_id( "t_flat_roof" ) ) );
    refresh_vision( here, center.z() );
    check( "replace glass by solid roof" );
    CHECK( cache.stats().rebuilt_roof_pages > 0 );
    CHECK( cache.stats().reused_roof_pages > 0 );
    REQUIRE( here.ter_set( roof, ter_str_id( "t_open_air" ) ) );
    refresh_vision( here, center.z() );
    check( "remove roof" );

    REQUIRE( here.ter_set( center, ter_str_id( "t_door_c" ) ) );
    refresh_vision( here, center.z() );
    check( "closed door" );
    REQUIRE( here.ter_set( center, ter_str_id( "t_door_o" ) ) );
    refresh_vision( here, center.z() );
    check( "opened door" );
    scene.player_blind = true;
    check( "blindness" );
}

TEST_CASE( "Profile Iris sampling on a moving native map window", "[.][iris_sampling_cache_profile]" )
{
    using namespace fp3d_iris;
    prepare_scene();
    map &here = get_map();
    const auto center = get_avatar().pos_bub( here );
    refresh_vision( here, center.z() );
    sky_sampling_cache cache;
    double fresh_ms = 0;
    double cached_ms = 0;
    size_t reused_pages = 0;
    size_t rebuilt_pages = 0;
    for( int step = 0; step < 19; ++step ) {
        fp3d_snapshot::scene_snapshot scene;
        scene.camera_geometry = true;
        for( int x = -30 + step; x < 30 + step; ++x ) {
            for( int y = -28; y < 28; ++y ) {
                const auto pos = center + tripoint_rel_ms( x, y, 0 );
                if( here.inbounds( pos ) ) {
                    auto &tile = scene.cells.emplace_back();
                    tile.position = here.get_abs( pos );
                    tile.floor_present = true;
                }
            }
        }
        const auto start = std::chrono::steady_clock::now();
        const auto old_air = capture_receiver_air( scene, here );
        const auto old_sky = capture_sky_exposure( scene, here, old_air );
        const auto middle = std::chrono::steady_clock::now();
        cache.begin_frame( here );
        const auto new_air = capture_receiver_air( scene, here, &cache );
        const auto new_sky = capture_sky_exposure( scene, here, new_air, &cache );
        const auto stop = std::chrono::steady_clock::now();
        REQUIRE( old_air.size() == new_air.size() );
        REQUIRE( old_sky.size() == new_sky.size() );
        REQUIRE( std::equal( old_sky.begin(), old_sky.end(), new_sky.begin(),
        []( const block_light_source &a, const block_light_source &b ) {
            return a.position == b.position && a.level == b.level;
        } ) );
        if( step ) {
            fresh_ms += std::chrono::duration<double, std::milli>( middle - start ).count();
            cached_ms += std::chrono::duration<double, std::milli>( stop - middle ).count();
            reused_pages += cache.stats().reused_roof_pages;
            rebuilt_pages += cache.stats().rebuilt_roof_pages;
        }
    }
    WARN( "Iris sample profile 18 steps: full_mean_ms=" << fresh_ms / 18.0 <<
          ", cached_mean_ms=" << cached_ms / 18.0 << ", reused_roof_pages=" << reused_pages <<
          ", rebuilt_roof_pages=" << rebuilt_pages );
}

TEST_CASE( "fp3d_upstairs_atrium_does_not_cover_the_visible_lower_room", "[fp3d][multilevel]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    for( int y = -5; y <= 1; ++y ) {
        for( int x = -3; x <= 3; ++x ) {
            const bool edge = std::abs( x ) == 3 || y == -5 || y == 1;
            const bool opening = std::abs( x ) <= 1 && y >= -4 && y <= -1;
            here.ter_set( origin + tripoint_rel_ms( x, y, 0 ), ter_str_id( edge ? "t_wall" : "t_floor" ) );
            here.ter_set( origin + tripoint_rel_ms( x, y, 1 ), ter_str_id(
                              edge ? "t_wall" : opening ? "t_open_air" : "t_floor" ) );
            here.ter_set( origin + tripoint_rel_ms( x, y, 2 ), ter_str_id( "t_flat_roof" ) );
        }
    }
    you.setpos( here, origin + tripoint_rel_ms::above );
    const auto lower = origin + tripoint_rel_ms( 0, -2, 0 );
    const auto opening = lower + tripoint_rel_ms::above;
    here.add_item_or_charges( lower, item( itype_id( "rock" ) ) );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE_FALSE( here.has_floor( opening ) );
    REQUIRE_FALSE( here.is_outside( lower ) );
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto *floor = find_cell( scene, here.get_abs( lower ) );
    REQUIRE( floor );
    CHECK( floor->floor_present );
    CHECK_FALSE( floor->ceiling_present );
    for( int y = -4; y <= -1; ++y ) {
        for( int x = -1; x <= 1; ++x ) {
            const auto *surface = find_cell( scene, here.get_abs( origin + tripoint_rel_ms( x, y, 0 ) ) );
            REQUIRE( surface );
            CHECK( surface->floor_present );
            CHECK_FALSE( surface->ceiling_present );
        }
    }
    CHECK( std::any_of( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &image ) {
        return image.position == here.get_abs( lower ) && image.id == "rock";
    } ) );
    if( const auto *air = find_cell( scene, here.get_abs( opening ) ) ) {
        CHECK_FALSE( air->floor_present );
        CHECK( air->ceiling_present ); // The real roof remains one storey higher.
    }
    REQUIRE( here.ter_set( opening, ter_str_id( "t_floor" ) ) );
    here.invalidate_visibility_cache();
    fp3d_snapshot::prepare_view( you, here );
    const auto closed = fp3d_snapshot::capture( you, here );
    if( const auto *room = find_cell( closed, here.get_abs( lower ) ) ) {
        CHECK( room->ceiling_present );
    }
}

TEST_CASE( "fp3d_multilevel_capture_budget", "[fp3d][multilevel]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    std::ofstream report;
    if( const char *directory = std::getenv( "CDDA_FP3D_RENDER_REPORT_DIR" ) ) {
        std::filesystem::create_directories( directory );
        report.open( std::filesystem::path( directory ) / "capture-budget.csv" );
        report << "storeys,above,below,prepare_ms,capture_ms,cells,estimated_owned_bytes\n";
    }
    const auto player = you.pos_bub( here );
    for( int storeys : {
             1, 3, 5
         } ) {
        for( int z = 0; z < storeys; ++z ) {
            for( int x = -8; x <= 8; ++x ) {
                here.ter_set( player + tripoint_rel_ms( x, -12, z ), ter_str_id( "t_wall" ) );
                REQUIRE( here.ter( player + tripoint_rel_ms( x, -12, z ) ) == ter_str_id( "t_wall" ) );
            }
        }
        here.invalidate_visibility_cache();
        const auto started = std::chrono::steady_clock::now();
        fp3d_snapshot::prepare_view( you, here );
        const double prepare_ms = std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - started ).count();
        for( int above : {
                 0, fp3d_snapshot::render_above
             } ) {
            const auto scene = fp3d_snapshot::capture( you, here, above, above ? 2 : 0 );
            CHECK( scene.max_z == above );
            CHECK( scene.capture_ms >= 0 );
            if( report ) {
                report << storeys << ',' << above << ',' << ( above ? 2 : 0 ) << ','
                       << prepare_ms << ',' << scene.capture_ms << ',' << scene.cells.size()
                       << ',' << scene.cells.capacity() * sizeof( fp3d_snapshot::cell ) << '\n';
            }
        }
    }
    const auto bounded = fp3d_snapshot::capture( you, here, 100, 100 );
    CHECK( bounded.max_z == fp3d_snapshot::render_above );
    CHECK( bounded.min_z == -fp3d_snapshot::below_for_storey( player.z() ) );
}

TEST_CASE( "fp3d_native_stair_actions_keep_presentation_in_sync", "[fp3d][multilevel]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto ground = you.pos_bub( here );
    REQUIRE( here.ter_set( ground, ter_str_id( "t_stairs_up" ) ) );
    REQUIRE( here.ter_set( ground + tripoint_rel_ms( 0, 0, 1 ), ter_str_id( "t_stairs_down" ) ) );
    you.set_moves( 1000 );
    g->vertical_move( 1, false );
    REQUIRE( you.posz() == 1 );
    CHECK( you.get_moves() < 1000 );
    const auto upstairs = you.pos_abs();
    fp3d_snapshot::prepare_view( you, here );
    const auto scene = fp3d_snapshot::capture( you, here );
    CHECK( scene.origin == upstairs );
    CHECK( you.pos_abs() == upstairs );
    g->vertical_move( -1, false );
    REQUIRE( you.posz() == 0 );
    fp3d_snapshot::prepare_view( you, here );
    CHECK( fp3d_snapshot::capture( you, here ).origin == you.pos_abs() );
}

TEST_CASE( "fp3d_batched_perception_preserves_los_across_lighting", "[fp3d][vision][performance]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    for( int y = -15; y <= 15; ++y ) {
        here.ter_set( player + tripoint_rel_ms( 8, y, 0 ), ter_str_id( "t_wall" ) );
    }
    here.ter_set( player + tripoint_rel_ms( 4, 0, 1 ), ter_str_id( "t_wall" ) );
    std::unordered_map<tripoint_abs_ms, bool> daylight_visibility;
    for( int scenario = 0; scenario < 6; ++scenario ) {
        if( scenario == 1 ) {
            set_time( calendar::turn_zero + 1_hours );
        } else if( scenario == 2 ) {
            set_time_to_day();
            player_wear_blindfold();
        }
        if( scenario >= 3 ) {
            clear_avatar();
            you.setpos( here, player );
            set_time_to_day();
            clear_fields( 0 );
            if( scenario == 3 ) {
                for( int y = -4; y <= 4; ++y ) {
                    here.add_field( player + tripoint_rel_ms( 4, y, 0 ), field_type_str_id( "fd_smoke" ), 3 );
                }
            } else if( scenario == 4 ) {
                you.set_mutation( trait_id( "DEBUG_CLAIRVOYANCE" ) );
                you.recalc_sight_limits();
            }
        }
        here.invalidate_visibility_cache();
        fp3d_snapshot::prepare_view( you, here );
        if( scenario == 5 ) {
            const auto camera = player + tripoint_rel_ms( 10, 0, 0 );
            here.access_cache( 0 ).camera_cache[camera.x()][camera.y()] = 1;
            REQUIRE( you.sees( here, camera ) );
        }
        const auto scene = fp3d_snapshot::capture( you, here );
        std::unordered_map<tripoint_abs_ms, const fp3d_snapshot::cell *> cells;
        for( const auto &tile : scene.cells ) {
            cells.emplace( tile.position, &tile );
        }
        unsigned mismatches = 0;
        for( int z = 0; z <= 1; ++z ) {
            for( int y = -60; y <= 60; ++y ) {
                for( int x = -60; x <= 60; ++x ) {
                    const auto p = player + tripoint_rel_ms( x, y, z );
                    if( !here.inbounds( p ) || here.is_open_air( p ) ) {
                        continue;
                    }
                    const auto tile = cells.find( here.get_abs( p ) );
                    const bool captured = tile != cells.end() &&
                                          tile->second->known == fp3d_snapshot::knowledge::visible &&
                                          !tile->second->exterior_only;
                    const auto absolute = here.get_abs( p );
                    if( scenario == 0 ) {
                        daylight_visibility.emplace( absolute, captured );
                    }
                    const bool expected = scenario == 1 ? daylight_visibility.at( absolute ) :
                                          scenario == 2 ? false : you.sees( here, p );
                    mismatches += captured != expected;
                }
            }
        }
        INFO( "perception scenario=" << scenario );
        CHECK( mismatches == 0 );
    }
}

TEST_CASE( "fp3d_moving_capture_budget", "[fp3d][performance]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto start = you.pos_bub( here );
    for( int n = 0; n < 6; ++n ) {
        spawn_npc( ( start + tripoint_rel_ms( n * 2 - 5, -8, 0 ) ).xy(), "test_talker" );
    }
    std::ofstream report;
    if( const char *directory = std::getenv( "CDDA_FP3D_RENDER_REPORT_DIR" ) ) {
        report.open( std::filesystem::path( directory ) / "moving-capture.csv" );
        report << "step,prepare_ms,capture_ms,cells,sprites\n";
    }
    for( int step = 0; step < 12; ++step ) {
        const auto before = you.pos_abs();
        you.set_moves( 1000 );
        avatar_action::move( you, here, tripoint_rel_ms::east );
        REQUIRE( you.pos_abs() == before + tripoint_rel_ms::east );
        const auto started = std::chrono::steady_clock::now();
        fp3d_snapshot::prepare_view( you, here );
        const double prepare_ms = std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - started ).count();
        const auto rng = rng_get_engine();
        const auto scene = fp3d_snapshot::capture( you, here );
        CHECK( scene.origin == you.pos_abs() );
        CHECK( rng_get_engine() == rng );
        if( report ) {
            report << step << ',' << prepare_ms << ',' << scene.capture_ms << ',' << scene.cells.size()
                   << ',' << scene.sprites.size() << '\n';
        }
    }
}

TEST_CASE( "fp3d_movement_step_profile", "[fp3d][performance]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto start = you.pos_bub( here );
    for( int n = 0; n < 6; ++n ) {
        spawn_npc( ( start + tripoint_rel_ms( n * 2 - 5, -8, 0 ) ).xy(), "test_talker" );
    }
    std::ofstream report;
    if( const char *directory = std::getenv( "CDDA_FP3D_RENDER_REPORT_DIR" ) ) {
        std::filesystem::create_directories( directory );
        report.open( std::filesystem::path( directory ) / "movement-step.csv" );
        report << "step,prepare_total_ms,player_layer_ms,extra_layers_ms,extra_layer_calls,"
                  "visibility_ms,memory_ms,capture_ms,capture_full_ms,tail_ms,cells,sprites\n";
    }
    constexpr int steps = 12;
    double prepare_sum = 0;
    double capture_full_sum = 0;
    for( int step = 0; step < steps; ++step ) {
        const auto before = you.pos_abs();
        you.set_moves( 1000 );
        avatar_action::move( you, here, tripoint_rel_ms::east );
        REQUIRE( you.pos_abs() == before + tripoint_rel_ms::east );
        // The whole synchronous cost of one step: prepare_view() then capture().
        const auto timing = fp3d_snapshot::prepare_view( you, here );
        const auto scene = fp3d_snapshot::capture( you, here );
        CHECK( scene.origin == you.pos_abs() );
        CHECK( scene.capture_full_ms >= scene.capture_ms );
        prepare_sum += timing.total_ms;
        capture_full_sum += scene.capture_full_ms;
        if( report ) {
            report << step << ',' << timing.total_ms << ',' << timing.player_layer_ms << ','
                   << timing.extra_layers_ms << ',' << timing.extra_layer_calls << ','
                   << timing.visibility_ms << ',' << timing.memory_ms << ',' << scene.capture_ms << ','
                   << scene.capture_full_ms << ',' << scene.capture_full_ms - scene.capture_ms << ','
                   << scene.cells.size() << ',' << scene.sprites.size() << '\n';
        }
    }
    WARN( "movement step: prepare_mean_ms=" << prepare_sum / steps
          << ", capture_full_mean_ms=" << capture_full_sum / steps );
}

namespace
{
std::uint64_t hash_floats( const cata::mdarray<float, point_bub_ms> &values )
{
    std::uint64_t hash = 1469598103934665603ull;
    for( int x = 0; x < MAPSIZE_X; ++x ) {
        for( int y = 0; y < MAPSIZE_Y; ++y ) {
            std::uint32_t bits = 0;
            const float value = values[x][y];
            std::memcpy( &bits, &value, sizeof( bits ) );
            hash = ( hash ^ bits ) * 1099511628211ull;
        }
    }
    return hash;
}
std::uint64_t hash_bools( const cata::mdarray<bool, point_bub_ms> &values )
{
    std::uint64_t hash = 1469598103934665603ull;
    for( int x = 0; x < MAPSIZE_X; ++x ) {
        for( int y = 0; y < MAPSIZE_Y; ++y ) {
            hash = ( hash ^ ( values[x][y] ? 1ull : 0ull ) ) * 1099511628211ull;
        }
    }
    return hash;
}
std::uint64_t hash_visibility( const cata::mdarray<lit_level, point_bub_ms> &values )
{
    std::uint64_t hash = 1469598103934665603ull;
    for( int x = 0; x < MAPSIZE_X; ++x ) {
        for( int y = 0; y < MAPSIZE_Y; ++y ) {
            hash = ( hash ^ static_cast<std::uint64_t>( static_cast<int>( values[x][y] ) ) ) *
                   1099511628211ull;
        }
    }
    return hash;
}
std::uint64_t hash_scene( const fp3d_snapshot::scene_snapshot &scene )
{
    std::uint64_t hash = 1469598103934665603ull;
    const auto mix = [&]( std::uint64_t value ) {
        hash = ( hash ^ value ) * 1099511628211ull;
    };
    for( const auto &tile : scene.cells ) {
        mix( static_cast<std::uint64_t>( std::hash<std::string> {}( tile.terrain ) ) );
        mix( static_cast<std::uint64_t>( tile.position.x() ) );
        mix( static_cast<std::uint64_t>( tile.position.y() ) );
        mix( static_cast<std::uint64_t>( tile.position.z() + 64 ) );
        mix( static_cast<std::uint64_t>( static_cast<int>( tile.kind ) ) );
        mix( static_cast<std::uint64_t>( static_cast<int>( tile.known ) ) );
        mix( ( tile.floor_present ? 1ull : 0ull ) | ( tile.ceiling_present ? 2ull : 0ull ) );
    }
    for( const auto &sprite : scene.sprites ) {
        mix( static_cast<std::uint64_t>( std::hash<std::string> {}( sprite.id ) ) );
    }
    return hash;
}
} // namespace


TEST_CASE( "fp3d_uniform_air_camera_capture_comparison", "[.][fp3d_air_profile]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    const ter_id air = ter_str_id( "t_open_air" ).id();
    for( int z = 1; z <= 5; ++z ) {
        for( int y = 0; y < here.getmapsize(); ++y ) {
            for( int x = 0; x < here.getmapsize(); ++x ) {
                submap *block = here.maptile_at( tripoint_bub_ms( x * SEEX, y * SEEY, z ) ).wrapped_submap();
                REQUIRE( block );
                *block = submap{};
                block->set_all_ter( air, true );
            }
        }
        here.invalidate_map_cache( z );
    }
    const auto flying = player + tripoint_rel_ms( 0, 1, 1 );
    const auto dirty_air = player + tripoint_rel_ms( 13, -1, 1 );
    const auto high_wall = player + tripoint_rel_ms( 18, 0, 4 );
    spawn_test_monster( "mon_bat", flying );
    here.add_field( dirty_air, field_type_str_id( "fd_smoke" ).id(), 2, 10_minutes );
    for( int z = 0; z <= 4; ++z ) {
        for( int y = -4; y <= 4; ++y ) {
            for( int x = 18; x <= 26; ++x ) {
                const bool wall = x == 18 || x == 26 || y == -4 || y == 4;
                here.ter_set( player + tripoint_rel_ms( x, y, z ),
                              ter_str_id( wall ? "t_wall" : "t_floor" ) );
            }
        }
    }
    here.ter_set( player + tripoint_rel_ms( 21, 0, 4 ), ter_str_id( "t_glass_roof" ) );
    here.ter_set( player + tripoint_rel_ms( 18, 0, 0 ), ter_str_id( "t_door_o" ) );
    REQUIRE( here.maptile_at( flying ).wrapped_submap()->is_uniform() );
    const char *report_path = std::getenv( "CDDA_FP3D_AIR_REPORT" );
    REQUIRE( report_path );
    std::ofstream report( report_path );
    REQUIRE( report.good() );
    report << "phase,overhead,step,ms,hash,cells,sprites,lights,interactions\n";
    const auto pos_digest = []( const tripoint_abs_ms &pos ) {
        return std::hash<tripoint_abs_ms> {}( pos );
    };
    std::array<std::vector<double>, 2> samples;
    for( int phase = 0; phase <= 1; ++phase ) {
        if( phase == 1 ) {
            here.ter_set( player + tripoint_rel_ms( 4, 1, 2 ), ter_str_id( "t_floor" ) );
            here.ter_set( player + tripoint_rel_ms( 4, 0, 2 ), ter_str_id( "t_wall" ) );
        }
        for( unsigned overhead = 0; overhead < 2; ++overhead ) {
            for( int step = 0; step < 14; ++step ) {
                you.setpos( here, player + tripoint_rel_ms( step % 3, 0, 0 ) );
                fp3d_snapshot::prepare_view( you, here );
                const auto rng_before = rng_get_engine();
                const auto scene = fp3d_snapshot::capture_camera( you, here, 5, 1, overhead != 0 );
                CHECK( rng_get_engine() == rng_before );
                REQUIRE( find_cell( scene, here.get_abs( high_wall ) ) );
                if( phase == 1 ) {
                    REQUIRE( find_cell( scene, here.get_abs( player + tripoint_rel_ms( 4, 0, 2 ) ) ) );
                }
                CHECK( std::any_of( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &sprite ) {
                    return sprite.position == here.get_abs( flying ) &&
                           sprite.kind == fp3d_snapshot::sprite_kind::monster;
                } ) );
                if( step ) {
                    samples[overhead].push_back( scene.capture_full_ms );
                }
                auto digest = hash_scene( scene );
                const auto mix = [&]( std::uint64_t v ) {
                    digest = ( digest ^ v ) * 1099511628211ull;
                };
                for( const auto &tile : scene.cells ) {
                    mix( tile.open_air | ( tile.cutaway_ceiling << 1 ) | ( tile.glass_ceiling << 2 ) |
                         ( tile.over_avatar_region << 3 ) | ( tile.open_structure_above << 4 ) );
                    if( tile.furniture ) {
                        mix( std::hash<std::string> {}( tile.furniture->id ) );
                    }
                }
                for( const auto &sprite : scene.sprites ) {
                    mix( pos_digest( sprite.position ) );
                    mix( static_cast<unsigned>( sprite.kind ) );
                }
                for( const auto &light : scene.lights ) {
                    mix( pos_digest( light.position ) );
                    mix( static_cast<unsigned>( light.kind ) );
                    mix( std::hash<std::string> {}( light.source ) );
                    mix( std::hash<float> {}( light.intensity ) );
                }
                for( const auto &pos : scene.interactable ) {
                    mix( pos_digest( pos ) );
                }
                for( const auto &pos : scene.weather.columns ) {
                    mix( pos_digest( pos ) );
                }
                report << phase << ',' << overhead << ',' << step << ',' << scene.capture_full_ms << ','
                       << digest << ',' << scene.cells.size() << ',' << scene.sprites.size() << ','
                       << scene.lights.size() << ',' << scene.interactable.size() << '\n';
            }
        }
    }
    for( unsigned overhead = 0; overhead < 2; ++overhead ) {
        auto &values = samples[overhead];
        std::sort( values.begin(), values.end() );
        WARN( "camera " << overhead << ": median=" << values[values.size() / 2] <<
              " ms, p95=" << values[( values.size() - 1 ) * 95 / 100] << " ms" );
    }
}

TEST_CASE( "fp3d_extra_storey_lightmap_only_costs_time", "[fp3d][multilevel][performance]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    for( int z = 1; z <= 3; ++z ) {
        for( int x = -4; x <= 4; ++x ) {
            here.ter_set( player + tripoint_rel_ms( x, -6, z ), ter_str_id( "t_wall" ) );
            here.ter_set( player + tripoint_rel_ms( x, 6, z ), ter_str_id( "t_floor" ) );
        }
        here.ter_set( player + tripoint_rel_ms( 0, 0, z ), ter_str_id( "t_floor" ) );
    }
    const auto invalidate_all = [&]() {
        for( int z = -OVERMAP_DEPTH; z <= OVERMAP_HEIGHT; ++z ) {
            here.invalidate_map_cache( z );
        }
        here.invalidate_visibility_cache();
    };
    // Same storey range prepare_view() walks. The upper lightmaps are only
    // generated when upper_lightmaps is true; the player layer and every level
    // below it always keep theirs.
    const auto prepare_like_view = [&]( bool upper_lightmaps ) {
        const auto p = you.pos_bub( here );
        here.build_map_cache( p.z() );
        for( int z = std::max( -OVERMAP_DEPTH, p.z() - fp3d_snapshot::below_for_storey( p.z() ) );
             z <= std::min( OVERMAP_HEIGHT, p.z() + fp3d_snapshot::render_above ); ++z ) {
            if( z == p.z() ) {
                continue;
            }
            here.build_map_cache( z, !upper_lightmaps && z > p.z() );
        }
        here.update_visibility_cache( p.z() );
    };
    const auto sweep = [&]() {
        std::vector<std::uint64_t> values;
        for( int z = std::max( -OVERMAP_DEPTH, player.z() - fp3d_snapshot::below_for_storey( player.z() ) );
             z <= std::min( OVERMAP_HEIGHT, player.z() + fp3d_snapshot::render_above ); ++z ) {
            const level_cache &cache = here.access_cache( z );
            values.push_back( hash_floats( cache.seen_cache ) );
            values.push_back( hash_floats( cache.camera_cache ) );
            values.push_back( hash_floats( cache.vision_transparency_cache ) );
            values.push_back( hash_floats( cache.transparency_cache ) );
            values.push_back( hash_bools( cache.floor_cache ) );
            values.push_back( hash_bools( cache.outside_cache ) );
            values.push_back( hash_visibility( cache.visibility_cache ) );
        }
        return values;
    };
    const auto measure = [&]( bool upper_lightmaps ) {
        invalidate_all();
        const auto started = std::chrono::steady_clock::now();
        prepare_like_view( upper_lightmaps );
        return std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - started ).count();
    };
    // Cold passes first: definitions and caches are identical in both arms.
    const double cold_with = measure( true );
    const double cold_without = measure( false );
    // Steady state is the per-step case: caches are clean, only lightmaps are
    // regenerated if they are generated at all.
    const auto steady = [&]( bool upper_lightmaps ) {
        const auto started = std::chrono::steady_clock::now();
        prepare_like_view( upper_lightmaps );
        return std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - started ).count();
    };
    double warm_with = 0;
    double warm_without = 0;
    for( int pass = 0; pass < 5; ++pass ) {
        warm_with += steady( true );
        warm_without += steady( false );
    }
    WARN( "extra storeys: cold " << cold_with << " ms with lightmaps / " << cold_without
          << " ms without; steady state " << warm_with / 5 << " ms / " << warm_without / 5 << " ms" );
    // The only thing the upper lightmaps may cost is time: every cache the 3D
    // scene and the native visibility rules read must stay byte-identical.
    invalidate_all();
    prepare_like_view( true );
    const auto with = sweep();
    const auto scene_with = fp3d_snapshot::capture( you, here );
    invalidate_all();
    prepare_like_view( false );
    const auto without = sweep();
    const auto scene_without = fp3d_snapshot::capture( you, here );
    REQUIRE( with.size() == without.size() );
    CHECK( with == without );
    CHECK( hash_scene( scene_with ) == hash_scene( scene_without ) );
    CHECK( scene_with.cells.size() == scene_without.cells.size() );
}


TEST_CASE( "fp3d_lower_storey_lightmaps_match_full_map_cache",
           "[fp3d][multilevel][performance]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto ground = you.pos_bub( here );
    const auto player = ground + tripoint_rel_ms( 0, 0, 1 );
    const auto door = ground + tripoint_rel_ms( 0, -3, 0 );
    REQUIRE( here.add_vehicle( vproto_id( "bus" ), ground + tripoint_rel_ms( 8, 3, 0 ),
                               0_degrees, 100, 0 ) );
    for( int x = -4; x <= 4; ++x ) {
        for( int y = -4; y <= 4; ++y ) {
            REQUIRE( here.ter_set( ground + tripoint_rel_ms( x, y, 1 ), ter_str_id( "t_floor" ) ) );
        }
        REQUIRE( here.ter_set( ground + tripoint_rel_ms( x, -3, 0 ), ter_str_id( "t_wall" ) ) );
    }
    REQUIRE( here.ter_set( door, ter_str_id( "t_door_c" ) ) );
    here.add_field( ground + tripoint_rel_ms( 0, 1, 0 ), field_type_str_id( "fd_fire" ).id(), 2,
                    10_minutes );
    here.add_field( player + tripoint_rel_ms( 2, 1, 0 ), field_type_str_id( "fd_fire" ).id(), 1,
                    10_minutes );
    you.setpos( here, player );
    const int low = std::max( -OVERMAP_DEPTH, player.z() - fp3d_snapshot::below_for_storey( player.z() ) );

    const auto hashes = [&]() {
        std::vector<std::uint64_t> result;
        for( int z = low; z <= player.z() + 1; ++z ) {
            const level_cache &cache = here.access_cache( z );
            std::uint64_t light = 1469598103934665603ull;
            for( int x = 0; x < MAPSIZE_X; ++x ) {
                for( int y = 0; y < MAPSIZE_Y; ++y ) {
                    for( float value : cache.lm[x][y].values ) {
                        std::uint32_t bits;
                        std::memcpy( &bits, &value, sizeof( bits ) );
                        light = ( light ^ bits ) * 1099511628211ull;
                    }
                }
            }
            result.push_back( light );
            result.push_back( hash_floats( cache.sm ) );
            result.push_back( hash_floats( cache.seen_cache ) );
            result.push_back( hash_floats( cache.camera_cache ) );
            result.push_back( hash_floats( cache.transparency_cache ) );
            result.push_back( hash_floats( cache.vision_transparency_cache ) );
            result.push_back( hash_bools( cache.floor_cache ) );
            result.push_back( hash_bools( cache.outside_cache ) );
        }
        result.push_back( hash_visibility( here.access_cache( player.z() ).visibility_cache ) );
        return result;
    };
    const auto reset = [&]() {
        for( int z = -OVERMAP_DEPTH; z <= OVERMAP_HEIGHT; ++z ) {
            here.invalidate_map_cache( z );
        }
        here.invalidate_visibility_cache();
    };
    const auto legacy_lighting_ms = [&]() {
        const auto start = std::chrono::steady_clock::now();
        here.build_map_cache( player.z() );
        for( int z = low; z < player.z(); ++z ) {
            here.build_map_cache( z );
        }
        return std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - start ).count();
    };
    const auto compare = [&]( bool optimized_first ) {
        const auto capture_legacy = [&]() {
            reset();
            legacy_lighting_ms();
            here.update_visibility_cache( player.z(), false );
            return hashes();
        };
        const auto capture_optimized = [&]() {
            reset();
            const auto timing = fp3d_snapshot::prepare_view( you, here );
            CHECK( timing.extra_layer_calls == player.z() - low );
            return hashes();
        };
        const auto first = optimized_first ? capture_optimized() : capture_legacy();
        const auto second = optimized_first ? capture_legacy() : capture_optimized();
        CHECK( first == second );
        return first;
    };
    const auto closed = compare( false );
    REQUIRE( here.ter_set( door, ter_str_id( "t_door_o" ) ) );
    REQUIRE( here.ter_set( player + tripoint_rel_ms( 0, -1, 0 ), ter_str_id( "t_open_air" ) ) );
    const auto open = compare( true );
    CHECK( closed != open );

    constexpr int samples = 32;
    double legacy = 0;
    double optimized = 0;
    for( int i = 0; i < samples; ++i ) {
        if( i % 2 == 0 ) {
            legacy += legacy_lighting_ms();
        }
        const auto timing = fp3d_snapshot::prepare_view( you, here );
        optimized += timing.player_layer_ms + timing.extra_layers_ms;
        if( i % 2 != 0 ) {
            legacy += legacy_lighting_ms();
        }
    }
    WARN( "lower storey map + lighting preparation: old " << legacy / samples << " ms, new "
          << optimized / samples << " ms across " << samples << " warm runs" );
}

TEST_CASE( "fp3d_upper_storey_map_cache_calls_are_redundant", "[fp3d][multilevel][performance]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    for( int z = 1; z <= 3; ++z ) {
        for( int x = -4; x <= 4; ++x ) {
            here.ter_set( player + tripoint_rel_ms( x, -6, z ), ter_str_id( "t_wall" ) );
            here.ter_set( player + tripoint_rel_ms( x, 6, z ), ter_str_id( "t_floor" ) );
        }
        here.ter_set( player + tripoint_rel_ms( 0, 0, z ), ter_str_id( "t_floor" ) );
    }
    const auto invalidate_all = [&]() {
        for( int z = -OVERMAP_DEPTH; z <= OVERMAP_HEIGHT; ++z ) {
            here.invalidate_map_cache( z );
        }
        here.invalidate_visibility_cache();
    };
    // upper_calls == true reproduces the old per-storey build_map_cache() loop;
    // false is what prepare_view() does now: the player-layer call already
    // sweeps every z-level's caches and fills the LOS of all of them, so the
    // upper storeys need no call at all once their lightmap is skipped.
    const auto prepare_like_view = [&]( bool upper_calls ) {
        const auto p = you.pos_bub( here );
        here.build_map_cache( p.z() );
        const int lowest = std::max( -OVERMAP_DEPTH, p.z() - fp3d_snapshot::below_for_storey( p.z() ) );
        for( int z = lowest; z < p.z(); ++z ) {
            here.build_map_cache( z );
        }
        if( upper_calls ) {
            for( int z = p.z() + 1;
                 z <= std::min( OVERMAP_HEIGHT, p.z() + fp3d_snapshot::render_above ); ++z ) {
                here.build_map_cache( z, true );
            }
        }
        here.update_visibility_cache( p.z() );
    };
    const auto sweep = [&]() {
        std::vector<std::uint64_t> values;
        for( int z = std::max( -OVERMAP_DEPTH, player.z() - fp3d_snapshot::below_for_storey( player.z() ) );
             z <= std::min( OVERMAP_HEIGHT, player.z() + fp3d_snapshot::render_above ); ++z ) {
            const level_cache &cache = here.access_cache( z );
            values.push_back( hash_floats( cache.seen_cache ) );
            values.push_back( hash_floats( cache.camera_cache ) );
            values.push_back( hash_floats( cache.vision_transparency_cache ) );
            values.push_back( hash_floats( cache.transparency_cache ) );
            values.push_back( hash_bools( cache.floor_cache ) );
            values.push_back( hash_bools( cache.outside_cache ) );
            values.push_back( hash_visibility( cache.visibility_cache ) );
        }
        return values;
    };
    const auto measure = [&]( bool upper_calls ) {
        invalidate_all();
        const auto started = std::chrono::steady_clock::now();
        prepare_like_view( upper_calls );
        return std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - started ).count();
    };
    const double cold_with = measure( true );
    const double cold_without = measure( false );
    double warm_with = 0;
    double warm_without = 0;
    for( int pass = 0; pass < 5; ++pass ) {
        const auto steady = [&]( bool upper_calls ) {
            const auto started = std::chrono::steady_clock::now();
            prepare_like_view( upper_calls );
            return std::chrono::duration<double, std::milli>(
                       std::chrono::steady_clock::now() - started ).count();
        };
        warm_with += steady( true );
        warm_without += steady( false );
    }
    WARN( "upper storey calls: cold " << cold_with << " ms with / " << cold_without << " ms without; steady "
          << warm_with / 5 << " ms / " << warm_without / 5 << " ms" );
    invalidate_all();
    prepare_like_view( true );
    const auto with = sweep();
    const auto scene_with = fp3d_snapshot::capture( you, here );
    invalidate_all();
    prepare_like_view( false );
    const auto without = sweep();
    const auto scene_without = fp3d_snapshot::capture( you, here );
    REQUIRE( with.size() == without.size() );
    CHECK( with == without );
    CHECK( hash_scene( scene_with ) == hash_scene( scene_without ) );
    CHECK( scene_with.cells.size() == scene_without.cells.size() );
}

TEST_CASE( "fp3d_capture_cell_loop_costs", "[fp3d][performance]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    // Same domain the capture walks: (2*radius+1)^2 per storey, render_above+1
    // storeys above and below_for_storey below.
    const int lowest = std::max( -OVERMAP_DEPTH, player.z() - fp3d_snapshot::below_for_storey( player.z() ) );
    const int highest = std::min( OVERMAP_HEIGHT, player.z() + fp3d_snapshot::render_above );
    const int radius = fp3d_snapshot::radius;
    long long sink = 0;
    const auto walk = [&]( const char *name, const std::function<void( const tripoint_bub_ms & )> &body ) {
        const auto started = std::chrono::steady_clock::now();
        for( int z = lowest; z <= highest; ++z ) {
            for( int dy = -radius; dy <= radius; ++dy ) {
                for( int dx = -radius; dx <= radius; ++dx ) {
                    const tripoint_bub_ms p = player + tripoint_rel_ms( dx, dy, z - player.z() );
                    if( !here.inbounds( p ) ) {
                        continue;
                    }
                    body( p );
                }
            }
        }
        const double ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - started ).count();
        WARN( "cell loop " << name << ": " << ms << " ms, sink=" << sink );
        return ms;
    };
    // warm the map caches so every variant sees the same prepared state
    here.build_map_cache( player.z() );
    for( int z = lowest; z < player.z(); ++z ) {
        here.build_map_cache( z );
    }
    here.update_visibility_cache( player.z(), false );
    const double bare = walk( "bare", [&]( const tripoint_bub_ms & ) {
        ++sink;
    } );
    const double memory = walk( "with get_memorized_tile", [&]( const tripoint_bub_ms &p ) {
        sink += static_cast<long long>(
                    you.get_memorized_tile( here.get_abs( p ) ).get_ter_id().size() );
    } );
    const double terrain = walk( "with ter().id()", [&]( const tripoint_bub_ms &p ) {
        sink += static_cast<long long>( here.ter( p ).id().str().size() );
    } );
    const double furniture = walk( "with furn().id()", [&]( const tripoint_bub_ms &p ) {
        sink += static_cast<long long>( here.furn( p ).id().str().size() );
    } );
    const double floor_flags = walk( "with has_floor/is_open_air/is_outside", [&]( const tripoint_bub_ms &p ) {
        sink += here.has_floor( p ) + here.is_open_air( p ) + here.is_outside( p );
    } );
    WARN( "cell loop deltas: memory=" << memory - bare << " ms, ter.id=" << terrain - bare
          << " ms, furn.id=" << furniture - bare << " ms, flags=" << floor_flags - bare << " ms" );
    CHECK( sink > 0 );
}

TEST_CASE( "fp3d_3d_prepare_only_needs_the_player_visibility_cache", "[fp3d][multilevel][performance]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    for( int z = 1; z <= 2; ++z ) {
        for( int x = -3; x <= 3; ++x ) {
            here.ter_set( player + tripoint_rel_ms( x, -5, z ), ter_str_id( "t_wall" ) );
            here.ter_set( player + tripoint_rel_ms( x, 5, z ), ter_str_id( "t_floor" ) );
        }
        here.ter_set( player + tripoint_rel_ms( 0, 0, z ), ter_str_id( "t_floor" ) );
    }
    const auto invalidate_all = [&]() {
        for( int z = -OVERMAP_DEPTH; z <= OVERMAP_HEIGHT; ++z ) {
            here.invalidate_map_cache( z );
        }
        here.invalidate_visibility_cache();
    };
    // The 3D path skips the native 2D map draw, so it only needs the player's
    // own visibility cache; the native recursive default additionally refreshes
    // every storey below within fov_3d_z_range (what the 2D isometric renderer
    // reads).
    const auto prepare = [&]( bool lower_levels ) {
        const auto p = you.pos_bub( here );
        here.build_map_cache( p.z() );
        const int lowest = std::max( -OVERMAP_DEPTH, p.z() - fp3d_snapshot::below_for_storey( p.z() ) );
        for( int z = lowest; z < p.z(); ++z ) {
            here.build_map_cache( z );
        }
        here.update_visibility_cache( p.z(), lower_levels );
    };
    const auto time_prepare = [&]( bool lower_levels ) {
        invalidate_all();
        const auto started = std::chrono::steady_clock::now();
        prepare( lower_levels );
        return std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - started ).count();
    };
    double with_lower = 0;
    double without_lower = 0;
    for( int pass = 0; pass < 3; ++pass ) {
        with_lower += time_prepare( true );
        without_lower += time_prepare( false );
    }
    WARN( "player-only visibility cache: " << with_lower / 3 << " ms with lower storeys / "
          << without_lower / 3 << " ms without" );
    const auto other_cache_hashes = [&]() {
        std::vector<std::uint64_t> values;
        for( int z = std::max( -OVERMAP_DEPTH, player.z() - fp3d_snapshot::below_for_storey( player.z() ) );
             z <= std::min( OVERMAP_HEIGHT, player.z() + fp3d_snapshot::render_above ); ++z ) {
            const level_cache &cache = here.access_cache( z );
            values.push_back( hash_floats( cache.seen_cache ) );
            values.push_back( hash_floats( cache.camera_cache ) );
            values.push_back( hash_floats( cache.vision_transparency_cache ) );
            values.push_back( hash_floats( cache.transparency_cache ) );
            values.push_back( hash_bools( cache.floor_cache ) );
            values.push_back( hash_bools( cache.outside_cache ) );
        }
        return values;
    };
    invalidate_all();
    prepare( true );
    const std::uint64_t player_recursive = hash_visibility( here.access_cache( player.z() ).visibility_cache );
    const auto other_recursive = other_cache_hashes();
    const auto scene_recursive = fp3d_snapshot::capture( you, here );
    invalidate_all();
    prepare( false );
    const std::uint64_t player_only = hash_visibility( here.access_cache( player.z() ).visibility_cache );
    const auto other_player_only = other_cache_hashes();
    const auto scene_player_only = fp3d_snapshot::capture( you, here );
    CHECK( player_recursive == player_only );
    REQUIRE( other_recursive.size() == other_player_only.size() );
    CHECK( other_recursive == other_player_only );
    CHECK( hash_scene( scene_recursive ) == hash_scene( scene_player_only ) );
    CHECK( scene_recursive.cells.size() == scene_player_only.cells.size() );
}

TEST_CASE( "fp3d_fast_perception_retains_native_aiming_and_wall_obstruction",
           "[fp3d][vision][performance]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    for( int y = -12; y <= 12; ++y ) {
        here.ter_set( player + tripoint_rel_ms( 5, y, 0 ), ter_str_id( "t_wall" ) );
    }
    item weapon( itype_id( "glock_19" ) );
    REQUIRE( you.wield( weapon ) );
    you.last_target_pos = here.get_abs( player + tripoint_rel_ms( 0, -30, 0 ) );
    for( int recoil : { static_cast<int>( MAX_RECOIL ), 0 } ) {
        you.recoil = recoil;
        you.rebuild_aim_cache();
        fp3d_snapshot::prepare_view( you, here );
        const auto scene = fp3d_snapshot::capture( you, here, 0, 0 );
        std::unordered_map<tripoint_abs_ms, bool> visible;
        for( const auto &tile : scene.cells ) {
            visible.emplace( tile.position, tile.known == fp3d_snapshot::knowledge::visible &&
                             !tile.exterior_only );
        }
        const auto &cache = here.access_cache( player.z() );
        unsigned mismatches = 0;
        for( int y = -fp3d_snapshot::radius; y <= fp3d_snapshot::radius; ++y ) {
            for( int x = -fp3d_snapshot::radius; x <= fp3d_snapshot::radius; ++x ) {
                const auto p = player + tripoint_rel_ms( x, y, 0 );
                if( !here.inbounds( p ) ) { continue; }
                const auto found = visible.find( here.get_abs( p ) );
                const bool captured = found != visible.end() && found->second;
                const bool expected = !map::apparent_light_helper( cache, p ).obstructed;
                mismatches += captured != expected;
            }
        }
        INFO( "recoil=" << recoil );
        CHECK( mismatches == 0 );
    }
}

TEST_CASE( "fp3d_window_states_and_hidden_memory", "[fp3d][windows]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here ) + tripoint_rel_ms::east;
    using pane = fp3d_snapshot::window_pane;
    for( const auto &entry : std::vector<std::pair<std::string, pane>> {
    { "t_window", pane::glazed }, { "t_window_open", pane::opening },
    { "t_window_frame", pane::opening }, { "t_curtains", pane::covered },
    { "t_window_boarded", pane::covered }, { "t_window_empty_curtains_open", pane::opening }
} ) {
        REQUIRE( here.ter_set( p, ter_str_id( entry.first ) ) );
        refresh_vision( here, you.posz() );
        const auto scene = fp3d_snapshot::capture( you, here );
        const auto *window = find_cell( scene, here.get_abs( p ) );
        INFO( entry.first );
        REQUIRE( window );
        CHECK( window->kind == fp3d_snapshot::terrain_kind::window );
        CHECK( window->pane == entry.second );
    }
    for( int y = -12; y <= 12; ++y ) {
        here.ter_set( p + tripoint_rel_ms( 0, y, 0 ), ter_str_id( "t_wall" ) );
    }
    const auto hidden = p + tripoint_rel_ms::east;
    REQUIRE( here.ter_set( hidden, ter_str_id( "t_window_open" ) ) );
    you.memorize_terrain( here.get_abs( hidden ), "t_window", 0, 0 );
    refresh_vision( here, you.posz() );
    REQUIRE_FALSE( you.sees( here, hidden ) );
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto *window = find_cell( scene, here.get_abs( hidden ) );
    REQUIRE( window );
    CHECK( window->known == fp3d_snapshot::knowledge::remembered );
    CHECK( window->pane == pane::glazed );
}

TEST_CASE( "fp3d_visible_outdoors_supplies_window_sky", "[fp3d][windows]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto p = you.pos_bub( here );
    for( int x = -2; x <= 2; ++x ) {
        for( int y = -2; y <= 2; ++y ) {
            here.ter_set( p + tripoint_rel_ms( x, y, 0 ), ter_str_id( "t_floor" ) );
            if( std::abs( x ) == 2 || std::abs( y ) == 2 ) {
                here.ter_set( p + tripoint_rel_ms( x, y, 0 ), ter_str_id( "t_wall" ) );
            }
        }
    }
    const auto window = p + tripoint_rel_ms( 0, -2, 0 );
    here.ter_set( window, ter_str_id( "t_window" ) );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE_FALSE( here.is_outside( p ) );
    const auto exterior = p + tripoint_rel_ms( 0, -5, 0 );
    REQUIRE( you.sees( here, exterior ) );
    CHECK( fp3d_snapshot::capture( you, here ).sky.visible );
    here.ter_set( window, ter_str_id( "t_curtains" ) );
    refresh_vision( here, you.posz() );
    REQUIRE_FALSE( you.sees( here, exterior ) );
    CHECK_FALSE( fp3d_snapshot::capture( you, here ).sky.visible );

    // The native peek temporarily places the avatar in the window square.
    you.setpos( here, window, false );
    fp3d_snapshot::prepare_view( you, here );
    const auto peeking = fp3d_snapshot::capture_camera_reusing( you, here, nullptr, 1, 0,
                         true, true, true );
    CHECK( peeking.origin == here.get_abs( window ) );
    CHECK( std::any_of( peeking.sprites.begin(), peeking.sprites.end(), [&]( const auto &sprite ) {
        return sprite.is_avatar && sprite.position == here.get_abs( window );
    } ) );
    const auto *outside = find_cell( peeking, here.get_abs( exterior ) );
    REQUIRE( outside );
    CHECK( outside->known == fp3d_snapshot::knowledge::visible );
    CHECK( here.ter( window ).id() == ter_str_id( "t_curtains" ) );
    you.setpos( here, p, false );
}
TEST_CASE( "fp3d_dark_indoor_surfaces_and_contents_remain_visible", "[fp3d][multilevel]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    for( int y = -8; y <= 8; ++y ) {
        for( int x = -8; x <= 8; ++x ) {
            const auto p = origin + tripoint_rel_ms( x, y, 0 );
            here.ter_set( p, ter_str_id( std::abs( x ) == 8 || std::abs( y ) == 8 ? "t_wall" : "t_floor" ) );
            here.ter_set( p + tripoint_rel_ms::above, ter_str_id( "t_floor" ) );
        }
    }
    const auto target = origin + tripoint_rel_ms( 0, -6, 0 );
    here.add_item_or_charges( target, item( itype_id( "rock" ) ) );
    refresh_vision( here, origin.z() + 1 );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE_FALSE( here.is_outside( target ) );
    REQUIRE_FALSE( you.sees( here, target ) );
    const auto before = rng_get_engine();
    const auto scene = fp3d_snapshot::capture( you, here );
    const auto *surface = find_cell( scene, here.get_abs( target ) );
    REQUIRE( surface );
    CHECK( surface->floor_present );
    CHECK( surface->ceiling_present );
    CHECK_FALSE( surface->exterior_only );
    const auto wall_position = origin + tripoint_rel_ms( 0, -8, 0 );
    const auto *wall = find_cell( scene, here.get_abs( wall_position ) );
    REQUIRE( wall );
    CHECK( wall->kind == fp3d_snapshot::terrain_kind::wall );

    CHECK( std::any_of( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &sprite ) {
        return sprite.position == here.get_abs( target ) && sprite.id == "rock";
    } ) );
    CHECK( rng_get_engine() == before );
}

TEST_CASE( "fp3d_overhead_drag_lifts_hidden_structure_without_revealing_entities",
           "[fp3d][snapshot][overhead]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto player = you.pos_bub( here );
    const auto door_side = player + tripoint_rel_ms( 0, -2, 0 );
    const auto room_tile = door_side + tripoint_rel_ms::north;
    const auto partition = room_tile + tripoint_rel_ms::north;
    const auto deeper_tile = partition + tripoint_rel_ms::north;
    for( int y = -6; y <= -2; ++y ) {
        for( int x = -2; x <= 2; ++x ) {
            const auto p = player + tripoint_rel_ms( x, y, 0 );
            const bool wall = std::abs( x ) == 2 || y == -6 || y == -2 || y == -4;
            here.ter_set( p, ter_str_id( wall ? "t_wall" : "t_floor" ) );
            here.ter_set( p + tripoint_rel_ms::above, ter_str_id( "t_floor" ) );
        }
    }
    const auto room = here.get_abs( room_tile );
    const auto roof = here.get_abs( room_tile + tripoint_rel_ms::above );
    const auto deeper_roof = here.get_abs( deeper_tile + tripoint_rel_ms::above );
    const auto capture = [&]( bool reveal ) {
        fp3d_snapshot::prepare_view( you, here );
        return fp3d_snapshot::capture_camera_reusing( you, here, nullptr, 2, 0, true, false, false,
                reveal ? std::optional<tripoint_abs_ms>( room ) : std::nullopt );
    };
    here.ter_set( door_side, ter_str_id( "t_window" ) );
    here.ter_set( partition, ter_str_id( "t_wall_glass" ) );
    here.add_field( deeper_tile, fd_fire, 1 );
    spawn_test_monster( "mon_zombie", deeper_tile, false );
    here.add_item_or_charges( deeper_tile, item( itype_id( "rock" ) ) );
    const auto remembered = you.get_memorized_tile( here.get_abs( deeper_tile ) ).get_ter_id();
    const auto ordinary = capture( false );
    REQUIRE( you.sees( here, room_tile ) );
    REQUIRE( you.sees( here, deeper_tile ) );
    REQUIRE( find_cell( ordinary, roof ) );
    REQUIRE( find_cell( ordinary, deeper_roof ) );
    const auto open = capture( true );
    CHECK_FALSE( find_cell( open, roof ) );
    CHECK( find_cell( open, deeper_roof ) );
    REQUIRE( find_cell( open, room ) );
    CHECK( fp3d_snapshot::cutaway_column( open, *find_cell( open, room ) ) );

    here.ter_set( partition, ter_str_id( "t_wall" ) );
    const auto inner_wall = capture( true );
    CHECK_FALSE( find_cell( inner_wall, roof ) );
    CHECK( find_cell( inner_wall, deeper_roof ) );
    CHECK( std::none_of( inner_wall.sprites.begin(), inner_wall.sprites.end(), [&]( const auto &sprite ) {
        return sprite.position == here.get_abs( deeper_tile );
    } ) );
    CHECK( you.get_memorized_tile( here.get_abs( deeper_tile ) ).get_ter_id() == remembered );

    here.ter_set( door_side, ter_str_id( "t_curtains" ) );
    const auto obstructed = capture( true );
    CHECK_FALSE( you.sees( here, room_tile ) );
    REQUIRE( obstructed.pointer_room );
    CHECK_FALSE( find_cell( obstructed, roof ) );
    CHECK( find_cell( obstructed, deeper_roof ) );
    CHECK( std::none_of( obstructed.sprites.begin(), obstructed.sprites.end(), [&]( const auto &sprite ) {
        return sprite.position == room || sprite.position == here.get_abs( deeper_tile );
    } ) );
    CHECK( you.get_memorized_tile( here.get_abs( deeper_tile ) ).get_ter_id() == remembered );
}

TEST_CASE( "fp3d_overhead_capture_lifts_only_the_avatar_room_ceiling",
           "[fp3d][snapshot][overhead]" )
{
    prepare_scene();
    avatar &you = get_avatar();
    map &here = get_map();
    const auto origin = you.pos_bub( here );
    // The closed room has no outdoor LOS; supply a remembered neighbour so
    // the assertions below actually exercise geometry outside the cut region.
    you.memorize_terrain( here.get_abs( origin + tripoint_rel_ms( 5, 0, 0 ) ),
                          "t_pavement", 0, 0 );
    // One closed room around the avatar, with a real floor above it. The
    // overhead camera has to look into this room from above, so the capture is
    // asked to lift exactly this region's overhead boundary.
    for( int y = -2; y <= 2; ++y ) {
        for( int x = -2; x <= 2; ++x ) {
            const auto p = origin + tripoint_rel_ms( x, y, 0 );
            const bool wall = std::abs( x ) == 2 || std::abs( y ) == 2;
            here.ter_set( p, ter_str_id( wall ? "t_wall" : "t_floor" ) );
            here.ter_set( p + tripoint_rel_ms::above, ter_str_id( "t_floor" ) );
        }
    }
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE_FALSE( here.is_outside( origin ) );
    const auto eye_view = fp3d_snapshot::capture( you, here, fp3d_snapshot::render_above,
                           fp3d_snapshot::render_below, false );
    const auto *room = find_cell( eye_view, here.get_abs( origin ) );
    REQUIRE( room );
    // The interior region is reported even for the eye camera; only the cut is
    // view dependent. Nothing about perception changed.
    CHECK( room->over_avatar_region );
    CHECK( room->known == fp3d_snapshot::knowledge::visible );
    CHECK( room->ceiling_present );

    const auto cut = fp3d_snapshot::capture( you, here, fp3d_snapshot::render_above,
                     fp3d_snapshot::render_below, true );
    const auto *cut_room = find_cell( cut, here.get_abs( origin ) );
    REQUIRE( cut_room );
    CHECK( cut_room->over_avatar_region );
    CHECK( cut_room->known == fp3d_snapshot::knowledge::visible );
    CHECK_FALSE( cut_room->ceiling_present );
    CHECK( cut_room->cutaway_ceiling );
    // Floor and walls of the floor the avatar stands on are never removed; the
    // cut is not "delete everything above z", it is this region's boundary.
    CHECK( cut_room->kind == fp3d_snapshot::terrain_kind::floor );
    CHECK( cut_room->floor_present );
    for( const auto &tile : cut.cells ) {
        if( tile.over_avatar_region && tile.position.z() > cut.origin.z() ) {
            FAIL( "the overhead cut kept an overhead cell of the avatar's region" );
        }
    }
    CHECK( cut.cells.size() <= eye_view.cells.size() );
    // The cut is surgical: every cell it removed belongs to the avatar's own
    // region above its own storey, and every cell it kept outside that region is
    // byte-for-byte the same knowledge the eye camera produced. No neighbouring
    // building, room or remembered tile is touched.
    size_t removed = 0;
    for( const auto &tile : eye_view.cells ) {
        const bool kept = std::any_of( cut.cells.begin(), cut.cells.end(), [&]( const auto & other ) {
            return other.position == tile.position;
        } );
        if( kept ) {
            continue;
        }
        ++removed;
        CHECK( tile.over_avatar_region );
        CHECK( tile.position.z() > eye_view.origin.z() );
    }
    size_t outside_region = 0;
    for( const auto &tile : cut.cells ) {
        if( tile.over_avatar_region ) {
            continue;
        }
        ++outside_region;
        const auto *before = find_cell( eye_view, tile.position );
        REQUIRE( before );
        CHECK( before->terrain == tile.terrain );
        CHECK( before->kind == tile.kind );
        CHECK( before->known == tile.known );
        CHECK( before->ceiling_present == tile.ceiling_present );
        CHECK( before->exterior_only == tile.exterior_only );
    }
    CHECK( outside_region > 0 );

    // The avatar's own tile sprite exists for the overhead drawer only.
    const auto avatar_sprite = std::find_if( cut.sprites.begin(), cut.sprites.end(),
    [&]( const auto & sprite ) {
        return sprite.is_avatar;
    } );
    REQUIRE( avatar_sprite != cut.sprites.end() );
    CHECK( avatar_sprite->position == cut.origin );
    CHECK( avatar_sprite->id == ( you.male ? "player_male" : "player_female" ) );
    // It is not a second creature: nothing in the snapshot can be attacked as
    // the avatar's own body.
    CHECK( std::count_if( cut.sprites.begin(), cut.sprites.end(), []( const auto & sprite ) {
        return sprite.is_avatar;
    } ) == 1 );
}

TEST_CASE( "fp3d_natural_ground_connections_follow_captured_neighbours", "[fp3d][ground_terrain]" )
{
    const std::array<tripoint_rel_ms, 4> dirs{ tripoint_rel_ms::south,
        tripoint_rel_ms::east, tripoint_rel_ms::west, tripoint_rel_ms::north };
    for( const std::string id : { "t_grass", "t_grass_long", "t_grass_dead", "t_dirt", "t_sand", "t_moss" } ) {
        for( int mask = 0; mask < 16; ++mask ) {
            CAPTURE( id, mask );
            fp3d_snapshot::scene_snapshot scene;
            fp3d_snapshot::cell tile;
            tile.terrain = id;
            tile.position = tripoint_abs_ms::zero;
            scene.cells.push_back( tile );
            for( int i = 0; i < 4; ++i ) {
                if( mask & ( 1 << i ) ) {
                    tile.position = tripoint_abs_ms::zero + dirs[i];
                    tile.known = fp3d_snapshot::knowledge::remembered;
                    scene.cells.push_back( tile );
                }
            }
            fp3d_snapshot::connect_ground_terrain( scene );
            CHECK( scene.cells.front().ground_connections == mask );
            auto previous = scene;
            const auto before = fp3d_materials::terrain_key( scene.cells.front() );
            scene.cells.front().ground_connections ^= 1;
            CHECK( fp3d_materials::terrain_key( scene.cells.front() ) != before );
            previous.geometry_generation = 1234;
            fp3d_snapshot::reuse_geometry( scene, &previous );
            CHECK( scene.geometry_generation != 1234 );
        }
    }
    fp3d_snapshot::scene_snapshot scene;
    fp3d_snapshot::cell tile;
    tile.terrain = "t_grass";
    tile.position = tripoint_abs_ms::zero;
    scene.cells.push_back( tile );
    tile.position += tripoint_rel_ms::east;
    tile.terrain = "t_grass_long";
    scene.cells.push_back( tile );
    tile.position = tripoint_abs_ms::zero + tripoint_rel_ms::above;
    tile.terrain = "t_grass";
    scene.cells.push_back( tile );
    fp3d_snapshot::connect_ground_terrain( scene );
    CHECK( scene.cells.front().ground_connections == 0 );
    scene.cells.back().terrain = "t_floor";
    fp3d_snapshot::connect_ground_terrain( scene );
    CHECK( scene.cells.back().ground_connections == -1 );
}

TEST_CASE( "fp3d_shore_connects_water_depths_without_connecting_to_land", "[fp3d][ground_terrain]" )
{
    using namespace fp3d_snapshot;
    scene_snapshot scene;
    scene.origin = tripoint_abs_ms::zero;
    cell shallow;
    shallow.position = scene.origin;
    shallow.terrain = "t_water_sh";
    cell deep = shallow;
    deep.position += tripoint_rel_ms::east;
    deep.terrain = "t_water_dp";
    deep.floor_present = false;
    deep.known = knowledge::remembered;
    cell land = shallow;
    land.position += tripoint_rel_ms::south;
    land.terrain = "t_grass";
    cell upstairs = shallow;
    upstairs.position += tripoint_rel_ms::north + tripoint_rel_ms::above;
    cell volume = shallow;
    volume.position += tripoint_rel_ms::west;
    volume.terrain = "modded_water_volume";
    volume.water = water_traits{ water_depth::deep, false, false, false, true };
    scene.cells = { shallow, deep, land, upstairs, volume };
    connect_ground_terrain( scene );
    CHECK( scene.cells[0].ground_connections == 2 );
    CHECK( scene.cells[1].ground_connections == 4 );
    CHECK( scene.cells[2].ground_connections == 0 );
    CHECK( scene.cells[3].ground_connections == 0 );
    CHECK( scene.cells[4].ground_connections == -1 );
    const cell flooded_floor = [&]() {
        cell tile = upstairs;
        tile.terrain = "modded_flood";
        tile.floor_present = false;
        tile.water = water_traits{ water_depth::shallow };
        return tile;
    }();
    CHECK( fp3d_scene::upper_floor_owns_cap( &flooded_floor ) );
    CHECK( fp3d_materials::terrain_key( scene.cells[0] ) == "$ground:2:t_water_sh" );
}

#endif

TEST_CASE( "fp3d_pointer_room_switch_restores_roofs_and_preserves_storeys",
           "[fp3d][snapshot][overhead][cutaway]" )
{
    prepare_scene();
    auto &you = get_avatar();
    auto &here = get_map();
    const int z = GENERATE( 0, 1, 4 );
    here.ter_set( tripoint_bub_ms( 65, 65, z ), ter_str_id( "t_pavement" ) );
    you.setpos( here, tripoint_bub_ms( 65, 65, z ) );
    const auto player = you.pos_bub( here );
    here.ter_set( player, ter_str_id( "t_pavement" ) );
    for( int dy = -5; dy <= -1; ++dy ) {
        for( int dx = -4; dx <= 4; ++dx ) {
            const auto p = player + tripoint_rel_ms( dx, dy, 0 );
            const bool wall = dx == -4 || dx == 4 || dx == 0 || dy == -5 || dy == -1;
            here.ter_set( p, ter_str_id( wall ? "t_wall" : "t_floor" ) );
            here.ter_set( p + tripoint_rel_ms::above, ter_str_id( "t_flat_roof" ) );
        }
    }
    for( const int dx : { -3, -2, -1, 1, 2, 3 } ) {
        here.ter_set( player + tripoint_rel_ms( dx, -1, 0 ), ter_str_id( "t_window" ) );
    }
    // An open door still defines the boundary between two ordinary rooms.
    here.ter_set( player + tripoint_rel_ms( 0, -3, 0 ), ter_str_id( "t_door_o" ) );
    const auto a = here.get_abs( player + tripoint_rel_ms( -2, -3, 0 ) );
    const auto b = here.get_abs( player + tripoint_rel_ms( 2, -3, 0 ) );
    const auto roof_a = a + tripoint_rel_ms::above;
    const auto roof_b = b + tripoint_rel_ms::above;
    const auto street = player + tripoint_rel_ms( 0, 3, -z );
    here.ter_set( street, ter_str_id( "t_pavement" ) );
    const auto high_facade = player + tripoint_rel_ms( 8, -3, 3 );
    here.ter_set( high_facade, ter_str_id( "t_wall" ) );
    // Impassable furniture belongs to the room and retains its floor.
    here.furn_set( here.get_bub( a ), furn_str_id( "f_bookcase" ) );
    const auto take = [&]( fp3d_snapshot::scene_snapshot *previous,
                           std::optional<tripoint_abs_ms> target ) {
        fp3d_snapshot::prepare_view( you, here );
        return fp3d_snapshot::capture_camera_reusing( you, here, previous,
                4, fp3d_snapshot::render_below, true, false, false, target );
    };
    auto normal = take( nullptr, std::nullopt );
    REQUIRE( you.sees( here, here.get_bub( a ) ) );
    REQUIRE( you.sees( here, here.get_bub( b ) ) );
    REQUIRE( find_cell( normal, roof_a ) );
    REQUIRE( find_cell( normal, roof_b ) );
    auto first = take( &normal, a );
    REQUIRE( first.pointer_room );
    CHECK_FALSE( find_cell( first, roof_a ) );
    CHECK( find_cell( first, roof_b ) );
    REQUIRE( find_cell( first, a ) );
    CHECK( find_cell( first, a )->floor_present );
    CHECK( first.min_z <= 0 );
    CHECK( find_cell( first, here.get_abs( street ) ) );
    CHECK( find_cell( first, here.get_abs( high_facade ) ) );
    CHECK( find_cell( first, a )->furniture.has_value() );
    const auto anchor = first.pointer_room->anchor;
    const auto *topology = first.pointer_room->topology.data();
    auto cached = take( &first, a + tripoint_rel_ms::south );
    REQUIRE( cached.pointer_room );
    CHECK( cached.pointer_room->anchor == anchor );
    CHECK( cached.pointer_room->topology.data() == topology );
    auto second = take( &cached, b );
    CHECK( find_cell( second, roof_a ) );
    CHECK_FALSE( find_cell( second, roof_b ) );
    REQUIRE( find_cell( second, b ) );
    CHECK( find_cell( second, b )->floor_present );
    CHECK( find_cell( second, you.pos_abs() ) );
    // A higher target plane cannot cut this storey, even on a tall building.
    auto wrong_z = take( &second, b + tripoint_rel_ms::above );
    CHECK_FALSE( wrong_z.pointer_room );
    CHECK( find_cell( wrong_z, roof_a ) );
    CHECK( find_cell( wrong_z, roof_b ) );
    const auto outdoor = player + tripoint_rel_ms( 0, 3, 0 );
    here.ter_set( outdoor, ter_str_id( "t_pavement" ) );
    auto outside = take( &wrong_z, here.get_abs( outdoor ) );
    CHECK_FALSE( outside.pointer_room );
    CHECK( find_cell( outside, roof_a ) );
    CHECK( find_cell( outside, roof_b ) );
    auto released = take( &outside, std::nullopt );
    CHECK_FALSE( released.pointer_room );
    CHECK( find_cell( released, roof_a ) );
    CHECK( find_cell( released, roof_b ) );
    // A terrain edit invalidates a cached room while the pointer stays still.
    auto before_edit = take( &released, a );
    REQUIRE( before_edit.pointer_room );
    const auto north = here.get_bub( a + tripoint_rel_ms::north );
    here.ter_set( north, ter_str_id( "t_wall" ) );
    auto edited = take( &before_edit, a );
    REQUIRE( edited.pointer_room );
    CHECK( edited.pointer_room->interior.size() < before_edit.pointer_room->interior.size() );
}

TEST_CASE( "fp3d_pointer_room_bounds_large_connected_interiors",
           "[fp3d][snapshot][overhead][cutaway]" )
{
    prepare_scene();
    auto &you = get_avatar();
    auto &here = get_map();
    const auto player = you.pos_bub( here );
    for( int dy = -1; dy <= 1; ++dy ) {
        for( int dx = -20; dx <= 20; ++dx ) {
            const auto p = player + tripoint_rel_ms( dx, dy, 0 );
            here.ter_set( p, ter_str_id( dy == 0 ? "t_floor" : "t_wall" ) );
            here.ter_set( p + tripoint_rel_ms::above, ter_str_id( "t_flat_roof" ) );
        }
    }
    fp3d_snapshot::prepare_view( you, here );
    const auto scene = fp3d_snapshot::capture_camera_reusing( you, here, nullptr,
                       2, 0, true, false, false, you.pos_abs() );
    REQUIRE( scene.pointer_room );
    CHECK( scene.pointer_room->clipped );
    CHECK( scene.pointer_room->interior.size() <= 17 );
    CHECK( find_cell( scene, here.get_abs( player + tripoint_rel_ms( 12, 0, 1 ) ) ) );
    REQUIRE( find_cell( scene, you.pos_abs() ) );
    CHECK( find_cell( scene, you.pos_abs() )->floor_present );
}

TEST_CASE( "fp3d_overhead_moving_capture_cost_and_entity_visibility",
           "[fp3d][snapshot][overhead][movement]" )
{
    prepare_scene();
    auto &you = get_avatar();
    auto &here = get_map();
    const auto start = you.pos_bub( here );
    // clear_map() defaults to z <= 0. This camera captures ten levels above
    // ground as well, including items or fields left there by earlier cases.
    for( int z = 1; z <= OVERMAP_HEIGHT; ++z ) {
        clear_items( z );
        clear_fields( z );
    }
    // Broad daylight view with sparse contents, matching ordinary road movement.
    here.add_item_or_charges( start + tripoint_rel_ms( 3, 0, 0 ), item( itype_id( "rock" ) ) );
    fp3d_snapshot::scene_snapshot previous;
    double prepare_ms = 0;
    double capture_ms = 0;
    double full_ms = 0;
    constexpr int steps = 24;
    for( int step = 0; step < steps; ++step ) {
        you.setpos( here, start + tripoint_rel_ms( step % 8, 0, 0 ) );
        const auto begin = std::chrono::steady_clock::now();
        fp3d_snapshot::prepare_view( you, here );
        const auto prepared = std::chrono::steady_clock::now();
        auto scene = fp3d_snapshot::capture_camera_reusing( you, here,
                     step ? &previous : nullptr, 10, 2, true );
        const auto end = std::chrono::steady_clock::now();
        prepare_ms += std::chrono::duration<double, std::milli>( prepared - begin ).count();
        capture_ms += scene.capture_full_ms;
        full_ms += std::chrono::duration<double, std::milli>( end - prepared ).count();
        scene.render_generation = step + 1;
        if( !scene.geometry_generation ) { fp3d_snapshot::reuse_geometry( scene, nullptr ); }
        REQUIRE( scene.origin == you.pos_abs() );
        REQUIRE( find_cell( scene, you.pos_abs() ) );
        // One occupied square, regardless of how many empty cells the camera sees.
        CHECK( scene.entity_visibility_checks == 1 );
        for( const auto &sprite : scene.sprites ) {
            if( sprite.is_avatar ) { continue; }
            const auto p = here.get_bub( sprite.position );
            CHECK( you.sees( here, p ) );
            const auto &visibility = here.get_visibility_variables_cache();
            CHECK( here.get_visibility( here.apparent_light_at( p, visibility ), visibility ) ==
                   visibility_type::CLEAR );
        }
        previous = std::move( scene );
    }
    if( const char *path = std::getenv( "CDDA_FP3D_MOVEMENT_TIMING" ) ) {
        std::ofstream out( path );
        out << "steps=" << steps << ", cells=" << previous.cells.size()
            << ", mean_prepare_ms=" << prepare_ms / steps
            << ", mean_capture_ms=" << capture_ms / steps
            << ", mean_capture_with_occlusion_ms=" << full_ms / steps << '\n';
    }
}

TEST_CASE( "fp3d_pointer_room_updates_reuse_geometry_without_recapturing_or_revealing_entities",
           "[fp3d][snapshot][overhead][cutaway]" )
{
    prepare_scene();
    auto &you = get_avatar();
    auto &here = get_map();
    const auto player = you.pos_bub( here );
    // Closed, opaque rooms: the failing user case must not depend on windows.
    for( int dy = -5; dy <= -1; ++dy ) {
        for( int dx = -4; dx <= 4; ++dx ) {
            const auto p = player + tripoint_rel_ms( dx, dy, 0 );
            const bool wall = dx == -4 || dx == 4 || dx == 0 || dy == -5 || dy == -1;
            here.ter_set( p, ter_str_id( wall ? "t_wall" : "t_floor" ) );
            here.ter_set( p + tripoint_rel_ms::above, ter_str_id( "t_flat_roof" ) );
        }
    }
    const auto a = here.get_abs( player + tripoint_rel_ms( -2, -3, 0 ) );
    const auto b = here.get_abs( player + tripoint_rel_ms( 2, -3, 0 ) );
    here.furn_set( here.get_bub( a ), furn_str_id( "f_bookcase" ) );
    here.add_item_or_charges( here.get_bub( a ), item( itype_id( "rock" ) ) );
    spawn_test_monster( "mon_zombie", here.get_bub( b ), false );
    fp3d_snapshot::prepare_view( you, here );
    REQUIRE_FALSE( you.sees( here, here.get_bub( a ) ) );
    REQUIRE_FALSE( you.sees( here, here.get_bub( b ) ) );
    const auto memory_a = you.get_memorized_tile( a ).get_ter_id();
    const auto memory_b = you.get_memorized_tile( b ).get_ter_id();
    auto scene = fp3d_snapshot::capture_camera_reusing( you, here, nullptr, 4, 0, true );
    scene.geometry_generation = scene.render_generation = 54321;
    const auto *allocation = scene.cells.data();
    const auto count = scene.cells.size();
    const auto full_ms = scene.capture_full_ms;
    double updates_ms = 0;
    const auto update = [&]( std::optional<tripoint_abs_ms> target ) {
        const auto started = std::chrono::steady_clock::now();
        const bool changed = fp3d_snapshot::update_pointer_room( scene, you, here, target );
        updates_ms += std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - started ).count();
        return changed;
    };
    for( int n = 0; n < 100; ++n ) {
        REQUIRE( update( a ) );
        CHECK_FALSE( find_cell( scene, a + tripoint_rel_ms::above ) );
        CHECK( find_cell( scene, b + tripoint_rel_ms::above ) );
        REQUIRE( find_cell( scene, a ) );
        CHECK( find_cell( scene, a )->furniture );
        // Moving one tile in the same room must not invalidate GPU preparation.
        CHECK_FALSE( update( a + tripoint_rel_ms::south ) );
        REQUIRE( update( b ) );
        CHECK( find_cell( scene, a + tripoint_rel_ms::above ) );
        CHECK_FALSE( find_cell( scene, b + tripoint_rel_ms::above ) );
    }
    // Preserve evidence without writing any game state or timing-sensitive assertion.
    if( const char *path = std::getenv( "CDDA_FP3D_CUTAWAY_TIMING" ) ) {
        std::ofstream out( path );
        out << "cells=" << count << ", full_capture_ms=" << full_ms
            << ", room_updates=300, total_update_ms=" << updates_ms << '\n';
    }
    CHECK( fp3d_snapshot::update_pointer_room( scene, you, here, you.pos_abs() ) );
    CHECK_FALSE( scene.pointer_room );
    CHECK_FALSE( fp3d_snapshot::update_pointer_room( scene, you, here, std::nullopt ) );
    CHECK( find_cell( scene, a + tripoint_rel_ms::above ) );
    CHECK( find_cell( scene, b + tripoint_rel_ms::above ) );
    CHECK( scene.cells.data() == allocation );
    CHECK( scene.cells.size() == count );
    CHECK( scene.geometry_generation == 54321 );
    CHECK( scene.render_generation == 54321 );
    CHECK( scene.capture_full_ms == full_ms );
    CHECK( you.get_memorized_tile( a ).get_ter_id() == memory_a );
    CHECK( you.get_memorized_tile( b ).get_ter_id() == memory_b );
    CHECK( std::none_of( scene.sprites.begin(), scene.sprites.end(), [&]( const auto &sprite ) {
        return sprite.position == a || sprite.position == b;
    } ) );
}
