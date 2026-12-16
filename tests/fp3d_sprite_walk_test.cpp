#if defined(TILES) && defined(ENABLE_FP3D)
#include "cata_catch.h"
#include "fp3d_sprite_walk.h"

TEST_CASE( "sprite walk animates confirmed adjacent character steps only", "[sprite_walk]" )
{
    using fp3d_sprite_walk::step_ms;
    fp3d_sprite_walk::tracker walk;
    const tripoint_abs_ms a( 10, 20, 0 );
    const tripoint_abs_ms b( 11, 20, 0 );
    const tripoint_abs_ms c( 11, 21, 0 );
    CHECK_FALSE( walk.update( 1, a, 100 ).active );
    CHECK_FALSE( walk.update( 2, a, 100 ).active );
    const auto start = walk.update( 1, b, 116 );
    CHECK( start.active );
    CHECK( start.x == -1.f );
    CHECK( start.y == 0.f );
    CHECK_FALSE( walk.update( 2, a, 116 ).active );
    const auto middle = walk.update( 1, b, 116 + step_ms / 2 );
    CHECK( middle.active );
    CHECK( middle.x == Approx( -.25 ) );
    CHECK( middle.stretch > 0.f );
    CHECK( middle.sway > 0.f );
    const auto anchored = middle.at_camera_anchor();
    CHECK( anchored.x == 0.f );
    CHECK( anchored.y == 0.f );
    CHECK( anchored.stretch == middle.stretch );
    CHECK( anchored.sway == middle.sway );
    CHECK( anchored.active );
    const auto next = walk.update( 1, c, 116 + step_ms / 2 );
    CHECK( next.x == Approx( middle.x ) );
    CHECK( next.y == -1.f );
    CHECK( walk.update( 1, c, 116 + step_ms ).sway < 0.f );
    CHECK_FALSE( walk.update( 1, c, 116 + step_ms * 2 ).active );
    CHECK_FALSE( walk.update( 1, tripoint_abs_ms( 70, 70, 0 ), 400 ).active );
    CHECK_FALSE( walk.update( 1, tripoint_abs_ms( 70, 70, 1 ), 412 ).active );
    CHECK_FALSE( walk.update( 1, tripoint_abs_ms( 71, 70, 1 ), 424, false ).active );
    CHECK_FALSE( walk.update( 1, tripoint_abs_ms( 72, 70, 1 ), 436 ).active );
    CHECK_FALSE( walk.update( 1, tripoint_abs_ms( 73, 70, 1 ), 1200 ).active );
    walk.reset();
    CHECK_FALSE( walk.update( 1, a, 1216 ).active );
}

TEST_CASE( "sprite walk keeps idle actors and skips newly visible actors", "[sprite_walk]" )
{
    fp3d_sprite_walk::tracker walk;
    const tripoint_abs_ms a( 10, 20, 0 );
    const tripoint_abs_ms b( 11, 20, 0 );
    walk.begin_frame();
    CHECK_FALSE( walk.update( 5, a, 100 ).active );
    CHECK_FALSE( walk.update( 6, a, 100 ).active );
    walk.begin_frame();
    CHECK( walk.update( 5, b, 2100 ).active );
    walk.begin_frame();
    CHECK_FALSE( walk.update( 6, b, 2116 ).active );
}
#endif
