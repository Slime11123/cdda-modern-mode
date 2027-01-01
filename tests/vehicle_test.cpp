#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "activity_actor_definitions.h"
#include "activity_handlers.h"
#include "avatar.h"
#include "calendar.h"
#include "cata_catch.h"
#include "cata_scope_helpers.h"
#include "character.h"
#include "character_attire.h"
#include "clzones.h"
#include "coordinates.h"
#include "creature_tracker.h"
#include "debug.h"
#include "effect_source.h"
#include "enums.h"
#include "item.h"
#include "itype.h"
#include "json.h"
#include "json_loader.h"
#include "map.h"
#include "map_helpers.h"
#include "map_scale_constants.h"
#include "memory_fast.h"
#include "monster.h"
#include "player_activity.h"
#include "player_helpers.h"
#include "point.h"
#include "realtime_session.h"
#include "realtime_vehicle.h"
#include "ret_val.h"
#include "type_id.h"
#include "units.h"
#include "veh_appliance.h"
#include "veh_type.h"
#include "vehicle.h"
#include "vpart_position.h"
#include "vpart_range.h"

class activity_actor;

static const damage_type_id damage_pure( "pure" );

static const efftype_id effect_grabbed( "grabbed" );

static const itype_id itype_debug_backpack( "debug_backpack" );
static const itype_id itype_folded_bicycle( "folded_bicycle" );
static const itype_id itype_folded_inflatable_boat( "folded_inflatable_boat" );
static const itype_id itype_folded_wheelchair_generic( "folded_wheelchair_generic" );
static const itype_id itype_hand_pump( "hand_pump" );
static const itype_id itype_jeans( "jeans" );

static const itype_id itype_test_extension_cable( "test_extension_cable" );
static const itype_id itype_test_power_cord( "test_power_cord" );
static const itype_id itype_test_standing_lamp( "test_standing_lamp" );

static const vpart_id vpart_ap_test_standing_lamp( "ap_test_standing_lamp" );
static const vpart_id vpart_bike_rack( "bike_rack" );
static const vpart_id vpart_programmable_autopilot( "programmable_autopilot" );
static const vpart_id vpart_test_enchant( "test_enchant" );

static const vproto_id vehicle_prototype_bicycle( "bicycle" );
static const vproto_id vehicle_prototype_car( "car" );
static const vproto_id vehicle_prototype_wheelchair( "wheelchair" );

TEST_CASE( "realtime_towing_uses_the_cable_endpoints_once_per_step", "[vehicle][realtime_vehicle]" )
{
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope cleanup( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    tracker.set_continuous_projection( true );
    map &here = get_map();
    const tripoint_bub_ms origin( 55, 60, 0 );
    get_avatar().setpos( here, origin + tripoint_rel_ms::north * 4 );
    for( int x = -1; x <= 27; ++x ) {
        here.ter_set( origin + tripoint_rel_ms::east * x, ter_id( "t_pavement" ) );
    }
    here.build_map_cache( 0, true );
    const auto add_frame = [&]( int x, int id ) -> vehicle & {
        auto *veh = here.add_vehicle( vproto_id( "none" ), origin + tripoint_rel_ms::east * x,
                                      0_degrees, 0, 0, false );
        REQUIRE( veh );
        REQUIRE( veh->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        REQUIRE( veh->install_part( here, point_rel_ms::zero, vpart_id( "hd_tow_cable" ) ) >= 0 );
        here.add_vehicle_to_cache( veh );
        veh->realtime_entity_id = id;
        veh->realtime_pose = realtime::ground_vehicle_pose( *veh );
        return *veh;
    };
    vehicle &trailer = add_frame( 0, 41 );
    vehicle &tower = add_frame( 8, 42 );
    REQUIRE( trailer.tow_data.set_towing( &tower, &trailer ) );
    tower.velocity = 500;
    tower.realtime_pose->speed = 500;
    const auto start = *trailer.realtime_pose;
    SECTION( "slack does not push" ) {
        tower.realtime_pose->x -= 0.25;
        realtime::step_coasting_vehicles( here, &tower, 50ms );
        CHECK( trailer.realtime_pose->x == Approx( start.x ) );
    }
    SECTION( "fractional extension is taken up just once" ) {
        tower.realtime_pose->x += 0.05;
        realtime::step_coasting_vehicles( here, &tower, 50ms );
        REQUIRE( trailer.realtime_pose );
        CHECK( trailer.realtime_pose->x == Approx( start.x + 0.05 ) );
        CHECK( trailer.pos_bub( here ) == origin );
    }
    SECTION( "coasting tower moves before its trailer" ) {
        realtime::step_coasting_vehicles( here, nullptr, 50ms );
        REQUIRE( trailer.realtime_pose );
        CHECK( trailer.realtime_pose->x > start.x );
        CHECK( tower.realtime_pose->x - trailer.realtime_pose->x == Approx( 8.0 ) );
    }
    SECTION( "rear hitch moves backwards without reversing the body" ) {
        trailer.realtime_pose->heading = 180.0;
        trailer.tow_data.tow_direction = TOW_BACK;
        tower.realtime_pose->x += 0.25;
        realtime::step_coasting_vehicles( here, &tower, 50ms );
        REQUIRE( trailer.realtime_pose );
        CHECK( trailer.realtime_pose->x > start.x );
        CHECK( trailer.velocity < 0 );
        CHECK( std::abs( trailer.realtime_pose->heading ) == Approx( 180.0 ) );
    }
    SECTION( "side hitch follows cable without rotating the chassis" ) {
        trailer.realtime_pose->heading = 90.0;
        trailer.tow_data.tow_direction = TOW_SIDE;
        tower.realtime_pose->x += 0.25;
        realtime::step_coasting_vehicles( here, &tower, 50ms );
        REQUIRE( trailer.realtime_pose );
        CHECK( trailer.realtime_pose->x > start.x );
        CHECK( trailer.realtime_pose->y == Approx( start.y ) );
        CHECK( trailer.realtime_pose->heading == Approx( 90.0 ) );
    }
    SECTION( "a wall blocks a taut cable from pulling a trailer through it" ) {
        here.ter_set( origin + tripoint_rel_ms::east, ter_id( "t_wall" ) );
        here.build_map_cache( 0, true );
        tower.realtime_pose->x += 0.25;
        tower.realtime_pose->speed = 80.0;
        realtime::step_coasting_vehicles( here, &tower, 50ms );
        REQUIRE( trailer.realtime_pose );
        CHECK( trailer.realtime_pose->x == Approx( start.x ) );
        CHECK( trailer.velocity == 0 );
    }
    SECTION( "legacy link requires the actual hitch and cannot point to itself" ) {
        tower.tow_data.clear_towing();
        trailer.tow_data.clear_towing();
        trailer.tow_data.other_towing_point = trailer.pos_bub( here );
        realtime::restore_towing_links( here );
        CHECK_FALSE( trailer.is_towed() );
        trailer.tow_data.other_towing_point = tower.pos_bub( here );
        realtime::restore_towing_links( here );
        CHECK( trailer.tow_data.get_towed_by() == &tower );
    }
    SECTION( "partial drive time belongs to each chassis and survives reload" ) {
        tower.engine_on = true;
        tower.consume_realtime_drive( here, 150 );
        tower.consume_realtime_drive( here, 200 );
        tower.engine_on = false;
        tower.consume_realtime_drive( here, 50 );
        CHECK( tower.realtime_drive_ms == 350 );
        CHECK( trailer.realtime_drive_ms == 0 );
        std::ostringstream data;
        JsonOut out( data );
        tower.serialize( out );
        vehicle loaded( vproto_id( "" ) );
        loaded.deserialize( json_loader::from_string( data.str() ).get_object() );
        REQUIRE( loaded.realtime_drive_ms == 350 );
        CHECK( loaded.realtime_driver_effort_ms == 350 );
        tower.idle( here, true, true );
        CHECK( tower.realtime_drive_ms == 0 );
        CHECK( tower.realtime_driver_effort_ms == 350 );
    }
    SECTION( "saved identity wins over a reused tile" ) {
        std::ostringstream data;
        JsonOut out( data );
        trailer.serialize( out );
        vehicle loaded( vproto_id( "" ) );
        loaded.deserialize( json_loader::from_string( data.str() ).get_object() );
        REQUIRE( loaded.tow_data.pending_tower_id == 42 );
        tower.tow_data.clear_towing();
        trailer.tow_data.clear_towing();
        trailer.tow_data.pending_tower_id = loaded.tow_data.pending_tower_id;
        trailer.tow_data.other_towing_point = tower.pos_bub( here );
        tower.realtime_entity_id = 43;
        realtime::restore_towing_links( here );
        CHECK_FALSE( trailer.is_towed() );
        tower.realtime_entity_id = 42;
        realtime::restore_towing_links( here );
        CHECK( trailer.tow_data.get_towed_by() == &tower );
        CHECK( tower.tow_data.get_towed() == &trailer );
        CHECK( trailer.tow_data.pending_tower_id == 0 );
    }
    SECTION( "overextended cable detaches at both ends" ) {
        tower.tow_data.clear_towing();
        trailer.tow_data.clear_towing();
        vehicle &far = add_frame( 25, 43 );
        REQUIRE( trailer.tow_data.set_towing( &far, &trailer ) );
        realtime::step_coasting_vehicles( here, &far, 50ms );
        CHECK_FALSE( trailer.is_towed() );
        CHECK_FALSE( far.is_towing() );
    }
}

TEST_CASE( "realtime_door_tracks_rotating_mount_and_shared_cells", "[vehicle][realtime_vehicle]" )
{
    clear_map();
    clear_avatar();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 60, 60, 0 );
    you.setpos( here, origin + tripoint_rel_ms::north * 4 );
    creature_tracker &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    on_out_of_scope cleanup( [&] {
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    tracker.set_continuous_projection( true );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin, 0_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int door = car->install_part( here, point_rel_ms::zero, vpart_id( "door" ) );
    REQUIRE( door >= 0 );
    car->part( door ).open = true;
    car->realtime_pose = realtime::ground_vehicle_pose( *car );
    const auto tile = origin + tripoint_rel_ms::east;
    auto a = make_shared_fast<monster>( mtype_id( "mon_zombie" ), tile );
    auto b = make_shared_fast<monster>( mtype_id( "mon_zombie" ), tile );
    REQUIRE( tracker.add( a ) );
    on_out_of_scope remove_a( [&] { tracker.remove( *a ); } );
    REQUIRE( tracker.add( b ) );
    on_out_of_scope remove_b( [&] { tracker.remove( *b ); } );
    monster *first = tracker.find( here.get_abs( tile ) ).get();
    REQUIRE( first );
    monster *closer = first == a.get() ? b.get() : a.get();
    first->set_realtime_tile_position( 0.95, 0.5 );
    closer->set_realtime_tile_position( 0.10, 0.5 );
    CHECK( realtime::mount_blocker( *car, door ) == closer );
    CHECK_FALSE( car->can_close( door, you ) );
    closer->set_realtime_tile_position( 0.35, 0.5 );
    CHECK( car->can_close( door, you ) );
    car->realtime_pose->heading = 45;
    CHECK_FALSE( car->can_close( door, you ) );
    car->realtime_pose->heading = 0;
    car->realtime_pose->x += 0.25;
    CHECK_FALSE( car->can_close( door, you ) );
    closer->set_realtime_tile_position( 0.65, 0.5 );
    CHECK( car->can_close( door, you ) );
}

TEST_CASE( "realtime_vehicle_sweep_checks_nearby_parked_parts", "[vehicle][realtime_vehicle]" )
{
    clear_map();
    clear_avatar();
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 60, 60, 0 );
    you.setpos( here, origin + tripoint_rel_ms( -4, -4, 0 ) );
    for( const tripoint_bub_ms &tile : here.points_in_radius( origin, 4 ) ) {
        here.ter_set( tile, ter_id( "t_pavement" ) );
    }
    here.build_map_cache( origin.z(), true );

    const auto add_frame = [&]( const tripoint_bub_ms &tile ) -> vehicle & {
        vehicle *veh = here.add_vehicle( vproto_id( "none" ), tile, 0_degrees, 0, 0, false );
        REQUIRE( veh );
        REQUIRE( veh->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
        here.add_vehicle_to_cache( veh );
        return *veh;
    };
    vehicle &moving = add_frame( origin );
    add_frame( origin + tripoint_rel_ms( 0, 2, 0 ) );
    const auto start = realtime::ground_vehicle_pose( moving );
    moving.realtime_pose = start;
    moving.realtime_pose->speed = 80.0;

    SECTION( "rotated body bounds include the leading mount beyond the pivot" ) {
        REQUIRE( moving.install_part( here, point_rel_ms( 1, 0 ), vpart_id( "frame" ) ) >= 0 );
        auto pose = start;
        pose.heading = 90;
        const auto offsets = realtime::vehicle_interest_offsets( moving, pose );
        CHECK( offsets.max.y - offsets.min.y == Approx( 2.0 ) );
        CHECK( offsets.max.x - offsets.min.x == Approx( 1.0 ) );
        pose.heading = 45;
        const auto diagonal = realtime::vehicle_interest_offsets( moving, pose );
        CHECK( diagonal.max.x - diagonal.min.x == Approx( 3.0 / std::sqrt( 2.0 ) ) );
        CHECK( diagonal.max.y - diagonal.min.y == Approx( 3.0 / std::sqrt( 2.0 ) ) );
    }

    SECTION( "only the seed drill that enters a new tile operates during rotation" ) {
        auto &tracker = get_creature_tracker();
        const bool prior = tracker.continuous_projection();
        tracker.set_continuous_projection( true );
        on_out_of_scope restore( [&] { tracker.set_continuous_projection( prior ); } );
        REQUIRE( moving.install_part( here, point_rel_ms::west, vpart_id( "frame" ) ) >= 0 );
        const int near_drill = moving.install_part( here, point_rel_ms::east, vpart_id( "seed_drill" ) );
        const int far_drill = moving.install_part( here, point_rel_ms( -2, 0 ), vpart_id( "seed_drill" ) );
        REQUIRE( near_drill >= 0 );
        REQUIRE( far_drill >= 0 );
        for( int index : { near_drill, far_drill } ) {
            moving.part( index ).enabled = true;
            item seed( itype_id( "seed_wheat" ) );
            seed.charges = 1;
            REQUIRE( moving.add_item( here, moving.part( index ), seed ) );
        }
        const auto idle = origin + tripoint_rel_ms::east;
        const auto entered = origin + tripoint_rel_ms( -2, -1, 0 );
        here.ter_set( idle, ter_str_id( "t_dirtmound" ) );
        here.ter_set( entered, ter_str_id( "t_dirtmound" ) );
        here.rebuild_vehicle_level_caches();
        REQUIRE( moving.bub_part_pos( here, near_drill ) == idle );
        REQUIRE( moving.bub_part_pos( here, far_drill ) != entered );
        moving.realtime_pose->heading = 20;
        REQUIRE( realtime::step_vehicle( you, here, moving, {}, std::chrono::milliseconds( 1 ) ) );
        CHECK( moving.bub_part_pos( here, near_drill ) == idle );
        CHECK( moving.bub_part_pos( here, far_drill ) == entered );
        CHECK( moving.get_items( moving.part( near_drill ) ).size() == 1 );
        CHECK( moving.get_items( moving.part( far_drill ) ).empty() );
        CHECK_FALSE( here.has_furn( idle ) );
        CHECK( here.furn( entered ) == furn_str_id( "f_plant_seed" ) );
        CHECK( here.i_at( entered ).size() == 1 );
    }

    SECTION( "a fast drill works each entered tile in travel order" ) {
        auto &tracker = get_creature_tracker();
        const bool prior = tracker.continuous_projection();
        tracker.set_continuous_projection( true );
        on_out_of_scope restore( [&] { tracker.set_continuous_projection( prior ); } );
        const int drill = moving.install_part( here, point_rel_ms::east, vpart_id( "seed_drill" ) );
        REQUIRE( drill >= 0 );
        moving.part( drill ).enabled = true;
        const auto first = moving.bub_part_pos( here, drill );
        for( int i = -4; i <= 4; ++i ) {
            here.ter_set( first + tripoint_rel_ms( i, 0, 0 ), ter_str_id( "t_dirtmound" ) );
        }
        for( int i = 0; i < 2; ++i ) {
            item seed( itype_id( "seed_wheat" ) );
            seed.charges = 1;
            REQUIRE( moving.add_item( here, moving.part( drill ), seed ) );
        }
        here.rebuild_vehicle_level_caches();

        int direction = 1;
        SECTION( "forward" ) {
            direction = 1;
        }
        SECTION( "reverse" ) {
            direction = -1;
        }
        SECTION( "rejected steps at the water edge do not consume a seed" ) {
            const auto bank = first + tripoint_rel_ms::east;
            const auto water = bank + tripoint_rel_ms::east;
            here.ter_set( water, ter_str_id( "t_water_dp" ) );
            here.build_map_cache( water.z(), true );
            moving.realtime_pose->speed = 15000.0;
            REQUIRE( realtime::step_vehicle( you, here, moving, {}, std::chrono::milliseconds( 50 ) ) );
            CHECK( moving.velocity == 0 );
            CHECK( moving.bub_part_pos( here, drill ) == bank );
            CHECK( here.furn( bank ) == furn_str_id( "f_plant_seed" ) );
            CHECK( here.i_at( bank ).size() == 1 );
            CHECK( here.i_at( water ).empty() );
            CHECK_FALSE( moving.get_items( moving.part( drill ) ).empty() );
            return;
        }
        SECTION( "the leading plow prepares intermediate tiles for the following drill" ) {
            // A seed drill is a protrusion. Support the leading plow from the side.
            for( int x = 0; x <= 2; ++x ) {
                REQUIRE( moving.install_part( here, point_rel_ms( x, -1 ), vpart_id( "frame" ) ) >= 0 );
            }
            const int plow = moving.install_part( here, point_rel_ms( 2, 0 ), vpart_id( "plow" ) );
            REQUIRE( plow >= 0 );
            moving.part( plow ).enabled = true;
            for( int i = 2; i <= 5; ++i ) {
                here.ter_set( first + tripoint_rel_ms( i, 0, 0 ), ter_str_id( "t_dirt" ) );
            }
            here.rebuild_vehicle_level_caches();
            moving.realtime_pose->speed = 15000.0;
            REQUIRE( realtime::step_vehicle( you, here, moving, {}, std::chrono::milliseconds( 50 ) ) );
            const auto end = moving.bub_part_pos( here, drill );
            REQUIRE( end.x() - first.x() >= 3 );
            CHECK( here.furn( first + tripoint_rel_ms::east ) == furn_str_id( "f_plant_seed" ) );
            CHECK( here.furn( first + tripoint_rel_ms( 2, 0, 0 ) ) == furn_str_id( "f_plant_seed" ) );
            CHECK( here.ter( end ) == ter_str_id( "t_dirtmound" ) );
            CHECK( here.ter( moving.bub_part_pos( here, plow ) ) == ter_str_id( "t_dirtmound" ) );
            return;
        }
        SECTION( "classic displacement still operates once at the current mount" ) {
            tracker.set_continuous_projection( false );
            moving.on_move( here );
            CHECK( here.furn( first ) == furn_str_id( "f_plant_seed" ) );
            CHECK( here.i_at( first ).size() == 1 );
            CHECK_FALSE( moving.get_items( moving.part( drill ) ).empty() );
            return;
        }

        moving.realtime_pose->speed = direction * 15000.0;
        REQUIRE( realtime::step_vehicle( you, here, moving, {}, std::chrono::milliseconds( 50 ) ) );
        const auto last = moving.bub_part_pos( here, drill );
        REQUIRE( ( last.x() - first.x() ) * direction >= 3 );
        CHECK( moving.get_items( moving.part( drill ) ).empty() );
        for( int i = -4; i <= 4; ++i ) {
            CAPTURE( i, direction );
            const auto tile = first + tripoint_rel_ms( i * direction, 0, 0 );
            if( i == 1 || i == 2 ) {
                CHECK( here.furn( tile ) == furn_str_id( "f_plant_seed" ) );
                CHECK( here.i_at( tile ).size() == 1 );
            } else {
                CHECK_FALSE( here.has_furn( tile ) );
                CHECK( here.i_at( tile ).empty() );
            }
        }
    }

    SECTION( "the parked frame to the side does not stop forward motion" ) {
        REQUIRE( realtime::step_vehicle( you, here, moving, {}, std::chrono::milliseconds( 1 ) ) );
        REQUIRE( moving.realtime_pose );
        CHECK( moving.realtime_pose->x > start.x );
        CHECK( moving.velocity > 0 );
    }

    SECTION( "the first creature in a shared cell cannot hide a closer contact" ) {
        creature_tracker &tracker = get_creature_tracker();
        const bool prior = tracker.continuous_projection();
        tracker.set_continuous_projection( true );
        const auto tile = origin + tripoint_rel_ms::east;
        auto a = make_shared_fast<monster>( mtype_id( "mon_zombie" ), tile );
        auto b = make_shared_fast<monster>( mtype_id( "mon_zombie" ), tile );
        REQUIRE( tracker.add( a ) );
        REQUIRE( tracker.add( b ) );
        on_out_of_scope restore( [&] {
            tracker.remove( *a );
            tracker.remove( *b );
            tracker.set_continuous_projection( prior );
        } );
        monster *first = tracker.find( here.get_abs( tile ) ).get();
        REQUIRE( first );
        monster *closer = first == a.get() ? b.get() : a.get();
        first->set_realtime_tile_position( 0.95, 0.5 );
        closer->set_realtime_tile_position( 0.15, 0.5 );
        REQUIRE( realtime::step_vehicle( you, here, moving, {}, std::chrono::milliseconds( 1 ) ) );
        CHECK( moving.velocity == 0 );
        CHECK( realtime::ground_vehicle_pose( moving ).x == start.x );
    }

    SECTION( "equal chassis keep the native impulse but take less realtime impact damage" ) {
        const bool continuous = GENERATE( false, true );
        const int speed = GENERATE( 10000, 35000 );
        vehicle &struck = add_frame( origin + tripoint_rel_ms::east );
        moving.velocity = speed;
        veh_collision contact;
        contact.type = veh_coll_veh;
        contact.target = &struck;
        const int hp = moving.part( 0 ).hp();
        const float impulse = here.vehicle_vehicle_collision( moving, struck, { contact }, continuous );
        CAPTURE( speed, continuous, impulse );
        // Two identical bare frames, only one initially moving. Restitution
        // is 0.1 above 31 mph. Neither the impulse nor the push is softened.
        const double mass = to_kilogram( moving.total_mass( here ) );
        CHECK( impulse == Approx( 0.99 * mass * speed * speed / 16000000.0 ).margin( 0.01 ) );
        CHECK( struck.velocity == Approx( speed * 0.55 ).margin( 1 ) );
        CHECK( moving.part( 0 ).hp() == struck.part( 0 ).hp() );
        if( speed == 10000 ) {
            const int loss = hp - moving.part( 0 ).hp();
            const int resistance = moving.part( 0 ).info().damage_reduction.at( damage_type_id( "bash" ) );
            CHECK( loss > 0 );
            CHECK( loss + resistance == Approx( impulse / ( continuous ? 3 : 1 ) ).margin( 1 ) );
        } else {
            CHECK( moving.part( 0 ).is_broken() );
        }
    }

    SECTION( "the frame directly ahead stops the vehicle at the contact" ) {
        add_frame( origin + tripoint_rel_ms::east );
        REQUIRE( realtime::step_vehicle( you, here, moving, {}, std::chrono::milliseconds( 1 ) ) );
        REQUIRE( moving.realtime_pose );
        CHECK( moving.realtime_pose->x == start.x );
        CHECK( moving.velocity == 0 );
    }
    SECTION( "a struck vehicle coasts along the impact vector without rotating its chassis" ) {
        vehicle &struck = add_frame( origin + 2 * tripoint_rel_ms::east );
        for( vehicle *veh : { &moving, &struck } ) {
            REQUIRE( veh->install_part( here, point_rel_ms::zero, vpart_id( "wheel_mount_light" ) ) >= 0 );
            REQUIRE( veh->install_part( here, point_rel_ms::zero, vpart_id( "wheel_small" ) ) >= 0 );
        }
        bool stop_at_wall = false;
        SECTION( "side impact" ) {
            struck.face.init( 90_degrees );
        }
        SECTION( "impact drives the frame backward" ) {
            struck.face.init( 180_degrees );
        }
        SECTION( "a solid wall stops the coasting vehicle" ) {
            struck.face.init( 90_degrees );
            stop_at_wall = true;
        }
        struck.move = struck.face;
        moving.realtime_pose->speed = 1500.0;
        for( int i = 0; i < 20 && struck.velocity == 0; ++i ) {
            REQUIRE( realtime::step_vehicle( you, here, moving, {}, std::chrono::milliseconds( 50 ) ) );
        }
        CAPTURE( realtime::ground_vehicle_pose( moving ).x, moving.velocity, struck.pos_abs() );
        REQUIRE( struck.velocity != 0 );
        REQUIRE( struck.realtime_pose );
        const auto before = realtime::ground_vehicle_pose( struck );
        if( stop_at_wall ) {
            here.ter_set( origin + 3 * tripoint_rel_ms::east, ter_id( "t_rock" ) );
        }
        realtime::step_coasting_vehicles( here, &moving, std::chrono::milliseconds( 50 ) );
        const auto after = realtime::ground_vehicle_pose( struck );
        if( stop_at_wall ) {
            CHECK( after.x == before.x );
            CHECK( struck.velocity == 0 );
        } else {
            CHECK( after.x > before.x );
        }
        CHECK( after.y == Approx( before.y ) );
        CHECK( after.heading == Approx( before.heading ) );
        CHECK( std::abs( after.speed ) < std::abs( before.speed ) );
    }
}

TEST_CASE( "realtime_driver_boards_a_stationary_reachable_seat", "[vehicle][realtime_vehicle]" )
{
    using namespace realtime;
    restore_on_out_of_scope restore_calendar( calendar::turn );
    clear_map();
    clear_avatar();
    set_time_to_day();
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 60, 60, 0 );
    const auto east = origin + tripoint_rel_ms::east;
    you.setpos( here, east );
    on_out_of_scope cleanup( [&] {
        if( you.in_vehicle ) {
            here.unboard_passenger( you, you.pos_bub( here ) );
        }
        clear_vehicles();
    } );
    here.ter_set( origin, ter_id( "t_pavement" ) );
    here.ter_set( east, ter_id( "t_pavement" ) );
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin, 0_degrees, 0, 0, false );
    REQUIRE( car );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "frame" ) ) >= 0 );
    const int seat = car->install_part( here, point_rel_ms::zero, vpart_id( "seat" ) );
    REQUIRE( seat >= 0 );
    REQUIRE( car->install_part( here, point_rel_ms::zero, vpart_id( "controls" ) ) >= 0 );
    car->engine_on = true;
    car->is_locked = false;
    car->realtime_pose = ground_vehicle_pose( *car );
    car->realtime_pose->x += 0.25;
    here.rebuild_vehicle_level_caches();
    here.build_map_cache( 0, true );
    REQUIRE( you.sees( here, origin ) );
    REQUIRE( can_board_mount( here, *car, seat, you.posz() ) );
    SECTION( "fractional motion keeps the driver outside" ) {
        car->realtime_pose->speed = 0.25;
    }
    SECTION( "vertical motion keeps the driver outside" ) {
        car->vertical_velocity = -1;
    }
    SECTION( "align to the stopped seat instead of the map tile center" ) {
        REQUIRE( interact_with_vehicle_controls( you, here, here.get_abs( origin ) ) );
        CHECK( you.controlling_vehicle );
        CHECK( passenger_seat( *car, you ) == seat );
        CHECK( you.realtime_tile_position()[0] == Approx( 0.75 ) );
        return;
    }
    CHECK_FALSE( can_board_mount( here, *car, seat, you.posz() ) );
    REQUIRE( interact_with_vehicle_controls( you, here, here.get_abs( origin ) ) );
    CHECK_FALSE( you.in_vehicle );
    CHECK_FALSE( you.controlling_vehicle );
    CHECK( you.pos_bub( here ) == east );
    CHECK_FALSE( car->part( seat ).has_flag( vp_flag::passenger_flag ) );
}

TEST_CASE( "realtime_passengers_walk_relative_to_a_coasting_vehicle", "[vehicle][realtime_vehicle]" )
{
    using namespace realtime;
    clear_map();
    clear_avatar();
    on_out_of_scope cleanup( [] { clear_vehicles(); } );
    map &here = get_map();
    avatar &you = get_avatar();
    const tripoint_bub_ms origin( 60, 60, 0 );
    you.setpos( here, origin + tripoint_rel_ms( -4, -4, 0 ) );
    for( const auto &tile : here.points_in_radius( origin, 5 ) ) {
        here.ter_set( tile, ter_id( "t_pavement" ) );
    }
    vehicle *car = here.add_vehicle( vproto_id( "none" ), origin, 90_degrees, 0, 0, false );
    REQUIRE( car );
    for( int i = 0; i < 2; ++i ) {
        const point_rel_ms mount( i, 0 );
        REQUIRE( car->install_part( here, mount, vpart_id( "frame" ) ) >= 0 );
        REQUIRE( car->install_part( here, mount, vpart_id( "aisle" ) ) >= 0 );
        // A bare frame stops before the first 50 ms coasting step.
        REQUIRE( car->install_part( here, mount, vpart_id( "wheel_mount_light" ) ) >= 0 );
        REQUIRE( car->install_part( here, mount, vpart_id( "wheel_small" ) ) >= 0 );
    }
    here.add_vehicle_to_cache( car );
    here.build_map_cache( origin.z(), true );
    here.board_vehicle( origin, &you );
    REQUIRE( you.in_vehicle );
    const int first = passenger_seat( *car, you );
    REQUIRE( first >= 0 );
    const int second = car->part_with_feature( point_rel_ms( 1, 0 ), VPFLAG_BOARDABLE, true );
    REQUIRE( second >= 0 );
    REQUIRE( first != second );
    const auto start = ground_vehicle_pose( *car );
    car->realtime_pose = start;
    car->realtime_pose->speed = 500;
    car->velocity = 500;
    const auto y = [&]() { return you.pos_abs().y() + you.realtime_tile_position()[1]; };
    SECTION( "on releasing the controls the driver stays aboard without braking" ) {
        you.controlling_vehicle = true;
        REQUIRE( interact_with_vehicle_controls( you, here, you.pos_abs() ) );
        CHECK_FALSE( you.controlling_vehicle );
        CHECK( car->velocity == 500 );
        CHECK( passenger_vehicle( here, you ) == car );
        CHECK( passenger_seat( *car, you ) == first );
    }
    SECTION( "a driver cannot step through a corner or onto a hazard" ) {
        you.controlling_vehicle = true;
        car->velocity = 0;
        car->realtime_pose->speed = 0;
        const auto north = origin + tripoint_rel_ms::north;
        const auto east = origin + tripoint_rel_ms::east;
        for( const auto &tile : here.points_in_radius( origin, 1, 0 ) ) {
            if( !here.veh_at( tile ) ) {
                here.ter_set( tile, ter_id( "t_rock" ) );
            }
        }
        SECTION( "an empty diagonal across two walls is unreachable" ) {
            here.ter_set( north + tripoint_rel_ms::east, ter_id( "t_pavement" ) );
        }
        SECTION( "deep water is not an automatic exit" ) {
            here.ter_set( north, ter_id( "t_water_dp" ) );
        }
        SECTION( "the visible chassis still occupies part of the exit" ) {
            here.ter_set( east, ter_id( "t_pavement" ) );
            car->realtime_pose->x += 0.35;
            you.set_realtime_tile_position( 0.85, 0.5 );
        }
        SECTION( "a neighboring creature straddles the exit" ) {
            here.ter_set( north, ter_id( "t_pavement" ) );
            const auto next = north + tripoint_rel_ms::north;
            auto other = make_shared_fast<monster>( mtype_id( "mon_zombie" ), next );
            REQUIRE( get_creature_tracker().add( other ) );
            on_out_of_scope remove_other( [&] { get_creature_tracker().remove( *other ); } );
            other->set_realtime_tile_position( 0.5, 0.98 );
            REQUIRE( interact_with_vehicle_controls( you, here, you.pos_abs() ) );
            CHECK_FALSE( you.controlling_vehicle );
            CHECK( passenger_seat( *car, you ) == first );
            return;
        }
        REQUIRE( interact_with_vehicle_controls( you, here, you.pos_abs() ) );
        CHECK_FALSE( you.controlling_vehicle );
        CHECK( you.in_vehicle );
        CHECK( passenger_seat( *car, you ) == first );
        CHECK( you.pos_bub( here ) == origin );
    }
    SECTION( "stepping out uses the nearest reachable exit and leaves the car parked" ) {
        you.controlling_vehicle = true;
        car->velocity = 0;
        car->realtime_pose->speed = 0;
        you.set_realtime_tile_position( 0.62, 0.5 );
        const auto exit = here.get_abs( origin + tripoint_rel_ms::east );
        REQUIRE( interact_with_vehicle_controls( you, here, you.pos_abs() ) );
        CHECK_FALSE( you.controlling_vehicle );
        CHECK_FALSE( you.in_vehicle );
        CHECK_FALSE( car->skidding );
        CHECK( passenger_seat( *car, you ) == -1 );
        CHECK( you.pos_abs() == exit );
        CHECK( you.realtime_tile_position()[0] == Approx( 0.5 ) );
    }
    SECTION( "either speed representation prevents an automatic exit" ) {
        you.controlling_vehicle = true;
        SECTION( "fractional motion" ) {
            car->velocity = 0;
            car->realtime_pose->speed = -0.25;
        }
        SECTION( "map motion" ) {
            car->realtime_pose->speed = 0;
        }
        REQUIRE( interact_with_vehicle_controls( you, here, you.pos_abs() ) );
        CHECK_FALSE( you.controlling_vehicle );
        CHECK( passenger_seat( *car, you ) == first );
    }
    SECTION( "seat transfer and sub-tile position survive chassis displacement" ) {
        walk_in_vehicle( here, *car, you, 0, 0.35 );
        CHECK( y() == Approx( start.y + 0.35 ) );
        CHECK( passenger_seat( *car, you ) == first );
        walk_in_vehicle( here, *car, you, 0, 0.35 );
        CHECK( y() == Approx( start.y + 0.70 ) );
        CHECK( passenger_seat( *car, you ) == second );
        CHECK_FALSE( car->part( first ).has_flag( vp_flag::passenger_flag ) );
        REQUIRE( car->boarded_parts().size() == 1 );
        // Force a crossing of the map cell edge while still inside the aisle.
        car->realtime_pose->y += 0.45;
        you.set_realtime_tile_position( 0.5, 0.65 );
        step_coasting_vehicles( here, nullptr, std::chrono::milliseconds( 50 ) );
        const auto after = ground_vehicle_pose( *car );
        CHECK( after.y > start.y + 0.5 );
        CHECK( y() == Approx( after.y + 0.70 ) );
        CHECK( passenger_seat( *car, you ) == second );
    }
    SECTION( "an occupied aisle and the outer edge block movement" ) {
        car->part( second ).set_flag( vp_flag::passenger_flag );
        walk_in_vehicle( here, *car, you, 0, 0.5 );
        CHECK( y() <= start.y + 0.201 );
        CHECK( passenger_seat( *car, you ) == first );
        car->part( second ).remove_flag( vp_flag::passenger_flag );
        walk_in_vehicle( here, *car, you, 0.5, 0 );
        CHECK( you.realtime_tile_position()[0] <= 0.701 );
        CHECK( you.in_vehicle );
    }
}

TEST_CASE( "detaching_vehicle_unboards_passengers", "[vehicle]" )
{
    clear_map();
    const tripoint_bub_ms test_origin( 60, 60, 0 );
    const tripoint_bub_ms vehicle_origin = test_origin;
    map &here = get_map();
    Character &player_character = get_player_character();
    vehicle *veh_ptr = here.add_vehicle( vehicle_prototype_bicycle, vehicle_origin, -90_degrees, 0,
                                         0 );
    here.board_vehicle( test_origin, &player_character );
    REQUIRE( player_character.in_vehicle );
    here.detach_vehicle( veh_ptr );
    REQUIRE( !player_character.in_vehicle );
}

TEST_CASE( "destroy_grabbed_vehicle_section", "[vehicle]" )
{
    GIVEN( "A vehicle grabbed by the player" ) {
        map &here = get_map();
        const tripoint_bub_ms test_origin( 60, 60, 0 );
        avatar &player_character = get_avatar();
        player_character.setpos( here, test_origin );
        const tripoint_bub_ms vehicle_origin = test_origin + tripoint::south_east;
        vehicle *veh_ptr = here.add_vehicle( vehicle_prototype_bicycle, vehicle_origin, -90_degrees,
                                             0, 0 );
        REQUIRE( veh_ptr != nullptr );
        tripoint_bub_ms grab_point = test_origin + tripoint::east;
        player_character.grab( object_type::VEHICLE, tripoint_rel_ms::east );
        REQUIRE( player_character.get_grab_type() == object_type::VEHICLE );
        REQUIRE( player_character.grab_point == tripoint_rel_ms::east );
        WHEN( "The vehicle section grabbed by the player is destroyed" ) {
            here.destroy( grab_point );
            REQUIRE( veh_ptr->get_parts_at( &here, grab_point, "", part_status_flag::available ).empty() );
            THEN( "The player's grab is released" ) {
                CHECK( player_character.get_grab_type() == object_type::NONE );
                CHECK( player_character.grab_point == tripoint_rel_ms::zero );
            }
        }
    }
}

TEST_CASE( "add_item_to_broken_vehicle_part", "[vehicle]" )
{
    map &here = get_map();
    clear_map();
    const tripoint_bub_ms test_origin( 60, 60, 0 );
    const tripoint_bub_ms vehicle_origin = test_origin;
    vehicle *veh_ptr = here.add_vehicle( vehicle_prototype_bicycle, vehicle_origin, 0_degrees,
                                         0, 0 );
    REQUIRE( veh_ptr != nullptr );

    const tripoint_bub_ms pos = vehicle_origin + tripoint::west;
    const std::optional<vpart_reference> ovp_cargo = here.veh_at( pos ).cargo();
    REQUIRE( ovp_cargo );
    //Must not be broken yet
    REQUIRE( !ovp_cargo->part().is_broken() );
    //For some reason (0 - cargo_part->hp()) is just not enough to destroy a part
    REQUIRE( veh_ptr->mod_hp( ovp_cargo->part(), -( 1 + ovp_cargo->part().hp() ) ) );
    //Now it must be broken
    REQUIRE( ovp_cargo->part().is_broken() );
    //Now part is really broken, adding an item should fail
    const item itm2 = item( itype_jeans );
    REQUIRE( !veh_ptr->add_item( here, ovp_cargo->part(), itm2 ) );
}

TEST_CASE( "starting_bicycle_damaged_pedal", "[vehicle]" )
{
    clear_map();
    const tripoint_bub_ms test_origin( 60, 60, 0 );
    const tripoint_bub_ms vehicle_origin = test_origin;
    map &here = get_map();
    Character &player_character = get_player_character();
    vehicle *veh_ptr = here.add_vehicle( vehicle_prototype_bicycle, vehicle_origin, -90_degrees, 0,
                                         0 );
    here.board_vehicle( test_origin, &player_character );
    REQUIRE( player_character.in_vehicle );
    REQUIRE( veh_ptr->engines.size() == 1 );

    vehicle_part &pedal = veh_ptr->part( veh_ptr->engines[ 0 ] );

    SECTION( "when the pedal has 1/4 hp" ) {
        veh_ptr->set_hp( pedal, pedal.hp() * 0.25, true );
        // Try starting the engine 100 time because it is random that a combustion engine does fails
        for( int i = 0; i < 100 ; i++ ) {
            CHECK( veh_ptr->start_engine( here, pedal ) );
        }
    }

    SECTION( "when the pedal has 0 hp" ) {
        veh_ptr->set_hp( pedal, 0, true );

        CHECK_FALSE( veh_ptr->start_engine( here, pedal ) );
    }

    here.detach_vehicle( veh_ptr );
}

struct vehicle_preset {
    itype_id vehicle_itype_id; // folding vehicle to test
    std::vector<itype_id> tool_itype_ids; // tool to grant
};

struct damage_preset {
    int damage;
    int degradation;
    int expect_damage;
    int expect_degradation;
    int expect_hp;
};

static void complete_activity( Character &u, const activity_actor &act )
{
    u.assign_activity( act );
    while( !u.activity.is_null() ) {
        u.set_moves( u.get_speed() );
        u.activity.do_turn( u );
    }
}

static void spawn_tools_nearby( map &m, Character &u, const vehicle_preset &veh_preset )
{
    map_stack spot = m.i_at( u.pos_bub() + tripoint::north );
    for( const itype_id &tool_itype_id : veh_preset.tool_itype_ids ) {
        spot.insert( item( tool_itype_id ) );
    }
    u.invalidate_crafting_inventory();
}

static void clear_spawned_tools( map &m, Character &u )
{
    m.i_at( u.pos_bub() + tripoint::north ).clear();
    u.invalidate_crafting_inventory();
}

static void unfold_and_check( const vehicle_preset &veh_preset, const damage_preset &damage_preset )
{
    map &m = get_map();
    Character &u = get_player_character();

    clear_avatar();
    clear_map();
    clear_vehicles( &m );

    u.worn.wear_item( u, item( itype_debug_backpack ), false, false );

    item veh_item( veh_preset.vehicle_itype_id );

    // save these to compare against player folded item later
    const units::volume factory_item_volume = veh_item.volume();
    const units::mass factory_item_weight = veh_item.weight();

    CAPTURE( veh_preset.vehicle_itype_id.str() );
    for( const itype_id &tool_itype_id : veh_preset.tool_itype_ids ) {
        CAPTURE( tool_itype_id.str() );
    }
    CAPTURE( damage_preset.damage, damage_preset.degradation, damage_preset.expect_damage,
             damage_preset.expect_degradation, damage_preset.expect_hp );

    if( !veh_preset.tool_itype_ids.empty() ) {
        INFO( "unfolding vehicle should fail without required tool" );
        {
            complete_activity( u, vehicle_unfolding_activity_actor( veh_item ) );

            // should have no value because avatar has no required tool to unfold
            REQUIRE( !m.veh_at( u.pos_abs() ).has_value() );

            // the folded item should drop and needs to be deleted from the map
            map_stack map_items = m.i_at( u.pos_bub() );
            REQUIRE( map_items.size() == 1 );
            map_items.clear();
        }
    }

    INFO( "unfolding vehicle item sourced from item factory" );

    spawn_tools_nearby( m, u, veh_preset );
    complete_activity( u, vehicle_unfolding_activity_actor( veh_item ) );
    clear_spawned_tools( m, u );

    // should succeed now avatar has hand_pump
    optional_vpart_position ovp = m.veh_at( u.pos_abs() );
    REQUIRE( ovp.has_value() );

    // set damage/degradation on every part
    vehicle &veh = ovp->vehicle();
    for( const vpart_reference &vpr : veh.get_all_parts() ) {
        vehicle_part &vp = vpr.part();
        item base = vp.get_base();
        base.set_degradation( damage_preset.degradation );
        base.set_damage( damage_preset.damage );
        vp.set_base( std::move( base ) );
    }

    // fold into an item
    spawn_tools_nearby( m, u, veh_preset );
    complete_activity( u, vehicle_folding_activity_actor( veh ) );
    clear_spawned_tools( m, u );

    // should have no value as vehicle is now folded into item
    REQUIRE( !m.veh_at( u.pos_abs() ).has_value() );

    // copy the player-folded vehicle item and delete it from the map
    map_stack map_items = m.i_at( u.pos_bub() );
    REQUIRE( map_items.size() == 1 );
    item player_folded_veh = map_items.only_item();
    map_items.clear();

    // check player-folded vehicle has same volume/weight as item factory one
    // may be have some kind of approximation here for packaging/wrappings?
    CHECK( factory_item_volume == player_folded_veh.volume() );
    CHECK( factory_item_weight == player_folded_veh.weight() );

    // unfold the player folded one
    spawn_tools_nearby( m, u, veh_preset );
    complete_activity( u, vehicle_unfolding_activity_actor( player_folded_veh ) );
    clear_spawned_tools( m, u );

    optional_vpart_position ovp_unfolded = m.veh_at( u.pos_abs() );
    REQUIRE( ovp_unfolded.has_value() );

    // verify the damage/degradation roundtripped via serialization on every part
    for( const vpart_reference &vpr : ovp_unfolded->vehicle().get_all_parts() ) {
        vehicle_part &vp = vpr.part();
        CAPTURE( vp.name() );
        const item &base = vp.get_base();
        const bool expect_degradation = base.type->degrade_increments() > 0;
        if( expect_degradation ) {
            CHECK( base.damage() == damage_preset.expect_damage );
            CHECK( base.degradation() == damage_preset.expect_degradation );
        }
        CHECK( ( vp.max_damage() - vp.damage() ) == damage_preset.expect_hp );
    }

    m.destroy_vehicle( &ovp_unfolded->vehicle() );
}

// Testing iuse::unfold_generic and vehicle part degradation
TEST_CASE( "Unfolding_vehicle_parts_and_testing_degradation", "[item][degradation][vehicle]" )
{
    std::vector<vehicle_preset> vehicle_presets {
        { itype_folded_inflatable_boat,    { itype_hand_pump } },
        { itype_folded_wheelchair_generic, { } },
        { itype_folded_bicycle,            { } },
    };

    const std::vector<damage_preset> presets {
        {    0,    0,    0,    0, 4000 },
        { 1000, 1000, 1000, 1000, 3000 },
        { 2000, 2000, 2000, 2000, 2000 },
        { 2500, 1500, 2500, 1500, 1500 },
        { 3999, 3999, 3999, 3999,    1 },
    };

    for( const vehicle_preset &veh_preset : vehicle_presets ) {
        for( const damage_preset &damage_preset : presets ) {
            unfold_and_check( veh_preset, damage_preset );
        }
    }

    clear_vehicles( &get_map() );
}

struct folded_item_damage_preset {
    itype_id folded_vehicle_item;
    int item_damage_first_fold;
    int item_damage_second_fold;
    int part_damage_second_unfold; // sum of damage over all parts
    int part_damage_third_unfold;  // sum of damage over all parts
};

static void check_folded_item_to_parts_damage_transfer( const folded_item_damage_preset &preset )
{
    CAPTURE( preset.folded_vehicle_item.str(),
             preset.item_damage_first_fold, preset.item_damage_second_fold,
             preset.part_damage_second_unfold, preset.part_damage_third_unfold );

    // exact damage numbers are checked against, there should be almost no rng,
    // only the part damage is pseudo-random spread, while total damage should
    // round trip well in integers
    clear_avatar();
    clear_map();

    map &m = get_map();
    Character &u = get_player_character();

    u.worn.wear_item( u, item( itype_debug_backpack ), false, false );

    item veh_item( preset.folded_vehicle_item );

    // unfold fresh item factory item
    complete_activity( u, vehicle_unfolding_activity_actor( veh_item ) );

    optional_vpart_position ovp = m.veh_at( u.pos_abs() );
    REQUIRE( ovp.has_value() );

    // don't actually need point_rel_ms::north but damage_all filters out direct damage
    // do some damage so it is transferred when folding
    ovp->vehicle().damage_all( m, 100, 100, damage_pure, ovp->mount_pos() + point_rel_ms::north );

    // fold vehicle into an item
    complete_activity( u, vehicle_folding_activity_actor( ovp->vehicle() ) );

    ovp = m.veh_at( u.pos_abs() );
    REQUIRE( !ovp.has_value() );

    // copy the player-folded vehicle item and delete it from the map
    map_stack map_items = m.i_at( u.pos_bub() );
    REQUIRE( map_items.size() == 1 );
    item player_folded_veh = map_items.only_item();
    map_items.clear();

    // check the damage was transferred from parts to folded item
    CHECK( player_folded_veh.damage() == preset.item_damage_first_fold );
    CHECK( player_folded_veh.get_var( "avg_part_damage", 0.0 ) == preset.item_damage_first_fold );

    complete_activity( u, vehicle_unfolding_activity_actor( player_folded_veh ) );

    ovp = m.veh_at( u.pos_abs() );
    REQUIRE( ovp.has_value() );

    int part_damage_before = 0;
    for( const vpart_reference &vpr : ovp->vehicle().get_all_parts() ) {
        part_damage_before += vpr.part().damage();
    }

    // check damage correctly transferred from item to vehicle parts
    CHECK( part_damage_before == preset.part_damage_second_unfold );

    complete_activity( u, vehicle_folding_activity_actor( ovp->vehicle() ) );

    ovp = m.veh_at( u.pos_abs() );
    REQUIRE( !ovp.has_value() );
    map_items = m.i_at( u.pos_bub() );
    REQUIRE( map_items.size() == 1 );
    player_folded_veh = map_items.only_item();
    map_items.clear();

    // check that we don't add extra item damage after folding
    CHECK( player_folded_veh.damage() == preset.item_damage_first_fold );
    CHECK( player_folded_veh.get_var( "avg_part_damage", 0.0 ) == preset.item_damage_first_fold );

    // add some more damage to the item
    player_folded_veh.mod_damage( 300 );

    // unfold and check extra damage gets distributed into vehicleparts
    complete_activity( u, vehicle_unfolding_activity_actor( player_folded_veh ) );
    ovp = m.veh_at( u.pos_abs() );
    REQUIRE( ovp.has_value() );

    // add up damage on all parts
    int part_damage_after = 0;
    for( const vpart_reference &vpr : ovp->vehicle().get_all_parts() ) {
        part_damage_after += vpr.part().damage();
    }

    {
        INFO( "Checking extra item damage gets distributed to vehicle parts." );
        CHECK( part_damage_after > part_damage_before );
        CHECK( part_damage_after == preset.part_damage_third_unfold );
    }

    complete_activity( u, vehicle_folding_activity_actor( ovp->vehicle() ) );

    REQUIRE( !m.veh_at( u.pos_abs() ) );
    map_items = m.i_at( u.pos_bub() );
    REQUIRE( map_items.size() == 1 );
    player_folded_veh = map_items.only_item();
    map_items.clear();

    CHECK( player_folded_veh.damage() == preset.item_damage_second_fold );
    CHECK( player_folded_veh.get_var( "avg_part_damage", 0.0 ) == preset.item_damage_second_fold );
}

TEST_CASE( "Check_folded_item_damage_transfers_to_parts_and_vice_versa", "[item][vehicle]" )
{
    std::vector<folded_item_damage_preset> presets {
        { itype_folded_wheelchair_generic, 2111, 2411, 12666, 14466 },
        { itype_folded_bicycle,            1689, 1989, 18582, 21882 },
    };

    for( const folded_item_damage_preset &preset : presets ) {
        check_folded_item_to_parts_damage_transfer( preset );
    }
}

// Basically a copy of vehicle::connect() that uses an arbitrary cord type
static void connect_power_line( const tripoint_bub_ms &src_pos, const tripoint_bub_ms &dst_pos,
                                const itype_id &itm )
{
    map &here = get_map();

    const optional_vpart_position target_vp = here.veh_at( dst_pos );
    const optional_vpart_position source_vp = here.veh_at( src_pos );
    if( !target_vp || !source_vp || &target_vp->vehicle() == &source_vp->vehicle() ) {
        return;
    }

    item cord( itm );
    cord.link_to( target_vp, source_vp, link_state::vehicle_port );
}

TEST_CASE( "power_cable_stretch_disconnect" )
{
    clear_map();
    clear_avatar();
    map &m = get_map();
    Character &player_character = get_player_character();
    const int max_displacement = 50;
    const std::optional<item> stand_lamp1( itype_test_standing_lamp );
    const std::optional<item> stand_lamp2( itype_test_standing_lamp );

    const tripoint_bub_ms app1_pos( HALF_MAPSIZE_X + 2, HALF_MAPSIZE_Y + 2, 0 );
    const tripoint_bub_ms app2_pos( app1_pos + tripoint( 2, 2, 0 ) );

    place_appliance( m, app1_pos, vpart_ap_test_standing_lamp, player_character, stand_lamp1 );
    place_appliance( m, app2_pos, vpart_ap_test_standing_lamp, player_character, stand_lamp2 );

    optional_vpart_position app1_part = m.veh_at( app1_pos );
    optional_vpart_position app2_part = m.veh_at( app2_pos );
    REQUIRE( app1_part.has_value() );
    REQUIRE( app2_part.has_value() );
    vehicle &app1 = app1_part.part_displayed()->vehicle();
    vehicle &app2 = app2_part.part_displayed()->vehicle();
    REQUIRE( app1.part_count() == 1 );
    REQUIRE( app2.part_count() == 1 );

    GIVEN( "connected via regular power cord" ) {
        connect_power_line( app1_pos, app2_pos, itype_test_power_cord );
        REQUIRE( app1.part_count() == 2 );
        REQUIRE( app2.part_count() == 2 );

        REQUIRE( app1.part( 1 ).get_base().type->maximum_charges() == 3 );
        REQUIRE( app1.part( 1 ).get_base().max_link_length() == 3 );

        const int max_dist = app1.part( 1 ).get_base().type->maximum_charges();

        WHEN( "displacing first appliance to the left" ) {
            for( int i = 0;
                 rl_dist( app1.pos_abs(), app2.pos_abs() ) <= max_dist &&
                 i < max_displacement; i++ ) {
                CHECK( app1.part_count() == 2 );
                CHECK( app2.part_count() == 2 );
                m.displace_vehicle( app1, tripoint_rel_ms::west );
                app1.part_removal_cleanup( m );
                app2.part_removal_cleanup( m );
            }
            CAPTURE( app1.pos_abs() );
            CAPTURE( app2.pos_abs() );
            CHECK( app1.part_count() == 1 );
            CHECK( app2.part_count() == 1 );
        }

        WHEN( "displacing second appliance to the right" ) {
            for( int i = 0;
                 rl_dist( app1.pos_abs(), app2.pos_abs() ) <= max_dist &&
                 i < max_displacement; i++ ) {
                CHECK( app1.part_count() == 2 );
                CHECK( app2.part_count() == 2 );
                m.displace_vehicle( app2, tripoint_rel_ms::east );
                app1.part_removal_cleanup( m );
                app2.part_removal_cleanup( m );
            }
            CAPTURE( app1.pos_abs() );
            CAPTURE( app2.pos_abs() );
            CHECK( app1.part_count() == 1 );
            CHECK( app2.part_count() == 1 );
        }
    }

    GIVEN( "connected via extension cable" ) {
        connect_power_line( app1_pos, app2_pos, itype_test_extension_cable );
        REQUIRE( app1.part_count() == 2 );
        REQUIRE( app2.part_count() == 2 );

        REQUIRE( app1.part( 1 ).get_base().type->maximum_charges() == 10 );
        REQUIRE( app1.part( 1 ).get_base().max_link_length() == 10 );

        const int max_dist = app1.part( 1 ).get_base().type->maximum_charges();

        WHEN( "displacing first appliance to the left" ) {
            for( int i = 0;
                 rl_dist( app1.pos_abs(), app2.pos_abs() ) <= max_dist &&
                 i < max_displacement; i++ ) {
                CHECK( app1.part_count() == 2 );
                CHECK( app2.part_count() == 2 );
                m.displace_vehicle( app1, tripoint_rel_ms::west );
                app1.part_removal_cleanup( m );
                app2.part_removal_cleanup( m );
            }
            CAPTURE( app1.pos_abs() );
            CAPTURE( app2.pos_abs() );
            CHECK( app1.part_count() == 1 );
            CHECK( app2.part_count() == 1 );
        }

        WHEN( "displacing second appliance to the right" ) {
            for( int i = 0;
                 rl_dist( app1.pos_abs(), app2.pos_abs() ) <= max_dist &&
                 i < max_displacement; i++ ) {
                CHECK( app1.part_count() == 2 );
                CHECK( app2.part_count() == 2 );
                m.displace_vehicle( app2, tripoint_rel_ms::east );
                app1.part_removal_cleanup( m );
                app2.part_removal_cleanup( m );
            }
            CAPTURE( app1.pos_abs() );
            CAPTURE( app2.pos_abs() );
            CHECK( app1.part_count() == 1 );
            CHECK( app2.part_count() == 1 );
        }
    }
}

struct rack_activation {
    int racking_vehicle_index; // vehicle with the rack
    tripoint_bub_ms rack_pos;  // rack to activate
    int racked_vehicle_index;  // vehicle to rack on it
    bool expect_failure;       // whether this activation is expected to fail
};

// for each preset all vehicles are spawned at specified positions/facings
// then racking activities in rack_orders are executed
// then unracking activities in unrack_orders are executed
struct rack_preset {
    std::vector<vproto_id> vehicles;            // vehicles to spawn, index matching positions/facings
    std::vector<tripoint_bub_ms> positions;     // spawned vehicle position
    std::vector<point_rel_ms> install_racks;    // install racks on first vehicle at these mounts
    std::vector<units::angle> facings;          // spawned vehicle facing
    std::vector<rack_activation> rack_orders;   // racking orders
    std::vector<rack_activation> unrack_orders; // unracking orders
};

static void rack_check( const rack_preset &preset )
{
    REQUIRE( preset.vehicles.size() == preset.positions.size() );
    REQUIRE( preset.vehicles.size() == preset.facings.size() );

    map &m = get_map();
    Character &u = get_player_character();

    clear_avatar();
    clear_map();
    clear_vehicles( &m );

    std::vector<vehicle *> vehs;
    std::vector<std::string> veh_names;

    for( size_t i = 0; i < preset.vehicles.size(); i++ ) {
        CAPTURE( preset.vehicles[i], preset.positions[i], preset.facings[i] );
        vehicle *veh_ptr = m.add_vehicle( preset.vehicles[i], preset.positions[i],
                                          preset.facings[i], 0, 0 );
        REQUIRE( veh_ptr != nullptr );
        veh_ptr->refresh( );
        vehs.push_back( veh_ptr );
        veh_names.push_back( veh_ptr->name );
    }

    for( const point_rel_ms &rack_pos : preset.install_racks ) {
        vehs[0]->install_part( m, rack_pos, vpart_bike_rack );
    }

    for( const rack_activation &rack_act : preset.rack_orders ) {
        CAPTURE( rack_act.racked_vehicle_index, rack_act.racking_vehicle_index, rack_act.rack_pos );

        vehicle &racking_veh = *vehs[rack_act.racking_vehicle_index];
        vehicle &racked_veh = *vehs[rack_act.racked_vehicle_index];

        const std::vector<vehicle_part *> rack_parts = racking_veh.get_parts_at( &m, rack_act.rack_pos,
                "BIKE_RACK_VEH",
                part_status_flag::available );
        REQUIRE( rack_parts.size() == 1 );
        const int rack_idx = racking_veh.index_of_part( rack_parts[0] );
        REQUIRE( rack_idx >= 0 );
        CAPTURE( rack_idx );

        const auto rackables = racking_veh.find_vehicles_to_rack( &m, rack_idx );
        REQUIRE( !rackables.empty() );

        const auto this_rackable = std::find_if( rackables.begin(), rackables.end(),
        [&racked_veh]( const vehicle::rackable_vehicle & rackable ) {
            return rackable.veh == &racked_veh;
        } );
        REQUIRE( this_rackable != rackables.end() );

        std::string error = capture_debugmsg_during( [&u, &racking_veh, &this_rackable]() {
            bikerack_racking_activity_actor racking_actor( racking_veh,
                    *this_rackable->veh, this_rackable->racks );
            // racked_veh, this_rackable->veh and vehs[] element are invalid past this point
            complete_activity( u, racking_actor );
        } );

        if( !rack_act.expect_failure ) {
            CAPTURE( error );
            REQUIRE( error.empty() );
        } else {
            REQUIRE( error ==
                     "vehicle named Foldable wheelchair is already racked on this vehicle"
                     "racking actor failed: failed racking Foldable wheelchair on Station Wagon, "
                     "racks: [82, 81, and 79]." );
        }

        const optional_vpart_position ovp_racked = m.veh_at(
                    preset.positions[rack_act.racked_vehicle_index] );
        REQUIRE( ovp_racked.has_value() );
        if( !rack_act.expect_failure ) {
            REQUIRE( &ovp_racked->vehicle() == &racking_veh );
        } else {
            REQUIRE( &ovp_racked->vehicle() != &racking_veh );
        }
    }

    for( const rack_activation &rack_act : preset.unrack_orders ) {
        const optional_vpart_position ovp_racked = m.veh_at( rack_act.rack_pos );
        REQUIRE( ovp_racked.has_value() );

        const auto rack_parts = ovp_racked->vehicle().get_parts_at( &m, rack_act.rack_pos,
                                "BIKE_RACK_VEH", part_status_flag::available );
        REQUIRE( rack_parts.size() == 1 );
        const int rack_idx = ovp_racked->vehicle().index_of_part( rack_parts[0] );
        REQUIRE( rack_idx >= 0 );
        CAPTURE( rack_idx );

        const auto unrackables = ovp_racked->vehicle().find_vehicles_to_unrack( rack_idx );
        if( rack_act.expect_failure ) {
            REQUIRE( unrackables.empty() );
        } else {
            REQUIRE( !unrackables.empty() );

            const auto this_unrackable = std::find_if( unrackables.begin(), unrackables.end(),
            [&]( const vehicle::unrackable_vehicle & unrackable ) {
                return unrackable.name == veh_names[rack_act.racked_vehicle_index];
            } );
            REQUIRE( this_unrackable != unrackables.end() );

            bikerack_unracking_activity_actor unracking_actor( ovp_racked->vehicle(),
                    this_unrackable->parts, this_unrackable->racks );
            complete_activity( u, unracking_actor );
        }
    }

    for( size_t i = 0; i < preset.vehicles.size(); i++ ) {
        INFO( "despawning vehicle" );
        CAPTURE( preset.vehicles[i], preset.positions[i] );
        const optional_vpart_position ovp = m.veh_at( preset.positions[i] );
        REQUIRE( ovp.has_value() );
        m.destroy_vehicle( &ovp->vehicle() );
    }
}

// Testing vehicle racking and unracking
TEST_CASE( "Racking_and_unracking_tests", "[vehicle][bikerack]" )
{
    // Very weird logic used. The data is set up using relative data and then setup code moves the whole lot into their proper locations.
    std::vector<rack_preset> racking_presets {
        // basic test; rack bike on car, unrack it, everything should succeed
        {
            { vehicle_prototype_car, vehicle_prototype_bicycle },
            { tripoint_bub_ms::zero,         tripoint_bub_ms( -4, 0, 0 ) },
            { { -3, -1 }, { -3, 0}, { -3, 1}, { -3, 2}},
            { 0_degrees,             90_degrees },

            { { 0, tripoint_bub_ms( -3, -1, 0 ), 1, false } }, // rack bicycle to car
            { { 0, tripoint_bub_ms( -3, -1, 0 ), 1, false } }, // unrack bicycle from car
        },
        // rack test probing for #60453 and #52079
        // racking vehicles with same name on ( potentially ) same rack should expect failures
        {
            { vehicle_prototype_car, vehicle_prototype_wheelchair, vehicle_prototype_wheelchair },
            { tripoint_bub_ms::zero,         tripoint_bub_ms( -4, 0, 0 ),         tripoint_bub_ms( -4, 1, 0 )         },
            { { -3, -1 }, { -3, 0}, { -3, 1}, { -3, 2}},
            { 0_degrees,             0_degrees,                    0_degrees                    },

            // rack both wheelchairs to car, second rack activation should fail with debugmsg
            { { 0, tripoint_bub_ms( -3, 0, 0 ), 1, false }, { 0, tripoint_bub_ms( -3, -1, 0 ), 2, true } },
            // unrack both wheelchairs from car, second rack activation should fail
            { { 0, tripoint_bub_ms( -3, 0, 0 ), 1, false }, { 0, tripoint_bub_ms( -3, -1, 0 ), 2, true } },
        },
    };

    // shift positions to fit map
    for( rack_preset &preset : racking_presets ) {
        const tripoint_rel_ms offset = { 10, 10, 0 };
        for( tripoint_bub_ms &pos : preset.positions ) {
            pos += offset;
        }
        for( rack_activation &rack_act : preset.rack_orders ) {
            rack_act.rack_pos += offset;
        }
        for( rack_activation &rack_act : preset.unrack_orders ) {
            rack_act.rack_pos += offset;
        }
    }

    for( const rack_preset &preset : racking_presets ) {
        rack_check( preset );
    }

    clear_vehicles( &get_map() );
}

TEST_CASE( "live_engine_configuration_requires_the_original_vehicle_and_controls",
           "[vehicle][realtime_vehicle][activities]" )
{
    clear_map();
    clear_avatar();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    map &here = get_map();
    avatar &you = get_avatar();
    on_out_of_scope cleanup( [&] {
        you.activity = player_activity();
        if( you.in_vehicle ) {
            here.unboard_passenger( you, you.pos_bub( here ) );
        }
        you.controlling_vehicle = false;
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    vehicle *car = here.add_vehicle( vehicle_prototype_car, tripoint_bub_ms( 60, 60, 0 ),
                                     0_degrees, 100, 0 );
    REQUIRE( car );
    car->is_locked = false;
    car->engine_on = false;
    car->realtime_entity_id = 801;
    const auto controls = car->get_avail_parts( "CONTROLS" );
    REQUIRE( controls.begin() != controls.end() );
    const int panel = ( *controls.begin() ).part_index();
    const auto at = car->bub_part_pos( here, panel );
    you.setpos( here, at + tripoint_rel_ms::west );
    REQUIRE_FALSE( car->engines.empty() );
    const int motor = car->engines.front();
    std::vector<realtime::engine_setting> settings;
    for( int p : car->engines ) {
        REQUIRE( realtime::ensure_part_identity( *car, p ) );
        auto &engine = car->part( p );
        engine.enabled = false;
        settings.push_back( { engine.realtime_part_id, engine.fuel_current(), p == motor } );
    }
    const auto apply = [&] {
        return realtime::apply_engine_settings( you, here, *car, panel, settings );
    };

    SECTION( "classic worlds never enter the live configuration path" ) {
        tracker.set_continuous_projection( false );
        CHECK_FALSE( apply() );
        CHECK_FALSE( car->part( motor ).enabled );
        CHECK_FALSE( you.activity );
        return;
    }
    SECTION( "rejected edits leave all switches untouched" ) {
        ++settings.back().part;
        CHECK_FALSE( apply() );
        --settings.back().part;
        settings.front().fuel = itype_id( "rock" );
        CHECK_FALSE( apply() );
        CHECK_FALSE( car->part( motor ).enabled );
        CHECK_FALSE( you.activity );
        return;
    }
    SECTION( "switching the last running engine off needs no new ignition" ) {
        car->part( motor ).enabled = true;
        car->engine_on = true;
        settings.front().enabled = false;
        REQUIRE( apply() );
        CHECK_FALSE( car->engine_on );
        CHECK_FALSE( car->part( motor ).enabled );
        CHECK_FALSE( you.activity );
        return;
    }
    SECTION( "driver ignition follows a seat but not a replacement seat" ) {
        here.board_vehicle( at, &you );
        REQUIRE( you.in_vehicle );
        car->start_engines( here, &you, true );
        REQUIRE( realtime::pending_engine_start( you, here, you.activity ) == car );
        const int seat = realtime::passenger_seat( *car, you );
        REQUIRE( seat >= 0 );
        ++car->part( seat ).realtime_part_id;
        CHECK_FALSE( realtime::pending_engine_start( you, here, you.activity ) );
        return;
    }
    SECTION( "a panel edit selects an engine and schedules native ignition" ) {
        REQUIRE( apply() );
        REQUIRE( you.activity.id() == activity_id( "ACT_START_ENGINES" ) );
        CHECK_FALSE( car->engine_on );
        CHECK( car->part( motor ).enabled );
        REQUIRE( realtime::pending_engine_start( you, here, you.activity ) == car );
        std::ostringstream data;
        JsonOut out( data );
        you.activity.serialize( out );
        player_activity loaded;
        loaded.deserialize( json_loader::from_string( data.str() ).get_object() );
        REQUIRE( realtime::pending_engine_start( you, here, loaded ) == car );
        SECTION( "replaced panel" ) {
            ++car->part( panel ).realtime_part_id;
        }
        SECTION( "replaced engine" ) {
            ++car->part( motor ).realtime_part_id;
        }
        SECTION( "selection changed" ) {
            car->part( motor ).enabled = false;
        }
        SECTION( "lost reach" ) {
            you.setpos( here, at + 4 * tripoint_rel_ms::west );
        }
        SECTION( "changed chassis" ) {
            ++car->realtime_entity_id;
        }
        SECTION( "ambiguous chassis identifiers cannot start either vehicle" ) {
            auto *other = here.add_vehicle( vehicle_prototype_car, tripoint_bub_ms( 80, 60, 0 ),
                                            0_degrees, 100, 0 );
            REQUIRE( other );
            other->realtime_entity_id = car->realtime_entity_id;
        }
        SECTION( "a pre-binding activity cannot fall back to relative lookup" ) {
            loaded.str_values.clear();
        }
        CHECK_FALSE( realtime::pending_engine_start( you, here, loaded ) );
        activity_handlers::start_engines_finish( &loaded, &you );
        CHECK_FALSE( loaded );
        CHECK_FALSE( car->engine_on );
    }
}

TEST_CASE( "realtime_autopilot_uses_continuous_ground_motion", "[vehicle][realtime_vehicle]" )
{
    using namespace std::chrono_literals;
    clear_map();
    clear_avatar();
    auto &tracker = get_creature_tracker();
    const bool previous = tracker.continuous_projection();
    tracker.set_continuous_projection( true );
    map &here = get_map();
    avatar &you = get_avatar();
    on_out_of_scope cleanup( [&] {
        you.activity = player_activity();
        if( you.in_vehicle ) {
            here.unboard_passenger( you, you.pos_bub( here ) );
        }
        you.controlling_vehicle = false;
        clear_vehicles();
        tracker.set_continuous_projection( previous );
    } );
    const tripoint_bub_ms origin( 60, 60, 0 );
    const auto far = origin + tripoint_rel_ms::east * 20;
    you.setpos( here, far );
    vehicle *car = here.add_vehicle( vehicle_prototype_car, origin, 0_degrees, 100, 0 );
    REQUIRE( car );
    vehicle_part pilot( vpart_programmable_autopilot, item( vpart_programmable_autopilot->base_item ) );
    const int index = car->install_part( here, point_rel_ms::zero, std::move( pilot ) );
    REQUIRE( index >= 0 );
    car->refresh();
    car->is_locked = false;
    car->engine_on = true;
    car->realtime_entity_id = 96;
    REQUIRE( realtime::ensure_part_identity( *car, index ) );
    const auto before = realtime::ground_vehicle_pose( *car );
    const auto tick = [&]( std::set<vehicle *> *visited = nullptr ) {
        realtime::step_coasting_vehicles( here, nullptr, 50ms, visited, &you );
    };

    SECTION( "one fractional step even when two regions see the car" ) {
        REQUIRE( realtime::program_autopilot( you, here, *car, false ) );
        std::set<vehicle *> visited;
        tick( &visited );
        REQUIRE( car->realtime_pose );
        const auto first = *car->realtime_pose;
        CHECK( first.x > before.x );
        CHECK( first.x < before.x + 1.0 );
        tick( &visited );
        CHECK( car->realtime_pose->x == first.x );
        CHECK( car->realtime_pose->speed == first.speed );
        tick();
        CHECK( car->realtime_pose->x > first.x );
    }
    SECTION( "wait while close and restart after the leader walks away" ) {
        you.setpos( here, origin + tripoint_rel_ms::east * 6 );
        REQUIRE( realtime::program_autopilot( you, here, *car, false ) );
        tick();
        CHECK( realtime::ground_vehicle_pose( *car ).x == before.x );
        REQUIRE( car->is_following );
        you.setpos( here, far );
        tick();
        CHECK( realtime::ground_vehicle_pose( *car ).x > before.x );
    }
    SECTION( "an engine start cannot transfer to a replacement controller or chassis" ) {
        car->engine_on = false;
        REQUIRE( realtime::program_autopilot( you, here, *car, false ) );
        REQUIRE( you.activity.id() == activity_id( "ACT_START_ENGINES" ) );
        REQUIRE_FALSE( car->autopilot_on );
        REQUIRE( realtime::pending_engine_start( you, here, you.activity ) == car );
        ++car->realtime_entity_id;
        CHECK_FALSE( realtime::pending_engine_start( you, here, you.activity ) );
        --car->realtime_entity_id;
        ++car->part( index ).realtime_part_id;
        activity_handlers::start_engines_finish( &you.activity, &you );
        CHECK_FALSE( car->engine_on );
        CHECK_FALSE( car->autopilot_on );
    }
    SECTION( "a patrol replaces follow and stops when its zone disappears" ) {
        auto &zones = zone_manager::get_manager();
        const zone_type_id type( "VEHICLE_PATROL" );
        const auto goal = here.get_abs( origin + tripoint_rel_ms::east * 15 );
        const std::string name = "realtime vehicle test patrol";
        zones.add( name, type, your_fac, false, true, goal, goal, nullptr, true );
        zones.cache_data();
        const auto remove_zone = [&] {
            for( auto entry : zones.get_zones() ) {
                if( entry.get().get_name() == name ) {
                    zones.remove( entry.get() );
                    zones.cache_data();
                    break;
                }
            }
        };
        on_out_of_scope clear_zone( remove_zone );
        REQUIRE( realtime::program_autopilot( you, here, *car, false ) );
        REQUIRE( realtime::program_autopilot( you, here, *car, true ) );
        CHECK_FALSE( car->is_following );
        tick();
        REQUIRE( car->get_autopilot_waypoint() == goal );
        CHECK( realtime::ground_vehicle_pose( *car ).x > before.x );
        remove_zone();
        tick();
        CHECK_FALSE( car->autopilot_on );
        CHECK( car->get_autopilot_waypoint() == tripoint_abs_ms::zero );
    }
    SECTION( "a powerless controller cannot drive a working engine" ) {
        REQUIRE( realtime::program_autopilot( you, here, *car, false ) );
        REQUIRE( car->part( index ).enabled );
        car->part( index ).enabled = false;
        tick();
        CHECK_FALSE( car->autopilot_on );
        CHECK( realtime::ground_vehicle_pose( *car ).x == before.x );
    }
    SECTION( "taking the wheel cancels the program" ) {
        REQUIRE( realtime::program_autopilot( you, here, *car, false ) );
        const auto controls = car->get_avail_parts( "CONTROLS" );
        REQUIRE( controls.begin() != controls.end() );
        const auto at = ( *controls.begin() ).pos_bub( here );
        here.board_vehicle( at, &you );
        REQUIRE( you.in_vehicle );
        REQUIRE( realtime::interact_with_vehicle_controls( you, here, here.get_abs( at ) ) );
        CHECK( you.controlling_vehicle );
        CHECK_FALSE( car->autopilot_on );
        CHECK_FALSE( car->part( index ).enabled );
    }
    SECTION( "classic worlds keep grid autopilot dispatch" ) {
        tracker.set_continuous_projection( false );
        CHECK_FALSE( realtime::program_autopilot( you, here, *car, false ) );
        car->autopilot_on = true;
        car->is_following = true;
        tick();
        CHECK( realtime::ground_vehicle_pose( *car ).x == before.x );
        CHECK( car->is_following );
    }
}

static int test_autopilot_moving( const vproto_id &veh_id, const vpart_id &extra_part )
{
    clear_avatar();
    clear_map();
    map &here = get_map();
    Character &player_character = get_player_character();
    // Move player somewhere safe
    REQUIRE_FALSE( player_character.in_vehicle );
    player_character.setpos( here, tripoint_bub_ms::zero );

    const tripoint_bub_ms map_starting_point( 60, 60, 0 );
    vehicle *veh_ptr = here.add_vehicle( veh_id, map_starting_point, -90_degrees, 100, 0, false );

    REQUIRE( veh_ptr != nullptr );

    vehicle &veh = *veh_ptr;
    if( !extra_part.is_null() ) {
        vehicle_part vp( extra_part, item( extra_part->base_item ) );
        const int part_index = veh.install_part( here, point_rel_ms::zero, std::move( vp ) );
        REQUIRE( part_index >= 0 );
    }

    veh.autopilot_on = true;
    veh.is_following = true;
    veh.is_patrolling = false;
    veh.engine_on = true;
    veh.refresh( );

    int turns_left = 10;
    int tiles_travelled = 0;
    const tripoint_bub_ms starting_point = veh.pos_bub( here );
    while( veh.engine_on && turns_left > 0 ) {
        turns_left--;
        here.vehmove();
        veh.idle( here, true );
        // How much it moved
        tiles_travelled += square_dist( starting_point, veh.pos_bub( here ) );
        // Bring it back to starting point to prevent it from leaving the map
        const tripoint_rel_ms displacement = starting_point - veh.pos_bub( here );
        here.displace_vehicle( veh, displacement );
    }
    return tiles_travelled;
}

TEST_CASE( "autopilot_tests", "[vehicle][autopilot]" )
{
    // spawns vehicle, installs the extra part if it's not null, activates follow and
    // checks if it moves, most of the test is a cutout from vehicle_efficiency_test.cpp
    CHECK( test_autopilot_moving( vehicle_prototype_car, vpart_id::NULL_ID() ) == 0 );
    CHECK( test_autopilot_moving( vehicle_prototype_car, vpart_programmable_autopilot ) == 9 );
}

TEST_CASE( "vehicle_enchantments", "[vehicle][enchantments]" )
{
    clear_avatar();
    clear_map();
    map &here = get_map();
    Character &player_character = get_player_character();
    // Move player somewhere safe
    REQUIRE_FALSE( player_character.in_vehicle );
    player_character.setpos( here, tripoint_bub_ms::zero );

    const tripoint_bub_ms map_starting_point( 60, 60, 0 );
    vehicle *veh_ptr = here.add_vehicle( vehicle_prototype_car, map_starting_point, -90_degrees, 100, 0,
                                         false );

    REQUIRE( veh_ptr != nullptr );
    int weight = veh_ptr->total_mass( here ).value();
    int fuel_usage = veh_ptr->fuel_usage().begin()->second.value();
    int turning_dif = veh_ptr->handling_difficulty( here );

    vehicle &veh = *veh_ptr;
    vehicle_part vp( vpart_test_enchant, item( vpart_test_enchant->base_item ) );
    const int part_index = veh.install_part( here, point_rel_ms::zero, std::move( vp ) );
    REQUIRE( part_index >= 0 );

    veh.refresh( );
    int ending_weight = veh_ptr->total_mass( here ).value();
    CHECK( int( weight * 0.9 ) == ending_weight );

    int ending_fuel_usage = veh_ptr->fuel_usage().begin()->second.value();
    CHECK( fuel_usage * 0.5 == ending_fuel_usage );

    int ending_turning_dif = veh_ptr->handling_difficulty( here );
    CHECK( turning_dif + 1 == ending_turning_dif );
}


TEST_CASE( "vehicle_effects", "[vehicle][effects]" )
{
    clear_avatar();
    clear_map();
    map &here = get_map();
    Character &player_character = get_player_character();
    // Move player somewhere safe
    REQUIRE_FALSE( player_character.in_vehicle );
    player_character.setpos( here, tripoint_bub_ms::zero );

    const tripoint_bub_ms map_starting_point( 60, 60, 0 );
    vehicle *veh_ptr = here.add_vehicle( vehicle_prototype_car, map_starting_point, -90_degrees, 100, 0,
                                         false );

    REQUIRE( veh_ptr != nullptr );
    REQUIRE( !veh_ptr->has_effect( effect_grabbed ) );

    veh_ptr->add_effect( effect_source::empty(), effect_grabbed, time_duration::from_seconds( 2 ),
                         false,
                         0 );

    REQUIRE( veh_ptr->has_effect( effect_grabbed ) );

    calendar::turn += 1_turns;
    veh_ptr->process_effects();

    REQUIRE( veh_ptr->has_effect( effect_grabbed ) );

    calendar::turn += 2_turns;
    veh_ptr->process_effects();
    veh_ptr->process_effects();

    REQUIRE( !veh_ptr->has_effect( effect_grabbed ) );
}
