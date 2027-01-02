#include "fp3d_camera.h"
#include "fp3d_camera_water.h"
#include "fp3d_gpu_camera_math.h"
#include "modern_2d_camera.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include "action.h"
#include "avatar.h"
#include "avatar_action.h"
#include "calendar.h"
#include "cata_catch.h"
#include "map.h"
#include "map_helpers.h"
#include "player_helpers.h"
#include "type_id.h"

TEST_CASE( "native_shadow_phase_is_stable_far_from_world_origin", "[native_shadow_phase]" )
{
    using namespace fp3d_gpu_camera_math;
    const auto clip = []( double x, float angle ) {
        return sun_shadow_clip_from_world( { .8f * std::cos( angle ), .6f, .8f * std::sin( angle ) },
                                           native_shadow_anchor( { x, 0., -900005. } ), 38.f, 2048 );
    };
    const auto a = clip( 1000010., .4f ).transform( 2, 0, 3 );
    const auto b = clip( 1000011., .4f ).transform( 1, 0, 3 );
    const auto c = clip( 1000010., .40007f ).transform( 2, 0, 3 );
    for( int i : { 0, 1 } ) {
        const float step = ( b[i] - a[i] ) * 1024;
        CHECK( std::abs( step - std::round( step ) ) < .001f );
        const float drift = ( c[i] - a[i] ) * 1024;
        CHECK( std::abs( drift - std::round( drift ) ) < .2f );
    }
}

TEST_CASE( "continuous_rider_tracks_each_sample_without_a_second_interpolation",
           "[fp3d][camera][realtime_native]" )
{
    fp3d_camera::rider_follower camera;
    fp3d_camera::rider_pose rider;
    const tripoint_abs_ms origin( 100000, -100000, 0 );
    rider.world_x = origin.x() + .45;
    rider.world_y = origin.y() - .25;
    rider.continuous = true;
    rider.vehicle_angle = 359.f;
    camera.confirm( rider, 100 );
    rider.world_x += .25;
    rider.vehicle_angle = 2.f;
    CHECK( camera.confirm( rider, 150 ) == Approx( 3.f ) );
    const auto next = origin + tripoint_rel_ms::east;
    CHECK( camera.relative_to( next, 150 ).x == Approx( -.30f ) );
    CHECK( camera.relative_to( next, 150 ).y == Approx( -.25f ) );
    rider.continuous = false;
    camera.confirm( rider, 200 );
    rider.world_x += 1;
    camera.confirm( rider, 250 );
    CHECK( camera.relative_to( next, 250 ).x == Approx( -.30f ) );
    CHECK( camera.relative_to( next, 340 ).x == Approx( .70f ) );
}

TEST_CASE( "third_person_avatar_stays_partly_visible_up_close", "[fp3d][camera][avatar_fade]" )
{
    using fp3d_camera::close_avatar_opacity;
    CHECK( close_avatar_opacity( 0.f ) == Approx( .16f ) );
    CHECK( close_avatar_opacity( .25f ) == Approx( .16f ) );
    CHECK( close_avatar_opacity( .35f ) > .16f );
    CHECK( close_avatar_opacity( .35f ) < close_avatar_opacity( .5f ) );
    CHECK( close_avatar_opacity( .5f ) < 1.f );
    CHECK( close_avatar_opacity( .58f ) == 1.f );
    CHECK( close_avatar_opacity( fp3d_camera::third_min_distance ) == 1.f );
    CHECK( close_avatar_opacity( 1.f ) == 1.f );
    CHECK( close_avatar_opacity( fp3d_camera::third_default_distance ) == Approx( 1.f ) );
}

TEST_CASE( "fp3d_player_volume_clip_preserves_camera_edges", "[fp3d][camera]" )
{
    using namespace fp3d_gpu_camera_math;
    const matrix4 orthographic{ { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
    CHECK( sphere_intersects_clip( orthographic, { 1.2f, 0.f, .5f }, .21f ) );
    CHECK_FALSE( sphere_intersects_clip( orthographic, { 1.2f, 0.f, .5f }, .1f ) );
    CHECK( sphere_intersects_clip( orthographic, { 1.2f, 0.f, .5f }, .1f, .11f ) );
    CHECK_FALSE( sphere_intersects_clip( orthographic, { 0.f, -1.3f, .5f }, .1f ) );
    CHECK( sphere_intersects_clip( orthographic, { 0.f, -1.3f, .5f }, .1f, 0.f, .21f ) );
    CHECK( sphere_intersects_clip( orthographic, { 0.f, 0.f, -.2f }, .21f ) );
    CHECK_FALSE( sphere_intersects_clip( orthographic, { 0.f, 0.f, -.2f }, .1f ) );
    CHECK_FALSE( sphere_intersects_clip( orthographic, { 0.f, 0.f, 1.2f }, .1f ) );
}

TEST_CASE( "fp3d_player_history_bounds_follow_visible_pose", "[fp3d][camera]" )
{
    using namespace fp3d_gpu_camera_math;
    // x and y are divided by the forward distance before converting to texture UV.
    const matrix4 perspective{ { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0 } };
    const std::array<float, 3> extent{ .1f, .2f, 0.f };
    const std::array<float, 2> padding{ .01f, .02f };
    const auto previous = screen_bounds( perspective, { -.5f, .4f, 1.f }, extent, padding );
    const auto current = screen_bounds( perspective, { .5f, .4f, 1.f }, extent, padding );
    CHECK( previous[0] == Approx( .19f ) );
    CHECK( previous[2] == Approx( .31f ) );
    CHECK( current[0] == Approx( .69f ) );
    CHECK( current[2] == Approx( .81f ) );
    CHECK( current[1] == Approx( .18f ) );
    CHECK( current[3] == Approx( .42f ) );
    const auto behind = screen_bounds( perspective, { 0.f, 0.f, -1.f }, extent, padding );
    CHECK( behind[0] > behind[2] );
}

TEST_CASE( "fp3d_third_person_boom_and_collision", "[fp3d][camera][third_person]" )
{
    using namespace fp3d_camera;
    CHECK( next_view_mode( view_mode::first_person ) == view_mode::overhead );
    CHECK( next_view_mode( view_mode::overhead ) == view_mode::third_person );
    CHECK( next_view_mode( view_mode::third_person ) == view_mode::first_person );
    CHECK( zoom_third_person_distance( third_default_distance, 100 ) == third_min_distance );
    CHECK( zoom_third_person_distance( third_default_distance, -100 ) == third_max_distance );
    const offset anchor{ 0.f, 0.f, eye_height };
    const auto back = third_person_pose( anchor, 0.f, 0.f, third_default_distance );
    CHECK( back.eye.x == Approx( .32f ) );
    CHECK( back.eye.y == Approx( third_default_distance ) );
    const auto east = third_person_pose( anchor, 90.f, 0.f, third_default_distance );
    CHECK( east.eye.x == Approx( -third_default_distance ) );
    const auto aim = third_person_aim_pose( back, anchor );
    CHECK( aim.eye.y == Approx( 0.f ).margin( .0001f ) );
    CHECK( aim.eye.x == Approx( .32f ) );
    const auto clipped = clip_camera_eye( anchor, back.eye, []( const offset &p ) { return p.y >= .8f; } );
    CHECK( clipped.y < .8f );
    CHECK( clipped.y > .79f );
    const auto free = clip_camera_eye( anchor, back.eye, []( const offset & ) { return false; } );
    CHECK( free.y == Approx( back.eye.y ) );
    const auto high = third_person_pose( anchor, 0.f, 60.f, third_default_distance );
    const auto roof = clip_camera_eye( anchor, high.eye, []( const offset &p ) { return p.height >= 2.f; } );
    CHECK( roof.height < 2.f );
    CHECK( roof.height > 1.99f );
}

TEST_CASE( "third_person_pulls_the_camera_behind_the_shoulder", "[third_shoulder_aim]" )
{
    using namespace fp3d_camera;
    const offset anchor{ 4.f, 6.f, 1.6f };
    const auto normal = third_person_pose( anchor, 0.f, 0.f, third_default_distance );
    const auto relaxed = third_person_shoulder_pose( anchor, 0.f, 0.f, third_default_distance, 0.f );
    const auto aiming = third_person_shoulder_pose( anchor, 0.f, 0.f, third_default_distance, 1.f );
    const auto halfway = third_person_shoulder_pose( anchor, 0.f, 0.f, third_default_distance, .5f );
    CHECK( relaxed.eye.x == normal.eye.x );
    CHECK( relaxed.eye.y == normal.eye.y );
    CHECK( relaxed.eye.height == normal.eye.height );
    CHECK( aiming.eye.x - anchor.x == Approx( .46f ) );
    CHECK( halfway.eye.x == Approx( ( relaxed.eye.x + aiming.eye.x ) * .5f ) );
    const auto reticle = third_person_aim_pose( aiming, anchor );
    CHECK( reticle.eye.x == Approx( aiming.eye.x ) );
    CHECK( reticle.eye.height == Approx( aiming.eye.height ) );
    const auto side_wall = clip_camera_eye( anchor, aiming.eye, [&]( const offset &eye ) {
        return eye.x > anchor.x + .35f;
    } );
    CHECK( side_wall.x <= anchor.x + .35f );
    CHECK( side_wall.x > anchor.x + .34f );
    CHECK( aiming.eye.y - anchor.y == Approx( .64f ) );
    CHECK( aiming.eye.height == Approx( anchor.height - .10f ) );
    CHECK( aiming.eye.y < halfway.eye.y );
    CHECK( halfway.eye.y < relaxed.eye.y );
    const auto rotated = third_person_shoulder_pose( anchor, 90.f, 0.f, third_default_distance, 1.f );
    CHECK( rotated.eye.x - anchor.x == Approx( -.64f ) );
    CHECK( rotated.eye.y - anchor.y == Approx( .46f ) );
    CHECK( rotated.yaw == 90.f );
    const auto clipped = clip_camera_eye( anchor, aiming.eye, [&]( const offset &eye ) {
        return eye.y > anchor.y + .4f;
    } );
    CHECK( clipped.y <= anchor.y + .4f );
    CHECK( clipped.y > anchor.y );
}

TEST_CASE( "fp3d_third_person_water_column_uses_the_rendered_surface_and_bed",
           "[fp3d][camera][third_person][third_camera_water]" )
{
    using namespace fp3d_camera;
    const auto lake = []( int storey ) { return storey == 0 ? water_cell::deep : water_cell::dry; };
    const auto puddle = []( int storey ) { return storey == 0 ? water_cell::shallow : water_cell::dry; };
    const auto ocean = []( int storey ) {
        return storey == 0 ? water_cell::deep : storey >= -3 && storey < 0 ?
               water_cell::volume : water_cell::dry;
    };
    const auto sample = []( float h, const auto &column ) {
        return sample_water_column( h, -.18f, .35f, .95f, column );
    };
    CHECK_FALSE( sample( .1f, lake ).submerged );
    CHECK( sample( -.14f, lake ).clear_recess );
    CHECK_FALSE( sample( -.14f, lake ).submerged );
    CHECK( sample( -.22f, lake ).submerged );
    CHECK( sample( -.43f, lake ).submerged );
    CHECK_FALSE( sample( -1.2f, lake ).clear_recess );
    CHECK_FALSE( sample( -.68f, puddle ).clear_recess );
    CHECK_FALSE( sample( -.14f, ocean ).submerged );
    CHECK( sample( -2.f * floor_height, ocean ).submerged );
    CHECK( sample( -2.8f * floor_height, ocean ).clear_recess );
    CHECK_FALSE( sample( -3.2f * floor_height, ocean ).clear_recess );

    // The water surface does not shorten the boom in either direction; its
    // collision volume still respects the bed and shore structures.
    const auto blocked = [&]( const offset &p ) {
        return p.x >= 1.f || ( p.height - .20f < 0.f &&
                              !sample( p.height - .20f, lake ).clear_recess );
    };
    const offset above{ 0.f, 0.f, .50f };
    const offset below{ 0.f, 2.f, -.60f };
    CHECK( clip_camera_eye( above, below, blocked ).height == Approx( below.height ) );
    CHECK( clip_camera_eye( below, above, blocked ).height == Approx( above.height ) );
    const auto bed = clip_camera_eye( above, { 0.f, 0.f, -2.f }, blocked );
    CHECK( bed.height == Approx( -.93f ).margin( .004f ) );
    const auto wall = clip_camera_eye( below, { 2.f, 2.f, -.60f }, blocked );
    CHECK( wall.x == Approx( 1.f ).margin( .004f ) );
}

TEST_CASE( "fp3d_view_transition_moves_both_ways_and_can_reverse", "[fp3d][camera]" )
{
    using namespace fp3d_camera;
    const pose first{ 170.f, -20.f, { 2.f, 3.f, 1.6f } };
    const pose above{ -170.f, 60.f, { 8.f, 12.f, 16.f } };
    view_transition transition;
    CHECK_FALSE( transition.active( 100 ) );
    transition.start( first, 100 );
    CHECK( transition.sample( above, 100 ).eye.height == Approx( first.eye.height ) );
    const auto middle = transition.sample( above, 400 );
    CHECK( middle.eye.x == Approx( 5.f ) );
    CHECK( middle.eye.y == Approx( 7.5f ) );
    CHECK( middle.eye.height == Approx( 8.8f ) );
    CHECK( middle.pitch == Approx( 20.f ) );
    CHECK( middle.yaw == Approx( 180.f ) );
    CHECK( transition.active( 699 ) );
    CHECK_FALSE( transition.active( 700 ) );
    CHECK( transition.sample( above, 700 ).eye.height == above.eye.height );
    // The source remains in world space when a native step rebases the scene.
    CHECK( transition.sample( above, 100, -1.f, 2.f ).eye.x == Approx( 1.f ) );
    CHECK( transition.sample( above, 100, -1.f, 2.f ).eye.y == Approx( 5.f ) );
    transition.start( middle, 400 );
    CHECK( transition.sample( first, 400 ).eye.height == middle.eye.height );
    CHECK( transition.sample( first, 700 ).eye.height < middle.eye.height );
    CHECK( transition.active( 999 ) );
    CHECK_FALSE( transition.active( 1000 ) );
    CHECK( transition.sample( first, 1000 ).eye.height == first.eye.height );
    transition.reset();
    CHECK_FALSE( transition.active( 400 ) );
}

TEST_CASE( "fp3d_overhead_zoom_smoothly_fades_upper_open_structures",
           "[fp3d][camera][open_structure]" )
{
    using namespace fp3d_camera;
    const auto opacity = []( float zoom ) {
        return open_structure_opacity( orbit_max_distance -
                                       zoom * ( orbit_max_distance - orbit_close_distance ) );
    };
    CHECK( opacity( 0 ) == 1.f );
    CHECK( opacity( .35f ) == Approx( 1.f ) );
    CHECK( opacity( .55f ) == Approx( .55f ) );
    CHECK( opacity( .75f ) == Approx( .1f ) );
    CHECK( opacity( 1.f ) == Approx( .1f ) );
    CHECK( 1.f - opacity( .36f ) < .002f );
    CHECK( opacity( .74f ) - .1f < .002f );
    for( int i = 1; i <= 100; ++i ) {
        CHECK( opacity( i / 100.f ) <= opacity( ( i - 1 ) / 100.f ) );
    }
}

TEST_CASE( "fp3d_overhead_close_zoom_keeps_character_in_frame", "[fp3d][camera][overhead]" )
{
    using namespace fp3d_camera;
    CHECK( zoom_orbit_distance( 18.f, 1.f ) == Approx( 16.5f ) );
    CHECK( zoom_orbit_distance( 6.f, 1.f ) == Approx( 5.5f ) );
    CHECK( zoom_orbit_distance( 5.5f, -1.f ) == Approx( 6.f ) );
    CHECK( zoom_orbit_distance( 6.5f, 1.f ) == Approx( 5.6666667f ) );
    CHECK( zoom_orbit_distance( orbit_max_distance, 40.f ) == orbit_min_distance );
    CHECK( zoom_orbit_distance( orbit_min_distance, -40.f ) == orbit_max_distance );
    CHECK( open_structure_opacity( orbit_min_distance ) == Approx( .1f ) );
    for( const float yaw : { 0.f, 90.f, 180.f, 270.f } ) {
        const auto close = orbit_pose( { yaw, 60.f, orbit_min_distance }, 0.f, 0.f );
        const frustum frame( close.yaw, close.pitch, 16.f / 9.f );
        const auto feet = project( close, 16.f / 9.f, 0.f, 0.f, 0.f );
        const auto head = project( close, 16.f / 9.f, 0.f, 1.8f, 0.f );
        const auto sprite_top = project( close, 16.f / 9.f, frame.up_x() * 1.8f,
                                         frame.up_y() * 1.8f, frame.up_z() * 1.8f );
        REQUIRE( feet );
        REQUIRE( head );
        REQUIRE( sprite_top );
        CHECK( ( *feet )[1] > -1.f );
        CHECK( ( *head )[1] < 1.f );
        CHECK( ( *sprite_top )[1] < 1.f );
        CHECK( ( *sprite_top )[1] - ( *feet )[1] > .75f );
        const auto floor = pointer_floor( close, 16.f / 9.f, ( *feet )[0], ( *feet )[1] );
        REQUIRE( floor );
        CHECK( ( *floor )[0] == Approx( 0.f ).margin( .0001f ) );
        CHECK( ( *floor )[1] == Approx( 0.f ).margin( .0001f ) );
    }
}

TEST_CASE( "right_camera_hold_and_drag_are_distinct_from_context_clicks",
           "[fp3d][camera][edge_pan]" )
{
    right_camera_drag drag;
    drag.begin( point( 30, 40 ), 1000 );
    drag.move( point( 34, 43 ) );
    CHECK_FALSE( drag.dragging( 1200 ) );
    CHECK( drag.release() );
    drag.begin( point( 30, 40 ), 2000 );
    drag.move( point( 55, 43 ) );
    CHECK_FALSE( drag.dragging( 2179 ) );
    CHECK( drag.dragging( 2180 ) );
    drag.move( point( 30, 40 ) );
    CHECK( drag.dragging( 2300 ) );
    CHECK_FALSE( drag.release() );
    CHECK_FALSE( drag.dragging( 2400 ) );
}

TEST_CASE( "realtime_right_drag_pans_then_returns_without_a_secondary_click", "[fp3d][camera][edge_pan]" )
{
    const point size( 1280, 720 );
    const point center = size / 2;
    right_camera_drag drag;
    modern_2d_camera pan;
    drag.begin( center, 1000 );
    CHECK( drag.holding() );
    CHECK_FALSE( drag.realtime_dragging() );
    CHECK( drag.release_at( center + point( 5, 0 ) ) );
    drag.begin( center, 1200 );
    CHECK_FALSE( drag.release_at( point( 1200, 360 ) ) );
    for( const point edge : { point( 8, 360 ), point( 1272, 360 ), point( 640, 8 ), point( 640, 712 ) } ) {
        drag.begin( center, 2000 );
        drag.move( edge );
        REQUIRE( drag.realtime_dragging() );
        CHECK_FALSE( drag.dragging( 2001 ) );
        for( int i = 0; i < 60; ++i ) {
            pan.update_drag( true, drag.realtime_dragging(), drag.position(), size, .016f );
        }
        const point offset = pan.pixels();
        CHECK( ( edge.x - center.x ) * offset.x + ( edge.y - center.y ) * offset.y > 0 );
        CHECK_FALSE( drag.release_at( edge ) );
        CHECK_FALSE( drag.holding() );
        pan.update_drag( true, drag.realtime_dragging(), edge, size, .016f );
        const auto returning = pan.pixels();
        CHECK( std::hypot( returning.x, returning.y ) < std::hypot( offset.x, offset.y ) );
        CHECK( std::hypot( returning.x, returning.y ) > .9 * std::hypot( offset.x, offset.y ) );
        for( int i = 0; i < 100; ++i ) {
            pan.update_drag( true, false, edge, size, .016f );
        }
        CHECK( pan.pixels() == point::zero );
    }
    drag.begin( center, 3000 );
    drag.cancel();
    CHECK_FALSE( drag.release_at( center ) );
}

TEST_CASE( "realtime_drag_follows_circles_inside_the_window_and_around_corners",
           "[fp3d][camera][edge_pan]" )
{
    for( const point size : { point( 1921, 1081 ), point( 2561, 721 ), point( 721, 1081 ) } ) {
        const point center = size / 2;
        const float reach = .45f * std::min( size.x, size.y );
        for( const float radius : { .5f, 1.1f } ) {
            // A continuous circle well inside the old edge band, then one
            // crossing all four diagonals at full reach without touching a corner.
            const float r = radius * std::min( center.x, center.y );
            modern_2d_camera pan;
            for( int frame = -120; frame <= 360; ++frame ) {
                const float angle = std::max( frame, 0 ) * 3.14159265f / 180;
                const point cursor = center + point( std::lround( r * std::cos( angle ) ),
                                                   std::lround( r * std::sin( angle ) ) );
                const auto prev = pan.offset();
                pan.update_drag( true, true, cursor, size, 1.f / 120 );
                if( frame < 15 ) {
                    continue;
                }
                const auto current = pan.offset();
                CAPTURE( size, frame, radius );
                const float distance = std::hypot( current[0], current[1] );
                CHECK( distance == Approx( reach * std::min( 1.f, radius ) ).epsilon( .025 ) );
                CHECK( prev[0] * current[1] - prev[1] * current[0] > 0 );
                CHECK( std::hypot( current[0] - prev[0], current[1] - prev[1] ) < reach * .025f );
            }
        }
    }
}

TEST_CASE( "realtime_drag_is_frame_rate_independent_and_holds_at_the_window_boundary",
           "[fp3d][camera][edge_pan]" )
{
    const point size( 1280, 720 );
    for( const point corner : { point( 0, 0 ), point( 1279, 0 ), point( 0, 719 ), point( 1279, 719 ) } ) {
        const point outside = corner + ( corner - size / 2 );
        modern_2d_camera reference;
        reference.update_drag( true, true, corner, size, .1f );
        for( const int fps : { 30, 60, 90, 120, 240 } ) {
            CAPTURE( fps, corner );
            modern_2d_camera pan;
            for( int frame = 0; frame < fps / 10; ++frame ) {
                pan.update_drag( true, true, outside, size, 1.f / fps );
            }
            for( int axis : { 0, 1 } ) {
                CHECK( pan.offset()[axis] == Approx( reference.offset()[axis] ).margin( .001 ) );
            }
            for( int i = 0; i < fps; ++i ) {
                pan.update_drag( true, true, i % 2 ? outside : corner, size, 1.f / fps );
            }
            CHECK( std::hypot( pan.offset()[0], pan.offset()[1] ) == Approx( 324 ).margin( .01 ) );
            CHECK( pan.update_drag( false, true, corner, size, 0 ) );
            CHECK_FALSE( pan.update_drag( true, false, corner, size, .016f ) );
            CHECK( pan.pixels() == point::zero );
        }
    }
}

TEST_CASE( "turn_based_pan_starts_in_the_outer_six_and_a_half_percent", "[fp3d][camera][edge_pan]" )
{
    for( const point size : { point( 1920, 1080 ), point( 1280, 720 ), point( 800, 1200 ) } ) {
        const int short_side = std::min( size.x, size.y );
        for( const point dir : { point::north, point::south, point::east, point::west } ) {
            CAPTURE( size, dir );
            const point edge = size / 2 + point( dir.x * ( size.x / 2 - 1 ), dir.y * ( size.y / 2 - 1 ) );
            modern_2d_camera camera;
            for( int frame = 0; frame < 60; ++frame ) {
                camera.update( true, edge - dir * ( short_side * 7 / 100 ), size, .016f );
            }
            CHECK( camera.pixels() == point::zero );
            for( int frame = 0; frame < 60; ++frame ) {
                camera.update( true, edge - dir * ( short_side * 55 / 1000 ), size, .016f );
            }
            CHECK( camera.pixels().x * dir.x + camera.pixels().y * dir.y > 0 );
        }
    }
}

TEST_CASE( "modern_2d_edge_camera_peeks_and_returns_without_grid_steps", "[fp3d][camera][edge_pan]" )
{
    modern_2d_camera camera;
    const point size( 1000, 800 );
    CHECK_FALSE( camera.update( true, size / 2, size, .016f ) );
    camera.update( true, point( 999, 400 ), size, .016f );
    const point first = camera.pixels();
    CHECK( first.x > 0 );
    CHECK( first.x < 100 );
    CHECK( first.y == 0 );
    for( int frame = 0; frame < 180; ++frame ) {
        camera.update( true, point( 999, 400 ), size, .016f );
    }
    CHECK( camera.pixels().x > first.x );
    CHECK( camera.pixels().x <= 450 );
    for( int frame = 0; frame < 180; ++frame ) {
        camera.update( true, size / 2, size, .016f );
    }
    CHECK( camera.pixels() == point::zero );

    camera.update( true, point::zero, size, .016f );
    CHECK( camera.pixels().x < 0 );
    CHECK( camera.pixels().y < 0 );
    // Mode/menu/focus changes and the widest zoom disable and clear the offset.
    CHECK( camera.update( false, point::zero, size, .016f ) );
    CHECK( camera.pixels() == point::zero );
    CHECK_FALSE( camera.update( false, point::zero, size, .016f ) );
    CHECK_FALSE( camera.update( true, point( 1100, 400 ), size, .016f ) );
    CHECK_FALSE( camera.update( true, point::zero, point::zero, .016f ) );
}

TEST_CASE( "modern_2d_edge_camera_changes_direction_along_each_edge", "[fp3d][camera][edge_pan]" )
{
    const point size( 1000, 800 );
    modern_2d_camera camera;
    // Visit all sides/corners with the SAME camera, including direction reversals.
    for( const point mouse : { point( 999, 400 ), point( 0, 400 ), point( 500, 0 ),
                              point( 500, 799 ), point( 0, 0 ), point( 999, 799 ),
                              point( 999, 0 ), point( 0, 799 ),
                              // These diagonals used to lock to a single axis.
                              point( 999, 200 ), point( 999, 600 ), point( 0, 200 ), point( 0, 600 ),
                              point( 250, 0 ), point( 750, 0 ), point( 250, 799 ), point( 750, 799 ) } ) {
        CAPTURE( mouse );
        for( int frame = 0; frame < 180; ++frame ) {
            camera.update( true, mouse, size, .016f );
        }
        const point pan = camera.pixels();
        if( mouse.x == 500 ) {
            CHECK( pan.x == 0 );
        } else {
            CHECK( ( pan.x > 0 ) == ( mouse.x > 500 ) );
            CHECK( pan.x != 0 );
        }
        if( mouse.y == 400 ) {
            CHECK( pan.y == 0 );
        } else {
            CHECK( ( pan.y > 0 ) == ( mouse.y > 400 ) );
            CHECK( pan.y != 0 );
        }
        CHECK( std::abs( pan.x ) <= 450 );
        CHECK( std::abs( pan.y ) <= 360 );
    }
    for( int frame = 0; frame < 180; ++frame ) {
        camera.update( true, size / 2, size, .016f );
    }
    CHECK( camera.pixels() == point::zero );
}

TEST_CASE( "modern_2d_look_around_has_a_circular_limit_at_every_angle", "[fp3d][camera][edge_pan]" )
{
    for( const point size : { point( 1000, 800 ), point( 1600, 600 ), point( 600, 1000 ) } ) {
        const float half_width = ( size.x - 1 ) * .5f;
        const float half_height = ( size.y - 1 ) * .5f;
        const float reach = std::min( size.x, size.y ) * .45f;
        modern_2d_camera camera;
        for( int degrees = 0; degrees < 360; ++degrees ) {
            CAPTURE( size, degrees );
            const float angle = degrees * 3.14159265f / 180;
            const float vx = std::cos( angle );
            const float vy = std::sin( angle );
            // Follow each ray to the viewport boundary. The maximum pan stays circular.
            const float radius = 1.f / std::max( std::abs( vx ) / half_width, std::abs( vy ) / half_height );
            const point interior( std::lround( half_width + .85f * radius * vx ),
                                  std::lround( half_height + .85f * radius * vy ) );
            modern_2d_camera stationary;
            CHECK_FALSE( stationary.update( true, interior, size, .05f ) );
            const point mouse( std::lround( ( size.x - 1 ) * .5f + radius * vx ),
                               std::lround( ( size.y - 1 ) * .5f + radius * vy ) );
            for( int frame = 0; frame < 160; ++frame ) {
                camera.update( true, mouse, size, .016f );
            }
            const point pan = camera.pixels();
            CHECK( std::hypot( pan.x, pan.y ) == Approx( reach ).margin( 2 ) );
            CHECK( std::abs( pan.x * vy - pan.y * vx ) < 1.5f );
            CHECK( pan.x * vx + pan.y * vy > 0 );
        }
        for( int frame = 0; frame < 180; ++frame ) {
            camera.update( true, size / 2, size, .016f );
        }
        CHECK( camera.pixels() == point::zero );
    }
    // At 800 pixels high the outer 52 pixels are active, even along the long axis.
    modern_2d_camera near;
    modern_2d_camera far;
    const point size( 1000, 800 );
    CHECK_FALSE( near.update( true, point( 947, 400 ), size, .05f ) );
    for( int frame = 0; frame < 180; ++frame ) {
        near.update( true, point( 959, 400 ), size, .016f );
        far.update( true, point( 989, 400 ), size, .016f );
    }
    CHECK( near.pixels().x > 0 );
    CHECK( far.pixels().x > near.pixels().x );
}

TEST_CASE( "fp3d_camera_maps_eight_directions_to_native_actions", "[fp3d][input]" )
{
    for( int sector = 0; sector < 8; ++sector ) {
        const auto forward = fp3d_camera::movement( sector * 45, 1, 0 );
        CHECK( forward != tripoint_rel_ms::zero );
        CHECK( fp3d_camera::movement( sector * 45 + 360, 1, 0 ) == forward );
        CHECK( fp3d_camera::movement( sector * 45 - 360, 1, 0 ) == forward );
        CHECK( fp3d_camera::movement( sector * 45, -1, 0 ) == -forward );
        CHECK( fp3d_camera::movement( sector * 45, 0, 1 ) ==
               fp3d_camera::movement( sector * 45 + 90, 1, 0 ) );
        CHECK( fp3d_camera::movement( sector * 45, 0, -1 ) ==
               fp3d_camera::movement( sector * 45 - 90, 1, 0 ) );
        for( const iso_rotate rotation : {
                 iso_rotate::no, iso_rotate::yes
             } ) {
            const auto action = get_movement_action_from_delta( forward, rotation );
            CHECK( get_delta_from_movement_action( action, rotation ) == forward.xy() );
        }
    }
    CHECK( fp3d_camera::movement( 0, 1, 0 ) == tripoint_rel_ms::north );
    CHECK( fp3d_camera::movement( 90, 1, 0 ) == tripoint_rel_ms::east );
    CHECK( fp3d_camera::movement( 22, 1, 0 ) == tripoint_rel_ms::north );
    CHECK( fp3d_camera::movement( 23, 1, 0 ) == tripoint_rel_ms( 1, -1, 0 ) );
    CHECK( fp3d_camera::movement( 0, 0, 0 ) == tripoint_rel_ms::zero );
}

TEST_CASE( "fp3d_camera_wide_view_culling_follows_pitch_and_yaw", "[fp3d][camera]" )
{
    const fp3d_camera::frustum north( 0, 0, 1.05f );
    CHECK( fp3d_camera::horizontal_fov_degrees == 120 );
    CHECK( north.contains( 0, -1.6f, -50, .75f ) );
    CHECK( north.contains( 10, 0, -10, .01f ) );
    CHECK( north.contains( 15, 0, -10, .1f ) );
    CHECK_FALSE( north.contains( 20, 0, -10, .1f ) );
    CHECK_FALSE( north.contains( 30, 0, -10, .1f ) );
    CHECK_FALSE( north.contains( 0, 0, 10, .5f ) );
    CHECK( north.contains( 0, 0, -240, .5f ) );
    CHECK( north.contains( 0, 0, -960, .5f ) );
    CHECK_FALSE( north.contains( 0, 0, -1600, .5f ) );
    const fp3d_camera::frustum east( 90, 0, 1.05f );
    CHECK( east.contains( 50, 0, 0, .75f ) );
    CHECK_FALSE( east.contains( 0, 0, -50, .75f ) );
    const fp3d_camera::frustum diagonal( 45, 0, 1.05f );
    CHECK( diagonal.contains( 60, -1.6f, -60, 1.4f ) );
    // Billboard right must be perpendicular to the camera's forward axis.
    CHECK( diagonal.right_x() == Approx( diagonal.right_z() ) );
    const fp3d_camera::frustum down( 0, 80, 1.05f );
    CHECK( down.contains( 0, -1.6f, 0, .1f ) );
    const fp3d_camera::frustum square( 0, 0, 1 );
    const fp3d_camera::frustum wide( 0, 0, 16.0f / 9 );
    CHECK( square.contains( 0, 10, -10, .01f ) );
    CHECK_FALSE( wide.contains( 0, 10, -10, .01f ) );
}

TEST_CASE( "fp3d_page_culling_matches_each_cell_after_fast_camera_turns", "[fp3d][page_frustum]" )
{
    using group = fp3d_camera::frustum::cell_group;
    int fast_inside = 0;
    int outside = 0;
    int partial = 0;
    for( float yaw : { 0.f, 180.f, 45.f, 270.f, 359.9f, .1f } ) {
        for( float pitch : { -45.f, 0.f, 60.f, 89.f } ) {
            for( float aspect : { 1.f, 16.f / 9.f, 2.4f } ) {
                const fp3d_camera::frustum view( yaw, pitch, aspect, 64.f );
                const auto bounds = view.project_level( 3.5f );
                for( float y : { -18.f, -3.f, 0.f, 6.f, 20.f } ) {
                    for( int x = -72; x <= 72; x += 8 ) {
                        for( int z = -72; z <= 72; z += 8 ) {
                            const auto result = view.classify_cells( x, y, z, bounds, 3.5f, 8.f );
                            if( result == group::partial ) {
                                ++partial;
                                continue;
                            }
                            fast_inside += result == group::all_candidates;
                            outside += result == group::outside;
                            for( int i = 0; i < 64; ++i ) {
                                const float radius = i == 63 ? 8.f : 3.5f;
                                const bool accepted = view.contains( x + i % 8 - 3.5f, y,
                                                      z + i / 8 - 3.5f, radius );
                                if( accepted != ( result == group::all_candidates ) ) {
                                    CAPTURE( yaw, pitch, aspect, x, y, z, i );
                                    FAIL( "Page classification disagrees with the cell sphere" );
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    CHECK( outside > 0 );
    CHECK( partial > 0 );
    CHECK( fast_inside > 0 );
}

TEST_CASE( "fp3d_level_bounds_separate_storeys_and_keep_tall_cells", "[fp3d][page_frustum]" )
{
    using group = fp3d_camera::frustum::cell_group;
    const fp3d_camera::frustum view( 0.f, 0.f, 2.f, 64.f );
    const auto bounds = view.project_level( 3.5f );
    // The old enclosing sphere reaches the view but all ordinary cells miss.
    for( float height : { -18.f, 18.f } ) {
        CHECK( view.contains( 0.f, height, -10.f, 8.5f ) );
        CHECK( view.classify_cells( 0.f, height, -10.f, bounds, 3.5f, 3.5f ) == group::outside );
        CHECK( view.contains( 0.f, height, -13.5f, 8.f ) );
        CHECK( view.classify_cells( 0.f, height, -10.f, bounds, 3.5f, 8.f ) == group::partial );
    }
    // At the far plane the last row just touches the clip boundary.
    CHECK( view.classify_cells( 0.f, 0.f, -64.f, bounds, 3.5f, 3.5f ) == group::partial );
    CHECK( view.classify_cells( 0.f, 0.f, -63.9f, bounds, 3.5f, 3.5f ) == group::all_candidates );
}

TEST_CASE( "fp3d_shadow_culling_keeps_offscreen_casters_when_their_shadows_enter_view",
           "[fp3d][camera]" )
{
    const fp3d_camera::frustum north( 0.f, 0.f, 1.6f, 100.f );
    CHECK_FALSE( north.contains( 25.f, 2.f, -10.f, .5f ) );
    CHECK( north.intersects_shadow( 25.f, 2.f, -10.f, .5f, { 1.f, .25f, 0.f } ) );
    CHECK( north.intersects_shadow( 25.f, 2.f, -10.f, .5f, { 1.f, .25f, 0.f }, -1.f ) );
    CHECK_FALSE( north.intersects_shadow( 25.f, 2.f, -10.f, .5f, { 1.f, .25f, 0.f }, 1.5f ) );
    CHECK_FALSE( north.intersects_shadow( 25.f, -6.f, -10.f, .5f, { 1.f, 1.f, 0.f } ) );
    CHECK_FALSE( north.intersects_shadow( 25.f, 2.f, -10.f, .5f, { -1.f, .25f, 0.f } ) );
    CHECK( north.intersects_shadow( 0.f, 2.f, 5.f, .5f, { 0.f, .25f, 1.f } ) );
    CHECK_FALSE( north.intersects_shadow( 0.f, 2.f, -101.f, .5f, { 0.f, .25f, 1.f } ) );
    CHECK_FALSE( north.intersects_shadow( 0.f, 20.f, -10.f, .5f, { 0.f, 0.f, 0.f } ) );
}

TEST_CASE( "fp3d_overhead_camera_orbits_the_pivot_and_looks_down", "[fp3d][camera][overhead]" )
{
    // Azimuth 0 looks north, so the eye must stand south of, and above, the pivot.
    fp3d_camera::orbit view;
    view.azimuth = 0;
    view.distance = 18;
    const fp3d_camera::pose north = fp3d_camera::orbit_pose( view, 0, 0 );
    CHECK( north.yaw == 0 );
    CHECK( north.pitch == fp3d_camera::orbit_elevation_degrees );
    CHECK( north.eye.x == Approx( 0 ).margin( .001 ) );
    CHECK( north.eye.y == Approx( 18 * std::cos( 60.f * 3.14159265f / 180 ) ).margin( .01 ) );
    CHECK( north.eye.height ==
           Approx( fp3d_camera::orbit_pivot_height + 18 * std::sin( 60.f * 3.14159265f / 180 ) ).margin( .01 ) );
    CHECK( north.eye.height > fp3d_camera::eye_height );
    // The eye keeps exactly the requested distance from the pivot, at every
    // azimuth and zoom, so the player can never drift out of frame.
    for( const float azimuth : {
             0.f, 45.f, 90.f, 179.f, 270.f, 359.f, 720.f
         } ) {
        for( const float distance : {
                 1.5f, 6.f, 12.f, 18.f, 48.f, 2.f, 400.f
             } ) {
            CAPTURE( azimuth, distance );
            view.azimuth = azimuth;
            view.distance = distance;
            const fp3d_camera::pose pose = fp3d_camera::orbit_pose( view, 3.5f, -2.25f );
            const float clamped = std::clamp( distance, fp3d_camera::orbit_min_distance,
                                              fp3d_camera::orbit_max_distance );
            const float dx = pose.eye.x - 3.5f;
            const float dy = pose.eye.y - ( -2.25f );
            const float dz = pose.eye.height - fp3d_camera::orbit_focus_height( clamped );
            CHECK( std::sqrt( dx * dx + dy * dy + dz * dz ) == Approx( clamped ).margin( .01 ) );
            // Looking down means a negative height component in the shared
            // forward convention: ( cos(p)*sin(y), -cos(p)*cos(y), -sin(p) ).
            CHECK( dz > 0 );
            CHECK( pose.pitch > 0 );
            CHECK( std::remainder( pose.yaw, 360.f ) == Approx( std::remainder( azimuth, 360.f ) ) );
        }
    }
    // Turning the azimuth moves the eye around the pivot in the horizontal plane
    // and never changes its height.
    view.distance = 18;
    view.azimuth = 90;
    const fp3d_camera::pose east = fp3d_camera::orbit_pose( view, 0, 0 );
    CHECK( east.eye.x == Approx( -18 * std::cos( 60.f * 3.14159265f / 180 ) ).margin( .01 ) );
    CHECK( east.eye.y == Approx( 0 ).margin( .01 ) );
    CHECK( east.eye.height == Approx( north.eye.height ).margin( .01 ) );
    // A fixed downward angle: the first version never lets the player rotate it.
    view.elevation = 2;
    CHECK( fp3d_camera::orbit_pose( view, 0, 0 ).pitch >= 5 );
    view.elevation = 120;
    CHECK( fp3d_camera::orbit_pose( view, 0, 0 ).pitch <= 89 );
}

TEST_CASE( "fp3d_overhead_continuous_follow_preserves_position_and_velocity", "[fp3d][camera]" )
{
    fp3d_camera::follower camera;
    const tripoint_abs_ms start( 1000000, -1000000, 0 );
    camera.confirm( start, 0, false, true );
    const auto east = start + tripoint_rel_ms::east;
    camera.confirm( east, 150, true, true );
    const float before = camera.relative_to( start, 299 ).x;
    const float at = camera.relative_to( start, 300 ).x;
    CHECK( at > before );
    CHECK( at < 1.f );
    const auto second = east + tripoint_rel_ms::east;
    camera.confirm( second, 300, true, true );
    CHECK( camera.relative_to( start, 300 ).x == Approx( at ) );
    const float next = camera.relative_to( start, 301 ).x;
    CHECK( next > at );
    CHECK( next - at == Approx( at - before ).margin( .0005 ) );
    camera.confirm( second, 350, true, true );
    CHECK( camera.relative_to( second, 1200 ).x == 0.f );
    camera.confirm( east, 1250, true, true );
    CHECK( camera.relative_to( east, 1250 ).x == Approx( 1.f ) );
    CHECK( camera.relative_to( east, 2000 ).x == 0.f );
    camera.confirm( start, 2010, false, true );
    CHECK( camera.relative_to( start, 2010 ).x == 0.f );
}

TEST_CASE( "fp3d_all_views_share_continuous_confirmed_motion", "[fp3d][camera]" )
{
    using namespace fp3d_camera;
    follower motion;
    const tripoint_abs_ms start( 1000000, -1000000, 0 );
    motion.confirm( start, 100, false, true );
    const auto step = start + tripoint_rel_ms::east;
    motion.confirm( step, 220, true, true );
    const auto second = step + tripoint_rel_ms::east;
    const auto before = motion.relative_to( step, 340 );
    motion.confirm( second, 340, true, true );
    const auto after = motion.relative_to( second, 340 );
    CHECK( before.x == Approx( after.x + 1.f ) );
    orbit overhead;
    float last = after.x;
    for( unsigned tick = 341; tick <= 460; ++tick ) {
        const auto anchor = motion.relative_to( second, tick );
        const pose first{ 37.f, 12.f, anchor };
        const auto third = third_person_pose( anchor, 37.f, 12.f, third_default_distance );
        const auto top = orbit_pose( overhead, anchor.x, anchor.y );
        const auto third_base = third_person_pose( {}, 37.f, 12.f, third_default_distance );
        const auto top_base = orbit_pose( overhead, 0.f, 0.f );
        CHECK( first.eye.x >= last );
        CHECK( third.eye.x - third_base.eye.x == Approx( first.eye.x ).margin( .00001 ) );
        CHECK( top.eye.x - top_base.eye.x == Approx( first.eye.x ).margin( .00001 ) );
        last = first.eye.x;
    }
    // A repeated snapshot (including a failed step) leaves the trajectory intact.
    const auto current = motion.relative_to( second, 460 );
    motion.confirm( second, 460, true, true );
    CHECK( motion.relative_to( second, 460 ).x == current.x );
    CHECK( motion.relative_to( second, 1500 ).x == 0.f );
    // Doorway collision keeps the maximum safe fraction of the anchor offset.
    const offset centre{ 0.f, 0.f, eye_height };
    const offset visual{ -.8f, 0.f, eye_height };
    const auto clipped = clip_camera_eye( centre, visual,
    []( const offset &p ) { return p.x <= -.25f; } );
    CHECK( clipped.x > -.25f );
    CHECK( clipped.x < -.24f );
    CHECK( clipped.height == centre.height );
    const auto upstairs = second + tripoint_rel_ms::above;
    motion.confirm( upstairs, 1510, true, true );
    CHECK( motion.relative_to( upstairs, 1510 ).x == 0.f );
}

TEST_CASE( "fp3d_camera_follows_only_confirmed_positions", "[fp3d][camera]" )
{
    fp3d_camera::follower camera;
    const tripoint_abs_ms start( 1000000, -1000000, 0 );
    camera.confirm( start, 100 );
    CHECK( camera.relative_to( start, 100 ).x == 0 );
    CHECK( camera.relative_to( start, 100 ).y == 0 );
    const auto north = start + tripoint_rel_ms::north;
    camera.confirm( north, 200, true );
    CHECK( camera.relative_to( north, 200 ).y == Approx( 1 ) );
    CHECK( camera.relative_to( north, 250 ).y == Approx( .5 ) );
    // Refreshing the same confirmed position must not restart the animation.
    camera.confirm( north, 250 );
    CHECK( camera.relative_to( north, 300 ).y == 0 );
    // A one-cell forced displacement must snap too.
    const auto forced = north + tripoint_rel_ms::east;
    camera.confirm( forced, 305 );
    CHECK( camera.relative_to( forced, 305 ).x == 0 );
    CHECK( camera.relative_to( forced, 305 ).y == 0 );
    const auto teleported = north + tripoint_rel_ms( 6, 5, 0 );
    camera.confirm( teleported, 310 );
    CHECK( camera.relative_to( teleported, 310 ).x == 0 );
    CHECK( camera.relative_to( teleported, 310 ).y == 0 );
    const auto downstairs = teleported + tripoint_rel_ms( 0, 0, -1 );
    camera.confirm( downstairs, 320 );
    CHECK( camera.relative_to( downstairs, 320 ).x == 0 );
    CHECK( camera.relative_to( downstairs, 320 ).y == 0 );
    camera.reset();
    camera.confirm( start, 330 );
    CHECK( camera.relative_to( start, 330 ).x == 0 );
}

TEST_CASE( "fp3d_camera_does_not_advance_blocked_avatar_or_game_time", "[fp3d][camera]" )
{
    clear_avatar();
    clear_map();
    avatar &you = get_avatar();
    map &here = get_map();
    you.setpos( here, tripoint_bub_ms( 65, 65, 0 ) );
    const auto start = you.pos_abs();
    REQUIRE( here.ter_set( you.pos_bub( here ) + tripoint_rel_ms::north,
                           ter_str_id( "t_wall" ) ) );
    you.set_moves( 1000 );
    avatar_action::move( you, here, fp3d_camera::movement( 0, 1, 0 ) );
    CHECK( you.pos_abs() == start );
    const int moves = you.get_moves();
    const int stamina = you.get_stamina();
    const auto turn = calendar::turn;
    fp3d_camera::follower camera;
    camera.confirm( you.pos_abs(), 0 );
    for( unsigned frame = 1; frame <= 120; ++frame ) {
        camera.confirm( you.pos_abs(), frame * 16 );
        const auto offset = camera.relative_to( you.pos_abs(), frame * 16 );
        CHECK( offset.x == 0 );
        CHECK( offset.y == 0 );
    }
    CHECK( you.pos_abs() == start );
    CHECK( you.get_moves() == moves );
    CHECK( you.get_stamina() == stamina );
    CHECK( calendar::turn == turn );
    avatar_action::move( you, here, fp3d_camera::movement( 90, 1, 0 ) );
    CHECK( you.pos_abs() == start + tripoint_rel_ms::east );
    CHECK( you.get_moves() < moves );
}
TEST_CASE( "fp3d_overhead_billboard_axes_preserve_projected_size", "[fp3d][overhead][camera]" )
{
    constexpr float radians = 3.14159265358979323846f / 180;
    for( float yaw : { 0.f, 45.f, 90.f, 180.f, 270.f } ) {
        for( float pitch : { 0.f, 60.f, 89.f } ) {
            CAPTURE( yaw, pitch );
            const fp3d_camera::frustum view( yaw, pitch, 1 );
            const float sy = std::sin( yaw * radians );
            const float cy = std::cos( yaw * radians );
            const float sp = std::sin( pitch * radians );
            const float cp = std::cos( pitch * radians );
            // A full sprite-height step must project entirely onto screen up,
            // with no sideways drift or depth change, even near top-down.
            const float forward = sy * view.up_x() - cy * view.up_z();
            CHECK( cp * view.up_y() + sp * forward == Approx( 1 ).margin( .00001 ) );
            CHECK( cp * forward - sp * view.up_y() == Approx( 0 ).margin( .00001 ) );
            CHECK( view.right_x() * view.up_x() + view.right_z() * view.up_z() ==
                   Approx( 0 ).margin( .00001 ) );
        }
    }
}

TEST_CASE( "fp3d_held_swing_uses_only_presentation_time", "[fp3d][combat][camera]" )
{
    fp3d_camera::swing swing;
    CHECK( swing.amount( 0 ) == 0 );
    swing.start( 1000 );
    CHECK( swing.amount( 1000 ) == 0 );
    CHECK( swing.amount( 1045 ) == Approx( .5f ) );
    CHECK( swing.amount( 1090 ) == Approx( 1 ) );
    CHECK( swing.amount( 1195 ) == Approx( .5f ) );
    CHECK( swing.amount( 1300 ) == 0 );
    CHECK( swing.amount( 60000 ) == 0 );
    swing.start( 2000 );
    CHECK( swing.amount( 2090 ) == Approx( 1 ) );
    swing.reset();
    CHECK( swing.amount( 2090 ) == 0 );
    // Unsigned SDL ticks wrap without extending or breaking a strike.
    swing.start( 0xffffffd0U );
    CHECK( swing.amount( 42 ) == Approx( 1 ) );
    CHECK( swing.amount( 252 ) == 0 );
}
TEST_CASE( "first-person eye keeps its near-plane corners clear of adjacent walls",
           "[fp3d][wall_camera_clearance]" )
{
    const fp3d_camera::offset anchor{ 0.f, 0.f, 1.6f };
    const fp3d_camera::offset desired{ .28f, .10f, 1.6f };
    const auto east = []( int x, int ) { return x == 1; };
    const auto free = []( int, int ) { return false; };
    const auto clear = fp3d_camera::keep_first_person_wall_clearance( anchor, desired, east );
    CHECK( clear.x <= .041f );
    CHECK( clear.x >= .037f );
    CHECK( clear.height == Approx( desired.height ) );
    CHECK( fp3d_camera::keep_first_person_wall_clearance( anchor, desired, free ).x == desired.x );
    const auto parallel = fp3d_camera::keep_first_person_wall_clearance( anchor, { 0.f, .4f, 1.6f },
                          east );
    CHECK( parallel.y == Approx( .4f ) );
    const auto diagonal_wall = []( int x, int y ) { return x == 1 && y == 1; };
    const auto corner = fp3d_camera::keep_first_person_wall_clearance( anchor, { .32f, .32f, 1.6f },
                        diagonal_wall );
    CHECK( corner.x == Approx( corner.y ) );
    CHECK( corner.x < .18f );
}

#endif

TEST_CASE( "fp3d_pointer_floor_tracks_orbit_projection_and_storey_planes", "[fp3d][camera][cutaway]" )
{
    for( const float yaw : { 0.f, 90.f, 180.f, 270.f } ) {
        for( const float distance : { 6.f, 18.f, 48.f } ) {
            for( const float aspect : { .8f, 1.7777778f } ) {
                const auto base = fp3d_camera::orbit_pose( { yaw, 60.f, distance }, 3.25f, -2.5f );
                for( const float height : { 0.f, 2.2f, 8.8f } ) {
                    auto pose = base;
                    pose.eye.height += height;
                    const auto screen = fp3d_camera::project( pose, aspect, 4.f, height, -1.f );
                    REQUIRE( screen );
                    const auto floor = fp3d_camera::pointer_floor( pose, aspect,
                                       ( *screen )[0], ( *screen )[1], height );
                    REQUIRE( floor );
                    CHECK( ( *floor )[0] == Approx( 4.f ).margin( .0001f ) );
                    CHECK( ( *floor )[1] == Approx( -1.f ).margin( .0001f ) );
                }
            }
        }
    }
    CHECK_FALSE( fp3d_camera::pointer_floor( { 0, 0, { 0, 0, 2 } }, 1, 0, 0 ) );
    CHECK_FALSE( fp3d_camera::pointer_floor( { 0, 60, { 0, 0, 2 } }, 0, 0, 0 ) );
}
