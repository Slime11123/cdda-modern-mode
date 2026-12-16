#include "catch/catch.hpp"

#include "fp3d_draw_probe.h"
#include "fp3d_frame_statistics.h"
#include "fp3d_upload_budget.h"
#include "fp3d_framegen_present.h"

#if defined(TILES) && defined(ENABLE_FP3D)
#include "fp3d_gpu_timestamps.h"

TEST_CASE( "FP3D GPU ticks retain integer precision and reject incomplete stage pairs",
           "[fp3d][gpu_timing]" )
{
    fp3d_regression::gpu_time_batch batch;
    const Uint64 start = Uint64{ 1 } << 56;
    batch.stages.push_back( { "shadow" } );
    CHECK_FALSE( batch.decode( { 0, 1, 2, 3 } ) );
    batch.hz = 2000;
    REQUIRE( batch.decode( { start, start + 1, start + 2, start + 5 } ) );
    CHECK( batch.milliseconds().value() == Approx( 2.5 ) );
    CHECK( batch.milliseconds( 1 ).value() == Approx( 0.5 ) );
    CHECK_FALSE( batch.copy_milliseconds() );
    CHECK_FALSE( batch.milliseconds( 2 ) );
    CHECK_FALSE( batch.decode( { 0, 2, 1, 3 } ) );
    CHECK_FALSE( batch.milliseconds() );
    CHECK_FALSE( batch.decode( { 0, 1, 2 } ) );
    REQUIRE( batch.decode( { 1, 1, 1, 1 } ) );
    CHECK( batch.milliseconds().value() == 0 );
}

TEST_CASE( "Iris timing associates repeated programs and counts complete groups",
           "[fp3d][gpu_timing]" )
{
    using namespace fp3d_regression;
    gpu_time_batch batch;
    batch.hz = 1000;
    batch.has_copy = true;
    batch.stages = { { "world_copy" }, { "composite" }, { "composite" }, { "composite", true } };
    iris_pass_cost pass{ "composite", "post", 0.25, 0, 0, 0, 0, 0, false, 2 };
    iris_group_cost group;
    CHECK_FALSE( group.gpu_ms() );
    CHECK_FALSE( batch.iris_milliseconds( pass.gpu_pair, pass.program, pass.skipped ) );
    REQUIRE( batch.decode( { 0, 1, 3, 4, 7, 8, 15, 16, 16, 20 } ) );
    CHECK_FALSE( batch.iris_milliseconds( 0, "composite", false ) );
    CHECK_FALSE( batch.iris_milliseconds( 1, "world_copy", false ) );
    CHECK_FALSE( batch.iris_milliseconds( 2, "final", false ) );
    CHECK_FALSE( batch.iris_milliseconds( 4, "composite", false ) );
    CHECK_FALSE( batch.iris_milliseconds( 5, "composite", true ) );
    for( size_t index : { 3u, 2u, 4u } ) {
        pass.gpu_pair = index;
        pass.skipped = index == 4;
        group.add( pass, batch.iris_milliseconds( index, pass.program, pass.skipped ) );
    }
    CHECK( group.passes == 3 );
    CHECK( group.skipped == 1 );
    CHECK( group.timed == 3 );
    CHECK( group.cpu_ms == Approx( 0.75 ) );
    REQUIRE( group.gpu_ms() );
    CHECK( *group.gpu_ms() == Approx( 10.0 ) );
    group.add( pass, std::nullopt );
    CHECK( group.timed == 3 );
    CHECK( group.cpu_ms == Approx( 1.0 ) );
    CHECK_FALSE( group.gpu_ms() );
}

TEST_CASE( "FP3D GPU query storage follows submission and completion", "[fp3d][gpu_timing]" )
{
    using fp3d_regression::gpu_queries;
    struct fake_backend {
        Uint32 resolved = 0;
        int reads = 0;
        int releases = 0;
        bool readable = true;
        static bool SDLCALL record( SDL_GPUDevice *device, SDL_GPUCommandBuffer *, void **storage,
                                    Uint32 operation, Uint32 count, Uint64 *data ) {
            auto &state = *reinterpret_cast<fake_backend *>( device );
            switch( operation ) {
                case gpu_queries::allocate:
                    *storage = &state;
                    *data = 1000;
                    return true;
                case gpu_queries::stamp:
                    return count < gpu_queries::capacity;
                case gpu_queries::resolve:
                    state.resolved = count;
                    return true;
                case gpu_queries::read:
                    ++state.reads;
                    if( !state.readable || count != state.resolved ) {
                        return false;
                    }
                    for( Uint32 i = 0; i < count; ++i ) {
                        data[i] = i;
                    }
                    return true;
                case gpu_queries::release:
                    ++state.releases;
                    *storage = nullptr;
                    return true;
            }
            return false;
        }
    } state;
    auto *device = reinterpret_cast<SDL_GPUDevice *>( &state );
    auto *cmd = reinterpret_cast<SDL_GPUCommandBuffer *>( &state );
    {
        gpu_queries unsupported;
        CHECK_FALSE( unsupported.begin( device, cmd, nullptr ) );
        unsupported.finish();
        const auto batch = unsupported.submitted();
        REQUIRE( batch );
        CHECK( std::string( batch->status ) == "unavailable" );
        CHECK_FALSE( batch->milliseconds() );
    }
    {
        gpu_queries queries;
        REQUIRE( queries.begin( device, cmd, fake_backend::record ) );
        REQUIRE( queries.begin_stage( cmd, "cancelled" ) );
        // A cancelled list never reaches submitted().
        REQUIRE( queries.begin( device, cmd, fake_backend::record ) );
        REQUIRE( queries.begin_copy( cmd ) );
        queries.end_stage( false );
        CHECK_FALSE( queries.begin_copy( cmd ) );
        constexpr Uint32 stages = gpu_queries::max_iris_stages;
        for( Uint32 i = 0; i < stages; ++i ) {
            REQUIRE( queries.begin_stage( cmd, "composite" ) == i + 2 );
            queries.end_stage( i == 0 );
        }
        CHECK_FALSE( queries.begin_stage( cmd, "overflow" ) );
        queries.finish();
        CHECK( state.resolved == gpu_queries::capacity );
        const auto batch = queries.submitted();
        REQUIRE( batch );
        REQUIRE( batch->stages.size() == stages + 1 );
        REQUIRE( batch->has_copy );
        CHECK_FALSE( batch->copy_milliseconds() );
        CHECK_FALSE( batch->stages.front().skipped );
        CHECK( batch->stages[1].skipped );
        CHECK( batch->omitted == 1 );
        CHECK_FALSE( batch->milliseconds() );
        CHECK_FALSE( queries.begin( device, cmd, fake_backend::record ) );
        CHECK( state.reads == 0 );
        queries.collect_completed();
        queries.collect_completed();
        CHECK( state.reads == 1 );
        CHECK( batch->milliseconds().value() == gpu_queries::capacity - 1 );
        CHECK( batch->milliseconds( stages + 1 ).value() == 1 );
        CHECK( batch->copy_milliseconds().value() == 1 );

        REQUIRE( queries.begin( device, cmd, fake_backend::record ) );
        // A pack can use any program name. Only the explicit first copy
        // pass may own an upload timing sample.
        REQUIRE( queries.begin_stage( cmd, "world_copy" ) == 1 );
        queries.end_stage( false );
        CHECK_FALSE( queries.begin_copy( cmd ) );
        queries.finish();
        const auto iris_only = queries.submitted();
        REQUIRE( iris_only );
        queries.collect_completed();
        CHECK_FALSE( iris_only->copy_milliseconds() );
        CHECK( iris_only->milliseconds( 1 ).value() == 1 );
        CHECK( iris_only->iris_milliseconds( 1, "world_copy", false ).value() == 1 );

        REQUIRE( queries.begin( device, cmd, fake_backend::record ) );
        REQUIRE( queries.begin_copy( cmd ) );
        queries.end_stage( false );
        queries.finish();
        const auto failed = queries.submitted();
        REQUIRE( failed );
        state.readable = false;
        queries.collect_completed();
        CHECK( std::string( failed->status ) == "read_failed" );
        CHECK_FALSE( failed->milliseconds() );
        CHECK_FALSE( failed->copy_milliseconds() );
        CHECK( batch->milliseconds().value() == gpu_queries::capacity - 1 );
    }
    CHECK( state.releases == 1 );
}
#endif

TEST_CASE( "FP3D frame conditions retain quoted scenario labels", "[fp3d][frame_statistics]" )
{
    using fp3d_regression::csv_field;
    CHECK( csv_field( "" ) == "\"\"" );
    CHECK( csv_field( "city, \"route 1\"\nrain" ) == "\"city, \"\"route 1\"\"\nrain\"" );
}

TEST_CASE( "FP3D frame reports distinguish absent and zero samples", "[fp3d][frame_statistics]" )
{
    fp3d_regression::frame_work work;
    CHECK_FALSE( work.mesh_hit_ratio() );
    work.misses = 1;
    CHECK( work.mesh_hit_ratio().value() == 0 );
    work.hits = 3;
    CHECK( work.mesh_hit_ratio().value() == Approx( 0.75 ) );
    CHECK_FALSE( work.static_draw_hit_ratio() );
    work.static_hits = 1;
    work.static_builds = 3;
    CHECK( work.static_draw_hit_ratio().value() == Approx( 0.25 ) );
    CHECK( work.mesh_hit_ratio().value() == Approx( 0.75 ) );
    work.set_cpu_time( 100, 100 );
    CHECK( work.cpu_ms.value() == 0 );
    work.set_cpu_time( 100, 12600 );
    CHECK( work.cpu_ms.value() == Approx( 1.25 ) );
    work.set_cpu_time( 100, 99 );
    CHECK_FALSE( work.cpu_ms );
    work.set_cpu_time( std::nullopt, 101 );
    CHECK_FALSE( work.cpu_ms );
    CHECK_FALSE( work.gpu_duration() );
    work.submissions = 2;
    work.timed_submissions = 1;
    work.gpu_ms = 5;
    CHECK_FALSE( work.gpu_duration() );
    ++work.timed_submissions;
    CHECK( work.gpu_duration().value() == 5 );
    CHECK_FALSE( work.copy_gpu_duration() );
    work.timed_copies = 1;
    work.copy_gpu_ms = 0.25;
    CHECK_FALSE( work.copy_gpu_duration() );
    ++work.timed_copies;
    CHECK( work.copy_gpu_duration().value() == Approx( 0.25 ) );
    CHECK( work.gpu_duration().value() == 5 );
}

TEST_CASE( "FP3D player uploads adapt without splitting texture rows", "[fp3d][upload_budget]" )
{
    using budget = fp3d_gpu::upload_budget;
    using priority = budget::priority;
    budget history;
    constexpr unsigned mib = 1024 * 1024;
    const auto initial = history.bytes( priority::live );
    CHECK( initial > history.bytes( priority::preview ) );
    CHECK( history.bytes( priority::preview ) > history.bytes( priority::preload ) );
    history.observe( 4, 50 );
    CHECK( history.bytes( priority::live ) == initial );
    history.observe( mib, 10 );
    const auto reduced = history.bytes( priority::live );
    CHECK( reduced < initial );
    CHECK( reduced % 256 == 0 );
    CHECK( budget::rows( 4096, 2048, mib, reduced ) == reduced / 4096 );
    CHECK( budget::rows( 4096, 3, mib, initial ) == 3 );
    CHECK( budget::rows( 4096, 3, mib, 1024 ) == 1 );
    CHECK( budget::rows( 4096, 3, 1024, mib ) == 0 );
    for( int i = 0; i < 100; ++i ) {
        history.observe( mib, 0.01 );
    }
    CHECK( history.bytes( priority::live ) == 8 * mib );
    CHECK( history.bytes( priority::preload ) == 2 * mib );
}

TEST_CASE( "Iris pass groups distinguish specialized and mixed geometry", "[fp3d][performance]" )
{
    using fp3d_regression::iris_stage_group;
    CHECK( iris_stage_group( "shadow_cutout", true ) == "shadow" );
    CHECK( iris_stage_group( "gbuffers_terrain_solid", true ) == "opaque" );
    CHECK( iris_stage_group( "gbuffers_terrain_cutout", true ) == "cutout" );
    CHECK( iris_stage_group( "gbuffers_terrain", true ) == "world" );
    CHECK( iris_stage_group( "gbuffers_entities_translucent", true ) == "transparent" );
    CHECK( iris_stage_group( "dh_water", true ) == "water" );
    CHECK( iris_stage_group( "gbuffers_skybasic", true ) == "sky" );
    CHECK( iris_stage_group( "deferred4", false ) == "lighting" );
    CHECK( iris_stage_group( "composite12", false ) == "post" );
    CHECK( iris_stage_group( "final", false ) == "final" );
    CHECK( iris_stage_group( "custom", false ) == "other" );
}

TEST_CASE( "FP3D draw accounting follows submission scope", "[fp3d][performance]" )
{
    using fp3d_regression::draw_probe;
    draw_probe frame( true );
    CHECK( draw_probe::active() == &frame );
    draw_probe::indirect( 17 );
    {
        draw_probe disabled( false );
        CHECK( draw_probe::active() == nullptr );
        draw_probe::direct();
        draw_probe::indirect( 2 );
        CHECK( disabled.direct_calls == 0 );
        CHECK( disabled.indirect_calls == 0 );
    }
    draw_probe::direct();
    draw_probe::indirect( 3 );
    CHECK( frame.direct_calls == 1 );
    CHECK( frame.indirect_calls == 2 );
    CHECK( frame.indirect_commands == 20 );
}

TEST_CASE( "FP3D low FPS measures the rate over the slowest frames", "[fp3d][performance]" )
{
    using fp3d_regression::summarize_frames;
    CHECK( summarize_frames( {} ).samples == 0 );
    CHECK( summarize_frames( { 0.0 } ).average_fps == 0.0 );
    std::vector<double> frames( 101, 10.0 );
    frames.front() = 60.0;
    frames.back() = 20.0;
    const auto stats = summarize_frames( frames );
    CHECK( stats.slow_percent == 2 );
    CHECK( stats.slow_per_mille == 1 );
    CHECK( stats.low_1_fps == 25.0 );
    CHECK( stats.low_01_fps == 1000.0 / 60.0 );
    CHECK( stats.p50_ms == 10.0 );
    CHECK( stats.p95_ms == 10.0 );
    CHECK( stats.p99_ms == 20.0 );
    CHECK( frames.front() == 60.0 );
}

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
