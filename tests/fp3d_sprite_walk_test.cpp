#if defined(TILES) && defined(ENABLE_FP3D)
#include "cata_catch.h"
#include "fp3d_fast.h"
#include "fp3d_peer_scene.h"
#include "fp3d_peer_view.h"
#include "fp3d_realtime_2d_pose.h"
#include "fp3d_snapshot.h"
#include "fp3d_sprite_walk.h"

TEST_CASE( "mixed player packets animate only the player who moved", "[sprite_walk][mp_hybrid]" )
{
    using namespace fp3d_multiplayer;
    using namespace fp3d_net;
    const int mover = GENERATE( 0, 1, 2 ); // Viewer, host, other guest.
    peer_view view;
    fp3d_sprite_walk::tracker billboards;
    fp3d_snapshot::scene_snapshot scene;
    const auto start = std::chrono::steady_clock::now();
    for( int i = 0; i < 9; ++i ) {
        const uint64_t tick = 1 + i;
        // One walker causes the host to send the whole visible party. Reliable
        // and fast positions describe the same stationary feet at different precision.
        motion_batch batch;
        std::string json = R"({"tick":)" + std::to_string( tick ) + R"(,"version":1,"players":[)";
        for( int j = 0; j < 3; ++j ) {
            motion &row = batch.rows.emplace_back();
            row.id = 3 - j;
            row.x = 10.12548 + j * 2 + ( j == mover ? i * .06 : 0. );
            row.y = -1.87548;
            if( j ) {
                json += ",";
            }
            json += R"({"id":)" + std::to_string( row.id ) + R"(,"x":)" + std::to_string( row.x ) +
                    R"(,"y":-1.87548,"z":0,"name":"QA","left":false,"base":"player_male","male":true,"outfit":[]})";
            view.terrain.cells[{ 10 + j * 2, -2 }].first = "t_floor";
        }
        if( i % 2 == 0 ) {
            REQUIRE( view.apply_poses( json + "]}" ) );
        } else {
            view.apply_fast( { fast_kind::players, tick, encode_motion( fast_kind::players, batch ) }, 0 );
            REQUIRE( view.spatial_tick == tick );
        }
        REQUIRE( view.players.size() == 3 );
        for( int frame = 0; frame < 3; ++frame ) {
            const int ms = i * 48 + frame * 16;
            auto display = view.players;
            view.preview.project( display.front(), start + std::chrono::milliseconds( ms ), 0., 0 );
            for( size_t k = 1; k < display.size() && k < view.previous.size(); ++k ) {
                const auto &old = view.previous[k];
                auto &p = display[k];
                const auto point = fp3d_realtime_2d_pose::blend( { old.x, old.y, old.z },
                                   { p.x, p.y, p.z }, ( frame + 1 ) / 3. );
                p.x = point.x;
                p.y = point.y;
            }
            if( !ms ) {
                scene = capture_peer_scene( view, display, true );
            } else {
                update_peer_offsets( scene, view, display );
            }
            REQUIRE( scene.sprites.size() == 3 );
            view.steps.begin_frame();
            billboards.begin_frame();
            for( int j = 0; j < 3; ++j ) {
                CAPTURE( mover, i, frame, j );
                const auto &p = display[j];
                const auto &s = scene.sprites[j];
                REQUIRE( s.creature_entity_id == p.id );
                REQUIRE( s.realtime_offset );
                const auto &offset = *s.realtime_offset;
                const auto flat = view.steps.realtime( p.id, p.x, p.y, p.z, ms, peer_pose::walking_gait( p.flags ) );
                const auto world = billboards.realtime( s.creature_entity_id, s.position.x() + double( offset[0] ),
                                   s.position.y() + double( offset[1] ), s.position.z(), ms, s.walk_gait );
                const bool moving = i > 0 && j == mover;
                REQUIRE( flat.active == moving );
                REQUIRE( world.active == moving );
                if( !moving ) {
                    CHECK( flat.lift == 0.f );
                    CHECK( world.tilt == 0.f );
                }
            }
        }
    }
}

TEST_CASE( "sprite walk accumulates small advances and ignores repeated rounding at rest", "[sprite_walk]" )
{
    using namespace fp3d_sprite_walk;
    tracker walk;
    for( int i = 0; i < 40; ++i ) {
        const double jitter = i % 2 ? .000489 : 0.;
        walk.begin_frame();
        CHECK_FALSE( walk.realtime( 1, 4. + jitter, -3. - jitter, 0, i * 16, gait::run ).active );
        const auto slow = walk.realtime( 2, 9. + i * .0003, 0, 0, i * 16 );
        CHECK( slow.active == ( i >= 2 ) );
    }
}

TEST_CASE( "sprite walk animates confirmed adjacent character steps only", "[sprite_walk]" )
{
    using fp3d_sprite_walk::step_ms;
    using fp3d_sprite_walk::gait;
    const gait mode = GENERATE( gait::walk, gait::run );
    const uint64_t duration = mode == gait::run ? step_ms : 2 * step_ms;
    fp3d_sprite_walk::tracker walk;
    const tripoint_abs_ms a( 10, 20, 0 );
    const tripoint_abs_ms b( 11, 20, 0 );
    const tripoint_abs_ms c( 11, 21, 0 );
    CHECK_FALSE( walk.update( 1, a, 100 ).active );
    CHECK_FALSE( walk.update( 2, a, 100 ).active );
    const auto start = walk.update( 1, b, 116, mode );
    CHECK( start.active );
    CHECK( start.x == -1.f );
    CHECK( start.y == 0.f );
    CHECK_FALSE( walk.update( 2, a, 116 ).active );
    CHECK( walk.update( 1, b, 116 + step_ms / 2, mode ).x == Approx( -.25 ) );
    const auto middle = walk.update( 1, b, 116 + duration / 2, mode );
    CHECK( middle.active );
    CHECK( middle.x == Approx( mode == gait::run ? -.25 : 0. ) );
    CHECK( middle.lift == Approx( .11f ) );
    CHECK( middle.tilt == Approx( 3.4f ) );
    const auto anchored = middle.at_camera_anchor();
    CHECK( anchored.x == 0.f );
    CHECK( anchored.y == 0.f );
    CHECK( anchored.lift == middle.lift );
    CHECK( anchored.tilt == middle.tilt );
    CHECK( anchored.active );
    const auto next = walk.update( 1, c, 116 + duration / 2, mode );
    CHECK( next.x == Approx( middle.x ) );
    CHECK( next.y == -1.f );
    CHECK( next.lift == middle.lift );
    CHECK( next.tilt == middle.tilt );
    CHECK( walk.update( 1, c, 116 + duration, mode ).tilt < 0.f );
    CHECK_FALSE( walk.update( 1, c, 116 + duration * 2, mode ).active );
    CHECK_FALSE( walk.update( 1, tripoint_abs_ms( 70, 70, 0 ), 700 ).active );
    CHECK_FALSE( walk.update( 1, tripoint_abs_ms( 70, 70, 1 ), 712 ).active );
    CHECK_FALSE( walk.update( 1, tripoint_abs_ms( 71, 70, 1 ), 724, gait::idle ).active );
    CHECK_FALSE( walk.update( 1, tripoint_abs_ms( 72, 70, 1 ), 736 ).active );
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

TEST_CASE( "sprite walk keeps a continuous beat inside and across tiles", "[sprite_walk]" )
{
    using namespace fp3d_sprite_walk;
    tracker walk;
    constexpr uint64_t npc = ( uint64_t{ 1 } << 34 ) + 7;
    walk.begin_frame();
    CHECK_FALSE( walk.realtime( 7, 10.75, 4.5, 0, 0 ).active );
    CHECK_FALSE( walk.realtime( npc, 12.5, 4.5, 0, 0 ).active );
    for( int i = 0; i < 16; ++i ) {
        walk.begin_frame();
        const uint64_t now = 16 + i * walk_ms / 8;
        const auto step = walk.realtime( 7, 10.8 + .04 * i, 4.5, 0, now );
        CAPTURE( i );
        REQUIRE( step.active );
        CHECK( step.x == 0.f );
        CHECK( step.y == 0.f );
        if( i % 8 == 0 ) {
            CHECK( step.lift == 0.f );
            CHECK( step.tilt == 0.f );
        } else {
            CHECK( step.lift > 0.f );
            CHECK( step.lift <= .11f );
            CHECK( ( step.tilt > 0.f ) == ( i < 8 ) );
        }
        const auto other = walk.realtime( npc, 12.5, 4.5 + .02 * std::max( 0, i - 3 ), 0, now );
        CHECK( other.active == ( i >= 4 ) );
        if( i == 4 ) {
            CHECK( step.lift == Approx( .11f ) );
            CHECK( step.tilt == Approx( 3.4f ) );
            CHECK( other.lift == 0.f );
        }
    }
    const auto landed = walk.realtime( 7, 11.4, 4.5, 0, 16 + 2 * walk_ms );
    CHECK_FALSE( landed.active );
    CHECK( landed.lift == 0.f );
    CHECK( landed.tilt == 0.f );
    CHECK_FALSE( walk.realtime( 7, 11.4, 4.5, 0, 500 ).active );
    CHECK_FALSE( walk.realtime( npc, 12.5, 5., 0, 500, gait::idle ).active );
    CHECK_FALSE( walk.realtime( npc, 12.5, 5.1, 0, 510 ).active );
    CHECK_FALSE( walk.realtime( 7, 11.4, 4.6, 1, 520 ).active );
    CHECK_FALSE( walk.realtime( 7, 12.4, 4.6, 1, 530 ).active );
    CHECK_FALSE( walk.realtime( 7, 12.5, 4.6, 1, 1000 ).active );
    CHECK_FALSE( walk.realtime( 7, 12.6, 4.6, 1, 900 ).active );
    CHECK_FALSE( walk.realtime( 0, 11.5, 4.6, 1, 900 ).active );
    CHECK_FALSE( walk.realtime( 0, 11.6, 4.6, 1, 916 ).active );
}

TEST_CASE( "sprite gait changes preserve the active arc and the next landing", "[sprite_walk]" )
{
    using namespace fp3d_sprite_walk;
    tracker steps;
    const auto sample = [&]( uint64_t now, double x, gait mode ) {
        return steps.realtime( 2, x, 0, 0, now, mode );
    };
    sample( 0, .1, gait::walk );
    sample( 10, .2, gait::walk );
    const auto rising = sample( 66, .3, gait::walk );
    const auto faster = sample( 66, .31, gait::run );
    CHECK( rising.lift == faster.lift );
    CHECK( rising.tilt == faster.tilt );
    CHECK( sample( 94, .4, gait::run ).tilt == Approx( 3.4f ) );
    CHECK( sample( 150, .5, gait::run ).lift == 0.f );
    const auto peak = sample( 206, .6, gait::run );
    CHECK( peak.tilt == Approx( -3.4f ) );
    CHECK( sample( 206, .61, gait::walk ).tilt == peak.tilt );
    CHECK( sample( 262, .7, gait::walk ).lift == Approx( rising.lift ) );
    CHECK_FALSE( sample( 318, .7, gait::walk ).active );
    CHECK_FALSE( sample( 330, .7, gait::run ).active );
    CHECK( sample( 340, .8, gait::run ).lift == 0.f );
    CHECK( sample( 396, .85, gait::run ).tilt == Approx( 3.4f ) );
    CHECK_FALSE( sample( 452, .85, gait::run ).active );
}

TEST_CASE( "sprite walk preserves proportions and the inverse picking transform", "[sprite_walk]" )
{
    using namespace fp3d_sprite_walk;
    tracker walk;
    walk.realtime( 1, 0, 0, 0, 0 );
    walk.realtime( 1, .1, 0, 0, 16 );
    const pose apex = walk.realtime( 1, .1, 0, 0, 16 + walk_ms / 2 );
    for( float height : { 1.8f, 32.f, 96.f } ) {
        const auto transform = apex.placement( height );
        const auto feet = transform.project( 0.f, 0.f );
        const auto head = transform.project( 0.f, height );
        CHECK( feet.y > 0.f );
        CHECK( feet.x == Approx( -head.x ) );
        CHECK( std::hypot( head.x - feet.x, head.y - feet.y ) == Approx( height ) );
        const auto hand = transform.project( -.25f * height, .4f * height );
        const auto sample = transform.inverse( hand.x, hand.y );
        CHECK( sample.x == Approx( -.25f * height ) );
        CHECK( sample.y == Approx( .4f * height ) );
        const auto idle = pose{}.placement( height ).project( height, 0.f );
        CHECK( idle.x == height );
        CHECK( idle.y == 0.f );
    }
}
#endif
