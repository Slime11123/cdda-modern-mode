#if defined(TILES) && defined(ENABLE_FP3D)
#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <thread>
#include <vector>

#include "cata_catch.h"
#include "fp3d_gpu_world_qa.h"
#include "fp3d_terrain_worker.h"
#include "options.h"

namespace
{
std::optional<fp3d_cell_index> wait_for( fp3d_terrain_worker &worker,
                                       fp3d_terrain_worker::key key )
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 3 );
    do {
        if( auto result = worker.take( key ) ) {
            return result;
        }
        std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
    } while( std::chrono::steady_clock::now() < deadline );
    return std::nullopt;
}
} // namespace

TEST_CASE( "fp3d_experimental_terrain_thread_defaults_off", "[fp3d][terrain_thread]" )
{
    CHECK_FALSE( get_option<bool>( "FP3D_EXPERIMENTAL_TERRAIN_THREAD" ) );
}

TEST_CASE( "fp3d_background_terrain_index_matches_sync", "[fp3d][terrain_thread]" )
{
    const bool sparse = GENERATE( false, true );
    std::vector<fp3d_snapshot::cell> cells;
    std::vector<tripoint_abs_ms> positions;
    for( int z = -1; z <= 0; ++z ) {
        for( int y = -22; y < 22; ++y ) {
            for( int x = -18; x < 18; ++x ) {
                positions.emplace_back( x, y, z );
            }
        }
    }
    if( sparse ) {
        positions.emplace_back( 140000, -450000, 1 );
    }
    positions.push_back( positions.front() );
    for( const auto &p : positions ) {
        cells.emplace_back();
        cells.back().position = p;
    }
    fp3d_cell_index sync;
    sync.rebuild( cells );

    fp3d_terrain_worker worker;
    const fp3d_terrain_worker::key id{ 1, cells.size() };
    REQUIRE( worker.submit( id, positions ) );
    CHECK_FALSE( worker.take( { 2, cells.size() } ) );
    auto background = wait_for( worker, id );
    REQUIRE( background );
    CHECK( background->get( positions.front() ) == nullptr );
    background->bind( cells );
    for( const auto &p : positions ) {
        CHECK( background->get( p ) == sync.get( p ) );
    }
    CHECK( background->get( cells.front().position ) == &cells.front() );
    CHECK( background->get( tripoint_abs_ms( 33, 42, 1 ) ) == nullptr );
    CHECK_FALSE( worker.take( id ) );
}

TEST_CASE( "fp3d_cancelled_index_never_exposes_partial_positions", "[fp3d][terrain_thread]" )
{
    fp3d_cell_index index;
    std::vector<tripoint_abs_ms> positions;
    for( int i = 0; i < 4096; ++i ) {
        positions.emplace_back( i, 0, 0 );
    }
    for( const int stride : { 1, 1000 } ) {
        for( size_t i = 0; i < positions.size(); ++i ) {
            positions[i] = tripoint_abs_ms( static_cast<int>( i ) * stride, 0, 0 );
        }
        index.clear();
        int polls = 0;
        // Eight bounding-box batches and one preallocation check, then
        // interrupt the second batch of dense or sparse insertions.
        CHECK_FALSE( index.rebuild_positions( positions, [&]() { return ++polls >= 11; } ) );
        CHECK_FALSE( index.ordinal( positions.front() ) );
        CHECK_FALSE( index.ordinal( positions.back() ) );
        index.rebuild_positions( positions );
        CHECK( index.ordinal( positions.back() ) == positions.size() - 1 );
    }
}

TEST_CASE( "fp3d_background_shore_masks_match_incremental_edits", "[fp3d][terrain_thread][shore]" )
{
    using shore = fp3d_terrain_worker::shore_cache;
    shore::blocks water;
    // Separate the blocks so every bit, including each corner, is checked
    // independently. Also join several full and partial blocks on level -1.
    for( int i = 0; i < 64; ++i ) {
        water[tripoint_abs_ms( 3 * ( i % 8 ) - 12, 3 * ( i / 8 ) - 12, 0 )] = shore::mask{1} << i;
    }
    water[tripoint_abs_ms( -1, 0, -1 )] = ~shore::mask{0};
    water[tripoint_abs_ms( 0, 0, -1 )] = 0x0101010101010101ULL;
    water[tripoint_abs_ms( 0, -1, -1 )] = 0xff00000000000000ULL;
    shore prepared;
    shore incremental;
    const auto compare = [&]() {
        for( int z = -1; z <= 0; ++z ) {
            for( int y = -13; y <= 10; ++y ) {
                for( int x = -13; x <= 10; ++x ) {
                    const tripoint_abs_ms key( x, y, z );
                    CAPTURE( x, y, z );
                    CHECK( prepared.shore_in( key ) == incremental.shore_in( key ) );
                }
            }
        }
    };
    REQUIRE( prepared.rebuild( water, [] { return false; } ) );
    incremental.update( water );
    compare();

    // A worker result becomes the live cache and may be edited synchronously.
    CHECK( prepared.update( water ) == 0 );
    water.erase( tripoint_abs_ms( -1, 0, -1 ) );
    water[tripoint_abs_ms( 0, 0, -1 )] ^= 0xffULL;
    const auto edited = incremental.update( water );
    REQUIRE( edited > 0 );
    CHECK( prepared.update( water ) == edited );
    compare();
    REQUIRE( prepared.rebuild( {}, [] { return false; } ) );
    incremental.update( {} );
    compare();
}

TEST_CASE( "fp3d_cancelled_shore_build_keeps_the_previous_generation",
           "[fp3d][terrain_thread][shore]" )
{
    using shore = fp3d_terrain_worker::shore_cache;
    shore cache;
    const tripoint_abs_ms prior( -1, 0, -2 );
    const shore::blocks original{ { prior, shore::mask{1} } };
    cache.update( original );
    const auto original_mask = cache.shore_in( prior );
    REQUIRE( original_mask != 0 );
    shore::blocks pending;
    for( int i = 0; i < 1025; ++i ) {
        pending[tripoint_abs_ms( i, 0, 0 )] = ~shore::mask{0};
    }
    // Reject before allocation, during either batch or at final publication.
    for( int cancel_at : { 1, 2, 3, 4 } ) {
        int polls = 0;
        CHECK_FALSE( cache.rebuild( pending, [&]() { return ++polls == cancel_at; } ) );
        CHECK( polls == cancel_at );
        CHECK( cache.shore_in( prior ) == original_mask );
        CHECK( cache.shore_in( tripoint_abs_ms( 0, 0, 0 ) ) == 0 );
        CHECK( cache.update( original ) == 0 );
    }
    REQUIRE( cache.rebuild( pending, [] { return false; } ) );
    CHECK( cache.shore_in( prior ) == 0 );
    CHECK( cache.shore_in( tripoint_abs_ms( 0, 0, 0 ) ) == ~shore::mask{0} );
}

TEST_CASE( "fp3d_background_terrain_rejects_cancelled_world", "[fp3d][terrain_thread]" )
{
    fp3d_terrain_worker worker;
    std::vector<tripoint_abs_ms> old;
    for( int x = 0; x < 256; ++x ) {
        for( int y = 0; y < 256; ++y ) {
            old.emplace_back( x, y, 0 );
        }
    }
    const fp3d_terrain_worker::key old_id{ 1, old.size() };
    REQUIRE( worker.submit( old_id, std::move( old ) ) );
    worker.cancel();
    CHECK_FALSE( worker.take( old_id ) );
    std::vector<fp3d_snapshot::cell> next( 1 );
    next[0].position = tripoint_abs_ms( -561, -273, -2 );
    const fp3d_terrain_worker::key new_id{ 2, next.size() };
    REQUIRE( worker.submit( new_id, { next[0].position } ) );
    auto moved = wait_for( worker, new_id );
    REQUIRE( moved );
    moved->bind( next );
    CHECK( moved->get( next[0].position ) == &next[0] );
    CHECK( moved->get( tripoint_abs_ms( 0, 0, 0 ) ) == nullptr );
    CHECK_FALSE( worker.take( old_id ) );
    CHECK_FALSE( worker.submit( { 0, 1 }, { next[0].position } ) );
    CHECK_FALSE( worker.submit( { 3, 2 }, { next[0].position } ) );
}
TEST_CASE( "fp3d_terrain_index_adopts_ready_job_and_can_fall_back", "[fp3d][terrain_thread]" )
{
    fp3d_snapshot::scene_snapshot scene;
    scene.geometry_generation = 73;
    for( int y = 0; y < 50; ++y ) {
        for( int x = 0; x < 50; ++x ) {
            auto &tile = scene.cells.emplace_back();
            tile.position = tripoint_abs_ms( x, y, 0 );
            tile.terrain = x < 8 ? ( x % 3 == 0 ? "t_water_sh" : "t_floor" ) :
                           x < 16 ? "t_pavement" : x < 24 ? "t_rock_floor" : "t_wall";
            tile.floor_present = true;
            tile.exterior_only = y == 8 || x >= 40;
            tile.goes_down = x == 31 && y == 7;
            tile.vegetation_height = x % 9 == 0 ? 4.3f : 0.f;
        }
    }
    auto duplicate = scene.cells[1];
    duplicate.terrain = "t_water_sh"; // the second entry must not contribute a shore
    scene.cells.push_back( duplicate );
    const bool retain = GENERATE( true, false );
    const bool cache = GENERATE( true, false );
    fp3d_gpu_world_qa::terrain_index main( retain, false, false, false, false, cache );
    fp3d_gpu_world_qa::terrain_index background( retain, false, false, false, false, cache );
    CHECK_FALSE( main.ensure( scene, true ) );
    background.stage_background( scene );
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds( 3 );
    while( !background.background_ready() && std::chrono::steady_clock::now() < deadline ) {
        std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
    }
    REQUIRE( background.background_ready() );
    CHECK( background.ensure( scene, true ) );
    CHECK_FALSE( background.ensure( scene, true ) );
    REQUIRE( main.chunks.size() == background.chunks.size() );
    for( std::size_t i = 0; i < main.chunks.size(); ++i ) {
        CHECK( main.chunks[i].shore == background.chunks[i].shore );
        CHECK( main.chunks[i].anchor == background.chunks[i].anchor );
        CHECK( main.chunks[i].radius == background.chunks[i].radius );
        CHECK( main.chunks[i].duplicate_cells == background.chunks[i].duplicate_cells );
        CHECK( main.chunks[i].occupied == background.chunks[i].occupied );
        CHECK( main.chunks[i].occlusion_bounded == background.chunks[i].occlusion_bounded );
        CHECK( main.chunks[i].photon_occlusion_bounded == background.chunks[i].photon_occlusion_bounded );
        CHECK( ( main.chunks[i].recipes != nullptr ) == ( background.chunks[i].recipes != nullptr ) );
    }
    REQUIRE( main.chunk_spans.size() == background.chunk_spans.size() );
    for( std::size_t i = 0; i < main.chunk_spans.size(); ++i ) {
        const auto &a = main.chunk_spans[i];
        const auto &b = background.chunk_spans[i];
        CHECK( std::tie( a.first, a.end, a.chunk_index ) == std::tie( b.first, b.end, b.chunk_index ) );
    }
    CHECK( main.plain_cells == background.plain_cells );
    for( const auto &cell : scene.cells ) {
        CHECK( background.cells.get( cell.position ) == main.cells.get( cell.position ) );
    }
    ++scene.geometry_generation;
    background.stage_background( scene );
    background.cancel_background();
    for( auto &tile : scene.cells ) {
        tile.position += tripoint_rel_ms( 10000, 2500, -1 );
    }
    ++scene.geometry_generation;
    CHECK_FALSE( background.ensure( scene, true ) );
    CHECK( background.cells.get( tripoint_abs_ms( 0, 0, 0 ) ) == nullptr );
    CHECK( background.cells.get( scene.cells.front().position ) == &scene.cells.front() );
}

TEST_CASE( "fp3d_terrain_hints_never_cross_geometry_generations", "[fp3d][terrain_thread]" )
{
    fp3d_snapshot::scene_snapshot scene;
    scene.geometry_generation = 91;
    for( int i = 0; i < 4096; ++i ) {
        auto &tile = scene.cells.emplace_back();
        tile.position = tripoint_abs_ms( i % 64, i / 64, -1 );
        tile.terrain = "t_floor";
        tile.floor_present = true;
    }
    fp3d_gpu_world_qa::terrain_index index;
    index.stage_background( scene );
    ++scene.geometry_generation;
    scene.cells.front().open_air = true;
    // Same size and allocation, but the earlier job may no longer supply hints.
    CHECK_FALSE( index.ensure( scene, true ) );
    REQUIRE( index.plain_cells.size() == scene.cells.size() );
    CHECK_FALSE( index.plain_cells.front() );
    CHECK( index.plain_cells.back() );
    REQUIRE_FALSE( index.chunks.empty() );
    CHECK_FALSE( index.chunks.front().occlusion_bounded );

    ++scene.geometry_generation;
    scene.cells.front().open_air = false;
    index.stage_background( scene );
    // Accept either immediate fallback or a finished job without waiting.
    index.ensure( scene, true );
    REQUIRE( index.plain_cells.size() == scene.cells.size() );
    CHECK( index.plain_cells.front() );
    CHECK( index.chunks.front().photon_occlusion_bounded );
}

TEST_CASE( "fp3d_background_page_plan_profile", "[.][terrain_page_worker_profile]" )
{
    using clock = std::chrono::steady_clock;
    fp3d_snapshot::scene_snapshot scene;
    for( int y = -120; y < 0; ++y ) {
        for( int x = -64; x < 64; ++x ) {
            auto &cell = scene.cells.emplace_back();
            cell.position = tripoint_abs_ms( x, y, 0 );
            cell.terrain = x % 23 == 0 ? "t_water_sh" : x % 7 == 0 ? "t_wall" : "t_pavement";
        }
    }
    fp3d_gpu_world_qa::terrain_index direct;
    fp3d_gpu_world_qa::terrain_index worker;
    std::array<std::vector<double>, 3> times;
    const auto ms_since = []( clock::time_point start ) {
        return std::chrono::duration<double, std::milli>( clock::now() - start ).count();
    };
    for( int i = 0; i < 24; ++i ) {
        scene.geometry_generation = 2 * i + 1;
        scene.cells[1021].terrain = i % 2 == 0 ? "t_water_sh" : "t_pavement";
        const auto submit_start = clock::now();
        worker.stage_background( scene );
        times[0].push_back( ms_since( submit_start ) );

        REQUIRE_FALSE( direct.ensure( scene, true ) );
        const auto deadline = clock::now() + std::chrono::seconds( 3 );
        while( !worker.background_ready() && clock::now() < deadline ) {
            std::this_thread::sleep_for( std::chrono::milliseconds( 1 ) );
        }
        // Start the measured direct path on the same input without a queued
        // worker, so worker contention does not exaggerate the main-thread saving.
        const auto adopt_start = clock::now();
        REQUIRE( worker.ensure( scene, true ) );
        times[2].push_back( ms_since( adopt_start ) );
        ++scene.geometry_generation;
        const auto direct_start = clock::now();
        REQUIRE_FALSE( direct.ensure( scene, true ) );
        times[1].push_back( ms_since( direct_start ) );
        CHECK( worker.plain_cells == direct.plain_cells );
        CHECK( worker.chunks.size() == direct.chunks.size() );
    }
    for( auto &series : times ) {
        std::sort( series.begin(), series.end() );
    }
    WARN( "Terrain page main-thread ms (median): submit=" << times[0][12]
          << ", sync=" << times[1][12] << ", adopt_ready=" << times[2][12] );
}
#endif // TILES && ENABLE_FP3D
