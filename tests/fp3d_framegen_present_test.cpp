#include "catch/catch.hpp"

#include "fp3d_framegen_present.h"

TEST_CASE( "FP3D frame generation shows a midpoint before its actual frame only once",
           "[fp3d][framegen]" )
{
    using namespace fp3d_upscale;
    framegen_present_order ordered;
    CHECK_FALSE( ordered.begin( true, true ) );
    CHECK_FALSE( ordered.finish( true ) );
    ordered.publish( true );
    CHECK( ordered.begin( true, true ) );
    CHECK( ordered.finish( true ) );
    CHECK_FALSE( ordered.begin( true, true ) );
    CHECK_FALSE( ordered.finish( true ) );
    CHECK_FALSE( ordered.begin( true, true ) );
}

TEST_CASE( "FP3D frame generation drops late and disabled midpoint frames",
           "[fp3d][framegen]" )
{
    using namespace fp3d_upscale;
    framegen_present_order ordered;
    ordered.publish( true );
    CHECK_FALSE( ordered.begin( false, true ) );
    CHECK_FALSE( ordered.finish( true ) );
    CHECK_FALSE( ordered.begin( true, true ) );
    ordered.publish( true );
    CHECK_FALSE( ordered.begin( true, false ) );
    CHECK_FALSE( ordered.finish( true ) );
    CHECK_FALSE( ordered.begin( true, true ) );
    ordered.publish( true );
    CHECK( ordered.begin( true, true ) );
    CHECK_FALSE( ordered.finish( false ) );
    CHECK_FALSE( ordered.begin( true, true ) );
    CHECK( frame_feeds_generation( 16.67f, false ) );
    CHECK_FALSE( frame_feeds_generation( 16.67f, true ) );
    CHECK_FALSE( frame_feeds_generation( 28.f, false ) );
}
