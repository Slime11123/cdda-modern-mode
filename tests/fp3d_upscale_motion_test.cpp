#include "catch/catch.hpp"

#include "fp3d_upscale_history.h"

TEST_CASE( "FP3D temporal upscaler motion is unjittered and measured in pixels", "[fp3d][upscale]" )
{
    using namespace fp3d_upscale;
    constexpr unsigned width = 1280;
    constexpr unsigned height = 720;
    fp3d_gpu_camera_math::camera camera;
    camera.aspect = static_cast<float>( width ) / height;
    const auto current = fp3d_gpu_camera_math::clip_from_world( camera );
    REQUIRE( current );
    const std::array<float, 2> jitter{ .24f, -.37f };
    const auto raster = jittered( *current, jitter[0], jitter[1], width, height );
    const auto stationary = previous_from_current( raster, *current, {} );
    REQUIRE( stationary );
    const auto still = static_motion( *stationary, .75f, 500.5f, 240.5f, width, height, jitter );
    REQUIRE( still );
    CHECK( ( *still )[0] == Approx( 0.f ).margin( .002f ) );
    CHECK( ( *still )[1] == Approx( 0.f ).margin( .002f ) );

    // Moving the scene origin with the avatar must not move unrelated scenery.
    camera.eye_east = 1.f;
    const auto shifted_view = fp3d_gpu_camera_math::clip_from_world( camera );
    REQUIRE( shifted_view );
    const auto rebased = previous_from_current( raster, *shifted_view, { 1.f, 0.f, 0.f } );
    REQUIRE( rebased );
    const auto still_rebased = static_motion( *rebased, .75f, 500.5f, 240.5f, width, height, jitter );
    REQUIRE( still_rebased );
    CHECK( ( *still_rebased )[0] == Approx( 0.f ).margin( .002f ) );

    const auto camera_motion = previous_from_current( raster, *shifted_view, {} );
    REQUIRE( camera_motion );
    const auto moving = static_motion( *camera_motion, .75f, 500.5f, 240.5f, width, height, jitter );
    REQUIRE( moving );
    CHECK( ( *moving )[0] < 0.f );
    CHECK( ( *moving )[1] == Approx( 0.f ).margin( .002f ) );
    CHECK_FALSE( static_motion( *stationary, 1.f, 500.5f, 240.5f, width, height, jitter ) );
    CHECK_FALSE( previous_from_current( {}, *current, {} ) );
}

TEST_CASE( "FP3D temporal upscaler resets on resize, camera changes and dropped history",
           "[fp3d][upscale]" )
{
    using namespace fp3d_upscale;
    const dimensions display{ 1920, 1080 };
    const dimensions input = quality_resolution( display );
    CHECK( input.width == 1280 );
    CHECK( input.height == 720 );
    const auto matrix = fp3d_gpu_camera_math::clip_from_world( {} );
    REQUIRE( matrix );
    camera_frame frame{ *matrix, {}, input, display, 100, 3, method::fsr2 };
    history state;
    const auto first = state.prepare( frame );
    CHECK( first.reset );
    state.presented( frame, first );
    frame.tick_ms += 16;
    const auto second = state.prepare( frame );
    CHECK_FALSE( second.reset );
    CHECK( second.frame_ms == 16.f );
    CHECK( second.jitter != first.jitter );
    CHECK( state.prepare( frame ).jitter == second.jitter ); // Not advanced on a failed submission.
    frame.effect = method::fsr3;
    CHECK( state.prepare( frame ).reset );
    frame.effect = method::fsr2;
    frame.mode = 2;
    CHECK( state.prepare( frame ).reset );
    frame.mode = 3;
    frame.display.width -= 1;
    CHECK( state.prepare( frame ).reset );
    frame.display = display;
    frame.discontinuity = true;
    CHECK( state.prepare( frame ).reset );
    frame.discontinuity = false;
    frame.tick_ms += 200;
    CHECK( state.prepare( frame ).reset );
}
