#include "fp3d_regression.h"
#include "fp3d_draw_probe.h"
#include "fp3d_frame_statistics.h"
#include "realtime_scheduler.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <vector>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <sstream>


#include "avatar.h"
#include "calendar.h"
#include "debug.h"
#include "do_turn.h"
#include "fp3d_compositor.h"
#include "fp3d_materials.h"
#include "fp3d_model_profile.h"
#include "fp3d_shaderpacks.h"
#include "fp3d_snapshot.h"
#include "fp3d_scene_changes.h"
#include "game.h"
#include "map.h"
#include "mapdata.h"
#include "monster.h"
#include "npc.h"
#include "options.h"
#include "rng.h"
#include "sdl_wrappers.h"
#include "ui_manager.h"
#include "weather.h"
#include "overmapbuffer.h"
#include "worldfactory.h"
#include "units.h"
#include "veh_type.h"
#include "vehicle.h"
#include "fp3d_memory_probe.h"
#include "fp3d_gpu_timestamps.h"

namespace fp3d_regression
{
namespace
{
const char *iris_water_qa_directory()
{
    static const char *directory = std::getenv( "CDDA_FP3D_IRIS_WATER_QA" );
    return directory && *directory ? directory : nullptr;
}

const char *feature_qa_path()
{
    static const char *path = std::getenv( "CDDA_FP3D_IRIS_FEATURE_QA" );
    return path && *path ? path : nullptr;
}

bool feature_qa_ready = false;
bool vehicle_qa_ready = false;
bool feature_qa_lights_off = false;
std::vector<tripoint_abs_ms> feature_qa_lamps;
enum class movement_qa_route { off, stairs, cross_submaps };

movement_qa_route movement_qa_path()
{
    static const auto route = [] {
        const char *value = std::getenv( "CDDA_FP3D_IRIS_MOVEMENT_QA" );
        if( value && std::strcmp( value, "1" ) == 0 ) {
            return movement_qa_route::stairs;
        }
        if( value && std::strcmp( value, "cross-submaps" ) == 0 ) {
            return movement_qa_route::cross_submaps;
        }
        return movement_qa_route::off;
    }();
    return route;
}

bool movement_qa_enabled()
{
    return movement_qa_path() != movement_qa_route::off;
}

constexpr int feature_qa_radius = 9;
enum class movement_qa_mode { iris, switch_to_native, native, reload_iris, done };
movement_qa_mode movement_qa_pass = movement_qa_mode::iris;
std::optional<tripoint_abs_ms> movement_qa_start;
std::string movement_qa_pack;
bool movement_qa_reload_bar_captured = false;

void continue_movement_qa()
{
    if( !movement_qa_start || movement_qa_pass == movement_qa_mode::done ||
        movement_qa_pass == movement_qa_mode::reload_iris || get_avatar().has_destination() ) {
        return;
    }
    auto &you = get_avatar();
    if( you.pos_abs() != *movement_qa_start ) {
        movement_qa_pass = movement_qa_mode::done;
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris movement QA stopped: native walk did not finish its loop" );
        return;
    }
    if( movement_qa_pass == movement_qa_mode::switch_to_native ) {
        if( !fp3d_shaderpacks::choose( "off" ) ) {
            movement_qa_pass = movement_qa_mode::done;
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris movement QA stopped: could not select native GPU" );
            return;
        }
        movement_qa_pass = movement_qa_mode::native;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris movement QA switched to native at turn %d",
                     to_turn<int>( calendar::turn ) );
    }
    const auto start = you.pos_bub();
    if( movement_qa_path() == movement_qa_route::cross_submaps ) {
        std::vector<tripoint_bub_ms> route;
        route.reserve( 4 * feature_qa_radius );
        for( int x = 1; x <= feature_qa_radius; ++x ) {
            route.push_back( start + tripoint_rel_ms( x, 0, 0 ) );
        }
        for( int x = feature_qa_radius - 1; x >= -feature_qa_radius; --x ) {
            route.push_back( start + tripoint_rel_ms( x, 0, 0 ) );
        }
        for( int x = -feature_qa_radius + 1; x <= 0; ++x ) {
            route.push_back( start + tripoint_rel_ms( x, 0, 0 ) );
        }
        you.set_destination( route );
        return;
    }
    const std::array<tripoint_rel_ms, 14> loop{ {
        { 0, -1, 0 }, { 0, -1, 1 }, { 0, -2, 1 }, { 0, -1, 1 }, { 0, -1, 0 },
        { 0, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 }, { 2, 1, 0 }, { 2, 2, 0 },
        { 1, 2, 0 }, { 0, 2, 0 }, { 0, 1, 0 }, { 0, 0, 0 }
    } };
    std::vector<tripoint_bub_ms> route;
    route.reserve( loop.size() );
    for( const auto &step : loop ) {
        route.push_back( start + step );
    }
    // Use the same auto-move path as a native destination. Input focus and
    // synthetic key events cannot affect the identity of each route action.
    you.set_destination( route );
}

void setup_feature_qa()
{
    if( !feature_qa_path() || feature_qa_ready || !world_generator || !world_generator->active_world ||
        world_generator->active_world->world_name != "Iris_Feature_QA" ) {
        return;
    }
    auto &you = get_avatar();
    auto &here = get_map();
    const auto start = you.pos_bub( here );
    constexpr int radius = feature_qa_radius;
    if( !here.inbounds( start + tripoint_rel_ms( -radius, -radius, 0 ) ) ||
        !here.inbounds( start + tripoint_rel_ms( radius, radius, 1 ) ) ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris feature QA failed: no room for isolated fixture" );
        return;
    }
    you.cancel_activity();
    you.clear_destination();
    g->clear_zombies();
    fp3d_compositor::restore_view_mode( std::getenv( "CDDA_FP3D_QA_OVERHEAD" ) ?
                                        "overhead" : "first_person" );
    if( std::getenv( "CDDA_FP3D_HORIZONS_WATER_FIXTURE" ) ) {
        const auto center = project_to<coords::omt>( you.pos_abs() );
        const oter_id river( "river_center" );
        for( const int dy : { -6, -5, 5, 6 } ) {
            for( int dx = -2; dx <= 2; ++dx ) {
                const auto target = center + tripoint_rel_omt( dx, dy, -center.z() );
                if( overmap_buffer.find_loaded( project_to<coords::om>( target.xy() ) ) ) {
                    overmap_buffer.ter_set( target, river );
                }
            }
        }
    }
    if( const char *receiver_case = std::getenv( "CDDA_FP3D_IRIS_RECEIVER_QA" ) ) {
        // This harness only operates on the explicitly named disposable
        // fixture world checked above, never on the active play save.
        const std::string_view test = receiver_case;
        if( test != "tower" && test != "window" && test != "basement" ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Unknown Iris receiver fixture: %s", receiver_case );
            return;
        }
        const auto pavement = ter_str_id( "t_pavement" ).id();
        const auto stone = ter_str_id( "t_brick_wall" ).id();
        const auto wood = ter_str_id( "t_floor" ).id();
        const auto metal = ter_str_id( "t_metal_floor_no_roof" ).id();
        const auto air = ter_str_id( "t_open_air" ).id();
        const auto opening = ter_str_id( "t_stairs_up" ).id();
        const auto window = ter_str_id( "t_window" ).id();
        const auto door = ter_str_id( "t_door_o" ).id();
        const auto cage = ter_str_id( "t_radio_tower" ).id();
        const auto none = furn_str_id( "f_null" ).id();
        const bool basement = test == "basement";
        if( !here.inbounds( start + tripoint_rel_ms( 0, 0, basement ? -1 : 4 ) ) ) {
            return;
        }
        for( int y = -9; y <= 4; ++y ) {
            for( int x = -8; x <= 8; ++x ) {
                const auto at = start + tripoint_rel_ms( x, y, 0 );
                here.destroy_vehicle( at, true );
                for( int z = ( basement ? -1 : 0 ); z + start.z() <= OVERMAP_HEIGHT; ++z ) {
                    const auto site = at + tripoint_rel_ms( 0, 0, z );
                    here.furn_set( site, none );
                    here.clear_fields( site );
                    here.i_clear( site );
                    auto ter = z < 0 ? stone : z == 0 ? pavement : air;
                    if( test == "tower" && z >= 0 && z <= 3 && std::abs( x ) <= 3 &&
                        y <= -4 && y >= -8 ) {
                        const bool post = std::abs( x ) == 2 && ( y == -4 || y == -8 );
                        const bool deck = z > 0 && ( std::abs( x ) < 3 || z == 2 );
                        if( post ) {
                            ter = cage;
                        } else if( deck ) {
                            ter = metal;
                        }
                    } else if( test == "window" && y <= -3 && y >= -8 && std::abs( x ) <= 4 ) {
                        if( z == 1 ) {
                            ter = wood;
                        } else if( z == 0 ) {
                            ter = y == -3 || y == -8 || std::abs( x ) == 4 ? stone : wood;
                            if( y == -3 && x >= -2 && x <= -1 ) {
                                ter = window;
                            } else if( y == -3 && x == 2 ) {
                                ter = door;
                            }
                        }
                    } else if( basement ) {
                        if( z == -1 && std::abs( x ) <= 3 && y >= -8 && y <= 1 ) {
                            const bool outer = std::abs( x ) == 3 || y == -8;
                            ter = outer ? stone : y == -4 && x == 0 ? opening : wood;
                        } else if( z == 0 && y <= -4 && y >= -5 && std::abs( x ) <= 1 ) {
                            ter = air;
                        }
                    }
                    here.ter_set( site, ter );
                }
            }
        }
        if( test == "window" ) {
            here.ter_set( start + tripoint_rel_ms( -2, -5, 0 ), ter_str_id( "t_utility_light" ).id() );
            here.furn_set( start + tripoint_rel_ms( -2, -6, 0 ), furn_str_id( "f_table" ).id() );
        }
        if( basement ) {
            you.setpos( here, start + tripoint_rel_ms::below );
        }
        auto &weather = get_weather();
        weather.weather_override = weather_type_id( "sunny" );
        weather.set_nextweather( calendar::turn );
        calendar::turn = calendar::turn_zero + 12_hours;
        for( int dz = ( basement ? -1 : 0 ); dz <= 4; ++dz ) {
            here.build_map_cache( start.z() + dz );
        }
        here.invalidate_visibility_cache();
        g->invalidate_main_ui_adaptor();
        feature_qa_ready = true;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris receiver fixture ready: %s", receiver_case );
        return;
    }
    const auto road = ter_str_id( "t_pavement" ).id();
    const auto wall = ter_str_id( "t_brick_wall" ).id();
    const auto roof = ter_str_id( "t_flat_roof" ).id();
    const auto floor = ter_str_id( "t_floor" ).id();
    const auto air = ter_str_id( "t_open_air" ).id();
    const auto empty = furn_str_id( "f_null" ).id();
    const bool player_water_edge = std::getenv( "CDDA_FP3D_VRM_QA_WATER_EDGE" );
    const char *depth_fixture = std::getenv( "CDDA_FP3D_VRM_QA_DEPTH" );
    const std::string_view player_depth = depth_fixture ? depth_fixture : "";
    const auto shallow_water = player_water_edge ? ter_str_id( "t_water_sh" ).id() : road;
    const auto deep_water = player_water_edge ? ter_str_id( "t_water_dp" ).id() : road;
    for( int x = -radius; x <= radius; ++x ) {
        for( int y = -radius; y <= radius; ++y ) {
            const auto ground = start + tripoint_rel_ms( x, y, 0 );
            const bool room = player_depth.empty() && x >= -6 && x <= -2 && y >= -6 && y <= -2;
            const bool exterior_wall = room && ( x == -6 || x == -2 || y == -6 || y == -2 ) &&
                                       ( x != -3 || y != -2 );
            here.destroy_vehicle( ground, true );
            here.i_clear( ground );
            if( movement_qa_enabled() ) {
                here.clear_fields( ground );
                here.remove_trap( ground );
            }
            here.furn_set( ground, empty );
            const auto surface = y <= 0 ? road : y <= 5 ? shallow_water : deep_water;
            here.ter_set( ground, exterior_wall ? wall : room ? floor : surface );
            for( int z = 1; ground.z() + z <= OVERMAP_HEIGHT; ++z ) {
                const auto above = ground + tripoint_rel_ms( 0, 0, z );
                here.furn_set( above, empty );
                if( movement_qa_enabled() && z == 1 ) {
                    here.clear_fields( above );
                    here.remove_trap( above );
                }
                const bool landing = player_depth.empty() && !player_water_edge &&
                                     x >= -1 && x <= 1 && y >= -2 && y <= 0;
                here.ter_set( above, z == 1 && ( room || landing ) ? roof : air );
            }
        }
    }
    if( !player_depth.empty() ) {
        if( player_depth == "wall" ) {
            for( int x = -2; x <= 2; ++x ) {
                here.ter_set( start + tripoint_rel_ms( x, -1, 0 ), wall );
            }
        } else if( player_depth == "furniture" ) {
            here.furn_set( start + tripoint_rel_ms( 0, -1, 0 ), furn_str_id( "f_dresser" ).id() );
        } else if( player_depth == "floor" ) {
            for( int x = -1; x <= 1; ++x ) {
                for( int y = -1; y <= 1; ++y ) {
                    here.ter_set( start + tripoint_rel_ms( x, y, 1 ), roof );
                }
            }
        } else if( player_depth == "vehicle" ) {
            if( auto *car = here.add_vehicle( vproto_id( "car" ), start, units::from_degrees( 0 ), 100, 0 ) ) {
                for( int i = 0; i < car->part_count(); ++i ) {
                    if( car->part( i ).info().id.str() == "controls" ) {
                        here.board_vehicle( here.get_bub( car->mount_to_tripoint_abs( car->part( i ).mount ) ),
                                            &you );
                        break;
                    }
                }
            }
            if( !you.in_vehicle ) {
                SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "VRM depth fixture could not board the car" );
            }
        }
        here.build_map_cache( start.z() );
        here.build_map_cache( start.z() + 1 );
        here.invalidate_visibility_cache();
        g->invalidate_main_ui_adaptor();
        feature_qa_ready = true;
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "VRM depth fixture=%s z=%d boarded=%d",
                     depth_fixture, you.pos_abs().z(), you.in_vehicle );
        return;
    }
    const auto stairs = start + tripoint_rel_ms( 0, -1, 0 );
    here.ter_set( stairs, ter_str_id( "t_stairs_up" ).id() );
    here.ter_set( stairs + tripoint_rel_ms::above, ter_str_id( "t_stairs_down" ).id() );
    here.furn_set( start + tripoint_rel_ms( -1, -3, 0 ), furn_str_id( "f_table" ).id() );
    here.furn_set( start + tripoint_rel_ms( -2, -1, 0 ), furn_str_id( "f_floor_lamp" ).id() );
    if( !here.add_vehicle( vproto_id( "car" ), start + tripoint_rel_ms( 4, -4, 0 ),
                           units::from_degrees( 12 ), 0, 0 ) ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris feature QA failed: could not place car" );
        return;
    }
    const auto utility = ter_str_id( "t_utility_light" ).id();
    // Test only the light changes from these marked native definitions.
    for( int x = 0; x <= 5; ++x ) {
        for( const int y : { -7, -5, -3 } ) {
            const auto lamp = start + tripoint_rel_ms( x, y, 0 );
            here.ter_set( lamp, utility );
            feature_qa_lamps.push_back( here.get_abs( lamp ) );
        }
    }
    if( player_water_edge ) {
        auto &weather = get_weather();
        weather.weather_override = weather_type_id( "sunny" );
        weather.set_nextweather( calendar::turn );
    }
    here.build_map_cache( start.z() );
    here.build_map_cache( start.z() + 1 );
    here.invalidate_visibility_cache();
    g->invalidate_main_ui_adaptor();
    feature_qa_ready = true;
    if( movement_qa_enabled() ) {
        movement_qa_start = you.pos_abs();
        movement_qa_pack = fp3d_shaderpacks::selected();
    }
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris feature QA isolated fixture ready, z=%d", start.z() );
}

// Opt-in only, guarded by the name of the disposable test world.
const char *model_qa_path()
{
    static const char *dir = std::getenv( "CDDA_FP3D_MODEL_QA" );
    return dir && *dir && world_generator && world_generator->active_world &&
           world_generator->active_world->world_name == "Tileset_Model_QA" ? dir : nullptr;
}

bool models_ready = false;
unsigned pending_model_frame = 0;

void setup_model_qa()
{
    if( models_ready || !model_qa_path() ) { return; }
    auto &here = get_map();
    const auto start = get_avatar().pos_bub( here );
    if( !here.inbounds( start + tripoint_rel_ms( -9, -9, 0 ) ) ||
        !here.inbounds( start + tripoint_rel_ms( 9, 9, 1 ) ) ) { return; }
    models_ready = true;
    get_avatar().cancel_activity();
    get_avatar().clear_destination();
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Tileset model fixture ready" );
    fp3d_compositor::restore_view_mode( std::getenv( "CDDA_FP3D_QA_OVERHEAD" ) ?
                                        "overhead" : "first_person" );
    for( int y = -9; y <= 9; ++y ) {
        for( int x = -9; x <= 9; ++x ) {
            const auto p = start + tripoint_rel_ms( x, y, 0 );
            here.destroy_vehicle( p, true );
            here.i_clear( p );
            here.clear_fields( p );
            here.furn_set( p, furn_str_id( "f_null" ).id() );
            here.ter_set( p, ter_str_id( "t_pavement" ).id() );
            for( int z = 1; z + start.z() <= OVERMAP_HEIGHT; ++z ) {
                const auto roof = p + tripoint_rel_ms( 0, 0, z );
                here.furn_set( roof, furn_str_id( "f_null" ).id() );
                here.ter_set( roof, ter_str_id( "t_open_air" ).id() );
            }
        }
    }
    static constexpr const char *showcase[] = {
        "f_chair", "f_table", "f_indoor_plant", "f_planter_mature", "f_indoor_plant_y",
        "f_sand_castle", "f_sofa", "f_planter_seedling", "f_bed", "f_bookcase",
        "f_fridge", "f_hedge_short", "f_oven", "f_sink", "f_plant_harvest"
    };
    for( int i = 0; i < 15; ++i ) {
        const auto p = start + tripoint_rel_ms( 2 * ( i % 5 - 2 ), -2 - 2 * ( i / 5 ), 0 );
        const furn_str_id id( showcase[i] );
        if( id.is_valid() ) { here.furn_set( p, id.id() ); }
    }
    here.ter_set( start + tripoint_rel_ms( -3, -3, 0 ), ter_str_id( "t_water_sh" ).id() );
    here.furn_set( start + tripoint_rel_ms( -3, -3, 0 ), furn_str_id( "f_lilypad" ).id() );
    here.ter_set( start + tripoint_rel_ms( 3, -4, 0 ), ter_str_id( "t_shrub" ).id() );
    here.ter_set( start + tripoint_rel_ms( -5, -5, 0 ), ter_str_id( "t_tree" ).id() );
    for( int x = -5; x <= 5; ++x ) {
        here.ter_set( start + tripoint_rel_ms( x, -8, 0 ), ter_str_id( x ? "t_wall" : "t_window" ).id() );
    }
    here.build_map_cache( start.z() );
    here.invalidate_visibility_cache();
    g->invalidate_main_ui_adaptor();
}

void setup_vehicle_qa()
{
    if( !std::getenv( "CDDA_FP3D_VEHICLE_QA" ) || vehicle_qa_ready ||
        !world_generator || !world_generator->active_world ||
        world_generator->active_world->world_name != "Vehicle_Render_QA" ) {
        return;
    }
    auto &you = get_avatar();
    auto &here = get_map();
    const auto start = you.pos_bub( here );
    const bool cabins = std::getenv( "CDDA_FP3D_VEHICLE_QA_CABINS" );
    const int radius = cabins ? 24 : 13;
    if( !here.inbounds( start + tripoint_rel_ms( -radius, -radius, 0 ) ) ||
        !here.inbounds( start + tripoint_rel_ms( radius, radius, 0 ) ) ) {
        return;
    }
    g->clear_zombies();
    you.cancel_activity();
    you.clear_destination();
    const auto road = ter_str_id( "t_pavement" ).id();
    const auto air = ter_str_id( "t_open_air" ).id();
    const auto empty = furn_str_id( "f_null" ).id();
    for( int x = -radius; x <= radius; ++x ) {
        for( int y = -radius; y <= radius; ++y ) {
            const auto p = start + tripoint_rel_ms( x, y, 0 );
            here.destroy_vehicle( p, true );
            here.clear_fields( p );
            here.i_clear( p );
            here.remove_trap( p );
            here.furn_set( p, empty );
            here.ter_set( p, road );
            for( int z = 1; p.z() + z <= OVERMAP_HEIGHT; ++z ) {
                const auto above = p + tripoint_rel_ms( 0, 0, z );
                here.furn_set( above, empty );
                here.ter_set( above, air );
            }
        }
    }
    const auto parked = [&]( const char *id, int x, int y, int angle ) {
        return here.add_vehicle( vproto_id( id ), start + tripoint_rel_ms( x, y, 0 ),
                                 units::from_degrees( angle ), 100, 0 );
    };
    if( cabins ) {
        const auto staged = [&]( const char *id, int x, int y ) {
            vehicle *fixture = parked( id, x, y, 0 );
            if( fixture ) {
                for( int i = 0; i < fixture->part_count(); ++i ) {
                    const auto &part = fixture->part( i );
                    if( !part.is_fake && part.open ) {
                        fixture->close( here, i );
                    }
                }
            }
            return fixture;
        };
        if( std::getenv( "CDDA_FP3D_VEHICLE_QA_INTERIOR" ) ) {
            vehicle *coach = staged( "bus", 3, -2 );
            if( !coach ) {
                return;
            }
            for( int i = 0; i < coach->part_count(); ++i ) {
                const auto &part = coach->part( i );
                if( part.info().id.str() == "aisle" && part.mount.x() == -9 && part.mount.y() == 1 ) {
                    here.board_vehicle( here.get_bub( coach->mount_to_tripoint_abs( part.mount ) ), &you );
                    break;
                }
            }
            if( !you.in_vehicle ) {
                SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Vehicle QA: could not board bus seat" );
                return;
            }
            fp3d_compositor::restore_view_mode( "first_person" );
        } else {
            if( !staged( "hippie_van", -10, -12 ) || !staged( "cube_van", 0, -12 ) ||
                !staged( "van_full-size", 12, -12 ) || !staged( "schoolbus", 1, -3 ) ||
                !staged( "bus", 18, -3 ) || !staged( "van_motorhome", 5, 6 ) ||
                !staged( "security_van", 22, 6 ) || !staged( "bus_tour", 4, 15 ) ||
                !staged( "bus_prison", 19, 15 ) ) {
                SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Vehicle QA: could not place a cabin fixture" );
                return;
            }
            vehicle *rv = staged( "rv", -10, 6 );
            vehicle *cargo = staged( "cube_van_cheap", -12, 15 );
            if( !rv || !cargo ) {
                return;
            }
            for( int i = 0; i < rv->part_count(); ++i ) {
                auto &part = rv->part( i );
                if( !part.is_fake && !part.removed && part.info().id.str() == "roof" &&
                    part.mount.x() <= -2 && part.mount.x() >= -4 ) {
                    rv->remove_part( part );
                }
            }
            for( int i = 0; i < cargo->part_count(); ++i ) {
                const auto &part = cargo->part( i );
                if( !part.is_fake && !part.open && part.info().id.str() == "door_shutter" ) {
                    cargo->open( here, i );
                }
            }
            for( int x = -radius; x <= radius; ++x ) {
                for( int y = -radius; y <= radius; ++y ) {
                    here.i_clear( start + tripoint_rel_ms( x, y, 0 ) );
                }
            }
        }
        here.build_map_cache( start.z() );
        here.invalidate_visibility_cache();
        g->invalidate_main_ui_adaptor();
        vehicle_qa_ready = true;
        return;
    }
    if( std::getenv( "CDDA_FP3D_VEHICLE_QA_CARTS" ) ) {
        constexpr std::array<std::array<const char *, 5>, 5> carts{ {
                { "shopping_cart", "grocery_cart", "laundry_cart", "luggage_cart", "rolling_trash_can" },
                { "wheelchair", "wheelbarrow", "skateboard", "swivel_chair", "medical_cart" },
                { "hospital_bed", "hospital_bed_small", "handjack", "engine_crane", "water_cart" },
                { "welding_cart", "food_cart", "ice_cream_cart", "golf_cart", "golf_cart_4seat" },
                { "cart_chassis", "cart_chassis_2", "cart_livestock_stall", "cart_animal_compartment", nullptr }
            } };
        for( std::size_t row = 0; row < carts.size(); ++row ) {
            for( std::size_t column = 0; column < carts[row].size(); ++column ) {
                const char *id = carts[row][column];
                const int dx = row == 2 && column == 2 ? 1 : 0;
                if( id && !parked( id, static_cast<int>( column ) * 5 - 10 + dx,
                                   static_cast<int>( row ) * 5 - 10,
                                   column % 2 == 0 ? 20 : 340 ) ) {
                    SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Vehicle QA: could not place %s", id );
                    return;
                }
            }
        }
        vehicle *stripped = parked( "grocery_cart", 10, 10, 320 );
        if( !stripped ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Vehicle QA: could not place the stripped grocery cart" );
            return;
        }
        for( int i = 0; i < stripped->part_count(); ++i ) {
            auto &part = stripped->part( i );
            if( part.info().id.str() == "cart_handle" ) {
                stripped->remove_part( part );
            } else if( part.info().id.str() == "basketlg" ) {
                stripped->set_hp( part, 0, false );
            }
        }
        // Removing the previous map vehicles can scatter parts onto tiles
        // already visited by the initial cleanup.
        for( int x = -radius; x <= radius; ++x ) {
            for( int y = -radius; y <= radius; ++y ) {
                here.i_clear( start + tripoint_rel_ms( x, y, 0 ) );
            }
        }
        here.build_map_cache( start.z() );
        here.invalidate_visibility_cache();
        g->invalidate_main_ui_adaptor();
        vehicle_qa_ready = true;
        return;
    }
    if( std::getenv( "CDDA_FP3D_VEHICLE_QA_BIKES" ) ) {
        constexpr std::array<std::array<const char *, 4>, 5> bikes{ {
                { "bicycle", "bicycle_dirt", "bicycle_electric", "tandem" },
                { "unicycle", "tricycle", "scooter", "scooter_electric" },
                { "motorcycle", "motorcycle_chassis", "motorcycle_sidecart", nullptr },
                { "motorcycle_cross", "motorcycle_enduro", "superbike", nullptr },
                { "motorcycle_3wheel", "motorcycle_3wheel_super", "quad_bike", "quad_bike_chassis" }
            } };
        for( std::size_t row = 0; row < bikes.size(); ++row ) {
            for( std::size_t column = 0; column < bikes[row].size(); ++column ) {
                const char *id = bikes[row][column];
                if( id && !parked( id, static_cast<int>( column ) * 6 - 9,
                                   static_cast<int>( row ) * 5 - 10, 0 ) ) {
                    SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Vehicle QA: could not place %s", id );
                    return;
                }
            }
        }
        here.build_map_cache( start.z() );
        here.invalidate_visibility_cache();
        g->invalidate_main_ui_adaptor();
        vehicle_qa_ready = true;
        return;
    }
    const bool pickup = std::getenv( "CDDA_FP3D_VEHICLE_QA_PICKUP" ) != nullptr;
    vehicle *car = parked( pickup ? "pickup" : "car", 3, -2, 0 );
    vehicle *wreck = parked( "car_mini", -4, 5, 180 );
    if( !car || !wreck || !parked( "bicycle", 3, 4, 90 ) ||
        !parked( "motorcycle", 6, 4, 0 ) || !parked( "motorcycle_3wheel", -5, -3, 45 ) ||
        !parked( "scompact_tandem_electric_2wheel_hboard", -4, -8, 0 ) ||
        !parked( "rolling_trash_can", 7, 0, 225 ) ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Vehicle QA: could not place the native fixture" );
        return;
    }
    for( vehicle *test : { car, wreck } ) {
        for( int i = 0; i < test->part_count(); ++i ) {
            if( test->part( i ).open && !test->part( i ).is_fake ) {
                test->close( here, i );
            }
        }
    }
    if( pickup ) {
        for( int i = 0; i < car->part_count(); ++i ) {
            const auto &part = car->part( i );
            if( !part.is_fake && part.mount.y() == -1 && part.info().id.str() == "door" ) {
                car->open( here, i );
                break;
            }
        }
    }
    bool opened = false;
    bool broke_frame = false;
    bool broke_glass = false;
    std::optional<point_rel_ms> removed_roof;
    for( int i = 0; i < wreck->part_count(); ++i ) {
        auto &part = wreck->part( i );
        if( part.is_fake || part.removed ) {
            continue;
        }
        const auto id = part.info().id.str();
        if( id == "door" && !opened ) {
            wreck->open( here, i );
            opened = true;
        } else if( id == "frame" && part.mount.y() == 0 && !broke_frame ) {
            wreck->set_hp( part, 0, false );
            broke_frame = true;
        } else if( id == "windshield" && !broke_glass ) {
            wreck->set_hp( part, 0, false );
            broke_glass = true;
        } else if( id == "roof" && !removed_roof ) {
            removed_roof = part.mount;
            wreck->remove_part( part );
        }
    }
    if( std::getenv( "CDDA_FP3D_VEHICLE_QA_REPAIR" ) ) {
        for( int i = 0; i < wreck->part_count(); ++i ) {
            auto &part = wreck->part( i );
            if( part.is_fake || part.removed ) {
                continue;
            }
            if( part.open ) {
                wreck->close( here, i );
            }
            if( part.is_broken() ) {
                wreck->set_hp( part, part.info().durability, false, 0 );
            }
        }
        // Fit an alternate native panel on the restored mount to exercise
        // a mixed roof after a real install, repair and close operation.
        if( !removed_roof || wreck->install_part( here, *removed_roof, vpart_id( "hdroof" ) ) < 0 ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Vehicle QA: replacement roof install failed" );
            return;
        }
    }
    if( std::getenv( "CDDA_FP3D_VEHICLE_QA_INTERIOR" ) ) {
        for( int i = 0; i < car->part_count(); ++i ) {
            if( car->part( i ).info().id.str() == "controls" ) {
                here.board_vehicle( here.get_bub( car->mount_to_tripoint_abs( car->part( i ).mount ) ),
                                    &you );
                break;
            }
        }
        fp3d_compositor::restore_view_mode( "first_person" );
    }
    here.build_map_cache( start.z() );
    here.invalidate_visibility_cache();
    g->invalidate_main_ui_adaptor();
    vehicle_qa_ready = true;
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Vehicle QA ready: open=%d frame=%d glass=%d roof_removed=%d",
                 opened, broke_frame, broke_glass, removed_roof.has_value() );
}

// Only the explicitly named disposable QA world can be modified.
enum class water_qa_step {
    setup, air, dive, submerged, surface, surfaced, start_rain, rain, enter_overhead,
    overhead, switch_pack, disable_pack, native, done
};
water_qa_step water_step = water_qa_step::setup;
bool water_capture_pending = false;
bool water_second_pack = false;
std::optional<weather_type_id> water_original_weather;
Uint64 water_next_action = 0;

const char *iris_water_qa_switch_pack()
{
    static const char *pack = std::getenv( "CDDA_FP3D_IRIS_WATER_QA_SWITCH_PACK" );
    return pack && *pack ? pack : nullptr;
}

void set_water_qa_weather( const weather_type_id &id )
{
    auto &weather = get_weather();
    weather.weather_override = id;
    weather.set_nextweather( calendar::turn );
    get_map().invalidate_visibility_cache();
    g->invalidate_main_ui_adaptor();
}

void setup_water_qa()
{
    if( !iris_water_qa_directory() || water_step != water_qa_step::setup || !world_generator ||
        !world_generator->active_world || world_generator->active_world->world_name != "Iris_Water_QA" ) {
        return;
    }
    auto &here = get_map();
    auto &you = get_avatar();
    const auto center = you.pos_bub( here );
    constexpr int radius = 8;
    if( !here.inbounds( center + tripoint_rel_ms( -radius, -radius, -1 ) ) ||
        !here.inbounds( center + tripoint_rel_ms( radius, radius, 1 ) ) ) {
        return;
    }
    you.cancel_activity();
    you.clear_destination();
    you.set_skill_level( skill_id( "swimming" ), 8 );
    if( fp3d_compositor::saved_view_mode() != "first_person" ) {
        fp3d_compositor::restore_view_mode( "first_person" );
    }
    const std::array<ter_id, radius + 1> terrain{
        ter_str_id( "t_water_dp" ).id(), ter_str_id( "t_water_dp" ).id(),
        ter_str_id( "t_water_sh" ).id(), ter_str_id( "t_water_moving_dp" ).id(),
        ter_str_id( "t_swater_dp" ).id(), ter_str_id( "t_sewage" ).id(),
        ter_str_id( "t_puddle" ).id(), ter_str_id( "t_water_pool" ).id(),
        ter_str_id( "t_grass" ).id()
    };
    const auto open = ter_str_id( "t_open_air" ).id();
    const auto volume = ter_str_id( "t_water_cube" ).id();
    const auto empty = furn_str_id( "f_null" ).id();
    for( int x = -radius; x <= radius; ++x ) {
        for( int y = -radius; y <= radius; ++y ) {
            const auto surface = center + tripoint_rel_ms( x, y, 0 );
            const int ring = std::max( std::abs( x ), std::abs( y ) );
            here.furn_set( surface, empty );
            here.ter_set( surface, terrain[ring] );
            // Give the fixture clear sight lines and open sky.
            for( int z = surface.z() + 1; z <= OVERMAP_HEIGHT; ++z ) {
                const tripoint_bub_ms above( surface.x(), surface.y(), z );
                here.furn_set( above, empty );
                here.ter_set( above, open );
            }
            if( ring <= 4 ) {
                const auto below = surface + tripoint_rel_ms::below;
                here.furn_set( below, empty );
                here.ter_set( below, volume );
            }
        }
    }
    here.build_map_cache( center.z() );
    if( iris_water_qa_switch_pack() ) {
        water_original_weather = get_weather().weather_override;
        set_water_qa_weather( weather_type_id( "sunny" ) );
    }
    here.invalidate_visibility_cache();
    g->invalidate_main_ui_adaptor();
    water_step = water_qa_step::air;
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris water QA isolated fixture ready" );
}

bool frame_sampling_requested()
{
    static const bool enabled = []() {
        const char *value = std::getenv( "CDDA_FP3D_FRAME_SELFTEST" );
        return value && std::strcmp( value, "1" ) == 0;
    }
    ();
    return enabled;
}

// Record conditions at the memory probe cadence, including both endpoints.
// Use explicit scenario labels, never player names, save paths or hostnames.
constexpr std::string_view condition_columns =
    "frame,elapsed_ms,scenario,route,save_id,width,height,viewport_width,viewport_height,"
    "cpu_threads,ram_mb,backend,gpu,driver,driver_version,fps_limit,vsync_setting,vsync_actual,"
    "upscale_setting,framegen_setting,worker_setting,shaderpack,iris_active,iris_brightness,"
    "weather,turn,x,y,z\n";

std::string sample_conditions( SDL_Renderer *renderer, unsigned long frame, double elapsed,
                               int width, int height )
{
    const auto label = []( const char *key ) {
        const char *value = std::getenv( key );
        return csv_field( value ? value : "" );
    };
    const auto viewport = fp3d_compositor::viewport_pixels();
    auto *device = SDL_GetGPURendererDevice( renderer );
    const char *backend = device ? SDL_GetGPUDeviceDriver( device ) : SDL_GetRendererName( renderer );
    const char *gpu = "";
    const char *driver = "";
    const char *version = "";
#if defined(SDL_PROP_GPU_DEVICE_NAME_STRING)
    if( const auto props = device ? SDL_GetGPUDeviceProperties( device ) : 0 ) {
        gpu = SDL_GetStringProperty( props, SDL_PROP_GPU_DEVICE_NAME_STRING, "" );
        driver = SDL_GetStringProperty( props, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, "" );
        version = SDL_GetStringProperty( props, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, "" );
    }
#endif
    std::ostringstream row;
    row << std::setprecision( 15 ) << frame << ',' << elapsed << ','
        << label( "CDDA_FP3D_QA_SCENARIO" ) << ',' << label( "CDDA_FP3D_QA_ROUTE" ) << ','
        << label( "CDDA_FP3D_QA_SAVE_ID" ) << ',' << width << ',' << height << ','
        << viewport[2] << ',' << viewport[3] << ',' << SDL_GetNumLogicalCPUCores() << ','
        << SDL_GetSystemRAM() << ',' << csv_field( backend ? backend : "" ) << ','
        << csv_field( gpu ) << ',' << csv_field( driver ) << ',' << csv_field( version ) << ','
        << get_option<int>( "FP3D_FPS_LIMIT" ) << ',' << get_option<bool>( "FP3D_VSYNC" ) << ',';
    int vsync = 0;
    if( SDL_GetRenderVSync( renderer, &vsync ) ) {
        row << vsync;
    }
    const auto pos = get_avatar().pos_abs();
    row << ',' << csv_field( get_option<std::string>( "FP3D_UPSCALE" ) ) << ','
        << get_option<bool>( "FP3D_FRAMEGEN" ) << ','
        << get_option<bool>( "FP3D_EXPERIMENTAL_TERRAIN_THREAD" ) << ','
        << csv_field( fp3d_shaderpacks::selected() ) << ','
        << fp3d_shaderpacks::iris_gpu_frame_active() << ','
        << get_option<float>( "FP3D_IRIS_BRIGHTNESS" ) << ','
        << csv_field( get_weather().weather_id.str() ) << ',' << to_turn<int>( calendar::turn ) << ','
        << pos.x() << ',' << pos.y() << ',' << pos.z() << '\n';
    return row.str();
}

struct frame_sample_state {
    Uint64 warmup = 0;
    Uint64 started = 0;
    Uint64 previous = 0;
    bool done = false;
    int width = 0;
    int height = 0;
    bool resized = false;
    size_t unfocused = 0;
    size_t iris_inactive_presents = 0;
    size_t moving_captures = 0;
    std::size_t realtime_steps = 0;
    std::size_t realtime_peak_monsters = 0;
    std::size_t realtime_frames_with_dropped_time = 0;
    double realtime_dropped_ms = 0;
    struct simulation_sample {
        unsigned long frame;
        int steps;
        double dropped_ms;
        std::size_t monsters;
        std::uint64_t tick;
        bool live_menu;
        double admitted_ms;
        double remainder_ms;
    };
    std::vector<simulation_sample> simulation_samples;
    tripoint_abs_ms position;
    time_point turn;
    double first_move_ms = -1;
    double last_move_ms = -1;
    struct memory_sample {
        unsigned long frame;
        double elapsed_ms;
        memory_reading reading;
    };
    std::unique_ptr<memory_probe> memory;
    std::vector<memory_sample> memory_samples;
    std::vector<std::string> conditions;
    struct region_sample {
        unsigned long frame;
        unsigned generation;
        scene_changes::update changes;
    };
    std::optional<scene_changes> regions;
    std::vector<region_sample> region_samples;
    std::vector<double> intervals;
    frame_work current;
    std::vector<frame_work> frames;
    std::optional<std::uint64_t> previous_cpu;
    std::vector<double> captures;
    std::vector<double> detail_costs;
    std::vector<double> distant_costs;
    std::vector<double> perception_costs;
    std::vector<double> cell_costs;
    std::vector<double> prepare_totals;
    std::vector<double> prepare_player;
    std::vector<double> prepare_extra;
    std::vector<double> prepare_visibility;
    std::vector<double> full_captures;
    std::vector<double> capture_tails;
    std::vector<double> material_costs;
    std::vector<double> scene_cpu;
    // Building geometry: the static index/regroup block and the chunk pass,
    // also split by whether a vehicle was in view, because the two halves of a
    // city route exercise different invalidation paths.
    std::vector<double> scene_index;
    std::vector<double> scene_chunk_pass;
    std::vector<double> scene_index_vehicles;
    std::vector<double> scene_chunk_pass_vehicles;
    // Whole-step accounting: how much synchronous work one presented frame pays.
    unsigned long presents = 0;
    unsigned long prepare_calls = 0;
    unsigned long prepare_extra_calls = 0;
    unsigned long capture_calls = 0;
    unsigned long publish_calls = 0;
    unsigned long material_calls = 0;
    unsigned long scene_draws = 0;
    unsigned long indexed_cells = 0;
    unsigned long scene_chunks = 0;
    unsigned long scene_rebuilt = 0;
    unsigned long landscape_chunks = 0;
    unsigned long landscape_rebuilt = 0;
    unsigned long scene_draws_vehicles = 0;
    unsigned long scene_forced_rebuilds = 0;
    unsigned long scene_changed_rebuilds = 0;
    unsigned long scene_index_rebuilds = 0;
    double scene_index_ms = 0;
    double scene_chunk_pass_ms = 0;
    std::map<std::string, std::vector<double>> stage_costs;
    struct timestamp_entry {
        unsigned long frame;
        unsigned long action;
        std::shared_ptr<gpu_time_batch> batch;
    };
    std::vector<timestamp_entry> submissions;
    struct trace_entry {
        std::string stage;
        double milliseconds;
        Uint64 at;
        unsigned long action;
        unsigned long frame;
        unsigned long generation;
        tripoint_abs_ms position;
        int turn;
    };
    unsigned long action = 0;
    std::vector<trace_entry> trace;
    std::vector<std::string> native_states;
    struct gpu_buffer_entry {
        unsigned long action;
        unsigned long frame;
        gpu_buffer_frame data;
    };
    struct model_upload {
        unsigned long frame;
        unsigned bytes;
        unsigned budget;
        double cpu_ms;
    };
    std::vector<model_upload> model_uploads;
    std::vector<gpu_buffer_entry> gpu_buffers;
    struct iris_record {
        unsigned long frame;
        std::optional<size_t> submission;
        iris_pass_cost pass;
    };
    std::vector<iris_record> iris_records;
};
frame_sample_state frame_samples;
bool world_ready = false;

void log_frame_distribution( const char *name, std::vector<double> values )
{
    if( values.empty() ) {
        DebugLog( D_INFO, D_MAIN ) << "fp3d: FRAME_SELFTEST " << name << ", samples=0";
        return;
    }
    std::sort( values.begin(), values.end() );
    const auto percentile = [&]( double p ) {
        return values[static_cast<size_t>( std::ceil( p * values.size() ) ) - 1];
    };
    DebugLog( D_INFO, D_MAIN ) << "fp3d: FRAME_SELFTEST " << name << ", samples=" << values.size()
                               << ", mean_ms=" << std::accumulate( values.begin(), values.end(), 0.0 ) / values.size()
                               << ", p50_ms=" << percentile( .50 ) << ", p95_ms=" << percentile( .95 )
                               << ", p99_ms=" << percentile( .99 ) << ", max_ms=" << values.back();
}

void check_idle_world()
{
    static const bool requested = []() {
        const char *value = std::getenv( "CDDA_FP3D_IDLE_SELFTEST" );
        return value && std::strcmp( value, "1" ) == 0;
    }
    ();
    static unsigned stage = 0;
    if( !requested || stage == 2 || !world_ready || !g || g->new_game ||
        !fp3d_compositor::turn_based() ) {
        return;
    }
    static Uint32 started = 0;
    static tripoint_abs_ms position;
    static time_point turn;
    static int moves = 0;
    static int stamina = 0;
    static int hp = 0;
    static int hunger = 0;
    static int thirst = 0;
    static cata_default_random_engine engine;
    const avatar &you = get_avatar();
    if( stage == 0 ) {
        started = SDL_GetTicks();
        position = you.pos_abs();
        turn = calendar::turn;
        moves = you.get_moves();
        stamina = you.get_stamina();
        hp = you.get_hp();
        hunger = you.get_hunger();
        thirst = you.get_thirst();
        engine = rng_get_engine();
        stage = 1;
        DebugLog( D_INFO, D_MAIN ) << "fp3d: IDLE_SELFTEST begin, duration_ms=60000, turn="
                                   << to_turn<int>( turn ) << ", moves=" << moves;
    } else if( SDL_GetTicks() - started >= 60000 ) {
        const bool unchanged = position == you.pos_abs() && turn == calendar::turn &&
                               moves == you.get_moves() && stamina == you.get_stamina() &&
                               hp == you.get_hp() && hunger == you.get_hunger() &&
                               thirst == you.get_thirst() && engine == rng_get_engine();
        stage = 2;
        DebugLog( D_INFO, D_MAIN ) << "fp3d: IDLE_SELFTEST complete, elapsed_ms="
                                   << SDL_GetTicks() - started << ", passed=" << unchanged
                                   << ", turn=" << to_turn<int>( calendar::turn )
                                   << ", moves=" << you.get_moves();
    }
}
}
turn_probe::turn_probe( const char *initial_stage ) : current( initial_stage )
{
    if( frame_sampling_requested() && world_ready && !frame_samples.done ) {
        started = SDL_GetPerformanceCounter();
    }
}
void sample_world_submission( draw_probe &draws, std::shared_ptr<gpu_time_batch> batch )
{
    if( !sampling_gpu_buffers() ) {
        return;
    }
    std::optional<size_t> submission;
    if( batch ) {
        submission = frame_samples.submissions.size();
        frame_samples.submissions.push_back( { frame_samples.presents, frame_samples.action,
                                              std::move( batch ) } );
    }
    for( auto &pass : draws.iris_passes ) {
        frame_samples.iris_records.push_back( { frame_samples.presents, submission, std::move( pass ) } );
    }
}

turn_probe::~turn_probe()
{
    stage( "end" );
}
void turn_probe::stage( const char *name )
{
    if( std::getenv( "CDDA_NATIVE_MENU_DEMO" ) &&
        std::getenv( "CDDA_FP3D_QA_MENU_TURN_TRACE" ) ) {
        std::fprintf( stderr, "[menu-turn] %s\n", name );
        std::fflush( stderr );
    }
    if( !started ) {
        return;
    }
    const auto now = SDL_GetPerformanceCounter();
    const double milliseconds = ( now - started ) * 1000.0 / SDL_GetPerformanceFrequency();
    if( frame_samples.started && !frame_samples.done && started >= frame_samples.started ) {
        stage_sample( current, milliseconds );
    }
    if( milliseconds >= 50 && g && !g->new_game ) {
        DebugLog( D_INFO, D_MAIN ) << "fp3d: FRAME_SELFTEST native_stage=" << current
                                   << ", ms=" << milliseconds << ", turn=" << to_turn<int>( calendar::turn )
                                   << ", queued_steps=" << get_avatar().get_auto_move_route().size();
    }
    current = name;
    started = now;
}

void action_boundary()
{
    if( g && !g->new_game ) {
        setup_water_qa();
        setup_feature_qa();
        setup_vehicle_qa();
        setup_model_qa();
        continue_movement_qa();
        if( movement_qa_start && movement_qa_path() == movement_qa_route::cross_submaps &&
            movement_qa_pass != movement_qa_mode::done ) {
            static std::optional<tripoint_abs_sm> last_origin;
            const auto origin = get_map().get_abs_sub();
            if( last_origin && *last_origin != origin ) {
                stage_sample( "iris_movement_map_shift", 0 );
            }
            last_origin = origin;
        }
    }
    if( !world_ready && g && !g->new_game ) {
        world_ready = true;
        if( frame_sampling_requested() ) {
            DebugLog( D_INFO, D_MAIN ) << "fp3d: FRAME_SELFTEST native action boundary, turn="
                                       << to_turn<int>( calendar::turn ) << ", moves=" << get_avatar().get_moves()
                                       << ", queued_steps=" << get_avatar().get_auto_move_route().size();
        }
    }
}

bool vehicle_fixture_ready()
{
    return vehicle_qa_ready;
}

void realtime_world_ready()
{
    world_ready = true;
}

bool sampling_realtime_frames()
{
    return frame_sampling_requested() && frame_samples.started && !frame_samples.done;
}

void realtime_frame_finished( const realtime::frame_update &update, std::size_t active_monsters,
                              std::uint64_t tick, bool live_menu )
{
    using milliseconds = std::chrono::duration<double, std::milli>;
    auto &state = frame_samples;
    const auto dropped_ms = milliseconds( update.dropped ).count();
    const auto steps = update.steps;
    state.simulation_samples.push_back( { state.presents, steps, dropped_ms, active_monsters,
        tick, live_menu, milliseconds( update.admitted ).count(), milliseconds( update.remainder ).count()
    } );
    state.realtime_steps += steps;
    state.realtime_peak_monsters = std::max( state.realtime_peak_monsters, active_monsters );
    state.realtime_frames_with_dropped_time += dropped_ms > 0 && state.current.dropped_ms == 0;
    state.current.dropped_ms += dropped_ms;
    state.current.steps += steps;
    state.realtime_dropped_ms += dropped_ms;
}

const char *iris_feature_qa_directory()
{
    return feature_qa_ready && !movement_qa_enabled() ? feature_qa_path() : nullptr;
}

void iris_feature_qa_disable_lights()
{
    feature_qa_lights_off = feature_qa_ready;
}

void action_started()
{
    if( frame_sampling_requested() && !frame_samples.done ) {
        ++frame_samples.action;
        stage_sample( "native_action_start", 0 );
    }
}
void native_turn_finished()
{
    if( !frame_sampling_requested() || !frame_samples.started || frame_samples.done ) {
        return;
    }
    stage_sample( "native_turn_complete", 0 );
    const avatar &you = get_avatar();
    // Copying/streaming the engine observes its state without consuming RNG.
    std::ostringstream state;
    const auto p = you.pos_abs();
    state << frame_samples.action << ',' << to_turn<int>( calendar::turn ) << ','
          << p.x() << ',' << p.y() << ',' << p.z() << ',' << you.get_moves() << ','
          << you.get_stamina() << ',' << you.get_hp() << ',' << rng_get_engine();
    std::vector<std::array<int, 5>> creatures;
    const auto add = [&]( const Creature &critter ) {
        const auto pos = critter.pos_abs();
        creatures.push_back( { pos.x(), pos.y(), pos.z(), critter.get_hp(), critter.get_moves() } );
    };
    for( const monster &mon : g->all_monsters() ) {
        add( mon );
    }
    for( const npc &who : g->all_npcs() ) {
        add( who );
    }
    std::sort( creatures.begin(), creatures.end() );
    uint64_t digest = 14695981039346656037ULL;
    for( const auto &critter : creatures ) {
        for( const int value : critter ) {
            digest = ( digest ^ static_cast<uint32_t>( value ) ) * 1099511628211ULL;
        }
    }
    state << ',' << creatures.size() << ',' << digest;
    frame_samples.native_states.push_back( state.str() );
}
void snapshot_costs( double detail_ms, double distant_ms, double perception_ms, double cells_ms )
{
    if( frame_sampling_requested() && frame_samples.started && !frame_samples.done ) {
        frame_samples.detail_costs.push_back( detail_ms );
        frame_samples.distant_costs.push_back( distant_ms );
        frame_samples.perception_costs.push_back( perception_ms );
        frame_samples.cell_costs.push_back( cells_ms );
    }
}
void snapshot_captured( double milliseconds )
{
    if( frame_sampling_requested() && frame_samples.started && !frame_samples.done ) {
        frame_samples.captures.push_back( milliseconds );
        ++frame_samples.capture_calls;
        const auto position = get_avatar().pos_abs();
        if( position != frame_samples.position ) {
            frame_samples.position = position;
            ++frame_samples.moving_captures;
            const double elapsed = ( SDL_GetPerformanceCounter() - frame_samples.started ) *
                                   1000.0 / SDL_GetPerformanceFrequency();
            if( frame_samples.first_move_ms < 0 ) {
                frame_samples.first_move_ms = elapsed;
            }
            frame_samples.last_move_ms = elapsed;
        }
    }
}
void snapshot_full_capture( double full_ms, double tail_ms )
{
    if( frame_sampling_requested() && frame_samples.started && !frame_samples.done ) {
        frame_samples.current.snapshot_ms += full_ms;
        frame_samples.full_captures.push_back( full_ms );
        frame_samples.capture_tails.push_back( tail_ms );
    }
}
void prepare_costs( double total_ms, double player_layer_ms, double extra_layers_ms,
                    double visibility_ms, int extra_layer_calls )
{
    if( frame_sampling_requested() && frame_samples.started && !frame_samples.done ) {
        frame_samples.prepare_totals.push_back( total_ms );
        frame_samples.prepare_player.push_back( player_layer_ms );
        frame_samples.prepare_extra.push_back( extra_layers_ms );
        frame_samples.prepare_visibility.push_back( visibility_ms );
        ++frame_samples.prepare_calls;
        frame_samples.prepare_extra_calls += static_cast<unsigned long>( extra_layer_calls );
    }
}
void publish_called()
{
    if( frame_sampling_requested() && frame_samples.started && !frame_samples.done ) {
        ++frame_samples.publish_calls;
    }
}
void material_prepare( double milliseconds )
{
    if( frame_sampling_requested() && frame_samples.started && !frame_samples.done ) {
        frame_samples.material_costs.push_back( milliseconds );
        ++frame_samples.material_calls;
    }
}
void scene_draw( double cpu_ms, int indexed_cells, int chunks, int rebuilt, int landscape_chunks,
                 int landscape_rebuilt )
{
    if( frame_sampling_requested() && frame_samples.started && !frame_samples.done ) {
        frame_samples.current.scene_ms += cpu_ms;
        frame_samples.scene_cpu.push_back( cpu_ms );
        ++frame_samples.scene_draws;
        frame_samples.indexed_cells += static_cast<unsigned long>( indexed_cells );
        frame_samples.scene_chunks += static_cast<unsigned long>( chunks );
        frame_samples.scene_rebuilt += static_cast<unsigned long>( rebuilt );
        frame_samples.landscape_chunks += static_cast<unsigned long>( landscape_chunks );
        frame_samples.landscape_rebuilt += static_cast<unsigned long>( landscape_rebuilt );
    }
}
void scene_geometry( double index_ms, double chunk_pass_ms, int forced_rebuilds,
                     int changed_rebuilds, int visible_vehicles )
{
    if( frame_sampling_requested() && frame_samples.started && !frame_samples.done ) {
        auto &state = frame_samples;
        state.scene_index.push_back( index_ms );
        state.scene_chunk_pass.push_back( chunk_pass_ms );
        state.scene_index_ms += index_ms;
        state.scene_chunk_pass_ms += chunk_pass_ms;
        state.scene_forced_rebuilds += static_cast<unsigned long>( forced_rebuilds );
        state.scene_changed_rebuilds += static_cast<unsigned long>( changed_rebuilds );
        if( forced_rebuilds > 0 ) {
            ++state.scene_index_rebuilds;
        }
        if( visible_vehicles > 0 ) {
            ++state.scene_draws_vehicles;
            state.scene_index_vehicles.push_back( index_ms );
            state.scene_chunk_pass_vehicles.push_back( chunk_pass_ms );
        }
    }
}
bool sampling_gpu_buffers()
{
    return frame_samples.started && !frame_samples.done;
}

bool iris_water_qa_sampling()
{
    if( water_capture_pending ) {
        return false;
    }
    if( water_step == water_qa_step::air && iris_water_qa_switch_pack() ) {
        return !water_next_action || SDL_GetTicks() >= water_next_action;
    }
    return water_step == water_qa_step::air || water_step == water_qa_step::submerged ||
           water_step == water_qa_step::surfaced ||
           ( ( water_step == water_qa_step::overhead || water_step == water_qa_step::rain ) &&
             SDL_GetTicks() >= water_next_action );
}

bool iris_water_qa_depth_requested()
{
    return water_step == water_qa_step::air && iris_water_qa_sampling() &&
           ( !iris_water_qa_switch_pack() || water_next_action ) &&
           std::getenv( "CDDA_FP3D_IRIS_WATER_QA_DEPTH" );
}

void iris_water_qa_save_depth( SDL_GPUDevice *device, SDL_GPUFence *fence,
                              SDL_GPUTransferBuffer *buffer, std::uint32_t width, std::uint32_t height )
{
    if( !buffer || !SDL_WaitForGPUFences( device, true, &fence, 1 ) ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris water QA depth readback unavailable: %s", SDL_GetError() );
        return;
    }
    const auto *bytes = static_cast<const char *>( SDL_MapGPUTransferBuffer( device, buffer, false ) );
    if( !bytes ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris water QA could not map depth: %s", SDL_GetError() );
        return;
    }
    const auto plane_bytes = static_cast<std::streamsize>( width ) * height * sizeof( float );
    const char *name = water_second_pack ? "switched-surface-depth.raw" : "surface-depth.raw";
    std::ofstream file( std::string( iris_water_qa_directory() ) + "/" + name, std::ios::binary );
    file.write( bytes, 3 * plane_bytes );
    file.close();
    SDL_UnmapGPUTransferBuffer( device, buffer );
    if( file ) {
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                     "Iris water QA depth readback: %ux%u, float32, water input, opaque sample, water output",
                     width, height );
    } else {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris water QA could not save depth readback" );
    }
}

void iris_water_qa_submitted( const fp3d_snapshot::scene_snapshot &scene, int eye_in_water,
                             unsigned water_instances, float eye_height, bool overhead,
                             unsigned weather_quads, bool pack_weather )
{
    const bool expect_overhead = water_step == water_qa_step::overhead;
    if( !water_instances || overhead != expect_overhead ||
        ( eye_in_water != ( water_step == water_qa_step::submerged ? 1 : 0 ) ) ) {
        return;
    }
    if( water_step == water_qa_step::rain &&
        ( !scene.weather.outdoors || scene.weather.particles != fp3d_weather::precipitation::rain ||
          !weather_quads ) ) {
        return;
    }
    if( !water_next_action && water_step == water_qa_step::air && iris_water_qa_switch_pack() ) {
        water_next_action = SDL_GetTicks() + 1500;
        return;
    }
    if( !iris_water_qa_sampling() ) {
        return;
    }
    std::map<std::string, unsigned> found;
    for( const auto &cell : scene.cells ) {
        if( cell.water && cell.known == fp3d_snapshot::knowledge::visible && !cell.exterior_only ) {
            ++found[cell.terrain];
        }
    }
    std::ostringstream types;
    for( const auto &[id, count] : found ) {
        types << ' ' << id << '=' << count;
    }
    SDL_LogInfo( SDL_LOG_CATEGORY_RENDER,
                 "Iris water QA submitted eye=%d height=%.2f instances=%u overhead=%d pack=%s at z=%d turn=%d rain=%d weather_quads=%u pack_weather=%d%s",
                 eye_in_water, eye_height, water_instances, overhead, fp3d_shaderpacks::selected().c_str(),
                 scene.origin.z(), to_turn<int>( calendar::turn ),
                 scene.weather.particles == fp3d_weather::precipitation::rain,
                 weather_quads, pack_weather && weather_quads > 0, types.str().c_str() );
    water_capture_pending = true;
}

void iris_water_qa_native_submitted( bool overhead )
{
    if( water_step == water_qa_step::native && overhead && !water_capture_pending ) {
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris water QA submitted native 3D with no shader pack" );
        water_capture_pending = true;
    }
}

void iris_water_qa_capture( SDL_Renderer *renderer )
{
    if( pending_model_frame && model_qa_path() ) {
        const auto path = std::string( model_qa_path() ) + "/stage-" +
                          std::to_string( pending_model_frame ) + ".bmp";
        SDL_Surface_Ptr pixels( SDL_RenderReadPixels( renderer, nullptr ) );
        if( pixels && SDL_SaveBMP( pixels.get(), path.c_str() ) ) { pending_model_frame = 0; }
    }
    if( !water_capture_pending ) {
        return;
    }
    const char *name = water_second_pack ? "switched-surfaced" : "surfaced";
    switch( water_step ) {
        case water_qa_step::air:
            name = water_second_pack ? "switched-surface" : "surface";
            break;
        case water_qa_step::submerged:
            name = water_second_pack ? "switched-underwater" : "underwater";
            break;
        case water_qa_step::overhead:
            name = water_second_pack ? "switched" : "overhead";
            break;
        case water_qa_step::rain:
            name = water_second_pack ? "switched-rain" : "rain";
            break;
        case water_qa_step::native:
            name = "native";
            break;
        default:
            break;
    }
    const std::string path = std::string( iris_water_qa_directory() ) + "/" + name + ".bmp";
    std::unique_ptr<SDL_Surface, decltype( &SDL_DestroySurface )> pixels(
        SDL_RenderReadPixels( renderer, nullptr ), SDL_DestroySurface );
    if( !pixels || !SDL_SaveBMP( pixels.get(), path.c_str() ) ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris water QA could not save %s: %s", name, SDL_GetError() );
        water_step = water_qa_step::done;
    } else {
        if( water_step == water_qa_step::surfaced ) {
            water_step = iris_water_qa_switch_pack() ? water_qa_step::start_rain : water_qa_step::done;
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris water QA saved surface, underwater and resurfaced frames" );
        } else if( water_step == water_qa_step::rain ) {
            water_step = water_qa_step::enter_overhead;
        } else if( water_step == water_qa_step::overhead ) {
            water_step = water_second_pack ? water_qa_step::disable_pack : water_qa_step::switch_pack;
        } else if( water_step == water_qa_step::native ) {
            water_step = water_qa_step::done;
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris water QA saved both pack sequences and native frame" );
        } else {
            water_step = water_step == water_qa_step::air ? water_qa_step::dive : water_qa_step::surface;
            water_next_action = SDL_GetTicks() + 500;
        }
    }
    water_capture_pending = false;
}

void observe_scene_changes( const fp3d_snapshot::scene_snapshot &scene, unsigned atlas,
                            std::uint64_t lighting_revision )
{
    auto &state = frame_samples;
    if( state.regions && sampling_gpu_buffers() ) {
        state.region_samples.push_back( { state.presents, scene.render_generation,
                                         state.regions->observe( scene, atlas, lighting_revision ) } );
    }
}

void sample_model_upload( unsigned bytes, unsigned budget, double cpu_ms )
{
    if( sampling_gpu_buffers() ) {
        frame_samples.model_uploads.push_back( { frame_samples.presents, bytes, budget, cpu_ms } );
    }
}

void sample_gpu_buffers( const gpu_buffer_frame &frame )
{
    if( sampling_gpu_buffers() ) {
        frame_samples.gpu_buffers.push_back( { frame_samples.action, frame_samples.presents, frame } );
        auto &work = frame_samples.current;
        ++work.submissions;
        // Page prefixes and merged gaps are subsets of the instance transfers.
        work.upload_bytes += frame.resident_upload_bytes + frame.dynamic_upload_bytes +
                             frame.instance_upload_bytes + frame.resident_instance_upload_bytes +
                             frame.command_upload_bytes + frame.pbr_upload_bytes + frame.compute_upload_bytes +
                             frame.light_compute_upload_bytes + frame.light_vertex_upload_bytes;
        work.draws += std::uint64_t( frame.direct_draw_calls ) + frame.indirect_draw_calls;
        work.visible_chunks += frame.camera_visible_chunks;
        work.hits += frame.model_cache_hits;
        work.misses += frame.model_cache_misses;
        work.static_hits += frame.static_draw_hits;
        work.static_builds += frame.static_draw_builds;
        work.mesh_stage_ms += frame.mesh_stage_cpu_ms;
    }
}

void stage_sample( const char *name, double milliseconds )
{
    if( frame_sampling_requested() && frame_samples.started && !frame_samples.done ) {
        const std::string_view stage( name );
        auto &work = frame_samples.current;
        if( stage == "realtime_step" ) {
            work.simulation_ms += milliseconds;
        } else if( stage == "display_swapchain" ) {
            work.swapchain_ms += milliseconds;
        } else if( stage == "gpu_prepare_spatial_index" || stage == "gpu_prepare_background_terrain_ready" ) {
            // The optional worker splits the main-thread index phase in two.
            work.terrain_index_ms += milliseconds;
        } else if( stage == "gpu_prepare_terrain_gather" ) {
            work.terrain_gather_ms += milliseconds;
        } else if( stage == "gpu_prepare_landscape_gather" ) {
            work.landscape_gather_ms += milliseconds;
        }
        frame_samples.stage_costs[name].push_back( milliseconds );
        frame_samples.trace.push_back( { name, milliseconds, SDL_GetPerformanceCounter(),
                                        frame_samples.action, frame_samples.presents,
                                        frame_samples.publish_calls, get_avatar().pos_abs(),
                                        to_turn<int>( calendar::turn ) } );
    }
}
void iris_loading_progress_drawn( SDL_Renderer *renderer, std::size_t completed, std::size_t total )
{
    if( movement_qa_pass != movement_qa_mode::reload_iris || movement_qa_reload_bar_captured ||
        !completed || completed >= total ) {
        return;
    }
    const std::string path = std::string( feature_qa_path() ) + "/iris-hot-load.bmp";
    SDL_Surface_Ptr pixels( SDL_RenderReadPixels( renderer, nullptr ) );
    movement_qa_reload_bar_captured = pixels && SDL_SaveBMP( pixels.get(), path.c_str() );
    if( movement_qa_reload_bar_captured ) {
        SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris hot load QA captured progress %zu/%zu", completed, total );
    }
}

void presented( SDL_Renderer *renderer )
{
    if( movement_qa_pass == movement_qa_mode::reload_iris ) {
        const auto progress = fp3d_shaderpacks::loading_progress();
        if( progress.phase == fp3d_shaderpacks::iris_load_phase::failed ) {
            movement_qa_pass = movement_qa_mode::done;
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris movement QA stopped: hot load failed: %s",
                         progress.error.c_str() );
        } else if( progress.phase == fp3d_shaderpacks::iris_load_phase::ready ) {
            movement_qa_pass = movement_qa_mode::done;
            if( movement_qa_reload_bar_captured ) {
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris movement QA complete" );
            } else {
                SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris movement QA stopped: missing hot load progress frame" );
            }
        }
        return;
    }
    if( movement_qa_pass == movement_qa_mode::native && frame_samples.done ) {
        frame_samples = {};
    }
    if( !frame_sampling_requested() || frame_samples.done ) {
        return;
    }
    auto &state = frame_samples;
    if( !world_ready || !g || g->new_game ) {
        if( state.started ) {
            state.regions.reset();
            state.memory.reset();
            state.done = true;
            DebugLog( D_WARNING, D_MAIN ) << "fp3d: FRAME_SELFTEST aborted: left loaded game";
        }
        state.warmup = 0;
        return;
    }
    // Foreground remains the default; isolated background A/B runs are
    // explicitly labelled and keep recording focus on every presented frame.
    static const bool qa_background = std::getenv( "CDDA_FP3D_FRAME_QA_BACKGROUND" ) != nullptr;
    static const unsigned long duration_ms = [] {
        const char *value = std::getenv( "CDDA_FP3D_FRAME_QA_DURATION_MS" );
        return value ? std::clamp( std::strtoul( value, nullptr, 10 ), 10000ul, 60000ul ) : 60000ul;
    }();
    if( !qa_background && !state.started && SDL_GetKeyboardFocus() != SDL_GetRenderWindow( renderer ) ) {
        state.warmup = 0;
        return;
    }
    const Uint64 now = SDL_GetPerformanceCounter();
    const double frequency = SDL_GetPerformanceFrequency();
    const bool measuring_iris = movement_qa_start && movement_qa_pass == movement_qa_mode::iris;
    const bool iris_active = measuring_iris && fp3d_shaderpacks::iris_gpu_frame_active();
    if( measuring_iris && !state.started && !iris_active ) {
        state.warmup = 0;
        return;
    }
    if( !state.warmup ) {
        state.warmup = now;
    }
    // Wait for both the route prefix and two seconds of active Iris output.
    // Native runs can start after the fixed action prefix.
    static const unsigned long start_action = []() -> unsigned long {
        const char *value = std::getenv( "CDDA_FP3D_FRAME_START_ACTION" );
        return value ? std::strtoul( value, nullptr, 10 ) : 0;
    }();
    if( ( start_action && state.action < start_action ) ||
        ( ( measuring_iris || !start_action ) && ( now - state.warmup ) * 1000.0 / frequency < 2000 ) ) {
        return;
    }
    int width = 0;
    int height = 0;
    if( !SDL_GetCurrentRenderOutputSize( renderer, &width, &height ) ) {
        return;
    }
    if( !state.started ) {
        state.intervals.reserve( 10000 );
        state.frames.reserve( 10000 );
        state.captures.reserve( 1000 );
        state.detail_costs.reserve( 1000 );
        state.distant_costs.reserve( 1000 );
        state.perception_costs.reserve( 1000 );
        state.cell_costs.reserve( 1000 );
        const char *regions = std::getenv( "CDDA_FP3D_REGION_TRACE" );
        if( regions && std::strcmp( regions, "1" ) == 0 ) {
            state.regions.emplace();
        }
        state.memory = std::make_unique<memory_probe>();
        state.memory_samples.push_back( { 0, 0.0, state.memory->read() } );
        if( std::getenv( "CDDA_FP3D_FRAME_REPORT" ) ) {
            state.conditions.push_back( sample_conditions( renderer, 0, 0, width, height ) );
        }
        state.previous_cpu = thread_cpu_100ns();
        state.started = state.previous = SDL_GetPerformanceCounter();
        state.width = width;
        state.height = height;
        state.position = get_avatar().pos_abs();
        state.turn = calendar::turn;
        const auto viewport = fp3d_compositor::viewport_pixels();
        DebugLog( D_INFO, D_MAIN ) << "fp3d: FRAME_SELFTEST begin, duration_ms=" << duration_ms
                                   << ", warmup_ms=2000, background_allowed=" << qa_background
                                   << ", width=" << width << ", height=" << height
                                   << ", viewport_width=" << viewport[2] << ", viewport_height=" << viewport[3]
                                   << ", action=" << state.action
                                   << ", queued_steps=" << get_avatar().get_auto_move_route().size();
        return;
    }
    const double interval = ( now - state.previous ) * 1000.0 / frequency;
    const auto cpu = thread_cpu_100ns();
    state.current.set_cpu_time( state.previous_cpu, cpu );
    state.previous_cpu = cpu;
    state.current.view = fp3d_compositor::saved_view_mode();
    state.current.turn_duration = get_option<float>( "TURN_DURATION" );
    if( const WORLD *world = world_generator ? world_generator->active_world : nullptr ) {
        const auto &settings = world->simulation_settings();
        if( settings.mode == world_simulation_mode::modern_realtime ) {
            state.current.mode = "modern_realtime";
            state.current.day_minutes = settings.day_minutes;
        } else {
            state.current.mode = state.current.turn_duration > classic_turn_duration_zero ?
                                 "classic_timed" : "classic";
        }
    }
    state.intervals.push_back( interval );
    state.frames.push_back( std::exchange( state.current, frame_work{} ) );
    stage_sample( "present", interval );
    ++state.presents;
    state.iris_inactive_presents += measuring_iris && !iris_active;
    if( interval >= 50 ) {
        DebugLog( D_INFO, D_MAIN ) << "fp3d: FRAME_SELFTEST slow_present, ms=" << interval
                                   << ", index=" << state.intervals.size() << ", turn=" << to_turn<int>( calendar::turn )
                                   << ", queued_steps=" << get_avatar().get_auto_move_route().size();
    }
    state.previous = now;
    state.resized = state.resized || width != state.width || height != state.height;
    state.unfocused += SDL_GetKeyboardFocus() != SDL_GetRenderWindow( renderer );
    const double elapsed = ( now - state.started ) * 1000.0 / frequency;
    if( elapsed >= duration_ms || elapsed - state.memory_samples.back().elapsed_ms >= 1000.0 ) {
        state.memory_samples.push_back( { state.presents, elapsed, state.memory->read() } );
        if( !state.conditions.empty() ) {
            state.conditions.push_back( sample_conditions( renderer, state.presents, elapsed, width, height ) );
        }
    }
    if( elapsed < duration_ms ) {
        return;
    }
    state.regions.reset();
    state.memory.reset();
    state.done = true;
    DebugLog( D_INFO, D_MAIN ) << "fp3d: FRAME_SELFTEST complete, elapsed_ms=" << elapsed
                               << ", intervals=" << state.intervals.size()
                               << ", average_fps=" << state.intervals.size() * 1000.0 / elapsed
                               << ", width=" << state.width << ", height=" << state.height
                               << ", resized=" << state.resized << ", unfocused_frames=" << state.unfocused
                               << ", iris_inactive_presents=" << state.iris_inactive_presents
                               << ", moving_captures=" << state.moving_captures
                               << ", first_move_ms=" << state.first_move_ms << ", last_move_ms=" << state.last_move_ms
                               << ", world_elapsed_seconds=" << to_seconds<int>( calendar::turn - state.turn )
                               << ", queued_steps=" << get_avatar().get_auto_move_route().size();
    const auto stats = summarize_frames( state.intervals );
    DebugLog( D_INFO, D_MAIN ) << "fp3d: FRAME_SELFTEST present_interval, samples=" << stats.samples
                               << ", mean_ms=" << stats.mean_ms
                               << ", p50_ms=" << stats.p50_ms << ", p95_ms=" << stats.p95_ms
                               << ", p99_ms=" << stats.p99_ms
                               << ", max_ms=" << stats.max_ms
                               << ", low_1_fps=" << stats.low_1_fps << ", low_1_frames=" << stats.slow_percent
                               << ", low_0_1_fps=" << stats.low_01_fps << ", low_0_1_frames=" << stats.slow_per_mille;
    log_frame_distribution( "snapshot", state.captures );
    log_frame_distribution( "snapshot_detail", state.detail_costs );
    log_frame_distribution( "snapshot_distant", state.distant_costs );
    log_frame_distribution( "snapshot_perception", state.perception_costs );
    log_frame_distribution( "snapshot_cells", state.cell_costs );
    log_frame_distribution( "snapshot_full", state.full_captures );
    log_frame_distribution( "snapshot_tail", state.capture_tails );
    log_frame_distribution( "prepare_total", state.prepare_totals );
    log_frame_distribution( "prepare_player_layer", state.prepare_player );
    log_frame_distribution( "prepare_extra_layers", state.prepare_extra );
    log_frame_distribution( "prepare_visibility", state.prepare_visibility );
    log_frame_distribution( "materials_prepare", state.material_costs );
    log_frame_distribution( "scene_draw", state.scene_cpu );
    log_frame_distribution( "scene_index", state.scene_index );
    log_frame_distribution( "scene_chunk_pass", state.scene_chunk_pass );
    log_frame_distribution( "scene_index_vehicles", state.scene_index_vehicles );
    log_frame_distribution( "scene_chunk_pass_vehicles", state.scene_chunk_pass_vehicles );
    if( state.realtime_steps > 0 ) {
        DebugLog( D_INFO, D_MAIN ) << "fp3d: FRAME_SELFTEST realtime_simulation, steps="
                                   << state.realtime_steps << ", peak_monsters="
                                   << state.realtime_peak_monsters << ", frames_with_dropped_time="
                                   << state.realtime_frames_with_dropped_time << ", dropped_ms="
                                   << state.realtime_dropped_ms;
    }
    DebugLog( D_INFO, D_MAIN ) << "fp3d: FRAME_SELFTEST step_accounting, presents=" << state.presents
                               << ", prepare_calls=" << state.prepare_calls
                               << ", prepare_extra_layer_calls=" << state.prepare_extra_calls
                               << ", capture_calls=" << state.capture_calls
                               << ", publish_calls=" << state.publish_calls
                               << ", material_calls=" << state.material_calls
                               << ", scene_draws=" << state.scene_draws
                               << ", indexed_cells=" << state.indexed_cells
                               << ", scene_chunks=" << state.scene_chunks
                               << ", scene_rebuilt=" << state.scene_rebuilt
                               << ", landscape_chunks=" << state.landscape_chunks
                               << ", landscape_rebuilt=" << state.landscape_rebuilt
                               << ", draws_with_vehicles=" << state.scene_draws_vehicles
                               << ", index_rebuilds=" << state.scene_index_rebuilds
                               << ", forced_rebuilds=" << state.scene_forced_rebuilds
                               << ", changed_rebuilds=" << state.scene_changed_rebuilds
                               << ", index_ms=" << state.scene_index_ms
                               << ", chunk_pass_ms=" << state.scene_chunk_pass_ms;
    for( const auto &entry : state.stage_costs ) {
        log_frame_distribution( ( "stage_" + entry.first ).c_str(), entry.second );
    }
    std::vector<double> world_gpu_ms;
    std::vector<double> copy_gpu_ms;
    for( const auto &submission : state.submissions ) {
        if( const auto duration = submission.batch->milliseconds() ) {
            world_gpu_ms.push_back( *duration );
            if( submission.frame < state.frames.size() ) {
                auto &work = state.frames[submission.frame];
                work.gpu_ms += *duration;
                ++work.timed_submissions;
            }
        }
        if( const auto duration = submission.batch->copy_milliseconds() ) {
            copy_gpu_ms.push_back( *duration );
            if( submission.frame < state.frames.size() ) {
                auto &work = state.frames[submission.frame];
                work.copy_gpu_ms += *duration;
                ++work.timed_copies;
            }
        }
    }
    if( gpu_timestamps_requested() ) {
        log_frame_distribution( "gpu_world_commands", world_gpu_ms );
        log_frame_distribution( "gpu_world_copy", copy_gpu_ms );
        DebugLog( D_INFO, D_MAIN ) << "fp3d: GPU timestamps ready=" << world_gpu_ms.size()
                                   << ", submitted=" << state.submissions.size();
    }
    if( const char *report_path = std::getenv( "CDDA_FP3D_FRAME_REPORT" ) ) {
        const std::string path = std::string( report_path ) +
                                 ( movement_qa_pass == movement_qa_mode::native ? ".native" : "" );
        std::ofstream report( path );
        report << std::setprecision( 15 ) << "kind,index,milliseconds\n";
        const auto write_samples = [&]( const char *kind, const std::vector<double> &values ) {
            for( size_t i = 0; i < values.size(); ++i ) {
                report << kind << ',' << i << ',' << values[i] << '\n';
            }
        };
        write_samples( "present", state.intervals );
        write_samples( "snapshot", state.captures );
        write_samples( "snapshot_detail", state.detail_costs );
        write_samples( "snapshot_distant", state.distant_costs );
        write_samples( "snapshot_perception", state.perception_costs );
        write_samples( "snapshot_cells", state.cell_costs );
        write_samples( "snapshot_full", state.full_captures );
        write_samples( "snapshot_tail", state.capture_tails );
        write_samples( "prepare_total", state.prepare_totals );
        write_samples( "prepare_player_layer", state.prepare_player );
        write_samples( "prepare_extra_layers", state.prepare_extra );
        write_samples( "prepare_visibility", state.prepare_visibility );
        write_samples( "materials_prepare", state.material_costs );
        write_samples( "scene_draw", state.scene_cpu );
        write_samples( "scene_index", state.scene_index );
        write_samples( "scene_chunk_pass", state.scene_chunk_pass );
        write_samples( "scene_index_vehicles", state.scene_index_vehicles );
        write_samples( "scene_chunk_pass_vehicles", state.scene_chunk_pass_vehicles );
        for( const auto &entry : state.stage_costs ) {
            write_samples( ( "stage_" + entry.first ).c_str(), entry.second );
        }
        write_samples( "gpu_world_commands", world_gpu_ms );
        write_samples( "gpu_world_copy", copy_gpu_ms );
        if( gpu_timestamps_requested() ) {
            std::ofstream gpu( path + ".gpu-times.csv" );
            gpu << std::setprecision( 15 )
                << "frame,action,submission,status,scope,stage,program,skipped,omitted_stages,"
                   "frequency_hz,start_tick,end_tick,gpu_ms\n";
            for( size_t i = 0; i < state.submissions.size(); ++i ) {
                const auto &submission = state.submissions[i];
                const auto &batch = *submission.batch;
                for( size_t j = 0; j <= batch.stages.size(); ++j ) {
                    gpu << submission.frame << ',' << submission.action << ',' << i << ','
                        << batch.status << ',';
                    if( j == 0 ) {
                        gpu << "world,,,,";
                    } else if( j == 1 && batch.has_copy ) {
                        gpu << "copy,,world_copy,0,";
                    } else {
                        const auto &pass = batch.stages[j - 1];
                        gpu << "iris," << j - 1 - batch.has_copy << ',' << std::quoted( pass.program, '"', '"' )
                            << ',' << pass.skipped << ',';
                    }
                    gpu << batch.omitted << ',';
                    if( batch.hz ) {
                        gpu << batch.hz;
                    }
                    if( const auto ms = batch.milliseconds( j ) ) {
                        gpu << ',' << batch.ticks[j ? 2 * j - 1 : 0]
                            << ',' << batch.ticks[j ? 2 * j : batch.ticks.size() - 1] << ',' << *ms;
                    } else {
                        gpu << ",,,";
                    }
                    gpu << '\n';
                }
            }
        }
        report.close();
        std::ofstream summary( path + ".summary.csv" );
        summary << std::setprecision( 15 )
                << "frames,average_fps,low_1_fps,low_1_frames,low_0_1_fps,low_0_1_frames,"
                "p50_ms,p95_ms,p99_ms,resized,unfocused_frames\n"
                << stats.samples << ',' << stats.average_fps << ',' << stats.low_1_fps << ','
                << stats.slow_percent << ',' << stats.low_01_fps << ',' << stats.slow_per_mille << ','
                << stats.p50_ms << ',' << stats.p95_ms << ',' << stats.p99_ms << ','
                << state.resized << ',' << state.unfocused << '\n';
        std::ofstream frames( path + ".frames.csv" );
        frames << std::setprecision( 15 )
               << "frame,mode,view,turn_duration,day_minutes,interval_ms,main_thread_cpu_ms,"
                  "swapchain_ms,steps,dropped_ms,simulation_ms,snapshot_ms,scene_cpu_ms,"
                  "world_submissions,timed_submissions,world_gpu_ms,upload_bytes,draw_calls,"
                  "visible_chunks,model_cache_hits,model_cache_misses,model_hit_ratio,"
                  "terrain_index_ms,terrain_gather_ms,landscape_gather_ms,mesh_stage_cpu_ms,"
                  "static_draw_hits,static_draw_builds,static_draw_hit_ratio,world_copy_gpu_ms\n";
        for( size_t i = 0; i < state.frames.size(); ++i ) {
            const auto &work = state.frames[i];
            frames << i << ',' << work.mode << ',' << work.view << ',' << work.turn_duration << ',';
            if( work.day_minutes ) {
                frames << work.day_minutes;
            }
            frames << ',' << state.intervals[i] << ',';
            if( work.cpu_ms ) {
                frames << *work.cpu_ms;
            }
            frames << ',' << work.swapchain_ms << ',' << work.steps << ',' << work.dropped_ms
                   << ',' << work.simulation_ms << ',' << work.snapshot_ms << ',' << work.scene_ms
                   << ',' << work.submissions << ',' << work.timed_submissions << ',';
            if( const auto duration = work.gpu_duration() ) {
                frames << *duration;
            }
            frames << ',' << work.upload_bytes << ',' << work.draws << ',' << work.visible_chunks
                   << ',' << work.hits << ',' << work.misses << ',';
            if( const auto ratio = work.mesh_hit_ratio() ) {
                frames << *ratio;
            }
            frames << ',' << work.terrain_index_ms << ',' << work.terrain_gather_ms << ','
                   << work.landscape_gather_ms << ',' << work.mesh_stage_ms << ','
                   << work.static_hits << ',' << work.static_builds << ',';
            if( const auto ratio = work.static_draw_hit_ratio() ) {
                frames << *ratio;
            }
            frames << ',';
            if( const auto copy = work.copy_gpu_duration() ) {
                frames << *copy;
            }
            frames << '\n';
        }
        std::ofstream conditions( path + ".conditions.csv", std::ios::binary );
        conditions << condition_columns;
        for( const auto &row : state.conditions ) {
            conditions << row;
        }
        std::ofstream memory( path + ".memory.csv" );
        memory << std::setprecision( 15 )
               << "frame,elapsed_ms,working_set_bytes,private_bytes,adapter_luid,local_bytes,nonlocal_bytes\n";
        const auto field = [&]( std::optional<std::uint64_t> value ) {
            memory << ',';
            if( value ) {
                memory << *value;
            }
        };
        for( const auto &sample : state.memory_samples ) {
            const auto &reading = sample.reading;
            const auto prefix = [&]() {
                memory << sample.frame << ',' << sample.elapsed_ms;
                field( reading.working_set );
                field( reading.private_bytes );
            };
            if( reading.adapters.empty() ) {
                prefix();
                memory << ",,,\n";
            }
            for( const auto &gpu : reading.adapters ) {
                prefix();
                field( gpu.luid );
                field( gpu.local );
                field( gpu.nonlocal );
                memory << '\n';
            }
        }
        std::ofstream states( std::string( path ) + ".states.csv" );
        states << "action,turn,x,y,z,moves,stamina,hp,rng,creatures,creature_digest\n";
        for( const auto &entry : state.native_states ) {
            states << entry << '\n';
        }
        std::ofstream trace( std::string( path ) + ".trace.csv" );
        trace << std::setprecision( 15 ) << "stage,milliseconds,elapsed_ms,action,frame,publish,turn,x,y,z\n";
        for( const auto &entry : state.trace ) {
            trace << entry.stage << ',' << entry.milliseconds << ','
                  << ( entry.at - state.started ) * 1000.0 / frequency << ','
                  << entry.action << ',' << entry.frame << ',' << entry.generation << ','
                  << entry.turn << ',' << entry.position.x() << ',' << entry.position.y() << ','
                  << entry.position.z() << '\n';
        }
        if( !state.region_samples.empty() ) {
            std::ofstream regions( path + ".regions.csv" );
            regions << "frame,generation,scope,block_x,block_y,z,terrain,furniture,items,light,occlusion,"
                    "material,actors,shadow_inputs,fields\n";
            for( const auto &sample : state.region_samples ) {
                const auto emit = [&]( const char *scope, const tripoint_abs_ms *p, unsigned mask ) {
                    regions << sample.frame << ',' << sample.generation << ',' << scope << ',';
                    if( p ) {
                        regions << p->x() << ',' << p->y() << ',' << p->z();
                    } else {
                        regions << ",,";
                    }
                    for( unsigned bit = 1; bit <= scene_changes::fields; bit <<= 1 ) {
                        regions << ',' << ( ( mask & bit ) != 0 );
                    }
                    regions << '\n';
                };
                const auto &changes = sample.changes;
                if( changes.baseline || changes.global || changes.blocks.empty() ) {
                    emit( changes.baseline ? "baseline" : changes.global ? "global" : "unchanged",
                          nullptr, changes.global );
                }
                for( const auto &entry : changes.blocks ) {
                    emit( "block", &entry.first, entry.second );
                }
            }
        }
        if( !state.simulation_samples.empty() ) {
            std::ofstream simulation( path + ".simulation.csv" );
            simulation << std::setprecision( 15 ) << "frame,steps,dropped_ms,active_monsters,"
                       "tick,live_menu,admitted_ms,remainder_ms\n";
            for( const auto &entry : state.simulation_samples ) {
                simulation << entry.frame << ',' << entry.steps << ',' << entry.dropped_ms << ','
                           << entry.monsters << ',' << entry.tick << ',' << entry.live_menu << ','
                           << entry.admitted_ms << ',' << entry.remainder_ms << '\n';
            }
        }
        if( !state.model_uploads.empty() ) {
            std::ofstream uploads( path + ".model-uploads.csv" );
            uploads << "frame,bytes,budget_bytes,stage_and_submit_cpu_ms\n";
            for( const auto &slice : state.model_uploads ) {
                uploads << slice.frame << ',' << slice.bytes << ',' << slice.budget << ',' << slice.cpu_ms << '\n';
            }
        }
        if( !state.iris_records.empty() ) {
            std::ofstream iris( path + ".iris-passes.csv" );
            iris << std::setprecision( 15 )
                 << "frame,stage,program,record_cpu_ms,direct_calls,indirect_calls,indirect_commands,"
                    "dispatches,copied_texels,skipped,submission,stage_index,gpu_ms\n";
            std::map<std::pair<unsigned long, std::string_view>, iris_group_cost> groups;
            for( const auto &entry : state.iris_records ) {
                const auto &p = entry.pass;
                iris << entry.frame << ',' << p.group << ',' << std::quoted( p.program, '"', '"' ) << ','
                     << p.record_cpu_ms << ',' << p.direct << ',' << p.indirect << ',' << p.commands
                     << ',' << p.dispatches << ',' << p.copied_texels << ',' << p.skipped << ',';
                const auto *batch = entry.submission ? state.submissions[*entry.submission].batch.get() : nullptr;
                if( batch ) {
                    iris << *entry.submission;
                }
                iris << ',';
                std::optional<double> gpu_ms;
                if( batch && p.gpu_pair ) {
                    iris << p.gpu_pair - 1 - batch->has_copy;
                    gpu_ms = batch->iris_milliseconds( p.gpu_pair, p.program, p.skipped );
                }
                iris << ',';
                if( gpu_ms ) {
                    iris << *gpu_ms;
                }
                iris << '\n';
                groups[{ entry.frame, p.group }].add( p, gpu_ms );
            }
            std::ofstream grouped( path + ".iris-groups.csv" );
            grouped << std::setprecision( 15 )
                    << "frame,stage,passes,skipped,timed_passes,record_cpu_ms,gpu_ms\n";
            for( const auto &[key, cost] : groups ) {
                grouped << key.first << ',' << key.second << ',' << cost.passes << ',' << cost.skipped
                        << ',' << cost.timed << ',' << cost.cpu_ms << ',';
                if( const auto total = cost.gpu_ms() ) {
                    grouped << *total;
                }
                grouped << '\n';
            }
        }
        if( !state.gpu_buffers.empty() ) {
            std::ofstream buffers( std::string( path ) + ".gpu-buffers.csv" );
            buffers << "action,frame,resident_upload_bytes,dynamic_upload_bytes,instance_upload_bytes,"
                    "resident_instance_upload_bytes,command_upload_bytes,upload_copies,resident_buffer_capacity,"
                    "resident_instance_capacity,frame_slot_buffer_capacity,"
                    "instances,indirect_commands,pbr_upload_bytes,compute_batches,compute_upload_bytes,"
                    "compute_input_reused,compute_dispatch_reused,occlusion_candidates,"
                    "resident_page_upload_bytes,resident_instance_merged_gap_bytes,resident_packed_instances,"
                    "direct_draw_calls,indirect_draw_calls,recorded_indirect_commands,"
                    "camera_visible_chunks,camera_occluded_chunks,model_cache_hits,model_cache_misses,"
                    "model_cache_hit_ratio,static_draw_hits,static_draw_builds,mesh_stage_cpu_ms,copy_record_cpu_ms,"
                    "light_compute_groups,light_compute_upload_bytes,light_vertex_upload_bytes,light_dispatch_reused\n";
            for( const auto &entry : state.gpu_buffers ) {
                const auto &data = entry.data;
                buffers << entry.action << ',' << entry.frame << ',' << data.resident_upload_bytes << ','
                        << data.dynamic_upload_bytes << ',' << data.instance_upload_bytes << ','
                        << data.resident_instance_upload_bytes << ',' << data.command_upload_bytes << ','
                        << data.upload_copies << ','
                        << data.resident_buffer_capacity << ',' << data.resident_instance_capacity << ','
                        << data.frame_slot_buffer_capacity << ','
                        << data.instances << ',' << data.indirect_commands << ','
                        << data.pbr_upload_bytes << ',' << data.compute_batches << ','
                        << data.compute_upload_bytes << ',' << data.compute_input_reused << ','
                        << data.compute_dispatch_reused << ',' << data.occlusion_candidates << ','
                        << data.resident_page_upload_bytes << ',' << data.resident_instance_merged_gap_bytes << ','
                        << data.resident_packed_instances << ',' << data.direct_draw_calls << ','
                        << data.indirect_draw_calls << ',' << data.recorded_indirect_commands << ','
                        << data.camera_visible_chunks << ',' << data.camera_occluded_chunks << ','
                        << data.model_cache_hits << ',' << data.model_cache_misses << ',';
                const auto requests = data.model_cache_hits + data.model_cache_misses;
                if( requests ) {
                    buffers << static_cast<double>( data.model_cache_hits ) / requests;
                }
                buffers << ',' << data.static_draw_hits << ',' << data.static_draw_builds << ','
                        << data.mesh_stage_cpu_ms << ',' << data.copy_record_cpu_ms << ','
                        << data.light_compute_groups << ',' << data.light_compute_upload_bytes << ','
                        << data.light_vertex_upload_bytes << ',' << data.light_dispatch_reused << '\n';
            }
        }
        DebugLog( D_INFO, D_MAIN ) << "fp3d: FRAME_SELFTEST raw_report=" << path
                                   << ", written=" << !report.fail();
    }
    if( movement_qa_start && movement_qa_pass == movement_qa_mode::iris ) {
        movement_qa_pass = movement_qa_mode::switch_to_native;
    } else if( movement_qa_pass == movement_qa_mode::native ) {
        get_avatar().clear_destination();
        if( movement_qa_pack == "off" || !fp3d_shaderpacks::choose( movement_qa_pack ) ) {
            movement_qa_pass = movement_qa_mode::done;
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris movement QA stopped: could not hot load shader pack" );
        } else {
            movement_qa_pass = movement_qa_mode::reload_iris;
            SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris hot load QA requested at turn %d",
                         to_turn<int>( calendar::turn ) );
        }
    }
}
void tick()
{
    check_idle_world();
    if( feature_qa_lights_off ) {
        feature_qa_lights_off = false;
        auto &here = get_map();
        for( const auto &position : feature_qa_lamps ) {
            here.ter_set( here.get_bub( position ), ter_str_id( "t_pavement" ).id() );
        }
        here.build_map_cache( get_avatar().posz() );
        here.invalidate_visibility_cache();
        g->invalidate_main_ui_adaptor();
        ui_manager::redraw_invalidated();
    }
    if( water_step == water_qa_step::start_rain ) {
        water_step = water_qa_step::rain;
        water_next_action = SDL_GetTicks() + 1500;
        set_water_qa_weather( weather_type_id( "rain" ) );
        ui_manager::redraw_invalidated();
    } else if( water_step == water_qa_step::enter_overhead ) {
        water_step = water_qa_step::overhead;
        water_next_action = SDL_GetTicks() + 750;
        set_water_qa_weather( weather_type_id( "sunny" ) );
        fp3d_compositor::toggle_camera();
        ui_manager::redraw_invalidated();
    } else if( water_step == water_qa_step::switch_pack || water_step == water_qa_step::disable_pack ) {
        const bool disable = water_step == water_qa_step::disable_pack;
        const auto next = disable ? "off" : iris_water_qa_switch_pack();
        if( !fp3d_shaderpacks::choose( next ) ) {
            SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris water QA could not select %s", next );
            water_step = water_qa_step::done;
        } else {
            water_step = disable ? water_qa_step::native : water_qa_step::air;
            water_next_action = 0;
            if( !disable ) {
                water_second_pack = true;
                fp3d_compositor::set_camera_mode( fp3d_camera::view_mode::first_person );
                ui_manager::redraw_invalidated();
            }
        }
    }
    if( water_step == water_qa_step::done && water_original_weather ) {
        const auto original = *water_original_weather;
        water_original_weather.reset();
        set_water_qa_weather( original );
    }
    if( ( water_step == water_qa_step::dive || water_step == water_qa_step::surface ) &&
        SDL_GetTicks() >= water_next_action && g && fp3d_compositor::active() ) {
        const bool dive = water_step == water_qa_step::dive;
        if( SDL_Window *window = SDL_GetKeyboardFocus() ) {
            SDL_Event key{};
            key.type = SDL_EVENT_KEY_DOWN;
            key.key.windowID = SDL_GetWindowID( window );
            key.key.key = dive ? SDLK_PAGEDOWN : SDLK_PAGEUP;
            key.key.scancode = dive ? SDL_SCANCODE_PAGEDOWN : SDL_SCANCODE_PAGEUP;
            key.key.down = true;
            if( SDL_PushEvent( &key ) ) {
                key.type = SDL_EVENT_KEY_UP;
                key.key.down = false;
                SDL_PushEvent( &key );
                water_step = dive ? water_qa_step::submerged : water_qa_step::surfaced;
                water_next_action = SDL_GetTicks() + 8000;
                SDL_LogInfo( SDL_LOG_CATEGORY_RENDER, "Iris water QA queued native move dz=%d",
                             dive ? -1 : 1 );
            }
        }
    }
    if( ( water_step == water_qa_step::submerged || water_step == water_qa_step::surfaced ) &&
        SDL_GetTicks() >= water_next_action && !water_capture_pending ) {
        SDL_LogWarn( SDL_LOG_CATEGORY_RENDER, "Iris water QA could not capture native vertical move" );
        water_step = water_qa_step::done;
    }
    static const bool requested = []() {
        const char *value = std::getenv( "CDDA_FP3D_TILESET_SELFTEST" );
        return value && std::strcmp( value, "1" ) == 0;
    }
    ();
    if( !models_ready && model_qa_path() && g && !g->new_game && fp3d_materials::ready() ) {
        setup_model_qa();
    }
    const bool family = models_ready && model_qa_path();
    if( !requested && !family ) { return; }
    static bool loading = false;
    static unsigned stage = 0;
    static Uint32 next = 0;
    if( loading || pending_model_frame || stage == ( family ? 6u : 4u ) || !g ||
        !( family ? fp3d_compositor::view_3d() : fp3d_compositor::captures_game_input() ) ||
        SDL_GetTicks() < next ) {
        return;
    }
    static tripoint_abs_ms position;
    static time_point turn;
    static int moves = 0;
    static int stamina = 0;
    static int hp = 0;
    static std::string original;
    static bool passed = true;
    static unsigned sampled = 0;
    if( family && stage > sampled ) {
        pending_model_frame = sampled = stage;
        return;
    }
    static unsigned last_revision = 0;
    static const std::array<std::string, 3> series{ "UltimateCataclysm", "Alternative Ultica", "Chibi_Ultica" };
    const avatar &you = get_avatar();
    if( stage == 0 ) {
        if( !fp3d_materials::ready() ) {
            return;
        }
        position = you.pos_abs();
        turn = calendar::turn;
        moves = you.get_moves();
        stamina = you.get_stamina();
        hp = you.get_hp();
        original = get_option<std::string>( "TILES" );
        stage = 1;
        next = SDL_GetTicks() + 2000;
        DebugLog( D_INFO, D_MAIN ) << "fp3d: TILESET_SELFTEST begin, source=" << original
                                   << ", position=" << position << ", moves=" << moves
                                   << ", turn=" << to_turn<int>( turn );
        return;
    }
    const bool unchanged = position == you.pos_abs() && turn == calendar::turn &&
                           moves == you.get_moves() && stamina == you.get_stamina() && hp == you.get_hp();
    const bool material_ready = fp3d_materials::ready();
    passed = passed && unchanged && material_ready;
    DebugLog( D_INFO, D_MAIN ) << "fp3d: TILESET_SELFTEST stage=" << stage
                               << ", source=" << get_option<std::string>( "TILES" )
                               << ", world_unchanged=" << unchanged << ", atlas_ready=" << material_ready;
    if( family ) {
        const auto expected = stage == 1 || stage == 5 ? original : series[stage - 2];
        const auto current = fp3d_models::current();
        const auto revision = fp3d_materials::revision();
        const auto &pot = fp3d_furniture::parts( fp3d_furniture::kind::gap_pot );
        const auto &box = fp3d_furniture::parts( fp3d_furniture::kind::planter );
        passed = passed && current == fp3d_models::identify( expected ) && last_revision != revision &&
                 pot.size() >= 3 && box.size() >= 2;
        last_revision = revision;
        std::ofstream report( std::string( model_qa_path() ) + "/report.txt", std::ios::app );
        report << stage << " " << expected << " profile=" << static_cast<int>( current )
               << " revision=" << revision << " ready=" << material_ready << " unchanged=" << unchanged
               << " pot=" << pot.size() << " planter=" << box.size() << " pass=" << passed << '\n';
    }
    if( stage == ( family ? 5u : 3u ) ) {
        ++stage;
        DebugLog( D_INFO, D_MAIN ) << "fp3d: TILESET_SELFTEST complete, passed=" << passed;
        return;
    }
    const std::string target = family ? ( stage <= 3 ? series[stage - 1] : original ) : stage == 1 ? ( original == "retrodays" ?
                               "UNDEAD_PEOPLE_BASE" : "retrodays" ) : original;
    ++stage;
    // Same option and native reload entry point as the graphics menu. The guard
    // covers nested event pumps during loading; no game action is submitted.
    loading = true;
    get_options().get_option( "TILES" ).setValue( target );
    g->reload_tileset();
    g->invalidate_main_ui_adaptor();
    ui_manager::redraw_invalidated();
    next = SDL_GetTicks() + 2000;
    loading = false;
}
} // namespace fp3d_regression
#endif
